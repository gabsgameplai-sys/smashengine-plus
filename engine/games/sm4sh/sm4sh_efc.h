// sm4sh_efc.h — Smash 4's effect tables (.efc, "EFCF"): what an effect id of a bank is.
//
// Every effect bank folder (effect/common, fighter/<name>/effect/<name>, a stage's effect folder) has a .efc beside its
// .ptcl. A script names an effect by a 32-bit id: the low 16 bits index the table, the high 16 name the bank (0x0100
// the common one; a fighter's scripts otherwise name its own, e.g. 0x0303 Mario's). An entry is the effect's emitter set
// in the .ptcl and / or its model folder under <bank folder>/model/.
//
// Layout (tier 4, read from the files: claim sm4sh.fx.efc): big-endian "EFCF", u32 version (7), u16 entry count, u16
// model name count, u16 extra record count, u16; then 16-byte entries {u32 flags, u32 emitter set (1-based index into
// the .ptcl's sets, 0 none), u32 model (1-based index into the names, 0 none), u16 first extra record (1-based), u16
// extra records}; then the 4-byte extra records {u16, u16 emitter set (1-based)}; then the model names, NUL-terminated, in
// order. Four entries of the common bank have extra records: the whirlwinds (0x0D, 0x0E: twice (1, PtcCommonWhirlwind)),
// the smart bomb (0x64) and a fairy bottle (0xB7). An entry with no set of its own plays its first extra record's set
// (claim sm4sh.fx.efc-extra: the whirlwinds' slots live 29 .. 31 ticks, the set's emission 0 .. 12 + its life 18, where
// the model alone runs 20 frames); the first u16 (1 in all four) is not read, nor the second record.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

typedef struct Sm4shEfc {
    const u8 *d;
    u32 n, count, nmodels;
    u32 bank;                // unused by the file (the game numbers banks as it loads them): 0
    u32 names;               // offset of the first model name
} Sm4shEfc;

typedef struct Sm4shEfcEntry {
    u32 flags;
    s32 set;                 // index into the .ptcl's emitter sets, -1 none
    const char *model;       // the model's folder name, NULL none
    u32 extra;               // the first extra record (1-based) << 16 | their count
} Sm4shEfcEntry;

// `d` stays the caller's and must outlive the table.
bool sm4sh_efc_parse(const u8 *d, u32 n, Sm4shEfc *out);
Sm4shEfcEntry sm4sh_efc_entry(const Sm4shEfc *e, u32 index);   // (set -1, model NULL past the end)
