// melee_hsd.h — HSD scene objects (sysdolphin JObj/DObj/MObj/TObj/PObj) from a loaded .dat into
// the shared render model (engine/render/rmodel.h). Render-side only (library meleerender): the sim
// never links it, and nothing here is sim state.
//
// What an HSD model is (ref: melee src/sysdolphin/baselib):
//   - a joint tree (HSD_Joint, jobj.c:JObjLoadJointSub), walked depth first, children of an
//     INSTANCE joint skipped: the order ftParts_SetupParts numbers a fighter's joints in, so joint
//     indices here equal the sim's (melee_game.c load_skeleton);
//   - each joint's DObj list (dobj.c), each DObj one material (MObj) and a list of PObjs;
//   - a PObj (pobj.c) is a GX display list over indexed vertex arrays, and one of three kinds:
//     SKIN (rigid to its joint, or with u.jobj two matrices: PNMTX0 the joint, PNMTX1 u.jobj),
//     SHAPEANIM (rigid; the base shape is imported, blend shapes are not), ENVELOPE (each vertex's
//     PNMTXIDX picks one of up to ten envelopes, weighted joint lists).
// Envelopes are imported as weighted palette slots (RmSkin), exactly as SetupEnvelopeModelMtx
// builds them: one joint with weight 1 is that joint's matrix (times its inverse bind matrix
// unless the DObj's joint is the skeleton root), several are the weighted sum of each joint's
// matrix times its inverse bind matrix. The `right` factor of _HSD_mkEnvelopeModelNodeMtx (for a
// DObj below the skeleton root) is taken at rest and baked into the vertices.
//
// Materials: MObjMakeTExp (mobj.c) and TObjMakeTExp (tobj.c) build a TEV expression from the
// render mode, the material colours and each TObj's colour/alpha map operation and light map;
// the importer builds the same expression as an RmStage program, one stage per TEV node
// (HSD_TExpCompile's register allocation and stage merging are not reproduced: the stage program
// can read any earlier stage). Render mode and PEDesc give blending, depth and alpha compare
// (state.c:HSD_SetupPEMode); the colour channel follows HSD_SetupChannelMode. A material
// animation (HSD_MatAnimJoint tree parallel to the joints) is evaluated at a fixed frame: image
// and palette swaps, UV transforms, blend factors and material colours.
#pragma once
#include <stdio.h>

#include "rmodel.h"
#include "sm_anim.h"
#include "sm_data.h"

// A joint tree at rest.
typedef struct HsdTree {
    u32 n;
    DataAddr *desc;        // HSD_Joint
    s16 *parent;
    u32 *flags;            // HSD_Joint.flags (JOBJ_*)
    Vec3 *t, *r, *s;       // rest SRT (hsd_tree_animate may move it)
    RmMtx34 *ib;           // inverse bind matrix (HSD_Joint.mtx), identity if none
    u8 *has_ib;
    RmMtx34 *world;        // world matrices at the current SRT (hsd_tree_world)
} HsdTree;

bool hsd_tree_load(const DataArena *a, DataAddr root, HsdTree *t);
void hsd_tree_free(HsdTree *t);
s32 hsd_tree_find(const HsdTree *t, DataAddr desc);
// World matrices from the tree's SRT (HSD_JObjMakeMatrix: the sim's mskel_world_mtx arithmetic).
void hsd_tree_world(HsdTree *t);
// Set the SRT from an HSD_AnimJoint tree (parallel to the joints) at `frame`: joints and channels
// without a track keep their rest values. Then call hsd_tree_world.
void hsd_tree_animate(const DataArena *a, HsdTree *t, DataAddr animjoint, f32 frame);

#define MELEE_POINT_SIZE_DEFAULT 6   // 1 pixel

void hsd_points_size(RmModel *rm, u32 first_draw, u32 gx_size);

typedef struct HsdStats {
    u32 dobjs, pobjs, verts, tris;
    u32 pobj_env, pobj_rigid, pobj_shared, pobj_shape;
    u32 env_baked_right;   // envelope PObjs below the skeleton root (the `right` factor at rest)
    u32 max_infl;          // most joints in one envelope
    u32 tobjs, tobj_dropped, tobj_bump, tobj_shadow;
    u32 point_prims, line_prims;   // GX_POINTS runs drawn (as squares), GX_LINES / LINESTRIP runs (not drawn)
    u32 bad_prims, bad_attrs, bad_images, stage_overflow, pe_approx;
} HsdStats;

// A model: its joint tree, DObjs in the global depth-first order (a fighter's dobj_list order,
// ftparts.c:ftParts_SetupParts) and the palette slots its vertices use.
typedef struct HsdModel {
    const DataArena *a;
    HsdTree tree;
    u32 ndobj;
    DataAddr *dobj;        // HSD_DObjDesc
    s16 *djoint;           // owning joint
    DataAddr *dmatanim;    // its HSD_MatAnim (0 none)
    u32 *dtobj0;           // global index of its first TObj (ftParts_80075240's numbering)
    u32 ntobj;
    RmSkin skin;           // palette slots (rm_skin_palette with the joints' world matrices)
    HsdStats st;
    bool dif_override;     // every material's diffuse colour replaced by dif (ftMaterial_800BFB4C)
    const u8 *dif_only;    // non-NULL (ndobj flags): the override applies to the flagged DObjs only (Kirby's Game & Watch
                           // hat: ftKb_SpecialN_800F1420 colours the outline lookup's DObjs)
    u8 dif[4];
    DataAddr blank_image;  // an image the game replaces with a render target at run time: drawn black
    DataAddr target_image; // an image the renderer replaces with a render target (Fountain's reflection)
    s32 target_tex;        // its texture's RmModel index once imported (-1 none)
} HsdModel;

// Walk a joint tree and its DObjs. matanim_root: an HSD_MatAnimJoint tree parallel to the
// joints (0: none).
bool hsd_model_open(HsdModel *m, const DataArena *a, DataAddr joint_root, DataAddr matanim_root);
void hsd_model_close(HsdModel *m);
// Import DObj i into a new part of rm, its material animated to `frame`; tobj_frame (indexed by
// global TObj number, NULL = none) overrides the frame per TObj where >= 0. Returns the part, or
// -1 when the DObj draws nothing.
s32 hsd_model_dobj(HsdModel *m, u32 i, RmModel *rm, f32 frame, const f32 *tobj_frame);
// Joint world matrices -> palette (rm_skin_palette); pal must hold m->skin.nslots entries.
void hsd_model_palette(const HsdModel *m, const RmMtx34 *world, struct Mat43 *pal);
// A joint's billboard (JObj flags & 0xE00: 0x200 BILLBOARD, 0x400 VBILLBOARD, 0x800 RBILLBOARD) on its world matrix; view / inv_view
// are 3x4 world->eye and eye->world.
void hsd_billboard(const f32 view[3][4], const f32 inv_view[3][4], u32 mode, RmMtx34 *m);

// --- animation (render side) ---
// A model's animation sets compiled for evaluation every frame: each set is an HSD_AnimJoint tree
// (joint SRT and visibility: NODE / BRANCH tracks) and an HSD_MatAnimJoint tree (material colours
// and alpha, PE refs; per TObj: image and TLUT swaps, UV scale/rotate/translate, blending, TEV
// constants), walked in step with the joints and DObjs as HSD_JObjAddAnimAll does. A caller says
// per joint which set plays from when (HsdAnimSlot: the game's HSD_JObjAddAnimAll / ReqAnim /
// SetRate / loop flag calls, e.g. grAnime_801C8138 on a whole map GObj or grAnime_801C7FF8 on a
// subtree) and gets the pose and the animated materials at any clock value: a pure function of the
// clock, so presentation derived from the match tick stays rollback-safe with no state of its own.
// Not reproduced: PATH tracks (spline joints), shape animation (blend shapes), RObj tracks, and
// a new animation inheriting what an old one left in channels it doesn't animate (a joint without
// a track in the playing set shows its rest value).
typedef struct HsdAnimLib HsdAnimLib;
// Compile nsets sets (animjoint[k], matanimjoint[k]; 0 none) of the model rooted at joint_root.
// loop[k] (may be NULL) nonzero forces AOBJ_LOOP on set k (map_head GObj +0x28). Every image a
// texture animation can show is decoded into rm here, so the model's arena must be alive and rm not
// uploaded yet. The lib keeps no pointer into the arena: its callers free it after.
HsdAnimLib *hsd_anim_compile(HsdModel *m, RmModel *rm, DataAddr joint_root, const DataAddr *animjoint,
                             const DataAddr *matanimjoint, const u8 *loop, u32 nsets);
void hsd_anim_free(HsdAnimLib *l);
// Per set: its AObjs (joint / material / texture) and their tracks by type, for inspection tools.
void hsd_anim_describe(const HsdAnimLib *l, const HsdModel *m, FILE *o);
// Joints in a joint's subtree, itself included (depth-first order: joint .. joint + n - 1).
u32 hsd_anim_subtree(const HsdAnimLib *l, u32 joint);
// The end frame (-1: none) / loop flag of the first AObj in a joint's subtree in `set` (mask 1:
// joint animations, 2: material animations), as grAnime_801C8318 finds it.
f32 hsd_anim_end(const HsdAnimLib *l, const HsdModel *m, u32 set, u32 joint, u32 mask);
bool hsd_anim_loops(const HsdAnimLib *l, const HsdModel *m, u32 set, u32 joint, u32 mask);

// What one joint plays: set `set` (-1 none) requested at clock t0 from frame `start` at `rate`.
typedef struct HsdAnimSlot {
    s16 set;
    s8 loop;                 // -1 the data's loop flag, 0 off (grAnime_801C78FC), 1 on (801C77FC)
    u8 mask;                 // 1: its joint animation, 2: its DObjs' material animations
    f32 t0, start, rate;
} HsdAnimSlot;
// The frame an AObj with this end frame and loop flag shows at `clock` (aobj.c:HSD_AObjInterpretAnim:
// a loop wraps by fmodf, otherwise it holds at the end: *ended, AOBJ_NO_ANIM).
f32 hsd_anim_frame(const HsdAnimSlot *s, f32 end, bool loop, f32 clock, bool *ended);

// A pose: every joint's SRT, visibility and world matrix (under a root joint of scale root_scale).
struct MeleeMtx;
typedef struct HsdPose {
    u32 n;
    Vec3 *t, *r, *s;
    u8 *hidden;              // JOBJ_HIDDEN
    RmMtx34 *world;
    BonePose *bp;            // scratch
    s16 *par;
    struct MeleeMtx *mw;
    Vec3 *scl;
    bool *has;
} HsdPose;
bool hsd_pose_init(HsdPose *p, u32 njoints);
void hsd_pose_free(HsdPose *p);
// What each joint holds where the animation it plays has no track that applies now: the values the
// joint had when that animation was requested (a JObj keeps what its last animation wrote; a whole-
// model request, grAnime_801C8138, resets it to rest first). NULL: the rest values.
typedef struct HsdJointBase { Vec3 *t, *r, *s; u8 *hidden; } HsdJointBase;
void hsd_joint_base_rest(const HsdModel *m, HsdJointBase *b, u32 first, u32 n);
// Every joint's SRT and visibility at `clock` with slot[j] per joint (NULL: the base / rest pose).
void hsd_anim_pose(const HsdModel *m, const HsdAnimLib *l, const HsdAnimSlot *slot, const HsdJointBase *base, f32 clock,
                   HsdPose *p);
// Then the world matrices from the pose's SRT (a caller may change it in between), under a root
// joint translated by root_t and scaled by root_scale (a map GObj's wrapper joint).
void hsd_pose_world(const HsdModel *m, HsdPose *p, Vec3 root_t, f32 root_scale);

// A colour overlay on a material (grmaterial.c:fn_801C8EF8: the colour lerped toward rgba.rgb by
// rgba.a when `color`, the alpha times `alpha`).
typedef struct HsdTint { u8 on, color; u8 rgba[4]; f32 alpha; } HsdTint;
// DObj `dobj`'s draw template (textures, stage program, blending; RmDraw.first/count and the cull
// flags are the caller's) at `clock` with its joint's slot and an optional overlay. False when
// neither animates it: its imported draws stand as they are.
bool hsd_anim_material(const HsdModel *m, const HsdAnimLib *l, u32 dobj, const HsdAnimSlot *slot, f32 clock,
                       const HsdTint *tint, RmDraw *tmpl);
// The same with the material's diffuse colour replaced by dif (rgb; NULL: its own), as the HUD's code writes
// mobj->mat->diffuse at run time (ifstatus.c: the damage digits' colour, the emblem's port colour). True whenever dif is given.
bool hsd_anim_material_dif(const HsdModel *m, const HsdAnimLib *l, u32 dobj, const HsdAnimSlot *slot, f32 clock,
                           const HsdTint *tint, const u8 *dif, RmDraw *tmpl);

// --- images ---
// Decode an HSD_ImageDesc (with an HSD_TlutDesc for indexed formats; 0 = none) to RGBA.
bool hsd_image_decode(const DataArena *a, DataAddr imagedesc, DataAddr tlutdesc, RmImage *out);
// The same with up to max_levels of the image's mip chain (its mipmap flag and maxLOD; *levels decoded, RmTexture's layout).
bool hsd_image_decode_chain(const DataArena *a, DataAddr imagedesc, DataAddr tlutdesc, u32 max_levels, RmImage *out, u32 *levels);
// The image the first TObj of joint `joint`'s DObj number `nth` (-1: the first DObj with one)
// shows at material-animation frame `frame` (the menus' texture-animated sprites: character
// portraits, stock icons). matanim_root: the model's HSD_MatAnimJoint tree.
bool hsd_joint_image(const DataArena *a, DataAddr joint_root, DataAddr matanim_root, u32 joint, s32 nth, f32 frame,
                     RmImage *out);
