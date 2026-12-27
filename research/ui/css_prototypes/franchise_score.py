# (y here is the old "Nintendo relevance"; the order file's y is now nintendo_overlap.py's, the overlap with
# Nintendo's audience. x is still this script's, through gen_order.py.)
import os
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = "/tmp/smashengine/franchise"
os.makedirs(OUT, exist_ok=True)
os.chdir(OUT)
import math, subprocess, json
# franchise: (reach: est. lifetime game units in millions, or an equivalent for media-first franchises,
#             owner class, debut on Nintendo hw, share of entries on Nintendo hw 0..1, Smash status)
# owner: N = Nintendo-owned, C = co-owned / Nintendo-published second party, T = third party
# smash: V = vanilla Smash fighter, O = Smash-original, A = assist/spirit/costume cameo, - = none
F = {
 "Mario":            (900, "N", 1, 1.0, "V"), "Pokémon":        (1000,"C", 1, 0.95,"V"),
 "Zelda":            (150, "N", 1, 1.0, "V"), "Donkey Kong":    (70,  "N", 1, 1.0, "V"),
 "Yoshi":            (35,  "N", 1, 1.0, "V"), "Kirby":          (50,  "N", 1, 1.0, "V"),
 "Metroid":          (20,  "N", 1, 1.0, "V"), "Star Fox":       (15,  "N", 1, 1.0, "V"),
 "Fire Emblem":      (25,  "N", 1, 1.0, "V"), "EarthBound":     (2.5, "N", 1, 1.0, "V"),
 "F-Zero":           (5,   "N", 1, 1.0, "V"), "Ice Climber":    (2,   "N", 1, 1.0, "V"),
 "Game & Watch":     (43,  "N", 1, 1.0, "V"), "Kid Icarus":     (3,   "N", 1, 1.0, "V"),
 "Wario":            (25,  "N", 1, 1.0, "V"), "Pikmin":         (12,  "N", 1, 1.0, "V"),
 "Animal Crossing":  (90,  "N", 1, 1.0, "V"), "R.O.B.":         (3,   "N", 1, 1.0, "V"),
 "Wii Fit":          (43,  "N", 1, 1.0, "V"), "Punch-Out!!":    (6,   "N", 1, 1.0, "V"),
 "Xenoblade":        (10,  "N", 1, 1.0, "V"), "Duck Hunt":      (28,  "N", 1, 1.0, "V"),
 "Splatoon":         (40,  "N", 1, 1.0, "V"), "ARMS":           (2.7, "N", 1, 1.0, "V"),
 "Mii":              (100, "N", 1, 1.0, "V"), "Bayonetta":      (5,   "C", 0, 0.6, "V"),
 "Smash originals":  (80,  "N", 1, 1.0, "O"),
 "Metal Gear":       (60,  "T", 0, 0.1, "V"), "Sonic":          (230, "T", 0, 0.3, "V"),
 "Mega Man":         (40,  "T", 1, 0.5, "V"), "Pac-Man":        (150, "T", 0, 0.2, "V"),
 "Street Fighter":   (55,  "T", 0, 0.2, "V"), "Final Fantasy":  (200, "T", 1, 0.25,"V"),
 "Castlevania":      (30,  "T", 1, 0.35,"V"), "Persona":        (22,  "T", 0, 0.1, "V"),
 "Dragon Quest":     (90,  "T", 1, 0.45,"V"), "Banjo-Kazooie":  (12,  "T", 1, 0.5, "V"),
 "Fatal Fury":       (6,   "T", 0, 0.1, "V"), "Minecraft":      (350, "T", 0, 0.15,"V"),
 "Tekken":           (57,  "T", 0, 0.05,"V"), "Kingdom Hearts": (40,  "T", 0, 0.25,"V"),
 # mod-only franchises
 "Dragon Ball":      (300, "T", 1, 0.25,"-"), "Marvel":         (500, "T", 0, 0.1, "-"),
 "Digimon":          (40,  "T", 0, 0.1, "-"), "Demon Slayer":   (200, "T", 0, 0.2, "-"),
 "Halo":             (80,  "T", 0, 0.0, "-"), "Crash Bandicoot":(50,  "T", 0, 0.2, "-"),
 "Cuphead":          (8,   "T", 0, 0.3, "A"), "Devil May Cry":  (30,  "T", 0, 0.1, "-"),
 "The Witcher":      (75,  "T", 0, 0.1, "-"), "Bomberman":      (12,  "T", 1, 0.5, "A"),
 "Friday Night Funkin'": (30,"T", 0, 0.0, "-"), "Mortal Kombat": (80, "T", 0, 0.15,"-"),
 "Undertale":        (15,  "T", 0, 0.3, "A"), "Touhou":         (25,  "T", 0, 0.1, "-"),
 "Yakuza":           (30,  "T", 0, 0.0, "-"), "Tetris":         (520, "T", 0, 0.35,"-"),
 "Rayman":           (30,  "T", 0, 0.2, "A"), "Shovel Knight":  (5,   "T", 0, 0.3, "A"),
 "Shantae":          (3,   "T", 1, 0.4, "A"), "Klonoa":         (3,   "T", 0, 0.2, "-"),
 "Guilty Gear":      (5,   "T", 0, 0.1, "-"), "BlazBlue":       (3,   "T", 0, 0.1, "-"),
 "Ace Attorney":     (13,  "T", 1, 0.4, "A"), "Golden Sun":     (2.5, "N", 1, 1.0, "A"),
 "Balloon Fight":    (4,   "N", 1, 1.0, "A"), "Mach Rider":     (0.5, "N", 1, 1.0, "-"),
 "Sin & Punishment": (0.6, "C", 1, 1.0, "A"), "Joy Mech Fight": (0.2, "N", 1, 1.0, "A"),
 "Mischief Makers":  (0.5, "T", 1, 1.0, "-"), "Conker":         (2,   "T", 1, 0.5, "-"),
 "Goemon":           (6,   "T", 0, 0.5, "A"), "Ristar":         (0.5, "T", 0, 0.0, "-"),
 "Vectorman":        (1.5, "T", 0, 0.0, "-"), "KonoSuba":       (15,  "T", 0, 0.1, "-"),
 "Cyberpunk":        (35,  "T", 0, 0.0, "-"), "Dragon King":    (0.05,"T", 0, 0.0, "-"),
}
V = {"Mario":9,"Donkey Kong":3,"Zelda":6,"Metroid":4,"Yoshi":1,"Kirby":3,"Star Fox":3,"Pokémon":10,"EarthBound":2,
 "F-Zero":1,"Ice Climber":1,"Fire Emblem":8,"Game & Watch":1,"Kid Icarus":3,"Wario":1,"Metal Gear":1,"Sonic":1,
 "Pikmin":1,"Animal Crossing":2,"R.O.B.":1,"Mega Man":1,"Wii Fit":1,"Punch-Out!!":1,"Xenoblade":3,"Duck Hunt":1,
 "Street Fighter":2,"Final Fantasy":2,"Bayonetta":1,"Splatoon":1,"Castlevania":2,"Persona":1,"Dragon Quest":1,
 "Banjo-Kazooie":1,"Fatal Fury":1,"ARMS":1,"Minecraft":1,"Tekken":1,"Kingdom Hearts":1,"Pac-Man":1,"Mii":3}
M = {"agumon":"Digimon","patamon":"Digimon","akaza":"Demon Slayer","alph":"Pikmin","louie":"Pikmin","alucard":"Castlevania",
 "armstrong":"Metal Gear","big_boss":"Metal Gear","ashley":"Wario","balloon_fighter":"Balloon Fight","bandana_dee":"Kirby",
 "gooey":"Kirby","knuckle_joe":"Kirby","magolor":"Kirby","birdo":"Mario","dr_luigi":"Mario","dry_bowser":"Mario","geno":"Mario",
 "goomba":"Mario","kamek":"Mario","mad_piano":"Mario","metal_mario":"Mario","paper_mario":"Mario","petey_piranha":"Mario",
 "toad":"Mario","waluigi":"Mario","weegee":"Mario","black_knight":"Fire Emblem","lyn":"Fire Emblem","navarre":"Fire Emblem",
 "black_mage":"Final Fantasy","squall":"Final Fantasy","zack":"Final Fantasy","black_shadow":"F-Zero","blood_falcon":"F-Zero",
 "bluster_kong":"Donkey Kong","funky_kong":"Donkey Kong","lanky_kong":"Donkey Kong","bomberman":"Bomberman",
 "boyfriend":"Friday Night Funkin'","broly":"Dragon Ball","gogeta":"Dragon Ball","goku":"Dragon Ball","jiren":"Dragon Ball",
 "vegeta":"Dragon Ball","vegito":"Dragon Ball","chaos":"Sonic","knuckles":"Sonic","mecha_sonic":"Sonic","metal_sonic":"Sonic",
 "shadow":"Sonic","silver":"Sonic","super_sonic":"Sonic","tails":"Sonic","chun_li":"Street Fighter","evil_ryu":"Street Fighter",
 "conker":"Conker","crash":"Crash Bandicoot","cuphead":"Cuphead","dante":"Devil May Cry","dark_link":"Zelda","fierce_deity":"Zelda",
 "phantom_ganon":"Zelda","skull_kid":"Zelda","tingle":"Zelda","toon_zelda":"Zelda","young_zelda":"Zelda","dragon_king":"Dragon King",
 "ebisumaru":"Goemon","goemon":"Goemon","elizabeth":"Persona","yu_narukami":"Persona","fay":"Star Fox","krystal":"Star Fox",
 "peppy":"Star Fox","slippy":"Star Fox","geralt":"The Witcher","heracross":"Pokémon","latias_latios":"Pokémon","raichu":"Pokémon",
 "sceptile":"Pokémon","scizor":"Pokémon","shadow_mewtwo":"Pokémon","snivy":"Pokémon","zeraora":"Pokémon","blaziken":"Pokémon",
 "herobrine":"Minecraft","hong_meiling":"Touhou","ichiban_kasuga":"Yakuza","iron_man":"Marvel","spider_man":"Marvel",
 "isaac":"Golden Sun","kumatora":"EarthBound","masked_man":"EarthBound","ninten":"EarthBound","porky":"EarthBound",
 "klonoa":"Klonoa","mach_rider":"Mach Rider","marina":"Mischief Makers","master_chief":"Halo","mega_man_x":"Mega Man","zero":"Mega Man",
 "megumin":"KonoSuba","metal_face":"Xenoblade","nega_shantae":"Shantae","shantae":"Shantae","nu_13":"BlazBlue",
 "phoenix_wright":"Ace Attorney","primid":"Smash originals","rayman":"Rayman","rebecca":"Cyberpunk","ristar":"Ristar",
 "rock_howard":"Fatal Fury","saki":"Sin & Punishment","sans":"Undertale","shovel_knight":"Shovel Knight","sol_badguy":"Guilty Gear",
 "sub_zero":"Mortal Kombat","sukapon":"Joy Mech Fight","tetromino":"Tetris","vectorman":"Vectorman"}
EXTRA = {"Smash originals": 4, "Mario": 1}   # Sandbag, Red Alloy, 2 Wireframes; Giga Bowser
names = [l.split(".")[1].rstrip("]\n") for l in open(os.path.join(HERE, "..", "..", "mods_fighters_draft.toml")) if l.startswith("[fighter.")]
cnt = {k: [V.get(k, 0), 0] for k in F}
unk = []
for n in names:
    f = M.get(n)
    if f is None: unk.append(n); continue
    cnt[f][1] += 1
for k, v in EXTRA.items(): cnt[k][1] += v
def pop(r): return max(0.0, min(100.0, 100 * (math.log10(r) + 1) / 4))   # 0.1M -> 0, 1000M -> 100
def rel(o, debut, share, sm):
    s = {"N": 55, "C": 40, "T": 0}[o] + 15 * debut + 15 * share + {"V": 15, "O": 15, "A": 5, "-": 0}[sm]
    return min(100.0, s)
rows = []
for k, (r, o, d, sh, sm) in F.items():
    rows.append((k, pop(r), rel(o, d, sh, sm), cnt[k][0], cnt[k][1]))
rows.sort(key=lambda x: (-x[2], -x[1]))
tot_v = sum(r[3] for r in rows); tot_m = sum(r[4] for r in rows)
print("unmapped:", unk); print("vanilla", tot_v, "mod", tot_m, "total", tot_v + tot_m)
for k, p, y, a, b in rows: print(f"{k:22s} pop {p:5.1f}  nin {y:5.1f}  vanilla {a:2d}  mods {b:2d}")
json.dump(rows, open("rows.json", "w"), ensure_ascii=False)

# v2: spread the first-party cluster by Smash seniority (the game that first made it playable)
ERA = {k: 0 for k in F}
for k in ("Mario","Donkey Kong","Zelda","Metroid","Yoshi","Kirby","Star Fox","Pokémon","EarthBound","F-Zero"): ERA[k] = 16
for k in ("Ice Climber","Fire Emblem","Game & Watch"): ERA[k] = 13
for k in ("Kid Icarus","Wario","Metal Gear","Sonic","Pikmin","R.O.B.","Smash originals"): ERA[k] = 10
for k in ("Animal Crossing","Mega Man","Wii Fit","Punch-Out!!","Xenoblade","Duck Hunt","Street Fighter","Final Fantasy","Bayonetta","Pac-Man","Mii"): ERA[k] = 7
for k in ("Splatoon","Castlevania","Persona","Dragon Quest","Banjo-Kazooie","Fatal Fury","ARMS","Minecraft","Tekken","Kingdom Hearts"): ERA[k] = 5
for k, v in F.items():
    if v[4] == "A": ERA[k] = 3
def rel2(k, o, debut, share):
    return (({"N": 50, "C": 38, "T": 0}[o] + 12 * debut + 12 * share + ERA[k]) / 90) * 100
rows = [(k, pop(v[0]), rel2(k, v[1], v[2], v[3]), cnt[k][0], cnt[k][1]) for k, v in F.items()]
rows.sort(key=lambda x: (-x[2], -x[1]))
print("\n--- v2 ---")
for k, p, y, a, b in rows: print(f"{k:22s} pop {p:5.1f}  nin {y:5.1f}  vanilla {a:2d}  mods {b:2d}")
json.dump(rows, open("rows.json", "w"), ensure_ascii=False)
