// vfx_dump.c — see vfx_dump.h.
#include "vfx_dump.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct RecTex {
    u32 handle;
    u16 w, h;
    u8 *rgba;
} RecTex;

struct VfxDump {
    VfxGpu inner;
    RecTex *tex;
    u32 ntex, cap;
};

static u32 rec_create(void *user, const u8 *rgba, u16 w, u16 h, bool mips)
{
    VfxDump *d = user;
    u32 t = d->inner.tex_create ? d->inner.tex_create(d->inner.user, rgba, w, h, mips) : 0;
    if (!t) return 0;
    if (d->ntex == d->cap) {
        d->cap = d->cap ? d->cap * 2 : 64;
        d->tex = realloc(d->tex, d->cap * sizeof *d->tex);
    }
    RecTex *r = &d->tex[d->ntex++];
    r->handle = t, r->w = w, r->h = h;
    r->rgba = malloc((size_t)w * h * 4);
    if (r->rgba) memcpy(r->rgba, rgba, (size_t)w * h * 4);
    return t;
}

static void rec_destroy(void *user, u32 tex)
{
    VfxDump *d = user;
    for (u32 i = 0; i < d->ntex; i++)
        if (d->tex[i].handle == tex) {
            free(d->tex[i].rgba);
            d->tex[i] = d->tex[--d->ntex];
            break;
        }
    if (d->inner.tex_destroy) d->inner.tex_destroy(d->inner.user, tex);
}

static void *rec_model_create(void *user, const RmModel *rm) { VfxDump *d = user; return d->inner.model_create(d->inner.user, rm); }
static void rec_model_destroy(void *user, void *m) { VfxDump *d = user; d->inner.model_destroy(d->inner.user, m); }
static void rec_model_warm(void *user, const RmModel *rm) { VfxDump *d = user; d->inner.model_warm(d->inner.user, rm); }
static void rec_model_mat(void *user, void *m, u32 part, const RmDraw *t) { VfxDump *d = user; d->inner.model_part_material(d->inner.user, m, part, t); }

VfxDump *vfx_dump_new(const VfxGpu *inner, VfxGpu *out)
{
    VfxDump *d = calloc(1, sizeof *d);
    d->inner = *inner;
    *out = *inner;
    out->user = d;
    out->tex_create = rec_create;
    out->tex_destroy = rec_destroy;
    if (inner->model_create) out->model_create = rec_model_create;
    if (inner->model_destroy) out->model_destroy = rec_model_destroy;
    if (inner->model_warm) out->model_warm = rec_model_warm;
    if (inner->model_part_material) out->model_part_material = rec_model_mat;
    return d;
}

void vfx_dump_free(VfxDump *d)
{
    if (!d) return;
    for (u32 i = 0; i < d->ntex; i++) free(d->tex[i].rgba);
    free(d->tex);
    free(d);
}

static const RecTex *find(const VfxDump *d, u32 h)
{
    for (u32 i = 0; i < d->ntex; i++)
        if (d->tex[i].handle == h) return &d->tex[i];
    return NULL;
}

bool vfx_dump_write(VfxDump *d, const char *path, const VfxDrawList *dl, const VfxView *v)
{
    u32 ntris = 0;
    for (u32 i = 0; i < dl->nop; i++) ntris += dl->op[i].kind == VFX_OP_TRIS;
    if (!ntris) return false;
    static u32 want[3 * 4096];   // the handles the ops use (de-duplicated)
    u32 nw = 0;
    for (u32 i = 0; i < dl->nop; i++) {
        if (dl->op[i].kind != VFX_OP_TRIS) continue;
        const u32 hs[3] = { dl->op[i].st.tex, dl->op[i].st.tex2, dl->op[i].st.tex3 };
        for (int k = 0; k < 3; k++) {
            u32 h = hs[k], j = 0;
            if (!h) continue;
            while (j < nw && want[j] != h) j++;
            if (j == nw && nw < sizeof want / sizeof *want) want[nw++] = h;
        }
    }
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    const char magic[8] = { 'V', 'F', 'X', 'D', '0', '0', '0', '1' };
    u32 hdr[3] = { dl->nv, ntris, nw };
    fwrite(magic, 1, 8, f);
    fwrite(v, sizeof *v, 1, f);
    fwrite(hdr, sizeof hdr, 1, f);
    fwrite(dl->v, sizeof *dl->v, dl->nv, f);
    for (u32 i = 0; i < dl->nop; i++)
        if (dl->op[i].kind == VFX_OP_TRIS) fwrite(&dl->op[i], sizeof dl->op[i], 1, f);
    for (u32 j = 0; j < nw; j++) {
        const RecTex *t = find(d, want[j]);
        u32 th[3] = { want[j], t ? t->w : 0, t ? t->h : 0 };
        fwrite(th, sizeof th, 1, f);
        if (t && t->rgba) fwrite(t->rgba, 4, (size_t)t->w * t->h, f);
    }
    bool ok = !ferror(f);
    fclose(f);
    return ok;
}

bool vfx_replay_load(const char *path, VfxReplay *r)
{
    memset(r, 0, sizeof *r);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char magic[8];
    u32 hdr[3];
    bool ok = fread(magic, 1, 8, f) == 8 && !memcmp(magic, "VFXD0001", 8) && fread(&r->view, sizeof r->view, 1, f) == 1 &&
              fread(hdr, sizeof hdr, 1, f) == 1;
    if (!ok) goto bad;
    r->dl.nv = r->dl.capv = hdr[0];
    r->dl.nop = r->dl.capop = hdr[1];
    r->dl.v = malloc((size_t)(hdr[0] ? hdr[0] : 1) * sizeof *r->dl.v);
    r->dl.op = malloc((size_t)(hdr[1] ? hdr[1] : 1) * sizeof *r->dl.op);
    r->tex = calloc(hdr[2] ? hdr[2] : 1, sizeof *r->tex);
    if (fread(r->dl.v, sizeof *r->dl.v, hdr[0], f) != hdr[0] || fread(r->dl.op, sizeof *r->dl.op, hdr[1], f) != hdr[1]) goto bad;
    for (u32 j = 0; j < hdr[2]; j++) {
        u32 th[3];
        if (fread(th, sizeof th, 1, f) != 1) goto bad;
        VfxReplayTex *t = &r->tex[r->ntex++];
        t->handle = th[0], t->w = (u16)th[1], t->h = (u16)th[2];
        if (th[1] && th[2]) {
            t->rgba = malloc((size_t)th[1] * th[2] * 4);
            if (fread(t->rgba, 4, (size_t)th[1] * th[2], f) != (size_t)th[1] * th[2]) goto bad;
        }
    }
    fclose(f);
    return true;
bad:
    fclose(f);
    vfx_replay_free(r);
    return false;
}

void vfx_replay_free(VfxReplay *r)
{
    for (u32 i = 0; i < r->ntex; i++) free(r->tex[i].rgba);
    free(r->tex);
    free(r->dl.v);
    free(r->dl.op);
    memset(r, 0, sizeof *r);
}
