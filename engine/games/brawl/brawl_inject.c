// brawl_inject.c — see brawl_inject.h. Parses the mod's Gecko code list files (injects/*.GCT)
// and applies their memory writes to the loaded common moveset and a synthetic Wii block.
#include "brawl_inject.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

static bool ends_with_gct(const char *name)
{
    const size_t n = strlen(name);
    return n >= 4 && (name[n - 4] == '.') &&
           (name[n - 3] == 'g' || name[n - 3] == 'G') &&
           (name[n - 2] == 'c' || name[n - 2] == 'C') &&
           (name[n - 1] == 't' || name[n - 1] == 'T');
}

typedef struct ApplyCtx {
    BrawlInject *inj;
    DataArena *a;
    u8 *common;
    u8 *sblock;
} ApplyCtx;

static void apply_bytes(ApplyCtx *ctx, u32 addr, const u8 *data, u32 len)
{
    BrawlInject *inj = ctx->inj;
    if (!len) return;
    const u64 end = (u64)addr + len;
    if (addr >= inj->common_wii && end <= (u64)inj->common_wii + inj->common_size) {
        const u32 off = addr - inj->common_wii;
        memcpy(ctx->common + off, data, len);
        inj->ncommon++;
        return;
    }
    if (addr >= BRAWL_INJ_WII_BASE && end <= (u64)BRAWL_INJ_WII_BASE + inj->inj_size) {
        const u32 off = addr - BRAWL_INJ_WII_BASE;
        memcpy(ctx->sblock + off, data, len);
        inj->ninj++;
        return;
    }
    inj->nskip++;
}

// The script/data writes of the [Project+] C-Stick throws 2.0 block (and the C-Stick backwards fsmash fix that follows
// it) in the pack's main code list (REX_/RSBE01.GCT beside the PF/ tree). The injects/*.GCT files carry the moveset
// patches but not these: they are 04/06 direct writes to the common moveset and the synthetic block, with no PPC code.
// Only these known writes are applied; the code list's many hooks and unrelated patches stay out (the engine runs its own).
static bool main_gct_wanted(u32 addr)
{
    switch (addr) {
    case 0x80FC04B8u:   // common exit table entry for CatchWait -> 0x80548178 (C-Stick throw selector)
    case 0x80FC04BCu:   // common exit table entry for CatchAttack -> 0x80548178
    case 0x805480F0u:   // synthetic block: throw-selector argument tables and script at +0x88
    case 0x80548220u:   // synthetic block: C-Stick throw term script's argument tables and script at +0x20
    case 0x80FC1E70u:   // common CatchWait exit selector's first event -> 0x00020000
    case 0x80FC1F60u:   // common data word -> 0x00020000
    case 0x80FAF85Cu:   // common CatchWait term block -> Goto 0x80548220
    case 0x80FB2A6Cu:   // C-Stick backwards fsmash fix: scalar 0 (two words)
    case 0x80FB2A70u:
    case 0x80FC2508u:   // C-Stick backwards fsmash fix: Else term
        return true;
    default:
        return false;
    }
}

static void apply_main_gct(ApplyCtx *ctx, const u8 *b, u32 size)
{
    if (size < 8 || be_u32(b) != 0x00D0C0DEu) return;
    u32 pos = 8;
    while (pos + 8 <= size) {
        const u32 raw = be_u32(b + pos), v = be_u32(b + pos + 4);
        if (raw == 0xF0000000u) break;
        const u32 type = raw >> 24;
        const u32 addr = 0x80000000u | (raw & 0x01FFFFFFu);
        u32 step = 8;
        if (type == 0xC0 || type == 0xC2 || type == 0xC4 || type == 0xF2) step = 8u + 8u * v;   // PPC ASM block: header + v instructions
        else if (type == 0x06 || type == 0x16) step = 8u + ((v + 7u) & ~7u);                 // string write: payload padded to 8
        else if (type == 0x08 || type == 0x18) step = 16;                                    // serial write: two lines
        else if (type == 0x66 || type == 0x67) step = 8u + 8u * (raw & 0xFFFFu);             // conditional skip of the following lines
        if (step < 8 || step > size - pos) break;
        if (main_gct_wanted(addr) && type == 0x04) {
            u8 w[4];
            be_w32(w, v);
            apply_bytes(ctx, addr, w, 4);
            ctx->inj->nwrites++;
        } else if (main_gct_wanted(addr) && type == 0x06 && v <= step - 8u && v <= size - pos - 8u) {
            apply_bytes(ctx, addr, b + pos + 8, v);
            ctx->inj->nwrites++;
        }
        pos += step;
    }
}

static bool apply_file(ApplyCtx *ctx, const u8 *b, u32 size)
{
    if (size < 8) return false;
    u32 pos = 0;
    if (be_u32(b) == 0x00D0C0DEu) pos = 8;
    while (pos + 8 <= size) {
        const u32 raw = be_u32(b + pos), v = be_u32(b + pos + 4);
        if (raw == 0xF0000000u) break;
        const u32 type = raw >> 24;
        const u32 addr = 0x80000000u | (raw & 0x00FFFFFFu);
        if (type == 0x06) {
            const u32 n = v;
            pos += 8;
            if (n > size - pos) break;
            apply_bytes(ctx, addr, b + pos, n);
            ctx->inj->nwrites++;
            pos += (n + 7u) & ~7u;
            if (pos > size) break;
        } else if (type == 0x04) {
            u8 w[4];
            be_w32(w, v);
            apply_bytes(ctx, addr, w, 4);
            ctx->inj->nwrites++;
            pos += 8;
        } else if (type == 0x02) {
            const u16 val = (u16)(v & 0xFFFFu);
            const u32 count = ((v >> 16) & 0xFFFFu) + 1u;
            u8 *buf = malloc((size_t)count * 2u);
            if (!buf) return false;
            for (u32 i = 0; i < count; i++) be_w16(buf + 2 * i, val);
            apply_bytes(ctx, addr, buf, count * 2u);
            free(buf);
            ctx->inj->nwrites++;
            pos += 8;
        } else if (type == 0x00) {
            const u8 val = (u8)(v & 0xFFu);
            apply_bytes(ctx, addr, &val, 1);
            ctx->inj->nwrites++;
            pos += 8;
        } else {
            // Unsupported code type (only direct writes are used by the mod's inject files).
            ctx->inj->nskip++;
            break;
        }
    }
    return true;
}

bool brawl_inject_load(BrawlDisc *disc, DataArena *a, const BrawlMoveset *common, BrawlInject *out)
{
    memset(out, 0, sizeof *out);
    if (!disc || !a || !common) return false;
    u32 total = 0;
    brawl_disc_mod_list(disc, "injects", NULL, 0, &total);
    if (!total) return false;
    BrawlModEntry *ents = calloc(total, sizeof *ents);
    if (!ents) return false;
    const u32 got = brawl_disc_mod_list(disc, "injects", ents, total, NULL);
    u32 ngct = 0;
    for (u32 i = 0; i < got; i++)
        if (!ents[i].dir && ends_with_gct(ents[i].name)) ngct++;
    if (!ngct) {
        free(ents);
        return false;
    }

    out->inj_size = BRAWL_INJ_WII_SIZE;
    u8 *zero = calloc(1, out->inj_size);
    if (!zero) {
        free(ents);
        return false;
    }
    out->inj_data = data_arena_add(a, zero, out->inj_size);
    free(zero);
    if (!out->inj_data) {
        free(ents);
        memset(out, 0, sizeof *out);
        return false;
    }
    out->have = true;
    out->common_wii = BRAWL_COMMON_WII_BASE;
    out->common_data = common->data;
    out->common_size = common->data_size;
    out->inj_ms.data = out->inj_data;
    out->inj_ms.data_size = out->inj_size;

    ApplyCtx ctx;
    ctx.inj = out;
    ctx.a = a;
    ctx.common = data_ptr_mut(a, out->common_data);
    ctx.sblock = data_ptr_mut(a, out->inj_data);
    if (!ctx.common || !ctx.sblock) {
        free(ents);
        brawl_inject_free(out);
        return false;
    }

    for (u32 i = 0; i < got; i++) {
        if (ents[i].dir || !ends_with_gct(ents[i].name)) continue;
        char path[320];
        snprintf(path, sizeof path, "injects/%s", ents[i].name);
        u32 sz = 0;
        u8 *b = brawl_disc_read(disc, path, &sz);
        if (!b) continue;
        apply_file(&ctx, b, sz);
        free(b);
        out->nfiles++;
    }
    free(ents);

    // The mod's main code list sits beside the PF/ tree (e.g. REX_/RSBE01.GCT), outside the overlay root: read it from
    // the card root and apply only the safe script/data writes the throws need (the injects above do not carry them).
    {
        const char *pack = brawl_disc_mod_pack_dir(disc);
        char path[320];
        if (pack && *pack) snprintf(path, sizeof path, "%s/RSBE01.GCT", pack);
        else snprintf(path, sizeof path, "RSBE01.GCT");
        u32 sz = 0;
        u8 *b = brawl_disc_mod_read_root(disc, path, &sz);
        if (!b && pack && *pack) {
            snprintf(path, sizeof path, "%s/codes/RSBE01.GCT", pack);
            b = brawl_disc_mod_read_root(disc, path, &sz);
        }
        if (!b) b = brawl_disc_mod_read_root(disc, "codes/RSBE01.GCT", &sz);
        if (b) {
            const u32 before = out->nwrites;
            apply_main_gct(&ctx, b, sz);
            if (out->nwrites > before) out->nfiles++;
            free(b);
        }
    }
    return out->have;
}

void brawl_inject_free(BrawlInject *inj)
{
    if (inj) memset(inj, 0, sizeof *inj);
}

int brawl_inject_lookup(const BrawlInject *inj, u32 wii, u32 bytes, DataAddr *out)
{
    if (!inj || !inj->have || !bytes) return 0;
    if (bytes <= inj->common_size && wii >= inj->common_wii &&
        (u64)(wii - inj->common_wii) + bytes <= inj->common_size) {
        if (out) *out = inj->common_data + (wii - inj->common_wii);
        return 1;
    }
    if (bytes <= inj->inj_size && wii >= BRAWL_INJ_WII_BASE &&
        (u64)(wii - BRAWL_INJ_WII_BASE) + bytes <= inj->inj_size) {
        if (out) *out = inj->inj_data + (wii - BRAWL_INJ_WII_BASE);
        return 2;
    }
    return 0;
}
