// wiretrace.h — the wire close-up's traced lines (FRONTEND §3.10 "The wire close-up, traced lines"; app/nightwcu.c): instead of a
// fighter's triangle edges, straight segments laid along its posed surface, about evenly spread by AREA (a Poisson-disc spacing over
// points drawn by area), so a dense head or hand gets only a mild boost (the head's and hands' regions, from the skeleton) and never the
// mesh's own density. Each segment follows the body's bones (along them, or across them as rings, hashed) turned a little off that
// direction, a little off the surface and a little out of it, from a hashed stream seeded per fighter and scene (the same frame renders
// the same lines). The segments go into a grid (a texel a cell: its entries' first texel and count; two texels an entry) for the mesh
// shader's WIRE layers (mesh_set_wire_trace, render/mesh.h), which draws each where the eye ray through the surface passes close to it.
// CPU only, presentation (libm allowed): nothing here reaches the sim, the session or netplay.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct WtrCfg {
    f32 lines;        // about how many segments a fighter gets (its surface's area over this many sets the spacing)
    f32 boost;        // the head's and hands' density, as a factor (1: none)
    f32 len;          // a segment's half length, in spacings (a hashed 0.75..1.25 of it)
    f32 jit_pos;      // the most a segment's middle sits off the surface, in spacings (a hashed -0.25..1 of it: mostly out)
    f32 jit_ang;      // the most a segment turns off its direction about the surface's normal (radians, either way); a fifth of it out of the surface
    f32 cross;        // the share of segments across the bones (rings) rather than along them
    f32 front, back;  // how far in front of the surface (spacings) a segment may be and still show on it, and behind it
    f32 drift;        // the drift's reach (spacings): the grid's cells take it into account
    u32 seed;
} WtrCfg;

// A built set: the mesh_set_wire_trace vec4s [0] and [1] (the grid's corner and cell, its cells across and the first cell's texel) and
// [2].xy (front and back in the draws' units); the spacing (units), the segments made and the texels used from `base`.
typedef struct WtrSet {
    f32 p[8];
    f32 front, back, spacing;
    u32 lines, texels, cells;
    s32 regions;      // the head and hands found (0..3)
    u32 most;         // the most segments listed in one cell (the shader reads a cell's first 96)
    u32 paths, edges, verts;   // the walk: the strokes walked (a seed's path, and each jump's), the mesh's edges and its welded corners
} WtrSet;

// From `ntri` triangles (9 floats each: three corners in the draws' units) and the fighter's posed joints (places and parents, -1 a
// root; nj 0: none), writes the set at texel `base` of `tex` (4 floats a texel, `cap` texels in all). False when there is nothing to
// trace or it does not fit.
bool wiretrace_build(const f32 *tri, u32 ntri, const f32 (*jp)[3], const s16 *jpar, s32 nj, const WtrCfg *c, f32 *tex, u32 base, u32 cap,
                     WtrSet *out);

// The walk (2026-12-22, the player's "picking maybe 3 points on the mesh and having each point walk a random path without crossing into
// an already selected edge"): the posed triangles' corners welded by place (so the model's split seams connect), their edges a graph;
// `seeds` walkers start at corners spread apart (the first hashed, by area; each next the corner farthest from those taken, on a part of
// the mesh big enough to walk) and take turns stepping along one edge no walker has taken, each step picked at random weighted toward
// going on straight (`straight` 0..1: 0 any way alike); a walker with no untaken edge left stops (or, `jump`, starts again at a corner
// no path has touched). They stop at `edges` taken (over 1: a count; up to 1: a share of the mesh's edges) or when all have stopped.
// Each taken edge is a segment of the same grid as the traced lines (drawn by the same shader); a path's edges share its phase, so the
// drift moves a stroke whole. `jitter` moves each welded corner off its place by up to that share of the mean taken edge (0: the edges
// exactly). `visits`: the most times paths may pass through one corner (each time by edges not taken before; 1: a walker never steps
// onto a corner a path has touched; 0: no limit). A corner many triangles share (a fan's middle) otherwise gathers strokes like a star.
typedef struct WtrWalkCfg {
    f32 seeds, edges, straight, jitter;
    f32 max_edges;    // a share's count at most this (0: none): a dense model's share would draw it near whole
    f32 persist;      // the heading `straight` holds to: the stroke's direction over this share of the body's size (0: the last edge's)
    f32 front, back;  // as WtrCfg's, in the mean taken edge's length
    f32 drift;        // the drift's reach in the same unit (the grid's margin)
    bool jump;
    u32 visits;
    u32 seed;
} WtrWalkCfg;

// As wiretrace_build, with the walk; the spacing is the mean taken edge's length. Grows the grid's cells until the set fits in `cap`.
bool wiretrace_walk(const f32 *tri, u32 ntri, const WtrWalkCfg *c, f32 *tex, u32 base, u32 cap, WtrSet *out);

#ifdef __cplusplus
}
#endif
