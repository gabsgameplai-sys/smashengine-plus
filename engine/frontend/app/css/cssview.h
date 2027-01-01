// cssview.h — the character select as the app draws it (FRONTEND §3.13; the former cssmock mockup's look):
// the background (bg.h presets), the angled hex lattice bleeding past the edges and waving where the
// background is bright, the players' hexagons, free cursors with their magnifiers, the composited
// portraits, and the in/out flow transition.
//
// Local presentation only. It reads the session (FsState.menus, the content and its lattice,
// ui/csslattice.h) and never writes it; every animation runs on the render clock. What decides the
// match (cursors, joins, picks, costumes, games, locks, the lenses' geometry that says what a cursor
// points at) is the synced CSS (ui/css.c); the view eases towards it. Without GL (or when init fails)
// the app keeps drawing the synced fallback draw list.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

// The live model's draw area in a player's box in the wings (FRONTEND §3.13 "The wings' standing fighters"; models.h
// models_css_sequence_area): its viewport grown by this many frames (the frame square's side) on each side, so a limb, a weapon or an
// effect reaching past the frame shows instead of being cut for a moment. The baked still keeps the square (it holds only what the
// bake captured). The pose studio's player preview draws the same.
#define CSS_LIVE_MARGIN 0.5F

#ifdef __cplusplus
extern "C" {
#endif

struct FSession;
struct Models;

bool cssview_init(void);
void cssview_shutdown(void);
// Once a frame, before the session's draw list: draws the character select (or its out transition,
// which outlives the phase by about a second) into the bound framebuffer and returns true; the app then
// skips the session's draw list. False: nothing drawn (another screen, or no view).
bool cssview_frame(const struct FSession *s, struct Models *m, u32 fb_w, u32 fb_h);
// The theme's background alone (whatever the select screen draws under its grid: preset, image, video, the Flag backdrop), covering the
// bound framebuffer: the victory screen's ground (main.c draws it under the results' draw list). False: no view (nothing drawn).
bool cssview_backdrop(u32 fb_w, u32 fb_h);

// The background (ui/css_bg.h, the API UI themes call: css_bg_set, css_bg_set_image, css_bg_current):
// implemented here. A theme's preset names map onto data/css/bg presets ("default" 10_flame_tunnel,
// "rainbow", "night" 10_flame_tunnel_violet, "sunset" 10_flame_tunnel_sky_dawn, "grid"); any other name is
// a preset in data/css/bg or a path to a .bgp file, an unknown one the default. An image (PNG or JPEG)
// replaces the procedural background (covering the window; the grid's waves read its brightness); NULL
// returns to the preset. Both apply from the next frame. css_bg_get: the preset in use; css_bg_list:
// the presets in data/css/bg, sorted, returns the count. css_bg_try: css_bg_set, false (nothing changes)
// when the preset can't be read.
#include "css_bg.h"
bool css_bg_try(const char *preset);
const char *css_bg_get(void);
s32 css_bg_list(char names[][64], s32 max);

// Per-theme look and style (FRONTEND 3.13 "Per-theme look"): the active theme's folder (css_theme_look_set, from the theme player; "" none)
// may hold look.toml and style.txt whose keys replace the global ones while it is active. The panel's reads and saves:
const char *cssview_theme_name(void);
const char *cssview_theme_dir(void);
bool cssview_theme_look_marked(s32 k);    // the theme's saved overrides name look key k / style key i
bool cssview_theme_style_marked(s32 i);
bool cssview_theme_look_differs(s32 k);   // the effective value differs from the global one (saved or being edited)
bool cssview_theme_style_differs(s32 i);
s32 cssview_style_key_index(const f32 *field);   // a field of g_css_style -> its key index
// Every theme-derived value the view holds (the background asked for and loaded with its palette's hash, the game backdrop, the Flag
// backdrop, the cell windows, the disco box, the train scale, the theme look, the look's and style's hashes, the Random button's art) as
// one line: the theme-switch test (tools/test_app_theme_switch.py) compares it with a fresh start on the same theme.
void cssview_theme_state(char *out, size_t n);
bool cssview_theme_save(s32 which, char *err, size_t en);    // the keys that differ from the global files -> the theme's folder
bool cssview_save_global(s32 which, char *err, size_t en);   // the edits since applied/saved -> data/css/look.toml / style.txt (all themes)
void cssview_theme_reset(s32 which);              // the theme's override files removed, the global values back
void cssview_theme_reload(void);

// The developer panel (every background and grid parameter, presets, the transition): drawn inside
// the app's ImGui frame (imgui_ui.cpp, from the F3 inspector's "CSS panel" toggle). C++ side only.
void cssview_imgui_panel(bool *open);
// The panel's contents alone, inside the caller's ImGui window (the pose studio's layout lab).
void cssview_imgui_body(void);

// The stage select's backdrop: while the phase is STAGE the view keeps drawing, the grid emptied as the out transition leaves it, and
// returns true; the app then draws the stage select's own list over it (cssview_behind_stage, with its background left out), sliding
// its sides in. cssview_progress: where the in / out flow is (1 the select screen, 0 the empty grid): the stage comes in as it
// nears 0.
bool cssview_behind_stage(void);
// The stage select's pop-in and -out over the grid (2026-12-20, FRONTEND §3.12 "The tabs"): `dl` (the list without its own background)
// drawn as a picture on a TV switching on: squeezed to `sy` of the screen's height about its middle (an overshoot past 1 is fine) and seen
// through the bad-signal look at `amount` (tvfx.h, the character select's TV's own). Call after cssview_frame, in place of drawing the
// list. SDL_GPU only: false (nothing drawn) on GL; the caller then draws the list plainly.
struct UiDrawList;
bool cssview_tv_layer(const struct UiDrawList *dl, f32 sy, f32 amount, u32 fb_w, u32 fb_h);
// The same per tile (2026-12-20, FRONTEND §3.12 "The pop-in"): `dl` the tiles alone; n tiles, rect[4k..4k+3] the k-th's x0, y0, x1, y1 in
// framebuffer pixels (y down), each squeezed to sy[k] of its height about its middle through its own signal at amount[k]. SDL_GPU only: false
// (nothing drawn) on GL.
bool cssview_tv_tiles(const struct UiDrawList *dl, const f32 *rect, const f32 *sy, const f32 *amount, s32 n, u32 fb_w, u32 fb_h);
// The grid stays behind the loading screen too (phase LOADING), and after the match starts. cssview_stencil (the app's, before each frame's
// cssview_frame): the hex stencil between two layers. `top` (a draw list, drawn into the view over the grid; may be empty) has hexagonal
// holes punched in it, a wave left to right, as t in [0, 1] goes up; what shows through is `below` drawn over the grid, or, with `below`
// NULL, whatever the screen holds under the view (the match). t < 0: off. SDL_GPU only (on GL the view is gone at once).
struct UiDrawList;
// The select screen appearing over whatever the screen holds (the main menu, the victory screen; the app draws that first): cssview_appear(t),
// t in [0, 1] (the app's, each frame; < 0 off): the select screen plays its flow-in as usual, but each hexagon is stenciled in through a hole
// that shrinks away (the screen under shows through): the characters' first, left to right, the empty ones a tenth of a second behind. SDL_GPU only.
void cssview_appear(f32 t);
void cssview_frame_split(char *out, size_t n);   // the last cssview_frame's CPU ms by part (parts under 0.5 ms left out), for the log
bool cssview_prewarm(const char *theme_bg);   // the next room's background made ahead (the shell's idle frames); true when ready
void cssview_leave(void);   // a room was closed: the next one starts from the empty grid (the app's session_stop)
f32 cssview_in_seconds(void);   // the select screen's flow-in, seconds: cssview_appear's t runs over it
void cssview_stencil(const struct UiDrawList *top, const struct UiDrawList *below, f32 t);
f32 cssview_progress(void);

// Screenshot runs: transitions jump to their end (no render clock between ticks), or, with u in [0, 1],
// the in transition is held at that point of its timeline (u < 0: off).
void cssview_set_instant(bool on);
void cssview_hold(f32 u);

// The portraits (cells and hexagons): the games' official art or the baked ones (bakedart.h PORTRAIT_STYLE_*), a
// fighter without a bake keeping its official art; the baked ones' light (bakeport.h BAKE_LIGHT_*). Local only.
void cssview_set_portrait_style(s32 style, s32 light);
// The WEEB TRASH pictures (weebart.h) the player boxes showed in the last frame drawn (each once): up to max, how many. The app turns them into attribution cards.
struct WeebArt;
s32 cssview_art_shown(const struct WeebArt **out, s32 max);

// Frame timing of the last frames (ms, smoothed): the whole view and the background alone.
void cssview_timing(f32 *view_ms, f32 *bg_ms);

// The look (css/look.h; FRONTEND §3.13 "The look studio"): read from the look file at init (default
// <data>/css/look.toml; --look FILE sets another before init), or set by the look studio. cssview_resolved_look: every
// key as this frame's background and style resolve it (what the screen draws with).
struct CssLook;
void cssview_set_look_path(const char *path);
const char *cssview_look_path(void);
// The look file read now (its [game.*] tables are the match renderer's too: meshlook.h game_look_current); later calls
// read it on first use.
void cssview_look_init(void);
void cssview_set_look(const struct CssLook *l);
void cssview_get_look(struct CssLook *l);
void cssview_resolved_look(struct CssLook *out);
// Transitions jump to their end (the look studio); the lenses and the rest still animate.
void cssview_set_settle(bool on);
// The LOW quality tier's lighter select and stage screens (perfgov.h PerfKnobs.menu_lite): no pop-out shadows, a cheaper preset backdrop.
void cssview_set_lite(bool on);
void cssview_set_names(bool on);   // the character names on the grid's cells (default off)
// The train layout's figures at their true relative sizes (theme.toml train_scale = "relative", --css-train-rel): the
// relative-scale bakes (bakedart_full_rel) at one scale for the whole screen, not each fitted to its row's height.
void cssview_set_train_rel(bool on);
bool cssview_names(void);
// A background preset now (not from the next frame, as css_bg_try): the look studio's picker. False: unreadable.
bool cssview_load_preset(const char *name);

// The look studio's lineup (stage 1): rows of cells (one row per game) over the background, each drawn as the grid
// draws a cell (art = 0) or as the bake's full portrait with alpha (art = 1). Draws into the bound framebuffer.
#define CSSV_LINEUP_ROWS 8
#define CSSV_LINEUP_COLS 12
enum { CSSV_BACK_PRESET, CSSV_BACK_GREY, CSSV_BACK_BLACK, CSSV_BACK_CHECKER };
typedef struct CssLineup {
    const struct SessionContent *content;
    s32 rows;
    s32 game[CSSV_LINEUP_ROWS];                  // ManifestGame per row (its label and slice colour)
    s32 cell[CSSV_LINEUP_ROWS][CSSV_LINEUP_COLS];   // content cells, -1 none
    s32 art;                                     // 0 the cell (hexagon, the grid's composite), 1 the full portrait
    bool full_graded;                            // art 1: graded as the cells are (else plain, as the player's hexagon)
    s32 backdrop;                                // CSSV_BACK_*
    f32 grey;                                    // CSSV_BACK_GREY's value (0..1)
    bool portraits;                              // false: the backdrop alone
    f32 colour;                                  // the cells' duotone way out (0 at rest, 1 hovered / selected)
    f32 size;                                    // x the tiles' size (1: fit the area)
    f32 area[4];                                 // where (px: x, y, w, h); w <= 0: the whole window
    s32 cols;                                    // columns used (0: CSSV_LINEUP_COLS)
    bool no_labels;                              // no game label column (the look studio's in-match strip)
} CssLineup;
bool cssview_lineup_frame(const CssLineup *l, struct Models *m, u32 fb_w, u32 fb_h);
// A GL texture's filtering (the look studio's loupe shows its frame's pixels).
void cssview_texture_nearest(u32 tex);

#ifdef __cplusplus
}
#endif
