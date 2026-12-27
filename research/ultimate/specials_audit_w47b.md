# Min Min audit, wave 47 (task 47b): the three recorded specifications of wave 46b

The three Min Min scenarios that wave 46b recorded and the suite skipped now run whole. No new Eden recording was needed: the causes were found in the existing recordings, the
extracted move script of the down air and the lifted status code.

| scenario | differing ticks before | now | cause |
|---|---|---|---|
| sp_tantan_nrm_w46b_dair | 129 | 0 | the down air's script (game_attackairlw) suspends the control energy and sets RESERVE_GRAVITY_STABLE_UNABLE at frame 0 and sets (0.9, -4) at frame 14: Ridley's dive with a sideways speed (ult.tantan.dair-gravity) |
| sp_tantan_smash | window to 992 (993 .. 1260 open) | 0, no window | the same down air at its end |
| sp_tantan_nrm_w46b_air2 | 532 | 0 | the back air is a behind arm (no attack_air_b clip): the sim's stick kind fell back to N; with kind B the lifted code turns her round itself; the behind left fist turns one record earlier on the landing (ult.tantan.bair-turn) |
| sp_tantan_nrm_w46b_arms | 835 | 0 | not the Megawatt / Dragon arms: the recording only uses the left arm, and its tilt and smash hit nothing, so the fist runs its free reach where the sim had the 5-frame reach of the hit recordings (ult.tantan.left-free) |

Still open (divergences.toml): the Megawatt / Dragon right arms after a shield tap (ult.tantan.arm-kinds): PUNCH_KIND_R never changes in the sim, the swap is C++, and the
rope root of the right arm in sp_tantan_swap stands 0.12 .. 0.17 behind the game's, which turns a knife-edge fist hit (584) into the ring's hit one record later.
