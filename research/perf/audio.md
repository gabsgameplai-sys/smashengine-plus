# Sound through loads (OPT1223, AUDIO-STUTTER, 2026-12-23)

The player: "currently loads cause audio stutter". Menu and game music broke up when something loaded: entering a match, the
character select loading fighters and skins, stage loads, theme changes, imports.

## Why it stuttered

The output was a pure push model (engine/frontend/app/audio.c): once a frame the main thread mixed enough to keep ~50 ms queued in
the SDL stream, and no other thread ever mixed. SDL's device takes 1024 frames (21.3 ms at 48 kHz) a pull, so the queue held 29-50
ms between top-ups. Any main-thread frame longer than that emptied it and the device played silence for the rest of the frame.

What did not cause it (measured):
- Mixing cost: the longest top-up mix in every run was under 0.2 ms (no `AUDIO SLOW` line in any run); the music decoders
  (opus, mp3, Melee's HPS, Brawl's strm, SSB64's sequencer) all stream from memory inside the mix.
- A lock: there was no callback, so nothing on the device side waited on the loader. The main thread itself did wait on one: an
  adapter build past its deferral window (`take`, late) waits for its game's importer domain lock while a worker imports that game.
- The ring size: 50 ms is the latency the sounds are timed against (themeplay latency, the cinematic's lead ticks); a deeper queue
  would delay every sound, not fix a 300 ms frame.

Where the long frames were (stutter log, `SM_STUTTER_CSV`, headless 2560x1440 offscreen, this Studio under the wave's other agents):

| where | frame | phase |
|---|---|---|
| Ultimate match LOADING | 180-450 ms | asset work (deliveries, uploads) 170-480 ms |
| Ultimate match LOADING | 195 ms | the fighters' status modules (`ult_lua_prewarm`, main.c `match_ready`) |
| Ultimate match LOADING | 240-330 ms | audio: the adapter build waiting on the importer's lock |
| character select, cold | 50-90 ms, several in a row | render (shader builds, portrait uploads) |
| stage select / match start | 40-70 ms | the swap (the GPU backed up) |

## What changed

- **The device's thread mixes while the main thread is away** (audio.c `dev_pull`, `audioown.h`, `au_own.h`). The stream has a get
  callback now. Each pull it counts true underruns (bytes the device asked for that weren't queued: `app_audio_device_stats`, the
  exit line `audio: device: ...`, `audio: the device ran short ...` at most once a second). When the main thread is in an *away
  section* and this pull would leave less than another, the callback takes the audio's lock (try only, never waits) and mixes to the
  same 50 ms depth the main thread's top-up keeps.
- **Away sections**: the frame's draw (render: the importer's deliveries, the models' uploads, the program builds, the swap),
  LOADING's status modules and asset/model checks (`match_ready`), each game adapter's build (its banks read and decoded) and the
  late wait for an importer lock. Every entry to the live audio state (`AU_OWN()`: the public functions of au_mix, audio.c, the theme,
  pack, menu-sound, narrator, TV and shell-sound players, the session's presentation hooks, the challenger's sounds) takes the audio
  back first if its thread had given it away, and keeps it to the section's end, so a stretch that does touch the audio is the main
  thread's as before. The draw's own reads (pictures, song names, the hit markers) are of main-thread-only state and don't take it.
- **Kept on the old push model**: offline renders (WAVs, tests: no device, no lock), and live while samples a caller owns are playing
  or a caller's callback is installed (the rhythm songs, stems, clicks and grains, the song select's preview, the timing test,
  captures, event logs and shapes): the rhythm modes and the rhythm studio.
- The import loop's on/off (`app_audio_ui_sfx_loop`, asked for from the shell's draw each frame) is kept and applied at the frame's
  top-up instead of from the draw: the same frame, before any of it is mixed.

## Numbers (before = `SM_AUDIO_RESCUE=0`, the old push model in the same binary; 3 runs each)

| scenario | before: device underruns, silence | after |
|---|---|---|
| Ultimate quick match load (mario, link) | 19 / 17 / 15, 383 / 348 / 305 ms | 0 / 0 / 0 (19-23 mixes on the device's thread) |
| Melee quick match load | 1 / 0 / 0, 14 ms | 0 / 0 / 0 |
| CSS skin flick (Ultimate Mario, 7 costumes) + match load, warm | 0 / 0 / 0 | 0 / 0 / 0 |
| CSS skin flick + match load, fresh settings | 3 / 0, 42 ms | 0 / 0 (46 / 19 mixes) |
| Scripted load: 150 ms stall every 2 s in an away section | 20 / 24 / 22, 397 / 475 / 440 ms | 0 / 0 / 0 |
| 5 more Ultimate loads after the importer-lock fix (frames to 449 ms) | | 0 in all |

The device's output through the scripted load (SDL's disk driver): before, 4 silent gaps up to 90-110 ms; after, none in 9.4 s of
music. Main-thread waits for the device's mix: 0.00 ms in all (`audio: away sections N, M ended early ... waits`). The longest mix on
the device's thread: 0.17 ms.

Unchanged: the offline WAV renders of a quick match in each of the five games and of a scripted CSS run with a match start are
byte-identical to release's (`--seed 1`); the game screenshots too (the CSS screenshot differs run to run in release itself).

## Not fixed (what it would take)

- **Stalls where the main thread holds the audio**: the sim's tick (its hooks spawn sounds), `app_audio_frame` itself, the shell's
  event handling, and anything inside a section after an entry took the audio back. Measured: the audio phase now peaks at 8-35 ms
  in a load. Loads still inside it: the menus' sounds extracted from a game the first time (`uiplayer_poll`), the MLG cinematic's song
  decoded whole (`mlg_song_load`), a theme's narrator clips, the night screen's jingle. Each could be an away section the way the
  adapters' builds are (what it reads touches no audio until it starts a voice) or move to a worker; none showed up in the scenarios.
- **SDL's own event pump**: on macOS a window drag or resize runs a modal loop inside the pump, outside our frame; the audio stalls
  there as before. A section can't cover code SDL runs between our callbacks.
- **The rhythm modes** keep the push model (above): their songs and stems are caller-owned PCM whose owners free them without asking
  the audio. Moving them under the audio's ownership (copy or refcount the PCM) would let them have it too.
- **A starved machine**: the device's thread mixes only if it gets the CPU; with the wave's agents running (load average 12-20) a few
  frames still hitched, none of them underran.

## Ultimate's sounds at play time (HITCH-LOADS, 2026-12-24)

On a PC whose import cache had no extracted sounds, the victory screen's worst frames were sound file reads in the step that
played them: the narrator's name call (its bank read and extracted at the first SM_CALL_NAME: 1.2 s), the winner's jingle and
the results theme (play_song reading the stream through ultx: 445 ms, 160 ms on the Mac). Now:

- The match fighters' narrator name banks are read by `ult_audio_create` and fetched with the rest of the build's files by
  `ult_audio_prefetch` on its thread at LOADING.
- The results screen's songs are fetched there too: audio.c works out each Ultimate fighter's jingle and the results theme with
  resmusic_cue (`results_songs`) into `AuSetup.songs_ahead`, which the prefetch extracts with the build's files.
- After its build the adapter reads the cache only (`AuSetup.play_local`, `ult_fs_read_local`): a sound or song whose file is not
  there is silent that time ("ultimate audio: ... isn't fetched yet: silent this time" in the log), never an ultx run in the step.
  The sim's sound events are unchanged; only what is heard can differ, and only when the prefetch failed.

The other games' sounds are read from their images (no extraction) and decoded lazily per sound (cheap); none showed in the
hang log.
