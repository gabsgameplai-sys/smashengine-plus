// dprobe.c — module entry point and the pieces shared by the Dolphin game probes: argument
// parsing, the input-script reader (probes/TRACE.md §1) and call-site symbolization.

#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dprobe.h"
#include "prcpu.h"

const dprobe_host *g_host;
static int64_t s_open_ns;
static int s_fast_boot;   // --fast-boot, until the match's first tick
static long s_fields;     // video fields since the module opened (the boot's emulated frames; probe_play_tick)
static dprobe_module s_wrapped;   // the game module, with on_field counting fields first
static void (*s_game_on_field)(void);

static void count_field(void)
{
    s_fields++;
    if (s_game_on_field) s_game_on_field();
}

// Dolphin's ProbeHost hands an ABI 4 host only to a module that says it is one.
__attribute__((visibility("default"))) const uint32_t dprobe_abi_version = DPROBE_ABI_VERSION;

static int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

const dprobe_module *melee_probe_open(const char *args);
const dprobe_module *brawl_probe_open(const char *args);

__attribute__((visibility("default"))) const dprobe_module *dprobe_open(const dprobe_host *host, const char *args)
{
    if (host->abi_version != DPROBE_ABI_VERSION || host->struct_size != sizeof(dprobe_host)) {
        fprintf(stderr, "dprobe: ABI mismatch (host %u/%u, module %u/%zu)\n", host->abi_version, host->struct_size,
                DPROBE_ABI_VERSION, sizeof(dprobe_host));
        return NULL;
    }
    g_host = host;
    s_open_ns = now_ns();
    const dprobe_module *m = NULL;
    if (!strcmp(host->game_id, "GALE01") && host->revision == 2) m = melee_probe_open(args);
    else if (!strcmp(host->game_id, "RSBE01") && host->revision == 2) m = brawl_probe_open(args);
    else fprintf(stderr, "dprobe: no probe for %s rev %d\n", host->game_id, host->revision);
    if (m) {   // count fields (the boot's rate, logged at the match's start) ahead of the game module's on_field
        s_wrapped = *m;
        s_game_on_field = m->on_field;
        s_wrapped.on_field = count_field;
        m = &s_wrapped;
    }
    if (m && s_fast_boot) {
        host->set_unthrottled(1);
        probe_log("fast boot: unthrottled and muted until the match starts");
    }
    return m;
}

void probe_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("[dprobe] ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

int parse_args(const char *s, probe_args *out)
{
    memset(out, 0, sizeof *out);
    char *copy = strdup(s ? s : "");  // kept alive: out's strings point into it
    char *tok[48];
    int n = 0;
    for (char *t = strtok(copy, " \t\n"); t && n < 48; t = strtok(NULL, " \t\n")) tok[n++] = t;
    for (int i = 0; i < n; i++) {
        #define NEXT() (i + 1 < n ? tok[++i] : NULL)
        if (!strcmp(tok[i], "--inputs")) out->inputs = NEXT();
        else if (!strcmp(tok[i], "--out")) out->out = NEXT();
        else if (!strcmp(tok[i], "--symbols")) out->symbols = NEXT();
        else if (!strcmp(tok[i], "--frames")) out->frames = NEXT();
        else if (!strcmp(tok[i], "--frames-out")) out->frames_out = NEXT();
        else if (!strcmp(tok[i], "--ticks")) { const char *v = NEXT(); out->max_ticks = v ? atol(v) : 0; }
        else if (!strcmp(tok[i], "-v")) out->verbose = 1;
        else if (!strcmp(tok[i], "--play")) out->play = 1;
        else if (!strcmp(tok[i], "--padlog")) out->padlog = 1;
        else if (!strcmp(tok[i], "--cpu-idle")) out->cpu_idle = 1;
        else if (!strcmp(tok[i], "--cpu-router")) { const char *v = NEXT(); out->cpu_router = v ? atoi(v) : 0; }
        else if (!strcmp(tok[i], "--cpulog")) out->cpulog = 1;
        else if (!strcmp(tok[i], "--marks")) out->marks = NEXT();
        else if (!strcmp(tok[i], "--placelog")) out->placelog = 1;
        else if (!strcmp(tok[i], "--speedlog")) out->speedlog = 1;
        else if (!strcmp(tok[i], "--lock-router")) { const char *v = NEXT(); out->lock_router = v ? atoi(v) : 0; }
        else if (!strcmp(tok[i], "--locklog")) out->locklog = NEXT();
        else if (!strcmp(tok[i], "--fast-boot")) out->fast_boot = 1;
        else if (!strcmp(tok[i], "--no-music")) out->no_music = 1;
        else if (!strcmp(tok[i], "--menu")) out->menu = 1;
        else if (!strcmp(tok[i], "--menu-bare")) out->menu = 2;

        else if (!strcmp(tok[i], "--css-hold")) { const char *v = NEXT(); out->css_hold = v ? atol(v) : 0; }
        else if (!strcmp(tok[i], "--challenger")) { const char *v = NEXT(); out->challenger = v ? atol(v) : 0; }
        else if (!strcmp(tok[i], "--challenger-press")) { const char *v = NEXT(); out->challenger_press = v ? atol(v) : 0; }
        else if (!strcmp(tok[i], "--adventure")) { const char *v = NEXT(); out->adventure = v ? atol(v) : 0; }
        else if (!strcmp(tok[i], "--adventure-stick")) { const char *v = NEXT(); out->adventure_stick = v ? atol(v) : 0; }
        else if (!strcmp(tok[i], "--adventure-every")) { const char *v = NEXT(); out->adventure_every = v ? atol(v) : 0; }
        else if (!strcmp(tok[i], "--adventure-level")) { const char *v = NEXT(); out->adventure_level = v ? strtoul(v, NULL, 16) : 0; }
        else { probe_log("unknown argument %s", tok[i]); return 1; }
        #undef NEXT
    }
    if (!out->inputs || (!out->out && !out->play)) {
        probe_log("DOLPHIN_PROBE_ARGS needs --inputs FILE --out FILE");
        return 1;
    }
    if (out->fast_boot && !out->play) {
        probe_log("--fast-boot is for --play");
        return 1;
    }
    s_fast_boot = out->fast_boot;
    if (!out->frames != !out->frames_out && !(out->adventure && out->frames_out)) {
        probe_log("--frames and --frames-out go together");
        return 1;
    }
    return 0;
}

int tickset_parse(const char *spec, tickset *ts)
{
    memset(ts, 0, sizeof *ts);
    ts->lo = TICKSET_MAX;
    ts->hi = -1;
    const char *s = spec;
    while (*s) {
        char *end;
        long a = strtol(s, &end, 10), b = a;
        if (end == s) return 1;
        s = end;
        if (*s == '-') {
            b = strtol(++s, &end, 10);
            if (end == s) return 1;
            s = end;
        }
        if (a < 0 || b < a || b >= TICKSET_MAX) return 1;
        for (long t = a; t <= b; t++) ts->bits[t >> 3] |= (uint8_t)(1u << (t & 7));
        if (a < ts->lo) ts->lo = a;
        if (b > ts->hi) ts->hi = b;
        if (*s == ',') s++;
        else if (*s) return 1;
    }
    return ts->hi < 0;
}

static int parse_buttons(const char *s, uint32_t *out)
{
    uint32_t b = 0;
    if (strcmp(s, "-")) {
        for (; *s; s++) {
            switch (*s) {
            case 'A': b |= SCRIPT_BTN_A; break;
            case 'B': b |= SCRIPT_BTN_B; break;
            case 'X': b |= SCRIPT_BTN_X; break;
            case 'Y': b |= SCRIPT_BTN_Y; break;
            case 'Z': b |= SCRIPT_BTN_Z; break;
            case 'R': b |= SCRIPT_BTN_R; break;
            case 'L': b |= SCRIPT_BTN_L; break;
            case 'S': b |= SCRIPT_BTN_START; break;
            case 'd': b |= SCRIPT_BTN_DDOWN; break;
            case 'u': b |= SCRIPT_BTN_DUP; break;
            case 'l': b |= SCRIPT_BTN_DLEFT; break;    // (the D-pad sideways: Brawl's side taunts; the N64 scripts' C-left / C-right)
            case 'r': b |= SCRIPT_BTN_DRIGHT; break;
            case 'U': case 'D': break;  // N64 C buttons: no GameCube equivalent
            default: return 1;
            }
        }
    }
    *out = b;
    return 0;
}

int parse_script(const char *path, script *sc)
{
    FILE *f = fopen(path, "r");
    if (!f) { probe_log("cannot open %s", path); return 1; }
    memset(sc, 0, sizeof *sc);
    sc->items_off = 1;
    sc->item_freq = -1;
    sc->time_min = -1;
    char line[512];
    int lineno = 0, err = 0;
    while (!err && fgets(line, sizeof line, f)) {
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *tok[12];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 12; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (n == 0) continue;
        if (!strcmp(tok[0], "fighters") && n >= 2 && n <= 1 + SCRIPT_MAX_PORTS) {
            for (int i = 1; i < n; i++)
                snprintf(sc->fighters[i - 1], sizeof sc->fighters[0], "%s", strcmp(tok[i], "-") ? tok[i] : "");
        } else if (!strcmp(tok[0], "stage") && n == 2) {
            snprintf(sc->stage, sizeof sc->stage, "%s", tok[1]);
        } else if (!strcmp(tok[0], "skip_entry") && n == 1) {
            sc->skip_entry = 1;
        } else if (!strcmp(tok[0], "items") && n == 2 && (!strcmp(tok[1], "off") || !strcmp(tok[1], "on"))) {
            sc->items_off = !strcmp(tok[1], "off");
        } else if (!strcmp(tok[0], "items") && n == 3 && !strcmp(tok[1], "freq")) {
            sc->items_off = 0;   // (Melee) items on at this frequency
            sc->item_freq = atoi(tok[2]);
            if (sc->item_freq < 0 || sc->item_freq > 4) { err = 1; break; }
        } else if (!strcmp(tok[0], "items") && n >= 3 && !strcmp(tok[1], "only")) {
            sc->items_off = 0;   // (Melee) items on with only these kinds switched on
            sc->item_mask_set = 1;
            for (int i = 2; i < n; i++) {
                int k = (int)strtol(tok[i], NULL, 0);
                if (k < 0 || k > 0x22) { err = 1; break; }
                sc->item_mask |= 1ull << k;
            }
        } else if (!strcmp(tok[0], "itemswitch") && n == 2 && !strcmp(tok[1], "all")) {
            sc->item_switch = 1;   // every item switch on, the frequency still none: only an item a move makes (Dedede's Gordo)
        } else if (!strcmp(tok[0], "stocks") && n == 2) {
            sc->stocks = atoi(tok[1]);
            if (sc->stocks < 1 || sc->stocks > 99) { err = 1; break; }
        } else if (!strcmp(tok[0], "time") && n == 2) {
            sc->time_min = atoi(tok[1]);
            if (sc->time_min < 0 || sc->time_min > 99) { err = 1; break; }
        } else if (!strcmp(tok[0], "cpu") && (n == 2 || n == 3)) {
            int port = atoi(tok[1]), level = n == 3 ? atoi(tok[2]) : 3;
            if (port < 0 || port >= SCRIPT_MAX_PORTS || level < 1 || level > 9) { err = 1; break; }
            sc->cpu_level[port] = level;
        } else if (!strcmp(tok[0], "costume") && n == 3) {
            int port = atoi(tok[1]), c = atoi(tok[2]);
            if (port < 0 || port >= SCRIPT_MAX_PORTS || c < 0 || c > 15) { err = 1; break; }
            sc->costume[port] = c;
        } else if (!strcmp(tok[0], "dummy") && n == 2) {
            int port = atoi(tok[1]);
            if (port < 0 || port >= SCRIPT_MAX_PORTS) { err = 1; break; }
            sc->dummy[port] = 1;
        } else if (!strcmp(tok[0], "percent") && (n == 3 || n == 4)) {
            script_percent *pc = &sc->percent[sc->npercent];
            if (sc->npercent == SCRIPT_MAX_PERCENT) { err = 1; break; }
            pc->port = atoi(tok[1]);
            pc->value = strtof(tok[2], NULL);
            pc->tick = n == 4 ? atol(tok[3]) : 0;
            if (pc->port < 0 || pc->port >= SCRIPT_MAX_PORTS || pc->tick < 0 ||
                (sc->npercent && pc->tick < sc->percent[sc->npercent - 1].tick)) { err = 1; break; }
            sc->npercent++;
        } else if (!strcmp(tok[0], "seed") && n == 2) {
            sc->has_seed = 1;
            sc->seed = (uint32_t)strtoul(tok[1], NULL, 0);
        } else if (isdigit((unsigned char)tok[0][0]) && (n == 5 || n == 7 || n == 9)) {
            script_event *e = &sc->events[sc->nevents];
            if (sc->nevents == SCRIPT_MAX_EVENTS || parse_buttons(tok[2], &e->buttons)) { err = 1; break; }
            e->tick = atol(tok[0]);
            e->port = atoi(tok[1]);
            e->sx = (int8_t)atoi(tok[3]);
            e->sy = (int8_t)atoi(tok[4]);
            if (n >= 7) { e->cx = (int8_t)atoi(tok[5]); e->cy = (int8_t)atoi(tok[6]); }
            if (n >= 9) { e->la = (uint8_t)atoi(tok[7]); e->ra = (uint8_t)atoi(tok[8]); }
            if (e->port < 0 || e->port >= SCRIPT_MAX_PORTS || (sc->nevents && e->tick < sc->events[sc->nevents - 1].tick)) {
                err = 1;
                break;
            }
            sc->nevents++;
        } else {
            err = 1;
        }
    }
    fclose(f);
    if (err) probe_log("%s:%d: bad line", path, lineno);
    for (int i = 0; !err && i < sc->nevents; i++)
        if (sc->dummy[sc->events[i].port]) {
            probe_log("%s: port %d is a dummy but has input lines", path, sc->events[i].port);
            err = 1;
        }
    return err;
}

const script_percent *script_percent_due(const script *sc, int *next, long tick)
{
    while (*next < sc->npercent && sc->percent[*next].tick < tick) (*next)++;   // missed: skip
    if (*next < sc->npercent && sc->percent[*next].tick == tick) return &sc->percent[(*next)++];
    return NULL;
}

void script_advance(const script *sc, int *next_event, long tick, script_held held[SCRIPT_MAX_PORTS])
{
    while (*next_event < sc->nevents && sc->events[*next_event].tick <= tick) {
        const script_event *e = &sc->events[(*next_event)++];
        script_held *h = &held[e->port];
        h->buttons = e->buttons;
        h->sx = e->sx; h->sy = e->sy; h->cx = e->cx; h->cy = e->cy;
        h->la = e->la; h->ra = e->ra;
    }
}

// --- call-site symbolization ---

typedef struct { uint32_t addr, size; char *name; } sym_entry;
static sym_entry *s_syms;
static int s_nsyms;

static int sym_cmp(const void *a, const void *b)
{
    uint32_t x = ((const sym_entry *)a)->addr, y = ((const sym_entry *)b)->addr;
    return x < y ? -1 : x > y;
}

// Accepts the decomp-toolkit format ("name = .text:0x80001234; // type:function size:0x40 ...")
// and plain "ADDR SIZE ... NAME" maps (hex, as Dolphin/CodeWarrior .map-derived function maps).
int symbols_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 1;
    char line[1024];
    int cap = 0;
    while (fgets(line, sizeof line, f)) {
        char name[512];
        unsigned addr = 0, size = 0;
        int ok = 0;
        if (sscanf(line, "%511s = .text:0x%x; // type:function size:0x%x", name, &addr, &size) == 3) {
            ok = 1;
        } else {
            char a[32], b[32];
            // "ADDR SIZE VADDR ALIGN NAME" (CodeWarrior map section lines, e.g. BrawlFuncMap.map)
            if (sscanf(line, "%31s %31s %*s %*s %511s", a, b, name) == 3 || sscanf(line, "%31s %31s %511s", a, b, name) == 3) {
                char *e1, *e2;
                addr = (unsigned)strtoul(a, &e1, 16);
                size = (unsigned)strtoul(b, &e2, 16);
                ok = !*e1 && !*e2 && addr >= 0x80000000u && size > 0;
            }
        }
        if (!ok) continue;
        if (s_nsyms == cap) {
            cap = cap ? cap * 2 : 4096;
            s_syms = realloc(s_syms, (size_t)cap * sizeof *s_syms);
        }
        s_syms[s_nsyms++] = (sym_entry){ addr, size, strdup(name) };
    }
    fclose(f);
    qsort(s_syms, (size_t)s_nsyms, sizeof *s_syms, sym_cmp);
    return s_nsyms == 0;
}

const char *symbols_lookup(uint32_t addr, uint32_t *offset)
{
    int lo = 0, hi = s_nsyms - 1, best = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (s_syms[mid].addr <= addr) { best = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    if (best < 0 || addr >= s_syms[best].addr + s_syms[best].size) return NULL;
    *offset = addr - s_syms[best].addr;
    return s_syms[best].name;
}

// --- the speed gate (the playtest's slow motion, pause and step; docs/PLAYTEST.md "Speed, pause and step") ---
//
// The router holds the speed state (padlink.h) and the probe's subscription (prcpu.h) hears it. At each play tick's start:
//   - the emulator's speed follows the state's step (set_speed 1, 0.5, 0.25, 0.125: Dolphin's own emulation speed, which
//     paces the CPU by sleeping, so the game, its video fields and the tick all slow alike; muted while it is not 1);
//   - while the state is paused the tick waits here, on the CPU thread between two ticks: the game's memory is exactly
//     as the last tick left it, nothing runs, the router and the pads (Dolphin's DSU thread) stay alive, and the last
//     picture stays presented. Each step the router asks for lets exactly ONE tick through (the tick counter, which this
//     function is called with, advances by one); resuming lets them all through again.
// The wait ends on its own when the router goes quiet (prcpu_speed reads that as 1x, running) or the emulator is stopping.
static struct PrCpu *s_sp_cpu;
static int s_sp_step;       // the step applied to the emulator (0 = the session's own speed)
static int s_sp_log;        // --speedlog
static int s_sp_waiting;    // a pause is in progress (logged once)

void probe_speed_attach(struct PrCpu *c, int speedlog) { s_sp_cpu = c, s_sp_log = speedlog; }

static void speed_poll(long tick, int *paused)
{
    PrCpu *c = s_sp_cpu;
    int64_t now = now_ns();
    prcpu_poll(c, (uint64_t)now);
    s32 step;
    bool p;
    prcpu_speed(c, (uint64_t)now, &step, &p);
    *paused = p;
    if (step != s_sp_step && !s_fast_boot) {
        s_sp_step = step;
        g_host->set_speed(pl_speed_factor(step));
        probe_log("speed: %s at tick %ld", pl_speed_name(step), tick);
    }
}

static void speed_gate(long tick)
{
    if (!s_sp_cpu || s_sp_cpu->fd < 0) return;
    int paused;
    speed_poll(tick, &paused);
    int stepped = 0;
    while (paused && !(stepped = prcpu_step_take(s_sp_cpu))) {
        if (!s_sp_waiting) probe_log("speed: paused before tick %ld", tick);
        s_sp_waiting = 1;
        if (g_host->stopping()) return;
        struct timespec ts = { 0, 2000000 };
        nanosleep(&ts, NULL);
        speed_poll(tick, &paused);
    }
    if (s_sp_waiting) probe_log(stepped ? "speed: step to tick %ld" : "speed: resumed at tick %ld", tick);
    s_sp_waiting = 0;
    if (s_sp_log) probe_log("speedlog tick %ld ms %lld", tick, (long long)((now_ns() - s_open_ns) / 1000000));
}

void probe_play_tick(long tick)
{
    static int64_t start_ns;
    if (tick == 0) {
        if (s_fast_boot) {
            s_fast_boot = 0;
            g_host->set_unthrottled(0);
        }
        start_ns = now_ns();
        double secs = (double)(start_ns - s_open_ns) / 1e9;
        probe_log("match started, %.2f s after the probe opened", secs);
        // The boot's emulated rate: about 60 fields/s means it ran at speed 1 (throttled, or paced by presenting)
        probe_log("boot: %ld fields in %.2f s (%.0f fields/s)", s_fields, secs, secs > 0 ? s_fields / secs : 0.0);
    } else if (tick == 180) {
        probe_log("match: 180 ticks in %.2f s", (double)(now_ns() - start_ns) / 1e9);
    }
    speed_gate(tick);
}
