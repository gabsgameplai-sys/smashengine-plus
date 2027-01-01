// perfhud.c — the performance overlay (perfhud.h): the counters, the heatmap's ring and its drawing.
#include "perfhud.h"

#include <stdio.h>
#include <string.h>

const char *const kPhZoneNames[PH_COUNT] = {
    [PH_EVENTS] = "events",    [PH_INPUT] = "input",     [PH_SIM] = "sim",         [PH_ROLLBACK] = "rollback",
    [PH_NET] = "net",          [PH_MODELS] = "models",   [PH_IMPORTER] = "importer", [PH_UPLOADS] = "uploads",
    [PH_PROGRAMS] = "programs", [PH_BAKEDART] = "bakedart", [PH_WORLD] = "world",   [PH_SELECT] = "select",
    [PH_HUD] = "hud",          [PH_SHELL] = "shell",     [PH_UI] = "ui/imgui",     [PH_SWAP] = "swap/gpu",
    [PH_AUDIO] = "audio",      [PH_PACE] = "pace",       [PH_OTHER] = "other",
};

bool g_perfhud_on;
u64 g_perfhud_zone_ns[PH_COUNT];

typedef struct PhBucket {   // one second of the 10 s window
    u64 sec;                // which second (now / 1 s); a slot holding another is stale
    PerfHudCounts c;
    f32 worst_ms;
    f32 worst_zone_ms[PH_COUNT];
    const char *worst_where;
} PhBucket;

static struct {
    s32 mode;
    bool env_set;
    u64 begin_ns;             // the open frame's start (0: none yet)
    u64 target_ns;
    const char *where;
    bool baking;
    f64 ema_ms;               // the interval's moving average
    PerfHudCounts total;
    PhBucket win[PERFHUD_WINDOW_S];
    u64 now_sec;
    // the heatmap: PERFHUD_COLS closed frames, oldest at `head` once full; each zone and the interval in 0.1 ms (saturating)
    u16 col[PERFHUD_COLS][PH_COUNT];
    u16 iv[PERFHUD_COLS];
    u16 tgt[PERFHUD_COLS];
    u8 bake[PERFHUD_COLS];
    s32 head, n;
    f32 last_ms, last_target_ms;
    f32 last_zone_ms[PH_COUNT];
} H;

static u16 tenths(f64 ms)
{
    const f64 t = ms * 10.0 + 0.5;
    return t <= 0.0 ? 0 : t >= 65535.0 ? 65535 : (u16)t;
}

void perfhud_reset(void)
{
    const s32 mode = H.mode;
    const bool env = H.env_set;
    memset(&H, 0, sizeof H);
    memset(g_perfhud_zone_ns, 0, sizeof g_perfhud_zone_ns);
    H.mode = mode, H.env_set = env;
}

void perfhud_set_mode(s32 mode)
{
    if (mode < 0 || mode >= PERFHUD_MODES) mode = PERFHUD_OFF;
    const bool was = H.mode != PERFHUD_OFF;
    H.mode = mode;
    if (!was && mode != PERFHUD_OFF) perfhud_reset();   // (counting from now: the time it was off isn't in the numbers)
    g_perfhud_on = mode != PERFHUD_OFF;
}

void perfhud_init(const char *env)
{
    memset(&H, 0, sizeof H);
    g_perfhud_on = false;
    H.env_set = env && env[0];
    s32 mode = PERFHUD_OFF;
    if (env && env[0] && strcmp(env, "0")) mode = !strcmp(env, "text") || !strcmp(env, "2") ? PERFHUD_TEXT : PERFHUD_FULL;
    perfhud_set_mode(mode);
}

bool perfhud_env_set(void) { return H.env_set; }
s32 perfhud_mode(void) { return H.mode; }
void perfhud_cycle(void) { perfhud_set_mode(H.mode == PERFHUD_OFF ? PERFHUD_FULL : H.mode == PERFHUD_FULL ? PERFHUD_TEXT : PERFHUD_OFF); }

static void count(PerfHudCounts *c, f64 ms, f64 target_ms)
{
    c->frames++;
    c->over += ms > target_ms * (1.0 + (f64)PERFHUD_OVER_FRAC);
    c->over2x += ms > target_ms * 2.0;
    c->over100 += ms > 100.0;
    c->over250 += ms > 250.0;
}

static void close_frame(u64 now_ns)
{
    const f64 ms = (f64)(now_ns - H.begin_ns) * 1e-6, tms = (f64)H.target_ns * 1e-6;
    f32 zms[PH_COUNT];
    f64 sum = 0.0;
    for (s32 z = 0; z < PH_COUNT; z++) {
        zms[z] = z == PH_OTHER ? 0.0F : (f32)((f64)g_perfhud_zone_ns[z] * 1e-6);
        sum += zms[z];
    }
    zms[PH_OTHER] = ms > sum ? (f32)(ms - sum) : 0.0F;
    H.ema_ms = H.ema_ms > 0.0 ? H.ema_ms + (ms - H.ema_ms) * 0.05 : ms;
    count(&H.total, ms, tms);
    const u64 sec = now_ns / 1000000000ull;
    H.now_sec = sec;
    PhBucket *b = &H.win[sec % PERFHUD_WINDOW_S];
    if (b->sec != sec) memset(b, 0, sizeof *b), b->sec = sec;
    count(&b->c, ms, tms);
    if ((f32)ms > b->worst_ms) {
        b->worst_ms = (f32)ms;
        memcpy(b->worst_zone_ms, zms, sizeof zms);
        b->worst_where = H.where;
    }
    const s32 at = H.n < PERFHUD_COLS ? H.n : H.head;
    for (s32 z = 0; z < PH_COUNT; z++) H.col[at][z] = tenths(zms[z]);
    H.iv[at] = tenths(ms), H.tgt[at] = tenths(tms), H.bake[at] = H.baking;
    if (H.n < PERFHUD_COLS) H.n++;
    else H.head = (H.head + 1) % PERFHUD_COLS;
    H.last_ms = (f32)ms, H.last_target_ms = (f32)tms;
    memcpy(H.last_zone_ms, zms, sizeof zms);
}

void perfhud_begin(u64 now_ns, u64 target_ns, const char *where, bool baking)
{
    if (!g_perfhud_on) return;
    if (H.begin_ns && now_ns > H.begin_ns) close_frame(now_ns);
    memset(g_perfhud_zone_ns, 0, sizeof g_perfhud_zone_ns);
    H.begin_ns = now_ns;
    H.target_ns = target_ns ? target_ns : 16666667ull;
    H.where = where ? where : "";
    H.baking = baking;
}

void perfhud_stats(PerfHudStats *o)
{
    memset(o, 0, sizeof *o);
    o->total = H.total;
    o->fps = H.ema_ms > 0.0 ? (f32)(1000.0 / H.ema_ms) : 0.0F;
    o->frame_ms = H.last_ms;
    o->target_ms = H.last_target_ms;
    memcpy(o->zone_ms, H.last_zone_ms, sizeof o->zone_ms);
    o->worst_where = "";
    for (s32 i = 0; i < PERFHUD_WINDOW_S; i++) {
        const PhBucket *b = &H.win[i];
        if (!b->c.frames || b->sec + PERFHUD_WINDOW_S <= H.now_sec) continue;   // (stale: older than 10 s)
        o->last10.frames += b->c.frames, o->last10.over += b->c.over, o->last10.over2x += b->c.over2x;
        o->last10.over100 += b->c.over100, o->last10.over250 += b->c.over250;
        if (b->worst_ms > o->worst_ms) {
            o->worst_ms = b->worst_ms;
            memcpy(o->worst_zone_ms, b->worst_zone_ms, sizeof o->worst_zone_ms);
            o->worst_where = b->worst_where ? b->worst_where : "";
        }
    }
}

s32 perfhud_top(const f32 *ms, s32 *idx, s32 n)
{
    s32 k = 0;
    for (s32 z = 0; z < PH_COUNT && n > 0; z++) {
        if (ms[z] < 0.05F) continue;
        s32 i;
        if (k < n) i = k++;
        else if (ms[z] > ms[idx[n - 1]]) i = n - 1;   // (the smallest kept drops out)
        else continue;
        while (i > 0 && ms[idx[i - 1]] < ms[z]) idx[i] = idx[i - 1], i--;
        idx[i] = z;
    }
    return k;
}

// --- drawing ---------------------------------------------------------------------------------------------------------------

// A zone's colour by its ms in tenths (0: nothing drawn): dark blue through green and yellow to red and magenta, doubling each step.
static u32 zone_rgba(u16 t)
{
    static const u16 kAt[] = { 1, 5, 10, 20, 40, 80, 160, 330 };   // 0.1 0.5 1 2 4 8 16 33 ms
    static const u8 kCol[][3] = { { 30, 45, 100 }, { 40, 85, 185 }, { 30, 160, 165 }, { 60, 190, 70 },
                                  { 230, 210, 40 }, { 245, 135, 20 }, { 235, 40, 30 }, { 255, 60, 225 } };
    s32 b = -1;
    for (s32 i = 0; i < 8 && t >= kAt[i]; i++) b = i;
    return b < 0 ? 0 : ui_rgba(kCol[b][0], kCol[b][1], kCol[b][2], 235);
}

// The interval row's colour: on time (green), over the target, over 2x, over 100 ms, over 250 ms.
static u32 interval_rgba(u16 iv, u16 tgt)
{
    const f32 ms = (f32)iv * 0.1F, t = (f32)tgt * 0.1F;
    if (ms > 250.0F) return ui_rgba(255, 60, 225, 240);
    if (ms > 100.0F) return ui_rgba(235, 40, 30, 240);
    if (ms > t * 2.0F) return ui_rgba(245, 135, 20, 240);
    if (ms > t * (1.0F + PERFHUD_OVER_FRAC)) return ui_rgba(230, 210, 40, 240);
    return ui_rgba(40, 120, 50, 200);
}

#define TH 1.8F      // the text lines' glyph height (the full HUD's)
#define LH 2.6F      // their pitch
#define RH 1.7F      // a heatmap row's pitch
#define RL 1.1F      // a row label's glyph height
#define CW 0.45F     // a column's width
#define PAD 1.0F

typedef u32 (*PhColFn)(s32 i, s32 row);
static u32 col_zone(s32 i, s32 row) { return zone_rgba(H.col[i][row]); }
static u32 col_interval(s32 i, s32 row) { (void)row; return interval_rgba(H.iv[i], H.tgt[i]); }
static u32 col_bake(s32 i, s32 row) { (void)row; return H.bake[i] ? ui_rgba(170, 120, 255, 220) : 0; }

// One heatmap row: runs of the same colour merged into one rect (oldest frame at the left).
static void draw_row(UiDrawList *dl, f32 x, f32 y, s32 row, PhColFn fn)
{
    const s32 off = PERFHUD_COLS - H.n;   // (a heatmap not yet full fills from the right)
    u32 run = 0;
    s32 from = 0;
    for (s32 k = 0; k <= H.n; k++) {
        const u32 c = k < H.n ? fn((H.head + k) % PERFHUD_COLS, row) : 0xFFFFFFFFu;
        if (c == run) continue;
        if (run) uidl_rect(dl, x + (f32)(off + from) * CW, y, (f32)(k - from) * CW, RH - 0.15F, run);
        run = c == 0xFFFFFFFFu ? 0 : c, from = k;
    }
}

// Text longer than a command holds (UI_TEXT_MAX - 1 bytes): in pieces, the stroke font's fixed advance placing each.
static void text_long(UiDrawList *dl, f32 x, f32 y, f32 h, u32 c, const char *s)
{
    char piece[UI_TEXT_MAX];
    for (size_t at = 0, len = strlen(s); at < len; at += UI_TEXT_MAX - 1) {
        snprintf(piece, sizeof piece, "%s", s + at);
        uidl_text(dl, x + (f32)at * h * UI_TEXT_ADVANCE, y, h, c, piece);
    }
}

static void top_line(char *out, size_t n, const char *head, const f32 *ms)
{
    s32 idx[3];
    const s32 k = perfhud_top(ms, idx, 3);
    size_t at = (size_t)snprintf(out, n, "%s", head);
    for (s32 i = 0; i < k && at < n; i++) at += (size_t)snprintf(out + at, n - at, " %s %.1f", kPhZoneNames[idx[i]], (double)ms[idx[i]]);
}

void perfhud_draw(UiDrawList *dl, f32 x1, f32 y0)
{
    if (H.mode == PERFHUD_OFF) return;
    PerfHudStats st;
    perfhud_stats(&st);
    const bool full = H.mode == PERFHUD_FULL;
    const f32 th = full ? TH : TH * 0.75F, lh = full ? LH : LH * 0.75F;   // (the text lines only: smaller)
    const f32 label_w = 8.0F * RL * UI_TEXT_ADVANCE + 0.8F, map_w = (f32)PERFHUD_COLS * CW;
    const f32 w = PAD * 2.0F + (full ? label_w + map_w : 46.0F * th * UI_TEXT_ADVANCE);
    const f32 h = PAD * 2.0F + (full ? 6.0F : 5.0F) * lh + (full ? (f32)(PH_COUNT + 2) * RH + 0.6F : 0.0F);
    const f32 x0 = x1 - w, tx = x0 + PAD;
    uidl_rect(dl, x0, y0, w, h, ui_rgba(0, 0, 0, 215));
    const u32 white = ui_rgba(235, 235, 235, 255), dim = ui_rgba(170, 170, 170, 255);
    const u32 warn = st.last10.over2x ? ui_rgba(255, 150, 60, 255) : st.last10.over ? ui_rgba(240, 220, 80, 255) : ui_rgba(120, 230, 120, 255);
    char ln[160];
    f32 y = y0 + PAD;
    snprintf(ln, sizeof ln, "%5.1f FPS %6.1f MS  TARGET %.1f", (double)st.fps, (double)st.frame_ms, (double)st.target_ms);
    uidl_text(dl, tx, y, th, warn, ln), y += lh;
    snprintf(ln, sizeof ln, "        >%-5.1f >2X   >100  >250", (double)(st.target_ms * (1.0F + PERFHUD_OVER_FRAC)));
    uidl_text(dl, tx, y, th, dim, ln), y += lh;
    snprintf(ln, sizeof ln, "TOTAL  %6u %5u %5u %5u", st.total.over, st.total.over2x, st.total.over100, st.total.over250);
    uidl_text(dl, tx, y, th, white, ln), y += lh;
    snprintf(ln, sizeof ln, "10 S   %6u %5u %5u %5u", st.last10.over, st.last10.over2x, st.last10.over100, st.last10.over250);
    uidl_text(dl, tx, y, th, warn, ln), y += lh;
    if (full) {
        y += 0.3F;
        const f32 mx = tx + label_w;
        uidl_text(dl, tx, y + 0.1F, RL, dim, "frame");
        draw_row(dl, mx, y, 0, col_interval), y += RH;
        for (s32 z = 0; z < PH_COUNT; z++) {
            uidl_text(dl, tx, y + 0.1F, RL, dim, kPhZoneNames[z]);
            uidl_rect(dl, mx, y + RH - 0.2F, map_w, 0.05F, ui_rgba(255, 255, 255, 18));   // (the row's guide)
            draw_row(dl, mx, y, z, col_zone), y += RH;
        }
        uidl_text(dl, tx, y + 0.1F, RL, dim, "bakechld");
        draw_row(dl, mx, y, 0, col_bake), y += RH;
        y += 0.3F;
        top_line(ln, sizeof ln, "NOW", st.zone_ms);
        text_long(dl, tx, y, th, white, ln), y += lh;
    }
    if (st.worst_ms > 0.0F) {
        char head[40];
        snprintf(head, sizeof head, "WORST %.0f %s:", (double)st.worst_ms, st.worst_where);
        top_line(ln, sizeof ln, head, st.worst_zone_ms);
        text_long(dl, tx, y, th, warn, ln);
    }
}

void perfhud_summary(char *out, size_t n)
{
    if (!H.total.frames) {
        if (n) out[0] = 0;
        return;
    }
    snprintf(out, n, "perfhud: %u frames, %u over the target (+%.0f%%), %u over 2x, %u over 100 ms, %u over 250 ms", H.total.frames, H.total.over,
             (double)PERFHUD_OVER_FRAC * 100.0, H.total.over2x, H.total.over100, H.total.over250);
}
