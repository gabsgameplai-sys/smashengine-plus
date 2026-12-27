# Link (PM-lite)

Wave B (METHOD.md). Brawl's Link keeps Melee's moveset (Hookshot -> Clawshot, Boomerang -> Gale Boomerang); Brawl made him
floatier and slower to fall, with a slipperier stop and a longer jump squat, and lengthened his up smash. Biggest changes:

* **Movement is Melee's**: gravity 0.089 -> 0.11, fall speed 1.6 -> 2.13, fast fall 2.666 -> 3, jump speed 2.26 -> 2.5 (short hop
  1.582 -> 1.5), air speed 0.808 -> 1, traction 0.064 -> 0.1, jump squat 7 -> 6 ticks. Run, fall, fast-fall and air speed, both hop
  heights (29.67 / 10.99) and the slides play as Melee's (frontend_pmlcheck). The jump squat's 6 ticks need a hair on its clock
  (`brawl.time.14.m1` 1.0001): 7 frames at 7/6 a tick sum in f32 to 6.9999995 after 6 ticks, so it ended on the 7th
  (tools/pm_lite_gen.py `squat_nudge`, written for any fighter whose squat sums short).
* **End lag is Melee's**: up smash FAF 70 -> 52, down smash 50 -> 42, up tilt 36 -> 30, neutral air 40 -> 36; forward air 51 -> 56
  (Melee's longer spin), forward smash 49 -> 50.
* **Aerial landing lag is Melee's**: nair, fair, bair 9-10 -> 15 (up air 30, down air 50: the same).
* **Startups and windows**: neutral air from 4 (Brawl's 7), up air 5-49 (11-40), up tilt 9-15 (8-12), forward air out to 33, jab 6.
* **Specials**: Spin Attack (grounded) 8-41, FAF 80 (Brawl's 11-43, 83), with the earlier-hitbox shift (3 frames); the Bow's end
  43 (47); Hookshot / Clawshot 11-17, FAF 86.

Judgement calls (the "why" column has each): neutral air's window ends on Brawl's 27 (Melee's late kick stays out to 39, past its
own IASA 36, which the clock cannot give); the Spin Attack's shift. Gale Boomerang and the Bomb end as Melee's already. Weight is
104 in both.

Not measured yet (METHOD.md §2): jab 2 and 3, the forward smash's second swing, throws, the specials' air versions, a charged
Bow or Spin Attack.

Measured values: `measured/link.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 7 | 6 | 6 | Melee's |
| jab | active_end | 8 | 8 | 8 | same |
| jab | faf | 20 | 20 | 20 | same |
| ftilt | startup | 15 | 16 | 16 | Melee's |
| ftilt | active_end | 18 | 19 | 19 | Melee's |
| ftilt | faf | 40 | 40 | 40 | same |
| utilt | startup | 8 | 9 | 9 | Melee's |
| utilt | active_end | 12 | 15 | 15 | Melee's |
| utilt | faf | 36 | 30 | 30 | Melee's |
| dtilt | startup | 13 | 14 | 14 | Melee's |
| dtilt | active_end | 14 | 16 | 16 | Melee's |
| dtilt | faf | 32 | 32 | 32 | same |
| fsmash | startup | 15 | 15 | 15 | same |
| fsmash | active_end | 17 | 18 | 18 | Melee's |
| fsmash | faf | 49 | 50 | 50 | Melee's |
| usmash | startup | 10 | 11 | 11 | Melee's |
| usmash | active_end | 45 | 43 | 43 | Melee's |
| usmash | faf | 70 | 52 | 52 | Melee's |
| dsmash | startup | 9 | 9 | 9 | same |
| dsmash | active_end | 22 | 23 | 23 | Melee's |
| dsmash | faf | 50 | 42 | 42 | Melee's |
| dash_attack | startup | 8 | 7 | 7 | Melee's |
| dash_attack | active_end | 11 | 12 | 12 | Melee's |
| dash_attack | faf | 40 | 40 | 40 | same |
| grab | startup | 12 | 11 | 11 | Hookshot / Clawshot: Melee's (the same tether grab in both games) |
| grab | active_end | 19 | 17 | 17 | Melee's |
| grab | faf | 85 | 86 | 86 | Melee's |
| nair | startup | 7 | 4 | 4 | Melee's |
| nair | active_end | 27 | 39 | 27 | Brawl's: Melee's late kick stays out to 39, past its own IASA (36); on the clock a hitbox's removal must come before the end, so the window keeps Brawl's end from Melee's start (4-27) |
| nair | faf | 40 | 36 | 36 | Melee's |
| nair | landing | 9 | 15 | 15 | Melee's |
| fair | startup | 14 | 14 | 14 | same |
| fair | active_end | 27 | 33 | 33 | Melee's |
| fair | faf | 51 | 56 | 56 | Melee's |
| fair | landing | 10 | 15 | 15 | Melee's |
| bair | startup | 6 | 6 | 6 | same |
| bair | active_end | 23 | 23 | 23 | same |
| bair | faf | 31 | 30 | 30 | Melee's |
| bair | landing | 10 | 15 | 15 | Melee's |
| uair | startup | 11 | 5 | 5 | Melee's |
| uair | active_end | 40 | 49 | 49 | Melee's |
| uair | faf | 60 | 60 | 60 | same |
| uair | landing | 30 | 30 | 30 | same |
| dair | startup | 14 | 13 | 13 | Melee's |
| dair | active_end | 64 | 64 | 64 | same |
| dair | faf | 80 | 80 | 80 | same |
| dair | landing | 50 | 50 | 50 | same |
| neutral_b | faf | 47 | 43 | 43 | Bow (a tap: both games fire on tick 18): Melee's end, the firing subaction (0x1d0) at 1.17x; the charge is the held button's |
| side_b | faf | 46 | 46 | 46 | Boomerang / Gale Boomerang: same |
| up_b | shift | 0 | - | 3 | the earlier-hitbox shift (METHOD.md section 3), 3 frames on the spin's subaction (0x1db): Melee's first hit is on that subaction's first tick (8), which no clock can reach |
| up_b | startup | 11 | 8 | 8 | Spin Attack (grounded, a tap): Melee's, with the shift |
| up_b | active_end | 43 | 41 | 41 | Melee's |
| up_b | faf | 83 | 80 | 80 | Melee's: the grounded spin ends standing in both games, no helpless fall |
| down_b | faf | 40 | 40 | 40 | Bomb: same |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.2 | 0.2 | 0.2 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.2 | 1.2 | 1.2 | same |
| stopping_velocity | ground_friction | 0.064 | 0.1 | 0.1 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.3 | 1.3 | 1.3 | same |
| stopturn_deceleration | dash_accel_mul | 0.1197 | 0.1 | 0.1 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.328 | 1.3 | 1.3 | Melee's |
| jump_startup_time | jump_startup_time | 7 | 6 | 6 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.95 | 1 | 1 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.26 | 2.5 | 2.5 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.2 | 1.2 | 1.2 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.582 | 1.5 | 1.5 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.9 | 0.88 | 0.88 | Melee's |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 1 | 1 | 1 | same |
| gravity | gravity | 0.089 | 0.11 | 0.11 | Melee's |
| terminal_velocity | terminal_velocity | 1.6 | 2.13 | 2.13 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.666 | 3 | 3 | Melee's |
| air_mobility | air_drift_stick_mul | 0.04 | 0.04 | 0.04 | same |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.8084 | 1 | 1 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0038 | 0.005 | 0.005 | Melee's |
| weight | weight | 104 | 104 | 104 | same |
