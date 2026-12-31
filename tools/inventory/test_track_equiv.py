#!/usr/bin/env python3
"""tools_track_equiv: data/music/track_equiv.toml against the inventory it is written from (tools/inventory/track_equiv.py).

  - the table on disk is what the tool writes from this machine's inventory (SKIP without the inventory: a player's machine);
  - every track the matches can play by the picks (data/picks.toml `tracks`, `stage_tracks`, and the songs of the stages it lists,
    the inventory's stage `tracks`) has a title in the table that is not a code ("R03_ELECTRO", "a70_smm_title", the id itself),
    unless no source names it: those are the tool's `coded` list, which must stay empty here (KEEP_CODES names any allowed);
  - with no inventory: every picks.toml track still has a title in the shipped table.
"""
import os
import re
import sys
import tomllib
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import track_equiv  # noqa: E402

DATA = os.path.expandvars(os.environ.get('SM_INVENTORY_DATA', '$SM_CACHE_DIR/inventory/data'))
PICKS = os.path.join(track_equiv.REPO, 'data', 'picks.toml')
TABLE = os.path.join(track_equiv.REPO, 'data', 'music', 'track_equiv.toml')
KEEP_CODES = set()   # "<game>:<id>" of tracks no source names (none on 2026-12-29)


def table_titles():
    with open(TABLE, 'rb') as f:
        t = tomllib.load(f)
    out = {}
    for s in t.get('song', []):
        for k, title in zip(s['tracks'], s.get('titles', [''] * len(s['tracks']))):
            out[k] = title
    return out


def is_code(tid, title):
    return not title or '_' in title or title == tid or bool(re.fullmatch(r'[A-Z0-9]{2,4}', title))


class TrackEquiv(unittest.TestCase):
    def have_inventory(self):
        if not all(os.path.exists(os.path.join(DATA, g + '.json')) for g in track_equiv.GAMES):
            self.skipTest('no inventory at %s' % DATA)

    def test_up_to_date_and_named(self):
        self.have_inventory()
        tracks, stages = track_equiv.load(DATA)
        songs, _, _ = track_equiv.build(tracks)
        coded = []
        scope = track_equiv.picks_tracks(PICKS, stages)
        text = track_equiv.render(songs, tracks, scope, coded)
        with open(TABLE, encoding='utf-8') as f:
            self.assertEqual(f.read(), text, 'data/music/track_equiv.toml is out of date: run tools/inventory/track_equiv.py')
        self.assertEqual({'%s:%s' % (g, i) for g, i, _ in coded} - KEEP_CODES, set(), 'tracks left as codes')
        titles = table_titles()
        known = {(g, t.id) for g in track_equiv.TITLED for t in tracks[g]}
        bad = sorted('%s:%s' % (g, i) for g, i in set(scope) if (g, i) in known and '%s:%s' % (g, i) not in KEEP_CODES and
                     is_code(i, titles.get('%s:%s' % (g, i), '')))
        self.assertEqual(bad, [], 'picked or stage tracks the table names by a code (or not at all)')
        print('%d picked and stage tracks, every one titled' % len(set(scope) & known))

    def test_picks_titled_without_inventory(self):
        titles = table_titles()
        with open(PICKS, 'rb') as f:
            p = tomllib.load(f)
        bad = []
        for g in track_equiv.TITLED:
            src = p.get(g, {})
            ids = list(src.get('tracks', [])) + [r for refs in src.get('stage_tracks', {}).values() for r in refs if ':' not in r]
            bad += ['%s:%s' % (g, i) for i in ids if '%s:%s' % (g, i) not in KEEP_CODES and is_code(i, titles.get('%s:%s' % (g, i), ''))]
        self.assertEqual(bad, [], 'picks.toml tracks the shipped table names by a code (or not at all)')


if __name__ == '__main__':
    unittest.main(verbosity=2)
