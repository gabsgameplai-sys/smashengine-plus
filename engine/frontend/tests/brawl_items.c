// frontend_brawl_items — Brawl's projectiles (SM_KIND_ARTICLE entities: Fox's blaster bullets) and Fox's
// reflector through the frontend session: the item slots of FSESSION_ENTITY_CAP, hit credit through an
// article's owner, and rollback.
//
//   frontend_brawl_items [--brawl-iso BRAWL_ISO]
//
// Each scenario starts a Fox-vs-Fox match with fsession_start_loading on Final Destination and plays a
// reactive script, recorded as it goes:
//   reflect: P1 walks up to P2, who holds his reflector (down B); P1 fires one laser into it: the shot
//            turns round, is P2's now, and hits P1 (Brawl's reflector: 1.5x damage, half the life left).
//            Then P2 lets go and fires at P1 himself.
//   lasers:  P1 turns away from P2, off the stage, and mashes his blaster: the most bullets one Fox has in
//            flight at once.
// Checks, per scenario: the bullets spawned (never short of an entity slot), the events (a reflect, hits
// from bullets credited to the owner as of the hit, the reflected one to the reflector), the stats; a
// restore of tick t-K and a resim gives identical session bytes, sim checksums and draw lists at every
// tick; negative control: a flipped input bit diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "brawl_article.h"
#include "brawl_game.h"
#include "brawl_hit.h"
#include "fsession.h"
#include "gamedata.h"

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

static s32 bullets(const World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) n += w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == 31;
    return n;
}

static f32 dx_to(const World *w, s32 from, s32 to) { return w->entities[to].posture.pos.x - w->entities[from].posture.pos.x; }

// --- scripts: pads for match tick u (entity i is port i) --------------------------------------------------

static void script_reflect(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    f32 dx = dx_to(w, 0, 1);
    // P1 walks up to P2 (to within a reflected laser's reach: 11 frames at 7 units)
    if (u >= 10 && u < 100 && (dx > 45.0F || dx < -45.0F)) in[0].sx = dx > 0 ? 64 : -64;
    // P2 shines and holds it; P1 fires once into it
    if (u == 110) in[1].sy = -127, in[1].buttons = PAD_B;
    if (u > 110 && u < 200) in[1].buttons = PAD_B;
    if (u == 125) in[0].buttons = PAD_B;
    // then P2 fires back at P1, a press every 30 frames
    if (u >= 260 && u < 400 && u % 30 == 0) in[1].buttons = PAD_B;
}

static void script_lasers(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    if (u >= 20 && u < 23) in[0].sx = dx_to(w, 0, 1) > 0 ? -40 : 40;
    if (u >= 40 && u < 300 && (u & 1) == 0) in[0].buttons = PAD_B;
}

typedef void (*ScriptFn)(const FSession *s, s32 u, PadFrame *in);

typedef struct Outcome {
    s32 max_by[SESSION_MAX_PLAYERS];      // most bullets alive at once per owner port
    s8 last_hit_after_reflect[SESSION_MAX_PLAYERS];   // MatchStats.last_hit on the tick the reflected shot hit
    s32 ticks, max_items, reflects, item_hits, item_hits_by[SESSION_MAX_PLAYERS], reflected_hits;
    bool resim_ok, control_ok;
    s32 resims;
    u32 reflected_id;                     // the article id of the first bullet reflected (+1), 0 none
    MatchStats stats;
} Outcome;

static MatchDesc make_desc(void)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_BRAWL, 0);   // Final Destination
    d.stage_game = MGAME_BRAWL;
    for (s32 p = 0; p < 2; p++) {
        s32 kind = brawl_kind_from_name("fox");
        s32 r = session_roster_find(&s_content, MGAME_BRAWL, kind);
        d.slot[p].active = r >= 0;
        d.slot[p].game = MGAME_BRAWL;
        d.slot[p].fighter = (s16)(r >= 0 ? s_content.roster[r].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    return d;
}

static Outcome run(const char *name, s32 ticks, ScriptFn script)
{
    Outcome o;
    memset(&o, 0, sizeof o);
    memset(o.last_hit_after_reflect, -1, sizeof o.last_hit_after_reflect);
    o.resim_ok = true;
    FSessionAssets fa = { get_assets, &s_cache };
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_init(&s_tmp, &s_content, fa, 99);
    MatchDesc d = make_desc();
    fsession_start_loading(&s_run, &d);
    fsession_start_loading(&s_tmp, &d);
    size_t sz = fsession_state_size();
    s32 match_t = -1, bad = 0, reflected_hit_t = -1;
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
            // the session credits a step's hits as the next one starts (fsession.c track_hits)
            if (reflected_hit_t >= 0 && t == reflected_hit_t + 1)
                memcpy(o.last_hit_after_reflect, s_run.st.stats.last_hit, sizeof o.last_hit_after_reflect);
            s32 na = bullets(w);
            if (na > o.max_items) o.max_items = na;
            s32 by[SESSION_MAX_PLAYERS] = { 0 };
            for (s32 i = 0; i < w->nentities; i++) {
                s32 p = w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == 31 ? fsession_attacker_port(w, i) : -1;
                if (p >= 0 && ++by[p] > o.max_by[p]) o.max_by[p] = by[p];
            }
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                if (ev->kind == SM_HEV_REFLECT) {
                    o.reflects++;
                    if (!o.reflected_id) o.reflected_id = (u32)ev->game[BRAWL_EV_ITEM];
                }
                if (ev->kind == SM_HEV_HIT && ev->game[BRAWL_EV_ITEM]) {
                    o.item_hits++;
                    s32 port = ev->owner >= 0 && ev->owner < w->nentities ? w->entities[ev->owner].fighter.port : -1;
                    if (port >= 0 && port < SESSION_MAX_PLAYERS) o.item_hits_by[port]++;
                    if (o.reflected_id && (u32)ev->game[BRAWL_EV_ITEM] == o.reflected_id) {
                        o.reflected_hits++;
                        reflected_hit_t = t;
                    }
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
        // The negative control, once bullets are in flight: a flipped bit in the window must diverge.
        if (!control_done && s_run.st.phase == SESSION_MATCH && bullets(w) > 0 && match_t >= 0 && u0 > match_t) {
            control_done = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, u0);
            o.control_ok = fsession_checksum(&s_tmp) != fsession_checksum(&s_run) && sim_checksum(&s_tmp.sim) != sim_checksum(&s_run.sim);
        }
    }
    o.stats = s_run.st.stats;
    printf("%s: %d ticks, most bullets at once %d (P1 %d, P2 %d), %d reflects, %d bullet hits (by P1 %d, P2 %d; the "
           "reflected one %d), last hit on P1 after it: P%d; %d resims%s\n",
           name, (int)o.ticks, (int)o.max_items, (int)o.max_by[0], (int)o.max_by[1], (int)o.reflects, (int)o.item_hits,
           (int)o.item_hits_by[0], (int)o.item_hits_by[1], (int)o.reflected_hits, o.last_hit_after_reflect[0] + 1,
           (int)o.resims, o.resim_ok ? " identical" : " DIFFER");
    return o;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_BRAWL);
    if (!(games & (1u << MGAME_BRAWL))) {
        printf("SKIP: no Brawl disc\n");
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

    Outcome r = run("reflect", 700, script_reflect);
    if (!r.reflects) printf("FAIL: reflect: P2's reflector never turned P1's shot\n"), fails++;
    if (!r.reflected_hits) printf("FAIL: reflect: the reflected shot never hit P1\n"), fails++;
    // the reflected shot is P2's now: its hit on P1 scores for P2
    if (r.last_hit_after_reflect[0] != 1)
        printf("FAIL: reflect: the reflected shot's hit is not P2's (last hit P%d)\n", r.last_hit_after_reflect[0] + 1), fails++;
    if (!r.item_hits_by[1]) printf("FAIL: reflect: no bullet hit credited to P2\n"), fails++;

    Outcome la = run("lasers", 340, script_lasers);
    if (la.max_by[0] < 2) printf("FAIL: lasers: P1's mashed shots never overlapped (%d)\n", (int)la.max_by[0]), fails++;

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
