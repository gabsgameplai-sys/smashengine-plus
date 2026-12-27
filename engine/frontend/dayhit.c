// dayhit.c — the day victory screen's conductor (dayhit.h).
#include "dayhit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"
#include "sm_player.h"
#include "sm_split.h"

#define DH_DASH_MAX 56      // the longest approach scanned (ticks of the stick held toward the victim)
#define DH_DASH_STEP 6
#define DH_NOHIT 60         // ticks after the attack's press with no contact before the candidate is dropped
#define DH_KO_MAX 180       // ticks after the contact the victim has to be out in
#define DH_HOLD 3           // ticks an attack's press is held
#define DH_PCT_CAP 999.0F
#define DH_BUDGET 60000u    // ticks of rollouts at most: a plan not found by then is no plan (the quiet scene)

// The fixed high percents (victim's game): enough that a smash from the middle of the stage KOs every fighter the test sweep tried (frontend_dayhit's
// sweep), not so high that the launch is a blur. Tuned on the five games' light, middle and heavy fighters (research/ui/dayvic.md).
f32 dayhit_percent(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return 200.0F;
    case SM_GAME_MELEE: return 200.0F;
    case SM_GAME_BRAWL: return 200.0F;
    case SM_GAME_SM4SH: return 200.0F;
    case SM_GAME_ULTIMATE: return 200.0F;
    default: return 200.0F;
    }
}

const char *dayhit_move_name(s32 m)
{
    static const char *const n[DH_M_COUNT] = { "forward smash", "up smash", "down smash", "side special", "neutral special" };
    return m >= 0 && m < DH_M_COUNT ? n[m] : "?";
}

Sim *dayhit_scratch_new(void) { return calloc(1, sizeof(Sim)); }
void dayhit_scratch_free(Sim *s) { free(s); }

typedef struct DhCand { s32 m, nd, rest, pre, face; } DhCand;
typedef struct DhRoll { s32 hit, ko, stop; f32 kb; } DhRoll;

typedef struct DhCtx {
    bool saw_noko;          // a candidate connected but the victim lived (a higher percent could help)
    Sim *sc;
    void *base, *snap;      // the search's start state (placed, percent set), a scratch snapshot
    s32 win, vic, wi, vi;
    DayHitStats *st;
    u32 ticks_cap;
} DhCtx;

static SmPad cand_pad(const DhCand *c, s32 i)
{
    SmPad p;
    memset(&p, 0, sizeof p);
    s32 j = i - c->pre;
    if (j < 0) return p;
    if (j < c->nd) {
        p.sx = (s8)(127 * c->face);
        return p;
    }
    j -= c->nd + c->rest;
    if (j < 0 || j >= DH_HOLD) return p;
    switch (c->m) {
    case DH_M_FSMASH: p.cx = (s8)(127 * c->face); break;
    case DH_M_USMASH: p.cy = 127; break;
    case DH_M_DSMASH: p.cy = -128; break;
    case DH_M_SPECIAL_SIDE: p.buttons = SM_PAD_B, p.sx = (s8)(127 * c->face); break;
    default: p.buttons = SM_PAD_B; break;
    }
    return p;
}

static bool damaged_by(const World *w, s32 wi, s32 vi, f32 *kb)
{
    for (u32 k = 0; k < w->hitlog.n && k < SM_HIT_EVENTS; k++) {
        const HitEvent *ev = &w->hitlog.ev[k];
        if (ev->kind != SM_HEV_DAMAGE || ev->victim != vi) continue;
        const s32 at = ev->owner >= 0 ? ev->owner : ev->attacker;
        if (at == wi) {
            if (kb) *kb = ev->knockback;
            return true;
        }
    }
    return false;
}

static bool victim_out(const World *w, s32 vic, u16 kos0) { return w->rules.out[vic] || w->rules.kos[vic] != kos0; }

// roll the candidate from the base: the step index of the first contact on the victim, of the victim's KO (-1: none within the limits)
static void roll(DhCtx *x, const DhCand *c, bool want_ko, DhRoll *r)
{
    Sim *sc = x->sc;
    World *w = &sc->world;
    sim_load(sc, x->base);
    x->st->rollouts++;
    const u16 kos0 = w->rules.kos[x->vic];
    r->hit = r->ko = -1;
    r->kb = 0.0F;
    const s32 nohit = c->pre + c->nd + c->rest + DH_HOLD + DH_NOHIT;
    for (s32 i = 0;; i++) {
        SmPad pads[SM_MAX_PORTS];
        memset(pads, 0, sizeof pads);
        pads[x->win] = cand_pad(c, i);
        if (r->ko >= 0 && i == r->ko + 3) w->rules.lap = 1;
        sim_step_pads(sc, pads, SM_MAX_PORTS);
        x->st->ticks++;
        if (r->hit < 0 && damaged_by(w, x->wi, x->vi, &r->kb)) {
            r->hit = i;
            // Smash 4 and Ultimate answer from the launch alone (GameModule.ko_predict, read-only, within the hitstun): a launch that doesn't leave the blast
            // zone is no KO, and flying it out to the limit (the slow interpreters' ticks) is saved
            const Entity *v = &w->entities[x->vi];
            const GameModule *g = want_ko ? entity_game(w, v) : NULL;
            if (g && (g->id == SM_GAME_ULTIMATE || g->id == SM_GAME_SM4SH) && g->ko_predict && g->ko_predict(w, v) < 0) return;
        }
        if (r->ko < 0 && victim_out(w, x->vic, kos0)) r->ko = i;
        r->stop = i;
        if (r->hit < 0 && i >= nohit) return;
        if (r->hit >= 0 && (!want_ko || r->ko >= 0 || i > r->hit + DH_KO_MAX)) return;
        if (r->hit < 0 && !player_active_c(w, x->win)) return;
    }
}

// --- placement -----------------------------------------------------------------------------------------------------------------------

// the placements' gaps (canonical units): 0 the spawn points as they are; the winner's side first, then the other; the close ones stand still and smash
static const f32 kGaps[15] = { 0.0F, 90.0F, 60.0F, 120.0F, 40.0F, 28.0F, 20.0F, 14.0F, 90.0F, 60.0F, 120.0F, 40.0F, 28.0F, 20.0F, 14.0F };
#define DH_PLACES 15
static bool place_quick(s32 k) { return k > 0 && kGaps[k] < 50.0F; }   // (a close placement: no approach to scan)

// the stage's main floor: its longest flat solid segment (canonical units): the middle's x, its y and its length. False: none.
static bool main_floor(const Sim *s, f32 *cx, f32 *cy, f32 *len)
{
    const MatchAssets *as = s->assets;
    if (!as) return false;
    const Stage *o = &as->stage;
    const f32 k = sm_game_scale(as, as->stage_game, s->world.rules.xg_size);
    f32 best = -1.0F;
    for (s32 l = 0; l < stage_nlines_own(o); l++) {
        const StageLine *ln = &o->lines[l];
        if (ln->kind != SM_LINE_FLOOR) continue;
        for (s32 i = 0; i + 1 < ln->nverts; i++) {
            const StageVertex *v = &o->verts[ln->v0 + i], *n = v + 1;
            if ((v->flags & SM_SURF_PASS) || fabsf(n->pos.y - v->pos.y) > 0.1F * fabsf(n->pos.x - v->pos.x)) continue;
            const f32 d = fabsf(n->pos.x - v->pos.x);
            if (d > best) best = d, *cx = (v->pos.x + n->pos.x) * 0.5F * k, *cy = (v->pos.y + n->pos.y) * 0.5F * k, *len = d * k;
        }
    }
    return best > 0.0F;
}

// placement k of the pair: 0 the spawn points as they are (when they stand on one floor, a fighting distance apart), 1..6 on the stage's main floor around
// its middle, a gap apart (the three gaps, the winner on either side)
static bool place_pair(Sim *s, s32 win, s32 vic, s32 k, f32 pct, DayHitPlan *out)
{
    World *w = &s->world;
    Entity *ew = (Entity *)player_active_c(w, win), *ev = (Entity *)player_active_c(w, vic);
    if (!ew || !ev || ew->kind != SM_KIND_FIGHTER || ev->kind != SM_KIND_FIGHTER) return false;
    const f32 kw = sm_game_scale(s->assets, ew->game, w->rules.xg_size), kv = sm_game_scale(s->assets, ev->game, w->rules.xg_size);
    if (!(kw > 0.0F) || !(kv > 0.0F)) return false;
    f32 wx = ew->posture.pos.x, wy = ew->posture.pos.y, vx = ev->posture.pos.x, vy = ev->posture.pos.y;
    s32 side = wx * kw <= vx * kv ? -1 : 1;   // the winner's side of the victim
    if (k == 0) {
        const f32 gap = fabsf(wx * kw - vx * kv);
        if (gap < 30.0F || gap > 160.0F || fabsf(wy * kw - vy * kv) > 4.0F) return false;
    } else {
        f32 cx, cy, len;
        if (!main_floor(s, &cx, &cy, &len)) return false;
        f32 gap = kGaps[k];
        if (gap > 0.8F * len) gap = 0.8F * len;
        if (k >= 8) side = -side;
        wx = (cx + (f32)side * gap * 0.5F) / kw, wy = (cy + 1.0F) / kw;
        vx = (cx - (f32)side * gap * 0.5F) / kv, vy = (cy + 1.0F) / kv;
    }
    const s32 fw = side < 0 ? 1 : -1;
    if (!sim_place_fighter(s, win, wx, wy, fw) || !sim_place_fighter(s, vic, vx, vy, -fw)) return false;
    ev = (Entity *)player_active_c(w, vic);
    if (ev) ev->fighter.percent = pct;
    w->rules.lap = 0;
    if (out) out->x[0] = wx, out->y[0] = wy, out->x[1] = vx, out->y[1] = vy, out->face[0] = (s8)fw, out->face[1] = (s8)-fw;
    return true;
}

// --- the search ----------------------------------------------------------------------------------------------------------------------

static void add_key(DayHitPlan *p, u32 t, SmPad pad)
{
    if (p->nkeys >= DH_KEYS) return;
    p->key[p->nkeys].pad = pad;
    p->key[p->nkeys].t = (u16)t;
    p->nkeys++;
}

static void keys_for(DayHitPlan *p, const DhCand *c)
{
    p->nkeys = 0;
    SmPad z;
    memset(&z, 0, sizeof z);
    const s32 press = c->pre + c->nd + c->rest;
    if (c->nd > 0) add_key(p, (u32)c->pre, cand_pad(c, c->pre));
    if (c->rest > 0) add_key(p, (u32)(c->pre + c->nd), z);
    add_key(p, (u32)press, cand_pad(c, press));
    add_key(p, (u32)(press + DH_HOLD), z);
}

// the final script's confirmation, then the taunt: after the contact, the winner's first free ticks to press the D-pad up on
static void taunt_search(DhCtx *x, const DhCand *c, DayHitPlan *p)
{
    Sim *sc = x->sc;
    World *w = &sc->world;
    sim_load(sc, x->base);
    const u16 kos0 = w->rules.kos[x->vic];
    s32 ko = -1;
    s32 i = 0;
    for (; i <= p->hit; i++) {   // (up to and through the contact's step)
        SmPad pads[SM_MAX_PORTS];
        memset(pads, 0, sizeof pads);
        pads[x->win] = cand_pad(c, i);
        if (ko >= 0 && i == ko + 3) w->rules.lap = 1;
        sim_step_pads(sc, pads, SM_MAX_PORTS);
        if (ko < 0 && victim_out(w, x->vic, kos0)) ko = i;
    }
    const s32 limit = p->hit + 260;
    for (; i < limit; i += 4) {
        sim_save(sc, x->snap);
        const s32 save_i = i;
        bool taunted = false;
        s32 tfree = -1;
        for (s32 k = 0; k < 8 && !taunted; k++) {   // (the press held 4 ticks; the class read for 4 more)
            SmPad pads[SM_MAX_PORTS];
            memset(pads, 0, sizeof pads);
            if (k < 4) pads[x->win].buttons = SM_PAD_DU;
            if (ko >= 0 && save_i + k == ko + 3) w->rules.lap = 1;
            sim_step_pads(sc, pads, SM_MAX_PORTS);
            const Entity *e = player_active_c(w, x->win);
            if (e && e->kind == SM_KIND_FIGHTER && split_class(w, e) == SM_SC_TAUNT) taunted = true;
            if (ko < 0 && victim_out(w, x->vic, kos0)) ko = save_i + k;
        }
        if (taunted) {
            s32 n = save_i + 8;
            for (s32 k = 0; k < 400; k++, n++) {   // (until the taunt is over)
                SmPad pads[SM_MAX_PORTS];
                memset(pads, 0, sizeof pads);
                sim_step_pads(sc, pads, SM_MAX_PORTS);
                const Entity *e = player_active_c(w, x->win);
                if (!e || e->kind != SM_KIND_FIGHTER || split_class(w, e) != SM_SC_TAUNT) {
                    tfree = n + 1;
                    break;
                }
            }
            if (tfree >= 0) {
                SmPad up, z;
                memset(&up, 0, sizeof up);
                memset(&z, 0, sizeof z);
                up.buttons = SM_PAD_DU;
                add_key(p, (u32)save_i, up);
                add_key(p, (u32)save_i + 4u, z);
                p->taunt = 1, p->taunt_at = (u16)save_i, p->free_at = (u16)tfree;
                return;
            }
        }
        sim_load(sc, x->snap);   // (not a taunt here: four neutral ticks on)
        for (s32 k = 0; k < 4; k++) {
            SmPad pads[SM_MAX_PORTS];
            memset(pads, 0, sizeof pads);
            if (ko >= 0 && save_i + k == ko + 3) w->rules.lap = 1;
            sim_step_pads(sc, pads, SM_MAX_PORTS);
            if (ko < 0 && victim_out(w, x->vic, kos0)) ko = save_i + k;
        }
    }
}

// the plan on the placed base: a candidate whose contact lands by `T` and that KOs; pct set in the base
static bool find(DhCtx *x, s32 T, bool taunt, bool quick, DayHitPlan *p)
{
    const Entity *ew = player_active_c(&x->sc->world, x->win);
    const s32 face = ew && ew->posture.facing < 0 ? -1 : 1;
    static const s32 kRests[1] = { 0 };
    for (s32 ri = 0; ri < 1; ri++)
        for (s32 m = 0; m < DH_M_COUNT; m++) {
            const s32 rest = kRests[ri];
            s32 good[DH_DASH_MAX / DH_DASH_STEP + 1], hits[DH_DASH_MAX / DH_DASH_STEP + 1], ngood = 0;
            f32 kbs[DH_DASH_MAX / DH_DASH_STEP + 1];
            for (s32 nd = 0; nd <= (quick ? 0 : DH_DASH_MAX); nd += DH_DASH_STEP) {   // (which approaches connect at all: each rollout ends at the contact)
                if (rest > 0 && nd == 0) continue;
                const DhCand c = { m, nd, rest, 0, face };
                DhRoll r;
                roll(x, &c, false, &r);
                if (r.hit >= 0 && r.hit <= T) good[ngood] = nd, hits[ngood] = r.hit, kbs[ngood] = r.kb, ngood++;
                else if (ngood) break;   // (the window of approaches that connect is closed)
            }
            // (the approaches that connect, the hardest hits first: a launch's strength depends on where the hitbox meets the body, and a tipper or a late
            // hit is the one that doesn't KO; ties by the middle of the window, the press neither at its first reach nor at its last)
            s32 order[DH_DASH_MAX / DH_DASH_STEP + 1];
            for (s32 i = 0; i < ngood; i++) order[i] = i;
            for (s32 i = 1; i < ngood; i++)
                for (s32 j = i; j > 0; j--) {
                    const s32 a = order[j - 1], b = order[j];
                    const f32 da = fabsf((f32)(a - ngood / 2)), db = fabsf((f32)(b - ngood / 2));
                    if (kbs[b] > kbs[a] + 0.5F || (fabsf(kbs[b] - kbs[a]) <= 0.5F && db < da)) order[j - 1] = b, order[j] = a;
                    else break;
                }
            for (s32 attempt = 0; attempt < ngood && attempt < 3; attempt++) {
                const s32 gi = order[attempt];
                DhCand c = { m, good[gi], rest, T - hits[gi], face };
                DhRoll r;
                for (s32 fix = 0; fix < 3; fix++) {   // (the idle prefix may not move the contact by exactly its length)
                    roll(x, &c, false, &r);
                    if (r.hit < 0 || r.hit == T) break;
                    c.pre += T - r.hit;
                    if (c.pre < 0) { c.pre = 0; break; }
                }
                roll(x, &c, true, &r);
                if (r.hit == T && r.ko < 0) x->saw_noko = true;
                if (r.hit != T || r.ko < 0) continue;
                p->ok = 1, p->move = (u8)m, p->hit = (u16)r.hit, p->ko = (u16)r.ko, p->pre = (u16)c.pre, p->dash = (u16)c.nd, p->rest = (u16)c.rest;
                p->lap_on = (u16)(r.ko + 3), p->taunt_at = DH_NO, p->free_at = (u16)(c.pre + c.nd + c.rest + DH_HOLD + 20);
                keys_for(p, &c);
                if (taunt) taunt_search(x, &c, p);
                return true;
            }
        }
    return false;
}

bool dayhit_plan(Sim *live, Sim *scratch, s32 win, s32 vic, const DayHitCfg *cfg, DayHitPlan *out, DayHitStats *stats)
{
    DayHitStats local;
    if (!stats) stats = &local;
    memset(stats, 0, sizeof *stats);
    memset(out, 0, sizeof *out);
    out->taunt_at = out->ko = DH_NO;
    out->win = (u8)win, out->vic = (u8)vic;
    if (!live || !scratch || win < 0 || vic < 0 || win >= SM_MAX_PORTS || vic >= SM_MAX_PORTS || win == vic) return false;
    const Entity *ve = player_active_c(&live->world, vic);
    if (!ve || ve->kind != SM_KIND_FIGHTER) return false;
    const size_t n = sim_state_size(live);
    void *live_base = malloc(n);
    DhCtx x = { false, scratch, malloc(n), malloc(n), win, vic, 0, 0, stats, 0 };
    if (!live_base || !x.base || !x.snap) {
        free(live_base), free(x.base), free(x.snap);
        return false;
    }
    sim_save(live, live_base);
    if (scratch->magic != SIM_MAGIC || scratch->assets != live->assets) {
        memset(scratch, 0, sizeof *scratch);
        sim_init(scratch, live->assets, 1, live->entity_cap);
    }
    sim_copy_context(scratch, live);
    scratch->events = (SimEventSink){ NULL, NULL };
    const f32 pct0 = cfg && cfg->pct > 0.0F ? cfg->pct : dayhit_percent(ve->game);
    const s32 T = cfg ? (s32)cfg->hit_tick : 150;
    bool ok = false;
    // (the table's percent through every placement first; only when no placement KOs is the cap tried: a weak move that connects must not raise it)
    const f32 ladder[2] = { pct0, DH_PCT_CAP };
    for (s32 li = 0; li < 2 && !ok; li++) {
        if (li > 0 && ladder[li] <= ladder[0]) break;
        for (s32 k = 0; k < DH_PLACES && !ok && stats->ticks < DH_BUDGET; k++) {
            sim_load(scratch, live_base);
            DayHitPlan p;
            memset(&p, 0, sizeof p);
            p.taunt_at = p.ko = DH_NO;
            p.win = (u8)win, p.vic = (u8)vic;
            if (!place_pair(scratch, win, vic, k, ladder[li], &p)) continue;
            x.wi = entity_index(&scratch->world, player_active_c(&scratch->world, win));
            x.vi = entity_index(&scratch->world, player_active_c(&scratch->world, vic));
            sim_save(scratch, x.base);
            if (!find(&x, T, cfg ? cfg->taunt : false, place_quick(k), &p)) continue;
            p.pct = ladder[li], p.escalated = (u8)(li > 0), p.place = (u8)k;
            *out = p;
            ok = true;
        }
    }
    if (ok) {   // the live World placed as the rollouts began
        const bool put = place_pair(live, win, vic, out->place, out->pct, NULL);
        ok = put;
    }
    if (!ok) {
        sim_load(live, live_base);
        out->ok = 0;
    }
    free(live_base), free(x.base), free(x.snap);
    return ok;
}

SmPad dayhit_pad(const DayHitPlan *p, u32 t, bool *live)
{
    SmPad pad;
    memset(&pad, 0, sizeof pad);
    if (!p || !p->ok || t >= p->free_at) {
        if (live) *live = true;
        return pad;
    }
    if (live) *live = false;
    for (s32 i = 0; i < p->nkeys; i++)
        if (p->key[i].t <= t) pad = p->key[i].pad;
    return pad;
}
