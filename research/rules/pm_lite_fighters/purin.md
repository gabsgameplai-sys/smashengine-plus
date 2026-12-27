# Jigglypuff (PM-lite)

Brawl's Jigglypuff keeps Melee's moveset; Brawl slowed her smashes, made her fall slower and drift less. The file and the pack
entries are named by her kind, `purin`. Biggest changes:

* **Movement is Melee's**: gravity 0.0506 -> 0.064, fall speed 0.98 -> 1.3, fast fall 1.372 -> 1.6, air speed 1.269 -> 1.35 with
  Melee's air acceleration (0.08 + 0.05 -> 0.09 + 0.19) and air friction (0.0375 -> 0.05), jump squat 6 -> 5 ticks, jump speed
  1.44 -> 1.6, short hop 1.12 -> 1.05, traction 0.0718 -> 0.09, weight 68 -> 60. The run, fall, fast-fall and air speeds and the
  hop heights play as Melee's (frontend_pmlcheck). Her five air jumps keep Brawl's multi-jump block (not a mapped attribute).
* **Smashes are Melee's**: forward smash 16-24, FAF 50 -> 12-20, FAF 45; down smash 14-15, FAF 53 -> 9-10, FAF 48; up smash
  16-19, FAF 54 -> 11-14, FAF 45 (Melee's 7-10 is out of reach, below).
* **Aerial landing lag is Melee's** (15 -> 20; dair 30 in both); the aerials' windows and interrupts move by a tick or two
  (fair FAF 37 -> 35, bair 33 -> 31; uair's hitbox 8-16 -> 9-12; nair ends with its motion on 50 as Melee's, not on Brawl's
  interrupt 44).
* **Rest hits on its first tick** as Melee's does (a 1-frame hitbox shift); Pound and Sing start a tick sooner and Sing's
  hitbox ends on Melee's tick 125 (Brawl 134).

Judgement calls (the "why" column has each): the up smash: Brawl's smash start is 8 ticks long (the charge's window) and the
generator times one subaction, so Melee's tick 7 cannot be reached; a 3-frame hitbox shift and a 2x windup put the hit on tick 11,
with Melee's 4 active ticks and Melee's FAF 45. Rollout keeps Brawl's length (its own code; 1 tick from Melee's).

Not measured yet (METHOD.md section 2): jab 2, throws, the specials' air versions, the air jumps' heights.

Measured values: `measured/purin.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 5 | 5 | 5 | same |
| jab | active_end | 6 | 6 | 6 | same |
| jab | faf | 17 | 16 | 16 | Melee's |
| ftilt | startup | 7 | 6 | 6 | Melee's |
| ftilt | active_end | 10 | 9 | 9 | Melee's |
| ftilt | faf | 28 | 28 | 28 | same |
| utilt | startup | 9 | 8 | 8 | Melee's |
| utilt | active_end | 13 | 14 | 14 | Melee's |
| utilt | faf | 24 | 24 | 24 | same |
| dtilt | startup | 10 | 10 | 10 | same |
| dtilt | active_end | 12 | 12 | 12 | same |
| dtilt | faf | 31 | 30 | 30 | Melee's |
| fsmash | startup | 16 | 12 | 12 | Melee's |
| fsmash | active_end | 24 | 20 | 20 | Melee's |
| fsmash | faf | 50 | 45 | 45 | Melee's |
| usmash | shift | 0 | - | 3 | Headbutt: the earlier-hitbox shift, 3 frames on the swing (0x5d): Melee's startup lies before the swing's subaction begins (above) |
| usmash | startup | 16 | 7 | 11 | Headbutt: Melee's 7 is out of reach: the swing's subaction (0x5d) begins on tick 9 after Brawl's 8-tick start (the charge's window), and the generator times one subaction; with a 3-frame hitbox shift and the windup at 2x the hit comes on tick 11 (Brawl 16) |
| usmash | active_end | 19 | 10 | 14 | Melee's 4 active ticks, from tick 11 |
| usmash | faf | 54 | 45 | 45 | Melee's end (the start comes 4 ticks later, the recovery is 4 ticks shorter) |
| dsmash | startup | 14 | 9 | 9 | Melee's |
| dsmash | active_end | 15 | 10 | 10 | Melee's |
| dsmash | faf | 53 | 48 | 48 | Melee's |
| dash_attack | startup | 5 | 4 | 4 | Melee's |
| dash_attack | active_end | 15 | 14 | 14 | Melee's |
| dash_attack | faf | 40 | 39 | 39 | Melee's |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 6 | 6 | 6 | same |
| nair | active_end | 29 | 28 | 28 | Melee's |
| nair | faf | 44 | 50 | 50 | Melee's: Melee's nair has no IASA (the motion's end), Brawl's 44 is an interrupt; slower by 6 ticks |
| nair | landing | 15 | 20 | 20 | Melee's |
| fair | startup | 8 | 7 | 7 | Melee's |
| fair | active_end | 20 | 22 | 22 | Melee's |
| fair | faf | 37 | 35 | 35 | Melee's |
| fair | landing | 15 | 20 | 20 | Melee's |
| bair | startup | 8 | 9 | 9 | Melee's |
| bair | active_end | 11 | 12 | 12 | Melee's |
| bair | faf | 33 | 31 | 31 | Melee's |
| bair | landing | 15 | 20 | 20 | Melee's |
| uair | startup | 8 | 9 | 9 | Melee's |
| uair | active_end | 16 | 12 | 12 | Melee's |
| uair | faf | 37 | 38 | 38 | Melee's |
| uair | landing | 15 | 20 | 20 | Melee's |
| dair | startup | 5 | 5 | 5 | same |
| dair | active_end | 27 | 27 | 27 | same |
| dair | faf | 50 | 50 | 50 | same |
| dair | landing | 30 | 30 | 30 | same |
| neutral_b | startup | 16 | 16 | 16 | Rollout: the roll starts on the same tick |
| neutral_b | active_end | 121 | 121 | 121 | same |
| neutral_b | faf | 153 | 154 | 153 | Rollout: its length is the special's own code (the charge, the roll's time and distance); the 1-tick difference is left |
| side_b | startup | 13 | 12 | 12 | Pound: Melee's |
| side_b | active_end | 28 | 27 | 27 | Melee's |
| side_b | faf | 46 | 46 | 46 | same |
| up_b | startup | 29 | 28 | 28 | Sing: Melee's (a fixed animation; the sleep is the hitbox's own property) |
| up_b | active_end | 134 | 125 | 125 | Melee's: the song's hitbox ends 9 ticks sooner |
| up_b | faf | 180 | 180 | 180 | same |
| down_b | shift | 0 | - | 1 | Rest: the earlier-hitbox shift, 1 frame on 0x1e7: its frame-1 hitbox comes on the first tick |
| down_b | startup | 2 | 1 | 1 | Rest: hits on its first tick as Melee's does, with a 1-frame hitbox shift (the first-tick limit, METHOD.md section 3) |
| down_b | active_end | 2 | 1 | 1 | Melee's one tick |
| movement | run_speed | 0.7565 | 1.1 | - | not checked: her run speed attribute is 1.1 in both games, but Brawl's run eases toward it (the Run status's calc_walk_speed, (1 - fraction) x common IC 3127: 1.0856 after 90 ticks) where Melee's reaches it within the measure's 40 ticks; the ease is a rule for every fighter, not her number (her dash starts above her run, 1.4, so it shows most); left |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.16 | 0.16 | 0.16 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 0.7 | 0.7 | 0.7 | same |
| stopping_velocity | ground_friction | 0.0718 | 0.09 | 0.09 | Melee's |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.4 | 1.4 | 1.4 | same |
| stopturn_deceleration | dash_accel_mul | 0.0829 | 0.065 | 0.065 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.1 | 1.1 | 1.1 | same |
| jump_startup_time | jump_startup_time | 6 | 5 | 5 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.7 | 0.7 | 0.7 | same |
| jump_v_initial_velocity | jump_v_initial_velocity | 1.44 | 1.6 | 1.6 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 1 | 1 | 1 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.35 | 1.35 | 1.35 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.12 | 1.05 | 1.05 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 0 | 0 | 0 | same (the air jumps are the multi-jump block's own speeds in Brawl, not mapped: Brawl's) |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0 | 0 | 0 | same |
| gravity | gravity | 0.05056 | 0.064 | 0.064 | Melee's |
| terminal_velocity | terminal_velocity | 0.98 | 1.3 | 1.3 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.372 | 1.6 | 1.6 | Melee's |
| air_mobility | air_drift_stick_mul | 0.08 | 0.09 | 0.09 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.05 | 0.19 | 0.19 | Melee's |
| maximum_h_air_velocity | air_drift_max | 1.269 | 1.35 | 1.35 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.0375 | 0.05 | 0.05 | Melee's |
| weight | weight | 68 | 60 | 60 | Melee's (the player, 2026-12-08: weights follow Melee) |
