// brawl_fighter.c — see brawl_fighter.h.
#include "brawl_fighter.h"

#include <stdlib.h>
#include <string.h>

#include "gen/brawl_data.h"

// Sizes of header tables: each offset runs up to the next larger offset among `words`, bounded
// by `limit` (the section's own address, which follows the tables in every file seen).
static void sizes(const DataArena *a, const BrawlMoveset *ms, const u32 *raw, DataAddr *addr, u32 *size, int n,
                  DataAddr limit)
{
    for (int i = 0; i < n; i++) {
        addr[i] = brawl_moveset_contains(ms, raw[i], 1) ? raw[i] : 0;
        size[i] = 0;
    }
    for (int i = 0; i < n; i++) {
        if (!addr[i]) continue;
        DataAddr next = limit > addr[i] ? limit : ms->data + ms->data_size;
        for (int j = 0; j < n; j++)
            if (addr[j] > addr[i] && addr[j] < next) next = addr[j];
        size[i] = next - addr[i];
    }
    (void)a;
}

static bool load_archive(DataArena *a, const u8 *pac, u32 size, BrawlArc *arc, BrawlMoveset *ms)
{
    if (!brawl_arc_parse(pac, size, arc)) return false;
    if (arc->nchildren == 0 || arc->child[0].type != 1) { brawl_arc_free(arc); return false; }
    u8 *owned;
    u32 n;
    const u8 *b = brawl_arc_child_bytes(arc, 0, &n, &owned);
    bool ok = b && brawl_moveset_load(a, b, n, ms);
    free(owned);
    if (!ok) brawl_arc_free(arc);
    return ok;
}

bool brawl_fighter_load(DataArena *a, const u8 *pac, u32 size, BrawlFighterData *out)
{
    memset(out, 0, sizeof *out);
    if (!load_archive(a, pac, size, &out->arc, &out->ms)) return false;
    out->data = brawl_moveset_section(&out->ms, "data");
    if (!out->data || !brawl_moveset_contains(&out->ms, out->data, 4 * BRAWL_FTDATA_WORDS)) {
        brawl_fighter_free(out);
        return false;
    }
    const u8 *h = data_ptr(a, out->data);
    for (int i = 0; i < BRAWL_FTDATA_WORDS; i++) out->hdr_raw[i] = be_u32(h + 4 * i);
    // Only words 0..26 are offsets (brawllib_rs get_sizes); 27.. are flags/unknown values.
    sizes(a, &out->ms, out->hdr_raw, out->hdr, out->hdr_size, 27, out->data);
    for (int t = 0; t < 4; t++) {
        DataAddr v = be_u32(h + 4 * (31 + t));
        out->sub_tab[t] = brawl_moveset_contains(&out->ms, v, 4) ? v : 0;
    }
    out->nsubactions = out->hdr_size[BRAWL_FTDATA_SUBACTION_MAIN / 4] / 4;
    out->nactions = out->hdr_size[BRAWL_FTDATA_ENTRY_ACTIONS / 4] / 4;
    return true;
}

void brawl_fighter_free(BrawlFighterData *f)
{
    brawl_moveset_free(&f->ms);
    brawl_arc_free(&f->arc);
}

DataAddr brawl_fighter_attrs(const BrawlFighterData *f) { return f->hdr[BRAWL_FTDATA_ATTRIBUTES / 4]; }
DataAddr brawl_fighter_sse_attrs(const BrawlFighterData *f) { return f->hdr[BRAWL_FTDATA_SSE_ATTRIBUTES / 4]; }

static DataAddr table_word(const DataArena *a, const BrawlMoveset *ms, DataAddr tab, u32 i)
{
    if (!tab || !brawl_moveset_contains(ms, tab + 4 * i, 4)) return 0;
    u32 v = be_u32(data_ptr(a, tab + 4 * i));
    return brawl_moveset_contains(ms, v, 4) ? v : 0;
}

DataAddr brawl_subaction_flags(const DataArena *a, const BrawlFighterData *f, u32 i)
{
    (void)a;
    DataAddr t = f->hdr[BRAWL_FTDATA_SUBACTION_FLAGS / 4];
    if (!t || (i + 1) * 8 > f->hdr_size[BRAWL_FTDATA_SUBACTION_FLAGS / 4]) return 0;
    return t + 8 * i;
}

const char *brawl_subaction_anim(const DataArena *a, const BrawlFighterData *f, u32 i)
{
    DataAddr e = brawl_subaction_flags(a, f, i);
    if (!e) return "";
    u32 s = be_u32(data_ptr(a, e) + 4);
    return brawl_moveset_contains(&f->ms, s, 1) ? (const char *)data_ptr(a, s) : "";
}

DataAddr brawl_subaction_script(const DataArena *a, const BrawlFighterData *f, u32 i, int thread)
{
    static const int k[4] = { BRAWL_FTDATA_SUBACTION_MAIN, BRAWL_FTDATA_SUBACTION_GFX, BRAWL_FTDATA_SUBACTION_SFX,
                              BRAWL_FTDATA_SUBACTION_OTHER };
    if (i >= f->nsubactions || thread < 0 || thread > 3) return 0;
    DataAddr tab = f->use_sub ? f->sub_tab[thread] : f->hdr[k[thread] / 4];
    return table_word(a, &f->ms, tab, i);
}

DataAddr brawl_action_script(const DataArena *a, const BrawlFighterData *f, u32 i, bool exit)
{
    if (i >= f->nactions) return 0;
    return table_word(a, &f->ms, f->hdr[(exit ? BRAWL_FTDATA_EXIT_ACTIONS : BRAWL_FTDATA_ENTRY_ACTIONS) / 4], i);
}

bool brawl_common_load(DataArena *a, const u8 *pac, u32 size, BrawlCommonData *out)
{
    memset(out, 0, sizeof *out);
    if (!load_archive(a, pac, size, &out->arc, &out->ms)) return false;
    out->common = brawl_moveset_section(&out->ms, "dataCommon");
    if (!out->common || !brawl_moveset_contains(&out->ms, out->common, 4 * 22)) {
        brawl_common_free(out);
        return false;
    }
    // The header is 23 words in vanilla Fighter.pac (it ends where the lookup table starts);
    // brawllib_rs reads 26.
    const u8 *h = data_ptr(a, out->common);
    u32 raw[26] = { 0 };
    out->nhdr = (out->ms.data + out->ms.data_size - out->common) / 4;
    if (out->nhdr > 26) out->nhdr = 26;
    for (u32 i = 0; i < out->nhdr; i++) raw[i] = be_u32(h + 4 * i);
    sizes(a, &out->ms, raw, out->hdr, out->hdr_size, (int)out->nhdr, out->common);
    out->nactions = out->hdr_size[BRAWL_FTCOMMON_ENTRY_ACTIONS / 4] / 4;
    return true;
}

void brawl_common_free(BrawlCommonData *c)
{
    brawl_moveset_free(&c->ms);
    brawl_arc_free(&c->arc);
}

DataAddr brawl_common_action_script(const DataArena *a, const BrawlCommonData *c, u32 i, bool exit)
{
    if (i >= c->nactions) return 0;
    return table_word(a, &c->ms, c->hdr[(exit ? BRAWL_FTCOMMON_EXIT_ACTIONS : BRAWL_FTCOMMON_ENTRY_ACTIONS) / 4], i);
}

u32 brawl_fighter_hurtboxes(const DataArena *a, const BrawlFighterData *f, DataAddr *out, u32 max)
{
    DataAddr misc = f->hdr[BRAWL_FTDATA_MISC / 4];
    if (!misc || !brawl_moveset_contains(&f->ms, misc + 0x0C, 8)) return 0;
    DataAddr list = be_u32(data_ptr(a, misc + 0x0C));
    u32 n = be_u32(data_ptr(a, misc + 0x10));
    u32 k = 0;
    for (u32 i = 0; i < n && k < max; i++)
        if (brawl_moveset_contains(&f->ms, list + 0x20 * i, 0x20)) out[k++] = list + 0x20 * i;
    return k;
}
