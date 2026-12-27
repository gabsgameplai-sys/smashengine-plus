# Fox (PM-lite)

The pilot fighter (METHOD.md). Brawl's Fox already has Melee's moveset; his numbers are slower and floatier. Biggest changes:

* **Movement is Melee's**: gravity 0.175 -> 0.23, fall speed 1.83 -> 2.8, fast fall 2.56 -> 3.4, run 2.08 -> 2.2, jump squat
  4 -> 3 ticks, traction 0.06 -> 0.08, a lower short hop (hop speed 2.485 -> 2.1). Run, fall, fast-fall and air speed now play as
  Melee's (frontend_pmlcheck), and so do the full and short hop heights (31.28 and 10.65) with the pack's
  `rule.physics.takeoff_gravity` 0 (Melee's first rising tick). The hops' air times come out 2 ticks shorter than Melee's (33 / 19
  for 35 / 21): the arc is Melee's tick for tick, but Melee's airborne ECB sits above his position and he lands 2 ticks after
  his position passes the floor, Brawl's lands as it reaches it (the ECB is not tuned, METHOD.md section 4).
* **The drag is Melee's** (the pack's `rule.dash.keep_speed`, `rule.jump.keep_speed`, `rule.friction.recheck` 1; METHOD.md
  section 5): a dash or run let go slides 29.2 units to rest as in Melee (Brawl's rules: 24.7 / 23.7), a dashing short hop
  leaves at 1.34 a tick (Melee 1.41, Brawl's clamp 0.81) and drifts 23.7 to its landing, with or without a nair (Melee 26.8 /
  25.8; before 13.9): the rest is the 2 shorter air ticks and Brawl's jump squat starting a tick late.
* **Aerial landing lag is Melee's** (nair 9 -> 15, fair 18 -> 22, bair 15 -> 20, uair 22 -> 18, dair 12 -> 18): with the
  pack's L-cancel that is Melee's L-cancelled lag, about half.
* **Up tilt and up smash end like Melee's**: up tilt 3-10, FAF 28 -> 5-11, FAF 23; up smash FAF 47 -> 42; down smash FAF 50 -> 46.
* **The aerials' hitboxes stay out as long as Melee's**: nair 4-25 -> 4-31, fair 7-33 -> 6-45 (FAF 50 -> 53); the
  frames between play slower to fill the window.
* **Back air** stays Brawl's (the player, 2026-12-08: a different move in each game); its landing lag is Melee's.
* **Reflector hits on its first tick** as Melee's shine does: its start's hitbox runs 2 frames earlier than its animation
  (the earlier-hitbox shift, METHOD.md section 3: no clock can put a frame-2 event on a subaction's first tick). It stays out until
  the start ends (ticks 1-3, Brawl's three ticks moved up); Melee's jump cancel out of the loop is a feature, not a timing: left.
* **Blaster** ends on Melee's tick 41 (Brawl's 39).

Judgement calls (the "why" column has each): the specials. Fox Illusion and Fire Fox keep Brawl's timing: their length is
their own code (a distance, a helpless fall). The Blaster's laser keeps Brawl's flinch (a property of the shot, not a timing).
The Reflector's active window and end (above). Weight is Melee's 75 (Brawl 80); the bair stays Brawl's (METHOD.md section 9).

Not measured yet (METHOD.md §2): jab 2 and the rapid jab, throws, the specials' air versions.

Measured values: `measured/fox.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 2 | 2 | 2 | same |
| jab | active_end | 2 | 3 | 3 | Melee's |
| jab | faf | 16 | 16 | 16 | same |
| ftilt | startup | 6 | 5 | 5 | Melee's |
| ftilt | active_end | 8 | 8 | 8 | same |
| ftilt | faf | 24 | 27 | 27 | Melee's |
| utilt | startup | 3 | 5 | 5 | Melee's |
| utilt | active_end | 10 | 11 | 11 | Melee's |
| utilt | faf | 28 | 23 | 23 | Melee's |
| dtilt | startup | 7 | 7 | 7 | same |
| dtilt | active_end | 9 | 9 | 9 | same |
| dtilt | faf | 28 | 28 | 28 | same |
| fsmash | startup | 13 | 12 | 12 | Melee's |
| fsmash | active_end | 18 | 22 | 22 | Melee's |
| fsmash | faf | 41 | 40 | 40 | Melee's |
| usmash | startup | 8 | 7 | 7 | Melee's |
| usmash | active_end | 15 | 17 | 17 | Melee's |
| usmash | faf | 47 | 42 | 42 | Melee's |
| dsmash | startup | 6 | 6 | 6 | same |
| dsmash | active_end | 10 | 10 | 10 | same |
| dsmash | faf | 50 | 46 | 46 | Melee's |
| dash_attack | startup | 4 | 4 | 4 | same |
| dash_attack | active_end | 15 | 17 | 17 | Melee's |
| dash_attack | faf | 36 | 36 | 36 | same |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 4 | 4 | 4 | same |
| nair | active_end | 25 | 31 | 31 | Melee's |
| nair | faf | 42 | 42 | 42 | same |
| nair | landing | 9 | 15 | 15 | Melee's |
| fair | startup | 7 | 6 | 6 | Melee's |
| fair | active_end | 33 | 45 | 45 | Melee's |
| fair | faf | 50 | 53 | 53 | Melee's |
| fair | landing | 18 | 22 | 22 | Melee's |
| bair | startup | 9 | 4 | 9 | Brawl's: a different move in each game, not retimed (the player, 2026-12-08) |
| bair | active_end | 11 | 19 | 11 | Brawl's: not retimed (above) |
| bair | faf | 49 | 38 | 49 | Brawl's: not retimed (above) |
| bair | landing | 15 | 20 | 20 | Melee's |
| uair | startup | 9 | 8 | 8 | Melee's |
| uair | active_end | 14 | 14 | 14 | same |
| uair | faf | 36 | 36 | 36 | same |
| uair | landing | 22 | 18 | 18 | Melee's |
| dair | startup | 5 | 5 | 5 | same |
| dair | active_end | 24 | 24 | 24 | same |
| dair | faf | 50 | 50 | 50 | same |
| dair | landing | 12 | 18 | 18 | Melee's |
| neutral_b | faf | 39 | 41 | 41 | Blaster: Melee's end (its laser's flinch, Brawl's, is the shot's own property, not a timing) |
| side_b | faf | 62 | 64 | 62 | Fox Illusion: its length is the special's own code (the distance, the B press that stops it); left |
| up_b | startup | 20 | 20 | 20 | Fire Fox: already Melee's |
| up_b | active_end | 72 | 72 | 72 | already Melee's |
| up_b | faf | 154 | 117 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| down_b | shift | 0 | - | 2 | Reflector: the earlier-hitbox shift (METHOD.md section 3), 2 frames on SpecialLwStart: its frame-2 hitbox comes on the first tick, which no clock can reach |
| down_b | startup | 3 | 1 | 1 | Melee's shine: hits on its first tick (with the shift) |
| down_b | active_end | 3 | 1 | 3 | Brawl's window moved up with the shift (ticks 1-3): the hitbox stays until SpecialLwStart ends; ending it on tick 1 would retime the start into the end subaction (and move the end 2 ticks sooner) |
| down_b | faf | 21 | 4 | 21 | Brawl's: Melee's 4 is the jump cancel out of the shine's loop, a feature rather than a timing; left |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.2 | 0.2 | 0.2 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.45 | 1.6 | 1.6 | Melee's |
| stopping_velocity | ground_friction | 0.06 | 0.08 | 0.08 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 2.1 | 1.9 | 1.9 | Melee's |
| stopturn_deceleration | dash_accel_mul | 0.1111 | 0.1 | 0.1 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 2.08 | 2.2 | 2.2 | Melee's |
| jump_startup_time | jump_startup_time | 4 | 3 | 3 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.68 | 0.72 | 0.72 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 3.55 | 3.68 | 3.68 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.83 | 0.83 | 0.83 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.7 | 1.7 | 1.7 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 2.485 | 2.1 | 2.1 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1.17 | 1.2 | 1.2 | Melee's |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.175 | 0.23 | 0.23 | Melee's |
| terminal_velocity | terminal_velocity | 1.831 | 2.8 | 2.8 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.5634 | 3.4 | 3.4 | Melee's |
| air_mobility | air_drift_stick_mul | 0.08 | 0.06 | 0.06 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.89 | 0.83 | 0.83 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.015 | 0.02 | 0.02 | Melee's |
| weight | weight | 80 | 75 | 75 | Melee's (the player, 2026-12-08: weights follow Melee) |
