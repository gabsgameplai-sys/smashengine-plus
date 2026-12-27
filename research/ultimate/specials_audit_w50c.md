# Article leftovers audit: Link's sword beam, Fox's down-throw gun, Snake's Trench Mortar (wave 50, task 66c)

Three articles that earlier waves windowed out of the comparison, now modelled from the lifted statuses, the extracted scripts and the existing recordings; the fourth item of the wave (the
first record's hitbox `pos_prev` of every spawned weapon, `ult.article.spawn-pos-prev`) was searched with one new recording and stays open.

| Item | Scenario | Window before | Differing ticks before -> now | What stays |
|---|---|---|---|---|
| Link's forward smash sword beam (`ult.w48f.link-swordbeam`) | sp_link_nrm_fsmash | to 481 (100 differing ticks from 482) | 100 -> **0** (no window) | charged beam (min .. max life / speed / power / scale at charge 0 only), the FLY loop's stage touch |
| no beam while a Remote Bomb is in his hands | sp_link_bomb_hold | none (it started to fail with the beam; fixed in the same change) | 34 -> 0 | one trace |
| Fox's down throw gun (`ult.w48f.fox-dthrow-gun`) | sp_fox_nrm_grab_d | to 596 (120 differing ticks from 597) | 120 -> **0 inside the windows below** | the third bullet's hit shares record 604 with the throw's release (events at 604, float steps of the percent and hitstun: `ult.w50c.fox-dthrow-log`) |
| Snake's Trench Mortar and shell (`ult.snake.usmash-mortar`) | sp_snake_smash | to 483 | 72 hidden -> **0** (only the hitstun float step window stays) | charged smash's shell speed (speed_max) |
| | sp_snake_nrm_usmash_dsmash_ftilt | to 436 (770 differing ticks from 437) | 770 -> **0 inside the windows below** | what the old window hid after the mortar: a speed record at 605 (`ult.w50c.snake-offstage-step`), the reaction motion variant at 854 (`ult.w48f.rehit-motion`), the KO a few records early at 907 (`ult.w48f.ko-hip`), Snake's respawn place at 1088 (`ult.w50c.snake-respawn-place`) |
| first-record hitbox `pos_prev` of spawned weapons (`ult.article.spawn-pos-prev`, 30 suite lines) | sp_falco_ground and 29 others | `items.*.hitboxes.*.pos_prev` windows | unchanged | searched again, not found (see the divergence entry): one Eden recording of Falco's laser with the game's joint buffers at 346 .. 349 shows no joint at the point; the point is fixed over those records |

Recordings: none new for the three articles (all three had traces from wave 48f / 17b); one Falco recording (`--rdump` of the three joint buffers, 12 dumps, 21 s under the lock) for the `pos_prev`
search, not kept in the repo.

Specials level proposed (data/ is not edited): none moves from this wave alone. Link, Fox and Snake keep their levels; the three open items of the 48f audit (sword beam, dthrow gun, mortar) are closed.
