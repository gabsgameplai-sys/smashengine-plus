// sm4sh_model.h — Smash 4 (Wii U) fighter and stage models and UI art from the resource archive into
// the shared render model (engine/render/rmodel.h), plus the render-side helpers the frontend needs to
// pose them (FRONTEND §3.5, §3.6). Render-side only (library sm4shrender): nothing here is read by the
// sim and nothing here is sim state.
//
// Each asset comes from one entry function taking the archive (Sm4shFs, sm4sh_fs.h) and returning a
// self-contained CPU-side result, so an on-disk import cache can sit in front of any of them:
//   sm4sh_fighter_model_import  fighter/<name>/model/body/c<NN>/{model.nud, model.nut, model.vbn}
//   sm4sh_stage_model_import    stage/melee/<folder>/model/<part>/{model.nud, .nut, .vbn} (+ animation/)
//   sm4sh_art_import            ui/replace[/append]/chr/<set>/<set>_<UiName>_<NN>.nut
// (claims sm4sh.model.*, sm4sh.stage.models, sm4sh.art.*).
//
// Fighters: bone i is the costume's VBN bone i (model space: the VBN rest pose is the bind pose).
// Vertices stay in model space and skin through RmSkin: a skinned mesh's vertex blends up to four
// bones (each times its inverse bind matrix), a single-bound mesh follows its bone the same way, so
// the palette is world(bone) x inverse bind(bone) (claim sm4sh.model.skinning). Each NUD mesh is one or
// more palette groups (RmModel parts, Sm4shPaletteGroup).
// Visibility (claim sm4sh.model.mta-visibility): the costume folder's material_anime_<set>.pac files
// (eyelid, face, eye, hand, body; each "<set>_lang" merged into its set: the results screen's faces, claim
// sm4sh.model.mta-lang) hold MTA material animations whose visibility tracks switch the "_VIS_O_OBJ"
// expression meshes (faces, eyes, blinks, mouths, hands) and whose NU_colorSamplerUV tracks move the eyes'
// irises (claim sm4sh.model.mta-uv: sm4sh_model_uv_at): per set a default.mta (the eyelid set's loops the
// blink) and one MTA per animation. A mesh any MTA names starts from the defaults at frame 0; per frame
// each set plays the current animation's MTA at the motion's frame, else its default. Meshes no MTA names (props the ACMD Model_Changer command switches
// through tables in native code, which aren't read) show unless their name marks them as an
// alternative or a prop (sm4sh_mesh_default_visible; claim sm4sh.model.visibility, approximated).
//
// Materials (tier 2, approximated; claim sm4sh.fmt.nud-material): the first pass's diffuse map (the
// first texture when the flags' bit 0 says there is one) through NU_colorSamplerUV's scale and offset,
// a second diffuse layer under it where the material has one (the eyes: the iris over the eye white),
// times channel 0 and the vertex colour (0x7F = 1.0), as an RM_STAGED program lit per pixel (RM_PIXEL:
// the normal map found by its content, NU_specularColor/NU_specularParams as the specular and its
// roughness, NU_fresnelColor as the rim; claims sm4sh.model.shading, sm4sh.model.normal-map); the blend
// factors, alpha test and cull mode map to the mesh pass's. Sphere, ramp, AO and the other passes are
// not drawn.
#pragma once
#include "rmodel.h"
#include "sm4sh_anim.h"
#include "sm4sh_fs.h"

typedef struct Sm4shModelMesh {
    char name[64];
    u32 first_group, ngroups;   // its palette groups (parts)
    u8 visible;        // default visibility (the material animations' defaults, else sm4sh_mesh_default_visible)
    u8 eye, lid;       // "<x>_Eye_VIS": hidden while the "<x>_Blink_VIS" closed-eyelid mesh of the same <x> shows (both: <x>'s key, 0 none)
    u8 skinned;        // bone flag 4
    s16 single_bind;
} Sm4shModelMesh;

// A palette group: one RmModel part whose vertices name local palette slots 0..n-1, local slot k being
// the model's skin slot group_slot[first + k]. A fighter blends far more distinct bone/weight sets than
// the mesh pass's palette holds (Duck Hunt: ~3500), so a mesh is split into groups of at most
// RM_MAX_BONES, each drawn with its own palette.
typedef struct Sm4shPaletteGroup { u32 part, first, n; } Sm4shPaletteGroup;

typedef struct Sm4shModelStats {
    u32 meshes, polys, verts, tris, textures, tex_fail, mats, blend, alpha_test, no_diffuse, diffuse2;
    u32 unknown_vtype, unknown_prim, slots;
} Sm4shModelStats;

typedef struct Sm4shFighterModel {
    char name[32];                 // fighter folder ("mario")
    s32 costume;
    RmModel rm;                    // freed by the caller after upload; the rest stays
    RmSkin skin;                   // joints = the VBN's bones; every distinct blend
    u32 ngroups;
    Sm4shPaletteGroup *group;
    u16 *group_slot;
    u32 nbones;
    char (*bone_name)[64];
    s16 *parent;
    RmMtx34 *bind;                 // bind (rest) world matrices, model space
    u32 nmeshes;
    Sm4shModelMesh *mesh;
    Vec3 rest_min, rest_max;       // model-space bounds of the default-visible meshes
    Sm4shModelStats st;
    f32 load_ms;
    struct Sm4shVis *vis;          // the material animations' visibility tracks (NULL: none)
    u32 ncon;
    RmConstraint *con;             // the helper bones' constraints (model.nhb), applied by sm4sh_model_palette
    // the texture labels' inputs (sm4sh_skin.h): each RmModel texture's NUT hash (0 unknown), each draw's material
    // flags (SM4SH_DRAW_*)
    u32 *tex_hash;
    u32 ntexhash;
    u8 *draw_flags;
    // the draws whose colour UV (NU_colorSamplerUV: the eyes' irises) the material animations move, at most 64
    u32 nuvdraw;
    struct Sm4shUvDraw { u32 draw, hash; f32 base[4]; } *uvdraw;   // RmModel draw index, material hash, the NUD's value
    // an item's texture pattern (item/<..>/model/body/c00/material_anime_item0/Itm<Name>PtnAnm.mta: Peach's turnip's faces): the
    // draws whose map shows it and the RmModel texture of each of its frames (at most 8 draws, 16 frames); sm4sh_model_pattern_tex
    u32 npatdraw;
    struct Sm4shPatDraw { u32 draw; u8 slot; } patdraw[8];
    u32 npattex;
    s32 pattex[16];
    // Bayonetta's suit going and coming back (body_anim's materials with an animated NU_alphaBlendParams; claim sm4sh.bayonetta.weave-suit):
    // the draws and the stage whose constant's alpha carries the suit's share (sm4sh_model_weave_k); at most 8
    u32 nweavedraw;
    struct Sm4shWeaveDraw { u32 draw; u8 stage; } weavedraw[8];
} Sm4shFighterModel;
enum { SM4SH_DRAW_SOFT = 1 };
// The RmModel texture an item's pattern (Sm4shFighterModel.pattex) shows at `frame` (its last frame past the end), -1 when it has none.
s32 sm4sh_model_pattern_tex(const Sm4shFighterModel *m, s32 frame);      // the material lights softly (NU_softLightingParams: skin)

// Whether a fighter folder is one of the Mii fighters (miifighter, miiswordsman, miigunner), whose head the import
// adds (miihead.h: a head of our own; claim sm4sh.mii.head).
bool sm4sh_is_mii(const char *fighter);
// The Mii DLC costumes (claim sm4sh.mii.dlc-costumes): a Mii's costume k is c00 / c01 (k 0 / 1) and then the class's DLC outfits
// (k - 2): sm4sh_mii_costume_count is 0 for a fighter that is not a Mii, else its costumes; sm4sh_mii_costume gives costume k's
// body folder number, its headgear (miihat/<hat>, NULL none) and short name (NULL for c00 / c01). False for a fighter that is not a Mii.
s32 sm4sh_mii_costume_count(const char *fighter);
bool sm4sh_mii_costume(const char *fighter, s32 costume, s32 *folder, const char **hat, const char **label);
// The game's own guest Mii head (a trophy's, claim sm4sh.mii.trophy-head) as a model of its own in the head's space (HeadN's rest point at
// the origin, +y up, +z the face's front, every vertex on palette slot 0; the hats' space): the class's (SM_MII_*) guest, with `other`
// the other one (sm4sh_model.c mii_figure), without its hair unless `hair`. False (out empty) when the trophy isn't there. Ultimate's
// Miis wear it too when Smash 4 is present (models.c).
bool sm4sh_mii_head_model(Sm4shFs *fs, s32 cls, bool other, bool hair, RmModel *out);
// The number of costumes (model/body/c00, c01, ... that exist), 0 if the fighter has none.
s32 sm4sh_costume_count(Sm4shFs *fs, const char *fighter);
// The data's colour of select-screen costume slot `slot` (R.O.B.'s first two are swapped: sm4sh_model.c); the slot itself for the rest.
s32 sm4sh_costume_colour(const char *fighter, s32 slot);
bool sm4sh_fighter_model_import(Sm4shFs *fs, const char *fighter, s32 costume, Sm4shFighterModel *m, char *err,
                                size_t errlen);
void sm4sh_fighter_model_free(Sm4shFighterModel *m);
// Whether a mesh shows by default (by its name).
bool sm4sh_mesh_default_visible(const char *mesh_name);
// The default-visible palette groups (groups[] holds at least ngroups). Returns the count.
u32 sm4sh_model_groups(const Sm4shFighterModel *m, u32 *groups);
// The visibility row of an animation by name ("Wait1", "AttackS4S"), or of a motion kind (the sim's
// motion.mtable index); -1 when its material animations don't touch visibility.
s32 sm4sh_model_vis_anim(const Sm4shFighterModel *m, const char *anim);
s32 sm4sh_model_vis_motion(const Sm4shFighterModel *m, s32 kind);
// The visibility row of an animation by its name's CRC-32 (lowercased: Sm4shArticleMotions.hash), -1 none (an article's own material_anime/*.mta).
s32 sm4sh_model_vis_crc(const Sm4shFighterModel *m, u32 crc);
// The palette groups shown in visibility row `row` (-1: none) at animation frame `frame`, the sets
// without one at their default (the blink loop at `clock`: a free-running frame count, 0 eyes open).
u32 sm4sh_model_groups_at(const Sm4shFighterModel *m, s32 row, f32 frame, f32 clock, u32 *groups);
// The same with a per-mesh choice over it (force[i]: 0 as it is, 1 shown, 2 hidden; NULL none): the props an expression script's Model_Changer shows.
u32 sm4sh_model_groups_force(const Sm4shFighterModel *m, s32 row, f32 frame, f32 clock, const u8 *force, u32 *groups);
// The animated colour UVs (claim sm4sh.model.mta-uv) for the same row, frame and clock: out[i] is draw
// m->uvdraw[i].draw's texture matrix for its colour map (RmDraw.texmtx[0], mesh_set_draw_texmtx). Returns m->nuvdraw.
u32 sm4sh_model_uv_at(const Sm4shFighterModel *m, s32 row, f32 frame, f32 clock, f32 (*out)[6]);
// Bone world matrices (world[nbones]) -> every skin slot's matrix (pal[skin.nslots]), the helper bones'
// constraints applied first (on a copy; claim sm4sh.fmt.nhb: rmodel.h rm_constraints_apply).
void sm4sh_model_palette(const Sm4shFighterModel *m, const RmMtx34 *world, struct Mat43 *pal);
// Group g's palette (local[group[g].n]) from the skin slots' matrices.
void sm4sh_model_group_palette(const Sm4shFighterModel *m, u32 g, const struct Mat43 *pal, struct Mat43 *local);
// A model bone's index by name, -1 if none.
s32 sm4sh_model_bone(const Sm4shFighterModel *m, const char *name);

// The results screen's motions (fighter/<name>/motion/bodyresult: claim sm4sh.model.demo-motions),
// and the character select's (the wait loop and the taunts facing right, from motion/body like the
// match's), decoded on a costume's own skeleton so they pose that costume's model.
enum { SM4SH_DEMO_WIN1, SM4SH_DEMO_WIN1_WAIT, SM4SH_DEMO_LOSE,
       SM4SH_DEMO_WAIT, SM4SH_DEMO_APPEAL_HI, SM4SH_DEMO_APPEAL_S, SM4SH_DEMO_APPEAL_LW, SM4SH_DEMO_COUNT };
typedef struct Sm4shDemoClips {
    Sm4shSkeleton *sk;
    const Clip *clip[SM4SH_DEMO_COUNT];   // NULL where the fighter has none
    f32 len[SM4SH_DEMO_COUNT];            // last frame
    // every animation of motion/body, bodyresult and bodyentry (the pose studio's list, sm4sh_motion_*): the main
    // packs' names (body's first; a name in two folders is body's), decoded on first use with their part packs
    char fighter[32];
    u32 nmot;
    char (*mot_name)[40];                 // [nmot] the animation's name ("Wait1", "Win2Wait", "EntryR")
    u8 *mot_folder;                       // [nmot] SM4SH_MOT_*
    const Clip **mot_clip;                // [nmot] NULL until decoded (mot_bad: it doesn't decode)
    u8 *mot_bad;
} Sm4shDemoClips;
enum { SM4SH_MOT_BODY, SM4SH_MOT_RESULT, SM4SH_MOT_ENTRY };
bool sm4sh_demo_load(Sm4shFs *fs, const char *fighter, s32 costume, Sm4shDemoClips *out);
void sm4sh_demo_free(Sm4shDemoClips *d);
// Motion i of the list decoded on first use (its packs read again through fs, the fighter's files: render thread
// only), NULL when it doesn't decode.
const Clip *sm4sh_motion_clip(Sm4shFs *fs, Sm4shDemoClips *d, u32 i);
// Any clip on the costume's skeleton, posed as sm4sh_demo_pose poses a demo motion.
bool sm4sh_clip_pose(const Sm4shFighterModel *m, const Sm4shDemoClips *d, const Clip *c, f32 frame, RmMtx34 *world);
// The skeleton at rest through the same steps (the wide rule's stretch on): the skin studio's shirt sheets' T-pose.
bool sm4sh_rest_pose(const Sm4shFighterModel *m, const Sm4shDemoClips *d, RmMtx34 *world);
// The model's bones' world matrices (model space, in place: TransN's travel taken out) for a demo motion
// at `frame`; false without that motion.
// The wide rule's factor for the menu poses (sm4sh_demo_pose and sm4sh_clip_pose): the theme's, set by the frontend; 1 = off (render thread only).
void sm4sh_model_set_wide(f32 k);
void sm4sh_model_wide_off_this_thread(bool off);   // this thread's menu poses unstretched (the decal tee's build)
bool sm4sh_demo_pose(const Sm4shFighterModel *m, const Sm4shDemoClips *d, s32 demo, f32 frame, RmMtx34 *world);

// --- stages ---
typedef struct Sm4shStageModel {
    char name[48];
    RmModel rm;
    u32 nparts;
    u32 *parts;                    // near the playfield, in draw order
    u32 nbg;
    u32 *bg;                       // far away (sky domes, backdrops), in draw order
    u32 nmodels;                   // model folders read
    char (*model_name)[64];        // [nmodels] their names; model k's parts are RmModel parts
    u32 *model_first_part, *model_nparts;   // [model_first_part[k], + model_nparts[k])
    u32 rm_nparts;                 // the RmModel's parts (the palette's slots: part k uses slot k)
    Sm4shModelStats st;
    f32 load_ms;
    struct Sm4shStageAnim *anim;   // the animated folders (sm4sh_stage_eval); kept after the upload
    struct Sm4shStageMta *mta;     // the folders' material animations (sm4sh_stage_mta_eval); kept after the upload
    struct Sm4shStageLight *light; // animation/light.bin (NULL when the stage has none); kept after the upload
    struct Sm4shStageFog *fog;     // the fogged draws and their colours (sm4sh_stage_fog_eval); kept after the upload
    struct Sm4shStageFlare *flare; // the lens flare (sm4sh_stage_flare_eval; NULL: the stage has none); its rm is uploaded apart
    RmModel *glare;                // the sun glare's quad (sm4sh_stage_glare_eval; NULL: none); uploaded apart
    // each RmModel part's bone in its own model folder's VBN (the mesh's single bind, else the heaviest bone of its first
    // weighted vertex; -1 none): the asset catalogue's per-bone pieces (sm4sh_assets.h)
    s16 *part_bone;
    u32 npart_bone;
    f32 (*part_org)[3];            // [npart_bone] each part's bone's place at the pose its vertices are baked at (frame 0), in the folder's space
    u8 *part_dummy;                // [npart_bone] 1: the part is a "dummy..." mesh (an effect model's carrier: its emitter set rides the bone)
    u8 *part_set;                  // [npart_bone] each RmModel part's light set in light.bin (its folder's model.xmb lightset + 1)
    f32 set_light_k;               // the factor on a light set's colours for the lit draws (their program scales the channel back: 0.25, x 4)
    // an effect model (sm4sh_effect_model_import): its life in frames (the longer of its OMO's and its MTA's frame counts; 0: neither) and
    // whether its clip loops
    bool effect, eff_loops;
    u32 eff_frames;
} Sm4shStageModel;
#define SM4SH_STAGE_FAR 1500.0F
// Whether a stage's model folder shows at rest (claim sm4sh.stage.models): a stage folder holds every
// phase of its animated background, and which one plays when is driven by native code that isn't
// read. Final Destination shows its platform (the red and the blue half) and its three phases, one at a time on a cycle
// (sm4sh.stage.fd-phases); Battlefield leaves out the
// transition debris (dyr_change_*); other stages show every folder.
// SM4SH_STAGE_DEBUG=1 prints each part's bones and how its animation mapped (stderr).
bool sm4sh_stage_model_shown(const char *folder, const char *model);
// folder under stage/melee: "End_f" (Final Destination), "BattleField_f".
bool sm4sh_stage_model_import(Sm4shFs *fs, const char *folder, Sm4shStageModel *m, char *err, size_t errlen);
void sm4sh_stage_model_free(Sm4shStageModel *m);
// One model folder alone (the asset browser, sm4sh_assets.h): model_dir holds model.nud / .nut / .vbn (any folder of the
// archive: "stage/melee/MarioU/model/dyr_S00_ring_set", "ui/model/chara/chara_coin"), omo its animation (NULL: none),
// posed and baked as sm4sh_stage_model_import does a stage's folder. No light is read.
bool sm4sh_stage_set_import(Sm4shFs *fs, const char *model_dir, const char *omo, Sm4shStageModel *m, char *err, size_t errlen);
// An effect's model folder (an effect table entry's model: "effect/common/model/EffCommonCrown", sm4sh_efc.h) with its model.omo and
// model.mta, as sm4sh_stage_set_import imports a folder, its materials read as the effect shaders' (claim sm4sh.fx.model-material,
// tier 4: the shader is not read): unlit, the first texture the colour map through NU_effScaleUV / NU_effTransUV, x the vertex colour x
// NU_effColorGain (rgb and alpha); blended ones write no depth. sm4sh_stage_mta_eval then plays the gain's alpha and the NU_effTransUV
// tracks, holding each track's last frame instead of looping. Play it with sm4sh_stage_eval / sm4sh_stage_mta_eval at the effect's frame.
bool sm4sh_effect_model_import(Sm4shFs *fs, const char *model_dir, Sm4shStageModel *m, char *err, size_t errlen);
// The animated folders of a stage model (each with a clip longer than a frame) and folder k's clip length in frames.
u32 sm4sh_stage_anim_count(const Sm4shStageModel *m);
f32 sm4sh_stage_anim_frames(const Sm4shStageModel *m, u32 k, bool *loops);
// The stage at `frame` of its clock (render-side; the caller's frame, e.g. the match's tick): each model
// folder with an animation (its .omo) plays it, looping; a part follows its bone (the mesh's single bind,
// else the heaviest of its first vertex) rigidly from the frame-0 pose its vertices are baked at. The
// palette has a slot per RmModel part (the vertices' bone); valid until the next call.
struct Mat43;
const struct Mat43 *sm4sh_stage_eval(Sm4shStageModel *m, f32 frame, u32 *npal);

// One bone of a stage's model folder (stage folder as sm4sh_stage_model_import's, model "dyr_Z_XDolpic_Chikei_set", joint "" for
// the root bone) with its clip, for what follows it: its world matrix at `frame` of the stage's clock (as sm4sh_stage_eval plays
// the folder), the same place the baked parts of that bone are drawn at. NULL when the folder or the joint is not there.
typedef struct Sm4shStageJoint Sm4shStageJoint;
Sm4shStageJoint *sm4sh_stage_joint_open(Sm4shFs *fs, const char *folder, const char *model, const char *joint);
void sm4sh_stage_joint_eval(Sm4shStageJoint *j, f32 frame, struct Mat43 *out);
void sm4sh_stage_joint_free(Sm4shStageJoint *j);
// A stage's folder in the archive ("stage/melee/<folder>", an Omega form "end/<Name>": "stage/end/<Name>").
void sm4sh_stage_dir(const char *folder, char *out, size_t n);

// The stage's material animations and visibility tracks (each model folder's model.mta; claims sm4sh.stage.bg-mta,
// sm4sh.stage.bg-mta-format) at `frame` of the same clock, each track looping on its own length. `*part_on` (rm_nparts
// flags) says which RmModel parts show (a mesh a visibility track names, by its state; every other part shows), valid until
// the next call; the draws' states come back as a list: what to set on the uploaded model, per entry
// (mesh_set_draw_texmtx on maps 0 / 1 / 3, mesh_set_draw_stage_k, mesh_set_draw_tex). NULL when the stage has none.
typedef struct Sm4shStageDraw {
    u32 draw;            // the RmModel draw
    u8 mask;             // texmtx valid: bit 0 map 0 (the colour map), 1 map 1 (the second colour layer), 2 map 3 (the normal map's)
    f32 mtx[3][6];       // in that order: s = m0 u + m2, t = m4 v + m5 (RmDraw.texmtx)
    u8 gain_stage;       // the draw's gain stage (RmStage index; 0: none) and its constant: the rgb gain / 2 as bytes (the stage scales by 2), alpha 255
    u8 k[4];
    s8 tex_slot;         // the map whose texture a pattern swaps (-1: none) and the RmModel texture it shows now
    s32 tex;
} Sm4shStageDraw;
const Sm4shStageDraw *sm4sh_stage_mta_eval(Sm4shStageModel *m, f32 frame, u32 *ndraw, const u8 **part_on, u32 *npart);

// The stage's distance fog (claim sm4sh.stage.fog; the game's vertex shaders, read from the draw log): a draw whose material
// has NU_fogParams {start, end, min, max} (max > 0) mixes its colour toward its light set's fog colour by
// clamp(smoothstep(start, end, eye distance), min, max); the set is the model folder's model.xmb lightset number + 1, its
// colour light.bin's per-set fog at the light clock `ticks` (as sm4sh_stage_light_at), else light_set_param.bin's fog
// set (group 2, HSV). The fighters' materials have no fog. What to set per entry: mesh_set_draw_fog (p, rgb), or none when
// !on (light.bin's flag byte 0: the set has no fog). NULL when the stage has no fogged draw or no colour source.
typedef struct Sm4shStageFogDraw {
    u32 draw;            // the RmModel draw
    u8 set;              // light set (1..16)
    bool on;
    f32 p[4];            // start, end, min, max
    f32 rgb[3];
} Sm4shStageFogDraw;
const Sm4shStageFogDraw *sm4sh_stage_fog_eval(Sm4shStageModel *m, f32 ticks, u32 *n);

// The lens flare (claim sm4sh.stage.lens-flare: Orbital Gate, Pilotwings, Wuhu Island): render/render_param.bin turns it on and
// holds the sun's world position and the elements {t, type, width, height}; render/lens_flare/model.nud holds a 10-unit sprite
// per element (mesh k = element k, a part of slot k in `rm`, additive). Each frame, with the camera's view-projection `vp`
// (column-major) and the screen's aspect: one palette matrix per element mapping the sprite to clip space (draw `rm`'s
// parts 0..n-1 with an identity view-projection, no depth), the element at S (1 - 2.587 t) on the axis through the sun's NDC S
// and the screen's centre, `width` / `height` in pixels of a 1080-line screen per 10 mesh units, a type 1 element turned
// across the axis. *vis: the flare's strength (the colour's scale). Returns the elements (0: none this frame).
typedef struct Sm4shStageFlare {
    RmModel rm;
    u32 n;                         // elements = rm's parts
    f32 el[16][4];                 // t, type, width, height
    f32 sun[3];
} Sm4shStageFlare;
u32 sm4sh_stage_flare_eval(const Sm4shStageModel *m, const f32 *vp, f32 aspect, struct Mat43 *pal, f32 *vis);
// The sun glare (claim sm4sh.stage.sun-glare; research/sm4sh/graphics.md "Sun glare"): light.bin's per-frame tail holds its colour (black
// by day: no glare) and the sun's world position; the game adds 1.034 x (1 - d / 0.466) x the colour round the sun's screen point over the
// far plane (d in NDC x units, y x 9/16) and blurs it towards the sun. Here a radial quad (Sm4shStageModel.glare, one part) placed in clip
// space, drawn additive after the far background. False: no glare now (*pal, rgb untouched).
bool sm4sh_stage_glare_eval(const Sm4shStageModel *m, f32 ticks, const f32 *vp, f32 aspect, struct Mat43 *pal, f32 rgb[3]);

// A stage's light animation, animation/light.bin (claim sm4sh.stage.light-bin; tier 3: Smash Forge LIGH.cs, its
// layout checked against Battlefield's and Final Destination's files): big-endian "LIGH", u32 version (4, 5), u32 frame
// count, (v5) u32 ticks per frame, u32 offsets[6]: [0] the light frames, [1..5] five RGB8 tracks (a byte triple per
// frame; 0 = absent): the fighters' fresnel sky, fresnel ground, ambient sky, ambient ground, reflection colour. A light
// frame is 17 light sets of 4 lights {u32 enabled, f32 direction xyz (the way the light travels), f32 hue (degrees),
// saturation, value (may pass 1)} and a fog {u8, RGB8}, then an effect {u8, RGB8, f32 xyz}: 1988 bytes. Set 0 lights
// the fighters (light_set_param.bin's first field 0 means this file drives the stage's lighting).
// Beside it (claim sm4sh.stage.light-set): render/light_set_param.bin's fighter fields (its ungrouped list: 17-19 the
// character shadow colour as HSV, 31 and 35 the gains on light.bin's ambient sky and ground: the fighters' FB1
// ceilingColor + groundColor = sky x 31, groundColor = ground x 35, read off the game's uniforms in Cemu) and
// render/area_light.xmb's areas (an entry {pos, scale, col_ceiling, col_ground}: a fighter inside one takes light.bin's
// sky x col_ceiling and ground x col_ground instead; Final Destination's red and blue halves).
#define SM4SH_LIGHT_SETS 17
typedef struct Sm4shLightArea {
    f32 pos[3], half[3];           // a box: the entry's pos and scale (its half extents; the shape is assumed)
    f32 ceiling[3], ground[3];
} Sm4shLightArea;
typedef struct Sm4shStageLight {
    u32 frames, ticks_per_frame;
    u8 *rgb[5];                    // [track][frame * 3], NULL absent
    f32 *fighter;                  // [frame][light 0..3] {enabled, dir xyz, h, s, v}: 7 floats each
    f32 *sets;                     // [frame][set 0..16][light 0..3], the same 7 floats: every set (sm4sh_stage_light_set_at)
    f32 sky_k, ground_k;           // light_set_param.bin (1 when absent)
    f32 char_shadow[3];            // (0.3 grey when absent)
    u32 nareas;
    Sm4shLightArea *area;
    u8 *glare_rgb;                 // [frame * 3] the sun glare's colour (light.bin's per-frame tail; claim sm4sh.stage.sun-glare), NULL absent
    f32 *glare_sun;                // [frame * 3] the sun's world position
    bool fixed;                    // a stage with no light.bin whose light_set_param.bin drives the lights: `now` holds them
    struct Sm4shLightNow *now;
    // the stage's render/refection_cubemap.nut, each face's mean colour (+X -X +Y -Y +Z -Z, world axes; claim sm4sh.model.reflection):
    // the fighters' reflection programs' map (their 0x10101000), 0 in [0][3] when the stage has none
    f32 refl_cube[6][4];
} Sm4shStageLight;
typedef struct Sm4shLightNow {
    u32 n;                         // lights on
    f32 to_light[4][3];            // unit, world: toward the light
    f32 col[4][3];
    f32 fres_sky[3], fres_ground[3], amb_sky[3], amb_ground[3], refl[3];
} Sm4shLightNow;
// A stage without light.bin whose light_set_param.bin's first field is not 0 (the Omega forms; claim sm4sh.stage.light-set-file):
// its set 0 lights, ambient and fresnel from the file's own fields as a constant light (false: field 0 is 0 or unreadable).
bool sm4sh_stage_light_from_params(const u8 *d, u32 n, Sm4shStageLight *l);
bool sm4sh_stage_light_parse(const u8 *d, u32 n, Sm4shStageLight *out);
// light_set_param.bin's fighter fields into l (false: unreadable, l's defaults kept)
bool sm4sh_stage_light_set_param(const u8 *d, u32 n, Sm4shStageLight *l);
// area_light.xmb's areas into l (false: unreadable)
bool sm4sh_stage_light_areas(const u8 *d, u32 n, Sm4shStageLight *l);
// The area a point is in (world units, the stage's), -1 none.
void sm4sh_stage_light_free(Sm4shStageLight *l);
// The fighters' lighting `ticks` into the match (the frames linear between, the animation looping).
void sm4sh_stage_light_at(const Sm4shStageLight *l, f32 ticks, Sm4shLightNow *out);
// A stage light set at `ticks` (claim sm4sh.stage.light-sets): the three directional lights the stage's own shaders read (an unlit one
// has colour 0) and the ambient colour (the set's fourth light). A model folder's set is its model.xmb "lightset" number + 1
// (Sm4shStageModel.part_set). False: the stage has no light.bin sets (a light_set_param.bin stage: not read yet).
typedef struct Sm4shLightSetNow {
    f32 to_light[3][3];            // unit, world: toward the light
    f32 col[3][3];
    f32 amb[3];
} Sm4shLightSetNow;
bool sm4sh_stage_light_set_at(const Sm4shStageLight *l, f32 ticks, u32 set, Sm4shLightSetNow *out);

// --- UI art ---
// The sets (ui/replace/chr/<set>): research/sm4sh/claims.toml sm4sh.art.*.
enum {
    SM4SH_ART_ICON,        // chr_00: the small square face icon
    SM4SH_ART_PORTRAIT,    // chr_11: the character select portrait
    SM4SH_ART_RENDER,      // chr_13: the full character render
    SM4SH_ART_STOCK,       // stock_90: the stock icon
    SM4SH_ART_COUNT
};
// The art's output version in the import cache (ui_art.c keys "sm4sh/art/<piece>/<kind>/<costume>" by
// sm4sh_source and this): bump it when what sm4sh_art_import returns changes.
#define SM4SH_ART_CACHE_VERSION 2u   // (2: R.O.B.'s first two costumes' art swapped, sm4sh_costume_colour)
// The UI's name of a fighter folder ("Drmario" for mariod, "Mario" for mario), NULL if none.
const char *sm4sh_ui_name(const char *fighter);
bool sm4sh_art_import(Sm4shFs *fs, u32 set, const char *fighter, s32 costume, RmImage *out);
// A fighter folder's series ("mario", "fireemblem", ...: the mark files' names; claim sm4sh.hud.mark), NULL if none.
const char *sm4sh_series_of(const char *fighter);
// Its series mark: ui/replace[/append]/mark/<set>/<set>_<series>.nut, `set` "mark_60" (256 x 256, the HUD's: black on white, outlined),
// "mark_30" (256 x 256, red on black), "mark_00" (128 x 128, red on black). One channel or intensity-alpha formats come white with
// the coverage in alpha.
bool sm4sh_series_mark_import(Sm4shFs *fs, const char *fighter, const char *set, RmImage *out);
// Whether that art file exists (the Fighting Mii Team has no chr_13 render).
bool sm4sh_art_exists(Sm4shFs *fs, u32 set, const char *fighter, s32 costume);
// The costumes the menus offer: stock icons stock_90_<UiName>_01.. that exist (8 for most, 16 for Little
// Mac). A fighter can have more model folders than that (Roy's c08); 0 for the kinds without art.
s32 sm4sh_art_costume_count(Sm4shFs *fs, const char *fighter);
// The stage select's art (ui/replace/stage) for a stage by its match name ("End_f", "BattleField_f",
// "end/Gw3", ...; NULL: the Random tile's), STAGE_ART_PREVIEW or STAGE_ART_ICON. Straight sRGB.
bool sm4sh_stage_select_art(Sm4shFs *fs, const char *stage, s32 which, RmImage *out);
// A held smash's drawn shake (presentation only; claim sm4sh.vfx.charge-shake): the whole model moves by out[0] across (along the facing)
// and out[1] up, a fresh offset each tick from the hold's frame 2 on, about 0.33 rms an axis for the whole charge (no growth with it,
// unlike Ultimate's); false on the hold's first two frames. The same offsets for the same tick and port.
bool sm4sh_charge_shake(u32 hold_frame, u64 tick, s32 port, f32 out[2]);
