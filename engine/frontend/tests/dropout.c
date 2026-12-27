// frontend_dropout — a player dropped from a room in a match leaves the match (FRONTEND §3.10 "Leaving", "Gaps"): its stream's
// gone frame (PAD_SYS_GONE, what net_retire stamps from the agreed tick on every peer) puts the player out as the stock rules put
// a player out, in every game's match, deterministically. Through FSession as the app runs a match, per game with its data (SKIPs
// a game without it), Mario for everyone:
//   A. three players; P2 throws a fireball and is dropped with it in the air: P2 is out at that tick (no body of its port left,
//      stocks 0, MatchStats.gone), the match goes on with P1 and P3 (not decided), the fireball does no harm (the World steps on);
//      then P3 is dropped too: the game is decided, P1 wins, both dropped players are marked gone in the results' order;
//   B. two players, P2 dropped: the match ends at once, P1 first, P2 gone;
//   C. the same frames through two sessions give equal checksums at every tick, and a snapshot taken before the drop, loaded
//      into a fresh session and stepped with the same frames, matches the straight run tick for tick (a rollback across the
//      drop, a spectator, a replay);
//   D. dropped while the match loads: out from the match's first tick.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm_player.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Game { s32 mgame; const char *name; } Game;
static const Game kGames[] = { { MGAME_SSB64, "SSB64" }, { MGAME_MELEE, "Melee" }, { MGAME_BRAWL, "Brawl" }, { MGAME_SM4SH, "Smash 4" }, { MGAME_ULTIMATE, "Ultimate" } };

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static FSession *new_match(const Game *g, s32 n, u32 seed)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(fs, (u8)((1u << n) - 1u));
    MenuState *m = &fs->st.menus;
    for (s32 p = 0; p < n; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_content, "mario", g->mgame), m->game[p] = (s8)g->mgame;
    m->stage = (s8)s_content.default_stage[g->mgame];
    MatchDesc d = fsession_desc_from_menus(fs);
    fsession_start_loading(fs, &d);
    return fs;
}

// The ports' frames for one session tick: the ready frame while a barrier waits, a gone frame from a dropped port's tick on, else a
// small deterministic dance (walk, jump, B) so the bodies are doing something when one is dropped.
typedef struct DropScript { u64 gone_at[SESSION_MAX_PLAYERS]; s32 n; } DropScript;
static void frames(const FSession *fs, const DropScript *sc, PadFrame *in)
{
    memset(in, 0, sizeof(PadFrame) * SESSION_MAX_PLAYERS);
    const u64 t = fs->st.tick + 1;   // (the tick these frames are for)
    for (s32 p = 0; p < sc->n; p++) {
        if (sc->gone_at[p] && t >= sc->gone_at[p]) { in[p] = pad_sys(PAD_SYS_GONE); continue; }
        if (fsession_barrier_waiting(fs)) { in[p] = pad_sys(PAD_SYS_READY); continue; }
        if (fs->st.phase != SESSION_MATCH) continue;
        const u32 k = (u32)(t * 7u + (u64)p * 13u) % 120u;
        if (k < 30) in[p].sx = (s8)(p & 1 ? -80 : 80);
        else if (k == 40) in[p].buttons = PAD_X;
        else if (k >= 60 && k < 63) in[p].buttons = PAD_B;
    }
}

static void step(FSession *fs, const DropScript *sc)
{
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    PadFrame in[SESSION_MAX_PLAYERS];
    frames(fs, sc, in);
    fsession_step(fs, in);
}

static bool in_play(const FSession *fs) { return fs->st.phase == SESSION_MATCH && fs->st.timer == 0 && fs->sim.world.game_status == SM_GS_PLAY; }

// Bodies of a port still in the World (fighters or dormant halves).
static s32 bodies(const World *w, s32 port)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++)
        n += w->entities[i].fighter.port == port && (w->entities[i].kind == SM_KIND_FIGHTER || w->entities[i].kind == SM_KIND_DORMANT);
    return n;
}

static s32 articles(const World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) n += w->entities[i].kind != SM_KIND_NONE && w->entities[i].kind != SM_KIND_FIGHTER && w->entities[i].kind != SM_KIND_DORMANT;
    return n;
}

// Steps until the match is in play (or gives up), then `extra` more.
static bool to_play(FSession *fs, const DropScript *sc, s32 extra)
{
    for (s32 i = 0; i < 1200 && !in_play(fs); i++) step(fs, sc);
    for (s32 i = 0; i < extra; i++) step(fs, sc);
    return in_play(fs);
}

static void run_a(const Game *g)
{
    DropScript sc = { { 0 }, 3 };
    FSession *fs = new_match(g, 3, 41);
    if (!to_play(fs, &sc, 0)) { CHECK(0, "%s A: the match never started", g->name); free(fs); return; }
    // P2's B comes at k 60..62 of its 120-tick cycle: drop it a few ticks after one (a fireball in the air, if its game spawns one)
    u64 t = fs->st.tick + 1;
    while ((u32)(t * 7u + 13u) % 120u != 66u) t++;
    sc.gone_at[1] = t + 120;   // (one cycle on: the match is well under way)
    while (fs->st.tick + 1 < sc.gone_at[1]) step(fs, &sc);
    const s32 art = articles(&fs->sim.world);
    CHECK(bodies(&fs->sim.world, 1) > 0 && !fs->sim.world.rules.out[1], "%s A: P2 in play before its drop", g->name);
    step(fs, &sc);   // the drop's tick
    const World *w = &fs->sim.world;
    CHECK(w->rules.out[1] && w->rules.stocks[1] == 0 && bodies(w, 1) == 0, "%s A: P2 out at its drop's tick (out %u stocks %d bodies %d)", g->name,
          (unsigned)w->rules.out[1], (int)w->rules.stocks[1], (int)bodies(w, 1));
    CHECK((fs->st.stats.gone & 2u) && (fs->st.room.gone & 2u), "%s A: P2 marked gone (stats %02x room %02x)", g->name, (unsigned)fs->st.stats.gone,
          (unsigned)fs->st.room.gone);
    CHECK(!w->rules.out[0] && !w->rules.out[2] && bodies(w, 0) > 0 && bodies(w, 2) > 0, "%s A: P1 and P3 play on", g->name);
    for (s32 i = 0; i < 240; i++) step(fs, &sc);
    CHECK(fs->st.phase == SESSION_MATCH && fs->st.timer == 0, "%s A: three started, two left: not decided (phase %u timer %u)", g->name,
          (unsigned)fs->st.phase, (unsigned)fs->st.timer);
    CHECK(bodies(&fs->sim.world, 1) == 0, "%s A: no body of P2 comes back", g->name);
    sc.gone_at[2] = fs->st.tick + 1;
    step(fs, &sc);
    CHECK(fs->st.phase == SESSION_MATCH && fs->st.timer > 0, "%s A: P3 dropped too: decided (phase %u timer %u)", g->name, (unsigned)fs->st.phase,
          (unsigned)fs->st.timer);
    for (s32 i = 0; i < (s32)FSESSION_GAME_TICKS_OF(&fs->st) + 60 && fs->st.phase != SESSION_RESULTS; i++) step(fs, &sc);
    const MatchStats *m = &fs->st.stats;
    CHECK(fs->st.phase == SESSION_RESULTS && m->winner == 0, "%s A: results, P1 first (phase %u winner %u)", g->name, (unsigned)fs->st.phase, (unsigned)m->winner);
    CHECK((m->gone & 6u) == 6u && m->place[1] != 0 && m->place[2] != 0 && m->place[1] != m->place[2], "%s A: P2 and P3 gone, placed behind (gone %02x places %u %u)",
          g->name, (unsigned)m->gone, (unsigned)m->place[1], (unsigned)m->place[2]);
    CHECK(m->place[2] < m->place[1], "%s A: P3 out later places above P2 (%u, %u)", g->name, (unsigned)m->place[2], (unsigned)m->place[1]);
    printf("  %-8s A: P2 dropped with %d article(s) about, then P3: P1 wins, places %u/%u/%u\n", g->name, (int)art, (unsigned)m->place[0] + 1u,
           (unsigned)m->place[1] + 1u, (unsigned)m->place[2] + 1u);
    free(fs);
}

static void run_b(const Game *g)
{
    DropScript sc = { { 0 }, 2 };
    FSession *fs = new_match(g, 2, 43);
    if (!to_play(fs, &sc, 200)) { CHECK(0, "%s B: the match never started", g->name); free(fs); return; }
    sc.gone_at[1] = fs->st.tick + 1;
    step(fs, &sc);
    CHECK(fs->st.timer > 0 && fs->sim.world.rules.out[1], "%s B: two started, P2 dropped: decided at once", g->name);
    for (s32 i = 0; i < (s32)FSESSION_GAME_TICKS_OF(&fs->st) + 60 && fs->st.phase != SESSION_RESULTS; i++) step(fs, &sc);
    CHECK(fs->st.phase == SESSION_RESULTS && fs->st.stats.winner == 0 && (fs->st.stats.gone & 2u), "%s B: results, P1 first, P2 gone", g->name);
    free(fs);
}

static void run_c(const Game *g)
{
    DropScript sc = { { 0 }, 3 };
    FSession *a = new_match(g, 3, 47), *b = new_match(g, 3, 47);
    if (!to_play(a, &sc, 150) || !to_play(b, &sc, 150)) { CHECK(0, "%s C: the match never started", g->name); free(a), free(b); return; }
    sc.gone_at[1] = a->st.tick + 30;
    const size_t sz = fsession_state_size();
    u8 *snap = malloc(sz);
    fsession_save(a, snap);   // 30 ticks before the drop
    u64 sums[400];
    s32 diff = -1;
    for (s32 i = 0; i < 400; i++) {
        step(a, &sc), step(b, &sc);
        sums[i] = fsession_checksum(a);
        if (diff < 0 && sums[i] != fsession_checksum(b)) diff = i;
    }
    CHECK(diff < 0, "%s C: two sessions agree through the drop (first difference %d ticks after the snapshot)", g->name, (int)diff);
    FSession *c = calloc(1, sizeof *c);
    fsession_init(c, &s_content, (FSessionAssets){ get_assets, &s_cache }, 47);
    fsession_load(c, snap);
    s32 rdiff = -1;
    for (s32 i = 0; i < 400; i++) {
        step(c, &sc);
        if (rdiff < 0 && fsession_checksum(c) != sums[i]) rdiff = i;
    }
    CHECK(rdiff < 0, "%s C: the snapshot from before the drop resimulates it identically (first difference %d)", g->name, (int)rdiff);
    CHECK(c->sim.world.rules.out[1] && bodies(&c->sim.world, 1) == 0, "%s C: the resimulated drop removes P2 too", g->name);
    free(snap);
    free(a), free(b), free(c);
}

static void run_d(const Game *g)
{
    DropScript sc = { { 0 }, 3 };
    FSession *fs = new_match(g, 3, 53);
    for (s32 i = 0; i < 1200 && fs->st.phase != SESSION_LOADING; i++) step(fs, &sc);
    sc.gone_at[2] = fs->st.tick + 1;   // (dropped during the LOADING window: it leaves the barrier, the match starts without it)
    if (!to_play(fs, &sc, 30)) { CHECK(0, "%s D: the match never started", g->name); free(fs); return; }
    CHECK(fs->sim.world.rules.out[2] && bodies(&fs->sim.world, 2) == 0 && !fs->sim.world.rules.out[1], "%s D: dropped while loading: P3 out from the start",
          g->name);
    free(fs);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) (void)gamedata_arg(&paths, argc, argv, &i);
    u32 want = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&paths, want);
    char err[256];
    if (!have) {
        printf("SKIP: no game's data\n");
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) || session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kGames); i++) {
        if (!(have & (1u << kGames[i].mgame)) || session_cell_find_in(&s_content, "mario", kGames[i].mgame) < 0) {
            printf("SKIP %s: no data\n", kGames[i].name);
            continue;
        }
        printf("%s\n", kGames[i].name);
        run_a(&kGames[i]);
        run_b(&kGames[i]);
        run_c(&kGames[i]);
        run_d(&kGames[i]);
    }
    asset_cache_free(&s_cache);
    if (s_fail) {
        printf("frontend_dropout: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_dropout: ok\n");
    return 0;
}
