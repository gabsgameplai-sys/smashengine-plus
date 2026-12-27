# The victory motions' sounds on the character select

Code: `engine/frontend/uisound/victory*.{c,h}`, `uiplayer.c`, `tools/sounds/ssb64_victory_gen.py`; FRONTEND §3.19 ("The
victory motions' own sounds"); format of the index in `victory.h`. The same scripts' effects and objects:
`docs/ui/victory_fx.md`.

## Why

The live CSS model's select motion (BakeSpec `select`, `bake_spec_resolve`) is a victory pose for almost every fighter:
Brawl, Smash 4, Ultimate and Melee default to `win<N>` (N from `bake_default_win`, or the pose studio's table), SSB64 to its
own select screen's `selected` (a demo status Win1..Win4, `mnPlayersVSGetStatusSelected`). Every such motion has a
script, and the script fires the pose's voice lines and effects at set frames; those are the sounds a fighter plays
on lock-in. Most fighters have some (SSB64 7 of 12, Melee 18 of 26, Brawl 36 of 40, Smash 4 42 of 55, Ultimate 82 of
86); the rest have a select motion whose script plays nothing, or an empty `win2` / `win3` script (the live model falls
back, and the app asks the model's resolved motion).

## Per game: where the events live and how they are read

All animation clocks are 60 frames per second at the motion's own rate 1. Event time = frame / 60.

| game | source of the events | format | sound id | caveats |
|---|---|---|---|---|
| SSB64 | `dFT<F>SubMotionDescs[1..4]` (Win1..Win4) motion scripts in overlay 1; the select screen runs them (`scSubsysFighterProcUpdate` -> `ftMainPlayAnimEventsAll`) | ftMotion commands (op << 26): SyncWait / AsyncWait / loops / subroutine / goto / parallel script; sound ops PlayFGM, PlayVoice, PlayFGMStoreInfo | the overlay data is not in a file the engine reads, so `tools/sounds/ssb64_victory_gen.py` interprets the decomp's tables into `uisound/gen/ssb64_victory.h`; an FGM id rendered through the adapter as `fgm_<id>` | a loop re-firing a sound on one frame is collapsed to one |
| Melee | ftData.x14 (the demo action table) in Pl<Xx>.dat; rows 0 win1, 2 win2, 5 win3, 7 selected; the row's +0xC is the subaction script | subaction commands, `melee_script_translate` (`vic_collect_melee`) | 0x11 SFX (id, volume), 0x12 smash voice (random), 0x26 random SFX, 0x27 sound object; `sfx_<id>` through the adapter | the `selected` row plays nothing for every fighter; the voice flag stays 0 (informational) |
| Brawl | Fit<Name>.pac subactions whose animation is "Win1/Win2/Win3" (the taunts by 0x1BC / 0x1BE / 0x1C0); threads sfx, main, other | subaction events, `brawl_script_translate` (`vic_collect_brawl`) | 0A00/01/02/05/07/09/0A: a brsar sound id -> its name; 0C19/0B/1D/1E/1F: a voice list entry (`brawl_audio_voice_id`) | external calls into Fighter.pac are not followed; Kirby's wins aren't found by animation name; volumes are not in the exported waves, so gains come out 1 |
| Smash 4 | `fighter/<name>/script/animcmd/body/{sound,game}.bin` by `sm4sh_crc32_lower("win1")` ... | ACMD, `sm4sh_fighter_script` (`vic_collect_sm4sh`) | Sound_Effect*, Transient_Sound_Effect, PLAY_SE_NO_3D, PLAY_SE_REMAIN, Low_Voice_Clip, PLAY_FLY_VOICE, PLAY_(SEQUENCE_)DAMAGESTOP: an id (slot<<16 \| tone, or a sequence 0x800000NN: its choices), resolved by `sm4sh_audio_sound_for` | Set_Frame_Speed in a game script would change the timing (not applied) |
| Ultimate | the lua2cpp module's `sound_win1/2/3`, `sound_appealhir/sr/lwr` and the `game_` ones, extracted by `ultx acmd` into `<cache>/ultimate/acmd/<fighter>.acmd` (hash40 names) | ACMD IR, `ult_acmd_translate_ext` (`vic_collect_ult`) | PLAY_SE, PLAY_SE_NO_3D*, PLAY_SEQUENCE*, PLAY_STATUS, PLAY_SE_REMAIN, PLAY_FLY_VOICE, PLAY_DAMAGESTOP: a hash40 label -> `ult_audio_label_for` | a few labels are not found in their bank; some voice banks are absent (Villager, Mega Man, Pac-Man, Isabelle, Piranha Plant, Steve) |

The in-match machinery is reused, not re-run: the same script IR the importers make (walked on its own clock by `vic_walk`:
no sim, nothing synced) and the same audio adapters to name and render the sounds (`selpicksx_render`).

## Costumes with voices of their own

Smash 4 and Ultimate keep some costumes' voices in banks of their own (Smash 4 `snd_vc_<Name>_c<NN>.nus3bank`, Ultimate
`vc_<name>_c<NN>`; claims `sm4sh.audio.costume-bank`, `ult.audio.costume-bank`). `vic_collect_{sm4sh,ult}_costumes`
resolve every sound once per costume of the roster entry and checksum each recording (`VicEv.sum`); `one_fighter` writes a
costume whose list differs from costume 0's as `<fighter>@c<NN>` (all its motions), and `uiplayer` asks `vic_find_costume`
with the locked costume (SM_EV_UI's args[4], the game's own number). Costumes whose banks hold the same recordings (most
of Ultimate's `_c<NN>` files are copies) are not written.

Fighters with sets of their own: Wii Fit Trainer, Robin and Corrin (costumes 1, 3, 5, 7: male / female voice; Ultimate
adds Inkling, Byleth and Ike), Bowser Jr. (1-7: each Koopaling's voice), Bayonetta (Smash 4 4-7; Ultimate 1, 3, 5, 7),
Kazuya (Ultimate), Hero (Ultimate 1, 2, 3, 5, 6, 7), and the wireframe / alternate-sound costumes of Little Mac, Joker
and Sephiroth. Not changed by a costume in these motions: Cloud, Pyra and Mythra, the Ice Climbers (only Popo's scripts
are walked, so Nana's lines aren't in the set), the Pokemon Trainer (his lines are his own scripts, not walked).
Checked offline: `sysaudio --css-mix DIR game:fighter~N/motion` renders a lock-in in costume N.

## Timing on the select screen

Default (`victory_start` absent, or `"lock"`): the victory events start at the lock-in with the announcer's call, and the
live model's select motion starts then too, unwaited (what SSB64's own select screen does). The picks keep their rule:
they start after the call (+ `at`). `victory_start = "after_call"` opts the victory timeline into the shift: events at call
length + `UIPLAYER_PICK_GAP` + time, and the model's select motion waits the same (`uiplayer_select_delay` ->
`models_css_select_delay`, at least 50 ms so the lock-in's sound event has set it), so pose and sounds stay aligned.

## Divergences / open

- Same-frame repeats of one sound are played once. Sounds past the select motion's end still play (a forever loop is
  walked to 15 s; at most 32 events a motion).
- The gains are the motion's balance from the extracted waves' peaks (each clip levelled to 0.7 like the picks): Melee's
  command volume is applied, Brawl / Smash 4 / Ultimate tone volumes are not known here. Each set as a whole is brought to
  one loudness under the narrator's calls (FRONTEND §3.19 "The balance", `uisound/vicnorm.h`), so these only set the balance
  inside a set.
- Brawl: voice-list randomness seems to resolve to one entry (no random rows in the index).
- Checked by event counts per motion, the frames against the decomp (SSB64) and names (Ultimate `vc_<fighter>_win0N`),
  not by ear.
