// asset_melee_fx.h — the Melee provider's effect replay (asset_melee.c's AssetProvider.effect_replay; research/assets.md
// "Effect replay"): one effect played by Melee's own effect layer (melee_vfx.h, the match's code) on the browser's own
// clock, deterministic from frame 0. Render thread (GL current). Presentation only: nothing here touches a match.
#pragma once
#include "asset.h"
#include "melee_assets.h"

// What one replay of an effect does over its life, measured once (headless simulation from frame 0).
typedef struct MeleeFxMeasure {
    bool ok;               // it spawned something
    f32 frames;            // its length: the last frame anything of it lives, or MELEE_FX_MAX_FRAMES (endless)
    bool endless;          // still alive at MELEE_FX_MAX_FRAMES (an aura, a loop held until its owner ends it)
    s32 peak;              // the frame it is fully formed: its most particles (models count as particles' worth)
    u32 peak_ptcl;
    bool has_bounds;
    f32 bmin[3], bmax[3];  // every particle and model joint over its life, about the spawn point
} MeleeFxMeasure;
#define MELEE_FX_MAX_FRAMES 300

bool melee_fx_measure(const MeleeAsset *a, MeleeFxMeasure *out);
// Asset `key`'s effect `frame` frames after its spawn (< 0: its peak frame), at d->model's origin, drawn with d's camera and
// lighting (the model effects' light; ASSET_LIGHT_GAME: the game's own). Scrubbing back, another asset or a moved origin
// replays from frame 0, so a frame always shows the same thing. Returns the draw list it drew (the caller's overlays), NULL
// when nothing could be played.
struct VfxDrawList;
const struct VfxDrawList *melee_fx_replay(const MeleeAsset *a, s32 key, f32 frame, const AssetDraw *d);
// The replay's state now (tests): particles, generators and model effects alive.
void melee_fx_live(u32 *particles, u32 *generators, u32 *models);
void melee_fx_shutdown(void);
