// ultprep.h — Ultimate's first-run preparation, run by the game library on import (library.h), so no
// player runs a manual step (what tools/ultimate_acmd_extract.py did by hand). Nothing here touches the
// network:
//   1. the community label lists (names only, never game data) in <cache>/ultimate/labels
//      ($ULT_LABELS_DIR), copied from the app's data/ folder; nothing is downloaded (no network access at all):
//        ParamLabels.csv        data/ParamLabels.csv (ultimate-research/param-labels, MIT: data/ParamLabels.LICENSE)
//        lua_const.rs           data/ultimate_labels/lua_const.rs (ultimate-research/skyline-smash, MIT:
//                               data/ultimate_labels/README.md): the lua constants' names and values
//        Hashes                 data/ultimate_labels/Hashes (ultimate-research/archive-hashes: archive path names). Not
//                               bundled yet (that repository states no license: data/ultimate_labels/README.md); a copy
//                               already in the labels directory is used, else the import stops with an error naming it
//      A missing bundled list is an error that names it. A cached copy whose size differs from the bundled one is
//      replaced (an app update's newer list).
//      const_value_table.csv (lua2cpp's constant table, names by index) is made, not shipped: `ultx consts` reads the
//      table's keys from the game's own lua2cpp_common.nro and names each by the lua_const.rs name whose hash it is
//      (claim ult.acmd.const-key-hash); .const_value_table.source stamps it like the move scripts below.
//   2. the move scripts (ACMD) of every fighter from the game's own lua2cpp_*.nro modules in data.arc:
//      `ultx acmd <data.arc> <labels> <cache>/ultimate/acmd` ($ULT_ACMD_DIR), the Rust port of the Python
//      extractor (byte-identical output), a few seconds for all 98 modules. A stamp file (.source: the
//      archive's fingerprint and the extractor's version) says for which data.arc it was made; a directory
//      from the Python extractor without a stamp is adopted when it is complete.
// Tool-side (importer threads), never sim code.
#pragma once
#include "sm_types.h"

// Bump when `ultx acmd`'s output changes: every stamp older than it is re-extracted.
#define ULTPREP_ACMD_VERSION 2   // 2: const_value_table.csv made by `ultx consts` (106 of 13.0.2's 19469 unnamed: c#<index>)

typedef void (*UltPrepProgress)(void *user, f32 progress, const char *step);

// Whether data.arc still needs preparation (labels missing, or no ACMD made for it). Quick: stats only
// (and the archive's fingerprint, remembered by the import cache).
bool ultprep_needed(const char *arc);
// Prepare. Returns 0, or -1 with err (e.g. a label list missing from the app's data/ folder). Progress through fn.
int ultprep_run(const char *arc, UltPrepProgress fn, void *user, char *err, size_t errlen);
// The directories used (the import cache's, or the $ULT_* overrides).
const char *ultprep_labels_dir(void);
const char *ultprep_acmd_dir(void);
