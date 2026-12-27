# Falco (PM-lite)

Wave B (METHOD.md). Brawl's Falco shares Melee's kicks but swapped several moves for new ones (wing attacks, a kicked
Reflector); he is much floatier. Biggest changes:

* **Movement is Melee's**: gravity 0.112 -> 0.17, fall speed 1.71 -> 3.1, fast fall 2.39 -> 3.5, jump speed 3.42 -> 4.1 (short
  hop 2.1 -> 1.9), run 1.43 -> 1.5, jump squat 6 -> 5 ticks, traction 0.065 -> 0.08. Fall, fast-fall and air speed and both hop
  heights (51.5 / 11.58) play as Melee's (frontend_pmlcheck). The run is not checked: with Melee's 1.5 Brawl's run closes on its top
  speed by a fraction of the gap a tick and is at 1.478 after 40 ticks (Brawl's own Falco does the same at his 1.432); that is the
  run's acceleration rule, not Falco's number (the "movement" row below).
* **Aerial landing lag is Melee's**: nair 9 -> 15, fair 33 -> 22, bair 15 -> 20, uair 15 -> 18, dair 12 -> 18.
* **The kicks Brawl kept play as Melee's**: jab's hitbox 2-3 (FAF 16), forward tilt 5-9, up smash 7-15, down smash 6-10, grab 7-8
  (FAF 31), forward air 6-45 (FAF 60 -> 53: the drill's hits spread over Melee's window), down air 5-24, up air's landing.
* **Fire Bird's** flight keeps its hitbox to the end (tick 64, Melee's; Brawl's comes off at 61). **Blaster** ends on Melee's
  tick 58.

Judgement calls (the "why" column has each). Left as Brawl's because Brawl's is a different move (METHOD.md section 9, the Fox bair
decision): up tilt (Flap Upper, two wing swings, for Melee's Back Kick), forward smash (Wing Edge, a wing chop, for Melee's
Roundhouse Kick), neutral air (Spinning Falco Chop, four hits, for Melee's sex kick; its landing lag is Melee's 15), the
Reflector (kicked away from him in Brawl, Melee's shine), and up air's startup (one flip kick; Melee's tick 8 is a tail whip
before the kick). Fire Bird's charge hits in Brawl (2% a loop) and not in Melee: a hitbox property, left. Falco Phantasm's
length is its own code. Weight is Melee's 80 (Brawl 82).

Not measured yet (METHOD.md §2): jab 2 and the rapid jab, throws, the specials' air versions.

Measured values: `measured/falco.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 2 | 2 | 2 | same |
| jab | active_end | 5 | 3 | 3 | Melee's |
| jab | faf | 17 | 16 | 16 | Melee's |
| ftilt | startup | 6 | 5 | 5 | Melee's |
| ftilt | active_end | 8 | 9 | 9 | Melee's |
| ftilt | faf | 27 | 27 | 27 | same |
| utilt | startup | 4 | 5 | 4 | Brawl's: Flap Upper (two wing swings overhead) is not Melee's Back Kick; a different move in each game, not retimed (METHOD.md section 9) |
| utilt | active_end | 16 | 11 | 16 | Brawl's: not retimed (above) |
| utilt | faf | 37 | 23 | 37 | Brawl's: not retimed (above) |
| dtilt | startup | 7 | 7 | 7 | same |
| dtilt | active_end | 9 | 9 | 9 | same |
| dtilt | faf | 28 | 28 | 28 | same |
| fsmash | startup | 16 | 12 | 16 | Brawl's: Wing Edge (a wing chop) is not Melee's Roundhouse Kick; a different move in each game, not retimed (METHOD.md section 9) |
| fsmash | active_end | 21 | 21 | 21 | same |
| fsmash | faf | 50 | 40 | 50 | Brawl's: not retimed (above) |
| usmash | startup | 8 | 7 | 7 | Melee's |
| usmash | active_end | 17 | 15 | 15 | Melee's |
| usmash | faf | 45 | 44 | 44 | Melee's |
| dsmash | startup | 7 | 6 | 6 | Melee's |
| dsmash | active_end | 9 | 10 | 10 | Melee's |
| dsmash | faf | 47 | 46 | 46 | Melee's |
| dash_attack | startup | 4 | 4 | 4 | same |
| dash_attack | active_end | 17 | 17 | 17 | same |
| dash_attack | faf | 36 | 36 | 36 | same |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 3 | 4 | 3 | Brawl's: Spinning Falco Chop (four wing hits) is not Melee's sex kick; a different move in each game, not retimed (METHOD.md section 9) |
| nair | active_end | 24 | 31 | 24 | Brawl's: not retimed (above) |
| nair | faf | 50 | 42 | 50 | Brawl's: not retimed (above) |
| nair | landing | 9 | 15 | 15 | Melee's (an attribute, the aerial's landing like the Fox bair's) |
| fair | startup | 6 | 6 | 6 | same |
| fair | active_end | 35 | 45 | 45 | Melee's: Beak Drill and Cyclone Kick are both a forward multi-hit drill, the same role |
| fair | faf | 60 | 53 | 53 | Melee's |
| fair | landing | 33 | 22 | 22 | Melee's |
| bair | startup | 4 | 4 | 4 | same |
| bair | active_end | 19 | 19 | 19 | same |
| bair | faf | 38 | 38 | 38 | same |
| bair | landing | 15 | 20 | 20 | Melee's |
| uair | startup | 10 | 8 | 10 | Brawl's: one flip kick; Melee's tick 8 is the tail whip before its kick, a hit Brawl's move does not have |
| uair | active_end | 14 | 14 | 14 | same |
| uair | faf | 36 | 36 | 36 | same |
| uair | landing | 15 | 18 | 18 | Melee's |
| dair | startup | 5 | 5 | 5 | same |
| dair | active_end | 21 | 24 | 24 | Melee's |
| dair | faf | 50 | 50 | 50 | same |
| dair | landing | 12 | 18 | 18 | Melee's |
| neutral_b | faf | 57 | 58 | 58 | Blaster: Melee's end (the laser's own properties are the shot's, not a timing) |
| side_b | faf | 58 | 60 | 58 | Falco Phantasm: its length is the special's own code (the distance, the B press that stops it); left |
| up_b | startup | 20 | 43 | 20 | Fire Bird: Brawl's charge hits (2% a loop), Melee's does not; a hitbox property, not a timing: left. Both launch on tick 43 |
| up_b | active_end | 61 | 64 | 64 | Melee's: the launch's hitbox lasts the whole flight (Brawl's comes off 3 ticks before it ends) |
| up_b | faf | 142 | 102 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| down_b | startup | 4 | 1 | 4 | Brawl's: Brawl's Reflector is kicked away from him (a thrown reflector), not Melee's shine; a different move in each game, not retimed (METHOD.md section 9) |
| down_b | active_end | 13 | 1 | 13 | Brawl's: not retimed (above) |
| down_b | faf | 52 | 4 | 52 | Brawl's: not retimed (above) |
| movement | run_speed | 1.4124 | 1.5 | - | not checked: with Melee's run speed (1.5) Brawl's run comes out at 1.478 after 40 ticks (1.492 after 90): Brawl's run closes on its top speed by a fraction of the gap a tick (ftStatusUniqProcessRun, `calc_walk_speed`), Melee's reaches it; a rule's business (the run's acceleration), not Falco's number. Brawl's own Falco does the same (1.412 for his 1.432) |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.2 | 0.2 | 0.2 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.28 | 1.4 | 1.4 | Melee's |
| stopping_velocity | ground_friction | 0.065 | 0.08 | 0.08 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.9 | 1.9 | 1.9 | same |
| stopturn_deceleration | dash_accel_mul | 0.112 | 0.1 | 0.1 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.432 | 1.5 | 1.5 | Melee's |
| jump_startup_time | jump_startup_time | 6 | 5 | 5 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.67 | 0.7 | 0.7 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 3.42 | 4.1 | 4.1 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.9 | 1 | 1 | Melee's |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.7 | 1.7 | 1.7 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 2.1 | 1.9 | 1.9 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.92 | 0.94 | 0.94 | Melee's |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.94 | 0.94 | 0.94 | same |
| gravity | gravity | 0.112 | 0.17 | 0.17 | Melee's |
| terminal_velocity | terminal_velocity | 1.708 | 3.1 | 3.1 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.3912 | 3.5 | 3.5 | Melee's |
| air_mobility | air_drift_stick_mul | 0.07 | 0.05 | 0.05 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.893 | 0.83 | 0.83 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.013 | 0.02 | 0.02 | Melee's |
| weight | weight | 82 | 80 | 80 | Melee's (the player, 2026-12-08: weights follow Melee) |
