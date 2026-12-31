#!/usr/bin/env python3
"""weeb_masks.py: turns the WEEB TRASH theme's cut-outs of the old form (RGBA PNGs: the picture with the character's matte as alpha) into
masks (the matte alone, an 8-bit grey PNG: about 30 times smaller), in place.

    python3 tools/themes/weeb_masks.py [--media DIR] [--dry-run] [--log FILE]

For each cut/<path>.png under DIR (default data_night/themes/weeb_trash/media) whose picture is there (cut.toml's entry naming it, else
<path> with the picture's extension): checks that it is that picture (the same size, and its colour where the matte is at least half
the picture's own: tools/themes/weeb_cutout.py kept it there and changed only the colour under the clearer texels, which the engine
recomputes, engine/frontend/weebcut.c), writes cut/<path>.mask.png, reads it back and checks it is the alpha exactly, and only then
deletes the RGBA. cut.toml's entries then name the masks. A cut-out failing a check is kept as it is and listed. The converted files'
names go to FILE (default DIR/cut/masks_converted.txt), with the totals before and after. Run again: nothing left to do.
Needs numpy and opencv (cv2), as weeb_cutout.py. The media folder is gitignored (the pictures are third-party): nothing here is in the repo.
"""
import argparse
import os
import re
import sys
import time
import tomllib

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
EXTS = (".jpg", ".jpeg", ".png", ".webp")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--media", default=os.path.join(ROOT, "data_night", "themes", "weeb_trash", "media"))
    ap.add_argument("--dry-run", action="store_true", help="check and count, write and delete nothing")
    ap.add_argument("--log", default="", help="the converted files' list (default DIR/cut/masks_converted.txt)")
    a = ap.parse_args()
    import cv2
    import numpy as np
    media = os.path.abspath(a.media)
    toml_path = os.path.join(media, "cut.toml")
    cuts = {}
    if os.path.exists(toml_path):
        with open(toml_path, "rb") as f:
            cuts = tomllib.load(f).get("cut", {})
    pic_of = {v[0]: k for k, v in cuts.items() if v and v[0]}   # cut-out -> picture, both relative to the folder
    todo = []
    for d, _, files in os.walk(os.path.join(media, "cut")):
        for n in files:
            if n.endswith(".png") and not n.endswith((".mask.png", ".part.png")):
                todo.append(os.path.relpath(os.path.join(d, n), media))
    todo.sort()
    done, failed, before, after = [], [], 0, 0
    t0 = time.time()
    for i, rel in enumerate(todo):
        path = os.path.join(media, rel)
        pic = pic_of.get(rel)
        if not pic:   # (a cut-out cut.toml no longer names: its picture by name)
            stem = os.path.splitext(os.path.relpath(rel, "cut"))[0]
            pic = next((stem + e for e in EXTS if os.path.exists(os.path.join(media, stem + e))), None)
        if not pic or not os.path.exists(os.path.join(media, pic)):
            failed.append((rel, "no picture"))
            continue
        rgba = cv2.imread(path, cv2.IMREAD_UNCHANGED)
        bgr = cv2.imread(os.path.join(media, pic))
        if rgba is None or rgba.dtype != np.uint8 or rgba.ndim != 3 or rgba.shape[2] != 4:
            failed.append((rel, "not an 8-bit RGBA PNG"))
            continue
        if bgr is None or bgr.shape[:2] != rgba.shape[:2]:
            failed.append((rel, "not the picture's size"))
            continue
        alpha = np.ascontiguousarray(rgba[..., 3])
        solid = alpha >= 128
        diff = int(np.abs(rgba[..., :3].astype(np.int16) - bgr.astype(np.int16)).max(axis=2)[solid].max()) if solid.any() else 0
        if diff:
            failed.append((rel, f"colour under the matte differs from the picture's (by up to {diff})"))
            continue
        out_rel = rel[:-4] + ".mask.png"
        out = os.path.join(media, out_rel)
        size_in = os.path.getsize(path)
        if not a.dry_run:
            tmp = out[:-4] + ".part.png"
            if not cv2.imwrite(tmp, alpha, [cv2.IMWRITE_PNG_COMPRESSION, 9]):
                failed.append((rel, "the mask could not be written"))
                continue
            back = cv2.imread(tmp, cv2.IMREAD_UNCHANGED)
            if back is None or back.shape != alpha.shape or back.dtype != np.uint8 or not np.array_equal(back, alpha):
                os.remove(tmp)
                failed.append((rel, "the mask read back differs"))
                continue
            os.replace(tmp, out)
            os.remove(path)
            size_out = os.path.getsize(out)
        else:
            ok, buf = cv2.imencode(".png", alpha, [cv2.IMWRITE_PNG_COMPRESSION, 9])
            size_out = len(buf)
        before += size_in
        after += size_out
        done.append((rel, out_rel, size_in, size_out))
        if (i + 1) % 200 == 0:
            print(f"  {i + 1}/{len(todo)} ({time.time() - t0:.0f} s)", flush=True)
    if done and not a.dry_run and os.path.exists(toml_path):   # cut.toml's entries renamed: `= ["cut/img/1.png", ...` -> `.mask.png`
        ren = {r: o for r, o, _, _ in done}
        with open(toml_path, encoding="utf-8") as f:
            text = f.read()
        text = re.sub(r'(=\s*\[\s*")([^"]+)(")', lambda m: m.group(1) + ren.get(m.group(2), m.group(2)) + m.group(3), text)
        text = text.replace("each picture's cut-out (the picture with the character's matte as alpha;",
                            "each picture's cut-out (its matte as a grey PNG, or the picture with the matte as alpha;")
        with open(toml_path + ".part", "w", encoding="utf-8") as f:
            f.write(text)
        os.replace(toml_path + ".part", toml_path)
    mb = lambda n: n / 1e6
    print(f"weeb_masks: {len(done)} of {len(todo)} cut-outs {'would be ' if a.dry_run else ''}masks, {mb(before):.1f} MB -> {mb(after):.1f} MB "
          f"({time.time() - t0:.0f} s); {len(failed)} kept as they were")
    for rel, why in failed:
        print(f"  kept: {rel}: {why}")
    if done and not a.dry_run:
        log = a.log or os.path.join(media, "cut", "masks_converted.txt")
        with open(log, "a", encoding="utf-8") as f:
            f.write(f"# weeb_masks.py {time.strftime('%Y-%m-%d %H:%M:%S')}: {len(done)} RGBA cut-outs -> masks, "
                    f"{before} bytes -> {after} bytes; {len(failed)} kept\n")
            for r, o, si, so in done:
                f.write(f"{r} {si} -> {o} {so}\n")
        print(f"  list: {log}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
