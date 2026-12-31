// ddraw.h — debug draw: immediate-mode 2D lines and filled shapes in world space (ported from slosh src/ddraw.c).
//
// Render-side only, never sim. One CPU batch per frame, one upload and one draw. Coordinates
// are canonical world units (GameModule.unit_scale applied by the caller); the camera maps them
// to clip space as clip = (world - center) / half, or through a view-projection (ddraw_flush_vp).
//
// Split like slosh: ddraw.c is the backend-independent half (the batch and the geometry that
// fills it), ddraw_gl.c the GPU half.
#pragma once
#include "sm_types.h"

static inline u32 dd_rgba(u8 r, u8 g, u8 b, u8 a) { return (u32)r | ((u32)g << 8) | ((u32)b << 16) | ((u32)a << 24); }

bool ddraw_init(void);
void ddraw_shutdown(void);

void ddraw_begin(void);
void ddraw_line(Vec2 a, Vec2 b, u32 rgba);
void ddraw_circle(Vec2 c, f32 r, int segments, u32 rgba);
void ddraw_capsule(Vec2 a, Vec2 b, f32 r, int segments, u32 rgba);
void ddraw_cross(Vec2 c, f32 r, u32 rgba);
void ddraw_box(f32 left, f32 bottom, f32 right, f32 top, u32 rgba);
void ddraw_arrow(Vec2 from, Vec2 to, f32 head, u32 rgba);
// Filled shapes (the hitbox display: debug_world.h debug_draw_boxes): a see-through fill inside a thin brighter outline, as
// triangles the flush draws before the lines, in the order they were added (later over earlier). A capsule's fill and outline
// don't overlap and its triangles don't either, so each shape blends once (no darker seams). The outline's width is in pixels of
// the camera that will flush the batch: ddraw_set_pixel gives its world units per pixel (ddraw_vp_pixel, or 2 * half.y / height).
void ddraw_set_pixel(f32 world_per_px);
f32 ddraw_vp_pixel(const f32 view_proj[16], Vec2 at, u32 fb_h);   // world units per pixel at `at` (z = 0) through view_proj
void ddraw_fill_capsule(Vec2 a, Vec2 b, f32 r, u32 fill, u32 outline, f32 outline_px);   // a == b: a disc; outline 0: none
void ddraw_fill_tri(Vec2 a, Vec2 b, Vec2 c, u32 rgba);
// A convex polygon, counter-clockwise (at most 32 points): the fill, then its outline inside its edges.
void ddraw_fill_poly(const Vec2 *p, int n, u32 fill, u32 outline, f32 outline_px);
// Upload and draw the batch with this camera (orthographic: clip = (world - center) / half).
void ddraw_flush(Vec2 cam_center, Vec2 cam_half);
// The same through any view-projection (column-major, world -> clip): the lines lie in the z = 0
// plane, so a perspective camera (a game's match camera) draws them where the models stand.
void ddraw_flush_vp(const f32 view_proj[16]);

// --- shared with the backend half ---
#define DDRAW_MAX_VERTS 65536
#define DDRAW_MAX_TRI_VERTS 196608   // (the filled shapes: four Ultimate fighters' hurtboxes, hitboxes and shields fit many times over)
typedef struct DDrawVert { f32 x, y; u32 rgba; } DDrawVert;
typedef struct DDrawBatch { bool ready; DDrawVert *cpu; s32 count; DDrawVert *tri; s32 ntri; f32 px; } DDrawBatch;
extern DDrawBatch g_ddraw;
bool ddraw_backend_init(void);
void ddraw_backend_shutdown(void);
void ddraw_backend_draw(const DDrawVert *v, s32 count, const f32 view_proj[16], bool tris);   // tris: a triangle list, else lines
// The two halves behind ddraw_backend_*: ddraw_gl.c, and (SM_GPU) ddraw_gpu.c. ddraw.c dispatches on the backend.
bool ddraw_gl_init(void);
void ddraw_gl_shutdown(void);
void ddraw_gl_draw(const DDrawVert *v, s32 count, const f32 view_proj[16], bool tris);
bool ddraw_gpu_init(void);
void ddraw_gpu_shutdown(void);
void ddraw_gpu_draw(const DDrawVert *v, s32 count, const f32 view_proj[16], bool tris);
extern const char *const ddraw_glsl;   // the shader body (VERTEX / FRAGMENT), for both backend halves
