// frontend_ultimate_items — Ultimate's projectiles (SM_KIND_ARTICLE weapons, ult_article.c) through the
// frontend session: Fox's blaster and reflector, credit through the weapon's owner, and rollback.
//
//   frontend_ultimate_items [--ult-arc ARC]
//
// A Fox mirror on Final Destination (fsession_start_loading; the select screen is frontend_ultimate's),
// a reactive script recorded as it goes:
//   P2 Fox puts up his reflector (down special, B held) and P1 Fox shoots into it: the laser turns round,
//   is P2's now, and hits P1 (its hit scores for P2). Then P2 shoots at P1, a press every 12 frames.
// Checks: lasers spawn; a reflect is logged; an item hit credited to P2 and the fighters' last hit
// (MatchStats.last_hit) P2's before P2 fires himself; a restore of tick t-K and a resim gives
// identical session bytes, sim checksums and draw lists at every tick; negative control: a flipped
// input bit diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "ult_game.h"
#include "ult_hit.h"

#define K 7
#define MAX_TICKS 900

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
    if (t == flip) in[0].buttons ^= PAD_B;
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

// Pads for match tick u (entity i is port i).
static void script(const FSession *s, s32 u, PadFrame *in)
{
    (void)s;
    // P2 reflects: down special, B held
    if (u == 30) in[1].sy = -127, in[1].buttons = PAD_B;
    if (u > 30 && u < 110) in[1].buttons = PAD_B;
    // P1 shoots once
    if (u == 40) in[0].buttons = PAD_B;
    // then P2 shoots at P1
    if (u >= 200 && u < 400 && u % 12 == 0) in[1].buttons = PAD_B;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_ULTIMATE);
    if (!(games & (1u << MGAME_ULTIMATE))) {
        printf("SKIP: no Ultimate data.arc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_ULTIMATE))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    asset_cache_init(&s_cache, true);
    size_t sz = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(sz);
    s_a = malloc(sz);
    s_b = malloc(sz);
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&s_run, &s_content, fa, 77);
    fsession_init(&s_tmp, &s_content, fa, 77);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_ULTIMATE, 0);
    d.stage_game = MGAME_ULTIMATE;
    s32 kind = ult_kind_from_name("fox");
    s32 r = session_roster_find(&s_content, MGAME_ULTIMATE, kind);
    for (s32 p = 0; p < 2; p++) {
        d.slot[p].active = r >= 0;
        d.slot[p].game = MGAME_ULTIMATE;
        d.slot[p].fighter = (s16)(r >= 0 ? s_content.roster[r].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    fsession_start_loading(&s_run, &d);
    fsession_start_loading(&s_tmp, &d);

    int fails = 0;
    s32 match_t = -1, max_items = 0, reflects = 0, item_hits_by[SESSION_MAX_PLAYERS] = { 0 }, resims = 0, bad = 0;
    s8 last_hit_before = -1;
    bool control_done = false, control_ok = false, resim_ok = true;
    for (s32 t = 0; t < MAX_TICKS; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]);
        memset(s_in[t], 0, sizeof s_in[t]);
        s32 u = (s32)(s_run.st.tick - s_run.st.phase_tick);
        if (s_run.st.phase == SESSION_MATCH) script(&s_run, u, s_in[t]);
        step(&s_run, t, -1);
        s_dl = s_run.dl;
        const World *w = &s_run.sim.world;
        if (s_run.st.phase == SESSION_MATCH) {
            if (match_t < 0) match_t = t;
            s32 na = articles(w);
            if (na > max_items) max_items = na;
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                reflects += ev->kind == SM_HEV_REFLECT;
                if (ev->kind == SM_HEV_HIT && ev->game[ULT_EV_ITEM] > 0) {
                    s32 port = ev->owner >= 0 && ev->owner < w->nentities ? w->entities[ev->owner].fighter.port : -1;
                    if (port >= 0 && port < SESSION_MAX_PLAYERS) item_hits_by[port]++;
                }
            }
            if (u == 190) last_hit_before = s_run.st.stats.last_hit[0];
        }
        s32 u0 = t + 1 - K;
        if (u0 < 0) continue;
        fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
        for (s32 v = u0; v <= t; v++) step(&s_tmp, v, -1);
        fsession_save(&s_run, s_a);
        fsession_save(&s_tmp, s_b);
        bool same = !memcmp(s_a, s_b, sz) && fsession_checksum(&s_run) == fsession_checksum(&s_tmp) &&
                    !memcmp(&s_tmp.dl, &s_dl, sizeof s_dl);
        if (s_run.st.phase == SESSION_MATCH) same = same && sim_checksum(&s_run.sim) == sim_checksum(&s_tmp.sim);
        resims++;
        if (!same) {
            resim_ok = false;
            if (bad++ < 3) printf("FAIL: resim %d..%d differs\n", (int)u0, (int)t);
        }
        // the negative control, once a laser is in flight: a flipped bit in the window must diverge
        if (!control_done && s_run.st.phase == SESSION_MATCH && articles(w) > 0 && match_t >= 0 && u0 > match_t) {
            control_done = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 v = u0; v <= t; v++) step(&s_tmp, v, u0);
            control_ok = fsession_checksum(&s_tmp) != fsession_checksum(&s_run) && sim_checksum(&s_tmp.sim) != sim_checksum(&s_run.sim);
        }
    }
    printf("ultimate items: most weapons at once %d, %d reflects, item hits by P1 %d P2 %d, P1's last hit before P2 fires: P%d; "
           "%d resims%s\n", (int)max_items, (int)reflects, (int)item_hits_by[0], (int)item_hits_by[1], (int)last_hit_before + 1,
           (int)resims, resim_ok ? " identical" : " DIFFER");
    if (max_items < 1) printf("FAIL: no laser spawned\n"), fails++;
    if (!reflects) printf("FAIL: P2's reflector never turned P1's laser\n"), fails++;
    if (!item_hits_by[1]) printf("FAIL: no laser hit credited to P2\n"), fails++;
    if (last_hit_before != 1) printf("FAIL: the reflected laser's hit is not P2's (last hit P%d)\n", last_hit_before + 1), fails++;
    if (!resim_ok) fails++;
    if (!control_ok) printf("FAIL: negative control: a flipped input did not change the session\n"), fails++;
    printf(fails ? "FAIL\n" : "ok\n");
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a);
    free(s_b);
    asset_cache_free(&s_cache);
    gamedata_close();
    return fails != 0;
}
