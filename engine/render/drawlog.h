// drawlog.h — a per-draw log of the frames the caller arms, for comparing our renderer's draw calls with an emulator's
// (tools/gfxref/fddiff.py against Eden's EDEN_DRAWLOG; research/ultimate/graphics_fd_diff.md). Presentation only: off unless
// $SM_DRAWLOG names a file, and then only the armed frames write anything.
//
// Lines (one per event, text):
//   F t=<tick>                                           an armed frame starts (the match tick it shows)
//   P t= s=<serial> rt=<w>x<h> fmt=<n> z=<0|1> cl=<0|1>  a render pass begins (the target's size and format, depth, cleared)
//   D t= s=<pass serial> k=<kind> n=<vertices> [dt= dw= df= cull= bl=<op:src:dst/op:src:dst | 0> cm=] [tx=<w>x<h>,...] [l=<label>]
//   W t= go=<ticks since GO> f<i>=<x>,<y>,<z>,<facing>,<state> ...   the frame's world: the fighters (main.c)
//   E t= <the adapter's tag words: set= em= age= org= ...> n=<vertices> bl=<VFX_BLEND_*> fl=<VFX_* hex> pg= eft= ek= cmp= tx=<handles>
//        bb=<min xyz, max xyz> c=<centroid> pc=<mean prim rgba> ec=<mean env rgba> q=<x,y,z,r;...>   an effect's tagged triangles (vfx_gpu.c):
//        world-space bounds, mean colours (0..1) and the first quads' centres and half-diagonals (tools/gfxref/fxdrawdiff.py)
// The state fields are the GfxState of the draw (gfx_pipeline.h enums as numbers); kinds: mesh, vfx, ui, img, clear, post, ddraw.
#pragma once

#include "sm_types.h"

#include <stdbool.h>

struct GfxState;

// $SM_DRAWLOG opened (once). False: every other call is a no-op.
bool drawlog_enabled(void);
// Arm the log for the frame about to be drawn (tick = the match tick it shows); drawlog_disarm after it.
void drawlog_arm(u64 tick);
void drawlog_disarm(void);
bool drawlog_armed(void);

void drawlog_pass(u32 serial, u32 w, u32 h, int fmt, bool depth, bool cleared);
// One draw. st, tex, label may be NULL. tex: a short text the caller made (e.g. "64x64,128x128").
void drawlog_draw(const char *kind, u32 count, const struct GfxState *st, const char *tex, const char *label);
// One free line of an armed frame (a caller's own record: "E t=<tick> ..." the effects' tagged draws, vfx_gpu.c; "W t=<tick> ..." the frame's
// world, main.c). `text` without the newline.
void drawlog_line(const char *text);
u64 drawlog_tick(void);
