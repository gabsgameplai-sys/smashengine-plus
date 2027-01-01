// smcache — the import cache's tool (sm_cache.h): where it is, what's in it, filling it ahead of
// time, emptying it, and timing imports with and without it.
//
//   smcache [--cache-dir DIR] [--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO] [--games ssb64,melee,brawl] CMD
//     root               print the cache root
//     stats [GAME]       entries per game and kind (count, bytes), the importers' own trees, temp files
//     clear [GAME[/KIND]] delete cache entries (*.smc) and stray temp files; the importers' own trees
//                        (ultimate/arc, melee/fighters, ...) and anything else are left alone
//     prune [GAME[/KIND]] keep only the newest entry of each item where old copies pile up (default: every game's
//                        baked portraits, bakeport, bakeport_rel and bakeport_v, and the UI art, art and cellart); the bake and
//                        rm_cache_image remove the copy they replace
//                        itself now (sm_cache_put_sole), this clears what a store gathered before
//     prewarm            import everything the cache holds for the open games, so later runs read it:
//                        every art piece of the roster (all costumes); for Brawl also each runnable
//                        fighter's and stage's MatchAssets and every costume and stage model (their
//                        disc files and stage collision: the decoded models themselves decode faster
//                        than they would read back). SSB64's and Melee's sim imports aren't cached.
//     prewarm-stages     every stage of the open games (--games) made fast to load the first time, one at a time, each
//                        skipped when its marker is in the cache (stageprep.h): its match assets built with the game's
//                        first fighter and its model imported (Ultimate's files extracted, Brawl's disc files and
//                        collision cached; the decoded model not kept), Ultimate's stage sounds fetched. SSB64, Melee
//                        and Smash 4 have nothing to prepare (stageprep_game). --stages GKIND,... limits it to those
//                        (the app passes its content's: its picks may offer fewer than the game has). A line a stage:
//                        "STAGE <game> <k> <n> <gkind> <label> <ms> (made|had|FAILED ...)". The app's background
//                        preparation runs it (app/gameprep.c GP_STAGES) with --library (a copy is read, never the
//                        player's list) and --nice (a low priority)
//     bench [--games G]  time each import phase in fresh processes, as an app launch sees them: no
//                        cache, an empty cache (cold: in a scratch root under the cache root, removed
//                        after) and that cache again (warm), after a run that warms the OS's file cache
//                        of the game images; prints the table and checks the three runs' MatchAssets
//                        hashes agree
//
// Game data: every game in --games (default all) whose image opens, as the app finds them
// (gamedata.h: --rom/--iso/--brawl-iso, $SSB64_ROM/$MELEE_ISO/$BRAWL_ISO, the defaults). The
// Smash 4 and Ultimate importers keep their own trees under <root>/sm4sh and <root>/ultimate
// (sm4shimport, ultimateimport, ultx); prewarm doesn't run them.
//
// Exit status: 0 ok, 1 usage or a failure (prewarm: any import failed).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
__declspec(dllimport) int __stdcall SetPriorityClass(void *process, unsigned long cls);
__declspec(dllimport) void *__stdcall GetCurrentProcess(void);
#else
#include <sys/resource.h>
#endif
#if defined(_WIN32) && !defined(setenv)   // (sm_wincompat.h has one)
#define setenv(k, v, overwrite) ((overwrite) || !getenv(k) ? _putenv_s(k, v) : 0)
#endif

#include "assetcache.h"
#include "au_game.h"
#include "library.h"
#include "stageprep.h"
#include "ult_audio.h"
#include "assets.h"
#include "brawl_model.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "ult_fighters.h"
#include "ult_model.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_model.h"
#include "melee_stage.h"
#include "sm_cache.h"
#include "sm_path.h"
#include "ssb64_model.h"
#include "ui_art.h"
#include "uidl.h"

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static int cmd_prune(const char *arg)
{
    static const char *const games[] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    static const char *const kinds[] = { "bakeport", "bakeport_rel", "bakeport_v", "art", "cellart" };
    char g[64] = "", k[64] = "";
    if (arg) {
        const char *s = strchr(arg, '/');
        snprintf(g, sizeof g, "%.*s", s ? (int)(s - arg) : (int)strlen(arg), arg);
        if (s) snprintf(k, sizeof k, "%s", s + 1);
        if (strstr(arg, "..")) return 1;
    }
    u32 total = 0;
    u64 bytes = 0;
    for (size_t i = 0; i < sizeof games / sizeof *games; i++) {
        if (g[0] && strcmp(g, games[i])) continue;
        for (size_t j = 0; j < (k[0] ? 1 : sizeof kinds / sizeof *kinds); j++) {
            const char *kind = k[0] ? k : kinds[j];
            u32 n = 0;
            u64 b = 0;
            if (!sm_cache_prune_kind(games[i], kind, &n, &b)) continue;
            if (n) printf("%s/%s: %u old entries, %.1f MB\n", games[i], kind, (unsigned)n, (double)b / 1048576.0);
            total += n, bytes += b;
        }
    }
    printf("pruned %u entries, %.1f MB\n", (unsigned)total, (double)bytes / 1048576.0);
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "usage: smcache " SM_CACHE_USAGE " " GAMEDATA_USAGE " [--games ssb64,melee,brawl]\n"
                    "               [--library LIST] [--nice] [--stages GKIND,...]\n"
                    "               (root | stats [GAME] | clear [GAME[/KIND]] | prune [GAME[/KIND]] | prewarm | prewarm-stages | bench)\n");
    return 1;
}

// --- stats / clear ----------------------------------------------------------------------------------

#define MAX_GROUPS 128
typedef struct Group { char name[96]; u64 files, bytes; } Group;
typedef struct Stats { Group g[MAX_GROUPS]; int n; u64 tmp, tmp_bytes; } Stats;

static void count(Stats *s, const char *name, u64 bytes)
{
    for (int i = 0; i < s->n; i++)
        if (!strcmp(s->g[i].name, name)) {
            s->g[i].files++, s->g[i].bytes += bytes;
            return;
        }
    if (s->n == MAX_GROUPS) return;
    Group *g = &s->g[s->n++];
    snprintf(g->name, sizeof g->name, "%s", name);
    g->files = 1, g->bytes = bytes;
}

static bool ends_with(const char *s, const char *suf)
{
    size_t n = strlen(s), k = strlen(suf);
    return n >= k && !strcmp(s + n - k, suf);
}

// The first `parts` components of a relative path.
static void prefix(const char *rel, int parts, char *out, size_t n)
{
    snprintf(out, n, "%s", rel);
    char *p = out;
    for (int i = 0; i < parts && p; i++) {
        p = strchr(p, '/');
        if (p && i + 1 < parts) p++;
    }
    if (p) *p = 0;
}

static void stats_fn(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)path, (void)mtime;
    Stats *s = user;
    char g[96];
    if (strstr(rel, ".smc.tmp.")) {
        s->tmp++, s->tmp_bytes += size;
        return;
    }
    if (ends_with(rel, ".smc")) {
        prefix(rel, 2, g, sizeof g);   // game/kind
        count(s, g, size);
        return;
    }
    prefix(rel, 2, g, sizeof g);       // an importer's own tree: game/dir, or a file directly under game/
    char name[128];
    if (!strcmp(g, rel)) prefix(rel, 1, g, sizeof g), snprintf(name, sizeof name, "%s/ (importer files)", g);
    else snprintf(name, sizeof name, "%s/ (importer tree)", g);
    count(s, name, size);
}

static int cmp_group(const void *a, const void *b) { return strcmp(((const Group *)a)->name, ((const Group *)b)->name); }

static int cmd_stats(const char *sub)
{
    static Stats s;
    if (!sm_cache_walk(sub ? sub : "", stats_fn, &s)) {
        fprintf(stderr, "smcache: no cache root\n");
        return 1;
    }
    qsort(s.g, (size_t)s.n, sizeof s.g[0], cmp_group);
    printf("root %s\n", sm_cache_root());
    u64 files = 0, bytes = 0;
    for (int i = 0; i < s.n; i++) {
        printf("  %-40s %8llu files %10.1f MB\n", s.g[i].name, (unsigned long long)s.g[i].files, (double)s.g[i].bytes / 1048576.0);
        files += s.g[i].files, bytes += s.g[i].bytes;
    }
    printf("  %-40s %8llu files %10.1f MB\n", "total", (unsigned long long)files, (double)bytes / 1048576.0);
    if (s.tmp) printf("  %llu stray temp files (%.1f MB): an interrupted write; `smcache clear` removes them\n",
                      (unsigned long long)s.tmp, (double)s.tmp_bytes / 1048576.0);
    return 0;
}

typedef struct Clear { u64 files, bytes, failed; } Clear;

static void clear_fn(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)rel, (void)mtime;
    Clear *c = user;
    if (!ends_with(path, ".smc") && !strstr(path, ".smc.tmp.")) return;   // only the cache's own files
    if (remove(path) == 0) c->files++, c->bytes += size;
    else c->failed++;
}

static int cmd_clear(const char *sub)
{
    Clear c = { 0, 0, 0 };
    if (sub && (strstr(sub, "..") || sub[0] == '/')) return usage();
    if (!sm_cache_walk(sub ? sub : "", clear_fn, &c)) {
        fprintf(stderr, "smcache: no cache root\n");
        return 1;
    }
    printf("removed %llu entries (%.1f MB) under %s/%s\n", (unsigned long long)c.files, (double)c.bytes / 1048576.0,
           sm_cache_root(), sub ? sub : "");
    if (c.failed) printf("%llu could not be removed\n", (unsigned long long)c.failed);
    return c.failed ? 1 : 0;
}

// --- game data ---------------------------------------------------------------------------------------

static Manifest s_manifest;
static SessionContent s_content;

static const char *s_only_stages;   // --stages GKIND,GKIND...: prewarm-stages' stages (the app's content has them; default every one)
static const char *s_library;   // --library LIST: the app's game library (read from a copy: the library rewrites its list)

// The list at `src` copied beside the cache's preparation logs (<root>/prep/smcache_library.txt): false if it can't be read.
static bool library_copy(const char *src, char *dst, size_t n)
{
    const char *root = sm_cache_root();
    if (!root) return false;
    snprintf(dst, n, "%s/prep", root);
    sm_cache_mkdirs(dst);
    snprintf(dst, n, "%s/prep/smcache_library.txt", root);
    FILE *in = fopen(src, "rb"), *out = in ? fopen(dst, "wb") : NULL;
    bool ok = in && out;
    char b[8192];
    for (size_t k; ok && (k = fread(b, 1, sizeof b, in)) > 0;) ok = fwrite(b, 1, k, out) == k;
    if (in) fclose(in);
    if (out && fclose(out)) ok = false;
    return ok;
}

static u32 open_games(const GameDataPaths *paths, u32 want, bool quiet)
{
    char err[256];
    char mpath[4300];
    snprintf(mpath, sizeof mpath, "%s/fighters.toml", sm_data_dir());
    if (manifest_load(&s_manifest, mpath, err, sizeof err) && !quiet)
        fprintf(stderr, "smcache: manifest: %s\n", err);
    char lib[1200];
    if (s_library && library_copy(s_library, lib, sizeof lib)) library_init(lib, &s_manifest);
    u32 got = gamedata_open(paths, want);
    if (s_library) gamedata_build_parts(&s_manifest, got), library_pump();
    if (got && session_content_load(&s_content, &s_manifest, got, err, sizeof err)) {
        fprintf(stderr, "smcache: content: %s\n", err);
        return 0;
    }
    return got;
}

static MatchKey match_key(s32 mg, s32 stage_gkind, const s32 *kinds, s32 n)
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

// The runnable fighter kinds of a game, in roster order.
static s32 game_kinds(s32 mg, s32 *out, s32 cap)
{
    s32 n = 0;
    for (s32 r = 0; r < s_content.nroster && n < cap; r++)
        if (s_content.roster[r].game == mg && s_content.roster[r].ok) out[n++] = s_content.roster[r].kind;
    return n;
}

static s32 costume_count(s32 mg, s32 kind)
{
    if (mg == MGAME_ULTIMATE) return 8;   // chara_0..3 per costume 0..7 (ult.art.chara)
    if (mg == MGAME_SM4SH) {
        s32 n = kind >= 0 && kind < SM4SH_NKINDS_V117 && sm4sh_loader_fs() ? sm4sh_art_costume_count(sm4sh_loader_fs(), kSm4shKindNamesV117[kind]) : 0;
        return n > 0 ? n : 1;
    }
    return mg == MGAME_BRAWL ? brawl_costume_count(kind) : mg == MGAME_MELEE ? melee_costume_count(kind) : 1;
}

// The art the select screen, HUD and results ask for, for one fighter kind (every costume).
static s32 art_ids(s32 mg, s32 kind, u32 *ids, s32 cap)
{
    s32 n = 0;
    s32 nc = costume_count(mg, kind);
    if (mg == MGAME_SSB64) {
        if (kind >= 0 && kind < 12 && n < cap) ids[n++] = UI_IMG_PORTRAIT(kind);
    } else if (mg == MGAME_MELEE) {
        if (n < cap) ids[n++] = UI_IMG_MELEE_PORTRAIT(kind);
        for (s32 c = 0; c < nc && c < 8 && n + 2 <= cap; c++) ids[n++] = UI_IMG_MELEE_RENDER(kind, c), ids[n++] = UI_IMG_MELEE_STOCK(kind, c);
    } else if (mg == MGAME_BRAWL) {
        if (n < cap) ids[n++] = UI_IMG_BRAWL_PORTRAIT(kind);
        for (s32 c = 0; c < nc && c < 16 && n + 3 <= cap; c++)
            ids[n++] = UI_IMG_BRAWL_RENDER(kind, c), ids[n++] = UI_IMG_BRAWL_STOCK(kind, c), ids[n++] = UI_IMG_BRAWL_FACE(kind, c);
    } else if (mg == MGAME_ULTIMATE) {
        // the cell's icon; per costume the panel's portrait, the stock icon and the render
        if (n < cap) ids[n++] = UI_IMG_ULT_ICON(kind, 0);
        for (s32 c = 0; c < nc && c < 8 && n + 3 <= cap; c++)
            ids[n++] = UI_IMG_ULT_PORTRAIT(kind, c), ids[n++] = UI_IMG_ULT_STOCK(kind, c), ids[n++] = UI_IMG_ULT_RENDER(kind, c);
    } else if (mg == MGAME_SM4SH) {
        // the cell's icon; per costume the panel's portrait, the stock icon and the render
        if (n < cap) ids[n++] = UI_IMG_SM4SH_ICON(kind, 0);
        for (s32 c = 0; c < nc && c < 16 && n + 3 <= cap; c++)
            ids[n++] = UI_IMG_SM4SH_PORTRAIT(kind, c), ids[n++] = UI_IMG_SM4SH_STOCK(kind, c), ids[n++] = UI_IMG_SM4SH_RENDER(kind, c);
    }
    return n;
}

// One fighter model, loaded and freed (Brawl's reads fill the disc cache).
static bool fighter_model(s32 mg, s32 kind, s32 costume)
{
    char err[256];
    bool ok = false;
    if (mg == MGAME_SSB64) {
        SSB64FighterModel m;
        ok = ssb64_fighter_model_load(&m, kind, costume, err, sizeof err);
        if (ok) ssb64_fighter_model_free(&m);
    } else if (mg == MGAME_MELEE) {
        MeleeFighterModel m;
        ok = melee_fighter_model_load(&m, kind, costume, err, sizeof err);
        if (ok) melee_fighter_model_free(&m);
    } else if (mg == MGAME_BRAWL) {
        BrawlFighterModel m;
        ok = brawl_fighter_model_load(&m, kind, costume, err, sizeof err);
        if (ok) brawl_fighter_model_free(&m);
    } else if (mg == MGAME_ULTIMATE) {
        UltFighterModel m;
        ok = kind >= 0 && kind < ULT_NKINDS && ult_fighter_model_load(&m, kUltKindNames[kind], costume, err, sizeof err);
        if (ok) ult_fighter_model_free(&m);
    } else if (mg == MGAME_SM4SH) {
        Sm4shFighterModel m;
        snprintf(err, sizeof err, "no archive");
        ok = sm4sh_loader_fs() && kind >= 0 && kind < SM4SH_NKINDS_V117 &&
             sm4sh_fighter_model_import(sm4sh_loader_fs(), kSm4shKindNamesV117[kind], costume, &m, err, sizeof err);
        if (ok) sm4sh_fighter_model_free(&m);
    }
    if (!ok) fprintf(stderr, "smcache: game %d fighter %d costume %d model: %s\n", (int)mg, (int)kind, (int)costume, err);
    return ok;
}

static bool stage_model(s32 mg, s32 gkind)
{
    char err[256];
    bool ok = false;
    if (mg == MGAME_SSB64) {
        SSB64StageModel m;
        ok = ssb64_stage_model_load(&m, gkind, err, sizeof err);
        if (ok) ssb64_stage_model_free(&m);
    } else if (mg == MGAME_MELEE) {
        const char *name = match_melee_stage(gkind);
        MeleeStageModel m;
        ok = name && melee_stage_model_load(&m, melee_stage_index(name), err, sizeof err);
        if (name) melee_stage_model_free(&m);
    } else if (mg == MGAME_BRAWL) {
        const char *name = match_brawl_stage(gkind);
        BrawlStageModel m;
        ok = name && brawl_stage_model_load(&m, name, err, sizeof err);
        if (name) brawl_stage_model_free(&m);
    } else if (mg == MGAME_ULTIMATE) {
        const char *name = match_ult_stage(gkind);
        UltStageModel m;
        snprintf(err, sizeof err, "no stage");
        ok = name && ult_stage_model_load(&m, name, err, sizeof err);
        if (ok) ult_stage_model_free(&m);
    } else if (mg == MGAME_SM4SH) {
        const char *folder = match_sm4sh_stage(gkind);
        Sm4shStageModel m;
        snprintf(err, sizeof err, "no archive");
        ok = folder && sm4sh_loader_fs() && sm4sh_stage_model_import(sm4sh_loader_fs(), folder, &m, err, sizeof err);
        if (folder && sm4sh_loader_fs()) sm4sh_stage_model_free(&m);
    }
    if (!ok) fprintf(stderr, "smcache: game %d stage %d model: %s\n", (int)mg, (int)gkind, err);
    return ok;
}

// --- prewarm -----------------------------------------------------------------------------------------

static int cmd_prewarm(const GameDataPaths *paths, u32 want)
{
    if (!sm_cache_enabled()) {
        fprintf(stderr, "smcache: the cache is off (--no-cache, $SM_CACHE, or no usable root)\n");
        return 1;
    }
    double t0 = now_ms();
    u32 games = open_games(paths, want, false);
    if (!games) return 1;
    printf("root %s\n", sm_cache_root());
    int failures = 0;
    AssetCache ac;
    asset_cache_init(&ac, true);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(s_content.games & (1u << g))) continue;
        double tg = now_ms();
        s32 kinds[SESSION_MAX_ROSTER];
        s32 nk = game_kinds(g, kinds, SESSION_MAX_ROSTER);
        s32 ds = s_content.stages[s_content.default_stage[g]].gkind;
        u32 nassets = 0, nart = 0, nmodels = 0;
        // MatchAssets: each fighter on the default stage, each stage with the first fighter. Only
        // Brawl's sim-side import reads through the cache (its disc files and stages); SSB64's and
        // Melee's read their images directly, so building theirs here would fill nothing.
        for (s32 i = 0; i < nk && g == MGAME_BRAWL; i++) {
            MatchKey k = match_key(g, ds, &kinds[i], 1);
            if (asset_cache_get(&ac, &k, true)) nassets++;
            else failures++;
            asset_cache_free(&ac);
        }
        for (s32 s = 0; s < s_content.nstages; s++) {
            if (s_content.stages[s].game != g || !s_content.stages[s].ok || !nk || g != MGAME_BRAWL) continue;
            MatchKey k = match_key(g, s_content.stages[s].gkind, kinds, 1);
            if (asset_cache_get(&ac, &k, true)) nassets++;
            else failures++;
            asset_cache_free(&ac);
        }
        // Art, every costume; failures are reported but a missing piece is not an error (some
        // kinds have no art of a sort).
        for (s32 i = 0; i < nk; i++) {
            u32 ids[64];
            s32 n = art_ids(g, kinds[i], ids, 64);
            for (s32 k = 0; k < n; k++) {
                RmImage im;
                if (ui_art_load(ids[k], (games & (1u << MGAME_SSB64)) != 0, &im, NULL)) nart++;
                rm_image_free(&im);
            }
        }
        if (g == MGAME_SSB64) {
            RmImage im;
            if (ui_art_load(UI_IMG_CSS_BG, true, &im, NULL)) nart++;
            rm_image_free(&im);
        }
        // Brawl's models: their disc files (every costume, the stages). SSB64's and Melee's read
        // fast without the cache and their decoded models aren't cached (rm_cache.h).
        if (g == MGAME_BRAWL) {
            for (s32 i = 0; i < nk; i++)
                for (s32 c = 0; c < costume_count(g, kinds[i]); c++) nmodels += fighter_model(g, kinds[i], c);
            for (s32 s = 0; s < s_content.nstages; s++)
                if (s_content.stages[s].game == g) nmodels += stage_model(g, s_content.stages[s].gkind);
        }
        printf("%-6s %3u match assets, %4u art pieces, %4u models  %8.0f ms\n", kManifestGameKeys[g], nassets, nart,
               nmodels, now_ms() - tg);
    }
    SmCacheStats st = sm_cache_stats();
    printf("cache: %llu hits, %llu built (%.1f MB written), %llu rejected; %.1f s in all\n", (unsigned long long)st.hits,
           (unsigned long long)st.builds, (double)st.bytes_written / 1048576.0, (unsigned long long)st.rejected,
           (now_ms() - t0) / 1e3);
    gamedata_close();
    return failures ? 1 : 0;
}

// --- prewarm-stages ---------------------------------------------------------------------------------

static double s_stage_t0;

static bool stage_sounds(s32 mg, s32 gkind)
{
    if (mg != MGAME_ULTIMATE) return true;
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.music = true, st.stage = gkind, st.stage_name = match_ult_stage(gkind);
    return !st.stage_name || ult_audio_prefetch(&st);
}

static int cmd_prewarm_stages(const GameDataPaths *paths, u32 want)
{
    if (!sm_cache_enabled()) {
        fprintf(stderr, "smcache: the cache is off (--no-cache, $SM_CACHE, or no usable root)\n");
        return 1;
    }
    const double t0 = now_ms();
    const u32 games = open_games(paths, want, false);
    if (!games) return 1;
    printf("root %s\n", sm_cache_root());
    fflush(stdout);
    int failures = 0;
    AssetCache ac;
    asset_cache_init(&ac, true);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(s_content.games & (1u << g)) || !(want & (1u << g))) continue;
        if (!stageprep_game(g)) {
            printf("STAGES %s 0: nothing to prepare (its stages read straight from the game's file)\n", kManifestGameKeys[g]);
            continue;
        }
        s32 kinds[SESSION_MAX_ROSTER];
        const s32 nk = game_kinds(g, kinds, SESSION_MAX_ROSTER);
        s32 n = 0, k = 0, made = 0;
        bool only[256] = { false };   // (--stages: the app's list of this game's stages: its picks may offer fewer than the game has)
        if (s_only_stages)
            for (const char *p = s_only_stages; *p;) {
                char *end = NULL;
                const long v = strtol(p, &end, 10);
                if (end == p) break;
                if (v >= 0 && v < 256) only[v] = true;
                p = *end == ',' ? end + 1 : end;
            }
#define STAGE_WANTED(st) ((st)->game == g && (st)->ok && (!s_only_stages || ((st)->gkind >= 0 && (st)->gkind < 256 && only[(st)->gkind])))
        for (s32 s = 0; s < s_content.nstages; s++) n += STAGE_WANTED(&s_content.stages[s]);
        const double tg = now_ms();
        for (s32 s = 0; s < s_content.nstages; s++) {
            const SessionStage *st = &s_content.stages[s];
            if (!STAGE_WANTED(st)) continue;
            k++;
            char item[32];
            SmCacheKey mk;
            if (!stageprep_key(g, st->gkind, item, sizeof item, &mk)) continue;
            if (sm_cache_has(&mk, NULL)) {
                printf("STAGE %s %d %d %d %s 0 had\n", kManifestGameKeys[g], (int)k, (int)n, (int)st->gkind, st->label);
                fflush(stdout);
                continue;
            }
            s_stage_t0 = now_ms();
            bool ok = true;
            if (nk) {   // its match assets, with the game's first fighter (the stage's collision, its parameters)
                MatchKey key = match_key(g, st->gkind, kinds, 1);
                if (!asset_cache_get(&ac, &key, true)) ok = false;
                asset_cache_free(&ac);
            }
            ok = stage_model(g, st->gkind) && ok;
            ok = stage_sounds(g, st->gkind) && ok;
            const double ms = now_ms() - s_stage_t0;
            if (ok) {
                char note[64];
                const int nl = snprintf(note, sizeof note, "%.0f ms", ms);
                if (!sm_cache_put(&mk, note, (size_t)nl)) ok = false;
            }
            if (ok) made++;
            else failures++;
            printf("STAGE %s %d %d %d %s %.0f %s\n", kManifestGameKeys[g], (int)k, (int)n, (int)st->gkind, st->label, ms, ok ? "made" : "FAILED");
            fflush(stdout);
        }
        printf("STAGES %s %d: %d made in %.1f s\n", kManifestGameKeys[g], (int)n, (int)made, (now_ms() - tg) / 1e3);
        fflush(stdout);
    }
    printf("prewarm-stages: %.1f s in all, %d failed\n", (now_ms() - t0) / 1e3, failures);
    gamedata_close();
    return failures ? 1 : 0;
}

// --- bench ------------------------------------------------------------------------------------------
// One process = one phase run, as an app launch would see it: its lines are "BENCH game phase ms n".

static void bench_line(s32 g, const char *phase, double ms, u32 n)
{
    printf("BENCH %s %s %.2f %u\n", kManifestGameKeys[g], phase, ms, n);
    fflush(stdout);
}

static int cmd_bench_run(const GameDataPaths *paths, u32 want)
{
    char err[256];
    char mpath[4300];
    snprintf(mpath, sizeof mpath, "%s/fighters.toml", sm_data_dir());
    manifest_load(&s_manifest, mpath, err, sizeof err);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(want & (1u << g))) continue;
        double t = now_ms();
        if (!gamedata_open(paths, 1u << g)) continue;
        bench_line(g, "open", now_ms() - t, 1);
        t = now_ms();
        SessionContent c;
        if (session_content_load(&c, &s_manifest, 1u << g, err, sizeof err)) continue;
        bench_line(g, "content", now_ms() - t, (u32)c.nroster);
        s_content = c;
        s32 kinds[SESSION_MAX_ROSTER];
        s32 nk = game_kinds(g, kinds, SESSION_MAX_ROSTER);
        if (nk < 2) continue;
        // Mario and Fox where the game has them (the first two runnable fighters otherwise).
        s32 two[2] = { kinds[0], kinds[1] };
        s32 ds = c.stages[c.default_stage[g]].gkind;
        AssetCache ac;
        asset_cache_init(&ac, true);
        MatchKey k = match_key(g, ds, two, 2);
        t = now_ms();
        AssetEntry *e = asset_cache_get(&ac, &k, true);
        bench_line(g, "match_assets", now_ms() - t, e ? 1 : 0);
        if (e) printf("BENCHHASH %s %016llx\n", kManifestGameKeys[g], (unsigned long long)e->hash);
        asset_cache_free(&ac);
        // The select screen's art: every runnable fighter's cell and first costume's render and stock.
        t = now_ms();
        u32 nart = 0;
        for (s32 i = 0; i < nk; i++) {
            u32 ids[64];
            s32 n = art_ids(g, kinds[i], ids, 64);
            n = n > 3 ? 3 : n;   // cell, then the first costume's render and stock (SSB64: its portrait)
            for (s32 j = 0; j < n; j++) {
                RmImage im;
                nart += ui_art_load(ids[j], g == MGAME_SSB64, &im, NULL);
                rm_image_free(&im);
            }
        }
        bench_line(g, "css_art", now_ms() - t, nart);
        // The match's models: its two fighters (costume 0) and its stage.
        t = now_ms();
        u32 nm = fighter_model(g, two[0], 0) + fighter_model(g, two[1], 0) + stage_model(g, ds);
        bench_line(g, "models", now_ms() - t, nm);
    }
    SmCacheStats st = sm_cache_stats();
    printf("BENCHCACHE %llu %llu %.1f %.1f\n", (unsigned long long)st.hits, (unsigned long long)st.builds,
           (double)st.bytes_read / 1048576.0, (double)st.bytes_written / 1048576.0);
    return 0;
}

#define BENCH_PHASES 5
static const char *const kPhases[BENCH_PHASES] = { "open", "content", "match_assets", "css_art", "models" };

typedef struct BenchRun { double ms[MGAME_COUNT][BENCH_PHASES]; bool have[MGAME_COUNT][BENCH_PHASES]; char hash[MGAME_COUNT][20]; } BenchRun;

static bool run_child(const char *self, const char *args, BenchRun *out)
{
    char cmd[4096];
    snprintf(cmd, sizeof cmd, "'%s' %s bench-run 2>/dev/null", self, args);
    FILE *p = popen(cmd, "r");
    if (!p) return false;
    memset(out, 0, sizeof *out);
    char line[512];
    while (fgets(line, sizeof line, p)) {
        char game[16], phase[32], hash[32];
        double ms;
        unsigned n;
        if (sscanf(line, "BENCH %15s %31s %lf %u", game, phase, &ms, &n) == 4) {
            s32 g = gamedata_parse_game(game);
            for (int k = 0; k < BENCH_PHASES; k++)
                if (g >= 0 && !strcmp(phase, kPhases[k])) out->ms[g][k] = ms, out->have[g][k] = true;
        } else if (sscanf(line, "BENCHHASH %15s %31s", game, hash) == 2) {
            s32 g = gamedata_parse_game(game);
            if (g >= 0) snprintf(out->hash[g], sizeof out->hash[g], "%s", hash);
        }
    }
    return pclose(p) == 0;
}

static int cmd_bench(const char *self, const char *game_args, u32 want)
{
    char scratch[1024];
    const char *root = sm_cache_root();
    if (!root) {
        fprintf(stderr, "smcache: no cache root for the scratch cache\n");
        return 1;
    }
    snprintf(scratch, sizeof scratch, "%s/bench.%ld", root, (long)getpid());
    // Ultimate's extraction tree, labels and ACMD are the root's import state, not keyed entries: the
    // scratch runs read them from the real root.
    setenv("ULT_EXTRACT_DIR", sm_cache_default_dir(0, "ultimate/arc"), 0);
    setenv("ULT_LABELS_DIR", sm_cache_default_dir(1, "ultimate/labels"), 0);
    setenv("ULT_ACMD_DIR", sm_cache_default_dir(2, "ultimate/acmd"), 0);
    // A first run without the cache only warms the OS's file cache (the game images), so the three
    // measured runs see the same OS caching: the import cache is the only difference.
    char args[4][2048];
    snprintf(args[0], sizeof args[0], "%s --no-cache", game_args);
    snprintf(args[1], sizeof args[1], "%s --no-cache", game_args);
    snprintf(args[2], sizeof args[2], "%s --cache-dir '%s'", game_args, scratch);
    snprintf(args[3], sizeof args[3], "%s --cache-dir '%s'", game_args, scratch);
    static BenchRun all[4];
    static const char *const kRun[4] = { "warm-up", "no cache", "cold", "warm" };
    for (int i = 0; i < 4; i++) {
        if (!run_child(self, args[i], &all[i])) fprintf(stderr, "smcache: bench run '%s' failed\n", kRun[i]);
    }
    BenchRun *r = all + 1;
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", scratch);
    if (system(cmd) != 0) fprintf(stderr, "smcache: could not remove %s\n", scratch);
    printf("%-7s %-13s %10s %10s %10s %8s\n", "game", "phase", "no cache", "cold", "warm", "speedup");
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(want & (1u << g))) continue;
        for (int k = 0; k < BENCH_PHASES; k++) {
            if (!r[0].have[g][k] && !r[1].have[g][k] && !r[2].have[g][k]) continue;
            printf("%-7s %-13s %8.1f ms %8.1f ms %8.1f ms %7.1fx\n", kManifestGameKeys[g], kPhases[k], r[0].ms[g][k],
                   r[1].ms[g][k], r[2].ms[g][k], r[2].ms[g][k] > 0 ? r[0].ms[g][k] / r[2].ms[g][k] : 0.0);
        }
        bool same = !strcmp(r[0].hash[g], r[1].hash[g]) && !strcmp(r[0].hash[g], r[2].hash[g]);
        printf("%-7s match_assets_hash %s (no cache / cold / warm %s)\n", kManifestGameKeys[g], r[0].hash[g],
               same ? "identical" : "DIFFER");
        if (!same) return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    u32 want = GAMEDATA_ALL_GAMES;
    const char *cmd = NULL, *arg = NULL;
    char game_args[2048] = "";   // passed to bench's child runs
    for (int i = 1; i < argc; i++) {
        int at = i;
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (gamedata_arg(&paths, argc, argv, &i)) {
            size_t n = strlen(game_args);
            snprintf(game_args + n, sizeof game_args - n, " %s '%s'", argv[at], argv[i]);
            continue;
        }
        if (!strcmp(argv[i], "--library") && i + 1 < argc) {
            s_library = argv[++i];
        } else if (!strcmp(argv[i], "--stages") && i + 1 < argc) {
            s_only_stages = argv[++i];
        } else if (!strcmp(argv[i], "--nice")) {   // the whole process at a low priority (the app's background preparation)
#ifdef _WIN32
            SetPriorityClass(GetCurrentProcess(), 0x4000u);   // BELOW_NORMAL_PRIORITY_CLASS
#else
            if (setpriority(PRIO_PROCESS, 0, 10) != 0) perror("smcache: --nice");
#endif
        } else if (!strcmp(argv[i], "--games") && i + 1 < argc) {
            want = gamedata_parse_games(argv[++i]);
            if (!want) return usage();
            size_t n = strlen(game_args);
            snprintf(game_args + n, sizeof game_args - n, " --games '%s'", argv[i]);
        } else if (!cmd) {
            cmd = argv[i];
        } else if (!arg) {
            arg = argv[i];
        } else {
            return usage();
        }
    }
    if (!cmd) return usage();
    if (!strcmp(cmd, "root")) {
        const char *r = sm_cache_root();
        printf("%s\n", r ? r : "(none: cache off)");
        return r ? 0 : 1;
    }
    if (!strcmp(cmd, "stats")) return cmd_stats(arg);
    if (!strcmp(cmd, "clear")) return cmd_clear(arg);
    if (!strcmp(cmd, "prune")) return cmd_prune(arg);
    if (!strcmp(cmd, "prewarm")) return cmd_prewarm(&paths, want);
    if (!strcmp(cmd, "prewarm-stages")) return cmd_prewarm_stages(&paths, want);
    if (!strcmp(cmd, "bench")) return cmd_bench(argv[0], game_args, want);
    if (!strcmp(cmd, "bench-run")) return cmd_bench_run(&paths, want);
    return usage();
}
