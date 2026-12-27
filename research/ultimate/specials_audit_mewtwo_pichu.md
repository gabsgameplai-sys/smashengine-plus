# Specials audit: Mewtwo, Pichu and the Falco leftovers (wave 31f, 47f)

Method as `specials_audit.md`: every scenario of the fighter was run with `ultdiff SCENARIO --open` (the suite's windows dropped) and the first open difference read. "Open diff" is the
number of ticks that differ with no window; "suite" is what `tools/suite.sh` compares (whole = no window). 14 new scenarios were recorded in one Eden batch (headless, 399 s):
`sp_mewtwo_air`, `_confusion_hit`, `_disable_hit`, `_teleport_hit`, `_confusion_reflect`, `_shadowball_shield`, `_shadowball_cancel`, `_teleport_ledge`, `sp_pichu_jolt_shield`, `_skull_ledge`,
`_up_ledge`, `sp_falco_blaster_shield`, `_phantasm_air`, `_firebird_ledge`. Claims: `ult.mewtwo.*` (ball-hold, confusion-catch, confusion-hits, air-jump, teleport-air-start, disable-open).

## Mewtwo (data/fighters.toml: approximate)

| scenario | what | suite | open diff before -> now | what is left (and what a window hides) |
|---|---|---|---|---|
| sp_mewtwo_ground | the four ground specials (Shadow Ball tap, Confusion at nothing, Disable at nothing, Teleport) | whole, items.pos 341-480 windowed | 140 -> 100 | the held ball's place (hold windows hide it): START within 0.01, CHARGE within 0.5 in y (bob phase drifts, ult.mewtwo.ball-hold); the Teleport's ground move equals (ult.mewtwo.teleport) |
| sp_mewtwo_shadowball / _mid / _c1 / _c2 / _c3 | Shadow Ball charged for different times, fired at Fox (hits) | state 0 / 1 items.pos windowed | 153 / 43 / 19 / 63 / 98 -> 106 / 23 / 6 / 38 / 63 | only the held ball's place; the flight, the wavering, the contact and the damage equal (ult.ball.*) |
| sp_mewtwo_confusion_reflect (new) | Confusion held back against Fox's laser, twice | whole | 0 | equal: the reflector box and the reflected laser |
| sp_mewtwo_confusion_hit (new) | Confusion hits Fox | skipped (recorded spec) | 264 -> 264 ticks, but 31 differing fields -> 14 (the position stays off from the release at 364 to the end) | **fixed**: the special catch (MEWTWO_THROWN), the seven THROW_MEWTWO hits (1.449 each), the lift, the release (DAMAGE_FALL at 364) equal 336..363. Open: the victim's pose and the release place (the sim finds no clip for mewtwo_thrown on Fox: x -1.25, y +3.12 at 364), then the landing |
| sp_mewtwo_teleport_hit (new) | same script as the above (the stick made the side special) | skipped | 364 | as above; a true Teleport-through-Fox recording is still wanted (stick must be (0, 1) with Fox in line) |
| sp_mewtwo_disable_hit (new) | Disable (down B) next to Fox | skipped -> **whole 600** | 258 -> 0 | (50g) **fixed**: the bind ball article (waist joint + bind_offset, ult.mewtwo.disable-ball), collision_attr_bind_extra, BIND (102) with its clatter time and FURAFURA_END (ult.mewtwo.disable-bind); equal over 600 ticks (the bound victim's motion-energy bit 342-420 is windowed) |
| sp_mewtwo_air (new) | four air specials after full jumps | skipped -> **to 1006** | 481 -> 333 -> 0 | (50g) the air Disable (start gravity -0.775, the ball listed with its flight, ult.mewtwo.air-disable-start) and the aimed Teleport (no x limit, turns to the aim, ult.mewtwo.teleport-aim) equal; the held ball's place 327-400 windowed; from 1007 the Teleport end's x brake (0.03 four ticks, then 0.016) is open (ult.mewtwo.teleport-end-brake) |
| sp_mewtwo_teleport_ledge (new) | dash off the edge, air jump, Teleport back toward the ledge | skipped | 369 -> 349 | **fixed**: the air jump (kinetic 83, whole jump equal) and the air start of Teleport (type 100, velocities equal 351..364). Open: the aim of SPECIAL_HI_2 from 365 (stop (-6.36, 6.36) in the game, (-2.5, 6.36) here; the game also turns him round) |
| sp_mewtwo_shadowball_shield (new) | charged ball into a raised shield | skipped | 294 | the hold place, then the shield damage on Fox (shield.health 29.63 against 27.96, size 6.495 against 6.214): shield family, settled by 44c / 44d: reported, not retuned |
| sp_mewtwo_shadowball_cancel (new) | charge cancelled by the shield, then charged and fired in the air | skipped | 166 | the hold place; the air shot's charge ratio (damage 16.775 against 11.875 at 504: the game kept the first charge's frames) |

**Verdict Mewtwo (50g): partial, close.** Verified (whole script): Shadow Ball (ground, all charges, hits, wavering), Confusion at nothing and against a laser, ground Teleport, Disable at nothing and on Fox (BIND), air Disable, the aimed air Teleport to its end.
Blockers in order of how much they show in play: (1) [fixed in 50g] Disable; (2) Confusion's release place and the victim's pose; (3) the air Teleport's aim and the
facing it sets; (4) the held ball's place (sub-unit); (5) the air Shadow Ball's charge after a cancel; (6) shield damage of a ball (shield family).

## Pichu (approximate)

| scenario | what | suite | open diff | note |
|---|---|---|---|---|
| sp_pichu_ground / _art | the four ground specials (Thunder with the caster struck) | windowed (hitboxes 648) | 1 / 1 | one hitbox-count tick at the Thunder strike (648) |
| sp_pichu_air | the four in the air | windowed (vel 1097) | 1 | one tick of the Quick Attack's first velocity (1.9023 against 1.7529) |
| sp_pichu_jolt_hit, skull_hit, skull_long, skull_air, skull_shield, up_hit, qa_side, hits_smash_pichu | Jolt, Skull Bash (self damage, shield, air), Quick Attack | whole | 0 | equal |
| sp_pichu_thunder_hit / _air | Thunder from a dash / in the air | windowed (hitboxes 354 / 356) | 1 / 1 | the strike's body box shows one tick early |
| sp_pichu_thunder_near | Thunder with Fox beside, Pichu struck | windowed (kinetic type 365-387) | 23 | a kinetic-type label (53 against 6) and one hitbox tick; positions and speeds equal |
| sp_pichu_skull_ledge (new) | Skull Bash off the edge back to the stage | whole (new) | 0 | equal |
| sp_pichu_up_ledge (new) | Quick Attack to the ledge | whole (new) | 0 | equal |
| sp_pichu_jolt_shield (new) | Jolt into a raised shield | skipped | 72 | Fox's GUARD_ON ends a tick later than the game's (state 27 against 30 at 348; hitlag 9 against 0): shield family |

**Verdict Pichu: verified up to the one-tick windows** (Thunder's strike box, Quick Attack's first velocity), plus the shield-entry timing of the Jolt (shield family, reported).
Self damage of Skull Bash and Thunder (4.2) equals.

## Falco leftovers (`specials_audit.md`: verified up to pos_prev windows)

| scenario | what | suite | open diff | note |
|---|---|---|---|---|
| sp_falco_ground / _air / _blaster / _reflector / _hit / _uphit | the four specials, ground and air, hits | windowed (1-2 ticks of pos_prev) or whole | 1-2 | as `specials_audit.md` (ult.article.spawn-pos-prev) |
| sp_falco_firebird_ledge (new) | Fire Bird toward the ledge from off stage | whole (new) | 0 | equal |
| sp_falco_phantasm_air (new) | the air Blaster shot in a jump toward Fox | windowed (items.pos 363-365, hitbox pos 363-364) | 3 | the shot is placed 0.67 off in x on its first record in the air (spawn place family) |
| sp_falco_blaster_shield (new) | Blaster at a shielding Fox | skipped | 246 | the laser on a shield was the open item of the earlier audit: Fox's shield comes up 2 ticks apart from the game's (state 27 at 352 in the game, still 71 here) so the shield damage follows; shield family, reported |

**Verdict Falco: verified; the laser on a shield is now recorded** (open as a shield-family difference, not Falco's).
