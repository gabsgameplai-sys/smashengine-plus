// brawl_infotag.c — see brawl_infotag.h.
#include "brawl_infotag.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "brawl_mdl0.h"
#include "sm_hit.h"

#define INFO_ARCHIVE "info2/info_en.pac"
#define INFO_HUD 30
#define TAG_MODEL "InfPlynm_TopN"
#define TAG_ANIM "InfPlynm_TopN__0"
#define MAX_PIECES 16

static f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }

// Bilinear, clamped, of a straight-alpha RGBA texture at (s, t) in [0, 1].
static void sample(const RmTexture *tx, f32 s, f32 t, f32 out[4])
{
    const f32 x = clamp01(s) * (f32)tx->w - 0.5F, y = clamp01(t) * (f32)tx->h - 0.5F;
    const s32 x0 = (s32)floorf(x), y0 = (s32)floorf(y);
    const f32 fx = x - (f32)x0, fy = y - (f32)y0;
    for (int c = 0; c < 4; c++) out[c] = 0.0F;
    for (int k = 0; k < 4; k++) {
        s32 xi = x0 + (k & 1), yi = y0 + (k >> 1);
        xi = xi < 0 ? 0 : xi >= (s32)tx->w ? (s32)tx->w - 1 : xi;
        yi = yi < 0 ? 0 : yi >= (s32)tx->h ? (s32)tx->h - 1 : yi;
        const f32 wk = ((k & 1) ? fx : 1.0F - fx) * ((k >> 1) ? fy : 1.0F - fy);
        const u8 *p = tx->rgba + 4 * ((size_t)yi * tx->w + (size_t)xi);
        for (int c = 0; c < 4; c++) out[c] += wk * (f32)p[c] / 255.0F;
    }
}

// One drawn piece: its triangles (rm vertices first .. first + count, placed in pos[]), its texture and its two colours.
typedef struct TagPiece { const RmTexture *tex; f32 fill[4], dark[3]; u32 first, count; } TagPiece;

static void raster(const TagPiece *p, const RmModel *rm, const Vec3 *pos, const f32 lo[2], const f32 hi[2], f32 px, f32 *acc, u32 w, u32 h)
{
    for (u32 v = p->first; v + 2 < p->first + p->count; v += 3) {
        f32 tx[3], ty[3];
        for (int k = 0; k < 3; k++) tx[k] = (pos[v + k].x - lo[0]) * px + 1.0F, ty[k] = (hi[1] - pos[v + k].y) * px + 1.0F;
        const f32 area = (tx[1] - tx[0]) * (ty[2] - ty[0]) - (tx[2] - tx[0]) * (ty[1] - ty[0]);
        if (fabsf(area) < 1e-6F) continue;
        s32 x0 = (s32)floorf(fminf(tx[0], fminf(tx[1], tx[2]))), x1 = (s32)ceilf(fmaxf(tx[0], fmaxf(tx[1], tx[2])));
        s32 y0 = (s32)floorf(fminf(ty[0], fminf(ty[1], ty[2]))), y1 = (s32)ceilf(fmaxf(ty[0], fmaxf(ty[1], ty[2])));
        x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
        x1 = x1 > (s32)w ? (s32)w : x1, y1 = y1 > (s32)h ? (s32)h : y1;
        const RmVertex *a = &rm->v[v], *b = &rm->v[v + 1], *c = &rm->v[v + 2];
        for (s32 yy = y0; yy < y1; yy++)
            for (s32 xx = x0; xx < x1; xx++) {
                const f32 cx = (f32)xx + 0.5F, cy = (f32)yy + 0.5F;
                const f32 b1 = ((cx - tx[0]) * (ty[2] - ty[0]) - (tx[2] - tx[0]) * (cy - ty[0])) / area;
                const f32 b2 = ((tx[1] - tx[0]) * (cy - ty[0]) - (cx - tx[0]) * (ty[1] - ty[0])) / area;
                const f32 b0 = 1.0F - b1 - b2;
                if (b0 < -1e-4F || b1 < -1e-4F || b2 < -1e-4F) continue;
                f32 t[4];
                sample(p->tex, b0 * a->uv0[0] + b1 * b->uv0[0] + b2 * c->uv0[0], b0 * a->uv0[1] + b1 * b->uv0[1] + b2 * c->uv0[1], t);
                const f32 al = t[3] * p->fill[3];
                f32 *o = &acc[4 * ((size_t)yy * w + (size_t)xx)];
                const f32 oa = o[3], na = al + oa * (1.0F - al);
                for (int k = 0; k < 3; k++) {
                    const f32 col = p->dark[k] + (p->fill[k] - p->dark[k]) * t[0];   // (IA4: the intensity in r g b)
                    o[k] = na > 0.0F ? (col * al + o[k] * oa * (1.0F - al)) / na : 0.0F;
                }
                o[3] = na;
            }
    }
}

bool brawl_info_tag_image(s32 frame, f32 px, RmImage *out, f32 *ox, f32 *oy)
{
    memset(out, 0, sizeof *out);
    const BrawlFs *fs = brawl_fs();
    u32 size = 0;
    u8 *file = fs ? brawl_fs_read(fs, INFO_ARCHIVE, &size) : NULL;
    BrawlArc arc;
    if (!file || !brawl_arc_parse(file, size, &arc)) {
        free(file);
        return false;
    }
    bool ok = false;
    u8 *own = NULL;
    u32 bsz = 0, ms = 0, ps = 0, cs = 0, vs = 0;
    const int ib = brawl_arc_find(&arc, 1, INFO_HUD);
    const u8 *bb = ib >= 0 ? brawl_arc_child_bytes(&arc, (u32)ib, &bsz, &own) : NULL;
    BrawlBres br;
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    const u8 *mdl = bb && tl && brawl_bres_open(&br, bb, bsz) ? brawl_bres_find(&br, "3DModels(NW4R)", TAG_MODEL, &ms) : NULL;
    BrawlMdl md;
    RmModel rm;
    char err[128];
    memset(&md, 0, sizeof md);
    rm_init(&rm);
    if (mdl && brawl_mdl_open(&md, &br, mdl, ms, err, sizeof err)) {
        brawl_texlib_add(tl, &br);
        md.pat0 = brawl_bres_find(&br, "AnmTexPat(NW4R)", TAG_ANIM, &ps), md.pat_size = ps;
        md.clr0 = brawl_bres_find(&br, "AnmClr(NW4R)", TAG_ANIM, &cs), md.clr_size = cs;
        md.split_frames = true;
        md.pat_frame = md.clr_frame = md.srt_frame = (f32)frame;
        const u8 *vis = brawl_bres_find(&br, "AnmVis(NW4R)", TAG_ANIM, &vs);
        if (brawl_mdl_import(&md, &rm, tl)) {
            brawl_mdl_import_pat0_textures(&md, &rm, tl);
            // the rest pose (the CHR0's frame 0 is the rest: allw at 0.76, plyE at 0.85) and the label mode's visibility (VIS0 0)
            RmMtx34 *world = calloc(md.nbones ? md.nbones : 1, sizeof *world);
            Mat43 *pal = calloc(md.skin.nslots ? md.skin.nslots : 1, sizeof *pal);
            u8 *shown = calloc(md.nbones ? md.nbones : 1, 1);
            Vec3 *pos = calloc(rm.nv ? rm.nv : 1, sizeof *pos);
            if (world && pal && shown && pos) {
                brawl_mdl_rest_world(&md, world);
                brawl_mdl_palette(&md, world, pal);
                for (u32 k = 0; k < md.nbones; k++) shown[k] = (md.bone[k].flags & 0x100u) != 0;
                if (vis) brawl_mdl_vis0_apply(&br, vis, vs, &md, 0.0F, shown);
                TagPiece pc[MAX_PIECES];
                u32 np = 0;
                f32 lo[2] = { 1e9F, 1e9F }, hi[2] = { -1e9F, -1e9F };
                for (u32 i = 0; i < md.ndraws && np < MAX_PIECES; i++) {
                    const BrawlMdlDraw *d = &md.draw[i];
                    if (d->part < 0 || d->vis >= md.nbones || !shown[d->vis]) continue;
                    const RmPart *pt = &rm.p[d->part];
                    const RmDraw *geo = &rm.d[pt->first_draw];
                    RmDraw rd;
                    if (!brawl_mdl_material_at(&md, &rm, tl, i, (f32)frame, &rd)) rd = *geo;
                    if (rd.tex[0] < 0 || (u32)rd.tex[0] >= rm.nt || rd.nstages < 2) continue;
                    const RmTexture *tx = &rm.t[rd.tex[0]];
                    if (tx->w <= 4 && tx->h <= 4) continue;   // (the PAT0's blank, InfPlycrsNm.0: this frame shows nothing there)
                    TagPiece *p = &pc[np++];
                    p->tex = tx, p->first = geo->first, p->count = geo->count;
                    // stage 0: its konst (the CLR0's colour) times white; stage 1: mix(its konst (the dark rim), stage 0, the
                    // texture), alpha the texture's times stage 0's
                    for (int c = 0; c < 4; c++) p->fill[c] = (f32)rd.stage[0].k[c] / 255.0F;
                    for (int c = 0; c < 3; c++) p->dark[c] = (f32)rd.stage[1].k[c] / 255.0F;
                    for (u32 v = geo->first; v < geo->first + geo->count; v++) {
                        const RmVertex *rv = &rm.v[v];
                        const Vec3 b = { rv->pos[0], rv->pos[1], rv->pos[2] };
                        pos[v] = rv->bone < md.skin.nslots ? mat43_apply(&pal[rv->bone], b) : b;
                        lo[0] = fminf(lo[0], pos[v].x), lo[1] = fminf(lo[1], pos[v].y);
                        hi[0] = fmaxf(hi[0], pos[v].x), hi[1] = fmaxf(hi[1], pos[v].y);
                    }
                }
                const u32 w = np ? (u32)ceilf((hi[0] - lo[0]) * px) + 2u : 0u, h = np ? (u32)ceilf((hi[1] - lo[1]) * px) + 2u : 0u;
                f32 *acc = w && h && w < 2048 && h < 2048 ? calloc((size_t)w * h * 4, sizeof *acc) : NULL;
                for (u32 q = 0; acc && q < np; q++) raster(&pc[q], &rm, pos, lo, hi, px, acc, w, h);
                if (acc && (out->rgba = malloc((size_t)w * h * 4))) {
                    out->w = (u16)w, out->h = (u16)h;
                    for (size_t i = 0; i < (size_t)w * h * 4; i++) out->rgba[i] = (u8)(clamp01(acc[i]) * 255.0F + 0.5F);
                    *ox = -lo[0] * px + 1.0F, *oy = hi[1] * px + 1.0F;
                    ok = true;
                }
                free(acc);
            }
            free(world), free(pal), free(shown), free(pos);
        }
        brawl_mdl_close(&md);
    }
    rm_free(&rm);
    free(tl);
    free(own);
    brawl_arc_free(&arc);
    free(file);
    return ok;
}

// The menus' fighter id (brawl_menu_id) -> its series (the PAT0 frame of InfMark is 1 + it): the game's own table
// (muMenu's 16-byte rows at 0x804556D8: menu id at +0, series at +4; claim brawl.hud.series).
static const u8 kSeries[][2] = {
    { 0, 0 },   { 1, 1 },   { 2, 2 },   { 3, 3 },   { 4, 4 },   { 5, 5 },   { 6, 6 },   { 7, 7 },   { 8, 0 },   { 9, 8 },
    { 10, 9 },  { 11, 0 },  { 12, 0 },  { 13, 2 },  { 14, 2 },  { 15, 10 }, { 16, 14 }, { 17, 17 }, { 18, 6 },  { 19, 2 },
    { 37, 11 }, { 21, 5 },  { 22, 12 }, { 23, 3 },  { 24, 13 }, { 25, 9 },  { 26, 1 },  { 27, 7 },  { 28, 7 },  { 29, 7 },
    { 30, 7 },  { 31, 5 },  { 32, 7 },  { 33, 14 }, { 34, 15 }, { 36, 7 },  { 39, 0 },  { 40, 2 },  { 41, 2 },  { 43, 6 },
    { 45, 16 }, { 46, 18 },
};

s32 brawl_menu_series(s32 menu_id)
{
    for (size_t i = 0; i < sizeof kSeries / sizeof kSeries[0]; i++)
        if (kSeries[i][0] == menu_id) return kSeries[i][1];
    return -1;
}

#define MARK_MODEL "InfMark_TopN"
#define MARK_ANIM "InfMark_TopN__0"

bool brawl_info_mark_image(s32 series, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (series < 0) return false;
    const BrawlFs *fs = brawl_fs();
    u32 size = 0;
    u8 *file = fs ? brawl_fs_read(fs, INFO_ARCHIVE, &size) : NULL;
    BrawlArc arc;
    if (!file || !brawl_arc_parse(file, size, &arc)) {
        free(file);
        return false;
    }
    bool ok = false;
    u8 *own = NULL;
    u32 bsz = 0, ms = 0, ps = 0;
    const int ib = brawl_arc_find(&arc, 1, INFO_HUD);
    const u8 *bb = ib >= 0 ? brawl_arc_child_bytes(&arc, (u32)ib, &bsz, &own) : NULL;
    BrawlBres br;
    BrawlTexLib *tl = calloc(1, sizeof *tl);
    const u8 *mdl = bb && tl && brawl_bres_open(&br, bb, bsz) ? brawl_bres_find(&br, "3DModels(NW4R)", MARK_MODEL, &ms) : NULL;
    BrawlMdl md;
    char err[128];
    memset(&md, 0, sizeof md);
    if (mdl && brawl_mdl_open(&md, &br, mdl, ms, err, sizeof err)) {
        brawl_texlib_add(tl, &br);
        md.pat0 = brawl_bres_find(&br, "AnmTexPat(NW4R)", MARK_ANIM, &ps), md.pat_size = ps;
        // the symbol: the texture the PAT0 swaps into the first animated material's first map at frame 1 + series (IfPlayer's)
        for (u32 d = 0; d < md.ndraws && !ok; d++) {
            const char *tex = NULL, *plt = NULL;
            if (brawl_mdl_pat0_texture(&md, brawl_mdl_material_name(&md, md.draw[d].mat), 0, 1.0F + (f32)series, &tex, &plt))
                ok = brawl_texlib_image(tl, tex, plt, out);
        }
        brawl_mdl_close(&md);
    }
    free(tl);
    free(own);
    brawl_arc_free(&arc);
    free(file);
    return ok;
}
