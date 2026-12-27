// brawl_audio.h — Brawl's sound, presentation side (research/survey/audio.md). Not sim code: the sim
// emits Brawl's sound events (brawl_sound.h, and the raw PSA sound events of the threads it runs) and
// this plays them through the shared mixer (engine/audio), as melee_audio.c does for Melee.
#pragma once
#include <stdio.h>
#include "au_game.h"
#include "au_mix.h"

typedef struct BrawlAudio BrawlAudio;

// The game must be open. NULL (logged) if its sound data can't be read: that peer hears nothing of
// Brawl, which changes nothing else.
BrawlAudio *brawl_audio_create(AuMixer *mix, const AuSetup *setup);
void brawl_audio_destroy(BrawlAudio *a);
AuGame brawl_audio_game(BrawlAudio *a);
// The narrator's name for a fighter kind (ftKind: SM_CALL_NAME), a sound's name in the archive; NULL none.
const char *brawl_audio_name_sound(s32 kind);
// The narrator's aux effects off a stage (the menus, the results; claims brawl.audio.aux-*): the chains on the Wii's
// AUX A, B, C (A none: its kind 0) and the narrator's sends to each, for a player of extracted (dry) narrator clips.
void brawl_audio_menu_fx(AuAuxDesc bus[3], f32 send[3]);

// --- tools and tests -------------------------------------------------------------------------------------
// A wave sound decoded: its channels (0 if it isn't one), frames, rate and a hash of its PCM.
s32 brawl_audio_sound_info(BrawlAudio *a, s32 id, u32 *frames, u32 *rate, u64 *checksum);
const char *brawl_audio_sound_name(BrawlAudio *a, s32 id);
s32 brawl_audio_find_sound(BrawlAudio *a, const char *name);   // -1 none
// Every wave sound whose name starts with `prefix` (case ignored: "snd_se_narration_"), decoded (its group loaded
// if it isn't), to fn under `group`. Returns the sounds given. For tools (sysaudio).
u32 brawl_audio_export_prefix(BrawlAudio *a, const char *prefix, const char *group, AuExportFn fn, void *user);
// A voice event's clip: entry roll % count of the fighter's (ftKind) Misc Sound List `list`, -1 none.
s32 brawl_audio_voice_id(BrawlAudio *a, s32 kind, u32 list, u32 roll);
// The voice event's pick (BRAWL_EV_VOICE): `arg` is the game's 31-bit random word (entry = arg * count >> 31, randi's scaling), or the entry
// itself for the sim's own plays (event 0x0C00, the KO voice).
s32 brawl_audio_voice_event_id(BrawlAudio *a, s32 kind, u32 list, u32 arg, u32 event);
// A hit's sound by its hitbox's sound type and level (BRAWL_EV_HIT_SFX), -1 none.
s32 brawl_audio_hit_id(const BrawlAudio *a, u32 type, u32 level);
// ... from the event's arguments: the type's (0 plays none), or sound 15 for a hit of no power (brawl_sound_hit)
s32 brawl_audio_hit_event_id(const BrawlAudio *a, const u32 *args, u32 nargs);
// The stage's song (a brsar stream sound), -1 none.
s32 brawl_audio_stage_song(BrawlAudio *a, const char *stage);
// A song by its BRSTM stem ("Z01": sound/strm/Z01.brstm) on the mixer's music now, whatever played. False: not found / not decodable.
bool brawl_audio_play_song(BrawlAudio *a, const char *stem);
// Sounds playing now.
s32 brawl_audio_active(const BrawlAudio *a);
// Diagnostics: the looping sounds still playing (one line each to `f` when not NULL), their count.
u32 brawl_audio_live_loops(const BrawlAudio *a, FILE *f);
