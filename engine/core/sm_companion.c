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

// ref: Ultimate's weapon kinetic update for the Luma's follow types (main+0x34e9ba0 case 36 / 37, claim ult.w53a.luma-follow); Smash 4's
// Luma moves by the same law with its own numbers (claim sm4sh.tico.follow-law)
void sm_companion_follow_law(const Entity *lead, const Entity *e, f32 ox, f32 oy, s32 side, const SmFollowLaw *p, f32 *speed, f32 vel[2])
{
    f32 tx = lead->posture.pos_prev.x + ox * (f32)side - e->posture.pos.x;
    f32 ty = lead->posture.pos_prev.y + oy - e->posture.pos.y;
    if (sm_absf(tx) < 0.01F) tx = 0.0F;   // (each axis of the target vector has the same 0.01 dead zone as her speed: the rest 0.005 off the target, sp_rosetta_nrm_dair 340)
    if (sm_absf(ty) < 0.01F) ty = 0.0F;
    f32 a[2];
    a[0] = lead->posture.pos.x - lead->posture.pos_prev.x, a[1] = lead->posture.pos.y - lead->posture.pos_prev.y;   // (her own displacement of this tick, not her recorded speed: sp_rosetta_nrm_dair 381, 455 .. 457)
    if (sm_absf(a[0]) < 0.01F) a[0] = 0.0F;
    if (sm_absf(a[1]) < 0.01F) a[1] = 0.0F;
    f32 len = sm_sqrtf(tx * tx + ty * ty), dist = sm_sqrtf((a[0] + tx) * (a[0] + tx) + (a[1] + ty) * (a[1] + ty));
    f32 vx = 0.0F, vy = 0.0F;
    if (len > 0.0F && (a[0] + tx != 0.0F || a[1] + ty != 0.0F)) {
        f32 df = p->damage_mul;
        f32 prev = *speed > p->min_speed ? *speed : p->min_speed;
        f32 r = dist / p->range < 1.0F ? dist / p->range : 1.0F;
        f32 s = df * (r * p->limit), s2 = prev + df * p->accel;
        if (s2 < s) s = s2;
        if (!(s > 0.01F)) s = 0.01F;
        *speed = s;
        f32 sc = s < len ? s / len : 1.0F;   // (it does not pass the target: the jump's ticks hold the 6.7, 5.4 exactly, sp_rosetta_nrm_dair 452 .. 457)
        vx = tx * sc;
        vy = ty * sc;
    }
    f32 sr = p->sync_range;
    f32 dx = sm_absf(a[0] + tx), dy = sm_absf(a[1] + ty);
    if (dx < sr) vx += a[0] * (dx / sr < 0.1F ? 1.0F : 1.0F - dx / sr);
    if (dy < sr) vy += a[1] * (dy / sr < 0.1F ? 1.0F : 1.0F - dy / sr);
    vel[0] = vx;
    vel[1] = vy;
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
