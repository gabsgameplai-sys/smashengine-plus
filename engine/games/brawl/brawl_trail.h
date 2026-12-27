// brawl_trail.h — Brawl's weapon trails (the swoosh ribbons behind sword swings; PSA 11 03 / 11 04 "Sword Glow"): the strip geometry.
//
// The game keeps, per trail, a ring of the last `count` samples; each is the two edge points (a bone plus an offset each) in world space,
// taken once per game frame. The renderer (ecTrace::renderXlu) bends the strip through the samples: where the blade turned between two
// samples it adds 1, 3, 7 or 15 points on the arc, and textures it along its length (u = 1 at the newest sample, 0 at the oldest;
// v = 1 at the first edge point, 0 at the second), every vertex coloured by white * fade.
//
// ref: ecTrace::update_just 0x80065F00 (sampling), renderXlu 0x800662D4, make_vtx 0x800676A4, tag_TraceBuf::create_new_seg2 0x800685A4,
// set_vtx 0x800682D8 (colour, uv). Presentation only (brawl_vfx.c owns the lifetime); claims brawl.trail.*.
#pragma once
#include "sm_types.h"
#include "vfx.h"

// One ring sample: the two edge points in world space.
typedef struct BrawlTrailPt {
    f32 p[2][3];
} BrawlTrailPt;

// The strip through `n` samples, newest first (n >= 2), as triangles for a VfxState with the trail's texture: `fade` (1 -> 0) scales every
// colour channel. Returns the vertices written (a multiple of 3, at most `cap`), 0 when there is nothing to draw.
u32 brawl_trail_tris(const BrawlTrailPt *pts, u32 n, f32 fade, VfxVert *out, u32 cap);

// The arc subdivision count between two samples (0, 1, 3, 7 or 15) for the angle between their blade axes, and the midpoint sample.
u32 brawl_trail_subdiv(f32 angle);
f32 brawl_trail_angle(const BrawlTrailPt *a, const BrawlTrailPt *b);
BrawlTrailPt brawl_trail_mid(const BrawlTrailPt *a, const BrawlTrailPt *b, f32 angle);

// The tube of a PSA 11 04 trail (hammers: Popo, Nana, King Dedede, Kirby): at every sample a ring of `sides` points of radius |edge point 2 - edge
// point 1| around edge point 1, in the plane perpendicular to the trail's axis `dir[k]` (the first node's local axis in the world, one per
// sample), the ring's start pointing along the blade's part perpendicular to the axis; rings are joined side by side along the samples, bent
// through the same subdivision counts as the ribbon. u = 1 at the newest sample to 0 at the oldest; v runs `vrep` times round the ring.
// ref: ecTrace::renderXlu (the angle triple per sample), make_vtx_tube 0x80067E4C, draw_tube 0x80068EB0, set_vtx 0x800682D8. Claim brawl.trail.tube-ribbon.
u32 brawl_trail_tube_tris(const BrawlTrailPt *pts, const f32 (*dir)[3], u32 n, f32 fade, u32 sides, f32 vrep, VfxVert *out, u32 cap);
