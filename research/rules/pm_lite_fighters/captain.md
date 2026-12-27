# Captain Falcon (PM-lite)

Wave B (METHOD.md). Brawl's Captain Falcon keeps Melee's moveset with Melee-like startups; Brawl added end lag, slowed his fall
and shortened a few hitboxes. Biggest changes:

* **Movement is Melee's**: gravity 0.103 -> 0.13, fall speed 1.84 -> 2.9, fast fall 2.57 -> 3.5, jump speed 2.82 -> 3.1 (short
  hop 1.974 -> 1.9), run 2.18 -> 2.3, jump squat 5 -> 4 ticks, traction 0.05 -> 0.08. Run, fall, fast-fall and air speed and both
  hop heights (38.52 / 14.85) play as Melee's (frontend_pmlcheck).
* **End lag is Melee's**: up smash FAF 52 -> 40, forward tilt 37 -> 30, back air 36 -> 29, down air 45 -> 38, down smash 49 -> 45,
  forward air 40 -> 36, up air 34 -> 30, up tilt 40 -> 38, down tilt 36 -> 35.
* **Aerial landing lag is Melee's**: nair 9 -> 15, fair 22 -> 19, bair 12 -> 18, uair 9 -> 15, dair 21 -> 24.
* **Hitboxes last as long as Melee's**: neutral air 7-21 -> 7-29 (both kicks), back air to 17, down air to 20, down smash to 32,
  forward smash to 21; up smash 21-28 and down tilt from 10 (a tick sooner).
* **Specials**: Falcon Punch hits on Melee's tick 52 (Brawl's 53); Raptor Boost on 15 (16); Falcon Dive's grab 13-33 (14-30).

Judgement calls (the "why" column has each): Raptor Boost's hitbox stays Brawl's 16-35 (Melee's lasts to the end of the run, tick
79; a clock cannot stretch the window without stretching the dash, the special's own code). Falcon Kick stays Brawl's 15-33, a
tick after Melee's 14-32: a tick sooner start would end it a tick sooner too (its end is the next subaction's, which the generator
does not retime with the first); its FAF is 70 in both. Falcon Dive's end lag is the helpless fall and its landing, not checked.
Weight is 104 in both.

Not measured yet (METHOD.md §2): jab 2 and 3, the rapid jab, throws, the specials' air versions.

Measured values: `measured/captain.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 3 | 3 | 3 | same |
| jab | active_end | 5 | 5 | 5 | same |
| jab | faf | 16 | 16 | 16 | same |
| ftilt | startup | 9 | 9 | 9 | same |
| ftilt | active_end | 11 | 11 | 11 | same |
| ftilt | faf | 37 | 30 | 30 | Melee's |
| utilt | startup | 17 | 17 | 17 | same |
| utilt | active_end | 22 | 21 | 21 | Melee's |
| utilt | faf | 40 | 38 | 38 | Melee's |
| dtilt | startup | 11 | 10 | 10 | Melee's |
| dtilt | active_end | 15 | 15 | 15 | same |
| dtilt | faf | 36 | 35 | 35 | Melee's |
| fsmash | startup | 18 | 18 | 18 | same |
| fsmash | active_end | 20 | 21 | 21 | Melee's |
| fsmash | faf | 60 | 60 | 60 | same |
| usmash | startup | 22 | 21 | 21 | Melee's |
| usmash | active_end | 29 | 28 | 28 | Melee's |
| usmash | faf | 52 | 40 | 40 | Melee's |
| dsmash | startup | 19 | 19 | 19 | same |
| dsmash | active_end | 31 | 32 | 32 | Melee's |
| dsmash | faf | 49 | 45 | 45 | Melee's |
| dash_attack | startup | 7 | 7 | 7 | same |
| dash_attack | active_end | 16 | 16 | 16 | same |
| dash_attack | faf | 38 | 38 | 38 | same |
| grab | startup | 7 | 7 | 7 | same |
| grab | active_end | 8 | 8 | 8 | same |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 7 | 7 | 7 | same |
| nair | active_end | 21 | 29 | 29 | Melee's |
| nair | faf | 45 | 45 | 45 | same |
| nair | landing | 9 | 15 | 15 | Melee's |
| fair | startup | 14 | 14 | 14 | same |
| fair | active_end | 30 | 30 | 30 | same |
| fair | faf | 40 | 36 | 36 | Melee's |
| fair | landing | 22 | 19 | 19 | Melee's |
| bair | startup | 10 | 10 | 10 | same |
| bair | active_end | 15 | 17 | 17 | Melee's |
| bair | faf | 36 | 29 | 29 | Melee's |
| bair | landing | 12 | 18 | 18 | Melee's |
| uair | startup | 6 | 6 | 6 | same |
| uair | active_end | 13 | 13 | 13 | same |
| uair | faf | 34 | 30 | 30 | Melee's |
| uair | landing | 9 | 15 | 15 | Melee's |
| dair | startup | 16 | 16 | 16 | same |
| dair | active_end | 18 | 20 | 20 | Melee's |
| dair | faf | 45 | 38 | 38 | Melee's |
| dair | landing | 21 | 24 | 24 | Melee's |
| neutral_b | startup | 53 | 52 | 52 | Falcon Punch: Melee's |
| neutral_b | active_end | 57 | 56 | 56 | Melee's |
| neutral_b | faf | 100 | 100 | 100 | same |
| side_b | startup | 16 | 15 | 15 | Raptor Boost: Melee's |
| side_b | active_end | 35 | 79 | 35 | Brawl's: Melee's run keeps its hitbox out to the move's end (tick 79), Brawl's comes off at 35; a clock cannot stretch the window without stretching the dash itself (the special's own code): left |
| side_b | faf | 80 | 80 | 80 | same |
| up_b | startup | 14 | 13 | 13 | Falcon Dive's grab: Melee's |
| up_b | active_end | 30 | 33 | 33 | Melee's |
| up_b | faf | 103 | 103 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| down_b | startup | 15 | 14 | 15 | Falcon Kick: Brawl's, a tick after Melee's: a tick sooner start moves its whole first subaction (0x1da) and so its end a tick sooner too (FAF 69 for Melee's 70), and the end is the next subaction's, which the generator does not retime with the first (METHOD.md section 3); left |
| down_b | active_end | 33 | 32 | 33 | Brawl's (above): the window is as long as Melee's, a tick later |
| down_b | faf | 70 | 70 | 70 | same |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.15 | 0.15 | 0.15 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 0.85 | 0.85 | 0.85 | same |
| stopping_velocity | ground_friction | 0.05 | 0.08 | 0.08 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 2.05 | 2 | 2 | Melee's |
| stopturn_deceleration | dash_accel_mul | 0.1618 | 0.15 | 0.15 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.02 | 0.01 | 0.01 | Melee's |
| run_initial_velocity | dash_max_velocity | 2.18 | 2.3 | 2.3 | Melee's |
| jump_startup_time | jump_startup_time | 5 | 4 | 4 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.9 | 0.95 | 0.95 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.82 | 3.1 | 3.1 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.75 | 0.75 | 0.75 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 2.1 | 2.1 | 2.1 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.974 | 1.9 | 1.9 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.9 | 0.9 | 0.9 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.1027 | 0.13 | 0.13 | Melee's |
| terminal_velocity | terminal_velocity | 1.837 | 2.9 | 2.9 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.5718 | 3.5 | 3.5 | Melee's |
| air_mobility | air_drift_stick_mul | 0.05 | 0.04 | 0.04 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 1.18 | 1.12 | 1.12 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0075 | 0.01 | 0.01 | Melee's |
| weight | weight | 104 | 104 | 104 | same |
