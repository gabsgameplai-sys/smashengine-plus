# Smash 4: porting by hand

*Part of [docs/PORTING.md](../PORTING.md). Target: Wii U 1.1.7, read from the user's own already-extracted `.wua`
(base v16 + update v304 + DLC v96; all DLC data ships in the update). Spec: **game files only**.
ACMD move scripts and MSC status bytecode are interpreted, and parameters come from the PARAM files.
Maturity: **partial**. The suite passes almost every scenario with the recorded windows (research/sm4sh/suite_baseline.md);
Fox's blaster and reflector run on the MSC interpreter and are traced, and the rest of the roster runs approximate MSC.*

## Where things are

| | Path |
|---|---|
| Move scripts (ACMD) | `fighter/<name>/script/animcmd/body/{game,effect,sound,expression}.bin`, keyed by the motion's mtable hash; weapons in `script/animcmd/weapon/<w>/` |
| Status code (MSC) | `fighter/<name>/script/msc/<name>.mscsb`: the common library (scripts 0..2238) plus the fighter's own; status tables with lines 0 pre, 1 main, 2 end, 3 init, 4 exec |
| Parameters | `fighter_param.bin` (+ `fighter_param_common.bin`) and `fighter_param_vl_<name>.bin` (vl group 0 = the motion table, groups 1.. the special's values) |
| Executable | `code/cross_f.rpx` of the title in use (its zlib sections): each fighter's motion table, whose bit 0x4 says whether the motion energy applies TransN (`sm4sh_exe.c`, found through the game's fighter-kind switch; `sm4sh.motion.exe-table`, `sm4sh.kinetic.motion-move-flag`) |
| Stages | `stage/melee/<Folder>/param/<Folder>_00.lvd`; Omega forms `stage/end/<Name>/…/Z_<Name>_00.lvd`; `animation/light.bin` |
| Our module | `engine/games/sm4sh/`: `sm4sh_script.c` (ACMD → core IR; only `game` affects the sim), `sm4sh_msc.[ch]` (the MSC VM), `sm4sh_msc_sys.c` (natives bound to module state, approximate natives, the watchdog), `sm4sh_status.c` / `_attack.c` / `_cliff.c` / `_damage.c` (common statuses hand-ported with `// ref: msc script_N`), `sm4sh_weapon.[ch]` (weapons as articles running their own MSC), `sm4sh_match.c` (`kMscFighters`, `kSimpleWeapons`, `kMscArticles`, the stage load; every special runs, approximate unless `kMscFighters` traced it), `sm4sh_stage.c`, `sm4sh_fs.c` / `_wua.c` / `_disc.c` / `_param.c` |
| Generated | `gen/sm4sh_acmd.h` (`tools/sm4sh_acmd_table.py`, SALT CMD_INFO), `gen/sm4sh_param_labels.h` (`tools/sm4sh_param_labels.py`, Smash Forge labels: tier 4, names only) |
| Tools | `sm4shtool IMG (info \| disc \| ls \| extract PATH OUT \| params NAME\|common \| vl NAME \| motions NAME \| script NAME MOTION [CAT] \| scripts \| grep WORD [NAME] \| conds [-v\|-r] \| wscripts NAME PART [HASH] \| stage [FOLDER] \| check …)`, `sm4shsim` (+ `--msc-trace`, `--msc-profile`), `sm4shimport`, `sm4shmodeltool`; `tools/sm4sh_msc.py`, `sm4sh_msc_dec.py`, `sm4sh_msc_survey.py`, `sm4sh_msc_systrace_diff.py`; `tools/sm4/` (`sminfo`, `smdiff`, `smfit`, `smsysdiff`) |
| Probe | `probes/cemu/` (sm4sh_probe.c, `run_probe.py`, `ADDRESSES.md`: the RAM map for v16 and v304), Cemu `probes` branch (`Probe.{h,cpp}`, `CEMU_PROBE`/`CEMU_PROBE_ARGS`, single core forced) |
| Research | `research/sm4sh/claims.toml`, `divergences.toml`, `graphics.md` |

Input: a Cemu `.wua` (base game + update + DLC) or a folder of extracted titles; disc images are not read.
Image paths: `sm4shsim --img`, else `$SM4SH_IMG`; `sm4shtool IMG` is positional; the app uses `--sm4sh-wua`/`$SM4SH_WUA`.

## A. Port a special

**1. List it.**
```sh
tools/dev/smdev.py moves sm4sh fox
```
```
  0x213 SpecialNStart              frames    7 scripts g-sx
  0x217 SpecialNLoop               frames   11 scripts gesx
  ...
engine: sm4sh_match.c kMscFighters (traced MSC)
```
The `scripts` flags say which ACMD categories exist (game, effect, sound, expression).

**2. Read the scripts.**
```sh
tools/dev/smdev.py script sm4sh fox SpecialNLoop --engine   # the game script as our IR
tools/dev/smdev.py script sm4sh fox --msc-status            # the fighter's status table (0x152 = SpecialN on)
tools/dev/smdev.py script sm4sh fox --msc 2329              # decompile one MSC script (SpecialN's main)
tools/dev/smdev.py extract sm4sh fighter/fox/script/msc/fox.mscsb --hex 32
```
`--msc*` extracts the `.mscsb` to a scratch directory and runs `tools/sm4sh_msc_dec.py` (`--status`, `N`).
`tools/sm4sh_msc.py FILE --script N | --callers N | --refs N` is the lower-level disassembler.

**3. Parameters.**
```sh
tools/dev/smdev.py params sm4sh fox --vl      # fighter_param entry with community labels, then the vl groups
tools/dev/smdev.py extract sm4sh --ls fighter/fox/script
```

**4. Write it.** Statuses from 0x152 (SpecialN) up are *interpreted* from the fighter's MSC when
`sm4sh_msc_status()` says so. The common statuses are hand-ported C, and `sm4sh_msc_native` short-circuits
the common ground and air groups. To trace-check a fighter's specials:
- add a row to `kMscFighters[]` in `sm4sh_match.c`: `first` status, a specials mask (N=1, S=2, Hi=4,
  Lw=8), the vl param group, the reflect-hit status, extra script hashes, and the weapons (kind, MSC
  or simple, speed and life from vl columns, spawn offset);
- bind the natives its scripts call in `sm4sh_msc_sys.c` (or the per-fighter `sm4sh_msc_sys_*.c`). The cast calls 914 distinct natives. Run `tools/sm4sh_msc_survey.py DIR --bound
  engine/games/sm4sh/sm4sh_msc_sys.c --fighter NAME` over every extracted `.mscsb`, named after the
  archive path with `/` → `__`, to see what is missing (`sm4shtool IMG ls .mscsb` lists them);
- keep new natives behind `sm4sh_msc_approx()` until a trace covers them, so traced specials stay byte-identical.
VM state (`Sm4shMscState`) is POD in the entity extension, and locals live on the C stack, so
snapshots need nothing extra.

**5–7. Scenario, trace, regression.**
```sh
tools/dev/smdev.py trace sm4sh proj_laser_hit             # Cemu, background copy (--bg), ~20 s
tools/dev/smdev.py sim sm4sh proj_laser_hit --snapshot-test
tools/suite.sh -j 8 -b build -o OUTDIR sm4sh
```
Scripts carry `--ticks N` in their header. The probe traces ticks 4..N-1, so a 420-tick script gives
416 lines. For native-level debugging, `probes/cemu/run_probe.py SCRIPT OUT --ticks N --systrace FILE --bg`
logs every MSC native call. `sm4shsim --msc-trace FILE` writes ours, and `tools/sm4sh_msc_systrace_diff.py
GAME.sys SIM.sys` compares them tick by tick (it skips the probe's `@` status marks and torn lines; its "first
difference" is usually the common library the C statuses stand in for, so read the natives of the special's own
script address range instead).

**8.** `data/fighters.toml` carries the fighter's `specials` level (Fox: `"partial"`, N and Lw traced, Hi approximate). The
ctests are `frontend_sm4sh_specials` (`[--fighter NAME] [--all] [-v]`: each special ground, air and
recovery against a dummy, settling, the watchdog, resim every 23 ticks) and `frontend_sm4sh_items`.
`build/sm4sh_acmd_flow` (ACMD control flow, no data) has no `add_test`; run it by hand.

### Worked example: Fox's blaster and reflector

Fox's N and Lw statuses run the shared code (`engine/games/shared/shf_fox.c`, PORTING §6.1) in
place of his own scripts 2328..2361, inside the same MSC runtime and natives; his bytecode is the oracle
(`SM4SH_MSC_BYTECODE=1`, ctest `sm4sh_shf_oracle`) and gives the same bytes. The interpreter path was built as follows:

1. Scenarios `tests/sm4sh/proj_{laser_hit,laser_clank,laser_reflect,shine_hit,shine_jc,shine_reflect}.txt` recorded with the probe
   (weapons as trace items, reflect events, the MSC syscall tracer).
2. The interpreter, `sm4sh_weapon.c` and `kMscFighters`. The traces also needed electric hitlag x1.5, the separate left-facing
   SpecialLw motions (mirroring the right-facing ones drifts), zero-knockback hits and per-use staleness.
3. tracediff compares items; claims `sm4sh.msc.fighters`, `sm4sh.weapon.*`, `sm4sh.reflect.*`; the other specials' approximations are
   under "approximate specials" in `research/sm4sh/divergences.toml`.

The recipe: extract the `.mscsb`, find the status lines with `--status`, decompile the special's script range, record
scenarios with `--raw`/`--systrace` (and `--dev 7781` with `probes/cemu/dev.py` for live reads), bind natives, compare with
`--msc-trace` and the systrace diff, then re-record the traces and run the suite.

## B. Port a stage

```sh
tools/dev/smdev.py stage sm4sh --list               # End_f BattleField_f and the Omega forms (end/<Name>)
tools/dev/smdev.py stage sm4sh battlefield          # the engine's Stage
tools/dev/smdev.py stage sm4sh end/Gw3              # Omega Flat Zone X
tools/dev/smdev.py stage sm4sh 64Jungle             # any stage/melee folder (sm4shtool stage)
tools/dev/smdev.py extract sm4sh --ls stage/melee/
```
- LVD sections are read in order: collisions, spawns, respawns, camera, blast. A segment's kind comes
  from its normal. Material byte 10 holds 0x40 (left ledge), 0x80 (right ledge) and 0x10 (no wall jump); flags[3]
  marks drop-through.
- `sm4sh_stage_load(fs, "End_f")`; Omega forms are `"end/<Name>"`. Register the stage in `engine/frontend/assetcache.c`
  `kSm4shStages` and in `data/picks.toml [sm4sh]` / `[sm4sh.stage_tracks]` (music from `bgm_mymusic.mmb`).
- Models: `sm4sh_stage_model_import` (render-side importer, with the stage clock). Lighting: `animation/light.bin` and the
  game's own shaders (research/sm4sh/graphics.md).

**Omega forms.** `stage/end/` has one form per stage; 54 have a collision and every one is offered (`kSm4shStages`, ids 5..55 in
alphabetical order; `research/sm4sh/stages.md` holds the survey table, the test `sm4sh_omega` its numbers). Each body is FD-shaped
(ledges ±86.9, blast −240/240/180/−115). Smash 4 has no Battlefield-style forms. No probe traces exist for them, and the normal forms'
hazards are listed, not implemented (`sm4sh.stage.omega-hazards`, `sm4sh.stage.omega-probe`). To add or check one: `sm4shtool IMG stage end/<Name>`,
a screenshot (`--quick --game sm4sh --stage <Name>` with `--screenshot`), and `SM4SH_STAGE_ONLY=<substr>` to import only the matching
model sets when a folder holds the states of one thing (a time of day, a look; `sm4sh_stage_model_shown`'s `kHide` keeps one). The
collision file's name varies (`sm4sh_stage_load` finds it). Music is the stage's My Music list (`kStageList` in `sm4sh_audio_music.c`).

Each model folder's `model.mta` plays on the stage clock (UV scroll, colour gain, texture flipbooks, mesh visibility;
`sm4sh_stage_mta_eval`, claims `sm4sh.stage.bg-mta-*`); `SM4SH_STAGE_NOMTA=1` turns it off, `SM4SH_STAGE_DEBUG=1` prints what each folder
bound. The stage's effect bank plays too: its ambient sets start at `effect_locator.xmb`'s places with the match (sm4sh_vfx.h, claim
`sm4sh.stage.ambient-sets`, test `sm4sh_fx_stage`; research/sm4sh/omega_backgrounds.md section 8). For a stage with a bank, check the
emitter count it draws (the end-of-match log line) against the game's instanced draws; `SM_S4FX_NOSTAGE=1` turns the bank off, `SM_S4FX_LOG=1`
lists the requests.

**Normal forms with moving parts.** Ids 56..59 (`Midgar_f`, `DKReturns`, `Wufu`, `64Jungle`; research/sm4sh/stages.md "stage_normal").
A base's start point places its collision (`normal_place`); a dynamic collision follows its set's own-name clip (`sm4sh_stage_dyn.c`,
precomputed per match, `sm4sh_stage_step` picks by tick), or its `_Stay` pose. Hazards that are native code are off (divergence
`sm4sh.stage.normal-hazards-off`). To record a stage: its kind from the game's table (claim `sm4sh.stage.kinds`; read through
`run_probe.py --dev` + `probes/cemu/dev.py`), a `k_stages` row in `sm4sh_menu.c`, a name in `sm4sh_match_set_stage`'s probe table, then an idle
script (`tests/sm4sh/stage_<name>.txt`, ~25 s a recording). Record first: a two-player idle trace is cheap and exposes what the data alone
gets wrong (spawns, platform heights). Tests: `sm4sh_stage_<Folder>`.

## C. Fix a bug

```sh
tools/dev/smdev.py sim sm4sh NAME --max 3
tools/dev/smdev.py trace sm4sh fox --play --p2 marth --stage battlefield   # Cemu in the background, a window capture
```
A recording that needs a controlled opponent (not a CPU whose AI runs under the overridden input): `human 1` in the
script makes P2 a human player, driven by its input lines like P1 (ADDRESSES.md "A second human"; `emu_match.sh
sm4sh --human 2` plays the same with a second pad).
RAM (`probes/cemu/ADDRESSES.md`): fighter = `*(*(0x102C06B0)+0x28) + slot*stride`. The stride is
**0x76B0 on v304** and 0x75A0 on v16. Percent is at +0x1B14, the work ints at +0x46C/+0x688, the weapon pool at
pool+0x6C (stride 0x1E20), and the MSC sys bctrl at 0x0337C6B8. The layout is picked by the `cross_f` checksum (v16
0x776ABB2B, v304 0x63FAA900; `sm4sh_layout.c`).

A fix is a scenario that fails, a change, and the suite byte-identical elsewhere. Examples: rolls, spot dodge and shield stop 0.11
inside the edge (`sm4sh_env.c`, `sm4sh_attack.c`) with `edges_roll_mario.txt`; jostle pushes only when the bodies overlap in height
(`sm4sh_jostle.c`) with `platforms_jostle_mario.txt`.

## D. Mod fighters

`sm4sh_match_add_mod` builds a pack fighter from a known folder without MSC (no specials, no weapons); only the
engine's own test packs use it. Running a mod fighter's MSC is the next step if a pack adds one (FRONTEND §3.15).

## Lessons from past work

Probe and recording:
- 1.1.7 is update **v304**. Probe addresses differ between v16 and v304 (stride, statuses shifted by 0x14 from the entrance on,
  GameInfo 0x104180F0 vs 0x10470D54).
- Run one Cemu at a time: parallel runs corrupt its transferable pipeline cache. `run_probe.py` without `--bg` starts Cemu in the
  foreground with your own settings; `smdev trace` always passes `--bg`. A rare H264 decode stall just needs a rerun.
- `run_probe` refuses a script whose ticks are out of order (two ports on one tick: port order). A scripted hit's tick can be timed
  with a sim run against any trace of the same pair. For lock-on and hit moves record "near", "mid" and "far" scenarios at once.
- Smash 4 has no slow ledge getups, and a rising fighter doesn't catch the ledge. Fit native-only behaviour to traces and record each
  fit as a claim. A "recorded specification" that looks invalid may be the answer (Peach's Vegetable has no air version,
  `sm4sh.peach.lw-ground-only`).
- `NETPLAY_BUILD_ID` changes whenever `Sm4shExt` or the character stream changes.
- Shaders: the game's `shader/texas_cross.nsh` is the reference; Smash Forge's soft-light formula is wrong.

Reading what the game does:
- Before guessing what an unbound MSC native does, grep the stored systraces beside the scenarios (`build-sim/sm4sh/**/*.jsonl.sys`:
  every native call, `tick objs pc ID: args -> result`) and read the result against the trace of the same tick
  (research/sm4sh/natives_runtime.md). Check whether the native is already bound for another fighter group at the same common-library
  call site. `tools/fuzz/fuzz.py sm4sh --audit` lists what the roster still reaches unbound.
- A fighter drawn in its bind pose is nearly always a motion kind with no animation: `sm4shtool IMG motions NAME` lists each kind's
  name (`?`: no guess hashed to it) and its file. Hash name guesses (CRC-32 of the lowercased name) against the unnamed kinds, then add the
  name and alias in `sm4sh_motion.c` (kExtraNames, kAlias) and a claim; check each alias against the motions' order and the vl loop
  flags. Rebuild the app (`ninja -C build-fe`) before a screenshot.
- A body that turns 180 degrees in one tick where the script flips the facing is the model's yaw following the facing: in those
  statuses the game keeps the yaw (`yaw_lr`, sm4sh_jostle.c) at the status's starting facing and the animation turns the body
  (claims `sm4sh.anim.roll-yaw`, `sm4sh.anim.throw-yaw`). The hurtbox capsules of a stored trace show it.
- A special's kinetic types (0x64..0x76 for Sonic, 0x32 UNIQ for Luigi's Green Missile and Diddy's Rocketbarrel) are the game's code,
  not natives the MSC calls: print the trace's energies per tick (`vel.energyN`) and match them against the special's vl row; every
  number falls on a column or a ratio of two. A status counter nothing writes is the game's C code: its first read value and step per tick
  are the specification. Look for fitted numbers in the owner's vl rows before calling them constants.
- A status that goes straight to another is a pre line's change: the common shift (script_6) reruns the pre of the status
  (claim `sm4sh.msc.pre-change`). A motion kind with no file that slides like another plays that one's file (compare root-motion steps).
- A new status's main runs in the same tick as its init when the change came from a main, but its motion script runs a frame behind
  (`script_lag`).
- Run the scenario against a recording and read the *fighter's* first differences before any bytecode: a wrong end frame is a motion
  kind playing a same-named file of another phase; a hold that ends early is a loop the vl flag does not give (`kLoopKinds`).

Moves with articles:
- A move that deals no damage although its body script runs may keep its boxes in an article's game script (Corrin's smashes, side
  special, bite and counter: `sm4shtool IMG wscripts kamui spearhand`). Check the weapon folders for a script under the move's motion
  hash or its `Set_Anchored_Article_Action` index. An article with no MSC folder of its own is an anchored limb (`sm4sh_weapon.c`,
  `kLimbArticles`): one recording with the probe's item list gives its kind, motion, frame and box centres, and the box joints
  2000 + k fit by trying the owner's joints as the attach point.
- An article with an MSC file of its own (`fighter/<f>/script/msc/<w>/<w>.mscsb`) is a *ported article*: a row in `sm4sh_match.c`
  `kMscArticles` (kind from the probe's item list, article index, the vl group of its parameters), its natives in `sm4sh_msc_sys_art.c`,
  its kinetic types in `sm4sh_weapon.c` `art_*`. Record with `run_probe.py --batch DIR --systrace auto --hidden`, then filter the
  systrace by the weapon's context (its first call is `7: 1 -> KIND`). Its parameter ids are `0x12000000 | k` / `0x02000000 | k` = column
  k of the owner's vl group. Natives that run inside another object's call (the owner's shoot `0x20 0x271A`) need the change made in
  place, its main run too.
- Per-article options in the table: a parameter block read flat from a column (`pcol`), a first status other than 0 (`first_status`),
  `pierce`, the box's FacingRestrict (argument 34) for the launch side, SHOOT_ARTICLE from the owner's game script (made at the
  article's next update), `shot_speed` / `shot_angle` for a shot whose speed no parameter holds, `mirror_flag`, `hold_joint` for one made
  at an owner joint, `back_float`, `stand`, `shoot_float`, and `model` (its skeleton, model.jtb and main.pac loaded as a limb's). The
  article's random draws are fed from the stored systrace by sm4shsim so a recording whose draw differs still compares. Read the
  article's systrace for flags nobody in the MSC sets (they are the game's code).
- Fix the owner first: an article's difference often shows first as the fighter's own (a landing needing ACMD `Add_Momentum`, jumps
  needing WorkModule int 2, a charge needing a looping Special*Loop motion).
- A solid article (Pac-Man's hydrant, the trampoline) is a landing surface for its owner; the sim's articles have no collision, so
  those specials stop where the owner reaches them. Some articles are not in the probe's item list (the thrown fruit): they show only in
  the hit event.
- An "approximate special" that fails a recording is often one rule the game's code adds beside its MSC (Yoshi's turn on the egg tick,
  his air rise from vl row 14): read the systrace for natives first, then look for the trace's numbers in the fighter's vl rows.
  A charging article that follows its owner every tick is placed from the owner in the late phase too.

## Gaps

Up specials (approximate) and side specials (not simulated for Fox). 80–130 unbound natives per fighter.
No traces on the Omega forms (BF and FD are covered by `platforms_*`/`edges_*`). Normal-form hazards. `--play` doesn't set costumes, stocks or
the CPU level.

Fighters whose normals or grabs are not the common ones (research/sm4sh/status_log.md S4-6): **Ryu** has a light and a strong motion pair for
the jab and the tilts instead of the common kinds (sm4sh_attack.c, claims `sm4sh.ryu.*`), and **Olimar**'s grab, throws, smashes and
aerials are his Pikmin's. The Pikmin are article entities (`sm4sh_pikmin.c`, claims `sm4sh.pikmin.*`): a party of up to three (the game's
article limit) in a fitted follow line (`sm4sh.pikmin.follow-ai`), Pikmin Throw, Winged Pikmin's hold and lift, Pikmin Order and the Pluck
on the approximate natives; the lead's colour picks the colour's hit scripts. The Pluck fails while three Pikmin are alive
(`sm4sh.pikmin.pluck-rule`). The smashes', aerials' and grab's boxes are the first Pikmin's recorded tables (`sm4sh_pikmin_art_box`);
the Pikmin's sounds and effects are their colour folders' scripts. Their scenarios need no trace: `tests/sm4sh/smoke/` (ctest
`sm4sh_smoke`).

Entrance weapons (claim `sm4sh.entry.weapons`): the match start's pipe, Arwing, parasol ... are weapons with `prop == 2`
(`sm4sh_match.c` `kEntryArticles`). GameModule.entry makes one per entrance (`sm4sh_weapon_entry`); it stands at the fighter's place and
facing, copies the fighter's entrance frame and plays EntryL / EntryR (the single `Entry` of a pipe or a ball) through the ordinary
weapon draw; it goes when the fighter's ENTRY ends. Live play only: the trace harness has its own entrance. Check an entrance with
`probes/cemu/run_probe.py` under `CEMU_DRAWLOG_DIR` / `_TRIGGER` / `_FRAMES` / `_STEP` / `_NODRAWS=1` (TV frames as `frame_<k>.ppm`,
about 6 MB each).

## Weapons' sounds and effects

A weapon's `script/animcmd/weapon/<w>/sound.bin` is read with its `game.bin` (`sm4sh_match.c weapon_sounds`, `Sm4shWeaponDef.sound`, one
script per motion hash) and runs on the weapon's sound thread (`SM4SH_SOUND_THREAD`, `sm4sh_weapon.c wsound_*`) on its motion clock; it
only emits, through the fighter's sound path (`sm4sh_sound.c`). The weapon's `effect.bin` is derived by `sm4sh_vfx_derive` from its motion
and frame; effects end with their weapon and Terminate_Graphic_Effect applies to weapons. A simple weapon (no MSC) plays its flight
motion's scripts from motion 0 (`Sm4shWeaponDef.fly`). Census: `tools/sm4/s4wpncensus.py [--sweep]` (the `sm4shsim_fx` build, `--fx-out`;
`SM4SH_WCAT=sound|effect`; `sm4shtool IMG wscripts FIGHTER WEAPON` lists a category's scripts), WAV renders `tools/sm4/s4wpnwav.py`;
per-weapon table in research/sm4sh/weapon_fx_census.md. Claims `sm4sh.weapon.sound-thread`, `.sound-op`, `.fly-motion`, `.effect-end`;
divergence `sm4sh.weapon.fx-partial`.

## Reference by area

What each hand-built part does and where it lives. Claims are in `research/sm4sh/claims.toml`.

**Own status families.** Mega Man's jab, forward tilt and neutral air are not the common statuses: his mscsb replaces common statuses
0x25 / 0x28 / 0x34 and runs its own family 0x159 .. 0x160 (`sm4sh.rockman.normals`) as a second kind of own status next to the specials
(`Sm4shChar.msc_own_lo / _hi / _air`, `sm4sh_msc_own()`, `sm4sh_msc_own_status()`). The transition terms start enabled in a normal's
status (`sm4sh_msc_terms_default`); the shot's motions have fixed end frames (`Sm4shMotionDef.end_fixed`). Diff natives with
`tools/sm4/smdiff --native`. His Metal Blade and the Link/Peach bombs are items of the item module (small C paths in `sm4sh_weapon.c`,
`sm4sh_art_*.c`); the Leaf Shield is a ported article with an animation alias table (`kArtAnimAlias`).

**Miis.** Playable in Smash 4 and Ultimate. Heads are ours (`engine/render/miihead.[ch]`): blank by default, `SM_MII_HEAD=bag` or `=smiley`;
the game's own guest heads cut from the Mii trophies are worn otherwise (`sm4sh_model.c mii_trophy_head`, `sm4sh.mii.trophy-head`). A
Mii's MSC registers each special slot's status lines per variant through its global callback G22 (`sm4sh_msc.c mii_bind`); a variant's
parameters are its own row of the special's vl group (`mw.variant`), and a group's rows can be shorter than an even split
(`sm4sh_tune.c kVlStride`, `sm4sh.mii.vl-stride`). `loadout PORT DIGITS` in a `sm4shsim` or `run_probe` script selects a variant
(ADDRESSES.md "Custom specials", `sm4sh.mii.custom-set`); `fighters miifighter fox` records the default loadout headlessly
(`tests/sm4sh/mii_*`). Their game scripts run a frame ahead of the motion (`sm4sh_game.c change_motion`, `sm4sh.mii.script-lead`).

**Armour.** `Set_Armor(state, threshold)` is the one command: every use is `(1, 0)` on or `(0, 0)` off (`sm4shtool IMG grep Set_Armor`;
`sm4sh.armor.census`). `sm4sh_game.c script_flow` sets `Sm4shExt.armor`.

**Ported articles by fighter.** Robin's Thunder, Elwind and Arcfire (`S4ART_THUNDER`, `S4ART_ELWIND`, `S4ART_GIGAFIRE`; Arcthunder,
Thoron and Nosferatu in `sm4sh.reflet.*`); PK Thunder, PK Flash / Freeze, Wario's bike and Samus's Super Missile (`sm4sh_art_vet.c`: their MSC only
counts a life, the flight is the game's code); Villager's Lloid Rocket, seed and sprout and Pocket (`sm4sh_weapon.c art_rocket_*`,
`sm4sh_pocket_*`, `sm4sh_msc_sys_s4v.c`); Link's arrow and Gale Boomerang (MSC articles) and bomb (an item); Samus's homing Missile,
Morph Ball Bomb and Charge Shot (`sm4sh_art_samus.c`); Peach's Parasol, float, turnip, crown and hair (`sm4sh_msc_sys_s4m.c`,
`sm4sh_art_peach.c`, `sm4sh.peach.parasol-*`); Pikachu's Thunder cloud and bolts (`sm4sh_art_pika.c`); Pac-Man's Power Pellet, which writes
its path into Pac-Man's own status floats through its 0x3EB / 0x3ED natives (`sm4sh_art_dhj.c esa_*`); Dedede's Gordo, star, Mewtwo's
bindball, Greninja's water, Zelda's Phantom, Villager's flowerpot, Yoshi's egg. Palutena's Warp, Bowser Jr.'s Abandon Ship, Villager's
Balloon Trip, Rosalina's Gravitational Pull and Wii Fit Trainer's Deep Breathing run from MSC with the game code's rules in
`sm4sh_msc_sys_s4x.c`. Sonic's are in `sm4sh_msc_sys_s4s.c`.

**Common mechanics** (each a C file with claims of the same name; the game's transitions live in the common MSC library of every
fighter's file, so decompile the status's main before guessing):
- Shield options, perfect shield, shield break, hitstun cancel, tech rolls: the common statuses; footstool `sm4sh_tread.c`
  (`sm4sh.tread.*`; the stepper's place is the other's joint 26); ledge catch behind the fighter within vl group 6 row 1's width
  (`sm4sh.cliff.catch-back`), CliffCatchMove ends when the ground shape's top reaches the ledge (`sm4sh_cliff.c catch_move_reached`,
  `sm4sh.cliff.catch-move`).
- Wall jump and cling, the tumble's bounce off walls and ceilings (DamageFlyReflectLR / U 0x49 / 0x4A, D 0x4B) and the wall/ceiling
  techs (PassiveWall, PassiveWallJump, PassiveCeil 0x66..0x68): `sm4sh_wall.c` (`sm4sh.wall.*`).
- Trips (`sm4sh_damage.c slip_damage`, Slip* statuses, `sm4sh.damage.slip`: a Damage reaction from a box with a trip rate draws 0.07 + the
  rate), the floor's bounce and tech, the crawl and crumple.
- TurnRun / TurnRunBrake and the pivot grab (`sm4sh_status.c turn_run_*`, `sm4sh.run.turn-run`); a hit launches by its box's
  FacingRestrict (`sm4sh.hit.lr-check`: Special_Hitbox argument 34); the game scripts' `Float_Compare(0, m, v)` is the facing
  (`sm4sh_acmd_cond.c eval_test`, `sm4sh.acmd.cond-facing`); sound scripts' tests read state through `sm4sh_acmd_peek`.
- ACMD `Add_Momentum` adds to the energies the status has on: x into the stop energy (or the control energy when it is off), y into
  gravity (or the stop energy on the ground) (`sm4sh_kinetic.c sm4sh_energy_add_momentum`, `sm4sh.acmd.add-momentum`). Kinetic type 0x11 is
  the root motion alone for every fighter (`sm4sh.kinetic.motion-air`). A motion moves its fighter by TransN only when the executable's motion
  table marks it to (`sm4sh.kinetic.motion-move-flag`): Jigglypuff's and Wii Fit Trainer's back throws keep the root in the pose and stay put. The probe's `x.sm4sh.energy_enabled` mask shows which energies a
  status has on.
- ACMD `Body_Collision` / `Set_Bone_Intangibility` / `Undo_Bone_Collision` (`sm4sh_hit.c sm4sh_body_script`, `sm4sh.acmd.body-collision`);
  Witch Time and the Monado Arts.
- A held stick's previous tick (ControlModule 0x0F 2 / 3) must be bound: unbound it answers 0 and every flick test fires on a held stick.
- Fighter meters (`sm4sh_meters.c`, `sm4sh.meter.*`): Lucario's aura, Little Mac's power meter, Cloud's Limit live in the game's code, not
  the MSC; the scripts only read instance float 0x2F (KO Uppercut at >= 100) and flag 0x78 (Limit forms). The sim keeps the float in
  `Sm4shExt.meter`.
- Tethers (`sm4sh_tether.c`): the tether articles' native rope physics are played by the sim for Link's clawshot, Toon Link's hookshot,
  Samus's beam, Zero Suit Samus's whip and Lucas's snake; recordings `tests/sm4sh/tether_<fighter>_{grab,miss,dash,pivot,air_high,air_level}`.
- Command grabs: a special's grab box names the caught fighter's status (Grab_Collision2's seventh word); Flying Slam and Chomp hold
  the caught fighter in ThrowN's orientation (`CaptureRule.link`; `Sm4shExt.link_rot` / `link_off`, applied by `sm4sh_pose_root`); the
  inhale's outcomes (copy, spit) and Egg Lay are in the same module. Kirby's and Dedede's inhales are scenarios `sp_kirby_n_*`, `sp_dedede_n_*`.
- Match end: the Cemu probe sets up stock matches with `stocks N` (ADDRESSES.md "Stock matches"; each player's own stock count is its
  player record's `+5`).

**The item module** (`sm4sh_item.c` / `.h`; claims and divergences `sm4sh.item.*`; recordings `tests/sm4sh/item_*.txt`, some run in the
suite and some are recorded specifications). The match's items are weapon entities with `Sm4shWeaponExt.mitem` set: no MSC and no owner's
weapon table. Items are drawn by `models.c sm4sh_draw_item` from `item/<category>/<name>/model/body/c00` (`sm4sh_item_model_cat`); the
Ray Gun fires through ItemShoot 0x98 (the shoot statuses 0x98 .. 0xA2 run from the fighter's MSC; `sm4sh.item.shoot*`).

**FX-sweep findings.** The sweep's game traces (`$SM_CACHE_DIR/fxsweep/sm4sh/runs/<fighter>/<move>.{txt,jsonl.gz}`) are ordinary
recordings: `sm4shsim --inputs` the `.txt` against the gunzipped trace, and a run that shows a sim fault becomes a suite scenario by
copying both into `tests/sm4sh/`. See [fx-sweep.md](fx-sweep.md).

**Playtest-derived fixes** worth knowing as rules: Roy's Double-Edge Dance's first slash on the floor is kinetic type 0x32 (root motion
alone, probe mask 241), so it must not keep the dash's control energy; Luigi's Green Missile and Diddy's Rocketbarrel flights need their
UNIQ energies from the game's code; Pikachu's Thunder strikes its owner into 0x15D when a bolt reaches him (`sm4sh.pikachu.thunder-bolt`);
Robin's thrown tomes and Peach's rare pulls follow the game's item code (`sm4sh.*` claims).
