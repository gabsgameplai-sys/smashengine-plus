// melee_ptcl.h — Melee's particle system, render-side (the HSD particle library the game's effects run
// on): the effect banks' command lists and textures, generators (emitters) and particles running the
// banks' bytecode, and their display as billboards into the shared effects draw list (engine/fx).
//
// The spec is sysdolphin's particle library:
//   - banks: particle.c:psInitDataBankLoad / psInitDataBankLocate (a command bank of HSD_PSCmdList
//     entries indexed by gfx id, a texture bank of HSD_PSTexGroup, optionally a remap table);
//   - particles: particle.c:psGenerateParticle0 (creation), hsd_8039930C (the per-frame update: the
//     interpolators, the command interpreter, life, physics), hsd_8039CEAC (every list);
//   - generators: generator.c:hsd_8039F05C (creation from a command list), hsd_8039DAD4 (emission by
//     shape: disc, line, tornado, cone, rect, sphere), hsd_8039EE24 (every generator), hsd_8039D3AC
//     (removal), hsd_8039EFAC / hsd_8039F6CC (attached to a joint), hsd_8039D71C (the one-shot
//     "dynamic" attachment);
//   - transforms: psappsrt.c (a shared SRT a generator's particles live in);
//   - display: psdisp.c:psDispParticles (order, blending, alpha compare, z mode, textures),
//     psDispSub / psDispSubAppSRT (billboard quads, direction-aligned and trail quads, rotation),
//     psdisptev.c:psSetupTev (the colour combine).
// Our own structure (fixed pools, index lists, an explicit camera and joint resolver), the game's
// behaviour. Presentation only: its random numbers are its own (HSD_Randf's role), nothing here is sim
// state, and a particle is never re-simulated. Approximations (DESIGN §1.1, graphics tier 2): lighting
// (DispLighting) and fog are not applied; the texture "forms" (stage banks' custom shapes) draw as the
// square billboard; point and line particles draw as screen-sized quads.
#pragma once
#include "rmodel.h"
#include "sm_types.h"
#include "vfx_draw.h"

#define MPT_BANKS 65          // bank = gfx id / 1000 (0 common, fighters' banks, 30 the stage's)
#define MPT_LINKS 8           // particle lists (linkNo)
#define MPT_MAX_PTCL 4096
#define MPT_MAX_GEN 512
#define MPT_MAX_SRT 512
#define MPT_NONE 0xFFFFu

// A joint a generator or effect follows, resolved to a world matrix each frame by the owner
// (MptResolver). kind 0 = none.
typedef struct MptAnchor {
    u8 kind;                  // the owner's (Melee: a fighter's joint, an effect model's joint)
    u8 _pad;
    u16 joint;
    u32 id;                   // the owner's object id (an entity slot and its spawn serial, an effect)
} MptAnchor;
typedef bool (*MptResolver)(void *user, const MptAnchor *a, f32 out[3][4]);

typedef struct MptTexGroup {
    u32 num, fmt, tlutfmt, w, h;
    u16 palnum, palflag;
    const u8 *tex[64];        // big-endian image data per pose (NULL: none)
    const u8 *pal[64];        // palettes (indexed formats)
    u32 npal;
    u8 *rgba[64];             // decoded per pose (palette choice below), lazily
    s16 rgba_pal[64];
    u32 gpu[64];              // VfxGpu texture per pose
} MptTexGroup;

typedef struct MptBank {
    bool loaded;
    u8 *bytes;                // a copy of the bank's command and texture blocks (big-endian)
    u32 cmd_base, cmd_count;  // gfx ids [cmd_base, cmd_base + cmd_count)
    u32 *cmd;                 // offset of each HSD_PSCmdList in bytes (0 = none)
    u32 ntg;
    MptTexGroup *tg;
    const u32 *remap;         // the ref table (ptclref remap, NULL: none), native endian
    u32 nremap;
} MptBank;

typedef struct MptSrt {
    u16 next_free;
    u16 gen;                  // the generator it tracks (gp), MPT_NONE
    u16 used;                 // usedCount
    u8 status;                // 1 once (then still), 2 still
    u8 screen;                // xA2: particles live in camera axes at `translate`
    u16 idnum;
    u8 alive, _pad;
    Vec3 translate, rot, scale;
    f32 mmtx[3][4];           // HSD_MtxSRT(scale, rot, translate)
} MptSrt;

typedef struct MptGen {
    u16 next;                 // list order (MPT_NONE ends)
    u16 idnum;
    u8 alive, bank, link, texgroup;
    u16 type;
    u16 genlife, life;
    u32 kind;
    f32 random, count;
    MptAnchor anchor;         // the jobj (type 0x100)
    u8 dynamic;               // hsd_8039F6CC: take the anchor's frame once, then let go
    u8 srt_per_particle;      // efLib_Cb_PtclAppSRTHook: each particle copies the SRT at birth
    u16 srt;                  // MptSrt, MPT_NONE
    u32 cmd;                  // bytes offset of the command bytecode
    Vec3 pos, vel;
    f32 grav, fric, size, radius, angle;
    u32 nchild;
    f32 aux[13];
    u16 auxflag;
    u32 owner;                // the owner's handle (an effect instance), for cancel and fades
    s16 ent1;                 // the entity whose joint it is attached to, plus one (0: none): efLib_DestroyAll's walk of its jobjs
    u8 on_change;             // spawned with the script GFX command's destroy-on-motion-change flag
    Vec3 srt_off;             // added to the SRT's followed translation (efLib_Cb_AccumOffset_FromParams)
} MptGen;

typedef struct MptPtcl {
    u16 next;
    u16 idnum;
    u8 alive, bank, texgroup, pose, pal, loop, link, jofs;
    u32 kind;
    u16 size_n, prim_n, env_n, mat_n, amb_n, acmp_n, rot_n;
    u16 prim_rem, env_rem, mat_rem, amb_rem, acmp_rem;
    u16 wait, pc, mark, looppc, life;
    u8 prim[4], env[4], prim_t[4], env_t[4];
    u8 acmp_mode, acmp1, acmp2, acmp1_t, acmp2_t;
    u8 mat_rgb, mat_a, amb_rgb, amb_a, mat_rgb_t, mat_a_t, amb_rgb_t, amb_a_t;
    u8 _pad[2];
    Vec3 vel, pos;
    f32 grav, fric, size, rot, size_t, rot_t, trail;
    u32 cmd;                  // bytes offset of its bytecode (0 = none)
    u16 gen;                  // its generator (MPT_NONE)
    u16 srt;                  // MptSrt, MPT_NONE
    u32 owner;
    f32 fade;                 // cancel fade: 1 normal, falls to 0 then the particle goes
} MptPtcl;

typedef struct MptCamera {
    f32 view[3][4], inv_view[3][4], proj[7];
    Vec3 eye, up;
    bool set;
} MptCamera;

typedef struct MptSystem {
    MptBank bank[MPT_BANKS];
    MptPtcl p[MPT_MAX_PTCL];
    MptGen g[MPT_MAX_GEN];
    MptSrt srt[MPT_MAX_SRT];
    u16 head[MPT_LINKS];      // particle lists
    u16 pfree, gfree, sfree;
    u16 ghead;                // generator list
    u16 gnew;                 // generators whose dynamic attachment is pending (hsd_804D78F4)
    u32 nptcl, ngen, nsrt, peak_ptcl;
    u16 idcounter;            // hsd_8039D1EC
    u32 rng;
    Vec3 slot[8];             // the particle-driven joint slots (hsd_804D08E8): 0xBF writes, 0xB7/B8 aim
    u8 slot_set[8];
    MptCamera cam;
    MptResolver resolve;
    void *resolve_user;
    // the bank 0 command lists whose particles copy their generator's SRT (efLib_Cb_PtclAppSRTHook)
    u32 srt_hook_cmd[4];
    u32 dropped_ptcl, dropped_gen;
    // owners whose particles are not drawn this frame (they still run): an item its holder hides
    // (ftLib_IsItemVisible: Link's bomb and its fuse while he draws the bow), set each frame by the caller
    u32 hide_owner[4];
    u32 nhide_owner;
} MptSystem;

void mpt_init(MptSystem *s, MptResolver resolve, void *user);
// Every particle, generator and SRT gone, the id counter and the random stream back at their start; the banks stay (a
// replay from frame 0 that draws the same random numbers: the asset browser's, research/assets.md).
void mpt_reset(MptSystem *s);
// Free one bank (its decoded textures through gpu when it has functions), e.g. before loading another stage's.
void mpt_bank_free(MptSystem *s, u32 bank, const VfxGpu *gpu);
// Free every bank (their decoded textures through gpu when it has functions).
void mpt_free(MptSystem *s, const VfxGpu *gpu);
// Load a bank from an effect table's two blocks: `cmd` the command bank (its HSD_PSCmdList offsets
// relative to cmd), `tex` the texture bank, both inside `file` (the .dat's data block, big-endian).
// ref: particle.c:psInitDataBankLocate / psInitDataBankLoad. False if the blocks don't parse.
bool mpt_bank_load(MptSystem *s, u32 bank, const u8 *file, u32 file_len, u32 cmd, u32 tex);

// Generators (ref: generator.c). `link` the particle list, `bank`/`id` the command list. NULL if the
// id has none or the pools are full. The generator starts at the origin; set pos, the anchor, the SRT.
MptGen *mpt_gen_new(MptSystem *s, u32 link, u32 bank, u32 id);
// hsd_8039EFAC: attached to a joint (its position follows, emission turns with it unless an SRT).
MptGen *mpt_gen_attach(MptSystem *s, u32 link, u32 bank, u32 id, MptAnchor a);
// hsd_8039F6CC: attached to a joint for its first update only (the "dynamic" particle joints).
MptGen *mpt_gen_attach_once(MptSystem *s, u32 link, u32 bank, u32 id, MptAnchor a);
// psAddGeneratorAppSRT_begin: give the generator its own SRT (status 1 once, 0 every frame). NULL if full.
MptSrt *mpt_gen_add_srt(MptSystem *s, MptGen *g, u8 status);
static inline MptSrt *mpt_srt(MptSystem *s, u16 i) { return i == MPT_NONE ? NULL : &s->srt[i]; }
// Remove a generator now (hsd_8039D4DC).
void mpt_gen_kill(MptSystem *s, MptGen *g);
// Every generator and particle of an owner: cancel (fade its particles out over `frames` frames and
// stop its generators) or kill at once (frames 0).
void mpt_owner_fade(MptSystem *s, u32 owner, u32 frames);
// Stop an owner's generators (its particles live on): an effect that ended.
void mpt_owner_stop(MptSystem *s, u32 owner);
// efLib_DestroyAll(gobj) on the generators attached to an entity's joints (hsd_8039D688: each is freed, its
// particles live on). only_on_change: just those spawned with the destroy-on-change flag (a motion change).
void mpt_ent_destroy(MptSystem *s, s32 ent, bool only_on_change);

// One game frame: every particle list (hsd_8039CEAC), then every generator (hsd_8039EE24).
void mpt_step(MptSystem *s);
// Step only an owner's generators and particles (catching a late spawn up with its age).
void mpt_step_owner(MptSystem *s, u32 owner);
// The camera for emission (billboard generators) and display.
void mpt_set_camera(MptSystem *s, const VfxView *v);
// Draw every particle (psDispParticles order: per list, the TexEdge ones then the rest).
void mpt_draw(MptSystem *s, const VfxGpu *gpu, VfxDrawList *dl, f32 fb_scale);
