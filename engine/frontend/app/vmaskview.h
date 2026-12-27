// vmaskview.h — the video-mask stage's picture (research/crossgame.md §21, sm_vmask.h): the user's video behind the
// fighters on the match's rectangle R, its frame the sim's (World.vmask: the tick that was shown), never a free clock,
// so picture and mask agree through pauses, replays and seeks. Presentation only.
//
// Plays through the theme clip player (video.h) with the clock driven by the frame's time: every call passes the
// frame's position as the clock's milliseconds, a jump (the loop's wrap, a replay seek) seeks first. Muted: the
// video's sound isn't played (research/crossgame.md §21.5).
#pragma once
#include "sm_types.h"

typedef struct VmaskView VmaskView;
typedef struct World World;

VmaskView *vmaskview_create(void);
void vmaskview_destroy(VmaskView *v);
// Draw the picture of the World's video frame over R, seen by the fixed camera (cc, ch: canonical units, as the app's
// match camera). `path` the user's video; `offline` (screenshots): the reads wait for the decoder.
void vmaskview_draw(VmaskView *v, const char *path, const World *w, Vec2 cc, Vec2 ch, bool offline);
// The fixed camera for R in a frame of fb_w x fb_h: R whole, centred, the rest of the frame around it.
void vmaskview_camera(const World *w, u32 fb_w, u32 fb_h, Vec2 *cc, Vec2 *ch);
// The stage's floors, walls and ceilings as thin bands that read on white and on black (ddraw, canonical units through
// the stage's scale); between ddraw_begin and its flush.
void vmaskview_platforms(const World *w, f32 stage_scale);
