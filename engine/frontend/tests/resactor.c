// frontend_resactor — the results screen's winner sandbox on each game's real fighter code (frontend/resactor.h), through its core API (no session): SKIPs a
// game without its data. Mario of each game:
//   the flat stage: the very long floor is in use (not the match's own stage), the fighter stands on it;
//   a long run: 3000 ticks of the stick held right keep the fighter on the floor, far from the middle, never KO'd;
//   a fuzz: 4000 ticks of random pads (any stick, any buttons, held for a few ticks at a time) never crash or hang, the fighter stays on or above the floor
//           within the floor's length, never dies; then 600 ticks of nothing stand it up in its Wait again;
//   crouch: the stick held down is the game's real squat; a taunt is cancelled by a button (the sandbox's special case) and a new D-pad press starts another;
//   the rollback ring: an actor that predicted wrong and re-enters the tick with the corrected pads ends in the state of one fed the corrected pads at once,
//           and re-emits the same events (the ring restores the state of that tick).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "resactor.h"
#include "sm_split.h"

static Manifest s_manifest;
static SessionContent s_content;
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Game { s32 mgame; const char *name; } Game;
static const Game kGames[] = { { MGAME_SSB64, "SSB64" }, { MGAME_MELEE, "Melee" }, { MGAME_BRAWL, "Brawl" }, { MGAME_SM4SH, "Smash 4" }, { MGAME_ULTIMATE, "Ultimate" } };

static MatchAssets *build_on(const Game *g, const char *fighter, s32 stage_mgame, s32 *kind_out)
{
    s32 cell = session_cell_find_in(&s_content, fighter, g->mgame);
    s32 r = cell >= 0 ? s_content.cells[cell].entry[g->mgame] : -1;
    if (r < 0 || !s_content.roster[r].ok) return NULL;
    const s32 kind = s_content.roster[r].kind;
    MatchKey k;
    memset(&k, 0, sizeof k);
    s32 si = s_content.default_stage[stage_mgame];
    k.stage_game = fsession_sm_game(stage_mgame);
    k.stage = si >= 0 ? s_content.stages[si].gkind : 0;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = fsession_sm_game(g->mgame);
    k.kinds[k.nchars++] = kind;
    const GameModule *gm = fsession_game_module(g->mgame);
    SmBodySpec b[SM_PLAYER_BODIES];
    u32 nb = gm && gm->bodies ? gm->bodies(kind, b, SM_PLAYER_BODIES - 1) : 0;
    for (u32 j = 0; j < nb && k.nchars < MATCH_KEY_CHARS; j++) {
        k.games[k.nchars] = fsession_sm_game(g->mgame);
        k.kinds[k.nchars++] = b[j].kind;
    }
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("FAIL: %s %s assets: %s\n", g->name, fighter, err);
        s_fail++;
        return NULL;
    }
    *kind_out = kind;
    return a;
}

static MatchAssets *build(const Game *g, const char *fighter, s32 *kind_out) { return build_on(g, fighter, g->mgame, kind_out); }

static const Entity *fighter_of(const ResActor *a) { return &resactor_core_sim(a)->world.entities[0]; }
static s32 class_of(const ResActor *a) { const Sim *s = resactor_core_sim(a); return (s32)split_class(&s->world, &s->world.entities[0]); }

typedef struct Rec { u32 tick, kind; s32 entity; u32 a0; } Rec;
static Rec s_rec[8192];
static u32 s_nrec;
static void rec_sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (s_nrec < 8192) s_rec[s_nrec++] = (Rec){ ev->tick, ev->kind, ev->entity, ev->nargs ? ev->args[0] : 0 };
}

static u32 s_rng = 0x9E3779B9u;
static u32 rnd(void) { s_rng ^= s_rng << 13, s_rng ^= s_rng >> 17, s_rng ^= s_rng << 5; return s_rng; }

static void check_game(const Game *g)
{
    s32 kind = 0;
    MatchAssets *as = build(g, "mario", &kind);
    if (!as) return;
    ResActor *a = resactor_new(as, g->mgame, kind, 0);
    CHECK(a != NULL, "%s: the sandbox spawns Mario", g->name);
    if (!a) { match_assets_free(as); free(as); return; }
    CHECK(resactor_core_flat(a), "%s: the flat stage is in use", g->name);
    const f32 sc = sm_game_scale(as, fsession_sm_game(g->mgame), 0);   // (canonical units a game unit is)
    const Entity *e = fighter_of(a);
    CHECK(class_of(a) == SM_SC_WAIT && fabsf(e->posture.pos.y) < 0.5F, "%s: it stands in its Wait on the floor after the pre-roll (class %d y %.2f)", g->name, (int)class_of(a), (double)e->posture.pos.y);

    // a long run
    u32 t = 0;
    SmPad run;
    memset(&run, 0, sizeof run);
    run.sx = 127;
    f32 worst_y = 0.0F;
    bool dead = false;
    for (u32 i = 0; i < 3000; i++, t++) {
        resactor_tick(a, t, &run, t, NULL);
        e = fighter_of(a);
        if (fabsf(e->posture.pos.y) > worst_y) worst_y = fabsf(e->posture.pos.y);
        dead |= class_of(a) == SM_SC_DEAD;
    }
    e = fighter_of(a);
    printf("  %-8s 3000 ticks of running: x %.0f, worst |y| %.3f, class %d\n", g->name, (double)e->posture.pos.x, (double)worst_y, (int)class_of(a));
    CHECK(e->posture.pos.x * sc > 150.0F && e->posture.pos.x * sc < 99000.0F, "%s: it ran far along the floor and is still on it", g->name);
    CHECK(worst_y * sc < 1.0F && !dead, "%s: the whole run on the floor, never KO'd", g->name);

    // crouch: the stick held down is the real squat; released it stands
    SmPad down, none;
    memset(&down, 0, sizeof down), memset(&none, 0, sizeof none);
    down.sy = -100;
    for (u32 i = 0; i < 40; i++, t++) resactor_tick(a, t, &none, t, NULL);
    for (u32 i = 0; i < 30; i++, t++) resactor_tick(a, t, &down, t, NULL);
    CHECK(class_of(a) == SM_SC_SQUAT, "%s: the stick held down crouches (class %d)", g->name, (int)class_of(a));
    for (u32 i = 0; i < 60; i++, t++) resactor_tick(a, t, &none, t, NULL);
    CHECK(class_of(a) == SM_SC_WAIT, "%s: released, it stands again (class %d)", g->name, (int)class_of(a));

    // a taunt: D-pad up; a button cancels it; a second D-pad press starts a fresh one
    SmPad dup;
    memset(&dup, 0, sizeof dup);
    dup.buttons = SM_PAD_DU;
    resactor_tick(a, t, &dup, t, NULL), t++;
    resactor_tick(a, t, &dup, t, NULL), t++;
    for (u32 i = 0; i < 10; i++, t++) resactor_tick(a, t, &none, t, NULL);
    CHECK(class_of(a) == SM_SC_TAUNT, "%s: D-pad up taunts (class %d)", g->name, (int)class_of(a));
    SmPad abtn;
    memset(&abtn, 0, sizeof abtn);
    abtn.buttons = SM_PAD_A;
    resactor_tick(a, t, &abtn, t, NULL), t++;
    CHECK(class_of(a) != SM_SC_TAUNT, "%s: a button cancels the taunt (class %d)", g->name, (int)class_of(a));
    for (u32 i = 0; i < 120; i++, t++) resactor_tick(a, t, &none, t, NULL);
    resactor_tick(a, t, &dup, t, NULL), t++;
    for (u32 i = 0; i < 12; i++, t++) resactor_tick(a, t, &none, t, NULL);
    const bool in1 = class_of(a) == SM_SC_TAUNT;
    resactor_tick(a, t, &dup, t, NULL), t++;   // (a new D-pad press: another taunt from Wait)
    for (u32 i = 0; i < 4; i++, t++) resactor_tick(a, t, &none, t, NULL);
    CHECK(in1 && class_of(a) == SM_SC_TAUNT, "%s: a new D-pad press during a taunt restarts it (class %d)", g->name, (int)class_of(a));

    // the fuzz
    bool alive = true, above = true, inside = true, finite = true;
    f32 miny = 0.0F;
    u32 miny_class = 0, miny_t = 0;
    SmPad cur;
    memset(&cur, 0, sizeof cur);
    for (u32 i = 0; i < 4000; i++, t++) {
        if (i % 3 == 0) {
            const u32 r = rnd();
            cur.sx = (s8)(r & 0xFF), cur.sy = (s8)((r >> 8) & 0xFF), cur.cx = (s8)((r >> 16) & 0xFF), cur.cy = (s8)((r >> 24) & 0xFF);
            u32 q = rnd();
            cur.buttons = (u16)((q & 0xFFFF) & (rnd() & 0xFFFF) & ~SM_PAD_START);   // (about a quarter of the buttons)
            if ((q >> 16) & 1) cur.buttons = 0;
            cur.l = (u8)(rnd() & 0xFF), cur.r = (u8)(rnd() & 0xFF);
        }
        if (!resactor_tick(a, t, &cur, t, NULL)) { alive = false; break; }
        const Sim *sim = resactor_core_sim(a);
        e = fighter_of(a);
        finite &= isfinite(e->posture.pos.x) && isfinite(e->posture.pos.y);
        if (e->posture.pos.y * sc < miny) miny = e->posture.pos.y * sc, miny_class = (u32)class_of(a), miny_t = t;
        above &= e->posture.pos.y * sc > -8.0F;   // (Melee's aerials dip a few units into the floor for a tick on landing, then it resolves)
        inside &= fabsf(e->posture.pos.x) * sc < 100000.0F;
        alive &= sim->world.nentities >= 1 && sim->world.entities[0].kind == SM_KIND_FIGHTER && class_of(a) != SM_SC_DEAD;
    }
    printf("  %-8s fuzz: min y %.2f (class %u, tick %u), x %.0f y %.1f class %d entities %d\n", g->name, (double)miny, miny_class, miny_t, (double)fighter_of(a)->posture.pos.x, (double)fighter_of(a)->posture.pos.y, (int)class_of(a), (int)resactor_core_sim(a)->world.nentities);
    CHECK(finite && above && inside && alive, "%s: 4000 random ticks: finite, never through the floor, inside it, alive (finite %d above %d inside %d alive %d)", g->name, finite, above, inside, alive);
    for (u32 i = 0; i < 900; i++, t++) resactor_tick(a, t, &none, t, NULL);
    e = fighter_of(a);
    CHECK(fabsf(e->posture.pos.y) < 0.5F && (class_of(a) == SM_SC_WAIT || class_of(a) == SM_SC_SQUAT), "%s: after the fuzz and 900 idle ticks it stands on the floor (class %d y %.2f)", g->name, (int)class_of(a), (double)e->posture.pos.y);
    resactor_destroy(a);

    // the rollback ring: A predicts neutral for ticks 20..29 then re-enters tick 20 with the corrected pads; B steps the corrected pads at once
    ResActor *A = resactor_new(as, g->mgame, kind, 0), *B = resactor_new(as, g->mgame, kind, 0);
    CHECK(A && B && resactor_core_hash(A) == resactor_core_hash(B), "%s: two fresh actors are the same", g->name);
    if (A && B) {
        SmPad fix[40];
        memset(fix, 0, sizeof fix);
        for (int i = 0; i < 40; i++) fix[i].sx = (s8)(i < 30 ? 90 : 0);
        fix[24].buttons = SM_PAD_A, fix[27].buttons = SM_PAD_X;
        const SimEventSink sink = { rec_sink, NULL };
        for (u32 u = 0; u < 20; u++) resactor_tick(A, u, &fix[u], u, NULL), resactor_tick(B, u, &fix[u], u, NULL);
        for (u32 u = 20; u < 30; u++) resactor_tick(A, u, &none, u, &sink);   // (the wrong prediction)
        s_nrec = 0;
        const u32 first = s_nrec;
        for (u32 u = 20; u < 40; u++) CHECK(resactor_tick(A, u, &fix[u], u, &sink), "%s: tick %u re-entered from the ring", g->name, (unsigned)u);
        const u32 na = s_nrec - first;
        static Rec ra[8192];
        memcpy(ra, s_rec, sizeof(Rec) * s_nrec);
        s_nrec = 0;
        for (u32 u = 20; u < 40; u++) resactor_tick(B, u, &fix[u], u, &sink);
        const u32 nb2 = s_nrec;
        bool same = na == nb2;
        for (u32 i = 0; i < na && i < nb2; i++) same &= ra[i].tick == s_rec[i].tick && ra[i].kind == s_rec[i].kind && ra[i].entity == s_rec[i].entity && ra[i].a0 == s_rec[i].a0;
        printf("  %-8s rollback: %u events re-emitted, %u from the straight run\n", g->name, (unsigned)na, (unsigned)nb2);
        CHECK(resactor_core_hash(A) == resactor_core_hash(B), "%s: rolled back and corrected = stepped right the first time", g->name);
        CHECK(same, "%s: the re-emitted events are the straight run's", g->name);
        // a tick older than the ring holds is refused (the caller starts a fresh actor)
        CHECK(!resactor_tick(A, 3, &none, 3, NULL), "%s: a tick the ring no longer holds is refused", g->name);
    }
    resactor_destroy(A), resactor_destroy(B);
    match_assets_free(as);
    free(as);
}


// A mixed match's winner (the fighter's game is not the stage's game): the flat stage replaces the stage as every game sees it (the stage views are rebuilt).
static void check_mixed(const Game *g, const Game *stage_g)
{
    s32 kind = 0;
    MatchAssets *as = build_on(g, "mario", stage_g->mgame, &kind);
    if (!as) return;
    ResActor *a = resactor_new(as, g->mgame, kind, 0);
    CHECK(a && resactor_core_flat(a), "%s on %s's stage: the flat stage is in use", g->name, stage_g->name);
    if (!a) { match_assets_free(as); free(as); return; }
    const f32 sc = sm_game_scale(as, fsession_sm_game(g->mgame), 0);
    SmPad run, cur;
    memset(&run, 0, sizeof run), memset(&cur, 0, sizeof cur);
    run.sx = 127;
    bool ok = true;
    u32 t = 0;
    for (u32 i = 0; i < 1500; i++, t++) {
        resactor_tick(a, t, &run, t, NULL);
        ok &= fabsf(fighter_of(a)->posture.pos.y) * sc < 1.0F;
    }
    const f32 x = fighter_of(a)->posture.pos.x * sc;
    for (u32 i = 0; i < 1500; i++, t++) {
        if (i % 3 == 0) {
            const u32 r = rnd();
            cur.sx = (s8)(r & 0xFF), cur.sy = (s8)((r >> 8) & 0xFF), cur.cx = (s8)((r >> 16) & 0xFF), cur.cy = (s8)((r >> 24) & 0xFF);
            cur.buttons = (u16)((rnd() & 0xFFFF) & (rnd() & 0xFFFF) & ~SM_PAD_START);
        }
        resactor_tick(a, t, &cur, t, NULL);
        ok &= isfinite(fighter_of(a)->posture.pos.y) && fighter_of(a)->posture.pos.y * sc > -8.0F;
    }
    printf("  %-8s on %s's stage: ran to %.0f canonical units, fuzz ok %d\n", g->name, stage_g->name, (double)x, ok);
    CHECK(x > 150.0F && ok, "%s on %s's stage: runs along the floor, the fuzz stays on it", g->name, stage_g->name);
    resactor_destroy(a);
    match_assets_free(as);
    free(as);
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
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kGames); i++) {
        if (!(have & (1u << kGames[i].mgame))) {
            printf("SKIP %s: no data\n", kGames[i].name);
            continue;
        }
        check_game(&kGames[i]);
    }
    // a few mixed matches: each game's Mario winning on another game's stage
    for (u32 i = 0; i < SM_ARRAY_COUNT(kGames); i++) {
        const Game *w = &kGames[i], *st = &kGames[(i + 1) % SM_ARRAY_COUNT(kGames)];
        if ((have & (1u << w->mgame)) && (have & (1u << st->mgame))) check_mixed(w, st);
    }
    if (s_fail) {
        printf("frontend_resactor: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_resactor: ok\n");
    return 0;
}
