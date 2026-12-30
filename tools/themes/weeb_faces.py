#!/usr/bin/env python3
"""weeb_faces.py: finds the face in each of the WEEB TRASH theme's pictures, once, for the decal tee's anchor.

    python3 tools/themes/weeb_faces.py --face-model ONNX --head-model ONNX [--fetch] [--chain face,head,cascade,matte]
                                       [--model XML] [--media DIR] [--out FILE] [--only GLOB] [--sheet DIR]

Reads DIR/art.toml (default data_night/themes/weeb_trash/media) and every picture it names, finds each one's face and writes DIR/faces.toml
beside them (or --out FILE): one line per picture, its face box as fractions of the picture (x, y of the top-left corner, w, h), and how it
was found:

    "img/4003.jpg" = [0.3120, 0.1410, 0.2810, 0.2500]   # 1 face (face 0.91)
    "img/10229.jpg" = [0.1200, 0.2800, 0.6200, 0.4500]  # head 0.89 -> face
    "img/13593.jpg" = [0.2300, 0.2600, 0.5600, 0.3500]  # head 0.18 -> face, unsure
    "img/12.jpg" = [0.1450, 0.2000, 0.7100, 0.4400]     # matte: the cut-out's top -> face

A picture with no usable face gets [0.5, 0.5, 0, 0] (no box: the engine falls back to a fixed box, a portrait's upper middle). The media
folder is gitignored (the pictures are third-party): faces.toml stays there too, never in the repo.

The detectors, tried in --chain's order until one gives a box (default face,head,cascade; cascade only with --model):
- face: DeepGHS's anime face detector (face_detect_v1.4_s, https://huggingface.co/deepghs/anime_face_detection; a YOLOv8 ONNX model, the
  repository MIT, the ONNX file's own metadata naming Ultralytics' AGPL-3.0), boxes at confidence FACE_CONF or more.
- head: DeepGHS's anime head detector (head_detect_v2.0_s, https://huggingface.co/deepghs/anime_head_detection; the same), boxes at
  HEAD_CONF or more, turned into a face-like box (HEAD_TO_FACE: the head box's lower part, inset at the sides, measured as the median
  face-in-head box over the 1602 pictures where both found one) so the decal fit's square sits on the face, not the hair.
- cascade: nagadomi's lbpcascade_animeface (MIT, https://github.com/nagadomi/lbpcascade_animeface) with OpenCV 4 (5 dropped the cascade
  classifier), then OpenCV's own frontal-face cascade; the 2026-12-20 detector (pass --model, the anime cascade's XML). --chain cascade
  alone gives that run's file again.
- matte: the head estimated from the top of the picture's cut-out (cut.toml, tools/themes/weeb_cutout.py) and turned into a face box the
  same way: a rough last resort for pictures no detector reads (flagged "matte" in the file). Not in the default chain: on the 2026-12-22
  set its box was mostly the engine's own no-face box moved a little, and where the matte's top was an ear, a crest or a hat it was worse.
When neither DeepGHS detector finds a box at its threshold, both are tried again down to LOW_CONF (noted "unsure"), before cascade/matte.
Both DeepGHS models run as their own inference does (the picture scaled down to a 640 px long side if larger, never up, its sides
rounded up to a multiple of 32; RGB 0..1; non-maximum suppression at an IoU of 0.7).

Which box, when there are several: boxes whose side is under that detector's floor (MIN_SIDE, a share of the picture's short side) are
dropped (a speck in the background never becomes the anchor); of the rest the largest wins, and when another is nearly as large
(AREA_TIE of its area) the one nearer the picture's centre wins, or the two's union when they overlap (one face found twice).

Requirements: none of the models is part of the repo. Run this with a Python that has onnxruntime, opencv (cv2) and numpy, e.g. a venv
outside the repo; pass the models' paths (with --fetch they are downloaded there when missing, at a fixed revision, checked against their
SHA-256). --sheet writes contact sheets of the boxes (the pictures shrunk, the boxes drawn) into DIR for checking by eye; they show the
pictures, so they go somewhere local, never into the repo.
"""
import argparse
import fnmatch
import hashlib
import math
import os
import sys
import tomllib
import urllib.request

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
MODELS = {   # the DeepGHS models: URL at a fixed revision, SHA-256
    "face": ("https://huggingface.co/deepghs/anime_face_detection/resolve/784dc4c0bb692351ddcdbe6131a050b17d3025d5/face_detect_v1.4_s/model.onnx",
             "403b5bc93b6ff789b7d183418df4a1364049bac00c24acd927604a7ff6891483"),
    "head": ("https://huggingface.co/deepghs/anime_head_detection/resolve/06604feee81983792a57c21081e539c0ae229833/head_detect_v2.0_s/model.onnx",
             "6679f9b71192298bbf174d82e9e5581c3237b0c3dc67deace7cdbf686b070a00"),
}
FACE_CONF = 0.307  # the models' own F1-best thresholds (their threshold.json); on these pictures 0.15..0.5 changes the found count by
HEAD_CONF = 0.413  # under 2% (the 2026-12-22 review: every face box between 0.307 and 0.5 was a real face)
LOW_CONF = 0.15    # the unsure pass: when no detector finds a box at its threshold, the DeepGHS ones are tried again down to this (on
                   # the 2026-12-22 set, 22 pictures' best boxes between 0.15 and the thresholds were all real heads and faces of mascots,
                   # robots and animals but one, a sliver the size floor drops); noted "unsure" in the file
MIN_SIDE = {"face": 0.15, "head": 0.25, "cascade": 0.25}  # a box's side under this share of the picture's short side: dropped (the
                   # pictures are head-and-shoulders portraits: the cascade's boxes under a quarter were eyes, hands and badges; the
                   # DeepGHS face boxes are tighter, and its few between 0.15 and 0.25 were real faces of small or far characters)
HEAD_TO_FACE = (0.145, 0.31, 0.71, 0.69)  # a face box in its head box's fractions (x, y, w, h): the median of 1602 pictures' pairs
AREA_TIE = 0.70    # another box at least this share of the largest's area: a tie, settled by nearness to the centre (or the union)
NO_FACE = (0.5, 0.5, 0.0, 0.0)
MIN_NEIGHBOURS = (2, 5)  # the anime cascade's, OpenCV's (the size floor weeds out the anime one's extra specks)
UPSCALE_TO = 450  # the cascades' input: the picture enlarged to this short side
INFER_MAX, ALIGN, NMS_IOU = 640, 32, 0.7   # the DeepGHS models' input: long side at most this, sides a multiple of ALIGN
MATTE_ALPHA = 128  # the cut-out's alpha from which a texel is the character's (matte fallback)
MATTE_MIN_W = 0.30  # the matte's head under this share of the short side: none (an ear, a horn or a helmet's crest at the top; 2026-12-22 review)
SOURCE_COLOUR = {"face": (0, 220, 0), "head": (255, 160, 0), "cascade": (0, 220, 220), "matte": (255, 0, 255)}  # (BGR, the sheets)


def fetch(kind, path):
    url, sha = MODELS[kind]
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    tmp = path + ".part"
    print(f"weeb_faces: fetching the {kind} model into {path}")
    urllib.request.urlretrieve(url, tmp)
    h = hashlib.sha256()
    with open(tmp, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    if h.hexdigest() != sha:
        os.remove(tmp)
        sys.exit(f"weeb_faces: the {kind} model's SHA-256 is {h.hexdigest()}, not {sha}")
    os.replace(tmp, path)


def yolo(np, cv2, sess, img, conf):
    """A DeepGHS YOLOv8 model's boxes (pixels, with their scores) on a BGR picture, as its own inference: scaled down to INFER_MAX if
    larger, sides rounded up to ALIGN, RGB 0..1; the output (1, 4 + classes, anchors) of centre and size, one class; NMS."""
    h, w = img.shape[:2]
    r = min(1.0, INFER_MAX / max(w, h))
    nw, nh = int(math.ceil(w * r / ALIGN) * ALIGN), int(math.ceil(h * r / ALIGN) * ALIGN)
    x = cv2.resize(cv2.cvtColor(img, cv2.COLOR_BGR2RGB), (nw, nh), interpolation=cv2.INTER_AREA if r < 1 else cv2.INTER_LINEAR)
    o = sess.run(None, {sess.get_inputs()[0].name: (x.astype(np.float32) / 255.0).transpose(2, 0, 1)[None]})[0][0]
    keep = o[4] >= conf
    cx, cy, bw, bh, sc = (o[i][keep] for i in range(5))
    boxes = [((float(a) - float(c) / 2) * w / nw, (float(b) - float(d) / 2) * h / nh, float(c) * w / nw, float(d) * h / nh)
             for a, b, c, d in zip(cx, cy, bw, bh)]
    if not boxes:
        return []
    idx = np.array(cv2.dnn.NMSBoxes([list(b) for b in boxes], [float(s) for s in sc], conf, NMS_IOU)).reshape(-1)
    return [tuple(round(v) for v in boxes[i]) + (float(sc[i]),) for i in idx]


def head_to_face(b):
    """A head box (pixels) as the face-like box inside it (HEAD_TO_FACE)."""
    fx, fy, fw, fh = HEAD_TO_FACE
    return (round(b[0] + fx * b[2]), round(b[1] + fy * b[3]), round(fw * b[2]), round(fh * b[3])) + tuple(b[4:])


def matte_head(np, cv2, path):
    """The head estimated from a cut-out's matte (its mask, a grey PNG, or the old RGBA form's alpha): the matte's top, as wide as the median
    width of its rows in the band one picture width / 3 below the top (a neck-and-hair band on these head-and-shoulders portraits), as tall
    as wide; or None."""
    img = cv2.imread(path, cv2.IMREAD_UNCHANGED)
    if img is None or (img.ndim == 3 and img.shape[2] < 4):
        return None
    m = (img if img.ndim == 2 else img[:, :, 3]) >= MATTE_ALPHA
    h, w = m.shape
    rows = np.flatnonzero(m.any(axis=1))
    if len(rows) < 4:
        return None
    y0 = int(rows[0])
    band = range(y0, min(h, y0 + max(2, w // 3)))
    spans = []
    for y in band:
        xs = np.flatnonzero(m[y])
        if len(xs):
            spans.append((int(xs[0]), int(xs[-1])))
    if not spans:
        return None
    spans.sort(key=lambda s: s[1] - s[0])
    x0, x1 = spans[len(spans) // 2]
    hw = x1 - x0 + 1
    if hw < MATTE_MIN_W * min(w, h):
        return None
    return (x0, y0, hw, min(hw, h - y0))


def detect(cv2, cascades, path):
    """The cascade's raw boxes (pixels) and the picture's size. The picture is enlarged to a short side of UPSCALE_TO first (MyAnimeList's
    are 225 x 350, small for the cascades), then passes run in turn until one finds a box past the size floor: the anime cascade on the
    equalised picture, on its mirror image (the cascade isn't symmetric: a face turned the other way), on the unequalised one, then
    OpenCV's own frontal-face cascade (older, more realistic art)."""
    img = cv2.imread(path)
    if img is None:
        return None, (0, 0)
    h, w = img.shape[:2]
    side = min(w, h)
    k = max(1.0, UPSCALE_TO / side)
    raw = cv2.cvtColor(img, cv2.COLOR_BGR2GRAY)
    if k > 1.0:
        raw = cv2.resize(raw, (round(w * k), round(h * k)), interpolation=cv2.INTER_CUBIC)
    eq = cv2.equalizeHist(raw)
    W = raw.shape[1]
    passes = [(0, eq, False), (0, cv2.flip(eq, 1), True), (0, raw, False)] + [(i, eq, False) for i in range(1, len(cascades))]
    found = []
    for ci, gray, flipped in passes:
        got = cascades[ci].detectMultiScale(gray, scaleFactor=1.03 if ci == 0 else 1.1, minNeighbors=MIN_NEIGHBOURS[ci], minSize=(max(24, int(side * k * 0.03)),) * 2)
        for b in got:
            x, y, bw, bh = (int(v) for v in b)
            if flipped:
                x = W - x - bw
            found.append(tuple(int(round(v / k)) for v in (x, y, bw, bh)))
        if any(min(b[2], b[3]) >= MIN_SIDE["cascade"] * side for b in found):
            break
    return found, (w, h)


def choose(boxes, size, min_side):
    """The anchor box (pixels) and a note: (box or None, kept, dropped, how)."""
    w, h = size
    side = min(w, h)
    kept = [b for b in boxes if min(b[2], b[3]) >= min_side * side]
    dropped = len(boxes) - len(kept)
    if not kept:
        return None, 0, dropped, "none"
    kept.sort(key=lambda b: -b[2] * b[3])
    best = kept[0]
    ties = [b for b in kept[1:] if b[2] * b[3] >= AREA_TIE * best[2] * best[3]]
    if not ties:
        return best, len(kept), dropped, "largest" if len(kept) > 1 else "one"
    def overlap(a, b):
        return a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] < b[1] + b[3] and b[1] < a[1] + a[3]
    over = [b for b in ties if overlap(best, b)]
    if over:
        x0 = min(b[0] for b in [best] + over)
        y0 = min(b[1] for b in [best] + over)
        x1 = max(b[0] + b[2] for b in [best] + over)
        y1 = max(b[1] + b[3] for b in [best] + over)
        return (x0, y0, x1 - x0, y1 - y0, max(b[4] if len(b) > 4 else 0.0 for b in [best] + over)), len(kept), dropped, "union"
    def dist(b):
        return math.hypot(b[0] + b[2] / 2 - w / 2, b[1] + b[3] / 2 - h / 2)
    return min([best] + ties, key=dist), len(kept), dropped, "nearest"


def sheet(cv2, np, out_dir, name, items, cols=8, cell=220):
    """A contact sheet: each picture shrunk into a cell, every raw box thin grey, the anchor in its source's colour (SOURCE_COLOUR: face
    green, head light blue, cascade yellow, matte magenta), a cross for none; its label under it."""
    if not items:
        return None
    rows = (len(items) + cols - 1) // cols
    canvas = np.full((rows * (cell + 18), cols * cell, 3), 24, np.uint8)
    for i, (path, rel, raw, anchor, note, src) in enumerate(items):
        img = cv2.imread(path)
        if img is None:
            continue
        h, w = img.shape[:2]
        s = min(cell / w, cell / h)
        small = cv2.resize(img, (max(1, int(w * s)), max(1, int(h * s))))
        def rect(b, col, t):
            cv2.rectangle(small, (int(b[0] * s), int(b[1] * s)), (int((b[0] + b[2]) * s), int((b[1] + b[3]) * s)), col, t)
        for b in raw:
            rect(b, (160, 160, 160), 1)
        if anchor:
            rect(anchor, SOURCE_COLOUR.get(src, (0, 220, 0)), 2)
        else:
            cv2.drawMarker(small, (int(w * s / 2), int(h * s / 2)), (0, 0, 255), cv2.MARKER_CROSS, 16, 2)
        r, c = divmod(i, cols)
        y, x = r * (cell + 18), c * cell
        canvas[y:y + small.shape[0], x:x + small.shape[1]] = small
        cv2.putText(canvas, f"{os.path.basename(rel)} {note}"[:44], (x + 2, y + cell + 13), cv2.FONT_HERSHEY_SIMPLEX, 0.36, (230, 230, 230), 1)
    p = os.path.join(out_dir, name)
    cv2.imwrite(p, canvas)
    return p


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--media", default=os.path.join(ROOT, "data_night", "themes", "weeb_trash", "media"))
    ap.add_argument("--chain", default="face,head,cascade", help="the detectors in order: face, head, cascade, matte (default face,head,cascade;"
                    " cascade is skipped without --model)")
    ap.add_argument("--face-model", default="", help="DeepGHS face_detect_v1.4_s model.onnx")
    ap.add_argument("--head-model", default="", help="DeepGHS head_detect_v2.0_s model.onnx")
    ap.add_argument("--fetch", action="store_true", help="download the DeepGHS models to their paths when missing")
    ap.add_argument("--model", default="", help="lbpcascade_animeface.xml (the cascade detector)")
    ap.add_argument("--out", default="", help="write the boxes here instead of DIR/faces.toml (a candidate to compare)")
    ap.add_argument("--only", default="", help="only pictures whose relative path matches this glob (the file then holds only them)")
    ap.add_argument("--sheet", default="", help="write review contact sheets here (local only: they show the pictures)")
    a = ap.parse_args()
    chain = [c.strip() for c in a.chain.split(",") if c.strip()]
    for c in chain:
        if c not in SOURCE_COLOUR:
            sys.exit(f"weeb_faces: unknown detector {c!r} in --chain (face, head, cascade, matte)")
    if "cascade" in chain and not a.model:
        if chain == ["cascade"]:
            sys.exit("weeb_faces: --chain cascade needs --model (lbpcascade_animeface.xml)")
        chain.remove("cascade")
    import cv2
    import numpy as np
    sessions = {}
    for kind in ("face", "head"):
        if kind not in chain:
            continue
        path = getattr(a, f"{kind}_model")
        if not path:
            sys.exit(f"weeb_faces: --chain has {kind}: pass --{kind}-model (DeepGHS's ONNX file; with --fetch it is downloaded there)")
        if not os.path.exists(path):
            if not a.fetch:
                sys.exit(f"weeb_faces: no model at {path} (pass --fetch to download it there)")
            fetch(kind, path)
        import onnxruntime as ort
        sessions[kind] = ort.InferenceSession(path, providers=["CPUExecutionProvider"])
    cascades = []
    if "cascade" in chain:
        cascades = [cv2.CascadeClassifier(a.model), cv2.CascadeClassifier(os.path.join(cv2.data.haarcascades, "haarcascade_frontalface_default.xml"))]
        if cascades[0].empty():
            sys.exit(f"weeb_faces: can't load the cascade {a.model} (OpenCV 4: 5 dropped the cascade classifier)")
        if cascades[1].empty():
            cascades.pop()
    cuts = {}
    if "matte" in chain:
        try:
            with open(os.path.join(a.media, "cut.toml"), "rb") as f:
                cuts = tomllib.load(f).get("cut", {})
        except FileNotFoundError:
            print("weeb_faces: no cut.toml: the matte fallback finds nothing (run tools/themes/weeb_cutout.py first)")
    with open(os.path.join(a.media, "art.toml"), "rb") as f:
        art = tomllib.load(f).get("art", [])
    games = {}
    for e in art:
        games.setdefault(e["image"], []).append(e.get("game", "?"))
    pics = sorted(games)
    if a.only:
        pics = [p for p in pics if fnmatch.fnmatch(p, a.only)]
    lines, stats = [], {c: 0 for c in chain}
    stats.update(unsure=0, none=0, several=0, missing=0)
    review = {"none": [], "several": [], "fallback": []}
    per_game = {}
    for rel in pics:
        path = os.path.join(a.media, rel)
        img = cv2.imread(path)
        if img is None:
            stats["missing"] += 1
            continue
        h, w = img.shape[:2]
        size = (w, h)
        box, src, note, shown = None, "", "", []
        found = {k: yolo(np, cv2, sess, img, LOW_CONF) for k, sess in sessions.items()}   # (once, at the unsure pass's floor)
        sure = [k for k in chain if k in sessions]
        passes = [(k, False) for k in sure] + [(k, True) for k in sure] + [(k, False) for k in chain if k not in sessions]
        for kind, unsure in passes:
            if kind in sessions:
                conf = LOW_CONF if unsure else FACE_CONF if kind == "face" else HEAD_CONF
                raw = [b for b in found[kind] if b[4] >= conf]
            elif kind == "cascade":
                raw = detect(cv2, cascades, path)[0] or []
            else:
                cut = cuts.get(rel, ["", 0.0])[0]
                m = matte_head(np, cv2, os.path.join(a.media, cut)) if cut else None
                raw = [m + (0.0,)] if m else []
            shown += [b[:4] for b in raw if b[:4] not in shown]
            got, kept, dropped, how = choose(raw, size, MIN_SIDE.get(kind, 0.0))
            if not got:
                continue
            score = f" {got[4]:.2f}" if len(got) > 4 and kind in sessions else ""
            several = f"{kept} found, {how}" if kept > 1 else ""
            if kind == "face":
                note = f"{kept} face{'s' if kept != 1 else ''} (face{score})" + (f", {how}" if kept > 1 else "")
            elif kind == "head":
                note = f"head{score} -> face" + (f" ({several})" if several else "")
            elif kind == "cascade":
                note = f"cascade, {kept} face{'s' if kept != 1 else ''}" + (f", {how}" if kept > 1 else "")
            else:
                note = "matte: the cut-out's top -> face"
            if dropped:
                note += f", {dropped} small dropped"
            if unsure:
                note += ", unsure"
                stats["unsure"] += 1
            box, src = (head_to_face(got) if kind in ("head", "matte") else got), kind
            stats["several"] += kept > 1
            break
        if box:
            stats[src] += 1
            nb = (box[0] / w, box[1] / h, box[2] / w, box[3] / h)
        else:
            stats["none"] += 1
            nb = NO_FACE
            note = "no face"
        lines.append(f'"{rel}" = [{nb[0]:.4f}, {nb[1]:.4f}, {nb[2]:.4f}, {nb[3]:.4f}]   # {note}')
        item = (path, rel, shown, box, note, src)
        if not box:
            review["none"].append(item)
        elif "found" in note or "faces" in note:
            review["several"].append(item)
        if box and src != chain[0]:
            review["fallback"].append(item)
        for g in set(games[rel]):
            per_game.setdefault(g, []).append(item)
    out = a.out or os.path.join(a.media, "faces.toml")
    with open(out, "w") as f:
        f.write("# Written by tools/themes/weeb_faces.py: each picture's face box (x, y, w, h as fractions of the picture; [0.5, 0.5, 0, 0] = no face).\n")
        f.write(f"# Detectors, in order: {', '.join(chain)}. Local only, like the pictures (the media folder is gitignored).\n\n[faces]\n")
        f.write("\n".join(lines) + "\n")
    print(f"weeb_faces: {len(lines)} pictures -> {out}")
    print("  " + ", ".join(f"{k} {v}" for k, v in stats.items()))
    if a.sheet:
        os.makedirs(a.sheet, exist_ok=True)
        for k, items in review.items():
            for page in range(0, len(items), 96):
                p = sheet(cv2, np, a.sheet, f"faces_{k}{'' if page == 0 else '_' + str(page // 96 + 1)}.png", items[page:page + 96])
                if p:
                    print(f"  sheet {p} ({len(items[page:page + 96])})")
        for g, items in sorted(per_game.items()):
            step = max(1, len(items) // 40)
            p = sheet(cv2, np, a.sheet, f"faces_sample_{g}.png", items[::step][:40])
            if p:
                print(f"  sheet {p}")


if __name__ == "__main__":
    main()
