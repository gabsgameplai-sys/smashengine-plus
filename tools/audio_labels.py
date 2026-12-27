#!/usr/bin/env python3
"""audio_labels.py — read the sounds' label log ($SM_AU_LABEL_LOG, engine/audio/au_label.h) and report.

  audio_labels.py report LOG... [--csv DIR] [--misses N]
      per game: counts per label, per element, per "how" (override / hint / cause / name / loudness / other),
      the coverage (decided by cause or hint vs by name or loudness vs OTHER), and a few sounds per label;
      with --csv DIR (default: <cache>/<game>/audio_labels.csv) each game's distinct sounds as CSV
      (game, id, name, label, element, how, group, plays, median dB) to skim and correct: a correction
      goes in data/audio_labels.toml ([<game>] "<id or name>" = "<label>[,<element>]").
  audio_labels.py split LOG...
      per game, the hit sounds whose level the event gave (S, M, L, LL), their measured level (RMS over the
      first 150 ms x the play level, dB) by level, and the midpoint between the small and the big ones: the
      AuLabelMap.split_db that splits a hit of unknown strength.

Each log line: "au-label <game> id <id> name <name> label <l> element <e> how <h> owner <o> group <g> level <n> kb <k>
db <dB> bus <b> loop <0|1>". Reads the log only (no game data). The cache root is $SM_CACHE_DIR, else the
default volume's, else the source tree's cache/ (as sm_cache.h).
"""
import collections
import csv
import os
import statistics
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def cache_root():
    d = os.environ.get('SM_CACHE_DIR')
    if d:
        return d
    return os.path.join(REPO, 'cache')


def parse(paths):
    for p in paths:
        with open(p, encoding='utf-8', errors='replace') as f:
            for line in f:
                t = line.split()
                if len(t) < 4 or t[0] != 'au-label':
                    continue
                r = {'game': t[1]}
                for i in range(2, len(t) - 1, 2):
                    r[t[i]] = t[i + 1]
                yield r


def report(paths, csv_dir, misses):
    rows = list(parse(paths))
    games = sorted({r['game'] for r in rows})
    for g in games:
        rs = [r for r in rows if r['game'] == g]
        n = len(rs)
        print(f'== {g}: {n} voices')
        for key in ('label', 'element', 'how'):
            c = collections.Counter(r[key] for r in rs)
            print(f'  {key:8s}', '  '.join(f'{k} {v}' for k, v in c.most_common()))
        how = collections.Counter(r['how'] for r in rs)
        cause = how['cause'] + how['hint'] + how['override']
        fall = how['name'] + how['loudness']
        other = how['other']
        print(f'  coverage  by cause/hint {100 * cause / n:.0f}%  by name/loudness {100 * fall / n:.0f}%  other {100 * other / n:.0f}%')
        by_label = collections.defaultdict(collections.Counter)
        for r in rs:
            by_label[r['label']][r['name'] if r['name'] != '-' else r['id']] += 1
        for lb, c in sorted(by_label.items()):
            print(f'    {lb:13s}', ', '.join(f'{k}' + (f' x{v}' if v > 1 else '') for k, v in c.most_common(misses)))
        sounds = {}
        for r in rs:
            k = (r['id'], r['name'])
            s = sounds.setdefault(k, {'r': r, 'db': []})
            try:
                s['db'].append(float(r['db']))
            except (KeyError, ValueError):
                pass
        out = os.path.join(csv_dir or os.path.join(cache_root(), g), 'audio_labels.csv' if not csv_dir else f'{g}.csv')
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, 'w', newline='') as f:
            w = csv.writer(f)
            w.writerow(['game', 'id', 'name', 'label', 'element', 'how', 'group', 'plays', 'median_db'])
            for (sid, name), s in sorted(sounds.items(), key=lambda kv: (kv[1]['r']['label'], kv[0][1])):
                r = s['r']
                w.writerow([g, sid, name, r['label'], r['element'], r['how'], r.get('group', '-'), len(s['db']),
                            f'{statistics.median(s["db"]):.1f}' if s['db'] else ''])
        print(f'  csv: {out}')


def split(paths):
    rows = [r for r in parse(paths) if r['label'] in ('hit_small', 'hit_big') and r.get('level', '-1') != '-1']
    for g in sorted({r['game'] for r in rows}):
        lv = collections.defaultdict(list)
        for r in rows:
            if r['game'] == g:
                lv[int(r['level'])].append(float(r['db']))
        print(f'== {g}')
        for k in sorted(lv):
            d = lv[k]
            print(f'  level {k}: n {len(d)}  median {statistics.median(d):.1f} dB  min {min(d):.1f}  max {max(d):.1f}')
        small = [x for k in lv if k < 2 for x in lv[k]]
        big = [x for k in lv if k >= 2 for x in lv[k]]
        if small and big:
            print(f'  split (midpoint of the medians): {(statistics.median(small) + statistics.median(big)) / 2:.1f} dB')
        else:
            print('  split: not enough levels seen')


def main(argv):
    if len(argv) < 3 or argv[1] not in ('report', 'split'):
        print(__doc__)
        return 2
    args = argv[2:]
    csv_dir, misses = None, 6
    paths = []
    i = 0
    while i < len(args):
        if args[i] == '--csv' and i + 1 < len(args):
            csv_dir = args[i + 1]
            i += 2
        elif args[i] == '--misses' and i + 1 < len(args):
            misses = int(args[i + 1])
            i += 2
        else:
            paths.append(args[i])
            i += 1
    if argv[1] == 'report':
        report(paths, csv_dir, misses)
    else:
        split(paths)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
