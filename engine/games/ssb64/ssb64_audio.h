// ssb64_audio.h — SSB64's sound, presentation side: the ROM's sound data and HAL's "FGM" sound
// player, reimplemented from the decomp (research/survey/audio.md §2 SSB64). Not sim code: the sim
// emits SSB64_EV_* (ssb64_sound.h) and this plays them through the shared mixer (engine/audio), as
// melee_audio.c does for Melee.
//
// Data, read at match setup through the import cache (sm_cache: <root>/ssb64/sound/, the ROM's
// bytes as it has them; VADPCM is decoded when a wave first plays), ROM offsets of US 1.0:
//   - B1_sounds2.ctl / .tbl: one ALBank, one instrument of 322 ALSounds, each a VADPCM wave (order 2,
//     4 predictors; 26 loop) in the .tbl (syAudioLoadAssets: bank1 is the sound effects' bank);
//   - fgm.ucd: 695 sound scripts, one per FGM id (the "voice scripts": notes, articulation, volume,
//     pan, priority, exclusion group, forks, loops);
//   - fgm.tbl: 464 articulations (per-note programs: volume, pan, pitch, the wave to start, LFOs,
//     loops, the key-off);
//   - fgm.unk: 100 LFOs (shape, target, period in FGM ticks, amplitude, offset).
// Behaviour (src/libultra/n_audio/n_env.c ~3746-5458, the synth's client func_800293A8 every 184
// samples of 32 kHz, 5.75 ms; here a mixer ticker every 276 output frames at 48 kHz):
//   - a play starts a script player (func_800269C0; 24 of them, none stolen: a 25th plays nothing);
//     its first step runs on the next tick, as the game's does;
//   - each player's notes start a voice running an articulation (24 voices, 48 LFOs); a voice
//     needs one of the synth's 16 physical voices, the lowest priority giving way (n_alSynAllocVoice);
//   - level = articulation volume x (script volume x caller volume) (the synth's volume, linear;
//     trimmed by 0.6 here, divergences.toml ssb64.audio.level),
//     pan = articulation pan + (the caller's balance, or the script's pan) - 64, pitch in cents from
//     the note and the articulation; a wave plays at the synth's 32 kHz times the pitch ratio (the
//     FGM player ignores the bank's rate); a key-off ramps to silence over one tick;
//   - an exclusion group (op 0xDE) stops the other players of the group whose priority is not
//     higher, or this one;
//   - a stop (SSB64_EV_SFX_STOP) stops the player a handle names and the players it forked
//     (func_80026738): ducked while predicted, stopped once final; a misprediction's play is
//     cancelled in 2 ms.
// Not reproduced: the aux (reverb) send (the game's effect type is AL_FX_NONE for SFX anyway), the
// synth's 5.75 ms volume ramps between ticks (changes are immediate), the menus' sound players.
//
// The music (S1_music.sbk over B1_sounds1.ctl/.tbl, 47 sequences by gmMusicID) is played by the N64 sequence player
// (engine/audio/n64seq.h) as the mixer's music stream; ssb64_audio_music.c holds it. The adapter starts a stage's own
// theme at creation when the AuSetup is for music (a picked track, AuSetup.song, wins: a BGM id in decimal or its name),
// and the calls below start and stop any BGM: the victory screen's jingle, then the results theme.
#pragma once
#include "au_game.h"
#include "au_mix.h"

typedef struct Ssb64Audio Ssb64Audio;

// The game must be open. NULL (logged) if its sound data can't be read: that peer hears nothing of
// SSB64, which changes nothing else.
Ssb64Audio *ssb64_audio_create(AuMixer *mix, const AuSetup *setup);
void ssb64_audio_destroy(Ssb64Audio *a);
AuGame ssb64_audio_game(Ssb64Audio *a);
// The announcer's FGM script for an SmCall (sm_start.h: the stage's game's SM_EV_NARRATE), -1 when SSB64 has none.
s32 ssb64_audio_call_fgm(s32 call);
// The announcer's FGM naming fighter kind `kind` (nFTKind: SM_CALL_NAME), -1 none.
s32 ssb64_audio_name_fgm(s32 kind);

// --- the music (ssb64_audio_music.c) ------------------------------------------------------------------------
// The BGM ids are the game's gmMusicID (src/gm/gmsound.h).
enum {
    SSB64_BGM_PUPUPU, SSB64_BGM_ZEBES, SSB64_BGM_INISHIE, SSB64_BGM_INISHIE_HURRY, SSB64_BGM_SECTOR, SSB64_BGM_JUNGLE, SSB64_BGM_CASTLE,
    SSB64_BGM_YAMABUKI, SSB64_BGM_YOSTER, SSB64_BGM_HYRULE, SSB64_BGM_BATTLE_SELECT, SSB64_BGM_WIN_DEFAULT, SSB64_BGM_WIN_MARIO,
    SSB64_BGM_WIN_METROID, SSB64_BGM_WIN_DONKEY, SSB64_BGM_WIN_KIRBY, SSB64_BGM_WIN_FOX, SSB64_BGM_WIN_MOTHER, SSB64_BGM_WIN_YOSTER,
    SSB64_BGM_WIN_FZERO, SSB64_BGM_WIN_PMONSTERS, SSB64_BGM_WIN_ZELDA, SSB64_BGM_RESULTS, SSB64_BGM_BOSS_STAGE, SSB64_BGM_BOSS_ENTRY,
    SSB64_BGM_LAST, SSB64_BGM_1P_BONUS_STAGE, SSB64_BGM_1P_STAGE_CLEAR, SSB64_BGM_1P_BONUS_STAGE_CLEAR, SSB64_BGM_1P_GAME_CLEAR,
    SSB64_BGM_1P_BONUS_STAGE_FAILURE, SSB64_BGM_1P_GAME_END_CHOICE, SSB64_BGM_1P_GAME_OVER, SSB64_BGM_OPENING, SSB64_BGM_EXPLAIN,
    SSB64_BGM_1P_INTRO, SSB64_BGM_ZAKO, SSB64_BGM_METAL, SSB64_BGM_ENDING, SSB64_BGM_STAFFROLL, SSB64_BGM_MESSAGE, SSB64_BGM_1P_CHALLENGER,
    SSB64_BGM_TRAINING_MODE, SSB64_BGM_DATA, SSB64_BGM_MODE_SELECT, SSB64_BGM_HAMMER, SSB64_BGM_STAR, SSB64_BGM_COUNT
};
// A BGM named as the victory table and the picks name it: its decimal id, the decomp's name without the prefix ("Pupupu", "WinMario",
// "Results": data/victory/themes.toml), or its display name; -1 if it is none.
s32 ssb64_bgm_by_name(const char *song);
// The BGM a stage plays (its GRKind, SessionStage.gkind; each map's bgm_id: relocData/2xx_GR*Map.c), -1 none.
s32 ssb64_bgm_for_stage(s32 gkind);
// The victory jingle of fighter `kind` (nFTKind; mnVSResultsPlayWinBGM: Mario and Luigi share one, Pikachu and Jigglypuff, the others
// without one the default).
s32 ssb64_bgm_win(s32 kind);
// Start BGM `bgm` (replacing any music this adapter was playing), true if it plays. The data is read at the first call (through
// the import cache); false, nothing playing, if it can't be. `level` scales it (1 as the game mixes it). Stage music loops by the
// sequence's own loop events; a jingle ends.
bool ssb64_audio_play_bgm(Ssb64Audio *a, s32 bgm, f32 level);
// The BGM started last (-1 none, or stopped by ssb64_audio_stop_bgm), and whether its sequence has since ended: a jingle's end is the
// cue for the results theme (mnVSResultsAudioThreadUpdate: the sequence player stops, then nSYAudioBGMResults). AuGame.play_song takes
// the same names (ssb64_bgm_by_name), which is the generic cue's way in (frontend/resmusic.h).
s32 ssb64_audio_bgm(const Ssb64Audio *a);
bool ssb64_audio_bgm_stopped(const Ssb64Audio *a);

// --- for tools and tests ------------------------------------------------------------------------
// The bank's sounds and the FGM tables' sizes.
typedef struct Ssb64AudioInfo {
    u32 nsounds, nscripts, narts, nlfos;
    u32 bank_rate;                  // the ALBank's sampleRate (the FGM player doesn't use it)
    u32 nloops;                     // sounds whose wave loops
} Ssb64AudioInfo;
Ssb64AudioInfo ssb64_audio_info(const Ssb64Audio *a);
// Sound `i`'s wave, decoded on first use (NULL if absent). The PCM lives as long as `a`.
const AuPcm *ssb64_audio_wave(Ssb64Audio *a, s32 i);
// Walk FGM script `id` and every articulation it names without running them: false if a byte
// doesn't parse or an index is out of range. Counts what it saw.
typedef struct Ssb64ScriptInfo {
    u32 bytes, notes, forks, arts, waves, lfos;
    u8 group, prio;
} Ssb64ScriptInfo;
bool ssb64_audio_script_info(const Ssb64Audio *a, s32 id, Ssb64ScriptInfo *out);
// Live state (debug, tests): script players running, voices holding a mixer voice, and the plays
// refused (the 24 players all busy).
s32 ssb64_audio_players(const Ssb64Audio *a);
s32 ssb64_audio_voices(const Ssb64Audio *a);
u32 ssb64_audio_refused(const Ssb64Audio *a);
