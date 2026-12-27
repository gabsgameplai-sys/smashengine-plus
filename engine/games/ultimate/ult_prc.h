// ult_prc.h — Ultimate param files (.prc, .stprm, .stdat) as a tree of typed values.
//
// Format (claim ult.fmt.prc; tier 3: ultimate-research/prc-rs src/disasm.rs; every file the
// importer reads parses to the end with it): little-endian. "paracobn", u32 hash-table size,
// u32 ref-table size, the hash table (u64 hash40 each), the ref table, then the root param.
// A param is a type byte then:
//   1 bool u8 · 2 i8 · 3 u8 · 4 i16 · 5 u16 · 6 i32 · 7 u32 · 8 f32 · 9 hash40 (u32 index into
//   the hash table) · 10 string (u32 offset into the ref table, NUL-terminated)
//   11 list: u32 count, then count u32 offsets relative to the list's type byte
//   12 struct: u32 count, u32 ref-table offset of count (u32 hash index, u32 offset relative to
//      the struct's type byte) pairs; members are in hash-index order (prc-rs sorts them so;
//      the hash table's order is the file's own).
// The root is a struct. Keys and hash values are hash40s (ult_hash.h); names are community
// labels.
#pragma once
#include <stdio.h>

#include "ult_hash.h"

typedef enum UltParamType {
    ULT_P_NONE, ULT_P_BOOL, ULT_P_I8, ULT_P_U8, ULT_P_I16, ULT_P_U16, ULT_P_I32, ULT_P_U32, ULT_P_F32,
    ULT_P_HASH, ULT_P_STR, ULT_P_LIST, ULT_P_STRUCT,
} UltParamType;

typedef struct UltParam {
    u8 type;             // UltParamType
    s64 i;               // bool and integer types
    f32 f;               // ULT_P_F32
    u64 h;               // ULT_P_HASH
    const char *s;       // ULT_P_STR (points into the file bytes, which the UltPrc keeps)
    u32 n;               // list / struct member count
    struct UltParam *kid;
    u64 *key;            // struct member keys (hash40), parallel to kid
} UltParam;

typedef struct UltPrc {
    u8 *bytes;           // owned copy of the file
    u32 size;
    UltParam root;       // a struct
    u32 nparams;
} UltPrc;

bool ult_prc_parse(const u8 *d, u32 size, UltPrc *out, char *err, size_t errlen);
void ult_prc_free(UltPrc *p);

// Member of a struct by key (NULL if absent or not a struct).
const UltParam *ult_prc_get(const UltParam *st, u64 key);
const UltParam *ult_prc_getn(const UltParam *st, const char *name);   // key = hash40(name)
// Element of a list (NULL if out of range).
const UltParam *ult_prc_at(const UltParam *list, u32 i);
// Numeric value of a param as f32 / s64 (0 for non-numeric).
f32 ult_prc_num(const UltParam *p);
s64 ult_prc_int(const UltParam *p);
const char *ult_prc_type_name(u8 t);

// JSON: structs are objects keyed by label (or "0x<hash>"), lists arrays, hashes label strings
// (or "0x<hash>"), floats always with a '.' or exponent so they read back as floats.
void ult_prc_write_json(FILE *o, const UltParam *p, const UltLabels *labels, int indent);
// Human-readable dump (type, label, value), one line per leaf.
void ult_prc_dump(FILE *o, const UltParam *p, const UltLabels *labels, int depth, const char *name);
