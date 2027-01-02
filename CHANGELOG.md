# Changelog

What changed in each release, for players. The netplay version says which releases play online together: two builds
with different netplay versions refuse each other's rooms.

## 0.6.0

Netplay version 0x3CF: it doesn't play online with 0.5.0 or earlier.

Loading and netplay

- A room no longer waits forever on a load. Two background builds could each hold one game's files and wait for the other's
  (a match of one game's fighters on another game's stage, with the select screen still preparing them); they now take the
  games in one order. A load that still can't finish says so after a while and the match starts anyway: the models, effects
  or sounds that are missing show up when they arrive (the match itself is never short of anything).
- First loads of an Ultimate stage are much faster: Ultimate's files are read by one program kept open instead of one
  started per file (on a PC with the games on a USB hard disk, Battlefield's first load went from about 25 s to under 7 s).
  A match of two games waits less behind the other game's loading.
- The GAMES screen prepares each game's stages in the background after its portraits (Brawl's and Ultimate's: "STAGES n/N"),
  so a stage's first match loads like a later one. It never holds anything up and pauses during matches.
- Netplay pacing: a steadier tick rate with a smoothed time sync; a room's pause for a late player no longer counts as judder.
  On Linux with Mesa, a match's first frame no longer takes long enough for the room to drop that player.
- Windows: the game no longer stutters every 2 seconds when no GameCube adapter is plugged in (it looked for one every 2 s;
  now only at start, when a device is plugged in or out, and after a read error).

Select screen

- No more waiting for a game to finish "PREPARING": its fighters can be picked and played while their portraits are still
  being made (the official art shows until then). The cell still says PREPARING and how far it is.
- Much less stutter: portraits are read off the main thread, Ultimate's costume names are read at start, the fighter you hover
  loads before the grid's art, and going back to the select screen after a match no longer redraws the match under the hexes
  every frame.
- Smash 4 and Ultimate portraits are made for games given on the command line too (they were never made then), including
  Ultimate's Miis, which need Smash 4.
- The GAMES screen lists every open game as ready: a game given on the command line is shown "from the command line", and a
  library entry that is the same file (spelled another way) is no longer called "standby: another copy is in use".

The match

- Pausing a match freezes its effects and its sounds too.
- Ultimate: a KO takes exactly one stock.
- A performance overlay for chasing stutter: SM_PERF_HUD=1, or Shift+F11 to cycle it (Ctrl+F11 resets it). It shows the
  frame rate, frames over the target, and a heatmap of what each of the last 240 frames spent its time on.

Across games

- Grabs: Donkey Kong's cargo carry works on another game's fighter (SSB64's too); the grabber and the held fighter don't push
  each other, and a held fighter can't end up under the floor.
- Ledges: SSB64 fighters catch another game's ledges from the whole floor edge; tethers and pending catches respect a taken
  ledge.
- Kirby: SSB64 Kirby's Inhale takes another game's fighter, and his forward throw no longer KOs both fighters off the top of
  other games' stages; Brawl Kirby's Inhale pulls in, holds and spits out another game's fighter.
- Moves that touch without hitting (Melee's Raptor Boost and Gerudo Dragon, Peach Bomber) work on other games' fighters.
- Ground projectiles (Pikachu's and Pichu's jolts, Thunder) travel on other games' stages; Pichu's bolts exist.
- Floaty double jumps keep their rise into an air dodge or aerial (Smash 4; Brawl's Ness and Lucas).
- Yoshi's egg holds an Ultimate fighter laid by another game's Yoshi.
- SSB64's star KO on another game's stage fades into that stage's fog.

Ultimate

- Steve: his up smash's block, and his forward smash turns both ways; he can jump out of the minecart 9 frames into the ride,
  as in the game; he bows his head and walks while mining.
- Simon and Richter: projectiles are capped as in the game (no more endless axes and crosses); the held jab's whip.
- Bayonetta: Bullet Arts, the air side special's limits, Wicked Weave's place and turn, the summon suit.
- Isabelle: the fishing rod's catch, the air Lloid Trap (she no longer falls too fast), held items.
- Piranha Plant: Poison Breath's cloud, Long-Stem Strike's tilt stops at the floor.
- Corrin: Dragon Lunge's pin, the Yato's glow, the up smash's arms.
- Inkling: the Super Jump, the Splat Roller's facing and its ink on the floor.
- Mega Man: the Metal Blade, Hard Knuckle, Rock Buster shot and sound, the smashes' steam, the air Rush Coil, the back air.
- Pac-Man: the Bonus Fruit's sounds and hit, the Galaxian's turn.
- Sora's counter and Greninja's Substitute, Sephiroth's Shadow Flare, Min Min's Megawatt, Samus's charge and grapple beam,
  Wario gets back on his bike, Luigi's plunger rope, Young and Toon Link's bomb fuses, Ridley's and K. Rool's effects,
  Incineroar's and Ken's fire, the critical hit's backdrop, eyes and skin shading per motion.
- Fighters' weapons are loaded before the match, not when first used.

Smash 4

- Cloud: the Limit's aura and Limit Cross Slash timing, Cross Slash's look and launch angle.
- Corrin's charges, bite and lance; paralysis from a hit; the shield bubble's look; looped specials on a shield.
- F.L.U.D.D.'s and other particles' sizes; the entrance keeps its shape in the air.

Brawl

- Tabuu: a defeat during a hit's freeze ends the fight (he no longer stands frozen).
- Meta Knight's up taunt, King Dedede's shape, the name tag over a tether grab.

Melee

- Link's bomb rests on a platform it lands on.

## 0.5.0

Netplay version 0x3B5: it doesn't play online with 0.4.0 or earlier.

Controls

- Controls: a controller's or the keyboard's tile on the main menu opens one page with its NAME at the top (the name list,
  NEW and DELETE there) and three cards, GAMECUBE, GENERIC and KEYBOARD, each opening that controller type's settings for
  the name. The controls page lost its name row and the hints that only confused ("SENT TO THE ROOM" and the rest); the
  live display and RE-ORIGIN left the device page (X+Y+START held 3 s on a GameCube controller still re-origins it).
- The name list under a device on the main menu opens beside the devices, no longer over the music controls, and a click
  in it can't reach the volume sliders under it.
- The keyboard is one player's now (two players on one keyboard is gone for now), with new default keys: IJKL the stick,
  WASD the C-stick, Z A, X B, Space jump, Left Shift grab, C shield, semicolon walk, Return START. Your saved layouts keep
  the keys you set; keys you never set follow the new default, and the keyboard page shows a key two actions share in red.
- The keyboard sets the stick's angles the way a box controller does, with the HayBox firmware's Melee values as the
  defaults. Two modifier keys, MOD X (N) and MOD Y (M), give each its own horizontal and vertical strength and its
  diagonal (an angle and a strength, another with shield held); while one is held, the C-stick keys pick four finer
  angles (the C-stick stays still then). Shield + down-diagonal gives the 44.5 degree wavedash / shield-drop angle, and
  left + right held together is neutral. Every angle is editable on the keyboard page, where a stick view shows a dot
  for every combination and the keys held now; RESTORE DEFAULT KEYS restores them. In Melee and Brawl a key's strength
  is now exactly that fraction of a full tilt (the walk key's lean too: before, it read much stronger than its
  percentage there). Online play is unchanged.
- The music slider's 100 % plays at what 80 % was: at full volume the music no longer drowns out the fighters' sounds.

Ultimate

- Steve: his blocks stop at the stage's limit, as in the game, on every game's stages (on another game's stage the box
  is that stage's own size), and he lets go of the ledge as the game does.
- Young Link's bomb can be thrown straight up, and he can pull a new bomb while the last one is still out. Items are
  thrown each way (up, down, forward, back) as in the game; Yoshi's grab hides the fighter he swallows.
- Wario has one bike out at a time; Luigi's plunger in the air reaches as far as the game's; Sonic's face no longer
  vanishes when he faces left.
- Hero: Frizz, Zap and Woosh are the game's weapons, and his MP refills when he comes back. Banjo & Kazooie: Kazooie
  shows in the Breegull Blaster and the forward smash, and the Golden Feathers count right. Terry: his side specials
  and his command inputs.
- Sora's Counterattack and Greninja's Substitute take the hit; a freeze turns its victim toward the hit.
- Effects: Kirby (down air, Inhale, hammer flame, Final Cutter), Yoshi (Egg Lay, Egg Roll), Samus (the charge ball
  grows as it charges, the Morph Ball bomb, the grapple beam), Min Min (the springy arms, the fists along them, the
  arm swap), Byleth (the weapons ride along, the sword's glow, the down air's axe), Sephiroth (Shadow Flare, the
  down smash), Kazuya, Chrom, and the screen shakes of every kind.
- A fighter no longer spins at the end of a turn (Byleth); the hurt and KO faces match the game.
- Fighters no longer die as they come in at the start of a match.

Smash 4

- Bayonetta: Bullet Arts on her jabs, tilts, smashes and forward / back airs; one air After Burner Kick per jump;
  hit out of a smash, her Wicked Weave arm goes away.
- Cloud: Cross Slash's chain and against a shield, Climhazzard's fall, the Limit looks.
- Corrin: the charged Dragon Fang Shot, the lance pin and its kick, the up throw's dragon.
- Pac-Man: the Fire Hydrant can be pushed, hit and launched, and launches fighters standing on it; the Power Pellet
  follows floors and walls.
- Mega Man: the Charge Shot's power by its charge, the up tilt, the Leaf Shield's timing; the Crash Bomb and a latched
  Pikmin turn with the fighter they're stuck to.
- Greninja walks through a turn while holding Shadow Sneak; his water effects, Hydro Pump and F.L.U.D.D.'s stream look
  like the game's.
- Falco's Fire Bird keeps its full speed in the air.
- Shields: hitlag, damage and regrowth timing match the game.

Everywhere

- Half n Half: a sleeping body drops what it was holding, and a player's things never hit their own other body.
- The player tags over the fighters stand at each fighter's own height in Smash 4, Ultimate and Brawl.

## 0.4.0

Netplay version 0x39B: it doesn't play online with 0.3.1 or earlier.

- Night mode is a separate download, the night pack (`smashengine-night-pack-<version>.zip`): the night-only themes, the
  night menu songs, the night victory screen and the songs only night mode plays. The game bundle is about a third the size
  it was (the macOS zip 103 MB, was 356 MB). Put the zip's `data_night` folder beside the game's `data` folder (macOS:
  inside the app, `smashengine.app/Contents/Resources`; Windows and Linux: the game's folder); `README_NIGHT.txt` in it says
  so. Without it the NIGHT button is hidden and the game stays in day mode; your night setting is kept for when the pack is
  back.
- In a LAN room, while a player or spectator without the night pack is in the room it stays in day mode for everyone (a
  night-only theme switches to the host's first day theme). The host's NIGHT button is greyed and says who lacks it
  ("NIGHT: P3 HAS NO NIGHT PACK"); when they leave, the room goes back to night (and its theme) between matches.

- Ultimate 13.0.5 is recognised as a verified version, like 13.0.2: its fighters' code, parameters and animations are
  the same as 13.0.2's, so it loads without the "unverified version" warning.
- Switching themes while a room is open (HOME's theme list, DAY / NIGHT): a switch picked while a match loads or plays
  now waits for the victory screen on every player's machine. Before, one picked as the match loaded could land during
  the loading screen, so the match played with the new theme's costumes and props over a set-up made for the old one,
  and asking for day while an MLG match loaded dropped its cinematic. The netplay version changes (0x398).
- DAY picked while the room is on a night-only theme (WEEB TRASH, MLG, ...) moves the room at once to the theme it started
  on, or to the Default theme when it started on a night-only one.
  Before, the room showed no theme until the next victory screen, kept the night theme's shirts on the fighters, and then
  jumped to a random theme even with REPEAT on.
- Picking Half n Half, the Subspace Army or another theme that changes how the match is set up while on the stage select
  goes back to the character select (everyone still locked; START goes on). Before, the match played as a plain one
  under the new theme: the Subspace Army without its enemies, Half n Half on one stage.
- HOME's theme list rings a theme picked during a match right away, and DAY / NIGHT show a change waiting for the
  match to end.
- Brawl: Sonic's Spring Jump works once per jump: after it, none of his specials comes out until he lands (or is hit),
  as in the game. Before, he could spring again and again in the air. Mr. Game & Watch's Fire likewise works once until
  he lands. The netplay version changes (0x399).
- The player tags over the fighters stand where each game puts them: in Smash 4 and Ultimate a little over the head
  (they sat on Mario's cap), in Brawl at the game's own height.
- Ultimate: the stock count beside the stock icon (past five stocks) is set in the menus' text face.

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
