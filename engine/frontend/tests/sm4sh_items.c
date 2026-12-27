// frontend_sm4sh_items — Smash 4's weapons (Fox's blaster bullets, SM_KIND_ARTICLE entities run by the
// MSC interpreter) through the frontend session: spawning, reflection by his reflector (down B), credit
// through a weapon's owner, and rollback.
//
//   frontend_sm4sh_items [--sm4sh-wua WUA]
//
// Each scenario starts a Fox-vs-Fox match with fsession_start_loading on Final Destination and plays a
// reactive script, recorded as it goes:
//   reflect: once both stand, P1 fires one laser; P2 crouches and holds his reflector. The shot turns
//            round, is P2's now, and hits P1. Then P1 runs off the stage: the KO is P2's (the reflected
//            shot's owner took the last hit), not a self-destruct.
//   lasers:  P1 mashes his blaster at P2: several shots in flight at once, each hit credited to P1.
// Checks, per scenario: the weapons spawned (never "no entity slot"), the events (a reflect; damage from
// weapons credited to the owner's port), the stats; a restore of tick t-K and a resim gives identical
// session bytes, sim checksums and draw lists at every tick; negative control: a flipped input bit
// diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"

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
    if (t == flip) in[1].buttons ^= PAD_X;   // (P2: P1 is firing then, and X doesn't cancel his blaster)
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

static bool standing(const World *w, s32 i) { return i < w->nentities && sm4sh_cext(&w->entities[i])->status == S4ST_WAIT; }

// --- scripts: pads for match tick u (entity i is port i) ----------------------------------------------

static s32 s_fire_u = -1;   // the script's own progress (it runs on the plain run only; run() resets it)

static void script_reflect(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    // Once both stand: P1 fires one laser, P2 crouches and holds down B from two frames later.
    if (s_fire_u < 0 && u >= 60 && standing(w, 0) && standing(w, 1)) s_fire_u = u, in[0].buttons = PAD_B;
    if (s_fire_u < 0) return;
    s32 d = u - s_fire_u;
    if (d >= 1 && d < 3) in[1].sy = -127;
    if (d >= 3 && d < 50) in[1].sy = d < 5 ? -127 : 0, in[1].buttons = PAD_B;
    // Then P1 runs off the stage, away from P2, until he has fallen once.
    if (d >= 90 && !s->st.stats.falls[0]) in[0].sx = w->entities[0].posture.pos.x < w->entities[1].posture.pos.x ? -127 : 127;
}

static void script_lasers(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    (void)w;
    // P1 mashes his blaster (a press every other frame): a new shot about every 8 frames while he holds on.
    if (u >= 40 && u < 240 && (u & 1) == 0) in[0].buttons = PAD_B;
}

typedef void (*ScriptFn)(const FSession *s, s32 u, PadFrame *in);

typedef struct Outcome {
    s32 ticks, max_items, reflects, item_hits, item_hits_by[SESSION_MAX_PLAYERS], resims;
    s8 last_hit_p1_after_reflect;   // MatchStats.last_hit[0] the tick after P1 took the reflected shot
    f32 p1_percent;                 // P1's percent then
    bool no_slot_warned, resim_ok, control_ok;
    MatchStats stats;
} Outcome;

static MatchDesc make_desc(void)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 4242;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_SM4SH, 0);
    d.stage_game = MGAME_SM4SH;
    s32 kind = sm4sh_kind_by_name(sm4sh_kinds_for(SM4SH_NKINDS_V117), "fox");
    for (s32 p = 0; p < 2; p++) {
        s32 r = session_roster_find(&s_content, MGAME_SM4SH, kind);
        d.slot[p].active = r >= 0;
        d.slot[p].game = MGAME_SM4SH;
        d.slot[p].fighter = (s16)(r >= 0 ? s_content.roster[r].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    return d;
}

static Outcome run(const char *name, s32 ticks, ScriptFn script)
{
    Outcome o;
    memset(&o, 0, sizeof o);
    o.resim_ok = true;
    o.last_hit_p1_after_reflect = -2;
    s_fire_u = -1;
    FSessionAssets fa = { get_assets, &s_cache };
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_init(&s_tmp, &s_content, fa, 99);
    MatchDesc d = make_desc();
    fsession_start_loading(&s_run, &d);
    fsession_start_loading(&s_tmp, &d);
    size_t sz = fsession_state_size();
    s32 match_t = -1, bad = 0, reflected_t = -1;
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
            s32 na = articles(w);
            if (na > o.max_items) o.max_items = na;
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                if (ev->kind == SM_HEV_REFLECT) o.reflects++, reflected_t = t;
                if (ev->kind == SM_HEV_DAMAGE && ev->game[S4_EV_ITEM] > 0) {
                    o.item_hits++;
                    s32 port = fsession_credit_port(w, ev);
                    if (port >= 0 && port < SESSION_MAX_PLAYERS) o.item_hits_by[port]++;
                    if (reflected_t >= 0 && ev->victim == 0 && o.last_hit_p1_after_reflect == -2) o.last_hit_p1_after_reflect = -3;
                }
            }
            // the tick after the reflected shot's hit, the session's credit for P1's next fall
            if (o.last_hit_p1_after_reflect == -3 && w->hitlog.n == 0) {
                o.last_hit_p1_after_reflect = s_run.st.stats.last_hit[0];
                o.p1_percent = w->entities[0].fighter.percent;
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
    const Sim *sim = &s_run.sim;
    for (u32 i = 0; i < sim->nwarned; i++) o.no_slot_warned |= sim->warned[i] == (S4_WARN_WEAPON | 0x100u);
    o.stats = s_run.st.stats;
    printf("%s: %d ticks, most weapons at once %d, %d reflects, %d weapon hits (by P1 %d, P2 %d), P1 %.3f%% after the "
           "reflected shot (last hit P%d), kos %u/%u falls %u/%u sds %u/%u; %d resims%s\n",
           name, (int)o.ticks, (int)o.max_items, (int)o.reflects, (int)o.item_hits, (int)o.item_hits_by[0], (int)o.item_hits_by[1],
           (double)o.p1_percent, o.last_hit_p1_after_reflect + 1, o.stats.kos[0], o.stats.kos[1], o.stats.falls[0], o.stats.falls[1],
           o.stats.sds[0], o.stats.sds[1], (int)o.resims, o.resim_ok ? " identical" : " DIFFER");
    return o;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_SM4SH);
    if (!(games & (1u << MGAME_SM4SH))) {
        printf("SKIP: no Smash 4 archive\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_SM4SH))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n);
    s_b = malloc(n);
    int fails = 0;

    Outcome r = run("reflect", 900, script_reflect);
    if (!r.reflects) printf("FAIL: reflect: P2's reflector never turned P1's shot\n"), fails++;
    if (!r.item_hits_by[1]) printf("FAIL: reflect: no weapon hit credited to P2 (the reflected shot)\n"), fails++;
    if (r.last_hit_p1_after_reflect != 1) printf("FAIL: reflect: the reflected shot's hit is not P2's (last hit P%d)\n", r.last_hit_p1_after_reflect + 1), fails++;
    // 1.4 x 1.4 x 1.05 (claim sm4sh.reflect.effect)
    if (r.p1_percent < 2.05F || r.p1_percent > 2.07F) printf("FAIL: reflect: P1 took %.4f, not the reflected 2.058\n", (double)r.p1_percent), fails++;
    if (r.stats.falls[0] != 1 || r.stats.kos[1] != 1 || r.stats.sds[0] != 0)
        printf("FAIL: reflect: P1's fall is not P2's KO (kos %u/%u, sds %u)\n", r.stats.kos[0], r.stats.kos[1], r.stats.sds[0]), fails++;

    Outcome la = run("lasers", 520, script_lasers);
    if (la.max_items < 2) printf("FAIL: lasers: P1's mashed shots never overlapped (%d)\n", (int)la.max_items), fails++;
    if (la.item_hits_by[0] < 2 || la.item_hits_by[1]) printf("FAIL: lasers: P1's shots should hit P2, credited to P1 (%d / %d)\n", (int)la.item_hits_by[0], (int)la.item_hits_by[1]), fails++;

    const Outcome *all[] = { &r, &la };
    for (int i = 0; i < 2; i++) {
        if (!all[i]->resim_ok) fails++;
        if (!all[i]->control_ok) printf("FAIL: negative control: a flipped input did not change the session\n"), fails++;
        if (all[i]->no_slot_warned) printf("FAIL: a weapon found no entity slot\n"), fails++;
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
