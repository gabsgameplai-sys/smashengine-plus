// brawl_itemparam.c — item/ItmParam.pac's allParam block; see brawl_itemparam.h. Claim brawl.item.param-block.
#include "brawl_itemparam.h"
#include <stdlib.h>
#include <string.h>
#include "brawl_arc.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "sm_be.h"
#include "sm_sim.h"

enum { COMMON_BYTES = 16 * 4 + 8 * 4, REC_BYTES = BRAWL_ITM_NF * 4 + BRAWL_ITM_NI * 4 };

// ItmParam.pac is an ARC with one moveset-format child: header { size, lookup offset, lookup count, external count }, data from 0x20, then the lookup table, the external
// symbol table (pairs {data offset, name offset}) and the names. The symbol "allParam" points at { common block, kind table }; the table holds one pointer per itKind to
// a 0xF0-byte record (the last 16 bytes are filled at run time with the item's animParam and subParam).
// ref: itArchive::getAllParam (0x809BCFD0), itResourceModuleImpl::__ct (0x809C6FC8: +0x30 the common block, +0x34 the kind's record)
u8 *brawl_itemparam_build(const BrawlFs *fs, u32 *size)
{
    u32 n = 0;
    u8 *file = brawl_fs_read(fs, "item/ItmParam.pac", &n);
    if (!file) return NULL;
    BrawlArc arc;
    u8 *out = NULL, *owned = NULL;
    bool parsed = brawl_arc_parse(file, n, &arc);
    free(file);
    if (!parsed) return NULL;
    u32 cn = 0;
    int ci = brawl_arc_find(&arc, 1, -1);
    const u8 *c = ci >= 0 ? brawl_arc_child_bytes(&arc, (u32)ci, &cn, &owned) : NULL;
    if (c && cn > 0x40) {
        u32 lk = 0x20 + be_u32(c + 4), nl = be_u32(c + 8), ne = be_u32(c + 12);
        u32 ext = lk + 4 * nl, names = ext + 8 * ne;
        u32 all = 0;
        for (u32 i = 0; i < ne && ext + 8 * (i + 1) <= cn; i++) {
            u32 nm = names + be_u32(c + ext + 8 * i + 4);
            if (nm + 9 <= cn && !memcmp(c + nm, "allParam", 9)) all = 0x20 + be_u32(c + ext + 8 * i);
        }
        if (all && all + 8 <= cn) {
            u32 cb = 0x20 + be_u32(c + all), tb = 0x20 + be_u32(c + all + 4);
            bool ok = cb + COMMON_BYTES <= cn && tb + 4 * BRAWL_ITM_KINDS <= cn;
            for (u32 k = 0; ok && k < BRAWL_ITM_KINDS; k++) ok = 0x20u + be_u32(c + tb + 4 * k) + REC_BYTES <= cn;
            if (ok) {
                *size = 4 + COMMON_BYTES + BRAWL_ITM_KINDS * REC_BYTES;
                out = malloc(*size);
                be_w32(out, BRAWL_ITM_KINDS);
                memcpy(out + 4, c + cb, COMMON_BYTES);
                for (u32 k = 0; k < BRAWL_ITM_KINDS; k++)
                    memcpy(out + 4 + COMMON_BYTES + k * REC_BYTES, c + 0x20 + be_u32(c + tb + 4 * k), REC_BYTES);
            }
        }
    }
    free(owned);
    brawl_arc_free(&arc);
    return out;
}

static const u8 *block(const World *w)
{
    if (!w) return NULL;
    DataAddr at = world_assets(w)->game_words[SM_GAME_BRAWL][BRAWL_WORD_ITEMS];
    return at ? data_ptr(world_data(w, SM_GAME_BRAWL), at) : NULL;
}

bool brawl_itm_have(const World *w) { return block(w) != NULL; }

f32 brawl_itm_f(const World *w, s32 itkind, s32 idx, f32 dflt)
{
    const u8 *b = block(w);
    if (!b || itkind < 0 || itkind >= BRAWL_ITM_KINDS || idx < 0 || idx >= BRAWL_ITM_NF) return dflt;
    return be_f32(b + 4 + COMMON_BYTES + (u32)itkind * REC_BYTES + 4 * (u32)idx);
}

s32 brawl_itm_i(const World *w, s32 itkind, s32 idx, s32 dflt)
{
    const u8 *b = block(w);
    if (!b || itkind < 0 || itkind >= BRAWL_ITM_KINDS || idx < 0 || idx >= BRAWL_ITM_NI) return dflt;
    return be_s32(b + 4 + COMMON_BYTES + (u32)itkind * REC_BYTES + 4 * BRAWL_ITM_NF + 4 * (u32)idx);
}

s32 brawl_itm_common_i(const World *w, s32 idx, s32 dflt)
{
    const u8 *b = block(w);
    return b && idx >= 0 && idx < 8 ? be_s32(b + 4 + 16 * 4 + 4 * (u32)idx) : dflt;
}
