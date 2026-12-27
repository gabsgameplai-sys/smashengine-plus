# Engine and cross-game parameter census (lab mode)

The tunable constants of the shared engine and the cross-game layer live behind `sm_param_f` (`engine/core/sm_params.def`, owner
`SM_PARAM_COMMON` or `sm_param_pair(attacker_game, victim_game)`). `sm_param_f` returns the entry's default until an overlay exists, so
a converted literal keeps its old value bit for bit.

## What the engine owns

The shared engine is thin. `sm_hit.c` and `sm_xhit.c` do not combine games' formulas: crossgame.md §2.3 gives the victim's game the
knockback, hitstun, hitlag (both sides), shield and launch, and the attacker's game the damage, staling and rage, so each hit formula is
one game's own code with that game's constants. What the engine itself owns is the boundary's plumbing (unit ratio, the generic grab
timer, revival headroom, partner placement, ledge trumping, tie-break draws), which has few numbers. The tuning surface is therefore
(a) those few engine numbers, (b) each game's formula literals that are not in its game data (SSB64: all of them; Smash 4 and Brawl: the
shape of the formula; Ultimate and Melee: nearly none, their formulas read `common.prc` / `PlCo.dat`), and (c) the per-pair
multipliers below.

**Registered.**
- Cross-game grab hold: base 90 frames plus the victim's percent, cap 300, drain 1 per frame, 6 per mash, a mash's stick flick (40).
- Revival headroom under the other game's blast top (20 canonical units).
- Partner placement and sync: Nana-style partners spawn 10 behind their leader, drop out of sync beyond 30 and rejoin within 12.
- SSB64's knockback (flat 18, weight 1.4, cap 2500), hitlag (1/3 per damage, 5 flat, crouch 2/3), hitstun divisor 1.875 and staling table.
- Smash 4's knockback (weight 1.4, flat 18), staling share of knockback (0.3), hitlag (0.3846 per damage, 5 flat, max 30, electric 1.5) and
  tumble knockback (80).
- Brawl's knockback (weight 1.4, flat 18, cap 2500) and freshness bonus (1.05).
- Ultimate's 1v1 damage multiplier (1.2).

**Left as literals** (tables read without a `World`, or integer arithmetic that a parameter would change): SSB64's shield health and
rebound numbers, Sakurai angle constants, hitstun cuts and electric hitlag; Smash 4's and Ultimate's staling tables and Brawl's
`(10 - k)%` step; Melee's percent cap (999). Not worth converting: collision epsilons, table sizes, state-layout constants and unit scales
(1/30 is a fact, claim `units.scale`). The frontend's camera margins and CPU heuristics are presentation and AI, not sim parameters.

Rules that are already per-match fields rather than parameters: the cross-game hitlag rule (`xg_hitlag`), ledge trump rule
(`xg_ledge_trump`), split-match and beat-mode settings, stocks.

## How to add a parameter

1. Add `SM_P(SM_P_X, "group.name", "Group", "Label", default, min, max, SM_PW_LIVE)` to `engine/core/sm_params.def`; the default is the
   literal's exact f32 (`1.4F`, `0.33333334F` for `1.0F / 3.0F`), min <= default <= max. Never rename a shipped name: its hash is the id.
2. In the code, replace the literal with `sm_param_f(SM_P_X, owner, w->tick)`; owner is `SM_PARAM_COMMON`, or
   `sm_param_pair(attacker_game, victim_game)` when both games are known (a single-game match uses `(g, g)`). Keep the evaluation
   order; read it into a local when the expression uses it twice. Pass the `World` down if the function has none; only per-hit,
   per-tick or per-match code, never per-vertex.
3. Build, run the touched game's suite and `cmp` every `.jsonl` against a run from before the change.
4. `SM_PARAM_CENSUS=PATH` on a sim run, then `tools/param_census.py`, shows whether any scenario reads the parameter.

## Per-pair multipliers (as built)

Four registry parameters (`sm_params.def`, group "Cross-game hits", all LIVE, default 1.0) scale a hit **between two different games**;
the owner is `sm_param_pair(attacker's game, victim's game)` (ids: ssb64 1, melee 2, brawl 3, sm4sh 4, ultimate 5, so Melee attacking
Brawl is `0203`, Brawl attacking Melee `0302`). A same-game pair is never scaled: it does not go through the boundary at all, except in
the loopback tests (`MatchRules.xg_loopback`), and `pair_mul` returns 1.0 for it even there.

| Name | Range | Scales | Reaches the victim as |
|---|---|---|---|
| `xg.hit.damage_mul` | 0..10 | `XHit.damage`, the percent added | every game reads `damage` |
| `xg.hit.kb_mul` | 0..10 | the knockback (growth `kbg` and base `bkb`) | every game's formula, see below |
| `xg.hit.hitlag_mul` | 0..5 | hitlag of both fighters | `XHit.hitlag_mul` (victim's freeze), `XHit.hitlag` (LONGER), the attacker's count |
| `xg.hit.shield_damage_mul` | 0..10 | `XHit.shield_damage`, the extra on shields | every game adds it to the damage on its shield |

**Where.** One function, `pair_apply` in `sm_xhit.c`, runs on the attacker -> target XHit inside `describe` (every cross-game hit,
article and pummel is built there; it reads the four parameters once per call) and on a throw's XHit (`throw_hit`). With all four at 1.0
`pair.any` is false and `pair_apply` returns first: no XHit field is touched. `xg_pair_scale` exposes it for tests. A clank's described
hitbox of the *victim* is scaled by the reversed pair, which is harmless: clanks compare `priority`, which is not scaled.

**damage_mul.** Scales `damage` only. `kb_damage` (the `d` of the knockback formula) stays, so damage and knockback are separate knobs.
Two couplings remain, by each game's own rules: the formula takes the percent after the hit (percent + damage), so a larger damage
raises a non-set knockback a little; and the victim's hitlag and the shield's damage both start from the damage dealt, so they grow with
it (use `hitlag_mul` and `shield_damage_mul` on top). A set knockback (wkb != 0) does not move.

**kb_mul.** The XHit's `kbg` and `bkb` are multiplied; `wkb` and `kb_mul` are left alone (so nothing is applied twice: the attacker-side
`XHit.kb_mul` is read only by SSB64 and Smash 4 victims, and is rage's). Each victim's formula is linear in `(kbg, bkb)` with no integer
rounding of either, so scaling both by m scales the base knockback by m, exactly, before the game's own cap:

| Victim | Formula (cross-game hit) |
|---|---|
| SSB64 (`xg_kb`) | `((A(wkb|percent,d,weight) * kbg*0.01) + bkb) * handicap`, `* kb_mul`, then the cap (2500) |
| Melee (`knockback_p`) | `0.01*kbg*(...f(wkb|percent,d,weight)...) + bkb`, then the cap |
| Brawl (`brawl_knockback_set`) | `bkb + (0.01*kbg) * t`, floored at 0, then the cap |
| Smash 4 (`knockback`) | `(t * kbg*0.01 + bkb) * rage * crouch` (no cap) |
| Ultimate (`knockback`) | `(t * kbg*effect_mul + bkb) * rage`, then `reaction_max` |

Every game's cap, a minimum, the Sakurai angle (a function of the resulting knockback in Brawl, Smash 4 and Ultimate), crouch and armour
then act on the scaled value as on any other. m = 0 is no knockback (Ultimate then adds the damage without a reaction).

**hitlag_mul.** Hitlag is an integer number of frames each victim game computes in its own way, and the victim's game also hands the
attacker its count (`XHitResult.hitlag`), so both fighters freeze together. The XHit carries `hitlag_mul *= m` and
`hitlag = round(hitlag * m)`. Each victim game feeds the factor into its own hitlag function (`ssb64_hitlag`, `melee_calc_hitlag`,
`brawl_hitlag`, `hitlag_frames`, `hitstop_frames`); for the attacker's count, Brawl, Smash 4 and Ultimate use the same call, while SSB64
and Melee read the pair's factor alone in `xg_in` (never `XHit.hitlag_mul`, which carries the attacker's own hitbox multiplier).
Rounding: the games scale before their own truncation, so the freeze is `floor(f * m)` in their formula (Brawl 8.5 -> 17 for m = 2), and
both sides use the same factor. `XHit.hitlag` (the count the LONGER rule compares, and SSB64's victim lag) is rounded to the nearest, at
least 1 for a nonzero count; m = 0 gives 0 (the multiplier becomes 1e-6 so that SSB64, which reads 0 as "none", also freezes 0). The
games' own caps (Melee 20 frames, Smash 4 30, ...) apply after scaling, so a large m saturates on a capped game and a pair can then
differ. Shield contacts: Brawl, Smash 4 and Ultimate scale both sides; Melee's and SSB64's attacker shield count is left unscaled.

**shield_damage_mul.** Scales the extra; every victim adds `damage + shield_damage` (SSB64 truncates the extra to a whole number).

**Developer override.** `SM_PARAM_OVERRIDE="name=value,name@PAIR=value,..."` (`sm_param.c`): a registry name, the optional owner as four
hex digits (`@0203`), a bare name for every owner; an exact owner wins over a bare one; the value is clamped into the parameter's
`[min, max]`; unknown names are reported once on stderr. It is read once per process on the first parameter read
(`sm_param_override_set(name, owner, value)` / `sm_param_override_clear()` for tests, owner -1 = every owner). Unset, the cost is one
compare per `sm_param_f`. **Not synced and not for netplay:** peers with different values desync, and a replay needs the same variable.
`xgamesim` prints every cross-game contact's boundary numbers with `XG_XHIT_LOG=1` (stderr; damage, kb_damage, kbg, bkb, wkb, hitlag,
hitlag_mul, shield_damage, the victim's shield).

**Test.** `core_xhit_mul` (`engine/core/tests/xhit_mul.c`): defaults leave an XHit byte-identical; a pair scales each field as above
while the reverse pair and a same-game pair do not; hitlag rounding; exact-owner-over-bare and clamping; clearing.

**Known gaps.** A per-game cap can leave the two sides different at a large multiplier, and there is no overlay UI yet.
