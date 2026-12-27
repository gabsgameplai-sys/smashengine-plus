// ssb64_env.c — see ssb64_env.h.
#include "ssb64_env.h"

#include "sm_sim.h"
#include "ssb64_states.h"

// The ledge a fed catch took: the probe logs the catch but not the line, so take the grabbable
// floor end (for this facing) nearest the traced position.
static s32 fed_ledge(const World *w, Vec2 p, s32 facing)
{
    Stage view = world_stage_view(w);
    const Stage *st = &view;
    s32 best = -1;
    f32 bd = 0.0F;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR) continue;
        s32 seg = facing == 1 ? 0 : stage_line_nsegs(st, l) - 1;
        if (!(stage_line_surf(st, l, seg)->flags & (facing == 1 ? SM_SURF_LEDGE_L : SM_SURF_LEDGE_R))) continue;
        Vec2 c;
        if (!(facing == 1 ? env_floor_edge_l(w, l, &c) : env_floor_edge_r(w, l, &c))) continue;
        f32 d = sm_absf(c.x - p.x) + sm_absf(c.y - p.y);
        if (best < 0 || d < bd) { best = l; bd = d; }
    }
    return best;
}

static bool fed(World *w, Entity *e, SSB64CollOracle *o)
{
    if (!oracle(w, e, "collide", o, sizeof *o)) return false;
    e->posture.pos = o->pos;
    e->coll.floor_line = o->floor_line;   // airborne: the floor below, as the game tracks it
    if (o->ground) {
        // The probe doesn't log the floor surface; read it from the line under the traced position.
        Vec2 n = { 0.0F, 1.0F };
        u32 flags = 0;
        env_floor_project(w, o->floor_line, (Vec2){ o->pos.x, o->pos.y }, NULL, &n, &flags);
        e->coll.floor_normal = n;
        e->coll.floor_flags = flags;
    }
    if (o->events & SSB64_COLL_CLIFF) e->coll.cliff_line = fed_ledge(w, (Vec2){ o->pos.x, o->pos.y }, e->posture.facing);
    return true;
}

bool ssb64_env_ground(World *w, Entity *e, EdgePolicy edge)
{
    SSB64CollOracle o;
    if (fed(w, e, &o)) {
        if (o.events & SSB64_COLL_FLOOREDGE) {
            e->coll.mask_stat |= SM_COLL_FLOOREDGE;
            return false;   // SSB64 semantics, as below
        }
        return o.ground != 0;
    }
    // SSB64's check reports a teeter snap as "not on the floor" plus MAP_FLAG_FLOOREDGE
    // (ref: mpcommon.c mpCommonRunFighterAllCollisions); the core reports it as grounded.
    bool on = env_ground(w, e, edge);
    if (e->coll.mask_stat & SM_COLL_FLOOREDGE) {
        // The snap puts the body on the edge point, depth included (ref: mpcommon.c
        // mpCommonCheckSetFighterCliffEdge, `*translate = edge_pos`): a jostled body's z goes to 0.
        e->posture.pos.z = 0.0F;
        return false;
    }
    // a stop at the edge snaps the same way (ref: mpcommon.c mpCommonCheckSetFighterEdge, `*translate = edge_pos`)
    if (on && edge == SM_EDGE_STOP && (e->coll.mask_stat & (SM_COLL_EDGESTOP_L | SM_COLL_EDGESTOP_R)))
        e->posture.pos.z = 0.0F;
    return on;
}

// ref: mpcommon.c mpCommonRunFighterSpecialCollisions: a fighter's landing (unless the pass only
// projects onto floors) or ledge catch runs mpCommonSetFighterLandingParams
static u32 landing_params(World *w, Entity *e, u32 flags, u32 ev)
{
    if (e->kind == SM_KIND_FIGHTER && (((ev & SM_ENV_LANDED) && !(flags & SM_AIR_PROJECT)) || (ev & SM_ENV_CLIFF)))
        ssb64_landing_params(w, e);
    return ev;
}

u32 ssb64_env_air(World *w, Entity *e, u32 flags)
{
    SSB64CollOracle o;
    if (fed(w, e, &o)) {
        u32 ev = 0;
        if (o.events & SSB64_COLL_LANDED) ev |= SM_ENV_LANDED;
        if (o.events & SSB64_COLL_CLIFF) ev |= SM_ENV_CLIFF;
        return landing_params(w, e, flags, ev);
    }
    return landing_params(w, e, flags, env_air(w, e, flags));
}

void ssb64_env_sweep_from(World *w, Entity *e, Vec3 from)
{
    e->posture.pos_prev = from;           // ref: mpCommonCopyCollDataStats
    env_air(w, e, SM_AIR_PROJECT);        // ref: mpCommonRunDefaultCollision
    e->coll.mask_curr = 0;                // ref: mpCommonResetCollDataStats
}
