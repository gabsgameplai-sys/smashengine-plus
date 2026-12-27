// rescam.c — the results winner box's camera (rescam.h). No libm.
#include "rescam.h"

static f32 wrap(f32 a)
{
    while (a > 180.0F) a -= 360.0F;
    while (a <= -180.0F) a += 360.0F;
    return a;
}

static f32 absf(f32 v) { return v < 0.0F ? -v : v; }

void rescam_init(ResCam *c, f32 yaw)
{
    *c = (ResCam){ 0 };
    c->yaw = wrap(yaw), c->vel = RESCAM_ORBIT_DEG, c->mode = RESCAM_ORBIT, c->armed = 1;
}

void rescam_step(ResCam *c, bool input)
{
    if (input) c->quiet = 0;
    else if (c->quiet < 0xFFFFu) c->quiet++;
    if (!c->armed && c->quiet >= RESCAM_REARM_QUIET) c->armed = 1;
    if (c->armed && input) {   // the boost: a kick toward the nearer profile, then the spring
        c->armed = 0;
        c->target = RESCAM_PROFILE_YAW;
        const f32 d = wrap(c->target - c->yaw);
        f32 kick = 0.9F * RESCAM_SPRING_W * absf(d);   // (v0 <= W * distance: the critically damped spring then arrives without overshoot)
        if (kick > RESCAM_BOOST_VEL) kick = RESCAM_BOOST_VEL;
        c->vel = d >= 0.0F ? kick : -kick;
        c->mode = RESCAM_SWING, c->timer = 0;
    }
    switch (c->mode) {
    case RESCAM_SWING: {
        const f32 d = wrap(c->target - c->yaw);
        c->vel += RESCAM_SPRING_W * RESCAM_SPRING_W * d - 2.0F * RESCAM_SPRING_W * c->vel;
        c->yaw += c->vel;
        c->timer++;
        const f32 d2 = wrap(c->target - c->yaw);
        if ((absf(d2) < 0.4F && absf(c->vel) < 0.1F) || c->timer >= RESCAM_SWING_MAX) {
            if (absf(d2) < 0.4F) c->yaw = c->target;
            c->vel = 0.0F, c->mode = RESCAM_LINGER, c->timer = 0;
        }
        break;
    }
    case RESCAM_LINGER:
        c->timer++;
        if (c->timer >= RESCAM_LINGER_TICKS) c->mode = RESCAM_ORBIT, c->timer = 0;
        break;
    default:
        c->vel += (RESCAM_ORBIT_DEG - c->vel) * RESCAM_ORBIT_EASE;
        c->yaw += c->vel;
        break;
    }
    c->yaw = wrap(c->yaw);
}
