#!/usr/bin/env python3
"""test_app_propstudio.py: the prop studio (FRONTEND.md "The prop studio"; app/skinprop.inc) driven headless (ctest tools_app_propstudio).

smashengine --prop-studio on SSB64's Mario with scratch copies of data/anchors and data/suits (--eyeline-dir, --suit-dir), a scratch import
cache (--cache-dir) and a generated stand-in picture (--prop-art: a folder of its own with art.toml, faces.toml and a plain PNG; never the
theme's pictures), the edits scripted with $SM_PROP_EDIT:
  1. glasses: an offset, a turn and a width scale saved: data/anchors/ssb64.toml's [mario] block takes them (how = "manual"), every other
     block and the other games' files stay byte for byte; a second run (no edits) loads them back;
  2. shirt: a front box, a back box, both sides, a joint cut out of the projection and the picture's face box saved: decal_boxes.toml's
     [ssb64.mario] block takes them, its comment kept, every other block and the head byte for byte; the face goes into faces_fix.toml
     beside the picture (faces.toml untouched); a second run loads them back (the face "fixed") and lists Mario's costume as corrected;
     the regions bake the match needs is in the cache;
  3. a "looks wrong" flag: kept in the cache's propstudio/flags.txt and listed on the next run;
  4. suit: a joint's region (none to shirt), a hide tick, the offset, the shirt front detail's tweak, the business set's colour and a
     [tuning] knob saved: ssb64.toml's [mario] block takes them (how = "manual", only its changed lines; its comment kept), the rest of
     ssb64.toml and the other games' files byte for byte; sets.toml's [set.business] takes the colour, the other sets unchanged, [tuning]
     made at the end; the regions bake remade; a second run loads it all back and lists Mario's costume as corrected.
Nothing audible (SDL's dummy audio driver), no window (headless), an empty library, the app's own log folder. Skips (77) without the
binary or SSB64's data. About 15 s.

    tools/test_app_propstudio.py [SMASHENGINE [OUT_DIR]]   (default: build-fe/smashengine; captures into OUT_DIR, default a temp folder)
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def png(path, w, h):
    """A plain stand-in picture: a light square (the 'face') on a dark ground, two colours."""
    rows = b""
    for y in range(h):
        rows += b"\0" + b"".join(
            (b"\xe0\xc0\xa0\xff" if w // 4 <= x < 3 * w // 4 and h // 8 <= y < h // 2 else b"\x30\x40\x90\xff") for x in range(w))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) +
                chunk(b"IEND", b""))


def blocks(text):
    """A TOML file's blocks: header line -> its text (the head under ''), in order."""
    out, key, cur = [], "", []
    for line in text.splitlines(keepends=True):
        if line.startswith("["):
            out.append((key, "".join(cur)))
            key, cur = line.strip(), []
        cur.append(line)
    out.append((key, "".join(cur)))
    return out


def nums(block, key):
    m = re.search(r"^" + key + r"\s*=\s*\[([^\]]*)\]", block, re.M)
    return [float(v) for v in m.group(1).split(",")] if m else None


def close(a, b, eps=1e-3):
    return a is not None and len(a) == len(b) and all(abs(x - y) < eps for x, y in zip(a, b))


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="propstudio_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(tmp, "shots")
    os.makedirs(out, exist_ok=True)
    os.makedirs(os.path.join(tmp, "logs"), exist_ok=True)
    open(os.path.join(tmp, "library.txt"), "w").close()
    anchors, suits, art, cache = (os.path.join(tmp, n) for n in ("anchors", "suits", "art", "cache"))
    shutil.copytree(os.path.join(ROOT, "data", "anchors"), anchors)
    shutil.copytree(os.path.join(ROOT, "data", "suits"), suits)
    os.makedirs(art)
    png(os.path.join(art, "standin.png"), 64, 96)
    with open(os.path.join(art, "art.toml"), "w") as f:
        f.write('# a stand-in picture for the test\n\n[[art]]\ngame = "ssb64"\nfighter = "mario"\nkind = "mario"\ncostume = 0\n'
                'character = "Stand-in"\nimage = "standin.png"\n')
    faces0 = '"standin.png" = [0.2500, 0.1250, 0.5000, 0.3750]\n'
    with open(os.path.join(art, "faces.toml"), "w") as f:
        f.write(faces0)
    orig = {n: open(os.path.join(anchors, n)).read() for n in os.listdir(anchors) if n.endswith(".toml")}
    boxes0 = open(os.path.join(suits, "decal_boxes.toml")).read()
    suits0 = {n: open(os.path.join(suits, n)).read() for n in os.listdir(suits) if n.endswith(".toml")}
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"))
    for k in ("SM_PROP_EDIT", "SM_PROP_VIEW", "SM_PROP_POSE", "SM_PROP_LIST", "SM_PROP_THEME"):
        env.pop(k, None)

    def run(theme, shot, **ev):
        cmd = [exe, "--headless", "--games", "ssb64", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs"),
               "--no-pads", "--cache-dir", cache, "--prop-studio", "--prop-theme", theme, "--prop-art", art, "--eyeline-dir", anchors,
               "--suit-dir", suits, "--studio-game", "ssb64", "--studio-fighter", "mario", "--screenshot", os.path.join(out, shot)]
        p = subprocess.run(cmd, env=dict(env, **ev), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
        return p.returncode == 0 and os.path.exists(os.path.join(out, shot)), p.stdout

    print("1. glasses: a tweak saved, loaded back")
    ok, log = run("glasses", "10_glasses_edit.png", SM_PROP_EDIT="off=0.1,-0.05,0.02;rot=5,0,-3;scale=1.2;save")
    if "propstudio: glasses ssb64 mario" not in log:
        print("skip: no SSB64 data (no Mario set up)")
        print(log[-2000:])
        return SKIP
    check(ok, "the glasses run ends with its capture")
    now = open(os.path.join(anchors, "ssb64.toml")).read()
    nb, ob = dict(blocks(now)), dict(blocks(orig["ssb64.toml"]))
    m = nb.get("[mario]", "")
    check(close(nums(m, "off"), [0.1, -0.05, 0.02]) and close(nums(m, "rot"), [5, 0, -3]), "[mario] off and rot saved")
    check(re.search(r"^scale = 1\.2\b", m, re.M) is not None and 'how = "manual"' in m, "[mario] scale = 1.2, how = \"manual\"")
    check(all(nb.get(k) == v for k, v in ob.items() if k != "[mario]") and set(nb) == set(ob), "every other ssb64 anchor block byte for byte")
    check(all(open(os.path.join(anchors, n)).read() == t for n, t in orig.items() if n != "ssb64.toml"), "the other games' anchor files untouched")
    ok, log = run("glasses", "11_glasses_reload.png")
    check(ok and "propstudio: glasses ssb64 mario c00: manual slot" in log and "off (0.100 -0.050 0.020) rot (5.0 0.0 -3.0) scale 1.200" in log,
          "a second run loads the tweak back")

    print("2. shirt: boxes, both sides, a joint cut, the face box saved, loaded back")
    ok, log = run("shirt", "20_shirt_edit.png", SM_PROP_POSE="T", SM_PROP_VIEW="front",
                  SM_PROP_EDIT="front=-60,80,60,200;back=-50,70,50,210;side=both;cut=joint12;face=0.3,0.1,0.4,0.3;save")
    check(ok and "propstudio: shirt ssb64 mario c00: block" in log, "the shirt run sets Mario up with his block")
    now = open(os.path.join(suits, "decal_boxes.toml")).read()
    nb, ob = blocks(now), blocks(boxes0)
    m = dict(nb).get("[ssb64.mario]", "")
    check(close(nums(m, "front"), [-60, 80, 60, 200]) and close(nums(m, "back"), [-50, 70, 50, 210]), "[ssb64.mario] front and back boxes saved")
    check('side = "both"' in m and re.search(r'^cut = \["joint12"\]', m, re.M) is not None, "side = \"both\", cut = [\"joint12\"]")
    check(m.startswith("[ssb64.mario]\n# anchor joint0 at the bind pose"), "the block's comment kept")
    check([k for k, _ in nb] == [k for k, _ in ob] and all(a == b for (k, a), (_, b) in zip(nb, ob) if k != "[ssb64.mario]"),
          "the head and every other block byte for byte")
    fix = os.path.join(art, "faces_fix.toml")
    check(os.path.exists(fix) and re.search(r'^"standin\.png" = \[0\.3000, 0\.1000, 0\.4000, 0\.3000\]$', open(fix).read(), re.M) is not None,
          "faces_fix.toml has the picture's face box")
    check(open(os.path.join(art, "faces.toml")).read() == faces0, "faces.toml untouched")
    check(os.path.exists(os.path.join(cache, "suits", "ssb64", "mario.s0.bin")), "the regions bake is in the cache")
    ok, log = run("shirt", "21_shirt_reload.png", SM_PROP_LIST="1")
    check(ok and "side 2 front [-60.00 80.00 60.00 200.00] back [-50.00 70.00 50.00 210.00] skip 0 cut 1 keep 0 face [0.300 0.100 0.400 0.300] (fixed)" in log,
          "a second run loads the boxes, the cut and the face back")
    check("list shirt ssb64 mario c00: 1 box, face fixed" in log, "the list marks Mario's costume corrected")

    print("3. a flag kept")
    ok, log = run("shirt", "30_flag.png", SM_PROP_EDIT="flag")
    ok2, log = run("shirt", "31_flag_list.png", SM_PROP_LIST="1")
    check(ok and ok2 and re.search(r"list shirt ssb64 mario c00: .* flagged", log) is not None, "the flag is listed on the next run")
    check("shirt ssb64 mario c00" in open(os.path.join(cache, "propstudio", "flags.txt")).read(), "flags.txt keeps it")

    print("4. suit: regions, hide, offset, a detail's tweak, the set's colour, a knob saved, loaded back")
    bake = os.path.join(cache, "suits", "ssb64", "mario.s0.bin")
    bake0 = os.path.getmtime(bake) if os.path.exists(bake) else 0
    ok, log = run("suit", "40_suit_edit.png", SM_PROP_EDIT="region=joint10:shirt;hide=#3;offset=0.02;shirt_front=0.1,0.05,1.1;"
                                                         "setcolor=#336699;tune=skirt_length:0.7;save")
    check(ok and "propstudio: suit ssb64 mario c00: auto humanoid" in log, "the suit run sets Mario up from his block")
    now = open(os.path.join(suits, "ssb64.toml")).read()
    nb, ob = blocks(now), blocks(suits0["ssb64.toml"])
    m, m0 = dict(nb).get("[mario]", ""), dict(ob).get("[mario]", "")
    check('how = "manual"' in m and re.search(r'^shirt = \[.*"joint10"', m, re.M) is not None and '"joint10"' not in
          (re.search(r"^none = .*$", m, re.M) or re.search("$", "")).group(0), "[mario]: how = \"manual\", joint10 moved from none to shirt")
    check(re.search(r'^hide = \["#3"\]$', m, re.M) is not None and re.search(r"^offset = 0\.0200$", m, re.M) is not None and
          close(nums(m, "shirt_front"), [0.1, 0.05, 1.1]), "[mario]: hide, offset and shirt_front saved")
    changed = [a for a in m0.splitlines() if a not in m.splitlines()]
    check(all(re.match(r"^(how|shirt|none|hide) = ", a) for a in changed) and m.splitlines()[:2] == m0.splitlines()[:2],
          "[mario]: only the changed lines rewritten, its comment kept")
    check([k for k, _ in nb] == [k for k, _ in ob] and all(a == b for (k, a), (_, b) in zip(nb, ob) if k != "[mario]"),
          "the rest of ssb64.toml byte for byte")
    check(all(open(os.path.join(suits, n)).read() == t for n, t in suits0.items() if n not in ("ssb64.toml", "sets.toml", "decal_boxes.toml")),
          "the other games' suit files untouched")
    sets, sets0 = open(os.path.join(suits, "sets.toml")).read(), suits0["sets.toml"]
    sb, sb0 = blocks(sets), dict(blocks(sets0))
    check(re.search(r'^color = "#336699"$', dict(sb).get("[set.business]", ""), re.M) is not None, "[set.business] color = \"#336699\"")
    check(all(sb0.get(k, "").rstrip("\n") == v.rstrip("\n") for k, v in sb if k not in ("[set.business]", "[tuning]")) and sb[-1][0] == "[tuning]" and
          re.search(r"^skirt_length = 0\.7$", sb[-1][1], re.M) is not None, "the other sets unchanged, [tuning] skirt_length = 0.7 at the end")
    check(os.path.exists(bake) and os.path.getmtime(bake) >= bake0, "the regions bake remade")
    ok, log = run("suit", "41_suit_reload.png", SM_PROP_LIST="1")
    check(ok and "propstudio: suit ssb64 mario c00: manual humanoid, shirt 2 pants 1 none 4 hide 1" in log and "offset 0.0200" in log and
          "set business #336699" in log and "propstudio: suit ssb64 mario c00: shirt_front [0.100 0.050 1.100]" in log,
          "a second run loads the suit's edits back")
    check("list suit ssb64 mario c00: 1 corrected (manual)" in log, "the list marks Mario's costume corrected")

    if FAILS:
        print(f"{len(FAILS)} failed; the scratch folder: {tmp}")
        return 1
    shutil.rmtree(tmp if len(sys.argv) > 2 else os.path.join(tmp, "cache"), ignore_errors=True)
    print("ok: the prop studio")
    return 0


if __name__ == "__main__":
    sys.exit(main())
