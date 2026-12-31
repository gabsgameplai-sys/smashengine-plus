// sm_filepack.c — see sm_filepack.h.
#include "sm_filepack.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#define HEADER_BYTES 24u
#define NAME_MAX_BYTES 1024u

typedef struct PackEntry { u64 off, size; s64 mtime; const char *name; } PackEntry;

struct SmPack {
#ifdef _WIN32
    HANDLE h;
#else
    int fd;
#endif
    u64 bytes;          // the pack's length
    s32 n;
    PackEntry *e;       // sorted by name
    char *names;        // the names' storage
};

// ---- reading at an offset -------------------------------------------------------------------------------------------

static bool read_at(const SmPack *p, u64 off, void *dst, size_t n)
{
    u8 *d = dst;
    while (n) {
#ifdef _WIN32
        OVERLAPPED ov;
        memset(&ov, 0, sizeof ov);
        ov.Offset = (DWORD)(off & 0xFFFFFFFFu), ov.OffsetHigh = (DWORD)(off >> 32);
        const DWORD want = n > 0x40000000u ? 0x40000000u : (DWORD)n;
        DWORD got = 0;
        if (!ReadFile(p->h, d, want, &got, &ov) || !got) return false;
#else
        const ssize_t got = pread(p->fd, d, n > 0x40000000u ? 0x40000000u : n, (off_t)off);
        if (got <= 0) return false;
#endif
        d += got, off += (u64)got, n -= (size_t)got;
    }
    return true;
}

static u64 le64(const u8 *b) { u64 v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | b[i]; return v; }
static u32 le32(const u8 *b) { return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24; }

bool smpack_name_ok(const char *name)
{
    if (!name || !name[0] || name[0] == '/' || strlen(name) >= NAME_MAX_BYTES || strchr(name, '\\')) return false;
    for (const char *s = name; *s; ) {   // each part: not empty, not "." or ".."
        const char *e = strchr(s, '/');
        const size_t l = e ? (size_t)(e - s) : strlen(s);
        if (!l || (l == 1 && s[0] == '.') || (l == 2 && s[0] == '.' && s[1] == '.')) return false;
        s += l;
        if (*s == '/') s++;
        if (e && !*s) return false;   // (a trailing '/')
    }
    return true;
}

SmPack *smpack_open(const char *path)
{
    SmPack *p = calloc(1, sizeof *p);
    if (!p) return NULL;
#ifdef _WIN32
    // (FILE_SHARE_DELETE: a kept pack can still be deleted or renamed over while open, as on POSIX; without it a pack the
    // app has read stays on disk after remove(), and the next lookup opens it again)
    p->h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER sz;
    if (p->h == INVALID_HANDLE_VALUE || !GetFileSizeEx(p->h, &sz)) {
        if (p->h != INVALID_HANDLE_VALUE) CloseHandle(p->h);
        free(p);
        return NULL;
    }
    p->bytes = (u64)sz.QuadPart;
#else
    p->fd = open(path, O_RDONLY);
    struct stat st;
    if (p->fd < 0 || fstat(p->fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        if (p->fd >= 0) close(p->fd);
        free(p);
        return NULL;
    }
    p->bytes = (u64)st.st_size;
#endif
    u8 h[HEADER_BYTES];
    u8 *ix = NULL;
    bool ok = p->bytes >= HEADER_BYTES && read_at(p, 0, h, sizeof h) && !memcmp(h, SMPACK_MAGIC, 8);
    const u32 n = ok ? le32(h + 8) : 0;
    const u64 ixn = ok ? le64(h + 16) : 0;
    ok = ok && n <= 1u << 24 && ixn <= p->bytes - HEADER_BYTES && ixn >= (u64)n * 26u;
    ok = ok && (ix = malloc((size_t)ixn + 1)) && read_at(p, HEADER_BYTES, ix, (size_t)ixn);
    ok = ok && (p->e = calloc(n ? n : 1, sizeof *p->e)) && (p->names = malloc((size_t)ixn + 1));
    size_t at = 0, nb = 0;
    for (u32 i = 0; ok && i < n; i++) {
        if (at + 26 > ixn) { ok = false; break; }
        PackEntry *e = &p->e[i];
        e->off = le64(ix + at), e->size = le64(ix + at + 8), e->mtime = (s64)le64(ix + at + 16);
        const u32 l = (u32)ix[at + 24] | (u32)ix[at + 25] << 8;
        at += 26;
        if (at + l > ixn || e->off > p->bytes || e->size > p->bytes - e->off) { ok = false; break; }
        memcpy(p->names + nb, ix + at, l);
        p->names[nb + l] = 0;
        e->name = p->names + nb;
        nb += l + 1;
        at += l;
        ok = strlen(e->name) == l && smpack_name_ok(e->name) && (i == 0 || strcmp(p->e[i - 1].name, e->name) < 0);
    }
    // (the names' storage holds each name and its 0: never more than the index's bytes, which hold 26 more each)
    free(ix);
    if (!ok) {
        smpack_close(p);
        return NULL;
    }
    p->n = (s32)n;
    return p;
}

void smpack_close(SmPack *p)
{
    if (!p) return;
#ifdef _WIN32
    if (p->h && p->h != INVALID_HANDLE_VALUE) CloseHandle(p->h);
#else
    if (p->fd >= 0) close(p->fd);
#endif
    free(p->e);
    free(p->names);
    free(p);
}

s32 smpack_count(const SmPack *p) { return p ? p->n : 0; }
const char *smpack_name(const SmPack *p, s32 i) { return p && i >= 0 && i < p->n ? p->e[i].name : NULL; }

s32 smpack_find(const SmPack *p, const char *name)
{
    s32 lo = 0, hi = p && name ? p->n - 1 : -1;
    while (lo <= hi) {
        const s32 m = lo + (hi - lo) / 2;
        const int c = strcmp(p->e[m].name, name);
        if (!c) return m;
        if (c < 0) lo = m + 1;
        else hi = m - 1;
    }
    return -1;
}

void smpack_entry(const SmPack *p, s32 i, u64 *size, s64 *mtime)
{
    const bool in = p && i >= 0 && i < p->n;
    if (size) *size = in ? p->e[i].size : 0;
    if (mtime) *mtime = in ? p->e[i].mtime : 0;
}

u8 *smpack_read(const SmPack *p, s32 i, size_t *len)
{
    if (!p || i < 0 || i >= p->n || p->e[i].size > (u64)SIZE_MAX - 1) return NULL;
    const size_t n = (size_t)p->e[i].size;
    u8 *b = malloc(n + 1);
    if (!b) return NULL;
    if (n && !read_at(p, p->e[i].off, b, n)) {
        free(b);
        return NULL;
    }
    b[n] = 0;
    if (len) *len = n;
    return b;
}

// ---- writing (the tests) --------------------------------------------------------------------------------------------

static const char *const *s_sort_names;
static int by_name(const void *a, const void *b) { return strcmp(s_sort_names[*(const s32 *)a], s_sort_names[*(const s32 *)b]); }

static void put64(u8 *b, u64 v) { for (int i = 0; i < 8; i++) b[i] = (u8)(v >> (8 * i)); }

bool smpack_write(const char *path, s32 n, const char *const *names, const u8 *const *data, const size_t *sizes, const s64 *mtimes)
{
    if (n < 0) return false;
    s32 *ord = malloc(sizeof *ord * (size_t)(n ? n : 1));
    if (!ord) return false;
    u64 ixn = 0;
    bool ok = true;
    for (s32 i = 0; i < n; i++) ord[i] = i, ok = ok && smpack_name_ok(names[i]), ixn += ok ? 26 + strlen(names[i]) : 0;
    s_sort_names = names;   // (the tests only: one writer at a time)
    if (ok) qsort(ord, (size_t)n, sizeof *ord, by_name);
    for (s32 i = 1; ok && i < n; i++) ok = strcmp(names[ord[i - 1]], names[ord[i]]) != 0;
    FILE *f = ok ? fopen(path, "wb") : NULL;
    if (!f) {
        free(ord);
        return false;
    }
    u8 h[HEADER_BYTES] = { 0 };
    memcpy(h, SMPACK_MAGIC, 8);
    h[8] = (u8)n, h[9] = (u8)(n >> 8), h[10] = (u8)(n >> 16), h[11] = (u8)(n >> 24);
    put64(h + 16, ixn);
    ok = fwrite(h, 1, sizeof h, f) == sizeof h;
    u64 off = HEADER_BYTES + ixn;
    for (s32 k = 0; ok && k < n; k++) {
        const s32 i = ord[k];
        u8 e[26];
        const size_t l = strlen(names[i]);
        put64(e, off), put64(e + 8, (u64)sizes[i]), put64(e + 16, (u64)(mtimes ? mtimes[i] : 0));
        e[24] = (u8)l, e[25] = (u8)(l >> 8);
        ok = fwrite(e, 1, sizeof e, f) == sizeof e && fwrite(names[i], 1, l, f) == l;
        off += sizes[i];
    }
    for (s32 k = 0; ok && k < n; k++) ok = !sizes[ord[k]] || fwrite(data[ord[k]], 1, sizes[ord[k]], f) == sizes[ord[k]];
    ok = fclose(f) == 0 && ok;
    free(ord);
    return ok;
}

// ---- smfile: loose first, then the packs ----------------------------------------------------------------------------

#define MAX_PACKS 64
#define MAX_ABSENT 64

static atomic_flag s_lk = ATOMIC_FLAG_INIT;
static struct { char path[NAME_MAX_BYTES]; SmPack *p; } s_pack[MAX_PACKS];
static s32 s_npack;
static char s_absent[MAX_ABSENT][NAME_MAX_BYTES];   // pack paths found missing (a ring)
static s32 s_nabsent, s_absent_next;
static atomic_ullong s_nloose, s_npacked, s_nopened;

static void lock(void) { while (atomic_flag_test_and_set_explicit(&s_lk, memory_order_acquire)) {} }
static void unlock(void) { atomic_flag_clear_explicit(&s_lk, memory_order_release); }

static bool is_file(const char *path, u64 *size, s64 *mtime)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    if (size) *size = (u64)st.st_size;
    if (mtime) *mtime = (s64)st.st_mtime;
    return true;
}

// The pack at `pp` (opened once and kept), NULL when there's none.
static SmPack *pack_at(const char *pp)
{
    lock();
    for (s32 i = 0; i < s_npack; i++)
        if (!strcmp(s_pack[i].path, pp)) {
            SmPack *p = s_pack[i].p;
            unlock();
            return p;
        }
    for (s32 i = 0; i < s_nabsent; i++)
        if (!strcmp(s_absent[i], pp)) {
            unlock();
            return NULL;
        }
    unlock();
    SmPack *p = is_file(pp, NULL, NULL) ? smpack_open(pp) : NULL;   // (outside the lock: another thread may open it too)
    lock();
    for (s32 i = 0; i < s_npack; i++)
        if (!strcmp(s_pack[i].path, pp)) {   // (that thread won: its pack is kept)
            smpack_close(p);
            p = s_pack[i].p;
            unlock();
            return p;
        }
    if (p && s_npack < MAX_PACKS) {
        snprintf(s_pack[s_npack].path, sizeof s_pack[s_npack].path, "%s", pp);
        s_pack[s_npack++].p = p;
        atomic_fetch_add(&s_nopened, 1);
    } else if (p) {
        fprintf(stderr, "smfile: more than %d packs: %s not kept\n", MAX_PACKS, pp);
        smpack_close(p);
        p = NULL;
    } else {   // (missing or not a pack: not looked for again)
        snprintf(s_absent[s_absent_next], sizeof s_absent[0], "%s", pp);
        s_absent_next = (s_absent_next + 1) % MAX_ABSENT;
        if (s_nabsent < MAX_ABSENT) s_nabsent++;
    }
    unlock();
    return p;
}

// The pack holding `path` and its entry (no loose file looked at). False: none.
static bool find_packed(const char *path, SmPack **pk, s32 *idx, char *pack_path, size_t ppn)
{
    char buf[NAME_MAX_BYTES], name[NAME_MAX_BYTES];
    const size_t l = path ? strlen(path) : 0;
    if (!l || l + sizeof SMPACK_EXT >= sizeof buf) return false;
    memcpy(buf, path, l + 1);
    for (int depth = 0; depth < SMFILE_DEPTH; depth++) {
        char *s = NULL;
        for (char *c = buf; *c; c++)
            if (*c == '/' || *c == '\\') s = c;
        if (!s || s == buf) return false;
        const size_t at = (size_t)(s - buf);
        snprintf(name, sizeof name, "%s", path + at + 1);
        for (char *c = name; *c; c++)
            if (*c == '\\') *c = '/';
        memcpy(s, SMPACK_EXT, sizeof SMPACK_EXT);   // "<folder>.smpack"
        SmPack *p = smpack_name_ok(name) ? pack_at(buf) : NULL;
        const s32 i = p ? smpack_find(p, name) : -1;
        if (i >= 0) {
            *pk = p, *idx = i;
            if (pack_path) snprintf(pack_path, ppn, "%s", buf);
            return true;
        }
        buf[at] = 0;   // (the folder above)
    }
    return false;
}

bool smfile_stat(const char *path, u64 *size, s64 *mtime)
{
    if (!path || !path[0]) return false;
    if (is_file(path, size, mtime)) return true;
    SmPack *p;
    s32 i;
    if (!find_packed(path, &p, &i, NULL, 0)) return false;
    smpack_entry(p, i, size, mtime);
    return true;
}

bool smfile_exists(const char *path) { return smfile_stat(path, NULL, NULL); }

bool smfile_packed(const char *path, char *pack, size_t n)
{
    SmPack *p;
    s32 i;
    return path && path[0] && !is_file(path, NULL, NULL) && find_packed(path, &p, &i, pack, n);
}

u8 *smfile_read(const char *path, size_t *len)
{
    if (!path || !path[0]) return NULL;
    FILE *f = fopen(path, "rb");
    if (f) {
        struct stat st;
        u8 *b = NULL;
        if (fstat(fileno(f), &st) == 0 && S_ISREG(st.st_mode)) {
            const size_t n = (size_t)st.st_size;
            b = malloc(n + 1);
            if (b && fread(b, 1, n, f) != n) free(b), b = NULL;
            if (b) b[n] = 0, *len = n, atomic_fetch_add(&s_nloose, 1);
        }
        fclose(f);
        if (b) return b;
    }
    SmPack *p;
    s32 i;
    if (!find_packed(path, &p, &i, NULL, 0)) return NULL;
    u8 *b = smpack_read(p, i, len);
    if (b) atomic_fetch_add(&s_npacked, 1);
    return b;
}

void smfile_forget(void)
{
    lock();
    for (s32 i = 0; i < s_npack; i++) smpack_close(s_pack[i].p);
    s_npack = s_nabsent = s_absent_next = 0;
    atomic_store(&s_nloose, 0), atomic_store(&s_npacked, 0), atomic_store(&s_nopened, 0);
    unlock();
}

void smfile_counts(u64 *loose, u64 *packed, u64 *packs)
{
    if (loose) *loose = atomic_load(&s_nloose);
    if (packed) *packed = atomic_load(&s_npacked);
    if (packs) *packs = atomic_load(&s_nopened);
}
