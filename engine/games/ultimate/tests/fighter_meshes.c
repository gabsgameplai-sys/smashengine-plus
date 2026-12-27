// ultimate_fighter_meshes — fighters' body meshes that must be drawn at rest (the user's data.arc; SKIPs (77) without it).
//
// A mesh object listed twice under one name, once with a "metal_" material, is two parts of one mesh with different
// geometry (claim ult.model.metal-twin, refuted): Sonic's sonic_M is his body (def_sonic_001) and his arms and shoes
// (metal_sonic_001). A rule that hid the metal_ one as "the Metal Box's look" left Sonic without arms and legs
// (PB-U-BUG-LOOK, 2026-11-29). Every such pair of the fighters below must be drawn in the wait motion's first frame.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_cache.h"
#include "sm_imagepath.h"
#include "ult_game.h"
#include "ult_model.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

int main(int argc, char **argv)
{
    const char *arc = SM_IMAGE_ULT();
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else sm_cache_arg(argc, argv, &i);
    }
    char err[256];
    if (ult_open(arc, sm_cache_default_dir(0, "ultimate/arc"), sm_cache_default_dir(1, "ultimate/labels"), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    // (fighter, the metal_ part's mesh name: the ones the user would miss)
    static const struct { const char *fighter, *mesh; } kMust[] = {
        { "sonic", "sonic_M_VIS_O_OBJShape" },                 // arms and shoes
        { "packun", "BODY_VIS_O_OBJShape" },
        { "metaknight", "body_VIS_O_OBJShape" },
        { "samusd", "samusd_body_VIS_O_OBJShape" },
        { "daisy", "body_highShape" },
        { "kirby/hammer", "HammerShape" },                     // the hammer's metal ends
    };
    for (size_t f = 0; f < sizeof kMust / sizeof kMust[0]; f++) {
        UltFighterModel fm;
        memset(&fm, 0, sizeof fm);
        if (!ult_fighter_model_load(&fm, kMust[f].fighter, 0, err, sizeof err)) {
            CHECK(0, "%s: %s", kMust[f].fighter, err);
            continue;
        }
        u32 *parts = malloc(sizeof(u32) * (fm.m.nmesh ? fm.m.nmesh : 1));
        const u32 np = ult_fighter_model_parts(&fm, fm.wait_motion, 0.0F, 0.0F, parts);
        u32 metal = 0, other = 0;
        for (u32 i = 0; i < fm.m.nmesh; i++) {
            const UltModelMesh *me = &fm.m.mesh[i];
            if (strcmp(me->name, kMust[f].mesh)) continue;
            bool drawn = false;
            for (u32 k = 0; k < np; k++) drawn |= me->part >= 0 && parts[k] == (u32)me->part;
            CHECK(drawn, "%s: %s (%s) is not drawn at rest", kMust[f].fighter, me->name, me->mat);
            if (!strncmp(me->mat, "metal_", 6)) metal++;
            else other++;
        }
        CHECK(metal >= 1 && other >= 1, "%s: %s: %u metal_ / %u other parts (the pair this test is about)", kMust[f].fighter, kMust[f].mesh,
              (unsigned)metal, (unsigned)other);
        printf("%s: %s, %u + %u parts drawn\n", kMust[f].fighter, kMust[f].mesh, (unsigned)other, (unsigned)metal);
        free(parts);
        ult_fighter_model_free(&fm);
    }
    // Mr. Game & Watch's layers have no albedo map, only an emission map: drawn unlit (claim ult.shader.fighter-emission-only; the game's frame is
    // flat black with a grey rim, lit they were a shiny white-grey: PB-U-BUG-LOOK). Mario's body (an albedo map) stays lit.
    static const struct { const char *fighter, *mesh; bool lit; } kLit[] = {
        { "gamewatch", "GW_VIS_O_OBJ_O_NOSORT_AS_OPAQUEShape", false },
        { "mario", "Mario_FaceNMClose_VIS_O_OBJShape", true },
    };
    for (size_t f = 0; f < sizeof kLit / sizeof kLit[0]; f++) {
        UltFighterModel fm;
        memset(&fm, 0, sizeof fm);
        if (!ult_fighter_model_load(&fm, kLit[f].fighter, 0, err, sizeof err)) {
            CHECK(0, "%s: %s", kLit[f].fighter, err);
            continue;
        }
        u32 nd = 0, lit = 0;
        for (u32 i = 0; i < fm.m.nmesh; i++) {
            const UltModelMesh *me = &fm.m.mesh[i];
            if (strcmp(me->name, kLit[f].mesh) || me->part < 0) continue;
            const RmPart *p = &fm.m.rm.p[me->part];
            for (u32 k = 0; k < p->ndraws; k++, nd++) lit += (fm.m.rm.d[p->first_draw + k].flags & RM_PIXEL) != 0;
        }
        CHECK(nd > 0, "%s: no draws of %s", kLit[f].fighter, kLit[f].mesh);
        CHECK(kLit[f].lit ? lit == nd : lit == 0, "%s: %s: %u of %u draws lit, want %s", kLit[f].fighter, kLit[f].mesh, (unsigned)lit, (unsigned)nd,
              kLit[f].lit ? "all" : "none");
        printf("%s: %s, %u of %u draws lit\n", kLit[f].fighter, kLit[f].mesh, (unsigned)lit, (unsigned)nd);
        ult_fighter_model_free(&fm);
    }
    if (fails) printf("%d failure(s)\n", fails);
    else printf("ok\n");
    return fails ? 1 : 0;
}
