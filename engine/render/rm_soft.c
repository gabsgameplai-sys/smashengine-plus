// rm_soft.c — see rm_soft.h. Render-side tool code (libm allowed, never sim code).
#include "rm_soft.h"

#include <math.h>

#include <stdlib.h>
#include <string.h>

#include "sm_hit.h"

static float clampf1(float x) { return x < -1.0F ? -1.0F : x > 1.0F ? 1.0F : x; }

// A screen vertex: position, the two texture coordinate sets, and the shade (lit or vertex colour).
typedef struct SV { f32 x, y, z, u0, v0, u1, v1, c[4]; } SV;

static void lin(const Mat43 *m, const f32 n[3], f32 out[3])
{
    const f32(*a)[3] = m->m;
    for (int k = 0; k < 3; k++) out[k] = a[0][k] * n[0] + a[1][k] * n[1] + a[2][k] * n[2];
}

static void sample(const RmTexture *t, f32 u, f32 v, const u8 wrap[2], f32 out[4])
{
    f32 c[2] = { u * (f32)t->w, v * (f32)t->h };
    s32 xy[2];
    s32 lim[2] = { t->w, t->h };
    for (int k = 0; k < 2; k++) {
        s32 i = (s32)floorf(c[k]);
        if (wrap[k] == RM_WRAP_CLAMP) i = i < 0 ? 0 : i >= lim[k] ? lim[k] - 1 : i;
        else if (wrap[k] == RM_WRAP_MIRROR) {
            s32 p = lim[k] * 2;
            i %= p;
            if (i < 0) i += p;
            if (i >= lim[k]) i = p - 1 - i;
        } else {
            i %= lim[k];
            if (i < 0) i += lim[k];
        }
        xy[k] = i;
    }
    const u8 *px = t->rgba + ((size_t)xy[1] * t->w + (size_t)xy[0]) * 4;
    for (int k = 0; k < 4; k++) out[k] = (f32)px[k] / 255.0F;
}

// --- N64: the RDP colour combiner, (A - B) * C + D per cycle (as mesh_gl.c evaluates it) ---
typedef struct CcIn { const f32 *cb, *t0, *t1, *sh; f32 prim[4], env[4], lod; } CcIn;
static f32 selc(int i, int ch, const CcIn *in)
{
    switch (i) {
    case 0: return in->cb[ch];
    case 1: return in->t0[ch];
    case 2: return in->t1[ch];
    case 3: return in->prim[ch];
    case 4: return in->sh[ch];
    case 5: return in->env[ch];
    case 6: return 1.0F;
    case 8: return in->cb[3];
    case 9: return in->t0[3];
    case 10: return in->t1[3];
    case 11: return in->prim[3];
    case 12: return in->sh[3];
    case 13: return in->env[3];
    case 15: return in->lod;
    case 16: return 0.5F;
    default: return 0.0F;
    }
}
static f32 sela(int i, const CcIn *in)
{
    switch (i) {
    case 0: return in->cb[3];
    case 1: return in->t0[3];
    case 2: return in->t1[3];
    case 3: return in->prim[3];
    case 4: return in->sh[3];
    case 5: return in->env[3];
    case 6: return 1.0F;
    case 15: return in->lod;
    default: return 0.0F;
    }
}
static void cycle(const RmCombine *cc, const CcIn *in, f32 out[4])
{
    f32 r[4];
    for (int ch = 0; ch < 3; ch++)
        r[ch] = (selc(cc->c[0], ch, in) - selc(cc->c[1], ch, in)) * selc(cc->c[2], ch, in) + selc(cc->c[3], ch, in);
    r[3] = (sela(cc->a[0], in) - sela(cc->a[1], in)) * sela(cc->a[2], in) + sela(cc->a[3], in);
    for (int k = 0; k < 4; k++) out[k] = r[k] < 0 ? 0 : r[k] > 1 ? 1 : r[k];
}

// --- GameCube/Wii: the first stage's texture times the channel colour (the stage program is not run) ---
static s32 staged_map(const RmDraw *d)
{
    for (u32 s = 0; s < d->nstages; s++)
        if (d->stage[s].map >= 0 && d->stage[s].map < RM_MAPS && d->tex[d->stage[s].map] >= 0) return d->stage[s].map;
    return -1;
}
// A colour standing in for the material when it has no texture: a stage constant it reads, else white.
static void staged_flat(const RmDraw *d, f32 out[4])
{
    out[0] = out[1] = out[2] = out[3] = 1.0F;
    for (u32 s = 0; s < d->nstages; s++)
        for (int k = 0; k < 4; k++)
            if (d->stage[s].cin[k] == RM_IN_KC) {
                for (int c = 0; c < 4; c++) out[c] = (f32)d->stage[s].k[c] / 255.0F;
                return;
            }
}

// The material's own colour at one corner of a draw, unlit (rm_soft.h rm_soft_albedo).
void rm_soft_albedo(const RmModel *m, u32 di, const RmVertex *x, f32 out[4])
{
    const RmDraw *d = &m->d[di];
    const bool staged = (d->flags & RM_STAGED) != 0;
    f32 t0[4] = { 1, 1, 1, 1 }, t1[4], sh[4];
    for (int k = 0; k < 4; k++) sh[k] = 1.0F;
    if (staged) {
        const s32 smap = staged_map(d);
        f32 flat[4];
        staged_flat(d, flat);
        const bool vcol = d->chan == RM_CHAN_VTX || d->chan == RM_CHAN_LIT_VTX;
        if (smap >= 0 && d->texgen[smap] != RM_TG_SPHERE && d->texgen[smap] != RM_TG_PROJ && d->tex[smap] < (s32)m->nt) {
            const f32 *tm = d->texmtx[smap], *su = rm_vertex_uv(x, d->texgen[smap]);
            if (!su) su = x->uv0;
            f32 u = su[0], v = su[1];
            if (tm[0] != 0 || tm[1] != 0 || tm[3] != 0 || tm[4] != 0) u = tm[0] * su[0] + tm[1] * su[1] + tm[2], v = tm[3] * su[0] + tm[4] * su[1] + tm[5];
            sample(&m->t[d->tex[smap]], u, v, d->wrap[smap], t0);
        }
        for (int k = 0; k < 4; k++) out[k] = t0[k] * (smap >= 0 ? 1.0F : flat[k]) * (vcol ? (f32)x->color[k] / 255.0F : 1.0F);
        return;
    }
    if (d->tex[0] >= 0 && d->tex[0] < (s32)m->nt) sample(&m->t[d->tex[0]], x->uv0[0], x->uv0[1], d->wrap[0], t0);
    if (d->tex[1] >= 0 && d->tex[1] < (s32)m->nt) sample(&m->t[d->tex[1]], x->uv1[0], x->uv1[1], d->wrap[1], t1);
    else memcpy(t1, t0, sizeof t1);
    if ((d->flags & RM_SHADE) && !(d->flags & RM_LIT))
        for (int k = 0; k < 4; k++) sh[k] = (f32)x->color[k] / 255.0F;
    f32 zero[4] = { 0, 0, 0, 0 };
    CcIn cin;
    for (int k = 0; k < 4; k++) cin.prim[k] = (f32)d->prim[k] / 255.0F, cin.env[k] = (f32)d->env[k] / 255.0F;
    cin.lod = d->prim_lod, cin.cb = zero, cin.t0 = t0, cin.t1 = t1, cin.sh = sh;
    cycle(&d->cc[0], &cin, out);
    if (d->flags & RM_TWO_CYCLE) {
        f32 c1[4];
        memcpy(c1, out, sizeof c1);
        cin.cb = c1;
        cycle(&d->cc[1], &cin, out);
    }
}

static const f32 kLight[3] = { -0.35F, 0.55F, 0.76F };   // from the viewer's upper left

u32 rm_soft_draw(const RmModel *m, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal, const RmSoftView *v,
                 u8 *rgba, Vec3 *lo_out, Vec3 *hi_out)
{
    u32 ss = v->ss ? (v->ss > 4 ? 4 : v->ss) : 2, W = v->w * ss, H = v->h * ss;
    f32 cy = cosf(v->yaw), sy = sinf(v->yaw);
    // the posed vertices in view space (after the yaw), and the bounds
    Vec3 lo = { 1e30F, 1e30F, 1e30F }, hi = { -1e30F, -1e30F, -1e30F };
    for (u32 pi = 0; pi < nparts; pi++) {
        if (parts[pi] >= m->np) continue;
        const RmPart *p = &m->p[parts[pi]];
        for (u32 di = p->first_draw; di < p->first_draw + p->ndraws; di++)
            for (u32 k = m->d[di].first; k < m->d[di].first + m->d[di].count; k++) {
                const RmVertex *x = &m->v[k];
                if (x->bone >= npal) continue;
                Vec3 q = mat43_apply(&pal[x->bone], (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
                Vec3 r = { cy * q.x + sy * q.z, q.y, -sy * q.x + cy * q.z };
                if (r.x < lo.x) lo.x = r.x;
                if (r.y < lo.y) lo.y = r.y;
                if (r.z < lo.z) lo.z = r.z;
                if (r.x > hi.x) hi.x = r.x;
                if (r.y > hi.y) hi.y = r.y;
                if (r.z > hi.z) hi.z = r.z;
            }
    }
    if (v->fixed) lo = v->lo, hi = v->hi;
    if (lo_out) *lo_out = lo;
    if (hi_out) *hi_out = hi;
    u8 *big = malloc((size_t)W * H * 4);
    f32 *zb = malloc(sizeof *zb * W * H);
    for (u32 i = 0; i < W * H; i++) {
        memcpy(big + 4 * i, v->bg, 4);
        zb[i] = -1e30F;
    }
    u32 tris = 0;
    if (lo.x <= hi.x) {
        f32 sw = hi.x - lo.x, sh = hi.y - lo.y, mg = v->margin > 0 ? v->margin : 0.06F;
        f32 scale = (f32)W / (sw > 1e-6F ? sw : 1.0F);
        if ((f32)H / (sh > 1e-6F ? sh : 1.0F) < scale) scale = (f32)H / (sh > 1e-6F ? sh : 1.0F);
        scale *= 1.0F - 2.0F * mg;
        f32 ox = (f32)W * 0.5F - (lo.x + hi.x) * 0.5F * scale, oy = (f32)H * 0.5F + (lo.y + hi.y) * 0.5F * scale;
        for (u32 pi = 0; pi < nparts; pi++) {
            if (parts[pi] >= m->np) continue;
            const RmPart *p = &m->p[parts[pi]];
            for (u32 di = p->first_draw; di < p->first_draw + p->ndraws; di++) {
                const RmDraw *d = &m->d[di];
                bool staged = (d->flags & RM_STAGED) != 0;
                // textures: staged, the first stage's map (a vertex UV set only); N64, tiles 0 and 1
                s32 smap = staged ? staged_map(d) : -1;
                const RmTexture *tx0 = NULL, *tx1 = NULL;
                if (staged) {
                    if (smap >= 0 && d->texgen[smap] != RM_TG_SPHERE && d->texgen[smap] != RM_TG_PROJ) tx0 = &m->t[d->tex[smap]];
                } else {
                    if (d->tex[0] >= 0 && d->tex[0] < (s32)m->nt) tx0 = &m->t[d->tex[0]];
                    if (d->tex[1] >= 0 && d->tex[1] < (s32)m->nt) tx1 = &m->t[d->tex[1]];
                }
                int stg = staged && smap >= 0 ? d->texgen[smap] : RM_TG_UV0;
                bool lights = staged ? (d->chan == RM_CHAN_LIT || d->chan == RM_CHAN_LIT_VTX) : (d->flags & RM_LIT) != 0;
                bool vcol = staged ? (d->chan == RM_CHAN_VTX || d->chan == RM_CHAN_LIT_VTX) : !(d->flags & RM_LIT);
                bool cut = (d->flags & (RM_ALPHA_TEST | RM_BLEND)) != 0;
                f32 aref = (d->flags & RM_ALPHA_TEST) && d->alpha_ref > 0 ? d->alpha_ref : 0.5F;
                f32 flat[4] = { 1, 1, 1, 1 };
                if (staged) staged_flat(d, flat);
                CcIn cin;
                for (int k = 0; k < 4; k++) cin.prim[k] = (f32)d->prim[k] / 255.0F, cin.env[k] = (f32)d->env[k] / 255.0F;
                cin.lod = d->prim_lod;
                for (u32 t = 0; t + 2 < d->count; t += 3) {
                    SV sv[3];
                    bool ok = true;
                    for (int c = 0; c < 3; c++) {
                        const RmVertex *x = &m->v[d->first + t + (u32)c];
                        if (x->bone >= npal) {
                            ok = false;
                            break;
                        }
                        const Mat43 *M = &pal[x->bone];
                        Vec3 q = mat43_apply(M, (Vec3){ x->pos[0], x->pos[1], x->pos[2] });
                        Vec3 r = { cy * q.x + sy * q.z, q.y, -sy * q.x + cy * q.z };
                        f32 n0[3], n1[3];
                        if (staged) for (int k = 0; k < 3; k++) n0[k] = (f32)x->nrm[k] / 127.0F;
                        else for (int k = 0; k < 3; k++) n0[k] = (f32)(s8)x->color[k] / 127.0F;
                        lin(M, n0, n1);
                        f32 nx = cy * n1[0] + sy * n1[2], ny = n1[1], nz = -sy * n1[0] + cy * n1[2];
                        f32 nl = sqrtf(nx * nx + ny * ny + nz * nz);
                        if (nl > 1e-6F) nx /= nl, ny /= nl, nz /= nl;
                        f32 lit = 1.0F;
                        if (lights && nl > 1e-6F) {
                            f32 dd = nx * kLight[0] + ny * kLight[1] + nz * kLight[2];
                            lit = 0.45F + 0.65F * (dd > 0 ? dd : 0);
                        }
                        SV *s = &sv[c];
                        s->x = ox + r.x * scale, s->y = oy - r.y * scale, s->z = r.z;
                        if (d->flags & RM_POINT)   // a GX point's square: its half side in pixels of a 640 x 480 frame, across this image
                            s->x += x->uv2[0] * x->uv3[0] * (f32)W / 640.0F, s->y -= x->uv2[1] * x->uv3[0] * (f32)H / 480.0F;
                        s->u0 = x->uv0[0], s->v0 = x->uv0[1], s->u1 = x->uv1[0], s->v1 = x->uv1[1];
                        if (!staged && (d->flags & RM_TEXGEN)) {   // N64 spherical environment map (as mesh_gl.c's)
                            const bool lin = (d->flags & RM_TEXGEN_LINEAR) != 0;   // (G_TEXTURE_GEN_LINEAR: the arc cosine, as mesh_gl.c's)
                            const f32 *tm = d->texmtx[0], gu = lin ? acosf(-clampf1(nx)) * 0.31830989F : nx * 0.5F + 0.5F,
                                      gv = lin ? acosf(-clampf1(ny)) * 0.31830989F : ny * 0.5F + 0.5F;
                            s->u0 = s->u1 = tm[0] * gu + tm[1] * gv + tm[2];
                            s->v0 = s->v1 = tm[3] * gu + tm[4] * gv + tm[5];
                        }
                        if (staged && smap >= 0) {
                            const f32 *tm = d->texmtx[smap];
                            const f32 *su = rm_vertex_uv(x, stg);
                            if (!su) su = x->uv0;
                            f32 u = su[0], vv = su[1];
                            if (tm[0] != 0 || tm[1] != 0 || tm[3] != 0 || tm[4] != 0)
                                s->u0 = tm[0] * u + tm[1] * vv + tm[2], s->v0 = tm[3] * u + tm[4] * vv + tm[5];
                            else
                                s->u0 = u, s->v0 = vv;
                        }
                        // the shade: N64 lit (alpha from the vertex) or the vertex colour, white without
                        // RM_SHADE; staged, the channel colour times the material's stand-in colour
                        for (int k = 0; k < 4; k++) s->c[k] = vcol ? (f32)x->color[k] / 255.0F : 1.0F;
                        if (lights) {
                            for (int k = 0; k < 3; k++) s->c[k] = (staged && vcol ? s->c[k] : 1.0F) * lit;
                            if (!staged) s->c[3] = (f32)x->color[3] / 255.0F;
                        }
                        if (!staged && !(d->flags & RM_SHADE)) s->c[0] = s->c[1] = s->c[2] = s->c[3] = 1.0F;
                        if (staged)
                            for (int k = 0; k < 4; k++) s->c[k] *= flat[k];
                    }
                    if (!ok) continue;
                    f32 area = (sv[1].x - sv[0].x) * (sv[2].y - sv[0].y) - (sv[2].x - sv[0].x) * (sv[1].y - sv[0].y);
                    if (fabsf(area) < 1e-8F) continue;
                    tris++;
                    f32 mnx = fminf(sv[0].x, fminf(sv[1].x, sv[2].x)), mxx = fmaxf(sv[0].x, fmaxf(sv[1].x, sv[2].x));
                    f32 mny = fminf(sv[0].y, fminf(sv[1].y, sv[2].y)), mxy = fmaxf(sv[0].y, fmaxf(sv[1].y, sv[2].y));
                    s32 x0 = (s32)floorf(mnx), x1 = (s32)ceilf(mxx), y0 = (s32)floorf(mny), y1 = (s32)ceilf(mxy);
                    if (x0 < 0) x0 = 0;
                    if (y0 < 0) y0 = 0;
                    if (x1 > (s32)W - 1) x1 = (s32)W - 1;
                    if (y1 > (s32)H - 1) y1 = (s32)H - 1;
                    for (s32 py = y0; py <= y1; py++)
                        for (s32 px = x0; px <= x1; px++) {
                            f32 fx = (f32)px + 0.5F, fy = (f32)py + 0.5F;
                            f32 w0 = ((sv[1].x - fx) * (sv[2].y - fy) - (sv[2].x - fx) * (sv[1].y - fy)) / area;
                            f32 w1 = ((sv[2].x - fx) * (sv[0].y - fy) - (sv[0].x - fx) * (sv[2].y - fy)) / area;
                            f32 w2 = 1.0F - w0 - w1;
                            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                            f32 z = w0 * sv[0].z + w1 * sv[1].z + w2 * sv[2].z;
                            size_t at = (size_t)py * W + (size_t)px;
                            if (z <= zb[at]) continue;
#define I(f) (w0 * sv[0].f + w1 * sv[1].f + w2 * sv[2].f)
                            f32 shade[4] = { I(c[0]), I(c[1]), I(c[2]), I(c[3]) }, t0[4] = { 1, 1, 1, 1 }, t1[4], col[4];
                            if (tx0) sample(tx0, I(u0), I(v0), d->wrap[staged ? smap : 0], t0);
                            if (tx1) sample(tx1, I(u1), I(v1), d->wrap[1], t1);
                            else memcpy(t1, t0, sizeof t1);
#undef I
                            if (staged) {
                                for (int k = 0; k < 4; k++) col[k] = shade[k] * t0[k];
                            } else {
                                f32 zero[4] = { 0, 0, 0, 0 };
                                cin.cb = zero, cin.t0 = t0, cin.t1 = t1, cin.sh = shade;
                                cycle(&d->cc[0], &cin, col);
                                if (d->flags & RM_TWO_CYCLE) {
                                    f32 c1[4];
                                    memcpy(c1, col, sizeof c1);
                                    cin.cb = c1;
                                    cycle(&d->cc[1], &cin, col);
                                }
                            }
                            if (cut && col[3] < aref) continue;
                            zb[at] = z;
                            for (int k = 0; k < 3; k++) {
                                f32 q = col[k] * 255.0F;
                                big[at * 4 + (size_t)k] = (u8)(q > 255.0F ? 255.0F : q < 0 ? 0 : q);
                            }
                            big[at * 4 + 3] = 255;
                        }
                }
            }
        }
    }
    // box-filter down to the output size
    for (u32 y = 0; y < v->h; y++)
        for (u32 x = 0; x < v->w; x++) {
            u32 acc[4] = { 0, 0, 0, 0 };
            for (u32 j = 0; j < ss; j++)
                for (u32 i = 0; i < ss; i++)
                    for (int k = 0; k < 4; k++) acc[k] += big[(((size_t)(y * ss + j) * W) + x * ss + i) * 4 + (size_t)k];
            for (int k = 0; k < 4; k++) rgba[((size_t)y * v->w + x) * 4 + (size_t)k] = (u8)(acc[k] / (ss * ss));
        }
    free(big);
    free(zb);
    return tris;
}
