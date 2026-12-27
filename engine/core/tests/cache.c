// core_cache — the persistent import cache (sm_cache.h): round trip, keys, damaged entries rebuilt,
// atomic writes under concurrent writers from several processes. No game data needed.
//
//   build/core_cache [DIR]     (default: a fresh directory under $TMPDIR; pass a directory on
//                               another file system, e.g. the external volume, to check it there)
#include <stdio.h>
#include <utime.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <process.h>
#define getpid _getpid
static int truncate(const char *path, long len)
{
    FILE *f = fopen(path, "r+b");
    if (!f) return -1;
    int rc = _chsize(_fileno(f), len);
    fclose(f);
    return rc;
}
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "sm_cache.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

typedef struct Build { u32 n; u8 seed; int calls; bool fail; } Build;

static bool build(void *user, SmWriter *w, char *err, size_t errlen)
{
    Build *b = user;
    b->calls++;
    if (b->fail) {
        snprintf(err, errlen, "asked to fail");
        return false;
    }
    for (u32 i = 0; i < b->n; i++) sm_put_u8(w, (u8)(i * 31u + b->seed));
    return true;
}

static bool payload_ok(const u8 *p, size_t n, const Build *b)
{
    if (n != b->n) return false;
    for (u32 i = 0; i < b->n; i++)
        if (p[i] != (u8)(i * 31u + b->seed)) return false;
    return true;
}

static int s_tmp_left;
static void count_tmp(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)path, (void)size, (void)mtime, (void)user;
    if (strstr(rel, ".tmp.")) s_tmp_left++;
}

static void flip_byte(const char *path, long off_from_end)
{
    FILE *f = fopen(path, "r+b");
    CHECK(f != NULL);
    if (!f) return;
    fseek(f, -off_from_end, SEEK_END);
    int c = fgetc(f);
    fseek(f, -off_from_end, SEEK_END);
    fputc(c ^ 0x5A, f);
    fclose(f);
}

// One of the concurrent writers: rebuilds and rewrites the same keys (large payloads) while reading
// them. Nonzero when a read returned anything but a miss or the exact payload.
enum { KIDS = 6, ROUNDS = 25 };
static int race_child(void)
{
    Build big = { 3u << 20, 42, 0, false };
    char err[128];
    int bad = 0;
    for (int r = 0; r < ROUNDS; r++) {
        SmCacheKey kk = { "testgame", "race", r % 2 ? "a" : "b", 5, 1 };
        sm_cache_put(&kk, NULL, 0) ;   // a zero-length write in between (then overwritten)
        SmWriter w = { 0 };
        build(&big, &w, err, sizeof err);
        if (!sm_cache_put(&kk, w.buf, w.len)) bad++;
        free(w.buf);
        u8 *q;
        size_t m;
        if (sm_cache_get(&kk, &q, &m) && m && !payload_ok(q, m, &big)) bad++;
        free(q);
    }
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    char root[1024];
    if (argc > 2 && !strcmp(argv[1], "--race-child")) {
        sm_cache_set_root(argv[2]);
        sm_cache_set_enabled(true);
        return race_child();
    }
    if (argc > 1) {
        snprintf(root, sizeof root, "%s/core_cache_test.%ld", argv[1], (long)getpid());
    } else {
        const char *t = getenv("TMPDIR");
        if (!t || !*t) t = getenv("TEMP");   // Windows
        snprintf(root, sizeof root, "%s/core_cache_test.%ld", t && *t ? t : "/tmp", (long)getpid());
    }
    sm_cache_set_root(root);
    sm_cache_set_enabled(true);
    CHECK(sm_cache_root() != NULL);
    printf("root %s\n", sm_cache_root());

    SmCacheKey k = { "testgame", "blob", "fighter/Fox/FitFox.pac", 0x1234, 1 };
    Build b = { 100000, 7, 0, false };
    u8 *p;
    size_t n;
    bool hit;
    char err[128];

    // miss, build, store; then a hit that doesn't build
    CHECK(!sm_cache_get(&k, &p, &n));
    CHECK(sm_cache_get_or_build(&k, build, &b, &p, &n, &hit, err, sizeof err));
    CHECK(!hit && b.calls == 1 && payload_ok(p, n, &b));
    free(p);
    CHECK(sm_cache_get_or_build(&k, build, &b, &p, &n, &hit, err, sizeof err));
    CHECK(hit && b.calls == 1 && payload_ok(p, n, &b));
    free(p);

    // every part of the key counts: source, version, item case, kind, game
    SmCacheKey k2 = k;
    k2.source = 0x1235;
    CHECK(!sm_cache_get(&k2, &p, &n));
    k2 = k, k2.version = 2;
    CHECK(!sm_cache_get(&k2, &p, &n));
    k2 = k, k2.item = "fighter/fox/fitfox.pac";   // same sanitized name, different key
    CHECK(!sm_cache_get(&k2, &p, &n));
    k2 = k, k2.kind = "other";
    CHECK(!sm_cache_get(&k2, &p, &n));
    k2 = k, k2.game = "othergame";
    CHECK(!sm_cache_get(&k2, &p, &n));

    // a damaged payload is rejected and rebuilt; the rebuilt entry reads back
    char path[1200];
    CHECK(sm_cache_entry_path(&k, path, sizeof path) != NULL);
    flip_byte(path, 10);
    sm_cache_stats_reset();
    CHECK(!sm_cache_get(&k, &p, &n));
    CHECK(sm_cache_stats().rejected == 1);
    CHECK(sm_cache_get_or_build(&k, build, &b, &p, &n, &hit, err, sizeof err));
    CHECK(!hit && b.calls == 2 && payload_ok(p, n, &b));
    free(p);
    CHECK(sm_cache_get(&k, &p, &n) && payload_ok(p, n, &b));
    free(p);

    // a truncated entry and a damaged header are rejected too
    CHECK(truncate(path, 5000) == 0);
    CHECK(!sm_cache_get(&k, &p, &n));
    CHECK(sm_cache_get_or_build(&k, build, &b, &p, &n, &hit, err, sizeof err) && !hit);
    free(p);
    flip_byte(path, (long)b.n + 30);   // inside the name
    CHECK(!sm_cache_get(&k, &p, &n));
    CHECK(sm_cache_remove(&k));

    // a re-bake keeps only its own copy (sm_cache_put_sole): the item's older entries go, other items and kinds stay
    {
        const u8 one = 1;
        SmCacheKey a1 = { "testgame", "sole", "3/1", 11, 1 }, a2 = { "testgame", "sole", "3/1", 12, 1 }, a3 = { "testgame", "sole", "3/1", 12, 2 };
        SmCacheKey other = { "testgame", "sole", "3/1c", 11, 1 }, near = { "testgame", "sole", "3_1", 11, 1 }, kind2 = { "testgame", "sole2", "3/1", 11, 1 };
        CHECK(sm_cache_put(&a1, &one, 1) && sm_cache_put(&a2, &one, 1) && sm_cache_put(&other, &one, 1));
        CHECK(sm_cache_put(&near, &one, 1) && sm_cache_put(&kind2, &one, 1));   // ("3_1" sanitizes to 3/1's file name: its header keeps it apart)
        u32 gone = 9;
        CHECK(sm_cache_put_sole(&a3, &one, 1, &gone) && gone == 2);
        CHECK(sm_cache_has(&a3, NULL) && !sm_cache_has(&a1, NULL) && !sm_cache_has(&a2, NULL));
        CHECK(sm_cache_has(&other, NULL) && sm_cache_has(&near, NULL) && sm_cache_has(&kind2, NULL));
        // the sweep of a store that grew before: the newest of each item stays
        SmCacheKey b1 = { "testgame", "sole2", "3/1", 21, 1 };
        char bp[1200];
        CHECK(sm_cache_put(&b1, &one, 1) && sm_cache_entry_path(&kind2, bp, sizeof bp));
        struct utimbuf old = { 1000000000, 1000000000 };
        CHECK(utime(bp, &old) == 0);
        u32 pruned = 0;
        u64 pb = 0;
        CHECK(sm_cache_prune_kind("testgame", "sole2", &pruned, &pb) && pruned == 1 && pb > 0);
        CHECK(sm_cache_has(&b1, NULL) && !sm_cache_has(&kind2, NULL));
        CHECK(sm_cache_prune_kind("testgame", "sole", &pruned, &pb) && pruned == 0);
    }

    // a failed build stores nothing
    Build bf = { 10, 1, 0, true };
    SmCacheKey kf = { "testgame", "blob", "fails", 1, 1 };
    CHECK(!sm_cache_get_or_build(&kf, build, &bf, &p, &n, &hit, err, sizeof err));
    CHECK(!strcmp(err, "asked to fail") && !sm_cache_get(&kf, &p, &n));

    // an empty payload is a valid entry
    Build b0 = { 0, 0, 0, false };
    SmCacheKey k0 = { "testgame", "blob", "", 9, 1 };
    CHECK(sm_cache_get_or_build(&k0, build, &b0, &p, &n, &hit, err, sizeof err) && n == 0);
    free(p);
    CHECK(sm_cache_get(&k0, &p, &n) && n == 0);
    free(p);

    // off: always builds, never reads
    sm_cache_set_enabled(false);
    b.calls = 0;
    CHECK(sm_cache_get_or_build(&k, build, &b, &p, &n, &hit, err, sizeof err) && !hit && b.calls == 1);
    free(p);
    sm_cache_set_enabled(true);

    // concurrent writers: several processes rebuild and rewrite the same keys (large payloads) while
    // reading them; every read is either a miss or the exact payload, and no temp file is left
    int kids_bad = 0;
#ifdef _WIN32
    // No fork: the children are this program again (--race-child ROOT), started together.
    intptr_t kid[KIDS];
    for (int c = 0; c < KIDS; c++) kid[c] = _spawnl(_P_NOWAIT, argv[0], argv[0], "--race-child", root, NULL);
    for (int c = 0; c < KIDS; c++) {
        int st = 1;
        if (kid[c] == -1 || _cwait(&st, kid[c], 0) == -1 || st) kids_bad++;
    }
#else
    for (int c = 0; c < KIDS; c++)
        if (fork() == 0) _exit(race_child());
    for (int c = 0; c < KIDS; c++) {
        int st = 0;
        wait(&st);
        if (!WIFEXITED(st) || WEXITSTATUS(st)) kids_bad++;
    }
#endif
    CHECK(kids_bad == 0);
    s_tmp_left = 0;
    sm_cache_walk("testgame", count_tmp, NULL);
    CHECK(s_tmp_left == 0);

    // sm_cache_file_hash: the whole file's hash, remembered by its stat identity in the process and in the cache; a later
    // "run" (the memo dropped) reads the cache's entry, not the file (the theme library's launch: research/perf/launch.md)
    {
        char fp[1100];
        snprintf(fp, sizeof fp, "%s/filehash_src.bin", root);
        static u8 body[300000];
        for (u32 i = 0; i < sizeof body; i++) body[i] = (u8)(i * 7u + 3u);
        FILE *f = fopen(fp, "wb");
        CHECK(f && fwrite(body, 1, sizeof body, f) == sizeof body);
        if (f) fclose(f);
        const u64 seed = 0x54484D46ull, want = sm_hash64(body, sizeof body, seed);
        u64 h = 0, sz = 0, reads = sm_cache_stats().files_hashed;
        CHECK(sm_cache_file_hash(fp, seed, &h, &sz) && h == want && sz == sizeof body);
        CHECK(sm_cache_stats().files_hashed == reads + 1);
        CHECK(sm_cache_file_hash(fp, seed, &h, &sz) && h == want);   // the process memo
        CHECK(sm_cache_file_hash(fp, seed ^ 1, &h, &sz) && h == sm_hash64(body, sizeof body, seed ^ 1));   // another seed: its own
        reads = sm_cache_stats().files_hashed;
        sm_cache_file_hash_forget();
        CHECK(sm_cache_file_hash(fp, seed, &h, &sz) && h == want && sz == sizeof body);   // the cache's entry: no read
        CHECK(sm_cache_stats().files_hashed == reads);
        // a changed file (another size) is read again
        f = fopen(fp, "wb");
        CHECK(f && fwrite(body, 1, sizeof body / 2, f) == sizeof body / 2);
        if (f) fclose(f);
        sm_cache_file_hash_forget();
        CHECK(sm_cache_file_hash(fp, seed, &h, &sz) && h == sm_hash64(body, sizeof body / 2, seed) && sz == sizeof body / 2);
        CHECK(sm_cache_stats().files_hashed == reads + 1);
        // with the cache off: read every time the memo doesn't have it, the same value
        sm_cache_set_enabled(false);
        sm_cache_file_hash_forget();
        CHECK(sm_cache_file_hash(fp, seed, &h, &sz) && h == sm_hash64(body, sizeof body / 2, seed));
        CHECK(sm_cache_stats().files_hashed == reads + 2);
        sm_cache_set_enabled(true);
        snprintf(fp, sizeof fp, "%s/filehash_missing.bin", root);
        CHECK(!sm_cache_file_hash(fp, seed, &h, &sz) && h == 0 && sz == 0);
        CHECK(!sm_cache_file_hash(root, seed, &h, &sz));   // a directory: not a file
    }

    // clean up the test root
    char cmd[1200];
#ifdef _WIN32
    for (char *c = root; *c; c++)
        if (*c == '/') *c = '\\';
    snprintf(cmd, sizeof cmd, "rmdir /s /q \"%s\"", root);
#else
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
#endif
    if (system(cmd) != 0) printf("(could not remove %s)\n", root);
    printf(s_fail ? "core_cache: %d FAILED\n" : "core_cache: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
