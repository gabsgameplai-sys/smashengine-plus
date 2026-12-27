# Peach (PM-lite)

Brawl's Peach keeps Melee's moveset with about Melee's startups; Brawl gave her longer end lag, a lighter fall and a floatier
jump. Biggest changes:

* **Movement is Melee's**: gravity 0.0632 -> 0.08, fall speed 1.05 -> 1.5, fast fall 1.47 -> 2.0, air speed 0.893 -> 1.1 (air
  acceleration 0.1 -> 0.06), jump speed 1.98 -> 2.2, short hop 1.386 -> 1.6, traction 0.068 -> 0.1, dash start 1.5 -> 1.2, run
  1.35 -> 1.3. Run, fall, fast-fall and air speed and the hop heights play as Melee's (frontend_pmlcheck).
* **Aerial landing lag is Melee's**: nair 11 -> 17, fair 22 -> 25, bair, uair and dair 9 -> 15.
* **Aerial end lag is Melee's**: nair FAF 50 -> 42, fair 55 -> 51, bair 55 -> 38, uair 36 -> 34, dair 40 -> 36.
* **Ground end lag is Melee's**: jab FAF 20 -> 16, down tilt 28 -> 26, down smash 45 -> 40, dash attack 38 -> 36; the tilts'
  and smashes' windows move by a tick or two to Melee's (forward tilt's hitbox 6-16 -> 6-13, up smash 14-20 -> 13-22).

Judgement calls (the "why" column has each): Peach Bomber's hit is not measured in Brawl and its dash is its own code (only its
end, FAF 73 -> 75, is Melee's); Peach Parasol's first hit comes on Melee's tick 6, its float down and landing are its own code;
Toad and Vegetable are the same in both. Weight 90 in both. The float itself (holding jump) is not measured.

Not measured yet (METHOD.md section 2): jab 2, throws, the specials' air versions, the float's attacks.

Measured values: `measured/peach.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 2 | 2 | 2 | same |
| jab | active_end | 3 | 3 | 3 | same |
| jab | faf | 20 | 16 | 16 | Melee's |
| ftilt | startup | 6 | 6 | 6 | same |
| ftilt | active_end | 16 | 13 | 13 | Melee's |
| ftilt | faf | 37 | 37 | 37 | same |
| utilt | startup | 10 | 9 | 9 | Melee's |
| utilt | active_end | 14 | 13 | 13 | Melee's |
| utilt | faf | 38 | 37 | 37 | Melee's |
| dtilt | startup | 12 | 12 | 12 | same |
| dtilt | active_end | 13 | 13 | 13 | same |
| dtilt | faf | 28 | 26 | 26 | Melee's |
| fsmash | startup | 15 | 15 | 15 | same (the weapon is random in both games; the timing is the swing's, the same for all three) |
| fsmash | active_end | 19 | 18 | 18 | Melee's |
| fsmash | faf | 41 | 40 | 40 | Melee's |
| usmash | startup | 14 | 13 | 13 | Melee's |
| usmash | active_end | 20 | 22 | 22 | Melee's |
| usmash | faf | 45 | 45 | 45 | same |
| dsmash | startup | 6 | 5 | 5 | Melee's |
| dsmash | active_end | 22 | 22 | 22 | same |
| dsmash | faf | 45 | 40 | 40 | Melee's |
| dash_attack | startup | 6 | 6 | 6 | same |
| dash_attack | active_end | 19 | 20 | 20 | Melee's |
| dash_attack | faf | 38 | 36 | 36 | Melee's |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 3 | 3 | 3 | same |
| nair | active_end | 23 | 23 | 23 | same |
| nair | faf | 50 | 42 | 42 | Melee's |
| nair | landing | 11 | 17 | 17 | Melee's |
| fair | startup | 16 | 16 | 16 | same |
| fair | active_end | 19 | 20 | 20 | Melee's |
| fair | faf | 55 | 51 | 51 | Melee's |
| fair | landing | 22 | 25 | 25 | Melee's |
| bair | startup | 6 | 6 | 6 | same |
| bair | active_end | 19 | 22 | 22 | Melee's |
| bair | faf | 55 | 38 | 38 | Melee's |
| bair | landing | 9 | 15 | 15 | Melee's |
| uair | startup | 8 | 7 | 7 | Melee's |
| uair | active_end | 12 | 11 | 11 | Melee's |
| uair | faf | 36 | 34 | 34 | Melee's |
| uair | landing | 9 | 15 | 15 | Melee's |
| dair | startup | 12 | 12 | 12 | same |
| dair | active_end | 31 | 31 | 31 | same |
| dair | faf | 40 | 36 | 36 | Melee's |
| dair | landing | 9 | 15 | 15 | Melee's |
| neutral_b | faf | 65 | 65 | 65 | Toad (no counter): the same |
| side_b | startup | -1 | 22 | - | Peach Bomber: Brawl's hit is not measured (no hitbox event the measure sees on its dash), and the dash's travel is the special's own code; left |
| side_b | active_end | -1 | 31 | - | not checked (above); left |
| side_b | faf | 73 | 75 | 75 | Melee's: the end (subaction 0x1d0, a fixed animation after the dash) plays 2 ticks slower |
| up_b | startup | 7 | 6 | 6 | Peach Parasol: the rise's first hit on Melee's tick |
| up_b | active_end | 189 | 124 | - | not checked: the parasol stays out through the float down, whose length is the fall (the special's own code); left |
| up_b | faf | 220 | 155 | - | not checked: the end is the parasol's descent and its landing, not the move's timing; left |
| down_b | faf | 30 | 30 | 30 | Vegetable (the pull): the same |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.2 | 0.2 | 0.2 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 0.86 | 0.85 | 0.85 | Melee's |
| stopping_velocity | ground_friction | 0.068 | 0.1 | 0.1 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.5 | 1.2 | 1.2 | Melee's |
| stopturn_deceleration | dash_accel_mul | 0.1181 | 0.1 | 0.1 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.35 | 1.3 | 1.3 | Melee's |
| jump_startup_time | jump_startup_time | 5 | 5 | 5 | same |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.72 | 0.7 | 0.7 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 1.98 | 2.2 | 2.2 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.7 | 0.7 | 0.7 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.1 | 1.1 | 1.1 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.386 | 1.6 | 1.6 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.7 | 0.7 | 0.7 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.0632 | 0.08 | 0.08 | Melee's |
| terminal_velocity | terminal_velocity | 1.05 | 1.5 | 1.5 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.47 | 2 | 2 | Melee's |
| air_mobility | air_drift_stick_mul | 0.1 | 0.06 | 0.06 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.01 | 0.01 | same |
| maximum_h_air_velocity | air_drift_max | 0.893 | 1.1 | 1.1 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.01 | 0.005 | 0.005 | Melee's |
| weight | weight | 90 | 90 | 90 | same |
