// xgamesim --stun: when a hit fighter can act again, and with what, in a same-game and a cross-game pair.
//
// One attacker (port 0) does a move against a victim (port 1) standing on Brawl's Final Destination, the victim's percent
// set before the move. From the tick after the first contact the victim presses one action on every other tick (two
// runs, the presses on even and on odd ticks; the earlier answer is kept, so it is exact to the tick): nothing (the
// natural end of the reaction), A (an aerial in the air, a jab on the floor), R (an air dodge in the air, a shield on the
// floor), X (a jump), B (a special), Z, the stick up (a tap jump), the C-stick down. Per run it reports the victim's hitlag,
// its hitstun (the damage event's, or a Brawl victim's LA-Basic 56), the tick it left its reaction (its state class no
// longer damage or tumble) counted from the hit and from the end of its hitlag, and what it went to; a Brawl victim's
// cancel counters (RA-Basic 6 / 7) as its hitlag ends. During either side's hitlag it checks that neither fighter changes
// its state ("ACTED-IN-LAG") or moves ("moved": the victim's smash DI moves it, as the games do).
//
//   xgamesim --stun [--atk GAME:FIGHTER] [--vic GAME:FIGHTER] [--moves jab,utilt,fsmash] [--pct P] [--check]
//
// --check: the regression test (ctest xgame_stun): a Brawl victim hit by every game's Mario must have the same cancels
// as when hit by Brawl's Mario (the IC counters, from the end of its hitlag) and no other action before its hitstun is
// out; an Ultimate victim's tumble keeps its air dodge to damage_fly_escape_frame and its aerial to damage_fly_attack_frame
// (or the reaction's end) whoever hits it; no one changes its state in hitlag, and a match under the mode rules (the rhythm fight's act-out rule, Turbo-always,
// a pack moving the cancels) leaves the next plain match in the process as it was. The exit status is nonzero when a
// check fails; 77 without every game's data.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_game.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "sm_pack.h"
#include "sm_param.h"
#include "sm_split.h"
#include "ult_game.h"
#include "xgamesim_hits.h"

#define STUN_TICKS 240

typedef struct StunMove { const char *name; s16 dist[5]; s8 sx, sy, cx, cy; u16 buttons; s16 len; f32 pct; } StunMove;
static const StunMove kStunMoves[] = {
    { "jab", { 10, 14, 7, 18, 0 }, 0, 0, 0, 0, SM_PAD_A, 2, 0.0F },          // a weak hit: a flinch on the floor
    { "utilt", { 8, 12, 5, 16, 0 }, 0, 70, 0, 0, SM_PAD_A, 3, 0.0F },        // a weak hit that lifts (in the air)
    { "fsmash", { 16, 12, 20, 26, 0 }, 0, 0, 127, 0, 0, 3, 50.0F },          // a strong hit: tumble
};
typedef struct StunAct { const char *name; u16 buttons; s8 sy, cy; } StunAct;
static const StunAct kStunActs[] = { { "none", 0, 0, 0 }, { "A", SM_PAD_A, 0, 0 }, { "R", SM_PAD_R, 0, 0 }, { "X", SM_PAD_X, 0, 0 }, { "B", SM_PAD_B, 0, 0 },
                                     { "Z", SM_PAD_Z, 0, 0 }, { "up", 0, 127, 0 }, { "cdown", 0, 0, -127 } };
enum { NACT = 8 };

typedef struct StunRun {
    bool hit;
    s32 hit_t, lag_v, lag_a, lag_end, act_t, stun;
    bool v_moved_in_lag, v_changed_in_lag, a_changed_in_lag, a_moved_in_lag;
    s32 cancel_aerial, cancel_dodge;   // a Brawl victim's RA-Basic 6 / 7 as its reaction starts; an Ultimate victim's damage_fly_attack_frame / _escape_frame (-1 otherwise)
    char to[40];
} StunRun;

static Sim s_ssim;
static bool s_ic_print = true;
static s32 s_ult_atk = -1, s_ult_esc = -1;   // the last Ultimate victim's damage_fly_attack_frame / _escape_frame (--check)
// The leak check's mode rules (--check): the rhythm fight's act-out hitstun rule from frame 12 committed into World.params
// (rf_brawl.c kActRules), Turbo-always (World.rules.turbo = 4) and a pack that moves the cancel counters (as pm_lite.toml does)
static bool s_mode_rules;
static SmPack s_pack;

static Entity *port_fighter(World *w, s32 port)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == port && w->entities[i].fighter.role == 0) return &w->entities[i];
    return NULL;
}
static u8 klass(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->split && g->split->klass ? g->split->klass(w, e) : SM_SC_OTHER;
}
static s32 lag_left(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->xg && g->xg->hitlag_left ? g->xg->hitlag_left(w, e) : e->fighter.hitlag;
}
static f32 cscale(const World *w, const Entity *e) { return sm_game_scale(world_assets(w), e->game, w->rules.xg_size); }
static const char *sname(const World *w, const Entity *e, char *b, size_t n)
{
    const FuzzAdapter *ad = fuzz_adapter(e->game);
    const char *s = ad && ad->status_name ? ad->status_name(w, e) : NULL;
    if (s) return s;
    snprintf(b, n, "%d", (int)e->sm.id);
    return b;
}

static bool stun_run(MatchAssets *a, s32 achr, s32 vchr, const StunMove *m, f32 dist, f32 pct, const StunAct *act, s32 phase, StunRun *r)
{
    memset(r, 0, sizeof *r);
    r->hit_t = r->lag_end = r->act_t = r->stun = -1;
    r->cancel_aerial = r->cancel_dodge = -1;
    sim_init(&s_ssim, a, 1, SM_MAX_ENTITIES);
    SimSlot slots[2] = { { (CharId)achr, 0 }, { (CharId)vchr, 1 } };
    if (!sim_start_match(&s_ssim, slots, 2)) return false;
    World *w = &s_ssim.world;
    if (s_mode_rules) {
        sm_param_commit(&w->params, SM_P_RULE_ACT_HITSTUN, SM_PARAM_GAME_BRAWL, 12.0F);
        w->rules.turbo = 4;
        sim_set_pack(&s_ssim, &s_pack);
    }
    SmPad pads[2] = { { 0 }, { 0 } };
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_ssim, pads, 2);
    Entity *at = port_fighter(w, 0), *vi = port_fighter(w, 1);
    if (!at || !vi) return false;
    f32 sa = cscale(w, at), sv = cscale(w, vi), fy = at->posture.pos.y * sa;
    if (!sim_place_body(&s_ssim, at, -dist * 0.5F / sa, (fy + 2.0F) / sa, 1)) return false;
    if (!sim_place_body(&s_ssim, vi, dist * 0.5F / sv, (fy + 2.0F) / sv, -1)) return false;
    for (s32 t = 0; t < 20; t++) sim_step_pads(&s_ssim, pads, 2);
    vi = port_fighter(w, 1);
    vi->fighter.percent = pct;
    f32 p0 = pct;
    Vec2 vprev = { 0, 0 }, aprev = { 0, 0 };
    s32 vst = -1, ast = -1;
    for (s32 t = 0; t < STUN_TICKS; t++) {
        SmPad pa = { 0 };
        if (t < m->len) pa.sx = m->sx, pa.sy = m->sy, pa.cx = m->cx, pa.cy = m->cy, pa.buttons = m->buttons;
        SmPad pv = { 0 };
        if (r->hit_t >= 0 && t > r->hit_t && r->act_t < 0 && ((t + phase) & 1) == 0) pv.buttons = act->buttons, pv.sy = act->sy, pv.cy = act->cy;
        pads[0] = pa, pads[1] = pv;
        // the state before this tick (to see what the tick changes in hitlag)
        at = port_fighter(w, 0), vi = port_fighter(w, 1);
        s32 vl0 = lag_left(w, vi), al0 = lag_left(w, at);
        sim_step_pads(&s_ssim, pads, 2);
        at = port_fighter(w, 0), vi = port_fighter(w, 1);
        if (!at || !vi) break;
        Vec2 vp = { vi->posture.pos.x, vi->posture.pos.y }, ap = { at->posture.pos.x, at->posture.pos.y };
        if (r->hit_t < 0 && vi->fighter.percent > p0 + 0.01F) {
            r->hit = true;
            r->hit_t = t;
            r->lag_v = lag_left(w, vi), r->lag_a = lag_left(w, at);
            vst = (s32)vi->sm.id, ast = (s32)at->sm.id;
            vprev = vp, aprev = ap;
            continue;
        }
        if (r->hit_t < 0) continue;
        if (r->lag_end < 0)
            for (u32 k = 0; k < w->hitlog.n; k++) {
                const HitEvent *ev = &w->hitlog.ev[k];
                if (ev->victim == (s8)(vi - w->entities) && ev->kind == SM_HEV_DAMAGE && ev->hitstun >= 0) r->stun = ev->hitstun;
            }
        // in hitlag at the start of the tick and still at its end: nothing changes (the victim's SDI may move it)
        if (vl0 > 1 && lag_left(w, vi) > 0) {
            if ((s32)vi->sm.id != vst) r->v_changed_in_lag = true;
            if (vp.x != vprev.x || vp.y != vprev.y) r->v_moved_in_lag = true;
        }
        if (al0 > 1 && lag_left(w, at) > 0) {
            if ((s32)at->sm.id != ast) r->a_changed_in_lag = true;
            if (ap.x != aprev.x || ap.y != aprev.y) r->a_moved_in_lag = true;
        }
        vst = (s32)vi->sm.id, ast = (s32)at->sm.id;
        vprev = vp, aprev = ap;
        if (r->lag_end < 0 && lag_left(w, vi) <= 0) {
            r->lag_end = t;
            if (vi->game == SM_GAME_BRAWL) {
                const BrawlExt *bx = brawl_cext(vi);
                r->cancel_aerial = bx->ra_int[6], r->cancel_dodge = bx->ra_int[7];
                if (r->stun < 0) r->stun = bx->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME];
            }
            if (vi->game == SM_GAME_ULTIMATE)   // (the tumble's cancel counts, from the first frame out of the stop: claim ult.damage.hitstun-cancel)
                s_ult_atk = r->cancel_aerial = (s32)ult_cp(w, vi, "damage_fly_attack_frame"), s_ult_esc = r->cancel_dodge = (s32)ult_cp(w, vi, "damage_fly_escape_frame");
            if (s_ic_print && vi->game == SM_GAME_BRAWL) {
                s_ic_print = false;
                printf("  (Brawl's IC-Basic 23088 = %d, 23089 = %d for the victim)\n", brawl_ic_basic_i(w, vi, 23088), brawl_ic_basic_i(w, vi, 23089));
            }
        }
        u8 c = klass(w, vi);
        if (r->act_t < 0 && r->lag_end >= 0 && c != SM_SC_DAMAGE && c != SM_SC_DAMAGE_FLY) {
            r->act_t = t;
            char nb[16];
            snprintf(r->to, sizeof r->to, "%s/%s", split_class_name(c), sname(w, vi, nb, sizeof nb));
            if (act->buttons == 0 && act->sy == 0 && act->cy == 0) break;
        }
        if (r->act_t >= 0) break;
    }
    return true;
}

static bool stun_best(MatchAssets *a, s32 achr, s32 vchr, const StunMove *m, f32 dist, f32 pct, const StunAct *act, StunRun *out)
{
    StunRun r0, r1;
    if (!stun_run(a, achr, vchr, m, dist, pct, act, 0, &r0)) return false;
    if (act->buttons == 0 && act->sy == 0 && act->cy == 0) { *out = r0; return true; }
    if (!stun_run(a, achr, vchr, m, dist, pct, act, 1, &r1)) return false;
    *out = (r1.act_t >= 0 && (r0.act_t < 0 || r1.act_t < r0.act_t)) ? r1 : r0;
    out->v_moved_in_lag = r0.v_moved_in_lag || r1.v_moved_in_lag, out->v_changed_in_lag = r0.v_changed_in_lag || r1.v_changed_in_lag;
    out->a_moved_in_lag = r0.a_moved_in_lag || r1.a_moved_in_lag, out->a_changed_in_lag = r0.a_changed_in_lag || r1.a_changed_in_lag;
    return true;
}

static bool list_has(const char *list, const char *name)
{
    if (!list) return true;
    size_t n = strlen(name);
    for (const char *p = list; *p;) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && !strncmp(p, name, n)) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

// One pair over the moves: a table row per move and action. Fills the act ticks from the end of hitlag (for --check).
static int stun_pair(const char *an, const char *vn, const char *moves, f32 pct_over, s32 rel[][NACT], s32 *stun, s32 *lagbad, bool quiet)
{
    s32 ag, ak, vg, vk;
    if (!xgamesim_fighter(an, &ag, &ak) || !xgamesim_fighter(vn, &vg, &vk)) {
        printf("stun: no fighter %s or %s\n", an, vn);
        return 1;
    }
    MatchKey key;
    memset(&key, 0, sizeof key);
    if (!xgamesim_stage("brawl:FINAL", &key.stage_game, &key.stage)) return 1;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) key.kinds[i] = -1;
    key.games[0] = ag, key.kinds[0] = ak, key.nchars = 1;
    if (vg != ag || vk != ak) key.games[1] = vg, key.kinds[1] = vk, key.nchars = 2;
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&key, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("stun: no assets (%s)\n", err);
        return 1;
    }
    s32 achr = asset_char_for(a, ag, ak), vchr = asset_char_for(a, vg, vk);
    for (u32 mi = 0; mi < SM_ARRAY_COUNT(kStunMoves); mi++) {
        const StunMove *m = &kStunMoves[mi];
        for (s32 k = 0; k < NACT; k++) rel[mi][k] = -2;
        stun[mi] = -1;
        if (!list_has(moves, m->name)) continue;
        f32 pct = pct_over >= 0.0F ? pct_over : m->pct, dist = 0.0F;
        StunRun r;
        for (s32 d = 0; d < 5 && m->dist[d]; d++)
            if (stun_run(a, achr, vchr, m, (f32)m->dist[d], pct, &kStunActs[0], 0, &r) && r.hit) {
                dist = (f32)m->dist[d];
                break;
            }
        if (dist == 0.0F) {
            if (!quiet) printf("  %-16s %-16s %-6s no contact\n", an, vn, m->name);
            continue;
        }
        for (s32 k = 0; k < NACT; k++) {
            if (!stun_best(a, achr, vchr, m, dist, pct, &kStunActs[k], &r)) continue;
            rel[mi][k] = r.act_t >= 0 ? r.act_t - r.lag_end : -1;
            stun[mi] = r.stun;
            if (r.v_changed_in_lag || r.a_changed_in_lag) (*lagbad)++;
            if (quiet) continue;
            char cc[24] = "";
            if (r.cancel_aerial >= 0) snprintf(cc, sizeof cc, vg == SM_GAME_ULTIMATE ? " fly atk/esc %d/%d" : " ra6/7 %d/%d", r.cancel_aerial, r.cancel_dodge);
            printf("  %-16s %-16s %-6s %3.0f%% %-4s lag v%-2d a%-2d stun %-3d act %3d (lag+%-3d) %-28s%s%s%s%s%s\n", an, vn, m->name, (double)pct,
                   kStunActs[k].name, r.lag_v, r.lag_a, r.stun, r.act_t >= 0 ? r.act_t - r.hit_t : -1, rel[mi][k], r.to[0] ? r.to : "-", cc,
                   r.v_changed_in_lag ? " V-ACTED-IN-LAG" : "", r.v_moved_in_lag ? " v-moved-in-lag" : "", r.a_changed_in_lag ? " A-ACTED-IN-LAG" : "",
                   r.a_moved_in_lag ? " A-MOVED-IN-LAG" : "");
        }
    }
    match_assets_free(a);
    free(a);
    return 0;
}

int xgamesim_stun_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *atk = NULL, *vic = NULL, *moves = NULL;
    f32 pct = -1.0F;
    bool check = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--atk") && i + 1 < argc) atk = argv[++i];
        else if (!strcmp(argv[i], "--vic") && i + 1 < argc) vic = argv[++i];
        else if (!strcmp(argv[i], "--moves") && i + 1 < argc) moves = argv[++i];
        else if (!strcmp(argv[i], "--pct") && i + 1 < argc) pct = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--check")) check = true;
    }
    u32 every = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) every |= 1u << xgamesim_mgame(g);
    if ((gamedata_open(gp, every) & every) != every) {
        fprintf(stderr, "xgamesim: SKIP (--stun needs every game's data)\n");
        return 77;
    }
    s32 rel[SM_ARRAY_COUNT(kStunMoves)][NACT], base[SM_ARRAY_COUNT(kStunMoves)][NACT], stun[SM_ARRAY_COUNT(kStunMoves)], bstun[SM_ARRAY_COUNT(kStunMoves)];
    s32 lagbad = 0;
    if (!check) {
        stun_pair(atk ? atk : "brawl:mario", vic ? vic : "brawl:mario", moves, pct, rel, stun, &lagbad, false);
        return 0;
    }
    // --check: Brawl's Mario on Brawl's Mario is the reference. Every game's Mario on him must give him the same cancels, counted from
    // the end of his hitlag (the attacker's game decides neither: crossgame.md section 2.3), no action before the end of his hitstun
    // otherwise, and nobody may change its state in hitlag
    static const char *const kAtk[] = { "brawl:mario", "ssb64:mario", "melee:mario", "sm4sh:mario", "ultimate:mario" };
    int bad = 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAtk); i++) {
        stun_pair(kAtk[i], "brawl:mario", NULL, -1.0F, i ? rel : base, i ? stun : bstun, &lagbad, false);
        if (!i) continue;
        for (u32 mi = 0; mi < SM_ARRAY_COUNT(kStunMoves); mi++)
            for (s32 k = 1; k < NACT; k++) {
                if (base[mi][k] < 0 || rel[mi][k] == -2) continue;
                const bool cancel = bstun[mi] > 0 && base[mi][k] < bstun[mi];   // (the reference acts before its hitstun is out: a cancel)
                const bool ok = cancel ? rel[mi][k] == base[mi][k] : rel[mi][k] >= stun[mi];
                if (!ok) {
                    printf("stun: FAIL %s on brawl:mario %s %s: acts %d after hitlag (hitstun %d; Brawl's Mario's hit: %d, hitstun %d)\n", kAtk[i], kStunMoves[mi].name,
                           kStunActs[k].name, rel[mi][k], stun[mi], base[mi][k], bstun[mi]);
                    bad++;
                }
            }
    }
    // An Ultimate victim (claim ult.damage.hitstun-cancel): out of the tumble (the forward smash at 70%) every game's Mario's hit leaves it its own cancels, counted
    // from the end of its stop: no air dodge (R, Z) before damage_fly_escape_frame (the game's first is that frame's end, +1 here: Eden's hits_stun_tumble70_dodge
    // 457 from the stop's last tick 416) and no aerial (A, the C-stick) before damage_fly_attack_frame, each unless the reaction (the jump's tick) ends first;
    // Ultimate's own Mario's hit outlasts the escape frame, so its air dodge must come exactly then
    enum { MI_FSMASH = 2, K_A = 1, K_R = 2, K_X = 3, K_Z = 5, K_CD = 7 };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAtk); i++) {
        s_ult_atk = s_ult_esc = -1;
        stun_pair(kAtk[i], "ultimate:mario", NULL, 70.0F, rel, stun, &lagbad, false);
        if (s_ult_esc < 0 || rel[MI_FSMASH][K_X] < 0) {
            printf("stun: FAIL %s on ultimate:mario fsmash: no tumble measured\n", kAtk[i]);
            bad++;
            continue;
        }
        const s32 end = rel[MI_FSMASH][K_X], atk = s_ult_atk + 1 < end ? s_ult_atk + 1 : end, esc = s_ult_esc + 1 < end ? s_ult_esc + 1 : end;
        if (!strcmp(kAtk[i], "ultimate:mario") && rel[MI_FSMASH][K_R] != s_ult_esc + 1) {
            printf("stun: FAIL ultimate:mario on ultimate:mario fsmash R: air dodges %d after hitlag (the game: %d)\n", rel[MI_FSMASH][K_R], s_ult_esc + 1);
            bad++;
        }
        static const s32 kDodge[] = { K_R, K_Z }, kAir[] = { K_A, K_CD };
        for (u32 j = 0; j < 2; j++) {
            if (rel[MI_FSMASH][kDodge[j]] >= 0 && rel[MI_FSMASH][kDodge[j]] < esc) {
                printf("stun: FAIL %s on ultimate:mario fsmash %s: air dodges %d after hitlag (damage_fly_escape_frame %d)\n", kAtk[i], kStunActs[kDodge[j]].name,
                       rel[MI_FSMASH][kDodge[j]], s_ult_esc);
                bad++;
            }
            if (rel[MI_FSMASH][kAir[j]] >= 0 && rel[MI_FSMASH][kAir[j]] < atk) {
                printf("stun: FAIL %s on ultimate:mario fsmash %s: acts %d after hitlag (damage_fly_attack_frame %d, the reaction's end %d)\n", kAtk[i], kStunActs[kAir[j]].name,
                       rel[MI_FSMASH][kAir[j]], s_ult_atk, end);
                bad++;
            }
        }
    }
    // the leak check: a match under the mode rules (they take: the reaction is left at frame 12, the cancels at the pack's frames), then a plain
    // one in the same process (sim_init: World.params and World.rules zeroed, no pack) gives the reference's answers again
    const char *kPackText = "version = 1\nname = \"stun check\"\n[values]\n\"rule.hitstun.cancel_aerial@brawl\" = 40\n\"rule.hitstun.cancel_airdodge@brawl\" = 30\n";
    char perr[128];
    if (sm_pack_parse(&s_pack, kPackText, strlen(kPackText), perr, sizeof perr) != 0) printf("stun: FAIL the pack: %s\n", perr), bad++;
    s_mode_rules = true;
    printf("  (the mode rules: act-out hitstun 12, Turbo-always, cancels 40 / 30)\n");
    stun_pair("brawl:mario", "brawl:mario", NULL, -1.0F, rel, stun, &lagbad, false);
    s_mode_rules = false;
    bool took = false;
    for (u32 mi = 0; mi < SM_ARRAY_COUNT(kStunMoves); mi++)
        for (s32 k = 1; k < NACT; k++) took |= rel[mi][k] != base[mi][k];
    if (!took) printf("stun: FAIL the mode rules changed nothing (the leak check can't see them)\n"), bad++;
    stun_pair("brawl:mario", "brawl:mario", NULL, -1.0F, rel, stun, &lagbad, true);
    for (u32 mi = 0; mi < SM_ARRAY_COUNT(kStunMoves); mi++)
        for (s32 k = 0; k < NACT; k++)
            if (rel[mi][k] != base[mi][k]) {
                printf("stun: FAIL after a match under the mode rules, brawl:mario %s %s acts %d after hitlag (before: %d)\n", kStunMoves[mi].name, kStunActs[k].name,
                       rel[mi][k], base[mi][k]);
                bad++;
            }
    sm_pack_free(&s_pack);
    if (lagbad) printf("stun: FAIL %d runs where a fighter changed its state in hitlag\n", lagbad), bad++;
    printf("stun: %s\n", bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}
