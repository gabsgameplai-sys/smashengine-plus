// tri2d.h — textured 2D triangles in clip space under a Flash-style colour transform, on either graphics backend: the
// Lumen movies' graphics (app/lumen.h; Smash 4's countdown and match-end signs, app/readygo_sm4sh.c).
//
// Each vertex carries its position (GL clip space of the current viewport: y up), its texture coordinate (v down: the
// image's first row at v 0, as mesh_image_upload stores it) and a colour transform: the pixel is
// clamp(texture x mul + add) (straight alpha), blended as TRI2D_ALPHA (source alpha over) or TRI2D_ADD (source
// alpha, added). Render thread, a render pass open (the gpu backend) or the GL context current; no depth test.
// One draw per call (the vertices go through the gpu backend's stream ring, or a GL buffer refilled per call).
#pragma once
#include "sm_types.h"

typedef struct MeshImage MeshImage;

typedef struct Tri2dVert { f32 x, y, u, v; f32 mul[4], add[4]; } Tri2dVert;   // rgba each
typedef enum Tri2dBlend { TRI2D_ALPHA, TRI2D_ADD } Tri2dBlend;

// Draw `n` vertices (n / 3 triangles) sampling `tex` (linear filtering, clamped). Compiles its program on first use.
void tri2d_draw(const MeshImage *tex, const Tri2dVert *v, u32 n, Tri2dBlend blend);
// Frees the program (render thread).
void tri2d_shutdown(void);
// Ask now for the pipelines the open pass will want (the gpu backend builds them in the background: the first draws
// would otherwise be skipped while they build). A caller that loads ahead of its first draw calls it then.
void tri2d_warm(void);

// --- the backend halves (tri2d.c dispatches) ---
extern const char *const tri2d_glsl;
void tri2d_gpu_draw(const MeshImage *tex, const Tri2dVert *v, u32 n, Tri2dBlend blend);
void tri2d_gpu_warm(void);
void tri2d_gpu_shutdown(void);
