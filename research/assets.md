# Assets

A bonus feature: every model and effect asset the games use (Melee onwards), grouped by what each piece **is and does in the
game**, behind a stable id that other parts of smashengine (stage builder, UI backdrops, the PvE mode) can look up and draw. Assets are
used inside smashengine only and nothing is exported. The data is the user's own and is read at run time. Only a catalogue and
thumbnails go to the import cache (sm_cache); extracted assets may also be committed in the repo. The browser is FRONTEND §3.10 "The asset browser".

## The interface (`engine/frontend/asset.h`)

- **Providers.** An `AssetProvider` lists one game's assets. Its callbacks:
  - `count` and `info` are cheap and load no model.
  - `load`, `draw` and `unload` run on the render thread.
  - `clip` returns a model's animations (name, length in frames, loop flag).
  - `effect_replay` plays an effect as the game would. It is `NULL` where a game has none; the browser then draws the effect's model.
  - `source` gives the game data's identity; thumbnails are keyed by it.

  Several providers may serve one game; the registry flattens them. `asset_register_trophies` (`asset_trophy.c`) wraps every
  registered trophy provider as a "trophies" asset provider.
- **AssetInfo** holds the id, the game, the kind (model, animated model, effect, texture set), the evidence (traced, inferred,
  unknown), the source container and node path, the role key (`platform`, `backdrop`, `sky`, `hazard`, ...; `""` when not understood),
  the display name and group path ("Stages/Fountain of Dreams/platforms"), the evidence reference and a note, and the clip count and
  bounds (known after a load).
- **Drawing by id.** `asset_lookup(id, &ref)` resolves an id once (the last 32 lookups are remembered), `asset_ref_draw(ref, &draw)`
  loads the model on first use and draws it, `asset_draw_id` does both. `AssetDraw` carries the camera matrices, a model matrix
  (identity places the piece as the game does), the clip and frame, the overlay flags, a lighting preset and `ndc_rect`.
  `assetthumb.h` adds `asset_frame` (a camera on an asset's bounds) and the cached thumbnails.

### The id scheme

An id is `<game key>:<source>#<node>`: the game key, the container (a game file, or a provider namespace such as `trophy`), and where
the asset sits inside it, in the container's own terms.

| Asset | Id |
|---|---|
| Map GObj 3 of Fountain of Dreams | `melee:GrIz.dat#map/3` |
| Joint 1 of that GObj, the left platform | `melee:GrIz.dat#map/3/j1` |
| Effect model descriptor 9 | `melee:EfCoData.dat#effect/9` |
| Particle generator 12 of the shared bank | `melee:EfCoData.dat#ptcl/12` |
| ItemKind 6, the Bob-omb | `melee:ItCo.usd#item/6` |
| A scene model | `melee:MnMaAll.usd#scene/<SceneDesc root>/<k>` |
| A trophy | `melee:trophy#TyMario` |

Every part of an id is a fact of the game's data: a file name, an index the game itself uses, or a symbol, never a list position. An id
therefore survives a re-index, a new catalogue version and a regrouping. The role is not part of the id, so a corrected role never
breaks a caller holding one.

## How grouping works, and its evidence

The catalogue is not a file listing. A piece's role comes from the game's code (for Melee, the decomp's stage functions); where the
code is silent, from the data (collision links, animation sets, draw pass).

- **Splitting.** A Melee stage file holds several joint trees (map GObjs); each becomes an asset named for its role. Where the stage's
  code singles out a joint (a collision-linked platform, a joint the code moves, hides or spawns an effect from), that joint's subtree
  is an asset too. A joint with no meshes (a spawn point, a camera anchor) becomes a line in its GObj's note; a GObj with no meshes at
  all is a logic holder and is left out.
- **Joining.** A model's animation sets are its clips. A GObj's note names what it creates, what moves it, the effects it spawns and
  the items it places. An effect model names the effect ids whose dispatch plays it.
- **Evidence.** Every asset is `traced`, `inferred` or `unknown`, with a reference (`melee src/melee/gr/grizumi.c:grIzumi_801CC358`, an
  item-table function, a dispatch row); for `inferred` the note says why. In the grid, traced shows green, inferred amber, and "not yet
  understood" red. Menu models are grouped by file and inferred from the game's own symbol names.

### Role files (`data/assets/<game>/*.roles`)

The researched roles live as text the catalogue reads at index time (a cache-key input, so an edited file rebuilds the catalogue). Melee
has one file per stage, `<Stem>.roles`. Each line has fields separated by ` | `:

```
stage <Stem> | <display name> | <decomp file>
gobj <id> | <category> | <role name> | <traced|inferred|unknown> | <ref> | <note>
joint <gobj> <joint> | <category> | <role name> | <evidence> | <ref> | <note>
root <symbol> | <category> | <role name> | <evidence> | <ref> | <note>       (a joint tree outside map_head)
depth <gobj> | far|mid|near          depthroot <symbol> | far|mid|near
moves <gobj>[ <joint>] | <what moves it> | <ref>
creates <gobj> | gobj <id> | <when> | <ref>
effect <gobj>[ <joint>] | <effect id> | <what / when> | <ref>
item <gobj or -> | <kind> | <one line> | <ref>
pass <gobj> | 0|1|2 | <ref>
```

Categories and their browser groups: geometry (stage geometry), platform, backdrop (by depth), sky (by depth), prop, moving (moving
objects), hazard, effect (stage effects), enemy, logic (logic joints), reflection, unused (unused by the game), unknown (not yet
understood). Smash 4 adds `render` (render helpers).

Two generated tables join them, written by `tools/assets/melee_roles_gen.py` from the decomp and `gen/melee_efx_table.h`:
`effects.roles` (each effect id spawned by number, its spawning functions, and which ids play each model descriptor) and `items.roles`
(each ItemKind with the decomp's name and comment). The files hold research notes (role names, decomp references, data indices) and no
game data.

## Melee

- The catalogue is `engine/games/melee/melee_assets.[ch]` (meleerender, GL-free); the provider is `engine/frontend/app/asset_melee.c`;
  the generic joint-tree loader is `melee_joint_model_load_sets` in melee_model.c.
- The catalogue builds in milliseconds; `assetshot --thumbs` renders every thumbnail headless, after which they come from the cache.
- Groups: Stages (every map GObj of all 76 `Gr*.dat` plus the joint subtrees the code singles out), Effects, Items (ItCo and its
  projectiles and Pokemon), Enemies (ItCo's monsters and the adventure stages' own), Menus / game screens / HUD / intros /
  cutscenes (inferred from symbol names), Trophies (the wrapped provider). Stage and item roles are mostly traced; menus are inferred.
  The `melee_assets` test prints the traced / inferred / unknown split per group.

**Known gaps** (none affects a match):
- GX points (opcode 0xB8) import as screen-size squares (`RM_POINT`); the size is render state (`HSD_StateSetPointSize`), so the caller
  sets it (`hsd_points_size`). Only Fountain of Dreams' star field uses points, and the matches draw it. Lines occur in no model.
- Fighters' own articles live in the `Pl*.dat` files and are not catalogued; the app draws them in a match.
- Stage files are read as `.dat`; the five with a `.usd` twin differ only in English-text art.

### Effects

Every model effect (an `EF_EffectDesc` with meshes: `<bank file>#effect/<bank * 1000 + index, hex>`) and every particle generator
(each entry of a bank's command table: the shared bank, every fighter's and Kirby copy bank, and each stage's own `map_ptcl`) is an
asset. A generator's id is `<file>#ptcl/<index in its own table>`.

They are grouped `Effects/<owner>/<what>` (`engine/games/melee/melee_assets_fx.c`), from what spawns each one:

| Source | What it gives | Evidence |
|---|---|---|
| The code, by number (`effects.roles`) | efSync / efAsync spawns, grLib and hsd spawn helpers, `efLib_CreateGenerator*` with a constant id | traced, function cited |
| The code, from a table (`effects_extra.roles`, hand-written) | hit sparks by element, the shield bubble, the KO blast | traced |
| The dispatch (`gen/melee_efx_table.h`) | which effect ids create a model or generator | joins the above |
| The fighters' move scripts (read from each `Pl*.dat`) | the action whose GFX command (0x0A) spawns an id | traced |
| Items' scripts and attributes | an item state's GFX command, its destroy effect | traced |
| Model effects' particle joints and stage pieces' animations | a generator spawned by a model or a piece | traced |

The owner is `System` (shared fighter code: hit sparks, shield, dust, grabs, KO), `Fighters/<name>`, `Items/<name>` or
`Stages/<name>`; where several things spawn one effect, system wins, then items, stages, fighters. Nothing found means
`Effects/<bank owner>/not yet understood` (inferred). Most of those are shared-bank generators spawned by other particle command lists
the catalogue does not walk.

**Replay.** `effect_replay` plays an effect with Melee's match code: `engine/frontend/app/asset_melee_fx.c` keeps its own `MeleeVfx`
(melee_vfx.h) and drives it with no World. `melee_vfx_play` spawns the asset at the viewer's origin with no owner (facing right, scale
1); the draw list goes through the effects pass (`vfx_gl` / `vfx_gpu`). Seeking resets the effect (`melee_vfx_reset`: random streams back
at their start) and steps from frame 0, so a frame is the same picture however it was reached. The clip is the replay: its length is the
effect's life (measured once at load, at most 300 frames), looped; HOME restarts. W outlines particle quads and model triangles, X
shows bounds. Thumbnails are the fully formed frame. No sound. `assetshot --measure` prints every effect's length and peak.

Gaps (presentation only): a stage generator plays at the origin without the stage's scale; owner-dependent effects (attached to a
joint, sword trails, colour animations) play without an owner; footstep and landing dust come from the floor material table and are
not catalogued.

## Adding a game

- Write an `app/asset_<game>.c` provider (declare its register function in `app/asset_providers.h`, call it in main.c next to
  `asset_melee_register`) and a GL-free catalogue next to the game's importer, with role files in `data/assets/<game>/`. The interface
  does not change.
- Ids use the game's own containers (a `.pac` and its node path, file paths and model names), never list order.
- Roles come from code, not names; record traced, inferred or unknown per piece. Then look at every stage's pieces in the browser
  (`--assets GAME:Stages/<name>`) before trusting an inferred role.
- `effect_replay` is the hook for each game's effect layer (`engine/fx/vfx.h`).

## Tests

- `app_asset`: the registry with stand-in providers, the id scheme, lookup and draw by id, the trophy wrapper. Needs no data.
- `melee_assets`, `brawl_assets`, `sm4sh_assets`, `ultimate_assets`: need the user's game data. Each checks the counts and a few known
  traced roles, a re-index and cache round trip with every id kept, no duplicate ids, and that a model of each kind loads (and plays a
  clip).
- `app_asset_draw*` (`assetshot --test [--game G]`): draws a known asset by id and checks it covers the frame.
- `app_asset_effects*` (`assetshot --test-effects [--game G]`): replays known effects by id at their fully formed frame, checks they are
  alive and lit, and that the frame drawn again after a restart is the same picture.

## Lessons

- **An inferred role needs a look.** A name- or motion-based guess is often wrong (a joint nothing moves was labelled the main stage
  body, but its collision link and mesh make it the top platform). The browser grid shows in seconds what each piece is.
- **Effect banks' descriptor tables have no count.** `melee_vfx.c` bounds the table by the first bank block after it; the catalogue
  counts only DObjs with both a material and a display list.
- **Effect ids are not descriptor numbers.** Catalogue ids use the descriptor (a data fact) and name the effect ids that play it.

## Brawl

- Catalogue `engine/games/brawl/brawl_assets.[ch]` (brawlrender, GL-free); provider `engine/frontend/app/asset_brawl.c`; loader
  `brawl_asset_model_load` in brawl_model.c (one MDL0 of any BRRES in an archive, posed by `brawl_stage_eval`, with its clips);
  role files in `data/assets/brawl/` (`st_<module>.roles` per stage module, `adventure.roles` for the Subspace level objects,
  `enemies.roles`, `effects.roles`), generated and checked with `tools/assets/brawl_rel_scan.py` and `brawl_roles_gen.py`.
- `assetshot --game brawl` runs every assetshot mode on Brawl.

### Ids

`brawl:<path under files/>#<ARC child path>/<MDL0 name>[/j<node>]`, e.g.
`brawl:stage/melee/STGBATTLEFIELD.PAC#1.1/2.11/zStgBattleFieldAshiba01`. The child path names each nested ARC child by
`<type>.<index>` (`~<n>` for repeats); `j<node>` is a bone asset (the MDL0 node whose subtree it draws).

### Where the roles come from

- **Stages: the stage modules' createObj.** Each `module/st_<name>.rel` builds its grounds by number:
  `grXxx::create(model data index, "<node>", "<task name>")`. `tools/assets/brawl_rel_scan.py` applies a module's relocations and
  walks its code tracking constant string addresses, so every `bl` with constant arguments prints with them. `brawl_roles_gen.py`
  writes them as `ground` lines; categories were then set by hand and checked in the browser.
- **Stages: the collision data** makes a role traced: a collision object bound to a model's bone (Smashville's floating platform), or
  a static floor lying on a model's top surface (drop-through makes a platform, solid makes ground). A bound bone that carries meshes
  becomes a bone asset. A model reaching past 20000 units at rest is the far background (`BRAWL_STAGE_FAR`): an inferred backdrop.
- **Stages: by hand.** Models a module builds in loops are named by index range or name prefix, with the reason in the line.
- **Subspace levels.** `module/sora_adv_stage.rel` creates model data 0 as the level terrain, 9 and 2 as the fighter and rebirth
  positions (traced). Placement records are read (`brawl_adventure.[ch]`, research/brawl/subspace.md §11): a level model a record
  passes to its create function takes that record's class and role (traced) with the positions in its note; a model only the data names
  is inferred; name matching is the fallback. The terrain's note sums up its enemies, doors and gimmicks. ADPM, EPBM and EPSP are not
  read.
- **Enemies.** In each level file and adventure_common.arc, enemy kind k is the child pair `1.<2k>` (scripts) and `1.<2k+1>` (models,
  motions, effect bank) (research/brawl/subspace.md 3.1): traced. English names come from `enemies.roles` (inferred).
- **Items.** `item/ItmCommonBrres.pac` child index = itKind (traced); `Pkm*`, `Asf*` and `Itm*` model files are traced by file.
- **Effects** (`effect/**.pac`): by who spawns them (below). **Menus** (`menu2/*.pac`): inferred from the file.

### Groups

`Stages/<stage>[/<file variant>]/<category group>` (one variant per stage file where a module runs several); `Subspace Emissary/`
(`Levels/Level <NN> <area>/<file>/...`, `Enemies/<English name> (<internal name>)`, `Common`); `Items/` (with `Pokemon/` and
`Assist Trophies/`); `Effects/<owner>/<what>`; `Menus/<archive>`; `Trophies/`.

Split and joined: a collision-bound bone (Smashville's `ashiba`, the Halberd's deck and catwalk) is a bone asset; a model's own
animations and the ARC's motion files are its clips; grounds a module creates several times on one model are one asset with the count
in the note.

**Known gaps** (none affects a match): stage roles from task names are inferred unless the collision proves them; the module code past
createObj is not followed; a few Subspace level models no record names stay not understood; fighters' articles and the menus' scene
roles are not catalogued.

### Effects

Every entry of every effect bank's EFLS table is an asset: `brawl:<bank>#efls/<index>` (`brawl:effect/fighter/ef_fox.pac#efls/11`).
The bank is one of the `effect/**.pac` files; the index is the entry's own place in its table, the number a script's graphic id names
(`file << 16 | index`, claim brawl.fx.file-id). An entry is an emitter, an effect model (its BRRES), or both; empty slots are left out.
The banks' models stay as model assets (`Effects/<owner>/effect models`). The catalogue is `engine/games/brawl/brawl_assets_fx.c`
with notes in `data/assets/brawl/effects.roles`.

They are grouped `Effects/<owner>/<what>`. The owner comes from the bank's folder (`System`, `Fighters/<name>`, `.../Final Smash`,
`Fighters/Kirby/copy abilities/<name>`, `Items/...`, `Stages/<stage>`, `Subspace Emissary/...`, `Minigames/<name>`); the "what" from
what spawns the entry:

| Source | What it gives | Evidence |
|---|---|---|
| The fighters' movesets (`Fit<Name>.pac`) | every subaction's threads and every action's entry and exit script, walked through calls and gotos: a module-11 command names the graphic; the motion name says the move | traced |
| The same archives scanned | module-11 events the walk does not reach (the articles' tables) | traced to the archive |
| Fighter.pac's common actions, Kirby's copies, the Subspace enemies' archives | the same scan | traced |
| Our code (`effects.roles` `code` lines) | hit sparks by element, victims' body effects, the KO burst, the shield, the freeze | traced, the game function cited |
| The shared bank's item effects, the effect's name, a copy of an earlier entry | items; kind words (`Hit`, `Smoke`, `Shot`...); repeated table entries | inferred |
| Nothing | `not yet understood` | unknown |

Bank tables are padded with repeats of earlier entries; join them before counting what is understood.

**Graphic file numbers.** A script names a bank by number. Our code knows 0 (ef_common), ftKind + 1 (the fighters'), 0xB2 (ef_prim) and
0x103 (ef_advcommon). The index learns the rest from who uses them (inferred, said in each entry's note): a fighter's Final Smash bank
from its `Fit<Name>Final.pac`, a Kirby copy's from its `FitKirby<Name>.pac` scripts, an enemy's own bank from the number its scripts use
most. `effects.roles` `file` lines add the remaining Kirby copies and the Pokemon Trainer's Final Smash. `SM_ASSETS_FXLOG=1` prints
what was learned and the numbers no bank answers to.

#### Replay

`effect_replay` plays an entry with Brawl's match code: `engine/frontend/app/asset_brawl_fx.c` keeps its own `BrawlVfx` (brawl_vfx.h)
and drives it with no World. `brawl_vfx_play` starts the entry at the viewer's origin with no owner (facing right, scale 1): its root
emitter, RE3D emitters and model, as a match does. Seeking resets and re-steps from frame 0 (`brawl_vfx_reset`), so a frame is the same
picture however it was reached. The clip is the replay (length measured once at load, at most 300 frames, endless ones say so); the
lighting presets light effect models; thumbnails are the fully formed frame; no sound. `assetshot --game brawl --measure` prints
every effect's length and peak.

Gaps (presentation only): a few model-only entries whose model our reader refuses (divergence brawl.art.effects-partial) and stage /
area entries whose emitter is not in their REFF start nothing; owner-dependent placement (attached to a bone, scaled by the owner) and
weapon trails are not replayed; what stage, item and assist-trophy code spawns is not followed.

### Lessons (Brawl)

- **A graphic file number is learned from who uses it.** The Final Smash and Kirby copy banks have no number in our code; the fighter's
  own archive holds the bank and its scripts use the number.
- **The stage modules' createObj is the cheapest traced source.** One linear scan of a module's relocated code gives every ground's
  model index, node and task name.
- **The browser catches swapped roles.** Yoshi's Island's `grCrayonStatic` is the background board and `grCrayonSeason` the main stage;
  Corneria's `grDxCorneriaTPBase` is the Pokemon Trainer's stand. Name-based first guesses got these wrong.

### Tests

`brawl_assets` checks the counts, Battlefield's three platforms traced to st_battle.rel and the collision, Final Destination's
`grFinalStage`, the Goomba as enemy kind 0 with its motions, stable ids, the Subspace coverage (under 1% of level meshes not
understood, a door's position, a terrain note listing its Goombas) and the effects (the normal hit spark, Fox's blaster shot, the
Primid's rush). `brawl_adventure_test` reads every level's placement records. `app_asset_draw_brawl` and `app_asset_effects_brawl`
draw and replay assets by id.

## Smash 4

- Catalogue `engine/games/sm4sh/sm4sh_assets.[ch]` (sm4shrender, GL-free) with role files in `data/assets/sm4sh/`; provider
  `engine/frontend/app/asset_sm4sh.c`; `sm4sh_stage_set_import` in sm4sh_model.c imports one model folder alone (a stage set, a menu
  model) with each part's VBN bone kept so a bone's subtree can draw alone; `sm4sh_fighter_model_import("item:<category>/<name>/<part>")`
  loads any item's model.

Smash 4's stage code is native and not read, so roles come from each stage folder's own data:

- **Collision files name the sets.** Every LVD entry (`param/*.lvd`) carries a subname and a bone field. A collision that moves with a
  model names its set and the VBN bone that carries it. Damage shapes (`Damager*`, `Damagee*`), item spawners and enemy generators name
  sets the same way. A set a collision names is traced: drop-through makes a platform, an animated set moving ground, else ground.
- **Splitting.** A bone with a collision of its own, in a set holding more than that bone's meshes, becomes an asset
  (`model/<set>/<bone>`): Orbital Gate Assault's Arwings, the Master Fortress's platforms, Midgar's rings.
- **Joining.** A set's animation (`animation/<set>/<set>.omo`) is its clip. `effect/effect_locator.xmb` names the set each locator
  effect spawns on; the set's note lists them. The layouts a set is used in and whether the match's renderer hides it at rest join the
  note.
- **Inferred from the data**, with the reason in the reference: a set whose bounding sphere sits on an unclaimed collision is that
  collision's ground or platform; a sphere tens of thousands of units across is a sky; past 1500 units a backdrop; behind the
  playfield, scenery; an animated set nothing names, animated scenery; a blend-buffer set, a render helper. Anything else near the
  playfield and static is "not yet understood". A stage folder can hold more than its stage (Final Destination's holds the Master
  Fortress), so a collision file not named `<Stage>_NN.lvd` says which other battle a set belongs to.
- **Role files.** `data/assets/sm4sh/<kind>_<Stage>.roles` override and name:
  ```
  stage <display name>
  part <set name prefix, without stc_/dyr_/dys_> | <subgroup> | <note>      (joins sets into a part of the stage)
  set <set> | <category> | <role name> | <traced|inferred|unknown> | <ref> | <note>
  bone <set> <bone> | <category> | <role name> | <evidence> | <ref> | <note>
  ```
  `folders.roles` names folders the game's stage names don't cover (Final Smash scenes, mode stages).
- **Effects.** Each emitter set of a stage's `effect/*.ptcl` (an "EFTF" bank, read by `sm4sh_ptcl_sets`) is an effect asset: traced
  where the locator places it, inferred where the stage's native code must spawn it. `effect_replay` plays the set with Smash 4's
  effect layer (`sm4sh_vfx.h` Sm4shFxReplay, research/sm4sh/effects.md §5). The fighters' and the common bank are not catalogued.
- **Items** are traced by the archive's category folders (item/common, item/melee, assist, pokemon, etc): `c00` of each part, its
  motion pack's animations as clips. **Menus**, Smash Run's board and the shared effect models are inferred from their folders.

Groups: Stages (versus stages and Omega forms, bone pieces, stage emitter sets), Mode stages (stage/other), Final Smash scenes
(stage/final), Items, Menus / Smash Run / common effect models, Trophies. Most stage bodies are inferred, since few stages name their
static ground in a collision file.

**Known gaps:** the inferred ground match is loose (Battlefield's grass and neon trim count as ground; Delfino Plaza's tour platforms
are animated scenery); hazards driven by native code are named by no data file; no replay for fighter effects; item costumes past
c00 are not listed; menus are inferred from folder names.

Tests: `sm4sh_assets` (counts, Mushroom Kingdom U's moving block and an Orbital Gate Assault Arwing traced to their collision files,
the icicle's break effect placed by the locator, re-index and cache round trip) and `app_asset_draw_sm4sh`.

### Lessons (Smash 4)

- **Bound the "this is the ground" match.** Matching a set's sphere to any collision under it labelled render helpers and far scenery
  as ground. It now needs the sphere's radius within half a collision's width of that width and its centre over it, and blend-buffer
  sets are taken out first.

## Ultimate

- Catalogue `engine/games/ultimate/ult_assets.[ch]` (ultimaterender, GL-free); provider `engine/frontend/app/asset_ult.c` (a set or a
  piece's meshes imported with the stage materials by `ult_stage_set_import`, posed by `ult_model_clip_palettes`, a stage effect handle
  replayed through `ult_vfx_replay_stage`); role files `data/assets/ultimate/*.roles` (`stages.roles`: every stage folder's display
  name and kind; one file per researched stage: `set <folder>/<form> <set> | <category> | <role name> | <evidence> | <ref> | <note>`).

### Listing a 17 GB archive cheaply

The catalogue never walks the whole archive. One search for every file named `model.numdlb` returns each with its parent directory,
and the label list names every parent: that is the list of model folders. The small files the roles read (each set's `model.numdlb` and
`model.xmb`, each stage form's collision, the stage `.stdat` files, effect locators, and four tables: `ui_item_db`, `ui_stage_db`,
`ui_spirits_battle_db`, `spirits_campaign_resource_param`) are extracted in one batch into a scratch folder, read, and removed. The
catalogue (about 3 MB of text, one line per asset) then comes from the import cache in milliseconds; nothing is decoded until a
thumbnail or the viewer asks.

### How a stage set's role is found

A stage is a folder of model sets (`stage/<folder>/<form>/model/<set>`, form `normal` or `battle`), each its own model with its own
clip (`motion/<set>/<set>_00.nuanmb`). In order:

1. **The role files** (traced, with a claim): the sets the stage renderer draws for the stages it imports (`ult_model.c` kStages).
2. **The collision** (traced): an lvd object whose dynamic name is the set follows it (`ult_stage_dyn.c`, claim
   `ult.stage.dynamic-collision`). A collision (`COL_*`) makes the set a platform. A dynamic name `<set>__<Instance>__` follows one bone:
   the set is split, each instance an asset (`model/<set>/inst/<Instance>`) and the set the carrier.
3. **The stage's param file** (traced): a key of `normal/param/<folder>.stdat` naming the set decides the category
   (`landscape_*_models` and `bg` a backdrop, `guest` a visitor, `floor` / `lift` a platform, `gimmick` a hazard).
4. **The set's name** (inferred): prefixes (`stc_` static, `dyr_` / `dys_` dynamic) and words (`bg`, `far`, `sky`, `ashiba`, `floating`,
   `shadow`, `light`, `effect`, ...). `transition_temporary` is a placeholder every stage folder has.
5. **model.xmb** (inferred): `poison`, `draw_range` and `stage_transition_type` separate the playing field from the far layers.
6. Otherwise not yet understood; the note keeps the prefix and the xmb fields.

Every set's note also joins its clip, the effects its stage's locators place on it, the lvd objects that follow it and the param keys
that name it.

### Stage effects

Each handle of a stage's package (`effect/stage/<folder>/ef_<folder>.eff`) is an asset under the stage's `stage effects` group,
traced to the package, with the effect locators that place it (`normal/effect/effect_locator.xmb`: type 1 plays when the stage
starts). `effect_replay` draws it as the game places it, at every locator naming it.

### World of Light

Its own top-level group: the adventure map's models, roled by the map's resource table (traced: backdrops per map, objects at map
spots grouped by kind, rides, the fog of war, whose far model is split into one asset per covered area); the boss stages and Spirit
Board stage roled as stages; and each stage's spirit-battle floor models (inferred match of folder name to the battle's stage attribute).

### Items and the rest

Items, Assist Trophies and Poke Ball Pokemon are named and grouped by `ui_item_db.prc` (traced); item folders the list doesn't name
are inferred. Bosses, enemies, the Final Smash scenes and the effects' own models are grouped by folder (inferred). Fighters and Mii
costumes are not catalogued, and there are no trophies. An item's, boss's or enemy's model takes its motion folder's animations as
clips, posed on request.

### Effects

Every handle of every effect package (the stages' and the others, `effect/<kind>/<owner>/ef_<owner>.eff`) is an asset:
`ultimate:effect/<kind>/<owner>#handle/<NAME>` (`ultimate:effect/fighter/mario#handle/MARIO_FB_BULLET_R`), the handle's own name.
The catalogue is `engine/games/ultimate/ult_assets_fx.c`. Groups are `Effects/<owner>/<what>`, from what asks for each handle, in order:

| Source | What it gives | Evidence |
|---|---|---|
| The move scripts (read mechanically from the game's compiled script code) | a script whose `EFFECT*`, `FOOT_EFFECT`, `LANDING_EFFECT`, `DOWN_EFFECT` or `EffectModule::req*` call names the handle's hash40; the script's name says the move | traced |
| Our effect layer (`data/assets/ultimate/effects_native.roles`, generated from `engine/games/ultimate/ult_vfx*` by `tools/assets/ult_fx_roles_gen.py`) | a handle ult_vfx asks for by name: hit sets by collision attribute, house events, status requests, weapon effects | traced, each rule has its claim |
| The handle's name | hit sparks, dust, shield, KO, an item's or boss's attack, projectiles, trails, auras | inferred |
| Nothing | `Effects/<owner>/not yet understood` | unknown |

Scripts keep only their names' hash40s; the names are recovered as labels (candidates `effect_<word>` built from the label list's
words and the animation file names; a candidate is kept only when its hash40 equals the script's, so a label can be missing but never
wrong). Handles asked for only by scripts whose name is not a label group under "moves (script names not known)".

**Replay.** `effect_replay` plays any handle through the evaluator's public entries (`asset_ult.c`): a stage's with
`ult_vfx_replay_stage`, any other with `ult_vfx_replay` (ult_vfx.h): the handle's emitter set drawn as a placed-once request at the
viewer's origin with no owner, facing right, `frame` frames after the request. The evaluator computes a particle from its age, so a
frame is the same picture however it was reached: scrubbing, HOME and loops are exact. Each effect is measured once at load (stepped
from 0 to its end, at most 300 frames; its fully formed frame is the one with the most drawn vertices, used for thumbnails). No sound.
`assetshot --game ultimate --measure` prints each effect's length, peak frame and drawn vertices.

Gaps (presentation only): owner-dependent effects (following a joint, the shield's damage sets, sword trails, colour flashes, the
request's size, rate and colour) play without them; item, Assist Trophy and boss effects are not traced because their scripts are not
extracted; handles only the fighters' native status code asks for are traced only where our effect layer asks for them.

### Known gaps

- A set's clip is taken to be `<set>_00.nuanmb` (the stage loader's rule).
- Spot objects are listed once per model, not per map spot.
- The battle form's sets have no collision binding of their own here; they are roled by name and model.xmb.
- Menus are not catalogued: Ultimate's menus are 2D layouts the UI art importers draw.
- Thumbnails show a set at its rest pose with a neutral light, without the stage's light set, fog or colour grading.

### Tests

- `ultimate_assets` (needs the archive and the label list): counts, known roles traced to the data (Smashville's platform to
  `xvillage00.lvd`, Final Destination's ring to its claim, the light realm's backdrop to the resource table, the Bob-omb to
  `ui_item_db`, ...), re-index and cache round trip, no duplicate ids, a set and a piece of each kind load, plus the effects per owner
  and five traced roles.
- `app_asset_draw_ult` and `app_asset_effects_ultimate`: draw and replay known assets by id (`ultimate:stage/end/normal#model/ring_set`,
  `SYS_HIT_NORMAL`, `MARIO_FB_BULLET_R`, Final Destination's swirl).

### Lessons (Ultimate)

- **The scripts name effects by hash; the hash names the script back.** Every motion's animation file name is in the label list, so
  `c00attackairf.nuanmb` gives the candidate `effect_attackairf`.
- **A stateless evaluator makes the replay free.** Particles are a function of their age: scrubbing back costs the same as playing.
- **The archive lists itself.** Walking it folder by folder takes minutes; one search for a file name gives every folder holding it,
  and guessing small files in one batch costs seconds because a miss is a hash lookup. Never feed such guesses through `ult_fs_fetch`,
  which would remember each miss in the shared extraction cache.
- **A field's value is not its meaning.** model.xmb's `draw_range 2` looked like "sky" on the first stages checked; Big Blue's battle
  form showed its racing cars there. The rule says only "a far layer". Contact sheets caught this, not the counts.
- **Param files name sets as text too.** `landscape_<world>_models` hold `model_name` strings, not hash40s; an entry's own name (a
  guest's `nid`) is the context that says what the set is.
