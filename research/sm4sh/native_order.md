# Smash 4 natives: census, binding order and wave plan (S4-2, 2026-11-14)

Offline census of the MSC bytecode of Smash 4 (Wii U 1.1.7, the user's own extracted `.mscsb` files: 65 fighter files, 228 weapon
files). Tools: `tools/sm4sh_native_census.py` (the census), `tools/sm4sh_native_report.py` (this file and
`research/sm4sh/natives.toml`). Claims `sm4sh.natives.census`, `sm4sh.natives.names` (tier 4). No sim change.

## 1. Method and what the numbers mean

- A native is `sys N` plus a selector: the first argument when it is a pushed constant (`tools/sm4sh_msc_survey.py`'s rule),
  else the pair `(N, var)`. 30 of the 914 pairs are `var`: their selector is computed, so only a systrace says which methods hide there.
- A fighter's **specials need** is the set of natives in the scripts reachable from its own status table entries at status 0x152 and
  up (SpecialN and the chain after it), following every pushed script offset except the status-table registrations, plus every
  script of its weapon files (so the weapon library's natives count for every fighter with a weapon). Natives only the common
  status library calls are not part of any fighter's need: the engine runs those statuses as hand-ported C. The **other own**
  need is what the remaining own scripts call (status overrides below 0x152, the Final Smash's, helpers): not counted in the order.
- Not a specials need by construction: Final Smashes (own scripts below 0x152 in the table, e.g. 0x14D) are outside the owner's scope
  and sit in `other own`. The cost: a few helper natives the specials chain reaches may also be used only by the Final Smash.
- State comes from the bindings file: `verified` = a case in `sys_fighter` / `sys_weapon` / `sys_runtime` (bound from Fox's Cemu
  systrace); `guessed` = a case in `sm4sh_msc_sys_approx` (call sites only); `unbound` = neither. Some verified ones are stubs
  (they return a constant; marked `behaviour = "stub"` in natives.toml).
- Scope of the order: 55 playable fighters. Left out: the three Mii classes (later, per the owner), the four Final Smash forms
  (koopag, littlemacg, lucariom, warioman) and the three Mii enemies.

## 2. Where the engine stands

| | pairs |
|---|---|
| distinct natives in the cast (survey) | 914 (common library 637, fighters' own 500, weapons 299) |
| bound and traced (`verified`) | 147 (of which 32 are the runtime ids 0..7, bound by id) |
| bound from call sites only (`guessed`) | 13 |
| unbound | 754 |
| reached by some playable fighter's specials chain or weapons | 602 (verified 124, guessed 13, unbound 465) |

The engine binds 115 non-runtime selectors as verified. Fox's specials chain and weapons reach 103 of them (the 38 of claim
`sm4sh.msc.sys` are the closure of the two traced specials and the blaster bullet; this census cannot tell whether a Fox trace
exercises each of the others). Fox's remaining 40 unverified natives are what his Up B, Side B, Illusion and Fire Fox chains and
weapons add, and 29 of the top 40 of section 4 are among them: Fox is the first vehicle to verify the top of that list.

## 3. The shared core

Natives called by at least 90% of the 55 fighters (61 natives): 49 verified, 1 guessed, 11 unbound. These are what every fighter's
specials need before anything fighter-specific; the unverified ones come first (section 4).

Fighters needing a native (specials chain + weapons): 50-55 fighters: 61 natives, 25-49 fighters: 60 natives, 10-24 fighters: 65 natives, 5-9 fighters: 81 natives, 2-4 fighters: 169 natives, 1 fighters: 166 natives.

## 4. The next 40 natives to bind, by fighters needing them

Unverified natives only (guessed or unbound), most fighters first; ties by id. `fx` = Fox calls it (so Fox's remaining specials can
verify it on the systrace). Names only where the repo supports them.

| # | native | module | meaning | state | fighters | fx |
|---|---|---|---|---|---|---|
| 1 | 0A:var | math | unknown | unbound | 55 | y |
| 2 | 16:var | WorkModule | unknown | unbound | 55 | y |
| 3 | 18:C | StatusModule | unknown | unbound | 55 | y |
| 4 | 1A:F | GroundModule | unknown | unbound | 55 | y |
| 5 | 21:80 | the object's own natives | unknown | unbound | 55 | y |
| 6 | 2A:2 | unknown | unknown | unbound | 55 | y |
| 7 | 3E:1A | unknown | unknown | unbound | 55 | y |
| 8 | 3E:22 | unknown | unknown | unbound | 55 | y |
| 9 | 12:var | MotionModule | unknown | unbound | 54 | y |
| 10 | 14:271C | PostureModule | set facing from the stick | guessed | 54 | y |
| 11 | 21:25 | the object's own natives | unknown | unbound | 53 | y |
| 12 | 21:26 | the object's own natives | unknown | unbound | 51 | y |
| 13 | 09:0 | unknown | unknown | unbound | 49 | y |
| 14 | 11:2 | KineticModule | unknown | unbound | 48 | y |
| 15 | 12:26 | MotionModule | unknown | unbound | 48 | y |
| 16 | 12:2B | MotionModule | unknown | unbound | 48 | y |
| 17 | 12:38 | MotionModule | unknown | unbound | 48 | y |
| 18 | 1A:D | GroundModule | unknown | unbound | 48 | y |
| 19 | 21:19 | the object's own natives | unknown | unbound | 48 | y |
| 20 | 29:2710 | unknown | unknown | unbound | 48 | y |
| 21 | 10:var | KineticModule | unknown | unbound | 45 | y |
| 22 | 20:2710 | ArticleModule | generate article | guessed | 41 | y |
| 23 | 20:2712 | ArticleModule | unknown | unbound | 39 | y |
| 24 | 12:4 | MotionModule | set rate | guessed | 36 | y |
| 25 | 21:3E8 | the object's own natives | unknown | unbound | 36 | y |
| 26 | 0E:2710 | ControlModule | button pressed this frame | guessed | 32 | y |
| 27 | 2D:2710 | unknown | unknown | unbound | 31 | y |
| 28 | 21:3E9 | the object's own natives | unknown | unbound | 27 |  |
| 29 | 11:A | KineticModule | energy speed x | guessed | 25 | y |
| 30 | 11:B | KineticModule | energy speed y | guessed | 25 |  |
| 31 | 21:3EA | the object's own natives | unknown | unbound | 25 | y |
| 32 | 1C:var | effects | unknown | unbound | 24 |  |
| 33 | 10:15 | KineticModule | set energy limit | guessed | 23 |  |
| 34 | 15:1 | PostureModule | unknown | unbound | 22 |  |
| 35 | 15:2 | PostureModule | unknown | unbound | 22 |  |
| 36 | 15:3 | PostureModule | unknown | unbound | 21 |  |
| 37 | 1E:2710 | unknown | unknown | unbound | 21 |  |
| 38 | 10:3 | KineticModule | unknown | unbound | 20 |  |
| 39 | 14:var | PostureModule | unknown | unbound | 19 |  |
| 40 | 21:3EC | the object's own natives | unknown | unbound | 19 |  |

- Binding the top 40 unverified natives leaves 0 of 55 fighters with nothing unverified; their mean remaining count is 28.2.
- Binding the top 100 unverified natives leaves 2 of 55 fighters with nothing unverified; their mean remaining count is 16.1.
- Binding the top 200 unverified natives leaves 2 of 55 fighters with nothing unverified; their mean remaining count is 7.8.

## 5. Greedy order of fighters

Start: the verified set plus the shared core of section 3 (task zero of section 7 binds it first, so `new` is what a fighter adds beyond it). Each step takes the fighter whose specials need adds the fewest natives not yet bound (ties by name),
then counts them as bound. `new` = natives the fighter adds (g guessed, u unbound among them); `cum` = natives bound after it;
`unq` = natives only this fighter needs; `scr` = scripts in its specials chain; `wp` = weapon files; `ovr` = own status overrides below
0x152 (normals-side risk); flags: C plan-convoluted, D data-flagged (own natives or status counts), V verified movement today.

| # | fighter | new | g/u | cum | need | unq | scr | wp | ovr | var | flags |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | purin | +4 | 1/3 | 149 | 67 | 0 | 97 | 0 | 0 | 14 | - |
| 2 | lucina | +9 | 1/8 | 158 | 77 | 0 | 122 | 0 | 2 | 7 | - |
| 3 | marth | +0 | 0/0 | 158 | 77 | 0 | 122 | 0 | 1 | 7 | - |
| 4 | roy | +9 | 1/8 | 167 | 89 | 0 | 148 | 0 | 1 | 9 | - |
| 5 | peach | +10 | 0/10 | 177 | 82 | 1 | 116 | 0 | 5 | 8 | - |
| 6 | littlemac | +12 | 4/8 | 189 | 91 | 0 | 125 | 0 | 1 | 26 | C |
| 7 | mariod | +11 | 0/11 | 200 | 121 | 0 | 77 | 2 | 2 | 17 | - |
| 8 | lucario | +5 | 0/5 | 205 | 119 | 0 | 136 | 2 | 4 | 7 | - |
| 9 | mario | +10 | 1/9 | 215 | 135 | 1 | 90 | 4 | 1 | 21 | V |
| 10 | metaknight | +8 | 0/8 | 223 | 97 | 1 | 129 | 0 | 17 | 53 | - |
| 11 | pitb | +7 | 0/7 | 230 | 133 | 0 | 126 | 1 | 0 | 34 | - |
| 12 | fox | +9 | 0/9 | 239 | 155 | 0 | 141 | 4 | 11 | 43 | V |
| 13 | falco | +4 | 0/4 | 243 | 153 | 1 | 125 | 4 | 11 | 34 | - |
| 14 | mewtwo | +8 | 0/8 | 251 | 138 | 0 | 122 | 5 | 3 | 15 | - |
| 15 | diddy | +9 | 0/9 | 260 | 129 | 0 | 196 | 4 | 2 | 18 | - |
| 16 | yoshi | +7 | 0/7 | 267 | 128 | 0 | 134 | 4 | 11 | 15 | - |
| 17 | gamewatch | +7 | 0/7 | 274 | 134 | 0 | 238 | 2 | 14 | 26 | - |
| 18 | sonic | +7 | 0/7 | 281 | 140 | 1 | 178 | 2 | 12 | 13 | - |
| 19 | lizardon | +8 | 0/8 | 289 | 145 | 1 | 123 | 6 | 3 | 32 | - |
| 20 | wario | +7 | 0/7 | 296 | 123 | 3 | 211 | 1 | 4 | 6 | - |
| 21 | palutena | +10 | 0/10 | 306 | 155 | 1 | 172 | 7 | 19 | 35 | C |
| 22 | ike | +9 | 0/9 | 315 | 138 | 1 | 231 | 1 | 2 | 20 | - |
| 23 | zelda | +7 | 0/7 | 322 | 142 | 1 | 109 | 4 | 0 | 16 | - |
| 24 | ness | +8 | 0/8 | 330 | 129 | 0 | 139 | 5 | 12 | 18 | - |
| 25 | luigi | +7 | 0/7 | 337 | 146 | 3 | 160 | 2 | 1 | 23 | - |
| 26 | dedede | +8 | 0/8 | 345 | 166 | 0 | 276 | 6 | 2 | 18 | - |
| 27 | lucas | +8 | 0/8 | 353 | 148 | 0 | 139 | 6 | 16 | 18 | - |
| 28 | reflet | +8 | 0/8 | 361 | 144 | 3 | 140 | 4 | 21 | 27 | C |
| 29 | pit | +9 | 0/9 | 370 | 157 | 1 | 134 | 5 | 1 | 35 | - |
| 30 | wiifit | +8 | 1/7 | 378 | 141 | 3 | 129 | 2 | 8 | 45 | C |
| 31 | koopa | +9 | 0/9 | 387 | 151 | 1 | 151 | 1 | 1 | 34 | - |
| 32 | ganon | +6 | 0/6 | 393 | 148 | 3 | 232 | 1 | 0 | 13 | - |
| 33 | samus | +8 | 0/8 | 401 | 175 | 1 | 195 | 10 | 14 | 19 | - |
| 34 | cloud | +8 | 0/8 | 409 | 150 | 7 | 158 | 1 | 0 | 44 | C |
| 35 | ryu | +8 | 0/8 | 417 | 132 | 5 | 176 | 3 | 12 | 63 | C |
| 36 | captain | +9 | 0/9 | 426 | 142 | 1 | 161 | 1 | 0 | 18 | - |
| 37 | shulk | +2 | 0/2 | 428 | 138 | 1 | 130 | 2 | 2 | 30 | C |
| 38 | kamui | +3 | 0/3 | 431 | 155 | 1 | 184 | 1 | 15 | 56 | C |
| 39 | pikachu | +7 | 2/5 | 438 | 153 | 2 | 143 | 5 | 0 | 23 | - |
| 40 | sheik | +9 | 0/9 | 447 | 152 | 3 | 137 | 2 | 2 | 18 | - |
| 41 | gekkouga | +10 | 1/9 | 457 | 176 | 5 | 189 | 3 | 14 | 73 | - |
| 42 | pikmin | +10 | 0/10 | 467 | 150 | 8 | 103 | 2 | 5 | 11 | C |
| 43 | duckhunt | +10 | 0/10 | 477 | 169 | 7 | 134 | 11 | 5 | 13 | C |
| 44 | rockman | +10 | 0/10 | 487 | 180 | 2 | 162 | 12 | 38 | 16 | C |
| 45 | robot | +7 | 0/7 | 494 | 162 | 5 | 205 | 7 | 5 | 29 | C |
| 46 | bayonetta | +11 | 0/11 | 505 | 168 | 11 | 194 | 6 | 35 | 62 | CV |
| 47 | donkey | +11 | 0/11 | 516 | 169 | 7 | 231 | 1 | 5 | 34 | - |
| 48 | szerosuit | +11 | 0/11 | 527 | 171 | 11 | 154 | 5 | 12 | 38 | D |
| 49 | link | +12 | 0/12 | 539 | 174 | 0 | 154 | 5 | 18 | 21 | - |
| 50 | toonlink | +0 | 0/0 | 539 | 173 | 0 | 154 | 5 | 18 | 21 | - |
| 51 | pacman | +12 | 0/12 | 551 | 189 | 8 | 140 | 5 | 22 | 70 | C |
| 52 | koopajr | +10 | 0/10 | 561 | 174 | 10 | 159 | 4 | 23 | 15 | D |
| 53 | rosetta | +14 | 0/14 | 575 | 184 | 11 | 94 | 6 | 6 | 23 | C |
| 54 | murabito | +15 | 0/15 | 590 | 216 | 12 | 270 | 15 | 25 | 44 | C |
| 55 | kirby | +21 | 0/21 | 611 | 263 | 21 | 1674 | 8 | 10 | 256 | D |

Reading it: most fighters add 2-15 natives each; the tail (murabito +15, kirby +21) is
fighter-specific machinery (murabito: 15 weapon files; kirby: 240 own status ids).

## 6. Per fighter: the natives it adds in the order, and what is still unverified

`+` lists are the natives the fighter adds when it comes up in section 5's order (the ones its agent binds and verifies);
`still` is how many unverified natives its specials need in all (the rest are bound by earlier fighters). The full per-native
fighter lists are in natives.toml (`fighter_list`).

- **purin** (-): +4, still 15 unverified: 10:7 12:4* 21:3E8 29:2710
- **lucina** (-): +9, still 23 unverified: 0E:2710* 0E:271B 13:B 21:8C 21:8D 24:var 40:B 40:D 42:7
- **marth** (-): +0, still 23 unverified: none
- **roy** (-): +9, still 28 unverified: 10:15* 1E:2717 1E:2718 24:9 29:2712 2E:0 2E:271A 2E:271C 2F:0
- **peach** (-): +10, still 25 unverified: 09:0 0D:2718 0E:10 0E:271D 16:1C 20:2712 20:2715 21:1C 21:24 23:2711
- **littlemac** (C): +12, still 29 unverified: 10:var 10:3 10:18* 10:2711 11:A* 11:B* 18:2711* 1C:20 21:17 21:78 2D:2710 3E:18
- **mariod** (-): +11, still 33 unverified: 11:2 12:26 12:2B 12:38 1A:D 1C:2D 20:2719 21:19 21:3E9 21:3EA 21:3EB
- **lucario** (-): +5, still 32 unverified: 12:B 1C:1 20:2713 21:75 2E:2730
- **mario** (-): +10, still 45 unverified: 0E:271F 14:var 1C:2726 1C:2727 1E:2710 20:0 20:2710* 27:var 2B:7 2E:2726
- **metaknight** (-): +8, still 37 unverified: 13:9 1C:var 1C:0 20:var 20:2714 20:271C 21:B 39:2712
- **pitb** (-): +7, still 34 unverified: 0C:var 10:12 1A:2719 1A:2728 21:88 2E:var 2E:272E
- **fox** (-): +9, still 40 unverified: 0F:3 12:1D 16:2 1A:2715 1A:2718 1C:2728 2A:2713 39:2711 3E:16
- **falco** (-): +4, still 43 unverified: 12:35 1C:2723 36:2710 36:2711
- **mewtwo** (-): +8, still 47 unverified: 11:6 16:14 1A:18 21:87 2A:3 3B:2710 3B:2711 49:1
- **diddy** (-): +9, still 42 unverified: 0C:2 0E:4 10:5 1A:8 1A:2721 20:2727 3E:var 3E:3 3E:6
- **yoshi** (-): +7, still 45 unverified: 10:2710 12:17 12:19 12:1A 12:2713 14:2719 1C:9
- **gamewatch** (-): +7, still 48 unverified: 0E:var 16:F 16:1B 1A:2717 1E:2716 2E:273A 4B:var
- **sonic** (-): +7, still 54 unverified: 0D:2717 10:2719 1A:9 1C:4 29:2714 2A:2710 2A:2716
- **lizardon** (-): +8, still 51 unverified: 0D:2710 14:4 14:2713 15:4 1A:1F 20:2718 20:271E 27:1
- **wario** (-): +7, still 42 unverified: 15:3 1A:2729 1C:B 1E:var 1E:271E 2E:3 2E:271F
- **palutena** (C): +10, still 52 unverified: 10:16 10:17 15:1 15:2 1C:3 1E:2714 21:29 21:3EC 2E:2728 37:0
- **ike** (-): +9, still 48 unverified: 11:3 16:B 1A:1A 1C:1F 1E:2715 1E:2719 2E:272D 31:1 41:2710
- **zelda** (-): +7, still 49 unverified: 0E:2714 1C:26 20:271A 20:271B 21:E 2E:2724 44:8
- **ness** (-): +8, still 46 unverified: 0D:3 18:var 1A:A 1A:16 1B:3 1B:4 1B:C 2D:2712
- **luigi** (-): +7, still 61 unverified: 0A:6 10:6 12:9 1A:271A 1A:271C 1C:2714 46:1
- **dedede** (-): +8, still 68 unverified: 0E:19 0E:1A 14:1 1C:A 25:0 27:2 27:A 2A:4
- **lucas** (-): +8, still 57 unverified: 10:8 12:2D 15:7 21:11 21:12 21:14 45:13 45:15
- **reflet** (C): +8, still 56 unverified: 14:3 15:6 1A:var 21:var 21:3ED 2E:2 3A:2711 3A:2715
- **pit** (-): +9, still 56 unverified: 12:2711 1C:7 20:271F 21:3EE 2A:5 2A:7 2A:2711 2A:2717 2B:9
- **wiifit** (C): +8, still 57 unverified: 0E:2711* 1C:8 1C:19 1C:2C 1E:271D 1E:2722 21:10 21:1A
- **koopa** (-): +9, still 53 unverified: 10:13 11:7 11:9 16:18 1E:272F 2A:0 2A:1 2E:271D 3B:2714
- **ganon** (-): +6, still 53 unverified: 0D:var 10:1 10:2 11:C 11:D 11:E
- **samus** (-): +8, still 75 unverified: 11:8 11:10 1C:17 1C:18 1C:30 1C:2710 20:1 21:89
- **cloud** (C): +8, still 58 unverified: 0A:C 0C:8 1A:B 1C:16 1C:34 1C:2712 2A:2714 2E:271B
- **ryu** (C): +8, still 48 unverified: 0D:2714 12:1C 12:2E 24:11 24:13 2D:var 2E:2727 3E:20
- **captain** (-): +9, still 53 unverified: 21:3EF 21:3F0 21:3F1 21:3F2 21:3F3 21:3F4 21:3F5 21:3F6 2A:271B
- **shulk** (C): +2, still 51 unverified: 18:FFFFFFFF 2E:273C
- **kamui** (C): +3, still 62 unverified: 21:3F7 21:3F8 45:63
- **pikachu** (-): +7, still 55 unverified: 0A:8* 0A:A* 1B:8 1B:9 28:6 28:7 28:8
- **sheik** (-): +9, still 55 unverified: 10:2717 10:2718 12:20 1A:E 1A:17 20:271D 20:2724 20:2728 3E:8
- **gekkouga** (-): +10, still 74 unverified: 0A:0* 0D:2720 14:2711 14:2712 1A:2716 21:3F9 28:1 28:4 42:var 42:271A
- **pikmin** (C): +10, still 66 unverified: 0D:271B 0D:271C 0E:2718 0F:5 1A:7 1A:2723 27:B 2A:9 2A:B 2C:2
- **duckhunt** (C): +10, still 83 unverified: 15:5 16:1D 21:3FA 21:3FB 28:0 28:2 2A:6 2D:271A 2E:2722 4D:0
- **rockman** (C): +10, still 84 unverified: 0A:B 12:6 12:E 12:15 12:18 13:0 13:D 21:F 39:2716 47:1
- **robot** (C): +7, still 67 unverified: 0E:11 12:21 12:23 21:23 3E:B 3E:1D 40:2
- **bayonetta** (C): +11, still 78 unverified: 12:27 12:28 1C:2 21:6B 21:8E 23:2710 26:0 26:1 2D:4 31:6 49:0
- **donkey** (-): +11, still 71 unverified: 0D:0 15:C 1A:C 20:2720 24:6 2A:var 2E:1 2F:6 2F:7 2F:8 3C:6
- **szerosuit** (D): +11, still 75 unverified: 0D:2711 0D:2713 12:22 1B:1 1B:7 21:59 29:var 29:3 2A:8 40:8 40:C
- **link** (-): +12, still 79 unverified: 0A:3 17:var 1A:2727 1C:2724 21:6E 21:77 27:0 2B:4 2B:5 2B:6 30:2 44:5
- **toonlink** (-): +0, still 78 unverified: none
- **pacman** (C): +12, still 90 unverified: 1B:18 1B:19 1C:2725 21:69 2D:2713 2D:2716 35:3 3E:17 40:5 40:6 40:7 47:2
- **koopajr** (D): +10, still 81 unverified: 0D:2722 0E:2725 14:2717 16:1F 16:20 1A:19 20:2731 39:2713 39:2715 48:var
- **rosetta** (C): +14, still 96 unverified: 12:24 18:2712 1C:1E 1D:0 24:7 24:8 25:1 25:2 25:3 2D:2 2F:2 30:0 31:0 31:5
- **murabito** (C): +15, still 119 unverified: 09:var 10:19 12:30 13:E 15:B 1B:0 1B:1A 1B:1B 1E:271B 27:6 2A:271C 2B:8 31:3 37:2710 3E:1B
- **kirby** (D): +21, still 151 unverified: 1C:271D 1E:271F 21:84 21:3FC 21:3FD 21:3FE 21:3FF 21:400 21:401 21:402 21:403 21:404 21:405 21:406 21:407 21:408 21:40B 21:40C 39:var 4B:0 4B:1

`*` = guessed (bound from call sites), no mark = unbound.

## 7. Proposed waves

Smash 4 wave numbering continues the plan's (wave 1 = S4-1..S4-6). One fighter per fresh agent, two agents per fighter (moves,
then effects), natives in each fighter's own `sm4sh_msc_sys_s4<name>.c` registered by table, verification by the native-call diff.

### Wave 2 task zero: the shared core (one agent, before the fighter agents)

Bind the 12 unverified natives of section 3's core (called by 90% or more of the fighters) in `sm4sh_msc_sys_core.c`, verifying them
on Fox's remaining specials (Up B, Side B; Illusion and Fire Fox chains) with the native-call diff: 29 of the top 40 of section 4 are
Fox's own calls (`fx` column), so one fighter verifies the shared table. Every later fighter then starts with it behind them and adds
only its own (section 5's `new`). Fox is therefore not in the fighter waves below.

### Phase 2 (specials), waves 2-6 and on

Built from the greedy order: each wave takes the next fighters of the order, with the convoluted ones (C/D) spread 1, 1, 2, 2, 2
per wave so no wave has more than three fighters that need a pre-scan (research/fighters brief first; they are the plan's list plus
kirby, koopajr and szerosuit, whose own natives or status counts stand out). Siblings that share most natives stay in one wave when the order puts them
together where the cut allows (marth/lucina/roy, mario/mariod); the wave cut and the quota still split pit/pitb and link/toonlink by one wave, which costs nothing: the second only adds its own natives.

| wave | fighters (convoluted marked *) | new natives (cum. over the verified set) |
|---|---|---|
| 2 | littlemac*, purin, marth, lucina, roy, peach | +44 (189) |
| 3 | palutena*, lucario, mewtwo, mario, mariod, metaknight | +59 (248) |
| 4 | reflet*, wiifit*, falco, diddy, yoshi, gamewatch | +57 (305) |
| 5 | cloud*, ryu*, sonic, lizardon, gekkouga, wario | +63 (368) |
| 6 | shulk*, kamui*, ike, zelda, sheik, ness | +42 (410) |
| 7 | pikmin*, duckhunt*, luigi, dedede, lucas, pit | +47 (457) |
| 8 | rockman*, robot*, pitb, koopa, ganon, samus | +34 (491) |
| 9 | bayonetta*, szerosuit*, captain, pikachu, donkey, link | +48 (539) |
| 10 | pacman*, koopajr*, rosetta*, toonlink | +36 (575) |
| 11 | murabito*, kirby* | +36 (611) |

The order inside a wave is the greedy order, not the wave's schedule: all six run in parallel on the shared core. Waves 2-6 take
30 fighters, waves 7-11 the rest; Fox's Up and Side B are task zero; the Mii classes come later.

### Phase 1 (normals, aerials, throws), waves 2-6 and on

Normals run on the hand-ported common statuses, so the natives matter little; the risk is how many statuses a fighter overrides
with its own scripts (`ovr`: own status ids below 0x152: the table column of section 5; heavy = 14 or more). Mario, Fox and Bayonetta
(verified movement), Ryu and Pikmin (S4-6) are left out. Waves are balanced on summed overrides, siblings kept together, lightest
first so the recording and diff loop is calibrated on fighters the common C already carries; the tool is a Cemu batch per wave.

| wave | fighters (overrides) | summed |
|---|---|---|
| 2 | reflet (21), samus (14), marth (1), lucina (2), roy (1), peach (5) | 44 |
| 3 | murabito (25), szerosuit (12), duckhunt (5), zelda (0), sheik (2), koopa (1) | 45 |
| 4 | koopajr (23), sonic (12), wiifit (8), pit (1), pitb (0), littlemac (1) | 45 |
| 5 | pacman (22), ness (12), lucario (4), mewtwo (3), mariod (2), shulk (2) | 45 |
| 6 | palutena (19), gamewatch (14), falco (11), diddy (2), cloud (0) | 46 |
| 7 | lizardon (3), gekkouga (14), kamui (15), yoshi (11), ike (2), ganon (0) | 45 |
| 8 | metaknight (17), lucas (16), kirby (10), dedede (2), luigi (1) | 46 |
| 9 | rockman (38), donkey (5), robot (5), pikachu (0) | 48 |
| 10 | link (18), toonlink (18), rosetta (6), wario (4), captain (0), purin (0) | 46 |

Heavy overriders (14 or more): rockman 38, bayonetta 35, murabito 25, koopajr 23, pacman 22, reflet 21, palutena 19, link 18, toonlink 18, metaknight 17, lucas 16, kamui 15, gamewatch 14, gekkouga 14, samus 14.

## 8. Convoluted fighters: what the data says beside the plan's list

| fighter | flag | unq | weapons | scr | spec. status ids | var sites | note |
|---|---|---|---|---|---|---|---|
| kirby | D | 21 | 8 | 1674 | 240 | 256 | weapon files: finalcutter, hammer, hat, rosettaticomissile, starmissile, stone, ultrasword, ultraswordhat |
| murabito | C | 12 | 15 | 270 | 40 | 44 | weapon files: balloon, bowlingball, bullet, clayrocket, flowerpot, seed, slingshot, sprinkling_water, sprout, stump, timmy, tommy, tomnook, tree, weeds |
| bayonetta | C | 11 | 6 | 194 | 23 | 62 | verified movement today; weapon files: bat, gomorrah, hair, specialn_bullet, wickedweavearm, wickedweaveleg |
| rosetta | C | 11 | 6 | 94 | 10 | 23 | weapon files: meteor, pointer, powerstar, ring, starpiece, tico |
| szerosuit | D | 11 | 5 | 154 | 16 | 38 | weapon files: cockpit, gunship, laser, paralyzer_bullet, whip |
| koopajr | D | 10 | 4 | 159 | 19 | 15 | weapon files: batten, cannonball, remainclown, shadowmario |
| pacman | C | 8 | 5 | 140 | 18 | 70 | weapon files: bigpacman, esa, firehydrant, firehydrantwater, trampoline |
| pikmin | C | 8 | 2 | 103 | 12 | 11 | grab broken today (S4-6); weapon files: dolfin, pikmin |
| cloud | C | 7 | 1 | 158 | 19 | 44 | weapon files: wave |
| donkey | watch | 7 | 1 | 231 | 36 | 34 | weapon files: soundeffect |
| duckhunt | C | 7 | 11 | 134 | 15 | 13 | weapon files: can, clay, finalbird, finalcan, finalduck, finalenemy, finalgunman, gunman, gunmanbullet, kurofukuhat, reticle |
| gekkouga | watch | 5 | 3 | 189 | 23 | 73 | weapon files: moon, shuriken, water |
| robot | C | 5 | 7 | 205 | 16 | 29 | weapon files: beam, finalbeam, gyro, gyroholder, hugebeam, narrowbeam, widebeam |
| ryu | C | 5 | 3 | 176 | 25 | 63 | normals broken today (S4-6); weapon files: hadoken, sack, shinkuhadoken |
| reflet | C | 3 | 4 | 140 | 22 | 27 | weapon files: chrom, elwind, gigafire, thunder |
| wiifit | C | 3 | 2 | 129 | 16 | 45 | weapon files: hulahoop, sunbullet |
| rockman | C | 2 | 12 | 162 | 18 | 16 | weapon files: airshooter, blackhole, chargeshot, crashbomb, hardknuckle, leafshield, rockbuster, rockmandash, rockmanexe, rockmanx, rushcoil, shootingstarrockman |
| kamui | C | 1 | 1 | 184 | 24 | 56 | weapon files: ryusensya |
| palutena | C | 1 | 7 | 172 | 20 | 35 | weapon files: autoaimbullet, autoreticle, beam, blackhole, explosiveflame, fireworks, reflectionboard |
| shulk | C | 1 | 2 | 130 | 16 | 30 | few natives for a plan-flagged fighter; weapon files: dunban, riki |
| littlemac | C | 0 | 0 | 125 | 18 | 26 | few natives for a plan-flagged fighter |

`unq` is natives only this fighter
needs (bind them with it); `var sites` is how many of its calls have a computed selector, which the census cannot name.

## 9. What is not known

- Method names: the repo supports a module for 30 sys ids (of 70) and a method meaning for 126 (sys, selector) pairs; the rest are "unknown" in
  natives.toml. The sys ids with no module here (0x08, 0x09, 0x0C, 0x0D, 0x19, 0x1D, 0x1E, 0x1F, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2F, 0x31, 0x34, 0x37, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x44, 0x45, 0x46, 0x47, 0x48, 0x4A, 0x4B, 0x4D) are common in the cast; they
  are the first targets of a systrace read-out, not of guessing from Ultimate's lua_bind order (no table of Smash 4 selectors to
  Ultimate methods exists in the repo, and crossgame.md 16.1 maps statuses and parameters, not selectors).
- `var` selectors (30 pairs, 2691 call sites in the cast): need the dynamic trace.
- Static closure over-approximates (a branch never taken still counts) and under-approximates scripts reached only through a
  computed offset or a status chosen at run time (change_status to a status the closure's roots do not name: they are roots, so
  every 0x152-and-up status is covered, but not a common script a special borrows through a table).
