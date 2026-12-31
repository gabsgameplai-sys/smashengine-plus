// sm4sh_disc_folder — Smash 4 given as folders of extracted titles (sm4sh_disc.h), on a made-up layout, no game data:
//   1. each title's id and version come from its code/app.xml (the version in hex there), else its meta/meta.xml (in
//      decimal): an update whose meta.xml carries the base game's id, as the 1.1.7 update's does, is still the update,
//      not a second base game;
//   2. the folder's identity for the import cache (sm4sh_disc_folder_fingerprint) is nonzero, the same for a copy of the
//      titles somewhere else, and different when a file's bytes change, when a file is added and when a title is gone;
//      a folder without a cache (the cache off) gives 0, as a .wua's fingerprint does.
//
//   build/sm4sh_disc_folder DIR   (DIR: a scratch folder of its own, made and emptied here)
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sm4sh_disc.h"
#include "sm_cache.h"

#ifdef _WIN32
#include <direct.h>
#define mkdir_one(p) _mkdir(p)
#else
#define mkdir_one(p) mkdir(p, 0755)
#endif

static int s_fail;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            s_fail = 1;                                                 \
        }                                                               \
    } while (0)

static void mkdirs(const char *path)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir_one(p);
            *s = '/';
        }
    mkdir_one(p);
}

// `path` and everything under it removed, in C (no shell: Windows has no rm). True when it's gone (or was never there).
static bool rm_tree(const char *path)
{
    struct stat st;
#ifdef _WIN32
    if (stat(path, &st) != 0) return true;
#else
    if (lstat(path, &st) != 0) return true;   // (a link is removed, never followed)
#endif
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) return false;
        struct dirent *e;
        char p[1400];
        while ((e = readdir(d)))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
                snprintf(p, sizeof p, "%s/%s", path, e->d_name);
                rm_tree(p);
            }
        closedir(d);
        return rmdir(path) == 0;
    }
    return remove(path) == 0;
}

static void put(const char *root, const char *rel, const void *b, size_t n)
{
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", root, rel);
    char *slash = strrchr(p, '/');
    *slash = 0;
    mkdirs(p);
    *slash = '/';
    FILE *f = fopen(p, "wb");
    if (!f) { printf("FAIL: can't write %s\n", p); exit(1); }
    fwrite(b, 1, n, f);
    fclose(f);
}
static void puts_(const char *root, const char *rel, const char *s) { put(root, rel, s, strlen(s)); }

// A title folder: meta/meta.xml with `meta_id` (decimal version), code/app.xml with `app_id` (hex version) unless NULL,
// and its content files.
static void title(const char *root, const char *meta_id, const char *app_id, unsigned ver, const char *const *files)
{
    char x[512];
    snprintf(x, sizeof x, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<menu type=\"complex\" access=\"777\">\n"
                          "  <title_id type=\"hexBinary\" length=\"8\">%s</title_id>\n"
                          "  <title_version type=\"unsignedInt\" length=\"4\">%u</title_version>\n</menu>\n", meta_id, ver);
    puts_(root, "meta/meta.xml", x);
    if (app_id) {
        snprintf(x, sizeof x, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<app type=\"complex\" access=\"777\">\n"
                              "  <version type=\"unsignedInt\" length=\"4\">16</version>\n"
                              "  <title_id type=\"hexBinary\" length=\"8\">%s</title_id>\n"
                              "  <title_version type=\"hexBinary\" length=\"2\">%04X</title_version>\n</app>\n", app_id, ver);
        puts_(root, "code/app.xml", x);
    }
    for (int i = 0; files && files[i]; i++) {
        char b[4096];
        for (size_t k = 0; k < sizeof b; k++) b[k] = (char)(k * 31u + (unsigned)i * 7u + ver);
        put(root, files[i], b, sizeof b);
    }
}

// The base game, the 1.1.7 update (its meta.xml with the base game's id, as the real one's) and the DLC under `dir`.
static void layout(const char *dir)
{
    char r[1024];
    static const char *const kBase[] = { "content/ls", "content/dt00", "content/dt01", "content/movie/a.mp4", NULL };
    static const char *const kUpd[] = { "content/patch/patchlist", "content/patch/resource", "content/patch/data/fighter/x.bin", NULL };
    static const char *const kDlc[] = { "content/patch/data/fighter/y.bin", NULL };
    snprintf(r, sizeof r, "%s/Smash Game", dir);
    title(r, "0005000010144F00", "0005000010144F00", 16, kBase);
    snprintf(r, sizeof r, "%s/Smash Update", dir);
    title(r, "0005000010144F00", "0005000E10144F00", 304, kUpd);
    snprintf(r, sizeof r, "%s/Smash DLC", dir);
    title(r, "0005000C10144F00", "0005000C10144F00", 96, kDlc);
}

static Sm4shDisc *open_dir(const char *dir)
{
    char err[256] = "";
    Sm4shDisc *d = sm4sh_disc_open(dir, err, sizeof err);
    CHECK(d, "%s doesn't open: %s", dir, err);
    return d;
}

static u64 fingerprint(const char *dir)
{
    Sm4shDisc *d = open_dir(dir);
    if (!d) return 0;
    u64 f = sm4sh_disc_folder_fingerprint(d);
    sm4sh_disc_close(d);
    return f;
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: sm4sh_disc_folder DIR\n"); return 2; }
    const char *dir = argv[1];
    if (!rm_tree(dir)) printf("note: couldn't empty %s\n", dir);   // (its own folder, given by the test's command)
    mkdirs(dir);
    char a[1024], b[1024], c[1024], e[1024], m[1024], cache[1024];
    snprintf(a, sizeof a, "%s/a", dir);
    snprintf(b, sizeof b, "%s/elsewhere/b", dir);
    snprintf(c, sizeof c, "%s/c", dir);
    snprintf(e, sizeof e, "%s/e", dir);
    snprintf(m, sizeof m, "%s/m", dir);
    snprintf(cache, sizeof cache, "%s/cache", dir);

    sm_cache_set_root(cache);   // (its own: never the player's import cache, whatever $SM_CACHE_DIR says)

    // 1. the titles' ids from code/app.xml
    layout(a);
    Sm4shDisc *d = open_dir(a);
    if (d) {
        CHECK(sm4sh_disc_title_id(d, SM4SH_TITLE_GAME) == 0x0005000010144F00ull, "base id %016llx", (unsigned long long)sm4sh_disc_title_id(d, SM4SH_TITLE_GAME));
        CHECK(sm4sh_disc_version(d, SM4SH_TITLE_GAME) == 16, "base version %u", (unsigned)sm4sh_disc_version(d, SM4SH_TITLE_GAME));
        CHECK(sm4sh_disc_has_title(d, SM4SH_TITLE_UPDATE), "the update (meta.xml with the base game's id) isn't taken as the update");
        CHECK(sm4sh_disc_title_id(d, SM4SH_TITLE_UPDATE) == 0x0005000E10144F00ull, "update id %016llx", (unsigned long long)sm4sh_disc_title_id(d, SM4SH_TITLE_UPDATE));
        CHECK(sm4sh_disc_version(d, SM4SH_TITLE_UPDATE) == 304, "update version %u (app.xml's hex 0130)", (unsigned)sm4sh_disc_version(d, SM4SH_TITLE_UPDATE));
        CHECK(sm4sh_disc_effective_version(d) == 304, "effective version %u", (unsigned)sm4sh_disc_effective_version(d));
        CHECK(sm4sh_disc_has_title(d, SM4SH_TITLE_DLC) && sm4sh_disc_version(d, SM4SH_TITLE_DLC) == 96, "the DLC");
        CHECK(!sm4sh_disc_is_wua(d), "a folder isn't a .wua");
        sm_cache_set_enabled(false);
        CHECK(sm4sh_disc_folder_fingerprint(d) == 0, "the cache off: a folder's identity is 0, not %016llx",
              (unsigned long long)sm4sh_disc_folder_fingerprint(d));
        sm_cache_set_enabled(true);
        sm4sh_disc_close(d);
    }
    // A title without code/app.xml: meta.xml's id and decimal version.
    {
        char r[1100];
        snprintf(r, sizeof r, "%s/0005000010144f00_v16", m);
        title(r, "0005000010144F00", NULL, 16, NULL);
        snprintf(r, sizeof r, "%s/0005000e10144f00_v304", m);
        title(r, "0005000E10144F00", NULL, 304, NULL);
        Sm4shDisc *dm = open_dir(m);
        if (dm) {
            CHECK(sm4sh_disc_version(dm, SM4SH_TITLE_GAME) == 16 && sm4sh_disc_has_title(dm, SM4SH_TITLE_UPDATE) &&
                      sm4sh_disc_version(dm, SM4SH_TITLE_UPDATE) == 304,
                  "meta.xml only: base v%u, update %d v%u", (unsigned)sm4sh_disc_version(dm, SM4SH_TITLE_GAME),
                  (int)sm4sh_disc_has_title(dm, SM4SH_TITLE_UPDATE), (unsigned)sm4sh_disc_version(dm, SM4SH_TITLE_UPDATE));
            sm4sh_disc_close(dm);
        }
    }

    // 2. the folder's identity
    CHECK(sm_cache_enabled(), "the cache at %s", cache);
    const u64 fa = fingerprint(a);
    CHECK(fa != 0, "a folder of titles has an identity (it was 0: every Smash 4 cache key failed)");
    layout(b);   // (the same files, another path)
    const u64 fb = fingerprint(b);
    CHECK(fb == fa, "a copy elsewhere: %016llx, the original %016llx", (unsigned long long)fb, (unsigned long long)fa);
    layout(c);   // one of the update's files' bytes changed, its size kept
    {
        char x[4096];
        memset(x, 0x5A, sizeof x);
        put(c, "Smash Update/content/patch/resource", x, sizeof x);
    }
    const u64 fc = fingerprint(c);
    CHECK(fc && fc != fa, "a changed file: %016llx, the original %016llx", (unsigned long long)fc, (unsigned long long)fa);
    puts_(c, "Smash DLC/content/patch/data/fighter/z.bin", "new");   // a file added (c's own memo is from before: a new path)
    CHECK(rename(c, e) == 0, "%s not moved to %s", c, e);
    const u64 fe = fingerprint(e);
    CHECK(fe && fe != fc && fe != fa, "a file added: %016llx", (unsigned long long)fe);
    char gone[1100];
    snprintf(gone, sizeof gone, "%s/Smash DLC", b);   // a title gone
    CHECK(rm_tree(gone), "%s not removed", gone);
    const u64 fb2 = fingerprint(b);
    CHECK(fb2 && fb2 != fa, "the DLC gone: %016llx, with it %016llx", (unsigned long long)fb2, (unsigned long long)fa);

    if (!rm_tree(dir)) printf("note: couldn't remove %s\n", dir);
    printf("%s\n", s_fail ? "sm4sh_disc_folder: FAILED" : "sm4sh_disc_folder: ok");
    return s_fail;
}
