#!/usr/bin/env python3
"""VS patch for the demo route (NOTES.md "Demo route").

    make_vs_patch.py MENU_DUMP BASELINE_DUMP OUT

MENU_DUMP: the game-settings global (main+0x52C5180, 0x48000 bytes) as the menu route leaves it when
the character select hands over to the match. BASELINE_DUMP: the same global when the title launches
the attract demo. OUT: {u32 offset, u32 length, bytes} records of every byte where they differ, minus
the menu route's live heap pointers (hash40 values, whose length byte can look like a heap address,
are recognised by the hash list and kept). run_probe.py makes it once; it lives outside the repo.
"""
import os
import struct
import sys
import zlib
H=set()
# The label list under the import cache's root (engine/core/sm_cache.h), else the repo's cache/ link.
HASHES = os.path.join(os.path.expandvars('$SM_CACHE_DIR'), 'ultimate/labels/Hashes')
if not os.path.exists(HASHES):
    HASHES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cache/ultimate/labels/Hashes')
if not os.path.exists(HASHES):
    HASHES = os.path.expanduser('~/sync/smashengine/cache/ultimate/labels/Hashes')
for line in open(HASHES, encoding='utf-8', errors='ignore'):
    s=line.rstrip('\n'); H.add(zlib.crc32(s.encode())|(len(s)<<32))
def heap(v): return (0x1000000000<=v<0x2000000000 or 0x80000000<=v<0x8a000000) and (v & 0xffffffffff) not in H
menu, base, out = sys.argv[1:4]
m=open(menu,'rb').read(); d=open(base,'rb').read()
bad=set()
for q in range(0,len(m),8):
    if heap(struct.unpack_from('<Q',m,q)[0]): bad.update(range(q,q+8))
runs=[];j=0
while j<len(m):
    if m[j]!=d[j] and j not in bad:
        k=j
        while k<len(m) and m[k]!=d[k] and k not in bad: k+=1
        runs.append((j,m[j:k])); j=k
    else: j+=1
o=bytearray()
for off,b in runs: o+=struct.pack('<II',off,len(b))+b
open(out,'wb').write(o)
print(out, len(runs), 'runs', sum(len(b) for _,b in runs), 'bytes')
