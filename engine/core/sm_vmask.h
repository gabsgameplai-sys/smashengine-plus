// sm_vmask.h — the video-mask stage (research/crossgame.md §21): a black-and-white video plays behind the stage, and
// every player is one fighter while it stands in front of white and another in front of black.
//
// The video is the user's own file, preprocessed outside the sim (engine/frontend/vmask.h) into a VMask: one 1-bit
// low-resolution picture per video frame, immutable for the match, hung off the Sim like the assets (Sim.vmask) and
// named by its hash in the match's descriptor. Each player's two fighters are a to-the-beat rotation of two
// (sm_beat.h: body 0 the white one, body 1 the black one, BeatRule.mode SM_BEAT_VIDEO: the beat itself never swaps);
// the swap is the split's (split_locked_to / split_swap_to), so its locks and carried states are §18's and a locked
// body waits as a beat's `late` swap does (BeatPlayer.pending).
//
// Geometry. The camera is fixed for the match (no zoom, no pan) and frames the video's rectangle R (VmaskState: the
// z = 0 plane, canonical units). The picture drawn behind the stage covers exactly what the camera sees of R, so the
// view ray through a fighter's anchor meets the picture at the anchor's own place in R: (x - R.left) / R.width
// across, (R.top - y) / R.height down (similar triangles; the depth of the picture doesn't change it). A fighter's
// colour is the 3 x 3 pixels around that point by majority (an edge pixel or two of noise doesn't decide it), and it
// changes only once the colour has held for `hold` ticks running (hysteresis).
//
// Determinism: everything mutable is in World.vmask (POD, explicit padding); the mask's bits are read only; the
// mapping from tick to video frame is integer; the sampling is f32 arithmetic without libm.
#pragma once
#include "sm_types.h"

typedef struct World World;
typedef struct Sim Sim;
typedef struct Entity Entity;

#define SM_VMASK_PORTS 8        // == SM_MAX_PORTS (sm_world.h)
#define SM_VMASK_DEF_HOLD 3     // ticks a colour must hold before the fighter changes
#define SM_VMASK_HOLD_MAX 60
#define SM_VMASK_ANCHOR_UP 6.0F // the sampled point: this many canonical units above the fighter's position (its torso)

// The preprocessed video (immutable; the frontend owns it). Frame f's pixel (x, y), rows top-down, is bit
// (y * w + x) of bits[f * stride ..], least significant bit first; 1 = white.
typedef struct VMask {
    u32 w, h;                   // pixels a frame
    u32 fps_num, fps_den;       // the video's frame rate, fps_num / fps_den frames a second
    u32 nframes;
    u32 stride;                 // bytes a frame: (w * h + 7) / 8
    u64 hash;                   // vmask_hash: the header fields and every bit
    const u8 *bits;
} VMask;

// The descriptor's settings (MatchDesc.vmask, 12 bytes, 4-aligned): on 0 is not a video-mask match.
typedef struct VmaskRule {
    u8 on;
    u8 hold;                    // ticks a colour must hold (0: SM_VMASK_DEF_HOLD)
    u8 _pad[2];
    u32 hash_lo, hash_hi;       // the mask's VMask.hash: the match needs exactly this mask
} VmaskRule;
static inline u64 vmask_rule_hash(const VmaskRule *r) { return (u64)r->hash_lo | (u64)r->hash_hi << 32; }
static inline void vmask_rule_set_hash(VmaskRule *r, u64 h) { r->hash_lo = (u32)h, r->hash_hi = (u32)(h >> 32); }

// One port.
typedef struct VmaskPlayer {
    u8 want;                    // the colour the fighter should be (0 white: body 0, 1 black: body 1)
    u8 seen;                    // the colour sampled last tick
    u8 run;                     // ticks `seen` has held (saturating)
    u8 _pad;
    u16 flips;                  // changes of `want` (diagnostics, tests)
    u16 _pad2;
} VmaskPlayer;

// World.vmask: on 0 when the match isn't one (everything zero).
typedef struct VmaskState {
    u8 on;
    u8 hold;
    u8 have;                    // a mask is bound (Sim.vmask with the descriptor's hash); 0: everything reads white
    u8 _pad;
    u32 w, h, nframes, fps_num, fps_den;
    f32 left, top, width, height;   // R, the video's rectangle (canonical units)
    u32 frame;                  // the video frame the last step sampled
    u32 _pad2;
    u64 hash;
    VmaskPlayer p[SM_VMASK_PORTS];
} VmaskState;

// --- the mask (pure) ----------------------------------------------------------------------------------------------
u64 vmask_hash(const VMask *m);
static inline u8 vmask_pixel(const VMask *m, u32 frame, u32 x, u32 y)
{
    u32 i = y * m->w + x;
    return (u8)((m->bits[(size_t)frame * m->stride + (i >> 3)] >> (i & 7)) & 1u);
}
// The video frame on tick `tick` of a match whose GO is `go`: floor((tick - go) * fps_num / (fps_den * 60)), looping
// at nframes; 0 before GO.
u32 vmask_frame_at(u32 go, u32 fps_num, u32 fps_den, u32 nframes, u32 tick);
// The colour (0 white, 1 black) at the canonical point (x, y) on frame `frame`: the 3 x 3 pixels around it by majority,
// the point clamped into R. White without a mask.
u8 vmask_colour_at(const World *w, u32 frame, f32 x, f32 y);
// A body's sampled point (canonical units): its position plus SM_VMASK_ANCHOR_UP.
void vmask_anchor(const World *w, const Entity *e, f32 *x, f32 *y);

// --- setup --------------------------------------------------------------------------------------------------------
// After sim_start_match, the rotations (beat_add_rotation: each player's black fighter) and beat_start with mode
// SM_BEAT_VIDEO, and the match's rules (xgame.size: the stage's scale): binds the mask (NULL, or one whose hash isn't
// the rule's: every point reads white, logged) and places R over the stage: 1.6 times the collision bounds' width,
// the video's aspect, centred on them, the main floor (the lowest spawn point) 30 % of the way up.
void vmask_start(Sim *s, const VMask *m, VmaskRule rule);

// --- the frame ----------------------------------------------------------------------------------------------------
// After beat_step (sim_step): the frame for the tick that just ran, each player's colour and hysteresis, and the
// swap to the wanted body (pending while locked, BeatPlayer.pending as a late beat swap).
void vmask_step(World *w);
