# Brawl stages: what their modules run

*Started 2026-11-29 (PB-B-STG2B). One section per stage whose module (st_<name>.rel) moves anything. The module's code is
read through the lifter (research/brawl/lift.md) from RAM dumps taken on the stage (`BRAWL_PROBE_DUMP`, in
`$SM_CACHE_DIR/PB-B-STG2B/`; lifted listings stay there too, never in the repo). The engine side is
`engine/games/brawl/brawl_gimmick.c` (brawl_gimmick.h); the stage loader is brawl_stage.c.*

## Reading a stage module

- `brawl_lift.py DUMP modules` names the stage's module (`stNorfair, ..., grNorfairAshiba ..`: module 54 on Norfair, 72 on
  Green Hill, 74 on Hanenbow in these dumps) and `funcs mNN` lists its functions by vtable slot. A ground class's update is its
  vtable +0x64 (`grGimmick::update`, then the class's own +0x1c8, +0x1cc, ... in order), the damage callback +0x170
  (`onDamage`, via `Yakumono::getDamage`), its constructor of hit parts +0x1d4 or +0x1c8.
- The ground's parameter block (`vfa8()`, the ground's +0x60) is the stage file's STDT (type 1 index 20) from its data offset
  (STDT +0x10, 0x14 on these three): `[t1 + off]` in the lift is the STDT word at 0x14 + off. BrawlCrate's
  InternalDocumentation/STDT/<STAGE>[20].txt names many of them (tier 4; its offsets are file offsets).
- Live instances: find a function's address in the dump, the vtable that holds it (address - slot), then the words equal to
  that vtable: each is an instance's +0x3C. The instances' fields can then be watched every tick in a probe run with
  `BRAWL_PROBE_WATCH="addr:words,..."` (probes/dolphin/brawl_probe.c; the heap is laid out the same on every boot of the same
  script) and a field set once with `BRAWL_PROBE_POKE="tick!:addr=word"` (research only: the run is no test).
- `grGimmick::startGimmickSE(i)` plays entry i of the ground's SE table (`[ground+0xa8] + 40 i + 0xc`), through
  snd3DGenerator::prepareSE: the probe's sound hooks (playSE) don't see it.

## Norfair (STGNORFAIR, st_norfair)

- Collision: 64 character lines, 8 objects: the main platform (y 0, -36..36, ledges), the side platforms (y 50) and the soft
  lower ones (y 25, objects 5 and 6, StgNorfairAsiba), the Pokemon Trainer's, and the escape capsule's zone and door
  (objects 3 and 4, gr2_StgNorfairSafetyZone / StgNorfairSafetydoor) bound at rest over the middle of the main platform.
  Blast zone -230 / 230 / 180 / -125, camera -170 / 170 / 130 / -60.
- The module (stNorfair +0x244, m54:1e60) schedules the lava: random waits (`randf` between the STDT's ranges) start one of
  the events, the rising lava floor (grNorfairMagma), a wave from a side (grNorfairWave), the side lava walls (grNorfairWall,
  five eruption points with 135 + 70 frame phases, AI danger zones), and the escape capsule (grNorfairZone, grNorfairDoor,
  grNorfairShutter: it rises before the wave, its door opens, fighters inside are safe, an item can be spawned). Camera quakes
  and the scene's lighting frame follow the events.
- **Not simulated (hazards off, divergence brawl.stage.norfair-hazards)**: none of the lava or the capsule. The capsule's
  collision is off from the start (the probe: Fox runs and falls through its place, stage_norfair), its models, the lava walls
  and the wave are not drawn, and the lava floor holds its rest pose.
- Trace: tests/brawl/stage_norfair (540 ticks, 0 differing).

## Hanenbow (STGPLANKTON, st_plankton)

- Collision: 25 lines, 12 objects; every floor is a leaf (objects 0..9, gr2_StgPlanktonAshibaA..J, each bound to its own
  model's bone at the leaf's stem), plus the big leaf at the bottom left (object 10, grPlanktonAshibaLeft). Blast zone
  -220 / 220 / 190 / -130.
- The leaves turn when hit, not under weight (grPlanktonAshiba +0x170 onDamage, m74:4d8c): a hit under STDT +0xc (30)
  turns the leaf +0x14 (8) degrees, from +0x10 (30) on twice that, in its current direction, which flips once the angle
  passes +0x18 (24, tip up) or +0x1c (-10); the restore wait starts at +0x20 (180). While waiting the angle is held inside the
  limits (so a 32 is put back to 24 the next frame); when the wait runs out it steps +0x24 (2) toward rest (+0x8, 0) and
  waits again (m74:43b4). The left leaf has its own block from +0x28: start 52, steps 8, limits 60 / 25, restore 1 a 180
  (m74:afc8, grGimmick::setRot about its own place). The turn is about z, at the leaf's bone (the stem), sign by its side
  (+0x23: the stem on the left takes the angle as is, on the right its negation; m74:4aac). Hit part: a capsule from stem to
  tip, radius 1.5, in the bone's frame (m74:3cc8). All checked against the probe (stage_plankton: the angle tick for tick,
  Fox carried round the stem to 0.01).
- What stands on a turning leaf turns with it: its position (the engine's carry, brawl_line_speed) and in the game also its
  model (the fighter's posture rotation follows the ground's; divergence brawl.stage.plankton-turn-pose).
- **Models** (PB-B-STG3): the models are named `gr2_StgPlanktonAshiba*`; the overrides now match them, so each leaf turns on screen with the sim's
  angle (a side-by-side frame at 470 of stage_plankton: the right leaf at 24 degrees as the game's). The leaf's colour is a hit count
  (0..14: m74:44c8 sets the TEV colours of its "leafA" material from the table at STDT +0x7c / +0xb8, one step down every STDT +4 = 240
  frames), flashed on a creature's touch (m74:4734, "leafB": drawn since HANENBOW, 2026-12-21).
- **The module's plan, from the lifts** (listings in `PB-B-STG3/lst/hane.lst`, `st_sched.lst`, `ashiba.lst`), left for the creatures: stPlankton vf204
  (m74:15d8) starts effect 0x560001 and sound 0x1d2b once, then vf238 / vf23c (the camera and the ground lookup), vf240 (m74:17dc: a note
  scheduler: a random wait, a pattern from the table at stage+0xe94 (`vf14(i)`: 8 halfword delays), each step calls vf254 (m74:1ea4) which
  launches a creature along the stem-to-tip direction `[stage+0x37c..0x390]` into the 8-entry array at stage+0x490) and vf244 (a 192-column
  water surface: m74:1c64 smooths it each frame, m74:1fc8 raises it at a launch). A creature (grPlanktonHanenbou, m74:b6b4) flies a
  parabola (gravity STDT +0x50 = 0.098 up, +0x54 = 0.006 down; speed +0x4c = 5.885), bounces off the six leaf segments in its table
  (segment intersection m74:c180, the velocity turned about the segment, x0.99 / x0.9, then 0.2 of its speed on the last), and every bounce
  plays a note: **by the segment's group (leaf index 0..2, 3..5, 6..8, 9..) and the bounce angle quantised to 15 notes**: sounds 0x1d36..0x1d7b
  (m74:c44c); the leaf's own 0x1d8a..91 by where on the stem-to-tip line a **fighter landed** (m74:4f98 is the ground's landing message, see below).
  Not implemented: the creature's state machine, the segments' refresh from the turning leaves, the pattern table (an STDT-fed object at
  stage+0xe94), the water surface and its draw (m74:46c), the flowers (grPlanktonFlower, effect 0x560001..), the ripples (grPlanktonHamon).
  The music: none (claim brawl.stage.plankton-no-music).
- **Simulated since HANENBOW (2026-12-21)**: the creatures, their scheduler and notes, the landing notes and water rings, the
  flower (below). **Not done**: the water surface and its splash waves, the bubbles (divergence brawl.stage.plankton-creatures).

### Hanenbow's creatures: what porting them takes (STAGE-BRAWL-B, 2026-12-21)

The stage's ambience *is* this system; nothing else in it plays a sound after the start (0x1d2b). The Dolphin probe
stage_plankton (the fx sidecar, `tools/fxrec.sh`) hears, with no one touching anything: notes 0x1d38, 0x1d3c, 0x1d87, 0x1d3b,
0x1d84 at ticks 306, 325, 342, 377, 426, the launch sound 0x1d2f at 444, then the same five notes 274 frames later (580, 599,
616, 651, 700) and 0x1d2f at 718: a pattern repeating. A fighter's leaf hit plays no sound in the game. No stage effect is
spawned during the match (the bubbles come from elsewhere: the custom draw or an effect started before the first tick, unread).
Lifted (listings on the cache drive, brawllift/pl_stage.lst, pl_hane.lst, pl_ashiba.lst; a RAM dump at tick 330 of the probe
run, brawllift/plankton330.mem1/.mem2, `BRAWL_PROBE_DUMP`):
- stPlankton's scheduler m74:17dc (state byte stage+0x1e2): 0 → 1: a single launch every STDT +0x58 frames (timer +0x1e8);
  every +0x60 frames, with chance +0x64, a random pattern from the TBRM-like table at stage+0xe94 (vf14(i): up to 8 halfword
  frame offsets, +0x10 the wait after it), repeated a random count in [byte +0x6c, byte +0x6d) (state 3 launches at the
  offsets, state 4 waits, then repeats or goes back to 1).
- The launch m74:1ea4 (vf254, speed STDT +0x4c): a free slot of 8 (stage+0x490, 32 bytes: x, y, 0, 0, vx, vy, angle, state
  byte), a random point and direction from the trunk's line (stage+0x37c..0x390, the nodes m74:170c / 1754 read); m74:1bc8
  hands a new slot (state 1) to a Hanenbou ground (vf258) and plays 0x1d2f panned by its x (vf264 = m74:2238).
- The Hanenbou m74:b6b4 (state +0x150): 1/2 flies (gravity STDT-relative [ground data +0x50], angle from its velocity), tests
  the six leaf segments (vf1d4 = m74:bb8c, segment records at +0x160, 40 bytes: the leaf's two lines, refreshed from the turning
  leaves) and the trunk (vf1d8 = m74:be8c), at most [+0x68] bounces; a bounce reflects the velocity about the segment, x0.99 along
  and x0.9 across, and plays the note (m74:c44c: register by the segment's group byte +0x20, note 1..14 by the angle between the
  flight and the segment in 6.43-degree steps) and touches the leaf (vf1e8 → m74:4994: the leafB flash timer 10 and the leaf's
  own 0x1D8A + eighth note, m74:4f98); below the water line +0x168 it slows (x0.2) and sinks (state 3, gravity +0x54) to +0x16c,
  then is done. Its pose: m74:b9ec (x, y, its angle about z; mirrored 180 about y when flying left).
- Not read yet: the pattern table's layout in the file (type 1 index 21, TBRM, 88 bytes), the Hanenbou's ground data offsets
  against the STDT, the leaf segment records' fill, the flowers (grPlanktonFlower: where it lands, effect 0x560001..), the ripples
  (grPlanktonHamon: __scale CHR0 / CLR0 at the water entry), the water surface's draw (m74:46c: 'suimen' / 'water' textures).
What it takes: the scheduler and 8 creatures in the sim (rollback state, about 300 lines: they draw random numbers every
launch), the leaf segments from the leaves' current angles (the turn is already simulated), the note table, the leafB flash in the
present path (the leafA tint is there), the Hanenbou / Flower / Hamon poses as model instances (Mansion's "#N" copies). Then the
probe's timings above are the check: the same five notes at the same ticks for a run with no one near the leaves. The water
surface is a draw of its own (renderer work).
- Trace: tests/brawl/stage_plankton (760 ticks, 0 differing with the fighter's parts and the stale damage left out).

### Hanenbow's creatures as ported (HANENBOW, 2026-12-21)

engine/games/brawl/brawl_gimmick.c (pl_sched, pl_launch, pl_hane_step, pl_collide, pl_landed, pl_rings, pl_flower). Read from the
module (m74) and the tick-330 dump (brawllift/plankton330), checked against two Dolphin probes: stage_plankton (760 ticks) and the
effects-only tests/brawl_fx/plankton_long (2580 ticks, Fox jumping onto leaf D at 300 and 1000).
- The parameters (STDT): +0x4c launch speed 5.885, +0x50 gravity 0.09825, +0x54 sinking gravity 0.006, +0x58 single launch every
  274 frames, +0x60 a pattern chance every 900 frames, +0x64 its chance 25 (compared with a [0, 1) draw, so always
  taken), +0x68 at most 30 bounces, bytes +0x6c/+0x6d the
  repeat range [5, 8). The pattern table is the stage file's TBRM (type 1, index 21): 3 patterns of 8 halfword frame offsets and a
  wait (+0x10): {11,22,129,140,151} / 307 ... (brawl_stage.c reads the first TBRM into BrawlStageInfo.tbrm).
- The scheduler runs 3 times before the first traced tick (the game's stage updates before the match's first frame); our
  first launch is at the same tick as the game's.
- A launch is from the big left leaf's line (stem (-105.38, -28.86) to its tip at the leaf's angle), into the water box
  stage+0x394 (x +-143.86, top 146.69, bottom -58.19: constants read from the dump; their writer wasn't found).
- The leaf records the creatures test (stage +0x1ec, ten 40-byte records, the first six are the tree's leaves A..F) are refreshed
  in the stage's processAnim, after the creatures moved: a creature bounces off the leaf's line of the previous frame.
- **m74:4f98 is grPlanktonAshiba's receiveCollMsg_Landing**, not a creature's touch: a fighter landing on leaves A..J plays
  0x1d8a + floor(8 x distance from the stem / leaf length) and registers a water ring slot (stage +0x3d0, 16 slots of 12 bytes:
  x, y, state byte (0 new, 3 free), the leaf's hit count) that a grPlanktonHamon (m74:d050) plays as its 119-frame __scale clip in
  the leaf's colour. The big left leaf has no landing note. plankton_long: 0x1d8e at 332 and 1032, as the game's.
- The flower (grPlanktonFlower m74:322c / 3734): out at full size while all six tree leaves are at 14 hits, chiming 0x1d2d every
  75 frames; it shrinks over STDT +0x28 (600) frames once one isn't. Not seen in a probe (it takes 84 leaf hits).
- The water surface (vf244 m74:1b20 → vf24c m74:1c64: 192 columns of 12 bytes at stage+0x594, smoothed each frame; vf258
  m74:1fc8 raises 5 columns around a splash by 40 x 0.9 x (3 - |i - 2|)) and its draw (m74:46c, the 'suimen' and 'water'
  textures): not ported, ours is the model's flat water. The bubbles: not found in the module's update (an effect started
  before the first tick, or the draw callback).

## Green Hill Zone (STGGREENHILL, st_greenhill)

- Collision: 50 lines, 11 objects: the main ground (object 9, slopes everywhere), the three crumbling pieces of the dip
  (objects 0..2: StgGreenhillBrk_gake01 the middle -3.5..23.5, gake02 the left -30..-3.5, gake03 the right 23.5..50; module
  indices 0, 1, 2), the walls under them (objects 3..8, to y -160). Blast zone -170 / 190 / 170 / -148.
- A piece (grGreenhillBreak, update m72:a3b4): at 0 it stands up (collision on, hittable, STDT +0x10 = 125 points, a lifetime
  drawn in [+0x24, +0x28) = [5400, 9000) frames) and goes to 1; in 1 it crumbles when its lifetime runs out or its own state
  byte says so (onDamage, m72:bb5c, sets it when the points reach 0): the __Break clip plays, it stops being hittable, the
  landslide sound (SE table entry 0, 0x1D19), and 25 frames later (2) its collision goes; it stays gone +0x2c (1200) frames
  (3), comes back with +0x30 (60) frames left, blinking (visible two frames of four) (4), then stands again. Each piece has its
  own state byte: they crumble one by one (the probe: the right piece's lifetime cut to 10 frames, it alone crumbled at 310,
  was gone at 335, back at 1475, standing at 1535). The poke and watch addresses are in the section above's tools.
- Hit parts: three spheres of radius 10 in the piece's bone at x -10, 0, +10 and heights 7.5 / 7 / 7.5 (middle), 8.5 / 5.5 /
  2.5 (left), 2.5 / 5.5 / 9.5 (right) (m72:a9d0). Each hit takes its damage (as a fighter hit's, after staleness) and spawns the
  dust (0x540001 on the bone) at most every 10..15 frames; the game logs the hit as a hit event with the sphere as `hurtbox`
  and no victim, and the attacker takes no hitlag (stage_greenhill: both pieces' events match).
- Seams (m72:a174): the ledge at a piece's end next to another piece is there only while that other piece is crumbled
  (the joint's flags 0x2000 / 0x4000 set while it stands); the engine moves each seam line to an object of its own and gives it
  its ledge through the object's surface flags.
- When a piece comes back it sets three hits at its spheres (setAttackGimmickDetails: power 0, angle 90, 50 / 100 / 80, size
  10) until 30 frames after it stands: **not applied** (divergence brawl.stage.greenhill-reform-hit).
- The checkpoint post (grGreenhillCheck, claim brawl.stage.greenhill-check, STAGE-BRAWL-B): simulated (gh_marker_step): it comes
  up at its four places in a shuffled order, stands, spins red on any hit (snd 0x1D16; the hit is logged as a piece's), goes down
  and starts over; it falls with the piece it stands on. Its spin hits fighters (BRAWL-STAGE2: brawl_stage_attack_hit, claim
  brawl.stage.attack; 10%, angle 361, 70 / 0 / 70, size 5 at the ball; the fighter who hit it is spared, each other fighter
  once a 60-frame window) and its CLR0s play (grey while it comes up, blue standing, red spinning).
  The places come from StgGreenhillMain's markerPosition01..04 nodes (`brawlmodeltool --nodes StgGreenhillMain - 0`).
- The runners (stGreenhill's scheduler and grGreenhillGuest, claim brawl.stage.greenhill-guests): simulated (gh_guests_step); the
  pose puts each at StgGreenhillRunPosition's ChrRunNode on its own copy of the path (brawl_gimmick_pose_greenhill).
- The main ground's StgGreenhillMain__Loop (the sea, the waterfall, the clouds, the rings, the background's floating platforms and
  flowers) plays on the stage clock (claim brawl.stage.greenhill-loop).
- Trace: tests/brawl/stage_greenhill (580 ticks, 0 differing with Fox's parts on the gentle slope left out: the model tilt,
  brawl.slope.model-tilt). stage_greenhill_slope_run (dash, run, brake and walk over every slope and both seams) and
  stage_greenhill_slope_land (landings on the slopes) compare every field since R10-BRAWL-SLOPES: the floor walk across vertices
  and the pieces' joints (claim brawl.env.ground-walk), the landing's speed along the slope (brawl.ke.land-slope) and the grass
  floor's 1.5 friction (most of the main ground and the pieces' slopes are material 2; brawl.ke.floor-friction).

## Delfino Plaza (STGDOLPIC, st_dolpic): the platform tour (PB-B-STG2A)

*The engine side is `engine/games/brawl/brawl_ground.c` (brawl_ground.h): the module's state as sim state (StageState.game), the
collision placed from it each frame, the render side's pose from it (brawl_stage_eval_pose). Dumps and listings:
`$SM_CACHE_DIR/PB-B-STG2A/` (module 46 in a Delfino match).*

- **The tour.** The platform never moves: the town (StgDolpic_Chikei, drawn at 0.9 its size: grDolpicMainBg vt+0x1CC multiplies
  the model's scale by a 0.9 constant; the probe's node matrices at stage+0x41C are the CHR0's pose times 0.9) plays one of 16
  legs, its CHR0s StgDolpic_Chikei__Cam`a`_`b` (location a to b, 1200 frames, held at the end), and its scene anim
  StgDolpicScn`a`_`b`. stDolpic vf240 (0x81156F38) is the state machine on a timer (stage+0x1DC): the even states wait, the odd
  ones start a leg (the leg's CHR0 and scene, the junction byte, the next stop's collision). Each leg+stop lasts STDT fly + stay
  = 1020 + 1200 frames: the platforms rise in the first `fade` (240) frames, fly, sink in the 240 frames before the town's CHR0
  ends (1020 frames before the timer runs out) and the fighters then stand on the town's own collision at the stop.
- **The route** (vf244, 0x81157CB4): location 1 (the start, no stop) to 2 or 3; 2 to 4 or 5, 3 to 5 or 6, 4 to 7, 5 to 7 or 8, 6
  to 8, 7 to 9 or 10, 8 to 9 or 10, 9 and 10 back to 1. At each junction a randf under STDT+0x08 (0 on the disc) repeats the
  junction's last pick, else the other: after its first (even odds) pick a junction alternates. The draw is `rng.dolpic_route`
  (the probe's site 0x81157CEC; brawlsim serves it). The first pick is made 3 updates before the match's tick 0 (the timer is
  2217 as tick 0 starts): no trace holds it, so the suite's scenario uses the seed (5) whose first leg is the one our first draw takes.
- **The platforms** (grDolpicAshiba vf1d0, 0x8115B6DC): the floating platform (Dodai1) and four layouts of soft platforms
  (A..D, the STDT bytes +0x18..+0x21 per stop state); each layout byte (stage+0x1F5+layout) 0 rises, 1 up, 2 sinks, 3 down.
  The offset is -80 + 80 sin(90° p) rising, -80 sin(90° p) sinking (p over 240 frames, quantised (int)(16384 p) / 256 as SinFIdx
  takes it); the collision comes on the update after a rise starts and goes when the Fade CLR0 (120 frames, played forward) ends.
- **The stops' collision** (sets 50..58, bound to StgDolpic_RantouPoint02..10): the destination's collision comes on at the leg's
  start, or 600 frames in when a stop is being left (vf26c / vf254); the stop left behind keeps its collision those 600 frames on
  the module's own matrix (vf258: stage+0x714 = trans(0, -f31) * scale 0.9, f31 its node's distance from the origin), so it stays
  at the origin and sinks as the town flies off. A stop's collision is placed at its node's position and axis lengths without its
  turn (the probe: at location 2, turned 40° about the vertical, the fighters stand on its sloped floors at 0.9 their size across).
- **Checked against the probe** (tests/brawl/stage_dolpic, seed 5; 6000-tick research runs with peeks of stage+0x1D8..0x1F9,
  +0x41C.., +0x744): the state, timer, layout bytes, the platforms' substates and offsets every tick; the route's draws; the
  descent (the fighters 1.55 down at tick 960, exactly); the stops' heights (location 2: -22.86 / -22.31 against our -21.86 /
  -22.00 after a landing 2.7 to the side; location 4: Fox -6.10 exact; locations 7 and A layout: 27.23 / 38.42 against 27.09 /
  38.28). Rising platforms pick up fighters standing on a stop (EnvRules.ground_cross_rising).
- **Off / not done**: the water (stTrigger water areas at stops 1-5: swimming isn't simulated), the per-stop stage positions
  (vf260 reloads the respawn and item points from BRRES 112..123; ours keep index 100's), the per-stop camera limits (vf208), the
  stage's sounds (the platform hum 0x1B4D, the SE points 0x1B54..57, the crowd 0x1B58..5F) and the seagulls' effect (0x340001).
  Render: the floating platform is drawn (STAGE-BRAWL-A, 2026-12-21: it is all translucent, and models.c drew the stage in groups
  by light set and fog, so the town's later groups of opaque parts covered it; now every group's opaque draws go first). The
  platforms' Fade, the water's and the town's texture scroll, the bells and the gulls are bound by their one phase (claim
  brawl.stage.anim-names). The platform's paleness and the legs through the sea (BRAWL-STAGE2) were one bug: the platform blends
  and its z mode updates depth, but the renderer wrote no depth for blending draws, so the sea drawn after it covered its rim
  and legs. Brawl's blending draws now write depth by their z mode (RM_ZWRITE_BLEND, claim brawl.model.xlu-zwrite); the colours
  match the game's at tick 300 and the town's tower under it fades into the sea as the game's does.

## Luigi's Mansion (STGMANSION, st_mansion): pillars, rooms, collapse and rebuild (PB-B-STG2A whole, PB-B-STG3 hazards on)

*Dump and listings: `$SM_CACHE_DIR/PB-B-STG2A/mansion.*` and `PB-B-STG3/dumps/man4.*` (module 47); the engine side is
`brawl_gimmick.c` (the `mn_*` functions; state `MnState` in StageState.game), the pose through brawl_ground.c `mansion_pose`.*

- stMansion builds grMansionGround, two ghost floors (grMansionFloor), four breakable rooms (grMansionAreaUp / AreaDown: StgManshon00LU /
  LD / RU / RDClash, each with a 46 / 47-frame break CHR0 / VIS0 / CLR0), two rubble models (AreaBreak: LDCollapse, RDCollapse) and the whole
  mansion's (LRAllCollapse), four pillars from one model (grMansionPillar: StgManshon00Pillar, a 30-frame break clip) and a front wall
  (grMansionFront). The four rooms share one byte each (stage+0x24c..f: **left upper, left lower, right upper, right lower**).
- **Rooms and collision.** The upper rooms (objects 5 / 7) are the top floors (y 70.45); the lower rooms (objects 4 / 6) hold the
  floor at y 34.78 (where the game puts ports 0 and 3), the soft platforms at 14.37 and the walls. A room's collision is bound to its model,
  whose y scale is `max(progress, 0.001)` (m47:9bbc, m47:22fc): 1 while the mansion stands, 0 when it is down, growing over the rebuild.
- **The pillars** (m47:31d8 onDamage, m47:1fac): 25 points (STDT +0x24) for the upper ones, 35 (+0x20) for the lower; the lower take damage only
  once the room above has collapsed (the byte before their own is 2), else a spark (effect 8) alone. Every hit plays one of four crashes
  (0x1b60..63) and freezes the attacker like any hit (hitlag 10 / 9 / 9 for 14.7 / 12.6 / 11.34); the dust (effect 7) at most every
  10..15 frames; the pillar shakes (0.5..1.3 up, every third frame, 2.5..5 frames). At 0 points the room's byte becomes 1; the pillar
  breaks (effect 5, quake 5, one of 0x1b64..67), its clip plays 31 frames, it is hidden until the rebuild.
- **A room** (m47:a20c / a698): byte 1: collision off, 10 frames, dust (effects 1..4) and one of three falls (0x1b68..6d), quake 4,
  then its break clip plays 47 / 48 frames (the room is drawn from its frame 0; the lower room at frame 1 once the room above is down),
  then the byte is 2 (the crash 0x1b6e, quake 4 / 5) and the room is hidden; a lower room shows its rubble model from then on.
- **The stage** (m47:f78): with all four at 2 they become 3 (the whole mansion down: the all-rubble model shows, the lower rubble models
  hide), for STDT +0x0 = 1200 frames, then 4 for +0x4 = 120 frames (quake 1, the front wall's flash: effect 6 and 0x1b6f), then 0.
  **Progress** (stage+0x214) is 0 while down and `1 - timer / 120` during the rebuild: the rooms' models and collision grow with it, the
  floors rising 70.4524 / 120 a frame (the probe: Fox standing on the ground is picked up by the rising upper floors and carried
  to y 70.46); a point on a floor moves by its rest height times the growth (`brawl_line_speed`).
- **Checked** (stage_mansion_break, 2400 ticks, 0 differing: DIFFX leaves out the first tick of the pick-up): four Foxes break the
  upper pillars (323 / 329), then the lower (555 / 561): pillar points, room bytes, collision, the fighters falling and riding the
  rebuild up, every tick. `BRAWL_PROBE_WATCH` of the stage (0x8154e488, 0x8154e4cc), the pillars (+0x150..) and the rooms gave the
  state machine and timers (same heap addresses for the same four fighters).
- **Not done** (divergence brawl.stage.mansion-presentation): the ghost floors (grMansionFloor m47:bb50: collision and model off at the
  start, an appearance every STDT +0x2c..0x30 = 300..1800 frames, up for +0x34..0x38 = 600..1200 frames, bobbing), the front wall's
  fade, the scene's lighting steps, the effects at the models' bones (ours at the pillar's middle), and the effects are not visible in the
  side-by-side frames (spawned and counted: open). The protected lower pillar's no-damage branch is read from the code, not exercised.

## PictoChat (STGPICTCHAT_en, st_pictchat): the base floor, drawings off (PB-B-STG2A)

- stPictchat vf244 (0x81148F18) waits a random STDT time, then picks the next of 27 drawings from a shuffled list (reshuffled
  through vf24c when used up), plays its sound (0x2057 + drawing), and runs it a random STDT time; each drawing is its own ground
  (grPictchatPict001..027, the attacks grPictchatAttack00x: fire, spikes; springs, ladders; a wind trigger) with collision objects
  bound to its StgPictchat00P<nnn> model.
- Here: no drawing is chosen: their 85 collision objects are off and their models hidden; the base floor (object 78, sloped ends
  with the ledges at x ±80) matches the probe up to the run down its slope (the shared slope gap).

- **The scheduler, from the lift** (PB-B-STG3, listing `PB-B-STG3/lst/pict1.lst`; not run): stPictchat vf244 (m73:1cac): state 0 waits STDT +0x4 ..+0x8
  frames (the first time STDT +0x0 with sound 0x1d1d), state 1 takes the next drawing from the shuffled list at stage+0x1e5 (27 bytes, reshuffled by
  vf24c m73:28b8 when used up), plays its sound (0x2057 + drawing) and runs it STDT +0xc ..+0x10 frames, state 2 waits that out, then sets the
  command byte stage+0x1e1 = 29 (the drawing's ground erases itself and answers 30), state 3 waits for the 30 and starts over. Each of the 27
  drawings is its own ground class with its own draw-in and erase animation and, for the fire, spikes, faucet and wind ones, attacks: a
  generic scheduler without them would not match the game's timing. Left for a fresh agent per group of drawings.
- Norfair (not started in PB-B-STG3): the module's events (stNorfair +0x244 m54:1e60) are in the section above; the lava's and the walls' hits are
  stage-owned attacks, for which the Brawl hit phase has no path yet (divergence brawl.stage.greenhill-reform-hit names the same gap).

## Lylat Cruise (STGSTARFOX_GDIFF, st_starfox): the background cycle (BRAWL-STAGE2)

- The backgrounds are four more files (STGSTARFOX_ASTEROID, _BATTLESHIP, _CORNERIA, _SPACE), loaded with the ship's
  (brawl_model.c kStageExtra); the ship's GDIFF archive carries its motions and the warp tunnels.
- stStarfox's phases (claim brawl.stage.lylat-cycle): load the next background, warp out (Warp03), stay its drawn time
  (asteroid 1000..1700, battleship 2900, Corneria 2300, space 3000..3500), warp in (Warp01), end, ask for the next; the order a
  shuffle of the four that never starts with the last one played. The ship plays its ZGdiff clip per background, the scene is
  the background's (or WarpScene<letter><nn> through a warp). Sounds: warp out 0x1C09, warp in 0x1C08, the ambient 0x1C0A, the
  Great Fox 0x1C19 in space while it stays, and each background's SeSeq table on its own clock. Simulated in brawl_gimmick.c
  (BRAWL_GIMMICK_STARFOX, cosmetic: no collision moves); the trace has "stage": {ph, kind, rem}.
- Draw order: the backgrounds first, then the tunnel, then the ship (stage_draw_rank): the game sorts translucent models back to
  front by view z, ours keeps the model list's order otherwise.
- Not done (divergence brawl.stage.lylat-extras): the ship's tilt with the wind, the backgrounds' effects (0x4400xx lasers and
  explosions), the sounds' pan, the game's random stream for the order.
