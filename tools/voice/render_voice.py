#!/usr/bin/env python3
"""render_voice.py — render the narrator's lines with a macOS `say` voice (the night victory screen's lead and names; a theme's
`narrator` also uses the match calls: app/narrator.h).

Silent: `say -o` writes files, nothing plays. Lines and respellings: data_night/victory/voice/lines.toml.

  render_voice.py --voice Fred [--only id ...]     -> data_night/victory/voice/<voice>/lead.wav, names/<fighter_id>.wav
                                                      and, for a voice with [voice.X.calls], calls/<call>.wav (the match's calls:
                                                      ready, 3, 2, 1, go, game, time, sudden_death, no_contest, winner_is)
                                                      A voice with `polish = true` ([voice.X]): each clip's leading silence trimmed (the
                                                      call sounds on its beat), its tail faded, levelled and lightly limited.
  render_voice.py --voice Daniel --report          -> the clips' durations (the calls against each game's slot: sm_start.c)
  render_voice.py --voice Ralph --compare DIR      -> DIR/<id>.wav: the display name, a pause, the respelling (for
                                                      the names the voice's table respells), and DIR/all.wav of them
"""
import argparse, array, math, os, subprocess, tomllib, wave

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FMT = '--data-format=LEI16@22050'


def say(voice, text, path):
    subprocess.run(['say', '-v', voice, FMT, '-o', path, text], check=True)


# Each game's room for a call: ticks (60/s) from the call to the next call, or to GO (sm_start.c's tables). A clip longer than its
# slot would run into the next call (Melee's "Ready" has 95 ticks, the others a second).
CALL_SLOT_S = {'ready': 95 / 60, '3': 1.0, '2': 1.0, '1': 1.0, 'go': 1.0}
RATE_OUT = 22050


def polish(path):
    """Trim leading silence to 2 ms before the first audible sample, cut the tail, fade it, level to the engine's measure
    (-18 dB, au_clip.h) under a -1 dBFS ceiling, and soft-limit what still pokes over -6 dBFS."""
    with wave.open(path) as w:
        par, raw = w.getparams(), w.readframes(w.getnframes())
    x = array.array('h')
    x.frombytes(raw)
    f = [v / 32768.0 for v in x]
    pk = max((abs(v) for v in f), default=0.0)
    if pk < 1e-5:
        return 0.0, 0.0
    rate, win = par.framerate, max(1, int(par.framerate * 0.002))
    def loud(i): return sum(v * v for v in f[i:i + win]) / win
    lead_thr, tail_thr = (pk * 10 ** (-45 / 20)) ** 2, (pk * 10 ** (-55 / 20)) ** 2
    a = next((i for i in range(0, max(1, len(f) - win), max(1, win // 4)) if loud(i) > lead_thr), 0)
    a = max(0, a - win)
    b = len(f)
    for i in range(len(f) - win, a, -max(1, win // 4)):
        if loud(i) > tail_thr:
            b = min(len(f), i + win + int(rate * 0.02))
            break
    f = f[a:b]
    n = len(f)
    for i in range(min(n, int(rate * 0.03))):   # 30 ms fade out; 2 ms in
        f[n - 1 - i] *= (i + 1) / min(n, int(rate * 0.03))
    for i in range(min(n, win)):
        f[i] *= (i + 1) / min(n, win)
    blk = min(n, int(0.4 * rate)) or 1       # au_clip.h's measure: 400 ms blocks, 75% overlap, gated
    ms = [sum(v * v for v in f[i:i + blk]) / blk for i in range(0, max(1, n - blk + 1), max(1, int(0.1 * rate)))]
    ms = [m for m in ms if m > 1e-7] or [1e-7]
    m1 = sum(ms) / len(ms)
    m2 = [m for m in ms if m > 0.1 * m1]
    ld = 10 * math.log10(sum(m2) / len(m2))
    g = 10 ** ((-18.0 - ld) / 20)
    f = [v * g for v in f]
    knee = 0.5   # -6 dBFS: above it a tanh bend toward the -1 dBFS ceiling (0.89)
    f = [math.copysign(knee + (0.89 - knee) * math.tanh((abs(v) - knee) / (0.89 - knee)), v) if abs(v) > knee else v for v in f]
    out = array.array('h', (int(max(-1.0, min(1.0, v)) * 32767) for v in f))
    with wave.open(path, 'wb') as w:
        w.setparams(par), w.writeframes(out.tobytes())
    return a / rate, (len(f) / rate)


def dur(path):
    with wave.open(path) as w:
        return w.getnframes() / w.getframerate()


def glob_wavs(d):
    return [(os.path.join(d, f), f[:-4]) for f in os.listdir(d) if f.endswith('.wav')] if os.path.isdir(d) else []


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--voice', required=True)
    ap.add_argument('--only', nargs='*', default=[], help='fighter ids (default: all)')
    ap.add_argument('--compare', metavar='DIR')
    ap.add_argument('--report', action='store_true', help='print the rendered clips\' durations')
    ap.add_argument('--no-calls', action='store_true', help='skip the match calls')
    ap.add_argument('--out', default=os.path.join(REPO, 'data_night/victory/voice'))
    a = ap.parse_args()
    fighters = tomllib.load(open(os.path.join(REPO, 'data/fighters.toml'), 'rb'))['fighter']
    lines = tomllib.load(open(os.path.join(REPO, 'data_night/victory/voice/lines.toml'), 'rb'))
    vt = lines.get('voice', {}).get(a.voice, {})
    table = vt.get('say', {})
    calls = {**lines.get('calls', {}), **vt.get('calls', {})} if 'calls' in vt else {}
    pol = bool(vt.get('polish'))
    doubtful = {**table, **vt.get('doubtful', {})}   # (--compare also writes the guesses not applied)
    plain = lambda n: n.replace('&', 'and')
    ids = a.only or list(fighters)

    if a.report:
        out = os.path.join(a.out, a.voice)
        for c in sorted(glob_wavs(out + '/calls')):
            print('call %-14s %.2f s' % (c[1], dur(c[0])))
        nm = sorted(glob_wavs(out + '/names'))
        print('names: %d, longest %s' % (len(nm), max(((dur(p), n) for p, n in nm), default=(0, '-'))))
        if os.path.exists(out + '/lead.wav'): print('lead %.2f s' % dur(out + '/lead.wav'))
        return
    if a.compare:
        os.makedirs(a.compare, exist_ok=True)
        pairs = []
        for i in ids:
            p, r = plain(fighters[i]['name']), doubtful.get(i)
            if r and r != p:
                say(a.voice, p, f'{a.compare}/_p.wav'), say(a.voice, r, f'{a.compare}/_r.wav')
                pairs.append(i)
                with wave.open(f'{a.compare}/_p.wav') as w1, wave.open(f'{a.compare}/_r.wav') as w2:
                    par, d1, d2 = w1.getparams(), w1.readframes(w1.getnframes()), w2.readframes(w2.getnframes())
                sil = lambda s: b'\0' * (int(par.framerate * s) * par.sampwidth * par.nchannels)
                with wave.open(f'{a.compare}/{i}.wav', 'wb') as w:
                    w.setparams(par), w.writeframes(d1 + sil(0.8) + d2)
        for t in ('_p.wav', '_r.wav'):
            os.remove(f'{a.compare}/{t}')
        print(len(pairs), 'pairs in', a.compare)
        return

    out = os.path.join(a.out, a.voice)
    os.makedirs(out + '/names', exist_ok=True)
    if not a.only:
        say(a.voice, lines['lead'], out + '/lead.wav')
        if pol: polish(out + '/lead.wav')
    for i in ids:
        say(a.voice, table.get(i) or plain(fighters[i]['name']), f'{out}/names/{i}.wav')
        if pol: polish(f'{out}/names/{i}.wav')
    print(len(ids), 'names ->', out)
    if calls and not a.only and not a.no_calls:
        os.makedirs(out + '/calls', exist_ok=True)
        for c, text in calls.items():
            if c == 'winner_is': text = lines['lead']
            p = f'{out}/calls/{c}.wav'
            say(a.voice, text, p)
            lead = polish(p)[0] if pol else 0.0
            d, slot = dur(p), CALL_SLOT_S.get(c)
            print('call %-12s %.2f s (lead cut %.0f ms)%s' % (c, d, lead * 1000, '  TOO LONG for its slot %.2f s' % slot if slot and d > slot else ''))


main()
