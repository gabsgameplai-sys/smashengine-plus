// sm4sh_param.h — Smash 4 PARAM files (fighter_param.bin, fighter_param_common.bin, per-fighter
// fighter_param_vl_<name>.bin, ...), claim sm4sh.fmt.param.
//
// Format (tier 3: Sammi-Husky SALT SALT/Params/ParamFile.cs, ParamType.cs; every param file the
// importer reads parses to its end): big-endian. An 8-byte header (0xFFFF0000, 0), then a stream
// of typed values, each a type byte followed by its payload:
//   1 s8, 2 u8, 3 s16, 4 u16, 5 s32, 6 u32, 7 f32, 8 string (s32 length + bytes),
//   0x20 group (s32 entry count): the values up to the next group are `count` equal-length
//   entries (a table: fighter_param.bin is one group of one entry per fighter kind).
// Values before the first group form an ungrouped list (fighter_param_common.bin is one list).
// Positions are the only names the game has; labels come from the community (gen/).
#pragma once
#include "sm_types.h"

enum { SM4SH_P_S8 = 1, SM4SH_P_U8, SM4SH_P_S16, SM4SH_P_U16, SM4SH_P_S32, SM4SH_P_U32, SM4SH_P_F32, SM4SH_P_STR, SM4SH_P_GROUP = 0x20 };

typedef struct Sm4shParamValue {
    u8 type;             // SM4SH_P_*
    s64 i;               // integer types
    f32 f;               // SM4SH_P_F32
    const char *s;       // SM4SH_P_STR (points into Sm4shParams.strings)
} Sm4shParamValue;

typedef struct Sm4shParamGroup {
    s32 count;           // entries; 0 for the ungrouped list before the first group
    u32 per_entry;       // values per entry (nvalues / count), nvalues for a list
    u32 nvalues;
    Sm4shParamValue *v;  // entry e, field k = v[e * per_entry + k]
} Sm4shParamGroup;

typedef struct Sm4shParams {
    u32 ngroups;
    Sm4shParamGroup *g;
    char *strings;
    bool uneven;         // a group's value count isn't a multiple of its count
} Sm4shParams;

bool sm4sh_params_parse(const u8 *d, u32 n, Sm4shParams *out);
void sm4sh_params_free(Sm4shParams *p);
// Value as a double (for printing and JSON).
double sm4sh_param_num(const Sm4shParamValue *v);
const Sm4shParamValue *sm4sh_param_at(const Sm4shParams *p, u32 group, u32 entry, u32 field);
const char *sm4sh_param_type_name(u8 type);
