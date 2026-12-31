// gpuprof.c — GPU timer queries per section, CPU time per phase (gpuprof.h).
#include "gpuprof.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gl_api.h"

#define GP_QUERIES 1

#define GPUPROF_RING 4   // frames in flight before a frame's queries are read
#define GP_MAXQ 512      // section switches a frame (the select screen's text batches switch twice each)

static const char *kNames[GP_N] = { "clear",        "stage bg",       "stage",         "offscreen",   "shadows",
                                    "ftr ssb64",    "ftr melee",      "ftr brawl",     "ftr sm4sh",   "ftr ult",
                                    "stage fg",     "effects",        "debug draw",    "ui/css",
                                    "hud",          "shell/theme",    "imgui",         "assets",
                                    "shell bg",     "css backdrop",   "css grid",      "css panels",  "css cursors",
                                    "css post",     "text" };
static const char *kCpu[GPC_N] = { "sim tick", "render submit", "swap", "frame" };

typedef struct GpFrame {
#if GP_QUERIES
    GLuint q[GP_MAXQ];
#endif
    s8 sec[GP_MAXQ];
    u32 n;
    bool pending;
} GpFrame;

static struct {
    int on;   // -1 unknown, 0 off, 1 on
    bool queries;   // GPU timer queries (not with SM_GPU_PROF=cpu)
    GpFrame f[GPUPROF_RING];
    u32 cur;            // the frame being recorded
    bool in_frame;
    GpSection sec;      // the current section (GP_NONE: none open)
    u64 sec_t0;         // when it began (CPU)
    f64 cpu_sec[GP_N], last_cpu_sec[GP_N];   // this frame's / the last frame's CPU time per section
    f64 cpu_sec_sum[GP_N];                   // the CPU time per section, summed since the last report
    f64 gpu_ns[GP_N];   // sums since the last report
    u32 gpu_frames;     // frames whose queries were read
    u32 frames;
    u32 dropped;        // frames whose queries weren't ready on their turn (skipped, never waited on)
    f64 frame_gpu_max;
    f64 cpu_ns[GPC_N];
    u32 cpu_n[GPC_N];
    f64 cpu_max[GPC_N];
} s_gp = { .on = -1, .sec = GP_NONE };

bool gpuprof_on(void)
{
    if (s_gp.on < 0) {
        const char *e = SDL_getenv("SM_GPU_PROF");
        s_gp.on = e && *e && strcmp(e, "0") ? 1 : 0;
        s_gp.queries = s_gp.on && GP_QUERIES && strcmp(e, "cpu") && gfx_backend_is_gl();   // (GL timer queries; the gpu backend has none: CPU phases only)
#if GP_QUERIES
        if (s_gp.queries)
            for (int i = 0; i < GPUPROF_RING; i++) glGenQueries(GP_MAXQ, s_gp.f[i].q);
#endif
    }
    return s_gp.on == 1;
}

// Read a finished frame's queries into the sums (all or nothing: never waits).
static void collect(GpFrame *f)
{
    if (!f->pending) return;
    f->pending = false;
#if GP_QUERIES
    if (!f->n || !s_gp.queries) return;
    GLint avail = 0;
    glGetQueryObjectiv(f->q[f->n - 1], GL_QUERY_RESULT_AVAILABLE, &avail);
    if (!avail) {
        s_gp.dropped++;
        // (its queries are still busy: drained once so a reuse doesn't begin a running query)
        for (u32 i = 0; i < f->n; i++) {
            GLuint64 v;
            glGetQueryObjectui64v(f->q[i], GL_QUERY_RESULT, &v);
        }
        return;
    }
    f64 tot = 0;
    for (u32 i = 0; i < f->n; i++) {
        GLuint64 v = 0;
        glGetQueryObjectui64v(f->q[i], GL_QUERY_RESULT, &v);
        s_gp.gpu_ns[(int)f->sec[i]] += (f64)v;
        tot += (f64)v;
    }
    if (tot > s_gp.frame_gpu_max) s_gp.frame_gpu_max = tot;
    s_gp.gpu_frames++;
#endif
}

void gpuprof_frame_begin(void)
{
    if (!gpuprof_on()) return;
    s_gp.cur = (s_gp.cur + 1) % GPUPROF_RING;
    GpFrame *f = &s_gp.f[s_gp.cur];
    collect(f);   // the frame recorded GPUPROF_RING frames ago
    f->n = 0;
    s_gp.in_frame = true;
    s_gp.sec = GP_NONE;
    memset(s_gp.cpu_sec, 0, sizeof s_gp.cpu_sec);
}

GpSection gpuprof_section(GpSection s)
{
    GpSection was = s_gp.sec;
    if (s_gp.on != 1 || !s_gp.in_frame || s == s_gp.sec) return was;
    u64 now = SDL_GetTicksNS();
    if (s_gp.sec != GP_NONE) s_gp.cpu_sec[s_gp.sec] += (f64)(now - s_gp.sec_t0);
    s_gp.sec_t0 = now;
#if GP_QUERIES
    GpFrame *f = &s_gp.f[s_gp.cur];
    if (!s_gp.queries) {
        s_gp.sec = s;
        return was;
    }
    if (s_gp.sec != GP_NONE) glEndQuery(GL_TIME_ELAPSED);
    if (s != GP_NONE && f->n < GP_MAXQ) {
        f->sec[f->n] = (s8)s;
        glBeginQuery(GL_TIME_ELAPSED, f->q[f->n++]);
        s_gp.sec = s;
    } else {
        s_gp.sec = GP_NONE;
    }
#else
    s_gp.sec = s;
#endif
    return was;
}

void gpuprof_frame_end(void)
{
    if (s_gp.on != 1 || !s_gp.in_frame) return;
    gpuprof_section(GP_NONE);
    memcpy(s_gp.last_cpu_sec, s_gp.cpu_sec, sizeof s_gp.cpu_sec);
    for (int i = 0; i < GP_N; i++) s_gp.cpu_sec_sum[i] += s_gp.cpu_sec[i];
    s_gp.f[s_gp.cur].pending = true;
    s_gp.in_frame = false;
    s_gp.frames++;
}

void gpuprof_cpu_add(GpCpu c, u64 ns)
{
    if (s_gp.on != 1) return;
    s_gp.cpu_ns[c] += (f64)ns;
    s_gp.cpu_n[c]++;
    if ((f64)ns > s_gp.cpu_max[c]) s_gp.cpu_max[c] = (f64)ns;
}

u32 gpuprof_frames(void) { return s_gp.frames; }

void gpuprof_last_cpu(char *out, size_t n)
{
    size_t o = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < GP_N && o < n; i++)
        if (s_gp.last_cpu_sec[i] >= 100000.0)   // (over 0.1 ms)
            o += (size_t)snprintf(out + o, n - o, " %s %.2f", kNames[i], s_gp.last_cpu_sec[i] * 1e-6);
}

void gpuprof_report(const char *label)
{
    if (s_gp.on != 1) return;
    char line[1024];
    size_t o = 0;
    f64 tot = 0;
    u32 n = s_gp.gpu_frames ? s_gp.gpu_frames : 1;
    for (int i = 0; i < GP_N; i++) tot += s_gp.gpu_ns[i];
    o += (size_t)snprintf(line + o, sizeof line - o, "gpuprof %s: gpu %.2f ms/frame (worst %.2f, %u frames, %u dropped):", label ? label : "",
                          tot / n * 1e-6, s_gp.frame_gpu_max * 1e-6, s_gp.gpu_frames, s_gp.dropped);
    for (int i = 0; i < GP_N && o < sizeof line; i++)
        if (s_gp.gpu_ns[i] / n >= 1000.0)   // (sections under a microsecond left out)
            o += (size_t)snprintf(line + o, sizeof line - o, " %s %.2f", kNames[i], s_gp.gpu_ns[i] / n * 1e-6);
    if (s_gp.queries) SDL_Log("%s", line);
    o = 0;
    o += (size_t)snprintf(line + o, sizeof line - o, "gpuprof %s: cpu ms (avg/worst):", label ? label : "");
    for (int i = 0; i < GPC_N && o < sizeof line; i++)
        if (s_gp.cpu_n[i])
            o += (size_t)snprintf(line + o, sizeof line - o, " %s %.3f/%.3f", kCpu[i], s_gp.cpu_ns[i] / s_gp.cpu_n[i] * 1e-6,
                                  s_gp.cpu_max[i] * 1e-6);
    SDL_Log("%s", line);
    o = 0;   // each section's main-thread time (its calls; on the gpu backend, the recording of its commands)
    const u32 nf = s_gp.frames ? s_gp.frames : 1;
    o += (size_t)snprintf(line + o, sizeof line - o, "gpuprof %s: cpu ms/frame by section (%u frames):", label ? label : "", s_gp.frames);
    for (int i = 0; i < GP_N && o < sizeof line; i++)
        if (s_gp.cpu_sec_sum[i] / nf >= 1000.0)
            o += (size_t)snprintf(line + o, sizeof line - o, " %s %.3f", kNames[i], s_gp.cpu_sec_sum[i] / nf * 1e-6);
    SDL_Log("%s", line);
    memset(s_gp.cpu_sec_sum, 0, sizeof s_gp.cpu_sec_sum);
    memset(s_gp.gpu_ns, 0, sizeof s_gp.gpu_ns);
    memset(s_gp.cpu_ns, 0, sizeof s_gp.cpu_ns);
    memset(s_gp.cpu_n, 0, sizeof s_gp.cpu_n);
    memset(s_gp.cpu_max, 0, sizeof s_gp.cpu_max);
    s_gp.gpu_frames = s_gp.frames = s_gp.dropped = 0;
    s_gp.frame_gpu_max = 0;
}

