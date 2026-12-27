// ssb64_vfx.h — SSB64's visual effects, presentation side: the shared effects layer's adapter for SSB64
// (engine/fx/vfx.h VfxGame). Render-side only (library ssb64fx, GPU-free: it fills the draw list and asks
// for GPU objects through VfxGpu); nothing here is sim state.
//
// What it plays, from the sim's events (ssb64_effect.h): the effect manager's effects (ref: ssb64
// src/ef/efmanager.c efManager*MakeEffect), each a particle script of the ROM's banks (ssb64_ptcl.h) moved
// by its own update (the efManager*ProcUpdate functions) or a model effect (an EFDesc: a DObj tree of
// the effect files with its joint and material animations, gen/ssb64_efx_table.h), at a position, or
// on a fighter's joint (reading the World on display); the motion scripts' effect events through
// ftParamMakeEffect's dispatch; the hit pipeline's sparks by element; clanks and shield hits (SetOff);
// the shield bubble, the KO blast, and the fighters' move effects the decomp's status code makes.
#pragma once
#include "ssb64_ptcl.h"
#include "vfx.h"

typedef struct Ssb64Vfx Ssb64Vfx;

typedef struct Ssb64VfxSetup {
    s32 fighter_kinds[8];     // nFTKind of each SSB64 fighter in the match (-1 none)
    s32 nfighters;
    s32 gkind;                // the stage's ground kind when it is SSB64's (-1 another game's)
} Ssb64VfxSetup;

// Load the banks and effect files (the ROM must be open). NULL if the common bank can't be read.
Ssb64Vfx *ssb64_vfx_create(const Ssb64VfxSetup *st, const VfxGpu *gpu);
// The adapter (self = the Ssb64Vfx; destroy frees it).
VfxGame ssb64_vfx_game(Ssb64Vfx *m);
// The house effects' kinds (vfx_house.h VFXH_EV_*, as a mask of 1 << (kind - VFXH_EV_HIT)) this adapter
// plays itself for SSB64's fighters: the house leaves those out for them.
u32 ssb64_vfx_house_covered(void);
// The skeleton model fighter entity `ent`'s colour animation shows now (GMColAnim.skeleton_id: 0 none, 1..3 the electric shock's).
u32 ssb64_vfx_skeleton_id(const Ssb64Vfx *m, const World *w, s32 ent);

typedef struct Ssb64VfxStats {
    u32 spawned, cancelled, unknown;   // events started, cancelled by rollback, kinds not played
    u32 particles, models, live;       // particles / model effects started; live instances now
    u32 peak_ptcl, peak_quads;
    f32 load_ms;
} Ssb64VfxStats;
Ssb64VfxStats ssb64_vfx_stats(const Ssb64Vfx *m);

// The puppet: a fighter with no World (the character select's and results screen's demo fighter: the victory effects'
// backend, engine/frontend/app/vicfx_ssb64.c). Its posed joints stand in for a match fighter's, owner SSB64_VFX_PUPPET,
// and its demo motion's script commands go through the same ftParamMakeEffect dispatch a match fighter's do (no
// FTAttributes read: the item light joint and the effect joints are joint 0, the size 1). Drive it with the adapter's
// step (World NULL) and draw.
#define SSB64_VFX_PUPPET (-2)
typedef struct Ssb64VfxPuppet {
    s32 kind;                 // nFTKind
    s32 lr;                   // its facing (+1 right)
    const Mat43 *joint;       // the joints' world matrices (the sim's joint order, SSB64 units), [njoints]
    u32 njoints;
} Ssb64VfxPuppet;
void ssb64_vfx_puppet(Ssb64Vfx *m, const Ssb64VfxPuppet *p);       // its pose now (copied)
// A motion script command's words (op << 26 first): MakeEffect / MakeEffectItemHold (38 / 39, four words) made on it.
void ssb64_vfx_puppet_cmd(Ssb64Vfx *m, const u32 *words, u32 n);
void ssb64_vfx_puppet_change(Ssb64Vfx *m);                          // a status change (ftMainSetStatus): its attached effects end
void ssb64_vfx_reset(Ssb64Vfx *m);                                  // everything off, the random stream as created
SptSystem *ssb64_vfx_particles(Ssb64Vfx *m);
// Tests: build every effect manager desc's template whose file is loaded (all of them when the setup names all
// twelve fighters), counting those that build and their parts' triangles; and the colour animations read from
// the ROM (scripts present).
typedef struct Ssb64VfxCheck { u32 descs, built, failed, tris, colanims, files; u64 built_mask, model_mask; } Ssb64VfxCheck;
Ssb64VfxCheck ssb64_vfx_check(Ssb64Vfx *m);
