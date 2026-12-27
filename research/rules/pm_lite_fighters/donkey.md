# Donkey Kong (PM-lite)

Brawl's Donkey Kong keeps Melee's moveset on almost Melee's frames; Brawl made him much floatier, with more air control. Biggest
changes:

* **Movement is Melee's**: gravity 0.081 -> 0.1, fall speed 1.58 -> 2.4, fast fall 2.212 -> 2.96, jump squat 6 -> 5 ticks, a
  higher full hop and a lower short hop (jump speed 2.45 -> 2.7, hop 1.715 -> 1.6), much less air acceleration (0.05 -> 0.02 per
  tick with the stick), air speed 1.081 -> 1.0, more traction (0.0529 -> 0.08), run 1.622 -> 1.6, air jump 0.94 -> 0.91. Run, fall,
  fast-fall and air speed play as Melee's and so do the full and short hop heights (37.8 and 13.6, with the pack's
  `rule.physics.takeoff_gravity` 0; frontend_pmlcheck).
* **Aerial landing lag is Melee's**: nair 15 -> 20, uair 22 -> 25 (fair 30, bair 15, dair 31 the same).
* **Up smash** ends on 54 (Brawl's 50). Up tilt starts on 6 (Brawl's 5), FAF 40; down smash's, back air's and up air's windows a
  tick shorter (13, 15, 8); grab FAF 31.
* **Spinning Kong** (grounded): its hits stay out to 58 as Melee's (Brawl's 56); it still ends on 85.

Judgement calls (the "why" column has each): Spinning Kong's first hit stays Brawl's 19 (Brawl's grounded spin has no startup
hit; Melee's 12% one on tick 3 is a hit Brawl does not have); the 25-tick slide is not checked (the run's speed at the release
follows Brawl's run motion). Giant Punch, Headbutt and Hand Slap are the same. Weight is Melee's 114 (Brawl 116).

Not measured yet (METHOD.md §2): jab 2, throws, the specials' air versions, a charged Giant Punch.

Measured values: `measured/donkey.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 5 | 5 | 5 | same |
| jab | active_end | 7 | 7 | 7 | same |
| jab | faf | 25 | 25 | 25 | same |
| ftilt | startup | 8 | 8 | 8 | same |
| ftilt | active_end | 11 | 11 | 11 | same |
| ftilt | faf | 34 | 34 | 34 | same |
| utilt | startup | 5 | 6 | 6 | Melee's |
| utilt | active_end | 11 | 11 | 11 | same |
| utilt | faf | 39 | 40 | 40 | Melee's |
| dtilt | startup | 6 | 6 | 6 | same |
| dtilt | active_end | 9 | 9 | 9 | same |
| dtilt | faf | 23 | 23 | 23 | same |
| fsmash | startup | 22 | 22 | 22 | same |
| fsmash | active_end | 23 | 23 | 23 | same |
| fsmash | faf | 55 | 55 | 55 | same |
| usmash | startup | 14 | 14 | 14 | same |
| usmash | active_end | 16 | 16 | 16 | same |
| usmash | faf | 50 | 54 | 54 | Melee's |
| dsmash | startup | 10 | 10 | 10 | same |
| dsmash | active_end | 14 | 13 | 13 | Melee's |
| dsmash | faf | 56 | 56 | 56 | same |
| dash_attack | startup | 9 | 9 | 9 | same |
| dash_attack | active_end | 20 | 20 | 20 | same |
| dash_attack | faf | 55 | 55 | 55 | same |
| grab | startup | 8 | 8 | 8 | same |
| grab | active_end | 9 | 9 | 9 | same |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 10 | 10 | 10 | same |
| nair | active_end | 26 | 26 | 26 | same |
| nair | faf | 39 | 39 | 39 | same |
| nair | landing | 15 | 20 | 20 | Melee's |
| fair | startup | 25 | 25 | 25 | same |
| fair | active_end | 29 | 29 | 29 | same |
| fair | faf | 60 | 60 | 60 | same |
| fair | landing | 30 | 30 | 30 | same |
| bair | startup | 7 | 7 | 7 | same |
| bair | active_end | 16 | 15 | 15 | Melee's |
| bair | faf | 32 | 32 | 32 | same |
| bair | landing | 15 | 15 | 15 | same |
| uair | startup | 6 | 6 | 6 | same |
| uair | active_end | 9 | 8 | 8 | Melee's |
| uair | faf | 38 | 38 | 38 | same |
| uair | landing | 22 | 25 | 25 | Melee's |
| dair | startup | 18 | 18 | 18 | same |
| dair | active_end | 23 | 23 | 23 | same |
| dair | faf | 55 | 55 | 55 | same |
| dair | landing | 31 | 31 | 31 | same |
| neutral_b | faf | 128 | 128 | 128 | Giant Punch (uncharged): same |
| side_b | startup | 20 | 20 | 20 | Headbutt: same |
| side_b | active_end | 21 | 21 | 21 | same |
| side_b | faf | 60 | 60 | 60 | same |
| up_b | startup | 19 | 3 | 19 | Spinning Kong: Brawl's: Brawl's grounded spin has no startup hit (Melee's 12% on tick 3); its first hit is the loop's on 19, a different first hit; left |
| up_b | active_end | 56 | 58 | 58 | Melee's: the loop's hits stay out to 58, the end stays at 85 |
| up_b | faf | 85 | 85 | 85 | same |
| down_b | startup | 19 | 19 | 19 | Hand Slap: same |
| down_b | active_end | 31 | 31 | 31 | same |
| down_b | faf | 61 | 61 | 61 | same |
| movement | slide25 | 24.4359 | 15.2 | - | not checked: with Melee's attributes the run let go slides 15.44 in 20 ticks (Melee 15.20 in 19, +1.6%): the slide starts from the run's speed on the release tick, and Brawl's run speed follows its run motion (calc_walk_speed; the run_speed measure is its loop mean, 1.6004), so the start speed is the motion's phase, not the attribute; a rule's business (the 6-tick slide from the dash is Melee's exactly) |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.1 | 0.1 | 0.1 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.2 | 1.2 | 1.2 | same |
| stopping_velocity | ground_friction | 0.0529 | 0.08 | 0.08 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.6 | 1.6 | 1.6 | same |
| stopturn_deceleration | dash_accel_mul | 0.0667 | 0.05 | 0.05 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.622 | 1.6 | 1.6 | Melee's |
| jump_startup_time | jump_startup_time | 6 | 5 | 5 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.95 | 1 | 1 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.45 | 2.7 | 2.7 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.6 | 1.6 | 1.6 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.715 | 1.6 | 1.6 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.94 | 0.91 | 0.91 | Melee's |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 1 | 1 | 1 | same |
| gravity | gravity | 0.081 | 0.1 | 0.1 | Melee's |
| terminal_velocity | terminal_velocity | 1.58 | 2.4 | 2.4 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.212 | 2.96 | 2.96 | Melee's |
| air_mobility | air_drift_stick_mul | 0.05 | 0.02 | 0.02 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 1.081 | 1 | 1 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.015 | 0.02 | 0.02 | Melee's |
| weight | weight | 116 | 114 | 114 | Melee's (the player, 2026-12-08: weights follow Melee) |
