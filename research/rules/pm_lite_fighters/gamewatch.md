# Mr. Game & Watch (PM-lite)

Brawl's Mr. Game & Watch keeps most of Melee's moveset (a new neutral air); Brawl made him floatier and lighter-landing. The file
and the pack entries are named by his kind, `gamewatch`. Biggest changes:

* **Movement is Melee's**: gravity 0.07505 -> 0.095, fall speed 1.24 -> 1.7, fast fall 1.736 -> 2.3, air speed 1.081 -> 1.0 with
  Melee's air acceleration (0.03 + 0.07 -> 0.03 + 0.02) and air friction (0.012 -> 0.016), jump squat 5 -> 4 ticks, jump speed
  2.07 -> 2.3, short hop 1.449 -> 1.4, run 1.553 -> 1.5, weight 75 -> 60. Every movement measure plays as Melee's
  (frontend_pmlcheck), the dashing hop's too.
* **The tilts are Melee's**: Lion 13-30 (Brawl 10-15), FAF 38 -> 42; Flagman from tick 9 (Brawl 13-21); Manhole 6-13 (6-15).
  Fire Attack starts on 13 (Brawl 17); Judge's hammer stays out to 29 (Brawl 23); Chef's pan a tick longer.
* **Aerial landing lag is Melee's**: fair 22 -> 25, bair 12 -> 18, uair 9 -> 15, dair 15 -> 20.

Judgement calls (the "why" column has each): the neutral air is a different move (Melee's Parachute, Brawl's Tropical Fish) and
stays Brawl's with its landing lag; Flagman's flag ends on 26, not Melee's 29 (Melee's flag stays out to the motion's end, Brawl's
script removes it 7 frames earlier, and the clock keeps the order); Fire keeps Brawl's rise and helpless fall (its own code).

Not measured yet (METHOD.md section 2): the jab chain, throws, the specials' air versions, Judge's nine numbers (one roll measured).

Measured values: `measured/gamewatch.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 4 | 4 | 4 | same |
| jab | active_end | 6 | 6 | 6 | same |
| jab | faf | 16 | 16 | 16 | same |
| ftilt | startup | 10 | 13 | 13 | Melee's: Lion comes 3 ticks later and stays out to tick 30 (Brawl 10-15) |
| ftilt | active_end | 15 | 30 | 30 | Melee's |
| ftilt | faf | 38 | 42 | 42 | Melee's |
| utilt | startup | 13 | 9 | 9 | Melee's: Flagman's flag comes out on tick 9 (Brawl 13) |
| utilt | active_end | 21 | 29 | 26 | Melee's 29 is out of reach: Melee's flag stays out to the motion's end (FAF 30), Brawl's script removes it 7 frames before its end, and the clock keeps the order; 26 leaves those 7 frames 3 ticks (at about 2.3x) |
| utilt | faf | 30 | 30 | 30 | same |
| dtilt | startup | 6 | 6 | 6 | same |
| dtilt | active_end | 15 | 13 | 13 | Melee's |
| dtilt | faf | 26 | 26 | 26 | same |
| fsmash | startup | 17 | 13 | 13 | Melee's |
| fsmash | active_end | 34 | 33 | 33 | Melee's |
| fsmash | faf | 43 | 42 | 42 | Melee's |
| usmash | startup | 24 | 24 | 24 | same |
| usmash | active_end | 28 | 28 | 28 | same |
| usmash | faf | 39 | 40 | 40 | Melee's |
| dsmash | startup | 15 | 15 | 15 | same |
| dsmash | active_end | 19 | 19 | 19 | same |
| dsmash | faf | 34 | 35 | 35 | Melee's |
| dash_attack | startup | 6 | 6 | 6 | same |
| dash_attack | active_end | 29 | 29 | 29 | same |
| dash_attack | faf | 38 | 38 | 38 | same |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 7 | 20 | 7 | a different move: Melee's is Parachute, Brawl's Tropical Fish; left as Brawl's (METHOD.md section 9) |
| nair | active_end | 25 | 29 | 25 | left (above) |
| nair | faf | 35 | 45 | 35 | left (above) |
| nair | landing | 9 | 15 | 9 | left (above): the landing lag goes with the move |
| fair | startup | 10 | 10 | 10 | same |
| fair | active_end | 32 | 32 | 32 | same |
| fair | faf | 45 | 45 | 45 | same |
| fair | landing | 22 | 25 | 25 | Melee's |
| bair | startup | 10 | 10 | 10 | same |
| bair | active_end | 22 | 21 | 21 | Melee's |
| bair | faf | 40 | 40 | 40 | same |
| bair | landing | 12 | 18 | 18 | Melee's |
| uair | startup | 6 | 7 | 7 | Melee's |
| uair | active_end | 22 | 22 | 22 | same |
| uair | faf | 40 | 40 | 40 | same |
| uair | landing | 9 | 15 | 15 | Melee's |
| dair | startup | 12 | 12 | 12 | same |
| dair | active_end | 38 | 38 | 38 | same |
| dair | faf | 50 | 50 | 50 | same |
| dair | landing | 15 | 20 | 20 | Melee's |
| neutral_b | startup | 18 | 18 | 18 | same |
| neutral_b | active_end | 20 | 21 | 21 | Melee's |
| neutral_b | faf | 50 | 50 | 50 | same |
| side_b | startup | 16 | 16 | 16 | same |
| side_b | active_end | 23 | 29 | 29 | Judge: Melee's (the hammer's hitbox stays out to 29, Brawl 23) |
| side_b | faf | 50 | 50 | 50 | same |
| up_b | startup | 2 | 1 | 2 | Fire: the rise is the special's own code and the end a helpless fall; the hit 1 tick later than Melee's; left |
| up_b | active_end | 29 | 37 | 29 | left (above) |
| up_b | faf | 149 | 84 | - | not checked: the end is the helpless fall and its landing (a rule's business); left |
| down_b | faf | 50 | 50 | 50 | same |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.1 | 0.1 | 0.1 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.1 | 1.1 | 1.1 | same |
| stopping_velocity | ground_friction | 0.06 | 0.06 | 0.06 | same |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.5 | 1.5 | 1.5 | same |
| stopturn_deceleration | dash_accel_mul | 0.0823 | 0.06 | 0.06 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.553 | 1.5 | 1.5 | Melee's |
| jump_startup_time | jump_startup_time | 5 | 4 | 4 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.95 | 1 | 1 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.07 | 2.3 | 2.3 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.5 | 1.5 | 1.5 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.449 | 1.4 | 1.4 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1 | 1 | 1 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.07505 | 0.095 | 0.095 | Melee's |
| terminal_velocity | terminal_velocity | 1.24 | 1.7 | 1.7 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.736 | 2.3 | 2.3 | Melee's |
| air_mobility | air_drift_stick_mul | 0.03 | 0.03 | 0.03 | same |
| air_stopping_mobility | aerial_drift_base | 0.07 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 1.081 | 1 | 1 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.012 | 0.016 | 0.016 | Melee's |
| weight | weight | 75 | 60 | 60 | Melee's (the player, 2026-12-08: weights follow Melee) |
