// lytplay.h — plays an Ultimate 2D layout (ult_layout.h: BFLYT / BFLAN / BNTX in a layout.arc of the user's data.arc)
// through the mesh pass, so it draws on either graphics backend. Any of Ultimate's UI layouts made of pictures can be
// played with it: the match's signs (readygo_ult.c), and later menus.
//
// Render thread, the mesh pass up. Presentation only: a pure function of the animation frames it is given.
#pragma once
#include "sm_types.h"
#include "ult_layout.h"

typedef struct LytPlay LytPlay;

// Load layout.arc at `arc_path` (a data.arc path, read through the open Ultimate data), its layout blyt/<name>.bflyt and
// the animations anim/<name>_<anims[k]>.bflan (every one must be there), and upload it. clip: names of panes whose
// rectangle cuts their subtree (a game's own mask panes; NULL-terminated, may be NULL). NULL with err on failure.
LytPlay *lytplay_load(const char *arc_path, const char *name, const char *const *anims, u32 nanim, const char *const *clip,
                      char *err, size_t errlen);
// The same from an archive already in memory (the tools; the bytes are not kept).
LytPlay *lytplay_load_mem(const u8 *arc, u32 n, const char *label, const char *name, const char *const *anims, u32 nanim,
                          const char *const *clip, char *err, size_t errlen);
void lytplay_destroy(LytPlay *p);
const UlLayout *lytplay_layout(const LytPlay *p);
const UlAnim *lytplay_anim(const LytPlay *p, u32 k);

// One animation at a frame.
typedef struct LytFrame { u32 anim; f32 frame; } LytFrame;
// Draw the subtree of pane `root` (-1: the whole layout) with the animations applied over the layout's own values in
// order, the layout's screen (UlLayout.w x h) fitted to the viewport's height and centred (GL pixels, bottom-left
// origin). Draws nothing hidden.
void lytplay_draw(LytPlay *p, s32 root, const LytFrame *f, u32 nf, s32 x, s32 y, s32 w, s32 h);

// ---- pictures the game's code fills in, and layouts placed by the caller (the HUD's panels, hudgame_ult.c) ----

// Textures the layout doesn't hold, which the game's code puts on its "set_rep_*" pictures at run time (a fighter's
// portrait, its stock icon): each named image is decoded by `decode` (straight sRGB RGBA, rows top first) and becomes a
// model texture, which an edit (LytEdit) points a material at through lytplay_extra (UlMatState.pattern / pattern_of).
typedef struct LytExtra {
    const char *const *names;
    u32 n;
    bool (*decode)(void *user, const char *name, RmImage *out);
    void *user;
} LytExtra;
// lytplay_load_mem with extra textures (NULL: none).
LytPlay *lytplay_load_mem_ex(const u8 *arc, u32 n, const char *label, const char *name, const char *const *anims, u32 nanim,
                             const char *const *clip, const LytExtra *extra, char *err, size_t errlen);
// A track-less animation whose texture names are the extras', in their order (NULL when loaded without).
const UlAnim *lytplay_extra(const LytPlay *p);
// Changes the caller makes to the animated state before it's drawn (values the game's code sets: a colour, a shake).
typedef void (*LytEdit)(void *user, const UlLayout *l, UlState *s);
// Where the layout's screen goes: its centre at (cx, cy) viewport pixels from the viewport's bottom-left corner, `scale`
// viewport pixels per layout pixel.
typedef struct LytPlace { f32 cx, cy, scale; } LytPlace;
// lytplay_draw placed by the caller and edited after the animations (edit may be NULL).
void lytplay_draw_place(LytPlay *p, s32 root, const LytFrame *f, u32 nf, LytEdit edit, void *user, const LytPlace *pl, s32 x,
                        s32 y, s32 w, s32 h);
// A text pane reached in the draw (the pictures before it in the layout's order drawn, those after it not yet): the caller draws
// its string (lyttext.h) into the current viewport, gw x gh pixels. (x, y): the pane's translate point in pixels from the
// viewport's bottom-left; sx, sy: pixels a pane pixel; alpha: its alpha (0..1, with its ancestors'); s: the animated state.
typedef void (*LytTextFn)(void *user, const UlLayout *l, const UlState *s, s32 pane, f32 x, f32 y, f32 sx, f32 sy, f32 alpha, s32 gw,
                          s32 gh);
// Every layout drawn from now on faded to `a` (0..1; its text panes' alpha too): the match HUD's fade (hudgame_present_faded). 1 resets.
void lytplay_set_opacity(f32 a);
// lytplay_draw_place with the text panes handed to `text` in their order.
void lytplay_draw_place_text(LytPlay *p, s32 root, const LytFrame *f, u32 nf, LytEdit edit, void *user, LytTextFn text, void *tuser,
                             const LytPlace *pl, s32 x, s32 y, s32 w, s32 h);

// ---- after a draw: where its panes went (a text pane's string is the caller's to draw: lytplay draws pictures) ----
// Pane `pane` of the last draw: its translate point at (x, y) viewport pixels from the viewport's bottom-left, its world
// scale (sx, sy: viewport pixels a pane pixel), its alpha (0..1, with its ancestors'); false when it was hidden (or never drawn).
bool lytplay_pane_last(const LytPlay *p, s32 pane, f32 *x, f32 *y, f32 *sx, f32 *sy, f32 *alpha);
// The box of the last draw's shown pictures (x0, y0, x1, y1: viewport pixels from the viewport's bottom-left, unclipped);
// false before a draw or when it showed none.
bool lytplay_last_bounds(const LytPlay *p, f32 out[4]);
