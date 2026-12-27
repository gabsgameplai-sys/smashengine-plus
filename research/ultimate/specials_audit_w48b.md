# Mega Man's Rock Buster and arm articles (wave 48, task 64b)

Scope: the two articles Mega Man's C++ makes when a normal raises `FIGHTER_ROCKMAN_INSTANCE_WORK_ID_FLAG_ROCKBUSTER_SHOOT` (wave 47e's windows, divergence `ult.rockman.buster-article`), and the
three other Mega Man divergences of that wave. No new recording: the traces of 47e (`sp_rockman_nrm_*`, the pair log of the forward tilt and down tilt in the cache volume) held everything the model needed; the
sim's bone dump (a temporary build-only print of every joint's world place at a tick, not committed) named the two joints.

## What changed

| Scenario | Differing ticks before (windows removed) | After | Windows left |
|---|---|---|---|
| `sp_rockman_nrm_ftilt` | 81 (to 433 compared) | **0 of 516, items included** | none |
| `sp_rockman_nrm_jab` | 99 (to 437 compared) | **0 of 537, items included** | none |
| `sp_rockman_nrm_nair` | 0 (items dropped) | **0 of 634, items compared** (Rock Buster 460 .. 483, arm 454 .. 459) | none |
| `sp_rockman_nrm_fair`, `_dashatk` | 0 (items dropped) | 0, items compared | none |
| `sp_rockman_nrm_usmash_dsmash` | to 450 (items dropped) | to 450 with the arm of 444 .. 449 compared; from 451 416 differing | to 450: `ult.rockman.usmash-zero-lag` (new, not articles) |
| `sp_rockman_nrm_dtilt`, `_utilt`, `_bair`, `_grab_b / _f / _u` | windowed | unchanged windows, items compared (no false arm) | `ult.rockman.dtilt-pen`, `.jostle`, `.capture-clip`, `ult.hit.air-contact-flicker` |

All 25 `sp_rockman_*` scenarios pass (the Metal Blade, Crash Bomber x6, Leaf Shield, Rush Coil ones are unchanged).

## The articles

- **Rock Buster (kind 325)**: the normals' `generate_article_enable(ROCKBUSTER)` (jab, forward tilt, neutral air) is the make: the sim already ran it, the table row and `rb_*` (in `ult_ft_rockman_art_buster.inc`) are the model. It
  stands at the joint `0x5eb263e0d` (child of the buster hand's `0x461fccbdd`), flies 2.5 a record for 24, takes its box from the agent's game script (sizes 3.3 / 2.2 / 1.8), is gone at a hit, and takes no id when it hits on
  its own record (claim `ult.rockman.buster-flight`). The forward tilt's and the first jab's 3.78 is the fighter's 1.0 and the shot's 2.0 in one tick; the log keeps the fighter's box for the reaction
  (`ult.rockman.buster-merge`, `resolve_victim`: the shared same-tick merge takes the last contact's, which here is the weapon's).
- **Right-arm article (kind 339)**: a model-only article for the arm's form change, from the expression scripts' `notify_event_msc_cmd(0x1f5b14bb65, ARM, FORM, frames)` and the shoot statuses; motion
  `0x11c8c7c2d0` (6 records) for the change to the buster, `0xaff85fe2c` (36 records) for the venting at the end of the smashes (`ult.rockman.arm-article`). Placed at the joint `0x461fccbdd`.
- **A fit in the common code that the window had hidden**: the forward tilt's SHOOT_WAIT starts its clip at the arm clip's frame, read after that record's step (`ult.rockman.inherit-arg`, keyed to Mega Man).

## Not done

- **Up smash's first hit** (new, `ult.rockman.usmash-zero-lag`): set knockback, hitlag_mul 0, electric: the game starts Fox's reaction the record after; the sim leaves him frozen. Three attempts (an electric box without a stop is not an
  electric stop; the LEAVE_STOP line at the top of the next tick) did not give the game's reaction. The rest of the scenario (the down smash's arm at 647, the second and later hits) is therefore not verified.
- **Down tilt** (`ult.rockman.dtilt-pen`): the pair log shows `pen 0.098` for a sweep whose capsule test gives 1.04; the capsule numbers (`cap c1 / c2`) were read but no rule found.
- **Jostle** (`ult.rockman.jostle`) and **capture clips** (`ult.rockman.capture-clip`): the three clips' files are not found under Fox's, Mega Man's or the common folder by the usual naming (every `<letter><nn>capture{pulled,wait,damage}rockman.nuanmb` was hashed against the folder listings: none present).
- The wait / walk / jump / landing shoot statuses and Mega Man's other arm forms (specials) are untraced.

**Proposed specials level (data/ not edited):** Mega Man stays `approximate`: jab, forward tilt and neutral air now equal the game with the articles; the up and down smash, down tilt, up tilt and the grabs keep named windows.

**NETPLAY_BUILD_ID: needed** (sim behaviour: two new articles, the Rock Buster merge in `resolve_victim`, Mega Man's inherit frame). Not edited here. UltExt unchanged (instance flag 0x200000EB, instance ints 0x100000C4 / C5 are Mega Man's own free ids).
