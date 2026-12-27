// hitmark.h — the sound pack's hit marker (pack.toml [image] hit_marker): at each damage contact, the picture at the point of contact in
// the world, facing the camera at a constant size on screen (about 7% of the screen's height, a bit more for a big hit), popped in on one
// frame, held ~8 ticks, gone by ~14 with a small scale kick. Drawn over the fighters and effects, under the HUD. Presentation only: the
// markers live in the pack player (packplay.h), started and cancelled with their fx events, so a rolled-back hit's marker goes with it.
#pragma once
#include "packplay.h"

typedef struct HitMark HitMark;

HitMark *hitmark_create(void);
void hitmark_destroy(HitMark *hm);
// Once a frame in the match, with the GL context current, after the scene and its effects. `now`: the session tick shown, `alpha` the fraction
// to the next. The camera as the HUD gets it: view_proj (canonical units -> clip) or the orthographic framing cc / ch.
void hitmark_draw(HitMark *hm, PackPlayer *pp, u64 now, f32 alpha, const f32 *view_proj, Vec2 cc, Vec2 ch, u32 fb_w, u32 fb_h);
