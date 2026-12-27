// drawlog.c — the per-draw log of armed frames (drawlog.h).
#include "drawlog.h"
#include "gfx_pipeline.h"

#include <SDL3/SDL.h>
#include <stdio.h>

static FILE *g_f;
static int g_state;   // 0 not looked at, 1 open, -1 off
static bool g_armed;
static u64 g_tick;
static u32 g_serial;

bool drawlog_enabled(void)
{
    if (g_state == 0) {
        const char *p = SDL_getenv("SM_DRAWLOG");
        g_f = p && p[0] ? fopen(p, "w") : NULL;
        g_state = g_f ? 1 : -1;
        if (p && p[0] && !g_f) SDL_Log("drawlog: cannot write %s", p);
    }
    return g_state > 0;
}

void drawlog_arm(u64 tick)
{
    if (!drawlog_enabled()) return;
    g_armed = true;
    g_tick = tick;
    fprintf(g_f, "F t=%llu\n", (unsigned long long)tick);
}

void drawlog_disarm(void)
{
    if (!g_armed) return;
    g_armed = false;
    fflush(g_f);
}

bool drawlog_armed(void) { return g_armed; }

void drawlog_pass(u32 serial, u32 w, u32 h, int fmt, bool depth, bool cleared)
{
    if (!g_armed) return;
    g_serial = serial;
    fprintf(g_f, "P t=%llu s=%u rt=%ux%u fmt=%d z=%d cl=%d\n", (unsigned long long)g_tick, serial, w, h, fmt, depth ? 1 : 0, cleared ? 1 : 0);
}

void drawlog_draw(const char *kind, u32 count, const struct GfxState *st, const char *tex, const char *label)
{
    if (!g_armed) return;
    fprintf(g_f, "D t=%llu s=%u k=%s n=%u", (unsigned long long)g_tick, g_serial, kind, count);
#ifdef SM_GPU   // (GfxState is the SDL_GPU backend's: a build without it has only the GL draws, which pass no state)
    if (st) {
        fprintf(g_f, " dt=%d dw=%d df=%d cull=%d cm=%x", st->depth_test ? 1 : 0, st->depth_write ? 1 : 0, (int)st->depth_func, (int)st->cull,
                st->color_mask ? st->color_mask : 0xF);
        if (st->blend)
            fprintf(g_f, " bl=%d:%d:%d/%d:%d:%d", (int)st->color_op, (int)st->src_color, (int)st->dst_color, (int)st->alpha_op, (int)st->src_alpha,
                    (int)st->dst_alpha);
        else
            fprintf(g_f, " bl=0");
    }
#else
    (void)st;
#endif
    if (tex && tex[0]) fprintf(g_f, " tx=%s", tex);
    if (label && label[0]) fprintf(g_f, " l=%s", label);
    fputc('\n', g_f);
}

void drawlog_line(const char *text)
{
    if (!g_armed || !text) return;
    fputs(text, g_f);
    fputc('\n', g_f);
}

u64 drawlog_tick(void) { return g_tick; }
