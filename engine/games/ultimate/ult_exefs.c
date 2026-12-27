// ult_exefs.c — tables read from the user's own extracted executable at run time (ult_exefs.h). The NSO's segments are LZ4 blocks;
// only the part of the read-only segment up to the table is decompressed. Nothing read here is written anywhere.
#include "ult_exefs.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_fighter.h"
#include "ult_hash.h"

// 13.0.2's curl-noise table (claim ult.vfx.curl-noise): main+0x4474004, 32^3 cells of three bytes. Its effect library's initialiser
// (main 13.0.2 sub_98c50) points the field's table object at it with the side 32; the curl field (sub_98450, nearest cell; sub_98930
// trilinear) reads it.
enum { CURL_N = 32, CURL_BYTES = CURL_N * CURL_N * CURL_N * 3 };
static const uint32_t kCurlAddr = 0x4474004u, kCurlCrc = 0xB9CEC5A0u;

// One LZ4 block (the NSO segment format) into dst, stopping once dn bytes are out. Returns the bytes written (0 on a bad block).
static size_t lz4_block(const uint8_t *src, size_t sn, uint8_t *dst, size_t dn)
{
    size_t i = 0, o = 0;
    while (i < sn && o < dn) {
        const uint8_t tok = src[i++];
        size_t lit = tok >> 4;
        if (lit == 15) {
            uint8_t b;
            do {
                if (i >= sn) return 0;
                lit += b = src[i++];
            } while (b == 255);
        }
        if (lit > sn - i) return 0;
        const size_t cp = lit < dn - o ? lit : dn - o;
        memcpy(dst + o, src + i, cp);
        o += cp, i += lit;
        if (o >= dn || i >= sn) break;   // (the last sequence is literals only)
        if (sn - i < 2) return 0;
        const size_t off = (size_t)src[i] | (size_t)src[i + 1] << 8;
        i += 2;
        size_t ml = tok & 15u;
        if (ml == 15) {
            uint8_t b;
            do {
                if (i >= sn) return 0;
                ml += b = src[i++];
            } while (b == 255);
        }
        ml += 4;
        if (!off || off > o) return 0;
        for (size_t k = 0; k < ml && o < dn; k++, o++) dst[o] = dst[o - off];
    }
    return o;
}

static uint32_t rd32le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// The bytes [addr, addr + n) of the module image an NSO at `path` loads, from its read-only segment. False when it is not an NSO or the
// range is not in that segment.
static bool nso_rodata(const char *path, uint32_t addr, uint8_t *out, size_t n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t h[0x100];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "NSO0", 4);
    const uint32_t flags = ok ? rd32le(h + 0x0C) : 0, foff = ok ? rd32le(h + 0x20) : 0, moff = ok ? rd32le(h + 0x24) : 0,
                   size = ok ? rd32le(h + 0x28) : 0, csize = ok ? rd32le(h + 0x64) : 0;
    ok = ok && addr >= moff && (uint64_t)addr - moff + n <= size && csize > 0 && csize < (256u << 20);
    uint8_t *c = ok ? malloc(csize) : NULL;
    ok = c && fseek(f, (long)foff, SEEK_SET) == 0 && fread(c, 1, csize, f) == csize;
    fclose(f);
    if (ok) {
        const size_t need = (size_t)(addr - moff) + n;
        if (flags & 2u) {   // (bit 1: the read-only segment is compressed)
            uint8_t *d = malloc(need);
            ok = d && lz4_block(c, csize, d, need) == need;
            if (ok) memcpy(out, d + (addr - moff), n);
            free(d);
        } else {
            ok = need <= csize;
            if (ok) memcpy(out, c + (addr - moff), n);
        }
    }
    free(c);
    return ok;
}

// The executable's path: $SM_ULT_EXEFS, else beside the loader's data.arc. Tries each candidate until `take` accepts one.
static bool find_main(bool (*take)(const char *path, void *u), void *u)
{
    char p[1100];
    const char *e = getenv("SM_ULT_EXEFS");
    if (e && e[0]) {
        static const char *const kIn[] = { "%s", "%s/main", "%s/exefs/main" };
        for (int i = 0; i < 3; i++) {
            snprintf(p, sizeof p, kIn[i], e);
            if (take(p, u)) return true;
        }
    }
    const char *arc = ult_loader_arc_path();
    if (arc && arc[0]) {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s", arc);
        char *s = strrchr(dir, '/');
        if (s) *s = 0;
        else snprintf(dir, sizeof dir, ".");
        static const char *const kNear[] = { "%s/exefs/main", "%s/../exefs/main", "%s/main" };
        for (int i = 0; i < 3; i++) {
            snprintf(p, sizeof p, kNear[i], dir);
            if (take(p, u)) return true;
        }
    }
    return false;
}

static bool take_curl(const char *path, void *u)
{
    return nso_rodata(path, kCurlAddr, u, CURL_BYTES) && ult_crc32(u, CURL_BYTES) == kCurlCrc;
}

const int8_t *ult_exefs_curl_table(uint32_t *n)
{
    static int8_t *tab;
    static int state;   // 0 not tried, 1 loaded, 2 none
    if (!state) {
        tab = malloc(CURL_BYTES);
        state = tab && find_main(take_curl, tab) ? 1 : 2;
        if (state == 2) {
            free(tab), tab = NULL;
            const char *arc = ult_loader_arc_path(), *e = getenv("SM_ULT_EXEFS");
            if (!(arc && arc[0]) && !(e && e[0])) state = 0;   // (asked before the loader opened the game: try again later)
            if (getenv("SM_ULTFX_DBG")) fprintf(stderr, "ult_exefs: no 13.0.2 executable found: the curl-noise field is not evaluated\n");
        }
    }
    if (n) *n = tab ? CURL_N : 0;
    return tab;
}
