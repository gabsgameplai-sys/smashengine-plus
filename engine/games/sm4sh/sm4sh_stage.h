// sm4sh_stage.h — Smash 4 stage collision (.lvd) as a core Stage (ARCHITECTURE §2.7, §3).
//
// LVD (claim sm4sh.fmt.lvd; tier 3: Smash Forge Filetypes/LVD.cs; the same container Ultimate
// uses): big-endian; a 10-byte header ("\0\0\0\1\x0a\x01LVD1"), then sections, each a 0x01 byte
// and a u32 count followed by that many entries. Every entry starts with a 0xEB-byte base
// {12-byte tag, 0x01, name[0x38], 0x01, subname[0x40], 0x01, f32 start[3], u8 use_start, 0x01,
// u32, 0x01, f32[3], u32, 0x01, bone name[0x40]}. Sections in order: collisions, spawns,
// respawns, camera bounds, blast zones, (then enemy generators, damage shapes, items, general
// shapes/points, ... which the importer doesn't need).
//   collision: base, u8 flags[4] ([3] = drop-through: Battlefield's "_through" platforms), 0x01
//     u32 n + n x {0x01, f32 x, y} vertices (a polyline; closed when last == first), 0x01 u32 +
//     {0x01, f32 x, y} one normal per segment, 0x01 u32 + cliffs {base, 0x01, f32 x, y, f32 lr,
//     s32 segment}, 0x01 u32 + {0x01, 12-byte material} per segment: byte 3 physics material,
//     byte 10 bits: 0x40 ledge at the segment's left end, 0x80 at its right end, 0x10 no wall
//     jump (FD's ledges; Battlefield's undersides; claim sm4sh.stage.material-flags).
//   spawn / respawn: base, 0x01, f32 x, y.  camera / blast: base, 0x01, f32 left, right, top,
//     bottom.
// Each segment becomes a two-vertex core line in stored order; its kind comes from its normal
// (|ny| >= |nx|: floor if ny > 0 else ceiling; otherwise a wall facing the normal's x side).
// The game's own floor/wall rule is not known (claim sm4sh.stage.kind-from-normal).
// Spawn i is port i (START_00_P01 at x -60 is port 0's spawn in the probe). Stored y is the
// surface; the probe's standing y is 0.01 above it (as in Brawl; claim sm4sh.stage.standing-y).
#pragma once
#include "sm4sh_fs.h"
#include "sm_stage.h"

#define SM4SH_STAGE_MAX_COLS 32

typedef struct Sm4shStageInfo {
    char path[256];
    u32 ncollisions, nsegments, ncliffs, npass, nspawns, nrespawns;
    u32 bound_collisions;       // collisions attached to a model bone (moving parts)
    u32 unknown_material_bits;  // byte-10 bits other than 0x10/0x40/0x80 seen
    u32 cliff_mismatch;         // cliffs whose segment doesn't carry the matching ledge bit
    bool have_blast, have_camera;
    // Each collision object's own base (the first SM4SH_STAGE_MAX_COLS): its name, the model set (or locator) its subname
    // names, its start point and flags. A normal-form stage's moving parts are the collisions flagged dynamic (flags[1]) whose
    // subname is an animated dyr_ set; their vertices are local to the set's bone when use_start is set (claim
    // sm4sh.stage.lvd-start, research/sm4sh/stages.md "stage_normal").
    u32 ncols;
    struct {
        s32 object;
        char name[0x39], set[0x41], bone[0x41];
        Vec3 start;
        bool use_start, dynamic;
    } col[SM4SH_STAGE_MAX_COLS];
} Sm4shStageInfo;

// Parse an LVD image into st (malloc'd arrays; free with sm4sh_stage_free).
bool sm4sh_stage_parse(const u8 *d, u32 size, Stage *st, Sm4shStageInfo *info);
// Load stage/melee/<Folder>/param/<file>.lvd ("End_f" -> End_f_00.lvd, Final Destination).
bool sm4sh_stage_load(Sm4shFs *fs, const char *folder, Stage *st, Sm4shStageInfo *info);
void sm4sh_stage_free(Stage *st);

// --- normal-form stages (sm4sh_stage_dyn.c; research/sm4sh/stages.md "stage_normal") ------------------------------
// The engine's normal-form stage ids name the folder ("64Jungle"); "end/<Name>" is the Omega form. sm4sh_stage_load
// places a normal form's collisions at their start points (a use_start base's vertices are local to it) and turns off
// what the stage's code shows only while a hazard runs (Midgar's split-ring walls).
//
// Moving collision: a dynamic collision whose subname names a dyr_ set with an animation (animation/<set>/<set>.omo)
// follows that set's bone, one frame a tick, looping (the renderer plays the same clip at the stage clock). At load
// time the bone's world transform relative to its rest pose is evaluated at every frame and stored per frame as a
// StageObject transform in the match's data arena (big-endian words); sm4sh_stage_step picks the frame from the tick,
// so a rollback or resim needs nothing more. Returns false (and *word 0) when nothing moves.
struct DataArena;
struct World;
#define SM4SH_WORD_STAGE_DYN 0    // game_words[SM_GAME_SM4SH][]: the frames' DataAddr
bool sm4sh_stage_dyn_build(Sm4shFs *fs, const char *folder, const Sm4shStageInfo *info, Stage *st, struct DataArena *arena,
                           u32 *word, u32 *nmoving);
void sm4sh_stage_step(struct World *w);
