// vfx_draw.c — the visual effects' draw list (see vfx_draw.h).
#include "vfx_draw.h"

#include <stdlib.h>
#include <string.h>

#define GROW(ptr, n, cap, need, init)                                        \
    do {                                                                     \
        if ((n) + (need) > (cap)) {                                          \
            u32 c_ = (cap) ? (cap) : (init);                                 \
            while (c_ < (n) + (need)) c_ *= 2;                               \
            (ptr) = realloc((ptr), sizeof *(ptr) * c_);                      \
            (cap) = c_;                                                      \
        }                                                                    \
    } while (0)

VfxState vfx_state_default(void)
{
    VfxState s;
    memset(&s, 0, sizeof s);
    s.blend = VFX_BLEND_ALPHA;
    s.flags = VFX_ZTEST;
    s.cmp0 = VFX_CMP_ALWAYS;
    s.cmp1 = VFX_CMP_ALWAYS;
    return s;
}

void vfx_dl_free(VfxDrawList *dl)
{
    free(dl->v);
    free(dl->op);
    free(dl->parts);
    free(dl->pal);
    free(dl->tag);
    memset(dl, 0, sizeof *dl);
}

void vfx_dl_reset(VfxDrawList *dl)
{
    dl->nv = dl->nop = dl->nparts = dl->npal = 0;
    dl->quads = dl->models = 0;
    dl->ntag = 0;
}

void vfx_dl_tag(VfxDrawList *dl, const char *text)
{
    if (!dl->tagging) return;
    if (dl->ntag && dl->tag[dl->ntag - 1].nv == dl->nv && dl->tag[dl->ntag - 1].nop == dl->nop) dl->ntag--;   // (the last one drew nothing)
    GROW(dl->tag, dl->ntag, dl->captag, 1, 64);
    VfxTag *t = &dl->tag[dl->ntag++];
    t->nv = dl->nv, t->nop = dl->nop;
    strncpy(t->text, text ? text : "", sizeof t->text - 1);
    t->text[sizeof t->text - 1] = 0;
}

static bool same_state(const VfxState *a, const VfxState *b) { return !memcmp(a, b, sizeof *a); }

VfxVert *vfx_dl_tris(VfxDrawList *dl, const VfxState *st, u32 n)
{
    GROW(dl->v, dl->nv, dl->capv, n, 1024);
    VfxOp *last = dl->nop ? &dl->op[dl->nop - 1] : NULL;
    if (!last || last->kind != VFX_OP_TRIS || !same_state(&last->st, st) || last->first + last->count != dl->nv) {
        GROW(dl->op, dl->nop, dl->capop, 1, 64);
        last = &dl->op[dl->nop++];
        memset(last, 0, sizeof *last);
        last->kind = VFX_OP_TRIS;
        last->st = *st;
        last->first = dl->nv;
    }
    last->count += n;
    VfxVert *v = &dl->v[dl->nv];
    dl->nv += n;
    return v;
}

void vfx_dl_quad(VfxDrawList *dl, const VfxState *st, const f32 p[4][3], const f32 uv[4][2], const u8 prim[4][4],
                 const u8 env[4][4])
{
    static const u8 kCorner[6] = { 0, 1, 2, 0, 2, 3 };
    VfxVert *v = vfx_dl_tris(dl, st, 6);
    for (u32 i = 0; i < 6; i++) {
        u32 c = kCorner[i];
        memcpy(v[i].pos, p[c], sizeof v[i].pos);
        memcpy(v[i].uv, uv[c], sizeof v[i].uv);
        memcpy(v[i].prim, prim[c], 4);
        memcpy(v[i].env, env[c], 4);
        memset(v[i].uv2, 0, sizeof v[i].uv2), memset(v[i].uv3, 0, sizeof v[i].uv3);
    }
    dl->quads++;
}

void vfx_dl_quad3(VfxDrawList *dl, const VfxState *st, const f32 p[4][3], const f32 uv[4][2], const f32 uv2[4][2], const f32 uv3[4][2],
                  const u8 prim[4][4], const u8 env[4][4])
{
    static const u8 kCorner[6] = { 0, 1, 2, 0, 2, 3 };
    VfxVert *v = vfx_dl_tris(dl, st, 6);
    for (u32 i = 0; i < 6; i++) {
        u32 c = kCorner[i];
        memcpy(v[i].pos, p[c], sizeof v[i].pos);
        memcpy(v[i].uv, uv[c], sizeof v[i].uv);
        memcpy(v[i].uv2, uv2[c], sizeof v[i].uv2);
        memcpy(v[i].uv3, uv3[c], sizeof v[i].uv3);
        memcpy(v[i].prim, prim[c], 4);
        memcpy(v[i].env, env[c], 4);
    }
    dl->quads++;
}

void vfx_dl_quad_tev(VfxDrawList *dl, const VfxState *st, const f32 p[4][3], const f32 uv[4][2], const f32 uv2[4][2], const u8 col[4][4])
{
    static const u8 kCorner[6] = { 0, 1, 2, 0, 2, 3 };
    VfxVert *v = vfx_dl_tris(dl, st, 6);
    for (u32 i = 0; i < 6; i++) {
        u32 c = kCorner[i];
        memcpy(v[i].pos, p[c], sizeof v[i].pos);
        memcpy(v[i].uv, uv[c], sizeof v[i].uv);
        memcpy(v[i].uv2, uv2[c], sizeof v[i].uv2);
        memset(v[i].uv3, 0, sizeof v[i].uv3);
        memcpy(v[i].prim, col[0], 4), memcpy(v[i].env, col[1], 4);
        memcpy(v[i].prim2, col[2], 4), memcpy(v[i].env2, col[3], 4);
    }
    dl->quads++;
}

void vfx_dl_model(VfxDrawList *dl, void *model, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal,
                  const f32 tint[4])
{
    if (!model || !nparts) return;
    GROW(dl->op, dl->nop, dl->capop, 1, 64);
    GROW(dl->parts, dl->nparts, dl->capparts, nparts, 256);
    GROW(dl->pal, dl->npal, dl->cappal, npal, 256);
    VfxOp *o = &dl->op[dl->nop++];
    memset(o, 0, sizeof *o);
    o->kind = VFX_OP_MODEL;
    o->model = model;
    o->first = dl->nparts;
    o->count = nparts;
    o->pal_first = dl->npal;
    o->npal = npal;
    for (u32 i = 0; i < 4; i++) o->tint[i] = tint ? tint[i] : 1.0F;
    o->units = 1.0F;
    memcpy(&dl->parts[dl->nparts], parts, sizeof *parts * nparts);
    memcpy(&dl->pal[dl->npal], pal, sizeof *pal * npal);
    dl->nparts += nparts;
    dl->npal += npal;
    dl->models++;
}

// 3x4 inverse (rows, translation in column 3).
static void inv34(f32 out[3][4], const f32 m[3][4])
{
    f32 a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1],
        i = m[2][2];
    f32 A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    f32 det = a * A + b * B + c * C;
    if (det == 0.0F) det = 1.0F;
    f32 r = 1.0F / det;
    f32 inv[3][3] = {
        { A * r, -(b * i - c * h) * r, (b * f - c * e) * r },
        { B * r, (a * i - c * g) * r, -(a * f - c * d) * r },
        { C * r, -(a * h - b * g) * r, (a * e - b * d) * r },
    };
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) out[row][col] = inv[row][col];
        out[row][3] = -(inv[row][0] * m[0][3] + inv[row][1] * m[1][3] + inv[row][2] * m[2][3]);
    }
}

void vfx_view_from_gl(VfxView *v, const f32 view[16], const f32 proj[16], u32 fb_w, u32 fb_h)
{
    memset(v, 0, sizeof *v);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) v->view[r][c] = view[c * 4 + r];
    inv34(v->inv_view, v->view);
    v->eye = (Vec3){ v->inv_view[0][3], v->inv_view[1][3], v->inv_view[2][3] };
    bool ortho = proj[15] != 0.0F;
    v->proj[0] = ortho ? 1.0F : 0.0F;
    v->proj[1] = proj[0];
    v->proj[2] = ortho ? proj[12] : proj[8];
    v->proj[3] = proj[5];
    v->proj[4] = ortho ? proj[13] : proj[9];
    v->proj[5] = proj[10];
    v->proj[6] = proj[14];
    // view_proj = proj * view (column-major)
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            f32 s = 0.0F;
            for (int k = 0; k < 4; k++) s += proj[k * 4 + r] * view[c * 4 + k];
            v->view_proj[c * 4 + r] = s;
        }
    v->fb_w = fb_w;
    v->fb_h = fb_h;
}
