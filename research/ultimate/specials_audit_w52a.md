# Specials audit, wave 52a (Lucent Star hop, Pichu's flight launch, Pyra / Mythra back throw)

| Item | Scenario | Differing ticks before -> after (open, no windows) | Left |
|---|---|---|---|
| Lucent Star: the fighter's fall after the first hit, the star's own pull launch | sp_elight_w50e_airstar | first difference 345 -> 360 (355 -> 344 ticks incl. the item window) | damage energy brake at 360, places, jostle |
| Pichu back air on Fox in flight: launch, stop motion, re-hit motions | sp_pichu_nrm_dair_bair | 113 -> 13 | attacker's landing energy in its stop 479 .. 490, hitbox 492 |
| Back throw box and its no-reaction hit | sp_elight_nrm_grab_b / sp_eflame_nrm_grab_b | 135 -> 14 / 136 -> 13 | sword place at 600 .. 606, dry-run events |
| Giga Bowser jostle | sp_koopag_w50e_* | unchanged (not solved) | pushed speed for the oversized box |
| Pichu forward throw release | sp_pichu_nrm_grab_f_grab_d | unchanged (not solved) | release place 545 |

Proposed specials level (data/ not edited): unchanged for Pyra, Mythra and Pichu (approximate).
