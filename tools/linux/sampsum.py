#!/usr/bin/env python3
"""sampsum.py — the hottest functions in a sampler.c profile (run where the binaries are: it calls nm).

  sampsum.py FILE.samp [FROM_S [TO_S]] [--top N] [--callers FUNC]
  sampsum.py FILE.samp.stacks --stacks       (a SIGUSR1 dump of every thread's stack)

Self: the samples whose innermost frame is the function; total: those with the function anywhere on the stack.
Counts are weighted: 1 per timer expiration, 1 ms of the main thread's CPU at SAMPLER_HZ 1000; FROM/TO pick a wall-time window (seconds).
"""
import bisect
import subprocess
import sys
from collections import Counter

argv = sys.argv[1:]
opts = {}
stacks = "--stacks" in argv
if stacks:
    argv.remove("--stacks")
for o in ("--top", "--callers"):
    if o in argv:
        i = argv.index(o)
        opts[o] = argv[i + 1]
        del argv[i:i + 2]
args = argv
top = int(opts.get("--top", 30))
callers_of = opts.get("--callers")
path = args[0]
t_from = float(args[1]) * 1000 if len(args) > 1 else 0
t_to = float(args[2]) * 1000 if len(args) > 2 else 1e12

maps, samples = [], []
for l in open(path):
    if l.startswith("maps "):
        f = l.split()
        a, b = (int(x, 16) for x in f[1].split("-"))
        maps.append((a, b, int(f[3], 16), f[6] if len(f) > 6 else "?"))
    elif l.startswith("s "):
        f = l.split()
        t = int(f[1])
        if stacks or t_from <= t <= t_to:
            samples.append((int(f[2], 16 if stacks else 10), [int(x, 16) for x in f[3:]]))
maps.sort()
syms = {}


def symtab(lib):
    if lib not in syms:
        tab = []
        for flag in (["-C", "--defined-only"], ["-C", "-D", "--defined-only"]):
            out = subprocess.run(["nm", *flag, lib], capture_output=True, text=True).stdout
            for l in out.splitlines():
                p = l.split(" ", 2)
                if len(p) == 3 and p[1] in "tTwWiI":
                    tab.append((int(p[0], 16), p[2]))
            if tab:
                break
        tab.sort()
        syms[lib] = ([a for a, _ in tab], [n for _, n in tab])
    return syms[lib]


cache = {}


def name(addr):
    if addr in cache:
        return cache[addr]
    i = bisect.bisect_right([m[0] for m in maps], addr) - 1
    r = "?"
    if i >= 0 and addr < maps[i][1]:
        a, b, off, lib = maps[i]
        va = addr - a + off
        keys, names = symtab(lib)
        j = bisect.bisect_right(keys, va) - 1
        short = lib.rsplit("/", 1)[-1]
        r = (names[j] if j >= 0 else "?") + ("" if short == "smashengine" else f" [{short}]")
    cache[addr] = r
    return r


if stacks:   # a SIGUSR1 dump: each thread's stack (W is its id), innermost first
    for tid, st in samples:
        print(f"-- thread {tid}")
        for a in st:
            print(f"   {name(a)[:160]}")
    sys.exit(0)
self_c, tot_c, call_c = Counter(), Counter(), Counter()
for w, st in samples:
    # backtrace()'s first frames are the handler's and the signal trampoline: skip to the interrupted pc
    names = [name(a) for a in st]
    k = next((i for i, n in enumerate(names) if "__restore_rt" in n or "killpg" in n), 1)
    names = names[k + 1:] if k < len(names) - 1 else names[2:]
    if not names:
        continue
    self_c[names[0]] += w
    if callers_of:
        for i, nm in enumerate(names[:-1]):
            if nm == callers_of:
                call_c[" <- ".join(names[i + 1:i + 4])] += w
                break
    for n in set(names):
        tot_c[n] += w
n = sum(w for w, _ in samples) or 1
print(f"{len(samples)} samples, {n} ms of main-thread CPU (at SAMPLER_HZ 1000)")
print("-- self")
for k, v in self_c.most_common(top):
    print(f"{v:7d} {100 * v / n:5.1f}%  {k[:150]}")
print("-- total")
for k, v in tot_c.most_common(top):
    print(f"{v:7d} {100 * v / n:5.1f}%  {k[:150]}")
if callers_of:
    print(f"-- callers of {callers_of} (three frames up)")
    for k, v in call_c.most_common(top):
        print(f"{v:7d} {100 * v / n:5.1f}%  {k[:200]}")
