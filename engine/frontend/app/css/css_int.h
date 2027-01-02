// css_int.h — the character select view's internals (cssview.h; ported from the former cssmock mockup's
// mock.h). Local presentation only: the grid here is the synced lattice (ui/csslattice.h) in window
// pixels, extended over the whole window and the flow's torus; nothing here is ever written back.
//
// Pieces: cssview.c (the screen), flow.c (the in/out transition: an incompressible flow on a torus,
// precomputed as a timeline), voronoi.c (the flowing cells), draw.c (triangles, portraits and their
// compositing), text.c (type: stb_truetype over data/fonts), bg*.c (the background, bg.h).
#pragma once
#include "sm_types.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "csslattice.h"
#include "look.h"

#define CSSV_MAXPTS 4096    // lattice points on the torus
#define CSSV_NP 8
#define CSSV_REF_H 1080.0F  // sizes are given in pixels of a 1080-line screen and scaled to the window

enum { TRANS_REWIND, TRANS_SETTLE, TRANS_COUNT };
static inline bool trans_offscreen(s32 t) { return t == TRANS_SETTLE; }
enum { MIX_BANDS_SWIRL, MIX_BANDS, MIX_COLUMNS_SWIRL, MIX_ALL, MIX_SWIRL, MIX_COUNT };

typedef struct Params {
    s32 trans;         // TRANS_*
    s32 mix;           // MIX_*: which flow components run
    f32 flow;          // flow amount over a transition (seconds of the flow at full speed)
    f32 dur;           // transition length, seconds
} Params;

typedef struct Slot {
    f32 x, y;          // home position (px)
    s32 i, j;          // lattice coordinates
    s32 fighter;       // the cell placed here (content cell index), or -1
    s32 lat;           // the synced lattice slot, or -1 (the bleed)
    bool full;         // a roster or flower slot
    s32 owner;         // the player whose flower this slot is in, or -1
    bool reserved;     // ...and that player is joined: the slot holds their hexagon
    s32 band;          // the slices layout: the game whose band of columns it is in (bleed included), -1 none
} Slot;

typedef struct Grid {
    f32 W, H;          // the window (px)
    f32 R, th;         // cell circumradius (px), lattice angle (radians)
    f32 sx, sy;        // the lattice's stretch along its rows and across them
    f32 ox, oy, ax, ay, bx, by;
    f32 X0, Y0, Lx, Ly;          // the torus the flow runs on: the window plus a margin
    f32 k, ux0, uy0;             // UI unit -> px: px = (ui - u0) * k
    s32 n;
    Slot s[CSSV_MAXPTS];
    s32 ncell;
    s32 slot_of[CSS_LAT_CELLS];  // cell -> slot, -1
    s32 flower[CSSV_NP][7];
    u32 joined;
    s32 i0, j0, ni, nj;
    s32 *lut;
} Grid;
s32 grid_at(const Grid *g, s32 i, s32 j);

// ---- flow.c ----
typedef struct Flow {
    s32 n, K;
    f32 *P;
    f32 *uland;
    s32 *home;
    s32 *point_of;
    s32 *fighter_of;
    f32 u_ident;
    f32 build_ms;
    u64 key;           // flow_key of the inputs it was built from: the same again reuses it (flow_build)
} Flow;
void flow_build(Flow *f, const Grid *g, const Params *p);
void flow_free(Flow *f);
void flow_sample(const Flow *f, const Grid *g, f32 u, f32 *xy);

// ---- voronoi.c ----
typedef struct Vor {
    s32 bx, by;
    f32 cw, ch;
    s32 *head, *next;
    s32 cap;
    const f32 *xy;
    s32 n;
    f32 X0, Y0, Lx, Ly;
} Vor;
void vor_build(Vor *v, const f32 *xy, s32 n, f32 X0, f32 Y0, f32 Lx, f32 Ly, f32 R);
void vor_free(Vor *v);
s32 vor_cell(const Vor *v, s32 q, f32 *out, s32 maxv);

// ---- draw.c ----
void dr_init(void);
void dr_begin(f32 W, f32 H);
void dr_poly(const f32 *xy, s32 n, u32 c);
void dr_outline(const f32 *xy, s32 n, f32 t, u32 c);
// The outlines drawn next fade toward their top: transparent down to `cut` of each one's height, then a linear ramp to its colour at the
// bottom (0 none); set back to 0 after.
void dr_outline_fade(f32 cut);
void dr_rect(f32 x, f32 y, f32 w, f32 h, u32 c);
void dr_frame(f32 x, f32 y, f32 w, f32 h, f32 t, u32 c);
void dr_disc(f32 x, f32 y, f32 r, u32 c);
void dr_ring(f32 x, f32 y, f32 r, f32 t, u32 c);
void dr_tri(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, u32 c);
void dr_tri3(f32 x0, f32 y0, u32 c0, f32 x1, f32 y1, u32 c1, f32 x2, f32 y2, u32 c2);   // a colour per corner, blended across
void dr_text(f32 x, f32 y, f32 h, u32 c, const char *s);
void dr_text_c(f32 cx, f32 y, f32 h, u32 c, const char *s);
void dr_flush(void);
// Triangles over the portraits (drawn after them in dr_flush, before the text): a glass sheen on the art.
void dr_tri_over(f32 x0, f32 y0, u32 c0, f32 x1, f32 y1, u32 c1, f32 x2, f32 y2, u32 c2);
enum { DR_FONT_UI, DR_FONT_TITLE };
void dr_font(s32 face);
void dr_font_look(s32 face);   // look.h CSS_LOOK_FONT_*: the body face, the title's, Rajdhani, Orbitron or Rajdhani Bold
// The text drawn from here on blends this way (look.h CSS_LOOK_BLEND_*) until the next call; dr_flush keeps the order.
void dr_text_blend(s32 mode);
f32 dr_text_w(f32 h, const char *s);
void dr_text_rot(f32 x, f32 y, f32 h, u32 c, const char *s, f32 ang);
void dr_figure(f32 cx, f32 top, f32 h, u32 c, u32 variant);   // placeholder fighter silhouette
// Portraits: any texture the app has (models.h ModelsTex: a 2D image or a layer of a texture array),
// drawn as a w x h rect centred on (cx, cy), upright, clipped to the convex polygon xy (n points),
// composited onto the palette (DrComposite). premul: the texture holds premultiplied colour.
// tex: a GL texture name, or (gpu backend) an SDL_GPUTexture pointer, both held in a uintptr_t.
typedef struct DrTex { uintptr_t tex; bool array, premul; f32 layer; f32 uv[4]; } DrTex;
void dr_portrait(const DrTex *t, const f32 *xy, s32 n, f32 cx, f32 cy, f32 w, f32 h, f32 alpha, f32 colour);
// The portraits drawn from now on have open edges (false: the default): their polygon's edges take no inner shadow nor rim (a piece of a
// picture beside another, a cell's pop-out round its hexagon); the figure's own silhouette still does.
void dr_portrait_open(bool on);
// The portraits drawn from now on are a pop-out's shadow (open edges too): their picture's alpha blurred and dropped (DrComposite.shadow_*) in the
// shadow colour, `alpha` its strength; the pieces are cut as the picture's own would be.
void dr_portrait_shadow(bool on);
void dr_portrait_rot(const DrTex *t, const f32 *xy, s32 n, f32 cx, f32 cy, f32 w, f32 h, f32 ca, f32 sa, f32 alpha, f32 colour);   // turned: its width along (ca, sa)
typedef struct DrComposite {
    f32 rim, grade, duo;
    f32 black, white, gamma, bright, contrast;
    f32 ishadow, ishadow_size, ishadow_tint;
    f32 dark[3], mid[3], bright_col[3];
    f32 ishadow_col[3];            // the inner shadow's colour (the look's; by default the palette's darkest, = dark)
    f32 shadow_size, shadow_dx, shadow_dy, shadow_col[3], rim_px, rim_col[4];   // the pop-out shadow (dr_portrait_shadow): blur and drop in px, its colour
} DrComposite;
void dr_composite(const DrComposite *c);
void dr_composite_get(DrComposite *c);
void dr_capture_backdrop(u32 src_fbo, s32 W, s32 H);
// The names' cut-out bands: the background as it is (call right after it is drawn, before the cells; false: it can't be had), then quads
// (convex) that show it again over everything drawn so far, between dr_cutout_begin and _end. alpha: how much of the cell they cut.
bool dr_capture_bg_full(u32 src_fbo, s32 W, s32 H);
bool dr_bg_full_ready(void);
void dr_bg_full_drop(void);
void dr_cutout_begin(void);
void dr_cutout_quad(const f32 *xy, s32 n, f32 alpha);
void dr_cutout_end(void);
// The cell windows (theme.toml `cell_window`): a second backdrop drawn alone and captured whole (SDL_GPU only; false: can't be had), then convex
// polygons that show it, anti-aliased at their edges, over everything drawn so far, between dr_window_begin and _end.
bool dr_capture_window(u32 src_fbo, s32 W, s32 H);
bool dr_window_ready(void);
void dr_window_drop(void);
void dr_window_begin(void);
void dr_window_poly(const f32 *xy, s32 n, f32 alpha);
void dr_window_end(void);
// The blend batch: dr_tri and dr_tri3 between dr_blend_begin and _end (nothing else) are blended onto what is drawn so far by `mode`
// (look.h CSS_ROSTER_BM_*), each corner's alpha the mix: the roster region's blend modes. Normal (0) is the plain triangles as always.
// Modes past normal need SDL_GPU (a copy of the canvas); the GL backend, or a copy that can't be had, draws them as normal.
void dr_blend_begin(s32 mode);
void dr_blend_end(void);
// A picture (t, 2D: not an array's layer) over the rect x, y, w, h, tinted c (its colour x the picture's, its alpha x the picture's), blended by
// `mode` (CSS_ROSTER_BM_* past normal) onto what is drawn so far: the series emblem's blend. False: it can't be (the GL backend, normal, a
// texture array): the caller draws it plainly.
bool dr_blend_image(const DrTex *t, f32 x, f32 y, f32 w, f32 h, u32 c, s32 mode);
void dr_set_target(u32 fbo);   // the framebuffer the view draws into (restored after its passes)

// ---- text.c ----
bool tx_init(void);
bool tx_ready(void);
void tx_font(s32 face);
void tx_body(s32 which);   // the UI face: 0 Rajdhani, 1 Orbitron
f32 tx_width(f32 h, const char *s);
void tx_text(f32 x, f32 y, f32 h, u32 col, const char *s);
void tx_text_rot(f32 x, f32 y, f32 h, u32 col, const char *s, f32 ang);
void tx_face(s32 look_font);   // look.h CSS_LOOK_FONT_*
void tx_blend(s32 mode);       // look.h CSS_LOOK_BLEND_*: the quads from here on
void tx_flush(f32 W, f32 H);
void tx_text_face(s32 face, f32 x, f32 y, f32 h, u32 col, const char *s);   // face 0 the body (Orbitron), 1 Michroma, 2 Orbitron, 3 Rajdhani Bold (uitext.c)
void tx_text_face_rot(s32 face, f32 x, f32 y, f32 h, u32 col, const char *s, f32 ang);   // turned `ang` radians about (x, y)
void tx_text_face_sx(s32 face, f32 x, f32 y, f32 h, u32 col, const char *s, f32 sx);   // squeezed to `sx` of its width (level)
// The meme face's index for tx_text_face* / tx_measure (the MLG cinematic's words): the system's Impact where it has one (*system true), else the shipped
// Anton (OFL), else Rajdhani Bold. Loaded on the first call (tx_init first).
s32 tx_impact_face(bool *system);
f32 tx_measure(s32 face, f32 h, const char *s);

static inline u32 rgba(u32 r, u32 g, u32 b, u32 a) { return r | (g << 8) | (b << 16) | (a << 24); }
static inline u32 hexc(u32 rgb, u32 a) { return rgba((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, a); }
u32 mixc(u32 a, u32 b, f32 t);
u32 with_alpha(u32 c, f32 a);
u32 hsv(f32 h, f32 s, f32 v, u32 a);

// The view's local style knobs: CssStyle (look.h, which the look's tile and name keys default to).
extern CssStyle g_css_style;
