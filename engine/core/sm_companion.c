// sm_companion.c — see sm_companion.h.
#include "sm_companion.h"

#include "sm_env.h"
#include "sm_sim.h"

f32 sm_approach(f32 v, f32 want, f32 acc)
{
    if (v < want) return v + acc > want ? want : v + acc;
    return v - acc < want ? want : v - acc;
}

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

void sm_companion_follow(const Entity *lead, const Entity *e, f32 vel[2], const SmFollowParams *p)
{
    f32 tx = lead->posture.pos.x + p->front * (f32)lead->posture.facing, ty = lead->posture.pos.y;
    f32 dx = tx - e->posture.pos.x, dy = ty - e->posture.pos.y;
    f32 lim = p->limit, acc = p->accel;
    if (dx > p->catch_range || dx < -p->catch_range) lim *= p->catch_mul, acc *= p->catch_mul;
    f32 want = clampf(dx * 0.3F, -lim, lim), v = vel[0];
    vel[0] = (v > 0.0F && want >= 0.0F && want < v) || (v < 0.0F && want <= 0.0F && want > v) ? want : sm_approach(v, want, acc);
    if (lead->situation == SM_GROUND && e->situation == SM_GROUND && dy > -1.0F && dy < 1.0F) vel[1] = dy;
    else vel[1] = sm_approach(vel[1], clampf(dy * 0.3F, -3.0F, 3.0F), 0.4F);
}

void sm_companion_launched(f32 vel[2], const SmLaunchParams *p)
{
    vel[0] = sm_approach(vel[0], 0.0F, p->brake);
    if (vel[1] > -p->max_fall) vel[1] = vel[1] - p->gravity < -p->max_fall ? -p->max_fall : vel[1] - p->gravity;
}

s32 sm_companion_floor(World *w, Entity *e, f32 vel[2])
{
    if (!world_stage(w)) return -1;
    f32 d;
    Vec2 p = { e->posture.pos.x, e->posture.pos.y + 2.0F };
    s32 line = env_floor_below(w, p, &d);
    // (the distance is the floor's height less the probe's: at most 0 below it)
    if (line >= 0 && vel[1] <= 0.0F && e->posture.pos.y - (p.y + d) <= 0.5F) {
        e->posture.pos.y = p.y + d;
        vel[1] = 0.0F;
        e->coll.floor_line = line;
        return SM_GROUND;
    }
    if (e->situation == SM_GROUND) {
        e->coll.floor_line = -1;
        return SM_AIR;
    }
    return -1;
}
