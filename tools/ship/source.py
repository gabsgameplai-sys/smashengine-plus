#!/usr/bin/env python3
"""source.py — the source release: one archive of the tracked tree at a commit (tools/ship/README.md "The source release").

  python3 tools/ship/source.py [--ref REF] [--name NAME] [--out DIR] [--allow-no-license]

REF (default HEAD) as `git archive` writes it, less internal/ (the developers' to-do lists, audits and the docs' full
histories), so only committed files go in and no git history: a working tree's
uncommitted changes and untracked files never do. NAME (default smashengine-source-<date>-<short hash>) is the
archive's top folder and file name; DIR defaults to $SM_CACHE_DIR/ship. Before it writes, it fails on:

  - a game image, savestate, archive of game files, setting, log or playtest note (ship.py's NEVER lists);
  - a file over 16 MB;
  - a merge conflict marker;
  - a match of the private patterns: $SM_SHIP_PRIVATE (default $SM_CACHE_DIR/ship/private_patterns.txt, outside the
    repo: one extended regex a line, `#` comments) holds the machine's paths, hosts and addresses that must stay out;
  - the emulator patches (probes/emulators) older than the emulator checkouts' probes branches, when the checkouts
    are on this machine ($SM_EMU_DIR, default ~/emulator_codebases);
  - no LICENSE at the top (--allow-no-license: a draft archive without one).
"""
import argparse
import datetime
import hashlib
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
from ship import NEVER_EXT, NEVER_RE  # noqa: E402

MAX_FILE = 16 << 20


def git(*a, **kw):
    return subprocess.run(["git", "-C", ROOT, *a], check=True, capture_output=True, **kw).stdout


def tracked(ref):
    out = git("ls-tree", "-r", "-z", "-l", ref).split(b"\0")
    files = []
    for e in out:
        if not e:
            continue
        meta, _, path = e.partition(b"\t")
        size = meta.split()[3]
        files.append((path.decode("utf-8", "replace"), int(size) if size != b"-" else 0))
    return files


def grep(ref, args):
    r = subprocess.run(["git", "-C", ROOT, "grep", "-I", "-n", *args, ref, "--"], capture_output=True, text=True)
    if r.returncode not in (0, 1):
        sys.exit("source.py: git grep failed: " + r.stderr.strip())
    return [l[len(ref) + 1:] if l.startswith(ref + ":") else l for l in r.stdout.splitlines()]


def private_patterns():
    p = os.environ.get("SM_SHIP_PRIVATE") or os.path.join(os.environ.get("SM_CACHE_DIR", ""), "ship", "private_patterns.txt")
    if not os.path.isfile(p):
        return p, []
    pats = [l.strip() for l in open(p, encoding="utf-8") if l.strip() and not l.lstrip().startswith("#")]
    return p, pats


def patches_fresh(ref):
    """'' when the patches match the checkouts (or there are none here), else what differs."""
    emu = os.environ.get("SM_EMU_DIR") or os.path.expanduser("~/emulator_codebases")
    if not os.path.isdir(emu):
        return ""
    with tempfile.TemporaryDirectory() as d:
        tmp = os.path.join(d, "emulators")
        os.makedirs(tmp)
        for f in ("export.sh",):
            open(os.path.join(tmp, f), "wb").write(git("show", "%s:probes/emulators/%s" % (ref, f)))
        r = subprocess.run(["sh", os.path.join(tmp, "export.sh"), emu], capture_output=True, text=True)
        if r.returncode:
            return "export.sh failed: " + (r.stderr.strip() or r.stdout.strip())
        stale = []
        names = sorted(set(os.listdir(tmp)) - {"export.sh"})
        for f in names:
            try:
                old = git("show", "%s:probes/emulators/%s" % (ref, f))
            except subprocess.CalledProcessError:
                old = None
            if old != open(os.path.join(tmp, f), "rb").read():
                stale.append(f)
        return ("out of date (rerun probes/emulators/export.sh and commit): " + ", ".join(stale)) if stale else ""


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--ref", default="HEAD")
    ap.add_argument("--name")
    ap.add_argument("--out", default=os.path.join(os.environ.get("SM_CACHE_DIR", ""), "ship") if os.environ.get("SM_CACHE_DIR") else None)
    ap.add_argument("--allow-no-license", action="store_true")
    a = ap.parse_args()
    if not a.out:
        sys.exit("source.py: --out DIR (or set SM_CACHE_DIR)")
    commit = git("rev-parse", "--verify", a.ref + "^{commit}").decode().strip()
    name = a.name or "smashengine-source-%s-%s" % (datetime.date.today().isoformat(), commit[:9])

    # internal/: the developers' to-do lists, audits and the docs' full histories, never in a release
    files = [(p, s) for p, s in tracked(commit) if not p.startswith("internal/")]
    fails = []
    for path, size in files:
        low = path.lower()
        if low.endswith(NEVER_EXT) or NEVER_RE.search(low):
            fails.append("a kind of file that never ships: " + path)
        if size > MAX_FILE:
            fails.append("over 16 MB (%d bytes): %s" % (size, path))
    fails += ["a conflict marker: " + l for l in grep(commit, ["-E", "^(<<<<<<<|>>>>>>>) "])]
    ppath, pats = private_patterns()
    if not pats:
        print("source.py: no private patterns (%s): that check is skipped" % ppath)
    else:
        args = []
        for p in pats:
            args += ["-e", p]
        fails += ["a private pattern: " + l[:200] for l in grep(commit, ["-E", *args])]
    fresh = patches_fresh(commit)
    if fresh:
        fails.append("emulator patches " + fresh)
    top = {p for p, _ in files if "/" not in p}
    if not any(re.match(r"(?i)^(license|copying)(\.(md|txt))?$", p) for p in top):
        if a.allow_no_license:
            print("source.py: no LICENSE at the top (--allow-no-license: a draft)")
        else:
            fails.append("no LICENSE at the top (choose one; --allow-no-license for a draft)")
    if fails:
        for f in fails[:60]:
            print("FAIL " + f)
        if len(fails) > 60:
            print("... and %d more" % (len(fails) - 60))
        sys.exit(1)

    os.makedirs(a.out, exist_ok=True)
    out = os.path.join(a.out, name + ".tar.gz")
    with open(out, "wb") as f:
        subprocess.run(["git", "-C", ROOT, "archive", "--format=tar.gz", "--prefix=%s/" % name, commit, "--", ".", ":(exclude)internal"],
                       check=True, stdout=f)
    h = hashlib.sha256(open(out, "rb").read()).hexdigest()
    total = sum(s for _, s in files)
    print("source: %s (%s): %d files, %.1f MB unpacked, %.1f MB packed" % (out, commit[:9], len(files), total / 1e6, os.path.getsize(out) / 1e6))
    print("sha256 " + h)


if __name__ == "__main__":
    main()
