// brawl_vfx.h — Brawl's special-move effects over the shared effects layer (engine/fx/vfx.h): the scripts' graphic-effect
// commands (PSA 11 xx: brawl_fxevent.h) start an effect from the fighter's ef_<name>.pac (or effect/ef_common.pac), found
// through the EFLS table; the effect's emitters and particles run on the display clock (brawl_ptcl.h) at the bone the
// command names, and the layer's rollback bookkeeping confirms, restarts or cancels them.
//
// Presentation only: it reads the World on display (a fighter's bones) and writes nothing in it. Divergence
// brawl.art.effects-partial lists what isn't drawn.
#pragma once
#include "vfx.h"

typedef struct BrawlVfx BrawlVfx;

typedef struct BrawlVfxSetup {
    s32 fighter_kinds[8];   // the match's Brawl fighters' ftKinds
    s32 nfighters;
} BrawlVfxSetup;

typedef struct BrawlVfxStats {
    u32 spawned, cancelled, started, unknown, peak_ptcl;
    f32 load_ms;
} BrawlVfxStats;

// Load the effect files of the fighters (and ef_common) and make the adapter; NULL when the disc isn't there.
BrawlVfx *brawl_vfx_create(const BrawlVfxSetup *st, const VfxGpu *gpu);
VfxGame brawl_vfx_game(BrawlVfx *b);
BrawlVfxStats brawl_vfx_stats(const BrawlVfx *b);

// A debug trace of the instances (brawlsim --fx-life-out, tools/fxdiff.py's lifetime section): a row when an instance starts ("new") and
// when it ends ("end", `why`: done = particles and model finished, terminate, cancel, entity, status, destroy) or is still running at the
// end of the run ("alive"). `age` is the display ticks since it started (the adapter's step count).
typedef struct BrawlVfxTraceRow {
    const char *what, *why;
    u32 gid;
    s32 ent;
    u32 age;
    bool ptcl_alive, model, follow, world;
    s32 bone;
    f32 pos[3], rot[3], scale;   // the placement (rotation in degrees)
    u32 mframe, mlife;
    // a weapon trail's step (what "trail"): its id, fade, and the samples newest first as 6 floats each (two edge points)
    const f32 *pts;
    u32 npts, tid;
    f32 fade;
} BrawlVfxTraceRow;
typedef void (*BrawlVfxTraceFn)(void *user, const BrawlVfxTraceRow *row);
void brawl_vfx_set_trace(BrawlVfx *b, BrawlVfxTraceFn fn, void *user);
void brawl_vfx_trace_live(BrawlVfx *b);   // an "alive" row per running instance

// The asset browser's replay (app/asset_brawl_fx.c; research/assets.md Brawl "Replay"): EFLS entry `idx` of an effect bank started alone,
// placed in the world at `pos` with no owner (facing right, scale 1, as a hit's spark is), its emitters and model then run by the adapter's
// step with no World (VfxGame.step(self, NULL)). `file` is a graphic file number (0 ef_common, ftKind + 1, 0xB2, 0x103), or -1 for the
// effect ARC at `path` under files/ (loaded into a slot of its own; asking for another path drops it). `view` is the camera the billboards
// face until the next draw. False when nothing of the entry could start. brawl_vfx_reset ends every instance at once and puts the particle
// system's random stream back at its start, so the steps from a play are the same every time. Presentation only, nothing of a match's.
bool brawl_vfx_play(BrawlVfx *b, s32 file, const char *path, u32 idx, const f32 pos[3], const VfxView *view);
void brawl_vfx_reset(BrawlVfx *b);
void brawl_vfx_live(const BrawlVfx *b, u32 *particles, u32 *instances, u32 *models);   // particles, instances and drawn models alive now

// A posed fighter with no World: the select screen's live model and the baked portraits (app/vicfx_brawl.c). Its motion script's graphic
// commands arrive as the sim events they leave (brawl_fxevent.h: 0x1100 .. 0x111C, 0x1115, the Sword Glow's 0x1103 / 0x1104 / 0x1105) and run
// through the match's own spawn (v_spawn: the follow and placement rules, the random offsets, the trails); its effects ride its nodes as they
// ride a match fighter's, and the adapter's step / draw run with a NULL World. Entity BRAWL_VFX_PUPPET. Presentation only.
#define BRAWL_VFX_PUPPET (-2)
typedef struct BrawlVfxPuppet {
    s32 kind;                    // ftKind (its effects are file kind + 1)
    const f32 (*node)[3][4];     // its model nodes' world matrices (rows, Brawl's units, the match's frame), the script node ids resolved
    u32 nnodes;
} BrawlVfxPuppet;
// The pose now: before each step and event (copied). NULL: none (its effects on nodes end at the next step).
void brawl_vfx_puppet(BrawlVfx *b, const BrawlVfxPuppet *p);
// One event of its motion script (kind, args as the sim emits them; BGFX_BONE a model node). False: not an effect event / no puppet.
bool brawl_vfx_puppet_event(BrawlVfx *b, u32 kind, const u32 *args, u32 nargs);
// Its motion changed: what ends at a status change (the effects and trails asked to end with the action).
void brawl_vfx_puppet_change(BrawlVfx *b);
// The camera the billboards face at the next steps (a draw sets it too): the puppet's fast-forward steps before its first draw.
void brawl_vfx_set_view(BrawlVfx *b, const VfxView *view);
