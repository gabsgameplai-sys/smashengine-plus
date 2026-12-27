// The governor's frame rate below its ladder (app/perfgov.c, research/perf/render_decouple.md): synthetic matches of frames with a
// fixed main-thread and GPU cost, the GL timings stubbed. A GPU-bound frame walks the ladder to its end first, then 30 and 20 fps; a
// main-thread-bound one goes to 30 at once and keeps its level; a frame that fits comes back up; a pin is never changed; bursts on a
// fast machine (the Windows PC's Ultimate) take no step.
#include <stdio.h>
#include <string.h>

#include "../perfgov.h"

static f32 s_gpu = -1.0F;
f32 perfgl_gpu_ms(void) { return s_gpu; }
const char *perfgl_renderer(void) { return "test renderer"; }
bool perfgl_probe(f32 *fill_ms, f32 *submit_ms)
{
    *fill_ms = 20.0F, *submit_ms = 8.0F;
    return true;
}

static int fails;
#define CHECK(c) do { if (!(c)) printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), fails++; } while (0)

// `n` frames of a live match of game 2 at cpu / gpu ms (every 10th frame `burst` ms of CPU instead when burst > 0), then one menus
// frame (the match's end).
static void match(LocalSettings *s, u32 n, f32 cpu, f32 gpu, f32 burst)
{
    for (u32 i = 0; i < n; i++) {
        const f32 c = burst > 0.0F && i % 4 == 0 ? burst : cpu;
        s_gpu = gpu < 0.0F ? -1.0F : gpu;
        const PerfKnobs k = perfgov_knobs(s, 2);
        const f32 iv = (c > gpu ? c : gpu) > 16.7F * (f32)k.frame_div ? (c > gpu ? c : gpu) : 16.7F * (f32)k.frame_div;
        const PerfFrame f = { 2, true, c, s_gpu, iv };
        perfgov_frame(s, &f);
    }
    const PerfFrame end = { -1, true, 1.0F, s_gpu, 16.7F };
    perfgov_frame(s, &end);
}

static void fresh(LocalSettings *s)
{
    memset(s, 0, sizeof *s);
    s->perf_tier = -1;
    for (int g = 0; g < PERF_GAMES; g++) s->perf_level[g] = -1;
    perfgov_init(s, true, false);   // (the stub probe: tier LOW, level 4)
}

int main(void)
{
    LocalSettings s;
    fresh(&s);
    CHECK(perfgov_tier(&s) == PERF_TIER_LOW && perfgov_level(&s, 2) == 4 && perfgov_knobs(&s, 2).frame_div == 1);
    // GPU-bound at 30 ms whatever the level (the laptop's Ultimate): the ladder's levels 5 and 6, then 30 fps, which holds it
    match(&s, 6000, 8.0F, 30.0F, 0.0F);
    printf("  gpu-bound 30 ms: level %d, frame_div %d\n", (int)perfgov_level(&s, 2), (int)perfgov_knobs(&s, 2).frame_div);
    CHECK(perfgov_level(&s, 2) == 6 && perfgov_knobs(&s, 2).frame_div == 2);
    // ... at 40 ms: 20 fps
    match(&s, 3000, 8.0F, 40.0F, 0.0F);
    CHECK(perfgov_knobs(&s, 2).frame_div == 3);
    // the next matches fit 60 again (10 ms): back to 60 before any level steps up
    for (int m = 0; m < 6; m++) match(&s, 3000, 6.0F, 10.0F, 0.0F);
    printf("  then 10 ms: level %d, frame_div %d\n", (int)perfgov_level(&s, 2), (int)perfgov_knobs(&s, 2).frame_div);
    CHECK(perfgov_knobs(&s, 2).frame_div == 1);
    // the main thread at 24 ms, the GPU following it (a CPU-paced frame): 30 fps at once, the level kept (its knobs are GPU work)
    fresh(&s);
    s.perf_level[2] = 0;
    match(&s, 3000, 24.0F, 24.5F, 0.0F);
    printf("  cpu-bound 24 ms: level %d, frame_div %d\n", (int)perfgov_level(&s, 2), (int)perfgov_knobs(&s, 2).frame_div);
    CHECK(perfgov_level(&s, 2) == 0 && perfgov_knobs(&s, 2).frame_div == 2);
    // a fast machine's bursts (12 ms frames, every 4th 30 ms: the PC's Ultimate): no step at all
    fresh(&s);
    s.perf_level[2] = 0;
    match(&s, 6000, 12.0F, 12.2F, 30.0F);
    CHECK(perfgov_level(&s, 2) == 0 && perfgov_knobs(&s, 2).frame_div == 1);
    // a pin: 30 fps whatever, and the ladder judges against 33 ms (25 ms GPU fits: no step down)
    fresh(&s);
    s.q_fps = 2;
    s.perf_level[2] = 0;
    match(&s, 3000, 8.0F, 25.0F, 0.0F);
    CHECK(perfgov_knobs(&s, 2).frame_div == 2 && perfgov_level(&s, 2) == 0);
    s.q_fps = 1;   // ... 60 pinned: never below it, the ladder does what it can
    match(&s, 6000, 8.0F, 45.0F, 0.0F);
    CHECK(perfgov_knobs(&s, 2).frame_div == 1 && perfgov_level(&s, 2) == 6);
    // the menus always draw every tick
    s.q_fps = 0;
    CHECK(perfgov_knobs(&s, -1).frame_div == 1);
    printf(fails ? "perfgov: %d failures\n" : "perfgov: ok\n", fails);
    return fails ? 1 : 0;
}
