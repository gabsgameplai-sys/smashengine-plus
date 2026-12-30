#!/usr/bin/env python3
"""Checks the MLG theme's committed files: theme.toml and pack.toml are valid TOML, every cue names a known event, the importer's
output names cover every file the pack and the theme name, and nothing in them is a personal path."""
import os
import sys
import tomllib

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mlg_import  # noqa: E402

EVENTS = set("""hit hit_small hit_medium hit_big hit_stun_small hit_stun_big swing_small swing_big jump dodge grabbed upsmash_high death
respawn ko_cheer match_intro go stray menu_accept menu_back css_pick quickscope crowd_long""".split())
d = os.path.join(ROOT, "data_night", "themes", "mlg")
pack = tomllib.load(open(os.path.join(d, "pack.toml"), "rb"))
theme = tomllib.load(open(os.path.join(d, "theme.toml"), "rb"))
made = {"media/sfx/%s.ogg" % n for _g, (_t, cl) in mlg_import.SFX.items() for n, _f in cl}
made |= {"media/music/%s.ogg" % n for n in mlg_import.MUSIC}
made |= {"media/img/hit_marker.png"}
names = list(pack["music"].values()) + list(pack["image"].values())
for c in pack["cue"]:
    assert c["on"] in EVENTS, c["on"]
    assert 0 <= c.get("chance", 1) <= 1 and c.get("cooldown", 0) >= 0
    names += c["files"]
names += theme["music"] + [theme["menu_music"]] + [s["file"] for s in theme["song"]]
bad = [n for n in names if n not in made]
assert not bad, "not produced by the importer: %s" % bad
for fn in ("theme.toml", "pack.toml"):
    assert "/Users/" not in open(os.path.join(d, fn)).read()
print("mlg pack: %d cues, %d files named: ok" % (len(pack["cue"]), len(names)))
