// trophy.c — the trophy providers' registry (trophy.h).
#include "trophy.h"

#include <string.h>

static TrophyProvider s_prov[MGAME_COUNT];
static bool s_has[MGAME_COUNT];

void trophy_register(const TrophyProvider *p)
{
    if (!p || p->game < 0 || p->game >= MGAME_COUNT) return;
    s_prov[p->game] = *p;
    s_has[p->game] = true;
}

const TrophyProvider *trophy_provider(s32 game)
{
    return game >= 0 && game < MGAME_COUNT && s_has[game] ? &s_prov[game] : NULL;
}

int trophy_count(s32 game)
{
    const TrophyProvider *p = trophy_provider(game);
    return p && p->count ? p->count(p->ctx) : 0;
}

bool trophy_info(s32 game, int index, TrophyInfo *out)
{
    const TrophyProvider *p = trophy_provider(game);
    if (!p || !p->info || index < 0 || index >= trophy_count(game)) return false;
    memset(out, 0, sizeof *out);
    out->game = game;
    return p->info(p->ctx, index, out);
}

int trophy_find(s32 game, const char *id)
{
    int n = trophy_count(game);
    TrophyInfo t;
    for (int i = 0; i < n; i++)
        if (trophy_info(game, i, &t) && !strcmp(t.id, id)) return i;
    return -1;
}
