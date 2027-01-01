// effects.h — the frontend's visual effects (engine/fx/vfx.h, FRONTEND §3.3, §3.5): the session's
// cosmetic events through the rollback queue into each game's effect adapter, stepped on the display
// clock and drawn after the match's opaque scene (engine/render/vfx_gl.h).
//
//   - The session's presentation hooks (FSessionPresent, slot FSESSION_PRESENT_VISUAL) feed the
//     queue: a predicted tick's effect shows at once, a resimulation that repeats it confirms it
//     (it runs on, not restarted), one that doesn't cancels it (a fast fade).
//   - Each rendered frame (app_effects_draw, from render()): the adapters for the match (Melee's while
//     a Melee stage is up), finalization up to `final_tick`, one display-clock step per session tick
//     shown since the last frame, then the draw with the match camera.
// Presentation only: never in a snapshot, never hashed; the session runs the same bytes without it.
#pragma once
#include "camera.h"
#include "fsession.h"
#include "vfx.h"

typedef struct AppEffects AppEffects;

// GL must be current.
AppEffects *app_effects_create(void);
void app_effects_destroy(AppEffects *fx);
// Attach to the session and step the display clock up to its tick (the ticks since the last call),
// building or dropping the match's adapters as its phase says. Called by app_effects_draw; a caller
// that runs ticks without rendering (a screenshot's unpaced run) calls it after each tick.
void app_effects_tick(AppEffects *fx, FSession *s, u64 final_tick);
// Dev checks ($SM_PAUSE_PROBE, tools/test_app_pause_fx.py): the match's effects as a fixed camera would draw them now, hashed (every
// vertex's place, texture coordinates and colours, every op's kind), with the draw list's sizes and the effects layer's counts (VfxStats:
// steps, display ticks held). False outside a match. Builds a draw list (no GPU call); doesn't step anything.
typedef struct AppEffectsProbe { u64 hash, steps, held; u32 nv, nop, live; } AppEffectsProbe;
bool app_effects_probe(AppEffects *fx, FSession *s, AppEffectsProbe *out);
// False while some of the match's adapters wait for their game's importer lock (built by a later app_effects_tick; main.c's
// match_ready holds LOADING for them). True with no match yet.
bool app_effects_match_ready(const AppEffects *fx);
// app_effects_tick, then the match's effects with its camera: the scene's own (scene_view/scene_proj,
// models_scene_camera: the matrices the models drew with, so the depth test agrees), else the game's
// (`persp`, Melee's match camera) or the debug camera's framing (cam_center/cam_half in canonical
// units, unit_scale the stage game's), as models.c frames the match. `fighter_lights` (VFX_LIGHT_GAMES entries by
// GameId, or NULL): the lights each game's fighters drew with (models_fighter_lights), for the models a game draws
// in its fighter's pass.
struct MeshView;
void app_effects_draw(AppEffects *fx, FSession *s, u64 final_tick, const f32 *scene_view, const f32 *scene_proj,
                      const CameraPersp *persp, Vec2 cam_center, Vec2 cam_half, f32 unit_scale, u32 fb_w, u32 fb_h,
                      const struct MeshView *const *fighter_lights);
// The results' live winner's effects (reslive.h) into its box: see effects.c. `view` / `proj` the box camera (GL matrices) in the eye space the models use,
// `w` x `h` the box's size in pixels; the models' viewport and scissor must be set (mesh_viewport) and the pass open. Does nothing outside a live results screen.
void app_effects_draw_box(AppEffects *fx, FSession *s, u64 final_tick, const f32 view[16], const f32 proj[16], u32 w, u32 h);
// Whether a match's own stage effects are left out (the theme's silhouette stage: its ambient effects would draw over the theme's background), asked
// by the session when its adapters are built. Only the stage's: the fighters', items' and hits' are untouched. NULL: never.
void app_effects_set_stage_hidden_fn(bool (*fn)(const FSession *s));
// The importer its Ultimate effect models load on (importer.h; NULL, the default: they load in the step that first asks, the tools'
// and the screenshot runs' way). With one, the step never imports a model: the adapter's packages' model folders are queued at the build
// (LOADING waits for them, up to a bound) and handed over as they finish; a handle whose model isn't there yet plays its emitters only.
struct Importer;
void app_effects_set_importer(AppEffects *fx, struct Importer *imp);
// Fighter entity `entity`'s colour overlay on the display clock (VfxGame.overlay: Melee's ColAnim), for
// models_set_overlay_source (`user` the AppEffects). False: none.
struct MeshOverlay;
bool app_effects_overlay(void *user, const World *w, s32 entity, struct MeshOverlay *out);
// A theme's [chaos] look (mlgchaos.h), set each frame before the match draws: its strengths (0 off), `gate` (a cutscene: nothing new,
// nothing drawn) and the frame's fraction to the next tick. The hits are gathered by the effects' step hook; the fighters' rainbow comes
// through app_effects_overlay (MeshOverlay.hue).
void app_effects_set_chaos(AppEffects *fx, f32 shake, f32 hue, f32 blasts, bool gate, f32 alpha);
// The chaos camera over `cp` (the stage's units; unit_scale canonical per stage unit). False: nothing added.
bool app_effects_chaos_camera(AppEffects *fx, const FSession *s, f32 alpha, f32 unit_scale, CameraPersp *cp);
// SSB64: the skeleton model fighter entity `entity`'s colour animation shows (the electric shock's), 0 none (models_set_skeleton_source).
u32 app_effects_skeleton_id(void *user, const World *w, s32 entity);
// Fighter entity `entity`'s model offset on the display clock (VfxGame.body_shake: a Brawl victim's hit shake), for
// models_set_shake_source. False: none.
bool app_effects_body_shake(void *user, const World *w, s32 entity, f32 out[3]);
// The stage game's camera shake on the display clock (VfxGame.camera_shake: SSB64's efManagerQuake effects), as an
// offset of the camera's look-at point in that game's own units, for `dist_ref` the camera's distance in them.
// Presentation only (never in a World). False: none now.
bool app_effects_camera_shake(AppEffects *fx, const FSession *s, f32 dist_ref, f32 out[2]);
// The camera a fighter's move plays in place of the match camera (VfxGame.camera_motion: Ultimate's motion cameras), in the stage game's units:
// eye, look-at point, vertical field of view in degrees. Presentation only. False: none now.
bool app_effects_camera_motion(AppEffects *fx, const FSession *s, f32 eye[3], f32 at[3], f32 *fovy_deg);
// The stage game's raw quake offset (VfxGame.camera_quake: Melee's, which its camera turns into a translation by its depth and
// field of view). Presentation only. False: none now.
bool app_effects_camera_quake(AppEffects *fx, const FSession *s, f32 out[2]);
