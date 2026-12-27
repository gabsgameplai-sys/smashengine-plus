# Min Min audit, wave 52 (task e): the up special's arms, the special press with a tilted stick, the fighter stream's draws

Scope: the open items of waves 45b / 46b / 50a (divergences ult.tantan.arm-up-special, ult.tantan.arm-swap-open, ult.tantan.swap-fox-edge) and Ryu's Shakunetsu Hadoken chain (ult.ryu.shakunetsu-motion-draw).
One Eden batch of 10 scripts (`--wlog "@dbg=357-366 @rand=330-710"`), a second of 9 (the standing presses), a third (a GDB write watch, hung). status_interpreter.md section 68e.

| item | open before -> after | what the window hides |
|---|---|---|
| sp_tantan_w50a_usp_g (down special, up special on the ground twice) | 30 differing behind an item window -> 0 of 1000 | only the hurtboxes (the pose-blend family) and the entrance Arwing (kind 92) |
| sp_tantan_w50a_usp_air (short hop, up special in the air) | 21 -> 0 of 900 | as above |
| sp_tantan_uphit, sp_tantan_air | 0 behind `--drop-item-kind 534 / 536` -> 0 without | nothing new |
| sp_tantan_w52e_cal_hi (ground up special, default arms) | new, 10 -> 0 of 520 | the Dragon's right fist has its own place row; the Ram Ram's (kind 0) is not recorded |
| sp_tantan_w50a_swapwalk (press in a walk, stick (-0.49, -1)) | 114 differing, compared to 360 -> 0 of 800 | the arm articles' fitted places (ult.tantan.arm-reach) |
| sp_tantan_w52e_walk30 / _walk40 (the same press at (-0.3 / -0.4, -1): the swap in the game) | new, 0 | nothing |
| sp_tantan_w52e_walk65 (the same press at (-0.65, -1)) | new, 159 -> 0 of 520 | the arm places |
| sp_tantan_w52e_cal_n / _lw / _y45 / _y60 (standing: neutral, down, (0, -0.43), (0, -0.61)) | new, 0 | nothing |
| sp_tantan_w52e_cal_s / _x40 / _x50 / _d50 (standing: side, tilted sides, (-0.49, -1)) | new, 14 / 19 / 19 / 159 -> 0 | the arm places |
| sp_tantan_swap | compared to 583 -> unchanged | 584 on: the fist's box reaches Fox in the game at 4.265 between centre and capsule against a reach of 4.2 (3 + 1.2), 2 records before the sim's (ult.tantan.swap-fox-edge) |
| sp_mario_up / sp_donkey_uphit | flinch-variant windows -> none, 0 differing | nothing |
| sp_ryu_w47a_c41236 / _c41236h / _b41236 / _slow41236 | windows -> unchanged | Fox's whole record from the first differing launch (477): the pose after the re-picked flinch motion differs at equal motion, frame and rate; the draw is not the cause (ult.ryu.shakunetsu-motion-draw, re-labelled) |

**Up special.** The lifted lua makes the arms; the sim's generate gate admitted only the attack statuses. With the gate open the pair is listed in the game's order and kinds and the attack machinery (reach, BACK, the
owner's end motion) must stay out: regime 6 of ult_ft_tantan_art_special_hi.inc. Rope state 0 (ground) or 11 for 11 records (air), motion frames a record each (the air pair restarts at its 11th), the air fist's capsule is script
0x178604e2ca of tantan_punch1 (damage 9, angle 45, kbg 78, bkb 56, size 4.5), places from per-record tables. Claims ult.w52e.up-arms, ult.w52e.up-places.

**Tilted special press.** The down press is the swap only inside a cone about straight down: (-0.375, -1) swaps, (-0.49, -1) is the neutral arm with the squat stance (CMD_CAT1 0x841840 against 0x840840), (0, -0.61)
swaps, (0, -0.43) is the neutral arm. ATTACK_WALK entered from WALK keeps the walk's squat term (ATTACK_SQUAT follows in the same tick). Claims ult.w52e.special-stick, ult.w52e.attack-walk-terms.

**Fighter stream.** The probe's `@rand` hook (plugin/src/wlog.rs) logs the exported rand / randf (lua callers only). The flinch re-pick is the last draw of its tick (13 of 13 samples), every damage event draws 4 words
before it; the other draws are inlined C++ (not identified: a GDB write watch hung, NOTES.md). Claim ult.w52e.fighter-stream-draws (observed). Other windows that name random / draw were opened (22 scenarios): only
sp_mario_up and sp_donkey_uphit were stale; the rest fail open for other causes.

**What is still open** (divergences.toml): the arm articles' places in every scenario but the ones above (ult.tantan.arm-places-open, ult.tantan.arm-reach); the Ram Ram right arm's up-special places; the swap's other air
statuses and cool-down (ult.tantan.arm-swap-open); Fox's capsule at the swap's hit (ult.tantan.swap-fox-edge); the Ryu chain's pose; the fighter stream's inlined callers.

**Proposed specials level** (data/ is not edited; its line still reads `status = "broken"`, which wave 46b already proposed to leave): `specials` can move from `approximate` to `partial` for Min Min: every recorded
special (neutral, side and up on the ground and in the air, the swap, the tilted presses) equals the game over its whole run, the arms' places windowed outside the up special and the swap (ult.tantan.arm-places-open), the Ram Ram
arm's up special unrecorded, the Dragon beam and the behind arms' tail open.
