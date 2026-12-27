// ult_xmb.c — Smash Ultimate's XMB files (ult_xmb.h).
#include "ult_xmb.h"

#include <stdlib.h>
#include <string.h>

static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }

// a NUL-terminated string at `o` inside [lo, size), else NULL
static const char *str_at(const u8 *d, u32 size, u32 lo, u32 o)
{
    if (lo > size || o > size - lo) return NULL;
    const u8 *s = d + lo + o, *e = memchr(s, 0, size - lo - o);
    return e ? (const char *)s : NULL;
}

bool ult_xmb_parse(u8 *data, u32 size, UltXmb *out)
{
    memset(out, 0, sizeof *out);
    if (!data || size < 0x2C || memcmp(data, "XMB ", 4)) return false;
    const u32 ne = rd32(data + 4), np = rd32(data + 8);
    const u32 o_e = rd32(data + 0x18), o_p = rd32(data + 0x1C), o_ns = rd32(data + 0x24), o_vs = rd32(data + 0x28);
    if (ne > 65536 || np > 1u << 20 || o_e > size || (size - o_e) / 16 < ne || o_p > size || (size - o_p) / 8 < np) return false;
    UltXmbEntry *en = calloc(ne ? ne : 1, sizeof *en);
    UltXmbProp *pr = calloc(np ? np : 1, sizeof *pr);
    if (!en || !pr) goto fail;
    for (u32 i = 0; i < np; i++) {
        pr[i].name = str_at(data, size, o_ns, rd32(data + o_p + 8 * i));
        pr[i].value = str_at(data, size, o_vs, rd32(data + o_p + 8 * i + 4));
        if (!pr[i].name || !pr[i].value) goto fail;
    }
    for (u32 i = 0; i < ne; i++) {
        const u8 *r = data + o_e + 16 * i;
        en[i].name = str_at(data, size, o_ns, rd32(r));
        en[i].count = rd16(r + 4);
        en[i].first = en[i].count ? rd16(r + 8) : 0;
        en[i].parent = (s16)rd16(r + 12);
        if (!en[i].name || en[i].first + en[i].count > np) goto fail;
    }
    out->data = data, out->nentry = ne, out->nprop = np, out->entry = en, out->prop = pr;
    return true;
fail:
    free(en);
    free(pr);
    return false;
}

void ult_xmb_free(UltXmb *x)
{
    free(x->data);
    free(x->entry);
    free(x->prop);
    memset(x, 0, sizeof *x);
}

const char *ult_xmb_get(const UltXmb *x, u32 e, const char *name)
{
    if (e >= x->nentry) return NULL;
    for (u32 k = 0; k < x->entry[e].count; k++)
        if (!strcmp(x->prop[x->entry[e].first + k].name, name)) return x->prop[x->entry[e].first + k].value;
    return NULL;
}
