# Ultimate: Ganondorf and Dr. Mario specials audit (wave 31, task 47e)

Audit of 2026-11-05 with `tools/ult/ultdiff` (suite windows, then `--open`). Columns as in specials_audit.md: **suite compares** (whole N, or `to T of N`),
**open run** (differing ticks without windows), **what the windows hide**. `hurtboxes.*` is ignored by every `sp_*` scenario (pose family).
"before" is the state at the start of the task (new scenarios: the first run against the new recording).

## Ganondorf (kind ganon)

| move | scenario | suite compares | open before -> after | what the windows hide |
|---|---|---|---|---|
| Warlock Punch, ground, hit (KO) | sp_ganon_hit | to 427 of 700 | 282 -> 282 | the KO hit's stop cut (ult.ganon.punch-hitstop / ult.hit.ko-stop-cut, open, 273 ticks unseen) |
| Warlock Punch, turn (ground + air) | sp_ganon_punch_turn (new) | whole 760 | 0 | nothing |
| Warlock Punch, air (neutral, KO hit on Fox) | sp_ganon_punch_air (new) | to 421 of 520 | 98 -> 98 | the same KO stop cut (hit 412, game's stop ends at 424 with 14 left; third witness of ult.hit.ko-stop-cut) |
| Warlock Punch into a shield | sp_ganon_punch_shield (new) | whole 640 | 0 | nothing |
| Flame Choke, ground, catch + slam | sp_ganon_choke | whole 700 | 12 -> 12 | two jostle windows (ult.jostle.air-ground-push, ult.jostle.getup) |
| Flame Choke at a ledge | sp_ganon_choke_edge (new) | whole 700 | 312 -> 0 | nothing (missing natives GrabModule::is_grab / clear_all) |
| Flame Choke, air catch + slam | sp_ganon_choke_air (new) | to 426 of 640 | 282 -> 0 over 426 | from 427 the stand-up jostle against the lying Fox (ult.jostle.getup, open) |
| Flame Choke into a shield (grab beats the shield) | sp_ganon_choke_shield (new) | whole 640 | 4 | two jostle windows (contact tick 390-393, final stand-up 639), as sp_ganon_choke |
| Wizard's Foot, ground, hits | sp_ganon_foot, sp_ganon_ground | whole 700 / to 673 of 960 | 0 / 13 | ground: the jostle from 674 (landing lag against the flying dummy), items ignored |
| Wizard's Foot at a ledge | sp_ganon_foot_edge (new) | whole 700 | 312 -> 0 | nothing (same missing natives) |
| Wizard's Foot, air | sp_ganon_air (all four in the air), sp_ganon_foot_air (new, hits Fox) | whole 1260 / whole 640 | 2 / 0 | the air foot's first record velocity (2 ticks, ult.ganon.air-foot-first-vel) |
| Dark Dive, ground (grab + throw) | sp_ganon_dive | whole 700 | 0 | nothing |
| Dark Dive, air, still | sp_ganon_dive_air (new) | whole 640 | 1 -> 0 | nothing |
| Dark Dive, air, stick back, ledge catch | sp_ganon_dive_edge (new) | whole 820 | 421 -> 1 | the first record's speeds (ult.ganon.dive-air-stick) |

Verdict: **partial**. Blockers: (1) the knock-out hit's stop cut (Warlock Punch at a kill percent: the game cuts the stop after 12 of 25
ticks; the sim keeps 25; same family as Falcon Punch, `ult.hit.ko-stop-cut` is unread); (2) the stand-up jostle after the Flame Choke (both the
ground and the air slam, a 0.64 push apart); (3) nothing else: the shield and the air Punch equal apart from (1) and (2).

## Dr. Mario (kind mariod; `param_adjust` attack 22 / move -65: ult.adjust.points)

| move | scenario | suite compares | open before -> after | what the windows hide |
|---|---|---|---|---|
| Megavitamins, ground: close / mid / far / at 80% | sp_mariod_close, _mid, _neutral, _pct | whole 420-620 | 0 | nothing |
| Megavitamins, air (2 throws) | sp_mariod_neutral_air (new) | whole 700 | 0 | nothing |
| Megavitamins off the edge (falls past the blast zone) | sp_mariod_sheet_edge (new, with the sheet) | whole 700 | 18 -> 0 | nothing (shot removal under the blast floor, ult.article.shot-blast-bottom) |
| Super Sheet, ground + air | sp_mariod_sheet (new) | whole 620 | 0 | nothing |
| Super Sheet reflecting Fox's blaster x4 + turn | sp_mariod_sheet_reflect (new) | whole 720 | 0 | nothing |
| Super Jump Punch, ground (hits Fox) | sp_mariod_up | whole 620 | 0 | stale windows (pos 439-619 can go) |
| Super Jump Punch, air, + tilted at Fox | sp_mariod_up_air (new) | whole 900 | 0 | nothing |
| Super Jump Punch, ledge catch | sp_mariod_up_edge (new) | whole 820 | 0 | nothing |
| Dr. Tornado, ground (tap-free and 3 B taps) | sp_mariod_down (new) | whole 900 | 417 -> 0 | the event's box names (probe quirk, 4 hits) and hitbox z 0.1 (15 ticks) |
| Dr. Tornado, air (tap-free and 3 B taps) | sp_mariod_down_air (new) | whole 1000 | 537 -> 0 | the same, and Fox's landing one tick early (6 ticks of Fox) |
| Dr. Tornado at the edge | not recorded: the probe holds a stick push ~10 ticks after its release, and the run to the edge cannot stop 12 ticks before the B | - | - | - |
| his own attacks / movement | sp_mariod_jab, _fsmash, movement_mariod(_air), escape_ledge_mariod | whole / fsmash to 440 of 520 | 0 / 29 | fsmash: hit-stop jostle and pos_prev of the first box from 415 |

Verdict: **verified** for the four specials on and off the stage as scripted here (the only windows are the probe's event box naming, one hitbox z
and a one-tick landing); `sp_mariod_up` carries stale windows, and the forward smash window (29 ticks) is the old hit-stop jostle.
