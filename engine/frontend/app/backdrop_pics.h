// backdrop_pics.h — what the picture backdrops share (backdrop_mlg.c's rain, backdrop_dmca.c's vortex): loading a theme's pictures
// (<theme folder>/media/img/*.png, which tools/themes/*_import.py fill from the player's own files; nothing of them is in the repo),
// the hashing that makes a schedule a pure function of time, the Latin pattern that keeps neighbours from showing the same picture,
// a textured quad, and the full-screen fragment shader pass (SDL_GPU).
//
// Presentation only: render thread, a render pass open.
#pragma once
#include "mesh.h"
#include "sm_types.h"
#include "tri2d.h"

#define BDP_MAX 64   // pictures one backdrop holds (the rest of a folder is left out)

typedef struct BdPic {
    MeshImage *img;
    f32 aspect;    // width / height of one frame
    s32 cols, rows, frames;
    f32 fps;
} BdPic;

typedef struct BdPics {
    BdPic pic[BDP_MAX];
    s32 n;
} BdPics;

// Load every *.png of <themes root>/<folder>/media/img (sorted by name: the same order on every machine; the hit marker is left out) into p,
// then with `sheets` the looping frog sheet (frog_sheet.png + frog_sheet.txt). `tag` names the backdrop in the log. Missing folder or
// pictures: p->n stays 0 and the log says so.
void bdp_load(BdPics *p, const char *folder, const char *tag, bool sheets);
void bdp_free(BdPics *p);

u64 bdp_mix64(u64 z);                  // splitmix64's finaliser
f32 bdp_unit(u64 h, u32 field);        // a number in [0, 1) from a hash and a field
void bdp_pattern(s32 m, s32 *a, s32 *b);   // the Latin pattern's steps for m pictures: a, b, a + b and a - b nonzero mod m
void bdp_shuffle(s32 *p, s32 n, u64 seed);

// Six vertices (two triangles) for a quad whose corners (x, y in screen-height units, y up; clockwise from top left) are given, x
// squeezed into clip space by the aspect; uv {u0, v0, u1, v1}, mul the colour multiplier (the fourth value the opacity).
void bdp_emit(Tri2dVert *v, const f32 x[4], const f32 y[4], f32 aspect, const f32 uv[4], const f32 mul[4]);
// The same for a quad turned by ang round (cx, cy), half sizes hw x hh, `flip` scaling its width (a negative one mirrors).
void bdp_quad(Tri2dVert *v, f32 cx, f32 cy, f32 hw, f32 hh, f32 ang, f32 flip, f32 aspect, const f32 uv[4], const f32 mul[4]);
// A picture's frame as uv (sheets: the frame playing at time t, offset by a per-drop phase 0..1).
void bdp_frame_uv(const BdPic *pc, f64 t, f32 phase, f32 uv[4]);

// The full-screen fragment shader pass (SDL_GPU): GLSL made of BDP_GLSL_VERTEX and a FRAGMENT stage with `uniform vec4 u_p` (time,
// aspect, width, height) and `in vec2 v_p` (the clip position, y up).
#define BDP_GLSL_VERTEX \
    "#ifdef VERTEX\n" \
    "out vec2 v_p;\n" \
    "void main() {\n" \
    "  int i = gl_VertexID; vec2 c = vec2((i == 1 || i == 3) ? 1.0 : -1.0, (i >= 2) ? -1.0 : 1.0);\n" \
    "  v_p = c; gl_Position = vec4(c, 0.0, 1.0);\n" \
    "}\n" \
    "#endif\n"
#define BDP_TIME_WRAP 16384.0   // the shader's time (u_p.x) wraps here (4.5 hours: a once-only jump a viewer can wait for)
typedef struct BdShader BdShader;
BdShader *bdp_shader_create(const char *glsl, const char *name);   // NULL when there is no SDL_GPU or it doesn't compile
void bdp_shader_draw(BdShader *s, f64 t, f32 aspect, s32 w, s32 h);   // nothing without SDL_GPU (the caller paints a flat ground)
// The same with two more uniforms (`uniform vec4 u_c, u_d`, either may be NULL: left unset) for a shader that has them (the MLG sky camera).
void bdp_shader_draw_ex(BdShader *s, f64 t, f32 aspect, s32 w, s32 h, const f32 c[4], const f32 d[4]);
bool bdp_shader_ready(const BdShader *s);
void bdp_shader_destroy(BdShader *s);
