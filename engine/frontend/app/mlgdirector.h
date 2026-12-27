// mlgdirector.h — the MLG theme's final blow on screen (ui/mlgcine.h is its timeline; research/ui/mlg_theme.md the design): the one thing
// main.c's frame calls. From the session's close-up tick (FsState.closeup, closeup_kind VTC_MLG) it gives the shot and routes the frame:
//   LIVE   FREEZE, REPLAY, RETURN, RESUME: the live match, drawn by the app as usual with the camera and the grade this module replaces (REPLAY:
//          the winner's moments (else the final blow) from the match's log, its World put in the session's place: mlgdir_rewind_world)
//   OWN    STILLS, FALL .. NOSCOPE: a shot module draws the whole frame itself (MlgShotModule below); a shot without one draws a flat card
//          naming the shot and a progress bar (the placeholder), so the timeline plays end to end before every module exists
// A pure function of the close-up tick, the World and the observed worlds' buffer (see mlgdir_observe): every peer, a rollback (the close-up
// cleared or its tick moved back: the buffers drop and everything is derived again) and a seek to any tick show the same picture. Presentation
// only: nothing synced is written here (FsState.cine_end is set by fsession.c).
//
// DEV COMMANDS (headless, nothing on screen or audible; $SM_MLG forces the cinematic in any match, this machine only; never set it in a room):
//   A scripted match whose last hit KOs: --demo-final-blow (two stocks each: P2's first a lead-in of P1's jabs and up smashes, the replay's moments; then
//   P2 at 300% on its last, P1 walks up and smashes; implies SM_MLG=2: for a game
//   whose GameModule.ko_predict is missing the first hit on the last stock's victim starts it). Pictures at song seconds, "<stem>_<sec>.png":
//     export SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0
//     smashengine --library /tmp/x/lib.txt --log-dir /tmp/x/logs --games ultimate --no-pads --demo-final-blow \
//                 --screenshot /tmp/x/shot.png --mlg-at 18.1,19,20.5,22.3,50.2,51.3,k30,k60,k90,r30,r150
//   --games ssb64|melee|brawl|sm4sh|ultimate (SSB64 also needs --stage 2: Dream Land's P2 stands on a platform P1's script can't reach).
//   "k<N>" is the Nth tick after the decision (the KO: the rumble and the burst); "r<N>" the Nth results tick (the winner's scene, app/mlg_victor.h). Add --audio-wav out.wav --ticks N for the sound of a run.
//   $SM_MLG=1 with a normal --quick match plays the cinematic on any KO prediction, the same way live.
//
// ADDING A SHOT (research/ui/mlg_theme.md "Adding a shot"): one file app/mlg_<shot>.c defining `const MlgShotModule mlg_<shot>_module`, and one
// line in mlgdir_modules() (mlgdirector.c) naming it.
#pragma once
#include "fsession.h"
#include "postfx.h"
#include "ui/mlgcine.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Models Models;
typedef struct CameraPersp CameraPersp;
typedef struct UiDrawList UiDrawList;

typedef enum MlgRoute { MLGR_NONE, MLGR_LIVE, MLGR_OWN } MlgRoute;

typedef struct MlgFrame {
    MlgRoute route;
    MlgCine cine;
    u32 c;               // the close-up tick drawn
    const World *prev;   // LIVE: the world to interpolate from (the pose across the whole gap between two steps), NULL: the app's own
    f32 alpha;           // LIVE: that interpolation's alpha
    PostGrade grade;     // LIVE: the colour grade (postfx_set_grade)
} MlgFrame;

// What a shot module is given, every frame of its shot.
typedef struct MlgShotCtx {
    Models *models;
    const FSession *s;
    MlgCine cine;        // .u 0..1 through the shot, .sec seconds into it, .still which of the stills
    f32 alpha;           // the display's alpha between ticks
    f32 aspect;
    u32 w, h;            // the frame (pixels; 0 in pre_frame when the frame hasn't begun: use aspect)
    const World *world;  // the match's World at the hit's step (frozen: nothing steps from the first cut to the resume)
    const World *before; // the World a step before it
} MlgShotCtx;

// A shot's module. All members optional but draw.
typedef struct MlgShotModule {
    const char *name;
    // Before the frame's pass opens (like nightcutout_pre_frame): render targets, readbacks, anything that can't run inside a pass.
    void (*pre_frame)(const MlgShotCtx *c);
    // The whole frame, in the open pass over the cleared screen (0.055 0.06 0.085); false: draw the placeholder instead.
    bool (*draw)(const MlgShotCtx *c);
    // The shot ends (the next shot began, a seek, a rollback dropped the cinematic): free what the shot holds.
    void (*release)(void);
    // Every frame of the FREEZE before the shot (the match's world is the one the shot will draw): spread the shot's preparation over them (the stills
    // build their replays here). `release` still frees it if the cinematic is dropped first.
    void (*prepare)(const MlgShotCtx *c);
} MlgShotModule;

// ---- the app's calls ----
// Once per frame and after each tick: the worlds' buffer (the pose across a gap needs the world before the last step; `app_prev` (a Sim) is the app's
// copy from before the tick, valid on the frame right after a step).
void mlgdir_observe(const FSession *s, const Sim *app_prev);
// Is the cinematic's own frame drawn (a LIVE or OWN shot)? Fills `f`. false: play, or the KO's aftermath (mlgdir_shake).
bool mlgdir_frame(const FSession *s, f32 alpha, MlgFrame *f);
// The camera of a LIVE frame: from `base` (the match camera this frame) eased in toward the victim, turned right and up; RESUME hands back.
bool mlgdir_camera(const MlgFrame *f, const FSession *s, const CameraPersp *base, f32 aspect, CameraPersp *out);
// The KO's rumble: `cp` moved and turned (decaying over ~1.5 s from the decision); false when there is none.
bool mlgdir_shake(const FSession *s, f32 alpha, CameraPersp *cp);
// The camera a LIVE frame drew (the next frame's pre-frame work draws the rim lights' targets from it).
void mlgdir_note_camera(const CameraPersp *cam, f32 unit_scale, Vec2 cam_center, Vec2 cam_half, u32 fb_w, u32 fb_h);
// Before the frame begins: the shot module's pre_frame; and the rim lights' target for a LIVE frame (`base` the match camera, NULL: none).
void mlgdir_pre_frame(Models *m, const FSession *s, f32 alpha, f32 aspect, const CameraPersp *base);
// An OWN frame: the module's draw, else false (draw the placeholder: mlgdir_placeholder into the HUD's list).
// During the FREEZE, inside the frame's open pass: the stills' pipelines and images are warmed so their first cut shows no empty frame.
void mlgdir_warm(const MlgFrame *f);
bool mlgdir_draw_own(Models *m, const FSession *s, const MlgFrame *f, f32 alpha, u32 w, u32 h);
void mlgdir_placeholder(const MlgFrame *f, UiDrawList *dl, f32 x0, f32 y0, f32 x1, f32 y1);
// The effects' display clock runs this many ticks behind the session's: held through the freeze and the cuts, then continuous (so nothing fast-forwards).
// The rim lights' captures for THIS frame (called in render() after the camera is noted, before the scene pass opens): fills f->grade's textures.
void mlgdir_rim_capture(Models *m, const FSession *s, MlgFrame *f);
// The KO's point (the game's units) for the stage's burst into faces; false until a victim was seen. Call it every frame (it remembers the last).
// A rewind (FsState.closeup_rw): the sim holds at the KO; the freeze is of the KO's copy, slowed, and from the first cut the frame is of the match's copy from
// the hit; MLG_REPLAY: the replay's footage (from the log).
// NULL: draw the session's World. Otherwise the caller puts this
// World in place of the session's for the frame's draws (the session's is put back after), as the ghost match does.
const World *mlgdir_rewind_world(const FSession *s);
// A rewind's effects (the KO's blast, spawned at the KO, held through the freeze) stay down from the first cut to the end of the hold.
bool mlgdir_hides_fx(const FSession *s);
bool mlgdir_ko_point(const FSession *s, f32 *x, f32 *y);
f64 mlgdir_bg_time(const FSession *s, f32 alpha);   // the theme background's clock in seconds (slowed from the hit, continuous after)
u32 mlgdir_fx_shift(const FSession *s);
// The HUD, names, hit marker and GAME! stay down for the cinematic (until the resume).
bool mlgdir_hides_hud(const FSession *s);
// MLG_REPLAY's overlays (app/mlg_hype.h): their clock from the replay's cut; at the pause (RETURN) held and cleared over its first HYPE_EXIT_S
// (a last swell, then shrinking and fading to nothing), so the pause shows the frozen picture alone; none after it. False: none this frame.
// The replay is the victor's moments (up to three, mlgdirector.c "MLG_REPLAY"), else the final blow again: its sections' kinds.
enum { MLG_HYPE_KO, MLG_HYPE_COMBO, MLG_HYPE_HIT, MLG_HYPE_FINAL };
typedef struct MlgHype {
    f32 t;          // seconds of the overlays' own time (0 at the replay's cut; the pause not counted)
    f32 hit_t;      // the section on show's hit on that clock (the pause: the last section's)
    f32 cut_t;      // the section's cut in
    u8 kind;        // MLG_HYPE_*: its big word
    u8 nhits;       // the victor's hits in the moment's cluster
    bool scope;     // the best of the moments: the quickscope's reticle on the victim at the hit
    f32 song;       // the song's second (the beats)
    f32 k;          // strength 0..1 (the pause's exit fades it)
    f32 scale;      // each piece's size about its own place (1; the pause's exit swells it a little, then to 0)
    bool frozen;    // the pause: everything held
    bool focus_ok;  // the victim's place (the game's stage units, as the frame draws it)
    f32 fx, fy;
    u32 seed;
} MlgHype;
bool mlgdir_hype(const FSession *s, f32 alpha, MlgHype *h);
// MLG_REPLAY's moments' hits for the sound (app/audio.c): the cinematic's ticks (the close-up's drawn tick), in order, and which is the best (the quickscope's); up to
// cap. 0: none yet (planned from the first cut on) or the final blow's replay (no cue, as before).
s32 mlgdir_replay_cues(const FSession *s, u32 *tick, bool *best, s32 cap);

#ifdef __cplusplus
}
#endif
