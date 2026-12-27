// asset_trophy.c — the trophy registry (trophy.h) as asset providers (asset.h): one "trophies" provider per game, each a
// thin view over that game's trophy provider, so trophies are listed once (by the trophy code) and appear in the asset
// browser and the lookup API without a second copy. Id: "<game>:trophy#<trophy id>" (the trophy id is the game's own
// file or entry name, stable). Drawn on the trophy's stand-less turntable at the asset's own size.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "asset.h"
#include "mesh.h"
#include "trophy.h"

static s32 s_games[MGAME_COUNT];

static int at_count(void *ctx) { return trophy_count(*(const s32 *)ctx); }

static bool at_info(void *ctx, int index, AssetInfo *out)
{
    s32 g = *(const s32 *)ctx;
    TrophyInfo t;
    if (!trophy_info(g, index, &t)) return false;
    asset_make_id(out->id, sizeof out->id, g, "trophy", t.id);
    out->game = g;
    out->kind = ASSET_KIND_MODEL;
    out->evidence = ASSET_EV_TRACED;   // the game's own trophy table names it (trophy.h's provider cites it)
    snprintf(out->source, sizeof out->source, "trophy");
    snprintf(out->node, sizeof out->node, "%s", t.id);
    snprintf(out->role, sizeof out->role, "trophy");
    snprintf(out->name, sizeof out->name, "%s", t.name[0] ? t.name : t.id);
    // the series line can be long ("Super Mario Bros. / 1985"): its first part is the group
    char series[48];
    snprintf(series, sizeof series, "%s", t.series[0] ? t.series : "Other");
    char *cut = strstr(series, " / ");
    if (cut) *cut = 0;
    for (char *c = series; *c; c++)
        if (*c == '/') *c = '-';
    snprintf(out->group, sizeof out->group, "Trophies/%s", series);
    snprintf(out->ref, sizeof out->ref, "the game's trophy table (trophy.h provider, research/trophies.md)");
    snprintf(out->note, sizeof out->note, "%.300s", t.desc);
    out->has_bounds = true;   // (drawn fitted 1 high on y = 0: at_draw)
    out->bmin[0] = out->bmin[2] = -0.5F, out->bmin[1] = 0.0F;
    out->bmax[0] = out->bmax[2] = 0.5F, out->bmax[1] = 1.0F;
    return true;
}

static bool at_load(void *ctx, int index)
{
    const TrophyProvider *p = trophy_provider(*(const s32 *)ctx);
    return p && p->load && p->load(p->ctx, index);
}

// The trophy provider draws about the origin, turned by yaw and fitted; an asset draw has a full model matrix. The trophy
// is drawn fitted to 1 unit high on y = 0 with the model matrix folded into its view (view * model), so any transform works.
static void at_draw(void *ctx, int index, const AssetDraw *d)
{
    const TrophyProvider *p = trophy_provider(*(const s32 *)ctx);
    if (!p || !p->draw) return;
    TrophyView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view, d->view, d->model);
    memcpy(v.proj, d->proj, sizeof v.proj);
    v.fit = 1.0F;
    v.stand = false;
    p->draw(p->ctx, index, &v);
}

static void at_unload(void *ctx, int index)
{
    const TrophyProvider *p = trophy_provider(*(const s32 *)ctx);
    if (p && p->unload) p->unload(p->ctx, index);
}

void asset_register_trophies(void)
{
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!trophy_provider(g)) continue;
        s_games[g] = g;
        AssetProvider ap;
        memset(&ap, 0, sizeof ap);
        ap.game = g;
        ap.name = "trophies";
        ap.ctx = &s_games[g];
        ap.count = at_count;
        ap.info = at_info;
        ap.load = at_load;
        ap.draw = at_draw;
        ap.unload = at_unload;
        asset_register(&ap);
    }
}
