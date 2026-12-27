#!/usr/bin/env python3
"""Candidate UI sounds for the shell: five 'forward' and five 'back' variants, subtle, low-tech with a biological bent
(chitin ticks, wet pops, throat glides). Pure Python (no numpy). Writes mono 16-bit 44.1 kHz WAVs to data/sfx/candidates/.

    python3 tools/sfx/gen_candidates.py && tools/sfx/audition.sh
"""
import math, os, random, struct, wave

SR = 44100
OUT = os.path.join(os.path.dirname(__file__), '..', '..', 'data', 'sfx', 'candidates')
PEAK = 0.28   # about -11 dBFS: subtle


def n_samples(sec): return int(sec * SR)


def noise(n, rng): return [rng.uniform(-1, 1) for _ in range(n)]


def env_exp(n, tau):   # instant attack, exponential decay (tau seconds)
    return [math.exp(-i / SR / tau) for i in range(n)]


def env_ar(n, a, r):   # soft attack a seconds, release r seconds
    out = []
    for i in range(n):
        t = i / SR
        out.append(min(1.0, t / a) * math.exp(-max(0.0, t - a) / r) if a > 0 else math.exp(-t / r))
    return out


def lowpass(x, fc):
    a = 1 - math.exp(-2 * math.pi * fc / SR)
    y, s = [], 0.0
    for v in x:
        s += a * (v - s)
        y.append(s)
    return y


def resonator(x, f, q):   # two-pole resonant band-pass, unity-ish gain at f
    w = 2 * math.pi * f / SR
    r = math.exp(-w / (2 * q))
    a1, a2 = -2 * r * math.cos(w), r * r
    g = 1 - r
    y1 = y2 = 0.0
    out = []
    for v in x:
        y = g * v - a1 * y1 - a2 * y2
        y2, y1 = y1, y
        out.append(y)
    return out


def sweep(n, f0, f1, shape='sine', curve=1.0):   # frequency glide; curve < 1 moves early
    ph, out = 0.0, []
    for i in range(n):
        u = (i / max(1, n - 1)) ** curve
        f = f0 + (f1 - f0) * u
        ph += 2 * math.pi * f / SR
        s = math.sin(ph)
        if shape == 'square': s = 1.0 if s >= 0 else -1.0
        out.append(s)
    return out


def crush(x, bits, hold):   # bit and sample-rate reduction: the low-tech part
    q = 2 ** (bits - 1)
    out, last = [], 0.0
    for i, v in enumerate(x):
        if i % hold == 0: last = round(v * q) / q
        out.append(last)
    return out


def mul(a, b): return [p * q for p, q in zip(a, b)]
def add(*xs):
    n = max(len(x) for x in xs)
    return [sum(x[i] for x in xs if i < len(x)) for i in range(n)]
def delay(x, sec, gain=1.0): return [0.0] * n_samples(sec) + [v * gain for v in x]
def gain(x, g): return [v * g for v in x]


def tick(rng, f, q, tau, dur=0.04):   # a chitin tick: a noise impulse ringing in a small resonant body
    n = n_samples(dur)
    x = mul(noise(n, rng), env_exp(n, tau))
    return resonator(x, f, q)


# ---------------------------------------------------------------- forward (advance: rising, opening)
def f1(rng):   # two chitin ticks, the second a little higher
    return add(tick(rng, 3300, 9, 0.0035), delay(tick(rng, 4200, 9, 0.003), 0.034, 0.8))

def f2(rng):   # wet pop: a short rising bubble and a breath of noise
    n = n_samples(0.07)
    bub = mul(sweep(n, 170, 430, curve=0.6), env_exp(n, 0.02))
    air = mul(lowpass(noise(n, rng), 1800), env_exp(n, 0.006))
    return add(gain(bub, 0.9), gain(air, 0.25))

def f3(rng):   # two crushed blips, rising a fourth, soft
    a = n_samples(0.03)
    n1 = mul(sweep(a, 330, 330, 'square'), env_ar(a, 0.002, 0.012))
    n2 = mul(sweep(a, 494, 494, 'square'), env_ar(a, 0.002, 0.014))
    return lowpass(crush(add(n1, delay(n2, 0.032)), 5, 3), 2600)

def f4(rng):   # mandible click: a click in two resonances over a tiny low thump
    n = n_samples(0.06)
    click = add(resonator(mul(noise(n, rng), env_exp(n, 0.003)), 1250, 7), gain(resonator(mul(noise(n, rng), env_exp(n, 0.002)), 2700, 8), 0.7))
    thump = mul(sweep(n, 120, 70), env_exp(n, 0.012))
    return add(gain(click, 1.0), gain(thump, 0.35))

def f5(rng):   # a throat glide: low tone rising with a flutter
    n = n_samples(0.14)
    tone = sweep(n, 140, 215, curve=0.8)
    flutter = [0.7 + 0.3 * math.sin(2 * math.pi * 31 * i / SR) for i in range(n)]
    return lowpass(mul(mul(tone, flutter), env_ar(n, 0.02, 0.05)), 900)


# ---------------------------------------------------------------- back (return: falling, closing)
def b1(rng):   # the same two ticks, descending, softer
    return gain(add(tick(rng, 3900, 9, 0.003), delay(tick(rng, 2900, 9, 0.0035), 0.034, 0.8)), 0.8)

def b2(rng):   # a soft burst falling away
    n = n_samples(0.08)
    bub = mul(sweep(n, 300, 105, curve=0.6), env_exp(n, 0.025))
    air = mul(lowpass(noise(n, rng), 1200), env_exp(n, 0.008))
    return add(gain(bub, 0.8), gain(air, 0.22))

def b3(rng):   # two crushed blips, falling
    a = n_samples(0.03)
    n1 = mul(sweep(a, 494, 494, 'square'), env_ar(a, 0.002, 0.012))
    n2 = mul(sweep(a, 330, 330, 'square'), env_ar(a, 0.002, 0.016))
    return gain(lowpass(crush(add(n1, delay(n2, 0.032)), 5, 3), 2200), 0.9)

def b4(rng):   # a single duller click, no thump
    n = n_samples(0.05)
    return gain(add(resonator(mul(noise(n, rng), env_exp(n, 0.0032)), 700, 6), gain(resonator(mul(noise(n, rng), env_exp(n, 0.002)), 1500, 7), 0.6)), 0.9)

def b5(rng):   # an exhale: breath noise whose colour falls
    n = n_samples(0.13)
    x = noise(n, rng)
    out = []
    for i in range(n):
        out.append(x[i])
    a = lowpass(out[: n // 2], 2400) + lowpass(out[n // 2:], 900)
    return mul(a, env_ar(n, 0.012, 0.05))


SOUNDS = {'fwd1_chitin_ticks': f1, 'fwd2_wet_pop': f2, 'fwd3_crush_blips': f3, 'fwd4_mandible_click': f4, 'fwd5_throat_glide': f5,
          'back1_chitin_ticks_down': b1, 'back2_soft_burst': b2, 'back3_crush_blips_down': b3, 'back4_dull_click': b4, 'back5_exhale': b5}


def save(name, x):
    pk = max(1e-9, max(abs(v) for v in x))
    n = len(x)
    fade = min(n, n_samples(0.004))
    x = [v / pk * PEAK * (min(1.0, (n - i) / fade) if i > n - fade else 1.0) for i, v in enumerate(x)]
    with wave.open(os.path.join(OUT, name + '.wav'), 'wb') as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(SR)
        w.writeframes(b''.join(struct.pack('<h', int(max(-1, min(1, v)) * 32767)) for v in x))


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    for name, fn in SOUNDS.items():
        save(name, fn(random.Random(name)))
        print(name)
