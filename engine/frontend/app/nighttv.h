// nighttv.h — the night victory screen's HEX TV (an experiment, 2026-12-17; FRONTEND §3.10 "The hex TV"). The user's brief: the match end's wireframe lingers
// a little longer and fades slowly; then, as the victory screen opens, a diagonal front sweeps from the top left to the bottom right and brings in a
// hexagonal TV of the character select's Random button's proportions out of scattered pieces, while it clears what is left of the stage's wireframe.
// The TV shows an offscreen render target (its "screen buffer": later bumpers can draw into the same one); for now the winner large on the right and the
// others smaller on the left, in their idle pose, turning, drawn as wireframe-style line art on black.
//
// THE SWITCH: NTV_DEFAULT_ON below, overridden per machine by $SM_NIGHT_HEXTV=0|1. On: every night match's victory screen is this one (nightvar.c puts it
// ahead of the weighted pick; $SM_NIGHT_VARIATION=<key> and the studio's PLAY still force another); off: the night variations as before and the match end's
// wireframe as it was.
// Presentation only: nothing here reaches a session (the GAME! window and the results' opening tick are unchanged: the lingering wireframe runs on into the
// results, which are black at night).
#pragma once
#include "fsession.h"
#include "models.h"
#include "uidl.h"
#include "ui/vtrans.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NTV_DEFAULT_ON 0            // the switch's default: off since 2026-12-22 (the wire close-up is the default victory screen)
// The wireframe's linger (ticks since the decision, the GAME! timer; 60 a second): at rest and whole until NTV_WIRE_FADE_AT, then fading out over
// NTV_WIRE_FADE_TICKS. (The edges' drift is vtrans.h's, over VT_START .. VT_DARK_AT = 130.)
#define NTV_WIRE_FADE_AT 150u       // 2.5 s after the decision: 20 ticks past the drift's end
#define NTV_WIRE_FADE_TICKS 120u    // fading over 2 s more
// The sweep (results ticks: the results open at 0): the front crosses the screen's diagonal q = (x + y) / (w + h) from NTV_FRONT_FROM to NTV_FRONT_TO.
#define NTV_SWEEP_DELAY 4u
#define NTV_SWEEP_TICKS 120u
#define NTV_FRONT_FROM (-0.10F)
#define NTV_FRONT_TO 1.25F
#define NTV_GROUND_R 14             // the match end's dark ground (the clear colour the wireframe is drawn on), 0..255
#define NTV_GROUND_G 15
#define NTV_GROUND_B 22
#define NTV_PIECE_BAND 0.30F        // a piece comes in over this much of q after the front reaches it
#define NTV_CLEAR_BAND 0.22F        // an edge of the stage's wireframe is gone this much of q behind the front
#define NTV_ROT_MAX 1.6F            // the pieces' scattered rotation, radians either way
#define NTV_SCALE_LO 0.8F           // and scale
#define NTV_SCALE_HI 1.2F
#define NTV_SPIN 38.0F              // the fighters' turn, degrees a second
#define NTV_FIT_W 0.82F             // the hexagon's width over the screen's, at most ...
#define NTV_FIT_H 0.62F             // ... and its height over the screen's

// The switch (and the night's: s NULL asks only the switch).
bool nighttv_enabled(void);
bool nighttv_on(const FSession *s);   // the switch, a night match, no MLG cinematic

// The pure timeline.
f32 nighttv_wire_fade(f32 since);     // the wireframe's opacity at `since` ticks after the decision (1 .. 0)
f32 nighttv_front(f32 rtick);         // the sweep's front at results tick rtick (below -1: not started)

// The dispatch's entry points (nightex.h).
void nighttv_pre_frame(Models *m, const FSession *s);
bool nighttv_showing(void);
void nighttv_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nighttv_bridge_draw(u32 fb_w, u32 fb_h);   // the results' first frame, which has no command: the lingering wireframe alone
void nighttv_shutdown(void);

#ifdef __cplusplus
}
#endif
