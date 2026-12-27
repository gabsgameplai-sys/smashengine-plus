// brawl_mdl0.h — NW4R models (MDL0) and textures (TEX0/PLT0) from a BRRES into the shared render
// model (engine/render/rmodel.h). Render-side only (library brawlrender): the sim never links it,
// and nothing here is sim state. The sim reads the same MDL0's bone tree (brawl_brres.c).
//
// Layouts: doldecomp/ogws include/nw4r/g3d/res (g3d_resmdl.h, g3d_resnode.h, g3d_resshp.h,
// g3d_resmat.h, g3d_restev.h, g3d_resvtx.h, g3d_restex.h), which is Wii Sports' NW4R (MDL0 v8/9);
// Brawl's fighters and stages are MDL0 v9 (claim brawl.model.mdl0). Cross-checked with brawllib_rs
// src/mdl0 and BrawlCrate BrawlLib/SSBB/Types/MDL0.cs.
//
// What an MDL0 is:
//   - nodes (bones): SRT at rest, the rest world matrix (+0x70) and its inverse (+0xA0,
//     invModelMtx), and a matrix id (+0x10). Node id (+0x0C) is the bone index the sim uses.
//   - matrix ids: the node table (MDL0 info + data offset: count, then per matrix id its node id
//     or -1) maps each id to a node matrix or to a weighted blend, made by the "NodeMix" byte code
//     (ref: ogws g3d_calcworld.cpp:CalcSkinning): WEIGHT (3) target = sum w * skin[id], where
//     EVPMTX (5) made skin[id] = world[id] * invModelMtx(node). A vertex on a node's own matrix id
//     is in that node's space (plain world matrix); a weighted one is in model space.
//   - shapes (objects): a pre-primitive display list (CP registers: vertex descriptor and
//     attribute formats) and a primitive display list (matrix loads into XF matrix memory:
//     LOAD_INDX_A with the matrix id and slot; primitives whose vertices carry PNMTXIDX = slot * 3),
//     indexed into the model's position/normal/colour/UV arrays. A shape with a current matrix
//     (+0x08 >= 0) is bound to that id throughout.
//   - materials: GX state as display lists (pixel: alpha compare, z mode, blend; TEV colours and
//     konst colours; texture coordinate generation), the texture references, texture SRTs and the
//     two colour channels; shaders (TEV): the stage count and a display list of TEV order, colour
//     and alpha environments, konst selections and swap tables.
//   - draw lists (byte code "DrawOpa", "DrawXlu"): DRAW (4) = material, shape, visibility node,
//     priority. Each draw call is imported as one part of the RmModel, in list order, opaque first.
// Materials become the RM_STAGED stage program: each TEV stage one RmStage, its register inputs
// the stage that last wrote the register (the material's TEV colours as constant stages before
// the first use), konst selections folded into the stage constant. Colour channel 0 is lit or the
// vertex colour; lit, it multiplies the vertex colour when the material colour comes from the vertex
// (GX MATSRC), and a register material colour other than white is multiplied in by a stage (claim
// brawl.model.gx-channel). Each draw keeps its material's scene light set and fog (BrawlMdlDraw.lset,
// .fog): the scene's lights are the renderer's (brawl_model.h brawl_stage_lights).
#pragma once
#include "brawl_brres.h"
#include "rmodel.h"

// Textures and palettes by name, searched in a list of BRRES files (a fighter's costume ARC holds
// its model and its textures in separate BRRES; a stage has one texture BRRES for all models).
#define BRAWL_TEXLIB_MAX 160
typedef struct BrawlTexLib {
    BrawlBres b[BRAWL_TEXLIB_MAX];
    u32 n;
} BrawlTexLib;
void brawl_texlib_add(BrawlTexLib *l, const BrawlBres *b);
// Decode a TEX0 (level 0), with its PLT0 for CI formats (NULL: grey ramp), to RGBA.
bool brawl_tex0_decode(const u8 *tex0, u32 size, const u8 *plt0, u32 plt_size, RmImage *out);
// The same with up to max_levels of its mip chain (*levels decoded; RmTexture's layout in out->rgba).
bool brawl_tex0_decode_chain(const u8 *tex0, u32 size, const u8 *plt0, u32 plt_size, u32 max_levels, RmImage *out, u32 *levels);
// A texture by name (and its palette, NULL: the one with the texture's name) from the library.
bool brawl_texlib_image(const BrawlTexLib *l, const char *tex, const char *plt, RmImage *out);

typedef struct BrawlMdlStats {
    u32 shapes, draws, verts, tris;
    u32 shp_rigid, shp_weighted;       // bound to one matrix id / per-vertex matrix ids
    u32 max_infl;                      // most matrices in one weighted blend
    u32 textures, tex_missing;         // decoded / not found or undecodable
    u32 bad_prims, bad_attrs;          // display-list decode problems
    u32 tev_stages, stage_overflow;    // stages imported / materials too long for RM_STAGES
    u32 tev_swap, tev_compare, tev_ind;// approximations: swap tables, compare mode, indirect stages
    u32 map_overflow, uv_overflow;     // more than RM_MAPS maps / UV sets above 1
    u32 pe_approx;                     // alpha compare forms and blend modes not reproduced
    u32 lines_points;                  // line/point primitives skipped
} BrawlMdlStats;

typedef struct BrawlMdlBone {
    char name[48];
    s32 parent;                        // node id, -1 root
    u32 flags;                         // ResNodeData flags (0x100 visible)
    u32 bbmode;                        // ResNodeData bbmode: 0 off, 1 std, 2 persp std, 3 rot, 4 persp rot, 5 y, 6 persp y (ogws g3d_calcview.cpp)
    s32 bbref;                         // ResNodeData bbref_nodeid: the billboard node a FLAG_BILLBOARD_PARENT (0x400) node's matrix follows; -1 none
    s32 mtx;                           // matrix id
    Vec3 s, r_deg, t;                  // rest SRT
    RmMtx34 bind, inv;                 // rest world (model space) and invModelMtx
} BrawlMdlBone;

typedef struct BrawlMdlDraw {
    u16 mat, shp, vis;                 // material, shape, visibility node
    u8 prio, xlu;
    s8 lset, fog;                      // the material's scene light set and fog (SCN0 indices; -1 none)
    s32 part;                          // RmPart, -1 draws nothing
    Vec3 bmin, bmax;                   // model-space bounds at rest
    u32 pe_blend, pe_z;                // the material's GX blend mode (BP 0x41) and z mode (BP 0x40) words, bit 24 / 20 set when the material sets them (blend: bit 0 enable, 5-7 dst, 8-10 src, 11 subtract, 12-15 logic op)
    char mat_name[40];                 // its material's name (kept after the file goes: the texture labels' keywords)
    u8 ind_map;                        // 1 + the RmDraw map slot of the indirect texture that moves its screen copy ("FB") lookup, 0 none (no stage samples it)
    f32 ind_m[6];                      // that warp's matrix in texels of the copy: (ds, dt) = (m0 a + m1 b + m2 g, m3 a + m4 b + m5 g), a b g the texel's x 255 - 128
    s32 shadow_tex1;                   // 1 + the RmModel texture a shadowed material (user data "shadow") projects the stage's shadow texture through, 0 none
} BrawlMdlDraw;

typedef struct BrawlMdl {
    BrawlBres file;                    // the BRRES the MDL0 lives in (its string table)
    const u8 *m;                       // MDL0
    u32 msize, version;
    char name[64];
    u32 nbones;
    BrawlMdlBone *bone;                // by node id
    u32 nmtx;
    s32 *mtx_node;                     // matrix id -> node id, -1 weighted
    s32 *mtx_slot;                     // matrix id -> palette slot (-1 not yet made)
    RmSkin skin;                       // palette slots (joints = node ids)
    u32 ndraws;
    BrawlMdlDraw *draw;                // DrawOpa then DrawXlu
    Vec3 bmin, bmax;                   // model-space bounds of the imported vertices at rest
    // Optional before brawl_mdl_import: a CLR0 (in the same BRRES) whose material colours at
    // clr_frame replace the materials' own (TEV colours, konst colours, channel colours), and an SRT0
    // (texture matrices) and a PAT0 (texture swaps) at the same frame.
    const u8 *clr0;
    u32 clr_size;
    f32 clr_frame;
    const u8 *srt0, *pat0;
    u32 srt_size, pat_size;
    BrawlBres anm_file;                // the BRRES clr0/srt0/pat0 live in (p NULL: `file`; a fighter's motion file)
    // A second CLR0 over the first (its masks after the first's: Tabuu's motion alpha over his colour loop) at its own frame, and the
    // files an animation lives in when they are not anm_file (p NULL: none; an animation inside one of them is read there)
    const u8 *clr0b;
    u32 clrb_size;
    f32 clrb_frame;
    BrawlBres anm_more[2];
    // brawl_mdl_material_at with split_frames: the PAT0 and SRT0 at their own frames (the CLR0 at the call's): the info HUD's
    // digit models show a digit by their texture pattern and the damage by their colour (brawl_menu_model_eval)
    bool split_frames;
    f32 pat_frame, srt_frame;
    bool tex_frozen;                   // brawl_mdl_material: find textures, never add one
    // Shape-key morphs (an SHP0's vertex set, Wario's FitWarioStomach): a position array named "<m>_BodyM__<s>" has its target in "<m>_ShapeM__<s>";
    // import places each vertex at base + morph_w * (target - base) (0 the rest model). has_morph is set by an import that found one.
    f32 morph_w;
    bool has_morph;
    BrawlMdlStats st;
    // the TEX0 name of each RmModel texture the import added (the texture labels' key, skinbuild.h), "" unknown
    char (*texname)[48];
    u32 ntexname;
    // a stage's code colours one material (Hanenbow's leaves by the hits they took: "leafA"): TEV colours 0 and 1 replaced while tint_on
    const char *tint_mat;
    bool tint_on;
    u8 tint[2][4];
    // and a second one while tint2_on (a Hanenbow leaf's touch flash on its "leafB")
    const char *tint2_mat;
    bool tint2_on;
    u8 tint2[2][4];
} BrawlMdl;

// Open an MDL0 found in `file`: bones, matrix ids, blends, draw lists. err gets the reason.
bool brawl_mdl_open(BrawlMdl *md, const BrawlBres *file, const u8 *mdl0, u32 size, char *err, size_t errlen);
void brawl_mdl_close(BrawlMdl *md);
// Import every draw call into rm (one part each, BrawlMdlDraw.part), textures from `tex`.
bool brawl_mdl_import(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex);
s32 brawl_mdl_find_bone(const BrawlMdl *md, const char *name);
// Applies a VIS0 (frame `frame`) to vis[bone] (1 shown): the animated nodes only.
void brawl_mdl_vis0_apply(const BrawlBres *b, const u8 *v, u32 size, const BrawlMdl *md, f32 frame, u8 *vis);
// Joint (node) world matrices -> palette (pal[skin.nslots]).
void brawl_mdl_palette(const BrawlMdl *md, const RmMtx34 *world, struct Mat43 *pal);
// The billboard nodes of `world` (nb bones, the model's pose) turned to face the camera: `view` world -> eye, `cam` eye -> world (3 x 4)
void brawl_mdl_billboard(const BrawlMdl *md, RmMtx34 *world, u32 nb, const f32 view[3][4], const f32 cam[3][4]);
// The rest pose's world matrices (the MDL0's own bind matrices), world[nbones].
void brawl_mdl_rest_world(const BrawlMdl *md, RmMtx34 *world);
// A material's name / a node's visibility at rest (flag 0x100).
const char *brawl_mdl_material_name(const BrawlMdl *md, u32 mat);

// Material animation (render-side, per frame): whether draw call `draw`'s material is animated by the
// model's CLR0, SRT0 or PAT0 (BrawlMdl.clr0/srt0/pat0), and its RmDraw template at `frame` with them
// (the model's file must still be loaded; textures already in rm, textures the PAT0 swaps in included:
// brawl_mdl_import_pat0_textures). The template is what mesh_set_part_material takes.
bool brawl_mdl_material_animated(const BrawlMdl *md, u32 draw);
bool brawl_mdl_material_at(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex, u32 draw, f32 frame, RmDraw *out);
// The texture (and palette) names the model's PAT0 (BrawlMdl.pat0) shows in material `mat`'s map `mapid` at `frame`; false if not animated.
bool brawl_mdl_pat0_texture(const BrawlMdl *md, const char *mat, int mapid, f32 frame, const char **tex, const char **plt);
// Every texture the model's PAT0 can swap in, added to rm (before upload).
void brawl_mdl_import_pat0_textures(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex);

// NW4R animation values (ref: ogws g3d_resanm.h/.cpp): a ResAnmData field (a constant f32, or an offset
// from the field to Hermite key frames), a ResColorAnmData field (a constant RGBA, or an offset to one
// RGBA a frame, lerped), a frame wrapped (loop) or clamped to [0, frames]. `f` bounds the reads.
f32 brawl_anm_value(const BrawlBres *f, const u8 *field, bool constant, f32 frame);
u32 brawl_anm_color(const BrawlBres *f, const u8 *field, bool constant, f32 frame);
f32 brawl_anm_frame(f32 frame, u32 frames, bool loop);
