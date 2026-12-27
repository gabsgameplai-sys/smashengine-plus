// resactor.h — the results screen's winner, run by its game's real fighter code and FULLY CONTROLLABLE (FRONTEND §3.10 "The victory screen").
//
// While the results are up, the WINNER's fighter lives in a small Sim of its own: one fighter of its game, on a flat stage with a very long floor
// (no ledges, blast zones far outside, KO'd by nothing: World.rules.lap), standing in its game's Wait after a silent pre-roll. Each results tick the
// winner's own synced pad frame (the winner's port; a human still in the room; neutral while the theme popup is open and on system frames;
// START never reaches the fighter, it leaves the screen) is stepped through the real fighter code: walking, jumping, attacks, smashes, specials,
// shield, dodges, grabs, crouching, taunts, everything the game's fighter does from the pad, and the sound events its scripts make leave
// through the session's event sink (keyed by the session tick, so the audio's rollback queue confirms or cancels them as it does a match's).
// Visual effects and articles (projectiles, items) are not drawn on the results screen: the effect adapters belong to the match scene and are gone.
// A taunt is uninterruptible in the games; here (GameModule.results_cancel, the sandbox-only special case in each game's code) it is left on the
// player's next input beyond the taunt: any button, a stick or trigger past its deadzone, or a new D-pad press (another taunt), through the game's
// own status change to Wait, its sounds and effects cut off; the action then reads from the pad the same tick.
//
// SYNC. Presentation only: the actor is context (never snapshotted, never hashed). It is a function of the synced pad frames the session steps with, so
// every peer and spectator that has the same frames shows the same fighter. A netplay peer steps predicted frames and re-steps when a correction
// arrives: the actor keeps a ring of its own state (RA_RING ticks, the World's used extent) taken before each tick, a rollback or resimulation that
// re-enters a results tick restores that tick's state and steps on with the corrected frames (events re-emitted under the same session tick,
// which the audio queue de-duplicates). A tick the ring no longer holds, a load into the results, or a late joiner / catching-up spectator starts a
// FRESH actor: idle, on the current tick (what the winner did before is not known). Until a prediction is confirmed peers may show different
// moves; that is presentation, nothing synced.
//
// The camera (rescam.h) is part of the actor: advanced per tick from the same pad (a boost to the fighter's profile on input, then a linger).
// The renderer (models.c res_actor_scene) draws the actor's World with the games' own fighter draws, the camera centred on the fighter; without
// an actor (no assets, a fighter the game can't spawn) the box falls back to the posed bake.
#pragma once
#include "fsession.h"
#include "rescam.h"

#define RA_RING 32          // ticks of the actor's own state kept for rollbacks (the session's prediction window is 8)
#define RA_STICK_DEAD 24    // a stick past this (of 127) is input; triggers past RA_TRIGGER_DEAD (of 255)
#define RA_TRIGGER_DEAD 40

struct ResActor;
typedef struct ResActor ResActor;

// --- the core: no FSession (tests use it directly) ------------------------------------------------------------------------------
// A winner of mgame/kind at `port` on `as`'s flat copy (the original stage replaced by a very long floor), silently
// pre-rolled to standing. NULL if its game can't spawn it. `as` must outlive it.
ResActor *resactor_new(const MatchAssets *as, s32 mgame, s32 kind, s32 port);
void resactor_destroy(ResActor *a);
// Results tick t with the winner's pad, the session tick `world_tick` the events carry, the sink (NULL: silent). The first tick sets where it is; a tick
// that isn't the one after the last restores the ring's state for t (a rollback) or, with no state for it, returns false (the caller starts a fresh one).
bool resactor_tick(ResActor *a, u32 t, const SmPad *pad, u32 world_tick, const SimEventSink *sink);
const Sim *resactor_core_sim(const ResActor *a);
bool resactor_core_flat(const ResActor *a);   // the flat stage is in use (false: it fell back to the match's own stage)
u64 resactor_core_hash(const ResActor *a);    // the World's checksum plus the camera and pad memory: two actors fed alike have the same hash
// Whether a pad is input for the camera and the taunt cancel: a button (not START), the D-pad, a stick or trigger past its deadzone.
bool resactor_pad_active(const SmPad *p);

// --- the session's: one actor for the winner of the results on screen --------------------------------------------------------------
// One results tick (st.timer): the winner's pad from `in` (the frames results_step got), step the actor. Does nothing (and frees any actor) when there is no
// winner. A rebuilt actor (new match, a tick the ring lacks) is silent until this tick.
void resactor_step(FSession *s, const PadFrame *in);
// Forget it (a new match, the select screen).
void resactor_free(FSession *s);
// The actor's Sim for the draw (NULL: none): *port the winner's port. Its World is its game's own, standing on the flat stage; the Sim's assets are the flat copy of the match's.
const Sim *resactor_sim(const FSession *s, s32 *port);
// The camera yaw (degrees) and the actor's serial (a counter that changes when the actor is rebuilt: the renderer's framing restarts on it). False: no actor.
bool resactor_camera(const FSession *s, f32 *yaw_deg, u32 *serial);

// The flat copy of a match's assets (the stage replaced by one very long floor; resactor.c flat_stage) and its release, shared with the live results path
// (reslive.h: the handoff swaps the match's World onto it). NULL: can't.
MatchAssets *resactor_make_flat(const MatchAssets *as);
void resactor_free_flat(MatchAssets *as);
// The winner's pad for a results tick (see winner_pad): the synced frame without START; false and neutral when the winner can't act.
bool resactor_winner_pad(const FSession *s, const PadFrame *in, SmPad *out);
