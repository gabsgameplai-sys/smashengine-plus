// rm_png.h — write straight RGBA8 as a PNG (stored deflate blocks, no zlib), for the importers'
// inspection tools (ssb64modeltool, meleemodeltool). Tools only; the frontend saves through SDL.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

bool rm_write_png(const char *path, const u8 *rgba, u32 w, u32 h);
// mkdir -p
void rm_mkdirs(const char *dir);
