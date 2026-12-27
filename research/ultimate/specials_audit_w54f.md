# The shape-bottom family: where a weapon's first pos_prev gets its height (wave 54, task 54f)

Claims ult.w54f.spawn-centre-offset, ult.w54f.map-coll-nodes, ult.w54f.ink-lag, ult.w54f.koopa-head-open; status_interpreter.md 70f. Method: the probe trace's `x.ultimate.cliff.ecb` (the game's ground shape on every tick) against the sim's rhombus (`ULT_TRACE_ECB=1`) over 565 recordings; P solved from every first record's pos_prev.

| Weapon / fighter | P.y less the founder's ecb side (game) | Before | Now |
|---|---|---|---|
| Bowser's Fire Breath (4 breaths) | +0.200 | pos_prev windowed (4 ticks of sp_koopa_art differ) | offset and radius built; still 4 ticks: the head pose (open) |
| Giga Bowser's breath (9) | +0.600 | 9 pos_prev ticks windowed | 0 (sp_koopag_art 15 -> 6, _w45a_nhold 10 -> 1 differing) |
| Charizard's breath (8) | +3.000 | 4 .. 9 ticks windowed | 0 (sp_plizardon_art / _air 6 -> 2, _flame 10 -> 2) |
| Robin's thunder (8, three sizes) | +1.500 | 1 .. 4 ticks windowed | 0 (sp_reflet_thunder_lv 2 -> 0) |
| Banjo's egg (8) | +1.035 | 5 .. 30 ticks windowed | first records 0; bounces stay (sp_buddy_egghit 5 -> 0) |
| Inkling's ink (8 per run) | 0 at ecb(t - 1) | 3 .. 14 ticks windowed | 0 (sp_inkling_ink / _mid / _long 3 / 4 / 14 -> 0) |
| Pit / Dark Pit air arrow | 0 at ecb(t) | 16 ticks windowed | unchanged: the arrow's own place is 0.14 / 0.44 off (the bow arm's aim pose) |
| Dark Samus's homing missile | 0 | 35 ticks windowed | unchanged (the first record equals; later records) |

Windows left and what they hide: sp_koopa_art / _away / _nhit / _nhold / _air (pos_prev of the first breath record: the head pose), sp_pit_air / sp_pitb_air (the arrow's place and pos_prev), sp_samusd_homing (the homing missile's later records), sp_buddy_art 630 / sp_buddy_wonder 332 (Banjo's blast, another weapon), the bounce records of Banjo's egg (not first records), sp_plizardon_flamehold 417 (a later breath).
Dark Samus's ground shape now uses her own `map_coll_data` (handr): 113 -> 0 of 441 FALL_SPECIAL ticks and 80 -> 6 / 65 -> 5 of the screw / morph statuses over 0.2 off the game's top.

Proposed specials level (data/ is not edited): no change for any fighter. NETPLAY_BUILD_ID: needed. Eden: not used for recording (the one headless launch hung in SDL's HID init and could not be killed; its Eden process, pid 61604, is still in state U).
