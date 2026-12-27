// backdrop_trophy_rain.c — a game's trophies falling slowly behind the select screens (backdrop.h "melee:trophy_rain",
// "brawl:trophy_rain", "sm4sh:trophy_rain"; theme.toml `background = "trophy_rain:<game>"`, research/ui/ship_plan.md
// "Default themes"). The schedule is trophyrain.h's; the trophies are drawn through their game's provider (trophy.h:
// trophy_melee.c, trophy_brawl.c, trophy_sm4sh.c) with the provider's own lights and stand, over a dark gradient in the
// game's colour. Melee's and Brawl's galleries show that game's Final Destination background instead (backdrop_stagebg.h: the stage's own
// background passes, one path for both games), the gradient until it has imported (and for Smash 4's, which keeps its own). Over the
// select screen's cells the trophies are pulled toward the background (backdrop_mask.h; kMask below).
//
// Lazily loaded: a trophy's model is read from the user's files (through the provider) when its drop starts, above the top
// edge, and let go when the drop has left the screen, so only the few in view are held. The lanes are staggered: one load
// every TROPHYRAIN_PERIOD / TROPHYRAIN_LANES seconds at most. A model that doesn't load leaves its drop empty.
//
// Without the game's files (or a provider with no trophies) create fails with a message and the caller's own background
// shows (themebd.h). Presentation only: render thread, a current GL context with the mesh pass up.
#include "backdrop.h"
#include "backdrop_mask.h"
#include "backdrop_stagebg.h"
#include "trophyrain.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "mesh.h"
#include "trophy.h"

// --- the schedule (pure) ----------------------------------------------------------------------------------------------------

static u64 mix64(u64 z)   // splitmix64's finaliser
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

// A uniform number in [0, 1) from a hash and a field number.
static f32 unit(u64 h, u32 field) { return (f32)(mix64(h + field * 0x632BE59BD9B4E019ull) >> 40) / (f32)(1u << 24); }

#define FALL_MIN 13.0F    // seconds one drop takes from above the top edge to below the bottom one
#define FALL_MAX 17.0F
#define SIZE 1.3F         // the figure's height (world units)
#define Z_NEAR 7.0F       // the drops' depth range (camera space, negated)
#define Z_FAR 12.0F

int trophyrain_drops(f64 t, s32 ntrophies, f32 aspect, TrophyRainDrop out[TROPHYRAIN_LANES])
{
    if (ntrophies <= 0 || t < 0.0) return 0;
    if (aspect <= 0.0F) aspect = 16.0F / 9.0F;
    const f32 tan_half = tanf(TROPHYRAIN_FOVY * 0.5F * 3.14159265F / 180.0F);
    int n = 0;
    for (s32 k = 0; k < TROPHYRAIN_LANES; k++) {
        // lane k starts (LANES - k) / LANES of a period ahead, so at t = 0 the screen already holds drops at every height
        const f64 shifted = t + TROPHYRAIN_PERIOD * (f64)(TROPHYRAIN_LANES - k) / TROPHYRAIN_LANES;
        const s64 cycle = (s64)floor(shifted / TROPHYRAIN_PERIOD);
        const f32 local = (f32)(shifted - (f64)cycle * TROPHYRAIN_PERIOD);   // seconds since this drop began
        const u64 h = mix64(((u64)(u32)k << 40) ^ (u64)cycle ^ 0x54524F5048590000ull);
        const f32 fall = FALL_MIN + (FALL_MAX - FALL_MIN) * unit(h, 1);
        if (local >= fall) continue;   // (the lane rests until its next drop)
        TrophyRainDrop *d = &out[n++];
        d->lane = k, d->cycle = cycle;
        d->trophy = (s32)(mix64(h ^ 0x7A11ull) % (u64)ntrophies);
        d->size = SIZE;
        const f32 depth = Z_NEAR + (Z_FAR - Z_NEAR) * unit(h, 2);
        d->z = -depth;
        const f32 half_h = depth * tan_half, half_w = half_h * aspect;
        // from a figure's height above the top edge to one below the bottom edge
        const f32 top = half_h + SIZE, bottom = -half_h - SIZE, u = local / fall;
        d->y = top + (bottom - top) * u;
        // across the width, the figure kept inside the sides, drifting a little sideways as it falls
        const f32 span = fmaxf(half_w - SIZE * 0.6F, 0.0F);
        const f32 drift = (unit(h, 3) - 0.5F) * SIZE;
        d->x = (2.0F * unit(h, 4) - 1.0F) * span + drift * (u - 0.5F);
        // a slow turn (either way), and a gentle rock about the two other axes
        const f32 spin = (0.25F + 0.35F * unit(h, 5)) * (unit(h, 6) < 0.5F ? -1.0F : 1.0F);
        d->yaw = 6.2831853F * unit(h, 7) + spin * local;
        d->tilt_x = 0.22F * sinf(0.45F * local + 6.2831853F * unit(h, 8));
        d->tilt_z = 0.16F * sinf(0.37F * local + 6.2831853F * unit(h, 9));
    }
    // farthest first
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && out[j].z < out[j - 1].z; j--) {
            TrophyRainDrop s = out[j];
            out[j] = out[j - 1];
            out[j - 1] = s;
        }
    return n;
}

// --- the backdrop -----------------------------------------------------------------------------------------------------------

typedef struct Lane {
    s64 cycle;    // the drop its model is for
    s32 trophy;   // -1 none
    bool ok;      // loaded (else it failed: the drop stays empty)
    bool live;
} Lane;

struct Backdrop {
    s32 game;
    s32 n;                      // the provider's trophies
    f64 t;
    Lane lane[TROPHYRAIN_LANES];
    MeshImage *ground;          // the gradient behind them
    u32 loads, failures;
    f64 load_ms, load_max_ms;
};

// The ground: a vertical gradient, the game's colour at the top fading to near black.
static const u8 kGround[MGAME_COUNT][2][3] = {
    [MGAME_MELEE] = { { 20, 26, 86 }, { 0, 0, 18 } },     // the trophy screen's deep blue (its clear colour is (0, 0, 25))
    [MGAME_BRAWL] = { { 58, 52, 40 }, { 8, 7, 6 } },      // a warm, dim gold
    [MGAME_SM4SH] = { { 26, 52, 84 }, { 4, 8, 16 } },     // a steel blue
};

// The grid mask's look per game: the cells grown by pad, edge softness, how much of the trophies' contrast and colour the mask removes, and
// the background colour they are pulled toward (top, bottom; a mean of what the gallery draws behind them, measured from the galleries' Final Destination backgrounds).
static const BgMaskStyle kMask[MGAME_COUNT] = {
    [MGAME_MELEE] = { 0.55F, 0.7F, 0.60F, 0.75F, { 0.10F, 0.06F, 0.22F }, { 0.07F, 0.04F, 0.28F } },
    [MGAME_BRAWL] = { 0.55F, 0.7F, 0.60F, 0.75F, { 0.03F, 0.06F, 0.11F }, { 0.08F, 0.12F, 0.17F } },
    [MGAME_SM4SH] = { 0.55F, 0.7F, 0.60F, 0.75F, { 0.10F, 0.20F, 0.33F }, { 0.02F, 0.03F, 0.06F } },
};

static MeshImage *ground_make(s32 game)
{
    enum { GH = 64 };
    u8 px[GH * 4];
    const u8 *top = kGround[game][0], *bot = kGround[game][1];
    for (int y = 0; y < GH; y++) {
        f32 u = (f32)y / (GH - 1);
        u = u * u * (3.0F - 2.0F * u);
        for (int c = 0; c < 3; c++) px[y * 4 + c] = (u8)((f32)top[c] + ((f32)bot[c] - (f32)top[c]) * u + 0.5F);
        px[y * 4 + 3] = 255;
    }
    RmImage im = { 1, GH, px };
    return mesh_image_upload(&im, true, false);
}

static Backdrop *rain_create(s32 game, char *err, size_t errlen)
{
    if (!gamedata_is_open(game)) {
        snprintf(err, errlen, "%s's data is not open", kManifestGameKeys[game]);
        return NULL;
    }
    const TrophyProvider *p = trophy_provider(game);
    s32 n = p ? trophy_count(game) : 0;
    if (n <= 0) {
        snprintf(err, errlen, "%s: no trophies (%s)", kManifestGameKeys[game], p ? "none on this disc" : "no provider");
        return NULL;
    }
    Backdrop *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    b->game = game, b->n = n;
    for (int i = 0; i < TROPHYRAIN_LANES; i++) b->lane[i].trophy = -1;
    b->ground = ground_make(game);
    return b;
}
static Backdrop *rain_create_melee(char *err, size_t errlen) { return rain_create(MGAME_MELEE, err, errlen); }
static Backdrop *rain_create_brawl(char *err, size_t errlen) { return rain_create(MGAME_BRAWL, err, errlen); }
static Backdrop *rain_create_sm4sh(char *err, size_t errlen) { return rain_create(MGAME_SM4SH, err, errlen); }

static void rain_step(Backdrop *b, f64 t) { b->t = t; }

// Let a lane's model go, unless another lane shows the same trophy.
static void lane_release(Backdrop *b, int k)
{
    Lane *l = &b->lane[k];
    if (l->live && l->ok && l->trophy >= 0) {
        bool shared = false;
        for (int i = 0; i < TROPHYRAIN_LANES; i++) shared |= i != k && b->lane[i].live && b->lane[i].ok && b->lane[i].trophy == l->trophy;
        const TrophyProvider *p = trophy_provider(b->game);
        if (!shared && p && p->unload) p->unload(p->ctx, l->trophy);
    }
    memset(l, 0, sizeof *l);
    l->trophy = -1;
}

// The lane's model for drop d, loaded when the drop is new.
static bool lane_ready(Backdrop *b, const TrophyRainDrop *d)
{
    Lane *l = &b->lane[d->lane];
    if (l->live && l->cycle == d->cycle) return l->ok;
    lane_release(b, d->lane);
    const TrophyProvider *p = trophy_provider(b->game);
    if (!p || !p->load) return false;
    const u64 t0 = SDL_GetTicksNS();
    l->ok = p->load(p->ctx, d->trophy);
    const f64 ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
    l->live = true, l->cycle = d->cycle, l->trophy = d->trophy;
    b->loads++, b->load_ms += ms;
    if (ms > b->load_max_ms) b->load_max_ms = ms;
    if (!l->ok) b->failures++;
    if (ms > 50.0) SDL_Log("trophy rain: %s trophy %d took %.0f ms to load", kManifestGameKeys[b->game], (int)d->trophy, ms);
    return l->ok;
}

// out = T(x, y, z) * Rz(az) * Rx(ax) * T(0, dy, 0), column-major
static void place(f32 *m, f32 x, f32 y, f32 z, f32 ax, f32 az, f32 dy)
{
    const f32 cx = cosf(ax), sx = sinf(ax), cz = cosf(az), sz = sinf(az);
    // R = Rz * Rx
    const f32 r[3][3] = { { cz, -sz * cx, sz * sx }, { sz, cz * cx, -cz * sx }, { 0.0F, sx, cx } };
    memset(m, 0, sizeof(f32) * 16);
    for (int row = 0; row < 3; row++)
        for (int col = 0; col < 3; col++) m[col * 4 + row] = r[row][col];
    m[12] = x + r[0][1] * dy, m[13] = y + r[1][1] * dy, m[14] = z + r[2][1] * dy, m[15] = 1.0F;
}

static void rain_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;   // it fills the screen
    if (w <= 0 || h <= 0) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, true);
    const f32 aspect = (f32)w / (f32)h;
    // the game's Final Destination (it clears the target itself), else the gradient
    if (!stagebg_draw(b->game, (f32)(b->t * 60.0), aspect) && b->ground) {
        const f32 clip[4] = { -1, 1, 1, -1 }, uv[4] = { 0, 0, 1, 1 }, tint[4] = { 1, 1, 1, 1 };
        mesh_image_draw(b->ground, clip, uv, tint);
    }
    mesh_clear_depth();   // (only the trophies drawn below may hold depth when the mask lays its overlays)
    TrophyRainDrop d[TROPHYRAIN_LANES];
    const int n = trophyrain_drops(b->t, b->n, aspect, d);
    // lanes with no drop now let their model go
    for (int k = 0; k < TROPHYRAIN_LANES; k++) {
        bool on = false;
        for (int i = 0; i < n; i++) on |= d[i].lane == k;
        if (!on && b->lane[k].live) lane_release(b, k);
    }
    const TrophyProvider *p = trophy_provider(b->game);
    if (p && p->draw) {
        TrophyView v;
        memset(&v, 0, sizeof v);
        mesh_mat_perspective(v.proj, TROPHYRAIN_FOVY, aspect, 0.5F, 60.0F);
        v.fit = 0.0F;
        v.stand = true;
        for (int i = 0; i < n; i++) {
            if (!lane_ready(b, &d[i])) continue;
            // the camera sits at the origin looking down -z (an identity view), so the drop's placement is the view: the
            // provider stands the figure `fit` high on y = 0, turned by the yaw; it is lowered by half its height to turn
            // and rock about its middle
            place(v.view, d[i].x, d[i].y, d[i].z, d[i].tilt_x, d[i].tilt_z, -0.5F * d[i].size);
            v.fit = d[i].size;
            v.yaw = d[i].yaw;
            p->draw(p->ctx, d[i].trophy, &v);
        }
    }
    bgmask_apply(&kMask[b->game]);   // over the select screen's cells the trophies sink into the background
    mesh_clear_depth();              // (the trophies' depth is the mask's; what the select screen draws next must not meet it)
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void rain_destroy(Backdrop *b)
{
    if (!b) return;
    for (int k = 0; k < TROPHYRAIN_LANES; k++) lane_release(b, k);
    if (b->ground) mesh_image_destroy(b->ground);
    SDL_Log("trophy rain: %s: %u loads (%u failed), %.1f ms each on average, %.1f ms at most", kManifestGameKeys[b->game], b->loads, b->failures,
            b->loads ? b->load_ms / b->loads : 0.0, b->load_max_ms);
    free(b);
}

const BackdropDesc kBackdropMeleeTrophyRain = {
    "melee:trophy_rain", MGAME_MELEE, "Melee trophy rain", rain_create_melee, rain_step, rain_draw, rain_destroy,
};
const BackdropDesc kBackdropBrawlTrophyRain = {
    "brawl:trophy_rain", MGAME_BRAWL, "Brawl trophy rain", rain_create_brawl, rain_step, rain_draw, rain_destroy,
};
const BackdropDesc kBackdropSm4shTrophyRain = {
    "sm4sh:trophy_rain", MGAME_SM4SH, "Smash 4 trophy rain", rain_create_sm4sh, rain_step, rain_draw, rain_destroy,
};
