# Smash 4 natives the roster reaches at run time (PB-S-MSC, 2026-11-21)

The static census (native_order.md, natives.toml) counts every native a fighter's bytecode could call. This file is the
run-time side: which natives the fuzzer's roster run actually reached with nothing binding them, ranked by fighters,
what each was bound to, and what is known of the ones left. The engine side is `engine/games/sm4sh/sm4sh_msc_sys_wide.c`
(the roster-wide table, tried last) and `sm4sh_msc_sys_s47_wide` (Fox's verified subset); claims `sm4sh.msc.wide-*` and
`sm4sh.msc.unbound-runtime`.

## How the list is made

- `tools/fuzz/fuzz.py sm4sh --audit` runs the roster (2 seeds by default; this file used 3) and tallies the MSC's
  warn-once lines: `sm4sh msc FILE: sys 0xID selector 0xSEL (N args) not bound (status 0xS)` and `sm4sh: F's article N
  isn't loaded` (docs/FUZZ.md §9.1). The table it writes (`$SM_CACHE_DIR/pb_miss_audit/sm4sh/audit.md`) is per cause, by
  the fighters that reached it, with the statuses.
- The evidence for a meaning: the Cemu systraces stored beside the trace scenarios (`build-sim/sm4sh/**/*.jsonl.sys`, one
  line per native call: tick, objects, pc, `ID: args -> result`), across every recorded fighter, read against the stored
  trace of the same tick; and the call sites (`tools/sm4sh_msc_dec.py` on the user's own extracted `.mscsb` files).
- A native is bound when that evidence fixes what it does for any fighter. A constant is bound when the game returned
  the same value in every recorded call and the native reads no state the sim keeps. The rest stay unbound: they warn
  once and return 0 (Smash 4's interpreter does not abort the script on them).

## Numbers

Roster run, 55 fighters x 3 seeds (`not bound` kinds; a kind counts once per fighter):

| | kinds | reached by 5+ fighters |
|---|---|---|
| before (release 5d0c7d2d) | 157 | 23 |
| after the roster-wide table | 114 | 10 |

## Bound (sm4sh_msc_sys_wide.c)

| native | was unbound for | meaning | evidence (claim) |
|---|---|---|---|
| 16:19, 16:1A | 20, 7 fighters | the term-group store | S4-7, Fox (wide-s47) |
| 20:2712 | 18 | ArticleModule is_exist(article) | Peach's Parasol, s4m (wide-article) |
| 1A:2711 / 2712 / 2713, 2724, 2726 | 14, 3, 6, 1 | GroundModule setters (0), 2724 (1) | S4-7 (wide-s47) |
| 35:1 | 11 | KineticUtility::clear_unable_energy (only motion and control kept off later) | S4-7, Ike's Aether (wide-kutil-clear) |
| 20:2715, 20:271C, 20:2727 | 9, 5, 5 | article motion / visibility (1), can generate (1) | systraces (wide-article) |
| 10:3, 10:7 | 8, 6 | clear every energy's speed / one energy's | systraces vs traces (wide-kinetic) |
| 14:5 | 7 | the facing from the stick | S4-7 (wide-s47) |
| 0C:6, 0C:23 | 6, 2 | poses (0) | S4-7 (wide-s47) |
| 16:2, 16:B, 16:13, 16:1C | 6, 2, 1, 1 | add_float, add_int, set_flag, is_enable term group | call sites, s4l (wide-work) |
| 21:A, 21:C | 4, 4 | 0 | S4-7 (wide-s47) |
| 39:2710 / 2711 / 2712 | 3, 3, 3 | 1 | s4p, systraces (wide-constant) |
| 3E:4, 3E:F, 3E:11 | 1, 3, 1 | item queries (0, 1, -1) | S4-7 (wide-s47) |
| 09:0, 0A:6 | 1, 1 | random int in [0, n), random float in [0, 1) | systraces, call sites (wide-random) |
| 15:1, 15:2, 15:7 | 1, 1, 1 | position x, y; scale 1.0 | systraces vs traces (wide-posture) |
| 12:0 (no kind) | 4 | the current motion's end frame | S4-7, s4p (wide-s47) |
| 2E:0, 2E:271C, 24:B, 40:B, 12:2711 | 2, 1, 4, 1, 1 | slot live, slot count 10, 0, ground friction, 0 | s4l, s4p (wide-constant) |
| 21:89, 29:2710, 14:2719, 44:8, 36:2710 / 2711, 2E:2722, 2E:2728, 45:63 | 1-3 each | constants (1; 45:63 19.0) | systraces (wide-constant) |
| 10:2712, 19:2710 | 2, 2 | is_enable_energy; 1 | S4-7 (wide-s47) |

## Still unbound

Generated from the after run (`sys` id : selector, the fighters, the systrace samples, what is known). Modules: 0x1C is
EffectModule (an effect id, a joint, offsets; selector 0xB returns a handle), 0x1E SoundModule (sound ids in the
soundlabeltable form, claim sm4sh.audio.sound-id): both presentation, the MSC's effect and sound requests are neither
drawn nor played (the game scripts' are). The gameplay ones are the next work; the cheapest evidence for each is a
recording of the special that calls it with the native-call log (probes/cemu run_probe.py --systrace) and
`tools/sm4/smsysdiff`.

| native | fighters | systrace samples (args -> result, count) | what is known |
|---|---|---|---|
| 21:17 | 8: cloud, ganon, kamui, littlemac, lizardon, metaknight, shulk, szerosuit | (4) -> 0 x195 (187 traces) | the fighter's own natives, (4) at a special's start after change_kinetic; nothing reads a result |
| 10:17 | 7: dedede, donkey, gekkouga, kirby, palutena, samus, wiifit | none | KineticModule; with 0x16 (one float) between reset_energy and enable_energy of the same energy (Dedede, Donkey Kong) |
| 0E:271B | 6: cloud, koopajr, lucina, marth, robot, roy | () -> 0 x495 (246 traces) | ControlModule, no arguments, a statement at a status's start; 0xB and 0xD are the known clears |
| 21:75 | 6: bayonetta, lucario, mario, mewtwo, samus, wiifit | () -> 0 x17 (17 traces) | the fighter's own natives, no arguments, a statement |
| 1E:2717 | 6: cloud, ike, kirby, koopa, roy, wiifit | (c230044) -> f x1 (1 traces) | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 0E:4 | 5: diddy, link, luigi, pikachu, toonlink | () -> 0 x9; () -> 9 x1 (10 traces) | ControlModule int compared with the smash-input frames (param 0x12000008): a flick frame count, which variant unknown |
| 10:12 | 5: ike, kirby, pit, pitb, szerosuit | none | KineticModule setter (energy, float) after a reset_energy |
| 12:B | 5: donkey, gamewatch, kirby, lucario, sheik | () -> 0 x93; () -> 1 x3 (3 traces) | MotionModule bool |
| 13:B | 5: bayonetta, ganon, littlemac, samus, shulk | () -> 0 x2 (2 traces) | MotionModule float compared with 0 |
| 1E:2710 | 5: bayonetta, dedede, metaknight, pikachu, wiifit | (47 1 1 1) -> 6 x32; (400024 1 1 1) -> 7 x25; (47 1 1 1) -> 7 x18 (109 traces) | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 20:271A | 4: dedede, samus, sheik, zelda | none | ArticleModule on an article the sim doesn't build |
| 10:1 | 4: captain, ganon, lucas, ness | none | KineticModule (float, float, float) |
| 10:16 | 4: dedede, donkey, kirby, samus | none | KineticModule; see 0x17 |
| 27:1 | 4: dedede, gekkouga, koopa, pikachu | none | (1, 2, angle in degrees): a joint's rotation (Cloud's Climhazzard), presentation |
| 20:2713 | 3: lucario, mario, mewtwo | (7 4408 13dd6210 26a6d930 1d2 1) -> 4 x1; (7 4408 13dd6210 2718afb0 1d2 1) -> 4 x1; (7 4408 13dd6210 2717efb0 1d2 1) -> 4 x1 (25 traces) | ArticleModule on an article the sim doesn't build |
| 20:2728 | 3: link, sheik, toonlink | none | ArticleModule on an article the sim doesn't build |
| 1C:20 | 3: luigi, samus, sheik | (18) -> 0 x64; (19) -> 0 x10; (1e) -> 0 x2 (52 traces) | effect request (EffectModule): presentation, not drawn |
| 10:13 | 3: captain, ganon, koopa | (0 3f800000) -> 0 x11; (0 bf800000) -> 0 x8 (16 traces) | KineticModule setter (energy 0, a status float) on a situation change |
| 10:5 | 3: captain, ganon, koopajr | (2) -> 0 x14792; (2) -> 1 x34 (341 traces) | KineticModule bool on energy 2 (1 in 34 of 14826 calls) |
| 10:6 | 3: ike, kirby, szerosuit | (2 3f59999a) -> 0 x33; (2 3f19999a) -> 0 x16; (2 3f000000) -> 0 x7 (40 traces) | KineticModule setter (energy 2, float) |
| 1A:1F | 3: dedede, gekkouga, kirby | none | unknown |
| 2A:4 | 3: dedede, kirby, szerosuit | none | unknown |
| 1E:2714 | 3: link, toonlink, wiifit | (7650041) -> 0 x11; (7650056) -> 0 x1 (6 traces) | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 1E:2718 | 3: ike, koopa, roy | (47) -> 0 x96; () -> 0 x1 (97 traces) | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 20:2718 | 2: samus, wiifit | (d) -> 1 x4 (4 traces) | ArticleModule on an article the sim doesn't build |
| 20:2719 | 2: link, toonlink | (1331 13d7f510 275adab0 1d2 18:) -> 1 x1; (1345 13d7f510 2759d130 1d2 18:) -> 1 x1; (1407 13d7f510 25f4deb0 1d2 18:) -> 1 x1 (10 traces) | ArticleModule on an article the sim doesn't build |
| 1C:1F | 2: luigi, samus | (18 0) -> 0 x66; (21 0) -> 0 x47; (19 0) -> 0 x10 (92 traces) | effect request (EffectModule): presentation, not drawn |
| 1C:2727 | 2: mario, wiifit | none | effect request (EffectModule): presentation, not drawn |
| 0E:10 | 2: gamewatch, robot | () -> 1 x19; () -> 5 x15; () -> 2 x12 (42 traces) | unknown |
| 0E:12 | 2: gamewatch, robot | none | unknown |
| 0E:19 | 2: dedede, kirby | none | unknown |
| 0E:1A | 2: dedede, kirby | none | unknown |
| 0E:271F | 2: cloud, mario | () -> 0 x124 (82 traces) | unknown |
| 0F:3 | 2: dedede, gamewatch | () -> 0 x7024 (118 traces) | ControlModule float; 0 in all 7024 calls (stick inputs included) |
| 10:2710 | 2: koopajr, mario | (bf800000 40200000) -> 0 x1 (1 traces) | unknown |
| 11:3 | 2: ike, szerosuit | (0) -> 40133333 x25; (0) -> 40133332 x24; (4) -> 3f14f641 x21 (268 traces) | KineticModule float getter by energy (energy 0: 2.3; energy 4: 0.58 .. 1.33) |
| 14:4 | 2: duckhunt, koopajr | (0 0 0) -> 0 x610; (43340000 0 0) -> 0 x423; (c0a00000 0 0) -> 0 x4 (40 traces) | (x, y, z): a rotation (180, 0, 0 on a turn), presentation |
| 16:18 | 2: koopa, samus | none | unknown |
| 1A:17 | 2: koopajr, sheik | none | unknown |
| 1A:18 | 2: mewtwo, zelda | () -> 0 x3 (3 traces) | unknown |
| 27:2 | 2: dedede, rosetta | (1) -> 0 x103 (100 traces) | unknown |
| 28:6 | 2: gekkouga, pikachu | (7d0) -> 0 x6 (6 traces) | unknown |
| 28:7 | 2: gekkouga, pikachu | (7d0) -> 0 x6 (6 traces) | unknown |
| 28:8 | 2: gekkouga, pikachu | (7d0) -> 0 x6 (6 traces) | unknown |
| 2D:2710 | 2: gekkouga, zelda | (3) -> 1 x192; (0) -> 1 x50; (2) -> 1 x5 (104 traces) | (0 / 2 / 3), 1 in every call; Lucario's Double Team binds (2) as its warp (sm4sh_msc_sys_s4p.c); likely the body's hit state, not settled |
| 2E:272D | 2: dedede, kirby | none | unknown |
| 2E:272E | 2: pit, pitb | none | unknown |
| 1E:2715 | 2: dedede, kirby | none | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 20:0 | 1: mario | (2) -> 0 x5 (5 traces) | ArticleModule on an article the sim doesn't build |
| 20:1 | 1: samus | none | ArticleModule on an article the sim doesn't build |
| 20:2714 | 1: zelda | none | ArticleModule on an article the sim doesn't build |
| 20:271E | 1: lizardon | none | ArticleModule on an article the sim doesn't build |
| 20:2720 | 1: koopajr | none | ArticleModule on an article the sim doesn't build |
| 1C:18 | 1: cloud | (600001d 0 42b40000 42376fc7) -> 0 x1; (800001e 0 42b40000 42376fc7) -> 0 x1; (600001d 0 42b40000 422f3a2f) -> 0 x1 (9 traces) | effect request (EffectModule): presentation, not drawn |
| 1C:271D | 1: kirby | none | effect request (EffectModule): presentation, not drawn |
| 1C:2723 | 1: falco | (1000013 1 1) -> 1 x5; (1000014 1 1) -> 1 x5 (2 traces) | effect request (EffectModule): presentation, not drawn |
| 1C:2726 | 1: mario | (1a) -> 1 x5 (5 traces) | effect request (EffectModule): presentation, not drawn |
| 1C:3 | 1: sheik | none | effect request (EffectModule): presentation, not drawn |
| 1C:31 | 1: cloud | none | effect request (EffectModule): presentation, not drawn |
| 1C:33 | 1: cloud | none | effect request (EffectModule): presentation, not drawn |
| 1C:34 | 1: cloud | none | effect request (EffectModule): presentation, not drawn |
| 1C:6 | 1: samus | (2000017 12) -> 0 x8; (500001e 12) -> 0 x7; (200001a 12) -> 0 x6 (154 traces) | effect request (EffectModule): presentation, not drawn |
| 1C:9 | 1: yoshi | none | effect request (EffectModule): presentation, not drawn |
| 1C:A | 1: kirby | none | effect request (EffectModule): presentation, not drawn |
| 1C:B | 1: samus | (100000b 2 0 c0400000 0 0 0 0 3) -> 200001b x8; (100000b 2 0 c0400000 0 0 0 0 3) -> 200001a x7; (100000b 2 0 c0400000 0 0 0 0 3) -> 2000017 x7 (157 traces) | effect request (EffectModule): presentation, not drawn |
| 0C:8 | 1: cloud | () -> 8 x83; () -> 0 x13 (96 traces) | unknown |
| 0E:2725 | 1: koopajr | none | unknown |
| 10:2711 | 1: littlemac | (0) -> 1 x6; (1) -> 1 x6; (3) -> 1 x6 (6 traces) | unknown |
| 11:6 | 1: mewtwo | (3) -> 40200000 x3 (3 traces) | unknown |
| 11:7 | 1: samus | none | unknown |
| 11:8 | 1: samus | none | unknown |
| 11:9 | 1: samus | none | unknown |
| 11:C | 1: ganon | none | unknown |
| 11:D | 1: ganon | none | unknown |
| 11:E | 1: ganon | none | unknown |
| 12:22 | 1: szerosuit | (1a5) -> 1 x560; (1a6) -> 1 x560; (91) -> 1 x2 (560 traces) | unknown |
| 12:26 | 1: mewtwo | (63 40800000 3f800000) -> 0 x10; (5f 40c00000 3f800000) -> 0 x4; (5f 40800000 3f800000) -> 0 x4 (47 traces) | unknown |
| 12:27 | 1: bayonetta | (0) -> 0 x132; (1) -> 0 x1 (129 traces) | unknown |
| 12:2713 | 1: yoshi | none | unknown |
| 12:28 | 1: bayonetta | () -> 0 x147 (143 traces) | unknown |
| 12:35 | 1: falco | none | unknown |
| 15:3 | 1: donkey | () -> 0 x7804; () -> 3ecccccd x2; () -> b2800000 x2 (89 traces) | PostureModule float; 0 in 7804 calls while the trace's z is 0.5: not the position's z |
| 15:6 | 1: donkey | () -> 0 x97; (1) -> c2afcb5f x3; (1) -> c2acae7f x3 (11 traces) | unknown |
| 16:1D | 1: duckhunt | (1e000062) -> 0 x10; (1e000063) -> 0 x4 (10 traces) | unknown |
| 16:F | 1: gamewatch | (11000006) -> 0 x11814; (11000007) -> 0 x11783; (11000003) -> 0 x677 (337 traces) | unknown |
| 1A:2725 | 1: szerosuit | none | unknown |
| 1A:8 | 1: luigi | none | unknown |
| 1A:A | 1: luigi | () -> 0 x61 (1 traces) | unknown |
| 1A:E | 1: sheik | none | unknown |
| 1A:F | 1: fox | (2) -> 1 x9 (4 traces) | unknown |
| 21:1A | 1: wiifit | none | unknown |
| 21:1C | 1: dedede | (5) -> 0 x91 (55 traces) | unknown |
| 21:59 | 1: szerosuit | none | unknown |
| 23:2710 | 1: bayonetta | () -> 0 x214 (206 traces) | unknown |
| 24:6 | 1: donkey | none | unknown |
| 29:0 | 1: szerosuit | none | unknown |
| 29:2712 | 1: szerosuit | none | unknown |
| 29:3 | 1: szerosuit | none | unknown |
| 2A:2 | 1: szerosuit | (1) -> 1 x881; (4) -> 1 x72; (3) -> 0 x2 (14 traces) | unknown |
| 2E:2726 | 1: luigi | () -> 0 x271; () -> 1 x6 (8 traces) | unknown |
| 2E:273C | 1: shulk | none | unknown |
| 2F:0 | 1: ike | none | unknown |
| 31:6 | 1: bayonetta | none | unknown |
| 3E:16 | 1: yoshi | none | unknown |
| 3E:20 | 1: bayonetta | none | unknown |
| 3E:7 | 1: sheik | none | unknown |
| 40:8 | 1: szerosuit | none | unknown |
| 40:C | 1: szerosuit | none | unknown |
| 4B:1 | 1: gamewatch | none | unknown |
| 1E:2719 | 1: koopa | none | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 1E:271D | 1: wiifit | none | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 1E:271F | 1: kirby | none | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 1E:2722 | 1: wiifit | none | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |
| 1E:272F | 1: koopa | none | sound request (SoundModule; ids as soundlabeltable rows): presentation, not played |

## Articles the fighters' data doesn't define

The same run: 56 (fighter, article) pairs over 34 fighters reach `generate` for an article with no weapon definition in
the sim (`sm4sh: F's article N isn't loaded`): the specials create nothing there (Dedede's articles 0, 2 and 3, Link's 0, 3
and 4, Corrin's 0 to 3, Game & Watch's 0, 1, 2 and 6 ...). The audit's table (`fuzz.py sm4sh --audit`) lists them by fighter
and article id; building them is per-fighter porting work (docs/porting/sm4sh.md A).

## PB-X-SM4BRAWL (2026-11-21): the top rows again, and the articles

Bound in `sm4sh_msc_sys_wide.c` (what the evidence settles):

| native | meaning | evidence (claim) |
|---|---|---|
| 21:17, 0E:271B, 21:75 | statements, the game answers 0 and nothing reads it | systraces, 195 / 495 / 17 calls (wide-statements) |
| 0E:4 | the frames since the stick's x crossed the flick threshold (pad.flick[0]) | nrm_reflet_air 538 -> 9, nrm_reflet_air2 668 -> 0, the side specials of Link and Toon Link -> 0 (wide-flick-frames) |
| 12:B | the motion reached its end this tick, a loop's wrap included (as 12:2712) | Fox's Attack100 wrap, Lucario's counter's last frame -> 1; 93 other calls 0 (wide-motion-end) |

Left unbound: 10:17, 10:16, 10:12 (KineticModule setters between reset_energy and enable_energy: no systrace sample of any
of them; the next step is a recording of Dedede's or Donkey Kong's special with `--systrace`), 13:B (two samples, both 0:
not enough to bind). The MSC's effect (0x1C) and sound (0x1E) requests stay undrawn and unplayed: their ids would need
mapping onto the fighter's effect set and the sound label table, not the cheap step it looked.

Articles (claim sm4sh.articles.numbers): every (fighter, article) pair the roster generated was read off the scripts (the
motion or MSC status that generates it, the weapon folder, whether its scripts make hitboxes). The props (no hitbox of
their own) are defined as presentation-only articles, four straight shots as simple weapons, Wii Fit Trainer's and Duck
Hunt's numbers corrected (sun salutation 1, can 2). Dedede's article 3 is the Gordo: only the side special's status
generates it. Left: the articles with hitboxes of their own that are not a straight shot (Corrin's limbs, on bones of the
article's own skeleton; the Gordo, Dedede's star, Greninja's water, Zelda's Phantom, Yoshi's egg and stars ...).

PB-S-RES (2026-11-22): the sound requests are bound after all (claim sm4sh.audio.msc-sound): their ids are the game scripts' own,
so 1E:2710 / 2716 / 2717 play and 1E:2714 / 2718 stop, emitted for the presentation (sm4sh_sound.c sm4sh_sound_msc; fighters in
sm4sh_msc_sys_wide.c, ported articles in sm4sh_msc_sys_art.c). 1E:2715 stays unbound (no sample), and so do the effect requests
(0x1C): the engine draws no Smash 4 effects. Also bound: StatusModule 18:2711 answers 1 and 18:7 reads the asked status, the pre-line
change of claim sm4sh.msc.pre-change.

PB-S4-RYU2 (Ryu, `sm4sh_msc_sys_s4r.c`, claims sm4sh.ryu.*): bound for Ryu only, before the shared table: 0x18 selector 3 (the script's own status change, so that 0xE
selector 0xC answers 0 in its first main), 0x20 selector 1 (is_exist) and 0x2710 (generate, once per status), 0x10 selector 0x15 (a no-op: the Tatsumaki's
`(3, 0, 0)` after its brake is not a limit of 0). The strength int, the Shoryuken's rise scale and the kinetic types 0x64 / 0 / 6 of its statuses are rules of
the file, not natives. Still unbound (each answers 0, none changes a recorded value): 0x12 0x1c / 0x2e, 0x1c 0xb / 0x2c / 0x2d (effects), 0x24 0x11 / 0x13, 0x2d
0x271b / 0x271c, 0x2e 0x2727, 0x3e 0x20; 0x18 0xd answers -1 in the game when no change is pending and 0 here (the same decisions).

## R7-S4-UNBOUND (2026-12-20): the move audit's unbound rows, grouped across the roster

The audit (`frontend_sm4sh_moveaudit --all`, `tools/dev/moveaudit.py --game sm4sh`) on release e613072f3: 312 moves flagged, 21 H / 235 M /
56 L; unbound 210 M, travel 21, wd 21. After this round: 270 flagged, 23 H / 191 M / 56 L; unbound 168, travel 5, wd 21. The two new H rows
are Mega Man's up and down air, now playing their own motions and reaching the articles nothing defines (divergence sm4sh.rockman.air-articles).

How the call sites were sorted: every `sys` call in the 58 fighter files, decompiled, marked as a statement (the answer dropped) or an
expression (read). About 105 of the 151 unbound (sys, selector) pairs are statements only: binding them changes play only through a side
effect, so the answer 0 can't steer a branch.

Bound (sm4sh_msc_sys.c, the fighter core; sm4sh_msc_sys_wide.c, the roster-wide fallback):
- 0xE 0x10: the attack-air kind 1 .. 5, read by the common AttackAir (script_311) for its motion; 0x11 / 0x12 statements (claim sm4sh.msc.air-kind).
- 0x10 6: mul_x_speed_max (claim sm4sh.msc.wide-mul-speed-max); 0x10 5: answers 0 (claim sm4sh.msc.wide-energy-stopped).
- 0x2D 0x2710: the body's whole hit status (claim sm4sh.msc.wide-hit-whole).
- Presentation, known and answering their read values: all of 0x1C (effects; 0x2723 / 0x2726 answer 1), the 0x1E selectors sound leaves, 0x27 1
  (a joint's rotation: divergence sm4sh.msc.joint-rotation), 0x14 4 (claim sm4sh.msc.presentation). Also tried for weapons.
- The KineticModule 0x16 / 0x17 stick factor and add now apply to a fall-adjust control energy (claim sm4sh.kinetic.control-move).

Left unbound, with what is known:
- 0x16 0x18 (1): a statement at situation-change handlers (Bowser, Samus, the Miis); the game answers 0; its effect is not seen in any trace.
- 0x1A 0x1F: 4 in the main and -1 in the end of Dedede's / Kirby's inhale walk, Greninja's charge, Charizard's flame; meaning unknown.
- Script `Int_Compare(type, method, value)` (Toon Link's down air, Mr. Game & Watch's, Link's, Meta Knight's): semantics unknown.
- 0xE 0x271F (statement, 238 calls answering 0); the weapon files' kinetic natives (Crash Bomb, Rush Coil) in sys_weapon.
- The expression-read selectors (0xA 0xB, 0xC 8, 0xE 2 / 0x2725, 0x11 0 / 3 / 6 ..., 0x12 6 / 0xE / 0x22 / 0x2E, 0x1A 0x17 .. 0x19, 0x20 0x2728,
  0x2E 0x2726 / 0x2727, ...): each needs its own trace; none was the largest group.

Travel rows: 16 were the audit's own sum (a status whose kinetic, not the motion's Trans curve, moves it), checked against recordings and moved
to moveaudit.py's known list: Falcon / Dark Dive, Fox Illusion, Little Mac's Jolt Haymaker, Marth's Shield Breaker, Mii Swordfighter's Stone
Scabbard pass; Kirby's, Zero Suit Samus's and Cloud's up specials were recorded (sp_*_hi_rise) and differ in height (divergence
sm4sh.msc.up-special-arcs). Left: Donkey Kong's back throw and side special, Shulk's air up special, Bayonetta's ground up special (no recording).

Watchdog rows: unchanged. Sheik's Vanish (sp_sheik_hi_vanish) holds 0x15D to 454 in the game from the int 0x17000003 (14), where ours leaves at
440 (divergence sm4sh.sheik.vanish-rise); the rest (Greninja and Yoshi side special, Bowser's down special, R.O.B.'s and Zelda's up
special, the Miis' customs, the Aura Sphere / Shadow Ball holds) wait on their own statuses' ints, not on a shared native.

## R7-S4-LANDSPEC (2026-12-28): the fighters' own air and ground special checks

The common special groups call a fighter's own check before they take a special: script_52 (air) calls G35, script_40 (ground) calls G23,
both through script_61; G25 .. G27 (side, up, down) through script_63 (claim sm4sh.special.own-check). A check makes the special's term
unable (WorkModule 0x17, 0x1E000062 + k: N, S, Hi, Lw) while a flag of the fighter's is up. The sim runs the common statuses in C, so a
check is bound only where the fighter's own MSC cannot lower its flag. Swept over all 65 fighters' decompiled files
(tools/sm4sh_msc_dec.py, every G23 / G25 .. G27 / G35 and the writers of the flags they read):

| Fighters | Check reads | Lowered by | In the sim |
|---|---|---|---|
| Sheik (G35, Lw: 0x2000007D), Zero Suit Samus (G35, Lw: 0x20000078), Diddy Kong (G35, S: 0x20000079 / 0x2000007A) | a flag the special's status raises | nothing in MSC: the landing or a ledge catch (systraces) | bound: sm4sh_msc_air_use_off (claim sm4sh.special.air-use) |
| Sonic, Bayonetta | their own flags | their own lines and natives | sm4sh_msc_sys_s4s.c, bayonetta_air_reset |
| Fox, Falco, Mr. Game & Watch, Greninja, Corrin, Kirby, Pac-Man, Palutena, Wii Fit Trainer | flags their own lines of common statuses lower | MSC lines in common statuses the sim runs in C | not bound (binding would refuse every second use, as Lucario's would: claim sm4sh.special.own-check) |
| Lucario (G26: 0x2000007A) | set and cleared by his own lines of common statuses | the same | not bound (sp_lucario_hi_air) |
| Bowser Jr. (S: 0x20000079, raised by 0x15A), the Mii Brawler (a variant's flag 0x2000007F), Ryu (G25: 0x2000007B) | flags lowered in code | not seen | left: no recording shows a refusal; air_ryu_s_again (two Tatsumaki in one jump) matches the game unchanged |
| R.O.B., Shulk (0x20000078 / 0x2000007D) | flags no MSC raises | — | left (never up) |
| Link, Toon Link, Peach, Villager, King Dedede | other state (an article out, an item held) | — | as before |

Specials landed in (the 2026-12-28 playtest's Falcon Punch, Needle Storm, Shield Breaker, Blade Beam, Gyro notes) were not a native's: the
inherited motion's script catch-up dropped its wait debt (claim sm4sh.acmd.inherit-waits), the inherit ended the charge's transient sound
(sm4sh.audio.inherit-transient), and MotionModule 0xB read 1 on a status's first tick (sm4sh.msc.wide-motion-end). Recordings and decompiled
files: the cache drive's scratch/R7-S4-LANDSPEC.
