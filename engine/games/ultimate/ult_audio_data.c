// ult_audio_data.c — Ultimate's sound file formats (see ult_audio_data.h).
#include "ult_audio_data.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }

bool ult_nus3audio_parse(const u8 *b, u32 size, UltNus3Audio *out)
{
    memset(out, 0, sizeof *out);
    if (!b || size < 0x14 || memcmp(b, "NUS3", 4) || memcmp(b + 8, "AUDIINDX", 8)) return false;
    u32 o = 20, n = 0;
    const u8 *nmof = NULL, *adof = NULL;
    u32 nmof_size = 0, adof_size = 0;
    // AUDIINDX's payload, then chunks {4cc, u32 size, payload} up to PACK
    u32 isz = le32(b + 16);
    if (o + isz > size || isz < 4) return false;
    n = le32(b + o);
    o += isz;
    while (o + 8 <= size) {
        const u8 *c = b + o;
        u32 csz = le32(c + 4);
        if (o + 8 + (u64)csz > size) break;
        if (!memcmp(c, "NMOF", 4)) nmof = c + 8, nmof_size = csz;
        else if (!memcmp(c, "ADOF", 4)) adof = c + 8, adof_size = csz;
        if (!memcmp(c, "PACK", 4)) break;
        o += 8 + csz;
    }
    if (!adof || !n || adof_size < 8 * n || n > 1u << 16) return false;
    out->n = n;
    out->file = b;
    out->size = size;
    out->off = calloc(n, sizeof *out->off);
    out->len = calloc(n, sizeof *out->len);
    out->name = calloc(n, sizeof *out->name);
    for (u32 i = 0; i < n; i++) {
        u32 eo = le32(adof + 8 * i), el = le32(adof + 8 * i + 4);
        if ((u64)eo + el > size) eo = el = 0;
        out->off[i] = eo;
        out->len[i] = el;
        out->name[i] = "";
        if (nmof && nmof_size >= 4 * (i + 1)) {
            u32 no = le32(nmof + 4 * i);
            if (no < size && memchr(b + no, 0, size - no)) out->name[i] = (const char *)b + no;
        }
    }
    return true;
}

void ult_nus3audio_free(UltNus3Audio *a)
{
    free(a->off);
    free(a->len);
    free((void *)a->name);
    memset(a, 0, sizeof *a);
}

// The TONE chunk's data of a .nus3bank, NULL if none.
static const u8 *nus3bank_tone(const u8 *b, u32 size, u32 *tsz)
{
    if (!b || size < 0x18 || memcmp(b, "NUS3", 4) || memcmp(b + 8, "BANKTOC ", 8)) return NULL;
    const u32 nc = le32(b + 0x14);
    u64 o = 0x18 + (u64)nc * 8;
    const u8 *tone = NULL;
    for (u32 k = 0; k < nc && 0x20 + (u64)k * 8 <= size; k++) {
        const u32 csz = le32(b + 0x1C + k * 8);
        if (o + 8 + csz > size) return NULL;
        if (!memcmp(b + o, "TONE", 4)) tone = b + o + 8, *tsz = csz;
        o += 8 + (u64)csz;
    }
    return tone && *tsz >= 4 ? tone : NULL;
}

bool ult_nus3bank_tree(const u8 *b, u32 size, UltToneTree *out)
{
    memset(out, 0, sizeof *out);
    u32 tsz = 0;
    const u8 *tone = nus3bank_tone(b, size, &tsz);
    if (!tone) return false;
    const u32 n = le32(tone);
    if (!n || n > 1u << 16 || 4 + (u64)n * 8 > tsz) return false;
    out->n = n;
    out->kind = calloc(n, 1);
    out->first = calloc(n, sizeof *out->first);
    out->nchild = calloc(n, 1);
    u32 cap = 0;
    for (u32 pass = 0; pass < 2; pass++) {   // count, then fill
        u32 k = 0;
        for (u32 i = 0; i < n; i++) {
            const u32 to = le32(tone + 4 + i * 8), ts = le32(tone + 8 + i * 8);
            if (ts < 0x10 || (u64)to + ts > tsz) continue;
            const u8 *e = tone + to;
            if (e[7] & 0x80) continue;   // a stream (its name at +0x0C)
            const u32 nl = e[8];
            const u32 q = (9 + nl + 3) & ~3u;
            if (q + 16 > ts) continue;
            const u32 kind = le32(e + q), csz = le32(e + q + 4);
            if (kind != ULT_TONE_LAYERED && kind != ULT_TONE_RANDOM) continue;
            const u32 m = kind == ULT_TONE_LAYERED ? le32(e + q + 12) : le32(e + q + 8);
            if (!m || m > 255 || csz != 8 + 16 * m || q + 8 + (u64)csz > ts) continue;
            if (pass) {
                out->kind[i] = (u8)kind;
                out->first[i] = k;
                out->nchild[i] = (u8)m;
                for (u32 j = 0; j < m; j++) {
                    const u8 *c = e + q + 16 + 16 * j;
                    const u32 t = le32(c + 12);
                    out->child[k + j] = (u16)(t < n ? t : 0xFFFF);
                    out->weight[k + j] = (u16)(kind == ULT_TONE_RANDOM ? le32(c + 8) : 1);
                }
            }
            k += m;
        }
        if (!pass) {
            cap = k;
            out->child = calloc(cap ? cap : 1, sizeof *out->child);
            out->weight = calloc(cap ? cap : 1, sizeof *out->weight);
        }
    }
    return true;
}

void ult_tonetree_free(UltToneTree *t)
{
    free(t->kind);
    free(t->first);
    free(t->nchild);
    free(t->child);
    free(t->weight);
    memset(t, 0, sizeof *t);
}

static u32 tonetree_walk(const UltToneTree *t, u32 tone, u32 roll, u32 depth, u32 *out, u32 got, u32 cap)
{
    if (got >= cap || tone >= t->n) return got;
    if (!t->kind[tone] || depth >= 4) {
        out[got++] = tone;
        return got;
    }
    const u32 f = t->first[tone], m = t->nchild[tone];
    if (t->kind[tone] == ULT_TONE_LAYERED) {
        for (u32 j = 0; j < m; j++)
            if (t->child[f + j] != 0xFFFF) got = tonetree_walk(t, t->child[f + j], roll * 2654435761u + j + 1, depth + 1, out, got, cap);
        return got;
    }
    u32 total = 0;
    for (u32 j = 0; j < m; j++) total += t->weight[f + j];
    u32 r = total ? roll % total : 0, pick = 0;
    for (u32 j = 0; j < m; j++) {
        if (r < t->weight[f + j]) {
            pick = j;
            break;
        }
        r -= t->weight[f + j];
    }
    if (t->child[f + pick] == 0xFFFF) return got;
    return tonetree_walk(t, t->child[f + pick], roll * 2246822519u + 0x9E3779B9u, depth + 1, out, got, cap);
}

u32 ult_tonetree_resolve(const UltToneTree *t, u32 tone, u32 roll, u32 *out, u32 cap)
{
    if (t && t->n && tone >= t->n) return 0;
    if (!t || !t->n) {
        if (!cap) return 0;
        out[0] = tone;
        return 1;
    }
    return tonetree_walk(t, tone, roll, 0, out, 0, cap);
}

u32 ult_nus3bank_volumes(const u8 *b, u32 size, u64 *hash, f32 *db, u32 cap)
{
    u32 tsz = 0;
    const u8 *tone = nus3bank_tone(b, size, &tsz);
    if (!tone) return 0;
    const u32 n = le32(tone);
    u32 got = 0;
    for (u32 i = 0; i < n && got < cap && 4 + (u64)i * 8 + 8 <= tsz; i++) {
        const u32 to = le32(tone + 4 + i * 8), ts = le32(tone + 8 + i * 8);
        if (ts < 0x20 || (u64)to + ts > tsz) continue;   // (an empty slot)
        const u8 *e = tone + to;
        const u32 nl = e[0x0C];
        const u32 v = ((0x0D + nl + 3) & ~3u) + 16;
        if (!nl || v + 4 > ts || e[0x0D + nl - 1]) continue;
        u64 h = 0;
        {   // hash40 of the name (crc32 | length << 32)
            u32 c = 0xFFFFFFFFu;
            for (u32 j = 0; j + 1 < nl; j++) {
                c ^= e[0x0D + j];
                for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1)));
            }
            h = (u64)(nl - 1) << 32 | (c ^ 0xFFFFFFFFu);
        }
        u32 w = le32(e + v);
        f32 f;
        memcpy(&f, &w, 4);
        hash[got] = h, db[got] = f;
        got++;
    }
    return got;
}

u32 ult_nus3bank_params(const u8 *b, u32 size, UltToneParam *out, u32 n)
{
    memset(out, 0, (size_t)n * sizeof *out);
    u32 tsz = 0;
    const u8 *tone = nus3bank_tone(b, size, &tsz);
    if (!tone) return 0;
    const u32 nt = le32(tone);
    for (u32 i = 0; i < nt && i < n && 4 + (u64)i * 8 + 8 <= tsz; i++) {
        const u32 to = le32(tone + 4 + i * 8), ts = le32(tone + 8 + i * 8);
        if (ts < 0x20 || (u64)to + ts > tsz) continue;   // (an empty slot)
        const u8 *e = tone + to;
        if (!(e[7] & 0x80)) continue;                    // (a container: its children carry the parameters)
        const u32 nl = e[0x0C];
        const u32 v = ((0x0D + nl + 3) & ~3u) + 16;
        if (!nl || v + 40 > ts || e[0x0D + nl - 1]) continue;
        f32 db, cents;
        u32 w = le32(e + v);
        memcpy(&db, &w, 4);
        w = le32(e + v + 8);
        memcpy(&cents, &w, 4);
        const u32 at = le32(e + v + 32), rel = le32(e + v + 36);
        if (!isfinite(db) || db <= -60.0F || db >= 24.0F || !isfinite(cents) || cents < -2400.0F || cents > 2400.0F || at > 10000 || rel > 10000) continue;
        out[i] = (UltToneParam){ db, cents, (u16)at, (u16)rel, 1 };
    }
    return nt;
}

bool ult_tonelabel_parse(const u8 *b, u32 size, UltToneLabel *out)
{
    memset(out, 0, sizeof *out);
    if (!b || size < 8) return false;
    u32 n = le32(b + 4);
    if (8 + (u64)n * 8 > size) return false;
    out->n = n;
    out->hash = calloc(n + 1, sizeof *out->hash);
    out->index = calloc(n + 1, sizeof *out->index);
    for (u32 i = 0; i < n; i++) {
        const u8 *e = b + 8 + 8 * i;
        out->hash[i] = (u64)e[4] << 32 | le32(e);
        out->index[i] = le16(e + 5);
    }
    // sorted by hash40 as the game searches it; sort anyway (a modded file needn't be)
    for (u32 i = 1; i < n; i++)
        for (u32 j = i; j > 0 && out->hash[j - 1] > out->hash[j]; j--) {
            u64 h = out->hash[j];
            out->hash[j] = out->hash[j - 1], out->hash[j - 1] = h;
            u16 x = out->index[j];
            out->index[j] = out->index[j - 1], out->index[j - 1] = x;
        }
    return true;
}

void ult_tonelabel_free(UltToneLabel *t)
{
    free(t->hash);
    free(t->index);
    memset(t, 0, sizeof *t);
}

s32 ult_tonelabel_find(const UltToneLabel *t, u64 h)
{
    u32 lo = 0, hi = t->n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (t->hash[mid] < h) lo = mid + 1;
        else hi = mid;
    }
    return lo < t->n && t->hash[lo] == h ? (s32)t->index[lo] : -1;
}

s32 ult_sqb_parse(const u8 *b, u32 size, UltSeq **seqs, u32 *nseqs)
{
    if (!b || size < 0x0C || memcmp(b, "SQB", 3)) return -1;
    u32 count = le16(b + 6), table = le32(b + 8);
    u32 base = 0x0C + table;
    if (table < 4 * count || base > size) return -1;
    UltSeq *s = realloc(*seqs, sizeof *s * (*nseqs + count + 1));
    if (!s) return -1;
    *seqs = s;
    s32 added = 0;
    for (u32 i = 0; i < count; i++) {
        u32 o = base + le32(b + 0x0C + 4 * i);
        if (o + 16 > size) continue;
        UltSeq *q = &s[*nseqs];
        memset(q, 0, sizeof *q);
        q->hash = (u64)(le32(b + o + 4) & 0xFF) << 32 | le32(b + o);
        u32 n = le16(b + o + 10);
        for (u32 k = 0; k < n && q->n < ULT_SQB_MAX_CHOICES; k++) {
            u32 e = o + 16 + 20 * k;
            if (e + 20 > size) break;
            q->choice[q->n] = (u64)(le32(b + e + 4) & 0xFF) << 32 | le32(b + e);
            q->weight[q->n] = le16(b + e + 10);
            q->n++;
        }
        (*nseqs)++;
        added++;
    }
    return added;
}

u64 ult_seq_pick(const UltSeq *s, u32 roll)
{
    u32 total = 0;
    for (u32 i = 0; i < s->n; i++) total += s->weight[i];
    if (!total) return s->n ? s->choice[0] : 0;
    u32 r = roll % total;
    for (u32 i = 0; i < s->n; i++) {
        if (r < s->weight[i]) return s->choice[i];
        r -= s->weight[i];
    }
    return 0;
}

bool ult_opus_head(const u8 *e, u32 size, UltOpusHead *out)
{
    memset(out, 0, sizeof *out);
    if (!e || size < 0x24 || memcmp(e, "OPUS", 4)) return false;
    out->samples = be_u32(e + 0x08);
    out->channels = be_u32(e + 0x0C);
    out->rate = be_u32(e + 0x10);
    out->loop_start = be_u32(e + 0x14);
    out->loop_end = be_u32(e + 0x18);
    out->loop = out->loop_end > out->loop_start;
    u32 h = be_u32(e + 0x20);
    if ((u64)h + 0x20 > size || le32(e + h) != 0x80000001u) return false;
    u32 ch = e[h + 0x09], rate = le32(e + h + 0x0C), data = h + le32(e + h + 0x10);
    out->preskip = le16(e + h + 0x1C);
    if (ch) out->channels = ch;
    if (rate) out->rate = rate;
    if ((u64)data + 8 > size || le32(e + data) != 0x80000004u) return false;
    out->data = data + 8;
    out->data_size = le32(e + data + 4);
    if ((u64)out->data + out->data_size > size) out->data_size = size - out->data;
    return out->channels >= 1 && out->channels <= 2 && out->rate;
}
