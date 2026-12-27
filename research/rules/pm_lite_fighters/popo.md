# Ice Climbers (PM-lite)

Brawl's Ice Climbers keep Melee's moveset; Brawl lengthened their end lag, made them floatier and gave them much more air
control. The file and the pack entries are named by Popo's kind, `popo`; Nana (Brawl ftKind 0x10, Popo's files; Melee's PlNn.dat
has the same attributes) reads entries of her own, so the generator writes every Popo entry for `nana` too (`PARTNERS` in
tools/pm_lite_gen.py) and the check tests her attributes. Her moves are measured through Popo only (she is not playable alone).
Biggest changes:

* **Movement is Melee's**: gravity 0.077 -> 0.1, fall speed 1.2 -> 1.6, fast fall 1.68 -> 2.0, air speed 0.7708 -> 0.7 with
  Melee's weak air acceleration (0.08 -> 0.027), jump squat 4 -> 3 ticks, jump speed 2.35 -> 2.6, short hop 1.645 -> 1.4,
  weight 92 -> 88. The run, fall, fast-fall and air speeds and the hop heights play as Melee's (frontend_pmlcheck).
* **End lag is Melee's**: jab FAF 28 -> 16, forward tilt 33 -> 28 (startup 9 -> 6), up tilt 49 -> 42, down tilt 31 -> 29, up
  smash 50 -> 44, down smash 45 -> 36 (hitbox 9-17 -> 6-11), dash attack 42 -> 38, fair 57 -> 55.
* **Down air starts on Melee's tick 3** (Brawl 9; a 4-frame hitbox shift and a 2x windup) and lands with Melee's 25 (Brawl 42).
* **Aerial landing lag is Melee's**: nair and bair 15 -> 20, uair 30 -> 32, dair 42 -> 25 (fair 20 in both).

Judgement calls (the "why" column has each): the hitbox shifts on down smash (2 frames) and down air (4); Ice Shot's hammer has
no hitbox in Brawl (only the block), left; Belay's end is the helpless fall, left; Squall Hammer's single subaction is timed to
Melee's window; Blizzard is the same.

Not measured yet (METHOD.md section 2): jab 2, throws, the specials' air versions, Nana's own timing (through Popo's).

Measured values: `measured/popo.txt` (frontend_pmlcheck, no pack). The generated entries: `data/packs/pm_lite.toml`, section
"fighters".

| move | field | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| jab | startup | 4 | 4 | 4 | same |
| jab | active_end | 7 | 7 | 7 | same |
| jab | faf | 28 | 16 | 16 | Melee's: the first jab's recovery plays at about 2.7x (Melee's interrupt is 12 ticks sooner) |
| ftilt | startup | 9 | 6 | 6 | Melee's |
| ftilt | active_end | 12 | 9 | 9 | Melee's |
| ftilt | faf | 33 | 28 | 28 | Melee's |
| utilt | startup | 8 | 8 | 8 | same |
| utilt | active_end | 26 | 26 | 26 | same |
| utilt | faf | 49 | 42 | 42 | Melee's |
| dtilt | startup | 8 | 8 | 8 | same |
| dtilt | active_end | 11 | 11 | 11 | same |
| dtilt | faf | 31 | 29 | 29 | Melee's |
| fsmash | startup | 11 | 13 | 13 | Melee's |
| fsmash | active_end | 13 | 14 | 14 | Melee's |
| fsmash | faf | 48 | 47 | 47 | Melee's |
| usmash | startup | 13 | 14 | 14 | Melee's |
| usmash | active_end | 18 | 18 | 18 | same |
| usmash | faf | 50 | 44 | 44 | Melee's |
| dsmash | shift | 0 | - | 2 | the earlier-hitbox shift, 2 frames on 0x60 (the swing): Melee's tick 6 is the swing's second tick |
| dsmash | startup | 9 | 6 | 6 | Melee's, with a 2-frame hitbox shift (the swing's subaction 0x60 begins on tick 5: the clock alone would play its 4 windup frames in one tick) |
| dsmash | active_end | 17 | 11 | 11 | Melee's |
| dsmash | faf | 45 | 36 | 36 | Melee's |
| dash_attack | startup | 11 | 11 | 11 | same |
| dash_attack | active_end | 12 | 12 | 12 | same |
| dash_attack | faf | 42 | 38 | 38 | Melee's |
| grab | startup | 6 | 7 | 7 | Melee's |
| grab | active_end | 7 | 8 | 8 | Melee's |
| grab | faf | 30 | 31 | 31 | Melee's |
| nair | startup | 6 | 6 | 6 | same |
| nair | active_end | 23 | 23 | 23 | same |
| nair | faf | 46 | 46 | 46 | same |
| nair | landing | 15 | 20 | 20 | Melee's |
| fair | startup | 19 | 19 | 19 | same |
| fair | active_end | 20 | 22 | 22 | Melee's |
| fair | faf | 57 | 55 | 55 | Melee's |
| fair | landing | 20 | 20 | 20 | same |
| bair | startup | 8 | 8 | 8 | same |
| bair | active_end | 11 | 11 | 11 | same |
| bair | faf | 36 | 36 | 36 | same |
| bair | landing | 15 | 20 | 20 | Melee's |
| uair | startup | 6 | 6 | 6 | same |
| uair | active_end | 23 | 23 | 23 | same |
| uair | faf | 30 | 30 | 30 | same |
| uair | landing | 30 | 32 | 32 | Melee's |
| dair | shift | 0 | - | 4 | the earlier-hitbox shift, 4 frames on 0x66: Melee's hit on tick 3 |
| dair | startup | 9 | 3 | 3 | Melee's, with a 4-frame hitbox shift (the clock alone would play 8 frames in 2 ticks); the windup then plays at 2x |
| dair | active_end | 51 | 52 | 52 | Melee's |
| dair | faf | 64 | 64 | 64 | same |
| dair | landing | 42 | 25 | 25 | Melee's |
| neutral_b | startup | -1 | 15 | - | Ice Shot: Brawl's swing has no hammer hitbox (only the ice block, an article: not a timing); left |
| neutral_b | active_end | -1 | 20 | - | not checked (above); left |
| neutral_b | faf | 60 | 60 | 60 | the same |
| side_b | startup | 9 | 10 | 10 | Squall Hammer: Melee's (a special with a Melee counterpart, METHOD.md section 9; its travel is the spin's own code, the timing of its single subaction is tuned) |
| side_b | active_end | 54 | 52 | 52 | Melee's |
| side_b | faf | 70 | 70 | 70 | same |
| up_b | faf | 154 | 151 | - | Belay: not checked: the end is the helpless fall and its landing (Landing_Fall_Special, a rule's business); left |
| down_b | faf | 80 | 80 | 80 | Blizzard: the same |

| attribute | Melee name | Brawl | Melee | ours | why |
|---|---|---|---|---|---|
| walk_initial_velocity | walk_accel_mul | 0.085 | 0.085 | 0.085 | same |
| walk_acceleration | walk_accel_base | 0.1 | 0.1 | 0.1 | same |
| walk_maximum_velocity | walk_max_vel | 0.96 | 0.95 | 0.95 | Melee's |
| stopping_velocity | ground_friction | 0.035 | 0.035 | 0.035 | same |
| dash_and_stopturn_initial_velocity | dash_initial_velocity | 1.4 | 1.4 | 1.4 | same |
| stopturn_deceleration | dash_accel_mul | 0.0736 | 0.05 | 0.05 | Melee's |
| stopturn_acceleration | dash_accel_base | 0.04 | 0.02 | 0.02 | Melee's |
| run_initial_velocity | dash_max_velocity | 1.388 | 1.4 | 1.4 | Melee's |
| jump_startup_time | jump_startup_time | 4 | 3 | 3 | Melee's |
| jump_h_initial_velocity | jump_h_initial_velocity | 0.57 | 0.6 | 0.6 | Melee's |
| jump_v_initial_velocity | jump_v_initial_velocity | 2.35 | 2.6 | 2.6 | Melee's |
| ground_to_air_jump_momentum_multiplier | ground_to_air_jump_momentum_multiplier | 0.8 | 0.8 | 0.8 | same |
| jump_h_maximum_velocity | jump_h_max_velocity | 1.4 | 1.4 | 1.4 | same |
| hop_v_initial_velocity | hop_v_initial_velocity | 1.645 | 1.4 | 1.4 | Melee's |
| air_jump_v_multiplier | air_jump_v_multiplier | 1 | 1 | 1 | same |
| air_jump_h_multiplier_q | air_jump_h_multiplier | 0.9 | 0.9 | 0.9 | same |
| gravity | gravity | 0.077 | 0.1 | 0.1 | Melee's |
| terminal_velocity | terminal_velocity | 1.2 | 1.6 | 1.6 | Melee's |
| fastfall_terminal_velocity | fast_fall_velocity | 1.68 | 2 | 2 | Melee's |
| air_mobility | air_drift_stick_mul | 0.08 | 0.027 | 0.027 | Melee's |
| air_stopping_mobility | aerial_drift_base | 0.01 | 0.02 | 0.02 | Melee's |
| maximum_h_air_velocity | air_drift_max | 0.7708 | 0.7 | 0.7 | Melee's |
| horizontal_momentum_decay | aerial_friction | 0.015 | 0.02 | 0.02 | Melee's |
| weight | weight | 92 | 88 | 88 | Melee's (the player, 2026-12-08: weights follow Melee); Nana's too (her entries are Popo's, the generator's PARTNERS) |
