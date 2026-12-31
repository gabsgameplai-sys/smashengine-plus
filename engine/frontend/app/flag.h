// flag.h — the mockup theme's background: a torn banner drawn as an outline of light (flag.c).
// Every tunable is in FlagParams; flag_defs() describes each one (group, range, where it lives) so the
// debug UI (debug_ui.cpp) and the save file (flag_save / flag_load) walk one table.
#pragma once
#include <stddef.h>

#include "shell_colors.h"
#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlagParams {
    s32 bg_mode;         // (not saved) 0 the torn banner, 1 the shattered disc, 2 the scattered keyboard
    // wind and camera
    f32 wind;            // the wave's clock, 1 = the original speed x0.38 baked in below
    f32 yaw, pitch, zoom, off_x, off_y;
    // cloth
    f32 length, half, taper;
    f32 wave_amp, wave_freq, sway, twist, twist_freq;
    f32 tear;            // scales how far the torn end is eaten back
    // fray: the strands that replace the outline
    s32 edge_strands;    // per side
    s32 weft_strands;    // between them
    f32 fray_start, fray_spread;   // where along the flag edge strands peel off (u), and how widely
    f32 len_min, len_range;        // a strand's length
    f32 edge_inset;      // how far the frayed edges recede
    f32 weave_amp, weave_cross, weave_drift;
    f32 type_weights[4]; // sway, kink, curl, taut: relative odds
    s32 hairs;           // split hairs per strand
    f32 hair_len;
    // light
    f32 brightness, core_w, glow_w, glow_alpha, hair_bright;
    f32 grad_top, grad_bottom, grad_right;   // the backdrop gradient: the strands' blue added at the top, the bottom, and extra along the right edge (0 each: flat)
    bool mouse_on;                      // the cursor's motion acts on the backgrounds
    f32 mouse_radius, mouse_push, mouse_spin;   // reach (720p px); the shove a move gives (world units/s per unit moved); the spin it gives
    f32 mouse_drag, mouse_restore;      // how slowly what it set moving loses speed; the spring that eases the cloth and the disc back
    f32 mouse_cloth, mouse_discpos, mouse_discrot;   // how strongly the cursor moves the cloth; how far it shifts a disc piece; how hard it turns one
    f32 haze, haze_w;                   // the wide faint halo round every line (a fraction of the glow's alpha; times the glow's width)
    f32 white[3], hair_tint[3];
    // insects
    f32 insect_chance, insect_size, insect_speed, insect_flicker;
    f32 insect_duty, insect_dim, insect_soft;       // flicker: the fraction of time lit; how dim it is when off (1 = never off); 0 hard steps .. 1 smooth fades
    f32 insect_twinkle, insect_twrate;              // the fast shimmer on top: its depth (0 = steady) and speed
    f32 insect_halo, insect_core, insect_hot;       // the halo's brightness; the core's size (px); how white the core is
    s32 insect_mode;     // A: 0 insects crawl along the outlines; B: 1 they strike (land, shoot off, and leave a bite that travels)
    f32 strike_period, strike_bite, strike_shot;   // B: seconds between strikes on one outline; how far a bite travels; how far the insect shoots
    s32 motes;
    f32 green[3];
    f32 bg[3];
    s32 seed;
    bool pause;
    // the shattered disc (bg_mode 1)
    f32 disc_yaw, disc_pitch, disc_zoom, disc_x, disc_y;
    s32 disc_cracks, disc_branches;     // jagged cracks from the impact out through the rim (= pieces); hairline fractures off each
    f32 disc_spread, disc_impact, disc_lost;   // the sector the cracks fan over (radians); the impact's distance from the centre; chance a small piece is gone
    f32 disc_epi_x, disc_epi_y;         // the disc's centre, in world units (the screen's top right is about 2.9, 1.6)
    f32 disc_sep, disc_wobble;          // how far the pieces have eased apart; crooked cracks
    f32 disc_scale, disc_wind, disc_wisp, disc_tracks;   // the disc's radius in world units; sway and ripple; ghost strands; the faint data tracks
    f32 disc_hole, disc_eaten, disc_spin, disc_speed;    // the hub ring's radius; outline eaten away; tumble; its own clock
    s32 disc_hairs;                     // split hairs per shard
    // the scattered keyboard (bg_mode 2)
    f32 key_zoom;                                               // the camera's closeness (it looks flat on; every body has its own depth)
    f32 key_unit, key_height, key_taper;                        // one key's width in world units; a cap's height and how much its top narrows
    f32 key_speed, key_spin, key_depth;                         // drift speed; rotation speed; how far apart in depth the bodies sit (more: bigger size differences)
    f32 key_missing, key_wind, key_eaten;                       // keys gone; ripple; outline eaten
    s32 key_hairs;
    // the buttons drawn as wisps (flag_wisps)
    bool btn_wisp;
    f32 btn_fill, btn_jitter, btn_eaten, btn_overshoot, btn_ghosts, btn_insects, btn_width, btn_glow;
    s32 btn_hairs;
    f32 label_alpha;                    // ... and its opacity, 0..1 (1: the palette's dim text colour as is)
    f32 label_size;                     // the faint SMASHENGINE label, top left, in UI units of text height (anchored to the corner)
    f32 btn_shade, btn_shadow;          // the dark backing under a button (opacity) and its soft shadow past the edge (UI units)
    f32 btn_cut;                        // the cut corner: a slope with two vertices in place of a button's bottom right corner, in UI units (0: none)
    s32 btn_style, btn_strands;          // 0 one wandering line, 1 several strands that weave and part at rips
    f32 btn_spread, btn_rip_every, btn_rip_amp, btn_eaten_glow;   // the strands' band (UI units); the spacing and the opening of the rips; the glow left where the outline is eaten
    ShellColors ui;      // the buttons' and strokes' colours (shell_colors.h)
    char font_body[64], font_title[64], font_sub[64], font_text[64];   // files in data/fonts ("" keeps the built-in ones); not in the def table
} FlagParams;

typedef enum FlagKind { FP_FLOAT, FP_INT, FP_BOOL, FP_COLOR, FP_COLOR4 } FlagKind;
typedef struct FlagParamDef {
    const char *group, *name;
    FlagKind kind;
    size_t off;
    f32 lo, hi;
} FlagParamDef;

FlagParams *flag_params(void);
// Re-colour the shell (buttons, strokes, text, panels) and the lights (insects, the line tints) as one monochrome hue:
// hue in degrees, sat a multiplier on the original palette's saturation (1 = the original blue-violet's).
void flag_palette(FlagParams *p, f32 hue, f32 sat);
const FlagParamDef *flag_defs(s32 *n);
void flag_defaults(FlagParams *p);
// The save file: key = value text. flag_save writes flag_path(); flag_load reads it (missing keys keep their value).
const char *flag_path(void);
bool flag_save(void);
bool flag_load(void);   // (bg_mode is neither saved nor read: a line for it in an older file is ignored)

// The background: 90% the banner, 5% the disc, 5% the keyboard, drawn each time the shell opens (never while it is on screen). flag_bg_pick
// maps a random number to the mode (pure). flag_bg_roll sets bg_mode: $SM_FLAG_BG (banner | disc | keys, or 0 | 1 | 2) forces one; else
// the banner when random is false (headless captures, and the shell with no game imported: main.c), else a draw.
s32 flag_bg_pick(u32 r);
void flag_bg_roll(bool random);
s32 flag_bg_mode(void);   // the mode now (0..2)

// Draw the shell's buttons (as it reported them) as wisps over what is already on screen. vis: the UI rectangle visible in the window.
void flag_wisps(const ShellWisp *w, s32 n, f32 t, const f32 vis[4], u32 fb_w, u32 fb_h);

// A polygon's outline (corners x0 y0 x1 y1 .. in UI units, 3..64 of them; state 0 normal, 1 focused, 2 dim) drawn as the buttons' wisps are,
// between begin and end (vis as flag_wisps'). The select screen's hexagons use it in the Flag theme.
void flag_wisp_begin(const f32 vis[4], u32 fb_w, u32 fb_h);
void flag_wisp_poly(const f32 *xy, s32 n, s32 state, u32 id, f32 t);
void flag_wisp_end(void);

bool flag_init(void);
void flag_shutdown(void);
// Draw the banner at time t (seconds) over whatever is in the framebuffer (additive).
// The cursor in clip space (-1..1, y up), whether it is over the window, and the frame time: lines react to its motion.
void flag_mouse(f32 cx, f32 cy, bool present, f32 dt);
// Clears what the mouse (and its collisions) did to the cloth, the disc and the keys: they go back to their own animation.
void flag_reset_sims(void);
void flag_draw(f32 t, u32 fb_w, u32 fb_h);
// The LOW quality tier's lighter shell (perfgov.h PerfKnobs.menu_lite): the background's strands built every other frame, the last
// frame's drawn again between. Off at every other tier and in captures.
void flag_set_lite(bool on);
s32 flag_def_count(const FlagParamDef *d);   // floats in a def (1; a colour 3; type_weights 4)

#ifdef __cplusplus
}
#endif
