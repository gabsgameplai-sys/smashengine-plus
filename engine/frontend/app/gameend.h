// gameend.h — the stage game's own match end on screen (ui/vtrans.h VTE_*: FsState.end_kind), the presentation half: Ultimate's
// black ink wipe and the winner's series mark on a light card, Smash 4's white wipe, and their leaving over the results'
// first ticks. The session paces the victory lap (fsession.c); this draws over the frame, after the HUD, through tri2d.h
// (either backend). A pure function of the session's GAME! timer, the results' tick and the decided winner: every peer,
// a rollback and a replay show the same frame. Nothing for VTE_ENGINE (victoryfx.h draws the engine's own).
#pragma once
#include "fsession.h"

// Over the whole viewport (GL pixels, bottom-left origin), the render pass open.
void gameend_present(const FSession *s, f32 alpha, s32 x, s32 y, s32 w, s32 h);
void gameend_shutdown(void);

// --- the final blow's close-up (ui/vtrans.h VTC_*: FsState.closeup) -------------------------------------------------------
// Ultimate's finish camera (the camera on the two fighters against a red and yellow burst) and Smash 4's zoom on the hit.
// A pure function of the session's close-up tick and the World: every peer shows the same.
typedef struct CameraPersp CameraPersp;
// The camera at the display's alpha: `base` (the match camera this frame, the stage's units) moved toward the close-up by its
// weight; false (cp untouched) when no close-up shows.
bool gameend_closeup_camera(const FSession *s, f32 alpha, const CameraPersp *base, f32 aspect, CameraPersp *cp);
// Whether the stage is hidden behind the close-up's burst (Ultimate) this frame.
bool gameend_closeup_hides_stage(const FSession *s, f32 alpha);
// The burst over the whole viewport (GL pixels, bottom-left origin), the render pass open, before the fighters are drawn.
void gameend_closeup_backdrop(const FSession *s, f32 alpha, s32 x, s32 y, s32 w, s32 h);

// Whether hurtbox i is on the body now (not switched off, not left behind at a KO).
bool gameend_hurt_live(const Entity *e, u32 i);
// A fighter's centre and height (its hurtboxes' extent), interpolated to the display, in the stage's units (the close-up cameras' subject).
bool gameend_body_box(const World *w, s32 i, f32 alpha, Vec3 *centre, f32 *hgt);
