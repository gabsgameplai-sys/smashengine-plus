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

u32 melee_dat_eftable_count(const u8 *file, u32 size)
{
    if (size < 0x20 || be_u32(file) != size) return 0;
    u32 data_size = be_u32(file + 4), nreloc = be_u32(file + 8), npub = be_u32(file + 12);
    const u8 *data = file + 0x20, *reloc = data + data_size, *pub = reloc + (size_t)nreloc * 4;
    if (!npub || (size_t)(pub - file) + (size_t)npub * 8 > size) return 0;
    u32 table = be_u32(pub);   // data-relative
    if (table > data_size || data_size - table < 8) return 0;
    // the words the relocation table names, one bit each
    u32 nwords = data_size / 4 + 1;
    u8 *ptr = calloc(nwords / 8 + 1, 1);
    if (!ptr) return 0;
    for (u32 i = 0; i < nreloc; i++) {
        u32 at = be_u32(reloc + i * 4);
        if (at + 4 <= data_size && !(at & 3)) ptr[at / 32] |= (u8)(1u << ((at / 4) & 7));
    }
    // the particle and texture blocks follow the descs when the bank has them (offsets, like every pointer, data-relative)
    u32 lim = data_size;
    for (u32 k = 0; k < 2; k++) {
        u32 at = table + 4 * k, v = be_u32(data + at);
        if ((ptr[at / 32] >> ((at / 4) & 7) & 1) && v > table && v < lim) lim = v;
    }
    u32 n = 0;
    for (; n < 1000 && table + 8 + 20 * (n + 1) <= lim; n++) {
        u32 e = table + 8 + 20 * n;
        bool ok = true;
        for (u32 f = 4; f < 20 && ok; f += 4) {
            u32 at = e + f;
            ok = !be_u32(data + at) || ((at & 3) == 0 && (ptr[at / 32] >> ((at / 4) & 7) & 1));
        }
        if (!ok) break;
    }
    free(ptr);
    return n;
}
