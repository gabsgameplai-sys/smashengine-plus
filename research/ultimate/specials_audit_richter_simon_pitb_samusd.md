# Ultimate: Richter, Simon, Dark Pit and Dark Samus, normals and throws (wave 42, task 58c)

Audit of 2026-11-08 in the style of specials_audit.md, for the four fighters with the least trace coverage. The specials of the four were already
compared (sp_simon_* / sp_richter_* 9 scenarios each, sp_pitb_* 10, sp_samusd_* 16: sections 22, 34d, 38d, 39b, 49b of status_interpreter.md); what no
scenario reached was the NORMALS: jabs, tilts, smashes, the dash attack, the aerials, the grab and the throws. This wave recorded them.

**Recordings.** One Eden batch of 56 scripts under the lock (about 27 minutes): per fighter `sp_<f>_m_jab` (three taps of the jab), `_ftilt`, `_tilt_ud`
(up tilt, then down tilt 60 ticks later), `_fsmash`, `_smash_ud` (up smash, then down smash), `_dashatk`, `_air_nf` (neutral and forward air, two hops),
`_air_b` (back air over Fox), `_air_u` (up air; only Dark Pit and Dark Samus reach a standing Fox), `_air_d`, `_grab_f` (grab, two pummels, forward throw),
`_grab_b`, `_grab_u`, `_grab_d`; plus Dark Pit's `sp_pitb_orbit` and `sp_pitb_orbitfox` (Pit's two Guardian Orbitars scripts with his name). The scripts
were generated and sized in the sim (a dash from tick 380 up to Fox, the move at the standing tick), see "What cost time". A first batch was made
with a walk at stick 0.45 and discarded: the sim, run against a trace of ANOTHER fighter, starts the match on a different tick, and the walk (a
flick for the sim, a held stick for the game) left every fighter 58 units short of Fox.

Method: `tools/ult/ultdiff SCENARIO --open` (the suite's tick windows removed, `--drop-item-kind` and `--ignore hurtboxes.*` kept: Dark Pit's and Dark
Samus's pose-blend family, Simon's entrance props 429 / 92). "Open before -> after" counts the differing ticks of the first and the last run of this wave.
Windows left in tools/suite.sh are named in the last column; each has a divergence entry.

| scenario | open before -> after | suite | what is left |
|---|---|---|---|
| sp_pitb_m_jab | 1 -> 1 (open) | whole | event names at 430 windowed (the four-box line picks hitbox 1 / hurtbox 0, the sim 2 / 1: ult.hit.hurtbox-pick-jab4) |
| sp_pitb_m_ftilt | 1 -> 0 | whole | the victim's landing on the tick its stop ends logs no di event (ult.hit.landing-no-di) |
| sp_pitb_m_tilt_ud | 216 -> 0 | whole | the up tilt's capsule kept its second end under the pull (ult.hit.vec-target-capsule) and creeps in its stop |
| sp_pitb_m_fsmash / _dashatk / _air_nf | 6 / 21 / 1 -> 0 | whole | (the dash attack's 21 and the first-tick hurtbox are the pose-blend family, ignored) |
| sp_pitb_m_smash_ud | 1 -> 1 (open) | whole | one first-record `pos_prev` of a falling box (as hits_gnw_dair) |
| sp_pitb_m_air_b | 125 -> 0 | whole | a check-B fighter box turns its victim (ult.hit.lr-check-b, extended to fighters) |
| sp_pitb_m_air_d | 138 -> 12 | whole | the percent's last bit (attack_mul after the staleness, ult.pitb.attack-mul-order), the landing in the stop (ult.attack.air-land-in-stop); windowed: one `pos_prev` and the landing clip's frame 470 .. 480 (ult.attack.air-land-stop-frame) |
| sp_pitb_m_air_u | 150 -> 36 | whole | the run brake's first step 0.014 under the game's (shared family); vel.stop / vel.sum 410 .. 419 and hitboxes 457 .. 486 windowed |
| sp_pitb_m_grab_b / _d / _f / _u | 32 / 14 / 36 / 21 -> to 465 -> 0 whole (wave 43d) | whole scenario | the first throw hit's knockback is the throw's numbers at the percent plus the throw's damage (ult.pitb.throw-hit, closed); windowed: vel.stop 410 .. 419 (run brake), Fox's first thrown flight places and the ledge catch (ult.pitb.thrown-place) |
| sp_pitb_orbit | 0 | whole | - |
| sp_pitb_orbitfox | 225 -> 225 (open run) | to 575, whole to there | the orbitars' set weight 50 against 30 at 356 .. 416 (as Pit's), the dummy's slide from 576 |
| sp_simon_m_jab / _ftilt / _fsmash / _dashatk | 0 | whole | - (Richter's equal, with one float step in the chain's last hit stun windowed) |
| sp_simon_m_tilt_ud, sp_richter_m_tilt_ud | 160 -> 9 | whole | the press that starts a status does not feed the attack pad flag (ult.input.attack-flag-consumed): the down tilt no longer chains its second hit on a single tap; the dummy's jostle depth 0.1 at 516 .. 524 windowed |
| sp_simon_m_smash_ud, _richter_ | 27 -> 27 | to 672 | the dummy's KO two ticks late (ult.simon.ko-late) |
| sp_simon_m_grab_b / _f / _u (+ Richter) | 26 / 71 / 26 -> 0 | whole | the whip grab holds the victim in the HIGH capture motions (ult.simon.capture-hi) |
| sp_simon_m_grab_d (+ Richter) | 168 -> 10 | whole | the 9-tick catch stop of the down throw (ult.simon.catch-stop, FT_CATCH_STOP); the held fighter's own stand-still and invincibility windowed (ult.simon.catch-stop-victim) |
| sp_simon_m_air_nf / _air_b / _air_d (+ Richter) | 231 / 143 / 155 -> 0 / 0 / 0 (wave 43d) | whole scenario (the down air without vel at its first stop record) | the jump's Trans y rebased into the aerial (ult.simon.air-trans-rebase), the down air's held gravity and control (ult.simon.air-gravity-hold), its bounce (ult.simon.air-lw-bounce, ult.simon.air-lw-first-stop) |
| sp_samusd_m_jab / _ftilt / _tilt_ud / _fsmash / _dashatk / _air_nf / _air_b / _air_u / _air_d | 0 | whole | - (hurtboxes ignored as every sp_samusd_*) |
| sp_samusd_m_grab_b / _d / _f | 52 / 58 / 78 -> 2 | whole | the grapple beam article (item 54) is not made and the victim is 5 units out for one tick at 458 (ult.samusd.grapple-article) |
| sp_samusd_m_grab_u | 30 -> 15 | to 491 | the first throw hit stops the victim too and launches 1.2 percent harder (ult.samusd.uthrow-hit) |
| sp_samusd_m_smash_ud | 30 -> 9 (hit stun fields ignored) | to 496 | hit stun after earlier hits of the multi-hit (ult.samusd.multihit-hitstun) |

## What was found

1. **Pit's and Dark Pit's up tilt is a capsule with a pull** (angle 368). `AttackModule::set_vec_target_pos` overwrote the capsule's second end with
   the pull target, so the box was a stub that missed a standing Fox 10 units away. The target now rides in the cosmetic sound word and the capsule
   stays whole. And a pulling box holds its attacker's motion still in the stop only when it re-hits (Luigi's Cyclone); this one creeps like a hit.
2. **A back air of a fighter turns the victim.** ATTACK_LR_CHECK_B hits of fighters were never traced; the weapon rule of Falco's afterimage (the victim
   faces the attacker's side as the stop ends) is the fighter's too.
3. **Damage order.** `attack_mul` (Dark Pit 0.85) comes after the staleness: 10 x 1.05 x 0.85 x 1.2 is 10.710001, the other order 10.709999. Three damages fix it.
4. **An aerial lands in its own hit stop** when the creeping fall reaches the floor; the status changes on that tick (state 24 with hitlag left).
5. **Simon's and Richter's grab** is DK-like (high capture motions); their down throw has a 9-tick `FT_CATCH_STOP`; their down tilt chained a second hit on
   one tap because the attack pad flag lived 6 ticks from the press that started the tilt. A press that began the status is now used up.
6. **No di event on a landing.** A victim back on the ground when its stop ends goes to LANDING without the probe's di event.

## Not done / open

- Simon's / Richter's aerials (`ult.simon.air-trans-step`): the clip's Trans offset as a first step in the air with no move flag, and the down air's
  held gravity. The three scenarios per fighter are recorded and skipped; `hits_air_simon` (older) is the same gap.
- The run brake's first step (shared): Dark Pit's brake starts 0.014 under the game's because the game's last run step is the clip's next root step
  (1.8140 against our constant 1.8280, then 1.842 at the first brake tick). The run is a control-energy ramp here; the root-step series is not read.
- The first throw hit on a held fighter (Dark Pit's and Dark Samus's up throws, Dark Pit's forward throw): knockback 1.2 .. 1.8 percent off, the victim's stop.
- Dark Samus's grapple beam article and the multi-hit hit stun.
- Proposed specials levels (data/ is not edited): Simon and Richter `approximate` stays (aerials open); Dark Pit moves toward `verified` for the ground and
  tilt/smash set (the throws and the brake are shared gaps); Dark Samus likewise (normals whole; the beam article and the multi-hit hit stun open).

## What cost time, and what to do first next time

1. **Size a scenario in the sim against that fighter's OWN trace.** `ultimatesim --trace` supplies the match start tick: a trace of another fighter
   (Simon's sp_simon_hit for Dark Pit's script) starts the match earlier, a stick change that is a flick for the sim is a held stick for the game, and
   the first 56 recordings stood 58 units short. Use an existing `sp_<f>_hit` trace as the sizing trace, start inputs at 380 and dash (stick -1).
2. **Summaries first.** A one-line-per-scenario `ultdiff --open` loop (the differing fields with first tick and count) classified 56 scenarios in six minutes;
   read the first differing field of each before opening a table.
3. **Find the game's script before the cause.** The cached ACMD text of a fighter (the extraction cache's `ultimate/acmd/<fighter>.acmd`, scripts keyed by the hash40 of
   `game_attack...`) showed Simon's dair kinetics and dtilt flags in one look; `--lua2cpp-trace` showed the pad flag (global key 0x1f) deciding the chain.
