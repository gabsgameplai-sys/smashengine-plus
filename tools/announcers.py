#!/usr/bin/env python3
"""announcers.py — a page to listen to every game's narrator.

Nothing here plays a sound. Everything it writes goes to the import cache by default (it may also be committed in the repo).

  announcers.py page [--cache DIR]
      <cache>/announcers/index.html: a static page of <audio controls> over the WAVs sysaudio extracted
      (<cache>/<game>/sysaudio: narrator/ and names/), relative paths, grouped by game. Opening it is up to
      the user.
"""
import argparse, glob, html, io, json, math, os, re, shutil, struct, subprocess, sys, wave, zipfile

CACHE = os.path.expandvars("$SM_CACHE_DIR")
STUFF = os.path.expandvars("$SM_GAMEDATA_DIR")
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def wav_seconds(path):
    try:
        with wave.open(path, 'rb') as f:
            return f.getnframes() / float(f.getframerate())
    except Exception:
        return 0.0


def safe(s):
    return re.sub(r'[^A-Za-z0-9_.-]', '_', s)


# --- the listening page ---------------------------------------------------------------------------------------

GAMES = [('ssb64', 'Super Smash Bros. (N64)'), ('melee', 'Super Smash Bros. Melee'), ('brawl', 'Super Smash Bros. Brawl'),
         ('sm4sh', 'Super Smash Bros. for Wii U'), ('ultimate', 'Super Smash Bros. Ultimate')]
CALL_LABEL = {'ready': 'Ready', '3': '3', '2': '2', '1': '1', 'go': 'GO!', 'game': 'GAME!', 'time': 'TIME!',
              'sudden_death': 'Sudden Death', 'winner_is': 'The winner is...', 'no_contest': 'No contest',
              'wins': '...wins!'}
CALL_ORDER = ['ready', '3', '2', '1', 'go', 'game', 'time', 'sudden_death', 'winner_is', 'wins', 'no_contest']

def read_tsv(path):
    rows = []
    if not os.path.isfile(path):
        return rows
    head = None
    for line in open(path, encoding='utf-8', errors='replace'):
        if line.startswith('#'):
            continue
        c = line.rstrip('\n').split('\t')
        if head is None:
            head = c
            continue
        rows.append(dict(zip(head, c)))
    return rows


def clip(rel, label, sub=''):
    return ('<div class="clip"><span class="lab">%s</span>%s<audio controls preload="none" src="%s"></audio></div>'
            % (html.escape(label), '<span class="sub">%s</span>' % html.escape(sub) if sub else '', html.escape(rel)))


def page(cache):
    out_dir = os.path.join(cache, 'announcers')
    os.makedirs(out_dir, exist_ok=True)
    rel = lambda p: os.path.relpath(p, out_dir)
    body, toc = [], []

    def section(sid, title, parts, intro=''):
        toc.append('<a href="#%s">%s</a>' % (sid, html.escape(title)))
        body.append('<section id="%s"><h2>%s</h2>%s%s</section>' % (sid, html.escape(title),
                    '<p class="intro">%s</p>' % html.escape(intro) if intro else '', ''.join(parts)))

    for g, title in GAMES:
        sa = os.path.join(cache, g, 'sysaudio')
        if not os.path.isdir(sa):
            continue
        parts = ['<h3>Narrator</h3><div class="grid">']
        for c in CALL_ORDER:
            p = os.path.join(sa, 'narrator', c + '.wav')
            if os.path.isfile(p):
                parts.append(clip(rel(p), CALL_LABEL[c]))
        parts.append('</div>')
        names = read_tsv(os.path.join(sa, 'names', 'index.tsv'))
        have = [r for r in names if r.get('frames', '0') != '0']
        parts.append('<h3>Fighter names <span class="count">%d of %d</span></h3><div class="grid">' % (len(have), len(names)))
        for r in names:
            p = os.path.join(sa, 'names', safe(r['fighter']) + '.wav')
            if os.path.isfile(p):
                parts.append(clip(rel(p), r['name'], r['clip']))
        parts.append('</div>')
        missing = [r['name'] for r in names if r.get('frames', '0') == '0']
        if missing:
            parts.append('<p class="none">No call: %s</p>' % html.escape(', '.join(missing)))
        section(g, title, parts)

    doc = PAGE.replace('@TOC@', ' · '.join(toc)).replace('@BODY@', '\n'.join(body))
    path = os.path.join(out_dir, 'index.html')
    open(path, 'w', encoding='utf-8').write(doc)
    print('page:', path)


PAGE = '''<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Smash Announcers</title>
<style>
:root { --bg: #f6f5f2; --fg: #1d1d1f; --muted: #6b6b70; --card: #fff; --line: #dedcd6; --accent: #b3261e; }
@media (prefers-color-scheme: dark) { :root { --bg: #16161a; --fg: #ececf0; --muted: #9a9aa3; --card: #222228; --line: #34343c; --accent: #ff6b5e; } }
* { box-sizing: border-box; }
body { margin: 0; padding: 16px; background: var(--bg); color: var(--fg); font: 15px/1.45 -apple-system, system-ui, sans-serif; }
main { max-width: 1100px; margin: 0 auto; }
h1 { font-size: 24px; margin: 8px 0 4px; }
nav { color: var(--muted); margin-bottom: 20px; }
nav a { color: var(--accent); text-decoration: none; }
section { border-top: 1px solid var(--line); padding-top: 12px; margin-top: 20px; }
h2 { font-size: 19px; margin: 0 0 6px; }
h3 { font-size: 14px; text-transform: uppercase; letter-spacing: .04em; color: var(--muted); margin: 14px 0 6px; }
.count { font-weight: normal; }
.intro, .none { color: var(--muted); font-size: 13px; }
.grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(250px, 1fr)); gap: 8px; }
.clip { background: var(--card); border: 1px solid var(--line); border-radius: 8px; padding: 8px 10px; min-width: 0; }
.lab { display: block; font-weight: 600; overflow-wrap: anywhere; }
.sub { display: block; color: var(--muted); font-size: 12px; overflow-wrap: anywhere; }
audio { width: 100%; height: 32px; margin-top: 4px; }
</style></head>
<body><main>
<h1>Smash announcers</h1>
<nav>@TOC@</nav>
@BODY@
</main></body></html>
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('cmd', choices=['page'])
    ap.add_argument('--cache', default=CACHE)
    a = ap.parse_args()
    page(a.cache)


if __name__ == '__main__':
    main()
