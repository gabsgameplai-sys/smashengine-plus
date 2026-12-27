// ssb64_ptcl.h — SSB64's particle system, render-side: the lbParticle library the game's effects run on
// (the ROM's particle banks: script banks .scb and texture banks .txb), generators and particles running
// the banks' bytecode, the shared transforms (LBTransform) effects move them with, and their display as
// screen-facing quads into the shared effects draw list (engine/fx/vfx_draw.h).
//
// The spec is the decomp's lbparticle.c (ref: ssb64 src/lb/lbparticle.c):
//   - banks: lbParticleSetupBankID (the .scb's script offsets and the .txb's textures, file-relative),
//     loaded from the ROM ranges efParticleGetLoadBankID DMAs (PARTICLE_BANK_DISCOVERIES.md §1-3);
//   - particles: lbParticleMakeStruct / MakeChildScriptID / MakeScriptID / MakePosVel / MakeParam, the
//     per-frame interpreter lbParticleUpdateStruct (opcodes 0x80-0xFF, the colour and size ramps, life,
//     gravity, friction, the vortex motion), lbParticleStructFuncRun (the 16 lists, in order);
//   - generators: lbParticleMakeGenerator, lbParticleGeneratorFuncRun (kinds 0/3/4 cone, 1 line, 2 vortex),
//     lbParticleGetPosVelDObj (a generator following a joint: SsbPtclResolve here);
//   - transforms: lbParticleGetTransform / AddTransformFor* / EjectTransform (users count, proc_dead);
//   - removal: lbParticleEjectStruct, EjectGenerator, EjectStructID (by generator id), Pause/ResumeAllID;
//   - display: lbParticleDrawTextures (the transform's TraRotRpyRSca matrix, the quad's size from the
//     projection's column magnitudes, mirroring when the matrix flips x or y, MASKS/MASKT mirrored
//     repeat, the combine modes for ENVCOLOR / NOISE / the default modulate, the alpha threshold
//     (ALPHABLEND: env alpha, else 8) or dither) and efDisplay's render modes (CLD: alpha blend, no depth).
// Our own structure (fixed pools indexed by u16, an explicit camera, a joint resolver, a presentation
// RNG), the game's behaviour. Presentation only: nothing here is sim state; its random numbers are its
// own (the game draws syUtilsRandFloat, which is the gameplay RNG there: DESIGN §2.1, never ours).
// Units: SSB64's (the adapter's camera is in them, vfx.h).
#pragma once
#include "sm_types.h"
#include "vfx_draw.h"

#define SPT_BANKS 8                 // LBPARTICLE_BANKS_NUM_MAX
#define SPT_LINKS 16                // the particle lists (bank_id >> 3)
#define SPT_MAX_PTCL 448            // efParticleInitAll allocates 112, 24, 80; we keep 4x the game's
#define SPT_MAX_GEN 96              // pools so four players' worth of effects aren't dropped (the game's
#define SPT_MAX_XF 320              // limits are a console budget, not a rule)
#define SPT_NONE 0xFFFFu
#define SPT_ATTACH_SLOTS 8          // LBPARTICLE_ATTACH_DOBJ_NUM_MAX

// Particle and generator flags (LBPARTICLE_FLAG_*, src/lb/lbdef.h)
enum {
    SPT_F_GRAVITY = 0x1, SPT_F_FRICTION = 0x2, SPT_F_VORTEX = 0x4, SPT_F_SHAREDPAL = 0x10, SPT_F_MASKS = 0x20,
    SPT_F_MASKT = 0x40, SPT_F_ENVCOLOR = 0x80, SPT_F_NOISE = 0x100, SPT_F_ALPHABLEND = 0x200, SPT_F_DITHER = 0x400,
    SPT_F_PAUSE = 0x800, SPT_F_ATTACH = 0x8000,
};
#define SPT_GENLINK(link) (((link) + 1) * 8)   // LBPARTICLE_MASK_GENLINK: OR into a bank id
enum { SPT_XF_DEFAULT = 0, SPT_XF_READY = 1, SPT_XF_FINISHED = 2 };   // nLBTransformStatus*

typedef struct SptTexture {
    u32 count, fmt, siz, w, h, flags;
    u32 img[32], pal[32];           // byte offsets of each frame's image and palette in the bank's .txb
    u32 npal;
    u32 gpu[32][2];                 // VfxGpu texture per frame (x palette choice: [0] own, [1] shared), lazily
} SptTexture;

typedef struct SptBank {
    bool loaded;
    u8 *scb, *txb;                  // copies of the two files (big-endian)
    u32 scb_len, txb_len;
    u32 nscripts, ntex;
    u32 *script;                    // byte offset of each LBScript in scb
    SptTexture *tex;
} SptBank;

// LBTransform
typedef struct SptXf {
    u16 next;
    u8 status, alive;
    u16 users;
    u16 generator_id;
    Vec3 translate, rotate, scale;
    f32 affine[3][4];               // TraRotRpyRSca, rows = output axes (m[r][3] the translation)
    u32 tag;                        // the owner's (the adapter's effect instance), passed to on_dead
} SptXf;

// LBGenerator
typedef struct SptGen {
    u16 next;
    u16 generator_id;
    u16 flags;
    u8 kind, bank_id, alive, fresh;   // fresh: made outside a step (its first run is the next step's)
    u16 texture_id, particle_lifetime, generator_lifetime;
    u32 bytecode;                   // byte offset of the script's bytecode in its bank's scb
    Vec3 pos, vel;
    f32 gravity, friction, size, spread, angle, update_rate, frame;   // spread/angle: unk_gn_0x38 / 0x3C
    u32 anchor;                     // a joint it follows (gn->dobj), 0 none: resolved through SsbPtclResolve
    u16 xf;                         // SptXf, SPT_NONE
    union {
        struct { f32 base, target; } rotate;
        Vec3 move;
        struct { f32 f; u16 lifetime; } vortex;
    } v;
} SptGen;

// LBParticle
typedef struct SptPtcl {
    u16 next;
    u16 generator_id;
    u16 flags;
    u8 bank_id, loop_count, texture_id, frame_id, alive, fresh;   // fresh: as SptGen's
    u16 bytecode_timer, size_target_length, primcolor_target_length, envcolor_target_length;
    u32 bytecode;                   // byte offset in the bank's scb, 0 none
    u16 bytecode_csr, return_ptr, loop_ptr, lifetime;
    Vec3 pos, vel;
    f32 gravity, friction, size, size_target;
    u8 prim[4], prim_target[4], env[4], env_target[4];
    u16 gn;                         // SptGen, SPT_NONE
    u16 xf;                         // SptXf, SPT_NONE
    f32 fade;                       // a cancelled effect's fade: 1, falling to 0, then it goes (ours)
    f32 fade_step;                  // per frame (0: not fading)
} SptPtcl;

// A generator's joint (gn->dobj): its world matrix now (rows = output axes, m[r][3] the translation, in
// SSB64 units). False: the joint is gone (the generator keeps its last position).
typedef bool (*SptResolve)(void *user, u32 anchor, f32 out[3][4]);
// A transform's proc_dead (its last user went): the owner's callback with the transform's tag and its
// final translate (efManagerDamageNormalHeavyProcDead spawns the light spark there).
typedef void (*SptDead)(void *user, u32 tag, Vec3 translate);

typedef struct SptSystem {
    SptBank bank[SPT_BANKS];
    SptPtcl p[SPT_MAX_PTCL];
    SptGen g[SPT_MAX_GEN];
    SptXf xf[SPT_MAX_XF];
    u16 head[SPT_LINKS];            // sLBParticleStructsAllocLinks
    u16 ghead;                      // sLBParticleGeneratorsQueued
    u16 glast;                      // sLBParticleGeneratorsLastProcessed (the generator run's cursor)
    u8 in_step;                     // spt_step is running
    u16 pfree, gfree, xfree;
    u16 generator_id;               // dLBParticleCurrentGeneratorID
    u32 nptcl, ngen, nxf;
    u32 peak_ptcl, peak_gen, peak_xf;
    u32 frames;                     // spt_step calls (the noise colour's seed)
    u32 rng;
    Vec3 attach[SPT_ATTACH_SLOTS];  // sLBParticleAttachDObjs' translations (SETDISTVEL reads, SETATTACHID writes)
    u8 attach_set[SPT_ATTACH_SLOTS];
    SptResolve resolve;
    SptDead on_dead;
    void *user;
    u32 dropped_ptcl, dropped_gen, dropped_xf;
} SptSystem;

void spt_init(SptSystem *s, SptResolve resolve, SptDead on_dead, void *user);
// Free every bank and its textures (through gpu when it has functions).
void spt_free(SptSystem *s, const VfxGpu *gpu);
// lbParticleSetupBankID from a .scb and a .txb as the ROM holds them (copied). False if they don't parse.
bool spt_bank_load(SptSystem *s, u32 bank, const u8 *scb, u32 scb_len, const u8 *txb, u32 txb_len);
// The ROM ranges of the particle banks the game loads (efcommon, the per-fighter ones, itcommon, the
// stages'; ref: smashbrothers.us.yaml, symbols/linker_constants.txt *_scb/_txb ROM_START/END).
typedef struct SptBankRom { const char *name; u32 scb, scb_end, txb, txb_end; } SptBankRom;
extern const SptBankRom kSptBankRom[];
extern const u32 kSptBankRomCount;
enum { SPT_ROM_EFCOMMON = 0, SPT_ROM_ITCOMMON = 4 };      // index of efcommon in kSptBankRom (bank 0 in a match: efDisplayInitAll)
// Load bank `bank` from the open ROM's range kSptBankRom[rom_index] (ssb64_rom_read).
bool spt_bank_load_rom(SptSystem *s, u32 bank, u32 rom_index);

// Particles. `bank_id` may carry SPT_GENLINK bits (the list); NULL when the script doesn't exist or the
// pool is full.
SptPtcl *spt_make_script(SptSystem *s, u32 bank_id, u32 script_id);          // lbParticleMakeScriptID
SptPtcl *spt_make_common(SptSystem *s, u32 bank_id, u32 script_id);          // lbParticleMakeCommon
SptPtcl *spt_make_posvel(SptSystem *s, u32 bank_id, u32 script_id, Vec3 pos, Vec3 vel);   // lbParticleMakePosVel
// LBParticleProcessStruct: one update now (it may die: then the returned value is false).
bool spt_process(SptSystem *s, SptPtcl *p);
void spt_eject(SptSystem *s, SptPtcl *p);                                    // lbParticleEjectStruct
// Generators (lbParticleMakeGenerator: NULL if none or full) and their removal.
SptGen *spt_make_generator(SptSystem *s, u32 bank_id, u32 script_id);
void spt_eject_generator(SptSystem *s, SptGen *g);
// Transforms (lbParticleAddTransformForStruct / ForGenerator): NULL if the pool is full.
SptXf *spt_xf_for_ptcl(SptSystem *s, SptPtcl *p, u8 status);
SptXf *spt_xf_for_gen(SptSystem *s, SptGen *g, u8 status);
static inline SptXf *spt_xf(SptSystem *s, u16 i) { return i == SPT_NONE ? NULL : &s->xf[i]; }
// lbParticleEjectStructID: every particle and generator of a generator id (in list `link`).
void spt_eject_id(SptSystem *s, u16 generator_id, u32 link);
// Ours: fade every particle of a generator id out over `frames` (and stop its generators): a cancelled effect.
void spt_fade_id(SptSystem *s, u16 generator_id, u32 frames);
u32 spt_count_id(const SptSystem *s, u16 generator_id);

// One game frame: the particle lists (lbParticleStructFuncRun) then the generators
// (lbParticleGeneratorFuncRun).
void spt_step(SptSystem *s);
// Draw every particle (lbParticleDrawTextures, lists in order) with the camera `v` (SSB64 units).
void spt_draw(SptSystem *s, const VfxGpu *gpu, const VfxView *v, VfxDrawList *dl);
// A texture frame decoded to RGBA8 (malloc'd; tests and tools). `shared`: the particle's SHAREDPAL.
u8 *spt_decode_texture(const SptSystem *s, u32 bank, u32 tex, u32 frame, bool shared, u32 *w, u32 *h);
// The presentation RNG (syUtilsRandFloat's role): [0, 1).
f32 spt_randf(SptSystem *s);
