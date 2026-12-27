# Ultimate: the Ice Climbers' specials, audited (wave 31, task 47g)

Audit of 2026-11-05, same method as `specials_audit.md`: each scenario run twice with `tools/ult/ultdiff`, as the suite runs it
(its windows) and with `--open` (windows removed except `--ignore hurtboxes.*`). `items.*` / `events.*` rows of an old trace are
listed where the trace predates the probe's item list. Popo is port 0, Fox port 1, Nana the third trace record (`#! bodies`).
Open differing ticks are the raw tracediff counts with the 218-224 pad row of the shared Nana pad quirk (2 ticks, every scenario) left out.

## Existing scenarios (before this wave -> now)

| scenario | suite compares (before) | open ticks before | open ticks now | what the window hid / verdict |
|---|---|---|---|---|
| sp_popo_art | whole 960 (rope dropped) | 0 (+ rope kind 379) | same | verified: Ice Shot, Squall Hammer (couple), Blizzard x9, Belay on the floor; the rope article is open (ult.popo.rope) |
| sp_popo_ground | to 480, Fox from 403, events and items out | 557 | 0 (whole 960, events/items ignored: the old trace lists none) | the script lacked `#! bodies`: Nana WAS in the game's match (her Ice Shot hit Fox at 403); with the directive the whole run is equal for every fighter |
| sp_popo_s_air | whole, Nana from 653 | 149 | same | Nana's idle wait variant is a random draw of the game (accepted); the air hammer and landing are whole |
| sp_popo_hi_air | whole, Nana from 789, rope out | 13 | same | the same idle draw; Popo whole |
| sp_popo_grab, _grab_u | whole, Nana from 554 | 44 / 48 | same | the idle draw only |
| sp_popo_throw_f | Fox from 454, events 454-470 | 4 | windowed to 2 fields | the probe's di row adds 0.775 to the launch y at 463 and Fox's speed is one tick off at 516: trace/one-step differences |
| sp_popo_throw_u | Fox from 450, events 450-470, jostle, Nana 547 | 37 | windowed to 2 fields | no di row logged for the straight-up launch; hitstun 4e-6 float noise for 34 ticks |
| sp_popo_lw_hold, _move, _nj_dj / _fh / _sh | whole | 2 | 2 | verified (nj: 20 hurtbox ticks pose family) |
| sp_popo_far_utilt, _far_usmash | skipped | - | skipped | Fox's tilt/smash hits Nana as well; recorded specifications |

## New scenarios (nine, one Eden batch)

| scenario | tests | open before fixes | open now | verdict / blockers |
|---|---|---|---|---|
| sp_popo_ice_hit | dash, Ice Shot at close range, second shot; both shots hit Fox | 267 | whole to 447 (448 ticks), 0 differing | verified to 447. Fixed: the rising shot rides its owner (ult.popo.iceshot-ride), Nana's follow in her special (ult.nana.follow-special), Nana's modify-jostle lerp (ult.nana.modify-jostle), the stopped shot's launch side (ult.popo.iceshot-lr). Open from 448: the second shot's staling (ult.popo.blizzard-stale) |
| sp_popo_air_neutral | air Ice Shot with its hop, landing, air Blizzard | 436 | 0 to 404 | verified to 404. Fixed: the hop (ult.popo.air-ice), the shot's rise on the owner's, the fast landing's hop place. Open: Nana's shot is 0.19 high from its second tick; the hitbox sweep of the first MOVE record; the air Blizzards after 405 not yet compared |
| sp_popo_belay_hit | dash, Belay beside Fox, rope, Fox hit | 421 | 0 to 429 (rope and kind 92 dropped) | partial: the floor Belay's brake and start (ult.popo.belay-ground-start) fixed; open from 430: Fox's depth step and Nana's AI when she lands next to him |
| sp_popo_hammer_turn | Squall Hammer, stick reversed, second hammer | 364 | 0 to 529 (Nana from 397 out) | partial: the hammer's end on the floor fixed (ult.popo.belay-ground-start); open: Nana's couple motion is a frame behind from 397 and ends at 430, the second hammer's hitbox leads 0.46 from 530, its end brakes 0.154 a tick (game) |
| sp_popo_hammer_hit | dash into Fox, ground Squall Hammer | 299 | skipped | blocked: the jostle box of the spinning climbers starts 3.4 units too wide (Fox pushed at 343, the game's first push at 348); pose-box family (ult.jostle.pose-box), no rule found |
| sp_popo_hammer_air_hit | jump at Fox, air hammer | 338 | skipped | blocked by ult.nana.jump-ease: Nana's copied jump starts 0.32 high when Popo jumped with a stick held, so her hammer misses Fox (3 hits in the game, 2 in the sim at 379) |
| sp_popo_blizzard_hit | dash, Blizzard held at Fox | 356 | skipped | blocked: the hits and Fox's flinches match to 361; staling of Popo's own Blizzards (ult.popo.blizzard-stale) and the probe lists no Blizzard article in this recording |
| sp_popo_belay_ledge | off the edge, Belay against the facing | 439 | skipped | blocked: the turn-around Belay (ult.popo.belay-turn): facing and the -0.305 stop speed; the common ledge-side recovery |
| sp_popo_hammer_away | air hammer off the stage, air Blizzard | 329 | skipped | blocked by ult.nana.jump-ease; the game makes a third Blizzard at 542 (87.4, 15.3) that the sim does not |

## Per special

| special | ground | air | hit on a fighter | verdict |
|---|---|---|---|---|
| Ice Shot (neutral) | verified (art, ground, ice_hit to 447) | verified to 404 (air_neutral) | verified (ice_hit: launch side, stun, Nana's twin) | partial: second-use staling |
| Squall Hammer (side) | verified (art, ground; end on the floor partly) | verified (s_air) | open (jostle box, hammer_hit) | partial |
| Belay (up) | verified (art, belay_hit to 429) | verified (hi_air) | partly (rope open; Fox hit by the climbers' launch whole to 429) | partial: turn-around Belay, rope article |
| Blizzard (down) | verified (art, lw_hold; place and flight whole) | air open (hammer_away) | flinches match, staling open | partial |
| Nana's AI / partner follow | verified for a dash, jumps, Belay | far AI fitted | Nana hit alongside Popo: skipped (far_utilt / usmash) | partial: jump ease with a stick |
| Partner death / desync | not recorded (the probe's dummy cannot KO a climber in a short script) | | | open |

`data/fighters.toml` keeps `specials = "approximate"` for the Ice Climbers (the orchestrator edits data/): the hit-on-a-fighter and
air cases still have blockers.
