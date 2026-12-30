#!/usr/bin/env python3
"""mlg_import.py: fills the MLG 420 BLAZE IT theme's media folder from the player's own files.

    python3 tools/themes/mlg_import.py SRC [--out DIR] [--force]

SRC is the folder holding the player's images/, music/ and sfx/ subfolders (the files the theme's spec names; see
research/ui/mlg_theme.md). DIR defaults to data_night/themes/mlg/media (gitignored: nothing converted here is ever committed).
Python 3 standard library plus the ffmpeg and ffprobe binaries; nothing else. Idempotent: a finished output is kept
(--force redoes everything). A source file the spec names but SRC lacks is listed at the end and skipped.

  sfx/    one 48 kHz stereo Ogg Vorbis per clip: audio extracted (a video's), leading silence cut so the sound starts within
          2 ms, trailing silence cut under a short fade (tails kept), then levelled per cue group (a short-term loudness
          measure, then a peak limit). The table of before/after lengths is printed and written to DIR/sfx_report.txt.
  music/  audio only, named by song, Ogg Vorbis, no tags. Titles and artists for theme.toml's [[song]] blocks are in the
          MUSIC table below (they come from each file's .info.json).
  img/    the pictures that rain (border trimmed, long side at most 512, alpha kept), hit_marker.png, and frog_sheet.png +
          frog_sheet.txt: the frog clip's loop keyed from its black ground into a PNG sheet of frames.
Sources the spec doesn't name (whole videos, the other cuts and hit1..4.wav) are never imported.
"""
import argparse
import array
import collections
import math
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from theme_media import FFMPEG, RATE, alpha_bbox, music_to_ogg, probe_size, run, video_art, write_png  # noqa: E402,F401  (shared with dmca_import.py)

# ---- the spec: sfx groups --------------------------------------------------------------------------------------------
# group -> (target loudness in dBFS (the engine's au_clip measure), [(output name, source file)...]).
# Targets: voices and rare clips loudest, the constant ones (shots, jumps, hits) lower, cheers under the song.
def cut(vid, a, b, ext="mp3"):
    return "%s-[%s-%s]-audio.%s" % (vid, a, b, ext)


A, Z, N = "A60AjGrwEyo", "AZhxSaNHYE4", "9UAC2qkcrDY"
SFX = collections.OrderedDict([
    ("hit_marker", (-26, [("hit_marker", cut("hitmarker", "00.00.567", "00.00.932"))])),
    ("meme", (-20, [("ahh", "ahh.mkv"), ("boomf", "boomf.mkv")])),
    ("death", (-20, [("death_1", cut(Z, "03.55.333", "03.57.566", "mp4")), ("death_2", cut(Z, "01.01.132", "01.05.933"))])),
    ("respawn", (-20, [("respawn_1", cut(N, "03.50.625", "03.52.833")), ("respawn_2", cut(N, "01.49.833", "01.53.000")),
                       ("respawn_3", cut(A, "02.16.500", "02.18.567")), ("respawn_4", cut(A, "02.11.933", "02.13.900"))])),
    ("stray", (-22, [("stray_1", cut(Z, "03.37.632", "03.42.966", "mp4")), ("stray_2", cut(Z, "03.21.066", "03.22.667", "mp4")),
                     ("stray_3", cut(N, "03.20.208", "03.24.792")), ("stray_4", cut(Z, "00.00.000", "00.02.600")),
                     ("stray_5", cut(A, "00.01.333", "00.03.732")), ("stray_6", cut(A, "00.38.500", "00.39.833")),
                     ("stray_7", cut(A, "02.01.866", "02.04.067"))])),
    ("cheer", (-26, [("cheer_1", cut(N, "03.34.292", "03.39.958")), ("cheer_2", cut(N, "02.10.708", "02.21.375")),
                     ("cheer_3", cut(N, "01.38.625", "01.46.542")), ("cheer_4", cut(N, "01.10.750", "01.17.750")),
                     ("cheer_5", cut(A, "03.30.367", "03.31.566")), ("cheer_6", cut(A, "03.35.200", "03.36.167"))])),
    ("dodge", (-20, [("dodge_1", cut(N, "01.08.417", "01.09.083")), ("dodge_2", cut(Z, "00.30.933", "00.39.100"))])),
    ("hurt", (-20, [("hurt_1", cut(Z, "00.56.599", "01.01.132"))])),
    ("go", (-18, [("go_1", cut(Z, "00.39.100", "00.41.699"))])),
    ("upsmash", (-20, [("upsmash_1", cut(A, "03.11.533", "03.13.632"))])),
    ("grabbed", (-20, [("grabbed_1", cut(A, "02.05.866", "02.09.400"))])),
    ("hit_medium", (-20, [("hit_medium_1", cut(A, "02.25.267", "02.26.733")), ("hit_medium_2", cut(A, "03.03.900", "03.04.767")),
                          ("hit_medium_3", cut(A, "03.04.733", "03.05.833"))])),
    ("hit_small", (-20, [("hit_small_1", cut(A, "01.55.133", "01.56.899")), ("hit_small_2", cut(A, "02.23.900", "02.25.200"))])),
    ("swing_small", (-24, [("scar20_1", "scar20_01.wav"), ("scar20_2", "scar20_02.wav"), ("scar20_3", "scar20_03.wav"),
                           ("mp9_1", "mp9-1.wav")])),
    ("hitstun", (-24, [("hitstun_%d" % i, "hit_0%d.wav" % i) for i in range(1, 6)])),
    ("jump", (-28, [("jump_%d" % i, "bulletltor%02d.wav" % n) for i, n in enumerate((1, 6, 7, 8, 9, 10), 1)])),
    ("swing_big", (-22, [("cz75_1", "cz75a-1.wav"), ("deagle_1", "deagle-1.wav"), ("awp_1", "awp_01.wav"),
                         ("awp_2", "awp_02.wav"), ("awp_3", "awp1.wav")])),
    ("grenade", (-20, [("grenade_%d" % i, "inc_grenade_detonate_%d.wav" % i) for i in range(1, 4)])),
    ("menu", (-22, [("menu_accept", "menu_accept.wav"), ("menu_back", "menu_back.wav")])),
    ("intro", (-18, [("intro", "mm_success_lets_roll.wav")])),
    ("css_pick", (-22, [("css_pick_%d" % i, "contract_type%d.wav" % i) for i in range(1, 11)])),
    ("crowd_long", (-24, [("crowd_long_1", cut(A, "03.16.966", "04.14.732")), ("crowd_long_2", cut(Z, "00.41.699", "00.56.599")),
                          ("crowd_long_3", cut(Z, "00.06.667", "00.28.967"))])),
    ("quickscope", (-18, [("quickscope", "quickscope.webm")])),
])

# ---- the spec: music -------------------------------------------------------------------------------------------------
# output name -> (source file, title, artist). Title and artist are the song's, from the .info.json (the uploader is not
# always the artist). Rows with None: the file has no .info.json and no tags.
MUSIC = collections.OrderedDict([
    ("edm_sucks", ("158347532.m4a", "EDM Sucks!", "Kore-G")),                                    # the menus' track
    ("only_thing_they_fear", ("kpnW68Q8ltc.webm", "The Only Thing They Fear Is You", "Mick Gordon — Doom Eternal")),
    ("holdin_on", ("MONSTA - Holdin' On (Skrillex & Nero Remix).webm", "Holdin' On (Skrillex & Nero Remix)", "MONSTA")),
    ("it_has_to_be_this_way", ("rOmD2CQGgt4.webm", "It Has to Be This Way (Platinum Mix)",
                              "Jamie Christopherson — Metal Gear Rising: Revengeance")),
    ("can_can_remix", ("Ultimate MLG Most annoying video ever can can remix.webm",
                       "Ultimate MLG Most Annoying Video Ever (Can Can Remix)", "Sai Mota")),
    ("sandstorm", ("y6120QOlsfU.webm", "Sandstorm", "Darude")),
    ("im_back_to_rise", ("2015-06-19_6JapDyUwAu8.opus", None, None)),
    ("get_blazed", ("JRTcGf3rw4U.webm", "Get Blazed", "Desembra")),                              # the cinematic's
    ("nokia_dubstep", ("Rs2bvTDgmBw.webm", "Nokia Lumia Dubstep Ringtone", "Nokia")),            # the victory screen's
])

# ---- the spec: pictures ----------------------------------------------------------------------------------------------
RAIN = collections.OrderedDict([
    ("mountain_dew", "587186d27b7f6103e35c6cc8.png"),
    ("doritos_bag", "58718a4a7b7f6103e35c6ce4.png"),
    ("dorito", "58718a527b7f6103e35c6ce5.png"),
    ("joint", "blunt-smoke-mlg-hitmarker-transparent-10.png"),
    ("sunglasses", "dimgp23-8adb545c-d38e-48cb-b187-7cbea623db82.png"),
    ("illuminati", "Mlg_illuminati.png"),
    ("mlg_logo", "MLG-Logo-2002.png"),
])
HIT_MARKER = "Hitmarker-PNG-File-786065591.png"
FROG = "Q9s_gCQF4lg.webm"


# ---- ffmpeg helpers --------------------------------------------------------------------------------------------------
def decode_pcm(path):
    """The file's first audio stream as interleaved stereo float at 48 kHz."""
    raw = run(["-i", path, "-vn", "-map", "0:a:0", "-ac", "2", "-ar", str(RATE), "-f", "f32le", "-"])
    a = array.array("f")
    a.frombytes(raw)
    if sys.byteorder == "big":
        a.byteswap()
    return a


def encode_ogg(pcm, path, bitrate="160k"):
    tmp = path + ".part.ogg"
    run(["-f", "f32le", "-ar", str(RATE), "-ac", "2", "-i", "-", "-c:a", "vorbis", "-strict", "-2", "-b:a", bitrate,
         "-map_metadata", "-1", "-fflags", "+bitexact", tmp], pcm.tobytes())
    os.replace(tmp, path)


# ---- level measures --------------------------------------------------------------------------------------------------
def frame_power(pcm):
    """Per-frame mean of the two channels' squares, as a prefix-sum list (length frames + 1)."""
    n = len(pcm) // 2
    acc = [0.0] * (n + 1)
    s = 0.0
    for i in range(n):
        l, r = pcm[2 * i], pcm[2 * i + 1]
        s += 0.5 * (l * l + r * r)
        acc[i + 1] = s
    return acc


def peak_of(pcm):
    return max(max(pcm), -min(pcm)) if len(pcm) else 0.0


def loudness_db(acc, frames):
    """au_clip.h's measure: 400 ms blocks at 75% overlap, gated at -70 dBFS, then 10 dB under the gated mean."""
    blk = min(int(0.4 * RATE), frames)
    hop = max(1, int(0.1 * RATE))
    ms = [(acc[i + blk] - acc[i]) / blk for i in range(0, frames - blk + 1, hop)]
    g1 = [m for m in ms if m > 1e-7]  # -70 dBFS
    if not g1:
        return -100.0
    mean1 = sum(g1) / len(g1)
    g2 = [m for m in g1 if m > mean1 * 0.1]
    mean2 = sum(g2) / len(g2) if g2 else mean1
    return 10.0 * math.log10(mean2)


def trim_and_level(pcm, target_db):
    """-> (pcm out, lead cut in s, tail cut in s, gain dB, peak dBFS out)."""
    frames = len(pcm) // 2
    pk = peak_of(pcm)
    if pk < 1e-5:
        return pcm, 0.0, 0.0, 0.0, -100.0
    acc = frame_power(pcm)
    w = int(0.002 * RATE)
    lead_thr = (pk * 10 ** (-45 / 20)) ** 2   # a 2 ms window under -45 dB of the clip's peak is silence
    tail_thr = (pk * 10 ** (-60 / 20)) ** 2
    start = 0
    for i in range(0, max(1, frames - w), w // 4 or 1):
        if (acc[min(frames, i + w)] - acc[i]) / w > lead_thr:
            start = i
            break
    start = max(0, start - w)            # 2 ms of lead stays
    end = frames
    for i in range(frames - w, start, -(w // 4 or 1)):
        if (acc[i + w] - acc[i]) / w > tail_thr:
            end = min(frames, i + w + int(0.02 * RATE))   # keep 20 ms past the last audible window
            break
    out = array.array("f", pcm[2 * start:2 * end])
    n = len(out) // 2
    fo = min(n, int(0.04 * RATE))        # 40 ms fade out
    for i in range(fo):
        g = 1.0 - (i + 1) / fo
        j = 2 * (n - fo + i)
        out[j] *= g
        out[j + 1] *= g
    if True:   # 2 ms in: a clip cut from the middle of a sound must not click
        fi = min(n, int(0.002 * RATE))
        for i in range(fi):
            g = (i + 1) / fi
            out[2 * i] *= g
            out[2 * i + 1] *= g
    acc2 = frame_power(out)
    ld = loudness_db(acc2, n)
    pk2 = peak_of(out)
    gain_db = target_db - ld if ld > -99 else 0.0
    ceiling = 0.89                        # -1 dBFS, au_clip.h's
    if pk2 * 10 ** (gain_db / 20) > ceiling:
        gain_db = 20 * math.log10(ceiling / pk2)
    g = 10 ** (gain_db / 20)
    out = array.array("f", (x * g for x in out))
    return out, start / RATE, (frames - end) / RATE, gain_db, 20 * math.log10(max(1e-9, pk2 * g))


# ---- sounds ----------------------------------------------------------------------------------------------------------
def import_sfx(src, out, force, missing, rows):
    d = os.path.join(out, "sfx")
    os.makedirs(d, exist_ok=True)
    for group, (target, clips) in SFX.items():
        for name, fn in clips:
            sp = os.path.join(src, "sfx", fn)
            op = os.path.join(d, name + ".ogg")
            if not os.path.exists(sp):
                missing.append("sfx/" + fn)
                continue
            if os.path.exists(op) and not force:
                continue
            try:
                pcm = decode_pcm(sp)
            except RuntimeError as e:
                missing.append("sfx/%s (unreadable: %s)" % (fn, str(e)[:80]))
                continue
            before = len(pcm) / 2 / RATE
            res, lead, tail, gain, pk = trim_and_level(pcm, target)
            encode_ogg(res, op, "128k")
            rows.append((name, group, before, len(res) / 2 / RATE, lead, tail, gain, pk))
            print("sfx %-14s %6.2fs -> %6.2fs  lead cut %5.0f ms  gain %+5.1f dB" % (name, before, rows[-1][3], lead * 1000, gain))


# ---- music -----------------------------------------------------------------------------------------------------------
def import_music(src, out, force, missing):
    d = os.path.join(out, "music")
    os.makedirs(d, exist_ok=True)
    for name, (fn, _t, _a) in MUSIC.items():
        sp = os.path.join(src, "music", fn)
        op = os.path.join(d, name + ".ogg")
        if not os.path.exists(sp):
            missing.append("music/" + fn)
            continue
        # the song's album art (theme.toml's [[song]] art): a frame of its video, when the download is one
        ap_ = os.path.join(out, "img", "song_" + name + ".jpg")
        if (not os.path.exists(ap_) or force) and os.path.exists(sp):
            os.makedirs(os.path.dirname(ap_), exist_ok=True)
            try:
                if video_art(sp, ap_):
                    print("art %s" % name)
            except RuntimeError as e:
                missing.append("music/%s art (%s)" % (fn, str(e)[:80]))
        if os.path.exists(op) and not force:
            continue
        try:   # audio only: -vn drops a video's picture; the encoder never sees it
            music_to_ogg(sp, op)
            print("music %s (%.1f MB)" % (name, os.path.getsize(op) / 1e6))
        except RuntimeError as e:
            missing.append("music/%s (unreadable: %s)" % (fn, str(e)[:80]))


# ---- pictures --------------------------------------------------------------------------------------------------------
def import_image(src, out, fn, name, force, missing):
    sp = os.path.join(src, "images", fn)
    op = os.path.join(out, "img", name + ".png")
    if not os.path.exists(sp):
        missing.append("images/" + fn)
        return
    if os.path.exists(op) and not force:
        return
    w, h = probe_size(sp)
    rgba = run(["-i", sp, "-f", "rawvideo", "-pix_fmt", "rgba", "-"])
    x0, y0, x1, y1 = alpha_bbox(rgba, w, h)
    cw, ch = x1 - x0, y1 - y0
    vf = "crop=%d:%d:%d:%d" % (cw, ch, x0, y0)
    if max(cw, ch) > 512:
        vf += ",scale='if(gt(iw,ih),512,-2)':'if(gt(iw,ih),-2,512)':flags=lanczos"
    tmp = op + ".part.png"
    run(["-i", sp, "-vf", vf + ",format=rgba", "-frames:v", "1", "-f", "image2", "-c:v", "png", tmp])
    os.replace(tmp, op)
    print("img %-14s %dx%d -> crop %dx%d" % (name, w, h, cw, ch))


# ---- the frog --------------------------------------------------------------------------------------------------------
def find_loop(sp):
    """The shortest repeat of the clip's picture: (start frame, length) from 160x90 frames."""
    raw = run(["-i", sp, "-vf", "scale=160:90", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"])
    fs = 160 * 90 * 3
    n = len(raw) // fs
    fr = [raw[i * fs:(i + 1) * fs][::5] for i in range(n)]

    def diff(a, b):
        return sum(abs(x - y) for x, y in zip(a, b)) / len(a)
    best = None
    for L in range(3, min(90, n // 3)):
        ds = [diff(fr[i], fr[i + L]) for i in range(0, n - L, 7)]
        m = sum(ds) / len(ds)
        if best is None or m < best[0] * 0.8:   # a longer lag must be clearly better than a shorter one
            best = (m, L)
    L = best[1]
    start = min(range(0, n - L - 1), key=lambda i: diff(fr[i], fr[i + L]))
    return start, L


def key_frame(rgb, w, h, bg_max=30):
    """Black ground keyed by connectivity from the frame's border: only black reachable from the border goes; the frog's own
    dark pixels (nostrils, mouth, deep blue) stay opaque. A 2 px band at the cut gets soft alpha with the white outline's colour
    recovered, so no black fringe. -> bytearray RGBA."""
    n = w * h
    dark = bytearray(n)
    for i in range(n):
        p = 3 * i
        if rgb[p] <= bg_max and rgb[p + 1] <= bg_max and rgb[p + 2] <= bg_max:
            dark[i] = 1
    bg = bytearray(n)
    q = collections.deque()
    seeds = [x for x in range(w)] + [(h - 1) * w + x for x in range(w)] + [y * w for y in range(h)] + [y * w + w - 1 for y in range(h)]
    for s in seeds:
        if dark[s] and not bg[s]:
            bg[s] = 1
            q.append(s)
    while q:
        i = q.popleft()
        x = i % w
        for j in ((i - 1) if x else -1, (i + 1) if x < w - 1 else -1, i - w, i + w):
            if 0 <= j < n and dark[j] and not bg[j]:
                bg[j] = 1
                q.append(j)
    out = bytearray(4 * n)
    band = bytearray(n)    # 1: a non-ground pixel touching ground, 2: touching band 1

    def near(i, flag):
        x = i % w
        for j in ((i - 1) if x else -1, (i + 1) if x < w - 1 else -1, i - w, i + w):
            if 0 <= j < n and bg[j] == flag:
                return True
        return False
    for i in range(n):
        if not bg[i] and near(i, 1):
            band[i] = 1
    for i in range(n):
        if not bg[i] and not band[i]:
            x = i % w
            for j in ((i - 1) if x else -1, (i + 1) if x < w - 1 else -1, i - w, i + w):
                if 0 <= j < n and band[j] == 1:
                    band[i] = 2
                    break
    for i in range(n):
        p = 3 * i
        r, g, b = rgb[p], rgb[p + 1], rgb[p + 2]
        o = 4 * i
        if bg[i]:
            continue   # 0,0,0,0
        a = 1.0
        if band[i]:
            mx, mn = max(r, g, b), min(r, g, b)
            if mx > bg_max and mn >= 0.5 * mx:   # a grey or white pixel at the cut: the outline blended with black
                a = min(1.0, mx / 235.0)
                if a < 1.0:
                    r, g, b = min(255, int(r / a)), min(255, int(g / a)), min(255, int(b / a))
        out[o], out[o + 1], out[o + 2], out[o + 3] = r, g, b, int(a * 255 + 0.5)
    return out


def import_frog(src, out, force, missing):
    sp = os.path.join(src, "images", FROG)
    op = os.path.join(out, "img", "frog_sheet.png")
    if not os.path.exists(sp):
        missing.append("images/" + FROG)
        return
    if os.path.exists(op) and not force:
        return
    w, h = probe_size(sp)
    start, L = find_loop(sp)
    fps = 30000 / 1001
    print("frog: loop of %d frames from frame %d (%.2f s)" % (L, start, L / fps))
    raw = run(["-i", sp, "-vf", "select='between(n,%d,%d)'" % (start, start + L - 1), "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"])
    fs = w * h * 3
    frames = [key_frame(raw[i * fs:(i + 1) * fs], w, h) for i in range(len(raw) // fs)]
    bb = [alpha_bbox(f, w, h, 0) for f in frames]
    x0, y0 = min(b[0] for b in bb), min(b[1] for b in bb)
    x1, y1 = max(b[2] for b in bb), max(b[3] for b in bb)
    cw, ch = x1 - x0, y1 - y0
    n = len(frames)
    cols = max(1, min(n, 2048 // cw))
    rows = -(-n // cols)
    scale = min(1.0, 2048 / (cols * cw), 2048 / (rows * ch))
    if scale < 1.0:
        raise RuntimeError("frog frames too large for a 2048 sheet")
    sheet = bytearray(4 * cols * cw * rows * ch)
    for k, f in enumerate(frames):
        cx, cy = (k % cols) * cw, (k // cols) * ch
        for y in range(ch):
            s = ((y0 + y) * w + x0) * 4
            d = ((cy + y) * cols * cw + cx) * 4
            sheet[d:d + cw * 4] = f[s:s + cw * 4]
    write_png(op, sheet, cols * cw, rows * ch)
    with open(os.path.join(out, "img", "frog_sheet.txt"), "w") as fh:
        fh.write("%d %d %d %.2f\n" % (cols, rows, n, fps))
    print("frog sheet %dx%d, %d x %d cells of %dx%d, %d frames at %.2f fps" % (cols * cw, rows * ch, cols, rows, cw, ch, n, fps))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src", help="the folder with images/, music/ and sfx/")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data_night", "themes", "mlg", "media"))
    ap.add_argument("--force", action="store_true", help="redo outputs that exist")
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    if not os.path.isdir(a.src):
        sys.exit("not a folder: " + a.src)
    os.makedirs(os.path.join(out, "img"), exist_ok=True)
    missing, rows = [], []
    for name, fn in RAIN.items():
        import_image(a.src, out, fn, name, a.force, missing)
    import_image(a.src, out, HIT_MARKER, "hit_marker", a.force, missing)
    import_frog(a.src, out, a.force, missing)
    import_sfx(a.src, out, a.force, missing, rows)
    import_music(a.src, out, a.force, missing)
    if rows:
        lines = ["%-14s %-12s %8s %8s %9s %9s %7s %7s" % ("clip", "group", "before s", "after s", "lead ms", "tail ms", "gain dB", "peak dB")]
        for r in rows:
            lines.append("%-14s %-12s %8.3f %8.3f %9.1f %9.1f %+7.1f %7.1f" % (r[0], r[1], r[2], r[3], r[4] * 1000, r[5] * 1000, r[6], r[7]))
        with open(os.path.join(out, "sfx_report.txt"), "w") as fh:
            fh.write("\n".join(lines) + "\n")
        print("\n".join(lines))
    if missing:
        print("\nthe spec names these, SRC lacks them (skipped):")
        for m in missing:
            print("  " + m)


if __name__ == "__main__":
    main()
