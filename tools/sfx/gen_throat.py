#!/usr/bin/env python3
"""Variations on the throat glide (gen_candidates.py's fwd5): a low tone gliding with a flutter. Forward ones rise, back ones fall.
Writes data/sfx/throat/*.wav. Pure Python.    python3 tools/sfx/gen_throat.py && tools/sfx/audition.sh ../throat/
"""
import math, os, random, struct, wave
from gen_candidates import SR, PEAK, n_samples, noise, env_ar, lowpass, resonator, mul, add, delay, gain

OUT = os.path.join(os.path.dirname(__file__), '..', '..', 'data', 'sfx', 'throat')


def voice(sec, f0, f1, curve=0.8, flat=31.0, fdepth=0.3, jitter=0.0, saw=False, formants=(), breath=0.0, lp=900.0, a=0.02, r=0.05, rng=None):
    """A glide from f0 to f1 Hz: a sine (or a saw), amplitude fluttering at flat Hz by fdepth, pitch jitter, optional formant
    resonances (vowel-ish), a breath of noise, low-passed at lp."""
    n = n_samples(sec)
    ph, out, jit = 0.0, [], 0.0
    for i in range(n):
        u = (i / max(1, n - 1)) ** curve
        f = f0 + (f1 - f0) * u
        if jitter:
            jit += (rng.uniform(-1, 1) - jit) * 0.002   # slow wander
            f *= 1.0 + jitter * jit * 6.0
        ph += 2 * math.pi * f / SR
        out.append((2.0 * ((ph / (2 * math.pi)) % 1.0) - 1.0) if saw else math.sin(ph))
    flutter = [1.0 - fdepth + fdepth * math.sin(2 * math.pi * flat * i / SR) for i in range(n)]
    x = mul(out, flutter)
    if formants:
        x = add(*[resonator(x, f, q) for f, q in formants])
    if breath:
        x = add(x, gain(lowpass(noise(n, rng), 1500), breath))
    return lowpass(mul(x, env_ar(n, a, r)), lp)


def gulps(parts, gap, **kw):   # several short glides in a row: [(sec, f0, f1), ...]
    out = []
    for k, (sec, f0, f1) in enumerate(parts):
        out = add(out, delay(voice(sec, f0, f1, **kw), k * gap)) if out else voice(sec, f0, f1, **kw)
    return out


def make(rng):
    form = ((520, 6), (1150, 7))
    s = {}
    s['f1_plain'] = voice(0.14, 140, 215, rng=rng)
    s['f2_low_slow'] = voice(0.19, 98, 158, curve=0.9, flat=24, lp=700, a=0.03, r=0.07, rng=rng)
    s['f3_vowel'] = voice(0.15, 130, 205, saw=True, formants=form, lp=1600, rng=rng)
    s['f4_double_gulp'] = gulps([(0.075, 128, 180), (0.085, 160, 232)], 0.07, rng=rng, flat=34, r=0.03)
    s['f5_wet'] = voice(0.15, 140, 235, flat=44, fdepth=0.45, jitter=1.0, breath=0.12, lp=1100, rng=rng)
    s['b1_plain'] = voice(0.14, 215, 140, r=0.045, rng=rng)
    s['b2_low_slow'] = voice(0.19, 158, 98, curve=0.9, flat=24, lp=700, a=0.03, r=0.07, rng=rng)
    s['b3_vowel'] = voice(0.15, 205, 125, saw=True, formants=form, lp=1500, rng=rng)
    s['b4_double_gulp'] = gulps([(0.075, 232, 175), (0.085, 180, 120)], 0.07, rng=rng, flat=34, r=0.03)
    s['b5_wet'] = voice(0.15, 235, 130, flat=44, fdepth=0.45, jitter=1.0, breath=0.12, lp=1000, rng=rng)
    return s


def save(name, x):
    pk = max(1e-9, max(abs(v) for v in x))
    n, fade = len(x), n_samples(0.004)
    x = [v / pk * PEAK * (min(1.0, (n - i) / fade) if i > n - fade else 1.0) for i, v in enumerate(x)]
    with wave.open(os.path.join(OUT, name + '.wav'), 'wb') as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(SR)
        w.writeframes(b''.join(struct.pack('<h', int(max(-1, min(1, v)) * 32767)) for v in x))


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    for name, x in make(random.Random(7)).items():
        save(name, x)
        print(name)
