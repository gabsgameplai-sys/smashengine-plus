#!/usr/bin/env python3
"""ult_hudnames.py: Ultimate's HUD fighter names as pictures, captured from the user's own game in Eden (headless), for the
match HUD (engine/frontend/app/hudgame_ult.c draws them in place of its placeholder font).

    tools/ult_hudnames.py                      every fighter: capture what is missing, recover, index, contact sheet
    tools/ult_hudnames.py --only mario,fox     these fighters (and their pair partners)
    tools/ult_hudnames.py --recover-only       redo the recovery from the kept crops (no emulator)
    options: [--jobs N] [--out DIR] [--recapture] [--sheet PNG]

Why pictures: the HUD's text font is in an obfuscated container in the game's data, which this project does not read
(research/ultimate/claims.toml ult.hud.font). What the game draws is a picture of the user's own game like any reference
frame, so it is captured instead, the way tools/sidebyside.py captures frames.

How (claim ult.hud.names):
  1. Two fighters a match (the probe's demo route takes two: probes/switch/NOTES.md "Play mode"), their default costumes,
     Eden at 2x internal resolution (3840x2160: two pixels a layout pixel), one shot at trace tick 240 on each of two stages
     whose background behind the HUD is flat: Pictochat 2 (black) and Dream Land GB (grey). The HUD is the same picture on
     both (nothing behind it moves: the fighters stand), only the background differs.
  2. The name pane's rectangle comes from the HUD layout (the user's info_melee layout.arc, read with ultlytshot):
     info_melee_lct_player_00's text pane set_txt_00 placed by info_melee's parts panes p1 / p2 at the "player" animation's
     frame 2 (two players), the same numbers hudgame_ult.c draws with.
  3. Alpha: the name plate (name_bg) is black, so over the black background the plate is black and the shot is exactly the
     name premultiplied (C1 = a N). Over the grey one the plate lets the grey through (X2, ~51 levels, read per column from
     the plate's pixels without text), so C2 = a N + (1 - a) X2 gives a = 1 - (C2 - C1) / X2: exact but coarse (1/51 a level).
     The text's colour N is the text pane's top-to-bottom gradient (a function of the row only): fitted per row from the
     pixels both shots call opaque, then a = C1 / N(y) (1/221 a level). The report gives how far the two alphas agree and
     how well the result re-composes over the grey shot.
  4. The picture is trimmed to its alpha and saved straight RGBA (<out>/<kind>.png), with <out>/index.txt: kind, costume (-1:
     the fighter's default name), file, size in pixels, pixels a layout pixel, the picture's top-left from the pane's centre
     and the pane's size in layout pixels, and the width over the pane's (1.0: the game squeezed a long name to fit).
     <out>/check/<kind>.png: the two shots, the recovered name over a checkerboard and the re-composition error (x8).
The shots' crops are kept in <out>/work/ (game pictures: never in the repo); the full frames are deleted once cropped.
Resumable: a fighter with both crops is not captured again (--recapture does).

Costume names (Alex / Zombie / Enderman, the Koopalings, Alph: engine/frontend/costname.h) are not captured: the demo
route has no costume (a colour byte in the player entry stops the match loading, NOTES.md), so those costumes keep the
placeholder font.

Needs: probes/switch/run_probe.py's Eden (headless, --gpu), ultx ($ULTX, tools/import/ultimate) and ULT_ARC (the user's
data.arc), build-fe/ultlytshot, ImageMagick (magick). Headless: no window; muted; dummy audio.
"""
import argparse
import concurrent.futures
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.expandvars("$SM_CACHE_DIR")
ENV = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", QT_QPA_PLATFORM="offscreen")

# The playable fighters by the game's kind names (probes/switch/plugin/src/names.rs; not nana, the bosses or the Mii enemies),
# paired in this order, two a match.
FIGHTERS = """mario donkey link samus samusd yoshi kirby fox pikachu luigi ness captain purin peach daisy koopa sheik zelda mariod
pichu falco marth lucina younglink ganon mewtwo roy chrom gamewatch metaknight pit pitb szerosuit wario snake ike pzenigame
pfushigisou plizardon diddy lucas sonic dedede pikmin lucario robot toonlink wolf murabito rockman wiifit rosetta littlemac
gekkouga palutena pacman reflet shulk koopajr duckhunt ryu ken cloud kamui bayonetta inkling ridley simon richter krool shizue
gaogaen popo packun jack brave buddy dolly master tantan pickel edge eflame elight demon trail miifighter miiswordsman
miigunner""".split()
STAGES = (("black", "pictochat2"), ("grey", "kirby_gameboy"))
TICK = 240
SCALE = 2                     # Eden's 2x: shot pixels a layout pixel
SHOT_W, SHOT_H = 1920 * SCALE, 1080 * SCALE
FILLER, LAST = ["mario"], set()
PAD = 6                       # shot pixels around the pane in the crop


def log(*a):
    print("ult_hudnames:", *a, flush=True)


# ---- pictures (stdlib: ImageMagick reads, zlib writes) ----

def read_rgb(path):
    w, h = (int(x) for x in subprocess.run(["magick", "identify", "-format", "%w %h", path], capture_output=True, text=True,
                                             check=True).stdout.split())
    raw = subprocess.run(["magick", path, "-alpha", "off", "-depth", "8", "rgb:-"], capture_output=True, check=True).stdout
    return w, h, raw


def write_png(path, w, h, px, ch):
    """px: bytes, rows top first, ch channels (3 RGB, 4 RGBA)."""
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    stride = w * ch
    raw = b"".join(b"\0" + px[y * stride:(y + 1) * stride] for y in range(h))
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6 if ch == 4 else 2, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


# ---- the layout ----

def tool(name, env_var, *cands):
    p = os.environ.get(env_var)
    if p and os.path.exists(p):
        return p
    for c in cands:
        if os.path.exists(c):
            return c
    sys.exit("ult_hudnames: no %s (set %s)" % (name, env_var))


def pane_rects(work):
    """The name pane (set_txt_00) of the two-player HUD's panels 1 and 2, in shot pixels: [(cx, cy, w, h)] (centre, size)."""
    arc = os.path.join(work, "info_melee_layout.arc")
    if not os.path.exists(arc):
        ultx = tool("ultx", "ULTX", os.path.join(ROOT, "tools/import/ultimate/target/release/ultx"),
                    os.path.join(ROOT, "tools/import/ultimate/target/release/ultx"))
        if not os.environ.get("ULT_ARC"):
            sys.exit("ult_hudnames: ULT_ARC (the user's data.arc) is not set")
        subprocess.run([ultx, "extract", os.environ["ULT_ARC"], "ui/layout/info/info_melee/info_melee/layout.arc", arc], check=True,
                       stdout=subprocess.DEVNULL)
    lyt = tool("ultlytshot", "ULTLYTSHOT", os.path.join(ROOT, "build-fe/ultlytshot"), os.path.join(ROOT, "build/ultlytshot"))
    run = lambda *a: subprocess.run([lyt, "--file", arc] + list(a), capture_output=True, text=True, env=ENV).stdout
    m = re.search(r"^\s*set_txt_00 .* t \(([-\d.]+), ([-\d.]+)\) s \(([-\d.]+), ([-\d.]+)\) size \(([-\d.]+), ([-\d.]+)\)",
                  run("--name", "info_melee_lct_player_00", "--dump"), re.M)
    if not m:
        sys.exit("ult_hudnames: set_txt_00 not found in info_melee_lct_player_00")
    tx, ty, sx, sy, pw, ph = (float(x) for x in m.groups())
    keys = run("--name", "info_melee", "--anim", "player", "--keys")
    dump = run("--name", "info_melee", "--dump")
    out = []
    for part in ("p1", "p2"):
        d = re.search(r"^\s*%s kind 5 .* t \(([-\d.]+), ([-\d.]+)\) s \(([-\d.]+)," % part, dump, re.M)
        x, y, s = float(d.group(1)), float(d.group(2)), float(d.group(3))
        for axis in (0, 1):   # the animation's value at frame 2 (two players): the last key at or before it
            k = re.search(r"^\s*%s srt \[0\] %d: (.*)$" % (part, axis), keys, re.M)
            if k:
                v = None
                for fr, val in (kv.split("=") for kv in k.group(1).split()):
                    if float(fr) <= 2.0:
                        v = float(val)
                if v is not None:
                    x, y = (v, y) if axis == 0 else (x, v)
        cx, cy = x + tx * s, y + ty * s   # layout units, centre origin, y up
        out.append(((960.0 + cx) * SCALE, (540.0 - cy) * SCALE, pw * sx * s * SCALE, ph * sy * s * SCALE))
    return out


# ---- capture ----

def capture(pair, work, recapture):
    """Shots of the pair's match on both stages; crops of each fighter's pane into work/crop/<kind>_<bg>.png."""
    crops = os.path.join(work, "crop")
    os.makedirs(crops, exist_ok=True)
    want = [os.path.join(crops, "%s_%s.png" % (k, bg)) for k in pair[:1 if pair[0] in LAST else 2] for bg, _ in STAGES]
    if not recapture and all(os.path.exists(p) for p in want):
        return True
    ok = True
    for bg, stage in STAGES:
        tag = "%s_%s_%s" % (pair[0], pair[1], bg)
        rd = os.path.join(work, "run", tag)
        shutil.rmtree(rd, ignore_errors=True)
        os.makedirs(rd)
        script = os.path.join(rd, "s.txt")
        with open(script, "w") as f:
            f.write("# ult_hudnames: %s and %s standing, for the HUD's names\nfighters %s %s\nstage %s\nitems off\ndummy 1\n\n"
                    % (pair[0], pair[1], pair[0], pair[1], stage))
        cmd = [sys.executable, os.path.join(ROOT, "probes/switch/run_probe.py"), "--headless", "--gpu", "--no-build",
               "--eden-set", "Renderer/resolution_setup=6", "--shot-at", str(TICK), "--shot-dir", rd, "--ticks", str(TICK + 20),
               "--timeout", "300", "--retries", "1", script, os.path.join(rd, "g.jsonl")]
        with open(os.path.join(rd, "run.out"), "w") as f:
            subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, env=ENV, cwd=ROOT)
        shot = os.path.join(rd, "g_t%d.png" % TICK)
        if not os.path.exists(shot):
            log("%s: no shot (log %s)" % (tag, os.path.join(rd, "run.out")))
            ok = False
            continue
        for k, (cx, cy, pw, ph) in zip(pair, RECTS):
            if k is pair[1] and pair[0] in LAST:   # (the filler partner)
                continue
            x0, y0 = int(round(cx - pw / 2)) - PAD, int(round(cy - ph / 2)) - PAD
            w, h = int(round(pw)) + 2 * PAD, int(round(ph)) + 2 * PAD
            subprocess.run(["magick", shot, "-crop", "%dx%d+%d+%d" % (w, h, x0, y0), "+repage", os.path.join(crops, "%s_%s.png" % (k, bg))],
                           check=True)
        for f in os.listdir(rd):   # (the frame and the trace are big; the crops and the log stay)
            if f.endswith((".png", ".jsonl")):
                os.remove(os.path.join(rd, f))
    return ok


# ---- recovery ----

def recover(kind, work, out):
    """The name's straight RGBA from its two crops; returns its index entry and quality numbers, or None."""
    p1, p2 = (os.path.join(work, "crop", "%s_%s.png" % (kind, bg)) for bg, _ in STAGES)
    if not (os.path.exists(p1) and os.path.exists(p2)):
        return None
    w, h, c1 = read_rgb(p1)
    w2, h2, c2 = read_rgb(p2)
    if (w, h) != (w2, h2):
        return None
    at = lambda b, x, y: b[(y * w + x) * 3:(y * w + x) * 3 + 3]
    red = lambda p: p[0] > 120 and p[0] - p[1] > 60   # the name plate's player-coloured line (and anything not grey)
    # the plate's rows: below the coloured line, while the grey shot still shows the plate (darker than the open grey)
    line_rows = [y for y in range(h) if sum(1 for x in range(w) if red(at(c1, x, y))) > w // 3]
    top = (max(line_rows) + 1) if line_rows else PAD
    grey_open = sorted(at(c2, x, h - 1)[1] for x in range(w))[w // 2]
    rows = [y for y in range(top, h) if sorted(at(c2, x, y)[1] for x in range(w))[w // 2] < 0.7 * grey_open]
    if not rows:
        return None
    y0, y1 = rows[0], rows[-1] + 1
    # X2: the plate over the grey, per column, from the column's pixels the black shot shows empty
    x2 = []
    for x in range(w):
        v = [sum(at(c2, x, y)) / 3.0 for y in range(y0, y1) if sum(at(c1, x, y)) == 0]
        x2.append(sorted(v)[len(v) // 2] if v else None)
    fill = [v for v in x2 if v is not None]
    if not fill:
        return None
    for x in range(w):
        if x2[x] is None:
            x2[x] = sorted(fill)[len(fill) // 2]
    # the two-background alpha (coarse) and the rows' colour from the pixels it calls opaque
    a2 = [[0.0] * w for _ in range(h)]
    samples = {}
    for y in range(y0, y1):
        for x in range(w):
            p, q = at(c1, x, y), at(c2, x, y)
            if red(p) or x2[x] < 8:
                continue
            a = 1.0 - (sum(q) - sum(p)) / 3.0 / x2[x]
            a2[y][x] = max(0.0, min(1.0, a))
            if a > 0.97 and sum(p) > 300:
                samples.setdefault(y, []).append(p)
    if len(samples) < 3:
        return None
    # N(y): each row's median, fitted with a line in y (the text pane's top-to-bottom gradient), each channel
    ys = sorted(samples)
    med = {y: [sorted(s[i] for s in samples[y])[len(samples[y]) // 2] for i in range(3)] for y in ys}
    wts = {y: len(samples[y]) for y in ys}
    sw = sum(wts.values())
    my = sum(y * wts[y] for y in ys) / sw
    line = []
    for i in range(3):
        mv = sum(med[y][i] * wts[y] for y in ys) / sw
        vy = sum(wts[y] * (y - my) ** 2 for y in ys)
        b = sum(wts[y] * (y - my) * (med[y][i] - mv) for y in ys) / vy if vy else 0.0
        line.append((mv, b))
    ncol = lambda y: [max(1.0, min(255.0, mv + b * (y - my))) for mv, b in line]
    # the final alpha from the black shot (premultiplied exactly there) over N(y)
    rgba = bytearray(w * h * 4)
    err_a, n_a, err_c, n_c, worst = 0.0, 0, 0.0, 0, 0.0
    # the text: grey pixels over the black (the portrait's corner and shadow reach into the crop: colours, or dark only), and
    # within 3 pixels of them (its dark edge)
    # within 3 pixels of them (its dark edge); a glyph is a connected run of them with a bright core (a stray pixel of the
    # portrait's isn't)
    grey = lambda p: sum(p) > 45 and max(p) - min(p) < 24
    seed = {(x, y) for y in range(y0, y1) for x in range(w) if grey(at(c1, x, y))}
    text, seen = set(), set()
    for s0 in seed:
        if s0 in seen:
            continue
        comp, stack = [], [s0]
        seen.add(s0)
        while stack:
            cx_, cy_ = stack.pop()
            comp.append((cx_, cy_))
            for nb in ((cx_ + 1, cy_), (cx_ - 1, cy_), (cx_, cy_ + 1), (cx_, cy_ - 1)):
                if nb in seed and nb not in seen:
                    seen.add(nb)
                    stack.append(nb)
        # (and not reaching the crop's edge, PAD pixels out of the pane: the portrait's corner does)
        if len(comp) >= 12 and sum(1 for q in comp if sum(at(c1, *q)) > 450) >= 4 and min(q[0] for q in comp) >= 3:
            for x, y in comp:
                text.update((x + dx, y + dy) for dx in range(-3, 4) for dy in range(-3, 4))
    for y in range(y0, y1):
        n = ncol(y)
        for x in range(w):
            p = at(c1, x, y)
            if red(p) or (x, y) not in text or max(p) - min(p) >= 24:
                continue
            # the text's alpha over its colour, or the two-background one where it is more (the text's dark edge, black
            # over the black plate: only the grey shot sees it); its colour is then the premultiplied black shot over it
            at_ = max(0.0, min(1.0, sum(p) / sum(n)))
            a = max(at_, a2[y][x] if a2[y][x] > 0.06 else 0.0)
            if a <= 0.0:
                continue
            col = n if a == at_ else [min(255.0, p[i] / a) for i in range(3)]
            o = (y * w + x) * 4
            rgba[o:o + 4] = bytes([int(round(v)) for v in col] + [int(round(a * 255))])
            if at_ > 0.05:   # (the text's two independent alphas: over its colour, and from the two backgrounds)
                d = abs(at_ - a2[y][x])
                err_a, n_a, worst = err_a + d, n_a + 1, max(worst, d)
            q = at(c2, x, y)   # the result over the grey shot's plate, against the grey shot
            for i in range(3):
                err_c += abs(a * col[i] + (1 - a) * x2[x] - q[i])
                n_c += 1
    # trim to the alpha
    xs = [x for y in range(h) for x in range(w) if rgba[(y * w + x) * 4 + 3]]
    yy = [y for y in range(h) for x in range(w) if rgba[(y * w + x) * 4 + 3]]
    if not xs:
        return None
    bx0, bx1, by0, by1 = min(xs), max(xs) + 1, min(yy), max(yy) + 1
    tw, th = bx1 - bx0, by1 - by0
    trim = b"".join(bytes(rgba[(y * w + bx0) * 4:(y * w + bx1) * 4]) for y in range(by0, by1))
    write_png(os.path.join(out, "%s.png" % kind), tw, th, trim, 4)
    # check image: black shot | grey shot | the name over a checkerboard | |re-composition - grey shot| x8
    chk = bytearray()
    for y in range(h):
        row = bytearray()
        for x in range(w):
            row += at(c1, x, y)
        for x in range(w):
            row += at(c2, x, y)
        for x in range(w):
            o = (y * w + x) * 4
            a = rgba[o + 3] / 255.0
            bg = 200 if ((x // 8) + (y // 8)) % 2 else 120
            row += bytes(int(round(rgba[o + i] * a + bg * (1 - a))) for i in range(3))
        for x in range(w):
            o = (y * w + x) * 4
            a = rgba[o + 3] / 255.0
            q = at(c2, x, y)
            if y0 <= y < y1 and not red(at(c1, x, y)):
                e = max(abs(rgba[o + i] * a + (1 - a) * x2[x] - q[i]) for i in range(3))
            else:
                e = 0
            row += bytes([min(255, int(e * 8))] * 3)
        chk += row
    os.makedirs(os.path.join(out, "check"), exist_ok=True)
    write_png(os.path.join(out, "check", "%s.png" % kind), w * 4, h, bytes(chk), 3)
    # where it goes: from the pane's centre (the crop's centre less the pad), in layout pixels
    pw, ph = (w - 2 * PAD) / SCALE, (h - 2 * PAD) / SCALE
    ox = (bx0 - w / 2.0) / SCALE
    oy = (by0 - h / 2.0) / SCALE
    entry = dict(kind=kind, costume=-1, file="%s.png" % kind, w=tw, h=th, scale=SCALE, ox=ox, oy=oy, pw=pw, ph=ph, fill=(tw / SCALE) / pw,
                 top=[round(v, 1) for v in ncol(by0)], bottom=[round(v, 1) for v in ncol(by1 - 1)])
    q = dict(alpha_mean=err_a / n_a if n_a else 0.0, alpha_max=worst, recompose=err_c / n_c if n_c else 0.0)
    return entry, q


def contact_sheet(out, entries, path):
    """All names on the plate's black and on grey, four columns."""
    tiles = []
    for e in entries:
        f = os.path.join(out, e["file"])
        t = os.path.join(out, "work", "sheet_%s.png" % e["kind"])
        subprocess.run(["magick", "-size", "%dx%d" % (400, 2 * 60 + 8), "xc:#202020", "(", f, "-background", "#000000", "-flatten", ")",
                        "-gravity", "north", "-geometry", "+0+6", "-composite", "(", f, "-background", "#8a8784", "-flatten", ")",
                        "-gravity", "south", "-geometry", "+0+6", "-composite", t], check=True)
        tiles.append(t)
    if tiles:
        rows = []
        for i in range(0, len(tiles), 4):
            r = os.path.join(out, "work", "sheet_row%d.png" % i)
            subprocess.run(["magick"] + tiles[i:i + 4] + ["-bordercolor", "#404040", "-border", "4", "+append", r], check=True)
            rows.append(r)
        subprocess.run(["magick"] + rows + ["-background", "#404040", "-append", path], check=True)
        tiles += rows
        for t in tiles:
            os.remove(t)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=os.path.join(CACHE, "ultimate", "hudnames"))
    ap.add_argument("--only", help="comma-separated kinds (their pairs are captured)")
    ap.add_argument("--jobs", type=int, default=3, help="Eden runs at once (each in its own headless slot)")
    ap.add_argument("--recapture", action="store_true")
    ap.add_argument("--recover-only", action="store_true")
    ap.add_argument("--sheet", help="the contact sheet (default <out>/sheet.png)")
    args = ap.parse_args()
    out, work = args.out, os.path.join(args.out, "work")
    os.makedirs(work, exist_ok=True)
    global RECTS
    RECTS = pane_rects(work)
    log("name panes (shot px, centre and size): %s" % ", ".join("(%.0f, %.0f, %.0fx%.0f)" % r for r in RECTS))
    pairs = [FIGHTERS[i:i + 2] for i in range(0, len(FIGHTERS), 2)]
    if len(pairs[-1]) == 1:   # (an odd count: the last one's partner is a filler, not cropped)
        pairs[-1].append(FILLER[0])
        LAST.add(pairs[-1][0])
    only = set(args.only.split(",")) if args.only else None
    todo = [p for p in pairs if not only or only & set(p)]
    if not args.recover_only:
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as ex:
            futs = {ex.submit(capture, p, work, args.recapture): p for p in todo}
            for f in concurrent.futures.as_completed(futs):
                log("%s: %s" % ("+".join(futs[f]), "captured" if f.result() else "FAILED"))
    entries, report = [], []
    for k in FIGHTERS:
        r = recover(k, work, out)
        if not r:
            log("%s: no picture" % k)
            continue
        e, q = r
        entries.append(e)
        report.append((k, q))
    with open(os.path.join(out, "index.txt"), "w") as f:
        f.write("# Ultimate's HUD names (tools/ult_hudnames.py): kind costume file w h scale ox oy pw ph fill\n"
                "# w h: the picture's pixels; scale: its pixels a layout pixel; ox oy: its top-left from the name pane's centre and\n"
                "# pw ph: the pane's size, layout pixels (y down); fill: its width over the pane's (1.0: squeezed by the game).\n")
        for e in entries:
            f.write("%s %d %s %d %d %d %.2f %.2f %.1f %.1f %.3f\n" % (e["kind"], e["costume"], e["file"], e["w"], e["h"], e["scale"], e["ox"],
                                                                    e["oy"], e["pw"], e["ph"], e["fill"]))
    with open(os.path.join(out, "report.txt"), "w") as f:
        for k, q in report:
            f.write("%-14s alpha |a - a2| mean %.4f max %.3f, re-composed over grey %.2f levels\n" % (k, q["alpha_mean"], q["alpha_max"],
                                                                                                    q["recompose"]))
    if report:
        am = sum(q["alpha_mean"] for _, q in report) / len(report)
        rc = sum(q["recompose"] for _, q in report) / len(report)
        log("%d names; alpha agreement mean %.4f (worst name %.4f), re-composition %.2f levels mean" %
            (len(report), am, max(q["alpha_mean"] for _, q in report), rc))
    contact_sheet(out, entries, args.sheet or os.path.join(out, "sheet.png"))
    log("index %s, sheet %s" % (os.path.join(out, "index.txt"), args.sheet or os.path.join(out, "sheet.png")))


if __name__ == "__main__":
    main()
