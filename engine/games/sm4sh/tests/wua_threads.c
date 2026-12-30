// wua_threads — Smash 4's .wua archive read from several threads at once, as the app reads it (importer jobs building a
// match's assets and models while the main thread reads the HUD, the signs, the names and the effects). Each thread
// reads the same files in its own order, over and over, and every read must give the bytes one thread alone read.
// Before the archive's lock (SM_LOCK_SM4SH_WUA, sm4sh_wua.c), interleaved reads shared one block cache and file
// position and handed out other files' bytes: the playtest's T-posed and vanishing fighters (docs/PLAYTEST.md §16).
//
//   sm4sh_wua_threads [--wua IMAGE]
// SKIPs (77) without the image, or when it is folders of titles (no shared reader there).
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_disc.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm_assets.h"   // sm_hash64
#include "sm_imagepath.h"
#include "sm_lock.h"

#define NFILES 48
#define NTHREADS 4
#define ROUNDS 6

typedef struct File { char path[160]; u32 size; u64 hash; } File;
static File s_f[NFILES];
static int s_n;
static Sm4shFs *s_fs;

// The app's lock hook (importer.c): one recursive mutex per domain.
static pthread_mutex_t s_mu[16];
static bool lock_fn(void *user, s32 d, SmLockOp op)
{
    (void)user;
    if (d < 0 || d >= 16) return true;
    if (op == SM_LOCK_OP_TRY) return pthread_mutex_trylock(&s_mu[d]) == 0;
    if (op == SM_LOCK_OP_LOCK) pthread_mutex_lock(&s_mu[d]);
    else pthread_mutex_unlock(&s_mu[d]);
    return true;
}

// Fighters' motion packs and params, the files a match's assets read: a spread of sizes over many blocks.
static void pick(const char *path, u32 size, u32 flags, void *user)
{
    (void)flags, (void)user;
    if (s_n >= NFILES || size < 0x4000 || size > (3u << 20)) return;
    if (!strstr(path, "/motion/") && !strstr(path, "param/")) return;
    const size_t l = strlen(path);
    if (!l || path[l - 1] == '/' || l >= sizeof s_f[0].path) return;
    snprintf(s_f[s_n].path, sizeof s_f[0].path, "%s", path);
    s_f[s_n++].size = size;
}

static void *reader(void *arg)
{
    const int t = (int)(size_t)arg;
    size_t bad = 0;
    for (int r = 0; r < ROUNDS; r++)
        for (int k = 0; k < s_n; k++) {
            const int i = (k * (2 * t + 1) + r * 7 + t * 11) % s_n;   // (each thread its own order)
            u32 n = 0;
            u8 *b = sm4sh_fs_read(s_fs, s_f[i].path, &n);
            if (!b || n != s_f[i].size || sm_hash64(b, n, 0) != s_f[i].hash) {
                if (bad < 4) printf("FAIL: thread %d round %d: %s read %s\n", t, r, s_f[i].path, b ? "other bytes" : "nothing");
                bad++;
            }
            free(b);
        }
    return (void *)bad;
}

int main(int argc, char **argv)
{
    const char *img = SM_IMAGE_SM4SH();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--wua") && i + 1 < argc) img = argv[++i];
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 77;
    }
    if (!sm4sh_disc_is_wua(sm4sh_loader_disc())) {
        printf("SKIP: the image is folders of titles (each read opens its own file)\n");
        return 77;
    }
    s_fs = sm4sh_loader_fs();
    sm4sh_fs_walk_prefix(s_fs, "fighter/", pick, NULL);
    sm4sh_fs_walk_prefix(s_fs, "param/", pick, NULL);
    int kept = 0;
    for (int i = 0; i < s_n; i++) {   // the reference: one thread, no lock needed (an entry the archive doesn't hold is left out)
        u32 n = 0;
        u8 *b = sm4sh_fs_read(s_fs, s_f[i].path, &n);
        if (!b) continue;
        s_f[kept] = s_f[i];
        s_f[kept].size = n;
        s_f[kept++].hash = sm_hash64(b, n, 0);
        free(b);
    }
    s_n = kept;
    if (s_n < 8) {
        printf("FAIL: only %d files picked\n", s_n);
        return 1;
    }
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    for (int d = 0; d < 16; d++) pthread_mutex_init(&s_mu[d], &a);
    sm_lock_install(lock_fn, NULL);
    pthread_t th[NTHREADS];
    for (int t = 0; t < NTHREADS; t++) pthread_create(&th[t], NULL, reader, (void *)(size_t)t);
    size_t bad = 0;
    for (int t = 0; t < NTHREADS; t++) {
        void *r;
        pthread_join(th[t], &r);
        bad += (size_t)r;
    }
    sm_lock_install(NULL, NULL);
    const size_t reads = (size_t)NTHREADS * ROUNDS * (size_t)s_n;
    printf("%s: %zu reads of %d files on %d threads, %zu wrong\n", bad ? "FAILED" : "passed", reads, s_n, NTHREADS, bad);
    return bad ? 1 : 0;
}
