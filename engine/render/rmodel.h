// rmodel.h — the shared render model (FRONTEND §3.5): CPU-side, GPU-agnostic, game-neutral data
// that each game's model importer fills and the mesh pass (mesh.h) uploads and draws.
//
// Render-side only. Nothing here is sim state and nothing here enters the World or a snapshot: a
// model is built outside the tick from the user's own game files (or a disk cache of them) and is
// posed from the sim's joint matrices at draw time.
//
// Layout: one vertex array and one draw array per model. A draw is a run of triangles (non-indexed,
// three vertices each) under one material state. Draws are grouped into parts: a part is what one
// joint of a skeleton draws in one variant (detail level, swapped model part, texture part), so a
// posed model is "draw these parts with these bone matrices".
//
// Skinning: each vertex names one palette slot (RmVertex.bone); the caller supplies the palette at
// draw time. What a slot holds is the importer's choice:
//   - rigid: a joint's world matrix (SSB64: slot j = joint j, RM_PARENT_SLOT(j) = joint j's parent,
//     for vertices a display list loads before the joint's own matrix is pushed);
//   - weighted: a blend of joints, each times its inverse bind matrix (RmSkin below). This is how
//     the GameCube and Wii games skin: the hardware takes one matrix per vertex (GX PNMTXIDX), and
//     the game blends each envelope's matrices on the CPU every frame (HSD SetupEnvelopeModelMtx,
//     NW4R's NodeMix). rm_skin_palette does the same from the joints' world matrices.
//
// Materials keep the source hardware's description where it is cheap to evaluate on a GPU:
//   - N64: the RDP's two-cycle colour combiner and the modes that matter to a rasterizer (depth,
//     cull, blend, alpha test, filter, wrap);
//   - GameCube/Wii (RM_STAGED): a TEV-like stage program. Each stage computes
//     d +/- ((1 - c) * a + c * b), then bias, scale and clamp, for colour and alpha separately; an
//     input may be any earlier stage's result, so a game's TEV registers (PREV, REG0..2) map onto
//     the stage that last wrote them. Rasterized colours are the lit colour channels
//     (RmDraw.chan), textures come from up to RM_MAPS maps with their own coordinate generation
//     and 2x3 matrix.
// Everything else is approximated (DESIGN §1.1: graphics are tier 2).
#pragma once
#include <stddef.h>

#include "sm_types.h"

#define RM_MAX_BONES 16384         // palette slots the mesh pass accepts (Ultimate's blends: up to ~4800 a model; mods' up to ~8300)
#define RM_PARENT_SLOT(j) (40 + (j))
#define RM_MAPS 4                  // texture maps per draw
#define RM_STAGES 12               // RM_STAGED program stages per draw

typedef struct RmVertex {
    f32 pos[3];          // bone space
    f32 uv0[2], uv1[2];  // normalized, tile/set 0 and 1
    f32 uv2[2], uv3[2];  // sets 2 and 3 (RM_TG_UV2/UV3: a GX material with more than two coordinate sets, Brawl's eyes)
    u8 color[4];         // RGBA vertex colour; for RM_LIT (N64) draws xyz is a signed normal (s8), w alpha
    s8 nrm[4];           // signed normal * 127 (RM_STAGED draws); w unused
    u16 bone;            // palette slot
    u8 _pad[2];
} RmVertex;

enum { RM_WRAP_REPEAT, RM_WRAP_MIRROR, RM_WRAP_CLAMP };
// RmDraw.mip: the minification across levels (GX's *_MIP_NEAR / *_MIP_LIN, GL's *_MIPMAP_NEAREST / _LINEAR); a
// texture of one level reads level 0 whatever the mode.
// The high nibble: log2 of the most anisotropic samples (RM_MIP_ANISO(n); 0 none), the gpu backend's (GL reads the mode alone).
enum { RM_MIP_NONE, RM_MIP_NEAREST, RM_MIP_LINEAR };
#define RM_MIP_MODE(m) ((m) & 3)
#define RM_MIP_ANISO_LOG2(m) ((m) >> 4)

// Material flags (RmDraw.flags), derived from the source's modes by the importer.
enum {
    RM_LIT = 1 << 0,          // N64: shade = lighting from the vertex normal, else the vertex colour
    RM_CULL_BACK = 1 << 1,
    RM_CULL_FRONT = 1 << 2,
    RM_ZTEST = 1 << 3,
    RM_ZWRITE = 1 << 4,
    RM_BLEND = 1 << 5,        // alpha blend (translucent pass); RmDraw.blend_src/dst pick the factors
    RM_ALPHA_TEST = 1 << 6,   // discard below RmDraw.alpha_ref
    RM_DECAL = 1 << 7,        // polygon offset toward the viewer
    RM_TWO_CYCLE = 1 << 8,    // evaluate both combiner cycles
    RM_TEXGEN = 1 << 9,       // N64: spherical environment mapping from the normal
    RM_FILTER_POINT = 1 << 10,
    RM_SHADE = 1 << 11,       // N64: Gouraud shade input on (else shade = white)
    RM_FOG = 1 << 12,
    RM_BILLBOARD = 1 << 13,   // the bone's rotation faces the camera (stage clouds, trees)
    RM_STAGED = 1 << 14,      // GameCube/Wii: the stage program (RmStage) instead of the N64 combiner
    RM_GX_SPEC = 1 << 15,     // channel 1 with GX's specular attenuation (GXInitLightShininess), else a Phong power
    RM_PIXEL = 1 << 16,       // RM_STAGED lit per pixel (the later games' shaders, approximated): see RmDraw.nrm_tex
    RM_BAKED = 1 << 18,       // with RM_PIXEL: a baked-lightmap stage material (map 0 the albedo x map 1 the lightmap): lightmap x 8 + the sun's N.L, in linear light (MeshView.bake_*)
    RM_WATER = 1 << 19,       // with RM_STAGED: Ultimate's layered water / falls shader (mesh_gl.c water_frag): the vertex's colour and its weights in RmVertex.nrm (x y z w, x 2/127), RmDraw.pbr x distortion, y mask gain, z colour gain
    RM_SHADOW_RECV = 1 << 20, // Ultimate's unlit stage materials that take the fighters' sun shadow: colour x clamp(P^4 + floor) in linear light (MeshView.shadow_p)
    RM_BLEND_SUB = 1 << 21,   // with RM_BLEND: GX_BM_SUBTRACT, dst - src (the blend factors are unused; alpha is not multiplied in): Brawl's "genzan" materials
    RM_POINT = 1 << 22,       // GX points: each point is a quad of two triangles at one position; RmVertex.uv2 is the corner (+-1) and uv3.x the half side in pixels of a 640 x 480 frame (clip offset in the vertex stage). Never culled
    RM_ZWRITE_BLEND = 1 << 23,// with RM_BLEND and RM_ZWRITE: the draw writes depth in the translucent pass too (GX: the z mode's update bit holds whatever
                              // the blend; Brawl), else a blending draw writes depth only in layers 2 and 3
    RM_TEXGEN_LINEAR = 1 << 24,  // with RM_TEXGEN: N64 G_TEXTURE_GEN_LINEAR, (s, t) = acos(-n.xy) / pi instead of n.xy / 2 + 1/2 (a uniform, no shader variant)
    RM_SKYGLOW = 1 << 17,    // with RM_PIXEL: Ultimate's sky dome: the view's sun glow (MeshView.sky_sun / sky_glow) is added to the colour
};

// RmDraw.s4: Smash 4's fighter shader as the game's own (shader/texas_cross.nsh, research/sm4sh/graphics.md)
enum {
    RM_S4 = 1,                // the game's light model (gamma space): hemisphere + key + fill, screen-blended highlight
    RM_S4_SOFT = 2,           // soft lighting (RmDraw.sss: NU_softLightingParams)
    RM_S4_RAMP = 4,           // the key light through a diffuse ramp (RmDraw.prm_tex) instead of N.L
    RM_S4_UNLIT = 8,          // no light (the colour as it is)
    RM_S4_REFL = 16,          // a reflection (RmDraw.prim: NU_reflectionColor rgb / 4, its tint amount / 4) screen-blended
};

// Colour combiner selectors, one cycle: (a - b) * c + d for colour and alpha. Values follow the
// N64 RDP's (G_CCMUX_*, G_ACMUX_*), decoded per input slot so the shader can index them.
typedef struct RmCombine { u8 c[4], a[4]; } RmCombine;

// --- the stage program (RM_STAGED) ---
// Stage inputs. For an alpha input the "C" codes read the same source's alpha.
enum {
    RM_IN_ZERO, RM_IN_ONE, RM_IN_HALF,
    RM_IN_TEXC, RM_IN_TEXA,            // the stage's texture map (RmStage.map)
    RM_IN_RAS0C, RM_IN_RAS0A,          // colour channel 0 (diffuse lighting / vertex colour)
    RM_IN_RAS1C, RM_IN_RAS1A,          // colour channel 1 (specular lighting)
    RM_IN_KC, RM_IN_KA,                // the stage's constant (RmStage.k): rgb, aaa
    RM_IN_KR, RM_IN_KG, RM_IN_KB,      // one constant channel, broadcast
    RM_IN_WTX, RM_IN_WTW,              // a per-vertex weight, broadcast: RmVertex.nrm x / w x 2/127 (unlit draws that carry weights there)
    RM_IN_STAGEC = 16,                 // + k: stage k's colour (k < RM_STAGES)
    RM_IN_STAGEA = 32,                 // + k: stage k's alpha, broadcast
};
// (28..31 lie between the stage colours 16..27 and the stage alphas 32..)
enum { RM_IN_RAS0R = 28, RM_IN_RAS0G, RM_IN_RAS0B };   // channel 0's red / green / blue, broadcast (Ultimate's dome: weights in the vertex colour)
// RM_OP_ADD_LIN: the sum in linear light, d + mix(a, b, c) with a, b and d decoded (^2.2), c as it is, and the result encoded: layers a
// game adds in linear light (the stage's colours are encoded, where a plain sum is too bright). Colour only.
enum { RM_OP_ADD, RM_OP_SUB, RM_OP_ADD_LIN };
// RmStage.tswap: the source channel (0 r, 1 g, 2 b, 3 a) of each of r, g, b, a; identity is 0 (GX's TEV swap tables).
#define RM_SWAP(r, g, b, a) ((u8)(((r) | ((g) << 2) | ((b) << 4) | ((a) << 6)) ^ 0xE4))
enum { RM_BIAS_ZERO, RM_BIAS_HALF, RM_BIAS_MHALF };
enum { RM_SCALE_1, RM_SCALE_2, RM_SCALE_4, RM_SCALE_HALF };
typedef struct RmStage {
    u8 cin[4], ain[4];       // a, b, c, d: out = d op ((1 - c) * a + c * b)
    u8 cop, aop;             // RM_OP_*
    u8 cbias, abias;         // RM_BIAS_*
    u8 cscale, ascale;       // RM_SCALE_*
    u8 cclamp, aclamp;       // clamp to [0, 1]
    s8 map;                  // texture map sampled as TEXC/TEXA, -1 none
    u8 tswap;                // the texture's channels as TEXC/TEXA read them: RM_SWAP(r, g, b, a) (0: as they are)
    u8 _pad[2];
    u8 k[4];                 // constant RGBA
} RmStage;

// Rasterized colour channel 0 (RmDraw.chan).
enum {
    RM_CHAN_WHITE,           // constant white
    RM_CHAN_VTX,             // the vertex colour
    RM_CHAN_LIT,             // RmDraw.amb * view ambient + lights from the normal (alpha 1)
    RM_CHAN_LIT_VTX,         // RM_CHAN_LIT times the vertex colour (rgba)
};
// Texture coordinate generation per map (RmDraw.texgen).
enum {
    RM_TG_UV0, RM_TG_UV1,    // a vertex UV set through the map's matrix
    RM_TG_SPHERE,            // reflection: the eye-space normal (x, -y) * 0.5 + 0.5 through the matrix
    RM_TG_PROJ,              // projected: the world position through the view's MeshView.tex_proj (s, t, q)
    RM_TG_UV2, RM_TG_UV3,    // vertex UV sets 2 and 3 through the map's matrix
};
// The vertex UV set a texgen reads (RM_TG_UV0..UV3), NULL for a generated one.
static inline const f32 *rm_vertex_uv(const RmVertex *v, int tg)
{
    return tg == RM_TG_UV0 ? v->uv0 : tg == RM_TG_UV1 ? v->uv1 : tg == RM_TG_UV2 ? v->uv2 : tg == RM_TG_UV3 ? v->uv3 : NULL;
}
// Blend factors (RmDraw.blend_src/dst); both RM_BF_DEFAULT = SRC_ALPHA, INV_SRC_ALPHA.
enum {
    RM_BF_DEFAULT, RM_BF_ZERO, RM_BF_ONE, RM_BF_SRC_COLOR, RM_BF_INV_SRC_COLOR, RM_BF_DST_COLOR,
    RM_BF_INV_DST_COLOR, RM_BF_SRC_ALPHA, RM_BF_INV_SRC_ALPHA, RM_BF_DST_ALPHA, RM_BF_INV_DST_ALPHA,
};

typedef struct RmDraw {
    u32 first, count;            // vertex range (count is a multiple of 3)
    s32 tex[RM_MAPS];            // RmModel.tex index per tile/map, -1 = none
    u8 wrap[RM_MAPS][2];         // [map][s,t] RM_WRAP_*
    u8 texgen[RM_MAPS];          // RM_TG_* (RM_STAGED)
    u8 mip[RM_MAPS];             // per map: RM_MIP_* (how its texture's mip chain, RmTexture.levels, is read when minified);
                                 // nrm_tex / prm_tex follow their uv slot's. RM_MIP_NONE (0) reads level 0 alone
    s8 lod_bias[RM_MAPS];        // per map: the sampler's LOD bias in eighths of a level (with a RM_MIP_* mode)
    f32 texmtx[RM_MAPS][6];      // (s, t) = (m0 u + m1 v + m2, m3 u + m4 v + m5); identity by default
    u32 flags;                   // RM_*
    RmCombine cc[2];             // cycle 0, cycle 1
    u8 prim[4], env[4], fog[4];
    f32 prim_lod;                // primitive LOD fraction, 0..1
    f32 alpha_ref;
    f32 texgen_scale[2];         // texture size in texels for RM_TEXGEN (0: none)
    u8 layer;                    // 0 opaque list, 1 translucent list (the source's split, if any), 2 cut-outs
                                 // drawn between them (HSD's TEXEDGE pass), 3 the opaque pass even when blending
    // RM_STAGED
    u8 nstages;                  // stage[0..nstages-1]; the last one's result is the colour
    u8 chan;                     // RM_CHAN_*
    u8 blend_src, blend_dst;     // RM_BF_*
    u8 amb[4];                   // material ambient (RM_CHAN_LIT); N64: the ambient light's colour when lcol[3] is set
    u8 lcol[4];                  // N64 lit draws: the diffuse light's colour (rgb), lcol[3] 0 = white lights
    u8 mlamb[4], mlcol[4];       // N64: the light colours the draw's material set, whatever they are (the effects' lit shade; [3] 0: none set)
    f32 shininess;               // specular exponent for RAS1 (0: channel 1 is black)
    RmStage stage[RM_STAGES];
    // RM_PIXEL: channel 0 (RAS0) is the diffuse light evaluated per pixel (the view's lights and a
    // sky/ground ambient over the normal-mapped normal, times the ambient occlusion and 1 - metalness;
    // times the vertex colour for RM_CHAN_LIT_VTX), and after the program a GGX specular (the lights' and
    // an environment's, the metal's colour from map 0) and a rim are added.
    s32 nrm_tex, prm_tex;        // RmModel textures: tangent-space normal (xy in rg), PRM (r metalness,
                                 // g roughness, b ambient occlusion, a specular); -1 none
    u8 nrm_uv, prm_uv;           // the map slot whose texture coordinates each reads
    u8 fres_pow;                 // Smash 4's fresnel: 16 x NU_fresnelParams.x (its exponent is 1 + that); 0 none
    u8 s4;                       // Smash 4's own fighter shading (RM_S4_*; mesh_gl.c s4_light): 0 the generic RM_PIXEL
    f32 pbr[4];                  // roughness, metalness, specular (without a PRM map); [3] > 0: Smash 4 NU_aoMinGain
                                 // over the normal map's alpha (rgb 8 bits each, r high, + 1; mesh_gl.c g_aotint).
                                 // RM_S4: [0] the Blinn-Phong exponent (NU_specularParams.y), [1] NU_aoMinGain.w,
                                 // [2] NU_specularColor.w (the highlight's tint by the colour); prm_tex the diffuse
                                 // ramp; env the specular colour (rgb / 2 in 8 bits)
    f32 rim[4];                  // rim colour (rgb) and strength (a)
    f32 sss2[4];                 // Ultimate skin: [0] CustomVector30.y (the wrap), [1] 1 = the game's structure (the albedo kept; the ambient
                                 // x mix(albedo, colour, M), the direct light x (1 - M), a wrapped light x colour x M), M = PRM.r x strength
    f32 sss[4];                  // subsurface scattering colour (rgb) and strength (a): the PRM's red is then
                                 // the scattering's mask, not metalness (skin), and the albedo blends toward the
                                 // colour (linear) by red x strength (Ultimate). A negative strength: soft lighting
                                 // instead (Smash 4 NU_softLightingParams: rgb = saturation, darkening, lambert scale)
} RmDraw;

typedef struct RmTexture {
    u16 w, h;
    u32 key;                     // importer's dedupe key (hash of the source)
    u8 *rgba;                    // w*h*4, top row first; then the file's own mip levels 1..levels-1, each
                                 // rm_level_dim(w, l) x rm_level_dim(h, l), contiguous (rm_texture_level)
    u8 levels;                   // levels in rgba (0 or 1: level 0 only)
} RmTexture;

// Mip chains (FRONTEND §3.5 "Mip chains"): a level's side, the chain's bytes, the offset of level l in rgba,
// and the most levels a w x h image has (down to 1 x 1).
static inline u32 rm_level_dim(u32 d, u32 l) { d = l < 32 ? d >> l : 0; return d ? d : 1; }
size_t rm_chain_bytes(u32 w, u32 h, u32 levels);
static inline size_t rm_texture_level(u32 w, u32 h, u32 l) { return rm_chain_bytes(w, h, l); }
u32 rm_max_levels(u32 w, u32 h);
static inline u32 rm_texture_levels(const RmTexture *t) { return t->levels ? t->levels : 1; }

typedef struct RmPart { u32 first_draw, ndraws; } RmPart;

typedef struct RmModel {
    RmVertex *v;
    u32 nv, capv;
    RmDraw *d;
    u32 nd, capd;
    RmTexture *t;
    u32 nt, capt;
    RmPart *p;
    u32 np, capp;
    Vec3 bmin, bmax;             // bone-space bounds of every vertex (rough; for framing)
} RmModel;

void rm_init(RmModel *m);
void rm_free(RmModel *m);
RmVertex *rm_push_verts(RmModel *m, u32 n);
RmDraw *rm_push_draw(RmModel *m);
// Adds a texture (takes ownership of rgba), or returns the existing index with the same key.
s32 rm_add_texture(RmModel *m, u32 key, u16 w, u16 h, u8 *rgba);
// The same with a mip chain: rgba holds `levels` levels (rm_chain_bytes(w, h, levels) bytes).
s32 rm_add_texture_levels(RmModel *m, u32 key, u16 w, u16 h, u32 levels, u8 *rgba);
// A box-filtered chain of `levels` levels below level 0 (each texel the mean of four; straight alpha), in a new buffer
// that starts with a copy of level 0 (NULL on failure). For images the importers make themselves, and for a texture
// whose level 0 was edited after import (its old levels are stale).
u8 *rm_box_chain(const u8 *rgba0, u32 w, u32 h, u32 levels);
s32 rm_find_texture(const RmModel *m, u32 key);
// Begin / end a part: the draws pushed in between. Returns the part index.
u32 rm_part_begin(RmModel *m);
void rm_part_end(RmModel *m, u32 part);
size_t rm_bytes(const RmModel *m);
// FNV-1a over bytes, for texture keys.
u32 rm_hash(u32 h, const void *p, size_t n);

// A 2D image for UI (sprites, portraits, wallpapers): straight RGBA8, top row first.
typedef struct RmImage {
    u16 w, h;
    u8 *rgba;
} RmImage;
void rm_image_free(RmImage *im);
// The stage select's art (FRONTEND §3.12), as the games' *_stage_select_art loaders take it: the close-up's
// picture (the game's preview, else its icon) or the stage list's small tile (its icon, else the preview).
// Every loader returns straight (not premultiplied) sRGB RGBA, like the rest of the UI art.
enum { STAGE_ART_PREVIEW = 0, STAGE_ART_ICON = 1 };

// --- weighted skinning: palette slots as blends of joints ---
// A 3x4 affine matrix as rows (x, y, z) with the translation in column 3: the layout the
// GameCube/Wii games keep (HSD Mtx, NW4R Mtx34). The mesh pass takes Mat43 (sm_hit.h); rm_skin
// converts.
typedef struct RmMtx34 { f32 m[3][4]; } RmMtx34;
typedef struct RmInfl {
    u16 joint;
    u8 inv_bind;                 // times the joint's inverse bind matrix
    u8 _pad;
    f32 weight;
} RmInfl;
typedef struct RmSkinSlot { u32 first, n; } RmSkinSlot;   // influences [first, first + n)
typedef struct RmSkin {
    u32 nslots, capslots;
    RmSkinSlot *slot;
    u32 ninfl, capinfl;
    RmInfl *infl;
    u32 njoints;
    RmMtx34 *inv_bind;           // per joint (identity where the source has none)
} RmSkin;
void rm_skin_init(RmSkin *s, u32 njoints);
void rm_skin_free(RmSkin *s);
// The slot for a blend of n influences (weights as given), reusing an identical existing slot.
u16 rm_skin_slot(RmSkin *s, const RmInfl *infl, u32 n);
// Every slot's matrix from the joints' world matrices (world[njoints]), as the mesh pass's
// palette (pal[nslots], Mat43 layout: m[column][row]).
struct Mat43;
void rm_skin_palette(const RmSkin *s, const RmMtx34 *world, struct Mat43 *pal);

// Helper-bone constraints (Namco's NU helper bones: Smash 4's model.nhb, Ultimate's model.nuhlpb; claims
// sm4sh.fmt.nhb, ult.fmt.nuhlpb). The animations leave helper bones (elbow and knee pads, wrist and arm
// twists, cloth) at rest under their parents; each constraint turns its target bone from the pose:
//   orient: the target's rotation, as Euler angles (Z, Y, X; X applied first), each angle moved toward
//           the source bone's by that axis's weight (0 keeps the target's, 1 takes the source's);
//   aim:    the target's local `aim` axis turned toward the source bone's position.
// Evaluated in the root bone's frame (the model's placement, a facing turn or mirror, taken out), bones
// in index order (parents first), each target's descendants following it, as ssbh_wgpu's
// animation/constraints.rs does it (tier 3; the game's own evaluation order is not known).
enum { RM_CON_ORIENT, RM_CON_AIM };
typedef struct RmConstraint {
    u8 kind;
    u8 _pad;
    s16 target, source;          // bone indices
    s16 _pad2;
    f32 axes[3];                 // orient: per-axis weights (x, y, z)
    f32 aim[3];                  // aim: the target's local axis to point at the source
} RmConstraint;
// world[nbones] in place; parent[b] < b (or -1). Constraints whose bones are out of range are skipped.
void rm_constraints_apply(const RmConstraint *c, u32 nc, const s16 *parent, u32 nbones, RmMtx34 *world);

// --- the stance mirror as Smash 4 and Ultimate draw it (claims ult.anim.flip-draw, sm4sh.anim.flip) ---
// A fighter facing left in a mirrored stance shows its pose mirrored by trading each left bone's motion for its right
// twin's, not by mirroring the mesh, so its textures read the right way round (Luigi's cap "L", Villager's shirt "1"). The
// twins by name: one capital L or R swapped for the other names another bone, case aside (Ultimate's ArmL / ArmR, FingerL11,
// S_SkirtFL1, ToeLa; Smash 4's LShoulderN / RShoulderN, HLP_LArmTwistjb / HLP_RArmTwistJb). A bone without a twin mirrors in
// place. The mirror's axis is the model's lateral one, found from the twins' rest places.
// rm_lr_table: names[n] (each `stride` bytes apart), bind[n] (rest world, model space) -> swap[n] (each bone's twin,
// itself if none) and corr[n] = bind(twin)^-1 x mirror x bind(bone). Returns the twins found (few: draw the plain mirror).
u32 rm_lr_table(const char *names, size_t stride, u32 n, const RmMtx34 *bind, s16 *swap, RmMtx34 *corr);
// A mirrored placement's bone matrices (world[n], determinant < 0) as the traded pose (out[n], determinant > 0: the faces
// don't turn over): out[b] = world[swap[b]] x corr[b]. The same surface for a model symmetric at rest.
void rm_lr_unmirror(u32 n, const s16 *swap, const RmMtx34 *corr, const RmMtx34 *world, RmMtx34 *out);
// Makes bones a and b twins after rm_lr_table (a pair its name rule misses: Ness's Bat and BatL, the bat's two hands' joints), their corr recomputed.
void rm_lr_retwin(u32 n, const RmMtx34 *bind, s16 *swap, RmMtx34 *corr, u32 a, u32 b);
