// melee_dat.h — HSD archives (Melee .dat files) loaded into a DataArena.
#pragma once
#include "sm_data.h"

typedef struct MeleeDat {
    DataAddr data;       // start of the data block in the arena
    u32 data_size;
    u32 nroots;
    char **root_names;
    DataAddr *roots;     // address of each public root
} MeleeDat;

// Load an HSD archive (whole file bytes) into the arena: copy the data block, relocate every
// pointer listed in its relocation table to arena addresses, and index its public roots.
// ref: melee src/sysdolphin/baselib/archive.c HSD_ArchiveParse / Locate
bool melee_dat_load(DataArena *a, const u8 *file, u32 size, MeleeDat *out);
// Address of a public root by name, 0 if absent.
DataAddr melee_dat_root(const MeleeDat *d, const char *name);
