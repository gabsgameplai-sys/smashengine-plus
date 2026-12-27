// postfx.h — the match scene's bloom (research/ultimate/graphics.md "Bloom"; both backends).
//
// The game's glare (claim ult.post.bloom-chain, from the shaders of a Battlefield frame): its scene holds half the linear colour s; a bright pass at a
// quarter of the frame, one bilinear tap per texel, s / max(s) x max(max(s) - base / 2, 0) x rate x 2 (render_param.prc glare_param: base 0.925,
// rate 3 on almost every stage); four reductions (1/8 .. 1/64 of the frame, a 3 x 3 tent each); their sum weighted (0.32, 0.10, 0.20, 0.25) at the
// bright pass's size, clamped to 1 and raised to 2.2; added to the scene before the tone map. The power keeps it to a glow round the brightest
// areas: a sky just over the threshold adds a few percent, not a veil.
//
// Ours is a post pass over the picture the meshes drew (display-referred, the stage's LUT already applied: the game grades after the glare): decode
// to linear (gamma 2.2), the same chain in the game's units, added x 2, re-encoded. Switchable ($SM_BLOOM=0|1; the app's default per
// postfx_bloom_default), tunable ($SM_BLOOM_THRESH, _GAIN, _W1.._W4, _K the overall strength).
//   gl   the frame's framebuffer is copied (glBlitFramebuffer), the chain runs on RGBA16F targets, the composite draws into the framebuffer.
//   gpu  the swapchain can't be sampled, so the scene is drawn into the select screen's RGBA8 canvas (cssgpu.h), the chain runs, and the composite
//        draws canvas + bloom into the screen's pass (opened again with depth for the effects, which then see an empty depth buffer).
#pragma once
#include "sm_types.h"

// Is the bloom wanted this frame (the env, else `def`)?
bool postfx_bloom_wanted(bool def);
// A stage's own glare threshold and gain for the following frames (0: the defaults 0.925 / 3) and strength (< 0: 1).
extern f32 g_stage_bloom_thresh, g_stage_bloom_rate, g_stage_bloom_k;   // (set by models_draw_world_ult, defined in models.c so the tools that compile models.c alone link; thresh and rate 0, k < 0: the defaults; $SM_BLOOM_THRESH / _GAIN / _K still win)
// Before the scene's draws (the gpu backend: makes the canvas the target and clears it to r,g,b; false: no canvas, draw as usual and skip the end).
bool postfx_scene_begin(u32 w, u32 h, f32 r, f32 g, f32 b);
// SDL_GPU: start building the bloom's programs and pipelines on the shader workers now (the app's start), so the first match's scene never
// waits for them. Until they are ready postfx_scene_begin returns false (the scene drawn without the bloom). No-op on GL.
void postfx_prewarm(void);
// A screenshot run's way (true): the programs above waited for where they're first wanted, as before, so its pictures don't depend on the workers.
void postfx_set_sync(bool on);
// After them: the bloom and the picture into the screen. The screen's pass is open (with depth, loading) as it was before the begin.
void postfx_scene_end(u32 w, u32 h);
// Is the scene being drawn into a floating-point target this frame (between a true postfx_scene_begin and postfx_scene_end)? Then the mesh passes keep
// colour above 1 (MeshView.hdr). Default on; $SM_HDR=0 keeps the RGBA8 scene.
bool postfx_hdr_active(void);
// A grade over the composite (the MLG final blow: ui/mlgcine.h, app/mlgdirector.h): saturation, contrast, a tint, a white flash, and the bloom's
// scale (0: none; the grade makes the scene pass for any game). Set before postfx_scene_end each frame; NULL / off = the identity.
typedef struct PostGrade { bool on; f32 sat, contrast, tint[3], flash, bloom, rim; void *fpos, *spos; } PostGrade;   // rim: the red and green rim lights' strength; fpos / spos: the fighters' and the stage's eye positions (native textures, gpu backend)
void postfx_set_grade(const PostGrade *g);
bool postfx_grade_on(void);
// The grade's extension (the MLG stills' looks, app/mlg_stills.c), applied with the grade at postfx_scene_end and left set until it is cleared (NULL):
// split toning (the shadows multiplied by `shadow`, the highlights by `light`, blended by luminance), sharpening, a chromatic split (red and blue pushed
// apart along the radius, a fraction of it), a roll of the picture about its middle (radians; `aspect` its width / height) cropped in by `zoom` (>= 1), a vignette.
// `fighters` (> 0, the gpu backend only: it reads the scene's depth, which the background never writes): the bodies are graded apart from the background, with
// their own saturation `fsat`, gain `fgain` and the share `ftone` of the toning they take (0: their own colours). `dither`: noise of that many 1/255ths.
typedef struct PostGradeX { f32 shadow[3], light[3], sharpen, split, roll, aspect, zoom, vignette, fighters, fsat, fgain, ftone, dither; } PostGradeX;
#define POSTGRADE_X_IDENTITY { { 1.0F, 1.0F, 1.0F }, { 1.0F, 1.0F, 1.0F }, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F, 0.0F }
void postfx_set_grade_x(const PostGradeX *g);
