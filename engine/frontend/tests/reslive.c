// frontend_reslive — the results screen's LIVE winner (frontend/reslive.h): the match's own World runs on into the results, the winner driven by its pad.
// Through FSession as the app runs a match, per game with its data (SKIPs a game without it): Mario vs Mario (P1 wins), the game decided with a fireball
// in flight and the loser still alive (a timed-out match's), then through the lap, the covered handoff and into the results:
//   the handoff: World.rules.results is set, the loser's body is put away (out), every article is gone, the winner stands in its Wait on the very long floor
//                at the middle, MatchStats are what they were, the game is not decided a second time, the sounds of what was removed are cut;
//   control: the winner's stick walks the fighter, its A attacks (sound events leave through the session's sink), a D-pad press is the game's taunt and a button
//            cancels it (a stop event), the stick down is the real squat; a loser's pad does nothing to the fighter, START leaves for the character select;
//   sync: two sessions fed alike have equal checksums through the results; a session that predicted a wrong winner pad and re-steps from a snapshot with the
//         right one ends equal to a straight run (rollback exact: no ring); a snapshot taken in the results loads into a fresh session that then steps
//         identically (a late spectator); a match whose handoff cannot run (SM_RES_SANDBOX / the debug switch) still ends with the old paths.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "reslive.h"
#include "sm_player.h"
#include "sm_split.h"
#include "sm_start.h"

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

static FSession *new_match(const Game *g, u32 seed)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(fs, 3u);
    MenuState *m = &fs->st.menus;
    for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_content, "mario", g->mgame), m->game[p] = (s8)g->mgame;
    m->stage = (s8)s_content.default_stage[g->mgame];
    MatchDesc d = fsession_desc_from_menus(fs);
    fsession_start_loading(fs, &d);
    return fs;
}

// The events of a stretch of ticks as the audio and effect queues key them: (world tick, entity, sequence, kind). A resimulation after a corrected prediction
// must re-emit exactly the straight run's keys (the queues de-duplicate on them: no effect or sound twice, none lost).
typedef struct Rec { u32 tick; s32 entity; u32 seq, kind; } Rec;
typedef struct Log { Rec r[8192]; u32 n; } Log;
static void rec_sink(void *u, const SimEvent *ev)
{
    Log *l = u;
    if (l->n < 8192) l->r[l->n++] = (Rec){ ev->tick, ev->entity, ev->seq, ev->kind };
}
static int rec_cmp(const void *a, const void *b)
{
    const Rec *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    if (x->entity != y->entity) return x->entity < y->entity ? -1 : 1;
    if (x->seq != y->seq) return x->seq < y->seq ? -1 : 1;
    return x->kind < y->kind ? -1 : x->kind > y->kind;
}
static void record(FSession *fs, Log *l)
{
    fs->present[FSESSION_PRESENT_VISUAL].user = l;
    fs->present[FSESSION_PRESENT_VISUAL].event = rec_sink;
}

static u32 s_plays, s_stops;
static void sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (ev->kind == 0x101 || ev->kind == 0x10001) s_stops++;   // (the games' sound stops: see taunts.c)
    if (ev->kind == 0x100 || ev->kind == 0x10000 || ev->kind == 0x10002 || (ev->kind >= 0x0A00 && ev->kind <= 0x0A0A && ev->kind != 0x0A03)) s_plays++;
}

static void step(FSession *fs, const PadFrame *pads)
{
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
        else if (pads) in[p] = pads[p];
    }
    fsession_step(fs, in);
}

static void hold(FSession *fs, s32 n, const PadFrame *pads)
{
    for (s32 i = 0; i < n; i++) step(fs, pads);
}

static s32 articles(const World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) n += w->entities[i].kind != SM_KIND_NONE && w->entities[i].kind != SM_KIND_FIGHTER && w->entities[i].kind != SM_KIND_DORMANT;
    return n;
}

static const Entity *winner_of(const FSession *fs)
{
    return player_active_c(&fs->sim.world, fs->st.stats.winner < SESSION_MAX_PLAYERS ? fs->st.stats.winner : 0);
}

// A match to the point the game is decided with a fireball in flight (P1's B for a few ticks after the countdown), P2 alive: the decision, the lap, the
// handoff, the results' first ticks. *art: articles alive at the decision; *kos: the stats' falls at it.
static FSession *to_results(const Game *g, u32 seed, s32 *art, u32 *falls)
{
    FSession *fs = new_match(g, seed);
    PadFrame b[SESSION_MAX_PLAYERS];
    memset(b, 0, sizeof b);
    b[0].buttons = PAD_B;
    for (s32 i = 0; i < 900 && !(fs->st.phase == SESSION_MATCH && fs->st.timer == 0 && fs->sim.world.game_status == SM_GS_PLAY); i++) step(fs, NULL);
    hold(fs, 20, NULL);
    hold(fs, 3, b);
    hold(fs, 14, NULL);   // (the fireball is out)
    if (art) *art = articles(&fs->sim.world);
    if (falls) *falls = fs->st.stats.falls[1];
    fsession_debug_popup(fs, PARTY_POPUP_NONE);   // P1 wins, P2 out of the order but alive in the World
    hold(fs, (s32)FSESSION_GAME_TICKS_OF(&fs->st) + 60, NULL);   // (the decided match's window: the stage game's own end by day, ui/vtrans.h)
    return fs;
}

static u64 sum(const FSession *fs) { return sim_checksum(&fs->sim); }

static void check_game(const Game *g)
{
    s32 art = 0;
    u32 falls = 0;
    FSession *fs = to_results(g, 71, &art, &falls);
    printf("  %-8s the decision with %d article(s) in the air\n", g->name, (int)art);
    CHECK(fs->st.phase == SESSION_RESULTS && fs->st.stats.winner == 0, "%s: the results, P1 the winner (phase %d)", g->name, (int)fs->st.phase);
    CHECK(fs->sim.world.rules.results && reslive_active(fs), "%s: the live path is on", g->name);
    const World *w = &fs->sim.world;
    const Entity *e = winner_of(fs), *lose = player_active_c(w, 1);
    CHECK(e && e->kind == SM_KIND_FIGHTER, "%s: the winner's body is in play", g->name);
    CHECK(!lose || lose->kind == SM_KIND_NONE, "%s: the loser's body is put away", g->name);
    CHECK(w->rules.out[1] == 1, "%s: the loser is out", g->name);
    CHECK(articles(w) == 0, "%s: no article or item left (had %d)", g->name, (int)art);
    CHECK(fs->st.stats.falls[1] == falls && fs->st.stats.nout == 1, "%s: MatchStats are as they were at the decision", g->name);
    const f32 sc = sm_game_scale(fs->sim.assets, fsession_sm_game(g->mgame), 0);
    CHECK(e && fabsf(e->posture.pos.y) * sc < 1.0F && fabsf(e->posture.pos.x) * sc < 5.0F, "%s: the winner stands at the middle of the floor (x %.2f y %.2f)", g->name, e ? (double)e->posture.pos.x : 0.0, e ? (double)e->posture.pos.y : 0.0);
    CHECK(e && split_class(w, e) == SM_SC_WAIT, "%s: in its Wait (class %d)", g->name, e ? (int)split_class(w, e) : -1);
    CHECK(w->rules.lap && w->rules.results, "%s: the KO rules stay down, the taunt cancel is on", g->name);
    CHECK(fs->st.stats.winner == 0 && fs->st.stats.place[0] == 0 && fs->st.stats.place[1] == 1, "%s: places 1st and 2nd", g->name);

    // control
    PadFrame none[SESSION_MAX_PLAYERS], right[SESSION_MAX_PLAYERS], loser[SESSION_MAX_PLAYERS], start[SESSION_MAX_PLAYERS], atk[SESSION_MAX_PLAYERS], up[SESSION_MAX_PLAYERS],
        cancel[SESSION_MAX_PLAYERS], down[SESSION_MAX_PLAYERS];
    memset(none, 0, sizeof none), memset(right, 0, sizeof right), memset(loser, 0, sizeof loser), memset(start, 0, sizeof start), memset(atk, 0, sizeof atk);
    memset(up, 0, sizeof up), memset(cancel, 0, sizeof cancel), memset(down, 0, sizeof down);
    right[0].sx = 100;
    loser[1].sx = 100, loser[1].sy = -100, loser[1].buttons = PAD_A | PAD_X | PAD_DDOWN | PAD_B;
    start[0].buttons = PAD_START;
    atk[0].buttons = PAD_A;
    up[0].buttons = PAD_DUP;
    cancel[0].buttons = PAD_A;
    down[0].sy = -100;
    FSession *ref = to_results(g, 71, NULL, NULL), *lo = to_results(g, 71, NULL, NULL), *st = to_results(g, 71, NULL, NULL), *wk = to_results(g, 71, NULL, NULL);
    CHECK(sum(ref) == sum(lo) && sum(ref) == sum(st) && sum(ref) == sum(wk) && sum(ref) == sum(fs), "%s: the same World to begin with (the handoff is deterministic)", g->name);
    hold(ref, 40, none), hold(lo, 40, loser), hold(st, 3, start), hold(st, 37, none), hold(wk, 40, right);
    CHECK(sum(ref) == sum(lo), "%s: a loser's stick, buttons and D-pad do nothing to the World", g->name);
    CHECK(st->st.phase == SESSION_CSS, "%s: START leaves the results for the character select (it never reaches the fighter)", g->name);
    const Entity *e0 = winner_of(ref), *e1 = winner_of(wk);
    CHECK(e0 && e1 && fabsf(e1->posture.pos.x - e0->posture.pos.x) * sc > 10.0F, "%s: the winner's stick walks the fighter (%.1f)", g->name, e0 && e1 ? (double)(e1->posture.pos.x - e0->posture.pos.x) * (double)sc : 0.0);
    // an attack: its sound events leave through the session's sink
    s_plays = s_stops = 0;
    fs->present[FSESSION_PRESENT_VISUAL].event = sink;
    hold(fs, 3, atk);
    hold(fs, 30, none);
    CHECK(s_plays > 0, "%s: the winner's attack plays its sounds (%u)", g->name, (unsigned)s_plays);
    hold(fs, 120, none);
    // a NEW article after the handoff: the winner's fireball exists in the live World (what the box draws: models.c res_actor_scene's article draws)
    PadFrame bp[SESSION_MAX_PLAYERS];
    memset(bp, 0, sizeof bp);
    bp[0].buttons = PAD_B;
    hold(fs, 3, bp);
    s32 art_max = 0;
    for (s32 i = 0; i < 40; i++) {
        step(fs, NULL);
        const s32 na = articles(&fs->sim.world);
        if (na > art_max) art_max = na;
    }
    CHECK(art_max >= 1, "%s: the winner's special spawns a NEW article in the results (%d)", g->name, (int)art_max);
    hold(fs, 160, none);
    // a taunt, then a cancel
    hold(fs, 3, up);
    hold(fs, 10, none);
    CHECK(winner_of(fs) && split_class(&fs->sim.world, winner_of(fs)) == SM_SC_TAUNT, "%s: the D-pad is the game's taunt (class %d)", g->name, winner_of(fs) ? (int)split_class(&fs->sim.world, winner_of(fs)) : -1);
    s_stops = 0;
    hold(fs, 2, cancel);
    CHECK(winner_of(fs) && split_class(&fs->sim.world, winner_of(fs)) != SM_SC_TAUNT, "%s: a button cancels it (class %d)", g->name, winner_of(fs) ? (int)split_class(&fs->sim.world, winner_of(fs)) : -1);
    CHECK(s_stops > 0 || g->mgame == MGAME_SSB64, "%s: the cancel cuts the taunt's sounds (%u stop events)", g->name, (unsigned)s_stops);
    hold(fs, 120, none);
    hold(fs, 30, down);
    CHECK(winner_of(fs) && split_class(&fs->sim.world, winner_of(fs)) == SM_SC_SQUAT, "%s: the stick down is the real squat (class %d)", g->name, winner_of(fs) ? (int)split_class(&fs->sim.world, winner_of(fs)) : -1);
    fs->present[FSESSION_PRESENT_VISUAL].event = NULL;

    // sync: the same pads, the same checksums; a mispredicted winner pad re-stepped from a snapshot; a snapshot loaded into a fresh session
    FSession *a = to_results(g, 72, NULL, NULL), *b = to_results(g, 72, NULL, NULL);
    hold(a, 60, none), hold(b, 60, none);
    CHECK(fsession_checksum(a) == fsession_checksum(b), "%s: two sessions fed alike agree", g->name);
    const size_t n = fsession_state_size();
    u8 *snap = malloc(n), *late = malloc(n);
    fsession_save(a, snap);
    fsession_save(b, late);
    hold(a, 40, right);   // the truth: the stick right
    hold(b, 40, loser);   // a wrong prediction (the winner's pad neutral)
    CHECK(fsession_checksum(a) != fsession_checksum(b), "%s: the prediction differs (the winner's stick is felt)", g->name);
    fsession_load(b, late);
    hold(b, 40, right);   // the resimulation with the corrected pad
    CHECK(fsession_checksum(a) == fsession_checksum(b), "%s: the resimulation equals a straight run (rollback exact)", g->name);
    // the events a resimulation re-emits: the same keys as the straight run (the effect queue's rollback accounting; fx the same as sound)
    {
        static Log la, lb;
        la.n = lb.n = 0;
        FSession *e1 = to_results(g, 73, NULL, NULL), *e2 = to_results(g, 73, NULL, NULL);
        hold(e1, 40, none), hold(e2, 40, none);
        u8 *sv = malloc(n);
        fsession_save(e2, sv);
        record(e1, &la);
        hold(e1, 3, atk), hold(e1, 40, right);
        hold(e2, 43, none);   // (a wrong prediction first)
        fsession_load(e2, sv);
        record(e2, &lb);
        hold(e2, 3, atk), hold(e2, 40, right);
        qsort(la.r, la.n, sizeof la.r[0], rec_cmp), qsort(lb.r, lb.n, sizeof lb.r[0], rec_cmp);
        CHECK(la.n > 0, "%s: the live World emits events through the results (%u)", g->name, (unsigned)la.n);
        CHECK(la.n == lb.n && !memcmp(la.r, lb.r, la.n * sizeof la.r[0]), "%s: a resimulation re-emits the straight run's event keys (%u / %u)", g->name, (unsigned)la.n, (unsigned)lb.n);
        free(sv), free(e1), free(e2);
    }
    FSession *c = calloc(1, sizeof *c);
    fsession_init(c, &s_content, (FSessionAssets){ get_assets, &s_cache }, 72);
    fsession_load(c, snap);   // a late spectator: the snapshot taken in the results
    hold(c, 40, right);
    CHECK(fsession_checksum(a) == fsession_checksum(c), "%s: a snapshot loaded into a fresh session steps identically", g->name);
    free(snap), free(late);
    free(a), free(b), free(c), free(ref), free(lo), free(st), free(wk), free(fs);

    // the old paths: with the handoff off the World is cleared at the results and the sandbox stands in
    fsession_debug_results_sandbox(1);
    FSession *sb = to_results(g, 71, NULL, NULL);
    CHECK(sb->st.phase == SESSION_RESULTS && !sb->sim.world.rules.results && !reslive_active(sb), "%s: the handoff off: the old sandbox's results", g->name);
    free(sb);
    fsession_debug_results_sandbox(-1);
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
        if (!(have & (1u << kGames[i].mgame))) {
            printf("SKIP %s: no data\n", kGames[i].name);
            continue;
        }
        if (session_cell_find_in(&s_content, "mario", kGames[i].mgame) < 0) {
            printf("SKIP %s: no Mario\n", kGames[i].name);
            continue;
        }
        printf("%s\n", kGames[i].name);
        fsession_debug_results_sandbox(0);
        check_game(&kGames[i]);
    }
    asset_cache_free(&s_cache);
    if (s_fail) {
        printf("frontend_reslive: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_reslive: ok\n");
    return 0;
}
