#!/usr/bin/env python3
"""Run every Melee trace scenario (tests/melee/*.txt) through meleesim, free and with --feed hits, and
diff each with tools/tracediff.py --strict.

    tools/melee_suite.py [--build DIR] [--traces DIR] [--iso ISO] [--only SUBSTR] [--out DIR] [-j N]

Traces (the probe's, probes/dolphin/run_probe.py) are looked up as <traces>/<sub>/<name>.exp.jsonl for
the subdirectories '', hits, specials, ledge, camera, stage, multibody (fox_movement and marth_movement are
fox / marth). Defaults: build = ./build, traces = ../../build-sim/melee relative to a worktree or
./build-sim/melee, iso = $MELEE_ISO or $SM_GAMEDATA_DIR/melee_usa.iso,
out = /tmp/smashengine/melee-suite. Exit status 1 if any run fails.
"""
import argparse
import concurrent.futures as cf
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SUBDIRS = ('', 'hits', 'specials', 'ledge', 'camera', 'stage', 'multibody')
ALIAS = {'fox_movement': 'fox', 'marth_movement': 'marth'}


def default_traces():
    for p in (os.path.join(ROOT, 'build-sim', 'melee'),
              os.path.join(ROOT, '..', '..', '..', 'build-sim', 'melee')):   # a worktree under .claude/worktrees
        if os.path.isdir(p):
            return os.path.abspath(p)
    return os.path.join(ROOT, 'build-sim', 'melee')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--build', default=os.path.join(ROOT, 'build'))
    ap.add_argument('--traces', default=default_traces())
    ap.add_argument('--iso', default=os.environ.get('MELEE_ISO', os.path.expandvars('$SM_GAMEDATA_DIR/melee_usa.iso')))
    ap.add_argument('--only')
    ap.add_argument('--out', default='/tmp/smashengine/melee-suite')
    ap.add_argument('-j', type=int, default=8)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    jobs, missing = [], []
    for f in sorted(os.listdir(os.path.join(ROOT, 'tests', 'melee'))):
        if not f.endswith('.txt'):
            continue
        n = f[:-4]
        if a.only and a.only not in n:
            continue
        exp = next((p for d in SUBDIRS for p in [os.path.join(a.traces, d, ALIAS.get(n, n) + '.exp.jsonl')]
                    if os.path.exists(p)), None)
        if not exp:
            missing.append(n)
            continue
        for mode in ('free', 'hits'):
            jobs.append((n, exp, mode))

    def run(job):
        n, exp, mode = job
        act = os.path.join(a.out, f'{n}.{mode}.jsonl')
        cmd = [os.path.join(a.build, 'meleesim'), '--iso', a.iso, '--inputs', os.path.join(ROOT, 'tests', 'melee', n + '.txt'),
               '--trace', exp, '--out', act] + (['--feed', 'hits'] if mode == 'hits' else [])
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            return n, mode, False, [f'meleesim exit {r.returncode}: {r.stderr.strip()[-200:]}']
        d = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'tracediff.py'), '--strict', exp, act, '--max', '3'],
                           capture_output=True, text=True)
        return n, mode, d.returncode == 0, d.stdout.strip().split('\n')[:4]

    bad = 0
    with cf.ThreadPoolExecutor(a.j) as ex:
        for n, mode, ok, info in ex.map(run, jobs):
            if not ok:
                bad += 1
                print('FAIL', n, mode, *info, sep='\n  ')
    for n in missing:
        print('no trace:', n)
    print(f'{len(jobs) - bad}/{len(jobs)} passed')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
