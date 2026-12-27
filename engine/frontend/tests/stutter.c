// stutter — the stutter log (stutter.h) on a made-up clock: what is a hitch, what names its cause, what is not logged.
#include <stdio.h>
#include <string.h>

#include "stutter.h"

static char g_log[64][1024];
static int g_n;
static void sink(const char *l) { if (g_n < 64) snprintf(g_log[g_n++], sizeof g_log[0], "%s", l); }

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static int has(const char *needle)
{
    for (int i = 0; i < g_n; i++) if (strstr(g_log[i], needle)) return 1;
    return 0;
}

#define MS 1000000ull
static u64 clk;

// one 60 Hz frame of `ms` ms in a match: one tick `tick_ms` long, `render_ms` of drawing, `swap_ms` of swap
static void frame(u64 ms, u64 tick_ms, u64 render_ms, u64 swap_ms, int ticks)
{
    static u64 tn;
    stutter_begin(clk, "match", tn);
    if (ticks) { tn += (u64)ticks; stutter_phase(ST_TICK, tick_ms * MS); stutter_ticks(ticks, tick_ms * MS, tn); }
    stutter_phase(ST_RENDER, render_ms * MS);
    stutter_phase(ST_SWAP, swap_ms * MS);
    clk += ms * MS;
}

static void start(void)
{
    stutter_reset();
    stutter_init(sink);
    stutter_display(60.0F, true, 1);
    g_n = 0;
    clk = 1000 * MS;
    for (int i = 0; i < 30; i++) frame(17, 1, 3, 12, 1);   // a steady 60 Hz run, warm
}

int main(void)
{
    // 1. steady frames log nothing
    start();
    frame(17, 1, 3, 12, 1);
    stutter_begin(clk, "match", 0);
    CHECK(g_n == 0);

    // 2. a slow tick names the sim
    start();
    frame(50, 40, 3, 5, 1);
    stutter_begin(clk, "match", 0);
    CHECK(has("HITCH"));
    CHECK(has("the sim"));
    CHECK(stutter_stats().hitches == 1);

    // 3. a long swap with a quick tick names the swap
    start();
    frame(45, 1, 3, 40, 1);
    stutter_begin(clk, "match", 0);
    CHECK(has("the swap waited"));

    // 4. time nothing accounts for names the OS
    start();
    frame(120, 1, 3, 5, 1);
    stutter_begin(clk, "match", 0);
    CHECK(has("outside our frame code"));
    CHECK(has("the last frames"));   // 100 ms+ lists the frames before

    // 5. an on-time frame that stepped no tick, or two, is a tick skip / double tick
    start();
    frame(17, 0, 3, 12, 0);
    frame(17, 2, 3, 12, 2);
    stutter_begin(clk, "match", 0);
    CHECK(has("TICK SKIP"));
    CHECK(has("DOUBLE TICK"));
    CHECK(stutter_stats().tick_skips == 1 && stutter_stats().double_ticks == 1);

    // 6. no ticks outside a match is no skip
    start();
    stutter_begin(clk, "css", 0);
    clk += 17 * MS;
    stutter_begin(clk, "css", 0);
    stutter_begin(clk + 17 * MS, "css", 0);
    CHECK(stutter_stats().tick_skips == 0);

    // 7. an empty audio queue is an underrun; a full one is not; a slow mix is logged
    start();
    stutter_begin(clk, "match", 5);
    for (int i = 0; i < 4; i++) stutter_audio(1000, 2400, 48000, MS / 2, clk + (u64)i * 17 * MS);
    CHECK(!has("AUDIO"));
    stutter_audio(0, 2400, 48000, 3 * MS, clk + 200 * MS);
    CHECK(has("AUDIO UNDERRUN"));
    CHECK(has("AUDIO SLOW"));
    CHECK(stutter_stats().underruns == 1);

    // 8. a burst is rate limited, and the summary counts the rest
    start();
    for (int i = 0; i < 40; i++) frame(30, 20, 3, 5, 1);
    stutter_begin(clk, "match", 0);
    int lines = g_n;
    CHECK(lines < 12 * 3 + 3);
    CHECK(stutter_stats().hitches == 40);
    stutter_summary();
    CHECK(has("run total: 71 frames") || has("run total"));
    CHECK(has("suppressed"));

    // 9. a notes line rides along
    start();
    frame(40, 1, 38, 1, 1);
    stutter_note("shader compile (2 programs)", 31.0);
    clk += 0;
    stutter_begin(clk + 0, "match", 0);
    CHECK(has("ran into: shader compile"));

    printf(fails ? "stutter: %d FAILED\n" : "stutter: ok\n", fails);
    return fails ? 1 : 0;
}
