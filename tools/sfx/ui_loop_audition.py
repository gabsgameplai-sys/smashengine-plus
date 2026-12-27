#!/usr/bin/env python3
"""ui_loop_audition.py: loop variants of a short sound, to listen to and to measure.

    python3 tools/sfx/ui_loop_audition.py SRC.wav OUTDIR [--seconds 10]

Writes one WAV per variant into OUTDIR (the loop repeated for about --seconds, at 48 kHz, 16-bit mono, upsampled linearly as the app's
mixer does), an all_variants.wav (every variant in order, a second of silence between them) and prints each variant's seam numbers.

The loop builder is the same algorithm as engine/frontend/app/uisfx.c's (data/ui_sfx.toml's import_loop keys): cut [start, end) of the
file, optionally snapped to the best-matching pair of cut points (`snap_ms`), then the last `seam_ms` of the body crossfaded (equal power)
into its first, so the wrap is continuous by construction; `gap_ms` of silence after each repeat makes it pulse instead.

Seam numbers: `jump` is |first - last sample| over the typical sample-to-sample step (RMS of the first difference); 1.0 or less is as smooth as
the sound itself. `rms_dip` is the loudness (dB) of the 10 ms either side of the wrap against the loop's whole RMS (a gap in the sound reads as a pulse),
`lvl_step` the level (dB) of the 5 ms after the wrap minus the 5 ms before it (0: no step in loudness).
Python 3 standard library only.
"""
import argparse
import math
import os
import struct
import sys
import wave


def read_wav(path):
    with wave.open(path) as w:
        assert w.getsampwidth() == 2 and w.getnchannels() == 1, "16-bit mono expected"
        n = w.getnframes()
        return list(struct.unpack("<%dh" % n, w.readframes(n))), w.getframerate()


def write_wav(path, x, rate):
    with wave.open(path, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(rate)
        w.writeframes(struct.pack("<%dh" % len(x), *[max(-32768, min(32767, int(round(v)))) for v in x]))


def snap_cuts(x, a, b, rate, snap_ms, match_ms=2.0):
    """Move the cut points within +-snap_ms to the pair where the sound after `b` best continues as the sound after `a` does
    (least squared difference over match_ms), so the jump b-1 -> a lands where the waveform already goes that way."""
    r = int(rate * snap_ms / 1000.0)
    wlen = max(4, int(rate * match_ms / 1000.0))
    best = None
    for da in range(-r, r + 1):
        aa = a + da
        if aa < 0 or aa + wlen >= len(x):
            continue
        for db in range(-r, r + 1):
            bb = b + db
            if bb - aa < rate // 20 or bb + wlen > len(x):
                continue
            e = sum((x[bb + k] - x[aa + k]) ** 2 for k in range(wlen))
            e += 8.0 * (x[bb] - x[aa]) ** 2   # (the value jump itself, weighted)
            if best is None or e < best[0]:
                best = (e, aa, bb)
    return (best[1], best[2]) if best else (a, b)


def build_loop(x, rate, start_ms=0.0, end_ms=None, seam_ms=0.0, snap_ms=0.0, gap_ms=0.0):
    a = int(round(rate * start_ms / 1000.0))
    b = len(x) if end_ms is None else min(len(x), int(round(rate * end_ms / 1000.0)))
    if snap_ms > 0:
        a, b = snap_cuts(x, a, b, rate, snap_ms)
    s = int(round(rate * seam_ms / 1000.0))
    s = min(s, (b - a) // 2)
    n = b - a - s
    y = [float(x[a + i]) for i in range(n)]
    for i in range(s):   # the start fades in from the body's continuation x[b-s+i]
        t = (i + 0.5) / s
        wa, wb = math.sin(t * math.pi / 2), math.cos(t * math.pi / 2)
        y[i] = wa * x[a + i] + wb * x[b - s + i]
    y += [0.0] * int(round(rate * gap_ms / 1000.0))
    return y


def seam_stats(y, rate, gap_frames=0):
    body = y[:len(y) - gap_frames] if gap_frames else y
    d = [body[i + 1] - body[i] for i in range(len(body) - 1)]
    step = math.sqrt(sum(v * v for v in d) / max(1, len(d)))
    jump = abs(body[0] - body[-1]) / step if step else 0.0
    rms = math.sqrt(sum(v * v for v in body) / len(body))
    h = max(1, rate // 200)
    around = body[-h:] + body[:h]
    r2 = math.sqrt(sum(v * v for v in around) / len(around))
    rb = math.sqrt(sum(v * v for v in body[-h:]) / h)
    ra = math.sqrt(sum(v * v for v in body[:h]) / h)
    db = lambda v: 20.0 * math.log10(max(v, 1e-9))
    return jump, db(r2) - db(rms), db(ra) - db(rb)


VARIANTS = [   # name, params
    ("01_whole_hard", dict()),
    ("02_trim_tail_hard", dict(end_ms=765)),
    ("03_trim_head5_tail_hard", dict(start_ms=5, end_ms=765)),
    ("04_snap_zero_match_hard", dict(start_ms=0, end_ms=765, snap_ms=8)),
    ("05_whole_xfade10", dict(seam_ms=10)),
    ("06_whole_xfade30", dict(seam_ms=30)),
    ("07_whole_xfade80", dict(seam_ms=80)),
    ("08_trim_tail_xfade30", dict(end_ms=765, seam_ms=30)),
    ("09_snap_xfade10", dict(start_ms=0, end_ms=765, snap_ms=8, seam_ms=10)),
    ("10_snap_xfade30", dict(start_ms=0, end_ms=765, snap_ms=8, seam_ms=30)),
    ("11_mid_snap_xfade10", dict(start_ms=160, end_ms=700, snap_ms=8, seam_ms=10)),
    ("12_mid_snap_xfade30", dict(start_ms=160, end_ms=700, snap_ms=8, seam_ms=30)),
    ("13_mid_snap_xfade80", dict(start_ms=160, end_ms=700, snap_ms=8, seam_ms=80)),
    ("14_whole_gap120_pulse", dict(gap_ms=120)),
    ("15_trim_tail_gap250_pulse", dict(end_ms=765, gap_ms=250)),
]


def up48(y, rate):
    if rate == 48000:
        return list(y)
    step = rate / 48000.0
    out = []
    n = int(len(y) / step)
    for i in range(n):
        p = i * step
        k = int(p)
        f = p - k
        out.append(y[k] * (1 - f) + y[min(k + 1, len(y) - 1)] * f)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src")
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, default=10.0)
    a = ap.parse_args()
    x, rate = read_wav(a.src)
    os.makedirs(a.out, exist_ok=True)
    combined = []
    print("%-28s %8s %8s %9s %9s" % ("variant", "len_ms", "jump", "rms_dip", "lvl_step"))
    for name, p in VARIANTS:
        y = build_loop(x, rate, **p)
        gap = int(round(rate * p.get("gap_ms", 0.0) / 1000.0))
        jump, dip, step = seam_stats(y, rate, gap)
        print("%-28s %8.0f %8.2f %9.1f %9.1f" % (name, 1000.0 * len(y) / rate, jump, dip, step))
        reps = max(1, int(round(a.seconds * rate / len(y))))
        wav = up48(y * reps, rate)
        write_wav(os.path.join(a.out, "ui40_%s.wav" % name), wav, 48000)
        combined += wav + [0.0] * 48000
    write_wav(os.path.join(a.out, "all_variants.wav"), combined, 48000)
    print("all_variants.wav order:", ", ".join(n for n, _ in VARIANTS), "(1 s of silence between)")


if __name__ == "__main__":
    sys.exit(main())
