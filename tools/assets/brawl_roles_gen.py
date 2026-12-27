#!/usr/bin/env python3
"""Bootstrap Brawl's stage role files (data/assets/brawl/st_*.roles) from the stage modules' code (research/assets.md, "Brawl").

    tools/assets/brawl_roles_gen.py [BRAWL_FILES] [--force]

BRAWL_FILES is the user's own extracted game folder's files/ (default: $BRAWL_ISO/DATA/files). For every stage module
(module/st_<name>.rel) it lists the grounds the module's createObj builds by number: each `grXxx::create(model data
index, "<node>", "<task name>")` call (tools/assets/brawl_rel_scan.py finds them), and writes one `ground` line per call
with a first guess at the category from the task / node name (evidence `inferred`; hand-checked against the browser
afterwards). A file that exists is left alone unless --force: the role files are then edited by hand (roles checked in the
browser, notes), so this is a starting point, not a regenerator. What the lines hold: model indices, node names and task
names (names the game's code uses), the module's text offset of each call. No code, no game data.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import brawl_rel_scan  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "data", "assets", "brawl")

# module -> (display name, the stage files it runs: stage/melee/STG<stem>.PAC)
STAGES = {
    "st_battle": ("Battlefield", "BATTLEFIELD"),
    "st_config": ("Controls test stage", "CONFIGTEST"),
    "st_crayon": ("Yoshi's Island", "CRAYON"),
    "st_croll": ("Credits roll", "CHARAROLL"),
    "st_dolpic": ("Delfino Plaza", "DOLPIC"),
    "st_donkey": ("75 m", "DONKEY"),
    "st_dxbigblue": ("Big Blue", "DXBIGBLUE"),
    "st_dxcorneria": ("Corneria", "DXCORNERIA"),
    "st_dxgarden": ("Jungle Japes", "DXGARDEN"),
    "st_dxgreens": ("Green Greens", "DXGREENS"),
    "st_dxonett": ("Onett", "DXONETT,DXONETT_en"),
    "st_dxpstadium": ("Pokemon Stadium", "DXPSTADIUM_en"),
    "st_dxrcruise": ("Rainbow Cruise", "DXRCRUISE"),
    "st_dxshrine": ("Temple", "DXSHRINE"),
    "st_dxyorster": ("Yoshi's Island (Melee)", "DXYORSTER"),
    "st_dxzebes": ("Brinstar", "DXZEBES"),
    "st_earth": ("Distant Planet", "EARTH"),
    "st_emblem": ("Castle Siege", "EMBLEM,EMBLEM_00,EMBLEM_01,EMBLEM_02"),
    "st_famicom": ("Mario Bros.", "FAMICOM"),
    "st_final": ("Final Destination", "FINAL"),
    "st_fzero": ("Port Town Aero Dive", "FZERO"),
    "st_greenhill": ("Green Hill Zone", "GREENHILL"),
    "st_gw": ("Flat Zone 2", "GW,GW_en"),
    "st_halberd": ("Halberd", "HALBERD"),
    "st_heal": ("All-Star rest area", "HEAL"),
    "st_homerun": ("Home-Run Contest", "HOMERUN,HOMERUN_en"),
    "st_ice": ("Summit", "ICE"),
    "st_jungle": ("Rumble Falls", "JUNGLE"),
    "st_kart": ("Mario Circuit", "KART"),
    "st_madein": ("WarioWare, Inc.", "MADEIN_en"),
    "st_mansion": ("Luigi's Mansion", "MANSION"),
    "st_mariopast": ("Mushroomy Kingdom", "MARIOPAST_00,MARIOPAST_01"),
    "st_metalgear": ("Shadow Moses Island", "METALGEAR_00,METALGEAR_01,METALGEAR_02"),
    "st_newpork": ("New Pork City", "NEWPORK_en"),
    "st_norfair": ("Norfair", "NORFAIR"),
    "st_oldin": ("Bridge of Eldin", "OLDIN"),
    "st_orpheon": ("Frigate Orpheon", "ORPHEON"),
    "st_otrain": ("Online practice stage", "ONLINETRAINING"),
    "st_palutena": ("Skyworld", "PALUTENA"),
    "st_pictchat": ("PictoChat", "PICTCHAT_en"),
    "st_pirates": ("Pirate Ship", "PIRATES"),
    "st_plankton": ("Hanenbow", "PLANKTON"),
    "st_stadium": ("Pokemon Stadium 2", "STADIUM_en"),
    "st_stageedit": ("Stage Builder", "EDIT_0,EDIT_1,EDIT_2"),
    "st_starfox": ("Lylat Cruise", "STARFOX_GDIFF,STARFOX_ASTEROID,STARFOX_BATTLESHIP,STARFOX_CORNERIA,STARFOX_SPACE"),
    "st_tbreak": ("Target Smash!!", "TARGETLV1,TARGETLV2,TARGETLv3,TARGETLv4,TARGETLv5"),
    "st_tengan": ("Spear Pillar", "TENGAN_1,TENGAN_2,TENGAN_3"),
    "st_village": ("Smashville", "VILLAGE_00_en,VILLAGE_01_en,VILLAGE_02_en,VILLAGE_03_en,VILLAGE_04_en"),
}

# A first guess from the names (Japanese words the stage code uses in its names: ashiba / asiba / yuka "foothold, floor",
# chikei "terrain", enkei "distant view", kumo "cloud", suimen "water surface", kowareyuka "breakable floor"). Order matters.
GUESS = [
    (r"warning|caution", "prop", "hazard warning sign"),
    (r"attack|^dmg|hit$|hit[A-Z]|nodeindex", "hazard", "hazard (hit area)"),
    (r"sky|cloud|kumo(?!yuka)|sun|moon|star(?!t)|aurora|enkei|dome|seasky", "backdrop", "background"),
    (r"mainbg|chikei|terrain|ground|base$|^base|stage$|main$", "geometry", "main stage"),
    (r"ashiba|asiba|yuka|lift|floor|elevator|step|block|seasaw|carpet", "platform", "platform"),
    (r"water|suimen|sea$|magma|acid|wave", "hazard", "water / lava"),
    (r"rain|snow|eff", "effect", "weather effect"),
    (r"bg$", "backdrop", "background"),
]


def guess(task, node):
    for pat, cat, what in GUESS:
        if re.search(pat, task, re.I) or (node and re.search(pat, node, re.I) and cat in ("platform", "backdrop")):
            return cat, what
    return "unknown", ""


def grounds(rel):
    """The module's create calls: [(index, node, task, text offset)]."""
    _, calls = brawl_rel_scan.scan(rel)
    out = []
    for pc, _tgt, args in calls:
        if not args or not re.fullmatch(r"\d+", args[0]):
            continue
        idx = int(args[0])
        if idx > 255:
            continue
        s = [a[1:-1] for a in args[1:3] if a.startswith('"')]
        if len(args) >= 3 and args[1].startswith('"') and args[2].startswith('"'):
            node, task = args[1][1:-1], args[2][1:-1]
        elif len(args) >= 2 and args[1].startswith('"') and (len(args) < 3 or not args[2].startswith('"')):
            node, task = "", args[1][1:-1]
        else:
            continue
        if not task or task.startswith(("Position", "hasigo", "PokeTrainer", "Pokemon")) or not s:
            continue
        out.append((idx, node, task, pc))
    return out


def main():
    files = next((a for a in sys.argv[1:] if not a.startswith("--")), None)
    if not files:
        iso = os.environ.get("BRAWL_ISO", os.path.expandvars("$SM_CACHE_DIR/brawl_extract"))
        files = os.path.join(iso, "DATA", "files")
    force = "--force" in sys.argv
    os.makedirs(OUT, exist_ok=True)
    for mod, (name, pacs) in sorted(STAGES.items()):
        path = os.path.join(OUT, mod + ".roles")
        if os.path.exists(path) and not force:
            continue
        rel = os.path.join(files, "module", mod + ".rel")
        lines = ["# %s (module/%s.rel): the grounds its createObj builds, by model data index (stage ARC child 2.<index>)." % (name, mod),
                 "# Generated by tools/assets/brawl_roles_gen.py, then checked by hand; the format is in research/assets.md.",
                 "stage %s | %s | %s" % (mod, name, pacs)]
        seen = {}
        if os.path.exists(rel):
            for idx, node, task, pc in grounds(rel):
                key = (idx, node, task)
                if key in seen:
                    seen[key][1] += 1
                    continue
                seen[key] = [pc, 1]
            for (idx, node, task), (pc, n) in seen.items():
                cat, what = guess(task, node)
                note = "created %d times" % n if n > 1 else ""
                lines.append("ground %d | %s | %s | %s | %s | inferred | %s.rel text+%x | %s" % (idx, node, task, cat, what, mod, pc, note))
        with open(path, "w") as f:
            f.write("\n".join(lines).rstrip() + "\n")
        print("wrote", os.path.relpath(path, ROOT))


if __name__ == "__main__":
    main()
