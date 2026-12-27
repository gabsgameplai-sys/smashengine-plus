// gamesong.h — a game's own music track streamed from the user's files of that game, outside a match: a theme's
// "game:<game>:<track>" file (theme.h theme_game_ref; the trophy rain themes' menu music). The track id is the one the
// stage-track popup's picks use: Melee's hps name ("menu01": audio/menu01.hps), Brawl's BRSTM stem ("X02":
// sound/strm/X02.brstm), Smash 4's snd_bgm_ bank id ("CRS01_Menu"). The file is read whole (compressed) and decoded as it
// plays; it loops at the track's own loop point. Presentation only; the game's image must be open (gamedata.h).
#pragma once
#include "au_mix.h"
#include "sm_types.h"

typedef struct GameSong GameSong;

// Open `track` of `game` (ManifestGame); NULL with a message in err when the game isn't open or the track isn't there.
GameSong *gamesong_open(s32 game, const char *track, char *err, size_t errlen);
// Its stream for the mixer (valid until gamesong_close), and the level the game plays it at (au_music_play's vol).
AuStream gamesong_stream(GameSong *g);
f32 gamesong_level(const GameSong *g);
void gamesong_close(GameSong *g);
// Back to the track's beginning (a song's `end` looping back to its `start`: themeplay reads on from there). The stream
// (gamesong_stream) may change; false when it can't (it is then silent).
bool gamesong_rewind(GameSong *g);
