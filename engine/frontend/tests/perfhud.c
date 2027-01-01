// perfhud — the performance overlay's counters (perfhud.h) on a made-up clock: what counts as over the target, the 10 s window,
// the zones and "other", the worst frame, the top list, and that the draw stays within the draw list.
#include <stdio.h>
#include <string.h>

#include "perfhud.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define NEAR(a, b) ((a) - (b) < 0.01F && (b) - (a) < 0.01F)

#define MS 1000000ull
#define TARGET 16666667ull
static u64 clk;

// one frame `ms` long with `sim` ms of ticks and `swap` ms of swap (the rest is "other")
static void frame(f64 ms, f64 sim, f64 swap, const char *where)
{
    perfhud_begin(clk, TARGET, where, false);
    perfhud_add(PH_SIM, (u64)(sim * 1e6));
    perfhud_add(PH_SWAP, (u64)(swap * 1e6));
    clk += (u64)(ms * 1e6);
}

int main(void)
{
    static UiDrawList dl;
    // off: nothing is charged, nothing is counted, nothing is drawn
    perfhud_init(NULL);
    CHECK(!g_perfhud_on && perfhud_mode() == PERFHUD_OFF && !perfhud_env_set());
    clk = 1000 * MS;
    for (int i = 0; i < 10; i++) frame(50.0, 1.0, 1.0, "match");
    PerfHudStats st;
    perfhud_stats(&st);
    CHECK(st.total.frames == 0);
    perfhud_draw(&dl, 320.0F, 0.0F);
    CHECK(dl.count == 0);
    perfhud_init("0");
    CHECK(!g_perfhud_on && perfhud_env_set());

    // on from the environment: 60 steady frames, then one of each kind of long one
    perfhud_init("1");
    CHECK(g_perfhud_on && perfhud_mode() == PERFHUD_FULL && perfhud_env_set());
    for (int i = 0; i < 60; i++) frame(16.7, 3.0, 12.0, "match");   // (a vsync's jitter: not over the target)
    frame(19.0, 3.0, 12.0, "match");    // over 16.7 but within +25%: on time
    frame(22.0, 3.0, 12.0, "match");    // over the target
    frame(40.0, 30.0, 8.0, "match");    // over 2x
    frame(120.0, 2.0, 8.0, "css");      // over 100 ms: mostly "other"
    frame(300.0, 280.0, 8.0, "loading");// over 250 ms
    frame(16.7, 3.0, 12.0, "match");    // (closes the one before)
    perfhud_stats(&st);
    CHECK(st.total.frames == 65);
    CHECK(st.total.over == 4 && st.total.over2x == 3 && st.total.over100 == 2 && st.total.over250 == 1);
    CHECK(st.last10.over == 4 && st.last10.over250 == 1);
    CHECK(NEAR(st.frame_ms, 300.0F) && NEAR(st.target_ms, 16.667F));
    CHECK(NEAR(st.zone_ms[PH_SIM], 280.0F) && NEAR(st.zone_ms[PH_SWAP], 8.0F) && NEAR(st.zone_ms[PH_OTHER], 12.0F));
    CHECK(NEAR(st.worst_ms, 300.0F) && !strcmp(st.worst_where, "loading") && NEAR(st.worst_zone_ms[PH_SIM], 280.0F));
    CHECK(st.fps > 20.0F && st.fps < 60.0F);   // (smoothed: the long frames pulled it down, not to their rate)
    s32 idx[3];
    CHECK(perfhud_top(st.zone_ms, idx, 3) == 3 && idx[0] == PH_SIM && idx[1] == PH_OTHER && idx[2] == PH_SWAP);
    CHECK(perfhud_top(st.zone_ms, idx, 1) == 1 && idx[0] == PH_SIM);

    // the draw: a panel, text and the heatmap's runs, within the draw list
    dl.count = 0;
    perfhud_draw(&dl, 320.0F, 0.0F);
    CHECK(dl.count > 20 && dl.count < UI_DL_MAX / 2);
    f32 minx = 1e9F, maxx = -1e9F;
    for (s32 i = 0; i < dl.count; i++) {
        if (dl.cmd[i].x < minx) minx = dl.cmd[i].x;
        if (dl.cmd[i].kind == UI_CMD_RECT && dl.cmd[i].x + dl.cmd[i].w > maxx) maxx = dl.cmd[i].x + dl.cmd[i].w;
    }
    CHECK(maxx <= 320.01F && minx > 150.0F);   // (the top-right corner, well under half the screen wide)
    // the text mode: fewer commands, no heatmap
    perfhud_cycle();
    CHECK(perfhud_mode() == PERFHUD_TEXT && g_perfhud_on);
    const s32 full_n = dl.count;
    dl.count = 0;
    perfhud_draw(&dl, 320.0F, 0.0F);
    CHECK(dl.count > 3 && dl.count < full_n);

    // 10 s later the window has forgotten the long frames; the totals haven't
    clk += 11000 * MS;
    frame(16.7, 3.0, 12.0, "match");
    frame(16.7, 3.0, 12.0, "match");
    perfhud_stats(&st);
    CHECK(st.last10.over == 1 && st.last10.over250 == 1);   // (the frame that closed across the gap: 11 s long)
    clk += 1000 * MS;
    for (int i = 0; i < 3; i++) frame(16.7, 3.0, 12.0, "match");
    clk += 10000 * MS;
    for (int i = 0; i < 3; i++) frame(16.7, 3.0, 12.0, "match");
    perfhud_stats(&st);
    CHECK(st.last10.over == 1 && st.last10.frames >= 1 && st.last10.frames <= 3);
    CHECK(st.total.over == 7);   // (the 4, and the three frames that closed across the gaps)

    // the reset (Ctrl+F11): everything zeroed, the mode kept
    perfhud_reset();
    perfhud_stats(&st);
    CHECK(st.total.frames == 0 && st.last10.frames == 0 && st.worst_ms == 0.0F && perfhud_mode() == PERFHUD_TEXT);
    // off and on again: counting starts over
    perfhud_cycle();
    CHECK(!g_perfhud_on);
    frame(500.0, 1.0, 1.0, "match");
    perfhud_cycle();
    CHECK(perfhud_mode() == PERFHUD_FULL);
    frame(16.7, 1.0, 1.0, "match");
    frame(16.7, 1.0, 1.0, "match");
    perfhud_stats(&st);
    CHECK(st.total.frames == 1 && st.total.over == 0);
    char sum[256];
    perfhud_summary(sum, sizeof sum);
    CHECK(strstr(sum, "1 frames") != NULL);

    if (fails) return 1;
    printf("perfhud: ok\n");
    return 0;
}
