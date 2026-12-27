// ult_xmb.h — Smash Ultimate's XMB files: a small tree of named entries, each with string properties (name = value).
// The game uses them for data such as a stage's effect locators (stage/<folder>/normal/effect/effect_locator.xmb, read by
// ult_vfx.c). Layout (little endian): "XMB ", u32 entry count, u32 property count, u32 distinct property-name count, u32
// mapped-entry count, then six offsets (the sorted property-name offsets, the entries, the properties, the mapped entries,
// the name strings, the value strings). An entry is 16 bytes: u32 name offset, u16 property count, u16 child count, u16
// first property, u16 unknown, i16 parent, u16 unknown; a property is u32 name offset, u32 value offset. Every string is
// NUL-terminated inside its table.
#pragma once
#include "sm_types.h"

typedef struct UltXmbProp {
    const char *name, *value;
} UltXmbProp;

typedef struct UltXmbEntry {
    const char *name;
    s32 parent;            // -1: a root
    u32 first, count;      // into UltXmb.prop
} UltXmbEntry;

typedef struct UltXmb {
    u8 *data;              // the file (owned): the strings point into it
    u32 nentry, nprop;
    UltXmbEntry *entry;
    UltXmbProp *prop;
} UltXmb;

// Takes ownership of `data` (malloc'd) on success; false on a malformed file (data left to the caller).
bool ult_xmb_parse(u8 *data, u32 size, UltXmb *out);
void ult_xmb_free(UltXmb *x);
// The value of entry e's property `name`, NULL when absent.
const char *ult_xmb_get(const UltXmb *x, u32 e, const char *name);
