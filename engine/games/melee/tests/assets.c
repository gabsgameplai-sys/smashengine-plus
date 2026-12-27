// melee_assets — Melee's asset catalogue (melee_assets.h) on the user's disc: it is built, its ids are stable across a
// re-index and a cache round trip, a few known roles come out of the stage code (Fountain of Dreams' side platforms move,
// traced to grizumi.c), and a few assets of each type load as models. Prints the per-category counts and the share of
// the model data (meshes) whose role is traced / inferred / not yet understood.
//
//   melee_assets [--iso melee.iso] [--list] [--roles DIR]
// SKIPs (77) without the disc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_assets.h"
#include "melee_game.h"
#include "sm_cache.h"
#include "sm_imagepath.h"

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

static const MeleeAsset *find(const MeleeAssetCat *c, const char *id)
{
    s32 i = melee_assets_find(c, id);
    return i >= 0 ? &c->e[i] : NULL;
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE(), *roles = NULL;
    bool list = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--roles") && i + 1 < argc) roles = argv[++i];
        else if (!strcmp(argv[i], "--list")) list = true;
        else sm_cache_arg(argc, argv, &i);
    }
    char err[256];
    MeleeAssetCat c;
    CHECK(!melee_assets_index(&c, roles, false, err, sizeof err), "no disc: no catalogue");
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    CHECK(melee_assets_index(&c, roles, false, err, sizeof err), "index: %s", err);
    printf("catalogue: %u assets in %.0f ms\n", (unsigned)c.n, (double)c.build_ms);

    // per top-level category
    const char *tops[] = { "Stages/", "Effects/", "Items/", "Enemies/", "Menus/", "Game screens/", "HUD/", "1P mode intros/", "Notices/", "Cutscenes/" };
    for (size_t t = 0; t < sizeof tops / sizeof tops[0]; t++) {
        u32 n = 0, ev[3] = { 0 }, md[3] = { 0 };
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, tops[t], strlen(tops[t]))) {
                u8 k = c.e[i].evidence < 3 ? c.e[i].evidence : 2;
                n++, ev[k]++, md[k] += c.e[i].ndobj;
            }
        printf("  %-16s %5u  (traced %u, inferred %u, unknown %u; meshes %u / %u / %u)\n", tops[t], (unsigned)n, (unsigned)ev[0], (unsigned)ev[1],
               (unsigned)ev[2], (unsigned)md[0], (unsigned)md[1], (unsigned)md[2]);
    }
    u32 tot = c.dobj_ev[0] + c.dobj_ev[1] + c.dobj_ev[2];
    printf("meshes: %u; traced %.1f%%, inferred %.1f%%, not yet understood %.1f%%\n", (unsigned)tot, tot ? 100.0 * c.dobj_ev[0] / tot : 0.0,
           tot ? 100.0 * c.dobj_ev[1] / tot : 0.0, tot ? 100.0 * c.dobj_ev[2] / tot : 0.0);
    if (list)
        for (u32 i = 0; i < c.n; i++)
            printf("%-34s %-8s %-12s %-60s %s\n", c.e[i].node, c.e[i].file, c.e[i].evidence == 0 ? "traced" : c.e[i].evidence == 1 ? "inferred" : "unknown",
                   c.e[i].group, c.e[i].name);

    // counts: every stage file with a map_head (76 on a US disc), every effect bank, the common items, the menus
    u32 gobjs = 0, joints = 0, effects = 0, items = 0, ui = 0;
    for (u32 i = 0; i < c.n; i++) {
        const MeleeAsset *e = &c.e[i];
        gobjs += e->type == MASSET_STAGE_GOBJ;
        joints += e->type == MASSET_STAGE_JOINT;
        effects += e->type == MASSET_EFFECT;
        items += e->type == MASSET_ITEM;
        ui += e->type == MASSET_SCENE || e->type == MASSET_JOINT;
    }
    printf("map gobjs %u, joint assets %u, effects %u, items %u, menu models %u\n", (unsigned)gobjs,
           (unsigned)joints, (unsigned)effects, (unsigned)items, (unsigned)ui);
    CHECK(gobjs >= 380 && joints >= 50 && effects >= 100 && items >= 60 && ui >= 50, "catalogue too small");

    // known roles (traced from the stage code)
    const MeleeAsset *lp = find(&c, "GrIz.dat#map/3/j1"), *rp = find(&c, "GrIz.dat#map/3/j2"), *col = find(&c, "GrIz.dat#map/4");
    CHECK(lp && !strcmp(lp->role, "platform") && lp->evidence == MASSET_EV_TRACED && strstr(lp->ref, "grizumi.c") && strstr(lp->group, "Fountain of Dreams/platforms"),
          "Fountain of Dreams' left platform: %s / %s / %s", lp ? lp->role : "-", lp ? lp->group : "-", lp ? lp->ref : "-");
    CHECK(lp && (strstr(lp->note, "mov") || strstr(lp->name, "mov") || strstr(lp->note, "rise")), "the left platform moves: '%s' '%s'", lp ? lp->name : "",
          lp ? lp->note : "");
    CHECK(rp && !strcmp(rp->role, "platform"), "Fountain of Dreams' right platform");
    CHECK(col && col->evidence != MASSET_EV_UNKNOWN, "Fountain of Dreams' water column is understood");
    const MeleeAsset *fd = find(&c, "GrNLa.dat#map/3");
    CHECK(fd && strstr(fd->group, "Stages/Final Destination/"), "Final Destination's name from its role file");
    const MeleeAsset *bob = find(&c, "ItCo.usd#item/6");
    CHECK(bob && strstr(bob->name, "Bob-omb") && strstr(bob->group, "Common items"), "the Bob-omb: %s", bob ? bob->name : "-");
    const MeleeAsset *goldeen = find(&c, "ItCo.usd#item/A1");
    CHECK(goldeen && strstr(goldeen->name, "Goldeen") && strstr(goldeen->group, "Pokemon"), "Goldeen: %s", goldeen ? goldeen->name : "-");
    // effects grouped by what spawns them: the electric hit spark's generator (0xC, effect 0x3E9 from ftcoll.c's table), Fox's
    // blaster shot (effect 0x48E, itfoxblaster.c), a stage's own generator (map_ptcl) spawned by its code
    const MeleeAsset *spark = find(&c, "EfCoData.dat#ptcl/12");
    CHECK(spark && spark->type == MASSET_PTCL && spark->evidence == MASSET_EV_TRACED && !strcmp(spark->group, "Effects/System/hit sparks"),
          "the electric hit spark: %s", spark ? spark->group : "-");
    const MeleeAsset *blaster = find(&c, "EfFxData.dat#effect/BBD");
    CHECK(blaster && strstr(blaster->group, "Effects/Fighters/Fox/") && blaster->play == MASSET_PLAY_GFX && blaster->play_id == 0x48E,
          "Fox's blaster shot: %s", blaster ? blaster->group : "-");
    const MeleeAsset *izumi = find(&c, "GrIz.dat#ptcl/4");
    CHECK(izumi && strstr(izumi->group, "Effects/Stages/Fountain of Dreams/") && izumi->play_id == 0x7534 && strstr(izumi->ref, "grizumi.c"),
          "Fountain of Dreams' generator 0x7534: %s", izumi ? izumi->ref : "-");
    u32 ptcl = 0;
    for (u32 i = 0; i < c.n; i++) ptcl += c.e[i].type == MASSET_PTCL;
    CHECK(ptcl >= 900, "particle generators catalogued: %u", (unsigned)ptcl);

    // ids are stable: a second index and a cache round trip list the same ids for the same things
    MeleeAssetCat c2, c3;
    CHECK(melee_assets_index(&c2, roles, false, err, sizeof err) && c2.n == c.n, "re-index");
    bool same = c2.n == c.n;
    for (u32 i = 0; same && i < c.n; i++) {
        char id[128];
        snprintf(id, sizeof id, "%s#%s", c.e[i].file, c.e[i].node);
        s32 k = melee_assets_find(&c2, id);
        same = k >= 0 && !strcmp(c2.e[k].group, c.e[i].group) && c2.e[k].a == c.e[i].a && c2.e[k].b == c.e[i].b;
    }
    CHECK(same, "the re-index has every id, each for the same thing");
    u32 dup = 0;
    for (u32 i = 0; i < c.n; i++) {
        char id[128];
        snprintf(id, sizeof id, "%s#%s", c.e[i].file, c.e[i].node);
        if (melee_assets_find(&c, id) != (s32)i) dup++;
    }
    CHECK(!dup, "%u duplicate ids", (unsigned)dup);
    if (melee_assets_index(&c3, roles, true, err, sizeof err) && melee_assets_index(&c3, roles, true, err, sizeof err)) {
        CHECK(c3.n == c.n, "the cached catalogue has %u assets (built %u)", (unsigned)c3.n, (unsigned)c.n);
        if (c3.n == c.n) CHECK(!strcmp(c3.e[c.n / 2].node, c.e[c.n / 2].node) && !strcmp(c3.e[c.n / 2].note, c.e[c.n / 2].note), "cache round trip (%s against %s)", c3.e[c.n / 2].node, c.e[c.n / 2].node);
        printf("cache: %s, %.0f ms\n", c3.from_cache ? "hit" : "miss (cache off?)", (double)c3.build_ms);
        melee_assets_free(&c3);
    }
    melee_assets_free(&c2);

    // a few models of each type load
    const char *loads[] = { "GrIz.dat#map/3", "GrIz.dat#map/3/j1", "GrNLa.dat#map/4", "EfCoData.dat#effect/9", "ItCo.usd#item/6", NULL };
    const char *ui_id = NULL;
    for (u32 i = 0; i < c.n && !ui_id; i++)
        if (c.e[i].type == MASSET_SCENE && !strncmp(c.e[i].file, "MnMa", 4)) ui_id = c.e[i].node;
    for (int k = 0; loads[k]; k++) {
        const MeleeAsset *e = find(&c, loads[k]);
        if (!e) {
            CHECK(0, "%s not catalogued", loads[k]);
            continue;
        }
        MeleeItemModel m;
        u32 first, count;
        bool ok = melee_asset_model_load(e, &m, &first, &count, err, sizeof err);
        CHECK(ok && m.nparts > 0, "%s loads: %s", loads[k], ok ? "no parts" : err);
        if (ok) {
            if (e->type == MASSET_STAGE_JOINT) CHECK(first == (u32)e->b && count >= 1, "%s: its subtree %u+%u", loads[k], first, count);
            if (e->nsets) {
                bool lp2;
                f32 fr = melee_asset_clip_frames(&m, 0, &lp2);
                printf("  %s: %u parts, clip 0 %.0f frames%s\n", loads[k], (unsigned)m.nparts, (double)fr, lp2 ? " (loops)" : "");
            }
            melee_item_model_free(&m);
        }
    }
    melee_assets_free(&c);
    printf("melee_assets: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
