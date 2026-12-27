// sm4sh_audio.h — Smash 4's sound, presentation side (research/survey/audio.md §2 Smash 4). Not sim code:
// the sim emits S4_EV_* (sm4sh_sound.h) and this plays them through the shared mixer (engine/audio), as
// melee_audio.c does for Melee.
//
// Data, read at setup through the module's loader (sm4sh_fs_read: the dt/ls archive, 1.1.7) and kept in
// the import cache as the archive has it (<root>/sm4sh/sound/, sm_cache; sm4sh_audio_data.h has the
// formats), decoded when a sound first plays:
//   - sound/config/soundlabeltable.bin: sound id -> bank id and tone;
//   - per fighter: fighter/<name>/sound/snd_se_<Name>.nus3bank, snd_vc_<Name>.nus3bank and
//     soundseq_<Name>.sqb (the folder's files: the names' capitals are the game's);
//   - the common sounds: sound/se/snd_se_joucyu.nus3bank (bank 2000, soundlabeltable's slot 0);
//   - the stage's song (AuSetup.music), when there is one: see sm4sh_audio_music.c.
// Behaviour:
//   - an id plays its tone's IDSP (au_idsp.h) at its TONE volume (dB; claim sm4sh.audio.tone-volume); a
//     sequence id (0x800000NN) picks one of its weighted choices, silence included, by a hash of the
//     event's key (the game's own roll isn't reproduced: divergence sm4sh.audio.sequence-pick);
//   - 3D sounds pan by the owner's screen position, PLAY_SE_NO_3D ones sit in the centre;
//   - a fighter's new voice cuts its last one; the inhibit command drops the owner's replays of an id
//     within its frames;
//   - stops (Stop_Sound_Effect by id, a status change's, a motion change's end of the transient sounds)
//     reach the owner's older sounds: ducked while predicted, released once final;
//   - the hit sound: the common bank's snd_se_common_<kind>_hit_<level> by the hitbox's SFX type
//     (claim sm4sh.audio.hit-se).
// Read from the TONE: the volume, the pitch and the play-once flag. Not reproduced: the DTON presets, the TONE's pan, priority and release, the
// soundprioritytable limits, the crowd and the announcer.
#pragma once
#include "au_game.h"
#include "au_mix.h"

typedef struct Sm4shAudio Sm4shAudio;

// The game must be open. NULL (logged) if its sound data can't be read: that peer hears nothing of
// Smash 4, which changes nothing else.
Sm4shAudio *sm4sh_audio_create(AuMixer *mix, const AuSetup *setup);
void sm4sh_audio_destroy(Sm4shAudio *a);
AuGame sm4sh_audio_game(Sm4shAudio *a);
// The narrator's name for a fighter kind (the 1.1.7 kind table: SM_CALL_NAME): its bank's path and tone; false none.
bool sm4sh_audio_name_tone(s32 kind, const char **bank, const char **tone);
// The narrator's call for a costume with a name entry of its own (sm4sh_costume.h: name_index 2..): the tone, in the
// fighter's name bank, into out; false for the fighter's base call. Bowser Jr.'s Koopalings and Olimar's Alph have
// tones of their own (snd_se_narration_characall_Larry ... _Ludwig, _PikminAlph); another fighter's second entry is
// its base tone + "_c01" (the female Villager's and Wii Fit Trainer's). Claim sm4sh.ui.costume_names.
bool sm4sh_audio_name_tone_costume(s32 kind, s32 name_index, char *out, size_t n);
// Every tone of a bank (its path in the archive: "sound/se/snd_se_narration_common.nus3bank"), loaded if it isn't,
// decoded, to fn (group: the bank's file name). Returns the tones given. For tools (sysaudio).
u32 sm4sh_audio_export_bank(Sm4shAudio *a, const char *path, AuExportFn fn, void *user);

// For tools and tests.
// A sound id's decoded sound (NULL if it names none, or its bank isn't loaded); *name its tone's name.
const AuPcm *sm4sh_audio_sound(Sm4shAudio *a, u32 id, const char **name);
// The same as a fighter of `kind` (-1: anyone) in `costume` hears it (its costume's bank where one stands
// in for the id's); *bank gets the bank's path ("" if none).
const AuPcm *sm4sh_audio_sound_for(Sm4shAudio *a, u32 id, s32 kind, s32 costume, const char **name, const char **bank);
// The bank id a sound id names (soundlabeltable), 0xFFFFFFFF none; *loaded whether that bank is here.
u32 sm4sh_audio_bank_id(const Sm4shAudio *a, u32 id, bool *loaded);
// Which of a fighter's costume banks (snd_*_c<NN>) a costume takes: NN, 0 for the fighter's own.
s32 sm4sh_audio_costume_variant(s32 kind, s32 costume);
// The id a sequence plays for a roll (0xFFFFFFFF silence); an id that isn't a sequence is returned as is.
u32 sm4sh_audio_seq_pick(const Sm4shAudio *a, s32 kind, u32 id, u32 roll);
// The KO voice list's entry n (0, 1: the blast's screams, 2: the star KO's) of a fighter of `kind`: a sound id of its voice bank, 0xFFFFFFFF none.
u32 sm4sh_audio_ko_voice(const Sm4shAudio *a, s32 kind, u32 n);
// The common bank's hit sound for a hitbox's SFX type and level: a sound id, 0xFFFFFFFF none.
u32 sm4sh_audio_hit_sound(const Sm4shAudio *a, u32 type, u32 level);
// The presentation-local roll of an event (its key hashed).
u32 sm4sh_audio_event_roll(const FxInst *fi);
s32 sm4sh_audio_active(const Sm4shAudio *a);
const char *sm4sh_audio_song(const Sm4shAudio *a);
// A song by its bank name ("Z01_F_Mario": content/sound/bgm/snd_bgm_<song>.nus3bank) on the mixer's music now, whatever played. False: not found.
bool sm4sh_audio_play_song(Sm4shAudio *a, const char *song);
