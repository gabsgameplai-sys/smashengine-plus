# Rhythm mode: combo scenes and whiffs (plan)

*Written 2026-11-15 from a design discussion with the user. Nothing here is built yet, except the visual-lead flag in the timing test
(FRONTEND.md "The play mode").* It follows on from the timing test's play mode and the beat combo (FRONTEND.md "The beat combo").

## 1. The idea

A rhythm mode where the match is a **show**, loosely tied to your presses, not your presses run through the game's logic. A chart is
a song, authored **notes**, and a string of authored **scenes**: TAS-driven world states that can change fighters, games and stages, and
cut back to a fresh setup (fighters together, 0 %) whenever the show needs one. Hitting the notes keeps the show on its planned path.
Missing fires a **whiff**: the show cuts to a scene where something bad happens to you, and that stretch's notes can't be scored
until the next planned scene starts.

## 2. Decisions so far

- **Player presses never enter the sim.** They only fire whiff events. The sim only ever steps authored TAS inputs, so everything on
  screen depends on the chart plus which whiff events have fired.
- **Notes are separate from inputs.** A note has a time and a lane. The editor can suggest notes from the TAS (e.g. on the frame a hit
  connects, from the sim's hit log, not on the input that started the move), and notes with no game action are allowed (a second B on
  Falcon Punch's hit).
- **A combo scene** = a starting state + TAS inputs + a time-remap curve (song time → scene tick: slow-mo, pause, rewind) + lab param
  overrides. Combo scenes start at fixed song times.
- **A whiff event** = a span of notes, the players it covers, the outcome branches (who missed), and a whiff scene per branch.
- **When a whiff starts: to be tested both ways** (revised 2026-11-16). *On the miss tick:* more responsive, and an early shield press
  gets punished right away instead of showing a shield that then gets hit anyway. *At a fixed point* (e.g. when the span's late
  window closes): a slight delay, but in netplay it waits out most remote results, so fewer whiff → combo corrections, and the whiff
  scene's start is fixed, so it (and its audio, §5) can be prepared in advance. Build both as a per-event (or global) option and
  decide by playtest. Odd states at the cut (a laser already in flight) are hidden by authoring: a whiff always shows something bad
  happening to you (e.g. a jump cut to an explosion on your fighter).
- **Whiff scenes run with no set end.** After their TAS inputs run out the fighters idle until the next combo scene's start time
  cuts them off.
- **Netplay prediction depends on the situation** (§6), not "always predict a miss".

## 3. How it maps onto the engine

- **Seeking.** Every combo scene is known in advance, so at load time each one is stepped once and a `sim_save` is kept every N ticks.
  Seeking (rewind, a whiff starting mid-scene, a netplay correction) = one `sim_load` + at most N steps (~20 µs a tick).
- **Snapshot compatibility.** `sim_load` needs the same MatchAssets and entity cap (`engine/core/sm_sim.h:12-16`, `:108`). The cap is the
  number of slots fixed at `sim_init`, not the live entity count, so entities spawning mid-scene are fine. Set a generous cap.
  A scene with other fighters or another stage is a different match: it gets its **own Sim, built before the song starts**. A chart is
  played as a few preloaded Sims, one per distinct setup, and playback switches which one is shown.
- **Whiff scenes** start from the combo scene's state at the whiff's start (seek, then step the whiff's TAS inputs). On-the-miss-tick
  whiffs vary in their start, so they run live (cheap enough); fixed-point whiffs can be stepped in advance like combo scenes.
- **Time remap.** The sim still steps whole ticks; the curve picks which tick is shown. Smooth slow-mo needs the renderer to interpolate
  between ticks (at 0.5x each tick would otherwise show twice).
- **The sim ending on a KO** stops mattering for combo scenes (authored, they end at a cut). An idling whiff can drift to a blast zone:
  a KO during playback **holds** the scene instead of ending the run, and authors aim for poses that are safe to idle in.
- **Lab params** per scene come from the param work (`engine/core/sm_param.h`). Per-track overrides replace the
  room's params. Changing them mid-song is just another scene setup.

## 4. Judging

- The play mode's judge (`timingtest_judge_*`) is the starting point: EXCELLENT ±2, GREAT ±4, GOOD ±7, MISS to ±12 ticks.
- **When a miss is decided:** a press 8–12 ticks off is a MISS on the press tick; no press is a MISS when the late window closes
  (12 ticks after the note). That tick is the whiff's start.
- *Proposed, not decided:* **window profiles per note** (per lane as the default). Hit notes stay symmetric; defensive notes (shield,
  dodge) get the full early window and only ~1–2 ticks late, since a late shield means you got hit. Most rhythm games are symmetric;
  Pump It Up is reportedly late-wide (−32 / +96 ms); none found with a tiny late window.
- *Open:* should early presses beyond the window (EXTRAs) count as a miss? A per-event flag ("extras in this span count") would stop
  early shield mashing.
- A short late window needs a real **audio/video calibration screen** first (today only `--audio-offset-ms`).
- **Hold notes** (*2026-12-05*, built: FRONTEND.md "Format 3", "Hold notes in play"): the press judged as a tap, then the release against
  the hold's end with windows 1.5x the press windows (EXCELLENT ±3, GREAT ±6, GOOD ±10.5 ticks); earlier is BROKEN (combo 0), held past the
  end completes as GOOD. Charted from takes by a hold threshold (250 ms). *Open:* whether a broken hold in a whiff span should cut to the
  whiff (today only a press MISS does), and whether the late side of a release should be free (today it is judged like the early side).
- **Stick holds** (*2026-12-05*, built: FRONTEND.md "Stick holds"): a STICK / CSTICK note may be a hold too: flick, keep the stick where
  the flick took it, usually flick on from there to the next stick note. Recorded gapless (the hold ends exactly at the next flick of that
  stick). Judged more leniently than buttons and with no end timing: the flick is a stick tap; the hold is KEPT while the stick stays within
  40 degrees of where it settled and outside the neutral circle, BROKEN when it leaves earlier than the end less a grace window (200 ms, at
  most half the hold); flicking on to the next note inside the grace keeps it. A kept hold weighs as one EXCELLENT. *Open:* whether a
  stick hold should care about its direction against the chart (the chart has no directions; today it is the player's own flick's).
- **The D-pad padding** (60 ms, one value for recording, the chart and the judge): one thumb press sending several directions is one press.

## 5. Audio: a timeline, not generated live

**Goal:** the song and every scene's sound effects and voice lines play exactly the same every time, at the expected moments, with no
slowdowns or hiccups, and are editable.

- **Scene sound is baked into clips at authoring time.** Today the sim emits cosmetic events keyed by (tick, entity, seq)
  (`engine/core/sm_sim.h:36`) and each game's adapter (`engine/audio/au_game.h`) turns them into voices live. For this mode the
  editor runs each scene once, captures its events and resolves them through the adapter into concrete **clips**: which sound, start
  time, gain, pan, pitch, and when it is cut. That clip list is the scene's audio track. It is data from then on, so it plays
  identically on every run and every peer.
- **Why bake instead of relying on the same RNG:** the sim's RNG lives in the World (snapshotted), so the same snapshot and inputs
  already give the same events. But some adapters draw their own random numbers outside the sim (SSB64's `rand_1` / `rand_2` in
  `engine/games/ssb64/ssb64_audio.c:326`, not snapshotted), so live audio could differ between runs. Baking freezes whatever was
  picked.
- **The rhythm mode has its own sequencer** on the shared mixer (`au_mix`) and turns the engine's live sound path off for its scenes
  (the events still drive the visual effects). The sequencer plays the song and the active scene's clip track, scheduled to the
  sample against the song's clock.
- **The song's clock is the master clock.** Today the timing test does the opposite: the music follows the sim, nudging its pitch to
  absorb drift. For this mode the shown frame is picked from the audio position (minus the output latency): a slow video frame drops
  a frame of picture, and the audio never stalls. Every clip is decoded into memory before the song starts (no streaming, no decoding
  during play).
- **In the editor** each scene shows as a timeline with waveforms: drag a clip's timing, replace its sound (the user's own audio, or
  another game sound), edit or delete it, add clips that have nothing to do with the game state, and add audio effects on clips or the
  track. A clip is anchored to its scene tick plus an offset, and shown in song time, so changing a scene's time remap moves its
  clips with it.
- **Time remap and audio:** per clip, either keep the sound at normal speed at its remapped start (the default: a slowed hit still
  sounds like a hit), or stretch / pitch it with the remap. Rewinds are authored: silence, reversed clips, or a rewind sound.
- **Cuts:** at a whiff (or the next combo scene) the outgoing scene's clips stop, with a short fade by default. A per-clip "rings out"
  flag lets a long sound carry over the cut. A netplay correction (whiff → combo) is a seek on the timeline: stop the whiff's clips,
  start the combo scene's clips that should be sounding at this moment from the right sample. With baked clips that is easy; with live
  events it would need replaying and de-duplicating sounds.
- **Pause** (later): pausing stops the song's clock, and everything follows it. Normal matches keep their music on pause; this mode does
  not.

## 6. Players, charts and netplay

Charts come in one-player and two-player kinds, like DDR. Everyone shares one screen.

| Case | Highways | What fires a whiff |
|---|---|---|
| 1 player, 1P chart | one | your miss |
| 2 players on netplay, 1P chart | one, both players' judgments shown stacked | a span is whiffed only if **every** player missed it |
| 1 player, 2P chart | two; P1 picks top or bottom | the computer's highway always hits |
| 2 players on netplay, 2P chart | two | shared combo scene: as the 1P chart (with outcome branches if wanted); separate combo scenes: each player's own |

**Peers exchange judgments, not pads:** each note's outcome with its tick. Every peer works out the same whiff events from them. The
canonical whiff start for a span is the **latest** miss tick among the players it covers.

**Contest areas** (research/ui/rhythm_fight.md §15, 2026-12-22) fit the same exchange: an area's winner is a function of the judgments
made by its finalize tick, so every peer knows it one-way latency after that tick; its critical blow comes at least 1067 ms later
(`RH_CONTEST_GAP_MS`: the conductor's planning time plus the blow's approach), so the blow is never predicted or rolled back.

**Prediction for a remote result not yet received**, per event: predict the outcome that keeps the screen from changing on its own,
unless quick response to the local player matters more.

| Situation | Predict the remote player | Possible correction |
|---|---|---|
| 1P chart, shared span | **missed** (no later than you) | whiff → combo when their hit arrives; or the whiff restarts a few ticks later if their miss was later than yours |
| 2P chart, the remote player's own lane | **hit** | combo → whiff when their miss arrives (late by their latency, on their lane) |
| 2P chart, shared scene with outcome branches | **hit** | one branch → another (e.g. "you missed" → "both missed") |

- In a 1P chart the remote player can never turn a combo into a whiff: if you hit, the span is safe. Corrections only go whiff → combo,
  the kind the user wants to feel good.
- Most corrections are hidden: a no-press miss isn't decided until 12 ticks after the note, and by then the remote result has usually
  arrived (one-way latency under ~200 ms).
- **The remote player's judgment popup** (GOOD, MISS...) appears when their result arrives, ideally on the same frame as the
  correction it causes.
- A tunable **whiff grace** (wait up to G ticks for the remote result before cutting to a predicted whiff) is the event version of
  Slippi's input delay. Default 0: the whiff is immediate.
- Determinism: scene playback must give the same result on every peer (same snapshots, same TAS inputs, the same multi-game assets:
  the content negotiation already makes peers agree on assets).

## 7. Authoring workflow

1. **Beat map** (the rhythm studio's beat screen, native: `--rhythm-studio`): press one button along the song; see the beats on a grid and drag them into place.
2. **Annotate** groups of beats with the combo scene each should show.
3. **TAS the combo scenes** (by hand or with Claude), using lab param overrides and time remapping where a move needs retiming.
   Draft scenes could come from the timing test's recording or the beat combo planner.
4. **Place the notes** (suggested from the TAS: hit-connect frames, etc.) and their window profiles.
5. **TAS the whiff scenes** and attach each to a whiff event (a span of notes; not every note or scene needs one).

The TAS editor is the biggest tool to build; the beat map UI is small next to it.

## 8. Build order

1. **First slice:** one player, one game, one match setup. Two hand-authored combo scenes and one whiff scene; the play mode's judge
   with whiff spans; both whiff timings (miss tick, fixed point); keyframe seeking; a basic time remap; KO holds; the song as the master
   clock with baked scene clips played by the rhythm sequencer (no editor yet: clips straight from the capture).
   *Built 2026-11-16* (`--rhythm CHART`, FRONTEND.md "The rhythm mode", `data/rhythm/demo.toml`): scenes are baked to snapshots and one
   stem per scene (not per-sound clips yet: the stem is the capture's mix); both whiff timings; remap; KO hold; song as master clock.
   Follow-ups found: snapshots are ~920 KB (the whole session state; a minute of chart is ~165 MB), a cut's new stem starts ~50 ms in
   (the output queue), visual effects don't tell scenes apart (shared world ticks).
   *Tooling already in place:* `--tt-visual-lead N` in the timing test (the sim runs N ticks ahead of the notes and music) for trying
   notes placed later than their inputs.
2. **A chart file format** (TOML: song, beat map, scenes, notes, whiff events) and a loader; the beat map web UI.
   *Format 1 built 2026-11-17* (FRONTEND.md "The rhythm mode", `rhythm_chart.h`): `[match]` (game, fighters, stage, costumes), `[beats]` (bpm +
   offset, or every tapped beat's ms), times in ticks / ms / beats, scene-relative notes and remaps, multi-line arrays, a `format` version.
   Whiffs left as in step 1 (their design is open). The beat map tool became native, not a web UI (2026-11-17): the rhythm studio
   (`--rhythm-studio`, FRONTEND.md "The rhythm studio"): a theme song picked from a list, its chart in the content folder's rhythm/; a beat
   screen (taps follow the song's notes, not a tempo: snapped to the note attacks; how each tap sits on its note; click to add while paused)
   and a scenes screen (empty: step 7). No BPM, bars or time signature in the studio.
   The highway shows the beats and bars.
3. **Netplay, 1P chart:** judgment exchange, the 1P-chart prediction, corrections, the remote judgment popup, whiff grace.
4. **2P charts:** two highways, the computer highway, separate and shared combo scenes, outcome branches, per-lane prediction.
5. **Several setups in one chart:** several preloaded Sims, multi-game asset preload, switching between them.
6. **Window profiles and a calibration screen** (if §4's proposal is taken up).
7. **The TAS / track editor**, with the audio timeline (waveforms, retiming, replacing, adding clips, effects).
   *Started 2026-11-17* (the studio's scenes screen): an input timeline per scene (lanes per button and stick, both ports), painting
   inputs, dragging the remap's points, the scene setup, undo; a live preview (the chart's match in the studio, the scene held at the cursor
   or played with the song). Sound clips (§5, *2026-11-17*): each game sound captured as its own clip while a scene bakes (the mixer's
   per-voice capture, the adapter naming the event: Melee's), moved / trimmed / muted in the studio; the first edit freezes the scene's
   clips into WAVs + the chart's `sounds`, which input edits then keep (a button rebakes them from the inputs). Still to do: adding remap
   points and scenes, copy / paste, gain / replacing a clip's audio / effects.

## 9. Open questions

- Window profiles per note, and EXTRAs counting as a miss (§4).
- Multi-game asset preload: today's loading is built around one match's assets.
- Drawing two worlds at once (two separate combo scenes side by side on a 2P chart).
- Global state in the sim: several live Sims at once is untested (e.g. `sm_param_on` is a process-wide global, which matters if scenes
  use different lab params).
- Which audio effects the editor offers, and whether they're baked at load or run live.
- Scoring for whiffed stretches (zero, or partial credit for the notes before the miss).
