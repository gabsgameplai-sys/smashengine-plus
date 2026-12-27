// ssb64sim_embed.h — ssb64sim's run as a library (built with SSB64SIM_EMBED): a tool runs a scenario
// exactly as ssb64sim does (the same arguments) and looks at every tick; engine/frontend/tools/
// ssb64fxshot.c renders the visual effects next to the emulator's frames (probes/n64 m64probe --frames).
#pragma once
#include "sm_json.h"
#include "sm_sim.h"

typedef struct Ssb64simEmbed {
    // after the fighters are in place, before tick 0: the Sim, the stage's ground kind, each port's
    // nFTKind (-1 none)
    void (*setup)(Sim *s, s32 gkind, const s32 *kinds, void *user);
    // after each tick's step (the plain run's ticks, in order), before its trace record; `expected` is
    // the expected trace's record of that tick (NULL past its end)
    void (*after_tick)(const Sim *s, long t, const Json *expected, void *user);
    void *user;
} Ssb64simEmbed;

// ssb64sim's main with the hooks (NULL: ssb64sim itself).
int ssb64sim_main(int argc, char **argv, const Ssb64simEmbed *embed);
