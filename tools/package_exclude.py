#!/usr/bin/env python3
"""package_exclude.py — the data/ paths a packaged build leaves out (tools/windows/build.sh, tools/linux/build.sh).

They stay in the repo (developer builds and the tests use them); the shipped game never reaches them
because nothing in the shipped game reaches them:

  - the unlisted themes (theme.toml `unlisted = true`: only `--theme NAME` opens them), whole folders;
  - the CSS background presets no shipped theme reaches (data/css/bg/*.bgp): a listed theme's
    `background = "<backdrop>@<preset>"` names one, and a backdrop's own preset comes from the table in
    engine/frontend/app/css/cssview.c (kThemeBg); 10_flame_tunnel is the fallback and always ships;
  - the developer files nothing in the app loads: the controller art's SVG sources, the tools' inputs
    and the studio's saved settings (DEV_FILES), and the test fixtures (data/rhythm/*_test.toml).

Prints one path per line, relative to the repo root (a folder ends in "/"). --root DIR: another checkout.
"""
import argparse
import os
import re
import sys
import tomllib

DEV_FILES = [
    "data/art/src/",                    # gc_controller.svg, switch_joycon.svg: compiled into ctrl_art.h
    "data/series.toml",                 # tools/art/series_symbols.py's
    "data_night/victory/voice/lines.toml",   # tools/voice/render_voice.py's (the night pack's folder)
    "data/victory/victory_studio.toml", # the victory studio's saved settings (a developer build's tool)
    "data/specials_corrections.toml",   # tools/specials.py's
    "data/rhythm/contest_test.toml",    # test fixtures (tools/test_app_rhythm_audio.py, app_chartfight)
    "data/rhythm/fight_test.toml",
]
FALLBACK_PRESET = "10_flame_tunnel"


def backdrop_presets(root):
    """kThemeBg's pairs: a theme's backdrop name -> the data/css/bg preset that colours it"""
    path = os.path.join(root, "engine/frontend/app/css/cssview.c")
    src = open(path, encoding="utf-8").read()
    m = re.search(r"kThemeBg\[\]\[2\]\s*=\s*\{(.*?)\};", src, re.S)
    if not m:
        sys.exit("package_exclude.py: kThemeBg not found in %s" % path)
    return dict(re.findall(r'\{\s*"([^"]+)"\s*,\s*"([^"]+)"\s*\}', m.group(1)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    root = ap.parse_args().root
    out = []
    table = backdrop_presets(root)
    reached = {FALLBACK_PRESET}
    # (the night pack's themes too: its presets stay in data/css/bg, shared by both, a few KB each)
    for top in ("data", "data_night"):
        tdir = os.path.join(root, top, "themes")
        for name in sorted(os.listdir(tdir)) if os.path.isdir(tdir) else []:
            f = os.path.join(tdir, name, "theme.toml")
            if not os.path.isfile(f):
                continue
            with open(f, "rb") as fp:
                t = tomllib.load(fp)
            if t.get("unlisted") is True:
                out.append("%s/themes/%s/" % (top, name))
                continue
            bg = t.get("background")
            if isinstance(bg, str):
                back, _, look = bg.partition("@")
                if look:
                    reached.add(look)
                if back in table:
                    reached.add(table[back])
    bdir = os.path.join(root, "data/css/bg")
    for f in sorted(os.listdir(bdir)):
        if f.endswith(".bgp") and f[:-4] not in reached:
            out.append("data/css/bg/" + f)
    out += [p for p in DEV_FILES if os.path.exists(os.path.join(root, p))]
    print("\n".join(out))


if __name__ == "__main__":
    main()
