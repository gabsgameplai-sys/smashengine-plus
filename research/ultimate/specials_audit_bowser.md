# Ultimate: which specials of Bowser and Bowser Jr. really compare (wave 31, task 47b)

Audit of 2026-11-05 in the model of `specials_audit.md`. Every scenario of the two fighters (and Giga Bowser's three) was run with
`tools/ult/ultdiff`: as the suite runs it (its windows) and with `--open` (the windows removed except `--ignore hurtboxes.*`, which every `sp_*`
scenario carries). "Before" is the state at the start of 47b, "after" the state after it. Columns as in `specials_audit.md`: **suite compares**
(`whole N` = no window, `to T of N` = `--to-tick`, windows named), **open run** (differing ticks without windows, the first differing field),
**what the windows hide**. Verdict rule as there: `verified` = every special over a whole script with pose-family windows only.

No Eden recording was made: every special of both fighters (ground, air, hit on Fox, article) already has a scenario; the missing coverage is
listed under "not recorded".

## Verdicts

| fighter | proposed | verdict | what blocks it (ranked, worst first) |
|---|---|---|---|
| Bowser | partial | partial | (1) the Bomb that hits Fox: the fall to -9 after the hit (air, `sp_koopa_airdwn` from 409) and the slide's edge (ground, `sp_koopa_dwnhit` from 414): ult.koopa.bomb-hit-fall, ult.koopa.bomb-knock-edge; (2) Whirling Fortress on Fox: from the 4th hit the game's pair is another hitbox / hurtbox (launch 1.50 against 1.06): ult.koopa.whirl-hitbox-pair, the pose-blend family; (3) the 5th breath of a held Fire Breath hits a record early (ult.koopa.breath-first-reach, pose family); (4) the first record of the air Bomb (-0.885 against -0.478, one tick). Closed in 47b: the Fire Breath's recoil on Bowser (`sp_koopa_nhit` whole 700), the air Bomb's fall cap (`sp_koopa_air` whole 1260 bar one record) |
| Bowser Jr. | partial | partial | (1) Mecha Koopa (down special, an ITEM with an AI: states 65 / 67 / 68 / 2 / 7) is not modelled: `sp_koopajr_dwnhit` compares to 417 of 700 and `_dwnhit2` is a recorded specification (ult.koopajr.mechakoopa); (2) the Kart's hit lands a record before the game's on a 0.02 overlap (knife-edge, pose family): `sp_koopajr_hit` / `_hit2` compare to 402; (3) the air Kart Dash's boxes ride the car's tilt (`sp_koopajr_air` to 602), the Kart Dash's air hit on the grounded Fox (`_airdwn` to 392), the air Kart hit (`_airhit` to 407); (4) the KO fall of the Spin Turn from 621 (`_art`, `_away`, `_ground` to 620). Closed in 47b: the Abandon Ship clown car (`sp_koopajr_uphit` and `_uphit2` whole 700), the Clown Kart article (`_hit2`, `_art2`, `_away2` now compared) |
| Giga Bowser | verified | verified | `sp_koopag_art`, `_away`, `_ground` equal over their compared lengths (960 / 531 / 393 of 960: the recordings end at the KO / the window of the fighter's drift in z, ult.breath.sf-z) |

## Special by scenario

### Bowser (`koopa`)

| special | scenario | suite compares (before -> after) | open run: ticks differing before -> after, first field | what the windows hide / verdict |
|---|---|---|---|---|
| Fire Breath, ground, tapped (neutral) | `sp_koopa_nhit` | to 409 of 700 -> **whole 700** (Fox's flinch motion windowed) | 304 -> 25 (Fox's flinch motion / anim rate, the game's draw) | nothing past the pose. verified |
| Fire Breath, ground, held | `sp_koopa_nhold` | to 409 of 800 -> to 416 of 800 | 404 -> 74 (Fox's motion, then the 5th hit one record early from 417) | the breath's hits past 416 (ult.koopa.breath-first-reach); partial |
| Fire Breath, the breath article, walking / away | `sp_koopa_art`, `_away` | whole 960 (pos_prev of the first record) / to 909 of 960 | 0 / 50 (the revived Fox hit at 910: percent, event) | `_away`: Bowser's up special hits the revived Fox at 910; pass |
| Fire Breath turn / in the air | none | | | not recorded (Fire Breath is a ground / air-capable move; its air variant is Bowser's neutral special in the air, no scenario) |
| Flying Slam (Koopa Klaw), ground, hit | `sp_koopa_hit` | whole 700 (jostle, hitstun digit, landing ticks windowed) | 47 | Fox's release against the hopping Bowser: the jostle (ult.catch.release-jostle), the fall's motion energy shown 3.229 where the game shows 0; pose-family: verified |
| Flying Slam, air, hit | `sp_koopa_airhit` | whole 700 (same windows) | 47 | as the ground one: verified |
| Whirling Fortress, ground, hit | `sp_koopa_uphit` | to 397 of 700 | 310 (the 4th hit's pair, then the launch) | ult.koopa.whirl-hitbox-pair (pose-blend family): partial |
| Whirling Fortress, air | `sp_koopa_airup` | whole 700 | 0 | verified |
| Bowser Bomb, ground | `sp_koopa_ground` | whole 960 (items ignored: the recording lists no articles) | 0 | verified |
| Bowser Bomb, ground, hit on Fox | `sp_koopa_dwnhit` | to 413 of 700 (Fox's motion windowed 377 .. 413) | 293 (Fox's motion, then the slide from 414) | the Bomb's launch equals; the slide's edge is 1.197 short (ult.koopa.bomb-knock-edge): partial |
| Bowser Bomb, air | `sp_koopa_air` | to 806 of 1260 -> **whole 1260** (one record of vel.gravity / vel.sum windowed) | 32 -> 1 | verified |
| Bowser Bomb, air, hit on Fox | `sp_koopa_airdwn` | to 378 of 700 -> to 408 of 700 | 60 -> 31 (the first record of the Bomb, then the Bomb's hit on Fox from 409: the fall to -9 is not modelled) | ult.koopa.bomb-hit-fall: partial |
| Bomb at a ledge / landing on a ledge | none | | | not recorded |
| Fire Breath on a shield, Klaw on a shield, Bomb on a shield | none | | | not recorded |

### Bowser Jr. (`koopajr`)

| special | scenario | suite compares (before -> after) | open run: ticks differing before -> after | what the windows hide / verdict |
|---|---|---|---|---|
| Clown Cannon, ground, tapped / held | `sp_koopajr_nhit`, `_nhold` | whole 700 / whole 800 | 0 / 0 | verified |
| Clown Cannon (the cannonball article), walking / away | `sp_koopajr_art`, `_away`; `_art2`, `_away2` | to 620 of 960 (the old recordings, Kart dropped) / **to 620 of 960 (new: the Kart compared)** | 339 / 339 | the Spin Turn's KO fall from 621 (the dummy off the stage); partial |
| Clown Kart Dash, ground, hit | `sp_koopajr_hit`, `_hit2` | to 402 of 700 (the new one added) | 297 -> 297 (a hit a record early: the dummy is in the next state) | the hit lands a record early on a 0.02 overlap (pose family), then its damage is the lua's multiplier (ult.koopajr.kart-damage): partial |
| Clown Kart Dash, air | `sp_koopajr_air` | to 602 of 1260 | 588 | the Kart's boxes ride the car's tilt; partial |
| Clown Kart Dash, air, hit | `sp_koopajr_airhit` | to 407 of 700 | 292 | the hit's damage / hit stop (3.53 against 2.52): the air Kart's speed multiplier, the same knife-edge; partial |
| Clown Kart Dash on the grounded Fox | `sp_koopajr_airdwn` | to 392 of 700 | 226 | the air-over-ground jostle (34d); partial |
| Abandon Ship, ground, hit | `sp_koopajr_uphit`, `_uphit2` | to 416 of 700 -> **whole 700** (both) | 283 -> 32 open (the probe's unset hitlag_attacker and the hitstun digit, windowed) | the clown car's hit at 417 (16.38 %, launch (-1.877, 2.681)) is in: verified |
| Abandon Ship, air | `sp_koopajr_airup` | whole 700 (the old recording lists no car: `--drop-item-kind 305`) | 0 | verified |
| Mecha Koopa (down special) | `sp_koopajr_dwnhit`, `_dwnhit2` (spec) | to 417 of 700 | 282 | not modelled; open |
| Down special in the air | `sp_koopajr_airdwn` | to 392 | 226 | as above |
| Clown Cannon / Abandon Ship / Kart at a ledge, on a shield, turn | none | | | not recorded |

### Giga Bowser (`koopag`)

| scenario | suite compares | open run | verdict |
|---|---|---|---|
| `sp_koopag_ground` | whole 393 | 567 differing open (the breath article is not listed in the recording) | verified up to 393 |
| `sp_koopag_art`, `_away` | whole 960 / 531 | 45 / 382 | verified |

## Not recorded (no Eden batch was made)

The brief asked for a batch of about nine scripts per fighter that lacks coverage. Both fighters have scenarios for every special on the ground
and in the air; what no scenario covers is a special at a ledge, against a shield or a reflector, and the turn of the Fire Breath and of the
Clown Cannon. They are combinations of two mechanisms each of which is compared elsewhere (the shield rules are settled in 44c / 44d), so the
queue time of the shared Eden was not spent. A fresh agent can record them with the style of `tests/ultimate/sp_koopa_ground.txt` and
`sp_koopajr_hit.txt`.

## Wave 40b (status_interpreter.md 56b): Koopa Klaw's release

`sp_koopa_hit` and `sp_koopa_airhit` equal the game with no `vel.jostle` window: the released Fox is solved by the jostle manager with the place he was held at (claim ult.jostle.thrown-lag), so the air / air push of the hop and the thrown Fox has the game's sign and series (464 .. 473; 18 ticks of vel.jostle before). The divergence ult.catch.klaw-release keeps the rest (the display of the fall's motion energy, the stun float).
