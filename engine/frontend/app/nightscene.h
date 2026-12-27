// nightscene.h — the night victory screen's EXPERIMENTAL scenes version (FRONTEND §3.10 "The night victory screen: scenes"), one of its
// variations (nightvar.h): instead of the 4:3 picture, the screen plays up to four short scenes of the match again, each the inputs around one
// of the match's busiest moments (any fighter's hits, KO or not; main.c vs_scenes_plan), on the match's own stage, from a camera that tracks a fighter (turned to its right, tilted), with
// one of the night pool's images thrown onto the stage by projectors (squares with parallel rays, half spheres shooting rays at their
// centre, or lenses), the fighters left as they are: the night picture inverted (there the image is behind the fighters' chrome).
//
// How (the victory studio's match only: it keeps the snapshot and every pad, main.c vs_*):
//   - PLAN: after the studio's first replay main.c vs_scenes_plan scores the hits; nightscene_plan gets its windows (World ticks: a lead before
//     the hit, a tail after). The second replay passes through fsession's pad tap (fsession_set_pad_tap): at a window's first tick the
//     Sim is saved, then every step's pads (the CPUs' too) and victory-lap flag, and the tracked fighters' body centres (the camera's path).
//   - PLAY: in the night results the scene on show is a Sim of its own (the saved state, the match's own assets) stepped with the kept
//     pads up to the scene tick the results tick maps to (a slow-motion stretch around the hit; going back reloads). It is drawn three
//     times into targets (nightscene_pre_frame, before the frame): the scene, the stage's eye positions alone, the fighters' alone; the
//     screen's command (UI_MODEL_NIGHT_PICTURE, the whole screen) composites them on the GPU: where the stage shows (not behind a fighter,
//     not past the reach), each projector's ray gives the image's colour, weighted by how squarely the surface faces it.
//   - No sound and no effects in the scenes (the scene Sim's events go nowhere). Presentation only: nothing here reaches a session.
#pragma once
#include "fsession.h"
#include "models.h"
#include "uidl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NS_MAX_SCENES 4
#define NS_MAX_PROJ 5

enum { NS_TRACK_ATTACKER, NS_TRACK_VICTIM, NS_TRACK_BOTH, NS_TRACKS };
enum { NS_SHAPE_SQUARE, NS_SHAPE_DOME, NS_SHAPE_LENS, NS_SHAPES };
enum { NS_BLEND_ALBEDO, NS_BLEND_LIGHT, NS_BLEND_MULTIPLY, NS_BLENDS };
// CHROME: a mirror of an environment (the pool image as a lat-long map, or a procedural studio gradient) indexed by the reflected view
// vector, no image plane; BRUSHED: brushed metal, an anisotropic highlight along a direction in the stage's plane with the environment
// smeared along it. Both keep the BUMP's soft-edge modes (the stage's normals are softened the same way).
// (GOLD..HOLO, 2026-11-21: experiments in the composite, nightscene.c fx_mat: gold, a chrome tinted and a touch rough; IRID, an oil-slick
// thin film over a mirror; GLASS, dark tinted glass, the environment refracted, a Fresnel reflection on top; TOON, the stage's own colours
// cel-banded with ink at its edges; HOLO, a hologram: dark, cyan rim light, a world grid and scanlines)
enum { NS_MAT_BUMP, NS_MAT_PROJ, NS_MAT_CHROME, NS_MAT_BRUSHED, NS_MAT_GOLD, NS_MAT_IRID, NS_MAT_GLASS, NS_MAT_TOON, NS_MAT_HOLO, NS_MATS };
enum { NS_ENV_POOL, NS_ENV_STUDIO, NS_ENVS };
// BUMP: how the stage's hard edges are softened (each a step past the one before): NONE; BEVEL, the normals (and the bump's
// slope) averaged over a disc, creases rounded; FROST, plus the image blurred where the normals disagree (the creases go milky); FEATHER,
// plus the silhouette faded into what is behind it, both ways; PILLOW, plus the normals bent outward near the silhouette (rounded glass
// rims)
enum { NS_SOFT_NONE, NS_SOFT_BEVEL, NS_SOFT_FROST, NS_SOFT_FEATHER, NS_SOFT_PILLOW, NS_SOFTS };

typedef struct NsConfig {
    // the scenes
    s32 lead, tail;     // World ticks of a scene before and after its hit
    f32 slowmo;         // the speed over the hit (1: none)
    // the camera
    s32 track;          // NS_TRACK_*
    f32 yaw;            // degrees the camera is turned to the fighter's right (0: the games' side view)
    f32 tilt;           // degrees it is tilted (-: from above, looking down at the fighter, the default -12; +: from below, looking up)
    f32 dist, fovy;     // its distance (canonical units) and field of view (degrees)
    bool vary;          // each scene its own camera (a preset picked from the match's seed, never the one before: low hero, high, wide, close
                        // on the victim, side on, worm's eye; the cutout's presets); off: every scene the camera above
    // the stage's look: NS_MAT_BUMP, the night picture's bump-reflect material (its saved look, nightpic_bump) on the stage, looking into an
    // image plane set in the world behind the action (big enough for the whole camera move, so the image travels across the screen with
    // the camera); NS_MAT_PROJ, the projectors below
    s32 mat;            // the material on show (the pick's result, nightscene_pick_mat: written each frame)
    u32 mat_mask;       // the materials the pick draws from (a bit per NS_MAT_*): one per match, deterministic from the match's seed
    f32 chrome_tint[3], chrome_rough, chrome_warp;   // CHROME: the metal's colour, the environment's blur (0..1), how far the stage's bumps bend the mirror
    s32 chrome_env;                                  // NS_ENV_*
    f32 brush_tint[3], brush_rough, brush_angle, brush_env;   // BRUSHED: colour, highlight width (0..1), the grain's direction (degrees from horizontal), the environment's share
    s32 brush_env_src;                               // NS_ENV_*
    f32 plane_depth;    // BUMP: the plane's distance behind the action, in stage half-widths
    f32 plane_margin;   // BUMP: extra size past what the camera ever sees (a fraction)
    f32 bump_scale;     // BUMP: x the look's displacement (its normal push and bump)
    bool behind;        // BUMP: the plane shows where nothing of the stage or the fighters is (the sky)
    s32 soft;           // BUMP: NS_SOFT_*
    f32 soft_r;         // BUMP: its disc's radius (pixels of a 720-high frame)
    // the projectors
    bool proj;
    s32 shape;          // NS_SHAPE_*
    s32 count;          // 1..NS_MAX_PROJ, on an arc around the stage's front
    f32 spread;         // degrees: the arc
    f32 elev;           // degrees above the stage's middle
    f32 pdist;          // their distance, in stage half-widths
    f32 size;           // the image on the stage: square, its width in stage widths; dome, the share of the half sphere it covers; lens, x 60 degrees
    f32 strength;       // 0..1
    s32 blend;          // NS_BLEND_*
    f32 shade;          // ALBEDO: how much of the stage's own light and shade is kept (0: the flat image)
    f32 facing;         // how sharply a surface goes to the projector facing it (an exponent)
    f32 falloff;        // the ray's angle darkens it (0: not at all, 1: N.L)
    f32 reach;          // stage half-widths from its middle: farther isn't lit (the backdrop)
    bool tile;          // the image repeats past its frame (every surface covered) instead of stopping at its edge
} NsConfig;

NsConfig *nightscene_config(void);   // the studio edits it (the defaults until then)
void nightscene_defaults(NsConfig *c);
// The material this match shows: SM_NS_MAT=<bump|proj|chrome|brushed> forces one, else drawn from mat_mask by the seed and match count.
s32 nightscene_pick_mat(const FSession *s);
extern const char *const kNsMatNames[NS_MATS];

typedef struct NsWindow {
    u32 start, hit, end;   // World ticks: the first step kept, the hit's impact, one past the last step
    u32 key;               // the gallery's record tick (its image's pick, nightpool.h)
    u8 attacker, victim;
    bool kill;
} NsWindow;
// A landed hit (the studio's replay scan, or the live match's log: nightrec.h): its first and last landed ticks (a multi-hit's hits on one
// victim close together are one), attacker, victim, whether it KO'd, the victim's damage over it.
typedef struct NsHit { u32 first, before; u8 a, v; bool kill; f32 dmg; } NsHit;
// The scenes' windows among hits (up to NS_MAX_SCENES, into out; returns how many): each hit anchors a candidate scored over the hits
// around it (the damage, a flurry, a trade, a KO); the deciding KO last, the rest the best scores spaced apart; in the match's order.
// w0: the first World tick there is (a window starts after it); decided: the decision's tick (a window ends with the victory lap).
s32 nightscene_choose(const NsHit *h, u32 nh, u32 w0, u32 decided, NsWindow *out);
// The scenes to record (n 0: none, the recording stops); what was kept goes. A replay's steps through the pad tap (nightscene_tap) record
// them, or nightscene_take fills one from a match log.
void nightscene_plan(const NsWindow *w, s32 n);
// The pad tap's scene recording (nightrec.c owns the tap and calls this first).
void nightscene_tap(const FSession *s, const Sim *sim, const SmPad *pads, s32 n);
// Scene i (planned) from a log: the Sim state at World tick snap_tick (sim_save bytes, the match's assets and entity cap) stepped with the
// logged pads and lap flags (index: World tick - log_t0) to the window's start, then through it (its body centres). False: the log
// doesn't cover it.
// pct (optional): the logged percents, checked against the replay's at the window's end (logged).
bool nightscene_take(s32 i, const void *snap, u32 snap_tick, s32 cap, const MatchAssets *as, const SmPad (*pads)[SESSION_MAX_PLAYERS], const u8 *lap,
                     const f32 (*pct)[SESSION_MAX_PLAYERS], u32 log_t0, u32 log_n);
// The same for windows chosen elsewhere (the near-miss variation's, nightmiss.h): src NS_SRC_NEARMISS shows them for NV_NEARMISS instead of the
// scenes, over slowmo (> 0: in place of the config's). nightscene_plan is NS_SRC_SCENES.
enum { NS_SRC_SCENES, NS_SRC_NEARMISS };
void nightscene_plan_src(const NsWindow *w, s32 n, s32 src, f32 slowmo);
s32 nightscene_source(void);   // NS_SRC_* of the scenes planned now
s32 nightscene_planned(void);
bool nightscene_window(s32 i, NsWindow *out);   // planned scene i's window
// How many scenes are whole (recorded to their end).
s32 nightscene_ready(void);
// (the projectors' `proj` / `strength` also switch and fade the BUMP material)
// The night results show the scenes (the config on, a scene recorded): results_generic draws the whole screen for them.
bool nightscene_active(const FSession *s);

void nightscene_pre_frame(Models *m, const FSession *s);
// The window's size (pixels), before nightscene_pre_frame: the wire look's targets and camera take its shape (it fills the window, not the 4:3 frame).
void nightscene_set_view(u32 w, u32 h);
f32 nightscene_view_aspect(void);   // the window's shape as last set (16:9 before the first)
// This frame's scene is drawn (its targets ready): the night picture's command goes to nightscene_draw.
bool nightscene_showing(void);
// UI_MODEL_NIGHT_PICTURE while showing (the app's night picture hook hands it over).
void nightscene_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h);
void nightscene_shutdown(void);

#ifdef __cplusplus
}
#endif
