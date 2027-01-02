// ult_model.h — Ultimate fighter and stage models and UI art from data.arc into the shared render
// model (engine/render/rmodel.h), plus the render-side pose and visibility helpers the frontend
// needs (FRONTEND §3.5, §3.6). Render-side only (library ultimaterender): the sim never links it,
// and nothing here is sim state. The game's data must be open (ult_open); files come through the
// module's UltFs (overlay, the extraction cache, then data.arc through ultx) in batches.
//
// One entry function per asset, each producing plain CPU data (an RmModel plus its tables, or an
// RmImage), so an on-disk import cache can sit in front of them:
//   ult_model_import          one model folder (model.numdlb and what it names) -> UltModel
//   ult_fighter_model_load    fighter/<name>/model/body/c0N -> UltFighterModel (UltModel + visibility)
//   ult_stage_model_load      a stage's model sets -> UltStageModel
//   ult_art_load              a UI image (character render, stock icon, ...) -> RmImage
// The UI art goes through the import cache (engine/frontend/import/ui_art.c, ULT_ART_CACHE_VERSION);
// models don't: a fighter imports in 30-90 ms from its extracted files into 12-27 MB, which reads back
// no faster (ARCHITECTURE §3.1). The extraction tree (ult_fs.h) is Ultimate's cached source.
//
// Models (claims ult.model.*): .numdlb names the skeleton, material and mesh files and maps each
// mesh object (name, subindex) to a material label. Each mesh object becomes one part of the
// RmModel with one draw. Skinning (RmSkin): a skinned object's vertex is a blend of up to 4 bones
// (its rigging group's weights), each times the bone's inverse bind matrix; an object without a
// rigging group is parented to its parent bone (vertices in that bone's space, no inverse bind),
// as ssbh_wgpu's skinning shader does it (tier 3). Bone j of the model is its .nusktb's bone in the
// sim's parents-first order (ult_skeleton_load), so for a fighter's c00 skeleton the sim's bone
// matrices pose it directly; other skeletons map by name (ult_model_map_bones).
//
// Materials (tier 2, approximated; claim ult.model.material): the game's shaders are
// physically based (albedo, PRM metal/roughness/AO/specular, normal maps, IBL cube maps, rim light,
// SSS). Here each material is an RM_STAGED program lit per pixel (RM_PIXEL, claim ult.model.pbr: the
// Texture4 normal map, the Texture6 PRM or CustomVector47, CustomVector30/11 scattering, the
// CustomVector14 rim; the view's lights and a sky/ground ambient in place of the IBL):
//   albedo = Texture0 (col, UV map1 through CustomVector6), with Texture1 (the second col, UV uvSet
//            through CustomVector31: eyes' irises, decals) blended over it by its alpha, times
//            CustomVector13 (the diffuse colour); Texture10 stands in when there is no Texture0;
//   colour = albedo x lit (diffuse per pixel) + the specular and rim (mesh_gl.c)
//            + Texture5 (emissive, map1) x CustomVector3 (+ Texture14 over it by its alpha),
//   then x CustomVector8 (the final colour, rgb and alpha).
//   Alpha: the albedo's (or the emissive's) alpha; forced to 1 when CustomVector0.x (the minimum
//   alpha) is 1. Blending from BlendState0 (source/destination colour factors); alpha test at 0.5
//   when the shader program discards (below) or the blend state asks for alpha to coverage (cut-outs:
//   hair strands, eyebrows, eyelashes, decals); culling from RasterizerState0; depth from the mesh object's flags; "_far",
//   "_sort" and "_near" shader tags draw in the translucent pass.
//   On an Ultimate stage the fighters take the stage's own light (UltStageLight: LightChr, the ambient probes, the rim
//   colour, the grading LUT; research/ultimate/graphics.md).
//   Not reproduced: cube maps (IBL, #replace cubemaps; an environment term stands in), baked light
//   maps (Texture3/9, bake1 UVs), vertex colour sets, fog,
//   UV animation, material animation (but the eyes' CustomVector31: ult_fighter_model_eye_uv), premultiplied alpha, CustomBoolean11 additive layers, the
//   stage's own light sets (LightStg*: the stage keeps the stand-in). Missing textures sample white.
//   Shader programs: which discard (alpha test) and premultiply alpha comes from the program's id in the
//   material's shader label ("SFX_PBS_<16 hex digits>_<pass>"): bit 18 discards, bit 16 premultiplies
//   (claim ult.model.shader-id-bits); <labels>/ssbh_shaders.json (ScanMountGoat/ssbh_wgpu's
//   shaders.json, which a developer may put there; not shipped; tier 4) overrides it for the
//   programs it lists.
//
// Visibility (claim ult.model.visibility): .numshexb flags each mesh object drawn or not by default; an
// animation's visibility group names nodes, and a node shows or hides every mesh object whose name up
// to "_VIS" or "_O_" (else without a trailing "Shape") equals it. Per frame: the default flags, then
// the fighter's motion/body/c00/a00defaulteyelid.nuanmb (every expression mesh's default and the blink
// loop), then the current motion's tracks at the frame. A mesh the current motion's tracks don't name
// keeps its state at rest (the wait motion's start; the game keeps a state across motions). The game's
// VisibilityModule groups (ACMD VisibilityModule::set_int64, e.g. Samus's morph ball) and expression
// scripts switch meshes too; their group tables are native code and not read, so the props they show
// stay hidden (ult_mesh_hidden_prop) and only motions' own tracks show them. A low level of detail
// ("X_low", "X_vlow") of a mesh the model has is never drawn (claim ult.model.lod).
// Inkling's ink overlays (inkMesh*) are not imported.
//
// Helper bones (claim ult.fmt.nuhlpb): a fighter's model.nuhlpb constrains its helper bones (H_* elbow,
// knee, wrist and arm-twist bones, cloth) from the posed ones (rmodel.h rm_constraints_apply) before
// skinning; the animations leave them at rest, so without it sleeves and shorts don't follow the limbs.
//
// Poses: in a match the renderer reads the sim's bone matrices (ult_pose_world: the hurtboxes'
// arithmetic, leg IK included, the model's placement with its facing — turned or mirrored, claim
// ult.anim.flip). Menus and tools have no sim fighter: ult_fighter_demo_pose evaluates one of the
// fighter's motions with the core's clip code (ult_clip_build, anim_pose_apply) at the origin.
#pragma once
#include "rmodel.h"
#include "ult_mdl.h"
#include "sm_anim.h"

struct UltFs;

typedef struct UltModelStats {
    u32 meshes, verts, tris, textures, tex_missing, tex_failed;
    u32 skinned, parented, unbound;       // mesh objects by binding, vertices with no weights
    u32 slots, max_infl, over4;           // palette slots, most bones on one vertex, vertices past 4
    u32 alpha_test, blend, xlu_pass, no_mat, ink, no_meshex;
    u32 hlpb;                             // helper-bone constraints bound
    f32 tex_ms, ms;
} UltModelStats;

typedef struct UltModelBone {
    char name[64];
    s32 parent;                   // index, -1 root (parents come first)
    u64 hash;                     // hash40 of the lowercase name (the sim's bone_hash)
    RmMtx34 bind;                 // rest world (model space), composed from the rest locals
    RmMtx34 local;                // rest local (in the parent's space)
    u8 bb;                        // billboard kind (the skeleton entry's byte 13; ult_model_billboard), 0 none
} UltModelBone;

// A texture map whose uv translation the game scrolls with the scene clock (CustomVector6 / 31 / 32 .zw per second while the matching
// CustomBoolean 5 / 6 / 7 is set; claim ult.shader.uv-scroll): the map's scale and velocity.
// sprite: an animated sprite sheet instead (claim ult.shader.sprite-anim): sp = CustomVector18 (columns, rows, frames per cell, cells), the cell
// stepped by the clock: its offset added to the template's matrix (the mesh's uvs lie in cell 0).
// sprite 2: a sheet whose cell the set's clip animates (CustomBoolean9 on, a CustomVector18 track: WarioWare's room lines; claim
// ult.stage.warioware-boil): sp = (columns, rows, the cell the template shows, 1 when the cells count from 1), track = the anim's track + 1 (0: none bound)
typedef struct UltUvScroll { u8 map; u8 sprite; f32 s[2]; f32 v[2]; f32 sp[4]; u32 track; } UltUvScroll;

typedef struct UltModelMesh {
    char name[96];                // mesh object name
    char vis[96];                 // visibility key: the name up to "_VIS" or "_O_" (else without "Shape")
    u8 draw;                      // shown by default (.numshexb's draw flag; claim ult.model.visibility)
    u32 sub;
    s32 part;                     // RmPart, -1 draws nothing
    char mat[64];
    s16 emi_stage;                // the draw's emission stage (an animated CustomVector3 rewrites its constant), -1 none
    s16 cv8_stage;                // the stage whose constant is CustomVector8 x cv8_base (an animated CustomVector8 rewrites it), -1 none
    f32 cv8_base[4];              // linear rgb factors besides CV8's; [3]: 1 the stage encodes the gain as k^(1/2.2), 2 only above 1 (its alpha is CV8.w either way)
    u8 uv31;                      // the draw's maps 1 and 3 take CustomVector31 as their uv transform (the eyes' iris layer; claim ult.model.eye-uv)
    u8 uv31_anim;                 // a motion's CustomVector31 track has named this mesh's material (its matrices are set each draw since)
    f32 cv31[4];                  // the material's own CustomVector31 (identity without one)
    u8 shade_anim;                // a motion's CustomVector11 / 30 or CustomBoolean1 / 3 track has named this mesh's material (ult_fighter_model_eye_shade)
    f32 sss0[4], sss20[4];        // the draw's own subsurface colour / strength and wrap / mode / program flags (RmDraw.sss, sss2 as imported)
    u8 nscroll;                  // scrolling maps (the stages that animate them only)
    UltUvScroll scroll[4];
    Vec3 bmin, bmax;              // model-space bounds at rest
} UltModelMesh;

typedef struct UltModel {
    char dir[160];                // archive folder of the model files
    RmModel rm;                   // freed by the caller after upload; the tables below stay
    RmSkin skin;                  // palette slots (joints = bones)
    u32 nbones;
    UltModelBone *bone;
    u32 nbb;                      // bones with a billboard kind (ult_model_billboard has work to do)
    Skeleton skel;                // the bones as a core skeleton (demo poses)
    u32 nmesh;
    UltModelMesh *mesh;
    Vec3 bmin, bmax;              // model-space bounds at rest
    UltModelStats st;
    s16 last_emi;                 // material_draw's: the emission stage of the draw just built
    s16 last_cv8;                 // and its CustomVector8 stage (UltModelMesh.cv8_stage), with last_cv8_base
    f32 last_cv8_base[4];
    u8 uv_refl;                   // a stage set with a draw that reflects the stage's cube (Kalos's glass: claim ult.stage.kalos-glass)
    s16 screen_tex;               // + 1: the RmModel texture a stage's big screen shows its live camera through (Pokemon Stadium 2's moniter01_D1M; 0 none)
    u32 ncon;
    RmConstraint *con;            // the helper bones' constraints (model.nuhlpb), applied by ult_model_palette
    u32 ntexname;
    char (*texname)[64];          // [rm texture index] its file's stem ("def_mario_001_col"): the labels' key (ult_skin.h)
} UltModel;

// Import the model in archive folder `dir` (dir/model.numdlb, or `file` in it when not NULL).
bool ult_model_import(struct UltFs *fs, const char *dir, const char *file, UltModel *m, char *err, size_t errlen);
void ult_model_free(UltModel *m);
// The rest pose's world matrices (bind), world[nbones].
void ult_model_rest_world(const UltModel *m, RmMtx34 *world);
// Bone world matrices -> palette (pal[skin.nslots]), the helper bones' constraints applied first (on a copy:
// world is not changed).
void ult_model_palette(const UltModel *m, const RmMtx34 *world, struct Mat43 *pal);
// Billboard bones (claim ult.model.billboard; the rule: ult_draw_rules.h ult_billboard_bone): each posed bone matrix whose skeleton entry
// has a billboard kind turned toward the camera, in place. Children are not moved (the billboard bones in the files are leaves). cam is
// the camera's world rotation (columns: its axes), eye its place.
void ult_model_billboard(const UltModel *m, RmMtx34 *world, const f32 cam[3][3], const f32 eye[3]);
// The visibility sets' picks for the next ult_fighter_model_parts_face* call (hash40s of mesh visibility keys to show / hide; NULL, 0 none)
void ult_fighter_model_vis_sets(const u64 *on, u32 non, const u64 *off, u32 noff);
void ult_fighter_model_vis_picks(const u64 *on, u32 non, const u64 *off, u32 noff);   // (the script-picked options: applied after the motion's tracks, PB-E12-SAMUS)
void ult_fighter_model_vis_flip(const u64 *pairs, u32 npairs);   // (param_flip's node pairs, traded when drawn facing left; NULL none)
// For each model bone, the index of the sim bone with the same name hash (sim_hash[nsim]), -1 none.
void ult_model_map_bones(const UltModel *m, const u64 *sim_hash, u32 nsim, s16 *model_to_sim);
// Bone b's world matrix at its rest offset from its parent's world[parent] (its bind at the root).
void ult_model_rest_child(const UltModel *m, const RmMtx34 *world, u32 b, RmMtx34 *out);
// Every part drawn by default (stages, checks), parts[] holds nmesh.
u32 ult_model_all_parts(const UltModel *m, u32 *parts);

// --- fighters ---
#define ULT_COSTUMES 8
typedef struct UltFighterModel {
    char name[32];                // fighter folder ("mario")
    s32 costume;
    UltModel m;
    u8 *vis_base;                 // [nmesh] visibility at a motion's start (the wait motion at frame 0)
    u32 nmotions;
    void *motions;                // render-side motion list and per-motion visibility (ult_model.c)
    s32 wait_motion;              // motion index of "wait" (demo pose), -1 none
    f32 load_ms;
} UltFighterModel;
bool ult_fighter_model_motion_hides(UltFighterModel *fm, s32 motion, const u64 *nodes, u32 n);   // (every node of a set held off by the motion's tracks throughout)

bool ult_fighter_model_load(UltFighterModel *fm, const char *name, s32 costume, char *err, size_t errlen);
void ult_fighter_model_free(UltFighterModel *fm);
// The parts to draw in motion `motion` (the sim's motion list index; -1: the base visibility) at
// animation frame `frame`, the expressions' blink loop at `blink` frames (a free-running clock; 0:
// eyes open). parts[] holds at least m.nmesh. Returns the count.
u32 ult_fighter_model_parts(UltFighterModel *fm, s32 motion, f32 frame, f32 blink, u32 *parts);
// The same with a face motion (its kind's hash40, 0 none) laid over the body motion's visibility: FighterUtil::set_face_motion_by_priority's clip.
u32 ult_fighter_model_parts_face(UltFighterModel *fm, s32 motion, f32 frame, f32 blink, u64 face, u32 *parts);
// The eyes' gaze and pupils (claim ult.model.eye-uv): each motion's material tracks of CustomVector31, the iris layer's uv transform on the
// EyeL / EyeR materials (Mario looks up at FLUDD while it charges and around in his up taunt, Donkey Kong's pupils shrink in his down taunt),
// at `frame` (the face motion `face`'s first frame over it, 0 none). For each mesh a motion's track has named so far: its part and the
// texture matrix of maps 1 and 3 (RmDraw.texmtx: the motion's value, else the material's own). traded: the fighter is drawn in its mirrored
// stance with its twins' poses traded, each eye taking its twin's value (EyeL's on EyeR). Returns the count (at most cap).
u32 ult_fighter_model_eye_uv(UltFighterModel *fm, s32 motion, f32 frame, u64 face, bool traded, u32 *part, f32 (*mtx)[6], u32 cap);
// The other eye values motions set (claim ult.model.eye-shade): CustomVector30 (subsurface strength, wrap), CustomVector11 (its colour) and
// CustomBoolean1 / 3 (the fighter program's specular / reflection flags), Donkey Kong's two sets and Luigi's CustomBoolean1 among them. For each mesh a
// motion's track has named so far: its part and the draw's RmDraw.sss / sss2 at `frame` (the motion's values over the material's own; the face
// motion's first frame over them). Returns the count (at most cap).
u32 ult_fighter_model_eye_shade(UltFighterModel *fm, s32 motion, f32 frame, u64 face, u32 *part, f32 (*sss)[4], f32 (*sss2)[4], u32 cap);
// The index of the motion of kind `kind` (hash40) in the model's motion list, -1 none.
s32 ult_fighter_model_motion_by_kind(const UltFighterModel *fm, u64 kind);
// Whether a mesh (by its visibility key) is a prop or state hidden at rest that the data's draw flags show
// (ult_model.c: Samus's morph ball, PAC-MAN's trampoline, Sephiroth's wing, ...).
bool ult_mesh_hidden_prop(const char *vis);
// Motion index by kind name ("wait", "attack_11"), -1 if none.
s32 ult_fighter_model_motion(const UltFighterModel *fm, const char *kind);
// A motion's kind (hash40 of its name: ult_label names it), 0 past the list.
u64 ult_fighter_model_motion_kind(const UltFighterModel *fm, s32 motion);
// A motion's first animation file name (hash40 of "a01walkfast.nuanmb": what swingblend.prc keys its motions by), 0 none.
u64 ult_fighter_model_motion_anim(const UltFighterModel *fm, s32 motion);
// A motion at `frame` (clamped to its length), the model at the origin facing +z (the camera) turned
// by rot_y radians. world[m.nbones]. False without the motion's animation (world is the rest pose).
// The wide rule's menu poses (research/ui/weeb_wide.md; suitdraw_set_wide): while k != 1 a fighter's demo pose (the CSS, the portrait bake, the stills and the results) is the
// pose stretched along x and z about the origin it stands at, the neck and the joints below it carried unstretched (the sim's pose does the same in a match). 1: off.
void ult_model_set_wide(f32 k);
void ult_model_wide_off_this_thread(bool off);   // this thread's menu poses unstretched (the decal tee's build)
// The rest pose as the demo poses make one (the c00 skeleton at rest, the wide rule's stretch on); false: the model's bind instead.
bool ult_fighter_rest_pose(UltFighterModel *fm, f32 rot_y, RmMtx34 *world);
bool ult_fighter_demo_pose(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world);
// The same pose with the wide rule left out (a pose a match's drawing reads the local frames of a joint from).
bool ult_fighter_demo_pose_flat(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world);
bool ult_fighter_demo_pose_ex(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world, bool keep_trans);   // (keep_trans: the clip's Trans is drawn, not left at the origin)
// The motion's root motion at `frame`: its Trans joint's translation (the model's space), which the demo pose leaves at the origin.
// False (zeros) without the motion's animation.
bool ult_fighter_demo_pose_lift(UltFighterModel *fm, s32 motion, f32 frame, f32 rot_y, RmMtx34 *world);   // (a win or select pose: Trans.y kept)
bool ult_fighter_motion_trans(UltFighterModel *fm, s32 motion, f32 frame, f32 out[3]);
f32 ult_fighter_motion_length(UltFighterModel *fm, s32 motion);
// Whether the motion's clip keys model bone `b` (any channel of its c00 joint); true when the clip is not loaded or the bone has no c00 joint.
bool ult_fighter_motion_keys_bone(UltFighterModel *fm, s32 motion, u32 b);
// Load a motion's animation and visibility now (both are otherwise loaded on first use, from the
// archive), so later poses and parts of it read nothing: an importer thread warms what the menus
// will play. ult_fighter_motion_ready: true once both were loaded (or tried), or there is nothing to load.
void ult_fighter_motion_warm(UltFighterModel *fm, s32 motion);
bool ult_fighter_motion_ready(const UltFighterModel *fm, s32 motion);
// Every animation file the model's motions read (ult_fighter_anim_path, each once) into out (at most cap): the list a thread fetches
// ahead (ult_fs_fetch_aside) so ult_fighter_motion_warm then reads the cache only. Returns how many were written.
u32 ult_fighter_motion_files(const UltFighterModel *fm, char (*out)[192], u32 cap);
// Whether ult_fighter_motion_warm would run no ultx for `motion` (its file in the cache, known missing, or nothing to read).
bool ult_fighter_motion_settled(const UltFighterModel *fm, s32 motion);
// Model-space bounds at rest of the meshes shown at a motion's start (framing); false if none show.
bool ult_fighter_model_bounds(const UltFighterModel *fm, Vec3 *mn, Vec3 *mx);

// --- stages ---
// The sky dome's gain on its texture (the texture straight x this, in encoded colour; $SM_ULT_SKYG), also the scale of its sun glow.
f32 ult_sky_gain(void);
// The stage materials' scale (linear) over the game's own units (the shaders' output x the scene's exposure vector, c13[0] x c11[20]
// = 0.52, against our scene's; claim ult.stage.emission-scale): emission materials and the baked lightmaps' light. $SM_ULT_EMIG.
f32 ult_stage_scale(void);
// A stage's lighting for its fighters (research/ultimate/graphics.md): its light set's LightChr and rim, the ambient
// probes sampled where the fighters stand, the colour grading LUT. Each part's ok flag says whether it was read.
typedef struct UltStageLight {
    bool light_ok, sh_ok, lut_ok, ibl_ok, sky_ok;
    f32 sky_sun[3], sky_glow[3], sky_exp;   // the sky dome's sun glow (ult_mdl.h UltLightSet)
    bool stg_ok, fog_ok;   // fog_ok: the scene's distance fog was read (claim ult.shader.scene-fog)
    f32 fog_col[3], fog_p[4];   // CustomVector1.rgb; CustomVector13 as (near, far, bias, max)
    f32 bake_g, bake_lm, bake_d;                 // the stage's own baked gains (0: the defaults)
    f32 glare[2];                 // render/render_param.prc glare_param base_ / rate_: the bloom's threshold and gain (0: not read; claim ult.post.glare-param)
    f32 stg_dir[3], stg_col[3];             // LightStg0: the stage's sun, for the baked materials (RM_BAKED)
    f32 ibl_range;                // reflection_cubemap.nutexb as ult_tex.h's atlas (384 x 128 RGBA8) over this HDR range
    u8 ibl[384 * 128 * 4];
    f32 chr_dir[3], chr_col[3], rim[4];
    f32 sh[3][4];                 // per channel (x, y, z, constant), world
    u8 lut[16 * 16 * 16 * 3];
    u32 probe_size;               // the probe file kept (when small) to sample the ambient where each fighter stands
    u8 probe[8192];
    f32 probe_x, probe_y, probe_dy;   // where sh was sampled (the stage's middle at spawn height); a fighter's sample is dy above its feet
} UltStageLight;
// The ambient probes at (x, y) in stage space (a fighter's feet x, y + probe_dy). False: none.
bool ult_stage_light_sh_at(const UltStageLight *L, f32 x, f32 y, f32 out[3][4]);
// A stage's material animation (claim ult.fmt.nuanmb-material): each animated emission colour (CustomVector3) and the draws it
// drives. The draw template is the part's draw as uploaded; the renderer rewrites its emission constant each frame.
// A part may also have its CustomVector8 animated (track8, the stage cv8 holding CV8 x base; claim ult.stage.fd-cv8-anim). A track index of
// ULT_NO_TRACK: that vector is not animated.
#define ULT_NO_TRACK 0xFFFFFFFFu
typedef struct UltStageMatDraw { u32 set; s32 part; s32 emi; u32 track; s32 cv8; u32 track8; f32 base8[4]; RmDraw tmpl; } UltStageMatDraw;
// A part whose maps scroll (UltUvScroll): the renderer rewrites their texture matrices from the stage clock.
typedef struct UltStageUvDraw { u32 set; s32 part; u32 nscroll; UltUvScroll scroll[4]; RmDraw tmpl; } UltStageUvDraw;
typedef struct UltStageAnim {
    u32 nuv;
    bool uv_water;                // a scrolling draw is the water program (Battlefield's pool: its stage draws take the stage's cube)
    UltStageUvDraw *uv;
    u32 ntrack, ndraw;
    UltMatTrack *track;    // (ult_mdl.h) the animated CustomVector3 tracks
    UltStageMatDraw *draw;
    f32 final_frame;
    // a set's own animation (its bones' transforms over frames; claim ult.stage.set-anim): the bone palette per frame, precomputed
    struct Mat43 *pal[16];        // [set]: pframes[set] palettes of pslots[set] entries (NULL: the set stays at rest)
    u32 pframes[16], pslots[16];
    // the same clip's visibility group (claim ult.stage.set-vis): per frame (pframes) and part (vparts), 1 shown; NULL: no track names a mesh of the set
    u8 *vis[16];
    u32 vparts[16];
    // a set whose clip is held at one frame (held[set]: hold[set], not looped with the tick; StageSets.hold_mask)
    u8 held[16];
    f32 hold[16];
    // a set a moving collision follows (dyn[set]): drawn at the collision's frame, (tick + dyn_phase) % (pframes - 1) (ult_stage_dyn_sets)
    u8 dyn[16];
    s32 dyn_phase;
    // a set drawn as a camera billboard (bb[set]): the camera's world rotation about bb_pivot (the billboard bone's rest place), after the palette
    u8 bb[16];
    f32 bb_pivot[16][3];
    // a set that rolls with the stage's collision (tilt[set]: Lylat Cruise's Great Fox, StageSets.tilt_mask; claim ult.stage.lylat-tilt): turned about the
    // stage's origin by the roll the sim has (World.stage.obj[3]'s linear part), after the palette
    u8 tilt[16];
    // a set the stage's code raises to its place (shift_set[set]: StageSets.shift_mask / shift; Yoshi's Island's high platform)
    u8 shift_set[16];
    f32 shift[16][3];   // (z: a kStages "<set>@x,y,z" only)
    // a set drawn mirrored about the plane y = mirror_y[set] (mirror[set]; a kStages set named "<set>~<y>"): Fountain of Dreams' pool shows the
    // scenery its reflection pass draws (object_only_water_set) upside down under its surface (claim ult.stage.fountain-reflection)
    u8 mirror[16];
    u8 refl[16];   // the set reflects the stage's cube (UltModel.uv_refl): the renderer binds it for the set's draws
    s16 screen[16];   // + 1: the set's texture that shows the stage's live camera (UltModel.screen_tex; claim ult.stage.ps2-screen), 0 none
    f32 mirror_y[16];
    // a backdrop that cycles through "worlds" (Final Destination's dark / median / light and the changes between them; claim
    // ult.stage.fd-worlds): a set with wset[k] is drawn on the match ticks t with 0 <= (t - wt0[k]) mod wperiod < wlen[k], its clip at that
    // frame (not looped). wperiod 0: no cycle, every set is always drawn and its clip loops.
    u32 wperiod;
    s32 wt0[16];
    u32 wlen[16];
    u8 wset[16];
    // the worlds' colour correction (claim ult.stage.fd-colour-correction): a linear gain per channel on every stage mesh. wgain: wperiod
    // entries x 3 from match tick wgain_c0 (the first change), repeating; wgain_head: wgain_c0 entries from tick 0 (the first world's first
    // visit, whose list starts with the match). NULL: none. wgain_t0: the tick the light table starts (the first world's clip start).
    f32 *wgain, *wgain_head;
    s32 wgain_t0, wgain_c0;
    // the worlds' light sets (render/light/light_<w>.nuanmb; claim ult.stage.fd-world-light): per tick from wgain_t0, LightStg0's colour then
    // LightChr's (6 floats), each world's from the frame it appears, blended over its change (NULL: none)
    f32 *wlight;
    s32 wlight_c0;                // the tick the light table starts on (the first change); one more entry after the period: the ticks before it
    struct UltWorldPresets *wpre;   // the worlds' probe and reflection sets (below; NULL: none)
} UltStageAnim;
// The worlds' probe and reflection sets (claims ult.stage.exe-light-fade, ult.stage.fd-stage-probes): the stage's code names a set per world
// (preset w: stage_<w>, chara_<w>, reflection_cubemap_<w>) and per change (preset nw + w: <w>_<v>) and switches at once, the new set's
// animation from frame 0. A change's set from the change's start to its clip's end, a world's from there (the first world's from match tick 0)
// until the next change. stage[] is the keyed stage ambient (ult_shan_keys), chara[] the fighters' probe file, cube[] the reflection atlas.
#define ULT_SH_KEYS 4
typedef struct UltShKeys { u32 n; f32 t[ULT_SH_KEYS]; f32 c[ULT_SH_KEYS][12]; } UltShKeys;
typedef struct UltWorldPresets {
    u32 nw, period;
    s32 change_t0[4], end_t0[4];  // each change's start and its clip's end (match ticks, first cycle)
    UltShKeys stage[8];
    u8 *chara[8];
    u32 chara_n[8];
    u8 *cube[8];                  // 384 x 128 RGBA8 (ult_tex.h's atlas), NULL: none
    f32 cube_range[8];
} UltWorldPresets;
// The preset in force at match tick t (0 .. 2 nw - 1) and the frames since it was set; -1 when the stage has no world presets.
s32 ult_stage_world_preset(const UltStageAnim *a, f32 tick, f32 *frame);
// The stage's ambient (per channel x, y, z, constant; ult_shan_keys) at match tick t, and the first world's at its start (ref, may be NULL).
bool ult_stage_world_sh(const UltStageAnim *a, f32 tick, f32 out[3][4], f32 ref[3][4]);
// The frame of set k's clip at match tick t, false when the set is not drawn at t (a world of the cycle that is not on).
bool ult_stage_world_frame(const UltStageAnim *a, u32 k, f32 tick, f32 *frame);
// The stage colour correction's gain at match tick t (linear, per channel); false (and 1, 1, 1) when the stage has none.
bool ult_stage_world_gain(const UltStageAnim *a, f32 tick, f32 out[3]);
// The worlds' LightStg0 colour (stg) and LightChr colour (chr) at match tick t; false when the stage has no world lights.
bool ult_stage_world_light(const UltStageAnim *a, f32 tick, f32 stg[3], f32 chr[3]);
void ult_stage_anim_free(UltStageAnim *a);
// A stage's world cycle in match ticks for the presentation layers outside the model (the stage's effects): read from the same param file as the
// model's worlds (claims ult.stage.fd-worlds, ult.stage.exe-world-fx). World w appears at arrive[w] (its clips at frame 0; arrive[0] < 0: the match
// starts inside it), its change to world w + 1 starts at change[w] and it stops drawing at stop[w]; ticks repeat every `period` from arrive[0].
#define ULT_WORLD_FX 8
typedef struct UltWorldSched {
    u32 nw, period;
    char world[4][16];
    s32 arrive[4], change[4], stop[4];
    const char *world_fx[4];   // the effect locator the stage's code plays while world w stands, NULL none
    u32 nchfx[4];
    struct { char loc[32]; u32 timing; } chfx[4][ULT_WORLD_FX];   // landscape_<w>_to_<v>_effects: a locator played once, `timing` frames into the change
    // For the stage's sounds (ult_audio_stage.h): the stage folder ("stage/end/normal"), world w's sets (landscape_<w>_models) and its change's set,
    // and the tick world w takes over from the last one (its change's clip end: change[w - 1] + the clip's final frame index; world 0's in the
    // cycle's coordinates, after arrive[0]). The stage's code switches the world's ambience then (claim ult.stage.exe-sounds).
    char dir[96];
    u32 nsets[4];
    char set[4][4][48];
    char chset[4][48];
    s32 took[4];
} UltWorldSched;
bool ult_stage_world_sched(const char *stage_id, UltWorldSched *out);   // false: the stage has no world cycle (or its data is missing)
s32 ult_world_sched_fold(const UltWorldSched *s, s32 tick);             // the tick of the first cycle (arrive[0] <= t < arrive[0] + period) that `tick` repeats

typedef struct UltStageModel {
    char name[32];
    u32 nsets;
    UltModel set[16];             // the stage's model sets, each at its own rest pose in world space
    u8 far[16];                   // a background set (bit 0: drawn first, without depth; bit 1: first but depth-tested in the match view)
    f32 amb_add[16][3];           // a set's extra ambient light (the lamps the game lights its platform with: point lights are not drawn), added to the stage preset's
    UltModelStats st;             // sums
    f32 load_ms;
    UltStageLight light;
    UltStageAnim anim;            // moved to the renderer's entry at upload (zeroed here)
} UltStageModel;
// A stage by the importer's id ("fd", "end"). Final Destination's sets (claim ult.stage.fd-models).
bool ult_stage_model_load(UltStageModel *sm, const char *name, char *err, size_t errlen);
void ult_stage_model_free(UltStageModel *sm);
// One model folder imported on its own as ult_stage_model_load imports a stage's sets (the stage materials), without any stage's own
// fitted constants: the asset browser's stage, map and item pieces (ult_assets.h).
bool ult_stage_set_import(struct UltFs *fs, const char *dir, UltModel *m, char *err, size_t errlen);
// A clip (an .nuanmb, `anim`) of the model's skeleton (its .nusktb bytes, `skel`) as a bone palette per frame: *frames x skin.nslots
// entries (malloc'd), the stage sets' way (claim ult.stage.set-anim). NULL when it doesn't fit the model or moves nothing.
struct Mat43 *ult_model_clip_palettes(const UltModel *um, const u8 *skel, u32 nskel, const u8 *anim, u32 nanim, const char *name, u32 *frames);
// The model-space matrices of the named joints (NULL or unknown names: identity) over a clip's frames: *frames x nn entries (malloc'd), frame f's
// joint k at [f * nn + k]; no clip (anim NULL / unreadable): the rest pose, one frame. The joints an effect model's group sets ride (ult_effmodel.h).
RmMtx34 *ult_model_clip_joints(const u8 *skel, u32 nskel, const u8 *anim, u32 nanim, const char *const *names, u32 nn, u32 *frames);

// --- UI art (claims ult.art.*) ---
// ui/replace/chara/chara_<k>/chara_<k>_<ui name>_<costume>.bntx
enum {
    ULT_ART_CSS_ICON = 0,         // chara_0: the character select's cell
    ULT_ART_CSS_RENDER = 1,       // chara_1: the character select's selected fighter
    ULT_ART_STOCK = 2,            // chara_2: the stock icon
    ULT_ART_RENDER = 3,           // chara_3: the full character render
    ULT_ART_KINDS = 8,            // chara_0 .. chara_7
};
// Straight sRGB alpha: the stored art is linear and premultiplied (ult_ui_art_to_srgb).
bool ult_art_load(const char *ui_name, s32 kind, s32 costume, RmImage *out, char *err, size_t errlen);
// The art's output version in the import cache (ui_art.c keys "ultimate/art/..." by ult_source()).
#define ULT_ART_CACHE_VERSION 4u   // 3: unpremultiplied, linear to sRGB (ult_ui_art_to_srgb)
// The UI's fighter name for a fighter folder (ui_chara_<name>: mostly the same; "nana" and "popo"
// share "ice_climber", ...). NULL if the fighter has no UI art of its own.
const char *ult_ui_name(const char *fighter);
// A fighter's series (ui_chara_db's ui_series_id -> ui_series_db's name_id: "mario", "fireemblem", ...) by its UI name, into out.
bool ult_ui_series_name(const char *ui_name, char *out, size_t cap);
// The series' mark of a fighter by its UI name: ui/replace[_patch]/series/series_<set>/series_<set>_<series>.bntx (set 0: the
// HUD's emblem behind the percent, 1: the large mark of the game end's card), straight sRGB.
bool ult_series_mark_load(const char *ui_name, s32 set, RmImage *out);
// The stage select's art (ui/replace/stage/stage_N) for a stage by the module's stage id ("fd",
// "battlefield"; NULL: the Random tile's), STAGE_ART_PREVIEW or STAGE_ART_ICON. Straight sRGB.
bool ult_stage_select_art(const char *stage, s32 which, RmImage *out);
