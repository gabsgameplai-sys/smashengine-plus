// ult_mdl.h — Ultimate's model files (SSBH): .numdlb (model), .numshb (meshes), .numatb (materials),
// plus the visibility group of an .nuanmb, read into plain C views of the file bytes. Render-side
// (library ultimaterender); the sim reads .nusktb and .nuanmb transforms itself (ult_anim.h).
//
// Why here in C and not in the Rust tool (ultx, which could use ssbh_data and write an intermediate
// file): the layouts are fixed and small, the sim side already parses SSBH in C (ult_anim.c), and an
// extraction cache of raw files imports with no Rust
// toolchain at all; ultx stays the archive reader only (ult_fs.h).
//
// Every SSBH file: "HBSS" at 0, the format magic at 0x10, u16 major/minor at 0x14, data at 0x18;
// pointers are u64 offsets relative to their own position (0 = null), arrays {u64 rel, u64 count},
// strings a u64 rel pointer to NUL-terminated text (claim ult.fmt.ssbh). Layouts (tier 3:
// ultimate-research/ssbh_lib src/formats; claims ult.fmt.numdlb, ult.fmt.numshb, ult.fmt.numatb):
//
// MODL 1.7 (.numdlb): model name, skeleton file, material files[], animation file (ptr), mesh file,
//   entries[] {mesh object name, u64 subindex, material label} (24 bytes).
// MESH 1.10 (.numshb): name, bounding info (100 bytes), u32, objects[] (208 bytes each: name,
//   u64 subindex, parent bone name, u32 vertex count, index count, u32, 4 x u32 buffer offsets,
//   4 x u32 strides, u32 index offset, u32, u32 draw element type (0 u16, 1 u32), u32 skinned,
//   s32 sort bias, u8 no depth write, u8 no depth test, 2 pad, bounding info (100), attributes[]
//   (48 each: u32 usage (0 position, 1 normal, 2 binormal, 3 tangent, 4 texcoord, 5 colour set),
//   u32 data type (0 float3, 2 byte4, 4 float4, 5 half4, 7 float2, 8 half2), u32 buffer index,
//   u32 offset within the stride, u64 subindex, name, names[] (the first is the one shaders use:
//   "map1", "uvSet", "colorSet1", ...))), buffer sizes[], u64 index size, vertex buffers[]
//   (byte buffers), index buffer, rigging groups[] (40 each: mesh object name, u64 subindex,
//   u8 max influences, u8, 6 pad, bone buffers[] {bone name, byte buffer of {u16 vertex, f32 weight}}).
//   An object without a rigging group, or whose group has no bone buffers, is parented: its vertices
//   are in its parent bone's space.
// MATL 1.6 (.numatb): entries[] {label, attributes[] {u64 param id, u64 rel ptr, u64 data type},
//   shader label} (32 bytes); value types 1 float, 2 bool (u32), 5 vector4, 11 string, 14 sampler
//   (wrap s/t/r, min, mag, filtering, border colour, 2 u32, lod bias, anisotropy), 16 UV transform,
//   17 blend state (source colour, op, destination colour, source alpha, op, destination alpha,
//   alpha to coverage, 3 u32), 18 rasterizer state (fill, cull: 0 back 1 front 2 none, depth bias,
//   ...). Param ids: Texture0..15 = 92..107 (Texture16 = 307), Sampler0..15 = 108..123,
//   CustomVector0..19 = 152..171, CustomVector20..47 = 315..342, CustomBoolean0..12 = 232..244,
//   CustomFloat0..19 = 192..211, BlendState0 = 280, RasterizerState0 = 291.
// ANIM 2.x visibility group (type 2; ult_anim.h has the transform groups): nodes {name, tracks[]},
//   each track a boolean per frame: direct (1 byte a frame) or compressed (a 16-byte header {u16,
//   u16 flags, u16 default offset, u16 bits per frame, u32 data offset, u32 frames}, then the bits,
//   LSB first).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

typedef struct UltModlEntry { const char *mesh; u32 sub; const char *mat; } UltModlEntry;
typedef struct UltModl {
    const char *skel, *mesh;
    u32 nmatl;
    const char *matl[4];
    u32 n;
    UltModlEntry *e;
} UltModl;
bool ult_modl_parse(const u8 *d, u32 size, UltModl *out, char *err, size_t errlen);
void ult_modl_free(UltModl *m);

enum { ULT_ATTR_POS, ULT_ATTR_NRM, ULT_ATTR_BINRM, ULT_ATTR_TAN, ULT_ATTR_UV, ULT_ATTR_COLOR };
enum { ULT_DT_F3 = 0, ULT_DT_B4 = 2, ULT_DT_F4 = 4, ULT_DT_H4 = 5, ULT_DT_F2 = 7, ULT_DT_H2 = 8 };
typedef struct UltMeshAttr { u32 usage, type, buf, off; const char *name; } UltMeshAttr;
typedef struct UltMeshObj {
    const char *name, *parent;
    u32 sub, nverts, nidx, idx32, skinned, idx_off;
    s32 sort_bias;
    u8 no_zwrite, no_ztest;
    u32 boff[4], stride[4];
    u32 nattr;
    UltMeshAttr attr[16];
    s32 rig;                  // rigging group, -1 parented
} UltMeshObj;
typedef struct UltMeshBone { const char *bone; const u8 *w; u32 nw; } UltMeshBone;   // w: nw x {u16, f32}
typedef struct UltMeshRig { const char *name; u32 sub, nbones; UltMeshBone *bone; } UltMeshRig;
typedef struct UltMesh {
    u32 nobj;
    UltMeshObj *obj;
    u32 nvb;
    const u8 *vb[4];
    u64 vbsize[4];
    const u8 *ib;
    u64 ibsize;
    u32 nrig;
    UltMeshRig *rig;
} UltMesh;
bool ult_mesh_parse(const u8 *d, u32 size, UltMesh *out, char *err, size_t errlen);
void ult_mesh_free(UltMesh *m);
// An attribute's value for vertex v as 4 floats (missing components 0, w 1). False if out of range.
bool ult_mesh_attr(const UltMesh *m, const UltMeshObj *o, const UltMeshAttr *a, u32 v, f32 out[4]);
// The first attribute of a usage whose name (names[0]) is `name` (NULL: any), or NULL.
const UltMeshAttr *ult_mesh_find_attr(const UltMeshObj *o, u32 usage, const char *name);

#define ULT_MAT_TEX 20            // Texture0..Texture19 (Texture16 at index 16)
#define ULT_MAT_VEC 48
#define ULT_MAT_BOOL 13
#define ULT_MAT_FLOAT 20
// A sampler (claim ult.fmt.matl-sampler): wraps 0 repeat 1 clamp 2 mirror 3 border; min 0 nearest, 1 and 2 linear across the mip
// levels; mag 0 nearest, 1 and 2 linear; filtering 2 anisotropic; lod_bias in levels; aniso the most samples (1..16).
typedef struct UltSampler { u8 wrap_s, wrap_t, min, mag, filtering, aniso; f32 lod_bias; } UltSampler;
typedef struct UltMatl1 {
    const char *label, *shader;
    const char *tex[ULT_MAT_TEX];
    UltSampler smp[ULT_MAT_TEX];
    u64 has_vec, has_bool, has_float;   // bit i: CustomVector/Boolean/Float i present
    f32 vec[ULT_MAT_VEC][4];
    u8 bools[ULT_MAT_BOOL];
    f32 floats[ULT_MAT_FLOAT];
    bool has_blend, has_raster;
    u32 blend[7];             // src colour, op, dst colour, src alpha, op, dst alpha, alpha to coverage
    u32 cull;                 // 0 back, 1 front, 2 none
} UltMatl1;
typedef struct UltMatl { u32 n; UltMatl1 *m; } UltMatl;
bool ult_matl_parse(const u8 *d, u32 size, UltMatl *out, char *err, size_t errlen);
void ult_matl_free(UltMatl *m);
const UltMatl1 *ult_matl_find(const UltMatl *m, const char *label);

// The visibility group of an animation: per node, a boolean per frame (frames[] bytes 0/1).
typedef struct UltVisTrack { char node[80]; u32 frames; u8 *v; } UltVisTrack;
typedef struct UltVisAnim { f32 final_frame; u32 n; UltVisTrack *t; } UltVisAnim;
bool ult_vis_parse(const u8 *d, u32 size, UltVisAnim *out, char *err, size_t errlen);
void ult_vis_free(UltVisAnim *a);
// A track's value at `frame` (the whole frame at or below; the last value past the end).
bool ult_vis_at(const UltVisTrack *t, f32 frame);

// The material group of an animation (group type 4; claim ult.fmt.nuanmb-material, tier 3: ssbh_data anim_data v2 vector4
// tracks): per material label and CustomVectorN, one RGBA value per frame. Only tracks that change (frames > 1) are kept; a
// constant track is the material's own value. Compressed (comp 4): header {u32 flags, u16 default offset, u16 bits per frame,
// u32 data offset, u32 count}, then per component {f32 min, f32 max, u64 bits}, the default value, then the bit stream (LSB
// first, components in order, value = min + (max - min) k / (2^bits - 1)).
typedef struct UltMatTrack { char node[80]; u32 vec; u32 frames; f32 (*v)[4]; } UltMatTrack;
typedef struct UltMatAnim { f32 final_frame; u32 n; UltMatTrack *t; } UltMatAnim;
bool ult_matanim_parse(const u8 *d, u32 size, UltMatAnim *out, char *err, size_t errlen);
// The same for CustomVector`only` alone, its constant tracks kept too (compression 5: one frame, the motion's own value): a fighter's
// motions each set their eyes' CustomVector31 (the iris layer's uv transform), most as a constant (claim ult.model.eye-uv).
// only = ULT_MATANIM_SHADE: the eye shading values motions set (CustomVector11 / 30, constants kept, and CustomBoolean1 / 3 as vec 1001 / 1003, the
// value 0 / 1 in v[f][0]; claim ult.model.eye-shade).
#define ULT_MATANIM_SHADE (-3)
bool ult_matanim_parse_vec(const u8 *d, u32 size, s32 only, UltMatAnim *out, char *err, size_t errlen);
void ult_matanim_free(UltMatAnim *a);
// A track's value at `frame` (looping over its length; no interpolation: one value per frame).
void ult_matanim_at(const UltMatTrack *t, f32 frame, f32 out[4]);

// .numshexb (claim ult.fmt.numshexb; tier 3: ssbh_lib formats/meshex.rs): not an SSBH file. u64 file
// size, u32 entry count, u32 group count, then absolute u64 offsets of the whole-model data, the groups
// (mesh objects by name), the entries (one per mesh object, in the .numshb's order) and the entry flags
// (u16 each: bit 0 draw the model, bit 1 cast a shadow). draw[i] gets entry i's bit 0 (n entries
// expected). False if the file doesn't hold n entries.
bool ult_meshex_draw_flags(const u8 *d, u32 size, u32 n, u8 *draw);

// HLPB 1.1 (.nuhlpb, claim ult.fmt.nuhlpb; tier 3: ssbh_lib formats/hlpb.rs, checked on the fighters'
// files): aim constraints[] (144 bytes: name, aim bone 1, aim bone 2, aim type 1, 2 ("DEFAULT"), target
// bone 1, 2, u32 0, u32 1, f32 aim[3], up[3], quat1[4], quat2[4], 6 f32 0), orient constraints[] (112
// bytes: name, parent bone 1, 2, source bone, target bone, u32 type (0..2), f32 axes[3], quat1[4],
// quat2[4], range min[3], max[3] (+-180)), constraint indices[] and types[] (u32: 0 aim, 1 orient).
typedef struct UltHlpbCon { u8 aim; const char *source, *target; f32 v[3]; } UltHlpbCon;   // v: axes or aim
typedef struct UltHlpb { u32 n; UltHlpbCon *c; } UltHlpb;
bool ult_hlpb_parse(const u8 *d, u32 size, UltHlpb *out);
void ult_hlpb_free(UltHlpb *h);

// SSBH header check: the format magic ("LDOM", "HSEM", ...) and version.
bool ult_ssbh_check(const u8 *d, u32 size, const char *magic, u16 *major, u16 *minor);

// A stage's light set, render/light/<name>.nuanmb (claim ult.stage.light; tier 3: ssbh_wgpu animation/lighting.rs, the
// Stage Light Parameters page of ScanMountGoat's Smush-Material-Research; the layout as ult_anim.h, read here at frame 0
// from direct and constant tracks): the transform group's node LightChr lights the fighters, its colour CustomVector0.rgb
// x CustomFloat0, its direction the Transform's rotation applied to +z (toward the light); node
// sceneAttributesForShaderFX's CustomVector8 is the rim colour (rgb) and amount (a).
typedef struct UltLightSet {
    bool chr;                 // LightChr found
    f32 chr_dir[3], chr_col[3];
    f32 chr_str, stg_str;     // CustomFloat0 of LightChr / LightStg0: the strength inside chr_col / stg_col (colour = col / strength)
    f32 rim[4];               // (1, 1, 1, 1) when absent (ssbh_wgpu's default)
    // the sky dome's sun glow (claim ult.stage.sky-glow): the scene node's CustomVector2 (glow colour), CustomVector3 (a
    // rotation: its +z is minus the direction toward the sun) and CustomVector10.z (the exponent), first frame
    bool sky;
    f32 sky_sun[3], sky_glow[3], sky_exp;
    // the scene's distance fog (claim ult.shader.scene-fog): CustomVector1.rgb the haze colour, CustomVector13 (near, far, max, bias) the distance term
    bool fog;
    f32 fog_col[3], fog_near, fog_far, fog_max, fog_b;
    bool stg;                 // LightStg0 found: the stage's sun (the baked materials' direct light; its direction is toward the sun)
    f32 stg_dir[3], stg_col[3];
    u32 frames;               // the most frames any read track has (an uncompressed track stores one value per frame)
} UltLightSet;
bool ult_lightset_parse(const u8 *d, u32 size, UltLightSet *out);
// The same at frame `frame` of its tracks (a track with fewer frames gives its last; a change light set such as Final Destination's
// light_light_dark.nuanmb animates over the change).
bool ult_lightset_parse_at(const u8 *d, u32 size, u32 frame, UltLightSet *out);
// A stage's ambient probes, render/chara*.shpcanim ("SHAN", claim ult.stage.shpc, tier 4: read from Battlefield's and
// Final Destination's files): a grid of probes (u32 nx, ny, nz at 0xA4; f32 spacing xyz at 0xB0, minimum xyz at 0xC8,
// maximum at 0xD4; u32 12 coefficients, f32 offset, f32 scale, u32 count at 0xE0; u16 probe index per cell from 0xF0,
// x fastest; then per probe 12 bytes, value = offset + byte x scale, per channel r g b four coefficients: the constant,
// then the linear ones taken as y, z, x with the usual sign pattern, irradiance(n) = c0 - c1 n.y + c2 n.z - c3 n.x).
// out: per channel (x, y, z, constant) at world position (x, y), the nearest cells blended. False when unreadable.
bool ult_shpc_sample(const u8 *d, u32 size, f32 x, f32 y, f32 out[3][4]);
// A keyed probe animation, a stage's render/stage_<w>.shpcanim (claim ult.stage.fd-stage-probes, tier 4: Final Destination's files against the
// game's scene constants c11[76..87]): u32 frames at 0x4, u32 keys n at 0x8, n u32 key frames at 0x80, then n u32 offsets of "TPCB" blocks laid
// out as the chara grid's (above, from the block's start). The stage takes one probe, the first of each block, as the scene's ambient: per
// channel the stored (L0, L1 y, z, x) times (0.282095, 0.325735) = irradiance / pi, in the vertex shader's order (x, y, z, constant),
// dotted with (world normal, 1). Writes up to cap keys' frames t[k] and coefficients c[k]; returns the key count, 0 when unreadable.
u32 ult_shan_keys(const u8 *d, u32 size, f32 *t, f32 (*c)[12], u32 cap);
// Ultimate's colour grading LUT, lut/color_grading_lut.nutexb (claim ult.post.lut): 16 x 16 x 16 RGBA8 block-linear
// (one GOB wide, a block 1 GOB high and 16 deep) then the nutexb footer. rgb_out[16^3 * 3], red fastest.
bool ult_lut_decode(const u8 *d, u32 size, u8 *rgb_out);
