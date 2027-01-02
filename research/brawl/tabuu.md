# Tabuu: scope of a real boss fight for the "Unlock Tabuu" event

*2026-12-17 (scoping, branch `tabuu-scope`). Read from the user's own extracted Brawl files with `brawltool GAME enemy 58` / `enemyscripts 58`
and one headless run of the existing enemy path; nothing traced against the game. Builds on research/ui/special_events.md "The fight" and
research/brawl/subspace.md (§2 code, §4 roster, §10 script runner, §13 weapon runner, §21 panel). Status words as in research/README.md.*

## 1. Verdict

**Build it, in two tiers, with a go / no-go after the first.** Tabuu is cheap in the way the user guessed: his behaviour is data, not
hand-written code. His attack chooser is 92 AI records with weighted `Switch` tables in his own script archive (three HP tiers of
eight moves), every attack is a subaction script the runner already plays (hitboxes, effects, sounds), and the engine already spawns,
hits and draws one Subspace enemy of any kind (`--pve-enemy brawl:k58` loads and spawns him today, with no code change). That is the
opposite of Master Hand, whose 36 states are 2300 lines of hand-written C (research/melee/boss.md). What is not cheap: the runner
does not yet make him *act* (he idles in status 7 and the picture is wrong), four of his attacks need mechanisms the enemies never needed
(the chain grab of a fighter of any game, the Off Waves, the wing / bracelet projectiles through `wnemTaboo`, the giant form), and the
event needs a boss rule set around him (HP bar, no flinch, Down, defeat, win / lose). Minimum fun fight about 4 agent-sessions; faithful
about 9. If the first tier does not give a fight worth having, cut to the joke at that checkpoint having spent about 4, not 9.

## 2. Files (all in the user's Brawl; none in the repo)

| File | Size | What |
|---|---|---|
| `stage/adventure/420101.pac` | 3,681,632 | the whole fight's level: `420101_1` (the enemy) and `420101_2` (the arena) |
| `.../420101_1` child 116 `EnmTaboo` | 91,680 | script / parameter archive (Sakurai format, 34 subactions, 45 statuses, 23 AI records) |
| `.../420101_1` child 117 `EnmTabooBrres` | 2,961,312 | model (430,464), 14-texture set (491,392), 34 CHR0 motion files (1.5 KB .. 289 KB; the largest is clip 26, `TeleportAttack`), a 2,688 B part |
| `.../EnmTabooBrres` child 1 `ef_taboo` | 473,888 | his effects: EFLS 2.8 KB, REFF 155 KB, REFT 285 KB (same as `effect/enemy/ef_taboo.pac`, 473,888) |
| `420101_2` (arena) | 1,674,871 packed | model 979 KB, collision 6.9 KB, a BLOC with one generator placing him at (40, 30), a 2.2 MB texture set |
| `module/sora_enemy.rel` | shared | `emTaboo` (kind 58), `emTabooParamAccesser`, `wnemTabooProc` (two bullets, each with flight + explosion) |
| `toy/fig/Taboo.brres`, `Taboo2.brres` | 722,560 / 667,136 | trophies (the event's silhouette already uses the first; the second is the "defeated" figure) |
| `menu/msg/adv_enemy_name_en.msbin` | shared | his name. His card / panel are *not* shown by the zako panel (kind 58 is one of the ten never shown, §21) |
| sounds | in the SSE sound banks | ids seen in his scripts: 9860 (teleport), 9863; the rest by `SM_SFX_LOG` once he plays |

## 3. His moves (34 subactions) and what each is

Names from the files, wiki names by the user's list. "Hit" is the count of `06 19` hitboxes in the script; damage is the archive's
base (+ per difficulty D); `brawltool GAME enemy 58` prints all of it.

| Subaction(s) | Looks like (wiki) | Hitboxes (dmg, base) | Needs beyond scripts |
|---|---|---|---|
| Wait, Down, UvAnime, CollarAnime | idle, downed (Down = 361 frames), collar / wing texture animation | none | UvAnime / CollarAnime are 0-frame material animations (UV scroll), not run |
| TeleportStart / Teleport / TeleportEnd / DiveTeleport | the teleport (60 + 40 + 90 frames); sound 9860 | none | the goal position (AI "ArriveGoalPos", kinetic goal records) |
| TeleportAttack | teleport-in strike, 4 hitboxes on bones 108 / 72 | 8 + 1.6 D, angle 105, frames 90..250 | none (plain hitboxes) |
| RushAttack, RushStart | the charging dash (TransN 1.6 a frame) | 25 + 2.9 D, angle 60, bkb 115 | kinetic push (supported in kind) |
| ArmBlade | the wing / arm blade swing (420 frames, TransN 0.6) | 24 + 2 D, 18 + 1.8 D, radius 9 .. 10, 4 hitboxes | none |
| Boomerang | the boomerang throw, out and back (two 18 radius hits 24 + 2 D, 20 + 1.5 D) | | `wnemTaboo` weapon (flight and return) |
| ChainStart / 2 / 3, ChainAttack / 2 / 3 | the chain: seizes a fighter and throws it. 3 variants, 20 + 2.5 D at frames 135..138 | plus 5 Catch Collisions (`06 0A`), 3 Catch terminators (`06 0D`), a Throw Applier (`06 0F`), `65 28` (set position) x4 | **a fighter of any game must be catchable by an enemy**: new |
| CannonStart / Loop / Attack | the aura beam: radius 6.5 hitbox 470 units ahead, 1% + 33 + 3 D | | a beam: two long hitboxes; the loop frames |
| MachineGun | rapid bullets: five hitboxes growing in radius (10 .. 50), 3 + 0.5 D, windows 60..200 | | `wnemTaboo` bullets (descriptors, 4 of them: IC 44063..44066) |
| OffWave | **the Off Waves**: three pulses (frames 140, 181, 223), radius 499 hitbox, 55 + 8 D %, bkb scaled by D | 55 + 8 D | arena-wide hitbox; who can escape it (the flags `00030e80`, ground / air bits, not decoded) and the full-screen effect |
| SparkBit | the spark bits / bracelets: 5 hitboxes (bones 49, 55, 61, 16), 12 + 1.8 D and 16 + 1.8 D | | `wnemTaboo` bullets (spawned 65 0E) |
| CometAttack | comet shots (no hitboxes of its own: it spawns weapons, `65 0E` 44064..44066) | | weapons |
| SplitAttack | a 130 wkb, 24 radius hit at frames 89..90: Tabuu's split | 10 + 1 D | the "split" (clones?): not read |
| GigantStart / Loop / Move / Attack | **the size change**: grows to the giant form, moves (TransN 0.94), then 6 hitboxes of radius 0.05 at +-120 offsets on bones 97..100 (the wings / hands), 16 + 2 D, angle 75 | | scale / VIS0 (the giant form currently washes out to white and cyan and fills the screen), large camera range |
| DiveStart1 / 2, DiveAttack | the dive from above (TransN 0.85) | none of its own | a kinetic goal and the camera |

The hit boxes are the archive's own: 42 `06 19` events across 13 subactions. The "big hand swipe" in the user's list is most likely
`Gigant*` (the giant arm sweep) or `ArmBlade`; "golden bracelets" are `SparkBit` / `Boomerang`; this mapping is by name and geometry only,
to be settled by watching the Dolphin frames or the wiki (no recording of the fight exists: special_events.md lists it as the first work item).

**Phases.** The AI records are three branches by `IC-Basic 1026` (compared against 30 and 60, with the HP percent a likely reading:
claim to settle): `>60`, `30..60`, `<30`, each selecting a different weight table (`IC-Basic 44041..44052`, from the parameter data), so
he is more aggressive and uses more moves as his HP falls. There is no scripted cutscene phase change in the archive other than the Gigant
form (status 16..18 and AI record 20 / 21 -> statuses 20, 37), which the 30% / 60% test may gate. He is not a fixed-script boss.

## 4. What the existing runners cover

**Spike (run, headless):** `smashengine --quick --game brawl --fighter mario --fighter2 mario --pve-enemy brawl:k58 --pve-count 1
--games brawl --log-dir DIR --headless --shot-at 60,200,400,700,1000,1400 --quit-at 1500`, with `SM_ENEMY_LOG=1`. No code was changed
(the `kN` name path of §14 already accepts any kind; `emTaboo` is in `brawl_enemy_acc.c`'s table and `420101` in the level table).
Result: he spawns (log: `pve: 1 of 1 Subspace enemies in play: k58`), enters status 7 at tick 211 and **stays there for the 1500
ticks**; AI record 16 fires hundreds of times (slots 0 / 2, to status -1) and nothing follows: the weighted exec writes `LA-Basic 6`
(the status to take) and an `02 02` transition term, but no term ever fires (no "term" line in the log), and nothing is drawn on screen
(`/tmp/smashengine/ui5/tabuu/spike_k58_t400.png`: two Marios, no Tabuu). This agrees with special_events.md ("his AI records run every
frame and choose nothing"). It does *not* mean the chooser is deep: it is the same switch / term mechanism the Primid's record 62 already
runs (§10); the cause is one of: the requirement the term waits on (reqF = 0x0F), the status numbers he picks (his statuses are not
numbered like the subaction list), or the target slot (his AI's slots `0..3` = the fighters; the record mask `00f` for his attack records
vs `010` for his own). A small, local fix; not found in the hour.

**Commands by event group** (his 34 subaction scripts, static count over `enemyscripts 58`, 551 commands excluding waits, calls and
returns; "run" is from reading `brawl_enemy_psa.c`'s dispatch, not an instrumented run):

| Group | Count | Runner |
|---|---|---|
| graphic effects `11 00/01/02/03/05` | 316 | run (effects on bones are the "not run: stand at the root" divergence) |
| sounds `0A xx` | 75 | run |
| screenshake `1A xx` | 49 | cosmetic branch, passes through |
| hitbox create / delete `06 19, 06 03, 06 04, 06 1A` | 60 | run (19 / 03 / 04); `06 1A` not |
| variables, if / and, switches | 13 | run |
| weapon spawn `65 0E` | 5 | the weapon runner exists (§13) but `wnemTaboo`'s procs are not ported |
| hurtbox `06 05` | 8 | not run ("the hurt part" is next-work in §13) |
| catch / throw `06 0A, 06 0D, 06 0F` | 11 | **not run, no mechanism** |
| `65 05 / 07 / 25 / 28` (position / value setters) | 11 | not run |
| `6E 00` messages to weapons | 3 | the catch message 5101 is handled; 5103 receivers not |

About 93% of the commands (512 / 551) are inside what is run; the 34 that are not are the same ones that carry the chain, the weapons
and the hurtbox. By *attack* rather than by command: of 14 attack families, 8 are plain hitbox scripts that need only the AI to start them
(ArmBlade, RushAttack, TeleportAttack, SplitAttack, Gigant, Dive, Cannon, OffWave's box), 3 need the weapon proc (Boomerang, MachineGun,
SparkBit / Comet), 1 needs the catch (the three Chains), and 2 need new geometry (OffWave's arena-wide effect, the Gigant scale).

**Native (C++-side) behaviour not in the scripts**, in the §4 cost classes:

| Item | Class | Estimate |
|---|---|---|
| attack chooser fires and transitions (the spike's blocker) | existing mechanism, local fix | 0.5 |
| boss kinetics: teleport goal positions, the kinetic energies of types 24 / 2 that §10 lists as "not run", `ArriveGoalPos` | W-sized | 0.5..1 |
| hurtbox: his `06 05` parts and a body shape for being hit (the enemies' fitted 9 x 15 box is wrong at his size) | W | 0.5 |
| boss rule: no flinch, a Down state at the HP tiers, `CommonDyingFigureProc` (his death turns him into a trophy figure), a defeat hold | the Master Hand's `no_kb` + phase, reused | 1 |
| `wnemTabooProc`: two bullet kinds with flight and explosion, the boomerang's return, the catch message | S (the §13 runner, one more descriptor set; accessor offsets already read: `kAcc_Taboo_*`) | 1 |
| the chain: an enemy catches a fighter of any game, holds, throws it with a velocity and the `65 28` setposition; the fighter must be pinned and released | **new** (no enemy catches yet; the fighter side: a "held by" state for 5 games' fighters) | 1.5..2 |
| Off Waves as a weapon: a screen-sized hitbox with a hit rule (can the player jump / shield it?), its screen-filling effect, camera shake | new, but a single hitbox | 0.5 |
| Gigant: scale, VIS0 (parts shown), model materials; his picture (14 textures, collar / wing UV anims, the washed-out colours of the spike) | looks | 1..2 |
| camera: the boss's arena camera range (`cameraRangeSet`, `Camera.isLocked` returns false today) | | 0.5 |
| arena: see §5 | | 0.5 |
| HP bar HUD, win / lose, the event's flow | §6 | 1 |

## 5. The arena

`420101_2` is the fight's own stage: a model (979 KB), a collision of 6.9 KB, one generator that puts him at (40, 30). Not read in
detail; the size of the collision suggests a flat platform, and the event's silhouette art shows the final-boss void backdrop. An
existing stage can stand in: `sevent_launch` already picks Final Destination (a flat platform with blast zones), and the Great Maze-style
Subspace backgrounds are not needed. Importing the real arena is half a session (a stage from a `.pac` level file via the existing
Adventure level reader: `brawl_adv_level_open` reads the BLOC and the models); not in the minimum tier.

## 6. Fight rules, HP, ending, netplay

- **HP.** Parameter word 0 = 220, word 1 = 50 scaled by a difficulty-table entry; the runner reads 235 at difficulty 2 (special_events.md).
  Each hit comes off; at zero he enters his dying status (AI record 0 / 1 -> status 0 or 41, the figure death). Hits take his HP, not
  his percent (§9). The zako panel never shows him; the bosses' panel `InfAdvBoss*` is not decoded. The minimum fight reuses the Master
  Hand's HUD bar (`app/hud.c draw_boss`: name, bar, number), the full one decodes the game's panel.
- **Ending.** The precedent is `game_decided` in fsession.c: a boss `phase` (fighting, defeated, over) decides the match when the
  boss's defeat has played out (the players win) or no player is left (they lose). Tabuu needs a sibling of `melee_boss_phase` over the
  enemy entity (its dying status ends: the figure, the hold). Both of those are synced; it changes `game_decided`, so
  `NETPLAY_BUILD_ID` is bumped when it lands.
- **Special-event flow.** Challenger screen (done) -> the event's launch hook (`sevent_launch`, sevent.c:150) starts a match whose
  `MatchKey.enemies` list holds kind 58 (`pve_enemy` already carries 32 kinds, so no match-key field is added) on the stage -> the
  boss rule -> the results; on a win the event marks Tabuu unlocked (the unlock's own persistence is the event layer's, not this
  fight's).
- **Netplay.** Synced and deterministic like the other enemies: a `BrawlEnemy` article in the World snapshot. One body, up to four
  live weapons, plus his effects (presentation, not synced); well within the entity cap (the zako runs use a dozen). Risk: the
  chooser's random draws must come from the synced RNG (they do for the other enemies: the level-D draw `m41:6ad8`).

## 7. Estimate (agent-sessions)

**Tier 1, "minimum fun fight": about 4 sessions.** He appears at the right scale, stands, chooses from his own weighted table, and uses
the eight plain-hitbox attacks (ArmBlade, Rush, TeleportAttack, Cannon, Gigant, Dive, Split, Teleport) plus the `OffWave` box; real
hurtboxes; HP bar; no flinch; Down at the HP tiers; defeat and win / lose; Final Destination as the arena; no chain, no bullets (the
chooser skips unimplemented attacks by clearing their records), no trophy death. Sessions: (1) make the runner act, kinetics, hurtbox,
the picture of the normal form; (2) boss rules, HUD bar, event flow, end; (3) Gigant form and the Off Waves; (4) test, netplay,
balance, a Dolphin-frames check of the move timings, the one screenshot per attack.

**Tier 2, "faithful": about 9 sessions** (the earlier note's 6..9 rounds agrees at its upper end): tier 1 plus `wnemTaboo`'s bullets
and boomerang (1), the chain and the cross-game catch (2), the real arena and camera (1), the figure death, the second trophy, the
full-screen effects, materials and UV animation (1), a Dolphin trace of the fight to fit what is inferred here (the HP tiers,
the Off Waves' flags, the hit reactions) (1), and the bosses' HP panel (0.5).

**The joke tier, for comparison: 0.5 session** (the challenger screen, then an ordinary match or a gag result screen; none of this file's work).

## 8. Risks and unknowns, riskiest first

1. **The chain: a fighter caught by an enemy.** No enemy catches today; it must pin fighters of five games, so it needs a "held" state
   in each game's module or a shared one (the §5 cross-game layer has the hit path, not a hold). The cost is the widest. Cut it from
   tier 1.
2. **The Off Waves' rule.** A radius-499 hitbox at 55% x 3 pulses in the data; how a player avoids it (jump, shield, being up high)
   is the flags `00030e80` and the hit's air / ground bits, plus any extra native check (the module's `wnemTaboo` or `emTaboo`
   processing). Unread. A fight where it is unavoidable is not fun, and one that is trivially avoidable is a bug.
3. **The picture.** The Gigant form washes out to white / cyan and fills the screen; materials and UV animations (collar / wing) are
   unrun; his silhouette is already right in the event screen, so the model loads. Expect most of the polish time here.
4. **The weighted chooser is untested end to end** (the spike did not move him): it is the same machinery as the Primid's, so low
   risk, but the HP-tier reading (IC-Basic 1026) is inferred, and the three tiers' weight tables (IC 44041..44052) come from the
   parameter data and have not been printed.
5. **No recording of the real fight**: timings and the order of attacks are not checkable until one exists (a Dolphin
   `--adventure 9000 --adventure-level 42010100` run is untried, special_events.md; the probe's player stands still, so it would show
   his own attack cycle, which is what is needed).
6. Smaller: the boss's camera range (`Camera.isLocked` false: the camera is the normal match one, and his giant form is larger than
   its default framing), two-fighter and four-fighter balance (his HP by player count: the game used a fixed one), and the sounds
   (ids are in the scripts; whether the bank is imported for the 420101 level is unchecked).

## 9. Recommendation

Build tier 1 (about 4 sessions), then decide on tier 2 by playing it. The reason is the data/code split: tier 1 is mostly closing
existing gaps in the shared enemy runner, which also pay for the Subspace mode's other bosses; the joke is cheap but throws away the event's headline. The failure mode to watch is the picture and the Off Waves: if tier 1 session 1
(he acts, is drawn right and the Off Waves are fair) goes badly, cut to the joke then.

## 10. Tier 1: what is built and what is next (2026-12-17)

**Built** (branch `tabuu-t1`, NETPLAY_BUILD_ID 0x2D9):

- **The blocker** (status 7 forever): the runner kept 40 switch tables (`BEN_SW_TABLES`), and every one of his choosers is a
  `Switch 1000 IC-Basic 44041..44056`, so `sw_pick` returned -1 and no transition fired. Now 72. Not the terms, the numbering,
  the slot mask or IC 1026.
- **The picture**: drawn once his CLR0 `EnmTabooCollarAnime` colours his additive materials (claim brawl.tabuu.look), with each
  motion's VIS0 showing only that motion's parts (the blade, wings, cannon...). The normal form looks right. The giant form
  (GigantStart..Attack, statuses 25..28) is drawn at the stage's depth and fills the view: **cut from tier 1** (status 25 is
  turned into his TeleportEnd; `SM_TABUU_ATTACK=25` still shows it).
- **Points**: 65 1E / 1F / 20 warp him to his point records (IC 44012..44040); see tier 1b for the stage mapping (claim brawl.tabuu.points).
- **IC-Basic 1026** = HP percent (claim brawl.tabuu.hp-percent): his HP tiers pick his weight tables.
- **Boss rules**: HP 220 + 50 D at the Great Maze's row and tier (455 on Normal; claim brawl.tabuu.hp); no reaction to hits
  (claim brawl.tabuu.no-reaction); kept inside the blast zone; never respawns. Defeat runs his own record 3 -> 39 -> 40 Down -> 0.
- **The tier-1 cut**: entries of 44048..44052 that lead to the chain (36), SparkBit (24), Boomerang (30), MachineGun (31) and
  Comet (38) carry no weight.
- **Shield damage**: the enemies' 06 19 value argument 23 is the shield damage (claim brawl.enemy.hitbox-shield), now on every
  enemy hitbox. The "00030e80" flags of section 8 are our importer's own (ground + air, the hit sound), not the game's.
- **The match**: the event's `sevent_launch` sets `MatchDesc.pve = SM_PVE_TABUU` on Final Destination; `brawl_pve_step` brings
  him in on the first tick of play; `brawl_boss_phase` (FIGHT / DEFEATED / OVER) decides the match with every-player-out;
  the HUD's boss bar shows "TABUU" and his HP; both cameras take him as a subject.
- **Test**: `frontend_enemy` row `tabuu` (`SM_ENEMY_ONLY_TABUU=1`): he comes in, 5 attack families in 4000 ticks (ArmBlade,
  Dive, TeleportAttack, Off Waves, Cannon), hurts the fighter, takes a hit without a reaction, a 300-tick resim is
  byte-identical, a forced defeat plays out (DEFEATED, then OVER 454 ticks later) and he stays gone.

**The Off Waves.** The data: 55 + 8 D damage (73 by this formula; 92% measured on Brawl's Mario, see tier 1b), angle 361, kbg 35 + 4 D, three 5-frame pulses (140, 181, 223),
radius 499, ground and air, shield damage 20. SSBWiki: avoided by a spot dodge, a timed roll or air dodge; Brawl's intangibility
is the shared hit layer's, so a dodge should already avoid it (not tested here). A full shield (50) breaks under one pulse
(73 + 20). Players who do nothing go from 0% to ~180% and are KO'd: fierce but the game's own design.

**Built in tier 1b** (branch `tabuu-t1b`, NETPLAY_BUILD_ID 0x2DA):

- **His hurt parts, from his data.** His archive's `HitDataSet` section opens with a {list, count} pair of hurt parts in the
  fighters' misc-section hurtbox format (0x20 records: offset, stretch, radius, bone in the flags' high bits): 10 capsules on
  WaistN (r 6.5), HeadN (3), both shoulders and arms (4.5), both legs and knees (5). The loader poses them through each motion
  every 2 frames (`brawl_enemy.c pose_hurt`, the TransN held as the blows' tracks are, times his model scale 1.2) into the
  match arena (`BrawlEnemyData.hurt_at`); `brawl_art_enemy.c place_hurt` lerps between samples, writes them into the entity's
  hurtboxes (debug shapes draw them) and sizes his piece to their box. The core's piece test gained `PieceRules.reach` (a finer
  shape than the box: his capsules, `sm_piece.c`) and `piece_set_size`. The format is read from the fighters' and the bone
  names fit (claim brawl.enemy.hurt-parts, inferred). Every other enemy keeps its fitted box: their rows are unchanged.
- **Intangibility.** 06 05 (whole body), 06 06 and 06 07 (one part) run for him, reset at a status change unless the status's
  word 3 bit 7 keeps them (the fighters' rule). He can't be hit during TeleportStart, the Dive, the Off Waves, GigantStart and
  his Down (claim brawl.tabuu.intangible).
- **His effects.** Graphic file 0xC1 is `effect/enemy/ef_taboo.pac`; it had no bank, so every effect of his was dropped.
  Now the Off Waves' red rings, the teleport flashes and the cannon draw (claim brawl.tabuu.effects).
- **Points on Final Destination.** x is scaled so his arena's floor ends (+-128) land on the stage floor's ends (FD +-86.9,
  x 0.679: +-95 -> +-64.5, +-65 -> +-44.1, +-40 -> +-27.2); y is one to one above the floor's top (`brawl_enemy_psa.c en_arena_map`).
  Before this, his +-128 points were past FD's edges.
- **Camera.** The Brawl match camera and the debug camera frame his posed parts' box (`brawl_enemy_extent`) plus a margin,
  not a fixed 40 x 55 box (presentation).
- **The dodges.** Brawl's spot dodge, roll and air dodge set the whole body intangible (state 2), and the shared hit layer
  skips it, so they avoid a pulse with no fix needed. Test `tabuu dodge`, with each dodge begun 4 frames before a pulse:
  standing took 92 / 92 (KO'd before the third); a spot dodge 0 / 0 / 0 at every lead from 2 to 8; a roll 0 / 0 / 0 from lead 4 (hit at 2 and 3);
  an air dodge avoids the pulse it was timed for (Mario's lasts 44 frames from a jump, so it can't be redone for the next pulse
  41 frames later). Dev demo: `--demo-tabuu` (P1 spot-dodges every pulse, P2 stands).
- **Not in the data: a Down at the HP tiers.** His AI records compare IC-Basic 1026 with 30 / 50 / 60, but only to pick his
  attack tables (records 12, 13, 15, 17). The 1026-vs-IC 4000 test in the damage records leads to 65 23 (IC 24000), a reaction
  flag, not a Down. His only Down is the defeat's (record 39 -> 40).
- **Fight feel** (test `tabuu play`: Brawl's Mario on Normal stays on FD, walks under him and jabs / smashes / up-airs; seed fixed):
  no dodging: defeats him (455 HP) in 213 s, 3 KOs, 597% taken; spot-dodging the pulses: 148 s, 2 KOs, 412% taken.
  In 60 s, 69 (no dodge) / 141 (dodging) of his HP. His attack mix over 6 minutes, by status count: TeleportAttack 32..34
  (6 each), Wait / move, ArmBlade 17 (4), Dive 19 (1), 22 / 23 (2 / 4), Off Waves 29 (3), Split 35 (2). A pulse does 92% to
  Mario, so two pulses KO. That fits the game's reputation: the Off Waves are the fight.

**Next (tier 2, about 8 sessions):**
1. The giant form (statuses 25..28: scale at depth, its own camera; his parts' 06 07 is already run).
2. Bullets and boomerang, the chain (36), SparkBit, MachineGun, Comet (the tier-1 cut's weights).
3. The real arena (420101_2's collision) instead of the mapping onto FD; materials / UV.
4. A Dolphin recording of the fight: attack timings and order (section 8.5), the Off Waves' damage on Normal (our 92%), whether
   the hurt parts match the game's.
5. The second trophy and figure death. HP by player count stays the game's fixed value.
6. The other level enemies' own effect banks (only ef_prim 0xB2 and ef_taboo 0xC1 are mapped).

**Tier 2** stays about 8 sessions: the giant form (scale at depth, its own camera; 1), bullets and boomerang (1), the chain (2),
the real arena (1), materials / UV / effects (1), a Dolphin trace (1), the second trophy and figure death (1).

## 11. Tier 2 part A: the game's recording and his attacks (R9-TABUU-A, 2026-12-20)

**The recording.** The Dolphin probe reaches the fight with `--adventure-level 2a010100` (420101.pac; the level's step is 406,
so the probe's step search now runs past 256). Sonic is alone; `BRAWL_PROBE_ADVKEEP=X,Y,R` puts him back in a Fall at (X, Y) when
he strays past R and zeroes his damage after it is logged, so the fight runs on for its whole length; `BRAWL_PROBE_EMHP=F:HP;...`
sets the enemies' LA-Float 1 at a level frame to reach his HP tiers. The recipe (the trace's frame is about the field less 3400):

    BRAWL_PROBE_ADVKEEP=0,40,170 BRAWL_PROBE_EMHP=12000:250;26000:120 BRAWL_PROBE_EMWEAPONS=1 BRAWL_PROBE_EMHITS=1 \
    QT_QPA_PLATFORM=offscreen python3 probes/dolphin/run_probe.py --iso BRAWL.iso --inputs tests/brawl/fox_movement.txt \
      --adventure 44000 --adventure-level 2a010100 --adventure-every 10 --no-music --config SYSCONF.IPL.AR=False \
      --frames-out DIR --dump-audio DIR/audio --out DIR/game.jsonl

A game over and continue lowers his level (D 4.7, 4.3, 3.9 ...): keep the fighter alive rather than let it die. Waits of 110..139
frames in statuses 3 / 6 happen only while the fighter is dead (no target).

**Timings (rec2, frames per status, Normal):** Wait 11: 127..188 (median 146); TeleportStart 12 / 15: 59; Teleport 13: 117 (three
39s); TeleportEnd 14 / 16: 89; ArmBlade 17: 243..266; Rush 18: 138..161; Dive 19: 56..112, 20: 40, 21: 151; 22: 39; TeleportAttack
23: 360; SparkBit 24: 350..370; Gigant 25: 60, 26: 101, 27: 46, 28: 274; Off Waves 29: 360; Boomerang 30: 267..313; MachineGun 31:
304..322; Cannon 32: 180, 33: 46, 34: 156..216; Split 35: 320; Chain 36: 189; Comet 38: 260. Ours matches the motion rates at D 4.7
(ArmBlade 250, Rush 143, the Teleport 3 x 39).

**Picks by HP tier (rec2, attack statuses):** above 60%: teleport 7, Dive 2, SparkBit 2, Boomerang 2, Off Waves 2, ArmBlade 2,
Comet 1, Cannon 2, TeleportAttack 1, MachineGun 1, Rush 1. 30..60%: teleport 13, Off Waves 3, Dive 2, Comet 1, MachineGun 2,
ArmBlade 2, 22: 2, Cannon 2, Rush 2, SparkBit 1, Boomerang 1. Under 30%: Chain 2, Cannon 3, Off Waves 3, Rush 2, teleport 8,
MachineGun 3, ArmBlade 2, SparkBit 1, Dive 2, 22 / 23: 1 each, Boomerang 1.

**Damage to Sonic (Normal, then after the level-up):** Off Waves 92 -> 99 (pulses at motion frames 140 / 181 / 223); ArmBlade 33 /
35; Rush 38 / 40; the Dive's throw 43 / 45; TeleportAttack 15 / 16; SparkBit 44 (20 + 24), 27 / 28 (24 + 3); Gigant 25 / 27;
Cannon 47 / 49; Split 32 / 34; Boomerang 33 out, 27 back; MachineGun 5 a hit; Comet 41.

**Built:**

- **The level-up** (claim brawl.tabuu.level-up): 65 23 sets his difficulty and D; his damage records 4..7 run it once he is under
  55%, D 4.7 -> 5.5 on Normal. Section 10's "a reaction flag, not a Down" was this. Test `tabuu level`.
- **SparkBit** (claim brawl.tabuu.sparkbit-place): 05 09 places him under the target; a boss below the floor's top is not landed;
  blows carry their hit group (claim brawl.enemy.hit-groups), so the body and a bracelet land together (ours: 27 = 24 + 3 on Mario).
- **Whole blow tracks**: his blows longer than 16 frames (the Boomerang's 267, ArmBlade's, the Off Waves') are posed every frame
  (`BrawlEnemyHurtOut.ltrk`), and a repeated id takes its latest definition with its own damage each frame (the Boomerang 33 out,
  27 back, its places within about 6 of the game's).
- **TransN paths** (claim brawl.tabuu.transn-path): ArmBlade swoops down and up as in the game; its blows sit within about 6 of
  the game's relative to him.
- **Rehit and attacker hitlag** (claim brawl.enemy.rehit): MachineGun hits every 5 frames plus its hitlag (game: every 7).
- **The cut** now keeps only the chain and Comet out; SparkBit, the Boomerang and the MachineGun (with its bullet, descriptor
  IC 44064) are picked.

**Left:** the catch (the Dive's cling and throw, the chain: divergence brawl.tabuu.catch); Comet's strike (divergence
brawl.tabuu.comet); the reach of his attacks on FD, where his arena is missing (divergence brawl.tabuu.arena-reach; the arena is part B's, section 12).

## 12. Tier 2 part B: his arena, the giant form, the ending (2026-12-20)

Compared against Dolphin recordings of level 420101 (the probe's `--adventure-level 2A010100`, step 406 of the adventure;
raw recordings and frames stay on the cache drive, not in the repo). The probe's new switches: `BRAWL_PROBE_EMSET=F:K:ID=V,..`
writes an enemy's work variables at level frame F (Tabuu's HP `0x11000001`, the LA-Bit 0 death flag `0x12000000`),
`BRAWL_PROBE_ADVHEAL=1` keeps the fighters at 0%, `BRAWL_PROBE_ADVBOX=L,R,B` (named `ADVKEEP` on the R9-TABUU-B branch; part A's `ADVKEEP` is the circle's) puts a fighter who leaves x L..R or falls under B
back at (0, 30). The adventure step scan now runs to 600 (Tabuu's level is step 406).

**The arena (item 3 of section 10).** `adv/420101` is a Brawl stage of its own (content index `MATCH_BRAWL_STAGE_TABUU`, label
SUBSPACE): stage/adventure/420101.pac's collision (8 lines, floor -107..107 at y 0), spawns, blast zone (L -320, R 320,
T 240, B -140), camera range and model. It is offered only by the Tabuu event (`session_stage_event_only`: not in the stage
select's strip, kept by the picks). On it his 65 1E points are taken one to one (claim brawl.tabuu.points), he comes at his
generator (40, 30.01) facing left, and the dead area doesn't hold him (his giant form lies past it). The game starts him in
status 11 for 141 frames (a stand-by that the level's trigger ends), then 5 for 4 frames, then 15. Our status 11 never ends,
so he starts in 7, which goes to 15 at once (divergence brawl.tabuu.stand-by). Not done: the stage's materials and UV
animation (SRT0), and the level enemies' other effect banks.

**The giant form (item 1).** It now runs on his arena (on another stage it stays cut to a teleport). Against the game's
trace (HP set to 180, statuses 25..28 from frame 4207):
- 26 GigantMove warps to point 29 (-580, -315), under the floor (ours used to put him on the floor), and its TransN carries
  him to x -444.39 in 101 frames. The travel is the model's TransN at his model scale (1.2: 113.0 units -> 135.6). A -z travel
  goes backward: 28 GigantAttack backs away to x -577.52 (TransN -112.3 along z). Ours matches both to 0.01 (claim brawl.tabuu.giant-move).
- 27 lasts 53 frames and 28 lasts 276 frames in the game; ours lasts 53 and 274.
- The beams are lines: four 06 19 hitboxes (bones 97..100, size 0.05, value argument 43 set) whose hit part runs from the
  bone to the offset's end 105..125 units away (the probe's pos_prev is the bone, held all along). Two sets: frames 0..72
  and 72..169. Their bones lie where the game has them only with the moving motion's TransN at rest (GigantAttack holds it at
  (-412, -312) from frame 0). Over 844 beam-frames the ends are within 0.48 units (median), 1.04 (90th percentile), 18.5
  (worst, the last frame) of the game's (claim brawl.tabuu.giant-beams). Damage 16 + 2 D (25 at the trace's level). A
  standing fighter takes one hit (25%), as Sonic did in the game.
- Not done: the camera. The game's camera frames the giant at its left limit with the stage's right end cut off. Ours stays
  centred and zoomed out (the hurt parts' box is clamped by the camera range). The probe's camera sidecar writes nothing
  in adventure mode. Divergence brawl.tabuu.giant-camera.

**The ending (item 5).** The game's defeat, with the death flag set at frame 300: Down (40) at point (0, 40) at once; its
motion runs 0..23, stops 63 frames, runs at a quarter for 62 frames, then on to 359, where he vanishes at frame 771
(effect 0xC10015). No trophy or figure appears in the arena. The level ends (scMemoryChange) at 917, then scAdvResult, the
movie and the ending scenes. Ours runs his motion with the same stop and slow-down (the game stops and slows the whole scene:
divergence brawl.tabuu.defeat-scene), deletes him at its end and ends the fight 146 ticks later: 620 ticks after the blow
against the game's 617 (claim brawl.tabuu.defeat-timing). The loss: after the fighters' last stock he goes to status 6
(about 139 frames) and the game shows scAdvGameover. Ours also enters 6, and the event's loss is the match's.

Tests: `frontend_enemy` row `tabuu arena` (the spawn, the giant's three places, the beam's hit, the defeat's 600..640).

## 13. Parts A and B joined (TABUU-JOIN, 2026-12-20)

The two branches were built side by side and joined in one place each:
- **One track loop** (brawl_enemy.c pose_blows): a blow is posed every frame of its whole time; its first 16 frames go in
  `BrawlEnemyHb.trk`, and a Tabuu blow longer than that, or any line, goes whole into the long-track block (part A's
  `ltrk`). A line keeps its bone's places after its own there (part B's `org`), and is read between the motion's frames by
  a straight line (part B's sparse 16 samples and `tstep` are gone). Every moving motion's blows are posed with TransN at
  rest (part B's rule; part A did the same for Tabuu).
- **One travel**: Tabuu's moving motions follow their whole TransN path (part A) with part B's scale and sign rule (a z
  travel keeps its sign), so GigantMove / GigantAttack reach -444.39 / -577.52 as before; GigantAttack runs 275 ticks (the
  game's 276, part B's 274): his hitlag at the beam's hit (part A).
- **Lines hit once** though their rehit is 15 (the trace's one hit; inferred, claim brawl.tabuu.giant-beams).
- The probe keeps both: part A's `BRAWL_PROBE_EMHP` and `BRAWL_PROBE_ADVKEEP=X,Y,R` (the circle), part B's
  `BRAWL_PROBE_EMSET`, `BRAWL_PROBE_ADVHEAL` and its box, renamed `BRAWL_PROBE_ADVBOX=L,R,B`; the adventure step scan runs to 600.
- Checked: on Final Destination the joined build's Tabuu places, statuses and hitboxes equal part A's tick for tick in every
  `tabuu` row but his defeat (part B's timing) and his ground flag on the first tick of a warp (part B's floor lookup after a 65 1E); on his arena the beams
  lie within 0.23 (median) of part B's.


## 14. His effects: inventory and what is drawn (R10-TABUU-FX, 2026-12-20)

Taken from his subactions' graphic events (module 0x11, tables 13 / 15) and the game's own effect log
(`BRAWL_PROBE_FX=ec`, level 420101: a whole fight, and a defeat with the death flag set at frame 300), then compared with
our headless captures (`SM_SHOT_WORLD_TICK`, `SM_TABUU_DEFEAT_AT`). Ids are ef_taboo (0xC1) unless written 0x103 (ef_advcommon).
Every scripted request of his plays in ours ("0 not played" in a whole fight and in the defeat); the gaps were in his
model's material animation and in the scene's own (code-requested) effects.

| Effect | Where it comes from | Game | Ours | Notes |
|---|---|---|---|---|
| Body shimmer, wing and flare colour cycle | CollarAnime CLR0 (300-frame loop: EnmTaboo_Flare, WpnSplitBodyFlare colour) and UvAnime SRT0 (120-frame loop: Body, Core02-04, CoreSP02, Flare, WingUVs, WpnCage/Cannon/Chain/Rush/SplitBody/SplitBodyFlare) | always running | **built here**: both loops run on the world clock (before: CollarAnime's frame 0 only, no scroll) | material animation is the "passive" look; claim brawl.tabuu.material-anim |
| Motion CLR0s (alpha) | ChainAttack/2/3, ChainStart/2/3, DiveAttack, DiveStart1/2, DiveTeleport, Down, OffWave, RushAttack, RushStart, SplitAttack, TeleportStart | run with the motion | **built here**: the motion's CLR0 runs at the motion frame over the loops | Down: body and flare fade in and out (the defeat's flicker and dark silhouette); TeleportStart: flare out by frame 40; SplitAttack: WpnSplitBody alpha 0 until 100, then 255 until 280 (the copies' visibility) |
| Wait aura C1001E PtcTabooWait | Wait (29) t13 f0, bone 17 | seen in each status-11 Wait (frames 92..233, 1416..1558, 4461.., 5895.. of the fight) | plays when he waits; ours rarely enters 11 | his AI (divergence brawl.tabuu.stand-by); not presentation |
| Teleport lines C1001A (bone 40 / 18) + C1001F (bone 17) | table 15 f0 of nearly every subaction, and at its end | yes | yes | lifetimes 49 / 73 |
| Arm blade glow 1103 + C1000D / C1000C | ArmBlade t13 f144 / 159 on bone 132 | yes | yes | |
| Boomerang C1000E / F (111), C1000D (bone 8, rot 180), C10020 | Boomerang | yes | yes, placed and turned as the game (capture beside fight frame 5112) | |
| Cannon C10005 (17, scale 2), C10020 / 21 | Cannon | yes | yes | |
| Chain C1000D / C1000E / C1000C | Chain* | yes | yes | |
| Dive C10013 (11, 12), C1000E / F, C10014 (40) | Dive* | yes | yes | |
| Gigant beams C10011 (98 / 100), eyes C10012 (97 / 99) | Gigant* | yes | yes | |
| MachineGun C10006 (108, rot 90), C10002 (72), C1000E / F | MachineGun | yes | yes | its sound tail belongs to R10-TABUU-ATK |
| Off Waves C10004 (17), C10002 (40), C10015 (17, y 5.5) | OffWave | yes | yes | |
| Rush C1001F (1.5, rot 90), C1000D | Rush* | yes | yes | |
| SparkBit C10016 (18), C1000E / F / 10 (49 / 55 / 61) | SparkBit | yes | yes | |
| Split C10002 (40), C10003 (28 / 37) | SplitAttack | yes | yes | copies' alpha from the CLR0 above |
| Teleport attack C1000B (108 rot 180 / 72), C10020 / 21 | TeleportAttack | yes | yes | |
| Defeat flashes C10020 (world) | Down f21, 30, 70, 120, 180 (+ quakes 1A) | 322, 411, 481, 531, 591 | yes, same Down frames | the colour of the first wash is a shade more yellow in ours than the game's peach (not chased) |
| Defeat body C10018 PtcTabooDeadBody (follow 18): hibana, sen, wakka rings | Down f21 | 322, lives to the end | yes | |
| Small flashes C10021 | Down f250, 330 | 661, 741 | yes | |
| **Freeze veil 0x1030011 PtcAdvCmnSlowTaboo** (400x300 dark green, colour 20,52,11,200; AdvCommonSlowTaboo_line / _sen / _tama / _thunder) | `stOperatorDefeatBoss::phaseFreezeInit` (lr 0x80966c68), not his script | 324 (Down + 23) | **built here**: requested at Down timer 23 | claim brawl.tabuu.defeat-effects |
| **Slow veil 0x1030010 PtcAdvCmnSlow** (AdvCommonSlow_sen / _tama / _thunder) | `stOperatorDefeatBoss::phaseSlowInit` (lr 0x80966d8c) | 387 (Down + 86) | **built here**: at Down timer 86 | |
| Vanish C10015 PtcTabooDead (bone 40) | Down f355 | 766: a dark flash (flash_Dark) and the green tint; no streak | flash and tint as the game, then a golden horizontal streak (TabooDead_sen, ptc_cmn_lazer 150x1) for ~17 frames and a red line | the game's RAM at 772 has TabooDead_sen with no live particle and no tubu / tama01 emitter; why is not found (divergence brawl.tabuu.dead-streak) |
| Sounds | table 16 of each subaction; Down 9858 (f21, stopped after 320), 9859 (f355) | 321, 771 | yes | |

Captures (scratch, not in the repo): the game's defeat frames in the cache folder `R10-TABUU-FX/defeat`, ours in
`/tmp/smashengine/R10-TABUU-FX/ourdef3` (montage `v/odef3.png`: the green veil, streaks and rings from Down + 24 to + 190).

## 15. The playtest's two attacks (R10-TABUU-ATK, 2026-12-20)

- **MachineGun's rapid fire ran on about a second.** Its script plays 9847 (the rapid fire, a status sound) at frame 59,
  stops it with `0A 06` at frame 212 and plays 9848 at 235. `0A 06` is stopStatusSE (lifted soSoundModuleImpl::notifyEventAnimCmd
  0x80761670, case 6), which our reader ignored, so 9847 held until the status ended, 65 ticks after 9848. Now it stops the
  status group (fighters and enemies both). In the game's recording the rapid fire starts at frame 6700 and fades out about
  23 frames before 9848 (6898); ours now stops 23 ticks before 9848 (tick 560 against 583 in a forced MachineGun). Claim
  brawl.sound.psa-ops.
- **SplitAttack's copies did no damage.** The copies are wnemSimple weapons with no hitbox of their own; the attack's
  `6E 00 03 (2, 5103, 32)` gives them proc 32, under which a copy that ends its 60 frames, reaches the floor (its bottom 10
  over it) or touches a fighter with its 17-radius detect-only collision stops and bursts for 35 frames with a 24 + 2 D
  hitbox (D the difficulty as an integer: 32% at Normal, 34 after the level-up, as rec2). Two bugs hid it: the 6E reader
  matched the wrong code (no message reached any weapon) and the burst block (IC 44067) was not loaded. Claim
  brawl.tabuu.split-bullets. The Comet uses the same burst (proc 34); it stays cut (divergence brawl.tabuu.comet).
- **Every attack against a fighter standing in it** (frontend_enemy `tabuu hits`: forced status, Mario placed at x 0, -40,
  40, -80, 80, the first place hit): ArmBlade 33, Rush 38, TeleportAttack 15, SparkBit 24 + 3 (the game's 44: divergence
  brawl.tabuu.sparkbit-frame), OffWave 92, Boomerang 33, MachineGun 5 each, Cannon 1 then 47, SplitAttack 32, all the
  game's first hits in rec2. The Cannon had never hit near him: its two hitboxes are lines (value argument 45, which we did
  not read), and we put a 6.5 sphere at the far end (claim brawl.tabuu.lines). The Rush's blows run 41 over the floor; Mario
  stands under them (Sonic, who was hit in the game, is taller), so the test holds him 12 up in its path.

## 16. His AI: the order of his attacks and waits, and the Comet (R11-TABUU-AI, 2026-12-20)

Compared with the game's recording rec2 (section 11) over its 40,500 frames, ours on his arena with the fighter kept at 0% and his hit
points set where rec2 set them (`frontend_enemy` row `tabuu order`; `SM_TABUU_ORDER=FILE` writes the sequence).

**How he picks** (claim brawl.tabuu.ai-cycle). Each status names one AI record (its init's `6A 00 n`). After an attack his TeleportEnd
(16) goes to status 2, whose record 11 steps LA-Basic 21 through a fixed cycle of chooser statuses: 5, 4, 6, 4, 7, 4, 9, 3, 5, 4, 8,
4, 7, 4, 10, 3, then again. The choosers are records 12..19:

| Status | Record | Picks (weights above 60% / 30..60% / under 30% of his HP) |
|---|---|---|
| 3 | 12 | Wait 11 / teleport 12 / teleport 12 with LA-Bit 7: 60 30 10 / 40 40 20 / 10 60 30 |
| 4 | 13 | status 3 / straight back to 2: 70 30 / 50 50 / 30 70 |
| 5 | 14 | ArmBlade 17 / Rush 18 / Dive 19 (through TeleportStart 15): 40 30 30 |
| 6 | 15 | TeleportAttack 22-23 / chain 36 / SparkBit 24: 20 x 50 (over 50%), 20 x 30 (50% and under); x: the chain, cut |
| 7 | 16 | Boomerang 30 / MachineGun 31 / Cannon 32: 30 30 40 |
| 8 | 17 | Split 35 / TeleportAttack 22-23 / Comet 38: 20 30 50 (over 50%), 50 20 30 (50% and under) |
| 9 | 18 | Off Waves 29 |
| 10 | 19 | the giant form 25 |

Every switch entry has a weight script that multiplies the entry picked last time by IC 4001 (0; 4002, 0.5, in record 13's tables):
he never waits, or picks the same attack of a category, twice in a row. The Wait (11) lasts a draw of IC 44006 (180 - 10 D .. 240 - 11 D)
and goes back to 2. His first status is that Wait (the game's "stand-by" of 141 frames was its own draw, not a level trigger).

**What was wrong:** the weight scripts did nothing (12 0F Float Multiply and 12 10 Divide were not run), so the anti-repeat rule was
missing; he started in 7 (the Cannon's category) instead of his Wait; each chooser status took a tick (the game's take no frame:
16 goes to 11, 12 or the attack in the frame it ends); the Dive ran its 301-frame motion at speed 1 (the game's type 24 kinetic
record steps it 2.682 a frame: 112 frames without a catch; claim brawl.tabuu.dive-speed); the Off Waves stopped him for 20 frames
of hitlag at each pulse that landed (the game's never do: argument 42 of their 06 19, claim brawl.tabuu.no-hitlag).

**Result** (rec2 / ours, 40,500 frames): status changes 336 / 326 (the game's 10 more are the Dive's catch, 20 and 21), waits 15 / 15
(127..188 / 137..187 frames), teleports 28 / 28, TeleportEnds 66 / 66, attacks 70 / 69; Dive without a catch 110..112 / 110..112,
Off Waves 360 / 360. Before: he waited 12..20 times by the draw (twice in a row at times), 63..67 TeleportEnds, the Dive 300. The
attacks that hit the kept fighter run longer by their hitlag (TeleportAttack 392 against the game's 360..375, the Cannon's last part
208 against 180..216): where the fighter stands differs (Sonic moved in rec2), the rule is the same.

**The Comet** (claim brawl.tabuu.comet; divergence brawl.tabuu.comet). Its five markers (descriptor IC 44066: slot 3, life 0) now
load; emTaboo's place for a slot-3 weapon (m41:6595c) puts the first at the descriptor's bone (132: 29.7 ahead, 40 up) and each next
one from the last by LA-Float 13 (a draw of 20..80) along LA-Float 4 (-80..45 degrees), y held to 0..60. The first marker lands where
the game's does to 0.1 (both recorded Comets); each bursts for 35 frames after 90, 41% to Mario as to Sonic. The game's effect log
plays C1001A twice and C10008 once per marker (their activation script); ours emits the same. Comet is back in his picks (44051 /
44052 entry 2); the chain stays cut (divergence brawl.tabuu.catch).

**Not done:** the catches (Dive, chain: a fighter of any game held by an enemy, section 8 risk 1) and the vanish streak at his defeat
(divergence brawl.tabuu.dead-streak). Both left for a round of their own.

## 17. The playtest's orbs and the fight's music (TABUU-ORBS, 2026-12-21)

The playtest: "his attack where he spawns three orb things and goes high doesn't seem to be what's expected", and the fight's own
music was missing.

**The attack** is SparkBit (status 24, motion 23; SSBWiki's "Discharge Attack"): three bits (MTBitAN 49, MTBitBN 55, MTBitCN 61,
12 + 1.8 D, r 7, from frame 60 to 300) sweep around him while his body (bone 16, r 22 / 35) pulls. Compared over the whole
attack against the recording (rec, trace frames 967..1326, Tabuu at (38.2, -4.4); rec2's three more):

- His place, height and timing: the same (05 09 under the target, the motion's 360 frames). Damage: the rows of `tabuu hits`.
- The bits: in the game each orbits at **twice** the distance its motion's MTBit translation gives, on a **tilted circle drawn per
  attack**, reaching ~110 above him and below the floor's line; ours ran at half that radius in the motion's own plane (the orbs
  stayed around his chest). The tilt is the two program nodes over each bit, PRXBit?N / PRZBit?N, which the motion leaves at rest:
  the code turns them Rx(a) Rz(b) with one pair for all three bits; the status's change script draws two angles 0..360 into
  LA-Float 5 / 7 (65 07 IC-Basic 44010 / 44011) as it starts. Fit: per-attack rotation of the places (Kabsch) is one fixed
  rotation, Rx Rz in the nodes' parent frame; the four recorded attacks' (a, b): (206.8, 75.6), (135.7, 197.3), (151.8, 221.8),
  (67.5, 202.2). Claim brawl.tabuu.sparkbit-orbit.
- Their look: pink fragments (C1000E/F/10 on the bits' bones every 15 frames) with white sparks, the same in both; they now ride the
  bits' new places. The arena's background (purple in the game, a pink swirl in ours during the attack) is the stage's own and
  wasn't touched.

**Changed:** the loader finds the program nodes by name (BrawlEnemyData.prog_node); pose_blows poses a bit's blow with its MTBit
translation doubled and keeps its place in PRX's frame plus PRX's place (its long track's two halves, BrawlEnemyHb.prog_m the
frame's axes); the step turns it by LA-Float 5 / 7 (brawl_enemy_prog_turns / brawl_enemy_prog_place). The draw and the effects on
bones pose the same nodes (brawl_skel_pose_clip_set, brawl_enemy_view_nodes). With the recorded attack's turns ours stands within
0.5 (median) of the game's places, the other three recorded attacks within 1.7 (frontend_enemy `tabuu orbit`). NETPLAY_BUILD_ID
0x309. Not done: the game's bits drop to 1x during his hitlag freezes (divergence brawl.tabuu.sparkbit-freeze); which draw is x and
which z is inferred (both uniform, so only the trace sync would tell). `$SM_TABUU_PROG=A,B` (degrees, debug) sets the turns.

**The music:** the level starts sound 10277, snd_bgm_Y07_ADV07 (strm/Y07.brstm, "Boss Battle Song 2") at its frame 89 (the probe's
startBGM trace; the probe's TRACEFN now logs inside an adventure level too). Ours plays it through the Brawl adapter's stage music
(brawl_audio.c kAdvSong: adv/420101 -> Y07), so the party's "game's own" track, the music bus and the now-playing title (the
inventory's) follow. Claim brawl.tabuu.music.

Recipe: ours `SM_SHOT_WORLD_TICK=1 SM_TABUU_ATTACK=24 SM_TABUU_PROG=-153.2,75.6 smashengine --headless --event-match tabuu
--shot-at ...` (SM_ENEMY_LOG for the status's tick); the game's frames from the rec recording (adv_<field>.png, field = trace
frame + ~3397).

**The fight's level (2026-12-21).** The event's fight runs at Intense (SSE difficulty 5, brawl_enemy_boss_level: difficulty row 4, tier 14) by the player's call; MatchRules.pve_level overrides it (0 the default). Every test and comparison here was made at Normal (the recordings' level) and sets pve_level = 2.

## 18. His gauge: the game's boss panel (TABUU-HUD, 2026-12-21)

The playtest asked for "his health bar UI hud". Until now the fight drew a placeholder (hud.c `draw_boss`: "TABUU" over a plain bar).

**Where it lives** (`menu2/if_adv_mngr_en.pac`, the same archive as the Primid panels, subspace.md §21; BRRES 1):

- `InfAdvBoss0000_TopN` is the panel. `bossiconN` (at (0, 0, 0.05), scale z 1.223) holds the frame (`lambert42`: `AdvMenuBossBase1`,
  a 32x24 corner mirrored into a box +-3.3 x +-2.4) and the icon (`lambert40`, +-2.8 x +-1.6: map 0 the icon through UV set 1, map 1
  `AdvMenuEnemyBase2`'s alpha as its mask, which rounds the left end). `pos00` (2.3, 1.7, 0.2) is where the bar starts; `textN0`
  (12.2, -0.1) with `textL0` / `textR0` (+-8, +-0.5) bound the name's box (x 4.2 .. 20.2).
- `InfAdvBoss0001_TopN` is the bar: `leftN` (0, 0) and `rightN` (0.1, 0), the vertices rigidly bound to one or the other. Its rim
  (`lambert44`, `AdvMenuBossBase2`, 8x8, texture matrix scale 2 offset -1, mirror wrap) is +-0.8 high with 0.4-long caps past each
  end; the gauge inside (`lambert39`, `AdvMenuEnemyGage0`) +-0.2 high. `InfAdvBoss0002_TopN` is a second bar (unused here).
- The placeholder icon `AdvMenuBoss.001` (Petey Piranha) is swapped for the boss's own: Tabuu's `AdvMenuBoss.009` (56x32) is in
  `stage/adventure/420101.pac`, its `420101_1` child 117 (`EnmTabooBrres`, the kind's child 2k + 1), BRRES `0_3_0.brres`.
- `InfAdvPos_TopN` places it: boss slot 0 at `pos06`, whose CHR0 frames 2..9 are the 4:3 entry (x -24.5, y 15.7 rising 0.5 a frame
  to 18.2) and 10..17 the 16:9 one (x -31.5, the same heights); slot 1 at `pos08`. The cameras: SCN0 `Info` (BRRES 11) 136.5 from
  the plane, fovy 20, aspect 1.269; `InfoWide` (BRRES 12) the same at aspect 1.732.
- The animations: CHR0 / CLR0 `InfAdvBoss0000_TopN__0` the hit (14 frames: `bossiconN`'s scale pulses 1, 1.2, 1, 0.86, 1, 1.16 ...
  with a small shake at frames 1, 3, 5; the CLR0 konst colour 7 of the frame flashes 420f10 -> ff0009 at frames 1 and 9 and of the
  icon ff0009 .. 390000 over frames 1..12), `__1` the defeat (60 frames: konst alpha 255 -> 0 on the frame and the icon).

**The code** (the DOL's `IfAdvBoss`, `IfAdvMngr`; the level's `stAdventureInfoEmBoss` in sora_adv_stage, lifted with
tools/brawl_lift.py on the adventure module relocated at 0x81000000):

- `IfAdvBoss::dispBoss` (0x801092e0) takes {slot, hp, max, message index, icon texture}, swaps the icon into `lambert40` and sets the
  bar's `rightN`.x = 50 hp / max. Unlike the Primids' `hp tan(45 hp / max)` the tangent is computed and dropped (0x80109474 ..
  0x8010951c): the boss bar is linear. Drawn only while hp > 0. The name is `MuMsg::printIndex` of the boss's
  `adv_enemy_name_en.msbin` entry ("Tabuu", 52): scale 0.0625, black, a 221-grey edge of width 3.
- `IfAdvBoss::main` (0x80108e5c): its "shown" flag plays the entry (locator frames 2 + k, or 10 + k at 16:9: GlobalRecordMenuData
  +0x28 bit 7; k = 0..7, then held), the hit flag the `__0` animation (14 frames), the death flag `__1` (60 frames), then removes it.
- The level: `stAdventureInfoEmBoss` (vtable +0xc, m40:15f74) calls `IfAdvMngr::dispBoss` + `setBossMoveDispFlag(1)` when the boss
  appears (m40:156dc, the record built at m40:155a0), `setBossDamageDisp` on the stage's damage notice (m40:16634 / m40:15a44),
  `setBossDeathDisp` on the death notice (m40:1644c / m40:15978), `eraseBoss` at the end (m40:15b48). The boss kinds it handles:
  53..56, 58, 59 (m40 .data 0x8104cf14), and 46 and 60 specially.

**The recordings** (Dolphin probe, level 420101, `BRAWL_PROBE_EMHP` setting his hit points at given frames; frames every field):

- The bar is set at once from his hit points, no drain and no trailing part: at 4:3 full is 87 .. 611 px on a 640 frame, HP 200 of
  455 ends at 317, HP 60 at 155 (linear).
- A hit (455 -> 444): the panel flashes red and the icon swells to 1.2 on the next field, is at rest by the 5th, flashes again at
  the 9th. The name does not move.
- His defeat: the bar goes at once, the frame loses its red edge, the icon and frame fade over ~60 frames; the name stays opaque
  until the panel goes.
- The entry: from the level's first frame of play (his appearance), rising into place over ~8 frames.
- At 16:9 the same panel stands further left (x -31.5) and narrower on screen (the wider camera).

**Built:** games/brawl/brawl_advinfo.c reads the layout (`brawl_boss_layout_load`: the cameras, the entry, the nodes, the hit and
death keys) and rasterizes the pieces from the models (`brawl_boss_panel_image`: the frame and the boss's icon with the hit's konst
colours at a frame, or the defeat's look; `brawl_boss_bar_image`: the bar's left cap, gauge and right cap). They are UI images
(`UI_IMG_BRAWL_BOSS_PANEL(kind, frame)`, `UI_IMG_BRAWL_BOSS_BAR(piece)`) built by the import cache's ui_art (`ART_BRAWL_BOSS`) from
the player's files. app/hud_sse.c `hud_sse_boss` draws them through the scene camera at the view's size (16:9 places when the view
is wider than 1.55), with the entry, hit and defeat timing above. The placeholder stays when the archive or the icon is missing.
Presentation only: the World is read (his kind, `brawl_boss_kind`; his hit points), never written; no snapshot or wire change.
Dev: `$SM_TABUU_HP_AT=T:HP[;T:HP..]` sets his hit points at world tick T, `T:P%` to P percent of his most (local, like `SM_TABUU_DEFEAT_AT`; the fight now runs at Intense, so the recordings' Normal hit points are given as percents).

**What differs:**

- The name is our UI face (Rajdhani Bold, capitals: "TABUU") where the game's font has "Tabuu"; its size and edge are matched by
  eye (the game's font layout, `MuMsg`, isn't read).
- A hit is his hit points dropping between drawn frames (the game's is the stage's damage notice), so a hit that does no damage
  doesn't flash.
- The images are raster copies of the models at a fixed resolution (24 px a unit), scaled to the view.
- The first frame a piece is asked for, the import builds it in the background: the gauge appears once the panel is built (on the
  first run with a cold cache, a few frames after his appearance; warm, at once).

Captures: game | ours at 4:3 and 16:9 (the start, a hit, mid-fight, low health, the defeat): `SM_SHOT_WORLD_TICK=1
SM_TABUU_HP_AT=... SM_TABUU_DEFEAT_AT=... smashengine --headless --event-match tabuu --shot-at ...`; the game's from the probe's
`BRAWL_PROBE_EMHP` recordings (field = trace frame + ~3414; his appearance is trace frame 92, ours world tick 211). Claims
brawl.adv.boss-gauge, brawl.adv.boss-layout, brawl.adv.boss-anim.

## 19. The defeat that never ended (SSE-TABOO, 2026-12-31)

The player's report: "After beating Tabuu his health bar goes away and he just freezes in place and nothing happens." Reproduced in the
sim (`frontend_enemy` row `tabuu defeats`) and in the app headless (`--event-match tabuu`, a local build that dealt the blows at fixed
ticks): a blow that spends his hit points 0..4 ticks after an earlier hit, inside that hit's hitlag, left him in status 39 for ever
(39 of 52 such defeats from 13 moments of a fight); a lone blow always ended it. The forced defeats of the earlier rows were lone blows.

Why: our boss hit opened the AI's late window with LA-Bit 4, which only his damage records' execs close. Those records wait for the
hitlag; the spending blow's record 3 (priority -100, run first) took him to 39 with LA-Bit 4 still set, 39 clears the RA bits (his
RA-Bit 2, the records' check), and its record 9 (priority 200, the normal window) never ran under the late window. The game
(m41:108f8, the launch's bits) clears LA-Bit 4 on a hit and opens the window with RA-Bit 0, which goes with the status; LA-Bit 4 is set
only by the damage statuses' scripts, which he has none of. Ours now does the same (claim brawl.tabuu.hit-window): 52 of 52 end,
OVER 624 ticks after the blow; his level-up and the play rows are unchanged. Found on the way: the game runs part of the status module
during an enemy's hitstop (divergence brawl.enemy.hitstop-ai, not changed).

The other bosses the brief named: Petey Piranha, Rayquaza, Porky, Duon, Galleom, Meta Ridley and Ridley are not in the engine (Tabuu is
the only Brawl boss, `brawl_enemy_is_boss`). Master Hand and Crazy Hand are Melee's (the debug `--boss` fight): their defeat is a
per-frame check of the stamina (`boss_frame`) and a timed sequence (`melee_boss_phase`), not an AI record, so this hang can't reach
them; `melee_boss` and `frontend_boss` pass.
