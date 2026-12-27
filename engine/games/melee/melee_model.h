// melee_model.h — Melee fighter and stage models and UI art from the disc into the shared render
// model (engine/render/rmodel.h), plus the render-side pose helpers the frontend needs (FRONTEND
// §3.5, §3.6, M6). Render-side only (library meleerender): nothing here is read by the sim and
// nothing here is sim state. The disc must be open (melee_open).
//
// Fighters (melee_fighter_model_load): one model per (fighter, costume), from the costume's
// Pl<Xx><Cc>.dat joint tree and its material animation at frame 0, as the game loads it
// (ref: ftdata.c:ftData_80085820, ftanim.c:ftAnim_80070308). Every DObj is its own part; which
// parts a frame draws is the game's DObj visibility (ref: ftparts.c):
//   - ftData.x8->x0 (FtPartsDesc) lists per costume four lookups of DObjs. The normal draw
//     (ftdrawcommon.c:ftDrawCommon_80080B98 via ftParts_800750C8) hides lookups 1 and 3 (the
//     low-detail and metal-only parts) and, of lookup 0's switchable "models", shows only the
//     variant each model has selected;
//   - the selection is the fighter's default (its OnLoad's ftParts_80074A4C calls) at every
//     motion change, then the motion script's model commands (1F set, 20 revert, 21 remove);
//   - eye and mouth textures are the costume TObjs (ftData.x8->x8) at the frame the script's
//     texture-animation command (28) picks; each frame the scripts use is imported as a variant
//     part of the DObj that owns the TObj.
// melee_parts_at replays the current motion's script events up to its frame, render-side, as
// ssb64_parts_at does: the sim keeps these cosmetic commands in its scripts but does not act on them.
//
// Poses: in a match the renderer reads the sim's joint world matrices (melee_world_all, the same
// arithmetic the hurtboxes use). The results screen has no sim fighter: melee_demo_pose evaluates
// the demo motions (ftData.x14, the Win/Lose animations in GmRstM<Xx>.dat) with the sim's own
// skeleton arithmetic.
//
// Stages (melee_stage_model_load): the map GObjs the stage's init creates (grLast_OnInit, ...),
// each joint tree at frame 0 of its default animation, baked to world space.
//
// UI art: the character select portraits (MnSlChr, the door's costume joint), the stock icons
// (IfAll Stc_scemdls) and the character select icons, each a texture-animation frame
// (research/melee/claims.toml melee.art.*).
#pragma once
#include "melee_hsd.h"
#include "rmodel.h"
#include "sm_anim.h"
#include "sm_world.h"

#define MELEE_MODELS_MAX 12        // FtPartsDesc.model_num limit (ftParts_8007487C)
#define MELEE_COSTUME_TOBJS 5      // CostumeTObjList.costume_tobjs
#define MELEE_TEX_FRAMES 8         // texture-animation frames imported per costume TObj
enum { MELEE_DEMO_WIN1, MELEE_DEMO_WIN1_WAIT, MELEE_DEMO_WIN2, MELEE_DEMO_WIN2_WAIT, MELEE_DEMO_WIN3 = 5,
       MELEE_DEMO_WIN3_WAIT, MELEE_DEMO_SELECTED, MELEE_DEMO_SELECTED_WAIT, MELEE_DEMO_LOSE, MELEE_DEMO_COUNT };

// A cosmetic script event (motion-relative frame).
enum { MELEE_PEV_MODEL, MELEE_PEV_REVERT, MELEE_PEV_REMOVE, MELEE_PEV_TEX, MELEE_PEV_HIDE };   // (HIDE: a = 1 the body hidden, 0 shown)
typedef struct MeleePartEvent { f32 frame; u8 kind; s8 a; s16 b; } MeleePartEvent;
typedef struct MeleePartTimeline { MeleePartEvent *ev; u16 n; } MeleePartTimeline;

// What a fighter shows now: each switchable model's variant (-1 none) and each costume TObj's
// texture-animation frame.
typedef struct MeleePartState {
    s8 model[MELEE_MODELS_MAX];
    s16 tex[MELEE_COSTUME_TOBJS];
    const u8 *jhidden;   // [hsd.tree.n] joints with JOBJ_HIDDEN (melee_vis_*), or NULL: none hidden
    u8 hidden;           // the whole body not drawn (command 25: fp->x221E_b5; ref: ftdrawcommon.c's draw skips it)
} MeleePartState;

typedef struct MeleeFighterModel {
    s32 kind, costume;
    RmModel rm;                    // freed by the caller after upload; the rest stays
    HsdModel hsd;                  // joint tree and palette slots
    Skeleton skel;                 // the joint tree as a core skeleton (demo poses)
    s16 neck;                      // the wide rule's neck joint of this tree (sm_wide.h), -1 none

    // The model's joint j is the fighter's part joint_part[j] (the sim's joint index, the animations'
    // node index): the parts table keeps an index for each optional part with no joint in the model
    // (Kirby's copy hats), so the two differ past the first one (claim melee.skel.optional-parts).
    // part_joint[p] is the inverse over nparts parts, -1 for an optional part.
    u16 *joint_part;
    s16 *part_joint;
    u32 nparts;
    s32 *dobj_part;                // [hsd.ndobj] RmPart, -1 draws nothing
    u8 *dobj_hidden;               // [hsd.ndobj] in visibility lookup 1 or 3
    u8 *dobj_outline;              // [hsd.ndobj] Mr. Game & Watch's outline shell (drawn first, see melee_model.c)
    // his outline lookup (FtPartsVis.xC[4]): model i's variant j is DObjs out_dobj[out_first[i][j] ..+ out_n[i][j]]
    u16 out_first[MELEE_MODELS_MAX][8], out_n[MELEE_MODELS_MAX][8];
    u8 out_nvar[MELEE_MODELS_MAX];
    u16 *out_dobj;
    // visibility lookup 0: model i's variant j is DObjs var_dobj[var_first[i][j] ..+ var_n[i][j]]
    u32 nmodels;
    u8 nvar[MELEE_MODELS_MAX];
    u16 var_first[MELEE_MODELS_MAX][8], var_n[MELEE_MODELS_MAX][8];
    u16 *var_dobj;
    s8 model_default[MELEE_MODELS_MAX];
    // costume TObjs (eyes): owning DObj and a part per imported frame
    u32 ntexobj;
    s32 tex_dobj[MELEE_COSTUME_TOBJS];
    s16 tex_frame[MELEE_COSTUME_TOBJS][MELEE_TEX_FRAMES];
    s32 tex_part[MELEE_COSTUME_TOBJS][MELEE_TEX_FRAMES];
    // per action (ftData.xC index, the sim's MeleeExt.anim_id): cosmetic script events
    MeleePartTimeline *timeline;
    s32 nactions;
    // demo motions (ftData.x14): results and character select poses, and their scripts' cosmetic events (the rows' +0xC)
    const Clip *demo[MELEE_DEMO_COUNT];
    MeleePartTimeline demo_timeline[MELEE_DEMO_COUNT];
    // every action's animation (the pose studio's list, melee_action_clip): the action table's names and their
    // place in Pl<Xx>AJ.dat, decoded on first use from the disc. act_name[i][0] == 0: no animation of its own.
    char (*act_name)[48];          // [nactions] the name between "_ACTION_" and "_figatree" ("Wait1")
    u32 (*act_aj)[3];              // [nactions] offset, size, flags (Fighter_WaitAnimData x4, x8, x10)
    const Clip **act_clip;         // [nactions] decoded (NULL until; act_bad: not a FigaTree of this file)
    u8 *act_bad;
    AnimTrack **act_vis;           // [nactions] the action's visibility tracks (NODE / BRANCH), decoded with its clip
    u32 *act_nvis;
    bool acts_checked;             // melee_actions_check has marked the entries that index another file
    char aj_file[40];
    s32 plco_kind;                 // its row in PlCo's tables
    f32 model_scale;               // ftCo_DatAttrs.model_scaling
    // The damage face: on a knockback hit the costume TObjs 0 and dmg_tobj show frame 3 until hitstun ends
    // (ft/inlines.h:Fighter_OnKnockbackEnter via ftData_OnKnockbackEnter, reset by Fighter_OnKnockbackExit
    // from ftCo_8008F744); -1 for the kinds without one (Captain Falcon, Samus, Mr. Game & Watch, ...).
    s8 dmg_tobj;
    Vec3 rest_min, rest_max;       // bounds of the default parts at rest, model space before model_scale
    f32 load_ms;
    struct MeleeHairDesc *hair;    // chains the render simulates (melee_hair.h), NULL when the sim's pose is all there is
    struct MeleeHairDesc *pose_hair;   // every chain, for the still poses (melee_clip_pose: melee_hair_settle), NULL none
} MeleeFighterModel;

// Costumes a fighter kind has (ftData_803C2360's tables), 0 for an unknown kind.
s32 melee_costume_count(s32 kind);
// A costume's file name on a US disc ("PlMrNr.dat", "PlCaRe.usd"); false for an unknown one.
bool melee_costume_file(s32 kind, s32 costume, char *out, size_t n);
// Whether an action table entry's name (at `name` in `a`) names an animation: vanilla's
// "Ply<Name>5K_Share_ACTION_<Action>_figatree", or any "<...>_figatree".
bool melee_action_name_ok(const DataArena *a, DataAddr name);
// Entries in an action table (ftData.xC): up to the first whose name isn't an animation's, an empty
// name ending it unless a named entry follows within eight.
u32 melee_action_count(const DataArena *a, DataAddr tab);
bool melee_fighter_model_load(MeleeFighterModel *m, s32 kind, s32 costume, char *err, size_t errlen);
// Kirby's parts hat for copy `hat` (Donkey Kong, Jigglypuff, Mewtwo, Falco, Mr. Game & Watch: ftKb_LoadHatParts) in his costume:
// the costume file's joint tree (PlKb<Cc>Cp<Xx>.dat), whose meshes ride his own bones (with the optional parts the hat names), with
// his actions and the hat's visibility lookups. Drawn over his own model with the same pose.
bool melee_kb_copy_model_load(MeleeFighterModel *m, s32 hat, s32 costume, char *err, size_t errlen);
void melee_fighter_model_free(MeleeFighterModel *m);

void melee_parts_default(const MeleeFighterModel *m, MeleePartState *st);
// A fighter's joint visibility (JOBJ_HIDDEN per model joint, hsd.tree.n entries). It persists across motions in the
// game (an animation without visibility tracks leaves the flags as the last one set them), so the caller keeps it per
// fighter: melee_vis_reset gives the model's own flags, melee_vis_apply plays an action's tracks at `frame` onto it
// (the action's clip must have been decoded: melee_action_clip). ref: jobj.c:JObjUpdateFunc HSD_A_J_NODE / _BRANCH.
void melee_vis_reset(const MeleeFighterModel *m, u8 *hidden);
void melee_vis_apply(const MeleeFighterModel *m, s32 action, f32 frame, u8 *hidden);
// The part state `frame` frames into action `action` (anim frame of the motion).
void melee_parts_at(const MeleeFighterModel *m, s32 action, f32 frame, MeleePartState *st);
// The same with the fighter's own defaults over the model's: over[i] >= -1 replaces model i's default (the variant
// ftParts_80074A4C last stored, which every motion change and revert command returns to: Link's shield on his back
// while he holds an item); NULL or -2 leaves it.
void melee_parts_at_over(const MeleeFighterModel *m, s32 action, f32 frame, const s8 *over, MeleePartState *st);
// The part state `frame` frames into demo motion `demo` (MELEE_DEMO_*: its script's model and texture commands, as the
// results screen and the character select run them; ref: ftdemo.c's fighter plays the row's script like any motion's).
void melee_parts_demo_at(const MeleeFighterModel *m, s32 demo, f32 frame, MeleePartState *st);
// The parts to draw in state st (parts[] holds at least hsd.ndobj). Returns the count.
u32 melee_model_parts(const MeleeFighterModel *m, const MeleePartState *st, u32 *parts);
// Joint world matrices -> palette (pal[hsd.skin.nslots]).
void melee_model_palette(const MeleeFighterModel *m, const RmMtx34 *world, struct Mat43 *pal);
// The model's joint world matrices (world[hsd.tree.n]) from the sim's, which are indexed by part
// (sim[nsim], melee_world_all's): see joint_part.
void melee_model_world_from_parts(const MeleeFighterModel *m, const RmMtx34 *sim, u32 nsim, RmMtx34 *world);

// A demo motion at `time` frames (loops if the clip does, else holds its end), TopN at pos with
// rotation rot_y (radians) and the fighter's model scale times `scale`. world[skel.njoints].
// False without that motion (the rest pose is still written).
// The wide rule's factor for the menu poses (melee_demo_pose and the clip poses): the theme's, set by the frontend; 1 = off (render thread only).
void melee_model_set_wide(f32 k);
void melee_model_wide_off_this_thread(bool off);   // this thread's menu poses unstretched (the decal tee's build)
bool melee_demo_pose(const MeleeFighterModel *m, s32 demo, f32 time, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world);
f32 melee_demo_length(const MeleeFighterModel *m, s32 demo);
// Any clip posed the same way (melee_demo_pose's arithmetic).
bool melee_clip_pose(const MeleeFighterModel *m, const Clip *c, f32 time, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world);
// Action i's animation, decoded on first use (read again from the model's source; render thread only, under the
// caller's Melee lock). NULL when it has none in this fighter's Pl<Xx>AJ.dat: the results / intro entries (Win*,
// Intro*, ...) index another file, which the sub-archive at their offset doesn't name.
const Clip *melee_action_clip(MeleeFighterModel *m, s32 action);
// Every action's entry checked at once (one read of the file, nothing decoded): act_bad set where the sub-archive at
// its place doesn't name its animation. The same lock as melee_action_clip.
void melee_actions_check(MeleeFighterModel *m);

// --- stages ---
// A stage is its map GObjs (melee_stagegfx.c), each an animated model with its own joint tree,
// compiled animation sets (hsd_anim_compile) and palette slots (vertices stay in bone space; one
// palette for the whole stage, each GObj from its slot0), plus the stage's lights (the map GObj the
// stage flags for them, ground.c:Ground_801C466C), the fighters' lights (the archive's map_plit,
// Ground_801C49B4) and fog (Ground_801C1E94). Which GObjs exist and what each plays is presentation
// logic run render-side (MeleeStageRt below), derived from the World's stage clock
// (MeleeGrState.frame) and the sim's stage state where the sim has it (Pokemon Stadium's forms,
// Fountain of Dreams' platforms, Randall: their joints are drawn at the sim's matrices).
// `index` is melee_stage.h's table index (melee_stage_count / melee_stage_name).
#define MELEE_STAGE_GOBJS 40
#define MELEE_STAR_MAP_ID 100   // MeleeStageGobj.map_id of Fountain of Dreams' star field (a joint tree loaded by name; the game's map id -1)
#define MELEE_STAGE_LIGHTS 8
#define MELEE_STAGE_SCRIPTS 4
#define MELEE_SCRIPT_WORDS 64
typedef struct MeleeStageGobj {
    s16 map_id;                    // the map GObj's index in its file's map_head
    u8 form;                       // 0 the stage's file; 1..4 Pokemon Stadium's GrPs1..4.dat
    u8 pass;                       // draw pass (Ground.x11_flags.b012): 2 far background, then 1, then 0
    u8 fog;                        // drawn with the stage's fog (x10_flags.b2)
    u8 tint;                       // its materials take the colour overlay stage (grMaterial_801C94D8)
    HsdModel hsd;                  // joint tree, DObjs, palette slots (its arena is gone after loading)
    HsdAnimLib *anim;
    u32 nsets;                     // animation sets in map_head (anim / matanim lists)
    u32 slot0;                     // its first slot in the stage's palette
    s32 *dobj_part;                // [hsd.ndobj] RmPart, -1 draws nothing
    u32 *dobj_clear;               // [hsd.ndobj] draw flags a render-mode override clears
} MeleeStageGobj;
// A light (HSD_LightDesc, lobj.h): type 0 ambient, 1 infinite, 2 point, 3 spot; flags LOBJ_*
// (0x4 diffuse, 0x8 specular, 0x10 alpha); position and interest times the stage scale; GX
// attenuation a (angle) and k (distance).
typedef struct MeleeLight {
    u8 type;
    u16 flags;
    u8 col[4];
    Vec3 pos, interest;
    f32 a[3], k[3];
} MeleeLight;
typedef struct MeleeFog { u32 type; bool adj; f32 start, end; u8 col[4]; } MeleeFog;   // HSD_FogDesc
typedef struct MeleeStageModel {
    s32 index;
    s32 kind;                      // index into melee_stagegfx.c's stage table, -1 other stages
    RmModel rm;                    // freed by the caller after upload; the rest stays
    u32 ngobj;
    MeleeStageGobj gobj[MELEE_STAGE_GOBJS];
    u32 nslots;
    f32 scale;                     // grGroundParam.y
    u8 shadow_int;                 // grGroundParam.x4: the fighters' shadow intensity (Ground_801C0508: lbShadow draws them this grey on white)
    DataAddr blank_image;          // a render-target image drawn black (the Stadium screen)
    DataAddr refl_image;           // Fountain of Dreams' reflection image (a render target)
    s32 refl_tex;                  // its RmModel texture (mesh_set_texture_target), -1 none
    u8 yaku[0x40];                 // the start of yakumono_param (the stage logic's parameters, big-endian)
    MeleeLight lights[MELEE_STAGE_LIGHTS], plights[MELEE_STAGE_LIGHTS];
    u32 nlights, nplights;
    bool has_fog;
    MeleeFog fog;
    u32 *script[MELEE_STAGE_SCRIPTS];      // colour overlay scripts (yakumono_param), copied
    DataAddr script_addr[MELEE_STAGE_SCRIPTS];
    HsdStats st;
    f32 load_ms;
} MeleeStageModel;
bool melee_stage_model_load(MeleeStageModel *m, s32 index, char *err, size_t errlen);
// A scene's lights from its LightList*[] (a menu's ScMenMain_scene_lights; ref: lbspdisplay.c:lb_80011AC4) without a
// stage's override table, positions times `scale`. Hidden lights (LOBJ_HIDDEN) are left out. Returns the count.
u32 melee_lights_load(const DataArena *a, DataAddr lists, f32 scale, MeleeLight *out, u32 max);
void melee_stage_model_free(MeleeStageModel *m);

// The stage at one tick, render side: the stages' presentation logic (which GObjs exist, the
// animation each joint plays, colour fades, Final Destination's background phases and fog colour,
// Battlefield's background swaps, Whispy's blinks, ...), run from the stage's clock. It keeps its
// state between calls only as a cache: when the World's clock goes back (a rollback, a new match) it
// starts over from the match's start and replays, so what it shows is a function of the World.
// Random choices use its own generator seeded by the match, never the sim's.
typedef struct MeleeStageRt MeleeStageRt;
typedef struct MeleeStageFrame {
    const struct Mat43 *pal;       // the stage's palette (npal slots)
    u32 npal;
    const u32 *parts[4];           // the parts each draw pass shows, in order: [2] first, then [1], [0];
    u32 nparts[4];                 // [3]: the ones only the reflection camera draws (Fountain of Dreams)
    u32 nmat;                      // animated materials: mat_part[i] gets mat[i] (mesh_set_part_material)
    const u32 *mat_part;
    const RmDraw *mat;
    u32 nrestore;                  // parts whose material stopped animating: back to what was imported
    const u32 *restore;
    bool fog_on;                   // the stage's fog (Ground_801C1E00) and its colour now
    u8 fog_col[3];
    u8 clear[3];                   // the background colour (Camera_SetBackgroundColor)
} MeleeStageFrame;
MeleeStageRt *melee_stage_rt_create(const MeleeStageModel *m);
void melee_stage_rt_free(MeleeStageRt *rt);
// The stage as the World has it (w: a match on this stage, or NULL: at rest). The frame's arrays stay
// valid until the next call.
const MeleeStageFrame *melee_stage_rt_eval(MeleeStageRt *rt, const MeleeStageModel *m, const struct World *w);
// Only bring the logic to the World's tick (a tool that draws a few ticks of a replayed match sees
// the countdown's hold this way, as the app does drawing every tick).
void melee_stage_rt_observe(MeleeStageRt *rt, const MeleeStageModel *m, const struct World *w);

// --- items ---
// A fighter's article model (Article.x10_modelDesc: ItemModelDesc.x0_joint, in the fighter's
// Pl<Xx>.dat) from a loaded arena, e.g. the match's own (world_data: the sim loads the whole file),
// at rest and baked into the root joint's space: a draw puts the root where the item is with its
// MeleeItem rotation and scale (mskel_srt_mtx, as melee_item_point does). The states' joint and
// material animations are not applied (a laser's length is its root's z scale, which is).
typedef struct MeleeItemModel {
    RmModel rm;
    u32 nparts;
    u32 *parts;
    HsdStats st;
    f32 load_ms;
    // melee_item_model_load_anim: the model in bone space with its states' animations compiled (stage style:
    // the arena is gone after loading, the joint tree and the compiled tracks stay); rm is the caller's to free
    // once uploaded. melee_item_model_pose fills the buffers below.
    bool animated;
    HsdModel hsd;
    HsdAnimLib *anim;
    u32 nstates;                   // animation sets: the article's ItemStateDesc 0..nstates-1
    s32 attach_joint;              // ItemModelDesc.x8_bone_attach_id's joint (the first-child chain), 0 none
    s32 *dobj_part;                // [hsd.ndobj] RmPart, -1 draws nothing
    HsdPose pose, facepose;        // scratch
    Vec3 *bt, *br, *bs;            // the face pose's joints (HsdJointBase), scratch
    u8 *bhidden;
    HsdAnimSlot *slot;             // scratch [joints]
    RmDraw *mat;                   // melee_item_model_pose's animated materials: mat_part[i] takes mat[i]
    u32 *mat_part;
    u32 nmat;
    // Billboards (JOBJ_BILLBOARD / VBILLBOARD / RBILLBOARD joints, ref: displayfunc.c): the caller sets bb_view (world -> eye,
    // column-major 4x4, NULL: none) and bb_root (the model's root in world space) before melee_item_model_pose; if the model
    // has such joints the palette then comes out in world space (bb_applied: the caller's root matrix is the identity).
    s32 scale_joint;               // >= 0: that joint's scale is replaced by scale_value (HSD_JObjSetScale), set by the caller
    f32 scale_value;
    s32 roty_joint;                // > 0: that joint's Y rotation is replaced by roty_value (HSD_JObjSetRotationY), set by the caller
    f32 roty_value;
    u8 grand_t_mode;               // the grandchild's translation (set by the caller): 0 its own, 1 grand_t, 2 minus its own times grand_t
    Vec3 grand_t;
    // Mr. Game & Watch's articles (MeleeItemTint): per DObj 0 plain, 1 body, 2 outline shell, and the listed joint it hangs
    // under (whose parent's visibility gates it); NULL for any other item
    u8 *drole;
    s16 *dlisted;
    u8 outline[4];
    bool child_rot_on;             // the root's first child: its rotation replaced by child_rot (HSD_JObjSetRotation), set by the caller
    Vec3 child_rot;
    bool child_hidden;             // the root's first child's own meshes hidden (HSD_JObjSetFlags(child, JOBJ_HIDDEN)), set by the caller
    bool unhide_all;               // every joint shown (it_8026BB20 -> it_80272A18: HSD_JObjClearFlagsAll(root, JOBJ_HIDDEN)), set by the caller
    const f32 *bb_view;
    f32 bb_root[3][4];
    bool bb_applied;
} MeleeItemModel;
// Mr. Game & Watch's articles (ref: itzako.c:it_8027CE64, called by every one of his items when it spawns): every material's
// diffuse colour is his costume's (ftLib_GetGameWatchColor -> itmaterial.c:it_80278574), and the special attributes' first
// word points at two joint lists (it_266F_ItemVars: x0 / x4 the body, x8 / xC an outline shell). itdraw.c:it_8026EECC draws
// such an item in the fighters' pass three times: the shell alone in the outline colour (Item.xBC8, inline_1), then the body
// with the shell hidden (inline_2), then the shell again with the material left alone (inline_3). As for his own body
// (melee_fighter_model_load) the shell is drawn first without updating Z, its colour lerped to the outline colour by its
// alpha, then the body, which covers all but the rim.
typedef struct MeleeItemTint {
    u8 dif[4];                     // ftGameWatchAttributes.x4[costume]
    u8 outline[4];                 // ftGameWatchAttributes.x14
    DataAddr vars;                 // it_266F_ItemVars (0: no shell)
} MeleeItemTint;
// His tint for an article of his (ext_attr: his ftData.x4, special: the article's x4_specialAttributes).
void melee_gw_item_tint(const DataArena *a, DataAddr ext_attr, DataAddr special, s32 costume, MeleeItemTint *t);
// The same for Kirby's Chef sausages (Game & Watch's copy): the colours of his hat file.
void melee_kb_gw_item_tint(const DataArena *a, DataAddr special, MeleeItemTint *t);
bool melee_item_model_load(MeleeItemModel *m, const DataArena *a, DataAddr article, char *err, size_t errlen);
// A joint tree baked at its rest pose (the root at identity) with its material animation `matanim` (an HSD_MatAnimJoint
// tree, 0: none) at `frame`: a model with no motion of its own (the trophies and their stand: melee_trophy.h).
bool melee_static_model_load(MeleeItemModel *m, const DataArena *a, DataAddr joint, DataAddr matanim, f32 frame, char *err, size_t errlen);
// The same from a joint tree (Sheik's chain links: itSeakChain_Attrs.x64_joint / x68_joint).
bool melee_item_model_load_joint(MeleeItemModel *m, const DataArena *a, DataAddr joint, char *err, size_t errlen);
// The same for an item whose states animate (MeleeItemDef.draw_anim): nstates ItemStateDesc animations.
// tint: Mr. Game & Watch's colours and outline shell (NULL: none).
bool melee_item_model_load_anim(MeleeItemModel *m, const DataArena *a, DataAddr article, u32 nstates, const MeleeItemTint *tint,
                                char *err, size_t errlen);
// The same for a bare joint tree with one animation set (animation joint, material animation joint; 0 none): the beam links of Samus's
// Grapple Beam. State 0 of melee_item_model_pose is that set.
bool melee_item_model_load_joint_anim(MeleeItemModel *m, const DataArena *a, DataAddr joint, DataAddr anim_joint, DataAddr matanim_joint,
                                      char *err, size_t errlen);
// The same for any joint tree with nsets animation sets (aj[k] animation joint, mj[k] material animation joint, 0 none;
// loops[k] nonzero forces the set to loop, may be NULL): a stage's map GObj, an effect's model, a menu's model (the asset
// catalogue, melee_assets.h). keep_root: the root joint keeps its own rest SRT (a stage piece's placement) instead of
// the identity an item's root takes. State k of melee_item_model_pose is set k.
bool melee_joint_model_load_sets(MeleeItemModel *m, const DataArena *a, DataAddr joint, const DataAddr *aj, const DataAddr *mj,
                                 const u8 *loops, u32 nsets, bool keep_root, char *err, size_t errlen);
// State animation `desc` (-1: the rest pose) at `frame`: the palette in the model's root space (nslots entries:
// m->hsd.skin.nslots), the parts visible now in `parts` (m->nparts at most; returns how many), and the animated
// materials in m->mat / m->nmat.
// attach (NULL: none): an item attached to a fighter's part (it_80274F48: lb_8000C2F8 constrains the attach
// bone's orientation and position to the part's), the world matrix its attach bone takes; what hangs below the
// bone plays its animation relative to it. Then the root matrix isn't used.
// face >= 0: the model was put in state animation 0's pose at that frame and left (it_80273670: the turnip's face),
// and the state's own animation plays over it: what it doesn't animate keeps the face.
u32 melee_item_model_pose(MeleeItemModel *m, s32 desc, f32 frame, f32 face, const f32 (*attach)[4], struct Mat43 *pal,
                          u32 *parts);
// The grandchild joint (itGetJObjGrandchild: the root's first child's first child), -1 if the tree has none.
s32 melee_item_model_grandchild(const MeleeItemModel *m);
// Kirby's copy hat for a fighter kind (PlKbCp<Xx>.dat's hat joint tree, ftKb_LoadHat; jobj hats only): the rest pose with the root at
// identity, drawn at his joint 6's matrix (ftKb_UnkMtxFunc0). False for a kind whose hat is parts of his own body (Falco, ...) or unknown.
// `what` picks one of the hat file's props instead: MELEE_KB_HAT_SWORD, Marth's / Roy's sword (the Shield Breaker's accessory,
// hat_dynamics[0], drawn at his joint 44 by orientation: lb_8000C2F8), MELEE_KB_HAT_GUN, Fox's / Falco's blaster (the article's
// model with its attach bone at the origin, drawn at his joint 44's matrix), MELEE_KB_HAT_EGG, Yoshi's egg a fighter is laid in
// (hat_dynamics[0] of Yoshi's hat file: ftKb_SpecialNYs_801093A0, the accessory of ftKb_SpecialNYs_8010AC78; a bare joint tree).
enum { MELEE_KB_HAT_MODEL, MELEE_KB_HAT_SWORD, MELEE_KB_HAT_GUN, MELEE_KB_HAT_EGG };
bool melee_kb_hat_model_load(MeleeItemModel *m, s32 kind, s32 what, char *err, size_t errlen);
// Whether copy `kind`'s hat is meshes on Kirby's own bones (melee_kb_copy_model_load) rather than a joint tree
bool melee_kb_parts_hat(s32 kind);
// An article's model as held: the rest pose with its attach bone (ItemModelDesc.x8_bone_attach_id) at the origin, for a holder's
// joint matrix to place (it_802742F4); for props the sim does not make (Fox's and Falco's blaster).
bool melee_item_model_load_held(MeleeItemModel *m, const DataArena *a, DataAddr article, char *err, size_t errlen);
// The results screen's held props (ref: ftdemo.c on_create_fighter; melee_model.c kDemoProps): whether kind's demo motion `demo` at `frame`
// shows one (Fox's blaster in Win1 to frame 90, Win2 and Win2Wait; Ness's bat in Win3 and its wait), on FtPart *part (FtPart_RThumbNb), its
// scale a factor *scale of the fighter's model scale; and its model, as held (melee_item_model_load_held), from the fighter's Pl file.
bool melee_demo_prop(s32 kind, s32 demo, f32 frame, s32 *part, f32 *scale);
bool melee_demo_prop_model_load(MeleeItemModel *m, s32 kind, char *err, size_t errlen);
// The model joint of FtPart `ftpart` (ftParts_GetBoneIndex through PlCo's parts table: 49 FtPart_RThumbNb), -1 none.
s32 melee_ftpart_joint(const MeleeFighterModel *m, s32 ftpart);
void melee_item_model_free(MeleeItemModel *m);

// --- UI art ---
// The art's output version for the import cache (models.c caches the decoded images, keyed by the
// disc and this): bump it whenever what these loaders return changes.
#define MELEE_ART_CACHE_VERSION 1u
// The character select portrait of a fighter kind in a costume (MnSlChr, door costume joint,
// frame hudindex + 30 * costume; ref: mncharsel.c:mnCharSel_8025DB34 / 8025D5AC).
bool melee_portrait_load(s32 kind, s32 costume, RmImage *out);
// The stock icon (IfAll Stc_scemdls, frame from gm_1601.c:gm_80168B34).
bool melee_stock_icon_load(s32 kind, s32 costume, RmImage *out);
// The damage panel's series emblem of a fighter kind (IfAll DmgMrk_scene_models' texture at the hud index; ifStatus_802F61FC), as
// stored (the HUD tints it in the port's colour).
bool melee_emblem_load(s32 kind, RmImage *out);
// The player tag over a fighter (IfAll ScInfPnm_scene_models; ref: if/ifnametag.c NameTag_Create), one of its two textured
// DObjs (part 0 the label, 1 the arrow under it) at its animation frame (ifnametag.c's frame table: 0..19 "1P".."4P" and "CP" by
// colour, 20..28 the name tag's, 24..27 the heart's): the texture as the quad shows it (turned upright from its UV layout) in the
// material's colour (the frame's diffuse, times the texture; its alpha times the texture's). `box` (may be NULL): the quad's
// extent in the tag joint's units, x0, y0, x1, y1 with y up, relative to the model's root (the tag joint's translation added).
bool melee_tag_load(s32 frame, s32 part, RmImage *out, f32 box[4]);
// The character select's small icon (MnSlChr menu model, the icon joint; mncharsel.c icons[]).
bool melee_css_icon_load(s32 kind, RmImage *out);
// The stage select's art (MnSlMap) for a stage by the name melee_stage_load takes ("last", "battle", ...;
// NULL: the Random tile's), STAGE_ART_PREVIEW or STAGE_ART_ICON. False if the stage select has none.
bool melee_stage_select_art(const char *stage, s32 which, RmImage *out);
// The CSS icon order's hud index for a fighter kind (CSSIconHud), -1 if it has none.
s32 melee_hud_index(s32 kind);
