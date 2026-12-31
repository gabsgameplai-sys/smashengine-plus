// vfx_trail.h — the sword-trail ribbon's bend between two samples, shared by the games whose trails bend the same way (Brawl, Smash 4).
//
// A trail keeps the blade's two edge points (world space) once a frame; between two samples the renderer adds points on the arc the blade
// swung through: none, 1, 3, 7 or 15 by the angle between the two samples' blade axes, each new point the midpoint of its neighbours pushed out
// along their mean blade axis by the arc's sag (recursively, so 2, 4, 8 or 16 segments between samples).
//
// ref: Brawl ecTrace::renderXlu 0x800662D4 (the angle bands), tag_TraceBuf::create_new_seg2 0x800685A4 (the midpoint); claim brawl.trail.*.
// Smash 4's ribbon bends by the same rule: its trail draw's vertices (Cemu draw log of Robin's up air, nrm_reflet_air2 ticks 436 .. 446)
// lie on these midpoints to 0.01 (claim sm4sh.fx.trail-arc).
#pragma once
#include "sm_types.h"

// One sample: the blade's two edge points in world space.
typedef struct VfxTrailPt {
    f32 p[2][3];
} VfxTrailPt;

// The angle (radians) between two samples' blade axes (edge point 2 - edge point 1).
f32 vfx_trail_angle(const VfxTrailPt *a, const VfxTrailPt *b);
// The points the renderer adds between two samples for that angle: 0, 1, 3, 7 or 15.
u32 vfx_trail_subdiv(f32 angle);
// The midpoint sample of a and b on the arc (angle: vfx_trail_angle(a, b)).
VfxTrailPt vfx_trail_mid(const VfxTrailPt *a, const VfxTrailPt *b, f32 angle);

// The bent strip between a and b: writes the points strictly between them, in order from a to b, with their positions t (0 at a, 1 at b), and
// returns how many (at most cap; vfx_trail_subdiv's count for their angle).
u32 vfx_trail_bend(const VfxTrailPt *a, const VfxTrailPt *b, VfxTrailPt *out, f32 *t, u32 cap);
