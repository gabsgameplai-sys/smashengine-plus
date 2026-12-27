// stagemod.h — a weird theme's stage changes (theme.toml [stage_mod]; data/themes/README.md "Weird themes"): the match scene's
// look under the theme, drawn over the stage, the fighters and their effects before the HUD. Presentation only: nothing here
// reaches the sim, the session or netplay, and each machine draws its own playing theme's (as the suits and the glasses).
//
//   tint, tint_amount   a colour laid over the scene (source-alpha over: amount 0 none, 1 the colour alone)
//   light               the scene's brightness: below 1 a black veil of 1 - light, above 1 white added
//   vignette            the edges darkened toward black (0 none, 1 black corners), an ellipse clear in the middle
//   hide = ["stage"]    the stage and its background left out (models_set_stage_hidden: the fighters alone)
//   rim = "#rrggbb"     the silhouette's rim and glow colour (default a cold white-blue)
//   silhouette = true   the stage drawn from its collision as a flat dark shape with a bright rim on its upper edges (implies the stage left out)
//   glass = 0..1        how much of the background shows through that shape (default 0: solid)
//
// The hook is deliberately a screen-space grade (every game's stage draws through its own path; one pass over the picture
// covers them all). Per-part changes inside a stage (a layer's own colour, one model hidden) would be a per-game hook in
// models.c: not built.
#pragma once
#include <stdbool.h>

#include "sm_types.h"
#include "theme.h"

typedef struct World World;

// Draw the grade into the current viewport (clip space; a render pass open: tri2d.h). Nothing when m is NULL, off or neutral.
void stagemod_draw(const ThemeStageMod *m, f32 aspect);
// Whether the theme leaves the stage out.
bool stagemod_hides_stage(const ThemeStageMod *m);
// Whether it draws anything (a tint, a light other than 1 or a vignette).
bool stagemod_visible(const ThemeStageMod *m);
// Whether the theme draws the stage as a silhouette (stagemod_silhouette_draw; implies the stage's models are left out).
bool stagemod_silhouette(const ThemeStageMod *m);
// Draw the stage's collision as a flat near-black silhouette with a bright rim along its floors' upper edges, over what is behind
// and before the fighters. `vp` the game camera's world -> clip (NULL: the fixed camera, clip = (world - cc) / ch, as ddraw_flush);
// `m` the theme's [stage_mod] (its `rim` colour; NULL: the default). `stage_scale` takes the stage's units to canonical ones. A render pass open (tri2d.h).
void stagemod_silhouette_draw(const World *w, const ThemeStageMod *m, f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch);
// The same slabs bursting into flat-shaded rainbow faces from the world point `ko`, t seconds into the burst (a pure function of t; the MLG final blow's KO).
void stagemod_burst_draw(const World *w, f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch, Vec2 ko, f32 t, u32 key);   // key: the match's number (the slabs are read once per key)

// Flat shapes in the stage's units through the same camera as the silhouette (the SIMPLE graphics' stage, simplegfx.h): begin, any
// number of quads (a b c d in order round it, a colour at each corner, straight alpha, source-alpha over; clipped at the camera's near
// side), end. Batched: one draw per few thousand vertices. A render pass open (tri2d.h).
typedef struct Stage Stage;
void stagemod_flat_begin(f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch);
void stagemod_flat_quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4]);
void stagemod_flat_end(void);
// The height of the ceiling just under (x, y) among the stage's lines (the underside of the floor at y), or -1e30 when there is none.
f32 stagemod_ceiling_under(const Stage *st, f32 x, f32 y);
