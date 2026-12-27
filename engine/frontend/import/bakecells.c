// bakecells.c — see bakecells.h.
#include "bakecells.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define BAKECELLS_MAGIC 0x43424D53u   // "SMBC"

static u64 mix(u64 h, u64 v) { return sm_hash64(&v, sizeof v, h ^ 0x42414B4543454C4Cull); }
static u64 mixf(u64 h, f32 v)
{
    u32 b;
    memcpy(&b, &v, sizeof b);
    return mix(h, b);
}
static u64 mixs(u64 h, const char *s) { return sm_hash64(s ? s : "", s ? strlen(s) : 0, h ^ 0x5354520000000000ull); }

u64 bakecells_bake_id(const SmCacheKey *k)
{
    u64 h = mixs(0x62616b65ull, k->game);
    h = mixs(h, k->kind);
    h = mixs(h, k->item);
    return mix(mix(h, k->source), k->version);
}

u64 bakecells_rules_hash(const SkRule *r, s32 n)
{
    if (!r || n <= 0) return 0;
    u64 h = mix(0x72756c6573ull, (u64)n);
    for (s32 i = 0; i < n; i++) {   // (field by field: the struct's padding isn't part of a rule)
        h = mix(mix(h, r[i].targets), r[i].exclude);
        h = mix(h, (u64)r[i].skin_to_body << 16 | (u64)r[i].mode << 8 | (u64)r[i].keep_shading);
        for (int k = 0; k < 3; k++) h = mixf(h, r[i].lab[k]);
    }
    return h ? h : 1;
}

u64 bakecells_key(const BakeCellInputs *in)
{
    u64 h = mix(mix(0x63656c6c73ull, BAKECELLS_VERSION), in->bake);
    h = mix(h, (u64)in->what << 48 | (u64)in->w << 24 | in->h);
    const BakeSpec *s = in->spec;
    if (s) {
        h = mix(h, s->sil_outline);
        if (in->what == BAKECELL_CELL || in->what == BAKECELL_POP) {   // the crop (bakeport_cell_rect's inputs beside the bake's own rects)
            h = mix(h, (u64)s->anchor << 8 | (u64)s->has_head);
            h = mixf(mixf(mixf(h, s->zoom), s->off[0]), s->off[1]);
            if (s->has_head)
                for (int k = 0; k < 4; k++) h = mixf(h, s->head[k]);
            h = mixf(mixf(mixf(h, s->crop_zoom), s->crop_off[0]), s->crop_off[1]);
            for (int k = 0; k < 6 && bake_spec_expands(s); k++)   // (the picture holds what the edge expansion reaches: bake_cell_window)
                if (s->expand[k] > 0.0F) h = mixf(mix(h, (u64)k + 1), s->expand[k]);
            if (bake_spec_has_popout(s)) {   // (the pop-out: its window, and the pop-out picture's pixels)
                h = mix(h, 0x706f706f7574ull);
                for (int k = 0; k < s->npop; k++) h = sm_hash64(s->pop[k], strlen(s->pop[k]), h);
                for (int k = 0; k < s->npop_add; k++) h = sm_hash64(s->pop_add[k], strlen(s->pop_add[k]), h ^ 0x61);
                for (int k = 0; k < s->npop_rem; k++) h = sm_hash64(s->pop_rem[k], strlen(s->pop_rem[k]), h ^ 0x72);
            }
            if (in->tilt != 10.0F) h = mixf(mix(h, 0x74696c7432ull), in->tilt);
            if (in->aspect > 0.0F && (in->aspect < 0.8749F || in->aspect > 0.8751F)) h = mixf(mix(h, 0x61737063ull), in->aspect);   // (a tuned aspect: other crops)   // (the rows' tilt; 10, the old one, keeps the old keys; "tilt2": the top edge's tie at 0 broken to the left, bake_expand_geom)
        }
    }
    h = mix(h, (u64)(in->light + 1));
    if (in->light == BAKE_LIGHT_GAME) h = mix(h, in->game_light);
    h = mix(h, in->look);
    h = mix(h, in->themed ? in->rules : 0);   // (themed without rules: costume 0 as it is, the same picture)
    return h ? h : 1;
}

u64 bakecells_missing_key(u64 bake)
{
    u64 h = mix(mix(0x6d697373ull, BAKECELLS_VERSION), bake);
    return h ? h : 1;
}

void bakecells_init(BakeCells *c) { memset(c, 0, sizeof *c); }

void bakecells_free(BakeCells *c)
{
    for (s32 i = 0; i < c->n; i++) free(c->e[i].z);
    free(c->e);
    memset(c, 0, sizeof *c);
}

static void put_u64(SmWriter *w, u64 v) { sm_put_u32(w, (u32)v), sm_put_u32(w, (u32)(v >> 32)); }
static u64 get_u64(SmReader *r)
{
    u64 lo = sm_get_u32(r);
    return lo | (u64)sm_get_u32(r) << 32;
}

static void put_meta(SmWriter *w, const BakeCellMeta *m)
{
    sm_put_u32(w, m->bake_w), sm_put_u32(w, m->bake_h);
    for (int i = 0; i < 16; i++) sm_put_f32(w, m->view[i]);
    for (int i = 0; i < 16; i++) sm_put_f32(w, m->proj[i]);
    for (int i = 0; i < 4; i++) sm_put_f32(w, m->head[i]);
    for (int i = 0; i < 4; i++) sm_put_f32(w, m->body[i]);
    sm_put_f32(w, m->feet_x);
    for (int i = 0; i < 4; i++) sm_put_f32(w, m->cell[i]);
    for (int i = 0; i < 4; i++) sm_put_f32(w, m->pop[i]);
    sm_put_u8(w, m->head_method);
    sm_put_str(w, m->pose);
    put_u64(w, m->bake_stamp);
}

static void get_meta(SmReader *r, BakeCellMeta *m)
{
    m->bake_w = sm_get_u32(r), m->bake_h = sm_get_u32(r);
    for (int i = 0; i < 16; i++) m->view[i] = sm_get_f32(r);
    for (int i = 0; i < 16; i++) m->proj[i] = sm_get_f32(r);
    for (int i = 0; i < 4; i++) m->head[i] = sm_get_f32(r);
    for (int i = 0; i < 4; i++) m->body[i] = sm_get_f32(r);
    m->feet_x = sm_get_f32(r);
    for (int i = 0; i < 4; i++) m->cell[i] = sm_get_f32(r);
    for (int i = 0; i < 4; i++) m->pop[i] = sm_get_f32(r);
    m->head_method = sm_get_u8(r);
    char *s = sm_get_str(r);
    snprintf(m->pose, sizeof m->pose, "%s", s ? s : "");
    free(s);
    m->bake_stamp = get_u64(r);
}

static bool grow(BakeCells *c)
{
    if (c->n < c->cap) return true;
    s32 cap = c->cap ? c->cap * 2 : 256;
    BakeCell *e = realloc(c->e, sizeof *e * (size_t)cap);
    if (!e) return false;
    c->e = e, c->cap = cap;
    return true;
}

bool bakecells_parse(BakeCells *c, const u8 *p, size_t n)
{
    bakecells_init(c);
    SmReader r = { p, n, 0, false };
    if (sm_get_u32(&r) != BAKECELLS_MAGIC || sm_get_u32(&r) != BAKECELLS_VERSION) return false;
    u32 count = sm_get_u32(&r);
    u32 newest = 0;
    for (u32 i = 0; i < count && !r.bad; i++) {
        BakeCell e;
        memset(&e, 0, sizeof e);
        e.key = get_u64(&r), e.slot = get_u64(&r), e.used = get_u64(&r);
        e.w = sm_get_u32(&r), e.h = sm_get_u32(&r);
        get_meta(&r, &e.meta);
        e.zlen = sm_get_u32(&r);
        if (r.bad || e.w > 4096 || e.h > 4096 || e.zlen > r.len - r.pos || (e.w && !e.zlen)) {
            r.bad = true;
            break;
        }
        if (e.zlen) {
            e.z = malloc(e.zlen);
            if (!e.z || !grow(c)) {
                free(e.z);
                r.bad = true;
                break;
            }
            sm_get_bytes(&r, e.z, e.zlen);
        } else if (!grow(c)) {
            r.bad = true;
            break;
        }
        c->e[c->n++] = e;
        c->bytes += e.zlen;
        if ((u32)(e.used >> 32) > newest) newest = (u32)(e.used >> 32);
    }
    if (r.bad) {
        bakecells_free(c);
        return false;
    }
    c->run = newest + 1;
    return true;
}

void bakecells_write(const BakeCells *c, SmWriter *w)
{
    sm_put_u32(w, BAKECELLS_MAGIC);
    sm_put_u32(w, BAKECELLS_VERSION);
    sm_put_u32(w, (u32)c->n);
    for (s32 i = 0; i < c->n; i++) {
        const BakeCell *e = &c->e[i];
        put_u64(w, e->key), put_u64(w, e->slot), put_u64(w, e->used);
        sm_put_u32(w, e->w), sm_put_u32(w, e->h);
        put_meta(w, &e->meta);
        sm_put_u32(w, e->zlen);
        sm_put_bytes(w, e->z, e->zlen);
    }
}

static const SmCacheKey kPack = { "ui", "bakecells", "cells", 1, BAKECELLS_VERSION };

bool bakecells_load(BakeCells *c)
{
    bakecells_init(c);
    u8 *b = NULL;
    size_t n = 0;
    if (!sm_cache_get(&kPack, &b, &n)) {
        c->run = 1;
        return false;
    }
    bool ok = bakecells_parse(c, b, n);
    free(b);
    if (!ok) c->run = 1;
    return ok;
}

bool bakecells_save(const BakeCells *c)
{
    SmWriter w = { 0 };
    bakecells_write(c, &w);
    bool ok = sm_cache_put(&kPack, w.buf, w.len);
    free(w.buf);
    return ok;
}

s32 bakecells_find(const BakeCells *c, u64 key)
{
    for (s32 i = 0; i < c->n; i++)
        if (c->e[i].key == key) return i;
    return -1;
}

void bakecells_touch(BakeCells *c, s32 i)
{
    if (i >= 0 && i < c->n) c->e[i].used = (u64)c->run << 32 | ++c->seq;
}

// Each row's bytes as differences from the pixel before (bakeport's layers' filter), then deflated.
bool bakecells_encode(const u8 *px, u32 w, u32 h, u8 **z, u32 *zlen)
{
    *z = NULL, *zlen = 0;
    const size_t n = (size_t)w * h * 4;
    if (!n) return false;
    u8 *d = malloc(n);
    if (!d) return false;
    for (u32 y = 0; y < h; y++) {
        const u8 *row = px + (size_t)y * w * 4;
        u8 *o = d + (size_t)y * w * 4;
        for (u32 x = 0; x < w * 4; x++) o[x] = (u8)(row[x] - (x >= 4 ? row[x - 4] : 0));
    }
    uLongf cap = compressBound((uLong)n);
    u8 *out = malloc(cap);
    bool ok = out && compress2(out, &cap, d, (uLong)n, 6) == Z_OK;
    free(d);
    if (!ok) {
        free(out);
        return false;
    }
    u8 *shrunk = realloc(out, cap);
    *z = shrunk ? shrunk : out, *zlen = (u32)cap;
    return true;
}

bool bakecells_decode(const BakeCell *e, u8 *px)
{
    const size_t n = (size_t)e->w * e->h * 4;
    if (!n || !e->z) return false;
    uLongf got = (uLongf)n;
    if (uncompress(px, &got, e->z, e->zlen) != Z_OK || got != n) return false;
    for (u32 y = 0; y < e->h; y++) {
        u8 *row = px + (size_t)y * e->w * 4;
        for (u32 x = 4; x < e->w * 4; x++) row[x] = (u8)(row[x] + row[x - 4]);
    }
    return true;
}

static void drop(BakeCells *c, s32 i)
{
    c->bytes -= c->e[i].zlen;
    free(c->e[i].z);
    c->e[i] = c->e[--c->n];
}

void bakecells_put(BakeCells *c, BakeCell *e)
{
    bakecells_remove(c, e->key);
    if (!grow(c)) {
        free(e->z);
        e->z = NULL;
        return;
    }
    e->used = (u64)c->run << 32 | ++c->seq;
    c->e[c->n++] = *e;
    c->bytes += e->zlen;
    e->z = NULL;
    // the slot's oldest past BAKECELLS_PER_SLOT
    for (;;) {
        s32 k = 0, old = -1;
        for (s32 i = 0; i < c->n; i++) {
            if (c->e[i].slot != e->slot) continue;
            k++;
            if (old < 0 || c->e[i].used < c->e[old].used) old = i;
        }
        if (k <= BAKECELLS_PER_SLOT || old < 0) break;
        drop(c, old);
    }
    // the pack's least recently used past BAKECELLS_MAX
    while (c->bytes > BAKECELLS_MAX && c->n > 1) {
        s32 old = 0;
        for (s32 i = 1; i < c->n; i++)
            if (c->e[i].used < c->e[old].used) old = i;
        drop(c, old);
    }
}

bool bakecells_remove(BakeCells *c, u64 key)
{
    s32 i = bakecells_find(c, key);
    if (i < 0) return false;
    drop(c, i);
    return true;
}
