# The one-tick physics delay and the rule that removes it

Brawl changes most statuses in the transition check, which runs in the fix-position phase after the tick's move has
already summed the energies (docs/porting/brawl-facts.md item 6). A speed the new status sets therefore first moves the
fighter on the next tick: on Jump's first tick Fox is still at floor height, a fast fall's first tick still moves at the
old fall speed, an air dodge that sets a speed (the directional one of `rule.airdodge.mode` 2) moves from its second tick.
SSB64 and Melee run their interrupts before physics (ssb64 `ftmain.c`: proc_interrupt, then proc_physics; Melee likewise),
so the same jump leaves the ground on the frame it starts. Running energies (gravity, drift) are not delayed.

`rule.physics.delay` (research/rules/knobs.md) keeps Brawl's order by default and at 0 removes the delay for the three
cases below. Each does the next tick's move on the transition tick: the fighter moves from where the tick began
(`pos_prev`) by the speed the new status set, replacing the tick's own move.

## Source: Project+'s physics fix (behaviour)

Project+ 3.2 (a Brawl mod) removes the delay with a few hooks of its `Physics.asm` code file. Community code, read for
behaviour (DESIGN §3 tier 4); the jump and fast-fall parts were checked against Project+ traces (below).

* **Jumps Calculate One Frame Earlier** (hooks in `ftKineticTransactor::changeKineticSub` at 0x8086BD34 the ground jump,
  0x8086BE60 the aerial jump, 0x8086C28C the multi-jump): when the jump's kinetics are set, the gravity energy's speed is
  the jump's speed less one frame of gravity, and y = the tick's start y + that speed. A last hook (0x8086C2E8) only
  refreshes the model and the collision shape for the multi-jump. The ground hook also doubles the jump's speed out of
  the swimming status (0xBA); Brawl's versus stages have no water, and the rule does not take that boost.
* **Instant Fastfalls** (`Fighter::processFixPosition`+0x114C, 0x8083A328): late in the tick, with the fast-fall bit
  (RA-Bit 2) on, the gravity energy updates again; when that changed its speed (the fast fall's first tick) the position
  is the tick's start plus the gravity energy's speed, x and y, so the fast fall acts on its first tick and that tick's
  horizontal move is dropped.
* **Air Dodges Calculate One Frame Earlier** (`ftStatusUniqProcessEscape::initStatus`+0xD8, depends on the mod's
  directional air dodge): the position becomes the tick's start plus the dodge's speed, with ray tests against the floor
  so a dodge into the stage lands instead of clipping in; then execStatus runs once (the slide's next frame). Its first
  frame also widens the air item-catch box by the move (not taken by the rule).

Other codes of the same file touch neighbouring cases and are not part of the rule: "Momentum Shifts Revert Physics"
(a double jump cancel driven by RA-Bit 33, which only the mod's own scripts set), "Rising Aerial Fix" (the aerial out of
a rising double jump keeps its speed for a tick), "Landing Fix" (a fall status checks for a landing on its first tick).

## What the rule does (engine/games/brawl/brawl_status.c)

* `jump_early`, at the ground, aerial and multi-jump kinetics (change kinetic types 1, 2, 3), claim
  `brawl.rule.no-delay-jump`.
* `brawl_rule_instant_fastfall`, after the transition check (brawl_psa.c gfx_step), claim `brawl.rule.no-delay-fastfall`.
* `airdodge_early`, at the directional air dodge's start (rule.airdodge.mode 2): the move by the dodge's speed, a move
  that would cross a floor stopped on it (the next tick's map correction lands the fighter), then the slide's frame.
  Claim `brawl.rule.no-delay-airdodge`.

## Checked against Project+ (2026-12-08)

The Project+ probe's movement traces of Fox and Marth (recorded on Dolphin with Project+'s data; the same input scripts
as the vanilla movement scenarios) against vanilla Brawl data with the rule at 0:

| | Project+ trace | vanilla data, rule 0 | vanilla data, Brawl's order |
|---|---|---|---|
| Fox, Jump's first tick: dy / gravity speed | 3.68 / 3.68 | 3.375 / 3.375 | 0 / 3.55 |
| Fox, Jump_Aerial's first tick | 4.186 / 4.186 | 3.979 / 3.978 | -1.0 / 4.153 |
| Fox, the fast fall (stick down at 440) | moves -3.4 at 440, x held | moves -2.563 at 440, x held | moves at 441 |
| Marth, Jump's first tick | 2.4 / 2.4 | 2.093 / 2.093 | 0 / 2.16 |
| Marth, Jump_Aerial's first tick | 2.027 / 2.027 | 1.834 / 1.834 | 0.481 / 1.901 |
| Marth, the fast fall | at 440, x held | at 440, x held | at 441 |

The timing matches: every jump moves by its own speed on its first tick, the fast fall acts on the tick it starts and
drops that tick's drift. The values differ by the fighters' data (Project+'s jump speeds, gravities and fall speeds are
its own), and the ground jumps start a tick later than Project+'s because Project+'s jump squats are a frame shorter
(Fox 3 against 4, Marth 4 against 5: the mod's data and its input-lag code). The previous Project+ variant ran the same
code on Project+'s data and matched those traces on every compared field (0 differing ticks of 710 and 760).

No Project+ trace covers the air dodge; its first-frame move is implemented from the code's description (claim status
"unverified"). On vanilla Fox's jump-cancelled wavedash the fighter moves on the dodge's first tick and lands on the
same tick as with the delay (the landing is the next tick's map correction in both); the slide then starts one decay
step slower, about 0.4 units shorter over 13 ticks.
