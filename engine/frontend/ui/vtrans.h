// vtrans.h — the match's end into the victory screen (FRONTEND §3.10 "The victory screen"), the same for every game.
// A pure function of the session's GAME! timer (FsState.timer in SESSION_MATCH: ticks since the game was decided) and
// the display's interpolation alpha, so it is unit-testable without a GPU and every peer shows the same moment.
//
//   timer 1          the game is decided (GAME!): the result is latched (MatchStats stop counting) and the sim runs on,
//                    the VICTORY LAP (World.rules.lap: nobody is KO'd), with the players' control, so the final KO's
//                    effect and sound play out and the KO'd fighter's exit is seen
//   LAP              1 .. VT_START: the live game, nothing over it but "GAME!"
//   BURST            from VT_START: the live frame (drawn into a copy each frame, app/victoryfx.c) over the wireframe of
//                    the world's geometry, opening in a soft-edged circle from where the fighter whose KO decided the
//                    match went out, quickly (VT_BURST_TICKS, eased out); the sim stops when it has covered the screen
//                    (VT_LAP_END)
//   DRIFT            from VT_START, under the burst and then alone: every wireframe edge leaves its place with its own
//                    random linear and angular velocity, slowing to rest, shrinks a little and fades out
//                    (app/victoryfx.c's constants)
//   DARK             the dark background until the results open (VT_GAME_TICKS + 1)
// LIGHT mode (day; session_night() false at the decision; dark mode is all of the above): SSB64's way (ssb64 src/if/ifcommon.c
// ifCommonAnnounceEndMessage / ifCommonBattleSetInterface: at the game's end every gobj but the effects and the interface is paused, the
// frame frozen with "GAME!" over it for 90 ticks, then 3 more and the scene loads; src/lb/lbtransition.c lbTransitionSetupTransition
// copies the last frame drawn into a "photo" and the results scene (mn/mnvsmode/mnvsresults.c, a random one of 11 transitions) opens
// under photo pieces that move away):
//   LAP     1 .. VT_START        as in dark mode (the final KO plays out, the camera frozen at the decision)
//   FREEZE  VT_START .. results  the frame of VT_START held, whole (nothing else changes); "GAME!" stays to VT_TEXT_UNTIL
//   RESULTS from the results' first tick, over the opening screen: the frozen photo in pieces moving off (VTL_TICKS), one of VTL_KINDS
//           ways, chosen by a seed of the synced match: a pure function again (vtrans_light_at, vtrans_light_pieces)
// The results open at the same tick as in dark mode (VT_GAME_TICKS + 1), so the session and the audio cues don't care which.
// The session's "GAME!" stays to VT_TEXT_UNTIL. $SM_VTRANS_FRAME (debugging the live copy): from VT_START the frame alone,
// whole (no burst, no wireframe), its brightness a straight line from whole to black at VT_DARK_AT.
#pragma once
#include "sm_types.h"

enum { VT_NONE, VT_LAP, VT_BURST, VT_DRIFT, VT_DARK, VT_FREEZE };
// The tunables (ticks of the GAME! window; 60 a second).
#define VT_START 30u          // the live game after the decision (the final KO plays out) before the transition begins
#define VT_BURST_TICKS 18u    // the live frame's radial opening: its circle covers the screen after this many ticks
#define VT_BURST_EASE 2.0F    // the burst's ease-out: the radius goes as 1 - (1 - u)^this (1: linear; higher: a faster start)
#define VT_BURST_SOFT 0.35F   // the circle's soft edge, in screen-height units (the screen is 2 tall)
#define VT_DRIFT_TICKS 100u   // the edges' drift and fade-out, from VT_START
#define VT_DARK_GAP 3u        // the dark background before the results open
#define VT_TEXT_UNTIL 75u     // "GAME!" leaves the session's draw list here (1.25 s)
#define VT_LAP_END (VT_START + VT_BURST_TICKS)            // the victory lap's last stepped tick: then nothing of it shows
#define VT_DARK_AT (VT_START + VT_DRIFT_TICKS)            // the drift is over
#define VT_GAME_TICKS (VT_DARK_AT + VT_DARK_GAP)          // the GAME! window (FSESSION_GAME_TICKS): the results open after it

typedef struct VtFrame {
    s32 phase;      // VT_*
    f32 copy;       // the live copy's brightness, 0..1 (1: as drawn; only the debug frame-only mode dims it)
    f32 burst;      // the burst's radius, 0..1 of what covers the screen (the live frame is gone where the circle has passed)
    f32 wire;       // the wireframe's opacity, 0..1 (1 from VT_START; the shader fades each line with the drift)
    f32 drift;      // the drift's progress, 0..1 (VT_START to VT_DARK_AT)
} VtFrame;

#define VTL_TICKS 40u        // light mode: the photo's pieces leave over this many results ticks
#define VTL_KINDS 4u         // the ways: 0 doors, 1 blinds, 2 blocks, 3 falling board (SSB64's Kannon, Sudare1, Block, Gakubuchi)
#define VTL_PIECES_MAX 64
// One piece of the photo: the screen rectangle it was cut from (u0, v0, u1, v1: 0..1 of the screen, v down; the same rectangle
// of the photo), then its pose: its centre moved by (dx, dy) in screen heights/widths of the screen (UV units), turned `rot` radians (about
// its centre, clockwise on screen), scaled (sx, sy) about its centre, with opacity `a` 0..1.
typedef struct VtPiece { f32 u0, v0, u1, v1, dx, dy, rot, sx, sy, a; } VtPiece;
// Light mode before the results (the displayed GAME! timer): VT_NONE / VT_LAP / VT_FREEZE.
VtFrame vtrans_at_light(u32 timer, f32 alpha);
// Light mode over the results: whether the photo still shows at the results' tick (+ alpha) and its progress 0..1.
bool vtrans_light_at(u32 rtick, f32 alpha, f32 *progress);
// The way (0..VTL_KINDS-1) for a seed (the synced match's: victoryfx.c).
u32 vtrans_light_kind(u32 seed);
// The photo's pieces for `kind` at `progress`; at 0 they tile the whole screen. Returns how many (<= max; VTL_PIECES_MAX is enough).
s32 vtrans_light_pieces(u32 kind, u32 seed, f32 progress, f32 aspect, VtPiece *out, s32 max);

// The transition at a displayed GAME! timer (0: playing, no transition) and the alpha between it and the next tick.
VtFrame vtrans_at(u32 timer, f32 alpha);
// The same with the debug frame-only mode given (vtrans_at reads $SM_VTRANS_FRAME once).
VtFrame vtrans_at_mode(u32 timer, f32 alpha, bool frame_only);
// $SM_VTRANS_FRAME is set (read once).
bool vtrans_frame_only(void);

// --- the stage game's own match end (2026-12, PB-W-GAMEEND2; PB-W-KOCAM) ---------------------------------------------------
// In day mode a match on an Ultimate or a Smash 4 stage ends as that game ends it (claims ult.rules.game-sequence,
// sm4sh.rules.last-stock-end, sm4sh.end.timing): the session paces the victory lap as the game slows its fighters under
// GAME!, the frame stays live (no photo, no wireframe), the game's wipe covers the screen, then the results open. The kind
// is chosen at the decision from synced state only (the stage's game, the room's day / night) and kept in FsState.end_kind,
// so every peer steps the same lap. t is the GAME! timer (1 on the tick after the deciding step).
//   VTE_ULT    the decision is the step that writes the loser's first Standby record (GameModule.last_stock_ending). The game
//              runs its records at full pace for VTE_ULT_FULL frames after GAME! comes up (a placement KO: the sign on the first
//              Standby record, then 16 more records at full pace: `full` 16; after the final blow's close-up the sign came up
//              during the hit's stop, `full` what is left of the 16 at the decision, 0 in the recording), then gives each of the
//              last 25 records 4 frames (a quarter pace): the lap steps the sim on t = 1 .. full, then full + 4, full + 8 ..
//              full + 100. Then no record for about 150 frames: a black ink wipe runs down over the still frame (to full +
//              VTE_ULT_COVER), then the winner's series mark in its player colour on a light card (ui/layout/info/info_result_mark:
//              the mark fades in over 5 frames and shrinks 1 -> 0.93 over 55; info_result_fade's light ground) to the victory
//              screen. Over the results' first VTE_RES_TICKS ticks the card's ground fades (info_result_fade "in": 10 frames) and
//              the mark moves to the top left as it shrinks to a third (the mark's frames 55 .. 95), fading.
//   VTE_SM4SH  the decision is the step that writes Standby frame 14, 15 frames after the Dead record, where the game shows
//              GAME! (counting its 10-frame freeze on Standby frame 2). The freeze is held here at the decision instead
//              (t 1 .. 10: the sign comes on the game's frame; the records before it run 10 frames early), then a record a
//              frame to Standby frame 25 (t 11 .. 21), a record every 4 frames for frames 26 .. 44 (t 25, 29 .. 97), the last
//              record held 33 frames under a white wipe (t 98 .. 130), and the victory scene (ours: the results) at t 131.
// `full` (FsState.end_full) is VTE_ULT's records at full pace after the decision; the other kinds ignore it.
// Not modelled (divergences ult.rules.last-stock-end, sm4sh.rules.last-stock-end): the games' victory scenes (the engine's
// results screen stands for them), the wipes' own art (drawn here: app/gameend.c).
//   VTE_DAY    the day theme's end (not $SM_DAY_CLASSIC; 2026-12-22, the player's "have the day theme not use the wireframe transition and
//              instead just play slow-mo until it hard cuts into the victory screen"): no wireframe, no photo, no wipe. The victory lap runs
//              through the whole GAME! window at a third of the pace (a sim step on every VTE_DAY_SLOW-th tick: t 3, 6 .. 132), the frame
//              live; the results open on the engine's tick (VT_GAME_TICKS + 1), the day scene built in that same step, so the next frame
//              drawn is the victory screen (a hard cut). The window and the results' tick are the engine's own; only the lap's pace differs.
enum { VTE_ENGINE, VTE_ULT, VTE_SM4SH, VTE_DAY, VTE_KINDS };
#define VTE_DAY_SLOW 3u       // the day end's slow motion: a sim step every this many ticks of the GAME! window
#define VTE_ULT_FULL 16u      // the records at full pace after GAME! comes up, before the quarter pace (ge_place 203 .. 218)
#define VTE_ULT_LAP 100u      // the last lap tick that steps after the full-pace records (25 records, 4 frames each)
#define VTE_ULT_COVER 131u    // the ink has covered the screen: the card from here, the results' handoff (reslive.h)
#define VTE_ULT_TICKS 250u    // the GAME! window: the victory screen ~150 frames after the last record
#define VTE_SM4SH_FREEZE 10u  // the game's freeze (frames), held at the decision
#define VTE_SM4SH_LAP 97u     // Standby frame 44's record
#define VTE_SM4SH_COVER 118u  // the white wipe has covered the screen
#define VTE_SM4SH_TICKS 130u  // the last record held 33 frames
#define VTE_RES_TICKS 40u     // the card / the white over the results' first ticks
// The kind for a decision: the stage's game (GameId) and the room's night (session_night: night keeps the engine's own; day is VTE_DAY, the
// stage games' own ends and the engine's photo with $SM_DAY_CLASSIC).
bool vtrans_day_classic(void);   // $SM_DAY_CLASSIC=1: the old day end (photo pieces, the stage games' own ends) and results (no scene)
u32 vtrans_end_kind_for(s32 stage_game, bool night);
// The GAME! window (FSESSION_GAME_TICKS for VTE_ENGINE): the results open on the tick after it.
u32 vtrans_end_ticks(u32 kind, u32 full);
// The last GAME! timer the victory lap steps the sim on (VT_LAP_END for VTE_ENGINE).
u32 vtrans_end_lap_end(u32 kind, u32 full);
// The GAME! timer of the results' handoff (reslive.h): the first tick the screen is covered (RES_HANDOFF_TICK's place).
u32 vtrans_end_handoff(u32 kind, u32 full);
// Whether the victory lap steps the sim at GAME! timer t (every lap tick for VTE_ENGINE).
bool vtrans_end_steps(u32 kind, u32 full, u32 t);
// The GAME! timer t's lap ticks so far (1 .. t - 1) on which the sim did not step, for the presentation's clocks that follow the sim's pace (the
// effects'). VTE_DAY only (0 for the others: their effects run on the session's clock, as they did).
u32 vtrans_end_lag(u32 kind, u32 full, u32 t);
// What the stage game's own end shows at GAME! timer t (+ alpha). wipe: the wipe's progress 0..1 (1: the screen covered);
// card: the card's (Ultimate) or the white's (Smash 4) opacity 0..1; mark: the series mark's frame (Ultimate's
// info_result_mark "in": 0 .. 95), -1 for none; mark_a: its opacity.
typedef struct VtEndFrame { f32 wipe, card, mark, mark_a; } VtEndFrame;
VtEndFrame vtrans_end_at(u32 kind, u32 full, u32 t, f32 alpha);
// The same over the results' tick rtick (0 first): the card / the white leaving.
VtEndFrame vtrans_end_results_at(u32 kind, u32 rtick, f32 alpha);
// VTE_ULT's `full` for a decision whose GAME! sign came up `lead` ticks before it (0: on the deciding step).
u32 vtrans_end_full(u32 kind, u32 lead);

// --- the final blow's close-up (2026-12, PB-W-KOCAM) --------------------------------------------------------------------
// By day on an Ultimate or a Smash 4 stage, a hit that the game's own KO check (GameModule.ko_predict) sends past the blast
// zone, on the last stock of the match's last but one player, is shown as that game shows its final blow. c is the close-up's
// tick (FsState.closeup: 1 on the tick after the hit's step), the hit's step c 0.
//   VTC_ULT    (claims ult.rules.game-sequence, ult.end.finish-camera; ge_hit: hit 335, the stop 17) the finish camera: the
//              camera square on the two fighters against a red and yellow burst (the effect sys_bg_finishhit; drawn shapes here,
//              app/gameend.c), moving straight from the match camera over finish_camera_zoom_frame (8) records at full pace (c 1 .. 8), then the game at
//              1/finish_camera_slow_mul (a record every 8 frames: c 16, 24 .. 48), the camera's last record at c 49 (the
//              game cuts the victim's remaining stop there: not here, divergence ult.rules.last-stock-end), the match camera
//              going on from the close-up's pose (the stage and HUD back at once),
//              then finish_camera_end_slow_frame (8) at 1/finish_camera_end_slow_mul (4: c 53, 57), then full pace to the
//              decision. GAME! comes up at c VTC_ULT_SIGN, under the close-up, before the blast; the lap after the decision
//              is VTE_ULT with what is left of its VTE_ULT_FULL records (vtrans_end_full).
//   VTC_SM4SH  (claim sm4sh.end.ko-zoom; the KOCAM recording: a 300% forward smash, hit 408, stop 10) the camera zooms onto
//              the two fighters at the hit and holds through the stop, at full pace (no slow motion, no backdrop), and
//              leaves after the launch; GAME! as VTE_SM4SH (after the KO).
//   VTC_MLG    the room's theme's own cinematic (SessionTheme.cine), whatever the stage's game and by day or night: its timeline and
//              pacing are ui/mlgcine.h's (mlgcine_steps takes the hit's stop), not this file's.
enum { VTC_NONE, VTC_ULT, VTC_SM4SH, VTC_MLG, VTC_KINDS };
#define VTC_ULT_ZOOM 8u       // finish_camera_zoom_frame: the records at full pace while the camera closes in
#define VTC_ULT_SLOW 8u       // finish_camera_slow_mul: then a record every 8 frames
#define VTC_ULT_CUT 49u       // the close-up's last record (finish_camera_frame 50 counted from the hit's step)
#define VTC_ULT_END_SLOW 8u   // finish_camera_end_slow_frame: after the cut, at 1/finish_camera_end_slow_mul (4)
#define VTC_ULT_END_MUL 4u
#define VTC_ULT_SIGN 45u      // GAME! comes up (fitted: the quarter pace VTE_ULT_FULL frames after it, from the first Standby
                              // record of ge_hit at c 61; the async frames put the sign between c 41 and 57)
#define VTC_ULT_LEN (VTC_ULT_CUT + VTC_ULT_END_SLOW)   // from here every tick steps
#define VTC_SM4SH_IN 8u       // the zoom closes in over these ticks from the hit (the frames: closest 8 after it)
#define VTC_SM4SH_OUT 16u     // and opens again over these after the stop (back about 16 after the launch)
#define VTC_GIVE_UP 240u      // no decision this many ticks after the close-up's end: the KO did not come (the sign is taken down)
// The kind for a predicted final blow: the stage's game and the room's night (as vtrans_end_kind_for).
u32 vtrans_closeup_kind_for(s32 stage_game, bool night);
// Whether the sim steps at close-up tick c (c >= 1; every tick from the close-up's end).
bool vtrans_closeup_steps(u32 kind, u32 c);
// The close-up's last slowed tick: from the next one every tick steps (0: no slow part).
u32 vtrans_closeup_len(u32 kind);
// The close-up camera's weight at tick c (+ alpha): 0 the match camera, 1 the close-up. stop: the victim's stop at the hit (Smash 4's hold).
// Ultimate's: 0 -> 1 over the zoom's records, 1 to the cut, then 0.85 less with each record stepped (the match camera catching up).
f32 vtrans_closeup_cam(u32 kind, u32 c, f32 alpha, u32 stop);
// The close-up camera's distance at tick c (+ alpha) as a multiple of its closest: 1 (Ultimate's zoom is vtrans_closeup_cam's move).
f32 vtrans_closeup_dolly(u32 kind, u32 c, f32 alpha);
// The backdrop (Ultimate's burst) at tick c: its opacity 0..1.
f32 vtrans_closeup_backdrop(u32 kind, u32 c, f32 alpha);
// The close-up tick GAME! comes up at (0: none before the decision).
u32 vtrans_closeup_sign(u32 kind);
