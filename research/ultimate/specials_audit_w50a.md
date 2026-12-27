# Min Min audit, wave 50 (task a): the stand root, the back air's late turn, the swap from other statuses

Scope: the two leftovers of waves 48c / 49e (divergences ult.tantan.stand-root, ult.tantan.bair-reverse-late) and coverage of what no scenario recorded (the down special in a walk, on a landing, in the air; the up special).
The method is the one of the last waves: one Eden session of joint dumps (`--rdump`, the game's 128 joint matrices per tick) and probe logs (`--wlog @car`), then the sim's own joints printed next to them.

| item | open before -> after | what the window hides |
|---|---|---|
| sp_tantan_swap (side special from a stand, Fox hit by the fist) | compared to 583, items.pos windowed, 316 records after 583 hidden -> compared to 583, **no item window** | 584 .. 899: the fist's box misses Fox's capsule by 0.086 in the sim at 584 where the game hits (the fist is where the game's is to 0.001; Fox's hurtbox pose, the pose-blend family) |
| sp_tantan_w48c_air1 / _air2 (five aerials and the air side special after one / two swaps) | about 40 records each in two stretches (facing, motion, anim_frame, state_frame, prev_state, arm items) -> **0 / 0 of 1800 / 1960** | the arm articles' places and speeds only (ult.tantan.arm-places-open) |
| sp_tantan_w50a_swapair (down special on a short hop's landing, then the side special) | new, 264 -> **0 of 800** | the arm articles' places |
| sp_tantan_w50a_swapair2 (down special in the air in JUMP, then the side special) | new, 264 -> **0 of 800** | the arm articles' places |
| sp_tantan_w50a_swapwalk2 (down special in a walk, stick mostly down) | new, 344 -> **0 of 800** | the hurtbox pick of the hit at 472 and one record of the rope's rewind restart at 501 |
| sp_tantan_w50a_swapwalk (down special in a walk with the stick at 0.5 sideways) | new, 114 differing, compared to 360 | the game goes ATTACK_WALK -> ATTACK_SQUAT and throws the Dragon arm; the sim crouches and swaps (ult.tantan.arm-swap-open) |
| sp_tantan_w50a_usp_g (down special, then the up special on the ground twice) | new, 30 differing -> 0 with the item windows | the up special's four arms (ult.tantan.arm-up-special) |
| sp_tantan_w50a_usp_air (down special, a short hop and the up special in the air) | new, 20 differing -> 0 with the item windows | the air up special's left arm pair |

**The stand root.** The hump of 0.12 .. 0.17 (0.30 the short punch) in the rope's root after a stand start was not the interpolation of the arm partial (wave 49e) and not the arm: the partial's set. The game's partial replaces the pose on the waist's *parent* (the joint under `waist`, the torso's lean) and
everything under it; the sim started at the waist. The game's joint matrices of sp_tantan_swap 576 .. 582 equal the sim's with the lean included to 0.001 on every joint (the rope's chain too), and then the rope's root is no fit at all: it is the arm's `shoulderr1` joint (`shoulderl1` for the left
rope), at the joint's place. `tm_root` rode `bust` + (3.545 along the facing, 0.19 up), which was the same point read off the wrong pose (within 0.05 after a dash, 0.16 / 0.30 off after a stand start). The fist's y is the root's y of the record it is made in (not the live root's).
The ground reach table of the long punch was refit against the exact root (0.001 .. 0.009 more than the dash fit). The jostle box keeps the old set (sp_tantan_nrm_w46b_jab: the game's box does not reach the lean).

**The back air's late turn.** `--wlog @car` (a hook on `FighterSpecializer_Tantan::check_attack_reverse`, main+0x12281C0) shows the game calls the check from the owner's handler of the weapon's link events, one record after the fist's last outward step: plugin tick 379 in
sp_tantan_nrm_w46b_air2 (the fist stops at 379), 1193 in sp_tantan_w48c_air1 (stops at 1193) and 1600 for the air side special; 1753 in _air2's. The sim ran it where the lifted arm helper asks its ray (the arm's start). The back air is a jump that ends 26 .. 29 records after the press; the fist's reach ends 27 records
after it, so after a dash (ATTACK_JUMP lasting 29) the check falls before the fall's first record (the turn at the fall's start) and after an earlier aerial (26) after it (the turn at the landing). The sim's check now runs from the fist at that record; the check sets CHECK_REVERSE_LR too (a second call does nothing), and a turn that
comes at the landing (not in the jump) delays the fist's BACK by one record (landing frame 3, not 2: air1 1201). All three recordings equal the game over their whole length (air1 / air2 0 differing of 1800 / 1960; the windows are gone).

**Down special.** On a landing (LANDING_LIGHT, LANDING), in a walk with the stick mostly down and in the air (JUMP) the press swaps the arm as on a stand (_swapair, _swapwalk2, _swapair2: the Megawatt fist after one press). The press in a walk with the stick 0.5 sideways is the side special in the game.

**What is still open** (divergences.toml): the arm articles' places in every scenario but sp_tantan_swap (the fists' box z, the first record's sweep origin, the end of the reach and the way back: ult.tantan.arm-places-open); the up special's four arms on the ground and two in the air (ropes and fists; ult.tantan.arm-up-special) are not made; the walk press (ult.tantan.arm-swap-open); Fox's capsule at the swap's hit (ult.tantan.swap-fox-edge).
