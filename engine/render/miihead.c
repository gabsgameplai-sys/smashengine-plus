// miihead.c — see miihead.h. Render-side (presentation): libm allowed, nothing here reaches the sim.
#include "miihead.h"

#include <stdio.h>
#include "sm_cache.h"
#include "sm_path.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

// The heads' colours (sRGB). Ours: nothing here comes from a game or a console.
static const u8 kBlankSkin[3] = { 208, 172, 142 };   // the blank head: a neutral skin tone
static const u8 kBagPaper[3] = { 196, 152, 98 };     // the paper bag
static const u8 kBagCrease[3] = { 164, 122, 74 };
static const u8 kBagHole[3] = { 38, 28, 22 };
static const u8 kSmileyYellow[3] = { 247, 208, 52 };
static const u8 kSmileyInk[3] = { 40, 30, 10 };

MiiHeadStyle mii_head_style(void)
{
    const char *e = getenv("SM_MII_HEAD");
    if (e && !strcmp(e, "bag")) return MII_HEAD_BAG;
    if (e && !strcmp(e, "smiley")) return MII_HEAD_SMILEY;
    if (e && !strcmp(e, "blank")) return MII_HEAD_BLANK;
    return MII_HEAD_FACE;
}

// --- the shape (head units) ------------------------------------------------------------------------------

typedef struct Ell { Vec3 c, r; f32 chin; } Ell;   // an ellipsoid; chin: its lower half narrows by up to this
static const Ell kFace = { { 0.0F, 2.9F, 0.05F }, { 2.55F, 2.75F, 2.35F }, 0.16F };

// The joke designs' features are painted on the front (texture coordinates by projection from the front).
#define FACE_TEX 256
static void face_uv(f32 x, f32 y, f32 *u, f32 *v)
{
    *u = 0.5F + x / (2.0F * kFace.r.x);
    *v = 0.5F - (y - kFace.c.y) / (2.0F * kFace.r.y);
}

static void put(u8 *px, const u8 c[3], f32 a)
{
    if (a <= 0.0F) return;
    if (a > 1.0F) a = 1.0F;
    for (int k = 0; k < 3; k++) px[k] = (u8)((f32)px[k] * (1.0F - a) + (f32)c[k] * a + 0.5F);
}

// Coverage of an ellipse (centre cx, cy; radii rx, ry) at (x, y), anti-aliased over `aa` head units.
static f32 ell_cov(f32 x, f32 y, f32 cx, f32 cy, f32 rx, f32 ry, f32 aa)
{
    f32 dx = (x - cx) / rx, dy = (y - cy) / ry;
    f32 d = sqrtf(dx * dx + dy * dy);
    f32 r = rx < ry ? rx : ry;
    return (1.0F - d) * r / aa + 0.5F;
}

// Coverage of an arc of a circle (centre cx, cy, radius rad, half thickness th) between angles a0..a1.
static f32 arc_cov(f32 x, f32 y, f32 cx, f32 cy, f32 rad, f32 th, f32 a0, f32 a1, f32 aa)
{
    f32 dx = x - cx, dy = y - cy;
    f32 ang = atan2f(dy, dx);
    if (ang < a0 || ang > a1) return 0.0F;
    f32 d = fabsf(sqrtf(dx * dx + dy * dy) - rad);
    return (th - d) / aa + 0.5F;
}

// The head's texture: the base colour everywhere (the shape's back and sides read the corner), the style's
// features on the front.
static u8 *face_texture(MiiHeadStyle st)
{
    u8 *t = malloc(FACE_TEX * FACE_TEX * 4);
    const f32 aa = 2.0F * kFace.r.x / FACE_TEX;   // a texel, in head units
    const u8 *base = st == MII_HEAD_BAG ? kBagPaper : st == MII_HEAD_SMILEY ? kSmileyYellow : kBlankSkin;
    for (int j = 0; j < FACE_TEX; j++)
        for (int i = 0; i < FACE_TEX; i++) {
            u8 *px = &t[(j * FACE_TEX + i) * 4];
            memcpy(px, base, 3);
            px[3] = 255;
            f32 x = ((f32)i + 0.5F) / FACE_TEX * 2.0F * kFace.r.x - kFace.r.x;   // the texel's point on the face
            f32 y = kFace.c.y - (((f32)j + 0.5F) / FACE_TEX - 0.5F) * 2.0F * kFace.r.y;
            if (st == MII_HEAD_BAG) {
                // two vertical creases and a crumple band under the eyes, then the two eye holes
                for (int s = -1; s <= 1; s += 2) {
                    f32 dx = fabsf(x - 1.75F * (f32)s);
                    if (dx < 0.09F) put(px, kBagCrease, 0.9F);
                }
                if (fabsf(y - (1.15F + 0.12F * sinf(x * 3.0F))) < 0.05F) put(px, kBagCrease, 0.8F);
                for (int s = -1; s <= 1; s += 2) put(px, kBagHole, ell_cov(x, y, 0.85F * (f32)s, 3.0F, 0.42F, 0.34F, aa));
            } else if (st == MII_HEAD_SMILEY) {
                for (int s = -1; s <= 1; s += 2) put(px, kSmileyInk, ell_cov(x, y, 0.8F * (f32)s, 3.35F, 0.26F, 0.46F, aa));
                put(px, kSmileyInk, arc_cov(x, y, 0.0F, 3.0F, 1.5F, 0.11F, -2.5F, -0.64F, aa));
            }
        }
    return t;
}

typedef struct Out { RmModel *rm; u16 slot; Vec3 origin; f32 scale; f32 zmax; } Out;   // zmax: clamp the shape's z (the half sphere behind the face), else 1e9

static s8 n8(f32 v) { return (s8)(v > 1.0F ? 127 : v < -1.0F ? -127 : (s32)lrintf(v * 127.0F)); }

// One ellipsoid as a latitude/longitude grid, into the open draw. The front half takes the face projection, the
// rest reads the texture's base-colour corner.
static void ellipsoid(Out *o, const Ell *e)
{
    enum { NLAT = 28, NLON = 40 };
    for (int a = 0; a < NLAT; a++)
        for (int b = 0; b < NLON; b++) {
            Vec3 p[4], n[4];
            f32 uv[4][2];
            for (int k = 0; k < 4; k++) {
                int ia = a + (k == 2 || k == 3), ib = b + (k == 1 || k == 2);
                f32 ph = 6.28318531F * (f32)ib / NLON;
                f32 th = 3.14159265F * (f32)ia / NLAT;
                f32 sx = sinf(th) * sinf(ph), sy = cosf(th), sz = sinf(th) * cosf(ph);
                f32 narrow = sy < 0.0F ? 1.0F - e->chin * sy * sy : 1.0F;
                f32 gy = sy;
                p[k] = v3(e->c.x + e->r.x * sx * narrow, e->c.y + e->r.y * sy, e->c.z + e->r.z * sz * narrow);
                Vec3 g = v3(sx * narrow / e->r.x, gy / e->r.y, sz * narrow / e->r.z);
                f32 l = sqrtf(g.x * g.x + g.y * g.y + g.z * g.z);
                n[k] = v3(g.x / l, g.y / l, g.z / l);
                if (o->zmax < 1e8F && p[k].z > o->zmax) p[k].z = o->zmax;
                if (o->zmax < 1e8F) uv[k][0] = uv[k][1] = 0.5F;   // (the hair colour's texture)
                else if (sz > 0.25F) face_uv(p[k].x, p[k].y, &uv[k][0], &uv[k][1]);
                else uv[k][0] = uv[k][1] = 0.01F;
            }
            static const int kTri[6] = { 0, 1, 2, 0, 2, 3 };
            for (int t = 0; t < 2; t++) {
                const int *q = &kTri[t * 3];
                Vec3 e1 = v3_sub(p[q[1]], p[q[0]]), e2 = v3_sub(p[q[2]], p[q[0]]);
                Vec3 cr = v3(e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x);
                f32 area = cr.x * cr.x + cr.y * cr.y + cr.z * cr.z;
                if (area < 1e-12F) continue;   // (the poles' degenerate halves)
                bool flip = cr.x * n[q[0]].x + cr.y * n[q[0]].y + cr.z * n[q[0]].z < 0.0F;
                RmVertex *v = rm_push_verts(o->rm, 3);
                o->rm->d[o->rm->nd - 1].count += 3;
                for (int c = 0; c < 3; c++) {
                    int k = q[flip ? 2 - c : c];
                    RmVertex *w = &v[c];
                    memset(w, 0, sizeof *w);
                    w->pos[0] = o->origin.x + p[k].x * o->scale;
                    w->pos[1] = o->origin.y + p[k].y * o->scale;
                    w->pos[2] = o->origin.z + p[k].z * o->scale;
                    w->nrm[0] = n8(n[k].x), w->nrm[1] = n8(n[k].y), w->nrm[2] = n8(n[k].z);
                    w->uv0[0] = w->uv1[0] = uv[k][0];
                    w->uv0[1] = w->uv1[1] = uv[k][1];
                    w->color[0] = w->color[1] = w->color[2] = w->color[3] = 255;
                    w->bone = o->slot;
                    Vec3 q3 = v3(w->pos[0], w->pos[1], w->pos[2]);
                    if (q3.x < o->rm->bmin.x) o->rm->bmin.x = q3.x;
                    if (q3.y < o->rm->bmin.y) o->rm->bmin.y = q3.y;
                    if (q3.z < o->rm->bmin.z) o->rm->bmin.z = q3.z;
                    if (q3.x > o->rm->bmax.x) o->rm->bmax.x = q3.x;
                    if (q3.y > o->rm->bmax.y) o->rm->bmax.y = q3.y;
                    if (q3.z > o->rm->bmax.z) o->rm->bmax.z = q3.z;
                }
            }
        }
}

// A draw of ours in the body's lighting model: map 0 times channel 0, opaque.
static RmDraw *open_draw(RmModel *rm, const RmDraw *shade, s32 tex, bool two_sided)
{
    RmDraw *d = rm_push_draw(rm);
    *d = *shade;
    d->first = rm->nv, d->count = 0;
    for (int k = 0; k < RM_MAPS; k++) {
        d->tex[k] = -1;
        d->texgen[k] = RM_TG_UV0;
        memset(d->texmtx[k], 0, sizeof d->texmtx[k]);
        d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
        d->wrap[k][0] = d->wrap[k][1] = RM_WRAP_CLAMP;
    }
    d->tex[0] = tex;
    d->flags &= ~(u32)(RM_BLEND | RM_ALPHA_TEST | RM_CULL_FRONT | RM_CULL_BACK | RM_DECAL | RM_BILLBOARD | RM_FILTER_POINT);
    d->flags |= RM_STAGED | RM_ZTEST | RM_ZWRITE | (two_sided ? 0u : (u32)RM_CULL_BACK);
    d->layer = 0;
    d->nstages = 1;
    memset(d->stage, 0, sizeof d->stage);
    RmStage *s = &d->stage[0];
    s->cin[0] = RM_IN_ZERO, s->cin[1] = RM_IN_RAS0C, s->cin[2] = RM_IN_TEXC, s->cin[3] = RM_IN_ZERO;
    s->ain[0] = s->ain[1] = s->ain[2] = RM_IN_ZERO, s->ain[3] = RM_IN_ONE;
    s->cclamp = s->aclamp = 1;
    s->map = 0;
    d->nrm_tex = d->prm_tex = -1;
    d->s4 &= (u8)~(RM_S4_RAMP | RM_S4_REFL);
    d->pbr[3] = 0.0F;
    if (!(d->s4 & RM_S4)) d->pbr[0] = 0.65F, d->pbr[1] = 0.0F, d->pbr[2] = 0.3F;   // (Ultimate: no PRM; skin-like)
    return d;
}

// --- the face asset (tools/import/mii_faces.py): a flat textured face and a half sphere in the hair colour ---------------

typedef struct Face { u32 w, h; u8 hair[3], skin[3]; f32 cx, hw, top, chin; u8 *px; } Face;

// The face asset's file: the player's own, made with tools/import/mii_faces.py, else a shipped package's data/mii_faces
// (tools/ship/ship.sh puts the faces in the bundles only; the repository has none). Opened for reading, its path in path.
static FILE *face_open(const char *id, char *path, size_t n)
{
    char rel[96];
    snprintf(rel, sizeof rel, "mii_faces/%s.face", id);
    FILE *fp = sm_cache_path(path, n, rel) ? fopen(path, "rb") : NULL;
    if (!fp && snprintf(path, n, "%s/%s", sm_data_dir(), rel) < (int)n) fp = fopen(path, "rb");
    return fp;
}

u64 mii_head_face_source(const char *face_id)
{
    char path[512];
    FILE *fp = face_id ? face_open(face_id, path, sizeof path) : NULL;
    if (!fp) return 0;
    fclose(fp);
    return sm_cache_fingerprint_file(path);
}

static bool face_load(const char *id, Face *f)
{
    char path[512];
    FILE *fp = face_open(id, path, sizeof path);
    if (!fp) return false;
    u8 hd[4 + 12 + 8 + 16];
    bool ok = fread(hd, 1, sizeof hd, fp) == sizeof hd && !memcmp(hd, "MIIF", 4);
    u32 ver, w, h;
    memcpy(&ver, hd + 4, 4), memcpy(&w, hd + 8, 4), memcpy(&h, hd + 12, 4);
    ok = ok && ver == 1 && w >= 8 && h >= 8 && w <= 2048 && h <= 2048;
    if (ok) {
        memcpy(f->hair, hd + 16, 3), memcpy(f->skin, hd + 20, 3);
        memcpy(&f->cx, hd + 24, 4), memcpy(&f->hw, hd + 28, 4), memcpy(&f->top, hd + 32, 4), memcpy(&f->chin, hd + 36, 4);
        f->w = w, f->h = h;
        f->px = malloc((size_t)w * h * 4);
        ok = f->px && fread(f->px, 4, (size_t)w * h, fp) == (size_t)w * h && f->hw > 1.0F && f->chin > f->top;
        if (!ok) free(f->px), f->px = NULL;
    }
    fclose(fp);
    return ok;
}

// One triangle (p, n, uv) wound to face along its normals, into the open draw.
static void tri(Out *o, const Vec3 p[3], const Vec3 n[3], f32 uv[3][2])
{
    Vec3 e1 = v3_sub(p[1], p[0]), e2 = v3_sub(p[2], p[0]);
    Vec3 cr = v3(e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x);
    bool flip = cr.x * n[0].x + cr.y * n[0].y + cr.z * n[0].z < 0.0F;
    RmVertex *v = rm_push_verts(o->rm, 3);
    o->rm->d[o->rm->nd - 1].count += 3;
    for (int c = 0; c < 3; c++) {
        int k = flip ? 2 - c : c;
        RmVertex *w = &v[c];
        memset(w, 0, sizeof *w);
        w->pos[0] = o->origin.x + p[k].x * o->scale;
        w->pos[1] = o->origin.y + p[k].y * o->scale;
        w->pos[2] = o->origin.z + p[k].z * o->scale;
        w->nrm[0] = n8(n[k].x), w->nrm[1] = n8(n[k].y), w->nrm[2] = n8(n[k].z);
        w->uv0[0] = w->uv1[0] = uv[k][0];
        w->uv0[1] = w->uv1[1] = uv[k][1];
        w->color[0] = w->color[1] = w->color[2] = w->color[3] = 255;
        w->bone = o->slot;
        Vec3 q3 = v3(w->pos[0], w->pos[1], w->pos[2]);
        if (q3.x < o->rm->bmin.x) o->rm->bmin.x = q3.x;
        if (q3.y < o->rm->bmin.y) o->rm->bmin.y = q3.y;
        if (q3.z < o->rm->bmin.z) o->rm->bmin.z = q3.z;
        if (q3.x > o->rm->bmax.x) o->rm->bmax.x = q3.x;
        if (q3.y > o->rm->bmax.y) o->rm->bmax.y = q3.y;
        if (q3.z > o->rm->bmax.z) o->rm->bmax.z = q3.z;
    }
}

#define FACE_ZQ 0.9F      // the plane the half sphere is cut at and the face sits on (head units; the ellipsoid's centre is 0.05)
#define FACE_BULGE 0.3F   // how far the face's middle stands out of that plane: very slightly curved

// The face: a grid of quads over the image's crop, scaled so the head's width spans the half sphere's section at the plane,
// the chin at the ellipsoid's.
static void face_quad(Out *o, const Face *f)
{
    enum { NX = 10, NY = 8 };
    const f32 sx = kFace.r.x * sqrtf(1.0F - (FACE_ZQ - kFace.c.z) * (FACE_ZQ - kFace.c.z) / (kFace.r.z * kFace.r.z));
    const f32 s = 2.0F * sx / f->hw;   // head units per pixel
    const f32 chin_y = kFace.c.y - kFace.r.y + 0.2F;
    for (int j = 0; j < NY; j++)
        for (int i = 0; i < NX; i++) {
            Vec3 p[4], n[4];
            f32 uv[4][2];
            for (int k = 0; k < 4; k++) {
                int ii = i + (k == 1 || k == 2), jj = j + (k == 2 || k == 3);
                f32 u = (f32)ii / NX, vv = (f32)jj / NY;
                f32 px = u * (f32)f->w, py = vv * (f32)f->h;
                f32 x = (px - f->cx) * s, y = chin_y + (f->chin - py) * s;
                f32 t = x / sx;
                f32 tt = t > 1.0F ? 1.0F : t < -1.0F ? -1.0F : t;
                f32 ty = (y - kFace.c.y) / kFace.r.y;
                ty = ty > 1.0F ? 1.0F : ty < -1.0F ? -1.0F : ty;
                f32 bulge = FACE_BULGE * (1.0F - tt * tt) * (1.0F - ty * ty);
                p[k] = v3(x, y, FACE_ZQ + 0.03F + bulge);
                f32 dz = -2.0F * FACE_BULGE * tt / sx * (1.0F - ty * ty);   // dz/dx
                f32 l = sqrtf(dz * dz + 1.0F);
                n[k] = v3(-dz / l, 0.0F, 1.0F / l);
                uv[k][0] = u, uv[k][1] = vv;
            }
            static const int kTri[6] = { 0, 1, 2, 0, 2, 3 };
            for (int t = 0; t < 2; t++) {
                Vec3 pp[3], nn[3];
                f32 uu[3][2];
                for (int c = 0; c < 3; c++) {
                    pp[c] = p[kTri[t * 3 + c]], nn[c] = n[kTri[t * 3 + c]];
                    uu[c][0] = uv[kTri[t * 3 + c]][0], uu[c][1] = uv[kTri[t * 3 + c]][1];
                }
                tri(o, pp, nn, uu);
            }
        }
}

static u8 *solid_texture(const u8 c[3])
{
    u8 *t = malloc(4 * 4 * 4);
    for (int i = 0; i < 16; i++) memcpy(&t[i * 4], c, 3), t[i * 4 + 3] = 255;
    return t;
}

u32 mii_head_append(RmModel *rm, u16 slot, Vec3 origin, f32 scale, const RmDraw *shade, MiiHeadStyle style, const char *face_id)
{
    Face face = { 0 };
    if (style == MII_HEAD_FACE && face_id && face_load(face_id, &face)) {
        u32 k0 = rm_hash(0x4D494946u, face_id, strlen(face_id));
        s32 tdome = rm_find_texture(rm, k0 ^ 1), tface = rm_find_texture(rm, k0);
        if (tdome < 0) tdome = rm_add_texture(rm, k0 ^ 1, 4, 4, solid_texture(face.hair));
        if (tface < 0) tface = rm_add_texture(rm, k0, (u16)face.w, (u16)face.h, face.px);
        else free(face.px);   // (rm_add_texture keeps the pixels)
        face.px = NULL;
        Out o = { rm, slot, origin, scale, FACE_ZQ };
        open_draw(rm, shade, tdome, false);   // the back of the head: the ellipsoid cut at the face's plane, in the hair colour
        ellipsoid(&o, &kFace);
        o.zmax = 1e9F;
        RmDraw *d = open_draw(rm, shade, tface, true);   // the face: alpha-tested, seen from both sides (the hair is thin from behind)
        d->flags |= RM_ALPHA_TEST;
        d->alpha_ref = 0.5F;
        d->stage[0].ain[3] = RM_IN_TEXA;
        face_quad(&o, &face);
        return 2;
    }
    if (style == MII_HEAD_FACE) style = MII_HEAD_BLANK;
    u32 key = rm_hash(0x4D494948u, &style, sizeof style);
    s32 tface = rm_find_texture(rm, key);
    if (tface < 0) tface = rm_add_texture(rm, key, FACE_TEX, FACE_TEX, face_texture(style));
    Out o = { rm, slot, origin, scale, 1e9F };
    open_draw(rm, shade, tface, false);
    ellipsoid(&o, &kFace);
    return 1;
}

// Draws of another model copied into dst's open part (draws: the src draws to copy, NULL every one), every vertex rigid on palette
// slot `slot`: origin + scale * rot (p - src_origin), its normal turned by rot. Returns the draws added.
u32 mii_part_append(RmModel *dst, const RmModel *src, const u32 *draws, u32 ndraws, u16 slot, const f32 rot[3][3], Vec3 src_origin,
                    Vec3 origin, f32 scale)
{
    if (!src || !src->nd) return 0;
    s32 *tmap = malloc(sizeof *tmap * (src->nt ? src->nt : 1));
    if (!tmap) return 0;
    for (u32 i = 0; i < src->nt; i++) {
        const RmTexture *t = &src->t[i];
        size_t n = (size_t)t->w * t->h * 4;
        u8 *copy = malloc(n);
        tmap[i] = -1;
        if (!copy) continue;
        memcpy(copy, t->rgba, n);
        u32 key = t->key ^ 0x48415400u;
        s32 have = rm_find_texture(dst, key);
        if (have >= 0) free(copy), tmap[i] = have;
        else tmap[i] = rm_add_texture(dst, key, t->w, t->h, copy);
    }
    u32 added = 0, nsel = draws ? ndraws : src->nd;
    for (u32 j = 0; j < nsel; j++) {
        u32 i = draws ? draws[j] : j;
        if (i >= src->nd) continue;
        const RmDraw *sd = &src->d[i];
        if (!sd->count) continue;
        RmDraw *d = rm_push_draw(dst);
        *d = *sd;
        for (int k = 0; k < RM_MAPS; k++)
            if (d->tex[k] >= 0) d->tex[k] = (u32)d->tex[k] < src->nt ? tmap[d->tex[k]] : -1;
        if (d->nrm_tex >= 0) d->nrm_tex = (u32)d->nrm_tex < src->nt ? tmap[d->nrm_tex] : -1;
        if (d->prm_tex >= 0) d->prm_tex = (u32)d->prm_tex < src->nt ? tmap[d->prm_tex] : -1;
        d->first = dst->nv;
        d->count = sd->count;
        RmVertex *v = rm_push_verts(dst, sd->count);
        memcpy(v, &src->v[sd->first], sizeof *v * sd->count);
        for (u32 k = 0; k < sd->count; k++) {
            f32 p[3] = { v[k].pos[0] - src_origin.x, v[k].pos[1] - src_origin.y, v[k].pos[2] - src_origin.z };
            f32 n[3] = { v[k].nrm[0], v[k].nrm[1], v[k].nrm[2] };
            f32 q[3], nn[3];
            for (int r = 0; r < 3; r++) {
                q[r] = rot ? rot[r][0] * p[0] + rot[r][1] * p[1] + rot[r][2] * p[2] : p[r];
                nn[r] = rot ? rot[r][0] * n[0] + rot[r][1] * n[1] + rot[r][2] * n[2] : n[r];
            }
            v[k].pos[0] = origin.x + q[0] * scale;
            v[k].pos[1] = origin.y + q[1] * scale;
            v[k].pos[2] = origin.z + q[2] * scale;
            for (int r = 0; r < 3; r++) v[k].nrm[r] = (s8)(nn[r] > 127.0F ? 127 : nn[r] < -127.0F ? -127 : (int)lrintf(nn[r]));
            v[k].bone = slot;
            Vec3 b = v3(v[k].pos[0], v[k].pos[1], v[k].pos[2]);
            if (b.x < dst->bmin.x) dst->bmin.x = b.x;
            if (b.y < dst->bmin.y) dst->bmin.y = b.y;
            if (b.z < dst->bmin.z) dst->bmin.z = b.z;
            if (b.x > dst->bmax.x) dst->bmax.x = b.x;
            if (b.y > dst->bmax.y) dst->bmax.y = b.y;
            if (b.z > dst->bmax.z) dst->bmax.z = b.z;
        }
        added++;
    }
    free(tmap);
    return added;
}

// A hat: another model's draws copied into dst, every vertex rigid on palette slot `slot` at `origin` (+ the vertex times
// `scale`). The hat is a one-bone model whose vertices sit in the head's own space.
u32 mii_hat_append(RmModel *dst, const RmModel *src, u16 slot, Vec3 origin, f32 scale)
{
    return mii_part_append(dst, src, NULL, 0, slot, NULL, v3(0.0F, 0.0F, 0.0F), origin, scale);
}

static MiiHeadProvider s_provider;
void mii_head_set_provider(MiiHeadProvider p) { s_provider = p; }
bool mii_head_provided(s32 cls, bool other, bool hair, RmModel *out) { return s_provider && s_provider(cls, other, hair, out); }
