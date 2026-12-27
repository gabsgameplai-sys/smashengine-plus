// brawl_moveset.h — "Sakurai archives" (moveset files: the first child of Fit<Name>.pac and
// Fighter.pac) loaded into a DataArena. Tier-3 format (brawllib_rs src/sakurai/mod.rs;
// BrawlCrate BrawlLib/SSBB/Types/SakuraiArchive.cs); claim brawl.fmt.sakurai.
//
//   0x00 u32 size, u32 lookup_offset, u32 lookup_count, u32 section_count, u32 external_count,
//        12 bytes pad. Everything after 0x20 is "data"; offsets below are relative to it.
//   data[0 .. lookup_offset)            the archive's data (sections, scripts, tables)
//   lookup_count x u32                  offsets of words in the data that hold data offsets
//                                       (pointers) -- the relocation table
//   section_count x {u32 offset, u32 name}   named roots ("data", "dataCommon", gameAnimCmd_...)
//   external_count x {u32 first, u32 name}   calls to scripts in another archive (Fighter.pac):
//                                       `first` is the offset of the argument word of the first
//                                       Subroutine/Goto that calls it; that word holds the offset
//                                       of the next such word (a linked list; <= 0 or >= size ends)
//   string table                        names, offsets relative to its start
//
// Loading copies the data block into the arena and relocates every lookup word to an arena
// address. A listed word holding 0 is a pointer to data[0], not NULL: Fit<Name>.pac's attribute
// block sits at offset 0. Words not in the lookup table are never relocated, so a stored 0 there
// stays NULL. External-call argument words are left as they are and indexed instead.
#pragma once
#include "sm_data.h"

typedef struct BrawlMoveset {
    DataAddr data;          // arena address of data[0]
    u32 data_size;          // lookup_offset: bytes of data proper
    u32 nlookup, nlookup_zero, nlookup_bad;   // relocations; those to offset 0; out-of-range targets
    u32 nsections;
    char **sec_name;
    DataAddr *sec_addr;
    u32 nexternal;
    char **ext_name;
    u32 nextref;            // external-call argument words
    DataAddr *extref_at;    // arena address of each argument word
    u32 *extref_ext;        // external index it refers to
} BrawlMoveset;

bool brawl_moveset_load(DataArena *a, const u8 *bytes, u32 size, BrawlMoveset *out);
void brawl_moveset_free(BrawlMoveset *m);
DataAddr brawl_moveset_section(const BrawlMoveset *m, const char *name);
// If the word at `at` is the argument of an external call, the callee's name; else NULL.
const char *brawl_moveset_external_at(const BrawlMoveset *m, DataAddr at);
// Whether an address lies inside this archive's data.
static inline bool brawl_moveset_contains(const BrawlMoveset *m, DataAddr v, u32 bytes)
{
    return v >= m->data && v - m->data <= m->data_size && bytes <= m->data_size - (v - m->data);
}
