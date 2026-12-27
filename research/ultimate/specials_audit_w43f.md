# Wave 43f audit: normals and throws of Charizard, Ivysaur, Piranha Plant and Greninja

Recorded 2026-11-08 in one headless Eden batch (59 scripts, 1386 s under the lock, `tests/ultimate/sp_<fighter>_m_<move>.txt`). Each script dashes from tick 380
toward an idle Fox on Final Destination and runs one move (the aerials after a short hop, the throws after a grab). The stand-off was chosen by sweeping the dash's
release tick in the sim against the fighter's own trace and taking a point whose neighbours (+-4 ticks) hit alike. "Windowed" = compared up to the tick or with the
fields named in tools/suite.sh; every window names a divergence (ult.w43f.*, ult.sword.*).

Moves per fighter (13 each, Piranha Plant 16): jab (three taps), forward / up / down tilt, dash attack, neutral / forward / back / up / down air, grab with two pummels and
the forward throw, back / up / down throw; Piranha Plant also forward / up / down smash (the other three already had smash scenarios).

| Fighter | Open differing ticks before windows | Equal whole | Windowed (what it hides) |
|---|---|---|---|
| Charizard | jab 35, utilt 60, dashatk 67, fair 12, nair 1, bair 1, dair 1, grab_f 1, grab_d 54, grab_u 124 -> 17 after the THROW_KIRBY fix | ftilt, dtilt, uair, grab_b | jab from the third tap; utilt and dashatk to the touch (knife-edge reach); dair last box; grab_d from the throw; grab_u from the hit (flight) |
| Ivysaur | bair 72, dair 33, dashatk 69, ftilt 3, grab b/d/f/u 57 / 62 / 87 / 57 -> 55 / 60 / 85 / 55 after the high pull, nair 78 | jab, utilt, dtilt, fair, uair | bair, dair, nair after their first hit; dashatk to the touch; ftilt box z; the four throws' pull offset |
| Piranha Plant | jab 55, ftilt 8, utilt 19, bair 31, nair 38, fsmash 84, grab d/f/u 16 / 1 / 8 | dtilt, dashatk, fair, uair, dair, usmash, dsmash, grab_b | jab from the second tap; fsmash from the hit; nair and bair after the first hit; utilt box list |
| Greninja | bair 83, dair 73, ftilt 40, grab d/f 7 / 3, utilt 6 | jab, dtilt, dashatk, nair, fair, uair, grab_b, grab_u | bair, dair, ftilt after their first hit; throw start records; jostle |

25 of the 59 equalled the game with no window and no fix; all 59 pass the suite with the windows (hurtboxes left out as in the other sp_* scenarios).

Fixed: Ivysaur's grab holds the victim in the high pull / wait motions (`ult.sword.capture-hi`, edited in place); THROW_KIRBY (status 227), the special up throw of Charizard
and Meta Knight, was unimplemented for Charizard (the holder stayed in CATCH_WAIT's motion and the victim was never thrown) and now runs from lua2cpp_common with its
thrown event (`ult.catch.throw-kirby`): sp_plizardon_m_grab_u 124 -> 17 differing; Meta Knight's two throw scenarios still equal.

Proposed specials level (do not edit data/): unchanged ("approximate"). Normals of all four are now covered; the open items above (Charizard's up-throw flight, Ivysaur's pull
offset, the first hit's launch of the aerials) are small and listed in divergences.toml.
