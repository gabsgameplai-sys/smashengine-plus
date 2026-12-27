# Yoshi (PM-lite)

Brawl's Yoshi keeps Melee's moveset on almost Melee's frames; Brawl made him floatier and slower to fall, with more air control,
and gave his aerials less landing lag. Biggest changes:

* **Movement is Melee's**: gravity 0.07347 -> 0.093, fall speed 1.29 -> 1.93, fast fall 1.806 -> 2.93, jump squat 6 -> 5 ticks,
  a lower full hop and a higher short hop (jump speed 2.34 -> 2.5, hop 1.638 -> 1.8, with the heavier gravity), much less air
  acceleration (0.07 -> 0.028 per tick with the stick), air speed 1.316 -> 1.2, more traction (0.0426 -> 0.06), run 1.68 -> 1.6.
  Run, fall, fast-fall and air speed play as Melee's and so do the full and short hop heights (34.86 and 18.33, with the pack's
  `rule.physics.takeoff_gravity` 0; frontend_pmlcheck).
* **Aerial landing lag is Melee's**: nair 9 -> 15, fair 16 -> 21, bair 9 -> 15, uair 14 -> 19, dair 24 -> 26.
* **Forward smash** ends on 44 (Brawl's 50), **up smash** on 40 (43). **Grab** (the tongue) 18-23, FAF 80 (Brawl's 17-27, 63).
  Down air (Flutter Kick) 18-44 (Brawl's 16-40); nair stays out to 33, up tilt 8-12, back air FAF 38.
* **Yoshi Bomb** (grounded) ends on 76 (Brawl's 75).

Judgement calls (the "why" column has each): Yoshi Bomb's first hit stays Brawl's 7 (the hop's hit is Brawl-only; Melee's first
hit is the drop's); Egg Roll keeps Brawl's (its length is the roll's own code); Egg Lay and Egg Throw are the same. Weight is
Melee's 108 (Brawl 107).

Not measured yet (METHOD.md §2): jab 2, throws, the specials' air versions.

Measured values: `measured/yoshi.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 3 | 3 | 3 | same |
| jab | active_end | 5 | 5 | 5 | same |
| jab | faf | 18 | 18 | 18 | same |
| ftilt | startup | 6 | 6 | 6 | same |
| ftilt | active_end | 8 | 8 | 8 | same |
| ftilt | faf | 30 | 30 | 30 | same |
| utilt | startup | 7 | 8 | 8 | Melee's |
| utilt | active_end | 11 | 12 | 12 | Melee's |
| utilt | faf | 30 | 30 | 30 | same |
| dtilt | startup | 8 | 8 | 8 | same |
| dtilt | active_end | 10 | 10 | 10 | same |
| dtilt | faf | 24 | 24 | 24 | same |
| fsmash | startup | 14 | 14 | 14 | same |
| fsmash | active_end | 16 | 16 | 16 | same |
| fsmash | faf | 50 | 44 | 44 | Melee's |
| usmash | startup | 11 | 11 | 11 | same |
| usmash | active_end | 16 | 15 | 15 | Melee's |
| usmash | faf | 43 | 40 | 40 | Melee's |
| dsmash | startup | 6 | 6 | 6 | same |
| dsmash | active_end | 23 | 22 | 22 | Melee's |
| dsmash | faf | 50 | 50 | 50 | same |
| dash_attack | startup | 10 | 10 | 10 | same |
| dash_attack | active_end | 23 | 23 | 23 | same |
| dash_attack | faf | 42 | 42 | 42 | same |
| grab | startup | 17 | 18 | 18 | Melee's: the same tongue grab in both games |
| grab | active_end | 27 | 23 | 23 | Melee's |
| grab | faf | 63 | 80 | 80 | Melee's |
| nair | startup | 3 | 3 | 3 | same |
| nair | active_end | 31 | 33 | 33 | Melee's |
| nair | faf | 45 | 45 | 45 | same |
| nair | landing | 9 | 15 | 15 | Melee's |
| fair | startup | 19 | 19 | 19 | same |
| fair | active_end | 21 | 21 | 21 | same |
| fair | faf | 44 | 44 | 44 | same |
| fair | landing | 16 | 21 | 21 | Melee's |
| bair | startup | 10 | 10 | 10 | same |
| bair | active_end | 30 | 30 | 30 | same |
| bair | faf | 40 | 38 | 38 | Melee's |
| bair | landing | 9 | 15 | 15 | Melee's |
| uair | startup | 5 | 5 | 5 | same |
| uair | active_end | 6 | 6 | 6 | same |
| uair | faf | 39 | 39 | 39 | same |
| uair | landing | 14 | 19 | 19 | Melee's |
| dair | startup | 16 | 18 | 18 | Melee's |
| dair | active_end | 40 | 44 | 44 | Melee's |
| dair | faf | 53 | 53 | 53 | same |
| dair | landing | 24 | 26 | 26 | Melee's |
| neutral_b | startup | 17 | 17 | 17 | Egg Lay: same |
| neutral_b | active_end | 21 | 21 | 21 | same |
| neutral_b | faf | 40 | 40 | 40 | same |
| side_b | startup | 24 | 34 | 24 | Egg Roll: Brawl's: the roll's length is its own code (a held direction; here it rolls off the stage, so there is no end to measure); left |
| side_b | active_end | 151 | 154 | 151 | Brawl's (above) |
| up_b | faf | 55 | 55 | 55 | Egg Throw: same |
| down_b | startup | 7 | 27 | 7 | Yoshi Bomb: Brawl's: Brawl's first hit is the hop (4%, Brawl-only); Melee's first hits on the drop (27); left |
| down_b | active_end | 35 | 35 | 35 | same |
| down_b | faf | 75 | 76 | 76 | Melee's: the landing ends a tick later |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.16 | 0.16 | 0.16 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.15 | 1.15 | 1.15 | same |
| stopping_velocity | ground_friction | 0.0426 | 0.06 | 0.06 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.33 | 1.33 | 1.33 | same |
| stopturn_deceleration | dash_accel_mul | 0.096 | 0.08 | 0.08 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.68 | 1.6 | 1.6 | Melee's |
| jump_startup_time | jump_startup_time | 6 | 5 | 5 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.91 | 0.93 | 0.93 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.34 | 2.5 | 2.5 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.7 | 0.7 | 0.7 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.5 | 1.5 | 1.5 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.638 | 1.8 | 1.8 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1.3 | 1.3 | 1.3 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 1.2 | 1.2 | 1.2 | same |
| gravity | gravity | 0.07347 | 0.093 | 0.093 | Melee's |
| terminal_velocity | terminal_velocity | 1.29 | 1.93 | 1.93 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.806 | 2.93 | 2.93 | Melee's |
| air_mobility | air_drift_stick_mul | 0.07 | 0.028 | 0.028 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 1.316 | 1.2 | 1.2 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.00975 | 0.013 | 0.013 | Melee's |
| weight | weight | 107 | 108 | 108 | Melee's (the player, 2026-12-08: weights follow Melee) |
