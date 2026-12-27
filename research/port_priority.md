# Port priority

"Port priority" (https://www.ssbwiki.com/Port_priority) is what happens when two fighters do the same thing on the same frame and the
game settles it by the order it processes them in. That order is port order in all five games (SSB64's and Melee's fighter lists, Brawl's
and later games' module updates run P1 first). Most of it is an accident of processing order. A few cases are designed: stage spawn
points by port, Brawl's and Smash 4's random grab ties, Smash 4's damage-dealt Sudden Death, team spawn formations, Ultimate's grab
rebound.

Our frame is phase-major, like every game's (ARCHITECTURE §2.2). `world_step` runs each phase over the entities in index order, and
fighters take the first slots in port order (`sim_start_match`, `fsession.c:begin_match`). So entity index is port order, and every tie
below falls to the lower port unless the game's own code picks differently. This file lists the sites and the `tiebreak` match rule that
replaces the order with a draw.

## 1. The rule

`MatchRules.tiebreak` (`engine/core/sm_world.h`), one of:

- **`faithful`** (`SM_TIEBREAK_FAITHFUL`, the zero value). The game's own order, quirks and bugs included. Trace harnesses run this way
  unless given `--tiebreak`.
- **`random`** (`SM_TIEBREAK_RANDOM`). Every genuine tie is settled by a draw, and port-dependent bugs that aren't ties behave the same
  for every port. Designed mechanics are left alone.

**Default.** Random for normal play (the select screen starts on it); faithful for harnesses and tools, whose `MatchDesc` / `World` is
zeroed.

**Synced.** The select screen shows it as the **TIES: RANDOM / TIES: PORT ORDER** toggle at the right end of the stage strip's header;
any joined player's A on it flips it. It lives in `MenuState.tiebreak`, then `MatchDesc.tiebreak`, then `World.rules.tiebreak`
(`begin_match` → `sim_set_tiebreak`), so every peer's checksum covers it.

**The draw.** It consumes no RNG stream, so the games' own streams, which traces feed, are untouched.
`sm_tiebreak_draw(w, kind, a, b)` hashes (match seed `World.rules.seed`, tick, tie kind, the pair); it is symmetric in (a, b), so both
sides of a tie compute the same winner, and every peer and resimulation gets the same answer. The kinds (`SmTie`) are GRAB, LEDGE, ITEM,
PUSH, TRAJECTORY, KO, TRANSFORM and HIT_ONLY. Two ties on one frame between the same pair draw independently.

**The helpers** (`sm_world.h`). Each game's tie sites call these; the cross-game layer (research/crossgame.md) can use the same calls.

| Helper | Use |
|---|---|
| `sm_tiebreak(w, faithful, other, kind)` | The winner: `faithful` under FAITHFUL, a fair draw under RANDOM |
| `sm_tiebreak_swap(w, a, b, kind)` | "The earlier one goes left, unless swapped" (jostle) |
| `sm_tiebreak_prefer(w, best, cand, kind)` | In a scan that keeps the first of equals: does `cand` replace `best`? Key-based, so each of N tied candidates wins 1/N |
| `sm_tiebreak_key` / `sm_tiebreak_order` | Sort keys, and a phase's visiting order (index order under FAITHFUL) |
| `sm_ledge_catch_mark` / `sm_ledge_caught_now` / `sm_ledge_tie` | Same-frame ledge catches: the catch is stamped in `Fighter.ledge_tick` (RANDOM only), and a later catcher asks whether the draw gives it the ledge |
| `hit_first_contact` (`sm_hit.h`) | "The first contact in the log" for games that apply one hit of several: the first contact of whichever attacker wins the draw |
| `sim_set_tiebreak(sim, mode, seed)` | Match setup. `sim_rules_enable` keeps it; harnesses take `--tiebreak faithful\|random SEED` |

**How a tie resolves under random.**
- **Grab ties** of every game: the Grab phase visits entities in a drawn order (`world_step`, `sm_tiebreak_order(SM_TIE_GRAB)`). Grab
  searches read each other only through "already caught", so mutual grabs and two grabbers on one victim are drawn.
- **Ledge ties** (exclusive ledges): the later catcher that finds the ledge held by a same-frame catcher may win the draw. The holder
  then lets go into its own game's fall, as a trump would, with its regrab lockout. In Smash 4 and Ultimate the loser is robbed
  (CliffRobbed); without the rule those two games let both keep the ledge.
- **Jostle** at exactly equal positions: the draw picks which of the pair goes left.
- **Equal-knockback trajectories** and **"first hit applies"** picks: `sm_tiebreak_prefer`.

Designed mechanics that stay in both modes: stage spawn points by port; revival platform slots (placement); Brawl's and Smash 4's random
grab ties and Ultimate's grab rebound (unmodelled); Smash 4's damage-dealt Sudden Death and team spawn formation (unmodelled).

## 2. Per-port bugs under random

| Game | Bug | Random mode |
|---|---|---|
| Melee | A throw by a lower port gives 1 frame less hitstun: the thrower's procAnim launches the victim, and when the victim comes later in the list its own procAnim counts the new hitstun down on the same frame | **Every port gets the higher port's (longer) value.** The victim skips that frame's animation and state update when a throw launched it earlier in the pass (`melee_game.c:thrown_this_pass`). Timers and the push still run |
| Melee | Luigi's Cyclone can start "charged" (an uninitialised field in the original) | **Uncharged** in both modes: our entity is zeroed at spawn (divergence `melee.luigi.cyclone-ub`) |
| Brawl | Faux super armor: a grabber and its victim hit by a third party on the same frame; the higher port of the pair seems to take no hit | **Nobody gets it**, in both modes: every contact is logged before any resolve, so both take their hits |
| Ultimate | A victim processed before its attacker starts its reaction count a frame early (claim `ult.hit.trade-reaction`) | **Nobody starts early**: every port gets what a higher port's victim gets (`ult_damage.c`, `reaction_early`) |

## 3. Engine-wide

| Site | Order dependence | Random mode |
|---|---|---|
| Phases (`sm_world.c:world_step`) | Every phase in entity index order = port order | Only the Grab phase's order is drawn |
| Detection (`sm_hit.c:hit_detect_victim`) | The log is ordered by victim, then attacker index, then hitbox. Trades stay symmetric (log first, resolve later) | Unchanged; the picks that read the log are hooked per game |
| KO placings (`fsession.c:track_kos`) | Eliminations on one tick are ordered by port: the lower port places lower (the higher port wins a last-stock double KO). This is SSB64's rule, applied to every game | Order drawn (`sm_tiebreak_key(SM_TIE_KO)`) |
| Gameplay RNG (`rng_gameplay`) | One stream drawn in entity order: swapping ports swaps the draws. Not a tie | Unchanged |
| Reflect by two reflectors on one frame (`sm_article.c:article_reflect`) | The last writer (the higher port) owns the shot, as in SSB64 and Melee | Not hooked (§5) |

Camera framing, stock counting and the select screen's concurrent presses are order-independent or not gameplay.

## 4. Per game

Every committed trace has at most two fighters, and port 0 is the actor in every order-sensitive one, so a traced case exercises only the
faithful branch. Unit tests construct the genuine ties (§6).

### 4.1 SSB64

- Spawn points: port to map object (designed; kept).
- Simultaneous-KO placing: the lower port gets the worse place (`fsession.c:track_kos`; drawn).
- Grab vs grab, two grabbers on one victim, equidistant victims: the first in list order wins (`ssb64_hit.c:rules_grab`; drawn / `prefer`).
- Equal knockback from two attackers: the first max wins, which also decides `damage_lr`, angle, element and KO credit
  (`process_hit_stats`; `prefer`).
- Shield push / rebound direction from two equal contacts: first (not hooked).
- Same-frame ledge catch: the lower port (`sm_env.c:ledge_taken`; drawn, the loser lets go via `cliff_tie_release`).
- Jostle at d == 0: the lower port is pushed -x (`ssb64_game.c:jostle`; `swap`).
- Revival halo slot: smallest free (placement; kept). Reflect by two: last writer (not hooked).
- Item pickup and stage hazards: not implemented (`SM_TIE_ITEM` ready). Grab beats attack whatever the port (phase order; kept).
- Not a tie: the decomp credits a thrown fighter's hitbox to its thrower; we credit the thrown fighter.

### 4.2 Melee

Proc order registers Hitlag, Anim, Input, Update, Map, Accessory, CollPos, GrabColl, AttackColl, CollResolve and Dynamics; each runs over
the whole list before the next.

- Simultaneous grabs, two grabbers, equidistant victims: the lower port (`melee_hit.c:rules_grab`; drawn / `prefer`).
- Throws: 1 frame less hitstun from a lower port (§2). Traced on the faithful branch by the port-0 throw scenarios.
- Equal knockback: the lower port's trajectory (`pick_strongest`; `prefer`).
- Simultaneous ledge grabs: the lower port (`melee_cliff.c:ledge_taken`; drawn, the loser lets go).
- Landing in the same space: the lower port is pushed left (`melee_states.c:melee_nudge`; `swap`).
- Sudden Death simultaneous KO: the original's rule is not read (claim `melee.port.sudden-death`, unverified); we have no Sudden Death.
- Equal item hit / clank / shield contacts and the held/holder pair hit on one frame: not hooked. Rebirth platform on shared-point
  stages: first free (placement). Item pickup: not implemented.

### 4.3 Brawl (no usable decomp; disassembly, traces, claims)

- Simultaneous grabs: the game orders equal keys by a coin flip (claim `brawl.grab.order`). Not modelled: `brawl_grab.c` lets the lower
  port catch first. Drawn under random; faithful stays lower-port (a gap).
- One grabber, equidistant victims: the strictly smaller key (`prefer`).
- Equal knockback: `brawl_hit.c:resolve_hit` takes the first HIT contact whatever its knockback and drops the others' damage; under
  random, the first contact of the drawn attacker.
- Simultaneous ledge grabs: the lower port (`brawl_cliff.c`; drawn, the loser leaves via its CatchMove exit).
- Item pickup, transformations, Sudden Death, Bowser's Flying Slam KO: not implemented (hooks ready).
- Clank direction, shield contacts from several attackers and a bullet overlapping two fighters: first logged (not hooked; the attacker
  side of shield contacts is last-writer).
- Two reviving on one frame: the shift counts those already reviving (placement; kept).
- Not a tie: `resolve_hit` for a higher-index victim reads the attacker's live hitbox, which a hit that frame may already have replaced.
  Copying the collision info at detection would be both faithful and port-independent.

### 4.4 Smash 4

- Simultaneous grabs: random in the game; ours is the lower port (`sm4sh_damage.c:sm4sh_grab_phase`); drawn under random.
- Grab vs hit: hit beats grab in the game; ours is phase order (a gap, crossgame.md §2.10).
- Several attackers on one victim: the first HIT only (`resolve_victim`); the drawn attacker's under random.
- Ledge trumping: the newer catcher takes it (claim `sm4sh.cliff.trump`); a holder with a higher index is robbed a frame earlier (kept).
  Both catching on one frame: both keep the ledge faithfully; under random the loser is robbed at once.
- Jostle at equal x: both pushed left; `swap` makes them part. With 3+ fighters the last pair overwrites (not a tie).
- Sudden Death by damage dealt, team spawn formation, Little Mac's KO Uppercut tie: not modelled. Respawn point: first unused (kept).

### 4.5 Ultimate

- Simultaneous grabs: the game rebounds both (grab parry); ours is the lower port (`ult_damage.c:ult_grab_phase`), drawn under random.
  The rebound is a gap.
- Several attackers on one victim: the first HIT only; the drawn attacker's under random.
- Trade reaction frame (§2): `hits_trade`, `hits_clank` trace it.
- Ledge trump: the catcher takes it (claim `ult.cliff.trump`); both catching on one frame: both keep it faithfully, the loser is robbed
  under random.
- Jostle at equal x: both pushed left; `swap` under random.
- First fighter's counters are counted a step earlier than the others (claim `ult.timing.port-counters`, unverified; not hooked).
- Respawn point: always point 0 (claim `ult.rebirth.flow`).

## 5. Gaps

- **Not hooked** (order-dependent, left faithful in both modes; rare equal-value cases or small effects): SSB64 shield-push and rebound
  direction; Melee equal item, clank and shield contacts and the held/holder pair hit; Brawl clank direction, shield contacts and the
  bullet on two fighters; reflect ownership in every game; Ultimate's first-fighter counters. Each follows the `sm_tiebreak_prefer`
  pattern when wanted.
- **Not modelled** (the hook is ready): item pickup (`SM_TIE_ITEM`), transformations (`SM_TIE_TRANSFORM`), Sudden Death and sacrificial
  KOs (`SM_TIE_KO`), Little Mac (`SM_TIE_HIT_ONLY`), Fishing Rod and Inhale (`SM_TIE_GRAB`), Ultimate's grab rebound, Smash 4's and
  Brawl's own random grab tie under faithful, teams.
- **KO placings are one rule for every game** (SSB64's); a per-game results rule belongs with each game's time/Sudden Death rules.
- **Three-way ledge ties** under random are decided pairwise, so they aren't uniform; three-way grab and trajectory ties are uniform.
- **The ledge loser** under random lets go from the ledge position, as if trumped the moment it caught; its next frames are approximate.
- **Smash 4 and Ultimate** let a second catcher take a ledge during another's CatchMove/Catch a frame later (both hold). That is our
  trump model, not a tie, and is the same in both modes.

## 6. Verification

- **Faithful byte-identity.** The full suite's output with the rule present is byte-identical to the output without it, for all games.
- **Random mode on the traces.** The suite with `--tiebreak random 7 --rollback-fuzz 30 5` passes every rollback check. Its output equals
  faithful's except where the §2 bug fixes change it: the port-0 Melee throw scenarios (a frame more hitstun) and Ultimate's `hits_trade`
  and `hits_clank` (the reaction starts a frame later).
- **`core_tiebreak`** (`engine/core/tests/tiebreak.c`, no game data): faithful returns the game's pick; random is symmetric, repeatable
  and about 50/50; a 3-way `sm_tiebreak_prefer` scan is about 1/3 each; the drawn order is a sorted permutation; ledge marks count only
  on their frame and only under random; `sim_rules_enable` keeps the rule.
- **`frontend_tiebreak`** (`engine/frontend/tests/tiebreak.c`, needs Melee's files). Foxes on Final Destination: a mutual grab, two
  catching one ledge together, two equal jabs on a third, two standing on one spot. Faithful gives port priority; random over 24 seeds
  goes both ways and each seed repeats; restore-and-resimulate and a snapshot loaded into a second Sim give identical checksums. The
  session check covers the select screen's default, the toggle, the descriptor, and the World's rule and seed.
