# smashengine — Architecture

How the engine is built. The design was derived from surveys of the five games in `research/survey/`
(`ssb64.md`, `melee.md`, `brawl.md`, `sm4sh_ultimate.md`), cited below as [64], [M], [B] and [U]
(Smash 4 and Ultimate). Goals and accuracy rules are in DESIGN.md.

## 0. What the surveys say, in one paragraph

The five games are far more alike than their code is:
- **Pipeline.** Every one runs the frame **phase-major**: each phase finishes for every object
  before the next starts. Every one **detects all hits before resolving any**, so trades are
  symmetric in all five.
- **States and scripts.** Every one splits a fighter into **state logic** (code: interrupts,
  physics, collision policy) and **move scripts** (data: hitboxes, flags, timing) that run on an
  **animation-frame clock** scaled by the animation's playback rate.
- **Geometry.** Every one uses **swept-sphere hitboxes on bones**, stages made of **line segments
  with floor/wall/ceiling/platform/ledge flags**, and a **diamond** for environment collision.
- **Knockback.** Every one uses the same formula *family*.

From Brawl on the games even share an architecture: a fighter is a set of modules, its velocity is a
sum of named "energies", a status declares its situation, velocity preset and edge behaviour, and
interrupts are named gates that scripts switch on and off. 64 and Melee are the same design written
as flat structs.

The differences are real but **local**: formula shapes and constants, input interpretation, how the
collision diamond is built, per-state edge rules, which interrupts exist and in what order, and a few
ordering policies (grab vs. hit, aerial clanks). So the engine has
- **one core** that owns the concepts every game shares;
- **one rules module per game** that fills in the differences through narrow, explicit interfaces;
- **importers** that turn each game's data into shared formats.

## 1. Layers

```
engine/core/            shared concepts, no game knowledge
engine/games/<game>/    rules + common-state library + tuning data + character code
engine/games/shared/    character code shared by a lineage's games (Smash 4 + Ultimate), run through each
                        game's module ops with its own data (research/crossgame.md §16)
engine/frontend/        session, import, app, UI (FRONTEND.md); engine/session/ netplay; engine/render, audio, fx
tools/, probes/         importers and tools; emulator probes and trace comparison
```

A **game module** (`GameModule`) is four things:
1. **Rules**: formulas and policies, behind the interfaces in §4.
2. **A common-state library**: that game's Wait, Dash, Jump, Shield, EscapeAir, DamageFly, CliffCatch
   and so on, built from core helpers and written once per game.
3. **Tuning data**: the game's global constants (64's code constants, Melee's `PlCo.dat`, Brawl's
   global params, Ultimate's `common.prc`), loaded as a typed parameter set.
4. **Character code**: specials and anything a character does that data can't express.

A **character** is data from its game's importer (attributes, skeleton, animations, move scripts,
hurtboxes, collision-diamond description, article definitions) plus its code, written against the core
API. It runs under its own game's module, including in mixed matches (§6).

## 2. The core

### 2.1 Entities

There is one entity type for everything simulated: fighters, articles and projectiles, items, and
stage objects. An entity is a set of **components**; each kind uses only the ones it needs:

| Component | Owns |
|---|---|
| Posture | position, previous position, facing (±1), rotation, scale |
| Situation | ground / air / ledge, current floor segment, jump and airdodge counters |
| Kinetics | named velocity channels (§2.3) |
| Body | environment-collision diamond provider, ledge-grab boxes, edge policy |
| Skeleton + Animator | bones, current clip, frame, rate, root-motion bones |
| Scripts | move-script threads (§2.5) |
| Attacks | active hitboxes, hit groups, per-victim records |
| Hurt | hurtbox set, body state (normal / intangible / invincible), armor |
| Shield | health, stun, reflect/absorb volumes |
| Damage | percent, hitlag, hitstun, launch state, staling queue |
| Vars | typed variables, instance- or state-scoped, with keep masks (§2.4) |
| StateMachine | current state, state time, pending transition |
| Link | owner / parent / children (articles; a player's bodies are §2.9) |

Game-specific extension state (Kirby's copy ability, Steve's materials) goes in a per-character block.

**Storage.** All sim state lives in one arena and is addressed by **handles, not pointers**, so a
snapshot is a memcpy that is valid anywhere. Function pointers only point at static code.

- **`World`** (`engine/core/sm_world.h`) is the sim state and nothing else: a fixed-size POD with no
  pointers. It holds the tick, the RNG streams, the match rules, the stage's moving parts
  (`StageState`) and the entity array, last.
- **`MatchAssets`** (`sm_assets.h`) holds what the sim reads but never changes: the match's game
  modules, characters, clips, scripts, stage geometry and each game's imported data (its big-endian
  `DataArena`). It is built at match setup, before tick 0, and is immutable after that. Entities name
  its contents by handle (`GameId`, `CharId`, `ClipId`, `ScriptId`); game data in its own format is
  addressed by `DataAddr`, an arena offset. Builders load in a fixed order, so the same game data gives
  the same bytes and `match_assets_hash` is a content hash.
- **`Sim`** (`sm_sim.h`) is a `World` plus its step context: the assets, the oracle source (test
  harnesses only), the cosmetic event sink and diagnostics. The interface the session drives is
  `sim_init`, `sim_state_size`, `sim_save`, `sim_load`, `sim_step_pads` and `sim_checksum`. A snapshot
  is the `World` up to the match's entity cap; it loads on any machine and its word-wise checksum
  agrees everywhere.
- **Spawned entities** (projectiles, items, articles) use the same array. `world_spawn` takes the
  lowest free slot below the match's entity cap, `world_despawn` zeroes it to `SM_KIND_NONE`, and
  phases skip empty slots. An owner is an `EntityHandle` (slot | generation << 8; the generation is
  bumped on reuse so a stale handle fails to resolve). Spawned entities run each phase after the
  fighters, in slot order. The frontend's cap (`SM_MAX_ENTITIES`, 32) is eight fighter bodies (two a
  player, §2.9) plus `FSESSION_ITEM_SLOTS` (24) item slots. Everything in the frontend that means "a
  player" takes fighter bodies only, and a hit by an article scores for its owner through `Link.owner`.

**The rollback contract.** The session re-runs any tick it predicted wrong, so every game module
obeys these rules:
1. **No mutable statics in sim code.** All state `world_step` reads or writes is in `World`.
   `game_ext` stays POD with no pointers, and each game asserts its size. One-shot diagnostics use
   `sim_warn_once`. Loader globals belong to match setup only; after it, a sim read of them aborts.
2. **No I/O and no allocation in a step.** Assets come from `MatchAssets` by handle; nothing loads
   lazily.
3. **Cosmetic effects are events.** Effects, sounds and rumble leave through `sim_emit`, keyed by
   (tick, entity, seq). A resim re-emits them with the same keys; the presentation layer confirms,
   dedupes or cancels them and the sim never reads them back (`au_fx.h`, `engine/fx/vfx.h`). The
   presentation may also derive events from the World after a step under keys the sim never uses
   (`engine/fx/vfx_house.h`).
4. **Randomness lives in `World`.** Gameplay draws go through `rng_gameplay`, cosmetic draws through
   `rng_cosmetic`, both in `World.rng`.
5. **Test feeds rewind themselves.** Oracle feeds are harness state outside the World; a harness
   rewinds them when it restores a snapshot.

`sm_harness` checks the contract on every trace scenario. `--rollback-fuzz N SEED` saves, steps 1–8
ticks ahead and restores, N times; every resimulated tick's checksum and trace record must match the
speculative run, and the trace written must be byte-identical to the plain run. `--snapshot-test`
loads each tick's snapshot into a second `Sim` at another address, and `--snapshot-out`/`--snapshot-in`
carry one across processes. A `static` added to a sim path makes the fuzz fail.

#### Projectile interface (`engine/core/sm_article.h`)

Every game's projectiles and articles are `SM_KIND_ARTICLE` entities made by `article_spawn`. What the
games share lives in the core, so the frontend and the cross-game layer (§6) can handle any game's
projectile; what differs stays with the game that owns the article.

- **`Entity.art` (`Article`)**: the game's own `kind` and trace `id`, the shared flags (`SM_ARTF_*`),
  the `spawner`, `credit` (the fighter its hits score for), the life timer, `hitlag`, and this frame's
  outcomes (`SM_AOUT_*`: hit, shield, bounce, clank, reflect, absorb, stage) with the reflector.
- **Ownership** is `Link.owner`. Detection only *records* a reflect; the article's game applies it in
  its Resolve (`article_take_reflect` → `article_hand_over`): owner and credit become the reflector's,
  the spawner stays. `hitlog_add` stamps every contact with `HitEvent.owner`, so a hit still scores for
  the right fighter after the article is gone.
- **Reflect / absorb volumes** are `Hits.reflect` (`Reflector`: mode, bone, offset, radius, damage and
  speed multipliers, max damage, keep-owner).
- **Per-game code** hangs off `GameModule.article` (`ArticleRules`): the destroy path and the entry
  points for interactions detected elsewhere (reflect, absorb, clank). The article's physics, stage
  collision, hitbox placement and interaction order are its game's, run through the same phases as its
  fighters. Hitboxes are core `Hitbox`es.
- **Projectile vs projectile**: `article_detect_articles` pairs articles in spawn order whose credits
  differ, with a game policy for which hitboxes may meet.

The shared flags and what each game calls them are the input to the cross-game interaction: an article
of game A meets a reflector of game B by A's flags and B's `Reflector`, and A's `ArticleRules.reflect`
applies it in A's terms.

| Shared flag | Meaning |
|---|---|
| `PROJECTILE` | flies, hits and ends |
| `REFLECTABLE` | a reflector turns it and takes it over |
| `ABSORBABLE` | an absorber eats it |
| `SHIELDABLE` | a shield stops it |
| `SHIELD_BOUNCE` | a shield deflects it (64: airborne, angle < 135°; Melee: an ItemAttr bit) |
| `CLANK_FIGHTER` / `CLANK_ARTICLE` | meets fighters' / other projectiles' hitboxes |
| `PIERCE` | a hit doesn't end it |
| `STAGE_END` | the stage ends it |
| `FIGHTER_HITLAG` | its hits give it hitlag (Melee's ItemAttr only) |

Reflector shapes are each a sphere on a bone, with game-specific offset, radius, damage and speed
multipliers and a max damage; where a game passes a life multiplier, the article's game applies it in
its reflect handler. Brawl's articles (`brawl_article.c`) run the fighter data's article scripts through
the same PSA interpreter with a small status table per article kind; only Fox's blaster and bullet are
defined.

### 2.2 The frame

The frame is a fixed list of **global phases**. Each runs over all entities in a deterministic order
(by kind, then spawn order) before the next phase starts:

1. **Tick**: hitlag and timer countdowns.
2. **Act**: per-entity logic: latch input, advance animation, run scripts, run state update and
   interrupts. The **order inside Act comes from the rules module**: 64 latches input before
   animating, Melee animates and runs scripts before reading input. A game may split Act into
   sub-passes (`GameModule.act_passes` / `act_pass`) that run phase-major; Melee uses three (hitlag;
   animation, timers and state update; input and interrupts).
3. **Move**: kinetics sum, integration, platform carry.
4. **Collide**: environment collision and ground/air transitions.
5. **Place**: bone transforms, then world positions for hurtboxes, hitboxes and ledge boxes.
6. **Grab**: grab detection and immediate resolution. Whether grabs beat hits is a rules policy:
   grab first in Melee, hit first in Smash 4/Ultimate.
7. **Detect**: every hitbox against every hurtbox, shield, hitbox (clank) and reflector. Results are
   **logged, never applied**.
8. **Resolve**: each entity applies its log through its rules' hit pipeline (§4.4) and enters hitlag
   or a reaction state.
9. **Late**: deferred cosmetic script events, camera and output.

A game that needs an extra pass declares it as a sub-step of one of these phases.

**List-order effects** stay opt-in. When two entities interact within one phase the result must not
depend on their order unless a game module deliberately asks for it (64's clank pairing, grab races).
Where a game settles a same-frame tie by that order ("port priority"), the tie site asks the core's
tiebreak helpers (`sm_tiebreak*`, `sm_ledge_tie`, `hit_first_contact`), so the match rule
`MatchRules.tiebreak` can keep the game's order (faithful) or draw randomly. `research/port_priority.md`
lists every site.

### 2.3 Kinetics: velocity as named channels

An entity's velocity is the **sum of enabled channels**. Each has a value (a 2D/3D vector or a
ground-scalar) and an update rule from the game: **control** (the stick), **gravity**, **motion**
(animation root motion), **knockback**, **ground** (scalar along the floor), **jostle** (body push),
**shield-push** / **attacker-push**, **platform** carry, **wind**, and extra channels a game or
character adds.

This is Brawl's and Ultimate's model directly; 64's and Melee's split velocity fields are fixed subsets
of it. Momentum canceling, "knockback decays while gravity builds" and "a special zeroes only self
velocity" fall out naturally. A state picks a **kinetic preset**: which channels are live and with which
parameters. Presets are data per game.

### 2.4 States

A state is a **declarative record plus optional hooks**:

- **Identity**: a core vocabulary id (Wait, Walk, Dash, Run, Turn, JumpSquat, Jump, Fall, Landing,
  Attack…, Guard…, EscapeAir, Damage…, Cliff…) or a character-specific id. Each game module maps it to
  the game's native id for traces.
- **Declared**: situation (ground / air), kinetic preset, edge policy (run off, teeter or stop),
  ledge-grab check mode, variable keep masks (which state-scoped vars survive entry, plus fast-fall and
  hitboxes), the move (animation + scripts) and a move id for staling.
- **Hooks**, all optional: `enter`, `exit`, `update` (per frame, including end of animation),
  `interrupt`, `physics` (writes channels), `collide` (overrides the edge policy), `hitlag_update`
  (runs *instead of* update during hitlag; this is where SDI lives), `on_hit`, `on_damaged`,
  `on_shield_hit`, `lag_start`, `lag_end`.

**Interrupts are gates.** A state carries an **ordered list of candidate transitions**, each a named
gate (AttackAir, EscapeAir, Jump, Catch, Guard, Special, …) with a condition over interpreted input.
The order is the priority and is gameplay-relevant: in Melee dash beats turn; in Smash 4 special beats
shield beats attack. Scripts enable and disable gates by name or group (IASA is "enable the normal
group"; autocancel is a script-set flag the landing state reads). Buffering (Brawl's 10-frame buffer,
Ultimate's hold buffer, Melee's hitlag OR-accumulation) is an input-interpretation policy (§4.1), not a
state concern.

Each game module supplies its common-state library; a character inherits it and adds or overrides
states.

### 2.5 Move scripts

There is one **script VM** (`sm_script.h`) with:
- **A normalized instruction set** that importers translate each game's format into: flow
  (wait-relative, wait-absolute, wait-for-loop, loop, call, return, goto, if/switch), hitbox
  create/modify/clear, grab and throw boxes, body state, gate and flag control, variables, velocity and
  kinetic commands, ground/air and edge-mode set, article spawn, and cosmetic effects, sound and rumble.
- **Namespaced extension opcodes** per game for anything that doesn't normalize. Conditionals stay game
  ops because the conditions are the game's (Brawl's requirements, Smash 4's tests): the translator puts
  the branch target in the op and the game's `script_flow` hook returns it when taken. The VM owns the
  flow ops that need its state (yield, loop break, wait-for-loop released by a wrap the game reports).
  Two conditions are the VM's own because they read thread state: the **execute flag** (`SOP_IF_EXEC`
  skips a block unless the thread executes, i.e. isn't fast-forwarding; Ultimate's `is_excute`) and
  **script locals** (`SM_SCRIPT_LOCALS` = 8 values per thread that game ops store; `SOP_IF_LOCAL`
  compares one with a constant).
- **Threads.** Parallel threads per move, categorized game / effect / sound / expression as Ultimate
  does; 64's and Melee's single interleaved script splits into these at import. Only *game* threads
  affect the sim. Each game declares how many it uses, up to 8 per entity.
- **Timing** on the animation clock: `timer -= anim_rate`, with the negative remainder carried over. A
  **fast-forward mode** applies flags but skips cosmetics, for entering a move mid-animation.
- **The script→code channel** is state-scoped variables and gates, never direct struct pokes.

Brawl (`brawl_hit.c`, `brawl_guard.c`, `brawl_grab.c`, `brawl_damage.c`, `brawl_skel.c`,
`brawl_slope.c`) poses the model as NW4R does (T·Rz·Ry·Rx·S), blends from the old motion on a motion
change, and runs slope-contour leg IK; neither the blend nor the IK keeps bone state, both recompute
from the motion state. Throws play the thrower's animation on the thrown fighter. Hitlag freezes Act,
Move and Collide (only the controller and the status's execStop run); Place still runs.

### 2.6 Animation and bones

- **Clips** (`sm_anim.h`) are a shared skeletal format: per-bone translate/rotate/scale tracks. A track
  is either **segments** (the Hermite form SSB64's and Melee's curves reduce to) or **sampled**, one key
  per whole frame, linear between keys (Smash 4 and Ultimate). Their rotations are quaternions, kept as
  an `SM_CH_ROT_Q` track and played by normalised lerp the shorter way round, because converting to
  Euler angles and interpolating is wrong between frames. `BonePose` holds Euler XYZ or, with
  `SM_BONE_QUAT`, a quaternion; `anim_pose_rest/apply/blend` build and blend them. No libm: the only
  root is `sm_sqrtf`, the IEEE square root.
- **Root motion** comes from designated bones (64's and Brawl's TransN).
- **Bone world transforms are sim state.** Hurtboxes, hitboxes, the collision diamond and ledge boxes
  all read them.

### 2.7 Environment collision

- **Stage geometry** is a shared format: polylines of segments with a kind (floor, ceiling, left or
  right wall), flags (drop-through, ledge-left/right, no-walljump, super-soft) and a material.
  Segments are grouped into collision objects that can be bound to animated bones for moving platforms.
  Spawn points, respawn points, blast zones and camera bounds are included.
- **Body diamond providers**: **fixed** (64, Melee items); **bone-AABB with minimum size, padding and a
  pinned or locked bottom** (Melee; Brawl without the lock); **script/state-modified** (Smash 4 and
  Ultimate's rhombus).
- **Resolution.** The core has one swept-diamond resolver that sub-steps and handles walls, ceiling,
  floor, squeeze, edge policy and ledge sweep. Games parameterize it (step size 250 units in 64, 6 in
  Melee; test order, snap and ledge rules), or replace pieces through `EnvRules` hooks (§4.3).

### 2.8 Hits

- **Hitbox record** (`sm_hit.h`): the superset is Ultimate's: id, group, bone, offset, radius, shape
  (sphere or capsule), damage, angle (including Sakurai, radial and autolink specials), knockback
  growth/base/fixed values, element, multipliers (hitlag, SDI, shield damage, trip), rehit rate, flags
  (clank, reflectable, absorbable, direct, flinchless, no-hitlag), target situation/category/part masks
  and sound. Older games' hitboxes are this record with defaults.
- **Swept positions.** Hitboxes are swept from their previous to their current position; hurtboxes are
  not. Hurtboxes are a capsule (Melee and later) or a joint-space box (64); detection handles each pair.
- **Hit groups and per-victim records** are core; the rule for a "new group" is data.
- **Detection policies** belong to the rules module: clank thresholds (64's `damage − 10`), whether
  aerials clank against fighters, whether the winner can hit on the clank frame, grab-vs-hit priority.

State: `Entity.hit` (`Hits`) holds hitboxes with their per-victim `HitRecord`s, hurtboxes, `HitBody`
(body state, intangible/invincible timers), `ShieldState` and `StaleQueue`, so rollback copies it with
the entity. `World.hitlog` collects the tick's `HitEvent`s (contacts, then outcomes) and is cleared when
the step starts. Hitboxes move `SM_HB_OFF` → `NEW` (just made, not tested) → `FIRST` (tested as a point)
→ `SWEPT` (swept from `pos_prev`).

A game with `GameModule.hit` (`HitRules`) gets Place, Grab, Detect, Resolve and Late after Collide.
Detect is `hit_detect_victim` with the game's `HitDetect` (record counts, clank policy, shape and
decision hooks) and only logs. Resolve runs the game's `HitPipeline`: a list of `HitStage` functions
over a `HitCtx` gathered from the log. Later games plug in without core changes: Melee (capsules via
`hit_test_capsules`, grab before hits, grounded-only clanks), Brawl (a trip stage and knockback stacking
as extra stages), Smash 4/Ultimate (`hitbox_applies` masks, rehit timers, no-hit-on-clank for the
winner, rage, player count and shield-damage multipliers as stages).

Melee (`melee_hit.c`): Place is procCollPos after procAccessory (a held fighter follows its holder
there); Grab is ftColl_80078A2C; Detect is procAttackColl, ending with the knockback pick; Resolve is
procCollResolve; Late is procDynamics. **Hurt capsule ends are lazy**, as the game keeps them,
computed by the first test after procUpdate. **Bone dynamics** (`melee_dyn.c`) are spring chains (tails,
capes, hair) with collider spheres and floor checks, run in Late outside hitlag. Throws pin the thrown
fighter's XRotN to the thrower's TransN2 and retarget the thrown animation through the parts tables.

Melee character code lives in one `MeleeSpecials` row per fighter kind (`melee_ft_<name>.c`, found by
`melee_specials_for(kind)`): the special entries, the fighter's own motion states, overrides of common
states, and hooks where the game's common code switches on the kind. The game's per-state callbacks stay
ids; a fighter's own run through its row's `callback`. Struct layouts are generated from the decomp
(`melee_gen.py`).

### 2.9 Players and bodies

A **player** is a port: one input stream, one stock count, one HUD slot, one line of KO credit. A
player owns one or more **fighter bodies** (`engine/core/sm_player.h`).

- **`World.players[port]`** (`PlayerBodies`, POD, in every snapshot) holds the entity slot of each
  body, which one is **active**, and a follow ring (`FollowFrame[16]`: input, position, facing). Each
  body is an ordinary `SM_KIND_FIGHTER` entity whose `Fighter.port` is the player's; `Fighter.role` and
  `Fighter.body` say what it is. A match that registers no bodies behaves as before: every fighter is
  its port's only, active body.
- **Roles** (`SmBodyRole`): the *leader* (first body); a **partner**, a second body in play driven by
  the active body's delayed input, hit, damaged and KO'd on its own, its KO costing no stock; a
  **form**, another character of the player parked as `SM_KIND_DORMANT` (a kind every phase skips)
  until a swap makes it active; a **companion**, a body the character drives by its own code
  (Rosalina's Luma), in play, KO'd on its own, costing no stock and scoring for no one. Companions can
  use the core's kinematic helpers (`sm_companion.h`).
- **The active body** takes the pad, is what the HUD shows and costs a stock when KO'd.
  `player_set_active` swaps a form in; `player_next_form` is the next form in body order;
  `player_form_wake` is the common part of a swap (the form reset at the old body's place with its
  damage, jumps and input, made active).
- **Ownership stays explicit** for the frontend and the cross-game layer: a body's player is its
  `Fighter.port`; an article's is its owner's (`Link.owner`); a hit scores for the attacker's port
  whichever body dealt it; bodies of one player never hit each other.
- **Game hooks** (`GameModule`): `bodies(kind)` lists the other bodies a fighter brings (spawned right
  after it by `sim_start_match`); `own_follow` says the game moves its partners itself. Without it the
  **generic follow** (`players_follow_step`) gives each partner the active body's raw input
  `SM_FOLLOW_DELAY` (6) frames late while in sync (within 30 canonical units); farther, a stand-in pad
  walks or drifts it back. `own_bodies` says the game runs its partners' KOs itself (Melee). Otherwise
  the stock rules park a KO'd partner and bring it back with its leader's next stock, and a leader's KO
  takes a partner still in play along. `MatchRules.body_kos` counts partner KOs for credit.
- **Testbed**: `sim_add_partner(port)` gives any fighter a partner copy of itself (`MSLOT_PARTNER`;
  `--partner` in meleesim, smpeer and the app).
- **Rollback**: everything is in `World`; a snapshot of a full frontend match is about 805 KB. A
  companion's character is loaded from an article's own files under its fighter's folder, named
  `"<fighter>/<part>"` (Luma: `rosetta/tico`), with a kind past the game's fighter table.

The cases per game:

| Case | Melee | Brawl | Smash 4 | Ultimate |
|---|---|---|---|---|
| Ice Climbers (partner) | Nana: a CPU fighter that plays Popo's input queue back (own follow) | Nana on the generic follow | n/a | `nana` on the generic follow |
| Transform | Zelda ↔ Sheik (down B hands the player to the sleeping one) | Zelda ↔ Sheik at SpecialLw's end | separate fighters | separate fighters |
| Pokemon Trainer | n/a | Squirtle → Ivysaur → Charizard; no Trainer body | Charizard is a fighter | the same order; no Trainer body |
| Pyra ↔ Mythra | n/a | n/a | n/a | `eflame` ↔ `elight` |
| Companions | n/a | Olimar's Pikmin not simulated | Luma (`sm4sh_tico.c`) | Luma (`ult_tico.c`); Pikmin not simulated |

Brawl's and Ultimate's Nana follow, the Trainer himself, Pikmin and Brawl's final-smash forms are
approximated or not simulated; differences are recorded in each game's `divergences.toml`.

## 3. Data and formats (importer outputs)

All formats are versioned, little-endian and native. They are built into the import cache (§3.1) from
the user's own already-extracted game files; extracted assets may also be committed in the repo when needed.

- **Params.** Typed, named parameter sets: per-game globals, per-character attributes, per-move data.
  Names follow the game's own labels where they exist (Ultimate's hash40 labels, Melee's
  `ftCo_DatAttrs` field names). A game's schema lists every parameter its rules read.
- **Skeleton, clips, hurtbox set, diamond description, ledge boxes** per character.
- **Moves**: animation reference plus script threads in the normalized instruction set.
- **Stages**: geometry, bindings to animated parts, spawn points, blast zones, hazard entities (entity
  definitions plus code in the game module).
- **Render and audio assets** (tier 2): models, textures, sounds. Separate from sim data, so the sim
  can run headless.

### 3.1 The import cache (`engine/core/sm_cache.h`)

Every importer keeps what is slow to rebuild in one persistent cache.

**Root**, resolved once per process:
1. `--cache-dir DIR` (every tool and the app take it, via `sm_cache_arg`);
2. `$SM_CACHE_DIR`;
3. a packaged app, and every Windows build: the platform's per-user cache folder
   (`%LOCALAPPDATA%\smashengine\cache`, `~/Library/Application Support/smashengine/cache`,
   `$XDG_CACHE_HOME/smashengine` or `~/.cache/smashengine`);
4. otherwise (a build tree) the source tree's `cache/`.

`--no-cache` or `$SM_CACHE=off` turns the keyed entries off (cold timings, tests).

**Layout.** `<root>/<game>/<kind>/<item>.<hash>.smc` holds the keyed entries. Importers that write a
tree of their own keep it under `<root>/<game>/` too (`ultimate/arc`, `ultimate/labels`,
`ultimate/acmd`; `melee/`, `brawl/`, `sm4sh/`), using `sm_cache_default_dir`.

**Keys.** An entry is named by (game, kind, item, source, version). *Source* is the input's identity:
`sm_cache_fingerprint_file` gives the image's size plus a hash of sampled content, remembered by path,
size, mtime, device and inode (`ssb64_rom_source`, `melee_source`, `brawl_source`). *Version* is the
importer's output version: bump it whenever the stored bytes would change. A different disc or importer
never reads an old entry.

**Format and safety.** A 48-byte header (magic `SMC1`, format version, key hash, source, version,
payload length, payload hash), the key's name, then the payload. A read checks everything; a damaged or
stale entry is a miss, rebuilt and rewritten, never trusted. Writes go to a temp file and are renamed
over the entry, so two processes can build the same key at once and neither sees a partial file;
deterministic builds make the last rename hold the same bytes. There is no lock.

**API.** `sm_cache_get_or_build(key, build_fn, user, &bytes, &len, &hit, err, errlen)` returns a blob
from disk, else built by `build_fn` and stored; `sm_cache_get` and `sm_cache_put` are the two halves.
Render-side, `engine/render/rm_cache.h` provides `rm_model_*`, `rm_skin_*` and `rm_image_*` (keys also
carry the struct layout); `sm_stage_save/load` serialize a Stage in the MatchAssets format.

**What is cached.** Brawl's stage collision (a few KB parsed out of megabytes of archive) and the select
screen's art (`<game>/art`). Not cached: decoded models and whole MatchAssets, which are bigger than
their sources and decode faster from the extracted game files than they would read back. An importer
whose decoding is slower than its output reads back uses `rm_cache_model`.

**Determinism.** Rendering data never enters the World or a snapshot. What the sim reads comes from
byte-identical inputs, so MatchAssets built with the cache hash exactly as those built from the disc;
the `frontend_cache` test checks this with the cache off, cold, warm and after damaging entries.

**Tool.** `smcache` has `root`; `stats [GAME]` (entries per game and kind, stray temp files);
`clear [GAME[/KIND]]` (only `*.smc` and their temp files); `prewarm` (the roster's art and Brawl's
MatchAssets inputs); and `bench` (separate processes with no cache, cold, then warm, checking that the
three MatchAssets hashes agree).

## 4. The rules interface

Each game module implements these narrow interfaces, with a default where games agree. Every formula
states its **own rounding and truncation points**, because the shape of the formula differs between
games, not just its constants.

### 4.1 Input interpretation
Raw pad history → interpreted input: stick values after clamping and deadzones, "frames since crossed"
timers for smash and tap detection, button edges, the digital/analog trigger distinction, buffering.
- **64**: stick range ±80, tap counters.
- **Melee**: circle clamp, 0.2875 minimum, crossing timers, OR-accumulated during hitlag; UCF is an
  alternative policy.
- **Brawl**: 10-frame buffer with exceptions.
- **Ultimate**: command flags with lifetimes, hold buffer.

### 4.2 Movement rules
Per-channel update rules and constants: gravity and fast-fall (64 and Melee *set* fall speed instantly);
air drift (64 applies friction after acceleration; Ultimate uses add + mul·stick); friction (Melee
doubles traction above walk speed); landing (Melee converts air x-velocity into ground speed, which is
where wavedash comes from); jumps (velocity set vs. added; analog vs. digital height); knockback decay
(64: 1.7 per frame along the launch vector; Melee/Brawl: 0.051).

### 4.3 Collision parameters
Diamond provider choice and parameters, resolver parameters and ledge rules (intangibility on grab,
regrab lockout, occupancy / ledge trump, hang time).

Moving collision: a `StageObject` is placed by a translation and a linear part and can be switched off
(`SM_OBJ_OFF`); sweeps, projections and normals use the placed vertices. `StageState.game` is the
stage's game's own block, rolled back with the World. `GameModule.stage_step` runs the stage's frame
once per step between Act and Move. `EnvRules` adds optional hooks: `line_link` (links that change
during a match), `remap` (last frame's moves carried by each line's own movement, so a platform rising
into a body meets it) and `ground_cross_mid`.

Ledges: SSB64 uses the core's ledge probe (`EnvRules.ledge_reach`, `ledge_occupancy`). Melee replaces it
through `EnvRules.ledge`, a box swept after every airborne sub-step (`melee_env.c`), with the catch,
hang time, intangibility, options and occupancy as its own states (`melee_cliff.c`). Brawl tests for a
ledge once per frame after the core's air sweep (`brawl_cliff.c`). Smash 4 (`sm4sh_cliff.c`) catches in
its air statuses' own check after the ground correction; the trump, regrab lockout and catch
intangibility are status work.

KOs go through each game's own dead and revival states; the stock rules count the KO and hand the
fighter over through `GameModule.respawn`, leaving it alone while `GameModule.reviving` says so. The
last stock's KO puts the port out (`MatchRules.out`), except for games with `last_stock_ending` (Smash 4,
Ultimate), whose body stays in the game's own flow until its GAME! hook fires. A game with `ko_own`
(Smash 4, Ultimate) has its own KO check decide every side of the blast zone.

### 4.4 Hit pipeline
An ordered list of stages, each game supplying its own:
1. staling: queue depth, lookup rule, and whether it scales damage or only percent;
2. damage (with multipliers) and the knockback formula (weight as a multiplier in 64, `200/(w+100)`
   later);
3. multipliers: crouch cancel, rage, player count, armor;
4. hitlag attacker/victim: formula, electric ×1.5, caps;
5. hitstun: 64 `kb/1.875`, Melee/Brawl ×0.4, Ultimate adds balloon speed-up;
6. launch speed, decay and the gravity boost (Brawl);
7. DI / LSI / SDI / ASDI (64 has SDI only; Melee 18°·perp²);
8. tumble, tech and meteor-cancel rules;
9. shield: stun, damage, pushback, parry vs. powershield.

Brawl's tripping and knockback stacking are stages in the same pipeline. Most version-to-version changes
are a swapped constant or an added stage.

SSB64 (`ssb64_hit.c`) follows `ftMainProcParams`: shield health; then the first of damage, shield stun,
push-or-rebound and attacker hitlag; then hitlag for whichever ran. Staling, the knockback formula,
crouch and electric multipliers, hitstun and SDI sit inside those stages, each citing its decomp
function. Damage states, grabs and throws are in `ssb64_damage.c`, `ssb64_attack.c` and
`ssb64_guard.c`. Shared core pieces are `hit_knockback` (the family formula with per-game constants),
`hit_stale_factor` / `hit_stale_push` and the resolve driver (`hit_gather`, `hit_resolve`).

### 4.5 Timing and ordering policies
The order inside the Act phase (§2.2), grab vs. hit, clank rules, same-frame interrupt visibility, and
which timers freeze during hitlag (getting this wrong inverts mechanics).

### 4.6 Randomness
- **We don't simulate each game's RNG algorithm.** The engine has one RNG service. Every draw names its
  **purpose** (trip, DamageFlyRoll, random voice, …), and gameplay and cosmetic draws are separate
  streams.
- **In a trace test, gameplay draws are fed from the game** (§5.1): the probe logs every draw the real
  game makes and the engine consumes the logged value for the draw with the same purpose. Cosmetic draws
  that consume gameplay RNG in the original (64, Melee) simply go unconsumed; that coupling isn't
  reproduced.
- **In normal play** the gameplay stream is our own deterministic generator, seeded per match. Outcome
  distributions (trip rates and so on) come from the game's rules, not its generator.

## 5. Accuracy work per game

### 5.1 Oracle feeding: run the real game as a source of values

A test doesn't have to make the engine reproduce everything the game does at once. Any value that
crosses a **subsystem boundary** can be taken from the emulator trace instead of computed: RNG draws,
the interpreted input for a frame, a fighter's collision diamond, the knockback a hit produced, where
the environment-collision resolver put the fighter, an animation's root-motion delta. The engine runs
everything *else* for real, and the diff isolates the subsystem under test. This gives:
1. **Isolation.** A knockback bug can't hide behind a collision bug.
2. **Choosing what's approximated.** A subsystem we approximate can be fed in tests while the rest is
   held to DESIGN §2.1, so each approximation's cost is measured separately.
3. **Bring-up order.** A new game module can pass its first traces with most subsystems fed, then stop
   feeding them one at a time.

**Mechanism.** Every boundary is an **oracle point**: a named, typed hook
`oracle(entity, point, tick, &value)`. In normal play it's a no-op. In a test the harness serves the
recorded value, or fails if the engine asks for something the trace doesn't have. Points are declared by
the core and the game modules (`rng.gameplay`, `input.interpreted`, `ecb.shape`, `hit.knockback`,
`collide.result`, `hit.contacts`, …). A scenario lists which points are fed; everything else is checked.

Per-game feeds (`ssb64sim --feed`, `meleesim --feed`):
- `--feed hits` serves `hit.contacts`: each victim's detected contacts (hit, shield, clank, grab) come
  from the trace's events and resolution runs for real, isolating detection geometry from the pipeline.
  Melee's feed also marks the hurt capsules the game's loop would have reached.
- `--feed collide` serves each tick's collision result, skipping ticks where the fighter was launched.
- RNG draws are fed per call site (`rng.<site>`).

### 5.2 Scenarios, mapping, parameters

- **Unit of fidelity**: a trace scenario per mechanic, judged by DESIGN §2.1.
- **Mapping**: each game module exports a mapping from core state and fields to the game's native trace
  fields, so `tracediff` compares like with like.
- **Parameters** come from the importer, not hand-typed.

## 6. Mixed-game matches

Designed in `research/crossgame.md`. Each fighter keeps its own game's rules; hits between games cross
`engine/core/sm_xhit.[ch]`, the hit boundary.

- **Hits.** `hit_detect_victim` sends a pair of two games' fighters (or one game under
  `MatchRules.xg_loopback`, the harnesses' `--xg-loopback`) through `xg_detect_pair`. The **attacker's**
  game describes its hitboxes as `XHit`s (`GameModule.xg`, `XgRules.out`); the **victim's** game tests
  and takes them in (`test_shield`, `test_hurt`, `in`, `clank`) into its own per-frame damage state and
  computes the reaction (weight, tumble and DI are the victim's physics); the attacker's side comes back
  through `xg_back`. The frame's XHits are `World.xhits`, named by `HitEvent.xg`.
- **Articles** cross the same way (`XgRules.articles`): the article's game describes and records, the
  victim's reflector is tested before its shield and body, and `article_reflect` / `article_absorb` hand
  it over. Article against article goes through `xg_detect_articles` before Detect.
- **Grabs** cross through the grabber's game: `xg_grab_reach` (the victim's `capturable` / `test_grab`),
  `xg_capture` (applies `xgame.grab_priority` and puts the victim in its own captured pose). The pair is
  a hold in `World.xholds`: the held fighter skips Act, Move and Collide and is pinned to the grabber's
  hold point after Place; the holder's hits on it are pummels, a throw is an XHit the victim's game
  launches, and `xg_holds_step` runs the grab timer with the victim's mashing.
- **Stages.** A stage runs under its own game's stage rules (wind, platform carry). `EnvRules.line_link`
  / `remap` come from the stage's game, the rest from the fighter's (`sm_env.c`). Each fighter's game
  sees the stage through a `StageView` (`MatchAssets.view`): the stage in its own units, materials and
  raw line flags translated, and SSB64's polylines split for games that only know segments.
- **Ledges** cross games through `xg_ledge_taken` and `xg_ledge_catch`, keyed by the stage's own line
  (`xg_line_key`); body push through `xg_jostle_other`.
- **Units.** The canonical unit is the modern one, about 0.1 m, shared by Melee, Brawl, Smash 4 and
  Ultimate. Each game module declares its scale to it: 1.0 from Melee on, **1/30 for SSB64**
  (`sm_game_scale`). Positions, velocities and sizes convert at the boundary.
- **Shared phases**: Tick, Move, Collide, Place, Grab, Detect and Resolve are global; only Act is
  per-game internally. Ordering policies that disagree (grab vs. hit) need a match-level rule.

## 8. Decisions

1. **One parameterized environment-collision resolver**, split per game only when a trace forces it.
2. **Normalize scripts** for flow, hitboxes, gates, variables and velocity; everything else stays
   namespaced per game.
3. **Stage-level behaviour belongs to the stage's game.**
4. **Character code is C** against the core API.
5. **Canonical unit: the modern ~0.1 m unit**; SSB64 scales by 1/30.
6. **RNG and other hard-to-reproduce values are fed from the real game in tests** (§4.6, §5.1), not
   simulated.

### 8.1 One parameterized resolver

The core's swept-diamond resolver (§2.7) is parameterized by each game's `EnvRules`. A game gets its own
resolver code only when a trace shows the parameters can't express its behaviour; Melee's ledge sweep
and Smash 4's in-status catch are such cases, kept as hooks rather than forks of the resolver.
