// rescam.h — the results screen's winner box camera (FRONTEND §3.10 "The victory screen"): a yaw about the fighter, kept by a tiny state
// machine that is a pure function of the winner's input history (one rescam_step per results tick; no libm, no statics).
//   ORBIT   the slow orbit (RESCAM_ORBIT_DEG a tick, 0.5 = 30 degrees a second), the speed eased in after a linger
//   SWING   the BOOST: the winner gave input while the camera was armed; the yaw gets a velocity kick (RESCAM_BOOST_VEL) toward the PROFILE view (yaw 0:
//           the eye on the stage's +z axis, looking along -z, the way the games' own camera sees a fighter: a fighter facing right faces the screen's right),
//           the shorter way round, and a critically damped spring (RESCAM_SPRING_W) takes it there, in about half a second
//   LINGER  it holds the profile for RESCAM_LINGER_TICKS (inputs neither cut it short nor extend it), then the orbit resumes from there
// RE-ARM: after a boost fires the camera is disarmed; it arms again only after RESCAM_REARM_QUIET consecutive ticks with no input (every input
// resets that count), so continuous input gives ONE boost, never a stack of them, and the next one waits for a quiet moment.
// The camera's look-at point and distance are the renderer's (models.c res_actor_scene): the fighter's body centre, a fixed distance from its standing height.
#pragma once
#include "sm_types.h"

// The tunables (ticks are results ticks, 60 a second; angles in degrees).
#define RESCAM_ORBIT_DEG 0.5F       // the orbit's speed, degrees a tick
#define RESCAM_ORBIT_EASE 0.08F     // how fast the yaw velocity settles to the orbit's after the linger (a fraction of the gap a tick)
#define RESCAM_BOOST_VEL 14.0F      // the kick: degrees a tick toward the profile (at most; a short swing gets less: never past what the spring takes without overshoot)
#define RESCAM_SPRING_W 0.30F       // the spring's natural frequency (per tick): a swing of up to 90 degrees settles in about 25 ticks, 0.4 s
#define RESCAM_SWING_MAX 60u        // a swing that hasn't arrived by now lingers where it is
#define RESCAM_LINGER_TICKS 120u    // 2 s on the profile
#define RESCAM_REARM_QUIET 90u      // 1.5 s without input before the next boost can fire
#define RESCAM_PROFILE_YAW 0.0F     // the profile view: the games' own side-on camera
#define RESCAM_START_OFFSET 60.0F   // the opening view: a three-quarter front view, degrees from the fighter's side toward its facing

enum { RESCAM_ORBIT, RESCAM_SWING, RESCAM_LINGER };

typedef struct ResCam {
    f32 yaw, vel;       // degrees (-180, 180]: 0 the eye on +z, 90 on +x; degrees a tick
    f32 target;         // the profile a swing is going to (RESCAM_PROFILE_YAW)
    u8 mode;            // RESCAM_*
    u8 armed;           // a boost may fire on the next input
    u16 timer;          // ticks in the swing / the linger
    u16 quiet;          // consecutive ticks without input (saturating)
} ResCam;

// A camera at `yaw` (the opening view: facing * RESCAM_START_OFFSET), orbiting, armed.
void rescam_init(ResCam *c, f32 yaw);
// One results tick: `input` is whether the winner gave any input this tick (a button, the D-pad, a stick or trigger past its small deadzone).
void rescam_step(ResCam *c, bool input);
