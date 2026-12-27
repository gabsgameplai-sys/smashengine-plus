// sm4sh_motion.h — a fighter's motions: PACK archives of .omo animations, motion.mtable, and the
// per-motion table in fighter_param_vl_<name>.bin.
//
// PACK (claim sm4sh.fmt.pack; tier 3: Sm4sh-Tools PACKManager/PACKManager.cs): Wii U files start
// "KCAP" (big-endian; "PACK" = little-endian 3DS). u32 count at 0x08, then from 0x10 three u32
// arrays of `count`: name offsets, data offsets, sizes. Names are "Fit<Fighter>Body<Part>
// <G><nn><Anim>.omo", e.g. FitMarioBodyMainA02Run.omo: <G><nn> is a group code (A00 wait, A02
// run, ...) that is not part of the name the game hashes.
//
// motion.mtable (claim sm4sh.fmt.mtable): big-endian u32 per motion kind (the probe's
// motion module +0x38), 0 = unused kind. Each is CRC-32 of the motion's name, lowercased
// ("wait1" for kind 0). Most motion names equal their animation's name; some don't
// (sm4sh.motion.anim-alias): JumpFront/JumpFrontMini play JumpF, JumpBack(Mini) JumpB,
// JumpAerialFront/Back JumpAerialF/B, SquatWait1 SquatWait, AttackS3/S4 AttackS3S/S4S. The game's
// own motion -> animation table was not found (it is not in the data files); the aliases below
// are inferred from names and checked on end frames where the probe logs them.
//
// fighter_param_vl_<name>.bin group 0 (claim sm4sh.fmt.vl-motion): one 6-byte entry per motion
// kind (584 on v16, the same count as mtable), u8 fields [0] flag, [1] blend frames?, [2] cancel
// frame, [3] intangibility start, [4] intangibility end, [5] 0. Field meanings are from their
// values (Mario EscapeN: 27, 3, 19 = spot dodge FAF 28, intangible 3-18) and Ultimate's
// motion_list `extra {xlu_start, xlu_end, cancel_frame}`: unverified.
#pragma once
#include "sm_types.h"

typedef struct Sm4shPackEntry { const char *name; const u8 *data; u32 size; } Sm4shPackEntry;

typedef struct Sm4shPack {
    u32 n;
    Sm4shPackEntry *e;
} Sm4shPack;

// Entries point into d (kept alive by the caller).
bool sm4sh_pack_parse(const u8 *d, u32 size, Sm4shPack *out);
void sm4sh_pack_free(Sm4shPack *p);
// The animation name inside a PACK entry name ("Run" for FitMarioBodyMainA02Run.omo), written to
// out; false if it doesn't have the <G><nn><Name>.omo shape.
bool sm4sh_anim_name(const char *entry, char *out, size_t outlen);

u32 sm4sh_crc32_lower(const char *s);
// The entry of a PACK that holds animation `anim` (by sm4sh_anim_name, case-insensitive), NULL if none.
const Sm4shPackEntry *sm4sh_pack_find_anim(const Sm4shPack *pk, const char *anim);

typedef struct Sm4shMotion {
    u32 hash;            // mtable entry (0 = unused)
    char name[48];       // "" if no candidate hashed to it
    char anim[48];       // animation it plays ("" if none found)
    const Sm4shPackEntry *omo;   // in main.pac, NULL if none
    u8 vl[6];            // fighter_param_vl group 0 entry (zeros if absent)
    bool have_vl;
    u8 pack;             // 0: omo is in main.pac; n: in the fighter's n-th copy pack (Kirby's motion/<fighter>body: Sm4shFighter.copy)
} Sm4shMotion;

typedef struct Sm4shMotionSet {
    u32 n;
    Sm4shMotion *m;
    u32 named, with_anim;
} Sm4shMotionSet;

// Build the motion list from mtable bytes, the fighter's body main.pac (parsed) and optionally
// the vl param file (parsed by the caller: group 0, 6 u8 per motion; pass NULL/0 if absent).
void sm4sh_motions_build(Sm4shMotionSet *ms, const u8 *mtable, u32 mtable_size, const Sm4shPack *main_pac,
                         const u8 *vl_rows, u32 vl_nrows);
// Motions still without an animation take one of their name from another pack (the entrance's
// motion/bodyentry/main.pac: EntryR, EntryL). The pack must outlive the set. Returns how many were filled.
u32 sm4sh_motions_fill(Sm4shMotionSet *ms, const Sm4shPack *pac);
// Motions still unnamed whose hash is that of prefix + a name from pac's animations (Kirby's copies: kind 799 is
// "FoxSpecialNStart", animated by FitKirbyFoxBodyMainD00SpecialNStart.omo in motion/foxbody/main.pac; claim sm4sh.kirby.copy-motions)
// are named prefix + name and animated from pac; their pack is set to `pack`. The pack must outlive the set. Returns how many.
u32 sm4sh_motions_fill_copy(Sm4shMotionSet *ms, const Sm4shPack *pac, const char *prefix, u8 pack);
void sm4sh_motions_free(Sm4shMotionSet *ms);
// Kind of a motion by name (case-insensitive), -1 if none.
s32 sm4sh_motion_find(const Sm4shMotionSet *ms, const char *name);
