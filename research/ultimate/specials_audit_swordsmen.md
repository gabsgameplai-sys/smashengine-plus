# Specials audit: Marth, Lucina, Roy, Chrom (wave 31, task 47d)

Method: `tools/ult/ultdiff <scenario> --open` on every `sp_<fighter>_*` scenario (the suite's windows removed), run
2026-11-05 on the interpreted default (ULT_LUA unset). "whole" = zero differing ticks with no window. "windowed" =
the suite keeps a window; the column says what it hides. Specials: neutral Shield Breaker / Flare Blade (tap, held),
side Dancing Blade (Double-Edge Dance; up/down variants), up Dolphin Slash (Chrom: Soaring Slash), down Counter.
Recordings added in this wave (shield, back, ledge, Chrom's missing set) are in the last section.

## Marth

| Scenario | Covers | Open result | Window hides |
|---|---|---|---|
| sp_marth_ground | all four on the ground | whole | - |
| sp_marth_air | all four in the air | 1 tick (784..795 window) | the air Counter's landing record shows the carried y speed once (ult.chrom.counter-land-y): vel.motion/sum, one record |
| sp_marth_neutral, _neutral_charge | Shield Breaker tap / held, hit on Fox | whole, bar events.hurtbox | the hurtbox index Fox's hit names (pose blend family) |
| sp_marth_hit | Dancing Blade hits | whole | - |
| sp_marth_dance_up / _dn | Dancing Blade up / down variants on Fox | up: 4 ticks; dn whole | Fox's flinch motion hash at 350..353 (a draw of the game's, as sp_mario_up) |
| sp_marth_uphit, _uphit2 | Dolphin Slash miss / hit | uphit whole; uphit2 13 ticks | hitbox z 0.1 deeper in the game's rise (jostle depth family) |
| sp_marth_airuphit | air Dolphin Slash on Fox | whole | - |
| sp_marth_counter, _counter_early, _ctr_ftilt, _ctr_fsmash | Counter absorbing a hit | whole | - |

Verdict: verified except the pose-blend / draw windows above (no missing or mistimed move).

## Lucina

| Scenario | Covers | Open result | Window hides |
|---|---|---|---|
| sp_lucina_ground, _neutral, _neutral_charge, _hit, _uphit, _airuphit, _dance_dn, _counter, _counter_early | as Marth | whole | - |
| sp_lucina_air | air set | 1 tick (784..795 window) | as sp_marth_air |
| sp_lucina_dance_up | up variants | 4 ticks | flinch motion draw 350..353 |
| sp_lucina_uphit2 | Dolphin Slash hit | 13 ticks | hitbox z 0.1 (jostle depth) |
| sp_lucina_ctr_ftilt | Counter absorbing an ftilt | 213 ticks; compared to tick 486 | Fox's KO tick (487 game, 488 sim): the KO check's pose |

Verdict: verified except the windows above.

## Roy

| Scenario | Covers | Open result | Window hides |
|---|---|---|---|
| sp_roy_ground, _hit, _dance_up, _airuphit, _counter, _counter_early | as Marth | whole | - |
| sp_roy_air | air set | 1 tick | air Counter landing y speed, one record |
| sp_roy_neutral, _neutral_charge | Flare Blade tap / held | 353 / 205 ticks | Fox's place from the hit on: Roy's jostle box in the status 483 pose blend reaches 16.5 behind him in the game, 12.76 in ours (damage_no_stop 0.667 vs 0.293); player 1 ignored from the hit (ult.roy.jostle-box-blend). Hides everything after the hit on Fox (knock back, KO) |
| sp_roy_dance_dn | down variants | 200 ticks | same jostle push on a landing Fox at 393; player 1 ignored from 393 |
| sp_roy_ctr_fsmash | Counter absorbing an fsmash | 206 ticks | same jostle push, player 1 ignored from 358 |
| sp_roy_uphit | Dolphin Slash | 40 ticks | flinch draw; hitstun last digit |

Verdict: partial. Roy's Flare Blade and the counter hits share one blocker, the pose blend of the jostle box (a listed
accepted-difference family), so Fox's place after those hits is not compared.

## Chrom

| Scenario | Covers | Open result | Window hides |
|---|---|---|---|
| sp_chrom_ground | four on the ground | 1 tick (hitbox bkb/kbg/wkb at 815) | the Soaring Slash's first hitbox record one tick late |
| sp_chrom_air | air set | 2 ticks | same at 1041, plus the air Counter landing y speed at 784 |
| sp_chrom_hit, _counter, _ctr_jab | Fox hit / Counter | whole | - |
| sp_chrom_uphit | Soaring Slash multi-hit on Fox | 302 ticks; compared to 398 | the final hit: the game reports hitbox 0 (angle 70, DAMAGE_FLY 73, anim rate 0.5), the sim hitbox 1 (angle 270, DAMAGE_FLY_METEOR 75); knock back and launch equal. Hides about 300 ticks after the last hit |

Verdict: partial (final-hit status of Soaring Slash on an airborne Fox).

## Recorded in this wave (Eden, 17 scripts, one batch)

New scenarios (traces in build-sim/ultimate): `sp_<f>_shield` (a dash at a shielding Fox, then Shield Breaker / Flare Blade tap, Dancing Blade, Dolphin Slash),
`sp_<f>_back` (Dancing Blade and Dolphin Slash with the stick away, then an air Dolphin Slash away), `sp_<f>_ledge` (off the edge, jump back, up B below
the ledge) for all four, and Chrom's missing `neutral`, `neutral_charge`, `dance_up`, `dance_dn`, `counter_early`. Open results, before / after the fix
(differing ticks, windows removed):

| Scenario | Before | After (open) | What is left |
|---|---|---|---|
| sp_marth_back, sp_lucina_back | 254 / 254 | 0 / 0 | - |
| sp_marth_ledge, sp_lucina_ledge | 262 / 262 | 0 / 0 | - |
| sp_roy_ledge | 0 | 0 | - |
| sp_roy_back | 249 | 93 (from 667) | Dolphin Slash out of the ledge jump (divergence ult.sword.ledge-jump-special), compared to 666 |
| sp_marth_shield, sp_lucina_shield | 0 | 0 | - |
| sp_roy_shield, sp_chrom_shield | 334 | open from 354 | Flare Blade on a shield: the jostle depth (Fox and Roy 0.4 apart in z in ours), and from 489 the first Dancing Blade hit on the shield (hit stop 4 against 1 or 2, a 4.7 push-back); compared to 488 |
| sp_chrom_neutral, _neutral_charge, _dance_dn | 353 / 205 / 194 | same open | Roy's jostle-box pose blend (ult.roy.jostle-box-blend); player 1 ignored from the hit |
| sp_chrom_dance_up, sp_chrom_counter_early | 1 / 0 | 1 / 0 | the multi-hit's hurtbox index |
| sp_chrom_back, sp_chrom_ledge | 2 / 1 | 2 / 1 | the Soaring Slash's first hitbox record (bkb / kbg / wkb one tick, as sp_chrom_ground 815) |

Fixed: the angled Dolphin Slash (claim ult.marth.hi-angle): the rise turns by the stick (Marth / Lucina 20 degrees, Roy 40 with the y step times 1.08). Before it
every up special with the stick held sideways rose straight up in the sim: a play-visible error that no earlier scenario showed (all used the stick straight up).

Updated verdicts: Marth and Lucina verified (including stick-angled slashes, ledge and shield); Roy partial (Flare Blade's jostle blend, the shield rows, the ledge-jump special);
Chrom partial (the same Flare Blade family, the Soaring Slash final hit's status).
Not covered by any recording: Counter against a projectile or an item, a charged-Shield-Breaker cancel by shield or jump, the Dancing Blade's third and fourth hits in the air, Lucina and Chrom's air variants of the back/ledge set.

## Wave 40b (status_interpreter.md 56b): the hurtbox name of the sword capsules

The jab string's and the dancing blades' hurtbox name equals the game's (the weak-pair flag is measured along the capsule): `sp_marth_neutral` (+ `_charge`), `sp_lucina_neutral` (+ `_charge`), `sp_marth_dance_up`, `sp_lucina_dance_up`, `sp_chrom_dance_up` pass with no `events.*.hurtbox` window. Still windowed: `sp_roy_dance_dn` and `sp_chrom_dance_dn` (the dance down's hurtbox at 413), `sp_marth_counter`'s window was never needed. Roy's Flare Blade and Ike's Counter strike slide the victim to an edge the box does not reach (divergence ult.counter.jostle-box-pose: the two model joints of the knock back's edge, claim ult.hit.knock-back).
