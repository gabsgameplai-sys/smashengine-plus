# Theme switching while a room is open

Switching the room's theme, or its day / night, while a session is running: in a local session, from the shell summoned over the
character select, the stage select, a match or the results; in a LAN room, by the host, with guests and spectators watching.
The rules that came out of this are in FRONTEND §5.22 "The theme switch" ("When a switch lands"). This page has the test matrix:
what happened before the fixes of 2026-12-30 (THEME-SWITCH), what happens now, and how each cell is checked.

## How a switch reaches the room

- **Pick a theme** (HOME's theme list under DAY / NIGHT, `daynight.c` `select_theme`): `SHELL_ACT_THEME`. In a local session
  the app stamps a `PAD_SYS_THEME` frame in place of P1's pad (`App.theme_req`); as a host, `netplay_request_theme` stamps it on
  stream 0 (`Netplay.theme_req`). Both stamp only outside a match and outside a barrier, since the frame takes the place of
  player 1's input for that tick. A guest's rows are read-only.
- **DAY / NIGHT**: `SHELL_ACT_NIGHT`, a `PAD_SYS_NIGHT` frame, the same way (`App.night_req`, `netplay_request_night`).
- **SHUFFLE / REPEAT at a match's end**: the host's `PAD_SYS_THEMES` frame carries the ticks and the mode; `party_open_theme` draws
  the next theme as the match ends (`PartyState.next_theme`), and it becomes the room's on leaving the results. No per-peer
  randomness: every peer draws the same.

Every one of these is synced room state, applied by `room_frames` at the frame's tick on every peer, so peers can't disagree:
every netplay case below was also checked with the per-tick checksums (frontend_party S, with a spectator).

## The matrix

"Now" is the behaviour after the fixes. "Before" is listed only where it differed.

| Where | Pick a theme | DAY / NIGHT | Shuffle at the match's end |
|---|---|---|---|
| Character select | Applied at once. Every theme-derived value equals a fresh room's on that theme (tools_app_theme_switch). | Applied at once. **Before:** DAY on a night-only theme left the room on "no theme" (it looks like Default) with the night theme's props (WEEB TRASH's shirt) still on the fighters, then at the next results it jumped to a random theme even with REPEAT on. **Now:** the room goes to its first theme when that is a day one, else the Default theme, and draws what a fresh day room on it draws. | (n/a) |
| Stage select | Applied at once (backdrop to backdrop checked). **Before:** a theme that changes how the match is set up (Half n Half, the Subspace Army, a wide match, a weird theme's set stage) played a plain match under it: Subspace Army on an SSB64 stage with no enemies, Half n Half on one stage. **Now:** such a change goes back to the character select, everyone still locked; START sets the match up whole (Subspace Army then loads its Brawl stage and enemies). | Applied at once; the same back-to-the-character-select rule when it changes the match's shape (night on a weird theme with a set stage). | (n/a) |
| LOADING | **Before:** applied during LOADING when the barrier cleared before LOADING's 30-tick window ended (local: reproduced, the room switched 15 ticks into LOADING) or when the host's frame landed its input delay later: the match had been set up on the old theme (stage, track, mode) and played with the new one's costumes, props and presentation. **Now:** held (`RoomState.theme_req`) and applied on the tick the results open. | **Before:** the same; DAY during an MLG match's LOADING dropped the MLG presentation for the whole match (the room theme counted as none by day). **Now:** held (`RoomState.night_req`); the match stays on MLG at night, the results are a day room's on Default. | (n/a) |
| Match | Not stamped until the match is over (local and host): applied at the results' first tick (the results and the next character select are the new theme's; the HUD mid-match never changes). The shell's list rings the pick at once (before: only once applied). | The same; the DAY / NIGHT buttons show the change waiting. | (n/a) |
| Results | Applied at once; it replaces a theme already drawn or chosen for after the results (tools_app_theme_switch: picture to backdrop and back on the victory screen). | Applied at once. | The drawn theme waits in `next_theme`: the results stay on the match's theme (music, background), the next character select is on the drawn one. Checked (local probe and frontend_party B2/B3). |

Netplay (LAN host + guest, frontend_party S, lossy loopback, two matches):

| Case | Result |
|---|---|
| Host picks at the character select / stage select | Both peers on the new theme at the same tick; checksums agree. |
| Host picks and asks for night as LOADING's barrier clears | Both peers hold both through the match, the match keeps its theme and day / night, both take them on the next select screen. |
| A spectator joins while they are held | Its snapshot carries the held values; it takes them at the same tick. |
| Host picks in the second match | The host's request waits for the match's end; then every machine (spectator included) is on it. |
| A guest (not the host) asks | Refused (`netplay_request_theme` / `_night` return false); its rows and buttons are read-only. |

## The rest of the checklist

- **Leaked textures, memory over many switches**: a night bot room switching 20 and 40 times across ten themes (character select
  and results, eight matches) peaked at 4.11 GB and 4.03 GB footprint, against 3.68 GB with no switches: the themes' art is
  loaded once and kept, and it doesn't grow with the number of switches.
- **Loading stalls, hitches**: the switches showed no hitch of their own. The 30-57 ms frames at the character select's first
  ticks and at the results' first tick are the same with no switch (shader builds, the results' first draw); the 90-250 ms ones
  at a match's end are the audio thread with or without switches.
- **Music**: the theme player's state (`player=`, the music it plays) after every switch equals a fresh room's on the theme.
  The victory screen's narrator and victory music are the new theme's when a held switch applies on the results' first tick
  (they were the old theme's for one tick when it applied a tick later; fixed before landing).
- **Late joiner on another theme than the room**: a spectator gets the room's theme (and anything held) from its snapshot; the
  themes a room offers are the ones every peer has (content rounds), so a joiner can't be on a theme the room lacks.

## Left alone

- **The track popup** (`--track-popup`, off by default): a theme pick while it is open at the stage select would leave its options
  the old theme's. The back-to-the-character-select rule closes it when the shape changes; a plain theme change with the popup
  open keeps the old options. Not reachable with the shipped settings.
- **Day / night with a peer that lacks the night pack** (netplay.h "The night pack"): the host's app sends the same day frame, so
  the hold and the day fallback apply to it too; it remembers the night-only theme the day frame leaves and picks it again when
  night returns.
- **Half n Half at the character select**: not checked with real players. The character select follows the theme every tick
  (`MenuState.hnh`), but the bot (`--bot-room`) can't play Half n Half's two-fighter select, so the probes stop there; a playtest
  should switch to and from it with fighters locked.

## Reproducing

All headless, nothing audible, a scratch settings file:

    SDL_AUDIO_DRIVER=dummy SMASHENGINE_SETTINGS=/tmp/x/settings.ini SM_NIGHT=1 \
    SM_THEME_AT="css:0:30:@day" SM_THEME_STATE="css:0:60,results:1:30" SM_THEME_STATE_SHOT=/tmp/x/shot SM_THEME_STATE_QUIT=1 \
    build-fe/smashengine --headless --library /tmp/x/lib.txt --log-dir /tmp/x/logs --no-pads --games ssb64,melee,brawl,sm4sh,ultimate \
      --game ssb64 --fighter mario --bot-room --stocks 1 --theme "WEEB TRASH" --window 640x360 --quit-at 4000

`SM_THEME_AT` points are `PHASE:VISIT:TICKS:THEME` (phases css, stage, loading, match, results; VISIT is the session's match count,
so the first match and its results are 1); THEME `@day` / `@night` press the shell's buttons. Each `themestate` line lists every
theme-derived value the app holds that frame, and `SM_THEME_STATE_SHOT` writes the frame. Memory: the same run under
`/usr/bin/time -l` with many points. Tests: `tools/test_app_theme_switch.py`, `frontend_party` (S, W2, the rotation part).
