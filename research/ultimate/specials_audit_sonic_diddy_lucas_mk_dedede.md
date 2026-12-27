# Specials audit: Sonic, Diddy Kong, Lucas, Meta Knight, King Dedede (wave 33h, 49h)

Method as `specials_audit_mewtwo_pichu.md`: every scenario of the fighter was run with `ultdiff SCENARIO --open` (the suite's windows dropped) and the first open differences read. "Open diff" is the number
of ticks that differ with no window, before this wave -> after; "suite" is what `tools/suite.sh` compares (whole = no window, windowed = the windows named, skipped = a recorded specification). Hurtboxes
are the pose-blend family and are ignored by the suite for every one of these fighters. Seven scenarios were recorded in one Eden batch (headless, 206 s, plugin unchanged):
`sp_metaknight_tornado_hit`, `_tornado_tap`, `_shuttle_hit`, `_cape_hit`, `_air`, `sp_lucas_thunder_self`, `sp_sonic_charge_short`. Claims: `ult.sonic.spindash-speed`, `-spindash-hit`, `-spincharge`,
`-spindash-edge` (open), `ult.metaknight.rush-carry`, `-shuttle-carry`, `-cape-start`, `-tornado-hop`, `-cape-turn` (open), `-rush-air-launch` (open), `ult.lucas.thunder-self-turn` (open).
The scenario list of the brief was checked move by move; where the brief names a move no scenario covers it is said below.

## Sonic (data/fighters.toml: approximate)

| scenario | what | suite | open diff before -> now | what is left (and what a window hides) |
|---|---|---|---|---|
| sp_sonic_art / sp_sonic_ground | the four ground specials with the spring | whole (_ground is replaced by _art) | 0 | equal over 960 ticks: Homing Attack's rise and dash, Spring Jump and the spring's bounce, the Spin Dash start only as far as it was modelled (none: the art run does not press side B) |
| sp_sonic_homing_hit | a run into the Homing Attack at Fox | whole (kind 209 dropped; 2 ticks windowed) | 401 -> **0** | **fixed (50h)**: the target search (ult.sonic.homing-range), the aimed dash (heading law, over phase, ult.sonic.homing-law), the hit (changes to SPECIAL_N_HIT in the stop's first record) and its kinetic type 103 (ult.sonic.homing-hit-kinetic). The target marker article (kind 209) is not made (the suite drops it) |
| sp_sonic_homing_short / _mid / _past / _jump / _jump2 / _jump3 (new, 50h) | the same from other distances, a run past Fox, three air presses | whole (kind 209 and 92 dropped; the windows named in tools/suite.sh) | open all of it -> 0 with windows | each equal over 540 ticks but the first heading (a degree or less) and the hit's creep frame; _short and _jump / _jump2 also window the run or jump speed carried into the rise and the landing a tick off |
| sp_sonic_homing_stand / _behind / _away (new, 50h) | out of reach: the fail dash | whole / _behind to 443 | 0 / 96 / 0 | equal; _behind's air gravity differs by 0.03 from 444 on a fall off the stage |
| sp_sonic_smash | the run's A, the dash attack | windowed (hitstun 338-420, box z, to 646) | 85 -> 85 | one float step of the hitstun; the rebirth place after the dash attack |
| sp_sonic_spring_hit | Spring Jump into Fox | windowed (items.count 554-559) | 6 -> 6 | the spring is gone six ticks before ours |
| sp_sonic_spindash_tap | Spin Dash (side B toward Fox) tapped | was skipped; **now windowed to 406** | 472 -> 443 (to 406: 0) | **fixed**: kinetic types 105 / 109 / 108 / 111 (`own_sonic`), the dash's set-up (flag HOP, charge speeds, count; `ult_status.c`), the hop's no-jump rule, the landing's motion `special_s_dash_hi`, the slow motion `special_s_dash_lw` and its rate, the box power by speed, the hit's speed cut. Equal 321-406 incl. the hit on Fox at 369. Open: the hop's intangible frames (342-355), a float step of the power, the dash stops at the stage edge in the game (407 on, ult.sonic.spindash-edge) |
| sp_sonic_spindash_air | a jump, side B in the air, lands in the charge | was skipped; **now windowed to 397** | 462 -> 435 (to 397: 0) | the same moves from an air charge (type 107 -> 105 on landing, the jump count kept through the landing); the slow motion's switch from 398 |
| sp_sonic_homing_air | air Homing-Attack script that is a Spin Dash in the recording | was skipped; **now windowed to 397** | 462 -> 433 | as the above |
| sp_sonic_air | four jumps, a special each | was skipped; **now windowed to 611** | 706 -> 662 | Spring Jump / Spin Dash / Homing Attack in the air equal to 611; the later part (slow motion, 166 mask on the air dash) open |
| sp_sonic_spindash_hit | a run at Fox, Spin Dash charged 20 | skipped (recorded specification) | 475 -> 460 | the dash-in meeting Fox: the pair's jostle from 325 (0.89 push in the game, none here); the shared jostle gap. The rest of the script runs off the stage and is chaotic |
| sp_sonic_charge_hit | Spin Charge held 40 | was skipped; **now windowed** (rate 312-336) | 488 -> 24 | **fixed**: the charge's rotation speed (25 braking 0.8 a tick) ends it into SPECIAL_LW_END at 336. The spin's motion rate is one tick late |
| sp_sonic_charge_short (new) | Spin Charge held 12 ticks, released; then held 90 | windowed to 336 | 588 -> 563 (to 336: 0) | **fixed**: the release into a floor dash at 2.9946, its motion 0x1cb5359b43, boxes by param_special_lw; open: the speed cut of the first hit (game cuts 0.59 more), presses that raise the rotation speed, other charge levels |

**Verdict Sonic: partial, 50h moved the Homing Attack with a target from blocker 1 to fitted.** Verified (whole script or to a named tick): Spring Jump, Homing Attack from a run to the dash without a target, dash attack, the Spin Dash on the floor from the tap to the first
box on Fox, from an air charge, Spin Charge's hold and release. Blockers in order of how much they show in play: (1) the Homing Attack with a target in reach (aim and article); (2) the Spin Dash off a
stage's edge and after a hit (the dash stops at the edge in the game; the charge-dependent count is a fit); (3) the Spin Charge presses and levels; (4) the pair's jostle on a dash-in.

## Diddy Kong (approximate; the banana scenarios sp_diddy_banana_* are in the suite and were not touched)

| scenario | what | suite | open diff | note |
|---|---|---|---|---|
| sp_diddy_ground / _art | the four ground specials, peanut | windowed (to 768; peanut spawn pos_prev 356) | 1 / 2 | one spawn-place tick; the hit event shown without the damage fields in _ground (the probe of that recording did not name the peanut) |
| sp_diddy_away | side special away from Fox | windowed (to 551) | 158 | the jostle of the pair from 552 |
| sp_diddy_air | four air specials | windowed | 1 | peanut spawn pos_prev |
| sp_diddy_n_air / n_charge / n_hit | Popgun in the air, charged, point blank | windowed (hits second hit 391; pos_prev; vel.stop 703) | 1 / 287 / 309 | the second hit of a point-blank peanut (power 1.0, ult.diddy.peanut-rehit); a one-tick step at 703 |
| sp_diddy_hi_full | Rocketbarrel Boost full flight | whole | 0 | equal |
| sp_diddy_hi_hit | Rocketbarrel at Fox | windowed to 420 | 496 | the jostle of the pair at the jump squat; Diddy's velocity from 421 (-3.13, 2.50 against -3.47, 1.99): the hit on Fox changes the flight in the game; **open, not looked at** |
| sp_diddy_lw_hit / lw_trip | Banana Peel placed, tripped | whole | 0 / 0 | equal |
| sp_diddy_s_hit / s_kick | Monkey Flip catch, cling and kick | windowed (to 401 / 580) | 398 / 319 | the cling's damage and the kick: the special catch family (sibling 40d works on Diddy's flip: not touched) |
| sp_diddy_airhit | air special at Fox | windowed (to 408) | 591 | the air Rocketbarrel / flip hit from 409 (percent 1.26 not made in the sim) |

**Verdict Diddy: partial, not touched this wave.** Peanut Popgun (charge, shot, point blank, air), Banana Peel and the full Rocketbarrel flight equal; the Monkey Flip's hit/cling/kick and the Rocketbarrel's hit
on a fighter are the open ones (the first belongs to the special-catch family).

## Lucas (approximate)

| scenario | what | suite | open diff | note |
|---|---|---|---|---|
| sp_lucas_ground | four ground specials | whole (items ignored: the recording lists none) | 0 | equal |
| sp_lucas_art / _away | with the articles listed | windowed (pos_prev 501, pillar boxes 785-789) | 5 / 55 | PK Fire's spawn sweep; the pillar's top boxes in the last ticks |
| sp_lucas_hit | PK Fire into Fox, PK Freeze | windowed (pos_prev 343, anim_rate 351-356) | 7 | the second hit's damage motion rate |
| sp_lucas_uphit | PK Thunder at Fox, twice | windowed (boxes 347-350) | 8 | the bolt's head boxes |
| sp_lucas_air | four air specials | windowed (ground flag 1006, head boxes) | 5 | the air PK Thunder's head |
| sp_lucas_magnet / _magnet_heal | PSI Magnet absorbing Fox's laser / healing | whole | 0 / 0 | equal |
| sp_lucas_thunder_self (new) | PK Thunder steered into Lucas, twice | windowed to 360 | 42 | the bolt's x speed has the other sign from 361 as it turns toward the head (ult.lucas.thunder-self-turn, open): **PK Thunder 2 (the self-hit, the vault) is not modelled** |

**Verdict Lucas: verified to the windows** for PK Freeze, PK Fire, PK Thunder (away from him) and PSI Magnet (absorb and heal). PK Thunder 2, the body-hit launch with the bolt, is the missing move. The brief's
"PK Rockin" has no scenario and no such special in the status list; the three PK moves are the ones in the files.

## Meta Knight (approximate; two scenarios before this wave)

| scenario | what | suite | open diff before -> now | what is left |
|---|---|---|---|---|
| sp_metaknight_ground | four ground specials standing | whole (rush end hit 506 windowed) | 1 -> 1 | the rush's end hit and hop (ult.metaknight.rush-hit-end) |
| sp_metaknight_rush2 | Drill Rush twice | windowed (to 1193) | 127 -> 127 | the second rush's late facing flip and hit pick |
| sp_metaknight_tornado_hit (new) | a dash at Fox, side special (the stick toward him makes Drill Rush, not the tornado: the script's B had the stick left) | windowed to 401 | 519 -> 201 (to 401: 0) | **fixed**: the Drill Rush out of a run (stop energy at the carried speed x 0.5, the motion from rest). The end hit/hop at 402 is the known gap |
| sp_metaknight_tornado_tap (new) | the Mach Tornado tapped four times, held | whole | 425 -> 0 | **fixed**: the button hop (ult.metaknight.tornado-hop): equal over 700 ticks |
| sp_metaknight_shuttle_hit (new) | a dash, Shuttle Loop at Fox | whole but prev_state and the jostle at 440 | 615 -> 10 | **fixed**: the motion energy starts from rest out of a run. The pair's jostle at 440 (0.4 against 0.606) is the shared gap |
| sp_metaknight_cape_hit (new) | a dash, Dimensional Cape next to Fox | windowed to 420 | 615 -> 491 (to 420: 0) | **fixed**: the cape's start, the control energy and the end's brake (ult.metaknight.cape-start). Open: the facing the game turns at 409 and the follow after it (ult.metaknight.cape-turn) |
| sp_metaknight_air (new) | four jumps: tornado, Drill Rush at Fox, cape, Shuttle Loop | windowed to 606 | 934 -> 133 (to 606: 0) | **fixed**: the Drill Rush's air start (gravity up 1.0, the stop energy), its rush from rest, the air cape start. Open: the air rush's hit launches Fox 1.33 times as far (614), then the cape and Shuttle Loop in the air (never compared past 606) |

**Verdict Meta Knight: partial, much better.** Verified: Mach Tornado (taps, hops, hold), Drill Rush on the floor and in the air to the hit, Shuttle Loop from a run, Dimensional Cape start to end on the
floor. Blockers: (1) the air Drill Rush's launch (1.33x) and everything after it in the air script (the air cape, the air Shuttle Loop were not compared); (2) the cape's turn; (3) the rush's end hit/hop (old);
(4) the tornado's hit on a fighter (the Mach Tornado's multi-hit was not recorded against Fox this wave: the tornado_hit script made a Drill Rush by mistake of the stick).

## King Dedede (approximate; scenarios from earlier waves, not touched)

| scenario | what | suite | open diff | note |
|---|---|---|---|---|
| sp_dedede_ground | the four ground specials | windowed (state-0 Gordo place, hitbox/hurtbox names, y of the Gordo's catch 762) | 28 | the Gordo in the hand is 0.39 / 0.95 off the game's place (items state 0 ignored) |
| sp_dedede_gordo / _tap / _angle | Gordo Throw (hold, tap, angled) | windowed (state-0 items) | 54 / 54 / 478 | the same hand place; _angle has the second Gordo's bounce and Fox's later animation windowed |
| sp_dedede_air | the four air specials | windowed (items 689-692) | 32 | the air Gordo's landing |
| sp_dedede_airhit / inhale_air / inhale_miss | air hit, air Inhale, Inhale at nothing | whole | 0 | equal |
| sp_dedede_inhale_hit / _spit | Inhale pulling Fox in and spitting him | windowed to 418 | 381 / 481 | Fox's place while swallowed (-32.28 against -32.97 from 419) and his intangible body; **the swallow is open** (the special-catch family, sibling 40d) |
| sp_dedede_hi_hit / hi_air | Super Dedede Jump at / over Fox | windowed (energy mask 385-401, to 480) | 354 / 319 | the landing's wave hit on Fox (ult.dedede.jump-landing-hit): 6.3% damage missing in hi_air; the jump's stop energy shows in a different energy |
| sp_dedede_lw_charge / lw_hit | Jet Hammer charged / hit | windowed (hitstun 531-562; a DI record 427) | 32 / 1 | one float step of the hitstun; the DI record the game does not log |

**Verdict Dedede: partial, not touched this wave.** Verified: Gordo Throw (all three), the air Inhale and an Inhale at nothing, Jet Hammer. Open: the swallow (Inhale on a fighter and the spit), the Super Dedede Jump's
landing hit and its energy mask. The brief's "Waddle Dee Toss" is not a move of Ultimate's Dedede (the side special is the Gordo Throw): no scenario needed.

## Shared blockers met (reported, not retuned)

The pair's jostle (sp_sonic_spindash_hit 325, sp_metaknight_shuttle_hit 440, sp_metaknight_cape_hit 393, sp_diddy_away 552, sp_diddy_hi_hit 404); the hit-stop box places (the box is where the hit stop
put it one tick earlier in the game, sp_sonic_spindash_tap 376); pose blend of the hurtboxes; the special-catch family (Diddy's flip, Dedede's swallow).
