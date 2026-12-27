// app_asset — the asset registry (asset.h) with stand-in providers, no game data: registration and replacement, the
// flattened per-game list over several providers, the id scheme (make / parse, stable whatever order a provider lists
// in), lookup and draw by id, and the trophy wrapper over a stand-in trophy provider.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "trophy.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: ");                                                                                          \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

// A stand-in provider: n assets whose ids come from their data ("thing<k>"), listed in an order that may be shuffled.
typedef struct Fake { int n; int order[8]; int loads, draws; const char *src; } Fake;
static int f_count(void *ctx) { return ((Fake *)ctx)->n; }
static bool f_info(void *ctx, int i, AssetInfo *out)
{
    Fake *f = ctx;
    int k = f->order[i];
    char node[16];
    snprintf(node, sizeof node, "thing/%d", k);
    asset_make_id(out->id, sizeof out->id, out->game, f->src, node);
    snprintf(out->name, sizeof out->name, "thing %d", k);
    snprintf(out->group, sizeof out->group, "Things/%s", k % 2 ? "odd" : "even");
    out->evidence = ASSET_EV_INFERRED;
    return true;
}
static bool f_load(void *ctx, int i)
{
    (void)i;
    ((Fake *)ctx)->loads++;
    return true;
}
static void f_draw(void *ctx, int i, const AssetDraw *d)
{
    (void)i, (void)d;
    ((Fake *)ctx)->draws++;
}

static int t_count(void *ctx) { return *(int *)ctx; }
static bool t_info(void *ctx, int i, TrophyInfo *out)
{
    (void)ctx;
    snprintf(out->id, sizeof out->id, "TyThing%d", i);
    snprintf(out->name, sizeof out->name, "Thing %d", i);
    snprintf(out->series, sizeof out->series, "Things / 2001");
    return true;
}

int main(void)
{
    // ids
    char id[ASSET_ID_MAX], src[64], node[64];
    s32 g = -1;
    asset_make_id(id, sizeof id, MGAME_MELEE, "GrIz.dat", "map/3/j1");
    CHECK(!strcmp(id, "melee:GrIz.dat#map/3/j1"), "make: %s", id);
    CHECK(asset_parse_id(id, &g, src, sizeof src, node, sizeof node) && g == MGAME_MELEE && !strcmp(src, "GrIz.dat") && !strcmp(node, "map/3/j1"),
          "parse");
    CHECK(asset_parse_id("ultimate:fighter/mario#model", &g, NULL, 0, NULL, 0) && g == MGAME_ULTIMATE, "parse ultimate");
    CHECK(!asset_parse_id("nope", NULL, NULL, 0, NULL, 0) && !asset_parse_id("zelda:a#b", NULL, NULL, 0, NULL, 0) &&
              !asset_parse_id("melee:#b", NULL, NULL, 0, NULL, 0) && !asset_parse_id(NULL, NULL, NULL, 0, NULL, 0),
          "malformed ids");

    // registry: two providers for Melee, one for Brawl
    CHECK(asset_count(MGAME_MELEE) == 0 && !asset_lookup("melee:a#thing/0", NULL), "empty registry");
    Fake a = { 3, { 0, 1, 2 }, 0, 0, "a.dat" }, b = { 2, { 0, 1 }, 0, 0, "b.dat" }, c = { 4, { 0, 1, 2, 3 }, 0, 0, "c.dat" };
    AssetProvider pa = { MGAME_MELEE, "a", &a, f_count, f_info, f_load, f_draw, NULL, NULL, NULL, NULL, NULL };
    AssetProvider pb = pa, pc = pa;
    pb.name = "b", pb.ctx = &b;
    pc.game = MGAME_BRAWL, pc.name = "c", pc.ctx = &c;
    asset_register(&pa);
    asset_register(&pb);
    asset_register(&pc);
    CHECK(asset_provider_count() == 3, "three providers");
    CHECK(asset_count(MGAME_MELEE) == 5 && asset_count(MGAME_BRAWL) == 4 && asset_count(MGAME_SSB64) == 0, "per-game counts");
    AssetInfo in;
    CHECK(asset_info(MGAME_MELEE, 3, &in) && !strcmp(in.id, "melee:b.dat#thing/0") && in.game == MGAME_MELEE, "flattened: %s", in.id);
    CHECK(!asset_info(MGAME_MELEE, 5, &in) && !asset_info(MGAME_MELEE, -1, &in), "out of range");
    AssetRef r;
    CHECK(asset_lookup("melee:a.dat#thing/2", &r) && r.slot == 0 && r.index == 2, "lookup");
    CHECK(asset_lookup("brawl:c.dat#thing/3", &r) && r.slot == 2 && r.index == 3, "lookup in another game");
    CHECK(!asset_lookup("melee:c.dat#thing/3", NULL), "the game key picks the providers");
    // the same thing keeps its id when the provider lists in another order (a re-index): the lookup follows it
    a.order[0] = 2, a.order[2] = 0;
    CHECK(asset_lookup("melee:a.dat#thing/2", &r) && r.slot == 0 && r.index == 0, "stable id, new order: index %d", (int)r.index);
    // a provider registered again with its name replaces itself
    a.n = 2;
    asset_register(&pa);
    CHECK(asset_provider_count() == 3 && asset_count(MGAME_MELEE) == 4, "replace");
    // draw by id: loads on first use
    AssetDraw d;
    asset_draw_init(&d, NULL, NULL);
    CHECK(d.model[0] == 1.0F && d.model[15] == 1.0F && d.clip == -1, "draw init");
    CHECK(asset_draw_id("melee:b.dat#thing/1", &d) && b.loads == 1 && b.draws == 1, "draw by id");
    CHECK(!asset_draw_id("melee:b.dat#thing/7", &d), "no draw for an unknown id");

    // the trophy wrapper: a stand-in trophy provider for Smash 4 appears as assets
    int nt = 4;
    TrophyProvider tp = { MGAME_SM4SH, &nt, t_count, t_info, NULL, NULL, NULL };
    trophy_register(&tp);
    asset_register_trophies();
    CHECK(asset_count(MGAME_SM4SH) == 4, "trophies as assets: %d", asset_count(MGAME_SM4SH));
    CHECK(asset_info(MGAME_SM4SH, 2, &in) && !strcmp(in.id, "sm4sh:trophy#TyThing2") && !strcmp(in.group, "Trophies/Things") &&
              in.evidence == ASSET_EV_TRACED && !strcmp(in.name, "Thing 2"),
          "trophy asset: %s %s", in.id, in.group);
    CHECK(!asset_draw_id("sm4sh:trophy#TyThing2", &d), "a trophy that can't load doesn't draw");
    asset_unregister_all();
    CHECK(asset_count(MGAME_MELEE) == 0, "unregister");
    printf("app_asset: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
