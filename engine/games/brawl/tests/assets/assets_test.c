// brawl_assets — Brawl's asset catalogue (brawl_assets.h) on the user's own files: it is built, its ids are stable across a
// re-index and a cache round trip, a few known roles come out of the stage code and data (Battlefield's three platforms
// are grounds the module creates and the collision binds; Final Destination's stage is model data 2), the Subspace
// Emissary group has levels and enemies, and a few models of each kind load. Prints the per-category counts and the share
// of the model data (draw calls) whose role is traced / inferred / not yet understood.
//
//   brawl_assets [--iso DIR] [--list [PREFIX]] [--roles DIR]
// SKIPs (77) without the game folder.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_assets.h"
#include "brawl_game.h"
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

static const BrawlAsset *find(const BrawlAssetCat *c, const char *id)
{
    s32 i = brawl_assets_find(c, id);
    return i >= 0 ? &c->e[i] : NULL;
}

static const char *ev_name(u8 e) { return e == BASSET_EV_TRACED ? "traced" : e == BASSET_EV_INFERRED ? "inferred" : "unknown"; }

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_BRAWL(), *roles = NULL, *list = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--roles") && i + 1 < argc) roles = argv[++i];
        else if (!strcmp(argv[i], "--list")) list = i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "";
        else sm_cache_arg(argc, argv, &i);
    }
    char err[256];
    BrawlAssetCat c;
    CHECK(!brawl_assets_index(&c, roles, false, err, sizeof err), "no disc: no catalogue");
    if (brawl_open(iso, err, sizeof err)) {
        printf("SKIP: no Brawl game folder (%s)\n", err);
        return 77;
    }
    CHECK(brawl_assets_index(&c, roles, false, err, sizeof err), "index: %s", err);
    printf("catalogue: %u assets from %u archives in %.0f ms\n", (unsigned)c.n, (unsigned)c.nfiles, (double)c.build_ms);
    if (list) {
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, list, strlen(list)))
                printf("%-8s %4u %-60s %-48s | %s | %s | %s | %s#%s\n", ev_name(c.e[i].evidence), (unsigned)c.e[i].ndraw, c.e[i].group, c.e[i].name, c.e[i].role,
                       c.e[i].ref, c.e[i].note, c.e[i].file, c.e[i].node);
    }

    // per top-level category (and Subspace's levels / enemies)
    const char *tops[] = { "Stages/", "Subspace Emissary/Levels/", "Subspace Emissary/Enemies/", "Subspace Emissary/Common", "Items/", "Effects/", "Menus/" };
    u32 total = 0;
    for (size_t t = 0; t < sizeof tops / sizeof tops[0]; t++) {
        u32 n = 0, ev[3] = { 0 }, md[3] = { 0 };
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, tops[t], strlen(tops[t]))) {
                u8 k = c.e[i].evidence < 3 ? c.e[i].evidence : 2;
                n++, ev[k]++, md[k] += c.e[i].ndraw;
            }
        total += n;
        printf("  %-34s %5u  (traced %u, inferred %u, unknown %u; meshes %u / %u / %u)\n", tops[t], (unsigned)n, (unsigned)ev[0], (unsigned)ev[1], (unsigned)ev[2],
               (unsigned)md[0], (unsigned)md[1], (unsigned)md[2]);
    }
    CHECK(total == c.n, "%u assets outside the top-level groups", (unsigned)(c.n - total));
    u32 tot = c.draw_ev[0] + c.draw_ev[1] + c.draw_ev[2];
    printf("meshes: %u; traced %.1f%%, inferred %.1f%%, not yet understood %.1f%%\n", (unsigned)tot, tot ? 100.0 * c.draw_ev[0] / tot : 0.0,
           tot ? 100.0 * c.draw_ev[1] / tot : 0.0, tot ? 100.0 * c.draw_ev[2] / tot : 0.0);
    u32 bones = 0, levels = 0, enemies = 0;
    for (u32 i = 0; i < c.n; i++) {
        bones += c.e[i].type == BASSET_BONE;
        levels += !strncmp(c.e[i].group, "Subspace Emissary/Levels/", 25) && strstr(c.e[i].name, "level terrain") != NULL;
        enemies += !strncmp(c.e[i].group, "Subspace Emissary/Enemies/", 26) && strcmp(c.e[i].role, "effect");
    }
    printf("bone assets (split from their models) %u, Subspace levels with a terrain %u, enemy models %u\n", (unsigned)bones, (unsigned)levels, (unsigned)enemies);
    CHECK(c.n > 2000 && bones > 20 && levels > 100 && enemies > 40, "catalogue too small");
    CHECK(c.draw_ev[2] * 2 < tot, "more than half of the meshes not understood");
    // the Subspace levels' objects are named by the placement record that puts them in (brawl_adventure.h): few left not understood
    u32 lv_unknown = 0, lv_draws = 0;
    for (u32 i = 0; i < c.n; i++)
        if (!strncmp(c.e[i].group, "Subspace Emissary/Levels/", 25)) lv_draws += c.e[i].ndraw, lv_unknown += c.e[i].evidence == BASSET_EV_UNKNOWN ? c.e[i].ndraw : 0;
    CHECK(lv_unknown * 100 < lv_draws, "Subspace levels: %u of %u meshes not understood", (unsigned)lv_unknown, (unsigned)lv_draws);
    {
        const BrawlAsset *door = find(&c, "stage/adventure/060001.pac#1.1/2.102/AdvGdtDoor01");
        CHECK(door && door->evidence == BASSET_EV_TRACED && strstr(door->name, ": door") && strstr(door->ref, "GDOR") && strstr(door->note, "(3170, 190)"),
              "060001's door: %s / %s / %s", door ? door->name : "-", door ? door->ref : "-", door ? door->note : "-");
        const BrawlAsset *ground = find(&c, "stage/adventure/060001.pac#1.1/2.0/060mAdvJungle01");
        CHECK(ground && strstr(ground->note, "Goomba x14") && strstr(ground->note, "1 door"), "060001's placements: %s", ground ? ground->note : "-");
    }

    // known roles (traced from the stage module and the collision data)
    for (int k = 1; k <= 3; k++) {
        char id[128];
        snprintf(id, sizeof id, "stage/melee/STGBATTLEFIELD.PAC#1.1/2.1%d/zStgBattleFieldAshiba0%d", k, k);
        const BrawlAsset *p = find(&c, id);
        CHECK(p && !strcmp(p->role, "platform") && p->evidence == BASSET_EV_TRACED && strstr(p->ref, "st_battle.rel") && strstr(p->group, "Battlefield/platforms"),
              "Battlefield's platform %d: %s / %s / %s", k, p ? p->role : "-", p ? p->group : "-", p ? p->ref : "-");
    }
    const BrawlAsset *fd = NULL;
    for (u32 i = 0; i < c.n && !fd; i++)
        if (!strcmp(c.e[i].file, "stage/melee/STGFINAL.PAC") && !strncmp(c.e[i].arcpath, "1.1/2.2", 8) && c.e[i].type == BASSET_MODEL) fd = &c.e[i];
    CHECK(fd && strstr(fd->name, "grFinalStage") && strstr(fd->group, "Stages/Final Destination/"), "Final Destination's stage: %s / %s", fd ? fd->name : "-",
          fd ? fd->group : "-");
    const BrawlAsset *goomba = NULL;
    for (u32 i = 0; i < c.n && !goomba; i++)
        if (!strncmp(c.e[i].group, "Subspace Emissary/Enemies/", 26) && strstr(c.e[i].group, "Kuribo") && strcmp(c.e[i].role, "effect")) goomba = &c.e[i];
    CHECK(goomba && goomba->evidence == BASSET_EV_TRACED && strstr(goomba->ref, "kind 0") && goomba->nclips > 10, "the Goomba: %s / %s", goomba ? goomba->group : "-",
          goomba ? goomba->ref : "-");

    // the effects (brawl_assets_fx.c): every EFLS entry, by owner, with how its role is known
    {
        const char *owners[] = { "Effects/System/", "Effects/Fighters/", "Effects/Items/", "Effects/Stages/", "Effects/Subspace Emissary/", "Effects/Minigames/" };
        u32 nfx = 0;
        for (size_t t = 0; t < sizeof owners / sizeof owners[0]; t++) {
            u32 n = 0, ev[3] = { 0 };
            for (u32 i = 0; i < c.n; i++)
                if (c.e[i].type == BASSET_EFFECT && !strncmp(c.e[i].group, owners[t], strlen(owners[t]))) n++, ev[c.e[i].evidence < 3 ? c.e[i].evidence : 2]++;
            printf("  effects %-28s %5u  (traced %u, inferred %u, unknown %u)\n", owners[t], (unsigned)n, (unsigned)ev[0], (unsigned)ev[1], (unsigned)ev[2]);
        }
        for (u32 i = 0; i < c.n; i++) nfx += c.e[i].type == BASSET_EFFECT;
        printf("  effects in all %u\n", (unsigned)nfx);
        CHECK(nfx > 5000, "only %u effect entries", (unsigned)nfx);
        // a hit spark (our code: the damage effector's table), a fighter's projectile (its moveset's scripts), an enemy's (its archive's scripts)
        const BrawlAsset *hit = find(&c, "effect/ef_common.pac#efls/1"), *blast = find(&c, "effect/fighter/ef_fox.pac#efls/11"),
                         *rush = find(&c, "effect/enemy/ef_prim.pac#efls/20");
        CHECK(hit && hit->evidence == BASSET_EV_TRACED && !strcmp(hit->group, "Effects/System/hit sparks") && strstr(hit->ref, "reqCommonEffectParam"),
              "the normal hit spark: %s / %s", hit ? hit->group : "-", hit ? hit->ref : "-");
        CHECK(blast && blast->evidence == BASSET_EV_TRACED && !strcmp(blast->group, "Effects/Fighters/Fox/neutral special") && strstr(blast->ref, "FitFox.pac") &&
                  strstr(blast->note, "graphic 0x7000B"),
              "Fox's blaster shot: %s / %s / %s", blast ? blast->group : "-", blast ? blast->ref : "-", blast ? blast->note : "-");
        CHECK(rush && rush->evidence == BASSET_EV_TRACED && strstr(rush->group, "Subspace Emissary/Enemies/Primid/") && strstr(rush->ref, "EnmPrim"),
              "the Primid's rush: %s / %s", rush ? rush->group : "-", rush ? rush->ref : "-");
        CHECK(brawl_assets_fx_file("effect/fighter/ef_fox.pac") == 7 && brawl_assets_fx_file("effect/ef_common.pac") == 0 && blast && brawl_assets_fx_index_of(blast) == 11,
              "graphic file numbers");
        // the enemies' own banks (claim brawl.enemy.effect-banks): 0x7D the Goomba's .. 0xC4, the Primid's 0xB2 and Tabuu's 0xC1 among them
        CHECK(brawl_assets_fx_file("effect/enemy/ef_kuribo.pac") == 0x7D && brawl_assets_fx_file("effect/enemy/ef_flows.pac") == 0x97 &&
                  brawl_assets_fx_file("effect/enemy/ef_prim.pac") == 0xB2 && brawl_assets_fx_file("effect/enemy/ef_taboo.pac") == 0xC1 &&
                  brawl_assets_fx_file("effect/enemy/ef_falconflyer.pac") == 0xC4 && brawl_assets_fx_file("effect/enemy/ef_gal.pac") == 0x86,
              "the enemies' graphic file numbers");
    }

    // ids are stable: a second index and a cache round trip list the same ids for the same things
    BrawlAssetCat c2, c3;
    CHECK(brawl_assets_index(&c2, roles, false, err, sizeof err) && c2.n == c.n, "re-index");
    bool same = c2.n == c.n;
    for (u32 i = 0; same && i < c.n; i++) {
        char id[160];
        snprintf(id, sizeof id, "%s#%s", c.e[i].file, c.e[i].node);
        s32 k = brawl_assets_find(&c2, id);
        same = k >= 0 && !strcmp(c2.e[k].group, c.e[i].group) && !strcmp(c2.e[k].model, c.e[i].model) && c2.e[k].bone == c.e[i].bone;
    }
    CHECK(same, "the re-index has every id, each for the same thing");
    u32 dup = 0;
    for (u32 i = 0; i < c.n; i++) {
        char id[160];
        snprintf(id, sizeof id, "%s#%s", c.e[i].file, c.e[i].node);
        if (brawl_assets_find(&c, id) != (s32)i) {
            if (dup < 5) printf("  duplicate id %s\n", id);
            dup++;
        }
    }
    CHECK(!dup, "%u duplicate ids", (unsigned)dup);
    if (brawl_assets_index(&c3, roles, true, err, sizeof err) && (brawl_assets_free(&c3), brawl_assets_index(&c3, roles, true, err, sizeof err))) {
        CHECK(c3.n == c.n, "the cached catalogue has %u assets (built %u)", (unsigned)c3.n, (unsigned)c.n);
        if (c3.n == c.n) CHECK(!strcmp(c3.e[c.n / 2].node, c.e[c.n / 2].node) && !strcmp(c3.e[c.n / 2].note, c.e[c.n / 2].note), "cache round trip");
        printf("cache: %s, %.0f ms\n", c3.from_cache ? "hit" : "miss (cache off?)", (double)c3.build_ms);
        brawl_assets_free(&c3);
    }
    brawl_assets_free(&c2);

    // a model of each source loads, with its clips
    const char *loads[] = { "stage/melee/STGBATTLEFIELD.PAC#1.1/2.11/zStgBattleFieldAshiba01", NULL, NULL, NULL, NULL };
    int nl = 1;
    const char *want[] = { "Subspace Emissary/Levels/", "Subspace Emissary/Enemies/", "Items/" };
    static char ids[3][160];
    for (int w = 0; w < 3; w++)
        for (u32 i = 0; i < c.n; i++)
            if (!strncmp(c.e[i].group, want[w], strlen(want[w])) && c.e[i].type == BASSET_MODEL && c.e[i].kind != BASSET_KIND_EFFECT) {
                snprintf(ids[w], sizeof ids[w], "%s#%s", c.e[i].file, c.e[i].node);
                loads[nl++] = ids[w];
                break;
            }
    for (int k = 0; k < nl; k++) {
        const BrawlAsset *e = find(&c, loads[k]);
        if (!e) {
            CHECK(0, "%s not catalogued", loads[k]);
            continue;
        }
        BrawlStageModel m;
        bool ok = brawl_asset_model_load(&m, e->file, e->arcpath, e->model, err, sizeof err);
        CHECK(ok && m.rm.np > 0, "load %s: %s", loads[k], ok ? "no parts" : err);
        if (ok) {
            u32 nc = brawl_asset_model_clip_count(&m);
            CHECK(nc == e->nclips, "%s: %u clips loaded, %u catalogued", loads[k], (unsigned)nc, (unsigned)e->nclips);
            if (nc) CHECK(brawl_asset_model_set_clip(&m, (s32)(nc / 2)) && brawl_stage_eval(&m, 10.0F), "%s: clip %u plays", loads[k], (unsigned)(nc / 2));
            printf("  loaded %-90s %u parts, %u clips, %.0f ms\n", loads[k], (unsigned)m.rm.np, (unsigned)nc, (double)m.load_ms);
            brawl_stage_model_free(&m);
        }
    }
    brawl_assets_free(&c);
    printf("%s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
