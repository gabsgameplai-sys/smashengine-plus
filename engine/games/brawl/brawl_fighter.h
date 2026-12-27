// brawl_fighter.h — a fighter's moveset file (Fit<Name>.pac) and the common Fighter.pac,
// indexed. Tier-3 layout (brawllib_rs src/sakurai/fighter_data/mod.rs, fighter_data_common.rs;
// BrawlCrate MoveDefNode); claims brawl.fmt.ftdata.*.
//
// Fit<Name>.pac child 0 (type 1) is the Sakurai archive; its "data" section starts with 31 words
// (gen/brawl_data.h BRAWL_FTDATA_*), most of them offsets:
//   subaction_flags  8-byte entries {u8 blend_in_frames, u8 anim_flags, u16 pad, u32 anim_name}
//                    anim_flags: 0x01 NoOutTransition, 0x02 Loop, 0x04 MovesCharacter (root motion
//                    from TransN), 0x08 FixedTranslation, 0x10 FixedRotation, 0x20 FixedScale,
//                    0x40 TransitionOutFromStart
//   subaction_main/gfx/sfx/other   one script pointer per subaction, per thread
//   entry_actions/exit_actions     one script pointer per character-specific action (0x112 on)
//   attributes, sse_attributes     BRAWL_ATTR_SIZE bytes each (normal / Subspace Emissary)
//   misc                           hurtboxes, ECB bones, ledge boxes, ... (not decoded yet)
// Table sizes are not stored; like brawllib_rs and BrawlCrate we take each table to run up to
// the next header offset in address order.
//
// Fighter.pac child 0's "dataCommon" section (BRAWL_FTCOMMON_*) holds the common parameters
// ("IC-Basic" constants) and the common actions' entry/exit scripts (actions 0x000-0x111).
#pragma once
#include "brawl_arc.h"
#include "brawl_disc.h"
#include "brawl_moveset.h"

#define BRAWL_FTDATA_WORDS 31

typedef struct BrawlFighterData {
    BrawlArc arc;
    BrawlMoveset ms;
    DataAddr data;                     // "data" section
    DataAddr hdr[BRAWL_FTDATA_WORDS];  // header words as addresses (0 where the word is not an offset)
    u32 hdr_raw[BRAWL_FTDATA_WORDS];   // header words as stored (relocated)
    u32 hdr_size[BRAWL_FTDATA_WORDS];  // bytes up to the next header offset (0 if unknown)
    u32 nsubactions;
    u32 nactions;                      // character-specific actions (entry/exit tables)
    // The Ice Climbers' Nana: the data header's words 31..34 are her own subaction main / gfx / sfx / other tables (Popo's are words 12..15), pointing to a second copy of
    // the scripts with her blows (claim brawl.nana.scripts); use_sub makes brawl_subaction_script read them
    DataAddr sub_tab[4];
    bool use_sub;
} BrawlFighterData;

// Load Fit<Name>.pac bytes. false if it isn't a fighter moveset.
bool brawl_fighter_load(DataArena *a, const u8 *pac, u32 size, BrawlFighterData *out);
void brawl_fighter_free(BrawlFighterData *f);

DataAddr brawl_fighter_attrs(const BrawlFighterData *f);
DataAddr brawl_fighter_sse_attrs(const BrawlFighterData *f);
// Subaction i: flags entry (8 bytes) and its four script pointers (0 if none).
DataAddr brawl_subaction_flags(const DataArena *a, const BrawlFighterData *f, u32 i);
const char *brawl_subaction_anim(const DataArena *a, const BrawlFighterData *f, u32 i);  // "" if none
DataAddr brawl_subaction_script(const DataArena *a, const BrawlFighterData *f, u32 i, int thread); // 0 main 1 gfx 2 sfx 3 other
DataAddr brawl_action_script(const DataArena *a, const BrawlFighterData *f, u32 i, bool exit);

typedef struct BrawlCommonData {
    BrawlArc arc;
    BrawlMoveset ms;
    DataAddr common;                   // "dataCommon" section
    u32 nhdr;                          // header words present (23 in vanilla)
    DataAddr hdr[26];
    u32 hdr_size[26];
    u32 nactions;                      // common actions with entry/exit scripts
} BrawlCommonData;

bool brawl_common_load(DataArena *a, const u8 *pac, u32 size, BrawlCommonData *out);
void brawl_common_free(BrawlCommonData *c);
DataAddr brawl_common_action_script(const DataArena *a, const BrawlCommonData *c, u32 i, bool exit);

// The misc section's hurtboxes (misc + 0x0C: {offset, count} of 0x20-byte entries: f32 offset[3],
// f32 stretch[3], f32 radius, u16 flags = bone << 7 | region << 5 | zone << 3 | enabled; brawllib_rs
// src/sakurai/fighter_data/misc_section.rs, claim brawl.fmt.misc-hurtboxes). Returns the count
// (up to max); each entry is the arena address of its 0x20 bytes.
u32 brawl_fighter_hurtboxes(const DataArena *a, const BrawlFighterData *f, DataAddr *out, u32 max);
