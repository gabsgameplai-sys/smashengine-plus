// ddraw.h — debug draw: immediate-mode 2D lines in world space (ported from slosh src/ddraw.c).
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
// Upload and draw the batch with this camera (orthographic: clip = (world - center) / half).
void ddraw_flush(Vec2 cam_center, Vec2 cam_half);
// The same through any view-projection (column-major, world -> clip): the lines lie in the z = 0
// plane, so a perspective camera (a game's match camera) draws them where the models stand.
void ddraw_flush_vp(const f32 view_proj[16]);

// --- shared with the backend half ---
#define DDRAW_MAX_VERTS 65536
typedef struct DDrawVert { f32 x, y; u32 rgba; } DDrawVert;
typedef struct DDrawBatch { bool ready; DDrawVert *cpu; s32 count; } DDrawBatch;
extern DDrawBatch g_ddraw;
bool ddraw_backend_init(void);
void ddraw_backend_shutdown(void);
void ddraw_backend_draw(const DDrawVert *v, s32 count, const f32 view_proj[16]);
// The two halves behind ddraw_backend_*: ddraw_gl.c, and (SM_GPU) ddraw_gpu.c. ddraw.c dispatches on the backend.
bool ddraw_gl_init(void);
void ddraw_gl_shutdown(void);
void ddraw_gl_draw(const DDrawVert *v, s32 count, const f32 view_proj[16]);
bool ddraw_gpu_init(void);
void ddraw_gpu_shutdown(void);
void ddraw_gpu_draw(const DDrawVert *v, s32 count, const f32 view_proj[16]);
extern const char *const ddraw_glsl;   // the shader body (VERTEX / FRAGMENT), for both backend halves
