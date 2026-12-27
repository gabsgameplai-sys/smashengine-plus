// covertag.c — see covertag.h. ID3v2.3 / v2.4 (id3.org's "ID3 tag version 2.4.0 - Main Structure" and "- Native Frames", section 4.14
// "Attached picture"), v2.2's PIC; FLAC's METADATA_BLOCK_PICTURE (xiph.org's FLAC format, "METADATA_BLOCK_PICTURE").
#include "covertag.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 syncsafe(const u8 *p) { return (u32)(p[0] & 0x7F) << 21 | (u32)(p[1] & 0x7F) << 14 | (u32)(p[2] & 0x7F) << 7 | (p[3] & 0x7F); }

// An encoded string's end (its terminator's last byte + 1) from `p`, in [p, e): one zero byte for Latin-1 and UTF-8, two aligned for UTF-16.
static const u8 *str_end(const u8 *p, const u8 *e, u8 enc)
{
    if (enc == 1 || enc == 2) {
        for (; p + 1 < e; p += 2)
            if (!p[0] && !p[1]) return p + 2;
        return NULL;
    }
    for (; p < e; p++)
        if (!*p) return p + 1;
    return NULL;
}

static bool id3_find(const u8 *b, size_t n, size_t *off, size_t *len)
{
    if (n < 10 || memcmp(b, "ID3", 3)) return false;
    const u8 ver = b[3], flags = b[5];
    if (ver < 2 || ver > 4 || (flags & 0x80)) return false;   // (an unsynchronised tag: not read)
    size_t end = 10 + (size_t)syncsafe(b + 6);
    if (end > n) end = n;
    size_t p = 10;
    if (ver >= 3 && (flags & 0x40) && p + 4 <= end) p += ver == 4 ? syncsafe(b + p) : 4 + be32(b + p);   // (the extended header)
    bool found = false;
    while (p < end) {
        const size_t hdr = ver == 2 ? 6 : 10;
        if (p + hdr > end || !b[p]) break;   // (the padding)
        const u8 *f = b + p;
        const size_t sz = ver == 2 ? ((size_t)f[3] << 16 | (size_t)f[4] << 8 | f[5]) : ver == 4 ? syncsafe(f + 4) : be32(f + 4);
        if (p + hdr + sz > end) break;
        const bool pic = ver == 2 ? !memcmp(f, "PIC", 3) : !memcmp(f, "APIC", 4);
        const bool packed = ver >= 3 && (f[9] & (ver == 4 ? 0x0F : 0xC0));   // (compressed, encrypted, unsynchronised or with a data length: skipped)
        if (pic && !packed && sz > 4) {
            const u8 *d = f + hdr, *e = d + sz;
            const u8 enc = d[0];
            const u8 *q = ver == 2 ? d + 4 : str_end(d + 1, e, 0);   // (v2.2: a 3-letter format; else a MIME type)
            if (q && q < e) {
                const u8 type = *q++;
                q = str_end(q, e, enc);   // (the description)
                if (q && q < e && (!found || type == 3)) {
                    *off = (size_t)(q - b), *len = (size_t)(e - q), found = true;
                    if (type == 3) return true;
                }
            }
        }
        p += hdr + sz;
    }
    return found;
}

static bool flac_find(const u8 *b, size_t n, size_t *off, size_t *len)
{
    if (n < 8 || memcmp(b, "fLaC", 4)) return false;
    bool found = false;
    for (size_t p = 4; p + 4 <= n;) {
        const u8 h = b[p];
        const size_t sz = (size_t)b[p + 1] << 16 | (size_t)b[p + 2] << 8 | b[p + 3];
        const size_t d = p + 4;
        if (d + sz > n) break;
        if ((h & 0x7F) == 6 && sz >= 32) {   // PICTURE: type, MIME, description, size and colours, the data
            const u32 type = be32(b + d);
            size_t q = d + 4;
            const u32 ml = be32(b + q);
            q += 4 + ml;
            if (q + 4 <= d + sz) {
                const u32 dl = be32(b + q);
                q += 4 + dl + 16;
                if (q + 4 <= d + sz) {
                    const u32 il = be32(b + q);
                    q += 4;
                    if (il && q + il <= d + sz && (!found || type == 3)) {
                        *off = q, *len = il, found = true;
                        if (type == 3) return true;
                    }
                }
            }
        }
        if (h & 0x80) break;   // (the last block)
        p = d + sz;
    }
    return found;
}

bool covertag_find(const u8 *b, size_t n, size_t *off, size_t *len)
{
    if (!b) return false;
    return id3_find(b, n, off, len) || flac_find(b, n, off, len);
}

u8 *covertag_read(const char *path, size_t *len)
{
    *len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    u8 h[10];
    size_t want = 0;
    if (fread(h, 1, sizeof h, f) == sizeof h) {
        if (!memcmp(h, "ID3", 3)) want = 10 + (size_t)syncsafe(h + 6);
        else if (!memcmp(h, "fLaC", 4)) {   // the metadata blocks' total: walked by their headers
            long p = 4;
            for (s32 k = 0; k < 128; k++) {
                u8 bh[4];
                if (fseek(f, p, SEEK_SET) || fread(bh, 1, 4, f) != 4) break;
                p += 4 + (long)((size_t)bh[1] << 16 | (size_t)bh[2] << 8 | bh[3]);
                if (bh[0] & 0x80) break;
            }
            want = (size_t)p;
        }
    }
    u8 *b = want > 10 && want <= COVERTAG_MAX_BYTES ? malloc(want) : NULL;
    size_t got = 0;
    if (b && !fseek(f, 0, SEEK_SET)) got = fread(b, 1, want, f);
    fclose(f);
    size_t off = 0, n = 0;
    u8 *out = NULL;
    if (b && covertag_find(b, got, &off, &n) && (out = malloc(n))) memcpy(out, b + off, n), *len = n;
    free(b);
    return out;
}
