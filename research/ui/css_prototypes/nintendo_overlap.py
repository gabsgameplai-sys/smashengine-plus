# nintendo_overlap.py — the character select's y axis: how much a series' audience overlaps with Nintendo's
# (FRONTEND §3.13). It replaces franchise_score.py's "Nintendo relevance" (ownership, Smash seniority) and the
# hand edits made on top of it: y now says "collabs with Nintendo and marketed to a similar audience".
#
#   python3 research/ui/css_prototypes/nintendo_overlap.py           rewrite y in data/css/roster_order.txt
#                                                                      (x, the order and the fighters untouched)
#                                                                      and write y_rescore.md beside this script
#   python3 research/ui/css_prototypes/nintendo_overlap.py --dry     print the table only
#   (old y is the file's before the run: rerun, old equals new; the first table, against the user's
#   hand-edited values, is the committed y_rescore.md)
#
# The rubric (points, summed, capped at 100):
#   owner      Nintendo owns the series (incl. HAL, Intelligent Systems, Camelot, Monolith IP)       45
#              Nintendo publishes it or co-owns it (Pokémon, Bayonetta 2/3, Sin & Punishment)        38
#              third party                                                                          0
#   platform   it debuted on Nintendo hardware                                                       5
#              share of its mainline entries on Nintendo hardware (0..1)                     x 18
#   smash      playable in an official Smash (or a Smash original)                                   8
#              an assist, spirit, Mii costume or other cameo only                                    3
#   collab     Nintendo-branded crossovers, Nintendo-published entries, co-developed games:
#              major (Mario & Sonic, Mario + Rabbids, Tetris on Game Boy / Tetris 99, Mario Kart
#              Arcade GP's Pac-Man, Nintendo publishing DQ IX / MUA3 / Banjo on N64 ...)              8
#              minor (a Nintendo-made content pack, amiibo of its own, a Nintendo-published spin-off) 4
#              Nintendo's own series count as major (they are the brand)
#   history    how long and how much it has been a fixture on Nintendo platforms: a pillar with
#              decades of entries (Mario, Zelda, Pokémon, Mega Man, Tetris) 4, a regular 2, a one-off or
#              newcomer 0 (ARMS, Duck Hunt, R.O.B.) -- it orders the Nintendo-owned series among themselves   0-4
#   audience   rated for everyone (E / E10+ / PEGI 3-7: Nintendo's core market)                     12
#              teen (T / PEGI 12)                                                                   6
#              mature (M / PEGI 16-18) or unrated mod-scene originals                               0
# Nintendo involvement dominates (owner + platform + collab reach 76) and the rating is at most 12, so an
# M-rated series Nintendo publishes (Bayonetta) stays far above a family series Nintendo never touched.
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ORDER = os.path.normpath(os.path.join(HERE, "..", "..", "..", "data", "css", "roster_order.txt"))
OUT_MD = os.path.join(HERE, "y_rescore.md")

OWNER = {"N": 45, "C": 38, "T": 0}
SMASH = {"V": 8, "O": 8, "A": 3, "-": 0}
COLLAB = {2: 8, 1: 4, 0: 0}
AUDIENCE = {"E": 12, "T": 6, "M": 0, "-": 0}

# series: (owner, debut on Nintendo hw, share of entries on Nintendo hw, smash, collab 0/1/2, audience, note)
S = {
 "Mario":            ("N", 1, 1.0,  "V", 2, "E", "Nintendo's mascot"),
 "Zelda":            ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Donkey Kong":      ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Kirby":            ("N", 1, 1.0,  "V", 2, "E", "Nintendo/HAL"),
 "Yoshi":            ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Mii":              ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Animal Crossing":  ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Smash originals":  ("N", 1, 1.0,  "O", 2, "E", "Smash's own"),
 "Game & Watch":     ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Wii Fit":          ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Splatoon":         ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Duck Hunt":        ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Wario":            ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Star Fox":         ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Pikmin":           ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Punch-Out!!":      ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "F-Zero":           ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Kid Icarus":       ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "R.O.B.":           ("N", 1, 1.0,  "V", 2, "E", "Nintendo hardware"),
 "ARMS":             ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Ice Climber":      ("N", 1, 1.0,  "V", 2, "E", "Nintendo-owned"),
 "Fire Emblem":      ("N", 1, 1.0,  "V", 2, "T", "Nintendo/Intelligent Systems, teen-rated"),
 "Metroid":          ("N", 1, 1.0,  "V", 2, "T", "Nintendo-owned, teen-rated"),
 "EarthBound":       ("N", 1, 1.0,  "V", 2, "T", "Nintendo-owned, teen-rated"),
 "Xenoblade":        ("N", 1, 1.0,  "V", 2, "T", "Nintendo/Monolith, teen-rated"),
 "Balloon Fight":    ("N", 1, 1.0,  "A", 2, "E", "Nintendo-owned, cameo only in Smash"),
 "Golden Sun":       ("N", 1, 1.0,  "A", 2, "E", "Nintendo/Camelot, assist only"),
 "Joy Mech Fight":   ("N", 1, 1.0,  "A", 2, "E", "Nintendo-owned, spirit only"),
 "Mach Rider":       ("N", 1, 1.0,  "A", 2, "E", "Nintendo-owned, cameo only"),
 "Pokémon":          ("C", 1, 0.95, "V", 2, "E", "co-owned (The Pokémon Company), Nintendo-only mainline"),
 "Sin & Punishment": ("C", 1, 1.0,  "A", 2, "T", "Nintendo-published Treasure series"),
 "Bayonetta":        ("C", 0, 0.7,  "V", 2, "M", "Nintendo publishes 2 and 3 (Switch exclusives); M-rated"),
 "Mischief Makers":  ("T", 1, 1.0,  "-", 2, "E", "N64-only, Nintendo published it in the West"),
 "Banjo-Kazooie":    ("T", 1, 0.4,  "V", 2, "E", "Rare; Nintendo published the N64 games"),
 "Mega Man":         ("T", 1, 0.6,  "V", 1, "E", "NES-born, mostly on Nintendo"),
 "Dragon Quest":     ("T", 1, 0.55, "V", 2, "T", "Famicom-born; Nintendo published DQ IX abroad"),
 "Sonic":            ("T", 0, 0.35, "V", 2, "E", "Mario & Sonic, Nintendo-exclusive Lost World, family audience"),
 "Pac-Man":          ("T", 0, 0.25, "V", 2, "E", "Mario Kart Arcade GP, Pac-Man VS by Miyamoto"),
 "Shovel Knight":    ("T", 1, 0.4,  "A", 2, "E", "launched on Wii U/3DS, own amiibo, assist"),
 "Tetris":           ("T", 0, 0.4,  "-", 2, "E", "Game Boy pack-in, Nintendo's Tetris DS and Tetris 99"),
 "Goemon":           ("T", 1, 0.6,  "A", 0, "E", "Famicom-born Konami series, Mii costume"),
 "Shantae":          ("T", 1, 0.6,  "A", 0, "E", "Game Boy Color-born, Mii costume"),
 "Bomberman":        ("T", 1, 0.5,  "A", 0, "E", "Famicom-born, assist"),
 "Rayman":           ("T", 0, 0.3,  "A", 2, "E", "Mario + Rabbids (its spin-off), spirit"),
 "Minecraft":        ("T", 0, 0.15, "V", 1, "E", "Steve in Smash, Mario mash-up pack"),
 "Final Fantasy":    ("T", 1, 0.3,  "V", 1, "T", "Famicom-born; Nintendo published Crystal Chronicles"),
 "Castlevania":      ("T", 1, 0.4,  "V", 0, "T", "NES-born Konami series"),
 "Kingdom Hearts":   ("T", 0, 0.25, "V", 0, "E", "Sora; handheld entries on Nintendo"),
 "Ace Attorney":     ("T", 1, 0.6,  "A", 0, "T", "Game Boy Advance/DS-born, assist"),
 "Cuphead":          ("T", 0, 0.3,  "A", 1, "E", "Mii costume, Nintendo-marketed Switch port"),
 "Undertale":        ("T", 0, 0.25, "A", 1, "E", "Sans Mii costume, Nindies showcase"),
 "Street Fighter":   ("T", 0, 0.25, "V", 0, "T", "SNES heyday, Ryu/Ken in Smash"),
 "Conker":           ("T", 1, 0.5,  "-", 1, "M", "Rare's N64 series; M-rated"),
 "Fatal Fury":       ("T", 0, 0.1,  "V", 0, "T", "Terry in Smash"),
 "Marvel":           ("T", 0, 0.15, "-", 2, "T", "Nintendo published Marvel Ultimate Alliance 3"),
 "Klonoa":           ("T", 0, 0.2,  "-", 0, "E", "family platformer, Wii remake"),
 "Digimon":          ("T", 0, 0.2,  "-", 0, "E", "family audience, DS entries"),
 "Crash Bandicoot":  ("T", 0, 0.2,  "-", 0, "E", "family platformer, PlayStation-born"),
 "Dragon Ball":      ("T", 1, 0.25, "-", 0, "T", "Famicom/SNES games"),
 "Tekken":           ("T", 0, 0.05, "V", 0, "T", "Kazuya in Smash, PlayStation fighter"),
 "Metal Gear":       ("T", 0, 0.15, "V", 1, "M", "Twin Snakes (Nintendo-published); M-rated"),
 "Vectorman":        ("T", 0, 0.0,  "-", 0, "E", "Sega Genesis only"),
 "Ristar":           ("T", 0, 0.0,  "-", 0, "E", "Sega Genesis only"),
 "Persona":          ("T", 0, 0.1,  "V", 0, "M", "Joker in Smash; M-rated"),
 "BlazBlue":         ("T", 0, 0.1,  "-", 0, "T", "anime fighter"),
 "Demon Slayer":     ("T", 0, 0.1,  "-", 0, "T", "anime licence"),
 "KonoSuba":         ("T", 0, 0.1,  "-", 0, "T", "anime licence"),
 "Touhou":           ("T", 0, 0.05, "-", 0, "T", "PC doujin series"),
 "Guilty Gear":      ("T", 0, 0.05, "-", 0, "T", "anime fighter"),
 "Friday Night Funkin'": ("T", 0, 0.0, "-", 0, "T", "web/PC rhythm game"),
 "Devil May Cry":    ("T", 0, 0.1,  "A", 0, "M", "Dante spirit; M-rated"),
 "Mortal Kombat":    ("T", 0, 0.15, "-", 0, "M", "M-rated"),
 "The Witcher":      ("T", 0, 0.1,  "-", 0, "M", "M-rated"),
 "Cyberpunk":        ("T", 0, 0.05, "-", 0, "M", "M-rated"),
 "Halo":             ("T", 0, 0.0,  "-", 0, "M", "Xbox's flagship; M-rated"),
 "Yakuza":           ("T", 0, 0.0,  "-", 0, "M", "M-rated"),
 "REX originals":    ("T", 0, 0.0,  "-", 0, "-", "a mod's own character"),
 "Dragon King":      ("T", 0, 0.0,  "-", 0, "-", "a fan game's character"),
}

# history on Nintendo platforms (the default: 2 for Nintendo-owned or -published series, 0 for the rest)
HISTORY = {
    "Mario": 4, "Zelda": 4, "Donkey Kong": 4, "Kirby": 4, "Pokémon": 4, "Metroid": 4, "Yoshi": 4, "Star Fox": 4,
    "Fire Emblem": 4, "Wario": 4, "Mii": 4,
    "ARMS": 0, "Duck Hunt": 0, "Wii Fit": 0, "R.O.B.": 0, "Joy Mech Fight": 0, "Mach Rider": 0, "Balloon Fight": 0,
    "Ice Climber": 0, "Sin & Punishment": 0, "Smash originals": 2,
    "Mega Man": 4, "Tetris": 4, "Sonic": 2, "Pac-Man": 2, "Dragon Quest": 2, "Banjo-Kazooie": 2, "Bomberman": 2,
    "Castlevania": 2, "Final Fantasy": 2, "Street Fighter": 2, "Shantae": 2, "Goemon": 2, "Minecraft": 2,
    "Ace Attorney": 2, "Shovel Knight": 2,
}

def hist(k):
    return HISTORY.get(k, 2 if S[k][0] in "NC" else 0)

def score(k):
    o, debut, share, sm, co, aud, _ = S[k]
    return min(100.0, OWNER[o] + 5 * debut + 18 * share + SMASH[sm] + COLLAB[co] + AUDIENCE[aud] + hist(k))

LINE = re.compile(r"^(?P<name>[^#(:][^(:]*?)\s*\((?P<x>[0-9.]+),\s*(?P<y>[0-9.]+)\):(?P<ids>.*)$")

def main():
    dry = "--dry" in sys.argv
    lines = open(ORDER, encoding="utf-8").read().split("\n")
    rows, out = [], []
    for l in lines:
        m = LINE.match(l)
        if not m:
            out.append(l)
            continue
        name = m["name"]
        if name not in S: sys.exit(f"nintendo_overlap.py: no rubric entry for {name!r}")
        old, new = float(m["y"]), round(score(name), 1)
        rows.append((name, old, new, S[name]))
        out.append(f"{name} ({m['x']}, {new:.1f}):{m['ids']}")
    rows.sort(key=lambda r: (-r[2], r[0]))
    md = ["# y rescored: overlap with Nintendo's audience",
          "",
          "Generated by `nintendo_overlap.py` (the rubric is at its top) from `data/css/roster_order.txt`, which it",
          "rewrote with these y values; x (popularity) is unchanged. y >= 50 is the Nintendo block. To override a",
          "series, change its entry in the script's table (or its y in the order file by hand) and say why.",
          "",
          "Rubric: owner (Nintendo 45, Nintendo-published/co-owned 38) + debut on Nintendo hardware 5 + share of",
          "entries on Nintendo hardware x 18 + Smash (playable 8, cameo 3) + Nintendo collab (major 8, minor 4) +",
          "audience (E 12, T 6, M 0) + history on Nintendo platforms (0, 2, 4).",
          "",
          "| Franchise | old y | new y | change | owner / debut / share / Smash / collab / rating / history | reason |",
          "|---|---:|---:|---:|---|---|"]
    for name, old, new, (o, d, sh, sm, co, aud, note) in rows:
        md.append(f"| {name} | {old:.1f} | {new:.1f} | {new - old:+.1f} | {o} / {d} / {sh:.2f} / {sm} / {co} / {aud} / {hist(name)} | {note} |")
    text = "\n".join(md) + "\n"
    print(text)
    if dry: return
    open(ORDER, "w", encoding="utf-8").write("\n".join(out))
    open(OUT_MD, "w", encoding="utf-8").write(text)

if __name__ == "__main__":
    main()
