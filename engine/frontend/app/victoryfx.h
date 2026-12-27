// victoryfx.h — the match's end into the victory screen, the presentation half (FRONTEND §3.10 "The victory screen";
// the timing is ui/vtrans.h, a pure function of the session's GAME! timer). The same for every game:
//   the victory lap     (timer 1 .. VT_START) the session keeps simulating with the result latched: the world draws live as
//                       usual, at no extra cost; the first decided frame reads where the fighter whose KO decided the match
//                       went out (the player eliminated last, its body's position: synced state)
//   the burst           (VT_START .. VT_LAP_END) each frame's world is drawn into a copy of the screen
//                       (gfx_gpu_screen_capture_*: a GPU texture, never read back). The first such frame records the
//                       stage's triangles' edges in world space (meshwire.h; the stage's centre and radius from them, the
//                       KO's point held near it), later ones the camera alone. Back to front: the dark clear colour, the
//                       wireframe through this frame's camera (every edge leaves its place with its own random linear
//                       and angular velocity, slowing to rest, then shrinks a little and fades out), then the live copy,
//                       opening in a soft-edged circle growing from the KO's screen point (projected each frame)
//   then                (from VT_LAP_END) the sim has stopped: the world isn't drawn, the edges alone through the last camera
// The tunables are one block at the top of victoryfx.c (the timing's in ui/vtrans.h).
// Presentation only: nothing synced is written; it reads the phase, the timer, the match counter and (once) the decided
// state's KO; a rollback that takes the decision back (the timer to 0) drops everything, a new decision starts again. The
// gpu backend only: elsewhere (gl) the lap draws live and then nothing over it.
#pragma once
#include "fsession.h"

enum { VFX_LIVE, VFX_CAPTURE, VFX_FROZEN };
// What the match's world drawing does this frame: as usual (LIVE: before VT_START), as usual wrapped in a capture (CAPTURE:
// begin before the world's first draw, end after its last; the burst), or not at all (FROZEN: after the lap, the edges alone).
s32 victoryfx_mode(const FSession *s, bool allowed);
// Around the world's draws of a CAPTURE frame (the screen's pass is open before and after both).
bool victoryfx_capture_begin(u32 w, u32 h);
void victoryfx_capture_end(u32 w, u32 h);
// The frozen copy and the wireframe for the displayed timer (CAPTURE and FROZEN frames, after the world).
void victoryfx_draw(const FSession *s, f32 alpha, u32 w, u32 h);
// Light mode (vtrans.h): over the results' first VTL_TICKS ticks, the frozen frame's pieces moving off (after the session's own
// draw list, before the shell). Nothing when this machine has no frozen frame (a spectator who joined at the results, dark mode).
void victoryfx_results_draw(const FSession *s, f32 alpha, u32 w, u32 h);
// Light mode's way for every transition from now on (0..VTL_KINDS-1: doors, blinds, blocks, falling board; -1: the match's seed picks, as
// usual): the victory studio's pick, as $SM_VTRANS_KIND. Presentation only (this machine's drawing).
void victoryfx_force_kind(s32 kind);
const char *victoryfx_kind_name(s32 kind);
// From VT_START the match's UI (the HUD, the games' signs, the UI's GAME!) is not drawn over the screen: the burst frames draw it INTO the copy, so the
// wipe takes it away with the live frame and only the wireframe is left in the dark (not light mode's photo, the stage games' own ends, the MLG cinematic).
// The app draws it into the copy in the capture frames (main.c) and leaves it out of every frame after.
bool victoryfx_ui_gone(const FSession *s);
// The night hex TV's wireframe (nighttv.h): in the results, the stage's edges at rest, fading as nighttv_wire_fade(since: ticks since the decision)
// says, cleared by the sweep's front (the diagonal's position 0..1, below -1: none). Nothing when this machine drew no wireframe for this match.
bool victoryfx_wire_ready(const FSession *s);
void victoryfx_wire_night(const FSession *s, f32 since, f32 front, u32 w, u32 h);
// The HUD steps aside once the fade begins.
bool victoryfx_hud_hidden(const FSession *s, f32 alpha);
