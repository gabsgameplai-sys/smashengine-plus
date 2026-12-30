// sm4sh_wua.c — see sm4sh_wua.h. Importer code: libc + libzstd (optional: without it, opening a
// .wua fails with a message).
#include "sm4sh_wua.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"
#include "sm_assets.h"   // SM_GAME_*
#include "sm_gamefile.h"
#include "sm_lock.h"

#ifdef SM4SH_HAVE_ZSTD
#include <zstd.h>
#endif

#define WUA_BLOCK 0x10000u
#define WUA_FOOTER 0x90u
#define WUA_MAGIC 0x169F52D6u
#define WUA_VERSION1 0x61BF3A01u
#define WUA_CACHE 64u   // blocks (4 MiB), direct-mapped by block index

typedef struct WuaNode { u32 name, a, b, c; } WuaNode;

struct Sm4shWua {
    FILE *f;
    char path[1024];   // (opened again by it after its drive came back: wua_rd)
    u64 fsize;
    u64 data_off, data_size;
    u8 *recs;          // raw offset records (40 bytes each)
    u64 nrecs;
    u8 *names;
    u64 names_len;
    WuaNode *tree;
    u32 nnodes;
    u8 *cache;         // WUA_CACHE blocks
    u64 cache_key[WUA_CACHE];  // block index + 1, 0 = empty
    u8 *cbuf;          // compressed block
};

static u64 be_u64(const u8 *p) { return (u64)be_u32(p) << 32 | be_u32(p + 4); }

static bool rd(FILE *f, u64 off, void *out, size_t n)
{
    return fseeko(f, (off_t)off, SEEK_SET) == 0 && fread(out, 1, n, f) == n;
}

bool sm4sh_wua_probe(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    u8 t[8];
    bool ok = fseeko(f, -8, SEEK_END) == 0 && fread(t, 1, 8, f) == 8 && be_u32(t) == WUA_VERSION1 && be_u32(t + 4) == WUA_MAGIC;
    fclose(f);
    return ok;
}

static u8 *rd_alloc(FILE *f, u64 off, u64 n)
{
    u8 *b = malloc(n ? (size_t)n : 1);
    if (n && !rd(f, off, b, (size_t)n)) { free(b); return NULL; }
    return b;
}

Sm4shWua *sm4sh_wua_open(const char *path, char *err, size_t errlen)
{
#ifndef SM4SH_HAVE_ZSTD
    (void)path;
    snprintf(err, errlen, "this build has no zstd, so .wua archives can't be read (install zstd and reconfigure)");
    return NULL;
#else
    Sm4shWua *w = calloc(1, sizeof *w);
    w->f = fopen(path, "rb");
    if (!w->f) { snprintf(err, errlen, "cannot open %s", path); free(w); return NULL; }
    snprintf(w->path, sizeof w->path, "%s", path);
    u8 ft[WUA_FOOTER];
    fseeko(w->f, 0, SEEK_END);
    u64 fsize = (u64)ftello(w->f);
    w->fsize = fsize;
    if (fsize <= WUA_FOOTER || !rd(w->f, fsize - WUA_FOOTER, ft, WUA_FOOTER) || be_u32(ft + 0x8C) != WUA_MAGIC ||
        be_u32(ft + 0x88) != WUA_VERSION1 || be_u64(ft + 0x80) != fsize) {
        snprintf(err, errlen, "not a ZArchive (.wua) file");
        goto fail;
    }
    u64 sec[6][2];
    for (int i = 0; i < 6; i++) {
        sec[i][0] = be_u64(ft + 16 * i), sec[i][1] = be_u64(ft + 16 * i + 8);
        if (sec[i][0] + sec[i][1] > fsize) { snprintf(err, errlen, "ZArchive section %d out of range", i); goto fail; }
    }
    w->data_off = sec[0][0], w->data_size = sec[0][1];
    w->nrecs = sec[1][1] / 40;
    w->names_len = sec[2][1];
    w->nnodes = (u32)(sec[3][1] / 16);
    if (!w->nrecs || sec[1][1] % 40 || !w->nnodes || sec[3][1] % 16) { snprintf(err, errlen, "ZArchive tables malformed"); goto fail; }
    w->recs = rd_alloc(w->f, sec[1][0], sec[1][1]);
    w->names = rd_alloc(w->f, sec[2][0], sec[2][1]);
    u8 *t = rd_alloc(w->f, sec[3][0], sec[3][1]);
    if (!w->recs || !w->names || !t) { free(t); snprintf(err, errlen, "ZArchive tables unreadable"); goto fail; }
    w->tree = malloc(sizeof *w->tree * w->nnodes);
    for (u32 i = 0; i < w->nnodes; i++)
        w->tree[i] = (WuaNode){ be_u32(t + 16 * i), be_u32(t + 16 * i + 4), be_u32(t + 16 * i + 8), be_u32(t + 16 * i + 12) };
    free(t);
    if (w->tree[0].name & 0x80000000u) { snprintf(err, errlen, "ZArchive root is not a directory"); goto fail; }
    w->cache = malloc((size_t)WUA_CACHE * WUA_BLOCK);
    w->cbuf = malloc(WUA_BLOCK);
    return w;
fail:
    sm4sh_wua_close(w);
    return NULL;
#endif
}

void sm4sh_wua_close(Sm4shWua *w)
{
    if (!w) return;
    if (w->f) fclose(w->f);
    free(w->recs), free(w->names), free(w->tree), free(w->cache), free(w->cbuf);
    free(w);
}

// Name of a node (not NUL-terminated): length in *len; NULL if the offset is bad.
static const char *node_name(const Sm4shWua *w, u32 node, u32 *len)
{
    u64 o = w->tree[node].name & 0x7FFFFFFFu;
    if (o == 0x7FFFFFFFu || o >= w->names_len) return NULL;
    u32 n = w->names[o] & 0x7F;
    if (w->names[o] & 0x80) {
        if (o + 1 >= w->names_len) return NULL;
        n |= (u32)w->names[o + 1] << 7;   // the writer's 15-bit form (zarchivewriter.cpp)
        o += 2;
    } else {
        o += 1;
    }
    if (o + n > w->names_len) return NULL;
    *len = n;
    return (const char *)w->names + o;
}

static bool is_file(const Sm4shWua *w, u32 node) { return (w->tree[node].name & 0x80000000u) != 0; }

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

s64 sm4sh_wua_lookup(const Sm4shWua *w, const char *path)
{
    u32 cur = 0;
    const char *p = path;
    for (;;) {
        while (*p == '/') p++;
        if (!*p) return cur;
        const char *e = p;
        while (*e && *e != '/') e++;
        u32 plen = (u32)(e - p);
        if (is_file(w, cur)) return -1;
        const WuaNode *d = &w->tree[cur];
        s64 hit = -1;
        for (u32 i = d->a; i < d->a + d->b && i < w->nnodes; i++) {
            u32 n;
            const char *nm = node_name(w, i, &n);
            if (!nm || n != plen) continue;
            u32 k = 0;
            while (k < n && lower((u8)nm[k]) == lower((u8)p[k])) k++;
            if (k == n) { hit = i; break; }
        }
        if (hit < 0) return -1;
        cur = (u32)hit;
        p = e;
    }
}

bool sm4sh_wua_is_dir(const Sm4shWua *w, u32 node) { return node < w->nnodes && !is_file(w, node); }

u64 sm4sh_wua_size(const Sm4shWua *w, u32 node)
{
    if (node >= w->nnodes || !is_file(w, node)) return 0;
    const WuaNode *e = &w->tree[node];
    return (u64)e->b | (u64)(e->c & 0xFFFF0000u) << 16;
}

u32 sm4sh_wua_count(const Sm4shWua *w, u32 dir) { return sm4sh_wua_is_dir(w, dir) ? w->tree[dir].b : 0; }

s64 sm4sh_wua_child(const Sm4shWua *w, u32 dir, u32 i, char *name, size_t namelen)
{
    if (!sm4sh_wua_is_dir(w, dir) || i >= w->tree[dir].b) return -1;
    u32 node = w->tree[dir].a + i, n;
    if (node >= w->nnodes) return -1;
    const char *nm = node_name(w, node, &n);
    if (!nm) return -1;
    if (name && namelen) snprintf(name, namelen, "%.*s", (int)n, nm);
    return node;
}

#ifdef SM4SH_HAVE_ZSTD
// A read of the archive's data: one that fails (its drive unplugged, the file moved) is a loss (sm_gamefile.h), said once; every
// two seconds at most the archive is opened again by its path, and a file of the same size that reads replaces the old one.
static bool wua_rd(Sm4shWua *w, u64 off, void *out, size_t n)
{
    if (rd(w->f, off, out, n)) {
        if (sm_gamefile_lost_now(SM_GAME_SM4SH)) sm_gamefile_found(SM_GAME_SM4SH);   // (its drive back under the same open file)
        return true;
    }
    sm_gamefile_lost(SM_GAME_SM4SH, w->path, sm_gamefile_present(w->path) ? "a read failed" : "the file is gone");
    if (!sm_gamefile_retry_due(SM_GAME_SM4SH, 2000)) return false;
    FILE *nf = fopen(w->path, "rb");
    if (!nf) return false;
    u64 sz = fseeko(nf, 0, SEEK_END) == 0 ? (u64)ftello(nf) : 0;
    if (sz != w->fsize || !rd(nf, off, out, n)) {
        fclose(nf);
        return false;
    }
    fclose(w->f);
    w->f = nf;
    sm_gamefile_found(SM_GAME_SM4SH);
    return true;
}

static const u8 *block(Sm4shWua *w, u64 bi)
{
    u32 slot = (u32)(bi % WUA_CACHE);
    u8 *out = w->cache + (size_t)slot * WUA_BLOCK;
    if (w->cache_key[slot] == bi + 1) return out;
    u64 ri = bi / 16, sub = bi % 16;
    if (ri >= w->nrecs) return NULL;
    const u8 *r = w->recs + 40 * ri;
    u64 off = be_u64(r);
    for (u64 i = 0; i < sub; i++) off += (u64)be_u16(r + 8 + 2 * i) + 1;
    u32 cs = (u32)be_u16(r + 8 + 2 * sub) + 1;
    if (off + cs > w->data_size) return NULL;
    w->cache_key[slot] = 0;
    if (cs == WUA_BLOCK) {
        if (!wua_rd(w, w->data_off + off, out, WUA_BLOCK)) return NULL;
    } else {
        if (!wua_rd(w, w->data_off + off, w->cbuf, cs)) return NULL;
        size_t got = ZSTD_decompress(out, WUA_BLOCK, w->cbuf, cs);
        if (got != WUA_BLOCK) return NULL;
    }
    w->cache_key[slot] = bi + 1;
    return out;
}
#endif

bool sm4sh_wua_read(Sm4shWua *w, u32 node, u64 off, void *out, u64 n)
{
#ifndef SM4SH_HAVE_ZSTD
    (void)w, (void)node, (void)off, (void)out, (void)n;
    return false;
#else
    if (node >= w->nnodes || !is_file(w, node)) return false;
    const WuaNode *e = &w->tree[node];
    u64 fo = (u64)e->a | (u64)(e->c & 0xFFFFu) << 32, fs = sm4sh_wua_size(w, node);
    if (off > fs || n > fs - off) return false;
    u8 *o = out;
    u64 p = fo + off;
    // The block cache, the compressed block's buffer and the file's position are shared by every reader of the archive,
    // and the app reads it from several threads at once (importer jobs, and the main thread's HUD, signs, names and
    // effects). Unguarded, two reads interleaved and handed one of them another file's bytes or a block half decoded:
    // a match's assets built from them (a fighter's motions, its params) gave T-posed or vanishing fighters and moves
    // without gravity, different from one launch to the next (playtest 2026-12-28, docs/PLAYTEST.md §16). One block
    // under the lock at a time, so a long read never holds another thread for more than a block.
    while (n) {
        sm_lock(SM_LOCK_SM4SH_WUA);
        const u8 *b = block(w, p / WUA_BLOCK);
        u64 in = p % WUA_BLOCK, k = WUA_BLOCK - in < n ? WUA_BLOCK - in : n;
        if (b) memcpy(o, b + in, (size_t)k);
        sm_unlock(SM_LOCK_SM4SH_WUA);
        if (!b) return false;
        o += k, p += k, n -= k;
    }
    return true;
#endif
}
