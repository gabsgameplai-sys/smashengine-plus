// sm4sh_efc.c — Smash 4's effect tables (see sm4sh_efc.h).
#include "sm4sh_efc.h"

#include <string.h>

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

bool sm4sh_efc_parse(const u8 *d, u32 n, Sm4shEfc *out)
{
    memset(out, 0, sizeof *out);
    if (!d || n < 0x10 || memcmp(d, "EFCF", 4)) return false;
    u32 count = (u32)d[8] << 8 | d[9], nmodels = (u32)d[10] << 8 | d[11];
    u32 nextra = (u32)d[12] << 8 | d[13];
    if ((u64)0x10 + (u64)count * 0x10 + (u64)nextra * 4 > n) return false;
    out->d = d, out->n = n, out->count = count, out->nmodels = nmodels, out->names = 0x10 + count * 0x10 + nextra * 4;
    return true;
}

Sm4shEfcEntry sm4sh_efc_entry(const Sm4shEfc *e, u32 index)
{
    Sm4shEfcEntry r = { 0, -1, NULL, 0 };
    if (!e->d || index >= e->count) return r;
    const u8 *p = e->d + 0x10 + index * 0x10;
    u32 set = be32(p + 4), model = be32(p + 8);
    r.flags = be32(p), r.set = (s32)set - 1, r.extra = be32(p + 12);
    // an entry with no set of its own plays its first extra record's (the whirlwinds' PtcCommonWhirlwind, the smart bomb's)
    const u32 first = r.extra >> 16, nx = r.extra & 0xFFFF, base = 0x10 + e->count * 0x10;
    if (r.set < 0 && first && nx && base + first * 4 <= e->names) {
        const u8 *x = e->d + base + (first - 1) * 4;
        r.set = (s32)((u32)x[2] << 8 | x[3]) - 1;
    }
    if (model && model <= e->nmodels) {
        u32 at = e->names;
        for (u32 k = 1; k < model && at < e->n; k++) {
            const u8 *z = memchr(e->d + at, 0, e->n - at);
            if (!z) return r;
            at = (u32)(z - e->d) + 1;
        }
        if (at < e->n && memchr(e->d + at, 0, e->n - at)) r.model = (const char *)e->d + at;
    }
    return r;
}
