// mlg_victor.h — the MLG theme's winner scene: the results screen of a match that ended with the final-blow cinematic (FsState.cine_end; ui/mlgcine.h,
// app/mlgdirector.h). Instead of the night variation: the winner stands on the set stage (the silhouette over the theme's background, the normal colours,
// their sunglasses) and plays their SELECT POSE, the animation of locking in on the character select (the same sequence data and state machine the select
// screen's live fighter uses: data/css/portrait_bake.toml, import/bakeseq.h). The camera starts as a worm's eye view near the floor in front of them, tilts
// up and closes in as they perform it. When the pose ends and goes to their idle, the camera JUMPS to their head level (a cut with a punch), another
// quickscope cue, a hit marker, a flash and more effects (rays, spinning pictures, a burst of the rain, a red and green rim) go off, and half a second
// later the narrator says the name, which comes up big. Then it holds: the camera swaying slowly, the idle looping, the song playing on, until the players
// leave the results as they do today (nothing of the input path is touched; the winner's taunts play in the scene).
//
// A pure function of the results tick (the draw command carries it) and of the match's own data: every peer, a seek and a rollback show the same scene.
// The jump's tick comes from the select clip's length (asset data, the same on every machine), clamped to MV_JUMP_MIN..MV_JUMP_MAX; the narrator (app/audio.c)
// asks mlgvictor_jump_tick for it.
//
// The pieces: results_generic.c emits ONE night-picture command carrying MV_MAGIC and the tick (a synced list; nothing machine-dependent in it);
// main.c's night_draw hands it here, and mlgvictor_draw draws the whole frame (the backdrop, the silhouette, the winners, the effects, the name and a strip
// of the results' numbers) into the open pass. mlgvictor_pre_frame (before the frame) plans it from the match's log (nightrec.h): the stage and the
// winners' heights, one step a frame, from the cinematic's end on, so nothing hitches when the results open.
// Presentation only: no sim, snapshot or wire change; the session's World is never touched.
#pragma once
#include "fsession.h"
#include "models.h"
#include "results_pool.h"
#include "uidl.h"

#ifdef __cplusplus
extern "C" {
#endif

// The scene's timing (results ticks, 60 a second). One block: everything the scene, the narrator and the dev captures agree on.
#define MV_LEAD_AT 6u            // the narrator's lead ("This game's winner is") starts with the scene (a little over a second long)
#define MV_JUMP_MIN 120u         // the camera's jump comes no earlier than 2.0 s ...
#define MV_JUMP_MAX 360u         // ... and no later than 6.0 s after the scene starts (and always after the lead has been said)
#define MV_NAME_AFTER 30u        // the name is said, and comes up, this long after the jump (half a second)
#define MV_PUNCH_TICKS 9u        // the jump's punch (the field of view kicks in and settles, the shake dies)
#define MV_FX_TICKS 110u         // the jump's effects last about this long (the rim glow stays at a lower level)

// The marker the scene's night-picture command carries in arg[1] (ui/results_generic.c emits it).
#define MV_MAGIC RESULTS_MLG_VICTOR_MAGIC   // (ui/results_pool.h)

// Whether this results screen is the winner scene (a pure function of the synced state): night, the match ended with the cinematic, and it has a winner.
static inline bool mlgvictor_applies(const FsState *st)
{
    return st->phase == SESSION_RESULTS && st->room.night != 0 && st->cine_end && st->stats.winner < SESSION_MAX_PLAYERS;
}

// Before the frame: the plan (one step a frame) and the winners' models asked for. s: the app's session (NULL: none).
void mlgvictor_pre_frame(Models *m, const FSession *s);
// The scene's night-picture command (MV_MAGIC in arg[1]): the whole frame. false: not ours or not ready (the caller draws what it would).
bool mlgvictor_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
// The results tick of the camera's jump for the match on show, -1 until it is known (the select clip's length is read from the model).
s32 mlgvictor_jump_tick(const FSession *s);
// The plan is done (the dev captures render frames until it is).
bool mlgvictor_ready(const FSession *s);
void mlgvictor_shutdown(void);

#ifdef __cplusplus
}
#endif
