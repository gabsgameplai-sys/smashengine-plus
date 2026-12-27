// frontend_tiebreak — the tiebreak match rule on constructed same-frame ties in Melee (Foxes on Final
// Destination, through the Sim; research/port_priority.md):
//   grab:     P1 and P2 face each other and grab (Z) on the same frame;
//   ledge:    P1 and P2 fall side by side from the same point to the right ledge and catch it together;
//   hit:      P1 and P3 jab P2 from both sides on the same frame (equal knockback);
//   push:     P1 and P2 stand exactly on top of each other;
//   throw:    P1 grabs and throws P2, and the mirror (P2 throws P1): the victim's hitstun.
// Checks, per scenario:
//   1. faithful: the game's port priority (the lower port grabs, keeps the ledge, gives the
//      trajectory, is pushed left; a lower port's throw gives a frame less hitstun);
//   2. random: the tie goes both ways over 24 match seeds, and each seed gives the same outcome twice;
//      the throw's hitstun is the same from either port (the higher port's);
//   3. under random, a restore and resimulation (save, step 1-6 ticks, load, step again) gives the
//      same checksums at every tick, and a Sim loaded from a snapshot steps to the same state.
// And the rules through the session: the select screen starts on random ties (the toggle is off the bar for now) and
// FSESSION_STOCKS stocks, A on the stock count's halves changes it,
// the descriptor carries it, and the match's World gets it with the descriptor's seed.
//
//   frontend_tiebreak [--iso melee.iso]      (SKIPs without the Melee disc)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "sm_sim.h"

#define MAXF 3
#define SEEDS 24
#define TICKS 90

static MatchAssets *s_assets;
static CharId s_fox;
static Sim s_sim, s_other;
static int s_fail;

typedef struct Scn {
    const char *name;
    s32 n;                      // fighters (ports 0..n-1)
    Vec3 pos[MAXF];
    s32 facing[MAXF];
    s32 ticks;
    void (*input)(s32 port, s32 t, InputRaw *in);
    s32 (*observe)(const World *w, s32 t, s32 got);   // the outcome so far (-1 = none yet)
} Scn;

static const Entity *fighter(const World *w, s32 port)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == port) return &w->entities[i];
    return NULL;
}

// --- scenarios -------------------------------------------------------------------------------------

static void in_grab(s32 port, s32 t, InputRaw *in)
{
    (void)port;
    if (t == 30) in->buttons = SM_BTN_Z;
}
static s32 obs_grab(const World *w, s32 t, s32 got)
{
    (void)t;
    if (got >= 0) return got;
    s32 who = -1, n = 0;   // the frame's grab contacts (the Grab phase's log)
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_GRAB) who = w->entities[w->hitlog.ev[i].attacker].fighter.port, n++;
    if (n == 0) return -1;
    // the grabber holds, the other is held
    const Entity *g = fighter(w, who), *v = fighter(w, 1 - who);
    bool held = v->sm.id >= MS_CAPTUREPULLEDHI && g->sm.id == MS_CATCHPULL;
    return n == 1 && held ? who : 9;
}

static void in_none(s32 port, s32 t, InputRaw *in) { (void)port, (void)t, (void)in; }
static s32 obs_ledge(const World *w, s32 t, s32 got)
{
    (void)t;
    if (got >= 0) return got;
    s32 who = -1, n = 0;
    for (s32 p = 0; p < 2; p++) {
        s32 st = fighter(w, p)->sm.id;
        if (st == MS_CLIFFCATCH || st == MS_CLIFFWAIT) who = p, n++;
    }
    return n == 1 ? who : n == 2 ? 9 : -1;
}

static void in_jab(s32 port, s32 t, InputRaw *in)
{
    if (port != 1 && t == 30) in->buttons = SM_BTN_A;
}
static s32 obs_hit(const World *w, s32 t, s32 got)
{
    (void)t;
    if (got >= 0) return got;
    s32 v = entity_index(w, fighter(w, 1));
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind == SM_HEV_DAMAGE && ev->victim == v && ev->attacker >= 0) return w->entities[ev->attacker].fighter.port;
    }
    return -1;
}

static s32 obs_push(const World *w, s32 t, s32 got)
{
    if (t != 40) return got;
    f32 a = fighter(w, 0)->posture.pos.x, b = fighter(w, 1)->posture.pos.x;
    return a < b ? 0 : b < a ? 1 : 9;   // the one on the left
}

// The thrower grabs at 30 and throws forward at 60; the other stands.
static s32 s_thrower;
static void in_throw(s32 port, s32 t, InputRaw *in)
{
    if (port != s_thrower) return;
    if (t == 30) in->buttons = SM_BTN_Z;
    if (t >= 60 && t < 64) in->stick_x = (s16)(port == 0 ? 127 : -127);
}
static s32 obs_throw(const World *w, s32 t, s32 got)
{
    (void)t;
    if (got >= 0) return got;
    const Entity *v = fighter(w, 1 - s_thrower);
    return melee_cext(v)->h.hitstun ? (s32)MV_F((Entity *)v, 0) : -1;   // the first tick in hitstun
}

static const Scn kGrab = { "grab", 2, { { -7.0F, 0.0F, 0.0F }, { 7.0F, 0.0F, 0.0F } }, { 1, -1 }, TICKS, in_grab, obs_grab };
static const Scn kLedge = { "ledge", 2, { { 88.0F, -4.0F, 0.0F }, { 88.0F, -4.0F, 0.0F } }, { -1, -1 }, TICKS, in_none, obs_ledge };
static const Scn kHit = { "hit", 3, { { -8.0F, 0.0F, 0.0F }, { 0.0F, 0.0F, 0.0F }, { 8.0F, 0.0F, 0.0F } }, { 1, 1, -1 }, TICKS, in_jab, obs_hit };
static const Scn kPush = { "push", 2, { { 0.0F, 0.0F, 0.0F }, { 0.0F, 0.0F, 0.0F } }, { 1, 1 }, 45, in_none, obs_push };
static const Scn kThrow = { "throw", 2, { { -7.0F, 0.0F, 0.0F }, { 7.0F, 0.0F, 0.0F } }, { 1, -1 }, 110, in_throw, obs_throw };

// --- the runner --------------------------------------------------------------------------------------

static void setup(Sim *s, const Scn *c, u8 mode, u32 seed)
{
    sim_init(s, s_assets, seed, c->n + MELEE_ITEM_SLOTS);
    sim_set_tiebreak(s, mode, seed);
    World *w = &s->world;
    for (s32 p = 0; p < c->n; p++) {
        w->tick = (u32)-1;
        Entity *e = melee_spawn_fighter(w, s_fox, p, c->pos[p], c->facing[p]);
        melee_ext(e)->in.disabled = 0;
    }
    w->tick = 0;
}

static void step(Sim *s, const Scn *c, s32 t)
{
    InputRaw in[SM_MAX_PORTS];
    memset(in, 0, sizeof in);
    for (s32 p = 0; p < c->n; p++) c->input(p, t, &in[p]);
    sim_step(s, in);
}

// One run: the outcome, and (with `checks`) the rollback and snapshot checks along the way.
static s32 run(const Scn *c, u8 mode, u32 seed, bool checks)
{
    static u64 ck[512];
    static u8 snap[SIM_STATE_MAX];
    Sim *s = &s_sim;
    setup(s, c, mode, seed);
    s32 got = -1;
    for (s32 t = 0; t < c->ticks; t++) {
        step(s, c, t);
        ck[t] = sim_checksum(s);
        got = c->observe(&s->world, t, got);
    }
    if (!checks) return got;
    // restore-and-resimulate: every tick's checksum as the plain run's
    setup(s, c, mode, seed);
    u32 x = seed * 2654435761u + 1u;
    s32 bad = 0;
    for (s32 t = 0; t < c->ticks; t++) {
        step(s, c, t);
        if (sim_checksum(s) != ck[t]) bad++;
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        if (t % 7 == 3 && t + 6 < c->ticks) {
            sim_save(s, snap);
            s32 depth = 1 + (s32)(x % 6);
            for (s32 k = 1; k <= depth; k++) step(s, c, t + k);
            sim_load(s, snap);
            // a second Sim at another address, loaded from the snapshot, steps to the same state
            sim_init(&s_other, s_assets, seed, c->n + MELEE_ITEM_SLOTS);
            memset(&s_other.world, 0xA5, sizeof s_other.world);
            sim_load(&s_other, snap);
            step(&s_other, c, t + 1);
            if (sim_checksum(&s_other) != ck[t + 1]) bad++;
        }
    }
    if (bad) {
        printf("  FAIL  %s: %d ticks differ after a restore and resimulation (%s, seed %u)\n", c->name, bad,
               mode ? "random" : "faithful", seed);
        s_fail++;
    }
    return got;
}

static void expect(const char *what, long got, long want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-66s got %ld want %ld\n", ok ? "PASS" : "FAIL", what, got, want);
}

// A tie: faithful gives it to `faithful_winner`; random gives it to each of a and b over the seeds,
// and the same seed twice gives the same winner.
static void tie(const Scn *c, s32 faithful_winner, s32 a, s32 b)
{
    printf("%s\n", c->name);
    s32 f = run(c, SM_TIEBREAK_FAITHFUL, 1, true);
    char msg[96];
    snprintf(msg, sizeof msg, "faithful: P%d (port priority)", faithful_winner + 1);
    expect(msg, f, faithful_winner);
    s32 na = 0, nb = 0, other = 0, same = 0;
    for (u32 seed = 1; seed <= SEEDS; seed++) {
        s32 r = run(c, SM_TIEBREAK_RANDOM, seed, seed <= 3);
        na += r == a, nb += r == b, other += r != a && r != b;
        same += run(c, SM_TIEBREAK_RANDOM, seed, false) == r;
    }
    printf("  random over %d seeds: P%d %d, P%d %d, neither %d\n", SEEDS, a + 1, na, b + 1, nb, other);
    expect("random: both outcomes happen", na > 0 && nb > 0, 1);
    expect("random: always one of the two", other, 0);
    expect("random: a seed gives the same outcome again", same, SEEDS);
}

// --- the rule through the session ------------------------------------------------------------------

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_fs;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, true);
    return e ? e->assets : NULL;
}

static void fs_step(u16 p0_buttons)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    in[0].buttons = p0_buttons;
    fsession_step(&s_fs, in);
}

static void session_rule(void)
{
    printf("session\n");
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("  (no manifest: %s)\n", err);
    if (session_content_load(&s_content, &s_manifest, 1u << MGAME_MELEE, err, sizeof err)) {
        printf("  FAIL  content: %s\n", err);
        s_fail++;
        return;
    }
    asset_cache_init(&s_cache, true);
    fsession_init(&s_fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 99);
    MenuState *m = &s_fs.st.menus;
    expect("the select screen starts on random", m->tiebreak, SM_TIEBREAK_RANDOM);
    fs_step(PAD_A);   // P1 joins
    fs_step(0);
    // The rules bar's stock count (the tiebreak is off the bar for now: it stays random).
    expect("the stock count starts at FSESSION_STOCKS", m->stocks, FSESSION_STOCKS);
    UiRect r = css_rules_rect(&s_content);
    m->cursor_x[0] = r.x + r.w * 0.75F, m->cursor_y[0] = r.y + r.h * 0.5F;   // (the stick would take a while)
    fs_step(PAD_A);
    expect("A on its right half: one more", m->stocks, FSESSION_STOCKS + 1);
    fs_step(0);
    m->cursor_x[0] = r.x + r.w * 0.25F;
    for (s32 i = 0; i < CSS_STOCKS_MAX + 2; i++) fs_step(PAD_A), fs_step(0);
    expect("A on its left half: down to the minimum", m->stocks, CSS_STOCKS_MIN);
    fs_step(PAD_A);
    expect("the tiebreak stays random", m->tiebreak, SM_TIEBREAK_RANDOM);
    m->cursor_x[0] = r.x + r.w * 0.75F;
    fs_step(0), fs_step(PAD_A), fs_step(0);
    expect("the descriptor carries the stock count", fsession_desc_from_menus(&s_fs).stocks, CSS_STOCKS_MIN + 1);
    // A Melee match from a descriptor: two Foxes on the default stage.
    MatchDesc d = fsession_desc_from_menus(&s_fs);
    s32 e = session_roster_find(&s_content, MGAME_MELEE, melee_kind_from_name("fox"));
    for (s32 p = 0; p < 2; p++)
        d.slot[p] = (MatchSlot){ 1, MGAME_MELEE, (s16)(e >= 0 ? s_content.roster[e].fighter : -1), (s16)melee_kind_from_name("fox"), 0, 0 };
    d.stage = (s16)s_content.default_stage[MGAME_MELEE];
    d.stage_game = MGAME_MELEE;
    fsession_start_loading(&s_fs, &d);
    for (s32 t = 0; t < FSESSION_LOAD_TICKS + 2 && s_fs.st.phase != SESSION_MATCH; t++) fs_step(0);
    const World *w = &s_fs.sim.world;
    expect("the match began", s_fs.st.phase, SESSION_MATCH);
    expect("its World's rule", w->rules.tiebreak, SM_TIEBREAK_RANDOM);
    expect("its stocks", w->rules.stocks[0], CSS_STOCKS_MIN + 1);
    expect("... keyed by the descriptor's seed", w->rules.seed == d.seed, 1);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    if (!(gamedata_open(&paths, 1u << MGAME_MELEE) & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    s_assets = malloc(sizeof *s_assets);
    match_assets_init(s_assets);
    if (melee_match_begin(s_assets, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    s32 chr = melee_match_add_char(s_assets, melee_kind_from_name("fox"));
    if (chr < 0 || melee_match_set_stage(s_assets, "last", err, sizeof err)) {
        printf("FAIL: match setup\n");
        return 1;
    }
    melee_match_end(s_assets);
    s_fox = (CharId)chr;

    tie(&kGrab, 0, 0, 1);
    tie(&kLedge, 0, 0, 1);
    tie(&kHit, 0, 0, 2);
    tie(&kPush, 0, 0, 1);

    printf("throw\n");
    s32 hs[2][2];   // [mode][thrower]
    for (u8 mode = 0; mode < 2; mode++)
        for (s32 th = 0; th < 2; th++) {
            s_thrower = th;
            hs[mode][th] = run(&kThrow, mode, 5, mode == SM_TIEBREAK_RANDOM);
        }
    printf("  hitstun: faithful P1 throws %d, P2 throws %d; random P1 throws %d, P2 throws %d\n", hs[0][0], hs[0][1],
           hs[1][0], hs[1][1]);
    expect("the throws connect", hs[0][0] > 0 && hs[0][1] > 0 && hs[1][0] > 0 && hs[1][1] > 0, 1);
    expect("faithful: a lower port's throw gives a frame less hitstun", hs[0][1] - hs[0][0], 1);
    expect("random: the same from either port (the higher port's)", hs[1][0] == hs[1][1] && hs[1][0] == hs[0][1], 1);

    session_rule();

    printf(s_fail ? "FAIL (%d)\n" : "OK\n", s_fail);
    return s_fail ? 1 : 0;
}
