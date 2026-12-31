// ult_vfx.h — Smash Ultimate's effects drawn from the game's own effect packages (ult_eff.h) over the shared
// effects layer (engine/fx/vfx.h). Presentation only: nothing here reads or writes sim state beyond the World on
// display, and the sim's bytes are the same with or without it.
//
// What starts an effect (SimEvent.game = SM_GAME_ULTIMATE):
//   - the house's derived events for Ultimate fighters (vfx_house.h VFXH_EV_*, redirected to this adapter with
//     VfxHouseSetup.redirect): a hit's spark (ef_common's sys_hit_* by element and strength), shield hits, landing
//     and dash dust, KO blasts: the effect a hit or a transition asks for is the game's own set, played here;
//   - UVFX_EV_EFFECT: a fighter's effect script command (EFFECT, EFFECT_FOLLOW, ...), derived by ult_vfx_derive from
//     the fighter's motion and frame.
// An effect is the package's emitter set under the handle's name: each emitter spawns its particles (billboards drawn
// with the package's textures, colours and scale curves), see ult_vfx.c for what is read and what is guessed
// (claims ult.eff.*, divergence ult.vfx.partial).
#pragma once
#include <stdio.h>

#include "vfx.h"
#include "vfx_house.h"

typedef struct UltVfx UltVfx;

typedef struct UltVfxSetup {
    const char *fighters[8];   // the match's Ultimate fighters' folder names ("mario"); their ef_<name>.eff are loaded
    u32 nfighters;
    const char *stage;         // the match's Ultimate stage by the importer's id ("end"): its own effect package is loaded (stage_ambient), NULL none
    signed char port_costume[8];   // each port's costume slot (c00 = 0; zero-initialised: the default costume): the effects some fighters pick by costume
} UltVfxSetup;

typedef struct UltVfxStats {
    u32 spawned, started, unknown, cancelled, peak_particles;
    f32 load_ms;
} UltVfxStats;

enum { UVFX_EV_EFFECT = 0x7E40 };   // args: package (0 common, k a fighter), handle hash40 low 32 bits, pos xyz, scale, rot xyz, ...

// NULL when the game's data isn't there.
UltVfx *ult_vfx_create(const UltVfxSetup *st, const VfxGpu *gpu);
VfxGame ult_vfx_game(UltVfx *u);
UltVfxStats ult_vfx_stats(const UltVfx *u);

struct Entity;
// VfxHouseSetup.native for Ultimate's hits (the collision attr and sound level the HIT event carries).
void ult_vfx_hit_native(const struct Entity *atk, s32 hitbox, u32 out[2]);
// VfxHouseSetup.ghost: a weapon's hit read back from the hit log after the weapon despawned (ult_hit.h ULT_EV_GHOST_*).
bool ult_vfx_hit_ghost(const HitEvent *he, Vec3 *centre, f32 *radius, u32 native[2]);
bool ult_vfx_hit_ghost_prev(const HitEvent *he, Vec3 *prev);
// VfxHouseSetup.hit_rot: the game's frame for the hit's effect (ult_hitdir.c, claim ult.vfx.hit-dir).
f32 ult_vfx_hit_side(const World *w, const HitEvent *he, const struct Entity *atk, const struct Entity *vic, Vec2 launch);
bool ult_vfx_hit_rot(const World *w, const HitEvent *he, const struct Entity *atk, const struct Entity *vic, Vec3 contact, Vec2 launch, f32 out[3]);
// Sets Ultimate's part of a house setup (the app and ultimatesim use the same): the hooks above and which derived events this adapter plays.
void ult_vfx_house_setup(VfxHouseSetup *hs);

// After each step of session tick `tick` (the World right after it), before vfx_step_end: the fighters' effect-script commands this tick's motion
// frames passed become UVFX_EV_EFFECT events. And after a snapshot load whose next tick is `next_tick`.
// The stage's colour correction of the frame about to be drawn (linear rgb, NULL none): the stage's effect sets take it as their colour
// (claim ult.vfx.fd-set-colour). Presentation only; set by the stage's draw.
void ult_vfx_set_stage_tint(const f32 *rgb);
bool ult_vfx_stage_tint(f32 out[3]);   // the correction set for this frame (false, out untouched: none)
// PT1230b ULT-SEPH (claim ult.vfx.screen-fill): the screen kinds' fills at World w's tick (Sephiroth's Gigaflare, the critical hit's cut-in, the parry): the factor the
// models of each layer take in the frame (mul[0] the stage and its background, mul[1] the fighters; 1 none), and whether the stage's background is hidden behind a
// background effect. Read from the last presenter stepped with a World. False: no fill.
typedef struct UltVfxScreen { f32 mul[2][3]; bool bg_hide, on; } UltVfxScreen;
bool ult_vfx_screen(const World *w, UltVfxScreen *out);
void ult_vfx_derive(UltVfx *u, Vfx *v, const World *w, u64 tick);
void ult_vfx_loaded(UltVfx *u, const World *w, u64 next_tick);

// Tools only (smfuzz's effect oracles): every running instance, its effect's name, the fighter it belongs to (-1 none), its age
// and the frame it is over (display frames), whether it follows a bone. Read only. Returns the count.
u32 ult_vfx_each_live(const UltVfx *u, void (*fn)(void *user, const char *name, s32 ent, u32 age, u32 end, bool follow), void *user);

// Effects on the joints of a motion-follow article (Simon's whip): ult_vfx_models.h ult_vfx_set_art_joint_fn.

// Tools (the asset browser's effect replay, research/assets.md): handle `handle` of the stage package ult_vfx_create loaded (UltVfxSetup.stage: a
// stage folder works too), drawn `frame` frames after it started, as the stage's standing sets are (stage units, at each effect locator of the stage
// that plays it, else at the origin); `model` (column-major 4x4, may be NULL) moves it (translation) and scales it (its x axis' length). False when the
// package has no such handle.
bool ult_vfx_replay_stage(UltVfx *u, const char *handle, f32 frame, const f32 *model, const VfxView *view, VfxDrawList *dl);
// Tools (the asset browser's replay of the other packages' handles): handle `handle` of package `pkg` ("common", a fighter's folder "mario", or
// "<kind>/<owner>" for effect/<kind>/<owner>/ef_<owner>.eff: "system/item", "assist/ashley", "boss/masterhand"), loaded on first use (a few kept, the
// oldest the replay loaded dropped), drawn `frame` frames after it was asked for as a placed-once request of size 1 with no owner, facing right, at
// `model`'s translation (column-major 4x4, may be NULL; its x axis' length scales it): its emitter set and its group's sets. *end (may be NULL): the
// frame it is over (its longest emitter, as a match's instance ends). False when the package or the handle is missing, or it has no emitter set.
bool ult_vfx_replay(UltVfx *u, const char *pkg, const char *handle, f32 frame, const f32 *model, const VfxView *view, VfxDrawList *dl, u32 *end);
// --- a posed fighter with no World (the select screen's live model, a baked portrait: app/vicfx_ult.c) ----------------------------------------------
// The puppet: owner ULT_VFX_PUPPET, whose joints are the matrices given (the model's bones, in the sim's frame: the fighter at the origin facing right,
// the game's units), drawn by the same spawn / step / draw as a match's fighter with the World NULL (VfxGame.step / draw with w NULL). Its effect
// script's commands go through the match's own scan and request (scan_script, emit_script_cmds, spawn_script). Presentation only.
#define ULT_VFX_PUPPET 0
struct Mat43;
typedef struct UltVfxPuppet {
    s32 kind;                 // the fighter kind (kUltKindNames): its package is loaded on first use
    s32 costume;              // its costume slot (the *_WORK effects)
    u32 nbones;
    const u64 *hash;          // [nbones] each bone's hash40 (UltModelBone.hash)
    const struct Mat43 *bone; // [nbones] its world matrix
    f32 origin[3];            // where the game's "top" (the placement the ground effects take) lies from the body's origin, in the sim's frame: the demo pose took the root motion out
} UltVfxPuppet;
// The puppet's pose now (before each ult_vfx_puppet_script and step); NULL: off. False when its fighter's package can't be loaded (ef_common's still play).
bool ult_vfx_puppet(UltVfx *u, const UltVfxPuppet *p);
// Script `sc`'s effect commands with time in (lo, hi] requested on the puppet, as a match's fighter's are; crc != 0: only the nth (0 first) of the
// commands with that call (the CRC-32 of "macros::EFFECT" ...) over the whole script, whatever its time. Returns the commands requested.
struct Script;
u32 ult_vfx_puppet_script(UltVfx *u, const struct Script *sc, f32 lo, f32 hi, u32 crc, u32 nth);
// The puppet's motion changed (its status, for the effects bound to it: an endless emitter stops); reset: every effect and trail off, the random
// streams at their start.
void ult_vfx_puppet_change(UltVfx *u);
void ult_vfx_puppet_reset(UltVfx *u);

// Effect models loaded off the main thread (the app's effects layer, app/effects.c). A handle's model folder is imported on its first use
// (ult_effmodel_load: an ultx run and an import, 160-700 ms in the step that asked: the victory screen's and a match's first Plasma
// Whip's long frames). With deferral on, the step never imports: the folder is listed as wanted and the handle plays its emitters until
// the app hands the model over; deferral's start lists every model folder the loaded packages' handles name, so the app loads them all
// while LOADING runs. Presentation only, as the rest of the effects.
#define ULT_VFX_DIR 160
void ult_vfx_models_defer(UltVfx *u, bool on);
// The folders wanted and not yet listed (each once): returns how many were written to dirs (cap at most).
u32 ult_vfx_models_wanted(UltVfx *u, char (*dirs)[ULT_VFX_DIR], u32 cap);
// Hand a wanted folder's model over (loaded elsewhere with ult_effmodel_load): moved in, *em zeroed; NULL: it can't be loaded (its
// handles play without it, its joints read as a skeleton-only folder's). A folder not wanted: false, *em untouched.
struct UltEffModel;
bool ult_vfx_model_put(UltVfx *u, const char *dir, struct UltEffModel *em);
// Before the adapter goes: its loaded models moved out to fn (which owns *em after the call), so another adapter of the same folders
// (the victory screen's) takes them without loading again.
void ult_vfx_models_take(UltVfx *u, void (*fn)(void *user, const char *dir, struct UltEffModel *em), void *user);

// Tools only (ultimatesim --fx-live): with no GPU (VfxGpu.model_create NULL) the effect models still add their model ops to the draw list, so a headless
// list counts them; such a list must never be drawn. Off by default.
void ult_vfx_set_count_models(UltVfx *u, bool on);
// Logging only (ultimatesim --fx-out): every effect this adapter starts or stops, one JSON line on `f` (NULL: off).
void ult_vfx_set_life_log(UltVfx *u, FILE *f);
