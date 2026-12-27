#!/usr/bin/env python3
"""anchors_xfer_apply.py: put the converted glasses anchors of `smashengine --eye-xfer SRC:DST` into an anchors file.

The converter (data/anchors/README.md "Carried from another game") writes the destination's fighter blocks ([name], costume 0's)
into a file of their own (<--eyeline-out>/<DST>_xfer.toml). This puts them into an anchors file such as data/anchors/ultimate.toml,
format-preserving: each converted fighter's [name] block is replaced by the converted one (with a comment saying where it came
from), every other block (costume blocks [name.cNN] included) and every other byte of the file stay as they are. A fighter missing
from the file is appended at the end.

Fighters are skipped when named in --skip, and with --skip-edited when the file's uncommitted git diff (against HEAD) touches any
of the fighter's blocks ([name] or a [name.cNN]): those are the ones being hand edited.

    tools/anchors_xfer_apply.py XFER.toml TARGET.toml [--skip a,b,c] [--skip-edited] [--dry-run] [--out PATH]
"""
import argparse
import os
import re
import subprocess
import sys

HEADER = re.compile(r"^\[([A-Za-z0-9_]+)(?:\.([A-Za-z0-9_]+))?\]\s*$")
NOTE = "# carried from Smash 4 at the bind pose (smashengine --eye-xfer sm4sh:ultimate, tools/anchors_xfer_apply.py)\n"


def split_blocks(text):
    """[(fighter, costume or None, block text)], the head (before the first header) as fighter None."""
    out, cur, key = [], [], (None, None)
    for line in text.splitlines(keepends=True):
        m = HEADER.match(line)
        if m:
            out.append((key[0], key[1], "".join(cur)))
            key, cur = (m.group(1), m.group(2)), []
        cur.append(line)
    out.append((key[0], key[1], "".join(cur)))
    return out


def line_owners(text):
    """For each line (1-based index into the list), the fighter whose block holds it (None: the head)."""
    owners, cur = [None], None
    for line in text.splitlines():
        m = HEADER.match(line)
        if m:
            cur = m.group(1)
        owners.append(cur)
    return owners


def edited_fighters(path):
    """The fighters whose blocks the file's uncommitted diff against HEAD touches (added, changed or removed lines)."""
    d = os.path.dirname(os.path.abspath(path))
    top = subprocess.run(["git", "-C", d, "rev-parse", "--show-toplevel"], capture_output=True, text=True, check=True).stdout.strip()
    rel = os.path.relpath(os.path.abspath(path), top)
    diff = subprocess.run(["git", "-C", top, "diff", "-U0", "HEAD", "--", rel], capture_output=True, text=True, check=True).stdout
    head = subprocess.run(["git", "-C", top, "show", "HEAD:" + rel], capture_output=True, text=True).stdout
    new_own, old_own = line_owners(open(path).read()), line_owners(head)
    names = set()
    for m in re.finditer(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@", diff, re.M):
        os_, oc, ns, nc = int(m.group(1)), int(m.group(2) or 1), int(m.group(3)), int(m.group(4) or 1)
        for i in range(os_, os_ + oc):
            if 0 < i < len(old_own) and old_own[i]:
                names.add(old_own[i])
        for i in range(ns, ns + nc):
            if 0 < i < len(new_own) and new_own[i]:
                names.add(new_own[i])
        if nc == 0 and 0 < ns < len(new_own) and new_own[ns]:   # (a pure deletion: the block it was cut from)
            names.add(new_own[ns])
    # a hunk header's line also names the blocks its lines sit in: a header line itself added or removed names its fighter
    for line in diff.splitlines():
        if line[:1] in "+-" and not line.startswith(("+++", "---")):
            h = HEADER.match(line[1:])
            if h:
                names.add(h.group(1))
    return names


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("xfer")
    ap.add_argument("target")
    ap.add_argument("--skip", default="", help="fighters to leave alone, comma-separated")
    ap.add_argument("--skip-edited", action="store_true", help="also skip every fighter the target's uncommitted git diff touches")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--out", help="write here instead of the target")
    a = ap.parse_args()

    conv = {}
    for f, c, t in split_blocks(open(a.xfer).read()):
        if f and c is None:
            body = t.rstrip("\n") + "\n"
            first, rest = body.split("\n", 1)
            conv[f] = first + "\n" + NOTE + rest
    skip = {s.strip() for s in a.skip.split(",") if s.strip()}
    edited = edited_fighters(a.target) if a.skip_edited else set()
    skip |= edited

    text = open(a.target).read()
    blocks = split_blocks(text)
    done, out = set(), []
    for f, c, t in blocks:
        if f and c is None and f in conv and f not in skip:
            # keep the block's trailing blank lines (the gap before the next header)
            tail = t[len(t.rstrip("\n")):]
            new = conv[f].rstrip("\n") + "\n" + (tail[1:] if tail.startswith("\n") else tail)
            out.append(new)
            done.add(f)
        else:
            out.append(t)
    added = []
    for f in sorted(conv):
        if f not in done and f not in skip and not any(b[0] == f for b in blocks):
            if out and not out[-1].endswith("\n\n"):
                out.append("\n")
            out.append(conv[f])
            added.append(f)
    res = "".join(out)

    left = sorted(f for f in conv if f in skip)
    print(f"converted: {len(conv)}; replaced {len(done)}; appended {len(added)}; skipped {len(left)}: {', '.join(left) or '-'}")
    if edited:
        print(f"hand edited (the uncommitted diff): {', '.join(sorted(edited))}")
    if a.dry_run:
        return 0
    dst = a.out or a.target
    with open(dst, "w") as fp:
        fp.write(res)
    print(f"wrote {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
