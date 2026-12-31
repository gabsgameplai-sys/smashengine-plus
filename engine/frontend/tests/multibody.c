// frontend_multibody — players with several bodies through the frontend session (ARCHITECTURE §2.9):
//
//   frontend_multibody [--rom smash_64.z64] [--iso melee.iso] [--brawl-iso ...] [--sm4sh-wua ...] [--ult-arc ...]
//
// 1. Melee, Ice Climbers (P1) against Zelda (P2) on Final Destination: P1 walks at P2 and attacks,
//    P2 transforms (down B) to Sheik and back; then P1 runs off the stage every stock. Checks: Nana
//    is spawned and follows Popo's input six ticks late (her stick is his, delayed); the player's
//    stock is lost on Popo's KO only (four falls, the results), Nana comes back with him; P2's active
//    body is Sheik after the transformation (the other half dormant) with the damage it had as Zelda,
//    and Zelda again after the second one; the HUD's panels are one per player.
// 2. The double-fruit testbed (SESSION_CONTENT_PARTNER, `--partner`) in every game whose data opens:
//    Fox (Mario in SSB64 without Fox) against the same, each with a partner copy; the partners are in
//    play and never hit their own leader.
// Each run restores tick t-K and resimulates every tick: identical session bytes and sim checksums
// (rollback identity), and a flipped input diverges (negative control). SKIPs without game data.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "brawl_game.h"
#include "brawl_status.h"
#include "melee_game.h"
#include "ult_game.h"
#include "sm_player.h"

#define K 7
#define MAX_TICKS 6000

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run, s_tmp;
static u8 *s_ring[K + 1];
static u8 *s_a, *s_b;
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
    asset_cache_tick(&s_cache);   // (an earlier case's assets may go once unused a while: the cache holds 8)
    fsession_step(s, in);
}

static bool slot_for(s32 game, const char *id, MatchSlot *out)
{
    s32 cell = session_cell_find_in(&s_content, id, game), e = session_cell_entry(&s_content, cell, game);
    // a form sits in its base's cell (Squirtle in the Pokemon Trainer's): its own roster entry is the one asked for
    for (s32 r = 0; r < s_content.nroster && s_content.manifest; r++) {
        const SessionFighter *f = &s_content.roster[r];
        if (f->game == game && f->fighter >= 0 && !strcmp(s_content.manifest->f[f->fighter].id, id)) e = r;
    }
    if (e < 0 || !s_content.roster[e].ok) return false;
    memset(out, 0, sizeof *out);
    out->active = 1;
    out->game = (u8)game;
    out->fighter = (s16)s_content.roster[e].fighter;
    out->kind = (s16)s_content.roster[e].kind;
    return true;
}

typedef void (*ScriptFn)(const FSession *s, s32 u, PadFrame *in);
typedef void (*WatchFn)(const FSession *s, s32 u);

// Runs a match from `d` to its results (or max ticks) with rollback checks; returns fails.
static int run(const char *label, const MatchDesc *d, ScriptFn script, WatchFn watch, s32 max_ticks, bool to_results)
{
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_run, &s_content, fa, 777);
    fsession_init(&s_tmp, &s_content, fa, 777);
    fsession_start_loading(&s_run, d);
    fsession_start_loading(&s_tmp, d);
    int fails = 0, bad = 0, compared = 0;
    bool flipped = false;
    s32 t = 0, match_t = -1;
    for (; t < max_ticks; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]);
        memset(s_in[t], 0, sizeof s_in[t]);
        if (s_run.st.phase == SESSION_MATCH) {
            if (match_t < 0) match_t = t;
            script(&s_run, t - match_t, s_in[t]);
        }
        step(&s_run, t, -1);
        if (s_run.st.phase == SESSION_MATCH && watch) watch(&s_run, t - match_t);
        if (to_results && s_run.st.phase == SESSION_RESULTS) break;
        s32 u0 = t + 1 - K;
        if (u0 < 0) continue;
        fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
        for (s32 u = u0; u <= t; u++) step(&s_tmp, u, -1);
        fsession_save(&s_run, s_a);
        fsession_save(&s_tmp, s_b);
        bool same = !memcmp(s_a, s_b, n) && fsession_checksum(&s_run) == fsession_checksum(&s_tmp);
        if (s_run.st.phase == SESSION_MATCH) same = same && sim_checksum(&s_run.sim) == sim_checksum(&s_tmp.sim), compared++;
        if (!same && bad++ < 3) printf("FAIL: %s: resim %d..%d differs\n", label, (int)u0, (int)t);
        if (!flipped && match_t >= 0 && t > match_t + 60) {
            flipped = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, u0 + 1);
            if (sim_checksum(&s_tmp.sim) == sim_checksum(&s_run.sim)) {
                printf("FAIL: %s: negative control: a flipped input did not change the match\n", label);
                fails++;
            }
        }
    }
    if (bad) fails++;
    if (match_t < 0) {
        printf("FAIL: %s: no match\n", label);
        fails++;
    }
    printf("%s: %d ticks, %d resims compared in the match\n", label, (int)t, compared);
    return fails;
}

// --- 1. Ice Climbers against Zelda (Melee) --------------------------------------------------------

static s32 s_follow_ok, s_follow_n, s_nana_seen, s_sheik_t = -1, s_zelda_again_t = -1, s_panels_bad;
static f32 s_pct_before = -1.0F, s_pct_sheik = -1.0F;
static s8 s_stick_hist[64];

static void ic_script(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    const Entity *popo = player_active_c(w, 0), *zelda = player_active_c(w, 1);
    if (!popo || !zelda) return;
    // P2: down B (the transformation) once free after 150, and again once Sheik stands free after 200
    static bool again;
    if (u == 0) again = false;
    if (u >= 185 && u < 230 && zelda->sm.id == MS_WAIT && !(u & 1)) in[1].buttons = PAD_B, in[1].sy = -127;
    if (u > 260 && !again && zelda->sm.id == MS_WAIT && melee_char(w, zelda)->base.kind != melee_kind_from_name("zelda") && !(u & 1)) {
        in[1].buttons = PAD_B, in[1].sy = -127;
        again = true;
        if (getenv("MB_DEBUG")) printf("second down B at %d\n", (int)u);
    }
    if (u < 400) {
        f32 dx = zelda->posture.pos.x - popo->posture.pos.x;
        s8 toward = dx > 0 ? 127 : -127;
        if (dx > 9.0F || dx < -9.0F) in[0].sx = (s8)(u % 50 < 40 ? toward : toward / 2);
        else if (u < 170 && u % 20 < 2) in[0].buttons = PAD_A;
    } else {
        in[0].sx = (s8)(u % 40 < 3 ? 0 : 127);   // dashes off the right side every stock (a walk stops at the edge)
    }
}

static void ic_watch(const FSession *s, s32 u)
{
    const World *w = &s->sim.world;
    const Entity *popo = player_active_c(w, 0), *nana = player_partner((World *)w, 0), *p2 = player_active_c(w, 1);
    if (popo) s_stick_hist[u & 63] = (s8)(melee_cext(popo)->in.lstick[0][0] * 80.0F);
    if (nana && popo && u > 30 && u < 400) {
        s_nana_seen++;
        // Nana's stick is Popo's of six ticks before (the CPU pad's s8 / 127 against the pad's / 80: sign)
        s8 then = s_stick_hist[(u - 6) & 63];
        f32 mine = melee_cext(nana)->in.lstick[0][0];
        if (melee_cext(nana)->follow.synced) {
            s_follow_n++;
            s_follow_ok += (then > 0) == (mine > 0.0F) && (then < 0) == (mine < 0.0F);
        }
    }
    if (getenv("MB_DEBUG") && p2 && u > 200 && u < 420 && melee_cext(p2)->in.pressed)
        printf("u %d p2 %s st %d pressed %x held %x ly %.2f sinceLw %u\n", (int)u, melee_char(w, p2)->base.name, p2->sm.id,
               melee_cext(p2)->in.pressed, melee_cext(p2)->in.held[0], (double)melee_cext(p2)->in.lstick[0][1], melee_cext(p2)->in.since_sp[2]);
    if (p2 && s_sheik_t < 0 && melee_char(w, p2)->base.kind == melee_kind_from_name("zelda")) s_pct_before = p2->fighter.percent;
    if (p2 && s_sheik_t < 0 && melee_char(w, p2)->base.kind == melee_kind_from_name("sheik")) s_sheik_t = u, s_pct_sheik = p2->fighter.percent;
    if (p2 && s_sheik_t >= 0 && s_zelda_again_t < 0 && melee_char(w, p2)->base.kind == melee_kind_from_name("zelda")) s_zelda_again_t = u;
    if (getenv("MB_DEBUG") && u % 100 == 0) {
        printf("u %d:", (int)u);
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT) continue;
            printf(" [p%d.%d k%d %s st%d x%.0f y%.0f %.0f%%]", e->fighter.port, e->fighter.body, e->kind,
                   melee_char(w, e)->base.name, e->sm.id, (double)e->posture.pos.x, (double)e->posture.pos.y, (double)e->fighter.percent);
        }
        printf(" stocks %d/%d\n", w->rules.stocks[0], w->rules.stocks[1]);
    }
    s32 panels = 0;
    for (s32 i = 0; i < w->nentities; i++) panels += fsession_player_entity(w, &w->entities[i]);
    if (panels != 2) s_panels_bad++;
}

static int test_ic_zelda(void)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 99;
    d.stage = (s16)s_content.default_stage[MGAME_MELEE];
    d.stage_game = MGAME_MELEE;
    if (!slot_for(MGAME_MELEE, "ice_climbers", &d.slot[0]) || !slot_for(MGAME_MELEE, "zelda", &d.slot[1])) {
        printf("FAIL: Ice Climbers or Zelda isn't offered in Melee\n");
        return 1;
    }
    int fails = run("melee ice climbers vs zelda", &d, ic_script, ic_watch, MAX_TICKS, true);
    const MatchStats *ms = &s_run.st.stats;
    printf("  nana in play %d ticks, her stick followed popo's six ticks late on %d/%d synced ticks; sheik at %d (%.0f%% -> %.0f%%), "
           "zelda again at %d; falls %u/%u, place %u/%u\n",
           s_nana_seen, s_follow_ok, s_follow_n, (int)s_sheik_t, (double)s_pct_before, (double)s_pct_sheik, (int)s_zelda_again_t,
           ms->falls[0], ms->falls[1], ms->place[0], ms->place[1]);
    if (!s_nana_seen || s_follow_n < 50 || s_follow_ok < s_follow_n * 9 / 10) printf("FAIL: Nana doesn't follow Popo\n"), fails++;
    if (s_sheik_t < 0 || s_zelda_again_t < 0 || s_pct_sheik != s_pct_before) printf("FAIL: the transformations\n"), fails++;
    if (s_run.st.phase != SESSION_RESULTS || ms->falls[0] != FSESSION_STOCKS || ms->place[1] != 0) printf("FAIL: the stocks\n"), fails++;
    if (s_panels_bad) printf("FAIL: %d ticks without one HUD entity per player\n", s_panels_bad), fails++;
    return fails;
}

// --- 2. the partner testbed in every game ---------------------------------------------------------

static s32 s_partner_ticks, s_self_hits;

static void partner_script(const FSession *s, s32 u, PadFrame *in)
{
    (void)s;
    s32 ph = u / 23;
    in[0].sx = (s8)(ph % 4 == 0 ? 127 : ph % 4 == 1 ? -127 : 0);
    if (ph % 5 == 2) in[0].buttons = PAD_X;
    if (ph % 3 == 1 && (u & 1)) in[0].buttons |= PAD_A;
    in[1].sx = (s8)(ph % 4 == 2 ? -127 : ph % 4 == 3 ? 127 : 0);
    if (ph % 7 == 3 && (u & 1)) in[1].buttons = PAD_A;
}

static void partner_watch(const FSession *s, s32 u)
{
    (void)u;
    const World *w = &s->sim.world;
    if (player_partner((World *)w, 0) && player_partner((World *)w, 1)) s_partner_ticks++;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker < 0 || ev->victim < 0 || ev->attacker >= w->nentities || ev->victim >= w->nentities) continue;
        const Entity *a = &w->entities[ev->attacker], *v = &w->entities[ev->victim];
        if (a->kind == SM_KIND_FIGHTER && v->kind == SM_KIND_FIGHTER && a->fighter.port == v->fighter.port) s_self_hits++;
    }
}

static int test_partner(s32 game)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 5;
    d.stage = (s16)s_content.default_stage[game];
    d.stage_game = (u8)game;
    const char *id = slot_for(game, "fox", &d.slot[0]) ? "fox" : "mario";
    if (!slot_for(game, id, &d.slot[0]) || !slot_for(game, id, &d.slot[1])) {
        printf("SKIP: %s: no Fox or Mario\n", session_game_label(game));
        return 0;
    }
    for (int p = 0; p < 2; p++) d.slot[p].flags = MSLOT_PARTNER;
    s_partner_ticks = s_self_hits = 0;
    char label[64];
    snprintf(label, sizeof label, "%s %s with partners", session_game_label(game), id);
    int fails = run(label, &d, partner_script, partner_watch, 900, false);
    printf("  both partners in play %d ticks, %d hits on their own player\n", s_partner_ticks, s_self_hits);
    if (s_partner_ticks < 300) printf("FAIL: %s: the partners aren't in play\n", label), fails++;
    if (s_self_hits) printf("FAIL: %s: a player's bodies hit each other\n", label), fails++;
    return fails;
}

// --- 3. Brawl and Ultimate: the Ice Climbers against a fighter with forms --------------------------
// P1 plays the Ice Climbers (Nana a partner on the generic follow), P2 a fighter whose down B swaps
// forms (Brawl: Zelda <-> Sheik; Ultimate: Pyra <-> Mythra). P1 walks at P2 and attacks, then runs off
// the stage every stock; P2 swaps at 100 and again once free. Checks: Nana in play and playing Popo's
// input six ticks late while synced; the swaps (the other form active, damage carried); four falls for
// P1 (Popo's KOs only) and the results; one HUD entity per player; rollback identity.

static s32 s_kind_a, s_kind_b;   // P2's two forms
static s32 s_g_follow_ok, s_g_follow_n, s_g_partner, s_g_swap1 = -1, s_g_swap2 = -1, s_g_panels_bad;
static f32 s_g_pct_before = -1.0F, s_g_pct_after = -1.0F;
static InputRaw s_lead_hist[64];

static s32 body_kind(const World *w, const Entity *e) { return world_char(w, e->fighter.chr)->kind; }

static void gen_script(const FSession *s, s32 u, PadFrame *in)
{
    const World *w = &s->sim.world;
    const Entity *a = player_active_c(w, 0), *b = player_active_c(w, 1);
    if (!a || !b) return;
    static s32 swaps;
    if (u == 0) swaps = 0;
    // P2: down B at 20 and once free again after the first swap (P1 waits meanwhile)
    if (swaps == 0 && u >= 20 && b->sm.id == 0 && !(u & 1)) in[1].buttons = PAD_B, in[1].sy = -127;
    if (swaps == 0 && s_g_swap1 >= 0) swaps = 1;
    if (swaps == 1 && s_g_swap2 >= 0) swaps = 2;
    if (swaps == 1 && u >= s_g_swap1 + 30 && b->sm.id == 0 && !(u & 1)) in[1].buttons = PAD_B, in[1].sy = -127;
    if (u < 200) return;
    if (u < 420) {
        f32 dx = b->posture.pos.x - a->posture.pos.x;
        s8 toward = dx > 0 ? 127 : -127;
        if (dx > 14.0F || dx < -14.0F) in[0].sx = (s8)(u % 50 < 40 ? toward : toward / 2);
        else if (u < 300 && u % 20 < 2) in[0].buttons = PAD_A;
    } else {
        in[0].sx = (s8)(u % 40 < 3 ? 0 : 127);   // runs off the right side every stock
    }
}

static void gen_watch(const FSession *s, s32 u)
{
    const World *w = &s->sim.world;
    const Entity *a = player_active_c(w, 0), *p = player_partner((World *)w, 0), *b = player_active_c(w, 1);
    if (a) s_lead_hist[u & 63] = a->input.raw;
    if (a && p && u > 10) {
        s_g_partner++;
        const PlayerBodies *pb = &w->players[0];
        // (Brawl's Nana is her own CPU: she copies his pad only in her copy mode, and auto_safe adds to it off the stage: brawl_ai_nana.c)
        bool cpu_copy = p->game != SM_GAME_BRAWL || (brawl_cext(p)->nai_mode == 121 && brawl_cext(p)->la_float[30] == 0.0F);
        if (cpu_copy && (pb->synced & (1u << p->fighter.body))) {
            const InputRaw *then = &s_lead_hist[(u - (p->game == SM_GAME_BRAWL ? 5 : SM_FOLLOW_DELAY)) & 63];   // (Brawl's Nana plays his pad five ticks late: GameModule.follow_delay)
            s_g_follow_n++;
            InputRaw th = *then;
            if (p->game == SM_GAME_BRAWL) {   // (the AI's stick is within 1.0, aiInput::child_update's last clamp: 80 of a stick pushed to 127)
                if (th.stick_x > 80) th.stick_x = 80;
                if (th.stick_x < -80) th.stick_x = -80;
                if (th.stick_y > 80) th.stick_y = 80;
                if (th.stick_y < -80) th.stick_y = -80;
            }
            s_g_follow_ok += !memcmp(&th, &p->input.raw, sizeof th) || !memcmp(then, &p->input.raw, sizeof *then);
        }
    }
    if (b) {
        s32 k = body_kind(w, b);
        if (s_g_swap1 < 0 && k == s_kind_a) s_g_pct_before = b->fighter.percent;
        if (s_g_swap1 < 0 && k == s_kind_b) s_g_swap1 = u, s_g_pct_after = b->fighter.percent;
        if (s_g_swap1 >= 0 && s_g_swap2 < 0 && k == s_kind_a) s_g_swap2 = u;
    }
    if (getenv("MB_DEBUG") && u % 50 == 0) {
        printf("u %d:", (int)u);
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT) continue;
            printf(" [p%d.%d k%d %s st%d x%.0f y%.0f %.0f%%]", e->fighter.port, e->fighter.body, e->kind,
                   world_char(w, e->fighter.chr)->name, e->sm.id, (double)e->posture.pos.x, (double)e->posture.pos.y, (double)e->fighter.percent);
        }
        printf(" stocks %d/%d synced %x\n", w->rules.stocks[0], w->rules.stocks[1], w->players[0].synced);
    }
    s32 panels = 0;
    for (s32 i = 0; i < w->nentities; i++) panels += fsession_player_entity(w, &w->entities[i]);
    if (panels != 2) s_g_panels_bad++;
}

static int test_ic_forms(s32 game, const char *ic, const char *form_a, const char *kind_a, const char *kind_b,
                         s32 (*kind_of)(const char *))
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 42;
    d.stage = (s16)s_content.default_stage[game];
    d.stage_game = (u8)game;
    if (!slot_for(game, ic, &d.slot[0]) || !slot_for(game, form_a, &d.slot[1])) {
        printf("FAIL: %s: %s or %s isn't offered\n", session_game_label(game), ic, form_a);
        return 1;
    }
    s_kind_a = kind_of(kind_a), s_kind_b = kind_of(kind_b);
    s_g_follow_ok = s_g_follow_n = s_g_partner = s_g_panels_bad = 0;
    memset(s_lead_hist, 0, sizeof s_lead_hist);
    s_g_swap1 = s_g_swap2 = -1;
    s_g_pct_before = s_g_pct_after = -1.0F;
    char label[96];
    snprintf(label, sizeof label, "%s ice climbers vs %s", session_game_label(game), form_a);
    int fails = run(label, &d, gen_script, gen_watch, MAX_TICKS, true);
    const MatchStats *ms = &s_run.st.stats;
    printf("  nana in play %d ticks, played popo's input late on %d/%d synced ticks; %s at %d (%.0f%% -> %.0f%%), "
           "%s again at %d; falls %u/%u, place %u/%u\n",
           s_g_partner, s_g_follow_ok, s_g_follow_n, kind_b, (int)s_g_swap1, (double)s_g_pct_before, (double)s_g_pct_after, kind_a,
           (int)s_g_swap2, ms->falls[0], ms->falls[1], ms->place[0], ms->place[1]);
    // (a tick she comes back on can show the input she had when she left: 99%)
    if (s_g_partner < 200 || s_g_follow_n < 50 || s_g_follow_ok < s_g_follow_n * 99 / 100) printf("FAIL: %s: Nana doesn't follow Popo\n", label), fails++;
    if (s_g_swap1 < 0 || s_g_swap2 < 0 || s_g_pct_after != s_g_pct_before) printf("FAIL: %s: the swaps\n", label), fails++;
    if (s_run.st.phase != SESSION_RESULTS || ms->falls[0] != FSESSION_STOCKS || ms->place[1] != 0) printf("FAIL: %s: the stocks\n", label), fails++;
    if (s_g_panels_bad) printf("FAIL: %s: %d ticks without one HUD entity per player\n", label, s_g_panels_bad), fails++;
    return fails;
}

// --- 4. direct checks (no rollback): partner KO rules, the swap's carry, Pokemon Change -----------

static void direct_step(const PadFrame *in)
{
    MatchKey k;
    if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
    asset_cache_tick(&s_cache);
    fsession_step(&s_run, in);
}

// A match from `d` stepped to its first match tick.
static bool direct_start(const MatchDesc *d)
{
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&s_run, &s_content, fa, 777);
    fsession_start_loading(&s_run, d);
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    for (s32 t = 0; t < 200 && s_run.st.phase != SESSION_MATCH; t++) direct_step(in);
    return s_run.st.phase == SESSION_MATCH;
}

static void neutral_steps(s32 n)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    for (s32 i = 0; i < n; i++) direct_step(in);
}

// Puts a body below the blast zone, airborne (the test's stand-in for a KO).
static void fling(World *w, Entity *e)
{
    const Stage *st = world_stage(w);
    if (e->game == SM_GAME_BRAWL) brawl_set_situation(w, e, SM_AIR);
    if (e->game == SM_GAME_ULTIMATE || e->game == SM_GAME_SM4SH) e->situation = SM_AIR;
    e->situation = SM_AIR;
    e->coll.floor_line = -1;
    e->posture.pos.y = e->posture.pos_prev.y = st->blast.bottom - 50.0F;
}

// The partner's KO costs no stock and it comes back with its leader's next; the leader's KO takes it along.
static int test_partner_ko(s32 game, const char *ic)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 7;
    d.stage = (s16)s_content.default_stage[game];
    d.stage_game = (u8)game;
    if (!slot_for(game, ic, &d.slot[0]) || !slot_for(game, "mario", &d.slot[1])) return printf("FAIL: %s: no %s or Mario\n", session_game_label(game), ic), 1;
    if (!direct_start(&d)) return printf("FAIL: %s: no match\n", session_game_label(game)), 1;
    World *w = &s_run.sim.world;
    const Stage *st = world_stage(w);
    neutral_steps(60);
    Entity *popo = player_active(w, 0), *nana = player_partner(w, 0);
    if (!popo || !nana) return printf("FAIL: %s: no Nana\n", session_game_label(game)), 1;
    s32 stocks = w->rules.stocks[0], bk = w->rules.body_kos[0];
    fling(w, nana);   // Nana falls through the bottom
    for (s32 i = 0; i < 3; i++) {
        neutral_steps(1);
        if (getenv("MB_DEBUG"))
            printf("    nana k%d st%d y %.1f (bottom %.1f)\n", nana->kind, nana->sm.id, (double)nana->posture.pos.y, (double)st->blast.bottom);
    }
    int fails = 0;
    bool nana_out = !player_partner(w, 0);
    printf("  %s: nana KO'd: stocks %d -> %d, body KOs %d -> %d, nana %s\n", session_game_label(game), stocks, w->rules.stocks[0], bk,
           w->rules.body_kos[0], nana_out ? "out of play" : "in play");
    if (w->rules.stocks[0] != stocks || w->rules.body_kos[0] != bk + 1 || !nana_out) printf("FAIL: %s: Nana's KO\n", session_game_label(game)), fails++;
    neutral_steps(300);
    if (player_partner(w, 0)) printf("FAIL: %s: Nana came back before Popo's next stock\n", session_game_label(game)), fails++;
    popo = player_active(w, 0);
    fling(w, popo);
    s32 t;
    for (t = 0; t < 900; t++) {
        neutral_steps(1);
        popo = player_active(w, 0);
        nana = player_partner(w, 0);
        if (popo && nana && popo->situation == SM_GROUND && nana->situation == SM_GROUND) break;
    }
    f32 gap = popo && nana ? popo->posture.pos.x - nana->posture.pos.x : 999.0F;
    printf("  %s: popo KO'd: stocks %d, both back on the ground after %d ticks %.1f apart\n", session_game_label(game), w->rules.stocks[0],
           (int)t, (double)gap);
    if (w->rules.stocks[0] != stocks - 1 || t >= 900) printf("FAIL: %s: Popo's KO and the revival\n", session_game_label(game)), fails++;
    // Popo KO'd with Nana in play: she goes down with him, no stock of hers
    bk = w->rules.body_kos[0];
    fling(w, popo);
    neutral_steps(3);
    if (player_partner(w, 0) && player_partner(w, 0)->kind == SM_KIND_FIGHTER) {
        const GameModule *g = entity_game(w, player_partner(w, 0));
        if (!(g->reviving && g->reviving(w, player_partner(w, 0)))) printf("FAIL: %s: Nana stayed in play after Popo's KO\n", session_game_label(game)), fails++;
    }
    if (w->rules.stocks[0] != stocks - 2) printf("FAIL: %s: the second stock\n", session_game_label(game)), fails++;
    return fails;
}

// Down B through a player's forms in order (Pokemon Change): each swap keeps the damage and the place.
static int test_swaps(s32 game, const char *first, const char *const *kinds, s32 nkinds, s32 (*kind_of)(const char *))
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 3;
    d.stage = (s16)s_content.default_stage[game];
    d.stage_game = (u8)game;
    if (!slot_for(game, first, &d.slot[0]) || !slot_for(game, "mario", &d.slot[1])) return printf("FAIL: %s: no %s or Mario\n", session_game_label(game), first), 1;
    if (!direct_start(&d)) return printf("FAIL: %s: no match\n", session_game_label(game)), 1;
    World *w = &s_run.sim.world;
    neutral_steps(40);
    int fails = 0;
    s32 at = 0;
    printf("  %s %s:", session_game_label(game), first);
    for (s32 sw = 1; sw <= nkinds; sw++) {
        Entity *e = player_active(w, 0);
        e->fighter.percent = 13.0F * (f32)sw;
        f32 pct = e->fighter.percent, x0 = e->posture.pos.x;
        s32 want = kind_of(kinds[sw % nkinds]);
        PadFrame in[SESSION_MAX_PLAYERS];
        s32 t;
        for (t = 0; t < 400; t++) {
            memset(in, 0, sizeof in);
            e = player_active(w, 0);
            if (e->sm.id == 0 && !(t & 1) && body_kind(w, e) != want) in[0].buttons = PAD_B, in[0].sy = -127;
            direct_step(in);
            e = player_active(w, 0);
            if (body_kind(w, e) == want && e->sm.id == 0) break;
        }
        e = player_active(w, 0);
        at += t;
        s32 dormant = 0;
        for (s32 i = 0; i < w->players[0].n; i++) dormant += player_body(w, 0, i)->kind == SM_KIND_DORMANT;
        printf(" -> %s after %d ticks (%.0f%%, moved %.1f, %d dormant)", world_char(w, e->fighter.chr)->name, (int)t, (double)e->fighter.percent,
               (double)(e->posture.pos.x - x0), (int)dormant);
        if (body_kind(w, e) != want || e->fighter.percent != pct || dormant != nkinds - 1 || (e->posture.pos.x - x0 > 30.0F || e->posture.pos.x - x0 < -30.0F)) {
            printf("\nFAIL: %s %s: swap %d\n", session_game_label(game), first, (int)sw);
            fails++;
            break;
        }
    }
    printf("\n");
    (void)at;
    return fails;
}

// --- 5. Rosalina & Luma (Smash 4, Ultimate): a companion body -------------------------------------
// P1 Rosalina walks, jabs, smashes and throws Luma (Luma Shot) against Mario, with rollback checks:
// Luma in play, near her while following, its hitboxes out with her attacks, ahead of her on the shot.
// Then direct: Luma's damage past its HP puts it out (no stock), it comes back after its wait; Rosalina's
// KO takes it out and it comes back with her.

static const Entity *companion(const World *w, s32 port)
{
    for (s32 i = 0; i < w->players[port].n; i++) {
        const Entity *b = player_body_c(w, port, i);
        if (b && b->fighter.role == SM_BODY_COMPANION) return b;
    }
    return NULL;
}

static s32 s_l_play, s_l_near, s_l_follow, s_l_hits, s_l_ahead, s_l_self;

static void luma_script(const FSession *s, s32 u, PadFrame *in)
{
    // (Smash 4 reads the GameCube byte through its stick curve, sm4sh_game.c gc_main_stick: 101 and 77 walk as 80 and 60 did when it read
    // b / 80, the speeds this script was set to)
    const Entity *r = player_active_c(&s->sim.world, 0);
    const bool s4 = r && r->game == SM_GAME_SM4SH;
    const s8 walk = s4 ? 101 : 80, slow = s4 ? 77 : 60;
    if (u < 60) in[0].sx = walk;                                 // walk
    else if (u < 120) in[0].sx = (s8)(u < 90 ? -127 : 0);         // dash back, stop
    else if (u < 200) in[0].buttons = (u % 12 < 2) ? PAD_A : 0;   // jabs
    else if (u < 260) in[0].sx = (s8)(u == 230 || u == 231 ? 127 : 0), in[0].buttons = u == 230 ? PAD_A : 0;   // a forward smash
    else if (u < 330) in[0].sx = 0;
    else if (u < 400) in[0].buttons = u < 370 ? PAD_B : 0;        // Luma Shot, charged
    else if (u < 480) in[0].sx = (s8)(u < 440 ? slow : -slow);
    in[1].sx = 0;
}

static void luma_watch(const FSession *s, s32 u)
{
    const World *w = &s->sim.world;
    const Entity *r = player_active_c(w, 0), *l = companion(w, 0);
    if (!r || !l || l->kind != SM_KIND_FIGHTER) return;
    s_l_play++;
    f32 dx = l->posture.pos.x - r->posture.pos.x, dy = l->posture.pos.y - r->posture.pos.y;
    // (after Luma Shot Ultimate's Luma stays where it landed until she calls it back: claim ult.tico.free, sp_rosetta_luma_long; Smash 4's comes back)
    if (u < 120 || (u > 450 && u < 480 && l->game != SM_GAME_ULTIMATE)) s_l_follow++, s_l_near += dx * dx + dy * dy < 30.0F * 30.0F;
    for (u32 i = 0; i < SM_HITBOXES; i++) s_l_hits += (u >= 120 && u < 260) && l->hit.hb[i].state != SM_HB_OFF;
    if (u >= 330 && u < 420 && dx * (f32)r->posture.facing > 20.0F) s_l_ahead++;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker >= 0 && ev->victim >= 0 && ev->attacker < w->nentities && ev->victim < w->nentities &&
            w->entities[ev->attacker].fighter.port == w->entities[ev->victim].fighter.port)
            s_l_self++;
    }
    if (getenv("MB_DEBUG") && u % 10 == 0)
        printf("u %d rosa st%d x%.1f y%.1f f%d | luma st%d x%.1f y%.1f %.0f%% hb%d\n", (int)u, r->sm.id, (double)r->posture.pos.x,
               (double)r->posture.pos.y, r->posture.facing, l->sm.id, (double)l->posture.pos.x, (double)l->posture.pos.y, (double)l->fighter.percent,
               l->hit.hb[0].state);
}

static int test_luma(s32 game)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 11;
    d.stage = (s16)s_content.default_stage[game];
    d.stage_game = (u8)game;
    const char *g = session_game_label(game);
    if (!slot_for(game, "rosalina", &d.slot[0]) || !slot_for(game, "mario", &d.slot[1])) return printf("FAIL: %s: no Rosalina or Mario\n", g), 1;
    s_l_play = s_l_near = s_l_follow = s_l_hits = s_l_ahead = s_l_self = 0;
    char label[64];
    snprintf(label, sizeof label, "%s rosalina and luma", g);
    int fails = run(label, &d, luma_script, luma_watch, 520, false);
    printf("  luma in play %d ticks, near rosalina on %d/%d following ticks, hitboxes out %d box-ticks, ahead on the shot %d ticks, "
           "%d hits on its own player\n", s_l_play, s_l_near, s_l_follow, s_l_hits, s_l_ahead, s_l_self);
    if (s_l_play < 400 || s_l_near < s_l_follow * 9 / 10) printf("FAIL: %s: Luma doesn't follow\n", label), fails++;
    if (!s_l_hits) printf("FAIL: %s: Luma doesn't attack with her\n", label), fails++;
    if (s_l_ahead < 3) printf("FAIL: %s: Luma Shot\n", label), fails++;
    if (s_l_self) printf("FAIL: %s: Luma hit its own player\n", label), fails++;
    // direct: Luma's KO and revival, Rosalina's KO
    if (!direct_start(&d)) return printf("FAIL: %s: no match\n", g), fails + 1;
    World *w = &s_run.sim.world;
    neutral_steps(30);
    Entity *l = (Entity *)companion(w, 0);
    if (!l || l->kind != SM_KIND_FIGHTER) return printf("FAIL: %s: no Luma\n", g), fails + 1;
    s32 stocks = w->rules.stocks[0];
    l->fighter.percent = 200.0F;   // past its HP
    neutral_steps(2);
    bool out = l->kind == SM_KIND_DORMANT;
    s32 t;
    for (t = 0; t < 1200 && l->kind != SM_KIND_FIGHTER; t++) neutral_steps(1);
    printf("  %s: luma KO'd: %s, stocks %d -> %d, back after %d ticks at %.0f%%\n", g, out ? "out" : "still in play", stocks, w->rules.stocks[0],
           (int)t, (double)l->fighter.percent);
    if (!out || w->rules.stocks[0] != stocks || l->kind != SM_KIND_FIGHTER || l->fighter.percent != 0.0F) printf("FAIL: %s: Luma's KO\n", g), fails++;
    fling(w, player_active(w, 0));
    neutral_steps(3);
    bool gone = l->kind != SM_KIND_FIGHTER;
    for (t = 0; t < 900 && l->kind != SM_KIND_FIGHTER; t++) neutral_steps(1);
    printf("  %s: rosalina KO'd: luma %s, back after %d ticks, stocks %d\n", g, gone ? "out with her" : "stayed", (int)t, w->rules.stocks[0]);
    if (!gone || l->kind != SM_KIND_FIGHTER || w->rules.stocks[0] != stocks - 1) printf("FAIL: %s: Rosalina's KO\n", g), fails++;
    return fails;
}

static s32 brawl_kind(const char *n) { return brawl_kind_from_name(n); }
static s32 ult_kind(const char *n) { return ult_kind_from_name(n); }

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    if (!games) {
        printf("SKIP: no game data\n");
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
    // MB_ONLY=<game label>: that game's cases only (a quicker run while working on one)
    const char *only = getenv("MB_ONLY");
#define WANT(g) ((s_content.games & (1u << (g))) && (!only || !strcmp(only, session_game_label(g))))
    if (WANT(MGAME_MELEE)) fails += test_ic_zelda();
    else printf("SKIP: no Melee disc (Ice Climbers, Zelda)\n");
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (WANT(g)) fails += test_partner(g);
    if (WANT(MGAME_BRAWL)) {
        static const char *const kPoke[] = { "pokezenigame", "pokefushigisou", "pokelizardon" };
        static const char *const kZelda[] = { "zelda", "sheik" };
        fails += test_ic_forms(MGAME_BRAWL, "ice_climbers", "zelda", "zelda", "sheik", brawl_kind);
        fails += test_partner_ko(MGAME_BRAWL, "ice_climbers");
        fails += test_swaps(MGAME_BRAWL, "squirtle", kPoke, 3, brawl_kind);
        fails += test_swaps(MGAME_BRAWL, "zelda", kZelda, 2, brawl_kind);
    } else {
        printf("SKIP: no Brawl disc (Ice Climbers, Zelda, Pokemon Trainer)\n");
    }
    if (WANT(MGAME_SM4SH)) fails += test_luma(MGAME_SM4SH);
    else printf("SKIP: no Smash 4 image (Rosalina and Luma)\n");
    if (WANT(MGAME_ULTIMATE)) {
        static const char *const kPoke[] = { "pzenigame", "pfushigisou", "plizardon" };
        static const char *const kPyra[] = { "eflame", "elight" };
        fails += test_ic_forms(MGAME_ULTIMATE, "ice_climbers", "pyra", "eflame", "elight", ult_kind);
        fails += test_partner_ko(MGAME_ULTIMATE, "ice_climbers");
        fails += test_swaps(MGAME_ULTIMATE, "squirtle", kPoke, 3, ult_kind);
        fails += test_swaps(MGAME_ULTIMATE, "pyra", kPyra, 2, ult_kind);
        fails += test_luma(MGAME_ULTIMATE);
    } else {
        printf("SKIP: no Ultimate data.arc (Ice Climbers, Pyra/Mythra, Pokemon Trainer)\n");
    }
    printf(fails ? "FAIL\n" : "ok (state %zu B)\n", n);
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a);
    free(s_b);
    asset_cache_free(&s_cache);
    gamedata_close();
    return fails != 0;
}
