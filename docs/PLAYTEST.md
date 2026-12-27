# Playtesting a fighter against the original game

Trace tests check what a script can reach. Once a fighter is about half ported, a person playing it finds the rest
faster. A **verify session** boots the original game in its emulator and our app with the same fighter. You play both
with one GameCube controller, switching back and forth without unplugging anything, and drop markers where something
looks wrong. Afterwards **one report** is written from your notes and the session's facts (`session.json`), with every
finding ranked H/M/L (§5). With `--record`, every marker can be replayed on our side exactly (§6).

Parts: `tools/padrouter` (the pad router), `tools/dev/smdev.py verify` (a session), `tools/emu_match.py --padrouter`
(the emulator side), the app's `--padrouter`, `--players`, `--bots [--bots-idle]`, `--record` and `--replay`, and
`tools/playtest` (a launcher window that starts sessions and queues and lays the windows out, §9).

## 1. Run a session

```sh
tools/dev/smdev.py verify melee marth                 # the usual case
tools/dev/smdev.py verify melee marth --stage battlefield --opponent sheik
tools/dev/smdev.py verify ultimate steve --solo       # our side 1v1 as well
tools/dev/smdev.py verify melee marth --record        # our side recorded too, for --replay (§6)
tools/dev/smdev.py verify --replay $SM_CACHE_DIR/playtest/melee/marth/<stamp> --marker 3
```

What happens:

1. `padrouter` starts and opens the adapter. It says so, or why not: missing, or held by Dolphin, Cemu, Eden or our
   app (GAMECUBE ADAPTER: DIRECT in settings, DEBUG tab). It retries every 2 s.
2. The emulator boots straight into a 1v1 of the original game (`emu_match.py --padrouter`, windowed): your fighter on
   port 1 against `--opponent` (default Fox). The match is long: 10 stocks and 10 minutes (`--stocks N`, `--minutes M`;
   Smash 4 and Ultimate take the time only; our app takes `--stocks N` and has no timer). The opponent is a level-3 CPU
   in SSB64, Melee and Brawl (`--emu-cpu N` for another level); Smash 4's and Ultimate's play routes make it a CPU
   unless `--human-port 2`. **Melee's CPU stands still (idle) until you toggle it** with our app's P2 combo (§2);
   `--no-emu-cpu-idle` or `--bots-on` makes it fight from the start. SSB64's and Brawl's CPUs fight from the start.
   `--emu-cpu 0` or `--human-port 2` makes the emulator's P2 a second human on the router's pad 2.
   **Melee and Brawl boot fast.** Dolphin reads the disc instantly (`Core.FastDiscSpeed`, a per-run override never written
   into its settings) and the probe runs the emulator unthrottled and muted until the match's first tick, then at speed
   1.0 with the sound back. The probe's log says `boot: N fields in S s (F fields/s)`; a few hundred fields/s is the fast
   boot, about 60 is a boot paced at speed 1. The first tick is the one where the fighters exist, before Ready/GO, so
   nothing you press counts before the switch. `--console-timing` boots at the console's timing instead. Brawl asks to
   create its save at boot; `emu_match.py` makes it once with a headless boot in the tool-managed Dolphin settings copy.
   Melee has no such prompt.
3. Our app boots a **four-player cross-game testbed**: your fighter as P1 plus three well-ported fighters of three other
   games (drawn from the session's seed; `--seed` repeats a draw, `--opponents ssb64:pikachu,brawl:fox,...` chooses),
   played by the app's CPUs (its bot, `bot.c`). **They stand still (idle) until you toggle one** (§2; the app's `--bots
   2,3,4 --bots-idle`); `--bots-on` starts them fighting. `--dummies` means no CPU at all. `--human-port 2` makes P2 the
   router's pad 2 (a second controller) **on both sides**. `--solo` is a 1v1. The stage is `--stage` (both sides) or the
   fighter's game's default; Ultimate's is Final Destination (`end`). Mixed matches run on any stage of the five games.
4. You play. **Both games are open** and **the pads go to the emulator first** (`--start engine` to begin on our app;
   with `--no-emulator` our app is the default). Our app shows the routing and its CPUs on its top-left lines and goes
   **silent while the emulator is live alone**; otherwise it plays its sound (smdev uses the real audio driver, the dummy
   one only with `--headless`). Covered by the emulator's window, our app keeps loading and playing; it only stops drawing.
5. Quit our app (or Ctrl-C the command, or the launcher's End session) to end the session. Our app and the emulator are
   stopped together, then the router (only the ones this session started), and the session's facts are added to
   `session.json`. It takes about a second; smdev prints each part's time and `session.json` keeps `end_seconds`.

**Listening to one side** (to judge the other's sound effect coverage) is live: see §2.3. `smdev verify ... --mute
emu|engine|both` only sets the **start** state; the default starts with both audible.

**The original game's music is off by default** (`--music on|off` on smdev and `emu_match.py`), so only sound effects
and voices play in the emulator while you compare feel. The probe sets the game's own music volume to 0 in play mode
only (traces never get it): SSB64 the BGM sequence player's volume, Melee the audio library's music volume, Brawl the
sound system's BGM balance multiplier. Presentation only; nothing the simulation or a trace reads changes. Smash 4 and
Ultimate accept the option and ignore it. Evidence: `research/{ssb64,melee,brawl}/claims.toml` `*.audio.bgm-volume`;
the check is `tools/test_emu_music.py` (ctest `tools_emu_music`, headless, nothing audible).

The session folder (`$SMDEV_PLAYTEST_DIR`, default `$SM_CACHE_DIR/playtest/<game>/<fighter>/<stamp>/`) holds:

- `router.jsonl`: every pad change with the side it went to, every switch, marker and CPU change, timestamped.
- `session.json`: the setup and commands, and at the end the session's facts: `markers` (time, live side, note, our
  app's tick), `cpus` and `emu_cpus`, `emu_p2`, `recording`, `ended`, `end_seconds`.
- the app's (`engine.log`) and the router's logs, and with `--record` our side's recording, `engine.smr` and
  `engine.smr.markers`.

The emulator's own log is not copied into the folder (Cemu and Eden may print key material).

## 2. The pad combos

From any port: **hold L and R fully (both clicks) and Z, the "router chord", then a D-pad direction, a face button or a
C-stick direction for 0.5 s**:

| with the chord | does |
|---|---|
| D-pad up | switch: our app ↔ the emulator (from mirror: back to the side that was live before) |
| D-pad down | mirror on/off: both sides get the pad |
| D-pad left | a marker: numbered, logged with the time and the live side; our app flashes `MARKER n` |
| D-pad right | **the sound**: both heard → the emulator alone → our app alone → both (§2.3) |
| B | the **P2 CPU**: idle ↔ fighting (our app's, and the emulator's in Melee) |
| X / Y | our app's **P3 / P4 CPU**: idle ↔ fighting |
| A | **every CPU**: all fighting if any is idle, else all idle (each side by its own CPUs) |
| Start | **place**: every fighter of the match goes to its mark and stands (below), on both sides |
| C-stick left / right | **slower / faster** one step: 1x, 0.5x, 0.25x, 0.125x, on both sides (§2.2) |
| C-stick down | back to **1x** and running |
| C-stick up | **pause / resume** both sides |
| C-stick right, while paused | **one game tick** on both sides (held 0.15 s, repeating about 6 a second) |
| C-stick up-right / up-left | **the next / previous three opponents** of a `--rotate` session (§13), both sides |

The chord alone is ordinary play (a shield grab with both triggers) and passes through, and so is the C-stick alone.
Once a D-pad direction, a face button or a C-stick direction joins the chord, that port reads neutral on **both** sides
until L, R and Z are all released, so the combo doesn't taunt, shield or attack. Two keys at once are no combo. The
C-stick counts as held in a direction past 50 of its ~76 travel with the other axis under 25. A game sees the chord's
first few frames, which is the cost of a combo no match produces.

A CPU toggle works from either side's routing. Our app acts on its `--bots` players only and shows it as `CPUS: P2 IDLE
P3 ON  P4 IDLE` on its top-left line plus a big `P3 CPU ON` for two seconds. An idle CPU gets a neutral pad in a match; on
the results and select screens it plays on as before. Its frames are recorded like any player's, so a replay needs no
toggle state and stays exact.

**Place (chord + Start, `padrouter place`, F8 in our app).** The games spawn their fighters in different places, so a
synced comparison starts from nothing in common. Place puts every fighter of the match at a fixed **mark** on both
sides, whenever you press it: P1 and P2 at 30 units either side of the centre (SSB64: 900), P3 and P4 at 10 (300), the
floor's Y under them, facing the centre, no speed, standing. Percent, stocks, held items and the match clock stay.
The marks are `data/playtest/marks.toml` (per game and stage, in that game's own units, with a default per game; its
header says how they were measured). Our app reads it itself and `tools/emu_match.py` resolves the same numbers for the
emulator's probe (`--marks "x,y,facing;..."`). The router counts each place (`place_seq` in the stream, padlink.h),
logs it (`"ev":"place"`) and every client applies each new one once.

- **Our app** (all five games, local play): between two ticks, a debug edit of the sim (`sim_place_fighter`,
  sm_split.c). Each fighter is woken at its mark as a split match's twin is (Wait on the floor line under the mark,
  speeds zero, hitlag and hitstun gone, the facing set) and `PLACED` shows for two seconds. It does not go through the
  pads, so a **recorded session, a replay and netplay refuse** it (`PLACE: NOT WHILE RECORDING`, `IN A REPLAY`, `IN
  NETPLAY`): a recording holds only each tick's pad frames and stays exact. `--place-at T,T,...` does it at those session
  ticks (tests and captures).
- **The emulator**: Melee, Brawl and Ultimate. The probe writes each fighter's position, speeds and facing at the next
  tick and makes the game itself stand it in Wait (`research/melee/claims.toml` `melee.playtest.place-*`,
  `research/brawl/claims.toml` `brawl.playtest.place-*`, `research/ultimate/claims.toml` `ult.playtest.place-*`). It
  stands within a tick or three; a fighter in hitlag is placed when the hitlag ends; one that is dead, on its revival
  platform or in its entrance is left alone. Brawl asks the game's own status request queue for Fall, then Wait on
  landing (docs/porting/brawl-facts.md §13). Ultimate's place runs in the Skyline plugin
  (`probes/switch/plugin/src/place.rs`, `probes/switch/NOTES.md` "Place"): it lets go of a ledge or a grab, writes the
  position, ground and facing, clears every energy, and asks the status module for Wait. The plugin has no socket, so
  `emu_match.py` holds the router subscription and hands it the place count through a file on the emulated SD card. A
  trace script's `place <tick> <port> <x> <y> <facing>` line does the same at that tick (tests). Marks are measured for
  Final Destination and Battlefield; on another stage the fighter is stood at the default y and falls to that stage's
  floor.

The emulator's CPU (Melee) takes the same commands: the Melee probe subscribes to the router as an emulator probe
(`tools/padrouter/prcpu.c`, role `emu_cpu`) and applies each command to its CPU port by our app's rule (`pl_bot_apply`),
so B flips both P2s and A each side's CPUs. Idle is the game's own training-mode **Stop** (CPU kind 0): the fighter
returns to the floor and stands in Wait, an ordinary fighter you can hit and KO. Fighting is the VS CPU (kind 4) at the
session's level (`research/melee/claims.toml` `melee.cpu.*`). The probe reports its CPU to the router, which logs it
(`"ev":"emu_cpus"`), shows it in `status` (`emu_cpus=2:off`) and records it in `session.json`.

### 2.1 SSB64 (place not yet) and Brawl (place done, CPU commands not yet)

Known gaps on the emulator side. **Place is not done for SSB64** (the router, the marks and our app are; a press moves
only our app's fighters). `m64probe` already holds the router subscription (`--cpu-router PORT`), so the hook is to take
`prcpu_place_pending(m64probe_router())` at each play tick and write each fighter's position from `--marks`, zero its
velocities, set its facing and put the game in a standing state.

Their CPU commands are also not wired:
- **SSB64**: write `FTStruct.computer.behavior` between `nFTComputerBehaviorStand` (idle) and
  `nFTComputerBehaviorDefault` (fighting) with `computer.trait = nFTComputerTraitNone`, which is what training mode's dummy
  menu does (`src/sc/sc1pmode/sc1ptrainingmode.c:sc1PTrainingModeUpdateDummyBehavior` in the decomp).
- **Brawl**: the training mode's CPU setting and the AI controller's mode field need finding first (tier 3/4,
  `research/brawl/claims.toml`), then the same `prcpu` hookup as Melee's.

### 2.1.1 Resolved: Brawl's place left the status request queue wrong

Place used to leave Brawl's status request queue inconsistent: a later request (Yoshi's egg escape, Samus's Bomb end, Pit's
Wings of Icarus end) went to a slot the game never drained and the fighter's status became `0xCCCCCCCC`. The queue
(`soStatusModuleImpl+0x4c`, an `soArrayVector<long, 8>`) keeps a **write cursor** in its ring word, one past the newest
element; the probe's `status_request` (`probes/dolphin/brawl_probe.c`) now writes at the cursor and moves it on. Claim
`brawl.playtest.place-queue`; test `tools_emu_place_brawl_specials` (`tools/test_emu_place.py --game brawl-specials`).
If an "only after a place" oddity shows up again, compare the fighter's modules with a never-placed fighter's in a trace
first (`BRAWL_PROBE_PEEK`).

### 2.2 Speed, pause and step

To catch a small visual difference in a fast move, slow **both** sides down, pause them, and step them one game tick at
a time. **Press place first** (chord + Start / F8) to put both sides at the same marks, **then** slow or step: the two
sides start their matches at different moments, so only place (and the tick lock's pads) lines them up.

| control | does |
|---|---|
| chord + C-stick left / right, 0.5 s | slower / faster one step (1x, 0.5x, 0.25x, 0.125x); while paused: nothing (no stepping back) |
| chord + C-stick down, 0.5 s | 1x and running |
| chord + C-stick up, 0.5 s | pause / resume (the speed is kept) |
| chord + C-stick right, **paused** | **one game tick** after 0.15 s held, then another every 0.16 s while held |
| `padrouter speed 1\|0.5\|0.25\|0.125`, `pause`, `resume`, `step [N]` | the same from a shell (`step` pauses first; N up to 200) |
| our app: F12, Shift+F12, Ctrl+F12, Ctrl+Shift+F12, Alt+F12 | pause / resume, one tick (repeats while held), slower, faster, 1x. F5 / F6 are the inspector's own pause and step of our app alone; these go through the router |

The pad reads neutral on both sides while a chord + C-stick is held, so a step is of whatever the fighters were doing when
you paused. The router holds the state (`speed` 0..3, `paused`, `step_seq` in the stream: padlink.h; `status` shows
`speed=0.25x paused=1 steps=N`), so both sides always agree and a late subscriber gets the current state (and no old
step). A router that goes quiet reads as 1x, running, so a pause is never stuck on a dead router. Every change is in
`router.jsonl` (`"ev":"speed"`) and `session.json` (`speeds`).

- **Our app** (`main.c` `speed_update`, `prclient_speed`): the accumulator that turns wall time into ticks runs at the
  speed's fraction of its rate; paused, no tick runs and a step runs exactly one. The picture is at the new tick with no
  interpolation blur. The display clock (the camera's smoothing, the only wall-clock-driven presentation) is scaled
  alike. A badge `0.25x` / `PAUSED` / `PAUSED STEP n` shows top right while it is not 1x running. Sound is muted whenever
  the speed is not 1x or it is paused. Only the pacing changes: the sim never reads a clock, so **a recording made slowed
  or a replay played slowed or paused is exact**. Netplay refuses (`SPEED: NOT IN NETPLAY`). Without a router the keys
  work on our app alone. `--speed-at MS:CMD,...` (tests) applies commands at wall-clock ms since the match began.
- **Dolphin (Melee, Brawl)**: the probe is a router client (`--cpu-router`, play mode only) and `probe_play_tick`
  (dprobe.c) is the gate at each match tick's start. The speed goes to Dolphin's own emulation speed (`set_speed`, probe
  ABI 5, ProbeHost.cpp on the `probes` branch: `Main.Core.EmulationSpeed` in the run-private config layer, with audio
  muted, volume 0 and VSync off while it is not 1; 1x deletes those keys again; the system volume is never touched).
  Pause and step hold the tick in the gate on the CPU thread between two ticks, and `stopping()` ends the wait when the
  emulator is stopped. **One step is one probe tick** (`tools/test_emu_speed.py`). The games' own pause and slow modes
  are not used. Traces never change: the gate exists in play mode only. A place while paused waits for the next step, so
  after placing on a paused emulator step a few ticks.
- **mupen64plus (SSB64)**: `m64probe --cpu-router PORT` subscribes in play mode and calls `m64probe_speed_gate(tick)` at
  each match tick's start. The core takes `M64CORE_SPEED_FACTOR` in whole percent (100, 50, 25, 12 for 0.125) and the
  audio is muted while not 1x. Pause and step hold the CPU at the debugger breakpoint with the window's events pumped
  (the core's `ADVANCE_FRAME` steps a video interrupt, not a game tick). A `--headless` m64probe with a router keeps the
  speed limiter on, since without it the core ignores the factor.
- **Not done**: stepping back; Smash 4 and Ultimate (no tick hook in their probes).

Also: **F9** in our app drops a marker and **F8** a place (through the router when it is there, so both sides);
**Shift+F2 / F3 / F4** toggle our app's P2 / P3 / P4 CPU and **F10** all of them (our app only, not through the router).
Shell commands: `padrouter mark "note"`, `place`, `speed|pause|resume|step`, `switch engine|emu|mirror|toggle`, `bot
2|3|4|all on|off|toggle` (both sides, as the combos) and `status` (`cpus=2:off,3:on,4:off` is what our app reports,
`emu_cpus` the emulator's probe, `probe_clients` the probes listening). A verify session on other ports:
`PADROUTER_CONTROL_PORT=N`. `router.jsonl` logs each command and each side's resulting state, and `session.json` lists
the CPU histories and the places.

The side that isn't live gets a neutral pad that stays connected (no "controller unplugged" pause). X+Y+Start held 3 s
re-takes a port's origin, as on the console.

### 2.3 Sound: muting each side live

To check sound effect coverage you listen to one side at a time. The router holds **each side's mute** (padlink.h
`PlRouter.sound_off`), like the speed, so every control agrees:

| control | does |
|---|---|
| chord + **D-pad right** (0.5 s) | cycles: both heard → **the emulator alone** → **our app alone** → both |
| our app: **Shift+F9** | our app muted ↔ heard |
| our app: **Ctrl+F9** | the emulator muted ↔ heard (through the router) |
| our app: F1 settings, **APP: / EMU:** buttons (top right) | the same toggles, with the state on them |
| `padrouter sound engine\|emu\|both on\|off\|toggle`, `sound cycle`, `sound` | the same from a shell; `status` names it |
| `smdev verify ... --mute emu\|engine\|both` | the **start** state only |

Our app shows a tag on its top-left playtest lines (`APP SOUND` / `APP MUTED`, `EMU SOUND` / `EMU MUTED`) and flashes
`OUR APP MUTED` / `EMULATOR MUTED` at a change. Every change is in the router's log (`"ev":"sound"`).

- **Our app**: a mute is its master gain at 0 for the frame (audio.c `mix.master`). The mixer, its voices and the
  rollback event queue run on, only the output is zero, so unmuting mid-move resumes the sounds already playing and
  nothing desyncs (`tools_app_mute`). Its state is the router's while the router is heard, else its own (`--muted`,
  Shift+F9).
- **The automatic rule**: until the first sound command (or a start state), our app is quiet while the emulator is live
  alone and the emulator is always heard. The first command makes the state explicit; from then on a switch no longer
  changes the sound.
- **The emulators** (padrouter `--emu-sound`, which smdev sets per game):

| emulator | live mute | how |
|---|---|---|
| Eden (Ultimate) | yes | the probes build polls `mute.req` in `EDEN_PROBE_DIR` (`1` or `0`) every 0.25 s and sets the `audio_muted` setting live; the state applied is written to `mute.state`. A playtest's Eden starts with `audio_muted` alone at the user's volume so it can be unmuted. `tools_eden_mute`. |
| mupen64plus (SSB64) | yes | `m64probe` reads the flag from the router's stream and sets the core's `M64CORE_AUDIO_MUTE`; `--mute emu` starts it muted with the audio plugin loaded (`--start-muted`). `tools_emu_mute_ssb64`. |
| Dolphin (Melee, Brawl) | not yet | the router keeps and logs the state; it needs a `set_muted(int)` host call beside `set_speed`. |
| Cemu (Smash 4) | not yet | it needs a host call that sets the TV audio device's volume. |

For Dolphin and Cemu `--mute emu` still starts the emulator muted for the whole session.

## 3. Mappings

The router reads the adapter as our app's direct reader does (raw reports, each port's origin, the triggers' clicks;
FRONTEND §3.9) and sends the console's PADStatus. Each side then maps it.

**DSU (Dolphin, Cemu, Eden)**: the GameCube pad on the DualShock layout (padlink.h):

| GameCube | DSU | Dolphin GC pad | Cemu GamePad (Smash 4) | Eden Pro Controller (Ultimate) |
|---|---|---|---|---|
| A / B / X / Y | Cross / Square / Circle / Triangle | A / B / X / Y | A / B / X / Y | A / B / X / Y |
| Z | R1 | Z | R (grab) | R (grab) |
| Start | Options | Start | + | + |
| D-pad | D-pad | D-pad | D-pad | D-pad |
| L / R analog | L2 / R2 trigger bytes | L-Analog / R-Analog | ZL / ZR (trigger axis) | — |
| L / R click | L3 / R3 | L / R (digital) | — | — |
| L / R click or analog > 30% | L2 / R2 digital bits | — | — | ZL / ZR (shield) |
| main stick / C-stick | left / right stick, 128 + v | main / C stick | left / right stick | left / right stick |

- Dolphin: the stick values reach the game **unchanged** (the unit test checks every value −127..127). The analog
  triggers are the real ones and the digital L/R the real clicks (Melee's air dodge reads only the click); a click
  forces the analog trigger to full. Its config is tool-managed (`<emu cache>/dolphin-padrouter/`).
- Cemu: the GameCube API's own axis ranges, so a stick reads as through the adapter route; a full GameCube tilt (80) is
  0.675 there.
- Eden: the `cemuhookudp` engine reads triggers as buttons only, so ZL/ZR are the router's digital L2/R2 bits (a click,
  or the analog past 30%, the shield point our app uses for Ultimate). Deadzone and range are Eden's defaults scaled by
  100/127.

**mupen64plus (SSB64)**: our input plugin `mupen64plus-input-padrouter` (`tools/padrouter/m64input.c`), mapped **as our
app maps a GameCube pad for SSB64**, so a press does the same on both sides: stick scaled so 80 is full tilt, then into
the game's ±80; A, B, Start; Z = Z or L (click or past 30%); R = R; X, Y and C-stick up = C-up; C-stick directions = C
buttons; D-pad up = D-up + L (taunt). Our app's per-pad remap and deadzone and a C-stick mode other than C-buttons aren't
mirrored in the plugin: keep the router's pad slot and the player's profile on their defaults for a session.

**Our app**: the router's ports are input devices like adapter ports ("PADROUTER PORT n" on the device screen; port n
takes pad slot n when free), mapped per game by gcpad.h. `--padrouter` (or `PADROUTER INPUT (PLAYTEST)` in F1) turns it
on and leaves the adapter alone.

## 4. What you set up once

- Nothing for the emulators: every config is tool-managed under the emulator cache (`EMU_MATCH_CACHE`, default
  `$SM_CACHE_DIR/emu/<emulator>-padrouter`), copied from your settings on first use, never written back. Close any
  emulator or app that holds the adapter first.
- Build: `cmake --build build-fe --target padrouter smashengine playtest` (the N64 plugin is built on demand by
  `emu_match`; `playtest`, the launcher of §9, needs the build's Dear ImGui, `SM_IMGUI_DIR`).
- Ultimate needs `ULTX` (smdev sets it) and no other Eden on the shared profile. The warm pool's sessions (§11) don't use
  the shared profile: their Edens run in pool slots.
- Ports 26760–26762 (localhost UDP) must be free; `--dsu-port N` moves all three. Nothing listens beyond localhost.
- No macOS permission is needed (the adapter goes through libusb as for our app; localhost UDP doesn't trigger the
  firewall). If macOS asks, grant it.

Emulators keep their sound while our app is live unless you mute them (§2.3). The session never touches the system volume.

## 5. The report

`research/<game>/playtest/<fighter>/<stamp>.md` (in the repo; recordings stay in the cache). smdev writes **no template**:
the report is written from the user's notes and the session folder's `session.json`, naming the session folder in it. A
report has sections **Gameplay, Cross-game, Sound, Effects, Graphics, UI**, each with H, M and L lists. One finding per
line: the marker if any, what the original does, what we do. Priorities: **H** players feel it or it breaks a match,
**M** visibly wrong, **L** cosmetic or rare.

Each H/M finding becomes a fix (docs/PORTING.md Workflow C), a trace scenario when it is traceable, or a divergence in
`research/<game>/divergences.toml`; tier-3/4 facts it surfaces go to `claims.toml` first (CLAUDE.md). Cross-game
findings go to `research/crossgame.md`'s open questions.

## 6. Replays and regressions

**Recording our side is opt-in**: `smdev verify ... --record` (the launcher's "Record our side", off by default) runs our
app with `--record SESSION/engine.smr`; without it `--replay` says the session wasn't recorded. The markers are logged
either way: the router's `router.jsonl` and our app's log (`playtest: marker N at tick T`, which `session.json`'s
markers take their tick from).

`smdev verify --replay SESSION [--marker N] [--lead TICKS]` replays our side's recording in the app, unpaced up to 3 s
before the marker (`--replay-seek`), then at normal speed. The HUD shows `REPLAY tick/total`, the markers as they pass,
and `DIVERGED AT t` if a checksum ever differs (the recording carries the seed, the setup and every tick's checksum;
replay.h's format with a local descriptor, playtest.h). A replay needs the same build's sim and the same content: a
different one reports the tick-0 mismatch at once. `--headless` saves the marker's frame instead.

`smashengine --replay FILE --replay-trace OUT.jsonl` also writes each replayed tick's fighters as trace lines (each game's
`trace_fighter`, `probes/TRACE.md`'s fields), so a recording can be scanned with a script instead of watched:
`--screenshot X.png --ticks N --replay-seek N-1` runs it headless to the end. A replay reads the content settings (the
theme, the select layout, day/night) as the recording did: headless runs point `SMASHENGINE_SETTINGS` at their own file
and leave the library to the image variables.

**CPU players in a recording.** A `--cpus` player's pad is made inside the session's tick (cpu.h) from the World and the
seed, so the recorded frames don't hold it: the replay has to set the same slots up as CPUs, at the same level. The
local descriptor (`smashengine-local 1`, key=value lines written by `playtest_session_started` in app/main.c) carries
`cpus=` (the 1-based lanes, `24` for P2 and P4, empty for none) and `cpu_level=` (as given, 0 for the default), and a
replay takes both from the recording over its own command line. A recording without those keys still loads: the command
line's `--cpus` and `--cpu-level` stand in, and a tick-0 mismatch says so. The `--bots` players (the app's bot,
`smdev verify`) are unaffected: their frames are made outside the tick and recorded, and so are the playtest notes'
match folders (§14), whose `match.desc` and snapshot hold the CPU slots. Test: `tools_app_replay_cpu`
(`tools/test_app_replay_cpu.py`).

**Regressions** (a plan, not built): a session's recording would be a coarse regression check once its findings are
fixed, replayed headless against checkpoints (stocks, percents, each fighter's action at the markers) rather than every
tick's checksum, since a fix is supposed to change the sim. Until then, `--replay` is manual.

## 7. Latency

The router reads each adapter report on its own thread (blocking, at the adapter's 125 Hz) and sends it at once.
Measured with `padrouter --fake` and `padrouter measure` (report read to datagram received by a client): about 0.2 ms
average and under 0.5 ms at p99 for the SMPR stream (our app, the N64 plugin) and for DSU (Dolphin, Cemu, Eden). Each
side takes the newest datagram at its own input poll (our app drains the socket in `input_poll` right before the tick),
so the router adds well under a millisecond against the adapter's own 0–8 ms.

## 8. Tests and diagnostics

Emulator tests carry the ctest label `emulator` and skip without the game image or emulator they need; they use private
ports and never open a window or make a sound.

- `frontend_padlink`: routing, neutral pads, every combo (CPU, place, speed, sound, rotate) firing once per hold and
  masking the pad, the stream formats, `pl_bot_apply`, DSU encoding and every stick value through Dolphin's reading, the
  N64 mapping.
- `frontend_marks`: `data/playtest/marks.toml` resolves for every game and stage it names; the `--marks` string round-trips.
- `tools_padrouter_sound`, `tools_padrouter_speed`, `tools_padrouter_rotate`: a router on a scripted pad with wire
  clients; the log, the stream bits, the CLI, late subscribers. `tools_app_mute`, `tools_app_speed` (60 / 30 / 15 / 7.5
  ticks/s, `step5` is exactly 5 ticks), `tools_app_rotate`: our app headless.
- `tools_eden_mute`, `tools_emu_mute_ssb64`: the live mute round trips.
- `tools_emu_speed_melee`, `_brawl`, `_ssb64` (`test_emu_speed.py --game`): the emulator's ticks per second at each
  speed, pause stops the counter, `step 5` is exactly +5, a place while paused waits for a step.
- `tools_emu_place`, `tools_emu_place_brawl`, `tools_emu_place_brawl_specials`, `tools_emu_place_ultimate`,
  `tools_emu_place_ultimate_specials` (`test_emu_place.py --game`): `padrouter place` mid-action puts each fighter at its
  mark, facing the centre, in Wait with no speed within a few ticks; the specials variants place out of a grab, an egg, a
  ledge, a held item or a hitlag and require the moves that follow to end through the game's own transitions (with
  `build-sim/ultimatesim` or `$ULTIMATESIM`, our app's place on the same lines lands the same state).
- `tools_emu_cpu_idle`: Melee's CPU starts idle, `bot 2 toggle` makes it move, `bot all toggle` brings it back.
- `tools_emu_fast_boot`: Melee and Brawl reach the match's first tick within 20 s of launch, and Brawl still boots over
  200 fields/s with every present taking 16 ms (`DOLPHIN_PROBE_SIM_PRESENT_MS`).
- `tools_emu_ssb64_boot`: SSB64 headless reaches the match's first tick on the default stage and on Dream Land through the
  padrouter plugin. Final Destination in the VS scene needs the probe's `patch_last_wallpaper`
  (`probes/n64/ssb64_probe.c`). With both `--stock` and `--time`, SSB64's match has both rule bits.
- `tools_smdev`: `verify --dry-run` (window frames, defaults, instructions, `--warm`, `--rotate`) and the session's facts.
  `tools_playtest_plan`: the launcher's layout, each game's session command, queues, the pool's and the rotation's logic.
  `tools_emu_window`: the frames written into each emulator's settings.
- `tools_ticklock`, `tools_emu_ticklock`: the tick lock (§10). `tools_eden_pool`: the warm pool (§11).
  `tools_app_notes`: the voice notes (§14).
- `padrouter --fake idle|demo|SCRIPT` replaces the adapter with a scripted pad (lines `T_MS PORT BUTTONS SX SY [CX CY L
  R]`, `loop T_MS`); `padrouter dsu-probe` prints what a DSU client sees. `SM_TEST_OCCLUDED=1` skips every frame of our
  app's window, to check a covered window loads as fast as a drawn one.
- `emu_match.py GAME --padrouter --padlog`: the game's own read of port 1 in the emulator's log (Melee's probe
  `--padlog`, Smash 4's `padlog=1`, mupen64plus `--watch` on `gSYControllerDevices`). Melee's lines are labelled with the
  tick the pad belongs to. Brawl uses Dolphin's path but has no `--padlog`.

## 9. The launcher (`playtest`)

`build-fe/playtest` is a small Dear ImGui window in front of `smdev verify`. It doesn't route pads itself; it starts
sessions **through `smdev verify`** (one child process per session, the same flags), so the router, the emulator, our app
and the session folder are exactly the command line's.

```sh
cmake --build build-fe --target playtest padrouter smashengine
build-fe/playtest                                   # the window
build-fe/playtest --select melee:fox --queue all    # preselected: Fox, every game ticked
build-fe/playtest --plan --select melee:fox --queue all   # print the sessions' commands and the layout, no window
```

**Ultimate's warm pool** (§11): with **Warm pool (Ultimate)** ticked, Start session queues the chosen fighter and the ones
after it in the list and keeps the next ones booted; **Next fighter** (Cmd+N; Ctrl+N elsewhere) ends the session and
starts the next at once.

**What it shows.** *Session*: the game, a searchable list of the game's fighters (`data/fighters.toml`, broken ones left
out), the emulator's opponent and CPU level (0 = the router's pad 2), our side as the cross-game testbed or solo, "CPUs
fighting" (else idle until toggled), dummies, "P2 is pad 2", our opponents (blank: drawn from the seed), the stage, where
the pads go first, **Record our side** (§6), **Arrange windows**, and the command it will run. *Queue*: tick several
games (only those the fighter is in) and **Start queue**: one session per game, in game order, each started by "Start
next" (or by itself after 5 s with "Start the next by itself"), each drawing its own testbed on its game's default
stage. *Live*: each queued session's state, the router's (fake source / adapter connected / busy / not found), which of
the adapter's four ports have a pad, the clients, the routing with **Switch / Our app / Emulator / Mirror** and
**Marker** buttons, **Place fighters** (§2, Place), the speed row **1x / 0.5x / 0.25x / 0.125x / Pause / Step** (§2.2) and
the **CPUs P2 / P3 / P4 / All** toggles, which send what the pad combos do over the router's control port. It also lists
the markers so far, the session folder (**Open session folder**), **End session**, and smdev's output. End session
interrupts smdev, which stops only the processes it started and writes the session's facts, in about a second. Closing
the launcher ends a running session first.

**The layout.** With Arrange windows on, from the main display's usable area (the menu bar and Dock left out): our app
top-left and the emulator bottom-left, each half the height and as wide as 16:9 content below a 28-point title bar (at
most two thirds of the width), the launcher on the rest, at the right. smdev passes the frames on (`--engine-window` /
`--emu-window X,Y,W,H`, screen points):

| side | how it's placed |
|---|---|
| our app | `--window-pos X,Y --window WxH` (this run windowed even with FULLSCREEN set) |
| Dolphin (Melee, Brawl) | its render window's saved geometry (`Config/Qt.ini` `[renderwidget] geometry`), RenderToMain off; `Dolphin.ini [Display] RenderWindow*` for the no-GUI build |
| Cemu (Smash 4) | `settings.xml` `window_position` / `window_size`, not maximized, the GamePad window shut |
| Eden (Ultimate) | `eden/window_state.ini` `[General] geometry`, single-window mode, not full screen |
| mupen64plus (SSB64) | `m64probe --window`: the video size through the core's config, then the window moved at the first VI |

All of it goes into the tool-managed copies under the emulator cache, never your own settings, and needs **no macOS
permission**. An emulator that saves its geometry on exit overwrites the copy's; the next session writes it again.
Untick Arrange windows to leave every window where it opens.

### Fox in every game

1. Close anything that holds the adapter; plug the adapter in (Wii U mode). Mount the game drive.
2. `build-fe/playtest --select ssb64:fox --queue all` (or pick Fox in the list and click "every game").
3. **Start queue (5)**. The SSB64 session boots: mupen64plus bottom-left, our app top-left (Fox with three fighters of
   other games), the launcher on the right showing "adapter: connected" and port 1 lit.
4. Play. Switch sides with the combo (L + R clicked + Z, then D-pad up) or the launcher's Switch; drop a marker (D-pad
   left, F9 in our app, or Marker with a note) whenever something looks wrong; D-pad right cycles the sound (§2.3). Our
   app's CPUs (and Melee's emulator CPU) stand until you wake one (the chord + B / X / Y, or A for all).
5. Quit our app or click **End session**; the findings (H/M/L) become the report (§5).
6. **Start next: melee fox**, and so on through Brawl, Smash 4 and Ultimate (no Eden may be running on the shared
   profile; Smash 4's and Ultimate's routes make the opponent a CPU).

Each game's session folder holds its facts and logs; its report goes to `research/<game>/playtest/fox/<stamp>.md`.

**Tests** (headless: a hidden window drawn offscreen, never the focus): `playtest --headless --select melee:fox
--screenshot out.png` renders the window; `--start --fake demo --session-headless --dsu-port 27760 [--record]
--mark-after 20 --end-after 45 --exit-when-done` runs a whole session through the launcher (fake pad source, emulator
headless); `--queue ssb64,melee --auto-next` runs a queue.

## 10. The tick lock

Without a lock, each side of a session takes the newest pad its own clock sees: our app at its tick start, Dolphin at the
console's SI poll, mupen64plus at the PIF read, so a change near a frame boundary lands a frame apart and a short tap can
be seen by one side only. With the lock, **in a match both games consume the identical pad for the same match tick.**

**How.** The router keeps a table of rows, one per (epoch, match tick), 8192 deep, and logs every row to `router.jsonl`
(`"ev":"row"`: the tick, which side asked first, the router mode, the pads fixed for each side; `serve`, `stale` and
`lockhold_timeout` events beside). The **first side to ask for tick k fixes the row**: the router samples what it routes
to each side at that instant (its newest report, the chord masking and the mode applied). The other side gets that row
when it reaches k, however late. The leader's cost is one localhost round trip (about 0.2 ms); the follower's row is
exact. Wire formats: padlink.h (`SMPT` request, `SMPK` row); the client both sides share: `engine/frontend/padlock.c`.

**Tick numbering** is the traces': tick 0 is the match's first tick (the fighters exist, before Ready/GO), counting every
frame including a paused one. An epoch counts a side's matches (its first is 1). Menus, loading, results and the time
between matches are not locked; they take the live stream.

**Where the pad goes in.** The probes take `--lock-router PORT` (`emu_match.py --padrouter` passes it, `--no-tick-lock`
turns it off). SSB64 writes `gSYControllerDevices` at `gcRunAll` for the human ports; Melee overwrites the raw pad queue
entry the game is about to pop (forcing a pop if the queue was empty); Brawl writes the popped row. Vanilla Brawl hands
the game the row queued one frame earlier; with the lock the probe writes the tick's row at the pop, so in a verify
session Brawl responds one frame sooner than it does played normally, which is the tick our app responds on (claim
`brawl.input.verify-no-queue-lag`; verify sessions only, never traces). Our app: `local_tick` asks for tick k before
`input_poll` during a MATCH and `prclient_status` answers from that row (`--tick-lock`; keyboards and non-router pads
stay live; netplay and replays are untouched).

**Keeping the sides together.** Two free-running clocks drift, so a table alone would leave the later side playing pads
from the other's past. The router therefore paces: (1) the match's first tick of an expected side waits for the other
side's first (up to 60 s; `--lock-expect engine,emu`, which `smdev verify` sets when both games run); (2) a request more
than `--lock-lead` ticks (default 0) ahead of the other active side's newest tick is held until it catches up, at most
0.4 s, with keep-alives every 0.1 s so a client can tell a held tick from a dead router. With lead 0 the sides run in step
at the slower clock's rate. Our app asks without blocking (a held tick skips that frame and asks again); the probes block
the emulator thread, which is bounded. `smdev verify --lock-lead N` (1-2 absorbs jitter at the price of up to N ticks of
delay for the later side).

**When it fails** (the lock never blocks play for long): a hold that runs out (the other side stalled over 0.4 s) loses the
lock for that match: the router logs `lockhold_timeout` and stops holding, and the late side gets live pads where the
row is over 0.3 s old (`stale`). A router silent for 1 s: our app falls back to the live stream, the probes write a
**neutral pad** (and `m64input.c` reads neutral after 1 s of silence), and each retries every 2 s. Menus on the Dolphin
side still use Dolphin's DSU client. Rematches: epochs count per side, so a rematch locks only if both sides start the
same number of matches; the start rendezvous is for the session's first match only.

**Not locked:** Smash 4 and Ultimate (no tick hook in their probes; a session with one of them has `--lock-expect` off),
the app's non-router devices, and non-verify play.

**Logs and checks.** `smdev verify ... --lock-logs` writes `emu.lock.log` and `engine.lock.log` (a line per tick: time,
tick, epoch, FIRST/FOLLOW/STALE/LIVE, round trip, row age, the four ports) into the session folder;
`tools/ticklock_report.py SESSION` compares them with the table. `session.json` keeps the router's totals
(`lock_stats`). Tests: `frontend_padlink`, `tools_ticklock` (two stand-in sides on different clocks against a `--fake`
pad that changes at awkward times, stalls, a router dying and returning, `--no-lock`) and `tools_emu_ticklock` (SSB64,
Melee and Brawl in headless verify sessions with our app: every tick equal to the table on both sides).

## 11. Ultimate's warm pool and Next fighter

An Ultimate session's emulator side takes 13-15 s from launch to the match's first tick, almost all of it the game's own
start-up and match load (`probes/switch/NOTES.md` "Warm pool"). The warm pool hides it: the next fighters' Edens are
booted ahead of time, each waiting at its match's start, and the next session starts the moment you ask for it.

**Using it.** In the launcher (§9) pick Ultimate, a fighter and the settings, tick **Warm pool (Ultimate)** (or start with
`build-fe/playtest --pool`), and click **Start (warm pool)**. Ticking it also warms up any pool slot that has never booted
(about a minute per slot, once ever). The queue is the chosen fighter and every fighter after it in the list, all with the
same settings. The first session starts at once (cold, through the pool); then the next **2** fighters (the "ahead"
slider: 1 or 2) boot one after the other. Each queue line shows its pool state: `starting`, `booting` (with where it is,
and `(retried)` after a relaunch), `ready` (waiting at the match's start), `in use`, `stopping`, `failed`. **Next
fighter** (the button, or Cmd+N) ends the current session exactly as End session does and starts the next fighter: from
the pool when it is ready, else at once with the Eden as it is (the session line then says `Emulator booting N s: <step>;
its match starts as soon as it is ready`). **End session** stops without starting the next, and the pool stays warm for
**Start next**. **Stop the queue** stops the pool; Start again with the same fighters keeps the ones already warm.
Quitting the launcher ends the session and stops the pool.

**How it works.**
- `smdev verify ultimate F ... --warm` starts only the emulator side, `tools/emu_match.py ... --park`, and waits (it prints
  `warm: slot N`, `warm: ready`). SIGUSR1 is the go: the session folder, the router and our app start as in a cold
  session and the emulator is told to go; SIGINT / SIGTERM stop it (`warm: stopped`). The launcher runs one such smdev per
  warm item, sends the signals and reads the boot's progress from emu_match's own lines (`park: step NAME T s`).
- `emu_match.py --park` boots Eden in a **pool slot** (an isolated profile as the trace slots are, `probes/switch/NOTES.md`
  "Slots", but numbered above them: slots 3-5 by default, `EDEN_POOL_SLOT_BASE` / `EDEN_POOL_SLOTS`, so a pool never makes
  a trace run wait), with the run flag `park`: the plugin holds the game's thread at the match's first fighter frame
  (tick 0; `probes/switch/plugin/src/park.rs`) until the go. At the go emu_match writes `park.go`, starts the router
  subscription that carries the place command, unmutes the emulator (it boots muted; with `--mute emu` it stays muted)
  and asks Eden to show its window.
- **One Eden bundle per slot.** Each slot's Eden runs from its own copy of the pool's agent Eden, `EdenPool-slot<n>.app`,
  with a bundle identifier of its own and a path that never changes. macOS keeps its Metal shader compiler cache per bundle
  identifier, and a second process of one identifier gets a cold cache file. A slot's first boot builds its cache once
  (`emu_match.py ultimate --prewarm` does it ahead of time) and every later boot takes 15-20 s.
- **The boot watch.** A pooled Eden that crashes while booting, or is not at its match's start 90 s after its launch (240 s
  on a slot's first boot), is killed by its exact pid and launched again once (`(retried)`); a second failure ends that
  item's emulator side, and the launcher starts the fighter again from scratch when its turn comes, so a boot can never
  hang a session.
- **The window.** A windowed pooled Eden is **shown invisible and inert**: Eden's `probes` change
  `eden-window-park.patch` (`probes/switch`; with `EDEN_PROBE_PARK_WINDOW` the main window is shown at its restored
  geometry with opacity 0, transparent for the mouse, never focused, behind every other window; `window.req` "show" in
  the probe folder makes it an ordinary window, raised and focused, and `window.state` says so). It runs from an agent
  copy of Eden (no Dock icon, launched with `open -g`, never activated), so a pool booting during your session takes no
  focus and makes no sound. `probes/switch/build_pool_eden.py` builds the pool's copy (rerun after rebuilding Eden, with
  the pool stopped). A pool slot plays with a copy of your pipeline cache, so a pooled session does not stutter on new
  shaders.
- **The same match as a cold start.** The frame that waits runs on unchanged after the go: a traced run held 20 s at that
  point equals a cold run tick for tick (claim `ult.probe.park-match-start`). The settings are the session's own.
- **Budget and the stop line.** The pool uses at most its three slots (the session's Eden and two warm ones). A parked
  instance holds about 2.2 GB resident and a quarter of a core. A pooled Eden is not started with 20 GB or less free on the
  slots' volume (`POOL_MIN_FREE_GB`, `tools/emu_bg.py`). Everything is stopped by its exact pid: the launcher signals its
  own smdev children, smdev its emu_match, emu_match its Eden; the owner's Eden on the shared profile is never touched.
- **Cleanup.** End session / Next fighter: smdev stops its emulator and router. Stop the queue, an item leaving the
  window, a replaced queue, a quit: the warm smdev is interrupted and stops its Eden, and the slot is freed. A crash or
  kill of the launcher: each warm smdev and emu_match ends by itself when its parent is gone, so no Eden is left holding a
  slot.

**Checking the show (needs your eyes).** Runs keep the window invisible (`EMU_MATCH_TEST_NO_SHOW`). To see it:
`build-fe/playtest --pool --select ultimate:mario`, Start (warm pool), wait for a `ready` line, Next fighter: the next
fighter's Eden appears in the emulator frame, running, focused, and its sound on. If it never appears, `window.state` in
the slot's probe folder and the slot's Eden log (`probe: window shown`) say whether the request was answered.

**Tests.** `tools_playtest_plan` (the queue and pool logic without a window), `tools_smdev` (`--warm`'s plan) and
`tools_eden_pool` (label emulator; skipped without the images): a Melee session runs while the pool's Eden boots offscreen,
Next fighter starts the Ultimate session from the pool, a quit and a crash of the launcher leave nothing behind, a
crashed boot is relaunched (`EMU_MATCH_TEST_BOOT=die`), and Next fighter onto a stalled boot (`EMU_MATCH_TEST_BOOT=stall`)
starts at once and shows the boot. `tools/test_eden_pool.py --windowed` adds a parked windowed boot on the display.
`probes/switch/run_probe.py --headless --park-secs S` traces a held match.

## 12. Our app's load

With the warm pool Next fighter has the emulator at its match in under a second, so our app's own load matters: from
its launch to the match's first tick it takes under a second for a headless Ultimate testbed.

**The load trace.** Every match start writes one line into the app's log (a session's `engine.log`): `load: match start N ms
after the process started | main +20, data files +50, open ssb64 +5, ..., LOADING +1, ..., match models +1, shader programs
+0`, each phase with the time since the one before (`engine/frontend/loadtrace.h`; the clock starts at the process's
start as the OS records it). `SM_LOADTRACE=1` also prints each phase as it happens, and spans run on worker threads. The
phases: the data files, each game opened and its content table built, the window and GPU device, the renderers, the
models and importer, the UI and audio device, the first frame, LOADING, each game's effects and sound adapters, the
match's assets, each model ready, the match's models and shader programs, Ultimate's status modules, the match start.

What keeps it short:
- *Ultimate's missing files are remembered.* The content table builds every Ultimate stage to check it, and files a stage
  lists that the archive lacks are looked for with one extractor run each. The extraction cache keeps those misses
  across processes (`ult_fs.c`: `<cache>/ultimate/arc/.ultx_missing_<hash>`, keyed by the archive's and extractor's sizes
  and modification times, so another archive or extractor build asks again; only a successful extraction's verdict
  counts). A file that later appears in the cache is still found first. Test: `ultimate_fs_misses`.
- *The main thread doesn't wait on importer locks.* At LOADING's first frame the match's effects and sound adapters are
  built when their game's lock is free (tried each frame; after 400 ms it waits as before), and LOADING waits for none to
  be left (`effects.c`, `audio.c`, `main.c` `match_ready`).
- *LOADING's window in a playtest.* LOADING lasts at least 30 ticks for a room's ready frames; a playtest session
  (`--players`, local) runs what is left of it at once when this side is ready. Those ticks read no pads
  (`fsession.c` `loading_step`), so the session and a recording are the same tick for tick. Netplay and replays keep the
  window.
- *Ultimate's status modules load during LOADING*, once its first frame is drawn, while the importer threads build the
  models (`ult_lua_prewarm`: the same per-process cache the first tick would fill, nothing a World or a snapshot holds).

None of it is a sim change: nothing a tick computes or a snapshot holds differs. What is left: the MatchAssets build, Ultimate's
sound banks on the main thread, the Ultimate stage import, the window and GPU device, and LOADING's first frame.

**No warm app process.** A parked app per warm pool item was considered and rejected: it would save about 0.8 s at 1.1 GB
resident per item, on top of the pool's Edens, plus a second set of process lifetimes to clean up. At Next fighter our app
starts while the emulator's parked match runs on, and the pads go to the emulator first (§1), so the app's match is ready
long before you switch to it.

## 13. Rotating the opponents

Some fighters take something from the others (Kirby's copy abilities in every game), and a matchup test wants many
opponents in one sitting. `--rotate` is a four-player session whose three opponents change on a command.

```sh
tools/dev/smdev.py verify melee kirby --rotate                      # P2-P4 walk through Melee's roster, three at a time
tools/dev/smdev.py verify melee kirby --rotate --rotate-cpus        # the same, as CPUs (standing until toggled: §2)
tools/dev/smdev.py verify melee kirby --rotate-list melee:fox,melee:falco,ssb64:mario,melee:marth    # your own list
```

**The list and the batches.** `--rotate-list G:F,G:F,...` (any of the five games) or, by default, the tested game's roster
in `data/fighters.toml`'s order, without the fighter itself, the bosses and test fighters (`playable = false`), the forms
of another fighter (Sheik is in, the trainer's Pokemon are not) and broken entries. P1 is the fighter under test;
**batch** *k* is entries 3k, 3k+1, 3k+2 and the list wraps round (a list of 10 has batches 0-2, 3-5, 6-8 and 9, 0, 1).
The first batch is on the screen at the start. The rule is `engine/frontend/rotation.h` (our app) and
`smdev_verify.py rotation_batch` (smdev); both are tested against the same table.

**The command, from anywhere.** Hold the router chord and push the **C-stick up-right for 0.5 s: the next three;
up-left: the previous three** (§2). Also `padrouter rotate [next|prev]`, and in our app **Shift+F8 (next) / Ctrl+F8
(previous)**; with a router they go through it, so the emulator side follows. The router holds the position
(`PlRouter.rotate_net`, in `padrouter status` as `rotate=N`, the log's `"ev":"rotate"`), so both sides always stand the
same batch.

**What a rotation does.** *Our app*: a match restart. The session goes on (the tick, the CPUs' idle / fighting states, the
router), the world is cleared and the match loads again with P1's fighter and the batch's three on the same stage and
rules (`fsession_restart_match`). **P1's stocks and percent start over, and a copy taken in the last batch is gone**,
which is the point for Kirby. A restart rather than an in-place swap, because a match holds its fighters' assets as loaded
(the match key allows eight distinct fighters), so a roster of 24 does not fit one match. It is a debug edit between two
ticks like place: a recording, a replay and netplay **refuse** it (`ROTATE: NOT WHILE RECORDING`), and no sim code
changes. *The emulator*: `smdev verify` follows the router's position and **restarts the emulator's match** (`emu_match.py`
again with the batch's fighters; the router, our app and your pad stay), because the probes cannot swap a fighter in a
running match. Each emulator takes **only the batch's fighters of its own game**; a cross-game entry stands in our app
alone, and a batch with none of its game's fighters gives the emulator's P2 the default opponent. Ultimate and Smash 4's
play routes take one opponent (P2): the first of the batch that is their game's. Ports 2-4 are **dummies** by default (no
bot in our app; the emulator's are human ports with no controller attached); `--rotate-cpus` makes them CPUs (our app's
bots, idle until toggled or fighting with `--bots-on`; the emulator's at `--emu-cpu`). **No tick lock** in a rotation
session (§10): a restarted emulator counts its matches from 1 again while our app's count goes on, so both sides take the
live stream. `--warm`, `--solo`, `--opponents` and `--human-port` are refused with `--rotate`.

**On the screen.** Our app's top-left corner shows `OPPONENTS 2/8  C-STICK UR NEXT  UL PREV` and under it `P2 SAMUS  P3
YOSHI  P4 FOX`; an entry our app cannot run keeps its place in the list and shows `(NOT HERE)`. smdev prints `rotate:
position N: batch k/m: ...` and keeps each rotation in `session.json` (`rotations`, with the list as `rotate`). The
launcher (§9) has *Rotate opponents*, *Rotate as CPUs* and *Rotate list* beside the other session options.

**Kirby's use.** Press taunt to drop the copy, inhale the next fighter, rotate when the batch is done. `verify melee kirby
--rotate` has 8 batches (24 fighters); `--rotate-list` with the fighters whose copy you want is shorter.

**Tests.** `tools_playtest_plan` (the batch arithmetic in `rotation.h`, wrapping, short lists), `tools_smdev` (the plan of a
rotation session), `frontend_padlink` (the combo and the stream's bits), `tools_padrouter_rotate`, and `tools_app_rotate`
(our app headless through two batches, then `padrouter rotate` / `rotate prev` against a `--fake` router).

## 14. Voice notes: every match recorded

A playtest in our app alone (no emulator): every local match is recorded, and a held key records a spoken note pinned to
the match tick, so any note can be replayed to the moment it describes. Developer builds only: the CMake option
`SM_PLAYTEST_NOTES` is on in the local builds (RelWithDebInfo, Debug) and off in the distributed ones (Release:
`tools/windows/build.sh`, `tools/linux/build.sh`). The code is `engine/frontend/app/notes.{h,c}`.

**Recording.** Every local match, however it started, is recorded from its first tick to its end (the results, or the
pause menu's quit), into its own folder:

    <cache>/playtest_notes/<YYYY-MM-DD>_<HHMMSS>_<game>_<fighters>/
      match.smrep           the frames of each tick and each tick's checksum (replay.h; a local descriptor with kind=match)
      match.smrep.markers   "<n> <tick>" per note (note n is marker n on the --replay path)
      match.smrep.places    "<tick> <port> <x> <y> <facing>" per place command (not an input, so the replay applies it
                            after the same tick)
      snapshot.bin          the session's whole state after the match's first step (the replay starts from it)
      match.desc            the MatchDesc the select screen produced (the replay loads its assets)
      setup.json            the same, readable: games, fighters, costumes, stage, stocks, rules, seed, content and assets hashes, build id
      notes.jsonl           one line per note: press and release ticks (session and match), wall time, clip, transcript, status,
                            and each player's fighter, percent, stocks, place and state at the press
      note_NNN.wav          each note's audio (16 kHz mono)

A run you play records; an unattended one (`--headless`, `--screenshot`, `--quit-at`) records only with `--notes-dir DIR`
or `--note-wav`, so tests and captures leave nothing behind. `$SM_NOTES=off` turns it off; `$SM_NOTES_DIR` or
`--notes-dir` moves the folders. Netplay matches, the studios' and the rhythm and timing modes' matches, and replays are
not recorded here.

**No hitch.** The sim thread only copies: each tick's frames and checksum go into a queue a writer thread drains into the
files, the match's first state is copied into a preallocated buffer, and the end of a match is queued, never waited for.
Quitting the app waits for queued writes and transcriptions (a minute at most).

**Push-to-talk.** Hold the backtick key (settings.ini `note_key`, an SDL scancode). On the first press the microphone
opens, so the system's permission prompt appears then, not at launch. While held, a red `REC NOTE n` badge shows bottom
left; on release the clip goes to a transcription thread, the HUD says `NOTE n SAVED  TRANSCRIBING`, then shows the
transcript for six seconds. A note pressed after a match ended is attached to that match, marked `after_match`. A clip
whose loudest sample is under -60 dBFS is not transcribed: it is marked `silent` (HUD: "NO SOUND: CHECK THE MICROPHONE
PERMISSION"), since whisper makes up a word for silence and macOS hands an app without microphone permission zeros, not
an error.

Transcription is whisper.cpp's `whisper-cli` (or `$SM_WHISPER_CLI`) with `ggml-small.en.bin` from `<cache>/whisper/` (else
`ggml-base.en.bin`; `$SM_WHISPER_MODEL` overrides), run under `nice -n 10` on two CPU threads with the GPU off, so the game
keeps its cores. Without a model, a note keeps its audio and says so in `error`.

**macOS permission.** The app needs microphone access: macOS asks on the first press (for a run from a terminal it is the
terminal app that asks). A packaged .app bundle must carry `NSMicrophoneUsageDescription` in its Info.plist, or macOS
denies the device silently.

**Tools.**

    tools/dev/smdev.py notes [FOLDER|latest]          a match's setup and notes (tick, seconds in, transcript, the players' state)
    tools/dev/smdev.py notes --list [DAY]             the match folders with their note counts
    tools/dev/smdev.py notes --replay FOLDER N        the app replays that match from 3 s before note N (--lead TICKS, --headless)
    tools/dev/smdev.py notes --export [DAY] -o F.md   every note of a day as markdown: a section per match (setup, then notes)

**Replaying after the code moved on.** A match replays only on a build with its `build_id` (setup.json), which also holds
`git_rev`, the commit the app was built from (a trailing `+` means uncommitted changes). To replay after later merges
changed the sim, build that commit in a worktree and replay there; any commit whose `NETPLAY_BUILD_ID` equals the recorded
`build_id` replays it too. Directly: `smashengine --replay FOLDER [--replay-seek TICK]` loads the match as any match
loads, puts its snapshot in at the first match tick, and checks every tick's checksum (the first divergence is logged and
shown); passing a note's tick logs `replay reached marker n at tick T (checksum ..., recorded ...)`. Another build id is
warned about, and another state layout is refused. A headless replay quits at the recording's end.

**Tests.** `ctest -R tools_app_notes` (`tools/test_app_notes.py`): an Ultimate match and a Melee match headless, a note fed
from a sample WAV through `--note-wav` (the real microphone is never opened) and `--note-at A:B`, `--pause-quit-at T`, then
the folder's files, the transcript, the marker, a replay reaching the note's tick with the recorded checksum, and `smdev
notes` listing and exporting it.
