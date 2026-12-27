// sm4sh_fs.c — see sm4sh_fs.h. Importer code: libc + zlib.
#include "sm4sh_fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>


typedef struct LsEnt { u32 crc, off, size; u16 dt; } LsEnt;

enum { SRC_NONE, SRC_LS, SRC_PATCH_PACK, SRC_PATCH_FILE };

typedef struct RfEnt {
    char *path;          // under data/
    u32 off, csize, size, flags;
    s32 pack;            // SRC_LS: index into ls; SRC_PATCH_PACK: index into the patchlist
    u8 src;
} RfEnt;

typedef struct PatchEnt {
    char *raw;           // as listed: "data/fighter/mario/script/packed", "data/stage/.../x.lvd"
    char *path;          // with "packed" removed (Sm4shExplorer PatchListFile): "data/fighter/mario/script/"
    bool packed;
} PatchEnt;

struct Sm4shFs {
    Sm4shDisc *disc;
    LsEnt *ls;
    u32 nls;
    PatchEnt *pl;        // the update's content/patch/patchlist, sorted by path; NULL without it
    u32 npl;
    bool patched;
    RfEnt *e;
    u32 ne, in_pack, from_patch;
    u32 *sorted;         // indices of e sorted by path
};

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

u32 sm4sh_ls_crc(const char *name)
{
    size_t n = strlen(name);
    u8 *b = malloc(n + 1);
    memcpy(b, name, n);
    for (size_t i = 0; i < 4 && i < n; i++) b[i] = (u8)~b[i];
    u32 c = (u32)crc32(0, b, (uInt)n);
    free(b);
    return c;
}

static int ls_cmp(const void *a, const void *b)
{
    u32 x = ((const LsEnt *)a)->crc, y = ((const LsEnt *)b)->crc;
    return x < y ? -1 : x > y;
}

static s32 ls_find(const Sm4shFs *fs, const char *name)
{
    LsEnt key = { sm4sh_ls_crc(name), 0, 0, 0 };
    const LsEnt *r = bsearch(&key, fs->ls, fs->nls, sizeof *fs->ls, ls_cmp);
    return r ? (s32)(r - fs->ls) : -1;
}

static bool dt_read(Sm4shFs *fs, u16 dt, u64 off, void *out, u64 n)
{
    char path[32];
    snprintf(path, sizeof path, "content/dt%02u", dt);
    return sm4sh_disc_read(fs->disc, path, off, out, n);
}

static int pl_cmp(const void *a, const void *b) { return strcmp(((const PatchEnt *)a)->path, ((const PatchEnt *)b)->path); }

static s32 pl_find(const Sm4shFs *fs, const char *path)
{
    if (!fs->pl) return -1;
    PatchEnt key = { NULL, (char *)path, false };
    const PatchEnt *r = bsearch(&key, fs->pl, fs->npl, sizeof *fs->pl, pl_cmp);
    return r ? (s32)(r - fs->pl) : -1;
}

// content/patch/patchlist (little-endian): a 0x80-byte header {u32, u32 count, ...}, then count
// 0x80-byte NUL-padded paths (claim sm4sh.fmt.patch).
static bool parse_patchlist(Sm4shFs *fs, const u8 *d, u64 n)
{
    if (n < 0x80) return false;
    u32 count = le32(d + 4);
    if (0x80 + 0x80ull * count > n) return false;
    fs->pl = calloc(count ? count : 1, sizeof *fs->pl);
    for (u32 i = 0; i < count; i++) {
        char raw[0x81], clean[0x81];
        memcpy(raw, d + 0x80 + 0x80 * i, 0x80);
        raw[0x80] = 0;
        size_t k = 0;
        for (const char *p = raw; *p;) {   // every "packed" removed, as Sm4shExplorer does
            if (!strncmp(p, "packed", 6)) { p += 6; continue; }
            clean[k++] = *p++;
        }
        clean[k] = 0;
        fs->pl[fs->npl++] = (PatchEnt){ strdup(raw), strdup(clean), strstr(raw, "packed") != NULL };
    }
    qsort(fs->pl, fs->npl, sizeof *fs->pl, pl_cmp);
    return true;
}

static const Sm4shFs *s_sort_fs;
static int path_cmp(const void *a, const void *b)
{
    return strcmp(s_sort_fs->e[*(const u32 *)a].path, s_sort_fs->e[*(const u32 *)b].path);
}

static bool parse_rf(Sm4shFs *fs, const u8 *d, u32 n, char *err, size_t errlen)
{
    if (n < 0x80 || d[0] != 'R' || d[1] != 'F') { snprintf(err, errlen, "resource: not an RF file"); return false; }
    u32 eoff = le32(d + 0x0C), soff = le32(d + 0x20), count = le32(d + 0x28);
    if (eoff >= n || soff >= n) { snprintf(err, errlen, "resource: bad offsets"); return false; }
    const u8 *strs = d + soff + 4;
    u32 strs_len = n - soff - 4;
    // Extension table after the string segments.
    u64 a = soff + (u64)le32(d + soff) * 0x2000 + 4;
    if (a + 4 > n) { snprintf(err, errlen, "resource: bad string chunk"); return false; }
    u32 next = le32(d + a);
    a += 4;
    if (a + 4ull * next > n) { snprintf(err, errlen, "resource: bad extension table"); return false; }
    const u8 *ext = d + a;
    u64 p = eoff;
    p += (u64)le32(d + p) * 8 + 4;
    if (p + 4 > n) { snprintf(err, errlen, "resource: bad entries chunk"); return false; }
    p += (u64)le32(d + p) + 4;
    if (p + 0x18ull * count > n) { snprintf(err, errlen, "resource: entries past the end"); return false; }
    fs->e = calloc(count ? count : 1, sizeof *fs->e);
    char parts[32][256];
    size_t plen[32] = { 0 };   // (each part's length: the paths are built by copies, not a printf a part an entry: about 20 ms of the app's start)
    for (int k = 0; k < 32; k++) parts[k][0] = 0;
    int depth_max = 0;
    // Where each entry's bytes are (ref: Sm4shExplorer RFManager.cs:LoadRFFile; claims
    // sm4sh.fmt.pack-dir, sm4sh.fmt.patch). A packed entry listed in the update's patchlist starts
    // a pack in the patch folder (content/patch/<listed path>) covering the entries under it. Any
    // other packed entry is looked up in ls ("<dir>/packed", or a lone file's own path) and covers
    // the entries below it, the deepest such pack winning. Flag 0x4000 marks a file the update
    // ships loose (content/patch/data/<path>).
    s32 ls_at[32];
    for (int k = 0; k < 32; k++) ls_at[k] = -1;
    s32 cur_patch = -1;
    for (u32 i = 0; i < count; i++) {
        const u8 *q = d + p + 0x18 * i;
        u32 off = le32(q), noe = le32(q + 4), flags = le32(q + 20);
        if (off == 0xBBBBBBBBu) continue;
        u32 no = noe & 0xFFFFF, xi = noe >> 24;
        char name[256];
        if (no >= strs_len) continue;
        if (noe & 0x00800000u) {
            u16 ref = le16(strs + no);
            u32 reflen = (ref & 0x1Fu) + 4, refoff = (u32)((ref & 0xE0) >> 6 << 8 | (ref >> 8));
            if (refoff > no) continue;
            snprintf(name, sizeof name, "%.*s%s", (int)reflen, (const char *)strs + no - refoff, (const char *)strs + no + 2);
        } else {
            snprintf(name, sizeof name, "%s", (const char *)strs + no);
        }
        if (xi < next) {
            s32 xo = (s32)le32(ext + 4 * xi);
            if (xo >= 0 && (u32)xo < strs_len) strncat(name, (const char *)strs + xo, sizeof name - strlen(name) - 1);
        }
        int depth = (int)(flags & 0xFF);
        if (depth < 1 || depth >= 32) continue;
        plen[depth] = strnlen(name, sizeof parts[depth] - 1);
        memcpy(parts[depth], name, plen[depth]);
        parts[depth][plen[depth]] = 0;
        depth_max = depth;
        char path[1024], abs[1100];
        size_t len = 0;
        for (int k = 1; k <= depth_max; k++) {
            const size_t c = len + plen[k] < sizeof path - 1 ? plen[k] : sizeof path - 1 - len;
            memcpy(path + len, parts[k], c);
            len += c;
        }
        path[len] = 0;
        memcpy(abs, "data/", 5);
        memcpy(abs + 5, path, len + 1);   // (len < 1024: fits abs)
        bool dir = (flags & 0x200) != 0;
        s32 patch_item = -1, ls_ent = -1;
        if (flags & 0x400) {
            patch_item = pl_find(fs, abs);
            if (patch_item >= 0) {
                if (fs->pl[patch_item].packed) cur_patch = patch_item;
            } else {
                cur_patch = -1;
                char key[1100];
                size_t al = strlen(abs);
                if (dir) snprintf(key, sizeof key, "%.*s/packed", (int)(al && abs[al - 1] == '/' ? al - 1 : al), abs);
                else snprintf(key, sizeof key, "%s", abs);
                ls_ent = ls_find(fs, key);
            }
        }
        RfEnt *r = &fs->e[fs->ne++];
        r->path = strdup(path);
        r->off = off;
        r->csize = le32(q + 8);
        r->size = le32(q + 12);
        r->flags = flags;
        r->pack = -1;
        r->src = SRC_NONE;
        if (cur_patch >= 0 && !strncmp(abs, fs->pl[cur_patch].path, strlen(fs->pl[cur_patch].path))) {
            r->src = SRC_PATCH_PACK, r->pack = cur_patch;
        } else if (patch_item >= 0) {
            r->src = fs->pl[patch_item].packed ? SRC_PATCH_PACK : SRC_PATCH_FILE, r->pack = patch_item;
        } else {
            cur_patch = -1;
            ls_at[depth - 1] = ls_ent;
            for (int k = depth; k < 32; k++) ls_at[k] = -1;
            if (!dir)
                for (int k = depth - 1; k >= 0; k--)
                    if (ls_at[k] >= 0) { r->src = SRC_LS, r->pack = ls_at[k]; break; }
        }
        if ((flags & 0x4000) && fs->patched && r->src != SRC_NONE) r->src = SRC_PATCH_FILE, r->pack = -1;
        if (!dir && r->src != SRC_NONE) fs->in_pack++;
        if (!dir && (r->src == SRC_PATCH_PACK || r->src == SRC_PATCH_FILE)) fs->from_patch++;
    }
    return true;
}

// An RF file (0x80-byte header, then zlib) -> header + decompressed body.
static u8 *inflate_rf(const u8 *raw, u64 n, u32 *out_len, char *err, size_t errlen)
{
    if (n < 0x80) { snprintf(err, errlen, "resource: too short"); return NULL; }
    uLongf dlen = le32(raw + 0x1C);
    u8 *dec = malloc(0x80 + dlen);
    memcpy(dec, raw, 0x80);
    int zr = uncompress(dec + 0x80, &dlen, raw + 0x80, (uLong)(n - 0x80));
    if (zr != Z_OK) { snprintf(err, errlen, "resource: zlib error %d", zr); free(dec); return NULL; }
    *out_len = 0x80 + (u32)dlen;
    return dec;
}

Sm4shFs *sm4sh_fs_open(Sm4shDisc *disc, bool use_update, char *err, size_t errlen)
{
    Sm4shFs *fs = calloc(1, sizeof *fs);
    fs->disc = disc;
    u64 n;
    u8 *ls = sm4sh_disc_read_all(disc, "content/ls", &n);
    if (!ls || n < 8 || le16(ls) != 0x666F || le16(ls + 2) != 2) {
        snprintf(err, errlen, "content/ls missing or not version 2");
        free(ls);
        sm4sh_fs_close(fs);
        return NULL;
    }
    fs->nls = le32(ls + 4);
    if (8 + 16ull * fs->nls > n) fs->nls = (u32)((n - 8) / 16);
    fs->ls = malloc(sizeof *fs->ls * (fs->nls ? fs->nls : 1));
    for (u32 i = 0; i < fs->nls; i++) {
        const u8 *q = ls + 8 + 16 * i;
        fs->ls[i] = (LsEnt){ le32(q), le32(q + 4), le32(q + 8), le16(q + 12) };
    }
    free(ls);
    qsort(fs->ls, fs->nls, sizeof *fs->ls, ls_cmp);
    // The update replaces the resource table (content/patch/resource) and lists what it ships in
    // content/patch/patchlist; ls and dt stay the base game's (claim sm4sh.fmt.patch).
    u8 *raw = NULL;
    u64 rawn = 0;
    if (use_update && sm4sh_disc_has_title(disc, SM4SH_TITLE_UPDATE)) {
        u64 pn;
        u8 *pl = sm4sh_disc_tread_all(disc, SM4SH_TITLE_UPDATE, "content/patch/patchlist", &pn);
        raw = pl ? sm4sh_disc_tread_all(disc, SM4SH_TITLE_UPDATE, "content/patch/resource", &rawn) : NULL;
        if (raw && !parse_patchlist(fs, pl, pn)) {
            snprintf(err, errlen, "update: content/patch/patchlist malformed");
            free(pl), free(raw);
            sm4sh_fs_close(fs);
            return NULL;
        }
        free(pl);
        fs->patched = raw != NULL;
    }
    if (!raw) {
        s32 r = ls_find(fs, "resource");
        if (r < 0) { snprintf(err, errlen, "ls has no \"resource\""); sm4sh_fs_close(fs); return NULL; }
        const LsEnt *re = &fs->ls[r];
        rawn = re->size;
        raw = malloc(re->size ? re->size : 1);
        if (re->size < 0x80 || !dt_read(fs, re->dt, re->off, raw, re->size)) {
            snprintf(err, errlen, "resource unreadable");
            free(raw);
            sm4sh_fs_close(fs);
            return NULL;
        }
    }
    u32 dn = 0;
    u8 *dec = inflate_rf(raw, rawn, &dn, err, errlen);
    free(raw);
    if (!dec) { sm4sh_fs_close(fs); return NULL; }
    bool ok = parse_rf(fs, dec, dn, err, errlen);
    free(dec);
    if (!ok) { sm4sh_fs_close(fs); return NULL; }
    fs->sorted = malloc(sizeof *fs->sorted * (fs->ne ? fs->ne : 1));
    for (u32 i = 0; i < fs->ne; i++) fs->sorted[i] = i;
    s_sort_fs = fs;
    qsort(fs->sorted, fs->ne, sizeof *fs->sorted, path_cmp);
    return fs;
}

void sm4sh_fs_close(Sm4shFs *fs)
{
    if (!fs) return;
    for (u32 i = 0; i < fs->ne; i++) free(fs->e[i].path);
    free(fs->e);
    free(fs->ls);
    for (u32 i = 0; i < fs->npl; i++) free(fs->pl[i].raw), free(fs->pl[i].path);
    free(fs->pl);
    free(fs->sorted);
    free(fs);
}

static const RfEnt *find(const Sm4shFs *fs, const char *path)
{
    u32 lo = 0, hi = fs->ne;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        int c = strcmp(fs->e[fs->sorted[mid]].path, path);
        if (!c) return &fs->e[fs->sorted[mid]];
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

bool sm4sh_fs_exists(const Sm4shFs *fs, const char *path)
{
    return find(fs, path) != NULL;
}

static bool zlib_magic(const u8 *b, u64 n) { return n >= 2 && b[0] == 0x78 && (b[1] == 0x9C || b[1] == 0x01 || b[1] == 0xDA); }

u8 *sm4sh_fs_read(Sm4shFs *fs, const char *path, u32 *size)
{
    const RfEnt *r = find(fs, path);
    if (!r || r->src == SRC_NONE || (r->flags & 0x200)) return NULL;
    char pp[1200];
    if (r->src == SRC_PATCH_FILE) {
        // A loose file of the update, zlib-compressed or not (Sm4shExplorer ExtractFileFromPatch).
        snprintf(pp, sizeof pp, "content/patch/data/%s", path);
        u64 n;
        u8 *b = sm4sh_disc_tread_all(fs->disc, SM4SH_TITLE_UPDATE, pp, &n);
        if (!b) return NULL;
        if (zlib_magic(b, n)) {
            uLongf dlen = r->size;
            u8 *out = malloc(r->size + 1);
            if (uncompress(out, &dlen, b, (uLong)n) == Z_OK && dlen == r->size) {
                free(b);
                if (size) *size = r->size;
                return out;
            }
            free(out);
        }
        if (size) *size = (u32)n;
        return b;
    }
    u8 *c = malloc(r->csize + 1);
    bool got;
    if (r->src == SRC_PATCH_PACK) {
        snprintf(pp, sizeof pp, "content/patch/%s", fs->pl[r->pack].raw);
        got = !r->csize || sm4sh_disc_tread(fs->disc, SM4SH_TITLE_UPDATE, pp, r->off, c, r->csize);
    } else {
        const LsEnt *pk = &fs->ls[r->pack];
        got = !r->csize || dt_read(fs, pk->dt, (u64)pk->off + r->off, c, r->csize);
    }
    if (!got) { free(c); return NULL; }
    if (r->csize == r->size) {
        if (size) *size = r->size;
        return c;
    }
    // Compressed: zlib, possibly after 0xCC padding (Sm4shExplorer GetFileDataDecompressed).
    u32 skip = 0;
    while (skip + 1 < r->csize && c[skip] == 0xCC && c[skip + 1] == 0xCC) skip += 2;
    u8 *out = malloc(r->size + 1);
    uLongf dlen = r->size;
    bool ok = uncompress(out, &dlen, c + skip, r->csize - skip) == Z_OK && dlen == r->size;
    free(c);
    if (!ok) { free(out); return NULL; }
    if (size) *size = r->size;
    return out;
}

void sm4sh_fs_walk(const Sm4shFs *fs, void (*fn)(const char *path, u32 size, u32 flags, void *user), void *user)
{
    for (u32 i = 0; i < fs->ne; i++) fn(fs->e[i].path, fs->e[i].size, fs->e[i].flags, user);
}

u8 *sm4sh_fs_list(const Sm4shFs *fs, const char *prefix, u32 *size)
{
    size_t pl = strlen(prefix), cap = 256, n = 0;
    u8 *b = malloc(cap);
    for (u32 i = 0; b && i < fs->ne; i++) {
        const RfEnt *e = &fs->e[i];
        size_t len = strlen(e->path);
        if (strncmp(e->path, prefix, pl) || len > 0xFFFF) continue;
        if (n + 10 + len > cap) {
            while (n + 10 + len > cap) cap *= 2;
            u8 *nb = realloc(b, cap);
            if (!nb) break;
            b = nb;
        }
        u8 *o = b + n;
        for (int k = 0; k < 4; k++) o[k] = (u8)(e->size >> (8 * k)), o[4 + k] = (u8)(e->flags >> (8 * k));
        o[8] = (u8)len, o[9] = (u8)(len >> 8);
        memcpy(o + 10, e->path, len);
        n += 10 + len;
    }
    if (size) *size = (u32)n;
    return b;
}

void sm4sh_fs_walk_prefix(Sm4shFs *fs, const char *prefix, void (*fn)(const char *path, u32 size, u32 flags, void *user), void *user)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_list(fs, prefix, &n);
    char path[0x10000 + 1];
    for (u32 o = 0; b && o + 10 <= n;) {
        u32 sz = le32(b + o), fl = le32(b + o + 4), len = le16(b + o + 8);
        if (o + 10 + len > n) break;
        memcpy(path, b + o + 10, len);
        path[len] = 0;
        fn(path, sz, fl, user);
        o += 10 + len;
    }
    free(b);
}

void sm4sh_fs_stats(const Sm4shFs *fs, u32 *entries, u32 *in_pack, u32 *ls_entries)
{
    if (entries) *entries = fs->ne;
    if (in_pack) *in_pack = fs->in_pack;
    if (ls_entries) *ls_entries = fs->nls;
}

bool sm4sh_fs_patched(const Sm4shFs *fs) { return fs->patched; }

void sm4sh_fs_patch_stats(const Sm4shFs *fs, u32 *from_patch, u32 *patchlist)
{
    if (from_patch) *from_patch = fs->from_patch;
    if (patchlist) *patchlist = fs->npl;
}

const char *sm4sh_fs_source(const Sm4shFs *fs, const char *path)
{
    const RfEnt *r = find(fs, path);
    if (!r) return "absent";
    static const char *const k[] = { "none", "ls", "patch-pack", "patch-file" };
    return k[r->src];
}
