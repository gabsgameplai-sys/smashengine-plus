// brawl_raster.h — a small CPU rasterizer for the tools: a posed Brawl fighter model into an RGBA canvas, no GL
// (brawlmodeltool's costume sheets). Render side, never sim code.
#pragma once
#include "brawl_model.h"

typedef struct BrawlCanvas {
    u32 w, h;
    u8 *rgba;
    f32 *z;
} BrawlCanvas;

void brawl_canvas_init(BrawlCanvas *c, u32 w, u32 h, const u8 bg[3]);
void brawl_canvas_free(BrawlCanvas *c);
// Draw model m with its bones' world matrices `world` (mdl.nbones), showing subaction `sub`'s parts at `frame` of
// motion `anim` (brawl_model_parts), framed to fill the region (ox, oy, w, h). False if no part shows.
bool brawl_raster_posed(BrawlCanvas *cv, u32 ox, u32 oy, u32 w, u32 h, const BrawlFighterModel *m, const RmMtx34 *world,
                        s32 sub, const char *anim, f32 frame);
