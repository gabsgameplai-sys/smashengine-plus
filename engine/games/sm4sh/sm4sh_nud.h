// sm4sh_nud.h — Smash 4 (Wii U) model meshes (.nud) and texture sets (.nut), parsed render-side
// (library sm4shrender; nothing here is read by the sim). Formats are tier 3 (claims sm4sh.fmt.nud,
// sm4sh.fmt.nut; community references: Smash Forge Filetypes/Models/Nud/NUD.cs, Filetypes/Textures/NUT.cs,
// read as format documentation and checked against every fighter file of the 1.1.7 archive).
//
// NUD (big-endian "NDP3"; "NDWD" would be the little-endian 3DS form, not read):
//   0x00 magic, u32 file size, u16 version (0x0200), u16 mesh count, u16 type (2), u16 bone count
//   0x10 u32 polygon clump offset - 0x30, u32 polygon clump size, u32 vertex clump size, u32 vertex-add
//        clump size (the clumps follow one another; the name table after the last), f32 bounding
//        sphere[4]
//   0x30 meshes, 0x30 bytes each: f32 sphere[8], u32 name (name table offset), u16 0, u16 bone flag
//        (0 not skinned, 4 skinned per vertex, 8 bound to one bone), s16 single bind (-1 none),
//        u16 polygon count, u32 polygon descriptor offset
//   polygon descriptors, 0x30 bytes: u32 index offset (in the polygon clump), u32 vertex offset
//        (vertex clump), u32 vertex-add offset (vertex-add clump), u16 vertex count, u8 vertex type,
//        u8 uv type, u32 material offsets[4] (file offsets, 0 = none; pass 1..4), u16 index count,
//        u8 primitive (0x40 a triangle list, 0 a triangle strip with 0xFFFF restarts), u8 flags, 12 bytes
//   vertex type: low nibble the normal form (0 none, 1 f32 xyz+pad, 2 f32 normal + 8 f32, 3 f32 normal,
//        binormal, tangent, 6 half xyz+pad, 7 half normal, binormal, tangent; positions f32 xyz, with
//        a pad f32 for forms 0..3), high nibble the bone form (0 none, 1 u32 ids + f32 weights,
//        2 u16 ids + half weights, 4 u8 ids + u8 weights / 255). Without bones a vertex's colour and
//        UVs follow its position record in the vertex clump; with bones the vertex clump holds the
//        colour and UV records and the vertex-add clump the position records.
//   uv type: high nibble the UV set count (half-float pairs), low nibble the colour form (0 none,
//        2 u8 RGBA with 0x7F = 1.0, 4 half RGBA).
//   material (0x20 + 0x18 per texture, then properties): u32 flags, u32 0, u16 src blend, u16 texture
//        count, u16 dst blend, u8 alpha test, u8 alpha function, u16 alpha reference, u16 cull mode,
//        12 bytes; textures {u32 hash (the NUT texture id), 6 bytes, u16 map mode, u8 wrap s, wrap t,
//        min, mag, mip detail, u8, 4 bytes, u16}; properties {u32 size to the next (0 = last), u32
//        name (name table offset), u8[3], u8 value count, u32, f32 values[count]}.
//
// NUT (big-endian "NTWU", Wii U): u16 version, u16 texture count, 8 bytes; then contiguous headers:
//   +0 u32 total size, u32, u32 data size, u16 header size, u16, u8, u8 mip count, u8, u8 format (0 BC1,
//   1 BC2, 2 BC3, ...), u16 width, height, u32, u32, u32 image offset, u32 mip offset, u32 GX2 surface
//   offset (each from the header's start), ... then "eXt" and "GIDX" chunks, GIDX +8 the texture's
//   hash (what a NUD material names). The GX2Surface (bctex.h) says the real format and tiling.
// NUT "NTP3" (the PC / 3DS-tools container that mods ship, which the Wii U game reads as well; claim
//   sm4sh.fmt.ntp3): the same headers with no GX2 surface (offset 0): +0x30 the mip levels' sizes (u32 each
//   when there is more than one), the data linear (untiled), the format from the header's nut_format: 0 BC1,
//   1 BC2, 2 BC3, 8 RGB565, 14 RGBA8, 17 BGRA8 (as RGBA8 with red and blue swapped), 21 BC4, 22 BC5.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "bctex.h"
#include "sm_types.h"

typedef struct Sm4shNudVertex {
    f32 pos[3], nrm[3];
    f32 uv[2][2];
    u8 col[4];            // as stored (0x7F = 1.0)
    u16 bone[4];
    f32 weight[4];
} Sm4shNudVertex;

typedef struct Sm4shNudTex {
    u32 hash;
    u16 map_mode;
    u8 wrap_s, wrap_t, min_filter, mag_filter, mip_detail;
} Sm4shNudTex;

#define SM4SH_NUD_MAX_TEX 8
#define SM4SH_NUD_MAX_PROPS 24
typedef struct Sm4shNudProp { char name[32]; u32 n; f32 v[4]; } Sm4shNudProp;

typedef struct Sm4shNudMat {
    u32 flags;
    u16 src_factor, dst_factor;
    u8 alpha_test, alpha_func;
    u16 alpha_ref, cull;
    u32 ntex;
    Sm4shNudTex tex[SM4SH_NUD_MAX_TEX];
    u32 nprops;
    Sm4shNudProp prop[SM4SH_NUD_MAX_PROPS];
} Sm4shNudMat;

typedef struct Sm4shNudPoly {
    u32 nverts;
    Sm4shNudVertex *v;
    u32 ntri;
    u16 (*tri)[3];        // triangles (strips expanded, restarts and degenerates dropped)
    u8 vtype, uvtype;
    u16 prim;             // high byte 0x40 a triangle list, 0 a triangle strip; low byte flags (0x04)
    u32 nmat;
    Sm4shNudMat mat[4];
} Sm4shNudPoly;

typedef struct Sm4shNudMesh {
    char name[64];
    f32 sphere[8];
    u16 bone_flag;
    s16 single_bind;
    u32 npolys;
    Sm4shNudPoly *poly;
} Sm4shNudMesh;

typedef struct Sm4shNud {
    u16 nbones;
    f32 sphere[4];
    u32 nmeshes;
    Sm4shNudMesh *mesh;
    u32 unknown_vtype, unknown_prim;   // counts of polygons in forms this reader guessed at
} Sm4shNud;

bool sm4sh_nud_parse(const u8 *b, u32 n, Sm4shNud *out, char *err, size_t errlen);
void sm4sh_nud_free(Sm4shNud *nud);
// A material property by name (NULL if absent).
const Sm4shNudProp *sm4sh_nud_prop(const Sm4shNudMat *m, const char *name);

// A NUT texture's 32-bit texel byte order (NTP3's formats 14 and 17: claim sm4sh.fmt.ntp3-order), put right on decode.
enum { NUT_ORDER_RGBA, NUT_ORDER_ARGB };

typedef struct Sm4shNutTex {
    u32 hash;
    bool bgra;            // texels B, G, R, A (swapped on decode); no reader sets it now (NTP3's orders are `order`)
    u8 order;             // NUT_ORDER_*: NTP3's formats 14 and 17 are A, R, G, B
    u8 nut_format, mips;
    u16 width, height;
    Gx2Surface surf;
    const u8 *image;      // into the file bytes
    u32 image_size;
    const u8 *mip;        // the mip levels' data (NTWU: the surface's mip data, GX2's mip_ptr; NTP3: after level 0), NULL none
    u32 mip_size;
    u32 ntp3_sizes[16];   // NTP3: each level's bytes (linear, one after another)
} Sm4shNutTex;

typedef struct Sm4shNut {
    u32 ntex;
    Sm4shNutTex *tex;
} Sm4shNut;

// Entries point into b (kept alive by the caller).
bool sm4sh_nut_parse(const u8 *b, u32 n, Sm4shNut *out, char *err, size_t errlen);
void sm4sh_nut_free(Sm4shNut *nut);
// Texture i's level 0 as RGBA8 (caller frees), NULL if its format is unsupported.
u8 *sm4sh_nut_decode(const Sm4shNut *nut, u32 i);
// The same with up to max_levels of its mip chain (claim sm4sh.fmt.nut-mips): *levels decoded, RmTexture's layout.
u8 *sm4sh_nut_decode_chain(const Sm4shNut *nut, u32 i, u32 max_levels, u32 *levels);
s32 sm4sh_nut_find(const Sm4shNut *nut, u32 hash);

// IEEE half to f32 (render-side helper).
f32 sm4sh_half(u16 h);

// MTA (big-endian "MTA4"; claim sm4sh.fmt.mta, tier 3: read from the files, checked over every fighter's
// material_anime_*.pac): a material animation with visibility tracks.
//   0x00 magic, u32 4, u32 frame count, u32 start frame, u32 end frame, u32 frame rate (60), u32 material
//        entry count, u32 material table offset, u32 visibility entry count, u32 visibility table offset
//   visibility table: u32 offset per entry; entry {u32 name offset, u32 0, u32 data offset}; data {u32
//        frame count, u16 1, u16 key count, u32 key offset}; key {u16 frame, u8 shown (0/1), u8 0}: the
//        state holds from its frame to the next key's.
// Names are NUD mesh names ("Mario_Blink_VIS_O_OBJ").
//   material table (claim sm4sh.fmt.mta-material, tier 3: read from the files, the layout the same in every MTA version
//        of the 1.1.7 archive (1, 5, 7, 17, 21), checked over every fighter's material_anime_*.pac): u32 offset per
//        entry; entry {u32 name offset, u32 material hash (the NUD material's NU_materialHash, as its float's bits),
//        u32 property count, u32 property table offset, u8 has pattern, u8 pad[3], u32 pattern offset, u32 linked
//        material's name offset, u32 its hash}; property table: u32 offset per property; property {u32 name offset
//        (a NUD material property: "NU_colorSamplerUV" is the only one fighters animate), u32 1, u32 value count (4),
//        u32 frame count (1: constant, else the animation's), u16 1, u16 2 constant / 1 per frame, u32 data offset};
//        data: frame count x value count f32. The patterns (texture swaps: Pac-Man's eyes and mouths only) aren't read.
// The NU_colorSamplerUV tracks (scale u, v, offset u, v: the eyes' gaze, the iris moved over the eye) are kept.
//
// The stages' model.mta (claim sm4sh.stage.bg-mta-format, tier 3: read from the user's files over every Omega form): the header's
// frame count (+8) is not the length of anything (flag sets hold 58 beside 2900, a grass set 51847200); each track and
// pattern loops on its own length. A property track holds its frame count of values, one per frame, wrapping after
// its last frame (a scroll's last value is its first plus a whole texture); a visibility track's data word is its last
// frame (its loop is that + 1). A material entry with its has-pattern byte (+16) set holds, at the offset in +20, a word
// pointing to a record {u32 first texture's NUT hash, u32 key count, u32 key offset, u32 last frame}, keys {u32 NUT
// hash, u32 frame}: the texture (a flipbook) the material's map with the first hash shows from that frame to the next
// key's, looping at last frame + 1. Kinds kept: SM4SH_MTA_* (rotate-pivot UV tracks aren't); the effect models' NU_effTransUV (SM4SH_MTA_UV_EFF:
// the colour map's offset u, v) is played only by effect models (sm4sh_effect_model_import).
enum { SM4SH_MTA_UV_COLOR, SM4SH_MTA_UV_COLOR2, SM4SH_MTA_UV_NORMAL, SM4SH_MTA_GAIN_FINAL, SM4SH_MTA_GAIN_EFF, SM4SH_MTA_UV_EFF, SM4SH_MTA_KINDS };
typedef struct Sm4shMtaKey { u16 frame; u8 on; } Sm4shMtaKey;
typedef struct Sm4shMtaVis { char name[64]; u32 nkeys; Sm4shMtaKey *key; u32 last; } Sm4shMtaVis;
typedef struct Sm4shMtaUv { u32 hash; u32 nframes; f32 (*v)[4]; } Sm4shMtaUv;   // a material's NU_colorSamplerUV per frame
typedef struct Sm4shMtaTrack { u32 hash; u8 kind; u32 nframes; f32 (*v)[4]; } Sm4shMtaTrack;   // a material's property (SM4SH_MTA_*) per frame
typedef struct Sm4shMtaPatKey { u32 tex, frame; } Sm4shMtaPatKey;
typedef struct Sm4shMtaPat { u32 hash, tex0, nkeys, last; Sm4shMtaPatKey *key; } Sm4shMtaPat;   // a material's texture pattern
typedef struct Sm4shMta {
    u32 frames;
    u32 nvis;
    Sm4shMtaVis *vis;
    u32 nuv;
    Sm4shMtaUv *uv;   // the fighters' view of the colour UV tracks (the first of each material)
    u32 ntrack;
    Sm4shMtaTrack *track;
    u32 npat;
    Sm4shMtaPat *pat;
} Sm4shMta;
bool sm4sh_mta_parse(const u8 *b, u32 n, Sm4shMta *out);
void sm4sh_mta_free(Sm4shMta *m);

// NHB (little-endian " BHN", model.nhb; claim sm4sh.fmt.nhb, tier 3: read from the files and matched
// against Ultimate's model.nuhlpb of the same fighters, the same NU helper-bone system):
//   0x00 magic, u32 0x1c, u32 0, u16 1, u16 1 (version 1.1), u32 0, u32 entry count, u32 constraint
//        count, u32 node count, u32 entries' bytes; entries from 0x24
//   entry: u32 1 (0x101 after the first), u32 size (from the entry's start), u32 2, then blocks {u32 size
//        (from the block's start), u32 type, payload} up to a 0 word:
//        3 kind: u32 1 a rotate-aim constraint, 2 a rotate-interp (orient) one, 3 a parent frame; u32 0x10000
//        7 orient: u32 type (1, 2), u32 hash, u32 0, u32, f32 axes[3], f32 1; aim: u32 0, u32 1, u32, u32,
//          f32 [8] (not read: the aim axis is taken as x, as in every Ultimate aim constraint); parent: f32
//          quaternion[4]
//        4 references: 8 x {u16 index, u16 list} (0xFFFFFFFF unused), u32 count; list 1 the node table,
//          list 2 the constraints (orient: its parent frame, the source node, its parent frame again; aim:
//          the target, the bone aimed at, the up bone)
//        6 u32 count, u32 0
//        5 references (orient: the target node; parent: the constraints using it)
//   after the entries: u32 0x101, 0, 0x101, then a block of type 8: the node table, u32 VBN bone ids.
// Read: each constraint's source, target, type and axes (the parent frames, their quaternions and the up
// bones are not used: rmodel.h rm_constraints_apply).
typedef struct Sm4shNhbCon { u32 source_id, target_id, type; u8 aim; f32 axes[3]; } Sm4shNhbCon;   // VBN ids; aim: axes = the aim axis
typedef struct Sm4shNhb { u32 n, other; Sm4shNhbCon *c; } Sm4shNhb;   // other: entries of other kinds
bool sm4sh_nhb_parse(const u8 *b, u32 n, Sm4shNhb *out);
void sm4sh_nhb_free(Sm4shNhb *h);
