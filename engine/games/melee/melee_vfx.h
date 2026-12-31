// melee_vfx.h — Melee's visual effects, presentation side: the shared effects layer's adapter for
// Melee (engine/fx/vfx.h VfxGame). Render-side only (library meleefx, GPU-free: it fills the draw
// list and asks for GPU objects through VfxGpu); nothing here is sim state.
//
// What it plays, from the sim's events (melee_effect.h) and the fighter scripts' raw commands:
//   - effect ids through the game's dispatch (ef/efasync.c, efalt.c, efsync.c as data:
//     gen/melee_efx_table.h, tools/melee_efx_gen.py), each a model effect (an EF_EffectDesc of an
//     effect bank: a joint tree with its joint and material animations, imported frame by frame) or a
//     particle generator (melee_ptcl.h), at a position, on a fighter's joint or in its own SRT;
//   - the script GFX command (ftAction_80071028 -> ftCo_8009F834: the bone, offset, random range and
//     the per-id spawn kinds), footstep and landing dust (0x36 / 0x37), the sword trail (0x31,
//     ftafterimage.c), the hit pipeline's sparks per element (ftcoll.c spawnHitEffect);
//   - effect lifetimes, joint attachment (position, and rotation for a child), the owner's facing, the
//     per-effect update callbacks (efLib_Cb_*) that matter on screen, destruction at a motion change,
//     the particle joints of model effects (HSD_JObjSetSPtclCallback -> efLib_SpawnParticleEffect).
// Banks: EfCoData (bank 0) and each fighter's own (ftData_UnkBytePerCharacter), read through the
// game's file reads (melee_read_file).
#pragma once
#include "melee_ptcl.h"
#include "vfx.h"

typedef struct MeleeVfx MeleeVfx;

typedef struct MeleeVfxSetup {
    s32 fighter_kinds[8];     // FighterKind of each fighter in the match (-1 none)
    s32 nfighters;
    const char *stage;        // melee_stage.h name ("last"), NULL none
} MeleeVfxSetup;

// Load the banks (the disc must be open). NULL if the common bank can't be read.
MeleeVfx *melee_vfx_create(const MeleeVfxSetup *st, const VfxGpu *gpu);
// The adapter (self = the MeleeVfx; destroy frees it).
VfxGame melee_vfx_game(MeleeVfx *m);

// Stats and tests.
typedef struct MeleeVfxStats {
    u32 effects, models, particles, generators, trails;
    u32 spawned, unknown_ids, cancelled;
    u32 sparks, sparks_cancelled;   // hit sparks (MELEE_EV_HIT_SPARK) started and cancelled by rollback
    f32 load_ms;
} MeleeVfxStats;
MeleeVfxStats melee_vfx_stats(const MeleeVfx *m);
// The particle system (tests, tools).
MptSystem *melee_vfx_particles(MeleeVfx *m);
// The effect bank file of a bank number (efAsync_DatEntries; gfx id / 1000), NULL none (tests, tools).
const char *melee_vfx_bank_file(u32 bank);

// The asset browser's replay (research/assets.md): one effect played on its own clock, outside a match (presentation
// only; nothing reads a World). Drive it with the adapter's step and draw (melee_vfx_game) with a NULL World.
#define MELEE_VFX_STAGE_BANK 30   // a stage's own particle bank (gfx id / 1000; psInitDataBankLoad(0x1E, map_ptcl, map_texg))
enum { MELEE_VFX_PLAY_GFX, MELEE_VFX_PLAY_MODEL, MELEE_VFX_PLAY_GEN };
// Everything playing ended at once and the random streams back at their start: a replay from frame 0 draws the same
// numbers again (the banks stay loaded).
void melee_vfx_reset(MeleeVfx *m);
// A stage file's particle bank (Gr*.dat map_ptcl / map_texg) as bank 30, replacing any other stage's. False: it has none.
bool melee_vfx_load_stage_bank(MeleeVfx *m, const char *file);
// Spawn at a world position with no owner: an effect id through the game's dispatch (MELEE_VFX_PLAY_GFX; its float
// arguments neutral: facing right, scale 1), a bank's model descriptor (bank * 1000 + index) alone, or a generator by its
// id (bank * 1000 + index; efLib_CreateGenerator). Banks load on demand (a stage's: melee_vfx_load_stage_bank first).
bool melee_vfx_play(MeleeVfx *m, u32 what, u32 id, Vec3 pos);

// A posed fighter with no World: the select screen's live model and the baked portraits (app/vicfx_melee.c). Its motion's
// script commands run through the match's own code (the GFX command's bone, offset, random range and spawn kind, the sword
// trail), its effects ride its joints as they ride a match fighter's, and the adapter's step / draw run with a NULL World as
// the asset browser's replay does. Owner MELEE_VFX_PUPPET. Presentation only.
#define MELEE_VFX_PUPPET 0
#define MELEE_VFX_PUPPET_JOINTS 200   // (SM_MAX_BONES)
typedef struct MeleeVfxPuppet {
    s32 kind;                 // kMeleeFighters index
    f32 facing;               // +1 right, -1 left: the effects' facing arguments (efAsync_Spawn's)
    f32 scale;                // the root joint's scale (the owner-scaled effects): ftCo_DatAttrs.model_scaling, as in a match
    const RmMtx34 *joint;     // its joints' world matrices by the sim's joint index (fp->parts[], melee_joint_mtx's), Melee's units
    u32 njoints;
} MeleeVfxPuppet;
// The pose now: before each step and command (copied). NULL: none (its effects on joints end at the next step).
void melee_vfx_puppet(MeleeVfx *m, const MeleeVfxPuppet *p);
// One of its motion script's commands (the raw words): 0x0A GFX, 0x31 the sword trail. False: not one of them / no puppet.
bool melee_vfx_puppet_cmd(MeleeVfx *m, const u32 *wd, u32 n);
// Its motion changed: what the game ends then (ftCommon_8007DB24: the effects flagged "destroy on state change", the trail).
void melee_vfx_puppet_change(MeleeVfx *m);
