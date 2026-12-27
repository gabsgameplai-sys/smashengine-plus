// brawl_ptcl.h — Brawl's particle system, presentation side: NW4R's "ef" library running on the REFF emitters of
// brawl_reff.h. Emitters make particles; a particle lives `life` ticks and its colours, size, scale, rotation,
// texture and velocity follow the emitter resource's animation curves; an emitter's curves can create child
// particles and emitters; the particles draw as billboards, direction-aligned quads or free quads into the shared
// effects draw list (engine/fx/vfx_draw.h).
//
// The spec is doldecomp/ogws nw4r/ef (ef_effect.cpp Calc, ef_emitter.cpp, ef_particlemanager.cpp, ef_particle.cpp,
// the emform/ shapes, drawstrategy/) for the structure and Brawl's own build of the library for the animation
// curves, fields and directional quads, lifted with tools/brawl_lift.py (nw4r::ef::AnimCurveExecute*, ParticleManager::Calc,
// DrawDirectional*). Claims brawl.fx.*. Our own structure (fixed pools, index lists), the library's behaviour.
// Presentation only: its random numbers are its own, nothing here is sim state, and a particle is never
// re-simulated. Approximations are listed under the divergence brawl.art.effects-partial.
#pragma once
#include "brawl_reff.h"
#include "vfx_draw.h"

typedef struct BpSys BpSys;
typedef s32 BpFx;              // an effect: generation << 16 | slot; -1 none

BpSys *bp_create(void);
void bp_destroy(BpSys *s);

// Start the effect whose root emitter is emitter `em` of `file` at root matrix `root` (3x4, translation in column 3:
// the effect's placement, scale included). `seed` makes the random choices; `age` ticks are simulated at once
// (an effect started for a tick the display has passed). -1 when the pools are full.
BpFx bp_spawn(BpSys *s, const BrfFile *file, s32 em, const f32 root[3][4], u32 seed, u32 age);
// Add another root emitter to the effect, placed with it (an effect model's RE3D emitters on its root node). False when the pools are full.
bool bp_add_emitter(BpSys *s, BpFx fx, const BrfFile *file, s32 em);
// Move the effect (an attached one follows its bone).
void bp_set_root(BpSys *s, BpFx fx, const f32 root[3][4]);
// End it: its emitters stop; its particles live out their lives, or go at once with `now`.
void bp_set_hidden(BpSys *s, BpFx fx, bool hidden);   // keep stepping, draw nothing
void bp_set_paused(BpSys *s, BpFx fx, bool paused);   // skip the effect's steps (an owner in hitlag)
void bp_kill(BpSys *s, BpFx fx, bool now);
bool bp_alive(const BpSys *s, BpFx fx);
bool bp_endless(const BpSys *s, BpFx fx);   // an emitter of it never ends by itself
// One 60 Hz tick of every effect. `inv_view` is the camera (eye -> world, 3x4) the billboard-aligned emitters face.
void bp_step(BpSys *s, const f32 inv_view[3][4]);
// Draw every effect into dl. `tex_gpu(user, file, tex index)` gives the texture's renderer handle (0: don't draw it).
typedef u32 (*BpTexFn)(void *user, const BrfFile *file, u32 tex);
void bp_draw(BpSys *s, const VfxView *view, VfxDrawList *dl, BpTexFn tex_gpu, void *user);
u32 bp_live(const BpSys *s);        // effects alive
u32 bp_particles(const BpSys *s);   // particles alive
