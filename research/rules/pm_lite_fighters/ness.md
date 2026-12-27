# Ness (PM-lite)

Brawl's Ness keeps Melee's moveset (the yo-yo smashes became articles); Brawl made him floatier, gave him more air control and
a slower bat. Biggest changes:

* **Movement is Melee's**: gravity 0.0711 -> 0.09, fall speed 1.31 -> 1.83, fast fall 1.834 -> 2.2, air speed 0.9588 -> 0.93 with
  Melee's weak air acceleration (0.09 + 0.01 -> 0.04 + 0.02) and air friction (0.0225 -> 0.03), traction 0.0546 -> 0.06, jump
  squat 5 -> 4 ticks, jump speed 2.25 -> 2.5, short hop 1.575 -> 1.5, run 1.393 -> 1.4 (weight 94 in both). The run, fall,
  fast-fall and air speeds, the hop heights and the short slide play as Melee's (frontend_pmlcheck).
* **The bat is Melee's**: forward smash 16-17 (Brawl 21-22), FAF 55 -> 50.
* **Aerial landing lag is Melee's**: nair 18 -> 22, fair, bair and uair 12 -> 18 (dair 28 in both); bair's hit lasts a tick
  longer (to 19). The grab is Melee's (8-9, FAF 31; Brawl 6-7, 35), PK Fire's end lag too (FAF 59 -> 70).

Judgement calls (the "why" column has each): the yo-yo smashes stay Brawl's (Brawl's yo-yo is an article on its own clock, with
no hitbox of Ness's to time); PK Flash, PK Thunder and PSI Magnet keep Brawl's lengths (their own code). The dashing hop's speed
and the run's slide are not checked (one tick of jump-squat braking; the slide 1.2% long from the root-motion run: rules' business).

Not measured yet (METHOD.md section 2): the jab chain, throws, the specials' air versions (PK Thunder's recovery).

Measured values: `measured/ness.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 3 | 3 | 3 | same |
| jab | active_end | 4 | 4 | 4 | same |
| jab | faf | 20 | 20 | 20 | same |
| ftilt | startup | 7 | 7 | 7 | same |
| ftilt | active_end | 11 | 11 | 11 | same |
| ftilt | faf | 35 | 35 | 35 | same |
| utilt | startup | 5 | 5 | 5 | same |
| utilt | active_end | 9 | 9 | 9 | same |
| utilt | faf | 32 | 32 | 32 | same |
| dtilt | startup | 3 | 3 | 3 | same |
| dtilt | active_end | 4 | 5 | 5 | Melee's |
| dtilt | faf | 14 | 14 | 14 | same |
| fsmash | startup | 21 | 16 | 16 | Melee's: the bat swings 5 ticks sooner (Brawl's start is slower) |
| fsmash | active_end | 22 | 17 | 17 | Melee's |
| fsmash | faf | 55 | 50 | 50 | Melee's |
| usmash | startup | -1 | 12 | - | Around the World: Brawl's yo-yo is an article with its own clock (no hitbox of Ness's own, so nothing measured); not checked |
| usmash | active_end | -1 | 31 | - | not checked (above) |
| usmash | faf | 55 | 49 | 55 | left: retiming Ness's motion would leave the yo-yo article on its own clock (above) |
| dsmash | startup | -1 | 12 | - | Walk the Dog: the yo-yo is an article in Brawl (above); not checked |
| dsmash | active_end | -1 | 31 | - | not checked (above) |
| dsmash | faf | 62 | 59 | 62 | left: the yo-yo article keeps its own clock (above) |
| dash_attack | startup | 8 | 8 | 8 | same |
| dash_attack | active_end | 22 | 22 | 22 | same |
| dash_attack | faf | 40 | 40 | 40 | same |
| grab | startup | 6 | 8 | 8 | Melee's |
| grab | active_end | 7 | 9 | 9 | Melee's |
| grab | faf | 35 | 31 | 31 | Melee's |
| nair | startup | 5 | 5 | 5 | same |
| nair | active_end | 23 | 23 | 23 | same |
| nair | faf | 36 | 36 | 36 | same |
| nair | landing | 18 | 22 | 22 | Melee's |
| fair | startup | 8 | 8 | 8 | same |
| fair | active_end | 21 | 21 | 21 | same |
| fair | faf | 40 | 40 | 40 | same |
| fair | landing | 12 | 18 | 18 | Melee's |
| bair | startup | 10 | 10 | 10 | same |
| bair | active_end | 18 | 19 | 19 | Melee's |
| bair | faf | 36 | 36 | 36 | same |
| bair | landing | 12 | 18 | 18 | Melee's |
| uair | startup | 8 | 8 | 8 | same |
| uair | active_end | 11 | 11 | 11 | same |
| uair | faf | 42 | 42 | 42 | same |
| uair | landing | 12 | 18 | 18 | Melee's |
| dair | startup | 20 | 20 | 20 | same |
| dair | active_end | 28 | 28 | 28 | same |
| dair | faf | 60 | 60 | 60 | same |
| dair | landing | 28 | 28 | 28 | same |
| neutral_b | faf | 69 | 110 | 69 | PK Flash: its length is the special's own code (the held button, the flash's flight); left |
| side_b | faf | 59 | 70 | 70 | PK Fire: Melee's (Brawl's interrupt at 59 for Melee's 70, no interrupt: the bolt is an article, Ness's motion is the special's end lag) |
| up_b | faf | 191 | 193 | 191 | PK Thunder: its length is the special's own code (the thunder's flight, the steering); left |
| down_b | startup | 29 | -1 | 29 | PSI Magnet: a held special (its length is the held button); Brawl's release has a hitbox, Melee's none; left |
| down_b | active_end | 47 | -1 | 47 | left (above) |
| down_b | faf | 48 | 60 | 48 | left (above) |
| movement | hop_vx | 0.8298 | 0.706 | - | not checked: 0.658 with the pack (6.8% under, the check's 6%): the dashing hop's x speed comes out one tick of traction (x the jump's momentum multiplier 0.8) under Melee's: Brawl's jump squat starts after the tick's move, so its first tick still brakes as the dash (METHOD.md section 5, brawl-facts item 6); a rule's business, the attributes are Melee's |
| movement | slide25 | 16.1772 | 15.64 | - | not checked: 15.834 with the pack (1.2% long, the check's 1%): Brawl's run moves by its run motion (kinetic 14, root motion) and Run_Brake starts from the energies' speed on the release tick, which follows the motion's phase (Pikachu's row has the large case); a rule's business, not Ness's number |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.08 | 0.08 | 0.08 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 0.86 | 0.84 | 0.84 | Melee's |
| stopping_velocity | ground_friction | 0.0546 | 0.06 | 0.06 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.3 | 1.3 | 1.3 | same |
| stopturn_deceleration | dash_accel_mul | 0.0651 | 0.04 | 0.04 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.393 | 1.4 | 1.4 | Melee's |
| jump_startup_time | jump_startup_time | 5 | 4 | 4 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 1 | 1 | 1 | same |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.25 | 2.5 | 2.5 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.3 | 1.3 | 1.3 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.575 | 1.5 | 1.5 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0.85 | 0.85 | 0.85 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.8 | 0.8 | 0.8 | same |
| gravity | gravity | 0.0711 | 0.09 | 0.09 | Melee's |
| terminal_velocity | terminal_velocity | 1.31 | 1.83 | 1.83 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.834 | 2.2 | 2.2 | Melee's |
| air_mobility | air_drift_stick_mul | 0.09 | 0.04 | 0.04 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.9588 | 0.93 | 0.93 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0225 | 0.03 | 0.03 | Melee's |
| weight | weight | 94 | 94 | 94 | Melee's (the player, 2026-12-08: weights follow Melee) |
