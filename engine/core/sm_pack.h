// sm_pack.h — param packs: a named set of tuned parameter values (research/ui/modes_and_transitions.md "Param packs").
//
// A pack is data, never code: entries of (key, owner, value) in the same terms as a lab-mode commit (sm_param.h), so a
// pack entry is judged by exactly the checks a commit is. The host picks a pack for a match; it is static for the match
// (not part of the World or its snapshots), and every peer agrees on its hash before the match starts. Match edits made in
// play are a separate, small table (World.params) that sits over the pack.
//
// File format (TOML, a small subset; headless, no game data):
//
//   version = 1
//   name = "Project M style"          # shown in the pack list
//   description = "..."               # optional
//   game = "brawl"                    # optional: the game it is for (the list's filter; it does not restrict)
//
//   [values]
//   "xg.hit.kb_mul@0302" = 1.5        # an engine parameter by its registry name; "@" and the owner: hex pair, or "common"
//   "hit.hitlag.mul" = 0.8            # no owner: every owner
//   "melee.attr.walk_max_vel@fox" = 2.1   # a game's own parameter and its owner as the game names it
//
//   [controls]                        # optional: the controller options the pack takes over (sm_inopts.h)
//   buffer = true                     # each player plays their "in a pack" value for it (Brawl's BUFFER IN A PACK row)
//
// [controls] names options by their sm_inopts.h names, each true (taken over) or false. Only an option with an "in a pack"
// value can be taken over (sm_inopt_pack_option: the buffer today); any other name, known or not, is skipped and counted
// like an unknown [values] entry, so a pack written for a later build still loads. The section is part of the pack's hash.
//
// An entry whose name no registered space knows is skipped and counted (a pack made for another build or a fork); a value
// outside the parameter's range is clamped and counted; NaN, infinity, a repeated entry and a malformed line fail the load.
#pragma once
#include <stddef.h>

#include "sm_param.h"

enum {
    SM_PACK_MAX_ENTRIES = 16384,
    SM_PACK_MAX_FILE = 1 << 20,   // bytes of text
    SM_PACK_VERSION = 1,
};

typedef struct SmPack {
    char name[64];
    char game[16];
    char description[160];
    u32 n;                // entries, sorted by (sym, owner), no repeats
    ParamCommit *e;       // heap, n entries
    u32 controls;         // [controls]: SM_INOPT_BIT per option the pack takes over (sm_inopts_take_pack); 0 none
    u32 skipped, clamped; // from the last parse: unknown names, values pulled into range
} SmPack;

void sm_pack_free(SmPack *p);
// A deep copy of `src` (a NULL src gives an empty pack) into *dst, which is overwritten. False when out of memory.
bool sm_pack_copy(SmPack *dst, const SmPack *src);   // safe on a zeroed or already-freed pack

// Parse `text` into *p (which is overwritten). 0 on success; -1 with a one-line message in err (a line number when it
// has one). On failure *p is empty.
int sm_pack_parse(SmPack *p, const char *text, size_t len, char *err, size_t errlen);

// The pack as text (parses back to the same pack). Returns the length; when that is >= cap the text was cut and the
// caller can retry with a buffer of length + 1.
size_t sm_pack_write(const SmPack *p, char *buf, size_t cap);

// The hash every peer compares: over the entries (their order is canonical) and the controls a pack takes over, not the name
// or description. A pack without [controls] hashes as it did before the section existed.
u64 sm_pack_hash(const SmPack *p);

// The pack's value for (sym, owner), the exact owner's before the all-owners one. False when it has none.
bool sm_pack_find(const SmPack *p, u32 sym, u32 owner, f32 *out);

// Add or replace one entry, judged as a commit is. SM_PC_FULL past SM_PACK_MAX_ENTRIES.
SmParamCommitResult sm_pack_set(SmPack *p, u32 sym, u32 owner, f32 value);
// Remove one entry; true when it was there.
bool sm_pack_unset(SmPack *p, u32 sym, u32 owner);

// Fold a match's edits into a pack (the working copy's "pending changes" at match end): every entry of `edits` is set in
// the pack. Returns how many were applied.
u32 sm_pack_fold(SmPack *p, const ParamState *edits);

// The pack the tick in progress reads (sm_param_f, and a game's own accessors): world_step binds the Sim's pack for the length
// of the tick and clears it at the end. NULL or an empty pack is no pack.
void sm_pack_bind(const SmPack *p);
