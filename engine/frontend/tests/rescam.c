// frontend_rescam — the results winner box's camera (rescam.h), a pure state machine: no game data.
//   the orbit; the boost to the profile on the first input (a kick and a spring: it arrives in well under a second without a big overshoot);
//   the linger (inputs neither cut it short nor extend it); the re-arm rule (one boost for continuous input; the next only after RESCAM_REARM_QUIET
//   quiet ticks); determinism.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "rescam.h"

static int s_fail;
static void check(bool c, const char *what)
{
    printf("  %s %s\n", c ? "ok  " : "FAIL", what);
    if (!c) s_fail++;
}

static int boosts(ResCam *c, int ticks, bool input_every_tick)
{
    int n = 0;
    for (int i = 0; i < ticks; i++) {
        const u8 before = c->armed;   // (a boost fired: armed -> disarmed; a boost from the profile itself arrives at once and lingers again)
        rescam_step(c, input_every_tick);
        n += before && !c->armed;
    }
    return n;
}

int main(void)
{
    printf("frontend_rescam\n");
    ResCam c;
    rescam_init(&c, RESCAM_START_OFFSET);
    for (int i = 0; i < 100; i++) rescam_step(&c, false);
    check(c.mode == RESCAM_ORBIT && fabsf(c.yaw - (RESCAM_START_OFFSET + 100.0F * RESCAM_ORBIT_DEG)) < 0.01F, "idle: the slow orbit, 0.5 degrees a tick");

    // the boost: from several starting yaws, it arrives at the profile in at most 40 ticks, without passing it by more than 2 degrees
    const f32 starts[] = { 60.0F, -60.0F, 120.0F, -120.0F, 10.0F, 179.0F, 91.0F, -91.0F, 90.0F };
    bool arrived = true, no_overshoot = true, kicked = true;
    for (unsigned k = 0; k < sizeof starts / sizeof starts[0]; k++) {
        ResCam b;
        rescam_init(&b, starts[k]);
        const f32 target = RESCAM_PROFILE_YAW;
        rescam_step(&b, true);   // the first input: the boost fires
        kicked &= b.mode == RESCAM_SWING || b.mode == RESCAM_LINGER;
        f32 worst = 0.0F;
        int t = 1;
        for (; t < 80 && b.mode != RESCAM_LINGER; t++) {
            rescam_step(&b, false);
            // the signed distance past the target, along the way of travel
            f32 d = b.yaw - target;
            while (d > 180.0F) d -= 360.0F;
            while (d <= -180.0F) d += 360.0F;
            const f32 start_d = starts[k] - target;
            f32 sd = start_d;
            while (sd > 180.0F) sd -= 360.0F;
            while (sd <= -180.0F) sd += 360.0F;
            const f32 over = sd >= 0.0F ? -d : d;   // (positive: past the target)
            if (over > worst) worst = over;
        }
        arrived &= b.mode == RESCAM_LINGER && b.yaw == target && t <= 40;
        no_overshoot &= worst < 2.0F;
        printf("    from %.0f: arrives in %d ticks, overshoot %.2f\n", (double)starts[k], t, (double)worst);
    }
    check(kicked, "the first input fires the boost at once");
    check(arrived, "every swing arrives on its profile in at most 40 ticks ");
    check(no_overshoot, "and passes it by less than 2 degrees");

    // linger: inputs every tick during the swing and the linger give no second boost and don't change the linger's length
    {
        ResCam b;
        rescam_init(&b, 60.0F);
        int fired = 0, swing = 0, linger = 0;
        for (int i = 0; i < 600; i++) {
            const u8 before = b.armed;
            rescam_step(&b, true);
            fired += before && !b.armed;
            swing += b.mode == RESCAM_SWING, linger += b.mode == RESCAM_LINGER;
        }
        check(fired == 1, "continuous input for 10 seconds: ONE boost");
        check(linger == (int)RESCAM_LINGER_TICKS - 0 || linger == (int)RESCAM_LINGER_TICKS + 0, "the linger lasts its 120 ticks with the input held (not cut short, not extended)");
        printf("    swing ticks %d, linger ticks %d\n", swing, linger);
    }
    // the linger holds the yaw exactly, then the orbit resumes from there without a snap
    {
        ResCam b;
        rescam_init(&b, 60.0F);
        rescam_step(&b, true);
        while (b.mode != RESCAM_LINGER) rescam_step(&b, false);
        const f32 at = b.yaw;
        bool held = true;
        for (u32 i = 0; i < RESCAM_LINGER_TICKS - 1u; i++) rescam_step(&b, false), held &= b.yaw == at;
        check(held, "the profile is held still through the linger");
        rescam_step(&b, false);
        const f32 y0 = b.yaw;
        rescam_step(&b, false);
        check(b.mode == RESCAM_ORBIT && fabsf(b.yaw - y0) <= RESCAM_ORBIT_DEG + 0.001F, "then the orbit resumes from the profile, easing in (no snap back)");
    }
    // the re-arm rule
    {
        ResCam b;
        rescam_init(&b, 60.0F);
        rescam_step(&b, true);   // fires
        for (u32 i = 0; i < RESCAM_REARM_QUIET - 1u; i++) rescam_step(&b, false);
        const u8 before = b.mode;
        rescam_step(&b, true);   // after 89 quiet ticks: not yet
        check(!(b.mode == RESCAM_SWING && before != RESCAM_SWING) && !b.armed, "input after 89 quiet ticks: no boost (and the wait starts over)");
        for (u32 i = 0; i < RESCAM_REARM_QUIET; i++) rescam_step(&b, false);
        check(b.armed, "after 90 quiet ticks it is armed again");
        // (let the linger end: the first boost's linger is over by now too)
        while (b.mode != RESCAM_ORBIT) rescam_step(&b, false);
        const f32 yaw_orbit = b.yaw;
        rescam_step(&b, true);
        check(b.mode == RESCAM_SWING && b.target == RESCAM_PROFILE_YAW && yaw_orbit != RESCAM_PROFILE_YAW, "the next input then boosts again, back to the profile from where the orbit has got to");
        // inputs only every 30 ticks (never 90 quiet): after the first boost, no second one, ever
        ResCam d;
        rescam_init(&d, 60.0F);
        int fired = 0;
        for (int i = 0; i < 2000; i++) {
            const u8 b4 = d.armed;
            rescam_step(&d, i % 30 == 0);
            fired += b4 && !d.armed;
        }
        check(fired == 1, "input every half second for 33 seconds: still one boost (the quiet period never comes)");
        // a burst, 2 seconds quiet, another burst: two boosts
        ResCam e;
        rescam_init(&e, 60.0F);
        int f2 = boosts(&e, 20, true);
        f2 += boosts(&e, 120, false);
        f2 += boosts(&e, 20, true);
        check(f2 == 2, "a burst, a 2 s pause, a burst: two boosts");
    }
    // determinism: the same inputs, the same camera, bit for bit
    {
        ResCam x, y;
        rescam_init(&x, -60.0F), rescam_init(&y, -60.0F);
        u32 seed = 12345;
        bool same = true;
        for (int i = 0; i < 3000; i++) {
            seed = seed * 1664525u + 1013904223u;
            const bool in = (seed >> 24) < 6;
            rescam_step(&x, in), rescam_step(&y, in);
            same &= !memcmp(&x, &y, sizeof x);
        }
        check(same, "deterministic: two cameras fed alike stay identical");
        check(x.yaw > -180.0F && x.yaw <= 180.0F, "the yaw stays in (-180, 180]");
    }
    if (s_fail) {
        printf("frontend_rescam: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_rescam: ok\n");
    return 0;
}
