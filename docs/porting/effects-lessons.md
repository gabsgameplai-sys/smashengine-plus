# Effects work: method and checks

How to check and fix a fighter's, an item's or a stage's effects (and the sounds that go with them) in any game. The rules
below come from many porting passes; each was learned by losing time without it.

## Do this first

1. **Diff the requests before looking at pictures.** Record the scenario in the game with the effect and sound log and diff
   it against ours: Brawl `tools/fxrec.sh SCEN...` then `tools/fxdiff.py [--life F]` (ours: `brawlsim --fx-out F` /
   `--fx-life-out F`); Melee `tools/melee_fxdiff.py`; Smash 4 and Ultimate the FX sweep (docs/porting/fx-sweep.md) or
   `tools/ult_fxcmp.py` on one scenario; sounds `tools/brawl_sndcmp.py`, `tools/ult_sndcmp.py`, `tools/sfxdiff.py`. A missing
   effect is almost always named by the diff in minutes. If the requests match, the bug is in the presentation layer (emitter,
   model, renderer), not the script.
2. **Then look at the game's frame and ours of the same tick**: `tools/sidebyside.py --game G --scenario S --tick T -o out.png`
   (docs/porting/sidebyside.md). Ours is the suite's own run drawn tick for tick, with the game's camera. Do not line frames up
   by hand with the app's `--shot-at`, `SM_SHOT_WORLD`, `--quit-at`, `SM_DEMO_SCRIPT` or a fitted `SM_MATCH_CAMERA`.
3. **For Ultimate geometry, compare draws in world space**: docs/porting/ult-effects/drawdiff.md; the format and its open rows
   are in docs/porting/ult-effects/FORMAT.md (run its per-fighter checklist).

## What "matches" means

A spawn diff is necessary, not sufficient. For every effect check: spawn tick, **end tick**, **spawn count per tick**,
**attachment** (bone or world, follow or placed), position / rotation / scale, **animation** (model, texture or material,
particle curves) and motion (shake). Compare the counts per tick, not only "the first spawn is right": a script thread that
ignores a wait opcode can spawn the same effect every tick.

## Rules that held across games

- **No invented constants.** Shake tables, body-effect points, lifetimes, sizes: the real values are in the game's data or
  code. If a number is not read from the game, call it a guess in the code, the divergence and the report, and look for the
  table before shipping it.
- **Lifetimes are rules, not noise.** A life difference of the same sign on every instance of one effect is a rule: look for the
  object that owns the effect and the request's end flags (the end-with-the-action flag, the group bit, the model animation's
  loop word) before touching any lifetime. A slot typically ends when its model's animation has run out and all emitters are
  dead; a model without an animation runs on. A difference whose sign flips with a hit is hitlag: an effect's clock stands in
  its owner's hitlag.
- **Look at the texture first.** For a "wrong shape", "flat square", "missing glow" or "clipped" report, dump the emitter's
  textures (Brawl `brawlefls --survey`, Ultimate `ulteffecttool PKG png DIR SET`) and its blend / wrap state before touching the
  renderer. A sprite sheet often explains the shape at once.
- **Isolate one emitter at a time.** Render one emitter set or emitter alone (Ultimate `SM_ULTFX_SETONLY=<SET>`,
  `SM_ULTFX_EMIT=a,b`, `SM_ULTFX_DUMP=`) at a close camera and compare it with the game's frame of the same age. Do not tune the
  whole look at once.
- **Articles and props: positions before pictures.** Print the game's article rows (kind, state, motion, frame, position) per
  tick next to ours before laying anything out. A prop the game lists at position 0 is carried or constraint-held on a fighter
  bone (fix its pose binding, not the sim); a fixed position with a running animation frame means the clip is the picture.
  `SM_ARTMODEL_LOG=1` lists the models and bones the app binds.
- **Logs before frames in the app.** `SM_FXLIFE_LOG=1`, `SM_FXMODEL_LOG=1` (Brawl), `SM_PTCL_LOG`, `SM_PTCL_EMLOG=1`,
  `SM_S4FX_LOG=1` (Smash 4), `SM_ULTFX_ARTDBG=1` (Ultimate) print what the presenter started, refused or never played. A
  model refused for an unsupported material shows only as a missing picture otherwise.
- **Unknown script commands are dropped silently.** When an effect never plays, check that every effect / sound / visibility
  command of the move's scripts is decoded (an unknown command is a no-op), and that the weapon's own effect script runs.
- **Check rotations and sounds per object.** Every effect pass checks each object's rotation (facing both ways, mirrored
  fighters, joint frames) and its sounds, not only placement and timing.
- **Lighting and colour: read the game's constants.** For brightness or hue differences, turn bloom off (`SM_BLOOM=0`), then
  compare the game's constant buffers for the draw with ours; fit nothing until the per-tick diff is flat.
- **Headless frames are not the playtest.** Use them for placement and lifetime; appearance over time (fades, material
  animation, colour flashes) is confirmed by frame strips and, in the end, by a playtest.
- **One sample is not a rule.** A rule found on one recording needs a second recording (another fighter, another angle) before
  code relies on it; record it as a claim (`research/<game>/claims.toml`).
- **A movement port starts motions, and motions carry sounds and effects.** When a follower gains new statuses (Smash 4's
  Pikmin line jumping, falling and landing, R9-S4-PIKMIN), their motions' sound and effect scripts start running too; diff
  the sound and effect logs of a recording that shows the new statuses before calling the port done (that pass was left
  for the Pikmin's Jump / Fall / Landing: the positions were compared, the sounds were not).

## Facts worth not re-deriving (Brawl)

- `soEffectModuleImpl::req` ids index ef_common's EFLS directly: `file << 16 | EFLS index` (file 0 = ef_common; a fighter's file
  = ftKind + 1). EFLS entry: the first short is the effect model's ARC index (-1 none), the second a running count.
- Effect spawning: PSA module 0x11 events -> `brawl_gfx_op` -> SimEvents 0x1100-0x1115 -> `brawl_vfx.c v_spawn`; a hit's
  victim-side effects are `BRAWL_EV_HIT_FX` -> `brawl_hitfx_plan` (brawl-facts.md §11, §12; research/brawl/effects_gap.md).
- Hit sparks are world-placed and unattached. The victim's body-effect points are `{node, x, y, z, w}` entries at misc+4 of the
  fighter pac; node -2 is a round robin.
- `BRAWL_PROBE_FX=ec,life` records slot lifetimes, attachments and the shake table; `build/brawlefls` lists EFLS entries;
  `tools/tracetl.py TRACE fx hits` reads a trace.

## Running tools in parallel

Parallel work trees need their own output folder (`SMDEV_OUT`). Pass `--library <own empty file>` and `--log-dir <own folder>`
to every app run, including `--help`, so no run writes into the user's library or logs.
