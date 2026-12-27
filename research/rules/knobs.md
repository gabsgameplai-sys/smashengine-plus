# Mechanic rules: the knobs a param pack can turn

A **rule** is a mechanic of one game's engine (L-cancel, tripping, the air dodge, the input buffer...) that a param pack
(research/ui/modes_and_transitions.md "Param packs") can move, so a player can change a game comfortably: a Project
M-style Brawl, a Melee with Brawl's ledge rules, an SSB64 without Z-cancel. It is not a fighter's numbers: those are
the games' own key spaces (`brawl.attr.*`, `melee.attr.*`, `ult.fp.*`...).

**The owner's rule: the base engines don't change.** Every knob's default reproduces its game exactly. A knob's
registry default is a sentinel meaning "the game's own" (-1 for a count or a value, 0 for a mode, 1 for a
multiplier); the game reads the knob where the mechanic happens and keeps its own behaviour on the sentinel. With no
pack loaded every game's suite stays at its baseline, and a pack that sets every rule to its sentinel gives the same
World bytes as no pack (tests `frontend_brawlrules`, `frontend_meleerules`, `frontend_ssb64rules`).

## How a rule works (the plumbing, as built)

* **Registry.** Each rule is an entry of `engine/core/sm_params.def` named `rule.<concept>.<what>`, grouped for the lab
  panel ("Rules: landing", "Rules: hitstun and DI", "Rules: movement", "Rules: shield", "Rules: ledge"). The name is
  shared across games where the concept is shared (`rule.lcancel.window` is SSB64's Z-cancel, Melee's L-cancel, and a
  Brawl gaining Melee's). A game-only knob would take the game's prefix (`rule.brawl.<what>`); none is built yet.
* **Owner = game.** A rule's owner is the game it applies to (`SM_PARAM_GAME_*`). A pack names it
  `"rule.lcancel.window@brawl"` (`@melee`, `@ssb64`, `@sm4sh`, `@ultimate`); no owner applies to every game. A lab
  slider commits to every owner.
* **Reads.** `sm_rule_f(sym, game, tick)` / `sm_rule_i(sym, game, tick, native)` (`sm_param.h`): the symbol is an
  index (no string lookup), the cost with nothing set is `sm_param_f`'s few compares. Brawl reads through
  `brawl_rule_f / _i` (`brawl_game.h`), which take the World's edit table and the match's pack directly (so a read
  outside a tick agrees), then the developer override, then the sentinel.
* **Precedence.** A match edit (World.params, in rollback and in the desync hash), then the match's pack (agreed by
  hash in a room), then `SM_PARAM_OVERRIDE`, then the sentinel. All rules are `SM_PW_LIVE`: an edit applies from the
  next read (an L-cancel window from the next landing, a buffer from the next transition check).
* **A rule that is a value of the game's data** (a tuning) is answered inside that game's data read: Brawl's
  `brawl_tune_i` gives `rule.tech.window` for IC 23052 unless the pack or an edit names the IC itself (a direct
  `brawl.ic.i23052@common` entry wins). **A rule that changes control flow** (a feature) is a branch at the point of
  use, cached in the sense that the knob is a symbol, never looked up by name.
* **State.** A feature that needs per-fighter state uses bytes that were explicit padding, zero unless the rule is on
  (Brawl: `BrawlExt.rule_cliff_catches`, `rule_airdodge`), so the World's layout and its bytes with no pack are
  unchanged.
* **Commit key.** The commit key stays u32: a rule is a registry index (below `SM_P_COUNT`), like the other engine
  parameters. Rules are appended at the end of the registry so existing indices keep their meaning.

## The catalogue

Columns: the knob; what it changes; unit and range; each game's own default (64 = SSB64, M = Melee, B = Brawl,
4 = Smash 4, U = Ultimate; "none" = the game lacks the mechanic); kind (T = a tuning of a value the game's data or code
already has, F = a feature: a code path the game gains, gated off by default); built (where it is read today).
Citations for the defaults follow each group. Costs are "cheap" (a branch at one site), "medium" (several sites or a
new state byte), "costly" (a new mechanic with probes to match).

### Group 1: what a Project M-style pack needs first

| knob | changes | unit, range | 64 / M / B / 4 / U | kind | built |
|---|---|---|---|---|---|
| `rule.lcancel.window` | an aerial's landing lag is cut when the shield button (Z in SSB64) was pressed fewer than N frames before landing; 0 = no cancel | frames, -1..30 | 11 / 7 / none / none / none | 64 M: T; B: F | 64, M, B |
| `rule.lcancel.lag_mul` | the factor an L-cancelled landing's lag gets | x, -1..1 | (plain landing) / 1/2 / (1/2) / - / - | T / F | M, B |
| `rule.landing.lag_mul` | every aerial landing's lag | x, 0..3 (1 own) | 1 everywhere | T | 64, M, B |
| `rule.trip.chance` | the random trip's chance per dash / run turn; 0 = none | probability, -1..1 | none / none / IC-derived (~1%) / none / none | B: T; others: F | B, M (a dash; a down bound, Melee has no trip motion) |
| `rule.trip.hit_chance` | the base trip chance of a grounded hit (a hitbox's own trip rate adds) | probability, -1..1 | none / none / IC 3206-3207 / hitbox only / hitbox only | T | B |
| `rule.hitstun.cancel_aerial` | the frame of a reaction from which an aerial may cancel it (past the hitstun: only its end) | frames, -1..1000 | none / none / IC 23088 (26) / common param / common param | T | B |
| `rule.hitstun.cancel_airdodge` | the same for the air dodge | frames, -1..1000 | none / none / IC 23089 (14) / common param / common param | T | B |
| `rule.airdodge.mode` | 1 = Brawl's in place (momentum kept), 2 = Melee's directional with helplessness and a wavedash landing | mode, 0..2 | none / 2 / 1 / 1 / (directional, its own) | F | B (mode 2), M (mode 1) |
| `rule.airdodge.land_lag` | mode 2's landing lag | frames, -1..60 | - / x344 (10) / (10) / - / - | T | B |
| `rule.shield.stun_mode` | 1 = Brawl's formula, 2 = Melee's | mode, 0..2 | (own) / 2 / 1 / (own) / (own) | F | B (mode 2), M (mode 1), 64 (1, 2) |
| `rule.shield.drop_frames` | the shield release's length | frames, -1..60 | GuardOff motion everywhere | T | B |
| `rule.ledge.regrab_frames` | the regrab lockout after letting go | frames, -1..120 | 30 / ledge_cooldown / IC 23050 (30) / param / param | T | 64, M, B |
| `rule.ledge.intangible_frames` | intangibility on a catch | frames, -1..120 | (own) / x49C (30) / IC 23051 (23) / param / param | T | M, B |
| `rule.ledge.regrab_limit` | catches per airtime that give intangibility; -1 none | count, -1..30 | none / none / none / none / (own decay) | F | B |
| `rule.di.non_tumble` | trajectory DI on a launch below tumble | 0 / 1 | (own) / (own) / 0 / (own) / (own) | F | B |
| `rule.tech.window` | the tech input window before the bounce | frames, -1..60 | (own) / 20 / IC 23052 (16) / param / param | T | B |
| `rule.tech.lockout` | the lockout after a tech press | frames, -1..120 | (own) / 40 / IC 23053 (40) / param / param | T | B |
| `rule.meteor_cancel.start` | frames (out of hitlag) after a meteor before a jump / up special may cancel it | frames, -1..120 | none / x7F0 / IC 3022 meteor_cancel_delay (25; 20..60) / none / none | T | M, B |
| `rule.meteor_cancel.lockout` | the early-attempt lockout: a jump / up special input that came too soon after the one before is refused | 0 / 1 | - / 1 (x1C) / 1 (IC 23053, 40) / - / - | F | M, B |
| `rule.meteor_cancel.angle_min` / `_max` | the hit angles that count as a meteor | degrees, -1..360 | - / x7E8..x7EC / IC 22001..22002 (230..310) / - / - | T | M, B |

Defaults and their sources:

* L-cancel / Z-cancel: SSB64 `ftCommonAttackAirProcMap` (a Z press within the last 10 frames lands as a plain landing:
  `tics_since_last_z > 10`; `engine/games/ssb64/ssb64_attack.c attackair_map`), so the window in "fewer than N frames"
  terms is 11. Melee `ftCo_LandingAir_EnterWithLag` (frames since the L/R press below `p_ftCommonData->xE4`, the lag
  divided by `xE8`; `melee_attack.c melee_attack_air_land`). Brawl has none; with the rule it gains Melee's (claim
  `brawl.rule.lcancel`, `brawl_status.c rule_landing_lag`). Smash 4 and Ultimate land with their aerials' landing lag
  and auto-cancel windows only.
* Landing lag: SSB64 LandingAir* at the motion's rate; Melee the attribute's `landingair*_lag`; Brawl IC 2977 + the
  aerial's motion kind, times 1 + IC 3232 (`brawl_status.c` Landing_Attack_Air).
* Tripping: Brawl `ftUtil::isSlip` (kind 1 run turn: IC 3212 + (1 + handicap) / 2 x (IC 3211 - IC 3212); kind 2 dash:
  IC 3210 / 3209; times IC 3208) and `ftUtil::isSlipDamage` (IC 3207 / 3206 plus the hitbox's trip rate;
  `brawl_damage.c`). Melee and SSB64 have no random trips.
* Hitstun cancel: Brawl's damage statuses start RA-Basic 6 / 7 at IC 23088 / 23089 and its PSA lets an aerial / air
  dodge through when they reach 0 (`brawl_damage.c init_common`). Smash 4 and Ultimate keep the equivalent frames in
  their common parameters (`fighter_param_common.bin`, `common.prc`).
* Air dodge: Melee `ftCo_EscapeAir.c` (3.1 along the stick, x0.9 per frame, FallSpecial, LandingFallSpecial with
  x344; claim `brawl.rule.airdodge-melee` for the Brawl version). Brawl's Escape_Air keeps the fighter's momentum and
  fall. SSB64 has no air dodge.
* Shieldstun: Melee `ftCo_Guard.c:ftCo_80092F2C` (x28C x damage x (1 - light-shield term) + x290); Brawl
  floor(((1 - IC 3249) x damage x IC 3242 + IC 3243)) (`brawl_guard.c`; claim `brawl.rule.shieldstun-melee`).
* Ledge: Melee `ftCommonData ledge_cooldown` and `x49C` (`melee_cliff.c`); Brawl IC 23050 / 23051 (`brawl_cliff.c`).
  Project M's "intangibility is zero after the fifth catch" is `rule.ledge.regrab_limit` 5.
* Buffer: Brawl's controller keeps a 10-frame log that the transition check replays (`soStatusModuleImpl::
  checkTransition`, `brawl_psa.c brawl_check_transition`; claim `brawl.input.buffer`). SSB64 and Melee read only the
  current frame.
* DI: Brawl turns only a tumble launch (DamageFly's first frame; `brawl_damage.c correct_damage_vector`).
* Tech: Brawl IC 23052 / 23053 (the PSA's tech terms read them); Melee's 20 / 40 (SSBWiki; the decomp's
  `ftCo_Passive` reads its common data).
* Meteor cancel: Brawl's own is ported and traced (claim `brawl.meteor.cancel`; Dolphin probes
  `tests/brawl/misc_meteor_cancel` and `misc_meteor_lockout`): a hit angle inside IC 22001..22002 arms RA-Bit 18 and
  LA-Basic 57 = IC 3022 (counted out of hitlag); DamageFly's action script registers the jump and up special with
  LA-Basic 57 <= 0, the damage speed falling and the jump button's earlier press at least IC 23053 (40) frames before;
  `ftStatusUniqProcessDamage::exitStatus` stops the damage speed. The "9 frames" sometimes quoted is not vanilla data:
  every vanilla delay is 20 or more. Melee: `ftCo_Damage.c` `doIasa` (x1A / x1B from x7F0) with the x1C lockout in
  `ftCo_800D69C4` / `ftCo_800CB8E0` (claim `melee.meteor.cancel`). Rule plumbing: Brawl's start replaces IC 3022,
  lockout 0 reads IC 21014 as long ago, the angles answer IC 22001 / 22002; Melee's replace x7F0, x1C and the range.

### Group 2: movement and defence

| knob | changes | unit, range | 64 / M / B / 4 / U | kind | built |
|---|---|---|---|---|---|
| `rule.traction.mul` | ground friction, every reader of it (Project M doubles it above walk speed: not that) | x, 0..4 (1 own) | 1 | T | B (IC 3004) |
| `rule.dash.turn_window` | the frames a stick flick stays a smash for the dash's and Turn's turn (Brawl IC 23031, 2) | frames, -1..30 | own each | T | B |
| `rule.dash.dance_window` | how long a dash may still turn into a dash back (Brawl IC 23032, 6) | frames, -1..60 | own each | T | B |
| `rule.dash.shield` | shield during the initial dash | 0 / 1 | own each | F | no |
| `rule.run.crouch` | crouch out of a run | 0 / 1 | own | F | no |
| `rule.jump.dash_momentum_mul` | the share of ground speed a jump keeps, times this | x, 0..2 (1 own) | own | T | B (IC 3014) |
| `rule.physics.delay` | a speed a new status sets (a jump's, the fast fall's, the directional air dodge's) moves the fighter on the next tick (1) or on the tick the status starts (0) | 0 / 1 | 0 / 0 / 1 / (own) / (own) | F | B |
| `rule.physics.takeoff_gravity` | gravity on a ground jump's first rising frame (1); 0 rises by the full jump speed that frame, Melee's order | 0 / 1 | (own) / 0 (`ftCo_Jump_Phys_Inner`) / 1 / (own) / (own) | F | B |
| `rule.jump.keep_speed` | a ground jump's x speed: clamped to the air top speed at takeoff (0) or kept up to the jump's top x speed and worn down by air friction (1); with 1 the Fall / aerial reset (kinetic 19) keeps the speed too | 0 / 1 | (own) / 1 (`ftCo_800CB110`) / 0 / (own) / (own) | F | B |
| `rule.friction.recheck` | ground friction doubled (IC 3119) while faster than the walk: chosen once at a stop energy's reset, the standing / landing / squat brake never (0), or each frame (1) | 0 / 1 | (own) / 1 (`ft_80084F3C`) / 0 / (own) / (own) | F | B |
| `rule.dash.keep_speed` | a dash's speed into the next status (0: 0.3 of it, IC 3125, unless a run or jump) and a run brake's start (0: at most the dash's start speed IC 3005); 1 keeps both | 0 / 1 | (own) / 1 / 0 / (own) / (own) | F | B |
| `rule.jump.short_hop_frames` | the jump squat / short-hop decision frames (Brawl IC 23002) | frames | own | T | no |
| `rule.grab.jump_cancel` | a grab out of a jump squat | 0 / 1 | own each | F | no |
| `rule.jump.double_cancel` | an aerial cancels a double jump's rise | 0 / 1 | own | F | no |
| `rule.airdodge.interrupt_aerial` | an air dodge may interrupt an aerial | 0 / 1 | own | F | no |
| `rule.grab.release_mode` | Melee's or Brawl's grab release | mode | own | F | no |
| `rule.shield.powershield_window` | the reflecting powershield's frames (Brawl IC 23078, 4) | frames, -1..30 | none / own / IC 23078 / own / own | T | B |
| `rule.shield.light` | analog light shield | 0 / 1 | none / 1 / none / none / none | F | no |
| `rule.armor.kb_threshold` | knockback-threshold armour (Project M's subtractive armour) | mode | own | F | no |

### Group 3: hits

| knob | changes | unit, range | 64 / M / B / 4 / U | kind | built |
|---|---|---|---|---|---|
| `rule.hitlag.mul` | hitlag (already per game: `ssb64.hitlag.*`, `sm4sh.hitlag.*`; Brawl IC 2018-2020) | x | 1 | T | per game, not as a rule |
| `rule.kb.stack` | a hit in hitstun: replace (Melee) or combine (Brawl's composeDamageSpeed) the launch; the 10-frame rule | mode | own | F | no |
| `rule.kb.gravity_term` | gravity in the knockback (Melee's falling speed term) | 0 / 1 | own | F | no |
| `rule.glancing` | glancing blows | 0 / 1 | none / none / none / own / own | F | no |
| `rule.crouch_cancel.kb_mul` | knockback while crouching (Melee 2/3, Brawl only hitlag) | x | own | T / F | no |
| `rule.trip.techable` | a trip can be teched | 0 / 1 | own | F | no |
| `rule.tech.ledge` | ledge teching | 0 / 1 | own | F | no |
| `rule.bounce.jab_reset` | floor-hit bounce and jab resets (Brawl's PSA has none, Project M's Hitstun.asm adds) | 0 / 1 | own | F | no |

### Group 4: ledges, grabs and modes

| knob | changes | unit, range | 64 / M / B / 4 / U | kind | built |
|---|---|---|---|---|---|
| `rule.ledge.autosweetspot` | catch from behind / in recovery attacks | mode | own | F | no |
| `rule.ledge.act_sooner` | frames before a catch can be acted out of | frames | own | T | no |
| `rule.ledge.occupancy` | others can't catch during a ledge getup until half its motion (Project M's "possession by variable") | 0 / 1 | own (0) | F | B: the getup's leaveCliff (on reaching the stage) waits for half its motion; a climb already holds past half, a roll does not |
| `rule.ledge.tether` | tethers can't edgehog / be edgehogged; tether catch rules | mode | own | F | no |
| `rule.ledge.backward_upspecial` | backward catches only out of up specials | 0 / 1 | own | F | no |
| `rule.pummel.speed` / `.damage` | pummels | x | 1 | T | no |
| `rule.jab.chain` | jab chaining | mode | own | F | no |
| `rule.footstool.input` | footstool input | mode | none / none / own / own / own | F | no |
| `rule.mode.turbo` | any move cancels into any move on hit / shield | 0 / 1 | 0 | F | no: one transition-check hook per game (Brawl: `brawl_check_transition` with every group enabled after a hit) |
| `rule.mode.regen` | "0 to death": damage heals over time | rate | 0 | F | no |

## Where Smash 4 and Ultimate would take the hooks

Their status code runs through interpreters (Smash 4's MSC scripts, `engine/games/sm4sh/sm4sh_msc_*.c`; Ultimate's
AArch64 status interpreter and its natives, `engine/games/ultimate/ult_*`), so a rule there is not a branch in a
hand-written status but one of two things:

* **A parameter read answered by the rule** (the tunings: landing lag, hitstun-cancel frames, tech window, ledge
  frames, shield release, buffer, trip chance): Smash 4's `fighter_param_common.bin` reads (`sm4sh_tune.c`'s
  `SM4SH_CP` read path), Ultimate's `common.prc` reads (`ult_param_hash_def`, the WorkModule::get_param natives). The
  Brawl pattern applies: the rule answers when the pack names no direct entry. `ult_tune.c` notes that `common.prc`
  is not yet covered by its commits: that read path comes first.
* **A native hook** (the features: L-cancel, a Melee-style air dodge, the buffer's length, DI below tumble): the
  native the interpreter calls (Ultimate: ControlModule's buffer natives, the landing natives' lag, KineticModule's
  air-dodge energy; Smash 4: the MSC syscalls of the same names), gated on the rule.

**Moved out (2026-12-07, PB-CTL-BRAWL):** `rule.buffer.frames` (the Brawl transition check's log length; 0 none, -1 Brawl's 10)
left the packs for the player's controls (research/ui/controls_plan.md §3 "The buffer leaves the param packs", §4.3): base Brawl
uses its buffer, so it is a per-player input option (`SmInputOpts.buffer`, read by `brawl_buffer_entries`), not a pack rule. The
registry entry, its read in `brawl_check_transition` and `pm_lite.toml`'s line (0, no buffer) are gone; a room that wants no buffer
forces buffer 1 through its input rule. frontend_brawlrules' buffer checks moved to the option.
**PM-lite's buffer (2026-12-08, PB-CTL-PACKBUF):** under `pm_lite.toml` the buffer comes from the pack's controller rules, not
from a value: its `[controls]` section takes the buffer over (`buffer = true`), so each Brawl player plays their BUFFER IN A PACK
option (default off, 1 frame: Melee's no buffer) instead of their BUFFER FRAMES, a room's buffer rule still winning
(research/ui/controls_plan.md §4.3.1, data/README.md "packs/").

## What is built (part 1, 2026-11-29)

* Brawl: all of Group 1 except meteor cancel; `data/packs/pm_lite.toml` moves them (inspired by, not a copy of,
  Project M). Test `frontend_brawlrules`.
* Melee: `rule.lcancel.window`, `rule.lcancel.lag_mul`, `rule.landing.lag_mul`, `rule.ledge.regrab_frames`,
  `rule.ledge.intangible_frames`. Test `frontend_meleerules` (the regrab lockout's moved value is not yet driven by a
  scenario).
* SSB64: `rule.lcancel.window` (the Z-cancel), `rule.landing.lag_mul`. Test `frontend_ssb64rules`.

## What is built (part 2, 2026-11-29)

* Brawl: the meteor cancel itself (it was missing; ported from the lifted code, traced) and its four rules; ledge
  occupancy; Group 2's tunings: traction, jump momentum, the dash's turn and dance windows, the powershield window.
  `pm_lite.toml` adds meteors 260..280 with a 16-frame cancel and the lockout, occupancy, a 3-frame powershield.
  Test `frontend_brawlrules` (each new scenario's bytes at the sentinels; each moved value).
* Melee: the meteor cancel's start / lockout / angles; `rule.trip.chance` (a feature: a dash may trip into a down
  bound); `rule.airdodge.mode` 1 (in place, Fall, a plain landing); `rule.shield.stun_mode` 1. Test
  `frontend_meleerules` (the lockout's moved value is not driven by a scenario yet: the arming is).
* SSB64: `rule.ledge.regrab_frames`, `rule.shield.stun_mode` 1 / 2. Test `frontend_ssb64rules`.

Not built, and why:

* Brawl Group 2 features that are a status's transition groups (shield in the initial dash, crouch out of a run, a grab
  out of the jump squat, the double jump cancel): the groups come from the status table (ftStatusData), not the action
  scripts, so a rule needs a per-status group mask in `brawl_check_transition` and a probe of which groups each status
  enables. The short hop's timing is the fighter's own jump squat (IC 23002, per fighter): a rule would be an offset,
  not a frame count. Light shield needs an analog shield size Brawl lacks.
* Melee's buffer (once a pack rule, now a controls option that Melee ignores: research/ui/controls_plan.md §3): Melee's
  interrupts read this frame's `pressed` bits; a buffer needs a per-fighter log of presses consumed at the next state change,
  a byte layout of its own.
* SSB64's ledge intangibility comes from the catch's motion script (hit status events), not a constant: a rule
  would override the script's timer at the catch.

Next: the Brawl status-group features above (with a probe of Dash's / Run's / Jump_Squat's groups), Melee's buffer,
`rule.ledge.occupancy` for Melee and SSB64, `rule.traction.mul` for Melee (its ground_friction attribute) and SSB64.
Smash 4 / Ultimate: the parameter-read path, then the natives (above).

## What is built (part 3, 2026-12-01: acting out of lag)

The rhythm fight's mode (research/ui/rhythm_fight.md §8) needs every fighter able to act out of any lag on the frame its planner picks. Six rules,
all "Rules: acting out", Melee only for now (`melee_states.c` melee_act_cancel / melee_act_window, run in pass 3 after Turbo Mode's cancels):
`rule.act.hitstun`, `rule.act.shieldstun` (shield stun, the shield's release and the shield held), `rule.act.landing` (landing, the landing lag of an
aerial, the landing after a special fall), `rule.act.dodge` (spot dodge, rolls), `rule.act.getup` (the downed and getup statuses, techs; not the getup
attack), `rule.act.rebound` (a clank's rebound). Each value is the status's frame (frames since entering it, hitlag included) from which a NEW input
(a button or trigger pressed, a stick leaving its deadzone) leaves it through the gates the status's own IASA runs once the lag is over: Wait's on the
ground (ftCo_Wait_IASA), Fall's in the air (ftCo_Fall_IASA_Inner), exactly what ftCo_Damage_IASA does when hitstun ends. -1 (the sentinel) is the
game's own; nothing past the status test and the new-input test runs with no pack. The end lag of attacks is Turbo-always (`World.rules.turbo & 4`).

## What is built (part 4, 2026-12-02: the rhythm fight's air exchanges)

`rule.kb.mul` ("Rules: hitstun and DI", Melee only for now): a scale on every hit's knockback, applied in `melee_hit.c` knockback_p before the game's
cap, so the hitstun derived from it scales too. 1 (the default) is the game's own and leaves every value bit-identical (the multiply is skipped). The
rhythm fight's mode sets 0.7 (research/ui/rhythm_fight.md §9) so launches at its higher heal limit stay short enough to chase. The mode's other air
params (extra mid-air jumps, air speed and drift acceleration, air friction) are not registry rules: they are lab commits of each fighter's own
attributes (`max_jumps`, `air_drift_max`, `air_drift_stick_mul`, `aerial_drift_base`, `aerial_friction`; SM_PK_MELEE_ATTR), scaled from the shipped
values at the match's start.

## What is built (part 5, 2026-12-08: the physics delay)

`rule.physics.delay` ("Rules: movement", Brawl only): Brawl changes most statuses in its transition check, after the tick's move
(docs/porting/brawl-facts.md item 6), so a speed the new status sets first moves the fighter on the next tick. SSB64 and Melee run
their interrupts before physics and have no such delay. 0 removes it the way Project+'s physics fix does (research/brawl/physics_delay.md):
the ground, aerial and multi-jump kinetics put one frame of gravity in the jump's speed and move the fighter by it from where the tick
began (`brawl_status.c jump_early`); the fast fall's first tick updates the gravity energy again late in the tick and moves by it,
dropping that tick's drift (`brawl_rule_instant_fastfall`); the directional air dodge (`rule.airdodge.mode` 2) moves on its first tick
and a move into the floor stops on it (`airdodge_early`). Brawl's own air dodge sets no speed, so it has nothing to move. -1 (the
sentinel) and 1 are Brawl's order; each read is behind a status change or the fast-fall bit, so with no pack nothing changes. Checked
against Project+'s movement traces (claims `brawl.rule.no-delay-*`). `pm_lite.toml` sets 0. Test `frontend_brawlrules` ("the physics
delay": Fox's jumps and fast fall, Kirby's multi-jump, the air dodge, a wavedash, a resim).

## What is built (2026-12-08, PB-M-PMLRULES: the takeoff and the earlier-hitbox shift)

`rule.physics.takeoff_gravity` ("Rules: movement", Brawl only): Brawl's ground jump takes a frame of gravity in its first rise; Melee's
Jump skips gravity on its first physics frame (`ftCo_Jump_Phys_Inner`), so its first rise is the full jump speed. 0 takes Melee's order
(`brawl_status.c jump_takeoff`): with `rule.physics.delay` 0 the takeoff tick rises by the full speed; with Brawl's delay the takeoff
tick does not move and the speed is set a frame of gravity above, so the next tick rises by the full speed. Aerial and multi-jumps keep
their own (Melee's aerial jump takes gravity at once too). With the pack's Melee jump speeds, Fox's and Marth's hop heights are Melee's
to the digit (frontend_pmlcheck); air times differ by the landing's ECB (research/rules/pm_lite_fighters/METHOD.md section 5).
`pm_lite.toml` sets 0. Test `frontend_brawlrules` ("the physics delay": the first tick with and without the delay, the aerial jump, a
resim). The earlier-hitbox shift is a fighter key, not a rule: `brawl.time.<subaction>.h` (METHOD.md section 3).

## What is built (2026-12-09, PB-W-PML-DRAG: the drag)

The player (2026-12-09, `--pack pm_lite`): Fox dashing, short hopping and letting go of the stick travels less than Melee's, most
of all a short hop nair. His attributes were already Melee's; three Brawl movement rules were not (frontend_pmlcheck's slide and
hop measures, METHOD.md section 5). All three are "Rules: movement", Brawl only, -1 / 0 Brawl's, 1 Melee's; every read sits behind
a status change or a ground brake, so with no pack nothing changes.

`rule.jump.keep_speed`: Brawl's ground jump computes its x speed as Melee's does (ground speed x IC 3014 + stick x IC 3012, at most
IC 3015, jump_h_max_velocity), then the control energy's reset clamps it to the air top speed IC 3029 (`limitSpeed`). Melee keeps it
(`ftCo_800CB110`) and `aerial_friction` wears the excess down; our control energy brakes toward IC 3029 by IC 3030 when over it, the
same thing. 1 keeps the jump's speed (`brawl_status.c` change_kinetic case 1, the default path only: the footstool's path and the
gimmick launch keep Brawl's, Melee has no footstool) and also the speed of the Fall / Attack_Air reset (kinetic 19), up to IC 3032:
the aerials re-reset the control energy, so without it a short hop nair is clamped again on the nair's first tick. That makes a walk
off a ledge at run speed keep it too (Melee's Fall keeps `self_vel`). Aerial jumps keep Brawl's clamp (Melee's aerial jump sets its
own speed from the stick). Fox's dashing short hop leaves at 1.34 (Brawl's clamp: 0.81; Melee 1.41).

`rule.friction.recheck`: Melee brakes the ground speed by `ground_friction`, times `friction_when_above_walk_speed` (2) while
|speed| > `walk_max_vel`, chosen each frame (`ft_80084F3C`: Wait, Landing, KneeBend, Squat, most grounded attacks and specials).
Brawl's stop energy (mode 0: grounded specials, kinetic 6) chooses traction x IC 3119 (2) once at its reset (claim
`brawl.ke.stop-reset`), and its motion energy's braking (mode 2: Wait, Landing, Jump_Squat, the Squat family, kinetic 15) is the
traction alone. 1 re-chooses both each frame from the speed before the brake (`rule_friction`), only while the brake is one a reset
gave (a uniq process's own, Fox's Illusion end 0.15, stays). The modes 13-15 (the traction times IC 3268 / 3446 / 3444) and the run
brakes (mode 18) are left: Melee's RunBrake, Dash and Turn brake by `ground_friction` x `run_dash_turn_friction_multiplier` (1 here,
as IC 3128 is 1) for the whole status, as Brawl's do. Where it shows: the jump squat out of a run (Melee's KneeBend brakes 0.16 a
tick from 2.2; without it, `rule.jump.keep_speed` alone overshoots Melee's hop: 1.54 for 1.41).

`rule.dash.keep_speed`: Brawl's `ftStatusUniqProcessDash::exitStatus` keeps IC 3125 (0.3) of the dash's speed when the dash ends in
anything but a run, a jump squat or a few attacks (a stand, a turn), and the run brakes (kinetic 7) start at most at the dash's start
speed IC 3005 (`reset_stop`). Melee's Dash and RunBrake keep the speed. 1 skips both (the cap only in RunBrake and TurnRunBrake).
For PM-lite's Fox (dash start 1.9 under his 2.2 run) the run brake lost 0.3 at once and a dash let go stopped dead at its end.

The brief's guess was the stop energy's once-chosen brake for the slide; measured, the slide's statuses are Dash, RunBrake (mode
18) and Wait (motion mode 2), so the dash exit and the run brake's cap were the slide's cause and `rule.friction.recheck` only moves
the jump squat (and Melee's doubling above walk speed in landings and grounded specials). `pm_lite.toml` sets all three to 1.
Measured (frontend_pmlcheck, `research/rules/pm_lite_fighters/expected.txt` checks them): Fox's slides out of a 6-tick dash and a
run 29.16 / 29.19 (Melee 29.16 / 29.16; before 24.67 / 23.74), his dashing short hop's drift 23.70 (Melee 26.79; before 13.85),
the same with a nair 23.70 (Melee 25.78; before 13.85). The hop's remainder: Brawl enters the jump squat after the tick's move, so
its first squat tick is still the dash's (traction alone, stick neutral) and the jump leaves 0.07 slower; and the short hop's air
time is 2 ticks shorter (the landing ECB, METHOD.md section 5). Test `frontend_brawlrules` ("the drag": each rule at -1, 0, 1 on
Fox's run slide, dash slide and short hop nair; the run brake's cap with a 1.9 dash start; a restore and resim).

## Planned: Melee-informed fighter tuning for the PM-lite pack (2026-12-06, the player)

The pack so far moves only mechanic rules ("no fighter's numbers change"). Next, the player wants **Brawl fighters' frame data
tweaked toward Melee's**, so the pack is our own Melee-flavoured Brawl rather than a copy of Project M's or Project+'s
per-fighter changes. Principles:

* **Source is Melee, never Project M or Project+.** For a fighter in both games, the target is Melee's own numbers (the decomp's
  attributes and move scripts, our Melee traces, `tools/moveset.py`'s frame-data tables for both games). Their values are not
  looked up or copied; where a choice is needed it is ours, written down.
* **Move-level values through the existing key spaces**, as pack entries: Brawl's hitbox and script arguments (key space
  `SM_PK_BRAWL_MOVE`, one parameter per event argument: sm_param.h) and attributes (`brawl.attr.*`). The tweaks are data,
  judged by the same checks as a lab commit, and every one can be moved in the lab panel.
* **What gets tuned:** startup, active frames, IASA / end lag and aerial landing lag toward Melee's for the shared fighters'
  shared moves; damage, knockback and angles only where a move plays a different role without it; movement attributes (jump
  squat, gravity, fall speeds, dash and run, traction) toward Melee's for the shared cast. Brawl-only fighters get a consistent
  treatment by archetype (decided per fighter and documented), not invented one by one.
* **Scope first:** the Melee cast that is also in Brawl (Mario, Luigi, Peach, Bowser, Donkey Kong, Yoshi, Fox, Falco, Link,
  Zelda and Sheik, Samus, Kirby, Pikachu, Jigglypuff, Ness, Ice Climbers, Captain Falcon, Ganondorf, Marth, Mr. Game and Watch).
* **Method:** a table per fighter (move, Brawl value, Melee value, our value, why) in `research/rules/pm_lite_fighters/`, one
  file per fighter; the pack entries generated from it; a suite run showing the base Brawl suite unchanged with no pack; a
  playtest of the pack.
* `pm_lite.toml`'s header ("no fighter's numbers change") changes when this lands.

**Built: the pilot (2026-12-08, PB-PML-PILOT; Fox and Marth).** The method is `research/rules/pm_lite_fighters/METHOD.md`:
`frontend_pmlcheck --measure` plays each move the same way in Melee and Brawl (startup, active window, first actionable tick,
landing lag, jump squat, movement speeds), `tools/pm_lite_gen.py` turns a fighter's table into pack entries and the check's
expectations, and `frontend_pmlcheck` (ctest) checks the pack's Brawl against them. A move's timing needed a key no space had:
**motion timing** (`SM_PK_BRAWL_TIME`, `brawl.time.<subaction>.f1..f4 / m1..m4@<fighter>`), up to four knots on a subaction's
animation frames with the clock's multiplier up to each, what a Frame Speed Modifier does, for the animation and every
script thread on its clock alike (`brawl_tune.c` "motion timing"; read only with a pack or an edit active). Found on the way:
`rule.landing.lag_mul` scales only Landing_Attack_Air's animation; the interrupt comes at the aerial's landing-lag attribute's
tick whatever the multiplier (Brawl's 1 + IC 3232 = 1.35 x 0.815 = 1.1 x the lag, which the interrupt precedes), so the
pack's 0.815 changes nothing a player can act on; L-cancelling (x 1/2) does.

## What is built (2026-12-23, RF-GAMES: SSB64 reads the act-out rules)

SSB64 now reads part 3's act-out rules, `rule.kb.mul` and Turbo-always, for the rhythm fight on SSB64 (research/ui/rhythm_fight.md §16).
All default off, and a plain SSB64 match is unchanged (the SSB64 suite: 361 of 361).
- `rule.act.hitstun / shieldstun / landing / dodge / getup / rebound` (`ssb64_states.c` `ssb64_act_window`, read at `SM_PARAM_GAME_SSB64`
  and only when committed). The damage statuses (DamageHi1 .. DamageFlyRoll, DamageFall) take hitstun. The guard set-off takes shieldstun.
  Landing, light / heavy landing, the special fall's landing and the aerials' landings take landing. Escape F/B take dodge. Down bounce ..
  passive stand and Passive take getup. Rebound / rebound wait take rebound. From the rule's frame on, a fresh input (a tap of A, B, Z, R, a C
  button, or a stick tap) runs the status' own ground / air interrupt (`ssb64_act_cancel`, called before the status' interrupt in
  `ssb64_game.c` `act`).
- Turbo-always (`World.rules.turbo & 4`): an attack status (Attack11 .. AttackAirLw) is actionable from its first frame. SSB64 reads no
  other Turbo bit (no hit-gated Turbo).
- `rule.kb.mul` (`ssb64_hit.c` `ssb64_knockback`): the knockback multiplied before the game's cap.

## What is built (2026-12-23, RF-SM4: Smash 4 reads the act-out rules)

Smash 4 now reads part 3's act-out rules, `rule.kb.mul` and Turbo-always, for the rhythm fight on Smash 4 (research/ui/rhythm_fight.md §16.5).
All default off, and a plain Smash 4 match is unchanged.
- `rule.act.*` (`sm4sh_status.c` `sm4sh_act_window`, read at `SM_PARAM_GAME_SM4SH`, counted on the status's age with hitlag included):
  - hitstun: Damage .. DamageFall;
  - shieldstun: GuardOn .. GuardDamage;
  - landing: Landing, LandingLight, LandingAttackAir, LandingFallSpecial;
  - dodge: Escape, EscapeF/B;
  - getup: DownBound .. DownDamage without DownAttack, plus Passive and PassiveFB;
  - rebound: ReboundStop, Rebound.

  From the rule's frame on, a fresh input (a button pressed this tick, a stick flick, a C-stick smash) runs Wait's ground group or Fall's air
  group in place of the status's main (`sm4sh_act_cancel`, from `sm4sh_game.c` `collide`).
- Turbo-always (`World.rules.turbo & 4`): a common normal (Attack .. AttackAir) is actionable from its first frame. There's no hit-gated Turbo.
- `rule.kb.mul` (`sm4sh_damage.c` `knockback`): the knockback multiplied last. Smash 4's sim has no cap.

## What is built (2026-12-23, RF-BRAWL: Brawl reads the act-out rules)

Brawl reads part 3's act-out rules, `rule.kb.mul` and Turbo-always, for the rhythm fight on Brawl (research/ui/rhythm_fight.md §16.5). All
default off, and a plain Brawl match is unchanged.
- `rule.act.hitstun / shieldstun / landing / dodge / getup / rebound` (`brawl_psa.c` `brawl_act_window`, read with `brawl_rule_f` at
  `SM_PARAM_GAME_BRAWL`). Damage .. Damage_Fall take hitstun; Guard_On .. Guard_Damage shieldstun; Landing .. Landing_Fall_Special landing;
  Escape, Escape_F / _B dodge; Down_Bound .. Down_Roll, Down_Bound_Damage, Down_Damage, Passive, Passive_Stand getup; Rebound_Stop / Rebound
  rebound. From the rule's frame on, a fresh input (attack, special, jump, guard or smash pressed this frame, or a stick flick) turns on the
  situation's standard interrupt groups (as the action script's Allow Interrupt: ground 1..8, air 9..18) for that frame's transition check in
  `brawl_fix_position`; when no term takes the input the groups go back.
- Turbo-always (`World.rules.turbo & 4`): the common normals (Attack11 .. Attack_Air) are in that window from their first frame. Brawl reads
  no other Turbo bit.
- `rule.kb.mul` (`brawl_damage.c` `brawl_knockback_weight`): the knockback multiplied before the game's cap.

## What is built (2026-12-23, RF-ULT: Ultimate reads the act-out rules)

Ultimate reads part 3's act-out rules, `rule.kb.mul` and Turbo-always too, for the rhythm fight on Ultimate (research/ui/rhythm_fight.md §16.5).
All default off, and a plain Ultimate match is unchanged (the Ultimate suite: 3335 pass, 0 fail, 0 missing).
- `rule.act.hitstun / shieldstun / landing / dodge / getup / rebound` (`ult_status.c` `ult_act_window`, read at `SM_PARAM_GAME_ULTIMATE`
  and only when committed). DAMAGE .. DAMAGE_FALL (0x47 .. 0x4F) and LANDING_DAMAGE_LIGHT take hitstun. GUARD_ON .. GUARD_DAMAGE take
  shieldstun. LANDING, LANDING_LIGHT, LANDING_ATTACK_AIR and LANDING_FALL_SPECIAL take landing. ESCAPE, ESCAPE_F / _B, ESCAPE_AIR and
  ESCAPE_AIR_SLIDE take dodge. DOWN .. DOWN_REFLECT_LR (not DOWN_EAT or the get-up attack), PASSIVE and PASSIVE_FB take getup.
  REBOUND_STOP / REBOUND take rebound. The frame is the status frame, which doesn't count the hit stop (Melee's does). From the rule's frame
  on, a fresh input (a button's trigger, or the stick crossing 0.25 this tick) runs Wait's ground groups (sub_wait_ground_check_common) or
  Fall's air group (sub_air_check_fall_common): `ult_act_cancel`, before the status's main in `ult_game.c` `ult_status_chain`.
- Turbo-always (`World.rules.turbo & 4`): a common normal (ATTACK .. ATTACK_AIR, 0x27 .. 0x36) is actionable from its first frame. Ultimate
  reads no other Turbo bit.
- `rule.kb.mul` (`ult_damage.c` `knockback`): the knockback multiplied after rage, before `reaction_max`. Every path goes through it:
  hits, throws and another game's hits.
- Ultimate has no `rule.landing.lag_mul`: its landing lags are fighter_param values, which the pack halves as lab commits (`rf_ultimate.c`).
