// brawl_brres.h — NW4R resource files (BRRES "bres"): folders of named resources, and the
// MDL0 skeleton. Layouts from the NW4R g3d decomp in doldecomp/ogws (Wii Sports; include/nw4r/
// g3d/res/g3d_resfile.h, g3d_resdict.h, g3d_resmdl.h, g3d_resnode.h), cross-checked with
// brawllib_rs src/bres.rs, resources.rs, mdl0/. Brawl's NW4R is a later revision than Wii Sports'
// (MDL0 v9/v11, CHR0 v4 vs v8/v3); the parts used here have the same layout (claim brawl.fmt.brres).
//
//   bres: "bres", u16 BOM 0xFEFF, u16 pad, u32 size, u16 root offset, u16 section count.
//   root: "root", u32 size, then a ResDic whose entries are folders ("3DModels(NW4R)",
//         "AnmChr(NW4R)", ...); each folder is a ResDic of files.
//   ResDic: u32 size, u32 count, then count+1 entries of {u16 ref, u16 flag, u16 left, u16 right,
//         s32 name, s32 data}; entry 0 is the search tree's root. Name and data offsets are relative
//         to the dictionary itself; names point at NUL-terminated strings.
//   MDL0: node dictionary offset at 0x14; each node (bone) record: u32 size, s32 to_mdl, s32 name,
//         u32 id (the bone index scripts, hitboxes and attributes use), u32 mtx id, u32 flags,
//         u32 billboard, u32 bb ref, f32 scale[3] @0x20, rot[3] @0x2C (degrees), trans[3] @0x38,
//         box @0x44, s32 parent @0x5C, child @0x60, next @0x64, prev @0x68 (relative to the node).
#pragma once
#include "sm_anim.h"
#include "sm_types.h"

typedef struct BrawlBres {
    const u8 *p;
    u32 size;
} BrawlBres;

bool brawl_bres_open(BrawlBres *b, const u8 *p, u32 size);
// Files in a folder ("AnmChr(NW4R)"): count, and the i-th file's name and bytes (NULL if bad).
int brawl_bres_count(const BrawlBres *b, const char *folder);
const u8 *brawl_bres_file(const BrawlBres *b, const char *folder, int i, const char **name, u32 *size);
const u8 *brawl_bres_find(const BrawlBres *b, const char *folder, const char *name, u32 *size);

typedef struct BrawlBone {
    char name[48];
    s32 parent;            // bone index, -1 for a root
    u32 flags;             // ResNodeData flags
    Vec3 scale, rot_deg, trans;
} BrawlBone;

typedef struct BrawlSkeleton {
    char model[64];
    u32 mdl_version;
    u32 nbones;
    BrawlBone *bone;       // indexed by node id
    s32 trans_n;           // index of "TransN", -1 if none
    s32 top_n;             // index of "TopN", -1 if none
} BrawlSkeleton;

// The first MDL0 in the "3DModels(NW4R)" folder (or the one named `model` if not NULL).
bool brawl_skeleton_load(const BrawlBres *b, const char *model, BrawlSkeleton *out);
void brawl_skeleton_free(BrawlSkeleton *s);
s32 brawl_skeleton_find(const BrawlSkeleton *s, const char *bone);
// The core Skeleton (rest pose rotations in radians, as clips carry them). Owns heap arrays.
Skeleton brawl_skeleton_core(const BrawlSkeleton *s);
