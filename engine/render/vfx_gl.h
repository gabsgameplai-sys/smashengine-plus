// vfx_gl.h — the visual effects' pass (engine/fx/vfx_draw.h), GL 3.3 core / GLES 3.0: drawn after the
// opaque scene, in the draw list's order. Particles and trails are triangles with two colours per
// vertex (the colour is mix(env, prim, texture)), under per-batch blending (alpha or additive), a
// GX-style alpha test, depth testing and optional depth writes; model effects go through the mesh
// pass (mesh.h) with their tint.
//
// The shared render hook this adds is just this pass and its GPU objects (VfxGpu): nothing in the
// model pass changes.
#pragma once
#include "mesh.h"
#include "vfx_draw.h"

bool vfx_gl_init(void);
void vfx_gl_shutdown(void);
// The GPU side the effect adapters create textures and models through.
VfxGpu vfx_gl_gpu(void);
// Draw the list with the camera. Model effects take a neutral light, or with VFX_MODEL_FIGHTER_LIGHT their game's
// fighter lights from `fighter_lights` (VFX_LIGHT_GAMES entries by GameId; NULL, or a NULL entry: neutral).
// Leaves depth writes on, blending off and no program bound.
// Whether the bound draw framebuffer is a float (HDR) one: VfxState.lin ops then blend in linear light (vfx_draw.h). Off by default.
void vfx_gl_target_float(bool is_float);
void vfx_gl_draw(const VfxDrawList *dl, const VfxView *v, const MeshView *const *fighter_lights);
