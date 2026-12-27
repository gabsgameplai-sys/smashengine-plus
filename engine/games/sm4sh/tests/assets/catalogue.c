// sm4sh_assets — Smash 4's asset catalogue (sm4sh_assets.h) on the user's image: it is built, its ids are stable across a
// re-index and a cache round trip, a few known roles come out of the stages' own collision files (Mushroom Kingdom U's
// rising ground and Orbital Gate Assault's Arwings, each Arwing an asset of its own), and a few assets of each type load as models.
// Prints the per-category counts and the share of the model data (meshes) whose role is traced / inferred / not yet
// understood.
//
//   sm4sh_assets [--wua IMAGE] [--list [GROUP]] [--roles DIR]
// SKIPs (77) without the image.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_assets.h"
#include "sm4sh_game.h"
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

static const Sm4shAsset *find(const Sm4shAssetCat *c, const char *id)
{
    s32 i = sm4sh_assets_find(c, id);
    return i >= 0 ? &c->e[i] : NULL;
}

static const char *evn(u8 e) { return e == 0 ? "traced" : e == 1 ? "inferred" : "unknown"; }

int main(int argc, char **argv)
{
    const char *img = SM_IMAGE_SM4SH(), *roles = NULL, *list = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--wua") && i + 1 < argc) img = argv[++i];
        else if (!strcmp(argv[i], "--roles") && i + 1 < argc) roles = argv[++i];
        else if (!strcmp(argv[i], "--list")) list = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "";
        else sm_cache_arg(argc, argv, &i);
    }
    char err[256];
    Sm4shAssetCat c;
    CHECK(!sm4sh_assets_index(&c, roles, false, err, sizeof err), "no image: no catalogue");
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    CHECK(sm4sh_assets_index(&c, roles, false, err, sizeof err), "index: %s", err);
    printf("catalogue: %u assets in %.0f ms\n", (unsigned)c.n, (double)c.build_ms);

    const char *tops[] = { "Stages/", "Mode stages/", "Final Smash scenes/", "Items/", "Menus", "Smash Run", "Effects/" };
    for (size_t t = 0; t < sizeof tops / sizeof tops[0]; t++) {
        u32 n = 0, ev[3] = { 0 }, md[3] = { 0 };
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, tops[t], strlen(tops[t]))) {
                u8 k = c.e[i].evidence < 3 ? c.e[i].evidence : 2;
                n++, ev[k]++, md[k] += c.e[i].nmesh;
            }
        printf("  %-20s %5u  (traced %u, inferred %u, unknown %u; meshes %u / %u / %u)\n", tops[t], (unsigned)n, (unsigned)ev[0],
               (unsigned)ev[1], (unsigned)ev[2], (unsigned)md[0], (unsigned)md[1], (unsigned)md[2]);
    }
    u32 tot = c.mesh_ev[0] + c.mesh_ev[1] + c.mesh_ev[2];
    printf("meshes: %u; traced %.1f%%, inferred %.1f%%, not yet understood %.1f%%\n", (unsigned)tot, tot ? 100.0 * c.mesh_ev[0] / tot : 0.0,
           tot ? 100.0 * c.mesh_ev[1] / tot : 0.0, tot ? 100.0 * c.mesh_ev[2] / tot : 0.0);
    u32 by[S4ASSET_TYPES] = { 0 };
    for (u32 i = 0; i < c.n; i++) by[c.e[i].type < S4ASSET_TYPES ? c.e[i].type : 0]++;
    printf("stage sets %u, bone pieces %u, effects %u, items %u, other models %u\n", (unsigned)by[S4ASSET_STAGE_SET], (unsigned)by[S4ASSET_STAGE_BONE],
           (unsigned)by[S4ASSET_EFFECT], (unsigned)by[S4ASSET_ITEM], (unsigned)by[S4ASSET_MODEL]);
    if (list)
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, list, strlen(list)))
                printf("%s#%s | %s | %s | %s | %s | %s | %s\n", c.e[i].source, c.e[i].node, evn(c.e[i].evidence), c.e[i].group, c.e[i].name,
                       c.e[i].ref, c.e[i].note, c.e[i].role);
    CHECK(by[S4ASSET_STAGE_SET] >= 2500 && by[S4ASSET_STAGE_BONE] >= 10 && by[S4ASSET_EFFECT] >= 200 && by[S4ASSET_ITEM] >= 200 && by[S4ASSET_MODEL] >= 100,
          "catalogue too small");

    // known roles, traced to the stages' collision files
    const Sm4shAsset *box = find(&c, "stage/melee/MarioU#model/dyr_S03_green_box_set");
    CHECK(box && !strcmp(box->role, "moving") && box->evidence == S4ASSET_EV_TRACED && strstr(box->ref, "MarioU_03.lvd") &&
              strstr(box->group, "Stages/Mushroom Kingdom U/"),
          "Mushroom Kingdom U's moving green block: %s / %s / %s", box ? box->role : "-", box ? box->group : "-", box ? box->ref : "-");
    const Sm4shAsset *arw = find(&c, "stage/melee/Assault#model/dyr_arwin02_set/arwin02_a_O_OBJ_O_HIR");
    CHECK(arw && arw->type == S4ASSET_STAGE_BONE && arw->evidence == S4ASSET_EV_TRACED && arw->role[0] && strstr(arw->ref, "Assault"),
          "Orbital Gate Assault's Arwing a of set 02 is an asset of its own: %s / %s", arw ? arw->role : "-", arw ? arw->ref : "-");
    const Sm4shAsset *fdp = find(&c, "stage/melee/End_f#model/dyr_ft2_platform1_set");
    CHECK(fdp && fdp->evidence == S4ASSET_EV_TRACED && strstr(fdp->note, "drop-through"), "Final Destination's fortress platform: %s",
          fdp ? fdp->note : "-");
    const Sm4shAsset *eff = find(&c, "stage/melee/MarioU#effect/PtcMarioU_00_unique_Tsurara_Break");
    CHECK(eff && eff->kind == S4ASSET_KIND_EFFECT && eff->evidence == S4ASSET_EV_TRACED && strstr(eff->note, "dys_SUB02_tsurara_TYPE03_set"),
          "the icicle's break effect, placed by the locator: %s", eff ? eff->note : "-");
    const Sm4shAsset *bob = find(&c, "item/common/bombhei#model/body");
    CHECK(bob && !strcmp(bob->role, "item") && strstr(bob->group, "Common items"), "the Bob-omb: %s", bob ? bob->group : "-");

    // ids are stable: a second index and a cache round trip list the same ids for the same things
    Sm4shAssetCat c2, c3;
    CHECK(sm4sh_assets_index(&c2, roles, false, err, sizeof err) && c2.n == c.n, "re-index");
    bool same = c2.n == c.n;
    for (u32 i = 0; same && i < c.n; i++) {
        char id[160];
        snprintf(id, sizeof id, "%s#%s", c.e[i].source, c.e[i].node);
        s32 k = sm4sh_assets_find(&c2, id);
        same = k >= 0 && !strcmp(c2.e[k].group, c.e[i].group) && !strcmp(c2.e[k].dir, c.e[i].dir) && c2.e[k].bone == c.e[i].bone;
    }
    CHECK(same, "the re-index has every id, each for the same thing");
    u32 dup = 0;
    for (u32 i = 0; i < c.n; i++) {
        char id[160];
        snprintf(id, sizeof id, "%s#%s", c.e[i].source, c.e[i].node);
        if (sm4sh_assets_find(&c, id) != (s32)i) {
            if (dup < 5) printf("  duplicate id %s\n", id);
            dup++;
        }
    }
    CHECK(!dup, "%u duplicate ids", (unsigned)dup);
    if (sm4sh_assets_index(&c3, roles, true, err, sizeof err) && sm4sh_assets_index(&c3, roles, true, err, sizeof err)) {
        CHECK(c3.n == c.n, "the cached catalogue has %u assets (built %u)", (unsigned)c3.n, (unsigned)c.n);
        if (c3.n == c.n) CHECK(!strcmp(c3.e[c.n / 2].node, c.e[c.n / 2].node) && !strcmp(c3.e[c.n / 2].note, c.e[c.n / 2].note), "cache round trip");
        printf("cache: %s, %.0f ms\n", c3.from_cache ? "hit" : "miss (cache off?)", (double)c3.build_ms);
        sm4sh_assets_free(&c3);
    }
    sm4sh_assets_free(&c2);

    // a model of each type loads
    const char *sets[] = { "stage/melee/MarioU#model/dyr_S00_ring_set", "stage/melee/End_f#model/stc_End_f_base_set", NULL };
    for (int k = 0; sets[k]; k++) {
        const Sm4shAsset *e = find(&c, sets[k]);
        Sm4shStageModel m;
        bool ok = e && sm4sh_stage_set_import(sm4sh_loader_fs(), e->dir, e->omo[0] ? e->omo : NULL, &m, err, sizeof err);
        CHECK(ok && m.rm.nd > 0, "%s loads: %s", sets[k], e ? err : "not catalogued");
        if (ok) {
            bool lp;
            printf("  %s: %u parts, %u animated (%.0f frames)\n", sets[k], (unsigned)m.rm_nparts, (unsigned)sm4sh_stage_anim_count(&m),
                   (double)sm4sh_stage_anim_frames(&m, 0, &lp));
            sm4sh_stage_model_free(&m);
        }
    }
    if (arw) {
        Sm4shStageModel m;
        bool ok = sm4sh_stage_set_import(sm4sh_loader_fs(), arw->dir, arw->omo[0] ? arw->omo : NULL, &m, err, sizeof err);
        u32 in = 0;
        for (u32 p = 0; ok && p < m.npart_bone; p++) in += m.part_bone[p] >= 0;
        CHECK(ok && in > 0, "the Arwing's set loads with its parts' bones (%u)", (unsigned)in);
        if (ok) sm4sh_stage_model_free(&m);
    }
    if (bob) {
        Sm4shFighterModel m;
        bool ok = sm4sh_fighter_model_import(sm4sh_loader_fs(), bob->dir, 0, &m, err, sizeof err);
        CHECK(ok && m.rm.nd > 0, "the Bob-omb loads: %s", err);
        if (ok) sm4sh_fighter_model_free(&m);
    }
    sm4sh_assets_free(&c);
    printf("sm4sh_assets: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
