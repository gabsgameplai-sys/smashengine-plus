// brawl_vfx.c — Brawl's special-move effects over the shared effects layer (see brawl_vfx.h).
#include "brawl_vfx.h"
#include "sm_envonce.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_anim.h"
#include "brawl_article.h"
#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_mdl0.h"
#include "brawl_disc.h"
#include "brawl_entry.h"
#include "brawl_model.h"
#include "brawl_fighters.h"
#include "brawl_fxevent.h"
#include "brawl_game.h"
#include "brawl_fx_banks.h"
#include "brawl_hitfx.h"
#include "brawl_ptcl.h"
#include "brawl_quake.h"
#include "brawl_reff.h"
#include "brawl_skel.h"
#include "brawl_trail.h"
#include "sm_lock.h"

#define BV_SLOT_KC 64          // Kirby's copy banks (graphic file numbers 0x105..0x12A) from this slot on (vfx_slot)
#define BV_KC_FILES 38
// The Subspace enemies' own effect files keep their graphic file numbers as their slots (0x7D Kuribo .. 0xC4 FalconFlyer, past the Kirby copies' slots;
// brawl_fx_banks.h, vfx_slot)
#define BV_FILES (BV_ENEMY_LAST + 1)   // file numbers: 0 ef_common, ftKind + 1 a fighter's
#define BV_INST 96
#define BV_MODELS 64           // effect models per file (BRRES type 2 index)
#define BV_TEXBRES 6

// A model effect's data (an effect ARC's type-2 BRRES: an MDL0 with optional CHR0 / CLR0 / SRT0 animations): CPU side, one per
// file and index; each running instance has its own GPU upload (its materials animate on their own clock).
typedef struct BvModel {
    bool tried, ok;
    const u8 *clr_v[8];            // every AnmClr of the BRRES (a model with per-port colour variants: ef_common 20 Shield _1.._5)
    u32 clr_vsz[8], nclr_v;
    BrawlBres bres;
    u8 *own;                       // the BRRES's bytes (read in place)
    BrawlBres texres[BV_TEXBRES];  // the texture BRRES the model reads
    u8 *texown[BV_TEXBRES];
    u32 ntex;
    BrawlTexLib *tl;
    BrawlMdl md;
    RmModel rm;
    bool eagle;   // the Falcon Punch's eagle / Nayru's Love's crystal: loaded although they have indirect stages (their warp moves the screen copy: fb_pass)
    // the draws that read the screen copy "FB" (a refraction): 1 + the map slot that samples it, 0 none. Drawn in two passes (fb_pass)
    u8 *fbmap;
    bool fbany;   // some draw does
    u32 *vtex;    // per RmModel texture: its effects-pass handle (the screen copy's warp texture, fb_pass), 0 not made yet
    bool shield;  // ef_common 20's model (the shield bubble): its "main" draw (the indirect-warped ripple layer) is not drawn
    bool psim;    // PSI Magnet's dome: its "ind" draw (the indirect source) is not drawn
    BrawlSkeleton bsk;
    Skeleton sk;
    const Clip *clip;              // the CHR0 (NULL: the rest pose)
    bool loops;                    // its bone animation (CHR0) loops: the game gives the model no life of its own
    u32 frames;                    // the animations' longest
    u32 loop_frames;               // the CHR0's frame count when it has the loop policy (the period of its loop)
    u32 *anim_draw, nanim;         // the draws whose material an animation changes
    u32 *part;                     // part of draw i
    u16 *vis;
    u8 *vis_rest;
    const u8 *vis0;                // the VIS0 (NULL none): which nodes show at a frame (a spark's parts come and go)
    u32 vis0_size;
} BvModel;

#define BV_GHOSTS 48

typedef struct BvInst {
    bool used;
    BvModel *model;            // a model effect's data, NULL none
    void *mgpu;                // its upload
    u32 mframe, mlife;         // the model's animation frame and the frames it lasts
    bool ptcl;                 // there are particles (bp fx valid)
    BpFx fx;
    // the emitters that ride the model's own nodes (the EFLS entry's RE3D rows other than TopN: node_fx_step), each made on its row's start frame
    // and stopped when the model ends; their particles keep the slot alive (claim brawl.fx.re3d-nodes)
    u8 nnfx;
    s16 nbone[8];
    s32 nem[8];
    BpFx nfx[8];
    u8 nstate[8];              // 0 not made yet, 1 emitting, 2 stopped
    u16 nstart[8];             // the model frame it starts on
    const BrfFile *nfile;
    s32 ent;                   // the entity the effect is placed on, -1 none
    s32 host1;                 // 1 + the fighter whose model the node is, 0 none (an article without a model: the Jet Hammer's, claim brawl.dedede.jet-effects)
    s32 bone;                  // its bone (a model node index), -1 the model root
    bool follow;               // the effect follows the bone (11 01); else it was placed once
    bool end_on_change;        // it ends with the action (the command's boolean; see ends_action)
    u8 end_delay;              // ticks until it ends (a trace's glow outlives the trace by two ticks), 0 none
    bool ends_action;          // the game honours that flag for it: 11 02 requests and code attaches (see start_inst)
    s32 status;                // the entity's status when it started
    u32 gid;                   // the graphic id
    u32 cause;                 // the event's cause (rollback)
    f32 pos[3], rot[3], scale; // the command's offset (degrees for the rotation) and scale
    bool nodescale;            // placed at a node (reqNode): the offset goes through the node's scale, the effect's own scale is the command's alone
    bool norot;                // follows the node's position only, its axes the world's (11 19)
    bool lronly;               // a fighter's 11 00 with its last boolean false: the node's position, the fighter's facing for the axes (claim brawl.fx.reqnode-rot)
    bool no_pause;             // keeps running through its owner's hitlag (a victim's body effect: reqNode in the game)
    u32 prev_hitlag;           // its owner's hitlag on the previous tick (the pause starts the tick after the hit)
    u8 prop_k;                 // an entrance prop's follower (entry_prop_fx_step): 1 + its offset's number; 0 otherwise
    bool outlive;              // a node request of an article without follow: placed once, it outlives the article
    bool world;                // pos / rot place it in the world directly (a hit's spark), not on an entity's bone
    bool place_once;           // a node request without follow (11 00, 11 1A..1C): the bone's matrix at the request is kept, a model drawn from it does not follow the bone
    bool rest_pose;            // placed by the fighter's bind pose at its place (a request on the entrance's first frame: the previous frame's nodes)
    bool froze;                // froot is valid
    f32 froot[3][4];           // the root at the request (place_once)
    u8 clr_var;                // which of the model's AnmClr variants it draws with
    bool mnoanim;              // the model has no animation
    u32 life_cap;              // ended at this age (0: its own life)
    u32 pgone;                 // the age at which its particles were first seen gone (0: not yet)
    u32 age;                   // display ticks since it started (BrawlVfxTrace)
    bool wait;                 // its emitter waits for its article's place (started on an article not yet placed): spawned at the first resolved pose
    const BrfFile *wf;         // (the waiting emitter: file, emitter, seed, age)
    s32 wem;
    u32 wseed, wage;
} BvInst;

// A hit's victim-side effects that outlast the event (brawl_hitfx.h): the victim's shake, the body effect script that respawns the body
// effect every few ticks, and the camera quake. Presentation only: stepped on the display clock, dropped with their event's cause.
typedef struct BvShake { bool used; s32 ent; u32 left, total, cause, kind; } BvShake;
typedef struct BvTrail { bool used, started; s32 ent, node, status; u32 id, cause, seed; f32 dist, last[3]; } BvTrail;
typedef struct BvBody { bool used; s32 ent; u32 id, period, count, wait, cause, seed, cycle; } BvBody;
// A fighter's flash overlay (PSA module 0x21: Flash Overlay Effect / Change Flash Overlay Color / Terminate Flash Effect, and the common-effect
// scripts the game's code asks for): the colour blended over the model, c = mix(c, rgb, a) (VfxGame.overlay). Presentation only, display clock.
// claim brawl.fx.flash-overlay
typedef struct BvFlStep { u8 op; s16 f; u8 c[4]; } BvFlStep;   // op 0 flash(c), 1 change(f frames, c), 2 wait f, 3 terminate
typedef struct BvFlash {
    bool used;
    s32 ent, status, index;       // index: the common script running (-1 none)
    u32 cause;
    f32 col[4], from[4], to[4];   // 0..255
    s32 dur, t;
    const BvFlStep *steps;        // a common-effect script being run (NULL none)
    s32 nsteps, pc, wait;
    bool keep;                    // the script runs through status changes until it is removed (a kept common script the sim asked to keep: 0x2110's args[2])
    s32 pend;                     // a kept common script waiting under a stronger one, started again when that one ends (-1 none)
    // the flash light (21 05 Flash Light Effect r g b a x y, 21 07 Change Flash Light Color frames r g b a): the model lit by rgb x a from the source
    // direction (x along the facing, y up), beside the overlay; ends as the overlay does. claim brawl.fx.flash-light
    bool light;
    f32 lcol[4], lfrom[4], lto[4], lsrc[2];
    s32 ldur, lt;
} BvFlash;
// A weapon trail (PSA 11 03 / 11 04 Sword Glow; brawl_trail.h): the ring of samples the game keeps (ecTrace), stepped once per display tick.
// claims brawl.trail.*
#define BV_TRACES 16
#define BV_TRACE_RING 33
typedef struct BvTrace {
    bool used, tube, end_on_change, ended;
    s32 ent, status;
    u32 cause, id;
    s32 bone[2];
    f32 off[2][3];
    u32 type, n, filled, cur, attach, age;   // n: ring size (count + 1); filled: samples held (at most n - 1); cur: the newest's slot
    f32 fade, step;
    BrawlTrailPt ring[BV_TRACE_RING];
    u32 sides, axis;   // a tube (11 04): the ring's sides and the node's local axis the tube runs along (0 x, 1 y, else z)
    f32 vrep;          // the texture's repeats round the tube
    f32 dir[BV_TRACE_RING][3];   // the axis in the world, per ring slot (ecTrace +4)
} BvTrace;
#define BV_TRTEX 24
typedef struct BvTrTex { bool tried; u32 type; u32 gpu; } BvTrTex;
#define BV_FLASHES 8
#define BV_SHAKES 8
#define BV_BODIES 16
#define BV_TRAILS 8

typedef struct BvArc { BrawlArc arc; bool have; } BvArc;

#define BV_PROPS 4
struct BrawlVfx {
    VfxGpu gpu;
    // the entrance props' models (brawl_entry.h: Wario's bike, the Blue Falcon), loaded on first use for their effects' nodes (entry_prop_fx_step); kind + 1, 0 free
    BrawlArticleModel *prop[BV_PROPS];
    s32 prop_kind[BV_PROPS];
    u32 white_tex;   // a white texture (the screen-copy pass's mask and warp: fb_pass)
    BrfFile *file[BV_FILES];
    bool tried[BV_FILES], linked[BV_FILES];
    BvArc arc[BV_FILES];
    BvModel *model[BV_FILES][BV_MODELS];
    BpSys *bp;
    BvInst inst[BV_INST];
    // killed effects whose particles are still dying out (diagnostic: the life rows count their tail as the game's ecEnd does; only kept with a trace sink)
    BvInst ghost[BV_GHOSTS];
    const char *ghost_why[BV_GHOSTS];
    BvShake shake[BV_SHAKES];
    BvBody body[BV_BODIES];
    BvTrail trail[BV_TRAILS];
    BvFlash flash[BV_FLASHES];
    BvTrace tr[BV_TRACES];
    BvTrTex trtex[BV_TRTEX];
    u32 next_trace;
    BrawlQuake qk;     // the camera quake's state (brawl_quake.h), stepped with the adapter
    f32 qoff[2];       // its offset after the last step, in pixels of a 640x480 picture
    u32 quake_cause;
    u32 next_cause;
    u8 node_cycle[64];   // per entity: the next of its body points a script effect on node -2 takes (soEffectModuleImpl::getNode, round robin)
    BrawlVfxTraceFn trace;
    u32 nsteps;
    void *trace_user;
    const World *w;
    f32 cam[3][4], view[3][4];
    BrawlVfxStats st;
    char path[128];    // the bank in BV_SLOT_PATH (brawl_vfx_play)
    // The puppet (brawl_vfx_puppet): a posed fighter with no World, entity BRAWL_VFX_PUPPET. Its "status" is a counter its owner moves on at
    // each motion change (brawl_vfx_puppet_change), so the effects and trails that end with the action end there as a match's do.
    bool pup;
    s32 pup_kind, pup_status;
    u32 pup_n, pup_seq, pup_tick;
    f32 pup_node[SM_MAX_BONES][3][4];
};

// --- files -------------------------------------------------------------------------------------------------

static const BrawlFighterFiles *files_of_kind(s32 kind)
{
    for (u32 i = 0; i < sizeof kBrawlFighters / sizeof kBrawlFighters[0]; i++)
        if (kBrawlFighters[i].kind == kind) return &kBrawlFighters[i];
    return NULL;
}

// The three effect resources of an effect ARC (EFLS, REFF, REFT: type 1 index 0 / 1 / 2); the ARC stays for its models.
static BrfFile *load_from_arc(BrawlVfx *b, s32 file, const u8 *bytes, u32 size)
{
    BvArc *ar = &b->arc[file];
    if (!brawl_arc_parse(bytes, size, &ar->arc)) return NULL;
    ar->have = true;
    const u8 *p[3] = { 0 };
    u32 n[3] = { 0 };
    u8 *own[3] = { 0 };
    for (int k = 0; k < 3; k++) {
        int c = brawl_arc_find(&ar->arc, 1, k);
        if (c >= 0) p[k] = brawl_arc_child_bytes(&ar->arc, (u32)c, &n[k], &own[k]);
    }
    BrfFile *f = brf_load(p[0], n[0], p[1], n[1], p[2], n[2]);
    for (int k = 0; k < 3; k++) free(own[k]);
    return f;
}

// The adventure's shared effect file (the scripts' 11 xx ids' file number 0x103; claim brawl.enemy.effect-files): effect/ef_advcommon.pac (index 10
// PtcAdvCmnBulletDead, the dying status's), in a slot past the fighters' (ftKind + 1 <= 0x36). The enemies' own files: kEnemyBank.
#define BV_SLOT_ADVCMN 0x3F
#define BV_SLOT_PATH 0x3D   // the asset browser's bank named by its path (brawl_vfx_play), one at a time
// The stages' own effect files (ef_id.h Ef_Resource_Stage_*: the stage gimmicks' graphics, brawl_gimmick.c) take slots past the fighters'
// too: 0x54 Green Hill Zone's (effect/stage/rantou/ef_StgGreenhill.pac: 1 the floor's dust), 0x56 Hanenbow's.
#define BV_SLOT_STG_GREENHILL 0x3B
#define BV_SLOT_STG_PLANKTON 0x3A
#define BV_SLOT_STG_MANSION 0x3C   // 0x35 Luigi's Mansion's (effect/stage/rantou/ef_StgMansion.pac: 1..8 the rooms' and pillars' dust, the rebuild's flash; brawl_gimmick.c)
// Kirby's copy abilities' effect banks: graphic file 0x105 + k is effect/kirby_cp/ef_Kb<name>.pac, one per ability in the fighters' ftKind order
// (data/assets/brawl/effects.roles; ef_KbZelda's 0x111 holds the Sheik copy's too). Without them no copy's own effect was drawn (the Nayru's Love
// crystal, the Olimar copy's antenna lights; claim brawl.fx.kirby-copy-banks)
static const char *const kKcBank[BV_KC_FILES] = {
    "Mario", "Donkey", "Link", "Samus", "Yoshi", "Fox", "Pikachu", "Luigi", "Captain", "Ness", "Koopa", "Peach", "Zelda", "Sheik", "Popo", "Marth",
    "Gamewatch", "Falco", "Ganon", "Wario", "Metaknight", "Pit", "Szerosuit", "Pikmin", "Lucas", "Diddy", "Pokelizardon", "Pokezenigame",
    "Pokefushigisou", "Dedede", "Lucario", "Ike", "Robot", "Purin", "Toonlink", "Wolf", "Snake", "Sonic",
};

static s32 vfx_slot(s32 file)
{
    if (file >= 0x105 && file < 0x105 + BV_KC_FILES) return BV_SLOT_KC + (file - 0x105);
    if (file >= BV_SLOT_KC && file < BV_SLOT_KC + BV_KC_FILES) return file;   // (a slot already)
    if (file >= BV_ENEMY_FIRST && file <= BV_ENEMY_LAST) return file;          // (an enemy's: its own number)
    if (file == 0x103) return BV_SLOT_ADVCMN;
    if (file == 0x54) return BV_SLOT_STG_GREENHILL;
    if (file == 0x56) return BV_SLOT_STG_PLANKTON;
    if (file == 0x35) return BV_SLOT_STG_MANSION;
    return file >= 0 && file < BV_SLOT_ADVCMN ? file : -1;
}

static BrfFile *load_file(BrawlVfx *b, s32 file)
{
    const BrawlFs *fs = brawl_fs();
    if (!fs) return NULL;
    char path[256];
    BrfFile *out = NULL;
    sm_lock(SM_GAME_BRAWL);
    if (file == BV_SLOT_PATH) {
        u32 n;
        u8 *bb = b->path[0] ? brawl_fs_read(fs, b->path, &n) : NULL;
        if (bb) out = load_from_arc(b, file, bb, n), free(bb);
    } else if (file == BV_SLOT_STG_GREENHILL || file == BV_SLOT_STG_PLANKTON || file == BV_SLOT_STG_MANSION) {
        u32 n;
        u8 *bb = brawl_fs_read(fs, file == BV_SLOT_STG_GREENHILL ? "effect/stage/rantou/ef_StgGreenhill.pac" : file == BV_SLOT_STG_MANSION ? "effect/stage/rantou/ef_StgMansion.pac" : "effect/stage/rantou/ef_StgPlankton.pac", &n);
        if (bb) out = load_from_arc(b, file, bb, n), free(bb);
    } else if (file >= BV_ENEMY_FIRST && file <= BV_ENEMY_LAST) {
        u32 n;
        snprintf(path, sizeof path, "effect/enemy/ef_%s.pac", brawl_fx_enemy_bank(file));
        u8 *bb = brawl_fs_read(fs, path, &n);
        if (bb) out = load_from_arc(b, file, bb, n), free(bb);
    } else if (file >= BV_SLOT_KC && file < BV_SLOT_KC + BV_KC_FILES) {
        u32 n;
        snprintf(path, sizeof path, "effect/kirby_cp/ef_Kb%s.pac", kKcBank[file - BV_SLOT_KC]);
        u8 *bb = brawl_fs_read(fs, path, &n);
        if (bb) out = load_from_arc(b, file, bb, n), free(bb);
    } else if (file == 0 || file == BV_SLOT_ADVCMN) {
        u32 n;
        u8 *bb = brawl_fs_read(fs, file == BV_SLOT_ADVCMN ? "effect/ef_advcommon.pac" : "effect/ef_common.pac", &n);
        if (bb) out = load_from_arc(b, file, bb, n), free(bb);
    } else {
        const BrawlFighterFiles *ff = files_of_kind(file - 1);
        if (ff) {
            snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
            u32 n;
            u8 *bb = brawl_fs_read(fs, path, &n);
            BrawlArc a;
            if (bb && brawl_arc_parse(bb, n, &a)) {
                int c = brawl_arc_find(&a, 8, -1);
                if (c >= 0) {
                    u32 sz;
                    u8 *own = NULL;
                    const u8 *eb = brawl_arc_child_bytes(&a, (u32)c, &sz, &own);
                    if (eb) out = load_from_arc(b, file, eb, sz);
                    free(own);
                }
                brawl_arc_free(&a);
            }
            free(bb);
            // The Pokemon Trainer's four (the Trainer and his three Pokemon) keep their effect ARC outside their fighter file: effect/fighter/ef_<dir>.pac
            // (the same ARC the shared FitPokeTrainerEff.pac holds); without it none of their own effects started (claim brawl.fx.pokemon-file).
            if (!out) {
                snprintf(path, sizeof path, "effect/fighter/ef_%s.pac", ff->dir);
                bb = brawl_fs_read(fs, path, &n);
                if (bb) out = load_from_arc(b, file, bb, n);
                free(bb);
            }
        }
    }
    sm_unlock(SM_GAME_BRAWL);
    return out;
}

static BrfFile *file_get(BrawlVfx *b, s32 file)
{
    file = vfx_slot(file);
    if (file < 0 || file >= BV_FILES) return NULL;
    if (!b->tried[file]) {
        b->tried[file] = true;
        b->file[file] = load_file(b, file);
    }
    if (b->file[file] && file && !b->linked[file]) {
        b->linked[file] = true;
        brf_link(b->file[file], b->file[0] ? b->file[0] : file_get(b, 0));
    }
    return b->file[file];
}

// --- model effects -------------------------------------------------------------------------------------------

static void model_add_tex(BvModel *m, BvArc *a)
{
    if (!a->have) return;
    for (u32 i = 0; i < a->arc.nchildren && m->ntex < BV_TEXBRES; i++) {
        if (a->arc.child[i].type != 3) continue;
        u32 sz;
        u8 *own = NULL;
        const u8 *bb = brawl_arc_child_bytes(&a->arc, i, &sz, &own);
        if (bb && brawl_bres_open(&m->texres[m->ntex], bb, sz)) {
            m->texown[m->ntex] = own;
            brawl_texlib_add(m->tl, &m->texres[m->ntex]);
            m->ntex++;
        } else {
            free(own);
        }
    }
}

static u32 anm_frames(const u8 *p, u32 off) { return p ? (u32)(p[off] << 8 | p[off + 1]) : 0; }

// The model of EFLS brres index `idx` of file `file` (an ARC child of type 2, index idx): MDL0, textures, animations.
static BvModel *model_get(BrawlVfx *b, s32 file, s32 idx)
{
    file = vfx_slot(file);
    if (file < 0 || file >= BV_FILES || idx < 0 || idx >= BV_MODELS) return NULL;
    BvModel *m = b->model[file][idx];
    if (m) return m->ok ? m : NULL;
    m = calloc(1, sizeof *m);
    b->model[file][idx] = m;
    BvArc *a = &b->arc[file];
    if (!a->have) return NULL;
    int c = brawl_arc_find(&a->arc, 2, idx);
    if (c < 0) return NULL;
    u32 sz;
    const u8 *bb = brawl_arc_child_bytes(&a->arc, (u32)c, &sz, &m->own);
    if (!bb || !brawl_bres_open(&m->bres, bb, sz)) return NULL;
    m->tl = calloc(1, sizeof *m->tl);
    brawl_texlib_add(m->tl, &m->bres);
    model_add_tex(m, a);
    if (file) model_add_tex(m, &b->arc[0]);
    const char *nm;
    u32 msz;
    const u8 *mdl = brawl_bres_file(&m->bres, "3DModels(NW4R)", 0, &nm, &msz);
    if (!mdl) return NULL;
    char err[96] = "";
    if (!brawl_mdl_open(&m->md, &m->bres, mdl, msz, err, sizeof err)) return NULL;
    u32 csz = 0, ssz = 0, hsz = 0;
    const u8 *clr = brawl_bres_file(&m->bres, "AnmClr(NW4R)", 0, &nm, &csz);
    const u8 *srt = brawl_bres_file(&m->bres, "AnmTexSrt(NW4R)", 0, &nm, &ssz);
    const u8 *pat = brawl_bres_file(&m->bres, "AnmTexPat(NW4R)", 0, &nm, &hsz);
    m->md.clr0 = clr, m->md.clr_size = csz;
    for (int k = 0, n = brawl_bres_count(&m->bres, "AnmClr(NW4R)"); k < n && k < 8; k++)
        m->clr_v[m->nclr_v] = brawl_bres_file(&m->bres, "AnmClr(NW4R)", k, &nm, &m->clr_vsz[m->nclr_v]), m->nclr_v++;
    m->md.srt0 = srt, m->md.srt_size = ssz;
    m->md.pat0 = pat, m->md.pat_size = hsz;
    rm_init(&m->rm);
    if (!brawl_mdl_import(&m->md, &m->rm, m->tl)) return NULL;
    brawl_mdl_import_pat0_textures(&m->md, &m->rm, m->tl);
    u32 chsz = 0;
    const u8 *chr = brawl_bres_file(&m->bres, "AnmChr(NW4R)", 0, &nm, &chsz);
    if (brawl_skeleton_load(&m->bres, NULL, &m->bsk)) {
        m->sk = brawl_skeleton_core(&m->bsk);
        BrawlClipInfo ci;
        if (chr) m->clip = brawl_clip_load(&m->bres, chr, chsz, &m->bsk, &ci);
        if (chr && m->clip) m->loop_frames = ci.frames;
    }
    u32 nd = m->md.ndraws, nb = m->md.nbones;
    m->part = malloc(sizeof *m->part * (nd ? nd : 1));
    m->vis = malloc(sizeof *m->vis * (nd ? nd : 1));
    m->vis_rest = malloc(nb ? nb : 1);
    m->anim_draw = malloc(sizeof *m->anim_draw * (nd ? nd : 1));
    for (u32 i = 0; i < nd; i++) {
        m->part[i] = (u32)m->md.draw[i].part, m->vis[i] = m->md.draw[i].vis;
        if (brawl_mdl_material_animated(&m->md, i)) m->anim_draw[m->nanim++] = i;
    }
    for (u32 i = 0; i < nb; i++) m->vis_rest[i] = (m->md.bone[i].flags & 0x100) != 0;
    m->vis0 = brawl_bres_file(&m->bres, "AnmVis(NW4R)", 0, &nm, &m->vis0_size);
    u32 fr = m->clip ? (u32)m->clip->length : 0;
    if (anm_frames(clr, 0x1C) > fr) fr = anm_frames(clr, 0x1C);
    if (anm_frames(srt, 0x1C) > fr) fr = anm_frames(srt, 0x1C);
    m->frames = fr;
    // ref: the CHR0 header's loop word (+0x20): a looping bone animation gives the effect model no life of its own (ecNew's model life -1: it
    // runs until the action ends or it is killed): Falco's and Fox's reflector shine, the revival platform. claim brawl.fx.model-loop
    m->loops = chr && chsz >= 0x24 && (chr[0x20] | chr[0x21] | chr[0x22] | chr[0x23]) != 0;
    if (SM_ENV_ONCE("SM_FXMODEL_LOG")) {
        static const char *fold[] = { "AnmChr(NW4R)", "AnmClr(NW4R)", "AnmTexSrt(NW4R)", "AnmTexPat(NW4R)", "AnmVis(NW4R)", "AnmShp(NW4R)" };
        fprintf(stderr, "fxmodel: file %d idx %d draws %u bones %u frames %u loops %d (tev_ind %u uv_over %u map_over %u)\n", file, idx, nd, nb, fr, (int)m->loops, m->md.st.tev_ind, m->md.st.uv_overflow, m->md.st.map_overflow);
        for (u32 q = 0; q < nd; q++) fprintf(stderr, "    draw %u: %s prio %u xlu %u\n", q, m->md.draw[q].mat_name, m->md.draw[q].prio, m->md.draw[q].xlu);
        for (u32 f = 0; f < 6; f++)
            for (int k = 0, n = brawl_bres_count(&m->bres, fold[f]); k < n; k++) {
                u32 s2 = 0;
                const u8 *d = brawl_bres_file(&m->bres, fold[f], k, &nm, &s2);
                fprintf(stderr, "  %s %s size %u frames %u policy %u\n", fold[f], nm, s2, anm_frames(d, 0x1C),
                        d && s2 >= 0x24 ? (u32)d[0x20] << 24 | (u32)d[0x21] << 16 | (u32)d[0x22] << 8 | d[0x23] : 0u);
            }
        if (m->vis0 || brawl_bres_count(&m->bres, "AnmVis(NW4R)")) {
            const u8 *v0 = brawl_bres_file(&m->bres, "AnmVis(NW4R)", 0, &nm, &csz);
            fprintf(stderr, "  visible draws per frame:");
            for (u32 f = 0; f < (fr ? fr : 1); f++) {
                u8 vv[SM_MAX_BONES];
                memcpy(vv, m->vis_rest, nb);
                brawl_mdl_vis0_apply(&m->bres, v0, csz, &m->md, (f32)f, vv);
                u32 c = 0;
                for (u32 i = 0; i < nd; i++) c += m->vis[i] >= nb || vv[m->vis[i]];
                fprintf(stderr, " %u", c);
            }
            fputc('\n', stderr);
        }
        for (u32 i = 0; i < nd; i++) {
            fprintf(stderr, "  draw %u mat %s anim %d\n", i, m->md.draw[i].mat_name, brawl_mdl_material_animated(&m->md, i));
            if ((s32)m->part[i] >= 0 && m->part[i] < m->rm.np) {
                const RmDraw *rd = &m->rm.d[m->rm.p[m->part[i]].first_draw];
                fprintf(stderr, "    rm: blend %u/%u flags %x layer %u chan %u nstages %u tex %d,%d wrap %u,%u prim %u,%u,%u,%u env %u,%u,%u,%u amb %u,%u,%u,%u\n", rd->blend_src, rd->blend_dst,
                        (unsigned)rd->flags, rd->layer, rd->chan, rd->nstages, (int)rd->tex[0], (int)rd->tex[1], rd->wrap[0][0], rd->wrap[0][1], rd->prim[0], rd->prim[1], rd->prim[2],
                        rd->prim[3], rd->env[0], rd->env[1], rd->env[2], rd->env[3], rd->amb[0], rd->amb[1], rd->amb[2], rd->amb[3]);
                for (u32 q = 0; q < rd->nstages; q++) {
                    const RmStage *sg = &rd->stage[q];
                    fprintf(stderr, "      stage %u c %u,%u,%u,%u a %u,%u,%u,%u op %u/%u bias %u/%u scale %u/%u clamp %u/%u map %d swap %02x k %u,%u,%u,%u\n", q, sg->cin[0], sg->cin[1], sg->cin[2],
                            sg->cin[3], sg->ain[0], sg->ain[1], sg->ain[2], sg->ain[3], sg->cop, sg->aop, sg->cbias, sg->abias, sg->cscale, sg->ascale, sg->cclamp, sg->aclamp, sg->map,
                            sg->tswap, sg->k[0], sg->k[1], sg->k[2], sg->k[3]);
                }
                fprintf(stderr, "      texgen %u texmtx %.3f %.3f %.3f | %.3f %.3f %.3f\n", rd->texgen[0], (double)rd->texmtx[0][0], (double)rd->texmtx[0][1], (double)rd->texmtx[0][2],
                        (double)rd->texmtx[0][3], (double)rd->texmtx[0][4], (double)rd->texmtx[0][5]);
                if (rd->count) {
                    f32 lo[3] = { 1e9F, 1e9F, 1e9F }, hi[3] = { -1e9F, -1e9F, -1e9F }, ulo[2] = { 1e9F, 1e9F }, uhi[2] = { -1e9F, -1e9F };
                    for (u32 k = rd->first; k < rd->first + rd->count; k++) {
                        const RmVertex *vv = &m->rm.v[k];
                        for (int c = 0; c < 3; c++) lo[c] = fminf(lo[c], vv->pos[c]), hi[c] = fmaxf(hi[c], vv->pos[c]);
                        for (int c = 0; c < 2; c++) ulo[c] = fminf(ulo[c], vv->uv0[c]), uhi[c] = fmaxf(uhi[c], vv->uv0[c]);
                    }
                    if (rd->count <= 12 || SM_ENV_ONCE("SM_FXMODEL_VERTS"))   // (SM_FXMODEL_VERTS=1: every vertex)
                        for (u32 k = rd->first; k < rd->first + rd->count; k++) {
                            const RmVertex *vv = &m->rm.v[k];
                            fprintf(stderr, "        v %.1f %.1f %.1f uv %.2f %.2f col %u %u %u %u bone %u\n", (double)vv->pos[0], (double)vv->pos[1], (double)vv->pos[2], (double)vv->uv0[0], (double)vv->uv0[1],
                                    vv->color[0], vv->color[1], vv->color[2], vv->color[3], vv->bone);
                        }
                    fprintf(stderr, "      verts %u pos %.1f..%.1f %.1f..%.1f %.1f..%.1f uv %.2f..%.2f %.2f..%.2f\n", rd->count, (double)lo[0], (double)hi[0], (double)lo[1], (double)hi[1],
                            (double)lo[2], (double)hi[2], (double)ulo[0], (double)uhi[0], (double)ulo[1], (double)uhi[1]);
                }
                for (int tq = 0; tq < 4; tq++) if (rd->tex[tq] >= 0) {
                    const RmTexture *tx = &m->rm.t[rd->tex[tq]];
                    u64 sa = 0, sr = 0;
                    for (u32 k = 0; k < (u32)tx->w * tx->h; k++) sa += tx->rgba[k * 4 + 3], sr += tx->rgba[k * 4];
                    if (SM_ENV_ONCE("SM_FXTEX_DIR")) {
                        char pth[512];
                        snprintf(pth, sizeof pth, "%s/m%d_%u_d%u_t%d.ppm", SM_ENV_ONCE("SM_FXTEX_DIR"), file, (unsigned)idx, i, tq);
                        FILE *pf = fopen(pth, "wb");
                        if (pf) {
                            fprintf(pf, "P6\n%u %u\n255\n", tx->w, tx->h);
                            for (u32 k = 0; k < (u32)tx->w * tx->h; k++) fwrite(tx->rgba + k * 4, 1, 3, pf);
                            fclose(pf);
                        }
                    }
                    fprintf(stderr, "      tex%d %ux%u mean r %u a %u\n", tq, tx->w, tx->h, (unsigned)(sr / ((u64)tx->w * tx->h)), (unsigned)(sa / ((u64)tx->w * tx->h)));
                }
            }
            if (SM_ENV_ONCE("SM_FXMODEL_CLR"))
                for (u32 fr2 = 0; fr2 < 241; fr2 += atoi(SM_ENV_ONCE("SM_FXMODEL_CLR")) > 1 ? (u32)atoi(SM_ENV_ONCE("SM_FXMODEL_CLR")) : 120)   // (SM_FXMODEL_CLR=N: every N frames)
                    for (u32 vv = 0; vv < (m->nclr_v ? m->nclr_v : 1); vv++) {
                    if (m->nclr_v) m->md.clr0 = m->clr_v[vv], m->md.clr_size = m->clr_vsz[vv];
                    fprintf(stderr, "    var %u", vv);
                    RmDraw t2;
                    if (!brawl_mdl_material_at(&m->md, &m->rm, m->tl, i, (f32)fr2, &t2)) continue;
                    fprintf(stderr, "    blend %u/%u flags %x layer %u amb %u,%u,%u,%u chan %u", t2.blend_src, t2.blend_dst, t2.flags, t2.layer, t2.amb[0], t2.amb[1], t2.amb[2], t2.amb[3], t2.chan);
                    fprintf(stderr, "    f%u prim %u,%u,%u,%u env %u,%u,%u,%u stages %u", fr2, t2.prim[0], t2.prim[1], t2.prim[2], t2.prim[3], t2.env[0], t2.env[1], t2.env[2], t2.env[3], t2.nstages);
                    for (u32 q = 0; q < t2.nstages; q++) fprintf(stderr, " k%u=%u,%u,%u,%u cin %u%u%u%u map %d", q, t2.stage[q].k[0], t2.stage[q].k[1], t2.stage[q].k[2], t2.stage[q].k[3], t2.stage[q].cin[0], t2.stage[q].cin[1], t2.stage[q].cin[2], t2.stage[q].cin[3], t2.stage[q].map);
                    fputc('\n', stderr);
                }
        }
        m->md.clr0 = clr, m->md.clr_size = csz;
    }
    bool has_genzan = false;   // (the shield bubble, ef_common 20: its indirect stage is the "main" draw's, which is not drawn: see BvModel.shield; "genzan" is the subtract layer)
    for (u32 i = 0; i < nd; i++) has_genzan |= !strcmp(m->md.draw[i].mat_name, "genzan");
    // the Falcon Punch's eagle (ef_captain model 0, seven lambert12 draws, each with a heat-warp indirect stage on its screen copy: fb_pass)
    const bool eagle = ((file == 10 || file == BV_SLOT_KC + 0x08) && idx == 0 && !strcmp(m->md.draw[0].mat_name, "lambert12")) ||
                       (file == 14 && idx == 2) || file == BV_SLOT_KC + 0x0C;   // (Zelda's Nayru's Love crystal, ef_zelda model 2: indirect stages on 9 of its 18 draws, drawn without them; claim brawl.zelda.nayru-fx; Kirby's copies: ef_KbCaptain's eagle, ef_KbZelda's crystal, its only model)
    // Jigglypuff's Sing rings (ef_purin model 0, EffPurinUtau: one ring draw with an indirect stage): drawn without the indirect stage, blended as its material says
    const bool utau = file == 38 && idx == 0;
    // The Poke Ball's burst (ef_common model 25, EffCommonMonsterball, the model of entry 56 PtcCommonMonsterball): the blue fan of rays ("flash", no
    // indirect stage) and two floor rings whose first stage reads an indirect warp (ring, ring1). Refused for the rings' warp, the whole model was missing:
    // the long cyan-blue rays of the Poke Ball entrances (Pikachu, Jigglypuff). Drawn with the rings unwarped.
    // claim brawl.fx.mball-model
    const bool mball = file == 0 && idx == 25;
    // PSI Magnet's dome (ef_ness / ef_lucas model 5: seven draws, one with an indirect stage): drawn without it (claim brawl.pk.magnet-fx)
    const bool psim = (file == 11 || file == 27) && idx == 5;
    // Lucario's Aura Sphere (ef_lucario model 2, EffLucarioHadoudan: the ring, core and glow draws plus an 'ind' draw that is only the indirect texture's source): drawn
    // without the indirect draw, as the Magnet dome is (claim brawl.lucario.ball-model, divergence brawl.lucario.ball-warp)
    const bool ball = file == 34 && idx == 2;
    if ((m->md.st.tev_ind && !(has_genzan && file == 0 && idx == 13) && !eagle && !utau && !psim && !ball && !mball) || (m->md.st.uv_overflow > 1 && !eagle) || m->md.st.map_overflow) {   // materials the renderer reproduces wrongly (a refraction ghost: white): not drawn (divergence brawl.art.effects-partial)
        return NULL;
    }
    m->psim = psim;
    m->shield = file == 0 && idx == 13 && has_genzan;
    // (loaded with their indirect stages: the warp moves the screen copy, fb_pass; the Aura Sphere's 'ind' draw is its blue glow, claim brawl.lucario.ball-glow)
    m->eagle = ((file == 10 || file == BV_SLOT_KC + 0x08) && idx == 0) || (file == 14 && idx == 2) || ball || file == BV_SLOT_KC + 0x0C;
    // The screen copy (the texture named "FB", a 16x16 placeholder the game overwrites with the frame drawn so far): its texels become black, so the
    // model's own upload draws the material's other terms, and the draws that sample it are listed for fb_pass. claim brawl.fx.model-fb
    for (u32 t = 0; t < m->rm.nt && t < m->md.ntexname; t++)
        if (!strcmp(m->md.texname[t], "FB") && m->rm.t[t].rgba) {
            for (u32 k = 0; k < (u32)m->rm.t[t].w * m->rm.t[t].h; k++) m->rm.t[t].rgba[4 * k] = m->rm.t[t].rgba[4 * k + 1] = m->rm.t[t].rgba[4 * k + 2] = 0, m->rm.t[t].rgba[4 * k + 3] = 255;
            m->rm.t[t].levels = 1;   // (level 0 rewritten: the file's levels are stale)
        }
    m->fbmap = calloc(nd ? nd : 1, 1);
    for (u32 i = 0; m->fbmap && i < nd; i++) {
        if ((s32)m->part[i] < 0 || m->part[i] >= m->rm.np || !m->rm.p[m->part[i]].ndraws) continue;
        const RmDraw *rd = &m->rm.d[m->rm.p[m->part[i]].first_draw];
        for (int k = 0; k < RM_MAPS; k++)
            if (rd->tex[k] >= 0 && (u32)rd->tex[k] < m->md.ntexname && !strcmp(m->md.texname[rd->tex[k]], "FB")) m->fbmap[i] = (u8)(1 + k), m->fbany = true;
        if (m->fbmap[i])   // (its upload adds: the screen copy's pass is the blend's other half)
            for (u32 k = 0; k < m->rm.p[m->part[i]].ndraws; k++) m->rm.d[m->rm.p[m->part[i]].first_draw + k].blend_dst = RM_BF_ONE;
    }
    m->ok = true;
    return m;
}

static void model_free(BrawlVfx *b, BvModel *m)
{
    if (!m) return;
    for (u32 t = 0; m->vtex && b->gpu.tex_destroy && t < m->rm.nt; t++)
        if (m->vtex[t]) b->gpu.tex_destroy(b->gpu.user, m->vtex[t]);
    free(m->part), free(m->vis), free(m->vis_rest), free(m->anim_draw), free(m->fbmap), free(m->vtex);
    if (m->clip) brawl_clip_free(m->clip);
    free(m->tl);
    for (u32 i = 0; i < m->ntex; i++) free(m->texown[i]);
    free(m->own);
    free(m);
}

// --- matrices ------------------------------------------------------------------------------------------------

static void mt_from_mat43(f32 out[3][4], const Mat43 *m)
{
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) out[j][i] = m->m[i][j];
        out[i][3] = m->m[3][i];
    }
}

static void mt_mul(f32 o[3][4], const f32 a[3][4], const f32 b[3][4])
{
    f32 r[3][4];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) {
            f32 s = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
            if (j == 3) s += a[i][3];
            r[i][j] = s;
        }
    memcpy(o, r, sizeof r);
}

static void mt_local(f32 m[3][4], const f32 pos[3], const f32 rot_deg[3], f32 scale)
{
    const f32 k = 0.017453292519943295F;
    f32 sx = sinf(rot_deg[0] * k), cx = cosf(rot_deg[0] * k), sy = sinf(rot_deg[1] * k), cy = cosf(rot_deg[1] * k), sz = sinf(rot_deg[2] * k),
        cz = cosf(rot_deg[2] * k);
    f32 r[3][3] = { { cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz },
                    { cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz },
                    { -sy, cy * sx, cx * cy } };
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) m[i][j] = r[i][j] * scale;
        m[i][3] = pos[i];
    }
}

static inline const BrawlArtExt *brawl_art_const(const Entity *e) { return (const BrawlArtExt *)e->game_ext; }

static const Entity *ent_at(const World *w, s32 i)
{
    if (!w || i < 0 || i >= w->nentities) return NULL;
    const Entity *e = &w->entities[i];
    return e->game == SM_GAME_BRAWL ? e : NULL;
}

// The bone's world matrix of the entity now on display (3x4); the model root for a bone out of range. Articles have
// their placement.
static bool bone_world_at(const BrawlVfx *b, s32 ent, s32 bone, f32 out[3][4])
{
    if (ent == BRAWL_VFX_PUPPET) {   // the puppet's node as posed (out of range: node 0, TopN, where a match fighter's root is)
        if (!b->pup || !b->pup_n) return false;
        memcpy(out, b->pup_node[bone >= 0 && (u32)bone < b->pup_n ? bone : 0], 12 * sizeof(f32));
        return true;
    }
    const Entity *e = ent_at(b->w, ent);
    if (!e) return false;
    // a Subspace enemy: the bone of its model as the frontend poses it (the 11 xx event's bone is its skeleton's, as the 06 19 blows' are); out of range, its root below
    if (e->kind == SM_KIND_ARTICLE && brawl_enemy_code(brawl_cart(e)->code) && bone >= 0) {
        static Mat43 epose[SM_MAX_BONES];
        u32 n = brawl_enemy_pose(b->w, e, epose, SM_MAX_BONES);
        if ((u32)bone < n) {
            mt_from_mat43(out, &epose[bone]);
            return true;
        }
    }
    if (e->kind == SM_KIND_FIGHTER) {
        static Mat43 pose[SM_MAX_BONES];
        u32 n = brawl_skel_pose(b->w, e, pose);
        if (bone >= 0 && (u32)bone < n) {
            mt_from_mat43(out, &pose[bone]);
            // ref: ftStatusUniqProcessGuardOn::setShieldScale: the ThrowN node carries the shield's scale (the model scale times the
            // shield size, the sphere's radius); the shield effects follow that node and inherit it (probe: ecNew scl 0.1 on node 67).
            // claim brawl.fx.shield-node-scale. Only while the shield is up: the size stays as the last shield left it, and the effects that
            // ride ThrowN later (the Falcon Punch's eagle and flash, node 64) were drawn that many times too large after any shield (the playtest
            // of 2026-12-03 saw it after a KO). The game's node takes its scale from the motion again once the guard ends.
            const BrawlChar *c = brawl_char(b->w, e);
            if (c && bone == c->bone_ref[0] && e->hit.shield.active && e->hit.shield.size > 0.0F) {
                f32 k = c->model_scale * e->hit.shield.size;
                for (int r = 0; r < 3; r++)
                    for (int q = 0; q < 3; q++) out[r][q] *= k;
            }
            return true;
        }
        Mat43 root;
        brawl_skel_root(b->w, e, &root);
        mt_from_mat43(out, &root);
        return true;
    }
    // an article with a skeleton: the node the effect names, as the article's animation poses it (the Thunder Jolt's spark and
    // crackle ride node 3, which the animation carries along the article's path; its origin stays where it was made).
    // claim brawl.fx.article-node
    // An article whose place has not resolved (position 0, not hung on a bone yet: brawl_art_unplaced) has no node to carry the effect: false, and
    // the effect waits (start_inst / draw_model) instead of standing at the stage's origin. claim brawl.art.unplaced
    // (Samus's held Charge Shot sits at the origin by design, its ball and glow ride her cannon below: never "unplaced". claim brawl.samus.cshot-held)
    if (e->kind == SM_KIND_ARTICLE && e->posture.pos.x == 0.0F && e->posture.pos.y == 0.0F) {
        Vec3 hp0;
        s32 hl0;
        if (!brawl_samus_held_place(b->w, e, &hp0, &hl0) && brawl_art_unplaced(b->w, e)) return false;
    }
    // (Snake's Remote Missile asks for its flame and smoke on node 0, which the effect module reads as no bone: they ride its root, turned with its heading)
    if (e->kind == SM_KIND_ARTICLE && bone < 0 && brawl_art_is_nikita_missile(b->w, e)) bone = 0;
    if (e->kind == SM_KIND_ARTICLE && (bone > 0 || brawl_art_is_nikita_missile(b->w, e))) {
        static Mat43 apose[SM_MAX_BONES];
        u32 n = brawl_art_pose(b->w, e, apose);
        if ((u32)bone < n) {
            mt_from_mat43(out, &apose[bone]);
            // (Zero Suit Samus's Plasma Whip is a chain of bones the animation stretches by scale, 0..0.5 along it: its crackle and tip spark keep their own size on
            // the bones, as the Grapple Beam's do. claim brawl.zss.whip-fx-scale)
            if (brawl_art_is_gbeam(b->w, e) || brawl_art_const(e)->code == BRAWL_ARTC_ZWHIP) {   // (the chain's x stretch is the mesh's: the tip's glow keeps its size)
                // The node's frame without its scale: y and z made unit and square to each other, x their cross product (its side kept). A bone the
                // animation has shrunk to nothing along x (the whip drawn in) has no x of its own left; normalising each axis alone then gave a frame whose
                // axes nearly coincide, and the particle system's inverse of it (brawl_ptcl.c, the emitter in its manager's space) put the whip's crackle
                // 10^8 units away: the fuzzer's fx_nan, Zero Suit Samus, 2026-11-19.
                f32 ax[3][3], l[3];
                for (int c = 0; c < 3; c++) {
                    for (int r = 0; r < 3; r++) ax[c][r] = out[r][c];
                    l[c] = sqrtf(ax[c][0] * ax[c][0] + ax[c][1] * ax[c][1] + ax[c][2] * ax[c][2]);
                }
                if (l[1] > 1e-6F && l[2] > 1e-6F) {
                    f32 det = ax[0][0] * (ax[1][1] * ax[2][2] - ax[1][2] * ax[2][1]) - ax[0][1] * (ax[1][0] * ax[2][2] - ax[1][2] * ax[2][0]) +
                              ax[0][2] * (ax[1][0] * ax[2][1] - ax[1][1] * ax[2][0]);
                    f32 y[3], z[3], x[3];
                    for (int r = 0; r < 3; r++) y[r] = ax[1][r] / l[1];
                    f32 d = ax[2][0] * y[0] + ax[2][1] * y[1] + ax[2][2] * y[2];
                    for (int r = 0; r < 3; r++) z[r] = ax[2][r] - d * y[r];
                    f32 lz = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
                    if (lz > 1e-6F) {
                        for (int r = 0; r < 3; r++) z[r] /= lz;
                        x[0] = y[1] * z[2] - y[2] * z[1], x[1] = y[2] * z[0] - y[0] * z[2], x[2] = y[0] * z[1] - y[1] * z[0];
                        f32 sgn = det < 0.0F ? -1.0F : 1.0F;
                        for (int r = 0; r < 3; r++) out[r][0] = sgn * x[r], out[r][1] = y[r], out[r][2] = z[r];
                    }
                }
            }
            return true;
        }
    }
    // an article: its position, facing like a fighter's model (the models face +z, turned by lr * 90 degrees)
    memset(out, 0, 12 * sizeof(f32));
    f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    Vec3 at = e->posture.pos;
    if (e->kind == SM_KIND_ARTICLE) {   // (Samus's held Charge Shot is on her cannon, not at its own place)
        s32 hl;
        Vec3 hp;
        if (brawl_samus_held_place(b->w, e, &hp, &hl)) at = hp, lr = hl < 0 ? -1.0F : 1.0F;
    }
    out[0][2] = lr, out[1][1] = 1.0F, out[2][0] = -lr;
    out[0][3] = at.x, out[1][3] = at.y, out[2][3] = at.z;
    // PK Thunder's trail units turn about x toward the node ahead of them (Posture.setRot in execFixPos, claim brawl.pk.trail-rot): their lightning effect rides
    // the unit itself (no skeleton, bone 0), so the turn has to be in the matrix the effect gets; art_pose_ex's alone is for the unit's (unused) model
    if (e->kind == SM_KIND_ARTICLE && brawl_art_const(e)->code == BRAWL_ARTC_PKTRAIL && brawl_art_const(e)->rot_x != 0.0F) {
        f32 sx = sinf(0.017453292F * brawl_art_const(e)->rot_x), cx = cosf(0.017453292F * brawl_art_const(e)->rot_x);
        for (int r = 0; r < 3; r++) {
            f32 y = out[r][1], z = out[r][2];
            out[r][1] = cx * y + sx * z;
            out[r][2] = cx * z - sx * y;
        }
    }
    return true;
}

// The node an effect rides, where the model is drawn: a clinging Pikmin's model (and so the nodes its effects name, the bite's PtcPikminHitRed) is drawn
// on the victim's part it holds, not at the article's place 8 units off (brawl_art_draw_shift, the same shift and roll the article draw applies;
// claim brawl.pikmin.cling-draw). Its sparks stood in the air beside the victim (the playtest of 2026-12-03).
static bool bone_world(const BrawlVfx *b, s32 ent, s32 bone, f32 out[3][4])
{
    if (!bone_world_at(b, ent, bone, out)) return false;
    const Entity *e = ent == BRAWL_VFX_PUPPET ? NULL : ent_at(b->w, ent);
    Vec3 sh;
    f32 roll, slen;   // (the Chain's stretch length: not needed for the effects' shift)
    if (e && e->kind == SM_KIND_ARTICLE && brawl_art_draw_shift(b->w, e, &sh, &roll, &slen)) {
        const f32 cs = cosf(roll), sn = sinf(roll), cx = e->posture.pos.x + sh.x, cy = e->posture.pos.y + sh.y;
        for (int k = 0; k < 3; k++) {
            f32 x = out[0][k], y = out[1][k];
            out[0][k] = cs * x - sn * y, out[1][k] = sn * x + cs * y;
        }
        f32 x = out[0][3] + sh.x - cx, y = out[1][3] + sh.y - cy;
        out[0][3] = cx + cs * x - sn * y, out[1][3] = cy + sn * x + cs * y, out[2][3] += sh.z;
    }
    return true;
}

static bool inst_root(const BrawlVfx *b, const BvInst *in, f32 out[3][4])
{
    if (in->world) {
        mt_local(out, in->pos, in->rot, in->scale);
        return true;
    }
    if (in->froze) {
        memcpy(out, in->froot, sizeof in->froot);
        return true;
    }
    f32 node[3][4], loc[3][4];
    const Entity *re = in->rest_pose ? ent_at(b->w, in->ent) : NULL;
    // (an attached one takes its node again once the Entry clip has brought the body back to its place: Lucario's frames 0-2, claim brawl.fx.entry-first-frame-nodes)
    if (re && in->follow && bone_world(b, in->ent, in->bone, node) && node[1][3] > re->posture.pos.y - 200.0F && node[1][3] < re->posture.pos.y + 200.0F) re = NULL;
    if (re && re->kind == SM_KIND_FIGHTER) {
        static Mat43 pose[SM_MAX_BONES];
        Mat43 root;
        brawl_skel_root(b->w, re, &root);
        u32 n = brawl_skel_pose_at(b->w, re, -1, 0.0F, &root, pose);
        if (in->bone >= 0 && (u32)in->bone < n) mt_from_mat43(node, &pose[in->bone]);
        else mt_from_mat43(node, &root);
    } else if (!bone_world(b, in->host1 ? in->host1 - 1 : in->ent, in->bone, node)) {
        return false;
    }
    if (in->norot) {   // (the node's position and scale, no rotation)
        for (int c = 0; c < 3; c++) {
            f32 l = sqrtf(node[0][c] * node[0][c] + node[1][c] * node[1][c] + node[2][c] * node[2][c]);
            for (int r = 0; r < 3; r++) node[r][c] = r == c ? l : 0.0F;
        }
    }
    if (in->lronly) {
        // ref: soEffectModuleImpl::req (0x807A3338): without the request's node-rotation flag (the script command's last boolean, the probe's req word 6)
        // the effect stands at the node's global position turned by the fighter's lr alone (Posture.getLr): the probe's ecNew rot is (0, lr x 90, 0) +
        // the command's own for every such request (Kirby's up-taunt star), the node's rotation for every request with the flag (Ivysaur's leaf)
        const Entity *fe = ent_at(b->w, in->host1 ? in->host1 - 1 : in->ent);
        f32 lr = fe && fe->posture.facing < 0 ? -1.0F : 1.0F;
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) node[r][c] = 0.0F;
        node[0][2] = lr, node[1][1] = 1.0F, node[2][0] = -lr;
        // the offset is not turned with it: x is mirrored by the lr and the result added to the node's position (807a361c: offset.x *= getLr();
        // 807a3744: offset += getNodeGlobalPosition). Turned, an x offset went into the depth: Lucas's down smash burst (ef_lucas 3, offset 8, 2, 0)
        // stood on him where the game's is 8 in front, at his hand (probe hits_lucas_dsmash: ecNew x = his x + 8 lr). claim brawl.fx.lronly-offset
        node[0][3] += lr * in->pos[0], node[1][3] += in->pos[1], node[2][3] += in->pos[2];
    }
    f32 sc = in->scale;
    {   // (the Charge Shot's ball and rings are scaled by the shot's charge every frame: wnSamusCShotStatusUniqProcess::execFixPos)
        const Entity *ae = ent_at(b->w, in->ent);
        f32 cs;
        if (ae && ae->kind == SM_KIND_ARTICLE && brawl_samus_cshot_scale(b->w, ae, &cs)) sc = cs;
        // (the Aura Sphere's ball, ef_lucario 7, takes the ball's scale, which grows with each charge level: wnLucarioAuraBall::setEffectScale 0x80AAA4E8
        // sets the effect's scale to the posture scale brawl_art_lucario.c set_scale computes. It was drawn at 1 from the first frame of the charge, the
        // full ball's size; claim brawl.lucario.ball-scale)
        if (ae && ae->kind == SM_KIND_ARTICLE && brawl_cart(ae)->code == BRAWL_ARTC_LBALL && in->gid == ((34u << 16) | 7u) && brawl_cart(ae)->scale > 0.0F) sc *= brawl_cart(ae)->scale;
    }
    const f32 zero[3] = { 0.0F, 0.0F, 0.0F };
    mt_local(loc, in->lronly ? zero : in->pos, in->rot, sc);
    mt_mul(out, node, loc);
    if (in->nodescale) {
        // ref: soEffectModuleImpl::req (0x807A3338, a node's request): the world matrix is the node's times SRT(scale, rotation, offset) and the effect gets its
        // position and rotation from it, but only the command's scale (the probe: Wolf's up air slash, offset 15 at the model scale 1.28 -> world +19.2, ecNew
        // scl 0.8); the node's own scale is not carried onto the effect. claim brawl.fx.reqnode-scale
        // (each axis of the node by its own length: Meta Knight's up taunt squeezes YRotN to (0.21, 1.98, 0.21), and taking the x axis's length out of all
        // three stood his wind rings up nine times too tall; the probe's ecNew of that taunt has the command's scale and a 15-degree tilt; claim brawl.fx.reqnode-scale)
        f32 nn[3][4];
        memcpy(nn, node, sizeof nn);
        for (int c = 0; c < 3; c++) {
            f32 s = sqrtf(node[0][c] * node[0][c] + node[1][c] * node[1][c] + node[2][c] * node[2][c]);
            if (s > 1e-6F)
                for (int r = 0; r < 3; r++) nn[r][c] = node[r][c] / s;
        }
        // The rotation, though, is the turn of the whole product (the node's scale included) with each axis brought back to the command's scale: the
        // squeezed node flattens the command's tilt. The probe's ecNew tilts of the taunt's rings (command x 15): 16.6 at frame 24 (YRotN 1.43 / 1.26),
        // 8.4 at 28 (0.83 / 1.67), 5.0 .. 4.4 from 32 on (0.35 / 1.90 .. 0.21 / 1.98); this rule gives 16.9, 7.5, 2.8 .. 1.6 (the last few degrees not
        // found: divergence brawl.fx.reqnode-squeeze-tilt); the per-axis normalised node alone kept the command's 15 throughout (the playtest's "about ten
        // degrees steeper than the game's").
        f32 full[3][4];
        mt_mul(full, node, loc);
        mt_mul(out, nn, loc);
        // (a rigid turn, as the game's Euler angles are: the product's y axis, its x axis made square to it, z their cross product)
        f32 ax[3][3], ol[3];
        for (int c = 0; c < 3; c++) ol[c] = sqrtf(out[0][c] * out[0][c] + out[1][c] * out[1][c] + out[2][c] * out[2][c]);
        f32 ly = sqrtf(full[0][1] * full[0][1] + full[1][1] * full[1][1] + full[2][1] * full[2][1]);
        if (ly > 1e-6F) {
            for (int r = 0; r < 3; r++) ax[1][r] = full[r][1] / ly;
            const f32 d = full[0][0] * ax[1][0] + full[1][0] * ax[1][1] + full[2][0] * ax[1][2];
            for (int r = 0; r < 3; r++) ax[0][r] = full[r][0] - d * ax[1][r];
            const f32 lx = sqrtf(ax[0][0] * ax[0][0] + ax[0][1] * ax[0][1] + ax[0][2] * ax[0][2]);
            if (lx > 1e-6F) {
                for (int r = 0; r < 3; r++) ax[0][r] /= lx;
                ax[2][0] = ax[0][1] * ax[1][2] - ax[0][2] * ax[1][1];
                ax[2][1] = ax[0][2] * ax[1][0] - ax[0][0] * ax[1][2];
                ax[2][2] = ax[0][0] * ax[1][1] - ax[0][1] * ax[1][0];
                if (ax[2][0] * full[0][2] + ax[2][1] * full[1][2] + ax[2][2] * full[2][2] < 0.0F)   // (a mirrored product keeps its handedness)
                    for (int r = 0; r < 3; r++) ax[2][r] = -ax[2][r];
                for (int c = 0; c < 3; c++)
                    for (int r = 0; r < 3; r++) out[r][c] = ax[c][r] * ol[c];
            }
        }
    }
    return true;
}

// --- events ----------------------------------------------------------------------------------------------------

static bool v_want(void *self, const SimEvent *ev)
{
    (void)self;
    if (ev->game != SM_GAME_BRAWL) return false;
    // (0x111A..0x111C: the by-ground-material requests; see v_spawn)
    return ev->kind == 0x1100 || ev->kind == 0x1101 || ev->kind == 0x1102 || ev->kind == 0x110B || ev->kind == 0x1120 || (ev->kind >= 0x111A && ev->kind <= 0x111C) || ev->kind == 0x1115 ||
           ev->kind == 0x1103 || ev->kind == 0x1104 || ev->kind == 0x1105 || ev->kind == BRAWL_EV_HIT_FX || (ev->kind >= 0x2100 && ev->kind <= 0x2102) || ev->kind == 0x2105 || ev->kind == 0x2107 || ev->kind == 0x2110 || ev->kind == 0x2111 || ev->kind == 0x2112 || ev->kind == 0x2113;
}

static f32 fa(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

static BvInst *inst_new(BrawlVfx *b)
{
    for (u32 i = 0; i < BV_INST; i++)
        if (!b->inst[i].used) {
            memset(&b->inst[i], 0, sizeof b->inst[i]);
            b->inst[i].used = true;
            return &b->inst[i];
        }
    return NULL;
}

static void trace_row(BrawlVfx *b, const BvInst *in, const char *what, const char *why)
{
    if (!b->trace) return;
    BrawlVfxTraceRow r = { what, why, in->gid, in->ent, in->age, in->fx >= 0 && bp_alive(b->bp, in->fx), in->model != NULL, in->follow, in->world, in->bone,
                           { in->pos[0], in->pos[1], in->pos[2] }, { in->rot[0], in->rot[1], in->rot[2] }, in->scale, in->mframe, in->mlife, NULL, 0, 0, 0.0F };
    b->trace(b->trace_user, &r);
}

static void inst_end(BrawlVfx *b, BvInst *in, bool now, const char *why)
{
    // a killed emitter's particles live on and the slot ends two ticks after the last one (ecEffectWork::update_just): the row for that end is written
    // when they are gone, with the cause of the kill (the game's life rows count the tail; claim brawl.fx.slot-tail)
    bool tail = b->trace && !now && in->ptcl && in->fx >= 0 && bp_alive(b->bp, in->fx) && (!strcmp(why, "status") || !strcmp(why, "entity") || !strcmp(why, "replaced") || !strcmp(why, "terminate"));
    bool kept = false;
    if (tail) {
        for (u32 g = 0; g < BV_GHOSTS && tail; g++)
            if (!b->ghost[g].used) {
                b->ghost[g] = *in, b->ghost[g].pgone = 0, b->ghost[g].model = NULL, b->ghost[g].mgpu = NULL, b->ghost_why[g] = why;
                tail = false;
                kept = true;
            }
        tail = kept;   // (the ghost was kept: its end row comes later)
    }
    if (!tail) trace_row(b, in, "end", why);
    if (in->fx >= 0) bp_kill(b->bp, in->fx, now);
    for (u32 k = 0; k < in->nnfx; k++)
        if (in->nstate[k]) bp_kill(b->bp, in->nfx[k], now);
    in->nnfx = 0;
    if (in->mgpu && b->gpu.model_destroy) b->gpu.model_destroy(b->gpu.user, in->mgpu);
    in->mgpu = NULL, in->model = NULL;
    in->used = false;
}

// ref: soEffectModuleImpl::notifyEventChangeStatus -> killAll(1, 0, 1) -> ecMgr::killEffectGroup -> ecEffectWork::end(0, 1) (0x80062954): the emitters stop
// and the model's life is set to 0, so it is hidden at the next update; the slot ends two ticks after the last particle (none: at once). Pit's sword glow
// (a model, no particles) ends on the tick of the change (probe land_pit_nair: killed at 305, ecEnd 306). Claim brawl.fx.kill-model.
// Returns true when the instance is gone.
static bool kill_on_change(BrawlVfx *b, BvInst *in)
{
    // ref: ef_diddy[2] (PtcDiddyBarreljet, the Rocketbarrel's flame): the status change takes its particles with it (probe ecPt: 31 particles one tick, 0 the next,
    // ecEnd state 24 on the tick after the change); other emitters let theirs age out. claim brawl.diddy.fx.flame-kill
    if (in->gid == ((0x1Cu << 16) | 2u) || in->gid == ((29u << 16) | 5u)) {   // (and the Trainer's ball glow ef_poketrainer[5]: ecEnd on the change, life 17)
        inst_end(b, in, true, "status");
        return true;
    }
    if (in->fx >= 0) bp_kill(b->bp, in->fx, false);
    bool nodes = false;   // (the emitters on the model's nodes stop too; their particles keep the slot as the main emitter's do)
    for (u32 k = 0; k < in->nnfx; k++)
        if (in->nstate[k]) {
            if (in->nstate[k] == 1) bp_kill(b->bp, in->nfx[k], false), in->nstate[k] = 2;
            nodes |= bp_alive(b->bp, in->nfx[k]);
        }
    if ((in->ptcl && in->fx >= 0 && bp_alive(b->bp, in->fx)) || nodes) {
        if (in->mgpu && b->gpu.model_destroy) b->gpu.model_destroy(b->gpu.user, in->mgpu);
        in->mgpu = NULL, in->model = NULL;   // (the particles die out: the step ends the slot after them)
        in->end_on_change = false;
        return false;
    }
    inst_end(b, in, false, "status");
    return true;
}

static u32 event_hash(const SimEvent *ev) { return ev->tick * 2654435761u ^ (u32)(ev->entity + 1) * 40503u ^ ev->seq * 9973u ^ ev->args[BGFX_ID]; }

// Start the effect `idx` of file `file` as `tmpp` describes it (placement, entity, cause); `seed` the particles' cosmetic roll.
static void start_inst(BrawlVfx *b, BrfFile *f, s32 file, u32 idx, const BvInst *tmpp, u32 seed, u32 age)
{
    BvInst tmp = *tmpp;
    f32 root[3][4];
    bool wait = false;
    if (!inst_root(b, &tmp, root)) {
        // (an effect on an article that has no place yet starts anyway and is not drawn until it has one; any other missing parent: it never starts)
        const Entity *pe = ent_at(b->w, tmp.host1 ? tmp.host1 - 1 : tmp.ent);
        if (!pe || pe->kind != SM_KIND_ARTICLE) return;
        wait = true;   // (its particles are born at the first pose the article has, not at the stage's origin; claim brawl.art.unplaced)
        memset(root, 0, sizeof root), root[0][0] = root[1][1] = root[2][2] = 1.0F;
    }
    // Asking again for an attached effect (11 01: same owner, graphic and node) ends the one still running: the turned Falcon Punch's eagle and
    // flash, re-requested by SpecialNTurn, end with state 24 as the new ones are born (probe ecEnd; claim brawl.fx.attach-replace). Only a model
    // effect: Bowser's Fire Breath mouth flame (emitter only) is re-requested every 20 ticks and each one runs its 23 out (probe sp_bowser_breath_long);
    // an emitter-only one whose emitter never ends by itself is replaced too (Pit's WingFlare, re-requested every 16 ticks in the flight, probe sp_pit_wings_end)
    if (tmp.follow && tmp.ent >= 0 && file != 0)   // (a fighter's own graphics; the body script's repeated DamageFire spawns overlap)
        for (u32 i = 0; i < BV_INST; i++) {
            BvInst *o = &b->inst[i];
            // (a model that is about to finish by itself is not cut: Sonic's spin ball ef_sonic[1] is asked for every 9 ticks and lives 12, probe sp_sonic_homing;
            // a guess at the rule, the Falcon Punch eagle that is replaced runs far longer: divergence brawl.sonic.fx-overlap)
            bool cut = o->model && (o->mnoanim || o->mframe + 3 < o->mlife);
            if (o->used && o->follow && (cut || (!o->model && o->ptcl && bp_endless(b->bp, o->fx))) && o->ent == tmp.ent && o->gid == tmp.gid && o->bone == tmp.bone && o->age > 0) inst_end(b, o, false, "replaced");
        }
    BpFx h = -1;
    if (f->efls[idx].emitter >= 0 && !wait) h = bp_spawn(b->bp, f, f->efls[idx].emitter, root, seed | 1u, age);
    else wait = wait && f->efls[idx].emitter >= 0;
    // the model effect's RE3D emitters on its root node (ef_robot 10, the Robo Burner flame's smoke: PtcRobotJumpJet + PtcRobotBoboburner; probe ecNew nptcl 2)
    for (u32 k = 0; k < f->efls[idx].nre3d && !wait; k++) {
        if (h < 0) h = bp_spawn(b->bp, f, f->efls[idx].re3d_em[k], root, seed | 1u, age);
        else bp_add_emitter(b->bp, h, f, f->efls[idx].re3d_em[k]);
    }
    // ref: the EFLS entry's first short is the effect model's ARC index (-1: none); the second is a running count that skips
    // an unused model and holds 0 for a modelless entry (reading it drew effect model 0, the hit spark's star, for every
    // entry without a model: jump, dash and run smoke, smash flashes...). claim brawl.fx.efls-model
    s32 mi = f->efls[idx].brres_a;
    BvModel *bm = mi >= 0 && b->gpu.model_create ? model_get(b, (s32)file, mi) : NULL;
    if (h < 0 && !bm && !wait) {
        if (f->efls[idx].emitter >= 0 || mi >= 0) b->st.unknown++;
        return;
    }
    BvInst *in = inst_new(b);
    if (!in) {
        if (h >= 0) bp_kill(b->bp, h, true);
        return;
    }
    *in = tmp;
    // ref: soEffectModuleImpl::req (0x807A3338) for a script's 11 00 / 11 1A..1C: ecNew parent 0, the effect is placed at the node's matrix once and left in the
    // world (the probe: Mario's Super Jump Punch dust ef_common 13 and 16, parent 0). Its emitter already works that way (the root is set only for a follow);
    // a model effect drawn from inst_root followed the bone. claim brawl.fx.reqnode-placed-once
    if (in->place_once && !wait) memcpy(in->froot, root, sizeof root), in->froze = true;
    // Effects whose emitters never end by themselves here (a looping emitter, or particles that outlast the slot) but whose slot the game ends after
    // a measured number of ticks (probe `ecEnd`; claim brawl.fx.fixed-life, divergence brawl.fx.fixed-life): ef_mario PumpMax (11) 21, PumpHit (8) 18.
    if (!in->life_cap && file == 1 && (idx == 11 || idx == 8)) in->life_cap = idx == 11 ? 21 : 18;
    // ef_zelda 19 (PtcZeldaChangeFlashA) as the Transform's stand-in item asks for it: the game's slot lasts 63 ticks (probe sp_*_transform ecEnd; the item's life, for Sheik's 50-tick blank too)
    if (!in->life_cap && file == 14 && idx == 19) in->life_cap = 63;
    in->used = true;
    in->fx = h;
    // The game's slot flag bit 0 (ecNew `flags`, probe) is set for the 11 02 requests (ShieldSmoke, Piyopiyo) whatever the script's boolean says, and
    // not for 11 00 / 11 01 ones (SmashFlash 7 ticks, ShieldDamage 30 and the Piyopiyo-less rest ran their own life out though the status changed after
    // 1 / 16): so an emitter-only effect ends with the status only as a 11 02 (or a code attach); a model effect keeps the script's boolean.
    // claim brawl.fx.end-with-action
    // ... except a follow (11 01) whose emitter never ends by itself (CF_MAX_LIFE): Fox's / Falco's / Wolf's Reflector flash, Ike's Iaigiri glow end with the status
    // (probe wolf_reflected_by_fox, proj_*_reflect; a finite emitter such as ShieldDamage or Falcon Kick's flame outlives it). claim brawl.fx.end-with-action
    if (in->end_on_change && !in->ends_action && !(bm && in->follow)) in->end_on_change = false;   // (a node request without follow is parentless: the status change does not reach it; ecNew flags 0x4000, probe hits_bowser_jab AttackSmoke)
    // ef_yoshi 7 (the Egg Lay's mouth sparkle, 11 01 with the boolean set) has the slot flag clear: it lived through two status changes (274 -> 279 -> 280) and
    // ran its own life out (probe sp_yoshi_egglay_mash, ecEnd state 16; claim brawl.yoshi.tamagoumi-life)
    if (file == 5 && idx == 7) in->end_on_change = false;
    // ref: ef_common 20 (Shield) has five AnmClr variants, _1.._4 the ports' colours (red, blue, yellow, green) and _5 neutral; Fox at port 1
    // shows the second (the game's frames: lavender-blue). Teams (the team colour) are not modelled. claim brawl.fx.shield-colour
    if (file == 0 && idx == 20) {
        const Entity *pe = ent_at(b->w, in->ent);
        in->clr_var = (u8)(pe && pe->kind == SM_KIND_FIGHTER && pe->fighter.port >= 0 && pe->fighter.port < 4 ? pe->fighter.port : 4);
    }
    in->ptcl = h >= 0 || wait;
    if (wait) in->wait = true, in->wf = f, in->wem = f->efls[idx].emitter, in->wseed = seed | 1u, in->wage = age;
    if (bm && bm->md.ndraws) {
        in->model = bm;
        in->mgpu = b->gpu.model_create(b->gpu.user, &bm->rm);
        in->mframe = age;
        in->mlife = bm->frames ? bm->frames : 60;
        in->mnoanim = bm->frames == 0 || bm->loops || (file == 0 && idx == 98) || (file == 3 && idx == 4) || (file == 0x2A && idx == 3) || (file == 0x21 && idx == 4) || (file == 36 && ((idx >= 12 && idx <= 14) || idx == 19)) || (file == 0x17 && idx == 1);   // (Meta Knight's rapid jab swing ef_metaknight[1], model 0: 22 frames, no loop flag, but the game keeps it until Attack100 ends, probe misc_mk_jab_hold ecEnd at the status change, life 97; claim brawl.metaknight.jab-trail)   // (R.O.B.'s head lamp glow ef_robot 12..14: a looping model (and 19, the Arm Rotor's glow, which the game keeps until the status ends: probe sp_rob_arm ecEnd 306 for a status that ends at 305) the code kills when the charge kind changes, probe sp_rob_beam ecEnd; claim brawl.rob.lamp-fx)   // (ef_common 98, the revival platform: 120 frames of animation but the game's slot has life -1 and loops until the status ends; claim brawl.rebirth.platform-fx)   // (Link's boomerang model ef_link[4]: 60 frames, the game keeps it until the boomerang is gone, probe sp_link_boomerang ecEnd 352; claim brawl.link.boomerang-fx)
        if ((file == 3 && idx == 4) || (file == 0x2A && idx == 3)) in->end_on_change = true;   // (Toon Link's boomerang model is ef_toonlink[3])
   // (its script's boolean is false; it goes with the article, which has no status here)
        if (!in->mgpu) in->model = NULL;
    }
    // the emitters on the model's other nodes (RE3D rows): the node's index in this model; made by node_fx_step on the row's start frame
    in->nnfx = 0;
    for (u32 k = 0; in->model && k < f->efls[idx].nnode; k++)
        for (u32 j = 0; j < in->model->md.nbones; j++)
            if (!strcmp(in->model->md.bone[j].name, f->efls[idx].node[k])) {
                in->nbone[in->nnfx] = (s16)j, in->nem[in->nnfx] = f->efls[idx].node_em[k], in->nfx[in->nnfx] = -1, in->nstate[in->nnfx] = 0;
                in->nstart[in->nnfx] = f->efls[idx].node_start[k];
                in->nnfx++;
                break;
            }
    in->nfile = f;
    b->st.started++;
    trace_row(b, in, "new", "");
}

// The victim-side effects of a hit (brawl_hitfx.h): the spark at the hit point, the body effect script, the shake and the camera quake.
static BvInst hit_inst(const FxInst *fi, u32 id)
{
    BvInst t;
    memset(&t, 0, sizeof t);
    t.fx = -1;
    t.ent = fi->ev.entity;
    t.gid = id;
    t.cause = (u32)fi->user;
    t.bone = -1;
    t.status = -1;
    t.scale = 1.0F;
    return t;
}

// One spawn of the victim's body script. The electric effect (ef_common 19) is placed as the game does (soEffectModuleImpl::getNode, node -2): at
// the next of the fighter's body points (a bone and an offset, in turn), once, in the world, with a random turn; it neither follows nor
// repeats. Measured with the probe's slot scan (claims brawl.fx.body-points, brawl.fx.hit-body-script). The flame (18) keeps following the root.
static void body_fire(BrawlVfx *b, BvBody *bd)
{
    BrfFile *f = file_get(b, 0);
    if (!f || bd->id >= f->nefls) return;
    BvInst t;
    memset(&t, 0, sizeof t);
    t.fx = -1, t.ent = bd->ent, t.gid = bd->id, t.cause = bd->cause, t.bone = -1, t.status = -1, t.scale = 1.0F, t.follow = true, t.no_pause = true;
    u32 h = bd->seed + bd->count * 7919u;
    const Entity *e = ent_at(b->w, bd->ent);
    if (bd->id == 19 && e && e->kind == SM_KIND_FIGHTER) {
        const BrawlChar *c = brawl_char(b->w, e);
        f32 m[3][4];
        if (c && c->nbody) {
            u32 k = bd->cycle++ % c->nbody;
            if (bone_world(b, bd->ent, c->body[k].bone, m)) {
                const Vec3 o = c->body[k].off;
                t.pos[0] = m[0][0] * o.x + m[0][1] * o.y + m[0][2] * o.z + m[0][3];
                t.pos[1] = m[1][0] * o.x + m[1][1] * o.y + m[1][2] * o.z + m[1][3];
                t.pos[2] = m[2][0] * o.x + m[2][1] * o.y + m[2][2] * o.z + m[2][3];
                for (int i = 0; i < 3; i++) {
                    h = h * 1664525u + 1013904223u;
                    t.rot[i] = ((f32)(h >> 8) / 16777216.0F - 0.5F) * 180.0F;   // (the game's turn is random: about +-90 degrees measured)
                }
                t.world = true, t.follow = false;
            }
        }
    }
    start_inst(b, f, 0, bd->id, &t, h, 0);
}

static void hit_fx_spawn(BrawlVfx *b, FxInst *fi, const World *w)
{
    const SimEvent *ev = &fi->ev;
    const u32 *a = ev->args;
    if (ev->nargs < BHF_NARGS || !ent_at(w, ev->entity)) return;
    BrawlHitPlan pl;
    brawl_hitfx_plan(a, event_hash(ev), &pl);
    static int dbg = -1;   // SM_HITFX_LOG=1: one line per hit (to find the tick to screenshot)
    if (dbg < 0) dbg = SM_ENV_ONCE("SM_HITFX_LOG") != NULL;
    if (dbg)
        fprintf(stderr, "hitfx: tick %u victim %d element %u spawns %u body %u shake %u quake %u\n", ev->tick, ev->entity, a[BHF_ELEM], pl.nspawn,
                pl.body_count, pl.shake, pl.quake);
    for (u32 i = 0; i < pl.nspawn; i++) {
        s32 file = (s32)(pl.spawn[i].id >> 16);
        u32 idx = pl.spawn[i].id & 0xFFFF;
        BrfFile *f = file_get(b, file);
        if (!f || idx >= f->nefls || (f->efls[idx].emitter < 0 && f->efls[idx].brres_a < 0)) {
            b->st.unknown++;
            continue;
        }
        BvInst t = hit_inst(fi, pl.spawn[i].id);
        t.world = true;
        for (int k = 0; k < 3; k++) {
            t.pos[k] = fa(a[BHF_POS + k]);
            t.rot[k] = pl.spawn[i].rot[k] * 57.29577951F;
        }
        t.scale = pl.spawn[i].scale;
        t.life_cap = pl.spawn[i].life;
        start_inst(b, f, file, idx, &t, event_hash(ev) + i * 977u, 0);
    }
    if (pl.body_id) {   // (a new hit restarts the victim's script)
        BvBody *bd = NULL;
        for (u32 i = 0; i < BV_BODIES && !bd; i++)
            if (b->body[i].used && b->body[i].ent == ev->entity) bd = &b->body[i];
        for (u32 i = 0; i < BV_BODIES && !bd; i++)
            if (!b->body[i].used) bd = &b->body[i];
        if (bd) {
            *bd = (BvBody){ true, ev->entity, pl.body_id, pl.body_period, pl.body_count, pl.body_period + 1, (u32)fi->user, event_hash(ev) };
            body_fire(b, bd);
            bd->count--;
            if (!bd->count) bd->used = false;
        }
    }
    else if (!(a[BHF_FLAGS] & (BHF_F_NOREACT | BHF_F_WEAPON))) {   // (script 2 of setupDamageStatusNormal has no body effect and replaces the running one)
        for (u32 i = 0; i < BV_BODIES; i++)
            if (b->body[i].used && b->body[i].ent == ev->entity) b->body[i].used = false;
    }
    if (pl.shake) {
        BvShake *sk = NULL;
        for (u32 i = 0; i < BV_SHAKES && !sk; i++)
            if (b->shake[i].used && b->shake[i].ent == ev->entity) sk = &b->shake[i];
        for (u32 i = 0; i < BV_SHAKES && !sk; i++)
            if (!b->shake[i].used) sk = &b->shake[i];
        if (sk) *sk = (BvShake){ true, ev->entity, pl.shake + 1, pl.shake + 1, (u32)fi->user, (a[BHF_FLAGS] & BHF_F_VICTIM_AIR) ? 0u : 1u };
    }
    if (pl.quake) {   // ref: ftDamageEffectorImpl::reqQuake: type 1 / 2 (the plan's 1 / 2) -> cmQuake kind 4 / 5
        brawl_quake_req(&b->qk, pl.quake >= 2 ? 5u : 4u);
        b->quake_cause = (u32)fi->user;
    }
}

// ref: the effect module's common-effect scripts (soEffectModuleImpl::reqCommon(index), the table at [module+0x6c]; read with the probe, claim
// brawl.fx.flash-overlay): 0 the intangible flash, 1 the invincible flash, 24 the helpless fall (Fall_Special's initStatus), 26 F.L.U.D.D.'s pump max.
// Every one of these scripts ends in a goto to its own start: they run until the game's code removes them (removeCommon: Fall's exitStatus for 24,
// notifyEventChangeCollisionHit when the body state changes back for 0 / 1, the status change as a stand-in here). A "terminate" (21 00) inside the
// script is the colour off, the script goes on. Op 4 is that goto, to step index st->f.
// The helpless strobe (24) was measured in the game on Fox, Mario and Donkey Kong (frames, 2 on / 2 off): the first dark frame is the 8th after the
// request (tick R + 7, R + 8, then every 4); the roll's script 0 looks the same (claim brawl.fx.common-start-delay), hence the leading wait.
#define BV_COMMON_DELAY 8
// The intangible flash (0) shows two ticks sooner than the strobe: white from R+5 to R+8 in the game frames of the dodges (Meta Knight's roll_metaknight_mix
// 364 -> 369..372, Luigi's roll_luigi_mix 293 -> 298..301; ours drew it from R+7, cut a tick later by the end of the intangibility). claim brawl.fx.common-start-delay
#define BV_COMMON_DELAY0 6
static const BvFlStep kFlash0[] = { { 0, 0, { 0, 0, 0, 0 } }, { 2, BV_COMMON_DELAY0, { 0 } },
                                    { 0, 0, { 255, 255, 255, 90 } }, { 1, 4, { 255, 255, 255, 40 } }, { 2, 4, { 0 } }, { 0, 0, { 0, 0, 0, 0 } }, { 2, 2, { 0 } }, { 4, 2, { 0 } } };
static const BvFlStep kFlash1[] = { { 0, 0, { 255, 255, 255, 80 } }, { 2, 1, { 0 } }, { 1, 6, { 255, 200, 160, 20 } }, { 2, 6, { 0 } }, { 2, 1, { 0 } },
                                    { 1, 3, { 255, 255, 255, 120 } }, { 2, 3, { 0 } }, { 4, 0, { 0 } } };
static const BvFlStep kFlash24[] = { { 0, 0, { 0, 0, 0, 0 } }, { 2, BV_COMMON_DELAY, { 0 } },
                                     { 0, 0, { 0, 0, 0, 90 } }, { 2, 2, { 0 } }, { 0, 0, { 0, 0, 0, 0 } }, { 2, 2, { 0 } }, { 4, 2, { 0 } } };
static const BvFlStep kFlash26[] = { { 0, 0, { 255, 255, 255, 48 } }, { 2, 1, { 0 } }, { 1, 4, { 255, 255, 255, 0 } }, { 2, 4, { 0 } }, { 0, 0, { 0, 0, 0, 0 } },
                                     { 2, 1, { 0 } }, { 4, 0, { 0 } } };
// 33: the revival platform's pulse (read from the game's script table: flash white 200, wait 2, to alpha 10 over 36, wait 36, to alpha 100 over 18, wait 18, loop)
static const BvFlStep kFlash33[] = { { 0, 0, { 255, 255, 255, 200 } }, { 2, 2, { 0 } }, { 1, 36, { 255, 255, 255, 10 } }, { 2, 36, { 0 } },
                                     { 1, 18, { 255, 255, 255, 100 } }, { 2, 18, { 0 } }, { 4, 0, { 0 } } };

// 25 (every smash attack's Hold, ftStatusUniqProcessSmashAttack::initStatus; decoded from the probe's modData on hits_mario_fsmash-style holds, claim
// brawl.fx.smash-hold-flash): flash (255,240,160,150), wait 1, to (160,128,64,80) over 3, wait 3, to (80,32,0,0) over 3, wait 3, to (255,240,160,140)
// over 4, wait 3, loop (period 10): a yellow pulse on the body, the first flash 13 ticks after the request (game frames, hits_mario fsmash hold).
static const BvFlStep kFlash25[] = { { 0, 0, { 0, 0, 0, 0 } }, { 2, 13, { 0 } },
                                     { 0, 0, { 255, 240, 160, 150 } }, { 2, 1, { 0 } }, { 1, 3, { 160, 128, 64, 80 } }, { 2, 3, { 0 } },
                                     { 1, 3, { 80, 32, 0, 0 } }, { 2, 3, { 0 } }, { 1, 4, { 255, 240, 160, 140 } }, { 2, 3, { 0 } }, { 4, 2, { 0 } } };

// 30 (Damage's initStatus for the sleep, ftStatusUniqProcessDamage; decoded from sp_purin_sing, claim brawl.fx.sleep-flash): flash (128,80,100,50), wait 2,
// to (240,60,140,100) over 12, wait 12, to (240,30,140,40) over 12, wait 12, colour off, wait 6, loop (period 32): a pink-purple pulse on the sleeper; the first flash is 35 ticks after the request (game frames: the sleeper's colour rises
// from the 35th tick on, peaks 14 later).
static const BvFlStep kFlash30[] = { { 0, 0, { 0, 0, 0, 0 } }, { 2, 35, { 0 } },
                                     { 0, 0, { 128, 80, 100, 50 } }, { 2, 2, { 0 } }, { 1, 12, { 240, 60, 140, 100 } }, { 2, 12, { 0 } },
                                     { 1, 12, { 240, 30, 140, 40 } }, { 2, 12, { 0 } }, { 0, 0, { 0, 0, 0, 0 } }, { 2, 6, { 0 } }, { 4, 2, { 0 } } };

// reqCommon script 29 (Damage's initStatus for FuraFura, the shield-break dizzy; decoded from the probe's modData, claim brawl.fx.furafura-flash): a dark
// red overlay pulsing 100 -> 10 -> 100 (alpha) over 12 + 6 frames, forever (waits 2, 12, 6 frames).
static const BvFlStep kFlash29[] = { { 0, 0, { 128, 0, 0, 100 } }, { 2, 2, { 0 } }, { 1, 12, { 128, 0, 0, 10 } }, { 2, 12, { 0 } },
                                     { 1, 6, { 128, 0, 0, 100 } }, { 2, 6, { 0 } }, { 4, 0, { 0 } } };

// 35 (Yoshi's Egg Roll loop, decoded from the probe's modData, claim brawl.yoshi.roll-blink): flash (255,240,128,180), wait 1, flash (255,255,255,160),
// wait 1, terminate (colour off), wait 2, loop.
static const BvFlStep kFlash35[] = { { 0, 0, { 255, 240, 128, 180 } }, { 2, 1, { 0 } }, { 0, 0, { 255, 255, 255, 160 } }, { 2, 1, { 0 } },
                                     { 0, 0, { 0, 0, 0, 0 } }, { 2, 2, { 0 } }, { 4, 0, { 0 } } };

// 39 (Wario Waft's full charge, ftWarioCommon::processUpdate when LA-Bit 63 goes up, removed by SpecialLw's exitStatus; decoded from the probe's modData on
// sp_wario_waft_charge3, claim brawl.wario.waft-flash): flash (96,0,0,0), wait 1, to an orange (160,96,0,96) over 8, wait 8, back to (96,0,0,0) over 8, wait 7, loop.
static const BvFlStep kFlash39[] = { { 0, 0, { 96, 0, 0, 0 } }, { 2, 1, { 0 } }, { 1, 8, { 160, 96, 0, 96 } }, { 2, 8, { 0 } },
                                     { 1, 8, { 96, 0, 0, 0 } }, { 2, 7, { 0 } }, { 4, 0, { 0 } } };
// 31 (the heal: Fighter::notifyUseItem / healImm; decoded from the probe's modData on sp_gnw_judge_apple, claim brawl.item.food-eat): flash (255,255,64,150), wait 2,
// flash (255,255,64,20), wait 2, terminate: a yellow blink of four frames, once.
static const BvFlStep kFlash31[] = { { 0, 0, { 255, 255, 64, 150 } }, { 2, 2, { 0 } }, { 0, 0, { 255, 255, 64, 20 } }, { 2, 2, { 0 } }, { 3, 0, { 0 } } };

// The common scripts' priorities (the table's entry +4, halfword; ref: soEffectModuleImpl::reqCommon 0x807A4D94): a request whose priority is at least the running
// script's replaces it, a weaker one is dropped; a kept script (the entry's +7: 26, 37..40) that is replaced, or that is asked for under a stronger one, waits and
// starts again when the stronger one ends (soEffectModuleImpl::update pops it: the probe's sp_gnw_oil_shoot re-requests 26 at 422 when script 0 ends). Read from the
// probe's modData (sp_gnw_judge_apple); claim brawl.fx.common-priority.
static const u8 kCommonPrio[48] = { 30, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 12, 100, 100, 150,
                                    100, 100, 10, 60, 60, 60, 60, 15, 11, 100, 100, 100, 60, 100, 100, 10, 10, 0, 0, 0, 0, 0, 0, 0 };
static s32 common_prio(s32 idx) { return idx >= 0 && idx < 48 ? kCommonPrio[idx] : 100; }

// Zelda's entrance (observed, not read: the game's frames of hits_zelda_bair): her body is white from the first drawn frame to about the 11th and
// has its colours back by the 17th (the legs first), while ef_zelda 18 plays around her. Drawn as a flash: white at once, wait 10, to alpha 0 over 7, off. The game's
// code behind it (a colour blend of ft_zelda's entry, or its Fake model) is not read. Claim brawl.zelda.entry-white.
static const BvFlStep kFlashZeldaEntry[] = { { 0, 0, { 255, 255, 255, 255 } }, { 2, 10, { 0 } }, { 1, 7, { 255, 255, 255, 0 } }, { 2, 7, { 0 } },
                                             { 3, 0, { 0 } } };

static BvFlash *flash_of(BrawlVfx *b, s32 ent, bool make)
{
    BvFlash *fr = NULL;
    for (u32 i = 0; i < BV_FLASHES; i++) {
        if (b->flash[i].used && b->flash[i].ent == ent) return &b->flash[i];
        if (!b->flash[i].used && !fr) fr = &b->flash[i];
    }
    if (!make || !fr) return NULL;
    memset(fr, 0, sizeof *fr);
    fr->used = true, fr->ent = ent, fr->index = -1, fr->pend = -1;
    return fr;
}

static void flash_end(BvFlash *f);
static void flash_op(BvFlash *f, u32 op, s32 frames, const f32 c[4])
{
    if (op == 0) {   // Flash Overlay Effect: the colour at once
        for (int i = 0; i < 4; i++) f->col[i] = f->to[i] = c[i];
        f->dur = 0;
    } else if (op == 1) {   // Change Flash Overlay Color: to the colour over `frames`
        for (int i = 0; i < 4; i++) f->from[i] = f->col[i], f->to[i] = c[i];
        f->dur = frames > 0 ? frames : 0, f->t = 0;
        if (!f->dur) memcpy(f->col, f->to, sizeof f->col);
    } else {   // Terminate Flash Effect
        flash_end(f);
    }
}

static void flash_run(BvFlash *f)   // a common script: the steps up to the next wait
{
    while (f->used && f->steps && f->pc < f->nsteps && f->wait <= 0) {
        const BvFlStep *st = &f->steps[f->pc++];
        f32 c[4] = { st->c[0], st->c[1], st->c[2], st->c[3] };
        if (st->op == 4) f->pc = st->f;   // loop (the script's goto to step f; every pass waits)
        else if (st->op == 2) f->wait = st->f;
        else flash_op(f, st->op, st->f, c);
    }
}

// Common script `idx` from its start (false: not one of ours)
static bool flash_start(BvFlash *f, s32 idx, bool keep)
{
    #define BV_SCRIPT(S) f->steps = S, f->nsteps = (s32)(sizeof S / sizeof S[0])
    f->steps = NULL;
    f->index = idx;
    if (idx == 0) BV_SCRIPT(kFlash0);
    else if (idx == 1) BV_SCRIPT(kFlash1);
    else if (idx == 24) BV_SCRIPT(kFlash24);
    else if (idx == 25) BV_SCRIPT(kFlash25);
    else if (idx == 26) BV_SCRIPT(kFlash26);
    else if (idx == 30) BV_SCRIPT(kFlash30);
    else if (idx == 31) BV_SCRIPT(kFlash31);
    else if (idx == 33) BV_SCRIPT(kFlash33);
    else if (idx == 29) BV_SCRIPT(kFlash29);
    else if (idx == 35) BV_SCRIPT(kFlash35);
    else if (idx == 39) BV_SCRIPT(kFlash39);
#undef BV_SCRIPT
    f->keep = keep;
    f->pc = f->wait = 0;
    f->dur = 0;
    memset(f->col, 0, sizeof f->col);
    return f->steps != NULL;
}

// The running script (or overlay) is over: a kept script waiting under it starts again, else the flash is gone
static void flash_end(BvFlash *f)
{
    if (f->pend >= 0) {
        s32 p = f->pend;
        f->pend = -1;
        if (flash_start(f, p, true)) {
            flash_run(f);
            return;
        }
    }
    f->used = false;
}

static void flash_spawn(BrawlVfx *b, const FxInst *fi, const World *w)
{
    const SimEvent *ev = &fi->ev;
    const Entity *e = ent_at(w, ev->entity);
    if (!e) return;
    if (ev->kind == 0x2100) {
        BvFlash *f = flash_of(b, ev->entity, false);
        if (f) f->used = false;
        return;
    }
    if (ev->kind == 0x2112) {   // removeCommon(index): the script ends if it is the one running (and a kept one of that index waiting under another goes too)
        BvFlash *f = flash_of(b, ev->entity, false);
        if (f && f->pend == (s32)ev->args[1]) f->pend = -1;
        if (f && f->steps && f->index == (s32)ev->args[1]) flash_end(f);
        return;
    }
    BvFlash *f = flash_of(b, ev->entity, true);
    if (!f) return;
    if (ev->kind == 0x2110) {   // a common script by index (kCommonPrio: the stronger one runs, a kept one waits)
        s32 idx = (s32)ev->args[1];
        bool keep = ev->nargs >= 3 && (ev->args[2] & 1);
        if (f->steps && f->index >= 0) {
            if (common_prio(f->index) > common_prio(idx)) {   // (weaker than the running script: dropped, or kept to wait)
                if (keep) f->pend = idx;
                return;
            }
            if (f->keep && f->index != idx) f->pend = f->index;
        }
        f->cause = (u32)fi->user;
        f->status = e->kind == SM_KIND_FIGHTER ? brawl_cext(e)->status : -1;
        if (!flash_start(f, idx, keep)) flash_end(f);
        else flash_run(f);
        return;
    }
    f->cause = (u32)fi->user;
    f->status = e->kind == SM_KIND_FIGHTER ? brawl_cext(e)->status : -1;
    if (ev->kind == 0x2105 && ev->nargs >= 5) {   // Flash Light Effect: the light's colour at once and its source
        for (int c = 0; c < 4; c++) f->lcol[c] = f->lto[c] = (f32)(s32)ev->args[1 + c];
        f->lsrc[0] = ev->nargs >= 6 ? (f32)(s32)ev->args[5] : 0.0F, f->lsrc[1] = ev->nargs >= 7 ? (f32)(s32)ev->args[6] : 0.0F;
        f->ldur = 0, f->light = true;
        return;
    }
    if (ev->kind == 0x2107 && ev->nargs >= 6) {   // Change Flash Light Color: to the colour over `frames`
        for (int c = 0; c < 4; c++) f->lfrom[c] = f->lcol[c], f->lto[c] = (f32)(s32)ev->args[2 + c];
        f->ldur = (s32)ev->args[1] > 0 ? (s32)ev->args[1] : 0, f->lt = 0, f->light = true;
        if (!f->ldur) memcpy(f->lcol, f->lto, sizeof f->lcol);
        return;
    }
    f->steps = NULL;
    if (ev->kind == 0x2101 && ev->nargs >= 5) {
        f32 c[4] = { (f32)(s32)ev->args[1], (f32)(s32)ev->args[2], (f32)(s32)ev->args[3], (f32)(s32)ev->args[4] };
        flash_op(f, 0, 0, c);
    } else if (ev->kind == 0x2102 && ev->nargs >= 6) {
        f32 c[4] = { (f32)(s32)ev->args[2], (f32)(s32)ev->args[3], (f32)(s32)ev->args[4], (f32)(s32)ev->args[5] };
        flash_op(f, 1, (s32)ev->args[1], c);
    }
}

static void flash_step(BrawlVfx *b, const World *w)
{
    for (u32 i = 0; i < BV_FLASHES; i++) {
        BvFlash *f = &b->flash[i];
        if (!f->used) continue;
        const Entity *e = ent_at(w, f->ent);
        if (!e || !entity_live(e)) {
            f->used = false;
            continue;
        }
        if (e->kind == SM_KIND_FIGHTER && brawl_cext(e)->status != f->status) {   // (it ends with the action: assumed; a kept common script runs on)
            f->status = brawl_cext(e)->status;
            if (!(f->steps && f->keep)) {
                flash_end(f);
                if (!f->used) continue;
            }
        }
        if (f->dur > 0) {
            f->t++;
            f32 k = f->t >= f->dur ? 1.0F : (f32)f->t / (f32)f->dur;
            for (int c = 0; c < 4; c++) f->col[c] = f->from[c] + (f->to[c] - f->from[c]) * k;
            if (f->t >= f->dur) f->dur = 0;
        }
        if (f->ldur > 0) {
            f->lt++;
            f32 k = f->lt >= f->ldur ? 1.0F : (f32)f->lt / (f32)f->ldur;
            for (int c = 0; c < 4; c++) f->lcol[c] = f->lfrom[c] + (f->lto[c] - f->lfrom[c]) * k;
            if (f->lt >= f->ldur) f->ldur = 0;
        }
        if (f->steps) {
            f->wait--;
            flash_run(f);
        }
    }
}

// --- weapon trails (PSA 11 03 / 11 04 Sword Glow, 11 05 Terminate Sword Glow) -------------------------------------------------------
// ref: soEffectModuleImpl::reqAfterImage 0x807A491C -> ecMgr::traceStart 0x80061160 -> ecTrace (ctor 0x80065BFC, init, update_just 0x80065F00,
// renderXlu 0x800662D4, end 0x800695E4), ecTraceMgr::setAttachEffect. Each game frame the trail takes one sample (both edge points: a bone's world
// matrix times an offset) into a ring of count + 1 slots, `filled` capped at count; an ended trail fades by 1/frames per tick and is removed at 0.
// claims brawl.trail.ring, brawl.trail.fade

// The trail textures, by the type the script names: {type, effect file, texture name, drawn with alpha blending (the "MOD" textures) else additively}.
// ref: ecMgr::traceStart's file-id table (0x80407194) and name table (0x804073AC) and its MOD switch. claim brawl.trail.textures
static const struct { u16 type, file; const char *name; bool mod; } kTrTex[] = {
    { 1, 3, "TexLinkSwordTrace", false },        { 2, 3, "TexLinkArrowTrace", false },        { 3, 24, "TexPitSwordTrace", false },
    { 4, 35, "TexIkeSwordTrace", false },        { 5, 33, "TexDededeHammerTrace", false },    { 6, 0, "TexCommonHammerTrace", false },
    { 7, 0, "TexCommonSwoadTrace", false },      { 8, 0, "TexCommonBeamswoadTrace", false },  { 9, 18, "TexMarthSwoadTrace", false },
    { 10, 24, "TexPitArrowTrace", true },        { 11, 34, "TexLucarioShinsokuTrace", true }, { 25, 18, "TexMarthCombiHi", false },
    { 26, 18, "TexMarthCombiMid", false },       { 27, 18, "TexMarthCombiLow", false },       { 28, 18, "TexMarthShieldBreaker", false },
    { 124, 42, "TexToonlinkSwordTrace", false }, { 125, 42, "TexToonlinkArrowTrace", false },
    { 12, 36, "TexRobotBeamSTrace", false },      { 13, 36, "TexRobotBeamLTrace", false },   // (R.O.B.'s Robo Beam and Super Beam: ef_robot's textures, the tables' entries 12 / 13; claim brawl.rob.beam-trail)
};

static u32 trail_tex(BrawlVfx *b, u32 type)
{
    if (!b->gpu.tex_create) return 0;
    BvTrTex *slot = NULL;
    for (u32 i = 0; i < BV_TRTEX; i++) {
        if (b->trtex[i].tried && b->trtex[i].type == type) return b->trtex[i].gpu;
        if (!slot && !b->trtex[i].tried) slot = &b->trtex[i];
    }
    if (!slot) return 0;
    slot->tried = true, slot->type = type;
    for (u32 k = 0; k < sizeof kTrTex / sizeof kTrTex[0]; k++) {
        if (kTrTex[k].type != type) continue;
        if (!file_get(b, kTrTex[k].file) && kTrTex[k].file) return 0;
        BvArc *a = &b->arc[kTrTex[k].file];
        if (!a->have) return 0;
        BrawlTexLib *tl = calloc(1, sizeof *tl);
        BrawlBres res[4];
        u8 *own[4] = { 0 };
        u32 nres = 0;
        for (u32 i = 0; i < a->arc.nchildren && nres < 4; i++) {
            if (a->arc.child[i].type != 3) continue;
            u32 sz;
            const u8 *bb = brawl_arc_child_bytes(&a->arc, i, &sz, &own[nres]);
            if (bb && brawl_bres_open(&res[nres], bb, sz)) brawl_texlib_add(tl, &res[nres++]);
            else free(own[nres]), own[nres] = NULL;
        }
        RmImage img;
        if (brawl_texlib_image(tl, kTrTex[k].name, NULL, &img)) {
            slot->gpu = b->gpu.tex_create(b->gpu.user, img.rgba, img.w, img.h, false);
            rm_image_free(&img);
        }
        for (u32 i = 0; i < nres; i++) free(own[i]);
        free(tl);
        break;
    }
    return slot->gpu;
}

static bool trail_mod(u32 type)
{
    for (u32 k = 0; k < sizeof kTrTex / sizeof kTrTex[0]; k++)
        if (kTrTex[k].type == type) return kTrTex[k].mod;
    return false;
}

static void trace_row_t(BrawlVfx *b, const BvTrace *t, const char *what)
{
    if (!b->trace) return;
    BrawlTrailPt pts[BV_TRACE_RING];
    u32 np = t->filled;
    for (u32 k = 0; k < np; k++) pts[k] = t->ring[(t->cur + t->n - k) % t->n];
    BrawlVfxTraceRow r;
    memset(&r, 0, sizeof r);
    r.what = what, r.why = "", r.gid = t->type, r.ent = t->ent, r.age = t->age, r.bone = t->bone[0];
    r.pts = (const f32 *)pts, r.npts = np, r.tid = t->id, r.fade = t->fade;
    b->trace(b->trace_user, &r);
}

static void trace_kill(BrawlVfx *b, BvTrace *t)
{
    // ecTrace::__dt ends the glow effect it attached (ecMgr::endEffect)
    if (t->attach)
        for (u32 i = 0; i < BV_INST; i++)
            if (b->inst[i].used && b->inst[i].gid == t->attach && b->inst[i].ent == t->ent && !b->inst[i].end_delay) b->inst[i].end_delay = 3;
    // (the game's ecEnd for the glow comes two ticks after the trace's last row: probe ecEnd against ecTrace rows, Marth's and Meta Knight's glows)
    t->used = false;
}

// ref: ecTrace::end (0x800695E4) with no hold: state 1, the fade falls by 1/frames per tick (frames 0: by 1, gone next update)
static void trace_end(BrawlVfx *b, BvTrace *t, u32 frames)
{
    (void)b;
    if (t->ended) return;
    t->ended = true;
    t->step = frames ? -1.0F / (f32)frames : -1.0F;
}

static bool trace_sample(BrawlVfx *b, const BvTrace *t, BrawlTrailPt *out, f32 dir[3])
{
    for (int e = 0; e < 2; e++) {
        f32 m[3][4];
        if (!bone_world(b, t->ent, t->bone[e], m)) return false;
        for (int r = 0; r < 3; r++) out->p[e][r] = m[r][0] * t->off[e][0] + m[r][1] * t->off[e][1] + m[r][2] * t->off[e][2] + m[r][3];
        if (e == 0) {   // ref: ecTrace::update_just: the axis (ecTrace +0x64, set by ecTraceMgr::regist from the command's axis word) turned by the first node's rotation
            u32 c = t->axis == 0 ? 0 : t->axis == 1 ? 1 : 2;
            f32 l = sqrtf(m[0][c] * m[0][c] + m[1][c] * m[1][c] + m[2][c] * m[2][c]);
            for (int r = 0; r < 3; r++) dir[r] = l > 1e-6F ? m[r][c] / l : (r == 2 ? 1.0F : 0.0F);
        }
    }
    return true;
}

static void trace_spawn(BrawlVfx *b, FxInst *fi, const World *w)
{
    const SimEvent *ev = &fi->ev;
    const Entity *e = ent_at(w, ev->entity);
    const bool pup = ev->entity == BRAWL_VFX_PUPPET && b->pup;   // (the puppet's nodes come resolved: app/vicfx_brawl.c)
    // (an article's own trail: Pit's arrow; its nodes are the article's skeleton's, with no fighter bone table)
    if ((!pup && (!e || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE))) || ev->nargs < BTR_NARGS) return;
    const bool fighter = !pup && e->kind == SM_KIND_FIGHTER;
    u32 count = ev->args[BTR_COUNT];
    // ref: ecTrace::init allocates the ring only for a size of 3 or more (count >= 2); a smaller trace (Meta Knight's Sword Glow, count 0) still
    // exists as an object: it holds the glow effect it attached and ends it with the status or a Terminate Sword Glow, but samples and draws nothing
    if (count >= BV_TRACE_RING - 1) return;
    BvTrace *t = NULL;
    for (u32 i = 0; i < BV_TRACES && !t; i++)
        if (!b->tr[i].used) t = &b->tr[i];
    if (!t) return;
    memset(t, 0, sizeof *t);
    t->used = true, t->tube = ev->kind == 0x1104, t->end_on_change = ev->args[BTR_FLAGS] != 0;
    t->ent = ev->entity, t->status = pup ? b->pup_status : fighter ? brawl_cext(e)->status : brawl_art_const(e)->status, t->cause = (u32)fi->user, t->id = ++b->next_trace;
    if (fighter) {
        const BrawlChar *c = brawl_char(w, e);
        t->bone[0] = brawl_node(c, (s32)ev->args[BTR_NODE1]), t->bone[1] = brawl_node(c, (s32)ev->args[BTR_NODE2]);
    } else {
        t->bone[0] = (s32)ev->args[BTR_NODE1], t->bone[1] = (s32)ev->args[BTR_NODE2];
    }
    for (int i = 0; i < 3; i++) t->off[0][i] = fa(ev->args[BTR_OFF1 + i]), t->off[1][i] = fa(ev->args[BTR_OFF2 + i]);
    t->sides = ev->args[BTR_SIDES], t->axis = ev->args[BTR_AXIS], t->vrep = fa(ev->args[BTR_RADIUS]);
    t->type = ev->args[BTR_TYPE], t->n = count + 1, t->fade = 1.0F, t->attach = ev->args[BTR_ATTACH];
    trace_row_t(b, t, "tnew");
}

static void traces_step(BrawlVfx *b, const World *w)
{
    for (u32 i = 0; i < BV_TRACES; i++) {
        BvTrace *t = &b->tr[i];
        if (!t->used) continue;
        const Entity *e = ent_at(w, t->ent);
        if (t->ent == BRAWL_VFX_PUPPET && b->pup) {   // the puppet: its motion's change ends the trails asked to end with it
            if (t->status != b->pup_status) {
                t->status = b->pup_status;
                if (t->end_on_change) trace_end(b, t, 0);
            }
        } else if (!e || !entity_live(e) || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_ARTICLE)) {
            trace_row_t(b, t, "tend");
            trace_kill(b, t);
            continue;
        }
        // ref: soEffectModuleImpl::notifyEventChangeStatus 0x807A9114: a status change removes the owner's trails whose group bit 0 is set (the command's
        // boolean) unless the new status's data (word 3) has bit 5 set, the same rule as the effects
        // (an article's own action change counts the same: Link's flying arrow's trail ends when it sticks. claim brawl.fx.article-trail-end)
        s32 ns = !e ? t->status : e->kind == SM_KIND_FIGHTER ? brawl_cext(e)->status : brawl_art_const(e)->status;
        if (ns != t->status) {
            const BrawlChar *c = e->kind == SM_KIND_FIGHTER ? brawl_char(w, e) : NULL;
            bool keep = c && ns >= 0 && (u32)ns < c->nactions && c->status_data && (c->status_data[ns][3] >> 5 & 1);
            t->status = ns;
            if (t->end_on_change && !keep) trace_end(b, t, 0);
        }
        // ref: ecTrace::update_just: one sample per game frame; the age and the fade run regardless
        t->age++;
        BrawlTrailPt p;
        f32 pd[3];
        if (trace_sample(b, t, &p, pd)) {
            if (t->filled < t->n - 1) t->filled++;
            t->cur = (t->cur + 1) % t->n;
            t->ring[t->cur] = p;
            memcpy(t->dir[t->cur], pd, sizeof pd);
        }
        if (t->ended) {
            t->fade += t->step;
            if (t->fade <= 0.0F) {
                trace_row_t(b, t, "tend");
                trace_kill(b, t);
                continue;
            }
        }
        trace_row_t(b, t, "tstep");
    }
}

static void traces_draw(BrawlVfx *b, VfxDrawList *dl)
{
    static VfxVert buf[16384];
    for (u32 i = 0; i < BV_TRACES; i++) {
        const BvTrace *t = &b->tr[i];
        if (!t->used || t->filled < 2) continue;   // (a tube trail, 11 04, below: claim brawl.trail.tube-ribbon)
        u32 tex = trail_tex(b, t->type);
        if (!tex) continue;
        BrawlTrailPt pts[BV_TRACE_RING];
        for (u32 k = 0; k < t->filled; k++) pts[k] = t->ring[(t->cur + t->n - k) % t->n];
        u32 nv;
        if (t->tube && t->sides >= 3) {
            f32 dirs[BV_TRACE_RING][3];
            for (u32 k = 0; k < t->filled; k++) memcpy(dirs[k], t->dir[(t->cur + t->n - k) % t->n], sizeof dirs[k]);
            nv = brawl_trail_tube_tris(pts, (const f32 (*)[3])dirs, t->filled, t->fade, t->sides, t->vrep, buf, 16384);
        } else {
            nv = brawl_trail_tris(pts, t->filled, t->fade, buf, 16384);
        }
        if (!nv) continue;
        // ref: renderXlu: textured, vertex colour modulated, blend (src alpha, one) or (src alpha, inv src alpha) for the MOD textures, z test without write
        VfxState st = vfx_state_default();
        st.tex = tex, st.blend = trail_mod(t->type) ? VFX_BLEND_ALPHA : VFX_BLEND_ADD, st.flags = VFX_ZTEST | (t->tube ? VFX_REPEAT : 0);
        VfxVert *v = vfx_dl_tris(dl, &st, nv);
        if (v) memcpy(v, buf, nv * sizeof *v);
    }
}


static bool v_overlay(void *self, const World *w, s32 ent, VfxOverlay *out)
{
    BrawlVfx *b = self;
    for (u32 i = 0; i < BV_FLASHES; i++) {
        const BvFlash *f = &b->flash[i];
        const bool lit = f->light && f->lcol[3] >= 0.5F;
        if (!f->used || f->ent != ent || (f->col[3] < 0.5F && !lit)) continue;
        memset(out, 0, sizeof *out);
        if (f->col[3] >= 0.5F)
            for (int c = 0; c < 4; c++) out->col[c] = f->col[c] / 255.0F;
        out->dir.y = 1.0F;
        if (lit) {
            // ref: soColorBlendModuleImpl::notifyEventAnimCmd -> setLight (0x807CA56C): the command's source y goes to +0x78, its source x to +0x7C;
            // updateMaterial (0x807C9AC4) places the character light at (-cos p sin q, sin p, -cos p cos q) x 1e10 with p = -y, q = x times the
            // posture's facing (getRotYLr), in degrees. Its colour is added to the lighting channel. The z side is taken toward the camera and the
            // strength as rgb x a: both fitted to the game's frames of Falcon Punch (tools/sidebyside.py sp_captain_punch 236-252: the body's mean
            // colour within 2 levels), the lifted sign lit the far side. claim brawl.fx.flash-light
            const Entity *e = ent_at(w, ent);
            const f32 a = f->lcol[3] / 255.0F, fl = e && e->posture.facing < 0 ? -1.0F : 1.0F;
            for (int c = 0; c < 3; c++) out->add[c] = (f->lcol[c] / 255.0F) * a;
            const f32 p = -0.017453292F * f->lsrc[1], q = 0.017453292F * f->lsrc[0] * fl;
            out->dir = (Vec3){ -cosf(p) * sinf(q), sinf(p), cosf(p) * cosf(q) };
        }
        return true;
    }
    return false;
}

static void v_spawn(void *self, FxInst *fi, const World *w, u32 age)
{
    BrawlVfx *b = self;
    b->w = w;
    const SimEvent *ev = &fi->ev;
    b->st.spawned++;
    fi->user = ++b->next_cause;
    const bool pup = ev->entity == BRAWL_VFX_PUPPET && b->pup;   // the puppet (brawl_vfx_puppet_event): no World, its own nodes
    if ((!w && !pup) || ev->nargs < 2) return;
    if (ev->kind == BRAWL_EV_HIT_FX) {
        hit_fx_spawn(b, fi, w);
        return;
    }
    if (ev->kind == 0x2111) {   // a camera quake the game's code asks for (cmQuake::reqQuake): {word, frames}; the response is the hit quake's guess
        brawl_quake_req(&b->qk, ev->nargs >= 3 && ev->args[2] ? ev->args[2] : 4u);   // args[2]: the cmQuake kind (1..5)
        b->quake_cause = (u32)fi->user;
        return;
    }
    if (ev->kind == 0x2113) {   // a fighter's rebirth starts (ftManager::startFighter): every effect, flash, trail and puff trail it still has stops. claim brawl.fx.ko-reset
        for (u32 i = 0; i < BV_INST; i++)
            if (b->inst[i].used && b->inst[i].ent == ev->entity && !b->inst[i].world) inst_end(b, &b->inst[i], false, "status");
        BvFlash *fl = flash_of(b, ev->entity, false);
        if (fl) fl->used = false;
        for (u32 i = 0; i < BV_TRACES; i++)
            if (b->tr[i].used && b->tr[i].ent == ev->entity) trace_end(b, &b->tr[i], 0);
        for (u32 i = 0; i < BV_TRAILS; i++)
            if (b->trail[i].used && b->trail[i].ent == ev->entity) b->trail[i].used = false;
        return;
    }
    if (ev->kind >= 0x2100 && ev->kind <= 0x2112) {
        flash_spawn(b, fi, w);
        return;
    }
    if (ev->kind == 0x1103 || ev->kind == 0x1104) {
        trace_spawn(b, fi, w);
        return;
    }
    if (ev->kind == 0x1105) {   // Terminate Sword Glow: removeAllAfterImage(0, frames) ends the fighter's trails
        for (u32 i = 0; i < BV_TRACES; i++)
            if (b->tr[i].used && b->tr[i].ent == ev->entity) trace_end(b, &b->tr[i], ev->nargs >= 2 ? ev->args[1] : 0);
        return;
    }
    u32 gid = ev->args[BGFX_ID];
    if (ev->kind == 0x1115) {   // Terminate Graphic Effect: that graphic's effects of this entity end
        for (u32 i = 0; i < BV_INST; i++)
            if (b->inst[i].used && b->inst[i].gid == gid && b->inst[i].ent == ev->entity) inst_end(b, &b->inst[i], ev->args[BGFX_POS] != 0, "terminate");
        return;
    }
    if (ev->kind == 0x1120) {   // removeContinual: that graphic's continual of this entity stops
        for (u32 i = 0; i < BV_TRAILS; i++)
            if (b->trail[i].used && b->trail[i].ent == ev->entity && b->trail[i].id == gid) b->trail[i].used = false;
        return;
    }
    if (ev->kind == 0x110B) {   // reqContinual: a puff every `dist` units the node travels, while the status lasts (v_step)
        const Entity *te = ent_at(w, ev->entity);
        if (!te || te->kind != SM_KIND_FIGHTER) return;
        BvTrail *tr = NULL;
        for (u32 i = 0; i < BV_TRAILS && !tr; i++)
            if (!b->trail[i].used) tr = &b->trail[i];
        if (tr) {
            f32 d = fa(ev->args[BGFX_POS]);
            *tr = (BvTrail){ true, false, ev->entity, (s32)ev->args[BGFX_BONE], brawl_cext(te)->status, gid, (u32)fi->user, event_hash(ev), d > 0.0F ? d : 5.0F, { 0 } };
        }
        return;
    }
    u32 file = gid >> 16, idx = gid & 0xFFFF;
    BrfFile *f = file_get(b, (s32)file);
    if (!f || idx >= f->nefls || (f->efls[idx].emitter < 0 && f->efls[idx].brres_a < 0)) {
        b->st.unknown++;
        return;
    }
    const Entity *e = ent_at(w, ev->entity);
    if (gid == 0xE0012u && e && e->kind == SM_KIND_FIGHTER && brawl_cext(e)->status == BST_ENTRY && brawl_cext(e)->frame < 2.5F) {   // Zelda's entrance light
        BvFlash *fl = flash_of(b, ev->entity, true);
        if (fl) {
            fl->cause = (u32)fi->user, fl->status = BST_ENTRY, fl->index = -1;
            fl->steps = kFlashZeldaEntry, fl->nsteps = (s32)(sizeof kFlashZeldaEntry / sizeof kFlashZeldaEntry[0]), fl->pc = fl->wait = 0;
            flash_run(fl);
        }
    }
    // an article that is gone already (the water drop's splash is asked for as it ends): placed in the world from the position the event carries
    bool gone = !e && ev->nargs >= BGFX_NARGS && (ev->args[BGFX_FLAGS] & 4) && ev->kind != 0x1101;
    // a stage's own effect (brawl_gimmick.c stage_gfx: no entity, world placed): the dust of a pillar, the rebuild's flash
    bool stage = !e && !gone && ev->entity < 0 && ev->kind == 0x1102 && ev->nargs >= BGFX_NARGS && (ev->args[BGFX_FLAGS] & 2);
    if (!e && !gone && !stage && !pup) return;
    BvInst tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.fx = -1;
    tmp.ent = ev->entity;
    tmp.gid = gid;
    tmp.cause = (u32)fi->user;
    // ref: brawl soEffectModuleImpl::notifyEventAnimCmd 0x807A552C, types 26/27/28 (11 1A/1B/1C): on a floor whose touch material is not 0 the stage's
    // collision-attr table (SCLA, per material: an effect id for each of the three types) is requested first, and the script's own id only when the
    // table entry's flag byte is set; on material 0 (Final Destination's floor) it is just the script's id (req, placed at the node, no follow, like
    // 11 02). The table is applied where the sim emits the event (brawl_psa.c brawl_gfx_event): claims brawl.fx.material-effects, brawl.fx.material-table.
    // (a script's 11 02 is a reqFollow with the end-with-action flag as well: Sonic's forward air ef_common 70, ecNew parent set on bone 0 and paused in the owner's
    // hitlag, life 16-28 against our 11; the world-placed 11 02 of brawl_gfx_world is not)
    tmp.follow = ev->kind == 0x1101 || (ev->kind == 0x1102 && !(ev->args[BGFX_FLAGS] & 2));
    tmp.end_on_change = (ev->args[BGFX_FLAGS] & 1) != 0;
    // the common-effect requests 11 1A..1C (dash / run / turn smoke, Falcon Kick's trail) have the slot flag bit 0 clear in the game (ecNew flags 0x4000
    // whatever the script's boolean: probe, Falcon's Dash and Kick): a status change does not end them, they run their own life out (claim brawl.fx.end-with-action)
    u32 gcode = (ev->args[BGFX_WORD] >> 16) & 0xFF;
    if (gcode >= 0x1A && gcode <= 0x1C) tmp.end_on_change = false;
    tmp.norot = (ev->args[BGFX_FLAGS] & 16) != 0;
    tmp.lronly = ev->kind == 0x1100 && !(ev->args[BGFX_FLAGS] & 1) && !gone && !stage && e && e->kind == SM_KIND_FIGHTER;
    tmp.nodescale = ev->kind == 0x1100 || (ev->kind >= 0x111A && ev->kind <= 0x111C);
    tmp.ends_action = ev->kind == 0x1102 || ev->kind == 0x1101 || ev->args[BGFX_WORD] == 0x11010000u;
    tmp.place_once = (ev->kind == 0x1100 || (ev->kind >= 0x111A && ev->kind <= 0x111C)) && !gone;
    tmp.world = (ev->args[BGFX_FLAGS] & 2) != 0;   // the game's own req(id, pos, rot): placed in the world (brawl_gfx_world)
    s32 node = (s32)ev->args[BGFX_BONE];
    // ef_link (Gale Boomerang) 11 02 on the boomerang article: ecNew parent set (parented to the article), ends with its action and with it (probe sp_link_boomerang_hit)
    bool link_follow = (file == 3 || file == 0x2A) && ev->entity >= 0 && e && e->kind == SM_KIND_ARTICLE && ev->kind == 0x1102 && (ev->args[BGFX_FLAGS] & 1);
    f32 boff[3] = { 0.0F, 0.0F, 0.0F };   // (a body point's offset in its bone, node -2)
    if (gone || stage) {
        tmp.bone = -1, tmp.status = -1, tmp.world = true, tmp.outlive = true;   // (an article's request as it ends: Pit's arrow-stick dust; a stage's)
    } else if (pup) {
        tmp.bone = node;   // (resolved through the fighter's bone references by the caller)
        tmp.status = b->pup_status;
    } else if (e->kind == SM_KIND_FIGHTER) {
        const BrawlChar *c = brawl_char(w, e);
        tmp.bone = brawl_node(c, node);
        tmp.status = brawl_cext(e)->status;
        // node -2: the next of the fighter's body points (a bone and an offset, round robin; ref: soEffectModuleImpl::getNode, claim brawl.fx.body-points),
        // for a script's request as for a hit's body effect: Bowser's entrance flames (9 at once), Lucario's aura, Ganondorf's dark mist spread over
        // the body instead of all at the root
        if (node == -2 && c->nbody && ev->entity >= 0) {
            u8 *cy = &b->node_cycle[(u32)ev->entity % 64u];
            u32 k = *cy % c->nbody;
            *cy = (u8)((k + 1) % c->nbody);
            tmp.bone = c->body[k].bone;
            boff[0] = c->body[k].off.x, boff[1] = c->body[k].off.y, boff[2] = c->body[k].off.z;
            // (a node request, 11 00, is placed at the point's world place, no follow (claim brawl.fx.body-points); a follow request, 11 01, stays attached to
            // the point's node: the probe's slots of Bowser's entrance flames, Snake's entrance sparks and Lucario's aura read "attached node N", one per body
            // point. Placed once, Snake's sparks were left in the air where his hidden body's points were. Claim brawl.fx.body-points-follow)
            if (ev->kind != 0x1101) tmp.follow = false, tmp.place_once = true;
            // (a request on the entrance's first frames while the Entry clip still holds the body far from its place: Lucario's frames 0-2 hold him
            // 1470 units under the stage, where his first aura batch was left; the game's frames show it on his body from the first drawn frame, so
            // the nodes it was placed by are not the clip's (the frame before: the fighter's bind pose at its place, the guess drawn here). Claim
            // brawl.fx.entry-first-frame-nodes)
            f32 nd[3][4];
            if (brawl_cext(e)->status == BST_ENTRY && brawl_cext(e)->frame - (f32)(w->tick - ev->tick) < 2.0F && bone_world(b, ev->entity, tmp.bone, nd) &&
                (nd[1][3] < e->posture.pos.y - 200.0F || nd[1][3] > e->posture.pos.y + 200.0F))
                tmp.rest_pose = true;
        }
    } else {
        tmp.bone = e->kind == SM_KIND_ARTICLE && node > 0 && node < 0x100 ? node : -1;   // (a node of the article's own skeleton)
        // (the Jet Hammer's nodes 11 / 20 are HammerN / JetTop of its own model, WpnDededeJetHammer: node 11 the hammer head. claim brawl.dedede.jet-effects)
        tmp.status = -1;
        // Pit's nocked arrow: its charge glow ends with the arrow's own action (the fire), not with the fighter's. claim brawl.fx.article-end-with-action
        tmp.outlive = e->kind == SM_KIND_ARTICLE && !tmp.follow && !tmp.world && !(ev->kind == 0x1102 && link_follow);
        if (e->kind == SM_KIND_ARTICLE && link_follow) tmp.status = brawl_art_const(e)->status;
        if (e->kind == SM_KIND_ARTICLE && brawl_art_const(e)->code == BRAWL_ARTC_ARROW) tmp.status = brawl_art_const(e)->status;
        // the Plasma Whip's crackle (ef_szerosuit 9 / 10) ends with the whip's action too: a ledge catch leaves the tip spark behind until the whip's next status
        // (probe sp_zss_whip_ledge_a: action 1 -> 7 at tick 286, ecEnd 288)
        if (e->kind == SM_KIND_ARTICLE && brawl_art_const(e)->code == BRAWL_ARTC_ZWHIP && tmp.follow) tmp.status = brawl_art_const(e)->status;
        // the Pokemon Trainer's ball: its glow ef_poketrainer 5 ends with the ball's motion (probe sp_squirtle_ko: life 17 at the start, 49 at a KO)
        if (e->kind == SM_KIND_ARTICLE && brawl_art_const(e)->code == BRAWL_ARTC_PBALL && tmp.follow) tmp.status = brawl_art_const(e)->status;
    }
    for (int i = 0; i < 3; i++) {
        tmp.pos[i] = fa(ev->args[BGFX_POS + i]) + boff[i];
        tmp.rot[i] = fa(ev->args[BGFX_ROT + i]);
    }
    tmp.scale = fa(ev->args[BGFX_SCALE]);
    if (tmp.scale == 0.0F) tmp.scale = 1.0F;
    {   // (Din's Fire's burst is made at its posture scale: the probe's ecNew scl 1.165 / 1.735 for the growth counter at the burst; the fire's own effect stays 1)
        f32 zs;
        if (!gone && e && e->kind == SM_KIND_ARTICLE && brawl_zelda_fx_scale(w, e, &zs) && brawl_art_const(e)->code == BRAWL_ARTC_ZBANG) tmp.scale *= zs;
    }
    if (gone) {   // the article's frame (facing like bone_world's fallback) applied to the offset, the result in the world
        f32 lr = (ev->args[BGFX_FLAGS] & 8) ? -1.0F : 1.0F, lx = tmp.pos[0], lz = tmp.pos[2];
        tmp.pos[0] = fa(ev->args[BGFX_APOS]) + lr * lz;
        tmp.pos[1] += fa(ev->args[BGFX_APOS + 1]);
        tmp.pos[2] = fa(ev->args[BGFX_APOS + 2]) - lr * lx;
        tmp.rot[1] += lr * 90.0F;
    }
    if (ev->kind == 0x1100) {   // random offsets and rotations on top
        // ref: soEffectModuleImpl::req (0x807A3338): each is range x randf() - range / 2, centred on the command's value. They were drawn in
        // [0, range): PK Flash's hold flashes (11 00 ef_common 29, offset y 7.5, range 5 on each axis) sat up and ahead of Ness, the game's
        // round his head (probe sp_ness_pkflash_hold: ecNew within 2.5 of the offset each way). claim brawl.fx.random-offset
        u32 h = event_hash(ev);
        for (int i = 0; i < 3; i++) {
            h = h * 1664525u + 1013904223u;
            tmp.pos[i] += fa(ev->args[BGFX_RPOS + i]) * ((f32)(h >> 8) / 16777216.0F - 0.5F);
            h = h * 1664525u + 1013904223u;
            tmp.rot[i] += fa(ev->args[BGFX_RROT + i]) * ((f32)(h >> 8) / 16777216.0F - 0.5F);
        }
    }
    start_inst(b, f, (s32)file, idx, &tmp, event_hash(ev), age);
}

static bool v_same(void *self, const SimEvent *a, const SimEvent *c)
{
    (void)self;
    return a->kind == c->kind && a->game == c->game && a->nargs == c->nargs && !memcmp(a->args, c->args, sizeof(u32) * a->nargs);
}

static void v_cancel(void *self, FxInst *fi)
{
    BrawlVfx *b = self;
    b->st.cancelled++;
    if (!fi->user) return;
    for (u32 i = 0; i < BV_INST; i++)
        if (b->inst[i].used && b->inst[i].cause == (u32)fi->user) inst_end(b, &b->inst[i], true, "cancel");
    for (u32 i = 0; i < BV_SHAKES; i++)
        if (b->shake[i].used && b->shake[i].cause == (u32)fi->user) b->shake[i].used = false;
    for (u32 i = 0; i < BV_BODIES; i++)
        if (b->body[i].used && b->body[i].cause == (u32)fi->user) b->body[i].used = false;
    for (u32 i = 0; i < BV_TRAILS; i++)
        if (b->trail[i].used && b->trail[i].cause == (u32)fi->user) b->trail[i].used = false;
    for (u32 i = 0; i < BV_FLASHES; i++)
        if (b->flash[i].used && b->flash[i].cause == (u32)fi->user) b->flash[i].used = false;
    for (u32 i = 0; i < BV_TRACES; i++)
        if (b->tr[i].used && b->tr[i].cause == (u32)fi->user) b->tr[i].used = false;
    if (b->quake_cause == (u32)fi->user) memset(&b->qk, 0, sizeof b->qk), b->qoff[0] = b->qoff[1] = 0.0F;
}

// Entity `entity`'s hit shake on the display clock (VfxGame.body_shake): the model's offset in the stage's units. ref: soShakeModuleImpl::getOffset /
// update (0x807737EC / 0x80773718): kind 1 (every shake measured) is a table of 5 entries {x, y} stepped one per tick for the requested frames:
// x = 0, -3, -1.5, 3, 1.5 (stage units), y = 0, times the victim's lr; on the ground the offset is turned by the floor's normal (flat: unchanged).
// Read from the module's data with the probe (claim brawl.fx.hit-shake). The camera quake is not measured.
static bool v_body_shake(void *self, const World *w, s32 entity, f32 out[3])
{
    BrawlVfx *b = self;
    static const f32 kShakeX[5] = { 0.0F, -3.0F, -1.5F, 3.0F, 1.5F };
    for (u32 i = 0; i < BV_SHAKES; i++) {
        const BvShake *sk = &b->shake[i];
        if (!sk->used || sk->ent != entity) continue;
        const Entity *e = ent_at(w, entity);
        f32 lr = e && e->posture.facing < 0 ? -1.0F : 1.0F;
        u32 step = sk->total - sk->left;   // ticks since it began
        // (kind 0, an airborne victim's: the same table, vertical, claim brawl.fx.shake-table)
        if (sk->kind == 0) out[0] = 0.0F, out[1] = kShakeX[step % 5], out[2] = 0.0F;
        else out[0] = kShakeX[step % 5] * lr, out[1] = 0.0F, out[2] = 0.0F;
        return true;
    }
    return false;
}

// The camera quake: cmQuake's CHR0 curves (brawl_quake.h), in pixels of a 640x480 picture at the focus distance; the frontend adds the offset to the
// camera's eye and interest. ref: cmAIController::setQuakeAtOffset: x * dist * tan(fov/2) / 320 * aspect, y * dist * tan(fov/2) / 240.
// Measured against the camera probe's gfCamera +0x9C (Final Destination, shield-break landing quake, kind 4, distance 145..170): y = 0.6915 x the formula, x =
// 0.6915 x the formula with aspect 1.7323 (the framing's 16:9 x 0.97443), to 3 digits every frame; the 0.6915 is the near end of setQuakeAtOffset's distance
// blend (its far end, beyond distance 260, is not measured: the factor is kept). claim brawl.fx.camera-quake
static bool v_camera_shake(void *self, const World *w, f32 dist_ref, f32 out[2])
{
    (void)w;
    BrawlVfx *b = self;
    if (b->qoff[0] == 0.0F && b->qoff[1] == 0.0F) return false;
    const f32 th = 0.26794919F;   // tan 15 deg: dist_ref is the distance the 30-degree frame would have
    out[0] = b->qoff[0] * dist_ref * th / 320.0F * 1.7323F * 0.6915F;
    out[1] = b->qoff[1] * dist_ref * th / 240.0F * 0.6915F;
    return true;
}

// The continual effects (BvTrail): while the entity stays in the status it started in, a world-placed puff at the node's place the first time, then one
// at each `dist` units of the node's path since the last (the probe: FlyrollSmoke puffs 5.0 apart along the tumble, none while the hitlag holds the
// fighter still; claim brawl.fx.flyroll-smoke).
static void trails_step(BrawlVfx *b, const World *w)
{
    for (u32 i = 0; i < BV_TRAILS; i++) {
        BvTrail *tr = &b->trail[i];
        if (!tr->used) continue;
        const Entity *e = ent_at(w, tr->ent);
        if (!e || !entity_live(e) || e->kind != SM_KIND_FIGHTER || brawl_cext(e)->status != tr->status) {
            tr->used = false;
            continue;
        }
        BrfFile *f = file_get(b, (s32)(tr->id >> 16));
        f32 m[3][4];
        if (!f || !bone_world(b, tr->ent, brawl_node(brawl_char(w, e), tr->node), m)) continue;
        f32 p[3] = { m[0][3], m[1][3], m[2][3] };
        BvInst t;
        memset(&t, 0, sizeof t);
        t.fx = -1, t.ent = tr->ent, t.gid = tr->id, t.cause = tr->cause, t.bone = -1, t.status = -1, t.scale = 1.0F, t.world = true;
        if (!tr->started) {
            tr->started = true;
            memcpy(tr->last, p, sizeof p);
            memcpy(t.pos, p, sizeof p);
            start_inst(b, f, (s32)(tr->id >> 16), tr->id & 0xFFFF, &t, tr->seed++ | 1u, 0);
            continue;
        }
        for (int n = 0; n < 6; n++) {
            f32 d[3] = { p[0] - tr->last[0], p[1] - tr->last[1], p[2] - tr->last[2] };
            f32 len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (len < tr->dist) break;
            for (int k = 0; k < 3; k++) tr->last[k] += d[k] / len * tr->dist;
            memcpy(t.pos, tr->last, sizeof t.pos);
            start_inst(b, f, (s32)(tr->id >> 16), tr->id & 0xFFFF, &t, tr->seed++ | 1u, 0);
        }
    }
}

static void node_fx_step(BrawlVfx *b, BvInst *in);

// Lucario's hand aura (ef_lucario 1, PtcLucarioHadou, on his hands' nodes 31 and 53): asked for by his code, not his scripts (ftLucario's onStart,
// m118:8b3c: Effect.reqFollow(0x220001, node, 0, 0, scale) for each hand, the handles kept in LA-Basic 71 / 72) and resized whenever his aura factor
// (LA-Float 19, brawl.lucario.aura) changes (m118:8fa0 -> Effect.setScale). The scale is m118:8ee4's 0.4 + 0.6 (1 - (1 - t)^2), t = clamp(aura - 0.6, 0, 1)
// (the table's four floats fitted exactly to the probe's ecNew scales at 0 / 40 / 50 / 100 / 170 percent: 0.514, 0.6247, 0.6747, 0.8531, 0.976).
// It lives for the whole stock (ecAlive to the end of every probe) and starts as he appears (tick 38, the entrance's frame 40, with the entrance aura).
// claim brawl.lucario.hand-aura
#define LUCARIO_AURA_GID ((34u << 16) | 1u)
static f32 lucario_aura_scale(f32 aura)
{
    f32 t = aura - 0.6F;
    t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    return 0.4F + 0.6F * (1.0F - (1.0F - t) * (1.0F - t));
}

// The pair kept on one owner (entity `ent`, BRAWL_VFX_PUPPET for the puppet) at scale `sc`: each hand's made when missing, resized when there.
static void lucario_aura_keep(BrawlVfx *b, s32 ent, f32 sc, u32 status)
{
    bool have[2] = { false, false };
    for (u32 k = 0; k < BV_INST; k++) {
        BvInst *in = &b->inst[k];
        if (!in->used || in->ent != ent || in->gid != LUCARIO_AURA_GID || !in->follow) continue;
        in->scale = sc;
        if (in->bone == 31) have[0] = true;
        if (in->bone == 53) have[1] = true;
    }
    BrfFile *f = have[0] && have[1] ? NULL : file_get(b, 34);
    if (!f) return;
    for (int h = 0; h < 2; h++) {
        if (have[h]) continue;
        BvInst tmp;
        memset(&tmp, 0, sizeof tmp);
        tmp.fx = -1, tmp.ent = ent, tmp.gid = LUCARIO_AURA_GID, tmp.bone = h ? 53 : 31, tmp.follow = true, tmp.scale = sc, tmp.status = (s32)status;
        start_inst(b, f, 34, 1, &tmp, 0x4C55u + (u32)ent * 31u + (u32)h, 0);
    }
}

static void lucario_aura_step(BrawlVfx *b, const World *w)
{
    if (!w) {   // the puppet (the select screen's and the portraits' posed Lucario): the results screen's fighter is made at 0 damage, aura 0.7 (scale 0.514)
        if (b->pup && b->pup_kind == 0x21) lucario_aura_keep(b, BRAWL_VFX_PUPPET, lucario_aura_scale(0.7F), (u32)b->pup_status);
        return;
    }
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_BRAWL || !entity_live(e)) continue;
        const BrawlChar *c = brawl_char(w, e);
        if (!c || c->base.kind != 0x21) continue;
        const BrawlExt *x = brawl_cext(e);
        if (x->status == BST_ENTRY && e->sm.frame < 40.0F) continue;   // (not yet on the stage)
        lucario_aura_keep(b, i, lucario_aura_scale(x->la_float[19]), 0);
    }
}

// Entrance props (brawl_entry.h: Wario's bike, the Blue Falcon) are drawn from the fighter's Entry frame, not made as articles, so the effects their own scripts and
// code make are made here from the fighter's Entry frame and the prop's pose (the probe's effect rows with owner -1 or a parent on the prop's node; fxrec
// entry_wario_falco, entry_captain_peach). Claims brawl.wario.entry-bike-fx, brawl.captain.entry-car-fx.
// - Wario's exhaust (ef_wario 11, PtcWarioBikeRunSmoke) follows the bike's node 16; the probe's first effect scan (tick 28) has it alive and it ends at 70, two
//   ticks after the bike is hidden (Entry frame 68, claim brawl.entry.prop-hide): here from the Entry's first frame to 68.
// - Wario's wheel dust (ef_common 10, PtcCommonDashSmoke) on node 8 at the probe's ticks 28, 38, 48 and the bike's burst (ef_wario 12, PtcWarioBikeBreak, scale 1.5)
//   at 58: his Entry frames 29, 39, 49, 59, first drawn a frame later (made at 30, 40, 50, 60). Placed once at the node, turned by his lr alone (ecNew rot (0, lr x 90, 0); our node within a unit of the probe's).
// - The Blue Falcon's four burners (ef_captain 9, PtcCaptainEntry) follow its node 3 at (+-10.5, 2.3 / -2, -21.5); alive at the probe's first scan (tick 89) and
//   ended at 119 for a port-0 Falcon: here from the Entry's first frame to frame 120.
typedef struct EntryPropFx { s32 kind; s16 file, idx, node, to; s8 nofs; f32 ofs[4][3]; } EntryPropFx;
static const EntryPropFx kEntryPropFx[] = {
    { 0x15, 22, 11, 16, 68, 1, { { 0, 0, 0 } } },
    { 0x09, 10, 9, 3, 120, 4, { { 10.5F, 2.3F, -21.5F }, { 10.5F, -2.0F, -21.5F }, { -10.5F, 2.3F, -21.5F }, { -10.5F, -2.0F, -21.5F } } },
};

static const BrawlArticleModel *entry_prop_model(BrawlVfx *b, s32 kind)
{
    for (u32 k = 0; k < BV_PROPS; k++)
        if (b->prop_kind[k] == kind + 1) return b->prop[k];
    for (u32 k = 0; k < BV_PROPS; k++)
        if (!b->prop_kind[k]) {
            b->prop_kind[k] = kind + 1;
            b->prop[k] = calloc(1, sizeof *b->prop[k]);
            if (b->prop[k] && !brawl_article_model_load(b->prop[k], kind, BRAWL_ART_GROUP_ENTRY, false)) free(b->prop[k]), b->prop[k] = NULL;
            return b->prop[k];
        }
    return NULL;
}

static void entry_prop_fx_step(BrawlVfx *b, const World *w)
{
    if (!w) return;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_BRAWL || !entity_live(e)) continue;
        const BrawlChar *c = brawl_char(w, e);
        const EntryPropFx *pf = NULL;
        for (size_t k = 0; c && k < sizeof kEntryPropFx / sizeof *kEntryPropFx; k++)
            if (kEntryPropFx[k].kind == c->base.kind) pf = &kEntryPropFx[k];
        if (!pf) continue;
        const BrawlExt *x = brawl_cext(e);
        const u32 gid = ((u32)pf->file << 16) | (u32)pf->idx;
        BvInst *fol[4] = { NULL, NULL, NULL, NULL };
        for (u32 k = 0; k < BV_INST; k++) {
            BvInst *in = &b->inst[k];
            if (in->used && in->ent == i && in->gid == gid && in->prop_k && in->prop_k <= pf->nofs) fol[in->prop_k - 1] = in;
        }
        BrawlEntryProp p;
        if (x->status != BST_ENTRY || x->frame >= (f32)pf->to || !brawl_entry_prop(w, e, &p)) {   // (the prop is gone: its emitters stop, their particles fade)
            for (int k = 0; k < 4; k++)
                if (fol[k]) inst_end(b, fol[k], false, "prop");
            continue;
        }
        const BrawlArticleModel *m = entry_prop_model(b, c->base.kind);
        if (!m || m->mdl.nbones <= (u32)pf->node || (c->base.kind == 0x15 && m->mdl.nbones <= 8) || m->mdl.nbones > SM_MAX_BONES) continue;
        static RmMtx34 world[SM_MAX_BONES];
        Mat43 root;
        brawl_entry_root(e, &p, &root);
        if (!brawl_article_model_pose_entry(m, p.right, p.frame, &root, world)) continue;
        const RmMtx34 *nd = &world[pf->node];
        f32 node[3][4];   // (the node's axes without their scale: the request's offset is in the node's frame at scale 1, claim brawl.fx.reqnode-scale)
        for (int cc = 0; cc < 3; cc++) {
            f32 l = sqrtf(nd->m[0][cc] * nd->m[0][cc] + nd->m[1][cc] * nd->m[1][cc] + nd->m[2][cc] * nd->m[2][cc]);
            for (int r = 0; r < 3; r++) node[r][cc] = l > 1e-6F ? nd->m[r][cc] / l : 0.0F;
        }
        for (int k = 0; k < pf->nofs; k++) {
            f32 rt[3][4];
            for (int r = 0; r < 3; r++) {
                for (int cc = 0; cc < 3; cc++) rt[r][cc] = node[r][cc];
                rt[r][3] = nd->m[r][3] + node[r][0] * pf->ofs[k][0] + node[r][1] * pf->ofs[k][1] + node[r][2] * pf->ofs[k][2];
            }
            if (fol[k]) {
                memcpy(fol[k]->froot, rt, sizeof rt);
                continue;
            }
            BrfFile *f = file_get(b, pf->file);
            if (!f) continue;
            BvInst tmp;
            memset(&tmp, 0, sizeof tmp);
            tmp.fx = -1, tmp.ent = i, tmp.gid = gid, tmp.bone = -1, tmp.status = -1, tmp.scale = 1.0F, tmp.follow = true, tmp.no_pause = true;
            tmp.prop_k = (u8)(k + 1);
            tmp.froze = true;
            memcpy(tmp.froot, rt, sizeof rt);
            start_inst(b, f, pf->file, (u32)pf->idx, &tmp, 0x5742u + (u32)i * 131u + (u32)k * 17u, 0);
        }
        if (c->base.kind != 0x15) continue;
        s32 fr = (s32)(x->frame + 0.5F);
        // (made one frame after the probe's ecNew ticks: the bike's code makes them after that tick's effect update, so the game first draws them a tick
        // later; at frames 29 / 39 / 59 the speed lines at the wheel, the dust ring and the burst all ran a tick ahead of the game's frames)
        if ((f32)fr != x->frame || (fr != 30 && fr != 40 && fr != 50 && fr != 60)) continue;
        const bool burst = fr == 60;
        const s32 file = burst ? 22 : 0;
        BrfFile *f = file_get(b, file);
        if (!f) continue;
        BvInst tmp;
        memset(&tmp, 0, sizeof tmp);
        tmp.fx = -1, tmp.ent = i, tmp.gid = burst ? (((u32)file << 16) | 12u) : 10u, tmp.bone = -1, tmp.status = -1, tmp.scale = 1.0F, tmp.outlive = true;
        tmp.froze = true;
        const f32 sc = burst ? 1.5F : 1.0F, lr = e->posture.facing < 0 ? -1.0F : 1.0F;   // (the request's scale; the node's own is not carried)
        tmp.froot[0][2] = lr * sc, tmp.froot[1][1] = sc, tmp.froot[2][0] = -lr * sc;
        for (int r = 0; r < 3; r++) tmp.froot[r][3] = world[8].m[r][3];
        start_inst(b, f, file, burst ? 12u : 10u, &tmp, 0x5741u + (u32)i * 131u + (u32)fr, 0);
    }
}

static void v_step(void *self, const World *w)
{
    BrawlVfx *b = self;
    b->w = w;
    b->nsteps++;
    for (u32 i = 0; i < BV_SHAKES; i++)
        if (b->shake[i].used && !--b->shake[i].left) b->shake[i].used = false;
    if (!brawl_quake_step(&b->qk, b->qoff)) b->qoff[0] = b->qoff[1] = 0.0F;
    for (u32 i = 0; i < BV_BODIES; i++) {
        BvBody *bd = &b->body[i];
        if (!bd->used) continue;
        if (!ent_at(w, bd->ent) || !entity_live(&w->entities[bd->ent]) || --bd->wait) continue;
        body_fire(b, bd);
        bd->wait = bd->period;
        if (!--bd->count) bd->used = false;
    }
    for (u32 g = 0; g < BV_GHOSTS; g++) {
        BvInst *gi = &b->ghost[g];
        if (!gi->used) continue;
        gi->age++;
        if (!bp_alive(b->bp, gi->fx) && !gi->pgone) gi->pgone = gi->age;
        if (gi->pgone && gi->age > gi->pgone) {
            trace_row(b, gi, "end", b->ghost_why[g]);
            gi->used = false;
        }
    }
    lucario_aura_step(b, w);
    entry_prop_fx_step(b, w);
    trails_step(b, w);
    flash_step(b, w);
    traces_step(b, w);
    for (u32 i = 0; i < BV_INST; i++) {
        BvInst *in = &b->inst[i];
        if (!in->used) continue;
        // An attached effect (reqFollow) stands still while its owner is in hitlag, all but the last tick of each (the probe: the ground Cyclone,
        // 4 hits and 21 ticks of hitlag, ecEnd at tick 63 with its own clock at 46; claim brawl.fx.hitlag-pause). The victims' body effects
        // (DamageFire, DamageElec) are reqNode in the game: they keep running.
        if (in->follow && !in->world && !in->no_pause && !in->norot) {   // (11 19: group flag 2 keeps running through hitlag, probe sp_wolf_reflector_hit, life 13)
            const Entity *oe = ent_at(w, in->ent);
            // (the tick of the hit itself still runs, the pause is the next hitlag - 1 ticks: the Falcon Punch's eagle, visible from its model's
            // frame 52, is hit-paused at frame 52 in the game's frames of sp_captain_punch_hit 340..349; paused a tick sooner it stood at frame 51,
            // invisible, for the whole hitlag. The count per hit is the Cyclone's, claim brawl.fx.hitlag-pause)
            const u32 hl = oe && entity_live(oe) && oe->kind == SM_KIND_FIGHTER ? (u32)oe->fighter.hitlag : 0u;
            bool hold = in->prev_hitlag > 1;
            in->prev_hitlag = hl;
            if (in->fx >= 0) bp_set_paused(b->bp, in->fx, hold);
            for (u32 k = 0; k < in->nnfx; k++)
                if (in->nstate[k]) bp_set_paused(b->bp, in->nfx[k], hold);
            if (hold) continue;
        }
        if (in->fx >= 0 && !in->world) {   // (an effect on an item the game does not show: Link's held bomb in the bow's status; claim brawl.link.bomb-hidden)
            const Entity *he = ent_at(w, in->host1 ? in->host1 - 1 : in->ent);
            bp_set_hidden(b->bp, in->fx, he && entity_live(he) && he->kind == SM_KIND_ARTICLE && !brawl_art_shown(w, he));
        }
        in->age++;
        if (in->end_delay && !--in->end_delay) {
            inst_end(b, in, false, "trace");
            continue;
        }
        if (in->model) in->mframe++;
        node_fx_step(b, in);
        if (in->wait) {   // its article's place has not resolved yet: the emitter starts at the first pose it has (give up after a second)
            f32 wroot[3][4];
            if (inst_root(b, in, wroot)) {
                in->fx = bp_spawn(b->bp, in->wf, in->wem, wroot, in->wseed, in->wage);
                in->wait = false;
                in->ptcl = in->fx >= 0;
            } else if (in->age > 60) {
                in->wait = false, in->ptcl = false;
            }
        }
        bool pfx_alive = (in->fx >= 0 && bp_alive(b->bp, in->fx)) || in->wait;
        for (u32 k = 0; k < in->nnfx; k++) pfx_alive |= in->nstate[k] && bp_alive(b->bp, in->nfx[k]);
        // an effect that asked to end with the action keeps its model running (its animation loops) until the status changes
        // (measured: a model with an animation lives its frame count whatever the flag says, ecEffectWork::update_just; only one with
        // none, life -1, runs until the status change)
        // (PSI Magnet's dome, ef_ness 12 / ef_lucas 15: its model loops and the slot has no life of its own; the fighter's code ends it, event 11 15; claim brawl.pk.effects)
        const bool kill_only = in->gid == ((11u << 16) | 12u) || in->gid == ((27u << 16) | 15u) || in->gid == 62u || (in->gid >> 16 == 36u && (in->gid & 0xFFFF) >= 12u && (in->gid & 0xFFFF) <= 14u);   // (62: the Ice block's model, removed by the status's exit; claim brawl.freeze.fx)
        bool model_alive = in->model && (in->mframe <= in->mlife + 1 || ((in->end_on_change || kill_only) && in->mnoanim));
        // (a safety net, not a fact: an instance with no end of its own, asked to last with no action, is dropped after 20 s)
        if ((in->life_cap && in->age >= in->life_cap) || (!in->end_on_change && in->age >= 1200)) {
            inst_end(b, in, false, "life");
            continue;
        }
        // ref: ecEffectWork::update_just: the slot's state goes 0 -> 2 on the update that finds no particle alive (efParticle::isAlive) and is released
        // on the next: a slot lasts two ticks past the tick its last particle died (probe `ecPt` rows over 500 effects: ecEnd - first tick with 0
        // particles is 2 for every common effect). Ours ends one tick after the particles (claim brawl.fx.slot-tail).
        if (in->ptcl && !pfx_alive && !in->pgone) in->pgone = in->age;
        if (!pfx_alive && !model_alive && (!in->ptcl || in->age > in->pgone)) {
            inst_end(b, in, true, "done");
            continue;
        }
        if (in->ent == BRAWL_VFX_PUPPET && b->pup) {   // the puppet: its motion's change is its status change (no status data to keep one)
            if (in->status != b->pup_status) {
                in->status = b->pup_status;
                if (in->end_on_change && kill_on_change(b, in)) continue;
            }
            f32 root[3][4];
            if (in->follow && inst_root(b, in, root) && in->fx >= 0) bp_set_root(b->bp, in->fx, root);
            continue;
        }
        const Entity *e = ent_at(w, in->ent);
        if (!e || !entity_live(e)) {
            if (in->world && !in->end_on_change) continue;   // placed in the world: it outlives its entity (the water drop's splash, the KO burst)
            // a node request without follow (11 00) is placed once and parentless (ecNew parent 0): the article's death does not end it, even with the
            // end-with-action flag set (probe sp_pit_arrow: the arrow's PalutenaArrowFlash lives its 17-24 ticks after the arrow hits). claim brawl.fx.reqnode-outlives-article
            if (in->outlive) continue;
            // (the Doo's beam spark, ef_dedede 11: the slot ends one tick after the beam does, its particles with it: probe sp_dedede_waddle_doo, life 7 against the beam's 6 ticks)
            inst_end(b, in, in->gid == ((0x21u << 16) | 11u), "entity");
            continue;
        }
        if (e->kind == SM_KIND_ARTICLE && in->status >= 0 && brawl_art_const(e)->status != in->status) {
            in->status = brawl_art_const(e)->status;
            if (in->end_on_change && kill_on_change(b, in)) continue;
        }
        if (e->kind == SM_KIND_FIGHTER && brawl_cext(e)->status != in->status) {
            // ref: soEffectModuleImpl::notifyEventChangeStatus (0x807A9114): a status change ends the effects that asked to
            // end with the action (the command's boolean), unless the new status's data (word 3) has bit 5 set
            s32 ns = brawl_cext(e)->status;
            const BrawlChar *c = brawl_char(w, e);
            bool keep = ns >= 0 && (u32)ns < c->nactions && c->status_data && (c->status_data[ns][3] >> 5 & 1);
            in->status = ns;
            if (in->end_on_change && !keep && kill_on_change(b, in)) continue;
        }
        if (in->follow) {
            f32 root[3][4];
            if (inst_root(b, in, root) && in->fx >= 0) bp_set_root(b->bp, in->fx, root);
        }
    }
    bp_step(b->bp, b->cam);
    u32 pn = bp_particles(b->bp);
    if (pn > b->st.peak_ptcl) b->st.peak_ptcl = pn;
}

static u32 tex_gpu(void *user, const BrfFile *file, u32 t)
{
    BrawlVfx *b = user;
    if (t >= file->ntex) return 0;
    BrfTex *tx = &file->tex[t];
    if (!tx->gpu && tx->rgba && b->gpu.tex_create) tx->gpu = b->gpu.tex_create(b->gpu.user, tx->rgba, tx->w, tx->h, tx->mip > 1);
    return tx->gpu;
}

// A model effect whose looping animation gives it no life of its own: it plays on while its action lasts (end_on_change), or until its owner ends it (ef_mario 11 12,
// ef 27 15), and Lucario's Aura Sphere (ef_lucario 7, the ball's model: the probe's slot lives as long as the article, 261 ticks in sp_lucario_sphere_max against
// the animation's 60; claim brawl.lucario.ball-model)
static bool model_runs_on(const BvInst *in)
{
    return in->mnoanim && (in->end_on_change || in->gid == ((11u << 16) | 12u) || in->gid == ((27u << 16) | 15u) || in->gid == ((34u << 16) | 7u) || in->gid == 62u ||
                            (in->gid >> 16 == 36u && (in->gid & 0xFFFF) >= 12u && (in->gid & 0xFFFF) <= 14u));   // (62: the Freeze status's ice block, drawn until the status's exit removes it)
}

// One model effect instance: pose (CHR0), materials (CLR0 / SRT0) at its frame, then the parts.
// --- the screen copy of an effect model's material ("FB") ------------------------------------------------------
// A GX stage program run for one fragment with the screen copy's map at `fb` (rgb, its alpha 1), the other maps black (alpha 1), channel 0
// black with alpha `ras_a`: the colour and alpha the material makes. The program's terms are linear in each input, so two runs give the
// screen copy's coefficient (fb_pass).
static void tev_eval(const RmDraw *d, int fbslot, f32 fb, f32 ras_a, f32 out[4])
{
    f32 res[RM_STAGES][4];
    memset(res, 0, sizeof res);
    const u32 n = d->nstages < RM_STAGES ? d->nstages : RM_STAGES;
    for (u32 s = 0; s < n; s++) {
        const RmStage *st = &d->stage[s];
        const f32 tv = st->map == fbslot ? fb : 0.0F, tex[4] = { tv, tv, tv, 1.0F };
        const f32 k[4] = { st->k[0] / 255.0F, st->k[1] / 255.0F, st->k[2] / 255.0F, st->k[3] / 255.0F };
        for (int ch = 0; ch < 4; ch++) {
            const bool alpha = ch == 3;
            f32 v[4];
            for (int q = 0; q < 4; q++) {
                const int code = alpha ? st->ain[q] : st->cin[q];
                f32 x = 0.0F;
                if (code == RM_IN_ONE) x = 1.0F;
                else if (code == RM_IN_HALF) x = 0.5F;
                else if (code == RM_IN_TEXC) x = tex[alpha ? 3 : ch];
                else if (code == RM_IN_TEXA) x = tex[3];
                else if (code == RM_IN_RAS0C || code == RM_IN_RAS0A) x = alpha || code == RM_IN_RAS0A ? ras_a : 0.0F;
                else if (code == RM_IN_KC) x = k[alpha ? 3 : ch];
                else if (code == RM_IN_KA) x = k[3];
                else if (code >= RM_IN_KR && code <= RM_IN_KB) x = k[code - RM_IN_KR];
                else if (code >= RM_IN_STAGEC && code < RM_IN_STAGEC + RM_STAGES && code - RM_IN_STAGEC < (int)s) x = res[code - RM_IN_STAGEC][alpha ? 3 : ch];
                else if (code >= RM_IN_STAGEA && code < RM_IN_STAGEA + RM_STAGES && code - RM_IN_STAGEA < (int)s) x = res[code - RM_IN_STAGEA][3];
                v[q] = x;
            }
            const u8 op = alpha ? st->aop : st->cop, bias = alpha ? st->abias : st->cbias, scale = alpha ? st->ascale : st->cscale, clamp = alpha ? st->aclamp : st->cclamp;
            const f32 mix = (1.0F - v[2]) * v[0] + v[2] * v[1];
            f32 r = op == RM_OP_SUB ? v[3] - mix : v[3] + mix;
            r += bias == RM_BIAS_HALF ? 0.5F : bias == RM_BIAS_MHALF ? -0.5F : 0.0F;
            r *= scale == RM_SCALE_2 ? 2.0F : scale == RM_SCALE_4 ? 4.0F : scale == RM_SCALE_HALF ? 0.5F : 1.0F;
            if (clamp) r = r < 0.0F ? 0.0F : r > 1.0F ? 1.0F : r;
            res[s][ch] = r;
        }
    }
    for (int ch = 0; ch < 4; ch++) out[ch] = n ? res[n - 1][ch] : 0.0F;
}

// An effect model's parts. Drawn where they are, with no pull toward the camera (VfxView.model_zbias, for Melee's shine and shield): the game draws
// effect models (scene layer 4) after the fighters with their material's z compare, so the part of a flame or a hit flash inside a fighter's body
// is hidden by it and the fighter shows in front (the Falcon Punch eagle over Falcon and Fox, Zelda's side smash flash, sp_captain_punch_hit /
// hits_zelda_fsmash). Lit by the fighters' lights: the game lights a material by its scene light set (ogws g3d_draw1mat1shp.cpp: LoadLightSet's
// masks replace the material's own light mask), and the lit effect materials name set 20, the fighters' (Nayru's crystal 'main' / 'sub').
// claim brawl.fx.model-scene
static void bv_dl_model(VfxDrawList *dl, void *mgpu, const u32 *parts, u32 np, const Mat43 *pal, u32 npal)
{
    vfx_dl_model(dl, mgpu, parts, np, pal, npal, NULL);
    if (!dl->nop || dl->op[dl->nop - 1].kind != VFX_OP_MODEL) return;
    VfxOp *o = &dl->op[dl->nop - 1];
    o->mflags |= VFX_MODEL_NO_ZBIAS;
    o->mflags |= VFX_MODEL_FIGHTER_LIGHT, o->game = SM_GAME_BRAWL;
}

// The screen-copy pass of an effect model draw that samples "FB" (the Falcon Punch's eagle: copy x (255, 96, 64) + its fire; Nayru's Love's
// crystal: (C0 + copy x C1 + sphere map x vertex colour) x 2), blended as its material says (source alpha, 1 - source alpha). Its colour is
// copy x coef + rest: this pass draws the copy's term (the scene behind tinted by coef, the vertex alpha's share of it), and the model's upload,
// with the copy's texels black and blended additively, adds a x rest: together the material's blend, dst (1 - a) + a (copy x coef + rest).
// The copy's lookup is moved by the material's indirect stage (its texture at its own coordinates, its matrix in texels of the copy:
// BrawlMdlDraw.ind_map / ind_m), as the game's heat warp: the eagle's matrix moves it by up to 128 texels each way, so it shows the
// scene around it (the lit floor: a bright red-orange through its tint) rather than the dark backdrop behind it. The game's copy is
// the whole frame (640 x 480 texels) after scene layer 3, before the effect models' layer 4 (gfSceneRoot::renderXlu, gfCopyEFBMgr:
// claim brawl.fx.efb-copy); ours is the frame drawn so far when the op is reached. ref: GX TEV / indirect (the materials' BP words,
// SM_MDL_TEVDBG); claims brawl.fx.model-fb, brawl.fx.model-fb-warp
static void fb_pass(BrawlVfx *b, BvModel *m, u32 i, f32 frame, const Mat43 *pal, VfxDrawList *dl)
{
    if (!b->gpu.tex_create) return;
    if (!b->white_tex) {
        u8 white[4 * 4 * 4];
        memset(white, 255, sizeof white);
        b->white_tex = b->gpu.tex_create(b->gpu.user, white, 4, 4, false);
        if (!b->white_tex) return;
    }
    RmDraw tm;
    if (!brawl_mdl_material_at(&m->md, &m->rm, m->tl, i, frame, &tm)) return;
    const int slot = m->fbmap[i] - 1;
    // The coefficient is measured with a dim copy (1/8): the stages clamp, and a full-white copy saturates them. Nayru's crystal is
    // (C0 + copy x C1) x 2 with C1 = (64, 112, 255): the copy's blue gain is 2, but copy = 1 clamps the first stage at 1, which read it as
    // 0.81 and drew the crystal a pale grey-green where the game's is deep blue (the scene behind is dark, well inside the linear range)
    const f32 kProbe = 0.125F;
    f32 w1[4], w0[4], a0[4], wp[4];
    tev_eval(&tm, slot, 1.0F, 1.0F, w1);
    tev_eval(&tm, slot, kProbe, 1.0F, wp);
    tev_eval(&tm, slot, 0.0F, 1.0F, w0);
    tev_eval(&tm, slot, 1.0F, 0.0F, a0);
    f32 coef[3], gain = 1.0F;
    for (int c = 0; c < 3; c++) {
        coef[c] = (wp[c] - w0[c]) / kProbe;
        if (coef[c] < 0.0F) coef[c] = 0.0F;
        if (coef[c] > gain) gain = coef[c];
    }
    if (SM_ENV_ONCE("SM_FBPASS_LOG")) fprintf(stderr, "fbpass: %s draw %u frame %.0f coef %.3f %.3f %.3f alpha %.3f..%.3f\n", m->md.draw[i].mat_name, i, (double)frame, (double)coef[0], (double)coef[1], (double)coef[2], (double)a0[3], (double)w1[3]);
    if (coef[0] + coef[1] + coef[2] < 1.0F / 255.0F) return;
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ALPHA, st.flags = VFX_FB | VFX_ZTEST, st.tex = 0, st.tex2 = st.tex3 = b->white_tex, st.fb_k = 0.0F;
    if (gain > 1.0F) st.eft_k[3] = gain;   // (the copy's coefficient may pass 1: Nayru's crystal doubles it)
    // the warp: its texture (made once per model texture), its coordinates per vertex below
    const BrawlMdlDraw *md = &m->md.draw[i];
    const int ws = md->ind_map ? md->ind_map - 1 : -1;
    const s32 wtex = ws >= 0 ? tm.tex[ws] : -1;
    if (wtex >= 0 && (u32)wtex < m->rm.nt && m->rm.t[wtex].rgba) {
        if (!m->vtex) m->vtex = calloc(m->rm.nt, sizeof *m->vtex);
        if (m->vtex && !m->vtex[wtex]) m->vtex[wtex] = b->gpu.tex_create(b->gpu.user, m->rm.t[wtex].rgba, m->rm.t[wtex].w, m->rm.t[wtex].h, false);
        if (m->vtex && m->vtex[wtex]) {
            st.tex3 = m->vtex[wtex];
            if (tm.wrap[ws][0] == RM_WRAP_REPEAT && tm.wrap[ws][1] == RM_WRAP_REPEAT) st.flags |= VFX_REPEAT;
            // texels of the copy (640 x 480, the render mode's frame) to screen fractions; the third component (the texel's green) is not read
            // (its column is zero in the files' materials that use this)
            st.fb_m[0] = md->ind_m[0] / 640.0F, st.fb_m[1] = md->ind_m[1] / 640.0F, st.fb_m[2] = md->ind_m[3] / 480.0F, st.fb_m[3] = md->ind_m[4] / 480.0F;
        }
    }
    const bool warp = st.fb_m[0] != 0.0F || st.fb_m[1] != 0.0F || st.fb_m[2] != 0.0F || st.fb_m[3] != 0.0F;
    // the mask: another map whose texture alpha multiplies the program's alpha (a stage's alpha mix(0, x, TEXA) of a map other than the copy and
    // the warp): the Aura Sphere's 'ind' draw, alpha = the copy's alpha x the vertex alpha (stage 3) x ptc_lucario_ind's alpha (stage 4), a soft
    // round glow. Without it the copy's tint covered the model's whole square: a hard disc twice the game's glow (PB-B-FX-D). claim brawl.lucario.ball-glow
    int ms = -1;
    for (u32 s = 0; s < tm.nstages && s < RM_STAGES && ms < 0; s++) {
        const RmStage *sg = &tm.stage[s];
        if (sg->map >= 0 && sg->map != slot && sg->map != ws && sg->ain[0] == RM_IN_ZERO && sg->ain[2] == RM_IN_TEXA && sg->ain[3] == RM_IN_ZERO) ms = sg->map;
    }
    const s32 mtex = ms >= 0 ? tm.tex[ms] : -1;
    bool mask = false;
    if (mtex >= 0 && (u32)mtex < m->rm.nt && m->rm.t[mtex].rgba) {
        if (!m->vtex) m->vtex = calloc(m->rm.nt, sizeof *m->vtex);
        if (m->vtex && !m->vtex[mtex]) m->vtex[mtex] = b->gpu.tex_create(b->gpu.user, m->rm.t[mtex].rgba, m->rm.t[mtex].w, m->rm.t[mtex].h, false);
        if (m->vtex && m->vtex[mtex]) {
            st.tex2 = m->vtex[mtex], mask = true;
            if (tm.wrap[ms][0] == RM_WRAP_REPEAT && tm.wrap[ms][1] == RM_WRAP_REPEAT) st.flags |= VFX_REPEAT;
            else st.flags &= ~(u32)VFX_REPEAT;
        }
    }
    const RmPart *pt = &m->rm.p[m->part[i]];
    for (u32 k = 0; k < pt->ndraws; k++) {
        const RmDraw *rd = &m->rm.d[pt->first_draw + k];
        if (!rd->count) continue;
        VfxVert *v = vfx_dl_tris(dl, &st, rd->count);
        if (!v) return;
        for (u32 q = 0; q < rd->count; q++) {
            const RmVertex *rv = &m->rm.v[rd->first + q];
            const Mat43 *mx = &pal[rv->bone < m->md.skin.nslots ? rv->bone : 0];
            for (int c = 0; c < 3; c++) v[q].pos[c] = rv->pos[0] * mx->m[0][c] + rv->pos[1] * mx->m[1][c] + rv->pos[2] * mx->m[2][c] + mx->m[3][c];
            v[q].uv[0] = v[q].uv[1] = v[q].uv2[0] = v[q].uv2[1] = v[q].uv3[0] = v[q].uv3[1] = 0.5F;
            if (warp) {   // the warp texture's coordinates: the vertex's UV set through the map's matrix (its SRT0 scroll)
                const u8 tg = tm.texgen[ws];
                const f32 *uv = tg == RM_TG_UV1 ? rv->uv1 : tg == RM_TG_UV2 ? rv->uv2 : tg == RM_TG_UV3 ? rv->uv3 : rv->uv0;
                const f32 *k = tm.texmtx[ws];
                v[q].uv3[0] = k[0] * uv[0] + k[1] * uv[1] + k[2], v[q].uv3[1] = k[3] * uv[0] + k[4] * uv[1] + k[5];
            }
            if (mask) {   // the mask's coordinates, the same way
                const u8 tg = tm.texgen[ms];
                const f32 *uv = tg == RM_TG_UV1 ? rv->uv1 : tg == RM_TG_UV2 ? rv->uv2 : tg == RM_TG_UV3 ? rv->uv3 : rv->uv0;
                const f32 *k = tm.texmtx[ms];
                v[q].uv2[0] = k[0] * uv[0] + k[1] * uv[1] + k[2], v[q].uv2[1] = k[3] * uv[0] + k[4] * uv[1] + k[5];
            }
            // the alpha: the program's with this vertex's channel 0 (the vertex colour where the material reads it)
            const f32 ra = tm.chan == RM_CHAN_VTX || tm.chan == RM_CHAN_LIT_VTX ? rv->color[3] / 255.0F : 1.0F;
            f32 a = a0[3] + (w1[3] - a0[3]) * ra;
            a = a < 0.0F ? 0.0F : a > 1.0F ? 1.0F : a;
            for (int c = 0; c < 3; c++) v[q].prim[c] = (u8)(coef[c] / gain * 255.0F + 0.5F), v[q].env[c] = 0;
            v[q].prim[3] = v[q].env[3] = (u8)(a * 255.0F + 0.5F);
        }
        // the draw's culling, as its upload has it: a culled triangle is collapsed to a point. Wolf's Reflector arcs (refB: (C0..C1 by the texture) x
        // (1 + copy), back faces culled) drew their culled half as the copy x purple, dark red rims the game does not show
        const u32 cull = rd->flags & (RM_CULL_BACK | RM_CULL_FRONT);
        for (u32 q = 0; cull && q + 2 < rd->count; q += 3) {
            f32 e1[3], e2[3], n[3], to[3];
            for (int c = 0; c < 3; c++) e1[c] = v[q + 1].pos[c] - v[q].pos[c], e2[c] = v[q + 2].pos[c] - v[q].pos[c], to[c] = b->cam[c][3] - v[q].pos[c];
            n[0] = e1[1] * e2[2] - e1[2] * e2[1], n[1] = e1[2] * e2[0] - e1[0] * e2[2], n[2] = e1[0] * e2[1] - e1[1] * e2[0];
            const bool front = n[0] * to[0] + n[1] * to[1] + n[2] * to[2] < 0.0F;   // (GX: a front face winds clockwise on the screen)
            if ((front && (cull & RM_CULL_FRONT)) || (!front && (cull & RM_CULL_BACK)))
                for (int c = 0; c < 3; c++) v[q + 1].pos[c] = v[q + 2].pos[c] = v[q].pos[c];
        }
    }
}

// The model's frame as draw_model shows it on this tick (its animation one tick late, looping while it runs on).
static f32 model_frame(const BvInst *in)
{
    const BvModel *m = in->model;
    u32 mf = in->mframe > 0 ? in->mframe - 1 : 0;
    f32 frame = (f32)mf;
    if (model_runs_on(in) && m->frames > 1) frame = (f32)(mf % (m->loops && m->loop_frames > 1 ? m->loop_frames : m->frames));
    return frame;
}

// The emitters on a model effect's own nodes (the RE3D rows other than TopN: the Falcon Punch eagle's five PtcCaptainFPFlare on EffN_1..EffN_5, the bright
// red glow and the wisps around it): each follows its node as the model's animation poses it, starts on the model frame its row names (the eagle's 52,
// the frame its nodes show) and stops (its particles living on: the slot's tail) when the model's life ends. claim brawl.fx.re3d-nodes
static void node_fx_step(BrawlVfx *b, BvInst *in)
{
    if (!in->nnfx) return;
    BvModel *m = in->model;
    const bool alive = m && in->mframe <= in->mlife + 1;
    f32 root[3][4];
    const bool placed = alive && inst_root(b, in, root);
    static Mat43 pose[SM_MAX_BONES];
    const u32 nb = m ? m->md.nbones : 0;
    const f32 frame = m ? model_frame(in) : 0.0F;
    if (placed && nb <= SM_MAX_BONES && m->clip) brawl_skel_pose_clip(&m->sk, m->clip, frame, -1, false, NULL, pose);
    for (u32 k = 0; k < in->nnfx; k++) {
        const u32 bone = (u32)in->nbone[k];
        if (in->nstate[k] == 0 && frame < (f32)in->nstart[k] && alive) continue;
        const bool show = placed && nb <= SM_MAX_BONES && bone < nb;
        if (!show) {
            if (in->nstate[k] == 1) bp_kill(b->bp, in->nfx[k], false), in->nstate[k] = 2;
            continue;
        }
        f32 w[3][4], local[3][4];
        if (m->clip) mt_from_mat43(local, &pose[bone]);
        else memcpy(local, m->md.bone[bone].bind.m, sizeof local);
        mt_mul(w, root, local);
        if (in->nstate[k] == 0) {
            in->nfx[k] = bp_spawn(b->bp, in->nfile, in->nem[k], w, (in->gid * 2654435761u) ^ (k + 1), 0);
            in->nstate[k] = in->nfx[k] >= 0 ? 1 : 2;
        } else if (in->nstate[k] == 1) {
            bp_set_root(b->bp, in->nfx[k], w);
        }
    }
}

static void draw_model(BrawlVfx *b, BvInst *in, VfxDrawList *dl)
{
    BvModel *m = in->model;
    static Mat43 pose[SM_MAX_BONES], pal[RM_MAX_BONES];
    static RmMtx34 world[SM_MAX_BONES];
    static u32 parts[1024];
    u32 nb = m->md.nbones, nd = m->md.ndraws;
    if (nb > SM_MAX_BONES || nd > 1024 || m->md.skin.nslots > RM_MAX_BONES) return;
    f32 root[3][4];
    if (!inst_root(b, in, root)) return;   // (its article has no place yet: not drawn at the origin)
    // the game's model effect runs its animation one tick late (frame 0 is shown for two ticks: the Reflector's pulse, probe frames of wolf_reflect_hold;
    // the same tick the slot's life is one longer than the animation, claim brawl.fx.model-frame-lag)
    u32 mf = in->mframe > 0 ? in->mframe - 1 : 0;
    f32 frame = (f32)mf;
    if (model_runs_on(in) && m->frames > 1) frame = (f32)(mf % (m->loops && m->loop_frames > 1 ? m->loop_frames : m->frames));   // (it loops while the action lasts)
    if (m->clip) {
        brawl_skel_pose_clip(&m->sk, m->clip, frame, -1, false, NULL, pose);
        for (u32 i = 0; i < nb; i++) {
            f32 w34[3][4];
            mt_from_mat43(w34, &pose[i]);
            mt_mul(world[i].m, root, w34);
        }
    } else {
        for (u32 i = 0; i < nb; i++) mt_mul(world[i].m, root, m->md.bone[i].bind.m);
    }
    brawl_mdl_billboard(&m->md, world, nb, b->view, b->cam);   // (its billboard nodes face the camera)
    if (SM_ENV_ONCE("SM_FXPOSE") && (m->frames <= 24))
        for (u32 i = 0; i < nb; i++) {
            const f32(*w)[4] = world[i].m;
            fprintf(stderr, "fxpose: %s frame %.1f bone %u bb %u x %.2f %.2f %.2f y %.2f %.2f %.2f scale %.2f %.2f %.2f pos %.2f %.2f %.2f\n", m->md.draw[0].mat_name, (double)frame, i, m->md.bone[i].bbmode,
                    (double)w[0][0], (double)w[1][0], (double)w[2][0], (double)w[0][1], (double)w[1][1], (double)w[2][1],
                    (double)sqrtf(w[0][0] * w[0][0] + w[1][0] * w[1][0] + w[2][0] * w[2][0]), (double)sqrtf(w[0][1] * w[0][1] + w[1][1] * w[1][1] + w[2][1] * w[2][1]),
                    (double)sqrtf(w[0][2] * w[0][2] + w[1][2] * w[1][2] + w[2][2] * w[2][2]), (double)w[0][3], (double)w[1][3], (double)w[2][3]);
        }
    brawl_mdl_palette(&m->md, world, pal);
    if (m->nclr_v > 1) {   // the colour variant (see clr_var)
        u32 v = in->clr_var < m->nclr_v ? in->clr_var : 0;
        m->md.clr0 = m->clr_v[v], m->md.clr_size = m->clr_vsz[v];
    }
    if (b->gpu.model_part_material)
        for (u32 k = 0; k < m->nanim; k++) {
            RmDraw tmpl;
            u32 d = m->anim_draw[k];
            if ((s32)m->part[d] >= 0 && brawl_mdl_material_at(&m->md, &m->rm, m->tl, d, frame, &tmpl)) {
                // (the screen copy's pass blended first: fb_pass)
                if (m->fbmap && m->fbmap[d]) tmpl.blend_dst = RM_BF_ONE;
                b->gpu.model_part_material(b->gpu.user, in->mgpu, m->part[d], &tmpl);
            }
        }
    u32 np = 0;
    // ref: ogws g3d_resanmvis: the VIS0 sets each animated node's visibility per frame (HitCut shows one star/line part group at a time)
    static u8 vis[SM_MAX_BONES];
    memcpy(vis, m->vis_rest, nb);
    if (m->vis0 && !SM_ENV_ONCE("SM_NO_VIS0")) brawl_mdl_vis0_apply(&m->bres, m->vis0, m->vis0_size, &m->md, frame, vis);
    for (u32 i = 0; i < nd; i++) {
        if ((s32)m->part[i] < 0) continue;
        if (m->vis[i] < nb && !vis[m->vis[i]]) continue;
        // the shield's "main" draw: texture shieldA warped by an indirect stage (map 1 = shieldC), the game's concentric ripple lines. Unwarped it is a broad purple
        // band (additive, vertex colour 0 at the rim and the apex): a magenta wash the game's bubble does not show (its interior is the dark genzan disc under the
        // red-white Highlight). Not drawn until indirect stages exist. claim brawl.fx.shield-layers
        if (m->shield && !strcmp(m->md.draw[i].mat_name, "main")) continue;
        if (m->psim && !strcmp(m->md.draw[i].mat_name, "ind")) continue;   // (the indirect texture's source: drawn, it is a grey burst the game does not show)
        if (SM_ENV_ONCE("SM_FXDRAW_SKIP") && ((u32)atoi(SM_ENV_ONCE("SM_FXDRAW_SKIP")) >> i & 1)) continue;   // dev: hide draw i of every effect model
        if (m->fbmap && m->fbmap[i] && !SM_ENV_ONCE("SM_NO_FBPASS")) {
            // in the draw order: the parts before it first, so a draw listed later covers it (the Aura Sphere's glow, draw 0, lies under its dark
            // core, draw 2; drawn before every part, the core showed through dark. The game draws a model's xlu draws in its list's order)
            if (np) bv_dl_model(dl, in->mgpu, parts, np, pal, m->md.skin.nslots), np = 0;
            fb_pass(b, m, i, frame, pal, dl);
        }
        parts[np++] = m->part[i];
    }
    if (np) bv_dl_model(dl, in->mgpu, parts, np, pal, m->md.skin.nslots);
}

static void v_draw(void *self, const World *w, const VfxView *view, VfxDrawList *dl)
{
    BrawlVfx *b = self;
    (void)w;
    memcpy(b->cam, view->inv_view, sizeof b->cam);
    memcpy(b->view, view->view, sizeof b->view);
    // ref: gfSceneRoot::renderXlu (0x8000E214) draws each scene layer's ScnRoot (DrawOpaAndXlu), then efManager::render on layers 0 / 4 / 7: the
    // effect models (ecMgr's ScnGroup, layer 4) come before the particles of the same layer (efManager::render 1). So the particles are drawn over
    // the models, the Falcon Punch eagle's own node emitters (its red glow) over its dark fire, and a model's screen copy holds no particle. The
    // models that read the copy after the others (ours copies the frame at the first FB op). claim brawl.fx.model-order
    for (int pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < BV_INST; i++)
            if (b->inst[i].used && b->inst[i].model && b->inst[i].mgpu && (b->inst[i].model->fbany != 0) == (pass == 1) &&
                (b->inst[i].mframe <= b->inst[i].mlife || model_runs_on(&b->inst[i])))   // (a model whose animation has run out is gone while its particles live on: Ike's Eruption fire)
                draw_model(b, &b->inst[i], dl);
    if (bp_live(b->bp)) bp_draw(b->bp, view, dl, tex_gpu, b);
    traces_draw(b, dl);
}

static u32 v_live(void *self) { return bp_particles(((BrawlVfx *)self)->bp); }

static void v_destroy(void *self)
{
    BrawlVfx *b = self;
    for (u32 k = 0; k < BV_PROPS; k++)
        if (b->prop[k]) brawl_article_model_free(b->prop[k]), free(b->prop[k]);
    for (s32 i = 0; i < BV_FILES; i++) {
        if (!b->file[i]) continue;
        if (b->gpu.tex_destroy)
            for (u32 t = 0; t < b->file[i]->ntex; t++)
                if (b->file[i]->tex[t].gpu) b->gpu.tex_destroy(b->gpu.user, b->file[i]->tex[t].gpu);
        brf_free(b->file[i]);
    }
    for (u32 i = 0; i < BV_INST; i++)
        if (b->inst[i].used) inst_end(b, &b->inst[i], true, "destroy");
    if (b->gpu.tex_destroy)
        for (u32 i = 0; i < BV_TRTEX; i++)
            if (b->trtex[i].gpu) b->gpu.tex_destroy(b->gpu.user, b->trtex[i].gpu);
    if (b->gpu.tex_destroy && b->white_tex) b->gpu.tex_destroy(b->gpu.user, b->white_tex);
    for (s32 i = 0; i < BV_FILES; i++) {
        for (u32 k = 0; k < BV_MODELS; k++) model_free(b, b->model[i][k]);
        if (b->arc[i].have) brawl_arc_free(&b->arc[i].arc);
    }
    bp_destroy(b->bp);
    free(b);
}

// SM_FXLIFE_LOG=1: the instances' starts and ends on stderr (the app's counterpart of brawlsim --fx-life-out; `step` counts the adapter's steps)
static void trace_stderr(void *user, const BrawlVfxTraceRow *r)
{
    const BrawlVfx *b = user;
    if (r->pts) return;
    fprintf(stderr, "fxlife: step %u %s gid %08x ent %d age %u %s ptcl %d model %d (%u/%u) world %d follow %d\n", b->nsteps, r->what, r->gid, r->ent, r->age, r->why,
            r->ptcl_alive, r->model, r->mframe, r->mlife, r->world, r->follow);
}

BrawlVfx *brawl_vfx_create(const BrawlVfxSetup *st, const VfxGpu *gpu)
{
    if (!brawl_fs()) return NULL;
    BrawlVfx *b = calloc(1, sizeof *b);
    b->bp = bp_create();
    if (gpu) b->gpu = *gpu;
    for (int i = 0; i < 3; i++) b->cam[i][i] = 1.0F;
    if (SM_ENV_ONCE("SM_FXLIFE_LOG")) b->trace = trace_stderr, b->trace_user = b;
    BrfFile *common = file_get(b, 0);
    for (s32 i = 0; st && i < st->nfighters; i++) brf_link(file_get(b, st->fighter_kinds[i] + 1), common);
    return b;
}

VfxGame brawl_vfx_game(BrawlVfx *b)
{
    VfxGame g;
    memset(&g, 0, sizeof g);
    g.self = b;
    g.want = v_want;
    g.same = v_same;
    g.spawn = v_spawn;
    g.cancel = v_cancel;
    g.step = v_step;
    g.draw = v_draw;
    g.destroy = v_destroy;
    g.live = v_live;
    g.body_shake = v_body_shake;
    g.overlay = v_overlay;
    g.camera_shake = v_camera_shake;
    return g;
}

BrawlVfxStats brawl_vfx_stats(const BrawlVfx *b) { return b->st; }

void brawl_vfx_set_trace(BrawlVfx *b, BrawlVfxTraceFn fn, void *user)
{
    b->trace = fn, b->trace_user = user;
}

void brawl_vfx_trace_live(BrawlVfx *b)
{
    for (u32 i = 0; i < BV_INST; i++)
        if (b->inst[i].used) trace_row(b, &b->inst[i], "alive", "");
}

// --- the asset browser's replay (brawl_vfx.h brawl_vfx_play) ---------------------------------------------------------------

// The bank in BV_SLOT_PATH dropped (another one is asked for): its instances, textures, models and archive.
static void path_slot_drop(BrawlVfx *b)
{
    const s32 k = BV_SLOT_PATH;
    for (u32 i = 0; i < BV_INST; i++)
        if (b->inst[i].used && b->inst[i].gid >> 16 == (u32)k) inst_end(b, &b->inst[i], true, "destroy");
    if (b->file[k]) {
        if (b->gpu.tex_destroy)
            for (u32 t = 0; t < b->file[k]->ntex; t++)
                if (b->file[k]->tex[t].gpu) b->gpu.tex_destroy(b->gpu.user, b->file[k]->tex[t].gpu);
        brf_free(b->file[k]);
    }
    for (u32 m = 0; m < BV_MODELS; m++) model_free(b, b->model[k][m]), b->model[k][m] = NULL;
    if (b->arc[k].have) brawl_arc_free(&b->arc[k].arc);
    b->arc[k].have = false;
    b->file[k] = NULL;
    b->tried[k] = b->linked[k] = false;
}

void brawl_vfx_reset(BrawlVfx *b)
{
    for (u32 i = 0; i < BV_INST; i++)
        if (b->inst[i].used) inst_end(b, &b->inst[i], true, "destroy");
    memset(b->ghost, 0, sizeof b->ghost);
    memset(b->tr, 0, sizeof b->tr);   // (the trails, puffs, flashes and waiting entrance effects too)
    memset(b->trail, 0, sizeof b->trail);
    memset(b->flash, 0, sizeof b->flash);
    memset(b->body, 0, sizeof b->body);
    memset(b->shake, 0, sizeof b->shake);
    bp_destroy(b->bp);
    b->bp = bp_create();   // (its random stream back at its start: a replay is the same every time)
    b->nsteps = 0;
    b->pup_status = 0, b->pup_seq = 0, b->pup_tick = 0;
}

void brawl_vfx_puppet(BrawlVfx *b, const BrawlVfxPuppet *p)
{
    if (!p || !p->node || !p->nnodes) {
        b->pup = false;
        return;
    }
    b->pup = true;
    b->pup_kind = p->kind;
    b->pup_n = p->nnodes < SM_MAX_BONES ? p->nnodes : SM_MAX_BONES;
    memcpy(b->pup_node, p->node, sizeof b->pup_node[0] * b->pup_n);
}

bool brawl_vfx_puppet_event(BrawlVfx *b, u32 kind, const u32 *args, u32 nargs)
{
    if (!b->pup || !args || nargs < 2) return false;
    if (b->pup_tick != b->nsteps) b->pup_tick = b->nsteps, b->pup_seq = 0;
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = 1, fi.confirmed = 1, fi.final = 1;
    fi.tick = b->nsteps;
    fi.ev.tick = b->nsteps, fi.ev.entity = BRAWL_VFX_PUPPET, fi.ev.seq = b->pup_seq++, fi.ev.game = SM_GAME_BRAWL, fi.ev.kind = kind;
    fi.ev.nargs = nargs < SM_EVENT_ARGS ? nargs : SM_EVENT_ARGS;
    memcpy(fi.ev.args, args, sizeof(u32) * fi.ev.nargs);
    if (!v_want(b, &fi.ev)) return false;
    v_spawn(b, &fi, NULL, 0);
    return true;
}

void brawl_vfx_puppet_change(BrawlVfx *b) { b->pup_status++; }

void brawl_vfx_set_view(BrawlVfx *b, const VfxView *view)
{
    memcpy(b->cam, view->inv_view, sizeof b->cam);
    memcpy(b->view, view->view, sizeof b->view);
}

bool brawl_vfx_play(BrawlVfx *b, s32 file, const char *path, u32 idx, const f32 pos[3], const VfxView *view)
{
    if (file < 0) {
        if (!path || strlen(path) >= sizeof b->path) return false;
        if (strcmp(path, b->path)) {
            path_slot_drop(b);
            snprintf(b->path, sizeof b->path, "%s", path);
        }
        file = BV_SLOT_PATH;
    }
    if (view) memcpy(b->cam, view->inv_view, sizeof b->cam), memcpy(b->view, view->view, sizeof b->view);
    BrfFile *f = file_get(b, file);
    if (!f || idx >= f->nefls) return false;
    BvInst t;
    memset(&t, 0, sizeof t);
    t.fx = -1;
    t.ent = -1;
    t.bone = -1;
    t.status = -1;
    t.world = true;   // placed in the world at pos with no owner, as a hit's spark is
    t.scale = 1.0F;
    memcpy(t.pos, pos, sizeof t.pos);
    t.gid = (u32)vfx_slot(file) << 16 | idx;
    u32 before = b->st.started;
    start_inst(b, f, file, idx, &t, 0x9E3779B9u ^ (idx * 2654435761u), 0);
    return b->st.started != before;
}

void brawl_vfx_live(const BrawlVfx *b, u32 *particles, u32 *instances, u32 *models)
{
    u32 ni = 0, nm = 0;
    for (u32 i = 0; i < BV_INST; i++)
        if (b->inst[i].used) ni++, nm += b->inst[i].model && b->inst[i].mgpu && (b->inst[i].mframe <= b->inst[i].mlife || model_runs_on(&b->inst[i]));
    if (particles) *particles = bp_particles(b->bp);
    if (instances) *instances = ni;
    if (models) *models = nm;
}
