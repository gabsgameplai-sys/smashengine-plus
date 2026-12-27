// ultimate_assets — Ultimate's asset catalogue (ult_assets.h) on the user's data.arc: it is built, its ids are stable across a
// re-index and a cache round trip with no duplicates, a few known roles come out of the game's own data (Smashville's platform
// follows its collision, the adventure map's backdrops and fog come from its resource table, the items from ui_item_db, Final
// Destination's effect handles from its package), and a few assets of each kind load as models. Prints the per-category counts
// and the share of the model data (meshes) whose role is traced / inferred / not yet understood.
//
//   ultimate_assets [--arc data.arc] [--list [PREFIX]] [--roles DIR] [--no-reindex]
// SKIPs (77) without data.arc, ultx or the label list.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_cache.h"
#include "sm_imagepath.h"
#include "ult_assets.h"
#include "ult_game.h"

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

static const UltAsset *find(const UltAssetCat *c, const char *id)
{
    s32 i = ult_assets_find(c, id);
    return i >= 0 ? &c->e[i] : NULL;
}

static int cmp_id(const void *a, const void *b)
{
    const UltAsset *x = a, *y = b;
    int s = strcmp(x->source, y->source);
    return s ? s : strcmp(x->node, y->node);
}

// Every id of a in b, naming the same thing (folder, piece, role and group), and the other way round.
static void same_ids(const UltAssetCat *a, const UltAssetCat *b, const char *what)
{
    CHECK(a->n == b->n, "%s: %u assets, then %u", what, (unsigned)a->n, (unsigned)b->n);
    u32 bad = 0;
    for (u32 i = 0; i < a->n; i++) {
        char id[200];
        snprintf(id, sizeof id, "%s#%s", a->e[i].source, a->e[i].node);
        const UltAsset *o = find(b, id);
        if (!o || strcmp(o->dir, a->e[i].dir) || strcmp(o->sub, a->e[i].sub) || strcmp(o->role, a->e[i].role) || strcmp(o->group, a->e[i].group) ||
            o->evidence != a->e[i].evidence || o->nmesh != a->e[i].nmesh) {
            if (bad++ < 5) printf("  %s: %s differs or is missing\n", what, id);
        }
    }
    CHECK(!bad, "%s: %u ids changed", what, (unsigned)bad);
}

int main(int argc, char **argv)
{
    const char *arc = SM_IMAGE_ULT(), *roles = NULL, *list = NULL;
    bool reindex = true;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "--roles") && i + 1 < argc) roles = argv[++i];
        else if (!strcmp(argv[i], "--list")) list = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "";
        else if (!strcmp(argv[i], "--no-reindex")) reindex = false;
        else sm_cache_arg(argc, argv, &i);
    }
    char err[256];
    UltAssetCat c;
    if (ult_open(arc, sm_cache_default_dir(0, "ultimate/arc"), sm_cache_default_dir(1, "ultimate/labels"), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    if (!ult_assets_index(&c, roles, false, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    printf("catalogue: %u assets in %.0f ms\n", (unsigned)c.n, (double)c.build_ms);

    // per top-level category
    const char *tops[] = { "Stages/", "Mode stages/", "World of Light/", "Items/", "Bosses/", "Enemies/", "Final Smash scenes/", "Effect models/", "Effects/" };
    for (size_t t = 0; t < sizeof tops / sizeof tops[0]; t++) {
        u32 n = 0, ev[3] = { 0 }, md[3] = { 0 }, fx = 0;
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, tops[t], strlen(tops[t]))) {
                u8 k = c.e[i].evidence < 3 ? c.e[i].evidence : 2;
                n++, ev[k]++, md[k] += c.e[i].nmesh, fx += c.e[i].type == UASSET_EFFECT;
            }
        printf("  %-22s %5u  (traced %u, inferred %u, unknown %u; effects %u; meshes %u / %u / %u)\n", tops[t], (unsigned)n, (unsigned)ev[0],
               (unsigned)ev[1], (unsigned)ev[2], (unsigned)fx, (unsigned)md[0], (unsigned)md[1], (unsigned)md[2]);
    }
    u32 tot = c.mesh_ev[0] + c.mesh_ev[1] + c.mesh_ev[2];
    printf("meshes: %u; traced %.1f%%, inferred %.1f%%, not yet understood %.1f%%\n", (unsigned)tot, tot ? 100.0 * c.mesh_ev[0] / tot : 0.0,
           tot ? 100.0 * c.mesh_ev[1] / tot : 0.0, tot ? 100.0 * c.mesh_ev[2] / tot : 0.0);
    u32 types[UASSET_TYPES] = { 0 };
    for (u32 i = 0; i < c.n; i++) types[c.e[i].type < UASSET_TYPES ? c.e[i].type : 0]++;
    printf("effect packages: %u read, %u handles; effect scripts %u, their effect requests %u (%u with a named script)\n", (unsigned)c.fx.packages,
           (unsigned)c.fx.handles, (unsigned)c.fx.scripts, (unsigned)c.fx.spawn_calls, (unsigned)c.fx.named_scripts);
    printf("sets %u, pieces %u, effects %u\n", (unsigned)types[UASSET_SET], (unsigned)types[UASSET_PIECE], (unsigned)types[UASSET_EFFECT]);
    if (list)
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, list, strlen(list)))
                printf("%s#%s\t%s\t%s\t%s\t%s\t%s\t%u clips %s\n", c.e[i].source, c.e[i].node, c.e[i].evidence == 0 ? "traced" : c.e[i].evidence == 1 ? "inferred" : "unknown",
                       c.e[i].group, c.e[i].name, c.e[i].ref, c.e[i].note, (unsigned)c.e[i].nclips, c.e[i].clip);

    // counts: the legal stages' folders, the adventure map, the items
    CHECK(types[UASSET_SET] > 4000, "only %u model sets", (unsigned)types[UASSET_SET]);
    CHECK(types[UASSET_EFFECT] > 50, "only %u stage effect handles", (unsigned)types[UASSET_EFFECT]);
    CHECK(types[UASSET_PIECE] > 0, "no pieces (collision instances, fog meshes)");

    // known roles, traced to the game's data
    const UltAsset *e = find(&c, "stage/animal_village/normal#model/dyr_ashiba_hmdl_set");
    CHECK(e && !strcmp(e->role, "platform") && e->evidence == UASSET_EV_TRACED && strstr(e->ref, "xvillage00.lvd"),
          "Smashville's moving platform: %s / %s", e ? e->role : "missing", e ? e->ref : "");
    e = find(&c, "stage/end/normal#model/ring_set");
    CHECK(e && e->evidence == UASSET_EV_TRACED && !strcmp(e->role, "geometry"), "Final Destination's ring_set: %s", e ? e->ref : "missing");
    e = find(&c, "campaign/campaignmap/normal#model/bg_light_near");
    CHECK(e && !strcmp(e->role, "backdrop") && e->evidence == UASSET_EV_TRACED && strstr(e->ref, "resource_tbl_bg"), "the light realm's near backdrop: %s",
          e ? e->ref : "missing");
    u32 fog = 0, inst = 0;
    for (u32 i = 0; i < c.n; i++) {
        fog += c.e[i].type == UASSET_PIECE && c.e[i].piece == UASSET_PIECE_MESH && !strcmp(c.e[i].role, "fog");
        inst += c.e[i].type == UASSET_PIECE && c.e[i].piece == UASSET_PIECE_INST;
    }
    CHECK(fog >= 10, "the far fog model's areas: %u pieces", (unsigned)fog);
    printf("pieces: %u collision instances, %u fog-of-war areas\n", (unsigned)inst, (unsigned)fog);
    e = find(&c, "item/bombhei#model/body/c00");
    CHECK(e && e->evidence == UASSET_EV_TRACED && strstr(e->ref, "ui_item_db"), "the Bob-omb: %s", e ? e->ref : "missing");
    CHECK(e && e->nclips >= 3 && e->kind == UASSET_KIND_ANIMATED, "the Bob-omb's motions: %u clips (%s)", e ? (unsigned)e->nclips : 0u, e ? e->clip : "");
    e = find(&c, "boss/masterhand#model/body/c00");
    CHECK(e && e->nclips >= 20, "Master Hand's motions: %u clips (%s)", e ? (unsigned)e->nclips : 0u, e ? e->clip : "missing");
    e = find(&c, "effect/stage/end#handle/STG_END_RINGAURA1");
    CHECK(e && e->type == UASSET_EFFECT && strstr(e->group, "Final Destination"), "Final Destination's swirl: %s", e ? e->group : "missing");

    // the other effect packages (ult_assets_fx.c): per owner, and a few roles traced to the move scripts and our effect layer
    const char *owners[] = { "Effects/System/", "Effects/Fighters/", "Effects/Items/", "Effects/Assist Trophies/", "Effects/Poke Ball Pokemon/",
                             "Effects/Bosses/", "Effects/Enemies/", "Effects/Menus/", "Effects/Credits/", "World of Light/Map/effects (" };
    u32 fxall = 0;
    for (size_t t = 0; t < sizeof owners / sizeof owners[0]; t++) {
        u32 n = 0, ev[3] = { 0 }, nyu = 0;
        for (u32 i = 0; i < c.n; i++)
            if (c.e[i].type == UASSET_EFFECT && !strncmp(c.e[i].group, owners[t], strlen(owners[t]))) {
                n++, ev[c.e[i].evidence < 3 ? c.e[i].evidence : 2]++;
                nyu += strstr(c.e[i].group, "not yet understood") != NULL;
            }
        fxall += n;
        printf("  %-28s %5u effects (traced %u, inferred %u, unknown %u; not yet understood %u)\n", owners[t], (unsigned)n, (unsigned)ev[0], (unsigned)ev[1],
               (unsigned)ev[2], (unsigned)nyu);
    }
    CHECK(fxall > 5000, "only %u effects of the non-stage packages", (unsigned)fxall);
    CHECK(c.fx.packages == 0 || c.fx.packages > 200, "only %u effect packages read", (unsigned)c.fx.packages);
    e = find(&c, "effect/system/common#handle/SYS_HIT_NORMAL");
    CHECK(e && e->evidence == UASSET_EV_TRACED && !strcmp(e->group, "Effects/System/hit sparks"), "ef_common's medium hit: %s / %s", e ? e->group : "missing",
          e ? e->ref : "");
    e = find(&c, "effect/fighter/mario#handle/MARIO_FB_BULLET_R");
    CHECK(e && e->evidence == UASSET_EV_TRACED && !strcmp(e->group, "Effects/Fighters/Mario/articles/fireball") && strstr(e->ref, "lua2cpp_mario"),
          "Mario's fireball: %s / %s", e ? e->group : "missing", e ? e->ref : "");
    e = find(&c, "effect/fighter/fox#handle/FOX_REF_LOOP");
    CHECK(e && e->evidence == UASSET_EV_TRACED && strstr(e->group, "Fox/down special (Reflector)"), "Fox's Reflector: %s", e ? e->group : "missing");
    e = find(&c, "effect/fighter/mario#handle/MARIO_ATKHI3_ARC");
    CHECK(e && e->evidence == UASSET_EV_TRACED && strstr(e->group, "Mario/up tilt") && strstr(e->ref, "effect_attackhi3"), "Mario's up tilt arc: %s / %s",
          e ? e->group : "missing", e ? e->ref : "");
    e = find(&c, "effect/system/item#handle/SYS_FIREFLOWER_SHOT");
    CHECK(e && e->evidence != UASSET_EV_UNKNOWN && strstr(e->group, "Effects/Items/") && !strstr(e->group, "not yet"), "the Fire Flower's shot: %s / %s",
          e ? e->group : "missing", e ? e->ref : "");

    // no duplicate ids
    UltAsset *sorted = malloc(sizeof *sorted * (c.n ? c.n : 1));
    memcpy(sorted, c.e, sizeof *sorted * c.n);
    qsort(sorted, c.n, sizeof *sorted, cmp_id);
    u32 dups = 0;
    for (u32 i = 1; i < c.n; i++)
        if (!cmp_id(&sorted[i - 1], &sorted[i]) && dups++ < 5) printf("  duplicate %s#%s\n", sorted[i].source, sorted[i].node);
    CHECK(!dups, "%u duplicate ids", (unsigned)dups);
    u32 longid = 0;
    for (u32 i = 0; i < c.n; i++) longid += strlen("ultimate:") + strlen(c.e[i].source) + 1 + strlen(c.e[i].node) >= 128;
    CHECK(!longid, "%u ids longer than asset.h's ASSET_ID_MAX", (unsigned)longid);
    free(sorted);

    // stable ids: a re-index, and a cache round trip
    if (reindex) {
        UltAssetCat c2;
        CHECK(ult_assets_index(&c2, roles, false, err, sizeof err), "re-index: %s", err);
        same_ids(&c, &c2, "re-index");
        ult_assets_free(&c2);
    }
    UltAssetCat w, r;
    bool cached = ult_assets_index(&w, roles, true, err, sizeof err) && ult_assets_index(&r, roles, true, err, sizeof err);
    if (cached && r.from_cache) {
        same_ids(&c, &r, "cache round trip");
        printf("from the cache: %.0f ms\n", (double)r.build_ms);
    } else printf("note: no cache round trip (import cache off)\n");
    if (cached) ult_assets_free(&w), ult_assets_free(&r);

    // models of each kind load
    const char *loads[] = { "stage/end/normal#model/ring_set", "stage/animal_village/normal#model/dyr_ashiba_hmdl_set", "campaign/campaignmap/normal#model/bg_light_near",
                            "item/bombhei#model/body/c00" };
    for (size_t i = 0; i < sizeof loads / sizeof loads[0]; i++) {
        e = find(&c, loads[i]);
        UltModel m;
        u8 *keep = NULL;
        memset(&m, 0, sizeof m);
        bool ok = e && ult_asset_model_load(e, &m, &keep, err, sizeof err);
        CHECK(ok && m.nmesh > 0, "load %s: %s", loads[i], ok ? "no meshes" : err);
        if (ok) printf("loaded %s: %u meshes, %u bones\n", loads[i], (unsigned)m.nmesh, (unsigned)m.nbones), ult_model_free(&m);
        free(keep);
    }
    for (u32 i = 0, done = 0; i < c.n && done != ((1u << UASSET_PIECE_INST) | (1u << UASSET_PIECE_MESH)); i++) {   // a piece of each kind keeps a part of its model
        if (c.e[i].type != UASSET_PIECE || (done & (1u << c.e[i].piece))) continue;
        UltModel m;
        u8 *keep = NULL;
        memset(&m, 0, sizeof m);
        bool ok = ult_asset_model_load(&c.e[i], &m, &keep, err, sizeof err);
        u32 k = 0;
        for (u32 j = 0; ok && keep && j < m.nmesh; j++) k += keep[j];
        CHECK(ok && keep && k > 0 && k <= m.nmesh, "piece %s#%s: %s (%u of %u meshes)", c.e[i].source, c.e[i].node, ok ? "no part kept" : err, (unsigned)k,
              (unsigned)m.nmesh);
        printf("piece %s#%s keeps %u of %u meshes\n", c.e[i].source, c.e[i].node, (unsigned)k, (unsigned)m.nmesh);
        if (ok) ult_model_free(&m);
        free(keep);
        done |= 1u << c.e[i].piece;
    }
    ult_assets_free(&c);
    printf("%s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
