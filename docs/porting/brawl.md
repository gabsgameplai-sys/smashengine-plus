# Brawl: porting by hand

**Start with [brawl-facts.md](brawl-facts.md)**: trace layout and `tools/tracetl.py`, the tick order, PSA variables, kinetic types, which tool answers what.

*Part of [docs/PORTING.md](../PORTING.md). Target: NTSC-U rev 2 (RSBE01). Spec: **no usable decomp**
(doldecomp/brawl is about 1% done). The move scripts (PSA) and parameters come from the game data. The
C++ status code (`ft<Name>StatusUniqProcess*`) is read from the disassembly of a RAM dump, named through a community
function map (`$BRAWL_MAP`). Maturity: **solid where traced**. A fighter with a `brawl_ft_<name>.c` has its specials
hand-ported against Dolphin traces (`tests/brawl/proj_*`, `sp_*`, `hits_*`, `land_*`); the rest use the approximate
template (`brawl_special.c`, divergence `brawl.specials.approx`). Known failures are listed in PORTING §9.*

## Where things are

| | Path |
|---|---|
| Move scripts and params (the data) | `fighter/<name>/Fit<Name>.pac` child 0 (the moveset "Sakurai archive"): attributes, actions (entry/exit PSA), subactions (main/gfx/sfx/other threads); `Fighter.pac` (dataCommon, IC-Basic) |
| Status code (the logic) | sora_melee.rel (module 27: every vanilla fighter's `ft<Name>StatusUniqProcess*` and `wn<Name>*`) and the fighter's `ft_<name>.rel` (its builder and some overrides, unnamed) in RAM; names and addresses in the function map (`$BRAWL_MAP`); read with `tools/brawl_lift.py` (pseudo-C) and `tools/brawl_disasm.py` (instructions) |
| Community references (tier 4) | BrawlCrate, PSAC, brawllib_rs, BrawlRE (`$BRAWL_REFS`), compiled by `tools/brawl_gen.py` into `gen/brawl_data.h` (attribute names, the PSA event dictionary, requirement names, IC labels) |
| Our module | `engine/games/brawl/`: `brawl_moveset.c` + `brawl_fighter.c` (moveset and its tables), `brawl_script.c` (PSA to core IR), `brawl_psa.c` (the PSA runtime: requirements, IC-Basic, LA/RA/IC variables, interrupts), `brawl_status.c` (status table, uniq processes, kinetic energies), `brawl_article.c` (articles on `sm_article`; `kArtFighters[]` with their constants) and `brawl_art_<name>.c`, `brawl_uniq.h/.c` (one `BrawlUniq` per ported fighter) and `brawl_ft_<name>.c`, `brawl_special.c` (the template `kTmpl[]`), `brawl_stage.c`, `brawl_ground.c`, `brawl_gimmick.c`, `brawl_disc.c` / `brawl_arc.c` (data access, ARC, LZ77) |
| Tools | `brawltool GAME (info \| ls \| extract PATH OUT [I/J] \| arc PATH \| fighter NAME \| common \| subactions NAME \| script NAME SUB [THREAD] \| action NAME ID [exit] \| stage NAME \| scripts \| check ...)`, `brawlsim`, `brawlimport`, `brawlmodeltool`, `brawlmodsweep`, `brawlshot`; `tools/brawl_lift.py` (with `brawl_xref.py`), `brawl_disasm.py`, `brawl_ic_layout.py`, `brawl_ic_check.py` |
| Research | `research/brawl/claims.toml` (format claims are tier 3 and mostly `unverified`), `divergences.toml`, `structs.toml` (struct layouts recovered from the code, read by the lifter), `lift.md`, `stages.md` |

## A. Port a special

**1. List it.**
```sh
tools/dev/smdev.py moves brawl fox
```
```
  sub 0x1CE SpecialNStart                frames 7
  ...
  own actions: 0x112..0x11F (14); entry script: smdev script brawl fox --action 0x112
engine (ftKind 0x06): brawl_article.c kArtFighters has its articles and specials (hand port); brawl_special.c kTmpl rows: ...
```
Actions (statuses) 0x112 and up are the fighter's own. Subactions are the animations with their four
script threads.

**2. Read the scripts.**
```sh
tools/dev/smdev.py script brawl fox SpecialNLoop --thread main --engine   # PSA -> our IR (+ our lines)
tools/dev/smdev.py script brawl fox --action 0x112                       # the action's entry (and exit) script
```
`brawltool scripts fox` counts decode problems and unknown events. The `--engine` grep finds where a
probe value or address was cited.

**3. Parameters and raw data.**
```sh
tools/dev/smdev.py params brawl fox                          # moveset header, sections, attributes
tools/dev/smdev.py extract brawl fighter/fox/FitFox.pac --arc            # the ARC's children
tools/dev/smdev.py extract brawl fighter/fox/FitFox.pac --member 0 --hex 16   # child 0 (the moveset), decompressed
tools/dev/smdev.py extract brawl fighter/fox/FitFox.pac --member 1/1 --hex 32 # a nested child
```
Constants are cited as IC-Basic ids: 3000+ for common fighter parameters, 4000+ and 24000+ for the
fighter's own float/int parameters read from data-header words.

**4. The status logic, lifted.** There is no decomp, so read the game's code from a RAM dump taken in a
match with the fighter in it. Every vanilla fighter's code is in any match dump (sora_melee.rel), but the
status-id grouping and the module method names come from the live fighter. Dumps are large (about 92 MB) and go
in the cache directory by default (they may also be kept in the repo); delete scratch ones when done:
```sh
D=$SM_CACHE_DIR/brawllift
printf 'fighters marth fox\nstage final\nitems off\ndummy 1\n\n300 0 - 0 0\n' > $D/marth.txt
BRAWL_PROBE_DUMP="250:$D/marthfox" python3 probes/dolphin/run_probe.py --iso $SM_GAMEDATA_DIR/brawl_rev2.iso \
    --inputs $D/marth.txt --out $D/t.jsonl --ticks 260 --module <your build-dolphin>/libdprobe.so
python3 tools/brawl_lift.py $D/marthfox fighter marth -o $D/marth.lst       # every own status: init/exec/exit/...
python3 tools/brawl_lift.py $D/marthfox func ftMarthTransactor:: --follow 1 # a class's methods and their callees
python3 tools/brawl_lift.py $D/marthfox func 0x80a1bf08 --sites            # one function, with call/store addresses
python3 tools/brawl_lift.py $D/marthfox funcs m106                         # a module's functions: vtable slots, calls
python3 tools/brawl_lift.py $D/marthfox func m106:77f4                     # any address inside a module function
python3 tools/brawl_lift.py $D/marthfox data 0x80b0ef80:0x40               # a static table / struct / vtable, typed
tools/dev/smdev.py ref brawl activeArticle      # map entries + our citations + claims that name it
```
`fighter NAME` lists the own statuses, then per uniq-process class `# 0x115:SpecialLwStart,... ReflectorImpl
(ftFox...)` and its non-empty methods (`## ReflectorImpl.execStatus @80a1bf08`), then the rest of the fighter's code by
name (`--all` lifts it too). The pseudo-C is about 8-10x smaller than the disassembly (research/brawl/lift.md).
Statements look like `if Situation.getKind()==SIT_Air {`, `[t9+0x10].f = -IC[4027]`, `RA_Basic[2] = t7-1`,
`switch Status.getStatusKind() { 0x115:SpecialLwStart: ...`. `IC[n]`, `RA_Bit[n]` and `LA_Float[n:name]` are PSA
variables; `KE_*` kinetic energies; `m97:e824` a function in REL module 97 (the fighter's `ft_<name>.rel`, which has no
map names): `func` takes any address inside one, and headers name the vtable slots that hold it. `tbl_80b0ef80[i]` is
a static table, listed with the dump's values in a `# data` line. A field research/brawl/structs.toml names prints as
`this->lr/*+0x38*/` (its `src` says where the name comes from), unnamed ones as `[this+0x34]`; a resolved virtual call
gets `/* soGroundModuleImpl @80732324 */`. Before you work out what a field or a constant means from traces, ask the
cross-reference index (`tools/brawl_xref.py`, built on the first query, then cached by the dump's hash):
```sh
python3 tools/brawl_lift.py $D/marthfox xref field ftKineticEnergyMotion 0x38   # every reader/writer, lifted lines
python3 tools/brawl_lift.py $D/marthfox xref func soGroundModuleImpl::isTouch   # bl and virtual call sites
python3 tools/brawl_lift.py $D/marthfox xref data 0x805a29b8                    # who reads a static / constant
python3 tools/brawl_lift.py $D/marthfox structs soKineticModuleImpl             # a class's offsets, types, names
python3 tools/brawl_lift.py $D/marthfox structs --write                         # regenerate structs.toml
```
When a port settles what a field is, name it in structs.toml with `src = "manual"` and a `note`. research/brawl/lift.md
has worked examples. The lifter is lossy (its docstring and lift.md say how): before a rule goes into a port, check its
instructions with `brawl_disasm.py` at the address the header gives:
```sh
python3 tools/brawl_disasm.py $D/marthfox --find activeArticle
python3 tools/brawl_disasm.py $D/marthfox 'execStatus/[ftFoxStatusUniqProcessReflector]'
python3 tools/brawl_lift.py $D/marthfox asm 0x80a1bf08:0x40      # the lifter's own decoder (paired singles too)
```
`brawl_disasm.py` needs `llvm-mc` (`$LLVM_MC`). Paired-single instructions print as `.long`, and r2/r13 small-data
loads are resolved. The probe's research switches are `BRAWL_PROBE_TRACEFN="addr,..."` (logs r3-r8, f1-f3, LR at those
addresses), `BRAWL_PROBE_PEEK="tick,port,path;..."` (reads memory; `T,0,@ADDR:LEN` for an address, which repeats
only within one run), `BRAWL_PROBE_WATCH` and `BRAWL_PROBE_CODE` (dumps code words). `BRAWL_PROBE_POKE` writes memory, so
its trace is invalid. `brawlsim --dump-art` prints an article's constants and scripts; `--dump-ic` also prints IC
4000-4047 / 24000-24007.

**5. Write it.** A fighter's own status code is a `brawl_ft_<name>.c` that defines one `BrawlUniq` (`brawl_uniq.h`):
its ftKind and the uniq-process phases it implements, `init` (called after the status change, before the action
script's first step, as the game's initStatus), `exec`, `exit`, `fixpos` (after the scripts) and `exec_stop`
(hitlag frames); further hooks exist for kinetic types and energy updates (`.kinetic`, `.energy`), a status's attack
log id (`.log`, read from the getFtStatusData table in a dump: one staleness move per id), the counter part
(`.countered`, `.counter_test`), a hit answered by the process (`.attack`), a late-phase search (`.late`), and
per-situation changes (`.situation`, `.moved`). Register it in `brawl_uniq.c` `kUniq[]`. Once a fighter has one, all
its statuses 0x112 and up are its own: the template never runs for it, and a status without code runs on its scripts
alone. Fighters that share another's classes (Falco runs `ftFoxStatusUniqProcess*`; `brawl_lift.py fighter falco`
finds him by ftKind) share the code with their own constants.

Add a `kArtFighters[]` row (`brawl_article.c`) for the fighter's articles and constants: ftKind, the weapon kind per
article index, the IC-Basic to data-header map (read it from the fighter's `ft<Name>ExtendParamAccesser` setup in its
`ft_<name>.rel`: the accessor table by ftKind, vtable +0x1C), the reflector word and the statuses whose code raises
the reflector. Where the game's article list isn't the articles in word order, the row names each index's data header
word (`ArtFighter.word`). Cite as `// ref: ftFoxStatusUniqProcessReflector::execStatus (0x80A1BF08)`. Every rule gets
a claim.

Engine pieces earlier ports built that others can use: the turn module (`brawl_turn_*`), node rotation
(`brawl_xangle_set`), the stop energy's magnitude brake, scripted reflectors (PSA 06 17/18), posture (05 00-04),
Change Subaction terms (04 02 / 04 03), Attack.setPower and setPowerMulStatus (`atk_mul_status`) / setPowerAddStatus,
live hitbox damage and size (06 01 / 06 02), node overrides (`brawl_node_override`), a fighter's own data block
(`BrawlChar.ublk`), armor (PSA 1E 00, `brawl_armor_holds`), `brawl_psa_run_fresh` for a status changed in Resolve,
Posture rot x on the model (`BrawlExt.rot_x`), the common Glide and multi-jump (status 0x0D, requirement 0x2710), and
`GameModule.ko_top_own` for a module's own top KO rule. The scripts' 0E 02-05 / 0E 08, 01 00 and 04 02/03 events rest
as the game does (until the motion loops, or at the next Loop Rest), and a part-way subaction start skips the attacks
and Generate Articles it passes.

**Article models and motions.** An article's model and CHR0s are in the Etc half of Fit<Name>MotionEtc.pac under the
ARC group its struct's id names (`brawl_files.h` `BrawlArtFiles`; `brawltool GAME artpose NAME GROUP MOTION FRAME
[BONE]` poses one). `brawl_articles_load_models` keeps the skeleton in the arena and each CHR0 as the clip of that
motion kind; `art_pose_at` poses it like a fighter's model (lr x 90 degrees about y, Posture rot x), a looping
subaction wraps at its clip's end, and a hitbox on a bone > 0 sits on the posed node. An article can make another (0C
06, `art_make`). Requirement 0x1C is Article Available. Pikachu's Thunder Jolt (a run that hops on its node and is
re-placed where its shape crosses a line of any kind) and Thunder (a cloud article making bolts that stretch with
their length) are the worked examples (`brawl.pikachu.*`). For an unnamed article module, take a dump mid-move, find
the weapons by task id and read their vtables (`brawl_lift.py vtable`).

**6-7. Scenario, trace, regression.**
```sh
tools/dev/smdev.py trace brawl proj_laser_hit                 # Dolphin nogui, a few seconds
tools/dev/smdev.py sim brawl proj_laser_hit --rollback-fuzz 10
tools/suite.sh -j 8 -b build -o <out dir> brawl
```
Brawl scenarios run free only (no `--feed` in the suite). Known failures are in PORTING §9.

**8.** `data/fighters.toml`: `brawl = { kind = "fox", status = "verified", specials = "partial" }` with the comment.
The ctests are `frontend_brawl_specials` (each special ground, air and recovery for 420 ticks with a restore and resim
every 23) and `frontend_brawl_items`.

### Worked example: Fox's blaster and reflector

The probe logs articles and reflect events; `brawl_article.[ch]` holds the articles plus game and damage hooks; the air
blaster and reflector needed kinetic types 6 and 10 and the landing-group rule. Claims `brawl.fox.params`,
`brawl.fox.reflector*`, `brawl.art.*`, `brawl.psa.landing-group`; divergences `brawl.fox.bullet-multi-contact`,
`bullet-map`, `blaster-model`, `reflector-turn`. All eight scenarios pass `--strict`, rollback-fuzz and snapshot-test.

## B. Port a stage

```sh
tools/dev/smdev.py stage brawl --list
tools/dev/smdev.py stage brawl battlefield            # the engine's Stage
tools/dev/smdev.py stage brawl PICTCHAT_en            # any other: brawltool stage (STG<NAME>.PAC)
tools/dev/smdev.py extract brawl --ls STGBATTLE
tools/dev/smdev.py extract brawl stage/melee/STGBATTLEFIELD.PAC --hex 32
```
- STG<NAME>.PAC child 1 is a compressed ARC. Its collision is type 1 (points, planes, objects). Only
  planes with the "characters" bit are kept. Flags 0x20/0x40 are the left/right ledges, plus
  drop-through, no-walljump and supersoft.
- Positions come from the "stagePosition" model, else type 2 index 100 (WarioWare uses 200):
  `Player<k>N` spawns, `Rebirth<k>N` respawns, `Dead0N/1N` the blast zone, `CamLimit0N/1N` the camera.
- Bone-bound objects are placed at the rest pose. Ones with a looping CHR0 of their own name are baked
  (`BrawlStageMotion`); loop lengths and phase must be exact (probe-read, e.g. 1199 frames with a phase offset for
  Smashville's platform, carried by ground-movement energy with an air brake from attribute 0x090). Per-stage skips go
  in `kSkipCollision`.
- Lighting is SCN0 (`brawl_stage_lights` / `brawl_stage_fog`). Music is in `data/picks.toml [brawl.stage_tracks]`.
- Register it in `engine/frontend/assetcache.c` `kBrawlStages` (`MATCH_BRAWL_STAGES`), add a label in `fsession.c`,
  and add picks.

**A stage whose module moves its collision by its own rules** (Delfino Plaza's tour, Luigi's Mansion, PictoChat):
`brawl_ground.c` (descriptor `BRAWL_WORD_GROUND`) keeps the module's state in StageState.game, places and switches the
collision objects each frame, and hands the render side a pose (`brawl_gr_pose` -> `brawl_stage_eval_pose`: a model's
own clip at a frame, an offset, a scale, hidden models and bones, props placed at another model's bone, the scene).
`brawl_gimmick.c` (descriptor `BRAWL_WORD_GIMMICK`, built from the stage file's STDT and the bound objects'
placements; `brawl_gimmick_step` after the motions; hits on stage parts from the hit phase's Late;
`brawl_gimmick_present` tells the renderer what to hide, pose or turn) does the same for hit-driven parts: Green Hill's
crumbling pieces, checkpoint post and runners, Hanenbow's leaves, Norfair with hazards off, the Mansion's pillars and
rooms. Read the module from a dump on the stage (`brawl_lift.py DUMP modules` names it; `func mNN:` lifts it), then
watch its fields every tick with `BRAWL_PROBE_PEEK` / `BRAWL_PROBE_WATCH` before writing the step: the peeks settle the
update order (stage before grounds, the anim after), the pre-roll before tick 0, and constants the lift hides. Take
the dump and a watch run before reading much code: behaviour like Hanenbow's leaves turning on hits rather than weight
is easy to misread. research/brawl/stages.md has a section per stage; the checks are `stage_*` traces and ctests
`frontend_brawl_stages2a`, `frontend_brawl_gimmicks`.

## C. Fix a bug

```sh
tools/dev/smdev.py sim brawl hits_grab --max 3          # a known failure, its first ticks
tools/dev/smdev.py trace brawl fox --play --p2 marth --stage battlefield
```
The probe reads the fighter through `g_ftManager` (module 27, section 6, offset 0x2E68) and its
soModule slots: Status kind, Motion frame/rate/kind, Posture, Situation, Kinetic energies, Stop
hitlag, Work variables and Controller. It also hooks the hit/shield/reflector notifications,
`Weapon::activate` and `mtRand` (`probes/dolphin/brawl_probe.c`, `brawl_layout.py`).

Typical causes found this way: a uniq exec that arms an RA-Basic variable plus PSA `08 07` ignoreTouchLine and `0E 01`
addSpeed (dropping through soft platforms; thresholds read with `brawl_disasm.py`); an MDL0 whose texgen source rows 5..12
are TEX0..7 while the importer kept only two UV sets (watch `brawlmodeltool`'s `uv_overflow` counter, claim
`brawl.model.texgen-uvsets`); a bump that skips its launcher. A divergence you accept goes in `divergences.toml`, with a
tracediff allowance if needed.

## D. Mod fighters

A pack's new fighter is built by `brawl_match_add_mod` (brawl_modfighter.c) and offered once `smlibrary sweep KEY`
passes it (FRONTEND §3.15 "Playing mod fighters", "More of them playable"). Two sweeps: `brawlmodsweep --packs`
(Brawl-side, against Mario, a saved state per test; `--trace ID`, `--dump ACTION`) and the session's (a mirror match; it
decides the roster; `SM_SWEEP_TRACE=TICK`). `xgamesim --library FILE --p mod:rex:waluigi` puts one in a mixed match with
`--rollback-fuzz` / `--snapshot-test`. Fighters blocked by the sweep have catches that never become throws, tether
grabs with no reel-in, or a dash that doesn't move under vanilla rules. A grabber that leaves its hold without a throw
lets the victim go (`brawl_grab_exec`, divergence `brawl.mods.hold-left`); `brawl_char_has_catch_box` tells a moveset
without a grab. Removing Brawl's one-tick physics delay is the pack rule `rule.physics.delay`
(research/brawl/physics_delay.md).

## Lessons from past work

- "status 0x112... has no uniq process" on stderr is noise. So is requirement 0x2711 reported as not implemented in
  air scenarios.
- A Change Subaction to the same subaction doesn't restart it. Brawl lasers have 0 knockback (no flinch), and bullets
  have no clank bit.
- Loop lengths must be exact (1199, not 1198). Position bones aren't always index 100; look the model up by name.
- MDL0 materials can sample more than two UV sets. Watch the `uv_overflow` and approximation counters.
- A TEV stage's colour and alpha have separate destination registers, and stages read textures through swap tables:
  both are used by vanilla shaders (Samus, Sonic) and many mod ones (claims `brawl.model.tev-split-dest`, `tev-swap`).
  brawlmodeltool's software sheets sample only the first map, so check shader changes with portraitbake renders or the
  `--dump` stage programs.
- Some mod models are separate parts with no geometry between them. Anything that frames a model from coarse renders
  must not assume one connected silhouette.
- A Dolphin frame saved for tick T shows the state two ticks earlier (compare our tick T with the frame saved for T+2).
- Timing mismatches in articles are usually phase: a weapon's own script hitbox hits the tick after it is made, an
  item's and a fighter-script-made one the same tick; weapons test fighters' previous-tick pose, items this update's;
  an article's carried position is the pose after the fighter's status change, but an eject uses the pose before it.
  `tools/phasefind.py brawl --scenario NAME --field items.0.pos` tests these at once (docs/PORTING.md §8). A hold
  position off by a fixed bone-space offset is fit by least squares over the trace.
- Disk fills during suite baselines; keep scratch output small.

## Rules found along the way

- **Trips** (claim `brawl.trip`): ftUtil::isSlip (requirement 0x2714: the dash and the run's turn) and isSlipDamage (a
  grounded Damage reaction past IC 2032 knockback or with a trip rate) draw `randf` through `brawl_randf`;
  `MatchRules.no_trips` (`--no-trips`) turns them off, as DESIGN §1.1 asks. The transition check also runs on hitlag
  frames (`brawl.psa.hitlag-transition`).
- **Aerial landings** (`brawl.landing.attack-air`): Landing_Attack_Air (0x18) is ftStatusUniqProcessLanding's:
  LandingAir<N/F/B/Hi/Lw> at its end frame over IC 2977+kind x (1 + IC 3232). Leaving AttackAir (ftStatusData word 1
  bit 22) drops the motion energy's speed before the landing sums it. Scenarios `tests/brawl/land_<fighter>_<aerial>`.
- **Rolls** (`brawl.ke.motion-lr`, `brawl.env.ottotto-stop`, `brawl.escape.roll`): the motion energy (kinetic type 15 =
  mode 2) turns TransN's x by the lr it was reset with, not Posture's lr now; only modes 0, 1, 5 and 7 read the lr now.
  Wait's ground correct kind 3 (`soGroundShapeOperatorGroundOttotto`) holds the fighter at an edge unless the stick is
  past 0.75 toward it; kind 2 (CliffStop) always holds, as Escape's does. In a trace, Escape is "shield, then flick the
  stick past about 0.7 while the shield is held". Scenarios `roll_<fighter>_*`.
- **Jostle** (`brawl_jostle.c`, `brawl.jostle.*`): the area is the ground shape's bounds; each layer pairs, both move at
  the jostle data's speed (dataCommon word 10: 0.35 ground, 0.3 air), the depth steps by 0.1 to +-1.4, and the pass
  ends the frame, so it runs as the next one begins.
- **Multi-jumps** (`brawl.jump.multi`): every midair jump of a multi-jumper (IC 23185 2 or 3: Kirby, Jigglypuff, Meta
  Knight, Pit, Charizard, Dedede) is Jump_Aerial_Multi (0x0D) through requirement 0x2710 and kinetic type 3 (multi-jump
  block is misc word 13); a status's 49 counts as the kinetic asked, so Fly into itself resets the energies.
  Meta Knight's up throw is Throw_Kirby (0xF1), reached through his Catch_Wait override's 02 05 (addGeneralTerm: a
  requirement on terms already made); it carries the victim on ThrowN with LA-Bit 41 No_Dead_Up.
- **Tether grabs** (`brawl.tether.*`): Link, Toon Link and Samus grab with an article (`brawl_article.c` `kTethers`; the
  catch box rides the hook's tip, `brawl_grab.c`). Catch_Pull's length comes from the frames the hook was out; dash
  grabs go through Catch_Dash_Pull (0x37), pivots through Catch_Pull; a held fighter escapes by clatter. Zero Suit
  Samus's air tether statuses are in `brawl_cliff.c` (0x80..0x82).
- **Capes, hair and tails** (`brawl.hair.*`): the chains are Havok ragdoll data in the Etc ARC; `brawl_hair.c` (render
  only; `SM_NO_HAIR=1` shows the animated pose; `brawlmodeltool --dump` lists a fighter's chains) steps the game's
  velocity-free pendulum per sim tick over the animated pose. Follower lines (a body's local centre of mass with y != 0:
  Peach's and Zelda's hair roots, skirts) take no gravity. Constants are tuned by eye.
- **Articles drawn**: `models.c brawl_draw_articles` draws every article that has a model (`brawl_art_draw_info`),
  loaded on the render thread on first sight, posed by `brawl_art_pose`; render-only, so the sim is unchanged.
- **Effects** (presentation only): `brawl_reff.c` (EFLS/REFF/REFT reader), `brawl_ptcl.c` (NW4R emitter and particle
  simulation and drawing), `brawl_vfx.c` (the VfxGame adapter), `brawl_fxevent.h` (the resolved event layout). PSA module
  0x11 events (and articles' sub gfx scripts on thread 6) are resolved by `brawl_gfx_event` into a `SimEvent` of kind
  0x1100-0x1115 with 17 args; the sim ignores them. The adapter spawns the EFLS entry's REFF emitter tree and/or model
  (the model index is the entry's first short, -1 for none), anchors it to the fighter's bone (follow = 0x1101), and
  ends it on a status change; an article's effect rides the node the event names. `SM_BRAWLFX_OFF=1` disables the system.

## Per-fighter notes

What each hand-ported fighter or group needed beyond the shared pieces. Claims `brawl.<fighter>.*` and divergences
carry the detail; scenarios are `tests/brawl/sp_<fighter>_*`, `hits_<fighter>_*`, `land_<fighter>_*`.

- **Fox, Falco, Marth, Meta Knight, Pikachu, Ike**: the first ports. Ike's Eruption is Marth's Shield Breaker code with
  his constants; Quick Draw is a Search sphere on his YRotN node; Counter is Marth's with its own sphere. Meta Knight
  needed his own kinetic types (100-107) and the cape's slash (0x11B) with kinetic 107.
- **Mario and Luigi** (`brawl_ft_mario.c`, `brawl_ft_luigi.c`, accessors in `kMarioParams` / `kLuigiParams`): the
  fireball spawns at joint node 433; F.L.U.D.D. is a separate model/anim set in `Fit<Pac>00.pac` group 3; the water
  draws two `randf` (REL code has no names, so `kRngSites` matches a trace `site` when the caller starts with `@`);
  Roll A Die (0x2B) is `randi(n)==0`. New kinetic types 63-65 (Mario's Hi) and 100-107 (Luigi's), motion mode 7 stick
  steering, the cape element, flinchless hits, requirement 0x0B (`Attack.isInflict`). The wall attach needs an
  attachable wall (Final Destination's is not).
- **Snake** (`brawl_ft_snake.c`, `brawl_art_snake.c`; `brawl_article_int.h` is the seam to `brawl_article.c`):
  ft_snake.rel is module 122 (`brawl_lift.py DUMP func m122:` lifts all of it; save it and grep: the vtable-named
  classes `wnSnake*` and `ftSnakeStatusUniqProcess*` index it). The article list is the data header's words from 36;
  an article struct j is word 31+j and its constants are float / int words by `kArtLayout`. The grenade's hold
  (0x122-0x12C, throw 0x12D), Nikita's aim (0x11F), Cypher's hang (0x117) and C4's slap search are his statuses. Held
  items sit on his hand or shoulder. The probe logs BaseItems (the grenade) as items of kind 1000 + itKind. The stuck
  C4's blast box rides its part in the part's space; its orientation at the stick is approximate. Missing: charged
  smashes, the Final Smash, walls for the C4. Drawn by eye against Dolphin frames: the RPG-7's node choice.
- **Zero Suit Samus** (`brawl_ft_zss.c`, `brawl_cliff.c`, `brawl_article.c`): most specials are PSA only; only Flip Jump
  (SpecialLw) has uniq processes, in ft_samus.rel (module 94, which holds Samus's classes too). The Paralyzer shot is
  article 1 (kind 64), element 20 (the victim shakes for floor(min(80, (14 + damage x IC 2019) x knockback x 0.05))
  frames; no weight factor, `brawl.kb.element-weight`). Her armor pieces are articles held on her nodes until Entry frame
  70. The ledge whip and the grab's pull are drawn as a straight chain.
- **Ness, Lucas, Captain Falcon, Ganondorf, Wolf, Pit, Bowser, Jigglypuff, Peach, Sheik, Lucario, Diddy Kong**: each
  has its `brawl_ft_<name>.c` (and `brawl_art_<name>.c` where it owns articles) with its constants read from the
  accessor table and checked against the probe. Peach's Vegetable draws uncommon items; Diddy's peanuts are items that
  can be picked up, his barrels an article, his jetpack an item on a hit; Lucario's Aura Sphere is `wnLucarioAuraBall`.
- **Ice Climbers** (`brawl_ft_popo.c`, `brawl_art_popo.c`, `brawl_ai_nana.c`): two bodies, one player. Nana is a
  `SM_BODY_PARTNER` body of Popo's player (ARCHITECTURE section 2.9), a second `Entity` in the slot right after his,
  with her own `BrawlExt` and statuses, no heap, nothing outside the world state. BrawlUniq rows for ftKind 0x0F and
  0x10 share the code; she is told from him by `base.kind == 0x10`.
  - Her pad is Popo's raw input 5 frames late through the core's follow ring (`GameModule.follow_delay = 5`).
  - Her close-in is the game's `ftPopo::updatePosture`: a ring of five of Popo's places, and after her kinetics every
    frame (`BrawlUniq.moved`, at the end of `brawl_kinetics_update`) she goes 5% of the way to the entry four calls
    back (x unless within 0.25, y in every status but the falls, her facing his unless she is in Run / Ice Shot /
    Blizzard; claim `brawl.nana.close-in`); the reach is 25; her depth steps 0.2 a frame to -3.8 while their boxes
    meet (`brawl_jostle.c`). She is neither pushed by nor pushes another player's fighters.
  - Nana has her own scripts: header words 31..34 of FitPopo.pac are her subaction tables
    (`BrawlFighterData.sub_tab`), with her damage/growth values.
  - Popo's special statuses act on her through the game's link events (`ftPopo::notifyEventLink`): 1109 changes her
    status, 1110 her motion, 1111 her motion/situation, 1112 ends the swing (`link_status` / `link_motion`); a partner
    status (0x117 SpecialSPartner) puts her at Popo's node every frame and lets her go at her own model's node 2.
  - The sub-fighter flag is LA-Bit 62; trace records carry `x.brawl.sub = 1` in the order Popo, Nana, other ports; the
    probe writes Nana's record (instance 1 of the Ice Climbers' entry, gm kind 16) after Popo's, and scenarios may say
    `popo`. Kinetic types 100..106 are `ftPopoKineticTransactor::changeKinetic` rows.
  - Ported and traced: Ice Shot (`wnPopoIceShot`, an article that slides on floors), Squall Hammer, Blizzard
    (`wnPopoBlizzard`, article 0 = header word 43), Belay (0x11D / 0x11E / 0x11F, event 1113, kinetic 114+; ground, air
    and ledge) and the normals. Nana's pad is her CPU's (claim `brawl.nana.child-ai`: copy and chase modes, the stray
    count of an off-stage Nana, md_down's get-up); her acts (the return from off the stage, Belay alone) are a stand-in
    (`brawl.nana.ai-modes`). Not traced: the Ice Shot's wall turn. Lessons are in brawl-facts.md ("Ice Climbers").
- **Olimar** (`brawl_ft_olimar.c`, `brawl_art_pikmin*.c`, `brawl_pikmin_int.h`; claims `brawl.pikmin.*`): Pikmin are
  articles with their own status machines and AI (pluck by floor type, throw, latch onto a victim, return), the order
  queue, the Chain as a tether recovery, the whistle's armour. Most code is in `ft_pikmin.rel` (unnamed: `m<id>:` in the
  lifter; `funcs m<id>` lists its functions by vtable slot). Ported: the five colours as defs of one struct, the
  follow / idle / pop-out AI and kinetic types 32..57, the trail and queue, the colour roll, pluck, throw, order, the
  Chain, smashes, aerials, grab, pummel and throws, a Pikmin hit by an opponent (`brawl.pikmin.hurt`: hit points IC
  24009; only a thrown (21) or clinging (23) Pikmin can be hit, the queue is untouched) and the Chain's hit on a fighter.
  Open: the colours' immunities and effects, exact Pikmin jostle, the Chain's air hitbox places. A Pikmin in the queue is
  not hittable, so test hits with Olimar throws and a scanned attack tick (see effects-lessons.md).
- **Pokemon Trainer, Kirby, Dedede, Yoshi, Wario, ROB, Sonic, Zelda, Link and others**: per-fighter files as above;
  Wario's bike becomes an item (heavy, its own parameters); Pit's and others' article layouts are read with
  `brawl_lift.py`. Items: swings and the throw table, the hand, and food (itKind 64, `brawl_art_food.c`: eaten as it is
  taken up through requirement 0x23, 1F 03 Consume Item; `brawl_food_make` makes any of the 29 variations when the
  owner's article list holds weapon kind 1064; no match item spawner exists yet).
- **Mr. Game & Watch**: Judge 7 drops the apple on its first hit (`gw_attack`); Fire turns and tilts to the stick once in
  SpecialHiStart's exec (IC 4006 / 4007); the full Oil Panic bucket's common script 26 is kept until the spill.

## Known gaps

Fighters without a `brawl_ft_<name>.c` use the template's approximate specials. Final Smashes are not ported
(`brawl_article.c` "not ported"). Open stage work: Norfair's lava and capsule, Green Hill's post spin hit on fighters,
Hanenbow's creatures, notes and water, PictoChat's drawings, Delfino's water, the Mansion's ghost floors, Yoshi's Island
tilt, Lylat's sway, WarioWare's microgames (divergences `brawl.stage.*`; research/brawl/stages.md has the plans). Other
open items are in `divergences.toml`: the edge and landing steps after a jostle push (`brawl.edge.after-jostle`), the
Ottotto status at an edge (`brawl.ottotto`), Fox's Run_Brake slide, and the first-frame pull of thrown fighters
(`brawl.grab.*`).
