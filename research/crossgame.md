# Cross-game matches

How fighters of different games meet in one match: SSB64 Mario against Ultimate Cloud on a Melee stage, each playing the
way it plays at home. Balance between games is not a goal. DESIGN §1.1 puts cross-game interaction in the "Ours" tier, so
there is no original to match and no emulator can trace it. The bar is:

- same-game play stays exact;
- a mixed match is deterministic and rolls back;
- what happens looks and feels like one game's rules meeting another's, not like a bug.

Sections 1-9 are the design and its rationale; 10-12 describe how the boundary is built; 15-17 are shared layers (runtime
collision pieces, shared fighter behaviour, every stage in a mix); 18-23 are the gimmick modes built on the same machinery
(split matches, hybrids, beat swaps, video mask, stage cycle); 22 and 24 are the fuzz and hit-check results. Section numbers
are cited from code and other docs, so they stay stable (13 and 14 are unused).

## 0. Where the code stands

Three facts shape the design, from reading every game's hit path (`engine/games/*/*_hit.c`, `*_damage.c`, `*_guard.c`, grab
and throw files):

1. **The frame dispatches per entity.** `world_step` (`engine/core/sm_world.c`) runs Act (with Melee's three sub-passes
   interleaved), the stage's `stage_step`, then Move, Collide, Place, Grab, Detect, Resolve and Late. Each phase calls the
   entity's own game (`Entity.game` → `MatchAssets.games`). `MatchAssets` keeps a data arena per game and `MatchKey` names a
   game per fighter, so a World holding fighters of several games already steps.
2. **Detect runs under the victim's game, which treats the attacker as one of its own.** Every game's victim code casts the
   attacker's `game_ext` to its own type, reads its fighter params, writes its stale queue, or changes its status. With a
   foreign attacker that is memory corruption or wrong answers. Grabs are the same: each game's grab code puts the victim into
   its own capture statuses by writing the victim's ext.
3. **Hitbox fields in the core `Hitbox` have per-game meanings.** Element 3 is electric in Brawl and Smash 4 but slash in
   SSB64 and Melee (electric is 2 there); Ultimate leaves `element` at 0 and keeps a hash in its own ext. Staleness identity
   (`move`, `instance`) is encoded differently per game, `Hitbox.game` is per-game bits, and positions and radii are in the
   game's own units.

So the layer is mostly **a boundary**: same-game pairs keep running the code that passes the traces, and cross-game pairs go
through a narrow translation that never lets one game's code touch another's state.

## 1. The match's frame

### 1.1 One World, several games

- **Tick rate.** All five games run at 60 Hz, one step per tick.
- **Phase order** is unchanged; Melee's Act sub-passes run alongside the others' single `act`.
- **Match-wide state.** `World.game_ext[game]` is per game; `World.stage.game` belongs to the stage's game only.
- **Entity order.** Fighters take slots in port order, articles after. Every phase runs in slot order whatever the game, so
  the order is deterministic. Order-dependent rules inside a game (SSB64's clank pairing, Melee's "later victim tests the
  pair") keep applying among that game's fighters; cross-game pairs use the fixed rules in §2.

Cross-game work happens inside Detect and Grab (the boundary) and in a few Move/Collide queries (jostle, ledge occupancy).

### 1.2 Units and fighter scale

Positions, velocities, radii and stage geometry are stored **in the entity's own game's units**. `GameModule.unit_scale`
converts to the modern unit (about 0.1 m; ARCHITECTURE §6, claim `units.scale`): 1/30 for SSB64, 1 for the rest.

Measured from our own data (each game's sim on standing scenarios; Melee Fox, Brawl Fox and Ultimate Mario/Fox checked
against their probe traces to 0.02):

| | SSB64 (native → ÷30) | Melee | Brawl | Smash 4 | Ultimate |
|---|---|---|---|---|---|
| **Mario height** (top of the hurtboxes in Wait) | 321.1 → **10.70** | 14.32 | 14.71 | 14.79 | 15.65 |
| Fox height | 391.9 → 13.06 | 15.64 | 15.92 | 15.08 | 15.32 |
| Pikachu height | 287.2 → 9.57 | 11.81 | 11.24 | 10.72 | 10.68 |
| Mario walk max / run | 24 / 44 → 0.80 / 1.47 | 1.1 / 1.5 | 1.1 / 1.5 | 1.1 / 1.6 | 1.155 / 1.76 |
| Main platform half-width | Dream Land 2318 → 77.27 | FD 85.57, Dream Land N64 77.27 | FD 86.88 | FD 86.9 | FD 79.99 |
| Blast zones L/R, top, bottom | Dream Land ±9000, 8300, −3500 → ±300, 277, −117 | FD ±246, 188, −140 | FD ±240, 180, −115 | FD ±240, 180, −115 | FD ±240, 180, −140 |

- **Melee, Brawl, Smash 4 and Ultimate share one unit** (heights agree within ~10%).
- **1/30 is exact for SSB64's space.** Melee's Dream Land N64 is SSB64's Dream Land divided by exactly 30 (2318/77.27 =
  30.00), and SSB64's speeds land in the modern games' range at 1/30. Two independent checks from the hit formulas agree:
  SSB64 turns knockback straight into velocity (`vel = kb`, `ssb64_damage.c:98`) and decays it by 1.7 a frame, which at 1/30
  is 0.0333·kb and 0.0567 a frame against 0.03·kb and 0.051 elsewhere, so the same knockback carries an SSB64 fighter 11%
  further.
- **SSB64's fighters are smaller than their later selves** at that scale (Mario 0.75× his Melee height, Fox 0.83×, Pikachu
  0.81×, DK 0.94× of Bowser). That is a real difference between the games, not a unit error. Their hurtboxes are smaller too.
- Ultimate's Final Destination is narrower (±80) than the other three's (±86-87).

**How mixed units are handled.** Every entity keeps its game's units; anything that compares two entities (hit and grab
tests, jostle, ledge occupancy, camera) converts one side by the ratio of the two scales. Rewriting SSB64's constants into
modern units, or computing everything in canonical units, was rejected: it would touch every constant and make the traced
SSB64 path untraced.

**Stage units.** `MatchAssets` holds one scaled copy of the stage per distinct scale (at most two: SSB64's and everyone
else's), built at match setup: vertices, points, blast zones and camera rectangles multiplied by `scale_S / scale_G` (an
exact f32 multiply, computed once so every peer gets the same bytes). The moving parts (`World.stage.obj[i].offset`, `vel`,
`lin`) stay in the stage's units; `world_stage_view` for an entity of game G scales offset and vel by the same ratio (`lin` is
unitless).

**Fighter scale.** Fighters keep their home size, so SSB64 fighters are about a fifth smaller than the rest, which is a
small real advantage for them in a mixed match. The match rule `xgame.size` (§9) can instead normalise heights.

### 1.3 Physics and environment collision

Each fighter's movement is its own game's: gravity, fall speeds, friction, jump rules, air drift, the collision diamond
(ECB), sub-stepping and landing rules. The core resolver (`engine/core/sm_env.c`) takes its `EnvRules` from the *entity's*
game. Most of them describe the body (`substep_max`, `floor_offset`, `line_slop`, `land_origin`, `wall_passes`, the edge and
ceiling rules, `ledge_reach`, `ground`, `air`, ...) and stay the fighter's game's. Three are about the stage:

| EnvRules member | Describes | Owner in a mixed match |
|---|---|---|
| `line_link` (Melee's second link set), `remap` (Melee's moving-line carry) | how the stage's lines change and move | the stage's game |
| `line_speed`, `line_contact` | the carry on a moving floor, and a stage script hearing a landing (§17) | the stage's game |
| `ledge_occupancy` | a rule between bodies | the grabbing fighter's game (§1.5) |

**Materials.** `CollState.floor_material` carries a shared material enum (`SM_MAT_NORMAL`, `ICE`, `SLIPPERY`, `GRIPPY`),
mapped by each game through `EnvRules.material_out` / `material_in` (written for SSB64 and Melee, whose friction reads
them). **Line shapes.** SSB64 stores multi-vertex polylines; Melee onward store single segments. A stage view can split
polylines into chained segments for games that assume them (`EnvRules.polylines`, each new line remembering its polyline in
`line_orig`), so no game hook meets a line shape it never saw. Wavedashing, L-cancels and ledge-dashes follow from the
fighter's own physics against the shared geometry.

**Articles on the ground.** A projectile or item that falls, crawls or bounces does so by its own game's rules against the
stage seen through its game's view, as a body does. Where a game's code assumes its own stages' line shapes, the article code
reads another game's stage the way that game's own stages would look: SSB64's Thunder Jolt walks a run of same-kind single
segments of a foreign floor or wall as the one polyline its own stages have (`ssb64_ft_pikachu.c jolt_link`, only off SSB64's
stages); Smash 4's jolt meets a floor from above only and a wall's end as a round cap (`sm4sh_weapon_offset_cross`); Brawl's
jolt touches a line's end within its 0.1 shape (`brawl_article.c jolt2_corner`). `xgamesim --bounce` (ctest `xgame_bounce`)
casts Thunder, Thunder Jolt, Fireballs, Duck Hunt's can, Gordo, Waddle Dees, Metal Blade, bombs, turnips and grenades on each
game's Battlefield and Final Destination and compares every foreign stage with the caster's own.

### 1.4 What the stage's game owns

| Aspect | Owner | Notes |
|---|---|---|
| Geometry, moving parts, hazards (`stage_step`, `World.stage`) | stage's game | ARCHITECTURE §8 decision 3 |
| Blast zones | stage's game, in each fighter's units through its view | `rules_step` in `sm_sim.c` uses the fighter's view |
| Spawn and respawn points | stage's game, as shared `StagePoint`s | each fighter's game runs its own revival flow on the shared point when the stage is foreign |
| Camera bounds | stage's game | §6.4 |
| Wind, conveyors, carry | stage's game writes `KIN_WIND`/`KIN_PLATFORM`; the fighter's game integrates them | ARCHITECTURE §2.3 |
| Items | none appear in mixed matches (§4) | |
| Music | stage's game | §6.5 |
| Countdown and GO | stage's game (its calls, sign and timing), each fighter's game its own entrance | GO is the stage game's own; every fighter's entrance begins together (no game's stagger), one longer than the time to GO pre-rolled before the first shown tick so that it ends by GO: no fighter is in play while another is still entering (FRONTEND §3.10 "The shared start") |

### 1.5 Ledges

The stage marks grabbable ends (`SM_SURF_LEDGE_L/R`); each fighter catches, hangs and gets up by its own game's rules. The
one rule between two bodies is occupancy. The core records who holds what (`situation == SM_LEDGE`, `CollState.cliff_line`,
facing), and `xg_ledge_taken` answers "who holds (line, side)" for every game; a ledge's identity across games is the
stage's own line (`xg_line_key`) and the facing.

| Grabber's game rule | Holder of another game | Outcome |
|---|---|---|
| exclusive (SSB64, Melee, Brawl) | anyone | can't catch, as at home |
| trump (Smash 4, Ultimate) | any game | trump: the holder is let go through its game's `XgRules.ledge_release` (Smash 4 and Ultimate: CliffRobbed; SSB64, Melee and Brawl: their fall with the regrab lockout) |

Ledge-grab intangibility and regrab lockouts are each game's own timers. The rule `xgame.ledge_trump` (§9) chooses between
trumping and an exclusive ledge.

Every way a game hangs a fighter on a ledge goes through the same two questions, `xg_ledge_taken` before it takes one and
`xg_ledge_catch` where its catch commits. That includes Smash 4's and Ultimate's tethers (the hook skips a held ledge; the reel's
end catches as a plain catch would, or falls), the Ice Climbers' Belay, and Brawl's catch from the last ground correction's
`st_cliff`. Each game's `ledge_held` also reports a catch asked for on this frame whose status hasn't been entered yet. Before
XG-LEDGE (2026-12-31) each of these let two games' fighters hold one ledge.

A ledge is the stage's own. Brawl, Smash 4 and Ultimate end a floor in a short line that carries it (8 units on Brawl's
Battlefield, 5 on Ultimate's), and their catches look for the corner in a box. SSB64's catch is a probe that must cross a
ledge-flagged floor within `ledge_reach` (800) of its end. On its own stages one CLIFF line runs from edge to edge. On another
game's stage, the floors joined to the ledge's line toward the faced end count as that line (`sm_env.c` `foreign_ledge_line`).
Without that, SSB64's fighters caught only 250 to 400 past the corner of an Ultimate stage, which in play meant never. The sweep
`tools/ledge_sweep.py` (docs/FUZZ.md §14) checks all of this.

### 1.6 Body push (jostle)

Melee, Smash 4 and Ultimate push overlapping fighters apart, and so does SSB64 (`ftMainProcUpdateInterrupt`); Brawl pushes
nobody in our code. `XgRules.jostle_box` gives the extent a fighter pushes with (its own box, or a stand-in from the
collision diamond for Brawl), captured for every fighter as the tick begins (`xg_jostle_begin`), so a game's jostle meets
other games' bodies whatever the entity order. Each game computes its own push from them by its own rule. A grabber and the fighter it holds across games are not pushed by each other (`xg_jostle_other`; no game's catch pushes its pair, §12.1). Smash 4's exit
rule is not mirror-symmetric, so neither is a Smash 4 fighter jostling another game's.

## 2. The hit interaction layer

### 2.1 The principles, evaluated

1. **Test on shapes, not games.** Every hitbox is a swept sphere (Smash 4 and Ultimate's two-ended hitboxes are swept
   capsules: `Hitbox.shape`, `offset2`); hurtboxes are joint-space boxes in SSB64 (`hit_test_box`) and capsules elsewhere
   (`hit_test_capsules`); shields and reflectors are spheres. The test is chosen by shape pair, all of which the core has;
   a capsule hitbox against a capsule or SSB64 box is approximated by the two ends' swept segments plus the current one.
   Everything is tested **in the victim's units** (attacker positions and radius × `scale_A / scale_V`, ratio 1 for every
   pair without SSB64). Which hurtboxes are tested, in what order, and whether the first hit ends the search is the
   victim's game's choice, so the victim's game drives the loop and asks the core for the shape test. SSB64's box test
   grows the joint's box by the sphere's radius on each of the joint's axes (gmCollisionTestRectangle), so near a turned
   box's corner a large sphere reaches an SSB64 body where it misses every other game's: Melee Jungle Japes' Klaptrap (radius
   8, 240 in SSB64's units) swimming under the floor hits SSB64 Captain Falcon idle at a start point, 328 SSB64 units from his
   shin box (tests/xgame/spawn_known.txt). The game's own rule, kept.
2. **The victim's game resolves the hit.** The attacker's game still contributes everything that depends on the attacker
   (staling, rage, charge, 1v1, angle specials that read the attacker, the direction). A hit crosses the boundary as a
   finished description of the *attack* (§2.2); the victim's game turns it into a *reaction*.
3. **Same-game pairs never enter the layer**, so every trace stays exact and the layer costs them nothing.
4. **No game touches another game's state.** Each side's outcome goes back to its own game through a hook; the only shared
   state is the core's (`HitLog`, `Hits.hb[].rec`, `HitBody`, `Fighter.percent`).

### 2.2 The shared hit record (`XHit`)

The attacker's game describes one of its hitboxes touching one target; the victim's game consumes it.

| Field | Meaning | Filled by |
|---|---|---|
| `damage` | percent to add, after the attacker's staling, charge, 1v1 and damage ratio | attacker's game |
| `kb_damage` | the `d` of the knockback formula (Melee: unstaled; Smash 4/Ultimate: partly staled) | attacker's game |
| `kbg`, `bkb`, `wkb` | growth, base, set knockback | attacker's game |
| `kb_mul` | attacker-side knockback multiplier: rage (Smash 4 ≤1.15, Ultimate ≤1.1), charge | attacker's game |
| `angle`, `angle_kind` | a plain angle, or `SAKURAI` / `AUTOLINK` symbolic; anything needing the attacker is resolved by it, `SAKURAI` is left to the victim's own grounded/air rule | attacker's game |
| `dir` | ±1: which way the victim is sent | attacker's game |
| `element` | shared element (§2.5) | attacker's game |
| `hitlag_mul`, `sdi_mul`, `shield_damage`, `trip` | per-hitbox multipliers and adds | attacker's game |
| `flags` | flinchless, no-hitlag, direct, unblockable, reflectable, absorbable, transcendent, grounded/air targets | attacker's game |
| `priority` | clank strength (the damage each game compares) | attacker's game |
| `pos` | the hitbox centre, in the victim's units | layer |
| `attacker`, `hitbox`, `owner`, `credit`, `target`, `group` | entity, slot, credited fighter | layer |
| `source_game`, `canon_fighter` | for rules that need them (Kirby's copy, Brawl's type chart) | layer |
| `native[4]` | the attacker game's own words, read back only by its own game | attacker's game |

Each game implements the hooks of `GameModule.xg` (`XgRules`); the victim's game drives the tests on its own geometry and
the core only runs the order:

| Hook | Side | What |
|---|---|---|
| `out(atk, target, XHit[8])` | attacker | every hitbox that may touch the target this frame, described; pure |
| `back(atk, XHit, XHitResult)` | attacker | the outcome: its record, damage dealt, phantom memory, staling; across games also the hitlag and shield push the victim's game decided |
| `test_shield`, `test_hurt`, `test_clank`, `test_reflect` | victim / tester | the victim's own shape tests on the XHit's swept sphere |
| `in(vic, XHit, HIT or SHIELD, hurt)` | victim | the contact into the victim's own per-frame state (Melee's damage log, Brawl's hit log), then `xg_back` |
| `clank(self, mine, other, theirs, tester)` | each side | its own outcome from the other's priority |
| `ledge_held`, `ledge_release`, `jostle_box`, `hitlag_left`, grab, article and sound hooks | | §1.5, §1.6, §2.6, §2.10, §2.11, §2.13, §12 |

| grab, article and sound hooks | | §2.10, §2.11, §2.13, §12 |

`in` does not run the resolution; it records the contact in the victim game's own terms so the victim's normal Resolve
processes foreign and native hits together, in one order, with one "strongest hit wins" rule. Where the victim's pipeline
read the attacker entity, each read branches on "the contact is foreign" and reads the `XHit` instead.

`xg_detect_pair` (called from `hit_detect_victim` for a crossing pair) runs clanks, the shield, then the hurtboxes in the
native order. `World.xhits` (32 a frame, cleared with the hit log) keeps the XHits Resolve reads, named by `HitEvent.xg`;
nothing persists across frames.

**The loopback requirement.** For a game G, `hit_in(hit_out(...))` between two fighters of G must give exactly what G's
native path gives (§7). It constrains the mapping: element ids, angle specials and flags must map into `XHit` and back
without loss. Melee's ids are the shared element enum's first 17; ids a game uses that no other game reads (Brawl's, Smash
4's beyond electric) cross as `SM_EL_OPAQUE | id`, which only that game reads back and everyone else treats as normal.

### 2.3 Who computes what

| Quantity | Computed by | Why / notes |
|---|---|---|
| Whether a hitbox may touch this target | both: the attacker's game says what its hitbox allows (`out` can refuse); the victim's game says whether its body is open (intangible, captured, dead) | each side owns its flags |
| Shape test | core, in the victim's units | §2.1 |
| Damage | attacker's game (`XHit.damage`) | staling, charge, rage-on-damage and 1v1 |
| Percent after the hit, rounding, the 999 cap | victim's game | SSB64 keeps integer percent; Melee clamps 999.0; the others don't clamp in our code |
| Knockback formula, weight, crouch cancel, armor, cap | victim's game | weight semantics differ (SSB64's weight is a multiplier, the rest `200/(w+100)`) |
| Launch angle (Sakurai), speed, decay, gravity term, balloon speed-up | victim's game | its physics |
| Hitstun, tumble, damage level, DI/LSI/SDI/ASDI, tech, meteor rules, bounce | victim's game | |
| Victim hitlag | victim's game | its formula on `XHit.damage`, `hitlag_mul`, `element` |
| **Attacker hitlag** | **victim's game** (§2.6) | one freeze per contact |
| Shield damage, shieldstun, shield push, shield break | defender's game | §2.7 |
| Attacker push on shield, rebound on clank | defender's game computes, attacker's game applies (`back`) | §2.7, §2.8 |
| Stale-queue push | attacker's game | its own queue and identity |
| KO credit | core: `HitEvent.owner` → the credited player | §3 |

**Per-pair multipliers.** Four registry parameters scale a cross-game hit by (attacker's game, victim's game) in `describe`
(`sm_xhit.c`): `xg.hit.damage_mul`, `xg.hit.kb_mul`, `xg.hit.hitlag_mul`, `xg.hit.shield_damage_mul`. All default to 1.0
(no code runs; bit-identical). How each reaches each victim game is in `param_census_engine.md` "Per-pair multipliers (as
built)".

### 2.4 One hit through five formulas

One synthetic hit (14 damage, growth 100, base 20, a fresh move, a Mario-weight victim, no crouch, rage or 1v1) through each
game's knockback, hitlag and hitstun as our code implements them (SSB64's default handicap terms 1.09 × 0.9174312):

| Game | Knockback | Victim hitlag | Hitstun | Launch speed (modern u/f) | Straight-line travel (u) |
|---|---|---|---|---|---|
| SSB64 | 165.7 | 9 | 88 | 5.52 | 269 |
| Melee | 165.7 | 7 | 66 | 4.97 | 242 |
| Brawl | 172.1 | 10 | 68 | 5.16 | 261 |
| Smash 4 / Ultimate | 168.2 | 10 / 15 | 67 | 5.04 | 249 |

(Victim at 100%.)

- **The knockback number is nearly game-independent** (within 4%; Brawl, Smash 4 and Ultimate differ only by their 1.05
  freshness bonus).
- **What differs is the reaction:** SSB64's hitstun is `kb/1.875` (0.533·kb) against 0.4·kb, a third longer, and its launch
  goes 11% further. Hitlag ranges from 7 (Melee) to 15 (Ultimate) frames for the same hit.
- So "victim resolves" gives a hit the feel of the *victim's* game: an SSB64 fighter is comboed like an SSB64 fighter
  whoever hits it. Letting the attacker's game decide would need every game's reaction states for every other game's
  physics; a house formula would leave no fighter playing like its game when hit by another.

### 2.5 Elements

| Shared | SSB64 | Melee | Brawl | Smash 4 | Ultimate (`collision_attr_*`) | Gameplay effect in our code |
|---|---|---|---|---|---|---|
| NORMAL | 0 | 0 | 0 | 0 | normal | none |
| FIRE | 1 | 1 | ? | ? | fire | none (cosmetic) |
| ELECTRIC | 2 | 2 | 3 | 3 | elec | hitlag ×1.5 (victim only in Melee; both sides elsewhere); Brawl's victim shakes in DamageElec instead |
| SLASH | 3 | 3 | ? | ? | cutup | none (sound) |
| COIN | 4 | 4 | | | coin | none |
| ICE / FREEZE | 5 | 5 | ? | ? | ice / freezing | freeze from Brawl on (not implemented) |
| SLEEP | 6 | 6 NAP, 7 SLEEP | ? | ? | sleep | Melee: DamageSong |
| GRAB (a catch box) | | 8 CATCH | | | | Melee grab box |
| BURY | | 9 GROUND | ? | ? | bury | not implemented |
| CAPE / REFLECT | | 10 CAPE | ? | ? | turn | no shield push (Melee) |
| INERT | | 11 | | | | no damage (Melee) |
| DARK, FLOWER, WATER, ... | | 13 DARK, 15 LIPSTICK | ? | ? | purple, flower, water | none implemented |

"?" cells are ids the importers don't name yet. The shared enum (`SmElement`) is **open**: a game's element with no
counterpart maps to the nearest one with the same gameplay effect for the victim's game, else NORMAL. Each game maps its ids
into the shared enum injectively, which loopback needs. Gameplay effects (electric hitlag, sleep, bury) are the victim's
game's; the hit's visual effect is emitted by the attacker's game as today.

### 2.6 Hitlag between two games

Within a game both freezes are normally equal; across games they aren't (Melee 7 frames, Ultimate 15 for the hit above). If
each side used its own formula, the Ultimate attacker would sit frozen for 8 frames after a Melee victim was already flying.
So **the victim's game sets both**: it computes its own hitlag and the attacker hitlag it would give an attacker of its own
game (Brawl's `hitlag_attacker`, SSB64's shared `ssb64_hitlag`, Melee's attacker branch, Smash 4's `hitlag_frames`,
Ultimate's `hitstop_frames`), and the attacker's game applies that number through `back`. The pair unfreezes together and
frame advantage is the victim's game's. The rule `xgame.hitlag` (§9) can instead take the longer of the two. A foreign
attacker that hits several victims takes the largest hitlag they report. A projectile's own hitlag
(`SM_ARTF_FIGHTER_HITLAG`) stays its game's rule; Melee's grab-pair "hitlag partner" logic stays inside Melee pairs.
`XgRules.hitlag_left` gives a fighter's hitlag in one convention (it moves again on the H-th tick).

### 2.7 Shields, powershield and parry

The defender's game owns its shield entirely: health units, damage formula (`damage × 1.19` in Smash 4 and Ultimate,
`+shield_damage` everywhere), stun, push, break, light shield (Melee), shield SDI (Melee, Brawl) and perfect shield. The
attacker's side of a shield contact (push and hitlag) is computed by the defender's game and applied by the attacker's
(`back`). Shield push is a signed x speed computed by the defender and applied by the attacker along its floor with its own
braking; SSB64 has no shield push, so a foreign attacker on an SSB64 shield gets zero.

| Defender's game | Perfect-shield mechanic | Across games |
|---|---|---|
| SSB64 | none | |
| Melee | powershield: no damage in the window, projectiles reflected (GuardReflect's reflector) | a core `Reflector`, so a foreign projectile is reflected through `article_reflect` and its own game's `ArticleRules.reflect` |
| Brawl | window check only (no reflect) | as its code does |
| Smash 4 | not implemented | |
| Ultimate | parry on release | a defender state plus the attacker's parry stun, applied by the attacker's game through `back` |

`XHit.shield_damage` is in the attacker's convention (an add to damage) and every game uses it the same way, so no
conversion is needed.

### 2.8 Clanks and priority

Rules differ: SSB64 and Melee clank only between two grounded fighters, with a 10 (SSB64) or 9 (Melee) damage margin; Brawl
has a 9 margin with ground rebounds and air clanks without rebound; Smash 4 clears both sides' hitboxes with no margin;
Ultimate has a 9 margin and "transcendent" hitboxes (no `SM_HBF_CLANK`) that never clank. The cross-game rule is **per
side**: a clank *happens* only if both hitboxes are clank-capable in their own games (flags, and each side's own situation
rule); then each side's game decides its own outcome (stop, rebound, keep hitting) from the other's `priority` by its own
margin. Transcendence falls out: a transcendent hitbox isn't clank-capable, so both hits are tested. A clank pair is tested
once, from the lower entity index, and both sides get `in(..., CLANK)`.

### 2.9 Staling, damage and percent

- **Staling** is the attacker's, inside `out` (its queue length, table, identity and freshness bonus), with the push inside
  `back`. Across games the victim never pushes into the attacker's queue.
- **Percent** is `Fighter.percent` (core f32). The victim's game adds `XHit.damage` its own way: SSB64 truncates to an
  integer (`(s32)(damage + 0.999)` for a foreign hit), Melee clamps at 999.0, the others don't clamp. In mixed matches all
  clamp at 999 (the HUDs show three digits).
- **Ultimate's 1v1 ×1.2** is an attacker-side multiplier counting every fighter in the match, not only Ultimate's.
- **Rage** (Smash 4 up to ×1.15 from 35% to 150%, Ultimate up to ×1.1) is the attacker's, in `XHit.kb_mul`; a rage-less
  victim game still multiplies by it.
- **Handicap** terms (SSB64's 1.09 × 0.9174) are each game's own constants on its side of the formula.

### 2.10 Grabs and throws

The grabber's game drives; the victim's body is attached (built in §12.1). The grabber's own search finds the target (testing
foreign hurtboxes through the core shape tests, after the victim's game says whether its body can be caught); the victim's game
enters its own captured pose, pinned to a hold point the grabber's game publishes; pummels are ordinary XHits from the grabber's
script; the throw is an `XHit` at the throw point that the victim's game launches with its own formula and weight. **No
animation retargeting across games**: the thrower's thrown animations exist for its own game's skeletons only, so when the
throw starts the victim's game puts it in its own generic thrown state for the throw's direction (`XgRules.thrown`, §12.1),
still pinned to the thrower's hold point, until the throw's XHit launches it. Release by mash is the grabber's timer fed by a core rule over the victim's
canonical pad (approximate). Grab-versus-hit priority at home: SSB64, Melee, Smash 4 and Ultimate (in our code) let the grab win;
Brawl resolves both; Ultimate's real rule (hit beats grab) isn't modelled; across games `xgame.grab_priority` decides.

### 2.11 Projectiles, reflect and absorb

An article of game A carries shared flags (`SM_ARTF_*`); its game's `ArticleRules` takes reflects, absorbs and clanks, and
`HitEvent.owner` keeps credit. Article hits on foreign fighters go through `out` of the article's game and `in` of the victim's.
A defender's `Reflector` meets an article through `article_reflect` (the core checks the article's flags and the reflector's max
damage, then calls the article's `ArticleRules.reflect` with the reflector's multipliers; a foreign reflector's life multiplier
is 1); absorbs go through `article_absorb` with the absorber's game healing. Projectile against projectile uses each side's
`ArticleRules.clank` (`article_detect_articles`, `xg_detect_articles` across games). A fighter's hitbox and another game's
article never clank. See §12.2.

### 2.12 KO credit

`HitEvent.owner` names the fighter a contact is credited to, articles included. The last foreign hit before a KO credits its
owner's *player* (§3), as native hits do. Self-destructs and stage KOs follow each game's rule for its own fighter.

### 2.13 Sounds of a cross-game contact

Every contact makes sounds, and between two games each one comes from one game's bank. **The rule: the game that owns the
thing making the sound plays it.**

| Contact | Plays | Where |
|---|---|---|
| A hit on a body (fighter or article) | the attacker's game: its own hit sound for that hitbox, on the attacker's entity | `xg_sound_hit` from each victim game's foreign-hit site |
| The victim's side of a hit (damage voice, KO, star KO, launch sounds) | the victim's game | its own damage code |
| Shield hit, shield break, perfect shield / parry | the shield holder's game | its own shield code |
| Grab, pummel, throw's hit | the grabber's game | pummels from `held_hits`, the throw's hit from `xg_throw` |
| Grab escape, the victim's tech and landing | the victim's game | unchanged |
| Clank | **one** sound, from the stronger hitbox's game (`priority`; a tie: the tester's) | `clank_sound` in `xg_detect_pair`; both games' own clank sounds muted on that pair (`xg_clank_muted`) |
| Reflect / absorb | the reflector's / absorber's game | their reflect hooks |
| Articles | their owner's game | |
| Brawl's Subspace enemies and their weapons | Brawl | the app builds Brawl's sound and effect adapters whenever the match holds enemies (`fsession_has_enemies`; research/brawl/subspace.md) |

**Shared kinds.** Each game names its hitbox's sound in its own terms (SSB64 `kind << 4 | level`, Melee `hb->target` and
`hb->part`, Brawl's hitbox type and level bits, Smash 4 `level | type << 8`, Ultimate `attr | level << 8`). The boundary has a
small shared vocabulary (`sm_xhit.h` `SM_SK_*`: punch, kick, slash, fire, electric, ice, magic, coin, bat, fan, heavy, water,
bomb; levels S, M, L, LL), used only when a game must play a sound for a hitbox it can't name natively (a throw's hit, or the
setting below). `XgRules.sound_kind` names a hitbox's shared kind; `xg_sound_guess` derives one from the element and damage (< 5
S, < 10 M, < 17 L, else LL); `XgRules.play_hit` plays a game's own or its nearest to a shared kind. The per-game maps are in each
game's adapter (claims `melee.audio.hit-sfx-kinds`, `ssb64.audio.hit-fgm-kinds`; SSB64's levels stop at L, so LL plays L).

**Clank sounds.** Melee (ftColl_800784B4: 0x6A, or 107-109 when both hitboxes are slashes), Smash 4 (`S4_COMMON_CLANK` on
ReboundStop) and Ultimate (`se_common_offset`, REBOUND_STOP) have one; SSB64 and Brawl have none of their own. A winner whose
game has none gives the sound to the other side's game rather than leaving the clank silent.

**Setting.** "Cross-game hit sounds" (Settings > Audio; `settings.ini` `xg_hit_sound`, `--xg-hit-sound`): *attacker's game*
(the rule above, default), *victim's game* (the victim's game plays the shared kind on the victim), or *stage's game* (the
stage's game plays it; its native sound when the attacker is of the stage's game, otherwise the shared kind on whichever body
is of its game, or with no owner entity when neither is). It changes only which bank a foreign hit's sound comes from.

**Cosmetic only.** The routing reads the frame's `XHit` and emits cosmetic events (`sim_emit`); nothing the sim reads
changes. A sound from a game other than the entity's goes out under `Sim.emit_as` as that game's event with entity -1 (an
adapter would otherwise read the entity's kind in the wrong game), its key unique (`seq` bit 30, the entity in bits 20-29).
`Sim.emit_as` and the clank mute (`Sim.xg_clank_mute[]`) are step context, not snapshot state; the setting is a presentation
global (`xg_sound_set_mode`) with no effect on the sim.

**Loudness.** In a multi-game match each game's hit sounds play at a per-game level (`app/audio.c` `kHitLevel`: SSB64 0.87, Melee
1.00, Brawl 1.00, Smash 4 0.52, Ultimate 0.63), measured with `build-fe/hitloud` as K-weighted loudness of each game's common hits,
so Smash 4's and Ultimate's louder-mastered hits sit with the older games'. A one-game match plays its hits as the game does.
`SM_AUDIO_HITLOG=1` logs each hit and clank sound with its game, id and level (`=2` every sound); `SM_AUDIO_HITMEASURE=1`
measures the hits of an offline render as mixed. `--demo-xg` renders cross-game contacts headless (`--audio-wav`); the unit test
`core_xhit_sound` covers routing by setting, fallbacks, and the clank winner and mute. A throw's hit has no hitbox, so its sound
is the thrower's game's shared kind derived from element and damage.

## 3. Players with several bodies, and swaps

The layer needs only these properties from ARCHITECTURE's players-and-bodies model:

- **A hit targets a body.** Detect, `XHit`, `in` and `back` are per entity. Nana, Luma and a Pikmin are bodies with their own
  hurtboxes, percent (or HP), hitlag and reaction.
- **Credit and ownership are per player.** `HitEvent.owner` resolves to a player (port); KO credit, stats and the "don't hit
  your own bodies or teammates" filter (`can_target`) ask the player. Across games the only filter the layer applies itself is
  "same player or same team (when team attack is off)".
- **All bodies of a player come from one game** (partner bodies and transformations are that game's), and a swap never changes
  `Entity.game`. (The gimmick modes of §18-§21 relax this by giving a player several bodies of different games.)
- **Grabs capture a body**: grabbing Nana captures Nana. A multi-body grabber is the grabber's game's rule.
- **Stocks** are per player; which body's KO costs a stock is the player's game's rule.

## 4. Mechanics that don't translate

Handling: **translate** (works across games with a mapping), **approximate** (a simplified rule), **disable** (off in
cross-game pairs or mixed matches), **native** (only concerns the fighter's own game).

| Mechanic | Games | Problem | Handling |
|---|---|---|---|
| Kirby's inhale and copy | all five | the copy is Kirby's game's version of the victim's neutral special | **translate** by canonical fighter id (`data/fighters.toml`): Kirby gets his own game's copy if it has one, else **disable** the copy (swallow, damage and spit only). Inhale is a command grab (§2.10) |
| Pokémon Trainer type effectiveness | Brawl | a victim-side multiplier by element | **translate** through the shared element enum; other games' Pokémon take nothing extra |
| Stamina mode | Brawl on | a match mode | **disable** in mixed matches |
| Rage, 1v1 multiplier | Smash 4, Ultimate | attacker-side | **translate** in `kb_mul` / `damage` |
| Balloon knockback, hitstun speed-up | Ultimate | victim physics | **native** |
| Buffering, DI, LSI, hitstun cancel, meteor cancel, crouch cancel | per game | input interpretation and victim rules | **native**: each fighter reads the same pad through its own policy |
| Tripping | Brawl, Smash 4 | random trips; a hit's trip chance | **native**; `XHit.trip` is used only by games that trip |
| Footstools | Brawl on | the jumper's game detects, the stool's game reacts | **translate** onto victims whose game has a footstooled reaction, **disable** onto SSB64 and Melee (no game here simulates the footstool jump yet, so nothing crosses) |
| Ledge trump | Smash 4, Ultimate | the holder may have no trumped state | **approximate** (§1.5) |
| Jostle | all but Brawl | | **translate** (§1.6) |
| Grabs, throws | all | thrown animations are per-game | **approximate** (§2.10) |
| Grab-vs-hit priority, clanks, transcendence | differ | pair rules | grabber's game's rule (§2.10); per side (§2.8) |
| Parry, powershield reflect | Melee, Ultimate | defender's | **translate** (§2.7) |
| Elements | all | ids differ | **translate** (§2.5) |
| Sleep, bury, freeze, flower, dark | various | effects need victim-side states | the victim's game's own state if it has one (Melee's DamageSong for sleep); else **approximate** as a normal hit |
| Items, assist trophies, Poké Balls | all | whose items; a held-item interface per game | **disable**: no game here spawns an item entity in a mixed match (Melee's turnips and Link's bombs aren't simulated past the pull) |
| Multi-body fighters (Luma, Pikmin, Nana, Pyra/Mythra, Zelda/Sheik) | several | per §3 | each is its own game's; a companion is never caught across games (`xg_grab_reach` refuses it); bodies of one player never grab each other |
| Steve's blocks, Min Min's arms, Kazuya's inputs | Ultimate | terrain and inputs | blocks are runtime pieces any game's fighters collide with (§15); the rest **native** |
| Respawn invincibility, revival platforms | per game | the fighter's own flow on the stage's respawn point | **native** with shared points (§1.4) |

## 5. Rollback and netplay

- **Snapshot.** The World up to the entity cap; each entity's `game_ext` holds its own game's state, and `World.game_ext[game]`
  has a block per game. The layer adds nothing persistent: `XHit`s live in the hit log (cleared every step) or in each
  game's own per-frame damage state, which is in its ext.
- **Determinism.** Every game is plain f32 under `-ffp-contract=off` with no libm; the layer adds multiplies by constant f32
  ratios (30.0, 1/30) and table lookups. Cross-game loops run in slot order.
- **MatchAssets.** A mixed match's builder runs each game's `*_match_begin`, adds each fighter through its own game, sets the
  stage from its game, builds the scaled stage views, and ends each game. `match_assets_hash` covers every game's arena and
  the views, so a peer with a different import of any game in the match fails the handshake.
- **Content.** Every peer needs every game the match uses; the lobby says which is missing.
- **`NETPLAY_BUILD_ID`** bumps whenever what a peer computes changes (the synced menus, `World` layout, a game's behaviour on
  cross-game paths); see netplay.h.
- **Replays** record each slot's game in `MatchDesc`.

## 6. Frontend

### 6.1 Character select

Each player picks a game per fighter (the game picker on their panel), and any mix may lock in. Each player's fighter shows
its game's badge.

### 6.2 Stage and rules

- **Stage from any game** the peers have; the stage strip lists stages grouped by game.
- **Rules come from the match, not a game.** Stocks, time, team attack and items are the core's `MatchRules`; per-game rule
  toggles that belong to a fighter (Brawl's tripping, Melee's UCF) stay per fighter, in `MatchDesc`.

### 6.3 HUD

Mixed matches use **one shared HUD** (a house style: percent, stocks, name, the fighter's stock icon from its own game's
art). The per-game styles in `hud.c` remain for same-game matches.

**The off-screen bubble** (`magnify.c`). In a mixed match every fighter's bubble takes the stage's game's size, place and
framing and keeps its own game's look (ring, inside, arrow); it shows only when the fighter's middle is past 0.65 of the way
from the blast rectangle's middle to its edge on either axis (`MAG_NEAR_BLAST`). A single-game match keeps its game's rule
(every game shows it whenever the fighter is off the screen).

### 6.4 Camera

The camera is presentation; nothing in the sim reads it. A mixed match uses **the stage's game's camera** when it exists
(Melee's `matchcam.c`, Brawl's, Ultimate's, SSB64's framing, Smash 4's follow-all), fed per-fighter inputs (box extents, box
mode) from a generic source for fighters of other games: the collision diamond in modern units. §22.4 covers how a foreign
fighter's KO is framed.

### 6.5 Rendering and audio

- **Models**: each fighter is drawn by its own game's renderer (scaled by `unit_scale`), the stage by its game's. Lighting
  uses the stage's game's lights for everyone, with per-game stand-ins where a game's shading needs its own.
- **Effects** follow the same factor (`sm_units_to_stage`): the house effects convert every position and size they derive
  (hit sparks, shield hits, clanks, dust, KO blasts, shield bubbles) into the stage's units, the hitbox's from its
  attacker's and the hurtbox's from its victim's; a game's own adapter draws in its units under a camera in them.
- **Audio**: `audio.c` keeps one adapter per game (`AuGame game[SM_GAME_COUNT]`). A mixed match builds an adapter for every
  game present: each fighter's sounds from its game, **stage music from the stage's game**, contact sounds per §2.13, at
  per-game hit levels.

## 7. Verification

No emulator can trace a cross-game match, so what is traceable stays exact and the rest is checked by invariants.

1. **Same-game regression stays exact.** Every `tests/<game>` scenario passes unchanged; same-game pairs don't enter the
   layer (§2.1).
2. **Loopback identity (the main tool).** `--xg-loopback` (`MatchRules.xg_loopback`) sends *same-game* pairs through `out` →
   `XHit` → `in` / `back`; every trace scenario of every game must produce **byte-identical** output to the plain run. A lossy
   element map, a missed attacker read, a wrong hitlag handback or a unit slip shows as a diff on a named tick. It also
   covers throws in all five games (the grabber lets go natively, then the throw's hit goes to the victim game's
   `release(THROW)` as an XHit), the grab search's geometry in Brawl, Smash 4 and Ultimate (`xg_grab_touch_loopback`), and
   Smash 4's and Ultimate's articles (`XgRules.articles_loopback`). It does not cover the capture, hold and pin (a game's own
   pairs keep their native capture), SSB64's and Melee's grab search, or SSB64's, Melee's and Brawl's articles. Deliberately
   wrong decodes (growth × 1.5, an inverted grab test, a skipped clank) must make the traces differ.
3. **Invariants on mixed scenarios** (`xgamesim`, `engine/frontend/tools/xgamesim.c`; scripted and random inputs, input modes
   such as `--inputs ledge|grab|proj|trade|ride|random`, and `--grab-priority grabber|grab|hit|both`):
   - *Victim rule*: game A's move on a game-B victim gives the same knockback as B's own formula applied to the move's
     `XHit` (each game's accessor: `ssb64_xg_knockback`, `melee_knockback_at`, `brawl_knockback`, `sm4sh_xg_knockback`,
     `ult_xg_knockback`), to 1e-4 relative.
   - *Symmetry*: swapping ports changes nothing but ids; mirrored scenarios give mirrored results, up to the first KO, where
     both games are mirror-symmetric on their own.
   - *Hitlag pairing*: attacker and victim leave hitlag on the same tick (§2.6); a trade gives each victim its own game's.
   - *Units*: a fighter stands on another game's floor, jumps to its native height × the scale ratio, teeters and grabs the
     ledge; the reverse on Dream Land.
   - *No cross-writes*: a canary past each fighter's own extension block never changes.
   - *Holds*: both sides fighters, the held one within 40 units, no hold past 1500 ticks.
4. **Rollback identity.** `--rollback-fuzz` and `--snapshot-test` on mixed scenarios; netplay tests with mixed matches
   through a local peer pair under latency, jitter and loss end with desync 0.
5. **Fuzz.** Sanitizer builds over every pair of games and stages with random inputs; `smfuzz` plays mixed matches (§22).
6. **Golden replays and visual sanity.** Recorded mixed matches with per-tick checksums as fixtures, and `--screenshot` runs with
   the debug overlay reviewed by eye when the layer changes.

## 8. Implementation plan

The boundary was built in four milestones, each described as built in its own section:

| Milestone | Content | Section |
|---|---|---|
| **M7a: two games, one stage** | Melee vs Brawl on a Melee stage (same units): `XHit`, `XgRules`, the cross-game Detect pass, the no-cross-write guards, the EnvRules split, a multi-game `MatchAssets` builder, `--xg-loopback` | §10 |
| **M7b: all five games** | SSB64 (scaled stage views, box hurtboxes, integer percent), Smash 4, Ultimate adapters; shared element enum; per-side clanks; ledge trump; cross-game jostle; blast zones per view | §11 |
| **M7c: grabs and projectiles** | capture/release with published hold points, pummels, throws as `XHit`s, mash; articles through the boundary (hits, reflect, absorb, projectile clanks) | §12 |
| **M7d: players with several bodies** | Ice Climbers, Rosalina and Luma, Olimar's Pikmin, Zelda/Sheik, Pyra/Mythra across games; Kirby's copy by canonical id | §12.7 |

The §9 match rules landed with the milestone that needed them (`xgame.hitlag` in M7a; `xgame.ledge_trump`, `xgame.size` and
the shared HUD in M7b; `xgame.grab_priority` in M7c).

**Standing risks.** Per-game victim code is more entangled than a table shows (the loopback measures it); a foreign victim held
in its own captured and thrown poses looks stiffer than a native throw; SSB64's fighters are ~20% smaller (the fix is `xgame.size`, not the unit); stage hooks that
read fighter ext must go through core fields; the hit log (48 events a frame) is tight with four fighters trading clanks. Every
special with a victim-side effect needs a cross-game case: native if possible, else disabled, recorded in §4.

## 9. Decisions

Rules 1-4 are **match rules** the players toggle on the select screen (`MatchRules`, synced like the other rules, part of the
match's hash); each hook reads the rule instead of hard-wiring a choice.

| # | Rule | Options | Default |
|---|---|---|---|
| 1 | `xgame.hitlag` (§2.6) | victim's game sets both / both freeze for the longer | victim's game |
| 2 | `xgame.grab_priority` (§2.10, §12.1) | grabber's game's rule / grab wins / hit wins / both resolve | grabber's game |
| 3 | `xgame.ledge_trump` (§1.5) | trump and release the holder into its own fall / exclusive ledge | trump and release |
| 4 | `xgame.size` (§1.2) | home sizes / normalised heights (SSB64's scale in a mixed match is 1/30 × 1.25, `sm_game_scale`, `SM_XG_SSB64_SIZE`: about the mean of Mario's, Fox's and Pikachu's height ratios; built as a unit change so SSB64's bodies, reach and movement grow together) | home sizes |

The core's `tiebreak` rule (`MatchRules.tiebreak`, the select screen's TIES toggle; research/port_priority.md) also applies:
a tie between two games' fighters (both grab, both catch one ledge, equal hits on a third) uses the same helpers
(`sm_tiebreak`, `sm_tiebreak_prefer`, `sm_ledge_tie`, the drawn Grab phase), so port priority never decides a mixed match
unless the players pick port order.

5. **HUD** (§6.3): one shared HUD in mixed matches.
6. **Items** (§4): none in mixed matches.

## 10. As built: M7a

Melee and Brawl fighters meet on a Melee stage: `engine/core/sm_xhit.[ch]`, Melee's and Brawl's halves at the end of
`melee_hit.c` and `brawl_hit.c`, the multi-game builder in `engine/frontend/assetcache.c`, the select screen, HUD, camera and
audio routing in `engine/frontend` (FRONTEND §3.7), and `xgamesim` for the invariants.

### 10.1 The boundary as built

The hooks of §2.2 are as built. Details worth knowing:

- A clank pair is tested once, from the lower entity index, and that entity's game logs first.
- XHit adds to §2.2: `credit` (Melee's thrown fighter credits its thrower), `self`, `hitlag` (the attacker game's own number,
  for the `LONGER` rule), flags for Melee's phantom memory and grab conditions (`XHF_PHANTOM_SEEN`, `XHF_HOLDING`,
  `XHF_HOLDS_TARGET`), and `native[4]`. `kb_damage` is the `d` of the knockback formula as the attacker's game has it, and each
  victim's formula takes it as given.
- Attacker hitlag across games is computed by the victim's game (Melee: `ftCommon_CalcHitlag` without crouch or vibration;
  Brawl: `calcHitStopFrame` with the hitbox's multiplier) and applied by the attacker's game in its Resolve. Within one game
  (the loopback) the attacker's own formula *is* the victim game's, so it keeps computing natively; the handback of records,
  damage dealt, phantom memory, staling, shield push and clank outcomes is exercised by the loopback.
- Shield push is a signed x speed computed by the defender's game (Melee: `x3E0`/`x3E4` on lightshield × damage; Brawl: IC
  3252/3253), applied by the attacker's along its floor; the attacker still needs to be grounded.

### 10.2 Divergences and approximations

Phantom hits (Melee's hitbox tips) from another game's hitbox are not noted across games. An inert hitbox (`XHF_INERT`: Melee's
Raptor Boost and Gerudo Dragon start, Peach Bomber) on another game's fighter or shield is a touch alone (`sm_xhit.c inert_touch`):
the victim's game takes nothing in and the attacker's notes whom it touched; Melee's combo counter doesn't count another game's victims; Brawl's hitlag multiplier scales a Melee victim's
hitlag.

### 10.3 Verification

`--xg-loopback` is byte-identical for every Melee and Brawl scenario and every other game's suite with it off; a deliberately
wrong decode makes traces fail. `xgamesim` (Melee Fox vs Brawl Meta Knight and other pairs on Final Destination, Battlefield
and Yoshi's Story) checks the victim rule, hitlag pairing, symmetry, no cross-writes, rollback and snapshot identity, and an
ASan + UBSan build over many configurations. Session and netplay: FRONTEND §3.7.

## 11. As built: M7b

Fighters of all five games meet on stages of any game (§17 lists the stage coverage). Smash 4's and Ultimate's `XgRules` sit in
`sm4sh_hit.c`/`sm4sh_damage.c` and `ult_hit.c`/`ult_damage.c`, SSB64's in `ssb64_hit.c`.

### 11.1 The three new halves of the boundary

| | SSB64 | Smash 4 | Ultimate |
|---|---|---|---|
| `XHit.damage` | the staled whole damage | dealt (staling, freshness 1.05) | dealt × the 1v1 multiplier |
| `kb_damage` | the damage | d' = d·(1 − (1 − S)·0.3) | d' likewise |
| `kb_mul` | 1 (both handicap terms stay in its own formula) | rage | rage (1 on set knockback) |
| `dir` | from positions | −facing | −facing |
| clank-capable | only while grounded (margin 10, later-only pairs) | every hitbox (ReboundStop for the stronger priority's hitlag) | `SM_HBF_CLANK`: every fighter hitbox, so only weapons are transcendent; margin `rebound_power_diff` |
| a foreign hit's percent | whole: `(s32)(damage + 0.999)` | as given | as given |
| hitlag handed to a foreign attacker | `ssb64_hitlag` on the connecting damage (× 1.5 electric) | `hitlag_frames` | `hitstop_frames` (shield 0.67, electric) |
| push off its shield | none | `dealt × CP217 + CP218` | `shield_rebound_speed_*` |

`Hitbox.sound` holds the hit sound as Smash 4 (level | type << 8) and Ultimate (attr | level << 8) encode it, so `element` is the
element everywhere. Approximations: Smash 4's elements beyond electric cross as opaque ids; a foreign capsule hitbox meets SSB64's
box hurtboxes as a swept segment; an SSB64 attacker with contacts on both its own and another game's fighters in one frame takes
the longer of the two hitlags.

### 11.2 Units and stages

`MatchAssets.view[game][size]` (`StageView`, `sm_assets.h`) is the stage as each other game's fighters see it, built by
`match_assets_build_views` once the match's assets are complete (derived, not serialized):

- positions, points, blast zones, camera and bounds in that game's units (× k, the stage's scale over the game's);
- materials through the shared enum (`EnvRules.material_out` / `material_in`);
- each line's raw game flags made from its shared surface flags (`EnvRules.surface_in`); other games' point kinds cleared;
- SSB64's polylines split into chained segments for games that only know segments (`EnvRules.polylines`).

The game whose code runs sees its view: `Sim.view_game` is set by `world_step` for every entity's hooks, and `world_stage` /
`world_stage_view` return that game's view, so no game module needed changing to walk another game's stage. The stage game's
`line_link` and `remap` run through the view (`remap_via_stage`, `link_via_stage`). Spawn and respawn points come through the
view.

### 11.3 Ledges, body push, size

Ledge trump, jostle and size are §1.5, §1.6 and §9 rule 4. Smash 4's and Ultimate's catches ask `xg_ledge_catch`; the core's
`ledge_occupancy` looks at its own game only and asks `xg_ledge_taken` for the rest. Rendering, the camera and the debug draw use
`sm_game_scale` too.

### 11.4 Frontend (FRONTEND §3.7)

- The select screen runs any mix of the five games. The strip lists every game's mixed-match stages with their badges, and the
  match's game is the picked stage's. The HITLAG, LEDGE, GRAB and SIZE rules act.
- Rendering: SSB64's fighters on another game's stage, and the other games' fighters on an SSB64 stage, are drawn in the
  stage's view scaled to their units (`models.c` `unit_view`).
- The bot fights in canonical units; `smpeer --stage-game` and the app's `--stage-game` name whose strip `--stage` indexes.

## 12. As built: M7c

Grabs and projectiles cross between all five games: `engine/core/sm_xhit.[ch]` (the holds, the article pairs, the reflectors),
each game's grab and article half next to its own grab and article code, `World.xholds` (8 holds at once), and the frontend's
GRAB toggle.

### 12.1 Grabs

The grabber's game finds and drives the grab; the victim's game only answers for its body and poses it.

| Step | What runs | Hooks |
|---|---|---|
| search | the grabber's own search over every fighter; another game's candidate is reached through `xg_grab_reach`: the victim's consent (`capturable`: not intangible, held, dead, grabbing, capture-immune) and its geometry (`test_grab` on the grab box as an XHit in its units); the nearest rule and ties stay the grabber's | `capturable`, `test_grab` |
| commit | `xg_capture`: `xgame.grab_priority`, then the victim's `capture` puts it in its own captured pose (hitboxes, shield and reflector off, no link to the grabber) and the pair is recorded in `World.xholds`; the grabber's game enters its own CatchPull | `capture` |
| held | the victim skips Act, Move and Collide (`world_step`); `held` advances its captured animation; after everyone else's Place it is pinned: its anchor (`hold_anchor`) on the grabber's hold point (`hold_point`, converted to its units), facing the grabber, velocities cleared; its height is pinned only while it is airborne or carried, and never under a grounded holder's floor (a down throw's hold point dips below the feet); the pair doesn't push each other (`xg_jostle_other` skips a hold's two) | `held`, `hold_anchor`, `hold_point`, `pinned` |
| pummels | any hitbox of the holder that reaches the held fighter is a pummel: damage only (`held_hit`), the holder told as for a hit | `held_hit` |
| throw start | the grabber's game enters its throw and calls `xg_hold_thrown` with the direction (forward, back, up, down); the victim's `thrown` puts it in its own thrown state for it: SSB64's ThrownCommon, Melee's ThrownF / B / Hi / Lw, Brawl's Capture_Thrown with motion 119 / 118 / 120 / 121, Smash 4's Thrown with its own Thrown motions, Ultimate's THROWN with `thrown_f` / `_b` / `_hi` / `_lw`; the hold's recorded state becomes that one, so `xg_holds_step` doesn't read it as a let-go, and the victim stays pinned to the hold point | `thrown` |
| throw | the grabber's game lets go natively and describes the throw's hit as an XHit at its throw point (`xg_throw`); the victim's `release(THROW)` launches it by its own formula, weight and hitstun | `release` |
| end | after Late, `xg_holds_step` checks every hold: a victim whose game changed its state frees the grabber (`let_go`); a grabber that stopped holding drops the victim (`release(DROP)`); the grab timer runs down with the victim's mashing (a new button or a stick flick past 40) and cuts the grab (`release(CUT)`) | `holding`, `let_go`, `hold_timer` |

Per game, the hold point is SSB64's `joint_itemheavy_id`, Melee's grab joint, Brawl's and Smash 4's ThrowN, Ultimate's throw; the
captured pose is CapturePulled (SSB64, Smash 4), CaptureWaitHi / Lw (Melee), Capture_Wait (Brawl), CaptureWait (Ultimate); SSB64
has no mash (its own `throw_wait` throws after 60 frames) and Melee's grab timer is percent × x368 plus standing and handicap
terms. The throw's XHit is the game's own throw hit description (`FTThrowHitDesc`, xDF4[0], Brawl's 06 0E, `Throw_Specifier`,
`ATTACK_ABS`: staled damage, the unstaled or d' as `kb_damage`), and the victim's game launches it with its own formula and
weight (Melee's throw weight constant x10C is not used).

The generic grab timer (Brawl's, Smash 4's and Ultimate's own aren't simulated: their grabs hold until a throw) is 90 frames
plus one per percent, at most 300, less 6 a mash (`xg_hold_timer_generic`).

**The throw check.** `xgamesim --throw` (ctest `xgame_throw`, `--check`) has SSB64 Mario, Fox, Donkey Kong and Kirby and each
other game's Mario grab a Mario of every game on Brawl's Final Destination, pummel (not SSB64: its A throws), and throw in every
direction the grabber's game has (SSB64: forward and back). For each case it records the victim's status and motion while held
and through the throw, and fails when a held victim isn't in a capture status, a thrown one isn't in a thrown status, a clip is
missing, or the victim isn't launched. Before `XgRules.thrown`, every victim of another game stayed in its captured pose through
the throw. Two fixes came out of it: SSB64 Kirby's forward throw now counts as holding (ThrowF, ThrowFFall, ThrowFLanding) and
sets both fighters' `is_ignore_dead` as the game does (ref: ssb64 src/ft/ftcommon/ftcommonthrow.c:ftCommonThrowSetStatus,
src/ft/ftchar/ftkirby/ftkirbythrowf.c:ftKirbyThrowFFallSetStatus), so the jump no longer star-KOs both on a taller stage; and a
Melee victim released by a throw is placed as airborne (`melee_xg_release`), so it no longer lands in DownBoundU.

**The grab matrix.** `xgamesim --throw --matrix` runs a light, a heavy and an odd-skeleton fighter of every game (and the
fighters the playtests named: SSB64 Kirby, Brawl Marth, Ultimate Mythra) grabbing every one of them on every game's platform
stage (Dream Land, Battlefield in Melee, Brawl, Smash 4 and Ultimate), on the main floor and on a platform: a pummel and every
throw, SSB64 Donkey Kong's forward throw carried a few steps and thrown (ThrowFF). Besides the throw check's states it fails
when the grabber drifts more than half a unit from where its catch's wait began (its pull may still slide on the grab's own
motion), when the victim's lowest point (`coll.diamond.bottom`: Melee's airborne ECB rides above the feet) is under the pair's
floor or the main floor inside its span from the release to 60 ticks after, or when no throw comes out. `--quick` (ctest
`xgame_grab`, a few seconds) runs eight pairs on Brawl's Battlefield and Dream Land. It found three bugs (2026-12-31): a held
fighter's body box pushed its grabber of another game along the floor for the whole hold (Brawl Marth slid 23 units holding
Ultimate's Mythra; every game's push meets other games' bodies through `xg_jostle_other`, which now skips a hold's pair); a
down throw's hold point under the holder's feet pinned the victim inside the stage, and its release launched it from there
(through a platform, or 8 under the main floor); and SSB64 Donkey Kong's cargo let another game's fighter go at the pickup's
end. The cargo now crosses: the pickup lifts the victim with the heavy-item joint (a carry: pinned in height, no grab timer),
the shouldering deals its 8 % (staled) as a held hit and turns the hold into a mash-out of percent × 0.08 + 14 mashes
(`xg_hold_mash`, which also has it ride on the joint, feet first; ref: ssb64 src/ft/ftcommon/ftcommoncapture.c:ftCommonCaptureShoulderedSetStatus), he walks, jumps, drops
and turns with it and keeps it through a hit under the heavy level (ThrowFDamage, as at home), ThrowFF and ThrowAirFF throw it
with their own hit, and a mash-out throws him back on his own percent and weight (ftCommonCaptureApplyCatchKnockback) while
the victim's game lets it go as from a grab.

**`xgame.grab_priority`** (`xg_capture`; `MatchRules.xg_grab_priority`): when the grab commits, the rule decides what the
victim's hitboxes that would hit the grabber this frame do. GRABBER: the grabber's game's own (`XgRules.grab_priority`: SSB64,
Melee, Smash 4 and Ultimate grab first, Brawl resolves both). GRAB WINS: the capture turns them off. HIT WINS: the grab whiffs and
the search goes on (the hit lands in Detect). BOTH: the capture goes ahead and those hits are kept (`SM_XC_PENDING`,
`XHF_DEFERRED`) to land on the grabber at the start of its Detect; the grabber's reaction then drops the victim.

**Command grabs.** Melee's Falcon Dive and Dark Dive (the only command grabs simulated in Melee) catch only their own game's
fighters; another game's passes through (their callbacks read the victim as Melee's). Ultimate's template specials with a
catch box and Brawl's specials with one (06 0A: a common Catch_Pull, then an automatic forward throw) run the common grab, so
they catch any game's fighter. §24 lists the command grabs that cross and those that don't.

**Where this differs from §2.10.** A held fighter doesn't run its own captured states: the boundary moves it. Melee's aerial-throw
pause and hitlag partner, and SSB64's release-by-damage throw, don't cross: a hit on the holder drops the victim.

### 12.2 Projectiles

An article of game A meets a fighter of game B through `xg_detect_pair` like two fighters: A's `out` describes the article
(`XgRules.articles`), B's hooks take it in and A's `back` records it on the article (its game ends, bounces or lets it pierce in
its Resolve), all in B's Detect. Before B's shield and body, B's reflector (`Hits.reflect`) is tested: a reflect goes through
`article_reflect` with B's multipliers (applied by A's game: `ArticleRules.reflect`), an absorb through `article_absorb`, and B's
game reacts (`XgRules.reflected`). A shield stops an article only when A's game says it is shieldable.

An article is described by its game's own rules (SSB64 weapons: staled whole damage and WPAttackColl's knockback, sent the way
it flies; Melee items: the hitbox's damage sent by its velocity; Brawl articles: the bullet's power with owner's staling and
×1.05; Smash 4 and Ultimate: `sm4sh_xg_describe` / `ult_xg_describe` with the owner's staling and rage). A shot another game's
reflector turns takes the reflector's multipliers by its own game's reflect rule (SSB64's cap, Melee's `art.dmg_mul`, speed and
life multipliers elsewhere).

**Ownership and credit.** After another game's reflector takes an article over (`article_hand_over`), its owner and credit are
a foreign fighter, which each game's article code treats as nobody (Melee's `melee_item_owner` answers NULL, the others'
staleness owners skip a foreign credit): a reflected shot stales nobody. KO credit goes through `HitEvent.owner`.

**Projectile against projectile**: `xg_detect_articles` (once a frame, before Detect) pairs two games' articles whose hitboxes
are clank-capable in their own games and touch, each side through its own `ArticleRules.clank`. None of the simulated articles
is clank-capable against articles. **Counters**: Melee's Marth and Roy counter through their shield-hit callback, which the
shield path feeds across games; Ultimate's template counters scan every hitbox in their own units. No game simulates an
absorber that is turned on, but the core path (`article_absorb`) exists.

### 12.4 The loopback

See §7: throws in all five games, the grab search's geometry in Brawl, Smash 4 and Ultimate, and Smash 4's and Ultimate's articles go
through the boundary under `--xg-loopback`. Footstools and items don't cross because no game here simulates the footstool jump
or spawns an item entity in a mixed match; companions (Luma) are never caught across games.

### 12.7 Known gaps

- Players with several bodies across games, holds included (a companion held across games, Nana grabbing while Popo holds, a
  transform while held), and a trump releasing the right body.
- A pummel across games is damage only: the victim doesn't play its own CaptureDamage.
- SSB64 Donkey Kong's cargo carries another game's fighter upright in that fighter's captured pose, its feet on his
  heavy-item joint (`XHold.ride`; no Shouldered pose: §2.10), where his own game's victims lie across his back (divergence
  `ssb64.xg.cargo-pose`). Before the feet were put there its middle was, which sank it into his body.
- A held victim of another game shows its game's generic thrown animation, not the thrower's own (no retargeting, §2.10).
- A fighter's hitbox against another game's article (clank, setoff), and Melee's shield bounce across games.
- The grab timers Brawl, Smash 4 and Ultimate really have (the generic stand-in until then), and Ultimate's hit-beats-grab rule.

## 13. (unused)

## 14. (unused)

## 15. Runtime collision pieces

Steve's blocks are stage collision a fighter makes while the match runs. The core has **runtime pieces**
(`engine/core/sm_piece.[ch]`): a pool of entity-owned boxes in `World` that every game's fighters meet through their own
environment code in their own units, in any game's match. Steve (Ultimate, `ult_ft_pickel.c`) is the first game code to use them.

### 15.1 Data: a piece is stage lines

- **Geometry** is appended to every `Stage` at asset build (`stage_add_pieces`, `sm_stage.h`) and to each `StageView`:
  `SM_MAX_PIECES` (32) slots × 4 lines (`SM_PL_TOP` floor, `SM_PL_LWALL`, `SM_PL_RWALL`, `SM_PL_CEIL`), each slot a unit box
  linked as a closed box. It is derived, so the assets' bytes and hash are unchanged.
- **State**: each slot has three objects in `World.stage.obj[SM_PIECE_OBJ0 + 3·slot + {TOP, WALLS, CEIL}]` (`SM_OBJ_OFF` while
  empty; placed by `offset` and `lin`); `StageState.nobjects` stays the stage's own count, so no game's per-object loop reaches
  them. `World.pieces` (`PieceState`, POD) holds flags, owning game, shared material, owner entity and serial, the owner
  game's kind and 8 words, position and size (stage units), `vel`, `drift`, HP and hit records.
- **Flags** (`SM_PIECEF_*`): `WALLS`, `CEIL` (a solid box is both: `SM_PIECE_SOLID`), `PASS` (drop-through top), `LEDGE`,
  `HITTABLE`, `NOTOP`.
- **Units.** A piece lives in stage units; the API (`piece_spawn`, `piece_place`, `piece_set_drift`, `piece_pos`, `piece_size`,
  `piece_overlap`) takes and gives the calling game's units, and `world_stage_view_for` scales the pieces' objects as it scales
  the stage's.

### 15.2 The line index space

Every view's lines are `[0, piece_line0)` the stage's own, then `[piece_line0, nlines)` the pieces' slots; a view's `line_orig`
maps slot lines to the stage's (`xg_line_key`), so ledge identity covers pieces too. Game code stays off absent slot lines with
`stage_line_own` / `stage_line_piece` / `stage_line_absent` (`sm_stage.h`) and `world_line_flags` / `world_line_absent`
(`sm_piece.h`). The resolver runs the stage game's `line_link` and `remap` for the stage's own lines only; a body whose floor (a
piece) vanished runs off. Each game's ledge searches skip absent slot lines, and projectiles meeting the stage test a piece's
lines from the live view, so a block stops a laser of any game.

### 15.3 What each game's fighters do on a piece

Nothing per game beyond §15.2: landing, standing, edges, walls, ceilings, drop-through and ledges are each game's own
environment rules on lines, and the carry is each game's own floor-speed rule (§17.2).

Hits: `pieces_detect` (after every game's Detect) tests each live entity's active hitboxes against `HITTABLE` pieces in the
attacker's units (a swept sphere against the box grown by the radius). One contact per attacker, piece and frame; each reaching
group touches the piece again only once its hitboxes are made anew or are gone. The damage is the attacker game's
(`XgRules.piece_damage`); the piece's game (`PieceRules.hit`) owns its HP and breaking; nothing goes back to the attacker.
`pieces_step` runs after `stage_step` (each piece's `vel` reset to its `drift`, then `PieceRules.step`), so riders see this
frame's move like a moving platform's.

### 15.4 Rollback and netplay

All piece state is `World` (`PieceState` and the slots' objects), snapshotted with the rest; spawn order is the lowest free slot
and the serial counts spawns, so a resimulation gives the same bytes. The geometry is derived from the stage on every peer.

### 15.5 Steve in Ultimate

The block is the aerial neutral special (SPECIAL_N3, Create Block), mining is the grounded neutral special (SPECIAL_N1, held),
and the down special is TNT (claims `ult.pickel.*`; approximations in divergences `ult.pickel.*`).

- **Materials** in `UltExt` (WorkModule ints 0x100000BD..C3): the match's start (36 dirt, 18 wood, 3 iron, 2 redstone), shared
  cap of 100 for dirt..iron and rare caps (gold 12, redstone 15, diamond 5), kept across stocks.
- **Mining**: hold the special on the ground; a dig every 14 frames adds the next entry of the stage-common table (100 fixed
  entries, no RNG).
- **Create Block**: in the air, frame 6 places a 10 × 10 block in the grid cell under Steve + (0, −7.5) if the cell is blank; it
  costs dirt 2, wood 2, stone 1 or iron 1 or fails; a ninth block takes the oldest (generate_max 8); the next waits 60 frames
  and a landing.
- **The block** (a piece of kind 0x1AE): solid, no ledges, doesn't fall; HP 8 / 12 / 16 / 20 by material; decays 0.02 a frame,
  × 8 for 18 frames after a fighter of any game lands on it; gone after 3600 frames; every game's attacks take their damage off
  its HP.

#### 15.5.1 The rest of his kit

Tools (four tools × five materials with durability rows), crafting at the table, mining while walking and jumping, continuous
Create Block, the minecart (a weapon whose body is also a `HITTABLE` piece; it catches Ultimate fighters only), the elytra, TNT
(lit by hits, its life's end, or the pressure plate, a `NOTOP` piece pressed by any game's grounded fighter) and the anvil.

### 15.6 Verification

`frontend_pieces` (ctest) puts a scripted box on each game's flat stage under each game's fighter: it lands on it, rides it,
dashes off its end, is stopped by its wall, drops through a drop-through one and stays on a solid one, and falls when it
vanishes; mixed fighters stand on one box; a restore and resimulation across a spawn, a drift and two destroys is byte-identical.
Steve with other games' fighters: mining gives exactly the stage-common table's entries, an aerial special makes a block, another
game's fighter breaks it, nine blocks leave eight. Every game's trace suite is byte-identical with pieces present. Steve is DLC
and has no emulator trace. `--demo-steve` draws the blocks as hatched boxes.

Gaps: no models for pieces; hitlag on a block isn't modelled; a fighter caught inside a new block is pushed out by its own
environment code or stands in it; `pieces_detect` approximates a capsule hitbox by its first centre's sweep.

## 16. Shared fighter behaviour: Fox's Blaster and Reflector, Smash 4 + Ultimate

Smash 4 and Ultimate fighters are largely the same program (Ultimate's code is Smash 4's recompiled: the same module calls in the
same order, the same status-work variables renumbered, the same parameters reordered). A special's behaviour is therefore
written once, driven by each game's own data, and checked in both games. Fox's neutral and down specials are the proof.

### 16.1 The survey: Smash 4's MSC beside Ultimate's lua

Sources: `fox.mscsb` scripts 2328..2361 (`smdev script sm4sh fox --msc N`) and Ultimate's `lua2cpp_fox` (read through
`probes/switch/lua_status.py`), with each game's params (`smdev params sm4sh|ultimate fox --vl`). Function by function (pre,
main, substatus, loop, end check, end, the reflector's pre, init, set-up, loops, hit main / loop, change_status's clear flags)
the two agree, with four **logic** differences, all Ultimate's: after a reflector that ended in the air the fighter's own
`air_accel_y` applies (`REFLECTOR_LANDING`, read in the reflector's exec and main start and written by its end); and the
reflector's end loop has a cancel check (the cancel window's groups). Numbers differ in one place: `attack_frame` is 2 in Smash 4
and 0 in Ultimate, and the event's effect differs (Smash 4's runs SpecialLwAttack, the shine's hitboxes; Ultimate's hitbox is
`game_speciallwstart`'s). Every other parameter agrees (blaster bullet speed 7, life 22, shoot offset 6 / 1.2; reflector stop
frames 4, air_start_x_mul 0.5, air_accel_y 0.027, init_keep_frame 20, size 8.5, multipliers 1.4 / 1.4 / 1; turn_stick_x −0.25).
Status kinds, motion kinds, work ids (the blaster's CONTINUE is status flag 0xD in Smash 4, 0xC in Ultimate), kinetic types and
terms are data. The bullet (an article) isn't shared yet: the two games' article systems differ more than the bullets do.

### 16.2 The design

- **Where.** `engine/games/shared/` (library `smshared`, linked by the sm4sh and ultimate modules): character code, so not
  `engine/core/` (which knows no game) and not one game's module. `shf.h` is the interface, `shf_fox.[ch]` Fox's specials.
- **Interface.** The shared code is written as the status functions both games have (pre, init, exec, main, loop, substatus,
  end) against `ShfOps`: the module calls the scripts make (StatusModule, WorkModule, MotionModule, KineticModule, GroundModule,
  ControlModule, PostureModule), the common-library routines, and the article, attack and reflector calls. A fighter's per-game
  data is a definition table (`ShfFoxDef`: status and motion kinds, work ids, terms, kinetic types, and where each parameter
  lives in that game's files). The code holds no state (everything is in the game's entity extension), touches no World or
  Entity directly, and needs nothing for rollback.
- **The genuinely different bits are data or ops, not branches**: `REFLECTOR_LANDING` is a work id that is 0 in Smash 4's table;
  the end's cancel window is a flag (`rf_end_cancel`); the jump out of a hit is each game's routine (`jump_check`); the
  reflector's attack event is each game's (`reflector_attack`).
- **Smash 4** (`engine/games/sm4sh/sm4sh_shf.c`): the ops are the MSC's own natives (`sm4sh_msc_sys`) and common-library
  scripts. The shared code runs *inside* the MSC runtime: in a fighter file whose listed scripts (Fox's 23 status scripts) match,
  it runs wherever the bytecode or a callback slot would call them (`sm4sh_shf_call`); the common library's status shift,
  control and system callbacks, the globals and every native stay as they were.
- **Ultimate** (`engine/games/ultimate/ult_shf.[ch]`): the ops are its module code, and a driver maps the shared functions onto
  its frame (enter = pre + init + main, exec = exec + substatus, main = loop, exit = end). `ult_ft_fox.c` keeps Fox's definition
  and what is Ultimate's module rather than Fox's code.

### 16.3 Smash 4: the shared code, with Fox's bytecode as the oracle

Fox's bytecode stays runnable as the **oracle**: `SM4SH_MSC_BYTECODE=1` at load runs every file on its bytecode, and ctest
`sm4sh_shf_oracle` wants the same bytes from both on 12 scripts (the traced Fox scenarios plus scripts for air blasters, booked
shots, the reflector held in the air, turned both ways, landing mid-loop and mid-end, a reflect left by spot dodge, both rolls and
a tap jump). Replacing only the fighter's own scripts keeps everything the MSC runtime does around them (the status shift
latching the command globals, the control callback each frame, the motion scripts' one-frame lag, the exec running through
hitlag) and checks the shared code on inputs no console trace covers; a hand port of Ultimate written without such a check had
missed five things the code does. A fighter moves onto shared code in Smash 4 when it is written for both games; until then its
MSC is both its implementation and its spec. The common statuses are C, so the command globals are latched when a special starts
from one, and the frame-3 turn is ported (claim `sm4sh.special.b-reverse`).

### 16.4 What shared code gained Ultimate

Claims `ult.fox.reflector-turn`, `-landing`, `-set-attack`, `change-status-clear`, `cancel-groups`: the loop's turn, the
REFLECTOR_LANDING set-up in the lua's order, the air groups in the cancel windows, the buffer cleared into the end, attacks
cleared after SET_ATTACK. Not modelled: the CAT2 stick escapes and the air B-reverse (`ult.shf.pad-cat2`), the attack event and
the turn's blend (`ult.fox.reflector-event`).

### 16.5 Verification

Every Smash 4 and Ultimate suite output is byte-identical to the pre-sharing build; `sm4sh_shf_oracle` passes; `--rollback-fuzz`
and `--snapshot-test` show 0 mismatches on Fox's scenarios in both games; `frontend_sm4sh_specials` and
`frontend_ultimate_specials` cover the specials on the ground, in the air and as a recovery.

### 16.6 The pattern for the next fighters

docs/PORTING.md §6.1 "A fighter in Smash 4 and Ultimate" is the how-to. Fox's shared code is ~350 lines, his per-game data ~60
lines in each game; the ops (~40 per game) are written once and grow by what a new fighter calls. A pair costs about 1.3× one
game instead of 2×, and the oracle catches the misses a hand port makes.

## 17. Every stage in a mixed match: moving floors, revivals, stage scripts

The shared layers let another game's fighters stand on a moving stage; making them ride it, fall off it and come back to it
took the fixes below, found with `xgamesim --inputs ride` (each fighter makes for the nearest moving floor, jumps onto it and
stands; checks: grounded on a line that isn't there, off its floor's surface, a standing fighter's move against the floor's,
held ledges that slide, airborne fighters a moving floor passed through, KOs). Every stage in the content table is offered in
the select screen's mixed strip (`css.c` `mix_stage`).

### 17.1 The survey

Findings on the moving stages: on Melee's Poke Floats a revival started above the blast top and fighters stood on hidden
balloons; Pokemon Stadium left fighters on a transformation's vanished floor; Kongo Jungle's script heard only Melee's fighters;
Brawl's Smashville platform didn't carry Melee fighters. Moving parts not ported for any game's fighters: Kongo Jungle's barrel
cannon and Klaptrap, Brawl's Yoshi's Island tilt and Lylat sway, SSB64's hazards and WarioWare's microgames.

### 17.2 The causes and the fixes (shared layers)

- **A floor that's gone holds nobody** (`sm_env.c` `floor_snap`, `ground_step`): any floor that isn't on (a hidden balloon, a
  sunk log, a transformation's form) runs a body off rather than stopping at its old end.
- **The carry is the stage's game's** (`EnvRules.line_speed`, `env_floor_carry`): a point's carry on a moving floor is how that
  point of the floor moves, by the stage's rule (Melee: `melee_ground_speed`), run through the fighter's view; without a hook,
  the object's move. Each game's carry site calls it (SSB64 adds the floor object's move as `mpCollisionGetSpeedLineID`; Smash 4
  and Ultimate add it after the energies). A tilting floor's turn is carried too (`remap_carry`).
- **Remap and links through scaled views** (`remap_via_stage`, `link_via_stage`).
- **Stage scripts hear every game's fighters** (`EnvRules.line_contact`): a fighter whose move ends on the stage's floor tells
  the stage's game (Melee: `melee_ground_contact`, e.g. Kongo's plank kick on a landing), through the view.
- **Revivals start inside the stage** (`xg_revival_rise`): on another game's stage a revival that comes down from above starts
  no higher than the stage's camera top nor 20 canonical units under the blast top.
- **Start points onto their floor** (`sm_sim.c` `start_at`, 2026-12-30): another game's start point read in a fighter's units can
  sit a hair under its floor (Ultimate's Final Destination and most of its Omega forms: the floor 0.00027 over the points, 0.008 in
  SSB64's units). SSB64's spawn projects only at or under the point (`mpCollisionCheckProjectFloor`), found nothing, and every SSB64
  fighter fell through the stage as its entrance ended. A point under a floor by less than 1 canonical unit now starts 0.01 over it;
  a game's own stage is left alone. SSB64's spawn also grounds only on a floor within 300 of the point (`ftManagerMakeFighter`), so
  Corneria's high points no longer put its fighters on lines under the blast zone. `tools/spawn_sweep.py` (docs/FUZZ.md §12) checks
  every fighter on every stage in its entrance and first seconds.
- **A stop doesn't detach a rider** (Smash 4, Ultimate; claims `sm4sh.ground.stop-carry`, `ult.ground.stop-carry`, unverified).
  Brawl's hitlag on a moving floor still drifts off its surface by up to ~4 units for a few ticks.
- **A held ledge moves with its floor** (Brawl's and Smash 4's `cliff_pos` take the ledge's carry each frame); untested in a
  match since no stage reached has a grabbable ledge on a moving floor.
- **Brawl's push-out** (`brawl_env.c`, claim `brawl.env.floor-pushout`) held a body on a rising floor; on another game's stage
  the start is tested against where the floor was and the shared sweep lands it.

### 17.3 Verification

Trace suites are byte-identical; `--rollback-fuzz` and `--snapshot-test` pass on mixed matches over the moving stages; the app
runs four games on Poke Floats (`--players ssb64:mario,brawl:fox,ultimate:fox,sm4sh:fox --stage pura --stage-game melee`).

### 17.4 Still open

Poke Floats has no grabbable ledges, so ledges on moving floors are exercised nowhere; Brawl's hitlag on a moving floor; Smash 4
fighters are occasionally 0.5-0.8 off a rising or sinking floor for a tick.

### 17.5 The standing check with other fighters

`xgamesim --stand-list` (docs/PORTING.md §9.2) runs other fighters through the same stages; known non-faults are in
`tests/xgame/stand_known.txt` (wide bodies reaching a wall sooner on clouds, a ledge in the catch box over the sampled floor).
Open: a fighter put on a floor by `sim_place_body` (a split match's twin) starts without its game's collision memory.

## 18. Split matches: two fighters, two stages, one moving line

A gimmick mode (Half n Half): a player plays one fighter and stage on the left of the screen and another on the right, the
dividing line moving in favour of the player behind; a fighter between the lines is drawn in both halves but exists in one. Tier
"Ours" (DESIGN §1.1): nothing to match.

### 18.1 The match

- **Sides.** Side A is (fighter A, stage A), side B is (fighter B, stage B). The fighters may be of any games, the same one
  too, and so may the stages (18.12).
- **One world.** Both stages are in the World at once, each centred where its game puts it, each in its own units. A vertical
  divide at canonical x = `line` (sim state): left of it the picture is stage A, right of it stage B.
- **Every player has two bodies**, one per side. Exactly one is active; the other is its **twin**, dormant
  (`SM_KIND_DORMANT`, ARCHITECTURE §2.9: skipped by every phase, detection, grabs, body push, collision and the stock rules).
- **A body collides with its own side's stage only**, wherever it is; blast zones, spawn and respawn points are its own stage's.
- **Percent is per player**: the active body's; a swap carries it to the twin.

### 18.2 The line

`target = mid + gain · (pA − pB)`, pA the percent of the player who started on side A, pB the other's, `mid` the middle of the
combined span (§18.14). The player behind has their side grow. The target is clamped to the combined span's 20..80 % and the line
eases toward it (`line += (target − line) · ease` each tick). Settings per match, in the descriptor: gain (0.5 canonical units
per percent point), clamp (20 %), ease (8/256 of the gap a tick), band half-width (8 units), hysteresis margin (3 units). The
**band** (`line ± band`) changes nothing in the sim; a body whose anchor is in it is drawn as a composite (18.5).

### 18.3 Which body is active: the swap rules

1. **Anchor and hysteresis.** A player's anchor is its active body's x. Its wanted side is the other side once the anchor is
   past the line by the margin, else its current side.
2. **A swap happens only at a swappable moment**; otherwise it waits (pending) and happens on the first tick the body is
   swappable while still wanting the other side. **Locked** while: in hitlag (`XgRules.hitlag_left` > 0); in shield stun, a
   downed state, a rebound; holding anyone or held by anyone (each game's capture and catch statuses, `World.xholds`,
   `XgRules.holding`); on a ledge or its getups; in any attack, special, dodge, entrance, KO or the revival platform; or in
   anything the game's classifier doesn't know. Hitstun, tumble, landing lag, jump squat and a respawn's leftover timers swap,
   carried (18.11). **Swappable**: standing, walking, dashing, running, turning, crouching, shielding (not in stun), jumping,
   falling, and **special fall** (the twin enters its own special fall).
3. **A locked body keeps its own stage** even past the line: Falcon finishes his dive and throw as Falcon, drawn as a composite
   in the band and whole beyond it.
4. **The swap**: the twin wakes at the active body's position (converted), facing and velocity (converted, clamped to its own
   limits), and the old body goes dormant. Grounded with floor of the twin's stage within a short reach: the twin's own Wait or
   Run; else airborne: its own Fall (special fall if helpless) with the jumps used mapped by fraction. Percent carries; the twin
   reads the pad from the next tick. **Each body keeps its own everything else** (shield health, buffs, charges, staleness,
   per-fighter resources).
5. **The twin while dormant is not simulated**: it keeps the state it had; what the picture shows of it is a puppet (18.5).
6. **Camera.** One generic camera frames both fighters and the union of the two stages; a game's own camera is off.
7. **Projectiles and articles** belong to the body that spawned them and keep their game; a dormant body's articles are kept.
   An item in the hand is let go as the body goes to sleep, and a player's things never hit its other body (§18.16).
   Runtime pieces (§15) collide for every body of both sides.

### 18.4 The Falcon Dive case

A command grab is locked while it runs, so Falcon dives and lands on his own stage's geometry whatever half he is over. A victim
on Falcon's own side is of his game and his native catch takes it (both locked until the throw lets go); a body on the other
side is of another game, and Melee's dive passes through it (§12.1). A command grab that crosses games goes through §12.1's
hold (both locked). The victim's swap waits for the release and then for its hitstun to end.

### 18.5 Drawing

- **Two passes**, each a whole stage scene: stage A's scene (its stage, its lights) with side A's bodies, then stage B's, each
  restricted to its half of the screen by a scissor rectangle at the divide's pixel column (every stage scene draws through a
  camera looking straight down −z, so the divide is a vertical screen line). Every fighter is lit by its side's stage.
- **Composite**: a player whose anchor is in the band has both bodies drawn, each clipped to its half: the active one as the sim
  poses it, the twin as a **puppet** at the active body's position and facing, posed by its own game's motion for the active
  body's broad state class (wait, walk, run, jump, fall, shield, attack, damage, ledge, ...) through the bake path
  (`models_bake_begin`; motions matched by readable name, with fallbacks). Nothing of it is in the sim.
- A thin line marks the divide; effects and debug shapes aren't cut at it; articles and pieces are drawn whole over both halves.
  A side's whole-body pass clears the other half's depth first when one of its bodies stands past the line (`split_crossed`).

### 18.6 Where it touches the frame, and what's left out

- **World** gains `SplitState` (the line, the settings, each player's pending swap and the other side's stage state).
  **MatchAssets** gains the other side's stage (`side_b`: a second assets view sharing everything but the stage, its views and
  the stage game's per-match words), hashed with the rest.
- **Each side's code sees its side's stage.** Whenever code runs as an entity (`sim_view_ent`, `world_step`'s per-entity switch),
  that entity's side is swapped in (the Sim's assets pointer and the World's stage state, exchanged with `SplitState.stage_b`),
  so no game code changed. Between ticks side A is in place, so a snapshot is the same bytes whichever side ran last.
- **Same-game pairs on the two sides are cross pairs** (`entity_peer`: one game and one side): hits go through the boundary
  (`xg_crossing`), grabs through the holds across games, and body push and ledge occupancy skip bodies of the other side,
  because two stages' line ids alias.
- Players with several bodies of their own (Ice Climbers, Zelda/Sheik, Pokemon Trainer, Pyra/Mythra, Luma) are refused.

### 18.7 As built

Core: `engine/core/sm_split.[ch]` (`SplitState`, `split_start`, `split_step`, `split_locked`, `split_swap`, `split_side_as`),
`sm_sim.[ch]` (`Sim.split_assets[2]` / `split_side`, `sim_view_ent`), `sm_assets.[ch]` (`MatchAssets.side_b`). Each game's
`*_split.c` supplies `SplitRules`: `klass`, `jumps`, `carry` (18.11), `wake`, `source` (KO credit). Frontend: `assetcache`,
`fsession` (`MatchDesc.split*`), `app/main.c` (`--split G:F[:C][@[G:]STAGE],G:F[:C][@[G:]STAGE]`, `--split-rules
GAIN,CLAMP,EASE,BAND,MARGIN`), `models.c`, `hud.c`; test `frontend_split`. The velocity carried is the last tick's move (`pos −
pos_prev`, converted); a move over `SPLIT_SWAP_VMAX` (6 canonical a tick) is a teleport, so the twin wakes still. The floor is
found by the core through the twin's view of its own stage (`env_floor_below`, 3 canonical units above the feet to 3 below).

### 18.8 Divergences and approximations (Ours)

- The swap's jump fraction for Brawl takes 2 as every fighter's jumps; a helpless twin's landing lag is its game's default for
  its special fall.
- The twin's input counters are as it left them. Brawl's status changes check transitions at once, so its wake runs on a
  neutral controller with an empty input log and sets the carried facing again afterwards (`brawl_split.c`).
- Runtime pieces keep the unit of the side that made them (30 times too large or small to the other side when an SSB64 stage is
  against a modern one). Effects and debug shapes aren't cut at the line.

### 18.9 Verification

`frontend_split` (ctest; SKIPs without game data): the line's target, clamps and ease; walking across the line (hysteresis, the
twin on its own floor with state carried); Falcon Dive's catch and a normal grab keeping both bodies locked until swappable;
random play for all 15 unordered pairs of the five games with rollback identity, dormant bodies' bytes untouched, and a flipped
input diverging.

### 18.10 Half n Half: every player a pair (the theme's mode)

The Half n Half theme (`game_mode = "half_n_half"`, night only) plays the split for 1-4 players (`split_start_players`):

- **Pairs.** Each player picks two fighters, any two; fighters with several bodies and CPUs are not offered. `MatchDesc.slot` is
  the first pick and `MatchDesc.rot` (n = 2) the pair; stage 1 is the left world (side A), stage 2 the right (side B:
  `MatchDesc.split_stage`).
- **Camps.** A player's first pick is always the left stage's (side A) body and its second the right's (side B). A player starts
  on the side its place among the players gives it: A for the first, third, ..., B for the second, fourth, ...
  (`SplitState.homeb`). The line's target is the mean percent of the camp that started on A against the camp that started on B.
- **Wire.** The room's synced UI state carries the pairs (`MenuState.pick1/game1/costume1/form1/second`) and the stages
  (`StageSelState.stage1/stage2/second`); the content table's `SessionTheme.mode` makes every peer run the mode.

### 18.11 Carried states: hitstun, tumble, landing lag, jump squat, a respawn's timers

Four groups of 18.3's locks swap, each into the twin's own version of the state with what is left of it, so a swap neither
shortens nor lengthens anything a player is committed to.

| Group | Carried | The twin enters |
|---|---|---|
| Hitstun (flinch) and tumble, out of hitlag | the hitstun frames left; the knockback and the fighter's own velocity as separate parts (converted); tumble or not; facing | its own flinch (level by the frames left) or damage fly, damage fall once a tumble's hitstun is spent |
| Landing lag: normal, aerial, special fall's, air dodge's | the frames until it can act | its own landing, its clock set to end the lag after those frames |
| Jump squat | the frames until it leaves the ground | its own squat, short or full hop decided by its game from the held input |
| A respawn's invincibility / intangibility | the timers left (`HitBody.intangible` / `invincible`) | the same timers in its game's representation |

Still locked: hitlag, shield stun, downed states and techs, ledges, grabs, holds, being thrown, attacks, specials, dodges,
entrances, KO and the revival platform itself. A lag state swaps only onto the twin's own floor (the core's check: the twin's
stage, a floor from 3 canonical units above the feet to 3 below); without one the body stays locked and pending through the lag.
Hitstun needs no floor.

**How a game takes part.** `SplitRules.carry` reports the state (kind `SM_SCARRY_LAND` / `_JUMPSQUAT` / `_DAMAGE` / `_IDLE`, the
landing kind, tumble, the frames left as the game itself counts them, the knockback and own velocity) and `wake` takes it
(`SplitWake.carry`); the core fills the timers from `HitBody` and copies every live hitbox's record of the old body to the twin
(`carry_records`) so the move that launched it can't hit the twin again.

**Intended consequences and approximations.** From the swap on the twin's game runs the state by its own rules: a launch that
crosses the line travels the rest of the way under the new game's knockback decay, gravity, fall speed and drift, and tech
windows, tumble actionability, hitstun cancels and landing out of hitstun are the twin's; lag and hitstun frames never change.
The first actionable tick can differ by one across games; the flinch's level comes from the frames left and a tumble wakes as
damage fly N; the own velocity's x survives only where the twin's damage keeps one (SSB64, Melee); Ultimate's balloon speed-up is
off for a carried hitstun and DI isn't applied again; Brawl wakes every landing as Landing_Fall_Special, Smash 4 a normal one as
LandingFallSpecial, Ultimate a normal one as Landing without its early cancel (lag frames exact, the motion stretched when
shorter).

### 18.12 Free pairings: any two fighters of any games, on any two stages

A side is not a game. `Entity.side` (a `u8` after `game`) is the side a body or article lives on, set where an entity is made (an
article takes its owner's); the per-side machinery reads it (`sim_view_ent`, `SplitState.gmask[2]` for `games_hold`). Same-game
pairs on the two sides are cross pairs (`entity_peer`, `xg_loopback_pair`): hits go through the boundary, grabs through the holds
across games, and jostle and ledge occupancy skip the other side's bodies, because same-game pair code (SSB64's capture keeping
the victim on the holder's floor line, floor-line-id comparisons, Melee's shared staling queue) would read two stages whose line
ids alias. `split_start_players` takes any fighters with `SplitRules` (`split_game_ok`).

Still restricted: CPUs (`bot.c` has never played a body that swaps sides) and players with several bodies. Two bodies of one game
on the two sides cannot capture or throw each other natively (a grab goes through the cross-game hold, which Melee's command
grabs cannot use), and two articles of one game on two sides don't clank. Two stages that place spawn points on the same
coordinates put a player's second spawn past the line, so it swaps at once.

### 18.13 Half n Half: hidden bodies, stale dust, the second body's portrait and effects

A body past the band draws over the other half's stage by clearing that half's depth first (`split_crossed`). A twin's first
effects read its joints before its next tick places them, so each game's wake places them (`ssb64_place_joints`,
`melee_split_place`; the other games pose effects' bones from the posture when asked). The HUD follows the body in play
(`fsession_split_pick`: 0 the first pick, 1 the second, by the body's side), so every game's panel (portrait, stock icons,
emblem) shows the right fighter; Brawl's own panels show port-coloured balls for every Brawl fighter, the game's look. The effect
adapters are built from every fighter the players may play (`effects.c match_picks`, as `audio.c game_setup` does for sounds); a
split's second *stage* brings no stage effects of its own. `tools_app_split_fx` (ctest) checks each game's adapter is built and
plays effects for second picks of games no first pick or stage has.

### 18.14 Where a body starts and comes back

An idle fighter must start, and revive, on its own half's ground and not die on its own (`sm_split.c` `start_point`,
`split_revival_point`, `safe_ground`). A body's half is its side of the line, past the line's margin by `SPLIT_HALF_PAD` (10
canonical units) and inside its stage's blast zone's sides by `SPLIT_BLAST_PAD` (30).

- **Start.** The game's own start point for the port when it is in the half. Else the nearest of the stage's other start points
  in the half over solid ground (a floor of its own within 40 under it, not drop-through, not moving) that no body of the side
  took. Else the safe ground point nearest the game's point mirrored into the half, as high over it as the game's point was over
  its own floor. A body moved this way faces the line. Dormant twins don't take a point.
- **Revival.** Each game's revival asks `split_revival_point` where its platform goes: the game's own point when it is in the
  half over a floor of its stage; else the safe ground point nearest it, at the game's height or 40 over that floor, whichever
  is higher (under the blast zone's top less the pad), and not within 8 of another body of the side reviving.
- **Safe ground.** Of the floors of the body's own stage that reach into its half: the point nearest the hint, at least
  `SPLIT_EDGE_PAD` (10) from the free ends of its run of linked floors, with 16 clear over it, a floor that isn't moving before
  one that is, not drop-through, level, and a run one of the stage's own start points stands on before any other.
- **The middle.** The line's middle is the mean of the two stages' start points' centres (its bounds' middle without points),
  within the line's range, not the middle of the combined extent.
- A swap is locked while the twin would wake outside its own stage's blast zone.

**Verification: the spawn sweep** (`smfuzz --hnh-spawn`, docs/FUZZ.md §11 "The spawn sweep"): every stage of the five games as
each half against Melee's Final Destination and on both halves, four idle players, the entrance, 600 idle ticks, each player
KO'd once and 1800 ticks of its revival. The stages that still fail are `known.toml` entries (oracle `hnh_spawn`): Melee
Corneria (the Great Fox's drift moves its points and blast zone), Melee Poke Floats, Ultimate Fountain of Dreams (its main
floor's lines import as ceilings), Ultimate Town and City's revival (a travelling platform), Melee Kongo Jungle. The ctest
`fuzz_hnh_spawn` runs nine stages.

### 18.15 The HUD's art for a player that starts on side B

A split body's panel art (stock icons, portrait, emblem) and costume go by the body's side, not its body index
(`fsession_split_pick`), so a second, fourth, ... player's leading body (its second pick) shows its own fighter. Presentation
only; `frontend_split` checks every body of every Half n Half session.

### 18.16 What a player carries across the line: held items, vehicles, other articles

Tier "Ours" (the original games have no second body). The rule, by what the object is to its owner:

- **An item in the hand is dropped** as the body goes to sleep: a picked-up or pulled item (Young Link's bomb, Diddy Kong's banana,
  Peach's turnip, a match item). Each game lets go of it as its own drop does, with no speed of its own (`SplitRules.release`: SSB64's
  ftSetupDropItem, Melee's Item_8026ABD8 place, Brawl's ground down throw's drop at the feet or, in the air, a throw with no throw row,
  Smash 4's and Ultimate's Z-drop). The item keeps its game, side, owner, timers and hits, and lives on by its game's rules from there (a
  turnip that lands ends, a bomb's fuse runs). Before: it stayed in the sleeping body's hand, frozen where the hand was, its hits live
  (a bomb went off there), and snapped back to the hand when the body woke wherever it was (the player's report, 2026-12-30). Neither
  carrying it over (no game has the other's item) nor removing it (a thrown-away bomb would vanish) keeps what the player did; a drop
  does (the item stays where the player let it go, still theirs). `split_swap_to` calls it, so a to-the-beat match's change of
  fighter (§20) and a video-mask stage's (§21, `sm_vmask.c`) drop too; a hybrid's (§19) donor bodies keep theirs (§19.8).
- **A player's things never hit its other body** (`hit_other_body_object`, sm_hit.c: in `hit_detect_victim` and in the games' own
  article detections, Brawl's `art_vs_fighter`, Melee's items, SSB64's weapons): an article or item whose owner (up its owner chain)
  is a body of the victim's player asleep or on the other side, other than the victim itself, passes through it (a partner in play
  beside its leader, the Ice Climbers' Nana, stays its game's own rule). The owner's game's own rule for its things can't
  see a body across the line (another game's entity, or its own game's with the owner asleep): the dropped banana slipped the
  player's own twin the tick it woke on it, and with same-game pairs a sleeping body's articles hit the player's other body of
  the same game (Brawl Ness and Ness, Melee Link and Marth, SSB64 Link and Kirby: the fuzzer's `hnh_own_hit`, before). A body's own items hitting the body itself (a bomb's blast) stay its game's business.
- **A vehicle is a special: it keeps its rider**. Steve's Minecart and Wario's Bike (Ultimate; Brawl's Wario Bike the same) are their
  fighter's special statuses, locked by rule 2, so the rider stays itself past the line, riding its own stage's floor (rule 3), and
  swaps the moment it leaves the vehicle into a swappable state (jumping off, falling off, a hit's hitstun). Intended: the vehicle is
  the special's article and its rider's statuses, with no equivalent in another game; a swap mid-ride would need the other game's
  fighter to drive another game's cart. The empty vehicle stays the sleeping body's article (rule 7): it drives on, or lies where it
  was left, on its own stage. Jumping out of the Minecart is refused for the first 90 ticks of the drive in every mode (the game's own
  rule, claim ult.pickel.cart-jump-disable); the Bike's escape has no such wait. Both jumps work on either half (`smfuzz` scripts,
  below).
- **Every other article flies on** (rule 7): a thrown bomb, a projectile, a boomerang, a placed trap, a cart driving on empty.

Verification: two oracles of the fuzzer's family (docs/FUZZ.md §11): `hnh_slept_holding` (a body went dormant with something still in
its hand: `SplitRules.holds`) and `hnh_own_hit` (a hit on a body by an object of its player's other body). The repro scripts
`tests/fuzz/ultimate/hnh_younglink_bomb_carry.txt` and `tests/fuzz/brawl/hnh_diddy_banana_carry.txt` carry the item over the line (both
oracles fired on them before), and `tests/fuzz/ultimate/hnh_pickel_cart_cross.txt` / `hnh_wario_bike_cross.txt` ride the vehicle over
and jump out on the other half (no swap while riding: `hnh_slept_locked`). Every game's held item was checked the same way by hand
(SSB64 Link's bomb, Melee and Smash 4 Peach's turnip, Smash 4 Link's bomb, Brawl Link's bomb and Peach's turnip, Ultimate Link's and
Peach's): `hnh_slept_holding` before, nothing after.

## 19. Hybrid fighters: one player, a move from another fighter

A gimmick mode: a fighter specifies different moves that briefly make it a different fighter (a Melee Luigi whose down smash is
Peach's, whose jumps are Jigglypuff's, whose forward air is Falcon's). Tier "Ours". It reuses §18's machinery: a player with
several bodies, one active and the rest dormant and unsimulated, and a swap that wakes another body with the state carried.

### 19.1 The definition

A **hybrid** is a file, `data/hybrids/<id>.toml`: a name, a game, a **base** fighter and a map from **groups** to **donor**
fighters. Anything not mapped is the base's.

```toml
name = "Frankenstein"
game = "melee"
base = "luigi"            # canonical ids, as --players takes them (data/fighters.toml)
[groups]
dsmash   = "peach"
jump     = "jigglypuff"   # the squat, the jump, every air jump
air      = "jigglypuff"   # falling, drifting, dropping through a platform
bair     = "jigglypuff"
fair     = "captain_falcon"
wait     = "luigi"
airdodge = "luigi"        # with its landing: the wavedash slides on Luigi's traction
[states]                  # optional escape hatch: one game state by its name, owned outright
# AttackS4Hi = "peach"
```

- **Same game only**: every body is of the definition's game, and only Melee implements it.
- **Bodies**: the base and its distinct donors, at most `SM_PLAYER_BODIES` (4). A fighter that brings bodies of its own is
  refused as base or donor.
- **Groups** (game-agnostic names): free (`wait`, `walk`, `turn`, `dash`, `run`, `crouch`, `jump` (squat, jump, air jumps),
  `air`, `landing`, `shield`, `ledge`), moves (`jab`, `ftilt`, `utilt`, `dtilt`, `dash_attack`, `fsmash`, `usmash`, `dsmash`,
  `nair`, `fair`, `bair`, `uair`, `dair`, `neutral_b`, `side_b`, `up_b`, `down_b`, `grab` with its pummel and throws, `roll`,
  `spotdodge`, `airdodge`, `taunt`) and `damage` (flinch and tumble; unmapped, a hit stays with whoever is active). Aliases:
  `standing` = `wait`, `squat` = `crouch`, `jumps` and `jumpsquat` = `jump`, `fall` = `air`.

### 19.2 Who is active: the swap at a transition

The active body's own logic picks every next state. A swap happens **only at a state transition**, when the state the body is
entering belongs to another body; that body then **enters the state itself, from its first frame, with its own action,
animation, hitboxes and attributes**. Each state is the **start of a group** (owned by the group's owner), a **follow-up**
(stays with the body already doing the move) or a **stay** (never swaps: entrance, KO, revival, being held or thrown). A move
owns its follow-ups until it ends (a jab's later hits, an aerial's landing lag, a grab's pull, hold, pummel and throws, a
special's sub-states, special fall and landing, an air dodge's landing (the wavedash), a shield's stun, the ledge's getups, a
tumble's downs and techs); a move start is honoured from any state; a free state entered when a move ends goes to that group's
owner.

The other body enters the state in one of two ways. **A decision** (a gate on input in the state's interrupt): the active body's
interrupt runs; if it starts a state of another body, its change is dropped, the body is put back as it was, the state carries
to the other body, which is placed in the same free state (or its wait / fall when that state is a move's) and **its own
interrupt runs** with the same input, so its own gates pick its own version of the move (no further swap inside that rerun). **A
passive transition** (an animation's end, a landing, running off an edge, a ledge catch): the other body takes the state as it is
after the transition and enters it through its own entry (its wait, fall, landing with its own landing lag, ledge catch).

**Being hit.** `damage` unmapped: the hit and everything after it belong to the active body. Mapped: the active body takes the
hit, the swap waits for the first tick out of hitlag, then carries the hitstun as §18.11 does. Never mid-hold, never in hitlag.

### 19.3 What carries

Melee's own handover between Zelda and Sheik (`ftCommon_8007EFC8`) is the template: position, previous position, facing,
percent, ground and air velocities, the input and its timers and counters, the collision data, the KO credit. On top of it:
every velocity channel, the fast fall, timed intangibility and invincibility, the "jumped from the ground" flag, the ledge
regrab cooldown, and the opponents' hit records (`carry_records`).

- **Jumps.** The player has one absolute count of jumps used: a body is given `min(count, its own max)`; when it hands over, the
  count moves by what it did, or becomes its `used` when that went down (a landing or revival reset it). Jigglypuff's six jumps
  survive a Falcon forward air in between.
- **Shield health** as a fraction of each body's maximum. **Staleness** is the player's.
- **Per body, never carried**: charges, the fighter's own variables (Peach's float), its articles (a turnip in flight is still
  Peach's, credited to the player), its bone dynamics.

### 19.4-19.6 One fighter to everyone else, picture, determinism

Only one body is live, so the opponent sees one fighter (dormant bodies are out of detection, grabs, pushes and the stock rules);
stock and KO credit are the player's, and the revival is the active body's. Rendering draws the active body only; donors wear
costume 0 unless they are the slot's own fighter. CLI: `--players melee:hybrid=melee_frankenstein,melee:fox` (a file id under
`data/hybrids/` or a path), with `--padrouter`, `--bots`, `--bots-idle`, `--record`, and `--demo-hybrid`. All state is in the
World (`World.hybrid`: each port's definition and jump count, a pending damage swap, diagnostics), snapshotted. The definition
rides in `MatchDesc` with an FNV-1a hash of the file's bytes, so the session checksum, every snapshot and a recording carry it.

### 19.8 Divergences and approximations (Ours)

- The rerun's priming copies the free state's frame, motion vars, script flags and IASA flag; a state whose interrupt depends on
  its own animation's length (Dash's window) reads the other fighter's.
- A decision's entry side effects outside the body (an article spawned by the entry, a sound, an attack instance number) happen
  once for the dropped change. A held item stays with the body holding it when it goes dormant.
- A mapped `damage` swaps one tick after the hitlag ends.

### 19.10 Still open

Other games (each needs its state funnel to ask first, its callbacks bracketed, its states classified); cross-game donors
(`HybridDef.body_game` exists; the handover would convert units); a select-screen UI and netplay picks; a base or donor with
bodies of its own.

## 20. To the beat: every player swaps fighter on a beat

A gimmick mode: players swap fighter arbitrarily, to the rhythm of a beat. It is §18's swap without the line and the second
stage. Tier "Ours".

### 20.1 The match

- **Every player has a rotation** of 2-4 fighters (`SM_PLAYER_BODIES`), of any of the five games, in the order given. The first
  is the slot's fighter; the others are dormant bodies of the same player (`SM_BODY_TWIN`). A player with one fighter plays a
  normal match.
- **One stage**, picked as in any match; fighters of other games are guests on it as in a mixed match. No line, no second stage.
- **Swaps happen on beats.** Every `every`-th beat is a swap beat: every player whose rotation has two or more fighters swaps to
  the next fighter in its rotation, all on the same tick (the tick's end, after the stock rules).
- **Settings** (per match, in the descriptor): BPM, every-N, offset, and the late/skip rule.

### 20.2 The beat

- **Integer schedule, no drift.** BPM is kept in hundredths (`bpm100`). Beat *k* falls on tick `go + offset + floor(k · 360000 /
  bpm100)`, where `go` is the countdown's GO (`World.go_tick`) and `offset` a whole number of ticks. Each beat's tick is computed
  from k, never accumulated; no floats, no libm.
- **Swap beats**: beat k with k ≥ 1 and k mod every = 0. A beat "on tick T" is the step that starts at tick T; its swaps happen
  at that step's end, so the new body plays from tick T + 1.
- **Defaults: 120 BPM, a swap every 2 beats, offset 0, `late`.** One beat at 120 BPM is 30 ticks, shorter than most committed
  actions, so with a swap every beat most swap beats would land inside a move; two beats (60 ticks) outlast nearly every single
  action. Ranges: BPM 30..600 (at most one beat every 6 ticks), every 1..16, offset 0..32767 ticks.

### 20.3 Locked states: late or skip

A swap may only happen from a swappable state: exactly §18's rule (`split_locked`, §18.3 rule 2 as amended by §18.11). A swap
beat that finds a player locked:

- **`late` (default)**: the swap is **pending** and happens at the end of the first tick the body is swappable. The beat clock
  goes on: **at most one swap is pending**. If the next swap beat comes while one is pending, the target moves on to the fighter
  after it; in a rotation of two that lands back on the active fighter, which cancels the pending swap.
- **`skip`**: the beat is skipped for that player: no swap, nothing pending, and the next swap beat goes to the same next
  fighter.

### 20.4 The swap and what carries

The swap is §18's (`split_swap_to`, shared): position converted, facing, velocity converted, percent (SSB64 rounds it up), jumps
by fraction, the floor found through the body's own view of the stage, the carried state (§18.11), every live hitbox's hit
record of the old body (`split_carry_records`), and the KO credit. Each body keeps its own everything else; the body it replaces
sleeps unsimulated until its turn comes again.

20.4.1 **KO credit across a swap.** SSB64 and Melee keep the last attacker on the body and the session reads it every tick; the
swap carries it where both games keep one (`SplitRules.source`) and clears it otherwise; the session keeps the player's last
attacker while a multi-body player's active body names none.

20.4.2 **Same-game rotations.** One stage removes what made §18 refuse two sides of one game, and only one body of the player is
ever live, so a rotation may name two fighters of one game; Melee's stale-move queue stays the player's, on its first body.
Hybrid's Melee handover (§19.3) is not used: a beat swap happens at an arbitrary tick, between states, which is the split swap's
shape.

### 20.5 Refusals at setup

A fighter that brings bodies of its own anywhere in a rotation; a game without `SplitRules`; a rotation and a hybrid on one
player; a rotation in a split match; more distinct fighters in the match than the asset key holds (`MATCH_KEY_CHARS`, 8).

### 20.6 Determinism, rollback, frontend

- All state is in the World (`World.beat`: the settings, the next beat's index, the last beat's tick, each port's rotation
  length, pending target and counts), POD, snapshotted, hashed. Integer only; `beat_step` compares the tick that just ran
  against the next beat's formula tick, so a resimulation lands every beat on the same step.
- The descriptor (`MatchDesc.beat`: the settings bytes; `MatchDesc.rot[slot]`: each slot's other fighters, game, kind and
  costume) rides the session checksum, every snapshot and a recording.
- CLI: `--players melee:fox+ultimate:pickel+ssb64:mario,brawl:marth+sm4sh:fox --beat 120,2,late` (`--beat
  BPM[,EVERY[,OFFSET]][,late|skip]`), with `--stage`, `--bots`, `--bots-idle`, `--record` / `--replay`, `--padrouter`.
- HUD: a beat pulse (a marker that flashes for 12 ticks on every beat, larger and gold on a swap beat, with the beats left to
  the next swap), and on each player's panel the next fighter ("WAIT" while a late swap is pending). Dormant bodies are never
  drawn; the camera and the HUD follow the active body. Rotation fighters wear costume 0 unless they are the slot's pick, or 1
  when another player has the same fighter at 0.

### 20.8 Divergences and approximations (Ours)

A late swap carries the state at the tick it happens, not the beat's; in a rotation of two, a late swap still pending at the next
swap beat is cancelled; everything §18.8 and §18.11 list for the swap itself applies; KO credit carries exactly between SSB64 and
Melee bodies, and across the others the session keeps the player's last attacker from the hit events.

### 20.10 Still open

A `force` mode (a beat cancels the move and swaps at once); beats from a music track's tempo (`bpm100` and offset per track; no
beat detection); more than 8 distinct fighters (`MATCH_KEY_CHARS` is part of the cached blob's header); a select-screen UI and
netplay picks.

## 21. Video-mask stage: one fighter on white, another on black

A stage that plays a video in the background; a character behind white is one fighter and behind black another. It is §20's
rotation with the swap decided by the picture instead of the beat. Tier "Ours".

### 21.1 The match

- **Each player has a white fighter and a black fighter**: `--players melee:fox+ultimate:pickel,ssb64:mario+brawl:marth` (first
  in front of white, second black; §20's rotation parser, at most two each). Any games. A player with one fighter plays it on
  both colours.
- **The swap** is §18/§20's (`split_locked_to` / `split_swap_to`): the same locks, carried states and KO credit. A locked body
  waits (`late`, "WAIT>" on the HUD) and swaps on its first swappable tick if the colour still wants it.
- **The video is the user's own file**, given at run time (`--video PATH`). It is never copied: only its mask is kept, in the
  import cache.

### 21.2 The mask (preprocessing)

`engine/frontend/vmask.[ch]`: ffprobe reads the first video stream's size and `r_frame_rate`; ffmpeg decodes it at that constant
rate, area-scaled to 128 pixels across (the height by the aspect, even) in grey; a pixel is white at grey >= 128. One bit a
pixel. The file is `<cache root>/videomask/<key>.smvm`, the key the video's content fingerprint mixed with the settings and the
format version, built at match setup when missing. ffmpeg is looked up as `$SM_FFMPEG`, PATH, `/opt/homebrew/bin`,
`/usr/local/bin` (the CLI, not the in-app libav player). Not wired on Windows.

### 21.3 In the sim (`engine/core/sm_vmask.[ch]`)

- `Sim.vmask` points at the immutable mask; `World.vmask` holds R, the mapping's numbers, the last frame and each player's
  `want` / `seen` / `run`: POD, snapshotted, hashed. `MatchDesc.vmask` carries the mask's hash and the hold, so the session
  checksum names the mask; a session whose mask has another hash plays with every point white. `BeatRule.mode` `SM_BEAT_VIDEO`
  turns the beat's own swaps off.
- **Frame**: `floor((tick - go) * fps_num / (fps_den * 60))`, looping at the end, 0 before GO; integer only.
- **Geometry**: R, the video's rectangle, is 1.6 times the stage's collision width, the video's aspect, centred across the
  stage, its main floor 30 % of the way up. The camera is fixed on R, so the view ray through an anchor meets the picture at the
  anchor's own place in R: `u = (x - left) / width`, `v = (top - y) / height`. Off R the edge pixel counts.
- **Sampling**: the anchor is the body's position plus 6 canonical units up, the colour the majority of the 3 x 3 mask pixels
  around it. **Hysteresis**: `want` changes only when the sampled colour has held `hold` ticks running (default 3,
  `--video-hold`, at most 60).

### 21.4 The stage route

The mode **hosts on an existing stage** (`--stage`, default Final Destination of the stage's game; `--stage videomask` is an
alias), so its collision, ledges, blast zones, spawn points, guest views and pieces are the existing ones and no game module
changed. Only the picture differs: the stage's own scene, background and shadows are hidden, the video is drawn on R, and floors
are drawn as grey bands with a light top and dark underside.

### 21.5 Frontend

- `--video PATH [--video-hold N] --players ... [--stage S] [--bots] [--bots-idle] [--record] [--replay] [--padrouter]`; a
  recording stores the path and hold (a replay needs the same file; the descriptor's hash checks it). Refused with `--split` and
  `--beat`. Local sessions only.
- The picture (`app/vmaskview.[ch]`) is the theme clip player (`video.h`) driven by the frame's time, never its own clock, so
  picture and mask agree through pauses and replays. **Audio is off.**

### 21.7 Open

The video's audio as the stage music on the tick clock; a stage of its own instead of hosting on FD; netplay and Windows; a stage
whose blast zones are tighter than R would KO a fighter still on the picture.

## 22. Fuzzing mixed matches

`smfuzz` plays mixed matches (docs/FUZZ.md §8): `GAME:NAME` for a port's fighter or the stage, and `fuzz.py all --cross` samples
every ordered pair of the five games (`--pairs` matches each), on a stage of either or of any game. The interaction families run
across games as they do at home (the opponent in a target state, the ledge shared, shots and items against reflectors and
shields, every stage's edges, walls, underside, floors and blast zones). Each entity is judged in its own game's units and by
its own game's adapter.

### 22.1 What it found and what was fixed

Classes of fault, all fixed: a game's special catch (Donkey Kong's cargo, Brawl) reading another game's victim block as its own;
an Ultimate article's hit stop reading the victim's character data as Ultimate's; Ultimate's dash and turn grabs standing still
in a mixed match; Ultimate's parry faulting on unbound natives.

### 22.2 Still open

- **Cameras with another game's fighter** (fixed): on a Melee stage the generic subject went off past the blast zone and never
  came back on (Melee reactivates a subject only in Fighter_Spawn's snap, `ftCamera_80076064`), so it now snaps when it comes
  back on; on a Brawl stage `brawl_cam_subjects` fed Brawl's own fighters only, so `matchcam.c` adds one per foreign fighter in
  play; a foreign fighter takes its port's subject (a partner the second), its sleeping bodies none, because Ultimate's Pokemon
  Trainer numbers its Pokemon 0..2. Tests: `tests/fuzz/melee/xg_cam_foreign_return.txt`, `tests/fuzz/brawl/xg_cam_foreign_subject.txt`,
  `tools/fuzz/regress/ultimate/xg_cam_ptrainer_body.txt`.
- `xg_kb_zero` (low confidence): a few hits across games of 3% and more gave no knockback at all. Whether a game's armour or
  knockback floor should apply to another game's hit is the open question below.

### 22.3 Open questions (design choices the fuzz met)

- **The top blast zone**: each game KOs past the top only on its own condition (Brawl: rising faster than IC 3302 in a damage
  hitlag or RA-Bit 4, claim `brawl.ko.top`; Melee and Ultimate: a launched fighter). SSB64: past its stage's top line, unless `is_ignore_dead` (Kirby's forward throw jumps him and his victim past
  most stages' tops, `ssb64_game.c` `ko_top_own`). In a mixed match the fighter's own game
  decides now; should the stage's game's rule apply to everyone on its stage instead?
- **An article past the blast zone**: Melee keeps an item above the top blast zone until y 10000 (Item_802696CC); another
  game's article on a Melee stage follows its own game's rule.
- **Armour and knockback floors across games**: the victim's game's rule applies now (it resolves the hit). Keep, or always
  launch a foreign hit by its XHit?

### 22.4 The camera on every host game

`xgamesim --camera` (ctest `xgame_camera`, `engine/frontend/tools/xgamesim_cam.c`) plays, on each game's flat stage, its own
Mario and three other games' with no inputs, placed: spread over the floor, one in the air past the ledge (a bottom KO), a
foreign one past the side blast zone. It steps the camera the app draws for that stage game and projects every fighter at 16:9.
Checks: every fighter in play inside the stage's camera range for 90 ticks is in view; a KO'd fighter is framed again within 150
ticks of its revival starting; on the hosts whose cameras keep a KO subject (Melee, Brawl, Ultimate) the place the fighter was
lost stays in view for 40 ticks after the KO, native and foreign alike.

A native fighter's camera subject stays through its KO (Melee: the dead states' empty `cam_cb` keeps the box, then Rebirth's box
at the platform's end point; Brawl and Ultimate: the KO subject held where it was lost, then easing to the revival point, claims
`brawl.camera.ko-subject`, `ult.camera.ko-subject`). A foreign fighter's generic subject goes through the same phases: kept
(Melee `MCAM_BOX_KEEP`; Brawl and Ultimate a KO subject at the last place in play) while its game has it dead or past the blast
zone, then at the stage's nearest restart point while reviving (Melee `MCAM_BOX_AT`, snapping as Rebirth does; Brawl and Ultimate
easing 0.094 a tick). SSB64 (`gmCameraUpdateInterests` drops a dead fighter) and Smash 4's follow-all framing drop a KO'd
fighter at once for their own fighters too. Not modelled for foreign fighters: the hosts' top-KO boxes (Melee's DeadUpStar, SSB64's
star point).

## 23. Stage cycle: the stage changes mid-match, the fighters play on

A presentation mode for trailers (FRONTEND.md "Stage cycle" has the picture and the command line); the swap itself is in the sim,
so a replay, a resimulation and every peer swap on the same tick. Code: `engine/core/sm_cycle.[ch]`; assets:
`MatchAssets.cycle` / `match_assets_add_cycle`, built by `frontend/assetcache.c` as a split's side B is; session:
`MatchDesc.cycle`, `fsession.c`; test `frontend_stagecycle`.

### 23.1 State

`World.cycle` (`CycleState`, POD, snapshotted): on, n, the stage in place `at`, the one before `from`, `every`, `defer`, the
schedule's `start`, the last swap's tick and offset, counters. The stage's collision is the Sim's assets' (`Sim.assets`),
re-pointed by `sim_cycle_bind` after every load. Stage 0 of `MatchAssets.cycle` is the match's own, stages 1..n-1 derived copies
that differ in their stage, its per-game views and that stage game's words (Melee's camera block is written per stage by
`melee_match_add_stage`; Melee's item spawner weights stay the last Melee stage loaded's for the whole match).

### 23.2 When

The swap to the next stage is due at `start + k * every` (`start`: the countdown's GO, else the tick the cycle began; a slot
less than half an interval after the last swap is skipped). A due swap waits, up to `defer` ticks, for a safe moment
(`cycle_safe`), worked out with the new stage put in place for the probe and taken back:

1. nobody holds a ledge;
2. every grounded body has a floor of the new stage under it within reach (3 canonical units of the height it stands above its
   present floor);
3. no airborne body would have the new stage's ground within 8 canonical units above its feet;
4. every fighter is 25 canonical units or more inside the new stage's blast zone.

Past `defer` the swap happens anyway and a body that fails (2) or holds a ledge is placed by its game's wake (`sim_place_body`),
which drops its state: `CycleState.forced` counts them. `--cycle GAME:STAGE,...` adds stages after `--stage`, and `--cycle-every
T` sets the interval.

### 23.3 What a swap does (end of the tick, after every game's step)

The old stage's own entities leave and the stage's moving state starts over on the new one (`world_reset_stage`; runtime pieces
gone). Every fighter, sleeping body, article and item keeps its slot, game, state, frame, motion, percent, timers and facing; its
position moves by the offset between the two stages' main floors (the middle of the longest chain of linked floor lines, in the
body's own game's view). Collision lines are cleared; a grounded body is put on the new floor under it at the same height above it
(`env_floor_project`) and walks on in the same state at the same ground speed; an airborne body keeps flying. `Sim.assets` points
at the new stage's copy and the session sets `MatchDesc.stage` to the stage in place.

### 23.4 Divergences and limits

No game does this: every choice is ours. Game-private absolute positions kept outside the entities (a stage-relative respawn
point in a fighter's block, a camera target) are not translated, which is invisible with the offset about 0 on the common stages.
The stage's own effects in flight end with the stage. A runtime piece is dropped at the swap. Not with a split match, a
video-mask match, or the results' flat floor.

## 24. The hit check: one move, every game's victim

`xgamesim --hits` (docs/PORTING.md §9.3, ctest `xgame_hits`): each game's attacker uses a move on its own Final Destination
against its own game's Mario, then against each other game's Mario in the same place, and the foreign run is compared with the
native one. Every non-pass is in `tests/xgame/hits_known.txt` with its reason (`known`: the victim's own game's rule, accepted;
`open`: a cause found, not fixed).

### 24.1 Totals

Sword moves and normals pass almost entirely, throws mostly; Mario's multi-hit specials (different hit counts against other
games' bodies) and command grabs pass least. The pass rate per attacker/victim game pair is roughly 55-85%, highest for Ultimate
as attacker.

### 24.2 Command grabs (attacker move × victim game)

- Pass against every other game's fighter: Brawl's and Smash 4's Diddy side-B kick, Smash 4's Wario side-B, Ultimate's Dedede
  inhale, Ganondorf, Kirby, Bowser, Ridley and Wario side-B moves, Melee's Gerudo Dragon (its inert start, §10.2), and SSB64's
  Kirby Inhale (the pull, swallow and spit are his statuses on the boundary's hold; the spit is a throw, not a star: divergence
  `ssb64.kirby.xg-inhale-star`), and Brawl's Kirby Inhale (the pull is Swallowed's rule on the boundary's hold, the star his own
  article carrying the rider: claims `brawl.xg.inhale-pull`, `brawl.xg.inhale-star`, divergence `brawl.kirby.xg-inhale-star`).
  Partly: Brawl's Ganondorf side-B, Ultimate's Captain up-B and
  Diddy side-B.
- Open (the victim passes through or is dropped): Melee's special catches (Koopa Klaw, Inhale, Falcon Dive: Melee's grab search takes a foreign fighter only for the common grab, and each command grab's callbacks read their victim
  as Melee's; each needs its own route through `xg_capture`, the move's catch status and `xg_hold_carry`), Brawl's Dedede and Smash 4's
  Inhale (the swallow waits for the fighter's own arrival event) and Koopa Klaw (the launch is the victim's capture flow), Smash
  4's Monkey Flip without the kick, and Ultimate's Alolan Whip (divergence `ult.xg.alolan-whip`).

### 24.3 What the boundary does for holds

- Ultimate's special catches take another game's fighter through the move's own statuses (claim `ult.xg.special-catch`; the
  inhale: `ult.xg.inhale-arrival`, `ult.xg.inhale-star`); its catch-only boxes hit the fighter held across games
  (`ult_hit.c xg_out`). Brawl's and Smash 4's special catches send the holder to its own catch status for another game's fighter
  (`brawl_grab.c grab`, `sm4sh_damage.c sm4sh_special_capture_foreign`); Brawl's fighter code never reads another game's fighter
  as its own.
- The boundary (`sm_xhit.c`): a command grab's hold has no generic timer (`XHold.carry`, `xg_hold_carry`), pins the height, is
  cut after 240 ticks if the move never lets go, lifts a fighter pinned under the floor back onto it at the release, and lets
  an airborne release fall; a holder can deal a held hit's damage without letting go (`xg_held_damage`); a held fighter can be
  hidden (`xg_hold_hide`: an Inhale's mouthful); a throw under way stops the cross-game grab timer (`xg_hold_throwing`).
- Back-facing boxes (Ultimate's `ATTACK_LR_CHECK_B`, Smash 4's `S4_HB_LR`) launch another game's fighter away from the attacker.

### 24.4 Counters, reflectors, absorbers and items

`xgamesim --defend-all` (ctest `xgame_defend` runs one defender of each path) tests each defender against each source thrown or
swung by every game's attacker, compared with its own game's attacker. Counters pass almost entirely for Melee, Brawl, Smash 4
and Ultimate; reflectors pass for most rows (the known rest: a reflected shot's speed and damage are the shot's own game's
reflect rule with the reflector's multipliers, §12.2); absorbers (PSI Magnet) pass for SSB64, Melee and Smash 4.

The boundary supports them as follows. Brawl's counters take another game's hit (`test_shield_or_counter`,
`brawl_special_countered`, answering through `xg_back`); Smash 4's `resolve_shield` counter branch takes a cross-game XHit;
Ultimate's counter contact is `mute = 2` and `resolve_counter` reads the XHit's damage and place; `XgRules.test_reflect` asks the
fighter's game for a reflector (Melee places its reflector's centre on its own first test, and its absorber isn't the shared
`Reflector`); a shot another game's reflector turns goes back the way it came; Brawl's weapons hit other games' fighters (a
whitelist in `brawl_art_xg_out`); Melee's thrown item deals another game's fighter its speed term; Brawl's and Smash 4's bombs go
off on another game's fighter.

Open: shots whose own flight misses the thrower (arrows falling, the boomerang's return, PK Fire's arc); Melee's forward smash
not countered by Brawl's Ike and Peach; Smash 4 Zelda's Nayru's Love against SSB64's laser. Not done: catching an item across games (it needs a hook where the catcher's game asks the item's game whether it can be caught,
then the item's game hands it over); the banana's trip (a trip flag on the XHit and each game's trip status).

### 24.6 Egg Lay across games

`xgamesim --hits --atk G:yoshi --moves neutral_b`. The boundary's command-grab hold gets one hook, `xg_egg` (`sm_xhit.c`): the
layer hands the held fighter to its own game with the lay's hit (`XHit`, damage alone) and an `XEggLay` (the layer's place in
the victim's units, its facing); the victim's game's `XgRules.egg` enters its own egg status (its timer, mash, break, hurt volume
and launch are its own game's); a game with no hook takes the damage and is dropped. The layers: Melee's grab search takes a
foreign fighter for Egg Lay's tongue, holds it at TransN2, hides it at the swallow and lays it (`melee_xg_lay`); SSB64's tongue
catch (`SSB64_PROC_CATCH_YOSHI_*`) holds it through the catch and release statuses; Brawl's tongue boxes sit on their bone for a
foreign fighter (RA-Bit 18 hides, 19 lays: `brawl_xg_lay`); Smash 4 (`sm4sh_egg_lay_xg`) and Ultimate (the spit throw lays
instead of throwing) likewise. The eggs: `ssb64_xg_egg`, `melee_xg_egg` (Melee Yoshi's numbers when none is loaded: claim
`melee.yoshi.xg-egg-attrs`), `brawl_xg_egg`, `sm4sh_xg_egg`, `ult_xg_egg` (claim `ult.yoshi.xg-egg-params`). None draws the
layer's game's shell: an Ultimate fighter is drawn inside its own game's egg model (`ult_draw_xg_eggs`, the body hidden), the
others are shown in the pose they were held in (divergences `*.yoshi.xg-egg-model`). SSB64's egg lasts
about three times the others' (the victim's own rule, divergence `ssb64.yoshi.xg-egg-length`), and a few tongues miss small or
large bodies at the baseline's distance.

### 24.7 Brawl's clings on another game's fighter

In Brawl the clung fighter (Clung_Captain / Clung_Ganon, Diddy's Clung_Diddy) doesn't move: the grabber moves onto it, its XRotN
carried onto the victim's (`soCatchModuleImpl::updatePosCling`; claim `brawl.captain.cling-pos`). The shared fix:
`brawl_cling_target` (`brawl_grab.c`) is the victim's XRotN at rest for one of ours, else the held fighter's own hold anchor
through the boundary (`xg_hold_anchor_at`, `sm_xhit.c`); and while the grabber clings, `brawl_xg_hold_point` answers false, which
`xg_holds_place` reads as "the held fighter stays where it is". The victim holds its own captured pose, not the grabber's shared
cling animation. The hit check measures where a held fighter is held (its hold anchor from the attacker's position, the mean over
the hold past its first three ticks, against the baseline in a band of 3.5 in x and 6.5 in y). Melee's Falcon Dive catches only
Melee's fighters (§12.1), so there is no Melee-on-Brawl placement to fix.
