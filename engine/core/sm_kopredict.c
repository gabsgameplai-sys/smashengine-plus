// sm_kopredict.c — see sm_kopredict.h.
#include "sm_kopredict.h"

#include <stdlib.h>
#include <string.h>

#include "sm_env.h"
#include "sm_sim.h"

// One scratch Sim for every call (the sim is single-threaded; the calls do not nest). Allocated on first use, zeroed once; a call
// puts the live prefix of the real World in it, and clears the entity slots the flight used past that prefix on the way out, so
// the scratch holds no history.
static Sim *s_scratch;
static s32 s_why, s_acted;

s32 sim_ko_acted_at(void) { return s_acted; }

SmPad sim_ko_recovery_pad(const World *w, const Entity *victim, s32 k)
{
    (void)w;
    SmPad p = { 0 };
    p.sx = (s8)(victim->posture.pos.x > 0.0F ? -127 : 127);
    p.sy = 60;
    if (k % 8 == 0) p.buttons |= SM_PAD_X;
    if (k % 7 == 3) p.buttons |= SM_PAD_L, p.l = 255;
    if (k % 30 == 20) p.buttons |= SM_PAD_B, p.sy = 127;
    return p;
}

s32 sim_ko_why(void) { return s_why; }

s32 sim_ko_stop(const World *w, const Entity *victim)
{
    const s32 vi = entity_index(w, victim);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind == SM_HEV_DAMAGE && ev->victim == vi) return ev->hitlag > 0 ? ev->hitlag : 0;
    }
    return 0;
}

// mode 0: every pad neutral until the victim can act, then the recovery; 1: DI / SDI toward the stage's centre from the first tick; 2: away from it
// (a launch that grazes the blast line can be saved by DI either way), the recovery's timers a few ticks later.
static s32 flight(const World *w, const Entity *victim, s32 stop, const SimKoRules *r, s32 mode)
{
    const s32 port = victim->fighter.port, vi = entity_index(w, victim);
    if (victim->kind != SM_KIND_FIGHTER || port < 0 || port >= SM_MAX_PORTS || !w->rules.enabled || w->rules.out[port] || !r->stun_left ||
        r->stun_left(w, victim) <= 0)
        return s_why = SIM_KO_NOT_STUNNED, -1;
    if (!s_scratch && !(s_scratch = calloc(1, sizeof *s_scratch))) return -1;
    Sim *s = s_scratch;
    const Sim *src = sim_ofc(w);
    memcpy(s, src, offsetof(Sim, world));   // the step context (assets, pack, input options, the view scratch)
    s->oracle = NULL;                       // no probes, no sink, no phase hook: nothing leaves the scratch
    s->events.emit = NULL;
    s->events.user = NULL;
    s->phase = NULL;
    s->phase_user = NULL;
    memcpy(&s->world, w, offsetof(World, entities) + (size_t)w->nentities * sizeof(Entity));
    World *sw = &s->world;
    const u16 kos0 = sw->rules.kos[port];
    SmPad pads[SM_MAX_PORTS];
    memset(pads, 0, sizeof pads);
    s_acted = -1;
    s32 answer = -1;
    s_why = SIM_KO_TIMEOUT;
    bool seen_air = false;
    s32 maxn = sw->nentities;
    for (s32 t = 1; t <= r->max_ticks; t++) {
        if (mode || s_acted >= 0) {
            const s32 k = s_acted >= 0 ? t - s_acted : t;
            pads[port] = sim_ko_recovery_pad(sw, &sw->entities[vi], mode == 2 ? k + 4 : k);
            if (mode == 2 && s_acted < 0) pads[port].sx = (s8)-pads[port].sx;   // (away from the centre until it can act)
        }
        sim_step_pads(s, pads, SM_MAX_PORTS);
        if (sw->nentities > maxn) maxn = sw->nentities;
        const Entity *v = &sw->entities[vi];
        if (sw->rules.kos[port] != kos0 || sw->rules.out[port]) {   // the stock rules took it (the blast zone, by the game's own check)
            answer = t > stop ? t - stop : 1;
            s_why = SIM_KO_KO;
            break;
        }
        if (v->kind != SM_KIND_FIGHTER) {
            s_why = SIM_KO_GONE;
            break;
        }
        if (s_acted < 0 && r->stun_left(sw, v) <= 0) s_acted = t;   // it can act: a recovery is possible, so give it one
        if (v->situation == SM_AIR) seen_air = true;
        if (seen_air && (v->situation != SM_AIR || (v->coll.mask_curr & (SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)))) {   // the stage
            s_why = SIM_KO_STAGE;
            break;
        }
    }
    if (answer < 0 && s_why == SIM_KO_TIMEOUT && s_acted >= 0) s_why = SIM_KO_ACTED;   // (it acted, and the recovery held)
    if (maxn > w->nentities) memset(&sw->entities[w->nentities], 0, (size_t)(maxn - w->nentities) * sizeof(Entity));
    return answer;
}

// Three flights: with every pad neutral (the sim's own, whose tick is the answer), and with the victim's DI toward and then away from the stage's
// centre from the first tick, each followed by a recovery. A hit that a player's DI can save is no sure KO, so all must KO, and within a few ticks
// of the neutral one: a KO that the DI moves by more than that grazes the blast line.
#define SIM_KO_GRAZE 6   // (measured: 15 or one steered flight add false positives against the CPU matches' victims)
s32 sim_ko_flight(const World *w, const Entity *victim, s32 stop, const SimKoRules *r)
{
    const Stage *st = world_stage(w);
    if (st && victim->kind == SM_KIND_FIGHTER && r->stun_left && r->stun_left(w, victim) < SIM_KO_MIN_STUN) {   // (a cheap rejection first, below)
        const Vec3 p = victim->posture.pos;
        f32 d = p.x - st->blast.left, t = st->blast.right - p.x;
        if (t < d) d = t;
        t = p.y - st->blast.bottom, d = t < d ? t : d;
        t = st->blast.top - p.y, d = t < d ? t : d;
        f32 span = st->blast.right - st->blast.left, h = st->blast.top - st->blast.bottom;
        if (h < span) span = h;
        if (d > 0.25F * span) return s_why = SIM_KO_NOT_STUNNED, -1;
    }
    const s32 neutral = flight(w, victim, stop, r, 0);
    if (neutral < 0) return -1;
    const s32 acted = s_acted, why = s_why;
    s32 answer = neutral;
    for (s32 mode = 1; mode <= 2 && answer >= 0; mode++) {
        const s32 f = flight(w, victim, stop, r, mode);
        if (f < 0 || f > neutral + SIM_KO_GRAZE || f < neutral - SIM_KO_GRAZE) answer = -1;
    }
    s_acted = acted;   // (the diagnostics are the neutral flight's)
    s_why = answer < 0 ? SIM_KO_ACTED : why;
    return answer;
}
