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
// The number of EF_EffectDesc entries (20 bytes: lifetime, joint, animjoint, matanim_joint, shapeanim_joint) in an effect bank's
// table, the archive's first root (effXDataTable: the particle and texture bank offsets, then the descs). The file holds no count:
// the game indexes the descs by gfx id alone (ref: melee src/melee/ef/eflib.c:efLib_Create), so the table ends at the first entry
// whose four pointer fields are not each null or a pointer the relocation table names, or at the particle / texture block or the
// data's end, at most 1000. `file` is the whole archive (as melee_dat_load takes it); 0 if it isn't one.
u32 melee_dat_eftable_count(const u8 *file, u32 size);
