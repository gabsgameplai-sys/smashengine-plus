// draw_gpu.h — draw.c's portrait batch and its SDL_GPU half (draw_gpu.c). docs/sdl_gpu_port.md "Phase 2b".
#pragma once
#include "css_int.h"
#include "ui_render.h"

// One vertex of a portrait fan: position, (s, t) across the art's rect (unclamped), the texture's uv rect and layer (flat), alpha, full
// colour (1) or the duotone (0), e: 1 at the fan's centre, 0 on the clip's edge (the rim light's and the inner shadow's cell edge).
typedef struct PVert { f32 x, y, s, t, u0, v0, u1, v1, layer, a, col, e; } PVert;

// The portrait shader's body (VERTEX / FRAGMENT; `#define ARRAY 1` for a texture array), shared by both backends (draw.c).
extern const char *const dr_portrait_glsl;

#ifdef SM_GPU
// Compile the program and build its pipelines (alpha-premultiplied, into the canvas); a one-pixel texture stands in for a missing backdrop.
bool dg_init(void);
// Draw the batch (one texture) into the open canvas pass. The texture is an SDL_GPUTexture* in t->tex; the 2D-array flavour has no
// gpu half (nothing makes one without the mesh renderer): it is skipped, once logged.
void dg_flush(const PVert *v, s32 n, const DrTex *t, const DrComposite *c, f32 W, f32 H);
// The blend batch (dr_blend_begin): the triangles (straight-alpha colour per corner) blended onto a copy of the canvas so far by
// `mode` (look.h CSS_ROSTER_BM_*), the result laid over at each corner's alpha. False: not drawn (no program, no copy, no pass).
bool dg_blend(const UiVert *v, s32 n, s32 mode, f32 W, f32 H, const DrTex *mask, const f32 mrect[4]);   // mask: NULL, or a picture over mrect (x, y, w, h)
#endif
