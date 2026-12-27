// brawl_moveset.c — see brawl_moveset.h.
#include "brawl_moveset.h"

#include <stdlib.h>
#include <string.h>

#define HDR 0x20u

static char *str_at(const u8 *tab, const u8 *end, u32 off)
{
    if (tab + off >= end) return strdup("");
    const u8 *s = tab + off, *e = s;
    while (e < end && *e) e++;
    char *r = malloc((size_t)(e - s) + 1);
    memcpy(r, s, (size_t)(e - s));
    r[e - s] = 0;
    return r;
}

bool brawl_moveset_load(DataArena *a, const u8 *b, u32 size, BrawlMoveset *out)
{
    memset(out, 0, sizeof *out);
    if (size < HDR) return false;
    u32 lo = be_u32(b + 4), lc = be_u32(b + 8), sc = be_u32(b + 12), ec = be_u32(b + 16);
    const u8 *data = b + HDR, *end = b + size;
    u64 need = (u64)HDR + lo + 4ull * lc + 8ull * sc + 8ull * ec;
    if (need > size || lo & 3) return false;
    DataAddr base = data_arena_add(a, data, lo);
    if (!base) return false;
    u8 *d = data_ptr_mut(a, base);
    out->data = base;
    out->data_size = lo;
    const u8 *lk = data + lo;
    for (u32 i = 0; i < lc; i++) {
        u32 at = be_u32(lk + 4 * i);
        if (at + 4 > lo) continue;
        u32 v = be_u32(d + at);
        if (v == 0) out->nlookup_zero++;   // offset 0 is a real target (Fit<Name>.pac attributes)
        if (v < lo) be_w32(d + at, base + v);
        else out->nlookup_bad++;
        out->nlookup++;
    }
    const u8 *secs = lk + 4 * lc, *exts = secs + 8 * sc, *strs = exts + 8 * ec;
    out->nsections = sc;
    out->sec_name = calloc(sc ? sc : 1, sizeof *out->sec_name);
    out->sec_addr = calloc(sc ? sc : 1, sizeof *out->sec_addr);
    for (u32 i = 0; i < sc; i++) {
        u32 off = be_u32(secs + 8 * i);
        out->sec_addr[i] = off < lo ? base + off : 0;
        out->sec_name[i] = str_at(strs, end, be_u32(secs + 8 * i + 4));
    }
    out->nexternal = ec;
    out->ext_name = calloc(ec ? ec : 1, sizeof *out->ext_name);
    u32 cap = 0;
    for (u32 i = 0; i < ec; i++) {
        out->ext_name[i] = str_at(strs, end, be_u32(exts + 8 * i + 4));
        s32 link = (s32)be_u32(exts + 8 * i);
        for (int guard = 0; guard < 4096 && link > 0 && (u32)link + 4 <= lo; guard++) {
            if (out->nextref == cap) {
                cap = cap ? cap * 2 : 64;
                out->extref_at = realloc(out->extref_at, sizeof *out->extref_at * cap);
                out->extref_ext = realloc(out->extref_ext, sizeof *out->extref_ext * cap);
            }
            out->extref_at[out->nextref] = base + (u32)link;
            out->extref_ext[out->nextref] = i;
            out->nextref++;
            link = (s32)be_u32(data + link);   // the original (unrelocated) chain
        }
    }
    return true;
}

void brawl_moveset_free(BrawlMoveset *m)
{
    for (u32 i = 0; i < m->nsections; i++) free(m->sec_name[i]);
    for (u32 i = 0; i < m->nexternal; i++) free(m->ext_name[i]);
    free(m->sec_name);
    free(m->sec_addr);
    free(m->ext_name);
    free(m->extref_at);
    free(m->extref_ext);
    memset(m, 0, sizeof *m);
}

DataAddr brawl_moveset_section(const BrawlMoveset *m, const char *name)
{
    for (u32 i = 0; i < m->nsections; i++)
        if (!strcmp(m->sec_name[i], name)) return m->sec_addr[i];
    return 0;
}

const char *brawl_moveset_external_at(const BrawlMoveset *m, DataAddr at)
{
    for (u32 i = 0; i < m->nextref; i++)
        if (m->extref_at[i] == at) return m->ext_name[m->extref_ext[i]];
    return NULL;
}
