// nightmiss.c — see nightmiss.h.
#include "nightmiss.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "nightrec.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "sm_xhit.h"
#include "ui/vtrans.h"

#define NM_CANDS 768         // attack instances kept while scanning (the worst go when it fills)
#define NM_BUDGET_NS 3000000ull        // a frame's share of the scan (on the results screen: it is visible)
#define NM_BUDGET_COVER_NS 16000000ull // ...under the transition (the screen is covered: it must be done before the results open)
#define NM_BISECT 7

static NmConfig s_cfg;
static bool s_cfg_init;

void nightmiss_defaults(NmConfig *c)
{
    memset(c, 0, sizeof *c);
    c->count = 3, c->slowmo = 0.25F, c->gap = 0.6F, c->lead = 70, c->tail = 45;
}

NmConfig *nightmiss_config(void)
{
    if (!s_cfg_init) {
        nightmiss_defaults(&s_cfg), s_cfg_init = true;
        if (getenv("SM_NM_GAP")) s_cfg.gap = (f32)atof(getenv("SM_NM_GAP"));   // dev: the widest gap
    }
    return &s_cfg;
}

// One attack instance's closest approach to one opponent.
typedef struct Cand {
    s8 a, v;              // entity indices (attacker, victim)
    s32 move;             // the hitbox's move and use (the staleness identity: one attack instance)
    u32 instance;
    u32 tick;             // the World tick the closest approach shows (the state after the step)
    f32 gap, rel;         // the closest gap (the victim's units) and over the victim's height
    u8 slot, connected;   // the hitbox slot; the instance landed on the victim some time (it is no miss)
    const char *astate, *vstate;
    u8 shield, bstate, btimed;
    s32 intang, invinc;
    s32 aport, vport;
} Cand;

static struct {
    bool on, done;
    u32 match;
    Sim *sim;
    u32 end;
    s32 nc;
    Cand *c;
    NsWindow win[NS_MAX_SCENES];
    s32 nwin;
    u64 ns;               // scan time so far
    u32 ticks;
} S;

static void reset(void)
{
    free(S.sim), free(S.c);
    memset(&S, 0, sizeof S);
}

static const char *state_name(const World *w, const Entity *e)
{
    const StateDef *d = entity_state(w, e);
    return d && d->name ? d->name : "?";
}

static Cand *find(s8 a, s8 v, s32 move, u32 inst)
{
    for (s32 i = 0; i < S.nc; i++)
        if (S.c[i].a == a && S.c[i].v == v && S.c[i].move == move && S.c[i].instance == inst) return &S.c[i];
    return NULL;
}

// The fighter can't be hit as things stand: shielding, or any intangible / invincible body (timers, states, or this hurtbox's).
static bool protected_now(const Entity *v)
{
    const HitBody *b = &v->hit.body;
    return v->hit.shield.active || v->hit.shield.counter || b->state > SM_HURT_NORMAL || b->timed > SM_HURT_NORMAL || b->intangible > 0 || b->invincible > 0;
}

// Landed contacts first (so the instances that connected are no misses), then each fighter's reachable hitboxes against each opponent.
static void probe(Sim *sim)
{
    World *w = &sim->world;
    const u32 tick = w->tick;
    const HitLog *hl = &w->hitlog;
    for (u32 k = 0; k < hl->n && k < SM_HIT_EVENTS; k++) {
        const HitEvent *ev = &hl->ev[k];
        if (ev->kind != SM_HEV_HIT && ev->kind != SM_HEV_SHIELD && ev->kind != SM_HEV_CLANK) continue;
        if (ev->attacker < 0 || ev->attacker >= w->nentities || ev->hitbox < 0 || ev->hitbox >= SM_HITBOXES) continue;
        const Hitbox *hb = &w->entities[ev->attacker].hit.hb[ev->hitbox];
        for (s32 i = 0; i < S.nc; i++)
            if (S.c[i].a == ev->attacker && S.c[i].move == hb->move && S.c[i].instance == hb->instance && (ev->kind == SM_HEV_CLANK || S.c[i].v == ev->victim))
                S.c[i].connected = 1;
    }
    for (s32 pa = 0; pa < SESSION_MAX_PLAYERS; pa++) {
        const Entity *A = player_active_c(w, pa);
        if (!A || A->kind != SM_KIND_FIGHTER) continue;
        const GameModule *ga = entity_game(w, A);
        if (!ga || !ga->xg || !ga->xg->out) continue;
        bool any = false;
        for (s32 i = 0; i < SM_HITBOXES; i++) any |= A->hit.hb[i].state >= SM_HB_FIRST && !(A->hit.hb[i].flags & SM_HBF_GRAB);
        if (!any) continue;
        for (s32 pv = 0; pv < SESSION_MAX_PLAYERS; pv++) {
            if (pv == pa) continue;
            Entity *V = (Entity *)player_active_c(w, pv);
            if (!V || V->kind != SM_KIND_FIGHTER || player_same(A, V) || protected_now(V)) continue;
            const GameModule *gv = entity_game(w, V);
            if (!gv || !gv->xg || !gv->xg->test_hurt) continue;
            XHit xs[SM_HITBOXES];
            const u32 mask = ga->xg->out(w, A, V, xs);
            if (!mask) continue;
            const f32 ku = xg_unit_ratio(w, A, V);   // (what the boundary's describe adds: the identities, and the target's units)
            for (s32 i = 0; i < SM_HITBOXES; i++) {
                if (!(mask & (1u << i))) continue;
                XHit *h = &xs[i];
                h->game = (u8)A->game, h->attacker = (s8)entity_index(w, A), h->target = (s8)entity_index(w, V), h->hitbox = (s8)i, h->self = -1, h->contact = 0;
                if (ku != 1.0F) {
                    h->pos = (Vec3){ h->pos.x * ku, h->pos.y * ku, h->pos.z * ku };
                    h->pos_prev = (Vec3){ h->pos_prev.x * ku, h->pos_prev.y * ku, h->pos_prev.z * ku };
                    h->radius *= ku;
                }
            }
            f32 size = V->coll.diamond.top - V->coll.diamond.bottom;
            if (!(size > 1.0F)) size = 15.0F;
            const f32 gmax = s_cfg.gap * size;
            for (s32 i = 0; i < SM_HITBOXES; i++) {
                if (!(mask & (1u << i))) continue;
                const XHit *x = &xs[i];
                const f32 dx = x->pos.x - V->posture.pos.x, dy = x->pos.y - V->posture.pos.y;
                if (sqrtf(dx * dx + dy * dy) > gmax + x->radius + 1.6F * size) continue;   // (far: the body's reach is under a height and a half)
                f32 best = 1e30F;
                bool touch = false;
                for (s32 j = 0; j < V->hit.body.nhurt && j < SM_HURTBOXES && !touch; j++) {
                    if (V->hit.hurt[j].state != SM_HURT_NORMAL) continue;
                    XHit h = *x;
                    if (gv->xg->test_hurt(w, V, &h, (u32)j)) {
                        touch = true;
                        break;
                    }
                    h.radius = x->radius + gmax;
                    if (!gv->xg->test_hurt(w, V, &h, (u32)j)) continue;
                    f32 lo = 0.0F, hi = gmax;
                    for (s32 it = 0; it < NM_BISECT; it++) {
                        const f32 mid = 0.5F * (lo + hi);
                        h.radius = x->radius + mid;
                        if (gv->xg->test_hurt(w, V, &h, (u32)j)) hi = mid;
                        else lo = mid;
                    }
                    if (hi < best) best = hi;
                }
                if (touch || best > gmax) continue;   // (touching: it would land, whatever kept it from the log)
                const Hitbox *hb = &A->hit.hb[i];
                const s8 ai = (s8)entity_index(w, A), vi = (s8)entity_index(w, V);
                Cand *c = find(ai, vi, hb->move, hb->instance);
                if (!c) {
                    if (S.nc < NM_CANDS) c = &S.c[S.nc++];
                    else {   // full: replace the worst, if this is better
                        s32 wi = 0;
                        for (s32 q = 1; q < S.nc; q++)
                            if (S.c[q].connected || (!S.c[wi].connected && S.c[q].gap > S.c[wi].gap)) wi = q;
                        if (!S.c[wi].connected && S.c[wi].gap <= best) continue;
                        c = &S.c[wi];
                    }
                    memset(c, 0, sizeof *c);
                    c->a = ai, c->v = vi, c->move = hb->move, c->instance = hb->instance, c->gap = 1e30F;
                }
                if (best >= c->gap) continue;
                c->gap = best, c->rel = best / size, c->tick = tick, c->slot = (u8)i;
                c->astate = state_name(w, A), c->vstate = state_name(w, V);
                c->shield = V->hit.shield.active, c->bstate = V->hit.body.state, c->btimed = V->hit.body.timed;
                c->intang = V->hit.body.intangible, c->invinc = V->hit.body.invincible;
                c->aport = A->fighter.port, c->vport = V->fighter.port;
            }
        }
    }
}

static int cmp(const void *x, const void *y)
{
    const Cand *a = x, *b = y;
    return a->rel < b->rel ? -1 : a->rel > b->rel ? 1 : 0;
}

// The best moments, spaced apart, as windows in the match's order.
static void choose(u32 t0, u32 decided, u32 log_end)
{
    const s32 want = s_cfg.count < 1 ? 1 : s_cfg.count > NS_MAX_SCENES ? NS_MAX_SCENES : s_cfg.count;
    Cand *ok = S.nc ? malloc((size_t)S.nc * sizeof *ok) : NULL;
    s32 n = 0;
    for (s32 i = 0; ok && i < S.nc; i++)
        if (!S.c[i].connected && S.c[i].rel <= s_cfg.gap) ok[n++] = S.c[i];
    if (!n) {
        free(ok);
        return;
    }
    qsort(ok, (size_t)n, sizeof *ok, cmp);
    const u32 apart = (u32)((s_cfg.lead + s_cfg.tail) * 3 / 4);
    NsWindow w[NS_MAX_SCENES];
    s32 np = 0;
    for (s32 i = 0; i < n && np < want; i++) {
        const Cand *c = &ok[i];
        bool near = false;
        for (s32 q = 0; q < np; q++) near |= (c->tick > w[q].hit ? c->tick - w[q].hit : w[q].hit - c->tick) < apart;
        if (near) continue;
        u32 start = c->tick > (u32)s_cfg.lead ? c->tick - (u32)s_cfg.lead : 0u, end = c->tick + (u32)s_cfg.tail;
        if (start <= t0) start = t0 + 1u;
        if (decided && end > decided + VT_LAP_END - 2u) end = decided + VT_LAP_END - 2u;
        if (end > log_end) end = log_end;
        if (end <= start + 10u || c->tick <= start) continue;
        w[np++] = (NsWindow){ start, c->tick, end, c->tick, (u8)c->aport, (u8)c->vport, false };
        SDL_Log("nightmiss: moment %d: P%d's %s (hitbox %d, move %d) at P%d's %s, tick %u, gap %.2f units = %.0f%% of its height; P%d: shield %d, body %d/%d, "
                "intangible %d, invincible %d",
                (int)np, c->aport + 1, c->astate, (int)c->slot, (int)c->move, c->vport + 1, c->vstate, c->tick, (double)c->gap, (double)(100.0F * c->rel), c->vport + 1,
                (int)c->shield, (int)c->bstate, (int)c->btimed, (int)c->intang, (int)c->invinc);
    }
    free(ok);
    for (s32 x = 1; x < np; x++)   // the match's order
        for (s32 y = x; y > 0 && w[y].hit < w[y - 1].hit; y--) {
            const NsWindow t = w[y];
            w[y] = w[y - 1], w[y - 1] = t;
        }
    memcpy(S.win, w, sizeof w);
    S.nwin = np;
}

s32 nightmiss_scan(const FSession *s, u32 decided, NsWindow *out)
{
    if (!s) return 0;
    nightmiss_config();   // (the defaults, before the probes read them)
    if (S.on && S.match != s->st.match_count) reset();
    if (S.done) {
        memcpy(out, S.win, sizeof S.win);
        return S.nwin;
    }
    const u64 t_in = SDL_GetTicksNS();
    const u32 t0 = nightrec_t0(), len = nightrec_len();
    if (!S.on) {
        S.on = true, S.match = s->st.match_count;
        S.sim = calloc(1, sizeof(Sim));
        S.c = calloc(NM_CANDS, sizeof *S.c);
        S.end = t0 + len;
        if (decided && decided + 2u < S.end) S.end = decided + 2u;
        if (!S.sim || !S.c || !nightrec_sim_at(S.sim, t0)) {
            SDL_Log("nightmiss: the log can't be replayed");
            S.done = true;
            return 0;
        }
    }
    while (S.sim->world.tick < S.end && nightrec_step(S.sim)) {
        probe(S.sim);
        S.ticks++;
        if ((S.ticks & 15u) == 0 && SDL_GetTicksNS() - t_in > (s->st.phase == SESSION_MATCH ? NM_BUDGET_COVER_NS : NM_BUDGET_NS)) return S.ns += SDL_GetTicksNS() - t_in, -1;
    }
    S.ns += SDL_GetTicksNS() - t_in;
    choose(t0, decided, t0 + len);
    S.done = true;
    SDL_Log("nightmiss: match %u: %d moment(s) from %d candidate attack(s); scanned %u ticks in %.1f ms (%.4f ms a tick)", S.match, (int)S.nwin, (int)S.nc,
            S.ticks, (double)S.ns * 1e-6, S.ticks ? (double)S.ns * 1e-6 / (double)S.ticks : 0.0);
    free(S.sim), S.sim = NULL;
    memcpy(out, S.win, sizeof S.win);
    return S.nwin;
}
