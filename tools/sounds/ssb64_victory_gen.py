#!/usr/bin/env python3
"""ssb64_victory_gen.py: SSB64's demo (results / character select) motions' sound commands, from the decomp's scsubsys
tables, as engine/frontend/uisound/gen/ssb64_victory.h (victoryx.c's SSB64 collector; docs/ui/victory_sounds.md).

The demo motions' scripts live in overlay 1 (ROM code, not a file the engine reads), so they come from the decomp as a
table: per fighter (nFTKind 0..11) and demo status Win1..Win4 (submotions 1..4, ref: src/sc/scsubsys/scsubsysdata<f>.c
dFT<F>SubMotionDescs; ftMainPlayAnimEventsAll runs them on the select screen: scSubsysFighterProcUpdate), each sound
command's motion frame: waits (SyncWait adds, AsyncWait waits for its frame), loops, subroutines, gotos and parallel
scripts followed, ref: src/ft/ftmain.c:ftMainParseMotionEvent.

    python3 tools/sounds/ssb64_victory_gen.py [--decomp ~/decomps/ssb64] > engine/frontend/uisound/gen/ssb64_victory.h
"""
import os, re, sys

DECOMP = os.path.expanduser('~/decomps/ssb64')
if '--decomp' in sys.argv:
    DECOMP = os.path.expanduser(sys.argv[sys.argv.index('--decomp') + 1])
FIGHTERS = ['mario', 'fox', 'donkey', 'samus', 'luigi', 'link', 'yoshi', 'captain', 'kirby', 'pikachu', 'purin', 'ness']
# words per opcode (ref: ftMainParseMotionEvent; engine/games/ssb64/ssb64_model.c kWords)
WORDS = [1, 1, 1, 5, 5, 1, 1, 2, 1, 1, 1, 1, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
         1, 1, 1, 1, 1, 4, 1, 1, 2, 1, 2, 1, 4, 4, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1]


def strip(t):
    return re.sub(r'/\*.*?\*/', '', re.sub(r'//[^\n]*', '', t), flags=re.S)


def enum_values(text):
    vals = {}
    for m in re.finditer(r'enum\s*\w*\s*\{(.*?)\}', text, re.S):
        v = -1
        for item in m.group(1).split(','):
            item = item.strip()
            if not item:
                continue
            if '=' in item:
                n, e = [x.strip() for x in item.split('=', 1)]
                try:
                    v = int(e, 0)
                except ValueError:
                    v = vals.get(e, v + 1)
            else:
                n = item
                v += 1
            vals[n] = v
    return vals


ev = enum_values(strip(open(os.path.join(DECOMP, 'src/ft/ftdef.h')).read()))
snd = enum_values(strip(open(os.path.join(DECOMP, 'src/gm/gmsound.h')).read()))
OP = {k[len('nFTMotionEvent'):]: v for k, v in ev.items() if k.startswith('nFTMotionEvent')}
VOICE0 = min(v for k, v in snd.items() if k.startswith('nSYAudioVoice'))
MACRO = {   # macro -> op name (one-word commands with an argument, or a word + an address)
    'ftMotionCommandEnd': 'End', 'ftMotionCommandWait': 'SyncWait', 'ftMotionCommandWaitAsync': 'AsyncWait',
    'ftMotionPlayFGM': 'PlayFGM', 'ftMotionPlayVoice': 'PlayVoiceStoreInfo', 'ftMotionPlayInterruptableVoice': 'PlayLoopVoiceStoreInfo',
    'ftMotionCommandPlayFGMStoreInfo': 'PlayFGMStoreInfo', 'ftMotionCommandPlaySmashVoice': 'PlaySmashVoice',
    'ftMotionCommandPlayLoopSFXStoreInfo': 'PlayLoopSFXStoreInfo', 'ftMotionCommandReturn': 'Return',
    'ftMotionCommandLoopBegin': 'LoopBegin', 'ftMotionCommandLoopEnd': 'LoopEnd', 'ftMotionCommandPauseScript': 'PauseScript',
    'ftMotionCommandSubroutine': 'Subroutine', 'ftMotionCommandGoto': 'Goto', 'ftMotionCommandSetParallelScript': 'SetParallelScript',
}
SOUND = {'PlayFGM', 'PlayVoiceStoreInfo', 'PlayLoopVoiceStoreInfo', 'PlayFGMStoreInfo', 'PlaySmashVoice', 'PlayLoopSFXStoreInfo'}
OPNAME = {v: k for k, v in OP.items()}


def value(tok):
    tok = tok.strip()
    if tok in snd:
        return snd[tok]
    return int(tok, 0)


def parse_arrays(text):
    """{symbol: [items]}: an item is ('w', int) or ('m', macro, argtext)."""
    out = {}
    for m in re.finditer(r's32\s+(\w+)\s*\[\s*\]\s*=\s*\{(.*?)\};', text, re.S):
        items, body = [], m.group(2)
        for t in re.finditer(r'(\w+)\s*\(([^()]*)\)|(0x[0-9A-Fa-f]+|\d+)', body):
            if t.group(1):
                items.append(('m', t.group(1), t.group(2).strip().lstrip('&')))
            else:
                items.append(('w', int(t.group(3), 0)))
        out[m.group(1)] = items
    return out


def decode(items, i):
    """(op name, value, address symbol or None, next index)."""
    it = items[i]
    if it[0] == 'm':
        name = MACRO.get(it[1])
        if name is None:
            return ('?' + it[1], 0, None, i + 1)
        if name in ('Subroutine', 'Goto', 'SetParallelScript'):
            return (name, 0, it[2], i + 1)
        return (name, value(it[2]) if it[2] else 0, None, i + 1)
    w = it[1]
    op = w >> 26
    n = WORDS[op] if op < len(WORDS) else 1
    return (OPNAME.get(op, '?%d' % op), w & 0x3FFFFFF, None, i + n)


def run(arrays, sym, frame0=0.0, depth=0):
    """Sound events [(frame, op, id)] of a script started at frame0."""
    evs, threads = [], []
    if sym not in arrays or depth > 4:
        return evs
    stack, loops, items, i, frame = [], [], arrays[sym], 0, frame0
    for _ in range(4000):
        if i >= len(items) or frame > 900:
            break
        op, v, addr, nxt = decode(items, i)
        if op in ('End', 'PauseScript'):
            break
        if op == 'SyncWait':
            frame += v
        elif op == 'AsyncWait':
            frame = max(frame, float(v))
        elif op in SOUND:
            evs.append((frame, op, v))
        elif op == 'LoopBegin':
            loops.append([nxt, v, items])
        elif op == 'LoopEnd':
            if loops:
                loops[-1][1] -= 1
                if loops[-1][1] > 0:
                    i = loops[-1][0]
                    continue
                loops.pop()
        elif op == 'Subroutine':
            stack.append((items, nxt))
            items, i = arrays.get(addr, []), 0
            continue
        elif op == 'Return':
            if not stack:
                break
            items, i = stack.pop()
            continue
        elif op == 'Goto':
            items, i = arrays.get(addr, []), 0
            continue
        elif op == 'SetParallelScript':
            threads.append((addr, frame))
        i = nxt
    for addr, f in threads:
        evs += run(arrays, addr, f, depth + 1)
    return sorted(evs)


def main():
    rows, missing = [], []
    for kind, f in enumerate(FIGHTERS):
        text = strip(open(os.path.join(DECOMP, 'src/sc/scsubsys/scsubsysdata%s.c' % f)).read())
        arrays = parse_arrays(text)
        m = re.search(r'FTMotionDesc\s+dFT\w*SubMotionDescs\[\]\s*=\s*\{(.*?)\};', text, re.S)
        descs = [[x.strip().lstrip('&') for x in line.split(',')] for line in m.group(1).strip().split('\n') if line.strip()]
        for demo in range(1, 5):
            d = descs[demo]
            script = d[1]
            evs = run(arrays, script) if not script.startswith('0x') else []
            if script not in arrays and not script.startswith('0x'):
                missing.append('%s %d %s' % (f, demo, script))
            rows.append((kind, demo, f, d[0], script, evs))
    print('// gen/ssb64_victory.h: generated by tools/sounds/ssb64_victory_gen.py from the decomp (do not edit). SSB64\'s demo')
    print('// motions Win1..Win4 (submotions 1..4) per fighter: each sound command\'s motion frame and FGM id (gm/gmsound.h).')
    print('// ref: src/sc/scsubsys/scsubsysdata<f>.c dFT<F>SubMotionDescs; src/ft/ftmain.c:ftMainParseMotionEvent')
    print('#pragma once')
    print('#define SSB64_VIC_VOICE0 %d   // the first voice FGM (nSYAudioVoice*)' % VOICE0)
    print('typedef struct Ssb64VicEv { unsigned char kind, demo; unsigned short frame, fgm; unsigned char op; } Ssb64VicEv;')
    print('// op: 0 a plain play (PlayFGM / PlayFGMStoreInfo), 1 a voice (PlayVoice, PlayInterruptableVoice), 2 a loop sound, 3 a smash voice')
    print('static const Ssb64VicEv kSsb64VicEv[] = {')
    kinds = {'PlayFGM': 0, 'PlayFGMStoreInfo': 0, 'PlayVoiceStoreInfo': 1, 'PlayLoopVoiceStoreInfo': 1, 'PlayLoopSFXStoreInfo': 2, 'PlaySmashVoice': 3}
    n = 0
    for kind, demo, f, anim, script, evs in rows:
        for fr, op, v in evs:
            print('    { %d, %d, %d, %d, %d },   // %s Win%d (%s, %s) %s' % (kind, demo, int(fr), v, kinds[op], f, demo, anim, script, op))
            n += 1
    if not n:
        print('    { 0, 0, 0, 0, 0 },')
    print('};')
    print('#define SSB64_VIC_NEV %d' % n)
    for x in missing:
        print('// (script not found: %s)' % x)


if __name__ == '__main__':   # (ssb64_victory_fx_gen.py imports the tables' reader)
    main()
