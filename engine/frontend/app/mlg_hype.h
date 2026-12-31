// mlg_hype.h — the MLG final blow's replay overlays (ui/mlgcine.h MLG_REPLAY; research/ui/mlg_theme.md "The replay", "The moments"): over the
// replay (the winner's moments, else the final blow again; cleared at the pause's start: mlgdirector.h mlgdir_hype), a pile of montage clutter drawn over the
// scene and under the HUD:
//   - the theme's pictures (its image pool: data_night/themes/mlg/media/img, the backdrop's rain; backdrop_pics.h), jittering every tick, swapped on the beats
//   - the sound pack's hit marker ([image] hit_marker), a stream of them round the victim and a burst as the hit lands
//   - the best moment's scope reticle, closing on its victim and snapping on as its hit lands
//   - words in an Impact-style face (the hit's word by its kind as it lands: "OOOOHHHHHH", "WOMBO COMBO", ...; "GET REKT", ... on the beats), rainbow-flashing, popped on the beats (the system's Impact where there is one,
//     else Anton, OFL, which this module credits: credits.h)
// A pure function of the overlays' clock (mlgdirector.h MlgHype: held, swelled and shrunk away at the pause), the seed and the frame size: no state but the loaded images.
// Presentation only: render thread, a render pass open, after the scene.
#pragma once
#include "mlgdirector.h"
#include "packplay.h"

// view_proj: the frame's canonical view-projection (NULL: the orthographic framing cc / ch); `unit_scale` turns h->fx, fy (stage units) canonical.
void mlg_hype_draw(const MlgHype *h, PackPlayer *pp, const f32 *view_proj, Vec2 cc, Vec2 ch, f32 unit_scale, u32 fb_w, u32 fb_h);
