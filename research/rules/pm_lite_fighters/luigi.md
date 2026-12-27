# Luigi (PM-lite)

Brawl's Luigi keeps Melee's moveset; Brawl made him floatier and gave him more air control, and lengthened his dash attack.
Biggest changes:

* **Movement is Melee's**: gravity 0.065 -> 0.069, fall speed 1.22 -> 1.6, fast fall 1.708 -> 2.0, jump squat 5 -> 4 ticks, a
  lower short hop (hop speed 1.645 -> 1.4), much less air acceleration (0.075 -> 0.025 per tick with the stick, and Melee's
  0.015 base), air speed 0.733 -> 0.68, traction 0.022 -> 0.025 (still the slipperiest). Run, fall, fast-fall and air speed
  play as Melee's and so do the full and short hop heights (42.95 and 14.91, with the pack's `rule.physics.takeoff_gravity` 0;
  frontend_pmlcheck).
* **Aerial landing lag is Melee's**: nair 10 -> 15, fair 22 -> 25, bair 12 -> 15, uair 12 -> 15, dair 12 -> 18.
* **Dash attack** is Melee's length: hits 4-37 (Brawl's 4-50), FAF 69 -> 59.
* **Tilts**: forward tilt 4-8 (Brawl's 5-10), FAF 32; up tilt 4-12 (Brawl's 5-10).
* **Aerials**: forward air FAF 24 -> 33 (Melee's has no early interrupt), back air out to 17 and FAF 37 -> 29, up air's hitbox
  ends on 7 (Brawl's 11).
* **Specials**: Fireball ends on 47 (Brawl's interrupt at 41); Luigi Cyclone a tick sooner (6-43, FAF 80).
  Super Jump Punch keeps Brawl's window (6-21 for Melee's 5-23): its end is its first subaction's end, out of the clock's reach.

Judgement calls (the "why" column has each): Green Missile keeps Brawl's flight (its length is the special's own code: the
charge, the distance); Super Jump Punch's window (above) and its end (a helpless fall). The
Cyclone's rise from mashing B is not measured. Weight is Melee's 100 (Brawl 97).

Not measured yet (METHOD.md §2): jab 2 and 3, throws, the specials' air versions, a charged or misfired Green Missile.

Measured values: `measured/luigi.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 2 | 2 | 2 | same |
| jab | active_end | 3 | 3 | 3 | same |
| jab | faf | 16 | 16 | 16 | same |
| ftilt | startup | 5 | 4 | 4 | Melee's |
| ftilt | active_end | 10 | 8 | 8 | Melee's |
| ftilt | faf | 33 | 32 | 32 | Melee's |
| utilt | startup | 5 | 4 | 4 | Melee's |
| utilt | active_end | 10 | 12 | 12 | Melee's |
| utilt | faf | 30 | 30 | 30 | same |
| dtilt | startup | 5 | 5 | 5 | same |
| dtilt | active_end | 8 | 8 | 8 | same |
| dtilt | faf | 35 | 35 | 35 | same |
| fsmash | startup | 12 | 12 | 12 | same |
| fsmash | active_end | 13 | 13 | 13 | same |
| fsmash | faf | 42 | 42 | 42 | same |
| usmash | startup | 9 | 9 | 9 | same |
| usmash | active_end | 13 | 11 | 11 | Melee's |
| usmash | faf | 40 | 40 | 40 | same |
| dsmash | startup | 5 | 5 | 5 | same |
| dsmash | active_end | 15 | 15 | 15 | same |
| dsmash | faf | 38 | 38 | 38 | same |
| dash_attack | startup | 4 | 4 | 4 | same |
| dash_attack | active_end | 50 | 37 | 37 | Melee's: the same flurry of punches in both games, Brawl's runs 13 ticks longer |
| dash_attack | faf | 69 | 59 | 59 | Melee's |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 3 | 3 | 3 | same |
| nair | active_end | 31 | 31 | 31 | same |
| nair | faf | 46 | 46 | 46 | same |
| nair | landing | 10 | 15 | 15 | Melee's |
| fair | startup | 7 | 7 | 7 | same |
| fair | active_end | 10 | 10 | 10 | same |
| fair | faf | 24 | 33 | 33 | Melee's (Melee's Chop Chop allows no interrupt before 33, Brawl's from 24) |
| fair | landing | 22 | 25 | 25 | Melee's |
| bair | startup | 6 | 6 | 6 | same |
| bair | active_end | 16 | 17 | 17 | Melee's |
| bair | faf | 37 | 29 | 29 | Melee's |
| bair | landing | 12 | 15 | 15 | Melee's |
| uair | startup | 5 | 5 | 5 | same |
| uair | active_end | 11 | 7 | 7 | Melee's |
| uair | faf | 30 | 30 | 30 | same |
| uair | landing | 12 | 15 | 15 | Melee's |
| dair | startup | 10 | 10 | 10 | same |
| dair | active_end | 14 | 14 | 14 | same |
| dair | faf | 29 | 29 | 29 | same |
| dair | landing | 12 | 18 | 18 | Melee's |
| neutral_b | faf | 41 | 47 | 47 | Fireball: Melee's (Melee's ends on 47 with no early interrupt; Brawl's interrupt comes on 41) |
| side_b | startup | 22 | 22 | 22 | Green Missile: same |
| side_b | active_end | 54 | 57 | 54 | Brawl's: the flight's length is the special's own code (the charge, the distance until it stops); left |
| side_b | faf | 96 | 99 | 96 | Brawl's: the landing after the flight (above); left |
| up_b | startup | 6 | 5 | 6 | Super Jump Punch: Brawl's, a tick after Melee's 5: the hit window ends with its first subaction (0x1dc's frame 0 ends it), so the clock cannot start it a tick sooner and end it two later in the same subaction (METHOD.md section 3); left |
| up_b | active_end | 21 | 23 | 21 | Brawl's (above): two ticks before Melee's 23 |
| up_b | faf | 141 | 102 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| down_b | startup | 7 | 6 | 6 | Luigi Cyclone: Melee's (one tick sooner; the rise from mashing B is the special's own code and not measured) |
| down_b | active_end | 44 | 43 | 43 | Melee's |
| down_b | faf | 81 | 80 | 80 | Melee's |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.1 | 0.1 | 0.1 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.08 | 1.1 | 1.1 | Melee's |
| stopping_velocity | ground_friction | 0.022 | 0.025 | 0.025 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.28 | 1.3 | 1.3 | Melee's |
| stopturn_deceleration | dash_accel_mul | 0.0786 | 0.06 | 0.06 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.34 | 1.34 | 1.34 | same |
| jump_startup_time | jump_startup_time | 5 | 4 | 4 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.78 | 0.8 | 0.8 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.35 | 2.4 | 2.4 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 0.75 | 0.75 | 0.75 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.645 | 1.4 | 1.4 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.9 | 0.9 | 0.9 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.065 | 0.069 | 0.069 | Melee's |
| terminal_velocity | terminal_velocity | 1.22 | 1.6 | 1.6 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.708 | 2 | 2 | Melee's |
| air_mobility | air_drift_stick_mul | 0.075 | 0.025 | 0.025 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0 | 0.015 | 0.015 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.7332 | 0.68 | 0.68 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0075 | 0.01 | 0.01 | Melee's |
| weight | weight | 97 | 100 | 100 | Melee's (the player, 2026-12-08: weights follow Melee) |
