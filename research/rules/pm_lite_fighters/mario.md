# Mario (PM-lite)

Brawl's Mario keeps most of Melee's moves on Melee-like frames; Brawl made him floatier, with faster air drift and a few
quicker moves. Biggest changes:

* **Movement is Melee's**: gravity 0.075 -> 0.095, fall speed 1.28 -> 1.7, fast fall 1.792 -> 2.3, jump squat 5 -> 4 ticks, a
  lower short hop (hop speed 1.554 -> 1.4), much less air acceleration (0.08 -> 0.025 per tick with the stick), air speed
  0.94 -> 0.86. Run, fall, fast-fall and air speed play as Melee's and so do the full and short hop heights (29.0 and 11.03,
  with the pack's `rule.physics.takeoff_gravity` 0; frontend_pmlcheck).
* **Aerial landing lag is Melee's**: nair 10 -> 16, fair 26 -> 21, bair 10 -> 15, uair 10 -> 15, dair 19 -> 23.
* **Forward smash** starts on Melee's tick 12 (Brawl's 15), hits 12-16, FAF 48 -> 42. **Forward tilt** ends like Melee's
  (FAF 25 -> 33: Melee's has no early interrupt). **Back air** stays out to 17 and ends on 29 (Brawl's 13, 34).
* **Down air** comes on Melee's tick 10 (Brawl's 5) and stays out to 29: Brawl's Mario Tornado and Melee's Drill Kick are both
  a spinning multi-hit with a landing hit, the same role, so it takes Melee's frames. Forward air (the meteor punch) starts on
  18 (Brawl's 16).

Judgement calls (the "why" column has each): down air (above). Super Jump Punch keeps Brawl's hit window (3-15 for Melee's
3-24): the rise is 38 ticks in both games, and stretching the window would slow the rise. F.L.U.D.D. is Brawl-only (Melee's
down special is Mario Tornado): left. Fireball and Cape are the same. Weight is Melee's 100 (Brawl 98).

Not measured yet (METHOD.md §2): jab 2 and 3, throws, the specials' air versions.

Measured values: `measured/mario.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 2 | 2 | 2 | same |
| jab | active_end | 3 | 3 | 3 | same |
| jab | faf | 16 | 16 | 16 | same |
| ftilt | startup | 5 | 5 | 5 | same |
| ftilt | active_end | 7 | 7 | 7 | same |
| ftilt | faf | 25 | 33 | 33 | Melee's |
| utilt | startup | 5 | 4 | 4 | Melee's |
| utilt | active_end | 11 | 12 | 12 | Melee's |
| utilt | faf | 30 | 30 | 30 | same |
| dtilt | startup | 5 | 5 | 5 | same |
| dtilt | active_end | 7 | 8 | 8 | Melee's |
| dtilt | faf | 35 | 35 | 35 | same |
| fsmash | startup | 15 | 12 | 12 | Melee's |
| fsmash | active_end | 17 | 16 | 16 | Melee's |
| fsmash | faf | 48 | 42 | 42 | Melee's |
| usmash | startup | 9 | 9 | 9 | same |
| usmash | active_end | 14 | 11 | 11 | Melee's |
| usmash | faf | 40 | 40 | 40 | same |
| dsmash | startup | 5 | 5 | 5 | same |
| dsmash | active_end | 14 | 14 | 14 | same |
| dsmash | faf | 38 | 38 | 38 | same |
| dash_attack | startup | 6 | 6 | 6 | same |
| dash_attack | active_end | 25 | 25 | 25 | same |
| dash_attack | faf | 38 | 38 | 38 | same |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 3 | 3 | 3 | same |
| nair | active_end | 29 | 32 | 32 | Melee's |
| nair | faf | 46 | 46 | 46 | same |
| nair | landing | 10 | 16 | 16 | Melee's |
| fair | startup | 16 | 18 | 18 | Melee's |
| fair | active_end | 21 | 22 | 22 | Melee's |
| fair | faf | 60 | 60 | 60 | same |
| fair | landing | 26 | 21 | 21 | Melee's |
| bair | startup | 6 | 6 | 6 | same |
| bair | active_end | 13 | 17 | 17 | Melee's |
| bair | faf | 34 | 29 | 29 | Melee's |
| bair | landing | 10 | 15 | 15 | Melee's |
| uair | startup | 4 | 4 | 4 | same |
| uair | active_end | 9 | 9 | 9 | same |
| uair | faf | 30 | 30 | 30 | same |
| uair | landing | 10 | 15 | 15 | Melee's |
| dair | startup | 5 | 10 | 10 | Melee's: Brawl's Mario Tornado and Melee's Drill Kick play the same role (a spinning multi-hit down air with a landing hit) |
| dair | active_end | 25 | 29 | 30 | Melee's 29 is a tick shorter than Brawl's window (5-25 moved to 10-29): the active frames at 1.05x would lose its one-frame hits (five loop hits and the last, each one frame on); 30 keeps them at rate 1, a tick past Melee's |
| dair | faf | 38 | 38 | 38 | same |
| dair | landing | 19 | 23 | 23 | Melee's |
| neutral_b | faf | 44 | 44 | 44 | Fireball: same |
| side_b | startup | 12 | 12 | 12 | Cape: same |
| side_b | active_end | 14 | 14 | 14 | same |
| side_b | faf | 36 | 36 | 36 | same |
| up_b | startup | 3 | 3 | 3 | Super Jump Punch: same |
| up_b | active_end | 15 | 24 | 15 | Brawl's: the rise is 38 ticks in both games (the helpless fall starts on tick 38); Melee's coin hits run on to 24, Brawl's stop at 15. Stretching the window would slow the rise past 38 ticks (a length of the special's own); left |
| up_b | faf | 101 | 87 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| down_b | startup | -1 | 8 | - | F.L.U.D.D.: Brawl-only (Melee's down special is Mario Tornado, a different move, now his down air's role); left |
| down_b | active_end | -1 | 39 | - | no hitbox on Mario (the water is an article); left |
| down_b | faf | 109 | 80 | 109 | Brawl's (above) |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.1 | 0.1 | 0.1 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.1 | 1.1 | 1.1 | same |
| stopping_velocity | ground_friction | 0.06 | 0.06 | 0.06 | same |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.5 | 1.5 | 1.5 | same |
| stopturn_deceleration | dash_accel_mul | 0.0998 | 0.06 | 0.06 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.5 | 1.5 | 1.5 | same |
| jump_startup_time | jump_startup_time | 5 | 4 | 4 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.95 | 1 | 1 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.22 | 2.3 | 2.3 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.3 | 1.5 | 1.5 | Melee's |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.554 | 1.4 | 1.4 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1 | 1 | 1 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.075 | 0.095 | 0.095 | Melee's |
| terminal_velocity | terminal_velocity | 1.28 | 1.7 | 1.7 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.792 | 2.3 | 2.3 | Melee's |
| air_mobility | air_drift_stick_mul | 0.08 | 0.025 | 0.025 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.94 | 0.86 | 0.86 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.01 | 0.016 | 0.016 | Melee's |
| weight | weight | 98 | 100 | 100 | Melee's (the player, 2026-12-08: weights follow Melee) |
