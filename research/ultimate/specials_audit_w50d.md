# Ultimate: wave 50d (leftovers of 48f: Snake's grabs, Link's down air, Sora's aerials, the flinch re-pick)

Scenarios of wave 48f, compared against the Switch recordings of that wave (no new recordings in this wave). "Open" = compared with the suite's windows removed
(`tools/ult/ultdiff SCENARIO --open`).

| Item | Scenario | Before (open ticks differing) | After |
|---|---|---|---|
| Snake's grab: his own clips, the victim lifted off the floor (claim ult.snake.capture-clip) | sp_snake_nrm_grab_b / _d / _f / _u | windowed to 478 (61 / 127 / 61 / 223 differing from 479) | 1 / 1 / 1 / 163 open (one finish-camera event tick, one float step; the up throw's percent step) -> field windows |
| Snake's down throw is LAY_DOWN (claim ult.snake.throw-lay) | sp_snake_nrm_grab_d | 127 | 0 open |
| Link's down air: gravity zeroed at the hit, the bound's 1.33, the next box after the blank time (claim ult.link.dair-hit-speed) | sp_link_nrm_dair | to 483 (122) | 0 open (606 ticks) |
| Sora's down air: the 1.2 shows at once, the -3.2 is held (claim ult.trail.dair-speed) | sp_trail_nrm_dair | to 456 (372) | 0 open (829 ticks) |
| Sora's neutral / forward air: the hit hop and the 0.85 damage (claims ult.trail.air-hit-hop, ult.trail.air-nf-damage) | sp_trail_nrm_nair_fair | to 470 (254) | 5 jostle records (ult.w50d.trail-jostle) |
| The air flinch's re-pick (claim ult.hit.damage-motion-redraw, in place) | sp_link_nrm_usmash_dsmash | to 498 (413) | 33 open (a landing display tick, a hitstun float step), field windows |
| Wolf's down smash: wall_damage for a victim blown flat from behind (claim ult.w50d.wall-damage) | sp_wolf_nrm_usmash_dsmash | to 898 (306) | 0 open (1459 ticks) |
| Sora's up tilt string: weak multi-hit box phase (ult.w50d.trail-weak-phase) | sp_trail_nrm_utilt_dtilt_jab | to 467 (409 from 468) | to 474 (the second hit's flinch pick equals now; 409 from 475) |
| Sheik: early hits (ult.w48f.early-hit), smash chain (ult.w48f.smash-chain) | sp_sheik_nrm_nair, _uair_dair, _usmash_dsmash | windowed | unchanged: the stand-off is the hurtbox pose family; the chain's state 49 / 50 start was not read |
| KO a record early (ult.w48f.ko-hip) | sp_trail_nrm_dashatk | field windows | unchanged (pose family) |

Windows left and what they hide: Snake's four grabs hide the finish-camera dry-run event of the throw's tick and Fox's percent a float step under; the nair / fair arm hides
`vel.jostle` 548 .. 552; the Link up / down smash arm hides one `damage_no_stop` record and a hitstun float step; the Sora up tilt arm hides everything from 475.
