# Ultimate's stages (per-stage notes)

One section per stage added after the first thirteen (research/ultimate/stage_exe.md has Dream Land's). The method is
docs/porting/sm4sh.md B: collision, spawns, ledges, blast zone and camera from the stage's own lvd; the dynamic collisions' clips
(ult_stage_dyn.c); the scenery sets (ult_model.c kStages); the ambience loop (ult_audio_stage.c); the select entry (assetcache.c
kUltStages, fsession.c labels); one Eden recording per stage (tests/ultimate/stage_<id>_mario.txt, ctest / suite) and a ctest on the
lvds (engine/games/ultimate/tests/stages64.c).

## 1. The SSB64 / Melee stages (PB-U-STG64, 2026-11-29)

Claims `ult.stage.folders-64melee`, `ult.stage.dyn-64melee`, `ult.stage.dyn-rest-offset`, `ult.stage.fountain-rest`,
`ult.stage.snd-64melee`, `ult.stage.models-64melee`; divergences `ult.stage.run-into-wall`, `ult.stage.fountain-collision-start`,
`ult.stage.codedriven-movers`, `ult.stage.run-off-lag`.

**What every stage has now** (ids appended after `dreamland`: 13 castle64, 14 jungle64, 15 hyrule64, 16 happytree, 17 saffron,
18 mk64, 19 fountain, 20 kongofalls; `--stage` takes the label (PEACH CASTLE, KONGO JUNGLE, HYRULE CASTLE, HAPPY TREE, SAFFRON,
MUSHROOM KNGDM, FOUNTAIN, KONGO FALLS) or the folder name):

| id | folder / lvd | collisions (dynamic) | segments | ledges | blast l / r / t / b | movers that run |
|---|---|---|---|---|---|---|
| castle64 | mario_castle64 / peachcastle64_f00 | 5 (4) | 36 | 4 | -260 / 260 / 200 / -130 | floor (2400 f), two triangles (4500 f) |
| jungle64 | dk_jungle / 64jungle_00 | 5 (2) | 11 | 2 | -230 / 230 / 190 / -140 | two plates (motion.nuanmb) |
| hyrule64 | zelda_hyrule / hyrule64_f00 | 5 (0) | 14 | 2 | -324.99 / 325.12 / 280 / -140 | none (static) |
| happytree | yoshi_story / yoshi_story_00 | 9 (3) | 20 | 2 | -244.75 / 345 / 199.7 / -129.7 | none: the clouds stand at rest |
| saffron | poke_yamabuki / poke_yamabuki_00 | 6 (2) | 27 | 6 | -280 / 280 / 140 / -150 | two floating floors (420 f) |
| mk64 | mario_past64 / mario_past64_00 | 8 (2) | 33 | 2 | -210 / 210 / 189.7 / -101.7 | none: the lifts stand at rest |
| fountain | kirby_fountain / kirby_fountain_00 | 4 (2) | 33 | 2 | -240 / 240 / 192 / -140 | none: floors at rest (x -/+48.5, top 25.01) |
| kongofalls | dk_waterfall / dk_waterfall_00 | 8 (7) | 68 | 8 | -195 / 210 / 185 / -125 | none (bones not in any set) |

Hazards on / off: the Ultimate rules have no Stage Hazards switch yet, so every stage runs as "hazards off plus the movers the stage
keeps": the clip-driven platforms above. No hazard runs (list below), so none is claimed done and none needs sounds or effects yet.

**Skipped, with the reason.** Planet Zebes, Sector Z and Poke Floats: no stage folder for them in this archive (the folder list has
metroid_zebesdx = Melee's Brinstar, fox_corneria = Corneria, poke_tengam, poke_tower, poke_yamabuki, poke_stadium(2), poke_kalos,
poke_unova). Lylat Cruise is defined in ult_stage.c but not offered: its match is a scripted scene (claim
ult.stage.lylat-siege-not-imported), the stage needs the scene's tilt and flyby as a first step. Melee's Yoshi's Story is the
Ultimate stage yoshi_cartboard (already offered); Dream Land 64 is `dreamland`.

### Checked against the game

One Eden recording each (`probes/switch/run_probe.py --headless`, 1500 ticks, 25 s): Mario runs right from his spawn off the stage, is
KO'd below, reborn, then runs left off the other side; fox, a CPU held neutral, stands on his spawn. Compared with `ultdiff` on
position only (pose, state machine, vel, body are the fighters' own scenarios; the suite entries in tools/suite.sh list what they
ignore and why): spawn positions at tick 0, the floors' heights, the walk-off edges, the KO positions (blast zone: the game's DEAD at
y -136 .. -157 on a -130 .. -150 bottom), the rebirth points (0, 168.5) .. and the platform heights. Results:

- castle64, hyrule64, mk64, saffron, happytree, fountain: positions equal over 1500 ticks outside the windows named in suite.sh
  (run-off lag, wall stop, rebirth descent a tick off). Hyrule Castle equals with no window at all.
- jungle64: the main floor, the spawns and the blast zone equal; the moving plate's height under a fighter standing on it (trace
  ticks 900 .. 906) equals the sim's frames to 0.004 (ctest ultimate_stages64 holds the run).
- kongofalls: NOT matching, so there is no suite scenario: the left field's top is 1.5 under the game's at the start (20.985 against
  22.489) and the game's fields move from tick ~200 (the fighter on the main field is at -7.18, -9.44 at tick 240, -8.76 at 300).
  The recording is in the cache drive (`$SM_CACHE_DIR/pb_u_stg64/rec/stage_kongofalls_mario.jsonl`).

Side-by-side frames (the game at tick 400 beside ours; the default camera and fighters differ): `shots/side_by_side.png` for Peach's
Castle, Kongo Jungle and Saffron City, and our eight in `shots/mont1.png`, `shots/mont2.png`, all under
`$SM_CACHE_DIR/pb_u_stg64/` (copies in /tmp/smashengine/pb_u_stg64/ until cleaned).

### Per stage

**Peach's Castle (64)** (`mario_castle64`). Five collisions: the stage body (obj 1, the castle's roof and the two bridges, y 41 .. 52,
ledged ends), the ring (obj 0, a static bone), two triangle platforms (dyr_triangle_l/r_set, 4500-frame clips, off (-/+100, 79)) and
the floor under the castle (dyr_floor_set, 2400 frames, off (60, -7.5)). stdat: `floor_moving_intervals` 0 .. 1020 and 1200 .. 2220
of the 2400 loop; `cliff_validity_ring_l/r` and `_floor_l/r` windows (which ends of the moving parts can be grabbed: ring l invalid
181 .. 2040, ring r valid 840 .. 1380, floor l valid 171 .. 2067, floor r invalid 867 .. 1373: not modelled); the bumper
(`bumper_*`: radius 6 / 10, power 1, y 110, x range 78, loop 2400, wait 2400, 5 frames of attack): hazard, not run; sounds `move`
and `bumper` in the bank. The game's spawns are above the floor: Mario's tick-0 height 47.747 is the roof's, the lvd spawn says
51.70.

**Kongo Jungle (64)** (`dk_jungle`). A main floor with a dip (-13 .. 13 at y -10), two high side platforms and two moving plates
(`dyr_MovePlate_01/02`, clip `motion.nuanmb`, off (-/+12.2, 46.2); their height in the game at trace tick 900 is 20.9, not 46:
they travel a long way). stdat: barrel cannon (`rframe_barrel_*`, shoot speed 5, power 4, angle 80), birds
(`rframe_bird_wait` 1800 .. 3600): hazards, not run; sounds `amb1_loop`, one more tone not named.

**Hyrule Castle (64)** (`zelda_hyrule`). Five collisions, no motion: the castle's levels, three drop-through platforms and the tower
(bounds to y 125.6, the main body down to -220). stdat: the twister (`twister_placement_zones` 4, interval 1500 .. 2700,
move 600 .. 1200 at 0.25, capture length 60, shoot speed 3.9, damage 18): hazard, not run.

**Super Happy Tree** (`yoshi_story`, the lvd `yoshi_story_00`). The bottom body (obj 0, y -12.8 .. -1.4), the top platform (obj 1,
y 72.5 .. 74.5), two side platforms (obj 2, 3) and three clouds (obj 4 .. 6, bones CloudL / R1 / R2 -> mclouda / b / c_set whose
clips only breathe: scale pulses). The clouds' movement and fading is the stage's code (stdat: `cloud_life_time_frame` 140, fade 60 / 60,
restore 600, `wait_frame` 200, start x offsets, y range -50 .. 50, 1 .. 3 clouds, `dead_range_left_offset` -60): left at rest;
blast zone is asymmetric (left -244.75, right 345).

**Saffron City** (`poke_yamabuki`). The building top (obj 1, y 0 .. 26.8 with a slope up from x -15.8, a wall at x 31.94), the left and
right rooftops (obj 0, 2, ledged), the two floating floors (Floating_floorA / B, 420-frame clips; `_stay_` clips beside each are
unused here) and a third platform (obj 5). Ours stand on the ground floor at their rest pose at the start; the game's fighters
stood still on the spawn floors for 1500 ticks, so the floors' phase is not checked. stdat (6 KB) not read: the Pokemon
sets (`poke_*_set`) and the building's doors are the hazards and creatures.

**Mushroom Kingdom (64)** (`mario_past64`). Brick floors (the lvd's main body reaches x +-255 and y -205, a gap in the middle), two balance lifts
(BalanceLiftL / R, offset 0, no clip: the stdat `balance` section drives them: `udmax` 40, `mspd` 1.2, `fall_mspd` 1.98,
`weight_dec` 40, `weight_mul` 8, wait 180, `rebirth_spd` 0.28; `lift.org_y` 15), pipes (`pipe_param` 3, height 27) and plants
(`plants_param` 2, hp 15): hazards and movers, not run. Walls at x 91.36 / the right pipe stop the runner (ult.stage.run-into-wall).

**Fountain of Dreams** (`kirby_fountain`). The main body (obj 0, 33 segments with the fountain's dip), the top platform (obj 1, y 51.32,
x -17 .. 17) and the two floating floors (obj 2, 3, local vertices 31.5 wide at y 0). Their place at the start is not in the lvd:
claim ult.stage.fountain-rest (x -/+48.5, top 25.01). Fountain heights `funsui_*` and waves `wave_param_list` (14 entries at x +-47.5
.. ) are in the stdat. The game's floors are not solid for ~140 ticks (divergence ult.stage.fountain-collision-start).

**Kongo Falls** (`dk_waterfall`). 68 segments in eight collisions of which seven are dynamic, named by bones no set holds
(`ColMainField`, `ColLField`, ... `ColAsibaL / R`); the sets carry floating logs (`wood*_set`, clip 414 .. 429 frames along a spline
at z -660 .. 26) and a river (`river_set`, `rivera_set`). Collision at the lvd's rest (ult.stage.dyn-rest-offset): the main field
matches the game's start (-7.18), the left field is 1.5 low. stdat (2.6 KB): klaptraps, barrels (`barrel_in`), logs; not read.

### What is left

1. The code-driven movers and every hazard (ult.stage.codedriven-movers): each stage's stdat gives the parameters, the game's code
   the rules. A Stage Hazards switch (rule + select toggle) first, since a hazard's sounds and effects come with it.
2. Kongo Falls' moving fields (needs the stage's code or a path read off recordings), then a scenario for it.
3. Peach's Castle's floor / triangles and Saffron City's floors against the game (put a fighter on them: respawn onto the floor, or
   a jump from the roof), and the triangles' ledge-validity windows.
4. Scenery tuning (lighting, camera): the sets draw with default gains; Peach's Castle's two triangles show at the top corners of our
   default camera.
5. The select/CSS thumbnails and music: the stage's ui_stage_db name (`UltStageDef.ui`) is NULL (the folder name is used).

### Lessons

- `ultimatetool prc stage/<folder>/normal/param/<folder>.stdat` prints a stage's hazard and mover parameters by label: read it first.
- `ultx ls <arc> <dir>` lists only a directory's direct files (the shared `Hashes` list names the paths: `grep '^stage/<folder>/normal/model/'`);
  a clip is `<set>_00.nuanmb`, `motion.nuanmb` or another name: `ultx names <arc> stage/<folder>/normal/motion/<set> <Hashes>`.
- A bone name in an lvd that matches no set (Kongo Falls' `ColMainField`) means the stage's code places that collision.
- A generic Eden scenario (run both ways off the stage) costs 25 s per stage and checks spawns, floors, edges, blast zones and the
  rebirth points at once; a moving part needs a fighter standing on it.
- The fixed ignore set for such a scenario (state, anim, vel, body, hurtboxes: the fighters' own) leaves `pos`, which is the stage.

## 2. Ultimate's versions of the Brawl / Smash 4 stages (PB-U-STGBX, 2026-11-29)

Lylat Cruise, Yoshi's Island, WarioWare, Inc., Flat Zone X and Boxing Ring, offered in the Ultimate stage select as ids 46 .. 50 of `match_ult_stage`
(`lylat`, `yoshis_island`, `warioware`, `flatzonex`, `boxing`; `--stage fox_lylatcruise` / `yoshi_island` / `wario_madein` / `flatzonex` / `punchoutsb` by the
game's folder, or the label). Claims: `ult.stage.bx-offered`, `-lylat-tilt`, `-dyn-static-offset`, `-gimmick-parts-off`, `-boxing-light`, `-warioware-microgames`,
`-bx-models`, `-bx-sounds` in claims.toml; divergences `ult.stage.lylat-tilt`, `-warioware-microgames`, `-yoshis-island-hazards`, `-flatzonex-scenes`, `-boxing-light`.
Miiverse (the Smash 4 stage the engine has) is not in Ultimate: no `stage/miiverse*` folder in data.arc and no such name in the asset catalogue. The other Brawl /
Smash 4 stages the engine has (Final Destination, Battlefield, Smashville, Pokemon Stadium 2, Pokemon Stadium) were Ultimate stages already.

### Method (what the next stage agent can reuse)

- Collision, spawns, respawns, ledges, blast zone and camera come from the generic LVD path; `ultimatetool stage <id>` (add the row to `kUltLegalStages` first) prints
  them, with each dynamic collision's bone and offset. Eden recordings of the first ticks give the truth for spawns (every stage here agrees to 0.01).
- Whether a dynamic collision moves: put a fighter on it with the trace script's `place <tick> <port> <x> <y> <facing>` (a fighter in its entrance is left alone: place
  from tick 150 on; the CPU on port 1 is not placed) and read its y over 1500 ticks. A recording of 1500 ticks takes 25 s (`run_probe.py --headless --no-build`); a
  tilt, a retracting platform or a drift shows at once. `--seed` changes the stage's draws.
- Scenery: a row of `kStages` in ult_model.c (the sets, the first render/light file, a probe set). `ls` of `stage/<folder>/normal/model/` is in the asset catalogue
  (`strings` over `cache/ultimate/assets/catalogue.*.smc`). A set the stage's code moves (not a clip) takes `.shift_mask` / `.shift` or `.tilt_mask`.
- The app lists only the stages data/picks.toml names for a game whose picks name any: a new stage needs its folder there (`--stage` finds it by the folder too).
- `frontend_ultimate --stagebx` (ctest `frontend_ultimate_stagebx`): the lvd counts, the spawns on floors, the placed parts, a 1200-tick match saved and replayed.

### Lylat Cruise (fox_lylatcruise, xstarfox_00.lvd)

Why it was defined but not offered: the graphics rounds could not fit a still frame (its match is a scripted scene with a moving camera: claim
`ult.stage.lylat-siege-not-imported`), and the collision is bound to a set whose clips do not move it. The sim side needed only the roll.
- **Collision**: the ship's body (obj 3: floor from -80 to 80 at y -8 .. 0 with a hull below, two ledges), and three drop-through platforms (R, C, L at y 20.4 .. 28.4),
  all four bound to `dyr_ZGdiff_set`. Spawns (+-51.5, 22.2) on the wings, (+-20, 0) on the body; blast -230 .. 230, 180 .. -125.
- **The roll** (claim `ult.stage.lylat-tilt`): the whole ship rotates about (0, 0) by up to +-8 degrees, level between swings. The game's recordings (idle, swapped,
  both at the middle, one on the far wing, five seeds) show it does not depend on the fighters and does depend on the seed (two swings are the same on seeds 3 and 4, seed
  1 plays them 1455 ticks later). The two commonest swings are kept as keyframes (peaks 8, -5, -8 exactly) in an order, direction and pause drawn from the match seed;
  the stage's script (main 0x2983D2C ..) was not read. Collision (`lin` of the four objects), what stands on it (`EnvRules.line_speed = ult_line_speed`: the angle's
  change times the point's distance) and the ship's set (`StageSets.tilt_mask`) all follow the same function of the tick; restore and resim are byte-identical (the
  function is of tick and seed only).
- **Hazards off**: the game's Stage Hazards switch was not found (the rule block's byte is unknown); the roll is always on here. Not done: the asteroid / battleship /
  Corneria phases of the backdrop (`dyr_asteroid_set` .. ), the warp, the Arwings' passes and their sounds (`se_stage_fox_lylatcruise_arwin_*`, `warp_in/out`).
- **Scenery**: `dyr_space_set` and `dyr_zgdiff_set`; the ship matches the game's frame in structure (wings, tower, engines) at the app's camera, which is farther than the
  game's. Audio: `se_stage_fox_lylatcruise_amb1_loop` from the start (the bank's tone; the game's own play was not logged).

### Yoshi's Island (yoshi_island, xcrayon_00.lvd)

- **Collision**: the floor (obj 0: 19 segments, a shallow dip to -3.5 in the middle, four ledges, walls to y -224), the high platform (obj 1, GimmickPlatform01,
  -32 .. 32.8 wide, local to bone S63_YAK_yuka, dynamic offset (0, 25.0664)), and two lifts (obj 2, 3: GimmickPlatform02 / 03, 22.5 wide at local y 2.24).
  Blast -220 .. 220, 180 .. -125.
- **Found and fixed** (claim `ult.stage.dyn-static-offset`): a dynamic collision on a bone that never moves was left at its local place; its offset (0, 25.07) is its place.
  Mario placed on the high platform stands at y 27.204 for 850 ticks (the platform neither moves nor tilts); the game's spawns 2 and 3 are at (+-25, 27.194).
- **Hazards off**: the two lifts are off (claim `ult.stage.gimmick-parts-off`: Mario placed at (0, 3) falls to the floor); the Shy Guy is not drawn. The model set
  `s63_yak_yuka` is raised by the same 25.07. Not done (divergence `ult.stage.yoshis-island-hazards`): the lifts' rise and the seasons' cycle (the render files
  `stage_<season>.shpcanim`, `chara_<season>`, `*_<season>` transitions: the draw is the spring look), the Shy Guy, `se_stage_yoshi_island_liftup / heiho_* / season0x`.
- **Scenery**: sky, backdrop (the Chain Chomps), the ring and the platform; the game's frame at tick 300 shows the autumn look (orange sky), a season the match opens in.

### WarioWare, Inc. (wario_madein, xmadein_00.lvd)

- **Collision**: the floor (obj 0: 7 segments, top at 11.58, two ledges, walls to -160) and four drop-through platforms (LU / RU at y 60.84, LD / RD at 36.50), all five
  bound to bone `ring` (no model set of that name: unresolved, so the lvd's places stand). Blast -180 .. 180, 210 .. -95; spawns (+-36, 36.5) on the lower platforms.
- **Recorded** (claim `ult.stage.warioware-microgames`, 3600 ticks): the platforms are there until about tick 1310, then the fighters stand on the floor (11.59); at tick
  2140 the floor carries a standing fighter from x 36 to 97 and off the floor's end. The microgames are the stage's code; not run (divergence
  `ult.stage.warioware-microgames`): the stage is its lvd's start state throughout.
- **Scenery**: `stgmadein00e` (backdrop, partial) and `stgmadein00` (the playing field: the blue block under the platforms agrees with the game's). The game's frame
  has the room's line drawing behind (a microgame's set); not found among the sets tried. No stage audio (the bank has only the microgames' numbered tones).

### Flat Zone X (flatzonex, gw3_00.lvd)

- **Collision**: the floor (obj 9: -324 .. 324 at y -51.75), four balcony platforms on the left building (obj 10 .. 13, `00_Col`: world coordinates, y -36 .. 100,
  x -324 .. -76) and nine gimmick platforms (obj 0 .. 8: the Fire scene's steps and manhole, all at the origin in the lvd, local to their bones). Blast -150 .. 150,
  140 .. -110; spawns 0 .. 6 on the floor (70, -80, -30, 20, -55, 45, -5).
- **Recorded** (claim `ult.stage.gimmick-parts-off`): no floor at (0, 2.5); the steps are off here. The scenes gw3_01 .. 04 (Helmet, Lion, Oil, Chef: the set names)
  are the other lvds and a scene change by the stage's code: only gw3_00 is loaded (divergence `ult.stage.flatzonex-scenes`).
- **Scenery**: the Fire scene (`stc__fire_set`, `_building_set`) inside the Game & Watch case (`stc__game_watch_body_set`); the steps, the manhole and the crowd of figures (`_step_set`, `_manhore_01_set`, `_etc_set`) are left out; at the app's camera the case's bezel is in view where the game's
  closer camera shows the LCD only. No stage audio (numbered tones only).

### Boxing Ring (punchoutsb, punchout_00.lvd)

- **Collision**: the huge floor (obj 0: 20 segments across x -626 .. 626 with the ring's apron at y 0.39 and the ring step up to 16.0), the ring (obj 1 .. 4: the
  platform 16.0 with the corner posts' tops at 29.15), and the hanging light (obj 5, a one-way platform -46 .. 46 local to `dyr_light_set` bone box00).
  Blast -255 .. 255, 210 .. -65; spawns (+-52, 16.0), (+-23.5, 16.0), then the apron.
- **Found** (claim `ult.stage.boxing-light`): the light platform stands at y 108.224 (the bone's rest world height), not at the lvd's local y 0: a fighter reborn there stands
  on it for 3000 ticks. The clip (240 frames, the box drops 81 units from frame 60) is some hazard's and did not run; the platform is fixed at its rest place
  (`kFixedAt`), where a looped clip would have put a phantom floor under the ring.
- **Scenery**: crowd, ring, ropes, the truss and the screen (the c01 backdrop): the structure matches the game's frame; the lights, lasers and the board are not drawn.
  Audio: `se_stage_punchoutsb_amb1_loop` from the start.

### Left

Lylat's script (the real swing order and times, the hazard switch, the scene phases and their sounds / effects); Yoshi's lifts, seasons and Shy Guy; WarioWare's
microgames; Flat Zone X's scenes and steps; Boxing Ring's light drop and its lights; cameras and light fits for all five (the frames agree in structure only);
the Stage Hazards switch as a rule (the engine has none: PB-U-FORMS' Omega / Battlefield forms are the level versions).

## STAGE-ULT (2026-12-21): the player's stage notes

Out of the stage select's rotation (data/stage_select.toml, data/picks.toml; the engine still plays them): Flat Zone X, Boxing Ring, Small Battlefield,
Pokemon Stadium, Green Greens, Norfair, Peach's Castle, Kongo Jungle, Hyrule Castle, Saffron City, Unova Pokemon League, Mushroom Kingdom, Kongo Falls, Town and City.

- **Fountain of Dreams** (claim `ult.stage.fountain-reflection`): the side floors (one model placed twice), the curtain round the bowl, the pool's mirror
  (the reflection pass's set drawn mirrored at y 0). Left: the jets, the reflection's blur (divergence `ult.stage.fountain-jets`).
- **Smashville** (`ult.stage.sv-windows`, `ult.stage.sv-night`): the night window lights alone, as decals (the z-fight was four coincident light sets); the
  stage's spot lights; a night light for the far town. Left: the villagers (`ult.stage.sv-guests`), a grey triangle by the shop door, the awning's green, the sparkles' glow.
- **Pokemon Stadium 2** (`ult.shader.sprite-anim`, `ult.stage.ps2-level`): the crowd's sprite sheet runs; the stadium's emission 1.2 -> 2.4. Left: the lights'
  glow and flare, the screen's video.
- **WarioWare** (`ult.stage.warioware-boil`): the room's lines, pig and flower boil (the clip's sprite cells).
- **Kalos** (`ult.stage.kalos-glass`; new scenario stage_look_kalos): the ring glass's crackled reflection of the hall. Left: the floor's glows (Magic_Light), the
  panes' level and saturation, the windows' colours.
- **Yoshi's Story**: the wool balls are the game's (FabTree*: knitted balls with patches and seams); the mip chains (MIPMAPS, 2026-12-21) halved the dark speckle they aliased into, a busier knit is left
  (divergence `ult.stage.no-mips`).

## ULT-STAGE2 (2026-12-21): the leftovers of STAGE-ULT

- **Kalos** (claims `ult.stage.kalos-windows`, `-rim`, `-frame`, `-glass`): windows blue (their emission over a dimmed albedo), the floor panes' deep colours
  (colorSet1 linear), the ring frame light blue-grey (CV13 1.5 no longer clamped), Magic_Light is the rim band (unlit blue). stage_look_kalos 300 MAE 28.3 -> 21.4.
  Left: the floor's bright glows (not Magic_Light; divergence `ult.stage.glare-rays`).
- **Fountain of Dreams** (`ult.stage.fountain-jets`): the stage's effect package loads (the folder lookup was wrong for every stage but Battlefield / FD) and
  the jets' sets stand under the floors. Left: the jets' width and spray, the floors' motion, the reflection's blur / ripple, the leaf colours (divergence
  `ult.stage.fountain-jets` has what was found).
- **Pokemon Stadium 2** (`ult.stage.ps2-screen`, `ult.stage.ps2-lights`): the AuroraVision shows the match live (a second render into the screen's texture);
  the lamp faces brighter. Left: the glare's halo and rays, the screen camera's program.
- **Smashville** (`ult.stage.sv-window-add`): the window cards add their light: no brown pane on the Able Sisters' window, no grey triangle by its door.
  Left: the awning's green (not found in the sets looked at), the sparkles' glow, the villagers (divergence `ult.stage.sv-guests`, not looked at again).

## STAGE-ULT (2026-12-23): the playtest's three stage notes and a collision-vs-model sweep

The notes (playtest_notes/2026-12-23_190824_brawl_wario, _190901_ultimate_peach, _191230_ultimate_cloud) and what each was:

- **Smashville, "This platform has disjointed hitbox"** (claim `ult.stage.sv-phase`): the moving platform's collision ran 67 frames ahead of its model. The
  renderer drew the platform at the clip's frame = match tick; the sim used tick + 67 (a phase fitted from one game frame). A recording of Mario set over the
  middle every 50 ticks (tests/ultimate/stage_sv_platform.txt) says the game's is 0: he lands at 300 and 900 only and rides at the clip's per-tick speed to
  1e-5. Fixed in the sim (phase 0); the renderer now also loops the bound sets as the sim does (`ult.stage.dyn-render-clock`). Before: the replay at tick 1600
  shows Wario standing on nothing with the platform's model off at the left edge; after, the model and the collision are the same place at every tick.
- **Fountain of Dreams, "The stage has no floor"** (claim `ult.stage.lvd-zero-normal`): the main body's 30 segments have zero normals in the lvd; the importer
  took each kind from the normal, so all 30 were ceilings and a fighter fell through the bowl (Peach to y -39.9 and on). The geometric normal (outward for the
  shape's winding) is used for a zero one; the game's Mario stands at 0.37 / 0.894 (tests/ultimate/stage_fountain_floor.txt), ours the same. No other
  stage's lvd has a zero normal.
- **Kalos, "geometry that I'm standing on that shouldn't be there"** (claim `ult.stage.kalos-rooms-off`): every room's collision was on in the hall: Cloud
  stood on the Steel room's sword (x -5.4, y 23.92); the Water room's platforms (35), the Fire room's (30) and the Dragon room's ledges stood there too. Only
  the hall's are on now; the game's Mario falls past all of them (tests/ultimate/stage_kalos_rooms.txt).

The sweep: `frontend_ultimate --stagemesh [ID]` (ctest `frontend_ultimate_stagemesh`, 40 s) takes every normal-form stage the app offers, steps a match to
tick 1200 and at every 150th tick samples the floors the sim has on (every 1.5 units inside the camera region) against the triangles of the model sets the
renderer draws at that tick (near sets only, within 30 units of the play plane, posed as models.c does, the moving collision's sets on its clock); a floor
object under half drawn fails, as does one of the four first spawns with no floor under it. Research switches: `SM_STAGEMESH_LOG` (the sets, the moving
objects' offsets and every undrawn sample), `SM_STAGEMESH_NOCLOCK` (the renderer's old clock: Smashville fails, 16% drawn at tick 300), `SM_STAGEMESH_TRIS=x`
(the triangles over x). What it found besides the three notes, all fixed but the last:

| stage | found | fix |
|---|---|---|
| Kalos | the hall's side platforms (y 30, under spawns 2 / 3) solid but not drawn | `stc_b00_yakumono_bighall_surinuke_set` drawn |
| Kongo Jungle (64) | the two moving plates' collision moved, their models stayed (the clip is `motion.nuanmb`, which only the sim read) | the renderer reads it for a bound set |
| Town and City | the lifts' collision with no model (the set was not drawn; its clip, 6001 frames, was over the renderer's 6000 cap) | `dyr_ring_lift_set` drawn, a bound set's clip up to 12000 frames |
| Kongo Falls | the two log footholds solid at the lvd's rest with no log there; the game's are not solid at the start (tests/ultimate/stage_kongofalls_logs.txt) | off (claim `ult.stage.kongofalls-logs-off`) |
| Boxing Ring | the ring's canvas (y 16) and the hanging light (108.2) solid, neither drawn (the ring set holds the posts, ropes and apron only; `dyr_light_set` is not in the list) | not done: out of the select's rotation; the check reports it KNOWN |

Not flagged by design: geometry that is drawn but not solid (a backdrop's floor), a cut-out card counted as drawn, the Battlefield and Omega forms (shared
shapes). Spawns may sit up to 10 above their floor (Peach's Castle's 6.5: the fighters drop at the entry) and 1 under (Fountain's spawn 2, 0.57).
