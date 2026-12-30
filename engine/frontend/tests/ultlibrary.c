// frontend_ultlibrary — Ultimate in the game library follows its data.arc, never READY without its fighters (FIX1227, a player's report:
// a data.arc replaced at the same path showed READY with no fighters, "Ultimate's kind 0 is not mario in this data.arc"):
//   1. a source file replaced at its path while the program runs gets a new fingerprint (sm_cache_fingerprint_file follows the file's
//      stat identity, not only its path), so the preparation's stamps and the library see the new copy.
//   2. a game open whose part left it out (none of its fighters load) is never READY: the card fails with the reason.
//   3. with $ULT_ARC (the player's own data.arc) and ultx: the start-up path (the library's active source opened by gamedata_open,
//      with an empty import cache: no label lists, no move scripts) prepares it first, so its fighters are named and the card is READY
//      with them; a stamp from another data.arc (the copy it replaced) is prepared again.
// Everything goes to a scratch cache ($ULTPREP_TEST_DIR, else $TMPDIR), removed at the end.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fsession.h"
#include "gamedata.h"
#include "library.h"
#include "manifest.h"
#include "sm_cache.h"
#include "ult_fs.h"
#include "ultprep.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static long fsize(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 ? (long)st.st_size : -1;
}

static bool write_file(const char *p, const char *text, size_t n)
{
    FILE *f = fopen(p, "wb");
    if (!f) return false;
    bool ok = fwrite(text, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static void rm_rf(const char *dir)
{
    char cmd[1400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd) != 0) printf("note: could not remove %s\n", dir);
}

static bool ult_entry(LibraryEntry *out)
{
    LibraryEntry le[16];
    s32 n = library_list(le, 16);
    for (s32 i = 0; i < n; i++)
        if (le[i].game == MGAME_ULTIMATE) {
            *out = le[i];
            return true;
        }
    return false;
}

int main(void)
{
    const char *base = getenv("ULTPREP_TEST_DIR");
    if (!base || !*base) base = getenv("TMPDIR");
    if (!base || !*base) base = "/tmp";
    char root[1024], cache[1100], p[1300], err[600];
    snprintf(root, sizeof root, "%s/frontend_ultlibrary.%d", base, (int)getpid());
    snprintf(cache, sizeof cache, "%s/cache", root);
    sm_cache_mkdirs(cache);
    setenv("SM_CACHE_DIR", cache, 1);   // (the preparation's labels and move scripts go to the scratch cache's ultimate/ tree)
    unsetenv("SM_CACHE");
    unsetenv("ULT_LABELS_DIR"), unsetenv("ULT_ACMD_DIR"), unsetenv("ULT_EXTRACT_DIR");
    setenv("SM_IMPORT_REPORT", "off", 1);
    const char *proxies[] = { "HTTPS_PROXY", "HTTP_PROXY", "ALL_PROXY", "https_proxy", "http_proxy", "all_proxy" };
    for (size_t i = 0; i < sizeof proxies / sizeof proxies[0]; i++) setenv(proxies[i], "http://127.0.0.1:9", 1);

    // 1. a file replaced at its path: a new fingerprint (the memo of the old one isn't answered)
    {
        snprintf(p, sizeof p, "%s/source.bin", root);
        static char a[1 << 16], b[(1 << 16) + 4096];
        memset(a, 'a', sizeof a), memset(b, 'b', sizeof b);
        CHECK(write_file(p, a, sizeof a), "cannot write %s", p);
        const u64 fa = sm_cache_fingerprint_file(p), fa2 = sm_cache_fingerprint_file(p);
        CHECK(write_file(p, b, sizeof b), "cannot write %s", p);
        const u64 fb = sm_cache_fingerprint_file(p);
        printf("1: fingerprints %016llx %016llx -> %016llx\n", (unsigned long long)fa, (unsigned long long)fa2, (unsigned long long)fb);
        CHECK(fa && fa == fa2, "the same file's fingerprint changed (%016llx, %016llx)", (unsigned long long)fa, (unsigned long long)fa2);
        CHECK(fb && fb != fa, "the replaced file kept the old fingerprint");
    }

    // The library as the app has it at start: one saved source, Ultimate's data.arc (from the library, not $ULT_ARC).
    const char *env_arc = getenv("ULT_ARC");
    char arc[1024] = "";
    if (env_arc) snprintf(arc, sizeof arc, "%s", env_arc);
    unsetenv("ULT_ARC");
    static Manifest m;
    if (manifest_load(&m, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL manifest: %s\n", err);
        return 1;
    }
    char ultx[1024];
    ult_ultx_path(ultx, sizeof ultx);
    if (!arc[0] || fsize(arc) <= 0) {
        printf("2, 3: SKIP (no $ULT_ARC)\n");
    } else if (fsize(ultx) <= 0) {
        printf("2, 3: SKIP (no ultx at %s)\n", ultx);
    } else {
        char list[1200];
        snprintf(list, sizeof list, "%s/library.txt", root);
        char text[1300];
        int tn = snprintf(text, sizeof text, "source\t%s\n", arc);
        CHECK(write_file(list, text, (size_t)tn), "cannot write %s", list);
        // (a stamp from another data.arc, as the copy this one replaced left: prepared again)
        snprintf(p, sizeof p, "%s/ultimate/acmd", cache);
        sm_cache_mkdirs(p);
        snprintf(p, sizeof p, "%s/ultimate/acmd/.source", cache);
        CHECK(write_file(p, "arc 0x0123456789abcdef\nextractor 2\n", 35), "cannot write %s", p);
        CHECK(ultprep_needed(arc), "a fresh cache needs no preparation");
        library_init(list, &m);
        // 3. the start-up path: gamedata_open from the library's active source, then the parts and the cards
        GameDataPaths paths = { 0 };
        CHECK(gamedata_origin(&paths, MGAME_ULTIMATE) == GAMEDATA_FROM_LIBRARY, "Ultimate's source isn't the library's");
        const u32 games = gamedata_open(&paths, 1u << MGAME_ULTIMATE);
        CHECK(games == 1u << MGAME_ULTIMATE, "Ultimate didn't open from the library (%x)", games);
        gamedata_build_parts(&m, games);
        library_pump();
        library_mark_open(MGAME_ULTIMATE);
        snprintf(p, sizeof p, "%s/ultimate/labels/Hashes", cache);
        CHECK(fsize(p) > 0, "the start-up open didn't prepare the labels (%s)", p);
        CHECK(!ultprep_needed(arc), "the preparation is still needed after the start-up open");
        const SessionContent *part = gamedata_part(MGAME_ULTIMATE);
        s32 nf = 0;
        for (s32 i = 0; part && i < part->nroster; i++) nf += part->roster[i].game == MGAME_ULTIMATE;
        printf("3: part games %x, %d Ultimate fighters\n", part ? part->games : 0u, (int)nf);
        CHECK(part && (part->games & (1u << MGAME_ULTIMATE)) && nf >= 80, "Ultimate's part has no fighters (%d)", (int)nf);
        LibraryEntry le;
        CHECK(ult_entry(&le), "no Ultimate card");
        printf("3: card state %d, %d/%d fighters, \"%s\"\n", (int)le.state, (int)le.navailable, (int)le.nfighters, le.detail);
        CHECK(le.state == LIB_READY && le.nfighters >= 80, "the card isn't READY with its fighters (state %d, %d)", (int)le.state, (int)le.nfighters);

        // 2. the same game open with a part that left it out (as before the fix: no label lists): never READY, and says why
        SessionContent *empty = calloc(1, sizeof *empty);
        gamedata_left_out(MGAME_ULTIMATE, "another version of Ultimate, not 13.0.*", "add the romfs (data.arc) of an Ultimate 13.0.* update");
        gamedata_publish_part(MGAME_ULTIMATE, empty);
        CHECK(ult_entry(&le), "no Ultimate card");
        printf("2: card state %d: \"%s\" / \"%s\"\n", (int)le.state, le.detail, le.hint);
        CHECK(le.state == LIB_FAILED, "a game open without its fighters shows state %d (READY is %d)", (int)le.state, (int)LIB_READY);
        CHECK(strstr(le.detail, "not 13.0.*") != NULL, "the card doesn't say why: \"%s\"", le.detail);
        CHECK(strstr(le.hint, "13.0.*") != NULL, "the card doesn't say what to do: \"%s\"", le.hint);
        library_shutdown();
    }
    rm_rf(root);
    if (s_fail) {
        printf("frontend_ultlibrary: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_ultlibrary: ok\n");
    return 0;
}
