// uiart_cachestore — the storage page's logic (cachestore.h; FRONTEND "Storage") on a made-up cache in a scratch root (argv[1]):
// the use per game and kind (portraits, game data, Ultimate's extracted files, the shared entries; the player's own files under the
// root not counted), what a prune would free and then frees, a re-render removing the portraits' kinds alone and a clear the game
// data's entries alone (the importers' own trees, the shared entries and every non-cache file kept), and the portrait size: the
// bake's key moves with it and keeps its item (so a re-bake at the new size replaces the old size's copy through sm_cache_put_sole),
// bake_res_for scales with it, and the stand-in sizes while it moves. No game data. Exit 1 on the first failure.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <utime.h>
#else
#include <utime.h>
#endif

#include "bakeport.h"
#include "cachestore.h"
#include "sm_cache.h"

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

static char s_root[1024];

static void put(const char *game, const char *kind, const char *item, u64 src, size_t len)
{
    u8 *b = calloc(len ? len : 1, 1);
    for (size_t i = 0; i < len; i++) b[i] = (u8)(i * 7u + src);
    SmCacheKey k = { game, kind, item, src, 1 };
    CHECK(sm_cache_put(&k, b, len), "put %s/%s/%s", game, kind, item);
    free(b);
}

static bool has(const char *game, const char *kind, const char *item, u64 src) { return sm_cache_has(&(SmCacheKey){ game, kind, item, src, 1 }, NULL); }

// A plain file (an importer's own, or the player's) of len bytes at <root>/<rel>.
static void file(const char *rel, size_t len)
{
    char p[1400], d[1400];
    snprintf(p, sizeof p, "%s/%s", s_root, rel);
    snprintf(d, sizeof d, "%s", p);
    char *s = strrchr(d, '/');
    if (s) *s = 0, sm_cache_mkdirs(d);
    FILE *f = fopen(p, "wb");
    for (size_t i = 0; f && i < len; i++) fputc((int)(i & 0xFF), f);
    if (f) fclose(f);
}

static bool exists(const char *rel)
{
    char p[1400];
    struct stat st;
    snprintf(p, sizeof p, "%s/%s", s_root, rel);
    return stat(p, &st) == 0;
}

// An entry's file made older (the prune keeps the newest by modification time).
static void age(const char *game, const char *kind, const char *item, u64 src, long secs)
{
    char p[1400];
    struct stat st;
    if (!sm_cache_entry_path(&(SmCacheKey){ game, kind, item, src, 1 }, p, sizeof p) || stat(p, &st) != 0) return;
    struct utimbuf t = { st.st_mtime - secs, st.st_mtime - secs };
    utime(p, &t);
}

static u64 entry_size(size_t payload, const char *game, const char *kind, const char *item)
{
    return 48u + strlen(game) + 1 + strlen(kind) + 1 + strlen(item) + payload;   // (the header and "game/kind/item")
}

static void rm_tree(const char *dir)
{
    char cmd[1400];
#ifdef _WIN32
    snprintf(cmd, sizeof cmd, "rmdir /s /q \"%s\" 2>nul", dir);
#else
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
#endif
    if (system(cmd)) {}
}

static void test_classify(void)
{
    s32 g;
    CHECK(cachestore_classify("melee/bakeport/3_0.0123456789abcdef.smc", &g) == CS_PORTRAITS && g == 1, "melee bakeport");
    CHECK(cachestore_classify("ssb64/cellart/x.smc", &g) == CS_PORTRAITS && g == 0, "ssb64 cellart");
    CHECK(cachestore_classify("brawl/portraitfit/x.smc", &g) == CS_PORTRAITS && g == 2, "brawl portraitfit");
    CHECK(cachestore_classify("ultimate/arc/fighter/mario/model.nutexb", &g) == CS_EXTRACTED && g == 4, "ultimate arc");
    CHECK(cachestore_classify("sm4sh/arc/x", &g) == CS_IMPORTED && g == 3, "an arc folder is Ultimate's alone");
    CHECK(cachestore_classify("melee/fighters/fox.json", &g) == CS_IMPORTED && g == 1, "an importer's tree");
    CHECK(cachestore_classify("melee/common.json", &g) == CS_IMPORTED && g == 1, "an importer's file");
    CHECK(cachestore_classify("ui/bakecells/cells.0123456789abcdef.smc", &g) == CS_KINDS && g == -1, "shared entry");
    CHECK(cachestore_classify("themes/mytheme/theme.toml", &g) == -1, "a theme's file isn't the cache's");
    CHECK(cachestore_classify("playtest_notes/2026-12-26/match.smrep", &g) == -1, "a recording isn't the cache's");
    CHECK(cachestore_classify("import_reports/melee.txt", &g) == -1, "a report isn't the cache's");
    CHECK(cachestore_classify("melee/../x.smc", &g) == -1, "no '..'");
    CHECK(cachestore_portrait_kind("bakeport_v") && !cachestore_portrait_kind("model"), "portrait kinds");
}

static void test_sizes(void)
{
    // (LARGE is the bakes before the setting: the same sides as the old fixed BAKE_RES)
    CHECK(bake_res_for(0.5F, 1152u) == 1152u, "1152 at a big crop: %u", bake_res_for(0.5F, 1152u));
    CHECK(bake_res_for(0.2F, 1152u) == 1920u, "1152 at a 0.2 crop: %u", bake_res_for(0.2F, 1152u));
    CHECK(bake_res_for(0.01F, 1152u) == BAKE_RES_MAX, "1152 capped: %u", bake_res_for(0.01F, 1152u));
    // (the smaller sizes: the same steps scaled, base / 3 apart, at most twice the base)
    CHECK(bake_res_for(0.2F, 768u) == 1280u, "768 at a 0.2 crop: %u", bake_res_for(0.2F, 768u));
    CHECK(bake_res_for(0.01F, 768u) == 1536u, "768 capped: %u", bake_res_for(0.01F, 768u));
    CHECK(bake_res_for(0.5F, 576u) == 576u && bake_res_for(0.01F, 576u) == 1152u, "576");
    for (s32 i = 0; i < BAKE_SIZES; i++) CHECK(bake_size_index(kBakeSizes[i]) == i, "size index %d", (int)i);
    CHECK(bake_size_index(1000u) < 0 && bake_size_index(576u) < 0 && kBakeSizes[0] == BAKE_RES, "the offered sizes");

    // the size this process bakes at, and the stand-ins while it moves
    u32 alt[BAKE_SIZES];
    CHECK(bakeport_res() == BAKE_RES && !bakeport_res_moving() && bakeport_res_alt(alt) == 0, "default size");
    bakeport_set_res(768u, true);
    const s32 na = bakeport_res_alt(alt);
    CHECK(bakeport_res() == 768u && na == 1 && alt[0] == 1152u, "moving to 768: %d stand-ins", (int)na);
    bakeport_set_res(768u, false);
    CHECK(bakeport_res_alt(alt) == 0, "settled: no stand-ins");

    // the key: the size moves its source and keeps its item (sm_cache_put_sole then replaces the old size's copy)
    BakeSpec sp;
    memset(&sp, 0, sizeof sp);
    snprintf(sp.motion, sizeof sp.motion, "win1");
    char ia[64], ib[64], ic[64];
    SmCacheKey ka, kb, kc;
    const u64 game_src = 0xABCDEF0123ull;
    CHECK(bakeport_key_source(game_src, 1, 3, 0, &sp, 1152u, BAKE_SS, ia, sizeof ia, &ka), "key 1152");
    CHECK(bakeport_key_source(game_src, 1, 3, 0, &sp, 768u, BAKE_SS, ib, sizeof ib, &kb), "key 768");
    CHECK(bakeport_key_source(game_src, 1, 3, 0, &sp, 1152u, BAKE_SS, ic, sizeof ic, &kc), "key 1152 again");
    CHECK(!strcmp(ia, ib) && !strcmp(ka.kind, kb.kind) && ka.version == kb.version, "the item and kind don't change with the size");
    CHECK(ka.source != kb.source, "the size moves the source");
    CHECK(ka.source == kc.source, "the same size, the same key");
    ka.item = ia, kb.item = ib;
    const u8 big[64] = { 1 }, small[32] = { 2 };
    CHECK(sm_cache_put(&ka, big, sizeof big), "the LARGE bake");
    u32 removed = 0;
    CHECK(sm_cache_put_sole(&kb, small, sizeof small, &removed) && removed == 1, "the MEDIUM bake replaces it (%u removed)", removed);
    CHECK(!sm_cache_has(&ka, NULL) && sm_cache_has(&kb, NULL), "only the new size's copy is left");
    bakeport_set_res(BAKE_RES, false);
}

static void build(void)
{
    rm_tree(s_root);
    sm_cache_mkdirs(s_root);
    // Melee: two bakes, one of them with an old copy; a 2D portrait; models and sounds; an importer's tree
    put("melee", "bakeport", "3/0", 11, 1000);
    put("melee", "bakeport", "3/0", 12, 1000);   // (the newer copy)
    age("melee", "bakeport", "3/0", 11, 3600);
    put("melee", "bakeport", "5/0", 13, 2000);
    put("melee", "portrait", "3/0", 14, 300);
    put("melee", "assets", "fox", 15, 5000);
    put("melee", "sound", "bank0", 16, 7000);
    file("melee/fighters/fox.json", 400);
    // SSB64: cell art and art
    put("ssb64", "cellart", "0", 21, 100);
    put("ssb64", "art", "0", 22, 900);
    // Ultimate: a bake, an extracted file, a model
    put("ultimate", "bakeport", "1/0", 31, 3000);
    file("ultimate/arc/fighter/mario/model.numdlb", 6000);
    put("ultimate", "assets", "mario", 32, 4000);
    // shared entries, and the player's own files under the root (never counted, never removed)
    put("ui", "bakecells", "cells", 41, 800);
    put("gpu", "progset", "melee.scan", 42, 200);
    file("themes/mine/theme.toml", 50);
    file("playtest_notes/a/match.smrep", 70);
    file("import_reports/melee.txt", 30);
    file("melee/notes.smc.txt", 10);   // (a name that only looks like an entry's)
}

static void test_measure(void)
{
    build();
    CacheUsage u;
    CHECK(cachestore_measure(&u) && u.ok, "measure");
    const u64 bp = entry_size(1000, "melee", "bakeport", "3/0") * 2 + entry_size(2000, "melee", "bakeport", "5/0");
    CHECK(u.bakes[1] == bp, "melee's bakes %llu (want %llu)", (unsigned long long)u.bakes[1], (unsigned long long)bp);
    CHECK(u.bytes[1][CS_PORTRAITS] == bp + entry_size(300, "melee", "portrait", "3/0"), "melee's portraits");
    CHECK(u.files[1][CS_PORTRAITS] == 4 && u.files[1][CS_IMPORTED] == 4, "melee's files %llu %llu", (unsigned long long)u.files[1][CS_PORTRAITS],
          (unsigned long long)u.files[1][CS_IMPORTED]);
    CHECK(u.bytes[1][CS_IMPORTED] == entry_size(5000, "melee", "assets", "fox") + entry_size(7000, "melee", "sound", "bank0") + 400 + 10,
          "melee's game data %llu", (unsigned long long)u.bytes[1][CS_IMPORTED]);
    CHECK(u.bytes[0][CS_PORTRAITS] == entry_size(100, "ssb64", "cellart", "0") && u.bytes[0][CS_IMPORTED] == entry_size(900, "ssb64", "art", "0"), "ssb64");
    CHECK(u.bytes[4][CS_EXTRACTED] == 6000 && u.files[4][CS_EXTRACTED] == 1, "ultimate's extracted files");
    CHECK(u.bytes[2][CS_PORTRAITS] + u.bytes[2][CS_IMPORTED] + u.bytes[3][CS_IMPORTED] == 0, "brawl and smash 4 empty");
    CHECK(u.other == entry_size(800, "ui", "bakecells", "cells") + entry_size(200, "gpu", "progset", "melee.scan") && u.other_files == 2,
          "shared %llu", (unsigned long long)u.other);
    CHECK(u.stale_files == 1 && u.stale == entry_size(1000, "melee", "bakeport", "3/0"), "a prune would free the old copy (%llu, %llu B)",
          (unsigned long long)u.stale_files, (unsigned long long)u.stale);
    u64 sum = u.other;
    for (s32 g = 0; g < CS_GAMES; g++)
        for (s32 k = 0; k < CS_KINDS; k++) sum += u.bytes[g][k];
    CHECK(u.total == sum, "the total");
    // the estimates at another size: the bakes alone scale, by the measured ratios
    CHECK(cachestore_bakes_at(&u, 1, 1152u, 1152u) == bp, "the size it was made at");
    CHECK(cachestore_bakes_at(&u, 1, 1152u, 768u) == (u64)((double)bp * 0.55 + 0.5), "768 from 1152");
    CHECK(cachestore_bakes_at(&u, -1, 768u, 1152u) == (u64)((double)(bp + u.bakes[4]) / 0.55 + 0.5), "1152 from 768, every game");
    char t[32];
    CHECK(!strcmp(cachestore_bytes_text(5690000000ull, t, sizeof t), "5.3 GB") && !strcmp(cachestore_bytes_text(120u << 20, t, sizeof t), "120 MB"), "%s", t);
}

static void test_clear(void)
{
    build();
    CacheFreed f;
    // the prune: the old copy alone
    CHECK(cachestore_clear(CS_PRUNE, -1, &f) && f.files == 1, "prune %llu", (unsigned long long)f.files);
    CHECK(!has("melee", "bakeport", "3/0", 11) && has("melee", "bakeport", "3/0", 12), "the newest copy kept");
    // re-render Melee's portraits: its portrait kinds alone
    CHECK(cachestore_clear(CS_CLEAR_PORTRAITS, 1, &f) && f.files == 3 && !f.failed, "re-render melee %llu", (unsigned long long)f.files);
    CHECK(!has("melee", "bakeport", "3/0", 12) && !has("melee", "bakeport", "5/0", 13) && !has("melee", "portrait", "3/0", 14), "melee's portraits gone");
    CHECK(has("melee", "assets", "fox", 15) && has("melee", "sound", "bank0", 16), "melee's game data kept");
    CHECK(has("ultimate", "bakeport", "1/0", 31) && has("ssb64", "cellart", "0", 21), "the other games' portraits kept");
    // clear Ultimate's game data: its entries, never its extracted files
    CHECK(cachestore_clear(CS_CLEAR_IMPORTED, 4, &f) && f.files == 1, "clear ultimate %llu", (unsigned long long)f.files);
    CHECK(!has("ultimate", "assets", "mario", 32) && has("ultimate", "bakeport", "1/0", 31), "ultimate's data gone, its portraits kept");
    CHECK(exists("ultimate/arc/fighter/mario/model.numdlb"), "ultimate's extracted files kept");
    // every game's game data
    CHECK(cachestore_clear(CS_CLEAR_IMPORTED, -1, &f) && f.files == 3, "clear all %llu", (unsigned long long)f.files);
    CHECK(!has("melee", "assets", "fox", 15) && !has("ssb64", "art", "0", 22) && has("ssb64", "cellart", "0", 21), "every game's data gone");
    // never another file
    CHECK(exists("melee/fighters/fox.json") && exists("melee/notes.smc.txt"), "the importers' own files kept");
    CHECK(has("ui", "bakecells", "cells", 41) && has("gpu", "progset", "melee.scan", 42), "the shared entries kept");
    CHECK(exists("themes/mine/theme.toml") && exists("playtest_notes/a/match.smrep") && exists("import_reports/melee.txt"), "the player's files kept");
    CHECK(!cachestore_clear(CS_CLEAR_IMPORTED, 7, &f), "no such game");
    CacheUsage u;
    CHECK(cachestore_measure(&u) && u.bytes[1][CS_PORTRAITS] == 0 && u.bytes[1][CS_IMPORTED] == 410, "measured after: %llu",
          (unsigned long long)u.bytes[1][CS_IMPORTED]);
}

static void test_clear_game(void)
{
    build();
    CacheFreed f;
    // RESET of one game: its portraits, data and extracted files; the other games and every non-cache file stay
    CHECK(cachestore_clear(CS_CLEAR_GAME, 4, &f) && f.files == 3 && !f.failed, "reset ultimate %llu", (unsigned long long)f.files);
    CHECK(!has("ultimate", "bakeport", "1/0", 31) && !has("ultimate", "assets", "mario", 32), "ultimate's portraits and data gone");
    CHECK(!exists("ultimate/arc/fighter/mario/model.numdlb"), "ultimate's extracted files gone");
    CHECK(has("melee", "bakeport", "3/0", 12) && has("melee", "assets", "fox", 15) && has("ssb64", "art", "0", 22), "the other games kept");
    CHECK(exists("melee/fighters/fox.json") && exists("import_reports/melee.txt") && has("ui", "bakecells", "cells", 41), "non-cache files kept");
    // Melee: the two bakes (old and new copy), the 2D portrait, the data and the sound; its importer's tree and the look-alike stay
    CHECK(cachestore_clear(CS_CLEAR_GAME, 1, &f) && f.files == 6 && !f.failed, "reset melee %llu", (unsigned long long)f.files);
    CHECK(!has("melee", "bakeport", "3/0", 12) && !has("melee", "portrait", "3/0", 14) && !has("melee", "assets", "fox", 15) &&
          !has("melee", "sound", "bank0", 16), "melee's portraits and data gone");
    CHECK(exists("melee/fighters/fox.json") && exists("melee/notes.smc.txt"), "the importer's tree and the look-alike kept");
    CHECK(has("ssb64", "cellart", "0", 21) && has("ssb64", "art", "0", 22), "ssb64 kept");
    // every game's reset
    CHECK(cachestore_clear(CS_CLEAR_GAME, -1, &f) && f.files == 2 && !f.failed, "reset all %llu", (unsigned long long)f.files);
    CacheUsage u;
    CHECK(cachestore_measure(&u) && u.game_total[0] == 0 && u.game_total[2] == 0 && u.game_total[3] == 0 && u.game_total[4] == 0 &&
          u.bytes[1][CS_PORTRAITS] == 0 && u.bytes[1][CS_IMPORTED] == 410, "every game's cache empty (melee's own files: %llu)",
          (unsigned long long)u.bytes[1][CS_IMPORTED]);
    CHECK(has("ui", "bakecells", "cells", 41) && has("gpu", "progset", "melee.scan", 42), "the shared entries kept");
    CHECK(exists("themes/mine/theme.toml") && exists("playtest_notes/a/match.smrep") && exists("import_reports/melee.txt"), "the player's files kept");
    CHECK(!cachestore_clear(CS_CLEAR_GAME, 7, &f), "no such game");
}

int main(int argc, char **argv)
{
    snprintf(s_root, sizeof s_root, "%s", argc > 1 ? argv[1] : "test_cachestore_cache");
    sm_cache_set_root(s_root);
    sm_cache_mkdirs(s_root);
    test_classify();
    test_sizes();
    test_measure();
    test_clear();
    test_clear_game();
    rm_tree(s_root);
    if (!s_fail) printf("uiart_cachestore: ok\n");
    return s_fail;
}
