// ult_hash.h — hash40 and its labels (Smash Ultimate names everything by hash40).
//
// hash40(s) = (strlen(s) << 32) | CRC-32(s) (claim ult.hash40; tier 3: skyline-smash
// src/lib.rs hash40, smash-arc hash40.rs; checked by every param label and archive path the
// importer resolves). Case matters: the game hashes lowercase names.
//
// Labels are community lists, never game data: ultimate-research/param-labels ParamLabels.csv
// ("0x<hash>,<label>" per line) for param keys and values, and ultimate-research/archive-hashes
// "Hashes" (one string per line: file names, extensions, directories) for archive names. A label
// is only a name for a hash we already have; the importer re-hashes any label it relies on, so
// a wrong label can't give a wrong value, only a missing name. Ultimate's preparation
// (engine/frontend/ultprep.c) copies them into cache/ultimate/labels/ from data/ (data/ultimate_labels/README.md).
#pragma once
#include "sm_types.h"

u32 ult_crc32(const void *p, size_t n);
u64 ult_hash40(const char *s);
u64 ult_hash40_n(const char *s, size_t n);
// hash40(name + suffix) from hash40(name) alone (CRC-32 continued over the suffix): the climbers' "<script>_nana" names
u64 ult_hash40_append(u64 h, const char *suffix);
static inline u32 ult_hash40_len(u64 h) { return (u32)(h >> 32) & 0xFF; }

typedef struct UltLabels UltLabels;

UltLabels *ult_labels_new(void);
void ult_labels_free(UltLabels *l);
// Add one label (hashed here). Returns its hash.
u64 ult_labels_add(UltLabels *l, const char *s);
// Add a name under an arbitrary key (not hashed here; used for other name tables).
void ult_labels_put(UltLabels *l, u64 key, const char *s);
// ParamLabels.csv ("0x<hash40>,<label>"; the label is re-hashed and kept only if it matches).
// Returns how many labels were added, -1 if the file can't be read.
int ult_labels_load_csv(UltLabels *l, const char *path);
// One string per line (archive-hashes "Hashes"). Returns the count, -1 if unreadable.
int ult_labels_load_lines(UltLabels *l, const char *path);
// Load both from dir (<dir>/ParamLabels.csv, <dir>/Hashes); returns the total loaded.
int ult_labels_load_dir(UltLabels *l, const char *dir);
// The same from a NUL-terminated buffer, which they take over (and free).
int ult_labels_parse_csv(UltLabels *l, char *text);
int ult_labels_parse_lines(UltLabels *l, char *text);
// The label of h, or NULL.
const char *ult_label(const UltLabels *l, u64 h);
// The label of h, or "0x%010llx" in buf.
const char *ult_label_or_hex(const UltLabels *l, u64 h, char *buf, size_t n);
// Seal the table: the lists (and the fixed names) are in, and what is added after (the names the fighters' motion lists let
// us guess, ult_fighter_guess_labels) is kept apart. ult_label still finds both; ult_label_base only the sealed ones, so its
// answer doesn't depend on which fighters this process happened to load before (the match assets' clip names, which the
// assets hash covers: a name learned from another fighter made the same match hash differently from run to run).
void ult_labels_seal(UltLabels *l);
const char *ult_label_base(const UltLabels *l, u64 h);
u32 ult_labels_count(const UltLabels *l);
