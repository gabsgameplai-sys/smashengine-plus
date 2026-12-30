# Changelog

What changed in each release, for players. The netplay version says which releases play online together: two builds
with different netplay versions refuse each other's rooms.

## 0.3.1

Netplay version 0x396, the same as 0.3.0: they play online together. Themes are identified by their files, so in a shared
room everyone should run the same release for the Brawl, Smash 4 and Ultimate themes to match.

- The Brawl theme's new look: its select screen backdrop preset (brawl_look), missing from the 0.3.0 bundles, is included.
- The Brawl, Smash 4 and Ultimate themes' looks retuned.

## 0.3.0

Netplay version 0x396: it doesn't play online with 0.2.2 or earlier.

### Match start and end
- Entrances are standardized across games. In a match mixing games, every fighter's entrance starts at the same time and
  ends by GO, so nobody can be hit before they can move. The countdown keeps the stage's game's own timing; an entrance
  too long for it starts early, already partway in when the match appears.
- SSB64's countdown is shortened from about 6.5 seconds to the standard 4, in every match.
- START skips the victory screen: from the moment a match ends (the GAME! sign included), one fresh press by any player
  goes straight to the character select, on every player's screen at once. PRESS START shows from the first frame.

### Cross-game play
- Grabs and throws between any two games: the thrown fighter plays its own game's thrown animation instead of staying
  frozen in its grabbed pose.
- SSB64 Kirby's forward throw no longer drops the victim, or KOs both fighters on tall stages.
- Melee fighters thrown by Brawl fighters or SSB64 Kirby are released into the air instead of landing knocked down.

### Ultimate
- Hitstun corrected: a tumbling fighter could air dodge 2 frames after hitlag; it now waits until frame 41, as in the
  game, whoever hit it.
- Flicking the stick up during hitlag no longer lifts a grounded fighter into the air; DI reads the stick on the first
  frame after hitlag.
- Luigi's grab: the Poltergust's suction cup and its line are drawn, and the grab's reach, pull and throws match the game.
  The Poltergust stays out through the hold and throws.
- Up specials catch the ledge on the way up (K. Rool's Propellerpack and others).
- Shield + A grabs.
- Entrances and their props are drawn as the game draws them (Dr. Mario's pills, Palutena's doors, Samus's capsule,
  Pit's light and more).
- HUD names without a captured name picture use a cleaner font, squeezed to fit their box.

### Smash 4
- Many fighter fixes checked against the game: Greninja, Pac-Man, Diddy Kong, Mega Man, Villager, Pit and Dark Pit, Meta
  Knight, Toon Link, Mr. Game & Watch, Yoshi, Zelda, Donkey Kong, Kirby, Pikachu, Fox, Samus, Olimar, R.O.B., Sonic,
  Rosalina, Mewtwo, Marth, Cloud, Corrin, Bayonetta and others.
- Throws move the thrower the way the game does.
- Fighters slide off ledges at the game's speed after a hit, and a landing stops at the edge unless the stick is held.
- Items: the Banana Peel, Pac-Man's fruit and the Bell, R.O.B.'s Gyro, Mega Man's Charge Shot.
- Sleep, bury and paralysis.
- Effects: sword glints, effect models placed on the right bone, the smash-charge flash. Mr. Game & Watch's held smash
  doesn't shake, as in the game.

### Melee
- The get-up attack is implemented properly, and a jab reset lands back down.
- Kirby's up throw no longer KOs both fighters; airborne throws land as in the game.

### Brawl
- Battlefield's backdrop: the sky no longer covers the distant hills, and the lake has its colour.
- Hitstun checked against the game, same-game and cross-game: it was right.

### Music
- In day-mode matches, a 50% chance of a track from the picked list for the stage's game.
- Real song titles for every picked and stage track; Smash 4 tracks no longer show their file codes.
- Two day-mode menu songs, at 15% of day draws (the night songs stay at 10% of night draws).
- Fixed: no music on a Melee stage when player 1 was from another game, and the character select's track cutting out
  after a match.

### Interface and performance
- A new character select cursor: a triangle, with rings and player colours.
- Faster menus and select screens on low-end PCs (the games page from 20 to 8 ms a frame, the stage select from 13 to
  7 ms on low settings).
- The games page accepts any Ultimate 13.0.x update.

### Stability
- Fixed a memory overrun in Brawl hair, Melee effect banks that read bad data, and stage backdrops that never retried
  after failing to build.

## 0.2.2

Netplay version 0x346, the same as 0.2 and 0.2.1: they play online together.

- Ultimate: a data.arc from a version other than 13.0.2 is now tried instead of refused. Its card on the GAMES screen
  warns that it's an unverified version, and it's left out with a reason if its fighters don't load. Other 13.0.x
  versions should play the same; versions before 13.0.0 won't.

## 0.2.1

Netplay version 0x346, the same as 0.2: it plays online with 0.2.

- The Mii fighters have faces out of the box (they had a plain head unless you made your own); Mii portraits made by
  0.1 or 0.2 are redone once.

## 0.2

Netplay version 0x346: it doesn't play online with 0.1.

Fixes from the first player reports:
- Smash 4 works from extracted title folders (portraits, no crash in the portrait bake); an update is identified by
  code/app.xml.
- No crash when quitting from the select screen, the stage select or a match.
- Ultimate is prepared before it opens, and shows READY only when its fighters load; a replaced data.arc is checked again.
- Ultimate's Miis get their portraits.
- NVIDIA (OpenGL): the model shaders link again (error C1068).
- Smash 4 Villager's Up B has its balloons and helmet.
