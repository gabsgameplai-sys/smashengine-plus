// reslive.h — the results screen's LIVE winner (FRONTEND §3.10 "The victory screen: the live winner").
//
// The match's own World does not stop at the decision: at the end of the victory lap (GAME! timer RES_HANDOFF_TICK, the transition covers the screen)
// fsession.c results_handoff puts it in results trim: every fighter body that isn't the winner's is put away (the losers: the engine's own "out" state,
// their sounds cut), every article, item and stray entity is removed (their sounds cut), the stage's moving state is reset onto a copy of the match's
// assets whose stage is ONE very long flat floor (resactor_make_flat), the winner is put on it by the game's own wake (sim_place_fighter), and
// World.rules.results is set: the taunt cancel (GameModule.results_cancel) is allowed. The World then steps every tick: neutral while the screen is covered, and
// from the results' first tick with the WINNER's pad (the winner's port only; a human still in the room; START never reaches the fighter; neutral while the
// next theme's popup is open and on system frames). Everything it does is the match's own sim: synced, in snapshots and checksums, rollback exact, its
// sounds the session's own events. The winner box (models.c res_actor_scene) draws that World with the box's own camera (rescam.h).
//
// When the handoff can't run (a split / hybrid / beat / video-mask match, no winner, a winner mid-revival, no game data for the flat copy) the World is cleared as
// before and the old sandbox (resactor.h) or the posed bake draws the box: reslive_active() says which. $SM_RES_SANDBOX=1 (development) turns the handoff off.
#pragma once
#include "fsession.h"
#include "rescam.h"

#define RES_HANDOFF_TICK (VT_LAP_END + 1u)   // the GAME! timer the handoff runs at (ui/vtrans.h): the first tick the lap's sim has stopped
                                             // (the engine's own end; the stage game's own: vtrans_end_handoff, its wipe covering the screen)

// The live path is in use: the results phase (or the covered end of the match) with World.rules.results set and the winner's body in play.
bool reslive_active(const FSession *s);
// The camera of the winner box for the live path: the sim to draw (the session's own, its assets the flat copy), the winner's port, the yaw (degrees) and a serial
// that changes when the camera restarts (a new results screen, a snapshot load). False: the live path isn't in use.
bool reslive_view(const FSession *s, const Sim **sim, s32 *port, f32 *yaw_deg, u32 *serial);
// One results tick of the live path's presentation (the camera): called by results_step after the sim step, with the winner's pad.
void reslive_camera_step(FSession *s, const SmPad *winner_pad, u32 results_tick);
// The winner's pad for a results tick (resactor.c winner_pad: the synced frame without START; neutral when the winner can't act). False: neutral.
bool reslive_winner_pad(const FSession *s, const PadFrame *in, SmPad *out);
// The taunt cancel on the live World before its step (the sandbox's maybe_cancel: a taunt left on the player's next input beyond it), and the D-pad memory
// (World.rules.res_dpad) it needs for the edge.
void reslive_cancel(World *w, s32 port, const SmPad *pad);
// Drop the presentation context (the camera, the flat copy).
void reslive_free(FSession *s);
// The flat copy of the match's assets for the handoff: built once for `src`, kept until reslive_free. NULL: can't.
const MatchAssets *reslive_flat(FSession *s, const MatchAssets *src);
// Forget the camera only (a snapshot load, a new results screen).
void reslive_camera_reset(FSession *s);
