# Steve (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry.
> Frame numbers are approximate; exact values come from the game files at port time.
> Engine kind: `pickel` (data/fighters.toml). Written 2026-10-04. Alex, Zombie and Enderman are
> costumes of the same fighter (below).
>
> **Steve is ported by hand from the game code** — `engine/games/ultimate/ult_ft_pickel.c` (his statuses),
> `ult_pickel_obj.c` (block, table, TNT, plate, minecart, anvil, blast), the core's runtime pieces
> (`research/crossgame.md` §15), claims `ult.pickel.*` in `research/ultimate/claims.toml` (read from
> vl.prc, groundconfig.prc, main and lua2cpp_pickel.nro via `tools/ultimate_lift.py`, so they outrank
> this page) and divergences `ult.pickel.*` in `research/ultimate/divergences.toml`.

## At a glance

Resource fighter: he **mines materials** with grounded neutral B, **crafts** better tools at a
**crafting table**, his normals use **tools that wear out**, and he **places blocks** that become
real stage collision anyone can stand on. Three more specials spend materials (Minecart, TNT) or
nothing (Elytra), and down air drops an **anvil** for iron. Porting is mostly state: seven material
counters, four tools × five tiers with durability, the crafting table object, and several items /
articles (block, TNT, pressure plate, minecart + rails, anvil, crafting table).

## What the engine has today vs not

(2026-10-10.) "ported" = the status code's rules and vl.prc's numbers; the notes say what is approximate.

| Feature | Status |
|---|---|
| Neutral B routing (ground → mine / craft / re-make table, air → Create Block) | ported (pre 0x91660) |
| Materials: 7 counters, caps, match-start amounts, iron top-up on revival | ported |
| Mining: fixed 100-entry tables, class frames × tool multiplier, tool wear 2.5 a dig | ported; the special_n1 swing as an upper-body partial over Wait / walking (either way: N1_WALK_BACK keeps the facing, ×0.6) / jumps; let go, the swing follows through; always the stage-common table (BF/FD forms only) (`ult.pickel.mining.partial`, divergence `ult.pickel.mining-approx`) |
| Jab, forward tilt, up tilt, neutral air, up air: the ATTACK variants | ported (2026-10-10, second pass): a sword (attack_s3_s) or axe (attack_hi3 / attack_air_hi_upper) swing as an upper-body partial over the movement status he's in, its game script's hitboxes; held past the cancel frame it swings again; walk / walk back / jump during it (`ult.pickel.attack-swing`) |
| Forward / back air | common ATTACK_AIR plus the attack_air_f/b_upper partial |
| Down tilt fire, down smash lava | ported: FIRE / MELT articles under the hand on their side, dropping, their own scripts' rapid + final hits (`ult.pickel.fire-melt`); the autolink angle 366 isn't modelled (divergence `ult.hit.autolink`) |
| Grab: fishing rod | ported: game_catch's boxes, CATCH_PULL reels the held fighter in at catch_pull_speed (`ult.pickel.catch-pull`); the rod is drawn, its rope not simulated |
| Down throw anvil | iron spent, a falling anvil for show (`ult.pickel.throw-anvil`) |
| Forward / up throw piston | ported: the pushobject weapon from frame 6, its own box hits the held fighter (3%, the throw held through its stop) and bystanders, drawn with its clip (`ult.pickel.piston`) |
| Create Block: grid cell, cost, max 8, HP, decay, landing ×8, owner distance, life | ported; continuous while held (every 6 frames, air speed ×0.76, no double jump 20 frames after each); no camera-range decay, head-bonk, hitlag, mining blocks |
| Blocks stop projectiles; any game's fighters stand on them | ported |
| Crafting (N2: make / upgrade / repair, charge once per material, 15/25 frames) | ported (`ult.pickel.craft`; edge cases cheapest-first) |
| Crafting table: entry at 240, 30 HP, falls, breaks; shield + B re-makes it (wood 2 / stone 4 / iron 1) | ported (a 10×10 hit target; table area approximate) |
| Tools: 4 × 5 tiers, durability rows, wear on a move's first contact, breaking to fists, reset on KO | ported (the per-tier damage is the scripts' own branches) |
| Minecart (side B): ride, drive, jump out, empty cart drives on, catch + mash out, hits, its HP | ported on a flat model; no rail geometry; catches Ultimate fighters only (others are hit) |
| Elytra (up B): jump, wings, firework, steering, 210-frame end → helpless, cancel at 60, landing slide | ported; the model pitched with the glide (Posture rot x), the turn round in HI_WAIT / early GLIDING, HI_WAIT's speed carried into GLIDING (`ult.pickel.elytra-rot`); flight model simplified (`ult.pickel.glide-approx`) |
| Drawing his things (match view) | the game's models: TNT, blocks (material + wear mesh), crafting table, plate + redstone dust to its TNT, minecart, anvil, lava, the tool in hand, the fishing rod, the elytra; the fire is a stand-in (half-size lava) (`ult.model.pickel-props`, divergence `ult.pickel.draw`) |
| TNT + pressure plate (down B): 50-point cost, redstone walk, plate placed, plate / hit / life-end detonation | ported; the redstone walk carries special_lw_loop as a partial, either way, at fuze_x_mul; let go, the plate from the special_lw_end_upper partial as he goes on; the blast is wiki-valued (20% / 28%), no owner credit |
| Anvil (down air): 1 iron, 120-frame interval, ride it down, landing shockwave, stays as a floor | ported (landing simplified) |
| Mixed matches: any game's fighters stand on TNT / table-less pieces, are hit by cart / blast / anvil, press the plate | ported (frontend_pickel checks Melee Fox on Smashville) |

## Unique systems

**Materials.** Dirt (shown as sand/soil/ice/wool by stage), wood, stone, iron, gold, redstone,
diamond. Caps (from the game data): dirt+wood+stone+iron share **100**; gold 12, redstone 15,
diamond 5. Match start: dirt 36, wood 18, iron 3, redstone 2 (claims `ult.pickel.material.*`).
Materials **persist across stocks** per the game code; tools reset to wood on KO and he gets at least
3 iron back. (The wiki words it as "starts each stock with…" — the code reading disagrees; trust the
claim.)

**Mining** (hold grounded neutral B; he can walk and jump while holding).
- Each completed dig gives the next entry of a **fixed 100-entry table**, one table per surface class
  (dirt-ish, wood, stone, iron) with its own progress counter; on Battlefield/FD/Ω forms a stage-common
  table is used. **No RNG** (claim `ult.pickel.mining.tables`; the wiki says quality "rises the longer
  you mine", which is the same table seen from outside, and some guides call it random — it isn't).
- Dig time = class frames (dirt 12, wood 14, stone 18, iron 24, common 14) × tool multiplier (none
  2.0, wood 1.0, stone 0.95, iron 0.9, gold 0.75, diamond 0.85). Gold gives 4, redstone 3, others 1.
- Mining wears the needed tool (shovel / pickaxe / axe) 2.5 per dig.
- Materials come only from mining (and mining TNT/anvils/blocks), not from hitting people.

**Crafting** (grounded neutral B near the crafting table). Upgrades all four tools at once to the
best tier he can pay for (the most valuable material first). Per set: wood 2, stone 1, iron 4,
gold 4, diamond 1 (claim `ult.pickel.tools`). The table is a stage object with ~30 HP that either
player can destroy; it reappears; shield + special re-summons it to Steve (wood 2, stone 4, iron 1
in the data). Multiple Steves share tables (wiki).

**Tools and durability.** Sword, axe, pickaxe, shovel; tiers wood, stone, iron, gold, diamond.
Wiki damage multipliers: wood/gold 1.0, stone 1.1, iron 1.2, diamond 1.35; gold is faster with more
KB growth but low durability. Durability (wiki): sword 25 (wood/gold) / 40 (stone) / 50 (iron/
diamond); other tools 70 / 85 / 95 — this matches the data table's values but the tier order of that
table must be confirmed at port time. Wear per use (wiki): sword moves 2 (f-smash 9 wood / 18 gold /
14 other), axe 5.5, dash attack 4.5, fair/bair 6.5, mining 2.5. A broken tool leaves him punching
(~0.8×, tiny range) until he crafts.

Which tool each move uses (wiki): sword = jab, f-tilt, f-smash, nair; axe = up tilt, up air;
pickaxe = dash attack, fair, bair; up smash (fire) and down smash (lava) use no durability; grab is a
fishing rod.

**Blocks** — see the port header and claims `ult.pickel.block.*`: one 10×10 cell of a stage grid,
solid on every side, no ledges, no drop-through, max 8 per Steve (the 9th removes the oldest), cost
from the cheapest material, HP 8/12/16/20 by material, slow decay faster under a standing fighter,
dies after 3600 frames. They stop attacks and projectiles.

Sources: https://www.ssbwiki.com/Steve_(SSBU); research/ultimate/claims.toml ult.pickel.*

## Specials

### Neutral B — Mine / Craft / Create Block
Ground: mine (or craft when at the table with something craftable; shield + B re-summons the
table). Air: Create Block under him (held: continuous blocks spaced as he drifts, in the game; not
in our port). Can't place blocks again after letting go of the ledge until landing.

### Side B — Minecart
Places a minecart on rails and rides it, accelerating; needs iron. Pressing again lays powered rail
(gold/redstone) for a burst; rails also cost basic materials. He can jump out (up to 2 hops per
cart) and the cart carries on. An empty cart **traps** a grounded opponent it runs into (a
command-grab-like hold): trap time ~60 + 0.7·percent − 2·staleness frames, mashable (−4 per stick,
−7.2 per button). A stopped cart can be broken to get the iron back.

### Up B — Elytra
A firework burst (~5% / 3%) then a glide (Brawl-style glide physics) for a few seconds; costs
nothing. Long horizontal, weak vertical. Shield or special cancels into helpless fall; hitting a
wall ends it.

### Down B — TNT
Places a TNT block (falls if placed in the air); costs ~50 "resource points" (dirt 2, wood/stone 5,
iron 10 points each — wiki; actual costs in param_special_lw). Holding special lays a redstone trail
and a **pressure plate**; anyone stepping on it detonates the TNT harder (~28%/14% vs ~20%/10%). The
TNT also explodes on a timer or when hit hard enough (fire does double). Hurts Steve too; whoever
triggers the plate takes less knockback. TNT can be mined.

## Notable normals and throws
- Down air: drops an **anvil** (costs 1 iron; nothing without iron): ~18%, huge KB (grounded KO
  ~88%), stays briefly as an obstacle, can be mined.
- Up smash: pillar of fire; down smash: lava both sides. No durability use. 13.0.1 cut up smash's
  first-hit KB (40 → 20).
- Grab: fishing rod.
- Block-cancel: placing a block under him in the air lets him land and act early — this is how his
  combos work; a block placed mid-air landing must give a landing.

## Costumes: Alex, Zombie, Enderman
All are skins of `pickel` with the same moves and (per the wiki) the same hurtboxes despite
Enderman's taller look. Zombie forces the stage to night (cosmetic, if any). No mechanical difference
to port; verify the hurtbox claim for Enderman from the files.

## Final Smash
**House of Boom**: a giant piston traps opponents (~15%), then a cinematic in a TNT-filled temple
with Creepers (~45%). Uses no materials.

## Version notes
9.0.1 bug fixes (block clipping, minecart freeze, anvil teleport); 11.0.0 down smash blind spot
fixed; 13.0.1 up smash KB 40 → 20.

## Verify checklist
1. Start of match: dirt 36, wood 18, iron 3, redstone 2; die and check materials carry over.
2. Mining on FD gives the same sequence of materials every match (no randomness).
3. Mining on a stone or wood surface (e.g. a non-BF/FD stage) uses that surface's table and timing.
4. Crafting at the table upgrades all tools to the best affordable tier; table can be destroyed.
5. Shield + B on the ground re-summons the table.
6. Swinging the sword many times breaks it and jab becomes a punch.
7. Block in the air under him: 10×10, solid on all sides, no ledge grab, a 9th removes the oldest.
8. Blocks decay faster with someone standing on them and vanish when Steve wanders far away.
9. A Fox laser stops on a block.
10. Minecart catches a grounded opponent; mashing frees them sooner.
11. Elytra: long glide, special cancels into helpless.
12. TNT + plate: stepping on the plate gives the bigger blast; hitting the TNT sets it off.
13. Down air without iron does nothing; with iron, the anvil lands and stays briefly.
14. Alex / Zombie / Enderman play identically.

## Sources
- https://www.ssbwiki.com/Steve_(SSBU)
- research/ultimate/claims.toml (ult.pickel.*), research/ultimate/divergences.toml
- research/crossgame.md §15, engine/games/ultimate/ult_ft_pickel.c

## Handoff sheet (2026-10-10)

**Works (frontend_pickel, headless):** wooden tools 25/70/70/70 at start; forward tilts wear the sword
(25 → 21 after two hits); crafting at the table makes / upgrades every tool to iron for 4 iron; mining
continues while walking; the minecart rides, drives ~75 units, jumps out, 1 iron; the empty cart
catches Mario and lets him go; shield + B re-makes the table for 2 wood; Elytra glides ~240 units
when left alone; TNT (50 points) + plate, Mario walking on the plate blows it (25%); the anvil drops
with him for 1 iron; Melee Fox stands on the TNT and the cart hits him; a restore-and-resim across all
of it is byte-identical.

**What to test in the verify session** (one H/M/L report):
1. Glide feel: pitch response, how far a neutral glide goes, the stall, cancel at frame 60.
2. Minecart: speed and braking, ledge hops, jump-out height, the catch (and the mash-out time), the cart
   hitting from the front while ridden vs empty (the two script guesses), the cart breaking from hits.
3. TNT: blast size / knockback (ours, not the game's), the redstone walk length, plate range.
4. Tools: that each tier's damage feels right (scripts branch by material), that a broken tool's
   move becomes the punch, crafting timing at the table and the table's reach.
5. Mining while walking / jumping, Create Block while held in the air (spacing, the double-jump lock).
6. Anvil: the landing shockwave and how long it stays; standing on it.
7. Mixed matches: other games' fighters on TNT / anvils, pressing the plate, being hit by the cart.

**Decide:** whether non-Ultimate fighters should be caught by the cart (needs a cross-game capture
interface), whether the rails should be drawn/modelled, and whether the upper-body motion overlay
(the N1/N3 swings over walking/jumping) is worth an animation-layer feature.

## Handoff sheet (2026-10-10, second pass: the first verify session's findings)

Findings and what changed:
1. **Glide didn't turn the model**: the sim now keeps PostureModule rot (UltExt.rot); GLIDING sets rot x to the glide's
   angle (start -45, nose up), HI_FALL eases it back over 7 frames, other exits zero it; ult_pose_root turns the model
   (and the hitboxes on it) about its x, then y. The turn round (stick back in HI_WAIT / GLIDING's first 8 frames
   pitched up) animates rot y over 12 frames, then flips the facing. HI_WAIT's speed now carries into GLIDING (it was
   dropped to 0: the glide started from a standstill). The elytra is drawn (opening motion, held open).
2. **Mining animation / walking backwards**: MotionModule partial motions are in the Ultimate sim (ult_partial_*,
   the upper-body bones the partial animates, waist up; its game and sound scripts in place of the main motion's).
   Mining is Wait / Walk / jumps / Fall + the special_n1 partial (it was SPECIAL_N's full-body special_n1 standing: the
   legs at rest). The stick back walks backwards still facing (walk_*_b at the N1 speed); let go, the swing follows
   through. The same for the redstone walk (special_lw_loop, fuze_x_mul) and its release (the plate placed by the
   special_lw_end_upper partial while he goes on).
3. **Normals**: the jab had no hitboxes (Steve has no attack_11 script: his jab is the forward tilt's sword swing).
   Jab / forward tilt / neutral air swing the sword, up tilt the axe, up air attack_air_hi_upper, each as the partial
   over his movement status, repeating while A is held past the cancel frame, with walk / walk back / jump during it.
   Down tilt makes its fire article and down smash its two lavas (they did nothing: no hitboxes at all). The grab
   reels the held fighter in along the fishing line; the down throw spends iron on its anvil. Forward / back airs get
   their upper-body partial. Tools, the rod and the elytra are drawn on him.
4. **Down special**: it did work (TNT, plate, blast) through the real input path (the screenshot below is the app's
   pad path); Steve's objects were only debug hatching. They're drawn with the game's models now (the debug overlay
   skips them).

What to test next verify session (one H/M/L report):
1. Jab / f-tilt / n-air: the sword swing over walking and jumping, holding A to repeat, walking back while swinging;
   up tilt and up air.
2. Mining: standing, walking forward and backwards (facing kept), the follow-through on release.
3. Down tilt fire and down smash lava: where they appear and how they hit (the rapid hits push instead of holding:
   divergence ult.hit.autolink).
4. Grab range and the reel-in; down throw's anvil.
5. Elytra: the pitch on the model, the turn round, the start speed now carried in (the glide may go further).
6. Drawing: TNT / blocks / table / plate / redstone / cart / anvil / tools / rod / elytra placement and sizes.

Still off: the autolink angle (366) for the rapid hits; the down tilt's
fire is a stand-in model; redstone dust only shows once the plate is down; the partial's bone set is ours.

## Mechanics audit 2026-12

(SSBWiki's Steve (SSBU) page fetched; Tier 4 leads; statuses checked against our code on 2026-12-02. Smash 4: N/A, Steve is Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Mining picks the material from the ground's class (dirt / sand / ice / wool, wood, stone, iron tables) | Ultimate | PARTIAL | `ult_ft_pickel.c` `dig_table` always answers the stage-common table: right for the Battlefield / Final Destination forms (claim ult.pickel.mining.common-stages), the class tables (ult.pickel.mining.ground-class) are never used | M |
| Mining "randomness" | Ultimate | IMPLEMENTED | there is no RNG: each dig reads the next entry of a 100-entry table (claim ult.pickel.mining.tables; `dig`); the rare drops are table entries | H |
| Mining time by tool and tier; the tool a stage-common dig uses | Ultimate | PARTIAL | `dig_frames` applies the tool multiplier; the common table always times and wears the pickaxe (divergence ult.pickel.mining-tool) | M |
| Material counts, caps (shared 100, gold 12, redstone 15, diamond 5), start counts, kept across stocks, 3 iron on respawn | Ultimate | IMPLEMENTED | `pk_add_material`, `tools_reset`, start counts in `ult_pickel_frame` (claims ult.pickel.material.*) | H |
| Crafting (make, upgrade, repair order; one charge per material) | Ultimate | IMPLEMENTED | `craft_plan` / `craft_apply` (claim ult.pickel.craft); rare upgrade-versus-repair ties settled cheapest-first (divergence ult.pickel.craft-approx) | H |
| Crafting table (drops in at 240 frames, 30 HP, re-made with shield + B) | Ultimate | PARTIAL | `recreate_table`, `ult_pickel_obj.c`; the table is a 10 x 10 target, per-stage entry points and its real search area aren't read (divergence ult.pickel.table-approx) | M |
| Tool durability per tier and wear per move (once per move, at first contact) | Ultimate | IMPLEMENTED | `init_durability`, `wear`, `ult_pickel_inflicted` (claims ult.pickel.tools, -.durability-row, -.wear; scenario sp_pickel_steve_craft_mined) | H |
| Tool tier changes the move (damage, gold's speed / knockback) | Ultimate | IMPLEMENTED | the scripts read INT_HAVE_CRAFT_WEAPON_MATERIAL_KIND (`held_material`, answered in the work-int hook): each tier's own boxes | H |
| Block cost, 8-block limit (oldest removed), placement cell | Ultimate | IMPLEMENTED | `block_material`, `my_blocks`, `make_block` (claims ult.pickel.block.cost, -.max, ult.pickel.block-cell) | H |
| Block lifetime (decay per frame, faster when stood on and near the build limit) | Ultimate | PARTIAL | `ult_pickel_obj.c` block step: decay and stand multiplier from params; the camera-range multiplier is one fitted constant (claim ult.pickel.block-camera); no head-bonk damage, no hitlag on a block hit, Steve can't mine his own blocks (divergence ult.pickel.block-approx) | M |
| Minecart (1 iron, ride, catch with mash-out, jump out, powered rail) | Ultimate | PARTIAL | `s_*` statuses + `ult_pickel_obj.c` cart: flat speed model, no rails placed, ridden / empty hit scripts guessed (divergence ult.pickel.cart-approx); other games' fighters are hit, not caught (ult.pickel.cart-catch) | H |
| TNT (50 points, redstone trail, pressure plate, blast) | Ultimate | PARTIAL | `lw_bomb_main`, `place_plate`; blast geometry fitted from recordings, no owner credit on the blast (divergence ult.pickel.tnt-approx); the wiki's 20%-damage detonation not checked | M |
| Elytra (firework push, glide, crash into a wall, cancel) | Ultimate | PARTIAL | `glide_step`: a simplified flight on the game's params (divergence ult.pickel.glide-approx) | H |
| Anvil: down air (1 iron, 120-frame interval) | Ultimate | PARTIAL | `dair_forge`; simplified landing and collision (divergence ult.pickel.forge-approx) | M |
| Anvil: down throw | Ultimate | PARTIAL | the iron is spent and an anvil is shown, but it has no hitbox: the damage is the throw's (divergence ult.pickel.throw-anvil) | M |
| Kirby's copy: its own material pool and smaller cap | Ultimate | MISSING | `pk_add_material` notes the copy's cap is not simulated | L |

Notes: the wiki's mining-randomness wording reads as random. The game's table is deterministic, and our claim
follows the game. Every stage in the engine is a Battlefield / Final Destination form, so only the stage-common
table matters until other stage layouts arrive.

Sources: https://www.ssbwiki.com/Steve_(SSBU)
