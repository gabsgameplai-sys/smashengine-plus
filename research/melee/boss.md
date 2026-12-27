# Master Hand, Melee's Classic boss, and a boss-fight mode (PB-M-BOSS, 2026-11-29)

*Status words as in research/README.md: "read" = from the decomp and the user's own PlMh.dat, "inferred" = our reading, nothing here is traced against the game
(no emulator run). Spec: `~/decomps/melee` (`ft/kinds/ftMasterHand/`, `ft/ftbosslib.c`, `gm/gm_17C0.c`, `it/kinds/itmasterhand*.c`).*

## 1. The plan: how a boss fits

Master Hand is a **fighter kind** in the game (`Ft_Kind_MasterH`, own `PlMh.dat`, motion states 341..390, `Gm_PKind_Boss`, no pad): its attack
choice and its move-to-target code are ordinary fighter state callbacks (Anim / IASA / Phys / Coll) of its own state table, and the hitboxes,
sounds and effects are in its subaction scripts like any fighter's. So the cleanest fit is the one the engine already has: a Melee fighter kind with a
`MeleeSpecials` row (`melee_ft_masterhand.c`: 36 of the 50 states, the decomp's callbacks) run by the same fighter loop, hit by every game's hitboxes
through the existing hit paths (cross-game included), driven by the sim's own RNG instead of a pad. The Brawl Subspace enemy route (an article with a
piece) was rejected: Master Hand needs the fighter's skeleton, scripted hitboxes on bones, hurtboxes from its data and the script VM, all of which a
fighter entity has and a piece does not. What the fighter loop does not give is added around it:

- an entity that is a fighter but no player: port 7 (`SM_MAX_PORTS - 1`), not in `World.players`, neutral input; the HUD and the stock rules skip it
  (`fsession_body_entity` needs port < 4);
- `MeleeSpecials.boss`: no blast-zone KO (x222A_b1), no countdown entrance (the boss makes its own), later: not grabbable;
- hit points: stamina - `fighter.percent`; `MeleeHit.no_kb` (already in the engine) makes every hit take damage and no reaction;
- the match: `melee_boss_phase` (fighting, defeated, over) and `game_decided` (the players win when the sequence is over, lose when none is left).

Found on the way: the engine's `kMeleeFighters` order for the last six kinds is not the game's (`Ft_Kind`: Master Hand 27, Crazy Hand 28, Boy 29, Girl 30,
Giga Bowser 31, Sandbag 32), so their PlCo.dat parts tables were the wrong rows (the "31 joints for 76 parts" warning): `melee_ft_row` maps them.

## 2. What runs (read)

| State | Decomp | Ours |
|---|---|---|
| Entry 343 -> Wait2_1 -> Wait1_0 / Wait2_0 (341 / 342), the Wait loop and its decision | `ftmasterhand.c`, `ftmasterhandentry.c`, `ftmasterhandwait10.c`, `wait12.c` | all |
| Moving to a target and then running a callback (389 / 390) | `ftbosslib.c:ftBossLib_8015BE40`, `wait12.c` | all |
| Stage-wide slap (WaitSweep, SweepLoop, SweepWait), Sweep (Slap), Walk (Walk2, WalkLoop, WalkWait, WalkShoot) | `sweep.c`, `slap.c`, `walk.c` | all |
| Drill, Punch (RockCrush x3), Ground Slap (PaperCrush), Poke (Poke1 repeated, Poke2) | `drill.c`, `rockcrush.c`, `papercrush.c`, `poke.c` | all |
| Lasers (FingerBeam x3: four beam articles on four finger joints, three looping sounds) | `fingerbeam.c`, `itmasterhandlaser.c` | all: the beams on joints 11 / 16 / 21 / 26, each from its finger to the floor cut or 500 out (a capsule hitbox), the model riding the finger with its end bone at the cut length, the burn effect (0x405) every x4 frames at a floor cut |
| Gun (FingerGun1..3: aim, repeated shots, faster and three-fold above x EC percent; bullets) | `fingergun.c`, `itmasterhandbullet.c` | all (bullets leave the knuckle joints 8 / 13, the model turned a quarter round towards the facing, trail effect every frame) |
| Jet (BackAirplane1..3), Ram (BackPunch), Crush (BackCrush, the root scale grows back), the vanish (BackDisappear) | `backairplane*.c`, `backcrush*.c`, `backdisappear.c` | all |
| Grab (Wait1_1 approach, Grab, Squeezing0/1, Squeeze, Throw, Slam, Cancel, Fail; the victim's CaptureMasterHand .. ThrownMasterHand) | `wait11.c`, `backdisappear.c`, `squeeze*.c`, `throw.c`, `slam.c`, `capturemasterhand.c`, `tagcancel.c:ftMh_MS_388_80155A58` | all, for Melee fighters (claim `melee.boss.grab-hold`); another game's fighter is not caught |
| Damage 344 / 345: the defeat | `damage0.c`, `ft_0D4D.c:ftCo_800D4F24` | all; the hand leaves play after x15C frames |
| Tag* 382..384 (the combined attacks) | `ftmasterhandtag*.c`, `ftmasterhandwait10.c` | all (385..388 have no way in: §7) |
| Crazy Hand, the two-hand fight | `ftCrazyHand/*.c`, `gm_17C0.c` | §7 |

Every function is cited in the code (`// ref:`; the decomp's file names are shifted against their contents, so by function name). Attack choice:
claim `melee.boss.attack-choice`. Hit points and the difficulty table: claim `melee.boss.hp` (Normal 300). Defeat: `melee.boss.defeat-sequence`.
Sounds and effects are the subaction scripts' (SFX 0x4E2xx in the `mhands` bank, GFX through `melee_vfx`) plus the code's: Entry's 320001, the Poke2's
320007, the beams' 320004..6 on three owner tracks, Damage's 320023 / 320024 and the ax 530002 / 530003 explosion calls.

## 3. The mode

`--boss melee:crazyhand` and `--boss melee:hands` also exist (§7); everything below holds for them as well.

`--boss melee:masterhand` (`melee:list` names what exists), `--boss-hp N`, `--boss-level 1..6` (1 very easy .. 5 very hard, 6 the last word; default 3,
Normal), `--demo-boss` (P1 runs to the hand's place, jabs, smashes and jumps at it). Local only, off by default: `MatchKey.boss` (Melee's module and the
hand's data join the match's assets whatever game the players are), `FSession.boss_*`, the boss spawned after every fighter. The stage is whatever
`--stage` says; the Classic boss stage is Final Destination (`grLast`) whose only difference, a background tint by the boss's stamina, is not ported.
The HUD draws a stamina bar and number at the top centre. The match ends when the defeat sequence's 490 frames are over (players win) or no player is
left. Netplay: not supported (local option), nothing in the snapshot layout changed besides the boss entity's own state (below).

## 4. State layout (rollback)

`MhI` in `Entity.sm.inst + 16` (48 bytes: wait timer, home, category, counters, stamina, target), the state's counters in `sm.vars`, the defeat's ticks in
`inst[0..8)` (the death states' timer, which the boss never uses); `MeleeItem` grew a capsule override (`cap_on`, `cap_a`, `cap_b`) for the beams.
Entity.game_ext is unchanged in size. A match without a boss changes by no byte.

## 5. Tests

`melee_boss` (ctest): every attack of the tables ran in a 40000-tick fight and each returned to Wait within 900 ticks; the sequence of states is a
function of the seed; jabs take hit points off, the defeat plays out to OVER and the hand leaves play; restore and resim of 300 ticks mid-attack is
byte-identical. `frontend_boss`: a fighter of each of the five games with the boss: it is hurt, its jabs take hit points off, resim identical.

## 6. What the playtest of 2026-11-29 found (PB-M-BOSS2)

- **Knockback "far too weak"**: reproduced and compared with the decomp's formula numerically (`melee_boss_kb`, claim `melee.boss.kb`): nothing is dropped and no
  multiplier is 0 (the attack ratio and the rules' x30 are 1), the common formula runs for every hit. Most of PlMh.dat's hitboxes are weight-set (wkb), the same at
  every percent by the formula, and several are spikes (angles 260 .. 271) that a grounded fighter bounces off. So the numbers are the data's; not compared with a run
  of the game (the Dolphin probes have no boss scenario).
- **Beams wrong, bullets at the hand's middle**: `fp->parts[FtPart_X]` is the per-joint array in the decomp (claim `melee.boss.parts-are-joints`): all four beams
  and the bullets had been put on joint 0 through the part table (which has no entry for those parts). They now sit on the finger and knuckle joints; the beam's model rides its
  finger (`MeleeItemDef.draw_root`) with its end bone down by the cut length (`draw_grand_t`).
- **Bullets did not rotate**: the model's root is turned a quarter round about Y towards the facing at spawn (`it_802F0BE8`), claim `melee.boss.bullet-turn`.
- **The grab always whiffed**: the Grab state never set its catch (`ftCommon_8007E2D0(fp, 128, ...)`: mask 128, the two callbacks); the hold is ported (claim `melee.boss.grab-hold`).
- The camera: the boss is a camera subject (slots 8 / 9 of the Melee camera, `matchcam.c`), the hand is framed with the players.

The grab's hold for another game's fighter (the victim's capture states are Melee's, as for Bowser's Klaw); the entry's camera, the defeat's slow motion
and flashes, the stage's tint; the beams' picture; a trace against the game (the boss was never run in Dolphin: everything above is `read`, and the attack
timings and positions are as good as the subaction data); netplay. See divergences `melee.boss.scope`, `melee.boss.ch-arrival`, `melee.boss.ch-alone`.

## 7. Crazy Hand and the two-hand fight (PB-M-BOSS2-CH, 2026-11-29)

*Status: "read" as above, nothing traced.*

**Crazy Hand** is the second boss kind (`melee_ft_crazyhand.c`, kind 32 of `kMeleeFighters`, FighterKind 28, `kMeleeSpecialsCrazyHand`), on the same boss path as Master
Hand (port 7, no pad, hit points = stamina - damage, no_kb, the same boss library: `melee_boss_target`, `_chase`, `_chase_x`, `_clamp_floor`, the grab's two
halves). Its 49 states 341..389 are the table's rows: the decomp's `ftCh_Init_MotionStateTable` labels them with Master Hand's states (Entry for the slap,
Damage for the sweep's wind-up, Poke1 for the beam ...) and keeps their numbers, so a state is the row and its animation PlCh.dat's action 295 + the row (claim
`melee.boss.ch-states`; the names are `melee_ft_crazyhand.h`'s). Its attacks, from the attack choice (`ftCh_Init_803D4878`, 18 attacks in 6 categories):
Slap (Hippataku), Sweep (Waitharau / Harauloop / Harauwait), Writhe (Notautsu), Spider walk (Kumo), Rock crush (Gootsubusu: up, wait over the opponent, down),
Paper crush (Paatsubusu), Poke (Tsutsuku), Drill, Finger beam (the four lasers of Master Hand's, same joints), Finger bomb (a bomb from each finger on the script's
marks: `melee_ft_crazyhand_item.c`), the Back attacks (Okukie vanish, Okupunch ram, Okutsubushi crush) and Airplane (Okuhikouki 1..3), the grab (the approach,
Tsukamu, the squeeze, Throw or Slam, Cancel when the held fighter mashes out, Fail) with the victim states 336..339 (`CaptureCrazyHand` ..), and the three
combined attacks. Every function is cited in the code; the entry's camera (`ftCh_GrabUnk1_8015B2C0`) is presentation.

**The combined attacks.** Crazy Hand picks one of its category 5 attacks (377 / 378 / 379), goes to its place and waits in state 384; Master Hand, when its own wait
runs out, sees that (`ftBossLib_GetMotionId`), goes to its place for the choice and both start the attack of that name: Master Hand's 382 Crush, 383 Applaud, 384
Rock-Paper with Crazy Hand's 377, 378, 379 (claim `melee.boss.ch-combined`; the hitlag of either is the other's, `x1A5C`). Master Hand's 385..388 and Crazy Hand's
380..383 are the TagGrab / Squeeze / Fail / Cancel callbacks nothing enters: not defined (divergence `melee.boss.ch-dead-states`).

**The fight** (claim `melee.boss.ch-scene`): `--boss melee:hands` starts Master Hand; Crazy Hand is a fighter parked from the start (`MH_ROLE_PARKED`: invisible,
untouchable, not stepped, as the defeated hand is) and `melee_ch_arrive` puts it on the stage with its Entry when Master Hand's remaining stamina is at or below half;
its stamina is Master Hand's full one (`fn_8017C0C8`). The fight is over (`melee_boss_phase`) when both are down: the end sequence runs from the last defeat, and
Master Hand's defeat before the half ends the fight without Crazy Hand. `--boss melee:crazyhand` is Crazy Hand alone (stamina from Master Hand's attributes,
loaded and not in play: `melee_boss_stamina`; combined attacks left out). Both hands share port 7: one team, no friendly fire (`fighter.port` is the rule's test).
Entities: no new entity during a match (the parked hand exists from the start).

**HUD**: one bar for each hand in the fight (`hud.c:draw_boss`, from `melee_boss_hand_hp`). **Tests**: `melee_boss` (each hand's attacks and bounds, the combined
attacks with both, the hands' phases, each hand's grab held / thrown / mashed out, both hands' sounds and effects, restore-and-resim of 400 ticks with both and across
Crazy Hand's coming), `melee_boss_kb [PERCENT] [masterhand|crazyhand|hands]` (every hit and the script data: `BOXES=1`, `POS=<state>`), `frontend_boss` (a fighter of each
game against Master Hand, both hands, and Melee's Fox against Crazy Hand alone).

