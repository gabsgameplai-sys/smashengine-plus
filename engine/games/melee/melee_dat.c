// melee_dat.c — see melee_dat.h.
#include "melee_dat.h"

#include <stdlib.h>
#include <string.h>

bool melee_dat_load(DataArena *a, const u8 *file, u32 size, MeleeDat *out)
{
    memset(out, 0, sizeof *out);
    if (size < 0x20 || be_u32(file) != size) return false;
    u32 data_size = be_u32(file + 4), nreloc = be_u32(file + 8), npub = be_u32(file + 12), next = be_u32(file + 16);
    u32 off = 0x20;
    const u8 *data = file + off;
    off += data_size;
    const u8 *reloc = file + off;
    off += nreloc * 4;
    const u8 *pub = file + off;
    off += npub * 8;
    off += next * 8;
    const char *symbols = (const char *)file + off;
    if (off > size) return false;

    DataAddr base = data_arena_add(a, data, data_size);
    if (!base) return false;
    u8 *d = data_ptr_mut(a, base);
    // Each relocation names a word in the data block that holds a data-relative offset.
    for (u32 i = 0; i < nreloc; i++) {
        u32 at = be_u32(reloc + i * 4);
        if (at + 4 > data_size) return false;
        be_w32(d + at, base + be_u32(d + at));
    }
    out->data = base;
    out->data_size = data_size;
    out->nroots = npub;
    out->roots = calloc(npub ? npub : 1, sizeof *out->roots);
    out->root_names = calloc(npub ? npub : 1, sizeof *out->root_names);
    for (u32 i = 0; i < npub; i++) {
        out->roots[i] = base + be_u32(pub + i * 8);
        out->root_names[i] = strdup(symbols + be_u32(pub + i * 8 + 4));
    }
    return true;
}

DataAddr melee_dat_root(const MeleeDat *d, const char *name)
{
    for (u32 i = 0; i < d->nroots; i++)
        if (!strcmp(d->root_names[i], name)) return d->roots[i];
    return 0;
}
