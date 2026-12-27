# Sheik (PM-lite)

Wave B (METHOD.md). Brawl's Sheik keeps Melee's moves with Melee-like startups; Brawl gave her more end lag, a higher, slower
jump and a weaker fall. Biggest changes:

* **Movement is Melee's**: gravity 0.141 -> 0.12, fall speed 1.58 -> 2.13, fast fall 2.21 -> 3.0, jump speed 3.37 -> 2.8 (short
  hop 2.359 -> 2.14), run 1.92 -> 1.8, jump squat 4 -> 3 ticks, traction 0.06 -> 0.08, air acceleration 0.08 -> 0.04. Run, fall,
  fast-fall and air speed and both hop heights (34.08 / 20.16) play as Melee's (frontend_pmlcheck).
* **End lag is Melee's**: up smash FAF 53 -> 40, up tilt 36 -> 27, nair 49 -> 42, down air 55 -> 49, forward smash 51 -> 46, dash
  attack 41 -> 36, down smash 49 -> 46, up air 40 -> 37, jab 18 -> 16, down tilt 30 -> 28; forward tilt 22 -> 27 (Melee's is slower).
* **Aerial landing lag is Melee's**: nair, fair and bair 10 -> 16, uair 21 -> 24, dair 26 -> 20.
* **Hitboxes on Melee's ticks**: up air 4-15 -> 5-20, back air to 19, forward air to 7, dash attack 6-12, up smash 12-16, down
  smash 5-24, forward smash to 29, grab 7-8.

Judgement calls (the "why" column has each): up tilt's FAF is 27, a tick after Melee's 26 (its hitbox comes off on tick 25, and
the clock cannot reach the interrupt frame on the same tick). The specials are left as Brawl's: Needle Storm's length is its charge
(Brawl's runs to full, Melee's stops on release), Chain's is a held button and the stick, Vanish's is its travel and helpless fall
(and the measure saw no hitbox in Melee's), Transform only switches to Zelda. Weight is Melee's 90 (Brawl 85).

Not measured yet (METHOD.md §2): jab 2 and the rapid jab, throws, the specials' air versions.

Measured values: `measured/sheik.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 2 | 2 | 2 | same |
| jab | active_end | 3 | 3 | 3 | same |
| jab | faf | 18 | 16 | 16 | Melee's |
| ftilt | startup | 5 | 5 | 5 | same |
| ftilt | active_end | 10 | 10 | 10 | same |
| ftilt | faf | 22 | 27 | 27 | Melee's |
| utilt | startup | 5 | 5 | 5 | same |
| utilt | active_end | 24 | 24 | 24 | same |
| utilt | faf | 36 | 26 | 27 | a tick after Melee's: the hitbox comes off on tick 25 (Melee's window) and Brawl's clock needs a tick more to reach the interrupt frame (the generator cannot put two knots on one tick) |
| dtilt | startup | 5 | 5 | 5 | same |
| dtilt | active_end | 8 | 8 | 8 | same |
| dtilt | faf | 30 | 28 | 28 | Melee's |
| fsmash | startup | 12 | 12 | 12 | same |
| fsmash | active_end | 28 | 29 | 29 | Melee's |
| fsmash | faf | 51 | 46 | 46 | Melee's |
| usmash | startup | 11 | 12 | 12 | Melee's |
| usmash | active_end | 15 | 16 | 16 | Melee's |
| usmash | faf | 53 | 40 | 40 | Melee's |
| dsmash | startup | 4 | 5 | 5 | Melee's |
| dsmash | active_end | 23 | 24 | 24 | Melee's |
| dsmash | faf | 49 | 46 | 46 | Melee's |
| dash_attack | startup | 5 | 6 | 6 | Melee's |
| dash_attack | active_end | 11 | 12 | 12 | Melee's |
| dash_attack | faf | 41 | 36 | 36 | Melee's |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 3 | 3 | 3 | same |
| nair | active_end | 30 | 30 | 30 | same |
| nair | faf | 49 | 42 | 42 | Melee's |
| nair | landing | 10 | 16 | 16 | Melee's |
| fair | startup | 5 | 5 | 5 | same |
| fair | active_end | 8 | 7 | 7 | Melee's |
| fair | faf | 34 | 34 | 34 | same |
| fair | landing | 10 | 16 | 16 | Melee's |
| bair | startup | 4 | 4 | 4 | same |
| bair | active_end | 17 | 19 | 19 | Melee's |
| bair | faf | 38 | 38 | 38 | same |
| bair | landing | 10 | 16 | 16 | Melee's |
| uair | startup | 4 | 5 | 5 | Melee's: Drill and Vortex Form are both a spinning kick upward, the same role |
| uair | active_end | 15 | 20 | 20 | Melee's |
| uair | faf | 40 | 37 | 37 | Melee's |
| uair | landing | 21 | 24 | 24 | Melee's |
| dair | startup | 15 | 15 | 15 | same |
| dair | active_end | 33 | 33 | 33 | same |
| dair | faf | 55 | 49 | 49 | Melee's: Brawl's dive bounces off a hit, Melee's drops; the same downward kick, the same role |
| dair | landing | 26 | 20 | 20 | Melee's |
| neutral_b | faf | 105 | 48 | 105 | Needle Storm: its length is the charge's own code (Brawl's charge runs to full unless cancelled, Melee's stops on release); left |
| side_b | startup | 22 | 22 | 22 | Chain: same |
| side_b | active_end | 42 | 74 | 42 | Brawl's: the chain's length is a held button and the stick (the special's own code); left |
| side_b | faf | 76 | 85 | 76 | Brawl's: left (above) |
| up_b | startup | 55 | -1 | 55 | Vanish: Brawl's reappearing burst; the measure saw no hitbox in Melee's (-1). Its length is the special's own code (the travel); left |
| up_b | active_end | 56 | -1 | 56 | Brawl's: left (above) |
| up_b | faf | 135 | 99 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| movement | run_speed | 1.92 | 1.8 | - | not checked: with Melee's run speed (1.8) Brawl's run, measured as the mean over one loop of the run motion (calc_walk_speed follows the motion: PB-M-PML4's measure), comes out at 1.745; a rule's business (Brawl's run speed follows its motion), not Sheik's number, as Falco's and Jigglypuff's runs (added at the PM-lite merge, 2026-12-09) |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.2 | 0.2 | 0.2 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.3 | 1.2 | 1.2 | Melee's |
| stopping_velocity | ground_friction | 0.06 | 0.08 | 0.08 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.7 | 1.7 | 1.7 | same |
| stopturn_deceleration | dash_accel_mul | 0.1143 | 0.1 | 0.1 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.92 | 1.8 | 1.8 | Melee's |
| jump_startup_time | jump_startup_time | 4 | 3 | 3 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.76 | 0.8 | 0.8 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 3.37 | 2.8 | 2.8 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.4 | 1.4 | 1.4 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 2.359 | 2.14 | 2.14 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1.1 | 1.1 | 1.1 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 1 | 1 | 1 | same |
| gravity | gravity | 0.1409 | 0.12 | 0.12 | Melee's |
| terminal_velocity | terminal_velocity | 1.58 | 2.13 | 2.13 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.212 | 3 | 3 | Melee's |
| air_mobility | air_drift_stick_mul | 0.08 | 0.04 | 0.04 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.846 | 0.8 | 0.8 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.021 | 0.04 | 0.04 | Melee's |
| weight | weight | 85 | 90 | 90 | Melee's (the player, 2026-12-08: weights follow Melee) |
