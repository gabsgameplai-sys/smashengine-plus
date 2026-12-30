#!/usr/bin/env python3
"""weeb_cutout.py: cuts the character out of each of the WEEB TRASH theme's pictures, once, for the decal tee.

    python3 tools/themes/weeb_cutout.py --model ISNET.onnx [--fetch] [--media DIR] [--only GLOB] [--sheet DIR] [--force] [--rgba]

Reads DIR/art.toml (default data_night/themes/weeb_trash/media) and every picture it names, runs an anime character segmentation model on each
and writes, beside the pictures:

    DIR/cut/<picture's path, .mask.png>   the character's matte alone (8-bit grey PNG, lossless, the picture's own size)
    DIR/cut.toml                          one line per picture: its cut-out (or "" when it is kept whole) and the matte's share of the picture

    "img/4003.jpg" = ["cut/img/4003.mask.png", 0.412]   # cut
    "img/9.jpg" = ["", 0.012]                            # whole: no character found

The engine (engine/frontend/weebart.c) draws a picture's cut-out on the decal tee when cut.toml names one: where the matte is clear the
fighter's own model shows. It joins the picture's colour with the mask (engine/frontend/weebcut.c), giving what --rgba writes: the
picture with the matte as its alpha (RGBA PNG, about 30 times the mask's size; the form before 2026-12-24, still read), the colour
under the half-clear texels the bleed below. tools/themes/weeb_masks.py turns cut-outs of that old form into masks. The media folder is gitignored (the pictures are third-party): the cut-outs and cut.toml stay there too, never
in the repo.

The matte is the model's soft output (edges kept soft, not thresholded), with: the faint haze under HAZE cleared, what's over SOLID
made solid and between them stretched; specks removed (the matte's parts, at a 0.5 cut, smaller than SPECK of the largest part, cleared with a soft border);
the colour under the clear and half-clear texels replaced by the nearest character's colour (no background fringe when the engine
filters it). A picture whose largest part is under EMPTY of the picture (no character found) or whose matte covers over FULL of it (the
character fills the frame: nothing to cut) is kept whole and listed, as is one whose matte covers under SCANT of it (the pictures
are head-and-shoulders: a cut that small lost most of the character).

The model is SkyTNT's anime-segmentation ISNet (Apache-2.0, https://github.com/SkyTNT/anime-segmentation; weights
https://huggingface.co/skytnt/anime-seg, isnetis.onnx), run with onnxruntime. Neither is part of the repo: pass --model (with --fetch it
is downloaded there when missing, checked against its SHA-256) and run this with a Python that has onnxruntime, opencv (cv2) and numpy,
e.g. a venv outside the repo. --sheet writes review contact sheets (each picture beside its cut-out on a grey checker) into DIR; they show
the pictures, so they go somewhere local, never into the repo.
"""
import argparse
import fnmatch
import hashlib
import os
import sys
import time
import tomllib
import urllib.request

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
MODEL_URL = "https://huggingface.co/skytnt/anime-seg/resolve/493cb60893f47441b26ec4fb9a306bce9e342982/isnetis.onnx"
MODEL_SHA256 = "f15622d853e8260172812b657053460e20806f04b9e05147d49af7bed31a6e99"
SIZE = 1024      # the model's input side: the picture fitted inside, centred, the rest black
HAZE = 0.04      # matte under this: clear
SOLID = 0.75     # matte over this: solid; between the two stretched (the model is unsure inside some characters: they came out see-through)
SPECK = 0.04     # a part of the matte (at 0.5) under this share of the largest part's area: cleared
EMPTY = 0.03     # the largest part under this share of the picture: no character, kept whole
SCANT = 0.25     # the matte covering under this share: kept whole too (on these head-and-shoulders pictures every such cut lost half the character)
FULL = 0.995     # the matte covering over this share of the picture: kept whole (nothing to cut; at 0.97 the cut still trimmed real background)
LOW, HIGH = 0.25, 0.95   # coverage outside these: on the review sheet's doubtful list


def fetch(path):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    tmp = path + ".part"
    print(f"weeb_cutout: fetching the model into {path}")
    urllib.request.urlretrieve(MODEL_URL, tmp)
    h = hashlib.sha256()
    with open(tmp, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    if h.hexdigest() != MODEL_SHA256:
        os.remove(tmp)
        sys.exit(f"weeb_cutout: the model's SHA-256 is {h.hexdigest()}, not {MODEL_SHA256}")
    os.replace(tmp, path)


def matte_of(np, cv2, sess, rgb):
    """The model's matte (float 0..1, the picture's size). As SkyTNT's own inference: the picture scaled to fit SIZE, centred on black."""
    h, w = rgb.shape[:2]
    k = SIZE / max(w, h)
    nw, nh = max(1, round(w * k)), max(1, round(h * k))
    x0, y0 = (SIZE - nw) // 2, (SIZE - nh) // 2
    pad = np.zeros((SIZE, SIZE, 3), np.float32)
    pad[y0:y0 + nh, x0:x0 + nw] = cv2.resize(rgb, (nw, nh), interpolation=cv2.INTER_AREA if k < 1 else cv2.INTER_CUBIC).astype(np.float32) / 255.0
    out = sess.run(None, {sess.get_inputs()[0].name: pad.transpose(2, 0, 1)[None]})[0][0, 0]
    return np.clip(cv2.resize(out[y0:y0 + nh, x0:x0 + nw], (w, h), interpolation=cv2.INTER_LINEAR), 0.0, 1.0)


def clean(np, cv2, m):
    """The matte cleaned (haze, solid, specks) and its parts: (matte, largest part's share, parts kept, parts dropped)."""
    h, w = m.shape
    m = np.clip((m - HAZE) / (SOLID - HAZE), 0.0, 1.0).astype(np.float32)
    n, lab, st, _ = cv2.connectedComponentsWithStats((m >= 0.5).astype(np.uint8), connectivity=8)
    if n <= 1:
        return np.zeros_like(m), 0.0, 0, 0
    areas = st[1:, cv2.CC_STAT_AREA]
    big = areas.max()
    keep_ids = [i + 1 for i, a in enumerate(areas) if a >= SPECK * big]
    keep = np.isin(lab, keep_ids).astype(np.uint8)
    # the kept parts grown a little and feathered: their soft edges stay, a speck's (and the haze around it) goes
    r = max(2, round(min(w, h) * 0.02))
    grown = cv2.dilate(keep, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (2 * r + 1, 2 * r + 1)))
    feather = cv2.GaussianBlur(grown.astype(np.float32), (0, 0), r / 2.0)
    m = m * np.clip(feather * 2.0 - 0.0, 0.0, 1.0) * grown
    return m, big / float(w * h), len(keep_ids), len(areas) - len(keep_ids)


def bleed(np, cv2, rgb, m):
    """The colour under the clear and half-clear texels: the nearest character's (a normalised blur pyramid of the solid texels)."""
    known = (m >= 0.5).astype(np.float32)
    if known.sum() == 0:
        return rgb
    src = rgb.astype(np.float32)
    fill = np.zeros_like(src)
    have = np.zeros(m.shape, np.float32)
    s = 1.0
    while have.min() < 1e-3 and s < max(m.shape) * 2:
        wb = cv2.GaussianBlur(known, (0, 0), s)
        cb = cv2.GaussianBlur(src * known[..., None], (0, 0), s)
        ok = (wb > 1e-4) & (have < 1e-3)
        fill[ok] = cb[ok] / wb[ok][..., None]
        have[ok] = 1.0
        s *= 2.0
    out = np.where(known[..., None] > 0, src, fill)
    return np.clip(out + 0.5, 0, 255).astype(np.uint8)


def face_note(fb, m):
    """"cut", or "cut, face off the matte" when the face anchor's centre (faces.toml) is in the clear: the cut-out missed the face."""
    if m is not None and fb and fb[2] > 0:
        fx, fy = int((fb[0] + fb[2] / 2) * m.shape[1]), int((fb[1] + fb[3] / 2) * m.shape[0])
        if m[min(fy, m.shape[0] - 1), min(fx, m.shape[1] - 1)] < 0.5:
            return "cut, face off the matte"
    return "cut"


def checker(np, h, w, cell=8):
    yy, xx = np.mgrid[0:h, 0:w]
    return np.where(((yy // cell + xx // cell) & 1)[..., None] == 1, 96, 64).astype(np.uint8).repeat(3, axis=2)


def sheet(np, cv2, out_dir, name, items, cols=6, cell=180):
    """A contact sheet: each picture and its cut-out on a checker side by side, its coverage and note under them."""
    if not items:
        return None
    rows = (len(items) + cols - 1) // cols
    cw = cell * 2 + 6
    canvas = np.full((rows * (cell + 18), cols * cw, 3), 24, np.uint8)
    for i, (path, cut, rel, note) in enumerate(items):
        img = cv2.imread(path)
        if img is None:
            continue
        h, w = img.shape[:2]
        s = min(cell / w, cell / h)
        sw, sh = max(1, int(w * s)), max(1, int(h * s))
        r, c = divmod(i, cols)
        y, x = r * (cell + 18), c * cw
        canvas[y:y + sh, x:x + sw] = cv2.resize(img, (sw, sh), interpolation=cv2.INTER_AREA)
        rgba = cv2.imread(cut, cv2.IMREAD_UNCHANGED) if cut and os.path.exists(cut) else None
        if rgba is not None:
            if rgba.ndim == 2:   # (a mask: the picture's own colour under it; the engine's bleed only changes the half-clear edge)
                rgba = np.dstack([img, rgba])
            rgba = cv2.resize(rgba, (sw, sh), interpolation=cv2.INTER_AREA)
            a = rgba[..., 3:4].astype(np.float32) / 255.0
            comp = rgba[..., :3].astype(np.float32) * a + checker(np, sh, sw).astype(np.float32) * (1 - a)
            canvas[y:y + sh, x + cell + 6:x + cell + 6 + sw] = comp.astype(np.uint8)
        else:
            cv2.putText(canvas, "whole", (x + cell + 40, y + cell // 2), cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 200, 255), 2)
        cv2.putText(canvas, f"{os.path.basename(rel)} {note}", (x + 2, y + cell + 13), cv2.FONT_HERSHEY_SIMPLEX, 0.38, (230, 230, 230), 1)
    p = os.path.join(out_dir, name)
    cv2.imwrite(p, canvas)
    return p


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--media", default=os.path.join(ROOT, "data_night", "themes", "weeb_trash", "media"))
    ap.add_argument("--model", required=True, help="isnetis.onnx (SkyTNT's anime-segmentation)")
    ap.add_argument("--fetch", action="store_true", help="download the model to --model when it is missing")
    ap.add_argument("--only", default="", help="only pictures whose relative path matches this glob (cut.toml then keeps the others' lines)")
    ap.add_argument("--force", action="store_true", help="cut pictures again even when their cut-out is newer than the picture")
    ap.add_argument("--sheet", default="", help="write review contact sheets here (local only: they show the pictures)")
    ap.add_argument("--rgba", action="store_true", help="write the old form: the picture with the matte as alpha (RGBA PNG) instead of the mask")
    a = ap.parse_args()
    if not os.path.exists(a.model):
        if not a.fetch:
            sys.exit(f"weeb_cutout: no model at {a.model} (pass --fetch to download it there)")
        fetch(a.model)
    import cv2
    import numpy as np
    import onnxruntime as ort
    sess = ort.InferenceSession(a.model, providers=["CPUExecutionProvider"])
    with open(os.path.join(a.media, "art.toml"), "rb") as f:
        art = tomllib.load(f).get("art", [])
    faces = {}
    try:
        with open(os.path.join(a.media, "faces.toml"), "rb") as f:
            faces = tomllib.load(f).get("faces", {})
    except FileNotFoundError:
        pass
    old = {}
    try:
        with open(os.path.join(a.media, "cut.toml"), "rb") as f:
            old = tomllib.load(f).get("cut", {})
    except FileNotFoundError:
        pass
    games = {}
    for e in art:
        games.setdefault(e["image"], []).append(e.get("game", "?"))
    pics = sorted(games)
    todo = [p for p in pics if fnmatch.fnmatch(p, a.only)] if a.only else pics
    rows = {p: (old[p][0], float(old[p][1])) for p in pics if p in old and p not in todo}
    notes, doubt, per_game = {}, [], {}
    stats = {"cut": 0, "whole_empty": 0, "whole_full": 0, "missing": 0, "reused": 0, "specks": 0}
    t0 = time.time()
    for i, rel in enumerate(todo):
        path = os.path.join(a.media, rel)
        cut_rel = os.path.join("cut", os.path.splitext(rel)[0] + (".png" if a.rgba else ".mask.png"))
        cut = os.path.join(a.media, cut_rel)
        if not a.force and rel in old and old[rel][0] and os.path.exists(path) and os.path.exists(os.path.join(a.media, old[rel][0])):
            if os.path.getmtime(os.path.join(a.media, old[rel][0])) >= os.path.getmtime(path):   # (a picture kept whole: tried again each run)
                rows[rel] = (old[rel][0], float(old[rel][1]))
                stats["reused"] += 1
                al = cv2.imread(os.path.join(a.media, old[rel][0]), cv2.IMREAD_UNCHANGED)
                al = al if al is None or al.ndim == 2 else al[..., 3] if al.shape[2] == 4 else None   # (a mask, or the old form's alpha)
                notes[rel] = (face_note(faces.get(rel), al.astype(np.float32) / 255.0 if al is not None else None), float(old[rel][1]), 0)
                continue
        bgr = cv2.imread(path)
        if bgr is None:
            stats["missing"] += 1
            continue
        rgb = cv2.cvtColor(bgr, cv2.COLOR_BGR2RGB)
        m, largest, kept, dropped = clean(np, cv2, matte_of(np, cv2, sess, rgb))
        cover = float(m.mean())
        stats["specks"] += dropped > 0
        if largest < EMPTY:
            rows[rel] = ("", cover)
            stats["whole_empty"] += 1
            notes[rel] = ("whole: no character", cover, dropped)
        elif cover < SCANT:
            rows[rel] = ("", cover)
            stats["whole_scant"] = stats.get("whole_scant", 0) + 1
            notes[rel] = ("whole: little character found", cover, dropped)
        elif cover > FULL:
            rows[rel] = ("", cover)
            stats["whole_full"] += 1
            notes[rel] = ("whole: fills the frame", cover, dropped)
        else:
            os.makedirs(os.path.dirname(cut), exist_ok=True)
            alpha = np.clip(m * 255.0 + 0.5, 0, 255).astype(np.uint8)
            if a.rgba:
                out = np.dstack([bleed(np, cv2, rgb, m), alpha])
                cv2.imwrite(cut, cv2.cvtColor(out, cv2.COLOR_RGBA2BGRA), [cv2.IMWRITE_PNG_COMPRESSION, 6])
            else:
                cv2.imwrite(cut, alpha, [cv2.IMWRITE_PNG_COMPRESSION, 9])
            other = os.path.join(a.media, "cut", os.path.splitext(rel)[0] + (".mask.png" if a.rgba else ".png"))
            if os.path.exists(other):   # (the picture's cut-out in the other form, from an earlier run: replaced)
                os.remove(other)
            rows[rel] = (cut_rel, cover)
            stats["cut"] += 1
            notes[rel] = (face_note(faces.get(rel), m), cover, dropped)
        if (i + 1) % 100 == 0:
            print(f"  {i + 1}/{len(todo)} ({time.time() - t0:.0f} s)", flush=True)
    out = os.path.join(a.media, "cut.toml")
    with open(out, "w") as f:
        f.write("# Written by tools/themes/weeb_cutout.py: each picture's cut-out (its matte as a grey PNG, or the picture\n")
        f.write("# with the matte as alpha; \"\" = kept whole) and the matte's share of the picture. Local only, like the pictures (the media folder is gitignored).\n\n[cut]\n")
        for rel in sorted(rows):
            c, cov = rows[rel]
            n = notes.get(rel, ("cut" if c else "whole", cov, 0))[0]
            f.write(f'"{rel}" = ["{c}", {cov:.4f}]   # {n}\n')
    dt = time.time() - t0
    print(f"weeb_cutout: {len(rows)} pictures -> {out} ({dt:.0f} s, {dt / max(1, len(todo) - stats['reused']):.2f} s a picture)")
    print("  " + ", ".join(f"{k} {v}" for k, v in stats.items()))
    whole = [r for r in sorted(rows) if not rows[r][0]]
    if whole:
        print("  kept whole: " + ", ".join(f"{r} ({notes.get(r, ('', 0, 0))[0]})" for r in whole))
    if a.sheet:
        os.makedirs(a.sheet, exist_ok=True)
        for rel in sorted(notes):
            note, cov, dropped = notes[rel]
            item = (os.path.join(a.media, rel), os.path.join(a.media, rows[rel][0]) if rows[rel][0] else "", rel, f"{cov:.2f} {note}" + (f" -{dropped}" if dropped else ""))
            if not rows[rel][0] or "face off" in note or cov < LOW or cov > HIGH:
                doubt.append(item)
            for g in set(games[rel]):
                per_game.setdefault(g, []).append(item)
        # the most doubtful first: kept whole, the face off the matte, little matte, then nearly all of the picture
        doubt.sort(key=lambda it: (0 if "whole" in it[3] else 1 if "face off" in it[3] else 2 if float(it[3].split()[0]) < LOW else 3, it[2]))
        p = sheet(np, cv2, a.sheet, "cut_doubtful.png", doubt[:120])
        if p:
            print(f"  sheet {p} ({len(doubt)} doubtful{', the first 120 shown' if len(doubt) > 120 else ''})")
        for g, items in sorted(per_game.items()):
            step = max(1, len(items) // 36)
            p = sheet(np, cv2, a.sheet, f"cut_sample_{g}.png", items[::step][:36])
            if p:
                print(f"  sheet {p}")


if __name__ == "__main__":
    main()
