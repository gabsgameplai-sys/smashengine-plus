// melee_audio.h — Melee's sound, presentation side: the disc's sound data and the sound driver's
// behaviour, reimplemented from the decomp (research/survey/audio.md §2 Melee). Not sim code: the
// sim emits MELEE_EV_* (melee_sound.h) and this plays them through the shared mixer (engine/audio).
//
// Data, read at match setup through the import cache (sm_cache: <root>/melee/sound/, the files as
// the disc has them; ADPCM is decoded when a sample is first played):
//   - audio/us/smash2.sem: one script per sound id (AXDriver_8038DA70). A sound id is
//     bank * 10000 + index; the script is bank_start[bank] + index.
//   - audio/us/<bank>.ssm: DSP ADPCM samples, numbered by a global sample id (fid) that the
//     scripts' "play" command names (HSD_SynthSFXLoad). Loaded: main.ssm, each fighter's bank,
//     and any other bank the first time one of its sounds plays.
//   - main.dol: the floor materials' footstep and landing sounds (mplib.c mpLib_803BF248).
//   - the stage's grGroundParam (its music, and the chance of its alternate song) and the
//     audio/<song>.hps stream (lbaudio_ax.c hps_files).
// Behaviour (sysdolphin/baselib/axdriver.c, synth.c; lb/lbaudio_ax.c):
//   - each sound runs its .sem script on the AX frame (5 ms): waits, sample starts, volume, pan and
//     pitch (absolute and relative), priority, loops, sleep and key-off (AXDriverInterp,
//     AXDriverExec); the script's pan overrides the caller's at the first flush; the level is
//     script volume x caller volume;
//   - a new sample on a track (a per-owner track 0x1E + 2 port + sub, ...; a hit sound's shared
//     track) keys off the last one on it (HSD_SynthSFXPlayWithGroup);
//   - a stop (MELEE_EV_SFX_STOP) keys off the owner's sounds on those tracks that started before it
//     (HSD_AudioSFXKeyOffTrack): ducked while predicted, released once final;
//   - key-off fades as the synth's volume envelope does (at most 3200 / 32767 per AX frame);
//   - voices: the AX's 64, the lowest priority giving way (AXAcquireVoice), a keyed-off one first.
// The narrator: the match start's and end's calls (sm_start.h SM_EV_NARRATE, a Melee stage's) from nr_name.ssm and
// nr_vs.ssm (melee_audio_call_id), loaded with the stage.
// Not reproduced: the aux sends (reverb, the .sem's ops 16-21), the size/metal voice variants, the
// crowd, and the menus' sounds.
#pragma once
#include "au_game.h"
#include "au_mix.h"

typedef struct MeleeAudio MeleeAudio;

typedef struct MeleeAudioSetup {
    const char *stage;             // melee_stage.c's name ("last", "battle", ...), NULL = none
    s32 fighter_kinds[8];          // FighterKind (kMeleeFighters index), -1 = none
    s32 nfighters;
} MeleeAudioSetup;

// The disc must be open (melee_open). NULL (logged) if the sound data can't be read: that peer
// hears nothing of Melee, which changes nothing else.
MeleeAudio *melee_audio_create(AuMixer *mix, const MeleeAudioSetup *setup);
// A song chosen instead of the stage's own (audio/<song>.hps: the stage-track popup's, from data/picks.toml), before
// the match's BGM event; an unknown name changes nothing.
void melee_audio_set_song(MeleeAudio *ma, const char *song);
// A song by its hps name (audio/<song>.hps: "ff_mario") on the mixer's music now, whatever played. False: not found / not an hps.
bool melee_audio_play_song(MeleeAudio *ma, const char *song);
void melee_audio_destroy(MeleeAudio *ma);
AuGame melee_audio_game(MeleeAudio *ma);
// The narrator's sound id for an SmCall (sm_start.h), -1 when Melee has none.
s32 melee_audio_call_id(s32 call);
// The narrator's name for a fighter kind (kMeleeFighters index: SM_CALL_NAME), its sound id; -1 none.
s32 melee_audio_name_id(s32 kind);
// Every sample of a bank (audio/us/<ssm>.ssm: "nr_name", "main"), loaded if it isn't, decoded, to fn (name:
// "sample_<fid>", the global sample id its sounds' .sem scripts play). Returns the samples given. For tools.
u32 melee_audio_export_bank(MeleeAudio *ma, const char *ssm, AuExportFn fn, void *user);

// For tools and tests: the sound ids a footstep/landing event plays (MSFX_F_STEP), in order, and
// the id -> script / sample lookups.
s32 melee_audio_step_ids(const MeleeAudio *ma, const u32 *args, s32 *out, s32 max);
bool melee_audio_has_sound(const MeleeAudio *ma, s32 id);
// The stage's song for a MELEE_EV_BGM roll: hps_files index, -1 none.
s32 melee_audio_bgm_for_roll(const MeleeAudio *ma, u32 roll);
const char *melee_audio_bgm_name(s32 song);
// Decode sample `fid` for inspection (NULL if absent). The PCM lives as long as `ma`.
const AuPcm *melee_audio_sample(MeleeAudio *ma, s32 fid);
// The .hps song stream on its own (synth.c HSD_SynthPStream*; tools such as the inventory's sminv): `f` stays the
// caller's for the reader's life. melee_hps_read is an AuStream read (stereo s16 at h->rate); with loop false it
// ends at the song's end or its jump back to the loop. melee_hps_length: the song's frames up to that point and
// the loop's first frame (-1 none).
typedef struct MeleeHps {
    const u8 *b;
    u32 size, block, rate, chans;
    s16 coef[2][16];
    s16 *pcm;
    u32 frames, at;
    bool loop;
} MeleeHps;
bool melee_hps_open(MeleeHps *h, const u8 *f, u32 size, bool loop);
u32 melee_hps_read(void *user, s16 *out, u32 frames);
void melee_hps_close(MeleeHps *h);
bool melee_hps_length(const u8 *f, u32 size, s64 *frames, s64 *loop_start);
// Instances running (debug, tests).
s32 melee_audio_active(const MeleeAudio *ma);
