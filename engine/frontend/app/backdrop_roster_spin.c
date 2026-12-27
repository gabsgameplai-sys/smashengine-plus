// backdrop_roster_spin.c — a game's fighters as live 3D models, each in its wait motion and turning slowly about its own vertical
// axis, in the game's roster order (backdrop.h "ssb64:roster_spin"; theme.toml `background = "roster_spin:ssb64"`).
//
// The twelve in the game's roster order form one tile (two rows of six), repeated in a grid that covers the screen, the whole grid turned
// a little (rows run diagonally) and drifting slowly along its own rows, as a patterned wallpaper; the fighters stay upright. All at one
// common scale (their real relative sizes, the small ones raised to a floor), tiny, over the game's own menu wallpaper (the theme's old
// background: it shows alone until the models have imported, and under them after) and the wall dimmed a little so the select screen's
// grid on top stays readable. The models are the app's (roster_spin.h): costume 0 of each, posed and lit as the select screen
// does. Each fighter is posed once a frame and drawn once per copy, so a couple of hundred copies cost a couple of hundred draws and
// twelve poses. Each copy turns at its kind's steady rate (one turn in 8 to 12 seconds), the phases staggered per copy so no two are in step.
//
// Development override for captures (a screenshot's clock stands still): SM_ROSTER_TIME (seconds).
//
// Another game's wall is another entry of kWalls (its roster order and its figure call); only SSB64's is built.
// Presentation only: render thread, a current GL context with the mesh pass up.
#include "backdrop.h"
#include "backdrop_mask.h"
#include "roster_spin.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "mesh.h"

#define COLS 6
#define ROWS 2
#define TALLEST 0.050F   // the tallest fighter's height, in the viewport's heights
#define FLOOR 0.7F       // the smallest a fighter is drawn, as a fraction of the reference fighter's height
#define PITCH_X 0.092F   // the grid's spacing along a row and between rows (viewport heights); straight rows and columns
#define PITCH_Y 0.086F
#define ANGLE 20.0F      // the grid's turn (degrees, counter-clockwise)
#define DRIFT 0.010F     // the pattern's slide along its rows (viewport heights per second)
#define MARGIN 0.05F     // a copy is drawn while its centre is within this of the screen
#define MAX_COPIES ROSTER_SPIN_MAX_PLACES   // per fighter
#define DIM 0.30F        // the whole wall's darkening (black at this opacity), so the select screen's grid on top reads

// The grid mask's look (backdrop_mask.h): the fighters behind the select screen's cells sink into the stone wallpaper (its mean colour).
static const BgMaskStyle kMask = { 0.55F, 0.7F, 0.70F, 0.85F, { 0.13F, 0.13F, 0.15F }, { 0.13F, 0.13F, 0.15F } };

typedef struct Wall {
    const char *id;
    s32 game;
    const char *wallpaper;                // the backdrop drawn behind (the game's own)
    s32 kind[ROWS][COLS];                 // the game's fighter numbers in the order they stand
    int ref_r, ref_c;                     // the fighter the size floor is a fraction of (Mario)
} Wall;

// SSB64 in the game's own roster order (ref: ssb64 src/mn/mnplayers/mnplayersvs.c, the select screen's portraits); the fighter numbers are
// nFTKind's: Mario 0, Fox 1, Donkey Kong 2, Samus 3, Luigi 4, Link 5, Yoshi 6, Captain Falcon 7, Kirby 8, Pikachu 9, Jigglypuff 10, Ness 11.
static const Wall kWalls[] = {
    { "ssb64:roster_spin", MGAME_SSB64, "ssb64:css", { { 4, 0, 2, 5, 3, 7 }, { 11, 6, 8, 1, 9, 10 } }, 0, 1 },
};

static RosterSpinFigure s_fig;
static RosterSpinHeight s_height;
static void *s_ctx;
void roster_spin_set_figure(RosterSpinFigure fn, RosterSpinHeight height, void *ctx) { s_fig = fn, s_height = height, s_ctx = ctx; }

struct Backdrop {
    const Wall *wall;
    const BackdropDesc *wp_desc;
    Backdrop *wp;
    MeshImage *black;
    f64 t;
    f32 dim;
};

// A figure's turn: its rate (turns per second, 1/8 to 1/12) by its kind's place in the tile, and its phase (turns) by its place in the grid.
static f32 rate_of(int i) { return (1.0F / 8.0F + (1.0F / 12.0F - 1.0F / 8.0F) * (f32)((i * 5) % 12) / 11.0F); }
static f32 phase_of(int gi, int gj)
{
    u32 h = (u32)gi * 73856093u ^ (u32)gj * 19349663u;
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
    return (f32)(h & 0xFFFF) / 65536.0F;
}

// The yaw (degrees) of the copy at grid cell (gi, gj), slot i of the tile, at time t.
static f32 yaw_at(int i, int gi, int gj, f64 t)
{
    const f64 turns = (f64)phase_of(gi, gj) + (f64)rate_of(i) * t;
    return (f32)((turns - floor(turns)) * 360.0);
}

static Backdrop *wall_create(const Wall *w, char *err, size_t errlen)
{
    if (!s_fig || !s_height) {
        snprintf(err, errlen, "no models to draw the fighters with");
        return NULL;
    }
    if (!gamedata_is_open(w->game)) {
        snprintf(err, errlen, "%s's data is not open", kManifestGameKeys[w->game]);
        return NULL;
    }
    Backdrop *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    b->wall = w;
    b->wp_desc = backdrop_find(w->wallpaper);
    b->wp = b->wp_desc ? b->wp_desc->create(err, errlen) : NULL;
    if (!b->wp) {   // (the theme's old background is the fallback: without it the preset shows)
        if (!b->wp_desc) snprintf(err, errlen, "no %s backdrop", w->wallpaper);
        free(b);
        return NULL;
    }
    const u8 px[4] = { 0, 0, 0, 255 };
    RmImage im = { 1, 1, (u8 *)px };
    b->black = mesh_image_upload(&im, true, false);
    b->dim = DIM;
    return b;
}
static Backdrop *ssb64_create(char *err, size_t errlen) { return wall_create(&kWalls[0], err, errlen); }

static void wall_step(Backdrop *b, f64 t)
{
    if (getenv("SM_ROSTER_TIME")) t = atof(getenv("SM_ROSTER_TIME"));   // (a screenshot's clock stands still: captures set the time)
    b->t = t;
    b->wp_desc->step(b->wp, t);
}

static void wall_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    if (w <= 0 || h <= 0) return;
    b->wp_desc->draw(b->wp, x, y, w, h, mask, own_mask);   // (the wallpaper alone until the models are in)
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, true);
    // One scale for all twelve, as on a stage: each fighter's real height, the small ones raised to a floor (a fraction of the
    // first row's second fighter's, Mario's) so they stay readable. Nothing is drawn until every model is in (no pop-in).
    mesh_clear_depth();   // (only the fighters drawn below may hold depth when the mask lays its overlays: nothing left from the wallpaper or an earlier pass)
    const f32 aspect = (f32)w / (f32)h;
    f32 hh[ROWS][COLS], tallest = 0.0F, ref = 0.0F;
    bool all = true;
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) {
            all = all && s_height(s_ctx, b->wall->game, b->wall->kind[r][c], &hh[r][c]);
            if (all && r == b->wall->ref_r && c == b->wall->ref_c) ref = hh[r][c];
        }
    if (all) {
        for (int r = 0; r < ROWS; r++)
            for (int c = 0; c < COLS; c++) hh[r][c] = fmaxf(hh[r][c], FLOOR * ref), tallest = fmaxf(tallest, hh[r][c]);
        const f32 k = TALLEST / tallest;   // (viewport heights per game unit)
        // The grid: cell (gi, gj) sits at gi along the rows and gj down them, in the pattern's own frame (x along
        // its rows); the frame is turned by ANGLE and slides along its rows. Tile slot (gi mod 6, gj mod 2).
        const f32 ca = cosf(ANGLE * 0.01745329F), sa = sinf(ANGLE * 0.01745329F);
        f32 drift = DRIFT;
        drift = fmodf(drift * (f32)b->t, (f32)COLS * PITCH_X);   // (one tile along: the pattern repeats)
        const f32 hx = 0.5F * aspect + MARGIN, hy = 0.5F + MARGIN, reach = sqrtf(hx * hx + hy * hy);
        const int ni = (int)(reach / PITCH_X) + 2, nj = (int)(reach / PITCH_Y) + 2;
        for (int r = 0; r < ROWS; r++)
            for (int c = 0; c < COLS; c++) {
                RosterSpinPlace at[MAX_COPIES];
                int n = 0;
                for (int gj = -nj; gj <= nj && n < MAX_COPIES; gj++) {
                    if ((((gj % ROWS) + ROWS) % ROWS) != r) continue;
                    for (int gi = -ni; gi <= ni && n < MAX_COPIES; gi++) {
                        if ((((gi % COLS) + COLS) % COLS) != c) continue;
                        const f32 px = ((f32)gi) * PITCH_X + drift, py = (f32)gj * PITCH_Y;
                        const f32 sx = ca * px - sa * py, sy = sa * px + ca * py;
                        if (fabsf(sx) > hx || fabsf(sy) > hy) continue;
                        at[n++] = (RosterSpinPlace){ yaw_at(r * COLS + c, gi, gj, b->t), sx, sy };
                    }
                }
                s_fig(s_ctx, b->wall->game, b->wall->kind[r][c], (f32)(b->t * 60.0), aspect, hh[r][c] * k, at, n);
            }
    }
    bgmask_apply(&kMask);   // (before the dim, which darkens the whole wall alike)
    mesh_clear_depth();     // (the objects' depth is the mask's; what the select screen draws next must not meet it)
    if (b->black && b->dim > 0.0F) {
        const f32 clip[4] = { -1, 1, 1, -1 }, uv[4] = { 0, 0, 1, 1 }, tint[4] = { 1, 1, 1, b->dim };
        mesh_image_draw(b->black, clip, uv, tint);
    }
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void wall_destroy(Backdrop *b)
{
    if (!b) return;
    if (b->wp) b->wp_desc->destroy(b->wp);
    if (b->black) mesh_image_destroy(b->black);
    free(b);
}

const BackdropDesc kBackdropSsb64RosterSpin = {
    "ssb64:roster_spin", MGAME_SSB64, "SSB64 roster wall", ssb64_create, wall_step, wall_draw, wall_destroy,
};
