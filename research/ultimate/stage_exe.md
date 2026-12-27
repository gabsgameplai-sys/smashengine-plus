# How the executable runs a stage: Final Destination (PB-FD-EXE, 2026-11-16)

Static reading of the 13.0.2 `main` (build id `CBD5A9B5...`, the dump of probes/switch/NOTES.md), checked against the game's draw logs.
Addresses are main offsets; no listings here (the lifter, `tools/ultimate_lift.py native 0x...`, prints any of them again). Claims:
`ult.stage.exe-*`, `ult.vfx.effect-locator`, `ult.shader.cube3` in research/ultimate/claims.toml. What the engine does with it:
research/ultimate/stage_effects.md section 8.

## 1. Method (reusable for any stage)

1. **Param keys to code.** Every key of the stage's param file is a hash40. `probes/switch/find_hash.py KEY...` lists the code that builds the
   constant: for `end.stdat` all hits fall in two functions, a lookup and a parser (below), which pins the stage's code to one region
   (0x2834F70 .. 0x2841090 for FD). The file name itself (`end.stdat`, `effect_locator.xmb`) is a hash compared against the resource table.
2. **Field map.** The lookup function (FD: 0x2839BB0, reached from the param class's vtable at 0x50E92D0) is a binary search on the key's hash
   ending in `field = base + offset; type = descriptor`: reading each `cmp / b.eq` target's `add x1, x8, #off` gives the struct layout without
   running anything (a 40-line capstone script; FD's table is in section 3). Unlabelled keys get their meaning from the code that reads the offset.
3. **The class.** A text pointer in the data image (relocated image `main.reloc.bin`) whose neighbours are the shared stage base class's methods is
   a vtable; the slots the stage overrides are its own code. FD's class (vtable at 0x50E8E58) overrides the destructors, slot 0x50E8F00 (init,
   0x2835140) and slot 0x50E8F18 (per-frame update, 0x2835530): everything else is the shared base (0x25D.... .. 0x25E....).
4. **Strings.** The adrp/add references from that region into rodata (a short script over the region) name what the code asks for by string:
   light presets, effect locators, sound tones.
5. **Data files.** `ultx ls` of the stage folder lists every file, including ones no importer reads yet (FD: `normal/effect/` holds one file,
   0x126776a84f = `effect_locator.xmb`). The xmb reader is `engine/games/ultimate/ult_xmb.c`.
6. **Check against frames.** The draw log (`run_probe.py --headless --gpu`, NOTES.md "Draw log") shows when each effect shader draws; tick runs of
   its keys (`fddiff.py`, or a 20-line scan of `D` lines) confirm the reading of the code.

## 2. What runs Final Destination

| piece | where | what it does |
|---|---|---|
| init (vtable slot, 0x2835140) | FD class | finds `end.stdat` in the stage's resource list and parses it into the param struct at stage + 0x770 (0x2839BB0 lookup, 0x283A620 parser); builds the **world controller** (264 bytes, ctor 0x2836480) at + 0x908, a one-byte object at + 0x910, the floating-plates helper (40 bytes, 0x2835DD0) at + 0x918; plays the ring swirl (0x2839450, below) |
| update (vtable slot, 0x2835530) | FD class | the base class's update, then the world controller's step (0x2838040, the frame delta in s0), then the floating-plates helper |
| world controller step (0x2838040, 11 KB) | FD class | the world state machine (section 4) |
| light presets (0x2837C90 and inline in the step) | FD class | switches four named sets per world or change (section 5) |
| world effect (0x2837AD0) | FD class | plays the effect locator of the current world (section 6) |
| ring swirl (0x2839450) | FD class | plays `eff_ringaura1` when the ring decorations are shown |
| effect locators (0x2618F30 loads, 0x2625930 parses, 0x2626B50 finds, 0x2627920 / 0x2627A50 play) | shared stage code | reads `effect_locator.xmb` into 0x70-byte entries (effect handle, name hash, pos / rot / scale, type, joint, model); plays every type-1 entry at once; others on request by id |
| effect create (0x35630D0) | shared effect manager | the set at (pos, rot, scale) of the entry |

No script, timeline or event file exists for FD: `stage/end/normal` holds `model`, `motion` (the sets' clips: transforms, visibility, material
tracks), `param` (`end.stdat`, `end_00.lvd`, `linegroup.stdat`, `stageparam_end.stprm`), `render` (light `.nuanmb`, probe `.shpcanim`,
reflection cubes, `render_param.prc`), `lut` and `effect/effect_locator.xmb`. The stage's behaviour is native C++ reading these data files.

## 3. end.stdat as the code sees it (param struct at stage + 0x770)

| offset | key | type |
|---|---|---|
| 0x008 / 0x078 / 0x100 | landscape_median / light / dark_models | model list |
| 0x020 / 0x090 / 0x118 | median / light / dark_world_length | int |
| 0x028 / 0x098 / 0x120 | color_correction_median / light / dark | key list |
| 0x040 / 0x0B0 / 0x138 | 0x2f94e65e83 / 0x2dfc20e886 / 0x2e204aad60: the change's **stop** frame (old world gone) | float |
| 0x044 / 0x0B4 / 0x13C | 0x345f7f0129 / 0x3297809442 / 0x33f413cad7: the change's **show** frame (new world at frame 0) | float |
| 0x048 / 0x0B8 / 0x140 | landscape_median_to_light / light_to_dark / dark_to_median_models | model list |
| 0x060 / 0x0E8 / 0x158 | color_correction_<w>_to_<v> | key list |
| 0x0D0 | landscape_light_to_dark_effects (`locator_name`, `timing`) | list |
| 0x170 | sound_entries (`model_name`, `tone_name`, `bone_name`, keyon / keyoff timing) | list |
| 0x188 | 0x2413f218d7 (150; the same key is read by another stage's code at 0x274924C) | float |

The controller indexes its per-world arrays in the file's order: **0 median, 1 light, 2 dark**. The starting world comes from the stage's form
(+0x4C: 3 dark, 2 light) or, for the normal form, a field at +0x88 (0..2); every captured boot started in dark.

## 4. The world state machine (0x2838040)

Per frame, with a frame counter per phase:

- **world** phase: the world's model sets play their clips (the motion player, 0x260F960, started at the world's arrival, frame 0); the world's
  effect is started (section 6); after `<w>_world_length` frames the change begins.
- **change** phase: the change set (`landscape_<w>_to_<v>_models`) plays its clip; at the stop frame the old world's sets stop drawing (and its
  effect is let go); at the show frame the new world's sets start at frame 0 and the new world becomes current; the change set plays to its clip's
  end. The light -> dark change also plays `landscape_light_to_dark_effects`: each entry's locator when the change's frame counter equals its
  `timing` (an exact float compare on the counter).
- light presets switch at both ends of the change (section 5); the colour-correction lists are read by the same index.

This is the schedule the engine already followed (claim ult.stage.fd-worlds); the code confirms the two unlabelled keys' roles (stop, show) and
that the cycle is dark -> median -> light -> dark with the lengths of the file, nothing random after the start.

## 5. Lights, probes and reflections

At a world (0x2837C90) and at each change the controller calls four setters with names built into the code:

| set | world (dark / median / light) | change |
|---|---|---|
| fighters' probe set (0x26335A0) | `chara_Dark` / `chara_Median` / `chara_Light` | `chara_Dark_Median`, `chara_Median_Light`, `chara_Light_Dark` |
| stage probe set (0x2633720) | `stage_Dark` (or `stage_Dark_loop`) / `stage_Median` / `stage_Light` (or `_loop`) | `stage_<W>_<V>` |
| reflection cube (0x2633390) | `reflection_cubemap_Dark` / `_Median` / `_Light` | `reflection_cubemap_<W>_<V>` |
| light set (0x25F7080) | `light_dark` / `light_median` / `light_light` | `light_dark_median`, `light_median_light`, `light_light_dark` |

The light setter looks the name up (lower-cased hash40) among the stage's light sets and starts a **60-frame cross-fade** from the current set
(claim ult.stage.exe-light-fade). The names map onto `render/light/light_<w>[_<v>].nuanmb`, `render/chara_<w>.shpcanim` and
`reflection_cubemap_<w>.nutexb`; the `_loop` variants are chosen by a controller flag (+0x0 == 1).

## 6. Effects

`effect/stage/end/ef_end.eff` holds five handles; `stage/end/normal/effect/effect_locator.xmb` places them:

| id | set | pos | rot (rad) | scale | type | who plays it, when |
|---|---|---|---|---|---|---|
| eff_ringaura2_01 .. 04 | RINGAURA2 | (46.0, -14.2, 18.1), (27.3, -24.7, 17.2), (-48.3, -27.2, -15.7), (-16.2, -50.2, -13.7) | (0.035, 0, 0.209), ... | 1.11, 0.70, 0.85, 0.50 | 1 | shared code, at the stage's start, for the whole match |
| eff_ringaura1 | RINGAURA1 | 0 | 0 | 1 | 0 | FD class (0x2839450) at init when the ring decorations are shown (the normal form) |
| eff_swarm | SWARM | (0, -138.9, -762.8) | 0 | 1 | 0 | FD class (0x2837AD0, world index 2): from the dark world's arrival |
| eff_particle | PARTICLE | (0, -134.9, -800.5) | 0 | 1 | 0 | FD class (0x2837AD0, world index 1): from the light world's arrival |
| eff_elec01 .. 04 | ELEC | (3225.6, -1406.6, -12765.0), (1086.9, -745.2, -5850.1), (34.2, 0, -197.3), (-47.1, 12.4, -117.5) | 0 | 1 | 0 | the controller, `timing` 100 / 200 / 300 / 400 frames into the light -> dark change (end.stdat) |

The set matrix the game draws an emitter with (vertex constant buffer 10, words 16-27) is the locator's matrix times the **emitter record's own
transform**: translation at 0x770, Euler rotation (x, y, z, radians, R = Rz Ry Rx) at 0x788, scale at 0x7A0 (claim ult.vfx.effect-locator). The
swirl's emitters carry (-29, -1, -46) and (1.143, 0.524, 0.209): exactly the matrix PB-GFX-FD read off the draw log, under an identity locator;
SWARM's front emitter carries (0, 140, 600), which puts it at z -163 (its other emitters at -763), the two depths the draw log showed.

Draw-log check (PB-GFX-FD3 `cap_full`, frames every 20th over ticks 3486-9386, and `pbgfx2/cap_long`, every 10th over 590-3620): SWARM's shader
(`ab17e800`) draws over 75..2632 and 8346..9386 and never in the median or light worlds (dark arrives at -300 and 8340, its change's stop frame
is 2570); PARTICLE's (`af45dfc9`, `f906d33a`) over 5466..8026 (light arrives 5460, stops 7990; the last particles live out); ELEC's `d00c6955`
(n 360) at 7526, 7626, 7726 (the change starts at 7410-7426: timings 100, 200, 300; 400 falls between samples).

## 7. Measured split: what decides each event of a 2:30 match

Native code specific to FD: about 19.5 KB of the class and its controller (0x2834F70 .. 0x2839BB0, roughly 60 functions after inlining) plus
30 KB of generated param reflection (0x2839BB0 .. 0x2841090). Everything else that runs is the shared stage, light and effect code.

| event (9400 ticks) | count | decided by | data read |
|---|---|---|---|
| world changes (dark -> median -> light -> dark) | 3 changes, 4 arrivals | native state machine | lengths, stop / show frames (end.stdat) |
| world and change model clips (play, stop) | 4 arrivals x 1-2 sets, 3 change sets | native | model lists (end.stdat), clips (motion/*.nuanmb) |
| mesh visibility inside a clip (k_flash001, chains, tentacles) | per frame | data | the clip's visibility group |
| material animation (CV8: sky gains, card fades) | per frame | data | the clip's material tracks |
| colour correction keys | 7 lists | data (applied by native) | color_correction_* (end.stdat) |
| light / probe / reflection switches | 6 switches x 4 sets | native (names and the 60-frame fade are in the code) | render/light, *.shpcanim, cubemaps |
| RINGAURA2 x4 | 4 spawns at start | data (type 1) | effect_locator.xmb |
| RINGAURA1 | 1 spawn at start | native (form check) | effect_locator.xmb |
| SWARM / PARTICLE | 2 starts, 2 stops | native (world -> locator id is code) | effect_locator.xmb |
| ELEC lightning | 4 one-shots | data | landscape_light_to_dark_effects, effect_locator.xmb |
| thunder / cube sounds | 15 one-shots per dark visit, 6 loops per median visit (the clip-0 entries; section 10) | data (the tone -> label map is the class's code) | sound_entries (end.stdat) |
| ambience / transitions | 3 + 3 per cycle | native (the stage's sound class, section 10) | the stage bank |
| camera | none from the FD class | shared (stage param) | stageparam_end.stprm |
| gameplay (collision, blast zones) | static | shared | end_00.lvd; the floating-plates helper only acts on another form (+0x8 == 4) |

Of the 17 event kinds, 8 are decided by native code (every one of them reading its timing or content from data) and 9 are fully data-driven; no
event is scripted. No FD stage logic touches gameplay in the normal form.

## 8. Reusing this for another stage

1. `find_hash.py` on two or three keys of the stage's `.stdat` (or any param it reads) -> the stage's code region.
2. The vtable whose slots point into that region -> init / update.
3. The region's rodata strings -> named presets, locators, tones.
4. The stage folder's `normal/effect/effect_locator.xmb` -> every effect placement (type 1 plays by itself; the rest by id from the class).
5. A `--gpu` draw log with tick runs of the effect shaders -> confirm when each id plays.

## 9. The first world's start, the setters and the probe sets (PB-FD4, 2026-11-16)

- **Start.** The controller's constructor (0x2836480) picks the starting world (section 3) and, for the normal form, sets its remaining-frames
  counter (+0x10) to `<w>_world_length - 300` and starts the world's model sets at clip frame 300 (0x2836330 with 300). Nothing is random. The
  engine's schedule (claim ult.stage.fd-world-phase: the first world's clips at frame 300 at match tick 0) is this rule; the ~25-frame phase that
  differed between earlier boots is the number of stage updates before the game's match tick 0 (loading), not a rule of the stage. PB-FD4's boot
  ran at the engine's phase exactly (claim ult.stage.exe-world-start).
- **Setters.** The fighters' probe setter (0x26335A0), the stage probe setter (0x2633720) and the reflection setter (0x2633390) look the set up by
  its hash40 among the stage's render resources and replace the current one at once: the old player is released and a new one starts at frame 0
  (0x31767E0 for the probe sets). Only the light setter (0x25F7080) cross-fades (60 frames).
- **When** (read from the constant-buffer logs, claim ult.stage.fd-stage-probes). The world setters run when a world takes over, which for every world after the first is when its change's clip ends (change start +
  931 / 811 / 1001), and for the first world at the stage's start; the change setters at the change's start. The stage probe files are written
  for that: each world's file fades to the next change's colour over 90 frames before the change, each change's file to the next world's over its
  last 90 frames, so the stage's ambient is continuous (stage_effects.md section 9.1).

## 10. Stage sounds (PB-FD-SND, 2026-11-16)

Claims `ult.stage.exe-sounds`, `ult.stage.exe-sound-entries`, `ult.audio.nus3bank-tone-volume`; divergence `ult.audio.stage-3d`. Code:
`engine/games/ultimate/ult_audio_stage.[ch]` (the schedule), `ult_audio.c` (`stage`, the AuGame stage hook), test `audio_ult_stage`.

### 10.1 The sound object

The stage's code does not call the sound engine itself: a shared factory (main+0x2412994 / 0x241350C build the FD class) makes a per-stage
**sound object** that the stage reaches at `[[stage+0x338]]+8`. Its vtable slot +0x40 is a start called once when the stage's sound starts,
slot +0x58 an event handler `(event, slot)`. Every label goes through one shared play, main+0x2404F40, with a request {hash40 label, pointer
to a 3D emitter or 0}. Each stage's bank is `sound/bank/stage/se_stage_<folder>.{nus3audio,nus3bank,tonelabel}` (IDSP entries like the
fighters'); the labels are hash40 constants in the class's handler, not strings.

FD's class (event handler main+0x2429EC0, two jump tables at main+0x44FE478 / 0x44FE4A8):

| event | label (se_stage_end_...) | how |
|---|---|---|
| 0 / 1 / 2 | amb01_loop / amb02_loop / amb03_loop | 2D loop; the playing ambience is stopped first (fade 0); before the start slot ran, kept as pending (+0x854) and played by the start |
| 3 / 4 / 5 | transition_into_light / _dark / _middle | 2D one-shot |
| 6 | thunder | 3D one-shot at slot w2's emitter (25 slots of 0x50 bytes from +0x68) |
| 7 / 8 / 9 | cube_snake_loop / cube_big_loop / cube_deformation_loop | 3D loop at the slot's emitter |
| 10 | (stop) | the slot's sound stopped, fade 0 |

Battlefield's class (vtable address point main+0x50BB3D0) only overrides the start slot (main+0x241AF30): `se_stage_battlefield_amb01_loop`
for the whole match; its bank has no other tone and `battlefield.stdat` has no sound entries.

### 10.2 Who sends what (FD)

- **World controller** (main+0x2838040): when the change into world w starts, the transition into w (light 3, dark 4, median 5:
  main+0x2838660); when w takes over, w's ambience (light 0 = amb01, dark 1 = amb02, median 2 = amb03: main+0x2838700 .. 0x2838834). Takeover
  is the frame the change set's clip reaches its final frame index (change start + 930 / 810 / 1000; the ambience switches there, a frame
  before the end the world presets were measured at). The first world's ambience is sent at the controller's init and played at the
  object's start (stage frame 3).
- **sound_entries** (end.stdat 0x170): parsed per entry {tone +0, model +8, bone +0x10, clip flag +0x18, keyon +0x1C, keyoff +0x20}
  (main+0x2839660); at init each becomes an object with the set (by model name), the bone (hash40 of its lower-cased name in the set's
  skeleton: `locatorSE_thunderA`, `locatorSE_cube_snakeA` ...) and the event (by tone). Per frame (main+0x2838D6C .. 0x28390E4), if the set
  plays the entry's clip: a one-shot (keyon == keyoff) when the clip frame crosses keyon, into a free slot whose emitter is put at the
  bone's world position; a loop while keyon <= frame < keyoff (wrapping when keyon > keyoff), its emitter moved to the bone every frame,
  stopped with event 10 when the frame leaves the window or the set stops. The flag selects the set's clip: true = clip 0, which a normal
  match always plays (15 thunder strikes per dark visit, six cube loops per median visit); false = clip 1 of the controller's other form
  (+0x0 == 1, sets from frame 1000, no world changes).

Nothing is random and nothing reads the fighters: the stage's sounds are a function of the stage's frame count, i.e. of the match tick.

### 10.3 Measured: the game's sound log over a whole match

`run_probe.py --headless --soundlog --ticks 9400` now also logs `stg` lines (inline hooks on FD's event handler, the shared play, emitter
positions set from the controller, stops called from the stage sound classes; NOTES.md "Research tools"). The log's trace tick is the stage
frame count minus 2; in stage frames (= the engine's match tick):

| ticks | events |
|---|---|
| 3 | amb02 (dark) from the object's start |
| 23, 159, 293, 429, 544, 778, 893, 1023, 1159, 1293, 1429, 1544, 1778 | thunder (keyon 323 .. 2078 from clip frame 300) |
| 1780 | transition_into_middle |
| 2581 / 2680 / 2780 / 2880 / 2910 / 2980 | cube_big / snake / snake / big / deformation / snake loops on (median arrives 2580) |
| 2710 | amb02 stopped, amb03 (median) |
| 4380 / 4480 / 4580 (x2) / 4680 / 4780 | the six loops off (2580 + keyoff) |
| 4710 | transition_into_light |
| 5520 | amb03 stopped, amb01 (light) |
| 7410 | transition_into_dark |
| 8410 | amb01 stopped, amb02 (dark) |
| 8418 .. 9184 | thunder (dark arrives 8340: + keyon 78 .. 844) |
| 9217 | the match ends: every stage sound stopped |

Thunder emitters sit 25,000 .. 34,000 units behind the stage (x -16,000 .. 12,000), the cubes' 1,000 .. 8,000. `audio_ult_stage` holds the
41 key-ons / key-offs up to the match's end and nine emitter positions: ours match every event at the same tick, with nothing extra, and
every position to within 1 unit (the set's skeleton under its clip, at the origin).

### 10.4 The engine

- `ult_audio_stage.c` builds a stage's schedule once at match setup: the world cycle of `ult_stage_world_sched` (which now also gives the
  stage folder, each world's sets and change set, and `took[w]`), the class's table `kStageSnd` (per stage: bank, param file, a start loop or
  per-world ambience and transitions, tone -> label), and the param's sound entries with each one's bone position (sampled eight times over
  a loop). Sounds repeat every period; the first cycle's ticks before tick 0 are skipped (the first world starts inside its clip).
- `ult_audio.c` plays it through the new optional `AuGame.stage(self, tick, view)` hook, which the frontend (`app_audio_frame`) calls once
  per frame in a match with the World's tick and the framing: one-shots that key on in (last, tick], loops entering their window, key-offs;
  a tick that goes back (a new match, a rollback past the last frame) resynchronises the loops without replaying one-shots. It is not sim
  state: rollback needs nothing, and netplay peers hear the same schedule. Not part of NETPLAY_BUILD_ID (presentation only).
- Levels: the tone's volume from the bank's .nus3bank (dB) on a stage base level, capped at the fighters' level; positional sounds pan by
  the emitter seen through the frontend camera's perspective (divergence `ult.audio.stage-3d`).
- The app's own render (`--screenshot --ticks 900 --audio-wav`) against the same run with `SM_ULT_NOSTAGESND=1`: the difference's onsets
  fall on the thunder ticks (23, 159, 293, 429, 544, 778) plus the run's 29 frames before tick 0.

### 10.5 Not done, and what another stage needs

- The game's mixed audio is not captured (Eden headless has no audio dump; Dolphin's `--dump-audio` has no Eden counterpart), so levels,
  3D attenuation and panning are not compared against the game: an Eden WAV sink on the `probes` branch would allow it.
- Another stage: (1) its bank's tones (`ultx ls sound/bank/stage`, the tone names in the .nus3bank); (2) `find_hash.py` on its labels
  (se_stage_<folder>_*) -> the class's handler and start slot; (3) the vtable's +0x40 / +0x58 slots and who sends the events (its stage
  class); (4) its param's `sound_entries`, if any (the same per-frame rule is shared code of the FD controller only, so check that the
  stage's own class runs it); (5) a `kStageSnd` row; (6) a `--soundlog` recording (the `play` hook logs every stage's sounds; the `ev`
  hook is FD's handler only: add the stage's handler offset).

## 11. Dream Land (N64) (PB-STAGE-DL, 2026-11-17)

A second, simple stage for clean engine-vs-game comparisons. Claims `ult.stage.dl-*`, `ult.shader.sprite-sheet`; divergences
`ult.stage.dl-wind`, `ult.stage.dl-whispy-anim`. The executable was not read for it: everything below is the stage's data and the game's
frames, draw log and sound log.

**Files** (`stage/kirby_pupupu64/normal`): `param/` `kirby_pupupu64.stdat` (Whispy's wind, blink and animation sections, the encounters),
`pupupuland64_f00.lvd`, `linegroup.stdat`, `stageparam_kirby_pupupu64.stprm`; `model/` stc_bg_set, stc_stars_set, stc_ring_set,
stc_surinuke_set, dyr_pupupuwispyanim_topn_set, dys_wispyanim_flower_set, the encounter sets dyr_bront_a..d_anim_set, dyr_dedede_anim(2)_set
and transition_temporary; `motion/` one clip per dyr / dys set; `render/` light00.nuanmb, chara.shpcanim, stage.shpcanim, the reflection cube,
render_param.prc; `effect/effect_locator.xmb` (effect/stage/kirby_pupupu64: stg_pupupuland64_leaf / _smoke, not placed here); the bank
sound/bank/stage/se_stage_kirby_pupupu64 (amb1_loop, breath_r, breath_l); music bgm_t09_sdx_pupupuland among ui_stage_kirby_pupupu64's tracks.

**Collision**: static (no dynamic collision, no moving platform): the main body and three drop-through platforms, ledges at the main floor's
ends; blast zone -250 / 250 / 192.1 / -140, camera -180 / 180 / 130 / -80 (claim ult.stage.dl-collision). The engine's generic LVD path
(ult_match_set_stage) builds it; stage_dreamland_mario (a platform edge, a drop-through, a walk off the main floor, a ledge catch, the bottom
blast zone and the rebirth) equals the game but for the walk-off's tick (claim ult.ground.run-off-slop: the game falls 0.077 past the end).

**Behaviour the stage's code adds** (not in the engine, open): Whispy's wind and the breath sounds (random wait 600 .. 1200 frames, one side,
315 frames, 0.2 a frame; claim ult.stage.dl-wind), Whispy's blinks / turns / blows as sections of his clip, and the encounters in the
background. All three draw from the stage's random stream; the first blow with the default seed starts at trace tick ~647.

**Drawing**: all materials emission-only with vertex colours (no light set needed); two rules were new to the engine: the sky plane is a
camera billboard about its bone (claim ult.stage.dl-billboard: whole-frame MAE 15.9 -> 8.0) and Whispy's eyes and mouth are 2 x 1 sprite sheets
(claim ult.shader.sprite-sheet). Measured over six ticks (300, 400, 1000, 1300, 1600, 1900; blur 3, rows 60-820, fighters masked; the
game's camera per tick from the draw log, tools/gfxref/cams.txt `pikachu_cloud_dl` / `_dl_wind`): no stage 114.7, the first import 31.9,
after 8.0 (top half 7.9). What is left: the platforms' tops paler than the game's (our emission clips toward white), no fighter shadow on the
platforms, Whispy and the encounters not animated, the fighters not blown (so the game's camera moves at ~650 and ours does not).
