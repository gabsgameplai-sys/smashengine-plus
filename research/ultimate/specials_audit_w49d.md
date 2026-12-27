# Mega Man's leftovers (wave 49, task 49d)

Scope: the four open items of wave 48b (`ult.rockman.usmash-zero-lag`, `.dtilt-pen`, `.jostle`, `.capture-clip`). No new recording.

| item | state | divergence / claim |
|---|---|---|
| up smash first hit (electric, hitlag_mul 0) | **fixed**: one-frame electric stop; Fox's launch and reaction equal to 452 | claim `ult.hit.elec-zero-lag`; divergence deleted |
| up smash after 453 | open: the airborne Fox's jostle against the grounded Mega Man | `ult.rockman.usmash-jostle` |
| down tilt first record (pen 0.098) | open, the cause is narrowed: the loop tests this box one record late | `ult.rockman.dtilt-pen` |
| up tilt jostle 0.61 / 0.91 | open (same family as the up smash's) | `ult.rockman.jostle` |
| grab clips | **fixed** for the motion kinds, lengths and the pulled / wait frames (the files are in Mega Man's list); the held fighter's place and the damage clip's start frame open | claim and divergence `ult.rockman.capture-clip` |

Windows left in tools/suite.sh: `sp_rockman_nrm_usmash_dsmash` compares to 452 (hides the jostle push of 453 on, the second hit, everything after); the three grab scenarios keep `pos` 456-530, the damage clip's `anim_frame` 494-521 and `state` / `motion` at 512 (hide the held fighter's place and one record of the damage clip); `sp_rockman_nrm_dtilt` compares to 433 (hides the hit's record and what follows); `sp_rockman_nrm_utilt` keeps its jostle / pos windows.

Proposed specials level (data/ not edited): Mega Man stays `approximate`.
