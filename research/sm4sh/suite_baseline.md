# Smash 4 suite baseline (S4-5, 2026-11-14)

`tools/suite.sh -j 3 sm4sh` on `release` (Smash 4 as of wave 51), traces from the main checkout's `build-sim/sm4sh`.

- Compared whole, as before this task: **19 pass, 22 fail, 0 missing, 0 sim errors** (the 19/41 of PORTING §1 was
  not stale for Smash 4; it is a count of unwindowed scenarios).
- Now: **40 pass, 1 fail**. Each failure that has a recorded cause (research/sm4sh/divergences.toml) has a window
  in `tools/suite.sh` (the `sm4sh` arm, one line per scenario naming the divergence): hurtbox capsules on the
  exact ticks that differ, and a few single-tick energies. Nothing else is windowed, so any new difference
  in a windowed scenario fails. Re-measure with `tools/suite.sh -j 3 sm4sh`; a window that no longer
  differs is a stale window and can be deleted.
- The Ultimate suite is 2635 pass / 0 fail on release (not re-run here; no shared code was touched).

All 22 failures were hurtbox-pose or already-documented hit/ledge differences except one.

| scenario | cause class | first differing tick (field) | divergence / status | fix size |
|---|---|---|---|---|
| edges_fox | leg-IK pose | 311 (hurtboxes 5, 6; 0.44) | sm4sh.anim.leg-ik-residual | large (native IK solver unread) |
| movement_fox, platforms_fox | leg-IK pose | 300 (0.41) | sm4sh.anim.leg-ik-residual | large |
| hits_dodge, hits_shield | leg-IK pose | 381 / 371 (hurtbox 6, 0.25) | sm4sh.anim.leg-ik-residual | large |
| edges_mario | pose (Turn -> WalkFast blend) | 317 (hurtboxes 0-9, up to 1.68) | sm4sh.motion.walk-class-blend, sm4sh.anim.mirror-blend | medium (second motion's rate, mirror of the blend source) |
| platforms_jostle_mario | pose (Wait -> WalkSlow start) | 420 (0.43, ticks 420-424) | sm4sh.anim.walk-start-pose (new) | small-medium |
| movement_bayonetta | pose | 333 (hurtboxes 8-10, 0.07) | sm4sh.anim.minor-pose | accepted |
| proj_shine_hit | pose | 328 (hurtbox 4, 0.0115) | sm4sh.anim.minor-pose | accepted |
| proj_laser_clank | hand pose | 371 (hitboxes.1.pos, 0.48) | sm4sh.anim.hand-hitbox | accepted |
| ledge_attack, _getup, _getup_slow, _jump, _regrab, _roll, _rise, _timeout, _trump | pose, shared | 311 (Fox walk fade), 317 (Mario Turn -> Walk, up to 4.4 on hurtbox 4), 421-425, ledge-option ticks 612-635 | sm4sh.anim.leg-ik-residual, sm4sh.anim.mirror-blend, sm4sh.anim.ledge-legs | as edges_* |
| ledge_getup, ledge_getup_slow | one-tick energy | 620 (p0 vel.energy0, y -0.0226) | sm4sh.cliff.climb-corner | small (ground-shape correction at the corner) |
| ledge_rise | one-tick energy | 545 (p0 vel.energy0 y -1.4778 vs -1.6163) | sm4sh.ecb.fixed-shape | medium (core resolver's slanted-wall push) |
| ledge_trump | air jostle | 625 (energy 7 and the placement energy, 625-627) | sm4sh.jostle.air | medium (jostle box height unknown) |
| ledge_drop | wall push | 616 (p0 pos y; state diverges 650: the jumps up the wall), p1 follows from 642 | sm4sh.ecb.fixed-shape | medium (compared to 615) |
| hits_grab | grab link | 406 (p1 vel.energy3 pull-in), 420-455 thrown path up to 10 off, 431-437 invincibility | sm4sh.hit.thrown-constraint | large (link module's constraint) |
| **edges_roll_mario** | **real bug** | **484 (p0 energy0), 626-701 (energy0 then pos)** | open, not windowed | see below |

No scenario failed for a missing trace or a stale expectation.

## The open bug: edges_roll_mario

Two non-pose differences, both on Mario (p0), both in the `edges_roll_mario` script only:

1. Tick 484: the roll that ended against the edge (EscapeF, status 32) hands over to Wait with `vel.energy0` 0 in
   the game; ours still holds -0.0291 for that one tick (the position is pinned at the end either way).
2. Ticks 626-638 (and the position from 635, up to 0.8 off through the last roll): Mario walks right from rest at
   stick 0.6 (WalkMiddle, from tick 610) and lets go at 626. In the game the walk's last energy is the walk target
   0.5827 (stick 0.6 x the walk max: the acceleration's clamp, not a brake) on the Walk -> Wait tick and
   then brakes 0.045 a tick. Ours brakes on the release tick (0.5804 -> 0.5029, a step of about 0.0775) and then
   0.045. The same release in `movement_mario` (tick 340, from the target speed 0.2896) brakes by 0.0767 on the
   release tick in the game too, and ours matches it, so the difference is not the stick latency. It appears when
   the release comes while the speed fraction is still below the target (here 0.58036 of 0.5827, two
   ticks after the class change at 623 from WalkFast to WalkMiddle). Cause not found from the trace alone;
   the walk's exec order against the status change, or the slow-walk class change's second motion
   (sm4sh.motion.walk-class-blend), are the candidates. A Cemu systrace of the Walk exec on tick 625-626
   (`sm4shsim --msc-trace` against the probe's `systrace=`) would name the native calls: it needs a Cemu run, which this
   task does not do.

Fix size: small once the native sequence is known (one ordering rule in `walk_exec` / the Walk -> Wait change).
