// brawl_model.h — Brawl fighter and stage models and UI art from the disc into the shared render
// model (engine/render/rmodel.h), plus the render-side pose and visibility helpers the frontend
// needs (FRONTEND §3.5, §3.6). Render-side only (library brawlrender): nothing here is read by the
// sim and nothing here is sim state. The disc must be open (brawl_open).
//
// Fighters (brawl_fighter_model_load): one model per (fighter, costume), the first MDL0 of the
// costume file fighter/<dir>/Fit<Name><NN>.pac (else .pcs; the high-detail model: the ARC's model
// BRRES group 0 index 0; index 10 is the shadow model, group 1 the articles), textures from every
// BRRES of that ARC (research/brawl/claims.toml brawl.model.costume-file). Bone i is MDL0 node id
// i, the sim's bone index, so the sim's bone matrices pose it directly.
//
// Visibility: every draw call names a visibility node; it draws while that node is visible
// (claim brawl.model.visibility). Per frame, render-side:
//   1. the MDL0's rest flags (node flag 0x100);
//   2. the moveset's model visibility (Fit<Name>.pac data header word 1: references of bone switches
//      of bone groups, and a default group per switch): at every subaction start the switches hide
//      their other groups, then show their default group (ref: BrawlCrate ModelVisibility
//      ResetVisibility, as brawllib_rs script_runner.rs quotes it). Reference 0 only: reference 1
//      names the shadow model's nodes (claim brawl.model.visibility-ref);
//   3. the subaction's model-changer events (0B00 reference 0, switch, group: that group shown, the
//      switch's others hidden; 0B01 is reference 1's) up to the frame, from its main script on the
//      animation clock (branches taken as written: an If's condition is not evaluated render-side);
//   4. the motion's VIS0 (the AnmVis resource with the motion's animation name, next to its CHR0)
//      at the frame, for the nodes it animates.
// The game keeps a node's state across motions where nothing resets it; here every motion starts
// from 1-2.
//
// Materials: the motion's texture animations (PAT0 / SRT0 / CLR0 with its animation's name; the eyes
// and their blinks, claim brawl.model.fighter-texanim) at its frame, brawl_model_materials.
//
// Poses: in a match the renderer reads the sim's bone matrices (brawl_skel_pose, the hurtboxes'
// arithmetic, leg IK included). The menus and results have no sim fighter: brawl_demo_pose
// evaluates the fighter's Win1/Win1Wait/.../Lose motions with the sim's skeleton code
// (brawl_skel_pose_clip).
//
// Stages (brawl_stage_model_load): stage/melee/STG<NAME>.PAC's own ARC (child type 1 index 1): every
// model BRRES with index below 100 (100 is the position model, 101 the Pokemon Trainer's; a few stages
// leave out models their module places, brawl_model.c kStageSkipFrom), each model's bones in its own
// palette slots; textures from the ARC's texture BRRES. brawl_stage_eval animates them on the stage
// clock: CHR0, VIS0, CLR0, SRT0, PAT0 (the ones named after the model, else its "__1" phase), and
// brawl_stage_lights / brawl_stage_fog evaluate its scene (SCN0 light sets, fog). No particles. Parts
// reaching further than BRAWL_STAGE_FAR from the origin at frame 0 (Final Destination's space is a
// sphere of radius 500000) are the background, listed apart so the renderer can draw them behind
// everything with their own depth range.
//
// UI art (research/brawl/claims.toml brawl.art.*): the character select render ("char bust",
// menu/common/char_bust_tex/MenSelchrFaceB<CC>0.brres, texture MenSelchrFaceB.<CC><k+1>), the
// character select cell icon (menu2/sc_selcharacter_en.pac, MenSelchrChrFace.<CCC>), the stock
// icon (InfStc.<CC><k+1> in the same archive) and the in-match portrait
// (info/portrite/InfFace<CC><k+1>.brres). CC is the fighter's menu id (brawl_menu_id).
#pragma once
#include "brawl_mdl0.h"
#include "sm_anim.h"

enum { BRAWL_DEMO_WIN1, BRAWL_DEMO_WIN1_WAIT, BRAWL_DEMO_WIN2, BRAWL_DEMO_WIN2_WAIT, BRAWL_DEMO_WIN3,
       BRAWL_DEMO_WIN3_WAIT, BRAWL_DEMO_LOSE, BRAWL_DEMO_WAIT,
       // the taunts facing right (AppealHiR, AppealSR, AppealLwR): the character select's selected pose
       BRAWL_DEMO_APPEAL_HI, BRAWL_DEMO_APPEAL_S, BRAWL_DEMO_APPEAL_LW, BRAWL_DEMO_COUNT };

typedef struct BrawlFighterModel {
    s32 kind, costume;             // ftKind, costume (the select screen's index; brawl_costume_file)
    char file[96];
    RmModel rm;                    // freed by the caller after upload; the rest stays
    RmModel morph[3];              // the same model with its shape-key morph at 1/3, 2/3 and 1 (BrawlMdl.morph_w; Wario's belly), nmorph of them; freed after upload
    u32 nmorph;
    BrawlMdl mdl;                  // bones, palette slots, draw calls (its file pointers are cleared)
    u32 *vis_part;                 // [mdl.ndraws] part per draw call, -1 none
    u16 *vis_node;                 // [mdl.ndraws] visibility node per draw call
    u8 *vis_rest;                  // [mdl.nbones] visibility at a subaction's start (rest flags + defaults)
    // model visibility (moveset): switch (ref r, switch k) = groups [sw_first .. + sw_n) of grp_*
    u32 vis_nref, vis_nswitch;
    u32 *sw_first, *sw_n;          // [nref * nswitch]
    u32 *grp_first, *grp_n;        // bones grp_bone[grp_first .. + grp_n)
    s16 *grp_bone;
    s8 vis_dflt[64];               // [nswitch] each switch's default group, -1 none
    // model-changer events per subaction: ev[ev_first[s] .. + ev_n[s])
    u32 nsubs;
    u32 *ev_first;
    u16 *ev_n;
    struct BrawlVisEvent { f32 frame; u8 ref, sw, grp, cond; } *ev;   // ref: 0 for 0B 00 (set), 1 for 0B 01 (setStatusDefault); both name a switch; cond: under an If (or a subroutine called under one)
    s32 demo_sub[BRAWL_DEMO_COUNT]; // subaction of each demo motion, -1 none
    u8 *motion_file;               // the motion file bytes (VIS0 lookups and demo clips)
    void *motion;                  // BrawlMotionFile (brawl_files.h)
    Skeleton skel;                 // the model's bones as a core skeleton (demo poses)
    s16 transn;
    s16 neck;                      // the wide rule's neck bone (sm_wide.h), -1 none
    const Clip *demo[BRAWL_DEMO_COUNT];
    char demo_anim[BRAWL_DEMO_COUNT][32];  // each demo motion's animation (CHR0/VIS0) name
    // every animation of the motion file (the pose studio's list, brawl_model_motion_*): decoded on first use against
    // the model's skeleton (kept), each subaction's animation name (its parts). Render thread only.
    struct BrawlSkeleton *bskel;
    const Clip **mclip;            // [brawl_motion_count] NULL until decoded
    u8 *mbad;
    char (*sub_anim)[32];          // [nsubs]
    Vec3 rest_min, rest_max;       // model-space bounds at rest
    f32 load_ms;
    struct BrawlFighterMatAnim *mat_anim;   // the eyes' texture animations (brawl_model_materials), NULL none
    struct BrawlHairDesc *hair;    // the cape / hair / tail chains the render simulates (brawl_hair.h), NULL none
} BrawlFighterModel;

// Costumes: the character select's costume k is file number table[k] of the game's own costume
// table, read from the executable (muMenu::getFighterColorFileNo's; claim brawl.art.costume-order):
// Mario's are 00, 06, 03, 04, 05, 02. Without the executable (a loose-file overlay only), the files
// in number order. Count 0 if the kind has no files.
s32 brawl_costume_count(s32 kind);
// The file number (Fit<Name><NN>) of costume k, -1 if none.
s32 brawl_costume_file(s32 kind, s32 costume);
bool brawl_fighter_model_load(BrawlFighterModel *m, s32 kind, s32 costume, char *err, size_t errlen);
struct BrawlFs;
struct BrawlFighterFiles;
void brawl_fighter_model_free(BrawlFighterModel *m);

// An article's model (Mario's fireball, Cape, F.L.U.D.D. and water; claim brawl.art.draw): the MDL0 of ARC group `group` of
// `kind`'s Etc file (costume: of costume 00's file, F.L.U.D.D.), its textures from the group's own BRRES. Parts show as the
// model has them at rest (the articles use no model changer). Render thread only.
#define BRAWL_ART_MOTIONS 8   // BrawlArticleModel.chrs
typedef struct BrawlArticleModel {
    RmModel rm;                    // freed by the caller after upload
    BrawlMdl mdl;
    u32 *part;
    u16 *node;
    u8 *vis_rest;
    u8 *own[4];
    u32 nown;
    // A model whose motion file carries a CLR0 / SRT0 / PAT0 (the water of F.L.U.D.D.: the tube's colours fade over its life) keeps its
    // files, texture library and CPU model (rm is NOT freed by the caller then) to build each frame's materials. NULL otherwise.
    struct BrawlArtFiles *af;
    BrawlTexLib *tl;
    u32 *anim_draw;
    u32 nanim;
    struct BrawlHairDesc *hair;   // the flower's stalk chain (render-side secondary motion), NULL otherwise
    Skeleton skel;                // with the group's first CHR0 (the Trainer's ball: it opens): the bones as a core skeleton, the clip and TransN
    const Clip *chr;
    const Clip *chr_r;            // an entrance prop's EntryR clip (chr is its EntryL); NULL otherwise
    const Clip *chrs[BRAWL_ART_MOTIONS];   // a costume group's clip per motion (one animation file each: Kirby's Ivysaur hat); NULL none
    u8 *entry_own[2];             // ... its animation files (EntryL, EntryR), kept for their VIS0 (the barrel's planks go at the end of the burst)
    BrawlBres entry_bres[2];
    const u8 *entry_vis[2];
    u32 entry_vis_size[2];
    s16 transn;
} BrawlArticleModel;
// Mr. Game & Watch's props take his colour (the frame of his colour CLR0, brawl_gw_colour) from `group`'s bits 16..19.
#define BRAWL_ART_COLOUR_SHIFT 16
bool brawl_article_model_load(BrawlArticleModel *m, s32 kind, s32 group, bool costume);
// Mr. Game & Watch's colour for a costume (his costumes are frames of one CLR0, not files; 0 for everyone else).
s32 brawl_gw_colour(s32 kind, s32 costume);
// The materials of the animated parts at motion frame `frame` (up to `cap`): part[k] and the template mat[k] for mesh_set_part_material.
u32 brawl_article_model_materials(BrawlArticleModel *m, f32 frame, u32 *part, struct RmDraw *mat, u32 cap);
u32 brawl_article_model_parts(const BrawlArticleModel *m, u32 *parts);
// An entrance prop's visible parts at clip frame `frame` of its EntryL / EntryR VIS0 (the rest flags where it has none)
u32 brawl_article_model_parts_entry(const BrawlArticleModel *m, bool right, f32 frame, u32 *parts);   // parts[] at least mdl.ndraws
u32 brawl_article_model_parts_set(const BrawlArticleModel *m, u32 *parts, s32 sel);   // (a numbered material set: the Judge's panel)
void brawl_article_model_palette(const BrawlArticleModel *m, const RmMtx34 *world, struct Mat43 *pal);
bool brawl_article_model_pose(const BrawlArticleModel *m, f32 frame, const struct Mat43 *root, struct RmMtx34 *world);
// The same by an entrance prop's EntryL (right false) or EntryR clip (brawl_entry.h)
bool brawl_article_model_pose_entry(const BrawlArticleModel *m, bool right, f32 frame, const struct Mat43 *root, struct RmMtx34 *world);
// The same by the entrance prop's EntryL (right false) or EntryR clip (brawl_entry.h)
bool brawl_article_model_pose_entry(const BrawlArticleModel *m, bool right, f32 frame, const struct Mat43 *root, struct RmMtx34 *world);   // its first CHR0 (rest without one) under `root`
// The bones at `frame` of motion `motion`'s clip (chrs[]) under `root`; false when the model has none for it
bool brawl_article_model_pose_motion(const BrawlArticleModel *m, u32 motion, f32 frame, const struct Mat43 *root, struct RmMtx34 *world);
void brawl_article_model_free(BrawlArticleModel *m);

// The results screen's props (claim brawl.art.result-props): what a winner holds or brings beside its body in its victory poses, which no
// moveset script draws for the menus' posed fighters. Most come from Fit<Pac>Result.pac (Toon Link's Wind Waker and pig, Diddy Kong's Peanut
// Popguns, Meta Knight's mantle clips); Fox's blaster is his costume file's article model. Presentation only: the select screen's live
// fighter and the baked portraits draw them (models.c brawl_draw_result_props). A prop shows in a demo motion's frames [from, to) (to < 0: to
// its end), posed by `clip` (the Result file's type-4 child of group clip_group with that index; -1: at rest), its root on the owner's bone
// `bone` (each of up to two: Diddy Kong's two guns) or, with bone NULL, laid out from the owner's TopN by its clip.
#define BRAWL_RESULT_SHOWS 6
enum { BRAWL_RESULT_SRC_RESULT, BRAWL_RESULT_SRC_COSTUME };
typedef struct BrawlResultProp {
    s32 kind;                 // ftKind
    u8 src;                   // the model's file: BRAWL_RESULT_SRC_*
    s8 group;                 // its ARC group in that file (type 2 index 0)
    s8 clip_group;            // the Result file's group holding its clips (type 4), -1 none
    const char *bone[2];      // the owner's bones its root sits on; bone[0] NULL: TopN
    const char *hide[2];      // its own visibility nodes kept hidden (the parts another state of it shows), NULL none
    // demo -1 ends the list; hold: the clip at its last frame (a wait motion the Result file has no clip of: Olimar's Pikmin stay where
    // the win left them)
    struct { s8 demo, clip; s16 from, to; u8 hold; } show[BRAWL_RESULT_SHOWS];
    const char *name;         // what a baked portrait's `props` entry calls it (data/css/portrait_bake.toml), NULL none
} BrawlResultProp;
// The props of ftKind `kind` (*n of them), NULL none
const BrawlResultProp *brawl_result_props(s32 kind, u32 *n);
// The group a render-side model key uses for prop `i` of a kind (brawl_article_model_load(kind, BRAWL_ART_GROUP_RESULT | i << 8, false))
#define BRAWL_ART_GROUP_RESULT 242

// A Subspace Emissary enemy's model (research/brawl/subspace.md): adventure_common.arc's `EnmPrimBrres` (child 2k + 1 of enemy kind k: the model, its textures, one CHR0
// per subaction) and the motion of each subaction of the enemy's BrawlEnemyData (clip[sub]; NULL: none). Render thread only.
struct BrawlEnemyData;
typedef struct BrawlEnemyModel {
    BrawlArticleModel am;           // model, skeleton, parts (am.chr unused)
    const Clip *clip[128];          // by subaction (BEN_MAX_SUB)
    u8 moves[128];                  // the subaction moves the character (its TransN track is the sim's: kept at rest)
    u32 nsub;
    // what it holds in its hand, drawn at its rest pose on `held_bone` of the enemy's skeleton: the Sword Primid's beam sword (the Brres's group 10 model,
    // WpnPrimBeamSword; held.mdl.nbones 0: nothing held). claim brawl.enemy.held-model
    BrawlArticleModel held;
    s16 held_bone;
    // the weapons' models by descriptor (BrawlEnemyData.wpn: the Brres's group 10 + the descriptor's model word; claim brawl.enemy.weapon-model), at rest or by the model file's own
    // first motion (wpn_clip: NULL none); wpn_ok[k] 0: the descriptor has no model (the flames)
    BrawlArticleModel wpn[4];
    const Clip *wpn_clip[4];
    u8 wpn_ok[4];
    // each subaction's VIS0 (the motion file's AnmVis of the same name: the parts its motion shows; Tabuu's weapons, wings and giant form are hidden by
    // them), over the model's rest flags; vis[sub] NULL: none (the rest flags). vis_bres[sub] is the motion file, held in vis_own[sub]
    const u8 *vis[128];
    u32 vis_size[128];
    BrawlBres vis_bres[128];
    u8 *vis_own[128];
    // Material animations (Tabuu; research/brawl/tabuu.md section 14, claim brawl.tabuu.material-anim): the colour loop and the texture scroll the module plays on
    // the enemy's own clock (the subaction slots that hold only a CLR0 / an SRT0: CollarAnime, UvAnime) and each subaction's motion-file CLR0 (clr[sub], the file
    // held in vis_own) at its motion frame over the loop. A model with any keeps its MDL0 file, texture library and CPU model (keep_rm: am.rm is not freed after
    // the upload) to rebuild the animated parts' materials each frame (brawl_enemy_model_materials). nanim 0: none
    const u8 *loop_clr, *loop_srt;
    BrawlBres loop_clr_bres, loop_srt_bres;
    const u8 *clr[128];
    BrawlBres clr_bres[128];
    u8 *mat_own[3];                 // the Brres archive's bytes (its parse's copy) and the two loops' files
    u8 *kept[8];                    // the archive's children it unpacked (the model, its textures)
    u32 nkept;
    struct BrawlTexLib *tl;
    u32 *anim_draw;
    u32 nanim;
    bool keep_rm;
} BrawlEnemyModel;
bool brawl_enemy_model_load(BrawlEnemyModel *m, s32 kind, const struct BrawlEnemyData *d);
// (set / nset: node values the enemy's code sets over the motion, brawl_enemy_view_nodes; NULL / 0 none)
struct BrawlNodeSet;
bool brawl_enemy_model_pose(const BrawlEnemyModel *m, s32 sub, f32 frame, const struct Mat43 *root, const struct BrawlNodeSet *set, u32 nset, struct RmMtx34 *world);
// The parts to draw in subaction `sub` at motion frame `frame` (its VIS0 over the rest flags); parts[] holds at least am.mdl.ndraws
u32 brawl_enemy_model_parts(const BrawlEnemyModel *m, s32 sub, f32 frame, u32 *parts);
// The animated parts' materials (BrawlEnemyModel.nanim > 0) in subaction `sub` at motion frame `frame`, the loops at `clock` (the enemy's own frames): part[k] and the
// template mat[k] for mesh_set_part_material, up to `cap`; 0 without material animations
u32 brawl_enemy_model_materials(BrawlEnemyModel *m, s32 sub, f32 frame, f32 clock, u32 *part, struct RmDraw *mat, u32 cap);
// The weapon model of descriptor k posed by its own motion at `frame` (rest without one) under `root`; false without a model
bool brawl_enemy_wpn_pose(const BrawlEnemyModel *m, u32 k, f32 frame, const struct Mat43 *root, struct RmMtx34 *world);
void brawl_enemy_model_free(BrawlEnemyModel *m);

// The parts to draw in subaction `sub` (-1: none; its model-changer events) whose motion is `anim`
// (the CHR0/VIS0 name; NULL or "": no VIS0) at animation frame `frame`. parts[] holds at least
// mdl.ndraws. Returns the count.
u32 brawl_model_parts(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 *parts);
// The same with the code-set visibility of switch 1 (soVisibilityModule.set(1, group): Yoshi's egg shell): `sw1` = group + 1, 0 none; applied before the motion's events
u32 brawl_model_parts_vis(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 sw1, const u8 *vis_ev, u32 *parts);
// The same with the pose (world[mdl.nbones]): eye meshes the visibility hid stay drawn while the
// motion still has the head at full size (shrinking neck, Tails's jump ball; see brawl_model.c)
u32 brawl_model_parts_vis_world(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 sw1, const u8 *vis_ev,
                                const RmMtx34 *world, u32 *parts);
u32 brawl_model_parts_sw1(const BrawlFighterModel *m, s32 sub, const char *anim, f32 frame, u32 sw1, u32 *parts);
// The materials of motion `anim` (the CHR0 name) at animation frame `frame`: its texture animations
// (PAT0, SRT0, CLR0 of that name in the motion file; the eyes and their blinks) as templates for
// mesh_set_part_material, one per part some motion animates (a motion without one: the material as the
// model has it). NULL if no motion animates the model's materials. Valid until the next call on m;
// render thread only (it changes m's evaluation state).
typedef struct BrawlFighterMats { u32 n; const u32 *part; const RmDraw *mat; } BrawlFighterMats;
const BrawlFighterMats *brawl_model_materials(BrawlFighterModel *m, const char *anim, f32 frame);
const BrawlFighterMats *brawl_model_egg_materials(BrawlFighterModel *m, f32 frame);   // Yoshi's shield egg (CLR0 frame 0..100), NULL none
// Bone world matrices -> palette (pal[mdl.skin.nslots]).
void brawl_model_palette(const BrawlFighterModel *m, const RmMtx34 *world, struct Mat43 *pal);

// The wide rule's factor for the menu poses (brawl_demo_pose and brawl_clip_pose): the theme's, set by the frontend; 1 = off (render thread only).
void brawl_model_set_wide(f32 k);
void brawl_model_wide_off_this_thread(bool off);   // this thread's menu poses unstretched (the decal tee's build)
// A demo motion at `time` frames (loops if the clip does, else holds its end), TopN at pos, facing
// the camera (+z) turned by rot_y radians, scaled by `scale`. world[mdl.nbones]. False without that
// motion (the rest pose is still written). *sub/*anim/*frame: what brawl_model_parts should show.
bool brawl_demo_pose(const BrawlFighterModel *m, s32 demo, f32 time, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world,
                     s32 *sub, const char **anim, f32 *frame);
f32 brawl_demo_length(const BrawlFighterModel *m, s32 demo);
// Any clip posed the same way (brawl_demo_pose's arithmetic, TransN kept at rest), false without one.
bool brawl_clip_pose(const BrawlFighterModel *m, const Clip *cl, f32 time, Vec3 pos, f32 rot_y, f32 scale, RmMtx34 *world);
// The motion file's animations (its CHR0s): how many, the i-th's name ("Wait1", "AppealHiR"), its clip decoded on
// first use (NULL if it doesn't decode), and the first subaction playing an animation (-1 none: its parts as at rest).
s32 brawl_model_motion_count(const BrawlFighterModel *m);
const char *brawl_model_motion_name(const BrawlFighterModel *m, s32 i);
const Clip *brawl_model_motion_clip(BrawlFighterModel *m, s32 i);
s32 brawl_model_motion_sub(const BrawlFighterModel *m, const char *anim);
s32 brawl_model_sub_motion(const BrawlFighterModel *m, s32 sub);   // the motion (index) a subaction plays, -1 none

// --- stages ---
typedef struct BrawlStageModel {
    char name[32];
    RmModel rm;                    // freed after the upload (brawl_stage_model_drop_rm); the rest stays
    u32 nparts;
    u32 *parts;                    // the parts visible at frame 0 near the playfield, in draw order (tools)
    u32 nbg;
    u32 *bg;                       // the parts visible at frame 0 far away (skyboxes, backdrops)
    u32 nmodels;
    u32 npal;                      // palette slots of every model (each model's bones after the previous')
    BrawlMdlStats st;
    f32 load_ms;
    struct BrawlStageAnim *anim;   // the stage file, models, animations and scene (brawl_stage_eval)
    s32 shadow_tex[4];             // the textures of the shadowed materials (BrawlMdlDraw.shadow_tex1): the frontend binds the fighters' shadow to them
    u32 nshadow_tex;
} BrawlStageModel;
#define BRAWL_STAGE_FAR 20000.0F
// name as on the disc: "FINAL", "BATTLEFIELD", "VILLAGE_00_en", ...
bool brawl_stage_model_load(BrawlStageModel *m, const char *name, char *err, size_t errlen);
void brawl_stage_model_free(BrawlStageModel *m);
void brawl_stage_model_drop_rm(BrawlStageModel *m);
// The material name of a part (tools).
const char *brawl_stage_part_name(const BrawlStageModel *m, u32 part);

// The stage at `frame` of its clock (render-side; the caller's frame, e.g. the match's tick): the
// palette (every model posed by its CHR0), the visible parts (VIS0) near and far, each part's light set
// and fog (the materials' SCN0 indices, -1 none), and the animated materials' templates this frame
// (CLR0/SRT0/PAT0; mesh_set_part_material). Valid until the next call.
typedef struct BrawlStageFrame {
    const struct Mat43 *pal;
    u32 npal;
    const u32 *parts, *bg;
    u32 nparts, nbg;
    const u32 *all;                   // the near and far parts together, in the game's draw order (one list, one depth range:
    u32 nall;                         // the asset browser, the backdrops); parts and bg keep that order within each
    const s8 *part_lset, *part_fog;   // per RmPart
    u32 nmat;
    const u32 *mat_part;
    const RmDraw *mat;
    bool scene;                       // the stage has a scene (SCN0): brawl_stage_lights / _fog
} BrawlStageFrame;
const BrawlStageFrame *brawl_stage_eval(BrawlStageModel *m, f32 frame);
// The stage's models its module drives (brawl_gimmick.h brawl_gimmick_present), for the next brawl_stage_eval: each names a
// model; it is hidden, posed by its clip `clip` (NULL: at rest) at `frame` instead of the stage clock, and/or turned by rot_deg
// about z around (px, py). A model no entry names goes back to the stage clock. The clips are looked up once by name.
typedef struct BrawlStageOverride {
    const char *model;
    bool hide, have_frame, have_rot;
    const char *clip;
    f32 frame, rot_deg, px, py;
    bool tint;             // the model's material `tint_mat` takes TEV colours 0 and 1 from tev[0], tev[1] (RGBA bytes)
    u8 tev[2][4];
    bool tint2;            // and its second, `tint2_mat`, from tev2 (off: the file's own colours)
    u8 tev2[2][4];
} BrawlStageOverride;
void brawl_stage_set_overrides(BrawlStageModel *m, const BrawlStageOverride *ov, u32 n);
// The same with the stage logic's pose of this frame (brawl_ground.h brawl_gr_pose: the models' own clips, offsets, visibility,
// the props placed at another model's bones, the hidden bones and the scene); pose NULL is brawl_stage_eval.
struct BrawlGrPose;
const BrawlStageFrame *brawl_stage_eval_pose(BrawlStageModel *m, f32 frame, const struct BrawlGrPose *pose);

// The scene's light set `set` and fog `fog` at `frame` (SCN0: the first scene of the stage's scene
// files; its lights in world space, directional ones as the unit direction toward the light). False
// without a scene or that entry (out then holds a white ambient and no lights / no fog).
enum { BRAWL_LIGHT_POINT, BRAWL_LIGHT_INFINITE, BRAWL_LIGHT_SPOT };
#define BRAWL_MAX_LIGHTS 8
typedef struct BrawlLight {
    u8 type;                       // BRAWL_LIGHT_*
    bool spec;                     // also a specular light (spec_col, shininess)
    f32 col[3], spec_col[3];
    Vec3 pos, dir;
    f32 a[3], k[3];                // GX angle and distance attenuation
    f32 shininess;
} BrawlLight;
typedef struct BrawlLightSet {
    f32 amb[3];
    bool have_amb;
    u32 n;
    BrawlLight l[BRAWL_MAX_LIGHTS];
} BrawlLightSet;
typedef struct BrawlFog { u32 type; f32 start, end, col[3]; } BrawlFog;   // type: GX fog type
bool brawl_stage_lights(const BrawlStageModel *m, f32 frame, s32 set, BrawlLightSet *out);
bool brawl_stage_fog(const BrawlStageModel *m, f32 frame, s32 fog, BrawlFog *out);
// The same for any SCN0 of a BRRES (no stage needed; `frame` is the scene's own frame).
bool brawl_scn_lights(const BrawlBres *f, const u8 *scn, f32 frame, s32 set, BrawlLightSet *out);
bool brawl_scn_fog(const BrawlBres *f, const u8 *scn, f32 frame, s32 fog, BrawlFog *out);

// --- scene cameras (a scene's SCN0 ResAnmCamera entries, any SCN0 of a BRRES; no stage needed) ---
// view is the world -> eye matrix (row-major 3x4, the eye looks down -z), as ogws Camera::GetCameraMtx makes it.
typedef struct BrawlSceneCamera {
    bool aim, ortho;
    Vec3 pos, target;              // target: the aim point (aim) or the rotation in degrees (!aim)
    f32 twist, fovy, ortho_height, aspect, znear, zfar;
    f32 view[3][4];
} BrawlSceneCamera;
u32 brawl_scn_frames(const u8 *scn, bool *loop);
u32 brawl_scn_camera_count(const BrawlBres *f, const u8 *scn);
const char *brawl_scn_camera_name(const BrawlBres *f, const u8 *scn, u32 i);
bool brawl_scn_camera(const BrawlBres *f, const u8 *scn, u32 i, f32 frame, BrawlSceneCamera *out);

// --- menu scenes ---
// A menu's own 3D scene (the character select's backdrop, research/ui_backdrops.md) as a stage model: the models named
// in models[n] from the BRRES that is child `index` (type 1) of the archive `path` (the menus' .pac, decompressed whole
// when it is compressed), each animated by the CHR0 / VIS0 / CLR0 / SRT0 / PAT0 its entry names (NULL: none of that
// kind), and the scene (SCN0) of the archive's BRRES child `scn_index` (-1: none). brawl_stage_eval then poses and
// animates it at a frame of its clock (the animations' own frames: a menu has no stage clock offset), brawl_stage_lights
// and brawl_stage_camera read its scene. Its textures come from the models' BRRES (then the archive's other ones).
// `index` | BRAWL_MENU_MODELDATA: the archive's model-data child (type 2) instead (the "challenger approaching" screen's: challenger.c).
#define BRAWL_MENU_MODELDATA 0x10000
typedef struct BrawlMenuModel { const char *model, *chr, *vis, *clr, *srt, *pat; } BrawlMenuModel;
bool brawl_menu_scene_load(BrawlStageModel *m, const char *path, s32 index, const BrawlMenuModel *models, u32 n, s32 scn_index,
                           char *err, size_t errlen);
// The scene's camera `cam` (SCN0; the menus' are constant: position, aim, vertical field of view in degrees, the
// aspect ratio it was made for, near and far), read as an aimed camera (BrawlSceneCamera.target the aim point; `view` not
// filled). False without a scene or that camera.
bool brawl_stage_camera(const BrawlStageModel *m, s32 cam, BrawlSceneCamera *out);
// One model of a menu scene (the k-th of the `models` brawl_menu_scene_load named) at its own frame per animation kind, as the
// game's MuObject sets them apart (the info HUD's digits: the texture pattern shows a digit, the colour the damage, the bones a
// clip): its palette slots written into pal (the scene's palette, m->npal), its visible parts into parts (at least its draw
// count), its animated materials' templates into mat_part / mat (at most capmat, *nmat of them). Returns the part count.
typedef struct BrawlMenuFrames { f32 chr, vis, clr, srt, pat; } BrawlMenuFrames;
u32 brawl_menu_model_eval(BrawlStageModel *m, u32 k, const BrawlMenuFrames *f, struct Mat43 *pal, u32 *parts, u32 *mat_part,
                          struct RmDraw *mat, u32 capmat, u32 *nmat);
// Node `bone`'s world matrix (model space) of model k posed at CHR0 frame `chr`; false without that node.
bool brawl_menu_model_node(BrawlStageModel *m, u32 k, const char *bone, f32 chr, struct Mat43 *out);
// Replaces texture `tex`'s pixels (the TEX0 name a model of m uses) before the upload, while m->rm is held: a swapped-in
// texture (the info HUD's portrait, the game's changeMaterialTex). False if no model uses it.
bool brawl_stage_model_set_texture(BrawlStageModel *m, const char *tex, const RmImage *im);

// --- UI art ---
// The art's output version for the import cache (models.c caches the decoded images, keyed by the
// disc and this): bump it whenever what these loaders return changes.
#define BRAWL_ART_CACHE_VERSION 1u
// The menus' fighter id (the char_bust / InfStc / InfFace numbering), -1 if the kind has none.
s32 brawl_menu_id(s32 kind);
#define BRAWL_KIND_NANA 0x10       // no files of her own: Popo's costume file's second model
// Character select render of a costume (menu/common/char_bust_tex).
bool brawl_portrait_load(s32 kind, s32 costume, RmImage *out);
// Character select cell icon (sc_selcharacter MenSelchrChrFace).
bool brawl_css_icon_load(s32 kind, RmImage *out);
// Stock icon of a costume (sc_selcharacter InfStc).
bool brawl_stock_icon_load(s32 kind, s32 costume, RmImage *out);
// In-match portrait of a costume (info/portrite InfFace).
bool brawl_hud_face_load(s32 kind, s32 costume, RmImage *out);
// The stage select's art (menu2/sc_selmap_en.pac: MenSelmapPrevbase, MenSelmapIcon) for a stage by its disc
// name ("FINAL", "BATTLEFIELD", ...; NULL: the Random tile's), STAGE_ART_PREVIEW or STAGE_ART_ICON.
bool brawl_stage_select_art(const char *stage, s32 which, RmImage *out);

// A menu file's textures through any file source (a variant's art over the disc): a BRRES,
// or an ARC whose BRRES children (two levels of nested ARCs too) hold them. Opened once, then searched by
// texture name as often as needed; NULL if the file is absent or neither.
typedef struct BrawlMenuFile BrawlMenuFile;
struct BrawlFs;
BrawlMenuFile *brawl_menu_file_open(const struct BrawlFs *fs, const char *path);
// Texture `tex` (its palette by the same name), from the first BRRES that has it.
bool brawl_menu_file_image(const BrawlMenuFile *f, const char *tex, RmImage *out);
void brawl_menu_file_close(BrawlMenuFile *f);

// --- asset models (the asset browser: research/assets.md, brawl_assets.h) ---
// One MDL0 of one BRRES inside an archive of the disc, as a stage model (brawl_stage_eval poses and animates it on its own
// clock, from frame 0): `path` under files/ ("stage/melee/STGBATTLEFIELD.PAC"), `arcpath` the BRRES's child path through
// the nested ARCs ("1.1/2.11": "<type>.<index>" per level, "~<n>" for the n-th child of the same type and index, redirect
// entries not counted), `model` the MDL0's name. Its textures come from its own BRRES, then the ARC's other BRRES. Its
// own animations (CHR0 / VIS0 / CLR0 / SRT0 / PAT0 named after it) play by default. Render thread only; free with
// brawl_stage_model_free.
bool brawl_asset_model_load(BrawlStageModel *m, const char *path, const char *arcpath, const char *model, char *err, size_t errlen);
// Its clips: the CHR0s of its BRRES, then those of the ARC's animation BRRES (type 4: an enemy's or an item's motions).
u32 brawl_asset_model_clip_count(const BrawlStageModel *m);
bool brawl_asset_model_clip_info(const BrawlStageModel *m, u32 k, const char **name, f32 *frames, bool *loops);
// Pose it by clip k from now on (-1: its own animation again). False if the clip doesn't load.
bool brawl_asset_model_set_clip(BrawlStageModel *m, s32 k);
// Its MDL0 (bones and draw calls: BrawlMdlDraw.part / .vis map the RmModel's parts to nodes).
const BrawlMdl *brawl_asset_model_mdl(const BrawlStageModel *m);
