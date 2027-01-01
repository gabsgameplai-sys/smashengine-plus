// vfx.h — the presentation's visual effects under rollback (ARCHITECTURE §2.1 rule 3, FRONTEND §3.3):
// the shared, game-agnostic layer. Each game plugs its own effect format in as a VfxGame adapter.
//
// What the sim gives: cosmetic events (sm_sim.h SimEvent) keyed by (tick, entity, seq), emitted by its
// scripts and state code where the game spawns an effect. The sim never reads them back.
// What this layer does with them, mirroring the sound layer (engine/audio/au_fx.h, whose FxQueue it
// uses for the bookkeeping):
//   - an effect a predicted tick emits is spawned at once (VfxGame.spawn) and shown;
//   - a resimulation that emits it again (same key, the same effect: VfxGame.same) confirms it: it keeps
//     running and is not restarted;
//   - a resimulation that doesn't emit it cancels it (VfxGame.cancel): the adapter fades it out fast;
//   - once no rollback can reach its tick it is final (VfxGame.final).
// Effects then live on the display clock: every new session tick shown steps every adapter once
// (VfxGame.step, 60 Hz), and a resimulation never steps them again. An effect spawned for a tick the
// display has already passed (a late hit found by a rollback) is fast-forwarded by its age at spawn,
// so it lines up with the ticks around it.
//
// An adapter owns its instances, particles and GPU resources (through VfxGpu); each frame it draws
// into the shared list (vfx_draw.h), which the renderer draws after the opaque scene.
//
// Presentation state only: never in a World, never hashed, no GPU calls here (the tests drive it
// headless). A session without it runs the same bytes.
#pragma once
#include "au_fx.h"
#include "vfx_draw.h"

#define VFX_GAME_STAGE_UNITS SM_GAME_NONE   // the adapter slot drawn in the stage's units (the house's)
#define VFX_MAX_CATCHUP 8      // frames an effect is fast-forwarded at most (spawn age, display gaps)
#define VFX_MAX_PREROLL 600    // ... and at most for a mixed match's entrance pre-roll (World.countdown_at; once, at the match's start)
#define VFX_HOLD_RING 64       // session ticks vfx_hold remembers (more than VFX_MAX_CATCHUP: a frame's ticks, a rollback's reach)

// A fighter's colour overlay this frame (a flash, a glow: Melee's ColAnim), for the renderer's model pass
// (mesh.h MeshOverlay, the same terms): after the material's colour, c += c * mul * N.L + add * N.L with `dir`
// (world, toward the light), then c = mix(c, col.rgb, col.a). linear >= 1 (Ultimate's colour blend): in linear light, the add on the rim, (1 - |N.V|)^linear (mesh.h).
typedef struct VfxOverlay {
    f32 col[4];
    f32 add[3], mul[3];
    Vec3 dir;
    f32 linear;
} VfxOverlay;

typedef struct VfxGame {
    void *self;
    bool (*want)(void *self, const SimEvent *ev);   // a visual event of this game's
    // Whether a re-emitted event with the same key is the same effect (NULL: kind, game and arguments
    // all equal).
    bool (*same)(void *self, const SimEvent *a, const SimEvent *b);
    // A new event: start its effect. `w` is the World right after the step that emitted it (the tick
    // fi->tick), or NULL; `age` the frames the display clock is past that tick (fast-forward that many,
    // capped at VFX_MAX_CATCHUP). May set fi->user (the adapter's instance handle).
    void (*spawn)(void *self, FxInst *fi, const World *w, u32 age);
    void (*cancel)(void *self, FxInst *fi);         // mispredicted: fade out fast
    void (*final)(void *self, FxInst *fi);          // optional
    // One 60 Hz frame of the display clock. `w` is the World on display (NULL between matches).
    void (*step)(void *self, const World *w);
    // Draw into the list with this camera (`w` as for step). A game's adapter draws in its own game's
    // units: in a mixed match whose stage is another game's, the camera it gets is in those units and
    // vfx_draw scales what it adds into the stage's (sm_units_to_stage), the factor fighters are drawn
    // with. The house's slot (VFX_GAME_STAGE_UNITS) draws in the stage's units as they are.
    void (*draw)(void *self, const World *w, const VfxView *view, VfxDrawList *dl);
    void (*destroy)(void *self);                    // on the render thread (it frees GPU handles)
    u32 (*live)(void *self);                        // optional: live instances (stats)
    // Optional: entity `entity`'s colour overlay on the display clock (`w` the World on display); false: none.
    bool (*overlay)(void *self, const World *w, s32 entity, VfxOverlay *out);
    // Optional: the camera's shake on the display clock, as an offset of the camera's look-at point in this game's own
    // units (x right, y up; added to what the camera frames). `dist_ref` is the camera's distance in those units, for
    // a game that scales its quake by it. False: none now. Presentation only: it never reaches a World.
    bool (*camera_shake)(void *self, const World *w, f32 dist_ref, f32 out[2]);
    // Optional: a camera a fighter's move plays in place of the match camera (Ultimate's motion cameras: a camera animation in the fighter's frame), on the
    // display clock: eye / at / fovy_deg come in as the match camera's view (the eye, a point it looks at, the vertical field of view in degrees, in this
    // game's units) and go out as the view to draw (the move's camera, or the way back from it). False: none now, the match camera's. Presentation only.
    bool (*camera_motion)(void *self, const World *w, f32 eye[3], f32 at[3], f32 *fovy_deg);
    // Optional: the raw offset a game's own camera turns into its quake translation (Melee's Camera_SetQuakeOffset: the
    // quake animation's joint translation, before Camera_ApplyQuake scales it by the camera's depth and field of view).
    // False: none now. Presentation only.
    bool (*camera_quake)(void *self, const World *w, f32 out[2]);
    // Optional: entity `entity`'s model offset on the display clock (a victim's hit shake), in the stage's units as the adapter's game
    // draws them (x right, y up, z toward the camera). False: none. Presentation only.
    bool (*body_shake)(void *self, const World *w, s32 entity, f32 out[3]);
} VfxGame;

typedef struct VfxStats {
    u64 spawned, cancelled, confirmed_again, finals, steps;
    u32 live;                  // the adapters' live instances (their report)
} VfxStats;

typedef struct Vfx {
    FxQueue q;
    VfxGame game[SM_GAME_COUNT];
    const World *world;        // the World the session steps (for spawns); NULL = none
    u64 clock;                 // the display clock: session ticks shown (ticks below it have been stepped)
    bool clock_set;
    VfxDrawList dl;
    u64 steps;
    // The session ticks on which the sim stood still for the pause (vfx_hold): the display clock passes them without stepping
    // the adapters. Keyed by tick, so a resimulated tick writes its slot again.
    u64 hold_tick[VFX_HOLD_RING];
    u8 hold_on[VFX_HOLD_RING];
    u64 held;                  // display ticks passed without a step (stats, tests)
} Vfx;

void vfx_init(Vfx *v);
// Destroy every adapter (render thread) and forget every instance.
void vfx_free(Vfx *v);
// Install a game's adapter (replacing and destroying any previous one for that game).
void vfx_set_game(Vfx *v, GameId g, const VfxGame *game);
// Drop every adapter and instance (a match ended).
void vfx_clear(Vfx *v);
// The World spawns read (the session's, stable while it lives).
static inline void vfx_bind_world(Vfx *v, const World *w) { v->world = w; }

// The session's presentation hooks (FSessionPresent), bracketing each step and each snapshot load.
void vfx_step_begin(Vfx *v, u64 tick);
void vfx_event(Vfx *v, const SimEvent *ev);
void vfx_step_end(Vfx *v, u64 tick);
void vfx_loaded(Vfx *v, u64 next_tick);
// Session tick `tick` held (the match paused: the sim didn't step) or not. The presentation's step_end says so for every tick it
// sees; vfx_frame steps no adapter for a held tick, so an effect stands still through the pause (its emitters emit nothing, its
// particles don't move, its loop doesn't advance) and goes on from the same frame at the resume.
void vfx_hold(Vfx *v, u64 tick, bool held);
bool vfx_held(const Vfx *v, u64 tick);

// Once per rendered frame: `final_tick` as fx_finalize's, `display_tick` the session's tick after its
// last step (the count of ticks on screen; an event of tick T is new while display_tick <= T). Steps
// every adapter once per tick the display
// advanced (at most VFX_MAX_CATCHUP; none backwards, e.g. a local rewind) and not held (vfx_hold), with `w` on display.
void vfx_frame(Vfx *v, u64 display_tick, u64 final_tick, const World *w);
// Build this frame's draw list (v->dl) with the camera, in the stage's units (each adapter's scaled in).
const VfxDrawList *vfx_draw(Vfx *v, const World *w, const VfxView *view);
VfxStats vfx_stats(const Vfx *v);
// Entity `entity`'s colour overlay from its game's adapter (VfxGame.overlay), false: none.
bool vfx_overlay(const Vfx *v, const World *w, s32 entity, VfxOverlay *out);
// The camera shake of game `g`'s adapter (VfxGame.camera_shake), in that game's units; false: none.
bool vfx_camera_shake(const Vfx *v, GameId g, const World *w, f32 dist_ref, f32 out[2]);
// The camera a move of game `g`'s plays (VfxGame.camera_motion); false: none.
bool vfx_camera_motion(const Vfx *v, GameId g, const World *w, f32 eye[3], f32 at[3], f32 *fovy_deg);
// The raw quake offset of game `g`'s adapter (VfxGame.camera_quake); false: none.
bool vfx_camera_quake(const Vfx *v, GameId g, const World *w, f32 out[2]);
// Entity `entity`'s model offset from its game's adapter (VfxGame.body_shake), false: none.
bool vfx_body_shake(const Vfx *v, const World *w, s32 entity, f32 out[3]);
