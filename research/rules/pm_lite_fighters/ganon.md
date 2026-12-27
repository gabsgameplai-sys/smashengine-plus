# Ganondorf (PM-lite)

Wave B (METHOD.md). Brawl's Ganondorf keeps Melee's moveset but for the side special (Gerudo Dragon -> Flame Choke, the same lunging
command grab); Brawl slowed his jab, his run and his fall and added end lag nearly everywhere. Biggest changes:

* **Movement is Melee's**: run 1.16 -> 1.35, gravity 0.1027 -> 0.13, fall speed 1.65 -> 2, fast fall 2.31 -> 2.6, jump speed 2.34
  -> 2.6 (short hop 1.638 -> 2), air speed 0.846 -> 0.78, jump squat 7 -> 6 ticks. Run, fall, fast-fall and air speed, both hop
  heights (27.3 / 16.4) and the stopping slide play as Melee's (frontend_pmlcheck); the slide after a long run is 1.2% long (below).
* **Jab is Melee's Thunder Punch**: 3-5, FAF 19 (Brawl's 8-9, 35).
* **End lag is Melee's**: forward air FAF 55 -> 35, down smash 64 -> 47, forward tilt 40 -> 30, back air 36 -> 29, down air 45 -> 38,
  up air 34 -> 30, dash attack 42 -> 38, up smash 42 -> 40, up tilt 115 -> 113.
* **Aerial landing lag is Melee's 25** for nair, fair, bair and uair (Brawl's 22, fair 32); down air 35 in both.
* **Windows**: down smash 19-32 (15-38), neutral air 7-21 (7-32), back air 10-15, dash attack 7-16, forward tilt 9-11.
* **Specials**: Warlock Punch 70-72, FAF 120; Flame Choke from 15; Dark Dive 13-33; Wizard's Foot from 14.

Judgement calls (the "why" column has each): up tilt's start (Brawl's Volcano Kick has a hitbox out from tick 6), up smash's
window (Melee's lingering second hit would play the kick at a third of its speed), Flame Choke's window and end (the lunge's
length), Wizard's Foot's window and end (its end subaction changes its own rate), the long run's slide. Weight is 109 in both.

Not measured yet (METHOD.md §2): throws, the specials' air versions.

Measured values: `measured/ganon.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 8 | 3 | 3 | Melee's: the same Thunder Punch, which Brawl slowed from 3 to 8; the punch's frames play at 3.5x to reach it |
| jab | active_end | 9 | 5 | 5 | Melee's |
| jab | faf | 35 | 19 | 19 | Melee's |
| ftilt | startup | 10 | 9 | 9 | Melee's |
| ftilt | active_end | 12 | 11 | 11 | Melee's |
| ftilt | faf | 40 | 30 | 30 | Melee's |
| utilt | startup | 6 | 81 | 6 | Brawl's: Brawl's Volcano Kick has a hitbox out from tick 6 (before the kick; Melee's has none until 81), and a clock that moved it to 81 would stretch the whole wind-up; left |
| utilt | active_end | 84 | 83 | 83 | Melee's |
| utilt | faf | 115 | 113 | 113 | Melee's |
| dtilt | startup | 10 | 10 | 10 | same |
| dtilt | active_end | 12 | 12 | 12 | same |
| dtilt | faf | 36 | 35 | 35 | Melee's |
| fsmash | startup | 21 | 20 | 20 | Melee's |
| fsmash | active_end | 26 | 24 | 24 | Melee's |
| fsmash | faf | 60 | 60 | 60 | same |
| usmash | startup | 21 | 21 | 21 | same |
| usmash | active_end | 23 | 29 | 23 | Brawl's: Melee's window 21-29 is the kick and its lingering second hit, Brawl's single kick is out 3 ticks; 9 ticks would play the kick at a third of its speed; left |
| usmash | faf | 42 | 40 | 40 | Melee's |
| dsmash | startup | 15 | 19 | 19 | Melee's |
| dsmash | active_end | 38 | 32 | 32 | Melee's |
| dsmash | faf | 64 | 47 | 47 | Melee's |
| dash_attack | startup | 10 | 7 | 7 | Melee's |
| dash_attack | active_end | 19 | 16 | 16 | Melee's |
| dash_attack | faf | 42 | 38 | 38 | Melee's |
| grab | startup | 7 | 7 | 7 | same |
| grab | active_end | 8 | 8 | 8 | same |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 7 | 7 | 7 | same |
| nair | active_end | 32 | 21 | 21 | Melee's |
| nair | faf | 45 | 45 | 45 | same |
| nair | landing | 22 | 25 | 25 | Melee's |
| fair | startup | 14 | 14 | 14 | same |
| fair | active_end | 19 | 19 | 19 | same |
| fair | faf | 55 | 35 | 35 | Melee's |
| fair | landing | 32 | 25 | 25 | Melee's |
| bair | startup | 10 | 10 | 10 | same |
| bair | active_end | 12 | 15 | 15 | Melee's |
| bair | faf | 36 | 29 | 29 | Melee's |
| bair | landing | 22 | 25 | 25 | Melee's |
| uair | startup | 6 | 6 | 6 | same |
| uair | active_end | 16 | 16 | 16 | same |
| uair | faf | 34 | 30 | 30 | Melee's |
| uair | landing | 22 | 25 | 25 | Melee's |
| dair | startup | 16 | 16 | 16 | same |
| dair | active_end | 20 | 20 | 20 | same |
| dair | faf | 45 | 38 | 38 | Melee's |
| dair | landing | 35 | 35 | 35 | same |
| neutral_b | startup | 70 | 70 | 70 | same |
| neutral_b | active_end | 71 | 72 | 72 | Melee's |
| neutral_b | faf | 118 | 120 | 120 | Melee's |
| side_b | startup | 16 | 15 | 15 | Gerudo Dragon / Flame Choke (the lunging command grab in both): Melee's start |
| side_b | active_end | 30 | 79 | 30 | Brawl's: Melee's lunge keeps its grab out to the run's end (79); a clock cannot stretch the window without stretching the lunge itself (the special's own code, as Captain Falcon's Raptor Boost); left |
| side_b | faf | 60 | 80 | 60 | Brawl's (above): the lunge's length is the special's own code |
| up_b | startup | 14 | 13 | 13 | Dark Dive: Melee's |
| up_b | active_end | 36 | 33 | 33 | Melee's |
| up_b | faf | 115 | 104 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business); left |
| down_b | startup | 16 | 14 | 14 | Wizard's Foot (grounded): Melee's |
| down_b | active_end | 35 | 34 | 35 | Brawl's, a tick after Melee's 34: the kick's subaction (0x1dc) keeps its length so its end (0x1dd, which runs at its own rate) keeps its tick |
| down_b | faf | 77 | 78 | 77 | Brawl's, a tick before Melee's 78: the end is its own subaction (0x1dd), which already changes its own rate; left |
| movement | slide25 | 9.3951 | 12.35 | - | not checked: with Melee's traction and run speed the slide after a 25-tick run comes out 12.49 (1.2% long, the same 19 ticks): Brawl's run speed follows its run motion (calc_walk_speed; the mean over a loop is Melee's 1.35), so the speed at the let-go is the motion's phase's, a rule's business, as Sheik's run_speed; the slide after a dash is Melee's |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.08 | 0.08 | 0.08 | same |
| walk_acceleration | walk_accel_base | 0.03 | 0 | 0 | Melee's |
| walk_maximum_velocity | walk_max_vel | 0.73 | 0.73 | 0.73 | same |
| stopping_velocity | ground_friction | 0.068 | 0.07 | 0.07 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.3 | 1.3 | 1.3 | same |
| stopturn_deceleration | dash_accel_mul | 0.0963 | 0.08 | 0.08 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.02 | 0.01 | 0.01 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.16 | 1.35 | 1.35 | Melee's |
| jump_startup_time | jump_startup_time | 7 | 6 | 6 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.9 | 0.9 | 0.9 | same |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.34 | 2.6 | 2.6 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.75 | 0.75 | 0.75 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.8 | 1.8 | 1.8 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.638 | 2 | 2 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.95 | 0.95 | 0.95 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 1 | 1 | 1 | same |
| gravity | gravity | 0.1027 | 0.13 | 0.13 | Melee's |
| terminal_velocity | terminal_velocity | 1.65 | 2 | 2 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.31 | 2.6 | 2.6 | Melee's |
| air_mobility | air_drift_stick_mul | 0.03 | 0.04 | 0.04 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.846 | 0.78 | 0.78 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.015 | 0.02 | 0.02 | Melee's |
| weight | weight | 109 | 109 | 109 | same |
