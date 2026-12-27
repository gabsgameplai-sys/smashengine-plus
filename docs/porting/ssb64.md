# SSB64: porting by hand

*Part of [docs/PORTING.md](../PORTING.md). Target: US 1.0 ROM. Spec: the 100%-matched decomp of SSB64.
Maturity: **mature**. Hand-ported and traced specials: Fox, Pikachu, Mario, Luigi, Donkey Kong (with the
cargo hold), Samus, Captain Falcon, Jigglypuff, Ness, Yoshi, Link and Kirby (Final Cutter, Stone, Inhale
and the eleven copied abilities). Remaining fighters run approximate template rows.*

## Where things are

| | Path |
|---|---|
| Fighter status code (the spec) | the decomp's `src/ft/ftchar/ft<kind>/ft<kind>special{n,hi,lw}.c`, status table `ft<kind>status.h` (`dFT<Kind>SpecialStatusDescs`), motion enum `ft<kind>.h` |
| Move scripts (the spec) | `src/relocData/NNN_<Kind>MainMotion.c` (`ftMotionCommand d<Kind>MainMotion_<Name>[]`), offsets `include/ft/motiondesc_offsets.h`, motion rows `src/ft/ftdata.c` |
| Weapons (projectiles) | `src/wp/wp<kind>/`, `wpmanager.c`, `wpprocess.c`, `wpmap.c` |
| Attributes | `NNN_<Kind>Main.c`; `FTAttributes` at `kSSB64Chars[k].attr_off` in the main file (Fox: file 0xD1 + 0x46C) |
| Stages | `src/gr/`, `src/mp/` (`mpCollisionInitGroundData`, `dMPCollisionGroundFileInfos`) |
| Our module | `engine/games/ssb64/`: `ssb64_ft_<kind>.c` (hand ports: fox, captain, donkey, samus, ness, link, mario (+Luigi), pikachu, purin, yoshi, kirby), `ssb64_capture.c` (grabs of every kind), `ssb64_attack.c` (Catch / Throw / Thrown / Shouldered), `ssb64_ft_tmpl.c` + `ssb64_tmpl.h` (template specials), `ssb64_states.c` (common states, the special gate `special_entry`, `ssb64_special_state_def`), `ssb64_weapon.[ch]` (weapons as `SM_KIND_ARTICLE`), `ssb64_script.c` (motion script to core VM), `ssb64_stage.c`, `ssb64_rom.c` (ROM, VPK0, file loader) |
| Generated | `gen/ssb64_data.h` (`tools/ssb64_gen.py`: struct accessors), `gen/ssb64_tables.h` (`tools/ssb64_tables.py`: `kSSB64Chars`, motion tables, `kSSB64Special<Kind>`), `gen/ssb64_efx_table.h`; probe layout `probes/n64/ssb64_layout.h` (`tools/ssb64_layout.py`). The generators read `$SSB64_DECOMP` and `$SSB64_ELF` (the decomp's built ELF) |
| Tools | `ssb64tool ROM (file ID \| dump ID \| attr FILE OFF \| motions [KIND] \| loadall)`, `ssb64sim`, `ssb64modeltool`, `m64probe` |
| Research | `research/ssb64/claims.toml`, `divergences.toml`, `research/survey/ssb64.md` (motion-command opcode table §D) |

## A. Port a special

**1. List it.**
```sh
tools/dev/smdev.py moves ssb64 fox
```
Each row is: the status id (220 + its index), the motion row, the animation file, the motion-script
array, and our port (`hand` or `template`). `--procs` adds each status's update/interrupt/physics/map
procs from the decomp's status table; the weapons the fighter owns are listed below the rows.

**2. Read the status code and its script.**
```sh
tools/dev/smdev.py script ssb64 fox SpecialN --engine     # procs, the decomp's motion script, our lines
tools/dev/smdev.py ref ssb64 ftFoxSpecialNProcUpdate       # the proc's body + our // ref: citations
```
The engine runs the ROM's own motion-script words (`ssb64_script.c` decodes them: the opcode is the top
6 bits, ref `ftMainParseMotionEvent`). The decomp's array is the readable form of those words.

**3. Parameters.**
```sh
tools/dev/smdev.py params ssb64 fox                # every FTAttributes field, named
tools/dev/smdev.py extract ssb64 0xD1 --hex 64     # the decompressed file's raw bytes
```
`--struct NAME --file ID --offset OFF` decodes any other generated struct (`WPAttributes`,
`FTSpecialColl`, ...) once you know where it sits (the decomp's `ll*` offsets, `gen/ssb64_data.h`).

**4. Write the states.** Copy the pattern of `ssb64_ft_fox.c`:
- a `StateDef` table `S(id, "Name", update, interrupt, physics, map)` per status, `// ref:` per function;
- an entry function the special gate calls: `special_entry()` in `ssb64_states.c` switches on the
  fighter kind and tries `ssb64_<kind>_special(w, e, which, enter)` before the template;
  `ssb64_special_state_def` resolves status ids >= 220;
- the motion data per status comes from the generated `kSSB64Specials[kind]` rows;
- a weapon gets an `SSB64WeaponDesc` in `ssb64_weapon.c` (proc_update/map/hit/shield/hop/setoff/
  reflector/absorb, pierce and stage-end flags), spawned with `article_spawn`. Its attributes come from
  `WPAttributes` in the fighter's special file (`file_load(ll<Kind>Special1FileID) + ...`).

Needed decomp structs or symbols that aren't generated yet go into `tools/ssb64_gen.py` (accessors) or
`tools/ssb64_layout.py` (probe offsets). Regenerate both and check that the output only adds lines.

**5-7. Scenario, trace, regression.**
```sh
tools/dev/smdev.py trace ssb64 proj_laser_hit       # m64probe --headless, then sim + tracediff
tools/dev/smdev.py sim ssb64 proj_laser_hit --feed hits
tools/dev/smdev.py sim ssb64 proj_laser_hit --rollback-fuzz 50
tools/dev/smdev.py sim ssb64 proj_laser_hit --snapshot-test
tools/suite.sh -j 8 -b build -o OUTDIR ssb64         # before and after a change; cmp the folders
```
The probe boots from reset and writes the VS setup at the first scene switch, so there is no savestate
and the RNG is the same every run (DESIGN §4). The suite expects traces in the main checkout's
`build-sim/{hits,ssb64_ledge,ssb64/projectiles,ssb64/specials,ssb64_extra}/` (`smdev sim ssb64 --list`);
`tests/ssb64/specials_*` go in `ssb64/specials`. The usual port workflow: teach the probe to log the new
thing and regenerate the layout, write and record scenarios, port the statuses with refs, run
`tracediff --strict` free and `--feed hits`, run rollback-fuzz and snapshot-test, check that older traces
stay byte-identical, and write the claims and divergences. The template engine (`ssb64_ft_tmpl.c`) gives
every fighter's three specials as phase chains (`TP_STAND/AUTO/VEL/HOVER/POUND`, ends
`TE_ANIM/TIMER/RELEASE/TAP/LAND`) with a generic weapon; it is untraced and the divergence lists what it skips.

**8. Frontend and manifest.** Update `ssb64 = { kind = "fox", specials = "partial" }` in
`data/fighters.toml`. Then run the ctests `ssb64_specials` (every fighter's specials end actionable within
420 frames, snapshot/restore matches, at least one special hits) and `frontend_ssb64_items` (weapons in the
app). `smdev shot ssb64 fox --special lw` shows our side.

## B. Port a stage

```sh
tools/dev/smdev.py stage ssb64 --list         # castle sector jungle zebes hyrule yoster pupupu yamabuki inishie
tools/dev/smdev.py stage ssb64 pupupu         # polylines (SSB64 lines are multi-vertex), points, blast, camera + PNG
```
SSB64 lines keep the game's own line ids, so a traced `floor_line` compares directly. A vertex's game
flags are `0x4000` pass and `0x8000` cliff (ledge). The importer turns them into `SM_SURF_*`
(`ssb64_stage.c`; material 4 is never a left ledge). Units are SSB64's own: a blast zone of +-9000, about
30x the modern games (claim `units.scale`).

Registration:
- `ssb64_stage_load(Stage *, gkind, ...)` takes a ground kind (`SSB64_GR_*`, `dMPCollisionGroundFileInfos` order);
- `ssb64sim` `stage_by_name` and `kStages` (the names scenarios use);
- `engine/frontend/fsession.c` `kSSB64VSStages` (the app's list);
- `ssb64_model.c` `kGroundFiles[gkind]` (model, layers, light angle, clock-driven animation);
- `data/picks.toml` `[ssb64]` / `[ssb64.stage_tracks]`.

Stage tests: ctest `ssb64_env_trace` (fighter-ticks against the trace), `ssb64_allchars` (all 12 fighters
on all 9 VS stages build their MatchAssets), and the scenarios `tests/ssb64/env_*`, `rebirth_*`, `ledge_*`.
The 1P/bonus stages are not imported (`SSB64_GR_COUNT_VS`). Music needs the sequencer for `S1_music.sbk`
(`ssb64_audio.h`), which is not done.

## C. Fix a bug

```sh
tools/dev/smdev.py sim ssb64 NAME                 # first differing tick and field
tools/dev/smdev.py sim ssb64 NAME --exact-all     # bit-level differences the tolerances hide
tools/dev/smdev.py trace ssb64 NAME               # re-record: did the game itself change, or our probe?
tools/dev/smdev.py ref ssb64 <function>           # the spec
```
Headless pictures of the real game: `m64probe --mute --offscreen --frames SPEC --frames-out DIR`
(`probes/n64/m64offscreen.c` gives the video plugin a windowless context on macOS);
`tools/ssb64fx_compare.sh` uses it. `m64probe --headless` uses the dummy video plugin and cannot save
frames. `tools/emu_match.sh ssb64 ... --headless --shot` and `smdev trace ssb64 F --play` don't pass
`--offscreen` and are refused.

What the probe reads: `probes/n64/ssb64_probe.c` plus `ssb64_layout.h`, which holds the decomp's struct
offsets and symbol addresses, generated by compiling the decomp headers for MIPS and reading the ELF.
`m64probe` uses mupen64plus's debugger API (built with `DEBUGGER=1`); the core itself is unpatched.

Lessons:
- Bound every data header by a known count; trailing data reads as plausible pointers (a figatree header
  read past its end into a TraI spline broke Samus's assets).
- `tools/ssb64_tables.py` must fail on a motion row it cannot parse (a skipped `label + 0x8` row once
  shifted every later motion).
- The game has no weapon serial; the probe numbers weapons itself, and fed contacts name the weapon by
  that id.
- Trust the ROM over the wiki (the blaster does 6%). Record every finding as a claim.
- New scenarios find unrelated bugs; run the older traces after a change.
- Forcing Final Destination through the VS scene crashes the game (DESIGN §6); test on the VS stages.

## D. Mod fighters

Smash Remix's new fighters are built from the pack's patched ROM by `ssb64_modfighter.c` and offered once
the session's sweep passes them (FRONTEND §3.15). Some do not pass (Metal Mario, Giga Bowser, Mad Piano and
Peach never catch; Dark Samus and Young Zelda have no smash; Sandbag has no attacks). Remix's custom
commands other than 0xDB are skipped. `smlibrary sweep remix remix:ID` traces one; `xgamesim --library FILE
--p mod:remix:falco` runs one under the harness's rollback checks.

## Gaps

Open: the Kirby inhale wind and the capture / lose stars' drawing; Ness's PK Thunder reflect and the PK Fire
pillar taking hits; Yoshi's egg-lay effect and the fighter hidden inside the egg; Captain Falcon's slope
tilt and Jigglypuff's air jumps. The 1P/bonus stages and the music sequencer are not done. The hat of
Kirby's copy is joint 6's model part (`ssb64_parts_at_base`); fighters with `is_invisible` are not drawn.
See `research/ssb64/divergences.toml`.

## Items (Link's Bomb)

An item is a weapon-shaped article (`SM_KIND_ARTICLE`, kind `0x20 + nITKind`, `ssb64_wp_is_item`) whose
attributes are an `ITAttributes` (same hitbox words as a `WPAttributes`, plus the damage collision,
`weight`, `type`, `vel_scale`). Ness's PK Fire pillar is one; the Bomb (`ssb64_ft_link.c`,
`SSB64_WP_ITEM_LINKBOMB`) is a *held, hittable* item:

- **Status** is `SSB64Weapon.phase` (Wait, Fall, Hold, Thrown, Dropped, Explode); `ssb64_link_bomb_desc(phase)`
  is that status's procs (`proc_update/map/hit/shield/hop/reflector/damage`), as `dItLinkBombStatusDescs`.
  Its variables are in `SSB64Weapon.vars` (96 bytes), the item-wide fields (`is_hold`, `owner_none`, damage
  collision and queue, item hitlag) in `SSB64Weapon`.
- **Held**: `SSB64Ext.item` is `fp->item_gobj`. A held item has no movement, map or hitbox, is drawn at the
  hand's `joint_itemlight_id`, and the trace reads its DObj's constant local translate
  (`ssb64_link_bomb_trace_pos`, claim `ssb64.link.bomb`). `bomb_release` is `itMainSetFighterRelease`.
- **Hit by a fighter or a weapon**: `item_detect_attacks` (`ssb64_weapon.c`, run in the item's Detect) tests
  fighters' active hitboxes and weapons' against the damage collision and queues the damage; Resolve runs
  `proc_damage` first, then sets the item's own hitlag.
- **Fighters**: `ssb64_item_state` holds the common `LightGet` (100) and `LightThrow*` (104..121)
  statuses; the throw gates are in the attack/catch/guard/escape gates (`ssb64_item_throw_*`), the
  pick-up check in the jabs' and tilts' set-status (`ssb64_item_get_check`), a damage drop in
  `stage_damage`, a KO's cleanup in `dead_set`.
- **Probe**: `probes/n64/ssb64_probe.c` logs held items (`dump_item_entry`) and an item's reflect
  (`ftMainUpdateReflectorStatItem`); the item RNG site `rng.item_throw_despawn` is in `ssb64sim.c`.

## Effects, screen shake and the match start (presentation)

- **Camera quake** (`ssb64_vfx.c` `quake_*`, `VfxGame.camera_shake`, `app_effects_camera_shake`, applied to
  the camera centre in `main.c` `render`): `SSB64_EFX_QUAKE` / `SSB64_EFK_QUAKE_MAG0..2` play the ROM's
  QuakeMag stream as the look-at's velocity (claims `ssb64.vfx.quake`, `ssb64.vfx.quake-sites`). The decomp
  has no per-hit shake; the sites are KOs, wall and floor bounces, Falcon Dive, Pikachu's thunder, Yoshi's
  egg, items. Test: `ssb64fx_adapter`. Screenshot: `smashengine ... --demo-ko --screenshot out.png
  --ticks 566`. Not done: wall/ceiling-bounce, Kirby and PK Thunder-rebound quakes, stage-hazard and item
  quakes, controller rumble.
- **Match start**: `sm_start.c`'s timing is the game's (Three 210, Two 270, One 330, GO 390; claim
  `ssb64.start.trace`). The fighters' entrances and the traffic light are not drawn as in the game;
  `hud.c` slides a stand-in traffic light in at 90 (divergence `ssb64.start.entrance`). Entrances
  (`ssb64_entry.c`, claims `ssb64.entry.*`, research/entrances.md) play the Appear motions, which are
  AObjEvent32 streams (`ssb64_clip_load_animjoint`).
- **Weapons drawn** (`ssb64_wpmodel.[ch]`, `models.c ssb64_draw_weapons`; claims `ssb64.vfx.weapon-display`,
  `ssb64.vfx.weapon-variants`, divergence `ssb64.vfx.weapon-models`): each kind's WPAttributes (file +
  offset in `kSrc`) gives its display list, MObjs and joint animation; the DObj's matrix kind (0x2E
  billboard, 0x46 / 0x47 camera-axis, TraRotRpyRSca) is `ssb64_wpmodel_pose`. Drawn: Mario's and Luigi's
  fireball, Fox's blaster, Samus's charge shot and bomb, Pikachu's Thunder Jolt and Thunder, Yoshi's egg
  and stars, Ness's PK Fire and PK Thunder, Link's boomerang and spin attack, Kirby's cutter. Not drawn:
  the PK Fire pillar's flame and weapons the sim doesn't spawn. Test `ssb64fx_wpmodel`. Screenshots:
  `--demo-shoot n` / `lw` / `hi` (`SM_DEMO_HOLD=60` holds the charge); `SM_NO_WEAPON_MODELS=1` leaves them undrawn.
- **Model effects**: the ground Thunder Jolt's six bolt DObjs are hidden and shown by the joint stream's
  SetFlags and flip textures through MObj streams at anim speed 0.5 (`SSB64WpModel.fpart`, picked by
  `JoltVars.anim_frame`; claim `ssb64.vfx.thunderjolt-ground-anim`). Colour animations on fighters
  (`ssb64_vfx.c v_overlay`, `models.c ssb64_draw_entity`): color1 mixes the body toward a colour; claim
  `ssb64.vfx.colanim-draw`. Electric shock (damage ids 0x14.. + level) flashes black and replaces the body
  with `FTAttributes.skeleton[id]` lists (`models_set_skeleton_source`). Sleep notes are scripts 0x40..0x42.
  Eye texture ids go up to 11, both eyes as a pair on one joint (`pair_part`). A clamped texture with a
  smaller mask reads the window through mask and mirror, then clamps (`ssb64_gbi.c tile_texture`, claim
  `ssb64.gbi.clamp-mask`). Open: color2/light, hit-status colour animations (`ssb64.vfx.colanim-env`).
- Dev hook: `SM_DEMO_SCRIPT` lines count World ticks from GO and accept `U` / `D` for C-up / C-down.

## Donkey Kong's cargo hold

Donkey Kong's forward throw is a pickup (`ftCommonThrowProcUpdate`: at ThrowF's end the victim is
shouldered and DK is in `ThrowFWait`), then DK carries: walks, turns, jumps, falls, lands, drops through
platforms, and A or B throws the cargo (`ThrowFF` / `ThrowAirFF`, turned round first in the air with the
stick back). There is no auto-throw. The statuses are 235..245 in `ssb64_ft_donkey.c`; the victim's
`Shouldered` (184, mash-out) and the throw's end are in `ssb64_attack.c`;
`ftCommonDamageCheckCatchResist` / `UpdateCatchResist` (a hit under damage level 3 on a carrier is
`ThrowFDamage`) in `ssb64_damage.c`. Scenarios `tests/ssb64/specials_donkey_cargo*.txt`; claim
`ssb64.donkey.cargo`, divergences `ssb64.donkey.cargo-*`.

## Captain Falcon's and Jigglypuff's specials

Falcon Punch / Falcon Kick (`ssb64_ft_captain.c`) and Pound / Sing / Rest (`ssb64_ft_purin.c`) run the
decomp's statuses with the ROM's motion scripts; scenarios `tests/ssb64/specials_{captain,purin}_*.txt`.
Beyond the status code they needed:
- `proc_hit` / `proc_shield` for fighters (`SSB64_PROC_HIT_CAPTAIN_LW`, run from `ssb64_hit.c`
  stage_attack / stage_push): the Kick halves its speed scale on a hit or a shield contact.
- `FuraSleep` (status 165, `ssb64_furasleep_set`, entered from `ssb64_damage_goto` for the sleep element):
  300 - percent + 75 frames, mashing takes 4 off a press. The damage event of a hit with no damage reports hitlag 0.
- A stop at an edge (`SM_EDGE_STOP`) zeroes the body's depth, as the game's `*translate = edge_pos` does
  (claim `ssb64.stopedge.depth`).
Claims `ssb64.captain.falconpunch`, `ssb64.captain.falconkick`, `ssb64.purin.specials`, `ssb64.furasleep`;
divergence `ssb64.captain.kick-slope`.

## Lab mode: tunable attributes and hit values

`engine/games/ssb64/ssb64_tune.[ch]` registers two commit key spaces (`SM_PK_SSB64_ATTR` = FTAttributes
byte offset, `SM_PK_SSB64_MOVE` = a hitbox event or throw descriptor by its byte offset in the fighter's
MainMotion file, or a weapon by kind), owner = nFTKind. `ssb64_attr()` returns a patched per-entity copy
while a commit or the match's pack names the fighter; hit script events, throw descriptors and weapon
creation read through `ssb64_move_arg`, `ssb64_throw_desc` and `ssb64_wp_arg`. The script translator
appends the event's file offset to the hit events' raw words (`ssb64_script.c`). Body values (size,
collision diamond, ledge reach) are taken when a fighter is made, so a mid-match edit reaches only the
next fighter; a weapon's values are taken when it is made. Hitlag and SDI multipliers are not per-hitbox in
SSB64 (the shared formulas are in `sm_params.def`); hurtboxes, elements and sound kinds are not editable.
Test: `ssb64_tune` (ROM optional) and `frontend_labssb64`; panel tabs "SSB64 fighters" / "SSB64 moves"
(`--lab-tab TITLE` opens one).
