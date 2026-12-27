# Melee: porting by hand

*Part of [docs/PORTING.md](../PORTING.md). Target: NTSC 1.02 (GALE01 rev 2). Spec: the 100%-matched
decomp of Melee (doldecomp). Maturity: **mature**. Specials hand-ported and traced against Dolphin: Fox,
Falco, Marth, Roy, Captain Falcon, Ganondorf, Jigglypuff, Pikachu, Pichu, Peach, Mario, Dr. Mario, Luigi,
Samus (her grapple is not simulated), Bowser, Donkey Kong (with the bury and the cargo hold), Zelda,
Sheik, Ness (with the bat), Link and Young Link (with the Hookshot), the Ice Climbers, Yoshi, Mewtwo,
Mr. Game & Watch and Kirby's copy abilities. The status of each fighter is `specials` in
`data/fighters.toml`; anything not "verified" runs approximate template rows.*

## Where things are

| | Path |
|---|---|
| Fighter code (the spec) | the decomp's `src/melee/ft/kinds/ft<Name>/` (note `kinds`; Marth is `ftMars`, Sheik `ftSeak`, Roy `ftEmblem`): `ft<x>specialn.c` …, `ft<x>.c` (`ft<Xx>_Init_MotionStateTable`, OnLoad), `forward.h` (`ft<Xx>_MS_*` states, `ft<Xx>_SM_*` submotions), `types.h` (`*_DatAttrs`, MotionVars) |
| Common states | `src/melee/ft/kinds/ftCommon/` (`ftCo_SM_Count` = 295: a fighter's own actions start there) |
| Items / articles | `src/melee/it/kinds/` (`itfoxlaser.c`, …) |
| Stage logic | `src/melee/gr/gr*.c`, `src/melee/mp/` |
| Fighter data | `Pl<Xx>.dat` root `ftData<Name>`: `x0` common attributes (`ftCo_DatAttrs`), `x4` special attributes, `x48_items` articles; animations `Pl<Xx>AJ.dat` |
| Our module | `engine/games/melee/`: `melee_specials.[ch]` (the `MeleeSpecials` row type, `melee_specials_for(kind)`, the special gates), `melee_ft_<x>.c` (one hand port per fighter or family: fox (+Falco), marth (+Roy), captain (+Ganondorf), peach, purin, sheik, zelda, tele (Farore's Wind / Vanish / Teleport), mario (+Dr. Mario, Luigi), donkey (`melee_bury.c` is the buried status), pikachu (+Pichu), ness, koopa, link + hookshot, popo (both climbers), yoshi, mewtwo, gamewatch, kirby (`melee_ft_kirby*.c`, with one `kb_*` check per donor file)), `melee_ft_tmpl*.c` (template rows), `melee_item.[ch]` (items on `sm_article`), `melee_itemhit.c` (items taking hits), `melee_helditem.c` (held items and catching a thrown one), `melee_script.c` (subaction scripts), `melee_stage.c` + `melee_ground.c` (collision and moving parts), `melee_dat.c`, `melee_iso.c` |
| Generated | `gen/melee_data.h` (`tools/melee_gen.py`, clang `--target=ppc32-none-eabi` over the decomp headers), `gen/melee_efx_table.h`, `gen/melee_ms_flags.h`; probe layout `probes/dolphin/melee_layout.h` (`melee_layout.py`) |
| Tools | `meleetool ISO (info \| common \| fighter FILE ROOT \| roots FILE \| actions FILE ROOT \| script FILE ROOT ACTION [FRAMES] \| scripts \| items FILE ROOT N \| clip … \| parts KIND)`, `meleesim`, `meleeimport`, `meleemodeltool`, `tools/melee_stage_dat.py`, `tools/melee_suite.py` |
| Research | `research/melee/claims.toml`, `divergences.toml` |

## A. Port a special

**1. List it.**
```sh
tools/dev/smdev.py moves melee fox       # or marth, sheik (fighters.toml ids)
```
Each row is: msid (the motion state, `ftFx_MS_*`), its name, the action (subaction index in `PlFx.dat`),
the subaction script's address, and the anim / IASA / phys / coll procs.

**2. Read the spec.**
```sh
tools/dev/smdev.py script melee fox SpecialNLoop --engine   # the commands, then the core-VM timeline frame by frame; + our lines
tools/dev/smdev.py ref melee it_8029C504                    # a decomp function + our citations
```
The timeline is what our VM will do (`frame 1` is the entry frame, which shows anim frame 0), so it
doubles as a check of `melee_script.c`.

**3. Parameters.**
```sh
tools/dev/smdev.py params melee fox     # every ftCo_DatAttrs field and, where generated, ftFox_DatAttrs
tools/dev/smdev.py extract melee PlFx.dat --hex 64
```
`params` reads the archive itself and names fields through `gen/melee_data.h`. A fighter without
generated special attributes shows a raw hexdump; add its `*_DatAttrs` type to `FIGHTER_TYPES` in
`tools/melee_gen.py` and regenerate to get accessors.

**4. Write it.** The fighter fills one `MeleeSpecials` row (`melee_specials.h`):
- 8 entry hooks (`special_n/s/hi/lw`, `special_air_*`; ref `ftData_SpecialN` …);
- `states[]`, its own motion states (msid `MS_COUNT+i`; ref `ft<Xx>_Init_MotionStateTable`), each
  `S(MS, "Name", SM, MOVE, anim, iasa/input, phys, coll)`;
- optional hooks `state_override`, `state_lookup` (states in several files), `on_spawn`, `jump_aerial`,
  `callback(id)`, `on_motion`, `script_op`, `on_landing`, `on_death`, `on_ko`, `per_frame`, `on_wait`,
  `on_item_held`, `air_gate`, `virtual_joint`;
- `items[]`, its articles (ref `ft<Xx>_Init_OnLoad`'s `it_8026B3F8` on `ftData.x48_items[i]`, in that
  order), each a `MeleeItemDef` (anim/phys/coll callbacks and the ItemLogicTable outcomes: reflected,
  clanked, …). Mark presentation-only items `cosmetic`; they still take an item serial so later ids match.

Register: add a `case` to `melee_specials_for` (`melee_specials.c`), export `kMeleeSpecials<X>`, add the
fighter's DatAttrs/FighterVars/MotionVars types to `tools/melee_gen.py`, then regenerate
`gen/melee_data.h` (into a scratch file first, diff, then over the real file). Per-fighter state lives in
`Entity.sm.inst` (`MV_F`/`MV_I` motion vars). The first 16 bytes of `sm.inst` are the death states' timer
(`MV_DEAD_TIMER`): a fighter's own variables must not start there.

**5-7. Scenario, trace, regression.**
```sh
tools/dev/smdev.py trace melee specials_fox_laser        # Dolphin nogui; byte-for-byte vs the sim
tools/dev/smdev.py sim melee specials_fox_laser --feed hits
tools/suite.sh -j 8 -b build -o OUTDIR melee             # run before and after a change, then cmp the folders
```
The suite runs every melee scenario free and (except movement) with `--feed hits`. Traces are looked up
in the main checkout's `build-sim/melee/{.,hits,specials,ledge,camera,stage,multibody,projectiles}/`
and live there, never in the repo. `tools/melee_suite.py` is an older Melee-only runner. A scenario
sometimes needs an extra hop just to make the game's rolls land where the test wants them. Scenarios
for a move should cover: the move free, in the air, on a floor or wall, hitting, being hit, shielded and
reflected where those apply.

**8.** Update `data/fighters.toml` (`specials = "verified"` once every special's scenarios pass) and the
divergence `melee.specials.approximate`. The ctest `melee_specials` smoke-tests the template fighters
on Final Destination.

### Worked examples: what past ports found

These are the rules that fell out of the traces. Check them first when a new port misbehaves.

- **RNG is fed per call site.** Needles, Judgement, Fire Breath, Kongo's rolls: the trace's RNG oracle is
  keyed by the calling function's name, so a function that draws needs its own `kRngSites` entry (and a
  copied move needs one for the copier's function). Mario's Green Missile misfire is `rng.misfire`, Dr.
  Mario's pill colour `rng.vitamin`.
- **Items on the core's resolver.** Fireballs, the pill and similar collide through `melee_item_collide_air`
  (the item's ECB from ItemAttr.x40's box times its scale, turned by the model's spin angle), thrown
  fighters' release points through `mpColl_800471F8`, held ones' through `ftCo_800DC920`, and
  `melee_item_collide_ground` (core `env_ground`) gives the ice's slide. A new item has no floor line.
  `Item_TickLifetime` tests before it decrements. A hit test uses `Item.scl`, not the root joint's scale.
- **Flames share victim records** (`MeleeItem.ignore_id`, `item_record_shared`): a stream of flames hits
  a fighter once together and again after the hitbox's rehit.
- **Ground-element hits bury** (`melee_bury.c`: Bury, BuryWait, BuryJump; the mash and timer are the
  common grab timer's). The Hand Slap's floor hitboxes are world-positioned (`Hitbox.bone` -1).
- **The cargo hold** is the carrier's states in `melee_ft_donkey.c` and the carried fighter's
  (Shouldered*, ThrownFF..FLw, the mutual escape hits) in `melee_catch.c`. A dying holder lets the other go;
  a Melee fighter lands when its ECB bottom reaches the standing height (`EnvRules.land_at_offset`).
- **Catching a thrown item** (`melee_helditem.c`): on the ground the attack gates pick an item up (jab,
  tilts S3 / Lw3, the rapid jab; state `ftCo_MS_LightGet` 92; Z is the grab and picks nothing up). In the
  air Z takes an item in reach at once, and with nothing in reach is an aerial. The reach is `ftData.x40`'s
  box grown by the item's grab range, which the game rescales whenever the item's scale is set. A kind
  joins by giving its `MeleeItemDef` both `picked_up` and `thrown` logic. Item release sounds are
  ItemAttr.x70 (throw) and x74 (drop).
- **Throws and grabs.** A throw's release puts the thrown fighter down with the plain air collision; the
  grab's timeout looks for the floor under the point first (`snap_to_floor`).
- **Parts are indexed by joint.** `Fighter.parts` is indexed by joint, not by part: where the decomp
  indexes `parts[]` directly, use raw joints (claim `melee.ness.parts-by-joint`). Kirby's code passes raw
  `FtPart` numbers as joints where the donors use `ftParts_GetBoneIndex`.
- **Articles are indexed in `ftData.x48_items` order** (`MeleeChar.articles` holds 12).
- **Scripted pieces:** a motion change with `Ft_MF_UpdateCmd` no longer sets the script's `cmd_vars`.
- Use the game's polynomial sine (`lbvector_sin`), never libm's.

## B. Port a stage

```sh
tools/dev/smdev.py stage melee --list       # last battle story oldpupupu izumi pstadium kongo pura corneria garden
tools/dev/smdev.py stage melee battlefield  # the engine's Stage: lines, ledges (0x200), spawns, blast, camera + PNG
tools/dev/smdev.py extract melee --ls GrNBa
tools/dev/smdev.py extract melee GrNBa.dat --hex 32
python3 tools/melee_stage_dat.py GrNBa.dat coll     # research reader: MapCollData, joints, ranges
```
- The importer reads `coll_data` (MapCollData; ref `mplib.c:mpLibLoad`) and keeps the game's line
  ids. Blast zone and camera come from the general points 0x94-0x98 in `map_head`
  (`Ground_801C39C0`, `Ground_801C3BB4`).
- Moving parts are sim state in `melee_ground.c`: Fountain, Randall, Stadium's forms, Kongo, Poke
  Floats, Corneria's Great Fox, Jungle Japes' Klaptrap and river. Collision joints carry scale and rotation
  (`StageObject.lin`). A stage's own hitbox is a Yaku item (`melee_item_stage_spawn`, scripts from the file's
  `ALDYakuAll`); its sounds `melee_sfx_stage`; a wind on the fighters `melee_ground_wind`; a moved world
  frame (Corneria's root at y 250) is the object offsets plus `melee_ground_range_offset` for the points
  (research/melee/stages.md).
- Grounded floors are found from the previous ECB's middle (`mpColl_8004A908_Floor`).
- Camera parameters: `engine/render/melee_camera.c` (grGroundParam); camera scenarios (`camera_*`) are
  checked by `build/meleecam`. Lights and fog: `melee_stagegfx.c`. Music: `melee_audio.c`
  `load_stage_music` and `data/picks.toml [melee.stage_tracks]`.
- Register: `kStages` in `melee_stage.c` (name -> Gr file), `kMeleeStages` in
  `engine/frontend/assetcache.c`, the stage's logic in `melee_ground.c`, its gfx in `melee_stagegfx.c`.
- Scenarios: `tests/melee/stage_*.txt` (e.g. `stage_kongo_{bridge,float,log}`, `stage_pura_ride`). Known
  gap: Kongo's barrel cannon.

## C. Fix a bug

```sh
tools/dev/smdev.py sim melee NAME --max 2      # first differing tick and field
tools/dev/smdev.py trace melee fox --play --p2 marth --stage battlefield   # the real game, headless, a screenshot
```
The probe (`probes/dolphin/melee_probe.c`, Dolphin `probes` branch: `ProbeHost.cpp`, HLE start hooks)
hooks `runGameMode` (forced to the debug VS mode), `gm_801A4BD4` (writes the StartData),
`HSD_PadRenewMasterStatus` (the tick boundary and pad injection), `Fighter_ChangeMotionState`,
`HSD_Rand*`, the hit-collision functions and `GXCopyDisp`. It reads the fighter fields `FT_*` in
`melee_layout.h` (e.g. `FT_MOTION_ID 0x10`, `FT_SIZE 0x23EC`). To trace a new field, add it to
`melee_layout.py` and regenerate. `run_probe.py` starts Dolphin with a fresh private user folder:
single core, no speed limit, Null video, no audio, fixed RTC, no memory cards. Probe paths must not
contain spaces; `--cpu-core 5` (cached interpreter) rules out the JIT. A stale `libdprobe.so` is
rejected with "ABI mismatch": `smdev trace` builds a fresh one.

Debugging pattern: run the scenario free and with `--feed hits`, then tracediff the two outputs against
each other (`smdev sim melee NAME` and `smdev sim melee NAME --feed hits` write `NAME.jsonl` and
`NAME.fed.jsonl`; then `python3 tools/tracediff.py --game melee A.jsonl B.jsonl`). The first tick where
they part is where our hit detection disagrees with the game's. Also run rollback-fuzz and
`--snapshot-test`, and compare suite results against the baseline, not zero.

Gotchas: the 1% position tolerance can hide a real gap; a fed trace must name
an item attacker by its id in the hit feed; the per-site RNG feed needs distinct sites when two functions
draw in the same tick.

## D. Mod fighters

ACE's (m-ex) new fighters are built by `melee_match_add_char_spec` through `melee_modfighter.c` and offered
once the session's sweep passes them (FRONTEND §3.15). Charizard and Blastoise do not pass (no throw or
catch, ledge). `smlibrary sweep ace ace:ID` traces one; `xgamesim --library FILE --p mod:ace:wario` runs
one under the harness's rollback checks.

## Gaps

Approximate templates remain for parts of some casts' specials (Kirby's Ness and Sheik hats are done;
his item inhale is not possible in versus), Samus's grapple, the Kongo barrel cannon, Corneria's far
Arwings' aimed lasers, G&W's normal-attack articles, hair physics on a few fighters, and the special
attributes of fighters without generated `*_DatAttrs` accessors. See `research/melee/divergences.toml`.

## Presentation notes

- **Ground shadow:** the game's lbShadow, the fighters' silhouettes projected from the fighters' shadow
  light onto the materials `map_head` lists (claim `melee.shadow.lbshadow`; `models.c` shadow_pass /
  shadow_view).
- **Script GFX 0x446 / 0x448 / 0x4E1** are placed at joint + raw offset (`MptGen.srt_off`); their
  generators keep the command list's genlife (1). A negative FObj startframe delays the track (dynamic
  particle keys too).
- **Generators die with their entity** (`melee_vfx.c`, `mpt_ent_destroy`): a generator on an entity's
  joint remembers it; `GFX_KILL`, a motion change (flagged effects) and the entity's removal end it the
  way `efLib_DestroyAll` does (the particles live on).
- **Item effects** come from the item's code and model animations: the pick-up / catch sound is
  ItemAttr.x6C (`melee_sfx_item_play`), an item animation can carry particle keys (`item_particles`),
  items with billboard joints face the eye (`hsd_billboard`), particle CI textures read the palette
  format's low byte, a hidden (`MIT_HIDDEN`) item draws no model.
- **Hair, capes and tails** (`melee_hair.c`, render only; `SM_NO_HAIR=1` shows the sim's pose): the sim's
  bone dynamics (`melee_dyn.c`) hold 32 links and leave first-link motions animation-driven, so the
  renderer re-runs the same chain step (`melee_dyn_chain`) on a pose copy once per sim tick for the
  fighters whose model needs it (`MeleeFighterModel.hair`, from ftData.x2C). Cape / Super Sheet are drawn
  from the fighter (`melee_cape_view`, `melee_draw_capes`); the item stays a cosmetic serial in the sim.
- **Joint visibility** from animation tracks (`MeleeClipInfo.want_vis`, `melee_vis_*`: DK's teeth).
- **Comparing effects with Dolphin frame by frame:** `probes/dolphin/run_probe.py --iso ISO --inputs
  SCENARIO --out T.jsonl --ticks N --frames A-B,C-D --frames-out DIR` (headless, one PNG per tick),
  `build/meleefxshot --frames SPEC --frames-out DIR2 -- --iso ISO --inputs SCENARIO --trace T.jsonl`
  (ours, same ticks; `MFX_WARM=1` draws every tick as the app does), then `tools/fxcompare.py --dolphin
  DIR --ours DIR2 --out OUT --ticks ... --crop x0,y0,x1,y1 --strip N --sheet SHEET.png` (needs Pillow
  and numpy). Dolphin's effects advance one step per tick, so a one-tick flash is real. A headless
  screenshot of a scripted moment: `SM_DEMO_SCRIPT=FILE smashengine --quick --fighter peach ...
  --screenshot out.png --ticks N` plays a scenario's input lines (ticks from GO; a C-stick pair may
  follow the main stick); always pass your own `--library FILE`.
- **Camera quakes** (`melee_quake.[ch]`, `melee_vfx.c` `quake_*`): the stage file's `quake_model_set`
  (`MELEE_WORD_QUAKE`) is sampled per frame; requests are `MELEE_EV_QUAKE` from the sim's
  `Camera_RequestQuake` sites (the KO, the floor bounce, a level-3 airborne launch, wall hits, Bowser's
  Fire Breath, Pikachu's Thunder landing, PK Flash's and Din's Fire's explosions) and the script effect
  ids 0x513..0x515. `tools/quakecheck --scenario NAME [--feed-hits]` compares the translation with the trace.
- **Smash charge:** `melee_smash_charge_*` send colour animation 0x77 and sound 0x7B (scenario
  `specials_smash_charge`). Link's Spin Attack trail is effect 1211 / 1212 at the move's start.
- Effects are a presentation layer: a scenario run is unchanged by them.

## Fighter notes

Facts a porter needs per fighter, beyond the rules above.

- **Zelda and Sheik.** Farore's Wind, Vanish and Mewtwo's Teleport are one move written three times
  (`melee_ft_tele.c`, `MELEE_TELE_STATES`; attributes 0x10 apart): 20 frames of travel at `x44 * stick +
  x48`, then a slowing helpless fall; the departure leaves a damaging fire burst for Zelda.
  `MeleeExt.invisible` (cleared by a motion change) hides the model. Din's Fire steers by the stick's Y,
  grows for 60 frames and bursts on contact; `MeleeItem.model_scale` is the draw scale (the hit test keeps
  ItemAttr.scale). The Chain (`melee_ft_sheik_chain.c`): 20 links in `MeleeItem.vars_ext`, point collision
  per link, four hitboxes riding links 0, n/3, 2n/3, n-1 (`MeleeHit.hb_world`, trace bone -1). Needle
  Storm's charge cancels on `HSD_PAD_LR` (the combined L/R bit from an analog trigger).
- **Ness.** The flash orb and explosion end with their model's animation (`melee_item_anim_finished`);
  PK Fire's bolt ends on any floor or wall without a pillar, and the pillar's animated JObj scale moves
  its hitboxes' offsets but not their sizes (`MeleeItem.jscale`); PK Thunder's head keeps a 13-position
  history (`MeleeItem.vars2`) read by its six trail pieces; the bat is a held item on joint 42 whose
  reflector is the fighter's. Hitting Ness with his own head needs a stick loop.
- **Link and Young Link** share `melee_ft_link.c` and `melee_ft_hookshot.c` (Young Link has his own
  `ftLk_DatAttrs` via `melee_special_attr` and article kinds). Items, in `ftData.x48_items` order: bomb,
  boomerang, hookshot, arrow, bow. The boomerang's animation rate comes from the owner's attributes
  (`MeleeItem.frame_rate`, `desc_override`); the bomb hurts its owner (`MIT_HITS_OWNER`). The Hookshot
  chain is `HookV` in the item's `vars_ext` (24 links), driven from the fighter's accessory (not in
  hitlag); the grab and Z-air hitboxes sit on `virtual_joint` 139, the chain's tip, a joint past the
  skeleton. Hooks added for him: `on_wait`, `on_item_held` (the back shield), `catch_anim`, `catch_pull`,
  `accessory2`, `air_gate`. Not simulated: arrow stuck in a shield, the bomb sliding off an edge, taunts.
- **Ice Climbers.** Popo and Nana run the same code on the same states (`ftPp_MS_*` 341..366), each
  reading its own kind's attributes; Nana uses Popo's articles. `melee_cpu.c` is the game's generic CPU
  AI as Nana reaches it: it runs every frame, only its pad is replaced by Popo's input queue
  (`MeleeFollow`), its random draws are served by call site. The Squall Hammer pairs Nana at its start
  and both freeze together in hitlag (`MeleeHit.hitlag_partner`). Belay's rope is a cosmetic item
  (kind 113). The probe logs a second fighter's CPU as `x.melee.cpu`.
- **Yoshi.** The egg shield and egg roll live in `melee_guard.c` and `melee_ft_yoshi_roll.c` (his states
  341..345: GuardOn disables the body's hurtboxes). His `ftData.x20` has no shield-pose table (x0 NULL).
  The laid egg is `melee_ft_yoshi_lay.c` (also the fighter in the egg, common states 276 and 277); the
  egg's hurtbox is `melee_hurt_init`, its damage scale `MeleeHit.dmg_scale`, and the double jump's armor
  `MeleeHit.armor1`. Every egg break is effect 0x4CF (`egg_shards`). Not done: the egg shell's material
  animation, eating an item.
- **Mewtwo.** Shadow Ball's item has 18 states (`MeleeItemDef.descs`); its hitbox is on the grandchild
  joint the wobble moves (`MeleeItem.bone2`), and the wobble's two draws per bend are consumed even
  though the sound is not played. Confusion's catch uses `melee_capturemewtwo_state_def`; Disable stuns
  by element-12: DamageBind on the ground (state 300), DamageFall in the air.
- **Mr. Game & Watch** is flat: the root joint's x scale is `ftGameWatchAttributes.x0`, and a hitbox's
  hurtbox test puts the capsule ends on his z. Judgement's number is `HSD_Randi(7)` over nine weights
  with numbers already used excluded; its ice freeze is the common DamageIce status (`melee_ice.c`).
  Oil Panic uses `melee_absorb_create` / `on_absorb`; Fire Rescue is airborne from the press.
- **Kirby's copy abilities.** The attribute block is the donor's layout at an offset in `ftKb_DatAttrs`
  (`specialn_<xx>_*`), and his motion ids are the donor's in the same order, so one `kb_*` check serves
  each donor. Per-hat variables are one union, `KbCopyVars` in `MeleeExt.kind_vars`, cleared when a hat is
  taken or lost. His dash attack is his own (`ftkirbyattackdash.c`: it runs off a ledge into
  AttackDashAir). No item is inhaled in versus (the grab pass takes only items with `Item.xDD0_flag.b4`,
  set only by Adventure enemies).
- **Bowser and Samus.** The Whirling Fortress shows model 0 variant 1 (shell only) while the shell
  hurtboxes are intangible. `MeleeSpecials.per_frame` is `ftData_UnkMotionStates3` (Bowser's fuel).
  Peach's parasol is not an entity (`melee_peach_parasol`, drawn by `melee_draw_parasol`).

## Item despawn

An article that ends plays its effect and sound: `melee_item_destroy_t(w, it, destroy_type)`
(`melee_item.c`; ref `item.c:ItemSwitch`) reads `ItemAttr.destroy_gfx / destroy_sfx` (timeout) or the
break pair (collision, hit) and emits a world-placed `MELEE_EV_GFX` and an item sound. It is draw-only,
except that `MIT_QUIET` (xDCF.b2: explosions, the stuck arrow) is a bit in `MeleeItem.flags`, which the
state hash sees. Plain `melee_item_destroy` is destroy_type 4 (nothing: fighters' own calls). Check:
`meleesim --fx-out F`, a Dolphin trace (its `.probe.log` has the game's `fx` requests) and
`tools/melee_fxdiff.py LOG F` (ids 1057 and 567 are the despawn ones); scenarios
`items_despawn_{turnip,arrow,bomb,pill,pkfire}`. `meleetool ISO items FILE ROOT N` prints each article's
destroy / break gfx and sfx.
