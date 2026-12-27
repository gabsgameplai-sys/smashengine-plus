// render_imgcache — the UI images through the import cache (rm_cache.h rm_cache_image): an image comes back exactly
// as built (compressed in the entry when zlib is in), a second ask reads it without building, and a rebuild under
// new inputs leaves the item one copy (sm_cache_put_sole). No game data needed.
#include "rm_cache.h"
#include "sm_cache.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

typedef struct Want { u16 w, h; u8 seed; int calls; } Want;

static bool build(void *user, RmImage *out)
{
    Want *b = user;
    b->calls++;
    out->w = b->w, out->h = b->h;
    out->rgba = malloc((size_t)b->w * b->h * 4);
    for (u32 y = 0; y < b->h; y++)   // (a gradient with flat runs and some noise, as a render has)
        for (u32 x = 0; x < b->w; x++) {
            u8 *p = out->rgba + ((size_t)y * b->w + x) * 4;
            p[0] = (u8)(x + b->seed), p[1] = (u8)(y * 3), p[2] = (u8)((x * y) ^ b->seed), p[3] = x < b->w / 3 ? 0 : 255;
        }
    return true;
}

static bool same(const RmImage *im, const Want *b)
{
    RmImage ref = { 0 };
    Want c = *b;
    build(&c, &ref);
    const bool ok = im->w == ref.w && im->h == ref.h && !memcmp(im->rgba, ref.rgba, (size_t)ref.w * ref.h * 4);
    rm_image_free(&ref);
    return ok;
}

static int count_files(const char *dir, u64 *bytes)
{
    int n = 0;
    *bytes = 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        const size_t l = strlen(e->d_name);
        if (l < 4 || strcmp(e->d_name + l - 4, ".smc")) continue;
        char p[1200];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (!stat(p, &st)) n++, *bytes += (u64)st.st_size;
    }
    closedir(d);
    return n;
}

int main(int argc, char **argv)
{
    (void)argc, (void)argv;
    char root[512];
    const char *t = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/render_imgcache.%ld", t && *t ? t : "/tmp", (long)getpid());
    sm_cache_mkdirs(root);
    sm_cache_set_root(root);
    sm_cache_set_enabled(true);

    Want b = { 640, 480, 7, 0 };
    SmCacheKey k = { "testgame", "art", "chara_3/1/0", 0x1234, 1 };
    RmImage im;
    bool hit = true;
    CHECK(rm_cache_image(&k, build, &b, &im, &hit) && !hit && b.calls == 1 && same(&im, &b));
    rm_image_free(&im);
    CHECK(rm_cache_image(&k, build, &b, &im, &hit) && hit && b.calls == 1 && same(&im, &b));
    rm_image_free(&im);

    char dir[700];
    snprintf(dir, sizeof dir, "%s/testgame/art", root);
    u64 bytes = 0;
    CHECK(count_files(dir, &bytes) == 1);
#ifdef RM_ZLIB
    CHECK(bytes < (u64)b.w * b.h * 4 / 2);   // (compressed well below the raw pixels)
#endif
    printf("entry: %llu bytes for %u raw\n", (unsigned long long)bytes, (unsigned)(b.w * b.h * 4));

    // new inputs (the game image, the art code): built again, and the item keeps one copy
    Want b2 = { 640, 480, 9, 0 };
    SmCacheKey k2 = k;
    k2.source = 0x5678;
    CHECK(rm_cache_image(&k2, build, &b2, &im, &hit) && !hit && b2.calls == 1 && same(&im, &b2));
    rm_image_free(&im);
    CHECK(count_files(dir, &bytes) == 1);
    // another item beside it stays
    SmCacheKey k3 = k;
    k3.item = "chara_3/2/0";
    CHECK(rm_cache_image(&k3, build, &b, &im, &hit) && !hit);
    rm_image_free(&im);
    CHECK(count_files(dir, &bytes) == 2);

    // a damaged entry is rebuilt
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        const size_t l = strlen(e->d_name);
        if (l < 4 || strcmp(e->d_name + l - 4, ".smc")) continue;
        char p[1200];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        FILE *f = fopen(p, "r+b");
        if (f) fseek(f, -16, SEEK_END), fputc(0x5A, f), fputc(0xA5, f), fclose(f);
    }
    if (d) closedir(d);
    b2.calls = 0;
    CHECK(rm_cache_image(&k2, build, &b2, &im, &hit) && !hit && b2.calls == 1 && same(&im, &b2));
    rm_image_free(&im);

    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) { }
    printf(s_fail ? "%d FAILED\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
