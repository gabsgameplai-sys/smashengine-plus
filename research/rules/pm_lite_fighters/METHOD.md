# PM-lite fighter tuning: the method

The PM-lite pack (`data/packs/pm_lite.toml`) gives Brawl Melee's mechanic rules (research/rules/knobs.md). This folder moves
the shared cast's own numbers toward Melee's as well: one file per fighter, the pack entries generated from it. Fox and
Marth were the pilot; every later fighter follows the same steps (the checklist at the end).

## 1. The target

* **Melee's own numbers, nothing else.** The Melee column is our Melee engine playing Melee's own files (the decomp is its
  specification; its traces are the regression check), measured by `frontend_pmlcheck`. The attribute values are read from
  the fighter's file (`smdev params melee FIGHTER`, ftCo_DatAttrs). The SSBWiki tables (`research/movesets/`, the moveset tool) are a cross-check of
  names and damage only: they carry no frames.
  Project M's and Project+'s values are never looked up or copied; where "toward Melee" needs a judgement it is ours and the
  table's "why" says it.
* **What is tuned:** for the moves both games share, startup, the active window, the first actionable frame (IASA or the
  natural end) and the aerials' landing lag; the movement attributes (section 5). **Not tuned unless a move plays a different
  role without it** (say why): damage, knockback, angles, hitbox sizes, weight. **Left alone:** Brawl-only moves, and specials
  whose length is their own code (distance, a held button, a helpless fall); write them in the table with ours = Brawl's.
* **No engine change per fighter.** Everything is a pack entry through an existing key space, so it can be moved in the lab
  panel. A value with no key gets a general key (as the motion-timing space was added here), never a per-fighter branch.

## 2. Measuring (both games alike)

`frontend_pmlcheck --measure GAME FIGHTER [--pack FILE] [--move NAME]` plays each move on Final Destination (the first stage in
both games) through the frontend session, headless, and prints one line per move. Ticks count from the move's first tick (1),
the convention of Melee's frame data:

| field | how |
|---|---|
| startup / active_end | first / last tick with a hitbox (or a Brawl catch box, a Melee grab box) out after the tick |
| faf | first tick a new jump starts, jump pressed on every other tick from tick 2 (two runs, even and odd, input buffer off): one measure for an IASA and a natural end, whatever order each game runs its script and its interrupt check in |
| landing | aerials: put just over the floor at the middle of the active window (another active tick when that one is an auto-cancel window); ticks from the landing's first tick to the first actionable one |
| jumpsquat | ticks in the jump squat |
| movement | run speed, fall / fast-fall / air speed (units per tick), full / short hop height and air time; heights from the floor as found once the fighter stands on it (a Melee fighter drops in from 10 units up, and a floaty one is still falling on tick 20). Brawl's run speed follows its run motion (calc_walk_speed: Mario's swings 1.04..2.09 per tick), so it is the mean over one loop of that motion; the drag: the slide to rest after a 6-tick dash and a run let go (slide6 / slide25, with their ticks), a dashing short hop's second air tick x (hop_vx) and its x to the landing, without and with a nair (hop_drift / nair_drift) |

The moves are the same inputs in both games (`kMoves` in `engine/frontend/tests/pmlcheck.c`): jab, the tilts (the stick held
before A), the smashes (C-stick), dash attack, grab, the five aerials (from a jump, 170 units up with no speed, past the stage's edge so no floor ends the move: Brawl's down air
fast-falls there, and Falco's 3.5 fast fall reached the floor before his ended; the landing runs stay over the stage), the four
specials from the ground. That is also how a Brawl move is matched to its Melee counterpart: **the same input in the same
situation**. A move with no counterpart (a Brawl-only special) is left alone; a counterpart that is a different move (Fox's
bair: one strong kick in Brawl, a long kick with a weak late hit in Melee) gets a judgement in the "why".

Chains (jab 2 and 3, rapid jab, Dancing Blade's later swings), smash charges, throws and the specials' air versions are not
measured yet: the recipe list is the place to add them (a recipe, then `measure` again).

## 3. How a Brawl move's timing is changed

A Brawl move is its subaction's scripts on its animation's clock: a timer counts animation frames, the hitboxes and the
Allow Interrupt (64 00) come at frames, and the status ends with the animation. A Frame Speed Modifier (04 07) changes that
clock for all of them at once; it is how the game itself retimes a move. Changing one timer's frames would move one event
away from its animation and from the events around it, and cannot change when the animation ends.

**Motion-timing keys** (key space `SM_PK_BRAWL_TIME`, `engine/games/brawl/brawl_tune.c` "motion timing") do what a frame speed
modifier does, from the pack, without editing a script: up to four knots on one subaction's frames, each with the clock's
multiplier from the knot before it (frame 0 for the first) up to it; past the last knot the script's own rate.

```
"brawl.time.50.f1@fox" = 5        # subaction 0x50 (AttackS3S), knot 1 at animation frame 5 (the hitbox's frame)
"brawl.time.50.m1@fox" = 1.2500   # frames 0..5 at 1.25x: 5 frames in 4 ticks
```

The animation, the main and "other" scripts and the effect and sound threads all step by the same amount, so every event
keeps its frame and its order: nothing in the script logic changes, only when its frames come. A knot is crossed exactly (a
step that would pass it stops there and spends the rest of the tick at the next multiplier). A multiplier without its knot runs
to the motion's end (a lone `m1` is the simplest lab edit: the whole move faster or slower).

The generator puts the knots on the measured Brawl points: the startup tick's frame, the frame on the tick after the last
active one (the hitbox's removal), and the frame on the tick before the first actionable one. For a knot at frame F reached
on tick T, wanted on tick T', the multiplier is (F - F_prev) / (T' - T'_prev), from the subaction's first tick. It is written a
little above the exact ratio (1e-4 more at the fourth decimal): the script's timers and the animation frame are separate f32
sums, and an exact 1.2 can leave a timer a hair above 0 on the tick it should fire. A segment that keeps its length stays 1.

Limits that follow from the clock:

* An event cannot come on the subaction's first tick unless it is at frame 0 (the first tick runs only frame 0's events): a
  hitbox at frame 2 can come on tick 2 at the soonest. Melee's frame-1 shine is out of reach this way: the shift below reaches it.
* A multiplier above 1 passes several frames per tick: a one-frame hitbox can be created and removed in the same tick and never
  be out. Knots on the startup and the removal frames prevent that (the active segment's own multiplier is at most 1 unless
  the table shortens it).
* A script that already changes its own rate inside a segment (a Frame Speed Modifier of its own) is warped on top of it; the
  generator notes such a subaction ("does not run at rate 1") and the check decides.
* A move over several subactions (a smash's start and swing, a special's phases) is timed in the subaction its points are in;
  the generator refuses points that need two subactions retimed. Earlier subactions keep their length. A subaction whose points
  all keep their ticks takes no knot (Ganondorf's Wizard's Foot: its end subaction changes its own rate and stays as it is).
* Interrupts a status grants by its own counter (not by the script) do not follow the clock. The aerials' landing is one:
  its interrupt comes at the landing-lag attribute's tick (below).

**The earlier-hitbox shift** (`brawl.time.<subaction>.h@<fighter>`, whole frames 0..10, the same key space; `brawl_psa.c`
`hb_shift`): the subaction's main-thread hitbox events (06 00 / 06 15 / 06 2C, and their changes and removals 06 01..06 04, 06 14,
06 1B) run that many animation frames before their own; the animation and every other event keep theirs. While the main thread
waits, a scan walks its script ahead over a straight run (timers, and events that keep their frames: sounds, effects, hurtboxes,
grab boxes, interrupts, movement), stopping at anything that branches, changes the clock or sets a variable, and runs each hitbox
event due within the shift; the thread then skips as many hitbox events as were run ahead, so each runs once, in order. Hitbox
events of the other threads are not moved. It is for rows the clock cannot reach (the first-tick limit above), and is small: the
table says where it is used. In the table it is a row `| move | shift | 0 | - | S | why |`: the generator writes the key on the
startup's subaction and moves that subaction's hitbox points (the startup, a removal in the same subaction) S frames back before
it puts the knots; a point that lands on frame 0 comes on the subaction's first tick. A startup wanted on a subaction's first tick
with no shift row is refused ("needs the earlier-hitbox shift").

**Landing lag.** Landing_Attack_Air allows interrupts when its counter reaches (int) the aerial's landing-lag attribute
(`brawl.attr.nair_landing_lag` ... `dair_landing_lag`, IC 2977 + the motion kind) and plays the landing motion over
lag x (1 + IC 3232) x `rule.landing.lag_mul`. So the first actionable tick is the attribute itself, in Brawl and with the pack:
set the attribute to Melee's lag. (The pack's lag multiplier 0.815 only shortens the animation, 1.35 x 0.815 = 1.1 x the lag,
which the interrupt comes before; an L-cancelled landing, total x 1/2, ends with the animation: about half the lag.)

**Jump squat.** `brawl.attr.jump_startup_time` (int IC 23002) is the jump squat's ticks in both games (Fox: Melee 3, Brawl 4,
measured). The squat plays its motion at (length / IC 23002) a tick and ends with it; Brawl's initStatus nudges only a rate
below 1, so a rate above 1 whose f32 steps sum short of the end (Link's 7 frames in 6 ticks: 6.9999995) ends a tick late. The
generator then adds `brawl.time.14.m1` 1.0001 on the JumpSquat subaction (`squat_nudge`), which lands it on the attribute's tick.

## 4. Units

Both games share the world scale: Final Destination's edge is at x 86.9 in both (`--move geom`), both run at 60 ticks a
second, and the attributes below are read by the same formulas (claim `brawl.attr.melee-meaning`). So **a Melee value maps to
Brawl unchanged**: speeds and accelerations in units per tick (per tick squared), frame counts in ticks. The fighters' models
differ in size (Fox's model scale 0.96 in Melee, 1.08 in Brawl; Brawl's ECB is taller), which changes reach and hurtboxes, not
the movement numbers; model scale is not tuned.

## 5. Attributes

Melee `ftCo_DatAttrs` field -> Brawl `brawl.attr.<name>` (IC), mapped by what the reader does with it:

| Melee | Brawl | IC | what |
|---|---|---|---|
| walk_accel_mul / walk_accel_base | walk_initial_velocity / walk_acceleration | 3001 / 3002 | walk acceleration: stick x mul + base (BrawlCrate's labels are guesses) |
| walk_max_vel | walk_maximum_velocity | 3003 | walk speed |
| ground_friction | stopping_velocity | 3004 | traction (Brawl's dash and run brake also times common IC 3128, 1; x IC 3119, 2, above the walk speed: `rule.friction.recheck`) |
| dash_initial_velocity | dash_and_stopturn_initial_velocity | 3005 | the dash's start speed |
| dash_accel_mul / dash_accel_base | stopturn_deceleration / stopturn_acceleration | 3006 / 3007 | the dash's acceleration (labels are guesses) |
| dash_max_velocity | run_initial_velocity | 3008 | run speed |
| jump_startup_time | jump_startup_time | i23002 | jump squat ticks |
| jump_h_initial_velocity, jump_v_initial_velocity, ground_to_air_jump_momentum_multiplier, jump_h_max_velocity, hop_v_initial_velocity, air_jump_v_multiplier, air_jump_h_multiplier | same names (air_jump_h_multiplier_q) | 3012..3018 | the jumps |
| gravity, terminal_velocity | gravity, terminal_velocity | 3023, 3024 | the fall |
| air_drift_stick_mul / aerial_drift_base | air_mobility / air_stopping_mobility | 3027 / 3028 | air acceleration: stick x mul + base |
| air_drift_max | maximum_h_air_velocity | 3029 | air speed |
| aerial_friction | horizontal_momentum_decay | 3030 | air friction |
| fast_fall_velocity | fastfall_terminal_velocity | 3031 | fast fall |
| landingair{n,f,b,hi,lw}_lag | {n,f,b,u,d}air_landing_lag | 2977 + kind | landing lag (section 3) |

Not mapped, on purpose: weight (knockback: a judgement per fighter, listed as an open question), max jumps (the same),
ground / air hard speed caps, Brawl-only fields (gliding, footstools, crawling, tether, the item-throw speeds).

**What the movement check found (pilot):** with Melee's attributes, Fox's and Marth's run, fall, fast-fall and air speeds come
out as Melee's to 1%. Jumps came out lower by exactly one tick of rise (Fox's full hop 27.6 for Melee's 31.28; 31.28 - 27.6 =
3.68, his jump speed): `rule.physics.delay` 0 moves the arc a tick earlier but its first tick rises by the jump speed less one
frame of gravity, while Melee's Jump skips gravity on its first physics frame (`ftCo_Jump_Phys_Inner`), so its first rise is the
full speed. **`rule.physics.takeoff_gravity` 0** (in the pack; research/rules/knobs.md) takes Melee's order for ground jumps, and
the hops now come out as Melee's tick for tick (Fox 31.28 / 10.65, Marth 35.09 / 13.995); the check tests the full and short hop
heights (1%) wherever the jump speed and gravity are Melee's. Aerial jumps take gravity on their first frame in both games. The
hops' air times stay 2 ticks short (Fox 33 / 19 for Melee's 35 / 21): the arcs are the same, but Melee's airborne ECB sits above
the position, so a Melee fighter lands 2 ticks after his position passes the floor and a Brawl one as it reaches it. That is the
fighters' shapes, not tuned (section 4); the check does not test air times.

**The drag (PB-W-PML-DRAG, the player's playtest 2026-12-09):** with Melee's traction and air friction, Fox still stopped short:
Brawl keeps 0.3 of a dash's speed when it ends in a stand (IC 3125), starts a run brake at most at the dash's start speed (IC 3005,
1.9 under his 2.2 run), clamps a ground jump's x speed to the air speed at takeoff (and again when an aerial starts), and never
doubles the traction above the walk speed in a stand, a landing or a jump squat. The pack's `rule.dash.keep_speed`,
`rule.jump.keep_speed` and `rule.friction.recheck` 1 (research/rules/knobs.md) take Melee's, and the check tests the slides (1%)
and the hop (hop_vx 6%, the drifts 15%; `kPhysTol` in pmlcheck.c) against Melee's measure. The slides are Melee's to 0.6%; the hop
leaves 5% slower (Brawl's jump squat starts after the tick's move, so its first tick is still the dash's) and its drift is 8-12%
short with the air time (Fox 23.70 for 26.79, nair 23.70 for 25.78; Marth 37.79 for 41.22 / 42.18).

## 6. The table

`<fighter>.md` holds two tables, the generator's input (column order fixed):

```
| move | field | Brawl | Melee | ours | why |
| fsmash | startup | 13 | 12 | 12 | Melee's |
| attribute | Melee name | Brawl | Melee | ours | why |
| gravity | gravity | 0.175 | 0.23 | 0.23 | Melee's |
```

`field` is startup, active_end, faf, landing (aerials) or shift (the earlier-hitbox shift's frames, section 3; Brawl 0, Melee
`-`). Brawl and Melee are the measured values; **ours** is the tick (or
value) the pack must give, `-` for a field that is not ours to check (a special's end lag that is a helpless fall). A row whose
ours equals Brawl's changes nothing. "why": "Melee's", "same", or the judgement in a sentence.

Two more kinds of row and one generator table:

* `| movement | run_speed | B | M | - | why |` (any of run_speed, fall_speed, fastfall_speed, air_speed, fullhop, shorthop): that
  movement measure is not checked although its attribute is Melee's, because something other than the attribute sets it
  (Falco's and Jigglypuff's runs: Brawl's Run eases toward the run speed by a fraction of the gap a tick, a rule's business; falco.md, purin.md).
* A fighter whose partner reads pack entries of its own (Nana, Brawl ftKind 0x10, plays Popo's files): `PARTNERS` in
  tools/pm_lite_gen.py writes every entry of the first for the partner too, and the check reads the partner's attributes from a
  match of the first (popo.md).
* The table's file, the measured file and the pack's `@owner` are the fighter's kind name (`purin`, `popo`), not fighters.toml's.

The faf probe counts the multi-jumpers' air jumps (Brawl's Jump_Aerial_Multi; Melee's JumpAerialF1..F5 for Kirby and Jigglypuff),
so their aerials' interrupts are measured like everyone's.

## 7. Per-fighter checklist

1. `ninja -C build frontend_pmlcheck meleetool brawltool` (the attributes come from the tools), then `tools/pm_lite_gen.py measure FIGHTER` (writes `measured/FIGHTER.txt`: both games'
   lines and both attribute sets; a minute at most).
2. `tools/pm_lite_gen.py draft FIGHTER > FIGHTER.md`, add a short header (what changed, what was a judgement), then go through
   every row: ours = Melee's unless the move plays a different role or is not ours to time (specials' own code, helpless falls,
   a Brawl-only move); write each judgement in "why". Check that each line measured the move it names (`statuses=`: a smash
   instead of a tilt, a walk or a squat before the attack) and that names and damage agree with the SSBWiki tables (section 1;
   they carry names and damage, not frames).
3. `tools/pm_lite_gen.py gen` (rewrites the generated section of `pm_lite.toml` and `expected.txt`; read its notes).
4. `ninja -C build frontend_pmlcheck && build/frontend_pmlcheck`: every line must pass. A miss of one tick on a move whose
   subaction "does not run at rate 1" usually means its own frame speed changes inside a segment: leave that field at Brawl's
   and say so, or teach the generator a knot at the script's own rate change (a general change, for every fighter).
5. Look at the move in the app's lab panel (Recent shows `brawl.time.<subaction>.*` for the move just played) if something
   reads oddly; a still frame with the app's headless `--screenshot` if needed. Never open a window.
6. Commit the `.md`, the measured file, `expected.txt` and `pm_lite.toml` together.

## 8. Checks

* `frontend_pmlcheck` (ctest): the key space's names and ranges (the shift's too); then every line of `expected.txt` with the
  pack (frames exactly, attributes to 1e-4, movement speeds, hop heights and slides to 1%, the dashing hop's speed and drift to
  6% / 15%: section 5).
* `frontend_brawlrules`: `pm_lite.toml` parses with every entry known, holds only Brawl's rules and Brawl fighters' own numbers,
  plays to the same bytes on two machines and after a restore and resim.
* With no pack nothing changes: the timing read is skipped unless a pack or an edit is active (`brawl_motion_step`), so the
  Brawl suite stays at its baseline.

## 9. Decisions (the player, 2026-12-08) and the work they imply

* **Hop heights: one rule, not per-fighter jump speeds.** A pack rule (a general key, e.g. under `rule.physics`) makes a jump's
  first rising tick take the full jump speed, as Melee's order of the gravity update does; Melee's jump-speed attributes then
  give Melee's hop heights and air times for every fighter at once, and the check tests hop heights again. Brawl with no pack is
  unchanged. A sim change: `NETPLAY_BUILD_ID` bump. Built (PB-M-PMLRULES): `rule.physics.takeoff_gravity` 0, section 5 (the
  heights are Melee's; the air times differ by the landing's ECB).
* **Timings follow the animation.** Where Brawl's move is slower than its Melee counterpart, the motion-timing knots speed the
  animation up (section 2, as the pilot does) so the move comes out on Melee's frames with the animation still matching.
* **Hitboxes may come a few frames earlier.** Where speeding the animation alone can't reach Melee's frame (the first-tick limit
  in section 2, e.g. Melee's frame-1 shine), a new general key may move a subaction's hitbox events a few frames earlier than its
  animation (a small shift, said in the table's "why"; never a per-fighter branch). Built (PB-M-PMLRULES): `brawl.time.<sub>.h`,
  section 3; Fox's Reflector uses it (2 frames).
* **Specials with a Melee counterpart are tuned like any other move** (startup, active window, end), with the two tools above.
  Specials whose length is their own code (distance, a held button, a helpless fall) stay as section 1 says.
* **Weight moves to Melee's** (decided 2026-12-08: Fox 80 -> 75, every fighter likewise): the weight attribute joins the mapped
  attributes (section 5) and the check tests it.
* **Fox's bair stays Brawl's** (decided 2026-12-08): a different move in each game, not retimed. The same goes for any move whose
  Melee counterpart is a different move: left as Brawl's, the "why" says so.
