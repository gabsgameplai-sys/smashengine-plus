// simplegfx.h — the SIMPLE graphics (SETTINGS > VIDEO > GRAPHICS; FRONTEND §3.9 "Simple graphics", research/perf/simple_gfx.md).
//
// An opt-in look for slow GPUs and for very high frame rates: the match's stage is not drawn from its models but from its live
// collision as flat shapes (solid floors as slabs down to their underside, drop-through platforms as thin slabs of another colour,
// walls and ceilings as edges, grabbable ledges marked, the blast zone as faint lines, on the match's flat dark clear colour), the stage's
// hazards as their hit shapes, and the fighters keep their models without shadows or bloom. Moving and animated platforms follow,
// because the shapes are the World's collision as it is this frame.
//
// Presentation only, like the quality (perfgov.h): each player picks their own, and the sim, its replays, netplay and the checksums
// never read it. AUTO and the governor never choose it (it changes the look); the governor's scale and frame-rate steps still apply.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

typedef struct World World;
typedef struct Stage Stage;

// The stage's collision as flat shapes, drawn before the fighters (no depth: the fighters stand in front of it). `vp` the game
// camera's world -> clip (NULL: the fixed camera, clip = (world - cc) / ch, as ddraw_flush); `stage_scale` takes the stage's units to
// canonical ones. A render pass open (tri2d.h).
void simplegfx_stage_draw(const World *w, f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch);
// (The stage's own entities that can hit a fighter, SM_KIND_STAGE, are drawn as their hit shapes by debug_draw_stage_entities,
// debug_world.h, with the frame's other shapes.)
// The same shapes for a Stage (its objects as they are), in its own units, in drawing order (back to front), each a quad a b c d with
// a colour at each corner (straight alpha; a triangle repeats its last corner) handed to fn. What simplegfx_stage_draw draws; tests.
typedef void (*SimpleQuadFn)(void *u, Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4]);
void simplegfx_shapes(const Stage *st, SimpleQuadFn fn, void *u);
