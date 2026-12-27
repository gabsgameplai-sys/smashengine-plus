#!/usr/bin/env python3
"""decal_boxes_import.py: the decal boxes page's export into data/suits/decal_boxes.toml (data/suits/README.md "Decal boxes").

    python3 tools/themes/decal_boxes_import.py decal_boxes.json [--out FILE] [--merge] [--dry-run]

The page (tools/themes/decal_boxes_page.py) is where the player draws, on each fighter's bind pose seen from the front and from the
back, the box the WEEB TRASH decal tee's picture face goes in; its Export button downloads decal_boxes.json. This writes those boxes
into FILE (default data/suits/decal_boxes.toml beside this repo's data/suits), one block per fighter:

    [ultimate.mario]
    # anchor Trans at the bind pose (0, 0, 0); height 17.32
    # notes: a jacket on the back
    side = "back"                   # which box the decal goes in: front, back or both
    front = [-3.10, 9.20, 3.10, 13.05]
    back = [-3.40, 8.75, 3.40, 13.30]
    skip = true                     # no decal on this fighter

Each box is x0, y0, x1, y1 in model units from the anchor joint (the skeleton's root, the joint the decal tee holds the picture in)
at the bind pose: x along the model's +x (the front view's right), y up. The app's suitdraw.c reads it (sd_box_find): the face is
centred in the box and as large as fits it, on the front or the back as marked; fighters without a block keep the rule's place.

The file is written whole (sorted by game, then fighter) from the export; --merge keeps the blocks of fighters the export doesn't name.
A fighter's keys the page doesn't write (the prop studio's `cut` / `keep`, FRONTEND.md "The prop studio"; any other key) are carried
over from the file's block for it, so an import keeps them.
"""
import argparse
import json
import os
import re
import sys

GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]
HEAD = """# The decal boxes: where the WEEB TRASH decal tee's picture goes on each fighter (data/suits/README.md "Decal boxes").
# Written by tools/themes/decal_boxes_import.py from the decal boxes page's export: draw on the page and import again rather than
# editing this by hand. [game.fighter]: front / back = [x0, y0, x1, y1], the box the picture's face is fitted into, in model units
# from the anchor joint (the skeleton's root) at the bind pose, x along the model's +x (the front view's right), y up; side = which
# box the decal goes in (front, back or both); skip = true: no decal on this fighter. The notes are the player's.
"""


def num(x):
    return f"{x:.4f}".rstrip("0").rstrip(".") if abs(x) >= 1e-9 else "0"


def block(e):
    g, f = e["game"], e["fighter"]
    out = [f"[{g}.{f}]"]
    a = e.get("anchor_bind") or [0, 0, 0]
    out.append(f"# anchor {e.get('anchor', '?')} at the bind pose ({', '.join(num(v) for v in a)}); height {num(e.get('height', 0))}")
    for ln in (e.get("notes") or "").strip().splitlines():
        out.append("# notes: " + ln.rstrip())
    boxes = {v: e[v]["model"] for v in ("front", "back") if e.get(v)}
    side = e.get("side", "front")
    if side not in ("front", "back", "both"):
        side = "front"
    if boxes:
        out.append(f'side = "{side}"')
        for v in ("front", "back"):
            if v in boxes:
                m = boxes[v]
                out.append(f"{v} = [{num(m['x'][0])}, {num(m['y'][0])}, {num(m['x'][1])}, {num(m['y'][1])}]")
    if e.get("skip"):
        out.append("skip = true")
    return "\n".join(out) + "\n"


def read_blocks(path):
    """The file's blocks by key ("game.fighter"), as text."""
    blocks, key, cur = {}, None, []
    if not os.path.exists(path):
        return blocks
    with open(path) as f:
        for line in f:
            m = re.match(r"\[([a-z0-9_]+\.[a-z0-9_]+)\]", line)
            if m:
                if key:
                    blocks[key] = "".join(cur).rstrip() + "\n"
                key, cur = m.group(1), [line]
            elif key:
                cur.append(line)
    if key:
        blocks[key] = "".join(cur).rstrip() + "\n"
    return blocks


PAGE_KEYS = ("side", "front", "back", "skip")


def carried(text):
    """A block's key lines the page doesn't write (cut, keep, ...), to keep on an import."""
    return "".join(ln + "\n" for ln in text.splitlines()[1:] if re.match(r"[A-Za-z_][A-Za-z0-9_]*\s*=", ln) and
                   re.match(r"([A-Za-z_][A-Za-z0-9_]*)", ln).group(1) not in PAGE_KEYS)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("export", help="the page's decal_boxes.json")
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument("--out", default=os.path.normpath(os.path.join(here, "..", "..", "data", "suits", "decal_boxes.toml")))
    ap.add_argument("--merge", action="store_true", help="keep the blocks of fighters the export doesn't name")
    ap.add_argument("--dry-run", action="store_true", help="print the file instead of writing it")
    a = ap.parse_args()
    with open(a.export) as f:
        d = json.load(f)
    if not str(d.get("format", "")).startswith("smashengine decal boxes"):
        sys.exit(f"{a.export}: not a decal boxes export")
    old = read_blocks(a.out)
    blocks = dict(old) if a.merge else {}
    n = {"box": 0, "skip": 0, "notes": 0}
    for key, e in d.get("fighters", {}).items():
        if e.get("game") not in GAMES or not re.fullmatch(r"[a-z0-9_]+", e.get("fighter", "")):
            print(f"skipped {key}: not a game and fighter", file=sys.stderr)
            continue
        k = f"{e['game']}.{e['fighter']}"
        blocks[k] = block(e) + carried(old.get(k, ""))
        n["box" if (e.get("front") or e.get("back")) else "skip" if e.get("skip") else "notes"] += 1
    order = sorted(blocks, key=lambda k: (GAMES.index(k.split(".")[0]) if k.split(".")[0] in GAMES else 99, k))
    text = HEAD + "".join("\n" + blocks[k] for k in order)
    if a.dry_run:
        sys.stdout.write(text)
        return
    with open(a.out, "w") as f:
        f.write(text)
    print(f"{a.out}: {len(blocks)} fighters ({n['box']} with boxes, {n['skip']} no decal, {n['notes']} notes only from the export)")


if __name__ == "__main__":
    main()
