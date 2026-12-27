// brawl_reff.c — the effect files' reader (see brawl_reff.h).
#include "brawl_reff.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gxtex.h"

u32 brf_u32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
u16 brf_u16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
f32 brf_f32(const u8 *p)
{
    u32 u = brf_u32(p);
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

// --- NW4R resource blocks ---------------------------------------------------------------------------------

typedef struct Entry { char name[64]; u32 off, size; } Entry;

// The entries of a REFF / REFT file's table. Returns the count (caller frees *out); the table's offsets are made
// absolute.
static u32 table_entries(const u8 *b, u32 size, Entry **out)
{
    *out = NULL;
    if (size < 0x30 || (brf_u16(b + 6) != 7 && brf_u16(b + 6) != 9)) return 0;
    u32 doff = brf_u32(b + 0x18);
    u32 t = 0x18 + doff;
    if (t + 8 > size) return 0;
    u32 n = brf_u16(b + t + 4);
    Entry *e = calloc(n ? n : 1, sizeof *e);
    u32 o = t + 8, ok = 0;
    for (u32 i = 0; i < n; i++) {
        if (o + 2 > size) break;
        u32 sl = brf_u16(b + o);
        if (o + 2 + sl + 8 > size) break;
        u32 cp = sl < sizeof e[ok].name ? sl : (u32)sizeof e[ok].name - 1;
        memcpy(e[ok].name, b + o + 2, cp);
        e[ok].name[cp] = 0;
        e[ok].off = t + brf_u32(b + o + 2 + sl);
        e[ok].size = brf_u32(b + o + 6 + sl);
        o += 10 + sl;
        if (e[ok].off > size || e[ok].size > size - e[ok].off) continue;
        ok++;
    }
    *out = e;
    return ok;
}

// --- curves -----------------------------------------------------------------------------------------------

// Parse the track at p (size bytes). false when it isn't a curve.
static bool curve_parse(BrfCurve *c, const u8 *p, u32 size)
{
    memset(c, 0, sizeof *c);
    if (size < 0x20 || p[0] != 0xAC) return false;
    c->hdr = p;
    c->kind = p[1], c->type = p[2], c->enable = p[3], c->proc = p[4], c->loops = p[5];
    c->seed = brf_u16(p + 6), c->frames = brf_u16(p + 8);
    u32 tk = brf_u32(p + 0xc), tr = brf_u32(p + 0x10), td = brf_u32(p + 0x14), tn = brf_u32(p + 0x18), ti = brf_u32(p + 0x1c);
    if ((u64)0x20 + tk + tr + td + tn + ti > size) return false;
    for (u32 b = 0; b < 8; b++)
        if (c->enable & (1u << b)) c->top = (u8)(b + 1);
    switch (c->type) {
    case 0: c->stride = (u32)(c->top + 13) & ~1u; break;   // 8-bit channels
    case 5: c->stride = 22; break;                         // child
    default: c->stride = 12 + 4u * c->top; break;          // floats, rotate (floats), texture
    }
    const u8 *q = p + 0x20;
    if (tk >= 4) {
        c->nkeys = brf_u16(q);
        c->keys = q + 4;
        if (4 + (u64)c->nkeys * c->stride > tk) c->nkeys = (u16)((tk - 4) / c->stride);
    }
    q += tk;
    if (tr >= 4) c->nrange = brf_u16(q), c->range = q + 4;
    q += tr;
    if (td >= 4) c->nrnd = brf_u16(q), c->rnd = q + 4;
    q += td;
    if (tn >= 4) {
        u32 n = brf_u16(q);
        // n pointer slots (relocated at load), then n { u16 len, name }
        const u8 *np = q + 4 + 4 * n, *end = q + tn;
        for (u32 i = 0; i < n && i < BRF_MAX_NAMES && np + 2 <= end; i++) {
            u32 l = brf_u16(np);
            if (np + 2 + l > end) break;
            u32 cp = l < sizeof c->names[0] ? l : (u32)sizeof c->names[0] - 1;
            memcpy(c->names[i], np + 2, cp);
            c->names[i][cp] = 0;
            c->name[i] = -1;
            c->nnames = (u8)(i + 1);
            np += 2 + l;
        }
    }
    q += tn;
    if (ti) c->info = q, c->info_size = ti;
    return true;
}

// The emitter at off in the REFF: its desc, particle parameters and tracks.
static bool emitter_parse(BrfEmitter *e, const u8 *b, u32 off, u32 size)
{
    if (size < 0x10) return false;
    const u8 *d = b + off;
    u32 hs = brf_u32(d + 4);
    if (hs < 0x140 || 8 + (u64)hs + 4 > size) return false;
    e->desc = d + 8;
    u32 p = 8 + hs;
    u32 pl = brf_u32(d + p);
    if (pl < 0x8c || p + 4 + (u64)pl + 8 > size) return false;
    e->pdesc = d + p + 4;
    e->pdesc_size = pl;
    u32 q = p + 4 + pl;
    u32 np = brf_u16(d + q), npi = brf_u16(d + q + 2);
    if (np > BRF_MAX_TRACKS || q + 4 + 8ull * np + 4 > size) return false;
    const u8 *psz = d + q + 4 + 4 * np;
    u32 q2 = q + 4 + 8 * np;
    u32 ne = brf_u16(d + q2), nei = brf_u16(d + q2 + 2);
    if (ne > BRF_MAX_TRACKS || q2 + 4 + 8ull * ne > size) return false;
    const u8 *esz = d + q2 + 4 + 4 * ne;
    u32 tp = q2 + 4 + 8 * ne;
    e->nptcl_init = (u8)npi, e->nemit_init = (u8)nei;
    for (u32 i = 0; i < np; i++) {
        u32 sz = brf_u32(psz + 4 * i);
        if (tp + (u64)sz > size || !curve_parse(&e->ptcl[e->nptcl], d + tp, sz)) {
            if (i < npi && e->nptcl_init) e->nptcl_init--;
            tp += sz;
            continue;
        }
        e->nptcl++;
        tp += sz;
    }
    for (u32 i = 0; i < ne; i++) {
        u32 sz = brf_u32(esz + 4 * i);
        if (tp + (u64)sz > size || !curve_parse(&e->emit[e->nemit], d + tp, sz)) {
            if (i < nei && e->nemit_init) e->nemit_init--;
            tp += sz;
            continue;
        }
        e->nemit++;
        tp += sz;
    }
    return true;
}

// --- textures ---------------------------------------------------------------------------------------------

static bool tex_parse(BrfTex *t, const Entry *en, const u8 *b, u32 total)
{
    memset(t, 0, sizeof *t);
    snprintf(t->name, sizeof t->name, "%s", en->name);
    // the entry's offset is the 0x20-byte image header's (its size field counts the image alone); the palette follows the image
    const u8 *h = b + en->off;
    if ((u64)en->off + 0x20 > total) return false;
    t->w = brf_u16(h + 4), t->h = brf_u16(h + 6);
    u32 isz = brf_u32(h + 8);
    t->fmt = h[0xc];
    u32 pfmt = h[0xd], pn = brf_u16(h + 0xe);
    t->mip = h[0x14], t->min_filt = h[0x15], t->mag_filt = h[0x16];
    if ((u64)en->off + 0x20 + isz > total || !t->w || !t->h) return false;
    const u8 *tlut = gxtex_indexed(t->fmt) ? b + en->off + 0x20 + isz : NULL;
    if (tlut && (u64)en->off + 0x20 + isz + 2ull * pn > total) return false;
    t->rgba = gxtex_decode(b + en->off + 0x20, isz, t->fmt, t->w, t->h, tlut, pfmt, pn);
    return t->rgba != NULL;
}

// --- file -------------------------------------------------------------------------------------------------

BrfFile *brf_load(const u8 *efls, u32 efls_size, const u8 *reff, u32 reff_size, const u8 *reft, u32 reft_size)
{
    if (!reff || reff_size < 0x30 || memcmp(reff, "REFF", 4)) return NULL;
    BrfFile *f = calloc(1, sizeof *f);
    f->reff = malloc(reff_size);
    memcpy(f->reff, reff, reff_size);
    f->reff_size = reff_size;
    f->version = brf_u16(reff + 6);
    if (reft && reft_size) {
        f->reft = malloc(reft_size);
        memcpy(f->reft, reft, reft_size);
        f->reft_size = reft_size;
    }
    if (efls && efls_size) {
        f->efls_raw = malloc(efls_size);
        memcpy(f->efls_raw, efls, efls_size);
        f->efls_size = efls_size;
    }
    Entry *en = NULL;
    u32 n = table_entries(f->reff, f->reff_size, &en);
    f->em = calloc(n ? n : 1, sizeof *f->em);
    for (u32 i = 0; i < n; i++) {
        BrfEmitter *e = &f->em[f->nem];
        memset(e, 0, sizeof *e);
        snprintf(e->name, sizeof e->name, "%s", en[i].name);
        e->tex[0] = e->tex[1] = e->tex[2] = -1;
        if (emitter_parse(e, f->reff, en[i].off, en[i].size)) f->nem++;
    }
    free(en);
    if (f->reft) {
        n = table_entries(f->reft, f->reft_size, &en);
        f->tex = calloc(n ? n : 1, sizeof *f->tex);
        for (u32 i = 0; i < n; i++) {
            if (tex_parse(&f->tex[f->ntex], &en[i], f->reft, f->reft_size)) f->ntex++;
            else free(f->tex[f->ntex].rgba), memset(&f->tex[f->ntex], 0, sizeof f->tex[0]);
        }
        free(en);
    }
    // texture names: the particle parameters' (three length-prefixed strings at +0x88) and the texture curves' name tables
    for (u32 i = 0; i < f->nem; i++) {
        BrfEmitter *e = &f->em[i];
        const u8 *np = e->pdesc + 0x88, *end = e->pdesc + e->pdesc_size;
        for (u32 k = 0; k < 3 && np + 2 <= end; k++) {
            u32 l = brf_u16(np);
            if (np + 2 + l > end) break;
            if (l > 1) {
                char nm[64];
                u32 cp = l < sizeof nm ? l : (u32)sizeof nm - 1;
                memcpy(nm, np + 2, cp);
                nm[cp] = 0;
                snprintf(e->texname[k], sizeof e->texname[k], "%s", nm);
                for (u32 t = 0; t < f->ntex; t++)
                    if (!strcmp(f->tex[t].name, nm)) e->tex[k] = (s32)t;
            }
            np += 2 + l;
        }
        for (u32 pass = 0; pass < 2; pass++) {
            BrfCurve *cs = pass ? e->emit : e->ptcl;
            for (u32 c = 0; c < (pass ? e->nemit : e->nptcl); c++) {
                for (u32 k = 0; k < cs[c].nnames; k++) {
                    cs[c].name[k] = -1;
                    if (cs[c].type == 4) {
                        for (u32 t = 0; t < f->ntex; t++)
                            if (!strcmp(f->tex[t].name, cs[c].names[k])) cs[c].name[k] = (s32)t;
                    } else if (cs[c].type == 5) {
                        for (u32 t = 0; t < f->nem; t++)
                            if (!strcmp(f->em[t].name, cs[c].names[k])) cs[c].name[k] = (s32)t;
                    }
                }
            }
        }
    }
    // the EFLS table
    if (f->efls_raw && f->efls_size >= 0x10 && !memcmp(f->efls_raw, "EFLS", 4)) {
        u32 ne = brf_u16(f->efls_raw + 4);
        if (0x10 + 16ull * ne <= f->efls_size) {
            f->efls = calloc(ne ? ne : 1, sizeof *f->efls);
            f->nefls = ne;
            for (u32 i = 0; i < ne; i++) {
                const u8 *r = f->efls_raw + 0x10 + 16 * i;
                BrfEfls *x = &f->efls[i];
                x->brres_a = (s16)brf_u16(r), x->brres_b = (s16)brf_u16(r + 2);
                u32 so = brf_u32(r + 4);
                x->emitter = -1;
                if (so && so < f->efls_size) {
                    u32 l = 0;
                    while (so + l < f->efls_size && f->efls_raw[so + l] && l < sizeof x->name - 1) l++;
                    memcpy(x->name, f->efls_raw + so, l);
                    x->name[l] = 0;
                    x->emitter = brf_find(f, x->name);
                }
                u32 ro = brf_u32(r + 8);
                if (ro && ro + 16 < f->efls_size && !memcmp(f->efls_raw + ro, "RE3D", 4)) {
                    u32 n = f->efls_raw[ro + 4];
                    for (u32 k = 0; k < n && k < 8 && ro + 16 + 16 * (k + 1) <= f->efls_size; k++) {
                        const u8 *q = f->efls_raw + ro + 16 + 16 * k;
                        u32 no = brf_u32(q), eo = brf_u32(q + 12);
                        if (ro + no >= f->efls_size || ro + eo >= f->efls_size) continue;
                        const char *node = (const char *)f->efls_raw + ro + no;
                        s32 em = brf_find(f, (const char *)f->efls_raw + ro + eo);
                        if (em < 0) continue;
                        if (!strcmp(node, "TopN")) {
                            if (x->nre3d < 4) x->re3d_em[x->nre3d++] = em;
                        } else if (x->nnode < 8 && strlen(node) < sizeof x->node[0]) {
                            snprintf(x->node[x->nnode], sizeof x->node[0], "%s", node);
                            x->node_start[x->nnode] = (u16)(brf_u32(q + 8) >> 16);
                            x->node_em[x->nnode++] = em;
                        }
                    }
                }
            }
        }
    }
    return f;
}

void brf_free(BrfFile *f)
{
    if (!f) return;
    for (u32 i = 0; i < f->ntex; i++) free(f->tex[i].rgba);
    free(f->tex);
    free(f->em);
    free(f->efls);
    free(f->reff);
    free(f->reft);
    free(f->efls_raw);
    free(f);
}

s32 brf_find(const BrfFile *f, const char *name)
{
    for (u32 i = 0; i < f->nem; i++)
        if (!strcmp(f->em[i].name, name)) return (s32)i;
    return -1;
}

void brf_link(BrfFile *f, const BrfFile *common)
{
    if (!f || !common || f == common) return;
    for (u32 i = 0; i < f->nem; i++) {
        BrfEmitter *e = &f->em[i];
        for (u32 k = 0; k < 3; k++) {
            if (e->tex[k] >= 0 || !e->texname[k][0]) continue;
            for (u32 t = 0; t < common->ntex; t++)
                if (!strcmp(common->tex[t].name, e->texname[k])) e->tex[k] = (s32)t, e->texf[k] = common;
        }
        for (u32 pass = 0; pass < 2; pass++) {
            BrfCurve *cs = pass ? e->emit : e->ptcl;
            for (u32 c = 0; c < (pass ? e->nemit : e->nptcl); c++) {
                if (cs[c].type != 4) continue;
                for (u32 k = 0; k < cs[c].nnames; k++) {
                    if (cs[c].name[k] >= 0) continue;
                    for (u32 t = 0; t < common->ntex; t++)
                        if (!strcmp(common->tex[t].name, cs[c].names[k])) cs[c].name[k] = (s32)t, cs[c].namef[k] = common;
                }
            }
        }
    }
}
