# Bowser (PM-lite)

Brawl's Bowser keeps most of Melee's moves (his side special aside); Brawl made him floatier and faster in the air, and
quickened several moves. Biggest changes:

* **Movement is Melee's**: gravity 0.1027 -> 0.13, fall speed 1.39 -> 1.9, fast fall 1.946 -> 2.4, air speed 1.034 -> 0.8 (air
  acceleration 0.04 -> 0.03 per tick with the stick), walk 0.8 -> 0.65, run 1.527 -> 1.5, a higher full hop and a lower short hop
  (jump speed 2.64 -> 2.8, hop 1.848 -> 1.6); the jump squat is 8 ticks in both. Run, fall, fast-fall and air speed play as Melee's
  and so do the full and short hop heights (31.57 and 10.66, with the pack's `rule.physics.takeoff_gravity` 0; frontend_pmlcheck).
* **Aerial landing lag is Melee's**: nair 24 -> 30, fair 24 -> 30, uair 28 -> 30 (bair 35 and dair 40 the same).
* **Down tilt** is Melee's slower double swipe: 14-31, FAF 55 (Brawl's 10-22, 46). **Forward smash** hits on Melee's tick 29
  (Brawl's 26), to 33. **Up air** 22-25 (Brawl's 16-20). Jab 7-9, forward tilt 12-16 (FAF 37), up tilt 7-10 (FAF 50), and a few
  windows and ends a tick or two either way (dash attack to 17, back air to 17, down air to 39, up smash FAF 53, down smash 68,
  grab 41).
* **Whirling Fortress** (grounded) hits 5-46 as Melee's (Brawl's 6-39); it still ends on 80.

Judgement calls (the "why" column has each): up smash's window ends on Brawl's 31 (a tick past Melee's: a faster clock loses its
one-frame hits); Flying Slam is Brawl-only (Melee's side special is Koopa Klaw): left; Fire Breath and Bowser Bomb keep Brawl's
(a held button; the hop hit is Brawl-only and the drop follows the fall); the 25-tick slide is not checked (the run's speed at
the release follows Brawl's run motion). Weight is Melee's 117 (Brawl 120).

Not measured yet (METHOD.md §2): jab 2, throws, the specials' air versions.

Measured values: `measured/koopa.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 6 | 7 | 7 | Melee's |
| jab | active_end | 8 | 9 | 9 | Melee's |
| jab | faf | 21 | 21 | 21 | same |
| ftilt | startup | 10 | 12 | 12 | Melee's |
| ftilt | active_end | 14 | 16 | 16 | Melee's |
| ftilt | faf | 38 | 37 | 37 | Melee's |
| utilt | startup | 8 | 7 | 7 | Melee's |
| utilt | active_end | 13 | 10 | 10 | Melee's |
| utilt | faf | 51 | 50 | 50 | Melee's |
| dtilt | startup | 10 | 14 | 14 | Melee's: the same two claw swipes in both games (Scratch / Mish-Mash Scratch) |
| dtilt | active_end | 22 | 31 | 31 | Melee's |
| dtilt | faf | 46 | 55 | 55 | Melee's |
| fsmash | startup | 26 | 29 | 29 | Melee's: Melee's Hammer Head is one headbutt, Brawl's Bull Head a nod and the headbutt; the same role, so the first hit comes on Melee's tick |
| fsmash | active_end | 31 | 33 | 33 | Melee's |
| fsmash | faf | 66 | 66 | 66 | same |
| usmash | startup | 16 | 16 | 16 | same |
| usmash | active_end | 31 | 30 | 31 | Brawl's 31, a tick past Melee's 30: Rising Spike's hits between frames 6 and 22 include one-frame ones that a clock above 1 (1.07x) passes without putting out (the window then ended on 21); at rate 1 the window keeps every hit; the end is Melee's |
| usmash | faf | 52 | 53 | 53 | Melee's |
| dsmash | startup | 14 | 14 | 14 | same |
| dsmash | active_end | 32 | 32 | 32 | same |
| dsmash | faf | 67 | 68 | 68 | Melee's |
| dash_attack | startup | 10 | 10 | 10 | same |
| dash_attack | active_end | 19 | 17 | 17 | Melee's |
| dash_attack | faf | 56 | 56 | 56 | same |
| grab | startup | 9 | 9 | 9 | same |
| grab | active_end | 10 | 10 | 10 | same |
| grab | faf | 40 | 41 | 41 | Melee's |
| nair | startup | 8 | 8 | 8 | same |
| nair | active_end | 23 | 23 | 23 | same |
| nair | faf | 48 | 48 | 48 | same |
| nair | landing | 24 | 30 | 30 | Melee's |
| fair | startup | 8 | 8 | 8 | same |
| fair | active_end | 11 | 11 | 11 | same |
| fair | faf | 42 | 42 | 42 | same |
| fair | landing | 24 | 30 | 30 | Melee's |
| bair | startup | 9 | 9 | 9 | same |
| bair | active_end | 15 | 17 | 17 | Melee's |
| bair | faf | 50 | 50 | 50 | same |
| bair | landing | 35 | 35 | 35 | same |
| uair | startup | 16 | 22 | 22 | Melee's: the same upward horn headbutt (Horn Toss / Heading) |
| uair | active_end | 20 | 25 | 25 | Melee's |
| uair | faf | 45 | 45 | 45 | same |
| uair | landing | 28 | 30 | 30 | Melee's |
| dair | startup | 14 | 14 | 14 | same |
| dair | active_end | 38 | 39 | 39 | Melee's |
| dair | faf | 78 | 78 | 78 | same |
| dair | landing | 40 | 40 | 40 | same |
| neutral_b | faf | 77 | 93 | 77 | Fire Breath: Brawl's: the breath's length is the held button (the special's own code; a tap ends on 77 here, on 93 in Melee); left |
| side_b | startup | 8 | 16 | 8 | Flying Slam: Brawl-only (Melee's side special is Koopa Klaw, a command grab with a different role); left |
| side_b | active_end | 10 | 18 | 10 | Brawl's (above) |
| side_b | faf | 38 | 60 | 38 | Brawl's (above) |
| up_b | startup | 6 | 5 | 5 | Whirling Fortress: Melee's (the same grounded spin, 80 ticks long in both games) |
| up_b | active_end | 39 | 46 | 46 | Melee's: the spin's hits stay out to 46, the end stays at 80 |
| up_b | faf | 80 | 80 | 80 | same |
| down_b | startup | 11 | 42 | 11 | Bowser Bomb: Brawl's: Brawl's first hit is the hop (4%, Brawl-only); Melee's grounded one has no hop hit and first hits on the drop (42) |
| down_b | active_end | 45 | 47 | 45 | Brawl's: the drop and its landing follow the fall (the special's own code, METHOD.md section 1); left |
| down_b | faf | 104 | 107 | 104 | Brawl's (above) |
| movement | slide25 | 9.6531 | 18 | - | not checked: with Melee's attributes the run let go slides 18.30 (Melee 18.00, +1.7%): the slide starts from the run's speed on the release tick, and Brawl's run speed follows its run motion (calc_walk_speed; the run_speed measure is its loop mean, 1.4993), so the start speed is the motion's phase, not the attribute; a rule's business (the 6-tick slide from the dash is Melee's exactly) |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.03 | 0.03 | 0.03 | same |
| walk_acceleration | walk_accel_base | 0.05 | 0.05 | 0.05 | same |
| walk_maximum_velocity | walk_max_vel | 0.8 | 0.65 | 0.65 | Melee's |
| stopping_velocity | ground_friction | 0.0577 | 0.06 | 0.06 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1 | 1 | 1 | same |
| stopturn_deceleration | dash_accel_mul | 0.0648 | 0.04 | 0.04 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.527 | 1.5 | 1.5 | Melee's |
| jump_startup_time | jump_startup_time | 8 | 8 | 8 | same |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.9 | 1 | 1 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.64 | 2.8 | 2.8 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.9 | 0.9 | 0.9 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1 | 1 | 1 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.848 | 1.6 | 1.6 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1 | 1 | 1 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.1027 | 0.13 | 0.13 | Melee's |
| terminal_velocity | terminal_velocity | 1.39 | 1.9 | 1.9 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.946 | 2.4 | 2.4 | Melee's |
| air_mobility | air_drift_stick_mul | 0.04 | 0.03 | 0.03 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 1.034 | 0.8 | 0.8 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0075 | 0.01 | 0.01 | Melee's |
| weight | weight | 120 | 117 | 117 | Melee's (the player, 2026-12-08: weights follow Melee) |
