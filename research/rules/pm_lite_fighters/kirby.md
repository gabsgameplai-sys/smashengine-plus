# Kirby (PM-lite)

Brawl's Kirby keeps most of Melee's moveset; Brawl made him floatier with more air control, gave him a new dash attack and
lengthened a few recoveries. Biggest changes:

* **Movement is Melee's**: gravity 0.061 -> 0.08, fall speed 1.2 -> 1.6, fast fall 1.9 -> 2.0, air speed 0.85 -> 0.78 with
  Melee's weak air acceleration (0.08 + 0.03 -> 0.04 + 0.02), traction 0.0493 -> 0.08, jump squat 4 -> 3 ticks, jump speed
  1.79 -> 2.0, short hop 1.253 -> 1.5, run 1.371 -> 1.4, weight 78 -> 70. The run, fall, fast-fall and air speeds, the hop heights
  and the short slide play as Melee's (frontend_pmlcheck). His air jumps keep Brawl's multi-jump block (not a mapped attribute).
* **Aerials are Melee's**: nair's recovery FAF 73 -> 50; bair's late hit lasts to 20 (Brawl 14) with FAF 41 -> 36; uair 11-13
  (Brawl 10-15), FAF 40 -> 36; fair FAF 44 -> 40; landing lag 9 -> 15 (nair, bair, uair) and 15 -> 20 (fair, dair).
* **Ground moves**: down smash 7-22 (Brawl 10-22), FAF 56 -> 50; up tilt 4-7, FAF 21 -> 24; down tilt 4-7, FAF 21 -> 30; the
  smashes and the jab move by a tick; Hammer 22-28 (Brawl 24-25).

Judgement calls (the "why" column has each): the dash attack is a different move (Melee's Fire Kirby, Brawl's breakdance kick)
and stays Brawl's; Inhale, Final Cutter and Stone keep Brawl's lengths (their own code). Not checked: the dashing hop's speed and
drift (Brawl's jump squat brakes one tick more, a rule's business, over the check's tolerance on Kirby's slow hop) and the run's
slide (1.2% long: the root-motion run hands the brake the motion's speed of the release tick).

Not measured yet (METHOD.md section 2): the jab chain, throws, the specials' air versions, the air jumps' heights, the copy
abilities.

Measured values: `measured/kirby.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 3 | 3 | 3 | same |
| jab | active_end | 3 | 4 | 4 | Melee's |
| jab | faf | 16 | 16 | 16 | same |
| ftilt | startup | 5 | 5 | 5 | same |
| ftilt | active_end | 8 | 8 | 8 | same |
| ftilt | faf | 28 | 28 | 28 | same |
| utilt | startup | 4 | 4 | 4 | same |
| utilt | active_end | 10 | 7 | 7 | Melee's |
| utilt | faf | 21 | 24 | 24 | Melee's |
| dtilt | startup | 4 | 4 | 4 | same |
| dtilt | active_end | 6 | 7 | 7 | Melee's |
| dtilt | faf | 21 | 30 | 30 | Melee's |
| fsmash | startup | 12 | 13 | 13 | Melee's |
| fsmash | active_end | 21 | 21 | 21 | same |
| fsmash | faf | 50 | 50 | 50 | same |
| usmash | startup | 14 | 13 | 13 | Melee's |
| usmash | active_end | 24 | 23 | 23 | Melee's |
| usmash | faf | 50 | 50 | 50 | same |
| dsmash | startup | 10 | 7 | 7 | Melee's |
| dsmash | active_end | 22 | 22 | 22 | same |
| dsmash | faf | 56 | 50 | 50 | Melee's |
| dash_attack | startup | 12 | 9 | 12 | a different move: Melee's is Fire Kirby (one long flaming hit), Brawl's a multi-hit breakdance kick; left as Brawl's (METHOD.md section 9) |
| dash_attack | active_end | 37 | 43 | 37 | left (above) |
| dash_attack | faf | 50 | 60 | 50 | left (above) |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 10 | 10 | 10 | same |
| nair | active_end | 34 | 34 | 34 | same |
| nair | faf | 73 | 50 | 50 | Melee's: Brawl's 73 for Melee's 50, the recovery plays faster |
| nair | landing | 9 | 15 | 15 | Melee's |
| fair | startup | 10 | 10 | 10 | same |
| fair | active_end | 26 | 26 | 26 | same |
| fair | faf | 44 | 40 | 40 | Melee's |
| fair | landing | 15 | 20 | 20 | Melee's |
| bair | startup | 6 | 6 | 6 | same |
| bair | active_end | 14 | 20 | 20 | Melee's: the kick's late hit lasts to tick 20 (Brawl 14), the window plays slower |
| bair | faf | 41 | 36 | 36 | Melee's |
| bair | landing | 9 | 15 | 15 | Melee's |
| uair | startup | 10 | 11 | 11 | Melee's |
| uair | active_end | 15 | 13 | 13 | Melee's |
| uair | faf | 40 | 36 | 36 | Melee's |
| uair | landing | 9 | 15 | 15 | Melee's |
| dair | startup | 18 | 18 | 18 | same |
| dair | active_end | 34 | 34 | 34 | same |
| dair | faf | 55 | 55 | 55 | same |
| dair | landing | 15 | 20 | 20 | Melee's |
| neutral_b | startup | 18 | 17 | 18 | Inhale: its length is the special's own code (the held inhale loop over three subactions); 1 tick from Melee's; left |
| neutral_b | active_end | 58 | 59 | 58 | left (above) |
| neutral_b | faf | 78 | 80 | 78 | left (above; 2 ticks from Melee's) |
| side_b | startup | 24 | 22 | 22 | Hammer: Melee's (a special with a Melee counterpart, METHOD.md section 9; one subaction) |
| side_b | active_end | 25 | 28 | 28 | Melee's |
| side_b | faf | 60 | 60 | 60 | same |
| up_b | startup | 23 | 23 | 23 | Final Cutter: its length is the special's own code (the rise, the drop to the floor, the landing); left |
| up_b | active_end | 52 | 56 | - | not checked: Final Cutter's drop is the special's own code and its length follows the fall (a tick shorter with the pack's movement); left |
| up_b | faf | 87 | 91 | - | not checked (above); left |
| down_b | startup | 14 | -1 | 14 | Stone: Brawl's transformation hits on the ground (a shockwave), Melee's does not; the stone's time is its own code (held or a timer); left |
| down_b | active_end | 15 | -1 | 15 | left (above) |
| down_b | faf | 190 | 210 | 190 | left (above) |
| movement | hop_vx | 0.835 | 0.716 | - | not checked: 0.652 with the pack, the dashing hop's x speed comes out one tick of traction (x the jump's momentum multiplier 0.8) under Melee's: Brawl's jump squat starts after the tick's move, so its first tick still brakes as the dash (METHOD.md section 5, brawl-facts item 6); a rule's business, the attributes are Melee's; 0.064 is 9% of Kirby's slow hop, over the check's 6% (Fox's 0.08 is 5% of his) |
| movement | hop_drift | 23.0595 | 13.912 | - | not checked: 11.796 with the pack (15.2% short, the check's 15%): the hop's speed above over the air time |
| movement | nair_drift | 23.0595 | 13.912 | - | not checked: the same as hop_drift (11.796) |
| movement | slide25 | 18.6247 | 11.56 | - | not checked: 11.704 with the pack (1.2% long, the check's 1%): Brawl's run moves by its run motion (kinetic 14, root motion) and Run_Brake starts from the energies' speed on the release tick, which follows the motion's phase (Pikachu's row has the large case); a rule's business, not Kirby's number |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.16 | 0.16 | 0.16 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 0.95 | 0.85 | 0.85 | Melee's |
| stopping_velocity | ground_friction | 0.0493 | 0.08 | 0.08 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.4 | 1.4 | 1.4 | same |
| stopturn_deceleration | dash_accel_mul | 0.0954 | 0.08 | 0.08 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.371 | 1.4 | 1.4 | Melee's |
| jump_startup_time | jump_startup_time | 4 | 3 | 3 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.85 | 0.9 | 0.9 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 1.79 | 2 | 2 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.3 | 1.4 | 1.4 | Melee's |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.253 | 1.5 | 1.5 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0 | 0 | 0 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0 | 0 | 0 | same |
| gravity | gravity | 0.061 | 0.08 | 0.08 | Melee's |
| terminal_velocity | terminal_velocity | 1.2 | 1.6 | 1.6 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.9 | 2 | 2 | Melee's |
| air_mobility | air_drift_stick_mul | 0.08 | 0.04 | 0.04 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.03 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.85 | 0.78 | 0.78 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.015 | 0.02 | 0.02 | Melee's |
| weight | weight | 78 | 70 | 70 | Melee's (the player, 2026-12-08: weights follow Melee) |
