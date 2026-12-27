// nightpic.h — the night victory screen's picture (FRONTEND §3.10 "The night victory screen"): the old bumper studio's saved look
// (data/victory/bumper.toml) composited on a capture of the shot the screen shows, image layer empty. See nightpic.cpp.
//
// nightpic_pre_frame: once a frame BEFORE the frame begins (its captures read the GPU back); in the night results it builds the shots
// not built yet (the one on show, then the next), one a frame. nightpic_draw: the models' hook for UI_MODEL_NIGHT_PICTURE (uidl.h): the
// built composite of that shot in the command's rect, or nothing (the placeholder under it shows). The gpu backend; presentation only.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#include "fsession.h"
#include "models.h"
#include "uidl.h"
struct NpImage;
struct MeshImage;

void nightpic_pre_frame(Models *m, const FSession *s);
void nightpic_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightpic_shutdown(void);
// The saved look's bump-reflect material (its kill-frame layer's): the night scenes give the stage the same (nightscene.h). False: no look
// file (the defaults are filled in).
typedef struct NightBump { f32 amt, bump, blur, disp, spec, rim, sat, shin, rough, expo, cap, chroma; bool flip; } NightBump;
bool nightpic_bump(NightBump *out);
// The victory studio's image editor (bumperstudio.cpp, nightplaylist.h): the last picture built keeps its pose (cutout, normals, backdrop);
// nightpic_edit_render composes it again with image `name` under these sidecar settings and this occlusion mask (CW x CH bytes, 255 =
// the image covers the fighters; NULL: none) into *img (created or updated, 960 x 720). The camera offset can't show (the pose is
// kept as captured): it takes effect at the next PLAY. Without a kept pose the fighters are left out. Returns whether a pose was kept.
#define NIGHTPIC_W 960
#define NIGHTPIC_H 720
bool nightpic_edit_render(const char *name, const struct NpImage *side, const unsigned char *mask, struct MeshImage **img);
#ifdef __cplusplus
}
#endif
