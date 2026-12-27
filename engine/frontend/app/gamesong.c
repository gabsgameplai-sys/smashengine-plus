// gamesong.c — see gamesong.h. Each game's stream reader is its audio adapter's (melee_audio.c play_song, brawl_audio.c
// play_song, sm4sh_audio_music.c), used without the adapter.
#include "gamesong.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_audio_rsar.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "gamedata.h"
#include "melee_audio.h"
#include "melee_game.h"
#include "sm4sh_audio_music.h"
#include "sm_lock.h"

struct GameSong {
    s32 game;
    u8 *file;            // Melee's and Brawl's: the track's file, compressed
    u32 size;
    char track[64];
    MeleeHps hps;
    BrstmStream strm;
    Sm4shMusic *sm4sh;   // Smash 4's: its own reader
    AuStream stream;
    f32 level;
};

static Sm4shMusic *sm4sh_start(GameSong *g);

static bool bare(const char *s)
{
    if (!s || !*s || strlen(s) > 48) return false;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-')) return false;
    return true;
}

GameSong *gamesong_open(s32 game, const char *track, char *err, size_t errlen)
{
    if (game < 0 || game >= MGAME_COUNT || !gamedata_is_open(game)) {
        snprintf(err, errlen, "%s isn't open", game >= 0 && game < MGAME_COUNT ? kManifestGameKeys[game] : "the game");
        return NULL;
    }
    if (!bare(track)) {
        snprintf(err, errlen, "a track id is letters, digits, '_' and '-'");
        return NULL;
    }
    GameSong *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->game = game;
    snprintf(g->track, sizeof g->track, "%s", track);
    char path[128];
    u32 size = 0;
    if (game == MGAME_MELEE) {   // ref: melee_audio.c play_song
        snprintf(path, sizeof path, "audio/%s.hps", track);
        g->file = melee_read_file(path, &size);
        g->size = size;
        if (g->file && size >= 0x80 && !memcmp(g->file, " HALPST", 7) && melee_hps_open(&g->hps, g->file, size, true)) {
            g->stream = (AuStream){ &g->hps, g->hps.rate, melee_hps_read };
            g->level = 1.0F;
            return g;
        }
    } else if (game == MGAME_BRAWL) {   // ref: brawl_audio.c play_song (the level: its MIX_GAIN at the songs' usual 127)
        snprintf(path, sizeof path, "sound/strm/%s.brstm", track);
        sm_lock(SM_GAME_BRAWL);
        g->file = brawl_fs() ? brawl_fs_read(brawl_fs(), path, &size) : NULL;
        sm_unlock(SM_GAME_BRAWL);
        g->size = size;
        if (g->file && brstm_open(&g->strm, g->file, size)) {
            g->stream = (AuStream){ &g->strm, g->strm.rate, brstm_read };
            g->level = 0.7F;
            return g;
        }
    } else if (game == MGAME_SM4SH) {
        snprintf(path, sizeof path, "snd_bgm_%s", track);
        g->sm4sh = sm4sh_start(g);
        if (g->sm4sh) return g;
    } else {
        snprintf(err, errlen, "%s: no game tracks outside a match", kManifestGameKeys[game]);
        gamesong_close(g);
        return NULL;
    }
    snprintf(err, errlen, "%s: %s isn't there", kManifestGameKeys[game], path);
    gamesong_close(g);
    return NULL;
}

// (Smash 4's reader starts on a mixer: a scratch one, whose music is then ours)
static Sm4shMusic *sm4sh_start(GameSong *g)
{
    AuMixer *scratch = calloc(1, sizeof *scratch);
    if (!scratch) return NULL;
    au_mix_init(scratch);
    Sm4shMusic *m = sm4sh_music_start_song(scratch, NULL, g->track);
    if (m) {
        g->stream = scratch->music;
        g->level = scratch->music_vol > 0.0F ? scratch->music_vol : 0.4F;
    }
    free(scratch);
    return m;
}

bool gamesong_rewind(GameSong *g)
{
    if (!g) return false;
    if (g->game == MGAME_MELEE && g->stream.user == &g->hps) {   // (the file stays read: only its decoder starts again)
        melee_hps_close(&g->hps);
        if (melee_hps_open(&g->hps, g->file, g->size, true)) return g->stream = (AuStream){ &g->hps, g->hps.rate, melee_hps_read }, true;
    } else if (g->game == MGAME_BRAWL && g->stream.user == &g->strm) {
        brstm_close(&g->strm);
        if (brstm_open(&g->strm, g->file, g->size)) return g->stream = (AuStream){ &g->strm, g->strm.rate, brstm_read }, true;
    } else if (g->game == MGAME_SM4SH && g->sm4sh) {
        sm4sh_music_free(g->sm4sh);
        g->sm4sh = sm4sh_start(g);
        if (g->sm4sh) return true;
    }
    g->stream = (AuStream){ NULL, AU_RATE, NULL };   // (it couldn't: silence)
    return false;
}

AuStream gamesong_stream(GameSong *g)
{
    AuStream z = { NULL, AU_RATE, NULL };
    return g ? g->stream : z;
}

f32 gamesong_level(const GameSong *g) { return g ? g->level : 1.0F; }

void gamesong_close(GameSong *g)
{
    if (!g) return;
    if (g->stream.user == &g->hps) melee_hps_close(&g->hps);
    if (g->stream.user == &g->strm) brstm_close(&g->strm);
    sm4sh_music_free(g->sm4sh);
    free(g->file);
    free(g);
}
