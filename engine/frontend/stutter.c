// stutter.c — the stutter log (stutter.h).
#include "stutter.h"

#include "crashlog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RING 16
#define NOTES 6
#define WINDOW_NS 10000000000ull
#define MAX_LINES_PER_SEC 12
#define WINDOW_DTS 2048
#define WARMUP_FRAMES 5

typedef struct Frame {
    u64 begin, dt;
    u64 ph[ST_N];
    s32 ticks;
    u64 tick_max, tick_no;
    const char *where;
    char note[NOTES][48];
    f64 note_ms[NOTES];
    s32 nnotes;
    s32 audio_queue_ms;   // the device queue at this frame's top-up (-1 none)
    u32 flags;
} Frame;

enum { F_HITCH = 1, F_SKIP = 2, F_DOUBLE = 4, F_UNDERRUN = 8 };

static struct {
    StutterSink sink;
    bool off;
    u64 thresh_ns;               // SM_STUTTER_MS (0: from the refresh)
    f32 refresh_hz;
    bool paced;
    s32 vdiv;
    s32 div;                     // stutter_frame_div (0 / 1: every tick drawn)
    bool have_cur;
    Frame cur;
    Frame ring[RING];            // the finalised frames, newest at ring[(nring - 1) % RING]
    u32 nring;
    StutterStats total, win;
    f64 win_worst_ms;
    u64 win_start;
    f32 dts[WINDOW_DTS];
    u32 ndts;
    u64 sec_start;
    s32 lines_sec;
    u32 suppressed, win_suppressed;
    // the audio
    u64 audio_last_ns;
    u32 audio_calls;
    FILE *csv;
    bool csv_tried;
} g;

static void emit(const char *line)
{
    if (g.sink) g.sink(line);
    else fprintf(stderr, "%s\n", line);
}

void stutter_init(StutterSink sink)
{
    memset(&g, 0, sizeof g);
    g.sink = sink;
    const char *e = getenv("SM_STUTTER");
    g.off = e && e[0] == '0';
    e = getenv("SM_STUTTER_MS");
    if (e && atof(e) > 0.0) g.thresh_ns = (u64)(atof(e) * 1e6);
}

void stutter_reset(void)
{
    StutterSink s = g.sink;
    if (g.csv) fclose(g.csv);
    stutter_init(s);
}

void stutter_display(f32 refresh_hz, bool display_paced, s32 vdiv)
{
    g.refresh_hz = refresh_hz;
    g.paced = display_paced;
    g.vdiv = vdiv;
}

void stutter_frame_div(s32 div) { g.div = div > 1 ? div : 1; }

StutterStats stutter_stats(void)
{
    return g.total;
}

static f64 ms(u64 ns) { return (f64)ns * 1e-6; }

static f64 period_ms(void)
{
    return g.refresh_hz > 20.0F ? 1000.0 / (f64)g.refresh_hz : 1000.0 / 60.0;
}

static void write_csv(const Frame *f)
{
    if (!g.csv_tried) {
        g.csv_tried = true;
        const char *p = getenv("SM_STUTTER_CSV");
        if (p && p[0] && (g.csv = fopen(p, "w")) != NULL)
            fputs("tick,where,dt_ms,events,input,tick_ms,render,swap,audio,assets,shell,ticks,tick_max_ms,flags\n", g.csv);
    }
    if (!g.csv) return;
    fprintf(g.csv, "%llu,%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%.3f,%u\n", (unsigned long long)f->tick_no,
            f->where ? f->where : "", ms(f->dt), ms(f->ph[ST_EVENTS]), ms(f->ph[ST_INPUT]), ms(f->ph[ST_TICK]), ms(f->ph[ST_RENDER]),
            ms(f->ph[ST_SWAP]), ms(f->ph[ST_AUDIO]), ms(f->ph[ST_ASSETS]), ms(f->ph[ST_SHELL]), f->ticks, ms(f->tick_max), f->flags);
}

// Whether another detail line may go out this second (else it's counted into the summary).
static bool line_ok(u64 now)
{
    if (now - g.sec_start >= 1000000000ull) {
        g.sec_start = now;
        g.lines_sec = 0;
    }
    if (g.lines_sec >= MAX_LINES_PER_SEC) {
        g.suppressed++;
        g.win_suppressed++;
        return false;
    }
    g.lines_sec++;
    return true;
}

static const char *kPhaseName[ST_N] = { "events", "input", "tick", "render", "swap", "audio", "assets", "shell" };

// The biggest share of the frame, in words.
static void cause(const Frame *f, char *out, size_t n)
{
    u64 sum = 0;
    s32 top = 0;
    for (s32 p = 0; p < ST_N; p++) {
        sum += f->ph[p];
        if (f->ph[p] > f->ph[top]) top = p;
    }
    u64 unacc = f->dt > sum ? f->dt - sum : 0;
    if (unacc > f->ph[top] && unacc * 10 > f->dt * 4) {
        snprintf(out, n, "%.1f ms outside our frame code: the OS, a window move or resize, another process, or a debugger", ms(unacc));
        return;
    }
    switch (top) {
    case ST_TICK:
        snprintf(out, n, "the sim: %d tick%s took %.1f ms, the slowest %.1f ms", f->ticks, f->ticks == 1 ? "" : "s", ms(f->ph[ST_TICK]), ms(f->tick_max));
        break;
    case ST_SWAP:
        snprintf(out, n, "the swap waited %.1f ms: the display or compositor was late, or the GPU backed up (render itself %.1f ms)", ms(f->ph[ST_SWAP]), ms(f->ph[ST_RENDER]));
        break;
    case ST_RENDER:
        snprintf(out, n, "render took %.1f ms on the CPU (draw calls, uploads, shader builds)", ms(f->ph[ST_RENDER]));
        break;
    case ST_ASSETS:
        snprintf(out, n, "asset work on the main thread took %.1f ms (deliveries, model uploads)", ms(f->ph[ST_ASSETS]));
        break;
    default:
        snprintf(out, n, "%s took %.1f ms", kPhaseName[top], ms(f->ph[top]));
    }
}

static void phases(const Frame *f, char *out, size_t n)
{
    size_t k = 0;
    u64 sum = 0;
    for (s32 p = 0; p < ST_N && k < n; p++) {
        sum += f->ph[p];
        k += (size_t)snprintf(out + k, n - k, "%s%s %.1f", p ? ", " : "", kPhaseName[p], ms(f->ph[p]));
    }
    if (k < n) snprintf(out + k, n - k, ", unaccounted %.1f", ms(f->dt > sum ? f->dt - sum : 0));
}

static void notes_str(const Frame *f, char *out, size_t n)
{
    size_t k = 0;
    out[0] = 0;
    for (s32 i = 0; i < f->nnotes && k < n; i++)
        k += (size_t)snprintf(out + k, n - k, "%s%s %.1f ms", i ? "; " : "", f->note[i], f->note_ms[i]);
}

// The frames before the newest (compact): the context of a severe hitch.
static void dump_ring(u64 now)
{
    (void)now;
    char line[512];
    size_t k = (size_t)snprintf(line, sizeof line, "stutter:   the last frames, newest last (ms):");
    u32 have = g.nring < RING ? g.nring : RING;
    for (u32 i = have; i-- > 0 && k + 12 < sizeof line;) {
        const Frame *f = &g.ring[(g.nring - 1 - i) % RING];
        k += (size_t)snprintf(line + k, sizeof line - k, " %.1f", ms(f->dt));
    }
    emit(line);
}

static void window_summary(u64 now, bool final)
{
    StutterStats *w = &g.win;
    if (!final && now - g.win_start < WINDOW_NS) return;
    if (w->hitches || w->tick_skips || w->double_ticks || w->underruns || w->slow_mixes) {
        f32 p50 = 0, p99 = 0, mx = 0;
        if (g.ndts) {
            // (insertion into a sorted copy would do; qsort on <= 2048 floats every 10 s is nothing)
            f32 *c = malloc(g.ndts * sizeof *c);
            if (c) {
                memcpy(c, g.dts, g.ndts * sizeof *c);
                for (u32 i = 1; i < g.ndts; i++) {   // insertion sort: the dts are nearly equal, so it's short
                    f32 v = c[i];
                    u32 j = i;
                    while (j && c[j - 1] > v) c[j] = c[j - 1], j--;
                    c[j] = v;
                }
                p50 = c[g.ndts / 2], p99 = c[(g.ndts * 99) / 100 < g.ndts ? (g.ndts * 99) / 100 : g.ndts - 1], mx = c[g.ndts - 1];
                free(c);
            }
        }
        char line[400];
        snprintf(line, sizeof line,
                 "stutter: last %.1f s: %u frames, %u hitches (worst %.1f ms), %u tick skips, %u double ticks, %u audio underruns, %u slow mixes, "
                 "%u lines suppressed; frame p50 %.1f p99 %.1f max %.1f ms",
                 ms(now - g.win_start) / 1000.0, w->frames, w->hitches, g.win_worst_ms, w->tick_skips, w->double_ticks, w->underruns,
                 w->slow_mixes, g.win_suppressed, (double)p50, (double)p99, (double)mx);
        emit(line);
    }
    memset(w, 0, sizeof *w);
    g.win_worst_ms = 0;
    g.win_suppressed = 0;
    g.ndts = 0;
    g.win_start = now;
}

static void finalise(Frame *f, u64 now)
{
    StutterStats *t = &g.total, *w = &g.win;
    t->frames++, w->frames++;
    if (!g.win_start) g.win_start = f->begin;
    if (g.ndts < WINDOW_DTS) g.dts[g.ndts++] = (f32)ms(f->dt);
    f64 dt_ms = ms(f->dt);
    bool warm = t->frames > WARMUP_FRAMES;
    const s32 div = g.div > 1 ? g.div : 1;
    f64 per = period_ms() * (f64)div;
    u64 thresh = g.thresh_ns ? g.thresh_ns : (u64)((per * 1.5 > per + 4.0 ? per * 1.5 : per + 4.0) * 1e6);
    bool matchish = f->where && !strcmp(f->where, "match");
    if (warm && f->dt > thresh) f->flags |= F_HITCH;
    // judder with a steady interval: display pacing at one tick per refresh must step exactly one
    if (warm && matchish && g.paced && g.vdiv == 1 && !(f->flags & F_HITCH)) {
        if (f->ticks < div) f->flags |= F_SKIP;
        else if (f->ticks > div) f->flags |= F_DOUBLE;
    }
    if (f->flags & F_HITCH) {
        t->hitches++, w->hitches++;
        if (dt_ms > t->worst_ms) t->worst_ms = dt_ms;
        if (dt_ms > g.win_worst_ms) g.win_worst_ms = dt_ms;
    }
    if (f->flags & F_SKIP) t->tick_skips++, w->tick_skips++;
    if (f->flags & F_DOUBLE) t->double_ticks++, w->double_ticks++;
    write_csv(f);
    g.ring[g.nring % RING] = *f;
    g.nring++;
    if (!g.off && (f->flags & (F_HITCH | F_SKIP | F_DOUBLE)) && line_ok(now)) {
        char why[256], ph[256], nt[320], line[1024];
        cause(f, why, sizeof why);
        phases(f, ph, sizeof ph);
        notes_str(f, nt, sizeof nt);
        const char *kind = (f->flags & F_HITCH) ? "HITCH" : (f->flags & F_SKIP) ? "TICK SKIP" : "DOUBLE TICK";
        if (f->flags & F_HITCH)
            snprintf(line, sizeof line, "stutter: %s: frame took %.1f ms (%.1f refreshes of %.2f Hz, %s pacing) at tick %llu [%s]: %s",
                         kind, dt_ms, dt_ms / period_ms(), (double)(g.refresh_hz > 0.0F ? g.refresh_hz : 60.0F), g.paced ? "display" : "timer",
                         (unsigned long long)f->tick_no, f->where ? f->where : "?", why);
        else
            snprintf(line, sizeof line,
                     "stutter: %s: the frame (%.1f ms, on time) stepped %d ticks where display pacing wants %d, at tick %llu [%s]; "
                     "the picture jumps although the frame was not late",
                     kind, dt_ms, f->ticks, (int)div, (unsigned long long)f->tick_no, f->where ? f->where : "?");
        emit(line);
        snprintf(line, sizeof line, "stutter:   phases (ms): %s", ph);
        emit(line);
        if (f->nnotes) {
            snprintf(line, sizeof line, "stutter:   ran into: %s", nt);
            emit(line);
        }
        if (f->audio_queue_ms >= 0 && (f->flags & F_HITCH)) {
            snprintf(line, sizeof line, "stutter:   the audio queue held %d ms at this frame's top-up (50 ms is full)", f->audio_queue_ms);
            emit(line);
        }
        if (dt_ms >= 100.0) dump_ring(now);
    }
    window_summary(now, false);
}

void stutter_begin(u64 now_ns, const char *where, u64 tick)
{
    if (g.have_cur) {
        g.cur.dt = now_ns - g.cur.begin;
        finalise(&g.cur, now_ns);
    }
    memset(&g.cur, 0, sizeof g.cur);
    g.cur.begin = now_ns;
    g.cur.where = where;
    g.cur.tick_no = tick;
    crashlog_where(where, tick);   // (what a crash's report names: crashlog.h)
    g.cur.audio_queue_ms = -1;
    g.have_cur = true;
}

void stutter_phase(StPhase p, u64 ns)
{
    if (g.have_cur && p >= 0 && p < ST_N) g.cur.ph[p] += ns;
}

void stutter_ticks(s32 n, u64 max_ns, u64 tick_no)
{
    if (!g.have_cur) return;
    g.cur.ticks += n;
    if (max_ns > g.cur.tick_max) g.cur.tick_max = max_ns;
    g.cur.tick_no = tick_no;
}

void stutter_note(const char *what, f64 ms_)
{
    if (!g.have_cur || g.cur.nnotes >= NOTES) return;
    snprintf(g.cur.note[g.cur.nnotes], sizeof g.cur.note[0], "%s", what);
    g.cur.note_ms[g.cur.nnotes++] = ms_;
}

void stutter_audio(s32 queued, s32 target, s32 rate_hz, u64 mix_ns, u64 now_ns)
{
    if (!g.have_cur || rate_hz <= 0) return;
    f64 q_ms = (f64)queued * 1000.0 / (f64)rate_hz, full_ms = (f64)target * 1000.0 / (f64)rate_hz;
    g.cur.audio_queue_ms = (s32)q_ms;
    u64 last = g.audio_last_ns;
    g.audio_last_ns = now_ns;
    g.audio_calls++;
    if (g.off) return;
    if (queued <= 0 && g.audio_calls > 3 && last) {
        // the queue was full at the last top-up and is empty now: the device ran dry for about gap - full
        f64 gap = ms(now_ns - last), starved = gap - full_ms;
        g.total.underruns++, g.win.underruns++;
        g.cur.flags |= F_UNDERRUN;
        if (line_ok(now_ns)) {
            const Frame *prev = g.nring ? &g.ring[(g.nring - 1) % RING] : NULL;
            bool late = prev && (prev->flags & F_HITCH);
            char line[600];
            snprintf(line, sizeof line,
                     "stutter: AUDIO UNDERRUN: the device queue was empty before the top-up (%.1f ms since the last one; it holds %.0f ms, "
                     "so about %.1f ms of silence/repeat) at tick %llu [%s]: %s",
                     gap, full_ms, starved > 0.0 ? starved : 0.0, (unsigned long long)g.cur.tick_no, g.cur.where ? g.cur.where : "?",
                     late ? "the main thread stalled (the HITCH line above is the same event)"
                          : "the frames before were on time: the device drained faster than it was fed, or the OS audio stack glitched");
            emit(line);
            if (starved >= 100.0) dump_ring(now_ns);
        }
    }
    if (mix_ns > 2000000ull) {
        g.total.slow_mixes++, g.win.slow_mixes++;
        if (line_ok(now_ns)) {
            char line[200];
            snprintf(line, sizeof line, "stutter: AUDIO SLOW: mixing %.1f ms of sound took %.1f ms on the main thread at tick %llu [%s]",
                     (f64)(target - queued) * 1000.0 / (f64)rate_hz, ms(mix_ns), (unsigned long long)g.cur.tick_no, g.cur.where ? g.cur.where : "?");
            emit(line);
        }
    }
}

void stutter_summary(void)
{
    if (g.off || !g.total.frames) return;   // (a run that never drew a live frame says nothing)
    if (g.have_cur) {
        g.have_cur = false;   // (the frame in progress is not a whole one)
    }
    window_summary(g.cur.begin, true);
    const StutterStats *t = &g.total;
    char line[300];
    snprintf(line, sizeof line,
             "stutter: run total: %u frames, %u hitches (worst %.1f ms), %u tick skips, %u double ticks, %u audio underruns, %u slow mixes, "
             "%u detail lines suppressed",
             t->frames, t->hitches, t->worst_ms, t->tick_skips, t->double_ticks, t->underruns, t->slow_mixes, g.suppressed);
    emit(line);
    if (g.csv) fclose(g.csv), g.csv = NULL;
}
