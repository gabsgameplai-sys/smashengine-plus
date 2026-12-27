// brawl_arc.c — see brawl_arc.h.
#include "brawl_arc.h"

#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

#define ARC_HEADER 0x40u
#define ARC_CHILD 0x20u
#define MAX_OUT (256u << 20)

static u32 hdr_size(const u8 *src, u32 size, u32 *hdr)
{
    u32 n = (u32)src[1] | (u32)src[2] << 8 | (u32)src[3] << 16;
    *hdr = 4;
    if (n == 0 && size >= 8) {
        n = (u32)src[4] | (u32)src[5] << 8 | (u32)src[6] << 16 | (u32)src[7] << 24;
        *hdr = 8;
    }
    return n;
}

bool brawl_is_compressed(const u8 *src, u32 size)
{
    if (size < 8) return false;
    if (src[0] != 0x10 && src[0] != 0x11 && src[0] != 0x30) return false;
    u32 h, n = hdr_size(src, size, &h);
    return n > 0 && n <= MAX_OUT && n >= size / 16;
}

// ref: BrawlCrate Wii/Compression/LZ77.cs:Expand (extFmt = LZ11)
static bool lz77(const u8 *s, const u8 *end, u8 *d, u32 n, bool ext)
{
    u32 o = 0;
    while (o < n) {
        if (s >= end) return false;
        u8 control = *s++;
        for (int bit = 7; bit >= 0 && o < n; bit--) {
            if (!(control & (1 << bit))) {
                if (s >= end) return false;
                d[o++] = *s++;
                continue;
            }
            if (s + 2 > end) return false;
            u32 num, t = *s >> 4;
            if (!ext) num = t + 3;
            else if (t == 1) {
                if (s + 4 > end) return false;
                num = (((u32)(s[0] & 0xF) << 12) | ((u32)s[1] << 4) | (s[2] >> 4)) + 0xFF + 0xF + 3;
                s += 2;
            } else if (t == 0) {
                if (s + 3 > end) return false;
                num = (((u32)(s[0] & 0xF) << 4) | (s[1] >> 4)) + 0xF + 2;
                s += 1;
            } else num = t + 1;
            u32 disp = (((u32)(s[0] & 0xF) << 8) | s[1]) + 1;
            s += 2;
            if (disp > o) return false;
            while (num-- && o < n) { d[o] = d[o - disp]; o++; }
        }
    }
    return true;
}

// ref: BrawlCrate Wii/Compression/RunLength.cs (GBA-style RLE)
static bool rle(const u8 *s, const u8 *end, u8 *d, u32 n)
{
    u32 o = 0;
    while (o < n) {
        if (s >= end) return false;
        u8 f = *s++;
        if (f & 0x80) {
            u32 k = (u32)(f & 0x7F) + 3;
            if (s >= end) return false;
            u8 v = *s++;
            while (k-- && o < n) d[o++] = v;
        } else {
            u32 k = (u32)(f & 0x7F) + 1;
            while (k-- && o < n) {
                if (s >= end) return false;
                d[o++] = *s++;
            }
        }
    }
    return true;
}

u8 *brawl_decompress(const u8 *src, u32 size, u32 *out_size)
{
    if (!brawl_is_compressed(src, size)) return NULL;
    u32 h, n = hdr_size(src, size, &h);
    u8 *d = malloc(n);
    bool ok = src[0] == 0x30 ? rle(src + h, src + size, d, n) : lz77(src + h, src + size, d, n, src[0] == 0x11);
    if (!ok) { free(d); return NULL; }
    if (out_size) *out_size = n;
    return d;
}

// The first `want` bytes (at most) of a compressed file's contents, without expanding the rest.
static u32 decompress_prefix(const u8 *src, u32 size, u8 *out, u32 want)
{
    if (!brawl_is_compressed(src, size)) return 0;
    u32 h, n = hdr_size(src, size, &h);
    if (n < want) want = n;
    bool ok = src[0] == 0x30 ? rle(src + h, src + size, out, want) : lz77(src + h, src + size, out, want, src[0] == 0x11);
    return ok ? want : 0;
}

static void tag_of(const u8 *p, u32 n, char tag[5])
{
    memset(tag, 0, 5);
    for (u32 i = 0; i < 4 && i < n; i++) {
        if (p[i] < 0x20 || p[i] > 0x7E) break;
        tag[i] = (char)p[i];
    }
}

bool brawl_arc_parse(const u8 *file, u32 size, BrawlArc *out)
{
    memset(out, 0, sizeof *out);
    u8 *buf;
    u32 n;
    if (size >= 4 && !memcmp(file, "ARC", 4)) {
        buf = malloc(size);
        memcpy(buf, file, size);
        n = size;
    } else {
        buf = brawl_decompress(file, size, &n);
        if (!buf) return false;
        if (n < 4 || memcmp(buf, "ARC", 4)) { free(buf); return false; }
        out->was_compressed = true;
    }
    if (n < ARC_HEADER) { free(buf); return false; }
    out->buf = buf;
    out->size = n;
    memcpy(out->name, buf + 0x10, 48);
    u16 count = be_u16(buf + 6);
    out->child = calloc(count ? count : 1, sizeof *out->child);
    u32 at = ARC_HEADER;
    for (u16 i = 0; i < count; i++) {
        if (at + ARC_CHILD > n) break;
        BrawlArcChild *c = &out->child[out->nchildren++];
        const u8 *h = buf + at;
        c->type = be_s16(h);
        c->index = be_s16(h + 2);
        c->size = be_u32(h + 4);
        c->group = h[8];
        c->redirect = be_s16(h + 10);
        u32 data = at + ARC_CHILD;
        if (c->size > n - data) c->size = n - data;
        c->data = c->redirect == -1 ? buf + data : NULL;
        if (c->data) {
            if (brawl_is_compressed(c->data, c->size)) {
                // Peek at the decompressed tag: only its first four bytes are expanded.
                u8 head[4];
                u32 m = decompress_prefix(c->data, c->size, head, sizeof head);
                if (m) tag_of(head, m, c->tag);
            } else {
                tag_of(c->data, c->size, c->tag);
            }
        }
        at = (data + (c->redirect == -1 ? c->size : 0) + ARC_CHILD - 1) & ~(ARC_CHILD - 1);
    }
    return true;
}

void brawl_arc_free(BrawlArc *a)
{
    free(a->buf);
    free(a->child);
    memset(a, 0, sizeof *a);
}

const u8 *brawl_arc_child_bytes(const BrawlArc *a, u32 i, u32 *size, u8 **owned)
{
    *owned = NULL;
    for (int hops = 0; hops < 8 && i < a->nchildren && a->child[i].redirect != -1; hops++) i = (u32)a->child[i].redirect;
    if (i >= a->nchildren || !a->child[i].data) return NULL;
    const BrawlArcChild *c = &a->child[i];
    if (brawl_is_compressed(c->data, c->size)) {
        u32 m;
        u8 *d = brawl_decompress(c->data, c->size, &m);
        if (d) {
            *owned = d;
            *size = m;
            return d;
        }
    }
    *size = c->size;
    return c->data;
}

int brawl_arc_find(const BrawlArc *a, int type, int index)
{
    for (u16 i = 0; i < a->nchildren; i++)
        if (a->child[i].type == type && (index < 0 || a->child[i].index == index)) return i;
    return -1;
}
