#!/usr/bin/env python3
"""Roughly compare our mixed Melee sound with Dolphin's (not bit-exact: loudness envelopes).

    tools/sfxwavcmp.py DOLPHIN.dsp.wav OURS.wav [--window MS] [--search S]

DOLPHIN.dsp.wav: probes/dolphin/run_probe.py --dump-audio (the DSP's mix at ~32 kHz, from boot).
OURS.wav: meleesim --wav-out (48 kHz, from the match's first tick). Both are reduced to a loudness
envelope (RMS in dB per window); ours is slid along Dolphin's to the best match (the boot and the
scene load come first there), and the report gives the offset, the envelopes' correlation (in dB,
on windows either side is audible), the level difference, and the onsets (a rise of 9 dB or more)
of each side and how many of ours have one of Dolphin's within two windows.

What differs by design (research/melee/divergences.toml melee.audio.*): Dolphin's mix has the
countdown's announcer, the crowd and reverb, and the DSP's own resampling and envelopes; ours is
dry. So expect a high correlation on the fighters' sounds and the music, not identity.
Pure Python (no numpy): the envelopes are small.
"""
import argparse
import array
import math
import sys
import wave


def envelope(path, window_ms):
    w = wave.open(path)
    rate, ch, n = w.getframerate(), w.getnchannels(), w.getnframes()
    if w.getsampwidth() != 2:
        sys.exit(f"{path}: 16-bit PCM expected")
    a = array.array("h", w.readframes(n))
    if sys.byteorder == "big":
        a.byteswap()
    step = max(1, int(rate * window_ms / 1000))
    env = []
    for i in range(0, n - step + 1, step):
        s = 0
        for j in range(i * ch, (i + step) * ch):
            s += a[j] * a[j]
        rms = math.sqrt(s / (step * ch)) / 32768.0
        env.append(20 * math.log10(rms) if rms > 1e-5 else -100.0)
    return env, rate


def corr(x, y):
    n = len(x)
    if n < 2:
        return 0.0
    mx, my = sum(x) / n, sum(y) / n
    sxy = sum((a - mx) * (b - my) for a, b in zip(x, y))
    sxx = sum((a - mx) ** 2 for a in x)
    syy = sum((b - my) ** 2 for b in y)
    return sxy / math.sqrt(sxx * syy) if sxx > 0 and syy > 0 else 0.0


def onsets(env, rise=9.0, floor=-60.0):
    out = []
    for i in range(2, len(env)):
        if env[i] > floor and env[i] - min(env[i - 1], env[i - 2]) >= rise:
            if not out or i - out[-1] > 3:
                out.append(i)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dolphin")
    ap.add_argument("ours")
    ap.add_argument("--window", type=float, default=10.0, help="envelope window in ms (default 10)")
    ap.add_argument("--search", type=float, default=15.0, help="seconds of Dolphin's dump to search for the start")
    a = ap.parse_args()
    d, dr = envelope(a.dolphin, a.window)
    o, orate = envelope(a.ours, a.window)
    best, best_c = 0, -2.0
    maxoff = min(len(d) - len(o), int(a.search * 1000 / a.window))
    for off in range(0, max(1, maxoff + 1)):
        seg = d[off:off + len(o)]
        if len(seg) < len(o):
            break
        pairs = [(x, y) for x, y in zip(seg, o) if x > -60 or y > -60]
        c = corr([p[0] for p in pairs], [p[1] for p in pairs])
        if c > best_c:
            best, best_c = off, c
    seg = d[best:best + len(o)]
    both = [(x, y) for x, y in zip(seg, o) if x > -60 and y > -60]
    level = sum(y - x for x, y in both) / len(both) if both else 0.0
    od, oo = onsets(seg), onsets(o)
    hit = sum(1 for i in oo if any(abs(i - j) <= 2 for j in od))
    print(f"{a.ours} vs {a.dolphin}: ours starts {best * a.window / 1000:.2f} s into Dolphin's dump; "
          f"envelope correlation {best_c:.3f} over {len(o)} windows of {a.window:g} ms; "
          f"ours {level:+.1f} dB where both sound; onsets: ours {len(oo)}, Dolphin's {len(od)}, "
          f"{hit} of ours within {2 * a.window:g} ms of one of Dolphin's")


if __name__ == "__main__":
    main()
