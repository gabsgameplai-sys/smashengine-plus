// ssb64_vfx.c — SSB64's visual effects, presentation side (see ssb64_vfx.h).
//
// Structure, following the decomp's effect manager (ref: ssb64 src/ef/efmanager.c):
//   - an event (ssb64_effect.h) becomes an *instance* (one FxInst of the rollback queue, its handle in
//     FxInst.user), which owns what the efManager*MakeEffect it names made: particle effects (an
//     LBTransform-driven particle with its EFStruct update, Pfx below), particles and generators without
//     an update (tracked by generator id for a cancel), and model effects (an EFDesc's DObj tree, Mfx);
//   - the particle system is ssb64_ptcl.h with the ROM's efcommon bank as bank 0 (efDisplayInitAll);
//   - model effects: the EFDesc table is generated from the decomp (gen/ssb64_efx_table.h); each desc's
//     DObjs, MObjs and AObjEvent32 streams come from the effect files loaded at create, the display lists
//     run through the GBI interpreter (ssb64_gbi.h) once per DObj and material state, and every frame the
//     triangles are posed and coloured on the CPU into the shared draw list (the N64 combiner reduced to
//     the draw list's mix(env, prim, texture) per vertex: exact when the combine is affine in TEXEL0,
//     which every effect material we draw is; the live primitive and environment colours, the material
//     streams' colour tracks, come in at that point);
//   - motion-script and colour-animation effects go through ftParamMakeEffect's dispatch (ref:
//     src/ft/ftparam.c), placed from the World the step left (the joint's matrix) — the colour animations
//     themselves run here, read from overlay 2's data in the ROM (src/gm/gmcolscripts.c).
// Effects live on the display clock (vfx.h). The game's random numbers for its effects are drawn from
// the particle system's presentation RNG (spt_randf), never the sim's.
#include "ssb64_vfx.h"
#include "rm_png.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gen/ssb64_data.h"
#include "gen/ssb64_efx_table.h"
#include "gen/ssb64_render_data.h"
#include "sm_lock.h"
#include "ssb64_aobj.h"
#include "ssb64_effect.h"
#include "ssb64_game.h"
#include "ssb64_gbi.h"
#include "ssb64_rom.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"

#define DTOR(d) ((d) * 0.017453292F)
#define MAX_INST 384
#define MAX_PFX 256
#define MAX_MFX 160
#define MAX_NODES 18          // DOBJ_ARRAY_MAX
#define MAX_MOBJ 4
#define MAX_FILES 24
#define MAX_VARIANTS 48       // a node's cached parts (material states)
#define INST_GENS 8
#define FADE_FRAMES 6         // a cancelled effect fades over this many frames

static double now_ms(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static u32 rd32(const GbiMem *m, u32 v)
{
    const u8 *p = gbi_ptr(m, v, 4);
    return p ? be_u32(p) : 0;
}
static f32 u2f(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

// --- data the effect functions use (ref: src/ef/efmanager.c initialized data) --------------------------
static const u8 kNormalLightIDs[4] = { 0x49, 0x4A, 0x4B, 0x4C };                     // dEFManagerDamageNormalLightIDs
static const u8 kHeavyPrim[5][3] = { { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF },
                                     { 0xFF, 0xFF, 0xFF } };                          // dEFManagerDamageNormalHeavyPrimColor*
static const u8 kHeavyEnv[5][3] = { { 0xFF, 0x00, 0x00 }, { 0x00, 0xFF, 0x00 }, { 0x00, 0x00, 0xFF }, { 0x78, 0x78, 0x78 },
                                    { 0xFF, 0xFF, 0xFF } };                           // dEFManagerDamageNormalHeavyEnvColor*
static const u8 kImpactWavePrim[5][3] = { { 0xFF, 0x00, 0x00 }, { 0x00, 0xFF, 0x00 }, { 0x00, 0x00, 0xFF }, { 0xFF, 0xFF, 0x00 },
                                          { 0xFF, 0xFF, 0xFF } };                     // dEFManagerImpactWavePrimColor*
static const u8 kDeadSibEnv[4][3] = { { 0xFF, 0x62, 0x4B }, { 0x00, 0x7E, 0xFF }, { 0xFF, 0xFF, 0x00 }, { 0x00, 0xFF, 0x00 } };
static const u8 kDeadChildEnv[4][3] = { { 0xA6, 0x62, 0x21 }, { 0x1F, 0xFF, 0xA1 }, { 0x3E, 0x6D, 0xFF }, { 0xFB, 0x66, 0xC7 } };
static const f32 kDeadRotateD[4] = { 0.0F, 90.0F, 180.0F, 270.0F };                  // dEFManagerDeadExplodeRotateD
static const u8 kDeadGenID[8] = { 0x2D, 0x2C, 0x2B, 0x2A, 0x3F, 0x3E, 0x3D, 0x3C };   // dEFManagerDeadExplodeGenID
static const u32 kDeadMatAnim[4] = { 0x58E0, 0x5800, 0x5950, 0x5870 };               // dEFManagerDeadExplodeMatAnimJoints
static const u8 kShieldPrim[5][3] = { { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF },
                                      { 0xFF, 0xFF, 0xFF } };                         // dEFManagerShieldColors
static const u8 kShieldEnv[5][3] = { { 0xFF, 0x00, 0x00 }, { 0x00, 0xFF, 0x00 }, { 0x00, 0x00, 0xFF }, { 0x00, 0x00, 0x00 },
                                     { 0xC0, 0xC0, 0xC0 } };
static const u32 kEggLayAnim[3] = { 0xDB0, 0x9F0, 0xB90 };   // Wait, Break, Throw (dEFManagerYoshiEggLayAnimJoints; the desc's own AnimJoint is Throw)
static const u32 kReflectorAnim[4] = { 0x340, 0x4C0, 0x3A0, 0x430 };                 // dEFManagerFoxReflectorAnimJointOffsets
static const u32 kThunderShockAnim[2][2] = { { 0x1850, 0x1AC0 }, { 0x1970, 0x1B10 } }; // ThunderShock1/2 Anim, MatAnim
static const f32 kSpawnSparkAngles[3] = { 18.0F, 0.0F, -18.0F };                     // dEFManagerDamageSpawnSparksAngles
static const u8 kMusicNoteIDs[] = { 0x40, 0x41, 0x42 };                              // dEFManagerMusicNoteScriptIDs

// --- model effect templates ---------------------------------------------------------------------------
enum {  // the desc's update function (EFDesc.proc_update)
    UP_HAVE_STRUCT, UP_NO_EJECT, UP_PLAY_ONLY, UP_VEL_ADD_DESTROY, UP_FLY_ORBS, UP_FLY_SPARKS, UP_IMPACT_WAVE,
    UP_STAR_ROD, UP_REFLECTOR, UP_SHIELD, UP_THUNDER_TRAIL, UP_VULCAN_JAB, UP_LIFETIME, UP_NONE, UP_EGGLAY, UP_CHILD_END, UP_PLANK,
};
enum { DISP_TREE, DISP_LINKS, DISP_IMPACT_WAVE, DISP_SHIELD, DISP_YOSHI_SHIELD, DISP_TRAIL };

typedef struct MNode {
    s16 parent;
    u8 tk[3];
    Vec3 t, r, s;                   // rest SRT
    u32 dl;                         // display list, or a DObjDLLink array (links)
    s32 nmobj;
    GbiMObj mobj[MAX_MOBJ];         // rest state
    u32 msub_flags[MAX_MOBJ];       // MObjSub.flags (which colours the MObj sets)
    u32 anim, matanim[MAX_MOBJ];    // default streams
    u8 nvar;
    u32 var_key[MAX_VARIANTS];
    s32 var_part[MAX_VARIANTS];
    GbiState start;                 // the RDP state its list starts from (what the DObjs before it left)
    u8 have_start;
    GbiVtx vstart[GBI_VTX_MAX];     // and the RSP's vertex buffer (a list may draw vertices an earlier DObj's list loaded, with that DObj's matrix)
    u8 have_vstart;
} MNode;

typedef struct Mtmpl {
    bool tried, ok;
    u8 nnode;
    u8 up, disp, links, flags;
    u8 zb;                          // DL links drawn with the camera's per-head state (the entrances' Arwing and car): head 0 opaque Z-buffered, head 1 translucent Z-tested
    u8 solid;                       // drawn into the main list, from the frame's reset state (Z-buffer geometry, back faces culled, opaque)
    MNode node[MAX_NODES];
    u32 file;                       // vaddr of its file
    RmModel rm;
    u32 *tex;                       // [rm.nt * 2]: GPU textures (plain, alpha as colour), lazily
    u32 ntex_cap;
    GbiVtx vcarry[GBI_VTX_MAX];     // the vertex buffer the rest pass's last list left
} Mtmpl;

// The colour sentinels the parts are built with: a draw whose primitive or environment colour is one of
// these takes the instance's live colour when drawn.
// [2] holds the node whose MObj set it (0xFF: the display function's), [3] 0x60 + the MObj (0x7F: the display's).
static const u8 kSentPrim[2] = { 0x01, 0x23 };
static const u8 kSentEnv[2] = { 0x89, 0xAB };

// --- instances --------------------------------------------------------------------------------------------
typedef struct Inst {
    u32 id;                         // FxInst.user (0 free)
    s32 ent;                        // the owning fighter (entity index), -1 none
    u32 ent_serial;
    u32 efx;                        // SSB64_EFX_* (attached ones: what SSB64_EV_STOP names)
    u8 attached, fading, nogen;
    u16 gen[INST_GENS];             // generator ids of its particles (cancel)
} Inst;

enum { PP_NONE, PP_DEFAULT, PP_DUST_LIGHT, PP_DUST_HEAVY_DOUBLE };   // a particle effect's update
enum { PD_DEFAULT, PD_HEAVY, PD_COIN };                             // its transform's proc_dead
typedef struct Pfx {
    u8 alive, proc, dead;
    u16 xf, gen_id;
    u32 inst;
    Vec3 vel, vel2;
    s32 life, player, size, lr, frame;
} Pfx;

typedef struct Mfx {
    u8 alive, fading;
    s16 tmpl;
    u32 inst;
    s32 ent;                        // attached: the fighter and its joint (kinds 79/80)
    u32 ent_serial;
    s8 joint;
    Vec3 t[MAX_NODES], r[MAX_NODES], s[MAX_NODES];
    AMach *jm;                      // [nnode]
    AMach *mm;                      // [nnode * MAX_MOBJ]
    u8 tk_override[MAX_NODES][3];   // gcAddXObjForDObjFixed (0: none)
    f32 gobj_frame;                 // GObj.anim_frame (<= 0: the stream ended)
    f32 fade;
    // EFStruct effect_vars, the ones the updates use
    Vec3 vel, add;
    s32 timer, life, index, status, player;
    f32 alpha, decay;
    u8 env_ov[MAX_NODES][3], env_ov_set[MAX_NODES];
    u8 prim_ov[4], env_all[4], prim_ov_set, env_all_set;
    s16 tex_ov;                     // MObj 0's texture id forced (Pikachu's thunder trail), -1 none
} Mfx;

// The damage spawners (efManagerDamageSpawnOrbs/Sparks/MDust: a GObj without a model that makes the flying
// orbs, sparks or metal dust every few frames).
enum { SPW_ORBS, SPW_SPARKS, SPW_MDUST };
typedef struct Spw {
    u8 alive, kind;
    u32 inst;
    Vec3 pos;
    s32 life, lr;
} Spw;
#define MAX_SPW 48

// A fighter's sword trail (FTAfterImageInfo: the sword's last three placements).
typedef struct AfterImg {
    u32 serial;
    s32 drawstatus;                 // -1 off; counts up to 3 as placements are recorded
    u8 itemswing, desc_id;
    s32 prev_hitlag;                // the fighter's hitlag the tick before (ftMainProcParams reads the tick's own start)
    u32 inst;
    struct { Vec3 t, v; } d[3];
} AfterImg;

// A fighter's colour animation (GMColAnim: the effect events only), run here.
typedef struct ColKeys { u8 r, g, b, a; s16 ir, ig, ib, ia; } ColKeys;   // GMColKeys
typedef struct ColAnim {
    u32 inst, serial;
    s32 id, length;
    u8 priority, unlocked;
    u8 use1, use2, skel;            // GMColAnim.is_use_color1 / is_use_color2 / skeleton_id (the colours and skeleton: renderer)
    ColKeys c1, c2;                 // color1: the fog-blended flash; color2: the environment colour
    struct { u32 p; s32 timer; u32 sub[8]; s32 loop[8]; s32 sp; } cs[2];
} ColAnim;

// A camera quake (ref: src/ef/efmanager.c:efManagerQuakeMakeEffect / efManagerQuakeProcUpdate): a one-DObj effect whose
// translation stream (the effect file's QuakeMag0..3AnimJoint) is the camera's look-at velocity each frame.
#define MAX_QUAKE 8
typedef struct Quake {
    u8 alive, mag;
    u32 inst;
    f32 frame;                      // the effect GObj's anim_frame (<= 0: the stream ended)
    AMach a;
} Quake;

struct Ssb64Vfx {
    VfxGpu gpu;
    GbiMem gm;                      // the effect files (an arena copy)
    struct { u32 id, v; } file[MAX_FILES];
    u32 nfile;
    SptSystem ps;
    Mtmpl tmpl[SSB64_EFD_COUNT];
    Inst inst[MAX_INST];
    Pfx pfx[MAX_PFX];
    Mfx mfx[MAX_MFX];
    Spw spw[MAX_SPW];
    ColAnim col[SM_MAX_ENTITIES];
    ColAnim flash;                  // the screen flash's colour animation (sIFScreenFlashColAnim; ifscreenflash.c)
    u8 flash_wait;                  // 1: set after this frame's ifScreenFlashProcUpdate (a hit's), its first step is the next frame's
    AfterImg ai[SM_MAX_ENTITIES];
    Quake quake[MAX_QUAKE];         // the camera quakes running (efManagerQuakeMakeEffect)
    f32 shake[2];                   // the camera's displacement from them (x, y; SSB64 units), on the display clock
    u8 colscripts_ok;
    struct { u32 serial; u16 xf, gen; u8 alive; } pil[8];   // Ness's PK Fire pillars' flame particles (itNessPKFireMakeItem)
    u8 fbank[12];                   // a fighter kind's particle bank slot (0: not loaded)
    u8 ibank;                       // the items' particle bank slot (gITManagerParticleBankID; 0: not loaded)
    u8 *ovl2;                       // overlay 2's data (the colour animations), from the ROM
    u32 ovl2_len;
    u8 effect_joint[SM_MAX_ENTITIES];   // ftParamGetEffectJointPosition's cycle (fp->effect_joint_array_id)
    struct {                        // the demo fighter with no World (ssb64_vfx_puppet), owner SSB64_VFX_PUPPET
        bool on;
        s32 kind, lr;
        u8 effect_joint;
        Mat43 joint[SSB64_JOINTS];
    } puppet;
    const World *w;                 // the World on display (step), or at spawn
    u32 cur_inst;                   // the instance effects made now belong to
    u32 next_id;
    Ssb64VfxStats st;
    u32 peak_quads;
    int log;                        // SSB64_VFX_LOG: 1 the events, 2 also the templates' draws
};

static void quake_new(Ssb64Vfx *m, s32 mag);

static u32 file_v(const Ssb64Vfx *m, u32 id)
{
    for (u32 i = 0; i < m->nfile; i++)
        if (m->file[i].id == id) return m->file[i].v;
    return 0;
}

static f32 rnd(Ssb64Vfx *m) { return spt_randf(&m->ps); }
static s32 rnd_int(Ssb64Vfx *m, s32 n) { return n > 0 ? (s32)(rnd(m) * (f32)n) % n : 0; }

static Inst *inst_get(Ssb64Vfx *m, u32 id)
{
    if (!id) return NULL;
    for (u32 i = 0; i < MAX_INST; i++)
        if (m->inst[i].id == id) return &m->inst[i];
    return NULL;
}

static void inst_add_gen(Ssb64Vfx *m, u16 gen_id)
{
    Inst *in = inst_get(m, m->cur_inst);
    if (!in) return;
    for (u32 i = 0; i < INST_GENS; i++)
        if (in->gen[i] == gen_id) return;
    for (u32 i = 0; i < INST_GENS; i++)
        if (!in->gen[i]) { in->gen[i] = gen_id; return; }
}

// --- the World: fighters, joints ------------------------------------------------------------------------
static const Entity *fighter_at(const World *w, s32 ent, u32 serial)
{
    if (!w || ent < 0 || ent >= w->nentities) return NULL;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64 || e->link.serial != serial) return NULL;
    return e;
}
static const SSB64Ext *xt(const Entity *e) { return (const SSB64Ext *)e->game_ext; }
static Mat43 joint_world(const Entity *e, s32 j)
{
    if (j < 0 || j >= SSB64_JOINTS) j = 0;
    return xt(e)->world[j];
}

// --- particle effects (the efManager particle functions) -----------------------------------------------
static Pfx *pfx_new(Ssb64Vfx *m)
{
    for (u32 i = 0; i < MAX_PFX; i++)
        if (!m->pfx[i].alive) {
            Pfx *p = &m->pfx[i];
            memset(p, 0, sizeof *p);
            p->alive = 1;
            p->xf = SPT_NONE;
            p->inst = m->cur_inst;
            return p;
        }
    return NULL;
}

// The common shape: a particle of a script with a transform; LBParticleProcessStruct; the transform at
// the position. `pfx` makes the EFStruct (an update or a proc_dead that does something). NULL if any
// step fails (the game's NULL returns).
static SptXf *ptcl_xf(Ssb64Vfx *m, u32 bank_link, u32 script, u8 xf_status, Vec3 pos, Pfx **pfx, u8 proc, u8 dead)
{
    SptPtcl *p = spt_make_script(&m->ps, bank_link, script);
    if (!p) return NULL;
    SptXf *xf = spt_xf_for_ptcl(&m->ps, p, xf_status);
    if (!xf) {
        spt_eject(&m->ps, p);
        return NULL;
    }
    Pfx *f = pfx ? pfx_new(m) : NULL;
    if (f) {
        f->proc = proc;
        f->dead = dead;
        f->xf = (u16)(xf - m->ps.xf);
        f->gen_id = p->generator_id;
        xf->tag = (u32)(f - m->pfx) + 1;
    } else {
        xf->tag = 0;
    }
    u16 gid = p->generator_id;
    m->st.particles++;
    inst_add_gen(m, gid);
    spt_process(&m->ps, p);
    if (!xf->alive || xf->users == 0) {
        if (f) f->alive = 0;
        return NULL;
    }
    xf->translate = pos;
    if (pfx) *pfx = f;
    return xf;
}

static f32 scale10(s32 size, f32 up) { return size < 10 ? ((f32)(10 - size) * -0.05F) + 1.0F : ((f32)(size - 10) * up) + 1.0F; }

static void set_scale(SptXf *xf, f32 s) { xf->scale = (Vec3){ s, s, s }; }

static void vel_at_angle(Pfx *f, f32 angle, f32 vel)
{
    f->vel.x = cosf(angle) * vel;
    f->vel.y = sinf(angle) * vel;
}

static void fx_normal_light(Ssb64Vfx *m, Vec3 pos, s32 player, s32 size, bool is_static)   // efManagerDamageNormalLightMakeEffect
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, 0, kNormalLightIDs[player & 3], SPT_XF_DEFAULT, pos, &f, PP_DEFAULT, PD_DEFAULT);
    if (!xf || !f) return;
    f32 vel = is_static ? 0.0F : (rnd(m) * 38.0F) + 12.0F;
    vel_at_angle(f, rnd(m) * DTOR(360.0F), vel);
    set_scale(xf, scale10(size, 0.13F));
}

static void fx_normal_heavy(Ssb64Vfx *m, Vec3 pos, s32 player, s32 size)   // efManagerDamageNormalHeavyMakeEffect
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, 0, 0x64, SPT_XF_DEFAULT, pos, &f, PP_NONE, PD_HEAVY);
    if (!xf || !f) return;
    f->player = player;
    f->size = size;
    s32 pl = player < 0 || player > 4 ? 4 : player;
    // the particle's colours (pc->primcolor / envcolor)
    for (u32 i = 0; i < SPT_MAX_PTCL; i++) {
        SptPtcl *p = &m->ps.p[i];
        if (!p->alive || p->xf != f->xf) continue;
        memcpy(p->prim, kHeavyPrim[pl], 3);
        p->prim[3] = 0xFF;
        memcpy(p->env, kHeavyEnv[pl], 3);
    }
}

static void fx_vel_scaled(Ssb64Vfx *m, u32 script, Vec3 pos, s32 size, f32 vmul, f32 vadd, s32 base, f32 down, f32 up)
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, 0, script, SPT_XF_DEFAULT, pos, &f, PP_DEFAULT, PD_DEFAULT);
    if (!xf || !f) return;
    vel_at_angle(f, rnd(m) * DTOR(360.0F), (rnd(m) * vmul) + vadd);
    xf->scale.x = xf->scale.y = xf->scale.z = size < base ? ((f32)(base - size) * -down) + 1.0F : ((f32)(size - base) * up) + 1.0F;
}

static void fx_impact_shock(Ssb64Vfx *m, Vec3 pos, s32 size) { fx_vel_scaled(m, 0x25, pos, size, 8.0F, 2.0F, 10, 0.05F, 0.15F); }
static void fx_damage_fire(Ssb64Vfx *m, Vec3 pos, s32 size) { fx_vel_scaled(m, 0x4D, pos, size, 18.0F, 12.0F, 10, 0.05F, 0.15F); }
static void fx_damage_elec(Ssb64Vfx *m, Vec3 pos, s32 size) { fx_vel_scaled(m, 0x53, pos, size, 7.0F, 3.0F, 5, 0.08F, 0.15F); }

static void fx_set_off(Ssb64Vfx *m, Vec3 pos, s32 size)   // efManagerSetOffMakeEffect
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, SPT_GENLINK(0), 0x65, SPT_XF_READY, pos, &f, PP_DEFAULT, PD_DEFAULT);
    if (!xf || !f) return;
    vel_at_angle(f, rnd(m) * DTOR(360.0F), (rnd(m) * 18.0F) + 12.0F);
    set_scale(xf, scale10(size, 0.15F));
}

static void fx_flame_lr(Ssb64Vfx *m, Vec3 pos, s32 lr)   // efManagerFlameLRMakeEffect
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, 0, 0x12, SPT_XF_DEFAULT, pos, &f, PP_DEFAULT, PD_DEFAULT);
    if (!xf || !f) return;
    xf->translate.x += (rnd(m) * SSB64_EFCOMMON_FLAMELR_OFF_X_BASE) + SSB64_EFCOMMON_FLAMELR_OFF_X_ADD;
    xf->translate.y += (rnd(m) * SSB64_EFCOMMON_FLAMELR_OFF_Y_BASE) + SSB64_EFCOMMON_FLAMELR_OFF_Y_ADD;
    f32 angle = rnd(m) * DTOR(90.0F);
    f->vel.x = cosf(angle) * SSB64_EFCOMMON_FLAMELR_VEL_BASE * (f32)-lr;
    f->vel.y = sinf(angle) * SSB64_EFCOMMON_FLAMELR_VEL_BASE;
    set_scale(xf, rnd(m) + 1.0F);
}

static void fx_flame_random(Ssb64Vfx *m, Vec3 pos, bool still)   // efManagerFlameRandomMakeEffect, FlameStatic
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, 0, 0x55, SPT_XF_DEFAULT, pos, &f, PP_DEFAULT, PD_DEFAULT);
    if (!xf || !f) return;
    if (!still) {
        f32 angle = (rnd(m) * SSB64_EFCOMMON_FLAMERANDOM_ANGLE_BASE) + SSB64_EFCOMMON_FLAMERANDOM_ANGLE_ADD;
        vel_at_angle(f, angle, SSB64_EFCOMMON_FLAMERANDOM_VEL_BASE);
    }
    set_scale(xf, rnd(m) + 1.0F);
}

static void fx_dust_collide(Ssb64Vfx *m, Vec3 pos)   // efManagerDustCollideMakeEffect
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, 0, 0x55, SPT_XF_DEFAULT, pos, &f, PP_DEFAULT, PD_DEFAULT);
    if (!xf || !f) return;
    xf->translate.x += (rnd(m) * SSB64_EFCOMMON_DUSTCOLL_OFF_BASE) + SSB64_EFCOMMON_DUSTCOLL_OFF_ADD;
    xf->translate.y += (rnd(m) * SSB64_EFCOMMON_DUSTCOLL_OFF_BASE) + SSB64_EFCOMMON_DUSTCOLL_OFF_ADD;
    vel_at_angle(f, (rnd(m) * SSB64_EFCOMMON_DUSTCOLL_ANGLE_BASE) + SSB64_EFCOMMON_DUSTCOLL_ANGLE_ADD, SSB64_EFCOMMON_DUSTCOLL_VEL_BASE);
    set_scale(xf, rnd(m) + 1.0F);
}

static void fx_dust_light(Ssb64Vfx *m, Vec3 pos, s32 lr, f32 f_index)   // efManagerDustLightMakeEffect
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, SPT_GENLINK(0), f_index == 2.0F ? 0x56 : 0x55, SPT_XF_DEFAULT, pos, &f, PP_DUST_LIGHT, PD_DEFAULT);
    if (!xf || !f) return;
    xf->translate.y += SSB64_EFCOMMON_DUSTNORMAL_OFF_Y;
    xf->rotate.z = rnd(m) * DTOR(360.0F);
    f32 angle = (rnd(m) * SSB64_EFCOMMON_DUSTNORMAL_ANGLE_BASE) + SSB64_EFCOMMON_DUSTNORMAL_ANGLE_ADD;
    f->vel.x = cosf(angle) * SSB64_EFCOMMON_DUSTNORMAL_VEL_BASE;
    if (lr == +1) f->vel.x = -f->vel.x;
    f->vel.y = sinf(angle) * SSB64_EFCOMMON_DUSTNORMAL_VEL_BASE;
    f->life = SSB64_EFCOMMON_DUSTNORMAL_LIFETIME;
    f->vel2.x = -f->vel.x * SSB64_EFCOMMON_DUSTNORMAL_SCATTER;
    f->vel2.y = -f->vel.y * SSB64_EFCOMMON_DUSTNORMAL_SCATTER;
}

static void fx_dust_heavy(Ssb64Vfx *m, Vec3 pos, s32 lr)   // efManagerDustHeavyMakeEffect (no first update)
{
    SptPtcl *p = spt_make_script(&m->ps, SPT_GENLINK(0), 0x58);
    if (!p) return;
    SptXf *xf = spt_xf_for_ptcl(&m->ps, p, SPT_XF_DEFAULT);
    if (!xf) {
        spt_eject(&m->ps, p);
        return;
    }
    xf->tag = 0;
    inst_add_gen(m, p->generator_id);
    m->st.particles++;
    xf->translate = pos;
    xf->translate.y += SSB64_EFCOMMON_DUSTHEAVY_OFF_Y;
    if (lr == -1) xf->rotate.y = DTOR(180.0F);
}

static void fx_dust_heavy_double(Ssb64Vfx *m, Vec3 pos, s32 lr, f32 f_index)   // efManagerDustHeavyDoubleMakeEffect
{
    SptPtcl *p = spt_make_script(&m->ps, SPT_GENLINK(0), f_index == 1.7F ? 0x59 : 0x58);
    if (!p) return;
    SptXf *xf = spt_xf_for_ptcl(&m->ps, p, SPT_XF_DEFAULT);
    if (!xf) {
        spt_eject(&m->ps, p);
        return;
    }
    Pfx *f = pfx_new(m);
    inst_add_gen(m, p->generator_id);
    m->st.particles++;
    xf->tag = f ? (u32)(f - m->pfx) + 1 : 0;
    xf->translate = pos;
    xf->translate.y += SSB64_EFCOMMON_DUSTHEAVY_OFF_Y;
    if (lr == -1) xf->rotate.y = DTOR(180.0F);
    if (f) {
        f->proc = PP_DUST_HEAVY_DOUBLE;
        f->xf = (u16)(xf - m->ps.xf);
        f->gen_id = p->generator_id;
        f->lr = lr;
        f->frame = 0;
    }
}

static void fx_ready(Ssb64Vfx *m, u32 bank_link, u32 script, Vec3 pos, f32 scale)   // the READY-transform ones
{
    SptXf *xf = ptcl_xf(m, bank_link, script, SPT_XF_READY, pos, NULL, 0, 0);
    if (xf && scale != 1.0F) set_scale(xf, scale);
}

static void fx_dust_expand_small(Ssb64Vfx *m, Vec3 pos, f32 f_index)   // efManagerDustExpandSmallMakeEffect
{
    Pfx *f = NULL;
    SptXf *xf = ptcl_xf(m, SPT_GENLINK(0), f_index == 2.0F ? 0x56 : 0x55, SPT_XF_DEFAULT, pos, &f, PP_DEFAULT, PD_DEFAULT);
    if (!xf || !f) return;
    f->vel.y = SSB64_EFCOMMON_DUSTEXPANDSMALL_VEL_Y;
    f->vel.x = SSB64_EFCOMMON_DUSTEXPANDSMALL_VEL_X;
}

static void fx_dust_dash(Ssb64Vfx *m, Vec3 pos, s32 lr, f32 scale)   // efManagerDustDashMakeEffect
{
    SptXf *xf = ptcl_xf(m, SPT_GENLINK(0), 0x5A, SPT_XF_DEFAULT, pos, NULL, 0, 0);
    if (!xf) return;
    set_scale(xf, scale);
    xf->translate.y += SSB64_EFCOMMON_DUSTDASH_OFF_Y;
    if (lr == -1) xf->rotate.y = DTOR(180.0F);
}

static void fx_coin(Ssb64Vfx *m, Vec3 pos)   // efManagerDamageCoinMakeEffect
{
    Pfx *f = NULL;
    ptcl_xf(m, 0, 0x60, SPT_XF_DEFAULT, pos, &f, PP_NONE, PD_COIN);
}

static void fx_common(Ssb64Vfx *m, u32 bank_link, u32 script, Vec3 pos)   // lbParticleMakeCommon, then the position
{
    SptPtcl *p = spt_make_common(&m->ps, bank_link, script);
    if (!p) return;
    inst_add_gen(m, p->generator_id);
    m->st.particles++;
    p->pos = pos;
}

static void fx_generator(Ssb64Vfx *m, u32 script, Vec3 pos)   // the lbParticleMakeGenerator ones (Ripple, ShieldBreak, KirbyStar)
{
    SptGen *g = spt_make_generator(&m->ps, 0, script);
    if (!g) return;
    inst_add_gen(m, g->generator_id);
    m->st.particles++;
    g->pos = pos;
}

// --- model effects --------------------------------------------------------------------------------------
static u8 up_of(const char *s)
{
    if (!strcmp(s, "efManagerHaveStructProcUpdate") || !strcmp(s, "efManagerNoStructProcUpdate")) return UP_HAVE_STRUCT;
    if (!strcmp(s, "efManagerNoEjectProcUpdate")) return UP_NO_EJECT;
    if (!strcmp(s, "gcPlayAnimAll")) return UP_PLAY_ONLY;
    if (!strcmp(s, "efManagerVelAddDestroyAnimEnd")) return UP_VEL_ADD_DESTROY;
    if (!strcmp(s, "efManagerDamageFlyOrbsProcUpdate")) return UP_FLY_ORBS;
    if (!strcmp(s, "efManagerDamageFlySparksProcUpdate")) return UP_FLY_SPARKS;
    if (!strcmp(s, "efManagerImpactWaveProcUpdate")) return UP_IMPACT_WAVE;
    if (!strcmp(s, "efManagerStarRodSparkProcUpdate")) return UP_STAR_ROD;
    if (!strcmp(s, "efManagerFoxReflectorProcUpdate")) return UP_REFLECTOR;
    if (!strcmp(s, "efManagerShieldProcUpdate")) return UP_SHIELD;
    if (!strcmp(s, "efManagerPikachuThunderTrailProcUpdate")) return UP_THUNDER_TRAIL;
    if (!strcmp(s, "efManagerKirbyVulcanJabProcUpdate")) return UP_VULCAN_JAB;
    if (!strcmp(s, "efManagerYoshiEggLayProcUpdate")) return UP_EGGLAY;
    // the entrances of Fox's Arwing and Captain Falcon's car end with the first DObj's stream, not the last one played
    if (!strcmp(s, "itBoxContainerSmashUpdateEffect")) return UP_PLANK;
    if (!strcmp(s, "efManagerFoxEntryArwingProcUpdate") || !strcmp(s, "efManagerCaptainEntryCarProcUpdate")) return UP_CHILD_END;
    if (!strcmp(s, "func_ovl2_801017E8")) return UP_LIFETIME;
    if (!strcmp(s, "NULL")) return UP_NONE;
    return UP_HAVE_STRUCT;
}
static u8 disp_of(const char *s)
{
    if (!strcmp(s, "gcDrawDObjTreeDLLinksForGObj")) return DISP_LINKS;
    if (!strcmp(s, "efManagerImpactWaveProcDisplay")) return DISP_IMPACT_WAVE;
    if (!strcmp(s, "efManagerShieldProcDisplay")) return DISP_SHIELD;
    if (!strcmp(s, "efManagerYoshiShieldProcDisplay")) return DISP_YOSHI_SHIELD;
    if (!strcmp(s, "efManagerPikachuThunderTrailProcDisplay") || !strcmp(s, "efManagerNessPKThunderTrailProcDisplay")) return DISP_TRAIL;
    return DISP_TREE;
}

static void node_mobjs(const Mtmpl *t, u32 ni, const Mfx *x, GbiMObj *out);
static u32 mobj_key(const GbiMObj *mo, s32 n);
static s32 node_build(Ssb64Vfx *m, Mtmpl *t, u32 ni, const GbiMObj *mobjs, GbiState *state, GbiVtx *vout);

// ref: ssb64 src/sys/objanim.c:gcDecideDObj3TransformsKind: a DObjDesc whose id carries flag bits (0x1000-0x8000) gets, instead
// of the effect's matrix kinds, a translate (when they had one) and a camera-recalculated one chosen by the flags and by
// whether the kinds rotate (Roll/Pitch/Yaw) and scale: the burners' and engines' glow sprites of Fox's Arwing.
static void decide_tk(const u8 in[3], u32 flags, u8 out[3])
{
    int tra = 0, sca = 0, rot = 0;   // rot 1: roll/pitch/yaw, 2: pitch/yaw/roll
    switch (in[0]) {
    case 18: tra = 1; break;
    case 26: rot = 1; break;
    case 27: rot = 1, tra = 1; break;
    case 28: sca = 1, rot = 1, tra = 1; break;
    case 29: rot = 2; break;
    case 30: rot = 2, tra = 1; break;
    case 31: rot = 2, sca = 1, tra = 1; break;
    case 32: sca = 1; break;
    }
    switch (in[1]) {
    case 26: rot = 1; break;
    case 29: rot = 2; break;
    case 32: sca = 1; break;
    }
    if (in[2] == 32) sca = 1;
    u8 k[3] = { 0, 0, 0 };
    int n = 0;
    if (tra) k[n++] = 18;
    if (flags & 0x4000) k[n++] = rot == 1 ? 46 : 45;
    else if (flags & 0x2000) k[n++] = rot == 1 ? 48 : 47;
    else if (flags & 0x1000) k[n++] = rot == 1 ? 50 : 49;
    else if (sca) k[n++] = rot == 1 ? 44 : 43;
    else k[n++] = rot == 1 ? 42 : 41;
    memcpy(out, k, 3);
}

// The desc's DObjs as efManagerMakeEffect builds them (ref: efmanager.c:efManagerMakeEffect,
// lbcommon.c:lbCommonSetupTreeDObjs, objman.c:gcSetupCustomDObjs), with their MObjs (lbCommonAddMObjForTreeDObjs /
// gcAddMObjAll: mobjsubs[i][k] for the i-th DObj of the tree) and default streams (anim_joints[i],
// matanim_joints[i][k]).
static bool tmpl_build(Ssb64Vfx *m, s32 d)
{
    Mtmpl *t = &m->tmpl[d];
    if (t->tried) return t->ok;
    t->tried = true;
    const Ssb64EfxDesc *ds = &kSsb64EfxDescs[d];
    u32 file = file_v(m, ds->file_id);
    if (!file || !ds->o_dobjsetup) return false;
    t->file = file;
    t->flags = ds->flags;
    t->up = up_of(ds->proc_update);
    // an effect without user data runs efManagerNoStructProcUpdate whatever its desc names (efManagerFuncRun): the
    // streams play and it ends with them (Link's entrance wave and beam name gcPlayAnimAll)
    if (!(ds->flags & 0x2)) t->up = UP_HAVE_STRUCT;
    t->disp = disp_of(ds->proc_display);
    // The entrances' pipe and barrel are drawn by gcDrawDObjTreeForGObj into the main list, whose state is the camera's
    // (src/sys/objdisplay.c: G_RM_AA_ZB_OPA_SURF on top of sSYRdpResetDisplayList's G_ZBUFFER | G_SHADE | G_CULL_BACK |
    // G_SHADING_SMOOTH), not the effect links' alpha-blended one: solid models, depth tested and written, back faces culled
    // (frames of the game, entry_mario_fox)
    // ref: src/sys/objdisplay.c:func_80016338 (a camera's heads): head 0 and 2 start in G_RM_AA_ZB_OPA_SURF, 1 and 3 in
    // G_RM_AA_ZB_XLU_SURF, so a DL-link effect's hull (list 0) hides the glow sprites (list 1) behind it: frames of the game,
    // entry_fox_mario 205 (the burners' pink halo only round the Arwing's body)
    t->zb = d == SSB64_EFD_FoxEntryArwing || d == SSB64_EFD_CaptainEntryCar;
    t->solid = d == SSB64_EFD_MarioEntryDokan || d == SSB64_EFD_DonkeyEntryTaru || d == SSB64_EFD_BoxSmash;
    t->links = t->disp == DISP_LINKS || t->disp == DISP_SHIELD || t->disp == DISP_TRAIL;
    const GbiMem *gm = &m->gm;
    u32 base = 0;
    if (ds->flags & 0x1) {   // an own root DObj with transform_types1, the desc's under it with transform_types2
        MNode *n = &t->node[t->nnode++];
        memset(n, 0, sizeof *n);
        n->parent = -1;
        memcpy(n->tk, ds->tk, 3);
        n->s = (Vec3){ 1, 1, 1 };
        base = 1;
    }
    if (ds->flags & 0x4) {   // a DObjDesc tree
        s16 at_depth[MAX_NODES];
        for (u32 i = 0; i < MAX_NODES; i++) {
            const u8 *dd = gbi_ptr(gm, file + ds->o_dobjsetup + i * DObjDesc_SIZE, DObjDesc_SIZE);
            if (!dd) break;
            s32 id = DObjDesc_id(dd);
            if (id == MAX_NODES) break;
            s32 depth = id & 0xFFF;
            if (depth < 0 || depth >= MAX_NODES || t->nnode >= MAX_NODES) break;
            MNode *n = &t->node[t->nnode];
            memset(n, 0, sizeof *n);
            n->parent = depth ? at_depth[depth - 1] : (base ? 0 : -1);
            at_depth[depth] = (s16)t->nnode;
            // the first DObj of a custom tree (no own root) takes transform_types1, the rest transform_types2
            const u8 *tk = (base || t->nnode > 0) ? &ds->tk[3] : &ds->tk[0];
            if ((id & 0xF000) && base) decide_tk(tk, (u32)id & 0xF000, n->tk);   // (lbCommonSetupTreeDObjs's own-root path)
            else memcpy(n->tk, tk, 3);
            n->t = (Vec3){ DObjDesc_translate_x(dd), DObjDesc_translate_y(dd), DObjDesc_translate_z(dd) };
            n->r = (Vec3){ DObjDesc_rotate_x(dd), DObjDesc_rotate_y(dd), DObjDesc_rotate_z(dd) };
            n->s = (Vec3){ DObjDesc_scale_x(dd), DObjDesc_scale_y(dd), DObjDesc_scale_z(dd) };
            n->dl = DObjDesc_dl_v(dd);
            t->nnode++;
        }
    } else {                 // one DObj whose display list is at o_dobjsetup
        MNode *n = &t->node[t->nnode++];
        memset(n, 0, sizeof *n);
        n->parent = base ? 0 : -1;
        memcpy(n->tk, base ? &ds->tk[3] : &ds->tk[0], 3);
        n->s = (Vec3){ 1, 1, 1 };
        n->dl = file + ds->o_dobjsetup;
    }
    // MObjs and streams, indexed from the first desc DObj
    for (u32 i = base; i < t->nnode; i++) {
        MNode *n = &t->node[i];
        u32 k = i - base;
        u32 subs = ds->o_mobjsub ? rd32(gm, file + ds->o_mobjsub + 4 * k) : 0;
        u32 mats = ds->o_matanim_joint ? rd32(gm, file + ds->o_matanim_joint + 4 * k) : 0;
        n->anim = ds->o_anim_joint ? rd32(gm, file + ds->o_anim_joint + 4 * k) : 0;
        for (u32 j = 0; subs && n->nmobj < MAX_MOBJ; j++) {
            u32 sub = rd32(gm, subs + 4 * j);
            if (!sub || !gbi_mobj_init(gm, sub, &n->mobj[n->nmobj])) break;
            const u8 *sp = gbi_ptr(gm, sub, MObjSub_SIZE);
            n->msub_flags[n->nmobj] = sp ? MObjSub_flags(sp) : 0;
            n->matanim[n->nmobj] = mats ? rd32(gm, mats + 4 * j) : 0;
            n->nmobj++;
        }
    }
    rm_init(&t->rm);
    t->ok = t->nnode > 0;
    if (m->log >= 2 && t->ok) {   // the tree as built: node, parent, matrix kinds, display list, default streams, MObjs
        fprintf(stderr, "ssb64 vfx: %s: %u nodes (flags 0x%X, update %u)\n", ds->name, t->nnode, ds->flags, t->up);
        for (u32 i = 0; i < t->nnode; i++) {
            const MNode *n = &t->node[i];
            fprintf(stderr, "ssb64 vfx:   node %u parent %d tk %u/%u/%u dl %08X anim %08X nmobj %d t %.1f %.1f %.1f s %.2f %.2f %.2f\n", i,
                    n->parent, n->tk[0], n->tk[1], n->tk[2], n->dl, n->anim, n->nmobj, (double)n->t.x, (double)n->t.y, (double)n->t.z,
                    (double)n->s.x, (double)n->s.y, (double)n->s.z);
        }
    }
    // the rest pass: every DObj's list in the tree's draw order, each starting from the state the previous left
    // (a DObj's list may rely on the combine, textures or modes an earlier one set), its rest part the first variant
    GbiState st;
    st.geom = 0xFFFFFFFFu;
    for (u32 i = 0; i < t->nnode && t->ok; i++) {
        MNode *n = &t->node[i];
        if (!n->dl) continue;
        if (st.geom != 0xFFFFFFFFu) n->start = st, n->have_start = 1;
        if (n->have_start) memcpy(n->vstart, t->vcarry, sizeof n->vstart), n->have_vstart = 1;
        GbiMObj mo[MAX_MOBJ];
        node_mobjs(t, i, NULL, mo);
        s32 part = node_build(m, t, i, mo, &st, t->vcarry);
        n->var_key[0] = mobj_key(mo, n->nmobj);
        n->var_part[0] = part;
        n->nvar = 1;
    }
    if (getenv("SSB64_VFX_TEXDUMP") && t->ok) {   // (a diagnostic: the template's textures as PNGs)
        rm_mkdirs(getenv("SSB64_VFX_TEXDUMP"));
        for (u32 i = 0; i < t->rm.nt; i++) {
            char path[256];
            snprintf(path, sizeof path, "%s/%s_%u.png", getenv("SSB64_VFX_TEXDUMP"), ds->name, i);
            if (t->rm.t[i].rgba) rm_write_png(path, t->rm.t[i].rgba, t->rm.t[i].w, t->rm.t[i].h);
        }
    }
    return t->ok;
}

// The node's material state now (rest + its streams + the instance's overrides), with the colour
// sentinels in place of the colours the MObjs set (they're filled per draw).
static void node_mobjs(const Mtmpl *t, u32 ni, const Mfx *x, GbiMObj *out)
{
    const MNode *n = &t->node[ni];
    for (s32 k = 0; k < n->nmobj; k++) {
        out[k] = n->mobj[k];
        if (x) {
            const AMach *a = &x->mm[ni * MAX_MOBJ + (u32)k];
            f32 v;
            if (ssb64_am_value(a, 0, &v)) out[k].texture_id_curr = v;
            if (ssb64_am_value(a, 1, &v)) out[k].trau = v;
            if (ssb64_am_value(a, 2, &v)) out[k].trav = v;
            if (ssb64_am_value(a, 3, &v)) out[k].scau = v;
            if (ssb64_am_value(a, 4, &v)) out[k].scav = v;
            if (ssb64_am_value(a, 5, &v)) out[k].texture_id_next = v;
            if (ssb64_am_value(a, 6, &v)) out[k].scrollu = v;
            if (ssb64_am_value(a, 7, &v)) out[k].scrollv = v;
            if (ssb64_am_value(a, 8, &v)) out[k].lfrac = v;
            if (ssb64_am_value(a, 9, &v)) out[k].palette_id = v;
            if (k == 0 && x->tex_ov >= 0) out[k].texture_id_curr = (f32)x->tex_ov;
        }
        memcpy(out[k].prim, kSentPrim, 2);
        out[k].prim[2] = (u8)ni, out[k].prim[3] = (u8)(0x60 + k);
        memcpy(out[k].env, kSentEnv, 2);
        out[k].env[2] = (u8)ni, out[k].env[3] = (u8)(0x60 + k);
    }
}

// A material state's key: what changes the parts (textures, palettes, tile placement).
static u32 mobj_key(const GbiMObj *mo, s32 n)
{
    u32 h = 2166136261u;
    for (s32 i = 0; i < n; i++) {
        s32 v[10] = { (s32)mo[i].texture_id_curr, (s32)mo[i].texture_id_next, (s32)mo[i].palette_id,
                      (s32)(mo[i].trau * 256.0F), (s32)(mo[i].trav * 256.0F), (s32)(mo[i].scau * 256.0F),
                      (s32)(mo[i].scav * 256.0F), (s32)(mo[i].scrollu * 256.0F), (s32)(mo[i].scrollv * 256.0F),
                      (s32)(mo[i].lfrac * 64.0F) };
        h = rm_hash(h, v, sizeof v);
    }
    return h;
}

// Run a node's display list into a part of the template's model, its vertices in the node's space.
static s32 node_build(Ssb64Vfx *m, Mtmpl *t, u32 ni, const GbiMObj *mobjs, GbiState *state, GbiVtx *vout)
{
    const MNode *n = &t->node[ni];
    if (!n->dl) return -1;
    Gbi *g = calloc(1, sizeof *g);
    gbi_init(g, &m->gm, &t->rm);
    if (n->have_vstart) memcpy(g->v, n->vstart, sizeof g->v);   // the vertices the DObjs before it left in the RSP's buffer
    if (state && state->geom != 0xFFFFFFFFu) {   // the RDP state the previous DObj's lists left (the tree draws in order)
        g->s = *state;
        goto run;
    }
    // The modes the effects' display links start from, unless the list sets its own: efDisplayCLDProcDisplay's
    // (G_RM_CLD_SURF: alpha blended, no depth; the Z-buffer off; the alpha threshold at blend alpha 8), which the
    // emulator shows the effects drawn with (the shield bubble covers its fighter whole). Effects whose display
    // sets other modes (ImpactWave's G_RM_AA_ZB_XLU_SURF) are set up by their kind below.
    if (t->solid) gbi_reset_state(g, 0x1u | 0x4u | 0x400u | 0x200000u, 0, 0x10u | 0x20u | 0x2000u);   // G_RM_AA_ZB_OPA_SURF
    else if (t->disp == DISP_IMPACT_WAVE) gbi_reset_state(g, 0x1u | 0x4u | 0x200000u, 0, 0x10u | 0x800u | 0x4000u | (1u << 22) | (1u << 20));
    else gbi_reset_state(g, 0x4u | 0x200000u, 0, 0x1u | 0x4000u | (1u << 22) | (1u << 20));
    g->s.blend[3] = 0x08;
    // the colours the effect's display function sets before the list (ImpactWave's, the shield's): sentinels
    memcpy(g->s.prim, kSentPrim, 2);
    g->s.prim[2] = 0xFF, g->s.prim[3] = 0x7F;
    memcpy(g->s.env, kSentEnv, 2);
    g->s.env[2] = 0xFF, g->s.env[3] = 0x7F;
run:
    gbi_set_mobjs(g, mobjs, n->nmobj);
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) g->mtx[0][r][c] = r == c ? 1.0F : 0.0F;
    g->mtx_top = 0;
    g->mtx_active = true;
    g->dirty = true;
    u32 part = rm_part_begin(&t->rm);
    if (t->links) {
        // DObjDLLink list: { list_id, dl } until list_id 4 (ref: objdisplay.c:gcDrawDObjTreeDLLinksForGObj)
        for (u32 k = 0; k < 8; k++) {
            u32 list = rd32(&m->gm, n->dl + 8 * k), sub = rd32(&m->gm, n->dl + 8 * k + 4);
            if (list >= 4) break;
            g->layer = (u8)(list & 1);
            g->dirty = true;
            if (t->zb && sub)   // (G_ZBUFFER | G_SHADE | G_CULL_BACK | smooth, then the head's render mode: AA_ZB_OPA_SURF / AA_ZB_XLU_SURF)
                gbi_reset_state(g, 0x1u | 0x4u | 0x400u | 0x200000u, 0,
                                (list & 1) ? (0x10u | 0x800u | 0x4000u | (1u << 22) | (1u << 20)) : (0x10u | 0x20u | 0x2000u));
            if (sub) gbi_run(g, sub, (u8)ni);
        }
        g->layer = 0;
    } else {
        gbi_run(g, n->dl, (u8)ni);
    }
    rm_part_end(&t->rm, part);
    if (state) *state = g->s;
    if (vout) memcpy(vout, g->v, sizeof g->v);
    free(g);
    if (m->log >= 2) {
        const RmPart *rp = &t->rm.p[part];
        for (u32 i = 0; i < rp->ndraws; i++) {
            const RmDraw *d = &t->rm.d[rp->first_draw + i];
            const RmTexture *tx = d->tex[0] >= 0 ? &t->rm.t[d->tex[0]] : NULL;
            fprintf(stderr, "ssb64 vfx: desc %s node %u draw %u: %u verts flags 0x%X cc c=%d,%d,%d,%d a=%d,%d,%d,%d / c=%d,%d,%d,%d "
                            "a=%d,%d,%d,%d prim %02X%02X%02X%02X env %02X%02X%02X%02X tex %dx%d wrap %d,%d aref %.2f lights %02X%02X%02X%02X/%02X%02X%02X%02X\n",
                    kSsb64EfxDescs[t - m->tmpl].name, ni, i, d->count, d->flags, d->cc[0].c[0], d->cc[0].c[1], d->cc[0].c[2],
                    d->cc[0].c[3], d->cc[0].a[0], d->cc[0].a[1], d->cc[0].a[2], d->cc[0].a[3], d->cc[1].c[0], d->cc[1].c[1],
                    d->cc[1].c[2], d->cc[1].c[3], d->cc[1].a[0], d->cc[1].a[1], d->cc[1].a[2], d->cc[1].a[3], d->prim[0], d->prim[1],
                    d->prim[2], d->prim[3], d->env[0], d->env[1], d->env[2], d->env[3], tx ? tx->w : 0, tx ? tx->h : 0,
                    d->wrap[0][0], d->wrap[0][1], (double)d->alpha_ref, d->mlcol[0], d->mlcol[1], d->mlcol[2], d->mlcol[3], d->mlamb[0], d->mlamb[1], d->mlamb[2], d->mlamb[3]);
            for (u32 v = 0; m->log >= 4 && v < d->count; v++) {   // the triangles' vertices (a model dump)
                const RmVertex *rv = &t->rm.v[d->first + v];
                fprintf(stderr, "ssb64 vfx:   v%u (%.1f %.1f %.1f) uv %.2f %.2f\n", v, (double)rv->pos[0], (double)rv->pos[1],
                        (double)rv->pos[2], (double)rv->uv0[0], (double)rv->uv0[1]);
            }
        }
    }
    return t->rm.p[part].ndraws ? (s32)part : -1;
}

// The part for a node in its material state now (built the first time it's seen).
static s32 node_part(Ssb64Vfx *m, Mtmpl *t, u32 ni, const Mfx *x)
{
    MNode *n = &t->node[ni];
    if (!n->dl) return -1;
    GbiMObj mo[MAX_MOBJ];
    node_mobjs(t, ni, x, mo);
    u32 key = mobj_key(mo, n->nmobj);
    for (u32 v = 0; v < n->nvar; v++)
        if (n->var_key[v] == key) return n->var_part[v];
    // the state before it: the rest pass's (tmpl_parts), or the reset state for the first DObj
    GbiState st;
    if (n->have_start) st = n->start;
    else st.geom = 0xFFFFFFFFu;
    s32 part = node_build(m, t, ni, mo, &st, NULL);
    if (n->nvar < MAX_VARIANTS) {
        n->var_key[n->nvar] = key;
        n->var_part[n->nvar] = part;
        n->nvar++;
    }
    return part;
}

// --- posing: the DObjs' matrices (the XObj kinds of gcPrepDObjMatrix, objdisplay.c, and the lbCommon
// matrix functions of the battle scene, lbcommon.c dLBCommonFuncMatrixList) ---------------------------
typedef struct MPose {
    Mat43 m[MAX_NODES];
    bool ok[MAX_NODES];
} MPose;

static void mat_ident(Mat43 *o)
{
    memset(o, 0, sizeof *o);
    o->m[0][0] = o->m[1][1] = o->m[2][2] = 1.0F;
}
static f32 row_len(const Mat43 *a, int r) { return sqrtf(a->m[r][0] * a->m[r][0] + a->m[r][1] * a->m[r][1] + a->m[r][2] * a->m[r][2]); }

// A camera-facing frame at `p` (the MVP-recalc and look-at billboards), scaled, turned by `rz` in the screen.
static void billboard(Mat43 *o, const VfxView *v, Vec3 p, f32 sx, f32 sy, f32 rz)
{
    f32 R[3] = { v->inv_view[0][0], v->inv_view[1][0], v->inv_view[2][0] };
    f32 U[3] = { v->inv_view[0][1], v->inv_view[1][1], v->inv_view[2][1] };
    f32 F[3] = { v->inv_view[0][2], v->inv_view[1][2], v->inv_view[2][2] };
    f32 c = cosf(rz), s = sinf(rz);
    for (int k = 0; k < 3; k++) {
        o->m[0][k] = (c * R[k] + s * U[k]) * sx;
        o->m[1][k] = (-s * R[k] + c * U[k]) * sy;
        o->m[2][k] = F[k] * sx;
    }
    o->m[3][0] = p.x, o->m[3][1] = p.y, o->m[3][2] = p.z;
}

// One node's matrix: each XObj kind pushes onto the stack (top = K x top), so the last kind is the first
// to apply to the vertices. `parent` is the stack below it.
static void node_matrix(const Ssb64Vfx *m, const Mfx *x, const u8 tk[3], Vec3 t, Vec3 r, Vec3 s, const Mat43 *parent,
                        const VfxView *view, Mat43 *out)
{
    Mat43 top = *parent;
    for (int i = 0; i < 3; i++) {
        u8 k = tk[i];
        Mat43 K, nt;
        switch (k) {
        case 18: ssb64_joint_matrix(&K, t, (Vec3){ 0, 0, 0 }, (Vec3){ 1, 1, 1 }); break;   // Tra
        case 26: ssb64_joint_matrix(&K, (Vec3){ 0, 0, 0 }, r, (Vec3){ 1, 1, 1 }); break;   // RotRpyR
        case 27: ssb64_joint_matrix(&K, t, r, (Vec3){ 1, 1, 1 }); break;                     // TraRotRpyR
        case 28: ssb64_joint_matrix(&K, t, r, s); break;                                     // TraRotRpyRSca
        case 32: ssb64_joint_matrix(&K, (Vec3){ 0, 0, 0 }, (Vec3){ 0, 0, 0 }, s); break;     // Sca
        case 68: ssb64_joint_matrix(&K, t, (Vec3){ 0, 0, 0 }, s); break;                     // func_ovl0_800CA024: Sca, Tra
        case 69: ssb64_joint_matrix(&K, (Vec3){ 0, 0, 0 }, r, s); break;                     // lbCommonRotScaFuncMatrix
        case 79: case 80: case 73: {
            // the attached fighter joint (DObj.user_data): func_ovl0_800C994C its matrix, func_ovl0_800C99CC
            // its world position only; the stack is replaced (these are world matrices)
            const Entity *e = x ? fighter_at(m->w, x->ent, x->ent_serial) : NULL;
            Mat43 j;
            if (e) j = joint_world(e, x->joint);
            else mat_ident(&j);
            if (k == 80) {
                mat_ident(&top);
                top.m[3][0] = j.m[3][0], top.m[3][1] = j.m[3][1], top.m[3][2] = j.m[3][2];
            } else {
                top = j;
            }
            continue;
        }
        case 33: case 34: case 35: case 36: case 37: case 38: case 39: case 40: {
            // the look-at billboards (func_80010748 ...): facing the eye, at the DObj's translation for
            // the even kinds
            Vec3 p = (k & 1) ? (Vec3){ 0, 0, 0 } : t;
            billboard(&K, view, p, 1.0F, 1.0F, 0.0F);
            break;
        }
        case 41: case 42: case 43: case 44: case 45: case 46: case 47: case 48: case 49: case 50:
        case 70: {   // (70: func_ovl0_800CA194, the screen-facing frame turned by rotate.z, like 46)
            // the MVP recalculations: the stack's position kept, its rotation replaced by the screen's
            // (gGCScaleX: the accumulated scale), scaled by the DObj and turned by rotate.x (45) or z (46)
            f32 acc = row_len(&top, 0);
            Vec3 p = { top.m[3][0], top.m[3][1], top.m[3][2] };
            f32 sx = acc * s.x, sy = acc * s.y;
            f32 rz = k == 45 ? r.x : (k == 46 || k == 70) ? r.z : 0.0F;
            if (k == 41 || k == 42) sx = sy = acc;
            billboard(&top, view, p, sx, sy, rz);
            continue;
        }
        case 74: {   // func_ovl0_800CB2F0: rotate.z = the attached joint's rotate.x, signed by its world matrix's [0][2]
                     // (Yoshi's roll: the egg turns with him); the next kind (0x2E) turns by it
            const Entity *e = x ? fighter_at(m->w, x->ent, x->ent_serial) : NULL;
            if (e && x->joint >= 0 && x->joint < SSB64_JOINTS) {
                Mat43 j = joint_world(e, x->joint);
                f32 rx = e->pose.bone[x->joint].r[0];
                r.z = (j.m[0][2] > 0.0F) ? rx : -rx;
            }
            continue;
        }
        default: continue;   // 0 none
        }
        mat43_mul(&nt, &top, &K);
        top = nt;
    }
    *out = top;
}

static void mfx_pose(const Ssb64Vfx *m, const Mtmpl *t, const Mfx *x, const VfxView *view, MPose *p)
{
    Mat43 world;
    mat_ident(&world);
    for (u32 i = 0; i < t->nnode; i++) {
        const MNode *n = &t->node[i];
        const Mat43 *par = n->parent >= 0 && p->ok[n->parent] ? &p->m[n->parent] : &world;
        u8 tk[3];
        memcpy(tk, n->tk, 3);
        for (int k = 0; k < 3; k++)
            if (x->tk_override[i][k]) tk[k] = x->tk_override[i][k];
        Vec3 tt = x->t[i], rr = x->r[i], ss = x->s[i];
        const AMach *a = &x->jm[i];
        ssb64_am_value(a, 0, &rr.x), ssb64_am_value(a, 1, &rr.y), ssb64_am_value(a, 2, &rr.z);
        ssb64_am_value(a, 4, &tt.x), ssb64_am_value(a, 5, &tt.y), ssb64_am_value(a, 6, &tt.z);
        ssb64_am_value(a, 7, &ss.x), ssb64_am_value(a, 8, &ss.y), ssb64_am_value(a, 9, &ss.z);
        node_matrix(m, x, tk, tt, rr, ss, par, view, &p->m[i]);
        p->ok[i] = true;
    }
}

// --- colour: the N64 combiner reduced to the draw list's mix(env, prim, tex) ---------------------------
// Every input is affine in the texel T (a T + b); (A - B) C + D stays affine unless two factors both hold
// T, which we linearise (T^2 ~ T: exact for the 0/1 masks the effects' textures mostly are).
typedef struct Aff { f32 a, b; } Aff;
typedef struct CCtx {
    f32 prim[4], env[4], shade[4], lod;
    Aff comb[4];                    // the previous cycle's result (r, g, b, a)
    bool uses_ta;                   // the colour reads TEXEL0_ALPHA
    bool uses_t;                    // ... or TEXEL0
} CCtx;

static Aff aff_mul(Aff x, Aff y) { return (Aff){ x.a * y.b + x.b * y.a + x.a * y.a, x.b * y.b }; }

static Aff cin(CCtx *c, u8 code, int ch)
{
    switch (code) {
    case 0: return c->comb[ch];
    case 1: case 2: c->uses_t = true; return (Aff){ 1, 0 };
    case 3: return (Aff){ 0, c->prim[ch] };
    case 4: return (Aff){ 0, c->shade[ch] };
    case 5: return (Aff){ 0, c->env[ch] };
    case 6: return (Aff){ 0, 1 };
    case 8: return c->comb[3];
    case 9: case 10: c->uses_ta = true; return (Aff){ 1, 0 };
    case 11: return (Aff){ 0, c->prim[3] };
    case 12: return (Aff){ 0, c->shade[3] };
    case 13: return (Aff){ 0, c->env[3] };
    case 15: return (Aff){ 0, c->lod };
    case 16: return (Aff){ 0, 0.5F };   // NOISE: its mean
    default: return (Aff){ 0, 0 };
    }
}
static Aff ain(CCtx *c, u8 code)
{
    switch (code) {
    case 0: return c->comb[3];
    case 1: case 2: return (Aff){ 1, 0 };
    case 3: return (Aff){ 0, c->prim[3] };
    case 4: return (Aff){ 0, c->shade[3] };
    case 5: return (Aff){ 0, c->env[3] };
    case 6: return (Aff){ 0, 1 };
    case 15: return (Aff){ 0, c->lod };
    default: return (Aff){ 0, 0 };
    }
}

static void combine(CCtx *c, const RmDraw *d, Aff out[4])
{
    int ncyc = (d->flags & RM_TWO_CYCLE) ? 2 : 1;
    for (int k = 0; k < 4; k++) c->comb[k] = (Aff){ 0, 0 };
    for (int cyc = 0; cyc < ncyc; cyc++) {
        const RmCombine *cc = &d->cc[cyc];
        Aff res[4];
        for (int ch = 0; ch < 3; ch++) {
            Aff A = cin(c, cc->c[0], ch), B = cin(c, cc->c[1], ch), C = cin(c, cc->c[2], ch), D = cin(c, cc->c[3], ch);
            Aff s = { A.a - B.a, A.b - B.b }, p = aff_mul(s, C);
            res[ch] = (Aff){ p.a + D.a, p.b + D.b };
        }
        Aff A = ain(c, cc->a[0]), B = ain(c, cc->a[1]), C = ain(c, cc->a[2]), D = ain(c, cc->a[3]);
        Aff s = { A.a - B.a, A.b - B.b }, p = aff_mul(s, C);
        res[3] = (Aff){ p.a + D.a, p.b + D.b };
        for (int k = 0; k < 4; k++) c->comb[k] = res[k];
    }
    for (int k = 0; k < 4; k++) out[k] = c->comb[k];
}

static u8 c8(f32 v) { return v <= 0.0F ? 0 : v >= 1.0F ? 255 : (u8)(v * 255.0F + 0.5F); }

// The GPU texture of a template's RmModel texture (plain, or with its alpha as its colour).
static u32 tmpl_tex(Ssb64Vfx *m, Mtmpl *t, s32 ti, bool alpha_rgb)
{
    if (ti < 0 || (u32)ti >= t->rm.nt || !m->gpu.tex_create) return 0;
    if (t->ntex_cap < t->rm.nt) {
        u32 cap = t->rm.nt + 8;
        t->tex = realloc(t->tex, sizeof *t->tex * cap * 2);
        memset(t->tex + t->ntex_cap * 2, 0, sizeof *t->tex * (cap - t->ntex_cap) * 2);
        t->ntex_cap = cap;
    }
    u32 *h = &t->tex[(u32)ti * 2 + (alpha_rgb ? 1 : 0)];
    if (!*h) {
        const RmTexture *rt = &t->rm.t[ti];
        if (!rt->rgba) return 0;
        if (!alpha_rgb) {
            *h = m->gpu.tex_create(m->gpu.user, rt->rgba, rt->w, rt->h, false);
        } else {
            size_t n = (size_t)rt->w * rt->h;
            u8 *px = malloc(n * 4);
            for (size_t i = 0; i < n; i++) px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = px[i * 4 + 3] = rt->rgba[i * 4 + 3];
            *h = m->gpu.tex_create(m->gpu.user, px, rt->w, rt->h, false);
            free(px);
        }
    }
    return *h;
}

// --- model effect instances ---------------------------------------------------------------------------------
static void mfx_free(Mfx *x)
{
    free(x->jm);
    free(x->mm);
    memset(x, 0, sizeof *x);
}

// gcPlayAnimAll: every DObj's joint stream and its MObjs' material streams, one frame. GObj.anim_frame is
// the last DObj stream's frame that played (objanim.c gcParseDObjAnimJoint: not on the frame it was attached).
static void mfx_play(Ssb64Vfx *m, Mfx *x)
{
    const Mtmpl *t = &m->tmpl[x->tmpl];
    for (u32 i = 0; i < t->nnode; i++) {
        AMach *a = &x->jm[i];
        f32 w0 = a->wait;
        ssb64_am_step(&m->gm, a);
        if (w0 != ANIM_NULL && w0 != ANIM_CHANGED) x->gobj_frame = a->frame;
        for (s32 k = 0; k < t->node[i].nmobj; k++) ssb64_am_step(&m->gm, &x->mm[i * MAX_MOBJ + (u32)k]);
    }
}

// efManagerMakeEffect: the desc's DObjs at rest with their default streams, played once.
static Mfx *mfx_new(Ssb64Vfx *m, s32 d)
{
    if (d < 0 || d >= SSB64_EFD_COUNT || !tmpl_build(m, d)) return NULL;
    Mfx *x = NULL;
    for (u32 i = 0; i < MAX_MFX && !x; i++)
        if (!m->mfx[i].alive) x = &m->mfx[i];
    if (!x) return NULL;
    const Mtmpl *t = &m->tmpl[d];
    memset(x, 0, sizeof *x);
    x->alive = 1;
    x->tmpl = (s16)d;
    x->inst = m->cur_inst;
    x->ent = -1;
    x->tex_ov = -1;
    x->fade = 1.0F;
    x->jm = calloc(t->nnode, sizeof *x->jm);
    x->mm = calloc((size_t)t->nnode * MAX_MOBJ, sizeof *x->mm);
    bool any = false;
    for (u32 i = 0; i < t->nnode; i++) {
        x->t[i] = t->node[i].t, x->r[i] = t->node[i].r, x->s[i] = t->node[i].s;
        ssb64_am_init(&x->jm[i], t->node[i].anim, false);
        any |= t->node[i].anim != 0;
        for (s32 k = 0; k < t->node[i].nmobj; k++) {
            ssb64_am_init(&x->mm[i * MAX_MOBJ + (u32)k], t->node[i].matanim[k], true);
            any |= t->node[i].matanim[k] != 0;
        }
    }
    if (any) mfx_play(m, x);
    m->st.models++;
    return x;
}

// gcAddAnimJointAll / gcAddAnimAll on a running effect: new streams from the effect's file at frame 0.
static void mfx_set_anims_from(Ssb64Vfx *m, Mfx *x, u32 file, u32 o_anim, u32 o_matanim, bool play)
{
    const Mtmpl *t = &m->tmpl[x->tmpl];
    u32 base = (t->flags & 0x1) ? 1 : 0;
    for (u32 i = base; i < t->nnode; i++) {
        u32 k = i - base;
        if (o_anim) ssb64_am_init(&x->jm[i], rd32(&m->gm, file + o_anim + 4 * k), false);
        if (o_matanim) {
            u32 mats = rd32(&m->gm, file + o_matanim + 4 * k);
            for (s32 j = 0; j < t->node[i].nmobj; j++)
                ssb64_am_init(&x->mm[i * MAX_MOBJ + (u32)j], mats ? rd32(&m->gm, mats + 4 * (u32)j) : 0, true);
        }
    }
    x->gobj_frame = 0.0F;
    if (play) mfx_play(m, x);
}
static void mfx_set_anims(Ssb64Vfx *m, Mfx *x, u32 o_anim, u32 o_matanim)
{
    mfx_set_anims_from(m, x, m->tmpl[x->tmpl].file, o_anim, o_matanim, true);
}

// The first DObj's children in order (DObj.child, then sib_next).
static s32 child_of(const Mtmpl *t, s32 parent, s32 nth)
{
    for (u32 i = 0; i < t->nnode; i++)
        if (t->node[i].parent == parent && nth-- == 0) return (s32)i;
    return -1;
}

// An effect attached to a fighter's joint (DObj.user_data = fp->joints[joint]).
static Mfx *mfx_attach(Ssb64Vfx *m, s32 d, const World *w, s32 ent, s32 joint)
{
    Mfx *x = mfx_new(m, d);
    if (!x) return NULL;
    x->ent = ent;
    x->ent_serial = (w && ent >= 0 && ent < w->nentities) ? w->entities[ent].link.serial : 0;
    x->joint = (s8)joint;
    return x;
}

// The effect's live colours: a draw that carries a sentinel takes the MObj's colour now (its stream's colour
// track, else its rest colour) or the display function's.
static void live_colour(const Mtmpl *t, const Mfx *x, u32 ni, const u8 in[4], bool env, f32 out[4])
{
    const u8 *sent = env ? kSentEnv : kSentPrim;
    u8 c[4];
    if (in[0] == sent[0] && in[1] == sent[1] && (in[2] == 0xFF || in[2] < t->nnode) && (in[3] == 0x7F || (in[3] >= 0x60 && in[3] < 0x60 + MAX_MOBJ))) {
        u32 k = in[3];
        if (in[2] != 0xFF && k != 0x7F) ni = in[2];   // the MObj of the DObj whose list set it
        if (k == 0x7F) {   // the display function's (ImpactWave, the shields), white when it sets none
            const u8 *ov = env ? x->env_all : x->prim_ov;
            bool set = env ? x->env_all_set : x->prim_ov_set;
            if (env && x->env_ov_set[ni]) ov = x->env_ov[ni], set = true;
            if (set) memcpy(c, ov, 4);
            else c[0] = c[1] = c[2] = c[3] = env ? 0 : 255;
        } else {
            k -= 0x60;
            const MNode *n = &t->node[ni];
            memcpy(c, env ? n->mobj[k].env : n->mobj[k].prim, 4);
            const AMach *a = &x->mm[ni * MAX_MOBJ + k];
            int tr = env ? AM_ENV : AM_PRIM;
            if (a->t[tr].kind != AK_NONE) ssb64_am_color(a, tr, c);
            if (env && x->env_ov_set[ni]) memcpy(c, x->env_ov[ni], 3);
        }
    } else {
        memcpy(c, in, 4);
        // a colour the maker gives the MObj (MOBJ_FLAG_ENVCOLOR set at run time) is emitted by the MObj's branch list, after the
        // DObj list's own gDPSetEnvColor, so it wins over that literal: the KO blast's colours by player (efManagerDeadExplodeMakeEffect;
        // its lists set 5136FF / FCF690 / 00FF00, which drew every player's blast green and yellow)
        if (env && x->env_ov_set[ni]) memcpy(c, x->env_ov[ni], 3);
    }
    for (int i = 0; i < 4; i++) out[i] = (f32)c[i] / 255.0F;
}

static void mfx_draw(Ssb64Vfx *m, Mfx *x, const VfxView *view, VfxDrawList *dl)
{
    Mtmpl *t = &m->tmpl[x->tmpl];
    MPose p;
    memset(&p, 0, sizeof p);
    mfx_pose(m, t, x, view, &p);
    f32 fade = x->fade;
    bool hidden[MAX_NODES];   // ref: objdisplay.c gcDrawDObjTree*: DOBJ_FLAG_HIDDEN skips the DObj and its subtree
    for (u32 ni = 0; ni < t->nnode; ni++) {
        const MNode *n = &t->node[ni];
        hidden[ni] = (x->jm[ni].dflags & 2) || (n->parent >= 0 && hidden[n->parent]);
    }
    for (u32 ni = 0; ni < t->nnode; ni++) {
        if (hidden[ni] || (x->jm[ni].dflags & 1)) continue;   // (DOBJ_FLAG_NOTEXTURE: its own list isn't drawn)
        s32 part = node_part(m, t, ni, x);
        if (part < 0) continue;
        const RmPart *rp = &t->rm.p[part];
        for (u32 di = 0; di < rp->ndraws; di++) {
            const RmDraw *d = &t->rm.d[rp->first_draw + di];
            if (!d->count) continue;
            CCtx cc;
            memset(&cc, 0, sizeof cc);
            live_colour(t, x, ni, d->prim, false, cc.prim);
            live_colour(t, x, ni, d->env, true, cc.env);
            if (m->log >= 3)
                fprintf(stderr, "ssb64 vfx: draw %s node %u: at %.0f %.0f %.0f scale %.3f prim %.2f %.2f %.2f %.2f env %.2f %.2f %.2f %.2f fade %.2f\n",
                        kSsb64EfxDescs[x->tmpl].name, ni, (double)p.m[ni].m[3][0], (double)p.m[ni].m[3][1], (double)p.m[ni].m[3][2],
                        (double)row_len(&p.m[ni], 0), (double)cc.prim[0], (double)cc.prim[1], (double)cc.prim[2], (double)cc.prim[3],
                        (double)cc.env[0], (double)cc.env[1], (double)cc.env[2], (double)cc.env[3], (double)fade);
            cc.lod = d->prim_lod;
            // which texture input the colour reads (a dry run of the combine)
            for (int k = 0; k < 4; k++) cc.shade[k] = 1.0F;
            Aff out[4];
            combine(&cc, d, out);
            bool alpha_rgb = cc.uses_ta && !cc.uses_t;
            VfxState st = vfx_state_default();
            st.tex = d->tex[0] >= 0 ? tmpl_tex(m, t, d->tex[0], alpha_rgb) : 0;
            bool has_tex = d->tex[0] >= 0;
            st.blend = (d->flags & RM_BLEND) && d->blend_dst == RM_BF_ONE ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
            st.flags = 0;
            if (d->flags & RM_ZTEST) st.flags |= VFX_ZTEST;
            if ((d->flags & RM_ZWRITE) && !(d->flags & RM_BLEND)) st.flags |= VFX_ZWRITE;
            if (d->flags & RM_FILTER_POINT) st.flags |= VFX_NEAREST;
            u8 ws = d->wrap[0][0], wt = d->wrap[0][1];
            if (ws == RM_WRAP_REPEAT || wt == RM_WRAP_REPEAT) st.flags |= VFX_REPEAT;
            else {
                if (ws == RM_WRAP_MIRROR) st.flags |= VFX_MIRROR_S;
                if (wt == RM_WRAP_MIRROR) st.flags |= VFX_MIRROR_T;
            }
            if (d->flags & RM_ALPHA_TEST) {
                st.cmp0 = VFX_CMP_GEQUAL;
                st.ref0 = c8(d->alpha_ref);
                st.op = 0;
                st.cmp1 = VFX_CMP_ALWAYS;
            }
            bool opaque = !(d->flags & RM_BLEND);
            const f32 *tm = d->texmtx[0];
            // G_CULL_BACK / G_CULL_FRONT: the triangles facing away are left out (the N64's front faces wind counterclockwise)
            u32 nvis = 0;
            static bool vis[8192];
            u32 ntri = d->count / 3;
            bool cull = (d->flags & (RM_CULL_BACK | RM_CULL_FRONT)) && d->count % 3 == 0 && ntri <= SM_ARRAY_COUNT(vis);
            if (cull) {
                for (u32 ti = 0; ti < ntri; ti++) {
                    Vec3 w3[3];
                    for (u32 k = 0; k < 3; k++) {
                        const RmVertex *rv = &t->rm.v[d->first + ti * 3 + k];
                        u32 bone = rv->bone < MAX_NODES ? rv->bone : ni;
                        w3[k] = mat43_apply(&p.m[bone], (Vec3){ rv->pos[0], rv->pos[1], rv->pos[2] });
                    }
                    Vec3 e1 = v3_sub(w3[1], w3[0]), e2 = v3_sub(w3[2], w3[0]);
                    Vec3 nrm = { e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x };
                    Vec3 to_eye = v3_sub(view->eye, w3[0]);
                    f32 facing = nrm.x * to_eye.x + nrm.y * to_eye.y + nrm.z * to_eye.z;
                    vis[ti] = (d->flags & RM_CULL_BACK) ? facing > 0.0F : facing < 0.0F;
                    nvis += vis[ti];
                }
                if (!nvis) continue;
            } else {
                nvis = ntri;
            }
            VfxVert *vv = vfx_dl_tris(dl, &st, cull ? nvis * 3 : d->count);
            u32 oi = 0;
            for (u32 vi = 0; vi < d->count; vi++) {
                if (cull && !vis[vi / 3]) continue;
                const RmVertex *rv = &t->rm.v[d->first + vi];
                u32 bone = rv->bone < MAX_NODES ? rv->bone : ni;
                Vec3 wp = mat43_apply(&p.m[bone], (Vec3){ rv->pos[0], rv->pos[1], rv->pos[2] });
                VfxVert *o = &vv[oi++];
                o->pos[0] = wp.x, o->pos[1] = wp.y, o->pos[2] = wp.z;
                o->uv[0] = tm[0] * rv->uv0[0] + tm[1] * rv->uv0[1] + tm[2];
                o->uv[1] = tm[3] * rv->uv0[0] + tm[4] * rv->uv0[1] + tm[5];
                // the shade input: lighting (a fixed light: the effects' lit materials are few and dim), the
                // vertex colour, or white
                if (d->flags & RM_LIT) {
                    f32 nx = (f32)(s8)rv->color[0] / 127.0F, ny = (f32)(s8)rv->color[1] / 127.0F, nz = (f32)(s8)rv->color[2] / 127.0F;
                    if (t->zb) {   // the RSP turns the normal with the node's matrix before it meets the (world) light
                        const Mat43 *nm = &p.m[bone];
                        f32 wx = nx * nm->m[0][0] + ny * nm->m[1][0] + nz * nm->m[2][0];
                        f32 wy = nx * nm->m[0][1] + ny * nm->m[1][1] + nz * nm->m[2][1];
                        f32 wz = nx * nm->m[0][2] + ny * nm->m[1][2] + nz * nm->m[2][2];
                        f32 wl = sqrtf(wx * wx + wy * wy + wz * wz);
                        if (wl > 1e-6F) nx = wx / wl, ny = wy / wl, nz = wz / wl;
                    }
                    f32 dl = fmaxf(0.0F, 0.5F * ny + 0.866F * nz);
                    if (t->zb && d->mlcol[3]) {   // the colours its material set (gSPLightColor: LIGHT_1 the diffuse, LIGHT_2 the ambient light)
                        // (only for the entrance models checked against frames: the other effects keep the stand-in light)
                        for (int k = 0; k < 3; k++) cc.shade[k] = fminf(1.0F, ((f32)d->mlamb[k] + (f32)d->mlcol[k] * dl) / 255.0F);
                    } else {
                        f32 l = 0.55F + 0.45F * dl;
                        cc.shade[0] = cc.shade[1] = cc.shade[2] = l;
                    }
                    cc.shade[3] = (f32)rv->color[3] / 255.0F;
                } else if (d->flags & RM_SHADE) {
                    for (int k = 0; k < 4; k++) cc.shade[k] = (f32)rv->color[k] / 255.0F;
                } else {
                    for (int k = 0; k < 4; k++) cc.shade[k] = 1.0F;
                }
                combine(&cc, d, out);
                for (int k = 0; k < 4; k++) {
                    f32 hi = has_tex ? out[k].a + out[k].b : out[k].a + out[k].b, lo = has_tex ? out[k].b : hi;
                    if (k == 3) {
                        if (opaque && !(d->flags & RM_ALPHA_TEST)) hi = lo = 1.0F;   // (a cut-out keeps its alpha for the test)
                        hi *= fade, lo *= fade;
                    }
                    o->prim[k] = c8(hi);
                    o->env[k] = c8(lo);
                }
            }
        }
    }
}

// One frame of a model effect's update (the desc's proc_update). False: it ended.
static bool mfx_update(Ssb64Vfx *m, Mfx *x)
{
    const Mtmpl *t = &m->tmpl[x->tmpl];
    if (x->fading) {
        x->fade -= 1.0F / (f32)FADE_FRAMES;
        if (x->fade <= 0.0F) return false;
    }
    if (x->ent >= 0 && !fighter_at(m->w, x->ent, x->ent_serial) && m->w) return false;   // its fighter is gone
    Vec3 *t0 = &x->t[0];
    switch (t->up) {
    case UP_HAVE_STRUCT:   // efManagerHaveStructProcUpdate
        mfx_play(m, x);
        return x->gobj_frame > 0.0F;
    case UP_NO_EJECT: case UP_PLAY_ONLY:
        mfx_play(m, x);
        return true;
    case UP_VEL_ADD_DESTROY: {   // efManagerVelAddDestroyAnimEnd: ends with the first MObj's stream
        mfx_play(m, x);
        const AMach *a = &x->mm[0];
        // dobj->mobj->anim_frame <= 0: the stream's end, and also a looping stream's restart (SetAnim leaves
        // the frame at -wait, 0): ShockSmall's material loops, so it ends after one pass (an electric hit's
        // shocks used to stay on the victim for good)
        if (a->frame <= 0.0F) return false;
        t0->x += x->vel.x, t0->y += x->vel.y;
        return true;
    }
    case UP_FLY_ORBS:   // efManagerDamageFlyOrbsProcUpdate
        mfx_play(m, x);
        if (--x->life < 0) return false;
        t0->x += x->vel.x, t0->y += x->vel.y;
        x->vel.y -= SSB64_EFCOMMON_DAMAGEFLYORBS_VEL_SUB;
        return true;
    case UP_FLY_SPARKS:   // efManagerDamageFlySparksProcUpdate
        mfx_play(m, x);
        if (x->gobj_frame <= 0.0F) return false;
        t0->x += x->vel.x, t0->y += x->vel.y;
        if (x->timer) x->timer--, x->vel.x += x->add.x, x->vel.y += x->add.y;
        return true;
    case UP_IMPACT_WAVE:   // efManagerImpactWaveProcUpdate
        mfx_play(m, x);
        if (x->gobj_frame <= 0.0F) return false;
        x->alpha -= x->decay;
        x->alpha = x->alpha > 255.0F ? 255.0F : x->alpha < 0.0F ? 0.0F : x->alpha;
        x->prim_ov[3] = (u8)(s32)x->alpha;
        return true;
    case UP_STAR_ROD:   // efManagerStarRodSparkProcUpdate
        mfx_play(m, x);
        if (x->gobj_frame <= 0.0F) return false;
        if (x->timer) x->timer--, x->vel.x += x->add.x;
        t0->x += x->vel.x;
        return true;
    case UP_REFLECTOR:   // efManagerFoxReflectorProcUpdate
        mfx_play(m, x);
        if (x->gobj_frame <= 0.0F) {
            if (x->index == 0 || x->index == 2) x->index = 1, mfx_set_anims(m, x, kReflectorAnim[1], 0);
            else if (x->index == 3) return false;
        }
        if (x->status != 4 && x->status >= 0 && x->status < 4) {
            x->index = x->status;
            mfx_set_anims(m, x, kReflectorAnim[x->status], 0);
            x->status = 4;
        }
        return true;
    case UP_SHIELD: {   // efManagerShieldProcUpdate (is_damage_shield: the shield stun's first frame)
        const Entity *e = fighter_at(m->w, x->ent, x->ent_serial);
        bool hit = e && e->sm.id == SSB64_ST_GUARDSETOFF && e->sm.frame <= 1;
        s32 id = hit ? 4 : (x->player >= 0 && x->player < 4 ? x->player : 3);
        if (t->disp == DISP_SHIELD) {   // efManagerShieldProcDisplay
            memcpy(x->prim_ov, kShieldPrim[id], 3), x->prim_ov[3] = 0xC0, x->prim_ov_set = 1;
            memcpy(x->env_all, kShieldEnv[id], 3), x->env_all[3] = 0xC0, x->env_all_set = 1;
        } else if (e) {   // efManagerYoshiShieldProcDisplay: the egg darkens with the shield's health
            f32 blend = 1.0F - (e->hit.shield.health / 55.0F);
            if (blend < 0.0F) blend = 0.0F;
            x->env_all[0] = (u8)(0xAE * blend), x->env_all[1] = (u8)(0xD6 * blend), x->env_all[2] = (u8)(0xD6 * blend);
            x->env_all[3] = 0, x->env_all_set = 1;
        }
        return true;
    }
    case UP_EGGLAY:   // efManagerYoshiEggLayProcUpdate: the throw plays once, then the wait loops; the break is the sim's
        if (x->status >= 0 && x->status < 3 && x->status != x->index) {
            x->index = x->status;
            mfx_set_anims(m, x, kEggLayAnim[x->index], 0);
        }
        mfx_play(m, x);
        if (x->index == 2 && x->gobj_frame <= 0.0F) x->index = 0, x->status = 0, mfx_set_anims(m, x, kEggLayAnim[0], 0);
        return true;
    case UP_PLANK:   // itBoxContainerSmashUpdateEffect (one piece: the DObj's scale is its velocity, anim_wait / speed / frame its spin)
        if (--x->life <= 0) return false;
        x->vel.y -= 1.3F;
        t0->x += x->vel.x, t0->y += x->vel.y, t0->z += x->vel.z;
        x->r[0].x += x->add.x, x->r[0].y += x->add.y, x->r[0].z += x->add.z;
        return true;
    case UP_CHILD_END:   // efManagerFoxEntryArwingProcUpdate / efManagerCaptainEntryCarProcUpdate: dobj->child->anim_frame <= 0
        mfx_play(m, x);
        return t->nnode < 2 || x->jm[1].frame > 0.0F;
    case UP_THUNDER_TRAIL:   // efManagerPikachuThunderTrailProcUpdate
        if (x->life == 0) return false;
        x->life--;
        if (x->tex_ov != 3) {
            if (x->life == 0) x->tex_ov = 3, x->r[0].z = DTOR(180.0F);
            else x->tex_ov = (s16)rnd_int(m, 3);
        }
        return true;
    case UP_LIFETIME:   // func_ovl2_801017E8
        mfx_play(m, x);
        if (x->life == 0) return false;
        x->life--;
        return true;
    case UP_VULCAN_JAB: case UP_NONE: default:
        mfx_play(m, x);
        return x->gobj_frame > 0.0F || t->up == UP_NONE;
    }
}

// --- the model effects of efmanager.c ----------------------------------------------------------------------
static f32 scale5(s32 size, f32 up) { return size < 5 ? ((f32)(5 - size) * -0.08F) + 1.0F : ((f32)(size - 5) * up) + 1.0F; }

static void fx_damage_slash(Ssb64Vfx *m, Vec3 pos, s32 size, f32 rotate)   // efManagerDamageSlashMakeEffect
{
    Mfx *x = mfx_new(m, SSB64_EFD_DamageSlash);
    if (!x) return;
    x->t[0] = pos;
    x->r[0].z = rotate;
    x->s[0].x = x->s[0].y = scale5(size, 0.18F);
}

static void fx_shock_small(Ssb64Vfx *m, Vec3 pos)   // efManagerShockSmallMakeEffect
{
    Mfx *x = mfx_new(m, SSB64_EFD_ShockSmall);
    if (!x) return;
    pos.x += (rnd(m) * SSB64_EFCOMMON_SHOCKSMALL_OFF_BASE) + SSB64_EFCOMMON_SHOCKSMALL_OFF_ADD;
    pos.y += (rnd(m) * SSB64_EFCOMMON_SHOCKSMALL_OFF_BASE) + SSB64_EFCOMMON_SHOCKSMALL_OFF_ADD;
    x->t[0] = pos;
    x->vel = (Vec3){ 0, 0, 0 };
    x->s[0].x = x->s[0].y = (rnd(m) * SSB64_EFCOMMON_SHOCKSMALL_SCALE_BASE) + SSB64_EFCOMMON_SHOCKSMALL_SCALE_ADD;
    x->r[0].z = rnd(m) * DTOR(360.0F);
}

static void fx_impact_wave(Ssb64Vfx *m, Vec3 pos, s32 index, f32 rotate)   // efManagerImpactWaveMakeEffect
{
    Mfx *x = mfx_new(m, SSB64_EFD_ImpactWave);
    if (!x) return;
    x->t[0] = pos;
    x->r[0].z = rotate;
    x->index = index < 0 || index > 4 ? 4 : index;
    x->alpha = 255.0F;
    x->decay = 127.0F / 11.0F;
    memcpy(x->prim_ov, kImpactWavePrim[x->index], 3);
    x->prim_ov[3] = 0xFF;
    x->prim_ov_set = 1;
    x->env_all[0] = x->env_all[1] = x->env_all[2] = 0, x->env_all[3] = 0xFF, x->env_all_set = 1;
}

static void fx_spawner(Ssb64Vfx *m, u8 kind, Vec3 pos, s32 lr)   // efManagerDamageSpawn{Orbs,Sparks,MDust}MakeEffect
{
    for (u32 i = 0; i < MAX_SPW; i++) {
        Spw *s = &m->spw[i];
        if (s->alive) continue;
        s->alive = 1;
        s->kind = kind;
        s->inst = m->cur_inst;
        s->pos = pos;
        s->lr = lr;
        s->life = kind == SPW_ORBS ? (rnd_int(m, 3) * 4) + 4 : kind == SPW_SPARKS ? SSB64_EFCOMMON_DAMAGESPAWNSPARK_LIFETIME
                                                                                 : SSB64_EFCOMMON_DAMAGESPAWNMDUST_LIFETIME;
        return;
    }
}

// One frame of a spawner (efManagerDamageSpawn*ProcUpdate). False: it ended.
static bool spw_update(Ssb64Vfx *m, Spw *s)
{
    u32 saved = m->cur_inst;
    m->cur_inst = s->inst;
    if (s->kind == SPW_ORBS) {
        if (!(s->life % SSB64_EFCOMMON_DAMAGESPAWNORBS_LIFETIME_RANDOM_MOD)) {
            Mfx *x = mfx_new(m, SSB64_EFD_DamageFlyOrbs);
            if (x) {
                x->t[0] = s->pos;
                x->s[0].x = x->s[0].y = (rnd(m) * SSB64_EFCOMMON_DAMAGESPAWNORBS_SCALE_BASE) + SSB64_EFCOMMON_DAMAGESPAWNORBS_SCALE_ADD;
                f32 vel = (rnd(m) * SSB64_EFCOMMON_DAMAGESPAWNORBS_VEL_BASE) + SSB64_EFCOMMON_DAMAGESPAWNORBS_VEL_ADD;
                f32 angle = (rnd(m) * SSB64_EFCOMMON_DAMAGESPAWNORBS_ANGLE_BASE) + SSB64_EFCOMMON_DAMAGESPAWNORBS_ANGLE_ADD1 +
                            SSB64_EFCOMMON_DAMAGESPAWNORBS_ANGLE_ADD2;
                x->vel = (Vec3){ cosf(angle) * vel, sinf(angle) * vel, 0 };
                x->life = rnd_int(m, SSB64_EFCOMMON_DAMAGESPAWNORBS_LIFETIME_RANDOM_MOD) + SSB64_EFCOMMON_DAMAGESPAWNORBS_LIFETIME_ADD;
            }
        }
    } else if (!(s->life % SSB64_EFCOMMON_DAMAGESPAWNSPARK_LIFETIME_MOD)) {
        Mfx *x = mfx_new(m, s->kind == SPW_SPARKS ? SSB64_EFD_DamageFlySparks : SSB64_EFD_DamageFlyMDust);
        if (x) {
            x->t[0] = s->pos;
            x->r[0].z = rnd(m) * DTOR(360.0F);
            s32 idx = -(s->life / SSB64_EFCOMMON_DAMAGESPAWNSPARK_LIFETIME_MOD) + (SSB64_EFCOMMON_DAMAGESPAWNSPARK_LIFETIME_MOD / 2);
            f32 angle = DTOR(kSpawnSparkAngles[idx < 0 ? 0 : idx > 2 ? 2 : idx]);
            x->vel = (Vec3){ cosf(angle) * SSB64_EFCOMMON_DAMAGESPAWNSPARK_VEL_BASE * (f32)s->lr,
                             sinf(angle) * SSB64_EFCOMMON_DAMAGESPAWNSPARK_VEL_BASE, 0 };
            x->add = (Vec3){ -x->vel.x * SSB64_EFCOMMON_DAMAGESPAWNSPARK_VEL_ADD, -x->vel.y * SSB64_EFCOMMON_DAMAGESPAWNSPARK_VEL_ADD, 0 };
            x->timer = SSB64_EFCOMMON_DAMAGESPAWNSPARK_ADD_TIMER;
        }
    }
    m->cur_inst = saved;
    return --s->life >= 0;
}

static void fx_dead_explode(Ssb64Vfx *m, Vec3 pos, s32 player, u32 type)   // efManagerDeadExplodeMakeEffect
{
    player &= 3;
    type &= 3;
    SptXf *xf = ptcl_xf(m, SPT_GENLINK(1), kDeadGenID[((type % 2) * 4) + (u32)player], SPT_XF_READY, pos, NULL, 0, 0);
    if (xf) xf->rotate.z = DTOR(kDeadRotateD[type]);
    Mfx *x = mfx_new(m, SSB64_EFD_DeadExplode);
    if (!x) return;
    mfx_set_anims(m, x, 0, kDeadMatAnim[player]);   // dEFManagerDeadExplodeMatAnimJoints[player]
    x->t[0] = pos;
    x->r[0].z = DTOR(kDeadRotateD[type]);
    // the child's and the second sibling's MObj environment colours (MOBJ_FLAG_ENVCOLOR set on them)
    const Mtmpl *t = &m->tmpl[x->tmpl];
    s32 c = child_of(t, 0, 0), s = child_of(t, 0, 2);
    if (c >= 0) memcpy(x->env_ov[c], kDeadChildEnv[player], 3), x->env_ov_set[c] = 1;
    if (s >= 0) memcpy(x->env_ov[s], kDeadSibEnv[player], 3), x->env_ov_set[s] = 1;
}

static void fx_at_desc(Ssb64Vfx *m, s32 d, Vec3 pos, f32 rot_y)   // CatchSwirl, ReflectBreak, ThunderJolt and the like
{
    Mfx *x = mfx_new(m, d);
    if (!x) return;
    x->t[0] = pos;
    x->r[0].y = rot_y;
}

// --- the match start's entrance effects (ref: ftCommonAppearSetStatus -> efManager*Entry*MakeEffect) ---------------
// Offsets in the effect files the makers pick by lr or add by hand (the ll* symbols of the matching build).
#define KIRBY_ENTRY_STAR_R_ANIM 0x1EA0                 // llKirbySpecial2EntryStarRAnimJoint (the desc's own is the L one)
#define MBALL_THROWN_R_ANIM 0x9690                     // llITCommonDataMBallThrownRAnimJoint / ...RMatAnimJoint (the desc's L: 0x95E0, 0x9740)
#define MBALL_THROWN_R_MATANIM 0x9810
#define FOX_SPECIAL2_FILE 0x15Au                       // gFTDataFoxSpecial2: the Arwing's entrance streams (its desc is FoxSpecial3's)
#define FOX_ENTRY_ARWING_L_ANIM 0x590                  // llFoxSpecial2EntryArwingLAnimJoint / ...RAnimJoint
#define FOX_ENTRY_ARWING_R_ANIM 0x9E0
#define FOX_BURNER_ANIM 0x2E74                         // llFoxSpecial3_2E74_AnimJoint: one stream, in the desc's file
#define CAPTAIN_CAR_ANIMS 0x6200                       // llCaptainSpecial2_6200_AnimJoint: a stream per DObj of the car
#define CAPTAIN_CAR_WHEEL_ANIM_A 0x6518                // llCaptainSpecial2_6518_AnimJoint, _6598_: single streams of the wheels
#define CAPTAIN_CAR_WHEEL_ANIM_B 0x6598

// The desc's DObjs at the fighter's spawn point (the root's translate).
static Mfx *fx_entry(Ssb64Vfx *m, s32 d, Vec3 pos)
{
    Mfx *x = mfx_new(m, d);
    if (x) x->t[0] = pos;
    return x;
}

// The nth DObj of the sibling list `node` is in, counted from `node` (DObj.sib_next, n times).
static s32 sib_of(const Mtmpl *t, s32 node, s32 nth)
{
    if (node < 0) return -1;
    s32 parent = t->node[node].parent, seen = 0;
    for (u32 i = (u32)node; i < t->nnode; i++) {
        if (t->node[i].parent != parent) continue;
        if (seen++ == nth) return (s32)i;
    }
    return -1;
}

// ref: itbox.c:itBoxContainerSmashMakeEffect (ITCONTAINER_EFFECT_COUNT 7 pieces, ITCONTAINER_GFX_LIFETIME 90 frames; the
// game's random draws are the presentation's, divergence ssb64.vfx.rng)
static void fx_box_smash(Ssb64Vfx *m, Vec3 pos)
{
    for (int i = 0; i < 7; i++) {
        Mfx *x = mfx_new(m, SSB64_EFD_BoxSmash);
        if (!x) return;
        x->t[0] = pos;
        x->vel = (Vec3){ rnd(m) * 48.0F - 24.0F, rnd(m) * 50.0F + 10.0F, rnd(m) * 32.0F - 16.0F };
        x->add = (Vec3){ DTOR(rnd(m) * 100.0F - 50.0F), DTOR(rnd(m) * 100.0F - 50.0F), DTOR(rnd(m) * 100.0F - 50.0F) };
        x->life = 90;
    }
}

static void fx_entry_effect(Ssb64Vfx *m, u32 efx, Vec3 pos, s32 lr)
{
    Mfx *x = NULL;
    switch (efx) {
    case SSB64_EFX_ENTRY_DOKAN: fx_entry(m, SSB64_EFD_MarioEntryDokan, pos); break;
    case SSB64_EFX_ENTRY_TARU: fx_entry(m, SSB64_EFD_DonkeyEntryTaru, pos); break;
    case SSB64_EFX_ENTRY_POINT: fx_entry(m, SSB64_EFD_SamusEntryPoint, pos); break;
    case SSB64_EFX_ENTRY_LINK_WAVE: fx_entry(m, SSB64_EFD_LinkEntryWave, pos); break;
    case SSB64_EFX_ENTRY_LINK_BEAM: fx_entry(m, SSB64_EFD_LinkEntryBeam, pos); break;
    case SSB64_EFX_ENTRY_EGG: fx_entry(m, SSB64_EFD_YoshiEntryEgg, pos); break;
    case SSB64_EFX_ENTRY_MBALL_RAYS: fx_entry(m, SSB64_EFD_MBallRays, pos); break;
    case SSB64_EFX_ENTRY_STAR:   // efManagerKirbyEntryStarMakeEffect: the R stream for lr +1 (the desc's own is L)
        x = fx_entry(m, SSB64_EFD_KirbyEntryStar, pos);
        if (x && lr == +1) mfx_set_anims(m, x, KIRBY_ENTRY_STAR_R_ANIM, 0);
        break;
    case SSB64_EFX_ENTRY_MBALL:   // efManagerMBallThrownMakeEffect: R / L streams and materials
        x = fx_entry(m, SSB64_EFD_MBallThrown, pos);
        if (x && lr == +1) mfx_set_anims(m, x, MBALL_THROWN_R_ANIM, MBALL_THROWN_R_MATANIM);
        break;
    case SSB64_EFX_ENTRY_ARWING: {   // efManagerFoxEntryArwingMakeEffect
        x = fx_entry(m, SSB64_EFD_FoxEntryArwing, pos);
        if (!x) break;
        const Mtmpl *t = &m->tmpl[x->tmpl];
        // what = dobj->child->child->child->sib_next x 6 ->child: the burner's glow, a camera-facing DObj with a stream
        s32 n = child_of(t, 0, 0);                 // dobj->child
        n = n >= 0 ? child_of(t, n, 0) : -1;       // ->child
        n = n >= 0 ? child_of(t, n, 0) : -1;       // ->child
        n = sib_of(t, n, 6);                       // ->sib_next x 6
        s32 what = n >= 0 ? child_of(t, n, 0) : -1;
        if (what >= 0) {
            x->tk_override[what][2] = 44;          // gcAddXObjForDObjFixed(what, 0x2C): a third one (Tra and the recalculation are the desc's)
            ssb64_am_init(&x->jm[what], t->file + FOX_BURNER_ANIM, false);
        }
        u32 fox2 = file_v(m, FOX_SPECIAL2_FILE);
        if (fox2) mfx_set_anims_from(m, x, fox2, lr == +1 ? FOX_ENTRY_ARWING_R_ANIM : FOX_ENTRY_ARWING_L_ANIM, 0, false);
        mfx_play(m, x);                            // (gcPlayAnimAll once, after all of them are added)
        break;
    }
    case SSB64_EFX_ENTRY_CAR: {   // efManagerCaptainEntryCarMakeEffect
        x = fx_entry(m, SSB64_EFD_CaptainEntryCar, pos);
        if (!x) break;
        const Mtmpl *t = &m->tmpl[x->tmpl];
        mfx_set_anims_from(m, x, t->file, CAPTAIN_CAR_ANIMS, 0, false);   // gcAddAnimJointAll: a stream per DObj
        // the wheels: node_dobj = dobj->child->child->child, then four times (the XObj and stream on it, a second stream on
        // the next sibling)
        s32 n = child_of(t, 0, 0);
        n = n >= 0 ? child_of(t, n, 0) : -1;
        n = n >= 0 ? child_of(t, n, 0) : -1;
        for (s32 i = 0; i < 4 && n >= 0; i++) {
            x->tk_override[n][1] = 44;   // nGCMatrixKindRecalcRotRpyRSca
            ssb64_am_init(&x->jm[n], t->file + CAPTAIN_CAR_WHEEL_ANIM_A, false);
            n = sib_of(t, n, 1);
            if (n < 0) break;
            ssb64_am_init(&x->jm[n], t->file + CAPTAIN_CAR_WHEEL_ANIM_B, false);
            n = sib_of(t, n, 1);
        }
        mfx_play(m, x);
        if (lr == -1) x->r[0].y = DTOR(180.0F);
        break;
    }
    default: m->st.unknown++; break;
    }
}

// --- the fighters' attached effects (efManager*MakeEffect(fighter_gobj)) --------------------------------------
static s32 fighter_kind(const World *w, const Entity *e) { return ssb64_char(w, e)->base.kind; }

static bool has_attached(const Ssb64Vfx *m, s32 ent, u32 efx);
static void fx_attached(Ssb64Vfx *m, const World *w, s32 ent, u32 efx, Vec3 off, s32 i1, f32 f1)
{
    const Entity *e = w && ent >= 0 && ent < w->nentities ? &w->entities[ent] : NULL;
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64) return;
    f32 lr = (f32)e->posture.facing;
    Mfx *x = NULL;
    switch (efx) {
    case SSB64_EFX_SHIELD:   // efManagerShieldMakeEffect: on YRotN, the player's colours
        x = mfx_attach(m, SSB64_EFD_Shield, w, ent, SSB64_JOINT_YROTN);
        if (x) x->player = e->fighter.port;
        break;
    case SSB64_EFX_YOSHI_SHIELD:
        x = mfx_attach(m, SSB64_EFD_YoshiShield, w, ent, SSB64_JOINT_YROTN);
        if (x) x->s[0].x = x->s[0].y = 1.5F, x->player = e->fighter.port;
        break;
    case SSB64_EFX_FOX_REFLECTOR:
        x = mfx_attach(m, SSB64_EFD_FoxReflector, w, ent, SSB64_JOINT_TOPN);
        if (x) x->index = 0, x->status = 4;
        break;
    case SSB64_EFX_CAPTAIN_FALCON_PUNCH: {
        s32 k = fighter_kind(w, e);
        x = mfx_attach(m, SSB64_EFD_CaptainFalconPunch, w, ent, k == 7 ? 16 : 30);
        if (x) x->r[0].y = lr * DTOR(-90.0F);
        break;
    }
    case SSB64_EFX_CAPTAIN_FALCON_KICK:
        x = mfx_attach(m, SSB64_EFD_CaptainFalconKick, w, ent, 23);
        if (x) {
            x->r[0].y = lr * DTOR(90.0F);
            if (e->sm.id == 233) x->r[0].z = -lr * DTOR(60.0F);   // nFTCaptainStatusSpecialAirLw
        }
        break;
    case SSB64_EFX_PURIN_SING: {   // efManagerPurinSingMakeEffect: the children's extra transforms
        x = mfx_attach(m, SSB64_EFD_PurinSing, w, ent, SSB64_JOINT_TOPN);
        if (!x) break;
        const Mtmpl *t = &m->tmpl[x->tmpl];
        s32 c0 = child_of(t, 0, 0), c1 = child_of(t, 0, 1);
        if (c0 >= 0) x->tk_override[c0][1] = 0x46;
        if (c1 >= 0) {
            x->tk_override[c1][1] = 26;
            for (s32 g = 0; g < 3; g++) {
                s32 gc = child_of(t, c1, g);
                if (gc >= 0) x->tk_override[gc][1] = 0x2A;
            }
        }
        break;
    }
    case SSB64_EFX_YOSHI_EGG_LAY: {   // efManagerYoshiEggLayMakeEffect: on TopN, the size of the fighter's egg, the Throw animation first
        x = mfx_attach(m, SSB64_EFD_YoshiEggLay, w, ent, SSB64_JOINT_TOPN);
        if (!x) break;
        x->index = x->status = 2;
        x->s[0].x = x->s[0].y = f1;
        x->s[0].z = 1.0F;
        // dobj->child->child: its first transform becomes Tra and a camera-facing one (0x2E) follows (the shell's sprite)
        const Mtmpl *t = &m->tmpl[x->tmpl];
        s32 c = child_of(t, 0, 0), gc = c >= 0 ? child_of(t, c, 0) : -1;
        if (gc >= 0) x->tk_override[gc][0] = 18, x->tk_override[gc][1] = 0x2E;
        break;
    }
    case SSB64_EFX_NESS_PSYCHIC_MAGNET:   // (ftNessSpecialLwInitVars: only when fp->is_effect_attach is clear)
        if (!has_attached(m, ent, SSB64_EFX_NESS_PSYCHIC_MAGNET)) x = mfx_attach(m, SSB64_EFD_NessPsychicMagnet, w, ent, SSB64_JOINT_TOPN);
        break;
    case SSB64_EFX_NESS_PK_THUNDER_WAVE:
        x = mfx_attach(m, SSB64_EFD_NessPKThunderWave, w, ent, 5);
        if (x) x->r[0].y = lr * DTOR(90.0F), x->t[0].z = 0.0F;
        break;
    case SSB64_EFX_KIRBY_CUTTER_UP: case SSB64_EFX_KIRBY_CUTTER_DOWN:
        x = mfx_attach(m, efx == SSB64_EFX_KIRBY_CUTTER_UP ? SSB64_EFD_KirbyCutterUp : SSB64_EFD_KirbyCutterDown, w, ent, SSB64_JOINT_TOPN);
        if (x) x->r[0].y = lr * DTOR(90.0F);
        break;
    case SSB64_EFX_KIRBY_CUTTER_DRAW: x = mfx_attach(m, SSB64_EFD_KirbyCutterDraw, w, ent, 17); break;
    case SSB64_EFX_KIRBY_CUTTER_TRAIL:
        x = mfx_attach(m, SSB64_EFD_KirbyCutterTrail, w, ent, 17);
        if (x) x->r[0].y = lr * DTOR(90.0F);
        break;
    case SSB64_EFX_LINK_SPIN_ATTACK:
        x = mfx_attach(m, SSB64_EFD_LinkSpinAttack, w, ent, SSB64_JOINT_TOPN);
        if (x) x->r[0].y = lr > 0.0F ? DTOR(30.0F) : DTOR(210.0F);
        break;
    case SSB64_EFX_SAMUS_GRAPPLE_BEAM_GLOW: x = mfx_attach(m, SSB64_EFD_SamusGrappleBeam, w, ent, 23); break;
    case SSB64_EFX_REBIRTH_HALO: {   // efManagerRebirthHaloMakeEffect: the child at the halo's size
        x = mfx_attach(m, SSB64_EFD_RebirthHalo, w, ent, SSB64_JOINT_TOPN);
        if (!x) break;
        s32 c = child_of(&m->tmpl[x->tmpl], 0, 0);
        if (c >= 0) x->s[c] = (Vec3){ f1, f1, f1 };
        break;
    }
    case SSB64_EFX_PIKACHU_THUNDER_SHOCK: {   // efManagerPikachuThunderShockMakeEffect
        x = mfx_attach(m, SSB64_EFD_PikachuThunderShock, w, ent, SSB64_JOINT_TOPN);
        if (!x) break;
        const Mtmpl *t = &m->tmpl[x->tmpl];
        s32 c = child_of(t, 0, 0), gc = c >= 0 ? child_of(t, c, 0) : -1;
        if (c >= 0) x->t[c] = (Vec3){ e->posture.facing == -1 ? -off.x : off.x, off.y, off.z };
        if (gc >= 0) x->tk_override[gc][1] = 0x2E;
        if (i1 == 1 || i1 == 2) mfx_set_anims(m, x, kThunderShockAnim[i1 - 1][0], kThunderShockAnim[i1 - 1][1]);
        break;
    }
    default: return;
    }
    if (x) {
        Inst *in = inst_get(m, m->cur_inst);
        if (in) in->attached = 1, in->efx = efx;
    }
}

// ftParamProcStopEffect: the fighter's attached effects end (or one kind of them).
static void stop_attached(Ssb64Vfx *m, s32 ent, u32 efx)
{
    for (u32 i = 0; i < MAX_MFX; i++) {
        Mfx *x = &m->mfx[i];
        if (!x->alive || x->ent != ent) continue;
        Inst *in = inst_get(m, x->inst);
        if (efx != SSB64_EFX_NONE && in && in->efx != efx) continue;
        mfx_free(x);
    }
}
static bool has_attached(const Ssb64Vfx *m, s32 ent, u32 efx)
{
    for (u32 i = 0; i < MAX_MFX; i++) {
        const Mfx *x = &m->mfx[i];
        if (!x->alive || x->ent != ent) continue;
        for (u32 k = 0; k < MAX_INST; k++)
            if (m->inst[k].id == x->inst && m->inst[k].efx == efx) return true;
    }
    return false;
}

// --- ftParamMakeEffect (ref: src/ft/ftparam.c) ----------------------------------------------------------------
// The fighter an effect is made for: a match fighter (the World's) or the puppet (ssb64_vfx_puppet: a posed body with no
// World, the select and results screens' demo fighter).
typedef struct FtSrc {
    const Mat43 *joint;       // [SSB64_JOINTS] the joints' world matrices
    DataPtr attr;             // FTAttributes; NULL the puppet's (none read: the item light joint 0, size 1, effect joints 0)
    s32 kind, port;
    u8 *effect_joint;         // ftParamGetEffectJointPosition's cycle
    bool on_floor;            // grounded on a floor line (the impact wave's angle)
    Vec2 floor_n;
} FtSrc;

static bool src_of(Ssb64Vfx *m, const World *w, s32 ent, FtSrc *o)
{
    memset(o, 0, sizeof *o);
    if (ent == SSB64_VFX_PUPPET && m->puppet.on) {
        o->joint = m->puppet.joint, o->kind = m->puppet.kind, o->port = 0, o->effect_joint = &m->puppet.effect_joint;
        o->on_floor = true, o->floor_n = (Vec2){ 0.0F, 1.0F };   // (the demo fighter stands on a flat floor)
        return true;
    }
    const Entity *e = w && ent >= 0 && ent < w->nentities ? &w->entities[ent] : NULL;
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64) return false;
    if (!entity_char(w, e)) return false;   // (no character data bound yet: the app's first frame of a world feed)
    o->joint = xt(e)->world, o->attr = ssb64_attr(w, e), o->kind = fighter_kind(w, e), o->port = e->fighter.port;
    o->effect_joint = &m->effect_joint[ent];
    o->on_floor = e->situation == SM_GROUND && e->coll.floor_line >= 0, o->floor_n = e->coll.floor_normal;
    return true;
}

static Vec3 joint_pos(const FtSrc *o, s32 j, Vec3 off)
{
    if (j < 0 || j >= SSB64_JOINTS) j = 0;
    return mat43_apply(&o->joint[j], off);
}

static void ft_param_effect(Ssb64Vfx *m, const FtSrc *o, u32 effect_id, s32 joint, Vec3 off, Vec3 rng, s32 lr, bool scale_pos, u32 flag)
{
    DataPtr attr = o->attr;
    s32 fkind = o->kind;
    if (joint == -2) joint = attr ? FTAttributes_joint_itemlight_id(attr) : 0;   // ftParamGetJointID
    if (effect_id == SSB64_EFK_CHARGE_SPARKLE) {   // the charge's sparkle where the fighter holds its charge
        if (fkind == 3) joint = 16, off = (Vec3){ 180.0F, 0, 0 };
        else if (fkind == 2) joint = 16, off = (Vec3){ 100.0F, 0, 0 };
        else if (fkind == 8) joint = 16, off = (Vec3){ 50.0F, 0, 0 };
    }
    Vec3 pos = { 0, 0, 0 };
    if (joint != -1) {
        pos = off;
        if (rng.x != 0.0F) pos.x += (rnd(m) - 0.5F) * (rng.x * 2.0F);
        if (rng.y != 0.0F) pos.y += (rnd(m) - 0.5F) * (rng.y * 2.0F);
        if (rng.z != 0.0F) pos.z += (rnd(m) - 0.5F) * (rng.z * 2.0F);
        if (scale_pos && attr) {
            f32 s = 1.0F / FTAttributes_size(attr);
            pos.x *= s, pos.y *= s, pos.z *= s;
        }
        pos = joint_pos(o, joint, pos);
    }
    // ftParamGetEffectJointPosition: one of the fighter's effect joints, in turn (the cycle is ours)
    Vec3 epos = pos;
    if (effect_id == SSB64_EFK_DAMAGE_NORMAL || (effect_id >= SSB64_EFK_FLAME_LR && effect_id <= SSB64_EFK_FLAME_STATIC) ||
        effect_id == SSB64_EFK_SHOCK_SMALL) {
        u8 *c = o->effect_joint;
        *c = (u8)((*c + 1) % 5);
        epos = joint_pos(o, attr ? FTAttributes_effect_joint_ids(attr, *c) : 0, (Vec3){ 0, 0, 0 });
    }
    switch (effect_id) {
    case SSB64_EFK_DAMAGE_NORMAL: fx_normal_light(m, epos, o->port, 10, false); break;
    case SSB64_EFK_FLAME_LR: fx_flame_lr(m, epos, lr); break;
    case SSB64_EFK_FLAME_RANDOM: fx_flame_random(m, epos, false); break;
    case SSB64_EFK_FLAME_STATIC: fx_flame_random(m, epos, true); break;
    case SSB64_EFK_SHOCK_SMALL: fx_shock_small(m, epos); break;
    case SSB64_EFK_DUST_LIGHT: fx_dust_light(m, pos, lr, 1.0F); break;
    case SSB64_EFK_DUST_LIGHT_RAPID: fx_dust_light(m, pos, lr, 2.0F); break;
    case SSB64_EFK_DUST_HEAVY_DOUBLE: fx_dust_heavy_double(m, pos, lr, 1.0F); break;
    case SSB64_EFK_DUST_HEAVY_DOUBLE_RAPID: fx_dust_heavy_double(m, pos, lr, 1.7F); break;
    case SSB64_EFK_DUST_HEAVY: fx_dust_heavy(m, pos, lr); break;
    case SSB64_EFK_DUST_HEAVY_REVERSE: fx_dust_heavy(m, pos, -lr); break;
    case SSB64_EFK_DUST_EXPAND_LARGE:
        pos.x += (rnd(m) * 160.0F) - 80.0F;
        pos.y += (rnd(m) * 160.0F) - 80.0F;
        fx_ready(m, SPT_GENLINK(0), 0x57, pos, SSB64_EFCOMMON_DUSTEXPANDLARGE_SCALE);
        break;
    case SSB64_EFK_DUST_EXPAND_SMALL: fx_dust_expand_small(m, pos, 1.0F); break;
    case SSB64_EFK_DUST_DASH_SMALL: fx_dust_dash(m, pos, lr, 1.0F); break;
    case SSB64_EFK_DUST_DASH_LARGE: fx_dust_dash(m, pos, lr, 1.5F); break;
    case SSB64_EFK_DAMAGE_FLY_ORBS: fx_spawner(m, SPW_ORBS, pos, lr); break;
    case SSB64_EFK_IMPACT_WAVE:
        if (o->on_floor) fx_impact_wave(m, pos, 4, atan2f(-o->floor_n.x, o->floor_n.y));
        else fx_impact_wave(m, pos, 4, 0.0F);
        break;
    case SSB64_EFK_STAR_ROD_SPARK: {
        Mfx *x = mfx_new(m, SSB64_EFD_StarRodSpark);   // efManagerStarRodSparkMakeEffect(pos, -lr)
        if (x) {
            x->t[0] = pos;
            x->r[0].z = rnd(m) * DTOR(360.0F);
            x->s[0].x = x->s[0].y = SSB64_EFCOMMON_STARRODSPARK_SCALE;
            x->vel.x = (f32)-lr * SSB64_EFCOMMON_STARRODSPARK_VEL_BASE;
            x->add.x = (f32)-lr * SSB64_EFCOMMON_STARRODSPARK_VEL_ADD;
            x->timer = SSB64_EFCOMMON_STARRODSPARK_ADD_TIMER;
        }
        break;
    }
    case SSB64_EFK_DAMAGE_FLY_SPARKS: fx_spawner(m, SPW_SPARKS, pos, lr); break;
    case SSB64_EFK_DAMAGE_FLY_SPARKS_REVERSE: fx_spawner(m, SPW_SPARKS, pos, -lr); break;
    case SSB64_EFK_DAMAGE_FLY_MDUST: fx_spawner(m, SPW_MDUST, pos, lr); break;
    case SSB64_EFK_DAMAGE_FLY_MDUST_REVERSE: fx_spawner(m, SPW_MDUST, pos, -lr); break;
    case SSB64_EFK_SPARKLE_WHITE: fx_ready(m, SPT_GENLINK(0), 0x73, pos, 1.0F); break;
    case SSB64_EFK_SPARKLE_WHITE_MULTI_EXPLODE: fx_ready(m, SPT_GENLINK(0), 0x22, pos, 1.0F); break;
    case SSB64_EFK_SPARKLE_WHITE_MULTI: fx_ready(m, SPT_GENLINK(0), 0x1A, pos, 1.0F); break;
    case SSB64_EFK_SPARKLE_WHITE_SCALE: fx_ready(m, 0, 0x5B, pos, 1.0F); break;
    case SSB64_EFK_PSIONIC: fx_common(m, 0, 7, pos); break;
    case SSB64_EFK_FLASH_SMALL: fx_common(m, 0, 4, pos); break;
    case SSB64_EFK_FLASH_MIDDLE: fx_common(m, 0, 5, pos); break;
    case SSB64_EFK_FLASH_LARGE: fx_common(m, 0, 6, pos); break;
    case SSB64_EFK_FURA_SPARKLE: fx_common(m, SPT_GENLINK(0), 0, pos); break;
    case SSB64_EFK_KIRBY_STAR: fx_generator(m, 0xF, pos); break;
    case SSB64_EFK_CRASH_THE_GAME: {   // func_ovl2_8010183C: Pikachu's lingering spark, `flag` frames
        Mfx *x = mfx_new(m, SSB64_EFD_PikachuUnk);
        if (x) x->t[0] = pos, x->life = (s32)flag;
        break;
    }
    case SSB64_EFK_CHARGE_SPARKLE: {   // SparkleWhiteScale(0.7) at alpha 0xC0
        SptXf *xf = ptcl_xf(m, 0, 0x5B, SPT_XF_READY, pos, NULL, 0, 0);
        if (xf) {
            set_scale(xf, 0.7F);
            for (u32 i = 0; i < SPT_MAX_PTCL; i++)
                if (m->ps.p[i].alive && m->ps.p[i].xf == (u16)(xf - m->ps.xf)) m->ps.p[i].prim[3] = 0xC0;
        }
        break;
    }
    case SSB64_EFK_THUNDER_AMP: fx_ready(m, 0, 0x74, pos, 1.0F); break;
    case SSB64_EFK_RIPPLE: fx_generator(m, 0x61, pos); break;
    case SSB64_EFK_HEAL_SPARKLES: fx_ready(m, SPT_GENLINK(0), 0xE, pos, 1.0F); break;
    case SSB64_EFK_MUSIC_NOTE: fx_ready(m, SPT_GENLINK(0), kMusicNoteIDs[rnd_int(m, 3)], pos, 1.0F); break;
    case SSB64_EFK_EGG_BREAK: fx_ready(m, 0, 0x54, pos, 1.0F); break;
    case SSB64_EFK_BOX_SMASH: fx_box_smash(m, pos); break;   // itBoxContainerSmashMakeEffect (Donkey Kong's barrel)
    case SSB64_EFK_QUAKE_MAG0: case SSB64_EFK_QUAKE_MAG1: case SSB64_EFK_QUAKE_MAG2:
        quake_new(m, (s32)(effect_id - SSB64_EFK_QUAKE_MAG0));
        break;
    // Kirby's Stone forming and breaking (func_ovl2_801031E0 / func_ovl2_80103280: Kirby's bank, scripts 2 and 5)
    case SSB64_EFK_UNK_4C: if (m->fbank[8]) fx_ready(m, m->fbank[8], 2, pos, 1.0F); break;
    case SSB64_EFK_UNK_4D: if (m->fbank[8]) fx_ready(m, m->fbank[8], 5, pos, 1.0F); break;
    default: break;   // BoxSmash (items), FireSpark: not played (YoshiEggEscape: ft_effect_words)
    }
}

// The motion script's / colour animation's four words (FTMotionEventMakeEffect1..4, fttypes.h: MSB first).
static void ft_effect_words(Ssb64Vfx *m, const World *w, s32 ent, const u32 wd[4], s32 lr, bool scale_pos)
{
    s32 joint = (s32)(wd[0] << 6) >> 25;           // bits 25..19, signed
    u32 effect_id = (wd[0] >> 10) & 0x1FF, flag = wd[0] & 0x3FF;
    Vec3 off = { (f32)(s16)(wd[1] >> 16), (f32)(s16)wd[1], (f32)(s16)(wd[2] >> 16) };
    Vec3 rng = { (f32)(s16)wd[2], (f32)(s16)(wd[3] >> 16), (f32)(s16)wd[3] };
    FtSrc o;
    if (!src_of(m, w, ent, &o)) return;
    if (effect_id == SSB64_EFK_YOSHI_EGG_ESCAPE) {
        // ref: efManagerYoshiEggEscapeMakeEffect (Yoshi only): the shield's egg on joint 5 at 1.5 for the roll, gone with
        // the status (is_effect_attach); the sim hides his model (ssb64_parts_hide_all)
        if (o.kind == 6 && w && ent >= 0 && ent < w->nentities) {
            Mfx *x = mfx_attach(m, SSB64_EFD_YoshiEggEscape, w, ent, 5);
            if (x) {
                x->s[0].x = x->s[0].y = 1.5F, x->player = o.port;
                // efManagerYoshiShieldProcDisplay: the egg darkens with the shield's health (constant through the roll)
                f32 blend = 1.0F - (w->entities[ent].hit.shield.health / 55.0F);
                if (blend < 0.0F) blend = 0.0F;
                x->env_all[0] = (u8)(0xAE * blend), x->env_all[1] = (u8)(0xD6 * blend), x->env_all[2] = (u8)(0xD6 * blend);
                x->env_all[3] = 0, x->env_all_set = 1;
            }
        }
        return;
    }
    ft_param_effect(m, &o, effect_id, joint, off, rng, lr, scale_pos, flag);
}

// --- colour animations (ref: src/ft/ftmain.c:ftMainUpdateColAnim, ftparam.c:ftParamCheckSetColAnimID) --------
static u32 ovl_w(const Ssb64Vfx *m, u32 ram)
{
    if (!m->ovl2 || ram < SSB64_OVL2_VRAM) return 0;
    u32 o = ram - SSB64_OVL2_VRAM;
    if (o + 4 > m->ovl2_len) return 0;
    return be_u32(m->ovl2 + o);
}
static void col_desc(const Ssb64Vfx *m, s32 id, u32 *script, u8 *priority, u8 *unlocked)
{
    u32 a = SSB64_COLSCRIPTS_DESCS + (u32)id * 8u;
    *script = id >= 0 && id < SSB64_COLSCRIPTS_COUNT ? ovl_w(m, a) : 0;
    u32 w1 = id >= 0 && id < SSB64_COLSCRIPTS_COUNT ? ovl_w(m, a + 4) : 0;
    *priority = (u8)(w1 >> 24);
    *unlocked = (u8)(w1 >> 16);
}

// dGMColScriptsDescs' nGMColAnimScreenFlashDeadExplode (white, alpha 0 -> 0x6E over 6 frames, back to 0 over 30); the next four
// are DamageNormal, DamageFire, DamageElectric and DamageIce (ftCommonDamageCheckMakeScreenFlash)
#define COLANIM_SCREENFLASH_DEAD_EXPLODE 81
static void col_start(Ssb64Vfx *m, ColAnim *c, s32 id, s32 length);
static void col_set(Ssb64Vfx *m, const World *w, s32 ent, s32 id, s32 length)
{
    if (ent < 0 || ent >= SM_MAX_ENTITIES || !m->ovl2) return;
    ColAnim *c = &m->col[ent];
    u32 serial = w && ent < w->nentities ? w->entities[ent].link.serial : 0;
    if (c->serial != serial) memset(c, 0, sizeof *c), c->serial = serial;
    if (id == (s32)SSB64_COLANIM_RESET) {   // ftParamResetStatUpdateColAnim: back to none
        memset(c->cs, 0, sizeof c->cs);
        c->id = 0, c->priority = 0, c->length = 0;
        c->use1 = c->use2 = c->skel = 0;   // ftParamResetColAnim
        return;
    }
    col_start(m, c, id, length);
}

// ref: ftParamCheckSetColAnimID: the new animation replaces the current one unless its priority is lower
static void col_start(Ssb64Vfx *m, ColAnim *c, s32 id, s32 length)
{
    u32 script;
    u8 pri, unl, cur_pri, cur_unl;
    u32 cur_script;
    col_desc(m, id, &script, &pri, &unl);
    col_desc(m, c->id, &cur_script, &cur_pri, &cur_unl);
    if (pri < cur_pri) return;
    c->id = id;
    c->length = length;
    c->priority = pri;
    c->unlocked = unl;
    c->inst = m->cur_inst;
    memset(c->cs, 0, sizeof c->cs);
    c->cs[0].p = script;
    c->use1 = c->use2 = c->skel = 0;   // ftParamCheckSetColAnimID
}

static void col_run(Ssb64Vfx *m, const World *w, s32 ent, const Entity *e, ColAnim *c);
// A fighter's colour animation, one frame (while the entity is still the fighter it was set on).
static void col_step(Ssb64Vfx *m, const World *w, s32 ent)
{
    ColAnim *c = &m->col[ent];
    const Entity *e = w && ent < w->nentities ? &w->entities[ent] : NULL;
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64 || e->link.serial != c->serial) return;
    col_run(m, w, ent, e, c);
}

// One frame of colour animation `c`'s scripts (ftMainUpdateColAnim): only the effect events act here (the colours are drawn by
// the fighter's renderer and the screen flash; the lights and sounds are not run). `e` NULL: the screen flash's (no effect events).
static void col_run(Ssb64Vfx *m, const World *w, s32 ent, const Entity *e, ColAnim *c)
{
    if (!c->cs[0].p && !c->cs[1].p) return;
    u32 saved = m->cur_inst;
    m->cur_inst = c->inst;
    bool ended = false;
    for (int i = 0; i < 2 && !ended; i++) {
        if (c->cs[i].p && c->cs[i].timer) c->cs[i].timer--;
        for (int guard = 0; c->cs[i].p && c->cs[i].timer == 0 && guard < 256; guard++) {
            u32 p = c->cs[i].p, w0 = ovl_w(m, p), op = w0 >> 26, val = w0 & 0x3FFFFFF;
            switch (op) {
            case 0:   // End: the animation ends when no other script runs
                if ((i == 0 && !c->cs[1].p) || (i == 1 && !c->cs[0].p)) ended = true;
                c->cs[i].p = 0;
                break;
            case 1: c->cs[i].timer = (s32)val, c->cs[i].p = p + 4; break;            // Wait
            case 2: c->cs[i].p = ovl_w(m, p + 4); break;                            // Goto
            case 3:                                                                // LoopBegin
                if (c->cs[i].sp + 2 <= 8) {
                    c->cs[i].sub[c->cs[i].sp++] = p + 4;
                    c->cs[i].sub[c->cs[i].sp++] = val;
                }
                c->cs[i].p = p + 4;
                break;
            case 4:                                                                // LoopEnd
                if (c->cs[i].sp >= 2 && --c->cs[i].sub[c->cs[i].sp - 1] != 0) c->cs[i].p = c->cs[i].sub[c->cs[i].sp - 2];
                else c->cs[i].p = p + 4, c->cs[i].sp = c->cs[i].sp >= 2 ? c->cs[i].sp - 2 : 0;
                break;
            case 5:                                                                // Subroutine
                if (c->cs[i].sp < 8) c->cs[i].sub[c->cs[i].sp++] = p + 8;
                c->cs[i].p = ovl_w(m, p + 4);
                break;
            case 6: c->cs[i].p = c->cs[i].sp > 0 ? c->cs[i].sub[--c->cs[i].sp] : 0; break;   // Return
            case 7:                                                                // SetParallelScript
                if (!c->cs[1].p) c->cs[1].p = ovl_w(m, p + 4), c->cs[1].timer = 0, c->cs[1].sp = 0;
                c->cs[i].p = p + 8;
                break;
            case 8: c->use1 = c->use2 = c->skel = 0; c->cs[i].p = p + 4; break;     // ClearColorAll
            case 9: case 11: {                                                     // SetColor1 / SetColor2
                u32 rgba = ovl_w(m, p + 4);
                ColKeys *k = op == 9 ? &c->c1 : &c->c2;
                (op == 9 ? &c->use1 : &c->use2)[0] = 1;
                k->r = (u8)(rgba >> 24), k->g = (u8)(rgba >> 16), k->b = (u8)(rgba >> 8), k->a = (u8)rgba;
                k->ir = k->ig = k->ib = k->ia = 0;
                c->cs[i].p = p + 8;
                break;
            }
            case 10: case 12: {                                                    // BlendColor1 / BlendColor2
                u32 rgba = ovl_w(m, p + 4);
                ColKeys *k = op == 10 ? &c->c1 : &c->c2;
                s32 n = (s32)val ? (s32)val : 1;
                k->ir = (s16)(((s32)(rgba >> 24) - (s32)k->r) / n), k->ig = (s16)(((s32)((rgba >> 16) & 0xFF) - (s32)k->g) / n);
                k->ib = (s16)(((s32)((rgba >> 8) & 0xFF) - (s32)k->b) / n), k->ia = (s16)(((s32)(rgba & 0xFF) - (s32)k->a) / n);
                c->cs[i].p = p + 8;
                break;
            }
            case 18: c->skel = (u8)(val & 3u); c->cs[i].p = p + 4; break;           // SetSkeletonID
            case 13: case 14: {                                                    // the effects
                u32 wd[4] = { w0, ovl_w(m, p + 4), ovl_w(m, p + 8), ovl_w(m, p + 12) };
                if (e) ft_effect_words(m, w, ent, wd, e->posture.facing, op == 14);
                c->cs[i].p = p + 16;
                break;
            }
            default: c->cs[i].p = p + 4; break;   // ClearColorAll, SetLight, ClearLight, PlayFGM, SetSkeletonID
            }
        }
    }
    if (c->use1) c->c1.r = (u8)(c->c1.r + c->c1.ir), c->c1.g = (u8)(c->c1.g + c->c1.ig), c->c1.b = (u8)(c->c1.b + c->c1.ib), c->c1.a = (u8)(c->c1.a + c->c1.ia);
    if (c->use2) c->c2.r = (u8)(c->c2.r + c->c2.ir), c->c2.g = (u8)(c->c2.g + c->c2.ig), c->c2.b = (u8)(c->c2.b + c->c2.ib), c->c2.a = (u8)(c->c2.a + c->c2.ia);
    if (!ended && c->length) {
        if (--c->length == 0) ended = true;
    }
    if (ended) memset(c->cs, 0, sizeof c->cs), c->id = 0, c->priority = 0, c->use1 = c->use2 = c->skel = 0;
    m->cur_inst = saved;
}

// --- the fighters' effect code that polls their script flags (SSB64_EV_FLAG) ------------------------------------
static void on_flag(Ssb64Vfx *m, const World *w, s32 ent, u32 flag, u32 value, s32 status)
{
    const Entity *e = w && ent >= 0 && ent < w->nentities ? &w->entities[ent] : NULL;
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64) return;
    s32 k = fighter_kind(w, e);
    if (k == 7 && (status == 228 || status == 229) && flag == 0 && value == 1) {   // ftCaptainSpecialNUpdateEffect
        if (!has_attached(m, ent, SSB64_EFX_CAPTAIN_FALCON_PUNCH)) fx_attached(m, w, ent, SSB64_EFX_CAPTAIN_FALCON_PUNCH, (Vec3){ 0 }, 0, 0);
        else stop_attached(m, ent, SSB64_EFX_NONE);
    } else if (k == 7 && status >= 230 && status <= 233 && flag == 2) {          // ftCaptainSpecialLwUpdateEffect
        if (value == 1) fx_attached(m, w, ent, SSB64_EFX_CAPTAIN_FALCON_KICK, (Vec3){ 0 }, 0, 0);
        else if (value == 2) stop_attached(m, ent, SSB64_EFX_NONE);
    } else if (k == 10 && (status == 231 || status == 232) && flag == 1 && value == 1) {   // ftPurinSpecialHiProcUpdate
        fx_attached(m, w, ent, SSB64_EFX_PURIN_SING, (Vec3){ 0 }, 0, 0);
    } else if (k == 8 && status >= 256 && status <= 259) {                       // ftKirbySpecialHiUpdateEffect
        if (flag == 1 && value == 1) stop_attached(m, ent, SSB64_EFX_NONE);
        else if (flag == 2) {
            static const u32 kCut[6] = { 0, 0, SSB64_EFX_KIRBY_CUTTER_DRAW, SSB64_EFX_KIRBY_CUTTER_UP, SSB64_EFX_KIRBY_CUTTER_DOWN,
                                         SSB64_EFX_KIRBY_CUTTER_TRAIL };
            if (value == 1) stop_attached(m, ent, SSB64_EFX_NONE);
            else if (value >= 2 && value <= 5) fx_attached(m, w, ent, kCut[value], (Vec3){ 0 }, 0, 0);
        }
    } else if (k == 5 && status >= 226 && status <= 228 && flag == 0 && value != 0) {   // ftLinkSpecialHiMakeWeapon
        if (!has_attached(m, ent, SSB64_EFX_LINK_SPIN_ATTACK)) fx_attached(m, w, ent, SSB64_EFX_LINK_SPIN_ATTACK, (Vec3){ 0 }, 0, 0);
    } else if (k == 9 && status >= 202 && status <= 206 && (flag == 1 || flag == 2) && value != 0) {   // ftCommonAttackS4ProcUpdate
        // the thunder shock beside the hand (joint 11) in TopN's space; the variant drawn in turn
        u8 *gid = &m->effect_joint[ent];
        u32 g = ((u32)*gid + (u32)rnd_int(m, 2) + 1) % 3;
        *gid = (u8)g;
        Vec3 off = { flag == 1 ? -60.0F : 60.0F, 10.0F, 100.0F };
        Mat43 hand = joint_world(e, 11);
        Vec3 wpos = mat43_apply(&hand, off);
        Mat43 top = joint_world(e, SSB64_JOINT_TOPN), inv;
        Vec3 local = mat43_invert(&inv, &top) ? mat43_apply(&inv, wpos) : off;
        if (e->posture.facing == -1) local.x = -local.x;   // efManager mirrors it back by the facing
        fx_attached(m, w, ent, SSB64_EFX_PIKACHU_THUNDER_SHOCK, local, (s32)g, 0);
    }
}

// --- the camera quake (ref: src/ef/efmanager.c:efManagerQuakeMakeEffect, efManagerQuakeProcUpdate; src/gm/gmcamera.c) --
// The effect plays the file's QuakeMagN joint stream; each frame its translation (z -> x, y -> y) is set as the
// camera's look-at velocity (gmCameraSetVelAt: one value, the last proc to run wins). We take the strongest running
// quake's. gmCameraApplyVel adds it to the look-at each frame while gmCameraPan pulls the look-at back toward its
// target by func_ovl2_8010C4D0's rate (0.05..0.1, by the camera's distance): the displacement is
// d = d * (1 - rate) + vel. Presentation only: the shake never touches a World (the camera is not sim state).
static const u32 kQuakeAnim[4] = { 0xCBC0, 0xCC20, 0xCCF0, 0xCDC0 };   // llEFCommonEffects1QuakeMag0..3AnimJoint
#define QUAKE_PAN_RATE 0.075F

static void quake_new(Ssb64Vfx *m, s32 mag)
{
    if (mag < 0 || mag > 3) return;
    u32 file = file_v(m, SSB64_llEFCommonEffects1FileID);
    if (!file) return;
    for (u32 i = 0; i < MAX_QUAKE; i++)
        if (!m->quake[i].alive) {
            Quake *q = &m->quake[i];
            memset(q, 0, sizeof *q);
            q->alive = 1;
            q->mag = (u8)mag;
            q->inst = m->cur_inst;
            ssb64_am_init(&q->a, rd32(&m->gm, file + kQuakeAnim[mag]), false);
            ssb64_am_step(&m->gm, &q->a);   // (gcPlayAnimAll at make)
            m->st.models++;
            return;
        }
}

// One display frame: efManagerQuakeProcUpdate for each quake, then the camera's pan and gmCameraApplyVel.
static void quake_step(Ssb64Vfx *m)
{
    f32 vx = 0.0F, vy = 0.0F;
    s32 best = -1;
    for (u32 i = 0; i < MAX_QUAKE; i++) {
        Quake *q = &m->quake[i];
        if (!q->alive) continue;
        f32 w0 = q->a.wait;
        ssb64_am_step(&m->gm, &q->a);
        if (w0 != ANIM_NULL && w0 != ANIM_CHANGED) q->frame = q->a.frame;
        if (q->frame <= 0.0F) {
            q->alive = 0;
            continue;
        }
        if (q->mag >= best) {
            f32 y = 0.0F, z = 0.0F;
            ssb64_am_value(&q->a, 5, &y);
            ssb64_am_value(&q->a, 6, &z);
            vx = z, vy = y, best = q->mag;
        }
    }
    m->shake[0] = m->shake[0] * (1.0F - QUAKE_PAN_RATE) + vx;
    m->shake[1] = m->shake[1] * (1.0F - QUAKE_PAN_RATE) + vy;
    if (best < 0 && m->shake[0] * m->shake[0] + m->shake[1] * m->shake[1] < 0.01F) m->shake[0] = m->shake[1] = 0.0F;
}

static bool v_camera_shake(void *self, const World *w, f32 dist_ref, f32 out[2])
{
    (void)w;
    Ssb64Vfx *m = self;
    // (the proc scales it by the camera's distance past EFCOMMON_QUAKE_MAGNITUDE)
    f32 k = dist_ref > SSB64_EFCOMMON_QUAKE_MAGNITUDE ? dist_ref / SSB64_EFCOMMON_QUAKE_MAGNITUDE : 1.0F;
    out[0] = m->shake[0] * k, out[1] = m->shake[1] * k;
    return m->shake[0] != 0.0F || m->shake[1] != 0.0F;
}

// --- the events -------------------------------------------------------------------------------------------------
static void on_efx(Ssb64Vfx *m, const World *w, const SimEvent *ev)
{
    u32 efx = ev->args[0] & 0xFFFF, flags = ev->args[0] >> 16;
    Vec3 pos = { u2f(ev->args[1]), u2f(ev->args[2]), u2f(ev->args[3]) };
    s32 lr = (s32)ev->args[4];
    f32 f1 = u2f(ev->args[5]), f2 = u2f(ev->args[7]);
    s32 i1 = (s32)ev->args[6];
    switch (efx) {
    case SSB64_EFX_DAMAGE_NORMAL_LIGHT: fx_normal_light(m, pos, i1 & 0xFF, i1 >> 8, (flags & SSB64_EFXF_STATIC) != 0); break;
    case SSB64_EFX_DAMAGE_NORMAL_HEAVY: fx_normal_heavy(m, pos, i1 & 0xFF, i1 >> 8); break;
    case SSB64_EFX_IMPACT_SHOCK: fx_impact_shock(m, pos, i1); break;
    case SSB64_EFX_DAMAGE_FIRE: fx_damage_fire(m, pos, i1); break;
    case SSB64_EFX_DAMAGE_ELECTRIC: fx_damage_elec(m, pos, i1); break;
    case SSB64_EFX_DAMAGE_SLASH: fx_damage_slash(m, pos, i1, (flags & SSB64_EFXF_ROT_VEC) ? atan2f(f2, f1) : f1); break;
    case SSB64_EFX_DAMAGE_COIN: fx_coin(m, pos); break;
    case SSB64_EFX_DAMAGE_SPAWN_ORBS_RANDOM: if (rnd_int(m, 4) == 0) fx_spawner(m, SPW_ORBS, pos, lr); break;
    case SSB64_EFX_DAMAGE_SPAWN_SPARKS_RANDOM: if (rnd_int(m, 4) == 0) fx_spawner(m, SPW_SPARKS, pos, lr); break;
    case SSB64_EFX_DAMAGE_SPAWN_MDUST_RANDOM: if (rnd_int(m, 4) == 0) fx_spawner(m, SPW_MDUST, pos, lr); break;
    case SSB64_EFX_SET_OFF: fx_set_off(m, pos, i1); break;
    case SSB64_EFX_IMPACT_WAVE: fx_impact_wave(m, pos, i1, f1); break;
    case SSB64_EFX_QUAKE: quake_new(m, i1); break;
    case SSB64_EFX_DEAD_EXPLODE:
        fx_dead_explode(m, pos, i1 & 0xFF, (u32)(i1 >> 8) & 0xFF);
        // ref: ftcommondead.c ftCommonDeadDown/Right/LeftSetStatus, ftCommonDeadUpFallProcUpdate: ifScreenFlashSetColAnimID(nGMColAnimScreenFlashDeadExplode, 0) with the blast
        if (m->ovl2) col_start(m, &m->flash, COLANIM_SCREENFLASH_DEAD_EXPLODE, 0), m->flash_wait = 0;
        break;
    case SSB64_EFX_SPARKLE_WHITE: fx_ready(m, SPT_GENLINK(0), 0x73, pos, 1.0F); break;
    case SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE: fx_ready(m, SPT_GENLINK(0), 0x22, pos, f1 > 0.0F ? f1 : 1.0F); break;   // (the containers scale it)
    case SSB64_EFX_ITEM_SPAWN_SWIRL: fx_ready(m, 0, 0x69, pos, 1.0F); break;
    case SSB64_EFX_ITEM_GET_SWIRL: fx_at_desc(m, SSB64_EFD_ItemGetSwirl, pos, 0.0F); break;
    case SSB64_EFX_SPARKLE_WHITE_SCALE: fx_ready(m, 0, 0x5B, pos, f1 > 0.0F ? f1 : 1.0F); break;
    case SSB64_EFX_BOX_SMASH: fx_box_smash(m, pos); break;
    case SSB64_EFX_DUST_LIGHT: fx_dust_light(m, pos, lr, f1 > 0.0F ? f1 : 1.0F); break;
    case SSB64_EFX_DUST_HEAVY_DOUBLE: fx_dust_heavy_double(m, pos, lr, f1 > 0.0F ? f1 : 1.0F); break;
    case SSB64_EFX_SCREEN_FLASH:   // ftCommonDamageCheckMakeScreenFlash's colour animations by element
        if (m->ovl2)
            col_start(m, &m->flash, i1 == SSB64_ELEMENT_FIRE ? COLANIM_SCREENFLASH_DEAD_EXPLODE + 2 : i1 == SSB64_ELEMENT_ELECTRIC ?
                      COLANIM_SCREENFLASH_DEAD_EXPLODE + 3 : i1 == SSB64_ELEMENT_FREEZING ? COLANIM_SCREENFLASH_DEAD_EXPLODE + 4 :
                      COLANIM_SCREENFLASH_DEAD_EXPLODE + 1, 0);
        // the hit is set in the frame's collision pass, after the interface's update (the KO blast's in the fighter's own update,
        // before it): the game shows it from the next frame (sidebyside items_bat 1269-1270)
        m->flash_wait = 1;
        break;
    case SSB64_EFX_FFLOWER_FLAME:   // itFFlowerWeaponFlameMakeWeapon: lbParticleMakePosVel(item bank, 2 then 0)
        if (m->ibank) {
            Vec3 vel = { f1, 0.0F, 0.0F };
            vel.y = f2;
            for (u32 k = 0; k < 2; k++) {
                SptPtcl *p = spt_make_posvel(&m->ps, SPT_GENLINK(0) | m->ibank, k == 0 ? 2 : 0, (Vec3){ pos.x, pos.y, 0.0F }, vel);
                if (p) inst_add_gen(m, p->generator_id), m->st.particles++;
            }
        }
        break;
    case SSB64_EFX_STARROD_SPARK: {   // efManagerStarRodSparkMakeEffect(pos, lr)
        Mfx *x = mfx_new(m, SSB64_EFD_StarRodSpark);
        if (x) {
            x->t[0] = pos;
            x->r[0].z = rnd(m) * DTOR(360.0F);
            x->s[0].x = x->s[0].y = SSB64_EFCOMMON_STARRODSPARK_SCALE;
            x->vel.x = (f32)lr * SSB64_EFCOMMON_STARRODSPARK_VEL_BASE;
            x->add.x = (f32)lr * SSB64_EFCOMMON_STARRODSPARK_VEL_ADD;
            x->timer = SSB64_EFCOMMON_STARRODSPARK_ADD_TIMER;
        }
        break;
    }
    case SSB64_EFX_SPARKLE_WHITE_DEAD: fx_ready(m, SPT_GENLINK(1), 0x5C, pos, f1); break;
    case SSB64_EFX_DUST_EXPAND_SMALL: fx_dust_expand_small(m, pos, f1); break;
    case SSB64_EFX_DUST_COLLIDE: fx_dust_collide(m, pos); break;
    case SSB64_EFX_FLASH_MIDDLE: fx_common(m, 0, 5, pos); break;
    case SSB64_EFX_CATCH_SWIRL: fx_at_desc(m, SSB64_EFD_CatchSwirl, pos, 0.0F); break;
    case SSB64_EFX_SHIELD_BREAK: fx_generator(m, 3, pos); break;
    case SSB64_EFX_REFLECT_BREAK: fx_at_desc(m, SSB64_EFD_ReflectBreak, pos, lr == -1 ? DTOR(180.0F) : 0.0F); break;
    case SSB64_EFX_FIRE_GRIND: fx_ready(m, SPT_GENLINK(0), 0xB, pos, 1.0F); break;
    case SSB64_EFX_FOX_BLASTER_GLOW: fx_common(m, 0, 0x62, pos); break;
    case SSB64_EFX_EGG_BREAK: fx_ready(m, 0, 0x54, pos, 1.0F); break;
    case SSB64_EFX_YOSHI_EGG_EXPLODE:   // efManagerYoshiEggExplodeMakeEffect: Yoshi's bank, script 3 (the burst's radial flash)
        if (m->fbank[6]) fx_ready(m, m->fbank[6], 3, pos, 1.0F);
        break;
    case SSB64_EFX_KIRBY_STAR: fx_generator(m, 0xF, pos); break;
    case SSB64_EFX_KIRBY_STAR_SPLASH: fx_generator(m, lr == -1 ? 0x10 : 0x11, pos); break;   // efManagerStarSplashMakeEffect
    case SSB64_EFX_PIKACHU_THUNDER_JOLT: {
        Mfx *x = mfx_new(m, SSB64_EFD_ThunderJolt);
        if (x) x->t[0] = pos, x->r[0].z = f1;
        break;
    }
    case SSB64_EFX_ENTRY_DOKAN: case SSB64_EFX_ENTRY_ARWING: case SSB64_EFX_ENTRY_TARU: case SSB64_EFX_ENTRY_POINT:
    case SSB64_EFX_ENTRY_LINK_WAVE: case SSB64_EFX_ENTRY_LINK_BEAM: case SSB64_EFX_ENTRY_EGG: case SSB64_EFX_ENTRY_STAR:
    case SSB64_EFX_ENTRY_MBALL: case SSB64_EFX_ENTRY_MBALL_RAYS: case SSB64_EFX_ENTRY_CAR:
        fx_entry_effect(m, efx, pos, lr);
        break;
    default: m->st.unknown++; break;   // YOSHI_EGG_EXPLODE (Yoshi's bank), the rest: not played
    }
}

static Inst *inst_new(Ssb64Vfx *m, const SimEvent *ev)
{
    for (u32 i = 0; i < MAX_INST; i++)
        if (!m->inst[i].id) {
            Inst *in = &m->inst[i];
            memset(in, 0, sizeof *in);
            in->id = ++m->next_id ? m->next_id : ++m->next_id;
            in->ent = ev->entity;
            return in;
        }
    return NULL;
}

// An instance with nothing left: free it (its FxInst keeps the handle; a later cancel finds nothing).
static void inst_gc(Ssb64Vfx *m)
{
    for (u32 i = 0; i < MAX_INST; i++) {
        Inst *in = &m->inst[i];
        if (!in->id) continue;
        bool live = false;
        for (u32 k = 0; k < MAX_PFX && !live; k++) live = m->pfx[k].alive && m->pfx[k].inst == in->id;
        for (u32 k = 0; k < MAX_MFX && !live; k++) live = m->mfx[k].alive && m->mfx[k].inst == in->id;
        for (u32 k = 0; k < MAX_SPW && !live; k++) live = m->spw[k].alive && m->spw[k].inst == in->id;
        for (u32 k = 0; k < MAX_QUAKE && !live; k++) live = m->quake[k].alive && m->quake[k].inst == in->id;
        for (u32 k = 0; k < INST_GENS && !live; k++) live = in->gen[k] && spt_count_id(&m->ps, in->gen[k]) > 0;
        for (u32 k = 0; k < SM_MAX_ENTITIES && !live; k++) live = m->col[k].inst == in->id && (m->col[k].cs[0].p || m->col[k].cs[1].p);
        if (!live) memset(in, 0, sizeof *in);
    }
}

static void step_frame(Ssb64Vfx *m, const World *w);

static bool v_want(void *self, const SimEvent *ev)
{
    (void)self;
    return ev->game == SM_GAME_SSB64 && ev->kind >= SSB64_EV_EFX && ev->kind <= SSB64_EV_AFTERIMAGE;
}

// A re-emitted event is the same effect when its kind and arguments match, positions within a few units (a
// resimulation that moves a spark by a hair confirms it).
static bool v_same(void *self, const SimEvent *a, const SimEvent *b)
{
    (void)self;
    if (a->kind != b->kind || a->game != b->game || a->nargs != b->nargs) return false;
    for (u32 i = 0; i < a->nargs; i++) {
        if (a->kind == SSB64_EV_EFX && i >= 1 && i <= 3) {
            f32 d = u2f(a->args[i]) - u2f(b->args[i]);
            if (d > 4.0F || d < -4.0F) return false;
        } else if (a->args[i] != b->args[i]) {
            return false;
        }
    }
    return true;
}

static void v_spawn(void *self, FxInst *fi, const World *w, u32 age)
{
    Ssb64Vfx *m = self;
    const SimEvent *ev = &fi->ev;
    const World *saved_w = m->w;
    if (w) m->w = w;
    Inst *in = inst_new(m, ev);
    if (!in) return;
    fi->user = in->id;
    m->cur_inst = in->id;
    m->st.spawned++;
    if (m->log)
        fprintf(stderr, "ssb64 vfx: tick %llu entity %d kind 0x%X args %08X %08X %08X %08X %08X %08X %08X %08X\n",
                (unsigned long long)fi->tick, (int)ev->entity, ev->kind, ev->args[0], ev->args[1], ev->args[2], ev->args[3],
                ev->args[4], ev->args[5], ev->args[6], ev->args[7]);
    s32 ent = ev->entity;
    switch (ev->kind) {
    case SSB64_EV_EFX: on_efx(m, m->w, ev); break;
    case SSB64_EV_FT_EFFECT: {
        const Entity *e = m->w && ent >= 0 && ent < m->w->nentities ? &m->w->entities[ent] : NULL;
        if (e) ft_effect_words(m, m->w, ent, ev->args, (s32)ev->args[4], ev->args[5] != 0);
        break;
    }
    case SSB64_EV_ATTACH:
        fx_attached(m, m->w, ent, ev->args[0], (Vec3){ u2f(ev->args[1]), u2f(ev->args[2]), u2f(ev->args[3]) }, (s32)ev->args[4],
                    u2f(ev->args[5]));
        break;
    case SSB64_EV_STOP: stop_attached(m, ent, ev->args[0]); break;
    case SSB64_EV_STATUS:
        if (!(ev->args[1] & SSB64_PRESERVE_EFFECT)) stop_attached(m, ent, SSB64_EFX_NONE);
        if (ent >= 0 && ent < SM_MAX_ENTITIES && !(ev->args[1] & SSB64_PRESERVE_COLANIM) && m->col[ent].unlocked)
            col_set(m, m->w, ent, (s32)SSB64_COLANIM_RESET, 0);
        if (ent >= 0 && ent < SM_MAX_ENTITIES) m->ai[ent].drawstatus = -1;   // ftMainSetStatus: the trail ends
        break;
    case SSB64_EV_COLANIM: {
        col_set(m, m->w, ent, (s32)ev->args[0], (s32)ev->args[1]);
        break;
    }
    case SSB64_EV_EFX_STATE:
        if (ev->args[0] == SSB64_EFX_FOX_REFLECTOR)
            for (u32 i = 0; i < MAX_MFX; i++)
                if (m->mfx[i].alive && m->mfx[i].ent == ent && m->mfx[i].tmpl == SSB64_EFD_FoxReflector) m->mfx[i].status = (s32)ev->args[1];
        if (ev->args[0] == SSB64_EFX_YOSHI_EGG_LAY)   // the egg's animation (efManagerYoshiEggLaySetAnim)
            for (u32 i = 0; i < MAX_MFX; i++)
                if (m->mfx[i].alive && m->mfx[i].ent == ent && m->mfx[i].tmpl == SSB64_EFD_YoshiEggLay) m->mfx[i].status = (s32)ev->args[1];
        break;
    case SSB64_EV_FLAG: on_flag(m, m->w, ent, ev->args[0], ev->args[1], (s32)ev->args[2]); break;
    case SSB64_EV_AFTERIMAGE:   // ftMainParseMotionEvent nFTMotionEventSetAfterImage
        if (ent >= 0 && ent < SM_MAX_ENTITIES) {
            AfterImg *a = &m->ai[ent];
            u32 serial = m->w && ent < m->w->nentities ? m->w->entities[ent].link.serial : 0;
            if (a->serial != serial) memset(a, 0, sizeof *a), a->serial = serial;
            a->itemswing = (u8)ev->args[0];
            a->drawstatus = (s32)ev->args[1];
            a->inst = in->id;
        }
        break;
    default: break;
    }
    // a spawn the display already passed: its models catch up (the particles start where they are); a mixed match's entrance
    // pre-roll can be a few dozen frames (the pipe, the Arwing, the barrel: vfx.c q_spawn)
    for (u32 a = 0; a < age && a < VFX_MAX_PREROLL; a++)
        for (u32 i = 0; i < MAX_MFX; i++)
            if (m->mfx[i].alive && m->mfx[i].inst == in->id && !mfx_update(m, &m->mfx[i])) mfx_free(&m->mfx[i]);
    m->cur_inst = 0;
    m->w = saved_w;
}

static void v_cancel(void *self, FxInst *fi)
{
    Ssb64Vfx *m = self;
    Inst *in = inst_get(m, fi->user);
    if (!in) return;
    m->st.cancelled++;
    for (u32 k = 0; k < INST_GENS; k++)
        if (in->gen[k]) spt_fade_id(&m->ps, in->gen[k], FADE_FRAMES);
    for (u32 i = 0; i < MAX_MFX; i++)
        if (m->mfx[i].alive && m->mfx[i].inst == in->id) m->mfx[i].fading = 1;
    for (u32 i = 0; i < MAX_PFX; i++)
        if (m->pfx[i].alive && m->pfx[i].inst == in->id) spt_fade_id(&m->ps, m->pfx[i].gen_id, FADE_FRAMES);
    for (u32 i = 0; i < MAX_SPW; i++)
        if (m->spw[i].alive && m->spw[i].inst == in->id) m->spw[i].alive = 0;
    for (u32 i = 0; i < MAX_QUAKE; i++)
        if (m->quake[i].alive && m->quake[i].inst == in->id) m->quake[i].alive = 0;   // (a mispredicted shake just stops)
    for (u32 k = 0; k < SM_MAX_ENTITIES; k++)
        if (m->col[k].inst == in->id) memset(m->col[k].cs, 0, sizeof m->col[k].cs), m->col[k].id = 0, m->col[k].priority = 0;
    in->fading = 1;
}

// A particle transform's last user went (efManager*ProcDead).
static void on_xf_dead(void *user, u32 tag, Vec3 translate)
{
    Ssb64Vfx *m = user;
    if (!tag || tag > MAX_PFX) return;
    Pfx *f = &m->pfx[tag - 1];
    if (!f->alive) return;
    u32 saved = m->cur_inst;
    m->cur_inst = f->inst;
    f->alive = 0;
    if (f->dead == PD_HEAVY) fx_normal_light(m, translate, f->player, f->size, false);   // efManagerDamageNormalHeavyProcDead
    else if (f->dead == PD_COIN) {   // efManagerDamageCoinProcDead
        Vec3 p = translate;
        p.y += 200.0F;
        fx_dust_expand_small(m, p, 2.0F);
    }
    m->cur_inst = saved;
}

// --- the sword trail (ref: src/ft/ftmain.c:ftMainProcParams, ftdisplaymain.c:ftDisplayMainDrawAfterImage) -------------
// Recorded each tick out of hitlag while the motion has it on: Link's sword (joint 11: its position and z axis; the
// item swing's sword isn't played, there are no items).
static void ai_record(Ssb64Vfx *m, const World *w, s32 ent)
{
    AfterImg *a = &m->ai[ent];
    const Entity *e = ent < w->nentities ? &w->entities[ent] : NULL;
    bool same = e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SSB64 && e->link.serial == a->serial;
    // ftMainProcParams tests the hitlag the tick started with: a hit this tick still records
    s32 lag0 = a->prev_hitlag;
    a->prev_hitlag = e ? e->fighter.hitlag : 0;
    if (a->drawstatus == -1 || a->itemswing) return;
    if (!same) {
        a->drawstatus = -1;
        return;
    }
    if (lag0 != 0 || fighter_kind(w, e) != 5) return;
    Mat43 j = joint_world(e, 11);
    a->d[a->desc_id].t = (Vec3){ j.m[3][0], j.m[3][1], j.m[3][2] };
    a->d[a->desc_id].v = (Vec3){ j.m[2][0], j.m[2][1], j.m[2][2] };
    a->desc_id = a->desc_id == 2 ? 0 : a->desc_id + 1;
    if (a->drawstatus <= 2) a->drawstatus++;
}

static Vec3 v3cross(Vec3 a, Vec3 b) { return (Vec3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static f32 v3dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static f32 v3len(Vec3 a) { return sqrtf(v3dot(a, a)); }
// syVectorRotateAbout3D: v turned by `angle` about the unit axis k (Rodrigues).
static Vec3 v3rot(Vec3 v, Vec3 k, f32 angle)
{
    f32 c = cosf(angle), s = sinf(angle), d = v3dot(k, v);
    Vec3 x = v3cross(k, v);
    return (Vec3){ v.x * c + x.x * s + k.x * d * (1 - c), v.y * c + x.y * s + k.y * d * (1 - c), v.z * c + x.z * s + k.z * d * (1 - c) };
}

static void ai_draw(Ssb64Vfx *m, const World *w, s32 ent, VfxDrawList *dl)
{
    AfterImg *a = &m->ai[ent];
    if (a->drawstatus < 2 || a->itemswing) return;
    const Entity *e = ent < w->nentities ? &w->entities[ent] : NULL;
    if (!e || e->link.serial != a->serial) return;
    // the strip's vertex pairs (inner at 50 along the sword in dFTDisplayMainDefaultAfterImageColor1, outer at 250 in
    // Color2), newest first, the angle between placements filled in 30-degree steps; alpha falls to 0 at the oldest
    const f32 inner = 50.0F, outer = 250.0F, step = DTOR(30.0F);
    const u8 c1[3] = { 0x00, 0xFF, 0xFF }, c2[3] = { 0xFF, 0xFF, 0xFF };
    struct { Vec3 p; u8 c[4]; } vt[64];
    u32 nv = 0;
    s32 idx = a->desc_id != 0 ? a->desc_id - 1 : 2, next = 0;
    for (s32 i = a->drawstatus - 1; i >= 0 && nv + 2 <= 64; idx = next, i--) {
        Vec3 t = a->d[idx].t, v = a->d[idx].v;
        s32 alpha = ((0xFF / (a->drawstatus - 1)) * i);
        vt[nv].p = (Vec3){ t.x + v.x * inner, t.y + v.y * inner, t.z + v.z * inner };
        memcpy(vt[nv].c, c1, 3), vt[nv].c[3] = (u8)alpha, nv++;
        vt[nv].p = (Vec3){ t.x + v.x * outer, t.y + v.y * outer, t.z + v.z * outer };
        memcpy(vt[nv].c, c2, 3), vt[nv].c[3] = (u8)alpha, nv++;
        if (i == 0) break;
        next = idx != 0 ? idx - 1 : 2;
        Vec3 nvv = a->d[next].v, ax = v3cross(v, nvv);
        f32 axl = v3len(ax);
        if (axl < 1e-6F) continue;
        ax = (Vec3){ ax.x / axl, ax.y / axl, ax.z / axl };
        f32 cosd = v3dot(v, nvv) / (v3len(v) * v3len(nvv));
        f32 diff = acosf(cosd < -1.0F ? -1.0F : cosd > 1.0F ? 1.0F : cosd);
        s32 n = (s32)(diff / step);
        if (n == 0) continue;
        n++;
        f32 sc = 1.0F / (f32)n, dang = diff * sc;
        Vec3 dp = { (a->d[next].t.x - t.x) * sc, (a->d[next].t.y - t.y) * sc, (a->d[next].t.z - t.z) * sc };
        s32 alphainc = (s32)((f32)((((0xFF / (a->drawstatus - 1)) * (i - 1))) - alpha) * sc);
        Vec3 pp = t, vv = v;
        for (s32 k = 0; k < n - 1 && nv + 2 <= 64; k++) {
            pp = (Vec3){ pp.x + dp.x, pp.y + dp.y, pp.z + dp.z };
            vv = v3rot(vv, ax, dang);
            alpha += alphainc;
            u8 al = (u8)(alpha < 0 ? 0 : alpha > 255 ? 255 : alpha);
            vt[nv].p = (Vec3){ pp.x + vv.x * inner, pp.y + vv.y * inner, pp.z + vv.z * inner };
            memcpy(vt[nv].c, c1, 3), vt[nv].c[3] = al, nv++;
            vt[nv].p = (Vec3){ pp.x + vv.x * outer, pp.y + vv.y * outer, pp.z + vv.z * outer };
            memcpy(vt[nv].c, c2, 3), vt[nv].c[3] = al, nv++;
        }
    }
    if (nv < 4) return;
    // G_CC_SHADE (the vertex colours), blended over the scene with its depth (the fighter's modes)
    VfxState st = vfx_state_default();
    st.flags = VFX_ZTEST;
    u32 ntri = nv - 2;
    VfxVert *o = vfx_dl_tris(dl, &st, ntri * 3);
    for (u32 i = 0, k = 0; i + 2 < nv; i += 2) {
        const u32 tri[2][3] = { { i, i + 1, i + 2 }, { i + 1, i + 3, i + 2 } };
        for (int q = 0; q < 2; q++) {
            if (tri[q][0] >= nv || tri[q][1] >= nv || tri[q][2] >= nv || k >= ntri * 3) continue;
            for (int c = 0; c < 3; c++, k++) {
                const __typeof__(vt[0]) *s0 = &vt[tri[q][c]];
                o[k].pos[0] = s0->p.x, o[k].pos[1] = s0->p.y, o[k].pos[2] = s0->p.z;
                o[k].uv[0] = o[k].uv[1] = 0.0F;
                memcpy(o[k].prim, s0->c, 4);
                memcpy(o[k].env, s0->c, 4);
            }
        }
    }
}

// One frame: the effects' updates (their GObj processes), then the particle system's lists and generators.
// itNessPKFireMakeItem's flame: Ness's bank script 0 under a transform the item moves and scales every frame
// (itNessPKFireCommonUpdateAllCheckDestroy), ejected when the item is gone (lbParticleEjectStructID).
static void pillars_step(Ssb64Vfx *m, const World *w)
{
    bool seen[8] = { false };
    for (s32 i = 0; w && i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_SSB64 || e->art.kind != SSB64_WP_ITEM_PKFIRE) continue;
        s32 slot = -1, freeslot = -1;
        for (s32 k = 0; k < 8; k++) {
            if (m->pil[k].alive && m->pil[k].serial == e->link.serial) slot = k;
            if (!m->pil[k].alive && freeslot < 0) freeslot = k;
        }
        if (slot < 0 && freeslot >= 0 && m->fbank[11]) {
            SptXf *xf = ptcl_xf(m, m->fbank[11], 0, SPT_XF_DEFAULT, e->posture.pos, NULL, 0, 0);
            if (xf) {
                slot = freeslot;
                m->pil[slot].alive = 1, m->pil[slot].serial = e->link.serial;
                m->pil[slot].xf = (u16)(xf - m->ps.xf), m->pil[slot].gen = xf->generator_id;
            }
        }
        if (slot < 0) continue;
        seen[slot] = true;
        SptXf *xf = spt_xf(&m->ps, m->pil[slot].xf);
        const s32 *vars = (const s32 *)ssb64_cweapon(e)->vars;
        f32 sc = ((f32)vars[0] * 0.5F) / 100.0F + 0.5F;
        if (xf && xf->alive && xf->generator_id == m->pil[slot].gen) {
            xf->translate = e->posture.pos;
            xf->scale = (Vec3){ sc, sc, sc };
        }
    }
    for (s32 k = 0; k < 8; k++)
        if (m->pil[k].alive && !seen[k]) {
            spt_eject_id(&m->ps, m->pil[k].gen, 0);
            m->pil[k].alive = 0;
        }
}

static void step_frame(Ssb64Vfx *m, const World *w)
{
    m->w = w;
    pillars_step(m, w);
    for (u32 i = 0; i < MAX_PFX; i++) {
        Pfx *f = &m->pfx[i];
        if (!f->alive) continue;
        SptXf *xf = spt_xf(&m->ps, f->xf);
        if (!xf || !xf->alive || xf->tag != i + 1) {
            f->alive = 0;
            continue;
        }
        switch (f->proc) {
        case PP_DEFAULT:   // efManagerDefaultProcUpdate
            xf->translate.x += f->vel.x, xf->translate.y += f->vel.y;
            break;
        case PP_DUST_LIGHT:   // efManagerDustLightProcUpdate
            xf->translate.x += f->vel.x, xf->translate.y += f->vel.y;
            if (f->life) f->life--, f->vel.x += f->vel2.x, f->vel.y += f->vel2.y;
            break;
        case PP_DUST_HEAVY_DOUBLE:   // efManagerDustHeavyDoubleProcUpdate: the second puff on its second frame
            if (++f->frame == 2) {
                Vec3 p = xf->translate;
                p.y -= 126.0F;
                u32 saved = m->cur_inst;
                m->cur_inst = f->inst;
                fx_dust_heavy(m, p, -f->lr);
                m->cur_inst = saved;
            }
            break;
        default: break;
        }
    }
    for (u32 i = 0; i < MAX_SPW; i++)
        if (m->spw[i].alive && !spw_update(m, &m->spw[i])) m->spw[i].alive = 0;
    for (u32 i = 0; i < MAX_MFX; i++)
        if (m->mfx[i].alive && !mfx_update(m, &m->mfx[i])) mfx_free(&m->mfx[i]);
    quake_step(m);
    if (m->flash_wait) m->flash_wait = 0;
    else col_run(m, w, -1, NULL, &m->flash);   // ifScreenFlashProcUpdate
    for (s32 e = 0; e < SM_MAX_ENTITIES && w; e++) col_step(m, w, e);
    for (s32 e = 0; e < SM_MAX_ENTITIES && w; e++) ai_record(m, w, e);
    spt_step(&m->ps);
    inst_gc(m);
    if (m->ps.nptcl > m->st.peak_ptcl) m->st.peak_ptcl = m->ps.nptcl;
}

static void v_step(void *self, const World *w) { step_frame(self, w); }

// --- the puppet: the select and results screens' demo fighter (ssb64_vfx.h) ---------------------------------------------

void ssb64_vfx_puppet(Ssb64Vfx *m, const Ssb64VfxPuppet *p)
{
    if (!m || !p || !p->joint) return;
    m->puppet.on = true;
    m->puppet.kind = p->kind, m->puppet.lr = p->lr < 0 ? -1 : 1;
    u32 n = p->njoints < SSB64_JOINTS ? p->njoints : SSB64_JOINTS;
    memcpy(m->puppet.joint, p->joint, sizeof *p->joint * n);
    for (u32 j = n; j < SSB64_JOINTS; j++) m->puppet.joint[j] = p->joint[0];
}

void ssb64_vfx_puppet_cmd(Ssb64Vfx *m, const u32 *w, u32 n)
{
    if (!m || !m->puppet.on || !w || !n) return;
    const u32 op = w[0] >> 26;
    if ((op != 38 && op != 39) || n < 4) return;   // (MakeEffect / MakeEffectItemHold; the others aren't the effects')
    Inst *in = NULL;
    for (u32 i = 0; i < MAX_INST && !in; i++)
        if (!m->inst[i].id) in = &m->inst[i];
    if (!in) return;
    memset(in, 0, sizeof *in);
    in->id = ++m->next_id ? m->next_id : ++m->next_id;
    in->ent = SSB64_VFX_PUPPET;
    const World *saved = m->w;
    m->w = NULL;
    m->cur_inst = in->id;
    m->st.spawned++;
    // ref: ftMainParseMotionEvent nFTMotionEventEffect / EffectItemHold -> ftParamMakeEffect(.., fp->lr, item_hold, flag)
    ft_effect_words(m, NULL, SSB64_VFX_PUPPET, w, m->puppet.lr, op == 39);
    m->cur_inst = 0;
    m->w = saved;
}

void ssb64_vfx_puppet_change(Ssb64Vfx *m)
{
    if (m) stop_attached(m, SSB64_VFX_PUPPET, SSB64_EFX_NONE);   // (ftMainSetStatus: the attached effects end)
}

void ssb64_vfx_reset(Ssb64Vfx *m)
{
    if (!m) return;
    for (u32 i = 0; i < MAX_MFX; i++)
        if (m->mfx[i].alive) mfx_free(&m->mfx[i]);
    memset(m->inst, 0, sizeof m->inst);
    memset(m->pfx, 0, sizeof m->pfx);
    memset(m->spw, 0, sizeof m->spw);
    memset(m->col, 0, sizeof m->col);
    memset(&m->flash, 0, sizeof m->flash);
    m->flash_wait = 0;
    memset(m->ai, 0, sizeof m->ai);
    memset(m->quake, 0, sizeof m->quake);
    memset(m->pil, 0, sizeof m->pil);
    memset(m->effect_joint, 0, sizeof m->effect_joint);
    m->shake[0] = m->shake[1] = 0.0F;
    m->puppet.effect_joint = 0;
    m->next_id = 0, m->cur_inst = 0;
    // the particle system's pools and random stream as created; the banks kept
    SptBank banks[SPT_BANKS];
    memcpy(banks, m->ps.bank, sizeof banks);
    spt_init(&m->ps, NULL, on_xf_dead, m);
    memcpy(m->ps.bank, banks, sizeof banks);
    m->ps.rng = 0x9E3779B9u;
}

// A fighter's colour animation as the body's overlay (mesh.h MeshOverlay). ref: ftdisplaymain.c ftDisplayMainCalcFogColor /
// ftDisplayMainDrawDefault: color1 is the fog colour of the G_RM_FOG_PRIM_A draw, so the body is mixed toward its rgb by its
// alpha. (color2, the environment colour, and the light angles are not drawn: divergence ssb64.vfx.colanim-env.)
static bool v_overlay(void *self, const World *w, s32 ent, VfxOverlay *out)
{
    const Ssb64Vfx *m = self;
    if (!w || ent < 0 || ent >= SM_MAX_ENTITIES || ent >= w->nentities) return false;
    const ColAnim *c = &m->col[ent];
    const Entity *e = &w->entities[ent];
    if (!c->use1 || e->kind != SM_KIND_FIGHTER || e->link.serial != c->serial) return false;
    out->col[0] = (f32)c->c1.r / 255.0F, out->col[1] = (f32)c->c1.g / 255.0F, out->col[2] = (f32)c->c1.b / 255.0F;
    out->col[3] = (f32)c->c1.a / 255.0F;
    return out->col[3] > 0.0F;
}

// The skeleton model a fighter's colour animation shows (GMColAnim.skeleton_id: the electric shock's X-ray), 0 none.
u32 ssb64_vfx_skeleton_id(const Ssb64Vfx *m, const World *w, s32 ent)
{
    if (!m || !w || ent < 0 || ent >= SM_MAX_ENTITIES || ent >= w->nentities) return 0;
    const ColAnim *c = &m->col[ent];
    const Entity *e = &w->entities[ent];
    return e->kind == SM_KIND_FIGHTER && e->link.serial == c->serial ? c->skel : 0;
}

// The screen flash (ref: src/if/ifscreenflash.c:ifScreenFlashProcDisplay): a prim-colour fill of the screen, blended by
// color1's alpha (x sIFScreenFlashAlpha, 0xFF in a VS match), drawn over the scene. The game fills (10,10)-(310,230) of its
// 320x240 frame, the area inside its overscan border; here the quad covers the whole view, in front of everything (no depth test).
static void flash_draw(Ssb64Vfx *m, const VfxView *view, VfxDrawList *dl)
{
    const ColAnim *c = &m->flash;
    if (!c->use1 || c->c1.a == 0) return;
    bool ortho = view->proj[0] != 0.0F;
    if (view->proj[1] == 0.0F || view->proj[3] == 0.0F) return;
    // an eye-space depth inside the clip volume: twice the near plane's distance (perspective), the middle of the range (ortho)
    f32 a = view->proj[5], b = view->proj[6], z;
    if (ortho) z = a != 0.0F ? -b / a : -1.0F;
    else {
        if (a == 1.0F) return;
        z = -2.0F * (b / (a - 1.0F));
        if (!(z < 0.0F)) return;
    }
    f32 d = ortho ? 1.0F : -z;   // x_ndc = (proj1 x + proj2 z) / d (ortho: proj1 x + proj2)
    f32 q[4][2] = { { -1.1F, -1.1F }, { 1.1F, -1.1F }, { 1.1F, 1.1F }, { -1.1F, 1.1F } };
    f32 p[4][3];
    for (int i = 0; i < 4; i++) {
        f32 xe = ortho ? (q[i][0] - view->proj[2]) / view->proj[1] : (q[i][0] * d - view->proj[2] * z) / view->proj[1];
        f32 ye = ortho ? (q[i][1] - view->proj[4]) / view->proj[3] : (q[i][1] * d - view->proj[4] * z) / view->proj[3];
        for (int k = 0; k < 3; k++)
            p[i][k] = view->inv_view[k][0] * xe + view->inv_view[k][1] * ye + view->inv_view[k][2] * z + view->inv_view[k][3];
    }
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ALPHA;
    st.flags = 0;
    const f32 uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    u8 col[4][4];
    for (int i = 0; i < 4; i++) col[i][0] = c->c1.r, col[i][1] = c->c1.g, col[i][2] = c->c1.b, col[i][3] = c->c1.a;
    vfx_dl_tag(dl, "set=screen_flash");
    vfx_dl_quad(dl, &st, p, uv, col, col);
}

static void v_draw(void *self, const World *w, const VfxView *view, VfxDrawList *dl)
{
    Ssb64Vfx *m = self;
    m->w = w;
    u32 q0 = dl->quads;
    for (u32 i = 0; i < MAX_MFX; i++)
        if (m->mfx[i].alive) mfx_draw(m, &m->mfx[i], view, dl);
    for (s32 e = 0; e < SM_MAX_ENTITIES && w; e++) ai_draw(m, w, e, dl);
    spt_draw(&m->ps, &m->gpu, view, dl);
    flash_draw(m, view, dl);
    if (dl->quads - q0 > m->st.peak_quads) m->st.peak_quads = dl->quads - q0;
}

static u32 v_live(void *self)
{
    Ssb64Vfx *m = self;
    u32 n = m->ps.nptcl + m->ps.ngen;
    for (u32 i = 0; i < MAX_MFX; i++) n += m->mfx[i].alive;
    return n;
}

static void v_destroy(void *self)
{
    Ssb64Vfx *m = self;
    if (!m) return;
    for (u32 i = 0; i < MAX_MFX; i++)
        if (m->mfx[i].alive) mfx_free(&m->mfx[i]);
    for (u32 d = 0; d < SSB64_EFD_COUNT; d++) {
        Mtmpl *t = &m->tmpl[d];
        if (t->tex && m->gpu.tex_destroy)
            for (u32 i = 0; i < t->ntex_cap * 2; i++)
                if (t->tex[i]) m->gpu.tex_destroy(m->gpu.user, t->tex[i]);
        free(t->tex);
        rm_free(&t->rm);
    }
    spt_free(&m->ps, &m->gpu);
    free((void *)m->gm.mem);
    free(m->ovl2);
    free(m);
}

VfxGame ssb64_vfx_game(Ssb64Vfx *m)
{
    VfxGame g;
    memset(&g, 0, sizeof g);
    g.self = m;
    g.want = v_want;
    g.same = v_same;
    g.spawn = v_spawn;
    g.cancel = v_cancel;
    g.step = v_step;
    g.overlay = v_overlay;
    g.camera_shake = v_camera_shake;
    g.draw = v_draw;
    g.destroy = v_destroy;
    g.live = v_live;
    return g;
}

u32 ssb64_vfx_house_covered(void)
{
    // sparks, shield hits and clanks (SetOff), the dust (the scripts' dust), the KO blast, the shield bubble
    return (1u << (0x7E00 - 0x7E00)) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 15);
}

Ssb64VfxStats ssb64_vfx_stats(const Ssb64Vfx *m)
{
    Ssb64VfxStats s;
    memset(&s, 0, sizeof s);
    if (!m) return s;
    s = m->st;
    s.live = v_live((void *)m);
    return s;
}

SptSystem *ssb64_vfx_particles(Ssb64Vfx *m) { return m ? &m->ps : NULL; }

Ssb64VfxCheck ssb64_vfx_check(Ssb64Vfx *m)
{
    Ssb64VfxCheck c;
    memset(&c, 0, sizeof c);
    if (!m) return c;
    c.files = m->nfile;
    for (u32 d = 0; d < SSB64_EFD_COUNT; d++) {
        if (!kSsb64EfxDescs[d].o_dobjsetup) continue;   // the spawners (no model of their own)
        c.descs++;
        c.model_mask |= 1ull << d;
        if (!tmpl_build(m, (s32)d)) {
            c.failed++;
            if (m->log) fprintf(stderr, "ssb64 vfx: %s doesn't build\n", kSsb64EfxDescs[d].name);
            continue;
        }
        c.built++;
        c.built_mask |= 1ull << d;
        const Mtmpl *t = &m->tmpl[d];
        for (u32 i = 0; i < t->rm.nd; i++) c.tris += t->rm.d[i].count / 3;
    }
    for (s32 i = 1; i < SSB64_COLSCRIPTS_COUNT; i++) {
        u32 script;
        u8 pri, unl;
        col_desc(m, i, &script, &pri, &unl);
        if (script && ovl_w(m, script) != 0xFFFFFFFFu) c.colanims++;
    }
    return c;
}

// The relocatable files the effects read: the three common effect files, the fighters' common file (the
// shield), and each match fighter's files a desc names.
static void want_file(Ssb64Vfx *m, u32 id)
{
    if (!id || m->nfile >= MAX_FILES) return;
    for (u32 i = 0; i < m->nfile; i++)
        if (m->file[i].id == id) return;
    m->file[m->nfile++].id = id;
}

static const char *const kKindNames[12] = { "Mario", "Fox", "Donkey", "Samus", "Luigi", "Link", "Yoshi", "Captain", "Kirby",
                                            "Pikachu", "Purin", "Ness" };

Ssb64Vfx *ssb64_vfx_create(const Ssb64VfxSetup *st, const VfxGpu *gpu)
{
    double t0 = now_ms();
    Ssb64Vfx *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    if (gpu) m->gpu = *gpu;
    spt_init(&m->ps, NULL, on_xf_dead, m);
    m->ps.rng = 0x9E3779B9u;
    want_file(m, SSB64_llEFCommonEffects1FileID);
    want_file(m, SSB64_llEFCommonEffects2FileID);
    want_file(m, SSB64_llEFCommonEffects3FileID);
    for (u32 d = 0; d < SSB64_EFD_COUNT; d++) {
        const char *h = kSsb64EfxDescs[d].file_head;
        bool want = kSsb64EfxDescs[d].file != 0xFF || !strcmp(h, "gFTManagerCommonFile");
        for (s32 i = 0; st && i < st->nfighters && !want; i++) {
            s32 k = st->fighter_kinds[i];
            if (k >= 0 && k < 12 && strstr(h, kKindNames[k])) want = true;
            // Luigi's entrance pipe is Mario's file (dFTLuigiData: llMarioSpecial2FileID); the items' models (ITCommonObject)
            // hold the Poke Ball Pikachu and Jigglypuff are thrown in by and the stars Kirby makes
            if (k == 4 && !strcmp(h, "gFTMarioFileSpecial2")) want = true;
            if ((k == 8 || k == 9 || k == 10 || k == 2) && !strcmp(h, "gITManagerCommonObject")) want = true;   // (Donkey Kong: his barrel's pieces)
        }
        if (want) want_file(m, kSsb64EfxDescs[d].file_id);
    }
    sm_lock(SM_GAME_SSB64);
    bool ok = spt_bank_load_rom(&m->ps, 0, SPT_ROM_EFCOMMON);
    // the fighters' own particle banks (ref: ftdata.c: Kirby particles_unk0, Ness unk1, Yoshi unk2; efParticleGetLoadBankID
    // gives each the next bank id), when one is in the match
    for (s32 i = 0; st && i < st->nfighters; i++) {
        s32 k = st->fighter_kinds[i], rom = k == 8 ? 1 : k == 11 ? 2 : k == 6 ? 3 : 0;
        if (!rom || m->fbank[k]) continue;
        u32 slot = 1;
        while (slot < 8 && m->ps.bank[slot].loaded) slot++;
        if (slot < 8 && spt_bank_load_rom(&m->ps, slot, (u32)rom)) m->fbank[k] = (u8)slot;
    }
    // the items' bank (itManagerInitItems loads it with the item manager, in every match)
    {
        u32 slot = 1;
        while (slot < 8 && m->ps.bank[slot].loaded) slot++;
        if (slot < 8 && spt_bank_load_rom(&m->ps, slot, SPT_ROM_ITCOMMON)) m->ibank = (u8)slot;
    }
    // overlay 2's data: the colour animations' scripts
    m->ovl2_len = SSB64_OVL2_ROM_END - SSB64_OVL2_ROM;
    m->ovl2 = malloc(m->ovl2_len);
    if (!m->ovl2 || !ssb64_rom_read(SSB64_OVL2_ROM, m->ovl2_len, m->ovl2)) free(m->ovl2), m->ovl2 = NULL, m->ovl2_len = 0;
    ssb64_rom_reset_arena();
    for (u32 i = 0; i < m->nfile; i++) m->file[i].v = ssb64_file_load(m->file[i].id);
    u32 used = 0;
    u8 *mem = ssb64_rom_take_arena(&used);
    sm_unlock(SM_GAME_SSB64);
    m->gm.mem = mem;
    m->gm.base = SSB64_VADDR_BASE;
    m->gm.size = used;
    if (!ok || !mem || !file_v(m, SSB64_llEFCommonEffects1FileID)) {
        fprintf(stderr, "ssb64 effects: the common particle bank or effect files couldn't be read\n");
        v_destroy(m);
        return NULL;
    }
    const char *lg = getenv("SSB64_VFX_LOG");
    m->log = lg ? atoi(lg) : 0;   // (before the templates: level 2 dumps their draws as they are built)
    // the templates of the common effects up front (the fighters' when first used)
    for (u32 d = 0; d < SSB64_EFD_COUNT; d++)
        if (kSsb64EfxDescs[d].file != 0xFF) tmpl_build(m, (s32)d);
    m->st.load_ms = (f32)(now_ms() - t0);
    return m;
}
