// meleesim_embed.h — meleesim's run as a library (built with MELEESIM_EMBED): a tool runs a scenario
// exactly as meleesim does (the same arguments) and looks at every tick; engine/frontend/tools/
// meleefxshot.c renders its visual effects next to the emulator's frames.
#pragma once
#include "sm_sim.h"

typedef struct MeleesimEmbed {
    // after the fighters are in place, before tick 0: the Sim, the stage's name, each port's kind
    void (*setup)(Sim *s, const char *stage, const s32 *kinds, void *user);
    // after each tick's step (the plain run's ticks, in order), before its trace record
    void (*after_tick)(const Sim *s, long t, void *user);
    void *user;
} MeleesimEmbed;

// meleesim's main with the hooks (NULL: meleesim itself).
int meleesim_main(int argc, char **argv, const MeleesimEmbed *embed);
