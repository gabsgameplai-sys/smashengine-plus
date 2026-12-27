#!/usr/bin/env python3
"""sndcmp.py GAME.fx.jsonl OURS.sfx.jsonl: game sound starts (soSoundModuleImpl::play*, ids = brsar sounds) against ours."""
import json, sys
g = []
for l in open(sys.argv[1]):
    r = json.loads(l)
    if r.get("fn", "").startswith("sndMod"):
        g.append((r["tick"], r["id"], "art%s/k%s" % (r.get("art"), r.get("art_kind")) if r.get("art") is not None else "fighter%s" % r["owner"], r["fn"]))
o = []
for l in open(sys.argv[2]):
    r = json.loads(l)
    if r.get("type") in ("play", "raw", "hit", "voice") and r.get("id") is not None:
        o.append((r["tick"], r["id"], "ent%s/p%s" % (r.get("entity"), r.get("port")), r.get("event"), r.get("name", ""), r.get("kind")))
used = set()
miss = []
for t, i, who, fn in g:
    hit = None
    for k, (ot, oi, *_r) in enumerate(o):
        if k not in used and oi == i and abs(ot - t) <= 2:
            hit = k
            break
    if hit is None:
        miss.append((t, i, who, fn))
    else:
        used.add(hit)
print("game %d, ours %d, matched %d" % (len(g), len(o), len(used)))
for m in miss:
    print("GAME ONLY", m)
for k, x in enumerate(o):
    if k not in used:
        print("OURS ONLY", x)
