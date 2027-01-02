// stageprep.c — see stageprep.h.
#include "stageprep.h"

#include <stdio.h>
#include <string.h>

#include "brawl_game.h"
#include "melee_game.h"
#include "sm4sh_game.h"
#include "ssb64_rom.h"
#include "ult_game.h"

static const char *const kGameDir[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

bool stageprep_game(s32 game) { return game == 2 || game == 4; }

static u64 game_source(s32 game)
{
    switch (game) {
    case 0: return ssb64_rom_source();
    case 1: return melee_source();
    case 2: return brawl_source();
    case 3: return sm4sh_source();
    case 4: return ult_source();
    default: return 0;
    }
}

bool stageprep_key(s32 game, s32 gkind, char *item, size_t n, SmCacheKey *k)
{
    if (!stageprep_game(game)) return false;
    const u64 src = game_source(game);
    if (!src) return false;
    snprintf(item, n, "%d", (int)gkind);
    memset(k, 0, sizeof *k);
    k->game = kGameDir[game];
    k->kind = "stageprep";
    k->item = item;
    k->source = src;
    k->version = STAGEPREP_VERSION;
    return true;
}
