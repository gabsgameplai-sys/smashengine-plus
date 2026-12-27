// ssb64_mem.h — a read-only, bounds-checked view of an arena copy of the game's loaded files (what
// ssb64_rom_take_arena returns, or a match's SSB64 DataArena): the display-list interpreter (ssb64_gbi.h) and the
// animation streams (ssb64_aobj.h) read through it. No render types, so the sim may use it too.
#pragma once
#include "ssb64_common.h"

typedef struct GbiMem {
    const u8 *mem;
    u32 base, size;   // vaddr of mem[0], bytes
} GbiMem;

static inline const u8 *gbi_ptr(const GbiMem *m, u32 v, u32 len)
{
    if (v < m->base || v - m->base > m->size || m->size - (v - m->base) < len) return NULL;
    return m->mem + (v - m->base);
}
