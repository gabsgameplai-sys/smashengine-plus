// sm4sh_audio_music.h — Smash 4's stage music (presentation side): the stage's song picked from its My
// Music list and streamed from its loose IDSP bank (content/sound/bgm/), looping.
#pragma once
#include "au_game.h"
#include "au_mix.h"

typedef struct Sm4shMusic Sm4shMusic;

// The same with a song chosen by name (content/sound/bgm/snd_bgm_<song>.nus3bank: the inventory's track id, the
// stage-track popup's from data/picks.toml) instead of the stage's list; song NULL: the list's.
Sm4shMusic *sm4sh_music_start_song(AuMixer *mix, const char *stage, const char *song);
const char *sm4sh_music_name(const Sm4shMusic *m);
// The song for its loudness normalisation (au_game.h AuMusicSource), false if it isn't the mixer's music now.
bool sm4sh_music_source(Sm4shMusic *m, const AuMixer *mix, AuMusicSource *out);
void sm4sh_music_free(Sm4shMusic *m);
