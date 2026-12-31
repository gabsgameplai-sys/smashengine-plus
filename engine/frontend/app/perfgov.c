// perfgov.c — the quality tier and the governor (perfgov.h).
#include "perfgov.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "perfgl.h"

const char *const kPerfTierNames[PERF_TIER_COUNT] = { "LOW", "MEDIUM", "HIGH" };

// The ladder (research/perf/auto_settings.md "The knobs"): 0 the best. The select screen's prefetch isn't on it (it is the tier's).
static const PerfKnobs kLadder[PERF_LEVELS] = {
    { 100, PERF_SHADOWS_HIGH, true, true },
    { 100, PERF_SHADOWS_LOW, true, true },
    { 85, PERF_SHADOWS_LOW, true, true },
    { 75, PERF_SHADOWS_LOW, true, true },
    { 75, PERF_SHADOWS_OFF, false, true },
    { 60, PERF_SHADOWS_OFF, false, true },
    { 50, PERF_SHADOWS_OFF, false, true },
};
// A level's frame cost against level 0's, for a level not yet played (the laptop's Melee and Smash 4 GPU-bound matches: the
// shadow pass 15-25% of the frame, the scene's fill about the pixel count). A measured level replaces it.
static const f32 kCost[PERF_LEVELS] = { 1.00F, 0.92F, 0.78F, 0.68F, 0.55F, 0.44F, 0.36F };
static const s32 kTierStart[PERF_TIER_COUNT] = { 4, 2, 0 };

#define BUDGET_MS 16.6667F   // one tick a frame: the match runs slower than real time past it (a tick per drawn frame)
#define DOWN_N 90            // the window a step down is judged on (1.5 s)
#define DOWN_Q 0.75F         // the quantile a step down is judged on: a quarter of the frames over (a burst of hitches, a load or a
                             // program's first use, is under it; Ultimate's on the Windows PC walked a p90 test down the ladder)
#define UP_N 600             // and a step up in the match (10 s)
#define WARM_FRAMES 120      // frames left out after a match's start or a change (its first draws, the new targets)
#define HITCH_MS 250.0F      // a frame this long is a load, not the steady cost
#define SAFE_WAIT 60         // frames a change waits for a safe frame before it is made anyway
#define DIV_MAX 3            // the frame rate's lowest step: a tick drawn every 3rd (20 fps)
#define TRIAL_N 300          // without the GPU's time: the frames a step down is judged on (5 s), median against median: it must take 7% off

// The probe's tiers (perfgl_probe: the fill workload's ms, its submission's ms). Measured 2026-12-23 (auto_settings.md "The probe").
#define PROBE_FILL_HIGH 6.0F     // fill under it and submission under PROBE_SUB_HIGH: HIGH
#define PROBE_SUB_HIGH 6.0F
#define PROBE_FILL_MEDIUM 18.0F  // under it (and submission under PROBE_SUB_MEDIUM): MEDIUM; else LOW
#define PROBE_SUB_MEDIUM 15.0F

static struct {
    bool init, is_gl, capture;
    s32 env_tier, env_level, env_div;
    bool log;
    s32 game;     // the live match's game, -1 none
    s32 level;    // its level now
    f32 win[UP_N];
    f32 gwin[UP_N];   // the GPU's time alone, same frames (-1 unknown), and the main thread's alone
    f32 cwin[UP_N];
    bool cpu_noted;   // this match's "the CPU sets the pace" logged
    u32 gpu_run;      // consecutive frames the GPU has read as the limit
    u32 cpu_run;      // ... and the main thread, its median over the budget
    s32 div;          // the live match's frame_div (ticks a drawn frame)
    s32 pending_div;  // a frame_div waiting for a safe frame, -1 none
    u32 nwin, widx;
    u32 warm;
    s32 pending;  // a level waiting for a safe frame, -1 none, and why
    const char *pending_why;
    u32 pending_wait;
    u64 frame, last_up;
    f32 known[PERF_GAMES][PERF_LEVELS];   // a level's measured cost (95th percentile), 0 not played
    u8 up_block[PERF_GAMES];              // matches before a step up is tried again
    u8 futile[PERF_GAMES];                // the knobs a step down that didn't pay changed (FUT_*): kept at level 0's in that game (saved:
                                          // LocalSettings.perf_futile, cleared with the learned levels when the renderer changes)
    s32 trial_from;                       // a step down being judged: the level it left (-1 none), and that level's median frame cost
    f32 trial_cost;
    u32 changes;
    u64 log_ns;
} G = { .env_tier = -1, .env_level = -1, .env_div = -1, .game = -1, .pending = -1, .trial_from = -1, .div = 1, .pending_div = -1 };

static void env_once(void)
{
    if (G.init) return;
    G.init = true;
    const char *t = SDL_getenv("SM_PERF_TIER");
    if (t) G.env_tier = !SDL_strcasecmp(t, "low") ? PERF_TIER_LOW : !SDL_strcasecmp(t, "medium") ? PERF_TIER_MEDIUM : PERF_TIER_HIGH;
    const char *l = SDL_getenv("SM_PERF_LEVEL");
    if (l && l[0]) {
        G.env_level = atoi(l);
        if (G.env_level < 0) G.env_level = 0;
        if (G.env_level >= PERF_LEVELS) G.env_level = PERF_LEVELS - 1;
    }
    G.log = SDL_getenv("SM_PERF_LOG") != NULL;
    const char *d = SDL_getenv("SM_PERF_DIV");
    if (d && d[0]) G.env_div = atoi(d) < 1 ? 1 : atoi(d) > DIV_MAX ? DIV_MAX : atoi(d);
}

PerfTier perfgov_tier(const LocalSettings *s)
{
    env_once();
    if (s->quality >= 1 && s->quality <= 3) return (PerfTier)(s->quality - 1);
    if (G.env_tier >= 0) return (PerfTier)G.env_tier;
    return s->perf_tier >= 0 && s->perf_tier < PERF_TIER_COUNT ? (PerfTier)s->perf_tier : PERF_TIER_HIGH;
}

static bool governed(const LocalSettings *s) { return s->quality == 0 && G.env_level < 0; }

static s32 learned(const LocalSettings *s, s32 g)
{
    if (g >= 0 && g < PERF_GAMES && s->perf_level[g] >= 0 && s->perf_level[g] < PERF_LEVELS) return s->perf_level[g];
    return kTierStart[perfgov_tier(s)];
}

s32 perfgov_level(const LocalSettings *s, s32 game)
{
    env_once();
    if (G.env_level >= 0) return G.env_level;
    if (!governed(s) || game < 0) return kTierStart[perfgov_tier(s)];
    if (game == G.game) return G.level;
    return learned(s, game);
}

enum { FUT_MAP = 1, FUT_SCALE = 2, FUT_OFF = 4 };   // the shadow map's size; the scene's resolution; the shadows and bloom off

static PerfKnobs knobs_at(const LocalSettings *s, s32 level, s32 game)
{
    PerfKnobs k = kLadder[level < 0 ? 0 : level >= PERF_LEVELS ? PERF_LEVELS - 1 : level];
    const u8 fut = game >= 0 && game < PERF_GAMES ? G.futile[game] : 0;
    if (fut & FUT_SCALE) k.scale_pct = 100;
    if ((fut & FUT_OFF) && k.shadows == PERF_SHADOWS_OFF) k.shadows = PERF_SHADOWS_LOW, k.bloom = true;
    if ((fut & FUT_MAP) && k.shadows == PERF_SHADOWS_LOW) k.shadows = PERF_SHADOWS_HIGH;
    k.prefetch = perfgov_tier(s) != PERF_TIER_LOW;
    if (s->q_scale) k.scale_pct = s->q_scale;
    if (s->q_shadows) k.shadows = s->q_shadows - 1;
    if (s->q_bloom) k.bloom = s->q_bloom == 2;
    if (s->q_prefetch) k.prefetch = s->q_prefetch == 2;
    if (!G.is_gl) k.scale_pct = 100;
    k.frame_div = 1;   // (perfgov_knobs: the frame rate isn't a level's)
    return k;
}

// The frame rate (perfgov.h "frame rate"): the pin, else the governor's for the live match or the game's learned one; the menus and
// a capture run draw every tick.
static bool div_auto(const LocalSettings *s) { return s->q_fps == 0 && G.env_div < 0; }
static s32 learned_div(const LocalSettings *s, s32 g)
{
    return g >= 0 && g < PERF_GAMES && s->perf_div[g] >= 1 && s->perf_div[g] <= DIV_MAX ? s->perf_div[g] : 1;
}

static s32 frame_div(const LocalSettings *s, s32 game)
{
    if (G.env_div > 0) return G.env_div;
    if (G.capture) return 1;
    if (s->q_fps >= 1 && s->q_fps <= DIV_MAX) return s->q_fps;
    if (!governed(s) || game < 0) return 1;
    return game == G.game ? G.div : learned_div(s, game);
}

PerfKnobs perfgov_knobs(const LocalSettings *s, s32 game)
{
    PerfKnobs k = knobs_at(s, perfgov_level(s, game), game);
    k.frame_div = frame_div(s, game);
    k.menu_lite = perfgov_level(s, -1) >= kTierStart[PERF_TIER_LOW];
    return k;
}

bool perfgov_scaled(const PerfKnobs *k, u32 w, u32 h, u32 *sw, u32 *sh)
{
    if (!G.is_gl || k->scale_pct >= 100 || k->scale_pct <= 0 || !w || !h) return false;
    *sw = (w * (u32)k->scale_pct + 50) / 100, *sh = (h * (u32)k->scale_pct + 50) / 100;
    if (*sw < 64) *sw = 64;
    if (*sh < 36) *sh = 36;
    return true;
}

u32 perfgov_changes(void) { return G.changes; }

static bool same(const PerfKnobs *a, const PerfKnobs *b)
{
    return a->scale_pct == b->scale_pct && a->shadows == b->shadows && a->bloom == b->bloom;
}

// The next level down (dir +1) or up (-1) whose knobs differ from this one's (pins and the renderer applied), -1 none.
static s32 next_level(const LocalSettings *s, s32 level, s32 dir)
{
    const PerfKnobs here = knobs_at(s, level, G.game);
    for (s32 l = level + dir; l >= 0 && l < PERF_LEVELS; l += dir) {
        const PerfKnobs k = knobs_at(s, l, G.game);
        if (!same(&k, &here)) return l;
    }
    return -1;
}

static int cmp_f32(const void *a, const void *b)
{
    const f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return x < y ? -1 : x > y;
}

// The q-th quantile (0..1) of the newest n window samples (of the frame's cost, or of the GPU's time alone).
static f32 quantile_of(const f32 *w, u32 n, f32 q)
{
    static f32 tmp[UP_N];
    if (n > G.nwin) n = G.nwin;
    if (!n) return 0.0F;
    for (u32 i = 0; i < n; i++) tmp[i] = w[(G.widx + UP_N - 1 - i) % UP_N];
    qsort(tmp, n, sizeof tmp[0], cmp_f32);
    u32 k = (u32)(q * (f32)(n - 1) + 0.5F);
    return tmp[k < n ? k : n - 1];
}

static f32 quantile(u32 n, f32 q) { return quantile_of(G.win, n, q); }

// A level's predicted cost in this game: measured, else scaled from the nearest measured level (0: nothing measured).
static f32 predict(s32 g, s32 level)
{
    if (G.known[g][level] > 0.0F) return G.known[g][level];
    s32 best = -1;
    for (s32 l = 0; l < PERF_LEVELS; l++)
        if (G.known[g][l] > 0.0F && (best < 0 || abs(l - level) < abs(best - level))) best = l;
    return best < 0 ? 0.0F : G.known[g][best] * kCost[level] / kCost[best];
}

static void reset_window(u32 warm)
{
    G.nwin = G.widx = 0;
    G.warm = warm;
    G.pending = -1;
    G.pending_wait = 0;
    G.pending_div = -1;
    G.gpu_run = G.cpu_run = 0;
}

static void log_knobs(const LocalSettings *s, s32 level, char *out, size_t n)
{
    const PerfKnobs k = knobs_at(s, level, G.game);
    static const char *const kSh[] = { "off", "low", "high" };
    snprintf(out, n, "scale %d%%, shadows %s, bloom %s", (int)k.scale_pct, kSh[k.shadows < 0 || k.shadows > 2 ? 2 : k.shadows], k.bloom ? "on" : "off");
}

static void apply(LocalSettings *s, s32 to, const char *why, f32 cost)
{
    const s32 g = G.game, from = G.level;
    if (to > from) {   // down: this level doesn't hold; it isn't tried again for two matches. The step is judged once the new level is measured
        G.known[g][from] = G.known[g][from] > cost ? G.known[g][from] : cost;
        G.up_block[g] = G.frame - G.last_up < UP_N ? 3 : 2;   // (straight after a step up: longer)
        if (perfgl_gpu_ms() < 0.0F) G.trial_from = from, G.trial_cost = quantile(TRIAL_N, 0.5F);
    } else {
        G.last_up = G.frame;
        G.trial_from = -1;
    }
    G.level = to;
    s->perf_level[g] = to;
    G.changes++;
    char kn[96];
    log_knobs(s, to, kn, sizeof kn);
    SDL_Log("perf: game %d level %d -> %d (%s %.1f ms against %.1f): %s", (int)g, (int)from, (int)to, why, (double)cost, (double)BUDGET_MS, kn);
    reset_window(WARM_FRAMES / 2);
}

static void apply_div(LocalSettings *s, s32 to, const char *why, f32 cost)
{
    const s32 g = G.game, from = G.div;
    if (to > from) G.up_block[g] = G.frame - G.last_up < UP_N ? 3 : 2;
    else G.last_up = G.frame;
    G.div = to;
    s->perf_div[g] = to;
    G.changes++;
    SDL_Log("perf: game %d frame rate %d -> %d fps, a tick drawn every %d (%s %.1f ms against %.1f)", (int)g, 60 / from, 60 / to, (int)to, why,
            (double)cost, (double)(BUDGET_MS * (f32)from));
    reset_window(WARM_FRAMES / 2);
}

// The match is over: its steady cost is this level's, and the next match may start a level up.
static bool match_end(LocalSettings *s)
{
    const s32 g = G.game;
    G.game = -1;
    if (g < 0 || g >= PERF_GAMES) return false;
    bool dirty = s->perf_level[g] != G.level;
    s->perf_level[g] = G.level;
    if (div_auto(s)) dirty |= s->perf_div[g] != G.div, s->perf_div[g] = G.div;
    if (G.nwin >= 300 && G.div == 1) G.known[g][G.level] = quantile(G.nwin, 0.95F);
    if (G.up_block[g]) {
        G.up_block[g]--;
        return dirty;
    }
    if (div_auto(s) && G.div > 1) {   // the frame rate steps back up before any level does
        const f32 p95 = quantile_of(perfgl_gpu_ms() >= 0.0F ? G.win : G.cwin, G.nwin, 0.95F);
        if (G.nwin >= 300 && p95 < 0.8F * BUDGET_MS * (f32)(G.div - 1)) {
            SDL_Log("perf: game %d frame rate %d -> %d fps for the next match (p95 %.1f ms)", (int)g, 60 / G.div, 60 / (G.div - 1), (double)p95);
            s->perf_div[g] = G.div - 1;
            G.changes++;
            dirty = true;
        }
        return dirty;
    }
    const s32 up = next_level(s, G.level, -1);
    if (up < 0 || G.nwin < 300) return dirty;
    const f32 pred = predict(g, up);
    const bool gpu_known = perfgl_gpu_ms() >= 0.0F;
    if (gpu_known ? (pred > 0.0F && pred < 0.8F * BUDGET_MS) : quantile(G.nwin, 0.99F) < 1.1F * BUDGET_MS) {
        char kn[96];
        log_knobs(s, up, kn, sizeof kn);
        SDL_Log("perf: game %d level %d -> %d for the next match (predicted %.1f ms): %s", (int)g, (int)G.level, (int)up, (double)pred, kn);
        s->perf_level[g] = up;
        G.changes++;
        dirty = true;
    }
    return dirty;
}

bool perfgov_frame(LocalSettings *s, const PerfFrame *f)
{
    env_once();
    if (!governed(s)) return false;
    if (f->game < 0 || f->game >= PERF_GAMES) return G.game >= 0 ? match_end(s) : false;
    if (G.game != f->game) {   // a match starts: its game's learned level
        if (G.game >= 0) match_end(s);
        G.game = f->game;
        G.level = learned(s, f->game);
        G.div = div_auto(s) ? learned_div(s, f->game) : 1;
        G.trial_from = -1;
        G.cpu_noted = false;
        reset_window(WARM_FRAMES);
        return false;
    }
    G.frame++;
    if (G.warm) {
        G.warm--;
        return false;
    }
    if (f->interval_ms > HITCH_MS) return false;
    const bool gpu_known = f->gpu_ms >= 0.0F;
    // the frame's cost without the display's wait: its main-thread work or its GPU time, whichever is longer. Without the GPU's time
    // (SDL_GPU), the interval itself, against a looser threshold (a frame paced by the display reads one refresh)
    const f32 cost = gpu_known ? (f->cpu_ms > f->gpu_ms ? f->cpu_ms : f->gpu_ms) : (f->interval_ms > f->cpu_ms ? f->interval_ms : f->cpu_ms);
    G.win[G.widx] = cost;
    G.gwin[G.widx] = f->gpu_ms;
    G.cwin[G.widx] = f->cpu_ms;
    G.widx = (G.widx + 1) % UP_N;
    if (G.nwin < UP_N) G.nwin++;
    const s32 g = G.game;
    if (G.log) {
        const u64 now = SDL_GetTicksNS();
        if (now - G.log_ns > 1000000000ull) {
            G.log_ns = now;
            SDL_Log("perf: game %d level %d: cost p50 %.1f p90 %.1f ms (cpu %.1f gpu %.1f interval %.1f)", (int)g, (int)G.level,
                    (double)quantile(60, 0.5F), (double)quantile(60, 0.9F), (double)f->cpu_ms, (double)f->gpu_ms, (double)f->interval_ms);
        }
    }
    if (G.pending_div >= 0) {
        if (f->safe || ++G.pending_wait > SAFE_WAIT) {
            apply_div(s, G.pending_div, G.pending_why, quantile(DOWN_N, G.pending_div > G.div ? DOWN_Q : 0.95F));
            return true;
        }
        return false;
    }
    if (G.pending >= 0) {
        if (f->safe || ++G.pending_wait > SAFE_WAIT) {
            const f32 c = quantile(DOWN_N, DOWN_Q);
            apply(s, G.pending, G.pending_why, G.pending > G.level ? c : quantile(G.nwin, 0.95F));
            return true;
        }
        return false;
    }
    // without the GPU's time, a step down that didn't pay (under 7% off the median: the frame is bound by work those knobs don't touch,
    // as a CPU-bound frame by the resolution): back to the level it left, and the knobs it changed stay at level 0's in this game from
    // then on (the next step down, if one is needed, tries the others). (Medians a few seconds apart differ with the fight too: a
    // heavier moment can read as a step that didn't pay. With the GPU's time the governor doesn't guess: see below.)
    if (G.trial_from >= 0) {
        if (G.nwin < TRIAL_N) return false;   // (no other step while one is judged)
        const f32 p50 = quantile(TRIAL_N, 0.5F);
        if (p50 > 0.93F * G.trial_cost) {
            const PerfKnobs a = knobs_at(s, G.trial_from, g), b = knobs_at(s, G.level, g);
            G.futile[g] |= (a.scale_pct != b.scale_pct ? FUT_SCALE : 0) | (a.shadows != b.shadows && b.shadows == PERF_SHADOWS_LOW ? FUT_MAP : 0) |
                           ((a.shadows != b.shadows && b.shadows == PERF_SHADOWS_OFF) || a.bloom != b.bloom ? FUT_OFF : 0);
            SDL_Log("perf: game %d level %d didn't pay (median %.1f ms against %.1f at level %d): back; those knobs stay put this run (mask %d)",
                    (int)g, (int)G.level, (double)p50, (double)G.trial_cost, (int)G.trial_from, (int)G.futile[g]);
            G.known[g][G.level] = quantile(TRIAL_N, 0.95F);
            s->perf_futile[g] = G.futile[g];
            G.pending = G.trial_from, G.pending_wait = 0, G.pending_why = "back up, p95";
            G.trial_from = -1;
            return true;   // (the settings changed: perf_futile)
        }
        G.trial_from = -1;
    }
    // The budget: one tick's time a drawn frame for every tick it shows (a pinned FRAME RATE gives the ladder that many; on AUTO the
    // ladder works at 60 and the frame rate below it)
    const s32 pin_div = s->q_fps >= 1 && s->q_fps <= DIV_MAX ? s->q_fps : G.env_div > 0 ? G.env_div : 0;
    const bool ladder_on = pin_div > 0 || G.div == 1;
    const f32 budget = BUDGET_MS * (f32)(pin_div > 0 ? pin_div : G.div);
    if (G.nwin >= DOWN_N) {
        const f32 p75 = quantile(DOWN_N, DOWN_Q);
        // with the GPU's time, a step down only when the GPU is what's over: every knob is GPU work, and a frame the CPU paces (the
        // fighters' animation, the sim, the draw calls' submission) gains nothing from them. The GPU's time is its timeline from the
        // frame's first command to its last, which includes its waits for the CPU's next commands: a CPU-paced frame reads about the
        // CPU's time there too (Ultimate on the Windows PC: 12 ms each). The GPU is the limit when its time is over the budget and
        // its median clearly longer than the CPU's (Smash 4 on the laptop: 7 ms of CPU, 18 to 30 of GPU)
        const f32 gp75 = gpu_known ? quantile_of(G.gwin, DOWN_N, DOWN_Q) : 0.0F, cp75 = quantile_of(G.cwin, DOWN_N, DOWN_Q);
        // (the ratio on the medians: a frame's GPU time is read a few frames late, so at a burst's edges the two windows' upper
        // quantiles part for a moment; their medians hold)
        // and it holds for half a window in a row: in a burst both read high, and their parting at its edges is a moment
        const bool gpu_limit = gp75 > budget && quantile_of(G.gwin, DOWN_N, 0.5F) > 1.2F * quantile_of(G.cwin, DOWN_N, 0.5F);
        G.gpu_run = gpu_limit ? G.gpu_run + 1 : 0;
        const bool gpu_over = !gpu_known || G.gpu_run >= DOWN_N / 2;
        // the main thread sets the pace: most frames (the median, not a quarter: a CPU burst passes) over the budget, the GPU not the
        // limit. The ladder's knobs can't help it; the frame rate can
        G.cpu_run = gpu_known && !gpu_limit && quantile(DOWN_N, 0.5F) > budget ? G.cpu_run + 1 : 0;
        if (div_auto(s) && G.div < DIV_MAX) {
            const bool gpu_out = p75 > (gpu_known ? 1.0F : 1.2F) * budget && gpu_over && (G.div > 1 || next_level(s, G.level, +1) < 0);
            if (gpu_out || G.cpu_run >= DOWN_N / 2) {
                G.pending_div = G.div + 1, G.pending_wait = 0, G.pending_why = gpu_out ? "p75, no level left" : "the main thread's median";
                return false;
            }
        }
        if (ladder_on && p75 > (gpu_known ? 1.0F : 1.2F) * budget && gpu_known && !gpu_limit && !G.cpu_noted) {
            G.cpu_noted = true;
            SDL_Log("perf: game %d level %d: over budget (p75 %.1f ms) but the GPU isn't the limit (p75 %.1f ms, the CPU's %.1f): no step", (int)g,
                    (int)G.level, (double)p75, (double)gp75, (double)cp75);
        }
        if (ladder_on && p75 > (gpu_known ? 1.0F : 1.2F) * budget && gpu_over) {
            const s32 down = next_level(s, G.level, +1);
            if (down >= 0) {
                G.pending = down, G.pending_wait = 0, G.pending_why = "p75";
                return false;
            }
        }
    }
    if (G.nwin >= UP_N && !G.up_block[g] && div_auto(s) && G.div > 1) {   // the frame rate first: back up when a tick fewer fits
        const f32 p95 = quantile_of(gpu_known ? G.win : G.cwin, UP_N, 0.95F);
        if (p95 < 0.8F * BUDGET_MS * (f32)(G.div - 1)) G.pending_div = G.div - 1, G.pending_wait = 0, G.pending_why = "headroom, p95";
        else G.nwin = UP_N - DOWN_N;
        return false;
    }
    if (G.nwin >= UP_N && !G.up_block[g] && ladder_on) {
        const s32 up = next_level(s, G.level, -1);
        if (up >= 0) {
            G.known[g][G.level] = quantile(UP_N, 0.95F);
            const f32 pred = predict(g, up);
            const bool room = gpu_known ? pred > 0.0F && pred < 0.7F * budget : quantile(UP_N, 0.99F) < 1.05F * budget;
            if (room) G.pending = up, G.pending_wait = 0, G.pending_why = "headroom, p95";
            else G.nwin = UP_N - DOWN_N;   // (judged again in a while, not every frame)
        }
    }
    return false;
}

bool perfgov_init(LocalSettings *s, bool is_gl, bool capture)
{
    env_once();
    G.is_gl = is_gl;
    for (int g = 0; g < PERF_GAMES; g++) G.futile[g] = (u8)(s->perf_futile[g] & 7);
    if (capture && G.env_tier < 0 && G.env_level < 0) {
        G.env_level = 0;
        G.capture = true;
        SDL_Log("perf: a capture run: level 0, no governor");
        return false;
    }
    const char *r = perfgl_renderer();   // (the GL renderer and version, or "SDL_GPU <driver> | <device> | <driver version>")
    if (G.env_tier >= 0) {
        SDL_Log("perf: tier %s ($SM_PERF_TIER)", kPerfTierNames[G.env_tier]);
        return false;
    }
    if (s->perf_tier >= 0 && !strcmp(s->perf_gpu, r)) {
        SDL_Log("perf: tier %s (probed on %s: fill %.2f ms, submission %.2f ms)", kPerfTierNames[s->perf_tier], r,
                (double)s->perf_fill_x100 * 0.01, (double)s->perf_submit_x100 * 0.01);
        return false;
    }
    PerfTier t = PERF_TIER_HIGH;
    f32 fill = -1.0F, sub = -1.0F;
    const u64 t0 = SDL_GetTicksNS();
    if (perfgl_probe(&fill, &sub)) {   // (on either backend: the same workloads, perfgl.c; thresholds measured on GL)
        t = fill < PROBE_FILL_HIGH && sub < PROBE_SUB_HIGH ? PERF_TIER_HIGH
          : fill < PROBE_FILL_MEDIUM && sub < PROBE_SUB_MEDIUM ? PERF_TIER_MEDIUM : PERF_TIER_LOW;
    }
    const bool fresh = s->perf_tier < 0 || strcmp(s->perf_gpu, r) != 0;
    s->perf_tier = t;
    snprintf(s->perf_gpu, sizeof s->perf_gpu, "%s", r);
    s->perf_fill_x100 = (s32)(fill * 100.0F), s->perf_submit_x100 = (s32)(sub * 100.0F);
    if (fresh)   // (a new renderer: what was learned on the old one doesn't hold)
        for (int g = 0; g < PERF_GAMES; g++) s->perf_level[g] = -1, s->perf_futile[g] = 0, G.futile[g] = 0, s->perf_div[g] = 0;
    SDL_Log("perf: probed %s in %.0f ms: fill %.2f ms, submission %.2f ms: tier %s", r, (double)(SDL_GetTicksNS() - t0) * 1e-6,
            (double)fill, (double)sub, kPerfTierNames[t]);
    return true;
}

void perfgov_resync(const LocalSettings *s)
{
    for (int g = 0; g < PERF_GAMES; g++) G.futile[g] = (u8)(s->perf_futile[g] & 7);
    if (G.game >= 0) {   // a match is live (not the usual case for a settings reset): re-read its learned level and divider
        G.level = learned(s, G.game);
        G.div = div_auto(s) ? learned_div(s, G.game) : 1;
        G.trial_from = -1;
        reset_window(WARM_FRAMES);
    }
}
