// rmodel.c — the shared render model's CPU-side helpers (rmodel.h). No GPU calls.
#include "rmodel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rm_png.h"
#include "sm_anim.h"
#include "sm_hit.h"

void rm_init(RmModel *m)
{
    memset(m, 0, sizeof *m);
    m->bmin = (Vec3){ 1e30F, 1e30F, 1e30F };
    m->bmax = (Vec3){ -1e30F, -1e30F, -1e30F };
}

void rm_free(RmModel *m)
{
    for (u32 i = 0; i < m->nt; i++) free(m->t[i].rgba);
    free(m->v);
    free(m->d);
    free(m->t);
    free(m->p);
    memset(m, 0, sizeof *m);
}

static void *grow(void *p, u32 *cap, u32 need, size_t elem)
{
    if (need <= *cap) return p;
    u32 c = *cap ? *cap : 16;
    while (c < need) c *= 2;
    void *q = realloc(p, elem * c);
    if (!q) abort();
    memset((u8 *)q + elem * *cap, 0, elem * (c - *cap));
    *cap = c;
    return q;
}

RmVertex *rm_push_verts(RmModel *m, u32 n)
{
    m->v = grow(m->v, &m->capv, m->nv + n, sizeof *m->v);
    RmVertex *v = &m->v[m->nv];
    m->nv += n;
    return v;
}

RmDraw *rm_push_draw(RmModel *m)
{
    m->d = grow(m->d, &m->capd, m->nd + 1, sizeof *m->d);
    RmDraw *d = &m->d[m->nd++];
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) {
        d->tex[k] = -1;
        d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    }
    return d;
}

s32 rm_find_texture(const RmModel *m, u32 key)
{
    for (u32 i = 0; i < m->nt; i++)
        if (m->t[i].key == key) return (s32)i;
    return -1;
}

size_t rm_chain_bytes(u32 w, u32 h, u32 levels)
{
    size_t n = 0;
    for (u32 l = 0; l < levels; l++) n += (size_t)rm_level_dim(w, l) * rm_level_dim(h, l) * 4;
    return n;
}

u32 rm_max_levels(u32 w, u32 h)
{
    u32 n = 1;
    while ((w > 1 || h > 1) && n < 16) w = w > 1 ? w >> 1 : 1, h = h > 1 ? h >> 1 : 1, n++;
    return n;
}

u8 *rm_box_chain(const u8 *rgba0, u32 w, u32 h, u32 levels)
{
    if (!rgba0 || !w || !h || !levels) return NULL;
    u8 *out = malloc(rm_chain_bytes(w, h, levels));
    if (!out) return NULL;
    memcpy(out, rgba0, (size_t)w * h * 4);
    const u8 *src = out;
    for (u32 l = 1; l < levels; l++) {
        const u32 sw = rm_level_dim(w, l - 1), sh = rm_level_dim(h, l - 1), dw = rm_level_dim(w, l), dh = rm_level_dim(h, l);
        u8 *dst = out + rm_chain_bytes(w, h, l);
        for (u32 y = 0; y < dh; y++)
            for (u32 x = 0; x < dw; x++) {
                const u32 x0 = x * 2 < sw ? x * 2 : sw - 1, x1 = x * 2 + 1 < sw ? x * 2 + 1 : x0;
                const u32 y0 = y * 2 < sh ? y * 2 : sh - 1, y1 = y * 2 + 1 < sh ? y * 2 + 1 : y0;
                for (int c = 0; c < 4; c++) {
                    const u32 s = (u32)src[((size_t)y0 * sw + x0) * 4 + c] + src[((size_t)y0 * sw + x1) * 4 + c] +
                                  src[((size_t)y1 * sw + x0) * 4 + c] + src[((size_t)y1 * sw + x1) * 4 + c];
                    dst[((size_t)y * dw + x) * 4 + c] = (u8)((s + 2) / 4);
                }
            }
        src = dst;
    }
    return out;
}

s32 rm_add_texture_levels(RmModel *m, u32 key, u16 w, u16 h, u32 levels, u8 *rgba)
{
    const bool fresh = rm_find_texture(m, key) < 0;
    s32 i = rm_add_texture(m, key, w, h, rgba);
    if (fresh && i >= 0) m->t[i].levels = (u8)(levels > 1 ? levels : 1);
    if (fresh && i >= 0 && levels > 1 && getenv("SM_MIP_CHECK")) {   // debugging: each level against a box filter of the one above (a wrong layout reads as noise)
        u8 *box = rm_box_chain(rgba, w, h, levels);
        fprintf(stderr, "MIPCHECK %08x %ux%u %u levels, mean abs diff per level:", key, w, h, levels);
        for (u32 l = 1; box && l < levels; l++) {
            // level l of the box chain is built from the box chain's l-1; compare the file's l with a box of the file's l-1
            u8 *one = rm_box_chain(rgba + rm_chain_bytes(w, h, l - 1), rm_level_dim(w, l - 1), rm_level_dim(h, l - 1), 2);
            const size_t n = (size_t)rm_level_dim(w, l) * rm_level_dim(h, l) * 4, o = (size_t)rm_level_dim(w, l - 1) * rm_level_dim(h, l - 1) * 4;
            u64 sum = 0;
            for (size_t k = 0; one && k < n; k++) sum += (u64)abs((int)rgba[rm_chain_bytes(w, h, l) + k] - (int)one[o + k]);
            fprintf(stderr, " %.1f", n ? (double)sum / (double)n : 0.0);
            free(one);
        }
        fprintf(stderr, "\n");
        if (getenv("SM_MIP_DUMP"))   // a folder (never in the repo): each level as KEY_L.png
            for (u32 l = 0; l < levels; l++) {
                char path[512];
                snprintf(path, sizeof path, "%s/%08x_%u.png", getenv("SM_MIP_DUMP"), key, l);
                rm_write_png(path, rgba + rm_chain_bytes(w, h, l), rm_level_dim(w, l), rm_level_dim(h, l));
            }
        free(box);
    }
    return i;
}

s32 rm_add_texture(RmModel *m, u32 key, u16 w, u16 h, u8 *rgba)
{
    s32 have = rm_find_texture(m, key);
    if (have >= 0) {
        free(rgba);
        return have;
    }
    m->t = grow(m->t, &m->capt, m->nt + 1, sizeof *m->t);
    RmTexture *t = &m->t[m->nt];
    t->w = w;
    t->h = h;
    t->key = key;
    t->rgba = rgba;
    t->levels = 1;
    return (s32)m->nt++;
}

u32 rm_part_begin(RmModel *m)
{
    m->p = grow(m->p, &m->capp, m->np + 1, sizeof *m->p);
    m->p[m->np].first_draw = m->nd;
    m->p[m->np].ndraws = 0;
    return m->np++;
}

void rm_part_end(RmModel *m, u32 part) { m->p[part].ndraws = m->nd - m->p[part].first_draw; }

size_t rm_bytes(const RmModel *m)
{
    size_t n = (size_t)m->nv * sizeof *m->v + (size_t)m->nd * sizeof *m->d + (size_t)m->np * sizeof *m->p;
    for (u32 i = 0; i < m->nt; i++) n += rm_chain_bytes(m->t[i].w, m->t[i].h, rm_texture_levels(&m->t[i]));
    return n;
}

void rm_image_free(RmImage *im)
{
    free(im->rgba);
    memset(im, 0, sizeof *im);
}

u32 rm_hash(u32 h, const void *p, size_t n)
{
    const u8 *b = p;
    if (!h) h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

// --- weighted skinning ---

void rm_skin_init(RmSkin *s, u32 njoints)
{
    memset(s, 0, sizeof *s);
    s->njoints = njoints;
    s->inv_bind = calloc(njoints ? njoints : 1, sizeof *s->inv_bind);
    for (u32 j = 0; j < njoints; j++)
        for (int r = 0; r < 3; r++) s->inv_bind[j].m[r][r] = 1.0F;
}

void rm_skin_free(RmSkin *s)
{
    free(s->slot);
    free(s->infl);
    free(s->inv_bind);
    memset(s, 0, sizeof *s);
}

u16 rm_skin_slot(RmSkin *s, const RmInfl *infl, u32 n)
{
    for (u32 i = 0; i < s->nslots; i++) {
        const RmSkinSlot *sl = &s->slot[i];
        if (sl->n != n) continue;
        bool same = true;
        for (u32 k = 0; k < n && same; k++) {
            const RmInfl *a = &s->infl[sl->first + k], *b = &infl[k];
            same = a->joint == b->joint && a->inv_bind == b->inv_bind && a->weight == b->weight;
        }
        if (same) return (u16)i;
    }
    s->infl = grow(s->infl, &s->capinfl, s->ninfl + n, sizeof *s->infl);
    memcpy(&s->infl[s->ninfl], infl, sizeof *infl * n);
    s->slot = grow(s->slot, &s->capslots, s->nslots + 1, sizeof *s->slot);
    s->slot[s->nslots] = (RmSkinSlot){ s->ninfl, n };
    s->ninfl += n;
    return (u16)s->nslots++;
}

static void mtx_concat(const RmMtx34 *a, const RmMtx34 *b, RmMtx34 *out)
{
    RmMtx34 r;
    for (int i = 0; i < 3; i++)
        for (int c = 0; c < 4; c++)
            r.m[i][c] = a->m[i][0] * b->m[0][c] + a->m[i][1] * b->m[1][c] + a->m[i][2] * b->m[2][c] + (c == 3 ? a->m[i][3] : 0.0F);
    *out = r;
}

void rm_skin_palette(const RmSkin *s, const RmMtx34 *world, Mat43 *pal)
{
    for (u32 i = 0; i < s->nslots; i++) {
        const RmSkinSlot *sl = &s->slot[i];
        RmMtx34 acc;
        memset(&acc, 0, sizeof acc);
        for (u32 k = 0; k < sl->n; k++) {
            const RmInfl *f = &s->infl[sl->first + k];
            RmMtx34 m = world[f->joint];
            if (f->inv_bind) mtx_concat(&world[f->joint], &s->inv_bind[f->joint], &m);
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) acc.m[r][c] += f->weight * m.m[r][c];
        }
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) pal[i].m[c][r] = acc.m[r][c];
    }
}

// --- helper-bone constraints (rmodel.h) ---

static bool mtx_invert(const RmMtx34 *a, RmMtx34 *o)
{
    const f32(*m)[4] = a->m;
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2],
        c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (fabsf(det) < 1e-20F) return false;
    f32 id = 1.0F / det;
    RmMtx34 r;
    r.m[0][0] = c00 * id;
    r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    r.m[1][0] = c01 * id;
    r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    r.m[2][0] = c02 * id;
    r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    for (int i = 0; i < 3; i++) r.m[i][3] = -(r.m[i][0] * m[0][3] + r.m[i][1] * m[1][3] + r.m[i][2] * m[2][3]);
    *o = r;
    return true;
}

// --- the stance mirror's twins (rmodel.h) ---

static s32 lr_find(const char *names, size_t stride, u32 n, u32 self, const char *want)
{
    for (u32 k = 0; k < n; k++) {
        const char *o = names + k * stride;
        size_t i = 0;
        while (o[i] && want[i] && (o[i] | 0x20) == (want[i] | 0x20)) i++;   // (case aside: Smash 4's HLP_LArmTwistjb / HLP_RArmTwistJb)
        if (k != self && !o[i] && !want[i]) return (s32)k;
    }
    return -1;
}

// A bone's twin: its name with one capital L or R swapped for the other (the last such that names a bone, case aside).
static s32 lr_twin(const char *names, size_t stride, u32 n, u32 b)
{
    const char *nm = names + b * stride;
    const size_t len = strlen(nm);
    char t[128];
    if (len < 2 || len >= sizeof t) return -1;
    memcpy(t, nm, len + 1);
    for (size_t i = len; i-- > 0;) {
        const char c = nm[i];
        if (c != 'L' && c != 'R') continue;
        t[i] = c == 'L' ? 'R' : 'L';
        const s32 k = lr_find(names, stride, n, b, t);
        if (k >= 0) return k;
        t[i] = c;
    }
    return -1;
}

u32 rm_lr_table(const char *names, size_t stride, u32 n, const RmMtx34 *bind, s16 *swap, RmMtx34 *corr)
{
    u32 twins = 0;
    f32 apart[3] = { 0 };   // per axis: how far the twins' rest places lie on opposite sides
    for (u32 b = 0; b < n; b++) {
        const s32 t = lr_twin(names, stride, n, b);
        swap[b] = (s16)(t >= 0 ? t : (s32)b);
        if (t < 0) continue;
        twins++;
        for (int a = 0; a < 3; a++) {
            const f32 p = bind[b].m[a][3], q = bind[t].m[a][3];
            apart[a] += (fabsf(p) + fabsf(q)) - fabsf(p + q);
        }
    }
    const int axis = apart[0] >= apart[1] && apart[0] >= apart[2] ? 0 : apart[1] >= apart[2] ? 1 : 2;
    RmMtx34 mirror;
    memset(&mirror, 0, sizeof mirror);
    for (int a = 0; a < 3; a++) mirror.m[a][a] = a == axis ? -1.0F : 1.0F;
    for (u32 b = 0; b < n; b++) {
        RmMtx34 inv, a;
        if (!mtx_invert(&bind[swap[b]], &inv)) memset(&inv, 0, sizeof inv), inv.m[0][0] = inv.m[1][1] = inv.m[2][2] = 1.0F;
        mtx_concat(&inv, &mirror, &a);
        mtx_concat(&a, &bind[b], &corr[b]);
    }
    return twins;
}

void rm_lr_retwin(u32 n, const RmMtx34 *bind, s16 *swap, RmMtx34 *corr, u32 a, u32 b)
{
    if (a >= n || b >= n || a == b) return;
    RmMtx34 inv, t, mirror;   // (the mirror back from bone 0's correction: bind[swap[0]] x corr[0] x bind[0]^-1)
    if (!mtx_invert(&bind[0], &inv)) return;
    mtx_concat(&bind[swap[0]], &corr[0], &t);
    mtx_concat(&t, &inv, &mirror);
    swap[a] = (s16)b, swap[b] = (s16)a;
    const u32 ab[2] = { a, b };
    for (int i = 0; i < 2; i++) {
        const u32 k = ab[i];
        if (!mtx_invert(&bind[swap[k]], &inv)) continue;
        mtx_concat(&inv, &mirror, &t);
        mtx_concat(&t, &bind[k], &corr[k]);
    }
}

void rm_lr_unmirror(u32 n, const s16 *swap, const RmMtx34 *corr, const RmMtx34 *world, RmMtx34 *out)
{
    for (u32 b = 0; b < n; b++) mtx_concat(&world[swap[b]], &corr[b], &out[b]);
}

// The rotation (orthonormal columns) and the columns' scales of an affine matrix.
static void mtx_rot_scale(const RmMtx34 *a, f32 r[3][3], f32 s[3])
{
    for (int c = 0; c < 3; c++) {
        f32 l = sqrtf(a->m[0][c] * a->m[0][c] + a->m[1][c] * a->m[1][c] + a->m[2][c] * a->m[2][c]);
        s[c] = l;
        for (int i = 0; i < 3; i++) r[i][c] = l > 1e-12F ? a->m[i][c] / l : (f32)(i == c);
    }
}

// R = Rz(e[0]) Ry(e[1]) Rx(e[2]) (X applied first) and back.
static void euler_zyx(const f32 r[3][3], f32 e[3])
{
    f32 sy = -r[2][0];
    sy = sy > 1.0F ? 1.0F : sy < -1.0F ? -1.0F : sy;
    e[1] = asinf(sy);
    if (fabsf(sy) < 0.99999F) {
        e[0] = atan2f(r[1][0], r[0][0]);
        e[2] = atan2f(r[2][1], r[2][2]);
    } else {   // gimbal lock: the X angle folds into Z
        e[0] = atan2f(-r[0][1], r[1][1]);
        e[2] = 0.0F;
    }
}

static void zyx_matrix(const f32 e[3], f32 r[3][3])
{
    f32 cz = cosf(e[0]), sz = sinf(e[0]), cy = cosf(e[1]), sy = sinf(e[1]), cx = cosf(e[2]), sx = sinf(e[2]);
    r[0][0] = cz * cy, r[0][1] = cz * sy * sx - sz * cx, r[0][2] = cz * sy * cx + sz * sx;
    r[1][0] = sz * cy, r[1][1] = sz * sy * sx + cz * cx, r[1][2] = sz * sy * cx - cz * sx;
    r[2][0] = -sy, r[2][1] = cy * sx, r[2][2] = cy * cx;
}

// a moved toward b along the shortest turn, by f.
static f32 interp_angle(f32 a, f32 b, f32 f)
{
    const f32 tau = 6.28318530718F;
    f32 d = fmodf(b - a, tau);
    return a + (fmodf(2.0F * d, tau) - d) * f;
}

static void set_rot_scale(RmMtx34 *m, const f32 r[3][3], const f32 s[3])
{
    for (int i = 0; i < 3; i++)
        for (int c = 0; c < 3; c++) m->m[i][c] = r[i][c] * s[c];
}

// The aim constraint's turn: the rotation taking unit vector a onto unit vector v (Rodrigues), times rt.
static bool aim_turn(const f32 a[3], const f32 v[3], const f32 rt[3][3], f32 out[3][3])
{
    f32 x[3] = { a[1] * v[2] - a[2] * v[1], a[2] * v[0] - a[0] * v[2], a[0] * v[1] - a[1] * v[0] };
    f32 cs = a[0] * v[0] + a[1] * v[1] + a[2] * v[2];
    if (cs <= -0.9999F) return false;
    f32 k = 1.0F / (1.0F + cs);
    f32 rr[3][3] = {
        { 1.0F - k * (x[1] * x[1] + x[2] * x[2]), -x[2] + k * x[0] * x[1], x[1] + k * x[0] * x[2] },
        { x[2] + k * x[0] * x[1], 1.0F - k * (x[0] * x[0] + x[2] * x[2]), -x[0] + k * x[1] * x[2] },
        { -x[1] + k * x[0] * x[2], x[0] + k * x[1] * x[2], 1.0F - k * (x[0] * x[0] + x[1] * x[1]) },
    };
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) out[i][j] = rr[i][0] * rt[0][j] + rr[i][1] * rt[1][j] + rr[i][2] * rt[2][j];
    return true;
}

static void constrain(const RmConstraint *q, const RmMtx34 *src, RmMtx34 *m)
{
    f32 rt[3][3], st[3], rs[3][3], ss[3], r[3][3];
    mtx_rot_scale(m, rt, st);
    if (q->kind == RM_CON_ORIENT) {
        f32 et[3], es[3], e[3];
        mtx_rot_scale(src, rs, ss);
        euler_zyx(rt, et);
        euler_zyx(rs, es);
        e[0] = interp_angle(et[0], es[0], q->axes[2]);
        e[1] = interp_angle(et[1], es[1], q->axes[1]);
        e[2] = interp_angle(et[2], es[2], q->axes[0]);
        zyx_matrix(e, r);
        set_rot_scale(m, r, st);
        return;
    }
    f32 a[3], v[3] = { src->m[0][3] - m->m[0][3], src->m[1][3] - m->m[1][3], src->m[2][3] - m->m[2][3] };
    for (int i = 0; i < 3; i++) a[i] = rt[i][0] * q->aim[0] + rt[i][1] * q->aim[1] + rt[i][2] * q->aim[2];
    f32 la = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lv = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (la < 1e-9F || lv < 1e-9F) return;
    for (int i = 0; i < 3; i++) a[i] /= la, v[i] /= lv;
    if (aim_turn(a, v, rt, r)) set_rot_scale(m, r, st);
}

void rm_constraints_apply(const RmConstraint *c, u32 nc, const s16 *parent, u32 nbones, RmMtx34 *world)
{
    if (!nc || !nbones) return;
    s32 *of = malloc(sizeof *of * nbones);
    RmMtx34 *local = malloc(sizeof *local * nbones), *w = malloc(sizeof *w * nbones);
    for (u32 b = 0; b < nbones; b++) of[b] = -1;
    bool any = false;
    for (u32 k = 0; k < nc; k++) {
        const RmConstraint *q = &c[k];
        if (q->target < 0 || (u32)q->target >= nbones || q->source < 0 || (u32)q->source >= nbones || q->target == q->source) continue;
        if (of[q->target] < 0) of[q->target] = (s32)k, any = true;
    }
    RmMtx34 inv;
    if (any && mtx_invert(&world[0], &inv)) {
        // the pose in the root bone's frame, and each bone's local matrix
        for (u32 b = 0; b < nbones; b++) mtx_concat(&inv, &world[b], &w[b]);
        for (u32 b = 0; b < nbones; b++) {
            s16 p = parent[b];
            RmMtx34 pi;
            if (p >= 0 && (u32)p < nbones && (u32)p != b && mtx_invert(&w[p], &pi)) mtx_concat(&pi, &w[b], &local[b]);
            else local[b] = w[b];
        }
        // parents first: each bone from its (updated) parent, a target turned (a bone listed before its parent after it:
        // Robin's HLP_LSakotsuJb_eff1, anim_joint_order)
        u16 *order = malloc(sizeof *order * nbones);
        anim_joint_order(parent, (u16)(nbones < 65535 ? nbones : 65535), order);
        for (u32 k = 0; k < nbones; k++) {
            const u32 b = order[k];
            s16 p = parent[b];
            RmMtx34 m = local[b];
            if (p >= 0 && (u32)p < nbones && (u32)p != b) mtx_concat(&w[p], &local[b], &m);
            if (of[b] >= 0) constrain(&c[of[b]], &w[c[of[b]].source], &m);
            w[b] = m;
        }
        RmMtx34 frame = world[0];
        for (u32 b = 0; b < nbones; b++) mtx_concat(&frame, &w[b], &world[b]);
        free(order);
    }
    free(of), free(local), free(w);
}
