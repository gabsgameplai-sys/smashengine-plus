// vfx_dump.h — record a frame's effect draw list (its triangle ops and the textures they use) to a file, and load it back, so the two
// graphics backends can be compared on the same effects without a match (tool: engine/frontend/tools/vfxreplay.c; the app writes dumps
// with SM_VFX_DUMP=dir, effects.c). Model ops are not recorded. Same-build, same-endianness files: a development aid, not a format.
#pragma once
#include "vfx_draw.h"

typedef struct VfxDump VfxDump;
// Wrap the renderer's texture functions so every texture's pixels are kept (models pass through). *out is what to hand the adapters.
VfxDump *vfx_dump_new(const VfxGpu *inner, VfxGpu *out);
void vfx_dump_free(VfxDump *d);
// Write the list and the textures its ops use. False on an I/O error or when the list has no triangle ops.
bool vfx_dump_write(VfxDump *d, const char *path, const VfxDrawList *dl, const VfxView *v);

typedef struct VfxReplayTex {
    u32 handle;   // as the ops of the list name it (the recording renderer's)
    u16 w, h;
    u8 *rgba;
} VfxReplayTex;
typedef struct VfxReplay {
    VfxDrawList dl;
    VfxView view;
    VfxReplayTex *tex;
    u32 ntex;
} VfxReplay;
bool vfx_replay_load(const char *path, VfxReplay *r);
void vfx_replay_free(VfxReplay *r);
