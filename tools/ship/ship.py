#!/usr/bin/env python3
"""ship.py — the steps tools/ship/ship.sh runs on a staged bundle (tools/ship/README.md).

  ship.py data   ROOT DEST              data/ as git tracks it, less tools/package_exclude.py's list and leave_out.txt's data paths
  ship.py media  MEDIA_ROOT DATA        the player's media (the git-ignored folders of MEDIA_ROOT/data) into the bundle's DATA
  ship.py content SRC DEST DATA         the content folder (songs.toml, songs/, playlist.toml, themes, rhythm/ charts) into DEST,
                                        less leave_out.txt's charts and scratch; DATA is the bundle's data/ (what else uses a song)
  ship.py macdeps APP                   a macOS .app's dylibs copied into Contents/Frameworks, every binary relinked to them,
                                        signed ad hoc
  ship.py slim   DATA CONTENT MANIFEST  the bundle's .mp3/.ogg above 140 kbps as Opus 128 kbps (the lists naming them rewritten) and
                                        WEEB TRASH's img/*.jpg re-saved at quality 92 when smaller, through the ship cache; then WEEB
                                        TRASH's pictures packed into one file (media.smpack, sm_filepack.h); what it did into MANIFEST
                                        (JSON, for check --slim)
  ship.py check  BUNDLE DATA CONTENT [--exe EXE] [--slim MANIFEST]   the contents by kind with sizes, the left-out paths asserted
                                        absent, every file a list names there; with --slim the converted files decoded and timed
                                        against their sources; with --exe the bundled app started headless to show it finds its data
                                        and the content's songs (and plays a converted song)

Environment: SM_SHIP_WEEB (default 1: the WEEB TRASH theme's media in; 0 leaves it out), SM_SHIP_SLIM (default 1; 0: the originals
ship), SM_SHIP_PACK (default 1: WEEB TRASH's pictures in one pack; 0: loose), SM_SHIP_CACHE (the converted files' and the packs'
cache: default $SM_CACHE_DIR/ship_cache), SM_SHIP_SLIM_JOBS (default 6).
"""
import fnmatch
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import tomllib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import smpack  # noqa: E402  (tools/ship/smpack.py: the pack format)

# The git-ignored media folders of data/ that ship (.gitignore names each and the import script that fills it)
MEDIA_DIRS = ["tv/media", "menu_music", "ui_sfx/media", "themes/mlg/media", "themes/downward_spiral_dmca/media"]
MEDIA_GLOBS = ["victory/voice/*/", "themes/*/art/"]     # narrator clips (one folder a voice), a theme's album art
WEEB = "themes/weeb_trash"
# The night pack (FRONTEND §3.10 "The night pack"; engine/core/sm_path.h): data_night/ beside data/, marked by its night.toml
NIGHT_DIR = "data_night"
NIGHT_MANIFEST = "night.toml"
MEDIA_EXT = (".png", ".jpg", ".jpeg", ".bmp", ".tga", ".webp", ".gif", ".wav", ".mp3", ".ogg", ".opus", ".flac", ".mp4", ".webm",
             ".mkv", ".mov", ".m4a")
# Never in a bundle whatever the folders hold: game images, savestates, archives of game files, cache blobs, settings, logs, notes
NEVER_EXT = (".z64", ".n64", ".v64", ".iso", ".rvz", ".gcm", ".wbfs", ".wua", ".nsp", ".xci", ".arc", ".smc", ".state", ".ini", ".log")
NEVER_RE = re.compile(r"\.st[0-9]$|playtest_notes|(^|/)settings\.ini$|(^|/)library\.txt$")


def log(msg):
    print(msg, flush=True)


def leave_out():
    """leave_out.txt: {"chart": [...], "data": [...], "content": [...]}"""
    out = {"chart": [], "data": [], "content": []}
    for line in open(os.path.join(HERE, "leave_out.txt"), encoding="utf-8"):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        kind, _, val = line.partition(" ")
        if kind not in out or not val.strip():
            sys.exit("leave_out.txt: bad line: %s" % line)
        out[kind].append(val.strip())
    return out


def weeb_on():
    return os.environ.get("SM_SHIP_WEEB", "1") != "0"


def copy_file(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)


def copy_tree(src, dst, skip=None):
    n = size = 0
    for d, dirs, files in os.walk(src):
        rel = os.path.relpath(d, src)
        dirs[:] = sorted(x for x in dirs if not (skip and skip(os.path.normpath(os.path.join(rel, x)), True)))
        for f in sorted(files):
            r = os.path.normpath(os.path.join(rel, f))
            if f == ".DS_Store" or (skip and skip(r, False)):
                continue
            copy_file(os.path.join(d, f), os.path.join(dst, r))
            n += 1
            size += os.path.getsize(os.path.join(d, f))
    return n, size


def mb(n):
    return "%.1f MB" % (n / 1e6)


# --- data ----------------------------------------------------------------------------------------------------------

def cmd_data(root, dest):
    """data/ and the night pack's data_night/ as git tracks them, both into DEST at their data-relative paths (the night pack's
    manifest aside): the later steps see one data folder, and `nightsplit` moves the night pack's share out after them."""
    files = subprocess.run(["git", "-C", root, "ls-files", "-z", "data", NIGHT_DIR], check=True, capture_output=True).stdout.split(b"\0")
    excl = package_exclude_list(root)
    drop = [p[len("data/"):] for p in excl if p.startswith("data/")] + leave_out()["data"]
    drop += [p[len(NIGHT_DIR) + 1:] for p in excl if p.startswith(NIGHT_DIR + "/")]
    n = nn = 0
    for f in files:
        f = f.decode()
        if not f or not os.path.isfile(os.path.join(root, f)) or f == NIGHT_DIR + "/" + NIGHT_MANIFEST:
            continue
        night = f.startswith(NIGHT_DIR + "/")
        rel = f[len(NIGHT_DIR) + 1:] if night else f[len("data/"):]
        if any(rel == d or (d.endswith("/") and rel.startswith(d)) for d in drop):
            continue
        copy_file(os.path.join(root, f), os.path.join(dest, rel))
        n += 1
        nn += night
    log("data: %d tracked files into %s (%d of them the night pack's; less %d left-out paths)" % (n, dest, nn, len(drop)))


def package_exclude_list(root):
    r = subprocess.run([sys.executable, os.path.join(root, "tools/package_exclude.py"), "--root", root], check=True,
                       capture_output=True, text=True)
    return [x for x in r.stdout.split("\n") if x]


# --- media ---------------------------------------------------------------------------------------------------------

def weeb_files(media):
    """The WEEB TRASH media the theme reads: its tables, bg.png, and every file the tables name (cut.toml's pictures and cut-outs,
    whatever they are: PNG cut-outs or grey masks; art.toml's images; faces.toml's keys)."""
    want = {"art.toml", "faces.toml", "faces_fix.toml", "cut.toml", "bg.png"}
    for t in ("art.toml", "cut.toml", "faces.toml", "faces_fix.toml"):
        p = os.path.join(media, t)
        if not os.path.isfile(p):
            continue
        for s in re.findall(r'"([^"\n]+)"', open(p, encoding="utf-8").read()):
            if s.lower().endswith(MEDIA_EXT) and ".." not in s.split("/"):
                want.add(s)
    return sorted(f for f in want if os.path.isfile(os.path.join(media, f)))


def cmd_media(media_root, data):
    src = os.path.join(media_root, "data")
    shipped_themes = set(os.listdir(os.path.join(data, "themes")))   # (the unlisted ones are already out)
    total_n = total_s = 0

    def add(rel, n, s):
        nonlocal total_n, total_s
        total_n += n
        total_s += s
        log("media: %-40s %5d files %10s" % (rel, n, mb(s)))

    dirs = list(MEDIA_DIRS)
    for g in MEDIA_GLOBS:
        base, _, rest = g.partition("*")
        for b in (os.path.join(src, base), os.path.join(media_root, NIGHT_DIR, base)):
            if os.path.isdir(b):
                dirs += [base + x + rest.rstrip("/") for x in sorted(os.listdir(b)) if os.path.isdir(os.path.join(b, x, rest.strip("/")))
                         and base + x + rest.rstrip("/") not in dirs]
    drop = leave_out()["data"]
    for rel in dirs:
        parts = rel.split("/")
        if parts[0] == "themes" and parts[1] not in shipped_themes:
            continue
        if any(rel == d.rstrip("/") or (d.endswith("/") and (rel + "/").startswith(d)) for d in drop):
            log("media: %s left out (leave_out.txt)" % rel)
            continue
        if rel.startswith(WEEB + "/"):
            continue   # (below: the files its tables name)
        # (both places: a folder can be split between them, as menu_music is: the day songs in data/, the night ones in
        #  data_night/. data/'s first, so the night pack's copy of a file in both wins. Taking only the first found left the
        #  day menu songs out of the 0.4.0 bundle.)
        for s, tag in ((os.path.join(src, rel), rel), (os.path.join(media_root, NIGHT_DIR, rel), NIGHT_DIR + "/" + rel)):
            if os.path.isdir(s):
                add(tag, *copy_tree(s, os.path.join(data, rel)))
    wm = os.path.join(media_root, NIGHT_DIR, WEEB, "media")
    if not os.path.isdir(wm):
        wm = os.path.join(src, WEEB, "media")
    if not weeb_on():
        log("media: %s/media left out (SM_SHIP_WEEB=0)" % WEEB)
    elif os.path.isdir(wm) and "weeb_trash" in shipped_themes:
        fs = weeb_files(wm)
        for f in fs:
            copy_file(os.path.join(wm, f), os.path.join(data, WEEB, "media", f))
        add(WEEB + "/media", len(fs), sum(os.path.getsize(os.path.join(wm, f)) for f in fs))
    log("media: %d files, %s" % (total_n, mb(total_s)))


# --- content -------------------------------------------------------------------------------------------------------

def song_blocks(text):
    """songs.toml's [song.<id>] blocks: {id: (start, end)} character spans (to the next table header)."""
    heads = [(m.start(), m.group(1)) for m in re.finditer(r'^\[([^\]\n]+)\]\s*$', text, re.M)]
    out = {}
    for i, (at, name) in enumerate(heads):
        if name.startswith("song."):
            end = heads[i + 1][0] if i + 1 < len(heads) else len(text)
            out[name[5:].strip('"')] = (at, end)
    return out


def song_users(sid, song, texts, playlist):
    """Where the bundle uses library song `sid`: a list of reasons (empty: nowhere). A song's songs.toml `stages` is no use: since
    FRONTEND "Music (2026-12-23)" a normal theme plays the night playlist or the stage's own game music, never a stage's songs (the
    stage-track popup that still lists them is a developer switch)."""
    why = []
    if sid in playlist:
        why.append("night playlist")
    ref = "song:" + sid
    files = [os.path.normpath(song[k]) for k in ("file", "art") if isinstance(song.get(k), str)]
    for name, t in texts:
        hit = False
        for m in re.finditer(r'"(song:[^"]*)"', t):
            r = m.group(1)
            if r == ref or (r.endswith("*") and ref.startswith(r[:-1])):
                hit = True
                break
        if not hit and files and song.get("file"):   # (a theme or a chart naming the song's file by its path)
            base = os.path.basename(song["file"])
            hit = ('"' + base + '"') in t or ("/" + base + '"') in t
        if hit:
            why.append(name)
    return why


def night_default(data):
    """variations.toml's `default` (the night victory screen every night match shows: nightvar.c), "" when it has none."""
    p = os.path.join(data, "victory", "night", "variations.toml")
    if not os.path.isfile(p):
        return ""
    m = re.search(r'^default\s*=\s*"([^"]*)"', open(p, encoding="utf-8").read(), re.M)
    return m.group(1) if m else ""


def night_default_only(text):
    """variations.toml as the app plays it: with a default (2026-12-26: "it should always play the wire one now"), only that
    variation's section shows, so only its jingles can play; the others' lists name songs nothing plays."""
    m = re.search(r'^default\s*=\s*"([^"]*)"', text, re.M)
    if not m or m.group(1) in ("", "weights"):
        return text
    want, out, keep = m.group(1), [], True
    for line in text.split("\n"):
        h = re.match(r'^\[([^\]]+)\]\s*$', line)
        if h:
            keep = h.group(1) == want
        if keep:
            out.append(line)
    return "\n".join(out)


def cmd_content(src, dest, data):
    lo = leave_out()
    pats = lo["content"]
    charts = set(lo["chart"])

    def skip(rel, is_dir):
        name = os.path.basename(rel)
        for p in pats:
            if fnmatch.fnmatch(rel, p) or ("/" not in p and fnmatch.fnmatch(name, p)):
                return True
        parts = rel.split(os.sep)
        if len(parts) == 2 and parts[0] == "rhythm" and name.endswith(".toml") and name[:-5] in charts:
            return True
        return False

    with open(os.path.join(src, "songs.toml"), "rb") as f:
        lib = tomllib.load(f).get("song", {})
    playlist = []
    if os.path.isfile(os.path.join(src, "playlist.toml")):
        with open(os.path.join(src, "playlist.toml"), "rb") as f:
            pl = tomllib.load(f)
        playlist = [x for v in pl.values() if isinstance(v, list) for x in v]
    # every text in the bundle that can name a song: the themes (both folders), the night variations and playlists, the charts kept
    texts = []
    for base, tag in ((data, "data"), (src, "content")):
        for d, dirs, files in os.walk(base):
            dirs[:] = [x for x in dirs if not x.startswith(".") and x != "media" and not x.endswith(".takes")]
            for f in files:
                if not f.endswith(".toml") or f in ("songs.toml",) or ".before_" in f:
                    continue
                rel = os.path.relpath(os.path.join(d, f), base)
                if tag == "content" and rel.startswith("rhythm" + os.sep) and f[:-5] in charts:
                    continue
                t = open(os.path.join(d, f), encoding="utf-8", errors="replace").read()
                if tag == "data" and rel == os.path.join("victory", "night", "variations.toml"):
                    t = night_default_only(t)
                elif tag == "data" and rel == os.path.join("victory", "night", "playlists.toml") and night_default(data) not in ("", "weights", "picture"):
                    continue   # (the picture variation's playlists: only the picture reads them, and it never shows under another default)
                texts.append(("%s/%s" % (tag, rel), t))

    drop_songs = {}
    for key in sorted(charts):
        cp = os.path.join(src, "rhythm", key + ".toml")
        if not os.path.isfile(cp):
            log("content: chart %s: not in %s (nothing to leave out)" % (key, src))
            continue
        with open(cp, "rb") as f:
            c = tomllib.load(f)
        sid = c.get("song", "")[5:] if c.get("song", "").startswith("song:") else ""
        if not sid or sid not in lib:
            log("content: chart %s left out (its song is no library song)" % key)
            continue
        why = song_users(sid, lib[sid], texts, playlist)
        if why:
            log("content: chart %s left out; its song %s stays (used by: %s)" % (key, sid, "; ".join(why)))
        else:
            drop_songs[sid] = lib[sid]
            log("content: chart %s and its song %s left out (nothing else uses it)" % (key, sid))

    # every other song nothing in the bundle uses (the night playlist, a theme, a night variation, a kept chart): left out too
    unused = []
    for sid in sorted(lib):
        if sid in drop_songs:
            continue
        if not song_users(sid, lib[sid], texts, playlist):
            drop_songs[sid] = lib[sid]
            unused.append(sid)
    if unused:
        log("content: %d songs nothing uses left out: %s" % (len(unused), ", ".join(unused)))

    # songs.toml less the dropped songs' blocks; songs/ only the files the library names
    text = open(os.path.join(src, "songs.toml"), encoding="utf-8").read()
    spans = song_blocks(text)
    for sid in sorted(drop_songs, key=lambda s: -spans[s][0]):
        a, b = spans[sid]
        text = text[:a] + text[b:]
    os.makedirs(dest, exist_ok=True)
    open(os.path.join(dest, "songs.toml"), "w", encoding="utf-8").write(text)
    named = set()
    for sid, s in lib.items():
        if sid in drop_songs:
            continue
        for k in ("file", "art"):
            if isinstance(s.get(k), str):
                named.add(os.path.normpath(s[k]))
    n = size = 0
    for f in sorted(named):
        p = os.path.join(src, f)
        if os.path.isfile(p) and not skip(f, False):
            copy_file(p, os.path.join(dest, f))
            n += 1
            size += os.path.getsize(p)
        elif not os.path.isfile(p):
            log("content: songs.toml names %s, which is not there" % f)
    log("content: songs.toml with %d songs; %d of their files, %s" % (len(lib) - len(drop_songs), n, mb(size)))
    # everything else at the top: playlist.toml, the themes' folders, rhythm/ (songs/ is done; the rest by the patterns)
    for e in sorted(os.listdir(src)):
        if e in ("songs.toml", "songs") or skip(e, os.path.isdir(os.path.join(src, e))):
            continue
        p = os.path.join(src, e)
        if os.path.isdir(p):
            cn, cs = copy_tree(p, os.path.join(dest, e), lambda r, d, e=e: skip(os.path.join(e, r), d))
            log("content: %-30s %5d files %10s" % (e + "/", cn, mb(cs)))
        else:
            copy_file(p, os.path.join(dest, e))
            log("content: %s" % e)


# --- slim: the bundle's music as Opus, WEEB TRASH's JPEGs re-saved (the bundle's copies only) ---------------------------
#
# The player's own files never change: the staged copies are converted, and the bundle's copies of the lists naming them rewritten
# to the new names. Every result is kept in the ship cache ($SM_SHIP_CACHE, default $SM_CACHE_DIR/ship_cache), keyed
# by the source's SHA-256 and the settings, so a rebuild converts only what changed. SM_SHIP_SLIM=0 ships the originals.

OPUS_KBPS = 128          # the Opus copy's bitrate (stereo, 48 kHz)
OPUS_ABOVE_KBPS = 140    # only a source above this is re-encoded (a lower one stays as it is: Opus would gain little or nothing)
OPUS_MIN_S = 8.0         # nor a clip shorter than this: the sound effects (MLG's hits and jumps; a few MB in all) stay as they are
JPEG_QUALITY = 92        # WEEB TRASH's img/*.jpg re-saved at this quality (the same chroma subsampling), kept only when smaller
DURATION_TOL_S = 0.050   # a copy's length within this of its source's
SLIM_JOBS = 6
AUDIO_SETTINGS = "opus-%dk-48k-stereo-above%d-min%g-v1" % (OPUS_KBPS, OPUS_ABOVE_KBPS, OPUS_MIN_S)
JPEG_SETTINGS = "jpeg-q%d-samesub-optimize-v1" % JPEG_QUALITY
SLIM_AUDIO_EXT = (".mp3", ".ogg")
TEXT_EXT = (".toml", ".txt")


def slim_on():
    return os.environ.get("SM_SHIP_SLIM", "1") != "0"


def ship_cache():
    c = os.environ.get("SM_SHIP_CACHE")
    if not c:
        cache = os.environ.get("SM_CACHE_DIR")
        if not cache:
            sys.exit("ship cache: set SM_SHIP_CACHE or SM_CACHE_DIR (the cache goes in <cache>/ship_cache)")
        c = os.path.join(cache, "ship_cache")
    real = os.path.realpath(c)
    if real == REPO or real.startswith(REPO + os.sep) or real.startswith("/tmp/") or real.startswith("/private/tmp/"):
        sys.exit("ship cache %s: not in the repo or /tmp (SM_SHIP_CACHE)" % c)
    return c


def sha256_file(p):
    import hashlib
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for blk in iter(lambda: f.read(1 << 20), b""):
            h.update(blk)
    return h.hexdigest()


def ff_frames(path, rate):
    """The file decoded by ffmpeg (mono s16 at `rate`): (frames, ffmpeg's error output). A decode test and its exact length."""
    p = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-threads", "1", "-i", path, "-map", "0:a:0", "-ac", "1", "-ar", str(rate),
                          "-f", "s16le", "-"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    n = 0
    while True:
        b = p.stdout.read(1 << 20)
        if not b:
            break
        n += len(b)
    err = p.stderr.read().decode("utf-8", "replace").strip()
    p.wait()
    if p.returncode:
        err = err or "ffmpeg exited %d" % p.returncode
    return n // 2, err


def ff_audio_info(path):
    """(sample rate, the audio stream's bytes): the bitrate without the cover art or the tags."""
    r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "stream=sample_rate", "-of", "csv=p=0", path],
                       capture_output=True, text=True)
    rate = int(r.stdout.strip().split("\n")[0] or 0)
    r2 = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "packet=size", "-of", "csv=p=0", path],
                        capture_output=True, text=True)
    size = sum(int(x) for x in r2.stdout.split() if x.isdigit())
    return rate, size


def slim_audio_one(src, cache):
    """One audio file: its cache record {action: opus|keep, kbps, src_s, out_s}, converting it when it isn't there yet."""
    key = sha256_file(src)[:40] + "-" + AUDIO_SETTINGS
    d = os.path.join(cache, "audio")
    os.makedirs(d, exist_ok=True)
    rec_p, out_p = os.path.join(d, key + ".json"), os.path.join(d, key + ".opus")
    if os.path.isfile(rec_p):
        rec = json.load(open(rec_p))
        if rec["action"] == "keep" or os.path.isfile(out_p):
            rec["cached"] = True
            return rec, out_p
    rate, abytes = ff_audio_info(src)
    if not rate:
        return {"action": "keep", "why": "no audio stream"}, None
    frames, err = ff_frames(src, rate)
    if err or not frames:
        return {"action": "keep", "why": "doesn't decode: " + err[:200]}, None
    src_s = frames / rate
    kbps = abytes * 8 / src_s / 1000
    rec = {"action": "keep", "kbps": round(kbps, 1), "src_s": src_s, "src_rate": rate}
    if src_s < OPUS_MIN_S:
        rec["why"] = "a sound effect (%.1f s)" % src_s
    elif kbps > OPUS_ABOVE_KBPS:
        tmp = out_p + ".part%d" % os.getpid()
        # (the audio stream alone: a cover art picture isn't carried; the title and artist tags are)
        r = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-threads", "1", "-i", src, "-map", "0:a:0", "-map_metadata", "0",
                            "-c:a", "libopus", "-b:a", "%dk" % OPUS_KBPS, "-vbr", "on", "-ac", "2", "-ar", "48000", "-f", "opus", tmp],
                           capture_output=True, text=True)
        if r.returncode:
            sys.exit("slim: ffmpeg failed on %s: %s" % (src, r.stderr.strip()[:400]))
        of, err = ff_frames(tmp, 48000)
        if err or not of:
            sys.exit("slim: the Opus copy of %s doesn't decode: %s" % (src, err))
        rec.update(action="opus", out_s=of / 48000, out_bytes=os.path.getsize(tmp))
        if abs(rec["out_s"] - src_s) > DURATION_TOL_S:
            sys.exit("slim: the Opus copy of %s is %.3f s, its source %.3f s" % (src, rec["out_s"], src_s))
        os.replace(tmp, out_p)
    json.dump(rec, open(rec_p + ".tmp", "w"))
    os.replace(rec_p + ".tmp", rec_p)
    return rec, out_p if rec["action"] == "opus" else None


def jpeg_dims(path, b=None):
    """A JPEG's (width, height) from its frame header; None when there's none in its first 64 KB (b: those bytes, not the file)."""
    b = b if b is not None else open(path, "rb").read(1 << 16)
    i = 2
    while i + 9 <= len(b) and b[i] == 0xFF:
        m = b[i + 1]
        if m in (0xD8, 0x01) or 0xD0 <= m <= 0xD7:
            i += 2
            continue
        if 0xC0 <= m <= 0xCF and m not in (0xC4, 0xC8, 0xCC):
            return b[i + 7] << 8 | b[i + 8], b[i + 5] << 8 | b[i + 6]
        i += 2 + (b[i + 2] << 8 | b[i + 3])
    return None


def png_dims(path, b=None):
    b = b if b is not None else open(path, "rb").read(24)
    return (int.from_bytes(b[16:20], "big"), int.from_bytes(b[20:24], "big")) if b[:8] == b"\x89PNG\r\n\x1a\n" else None


def jpeg_sampling(path):
    """The JPEG's components' sampling factors ("2x2,1x1,1x1"), None when it isn't a baseline/progressive YCbCr or grey one."""
    b = open(path, "rb").read(1 << 16)
    i = 2
    while i + 4 <= len(b) and b[i] == 0xFF:
        m = b[i + 1]
        ln = b[i + 2] << 8 | b[i + 3]
        if m in (0xC0, 0xC1, 0xC2):
            nc = b[i + 9]
            if nc not in (1, 3):
                return None
            return ",".join("%dx%d" % (b[i + 11 + 3 * k] >> 4, b[i + 11 + 3 * k] & 15) for k in range(nc))
        if m in (0xD8, 0x01) or 0xD0 <= m <= 0xD7:
            i += 2
            continue
        i += 2 + ln
    return None


def slim_jpeg_one(src, cache):
    """One JPEG: (the smaller copy's path or None, its size)."""
    key = sha256_file(src)[:40] + "-" + JPEG_SETTINGS
    d = os.path.join(cache, "jpeg")
    os.makedirs(d, exist_ok=True)
    out_p, keep_p = os.path.join(d, key + ".jpg"), os.path.join(d, key + ".keep")
    if os.path.isfile(out_p):
        return out_p, os.path.getsize(out_p)
    if os.path.isfile(keep_p):
        return None, 0
    samp = jpeg_sampling(src)
    if samp:
        tmp = out_p + ".part%d" % os.getpid()
        dj = subprocess.Popen(["djpeg", "-pnm", src], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        cj = subprocess.run(["cjpeg", "-quality", str(JPEG_QUALITY), "-sample", samp, "-optimize", "-outfile", tmp], stdin=dj.stdout,
                            capture_output=True)
        dj.stdout.close()
        dj.wait()
        if dj.returncode == 0 and cj.returncode == 0 and os.path.isfile(tmp) and 0 < os.path.getsize(tmp) < os.path.getsize(src):
            os.replace(tmp, out_p)
            return out_p, os.path.getsize(out_p)
        if os.path.exists(tmp):
            os.remove(tmp)
    open(keep_p, "w").close()
    return None, 0


def resolve_ref(tok, text_path, roots, exists):
    """A path named in a list (`tok`, in the text file `text_path`): the bundle file it means, or None. Relative to the list's folder or
    one above it, else to one of `roots` (data/, data/themes/, data/menu_music/, data/ui_sfx/media/, content/)."""
    if tok.startswith("/") or ".." in tok.split("/"):
        return None
    d = os.path.dirname(text_path)
    bases = []
    while True:
        bases.append(d)
        if d in roots or os.path.dirname(d) == d:
            break
        d = os.path.dirname(d)
    for b in bases + roots:
        p = os.path.normpath(os.path.join(b, tok))
        if exists(p):
            return p
    return None


# A file named in a list: a quoted string (TOML), or a bare word (menu_music.txt: "90 launcher.ogg", "info launcher.ogg | ...")
REF_QUOTED = re.compile(r'"([^"\n]+?\.(mp3|ogg|opus|wav))"', re.I)
REF_BARE = re.compile(r'(?:(?<=[\s|=\[,])|^)([^\s"|,\[\]=#]+?\.(mp3|ogg|opus|wav))(?=[\s|,\]]|$)', re.I | re.M)


def comments(s):
    """The (start, end) spans of a list's comments: from a "#" outside a quoted string to the end of its line."""
    out, i, q = [], 0, False
    while i < len(s):
        c = s[i]
        if c == "\n":
            q = False
        elif c == '"':
            q = not q
        elif c == "#" and not q:
            e = s.find("\n", i)
            e = len(s) if e < 0 else e
            out.append((i, e))
            i = e
            continue
        i += 1
    return out


def refs(s, code_only=False):
    """The (start, end, ext) spans of the file names in a list's text: the quoted ones, then the bare words outside them; with
    code_only, none in a comment."""
    spans = [(m.start(1), m.end(1), m.group(2).lower()) for m in REF_QUOTED.finditer(s)]
    taken = [(m.start(), m.end()) for m in REF_QUOTED.finditer(s)]
    for m in REF_BARE.finditer(s):
        if not any(a <= m.start(1) < b for a, b in taken):
            spans.append((m.start(1), m.end(1), m.group(2).lower()))
    if code_only:
        cm = comments(s)
        spans = [x for x in spans if not any(a <= x[0] < b for a, b in cm)]
    return sorted(spans)


def bundle_roots(data, content):
    return [x for x in (data, os.path.join(data, "themes"), os.path.join(data, "menu_music"), os.path.join(data, "ui_sfx", "media"), content)
            if os.path.isdir(x)]


def text_files(data, content):
    for base in (data, content):
        for d, dirs, files in os.walk(base):
            for f in sorted(files):
                if f.lower().endswith(TEXT_EXT):
                    yield os.path.join(d, f)


def ff_window(path, t0, n, rate=48000):
    """`n` mono samples from `t0` seconds of the file, as floats: decoded from its start (no seek: the decoders' own start, the
    encoder delay or the pre-skip dropped as the formats say) at its own rate, then resampled to `rate` by linear interpolation
    (no filter: no delay of its own)."""
    import array
    r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", "stream=sample_rate", "-of", "csv=p=0", path],
                       capture_output=True, text=True)
    sr = int(r.stdout.strip().split("\n")[0])
    t1 = t0 + n / rate + 0.1
    r = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-i", path, "-map", "0:a:0", "-t", "%.6f" % t1, "-ac", "1", "-f", "s16le", "-"],
                       capture_output=True)
    x = array.array("h")
    x.frombytes(r.stdout[:len(r.stdout) // 2 * 2])
    out = []
    for i in range(n):
        u = (t0 + i / rate) * sr
        k = int(u)
        f = u - k
        out.append(x[k] * (1 - f) + x[k + 1] * f if k + 1 < len(x) else 0.0)
    return out


def lag_ms(src, copy, t, span_ms=1.0):
    """Where `copy` lines up with `src` around `t` seconds: the lag (ms, + the copy is late) within +-span_ms that best matches them,
    with its normalised correlation. 0.25 s of each, 48 kHz."""
    import math
    L, W = int(span_ms * 48), 12000
    t0 = max(0.0, t - 0.125)
    a = ff_window(src, t0, W)
    b = ff_window(copy, max(0.0, t0 - L / 48000), W + 2 * L)
    ea = sum(v * v for v in a) or 1.0
    cc = []
    for lg in range(-L, L + 1):
        seg = b[L + lg:L + lg + W]
        cc.append(sum(p * q for p, q in zip(a, seg)) / math.sqrt(ea * (sum(q * q for q in seg) or 1.0)))
    i = max(range(len(cc)), key=lambda k: cc[k])
    sub = float(i)
    if 0 < i < len(cc) - 1:
        y0, y1, y2 = cc[i - 1], cc[i], cc[i + 1]
        dd = y0 - 2 * y1 + y2
        if dd:
            sub = i + 0.5 * (y0 - y2) / dd
    return (sub - L) / 48.0, cc[i]


def chart_first_beat(path):
    """A Rhythm Game chart's song and its first beat (s): its first note, else its first [beats] ms; (song, None) when it has none."""
    with open(path, "rb") as f:
        c = tomllib.load(f)
    ts = []
    for n in c.get("notes", []):
        m = re.match(r"\s*([0-9.]+)ms", str(n))
        if m:
            ts.append(float(m.group(1)))
    if not ts:
        ts = [float(x) for x in c.get("beats", {}).get("ms", [])]
    return c.get("music") or c.get("song", ""), (min(ts) / 1000.0 if ts else None)


def chart_timing(data, content, renamed_by_new):
    """Each chart whose song was converted: its first beat measured on the source and on the Opus copy (lag_ms)."""
    out = {}
    rd = os.path.join(content, "rhythm")
    lib = {}
    if os.path.isfile(os.path.join(content, "songs.toml")):
        with open(os.path.join(content, "songs.toml"), "rb") as f:
            lib = tomllib.load(f).get("song", {})
    for f in sorted(os.listdir(rd)) if os.path.isdir(rd) else []:
        if not f.endswith(".toml") or f in ("studio.toml", "stick.toml"):
            continue
        song, t = chart_first_beat(os.path.join(rd, f))
        if t is None:
            continue
        if song.startswith("song:") and song[5:] in lib:
            p = os.path.normpath(os.path.join(content, lib[song[5:]].get("file", "")))
        else:
            p = resolve_ref(song, os.path.join(rd, f), bundle_roots(data, content), os.path.isfile) or ""
        if p in renamed_by_new:
            lag, corr = lag_ms(renamed_by_new[p], p, t)
            out[f[:-5]] = {"song": os.path.relpath(p, os.path.dirname(data)), "first_beat_s": t, "lag_ms": round(lag, 4), "corr": round(corr, 4)}
    return out


def cmd_slim(data, content, manifest):
    rep = {"audio": {}, "jpeg": {}, "sizes": {}}
    if not slim_on():
        log("slim: off (SM_SHIP_SLIM=0): the originals ship")
        rep["pack"] = cmd_pack(data)
        json.dump(rep, open(manifest, "w"), indent=1)
        return
    from concurrent.futures import ThreadPoolExecutor
    cache = ship_cache()
    os.makedirs(cache, exist_ok=True)
    jobs = int(os.environ.get("SM_SHIP_SLIM_JOBS") or SLIM_JOBS)
    # the audio: every .mp3 and .ogg of the bundle
    audio = []
    for base in (data, content):
        for d, dirs, files in os.walk(base):
            audio += [os.path.join(d, f) for f in sorted(files) if f.lower().endswith(SLIM_AUDIO_EXT)]
    with ThreadPoolExecutor(jobs) as ex:
        res = list(ex.map(lambda p: slim_audio_one(p, cache), audio))
    renamed = {}
    before = after = 0
    kept = []
    for p, (rec, out) in zip(audio, res):
        sz = os.path.getsize(p)
        before += sz
        new = os.path.splitext(p)[0] + ".opus"
        if rec["action"] == "opus" and os.path.exists(new):
            rec = dict(rec, action="keep", why="%s is there already" % os.path.basename(new))
        if rec["action"] != "opus":
            after += sz
            kept.append((os.path.relpath(p, os.path.dirname(data)), rec.get("kbps"), rec.get("why", "at or under %d kbps" % OPUS_ABOVE_KBPS)))
            continue
        shutil.copyfile(out, new)
        os.replace(p, p + ".slim-src")   # (until the charts' timing is measured below)
        after += os.path.getsize(new)
        renamed[os.path.normpath(p)] = new
        rep["audio"][os.path.relpath(new, os.path.dirname(data))] = {"source_name": os.path.basename(p), "kbps": rec["kbps"],
                                                                      "src_s": rec["src_s"], "out_s": rec["out_s"]}
    n_cached = sum(1 for r, _ in res if r.get("cached"))
    log("slim: audio: %d files, %d to Opus %d kbps (%d from the ship cache), %d kept; %s -> %s" % (
        len(audio), len(renamed), OPUS_KBPS, n_cached, len(kept), mb(before), mb(after)))
    sfx = [k for k in kept if k[2].startswith("a sound effect")]
    for rel, kbps, why in kept:
        if not why.startswith("a sound effect"):
            log("slim:   kept %s (%s kbps): %s" % (rel, kbps if kbps is not None else "?", why))
    if sfx:
        log("slim:   kept %d sound effects (under %g s) as they are" % (len(sfx), OPUS_MIN_S))
    rep["sizes"]["audio"] = [before, after]
    # the lists naming them: the bundle's copies rewritten to the new names (relative paths resolved as the app resolves them)
    roots = bundle_roots(data, content)
    old_set = set(renamed)
    exists = lambda p: p in old_set or os.path.isfile(p)
    nref = 0
    for t in text_files(data, content):
        s = open(t, encoding="utf-8", errors="surrogateescape").read()
        out, at, n = [], 0, 0
        for a, b, ext in refs(s):
            if ext not in ("mp3", "ogg"):
                continue
            tok = s[a:b]
            if resolve_ref(tok, t, roots, exists) in renamed:
                out.append(s[at:a] + tok[:-len(ext)] + "opus")
                at = b
                n += 1
        if n:
            out.append(s[at:])
            open(t, "w", encoding="utf-8", errors="surrogateescape").write("".join(out))
            nref += n
            log("slim:   %s: %d names rewritten" % (os.path.relpath(t, os.path.dirname(data)), n))
    log("slim: %d names in the lists rewritten to .opus" % nref)
    # the Rhythm Game's charts on a converted song: the first beat lands where it did (source and copy decoded from their starts)
    rep["charts"] = chart_timing(data, content, {v: k + ".slim-src" for k, v in renamed.items()})
    for key, c in rep["charts"].items():
        log("slim:   chart %s: first beat %.3f s on %s: the copy %+.3f ms from the source (correlation %.3f)" % (
            key, c["first_beat_s"], c["song"], c["lag_ms"], c["corr"]))
    for k in renamed:
        os.remove(k + ".slim-src")
    # WEEB TRASH's photos
    img = os.path.join(data, WEEB, "media", "img")
    jp = []
    if os.path.isdir(img):
        for d, dirs, files in os.walk(img):
            jp += [os.path.join(d, f) for f in sorted(files) if f.lower().endswith((".jpg", ".jpeg"))]
    with ThreadPoolExecutor(jobs) as ex:
        jr = list(ex.map(lambda p: slim_jpeg_one(p, cache), jp))
    jb = ja = nsm = 0
    for p, (out, osz) in zip(jp, jr):
        st = os.stat(p)
        sz = st.st_size
        jb += sz
        if out:
            shutil.copyfile(out, p)
            os.utime(p, (st.st_atime, st.st_mtime))   # (the player's file's time: the pack's index keeps it, and its cache key stays put)
            ja += osz
            nsm += 1
        else:
            ja += sz
    rep["sizes"]["jpeg"] = [jb, ja]
    rep["jpeg"] = {"files": len(jp), "resaved": nsm}
    log("slim: WEEB TRASH img/*.jpg: %d files, %d re-saved at quality %d (smaller), %d kept; %s -> %s" % (
        len(jp), nsm, JPEG_QUALITY, len(jp) - nsm, mb(jb), mb(ja)))
    rep["pack"] = cmd_pack(data)
    json.dump(rep, open(manifest, "w"), indent=1)


# --- the pack: WEEB TRASH's pictures in one file -------------------------------------------------------------------
# A zip of thousands of small files extracts slowly (Windows Explorer above all), so the theme's pictures (bg.png, img/, cut/: every
# file of the staged media/ but its tables) go into data_night/themes/weeb_trash/media.smpack (engine/core/sm_filepack.h: the app reads a
# file missing from media/ there) and their loose copies leave the staging folder. The tables stay loose (a few hundred KB of
# text). The pack is kept in the ship cache by its files' names, sizes, times and contents; the last one built is kept.
PACK_LOOSE = ("art.toml", "faces.toml", "faces_fix.toml", "cut.toml")


def pack_on():
    return os.environ.get("SM_SHIP_PACK", "1") != "0"


def weeb_pack_path(data):
    return os.path.join(data, WEEB, "media" + ".smpack")


def weeb_named(media):
    """Every picture name WEEB TRASH's tables give (as weeb_files, whether or not the file is there), and bg.png."""
    names = {"bg.png"}
    for t in ("art.toml", "cut.toml", "faces.toml", "faces_fix.toml"):
        p = os.path.join(media, t)
        if os.path.isfile(p):
            names.update(s for s in re.findall(r'"([^"\n]+)"', open(p, encoding="utf-8").read())
                         if s.lower().endswith(MEDIA_EXT) and ".." not in s.split("/"))
    return names


def cmd_pack(data):
    media = os.path.join(data, WEEB, "media")
    if not pack_on():
        log("pack: off (SM_SHIP_PACK=0): WEEB TRASH's pictures ship loose")
        return None
    if not os.path.isdir(media):
        log("pack: no %s/media (SM_SHIP_WEEB=0 or no media): no pack" % WEEB)
        return None
    import hashlib
    files = [(n, p) for n, p in smpack.all_files(media) if n not in PACK_LOOSE]
    if not files:
        return None
    h = hashlib.sha256(b"smpack01")
    for n, p in files:
        st = os.stat(p)
        h.update(("%s\0%d\0%d\0" % (n, st.st_size, int(st.st_mtime))).encode("utf-8") + bytes.fromhex(sha256_file(p)))
    key = h.hexdigest()[:40]
    cdir = os.path.join(ship_cache(), "smpack")
    os.makedirs(cdir, exist_ok=True)
    cp = os.path.join(cdir, "weeb_trash-%s.smpack" % key)
    hit = os.path.isfile(cp)
    if not hit:
        smpack.write_pack(cp, files)
        for old in os.listdir(cdir):   # (the last one built is kept: 100 MB each)
            if old.startswith("weeb_trash-") and old != os.path.basename(cp):
                os.remove(os.path.join(cdir, old))
    out = weeb_pack_path(data)
    shutil.copyfile(cp, out)
    ix = smpack.read_index(out)
    if sorted(e[0] for e in ix) != sorted(n for n, _ in files):
        sys.exit("pack: %s doesn't hold the staged files" % out)
    for n, p in files:
        os.remove(p)
    for d, dirs, fs in os.walk(media, topdown=False):
        if d != media and not os.listdir(d):
            os.rmdir(d)
    size = os.path.getsize(out)
    log("pack: WEEB TRASH: %d pictures into %s (%s%s); the tables loose" % (
        len(files), os.path.relpath(out, os.path.dirname(data)), mb(size), ", from the ship cache" if hit else ""))
    return {"pack": os.path.relpath(out, os.path.dirname(data)), "files": len(files), "bytes": size, "cached": hit}


def check_weeb(data):
    """Every picture WEEB TRASH's tables name (and bg.png) is in the bundle, loose or in its pack; the pack reads back whole; nothing
    is both (a stale loose copy over the pack)."""
    media = os.path.join(data, WEEB, "media")
    pk = weeb_pack_path(data)
    fails = []
    if not os.path.isdir(media):
        return fails
    packed = {}
    if os.path.isfile(pk):
        try:
            packed = {e[0]: e for e in smpack.read_index(pk)}
        except ValueError as e:
            return ["%s: %s" % (os.path.relpath(pk, data), e)]
    names = weeb_named(media)
    loose = {n for n in names if os.path.isfile(os.path.join(media, n))}
    missing = sorted(n for n in names if n not in loose and n not in packed)
    both = sorted(n for n in loose if n in packed)
    log("  WEEB TRASH: %d pictures named, %d in the pack (%s), %d loose, %d not there" % (
        len(names), len(names & packed.keys()), mb(os.path.getsize(pk)) if packed else "none", len(loose), len(missing)))
    fails += ["WEEB TRASH: %s is named but neither loose nor in the pack" % n for n in missing[:20]]
    fails += ["WEEB TRASH: %s is loose and in the pack" % n for n in both[:20]]
    return fails


def weeb_head(data, name, packed, n=1 << 16):
    """The first n bytes of WEEB TRASH's media file `name`, loose or packed (None: neither)."""
    p = os.path.join(data, WEEB, "media", name)
    if os.path.isfile(p):
        return open(p, "rb").read(n)
    e = packed.get(name)
    if not e:
        return None
    with open(weeb_pack_path(data), "rb") as f:
        f.seek(e[1])
        return f.read(min(n, e[2]))


# --- the night pack: night mode's share of a staged bundle in a folder of its own -------------------------------------
#
# FRONTEND §3.10 "The night pack": the app offers night mode only when data_night/ (with its night.toml) is beside its data/.
# After the slim step the staged bundle holds everything; `nightsplit` moves what only night mode uses into a data_night/
# staging folder with data/'s sub-paths (content's songs under data_night/content/), and the check step's `--night` proves the
# day bundle has none of it and still works, and the night folder holds exactly that list.

README_NIGHT = """smashengine night pack
======================

This folder, data_night, holds what only night mode uses: the night-only themes (Downward Spiral DMCA, WEEB TRASH, MLG 420
BLAZE IT, Rhythm Game), the night menu songs, the night victory screen's tables and voices, and the songs only night mode
plays. Without it the game runs in day mode only and the NIGHT button is hidden.

Where to put it (beside the game's data folder; nothing else to do, the game finds it the next time it starts):

  macOS     inside the app: right-click smashengine.app, Show Package Contents, open Contents/Resources and put
            data_night there, beside data.
  Windows   in the game's folder, beside data (next to smashengine.exe).
  Linux     in the game's folder, beside data (next to the smashengine program).

The folder's night.toml marks it as the night pack: keep it. A night pack from another release may not match the game: use
the one released with your version. In a LAN room, if anyone in the room has no night pack the room stays in day mode.
"""


def night_themes(data):
    """The staged data/themes folders whose theme.toml says night_only = true."""
    out = []
    td = os.path.join(data, "themes")
    for t in sorted(os.listdir(td)) if os.path.isdir(td) else []:
        f = os.path.join(td, t, "theme.toml")
        if os.path.isfile(f):
            with open(f, "rb") as fp:
                if tomllib.load(fp).get("night_only") is True:
                    out.append(t)
    return out


def menu_night_files(data):
    """menu_music.txt's `night` groups' files (and each one's art beside it), as the staged data/menu_music names them."""
    p = os.path.join(data, "menu_music.txt")
    out = []
    for line in open(p, encoding="utf-8") if os.path.isfile(p) else []:
        w = line.split("#", 1)[0].split()
        if len(w) >= 3 and w[1] == "night" and w[0].isdigit():
            for f in w[2:]:
                out.append(f)
                out.append(os.path.splitext(f)[0] + ".jpg")
    return out


def night_inventory(data, content):
    """What only night mode uses in a staged bundle: paths relative to the bundle's root folder of data/ and content/ ("data/...",
    "content/..."), each a file. Night-only: the night-only themes' folders, victory/night/, victory/voice/, the night menu songs,
    and the content folder's library songs (with their art) that only night things name: the night playlist, a night-only theme,
    the night victory screen's tables, the Rhythm Game's charts (the Rhythm Game is a night-only theme)."""
    files = []

    def walk(base, rel):
        for d, _, fs in os.walk(os.path.join(base, rel)):
            for f in fs:
                files.append(os.path.relpath(os.path.join(d, f), os.path.dirname(base)))

    nt = night_themes(data)
    for t in nt:
        walk(data, os.path.join("themes", t))
    for rel in (os.path.join("victory", "night"), os.path.join("victory", "voice")):
        walk(data, rel)
    for f in menu_night_files(data):
        if os.path.isfile(os.path.join(data, "menu_music", f)):
            files.append(os.path.join(os.path.basename(data), "menu_music", f))
    # the library songs: who names each (song_users, as the content step) and whether all of them are night ones
    sp = os.path.join(content, "songs.toml")
    if os.path.isfile(sp):
        with open(sp, "rb") as f:
            lib = tomllib.load(f).get("song", {})
        playlist = []
        if os.path.isfile(os.path.join(content, "playlist.toml")):
            with open(os.path.join(content, "playlist.toml"), "rb") as f:
                playlist = [x for v in tomllib.load(f).values() if isinstance(v, list) for x in v]
        night_dirs = [os.path.join("data", "themes", t) for t in nt] + [os.path.join("data", "victory", "night"), os.path.join("content", "rhythm")]
        texts = []
        for base, tag in ((data, "data"), (content, "content")):
            for d, dirs, fs in os.walk(base):
                dirs[:] = [x for x in dirs if not x.startswith(".") and x != "media"]
                for f in fs:
                    if f.endswith(".toml") and f not in ("songs.toml", "playlist.toml"):
                        rel = os.path.join(tag, os.path.relpath(os.path.join(d, f), base))
                        texts.append((rel, open(os.path.join(d, f), encoding="utf-8", errors="replace").read()))
        # (a content-folder theme is night-only by its own flag)
        for rel, t in texts:
            if rel.startswith("content" + os.sep) and rel.endswith(os.sep + "theme.toml") and re.search(r"(?m)^\s*night_only\s*=\s*true", t):
                night_dirs.append(os.path.dirname(rel))
        for sid, song in sorted(lib.items()):
            why = song_users(sid, song, texts, playlist)
            if not why:
                continue
            night = all(w == "night playlist" or any(w == x or w.startswith(x + os.sep) for x in night_dirs) for w in why)
            if not night:
                continue
            for k in ("file", "art"):
                v = song.get(k)
                if isinstance(v, str) and v and os.path.isfile(os.path.join(content, v)):
                    files.append(os.path.join(os.path.basename(content), os.path.normpath(v)))
    return sorted(set(files))


def cmd_nightsplit(data, content, night, listing):
    """Moves night_inventory's files out of the staged bundle into NIGHT (data/'s sub-paths; content's under NIGHT/content/), with
    the manifest and README_NIGHT.txt; the list into LISTING (JSON) for the check."""
    root = os.path.dirname(data)
    if os.path.basename(data) != "data" or os.path.dirname(content) != root or os.path.basename(content) != "content":
        sys.exit("nightsplit: DATA and CONTENT must be the bundle's data/ and content/ side by side")
    inv = night_inventory(data, content)
    if os.path.exists(night):
        shutil.rmtree(night)
    os.makedirs(night)
    size = 0
    by = {}
    for rel in inv:
        top, _, sub = rel.partition(os.sep)
        dst = os.path.join(night, sub) if top == "data" else os.path.join(night, "content", sub)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.move(os.path.join(root, rel), dst)
        n = os.path.getsize(dst)
        size += n
        k = sub.split(os.sep)[0] if top == "data" else "content/" + sub.split(os.sep)[0]
        if k == "themes":
            k = "themes/" + sub.split(os.sep)[1]
        by.setdefault(k, [0, 0])
        by[k][0] += 1
        by[k][1] += n
    for d, dirs, fs in os.walk(root, topdown=False):   # (folders the move emptied)
        if d != root and not os.listdir(d) and (d.startswith(data + os.sep) or d.startswith(content + os.sep)):
            os.rmdir(d)
    shutil.copyfile(os.path.join(REPO, NIGHT_DIR, NIGHT_MANIFEST), os.path.join(night, NIGHT_MANIFEST))
    open(os.path.join(night, "README_NIGHT.txt"), "w", encoding="utf-8").write(README_NIGHT)
    json.dump({"files": inv, "bytes": size}, open(listing, "w"), indent=1)
    for k, (n, b) in sorted(by.items(), key=lambda kv: -kv[1][1]):
        log("nightsplit: %-40s %5d files %10s" % (k, n, mb(b)))
    log("nightsplit: %d files, %s, into %s" % (len(inv), mb(size), night))


STORED_EXT = MEDIA_EXT + (".smpack",)   # (already compressed, or a pack of such: stored in the night zip, not deflated)


def cmd_nightzip(night, zpath):
    """The night pack's zip: its top folder data_night/ (NIGHT's files under it), media stored, text deflated."""
    import zipfile
    tmp = zpath + ".part"
    n = 0
    with zipfile.ZipFile(tmp, "w") as z:
        for d, dirs, fs in os.walk(night):
            dirs.sort()
            for f in sorted(fs):
                p = os.path.join(d, f)
                arc = NIGHT_DIR + "/" + os.path.relpath(p, night).replace(os.sep, "/")
                z.write(p, arc, zipfile.ZIP_STORED if f.lower().endswith(STORED_EXT) else zipfile.ZIP_DEFLATED)
                n += 1
    os.replace(tmp, zpath)
    log("nightzip: %d files into %s (%s)" % (n, zpath, mb(os.path.getsize(zpath))))


def night_check(bundle, data, content, night, listing):
    """The day bundle against the night pack nightsplit made: none of its files left in the bundle, the night folder exactly the
    list (and its manifest and README), the manifest of the format the app wants, WEEB TRASH's pictures whole in it."""
    fails = []
    want = json.load(open(listing))["files"]
    root = os.path.dirname(data)
    left = [r for r in want if os.path.exists(os.path.join(root, r))]
    fails += ["the day bundle still has the night pack's %s" % r for r in left[:20]]
    again = night_inventory(data, content)
    fails += ["the day bundle has a night-only file: %s" % r for r in again[:20]]
    have = set()
    for d, _, fs in os.walk(night):
        for f in fs:
            have.add(os.path.relpath(os.path.join(d, f), night))
    exp = {os.path.join(*r.split(os.sep)[1:]) if r.startswith("data" + os.sep) else os.path.join("content", *r.split(os.sep)[1:]) for r in want}
    exp |= {NIGHT_MANIFEST, "README_NIGHT.txt"}
    fails += ["the night pack lacks %s" % x for x in sorted(exp - have)[:20]]
    fails += ["the night pack has %s, not in the list" % x for x in sorted(have - exp)[:20]]
    m = re.search(r"(?m)^format\s*=\s*(\d+)", open(os.path.join(night, NIGHT_MANIFEST), encoding="utf-8").read()) if os.path.isfile(os.path.join(night, NIGHT_MANIFEST)) else None
    fmt = re.search(r"#define SM_NIGHT_PACK_FORMAT (\d+)", open(os.path.join(REPO, "engine", "core", "sm_path.h"), encoding="utf-8").read())
    if not m or not fmt or m.group(1) != fmt.group(1):
        fails.append("the night pack's night.toml isn't format %s (sm_path.h)" % (fmt.group(1) if fmt else "?"))
    fails += check_weeb(night)
    size = sum(os.path.getsize(os.path.join(night, x)) for x in have)
    log("  night pack: %d files, %s (the list: %d)" % (len(have), mb(size), len(want)))
    return fails


# --- macOS dylibs --------------------------------------------------------------------------------------------------

def otool_deps(path):
    out = subprocess.run(["otool", "-L", path], check=True, capture_output=True, text=True).stdout.split("\n")[1:]
    deps = [l.strip().split(" (")[0] for l in out if l.strip()]
    if path.endswith(".dylib") and deps:
        deps = deps[1:]   # (a dylib's first line is its own id)
    return deps


def rpaths(path):
    out = subprocess.run(["otool", "-l", path], check=True, capture_output=True, text=True).stdout.split("\n")
    rp = []
    for i, l in enumerate(out):
        if "cmd LC_RPATH" in l:
            for k in range(i + 1, min(i + 4, len(out))):
                m = re.match(r"\s*path (.*) \(offset", out[k])
                if m:
                    rp.append(m.group(1))
    return rp


def is_system(dep):
    return dep.startswith("/System/") or dep.startswith("/usr/lib/")


def resolve(dep, binary, rps):
    if dep.startswith("@rpath/"):
        for r in rps:
            r = r.replace("@loader_path", os.path.dirname(binary)).replace("@executable_path", os.path.dirname(binary))
            p = os.path.join(r, dep[7:])
            if os.path.exists(p):
                return os.path.realpath(p)
        return None
    if dep.startswith("@loader_path/") or dep.startswith("@executable_path/"):
        p = os.path.join(os.path.dirname(binary), dep.split("/", 1)[1])
        return os.path.realpath(p) if os.path.exists(p) else None
    return os.path.realpath(dep) if os.path.exists(dep) else None


def cmd_macdeps(app):
    macos = os.path.join(app, "Contents/MacOS")
    fw = os.path.join(app, "Contents/Frameworks")
    os.makedirs(fw, exist_ok=True)
    exes = [os.path.join(macos, f) for f in sorted(os.listdir(macos))]
    copied = {}            # name in Frameworks -> source path
    todo = [(e, rpaths(e)) for e in exes]
    seen = set()
    while todo:
        b, rps = todo.pop()
        for dep in otool_deps(b):
            if is_system(dep):
                continue
            name = os.path.basename(dep)
            if name in copied:
                continue
            src = resolve(dep, b, rps + rpaths(b))
            if not src:
                sys.exit("macdeps: %s needs %s, not found" % (b, dep))
            dst = os.path.join(fw, name)
            shutil.copy2(src, dst)
            os.chmod(dst, 0o755)
            copied[name] = src
            if dst not in seen:
                seen.add(dst)
                todo.append((dst, rpaths(src)))
    log("macdeps: %d dylibs into Contents/Frameworks: %s" % (len(copied), " ".join(sorted(copied))))
    libs = [os.path.join(fw, n) for n in sorted(copied)]
    for b in exes + libs:
        args = []
        if b in libs:
            args += ["-id", "@rpath/" + os.path.basename(b)]
        for dep in otool_deps(b):
            if not is_system(dep) and os.path.basename(dep) in copied and dep != "@rpath/" + os.path.basename(dep):
                args += ["-change", dep, "@rpath/" + os.path.basename(dep)]
        for r in rpaths(b):
            args += ["-delete_rpath", r]
        args += ["-add_rpath", "@executable_path/../Frameworks" if b in exes else "@loader_path"]
        subprocess.run(["install_name_tool"] + args + [b], check=True, capture_output=True)
    for b in libs + exes:
        subprocess.run(["codesign", "--force", "--sign", "-", "--timestamp=none", b], check=True, capture_output=True)
    subprocess.run(["codesign", "--force", "--sign", "-", "--timestamp=none", app], check=True, capture_output=True)
    bad = []
    for b in exes + libs:
        for dep in otool_deps(b):
            if dep.startswith("/opt/") or dep.startswith("/usr/local/") or dep.startswith("/tmp/") or dep.startswith("/Users/") \
                    or (dep.startswith("/") and not is_system(dep)):
                bad.append("%s -> %s" % (os.path.basename(b), dep))
        for r in rpaths(b):
            if not r.startswith("@"):
                bad.append("%s rpath %s" % (os.path.basename(b), r))
    if bad:
        sys.exit("macdeps: still outside the bundle:\n  " + "\n  ".join(bad))
    v = subprocess.run(["codesign", "--verify", "--deep", "--strict", app], capture_output=True, text=True)
    if v.returncode:
        sys.exit("macdeps: codesign --verify failed: %s" % v.stderr)
    log("macdeps: otool -L clean (no /opt/homebrew, no build tree), signed ad hoc, codesign --verify OK")


# --- check ---------------------------------------------------------------------------------------------------------

KINDS = [("images", (".png", ".jpg", ".jpeg", ".bmp", ".tga", ".webp", ".gif", ".svg")),
         ("audio", (".wav", ".mp3", ".ogg", ".opus", ".flac", ".m4a")),
         ("video", (".mp4", ".webm", ".mkv", ".mov")),
         ("tables and text", (".toml", ".txt", ".md", ".tsv", ".json", ".bgp", ".params", ".plist", ".LICENSE", ".glsl", ".frag", ".vert")),
         ("fonts", (".ttf", ".otf", ".ttc")),
         ("programs and libraries", (".exe", ".dll", ".dylib", ".so"))]


def kind_of(path):
    low = path.lower()
    for k, exts in KINDS:
        if low.endswith(exts):
            return k
    if os.access(path, os.X_OK) and "." not in os.path.basename(path):
        return "programs and libraries"
    return "other"


def cmd_check(bundle, data, content, exe=None, slim=None, night=None, night_list=None):
    lo = leave_out()
    nroots = [x for x in (night, os.path.join(night, "themes") if night else None, os.path.join(night, "menu_music") if night else None,
                          os.path.join(night, "content") if night else None) if x and os.path.isdir(x)]   # (the night pack's, with --night)
    ncontent = os.path.join(night, "content") if night else None

    def in_content(rel):   # a content file, in content/ or the night pack's content/
        return os.path.isfile(os.path.join(content, rel)) or bool(ncontent and os.path.isfile(os.path.join(ncontent, rel)))
    kinds, top = {}, {}
    fails = []
    for d, dirs, files in os.walk(bundle):
        for f in files:
            p = os.path.join(d, f)
            rel = os.path.relpath(p, bundle)
            s = os.path.getsize(p) if not os.path.islink(p) else 0
            k = kind_of(p)
            kinds.setdefault(k, [0, 0])
            kinds[k][0] += 1
            kinds[k][1] += s
            if rel.lower().endswith(NEVER_EXT) or NEVER_RE.search(rel):
                fails.append("never-shipped file: " + rel)
        for x in dirs:
            if x == ".git":
                fails.append("a .git folder: " + os.path.relpath(os.path.join(d, x), bundle))
    # every theme's background preset (theme.toml `background = "<backdrop>@<preset>"`) is in the bundle's data/css/bg/
    # (an untracked preset never ships: 0.3.0's Brawl theme named one it lacked)
    for tdir in (os.path.join(data, "themes"), content) + ((os.path.join(night, "themes"),) if night else ()):
        for d, _dirs, files in os.walk(tdir) if os.path.isdir(tdir) else []:
            if "theme.toml" not in files:
                continue
            m = re.search(r'(?m)^\s*background\s*=\s*"[^"@]*@([^"]+)"', open(os.path.join(d, "theme.toml"), encoding="utf-8", errors="replace").read())
            if m and not os.path.isfile(os.path.join(data, "css", "bg", m.group(1) + ".bgp")):
                fails.append("%s names the background preset %s, not in data/css/bg/" % (os.path.relpath(os.path.join(d, "theme.toml"), bundle), m.group(1)))
    for name, sub in (("data", data), ("content", content)):
        for e in sorted(os.listdir(sub)) if os.path.isdir(sub) else []:
            p = os.path.join(sub, e)
            n = s = 0
            if os.path.isdir(p):
                for d, _, files in os.walk(p):
                    for f in files:
                        n += 1
                        s += os.path.getsize(os.path.join(d, f))
            else:
                n, s = 1, os.path.getsize(p)
            top["%s/%s" % (name, e)] = (n, s)
    log("check: %s" % bundle)
    for k, (n, s) in sorted(kinds.items(), key=lambda kv: -kv[1][1]):
        log("  %-24s %6d files %10s" % (k, n, mb(s)))
    log("  by folder:")
    for k, (n, s) in sorted(top.items(), key=lambda kv: -kv[1][1]):
        if s >= 1e6:
            log("    %-38s %6d files %10s" % (k, n, mb(s)))
    # the left-out paths
    for p in lo["data"]:
        if os.path.exists(os.path.join(data, p)):
            fails.append("left-out data path is in the bundle: data/" + p)
    for key in lo["chart"]:
        for suf in (".toml", ".takes"):
            if os.path.exists(os.path.join(content, "rhythm", key + suf)):
                fails.append("left-out chart is in the bundle: content/rhythm/%s%s" % (key, suf))
    for d, dirs, files in os.walk(content):
        for x in dirs + files:
            rel = os.path.relpath(os.path.join(d, x), content)
            if any(fnmatch.fnmatch(rel, p) or ("/" not in p and fnmatch.fnmatch(x, p)) for p in lo["content"]):
                fails.append("left-out content path is in the bundle: content/" + rel)
    for p in package_exclude_list(REPO):
        for top, base in (("data/", data), (NIGHT_DIR + "/", night)):
            if base and p.startswith(top) and os.path.exists(os.path.join(base, p[len(top):])):
                fails.append("package_exclude.py path is in the bundle: " + p)
    if not weeb_on() and os.path.exists(os.path.join(data, WEEB, "media")):
        fails.append("SM_SHIP_WEEB=0 but %s/media is in the bundle" % WEEB)
    if not weeb_on() and os.path.exists(weeb_pack_path(data)):
        fails.append("SM_SHIP_WEEB=0 but %s is in the bundle" % os.path.relpath(weeb_pack_path(data), data))
    fails += check_weeb(data)
    if not os.path.isfile(os.path.join(data, "fighters.toml")):
        fails.append("no data/fighters.toml")
    # the label lists Ultimate's preparation copies (engine/frontend/ultprep.c: the app downloads nothing)
    for p in ("ParamLabels.csv", "ultimate_labels/lua_const.rs", "ultimate_labels/Hashes"):
        if not os.path.isfile(os.path.join(data, p)):
            fails.append("no data/" + p + " (Ultimate's label lists)")
    if not os.path.isfile(os.path.join(content, "songs.toml")):
        fails.append("no content/songs.toml")
    # the charts the song select will list (rhgame.c rhg_scan: a chart whose song is in the library and on disk)
    with open(os.path.join(content, "songs.toml"), "rb") as f:
        lib = tomllib.load(f).get("song", {})
    listed = []
    rd = os.path.join(content, "rhythm")
    for f in sorted(os.listdir(rd)) if os.path.isdir(rd) else []:
        if not f.endswith(".toml") or f in ("studio.toml", "stick.toml"):
            continue
        with open(os.path.join(rd, f), "rb") as fp:
            c = tomllib.load(fp)
        s = c.get("song", "")
        ok = (c.get("music") and in_content(c["music"])) or (s.startswith("song:") and s[5:] in lib and in_content(lib[s[5:]]["file"]))
        if ok:
            listed.append(f[:-5])
    log("  the Rhythm Game's charts with their songs here (%d): %s" % (len(listed), " ".join(listed)))
    for key in lo["chart"]:
        if key in listed:
            fails.append("the song select would list %s" % key)
    missing = [sid for sid, s in lib.items() if not in_content(s.get("file", ""))]
    if missing:
        fails.append("library songs without their file: " + " ".join(missing))
    # every sound a list names is there (the slim step's renames included), comments aside
    roots, nnamed, unnamed = bundle_roots(data, content) + nroots, 0, []
    for t in text_files(data, content):
        s = open(t, encoding="utf-8", errors="replace").read()
        for a, b, ext in refs(s, code_only=True):
            nnamed += 1
            if not resolve_ref(s[a:b], t, roots, os.path.isfile):
                unnamed.append("%s: %s" % (os.path.relpath(t, bundle), s[a:b]))
    log("  the sound files the lists name: %d, %d not there" % (nnamed, len(unnamed)))
    fails += ["a list names a sound that isn't there: " + u for u in unnamed]
    if night:
        fails += night_check(bundle, data, content, night, night_list)
    if slim:
        fails += check_slim(bundle, data, content, slim, night)
    if exe:
        # (with --night: the day bundle as shipped says the pack is absent; then with the pack beside its data/, found)
        fails += launch(exe, content, len(lib), slim_menu_song(data), expect=[(r"night pack: absent", "the day bundle's app says the night pack is absent")] if night else None)
        if night:
            link = os.path.join(os.path.dirname(data), NIGHT_DIR)
            if os.path.lexists(link):
                fails.append("%s is already there" % link)
            else:
                os.symlink(os.path.abspath(night), link)
                try:
                    fails += launch(exe, content, len(lib), None, expect=[(r"night pack: found, \d+ files", "with the night pack beside data/ the app finds it")])
                finally:
                    os.remove(link)
    if fails:
        log("check: FAILED")
        for f in fails:
            log("  " + f)
        sys.exit(1)
    log("check: OK")


def check_slim(bundle, data, content, manifest, night=None):
    """The slim step's files: each decodes (ffmpeg, no error), its length within DURATION_TOL_S of its source's; no .mp3/.ogg it
    replaced left beside it; the charts' first beats where they were."""
    fails = []
    rep = json.load(open(manifest))
    root = os.path.dirname(data)
    worst = 0.0
    from concurrent.futures import ThreadPoolExecutor
    items = sorted(rep.get("audio", {}).items())

    def where(rel):   # (a converted file the night split moved: data/X -> night/X, content/X -> night/content/X)
        p = os.path.join(root, rel)
        if night and not os.path.exists(p):
            top, _, sub = rel.partition("/")
            q = os.path.join(night, sub) if top == "data" else os.path.join(night, "content", sub)
            if os.path.exists(q):
                return q
        return p
    with ThreadPoolExecutor(SLIM_JOBS) as ex:
        res = list(ex.map(lambda kv: ff_frames(where(kv[0]), 48000), items))
    for (rel, r), (fr, err) in zip(items, res):
        p = where(rel)
        if not os.path.isfile(p):
            fails.append("slim: %s isn't in the bundle" % rel)
            continue
        if err or not fr:
            fails.append("slim: %s doesn't decode: %s" % (rel, err[:200]))
            continue
        d = abs(fr / 48000 - r["src_s"])
        worst = max(worst, d)
        if d > DURATION_TOL_S:
            fails.append("slim: %s is %.3f s, its source %.3f s" % (rel, fr / 48000, r["src_s"]))
        if os.path.exists(os.path.join(os.path.dirname(p), r["source_name"])):
            fails.append("slim: %s's source %s is still beside it" % (rel, r["source_name"]))
    for kind, (b, a) in sorted(rep.get("sizes", {}).items()):
        log("  slim: %-6s %10s -> %10s" % (kind, mb(b), mb(a)))
    log("  slim: %d Opus files decode, lengths within %.1f ms of their sources" % (len(items), worst * 1e3))
    # WEEB TRASH's masks are joined with their decoded pictures (weebcut.h): each picture is still its mask's size (a few ".jpg" are
    # PNGs: those are never re-saved)
    if night and not os.path.isdir(os.path.join(data, WEEB)) and os.path.isdir(os.path.join(night, WEEB)):
        data = night   # (WEEB TRASH is the night pack's: its masks and pictures checked there)
    cut = os.path.join(data, WEEB, "media", "cut.toml")
    if rep.get("jpeg", {}).get("resaved") and os.path.isfile(cut):
        media = os.path.dirname(cut)
        with open(cut, "rb") as f:
            pairs = [(k, v[0]) for k, v in tomllib.load(f).get("cut", {}).items() if isinstance(v, list) and v and v[0].endswith(".mask.png")]
        pk = weeb_pack_path(data)
        packed = {e[0]: e for e in smpack.read_index(pk)} if os.path.isfile(pk) else {}
        heads = {n: weeb_head(data, n, packed) for kv in pairs for n in kv}
        bad = [k for k, m in pairs if heads[k] is not None and heads[m] is not None
               and (jpeg_dims(None, heads[k]) or png_dims(None, heads[k][:24])) != png_dims(None, heads[m][:24])]
        log("  slim: WEEB TRASH: %d pictures with a mask, %d not the mask's size" % (len(pairs), len(bad)))
        fails += ["slim: %s isn't its mask's size" % k for k in bad[:20]]
    for key, c in sorted(rep.get("charts", {}).items()):
        ok = abs(c["lag_ms"]) <= 0.5 and c["corr"] >= 0.9
        log("  slim: chart %s: first beat %.3f s, the copy %+.3f ms from the source (correlation %.3f)%s" % (
            key, c["first_beat_s"], c["lag_ms"], c["corr"], "" if ok else ": MOVED"))
        if not ok:
            fails.append("slim: chart %s's first beat moved on %s (%+.3f ms, correlation %.3f)" % (key, c["song"], c["lag_ms"], c["corr"]))
    return fails


def slim_menu_song(data):
    """A menu song the slim step converted (menu_music.txt names it as .opus), for the launch to play; None when there's none."""
    p = os.path.join(data, "menu_music.txt")
    if not os.path.isfile(p):
        return None
    for line in open(p, encoding="utf-8"):
        for w in line.split("#", 1)[0].split():
            if w.lower().endswith(".opus") and os.path.isfile(os.path.join(data, "menu_music", w)):
                return w
    return None


def launch(exe, content, nsongs, song=None, expect=None):
    """The bundled app started headless: a screenshot, its log read for the data and content folders it found (and `expect`'s
    (regex, what) lines, each a failure when the log lacks it)."""
    fails = []
    tmp = tempfile.mkdtemp(prefix="ship_check_", dir=os.environ.get("SM_SHIP_SCRATCH") or None)
    try:
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"), SDL_JOYSTICK_HIDAPI="0")
        env.pop("SM_THEMES_DIR", None)
        shot = os.path.join(tmp, "shot.png")
        cmd = [exe, "--headless", "--no-pads", "--log-dir", os.path.join(tmp, "logs"), "--screenshot", shot]
        log("check: launching %s" % " ".join(cmd))
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=600)
        out = r.stdout + r.stderr
        for d, _, files in os.walk(os.path.join(tmp, "logs")):
            for f in files:
                out += open(os.path.join(d, f), encoding="utf-8", errors="replace").read()
        lines = [l for l in out.split("\n") if re.search(r"themes: \d+ from|songs:|data:|sm_cache|rhythm game|night pack|error|refused", l)]
        for rx, what in expect or []:
            if re.search(rx, out):
                log("check: %s" % what)
            else:
                fails.append("not so: " + what)
        for l in lines[:20]:
            log("    | " + l.strip()[:220])
        if r.returncode != 0:
            fails.append("the app exited %d" % r.returncode)
        if not os.path.isfile(shot) or os.path.getsize(shot) < 1000:
            fails.append("no screenshot")
        else:
            log("check: screenshot %s bytes" % os.path.getsize(shot))
        m = re.search(r"themes: (\d+) from (\S+) and (\S+)", out)
        real = os.path.realpath(content)
        if not m:
            fails.append("the app's log has no themes line")
        elif os.path.realpath(m.group(2)) != real:
            fails.append("the app's content folder is %s, not the bundle's %s" % (m.group(2), real))
        else:
            log("check: the app's content folder is the bundle's (%s themes there and in its data/)" % m.group(1))
        if "songs: " in out and "songs.toml:" in out:
            fails.append("the app could not read the content folder's songs.toml")
        if song:
            fails += launch_song(exe, env, tmp, song)
    finally:
        if os.environ.get("SM_SHIP_KEEP_CHECK") != "1":
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            log("check: kept %s" % tmp)
    return fails


def wav_rms_db(path, last_s):
    """A WAV's length (s) and the level (dBFS RMS) of its last `last_s` seconds: 16-bit PCM or 32-bit float."""
    import array
    import math
    b = open(path, "rb").read()
    i, fmt, bits, rate, ch, data = 12, 0, 0, 0, 0, b""
    while i + 8 <= len(b):
        cid, ln = b[i:i + 4], int.from_bytes(b[i + 4:i + 8], "little")
        if cid == b"fmt ":
            fmt, ch = int.from_bytes(b[i + 8:i + 10], "little"), int.from_bytes(b[i + 10:i + 12], "little")
            rate, bits = int.from_bytes(b[i + 12:i + 16], "little"), int.from_bytes(b[i + 22:i + 24], "little")
        elif cid == b"data":
            data = b[i + 8:i + 8 + ln]
        i += 8 + ln + (ln & 1)
    if not ch or not rate or not data or (fmt, bits) not in ((1, 16), (3, 32)):
        return 0.0, -100.0
    x = array.array("h" if fmt == 1 else "f")
    x.frombytes(data[:len(data) // x.itemsize * x.itemsize])
    full = 32768.0 if fmt == 1 else 1.0
    tail = x[-int(last_s * rate) * ch:]
    ms = sum(v * v for v in tail) / max(1, len(tail)) / (full * full)
    return len(x) / ch / rate, (10 * math.log10(ms) if ms > 0 else -100.0)


def launch_song(exe, env, tmp, song):
    """The bundled app again, the shell's sound rendered offline into a WAV ($SM_MENU_SONG: a converted song; the shell-nav's 4 s, then
    the screenshot's 4 s, in which the song starts): its log says the song started, and the render's last 3 s aren't silent.
    Nothing is heard (the dummy audio driver; an offline render)."""
    fails = []
    wav = os.path.join(tmp, "menu_song.wav")
    cmd = [exe, "--headless", "--no-pads", "--log-dir", os.path.join(tmp, "logs2"), "--screenshot", os.path.join(tmp, "shot2.png"),
           "--audio-wav", wav, "--shell-nav", "audio:4000"]
    log("check: playing %s: SM_MENU_SONG=%s %s" % (song, song, " ".join(cmd)))
    r = subprocess.run(cmd, env=dict(env, SM_MENU_SONG=song), capture_output=True, text=True, timeout=600)
    out = r.stdout + r.stderr
    for d, _, files in os.walk(os.path.join(tmp, "logs2")):
        for f in files:
            out += open(os.path.join(d, f), encoding="utf-8", errors="replace").read()
    m = re.search(r"menu music: (\S+) started \(([0-9.]+) ms\)", out)
    if r.returncode != 0:
        fails.append("the app (playing %s) exited %d" % (song, r.returncode))
    if not m or m.group(1) != song:
        fails.append("the app didn't start the menu song %s%s" % (song, " (it started %s)" % m.group(1) if m else ""))
    else:
        log("check: the app started %s (%s ms to open it)" % (song, m.group(2)))
    if not os.path.isfile(wav):
        fails.append("no WAV render of %s" % song)
    else:
        secs, db = wav_rms_db(wav, 3.0)
        log("check: its render: %.2f s, the last 3 s at %.1f dBFS RMS" % (secs, db))
        if secs < 3.5 or db < -45.0:
            fails.append("the render of %s is silent or short (%.2f s, %.1f dBFS)" % (song, secs, db))
    return fails


def main():
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    c = a[0]
    if c == "data" and len(a) == 3:
        cmd_data(a[1], a[2])
    elif c == "media" and len(a) == 3:
        cmd_media(a[1], a[2])
    elif c == "content" and len(a) == 4:
        cmd_content(a[1], a[2], a[3])
    elif c == "macdeps" and len(a) == 2:
        cmd_macdeps(a[1])
    elif c == "slim" and len(a) == 4:
        cmd_slim(a[1], a[2], a[3])
    elif c == "check" and len(a) >= 4 and len(a) % 2 == 0 and all(x in ("--exe", "--slim", "--night", "--night-list") for x in a[4::2]):
        opt = dict(zip(a[4::2], a[5::2]))
        if ("--night" in opt) != ("--night-list" in opt):
            sys.exit("check: --night and --night-list go together")
        cmd_check(a[1], a[2], a[3], opt.get("--exe"), opt.get("--slim"), opt.get("--night"), opt.get("--night-list"))
    elif c == "nightsplit" and len(a) == 5:
        cmd_nightsplit(a[1], a[2], a[3], a[4])
    elif c == "nightzip" and len(a) == 3:
        cmd_nightzip(a[1], a[2])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
