// stagecycle.h — a stage cycle's picture (FRONTEND.md "Stage cycle"; the swap itself is the sim's: core/sm_cycle.h).
//
// The sim swaps the stage at the end of a tick (World.cycle). From the first frame that shows the new stage, for
// SC_WIPE_TICKS world ticks, the old stage stays on screen and the new one opens through it in hex holes: the stage
// select -> match stencil's holes (css/cssview.c reveal_holes: the cells' wave left to right, each hole growing from its
// cell's middle to 1.35 times the cell), here over a hex lattice of the select screen's angles (rows tilted 10 degrees,
// cells 0.875 as wide as tall) laid over the whole frame. A frame of the wipe is drawn in three passes:
//   1. the old stage alone, from a kept copy of the World before the swap (its stage's moving state; its Sim bound to the
//      old stage's assets), through the frame's camera carried back by the swap's offset, into the screen capture;
//   2. the new stage alone, live (the frame's own path: an Ultimate stage's bloom included);
//   3. the capture drawn back outside the holes (the depth there set far), then the fighters alone over both, so they are
//      drawn once, whole, occluded only by the new stage inside the holes; then the effects as usual.
// The camera is carried across the swap: for SC_BLEND_TICKS it eases from the last frame's camera before the swap (moved by
// the swap's offset, in canonical units) to whichever camera the new stage's game uses, so a change of camera (Melee's to
// Brawl's, the follow-all framing of SSB64's stages) never cuts. Presentation only: nothing here is synced; the wipe and
// the blend are clocked by the World's tick (a frame dump and a live frame of the same tick agree).
#pragma once
#include "camera.h"
#include "fsession.h"

#define SC_WIPE_TICKS 36    // the wipe's length (0.6 s; the stage select -> match stencil's own is 0.25 s); $SM_CYCLE_WIPE ticks
#define SC_BLEND_TICKS 60   // the camera's ease across a swap; $SM_CYCLE_BLEND ticks

typedef struct StageCycleFrame {
    bool wipe;          // the wipe runs this frame (the old stage is kept and the GPU backend can capture)
    f32 t;              // its progress, 0..1
    const World *old;   // the World the old stage is drawn from (inside a Sim bound to its assets)
    s32 old_si;         // its content stage
    f32 old_scale;      // its stage's scale (canonical units per stage unit)
    Vec2 d;             // the swap's offset, canonical units (the new stage's main floor less the old one's)
    bool blend;         // the camera eases from `from` this frame, by `b` (0 the old camera .. 1 the new)
    f32 b;
    CameraPersp from;   // canonical units, already moved by d
} StageCycleFrame;

// Each frame before the match is drawn: the session shown and the Sim one tick earlier (the interpolation's; NULL none).
// False (and `out` cleared) outside a cycle's wipe and blend.
bool stagecycle_frame(const FSession *s, const Sim *prev, f32 alpha, StageCycleFrame *out);
// The frame's final camera `cp` (stage units: canonical = x sc) eased across a swap; remembered as the next swap's start otherwise.
void stagecycle_camera(const StageCycleFrame *f, f32 sc, CameraPersp *cp);
// Pass 1's target: the screen's capture (GPU backend), opened and closed around the old stage's draw. False: no capture (the stages cut).
bool stagecycle_capture_begin(void);
void stagecycle_capture_end(void);
// Pass 3's first half: the screen capture (the old stage) drawn outside the holes at progress t into the open pass, the
// depth there set to the far plane. False when it can't (no capture, the GL backend).
bool stagecycle_composite(f32 t, u32 w, u32 h);
// Forget the kept World (a new match).
void stagecycle_reset(void);
