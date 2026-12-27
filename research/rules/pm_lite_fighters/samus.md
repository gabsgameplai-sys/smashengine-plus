# Samus (PM-lite)

Brawl's Samus keeps Melee's moveset; Brawl made her floatier and slower to fall, with more air control, and added end lag to
several moves. Biggest changes:

* **Movement is Melee's**: gravity 0.058 -> 0.066, fall speed 1.07 -> 1.4, fast fall 1.498 -> 2.3, jump squat 4 -> 3 ticks, a
  higher short hop (hop speed 1.435 -> 1.7: Melee's Samus short-hops high), much less air acceleration (0.05 -> 0.0125 per tick
  with the stick), air speed 0.987 -> 0.89, run 1.445 -> 1.4. Run, fall, fast-fall and air speed play as Melee's and so do the
  full and short hop heights (34.46 and 22.75, with the pack's `rule.physics.takeoff_gravity` 0; frontend_pmlcheck).
* **Aerial landing lag is Melee's 15 for all five** (Brawl's 9, bair 12).
* **Down smash** hits on Melee's tick 6 (Brawl's 9) with the earlier-hitbox shift (3 frames), FAF 52 -> 45. **Up smash** keeps
  its window to 29 and ends on 58 (its first hit stays on Brawl's 11, a tick before Melee's). Up tilt 14-17, FAF 40 -> 35;
  forward tilt 6-8, FAF 30.
* **Aerials**: forward air starts on 4 (Brawl's 7), FAF 56 -> 50; neutral air stays out to 29 (Brawl's 24), FAF 46 -> 40; back air
  out to 12, FAF 37.
* **Grapple Beam** 18-36, FAF 95 (Brawl's 17-30, 94). **Missile** ends on 50 (Brawl's 60).

Judgement calls (the "why" column has each): up smash's first hit (above); Charge Shot keeps Brawl's (the charge's length is
the special's own code); the Missile's end (its launch comes sooner with it); Screw Attack keeps Brawl's timing (5-30 for Melee's
4-29): any motion-timing key on its subaction ends it on its second tick, an engine follow-up. Weight is Melee's 110 (Brawl 108).

Not measured yet (METHOD.md §2): jab 2, throws, the specials' air versions, the Super Missile, a charged shot from a held B.

Measured values: `measured/samus.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 3 | 3 | 3 | same |
| jab | active_end | 4 | 4 | 4 | same |
| jab | faf | 18 | 18 | 18 | same |
| ftilt | startup | 7 | 6 | 6 | Melee's |
| ftilt | active_end | 9 | 8 | 8 | Melee's |
| ftilt | faf | 32 | 30 | 30 | Melee's |
| utilt | startup | 15 | 14 | 14 | Melee's |
| utilt | active_end | 18 | 17 | 17 | Melee's |
| utilt | faf | 40 | 35 | 35 | Melee's |
| dtilt | startup | 6 | 6 | 6 | same |
| dtilt | active_end | 8 | 8 | 8 | same |
| dtilt | faf | 40 | 40 | 40 | same |
| fsmash | startup | 10 | 10 | 10 | same |
| fsmash | active_end | 11 | 13 | 13 | Melee's |
| fsmash | faf | 44 | 44 | 44 | same |
| usmash | startup | 11 | 12 | 11 | Brawl's, a tick before Melee's 12: the first hit is at frame 0 of the swing's subaction (0x5d), which always runs on its first tick (METHOD.md section 3); the window and end are Melee's |
| usmash | active_end | 28 | 29 | 29 | Melee's |
| usmash | faf | 57 | 58 | 58 | Melee's |
| dsmash | shift | 0 | - | 3 | the earlier-hitbox shift (METHOD.md section 3), 3 frames on the sweep's subaction (0x60): Melee's first hit is on the subaction's first tick (6), which no clock can reach |
| dsmash | startup | 9 | 6 | 6 | Melee's: the first hit on the sweep's first tick (with the shift) |
| dsmash | active_end | 19 | 16 | 16 | Melee's |
| dsmash | faf | 52 | 45 | 45 | Melee's |
| dash_attack | startup | 8 | 7 | 7 | Melee's |
| dash_attack | active_end | 16 | 16 | 16 | same |
| dash_attack | faf | 38 | 38 | 38 | same |
| grab | startup | 17 | 18 | 18 | Grapple Beam: Melee's (the same tether grab in both games) |
| grab | active_end | 30 | 36 | 36 | Melee's |
| grab | faf | 94 | 95 | 95 | Melee's |
| nair | startup | 5 | 5 | 5 | same |
| nair | active_end | 24 | 29 | 29 | Melee's |
| nair | faf | 46 | 40 | 40 | Melee's |
| nair | landing | 9 | 15 | 15 | Melee's |
| fair | startup | 7 | 4 | 4 | Melee's |
| fair | active_end | 31 | 31 | 31 | same |
| fair | faf | 56 | 50 | 50 | Melee's |
| fair | landing | 9 | 15 | 15 | Melee's |
| bair | startup | 9 | 9 | 9 | same |
| bair | active_end | 10 | 12 | 12 | Melee's |
| bair | faf | 40 | 37 | 37 | Melee's |
| bair | landing | 12 | 15 | 15 | Melee's |
| uair | startup | 5 | 5 | 5 | same |
| uair | active_end | 21 | 21 | 21 | same |
| uair | faf | 40 | 39 | 39 | Melee's |
| uair | landing | 9 | 15 | 15 | Melee's |
| dair | startup | 18 | 18 | 18 | same |
| dair | active_end | 22 | 22 | 22 | same |
| dair | faf | 49 | 49 | 49 | same |
| dair | landing | 9 | 15 | 15 | Melee's |
| neutral_b | faf | 146 | 141 | 146 | Charge Shot: Brawl's: the measure's tap charges it to full, and the charge's length is the special's own code (a held button); left |
| side_b | faf | 60 | 50 | 50 | Missile (the homing missile): Melee's end; the whole move plays at 1.18x, so the missile leaves sooner too |
| up_b | startup | 5 | 4 | 5 | Screw Attack: Brawl's, a tick after Melee's 4: any motion-timing key on its subaction (0x1d8) sends the grounded Screw Attack to Landing_Fall_Special on its second tick (found here, an engine follow-up), so it is left untimed |
| up_b | active_end | 30 | 29 | 30 | Brawl's (above), a tick after Melee's 29 |
| up_b | faf | 111 | 104 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| down_b | faf | 54 | 54 | 54 | Bomb: same |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.3 | 0.3 | 0.3 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.05 | 1 | 1 | Melee's |
| stopping_velocity | ground_friction | 0.0585 | 0.06 | 0.06 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.86 | 1.86 | 1.86 | same |
| stopturn_deceleration | dash_accel_mul | 0.12 | 0.1 | 0.1 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.445 | 1.4 | 1.4 | Melee's |
| jump_startup_time | jump_startup_time | 4 | 3 | 3 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.95 | 1 | 1 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.05 | 2.1 | 2.1 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.3 | 1.3 | 1.3 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.435 | 1.7 | 1.7 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.9 | 0.9 | 0.9 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.058 | 0.066 | 0.066 | Melee's |
| terminal_velocity | terminal_velocity | 1.07 | 1.4 | 1.4 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.498 | 2.3 | 2.3 | Melee's |
| air_mobility | air_drift_stick_mul | 0.05 | 0.0125 | 0.0125 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.04 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.987 | 0.89 | 0.89 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0075 | 0.01 | 0.01 | Melee's |
| weight | weight | 108 | 110 | 110 | Melee's (the player, 2026-12-08: weights follow Melee) |
