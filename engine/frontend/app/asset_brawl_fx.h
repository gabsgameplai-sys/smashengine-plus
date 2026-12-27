// asset_brawl_fx.h — the Brawl provider's effect replay (asset_brawl.c's AssetProvider.effect_replay; research/assets.md Brawl
// "Replay"): one EFLS entry played by Brawl's own effect layer (brawl_vfx.h, the match's REFF / REFT code) on the browser's own
// clock, deterministic from frame 0. Render thread (GL current). Presentation only: nothing here touches a match.
#pragma once
#include "asset.h"
#include "brawl_assets.h"

// What one replay of an effect does over its life, measured once (headless steps from frame 0).
typedef struct BrawlFxMeasure {
    bool ok;               // it started something (an emitter or a model)
    f32 frames;            // its length: the last frame anything of it lives, or BRAWL_FX_MAX_FRAMES (endless)
    bool endless;          // still alive at BRAWL_FX_MAX_FRAMES (a looping emitter, a model the game keeps until its owner ends it)
    s32 peak;              // the frame it is fully formed: its most particles (a model counts as a few particles' worth)
    u32 peak_ptcl;
    bool has_bounds;
    f32 bmin[3], bmax[3];  // every particle and model joint drawn up to its peak, about the spawn point
} BrawlFxMeasure;
#define BRAWL_FX_MAX_FRAMES 300

bool brawl_fx_measure(const BrawlAsset *a, BrawlFxMeasure *out);
// Asset `key`'s effect `frame` frames after its spawn (< 0: its peak frame), at d->model's origin, drawn with d's camera and lighting
// (the model effects lit by the preset; ASSET_LIGHT_GAME: their own). Scrubbing back, another asset or a moved origin replays from
// frame 0, so a frame always shows the same thing. Returns the draw list it drew (the caller's overlays), NULL when nothing plays.
struct VfxDrawList;
const struct VfxDrawList *brawl_fx_replay(const BrawlAsset *a, s32 key, f32 frame, const AssetDraw *d);
// The replay's state now (tests): particles, effect instances and models alive.
void brawl_fx_live(u32 *particles, u32 *instances, u32 *models);
void brawl_fx_shutdown(void);
