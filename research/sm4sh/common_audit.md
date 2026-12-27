# Smash 4 common statuses: the audit and the run-common-from-bytecode experiment (S4-10, 2026-11-14)

Plan task T7. Offline except one Cemu recording (the lock, headless) of `edges_roll_mario` and `movement_mario` with the
systrace on. Tools: `tools/sm4sh_common_audit.py` (static audit, JSON out), `tools/sm4sh_common_shadow.py` (the experiment's
runs and diffs), `SM4SH_COMMON_MSC` in the sim (the diagnostic). Claims `sm4sh.common.audit`, `sm4sh.common.experiment`.

## 1. The library and what the C ports cover

The common library is scripts 0..2238 of every fighter's `.mscsb` (identical bytecode at the same index in all 65 files). A
fighter's entry script registers a status table (`sys 3`: status, line 0 pre, 1 main, 2 end, 3 init, 4 exec, 5 exec in a stop,
6 substatus, 7/8 extras) and for a common status points the lines at common scripts, replacing a line by its own script when the
fighter changes the behaviour.

| | count |
|---|---|
| status ids registered below the specials (0x152) by at least one fighter | 335 (0x00..0x150) |
| ... the sim has a hand port for (an id `sm4sh_status_name` knows, `S4ST_*`) | 77 |
| ... no port: the sim never enters them | 258 |
| common scripts reachable from those 335 statuses' lines (closure over pushed script offsets) | 2150 of 2239 |
| common scripts the C sources cite (`ref: msc script_N`, `tools/sm4sh_common_audit.py` counts the `script_N` forms) | 143 (134 of them reachable from a status) |
| distinct natives the 335 statuses' common closure calls | 616 (verified or guessed bound: 101; unbound: 492; 23 not in natives.toml) |
| ... the 20 movement statuses (Wait .. TurnRunBrake, JumpSquat .. FallAerial, Squat*, Landing*) | 148 (bound 66, unbound 74) |

A port is a behaviour, not a script-for-script transcription: 143 cited scripts is 6% of the library, and each ported status
reaches 5..94 common scripts (`reach` below). The ports are fitted to Mario and Fox traces (Bayonetta's movement passes too).

Status ports (id, name, the C files that name it, fighters that replace a line with their own script, common scripts reached /
cited). "Files" is where the status is implemented; most are `game` (the phase loop) plus the one named.

| id | name | C | own-line fighters | reach/cited |
|---|---|---|---|---|
| 0x00 | Wait | status, attack, cliff, damage | 9: bayonetta link metaknight miienemyg miigunner reflet toonlink wario warioman | 33/16 |
| 0x01 | Walk | status | 5: link lucario lucariom rockman toonlink | 42/18 |
| 0x02 | WalkBrake | (game only) | 0 | 33/12 |
| 0x03 | Dash | status | 3: lucario lucariom sonic | 31/13 |
| 0x04 / 0x05 | Run / RunBrake | status | 2 (lucario lucariom) / 1 (palutena) | 28/9, 33/16 |
| 0x06..0x09 | Turn, TurnDash, TurnRun, TurnRunBrake | status | 0, 1 ryu, 1 luigi, 0 | 30/11 .. 33/10 |
| 0x0A | JumpSquat | status, env | 3: diddy koopa palutena | 15/4 |
| 0x0B / 0x0C | Jump / JumpAerial | status | 2 / 9 | 51/4, 54/4 |
| 0x0D | Fly | (game only) | 0 | 49/4 |
| 0x0E..0x10 | Fall, FallAerial, FallSpecial | status, msc_sys | 8, 3, 6 | 45/6, 45/6, 21/4 |
| 0x11..0x15 | Squat, SquatWait, SquatF, SquatB, SquatRv | env, status | 2, 3 (link ryu toonlink), 0, 0, 0 | 31/12 .. 33/8 |
| 0x16..0x19 | Landing, LandingLight, LandingAttackAir, LandingFallSpecial | status, attack | 17, 12, 26, 12 | 41/10, 38/10, 33/9, 55/13 |
| 0x1B..0x1F | GuardOn, Guard, GuardOff, GuardDamage, Escape | attack, damage, env | 2, 6, 3, 2, 2 | 24..30 |
| 0x20..0x22 | EscapeF, EscapeB, EscapeAir | attack | 5, 4, 6 | 31/10, 31/10, 55/13 |
| 0x23 / 0x24 | ReboundStop / Rebound | damage | 2 / 0 | 6/4, 24/12 |
| 0x25..0x34 | Attack, AttackDash, AttackS3, Hi3, Lw3, S4Start/Hold/S4, Lw4Start/Hold/Lw4, Hi4Start/Hold/Hi4, AttackAir | attack | 10, 6, 5, 5, 7, 6, 4, 14, 5, 5, 6, 6, 6, 8, 22 | 13..64 / 1..13 |
| 0x35 / 0x36 / 0x3A | Catch, CatchPull, CatchWait | attack, damage | 6, 8, 6 | 44/14, 46/14, 14/3 |
| 0x3E / 0x3F / 0x44 | Throw, CapturePulled, Thrown | attack, damage | 12, 2, 0 | 46/14, 16/1, 10/0 |
| 0x45..0x47, 0x4C | Damage, DamageAir, DamageFly, DamageFall | damage, cliff | 0, 1, 1, 2 | 63/11, 73/5, 94/5, 35/5 |
| 0x71 | Pass | status | - | - |
| 0x72..0x7A, 0x108 | CliffCatchMove .. CliffJump3, CliffRobbed | cliff | 1, 9, 2, 1, 0 ... 1 | 12..66 / 5..20 |
| 0x7B / 0x7C | Ottotto, OttottoWait | env | 0 | 30/12, 32/13 |
| 0xB1 / 0xB2 | Dead, Rebirth | damage, rebirth | 3, 1 | 17/1, 48/23 |
| 0x14C / 0x14D | Standby, Appeal | rebirth, attack | 0, 8 (ike lucas lucina mario metaknight pacman rockman sheik) | 5/0, 44/13 |

The 258 statuses without a port never occur in the sim, so a fighter that would enter one simply does not. The ones many
fighters replace with their own scripts (so they are fighter moves, not common behaviour) are, by fighters:
0xCD (10: bayonetta gamewatch gekkouga kamui lucario lucariom pacman palutena rockman sonic), 0xA7 (9: the Landing family's
fighters falco fox wiifit kamui ...), 0x37 / 0x38 / 0x39 (7-8: the grab-walk series of link toonlink lucas murabito pikmin samus
szerosuit yoshi gamewatch pacman), 0x8C (7), 0x4D (6), 0x3B (6), 0xF1..0xF5 (5 each: link toonlink lucas samus szerosuit),
0x14E (falco fox pit). 64 of the 258 have a replacing fighter. Names beyond the traced ones are not claimed: the ids follow Ultimate's
FIGHTER_STATUS_KIND order only for the common ones traced (claim `sm4sh.status.ids`), and the rest is a research task (a systrace read-out
per id), not a guess.

## 2. Per fighter: ported statuses whose lines the fighter replaces (gaps)

Every one of these is a place where the common C stands in for a script the fighter replaced; the C is fitted to Mario / Fox
(whose own table lines match the common ones for these statuses except the entries below).
(`tools/sm4sh_common_audit.py --json`: `statuses.<id>.overridden_by`.)

- bayonetta 19 lines: Wait, JumpAerial, Landing, LandingLight, LandingAttackAir (4 lines), LandingFallSpecial, EscapeF, EscapeB, Attack, AttackDash, S4Start/Hold, ...
- rockman 22 (Walk lines 0 1 3 4, the Landing family, the whole attack group), murabito 19 (Jump, the whole attack group), reflet 17
  (Wait, the attack group), palutena 16 (RunBrake and JumpSquat all lines, EscapeF all lines, Jump, Fall, FallAerial, Landing*), metaknight 15
  (Wait, GuardOn..GuardDamage, Escape, EscapeF/B, AttackS3/Lw3/Air, CatchWait), pacman 15 (JumpAerial, Fall, FallAerial, Landing*, AttackS4/Lw4/Hi4,
  CatchPull/Wait), kamui 12, ness 12, koopajr 11, ryu 10 (TurnDash, Squat, SquatWait, GuardOff, Attack*, AttackAir), sonic 10, gekkouga 9,
  link and toonlink 9 (Wait, Walk, SquatWait lines 3 4 5: the sword / shield stance; Landing, AttackAir, Catch, CatchPull), yoshi 9
  (JumpAerial, the guard family all lines, EscapeF/B, AttackAir, CatchPull), falco 8, fox 8 (Landing family line 1, Attack, AttackS4, Throw,
  CliffCatch), wiifit 7, kirby 7, lucas 8, samus 6, szerosuit 5, gamewatch 5, rosetta 6, peach 4, wario 4, warioman 4, the Mii fighters 1-3.
- Smaller: lucario / lucariom (Walk, Dash, Run line 0: their aura), luigi (TurnRun), diddy / koopa / palutena (JumpSquat), dedede / ike / peach (FallSpecial),
  mario (Appeal), marth / roy / lucina (Guard line 0).

Fighters whose own Walk / Dash / Run / Wait lines differ and which the C ports run as the common one: link, toonlink, lucario,
lucariom, rockman, sonic, metaknight, bayonetta, reflet, wario, warioman, the Mii gunner and enemy. These are the first to verify
(Wait and Walk are in every scenario). Fighters that never leave the common movement lines: all others (about 40).

## 3. Which fighter params feed the ports, and how far they stray from the fitting fighters

The ports read 49 `fighter_param` fields (`SM4SH_FP_*`, plus the locals of sm4sh_cliff.c / sm4sh_status.c) and the common parameter
table. Values for the two fighters the ports were fitted on, the cast's extremes, and how many of the 65 fighters lie outside the
Mario / Fox range ("outside"):

| field | Mario | Fox | cast min (fighter) | cast max (fighter) | outside |
|---|---|---|---|---|---|
| walk accel mul / add | 0.1 / 0.1 | 0.2 / 0.1 | 0.03 koopa / 0 cloud | 0.3 mewtwo / 1 ryu | 10 / 14 |
| walk max | 1.1 | 1.45 | 0.7 purin | 1.584 littlemacg | 31 |
| ground friction | 0.045 | 0.06 | 0.024 luigi | 0.0736 lucario | 23 |
| dash initial / run max | 1.6 / 1.6 | 2.4 / 2.184 | 1 koopa / 1.15 reflet | 2.4 fox / 3.5 sonic | 36 / 35 |
| run accel mul | 0.0998 | 0.1111 | 0 mewtwo | 0.1618 littlemac | 49 |
| jump squat | 5 | 4 | 4 bayonetta | 8 koopa | 20 |
| ground-to-air mul | 0.8 | 0.83 | 0 robot | 1 dedede | 28 |
| full / short hop height | 36.3 / 17.5 | 35 / 16.4 | 19.8 / 11.3 purin | 75 koopag / 24.5 littlemacg | 54 / 45 |
| gravity / fall speed | 0.087 / 1.5 | 0.19 / 2.05 | 0.053 / 0.98 purin | 0.198 / 2.5 koopag | 27 |
| air speed / accel mul | 1.15 / 0.07 | 0.96 / 0.08 | 0.63 dedede / 0.025 koopag | 1.7 littlemacg / 0.3 warioman | 29 / 43 |
| landing lag nair / fair | 10 / 26 | 11 / 27 | 6 ryu / 10 sheik | 45 koopag | 51 / 59 |
| soft / hard landing, heavy frame | 1 / 3 / 4 | 1 / 3 / 4 | 1 / 3 / 2 roy | 1 / 18 koopag / 8 | 0 / 14 / 32 |
| turn accel mul, turn frame, cliff jump x | 0.3, 1, 0.6 | same | same (all 65) | same | 0 |
| run-brake leg windows (276..279) | 18, 7, 0, 0 | 16, 6, 0, 0 | 0 cloud | 50 / 31 / 49 / 68 | 59, 60, 9, 9 |

Values outside the fitted range that exercise a branch neither fighter reaches: a walk accel mul of 0 or an add of 1 (ryu), a run
accel mul of 0 (mewtwo: the run speed comes from the add alone), a ground-to-air mul of 0 (robot), a second run-brake leg window
(the 9 fighters with 276/278 nonzero: captain, samus, wiifit ...), a hard landing of 18 (koopag), a jump height of 75, and speeds up to
3.5. Params that are the same for all 65 (turn accel, turn frame, cliff jump x, soft landing, cliff-wait and rebirth multipliers) cannot
matter. The straight-line formulas of the ports (calc_walk_speed, the dash / run control energies, the jump height to speed) are
param-driven, so wide ranges are probably fine; the risks are the branches fitted to one value (the slow-walk bezier at the slow
threshold, the run-brake leg windows, the landing-heavy frame).

## 4. The experiment: run the common status from the bytecode

Design. `SM4SH_COMMON_MSC=all` (or a list/range of status ids, `0,1,0x16-0x17`) makes `sm4sh_msc_status` true for those common
statuses for every fighter (their files are loaded then, not only the specials' fighters'): `sm4sh_change_status` then runs the
pre / init lines through the MSC's shift callback and the exec / main through the system / control callbacks, exactly as it
does for Fox's specials, on the engine's existing natives; the transition groups (scripts 39 / 49) still run the C port's
(`sm4sh_msc_native`), as Ultimate's pilot bound five common routines to the engine's. Unbound natives return 0 and are counted per status and
printed at exit (`common-msc unbound: ...`). Default path unchanged (env unset: nothing changes, the 40 pass / 1 fail baseline and
every other trace byte-identical; `SM4SH_COMMON_MSC` is read once). `tools/sm4sh_common_shadow.py SCENARIO` runs the scenario on the
C port and then once per status (and `all`), and diffs status / motion / position / energy0 of the fighter against the C run and the
game.

Result on movement_mario (956 ticks; fox and bayonetta alike, differences in brackets):

| statuses from bytecode | vs the game / C run | instr. a tick (2 fighters) | unbound natives (calls) |
|---|---|---|---|
| none (the C port) | 0 differing | 24 | - |
| Created 0xFF | whole | 33 | 7 (14) |
| Landing 0x16, LandingLight 0x17, Squat 0x11, SquatRv 0x15 | whole for Mario and Bayonetta, and for Fox but Landing (from tick 609, 26 ticks) | 28-32 | 4-7 (23-66) |
| Wait 0x00 | status and energy0 whole; position drifts from tick 428 (fox 407, bayonetta 425): 532 ticks | 280 | 11 (2299) |
| RunBrake 0x05 | status whole, motion from 420 (70 ticks), position from 428 (bayonetta: status from 450) | 58 | 12 (436) |
| Walk 0x01 | status from 300 (the first walk): 660 ticks | 19 | 12 (22) |
| Dash 0x03 / Run 0x04 | from 370: 139 / 116 ticks | 49 / 26 | 12 / 11 |
| TurnDash 0x07 | from 451 | 31 | 10 |
| JumpSquat 0x0A / Jump 0x0B / JumpAerial 0x0C / FallAerial 0x0F | from 521 / 628 / 628 / 628 (332 ticks) | 26-136 | 5-11 |
| SquatWait 0x12 | from 727 (37 ticks) | 31 | 8 (98) |
| Entrance 0x14F | from tick 12 | 24 | 14 (31) |
| all | status from tick 12, position from 301 | 604 (fox 591, bayonetta 606) | 102 (5425), 53 distinct natives |

Cost is not the problem. The ~600 instructions a tick (25x the C run's 24) are 5.5 us a tick for two fighters at 9.2 ns an instruction,
0.03% of a frame, against Ultimate's ~4800-instruction loop; the loop here is small because Smash 4's status lines are short
(a status call is 20-300 instructions, the worst a single 8063). The divergence is the natives. The 20 movement statuses' closure
calls 148 distinct natives, 74 unbound; the whole library's 335 statuses call 616, 492 unbound (80%); one cluster alone, sys 0x3e
(137 uses across the statuses' closures; natives.toml names no module for it), is unbound everywhere. A status
runs off the bytecode only to the extent its natives are bound: Landing, Squat and Created (4-7 unbound natives each, none of which
changes the state compared) agree to the tick; Walk needs the motion natives the C port has as fitted formulas (sys 0x12
selectors 0 / 4 / 5 / 6 / 0xE: second motion, rate setters, is-blending), the Bezier of the slow walk (sys 0xA selector 0xB), the
control reads (sys 0xD 0 / 1), WorkModule 0x16 selectors 0x19 / 0x1B and the helper 0x21 selector 0x86, and then diverges at once.
The natives that decide most statuses' state are 0x3E (137 uses), 0x16 (67), 0x21 (53), 0xE (51), 0x1A (27), 0x12 (24), 0xD (18),
0x18 (16), 0x1B (15), 0x10 (12).

### Verdict: no-go for replacing the C ports; go for using the bytecode as a per-status oracle

- No-go to run the common library from bytecode as the default: the C ports are fitted and pass; the bytecode path needs ~490 natives
  (Ultimate's pilot estimated 60-90 h for the common statuses; the native count here makes it a task per module, with the Cemu systrace
  as the check) before any status beyond Landing / Squat equals the traces, and the C ports would then be duplicates.
- Not blocked by speed or by the interpreter (it ran every common script of three fighters without a VM error and 25x the instructions
  cost 5.5 us a tick).
- The experiment's two uses: the unbound-native list per status is the exact work list for a later reversal of the decision (a status
  whose list is empty is ready: Created, Landing, LandingLight, Squat, SquatRv have 4-7 left), and the Cemu systrace of a common
  status names what the C port lacks. Two such gaps were found and fixed (section 5): both were native calls the C port had no
  equivalent of (the end line's energy reset; the is-blending test of the walk).
- The cheapest sure way to find the next C gaps is the same one: record the systrace (headless, one Cemu per script) of one scenario
  per common status family (a fighter that replaces lines: link, rockman, palutena, ryu, yoshi, metaknight) and read its status
  transitions and native calls against the C port with `tools/sm4/smsysdiff`; a status whose recorded calls include a native the C port
  has no counterpart for is a gap.

## 5. Fixes made from the systrace of edges_roll_mario (the open bug of S4-5)

The recording (`probes/cemu/run_probe.py --batch ... --systrace auto`, 216 s for two scripts, one Cemu each) equals the stored traces.

1. Tick 484, the roll that ended against the edge: the game's `EscapeF` (and `EscapeB`) end line (scripts 381 / 383 -> 382) calls
   `sys 0x10 selector 0x11 (energy 0, 0, 0)`: the motion energy's speed is set to rest as the roll ends, so Wait starts at 0.
   Ours carried -0.0291 into Wait for one tick. Now `sm4sh_change_status` zeroes it on leaving either roll (claim `sm4sh.escape.end-speed`).
2. Ticks 626-638 (Walk -> Wait brake, the position error up to 0.8): the Walk's `script_771` runs `sys 0x12 selector 6` first (is a blend
   under way) and, while true, does not change the speed class; it sets the rate of the current motion (selector 4) and of the second
   (selector 5) instead. The class change at 623 (WalkSlow -> WalkMiddle) starts a blend (Mario's WalkMiddle blend 6): the game's
   selector 6 reads 1 on 624, 625 and 626, and `sys 0x12 selector 7` still returns WalkMiddle at 626 with a rate of 0.7754, though the speed
   fraction (0.4846, the stick let go at 626) had fallen under the class threshold. Ours changed the class back at 626 and brake-stepped to
   0.5029 where the game's energy reached 0.58269 (the middle class's rate) and braked 0.045 a tick from the next. The same release in
   movement_mario (class steady) was already right, which is why a stick-latency explanation failed. Fix: the walk's class change holds
   the class for the new motion's blend frames - 1 (`sf[WF_HOLD]`, no layout change; claim `sm4sh.walk.class-hold`).
3. Hurtboxes 464-483 were up to 11.4 off (not mentioned in the baseline): the game's pose stays on the pre-roll side until the roll ends
   (Reverse_Direction flips the facing at 464; the model's yaw does not follow: our hurtbox x equals the game's mirrored about the fighter's x
   exactly), ours flipped at 464. `yaw_lr` (the model's yaw, sm4sh_jostle.c) now keeps its value through EscapeF / EscapeB (claim
   `sm4sh.anim.roll-yaw`).
4. Tried and reverted: the walk's class change as a blend of the old pose with the old motion at its own rate (the second motion):
   worse on movement_mario and edges_mario (the earlier class changes there match without a blend), so the second motion's source is
   not what the single traced case suggests; divergence `sm4sh.motion.walk-class-blend` stays.

edges_roll_mario: before 108 differing ticks (energy0 484 x14, position 635 x67, hurtboxes 104); now 0 with windows (suite.sh
sm4sh arm): hurtboxes 317-320 (the Turn -> Walk start, as edges_mario's), 484-488 (the pose blend out of the roll: ours blends the
last roll pose with a 180 degree turn, the game does not; up to 6.6 at 484, divergence `sm4sh.anim.roll-yaw-blend`), 623-630 (the walk
class blend, up to 1.2; divergence `sm4sh.motion.walk-class-blend`). Position, energies, status, motion: whole.

## 6. Left

- Per-family systrace recordings of the fighters that replace common lines (section 2) and a diff of the native sequences: the one
  method that finds C gaps cheaply. About 12 recordings (24 s each) cover Walk / Dash / Run / Landing / Jump families.
- The roll's blend (484-488) and the walk class second motion (the source and rate of the blend) for the pose windows.
- Names of the 258 unported ids (a read-out per id).
- Natives: the work list of section 4 if the decision on the bytecode path is ever reopened.
