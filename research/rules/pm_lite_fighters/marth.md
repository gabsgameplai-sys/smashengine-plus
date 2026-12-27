# Marth (PM-lite)

The second pilot fighter (METHOD.md). Brawl's Marth keeps Melee's moves with mostly Melee-like startups; Brawl added end lag
and made him floatier. Biggest changes:

* **Movement is Melee's**: gravity 0.067 -> 0.085, fall speed 1.5 -> 2.2, fast fall 2.1 -> 2.5, jump speed 2.16 -> 2.4,
  run 1.7 -> 1.8, jump squat 5 -> 4 ticks. Run, fall, fast-fall and air speed play as Melee's (frontend_pmlcheck).
* **End lag is Melee's**: dash attack FAF 50 -> 40 (startup 13 -> 12), up tilt 40 -> 32, forward air 34 -> 30, back air 40 -> 35,
  up smash 50 -> 46 (startup 12 -> 13), down smash 65 -> 62, Shield Breaker 53 -> 45 (startup 19 -> 16), jab 28 -> 26, down
  tilt 22 -> 20, forward smash 50 -> 48.
* **Aerial landing lag is Melee's**: nair, fair and uair 9 -> 15, bair 21 -> 24 (dair 32 in both).
* **Dancing Blade's first swing** starts on Melee's tick 6 (Brawl's 4).

* **Dolphin Slash's hitbox** ends on Melee's tick 10 (Brawl's 11); its end is the helpless fall and its landing, left (a rule's).
* **Hops are Melee's**: with the pack's `rule.physics.takeoff_gravity` 0 (Melee's first rising tick) his Melee jump speeds give
  Melee's full and short hop heights (frontend_pmlcheck).
* **The drag is Melee's** (the pack's drag rules, METHOD.md section 5): a dash or run let go slides 26.1 / 26.3 (Melee 26.1 /
  26.1; before 24.5 / 19.7), a dashing short hop leaves at 1.10 (Melee 1.15; before 0.90) and drifts 37.8 to its landing (Melee
  41.2, 42.2 with a nair; before 30.6): his short hop is 2 ticks shorter in the air (36 for 38).

Judgement calls: Dolphin Slash's end lag (the helpless fall, above); Counter is the same in both. Weight is 87 in both.

Not measured yet (METHOD.md §2): jab 2, Dancing Blade's later swings, throws, the specials' air versions, charged Shield
Breaker.

Measured values: `measured/marth.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 4 | 4 | 4 | same |
| jab | active_end | 7 | 7 | 7 | same |
| jab | faf | 28 | 26 | 26 | Melee's |
| ftilt | startup | 8 | 7 | 7 | Melee's |
| ftilt | active_end | 11 | 10 | 10 | Melee's |
| ftilt | faf | 36 | 36 | 36 | same |
| utilt | startup | 6 | 6 | 6 | same |
| utilt | active_end | 12 | 12 | 12 | same |
| utilt | faf | 40 | 32 | 32 | Melee's |
| dtilt | startup | 7 | 7 | 7 | same |
| dtilt | active_end | 9 | 9 | 9 | same |
| dtilt | faf | 22 | 20 | 20 | Melee's |
| fsmash | startup | 10 | 10 | 10 | same |
| fsmash | active_end | 13 | 13 | 13 | same |
| fsmash | faf | 50 | 48 | 48 | Melee's |
| usmash | startup | 12 | 13 | 13 | Melee's |
| usmash | active_end | 17 | 16 | 16 | Melee's |
| usmash | faf | 50 | 46 | 46 | Melee's |
| dsmash | startup | 6 | 5 | 5 | Melee's |
| dsmash | active_end | 23 | 22 | 22 | Melee's |
| dsmash | faf | 65 | 62 | 62 | Melee's |
| dash_attack | startup | 13 | 12 | 12 | Melee's |
| dash_attack | active_end | 16 | 15 | 15 | Melee's |
| dash_attack | faf | 50 | 40 | 40 | Melee's |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 6 | 6 | 6 | same |
| nair | active_end | 21 | 21 | 21 | same |
| nair | faf | 50 | 50 | 50 | same |
| nair | landing | 9 | 15 | 15 | Melee's |
| fair | startup | 4 | 4 | 4 | same |
| fair | active_end | 7 | 7 | 7 | same |
| fair | faf | 34 | 30 | 30 | Melee's |
| fair | landing | 9 | 15 | 15 | Melee's |
| bair | startup | 7 | 7 | 7 | same |
| bair | active_end | 11 | 11 | 11 | same |
| bair | faf | 40 | 35 | 35 | Melee's |
| bair | landing | 21 | 24 | 24 | Melee's |
| uair | startup | 5 | 5 | 5 | same |
| uair | active_end | 9 | 8 | 8 | Melee's |
| uair | faf | 46 | 46 | 46 | same |
| uair | landing | 9 | 15 | 15 | Melee's |
| dair | startup | 6 | 6 | 6 | same |
| dair | active_end | 9 | 9 | 9 | same |
| dair | faf | 60 | 60 | 60 | same |
| dair | landing | 32 | 32 | 32 | same |
| neutral_b | startup | 19 | 16 | 16 | Shield Breaker, uncharged: Melee's |
| neutral_b | active_end | 22 | 21 | 21 | Melee's |
| neutral_b | faf | 53 | 45 | 45 | Melee's |
| side_b | startup | 4 | 6 | 6 | Dancing Blade's first swing: Melee's (Brawl's comes 2 ticks sooner); the later swings are not measured (METHOD.md: chains) |
| side_b | active_end | 6 | 8 | 8 | Melee's |
| side_b | faf | 30 | 30 | 30 | same |
| up_b | startup | 5 | 5 | 5 | Dolphin Slash: already Melee's |
| up_b | active_end | 11 | 10 | 10 | Melee's (a special with a Melee counterpart is tuned, METHOD.md section 9) |
| up_b | faf | 105 | 95 | - | not checked: the end lag is the helpless fall and its landing (Landing_Fall_Special, a rule's business), not the move's timing; left |
| down_b | faf | 60 | 60 | 60 | same |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.18 | 0.15 | 0.15 | Melee's |
| walk_acceleration | walk_accel_base | 0 | 0 | 0 | same |
| walk_maximum_velocity | walk_max_vel | 1.5 | 1.6 | 1.6 | Melee's |
| stopping_velocity | ground_friction | 0.055 | 0.06 | 0.06 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.5 | 1.5 | 1.5 | same |
| stopturn_deceleration | dash_accel_mul | 0.082 | 0.06 | 0.06 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.01 | 0 | 0 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.7 | 1.8 | 1.8 | Melee's |
| jump_startup_time | jump_startup_time | 5 | 4 | 4 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.95 | 1 | 1 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.16 | 2.4 | 2.4 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.2 | 1.2 | 1.2 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.512 | 1.5 | 1.5 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.88 | 0.88 | 0.88 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 1 | 1 | 1 | same |
| gravity | gravity | 0.06715 | 0.085 | 0.085 | Melee's |
| terminal_velocity | terminal_velocity | 1.5 | 2.2 | 2.2 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.1 | 2.5 | 2.5 | Melee's |
| air_mobility | air_drift_stick_mul | 0.07 | 0.03 | 0.03 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 1.034 | 0.9 | 0.9 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.00375 | 0.005 | 0.005 | Melee's |
| weight | weight | 87 | 87 | 87 | same |
