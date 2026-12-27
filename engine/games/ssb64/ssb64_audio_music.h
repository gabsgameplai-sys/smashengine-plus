// ssb64_audio_music.h — SSB64's music, presentation side: the BGM ids (gmMusicID), the stage and victory tables from the decomp, and the
// N64 sequence player (engine/audio/n64seq.h) over S1_music.sbk and the music bank (B1_sounds1.ctl / .tbl), as one pull stream in the
// shared mixer. Private to the adapter: ssb64_audio.h has the public calls.
#pragma once
#include "au_game.h"
#include "au_mix.h"
#include "ssb64_audio.h"

typedef struct Ssb64Music Ssb64Music;

Ssb64Music *ssb64_music_new(AuMixer *mix);   // loads nothing yet
void ssb64_music_free(Ssb64Music *m);
bool ssb64_music_play(Ssb64Music *m, s32 bgm, f32 level);
bool ssb64_music_stopped(const Ssb64Music *m);
s32 ssb64_music_id(const Ssb64Music *m);
bool ssb64_music_source(Ssb64Music *m, AuMusicSource *out);
