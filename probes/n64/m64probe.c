// m64probe.c — minimal mupen64plus frontend that runs a ROM under the core's debugger API
// and hands execution breakpoints to a per-game probe module (probe.h).
//
// The core must be built with DEBUGGER=1 (see ~/emulator_codebases/README.md). Breakpoints
// are only checked by the interpreters, so this frontend forces the cached interpreter.
// Everything the module does runs synchronously on the emulation thread: when a breakpoint
// hits, the core blocks in update_debugger() until we call DebugStep().

#include <dirent.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "m64p_common.h"
#include "m64p_config.h"
#include "m64p_debugger.h"
#include "m64p_frontend.h"
#include "m64p_types.h"
#include "m64offscreen.h"

#include "padlink.h"
#include "prcpu.h"
#include "probe.h"

#define CORE_API_VERSION 0x020001

static void *s_core;
static ptr_CoreStartup s_CoreStartup;
static ptr_CoreShutdown s_CoreShutdown;
static ptr_CoreAttachPlugin s_CoreAttachPlugin;
static ptr_CoreDoCommand s_CoreDoCommand;
static ptr_ConfigOpenSection s_ConfigOpenSection;
static ptr_ConfigSetParameter s_ConfigSetParameter;
static ptr_DebugSetCallbacks s_DebugSetCallbacks;
static ptr_DebugSetRunState s_DebugSetRunState;
static ptr_DebugStep s_DebugStep;
static ptr_DebugBreakpointCommand s_DebugBreakpointCommand;
static ptr_DebugMemRead32 s_DebugMemRead32;
static ptr_DebugMemRead16 s_DebugMemRead16;
static ptr_DebugMemRead8 s_DebugMemRead8;
static ptr_DebugMemWrite32 s_DebugMemWrite32;
static ptr_DebugMemWrite16 s_DebugMemWrite16;
static ptr_DebugMemWrite8 s_DebugMemWrite8;
static ptr_DebugGetCPUDataPtr s_DebugGetCPUDataPtr;

static const probe_module *s_mod = &ssb64_probe;
static probe_ctx s_ctx;
static int s_verbose;
// --window X,Y,W,H (tools/emu_match.py --window, tools/playtest's layout): the window's frame in screen points. The core's
// SDL video extension opens its window wherever SDL puts it, so the size goes through the core's config and the position
// is set at the first VI through the SDL the core links (its handle's dependency: sdl2-compat over SDL3 here), on the
// thread that made the window (M64CMD_EXECUTE runs on ours). No permission involved: it is our own process's window.
#define WIN_TITLEBAR 28   // (tools/playtest/plan.h PT_TITLEBAR)
static int s_win[4], s_win_set, s_win_placed;

uint32_t mem_r32(uint32_t a) { return s_DebugMemRead32(a); }
uint16_t mem_r16(uint32_t a) { return s_DebugMemRead16(a); }
uint8_t  mem_r8(uint32_t a)  { return s_DebugMemRead8(a); }
float    mem_rf32(uint32_t a) { uint32_t u = s_DebugMemRead32(a); float f; memcpy(&f, &u, 4); return f; }
void     mem_w32(uint32_t a, uint32_t v) { s_DebugMemWrite32(a, v); }
void     mem_w16(uint32_t a, uint16_t v) { s_DebugMemWrite16(a, v); }
void     mem_w8(uint32_t a, uint8_t v)   { s_DebugMemWrite8(a, v); }
uint32_t cpu_gpr(int i) { return (uint32_t)((int64_t *)s_DebugGetCPUDataPtr(M64P_CPU_REG_REG))[i]; }
void     cpu_set_gpr(int i, uint32_t v) { ((int64_t *)s_DebugGetCPUDataPtr(M64P_CPU_REG_REG))[i] = (int32_t)v; }

static void die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("m64probe: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static void *sym(void *lib, const char *name)
{
    void *p = dlsym(lib, name);
    if (!p) die("missing symbol %s (core built without DEBUGGER=1?)", name);
    return p;
}

static void on_core_message(void *context, int level, const char *msg)
{
    if (level <= M64MSG_WARNING || s_verbose)
        fprintf(stderr, "[%s] %s\n", (const char *)context, msg);
}

// --- debugger callbacks (emulation thread) ---

static void resume(void)
{
    s_DebugSetRunState(M64P_DBG_RUNSTATE_RUNNING);
    s_DebugStep();
}

static const uint32_t *breakpoints(void)
{
    return s_ctx.play ? s_mod->play_breakpoints : s_mod->breakpoints;
}

static void dbg_init(void)
{
    for (const uint32_t *bp = breakpoints(); *bp; bp++) {
        m64p_breakpoint b = { *bp, *bp, M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_EXEC };
        if (s_DebugBreakpointCommand(M64P_BKP_CMD_ADD_STRUCT, 0, &b) < 0)
            die("could not add breakpoint at %08x", *bp);
    }
}

// Called when the core is not RUNNING: after init (initial pause) and on every breakpoint hit.
static void dbg_update(unsigned int pc)
{
    for (const uint32_t *bp = breakpoints(); *bp; bp++) {
        if (*bp == pc) {
            if (s_mod->on_break(&s_ctx, pc))
                s_CoreDoCommand(M64CMD_STOP, 0, NULL);
            break;
        }
    }
    resume();
}

// --shot N: save one screenshot (the core's, into Core/ScreenshotPath) after N frames.
static unsigned s_shot_frame;

// --frames SPEC --frames-out DIR: DIR/tick_<T>.png, the first presented frame showing tick T's state, for
// every T in SPEC ("400-460,500"); frames.log says what each VI presented.
// Which tick a frame shows: the core's frame callback runs as each graphics task completes; the module
// says which frame buffer the task drew (probe_module.gfx_framebuffer), and the traced tick running then
// is the one whose display list it was (SSB64 draws in the same loop pass as gcRunAll's update, before
// the next gcRunAll). At every VI the debugger's VI callback runs right after the video plugin presented
// the buffer at the VI origin (vi_vertical_interrupt_event: gfx.updateScreen, then new_vi), so the origin
// register names the buffer, and so the tick, on screen. Screenshots: M64CMD_TAKE_NEXT_SCREENSHOT asks
// the core to save the back buffer at the next present (video_plugin_render_callback, before the swap)
// as <rom>-NNN.png in ScreenshotPath (= DIR); at the following VI callback that file is renamed after the
// tick that VI presented (or dropped: a tick already saved, or not wanted). Shots are asked for at every
// VI while a wanted tick may still come.
#define MAX_FRAME_RANGES 64
#define FB_BYTES (320u * 230u * 2u)   // SSB64 frame buffers are 320x230 (gSYFramebufferSets)
static struct { long a, b, step; } s_frames[MAX_FRAME_RANGES];   // "a", "a-b" or "a-b/step"
static int s_nframes;
static long s_frames_max;
static const char *s_frames_dir;
static FILE *s_frames_log;
static int s_frames_w = 640, s_frames_h = 480;   // --frames-size WxH: the video plugin's screen for --frames (a 3x 1920x1440 for small shapes)
static long s_frames_written;
static struct { uint32_t fb; long tick; } s_drawn[8];   // the last tasks' buffers (physical) and ticks, newest first
static int s_ndrawn;
static int s_shot_pending;
static long s_presented = -2;   // the tick the last VI showed
static unsigned char *s_saved;  // per tick: saved already
static long s_nsaved;

static int frames_parse(const char *spec)
{
    while (*spec && s_nframes < MAX_FRAME_RANGES) {
        char *end;
        long a = strtol(spec, &end, 10), b = a;
        if (end == spec) return 0;
        if (*end == '-') b = strtol(end + 1, &end, 10);
        long step = 1;
        if (*end == '/') step = strtol(end + 1, &end, 10);
        if (b < a || a < 0 || step < 1) return 0;
        s_frames[s_nframes].a = a, s_frames[s_nframes].b = b, s_frames[s_nframes].step = step, s_nframes++;
        if (b > s_frames_max) s_frames_max = b;
        if (*end && *end != ',') return 0;
        spec = *end == ',' ? end + 1 : end;
    }
    return 1;
}

static int frames_want(long t)
{
    for (int i = 0; i < s_nframes; i++)
        if (t >= s_frames[i].a && t <= s_frames[i].b && (t - s_frames[i].a) % s_frames[i].step == 0) return 1;
    return 0;
}

// The core's new shot (a <rom>-NNN.png in DIR) as tick_<t>.png, or removed when t < 0.
static int frames_take(long t)
{
    DIR *d = opendir(s_frames_dir);
    if (!d) return 0;
    struct dirent *e;
    int done = 0;
    while (!done && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n < 8 || strcmp(e->d_name + n - 4, ".png") || !strncmp(e->d_name, "tick_", 5)) continue;
        char from[2048], to[2048];
        snprintf(from, sizeof from, "%s/%s", s_frames_dir, e->d_name);
        if (t < 0) {
            remove(from);
        } else {
            snprintf(to, sizeof to, "%s/tick_%ld.png", s_frames_dir, t);
            rename(from, to);
        }
        done = 1;
    }
    closedir(d);
    return done;
}

static void on_frame(unsigned int index)
{
    if (s_shot_frame && index == s_shot_frame) s_CoreDoCommand(M64CMD_TAKE_NEXT_SCREENSHOT, 0, NULL);
    if (!s_nframes || !s_mod->gfx_framebuffer || s_ctx.tick < 0) return;
    uint32_t fb = s_mod->gfx_framebuffer() & 0x1FFFFFFFu;
    if (!fb) return;
    memmove(&s_drawn[1], &s_drawn[0], sizeof s_drawn[0] * 7);
    s_drawn[0].fb = fb, s_drawn[0].tick = s_ctx.tick;
    if (getenv("M64PROBE_FRAMES_DEBUG") && s_frames_log)
        fprintf(s_frames_log, "  task %u drew %06x during tick %ld\n", index, fb, s_ctx.tick);
    if (s_ndrawn < 8) s_ndrawn++;
}

// --watch ADDR (up to 4): a 32-bit word of RDRAM printed to stderr whenever it changes, checked at every VI (a
// diagnostic: tools/emu_match.py --padrouter --padlog watches the game's controller state, gSYControllerDevices[0]).
#define MAX_WATCH 4
static uint32_t s_watch_addr[MAX_WATCH], s_watch_val[MAX_WATCH];
static int s_nwatch;
static long s_watch_vi;

static void place_window(void)
{
    s_win_placed = 1;
    void *(*get_current)(void) = (void *(*)(void))dlsym(s_core, "SDL_GL_GetCurrentWindow");
    void *(*from_id)(uint32_t) = (void *(*)(uint32_t))dlsym(s_core, "SDL_GetWindowFromID");
    void (*set_pos)(void *, int, int) = (void (*)(void *, int, int))dlsym(s_core, "SDL_SetWindowPosition");
    void (*set_size)(void *, int, int) = (void (*)(void *, int, int))dlsym(s_core, "SDL_SetWindowSize");
    if (!set_pos) {
        fprintf(stderr, "m64probe: --window: the core's SDL isn't reachable; the window stays where SDL put it\n");
        return;
    }
    void *w = get_current ? get_current() : NULL;
    for (uint32_t id = 1; !w && from_id && id < 64; id++) w = from_id(id);
    if (!w) {
        fprintf(stderr, "m64probe: --window: no SDL window to place\n");
        return;
    }
    if (set_size) set_size(w, s_win[2], s_win[3] - WIN_TITLEBAR);
    set_pos(w, s_win[0], s_win[1] + WIN_TITLEBAR);   // (SDL places the content, below the title bar)
    fprintf(stderr, "m64probe: window at %d,%d (%dx%d)\n", s_win[0], s_win[1] + WIN_TITLEBAR, s_win[2], s_win[3] - WIN_TITLEBAR);
}

// --- the router subscription and the playtest's speed (probe.h m64probe_speed_gate) ---

static PrCpu s_router = { .fd = -1 };
static int s_audio_loaded;   // the audio plugin is attached (not --mute / --headless)
static int s_sp_step, s_sp_waiting;
// The audio's mute (the core's M64CORE_AUDIO_MUTE, applied from the VI callback: the emulation is running then): on while the
// playtest is slowed (speed_apply) or while the router mutes the emulator's side (docs/PLAYTEST.md "Sound": its chord + D-pad
// right, `padrouter sound`, our app's Ctrl+F9); before the router is heard, --start-muted's state. -1: not applied yet.
static int s_start_muted, s_mute_applied = -1, s_sound_logged = -1;

static void mute_apply(void)
{
    if (!s_audio_loaded) return;
    s32 r = s_router.fd >= 0 ? prcpu_sound_off(&s_router, prcpu_now_ns()) : -1;
    int sound_off = r >= 0 ? r : s_start_muted;
    int want = s_sp_step || sound_off;
    if (sound_off != s_sound_logged) {
        fprintf(stderr, "m64probe: sound: %s (%s)\n", sound_off ? "muted" : "on", r >= 0 ? "the router" : "the start state");
        s_sound_logged = sound_off;
    }
    if (want == s_mute_applied) return;
    if (s_CoreDoCommand(M64CMD_CORE_STATE_SET, M64CORE_AUDIO_MUTE, &want) == M64ERR_SUCCESS) s_mute_applied = want;
}

struct PrCpu *m64probe_router(void) { return s_router.fd >= 0 ? &s_router : NULL; }

static void speed_apply(int step, long tick)
{
    if (step == s_sp_step) return;
    int pct = (int)(pl_speed_factor(step) * 100.0F);   // (the core takes whole percent: 0.125 is 12)
    s_CoreDoCommand(M64CMD_CORE_STATE_SET, M64CORE_SPEED_FACTOR, &pct);
    s_sp_step = step;
    mute_apply();   // (slowed: muted; at 1x the sound's own state again)
    fprintf(stderr, "m64probe: speed: %s (%d%%) at tick %ld\n", pl_speed_name(step), pct, tick);
}

static void pump_events(void)   // (the window answers while a pause holds the emulation thread: the core's SDL, as place_window)
{
    static void (*pump)(void);
    static int looked;
    if (!looked) {
        looked = 1;
        pump = (void (*)(void))dlsym(s_core, "SDL_PumpEvents");
    }
    if (pump) pump();
}

void m64probe_speed_gate(long tick)
{
    if (s_router.fd < 0) return;
    for (;;) {
        uint64_t now = prcpu_now_ns();
        prcpu_poll(&s_router, now);
        s32 step;
        bool paused;
        prcpu_speed(&s_router, now, &step, &paused);
        speed_apply(step, tick);
        if (!paused) break;
        if (prcpu_step_take(&s_router)) {
            fprintf(stderr, "m64probe: speed: step to tick %ld\n", tick);
            s_sp_waiting = 0;
            break;
        }
        if (!s_sp_waiting) fprintf(stderr, "m64probe: speed: paused before tick %ld\n", tick);
        s_sp_waiting = 1;
        int st = 0;
        s_CoreDoCommand(M64CMD_CORE_STATE_QUERY, M64CORE_EMU_STATE, &st);
        if (st == M64EMU_STOPPED) return;   // (the window was closed: let the core end)
        pump_events();
        struct timespec ts = { 0, 2000000 };
        nanosleep(&ts, NULL);
    }
    if (s_sp_waiting) fprintf(stderr, "m64probe: speed: resumed at tick %ld\n", tick);
    s_sp_waiting = 0;
    if (s_ctx.speedlog) {
        static uint64_t t0;
        if (!t0) t0 = prcpu_now_ns();
        fprintf(stderr, "m64probe: speedlog tick %ld ms %llu\n", tick, (unsigned long long)((prcpu_now_ns() - t0) / 1000000ull));
    }
}

static void dbg_vi(void)
{
    if (s_router.fd >= 0) prcpu_poll(&s_router, prcpu_now_ns());   // (hello and the router's stream, every VI)
    mute_apply();
    if (s_win_set && !s_win_placed) place_window();
    for (int i = 0; i < s_nwatch; i++) {
        uint32_t v = mem_r32(s_watch_addr[i]);
        if (v != s_watch_val[i] || !s_watch_vi) fprintf(stderr, "m64probe: watch vi %ld %08x = %08x\n", s_watch_vi, s_watch_addr[i], v);
        s_watch_val[i] = v;
    }
    s_watch_vi++;
    if (!s_nframes || s_ctx.tick < 0) return;
    uint32_t origin = mem_r32(0xA4400004u) & 0x00FFFFFFu;   // VI_ORIGIN_REG
    long shown = -1;
    for (int i = 0; i < s_ndrawn; i++)
        if (origin >= s_drawn[i].fb && origin < s_drawn[i].fb + FB_BYTES) { shown = s_drawn[i].tick; break; }
    if (s_shot_pending) {
        int keep = shown >= 0 && shown < s_nsaved && frames_want(shown) && !s_saved[shown];
        if (frames_take(keep ? shown : -1)) {
            s_shot_pending = 0;
            if (keep) s_saved[shown] = 1, s_frames_written++;
        }
    }
    if (s_frames_log && (shown != s_presented || getenv("M64PROBE_FRAMES_DEBUG")))
        fprintf(s_frames_log, "tick %ld running: the VI shows tick %ld (origin %06x)%s\n", s_ctx.tick, shown, origin,
                frames_want(shown) ? (shown < s_nsaved && s_saved[shown] ? " saved" : " missed") : "");
    s_presented = shown;
    // a shot of the next present while a wanted tick may still be drawn or shown
    if (!s_shot_pending && s_ctx.tick <= s_frames_max + 2) {
        int any = 0;
        for (long t = s_ctx.tick - 3; t <= s_ctx.tick && !any; t++) any = t >= 0 && t < s_nsaved && frames_want(t) && !s_saved[t];
        if (any) {
            s_CoreDoCommand(M64CMD_TAKE_NEXT_SCREENSHOT, 0, NULL);
            s_shot_pending = 1;
        }
    }
}

// --- setup ---

static m64p_handle load_plugin(const char *dir, const char *name, m64p_plugin_type type)
{
    char path[1024];
    if (name[0] == '/') snprintf(path, sizeof path, "%s", name);   // a full path (--input-plugin)
    else snprintf(path, sizeof path, "%s/%s.dylib", dir, name);
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) die("dlopen %s: %s", path, dlerror());
    ptr_PluginStartup startup = (ptr_PluginStartup)sym(h, "PluginStartup");
    if (startup(s_core, (void *)name, on_core_message) != M64ERR_SUCCESS)
        die("PluginStartup failed for %s", name);
    if (s_CoreAttachPlugin(type, h) != M64ERR_SUCCESS)
        die("CoreAttachPlugin failed for %s", name);
    return h;
}

static void *read_file(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open %s", path);
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = malloc((size_t)*len);
    if (fread(buf, 1, (size_t)*len, f) != (size_t)*len) die("short read on %s", path);
    fclose(f);
    return buf;
}

static void usage(void)
{
    fputs("usage: m64probe --rom ROM [--state SAVESTATE] [--inputs FILE] [--out TRACE.jsonl]\n"
          "                [--ticks N] [--headless] [--emu DIR] [--config DIR] [-v]\n"
          "  --emu     mupen64plus install prefix (default ~/emulator_codebases/n64/install)\n"
          "  --config  private mupen64plus config dir (default build/m64cfg)\n"
          "  --headless  no video/audio plugins (core's dummies), no speed limit\n"
          "  --play    play mode: the module sets the match up and leaves it to the controllers (no\n"
          "            trace); saves, screenshots and input config live in --config (tools/emu_match.sh)\n"
          "  --audio   (--headless) the audio plugin anyway (tests capture it with SDL_AUDIODRIVER=disk)\n"
          "  --no-music  (--play) the game's music volume forced to 0 (sound effects and voices play)\n"
          "  --bgm N     (--play, SSB64) BGM id N started ten seconds into the match, in place of the stage's\n"
          "  --mute    no audio plugin (the core's dummy)\n"
          "  --start-muted  the audio plugin, muted until the router (--play's) says otherwise (docs/PLAYTEST.md \"Sound\")\n"
          "  --input-plugin PATH  another input plugin (tools/padrouter's: mupen64plus-input-padrouter.dylib)\n"
          "  --lock-router PORT  (--play) the tick lock: each match tick's pads from tools/padrouter's client port, written at the\n"
          "            game's pad hook (docs/PLAYTEST.md §10); --locklog FILE: a line per tick\n"
          "  --cpu-router PORT  (--play) subscribe to tools/padrouter's client port (prcpu.h): the speed, pause and step of a verify\n"
          "            session (docs/PLAYTEST.md); needs the speed limiter, so with --headless it is left on; --speedlog: each tick logged with its time\n"
          "  --window X,Y,W,H  (--play) the window's frame in screen points: its size, then its position at the first VI\n"
          "  --watch ADDR  print a 32-bit RDRAM word (hex address) to stderr when it changes (checked every VI)\n"
          "  --shot N  save a screenshot to --config/screenshot after N frames\n"
          "  --frames SPEC --frames-out DIR  DIR/tick_<T>.png: the first presented frame of every traced tick T\n"
          "            in SPEC (\"400-460,500\"), and frames.log; needs the video plugin (not --headless; use --mute)\n"
          "  --frames-size WxH  the frames' size (default 640x480; 1920x1440 for small shapes)\n"
          "  --offscreen  the video plugin renders into a framebuffer object with no window (macOS: m64offscreen.c), so\n"
          "            --frames and --shot work headless\n", stderr);
    exit(2);
}

int main(int argc, char **argv)
{
    const char *rom = NULL, *state = NULL, *inputs = NULL, *out = NULL;
    const char *emu = NULL, *cfgdir = "build/m64cfg", *input_plugin = "mupen64plus-input-sdl";
    int headless = 0, mute = 0, audio = 0, offscreen = 0;
    char emu_default[1024];
    snprintf(emu_default, sizeof emu_default, "%s/emulator_codebases/n64/install", getenv("HOME"));
    emu = emu_default;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        #define NEXT() (i + 1 < argc ? argv[++i] : (usage(), (char *)0))
        if (!strcmp(a, "--rom")) rom = NEXT();
        else if (!strcmp(a, "--state")) state = NEXT();
        else if (!strcmp(a, "--inputs")) inputs = NEXT();
        else if (!strcmp(a, "--out")) out = NEXT();
        else if (!strcmp(a, "--ticks")) s_ctx.max_ticks = atol(NEXT());
        else if (!strcmp(a, "--emu")) emu = NEXT();
        else if (!strcmp(a, "--config")) cfgdir = NEXT();
        else if (!strcmp(a, "--headless")) headless = 1;
        else if (!strcmp(a, "--offscreen")) offscreen = 1;
        else if (!strcmp(a, "--play")) s_ctx.play = 1;
        else if (!strcmp(a, "--mute")) mute = 1;
        else if (!strcmp(a, "--start-muted")) s_start_muted = 1;
        else if (!strcmp(a, "--audio")) audio = 1;
        else if (!strcmp(a, "--no-music")) s_ctx.no_music = 1;
        else if (!strcmp(a, "--bgm")) s_ctx.bgm = atoi(NEXT()) + 1;
        else if (!strcmp(a, "--input-plugin")) input_plugin = NEXT();
        else if (!strcmp(a, "--lock-router")) s_ctx.lock_port = atoi(NEXT());
        else if (!strcmp(a, "--locklog")) s_ctx.lock_log = NEXT();
        else if (!strcmp(a, "--cpu-router")) s_ctx.router_port = atoi(NEXT());
        else if (!strcmp(a, "--speedlog")) s_ctx.speedlog = 1;
        else if (!strcmp(a, "--window")) {
            if (sscanf(NEXT(), "%d,%d,%d,%d", &s_win[0], &s_win[1], &s_win[2], &s_win[3]) != 4 || s_win[2] <= 0 ||
                s_win[3] <= WIN_TITLEBAR)
                usage();
            s_win_set = 1;
        }
        else if (!strcmp(a, "--watch")) {
            const char *w = NEXT();
            if (s_nwatch < MAX_WATCH) s_watch_addr[s_nwatch++] = (uint32_t)strtoul(w, NULL, 16);
        }
        else if (!strcmp(a, "--shot")) s_shot_frame = (unsigned)atol(NEXT());
        else if (!strcmp(a, "--frames")) { if (!frames_parse(NEXT())) usage(); }
        else if (!strcmp(a, "--frames-out")) s_frames_dir = NEXT();
        else if (!strcmp(a, "--frames-size")) { if (sscanf(NEXT(), "%dx%d", &s_frames_w, &s_frames_h) != 2 || s_frames_w < 64 || s_frames_h < 48) usage(); }
        else if (!strcmp(a, "-v")) s_verbose = 1;
        else usage();
        #undef NEXT
    }
    if (!rom) usage();
    if (s_nframes) {
        if (!s_frames_dir) die("--frames needs --frames-out DIR");
        if (headless) die("--frames needs the video plugin (drop --headless; use --mute, and --offscreen for no window)");
        char mk[1100];
        snprintf(mk, sizeof mk, "mkdir -p '%s'", s_frames_dir);
        if (system(mk) != 0) die("cannot create %s", s_frames_dir);
        char lp[1100];
        snprintf(lp, sizeof lp, "%s/frames.log", s_frames_dir);
        s_frames_log = fopen(lp, "w");
        s_nsaved = s_frames_max + 1;
        s_saved = calloc((size_t)s_nsaved, 1);
    }

    s_ctx.out = out ? fopen(out, "w") : stdout;
    if (!s_ctx.out) die("cannot open %s", out);
    if (inputs && !(s_ctx.inputs = fopen(inputs, "r"))) die("cannot open %s", inputs);

    char path[1024], datadir[1024], plugdir[1024];
    snprintf(path, sizeof path, "%s/lib/libmupen64plus.dylib", emu);
    snprintf(datadir, sizeof datadir, "%s/share/mupen64plus", emu);
    snprintf(plugdir, sizeof plugdir, "%s/lib/mupen64plus", emu);
    char mk[1100];
    snprintf(mk, sizeof mk, "mkdir -p '%s'", cfgdir);
    if (system(mk) != 0) die("cannot create %s", cfgdir);

    if (!(s_core = dlopen(path, RTLD_NOW | RTLD_LOCAL))) die("dlopen %s: %s", path, dlerror());
    s_CoreStartup = (ptr_CoreStartup)sym(s_core, "CoreStartup");
    s_CoreShutdown = (ptr_CoreShutdown)sym(s_core, "CoreShutdown");
    s_CoreAttachPlugin = (ptr_CoreAttachPlugin)sym(s_core, "CoreAttachPlugin");
    s_CoreDoCommand = (ptr_CoreDoCommand)sym(s_core, "CoreDoCommand");
    s_ConfigOpenSection = (ptr_ConfigOpenSection)sym(s_core, "ConfigOpenSection");
    s_ConfigSetParameter = (ptr_ConfigSetParameter)sym(s_core, "ConfigSetParameter");
    s_DebugSetCallbacks = (ptr_DebugSetCallbacks)sym(s_core, "DebugSetCallbacks");
    s_DebugSetRunState = (ptr_DebugSetRunState)sym(s_core, "DebugSetRunState");
    s_DebugStep = (ptr_DebugStep)sym(s_core, "DebugStep");
    s_DebugBreakpointCommand = (ptr_DebugBreakpointCommand)sym(s_core, "DebugBreakpointCommand");
    s_DebugMemRead32 = (ptr_DebugMemRead32)sym(s_core, "DebugMemRead32");
    s_DebugMemRead16 = (ptr_DebugMemRead16)sym(s_core, "DebugMemRead16");
    s_DebugMemRead8 = (ptr_DebugMemRead8)sym(s_core, "DebugMemRead8");
    s_DebugMemWrite32 = (ptr_DebugMemWrite32)sym(s_core, "DebugMemWrite32");
    s_DebugMemWrite16 = (ptr_DebugMemWrite16)sym(s_core, "DebugMemWrite16");
    s_DebugMemWrite8 = (ptr_DebugMemWrite8)sym(s_core, "DebugMemWrite8");
    s_DebugGetCPUDataPtr = (ptr_DebugGetCPUDataPtr)sym(s_core, "DebugGetCPUDataPtr");

    if (s_CoreStartup(CORE_API_VERSION, cfgdir, datadir, "Core", on_core_message, NULL, NULL) != M64ERR_SUCCESS)
        die("CoreStartup failed");
    if (offscreen && !m64_offscreen_install((ptr_CoreOverrideVidExt)sym(s_core, "CoreOverrideVidExt")))
        die("--offscreen: no windowless video extension on this system");

    m64p_handle core_cfg;
    if (s_ConfigOpenSection("Core", &core_cfg) != M64ERR_SUCCESS) die("no Core config section");
    int cached_interp = 1, on = 1, off = 0;
    s_ConfigSetParameter(core_cfg, "R4300Emulator", M64TYPE_INT, &cached_interp);
    s_ConfigSetParameter(core_cfg, "EnableDebugger", M64TYPE_BOOL, &on);
    s_ConfigSetParameter(core_cfg, "OnScreenDisplay", M64TYPE_BOOL, &off);
    if (s_ctx.play) {
        // Everything the session writes stays in the private config dir (not the user's mupen64plus).
        char p[1100];
        snprintf(p, sizeof p, "%s/save/", cfgdir);
        s_ConfigSetParameter(core_cfg, "SaveSRAMPath", M64TYPE_STRING, p);
        s_ConfigSetParameter(core_cfg, "SaveStatePath", M64TYPE_STRING, p);
        snprintf(p, sizeof p, "%s/screenshot/", cfgdir);
        s_ConfigSetParameter(core_cfg, "ScreenshotPath", M64TYPE_STRING, p);
        // An InputAutoCfg.ini there (tools/emu_match.sh adds the GameCube adapter) replaces the install's.
        snprintf(p, sizeof p, "%s/InputAutoCfg.ini", cfgdir);
        FILE *autocfg = fopen(p, "r");
        if (autocfg) {
            fclose(autocfg);
            s_ConfigSetParameter(core_cfg, "SharedDataPath", M64TYPE_STRING, cfgdir);
        }
        m64p_handle video_cfg;
        if (s_ConfigOpenSection("Video-General", &video_cfg) == M64ERR_SUCCESS) {
            int w = 960, h = 720;
            if (s_win_set) w = s_win[2], h = s_win[3] - WIN_TITLEBAR;
            s_ConfigSetParameter(video_cfg, "Fullscreen", M64TYPE_BOOL, &off);
            s_ConfigSetParameter(video_cfg, "ScreenWidth", M64TYPE_INT, &w);
            s_ConfigSetParameter(video_cfg, "ScreenHeight", M64TYPE_INT, &h);
        }
    }

    if (s_nframes) {
        char p[1100];
        snprintf(p, sizeof p, "%s/", s_frames_dir);
        s_ConfigSetParameter(core_cfg, "ScreenshotPath", M64TYPE_STRING, p);
        m64p_handle video_cfg;
        if (s_ConfigOpenSection("Video-General", &video_cfg) == M64ERR_SUCCESS) {
            int w = s_frames_w, h = s_frames_h;
            s_ConfigSetParameter(video_cfg, "Fullscreen", M64TYPE_BOOL, &off);
            s_ConfigSetParameter(video_cfg, "ScreenWidth", M64TYPE_INT, &w);
            s_ConfigSetParameter(video_cfg, "ScreenHeight", M64TYPE_INT, &h);
        }
    }

    long romlen;
    void *rombuf = read_file(rom, &romlen);
    if (s_CoreDoCommand(M64CMD_ROM_OPEN, (int)romlen, rombuf) != M64ERR_SUCCESS) die("ROM_OPEN failed");
    free(rombuf);

    // Attach order matters to the core: video, audio, input, rsp.
    if (!headless) {
        load_plugin(plugdir, "mupen64plus-video-GLideN64", M64PLUGIN_GFX);
        if (!mute) {
            load_plugin(plugdir, "mupen64plus-audio-sdl", M64PLUGIN_AUDIO);
            s_audio_loaded = 1;
        }
    } else if (audio && !mute) {   // --audio: the audio plugin without the video one (SDL_AUDIODRIVER=disk captures the mix to a file)
        load_plugin(plugdir, "mupen64plus-audio-sdl", M64PLUGIN_AUDIO);
        s_audio_loaded = 1;
    }
    load_plugin(plugdir, input_plugin, M64PLUGIN_INPUT);
    load_plugin(plugdir, "mupen64plus-rsp-hle", M64PLUGIN_RSP);

    if (s_ctx.play && s_ctx.router_port) {
        if (prcpu_open(&s_router, (uint16_t)s_ctx.router_port, 0, 0))
            fprintf(stderr, "m64probe: router commands from 127.0.0.1:%d (speed)\n", s_ctx.router_port);
        else
            fprintf(stderr, "m64probe: cannot reach the router at port %d\n", s_ctx.router_port);
    }
    if ((headless || s_nframes) && s_router.fd < 0) {   // --frames: as fast as the video plugin goes (a router's speed needs the limiter)
        int limiter = 0;
        s_CoreDoCommand(M64CMD_CORE_STATE_SET, M64CORE_SPEED_LIMITER, &limiter);
    }
    if (state && s_CoreDoCommand(M64CMD_STATE_LOAD, 0, (void *)state) != M64ERR_SUCCESS)
        die("STATE_LOAD failed for %s", state);

    s_ctx.tick = -1;
    if ((s_shot_frame || s_nframes) && s_CoreDoCommand(M64CMD_SET_FRAME_CALLBACK, 0, (void *)on_frame) != M64ERR_SUCCESS)
        die("SET_FRAME_CALLBACK failed");
    if (s_DebugSetCallbacks(dbg_init, dbg_update, dbg_vi) != M64ERR_SUCCESS) die("DebugSetCallbacks failed");
    if (s_mod->init(&s_ctx)) die("%s probe init failed", s_mod->name);

    s_CoreDoCommand(M64CMD_EXECUTE, 0, NULL); // returns when emulation stops

    if (s_nframes) {
        if (s_shot_pending) frames_take(-1);
        if (s_frames_log) {
            fprintf(s_frames_log, "%ld shots written\n", s_frames_written);
            fclose(s_frames_log);
        }
    }
    s_CoreDoCommand(M64CMD_ROM_CLOSE, 0, NULL);
    s_CoreShutdown();
    if (s_ctx.out != stdout) fclose(s_ctx.out);
    return 0;
}
