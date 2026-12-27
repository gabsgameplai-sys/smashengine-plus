# Zelda (PM-lite)

Wave B (METHOD.md). Brawl's Zelda keeps Melee's moveset and startups; Brawl gave her much more air control, a slipperier stop and
a faster run, and changed several moves' end lag. Biggest changes:

* **Movement is Melee's**: air acceleration 0.09 -> 0.038 per tick with the stick, gravity 0.067 -> 0.073, fall speed 1.13 -> 1.4,
  fast fall 1.582 -> 1.85, short hop 1.463 -> 1.6, run 1.224 -> 1.1, dash 1.25 -> 1.1, traction 0.054 -> 0.1. Run, fall, fast-fall
  and air speed, both hop heights (31.26 / 18.34) and the slides play as Melee's (frontend_pmlcheck).
* **End lag is Melee's**: up smash FAF 57 -> 51, down smash 40 -> 32, up tilt 48 -> 40, neutral air 50 -> 42, forward air 40 -> 36,
  back air 36 -> 33, forward tilt 40 -> 37; jab 24 -> 27 and down tilt 25 -> 30 (Melee's are longer).
* **Aerial landing lag is Melee's**: nair 12 -> 18, fair and bair 22 -> 18, uair 22 -> 25, dair 21 -> 24.
* **Windows**: down tilt 5-7 (Brawl's 5-11), down air 14-17 (14-24), neutral air to 27, up smash 5-34, down smash to 16.
* **Specials**: Nayru's Love 12-27 (13-28).

Judgement calls (the "why" column has each): Din's Fire keeps Brawl's end (its travel is the held button's); Farore's Wind keeps
Brawl's timing (a sooner vanish would move the whole warp; its distance and helpless fall are the special's own code). Transform
(down special) has no measure in either game. Weight is Melee's 90 (Brawl 85). Sheik is her own table (sheik.md).

Not measured yet (METHOD.md §2): throws, the specials' air versions, a held Din's Fire.

Measured values: `measured/zelda.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 11 | 11 | 11 | same |
| jab | active_end | 15 | 15 | 15 | same |
| jab | faf | 24 | 27 | 27 | Melee's |
| ftilt | startup | 12 | 12 | 12 | same |
| ftilt | active_end | 14 | 14 | 14 | same |
| ftilt | faf | 40 | 37 | 37 | Melee's |
| utilt | startup | 10 | 10 | 10 | same |
| utilt | active_end | 24 | 24 | 24 | same |
| utilt | faf | 48 | 40 | 40 | Melee's |
| dtilt | startup | 5 | 5 | 5 | same |
| dtilt | active_end | 11 | 7 | 7 | Melee's |
| dtilt | faf | 25 | 30 | 30 | Melee's |
| fsmash | startup | 16 | 16 | 16 | same |
| fsmash | active_end | 24 | 24 | 24 | same |
| fsmash | faf | 40 | 40 | 40 | same |
| usmash | startup | 6 | 5 | 5 | Melee's |
| usmash | active_end | 31 | 34 | 34 | Melee's |
| usmash | faf | 57 | 51 | 51 | Melee's |
| dsmash | startup | 4 | 4 | 4 | same |
| dsmash | active_end | 14 | 16 | 16 | Melee's |
| dsmash | faf | 40 | 32 | 32 | Melee's |
| dash_attack | startup | 6 | 6 | 6 | same |
| dash_attack | active_end | 13 | 13 | 13 | same |
| dash_attack | faf | 38 | 36 | 36 | Melee's |
| grab | startup | 12 | 12 | 12 | same |
| grab | active_end | 13 | 13 | 13 | same |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 6 | 6 | 6 | same |
| nair | active_end | 23 | 27 | 27 | Melee's |
| nair | faf | 50 | 42 | 42 | Melee's |
| nair | landing | 12 | 18 | 18 | Melee's |
| fair | startup | 8 | 8 | 8 | same |
| fair | active_end | 12 | 11 | 11 | Melee's |
| fair | faf | 40 | 36 | 36 | Melee's |
| fair | landing | 22 | 18 | 18 | Melee's |
| bair | startup | 5 | 5 | 5 | same |
| bair | active_end | 8 | 8 | 8 | same |
| bair | faf | 36 | 33 | 33 | Melee's |
| bair | landing | 22 | 18 | 18 | Melee's |
| uair | startup | 14 | 14 | 14 | same |
| uair | active_end | 16 | 16 | 16 | same |
| uair | faf | 55 | 55 | 55 | same |
| uair | landing | 22 | 25 | 25 | Melee's |
| dair | startup | 14 | 14 | 14 | same |
| dair | active_end | 24 | 17 | 17 | Melee's |
| dair | faf | 45 | 43 | 43 | Melee's |
| dair | landing | 21 | 24 | 24 | Melee's |
| neutral_b | startup | 13 | 12 | 12 | Nayru's Love: Melee's |
| neutral_b | active_end | 28 | 27 | 27 | Melee's |
| neutral_b | faf | 60 | 60 | 60 | same |
| side_b | faf | 57 | 78 | 57 | Din's Fire: Brawl's: the flame's travel is the held button's (the measure's tap) and its burst the special's own code; left |
| up_b | startup | 11 | 10 | 11 | Farore's Wind: Brawl's, a tick after Melee's 10: a sooner vanish would move the whole warp (the reappearance and its hit, Brawl's own: Melee's has none, its window is 10-11) a tick sooner too; the warp's distance and the helpless fall are the special's own code; left |
| up_b | active_end | 54 | 11 | 54 | Brawl's: the reappearance's hit (above) |
| up_b | faf | 172 | 146 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business); left |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.2 | 0.2 | 0.2 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 0.8 | 0.7 | 0.7 | Melee's |
| stopping_velocity | ground_friction | 0.054 | 0.1 | 0.1 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.25 | 1.1 | 1.1 | Melee's |
| stopturn_deceleration | dash_accel_mul | 0.1175 | 0.1 | 0.1 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.224 | 1.1 | 1.1 | Melee's |
| jump_startup_time | jump_startup_time | 6 | 6 | 6 | same |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.72 | 0.7 | 0.7 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.09 | 2.1 | 2.1 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.7 | 0.7 | 0.7 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.1 | 1.1 | 1.1 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.463 | 1.6 | 1.6 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.86 | 0.86 | 0.86 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.067 | 0.073 | 0.073 | Melee's |
| terminal_velocity | terminal_velocity | 1.13 | 1.4 | 1.4 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.582 | 1.85 | 1.85 | Melee's |
| air_mobility | air_drift_stick_mul | 0.09 | 0.038 | 0.038 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.01 | 0.01 | same |
| maximum_h_air_velocity | air_drift_max | 0.987 | 0.95 | 0.95 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.006 | 0.005 | 0.005 | Melee's |
| weight | weight | 85 | 90 | 90 | Melee's (the player, 2026-12-08: weights follow Melee) |
