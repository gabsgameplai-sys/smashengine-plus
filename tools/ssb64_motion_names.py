#!/usr/bin/env python3
# ssb64_motion_names.py - engine/games/ssb64/gen/ssb64_motion_names.h from the decomp's motion enums (names only: the
# pose studio's list of a fighter's motions). Usage: tools/ssb64_motion_names.py [DECOMP] (default ~/decomps/ssb64).
import os
import re
import sys
D = os.path.join(os.path.expanduser(sys.argv[1] if len(sys.argv) > 1 else '~/decomps/ssb64'), 'src/ft/')
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'engine/games/ssb64/gen/ssb64_motion_names.h')
src = open(D + 'ftdef.h').read()
m = re.search(r'typedef enum FTCommonMotion\s*\{(.*?)\}\s*FTCommonMotion;', src, re.S)
common = []
for line in m.group(1).split('\n'):
    line = line.split('//')[0].strip().rstrip(',')
    if not line:
        continue
    parts = [p.strip() for p in line.split('=')]
    name = parts[0].replace('nFTCommonMotion', '')
    if name in ('Null', 'SpecialStart'):
        continue
    if len(parts) == 2 and parts[1].startswith('nFTCommonMotion'):
        # "AttackAirN = AttackAirStart": the real name replaces the range marker; "AttackAirEnd = AttackAirLw" is an alias
        target = parts[1].replace('nFTCommonMotion', '')
        if target.endswith('Start') and common and common[-1] == target:
            common[-1] = name
        continue
    common.append(name)
kinds = ['mario', 'fox', 'donkey', 'samus', 'luigi', 'link', 'yoshi', 'captain', 'kirby', 'pikachu', 'purin', 'ness']
out = []
out.append("// ssb64_motion_names.h - generated from the decomp's motion enums (~/decomps/ssb64 src/ft/ftdef.h FTCommonMotion,")
out.append("// src/ft/ftchar/ft<name>/ft<name>.h ft<Name>Motion): each motion id's name, the enumerator without its")
out.append("// \"nFTCommonMotion\" / \"nFT<Name>Motion\" prefix. Names only: the pose studio lists a fighter's motions by them")
out.append("// (ssb64_motion_name). Written by tools/ssb64_motion_names.py.")
out.append('#pragma once')
out.append('#define SSB64_COMMON_MOTIONS %d   // nFTCommonMotionSpecialStart' % len(common))
out.append('static const char *const kSSB64CommonMotionNames[SSB64_COMMON_MOTIONS] = {')
for i in range(0, len(common), 6):
    out.append('    ' + ' '.join('"%s",' % c for c in common[i:i + 6]))
out.append('};')
for k in kinds:
    h = open(D + 'ftchar/ft%s/ft%s.h' % (k, k)).read()
    mm = re.search(r'typedef enum ft\w*Motion\s*\{(.*?)\}\s*ft\w*Motion;', h, re.S)
    sp = []
    for line in mm.group(1).split('\n'):
        line = line.split('//')[0].strip().rstrip(',')
        if not line:
            continue
        nm = line.split('=')[0].strip()
        nm = re.sub(r'^nFT[A-Z][a-z]*Motion', '', nm)
        sp.append(nm)
    out.append('static const char *const kSSB64MotionNames%s[] = {' % k.capitalize())
    for i in range(0, len(sp), 5):
        out.append('    ' + ' '.join('"%s",' % c for c in sp[i:i + 5]))
    out.append('};')
out.append('// per nFTKind (Mario .. Ness): its own motions from SSB64_COMMON_MOTIONS on')
out.append('static const struct { const char *const *names; int n; } kSSB64SpecialMotionNames[12] = {')
for k in kinds:
    c = k.capitalize()
    out.append('    { kSSB64MotionNames%s, (int)(sizeof kSSB64MotionNames%s / sizeof *kSSB64MotionNames%s) },' % (c, c, c))
out.append('};')
open(OUT, 'w').write('\n'.join(out) + '\n')
print(len(common), common[:5], common[178:])
