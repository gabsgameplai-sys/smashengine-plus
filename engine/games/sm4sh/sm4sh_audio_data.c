// sm4sh_audio_data.c — Smash 4's sound file formats (see sm4sh_audio_data.h).
#include "sm4sh_audio_data.h"

#include <stdlib.h>
#include <string.h>

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }

bool sm4sh_nus3bank_parse(const u8 *b, u32 size, Sm4shBank *out)
{
    memset(out, 0, sizeof *out);
    if (!b || size < 0x18 || memcmp(b, "NUS3", 4) || memcmp(b + 8, "BANKTOC ", 8)) return false;
    u32 tsz = le32(b + 0x10), n = le32(b + 0x14);
    if (n > 32 || 0x18 + 8 * n > size) return false;
    u32 pos = 0x14 + tsz;   // the chunks follow the TOC
    const u8 *binf = NULL, *tone = NULL;
    u32 tone_size = 0, pack = 0;
    for (u32 i = 0; i < n; i++) {
        const u8 *e = b + 0x18 + 8 * i;
        u32 csz = le32(e + 4);
        if ((u64)pos + 8 + csz > size) return false;
        if (!memcmp(e, "BINF", 4)) binf = b + pos + 8;
        else if (!memcmp(e, "TONE", 4)) tone = b + pos + 8, tone_size = csz;
        else if (!memcmp(e, "PACK", 4)) pack = pos + 8;
        pos += 8 + csz;
    }
    if (!binf || !tone || !pack || tone_size < 4) return false;
    out->file = b;
    out->size = size;
    u32 nl = binf[8];
    memcpy(out->name, binf + 9, nl < sizeof out->name - 1 ? nl : sizeof out->name - 1);
    out->id = le32(binf + ((9 + nl + 3) & ~3u));
    u32 nt = le32(tone);
    if (nt > (tone_size - 4) / 8) return false;
    out->ntones = nt;
    out->tone = calloc(nt + 1, sizeof *out->tone);
    for (u32 i = 0; i < nt; i++) {
        Sm4shTone *t = &out->tone[i];
        t->name = "";
        u32 ho = le32(tone + 4 + 8 * i), hs = le32(tone + 8 + 8 * i);
        if (hs <= 12 || (u64)ho + hs > tone_size) continue;
        const u8 *e = tone + ho, *end = tone + ho + hs;
        u32 o = 8 + ((e[7] & 0x80) ? 4 : 0);
        t->once = (e[7] & 0x80) && (le32(e + 8) & 0x200u);
        u32 ln = e[o];
        if (e + o + 1 + ln > end) continue;
        if (memchr(e + o + 1, 0, ln)) t->name = (const char *)e + o + 1;
        o += (1 + ln + 3) & ~3u;
        if (e + o + 20 > end || le32(e + o + 4) != 8) continue;
        u32 so = le32(e + o + 8), ss = le32(e + o + 12);
        if (!ss || (u64)pack + so + ss > size) continue;
        t->off = pack + so;
        t->size = ss;
        u32 v = le32(e + o + 16);
        memcpy(&t->volume_db, &v, 4);
        if (!(t->volume_db > -200.0F && t->volume_db < 40.0F)) t->volume_db = 0.0F;
        if (e + o + 28 <= end) {
            v = le32(e + o + 24);
            memcpy(&t->cents, &v, 4);
            if (!(t->cents > -4800.0F && t->cents < 4800.0F)) t->cents = 0.0F;
        }
    }
    return true;
}

void sm4sh_nus3bank_free(Sm4shBank *bk)
{
    free(bk->tone);
    memset(bk, 0, sizeof *bk);
}

bool sm4sh_labeltable_parse(const u8 *b, u32 size, Sm4shLabelTable *out)
{
    memset(out, 0, sizeof *out);
    if (!b || size < 0x10 || memcmp(b, "STB", 3)) return false;
    u32 rows = le32(b + 8), tsz = le32(b + 12);
    u32 base = 0x10 + rows * 16;
    if (rows > 1u << 16 || (u64)base > size || (u64)0x10 + tsz > size) return false;
    out->nrows = rows;
    out->bank = calloc(rows + 1, sizeof *out->bank);
    out->n = calloc(rows + 1, sizeof *out->n);
    out->first = calloc(rows + 1, sizeof *out->first);
    out->nentries = (size - base) / 4;
    out->entry = calloc(out->nentries + 1, sizeof *out->entry);
    for (u32 i = 0; i < out->nentries; i++) out->entry[i] = le32(b + base + 4 * i);
    for (u32 r = 0; r < rows; r++) {
        const u8 *p = b + 0x10 + 16 * r;
        out->bank[r] = le32(p);
        out->n[r] = le32(p + 4);
        out->first[r] = le32(p + 8) / 4;
        if (out->bank[r] == 0xFFFFFFFFu || (u64)out->first[r] + out->n[r] > out->nentries) out->n[r] = 0;
    }
    return true;
}

void sm4sh_labeltable_free(Sm4shLabelTable *t)
{
    free(t->bank);
    free(t->n);
    free(t->first);
    free(t->entry);
    memset(t, 0, sizeof *t);
}

bool sm4sh_labeltable_find(const Sm4shLabelTable *t, u32 id, u32 *bank, u32 *tone)
{
    u32 s = id >> 16, k = id & 0xFFFF;
    if (id >> 31 || s >= t->nrows || k >= t->n[s]) return false;
    u32 e = t->entry[t->first[s] + k];
    if (e == 0xFFFFFFFFu) return false;
    *bank = t->bank[s];
    *tone = e;
    return true;
}

Sm4shSeq *sm4sh_sqb_parse(const u8 *b, u32 size, u32 *n, u32 *index)
{
    *n = 0;
    if (!b || size < 0x10 || memcmp(b, "SQB", 3)) return NULL;
    u32 count = le32(b + 8), tsz = le32(b + 12);
    *index = le16(b + 6);
    u32 base = 0x10 + tsz;
    if (count > 4096 || tsz < 4 * count || base > size) return NULL;
    Sm4shSeq *s = calloc(count + 1, sizeof *s);
    for (u32 i = 0; i < count; i++) {
        u32 o = le32(b + 0x10 + 4 * i);
        if (o == 0xFFFFFFFFu || (u64)base + o + 8 > size) continue;
        const u8 *q = b + base + o;
        u32 m = le16(q + 2);
        s[i].present = true;
        for (u32 k = 0; k < m && s[i].n < SM4SH_SQB_MAX_CHOICES; k++) {
            const u8 *e = q + 8 + 16 * k;
            if (e + 16 > b + size) break;
            u16 entry = le16(e), slot = le16(e + 2);
            s[i].id[s[i].n] = entry == 0xFFFF && slot == 0xFFFF ? 0xFFFFFFFFu : (u32)slot << 16 | entry;
            s[i].weight[s[i].n] = le16(e + 6);
            s[i].n++;
        }
    }
    *n = count;
    return s;
}

u32 sm4sh_seq_pick(const Sm4shSeq *s, u32 roll)
{
    u32 total = 0;
    for (u32 i = 0; i < s->n; i++) total += s->weight[i];
    if (!total) return s->n ? s->id[0] : 0xFFFFFFFFu;
    u32 r = roll % total;
    for (u32 i = 0; i < s->n; i++) {
        if (r < s->weight[i]) return s->id[i];
        r -= s->weight[i];
    }
    return 0xFFFFFFFFu;
}
