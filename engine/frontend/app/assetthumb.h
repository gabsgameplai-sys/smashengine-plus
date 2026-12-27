// assetthumb.h — the asset browser's camera framing and thumbnails (asset.h): an asset framed from its bounds, drawn
// into an offscreen target and read back, kept in the import cache (sm_cache "<game>/assetthumb/<id>", keyed by the
// provider's source) so each is rendered once. Render thread, GL current (headless: an offscreen target, no window).
#pragma once
#include "asset.h"
#include "rmodel.h"

#define ASSET_THUMB_SIZE 128

// A camera on the asset's bounds (unit box about the origin without): turned by yaw and pitch (radians) about its centre
// at dist times the distance that fits it in view.
void asset_frame(const AssetInfo *in, f32 yaw, f32 pitch, f32 dist, f32 aspect, f32 view[16], f32 proj[16]);
// Draw asset r framed into a size x size picture (RGBA8, rows top-down; rm_image_free it). False if it can't be drawn.
bool asset_thumb_render(AssetRef r, u32 size, RmImage *out);
// The cached thumbnail of asset r, or render it (and cache it). False if neither.
bool asset_thumb_get(AssetRef r, RmImage *out, bool render);
