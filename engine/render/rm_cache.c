// rm_cache.c — see rm_cache.h. Render-side importer I/O, no GPU calls.
#include "rm_cache.h"


#include <stdlib.h>
#include <string.h>

#define RMDL_MAGIC 0x4C444D52u   // "RMDL"
#define RIMG_MAGIC 0x474D4952u   // "RIMG": the pixels as they are
#define RIMZ_MAGIC 0x5A4D4952u   // "RIMZ": the pixels after a horizontal delta per channel, deflated (rm_cache_image's entries)
#ifdef RM_ZLIB
#include <zlib.h>
#endif

static void put_raw(SmWriter *w, const void *p, size_t n) { if (n) sm_put_bytes(w, p, n); }

// A heap array of n elements read raw (n may be 0: a 1-element zeroed allocation).
static void *get_raw(SmReader *r, u32 n, size_t elem)
{
    if (r->bad || (u64)n * elem > r->len - r->pos) {
        r->bad = true;
        return NULL;
    }
    void *p = calloc(n ? n : 1, elem);
    sm_get_bytes(r, p, (size_t)n * elem);
    return p;
}

void rm_model_save(SmWriter *w, const RmModel *m)
{
    sm_put_u32(w, m->nv);
    sm_put_u32(w, m->nd);
    sm_put_u32(w, m->nt);
    sm_put_u32(w, m->np);
    const f32 b[6] = { m->bmin.x, m->bmin.y, m->bmin.z, m->bmax.x, m->bmax.y, m->bmax.z };
    for (int i = 0; i < 6; i++) sm_put_f32(w, b[i]);
    put_raw(w, m->v, sizeof *m->v * m->nv);
    put_raw(w, m->d, sizeof *m->d * m->nd);
    put_raw(w, m->p, sizeof *m->p * m->np);
    for (u32 i = 0; i < m->nt; i++) {
        const RmTexture *t = &m->t[i];
        sm_put_u16(w, t->w);
        sm_put_u16(w, t->h);
        sm_put_u32(w, t->key);
        sm_put_u8(w, t->rgba != NULL);
        sm_put_u8(w, (u8)rm_texture_levels(t));
        if (t->rgba) put_raw(w, t->rgba, rm_chain_bytes(t->w, t->h, rm_texture_levels(t)));
    }
}

bool rm_model_load(SmReader *r, RmModel *m)
{
    rm_init(m);
    m->nv = m->capv = sm_get_u32(r);
    m->nd = m->capd = sm_get_u32(r);
    m->nt = sm_get_u32(r);
    m->np = m->capp = sm_get_u32(r);
    f32 b[6];
    for (int i = 0; i < 6; i++) b[i] = sm_get_f32(r);
    m->bmin = (Vec3){ b[0], b[1], b[2] };
    m->bmax = (Vec3){ b[3], b[4], b[5] };
    m->v = get_raw(r, m->nv, sizeof *m->v);
    m->d = get_raw(r, m->nd, sizeof *m->d);
    m->p = get_raw(r, m->np, sizeof *m->p);
    u32 nt = m->nt;
    m->nt = 0;
    if (!r->bad && nt <= (r->len - r->pos) / 10) {
        m->t = calloc(nt ? nt : 1, sizeof *m->t);
        m->capt = nt;
        for (u32 i = 0; i < nt && !r->bad; i++) {
            RmTexture *t = &m->t[m->nt++];
            t->w = sm_get_u16(r);
            t->h = sm_get_u16(r);
            t->key = sm_get_u32(r);
            const bool has = sm_get_u8(r) != 0;
            u32 lv = sm_get_u8(r);
            if (!lv || lv > rm_max_levels(t->w, t->h)) r->bad = true, lv = 1;
            t->levels = (u8)lv;
            if (has) t->rgba = get_raw(r, (u32)(rm_chain_bytes(t->w, t->h, lv) / 4), 4);
        }
    } else {
        r->bad = true;
    }
    // Ranges the mesh pass trusts.
    for (u32 i = 0; i < m->nd && !r->bad; i++) {
        const RmDraw *d = &m->d[i];
        if ((u64)d->first + d->count > m->nv) r->bad = true;
        for (int k = 0; k < RM_MAPS; k++)
            if (d->tex[k] < -1 || d->tex[k] >= (s32)m->nt) r->bad = true;
    }
    for (u32 i = 0; i < m->np && !r->bad; i++)
        if ((u64)m->p[i].first_draw + m->p[i].ndraws > m->nd) r->bad = true;
    if (r->bad) {
        rm_free(m);
        return false;
    }
    return true;
}

void rm_image_save(SmWriter *w, const RmImage *im)
{
    sm_put_u16(w, im->w);
    sm_put_u16(w, im->h);
    put_raw(w, im->rgba, (size_t)im->w * im->h * 4);
}

bool rm_image_load(SmReader *r, RmImage *im)
{
    memset(im, 0, sizeof *im);
    im->w = sm_get_u16(r);
    im->h = sm_get_u16(r);
    im->rgba = get_raw(r, (u32)im->w * im->h, 4);
    if (r->bad) {
        rm_image_free(im);
        return false;
    }
    return true;
}


// --- get-or-build ------------------------------------------------------------------------------------

static SmCacheKey layout_key(const SmCacheKey *k)
{
    SmCacheKey kk = *k;
    kk.source = sm_cache_mix(k->source, RM_CACHE_LAYOUT);
    return kk;
}

typedef struct ModelBuild { RmModelBuildFn fn; void *user; } ModelBuild;

typedef struct ImageBuild { RmImageBuildFn fn; void *user; } ImageBuild;

#ifdef RM_ZLIB
// An image entry's payload compressed: the UI art is decoded RGBA (Ultimate's renders ~10 MB each), mostly flat runs and
// gradients, which a per-channel horizontal delta and deflate shrink to a fraction; inflating is about as quick as reading
// the raw bytes back.
static bool image_save_z(SmWriter *w, const RmImage *im)
{
    const size_t n = (size_t)im->w * im->h * 4;
    u8 *d = malloc(n ? n : 1);
    if (!d) return false;
    for (u32 y = 0; y < im->h; y++) {
        const u8 *row = im->rgba + (size_t)y * im->w * 4;
        u8 *o = d + (size_t)y * im->w * 4;
        for (u32 x = 0; x < (u32)im->w * 4; x++) o[x] = (u8)(row[x] - (x >= 4 ? row[x - 4] : 0));
    }
    uLongf cap = compressBound((uLong)n);
    u8 *z = malloc(cap ? cap : 1);
    const bool ok = z && compress2(z, &cap, d, (uLong)n, 5) == Z_OK;
    if (ok) {
        sm_put_u32(w, RIMZ_MAGIC);
        sm_put_u16(w, im->w);
        sm_put_u16(w, im->h);
        sm_put_u32(w, (u32)cap);
        sm_put_bytes(w, z, cap);
    }
    free(z), free(d);
    return ok;
}

static bool image_load_z(SmReader *r, RmImage *im)
{
    memset(im, 0, sizeof *im);
    im->w = sm_get_u16(r);
    im->h = sm_get_u16(r);
    const u32 zn = sm_get_u32(r);
    if (r->bad || zn > r->len - r->pos) return false;
    const size_t n = (size_t)im->w * im->h * 4;
    u8 *px = malloc(n ? n : 1);
    uLongf got = (uLongf)n;
    if (!px || uncompress(px, &got, r->p + r->pos, zn) != Z_OK || got != n) {
        free(px);
        return false;
    }
    r->pos += zn;
    for (u32 y = 0; y < im->h; y++) {
        u8 *row = px + (size_t)y * im->w * 4;
        for (u32 x = 4; x < (u32)im->w * 4; x++) row[x] = (u8)(row[x] + row[x - 4]);
    }
    im->rgba = px;
    return true;
}
#endif

static bool build_image(void *user, SmWriter *w, char *err, size_t errlen)
{
    ImageBuild *b = user;
    RmImage im;
    memset(&im, 0, sizeof im);
    if (!b->fn(b->user, &im) || !im.rgba) {
        rm_image_free(&im);
        snprintf(err, errlen, "image import failed");
        return false;
    }
#ifdef RM_ZLIB
    if (image_save_z(w, &im)) {
        rm_image_free(&im);
        return true;
    }
    w->len = 0;   // (compression failed: the raw form, which the reader takes too)
#endif
    sm_put_u32(w, RIMG_MAGIC);
    rm_image_save(w, &im);
    rm_image_free(&im);
    return true;
}

bool rm_cache_image(const SmCacheKey *k, RmImageBuildFn build, void *user, RmImage *out, bool *hit)
{
    memset(out, 0, sizeof *out);
    SmCacheKey kk = layout_key(k);
#ifdef RM_ZLIB
    kk.source = sm_cache_mix(kk.source, RIMZ_MAGIC);   // (the compressed entries under their own key: each image is made once more, compressed)
#endif
    ImageBuild b = { build, user };
    char err[128];
    for (int attempt = 0; attempt < 2; attempt++) {
        u8 *bytes = NULL;
        size_t n = 0;
        bool h = sm_cache_get(&kk, &bytes, &n);
        if (!h) {   // built and stored as the item's only copy: the one it replaces (older inputs, format or art code) goes (sm_cache_put_sole)
            SmWriter w = { 0 };
            if (!build_image(&b, &w, err, sizeof err)) {
                free(w.buf);
                return false;
            }
            sm_cache_put_sole(&kk, w.buf, w.len, NULL);
            bytes = w.buf, n = w.len;
        }
        SmReader r = { bytes, n, 0, false };
        const u32 magic = sm_get_u32(&r);
        bool ok = false;
        if (magic == RIMG_MAGIC) ok = rm_image_load(&r, out) && r.pos == r.len;
#ifdef RM_ZLIB
        else if (magic == RIMZ_MAGIC) ok = image_load_z(&r, out) && r.pos == r.len;
#endif
        free(bytes);
        if (ok) {
            if (hit) *hit = h;
            return true;
        }
        rm_image_free(out);
        sm_cache_remove(&kk);
    }
    return false;
}
