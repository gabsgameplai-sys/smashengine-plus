# Ultimate: Min Min, Shulk and Bayonetta, which specials really compare (wave 32, task 48h)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of the three fighters was run with `tools/ult/ultdiff SCENARIO --open`
(the suite's windows removed). *open before* is the differing-tick count of that run on the unchanged sim (22 + 7 scenarios), *open after* the same run on
this wave's sim. 18 scenarios were recorded in one Eden batch of 2026-11-05 (11:44 .. 12:03, 506 s, under the lock; the recordings are in the main
checkout's build-sim). "Hurtboxes out" = `--ignore 'hurtboxes.*'`, which every `sp_*` scenario of these fighters carries (pose-blend family: a hurtbox pose
a few hundredths off, `pos_prev` of a spawn record, a probe's unset field, one float step).

Verdicts: **whole** = fighter, article and hit equal the game over the whole scenario up to the pose family; **windowed** = equal up to a named tick, the window
says what it hides; **spec** = a recorded specification (skipped by the suite), the first open difference is named.

## Min Min (tantan, `approximate`, was `broken`)

Her normal attacks, neutral, side and smashes all go through `ATTACK_WAIT` (481), whose partial arm motions (MPS_UPPER_BODY_L / _R) carry the game scripts that
raise `FLAG_ATTACK_COMBO_ENABLE` and, for a hold or a long arm, make the arm article (tantan_spiralleft / _right 534 / 535 and tantan_punch1 / 2 / 3 536 .. 538).
Fixed this wave: the arm partials run their game and sound scripts on threads of their own (ult.tantan.arm-partial), the attack pre's interrupt skips the common
status (ult.tantan.attack-interrupt), the individual transition forbid (ult.tantan.forbid-indivi), the default right arm (ult.tantan.punch-kind-default).
Not done: **the arm articles** (see "Left open"): every scenario with a hold, a long arm, a side special or a smash stops at its first arm article.

| move (scenario) | open before -> after | verdict, what the window hides |
|---|---|---|
| neutral B tap: the kick, `ATTACK_COMBO` 497 (sp_tantan_hit) | 471 -> **0 of 800** | **whole** (both presses; the combo is two records after the press) |
| down B twice (sp_tantan_downhit) | 0 -> 0 of 800 | whole (since 40b) |
| up B Spring Jump (sp_tantan_uphit) | 0 -> 0 of 700 | whole (since 40b; the spring arm's models are dropped by the suite) |
| side B right arm: the fist, the ring, the end, then the second press with the stick away (sp_tantan_side) | 473 -> **391 open** (windowed: 0 of 519) | **windowed to 518** (wave 34b): the fighters, the Fox hit on the made record (12.6, stop 10), the rope / fist / ring kinds, states, hit lists and boxes equal; the articles' places and vels are fitted (claims ult.tantan.arm-reach, -ring-flight) and ignored; from 519 the behind arm's end motion differs |
| forward / down / up smash, aerials (sp_tantan_smash) | 933 -> first 342 | windowed to 341: the left arm's fist (punch1) is not fitted; the game's fist waits in the smash hold |
| four ground specials (sp_tantan_ground / _art) | 617 -> first 481 / 501 | windowed to 495 / 500: the side special's pair, then the behind variant hits Fox in the sim (the game's flies away from him) |
| four air specials, forward air (sp_tantan_air) | 209 -> first 572 | windowed to 571: the forward air, the air side special's pair (reach table of the air regime); the end differs (the game's state 487) |
| arm swap by shield (sp_tantan_swap) | 577 -> first 584 | windowed to 583: the swap, the pair; the second arm's reach misses Fox |
| neutral B held (sp_tantan_charge) | 466 -> 466 open (equal to 333) | the hold branch now comes at 334 as in the game (the arm partial advanced on the record of its add, claim ult.tantan.arm-partial-first-step); the fist is made but its script / damage (5, kbg 95) and reach are not the hold's: runs to 333 |
| jab, forward / down / up tilt, grab (sp_tantan_jab, _tilt, _grab; new) | 369 / 473 / 450 -> same | spec: the jab and the tilt enter `ATTACK_WAIT` from a run brake at once in the game (a record after the press; the sim keeps the brake until its fourth frame, ult.run-brake first step, shared) and make the arm article; the grab's arm (534) is an article too |

## Shulk (`approximate`)

| move (scenario) | open before -> after | verdict, what the window hides |
|---|---|---|
| neutral B Monado Arts menu, Jump art (sp_shulk_art, _ground) | 2 -> 2 | whole but the Back Slash boxes of 512 / 513 (one record, the script clock, ult.acmd.rate-late) |
| the other four arts by the stick (sp_shulk_artu / artr / artd / artl / artur; new) | - | spec. The menu is equal to 371; the game then jumps out of the menu with the stick held up (state 11, kinetic 53) where the sim runs `SPECIAL_N_ACTION`; Speed (stick left) differs by a hair in the dash (-1.0965 against -1.1080); Shield and Buster/Smash effects (damage taken / dealt) show at 468 .. 470 (a `damage_no_stop` of -0.69 against -0.05); only Jump is verified (claim ult.shulk.jump-art-time) |
| side B Back Slash, ground (sp_shulk_ground / _art) | 2 -> 2 | whole but boxes 512 / 513 |
| Back Slash through Fox (sp_shulk_back_hit) | 10 -> 10 | windowed: the jostle box of an air pose (ult.jostle.pose-box, open) 343 .. 350, boxes 366 / 367; the hit and the launch equal |
| up B Air Slash, ground (sp_shulk_ground) | 2 -> 2 | whole |
| Air Slash in the air (sp_shulk_air) | 52 -> 52 | windowed to 556 (and boxes 359 / 360): from 557 the rise starts with a one-record speed of 3.53 against the sim's 1.795 (the game's step covers two clip frames), the whole climb 1.7 off in x |
| Air Slash out of a dash into Fox (sp_shulk_air_slash_hit) | 4 -> 4 | windowed to 334: the hand port's template leaves the floor a record late (ult.shulk.vault-open) |
| down B Vision, plain (sp_shulk_vision) | 0 -> 0 of 800 | whole |
| Vision hit by a jab before the shield (sp_shulk_vision_hit_a) | 5 -> 5 | whole but 5 records of jostle (362 .. 366) |
| **Vision counters a jab (sp_shulk_vision_hit_b / _c)** | 447 / 441 -> **106 / 105 open, 0 of 800 windowed** | **whole with windows** (was windowed to 352 / 358): the absorb, 486 -> 487 -> 488, the strike at 397 (12.6) and Fox's stop equal; the windows hide Fox's jab frame after the stop (1.25 against 2), the jostle push of the overlap and the strike's hurtbox name (ult.hit.hurtbox-pick) |
| forward / down / up smash, forward / down air (sp_shulk_smash; new) | - | **whole** (1260 ticks; the first hit names box 1 / hurtbox 1, ours 0 / 0) |

## Bayonetta (`approximate`)

| move (scenario) | open before -> after | verdict, what the window hides |
|---|---|---|
| neutral B Bullet Arts, ground (sp_bayonetta_art, _ground) | 4 / 0 -> 4 / 0 | whole; the 4 are the bullets' `pos_prev` on their spawn records (ult.article.spawn-pos-prev) |
| Bullet Arts held 70 ticks, then taps (sp_bayonetta_hold; new) | - -> 585 | spec. **Fixed:** a shot made by `SPECIAL_N_FIRE` (485) is the charge bullet (move_charge_bullet: size 2.0, damage 2.7, angle 45, kbg 190, bkb 15, claim ult.bayonetta.charge-bullet). Open: the charge bullet hits Fox at 417 / 432 and goes with the hit (the sphere's swept test misses by 0.2 in the sim), then Fox's flinch |
| Bullet Arts held in the air (sp_bayonetta_airn; new) | - -> 479 | spec, same two causes |
| side B Heel Slide / After Burner Kick on the ground (sp_bayonetta_ground) | 0 -> 0 | whole |
| Heel Slide through Fox (sp_bayonetta_hshit; new) | - -> 163 (hurtboxes out) | spec: the dash's speed is cut at the press (a first record of 0 against the sim's -1.21, as Shulk's Air Slash), Fox's launch gravity after the hit (-1.4466 against -1.1947, a set-weight / gravity-stack difference), the jostle after the slide |
| After Burner Kick up / down, air (sp_bayonetta_abu, _abd) | 0 -> 0 | whole |
| After Burner Kick down hits Fox (sp_bayonetta_abha, _abhb) | 0 -> 0 | whole (windows for the air box's name, ult.bayonetta.afterburner-box) |
| up B Witch Twist, ground (sp_bayonetta_ground) | 0 -> 0 | whole |
| Witch Twist hits Fox (sp_bayonetta_twisthit; new) | - -> 338 (hurtboxes out) | spec: only the last hit's damage (0.252 against 0.2184, the staleness of the multi-hit's final box) and the hurtbox name differ; the kinetics, the kicks and the launch equal |
| **down B Witch Time, a jab hits it (sp_bayonetta_wthit; new)** | - -> 2 (jostle) | **whole** (the counter's activation, its slow-down of Fox and Bayonetta's strike equal for 800 ticks) |
| **Witch Time in the air (sp_bayonetta_wtair; new)** | - -> 0 | **whole** |
| Witch Time by a dodge (sp_bayonetta_wtdodge; new) | - -> 449 | spec: the spot dodge's window absorbs the jab in the game (Bayonetta goes to 482, intangible, 41-frame motion, rate 0.633), the sim takes the hit (71, 2.27%): the dodge-activated Witch Time is not modelled |
| jab chain into Bullet Arts (sp_bayonetta_jab; new) | - -> 606 | spec: the dash into the jab (357: speed -0.838 against -0.595, the run brake's first step, shared) and the jab's boxes from 361 |
| smashes and aerials (sp_bayonetta_smash; new) | - -> 1103 | spec: from 330 the dash's brake frame is 4 against 3.67, the forward smash does not connect in the sim (Fox takes 20.2% in the game, 0 in the sim) |

## Left open, shared and next

1. **Min Min's arm articles** (the largest gap of the three fighters): tantan_spiralleft / _right (534 / 535, the arm's model, state 1 held at the shoulder, state 3 on its return) and tantan_punch1 / 2 / 3 (536 / 537 / 538; SHOOT, BACK, BOUND, DAMAGE, ATTACK_HOLD and the Dragon beam statuses in the lifted lua of `lua2cpp_tantan`). The punch's hit is the article's (`attacker_item`), its place runs from the arm's reach (-32.1 at the spawn, -48.6 and -69.1 over the next 12 records: the weapon motion's root), its box is the weapon motion's script on a bone of its model (`load_wpaths` has no tantan entry yet). Side B, charge, smashes, aerials with the long arm, the grab and the Dragon beam all wait on it. The weapon-side interpreter (status_interpreter.md 26a) can run the statuses; the model C++ (spawn place, root motion, bound / back) is the work.
2. Both arms out at once need a second partial slot (UltExt full; `part_slot` reuses a pad byte).
3. Shared: the run-brake entry of jab, tilt and smash (the game takes the attack at once for Min Min and Bayonetta), the attacker's stop creep after a counter (Fox's jab frame after Shulk's Vision), the jostle box of an air pose, the weapon sweep test for a sphere of 2.0 at the head of a fighter (Bayonetta's charge bullet), the hurtbox name of a hit (ult.hit.hurtbox-pick).
4. Shulk: the Speed / Shield / Buster / Smash arts' numbers (only Jump is verified), the stick-up jump out of the menu, Air Slash in the air.
5. Bayonetta: the dodge-activated Witch Time, Heel Slide's launch, Bat Within and Infernal Climax (not recorded).

## Wave 34b (task 50b): Min Min's arm articles

The rope, fist and ring of the right arm now exist (status_interpreter.md 50b; claims ult.tantan.arm-article-pair, -arm-reach, -rope-root, -fist-box, -ring-flight, -arm-end, -turn-command, -arm-partial-first-step). Proposed `specials` level for data/fighters.toml: **approximate** stays (the right arm's side special is windowed-equal to 518; the left arm, the held special, the grab and the behind arms are open). Sora (trail): not touched this wave.


## Wave 35h (task 51h): Min Min's left fist

Three recordings added (`sp_tantan_fsmash_hit`, `_usmash_hit`, `_dsmash_hit`; a dash at Fox, then the smash twice). In `sp_tantan_fsmash_hit` the rope and the fist (tantan_spiralleft 534, tantan_punch1 536) are made by the existing arm machine on the record the game lists them; the sim's fist used the right arm's side-special reach (32.07 at the first record, the game's 28.05), so Fox was hit a record early. The left fist of the forward smash has its own reach: 11.28 beyond the rope's root at its first frame, then 4.235 a frame (28.05, 32.28, 36.52, 40.76, 44.99, 49.23), five frames; a hit stops it (the frame creeps 1/48 for the stop, 12 records) and turns it BACK at frame 2, the step ramping 0.53 .. 0.66 a frame; the pair is gone 24 records after the made one. Regime 3 of `kTmRegime` takes the reach (claim ult.tantan.punch1-reach); the hold after the hit, the BACK ramp and the removal are not fitted. The up and down smash recordings (`_usmash_hit`, `_dsmash_hit`) are recorded specifications, not examined this wave (the suite skips them).

Still open (unchanged): the held neutral special's fist script choice, the behind arms' end motion, the grab arms (534 / 535 in the catch statuses), jab / tilts (the run-brake entry, shared). **Proposed `specials` level: `approximate` (unchanged).**


## Wave 36f (task 52f): Bayonetta's charge bullet and Witch Twist, Min Min's left fist and aerials, Shulk's Monado wheel

Recorded this wave in two Eden sessions (under the lock, headless): `sp_shulk_artsel_jump` (tap), `_hspeed` / `_hshield` / `_hbuster` / `_hsmash` (B held, the stick tilted at 72 / 144 / 216 / 288 degrees), `_h2left` / `_h2upleft` / `_h2upright` / `_h2down` / `_h2right`, and `sp_bayonetta_wtdodge2` / `3` / `4` (Fox's jab two ticks before, two and six after the original's).
The first four tap versions of the arts (stick flicked after a two-tick B) all gave the Jump art: the wheel needs B HELD (status 476 from 10 ticks in).

| move (scenario) | open before -> after (windows removed) | verdict, what the window hides |
|---|---|---|
| Bullet Arts held 70 ticks, then taps (sp_bayonetta_hold) | 585 -> **8** | **whole** (the 8 are the spawn records' `pos_prev`, ult.article.spawn-pos-prev): the charge bullet is gone in the record of its hit (hit logged bare), reaches Fox flying (+0.15), the second tap after the charge shots fires from `footl` / `footr` (ult.bayonetta.bullet-hit, ult.bayonetta.foot-guns) |
| Bullet Arts held in the air (sp_bayonetta_airn) | 479 -> **4** | **whole** (same 4 spawn records) |
| Witch Twist hits Fox (sp_bayonetta_twisthit) | 338 -> **1** | **whole** but the hurtbox the fourth hit names (ult.hit.hurtbox-pick): the loop's hits are one use of the move (ult.bayonetta.twist-one-use), 0.252 each, the end hit 3.78 |
| Witch Time by a dodge, Fox's jab 6 / 2 ticks after the dodge's intangible frames (sp_bayonetta_wtdodge4, _wtdodge3) | new: **0** (hurtboxes out) | **whole**: a hit on the dodge's intangible frames (state frame 5 on) activates nothing |
| Witch Time by a dodge, the jab on the dodge's frames 2 .. 4 (sp_bayonetta_wtdodge, _wtdodge2) | 449 -> 449 / new 525 | spec, **not modelled**: hit before the intangible frames, the game takes half the jab (1.134 of 2.268), no hit stop, and enters 482 (Witch Time, intangible, motion rate 0.633 / 0.7); the activation is the fighter's C++ |
| Heel Slide through Fox, jab chain, smashes (sp_bayonetta_hshit, _jab, _smash) | unchanged | specs: shared run-brake entry / first record of a special out of a moving status (0 against the sim's carried speed), Fox's set-weight launch gravity (-1.4466 against -1.1947 from 364) |
| Min Min forward smash hits Fox, twice (sp_tantan_fsmash_hit) | 458 -> **196 open, 0 windowed** | **whole with windows** (rope place 358 .. 365 and 581 .. 606: the owner's arm pose is 0.16 off; `pos_prev` of the made records; the arm end's `prev_state`): the left fist made at 28.05, its own box, Fox's stop (11), the hold, BACK, removal (ult.tantan.punch1-reach, -box, -hit, ult.tantan.fist-stop) |
| Min Min up smash, down smash hit Fox (sp_tantan_usmash_hit, _dsmash_hit) | not examined -> **0 of 800** | **whole** (no arm article is made by these smashes) |
| Min Min smash, aerials (sp_tantan_smash) | 521 -> first non-window difference still 787 | the aerial now stays in ATTACK_JUMP (485) with its arm partial (ult.tantan.status-que); open: the long arm's hop (+1.2 y: fn_506c0 needs IW_FLAG_ATTACK_LONG_L, never raised for the aerial) |
| Shulk Monado wheel, Shield art (sp_shulk_artsel_hshield, _h2down) | new | **windowed to 652**: B held, status 476 under the menu, the art picked by the stick, damage / knockback / stop taken (8.82 / 32.68 / 9), the walk, dash, run, brake and the jump; the double jump of the Shield art is the game's status 184 (open) |
| Shulk Speed art (sp_shulk_artsel_hbuster, the 216 degree tilt) | new | **windowed to 643**: dash and run to the ground limit 3.0, damage taken 17.64, the stop; the jump's second record differs by 0.15 |
| Jump / Buster arts (sp_shulk_artsel_jump, _hspeed [72 degrees], _h2right, _h2upright, _hsmash, _h2left, _h2upleft) | new | specs: equal to the hit at 448 (22.932, knockback 68.01, stop 17), the blown fighter lands one record before the sim's (479 / 480), the Jump art's first jump differs by 0.04 |

Smash art: no stick direction found picks it (270 and 288 degrees give Jump); its numbers are in the code but it is never selected. Open for Shulk: the Smash sector, the Buster / Smash attack multipliers (the recordings never hit Fox), Shield's double jump, the Jump / Buster landing after the hit.
Proposed `specials` levels for data/fighters.toml: Min Min `approximate` (unchanged: the held special, the grab arms, the behind arms, the jab / tilts and the aerials' hop are open); Shulk `approximate` (Jump, Speed and Shield verified for the menu, the movement and the damage taken); Bayonetta `approximate` (Bullet Arts, Witch Twist, Witch Time by a counter verified; the dodge activation, Heel Slide's launch, Bat Within and Infernal Climax are open).


## Wave 37f (task 53f): Shulk's Smash art, blown landings, Bayonetta's dodge Bat Within, Min Min's long-arm aerial

Nine Shulk recordings (`sp_shulk_artw0` .. `_artw330`, the stick at 0, 30, 42, 100, 116, 246, 258, 318, 330 degrees with B held) settled the wheel: five 72 degree sectors, Smash 0, Buster 72, Shield 144, Speed 216, Jump 288 (claim ult.shulk.art-wheel). The old four-sector fit is gone.

| move (scenario) | open before -> after (windows removed) | verdict, what the window hides |
|---|---|---|
| Smash art (sp_shulk_artw0 / _artw30 / _artw330) | new -> 40 (prev_state only) | **whole** (the rebirth's prev_state 182 against 14 is ignored 701 .. 740) |
| Buster art (sp_shulk_artw42 / _artw100; sp_shulk_artsel_hspeed / _h2upright / _h2right skipped) | first difference 480 (the blown landing) -> 653 | windowed to 652: the tread jump (status 184) |
| Shield art (sp_shulk_artw116, _hshield, _h2down) | 653 | windowed to 652: the tread jump |
| Speed art (sp_shulk_artw246, _hbuster) | 644 | windowed to 643 (the jump's second record, 0.15) |
| Jump art (sp_shulk_artw258 / _artw318; _hsmash / _h2left / _h2upleft skipped) | first difference 480 / 644 -> 668 | windowed to 667 (the double jump's apex, 1 percent) |
| Witch Time by a dodge, jab on the dodge's frame 3 / 2 (sp_bayonetta_wtdodge, _wtdodge2) | 449 / 525 -> **0 / 3** | **whole** (_wtdodge2: the idle jostle at 600 .. 601 windowed); un-skipped. The hit is half damage as a bare hit, no stop, BATWITHIN (482), the attacker at 1/6 for 26 ticks (ult.bayonetta.dodge-bat) |
| Min Min aerials with the stick flicked (sp_tantan_smash) | first difference 787 -> 812 | windowed to 811: the long arm's hop equals (ult.tantan.long-air); the air arm article (state 487) is not modelled |
| Min Min held neutral special (sp_tantan_charge) | 466 (windowed to 333) | unchanged: the fist's script (damage 5 / kbg 95 in the game) |

The "double jump of the Shield art (state 184)" of the 52f notes is the **tread jump**: Shulk stomps on Fox's head (Fox goes to TREAD_DAMAGE 185); see ult.tread-jump.trigger (unresolved, shared). **Proposed `specials` levels for data/fighters.toml:** Min Min `approximate` (unchanged: the held special, the grab and behind arms, the air arm article, jab / tilt entry open); Shulk `approximate` (all five arts' menu, movement and damage taken are verified; the tread jump and the Jump art's air hops open); Bayonetta `approximate` (Witch Time by counter and by dodge verified; Bat Within by a roll / air dodge or article, Heel Slide's launch, Bat Within (down air special), Infernal Climax open).


## Wave 38f (task 54f): the tread jump, Shulk's Shield and Jump arts, Min Min's short punch, Bayonetta's Bat Within

Recorded in one Eden batch (22 scripts, 12 minutes under the lock): the tread sweep (`sp_tread_mario_h356` .. `h364`, `v24` .. `v36`, `_hold`; `sp_tread_koopa_c`, `_captain_c`, `_pikachu_c`, `_kirby_c`) and Bayonetta's `sp_bayonetta_wtlaser354` / `355` / `356` (Fox's laser on a spot dodge), `_wtroll_f` / `_b`, `_wtairdodge351` / `353`.

| move (scenario) | open before -> after (windows removed) | verdict, what the window hides |
|---|---|---|
| Shulk Buster art (sp_shulk_artw42 / _artw100 / _artsel_hspeed / _h2upright / _h2right) | 147 -> **0 of 800** | **whole** (un-skipped; the tread jump of the Shield / Buster arts' stomp is the common status) |
| Shulk Shield art (sp_shulk_artw116, _artsel_hshield, _h2down) | 147 / 21 / 21 -> **0 of 800** | **whole** (the tread jump and the art's air control accel, ult.shulk.shield-air-accel) |
| Shulk Speed art (sp_shulk_artw246, _artsel_hbuster) | 149 -> 149 | windowed to 643: the first jump's launch is 1.4496 in the game, 1.6043 here |
| Shulk Jump art (sp_shulk_artsel_jump; _hsmash / _h2left / _h2upleft) | 164 -> 79 / 79 | spec: the menu jump's gravity in 481 is fixed (ult.shulk.art-air-accel); the double jump under the art launches 0.0168 above the sim's |
| Min Min neutral B held (sp_tantan_charge) | 466 -> **0 of 800** | **whole** but the arm articles' fitted places and speeds (ult.tantan.arm-reach, ignored as in sp_tantan_side): the short punch (ult.tantan.short-punch) and the WAIT re-entry (ult.tantan.cancel-status-none) |
| the tread jump (sp_tread_*, 15 scripts) | new -> **0 of 520** | **whole** for Mario (11), Bowser, Captain Falcon, Pikachu, Kirby; hurtboxes out |
| Bat Within by Fox's laser (sp_bayonetta_wtlaser354 / 355 / 356) | new -> **0 of 520** | **whole** (the laser flies on at 0.7 of its power, ult.bayonetta.dodge-bat-article) |
| Bat Within by a forward roll / a back roll (sp_bayonetta_wtroll_f / _b) | new -> 0 / 168 | _f whole; _b spec: escape_batwithin's first motion step (11.216 against 1.259) |
| Bayonetta's air dodge under the laser (sp_bayonetta_wtairdodge351 / 353) | new -> 1 | whole but the intangible frames' end (one record earlier in the game); no hit lands, no Bat Within |

**Proposed `specials` levels for data/fighters.toml:** Min Min `approximate` (unchanged: the air arm article, the grab and behind arms, the jab / tilt entry open); Shulk `approximate` (Jump, Buster, Shield, Smash arts verified over 800 ticks; Speed's launch and the Jump art's double jump open); Bayonetta `approximate` (Bat Within by a body hit, a laser, a spot dodge, a forward roll and an air dodge verified; the back roll's first motion step, Heel Slide's launch and Infernal Climax open).

## Wave 39f (task 55f): Shulk's launch gravity, Bat Within out of a back roll, Heel Slide, Min Min's air arm and behind end

Open diffs (windows removed) before -> after, 800 ticks unless noted. Claims: ult.shulk.art-launch-gravity, ult.shulk.jump-art-hops (rewritten), ult.shulk.art-params (Speed's cap and air acceleration), ult.bayonetta.batwithin-inherit, ult.tantan.is-attack-range, ult.tantan.int64-temps, ult.tantan.arm-end-landing. Divergences added: ult.shulk.jump-art-fall-cap, ult.bayonetta.heel-slide-first-record, ult.tantan.behind-end-rate, ult.tantan.far-fist-hit.

| move (scenario) | open before -> after (windows removed) | verdict, what the window hides |
|---|---|---|
| Shulk Speed art (sp_shulk_artw246, sp_shulk_artsel_hbuster) | 149 / 149 (windowed to 643) -> **0 of 800** | **whole**; the launch is built from the table's gravity (1.4496 first record), the art scales air_accel_x_mul (0.066 a tick), the fall cap stays 1.58 |
| Shulk Jump art (sp_shulk_artw258, _artw318, sp_shulk_artsel_jump, _hsmash, _h2left, _h2upleft) | 156 / 156 / 79 / ... (windowed to 667; four skipped) -> 49 each, all from 751 | **to 750** (the first jump, the double jump and its apex equal to the digit, jump_height_mul 2.0 on the hops); from 751 the game brakes the fall from the cap 2.212 by 0.009 a tick (ult.shulk.jump-art-fall-cap). The four skipped scripts run now |
| Bayonetta Bat Within out of a back roll (sp_bayonetta_wtroll_b) | 168 (skipped) -> **0 of 520** | **whole** (hurtboxes out): an inherited frame starts the motion energy at the clip's offset there |
| Bayonetta Heel Slide through Fox (sp_bayonetta_hshit) | 163 (skipped) -> 0 to 363 | **to 363** with vel.motion / vel.sum at 335 ignored (the first record reads 0 in the game); Fox's launch gravity from 364 is the shared set-weight gap |
| Bayonetta Infernal Climax | not recorded | Final Smash: an accepted difference (PORTING 9.1), no recording |
| Min Min side special in the air (sp_tantan_air) | 688 (windowed to 571) -> **0 of 1260** | **whole** but the arms' fitted places and speeds (ult.tantan.arm-reach) and the up special's spring arm (dropped, as sp_tantan_uphit); the status was FALL for ATTACK_FALL (is_status_kind_attack range), the right arm's motion kind was evicted from the int64 slots, the end motion replaced the landing's legs |
| Min Min behind arm (sp_tantan_side) | 281 (windowed to 518) -> 259, first difference 540 | to 539: the end motion is attack_legs_long_end_rb; its rate returns to 1 on the 20th record in the game (divergence ult.tantan.behind-end-rate) |
| Min Min far fist (sp_tantan_art, sp_tantan_ground) | 459 / 464 | unchanged: the hit lands one record before the game's (ult.tantan.far-fist-hit); sp_tantan_ground's recording lists no articles (made before they were named) and equals sp_tantan_art's script: re-record or retire |
| Min Min grab arms (sp_tantan_grab; jab, tilt) | recorded specifications | unchanged: the game's spring arm 534 from tick 350 of the grab is not modelled |

**Proposed `specials` levels for data/fighters.toml:** Min Min `approximate` (the side special in the air, on the ground and the held neutral special verified; the grab arms, the jab / tilt / smash left arm, the behind arm's end rate and the far fist's hit open); Shulk `approximate` -> candidate for `verified` after the Jump art's fall cap (Speed, Shield, Buster and Smash arts whole; Jump art to 750); Bayonetta `approximate` (Bat Within by every activation recorded verified; Heel Slide to 363; Infernal Climax unrecorded).

## Wave 39k (task 55k): Shulk's Jump art fall cap, Min Min's behind arm end, the far fist's pair log

Open diffs (windows removed) before -> after, 800 ticks unless noted. Claims: ult.shulk.jump-art-fall-cap (new, verified), ult.tantan.arm-rate (new, verified), ult.tantan.attack-reverse (new, fitted). Divergences closed: ult.shulk.jump-art-fall-cap, ult.tantan.behind-end-rate; updated: ult.tantan.far-fist-hit; added: ult.tantan.jab-100-count.

| move (scenario) | open before -> after (windows removed) | verdict, what the window hides |
|---|---|---|
| Shulk Jump art (sp_shulk_artw258, _artw318, sp_shulk_artsel_jump, _hsmash, _h2left, _h2upleft) | 49 each (all from 751; compared to 750) -> **0 of 800** | **whole**; the `--to-tick 750` window is gone. The 22-tick gap of 39f was the 17-tick hit stop plus the clock: the art (360 unstopped ticks from 372) ends at 749 and the game reads the plain cap again, braking the 2.212 fall by air_brake_y; the FALL after an air attack keeps braking |
| Shulk Jump art, two new variants (sp_shulk_capa: the forward air 10 ticks earlier; sp_shulk_capc: the double jump 12 ticks later, no attack) | new -> **0 of 800** | whole; the decay starts at 749 in both, so it is the art's clock (a third variant with no attack and the old jump landed on the stage edge in the sim a record early, the knife-edge floor-end landing, and is not kept) |
| Min Min behind arm (sp_tantan_side) | 259 (first 540; compared to 539) -> **0 of 800** | **whole** but the arms' fitted places and speeds (ult.tantan.arm-reach). Two causes: the arm thread's rate (FT_MOTION_RATE in the arm's own script: the partial steps with the legs and the op takes hold from the next step) and the turn at the move's end (ATTACK_REVERSE_LR, check_attack_reverse run where the arm's ray is asked) |
| Min Min far fist (sp_tantan_art) | 459 (compared to 500) -> 459 | unchanged window; **cause found with the game's hit loop** (`--pair 498-503`): the loop of tick N tests the box from N to N+1; the capsule test against hurtbox 9 FAILS at 500 in the game and hurtbox 7 passes at 501 (pen 0.52); with the logged poses the test passes at 500 (0.43): the game's hand pose in the loop differs by ~0.4 (hurtbox pose-blend family). sp_tantan_ground (same script, no articles in its recording) is retired |
| Min Min jab / tilt (sp_tantan_jab, _tilt) | skipped | still skipped: the rapid jab starts at 366 in the game (100_COUNT reaches 5 with the releases) and the sim counts four (divergence ult.tantan.jab-100-count: the interpreted cancel window's nested transition check leaves IS_STOP stale) |
| Min Min grab arms (sp_tantan_grab) | skipped | still skipped; measured: the game's Fox is pulled -36 -> -26.66 in the six ticks of CATCH_PULL (350 .. 356, then CATCH_WAIT 60), the sim keeps him at -36 until 369; the lifted CATCH_PULL main reads IW_FLOAT_CATCH_FRAME, LINK_NO_CAPTURE and param_catch (catch_pull_frame, catch_pull_imm_distance) and sets the motion rate from the distance, none of which the sim feeds; articles 534 / 535 / 536 / 538 exist from 350 |

**Proposed `specials` levels for data/fighters.toml:** Shulk `verified` (Speed, Shield, Buster, Smash and Jump arts, Back Slash, Air Slash, Vision and the Vault compared whole; the full hop under the Jump art and the Speed art's end are unrecorded); Min Min `approximate` (side special on the ground, in the air and behind, the held neutral special: verified; grab arms, jab / tilt rapid jab and the left arm open; the far fist's hit one record early); Bayonetta unchanged.



## Wave 40f (task 56f): Min Min's jab, tilts and grab, Bayonetta's Witch Time by the stance, Shulk's full hop

Claims: ult.tantan.jab-100-count, .short-left, .catch-pull, .catch-arms, ult.attack.atk-power, ult.grab.cut-in-stop, ult.grab.catch-cut-cancel, ult.bayonetta.witch-search, ult.shulk.full-hop-art. Eight recordings of one Eden batch.

| move (scenario) | open before -> after | verdict, what the window hides |
|---|---|---|
| Min Min rapid jab (sp_tantan_jab) | 334 (skipped) -> 0 | **to 424**: Min Min whole over 700 ticks; Fox's hit hurtbox (0 against 4) and with it his damage motion from 425 are the hurtbox pick |
| Min Min tilts (sp_tantan_tilt) | 460 (skipped) -> 0 | **whole** over 800 ticks except the arm articles' fitted places and speeds |
| Min Min grab, pummels, cut (sp_tantan_grab) | 450 (skipped) -> 0 | **whole** over 800 ticks except the arms' places (they ride the victim) |
| Bayonetta Witch Time by the stance (sp_bayonetta_wt40_smash / _dsmash / _laser / _air; new) | 414 / 420 / 381 / 407 -> 0 | whole but the jostle pushes (smash, air), Fox's place and box through the slow (smash, 365 ..), the laser's box list (laser), and after 403 (air: Fox's fall gravity 1.8 against 2.1) |
| Shulk Speed art end on the ground (sp_shulk_w40_speedrun; new) | 0 | **whole** (820 ticks, through 732) |
| Shulk full hop under the Jump / Speed art (sp_shulk_w40_jumpfull, _speedhop; new) | 156 / 62 -> 0 | **to 647 / 721**: the launch equals, the climb after the initial phase is open |
| Bayonetta Infernal Climax | not recorded | Final Smash: an accepted difference (PORTING 9.1) |

**Proposed `specials` levels (data/ is not edited):** Min Min `approximate` (the jab, tilts, grab and pummel verified; the smashes' left arm, the dash grab's arms and the far fist's hit loop open); Bayonetta `approximate` (the stance's Witch Time fitted from four recordings; Infernal Climax and Heel Slide's launch open); Shulk `approximate` (the full hop's climb under an art open).

## Wave 41e (2026-11-08, task 57e): Min Min's grab arms

| move (scenario) | open before -> after | what the window hid |
|---|---|---|
| Min Min grab, pull, pummels, throw (sp_tantan_grab) | whole except `items.*.pos / vel / hitboxes.*.pos` over 800 ticks -> **whole 800 ticks, no window** | the four arm articles of the pull (ropes 534 / 535, fists 536 / 538) stood at the victim's place for the six records 350 .. 355 (the only differing ticks: 6) |

The arms' places are now a fitted table of six rows (`kTmCatchAt`, ult_ft_tantan_art_grab.inc; claim ult.tantan.catch-arms): the fists 4.2 .. 8.7 units from the victim's previous-record place at 9 .. 11 units up, the ropes' roots at the owner's feet 0.07 .. 3.0 in front of him. One pull of 22.7 units is the sample; the dash grab (`sp_tantan_w41e_dgrab`) and a pull from near (`sp_tantan_w41e_grab_near`) are scripted and were to be recorded to test the table; **the recording could not be made** (a stale Eden of another run held the headless launch back for 1.5 h; see the Pac-Man audit, Wave 41e).

**Still open:** the left arm of the aerials (sp_tantan_smash 812: the game's fist reaches 11.3 + 4.235 a frame to 35 beyond the root, holds 8 records and goes BACK at 4.52 a record, anim frame held at 10; the sim plays the air side-special table and turns it back 9 records early; the hold's end is the owner's, not the fist's), the dash grab's arms (script ready), and the far fist's hit loop (sp_tantan_art 501: the hurtbox pose family, a 0.4 hand offset).

**Proposed `specials` level for data/fighters.toml:** Min Min `approximate` (unchanged: the grab and its arms are whole on one distance; the aerial left arm, the far fist's pose and the dash grab's arms are open).

## Wave 44c (2026-11-13): the dash grab and a grab from near recorded

| move (scenario) | differing before -> after | what was wrong |
|---|---|---|
| dash grab, forward throw (sp_tantan_w41e_dgrab) | 1 (344: the four arms listed) -> **0 of 700, no window** | the dash pull (CATCH_DASH_PULL 0x3A, one record) made no arms |
| standing grab from 10.3 units, forward throw (sp_tantan_w41e_grab_near) | 336 (364 on: no catch) -> **0 of 700, no window** | the sim's box missed Fox's torso by 0.3; the game's catch takes the arm hurtboxes (ult.tantan.catch-hurtboxes) |
| the grab at 22.7 units (sp_tantan_grab) | 0 -> 0 | the fists' places are now from the OWNER (15.523 / 16.325 at the first record in all three distances), not from the victim's previous place |

The `ult.tantan.catch-arms` table was a one-pull fit; the two new distances showed the fists are the owner's (the same reach at 9.8, 10.3 and 22.7 units). Still open (not recorded here): the aerial left arm (sp_tantan_smash 812), the far fist's pose (sp_tantan_art 501). **Proposed `specials` level:** Min Min `approximate` (unchanged).


## Wave 45b (2026-11-13): the aerial left arm and the grab at every distance

| move (scenario) | open before -> after | what the window hides |
|---|---|---|
| Min Min aerials, forward air with the stick flicked (sp_tantan_smash) | windowed to 811 -> **whole to 992** | the item positions (arms' fitted places) and, from 993, the down air's held gravity (ult.tantan.dair-gravity) |
| Min Min grab from 10.3 / 16.5 / 21.2 / 30.5 / 35.1 and the dash grab (sp_tantan_w41e_grab_near, sp_tantan_w45b_grab_r330 / _r327 / _r321 / _r318, sp_tantan_w41e_dgrab) | 336 / new / new / new / new / 1 -> **0 of 700** each | nothing (hurtboxes only) |
| Min Min four aerials in short hops (sp_tantan_w45b_air; new) | new -> whole to 377 | everything after: the sim's ATTACK_JUMP stays on the floor 14 ticks after the landing (the game: 490 at the landing record), so the back air, up air and the later forward airs are uncompared |

**Still open:** a grab that misses (arms' lifetime; every recording hit), a catch at frame 18 (interpolated), the far fist's hit loop (sp_tantan_art 501: unchanged), the down air's gravity.

**Proposed `specials` level for data/fighters.toml:** Min Min `approximate` (unchanged).
