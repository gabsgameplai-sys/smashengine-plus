// melee_iso.c — GameCube disc file-system table (FST) reader. Tools/importer code: libc only.
//
// Disc header: game id at 0x0, revision at 0x7; FST offset and size at 0x424/0x428.
// FST: entry 0 is the root directory (its "next" field is the entry count); each entry is 12
// bytes: [u8 is_dir][u24 name offset][u32 file offset | parent][u32 size | next index]; the
// string table follows the entries.
#include "melee_iso.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"
#include "sm_assets.h"   // SM_GAME_*
#include "sm_gamefile.h"

struct GcIso {
    FILE *_Atomic f;   // (swapped when the disc is opened again after its drive came back: gciso_reread)
    char path[1024];
    u64 size;
    char id[7];
    int rev;
    u8 *fst;
    u32 fst_size, nentries;
    const char *names;
};

// The seek and the read as one step, so threads sharing the disc (a match's load, the app's importers) can't move
// each other's position (suspected for a one-off "PlPkAJ.dat missing", Pikachu T-posed, playtest 2026-10-13).
static bool read_at(FILE *f, u64 off, void *buf, u32 n)
{
#ifdef _WIN32
    _lock_file(f);
#else
    flockfile(f);
#endif
    bool ok = fseeko(f, (off_t)off, SEEK_SET) == 0 && fread(buf, 1, n, f) == n;
#ifdef _WIN32
    _unlock_file(f);
#else
    funlockfile(f);
#endif
    return ok;
}

static u64 file_size(FILE *f)
{
    if (fseeko(f, 0, SEEK_END) != 0) return 0;
    off_t n = ftello(f);
    return n > 0 ? (u64)n : 0;
}

GcIso *gciso_open(const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, errlen, "cannot open %s", path); return NULL; }
    u8 hdr[0x440];
    if (!read_at(f, 0, hdr, sizeof hdr) || be_u32(hdr + 0x1C) != 0xC2339F3Du) {
        snprintf(err, errlen, "%s is not an uncompressed GameCube image", path);
        fclose(f);
        return NULL;
    }
    GcIso *iso = calloc(1, sizeof *iso);
    iso->f = f;
    snprintf(iso->path, sizeof iso->path, "%s", path);
    iso->size = file_size(f);
    memcpy(iso->id, hdr, 6);
    iso->rev = hdr[7];
    u32 fst_off = be_u32(hdr + 0x424);
    iso->fst_size = be_u32(hdr + 0x428);
    // (a damaged or cut-short image: a table past the file's end, or one too small for the entries it says it has, is refused
    // here rather than read past its end later)
    if (iso->fst_size < 12 || iso->fst_size > (64u << 20) || (u64)fst_off + iso->fst_size > iso->size) {
        snprintf(err, errlen, "%s: the file table is past the image's end (a damaged or cut-short copy?)", path);
        gciso_close(iso);
        return NULL;
    }
    iso->fst = malloc(iso->fst_size + 1);
    if (!read_at(f, fst_off, iso->fst, iso->fst_size)) {
        snprintf(err, errlen, "cannot read the file table");
        gciso_close(iso);
        return NULL;
    }
    iso->fst[iso->fst_size] = 0;   // (the names' table ends in a NUL whatever the copy holds)
    iso->nentries = be_u32(iso->fst + 8);
    if (!iso->nentries || (u64)iso->nentries * 12 > iso->fst_size) {
        snprintf(err, errlen, "%s: the file table is damaged", path);
        gciso_close(iso);
        return NULL;
    }
    iso->names = (const char *)iso->fst + iso->nentries * 12;
    return iso;
}

// A read of the disc that failed: the disc file gone (its drive unplugged, the file moved) or unreadable. Said once (sm_gamefile.h);
// every two seconds at most the file is opened again by its path, and a copy of the same size that reads is used from then on (the
// old FILE is kept open: another thread may be reading it). True when the retry read the bytes.
static bool reread(const GcIso *iso_c, u64 off, void *buf, u32 n)
{
    GcIso *iso = (GcIso *)iso_c;
    sm_gamefile_lost(SM_GAME_MELEE, iso->path, sm_gamefile_present(iso->path) ? "a read failed" : "the file is gone");
    if (!sm_gamefile_retry_due(SM_GAME_MELEE, 2000)) return false;
    FILE *nf = fopen(iso->path, "rb");
    if (!nf) return false;
    if (file_size(nf) != iso->size || !read_at(nf, off, buf, n)) {
        fclose(nf);
        return false;
    }
    iso->f = nf;
    sm_gamefile_found(SM_GAME_MELEE);
    return true;
}

static bool disc_read(const GcIso *iso, u64 off, void *buf, u32 n)
{
    if (read_at(iso->f, off, buf, n)) {
        if (sm_gamefile_lost_now(SM_GAME_MELEE)) sm_gamefile_found(SM_GAME_MELEE);   // (its drive back under the same open file)
        return true;
    }
    if (off + n > iso->size) return false;   // (past the image's end: a damaged entry, not a lost disc)
    return reread(iso, off, buf, n);
}

void gciso_close(GcIso *iso)
{
    if (!iso) return;
    if (iso->f) fclose(iso->f);   // (a FILE replaced by reread stays open until the process ends)
    free(iso->fst);
    free(iso);
}

const char *gciso_game_id(const GcIso *iso) { return iso->id; }
int gciso_revision(const GcIso *iso) { return iso->rev; }

// An entry's name, "" when its offset is past the table (a damaged copy).
static const char *name_at(const GcIso *iso, const u8 *e)
{
    u32 o = be_u32(e) & 0xFFFFFF;
    size_t at = (size_t)(iso->names - (const char *)iso->fst) + o;
    return at < iso->fst_size ? iso->names + o : "";
}

// Walk "a/b/c" through the FST; returns the entry index or 0.
static u32 find(const GcIso *iso, const char *path)
{
    u32 dir_first = 1, dir_end = iso->nentries;
    while (*path) {
        const char *slash = strchr(path, '/');
        size_t len = slash ? (size_t)(slash - path) : strlen(path);
        u32 i = dir_first, hit = 0;
        while (i < dir_end) {
            const u8 *e = iso->fst + i * 12;
            const char *name = name_at(iso, e);
            bool is_dir = e[0] != 0;
            if (strlen(name) == len && strncmp(name, path, len) == 0) { hit = i; break; }
            u32 next = is_dir ? be_u32(e + 8) : i + 1;
            i = next > i ? next : i + 1;   // (a damaged table's directory pointing back: the walk still ends)
        }
        if (!hit) return 0;
        if (!slash) return hit;
        const u8 *e = iso->fst + hit * 12;
        if (!e[0]) return 0;
        dir_first = hit + 1;
        dir_end = be_u32(e + 8);
        if (dir_end > iso->nentries) dir_end = iso->nentries;
        path = slash + 1;
    }
    return 0;
}

u8 *gciso_read(const GcIso *iso, const char *path, u32 *size)
{
    u32 i = find(iso, path);
    if (!i) return NULL;
    const u8 *e = iso->fst + i * 12;
    if (e[0]) return NULL;
    u32 off = be_u32(e + 4), n = be_u32(e + 8);
    if ((u64)off + n > iso->size) return NULL;   // (an entry past the image's end: a cut-short copy)
    u8 *buf = malloc(n ? n : 1);
    if (!buf || !disc_read(iso, off, buf, n)) { free(buf); return NULL; }
    if (size) *size = n;
    return buf;
}

// The boot DOL (disc header 0x420: its offset). Its size is the end of its furthest section:
// 7 text and 11 data sections, offsets at 0x00 and 0x1C, sizes at 0x90 and 0xAC.
u8 *gciso_read_dol(const GcIso *iso, u32 *size)
{
    u8 hdr[0x440], dh[0x100];
    if (!disc_read(iso, 0, hdr, sizeof hdr)) return NULL;
    u32 off = be_u32(hdr + 0x420);
    if (!disc_read(iso, off, dh, sizeof dh)) return NULL;
    u32 end = 0x100;
    for (u32 s = 0; s < 18; s++) {
        u32 so = be_u32(dh + 4 * s), sz = be_u32(dh + 0x90 + 4 * s);
        if (so && so + sz > end) end = so + sz;
    }
    if ((u64)off + end > iso->size) return NULL;
    u8 *buf = malloc(end);
    if (!buf || !disc_read(iso, off, buf, end)) {
        free(buf);
        return NULL;
    }
    if (size) *size = end;
    return buf;
}

const u8 *gcdol_at(const u8 *dol, u32 size, u32 addr, u32 len)
{
    for (u32 s = 0; s < 18; s++) {
        u32 so = be_u32(dol + 4 * s), va = be_u32(dol + 0x48 + 4 * s), sz = be_u32(dol + 0x90 + 4 * s);
        if (so && addr >= va && addr + len <= va + sz && so + (addr - va) + len <= size) return dol + so + (addr - va);
    }
    return NULL;
}

bool gciso_stat(const GcIso *iso, const char *path, u32 *size)
{
    u32 i = find(iso, path);
    if (!i || iso->fst[i * 12]) return false;
    if (size) *size = be_u32(iso->fst + i * 12 + 8);
    return true;
}

// A directory entry's children are the entries after it up to its "next" index; the walk keeps a
// stack of open directories (their end index and their path's length).
void gciso_each(const GcIso *iso, void (*fn)(void *user, const char *path, u64 off, u32 size), void *user)
{
    char path[1024] = "";
    u32 end[64];
    size_t len[64];
    u32 depth = 0;
    for (u32 i = 1; i < iso->nentries; i++) {
        while (depth && i >= end[depth - 1]) depth--;
        size_t base = depth ? len[depth - 1] : 0;
        const u8 *e = iso->fst + i * 12;
        const char *name = name_at(iso, e);
        snprintf(path + base, sizeof path - base, "%s", name);
        if (e[0]) {
            size_t l = strlen(path);
            if (depth < 64 && l + 2 < sizeof path) {
                path[l] = '/', path[l + 1] = 0;
                end[depth] = be_u32(e + 8);
                len[depth] = l + 1;
                depth++;
            }
            continue;
        }
        fn(user, path, be_u32(e + 4), be_u32(e + 8));
    }
}
