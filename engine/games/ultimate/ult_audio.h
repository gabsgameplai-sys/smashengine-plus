// ult_audio.h — Ultimate's sound, presentation side (research/survey/audio.md §2 Ultimate). Not sim code:
// the sim emits ULT_EV_* (ult_sound.h) and this plays them through the shared mixer (engine/audio), as
// melee_audio.c does for Melee.
//
// Data, read at setup through the module's loader (ult_fs_read: data.arc through the extraction cache
// <root>/ultimate/arc; ult_audio_data.h has the formats), decoded when a sound first plays:
//   - per fighter and costume: sound/bank/fighter/se_<name>_c<NN>.{nus3audio,tonelabel} and
//     sound/bank/fighter_voice/vc_<name>_c<NN>.* (the costume's own banks: male and female Wii Fit
//     Trainer, the Koopalings, Pyra and Mythra, who have no others), else se_<name> / vc_<name>;
//     sound/sequence/fighter/<name>.sqb. A form's or partner's banks come with it (AuSetup lists the
//     bodies), and a sound plays from its owner's banks first (AuSetup.who);
//   - shared: sound/bank/common/se_common.{nus3audio,tonelabel}, sound/sequence/fighter/common.sqb;
//   - the stage's song (AuSetup.music): ui/param/database/ui_stage_db.prc (the stage's bgm_set_id and
//     bgm_setting_no) -> ui_bgm_db.prc (that playlist's incidence<setting> weights, the pick; its
//     ui_bgm_id -> stream_set_id -> info0 -> assigned_info's stream_id -> stream_property.data_name0)
//     -> stream:/sound/bgm/bgm_<data_name0>.nus3audio, Opus (ult_audio_opus.h).
// Behaviour:
//   - a label (hash40) resolves through each bank's .tonelabel to its IDSP entry (au_idsp.h); a
//     sequence (PLAY_SEQUENCE, PLAY_FLY_VOICE) picks one of its weighted choices by a hash of the event's
//     key (the same pick on every resimulation; the game rolls its own RNG: divergence
//     ult.audio.sequence-pick), a choice that names no sound being silence;
//   - 3D sounds pan by the owner's screen position, NO_3D ones sit in the centre;
//   - a fighter's new voice cuts its last one; SET_PLAY_INHIVIT drops the owner's replays of a label
//     within its frames;
//   - stops (STOP_SE by label, a status change's end of its PLAY_STATUS sounds, a special's end of the fighter's
//     loops, claim ult.audio.special-end-loops) reach the owner's older sounds: ducked while
//     predicted, released once final; a playing loop is not started again (ult.audio.loop-once), nor a sound the
//     status code asked is_playing about while it plays (ult.audio.is-playing);
//   - the hit sound: the common bank's se_common_<kind>_hit_<level> by the hitbox's sound attribute
//     (claim ult.audio.hit-se);
//   - the stage's own sounds (ult_audio_stage.h: Final Destination's ambience, transitions, thunder and
//     cubes, Battlefield's ambience): a schedule of the match tick played by the AuGame stage hook, at the
//     tones' bank volumes (claim ult.audio.nus3bank-tone-volume), panned by their emitters;
//   - each tone at its .nus3bank volume, pitch and fade-in, a stop fading it over the tone's release
//     (claim ult.audio.nus3bank-tone-params).
// Not reproduced: the tones' other nus3bank parameters (pitch randomisation, priority, the 3D ranges), the
// stage sounds' 3D model (divergence ult.audio.stage-3d), the voice region/variation picks, footstep
// materials, the crowd and the announcer.
#pragma once
#include "au_game.h"
#include "au_mix.h"

typedef struct UltAudio UltAudio;

// The game must be open. NULL (logged) if its sound data can't be read: that peer hears nothing of
// Ultimate, which changes nothing else.
UltAudio *ult_audio_create(AuMixer *mix, const AuSetup *setup);
// Every file ult_audio_create reads for `setup` put in the import cache ahead of it: the banks (each costume's own
// where it has one), the sequences, the stage's bank, the parameter tables in one ultx run, then the song's stream. A
// file the archive has but the cache lacks is an ultx run of its own when the create reads it (a few hundred ms to
// seconds each on a slow drive), so the app runs this on a thread first and the create reads only the cache. Takes the
// game's lock itself, never across an ultx run (ult_fs_fetch_aside); touches no mixer. False if the game isn't open.
bool ult_audio_prefetch(const AuSetup *setup);
void ult_audio_destroy(UltAudio *a);
AuGame ult_audio_game(UltAudio *a);
// The narrator's name for a fighter kind (kUltKindNames index: SM_CALL_NAME): its bank's path (no extension) and
// label; false none.
bool ult_audio_name_label(s32 kind, const char **bank, const char **label);
// Every entry of a bank (its path without the extension: "sound/bank/narration/vc_narration_common"), loaded if it
// isn't, decoded, to fn (group: the bank's file name; name: the entry's). Returns the entries given. For tools.
u32 ult_audio_export_bank(UltAudio *a, const char *path, AuExportFn fn, void *user);

// For tools and tests.
// A label's decoded sound (NULL if no bank has it); *name gets its entry's name ("" if none).
const AuPcm *ult_audio_label(UltAudio *a, u64 hash40, const char **name);
// The same as a fighter of `kind` (-1: anyone) in `costume` hears it: its own banks first (a costume's
// bank where it has one). *bank gets the bank's path ("" if none).
const AuPcm *ult_audio_label_for(UltAudio *a, u64 hash40, s32 kind, s32 costume, const char **name, const char **bank);
// The label a sequence plays for a roll: the sequence's own label if it isn't one, 0 for silence.
u64 ult_audio_seq_pick(const UltAudio *a, u64 hash40, u32 roll, bool *is_seq);
// The hit sound's label for a COLLISION_SOUND_ATTR_* and ATTACK_SOUND_LEVEL_* (the game's table, claim ult.audio.hit-se-table); 0 for none.
u64 ult_audio_hit_label(u32 attr, u32 level);
// The label a hit plays: ult_audio_hit_label's, the punch set's when no loaded bank holds it.
u64 ult_audio_hit_pick(UltAudio *a, u32 attr, u32 level);
// The song playing (its data_name0), "" if none.
const char *ult_audio_song(const UltAudio *a);
// A song by its stream's data name ("z01_f_mario": sound/bgm/bgm_<name>.nus3audio) on the mixer's music now, whatever played. False: not found / not decodable.
bool ult_audio_play_song(UltAudio *a, const char *name);
// Sounds playing (debug, tests).
s32 ult_audio_active(const UltAudio *a);
// The looping sounds still playing, one line each to f (NULL: only counted): a loop alive at the end of a render is a missing stop,
// or an owner still in the status that plays it (ultimatesim --wav-out prints them).
u32 ult_audio_live_loops(UltAudio *a, FILE *f);
// The presentation-local roll of an event (its key hashed): what a sequence's pick uses.
u32 ult_audio_event_roll(const FxInst *fi);
