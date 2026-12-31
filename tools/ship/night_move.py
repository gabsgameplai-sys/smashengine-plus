#!/usr/bin/env python3
"""Moves a checkout's git-ignored night media from its old places in data/ into the night pack's data_night/.

Since the night pack (FRONTEND.md "The night pack"), night mode's files live in data_night/ beside data/, with data/'s sub-paths.
git moved the tracked ones; the media a checkout holds untracked (the night-only themes' media/ and art/, the night victory
screen's pictures and jingles, the narrator voices, the night menu songs) stays where it was until this moves it. The app still
reads the night menu songs from data/menu_music/ and WEEB TRASH, MLG and DMCA media nowhere else, so run this once per checkout.

    tools/ship/night_move.py [--root DIR] [--apply]

Without --apply it only lists what it would move. Nothing is overwritten: a file already in data_night/ is left where it is and
named. Empty folders left behind are removed.
"""
import argparse
import os
import shutil
import sys

# data/-relative folders that are night-only (their files move whole)
NIGHT_FOLDERS = [
    "themes/downward_spiral_dmca",
    "themes/mlg",
    "themes/rhythm_game",
    "themes/weeb_trash",
    "victory/night",
    "victory/voice",
]


def night_menu_songs(root):
    """menu_music.txt's `night` groups' files, and each one's art beside it."""
    p = os.path.join(root, "data", "menu_music.txt")
    out = []
    for line in open(p, encoding="utf-8") if os.path.isfile(p) else []:
        w = line.split("#", 1)[0].split()
        if len(w) >= 3 and w[1] == "night" and w[0].isdigit():
            for f in w[2:]:
                base = os.path.splitext(f)[0]
                out += [f, base + ".jpg", base + ".png"]
    return out


def plan(root):
    moves = []
    for rel in NIGHT_FOLDERS:
        src = os.path.join(root, "data", rel)
        for d, _, files in os.walk(src):
            for f in sorted(files):
                s = os.path.join(d, f)
                moves.append((s, os.path.join(root, "data_night", os.path.relpath(s, os.path.join(root, "data")))))
    mm = os.path.join(root, "data", "menu_music")
    for f in night_menu_songs(root):
        # (the slim step's .opus beside an .ogg the table names: either may be there)
        for name in {f, os.path.splitext(f)[0] + ".opus"} if f.endswith((".ogg", ".mp3")) else {f}:
            s = os.path.join(mm, name)
            if os.path.isfile(s):
                moves.append((s, os.path.join(root, "data_night", "menu_music", name)))
    return moves


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
    ap.add_argument("--apply", action="store_true", help="move the files (default: list them)")
    a = ap.parse_args()
    if not os.path.isfile(os.path.join(a.root, "data_night", "night.toml")):
        sys.exit("night_move: %s has no data_night/night.toml (not a checkout with the night pack)" % a.root)
    moves, kept, size = [], [], 0
    for s, d in plan(a.root):
        if os.path.exists(d):
            kept.append(d)
        else:
            moves.append((s, d))
            size += os.path.getsize(s)
    for s, d in moves:
        print("%s %s -> %s" % ("move" if a.apply else "would move", os.path.relpath(s, a.root), os.path.relpath(d, a.root)))
        if a.apply:
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.move(s, d)
    for d in kept:
        print("already there, left alone: %s" % os.path.relpath(d, a.root))
    if a.apply:
        for rel in NIGHT_FOLDERS:
            for d, _, _ in sorted(os.walk(os.path.join(a.root, "data", rel)), reverse=True):
                if not os.listdir(d):
                    os.rmdir(d)
    print("night_move: %d files (%.1f MB) %s; %d already in data_night/%s" % (
        len(moves), size / 1e6, "moved" if a.apply else "to move", len(kept), "" if a.apply else " (--apply moves them)"))


if __name__ == "__main__":
    main()
