// mlgchaos.h — a theme's hectic, edited look in the match (theme.toml [chaos]: the MLG theme's; research/ui/mlg_theme.md "Chaos"):
//   - the camera: a constant hand-held wobble, hard kicks on hits scaled by the hit's strength (bigger on a KO), and a snap zoom
//     toward a big hit that eases back (mlgchaos_camera, over whatever camera framed the match);
//   - the hit fighter's colours cycle through the rainbow for a while after each hit, longer and faster for a strong one, fading out
//     (mlgchaos_hue: the model pass's overlay hue, mesh.h MeshOverlay.hue);
//   - a big effect of the attacker's game (its own explosions, flashes and KO bursts, from its effect data, up to three at once) at each hit's contact point,
//     pushed back behind the fighters, sized by the hit (mlgchaos_derive: spawned through that game's effect adapter like the
//     game's own effects, so a rolled-back hit's goes with it), at most a few at once.
// Presentation only: never in a World, a snapshot or the netplay wire; the session runs the same bytes without it.
//
// The hits come from the sound pack's detector (packtrig.h: the step's hit log, its knockback as a share of what would KO, the KOs),
// run on the World after each step (effects.c's step hook) and kept in a ring keyed by the World's tick: a resimulated tick rewrites
// its entry, so the drawn picture is always that of the ticks the World went through. Each drawn effect is then a function of the
// World's tick on display (plus the frame's fraction), never of a clock: a pause holds it, a replay draws it the same.
#pragma once
#include "camera.h"
#include "packtrig.h"
#include "sm_world.h"
#include "vfx.h"

#define MLGCHAOS_RING 256          // ticks of hits kept (> the longest rainbow, ~2.5 s, and the prediction window)
#define MLGCHAOS_PER_TICK 6

typedef struct MlgChaosHit {
    s8 victim, attacker;           // entity indices (-1 none)
    u8 ko;                         // a KO (the victim lost a stock), not a hit
    u8 game;                       // the effect's game (the attacker's; the victim's when there's none)
    u8 blast;                      // its blast was spawned (the cap counts these)
    u8 _pad[3];
    f32 x, y;                      // canonical units (the stage game's units x its unit scale)
    f32 k;                         // strength: 0 (a tap) .. 1 (KO knockback) .. 1.5
    u32 seed;                      // its draws (direction of the kick, the hue's phase)
} MlgChaosHit;

typedef struct MlgChaosSlot {
    u32 tick;
    u8 valid, n;
    u8 _pad[2];
    MlgChaosHit h[MLGCHAOS_PER_TICK];
} MlgChaosSlot;

typedef struct MlgChaos {
    PackTrig trig;
    MlgChaosSlot ring[MLGCHAOS_RING];
    f32 shake, hue, blasts;        // the theme's strengths (0 off); all 0: nothing happens
    bool gate;                     // a cutscene holds the picture (the MLG cinematic): nothing new spawns, nothing is drawn
} MlgChaos;

void mlgchaos_reset(MlgChaos *c);
// From the step hook, after world `w`'s step of session tick `tick` (before the effects queue settles it): records its hits and, when
// blasts are on, emits each hit's effect event into `v` for the attacker's game's adapter (games with an adapter: `have_games`,
// a bit per GameId).
void mlgchaos_derive(MlgChaos *c, Vfx *v, const World *w, u64 tick, u32 have_games);

// The camera of the frame over `cp` (the stage's units; `unit_scale` canonical per stage unit), at World tick w->tick + alpha (0..1).
// False: nothing to add (off, gated, no match).
bool mlgchaos_camera(const MlgChaos *c, const World *w, f32 alpha, f32 unit_scale, CameraPersp *cp);
// Entity `entity`'s rainbow now: out[0] the hue's angle (radians), out[1] its amount (0..1). False: none.
bool mlgchaos_hue(const MlgChaos *c, const World *w, s32 entity, f32 alpha, f32 out[2]);
// The effects a hit of strength k of game g spawns (tests, logs): their names ("ssb64 SparkleWhiteMultiExplode x1.60 +SparkleWhiteDead x3.30"), NULL: none.
const char *mlgchaos_blast_name(u8 game, f32 k, char *buf, u32 n);
