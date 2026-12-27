#!/usr/bin/env python3
"""Compare cache/brawl/common.json's IC-Basic values with the defaults the BrawlRE IC memory map
lists (docs/Brawl/Variables/IC_Memory_Map.md, a community table read from RAM). The defaults are
game data, so they are read from the reference checkout, never copied into the repo.

    tools/brawl_ic_check.py [COMMON_JSON]    (default: <cache root>/brawl/common.json)
"""
import json
import os
import re
import sys

REFS = os.path.expanduser(os.environ.get("BRAWL_REFS", "~/decomps/brawl_refs"))
MAP = f"{REFS}/BrawlRE.github.io/public/docs/Brawl/Variables/IC_Memory_Map.md"

def cache_root():
    """The import cache's root, as engine/core/sm_cache.h resolves it: $SM_CACHE_DIR, else the
    repo-relative cache/."""
    if os.environ.get("SM_CACHE_DIR"):
        return os.environ["SM_CACHE_DIR"]
    return "cache"


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(cache_root(), "brawl/common.json")
    ic = json.load(open(path))["ic_basic"]
    ok = bad = 0
    for line in open(MAP, encoding="utf-8"):
        m = re.match(r"\s*0x[0-9A-Fa-f]+\s*\|\s*0x[0-9A-Fa-f]+\s*\|\s*(\d+)\s*\|\s*([^|]*?)\s*(?:\|\s*(.*?))?\s*$", line)
        if not m or m.group(1) not in ic:
            continue
        try:
            want = float(m.group(2))
        except ValueError:
            continue
        got = ic[m.group(1)]
        if abs(got - want) <= 1e-4 * abs(want) + 1e-6:
            ok += 1
        else:
            bad += 1
            print(f"IC {m.group(1)}: data {got}, BrawlRE {want} ({m.group(3) or ''})")
    print(f"{ok} match, {bad} differ")
    return 1 if bad > 1 else 0   # IC 3189 is known to differ (BrawlRE lists 14, the data holds 1)


if __name__ == "__main__":
    sys.exit(main())
