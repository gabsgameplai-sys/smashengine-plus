// frontend_packtrig — the sound pack's triggers (packtrig.h) in a scripted match per game with its data: two CPU fighters (level 7) fight for
// MATCH_TICKS ticks; every event the detector reports (and the cue the MLG pack would play) is logged.
//   - the log is the same across two runs of the same match (deterministic);
//   - the log of ticks T+1 .. T+N after a snapshot load at T (a forced rollback) is the same as the first run's (the detector's ring state
//     recomputes, the draws are hashes of the World);
//   - the match's own moments come once (match_intro on the first tick, go on the countdown's end) and play comes out with hits and swings.
// `--log DIR` writes DIR/packtrig_<game>.log (tick, event, port, position, strength) and a calibration summary (the knockback of every hit).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "packtrig.h"
#include "sm_assets.h"
#include "sm_player.h"

#define MATCH_TICKS 3900   // the countdown plus ~60 s of play
#define ROLL_AT 1900
#define ROLL_LEN 240
_Static_assert(ROLL_LEN < PACKTRIG_RING, "the forced rollback must be one the detector's ring replays exactly (packtrig.h \"Rollback\")");

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static ThemePack s_pack;
static int s_fail;
static const char *s_logdir;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Game { s32 mgame; const char *name; const char *a, *b; } Game;
static const Game kGames[] = { { MGAME_SSB64, "ssb64", "mario", "fox" }, { MGAME_MELEE, "melee", "mario", "fox" }, { MGAME_BRAWL, "brawl", "mario", "fox" },
                               { MGAME_SM4SH, "sm4sh", "mario", "fox" }, { MGAME_ULTIMATE, "ultimate", "mario", "fox" } };

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static bool s_upsmasher;   // P1 walks up to a motionless P2 at 120% and up-smashes (the upsmash_high trigger's script)
static bool s_dodger;   // P2 shields and flicks the stick, spot-dodging and rolling in turn (the dodge trigger's script)

static void step(FSession *fs)
{
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
    if (s_dodger && fs->st.phase == SESSION_MATCH) {
        const u32 t = fs->sim.world.tick, ph = t % 48;
        PadFrame *q = &in[1];
        memset(q, 0, sizeof *q);
        if (ph < 36) {
            q->l = 255, q->buttons = SM_PAD_L;
            q->sy = (s8)(ph >= 6 && ph < 12 ? -100 : 0);
            q->sx = (s8)(ph >= 18 && ph < 24 ? ((t / 48) & 1 ? 100 : -100) : 0);
        }
    }
    if (s_upsmasher && fs->st.phase == SESSION_MATCH) {
        World *w = &fs->sim.world;
        const Entity *f[2] = { NULL, NULL };
        s32 id[2] = { -1, -1 };
        for (s32 i = 0; i < w->nentities; i++)
            if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port < 2) f[w->entities[i].fighter.port] = &w->entities[i], id[w->entities[i].fighter.port] = i;
        PadFrame *q = &in[0];
        memset(q, 0, sizeof *q);
        if (f[0] && f[1]) {
            w->entities[id[1]].fighter.percent = 120.0F;
            const f32 sc = sm_game_scale(world_assets(w), f[0]->game, w->rules.xg_size);
            const f32 dx = (f[1]->posture.pos.x - f[0]->posture.pos.x) * sc;
            const u32 ph = w->tick % 40;
            if (fabsf(dx) > 25.0F) {   // far: P1 is put beside P2 (the script is about the move, not the walk)
                w->entities[id[0]].posture.pos.x = f[1]->posture.pos.x - (dx > 0 ? 14.0F : -14.0F) / sc;
                w->entities[id[0]].posture.pos.y = f[1]->posture.pos.y;
            } else if (ph < 4) q->sy = 127, q->cy = 127, q->buttons = ph >= 1 ? SM_PAD_A : 0;
        }
    }
    fsession_step(fs, in);
}

static FSession *start(const Game *g);
static FSession *start(const Game *g)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 91);
    fsession_set_room(fs, 3u);
    MenuState *m = &fs->st.menus;
    const char *who[2] = { g->a, g->b };
    for (s32 p = 0; p < 2; p++) {
        s32 c = session_cell_find_in(&s_content, who[p], g->mgame);
        if (c < 0) c = session_cell_find_in(&s_content, "mario", g->mgame);
        m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)c, m->game[p] = (s8)g->mgame;
    }
    m->stage = (s8)s_content.default_stage[g->mgame];
    MatchDesc d = fsession_desc_from_menus(fs);
    d.stocks = 3;
    d.slot[0].flags = d.slot[1].flags = (u8)(MSLOT_CPU | 7 << 4);
    if (s_dodger || s_upsmasher) d.slot[1].flags = 0;
    if (s_upsmasher) d.slot[0].flags = 0;   // (the script's own pad)
    fsession_start_loading(fs, &d);
    return fs;
}

typedef struct Log { char *buf; size_t n, cap; u32 count[PK_EVENT_COUNT], cues[PK_EVENT_COUNT]; u32 first[PK_EVENT_COUNT]; } Log;

static void put(Log *l, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void put(Log *l, const char *fmt, ...)
{
    if (l->n + 256 > l->cap) l->buf = realloc(l->buf, l->cap = l->cap ? l->cap * 2 : 1 << 16);
    va_list ap;
    va_start(ap, fmt);
    l->n += (size_t)vsnprintf(l->buf + l->n, 256, fmt, ap);
    va_end(ap);
}

// One step's events into the log (ticks from `from`).
static void record(FSession *fs, PackTrig *t, Log *l, u32 from)
{
    const World *w = &fs->sim.world;
    if (fs->st.phase != SESSION_MATCH || !w->rules.enabled) return;
    PackOut out[PACKTRIG_MAX_RAW];
    PackRaw raw[PACKTRIG_MAX_RAW];
    u32 nraw = 0;
    const u32 n = packtrig_step(t, &s_pack, w, out, raw, &nraw);
    if (w->tick < from) return;
    for (u32 i = 0; i < nraw; i++) {
        l->count[raw[i].ev]++;
        if (!l->first[raw[i].ev]) l->first[raw[i].ev] = w->tick;
        put(l, "%u raw %s e%d p%d %.2f %.2f mag %.3f dmg %.1f kb %.1f stun %d\n", (unsigned)w->tick, kPackEventNames[raw[i].ev], raw[i].entity, raw[i].port, (double)raw[i].x,
            (double)raw[i].y, (double)raw[i].mag, (double)raw[i].dmg, (double)raw[i].kb, (int)raw[i].hitstun);
    }
    for (u32 i = 0; i < n; i++) {
        if (out[i].cue >= 0) l->cues[out[i].raw.ev]++;
        put(l, "%u out %s cue %d clip %d gain %.3f%s\n", (unsigned)w->tick, kPackEventNames[out[i].raw.ev], (int)out[i].cue, (int)out[i].clip, (double)out[i].gain, out[i].marker ? " marker" : "");
    }
}

// A whole run; with `roll`, a snapshot at ROLL_AT, ROLL_LEN steps, then a load and the same steps again (the second pass's log is `l2`).
static void run(const Game *g, Log *l, Log *l2)
{
    FSession *fs = start(g);
    PackTrig *t = calloc(1, sizeof *t);
    void *snap = NULL;
    u32 snap_tick = 0;
    for (u32 i = 0; i < MATCH_TICKS + 2000; i++) {
        step(fs);
        record(fs, t, l, 0);
        if (fs->st.phase == SESSION_MATCH && fs->sim.world.tick == ROLL_AT && !snap) {
            snap = malloc(fsession_state_size());
            fsession_save(fs, snap);
            snap_tick = fs->sim.world.tick;
            // the first pass of the rolled-back stretch
            Log first = { 0 };
            for (u32 k = 0; k < ROLL_LEN; k++) step(fs), record(fs, t, &first, 0);
            fsession_load(fs, snap);
            Log again = { 0 };
            for (u32 k = 0; k < ROLL_LEN; k++) step(fs), record(fs, t, &again, 0);
            if (l2) {   // the two stretches, compared by the caller
                l2->buf = first.buf, l2->n = first.n;
                l->buf = l->buf;   // (l keeps the whole run's log; the stretch's second pass goes to a side buffer)
                static Log s_again;
                s_again = again;
                l2->cap = (size_t)(uintptr_t)&s_again;
            }
            // the ticks were stepped twice: the run's own log gets only the second pass, as the real timeline
            for (char *p = again.buf; p && *p;) { char *e = strchr(p, '\n'); size_t n = e ? (size_t)(e - p) + 1 : strlen(p); if (l->n + n + 1 > l->cap) l->buf = realloc(l->buf, l->cap = l->cap ? l->cap * 2 : 1 << 16); memcpy(l->buf + l->n, p, n); l->n += n; p += n; if (!e) break; }
            for (u32 e = 0; e < PK_EVENT_COUNT; e++) l->count[e] += again.count[e], l->cues[e] += again.cues[e];
            i += ROLL_LEN;
        }
        if (fs->st.phase == SESSION_RESULTS) break;
        if (fs->st.phase == SESSION_MATCH && fs->sim.world.tick >= MATCH_TICKS) break;
    }
    (void)snap_tick;
    if (l->buf) l->buf[l->n] = 0;
    free(snap);
    free(t);
    fsession_free(fs);
    free(fs);
}

static void check_game(const Game *g)
{
    Log a = { 0 }, b = { 0 }, side = { 0 };
    run(g, &a, &side);
    run(g, &b, NULL);
    CHECK(a.n && a.n == b.n && !memcmp(a.buf, b.buf, a.n), "%s: two runs log the same events (%zu / %zu bytes)", g->name, a.n, b.n);
    // the forced rollback: the stretch's first pass (side.buf) against its second (the last ROLL_LEN ticks of the log), event lines only
    const Log *again = (const Log *)(uintptr_t)side.cap;
    CHECK(side.buf && again && again->buf && side.n == again->n && !memcmp(side.buf, again->buf, side.n), "%s: after a rollback of %d ticks the resim logs the same events (%zu / %zu bytes)", g->name,
          ROLL_LEN, side.n, again ? again->n : 0);
    CHECK(a.count[PK_MATCH_INTRO] == 1 && a.first[PK_MATCH_INTRO] == 1, "%s: match_intro once, on the first tick (%u times, tick %u)", g->name, (unsigned)a.count[PK_MATCH_INTRO], (unsigned)a.first[PK_MATCH_INTRO]);
    CHECK(a.count[PK_GO] == 1, "%s: go once (%u, tick %u)", g->name, (unsigned)a.count[PK_GO], (unsigned)a.first[PK_GO]);
    CHECK(a.count[PK_HIT] > 0 && a.count[PK_SWING_SMALL] + a.count[PK_SWING_BIG] > 0, "%s: hits (%u) and swings (%u) in a CPU match", g->name, (unsigned)a.count[PK_HIT], (unsigned)(a.count[PK_SWING_SMALL] + a.count[PK_SWING_BIG]));
    {   // the dodge script: P2 shields and dodges while the CPU attacks
        s_dodger = true;
        Log d = { 0 };
        FSession *fs = start(g);
        PackTrig *t = calloc(1, sizeof *t);
        for (u32 i = 0; i < 6000; i++) {
            step(fs);
            record(fs, t, &d, 0);
            if (fs->st.phase == SESSION_RESULTS || (fs->st.phase == SESSION_MATCH && fs->sim.world.tick >= 2400)) break;
        }
        s_dodger = false;
        printf("  %-9s dodge script: %u dodges, %u grabbed, %u hits\n", g->name, (unsigned)d.count[PK_DODGE], (unsigned)d.count[PK_GRABBED], (unsigned)d.count[PK_HIT]);
        CHECK(d.count[PK_DODGE] > 0, "%s: a shielding fighter's dodges are noticed", g->name);
        free(d.buf), free(t);
        fsession_free(fs);
        free(fs);
    }
    {   // hits by class, and the stun cues: a game that hits with knockback but never stuns has lost its hit_stun_* trigger
        const u32 hits = a.count[PK_HIT], cls[3] = { a.count[PK_HIT_SMALL], a.count[PK_HIT_MEDIUM], a.count[PK_HIT_BIG] }, st[2] = { a.count[PK_HIT_STUN_SMALL], a.count[PK_HIT_STUN_BIG] };
        const f32 inv = hits ? 100.0F / (f32)hits : 0.0F;
        printf("  %-9s hits %u: small %.0f%% medium %.0f%% big %.0f%% | stun small %.0f%% big %.0f%% | up smash on 80%%+ %u\n", g->name, (unsigned)hits, (double)((f32)cls[0] * inv), (double)((f32)cls[1] * inv),
               (double)((f32)cls[2] * inv), (double)((f32)st[0] * inv), (double)((f32)st[1] * inv), (unsigned)a.count[PK_UPSMASH_HIGH]);
        CHECK(hits == 0 || st[0] + st[1] > 0, "%s: %u hits with knockback and no hit_stun_small / hit_stun_big", g->name, (unsigned)hits);
    }
    {   // the up smash script
        s_upsmasher = true;
        Log d = { 0 };
        FSession *fs = start(g);
        PackTrig *t = calloc(1, sizeof *t);
        for (u32 i = 0; i < 6000; i++) {
            step(fs);
            record(fs, t, &d, 0);
            if (fs->st.phase == SESSION_RESULTS || (fs->st.phase == SESSION_MATCH && fs->sim.world.tick >= 2400) || d.count[PK_UPSMASH_HIGH]) break;
        }
        s_upsmasher = false;
        printf("  %-9s up smash script: %u upsmash_high, %u hits\n", g->name, (unsigned)d.count[PK_UPSMASH_HIGH], (unsigned)d.count[PK_HIT]);
        CHECK(d.count[PK_UPSMASH_HIGH] > 0, "%s: an up smash on a victim at 120%% fires upsmash_high", g->name);
        free(d.buf), free(t);
        fsession_free(fs);
        free(fs);
    }
    printf("  %-9s", g->name);
    for (s32 e = 0; e < PK_EVENT_COUNT; e++)
        if (a.count[e]) printf(" %s=%u/%u", kPackEventNames[e], (unsigned)a.count[e], (unsigned)a.cues[e]);
    printf("\n");
    if (s_logdir) {
        char path[512];
        snprintf(path, sizeof path, "%s/packtrig_%s.log", s_logdir, g->name);
        FILE *f = fopen(path, "w");
        if (f) { fwrite(a.buf, 1, a.n, f); fclose(f); }
    }
    free(a.buf), free(b.buf), free(side.buf);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    u32 only = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--log") && i + 1 < argc) s_logdir = argv[++i];
        else if (!strcmp(argv[i], "--game") && i + 1 < argc) only |= 1u << gamedata_parse_game(argv[++i]);
        else (void)gamedata_arg(&paths, argc, argv, &i);
    }
    u32 want = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&paths, want);
    char err[256];
    if (!have) {
        printf("SKIP: no game's data\n");
        return 0;
    }
    FILE *f = fopen(SM_SOURCE_DIR "/data_night/themes/mlg/pack.toml", "rb");
    if (!f) { printf("SKIP: no pack\n"); return 0; }
    char *txt = calloc(1, 1 << 20);
    fread(txt, 1, (1 << 20) - 1, f);
    fclose(f);
    if (themepack_parse(&s_pack, txt, err, sizeof err)) { printf("FAIL: pack: %s\n", err); return 1; }
    free(txt);
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) || session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kGames); i++) {
        if (!(have & (1u << kGames[i].mgame)) || (only && !(only & (1u << kGames[i].mgame))) || session_cell_find_in(&s_content, "mario", kGames[i].mgame) < 0) {
            printf("SKIP %s\n", kGames[i].name);
            continue;
        }
        check_game(&kGames[i]);
    }
    asset_cache_free(&s_cache);
    if (s_fail) { printf("frontend_packtrig: %d failure(s)\n", s_fail); return 1; }
    printf("frontend_packtrig: ok\n");
    return 0;
}
