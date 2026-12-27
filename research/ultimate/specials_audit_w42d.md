# Wave 42d audit: normals of Giga Bowser, Meta Knight, Zero Suit Samus, Squirtle

Recorded 2026-11-08 in one headless Eden batch (21 scripts, `tests/ultimate/sp_<fighter>_<move>.txt`). Each script dashes toward an idle Fox on Final Destination and
runs one family. "Whole" = compared to the end of the run; windows are named in divergences.toml and tools/suite.sh.

| Fighter | Scenario | Moves | Status | Window (what it hides) |
|---|---|---|---|---|
| Giga Bowser | tilts | forward tilt (down tilt does not exist), jab | to 420 | forward tilt knockback 5% under (ult.koopag.normals-open); places and jostle speeds (ult.koopag.jostle-push) |
| Giga Bowser | smashes | down, up, forward smash | to 408 | the down smash's frame |
| Giga Bowser | aerials | five aerials after a short hop | to 385 | the hop (the game's is higher) |
| Giga Bowser | grabf, grabubd | Z does nothing (no grab) | to 449 / 465 | the jab flinch variant; the hop |
| Meta Knight | tilts, smashes, aerials, jabrapid | f/u/d tilt and jab, three smashes, five aerials, the rapid jab | whole | single ticks: run-brake step, a jostle overlap, event hitbox names |
| Meta Knight | grabf | grab, two pummels, forward throw | to 477 | the throw hit one record late (ult.metaknight.throw-wait) |
| Meta Knight | grabubd | grab and up throw (THROW_KIRBY), two more grabs | to 440 | the up throw's victim; the down and back throws |
| Zero Suit Samus | tilts | three tilts, jab | whole | none |
| Zero Suit Samus | smashes | three smashes | to 399 | the down smash's attacker hit stop |
| Zero Suit Samus | aerials | five aerials | to 931 | event names, percent float digit, hitbox depth 372-380 |
| Zero Suit Samus | grabf | whip grab, pummels, forward throw | whole | the first two pull ticks' stop_no_stop |
| Zero Suit Samus | grabubd | three grabs and throws | to 440 | the up throw's thrown place and events |
| Squirtle | tilts, smashes, aerials | tilts + jab, three smashes, five aerials | whole | none |
| Squirtle | grabf, grabubd | grab, pummels, forward throw; three grabs | to 480 / 455 | throw knockback 3% / 1.2% under |

Proposed specials level (data/ not edited): unchanged for Meta Knight, Zero Suit Samus and Squirtle (normals now covered; the open items above are throws and single ticks);
Giga Bowser stays unset (the jostle push, hop and tilt knockback are open).
