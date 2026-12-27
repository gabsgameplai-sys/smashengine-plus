#!/usr/bin/env python3
"""n64seq_cmp.py — compare our N64 sequence player's render of a BGM with an emulator's capture of the same music.

    tools/music/n64seq_cmp.py EMU.raw OURS.wav [--emu-rate 44100] [--secs 25] [--max-lag 30] [--csv FILE]

EMU.raw: mupen64plus's audio through SDL's disk driver (tools/test_emu_music.py: raw 16-bit stereo, 44.1 kHz), a headless match with the
music on. OURS.wav: audio_ssb64_music --ids N (32 kHz stereo). Both are reduced to mono at 8 kHz; ours is slid along the capture (the
boot, the countdown and the effects come first there) to the offset where the loudness envelopes (100 ms RMS, in dB) agree best. Reported:
the offset, the envelope correlation, the level difference (dB), the long-term spectrum in third-octave bands from 100 Hz to 3.2 kHz
(correlation and mean difference), the spectral centroids, and the correlation of the first and the second half separately (a tempo that
drifts shows there). Pure Python (no numpy). The capture has the match's sound effects in it: expect a high but not perfect match.
"""
import argparse, array, cmath, math, struct, sys, wave

RATE = 8000


def load_raw(path, rate):
    a = array.array("h")
    a.frombytes(open(path, "rb").read())
    if sys.byteorder == "big":
        a.byteswap()
    return mono(a, 2, rate)


def load_wav(path):
    w = wave.open(path)
    a = array.array("h")
    a.frombytes(w.readframes(w.getnframes()))
    ch, rate = w.getnchannels(), w.getframerate()
    return mono(a, ch, rate)


def mono(a, ch, rate):
    n = len(a) // ch
    m = [sum(a[i * ch + c] for c in range(ch)) / (ch * 32768.0) for i in range(n)]
    return resample(m, rate, RATE)


def resample(x, r0, r1):
    """Box-filtered decimation to r1 (a low-pass at the new Nyquist, roughly)."""
    n1 = int(len(x) * r1 / r0)
    out = [0.0] * n1
    ratio = r0 / r1
    for i in range(n1):
        a, b = i * ratio, (i + 1) * ratio
        ia, ib = int(a), min(int(b), len(x) - 1)
        s = 0.0
        for j in range(ia, ib + 1):
            s += x[j]
        out[i] = s / (ib - ia + 1)
    return out


def envelope(x, win_ms=100):
    step = RATE * win_ms // 1000
    env = []
    for i in range(0, len(x) - step + 1, step):
        e = sum(v * v for v in x[i:i + step]) / step
        env.append(10 * math.log10(e) if e > 1e-10 else -100.0)
    return env


def corr(x, y):
    n = len(x)
    if n < 2:
        return 0.0
    mx, my = sum(x) / n, sum(y) / n
    sxy = sum((a - mx) * (b - my) for a, b in zip(x, y))
    sxx = sum((a - mx) ** 2 for a in x)
    syy = sum((b - my) ** 2 for b in y)
    return sxy / math.sqrt(sxx * syy) if sxx > 0 and syy > 0 else 0.0


def fft(a):
    n = len(a)
    if n == 1:
        return a
    ev, od = fft(a[0::2]), fft(a[1::2])
    t = [cmath.exp(-2j * math.pi * k / n) * od[k] for k in range(n // 2)]
    return [ev[k] + t[k] for k in range(n // 2)] + [ev[k] - t[k] for k in range(n // 2)]


def bands(x, n=4096):
    """Mean power per third-octave band (100 Hz .. 3.2 kHz) over Hann windows."""
    edges = [100 * 2 ** (k / 3) for k in range(16)]   # 100 .. 3200
    acc = [0.0] * (len(edges) - 1)
    hann = [0.5 - 0.5 * math.cos(2 * math.pi * i / n) for i in range(n)]
    count = 0
    for s in range(0, len(x) - n, n):
        spec = fft([complex(x[s + i] * hann[i]) for i in range(n)])
        for b in range(len(acc)):
            lo, hi = int(edges[b] * n / RATE), max(int(edges[b + 1] * n / RATE), int(edges[b] * n / RATE) + 1)
            acc[b] += sum(abs(spec[k]) ** 2 for k in range(lo, hi))
        count += 1
    return [10 * math.log10(v / max(count, 1) + 1e-12) for v in acc], edges


def chroma_frames(x, hop_s=0.1, n=4096):
    """12 pitch-class energies (110 Hz .. 1.76 kHz, A = 0) per frame, hop_s apart."""
    hop = int(hop_s * RATE)
    hann = [0.5 - 0.5 * math.cos(2 * math.pi * i / n) for i in range(n)]
    out = []
    for st in range(0, len(x) - n, hop):
        spec = fft([complex(x[st + i] * hann[i]) for i in range(n)])
        c = [0.0] * 12
        for k in range(int(110 * n / RATE), int(1760 * n / RATE)):
            f = k * RATE / n
            pc = int(round(12 * math.log2(f / 110.0))) % 12
            c[pc] += abs(spec[k]) ** 2
        t = sum(c) or 1.0
        out.append([v / t for v in c])
    return out


def fine_spectrum(x, n=8192):
    """Long-term power spectrum on a 25-cent grid, 110 Hz .. 3.5 kHz (dB)."""
    hann = [0.5 - 0.5 * math.cos(2 * math.pi * i / n) for i in range(n)]
    nb = int(12 * 4 * math.log2(3520 / 110))
    acc = [0.0] * nb
    count = 0
    for st in range(0, len(x) - n, n // 2):
        spec = fft([complex(x[st + i] * hann[i]) for i in range(n)])
        for k in range(int(110 * n / RATE), int(3520 * n / RATE)):
            b = int(4 * 12 * math.log2(k * RATE / n / 110.0))
            if 0 <= b < nb:
                acc[b] += abs(spec[k]) ** 2
        count += 1
    return [10 * math.log10(v / max(count, 1) + 1e-12) for v in acc]


def tuning(se, so):
    """The shift (cents) of ours against the capture that makes their fine spectra agree best, and the correlation at no shift."""
    # the spectra's slow trend out (a 1-octave moving mean), so the peaks of the notes decide
    def detrend(v, w=24):
        return [v[i] - sum(v[max(0, i - w):i + w + 1]) / len(v[max(0, i - w):i + w + 1]) for i in range(len(v))]
    de, do = detrend(se), detrend(so)
    best = (-2.0, 0)
    for sh in range(-12, 13):   # 25 cents each: +-300 cents
        xe = de[max(0, sh):len(de) + min(0, sh)]
        xo = do[max(0, -sh):len(do) + min(0, -sh)]
        c = corr(xe, xo)
        if c > best[0]:
            best = (c, sh)
    c0 = corr(de, do)
    return best[1] * 25, best[0], c0


def cos(a, b):
    na = math.sqrt(sum(v * v for v in a)); nb = math.sqrt(sum(v * v for v in b))
    return sum(x * y for x, y in zip(a, b)) / (na * nb) if na > 0 and nb > 0 else 0.0


def centroid(x, n=4096):
    num = den = 0.0
    for s in range(0, len(x) - n, n * 2):
        spec = fft([complex(x[s + i]) for i in range(n)])
        for k in range(1, n // 2):
            m = abs(spec[k]) ** 2
            num += k * RATE / n * m
            den += m
    return num / den if den else 0.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("emu")
    ap.add_argument("ours")
    ap.add_argument("--emu-rate", type=int, default=44100)
    ap.add_argument("--secs", type=float, default=25.0)
    ap.add_argument("--max-lag", type=float, default=30.0)
    ap.add_argument("--emu-from", type=float, default=0.0, help="skip this many seconds of the capture (the countdown and its effects)")
    ap.add_argument("--csv")
    a = ap.parse_args()
    emu = load_raw(a.emu, a.emu_rate)[int(a.emu_from * RATE):]
    ours = load_wav(a.ours)
    ours = ours[:int(a.secs * RATE)]
    ee, eo = envelope(emu), envelope(ours)
    best = (-2.0, 0)
    n = len(eo)
    mean_o = sum(10 ** (v / 10) for v in eo) / n   # (a lag where the capture is silent against ours is no match: skip those)
    for lag in range(0, min(int(a.max_lag * 10), len(ee) - n) + 1):
        if sum(10 ** (v / 10) for v in ee[lag:lag + n]) / n < mean_o * 0.06:
            continue
        c = corr(ee[lag:lag + n], eo)
        if c > best[0]:
            best = (c, lag)
    c, lag = best
    print(f"offset {lag / 10 + a.emu_from:.1f} s in the capture: envelope correlation {c:.3f} over {n / 10:.0f} s")
    side = [corr(ee[lag + d:lag + d + n], eo) for d in (-10, -5, 5, 10) if 0 <= lag + d <= len(ee) - n]
    print(f"  the same at -1 s, -0.5 s, +0.5 s, +1 s: " + " ".join(f"{v:.3f}" for v in side) + " (a sharp peak means the timing is right)")
    h = n // 2
    print(f"  first half {corr(ee[lag:lag + h], eo[:h]):.3f}, second half {corr(ee[lag + h:lag + n], eo[h:n]):.3f}")
    seg_e = emu[lag * RATE // 10:(lag + n) * RATE // 10]
    seg_o = ours[:n * RATE // 10]
    rms = lambda x: math.sqrt(sum(v * v for v in x) / len(x))
    re, ro = rms(seg_e), rms(seg_o)
    print(f"  rms: emulator {re:.4f}, ours {ro:.4f}: ours {20 * math.log10(ro / re):+.1f} dB")
    be, edges = bands(seg_e)
    bo, _ = bands(seg_o)
    print(f"  third-octave band correlation {corr(be, bo):.3f}, mean level difference {sum(o - e for e, o in zip(be, bo)) / len(be):+.1f} dB")
    print("  band (Hz):  " + " ".join(f"{int(edges[i]):5d}" for i in range(len(be))))
    print("  emulator dB:" + " ".join(f"{v:5.0f}" for v in be))
    print("  ours dB:    " + " ".join(f"{v:5.0f}" for v in bo))
    print(f"  spectral centroid: emulator {centroid(seg_e):.0f} Hz, ours {centroid(seg_o):.0f} Hz")
    sh, cbest, c0 = tuning(fine_spectrum(seg_e), fine_spectrum(seg_o))
    print(f"  tuning: the fine spectra agree best with ours shifted {sh:+d} cents (correlation {cbest:.3f}; unshifted {c0:.3f})")
    # pitch classes over time: the notes, tempo and key (the loudness offset refined around +-0.6 s)
    start = max(0, lag - 10)
    ce, co = chroma_frames(emu[start * RATE // 10:(lag + n) * RATE // 10 + RATE]), chroma_frames(ours[:n * RATE // 10])
    base = lag - start   # (frames of 0.1 s) where the loudness offset falls in the capture's slice
    best = (-1.0, 0)
    for d in range(-6, 7):
        sims = [cos(ce[base + d + i], co[i]) for i in range(len(co)) if 0 <= base + d + i < len(ce)]
        if sims:
            m = sum(sims) / len(sims)
            if m > best[0]:
                best = (m, d)
    shifted = sum(cos(ce[base + best[1] + 30 + i], co[i]) for i in range(len(co)) if base + best[1] + 30 + i < len(ce)) / max(1, sum(1 for i in range(len(co)) if base + best[1] + 30 + i < len(ce)))
    print(f"  pitch-class (chroma) similarity {best[0]:.3f} (cosine, frame by frame, at {lag / 10 + best[1] / 10 + a.emu_from:.1f} s); the same frames against a 3 s shift read {shifted:.3f}")
    if a.csv:
        with open(a.csv, "w") as f:
            f.write("t,emu_db,ours_db\n")
            for i in range(n):
                f.write(f"{i / 10:.1f},{ee[lag + i]:.1f},{eo[i]:.1f}\n")


main()
