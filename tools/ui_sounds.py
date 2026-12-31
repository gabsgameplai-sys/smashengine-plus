#!/usr/bin/env python3
"""ui_sounds.py — a page to listen to every game's menu sounds, by UI action (FRONTEND §3.19).

Nothing here plays a sound. It reads what `sysaudio` extracted into the import cache (usually outside the repo; may be committed):
<cache>/<game>/sysaudio/ui/index.tsv and its WAVs (engine/frontend/uisound/uisndx.c has the catalogue and where
each sound comes from), and writes

  <cache>/ui_sounds/index.html   a static page of <audio controls> (relative paths), one section per action with
                                 every game's candidates side by side, each labelled with its game, its name, what it
                                 is, its length and the line to put in ui_sounds.toml ("<game>:<name>"); the shipped
                                 default (data/ui_sounds.toml) is marked.

  ui_sounds.py page [--cache DIR]

Opening it is up to the user.
"""
import argparse, html, os, re

CACHE = os.path.expandvars('$SM_CACHE_DIR')
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

GAMES = [('ssb64', 'SSB64'), ('melee', 'Melee'), ('brawl', 'Brawl'), ('sm4sh', 'Smash 4'), ('ultimate', 'Ultimate')]
ACTIONS = [
    ('css_hover', 'Character select: the cursor onto a fighter'),
    ('css_select', 'Character select: a fighter picked'),
    ('css_costume', 'Character select: the costume changed'),
    ('css_ready', 'Character select: everyone ready (the "ready to fight" banner)'),
    ('confirm', 'Confirm: START on the ready screen (to the stage select), a popup\'s choice'),
    ('stage_move', 'Stage select: the cursor onto another stage'),
    ('stage_select', 'Stage select: a stage picked'),
    ('forward', 'Forward: menus going deeper, a player joining'),
    ('back', 'Back: cancel, a player leaving or unlocking'),
    ('cursor', 'Cursor: a generic menu move (popups, the shell, the rules bar)'),
]
# what a game plays for an action it has no sound for (research/<game>/claims.toml <game>.ui.*)
GAPS = {
    ('ssb64', 'css_hover'): 'nothing: the VS character select is silent on hover (mnPlayersVSAdjustCursor)',
    ('melee', 'css_hover'): 'nothing: mnCharSel_CursorThink plays no sound on hover',
    ('ssb64', 'css_ready'): 'no sound of its own',
    ('melee', 'css_ready'): 'no sound of its own',
    ('ssb64', 'back'): 'B is silent in every menu (the CSS\'s on-screen Back plays fgm_164)',
}


def read_tsv(path):
    rows, head = [], None
    if not os.path.isfile(path):
        return rows
    for line in open(path, encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if head is None:
            head = c
            continue
        rows.append(dict(zip(head, c)))
    return rows


def default_map():
    """The shipped map's choice per action: {action: (game, name)}."""
    out = {}
    path = os.path.join(REPO, 'data', 'ui_sounds.toml')
    if not os.path.isfile(path):
        return out
    for line in open(path, encoding='utf-8'):
        m = re.match(r'\s*([a-z_]+)\s*=\s*"([a-z0-9]+):([^"]+)"', line)
        if m:
            out[m.group(1)] = (m.group(2), m.group(3))
    return out


def card(rel, game_title, name, sub, secs, key, chosen):
    return ('<div class="clip%s"><span class="game">%s</span><span class="lab">%s%s</span><span class="sub">%s</span>'
            '<audio controls preload="none" src="%s"></audio><code>%s</code></div>'
            % (' chosen' if chosen else '', html.escape(game_title), html.escape(name),
               ' <span class="len">%.2f s</span>' % secs if secs else '', html.escape(sub), html.escape(rel),
               html.escape('"%s"' % key)))


def page(cache):
    out_dir = os.path.join(cache, 'ui_sounds')
    os.makedirs(out_dir, exist_ok=True)
    rel = lambda p: os.path.relpath(p, out_dir)
    dflt = default_map()
    idx = {g: read_tsv(os.path.join(cache, g, 'sysaudio', 'ui', 'index.tsv')) for g, _ in GAMES}
    body, toc, n = [], [], 0
    for action, title in ACTIONS:
        toc.append('<a href="#%s">%s</a>' % (action, action))
        rows = []
        for g, gt in GAMES:
            rs = [r for r in idx[g] if r.get('action') == action]
            cells = []
            for r in rs:
                p = os.path.join(cache, g, 'sysaudio', 'ui', r['file'])
                if not os.path.isfile(p):
                    continue
                secs = int(r['frames']) / float(r['rate']) if r.get('rate', '0') != '0' else 0
                sub = r.get('what', '')
                if r.get('ref'):
                    sub += ' — ' + r['ref']
                cells.append(card(rel(p), gt, r['name'], sub, secs, '%s:%s' % (g, r['name']), dflt.get(action) == (g, r['name'])))
                n += 1
            if cells:
                rows.append('<div class="row"><h3>%s</h3><div class="grid">%s</div></div>' % (html.escape(gt), ''.join(cells)))
            elif (g, action) in GAPS:
                rows.append('<div class="row"><h3>%s</h3><p class="none">%s</p></div>' % (html.escape(gt), html.escape(GAPS[(g, action)])))
            elif not idx[g]:
                rows.append('<div class="row"><h3>%s</h3><p class="none">not extracted (sysaudio --ui-only)</p></div>' % html.escape(gt))
            else:
                rows.append('<div class="row"><h3>%s</h3><p class="none">no candidate found</p></div>' % html.escape(gt))
        d = dflt.get(action)
        intro = 'Default: <code>"%s:%s"</code>' % (html.escape(d[0]), html.escape(d[1])) if d else ''
        body.append('<section id="%s"><h2>%s <span class="key">%s</span></h2><p class="intro">%s</p>%s</section>'
                    % (action, html.escape(title), action, intro, ''.join(rows)))
    doc = PAGE.replace('@TOC@', ' · '.join(toc)).replace('@BODY@', '\n'.join(body))
    path = os.path.join(out_dir, 'index.html')
    open(path, 'w', encoding='utf-8').write(doc)
    print('page: %s (%d clips)' % (path, n))


PAGE = '''<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Smash Menu Sounds</title>
<style>
:root { --bg: #f6f5f2; --fg: #1d1d1f; --muted: #6b6b70; --card: #fff; --line: #dedcd6; --accent: #b3261e; --pick: #fff4d6; }
@media (prefers-color-scheme: dark) { :root { --bg: #16161a; --fg: #ececf0; --muted: #9a9aa3; --card: #222228; --line: #34343c; --accent: #ff6b5e; --pick: #3a3220; } }
* { box-sizing: border-box; }
body { margin: 0; padding: 16px; background: var(--bg); color: var(--fg); font: 15px/1.45 -apple-system, system-ui, sans-serif; }
main { max-width: 1200px; margin: 0 auto; }
h1 { font-size: 24px; margin: 8px 0 4px; }
.lead { color: var(--muted); margin: 0 0 10px; }
nav { color: var(--muted); margin-bottom: 20px; }
nav a { color: var(--accent); text-decoration: none; }
section { border-top: 1px solid var(--line); padding-top: 12px; margin-top: 22px; }
h2 { font-size: 19px; margin: 0 0 2px; }
h2 .key { font: 13px ui-monospace, monospace; color: var(--muted); font-weight: normal; }
h3 { font-size: 13px; text-transform: uppercase; letter-spacing: .04em; color: var(--muted); margin: 12px 0 6px; }
.intro, .none { color: var(--muted); font-size: 13px; margin: 2px 0; }
.grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(260px, 1fr)); gap: 8px; }
.clip { background: var(--card); border: 1px solid var(--line); border-radius: 8px; padding: 8px 10px; min-width: 0; }
.clip.chosen { background: var(--pick); border-color: var(--accent); }
.game { display: block; font-size: 11px; text-transform: uppercase; letter-spacing: .05em; color: var(--accent); }
.lab { display: block; font-weight: 600; overflow-wrap: anywhere; }
.len { font-weight: normal; color: var(--muted); font-size: 12px; }
.sub { display: block; color: var(--muted); font-size: 12px; overflow-wrap: anywhere; }
code { display: block; font: 12px ui-monospace, monospace; color: var(--muted); overflow-wrap: anywhere; user-select: all; }
audio { width: 100%; height: 32px; margin-top: 4px; }
</style></head>
<body><main>
<h1>Smash menu sounds</h1>
<p class="lead">Every game's own sound for each of the engine's menu actions. Put the line under a clip into
<code style="display:inline">[sounds]</code> of ui_sounds.toml in your content folder (e.g.
<code style="display:inline">css_hover = "melee:sfx_174"</code>), or a file of your own. The shipped default is highlighted.</p>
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
