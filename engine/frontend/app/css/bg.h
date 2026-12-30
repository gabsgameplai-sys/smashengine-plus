// bg.h — the procedural Metalheart background the character select sits in front of (ported from
// the former cssmock mockup; presets in data/css/bg, chosen through cssview.h css_bg_set).
//
// The look (the inspiration pieces: Y2K "metalheart" digital art): a focal burst of faceted glossy
// shards and needles around a liquid-metal core, lofted ribbons swooping round it, stacked fractal
// filaments and airbrushed clouds behind, everything zoom-blurred toward the focus, a duotone or
// tritone grade with grain and bloom, and HUD garnish (hairlines, circuit traces, crosshairs, dot
// grids, code text) on top.
//
// The palette is a mapping, not baked into the scene. Every layer renders three quantities: tone
// (0 dark .. 1 light body shade), light (highlights, HDR) and coverage, plus an accent channel. The
// grade maps them: the background gradient where nothing covers it, the ink ramp over the tone, the
// highlight colour over the light. So one scene reads as black/mint or as white/steel-blue with an
// orange accent just by changing presets.
//
// Parameters live in one table (bg_params.c) that drives the presets (text files in data/css/bg/)
// and the developer panel (cssui.cpp). The grid parameters a preset may carry that are synced in the
// engine (cell_aspect, lens_rigid, lens_profile, lens_follow: ui/csslattice.h) are read but not used.
#pragma once
#include "sm_types.h"

typedef struct BgParams {
    // palette
    f32 bg0[3], bg1[3];               // background: at the focus, at the edges
    f32 ink0[3], ink1[3], ink2[3];    // body ramp: dark, mid, light tone
    f32 light[3];                     // highlights
    f32 accent[3];                    // accent ribbons and HUD marks
    f32 hud[3];                       // HUD garnish
    f32 fg[3], paper[3];              // the CSS over it: its lines and type, the player hexagons' fill
    f32 frac_add;                     // the layers over the ground: 0 laid over (a lerp by coverage), 1 added as light
    f32 bd_on;                        // a game backdrop's colour look (backdrop.h BackdropLook; themebd_set_look) over its own picture: 1 on
    f32 bd_base[3], bd_ink[3], bd_gain;   // out = base + ink * clamp(gain * (1 - c)) per channel (gain 1..4)
    // Ultimate's Smash-mode triangles (backdrop_ult_smash.h UltSmashParams; the defaults are the game's own picture). Colours sRGB.
    f32 ut_on;                        // 1: the field and the triangles use the colours below instead of the game's red (or a look's)
    f32 ut_top[3], ut_bot[3];         // the field's gradient, top and bottom
    f32 ut_white[3], ut_black[3];     // the triangles' material: the lit colour (the game's white = red) and the dark one
    f32 ut_bright, ut_alpha;          // the triangles' light gain and opacity gain
    f32 ut_speed, ut_spin, ut_drift;  // time scale, tumble rate, climb rate (x1 = the game's)
    f32 ut_size, ut_density, ut_spread, ut_fov;   // triangle size, share drawn (0..1), vertical spread of the field, camera fov (degrees)
    f32 uc_band;                      // Ultimate's whole select backdrop ("ultimate_css"): 1 the game's mode bar across the top and dark band behind the grid, 0 neither (a theme whose cells have a backing)
    f32 glow_ink;                     // 0: highlights and bloom add light; 1: they lay their colour on like ink (light grounds)
    f32 bg_radius;                    // background gradient radius (screen heights)
    // composition
    f32 focus_x, focus_y;             // focal point, 0..1 of the screen
    f32 cam_dist, fov, sway, spin, speed;
    s32 seed;
    // spikes
    s32 spikes, spike_sides;
    f32 spike_len, spike_len_pow, spike_width, spike_bend, spike_twist, spike_jag, spike_flat;
    f32 fan, fan_tilt, fan_yaw, fan_spread;
    f32 needles, pulse;
    // core
    f32 core_size, core_spikes;
    // material
    f32 tone_base, diffuse, metal, spec, shininess, rim, fog, light_az, light_el, needle_glow;
    // ribbons
    s32 ribbons, strands;
    f32 rib_width, rib_len, rib_radius, rib_twist, rib_curl, rib_height, rib_speed, rib_alpha, rib_edge, rib_accent, rib_tone;
    f32 rib_swoop;                    // share of ribbons that sweep in past the focus and out (the rest orbit it)
    // fractal + airbrush
    s32 frac_layers, flame_seed;      // fractal flame layers (3 flames, bg_flame.c), stacked and airbrushed
    s32 flame_sym, flame_res;         // rotational symmetry (0/1 none), texture size
    f32 frac_amt, frac_light, frac_scale, frac_sharp, frac_speed;
    f32 flame_morph, flame_rate;      // how far and how fast the flames' coefficients drift (0: still)
    f32 frac_zoom;                    // layers zoom in and loop, a fractal tunnel (0: off)
    f32 frac_color, frac_accent;      // the orbit's colour coordinate across the ink ramp / into the accent
    f32 cloud_amt, cloud_scale, cloud_warp, erase;
    // post
    f32 glow, glow_size;              // a soft halo off everything the layers draw, unthresholded; glow_size tilts it to the wider blurs
    f32 zoom_bg, zoom_fg, bloom, bloom_thresh, exposure, grain, vignette, chroma, supersample, layer_res;
    f32 split_amt, split_soft;        // the screen's halves tinted (0: off): the luminance through black -> tint -> white, left and right, a seam soft
    f32 split_left[3], split_right[3];  // by split_soft screen widths each side of the middle (Half n Half's 10_flame_tunnel_halves)
    s32 update_every;                 // redraw the layers, scene and bloom every n-th frame (the grade runs every frame)
    // HUD garnish
    f32 hud_amt, hud_alpha;
    // the CSS grid over it (main.c): travelling waves and a drifting jitter on the cells' vertices
    f32 grid_wave, grid_wavelen, grid_wave_speed, grid_jitter, grid_jitter_scale, grid_jitter_speed;
    f32 grid_bright_amp, grid_bright_push, grid_bright_thresh;
    s32 grid_src;                     // what counts as bright: 0 luminance, 1 contrast against the ground (light grounds)
    f32 cell_aspect;                  // the cells' width over height (1: regular hexagons)
    f32 face_zoom;                    // the cells' portraits: 1 the game's icon framing, up to FACE_ATLAS_ZOOM zoomed out
    // portraits over the background (draw.c), in this order: levels (input black and white points, gamma,
    // then brightness and contrast), a grade onto the palette, a palette duotone that full colour lenses
    // through, an inner shadow (strength, width in px, black to the palette's darkest), and a rim lit by the
    // background behind, over the shadow
    f32 comp_black, comp_white, comp_gamma, comp_bright, comp_contrast;
    f32 comp_grade, comp_duo;
    f32 comp_ishadow, comp_ishadow_size, comp_ishadow_tint;
    f32 comp_rim;
    f32 grid_rigid;                   // 1: cells move as rigid tiles; 0: their edges bend with the field
    s32 lens_rigid;                   // 1: under the lenses too, cells stay hexagons (moved and scaled whole)
    s32 lens_profile;                 // 0 spherical, 1 fisheye
    f32 lens_follow;                  // the lens centre, from the hovered cell (0) towards the cursor (1)
    // PANEL_HEX: each player's hexagon, hung off its 7-cell flower: corner distance in cells, a twist
    // on top of its natural 30 degrees off the cells (degrees), its pop-in time (s)
    f32 panel_size, panel_angle, panel_pop;   // the background's bright parts: more waviness, a push
    // Brawl's character-select backdrop (backdrop.h BackdropBrawl, backdrop_brawl_css.c): the dark look's glow, the ring's speed, the
    // camera, a lift for the glass outlines, and per part (field, discs, solid shapes, glass) a tint, brightness, contrast (0: bd_gain) and opacity
    f32 bb_glow, bb_speed, bb_zoom, bb_pan_x, bb_pan_y, bb_outline;
    f32 bb_field_tint[3], bb_field_mul, bb_field_gain, bb_field_alpha;
    f32 bb_disc_tint[3], bb_disc_mul, bb_disc_gain, bb_disc_alpha;
    f32 bb_solid_tint[3], bb_solid_mul, bb_solid_gain, bb_solid_alpha;
    f32 bb_glass_tint[3], bb_glass_mul, bb_glass_gain, bb_glass_alpha;
    // Brawl's trophy gallery background (trophy_rain:brawl: Final Destination's background, backdrop_stagebg.c): its clock's speed and where it starts
    f32 sb_brawl_speed, sb_brawl_start;   // speed x the stage's 60 Hz clock (0.1: ten times slower); the start in seconds of the stage's own clock
} BgParams;

typedef enum { BP_F, BP_I, BP_C } BgParamType;   // float, int, colour (f32[3])
typedef struct BgParamDef {
    const char *group, *name;
    BgParamType type;
    size_t off;
    f32 lo, hi;
    bool geo;                         // changing it regenerates the geometry
} BgParamDef;

extern const BgParamDef kBgParams[];
extern const s32 kBgParamCount;

void bg_params_default(BgParams *p);
struct BackdropBrawl;
void bg_params_brawl(const BgParams *p, struct BackdropBrawl *out);   // the bb_* fields as Brawl's backdrop settings (backdrop.h)
f32 *bg_param_ptr(BgParams *p, const BgParamDef *d);
const BgParamDef *bg_param_find(const char *name);
bool bg_param_set(BgParams *p, const char *name, const char *value);   // "0.5", "12", "#1a2b3c" or "r g b"
// Presets: bgpresets/<name>.bgp, "name = value" lines. List returns the count (names without extension).
s32 bg_preset_list(char names[][64], s32 max);
bool bg_preset_load(BgParams *p, const char *name);
bool bg_preset_save(const BgParams *p, const char *name);
void bg_randomize(BgParams *p, u32 seed);   // a random look: shapes, not colours

// ---- renderer (bg.c) ----
bool bg_init(void);
// Draws the background into the currently bound framebuffer (fb_w x fb_h), time in seconds.
void bg_render(const BgParams *p, f32 time, u32 fb_w, u32 fb_h, u32 target_fbo);
// The same at `scale` of the size, scaled up into the target (GL; the LOW tier's select screen): bg_render where scale >= 1 or on SDL_GPU.
void bg_render_small(const BgParams *p, f32 time, u32 fb_w, u32 fb_h, u32 target_fbo, f32 scale);
// New flames render on a worker and draw once they're there; sync (screenshot runs): on the spot, in bg_render.
void bg_set_sync(bool on);
void bg_hud(const BgParams *p, f32 time, f32 W, f32 H);   // the garnish, through draw.c (dr_*)
f32 bg_last_ms(void);
// The graded background's luminance at BG_LUM_W x BG_LUM_H (rows top-down), for the grid to react
// to; rendered and read back each frame only while wanted. NULL until the first one.
#define BG_LUM_W 160
#define BG_LUM_H 90
void bg_want_brightness(bool on);
// A brightness map to use instead of the background's (an image background's; NULL: back to the render's).
void bg_brightness_override(const f32 *map);
const f32 *bg_brightness(void);

// ---- geometry (bg_geom.c) ----
typedef struct BgVert {
    f32 pos[3], nrm[3], org[3];
    f32 phase, kind, across, accent;   // kind: 0 shard, 1 needle, 2 core, 3 ribbon
} BgVert;

s32 bg_geom_static(const BgParams *p, BgVert **out);                 // shards, needles, core (malloc'd)
s32 bg_geom_ribbons(const BgParams *p, f32 t, BgVert *out, s32 cap); // this frame's ribbons
s32 bg_geom_ribbon_cap(const BgParams *p);

// ---- fractal flames (bg_flame.c) ----
#define BG_NVAR 11
typedef struct BgXf { f32 c0[6], ph[6], om[6], w, col, var[BG_NVAR]; } BgXf;   // affine a b c d e f, drift phases/rates
typedef struct BgFlame { BgXf xf[4]; s32 n, sym; f32 wsum, cx, cy, span; } BgFlame;
// A usable random flame for this seed (and its framing); false (and an empty flame) if none was found.
bool bg_flame_find(u32 seed, s32 sym, BgFlame *out);
// Its log density and colour (pairs) at size x size, `per_px` orbit points per pixel, the
// coefficients drifted to time t by `amp`. Thread-safe.
void bg_flame_render(const BgFlame *f, f32 t, f32 amp, s32 size, s32 per_px, f32 *out);
