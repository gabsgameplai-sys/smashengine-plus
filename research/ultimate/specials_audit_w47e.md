# Normals and throws audit: Mega Man (Rockman), Pac-Man, Little Mac, Palutena (wave 47, task 63e)

Four fighters with 13 to 15 specials scenarios each and no normals or throws. 49 scripts (`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, one to three moves each, inputs only) were made
by `tools/ult/ultnrm.py --strict` (dash or walk to a stand-off the sim chose, attack an idle Fox, wait for both to stand still) and recorded in ONE Eden session (49 scripts, about 27 s
each, 1331 s with the lock held; headless). Mega Man 12, Pac-Man 11, Little Mac 12, Palutena 14 scripts. A second, short lock hold (two scripts) took the game's hit-loop pair log for Mega Man's
down tilt and the power-multiplier writes of his forward tilt.

First comparison: 8 of 49 equal. Now 49 of 49 pass: 24 with at most the item windows, 25 with the windows named below (`tools/suite.sh`, arms "wave 47e"). Every scenario ignores `hurtboxes.*`.
Pac-Man's scenarios drop the game's item kinds 322 and 92, Little Mac's 244, 245 and 92 (the KO meter's gauge items and Fox's arwing item: the sim does not model them, as the older
scenarios of the two fighters), Mega Man's 325, 339 and 92.

Specials level proposed (data/ is not edited): Pac-Man, Little Mac and Palutena could move toward verified for the ground and air normals and the throws (every move below compares equal
or with a named window that hides no hit). Mega Man stays `approximate`: five of his normals (jab, forward tilt, neutral air, up and down smash) raise the Rock Buster shoot flag and the
sim makes neither of his articles (ult.rockman.buster-article), his grab hangs the victim in clips the cache has no file for (ult.rockman.capture-clip) and his down tilt hits a record early.

Not covered (ultnrm --strict found no clear stand-off against an idle Fox on the floor, three grids each, as in waves 44 and 46): up air for all four; back air for Pac-Man, Little Mac and
Palutena; Pac-Man's up tilt; Little Mac's down grab (his script lost the move: no stand-off) and back air; Mega Man's down air and down grab; Palutena's pummel beyond the one in the grab
scripts; Little Mac's KO Punch (needs the gauge: sp_littlemac_ko / ko3 cover it) and the Final Smashes. The specials of all four are covered by the older scenarios (Mega Man 13: Metal Blade,
Crash Bomber x6, Leaf Shield, Rush Coil; Pac-Man 13; Little Mac 15; Palutena 15).

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| Little Mac and Palutena hold the grabbed fighter in the high pulled / wait / damage motions (claim ult.w47e.capture-hi; cap_holder_hi) | 8 grabs | fixed: 82 / 70 differing records -> 1 / 11 (the finish-camera event and one motion frame) |
| Pac-Man's down throw (three 1.5 hits and the throw) stops both fighters for one record at every hit (disable_hitlag dropped as for Ryu and Ken; claim ult.pacman.throw-hitlag) | sp_pacman_nrm_grab_d | fixed: 130 -> 6 |
| A fighter's sphere reaching a hurtbox by 0.0427 does not hit: Mega Man's neutral air capsule at 460 (claim ult.hit.weak-min-depth, the threshold 0.04 -> 0.044; the hits that hit are 0.0462 and up) | sp_rockman_nrm_nair | fixed: a hit the game never made -> equal (with the article windows) |
| The slide of a blown fighter's landing runs off the floor's end when its step passes it by 1.36 (Shulk's stopped at 0.24; claim ult.hit.landing-slide-limit, Tier 4) | sp_littlemac_nrm_ftilt | fixed: 71 -> 0; sp_shulk_artw42 still equal |
| Pac-Man's and Little Mac's scenarios: the game's items 322, 244, 245 (and Fox's 92) are not modelled | 23 scenarios | item windows (ult.pacman.fruits-hydrant-trampoline for 322; the gauge items of Little Mac as sp_littlemac_w42g_*) |
| The rapid jab out of a tap pressed in the jab's hit stop (Palutena 467, Little Mac 480, Mega Man) | 3 jab scripts | windowed to the record before (ult.w46e.jab-100: now four scenarios) |
| Mega Man's Rock Buster (kind 325) and right-arm (kind 339) articles are made by his C++ on ROCKBUSTER_SHOOT and the arm's hit is the forward tilt's 3.78 | ftilt, jab, usmash_dsmash | windowed (ult.rockman.buster-article); the neutral air's articles do not hit and compare equal |
| Mega Man's grab clips (capture_pulled_rockman, _wait_, _damage_) have no animation file in the importer's list | 3 grabs | windowed (ult.rockman.capture-clip) |
| Mega Man's down tilt: the game's penetration for the sweeping sphere is 0.098 at 434 (the sim's 1.04) and the hit is a record later | sp_rockman_nrm_dtilt | windowed to 433 (ult.rockman.dtilt-pen; the pair log is in the cache volume) |
| Mega Man's jostle push after a dash (0.61 against 0.91) | sp_rockman_nrm_utilt | windowed (ult.rockman.jostle) |
| The finish-camera dry-run event and the thrown fighter's first places | Pac-Man back / down throw, Little Mac and Palutena throws | windowed (ult.grab.finish-camera-event, ult.w46e.dthrow-place: the shared ones) |
| A blown fighter at the floor's end in a hit stop is moved off the floor by the game | Little Mac nair / fair, utilt / dtilt | windowed (ult.hit.damage-no-stop) |
| The hitbox's z flickers by 0.1 for a few records | Mega Man bair, Palutena nair / fair, utilt | windowed (ult.hit.air-contact-flicker) |
| One float step of a launch | Palutena dsmash, utilt | windowed (ult.w47e.float-step) |

## Windows left and what they hide

Mega Man's jab, forward tilt and up / down smash compare to the first hit the articles change (433 .. 450); the rest of those scripts is unchecked, so the buster's flight and hit and the arm's
hit are unverified. His three grabs ignore the victim's place and clip frames, so the pull, wait and throw's hit equal only in state and events. Palutena's and Little Mac's jab scripts compare to the record before
the rapid jab (466 / 479): the rapid jab itself equals the game in sp_tantan_jab and hits_jab_rapid. The throws hide one event and the thrown fighter's first records. The scripts that carry only the item
windows compare whole.

## Eden

Session 1: 49 boots, headless, under the lock (1331 s); session 2: two scripts with `--wlog` (power_mul_status writes: no 3.0 anywhere: the forward tilt's 3.78 is not a multiplier) and `--pair`
(the hit loop's per-pair stages). Traces: `build-sim/ultimate/sp_{rockman,pacman,littlemac,palutena}_nrm_*.jsonl` (new files); research logs under the cache volume (`w47e/rec2`).
