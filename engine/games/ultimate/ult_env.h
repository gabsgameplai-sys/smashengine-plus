// ult_env.h — Ultimate's ground collision on the core resolver (ARCHITECTURE §2.7), with oracle
// feeding (§5.1).
#pragma once
#include "sm_env.h"
#include "sm_world.h"

// What the harness serves for "collide": the traced end-of-tick result.
typedef struct UltCollOracle {
    Vec3 pos;
    s32 ground;        // x.ultimate.situation == 0
} UltCollOracle;

// The line-end slop of a fighter leaving the floor at its end (EnvRules.line_slop_run; 0 = the rules line_slop)
f32 ult_run_off_slop(const World *w, const Entity *e);
