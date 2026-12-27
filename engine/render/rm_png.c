// rm_png.c — see rm_png.h.
#include "rm_png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "sm_cache.h"   // sm_cache_mkdirs

static u32 crc_tab[256];
static bool crc_ready;

static void crc_init(void)
{
    for (u32 n = 0; n < 256; n++) {
        u32 c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_tab[n] = c;
    }
    crc_ready = true;
}

static u32 crc(u32 c, const u8 *b, size_t n)
{
    c ^= 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = crc_tab[(c ^ b[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

static void chunk(FILE *f, const char *type, const u8 *data, u32 n)
{
    u8 h[8];
    be32(h, n);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    if (n) fwrite(data, 1, n, f);
    be32(h, crc(crc(0, (const u8 *)type, 4), data, n));
    fwrite(h, 1, 4, f);
}

bool rm_write_png(const char *path, const u8 *rgba, u32 w, u32 h)
{
    if (!crc_ready) crc_init();
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    static const u8 sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    fwrite(sig, 1, 8, f);
    u8 ihdr[13];
    be32(ihdr, w);
    be32(ihdr + 4, h);
    ihdr[8] = 8, ihdr[9] = 6, ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, 13);
    size_t raw_n = (size_t)h * (w * 4 + 1);
    u8 *raw = malloc(raw_n);
    for (u32 y = 0; y < h; y++) {
        raw[y * (w * 4 + 1)] = 0;
        memcpy(raw + y * (w * 4 + 1) + 1, rgba + (size_t)y * w * 4, (size_t)w * 4);
    }
    size_t nblk = (raw_n + 65534) / 65535, zn = 2 + raw_n + nblk * 5 + 4;
    u8 *z = malloc(zn), *p = z;
    *p++ = 0x78, *p++ = 0x01;
    u32 a = 1, b = 0;
    for (size_t i = 0; i < raw_n; i++) a = (a + raw[i]) % 65521, b = (b + a) % 65521;
    for (size_t o = 0; o < raw_n; o += 65535) {
        u32 n = (u32)(raw_n - o < 65535 ? raw_n - o : 65535);
        *p++ = (o + n >= raw_n) ? 1 : 0;
        *p++ = (u8)n, *p++ = (u8)(n >> 8), *p++ = (u8)~n, *p++ = (u8)(~n >> 8);
        memcpy(p, raw + o, n);
        p += n;
    }
    be32(p, (b << 16) | a);
    p += 4;
    chunk(f, "IDAT", z, (u32)(p - z));
    chunk(f, "IEND", NULL, 0);
    free(raw);
    free(z);
    fclose(f);
    return true;
}

void rm_mkdirs(const char *d) { sm_cache_mkdirs(d); }
