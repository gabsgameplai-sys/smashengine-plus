import os
d = os.environ.get('GFX_SCRIPTS', '/tmp/smashengine/ultgfx/ref')   # then: probes/switch/run_probe.py --bg --shot-at 400 --shot-dir <REF> SCRIPT OUT.jsonl
# (the screen must be UNLOCKED: a windowed Eden stalls at the match load otherwise)
os.makedirs(d, exist_ok=True)
for a, b in [('mario', 'kirby'), ('peach', 'zelda'), ('marth', 'captain'), ('pikachu', 'cloud')]:
    for st in ['battlefield', 'end']:
        open(f'{d}/{a}_{b}_{st}.txt', 'w').write(f'fighters {a} {b}\nstage {st}\nitems off\ndummy 1\n\n600 0 - 0 0\n')
