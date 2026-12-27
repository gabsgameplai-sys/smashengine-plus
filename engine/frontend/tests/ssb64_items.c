// frontend_ssb64_items — SSB64's weapons (SM_KIND_ARTICLE entities) through the frontend session:
// the item slots of FSESSION_ENTITY_CAP, KO credit through a weapon's owner, and rollback.
//
//   frontend_ssb64_items [--rom smash_64.z64]
//
// Each scenario starts a Fox-vs-Fox match with fsession_start_loading on Hyrule Castle (the
// flat upper floor: P1 spawns at x=-2400, P2 at x=-1110) and plays a reactive script:
//   reflect: P2 holds his reflector (down B); P1 fires his blaster into it; the bolt turns round, is
//            P2's now (1.8x + 0.99: 11%), and hits P1. Then P2 fires at P1, and P1 runs off the
//            stage's left end: the KO is P2's (fp->damage_player, the lasers' owner), not a
//            self-destruct.
//   lasers:  P1 faces off the stage and fires as fast as the blaster's refire window allows: the most
//            bolts one Fox has in flight.
// Checks, per scenario: the weapons spawned, never "no entity slot" (the entity cap holds them),
// the events (a reflect; hits by weapons credited to the owner's port), the stats; a restore of
// tick t-K and a resim gives identical session bytes, sim checksums and draw lists at every tick;
// negative control: a flipped input bit (P2's B) diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "ssb64_stage.h"
#include "ssb64_weapon.h"

#define K 7
#define MAX_TICKS 1400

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
    // The control flips P2's B: a held reflector's B let go is latched (is_release), and a B from
    // standing fires a bolt, so either way the match must diverge.
    if (t == flip) in[1].buttons ^= PAD_B;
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

// --- scripts: pads for match tick u (entity i is port i) ---------------------------------------------

static void script_reflect(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    // P2 reflects and holds it; P1 fires once into it (both face each other from the spawn).
    if (u == 30) in[1].sy = -127, in[1].buttons = PAD_B;
    if (u > 30 && u < 110) in[1].buttons = PAD_B;
    if (u == 40) in[0].buttons = PAD_B;
    // Then P2 fires at P1, a press every 4 frames (the blaster fires again in its window).
    if (u >= 170 && u < 330 && u % 4 == 0) in[1].buttons = PAD_B;
    // P1 runs off the stage's left end (the stage slopes down there, then drops), once.
    (void)dx_to(w, 0, 1);
    if (u >= 340 && !s->st.stats.falls[0]) in[0].sx = -127;
}

static void script_lasers(const FSession *s, s32 u, PadFrame *in)
{
    (void)s;
    // P1 turns away from P2, off the stage, and fires in every window.
    if (u >= 20 && u < 23) in[0].sx = -40;
    if (u >= 40 && u < 300 && u % 4 == 0) in[0].buttons = PAD_B;
}

typedef void (*ScriptFn)(const FSession *s, s32 u, PadFrame *in);

typedef struct Outcome {
    s32 max_by[SESSION_MAX_PLAYERS];
    s8 last_hit_150[SESSION_MAX_PLAYERS];
    s32 ticks, max_items, reflects, item_hits, item_hits_by[SESSION_MAX_PLAYERS];
    bool resim_ok, control_ok;
    s32 resims;
    MatchStats stats;
} Outcome;

static MatchDesc make_desc(s32 n)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage_game = MGAME_SSB64;
    d.stage = -1;
    for (s32 i = 0; i < s_content.nstages; i++)
        if (s_content.stages[i].game == MGAME_SSB64 && s_content.stages[i].gkind == SSB64_GR_HYRULE) d.stage = (s16)i;
    for (s32 p = 0; p < n; p++) {
        s32 r = session_roster_find(&s_content, MGAME_SSB64, 1);   // nFTKindFox
        d.slot[p].active = r >= 0;
        d.slot[p].game = MGAME_SSB64;
        d.slot[p].fighter = (s16)(r >= 0 ? s_content.roster[r].fighter : -1);
        d.slot[p].kind = 1;
    }
    return d;
}

static Outcome run(const char *name, s32 ticks, ScriptFn script)
{
    Outcome o;
    memset(&o, 0, sizeof o);
    o.resim_ok = true;
    FSessionAssets fa = { get_assets, &s_cache };
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_init(&s_tmp, &s_content, fa, 99);
    MatchDesc d = make_desc(2);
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
            if (na > o.max_items) o.max_items = na;
            s32 by[SESSION_MAX_PLAYERS] = { 0 };
            for (s32 i = 0; i < w->nentities; i++) {
                s32 p = w->entities[i].kind == SM_KIND_ARTICLE ? fsession_attacker_port(w, i) : -1;
                if (p >= 0 && ++by[p] > o.max_by[p]) o.max_by[p] = by[p];
            }
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                o.reflects += ev->kind == SM_HEV_REFLECT;
                if (ev->kind == SM_HEV_HIT && ev->game[SSB64_EV_ITEM]) {
                    o.item_hits++;
                    s32 port = ev->owner >= 0 ? w->entities[ev->owner].fighter.port : -1;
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
        // The negative control, once weapons are in flight: a flipped bit in the window must diverge.
        if (!control_done && s_run.st.phase == SESSION_MATCH && articles(w) > 0 && match_t >= 0 && u0 > match_t) {
            control_done = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, u0);
            o.control_ok = fsession_checksum(&s_tmp) != fsession_checksum(&s_run) && sim_checksum(&s_tmp.sim) != sim_checksum(&s_run.sim);
        }
    }
    o.stats = s_run.st.stats;
    printf("%s: %d ticks, most weapons at once %d (P1 %d, P2 %d), %d reflects, %d weapon hits (by P1 %d, P2 %d), "
           "kos %u/%u falls %u/%u sds %u/%u; %d resims%s\n",
           name, (int)o.ticks, (int)o.max_items, (int)o.max_by[0], (int)o.max_by[1], (int)o.reflects, (int)o.item_hits,
           (int)o.item_hits_by[0], (int)o.item_hits_by[1], o.stats.kos[0], o.stats.kos[1], o.stats.falls[0], o.stats.falls[1],
           o.stats.sds[0], o.stats.sds[1], (int)o.resims, o.resim_ok ? " identical" : " DIFFER");
    return o;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_SSB64);
    if (!(games & (1u << MGAME_SSB64))) {
        printf("SKIP: no SSB64 ROM\n");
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

    Outcome r = run("reflect", 1000, script_reflect);
    if (!r.reflects) printf("FAIL: reflect: P2's reflector never turned P1's bolt\n"), fails++;
    if (!r.item_hits_by[1]) printf("FAIL: reflect: no weapon hit credited to P2 (the reflected bolt or his own)\n"), fails++;
    // Before P2 fires: the only hit P1 took is his own bolt, reflected, which is P2's now.
    if (r.last_hit_150[0] != 1) printf("FAIL: reflect: the reflected bolt's hit is not P2's (last hit P%d)\n", r.last_hit_150[0] + 1), fails++;
    if (r.stats.falls[0] != 1 || r.stats.kos[1] != 1 || r.stats.sds[0] != 0)
        printf("FAIL: reflect: P1's fall is not P2's KO (kos %u/%u, sds %u)\n", r.stats.kos[0], r.stats.kos[1], r.stats.sds[0]), fails++;

    Outcome la = run("lasers", 340, script_lasers);
    if (la.max_by[0] < 2) printf("FAIL: lasers: P1's bolts never overlapped (%d)\n", (int)la.max_by[0]), fails++;

    const Outcome *all[] = { &r, &la };
    for (int i = 0; i < 2; i++) {
        if (!all[i]->resim_ok) fails++;
        if (!all[i]->control_ok) printf("FAIL: negative control: a flipped input did not change the session\n"), fails++;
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
