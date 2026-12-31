# smashengine — Design

## 1. Goal

Put every Super Smash Bros. game under one engine: each game's mechanics recreated as
faithfully as we can measure, its characters and stages imported from the user's own
already-extracted game files, and all of it playable together.

Each game's rules are a **faithful reimplementation checked against the real game**, not a
"feel preset" over one superset state machine. Non-goals: original content, a general-purpose engine.

## 1.1 Priorities

How much accuracy each part of a game gets. §2.1 defines the measuring. This section decides
where it's applied.

| Tier | Standard | Covers |
|---|---|---|
| **1** | As close as possible, measured closely (§2.1 thresholds, core set) | Tier-1 fighters (below), including their projectiles and skeletons/animations (hurtboxes follow bones); base physics and mechanics; environment collision (ECB); **input processing** (stick deadzones and rounding, buffers, timing windows); stock/time rules; tournament-legal stages, **including their hazards and moving parts** |
| **2** | Match behaviour, may deviate slightly when that's better | The rest of the cast; graphics (models, effects); sound effects and audio cues; music; camera; other match rules (damage ratio, team attack, handicap) |
| **3** | May deviate a lot to save time or when better, if nothing breaks the game | Non-legal stages; items; assist trophies; gimmick modes (stamina, coin, etc.); CPU AI; minigames people speedrun (targets, home-run); data from mods |
| **Ours** | Designed by us, judged by feel and consistency (there's no original to match) | Cross-game interaction (§2); training mode; UI; netcode, replays |
| **Out** | — | Each game's own UI and netcode; single-player adventure modes; exact replication of mechanics added by mod code (Project+, HDR, Smash Remix) |

Also:
- **Designed mechanics that players disable are toggles, not deletions**, e.g. Brawl's tripping.
- **Input fixes that the community has standardised are adopted** as the less-glitchy behaviour
  (§2.1), e.g. Melee's UCF. Original hardware input lag is not reproduced.

### Target versions

The US version of each game, at the version its competitive scene plays:

| Game | Version | Notes |
|---|---|---|
| SSB64 | US (NTSC-U) 1.0 | Matches the decomp's default. The Japanese scene plays NTSC-J, which has real differences (US added one hitlag frame to every attack, 40% more Smash DI, 1.12× Mario and Luigi, and others). |
| Melee | NTSC 1.02 | |
| Brawl | NTSC | |
| Smash 4 | Wii U 1.1.7 | Final version; the current tier list is for it |
| Ultimate | Final patch (13.0.x) | The current tier list targets it |

### Tier-1 fighters

Rule: every character in the tiers that contain the game's top 8 on ssbwiki's current tier
list, so no tier gets cut in half. It's re-derived when a new list comes out. Tier status is per game: Fox is tier 1
in four games but tier 2 in Brawl. Partners a fighter can't exist without (transform partners, the second Ice
Climber) come along at the tier of the fighter that needs them.

| Game | List | Tier-1 fighters |
|---|---|---|
| SSB64 | 5th, 2026-09-06 | S: Pikachu · A: Yoshi, Kirby, Captain Falcon, Fox · B: Jigglypuff, Mario |
| Melee | 13th (PGstats), 2021-03-29 | S: Fox, Marth · A: Jigglypuff, Falco, Sheik · B+: Captain Falcon, Peach · B−: Ice Climbers, Pikachu, Yoshi, Samus, Luigi, Dr. Mario |
| Brawl | 8th (final, SBR), 2013-04-25 | SS: Meta Knight · S: Ice Climbers · A+: Olimar · A−: Diddy Kong, Marth, Snake, Falco · B: Pikachu |
| Smash 4 | 4th (1.1.7), 2017-12-11 | S: Bayonetta · A: Cloud, Diddy Kong, Sheik, Rosalina & Luma, Zero Suit Samus, Fox, Sonic, Mario, Mewtwo |
| Ultimate | UltRank 4th, 2026-05-06 | S+: Steve, Sonic, Snake, Mr. Game & Watch, R.O.B., Min Min, Kazuya · S−: Diddy Kong, Pyra/Mythra, Luigi, Peach/Daisy, Yoshi, Fox, Joker |

Carried along: Zelda (Melee, as Sheik's transform), Dark Samus (echo of Samus, not
tier-1 herself), and Daisy (echo of Peach, listed jointly). Several tier-1 fighters are also the engine's hardest
structural cases and will shape it early: Ice Climbers (two bodies, desyncs), Olimar (Pikmin
entities), Rosalina & Luma (a puppet), Pyra/Mythra (swapping), Steve (terrain and resources),
Kazuya (command inputs), Min Min (long-reach arms).

## 2. Architecture

See ARCHITECTURE.md for the built design; the principles are:

**Modular, well-written and general across games comes first.** Each game's code is a
*specification* we read, not structure we copy. We do not reproduce any game's object system,
allocation or struct layouts. We reproduce its *behaviour*, and traces judge it (§2.1).

- **Sim core** (`engine/core/`): one fighter model, one action-state machine, stage geometry,
  environment collision, hitboxes/hurtboxes and skeletal animation, shared by every game.
- **Rules modules** (`engine/games/<game>/`): only what genuinely differs per game, such as update
  order, formulas (knockback, hitstun, hitlag, DI), ledge/shield/input rules.
- **Shared fighter behaviour** (`engine/games/shared/`): a fighter's code written once for games of
  one lineage whose status code is the same program (Smash 4's MSC and Ultimate's lua), run by each
  game through its own module calls with its own data (research/crossgame.md §16).
- **Importers**: turn the game's own files into the common format in the import cache. Data-only
  mods are just different game files and go through the same path; code mods (Smash Remix assembly,
  Skyline plugins) can't be imported generically and would have to be ported by hand.
- **Probes** (`probes/<platform>/`): patched emulators (on a `probes` branch of each emulator) that
  play scripted inputs and log per-frame fighter state.

### Decisions

- **C11.**
- **Accuracy is a threshold, not bit-exactness** (§2.1). We take exactness when it costs
  nothing and never pay code complexity or runtime for it.
- **Our engine is deterministic with itself, always.** Replays and rollback netplay need the same
  inputs to give the same result on every machine and build. This is not traded away:
  - all sim math in plain `f32` with `-ffp-contract=off` (no compiler-chosen fused multiply-adds);
  - no libm in sim paths, because platform libms differ. We use our own trig, and the game's
    when porting it is free, as with libultra's `sinf`/`cosf`.
  - We do **not** emulate original hardware float behaviour that costs anything, e.g. Melee's
    PowerPC fused multiply-adds.
- **Mixed matches: each fighter keeps its own game's rules.** A Melee Fox runs Melee physics
  while an Ultimate Cloud runs Ultimate physics. Hits *between* games go through an interaction
  layer (ARCHITECTURE §6).
- **Assets may enter the repo.** Extracted game assets (models, textures, sounds, music, UI art
  and other game files) may be used, imported and committed in the repo whenever a task needs them.
  Importers build the import cache from the user's own files; its root is `$SM_CACHE_DIR` by
  default (ARCHITECTURE §3.1). Traces are numbers, not assets, so they are committed as test fixtures.

## 2.1 Accuracy standard

Traces are how we find bugs. They are not a target to match bit for bit. A test **scenario** is a scripted input
sequence: a move, a combo, a technique, a movement pattern. It passes when:

- **Exact fields match on every tick.** These are whole-frame quantities, cheap to get right, and what
  players feel: action state and the tick of every state change; hitlag, hitstun, landing lag,
  jumpsquat and intangibility frame counts; ground/air; jumps used; whether each hit connects;
  damage per hit (within 0.01 where the game stores percent as a float).
- **Continuous fields stay within tolerance**: velocities and knockback magnitude within 1%
  relative, launch angle within 0.5°, positions within a per-game absolute epsilon
  (game units differ), also allowing 1% of the distance travelled so long
  scenarios can drift slowly without failing.

A game is **accurate** when ≥99% of its scenarios pass **and** no scenario in the core set fails.
The core set is movement, frame data, shield, ledge, knockback/DI and tech. Every failing scenario is either fixed or
recorded as an accepted divergence in `research/<game>/divergences.toml`, with the reason.

Scenarios should avoid knife-edge setups, where a hit only connects by a hair or a ledge grab barely makes it.
Tolerance can legitimately flip those. If one is kept, it's marked `fragile`.

**Glitch policy.** We are aiming to be *less* glitchy than the originals, even at some cost to accuracy.
- **Keep** a quirk that follows from the game's rules as written and that players use:
  wavedashing, DACUS, chain grabs, edge-cancelling.
- **Drop** anything that depends on undefined behaviour, uninitialized memory or registers,
  memory layout, spawn/despawn ordering, or crashes. Luigi's cyclone state and Meta Knight
  vanishing during Brawl's Final Smash are examples. Dropping one is recorded as a divergence.
- When unsure, pick the less glitchy behaviour and record it.

## 3. Sources of truth

Ranked. A higher tier overrides a lower one, and a trace decides any conflict it can observe.

1. **Decomp source.** The SSB64 (VetriTheRetri/ssb-decomp-re) and Melee (doldecomp/melee) decomps are both **100% matched**. For these two games the decomp is the
   specification of behaviour and the formulas. Wikis only help us find our way around it. The Brawl decomp (doldecomp/brawl) is about 1% done
   and not useful yet.
2. **Emulator traces.** Show what the game really does, frame by frame. They are the only
   judge of fidelity for Brawl, 3DS/Wii U and Ultimate, and a regression check for 64 and Melee.
3. **The game's own data files.** Parameters, move scripts and hitbox tables extracted by our
   importers, so the numbers come straight from the game.
4. **Community research.** ssbwiki, Smashboards, independent wikis, and modding codebases: Project M/P+ code patches and
   BrawlCrate's move-script docs for Brawl, the Skyline/ARCropolis ecosystem for Ultimate.
   These are **claims to check**, never facts. This tier matters most for mechanics code in
   Brawl and later games, where data files have numbers but not logic.

### The claims ledger

`research/<game>/claims.toml` records every tier-3/4 statement we rely on, with a stable id, the statement,
the value or formula, its source (URL, `research/sources/` file, or decomp function) and a
status: `unverified | from-decomp | confirmed | contradicted`. A trace test lists the
claim ids it checks, so a failure points at the claim to distrust. The format is in
`research/README.md`.

## 4. Trace harness

The differential test:

1. **Boot straight into a scripted match.** The probe breaks on the game's scene switch,
   writes the match setup (fighters, stage, items off) into the game's own battle state and
   sets the next scene to the battle. There are no menus and no savestates, and from reset
   the global RNG stream is identical on every run. Our engine initializes from the state
   the emulator logs for the first traced tick. We never reimplement menus to reach a match.
2. **Scripted inputs.** An input script (per player, per game tick) is written into the game's
   own controller-state globals at the start of each game tick. This avoids depending on
   when the input plugin gets polled, so the emulator and our engine see identical inputs on
   identical ticks.
3. **Per-tick state log.** At a fixed point in each game tick (an execution breakpoint on the
   game's frame function, not the video interrupt), dump the fighter fields to JSONL, using
   struct layouts and symbol addresses taken from the decomp. `tools/ssb64_layout.py`
   generates those by compiling the decomp's headers for MIPS and reading the ELF of a
   matching build, so nothing is typed in by hand.
4. **Diff.** Our engine loads the same snapshot, plays the same inputs and writes the same
   JSONL. `tools/tracediff` reports the first differing tick and field.
5. **Oracle feeding** (ARCHITECTURE §5.1). Any value at a subsystem boundary (RNG draws, collision
   results, knockback, …) can be taken from the trace instead of computed. That isolates the
   subsystem under test and lets us choose deliberately what is approximated.

For 64 this uses mupen64plus's debugger API (`m64p_debugger.h`: RDRAM pointer, breakpoints,
per-instruction callback) from a small frontend we own (`probes/n64/`), so the stock
core stays unpatched.

## 5. Sequencing

Work goes **aspect by aspect across every game**, not game by game, so each engine difference is
met and unified once, with every version of it in view:

0. **Probes for every game** (mupen64plus for SSB64, Dolphin for Melee and Brawl, Cemu for
   Smash 4, a Switch probe for Ultimate) emitting the shared trace format (`probes/TRACE.md`).
1. **Movement**: ground and air movement states, kinetics, jumps, fast-fall, landing, and the
   stage collision it needs.
2. **Stage collision in depth**: edges, platforms, ledges, collision diamonds, moving parts.
3. **Hits**: hitboxes and hurtboxes, detection, the hit pipeline, hitlag, hitstun, DI.
4. **Defence**: shields, dodges, grabs and throws.
5. **Characters**: tier-1 casts (DESIGN §1.1), then the rest, then items and stages beyond the legal set.
6. **Mixed-game matches** once two games' fighters share the core end to end.

Importers for each game are grown alongside the aspect that first needs their data.

## 6. Open questions

- SSB64: forcing Final Destination through the VS battle scene crashes shortly after the scene
  starts; it probably needs setup that only the 1P game does. Traces use the eight VS stages.
- Smash 4: 1.1.7 differences from the base version that the tests catch (Mario's forward smash
  hitbox shape, shield-hit hitlag, shield damage and shieldstun) are recorded as observations
  (claims `sm4sh.v117.*`), not yet as formulas. Of the DLC fighters only Bayonetta has a test.
- Ultimate: Final Destination's floor is read from `battle_common.lvd` (claim `ult.stage.fd-floor`);
  which code picks that file is unread.
- 3DS is not in scope.

## Release branch

What the release does not include (the code is gone, not disabled):

- **Mod packs and Project+**: no fan-mod overlays on a game, no mod fighters, no Project+ variant
  of Brawl. Data-only mods are out of scope for the shipped game.
- **Smash Crusade** as a game.
- **The WebAssembly (browser) build** and its WebRTC transport.
- **The relay server and game-data streaming.** Rooms are peer to peer: a player's app hosts the
  room (`engine/session/hostrelay.c`) and the others join its address (docs/ONLINE.md). Nothing is
  sent between players but state (inputs, a spectator's snapshot, the room's content table); every
  player imports their own copy of each game they play. A game imported while in a room is used
  after leaving and rejoining.
- **Developer tools in packaged builds**: the `SM_DEV_TOOLS` CMake option (off in Release builds)
  leaves the studios, asset browser, trophy gallery, trailer shots, stage cycle, lab mode, demo
  drivers and the sims' diagnostic environment switches out (`engine/core/sm_devenv.h`;
  FRONTEND "Developer tools and the release build").

Hybrid fighters, spectating and cross-game matches stay in the code.
