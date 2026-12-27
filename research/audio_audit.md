# Sound audit

`build/sndaudit [--games LIST] [--fighter ID] [--md FILE] [--wav DIR [--reel]] [-v]`
(engine/frontend/tools/sndaudit.c; research/survey/audio.md §6.1). Headless, no speakers. Every fighter
the select screen offers, alone on its game's default stage; each move from standing by the pad (jab,
three tilts, three smashes by stick and by C-stick, dash attack, five aerials, four specials, grab, shield,
the taunts), until the fighter stands again. A move is **performed** if it reached a motion the idle and
jump baselines never play. **Declared**: the sound commands of the motions it reached (sound thread and
game script). **Emitted**: its sound events, each resolved through the game's own adapter as the fighter
in its costume hears it. Costume 0, and costume 1 for the fighters with costume banks.

## Summary

| game | fighter runs | moves performed | silent (declared, none emitted) | moves with unresolved ids | moves with unhandled commands | not performed | wrong voice bank | taunts performed / with sound |
|---|---|---|---|---|---|---|---|---|
| SSB64 | 12 | 239 / 240 | 0 | 0 | 0 | 1 | 0 | 12 / 11 |
| Melee | 25 | 575 / 575 | 0 | 0 | 0 | 0 | 0 | 25 / 23 |
| Brawl | 35 | 862 / 875 | 2 | 0 | 5 | 13 | 0 | 105 / 101 |
| Smash 4 | 61 | 1512 / 1525 | 7 | 1 (2 ids) | 6 | 13 | 0 | 183 / 178 |
| Ultimate | 93 | 2315 / 2325 | 4 | 28 (30 ids) | 5 | 10 | 0 | 279 / 276 |

## Known gaps

Not performed (the move isn't simulated for the fighter, or the tool's pad doesn't make it):
- SSB64: Kirby's neutral special.
- Brawl: Yoshi's, Ness's and Lucas's aerials (their jump doesn't leave the ground here); Pokemon Trainer's
  neutral special. Brawl's tilts come out as the jab for this pad script (Brawl's tilt requirements
  0x2711 / 0x2713 aren't implemented), so the "tilt" rows are the jab's.
- Smash 4: the neutral special of Mii Gunner, Ness, Peach, Charizard, Sonic, Jigglypuff, Villager, Robin,
  Pac-Man, Mega Man, Lucas (the MSC's natives they need); Meta Knight's
  jab (his is Attack100).
- Ultimate: the neutral special of Kirby, Wario, King Dedede, Villager, Shulk, Isabelle, Piranha Plant,
  Banjo & Kazooie, Steve; Meta Knight's jab.

Silent (the move's scripts declare sounds, none played):
- Brawl: Ness's and Lucas's down special (PSI Magnet: its sounds are in the loop the template doesn't
  reach).
- Smash 4: the down special of Link, Ness, R.O.B., Lucas (MSC-driven, sounds in the natives' branches);
  Mega Man's forward tilt (ATTACK_SE, a generic call); Pac-Man's up taunt; Bayonetta's forward tilt
  (walks: the pad).
- Ultimate: Mega Man's forward tilt, Pac-Man's side special and up taunt, Sora's up taunt (their calls
  sit under conditions the sound thread reads false).

Unresolved ids (a sound no bank has, as the adapter reads the banks):
- Smash 4: Bayonetta's `snd_se_Bayonetta_Special_N06_04` (a tone without a stream or a named part).
- Ultimate: Joker's attack voices (sequences none of whose choices is in vc_jack: Arsene's lines?), Wii Fit
  Trainer's neutral special sequence, the Hero's up special sequence, Zelda's up smash, Snake's down
  special, Piranha Plant's down smash, Terry's up taunt, Byleth's up special, Kazuya's landing: labels in
  banks not loaded (an article's, another fighter's) or layered in ways the name rules don't follow.

Unhandled commands (declared, not emitted by the game's interpreter):
- Brawl `0A06` (Pikachu, Zero Suit Samus, Diddy Kong, King Dedede, Jigglypuff: meaning unknown).
- Smash 4 `ATTACK_SE` (Villager, Mega Man), `REG_LANDING_SE` / `PLAY_LANDING_SE_REG`, `EAT_SE`,
  `DAMAGE_SE`, `DAMAGEFLY_SE` (the game picks the sound: not read).
- Ultimate `REG_LANDING_SE` (Peach, Daisy, Meta Knight), `PLAY_SE_SET_HANDLE` (Ike), `SET_TAKEOUT_SE`.

Silent taunts that declare nothing (their taunts make no sound in the data): SSB64 Luigi; Melee Luigi and
Zelda; Brawl Zelda's down taunt and the Pokemon Trainer's three (his Pokemon's taunts play `0C 0A`, the
Trainer's cheer, not simulated); Smash 4 Zelda's down, Rosalina's up, Villager's up and side.

Not in the audit: KO and hit sounds (need an opponent), and the Brawl ZSS whip's own sounds (its code).
