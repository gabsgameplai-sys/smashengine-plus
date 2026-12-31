// frontend_cache — the import cache (sm_cache.h) never changes what a match is made of.
//
// For every game whose data opens (SSB64, Melee, Brawl), MatchAssets built with the cache (cold: an
// empty cache, built and stored; warm: read back) hash exactly as those built straight from the
// game data with the cache off (match_assets_hash), for several matches per game: two fighters, four
// fighters, each stage. The content table (the character select's roster and stages, which Brawl's
// cached stages feed) and netplay's normal-mode content id agree too, and a warm run really reads
// the cache (Brawl: no build at all). Damaged entries (a flipped payload byte, a truncated file) are
// rejected and rebuilt to the same bytes.
//
// Runs in a scratch cache root under $TMPDIR, never the real one. SKIPs (passes) without game data.
//
//   build/frontend_cache [--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "brawl_game.h"
#include "gamedata.h"
#include "netplay.h"
#include "sm_cache.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

static Manifest s_manifest;

#define MAX_KEYS 64
typedef struct Run {
    SessionContent content;
    u8 table[4096];
    size_t table_len;
    ContentId id;
    u64 hash[MAX_KEYS];
    SmCacheStats stats;
} Run;

static MatchKey s_keys[MAX_KEYS];
static s32 s_nkeys;

static MatchKey key_of(s32 mg, s32 stage_gkind, const s32 *kinds, s32 n)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = fsession_sm_game(mg);
    k.stage = stage_gkind;
    k.nchars = n;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 i = 0; i < n; i++) k.games[i] = k.stage_game, k.kinds[i] = kinds[i];
    return k;
}

// The matches checked: per game, its first two runnable fighters on its default stage, its last
// four, and every stage it offers with its first fighter.
static void pick_keys(const SessionContent *c)
{
    s_nkeys = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(c->games & (1u << g))) continue;
        s32 kinds[SESSION_MAX_ROSTER], nk = 0;
        for (s32 r = 0; r < c->nroster; r++)
            if (c->roster[r].game == g && c->roster[r].ok) kinds[nk++] = c->roster[r].kind;
        s32 ds = c->stages[c->default_stage[g]].gkind;
        if (nk >= 2 && s_nkeys < MAX_KEYS) s_keys[s_nkeys++] = key_of(g, ds, kinds, 2);
        if (nk >= 4 && s_nkeys < MAX_KEYS) s_keys[s_nkeys++] = key_of(g, ds, kinds + nk - 4, 4);
        for (s32 s = 0; s < c->nstages && nk; s++)
            if (c->stages[s].game == g && c->stages[s].ok && s_nkeys < MAX_KEYS)
                s_keys[s_nkeys++] = key_of(g, c->stages[s].gkind, kinds, 1);
    }
}

static u32 s_games;   // the games checked (SSB64, Melee, Brawl: those whose data opened)

static void run(Run *r, const char *what)
{
    char err[256];
    sm_cache_stats_reset();
    CHECK(session_content_load(&r->content, &s_manifest, s_games, err, sizeof err) == 0);
    r->table_len = session_content_table(&r->content, r->table, sizeof r->table);
    if (!s_nkeys) pick_keys(&r->content);
    AssetCache ac;
    asset_cache_init(&ac, true);
    for (s32 i = 0; i < s_nkeys; i++) {
        AssetEntry *e = asset_cache_get(&ac, &s_keys[i], true);
        CHECK(e != NULL);
        r->hash[i] = e ? e->hash : 0;
        asset_cache_free(&ac);
    }
    r->id = netplay_content_id(&r->content, &ac);
    asset_cache_free(&ac);
    r->stats = sm_cache_stats();
    printf("%-5s %d matches; cache hits %llu, builds %llu, rejected %llu; content id %016llx\n", what, (int)s_nkeys,
           (unsigned long long)r->stats.hits, (unsigned long long)r->stats.builds, (unsigned long long)r->stats.rejected,
           (unsigned long long)r->id.hash);
}

static void same(const Run *a, const Run *b, const char *what)
{
    CHECK(a->table_len == b->table_len && !memcmp(a->table, b->table, a->table_len));
    CHECK(a->id.hash != 0 && a->id.hash == b->id.hash && a->id.len == b->id.len);
    for (s32 i = 0; i < s_nkeys; i++)
        if (a->hash[i] != b->hash[i]) {
            printf("FAIL %s: game %d stage %d kinds %d,%d,%d,%d: %016llx vs %016llx\n", what, (int)s_keys[i].stage_game,
                   (int)s_keys[i].stage, (int)s_keys[i].kinds[0], (int)s_keys[i].kinds[1], (int)s_keys[i].kinds[2],
                   (int)s_keys[i].kinds[3], (unsigned long long)a->hash[i], (unsigned long long)b->hash[i]);
            s_fail++;
        }
}

// Damage every entry under <root>/<sub>: flip a byte near the end of the payload, or cut the file.
typedef struct Damage { int n; bool truncate; } Damage;
static void damage_fn(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)rel, (void)mtime;
    Damage *d = user;
    if (size < 64) return;
    if (d->truncate) {
        if (truncate(path, (off_t)(size / 2)) == 0) d->n++;
        return;
    }
    FILE *f = fopen(path, "r+b");
    if (!f) return;
    fseek(f, -3, SEEK_END);
    int c = fgetc(f);
    fseek(f, -3, SEEK_END);
    fputc(c ^ 0x41, f);
    fclose(f);
    d->n++;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    char root[1024], err[256];
    const char *t = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/frontend_cache.%ld", t && *t ? t : "/tmp", (long)getpid());
    sm_cache_set_root(root);
    sm_cache_set_enabled(true);
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("(no manifest: %s)\n", err);
    // Only the games this test checks are opened, and only those that opened are loaded: a machine with another game's data alone
    // (Smash 4's, say) skips, and the content never asks a game whose data is missing for its stages.
    const u32 checked = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL);
    u32 games = s_games = gamedata_open(&paths, checked) & checked;
    if (!games) {
        printf("SKIP: no SSB64, Melee or Brawl data\n");
        return 0;
    }
    printf("games 0x%x, scratch cache %s\n", games, sm_cache_root());
    static Run off, cold, warm, again;

    sm_cache_set_enabled(false);   // straight from the game data
    run(&off, "off");
    CHECK(off.stats.hits == 0 && off.stats.builds == 0);
    sm_cache_set_enabled(true);
    run(&cold, "cold");
    run(&warm, "warm");
    same(&off, &cold, "cold");
    same(&off, &warm, "warm");
    if (games & (1u << MGAME_BRAWL)) {
        // Brawl reads its stages through the cache: the cold run stores, the warm one only reads.
        CHECK(cold.stats.builds > 0);
        CHECK(warm.stats.builds == 0 && warm.stats.hits > 0 && warm.stats.rejected == 0);

        // Damaged entries are rejected and rebuilt: the same assets, content and id.
        Damage flip = { 0, false }, cut = { 0, true };
        sm_cache_walk("brawl/stage", damage_fn, &flip);
        sm_cache_walk("brawl/stage", damage_fn, &cut);
        CHECK(flip.n > 0 && cut.n > 0);
        run(&again, "hurt");
        CHECK(again.stats.rejected > 0 && again.stats.builds > 0);
        same(&off, &again, "damaged");
    }
    gamedata_close();
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) printf("(could not remove %s)\n", root);
    printf(s_fail ? "frontend_cache: %d FAILED\n" : "frontend_cache: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
