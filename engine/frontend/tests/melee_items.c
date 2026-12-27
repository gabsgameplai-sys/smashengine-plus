// frontend_melee_items — Melee's projectiles (SM_KIND_ARTICLE entities) through the frontend session:
// the item slots of FSESSION_ENTITY_CAP, KO credit through an item's owner, and rollback.
//
//   frontend_melee_items [--iso melee.iso]
//
// Each scenario starts a match with fsession_start_loading (the select screen is frontend_melee's)
// on Final Destination and plays a reactive script, recorded as it goes:
//   reflect: P1 Falco fires a laser into P2 Fox's held reflector (down B); the shot turns round, is
//            Fox's now, and hits Falco. Then Fox fires lasers at Falco, and Falco walks off the
//            stage: the KO is Fox's (the lasers' owner), not a self-destruct.
//   needles: P1 Sheik charges her needles to full and throws them at P2 Falco.
//   lasers:  P1 Fox faces off the stage and mashes his blaster: the most shots one Fox has in flight.
//   crowd:   Fox mashes his blaster while three Sheiks throw full charges together, everyone facing
//            off the stage: the most items alive at once (per fighter, and together) against the
//            item pool.
// Checks, per scenario: the items spawned (never "no entity slot": the sim's warning key), the
// events (a reflect, damage from items tagged with the owner's port), the stats; the most
// items alive at once (printed: the budget in fsession.h and FRONTEND §2.3); a restore of tick t-K
// and a resim gives identical session bytes, sim checksums and draw lists at every tick; negative
// control: a flipped input bit diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"

#define K 7
#define MAX_TICKS 1200

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run, s_tmp;
static u8 *s_ring[K + 1];
static u8 *s_a, *s_b;
static UiDrawList s_dl;
static PadFrame s_in[MAX_TICKS][SESSION_MAX_PLAYERS];

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static void step(FSession *s, s32 t, s32 flip)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memcpy(in, s_in[t], sizeof in);
    if (t == flip) in[0].buttons ^= PAD_X;
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(s, in);
}

static s32 articles(const World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) n += w->entities[i].kind == SM_KIND_ARTICLE;
    return n;
}

static f32 dx_to(const World *w, s32 from, s32 to) { return w->entities[to].posture.pos.x - w->entities[from].posture.pos.x; }

// --- scripts: pads for match tick u (entity i is port i: the ports are 0..n-1) --------------------

static void script_reflect(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    // Fox shines and holds it; Falco fires once into it.
    if (u == 30) in[1].sy = -127, in[1].buttons = PAD_B;
    if (u > 30 && u < 110) in[1].buttons = PAD_B;
    if (u == 40) in[0].buttons = PAD_B;
    // Falco walks up to Fox; then Fox fires at him, a press every 16 frames.
    f32 dx = dx_to(w, 0, 1);
    if (u >= 130 && u < 330 && (dx > 50.0F || dx < -50.0F)) in[0].sx = dx > 0 ? 64 : -64;
    if (u >= 160 && u < 163) in[1].sx = dx > 0 ? -40 : 40;   // Fox turns to face him (the reflect may have turned him)
    if (u >= 170 && u < 300 && u % 16 == 0) in[1].buttons = PAD_B;
    // Falco walks off the stage, away from Fox, once.
    if (u >= 330 && !s->st.stats.falls[0]) in[0].sx = dx > 0 ? -127 : 127;
}

static void script_needles(const FSession *s, s32 u, PadFrame *in)
{
    (void)s;
    // Sheik holds B to charge (a full charge is six needles) and lets go to throw them.
    if (u >= 30 && u < 130) in[0].buttons = PAD_B;
}

static void script_lasers(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    // Fox turns away from Falco, off the stage, and mashes his blaster: his shots in flight at once.
    if (u >= 20 && u < 23) in[0].sx = dx_to(w, 0, 1) > 0 ? -40 : 40;
    if (u >= 40 && u < 300 && (u & 1) == 0) in[0].buttons = PAD_B;
}

static void script_crowd(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    // Everyone turns to face out, off the stage, so nothing they shoot meets a fighter (shots of one lane still
    // meet each other: melee_itemhit.c): port 0 Fox
    // mashes his blaster, ports 1..3 (Sheik) charge to full together, throw, and do it again.
    for (s32 p = 0; p < 4 && p < w->nentities; p++)
        if (u >= 20 && u < 23) in[p].sx = w->entities[p].posture.pos.x < 0.0F ? -40 : 40;
    if (u >= 40 && u < 320 && (u & 1) == 0) in[0].buttons = PAD_B;
    for (s32 p = 1; p < 4; p++)
        if ((u >= 40 && u < 140) || (u >= 200 && u < 300)) in[p].buttons = PAD_B;
}

typedef void (*ScriptFn)(const FSession *s, s32 u, PadFrame *in);

typedef struct Outcome {
    s32 max_by[SESSION_MAX_PLAYERS];   // most items alive at once per owner port
    s8 last_hit_150[SESSION_MAX_PLAYERS];   // MatchStats.last_hit at match tick 150
    s32 ticks, max_items, item_spawn_ticks, reflects, item_hits, item_hits_by[SESSION_MAX_PLAYERS];
    bool no_slot_warned, resim_ok, control_ok;
    s32 resims;
    MatchStats stats;
    f64 save_us, sum_us;   // mean fsession_save and fsession_checksum cost with the most items alive
} Outcome;

static f64 now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e6 + (f64)ts.tv_nsec * 1e-3;
}

static MatchDesc make_desc(const char *const *names, s32 n)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_MELEE, 0);
    d.stage_game = MGAME_MELEE;
    for (s32 p = 0; p < n; p++) {
        s32 kind = melee_kind_from_name(names[p]);
        s32 r = session_roster_find(&s_content, MGAME_MELEE, kind);
        d.slot[p].active = r >= 0;
        d.slot[p].game = MGAME_MELEE;
        d.slot[p].fighter = (s16)(r >= 0 ? s_content.roster[r].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    return d;
}

static Outcome run(const char *name, const char *const *names, s32 n, s32 ticks, ScriptFn script)
{
    Outcome o;
    memset(&o, 0, sizeof o);
    o.resim_ok = true;
    FSessionAssets fa = { get_assets, &s_cache };
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_init(&s_tmp, &s_content, fa, 99);
    MatchDesc d = make_desc(names, n);
    fsession_start_loading(&s_run, &d);
    fsession_start_loading(&s_tmp, &d);
    size_t sz = fsession_state_size();
    s32 match_t = -1, bad = 0;
    bool control_done = false;
    for (s32 t = 0; t < ticks && t < MAX_TICKS; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]);
        memset(s_in[t], 0, sizeof s_in[t]);
        if (s_run.st.phase == SESSION_MATCH) script(&s_run, (s32)(s_run.st.tick - s_run.st.phase_tick), s_in[t]);
        step(&s_run, t, -1);
        s_dl = s_run.dl;
        const World *w = &s_run.sim.world;
        if (s_run.st.phase == SESSION_MATCH) {
            if (match_t < 0) match_t = t;
            if (s_run.st.tick - s_run.st.phase_tick == 150) memcpy(o.last_hit_150, s_run.st.stats.last_hit, sizeof o.last_hit_150);
            s32 na = articles(w);
            if (na > o.max_items) {
                o.max_items = na;
                // The rollback cost at the fullest World: a save and a checksum, the session's per-tick work.
                f64 t0 = now_us();
                for (int r = 0; r < 50; r++) fsession_save(&s_run, s_a);
                f64 t1 = now_us();
                static volatile u64 sink;
                for (int r = 0; r < 50; r++) sink ^= fsession_checksum(&s_run);
                f64 t2 = now_us();
                o.save_us = (t1 - t0) / 50.0;
                o.sum_us = (t2 - t1) / 50.0;
            }
            o.item_spawn_ticks += na > 0;
            s32 by[SESSION_MAX_PLAYERS] = { 0 };
            for (s32 i = 0; i < w->nentities; i++) {
                s32 p = w->entities[i].kind == SM_KIND_ARTICLE ? fsession_attacker_port(w, i) : -1;
                if (p >= 0 && ++by[p] > o.max_by[p]) o.max_by[p] = by[p];
            }
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                o.reflects += ev->kind == SM_HEV_REFLECT;
                if (ev->kind == SM_HEV_HIT && ev->game[MELEE_EV_ITEM]) {
                    o.item_hits++;
                    s32 port = (s32)(((u32)ev->game[MELEE_EV_ITEM] >> 24) & 0x3F) - 1;
                    if (port >= 0 && port < SESSION_MAX_PLAYERS) o.item_hits_by[port]++;
                }
            }
        }
        o.ticks = t + 1;
        s32 u0 = t + 1 - K;
        if (u0 < 0) continue;
        fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
        for (s32 u = u0; u <= t; u++) step(&s_tmp, u, -1);
        fsession_save(&s_run, s_a);
        fsession_save(&s_tmp, s_b);
        bool same = !memcmp(s_a, s_b, sz) && fsession_checksum(&s_run) == fsession_checksum(&s_tmp) &&
                    !memcmp(&s_tmp.dl, &s_dl, sizeof s_dl);
        if (s_run.st.phase == SESSION_MATCH) same = same && sim_checksum(&s_run.sim) == sim_checksum(&s_tmp.sim);
        o.resims++;
        if (!same) {
            o.resim_ok = false;
            if (bad++ < 3) printf("FAIL: %s: resim %d..%d differs\n", name, (int)u0, (int)t);
        }
        // The negative control, once items are in flight: a flipped bit in the window must diverge.
        if (!control_done && s_run.st.phase == SESSION_MATCH && articles(w) > 0 && match_t >= 0 && u0 > match_t) {
            control_done = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, u0);
            o.control_ok = fsession_checksum(&s_tmp) != fsession_checksum(&s_run) && sim_checksum(&s_tmp.sim) != sim_checksum(&s_run.sim);
        }
    }
    const Sim *sim = &s_run.sim;
    for (u32 i = 0; i < sim->nwarned; i++) o.no_slot_warned |= sim->warned[i] == (MELEE_WARN_FEATURE | 0x500);
    o.stats = s_run.st.stats;
    printf("%s: %d ticks, most items at once %d (per owner P1..P4 %d %d %d %d; %d ticks with items), %d reflects, %d item hits (by P1..P4: %d %d %d %d), "
           "kos %u/%u falls %u/%u sds %u/%u; %d resims%s; save %.1f us, checksum %.1f us at %zu B\n",
           name, (int)o.ticks, (int)o.max_items, (int)o.max_by[0], (int)o.max_by[1], (int)o.max_by[2], (int)o.max_by[3],
           (int)o.item_spawn_ticks, (int)o.reflects, (int)o.item_hits, (int)o.item_hits_by[0],
           (int)o.item_hits_by[1], (int)o.item_hits_by[2], (int)o.item_hits_by[3], o.stats.kos[0], o.stats.kos[1], o.stats.falls[0],
           o.stats.falls[1], o.stats.sds[0], o.stats.sds[1], (int)o.resims, o.resim_ok ? " identical" : " DIFFER", o.save_us,
           o.sum_us, sz);
    return o;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n);
    s_b = malloc(n);
    int fails = 0;

    static const char *const duo_reflect[] = { "falco", "fox" };
    Outcome r = run("reflect", duo_reflect, 2, 700, script_reflect);
    if (!r.reflects) printf("FAIL: reflect: Fox's reflector never turned Falco's shot\n"), fails++;
    if (!r.item_hits_by[1]) printf("FAIL: reflect: no item hit credited to Fox (the reflected shot or his lasers)\n"), fails++;
    // Before Fox fires: the only hit Falco took is his own shot, reflected, which is Fox's now.
    if (r.last_hit_150[0] != 1) printf("FAIL: reflect: the reflected shot's hit is not Fox's (last hit P%d)\n", r.last_hit_150[0] + 1), fails++;
    // The KO: Falco walked off after Fox's shots; the lasers' owner scores it.
    if (r.stats.falls[0] != 1 || r.stats.kos[1] != 1 || r.stats.sds[0] != 0)
        printf("FAIL: reflect: Falco's fall is not Fox's KO (kos %u/%u, sds %u)\n", r.stats.kos[0], r.stats.kos[1], r.stats.sds[0]), fails++;

    static const char *const duo_needles[] = { "sheik", "falco" };
    Outcome nd = run("needles", duo_needles, 2, 260, script_needles);
    if (nd.max_items < 6) printf("FAIL: needles: a full charge should put six needles in flight (%d)\n", (int)nd.max_items), fails++;
    if (!nd.item_hits_by[0]) printf("FAIL: needles: no needle hit Falco\n"), fails++;

    static const char *const duo_lasers[] = { "fox", "falco" };
    Outcome la = run("lasers", duo_lasers, 2, 340, script_lasers);
    if (la.max_by[0] < 2) printf("FAIL: lasers: Fox's mashed shots never overlapped (%d)\n", (int)la.max_by[0]), fails++;

    static const char *const crowd[] = { "fox", "sheik", "sheik", "sheik" };
    Outcome cr = run("crowd", crowd, 4, 460, script_crowd);
    // (items of different owners flying one lane hit each other since the item damage layer, melee_itemhit.c:
    // a Fox laser ends a Sheik needle it overtakes, so the crowd thins out from the dozen it reached before)
    if (cr.max_items < 10) printf("FAIL: crowd: expected ten or more items at once (%d)\n", (int)cr.max_items), fails++;

    const Outcome *all[] = { &r, &nd, &la, &cr };
    for (int i = 0; i < 4; i++) {
        if (!all[i]->resim_ok) fails++;
        if (!all[i]->control_ok) printf("FAIL: negative control: a flipped input did not change the session\n"), fails++;
        if (all[i]->no_slot_warned) printf("FAIL: an item found no entity slot (FSESSION_ITEM_SLOTS)\n"), fails++;
        if (all[i]->max_items > FSESSION_ITEM_SLOTS) fails++;
    }
    printf(fails ? "FAIL\n" : "ok (entity cap %d: %d item slots; state %zu B)\n", FSESSION_ENTITY_CAP, FSESSION_ITEM_SLOTS, n);
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a);
    free(s_b);
    asset_cache_free(&s_cache);
    gamedata_close();
    return fails != 0;
}
