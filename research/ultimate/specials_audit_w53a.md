# Rosalina's Luma: place, clip and hits (wave 53a, task 69a)

The ten Rosalina scenarios of wave 51e (sp_rosetta_nrm_dair, _dashatk, _dtilt_jab, _fsmash, _grab_f_grab_d, _grab_u_grab_b, _nair_fair, _usmash_dsmash_ftilt, sp_rosetta_w51e_lumashield, _starbitshield)
compared with the Luma's own item rows (kind 230, id 1000; `tools/tracediff.py --keep-cosmetic-kind 230`), the entry flight left out (ticks 0 .. 139).

| Scenario | Compared to | Equal | First open tick and cause |
|---|---|---|---|
| sp_rosetta_nrm_dair | 454 | follow, jump, dair motion and dive to 472 (velocity), frames, status | 455 the Luma-Fox jostle (ult.w53a.luma-jostle) |
| sp_rosetta_nrm_dashatk | 407 | follow, dash, run, attack start, the clip's Trans step | 408 the Luma's hit (ult.w53a.luma-hit-tick) |
| sp_rosetta_nrm_dtilt_jab | 455 (items to 449) | follow, tilt start | 450 the tilt's add speed (ult.w53a.luma-tilt-start); 456 jostle |
| sp_rosetta_nrm_fsmash | 459 | follow, smash start (13), swing (15) | 460 box / hit record (ult.w53a.luma-hit-tick) |
| sp_rosetta_nrm_grab_f_grab_d, _grab_u_grab_b, _nair_fair, _usmash_dsmash_ftilt | 414 | follow, run-in, brake | 415 jostle |
| sp_rosetta_w51e_lumashield, _starbitshield | 335 / 334 | the Luma's shot start | 336 / 335 jostle |

Specials level proposed: no change (`approximate`); data/ is not edited. Claims ult.w53a.luma-follow, -place, -attack-move, -script-clock, -item-row. Method and open items: status_interpreter.md 69a.
