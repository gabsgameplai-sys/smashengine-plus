// imgarray.h — a 2D texture array of same-size premultiplied RGBA layers, mipmapped, drawn as a quad
// in clip space through an effects shader (the select screen's portraits: one array per fighter, a
// layer per costume; models.c). Render-side, GL backend in imgarray_gl.c.
//
// Storage: BC3 (DXT5, 1 byte a texel) when the GL has EXT_texture_compression_s3tc (desktop GL does;
// WebGL2 through WEBGL_compressed_texture_s3tc), else RGBA8. The mip chain is made on the CPU from
// each layer (a 2x2 box on premultiplied texels) and encoded with bc3_encode (bctex.h), since GL
// can't generate mips of a compressed texture.
//
// The effects (all optional, all per draw; nothing is baked into the layers):
//   - two layers crossfaded (layer_a -> layer_b by mix);
//   - a hue rotation about the grey axis (radians; linear, so it applies to premultiplied colour);
//   - desaturation towards luminance (0..1);
//   - a glow of an RGB colour: outside the image's alpha edge (the silhouette's outline, sampled
//     `glow_radius` of the layer's width out), on its inside edge, and along the quad's border (art
//     that fills the quad has no alpha edge);
//   - a tint (premultiplied multiply) and a backdrop colour under everything.
#pragma once
#include "sm_types.h"

typedef struct ImgArray ImgArray;

// GL must be current. Layers start transparent.
ImgArray *imgarray_create(u32 w, u32 h, u32 layers);
void imgarray_destroy(ImgArray *a);
// Upload one layer: w*h*4 bytes, premultiplied RGBA, top row first.
void imgarray_set_layer(ImgArray *a, u32 layer, const u8 *rgba);
// GPU bytes (all levels, all layers).
size_t imgarray_bytes(const ImgArray *a);
// The GL texture name (a 2D array), for a renderer's own shaders (app/css).
u32 imgarray_gl(const ImgArray *a);
bool imgarray_compressed(const ImgArray *a);

typedef struct ImgArrayDraw {
    f32 clip[4];               // x0, y0, x1, y1 in clip space
    f32 uv[4];                 // u0, v0, u1, v1
    f32 layer_a, layer_b, mix; // crossfade
    f32 hue;                   // radians
    f32 desat;                 // 0..1
    f32 tint[4];               // straight RGBA, multiplies
    f32 glow[4];               // RGB and strength (0: none)
    f32 glow_radius;           // in layer widths (uv)
    f32 backdrop[4];           // straight RGBA under the image (alpha 0: none)
} ImgArrayDraw;
void imgarray_draw(const ImgArray *a, const ImgArrayDraw *d);

// The gpu backend's half (imgarray_gpu.c, SM_GPU): imgarray_* above dispatch to these when the gpu backend is selected
// (the array is a 2D array texture, uploaded through the upload ring; imgarray_gl() returns 0 there).
ImgArray *imgarray_gpu_create(u32 w, u32 h, u32 layers);
void imgarray_gpu_destroy(ImgArray *a);
void imgarray_gpu_set_layer(ImgArray *a, u32 layer, const u8 *rgba);
size_t imgarray_gpu_bytes(const ImgArray *a);
bool imgarray_gpu_compressed(const ImgArray *a);
void imgarray_gpu_draw(const ImgArray *a, const ImgArrayDraw *d);
