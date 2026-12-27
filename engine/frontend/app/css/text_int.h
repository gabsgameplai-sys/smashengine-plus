// text_int.h — text.c's seam to its backend halves (text_gl.c, text_gpu.c). text.c keeps everything that is not drawing: the
// stb_truetype rasterizing, the shelf-packed R8 glyph atlas (TX_ATLAS square), the quad batch and its sort by blend mode; a
// backend owns the atlas TEXTURE, the program and the draw. Nothing here includes a graphics API.
#pragma once
#include <stdlib.h>

#include "sm_types.h"

#define TX_ATLAS 2048

typedef struct TVert { f32 x, y, u, v; u32 c; } TVert;   // pixels (y down), atlas uv, straight RGBA8

// The text shader body (VERTEX / FRAGMENT), shared by both halves (text.c).
extern const char *const tx_glsl;

// Create the atlas texture and the draw state. False: text stays off (the stroke font is kept).
bool tx_backend_init(void);
// Zero the atlas texture (init, and when the packer starts over).
void tx_backend_atlas_clear(void);
// A glyph bitmap into the atlas at (x, y): w*h bytes, tightly packed. May be applied lazily: it is visible to the next tx_backend_draw.
void tx_backend_atlas_write(s32 x, s32 y, s32 w, s32 h, const u8 *px);
// Draw nq quads (6 TVerts each) already sorted by blend mode: count[m] quads of mode m, consecutive from the first. The
// target is W x H pixels (the pass that is open on the gpu backend).
void tx_backend_draw(const TVert *src, s32 nq, const s32 count[], f32 W, f32 H);

// The halves behind tx_backend_*: text_gl.c, and (SM_GPU) text_gpu.c; text.c dispatches on the gfx backend.
bool tx_gl_init(void);
void tx_gl_atlas_clear(void);
void tx_gl_atlas_write(s32 x, s32 y, s32 w, s32 h, const u8 *px);
void tx_gl_draw(const TVert *src, s32 nq, const s32 count[], f32 W, f32 H);
bool tx_gpu_init(void);
void tx_gpu_atlas_clear(void);
void tx_gpu_atlas_write(s32 x, s32 y, s32 w, s32 h, const u8 *px);
void tx_gpu_draw(const TVert *src, s32 nq, const s32 count[], f32 W, f32 H);
