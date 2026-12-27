// brawl_raster.c — see brawl_raster.h. Tools only (render side: libm allowed).
#include "brawl_raster.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sm_hit.h"

// A small CPU rasterizer for looking at models without a GL context: the demo pose's palette, the visible
// parts, each draw's first texture map (through its texgen matrix and wrap) times the vertex colour and a
// fixed light, alpha test and blend, a depth buffer, framed on the posed model's extent. Not the game's
// look (the frontend's mesh pass is), just enough to see a costume is right.

void brawl_canvas_init(BrawlCanvas *c, u32 w, u32 h, const u8 bg[3])
{
    c->w = w, c->h = h;
    c->rgba = malloc((size_t)w * h * 4);
    c->z = malloc(sizeof *c->z * w * h);
    for (u32 i = 0; i < w * h; i++) {
        c->rgba[i * 4 + 0] = bg[0], c->rgba[i * 4 + 1] = bg[1], c->rgba[i * 4 + 2] = bg[2], c->rgba[i * 4 + 3] = 255;
        c->z[i] = -1e30F;
    }
}

void brawl_canvas_free(BrawlCanvas *c)
{
    free(c->rgba);
    free(c->z);
}

static f32 wrapc(f32 t, u8 mode)
{
    if (mode == RM_WRAP_CLAMP) return t < 0 ? 0 : t > 1 ? 1 : t;
    f32 f = t - floorf(t);
    if (mode == RM_WRAP_MIRROR && ((long)floorf(t) & 1)) f = 1.0F - f;
    return f;
}

static int cmp_f32(const void *a, const void *b)
{
    f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return x < y ? -1 : x > y;
}

typedef struct PV { f32 x, y, z, u, v, nx, ny, nz; f32 c[4]; } PV;

static void raster_tri(BrawlCanvas *cv, const s32 clip[4], const RmModel *rm, const RmDraw *d, const PV *a, const PV *b, const PV *c,
                       s32 map)
{
    f32 minx = fminf(a->x, fminf(b->x, c->x)), maxx = fmaxf(a->x, fmaxf(b->x, c->x));
    f32 miny = fminf(a->y, fminf(b->y, c->y)), maxy = fmaxf(a->y, fmaxf(b->y, c->y));
    s32 x0 = (s32)floorf(minx), x1 = (s32)ceilf(maxx), y0 = (s32)floorf(miny), y1 = (s32)ceilf(maxy);
    if (x0 < clip[0]) x0 = clip[0];
    if (y0 < clip[1]) y0 = clip[1];
    if (x1 > clip[2]) x1 = clip[2];
    if (y1 > clip[3]) y1 = clip[3];
    f32 area = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
    if (fabsf(area) < 1e-8F) return;
    const RmTexture *tx = map >= 0 && d->tex[map] >= 0 && (u32)d->tex[map] < rm->nt ? &rm->t[d->tex[map]] : NULL;
    const f32 *tm = map >= 0 ? d->texmtx[map] : NULL;
    static const f32 L[3] = { 0.35F, 0.55F, 0.76F };
    bool vtx = d->chan == RM_CHAN_VTX || d->chan == RM_CHAN_LIT_VTX;
    u8 k[4] = { 255, 255, 255, 255 };
    if (!tx && d->nstages) memcpy(k, d->stage[0].k, 4);
    for (s32 y = y0; y <= y1; y++)
        for (s32 x = x0; x <= x1; x++) {
            f32 px = (f32)x + 0.5F, py = (f32)y + 0.5F;
            f32 w0 = ((b->x - px) * (c->y - py) - (b->y - py) * (c->x - px)) / area;
            f32 w1 = ((c->x - px) * (a->y - py) - (c->y - py) * (a->x - px)) / area;
            f32 w2 = 1.0F - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            f32 z = w0 * a->z + w1 * b->z + w2 * c->z;
            size_t i = (size_t)y * cv->w + (size_t)x;
            if (z <= cv->z[i]) continue;
            f32 col[4] = { k[0] / 255.0F, k[1] / 255.0F, k[2] / 255.0F, k[3] / 255.0F };
            if (tx) {
                f32 u = w0 * a->u + w1 * b->u + w2 * c->u, v = w0 * a->v + w1 * b->v + w2 * c->v;
                f32 s = tm[0] * u + tm[1] * v + tm[2], t = tm[3] * u + tm[4] * v + tm[5];
                s = wrapc(s, d->wrap[map][0]), t = wrapc(t, d->wrap[map][1]);
                u32 tx_ = (u32)(s * (f32)(tx->w - 1) + 0.5F), ty_ = (u32)(t * (f32)(tx->h - 1) + 0.5F);
                const u8 *p = tx->rgba + ((size_t)ty_ * tx->w + tx_) * 4;
                for (int q = 0; q < 4; q++) col[q] = p[q] / 255.0F;
            }
            if (vtx)
                for (int q = 0; q < 4; q++) col[q] *= w0 * a->c[q] + w1 * b->c[q] + w2 * c->c[q];
            if ((d->flags & RM_ALPHA_TEST) && col[3] < fmaxf(d->alpha_ref, 0.05F)) continue;
            f32 nx = w0 * a->nx + w1 * b->nx + w2 * c->nx, ny = w0 * a->ny + w1 * b->ny + w2 * c->ny,
                nz = w0 * a->nz + w1 * b->nz + w2 * c->nz;
            f32 nl = sqrtf(nx * nx + ny * ny + nz * nz);
            f32 lit = nl > 1e-6F ? fabsf(nx * L[0] + ny * L[1] + nz * L[2]) / nl : 1.0F;
            lit = 0.4F + 0.6F * lit;
            f32 al = (d->flags & RM_BLEND) ? col[3] : 1.0F;
            if (al <= 0.02F) continue;
            u8 *o = cv->rgba + i * 4;
            for (int q = 0; q < 3; q++) {
                f32 v = col[q] * lit;
                v = v > 1 ? 1 : v;
                o[q] = (u8)(o[q] * (1.0F - al) + v * 255.0F * al);
            }
            if (!(d->flags & RM_BLEND)) cv->z[i] = z;
        }
}

bool brawl_raster_posed(BrawlCanvas *cv, u32 ox, u32 oy, u32 w, u32 h, const BrawlFighterModel *m, const RmMtx34 *world,
                        s32 sub, const char *anim, f32 frame)
{
    u32 ns = m->mdl.skin.nslots;
    Mat43 *pal = malloc(sizeof *pal * (ns ? ns : 1));
    u32 *parts = malloc(sizeof *parts * (m->mdl.ndraws ? m->mdl.ndraws : 1));
    brawl_model_palette(m, world, pal);
    u32 np = brawl_model_parts(m, sub, anim, frame, parts);
    const RmModel *rm = &m->rm;
    // posed vertices of the visible parts
    PV *pv = malloc(sizeof *pv * (rm->nv ? rm->nv : 1));
    u8 *use = calloc(rm->nv ? rm->nv : 1, 1);
    f32 *xs = malloc(sizeof *xs * (rm->nv ? rm->nv : 1)), *ys = malloc(sizeof *ys * (rm->nv ? rm->nv : 1));
    u32 nxy = 0;
    for (u32 pi = 0; pi < np; pi++) {
        const RmPart *pt = &rm->p[parts[pi]];
        for (u32 di = pt->first_draw; di < pt->first_draw + pt->ndraws; di++) {
            const RmDraw *d = &rm->d[di];
            for (u32 v = d->first; v < d->first + d->count; v++) {
                const RmVertex *rv = &rm->v[v];
                const Mat43 *M = rv->bone < ns ? &pal[rv->bone] : NULL;
                Vec3 p = { rv->pos[0], rv->pos[1], rv->pos[2] };
                if (M) p = mat43_apply(M, p);
                PV *o = &pv[v];
                o->x = p.x, o->y = p.y, o->z = p.z;
                f32 n[3] = { rv->nrm[0] / 127.0F, rv->nrm[1] / 127.0F, rv->nrm[2] / 127.0F };
                if (M) {
                    o->nx = M->m[0][0] * n[0] + M->m[1][0] * n[1] + M->m[2][0] * n[2];
                    o->ny = M->m[0][1] * n[0] + M->m[1][1] * n[1] + M->m[2][1] * n[2];
                    o->nz = M->m[0][2] * n[0] + M->m[1][2] * n[1] + M->m[2][2] * n[2];
                } else {
                    o->nx = n[0], o->ny = n[1], o->nz = n[2];
                }
                for (int q = 0; q < 4; q++) o->c[q] = rv->color[q] / 255.0F;
                u8 mp = 0;
                for (u32 s = 0; s < d->nstages; s++)
                    if (d->stage[s].map >= 0) {
                        mp = (u8)d->stage[s].map;
                        break;
                    }
                const f32 *su = rm_vertex_uv(rv, d->texgen[mp]);
                if (!su) su = rv->uv0;
                o->u = su[0], o->v = su[1];
                if (!use[v]) {
                    use[v] = 1;
                    if (isfinite(p.x) && isfinite(p.y)) xs[nxy] = p.x, ys[nxy++] = p.y;
                }
            }
        }
    }
    // Framed on the middle 99% of the vertices: models park hidden pieces far away (Baphomet's puppets
    // 1000 units up), and a few strays shouldn't shrink the picture to a dot.
    bool any = nxy > 0;
    f32 mn[2] = { 0, 0 }, mx[2] = { 0, 0 };
    if (any) {
        qsort(xs, nxy, sizeof *xs, cmp_f32);
        qsort(ys, nxy, sizeof *ys, cmp_f32);
        u32 lo = nxy / 200, hi = nxy - 1 - nxy / 200;
        mn[0] = xs[lo], mx[0] = xs[hi], mn[1] = ys[lo], mx[1] = ys[hi];
    }
    free(xs);
    free(ys);
    if (any) {
        f32 sx = (f32)(w - 8) / fmaxf(mx[0] - mn[0], 1e-3F), sy = (f32)(h - 8) / fmaxf(mx[1] - mn[1], 1e-3F);
        f32 s = fminf(sx, sy), cx = (mn[0] + mx[0]) * 0.5F, cy = (mn[1] + mx[1]) * 0.5F;
        for (u32 v = 0; v < rm->nv; v++)
            if (use[v]) {
                pv[v].x = (f32)ox + (f32)w * 0.5F + (pv[v].x - cx) * s;
                pv[v].y = (f32)oy + (f32)h * 0.5F - (pv[v].y - cy) * s;
            }
        s32 clip[4] = { (s32)ox, (s32)oy, (s32)(ox + w) - 1, (s32)(oy + h) - 1 };
        if (clip[2] >= (s32)cv->w) clip[2] = (s32)cv->w - 1;
        if (clip[3] >= (s32)cv->h) clip[3] = (s32)cv->h - 1;
        for (int pass = 0; pass < 2; pass++)
            for (u32 pi = 0; pi < np; pi++) {
                const RmPart *pt = &rm->p[parts[pi]];
                for (u32 di = pt->first_draw; di < pt->first_draw + pt->ndraws; di++) {
                    const RmDraw *d = &rm->d[di];
                    if (((d->flags & RM_BLEND) != 0) != (pass == 1)) continue;
                    s32 map = -1;
                    for (u32 s2 = 0; s2 < d->nstages && map < 0; s2++) map = d->stage[s2].map;
                    for (u32 v = d->first; v + 2 < d->first + d->count; v += 3)
                        raster_tri(cv, clip, rm, d, &pv[v], &pv[v + 1], &pv[v + 2], map);
                }
            }
    }
    free(use);
    free(pv);
    free(parts);
    free(pal);
    return any;
}

