# Pikachu (PM-lite)

Brawl's Pikachu keeps Melee's moveset with nearly Melee's frames; Brawl made him fall slower and gave him more air control.
Biggest changes:

* **Movement is Melee's**: gravity 0.087 -> 0.11, fall speed 1.5 -> 1.9, fast fall 2.379 -> 2.7, air speed 0.9118 -> 0.85 with
  Melee's air acceleration (0.09 + 0.01 -> 0.03 + 0.02) and air friction (0.0075 -> 0.01), traction 0.0596 -> 0.09, jump squat
  4 -> 3 ticks, jump speed 2.48 -> 2.6, short hop 1.736 -> 1.7, run 1.765 -> 1.8, weight 79 -> 80. The run, fall, fast-fall and
  air speeds, the hop heights and the short slide play as Melee's (frontend_pmlcheck).
* **Frames move by a tick or so to Melee's**: forward tilt's kick stays out to 14 (Brawl 10), forward smash 16-23 (15-22), up
  smash 8-17 FAF 41 (9-16, 44), down smash 7-25 FAF 51 (6-24, 55), up tilt to 14, Thunder Jolt FAF 58.
* **Aerial landing lag is Melee's**: nair 25 -> 15, fair 15 -> 20, uair 24 -> 26 (bair 30 and dair 40 in both).

Judgement calls (the "why" column has each): fair's window stays Brawl's (Melee's 2 ticks shorter would run the drill's
one-frame hits inside a tick); Skull Bash, Quick Attack and Thunder keep Brawl's lengths (their own code: the charge, the warps,
the bolt's fall). Not checked: the dashing hop's speed (one tick of jump-squat braking, a rule's business) and the run's slide
(Brawl's root-motion run hands the brake the motion's speed of the release tick, a rule's business).

Not measured yet (METHOD.md section 2): throws, the specials' air versions.

Measured values: `measured/pikachu.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 2 | 2 | 2 | same |
| jab | active_end | 3 | 3 | 3 | same |
| jab | faf | 22 | 22 | 22 | same |
| ftilt | startup | 5 | 5 | 5 | same |
| ftilt | active_end | 10 | 14 | 14 | Melee's: the kick's hitbox stays out to tick 14 (Brawl 10) |
| ftilt | faf | 30 | 30 | 30 | same |
| utilt | startup | 7 | 7 | 7 | same |
| utilt | active_end | 13 | 14 | 14 | Melee's |
| utilt | faf | 24 | 24 | 24 | same |
| dtilt | startup | 7 | 7 | 7 | same |
| dtilt | active_end | 9 | 9 | 9 | same |
| dtilt | faf | 19 | 19 | 19 | same |
| fsmash | startup | 15 | 16 | 16 | Melee's |
| fsmash | active_end | 22 | 23 | 23 | Melee's |
| fsmash | faf | 50 | 50 | 50 | same |
| usmash | startup | 9 | 8 | 8 | Melee's |
| usmash | active_end | 16 | 17 | 17 | Melee's |
| usmash | faf | 44 | 41 | 41 | Melee's |
| dsmash | startup | 6 | 7 | 7 | Melee's |
| dsmash | active_end | 24 | 25 | 25 | Melee's |
| dsmash | faf | 55 | 51 | 51 | Melee's |
| dash_attack | startup | 5 | 5 | 5 | same |
| dash_attack | active_end | 16 | 16 | 16 | same |
| dash_attack | faf | 50 | 50 | 50 | same |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 3 | 3 | 3 | same |
| nair | active_end | 25 | 28 | 28 | Melee's |
| nair | faf | 40 | 40 | 40 | same |
| nair | landing | 25 | 15 | 15 | Melee's (Brawl 25, Melee 15) |
| fair | startup | 10 | 10 | 10 | same |
| fair | active_end | 26 | 24 | 26 | Melee's 24 is out of reach: the drill's hits would play at 1.13x and the last one-frame hit would come and go inside a tick (METHOD.md section 3); left at Brawl's (2 ticks longer) |
| fair | faf | 40 | 40 | 40 | same |
| fair | landing | 15 | 20 | 20 | Melee's |
| bair | startup | 4 | 4 | 4 | same |
| bair | active_end | 37 | 37 | 37 | same |
| bair | faf | 60 | 60 | 60 | same |
| bair | landing | 30 | 30 | 30 | same |
| uair | startup | 3 | 3 | 3 | same |
| uair | active_end | 8 | 8 | 8 | same |
| uair | faf | 28 | 28 | 28 | same |
| uair | landing | 24 | 26 | 26 | Melee's |
| dair | startup | 14 | 14 | 14 | same |
| dair | active_end | 26 | 26 | 26 | same |
| dair | faf | 48 | 48 | 48 | same |
| dair | landing | 40 | 40 | 40 | same |
| neutral_b | faf | 59 | 58 | 58 | Melee's |
| side_b | startup | 18 | 18 | 18 | Skull Bash: the charge and the dash are the special's own code (a held button, the travel); left |
| side_b | active_end | 52 | 52 | 52 | left (above) |
| side_b | faf | 91 | 98 | 91 | left (above) |
| up_b | startup | 15 | 13 | 15 | Quick Attack: the warps are the special's own code (the stick's direction, the travel, the helpless landing); left |
| up_b | active_end | 19 | 18 | 19 | left (above) |
| up_b | faf | 91 | 91 | - | not checked: Quick Attack's end is its travel and the landing, which follow the pack's movement (86 with it); left |
| down_b | startup | 43 | 40 | 43 | Thunder: the bolt is an article falling from the sky, the hit is when it reaches Pikachu (its travel, not a motion timing); left |
| down_b | active_end | 45 | 48 | 45 | left (above) |
| down_b | faf | 79 | 109 | 79 | left (above; Melee's 109 waits out the bolt's longer fall) |
| movement | hop_vx | 0.9043 | 0.998 | - | not checked: 0.926 with the pack (7% under, the check's 6%): the dashing hop's x speed comes out one tick of traction (x the jump's momentum multiplier 0.8) under Melee's: Brawl's jump squat starts after the tick's move, so its first tick still brakes as the dash (METHOD.md section 5, brawl-facts item 6); a rule's business, the attributes are Melee's |
| movement | slide25 | 18.8749 | 17.1 | - | not checked: 5.70 with the pack: Brawl's run moves by its run motion (kinetic 14, root motion) and Run_Brake starts from the energies' speed on the release tick (0.97 here; 1.47 in Brawl's own), not the 1.98 a tick the run was moving, so the brake follows the motion's phase; a rule's business (as Falco's, Jigglypuff's and Sheik's runs), not Pikachu's number |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.15 | 0.15 | 0.15 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 1.24 | 1.24 | 1.24 | same |
| stopping_velocity | ground_friction | 0.0596 | 0.09 | 0.09 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.8 | 1.8 | 1.8 | same |
| stopturn_deceleration | dash_accel_mul | 0.0912 | 0.08 | 0.08 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.765 | 1.8 | 1.8 | Melee's |
| jump_startup_time | jump_startup_time | 4 | 3 | 3 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.78 | 0.8 | 0.8 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.48 | 2.6 | 2.6 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.8 | 1.8 | 1.8 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.736 | 1.7 | 1.7 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1 | 1 | 1 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.8 | 0.8 | 0.8 | same |
| gravity | gravity | 0.087 | 0.11 | 0.11 | Melee's |
| terminal_velocity | terminal_velocity | 1.5 | 1.9 | 1.9 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 2.379 | 2.7 | 2.7 | Melee's |
| air_mobility | air_drift_stick_mul | 0.09 | 0.03 | 0.03 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.9118 | 0.85 | 0.85 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0075 | 0.01 | 0.01 | Melee's |
| weight | weight | 79 | 80 | 80 | Melee's (the player, 2026-12-08: weights follow Melee) |
