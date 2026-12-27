// melee_points — GX point primitives (display-list opcode 0xB8) in Melee's models. --scan lists every catalogued model
// that has points or lines. Default: Fountain of Dreams' star field decodes (count, positions in range), draws (the
// software frame is covered where the stars are), and the stage model carries it. SKIPs (77) without the disc.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_assets.h"
#include "melee_game.h"
#include "melee_hsd.h"
#include "melee_model.h"
#include "melee_stage.h"
#include "rm_soft.h"
#include "sm_cache.h"
#include "sm_hit.h"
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

static void scan(const MeleeAssetCat *c)
{
    char err[256];
    for (u32 i = 0; i < c->n; i++) {
        MeleeItemModel m;
        u32 first, count;
        if (!melee_asset_model_load(&c->e[i], &m, &first, &count, err, sizeof err)) continue;
        if (m.st.point_prims || m.st.line_prims) {
            u32 pv = 0;
            for (u32 k = 0; k < m.rm.nd; k++)
                if (m.rm.d[k].flags & RM_POINT) {
                    const RmDraw *d = &m.rm.d[k];
                    pv += d->count / 6;
                    for (u32 q = 0; q < d->nstages; q++)
                        printf("      s%u map %d c[%u %u %u %u] a[%u %u %u %u] k %02x%02x%02x%02x\n", q, d->stage[q].map, d->stage[q].cin[0], d->stage[q].cin[1], d->stage[q].cin[2],
                               d->stage[q].cin[3], d->stage[q].ain[0], d->stage[q].ain[1], d->stage[q].ain[2], d->stage[q].ain[3], d->stage[q].k[0], d->stage[q].k[1], d->stage[q].k[2], d->stage[q].k[3]);
                    {
                        u32 seen[16], ns = 0;
                        for (u32 q = 0; q < d->count && ns < 16; q += 6) {
                            u32 col = *(const u32 *)m.rm.v[d->first + q].color;
                            bool f = false;
                            for (u32 t = 0; t < ns; t++) f |= seen[t] == col;
                            if (!f) seen[ns++] = col;
                        }
                        printf("      distinct vertex colours (up to 16): %u:", ns);
                        for (u32 t = 0; t < ns && t < 6; t++) printf(" %08x", seen[t]);
                        printf("\n");
                    }
                    printf("      tex %d,%d amb %02x%02x%02x%02x\n", d->tex[0], d->tex[1], d->amb[0], d->amb[1], d->amb[2], d->amb[3]);
                    printf("   point draw %u: fl %05x chan %u bl %u/%u nst %u a-ref %.2f col0 %02x%02x%02x%02x\n", k, d->flags, d->chan, d->blend_src, d->blend_dst,
                           d->nstages, (double)d->alpha_ref, m.rm.v[d->first].color[0], m.rm.v[d->first].color[1], m.rm.v[d->first].color[2], m.rm.v[d->first].color[3]);
                }
            printf("%-28s %-8s points %u (%u drawn) lines %u  %s | %s\n", c->e[i].node, c->e[i].file, m.st.point_prims, pv, m.st.line_prims,
                   c->e[i].group, c->e[i].name);
        }
        melee_item_model_free(&m);
    }
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    bool do_scan = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--scan")) do_scan = true;
        else sm_cache_arg(argc, argv, &i);
    }
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    MeleeAssetCat c;
    if (!melee_assets_index(&c, NULL, false, err, sizeof err)) {
        printf("FAIL: index: %s\n", err);
        return 1;
    }
    if (do_scan) {
        scan(&c);
        melee_assets_free(&c);
        return 0;
    }

    // Fountain of Dreams' star field (GrIz.dat): GX points at the game's size 18 (grIzumi_801CCB90)
    s32 si = melee_assets_find(&c, "GrIz.dat#joint/GrdIzumiStar_TopN_joint");
    CHECK(si >= 0, "the star field is catalogued");
    if (si >= 0) {
        MeleeItemModel m;
        u32 first, count;
        bool ok = melee_asset_model_load(&c.e[si], &m, &first, &count, err, sizeof err);
        CHECK(ok, "star field loads: %s", ok ? "" : err);
        if (ok) {
            u32 npts = 0, bad = 0;
            f32 lo[3] = { 1e30F, 1e30F, 1e30F }, hi[3] = { -1e30F, -1e30F, -1e30F };
            for (u32 k = 0; k < m.rm.nd; k++) {
                const RmDraw *d = &m.rm.d[k];
                if (!(d->flags & RM_POINT)) continue;
                CHECK(!(d->flags & (RM_CULL_BACK | RM_CULL_FRONT)), "a point draw is never culled");
                for (u32 q = 0; q + 5 < d->count; q += 6) {
                    const RmVertex *v = &m.rm.v[d->first + q];
                    npts++;
                    for (int i = 0; i < 6; i++) {
                        const RmVertex *x = &v[i];
                        if (x->uv3[0] != 1.5F || fabsf(x->uv2[0]) != 1.0F || fabsf(x->uv2[1]) != 1.0F || x->pos[0] != v->pos[0] || x->pos[1] != v->pos[1])
                            bad++;
                    }
                    for (int i = 0; i < 3; i++) {
                        if (v->pos[i] < lo[i]) lo[i] = v->pos[i];
                        if (v->pos[i] > hi[i]) hi[i] = v->pos[i];
                    }
                }
            }
            printf("star field: %u points, x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f\n", (unsigned)npts, (double)lo[0], (double)hi[0], (double)lo[1],
                   (double)hi[1], (double)lo[2], (double)hi[2]);
            CHECK(m.st.point_prims > 0 && npts >= 10000 && npts <= 40000, "star count %u", (unsigned)npts);
            CHECK(!bad, "%u point vertices have the wrong corner / size / position", (unsigned)bad);
            for (int i = 0; i < 3; i++)
                CHECK(lo[i] > -2.0e5F && hi[i] < 2.0e5F && lo[i] <= hi[i], "star positions in range (axis %d: %g..%g)", i, (double)lo[i], (double)hi[i]);
            // draw: the software frame is covered where the stars are
            Mat43 *pal = calloc(m.hsd.skin.nslots ? m.hsd.skin.nslots : 1, sizeof *pal);
            u32 *parts = calloc(m.nparts ? m.nparts : 1, sizeof *parts);
            u32 np = melee_item_model_pose(&m, -1, 0.0F, -1.0F, NULL, pal, parts);
            enum { W = 320, H = 240 };
            static u8 img[W * H * 4];
            RmSoftView sv = { .w = W, .h = H, .ss = 1, .bg = { 255, 0, 255, 255 }, .margin = 0.02F };
            u32 tris = rm_soft_draw(&m.rm, parts, np, pal, m.hsd.skin.nslots, &sv, img, NULL, NULL);
            u32 lit = 0;
            for (u32 i = 0; i < W * H; i++) lit += !(img[i * 4] == 255 && img[i * 4 + 1] == 0 && img[i * 4 + 2] == 255);
            printf("star field: %u triangles, %u of %u pixels covered\n", (unsigned)tris, (unsigned)lit, (unsigned)(W * H));
            CHECK(tris >= npts * 2 * 9 / 10, "the points draw as squares (%u triangles)", (unsigned)tris);
            CHECK(lit > 500 && lit < W * H * 9 / 10, "the stars cover the frame where they are, not all of it (%u pixels)", (unsigned)lit);
            free(pal);
            free(parts);
            melee_item_model_free(&m);
        }
    }

    // the stage's model carries it too: a match draws it in the far background pass
    s32 iz = -1;
    for (s32 i = 0; i < melee_stage_count(); i++)
        if (!strcmp(melee_stage_name(i), "izumi")) iz = i;
    CHECK(iz >= 0, "Fountain of Dreams is a stage");
    if (iz >= 0) {
        MeleeStageModel sm;
        bool ok = melee_stage_model_load(&sm, iz, err, sizeof err);
        CHECK(ok, "the stage loads: %s", ok ? "" : err);
        if (ok) {
            u32 stars = 0;
            for (u32 i = 0; i < sm.ngobj; i++)
                if (sm.gobj[i].map_id == MELEE_STAR_MAP_ID) {
                    stars++;
                    CHECK(sm.gobj[i].pass == 2, "the star field draws in the far background pass");
                }
            CHECK(stars == 1, "the stage has the star field once (%u)", (unsigned)stars);
            u32 pt = 0;
            for (u32 k = 0; k < sm.rm.nd; k++) pt += (sm.rm.d[k].flags & RM_POINT) != 0;
            CHECK(pt > 0, "the stage model has point draws");
            melee_stage_model_free(&sm);
        }
    }
    melee_assets_free(&c);
    printf("melee_points: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
