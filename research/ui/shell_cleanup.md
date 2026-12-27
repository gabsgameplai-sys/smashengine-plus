# The high-level UI's cleanup (2026-12-10)

The ship plan's "High-level UI" items (research/ui/ship_plan.md): the shell's pages outside a room's select screens and matches.
Every button on each page, what it does, and what was removed or folded and why. Code: `engine/frontend/app/shell.c`,
`overlay.[ch]` (the settings table), `shell_online.c` (the online pages), `ctlscreen.c` / `ctlroom.c` (controls).

"Debug flag" below means `$SM_SHELL_DEBUG=1`: the developer's entries come back with it. Nothing a test or tool drives was
removed outright; the command-line routes (`--assets`, `--shell-screen ...`) are unchanged.

## HOME, no session

| Button | Does | Change |
|---|---|---|
| PLAY LOCAL | starts a local session (the room's select screen) | kept |
| PLAY ONLINE | the online pages | kept |
| GAMES (n ready, n failed) | the games page | kept; its stop is now named "GAMES" for `--shell-nav` |
| CONTROLS | the controls profiles (ctlscreen) | kept |
| SETTINGS | the settings page | kept |
| QUIT | quits | kept |
| BONUS: TROPHIES | the trophy gallery | kept, renamed TROPHIES (a player's extra, the trophy-rain themes build on it) |
| BONUS: ASSETS | the asset browser (every model, texture, motion of the games) | **debug flag only**, labelled ASSETS (DEBUG): a developer's tool; `--assets` still opens it |
| day / night (sun / moon) | the night mode setting | kept (PB-W-DAYNIGHT's) |
| volume sliders (master, music, effects) | the three volumes, live | kept: the night popup points at the music slider (ship plan "Day and night") |
| device tiles | a connected device's page (player slot, keys, re-origin) | kept; better icons (below) |

## HOME, over a session

| Button | Does | Change |
|---|---|---|
| RESUME | back to the session | kept |
| STOP GAME / ROOM + LEAVE ROOM | end the local session / the room screen and leaving it | kept |
| TAKE A SEAT (spectators) | ask for a seat at the next select screen | kept |
| PLAYERS' PROFILES / ROOM INPUT RULES | each player's controls profile, the room's input rules (ctlroom) | kept (tests drive them) |
| GAMES, CONTROLS, SETTINGS, QUIT, TROPHIES, day / night, sliders, devices | as above | as above |

## GAMES

| Button | Does | Change |
|---|---|---|
| BACK | HOME | kept |

The tiles became cards in one row: the game's colour (the select screen's hue), name, year and console, the media to scale, the
state with the version, the fighters the copy has, what is wrong or going on (an import's bar), the file in play and the formats
it takes. The drop hint says what to drop.

## SETTINGS

Before: one scrolling list of 41 cyclers with raw names ("GPU SYNC (LATENCY)", "INTERPOLATE (+LAG)", "GC ADAPTER: DIRECT",
"CSS LAYOUT (ROOMS YOU HOST)", 12 "SHOW ..." debug layers) and no explanation; BACK; APP / EMU sound buttons with the pad router.

After: tabs (Q / E, a pad's shoulders, or left / right on a tab), each row a label, a one-line explanation and its value.

| Tab | Rows |
|---|---|
| VIDEO | fullscreen, vsync, frame pacing, GPU sync, interpolate, HUD, bloom, character select layout, portraits |
| AUDIO | sound (on / muted), master, music, effects, voices, normalize music |
| CONTROLS | P1-P4 keyboard half and gamepad slot, keyboard walk, GameCube adapter (direct / system driver), Brawl shield |
| NETWORK | input delay, room size, spectators (the defaults of rooms you host), UDP port (a text field), relay server (opens its page) |
| FOLDERS | games (opens the games page), themes folder (a text field; the default shown faint), import cache and settings folders (read only) |
| DEBUG (debug flag) | pad router input, debug shapes (F4), game camera (F7), portrait test effect, the 12 debug layers |

| Removed / moved | Why |
|---|---|
| the 12 SHOW ... layers, DEBUG SHAPES, GAME CAMERA | debug views of the sim: DEBUG tab (debug flag); F4 / F7 still toggle the two |
| PADROUTER INPUT (PLAYTEST) | the playtest rig's router: DEBUG tab (debug flag); `--padrouter` unchanged |
| PORTRAIT EFFECT | test effects (hue / skin cycle, rim glow): DEBUG tab |
| VOLUME: ... rows | kept, in AUDIO, named MASTER VOLUME / MUSIC / EFFECTS / VOICES |
| APP / EMU sound buttons | unchanged: shown only while the pad router is on |

## DEVICE

| Button | Does | Change |
|---|---|---|
| PLAYER SLOT | which player the device is | kept |
| (keyboard) the 15 keys, RESTORE DEFAULT KEYS | rebind a key half | kept |
| (pad) BUTTONS AND DEADZONE: CONTROLS | the player's controls profile | kept |
| (pad) BRAWL SHIELD | Brawl's partial-press shield, for every pad | **moved** to SETTINGS > CONTROLS: it is every pad's, not this device's |
| (GameCube) RE-ORIGIN | take the sticks' origin now | kept |
| BACK | HOME | kept |

## The other pages

Not changed (other tracks own them; listed for completeness): CONTROLS (profile, NEW / COPY / RENAME / DELETE, USED BY P1-P4, the
six tabs, BACK), PLAY ONLINE (HOST A ROOM, JOIN A ROOM, RELAY SERVER, BACK), HOST A ROOM (UDP port, TEST MY PORT, password,
MAX PLAYERS, MAX SPECTATORS, INPUT DELAY, START HOSTING), JOIN A ROOM (address, recent hosts, password, JOIN), RELAY SERVER
(USE THIS RELAY, NO RELAY), ROOM (kick, START NOW, CLOSE ROOM / LEAVE ROOM), TROPHIES, the report page.

Duplicates left on purpose: the online pages' MAX PLAYERS / MAX SPECTATORS / INPUT DELAY are the same settings as SETTINGS >
NETWORK (set while hosting, or ahead of time); HOME's sliders are AUDIO's master, music and effects (one click away while
playing, and the night popup's target).

Found dead: the report page (send the developer this machine's logs) has had no entry on HOME since it was dropped there; only
`--shell-screen report` reaches it. Not restored here (it needs the page's open action from the settings page); a follow-up
could add a "REPORT A PROBLEM" row.

## Also in this pass

- The background outside a room is always the Flag theme's (`main.c theme_backdrop`): a room's theme backdrop no longer shows
  on HOME (before: `--theme melee_menu` put Melee's menu backdrop behind HOME).
- Menu music: an installed game's own menu track while no session runs (FRONTEND.md "The high-level UI's look and sound").
- Controller icons: the GameCube tile uses the traced art (its whole half, filled buttons) instead of the button cluster alone;
  the generic pad's body edge is a curve into the grip instead of a straight cut (tools/art/gen_controller_art.py).
