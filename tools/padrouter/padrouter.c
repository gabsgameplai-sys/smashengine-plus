// padrouter — owns the GameCube adapter and routes its pads to our app, an emulator, or both (docs/PLAYTEST.md).
//
//   padrouter [--fake SCRIPT|idle|demo] [--mode engine|emu|mirror] [--log FILE] [--quiet]
//   padrouter switch engine|emu|mirror|toggle      (the running router, over its control port)
//   padrouter mark [NOTE...] | status | quit
//   padrouter place                                every fighter of both sides to its mark (data/playtest/marks.toml)
//   padrouter rotate [next|prev]                   the next (previous) three opponents of a --rotate session (docs/PLAYTEST.md)
//   padrouter bot 1-4|all on|off|toggle            the CPU on that player fighting or standing: our app's (its bot)
//                                                  and the emulator's own (its probe, a PL_ROLE_EMU_CPU client)
//   padrouter measure [SECONDS]                    the delivery latency of a running router's two streams
//   padrouter dsu-probe [SECONDS]                  a DSU client: print what the DSU server sends
//
// Only one process can hold the adapter's USB device, so in a playtest this one does, and forwards every report
// the moment it arrives:
//   - a DSU (Cemuhook UDP) server on 127.0.0.1:26760: Dolphin, Cemu and Eden read pads from it;
//   - "SMPR" datagrams to its subscribers on 127.0.0.1:26761: our app (--padrouter) and the mupen64plus input
//     plugin (tools/padrouter/m64input.c);
// to whichever side is live (padlink.h PlRouter: engine | emulator | mirror; the other side gets a neutral pad),
// switched by a pad combo or `padrouter switch`. A timestamped JSONL log (--log) keeps every pad change, every
// switch and every marker.
//
// The adapter is read as our app reads it directly (gcadapter.c: SDL's hid API over libusb, the 0x13 start
// command, gcpad.c for each port's origin and status). --fake replaces it with a scripted pad (no USB at all),
// for tests and for measuring.
#include <SDL3/SDL.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "gcpad.h"
#include "padlink.h"

#define GC_VID 0x057e
#define GC_PID 0x0337
#define MAX_DSU_CLIENTS 8
#define MAX_CLIENTS 8
#define DSU_CLIENT_TIMEOUT_NS 5000000000ull
// A pad a client asked for by slot that isn't connected (no adapter yet, no controller in that port) gets a "disconnected"
// packet this often. Cemu's DSU client (src/input/api/DSU/DSUControllerProvider.cpp) asks for a pad once when its profile
// loads and then only again on each packet it receives: a pad with nothing sent for DSU_CLIENT_TIMEOUT_NS lost Cemu for the
// whole session (its controller never asks again), so a router that found the adapter late, or a controller plugged in late,
// left Smash 4 without input. The keep-alive keeps the request chain going until the pad is there.
#define DSU_KEEPALIVE_NS 100000000ull
#define DSU_LIVE_NS 1000000000ull        // a client that asked this recently reads the pad (--expect-dsu's check)
#define DSU_WARN_EVERY_NS 10000000000ull
#define REPORT_NS 8000000ull   // the adapter's report period (125 Hz); --fake reports at the same rate

static u64 now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}

static bool s_quiet;
static void note(const char *fmt, ...)
{
    if (s_quiet) return;
    va_list ap;
    va_start(ap, fmt);
    fputs("padrouter: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static void die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("padrouter: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static int udp_bind(u16 port)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) die("socket: %s", strerror(errno));
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // localhost only: nothing here is for the network
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int udp_client(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) die("socket: %s", strerror(errno));
    return fd;
}

static struct sockaddr_in loopback(u16 port)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}

// ---------------------------------------------------------------------------------------------- state

typedef struct DsuClient {
    struct sockaddr_in addr;
    u64 last;      // its last request
    u64 since;     // its first request
    u64 requests;  // data requests so far
    u64 sent;      // pad data packets sent to it
    u64 keepalive; // when it last got a keep-alive (a disconnected pad's packet, below)
    u8 pads;       // which pads it asked for (bit per pad)
    u8 slot_pads;  // the pads it asked for by slot (DSU flags 1: Cemu's client)
} DsuClient;

typedef struct Client {
    struct sockaddr_in addr;
    u64 last;
    u8 role;
    u32 id;
} Client;

static struct {
    pthread_mutex_t lock;
    PlRouter r;
    int dsu_fd, cli_fd, ctl_fd;
    u32 server_id;
    DsuClient dsu[MAX_DSU_CLIENTS];
    Client cl[MAX_CLIENTS];
    u32 counter[PL_PORTS];
    u32 seq;
    PlPad in[PL_PORTS], last_logged[PL_PORTS], eng[PL_PORTS], emu[PL_PORTS];
    GcPort origin[PL_PORTS];
    FILE *log;
    u64 t0;
    bool adapter_open;
    const char *adapter_why;   // why it isn't open (`status` why=): "missing", "busy" (another program holds it), "refused"
    u64 reports;
    u64 last_send;             // when the stream last went out (an idle router repeats it, so a client's speed never goes stale)
    u8 expect_dsu;             // --expect-dsu: the pads an emulator should be reading over DSU (bit per pad; Cemu, Eden)
    u8 dsu_streamed;           // the pads some DSU client has been sent a connected pad's data for (logged once each)
    u64 dsu_warned[PL_PORTS];  // when --expect-dsu's warning was last given per pad
    struct { u8 speed, paused; u32 steps; } prev_speed;   // the speed state last logged (speed_what's difference)
    s32 engine_bots;          // our app's CPUs as its newest hello says (PlHello.bots; -1: not heard yet)
    s32 emu_bots;              // the emulator's CPUs as its probe's newest hello says (PL_ROLE_EMU_CPU; -1: none heard)
    volatile sig_atomic_t quit;
    const char *source;
    // the sound (PlRouter.sound_off; docs/PLAYTEST.md "Sound"): what was last logged, and the emulator's live hook (--emu-sound)
    u8 prev_sound;            // bit 0: our app off, bit 1: the emulator off (as last logged / sent to the hook)
    const char *emu_sound;    // "file" (Eden: a request file its probes build reads), "probe" (the stream's flag: m64probe), "none"
    const char *emu_sound_path, *emu_sound_why;
} S = { .lock = PTHREAD_MUTEX_INITIALIZER, .engine_bots = -1, .emu_bots = -1 };

static const char *const kRoleNames[PL_ROLE_COUNT] = { "engine", "emu", "emu_cpu" };
static const char *const kRoleText[PL_ROLE_COUNT] = { "engine", "emulator: the N64 plugin", "emulator: its probe (CPU commands)" };

static double secs(u64 t) { return (double)(t - S.t0) * 1e-9; }

static void log_line(const char *fmt, ...)
{
    if (!S.log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(S.log, fmt, ap);
    va_end(ap);
    fputc('\n', S.log);
    fflush(S.log);
}

static void log_event(u64 t, const char *ev, const char *by, const char *note_)
{
    if (!strcmp(ev, "marker"))
        log_line("{\"t\":%.6f,\"ev\":\"marker\",\"n\":%u,\"mode\":\"%s\",\"by\":\"%s\"%s%s%s}", secs(t), S.r.markers,
                 kPlModeNames[S.r.mode], by, note_ ? ",\"note\":\"" : "", note_ ? note_ : "", note_ ? "\"" : "");
    else
        log_line("{\"t\":%.6f,\"ev\":\"%s\",\"mode\":\"%s\",\"by\":\"%s\"}", secs(t), ev, kPlModeNames[S.r.mode], by);
}

static const char *mode_name(void) { return kPlModeNames[S.r.mode]; }

// "2,3" for a lane mask (P1 = bit 0), "all" for PL_BOT_ALL
static const char *lanes_text(u8 m, char *buf, size_t n)
{
    buf[0] = 0;
    if ((m & PL_BOT_ALL) == PL_BOT_ALL) {
        snprintf(buf, n, "all");
        return buf;
    }
    for (s32 l = 0; l < PL_PORTS; l++)
        if (m >> l & 1u) snprintf(buf + strlen(buf), n - strlen(buf), "%s%d", buf[0] ? "," : "", (int)l + 1);
    return buf;
}

// a client's CPUs as its hello says (PlHello.bots): "2:on,3:off,4:off", "none", "unknown" (no hello with them yet)
static const char *cpus_text(s32 bots, char *buf, size_t n)
{
    buf[0] = 0;
    if (bots < 0) {
        snprintf(buf, n, "unknown");
        return buf;
    }
    for (s32 l = 0; l < PL_PORTS; l++)
        if (bots >> (4 + l) & 1)
            snprintf(buf + strlen(buf), n - strlen(buf), "%s%d:%s", buf[0] ? "," : "", (int)l + 1, bots >> l & 1 ? "on" : "off");
    if (!buf[0]) snprintf(buf, n, "none");
    return buf;
}
static const char *bots_text(char *buf, size_t n) { return cpus_text(S.engine_bots, buf, n); }   // our app's

// --- the sound -----------------------------------------------------------------------------------------------------------
//
// The router holds each side's mute (PlRouter.sound_off). Our app reads its side's from the stream (PL_F_SOUND_OFF) and
// zeroes its output; the emulator is told through its hook (--emu-sound):
//   file:PATH   Eden (the probes build, docs/PLAYTEST.md "Sound"): "1" (muted) or "0" written to PATH (atomically: a
//               temporary file renamed); Eden polls it every 0.25 s, sets its audio_muted setting live, deletes it and
//               writes the state it applied to mute.state beside it
//   probe       the emulator's probe reads the stream's flag itself (SSB64: m64probe, mupen64plus's core audio mute)
//   none[:WHY]  no live control for this emulator: the router keeps the state, logs it and says so (WHY: which emulator)
static u8 sound_bits(void)
{
    return (u8)((plr_sound_off(&S.r, PL_SIDE_ENGINE) ? 1u : 0u) | (plr_sound_off(&S.r, PL_SIDE_EMU) ? 2u : 0u));
}

static const char *emu_sound_hook(bool off)
{
    static char why[1200];
    if (!strcmp(S.emu_sound, "probe")) return "sent (the probe takes the stream's flag)";
    if (strcmp(S.emu_sound, "file")) {
        snprintf(why, sizeof why, "not applied: no live mute for %s (docs/PLAYTEST.md Sound)", S.emu_sound_why ? S.emu_sound_why : "this emulator");
        return why;
    }
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", S.emu_sound_path);
    FILE *f = fopen(tmp, "w");
    bool ok = f && fputs(off ? "1\n" : "0\n", f) >= 0;
    if (f && fclose(f) != 0) ok = false;
    if (!ok || rename(tmp, S.emu_sound_path) != 0) {
        snprintf(why, sizeof why, "FAILED: cannot write %s", S.emu_sound_path);
        return why;
    }
    return "sent (Eden's mute request file)";
}

// After anything that may change the sound (a sound command, a switch under the automatic rule): logged once per change,
// the emulator's hook told when its side changed.
static void sound_check(u64 t, const char *by)
{
    u8 now = sound_bits(), was = S.prev_sound;
    if (now == was) return;
    S.prev_sound = now;
    const char *hook = (now ^ was) & 2u ? emu_sound_hook(now & 2u) : "unchanged";
    note("sound: %s (our app %s, the emulator %s; %s): emulator %s", plr_sound_name(&S.r), now & 1u ? "MUTED" : "on",
         now & 2u ? "MUTED" : "on", by, hook);
    log_line("{\"t\":%.6f,\"ev\":\"sound\",\"engine\":\"%s\",\"emu\":\"%s\",\"heard\":\"%s\",\"auto\":%s,\"emu_hook\":\"%s\",\"mode\":\"%s\",\"by\":\"%s\"}",
             secs(t), now & 1u ? "off" : "on", now & 2u ? "off" : "on", plr_sound_name(&S.r), S.r.sound_set ? "false" : "true", hook,
             mode_name(), by);
}

// a CPU command (the pad combo, `padrouter bot`): logged; it reaches the clients in the next datagram
static void bot_command(u64 t, const char *by)
{
    char l[32];
    lanes_text(S.r.bot_lanes, l, sizeof l);
    note("CPU %s %s (%s)", l, kPlBotOpNames[S.r.bot_op], by);
    log_line("{\"t\":%.6f,\"ev\":\"bot\",\"lanes\":\"%s\",\"op\":\"%s\",\"seq\":%u,\"mode\":\"%s\",\"by\":\"%s\"}", secs(t), l,
             kPlBotOpNames[S.r.bot_op], (unsigned)S.r.bot_seq, mode_name(), by);
}

// a place command (the Start combo, `padrouter place`, our app's hotkey): every fighter of both sides to its mark;
// logged, and it reaches the clients in the next datagram
static void place_command(u64 t, const char *by)
{
    note("place %u (%s)", S.r.places, by);
    log_line("{\"t\":%.6f,\"ev\":\"place\",\"n\":%u,\"seq\":%u,\"mode\":\"%s\",\"by\":\"%s\"}", secs(t), S.r.places,
             (unsigned)S.r.place_seq, mode_name(), by);
}

// a rotation command (the C-stick's upper diagonals, `padrouter rotate`, our app's keys): the opponents of a --rotate session
// go to the next (previous) three; the clients apply it from the next datagram, and `status` has the batch position (rotate=)
static void rotate_command(u64 t, const char *by)
{
    note("rotate %s -> position %d (%s)", S.r.rotate_prev ? "prev" : "next", (int)S.r.rotate_net, by);
    log_line("{\"t\":%.6f,\"ev\":\"rotate\",\"dir\":\"%s\",\"net\":%d,\"n\":%u,\"seq\":%u,\"mode\":\"%s\",\"by\":\"%s\"}", secs(t),
             S.r.rotate_prev ? "prev" : "next", (int)S.r.rotate_net, S.r.rotates, (unsigned)S.r.rotate_seq, mode_name(), by);
}

// a speed command (the C-stick combos, `padrouter speed|pause|resume|step`, our app's keys): logged with the state it left;
// it reaches the clients in the next datagram, which every client applies (the router holds the state, not the clients)
static const char *speed_what(void)
{
    bool dsp = S.r.speed != S.prev_speed.speed, dpa = S.r.paused != S.prev_speed.paused;
    const char *w = S.r.steps != S.prev_speed.steps ? "step" : dsp && dpa ? "normal" : dpa ? (S.r.paused ? "pause" : "resume")
                    : S.r.speed > S.prev_speed.speed ? "slower" : S.r.speed < S.prev_speed.speed ? "faster" : "none";
    S.prev_speed.speed = S.r.speed, S.prev_speed.paused = S.r.paused, S.prev_speed.steps = S.r.steps;
    return w;
}

static void speed_command(u64 t, const char *by)
{
    const char *what = speed_what();
    note("speed %s%s (%s: %s)", pl_speed_name(S.r.speed), S.r.paused ? ", PAUSED" : "", by, what);
    log_line("{\"t\":%.6f,\"ev\":\"speed\",\"speed\":\"%s\",\"paused\":%s,\"steps\":%u,\"step_seq\":%u,\"what\":\"%s\",\"mode\":\"%s\",\"by\":\"%s\"}",
             secs(t), pl_speed_name(S.r.speed), S.r.paused ? "true" : "false", S.r.steps, (unsigned)S.r.step_seq, what, mode_name(), by);
}

// ---------------------------------------------------------------------------------------------- forwarding

static void send_clients(u64 t)
{
    PlState st;
    memset(&st, 0, sizeof st);
    st.mode = S.r.mode;
    st.seq = ++S.seq;
    st.markers = S.r.markers;
    st.clock_ns = t;
    st.bot_seq = S.r.bot_seq;
    st.place_seq = S.r.place_seq;
    st.rotate_seq = S.r.rotate_seq;
    st.rotate_prev = S.r.rotate_prev;
    st.speed = S.r.speed;
    st.paused = S.r.paused;
    st.step_seq = S.r.step_seq;
    S.last_send = t;
    for (s32 l = 0; l < PL_PORTS; l++) st.bot_op[l] = S.r.bot_lanes >> l & 1u ? S.r.bot_op : PL_BOT_NONE;
    u8 buf[PL_STATE_SIZE];
    for (s32 i = 0; i < MAX_CLIENTS; i++) {
        Client *c = &S.cl[i];
        if (!c->last) continue;
        if (t - c->last > PL_CLIENT_TIMEOUT_NS) {
            note("client %u (%s) timed out", c->id, kRoleText[c->role]);
            memset(c, 0, sizeof *c);
            continue;
        }
        bool emu = c->role != PL_ROLE_ENGINE;   // (an emulator probe takes only the CPU command; it gets that side's pads)
        bool live = emu ? plr_emu_live(&S.r) : plr_engine_live(&S.r);
        bool off = plr_sound_off(&S.r, emu ? PL_SIDE_EMU : PL_SIDE_ENGINE), other = plr_sound_off(&S.r, emu ? PL_SIDE_ENGINE : PL_SIDE_EMU);
        st.flags = (u8)((live ? PL_F_LIVE : 0) | (!live ? PL_F_MUTE : 0) | (off ? PL_F_SOUND_OFF : 0) | (other ? PL_F_OTHER_SOUND_OFF : 0));
        memcpy(st.pad, emu ? S.emu : S.eng, sizeof st.pad);
        pl_state_write(buf, &st);
        sendto(S.cli_fd, buf, sizeof buf, 0, (struct sockaddr *)&c->addr, sizeof c->addr);
    }
    u8 d[DSU_PAD_DATA_SIZE];
    for (s32 i = 0; i < MAX_DSU_CLIENTS; i++) {
        DsuClient *c = &S.dsu[i];
        if (!c->last) continue;
        if (t - c->last > DSU_CLIENT_TIMEOUT_NS) {
            note("DSU client %s:%d stopped asking (%llu requests, %llu pad packets sent in %.1f s)", inet_ntoa(c->addr.sin_addr),
                 ntohs(c->addr.sin_port), (unsigned long long)c->requests, (unsigned long long)c->sent, (double)(c->last - c->since) * 1e-9);
            log_line("{\"t\":%.6f,\"ev\":\"dsu_client_gone\",\"port\":%d,\"requests\":%llu,\"sent\":%llu,\"secs\":%.3f}", secs(t),
                     ntohs(c->addr.sin_port), (unsigned long long)c->requests, (unsigned long long)c->sent, (double)(c->last - c->since) * 1e-9);
            memset(c, 0, sizeof *c);
            continue;
        }
        bool keep = t - c->keepalive >= DSU_KEEPALIVE_NS;
        for (s32 p = 0; p < PL_PORTS; p++) {
            if (!(c->pads & (1u << p))) continue;
            if (!S.emu[p].connected) {   // (the keep-alive: a disconnected slot's packet, so the client asks again)
                if (!(c->slot_pads & (1u << p)) || !keep) continue;
                PlPad none;
                memset(&none, 0, sizeof none);
                s32 n = dsu_write_pad_data(d, S.server_id, (u8)p, &none, S.counter[p], t / 1000ull);
                sendto(S.dsu_fd, d, (size_t)n, 0, (struct sockaddr *)&c->addr, sizeof c->addr);
                c->keepalive = t;
                continue;
            }
            s32 n = dsu_write_pad_data(d, S.server_id, (u8)p, &S.emu[p], ++S.counter[p], t / 1000ull);
            sendto(S.dsu_fd, d, (size_t)n, 0, (struct sockaddr *)&c->addr, sizeof c->addr);
            c->sent++;
            if (!(S.dsu_streamed & (1u << p))) {
                S.dsu_streamed |= (u8)(1u << p);
                note("DSU: pad %d streaming to 127.0.0.1:%d", (int)p + 1, ntohs(c->addr.sin_port));
                log_line("{\"t\":%.6f,\"ev\":\"dsu_stream\",\"pad\":%d,\"port\":%d}", secs(t), (int)p + 1, ntohs(c->addr.sin_port));
            }
        }
    }
}

static void log_pads(u64 t)
{
    for (s32 p = 0; p < PL_PORTS; p++) {
        const PlPad *a = &S.in[p], *b = &S.last_logged[p];
        if (a->connected == b->connected && !memcmp(&a->st, &b->st, sizeof a->st)) continue;
        S.last_logged[p] = *a;
        if (!a->connected) {
            log_line("{\"t\":%.6f,\"p\":%d,\"unplugged\":true}", secs(t), (int)p + 1);
            continue;
        }
        const GcStatus *s = &a->st;
        log_line("{\"t\":%.6f,\"p\":%d,\"to\":\"%s\",\"pad\":[%d,%d,%d,%d,%u,%u,%u]}", secs(t), (int)p + 1, mode_name(), s->sx, s->sy,
                 s->cx, s->cy, s->l, s->r, s->buttons);
    }
}

// --expect-dsu: a pad pressed for the emulator that no DSU client is reading by slot (none asked for it in the last DSU_LIVE_NS;
// Cemu asks by slot, so another emulator left running that asks for every pad, an Eden say, doesn't hide a Cemu that isn't) is
// said so, on stderr and in the log ("ev":"dsu_unread"), at most every DSU_WARN_EVERY_NS: the emulator isn't getting the
// controller (its DSU client never connected, or stopped asking). Under S.lock.
static bool pad_pressed(const PlPad *p)
{
    const GcStatus *s = &p->st;
    return p->connected && (s->buttons || s->sx > 40 || s->sx < -40 || s->sy > 40 || s->sy < -40 || s->l > PAD_CLICK_ANALOG || s->r > PAD_CLICK_ANALOG);
}

static void dsu_check(u64 t)
{
    if (!S.expect_dsu || !plr_emu_live(&S.r)) return;
    for (s32 p = 0; p < PL_PORTS; p++) {
        if (!(S.expect_dsu & (1u << p)) || !pad_pressed(&S.emu[p])) continue;
        u64 newest = 0;
        for (s32 i = 0; i < MAX_DSU_CLIENTS; i++)
            if (S.dsu[i].last && (S.dsu[i].slot_pads & (1u << p)) && S.dsu[i].last > newest) newest = S.dsu[i].last;
        if (newest && t - newest < DSU_LIVE_NS) continue;
        if (S.dsu_warned[p] && t - S.dsu_warned[p] < DSU_WARN_EVERY_NS) continue;
        S.dsu_warned[p] = t;
        note("WARNING: pad %d is pressed but the emulator isn't reading it (%s): it gets no input from this controller; "
             "restart the session (docs/PLAYTEST.md §15)", (int)p + 1,
             newest ? "its DSU client stopped asking" : "no DSU client has asked for this pad");
        log_line("{\"t\":%.6f,\"ev\":\"dsu_unread\",\"pad\":%d,\"last_request\":%.3f}", secs(t), (int)p + 1, newest ? secs(newest) : -1.0);
    }
}

// One report's pads (origin applied), routed and forwarded at once. Called by the reader thread.
static void route(const PlPad in[PL_PORTS], u64 t)
{
    pthread_mutex_lock(&S.lock);
    memcpy(S.in, in, sizeof S.in);
    S.reports++;
    u32 ev = plr_update(&S.r, in, t, S.eng, S.emu);
    if (ev & PL_EV_SWITCH) {
        note("-> %s (pad combo)", mode_name());
        log_event(t, "switch", "pad", NULL);
    }
    if (ev & PL_EV_MARKER) {
        note("marker %u (pad combo)", S.r.markers);
        log_event(t, "marker", "pad", NULL);
    }
    if (ev & PL_EV_BOT) bot_command(t, "pad");
    if (ev & PL_EV_PLACE) place_command(t, "pad");
    if (ev & PL_EV_ROTATE) rotate_command(t, "pad");
    if (ev & PL_EV_SPEED) speed_command(t, "pad");
    if (ev & (PL_EV_SOUND | PL_EV_SWITCH)) sound_check(t, ev & PL_EV_SOUND ? "pad combo" : "the automatic rule: pad combo switch");
    log_pads(t);
    send_clients(t);
    dsu_check(t);
    pthread_mutex_unlock(&S.lock);
}

// ---------------------------------------------------------------------------------------------- the tick lock
//
// Per match tick, one row of pads for both sides (docs/PLAYTEST.md §10, padlink.h "SMPT"). The first side to ask
// for (epoch, tick) fixes the row: the router samples what it routes to each side at that instant. The other side
// gets that row when it asks, however late (unless it is older than LOCK_STALE_NS: then the live pads, flagged).
// To keep the sides near each other, a request more than `lead` ticks ahead of the other (active) side's newest
// tick is held until the other catches up (LOCK_HOLD_NS at most), and a side's first request waits for the other
// side's first (LOCK_START_HOLD_NS) when the other is expected (--lock-expect): the sides start together.

#define LOCK_RING 8192                    // rows kept (2.3 minutes of ticks)
#define LOCK_ACTIVE_NS 500000000ull       // a side that asked this recently is playing
#define LOCK_HOLD_NS 400000000ull         // the longest a request is held for a slower side (a longer stall loses the lock)
#define LOCK_START_HOLD_NS 60000000000ull // ...and for the other side to arrive at the match's first tick
#define LOCK_STALE_NS 300000000ull        // a follower served a row this old plays live instead (the sides are out of step)

typedef struct LockRow {
    bool used;
    u8 first, served;             // the side that fixed it; sides served (bit per side)
    u32 epoch, tick;
    u64 fixed;
    PlPad pad[2][PL_PORTS];       // [0] what the engine got, [1] what the emulator got
} LockRow;

typedef struct LockSide {
    bool ever, pend, was_held;
    u32 epoch, tick;              // the newest request's
    u64 last_ask, since, alive_at;
    u32 decoupled;                // the epoch whose hold ran out: no more holds for it (the sides are out of step)
    struct sockaddr_in addr;
    PlTickReq req;                // the request in service
    u64 asks, lead, follow, stale, holds, timeouts, hold_ns, hold_max_ns, age_sum_us, age_max_us;
} LockSide;

static struct {
    bool on;
    u8 expect;                    // sides expected to play locked (bit 0 engine, bit 1 emulator)
    s32 lead;
    LockRow *ring;
    LockSide side[2];
    u64 rows;
} L = { .on = true, .lead = PL_LOCK_LEAD };

static const char *const kSideNames[2] = { "engine", "emu" };

static void pads_json(char *buf, size_t n, const PlPad pad[PL_PORTS])
{
    size_t k = 0;
    buf[k++] = '[';
    for (s32 p = 0; p < PL_PORTS && k + 48 < n; p++) {
        const GcStatus *s = &pad[p].st;
        if (!pad[p].connected) k += (size_t)snprintf(buf + k, n - k, "%snull", p ? "," : "");
        else k += (size_t)snprintf(buf + k, n - k, "%s[%d,%d,%d,%d,%u,%u,%u]", p ? "," : "", s->sx, s->sy, s->cx, s->cy, s->l, s->r, s->buttons);
    }
    snprintf(buf + k, n - k, "]");
}

static void lock_send(int side, u8 kind, u8 flags, u32 age_us, const PlPad pad[PL_PORTS], u64 t)
{
    LockSide *sd = &L.side[side];
    PlTickRow row;
    memset(&row, 0, sizeof row);
    row.kind = kind;
    row.flags = flags;
    row.epoch = sd->req.epoch;
    row.tick = sd->req.tick;
    row.seq = sd->req.seq;
    row.age_us = age_us;
    row.clock_ns = t;
    if (pad) memcpy(row.pad, pad, sizeof row.pad);
    u8 buf[PL_TICKROW_SIZE];
    pl_tickrow_write(buf, &row);
    sendto(S.cli_fd, buf, sizeof buf, 0, (struct sockaddr *)&sd->addr, sizeof sd->addr);
}

// The row of (epoch, tick), fixed now from what is routed if no side has asked for it yet.
static LockRow *lock_row(const PlTickReq *rq, int side, u64 t, bool *fresh)
{
    LockRow *r = &L.ring[rq->tick % LOCK_RING];
    if (r->used && r->epoch == rq->epoch && r->tick == rq->tick) {
        *fresh = false;
        return r;
    }
    memset(r, 0, sizeof *r);
    r->used = true;
    r->first = (u8)side;
    r->epoch = rq->epoch;
    r->tick = rq->tick;
    r->fixed = t;
    memcpy(r->pad[0], S.eng, sizeof r->pad[0]);
    memcpy(r->pad[1], S.emu, sizeof r->pad[1]);
    L.rows++;
    *fresh = true;
    if (S.log) {
        char e[400], m[400];
        pads_json(e, sizeof e, r->pad[0]);
        pads_json(m, sizeof m, r->pad[1]);
        log_line("{\"t\":%.6f,\"ev\":\"row\",\"e\":%u,\"k\":%u,\"by\":\"%s\",\"mode\":\"%s\",\"engine\":%s,\"emu\":%s}", secs(t), r->epoch,
                 r->tick, kSideNames[side], mode_name(), e, m);
    }
    return r;
}

static void lock_serve(int side, u64 t)
{
    LockSide *sd = &L.side[side];
    bool fresh;
    LockRow *r = lock_row(&sd->req, side, t, &fresh);
    bool live = side == 0 ? plr_engine_live(&S.r) : plr_emu_live(&S.r);
    u8 flags = live ? PL_TKF_LIVE : 0;
    u32 age_us = 0;
    const PlPad *pads = r->pad[side];
    sd->asks++;
    if (!L.on) {   // --no-lock: every request is answered with the live pads, flagged
        flags |= PL_TKF_STALE;
        pads = side == 0 ? S.eng : S.emu;
        sd->stale++;
    } else if (fresh) {
        flags |= PL_TKF_FIRST;
        sd->lead++;
    } else if (r->first == side) {
        flags |= PL_TKF_FIRST;   // (the same request again)
    } else {
        u64 age = t - r->fixed;
        age_us = age / 1000ull > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)(age / 1000ull);
        if (!(r->served >> side & 1u)) {
            if (age > LOCK_STALE_NS) {
                flags |= PL_TKF_STALE;
                pads = side == 0 ? S.eng : S.emu;
                sd->stale++;
                log_line("{\"t\":%.6f,\"ev\":\"stale\",\"e\":%u,\"k\":%u,\"to\":\"%s\",\"age_ms\":%.3f}", secs(t), r->epoch, r->tick,
                         kSideNames[side], (double)age * 1e-6);
            } else {
                sd->follow++;
                sd->age_sum_us += age_us;
                if (age_us > sd->age_max_us) sd->age_max_us = age_us;
                log_line("{\"t\":%.6f,\"ev\":\"serve\",\"e\":%u,\"k\":%u,\"to\":\"%s\",\"age_ms\":%.3f}", secs(t), r->epoch, r->tick,
                         kSideNames[side], (double)age * 1e-6);
            }
        }
    }
    r->served |= (u8)(1u << side);
    if (sd->was_held) {
        u64 held = t - sd->since;
        sd->holds++;
        sd->hold_ns += held;
        if (held > sd->hold_max_ns) sd->hold_max_ns = held;
    }
    sd->was_held = false;
    lock_send(side, PL_TK_ROW, flags, age_us, pads, t);
    sd->pend = false;
}

// Serve side's pending request if nothing holds it. True when nothing is pending any more.
static bool lock_try_serve(int side, u64 t)
{
    LockSide *sd = &L.side[side], *ot = &L.side[1 - side];
    if (!sd->pend) return true;
    if (L.on && sd->decoupled != sd->req.epoch) {
        bool hold = false;
        u64 limit = 0;
        bool ot_here = ot->ever && ot->epoch == sd->req.epoch && (ot->pend || (ot->last_ask && t - ot->last_ask < LOCK_ACTIVE_NS));
        if (!ot->ever && (L.expect >> (1 - side) & 1u)) hold = true, limit = LOCK_START_HOLD_NS;
        else if (ot_here && sd->req.tick > ot->tick + (u32)L.lead) hold = true, limit = LOCK_HOLD_NS;
        if (hold) {
            if (t - sd->since < limit) {
                sd->was_held = true;
                if (t >= sd->alive_at) {
                    lock_send(side, PL_TK_HOLD, 0, 0, NULL, t);
                    sd->alive_at = t + PL_LOCK_ALIVE_NS;
                }
                return false;
            }
            sd->timeouts++;
            sd->decoupled = sd->req.epoch;
            log_line("{\"t\":%.6f,\"ev\":\"lockhold_timeout\",\"side\":\"%s\",\"e\":%u,\"k\":%u,\"other_k\":%u,\"waited_ms\":%.1f}", secs(t),
                     kSideNames[side], sd->req.epoch, sd->req.tick, ot->tick, (double)(t - sd->since) * 1e-6);
            note("tick lock lost: the %s waited %.1f s for the %s at tick %u (epoch %u); no more holds this match, a side that is behind plays live",
                 kSideNames[side], (double)(t - sd->since) * 1e-9, kSideNames[1 - side], sd->req.tick, sd->req.epoch);
        }
    }
    lock_serve(side, t);
    return true;
}

static void lock_pump(u64 t)
{
    for (int i = 0; i < 2; i++) lock_try_serve(i, t);
}

static bool lock_pending(void) { return L.side[0].pend || L.side[1].pend; }

static void lock_request(const PlTickReq *rq, const struct sockaddr_in *from, u64 t)
{
    int side = rq->role == PL_ROLE_ENGINE ? 0 : 1;
    LockSide *sd = &L.side[side];
    if (!L.ring) return;
    sd->addr = *from;
    if (rq->flags & PL_TQ_BYE) {
        if (sd->ever) log_line("{\"t\":%.6f,\"ev\":\"lock_bye\",\"side\":\"%s\"}", secs(t), kSideNames[side]);
        sd->pend = false;
        sd->was_held = false;
        sd->last_ask = 0;
        lock_pump(t);   // (the other side no longer waits for this one)
        return;
    }
    bool same = sd->pend && sd->req.epoch == rq->epoch && sd->req.tick == rq->tick;
    if (!sd->ever) {
        note("tick lock: the %s asks for its first tick (epoch %u, tick %u)", kSideNames[side], rq->epoch, rq->tick);
        log_line("{\"t\":%.6f,\"ev\":\"lock_start\",\"side\":\"%s\",\"e\":%u,\"k\":%u}", secs(t), kSideNames[side], rq->epoch, rq->tick);
    }
    sd->ever = true;
    sd->epoch = rq->epoch;
    sd->tick = rq->tick;
    sd->last_ask = t;
    sd->req = *rq;
    if (!same) {
        sd->pend = true;
        sd->since = t;
        sd->alive_at = 0;
        sd->was_held = false;
    }
    lock_try_serve(side, t);
    lock_pump(t);   // (this arrival may release the other side's held request)
}

static void lock_stats(char *buf, size_t n)
{
    size_t k = (size_t)snprintf(buf, n, "lock=%s rows=%llu lead=%d", L.on ? "on" : "off", (unsigned long long)L.rows, (int)L.lead);
    for (int i = 0; i < 2 && k < n; i++) {
        const LockSide *s = &L.side[i];
        k += (size_t)snprintf(buf + k, n - k,
                              " %s[asks=%llu lead=%llu follow=%llu stale=%llu holds=%llu hold_ms_avg=%.2f hold_ms_max=%.2f timeouts=%llu age_ms_avg=%.2f "
                              "age_ms_max=%.2f]",
                              kSideNames[i], (unsigned long long)s->asks, (unsigned long long)s->lead, (unsigned long long)s->follow,
                              (unsigned long long)s->stale, (unsigned long long)s->holds, s->holds ? (double)s->hold_ns / (double)s->holds * 1e-6 : 0.0,
                              (double)s->hold_max_ns * 1e-6, (unsigned long long)s->timeouts,
                              s->follow ? (double)s->age_sum_us / (double)s->follow * 1e-3 : 0.0, (double)s->age_max_us * 1e-3);
    }
}

// ---------------------------------------------------------------------------------------------- sources

static void raw_to_pads(const GcRaw raw[GC_PORTS], u64 t, PlPad out[PL_PORTS])
{
    for (s32 p = 0; p < PL_PORTS; p++) {
        bool was = S.origin[p].connected;
        out[p].connected = gcpad_port_update(&S.origin[p], &raw[p], t);
        if (out[p].connected != was) note("port %d %s", (int)p + 1, out[p].connected ? "connected" : "unplugged");
        if (out[p].connected) out[p].st = gcpad_status(&raw[p], &S.origin[p].origin);
        else memset(&out[p].st, 0, sizeof out[p].st);
    }
}

// The adapter (gcadapter.c's open sequence), read blocking: each report is routed as soon as it arrives.
static void *adapter_thread(void *arg)
{
    (void)arg;
    if (SDL_hid_init() != 0) die("SDL_hid_init: %s", SDL_GetError());
    u64 last_msg = 0;
    while (!S.quit) {
        SDL_hid_device *dev = NULL;
        SDL_hid_device_info *list = SDL_hid_enumerate(GC_VID, GC_PID);
        bool found = list != NULL;
        const char *why = NULL;
        for (SDL_hid_device_info *d = list; d && !dev; d = d->next) {
            dev = SDL_hid_open_path(d->path);
            if (!dev) { S.adapter_why = "busy"; why = "it is there but won't open: another program holds it (Dolphin, Cemu, Eden, or smashengine "
                              "with GC ADAPTER: DIRECT; quit it or switch its adapter use off)"; continue; }
            u8 init = 0x13;   // ref: dolphin GCAdapter.cpp AddGCAdapter: the 0x13 command starts the reports
            if (SDL_hid_write(dev, &init, 1) != 1) {
                why = "it opened but refused the start command";
                S.adapter_why = "refused";
                SDL_hid_close(dev);
                dev = NULL;
            }
        }
        SDL_hid_free_enumeration(list);
        if (!dev) {
            if (!found) S.adapter_why = "missing";
            u64 t = now_ns();
            if (!last_msg || t - last_msg > 30000000000ull) {
                note("%s; retrying every 2 s", found ? why : "no GameCube adapter (057e:0337) found: is it plugged in, in Wii U mode?");
                last_msg = t;
            }
            for (int i = 0; i < 20 && !S.quit; i++) SDL_Delay(100);
            continue;
        }
        note("adapter open (raw reports, the console's origin per port)");
        S.adapter_open = true;
        last_msg = 0;
        u64 last_report = now_ns();
        while (!S.quit) {
            u8 pkt[64];
            int n = SDL_hid_read_timeout(dev, pkt, sizeof pkt, 100);
            u64 t = now_ns();
            if (n < 0) { note("adapter read failed (%s): unplugged? reopening", SDL_GetError()); break; }
            if (n == 0) {
                if (t - last_report > 2000000000ull) { note("no reports for 2 s: reopening the adapter"); break; }
                continue;
            }
            GcRaw raw[GC_PORTS];
            if (!gcpad_parse_report(pkt, n, raw)) continue;
            last_report = t;
            PlPad pads[PL_PORTS];
            raw_to_pads(raw, t, pads);
            route(pads, t);
        }
        S.adapter_open = false;
        SDL_hid_close(dev);
        PlPad none[PL_PORTS];
        memset(none, 0, sizeof none);
        route(none, now_ns());
    }
    SDL_hid_exit();
    return NULL;
}

// --fake: a scripted pad. A script is lines "T_MS PORT BUTTONS SX SY [CX CY L R]" (BUTTONS: '-' or names joined by
// '+': A B X Y Z L R START UP DOWN LEFT RIGHT; L and R are the triggers' clicks), each holding from T_MS until the
// next line for that port; "T_MS PORT unplug" unplugs it; "loop T_MS" restarts the script at that time. The
// built-ins: idle (port 1 plugged in, neutral), demo (port 1 walks right and left and jumps, forever).
typedef struct FakeLine { u64 t; s32 port; bool unplug; GcStatus st; } FakeLine;
static FakeLine *s_fake;
static s32 s_nfake;
static u64 s_fake_loop;

static u16 parse_buttons(const char *s)
{
    static const struct { const char *n; u16 b; } names[] = {
        { "A", PAD_A }, { "B", PAD_B }, { "X", PAD_X }, { "Y", PAD_Y }, { "Z", PAD_Z }, { "L", PAD_L }, { "R", PAD_R },
        { "START", PAD_START }, { "UP", PAD_DUP }, { "DOWN", PAD_DDOWN }, { "LEFT", PAD_DLEFT }, { "RIGHT", PAD_DRIGHT },
    };
    u16 b = 0;
    if (!strcmp(s, "-")) return 0;
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    for (char *tok = strtok(tmp, "+"); tok; tok = strtok(NULL, "+")) {
        bool ok = false;
        for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
            if (!strcasecmp(tok, names[i].n)) b |= names[i].b, ok = true;
        if (!ok) die("--fake: unknown button '%s'", tok);
    }
    return b;
}

static void fake_add(const char *line)
{
    char btn[128];
    long long t;
    int port, sx = 0, sy = 0, cx = 0, cy = 0, l = 0, r = 0;
    if (sscanf(line, "loop %lld", &t) == 1) { s_fake_loop = (u64)t; return; }
    int n = sscanf(line, "%lld %d %127s %d %d %d %d %d %d", &t, &port, btn, &sx, &sy, &cx, &cy, &l, &r);
    if (n < 3 || port < 1 || port > PL_PORTS) die("--fake: bad line '%s'", line);
    s_fake = realloc(s_fake, sizeof *s_fake * (size_t)(s_nfake + 1));
    FakeLine *f = &s_fake[s_nfake++];
    memset(f, 0, sizeof *f);
    f->t = (u64)t;
    f->port = port - 1;
    if (!strcmp(btn, "unplug")) { f->unplug = true; return; }
    f->st.buttons = parse_buttons(btn);
    f->st.sx = (s8)sx, f->st.sy = (s8)sy, f->st.cx = (s8)cx, f->st.cy = (s8)cy;
    f->st.l = (u8)l, f->st.r = (u8)r;
}

static void fake_load(const char *spec)
{
    if (!strcmp(spec, "idle")) {
        fake_add("0 1 - 0 0");
        return;
    }
    if (!strcmp(spec, "demo")) {
        const char *lines[] = { "0 1 - 0 0", "1000 1 - 80 0", "2000 1 - 0 0", "2500 1 X 0 0", "2600 1 - 0 0", "3500 1 - -80 0",
                                "4500 1 - 0 0", "5000 1 A 0 0", "5100 1 - 0 0", "loop 6000" };
        for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) fake_add(lines[i]);
        return;
    }
    FILE *f = fopen(spec, "r");
    if (!f) die("--fake %s: not idle, demo or a readable script", spec);
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#');
        if (h) *h = 0;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p && *p != '\n') fake_add(p);
    }
    fclose(f);
    if (!s_nfake) die("--fake %s: no lines", spec);
}

static void *fake_thread(void *arg)
{
    (void)arg;
    u64 start = now_ns(), next = start;
    note("fake pad source (%d lines%s): no adapter is opened", (int)s_nfake, s_fake_loop ? ", looping" : "");
    while (!S.quit) {
        u64 t = now_ns();
        if (t < next) {
            struct timespec ts = { 0, (long)(next - t) };
            nanosleep(&ts, NULL);
            continue;
        }
        next += REPORT_NS;
        u64 ms = (t - start) / 1000000ull;
        if (s_fake_loop && ms >= s_fake_loop) ms %= s_fake_loop;
        PlPad pads[PL_PORTS];
        memset(pads, 0, sizeof pads);
        for (s32 i = 0; i < s_nfake; i++) {
            const FakeLine *f = &s_fake[i];
            if (f->t > ms) continue;
            pads[f->port].connected = !f->unplug;
            pads[f->port].st = f->unplug ? (GcStatus){ 0 } : f->st;
        }
        route(pads, t);
    }
    return NULL;
}

// ---------------------------------------------------------------------------------------------- requests

static void dsu_request(const u8 *buf, s32 n, const struct sockaddr_in *from, u64 t)
{
    DsuRequest rq;
    if (!dsu_parse_request(buf, n, &rq)) return;
    u8 out[DSU_PAD_DATA_SIZE];
    if (rq.type == DSU_MSG_VERSION) {
        s32 k = dsu_write_version(out, S.server_id);
        sendto(S.dsu_fd, out, (size_t)k, 0, (const struct sockaddr *)from, sizeof *from);
    } else if (rq.type == DSU_MSG_PORTS) {
        for (u32 i = 0; i < rq.count; i++) {
            u8 p = rq.pads[i];
            if (p >= PL_PORTS) continue;
            s32 k = dsu_write_port_info(out, S.server_id, p, S.in[p].connected);
            sendto(S.dsu_fd, out, (size_t)k, 0, (const struct sockaddr *)from, sizeof *from);
        }
    } else {
        s32 slot = -1;
        for (s32 i = 0; i < MAX_DSU_CLIENTS && slot < 0; i++)
            if (S.dsu[i].last && S.dsu[i].addr.sin_port == from->sin_port && S.dsu[i].addr.sin_addr.s_addr == from->sin_addr.s_addr) slot = i;
        if (slot < 0) {
            for (s32 i = 0; i < MAX_DSU_CLIENTS && slot < 0; i++)
                if (!S.dsu[i].last) slot = i;
            if (slot < 0) return;
            memset(&S.dsu[slot], 0, sizeof S.dsu[slot]);
            S.dsu[slot].addr = *from;
            S.dsu[slot].since = t;
            note("DSU client %s:%d", inet_ntoa(from->sin_addr), ntohs(from->sin_port));
            log_line("{\"t\":%.6f,\"ev\":\"dsu_client\",\"port\":%d}", secs(t), ntohs(from->sin_port));
        }
        S.dsu[slot].last = t;
        S.dsu[slot].requests++;
        S.dsu[slot].pads |= rq.flags == 1 ? (u8)(rq.pad < PL_PORTS ? 1u << rq.pad : 0) : 0x0F;
        if (rq.flags == 1 && rq.pad < PL_PORTS) S.dsu[slot].slot_pads |= (u8)(1u << rq.pad);
    }
}

static void client_hello(const u8 *buf, s32 n, const struct sockaddr_in *from, u64 t)
{
    PlHello h;
    if (!pl_hello_read(buf, n, &h)) return;
    s32 slot = -1;
    for (s32 i = 0; i < MAX_CLIENTS && slot < 0; i++)
        if (S.cl[i].last && S.cl[i].addr.sin_port == from->sin_port && S.cl[i].addr.sin_addr.s_addr == from->sin_addr.s_addr) slot = i;
    if (h.cmd == PL_CMD_BYE) {
        if (slot >= 0) {
            note("client %u left", S.cl[slot].id);
            memset(&S.cl[slot], 0, sizeof S.cl[slot]);
        }
        return;
    }
    if (slot < 0) {
        for (s32 i = 0; i < MAX_CLIENTS && slot < 0; i++)
            if (!S.cl[i].last) slot = i;
        if (slot < 0) return;
        s32 others = 0;
        for (s32 i = 0; i < MAX_CLIENTS; i++) others += S.cl[i].last != 0;
        if (!others && (S.r.speed || S.r.paused)) {   // the first client of a session: 1x and running (a slow state of an earlier session is no one's)
            plr_speed_normal(&S.r);
            speed_command(t, "session start");
        }
        S.cl[slot].addr = *from;
        note("client %u (%s)", h.id, kRoleText[h.role]);
        log_line("{\"t\":%.6f,\"ev\":\"client\",\"role\":\"%s\",\"id\":%u}", secs(t), kRoleNames[h.role], h.id);
    }
    if (h.role == PL_ROLE_ENGINE && (s32)h.bots != S.engine_bots) {   // our app's CPUs: first heard, or one switched
        S.engine_bots = h.bots;
        char b[64];
        note("our app's CPUs: %s", bots_text(b, sizeof b));
        log_line("{\"t\":%.6f,\"ev\":\"cpus\",\"cpus\":\"%s\"}", secs(t), b);
    }
    if (h.role == PL_ROLE_EMU_CPU && (s32)h.bots != S.emu_bots) {   // the emulator's CPUs (its probe): first heard, or one switched
        S.emu_bots = h.bots;
        char b[64];
        note("the emulator's CPUs: %s", cpus_text(S.emu_bots, b, sizeof b));
        log_line("{\"t\":%.6f,\"ev\":\"emu_cpus\",\"cpus\":\"%s\"}", secs(t), b);
    }
    S.cl[slot].last = t;
    S.cl[slot].role = h.role;
    S.cl[slot].id = h.id;
    if (h.cmd == PL_CMD_MARK) {
        plr_mark(&S.r);
        note("marker %u (%s)", S.r.markers, h.role == PL_ROLE_EMU ? "emulator" : "engine hotkey");
        log_event(t, "marker", h.role == PL_ROLE_EMU ? "emu" : "engine", NULL);
        send_clients(t);   // at once, so the app shows it this frame
    }
    if (h.cmd == PL_CMD_PLACE) {
        plr_place(&S.r);
        place_command(t, h.role == PL_ROLE_EMU ? "emu" : "engine hotkey");
        send_clients(t);
    }
    if (h.cmd == PL_CMD_ROTATE_NEXT || h.cmd == PL_CMD_ROTATE_PREV) {   // our app's rotation keys
        plr_rotate(&S.r, h.cmd == PL_CMD_ROTATE_PREV);
        rotate_command(t, "engine hotkey");
        send_clients(t);
    }
    if (h.cmd >= PL_CMD_SLOWER && h.cmd <= PL_CMD_STEP) {   // our app's speed keys
        switch (h.cmd) {
        case PL_CMD_SLOWER: if (!S.r.paused) plr_speed_slower(&S.r); break;
        case PL_CMD_FASTER: plr_speed_faster(&S.r); break;
        case PL_CMD_NORMAL: plr_speed_normal(&S.r); break;
        case PL_CMD_PAUSE: plr_pause_toggle(&S.r); break;
        default: plr_step(&S.r, 1); break;
        }
        speed_command(t, "engine hotkey");
        send_clients(t);
    }
    if (h.cmd == PL_CMD_SOUND_ENGINE || h.cmd == PL_CMD_SOUND_EMU) {   // our app's mute keys / buttons: a side toggled
        plr_sound_toggle(&S.r, h.cmd == PL_CMD_SOUND_ENGINE ? PL_SIDE_ENGINE : PL_SIDE_EMU);
        sound_check(t, "engine hotkey");
        send_clients(t);
    }
}

static void control(char *cmd, s32 n, const struct sockaddr_in *from, u64 t)
{
    cmd[n] = 0;
    while (n > 0 && (cmd[n - 1] == '\n' || cmd[n - 1] == ' ')) cmd[--n] = 0;
    char reply[512];
    char *arg = strchr(cmd, ' ');
    if (arg) *arg++ = 0;
    if (!strcmp(cmd, "switch")) {
        s32 m = arg && !strcmp(arg, "toggle") ? (S.r.mode == PL_TO_ENGINE ? PL_TO_EMU : PL_TO_ENGINE) : pl_mode_parse(arg);
        if (m < 0) {
            snprintf(reply, sizeof reply, "error: switch engine|emu|mirror|toggle");
        } else {
            plr_set_mode(&S.r, m);
            plr_update(&S.r, S.in, t, S.eng, S.emu);   // (route the newest report anew now, not at the next one: a tick fixed next gets the new routing)
            note("-> %s (command)", mode_name());
            log_event(t, "switch", "cli", NULL);
            sound_check(t, "the automatic rule: cli switch");
            send_clients(t);
            snprintf(reply, sizeof reply, "ok %s", mode_name());
        }
    } else if (!strcmp(cmd, "mark")) {
        plr_mark(&S.r);
        // (a note is the user's own words: quotes and backslashes dropped so the log stays JSON)
        char clean[200] = { 0 };
        for (s32 i = 0, k = 0; arg && arg[i] && k < (s32)sizeof clean - 1; i++)
            if (arg[i] != '"' && arg[i] != '\\' && (u8)arg[i] >= 32) clean[k++] = arg[i];
        note("marker %u (command)%s%s", S.r.markers, clean[0] ? ": " : "", clean);
        log_event(t, "marker", "cli", clean[0] ? clean : NULL);
        send_clients(t);
        snprintf(reply, sizeof reply, "ok marker %u", S.r.markers);
    } else if (!strcmp(cmd, "place")) {
        // place: every fighter of both sides to its mark (data/playtest/marks.toml), standing
        plr_place(&S.r);
        place_command(t, "cli");
        send_clients(t);
        snprintf(reply, sizeof reply, "ok place %u", S.r.places);
    } else if (!strcmp(cmd, "rotate")) {
        // rotate [next|prev]: the opponents of a --rotate session (our app's and smdev's emulator side follow it)
        bool prev = arg && !strcmp(arg, "prev");
        if (arg && !prev && strcmp(arg, "next")) {
            snprintf(reply, sizeof reply, "error: rotate [next|prev]");
        } else {
            plr_rotate(&S.r, prev);
            rotate_command(t, "cli");
            send_clients(t);
            snprintf(reply, sizeof reply, "ok rotate=%d", (int)S.r.rotate_net);
        }
    } else if (!strcmp(cmd, "speed") || !strcmp(cmd, "pause") || !strcmp(cmd, "resume") || !strcmp(cmd, "step")) {
        // speed 1|0.5|0.25|0.125, pause, resume, step [N]: both sides' pacing (the router holds the state; the C-stick combos do the same)
        bool ok = true;
        if (!strcmp(cmd, "speed")) {
            s32 k = pl_speed_parse(arg);
            if (k < 0) ok = false;
            else {
                plr_speed_set(&S.r, k);
                speed_command(t, "cli");
            }
        } else if (!strcmp(cmd, "pause")) {
            plr_pause_set(&S.r, true);
            speed_command(t, "cli");
        } else if (!strcmp(cmd, "resume")) {
            plr_pause_set(&S.r, false);
            speed_command(t, "cli");
        } else {
            s32 n = arg && *arg ? atoi(arg) : 1;
            if (n < 1 || n > PL_STEP_MAX) ok = false;
            else {
                plr_step(&S.r, n);
                speed_command(t, "cli");
            }
        }
        if (!ok) {
            snprintf(reply, sizeof reply, "error: speed 1|0.5|0.25|0.125 | pause | resume | step [1-%d]", PL_STEP_MAX);
        } else {
            send_clients(t);
            snprintf(reply, sizeof reply, "ok speed=%s paused=%d steps=%u", pl_speed_name(S.r.speed), (int)S.r.paused, S.r.steps);
        }
    } else if (!strcmp(cmd, "bot")) {
        // bot LANE|all on|off|toggle: player LANE (1-4) on both sides; our app and the emulator's probe act on their
        // CPU lanes only
        char *op = arg ? strchr(arg, ' ') : NULL;
        if (op) *op++ = 0;
        s32 o = pl_bot_op_parse(op);
        u8 lanes = 0;
        if (arg && !strcmp(arg, "all")) lanes = PL_BOT_ALL;
        else if (arg && arg[0] >= '1' && arg[0] <= '0' + PL_PORTS && !arg[1]) lanes = (u8)(1u << (arg[0] - '1'));
        if (!lanes || o < 0) {
            snprintf(reply, sizeof reply, "error: bot 1-%d|all on|off|toggle", (int)PL_PORTS);
        } else {
            char b[64], e[64];
            bots_text(b, sizeof b);
            cpus_text(S.emu_bots, e, sizeof e);
            plr_bot(&S.r, lanes, o);
            bot_command(t, "cli");
            send_clients(t);
            snprintf(reply, sizeof reply, "ok bot %s %s (sent; our app's CPUs were %s, the emulator's %s)", arg, kPlBotOpNames[o],
                     b, e);
        }
    } else if (!strcmp(cmd, "sound")) {
        // sound engine|emu|both on|off|toggle, sound cycle, sound (the state): the sides' mutes (the D-pad right combo cycles)
        char *op = arg ? strchr(arg, ' ') : NULL;
        if (op) *op++ = 0;
        s32 side = !arg ? -2 : !strcmp(arg, "engine") ? PL_SIDE_ENGINE : !strcmp(arg, "emu") || !strcmp(arg, "emulator") ? PL_SIDE_EMU
                 : !strcmp(arg, "both") ? PL_SIDES : !strcmp(arg, "cycle") ? -3 : -1;
        s32 o = op ? pl_bot_op_parse(op) : PL_BOT_NONE;   // (on / off / toggle: the CPU commands' words; on = heard)
        bool ok = true;
        if (side == -3 && !op) plr_sound_cycle(&S.r);
        else if (side >= 0 && (o == PL_BOT_ON || o == PL_BOT_OFF || o == PL_BOT_TOGGLE)) {
            for (s32 k = 0; k < PL_SIDES; k++) {
                if (side != PL_SIDES && side != k) continue;
                if (o == PL_BOT_TOGGLE) plr_sound_toggle(&S.r, k);
                else plr_sound_set(&S.r, k, o == PL_BOT_OFF);
            }
        } else ok = side == -2 && !op;
        if (!ok) {
            snprintf(reply, sizeof reply, "error: sound engine|emu|both on|off|toggle | sound cycle | sound");
        } else {
            sound_check(t, "cli");
            send_clients(t);
            snprintf(reply, sizeof reply, "ok sound=%s engine=%s emu=%s emu_hook=%s", plr_sound_name(&S.r),
                     plr_sound_off(&S.r, PL_SIDE_ENGINE) ? "off" : "on", plr_sound_off(&S.r, PL_SIDE_EMU) ? "off" : "on", S.emu_sound);
        }
    } else if (!strcmp(cmd, "status")) {
        s32 ne = 0, nm = 0, np = 0, nd = 0;
        for (s32 i = 0; i < MAX_CLIENTS; i++)
            if (S.cl[i].last) *(S.cl[i].role == PL_ROLE_EMU ? &nm : S.cl[i].role == PL_ROLE_EMU_CPU ? &np : &ne) += 1;
        for (s32 i = 0; i < MAX_DSU_CLIENTS; i++) nd += S.dsu[i].last != 0;
        bool why = !S.adapter_open && S.adapter_why;
        char b[64], e[64];
        snprintf(reply, sizeof reply, "ok mode=%s markers=%u places=%u rotate=%d speed=%s paused=%d steps=%u source=%s adapter=%s%s%s ports=%d%d%d%d reports=%llu engine_clients=%d "
                 "n64_clients=%d probe_clients=%d dsu_clients=%d cpus=%s emu_cpus=%s lock=%s sound_engine=%s sound_emu=%s", mode_name(), S.r.markers, S.r.places, (int)S.r.rotate_net,
                 pl_speed_name(S.r.speed), (int)S.r.paused, S.r.steps, S.source,
                 S.adapter_open ? "open" : "closed", why ? " why=" : "", why ? S.adapter_why : "",
                 S.in[0].connected, S.in[1].connected, S.in[2].connected, S.in[3].connected, (unsigned long long)S.reports, (int)ne,
                 (int)nm, (int)np, (int)nd, bots_text(b, sizeof b), cpus_text(S.emu_bots, e, sizeof e), L.on ? "on" : "off",
                 plr_sound_off(&S.r, PL_SIDE_ENGINE) ? "off" : "on", plr_sound_off(&S.r, PL_SIDE_EMU) ? "off" : "on");
    } else if (!strcmp(cmd, "lock")) {
        char b[900];
        lock_stats(b, sizeof b);
        snprintf(reply, sizeof reply, "ok %s", b);
    } else if (!strcmp(cmd, "quit")) {
        S.quit = 1;
        snprintf(reply, sizeof reply, "ok quitting");
    } else {
        snprintf(reply, sizeof reply, "error: unknown command '%s' (switch, mark, place, rotate, speed, pause, resume, step, bot, sound, status, lock, quit)", cmd);
    }
    sendto(S.ctl_fd, reply, strlen(reply), 0, (const struct sockaddr *)from, sizeof *from);
}

static void on_signal(int sig) { (void)sig; S.quit = 1; }

static int serve(int argc, char **argv)
{
    const char *fake = NULL, *log_path = NULL, *sound_start = NULL;
    s32 mode = PL_TO_ENGINE;
    S.emu_sound = "none";
    u16 dsu_port = PL_DSU_PORT, cli_port = PL_CLIENT_PORT, ctl_port = PL_CONTROL_PORT;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--fake") && v) fake = v, i++;
        else if (!strcmp(a, "--mode") && v) { mode = pl_mode_parse(v); if (mode < 0) die("--mode engine|emu|mirror"); i++; }
        else if (!strcmp(a, "--log") && v) log_path = v, i++;
        else if (!strcmp(a, "--dsu-port") && v) dsu_port = (u16)atoi(v), i++;
        else if (!strcmp(a, "--client-port") && v) cli_port = (u16)atoi(v), i++;
        else if (!strcmp(a, "--control-port") && v) ctl_port = (u16)atoi(v), i++;
        else if (!strcmp(a, "--quiet")) s_quiet = true;
        else if (!strcmp(a, "--sound-start") && v) {   // muted at the start: engine|emu|both|none (explicit from the start)
            if (strcmp(v, "engine") && strcmp(v, "emu") && strcmp(v, "both") && strcmp(v, "none")) die("--sound-start engine|emu|both|none");
            sound_start = v, i++;
        } else if (!strcmp(a, "--emu-sound") && v) {   // the emulator's live mute hook: file:PATH | probe | none[:WHY]
            if (!strncmp(v, "file:", 5) && v[5]) S.emu_sound = "file", S.emu_sound_path = v + 5;
            else if (!strcmp(v, "probe")) S.emu_sound = "probe";
            else if (!strncmp(v, "none", 4) && (!v[4] || v[4] == ':')) S.emu_sound = "none", S.emu_sound_why = v[4] ? v + 5 : NULL;
            else die("--emu-sound file:PATH|probe|none[:WHY]");
            i++;
        }
        else if (!strcmp(a, "--expect-dsu") && v) {   // pads the emulator reads over DSU, e.g. "1" or "1,2": warn when one isn't read
            S.expect_dsu = 0;
            for (char *tmp = strdup(v), *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
                int n = atoi(tok);
                if (n < 1 || n > PL_PORTS) die("--expect-dsu PAD[,PAD...] (1-%d)", PL_PORTS);
                S.expect_dsu |= (u8)(1u << (n - 1));
            }
            i++;
        }
        else if (!strcmp(a, "--no-lock")) L.on = false;
        else if (!strcmp(a, "--lock-lead") && v) L.lead = atoi(v), i++;
        else if (!strcmp(a, "--lock-expect") && v) {
            L.expect = 0;
            for (char *tmp = strdup(v), *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
                if (!strcmp(tok, "engine")) L.expect |= 1u;
                else if (!strcmp(tok, "emu")) L.expect |= 2u;
                else if (strcmp(tok, "none")) die("--lock-expect engine,emu|engine|emu|none");
            }
            i++;
        }
        else die("unknown option %s (padrouter --help)", a);
    }
    plr_init(&S.r, mode);
    if (sound_start) {
        plr_sound_set(&S.r, PL_SIDE_ENGINE, !strcmp(sound_start, "engine") || !strcmp(sound_start, "both"));
        plr_sound_set(&S.r, PL_SIDE_EMU, !strcmp(sound_start, "emu") || !strcmp(sound_start, "both"));
    }
    S.prev_sound = sound_bits();
    if (S.emu_sound_path) remove(S.emu_sound_path);   // a request left by an earlier session is no one's
    if (L.lead < 0 || L.lead > 60) die("--lock-lead 0-60");
    L.ring = calloc(LOCK_RING, sizeof *L.ring);
    S.t0 = now_ns();
    S.server_id = (u32)(S.t0 ^ ((u64)getpid() << 16));
    if ((S.dsu_fd = udp_bind(dsu_port)) < 0) die("UDP 127.0.0.1:%d is taken (another padrouter, or DS4Windows/BetterJoy's DSU server?)", dsu_port);
    if ((S.cli_fd = udp_bind(cli_port)) < 0) die("UDP 127.0.0.1:%d is taken (another padrouter?)", cli_port);
    if ((S.ctl_fd = udp_bind(ctl_port)) < 0) die("UDP 127.0.0.1:%d is taken (another padrouter?)", ctl_port);
    if (log_path && !(S.log = fopen(log_path, "a"))) die("cannot write %s", log_path);
    if (fake) fake_load(fake);
    S.source = fake ? "fake" : "adapter";
    log_line("{\"t\":0,\"ev\":\"start\",\"mode\":\"%s\",\"source\":\"%s\",\"wall\":%lld,\"pid\":%d,\"sound\":\"%s\",\"sound_auto\":%s,\"emu_sound\":\"%s\"}",
             mode_name(), S.source, (long long)time(NULL), (int)getpid(), plr_sound_name(&S.r), S.r.sound_set ? "false" : "true", S.emu_sound);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    note("sound: %s%s; the emulator's live mute: %s%s%s", plr_sound_name(&S.r), S.r.sound_set ? "" : " (automatic: our app quiet while the emulator is live alone)",
         S.emu_sound, S.emu_sound_path || S.emu_sound_why ? " " : "", S.emu_sound_path ? S.emu_sound_path : S.emu_sound_why ? S.emu_sound_why : "");
    note("routing to %s; DSU server 127.0.0.1:%d, clients 127.0.0.1:%d, control 127.0.0.1:%d%s%s", mode_name(), dsu_port, cli_port,
         ctl_port, log_path ? ", log " : "", log_path ? log_path : "");
    pthread_t th;
    pthread_create(&th, NULL, fake ? fake_thread : adapter_thread, NULL);
    struct pollfd fds[3] = { { S.dsu_fd, POLLIN, 0 }, { S.cli_fd, POLLIN, 0 }, { S.ctl_fd, POLLIN, 0 } };
    while (!S.quit) {
        int ready = poll(fds, 3, lock_pending() ? 5 : 100);
        if (lock_pending()) {   // (held requests: keep-alives, time-outs)
            pthread_mutex_lock(&S.lock);
            lock_pump(now_ns());
            pthread_mutex_unlock(&S.lock);
        }
        {   // an idle stream (no pad report for a while) goes out anyway, so a probe never takes a quiet router for a gone one
            pthread_mutex_lock(&S.lock);
            u64 tn = now_ns();
            if (tn - S.last_send > 250000000ull) send_clients(tn);
            pthread_mutex_unlock(&S.lock);
        }
        if (ready <= 0) continue;
        for (int k = 0; k < 3; k++) {
            if (!(fds[k].revents & POLLIN)) continue;
            u8 buf[512];
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            ssize_t n = recvfrom(fds[k].fd, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
            if (n <= 0) continue;
            u64 t = now_ns();
            pthread_mutex_lock(&S.lock);
            PlTickReq tq;
            if (k == 0) dsu_request(buf, (s32)n, &from, t);
            else if (k == 1 && pl_tickreq_read(buf, (s32)n, &tq)) lock_request(&tq, &from, t);
            else if (k == 1) client_hello(buf, (s32)n, &from, t);
            else control((char *)buf, (s32)n, &from, t);
            pthread_mutex_unlock(&S.lock);
        }
    }
    note("quitting (%llu reports routed, %u markers, %u places)", (unsigned long long)S.reports, S.r.markers, S.r.places);
    if (L.rows) {
        char b[900];
        lock_stats(b, sizeof b);
        note("%s", b);
        log_line("{\"t\":%.6f,\"ev\":\"lockstats\",\"text\":\"%s\"}", secs(now_ns()), b);
    }
    log_line("{\"t\":%.6f,\"ev\":\"quit\",\"reports\":%llu,\"markers\":%u,\"places\":%u}", secs(now_ns()), (unsigned long long)S.reports, S.r.markers, S.r.places);
    pthread_join(th, NULL);
    if (S.log) fclose(S.log);
    return 0;
}

// ---------------------------------------------------------------------------------------------- the CLI side

static int command(const char *text, u16 port)
{
    int fd = udp_client();
    struct sockaddr_in to = loopback(port);
    sendto(fd, text, strlen(text), 0, (struct sockaddr *)&to, sizeof to);
    struct pollfd p = { fd, POLLIN, 0 };
    if (poll(&p, 1, 1000) <= 0) {
        fprintf(stderr, "padrouter: no answer on 127.0.0.1:%d: is a router running?\n", port);
        return 1;
    }
    char buf[600];
    ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
    buf[n > 0 ? n : 0] = 0;
    printf("%s\n", buf);
    close(fd);
    return strncmp(buf, "ok", 2) ? 1 : 0;
}

static int cmp_u64(const void *a, const void *b)
{
    u64 x = *(const u64 *)a, y = *(const u64 *)b;
    return x < y ? -1 : x > y;
}

static void report(const char *what, u64 *v, s32 n)
{
    if (!n) { printf("%-28s no datagrams\n", what); return; }
    qsort(v, (size_t)n, sizeof *v, cmp_u64);
    double sum = 0;
    for (s32 i = 0; i < n; i++) sum += (double)v[i];
    printf("%-28s %6d datagrams  avg %7.1f us  p50 %7.1f  p99 %7.1f  max %7.1f\n", what, (int)n, sum / n * 1e-3,
           (double)v[n / 2] * 1e-3, (double)v[(n * 99) / 100] * 1e-3, (double)v[n - 1] * 1e-3);
}

// measure: subscribe to a running router as an engine client and as a DSU client, and time each datagram from
// the moment the router read its report (the stamp it carries, CLOCK_MONOTONIC) to its arrival here.
static int measure(double seconds, u16 cli_port, u16 dsu_port)
{
    int cfd = udp_client(), dfd = udp_client();
    struct sockaddr_in cto = loopback(cli_port), dto = loopback(dsu_port);
    u8 buf[256];
    PlHello h = { PL_ROLE_ENGINE, PL_CMD_HELLO, (u32)getpid(), 0 };
    s32 cap = (s32)(seconds * 200) + 64, nc = 0, nd = 0;
    u64 *lc = calloc((size_t)cap, sizeof *lc), *ld = calloc((size_t)cap, sizeof *ld);
    u64 end = now_ns() + (u64)(seconds * 1e9), next_hello = 0;
    while (now_ns() < end) {
        u64 t = now_ns();
        if (t >= next_hello) {
            pl_hello_write(buf, &h);
            sendto(cfd, buf, PL_HELLO_SIZE, 0, (struct sockaddr *)&cto, sizeof cto);
            s32 k = dsu_write_request(buf, 77, DSU_MSG_DATA);
            sendto(dfd, buf, (size_t)k, 0, (struct sockaddr *)&dto, sizeof dto);
            next_hello = t + 500000000ull;
        }
        struct pollfd p[2] = { { cfd, POLLIN, 0 }, { dfd, POLLIN, 0 } };
        if (poll(p, 2, 100) <= 0) continue;
        for (int k = 0; k < 2; k++) {
            if (!(p[k].revents & POLLIN)) continue;
            ssize_t n = recv(p[k].fd, buf, sizeof buf, 0);
            u64 at = now_ns();
            if (k == 0) {
                PlState st;
                if (pl_state_read(buf, (s32)n, &st) && nc < cap && at >= st.clock_ns) lc[nc++] = at - st.clock_ns;
            } else {
                DsuPadData d;
                if (dsu_read_pad_data(buf, (s32)n, &d) && nd < cap) {
                    u64 us = ss_r64(buf + 68);
                    if (at / 1000ull >= us) ld[nd++] = (at / 1000ull - us) * 1000ull;
                }
            }
        }
    }
    pl_hello_write(buf, &(PlHello){ PL_ROLE_ENGINE, PL_CMD_BYE, (u32)getpid(), 0 });
    sendto(cfd, buf, PL_HELLO_SIZE, 0, (struct sockaddr *)&cto, sizeof cto);
    printf("router report -> arrival (this machine, localhost UDP, %.0f s):\n", seconds);
    report("SMPR (our app, N64 plugin)", lc, nc);
    report("DSU (Dolphin, Cemu, Eden)", ld, nd);
    printf("(DSU stamps are in microseconds, so its figures carry up to 1 us of rounding)\n");
    return nc && nd ? 0 : 1;
}

// dsu-probe: what a DSU client sees (pad 0..3): the stick bytes, the buttons, as Dolphin's GameCube pad would read them
static int dsu_probe(double seconds, u16 dsu_port)
{
    int fd = udp_client();
    struct sockaddr_in to = loopback(dsu_port);
    u8 buf[256];
    s32 k = dsu_write_request(buf, 78, DSU_MSG_VERSION);
    sendto(fd, buf, (size_t)k, 0, (struct sockaddr *)&to, sizeof to);
    k = dsu_write_request(buf, 78, DSU_MSG_PORTS);
    sendto(fd, buf, (size_t)k, 0, (struct sockaddr *)&to, sizeof to);
    u64 end = now_ns() + (u64)(seconds * 1e9), next = 0;
    DsuPadData last[PL_PORTS];
    memset(last, 0xFF, sizeof last);
    s32 got = 0;
    while (now_ns() < end) {
        if (now_ns() >= next) {
            k = dsu_write_request(buf, 78, DSU_MSG_DATA);
            sendto(fd, buf, (size_t)k, 0, (struct sockaddr *)&to, sizeof to);
            next = now_ns() + 1000000000ull;
        }
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 100) <= 0) continue;
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n == DSU_VERSION_SIZE && !memcmp(buf, "DSUS", 4) && ss_r32(buf + 16) == DSU_MSG_VERSION) {
            printf("version %u\n", ss_r16(buf + 20));
            continue;
        }
        if (n == DSU_PORT_INFO_SIZE && ss_r32(buf + 16) == DSU_MSG_PORTS) {
            printf("port %u: %s\n", buf[20], buf[21] == 2 ? "connected" : "empty");
            continue;
        }
        DsuPadData d;
        if (!dsu_read_pad_data(buf, (s32)n, &d) || d.pad_id >= PL_PORTS) continue;
        got++;
        DsuPadData *l = &last[d.pad_id];
        if (l->buttons1 == d.buttons1 && l->buttons2 == d.buttons2 && l->lx == d.lx && l->ly == d.ly && l->rx == d.rx && l->ry == d.ry &&
            !memcmp(l->analog, d.analog, 12))
            continue;
        *l = d;
        printf("pad %u: buttons %02x %02x  L %3u,%3u (Dolphin %+4d,%+4d)  R %3u,%3u  L2 %3u R2 %3u\n", d.pad_id, d.buttons1, d.buttons2,
               d.lx, d.ly, dsu_dolphin_stick(d.lx), dsu_dolphin_stick(d.ly), d.rx, d.ry, d.analog[11], d.analog[10]);
        fflush(stdout);
    }
    printf("%d pad datagrams\n", (int)got);
    return got ? 0 : 1;
}

static void usage(void)
{
    fputs("usage: padrouter [--fake SCRIPT|idle|demo] [--mode engine|emu|mirror] [--log FILE] [--quiet]\n"
          "                 [--dsu-port N] [--client-port N] [--control-port N]\n"
          "                 [--lock-expect engine,emu|engine|emu|none] [--lock-lead TICKS] [--no-lock]   (the tick lock)\n"
          "                 [--sound-start engine|emu|both|none] [--emu-sound file:PATH|probe|none[:WHY]]   (the sound)\n"
          "                 [--expect-dsu PAD[,PAD...]]   (warn when a pad pressed for the emulator isn't read over DSU by slot: Cemu)\n"
          "       padrouter switch engine|emu|mirror|toggle | mark [NOTE...] | bot 1-4|all on|off|toggle | status | lock | quit\n"
          "       padrouter sound engine|emu|both on|off|toggle | sound cycle | sound\n"
          "       padrouter measure [SECONDS] | dsu-probe [SECONDS]\n"
          "Pad combos (any port): hold L + R (clicked) + Z, then for 0.5 s a D-pad direction:\n"
          "  up = switch engine <-> emulator, down = mirror on/off, left = a marker,\n"
          "  right = the sound: both heard -> the emulator alone -> our app alone -> both;\n"
          "or a face button, our app's CPUs (fighting <-> standing): B = P2, X = P3, Y = P4, A = all,\n"
          "or Start: place every fighter of both sides at its mark,\n"
          "or the C-stick's upper diagonals (a --rotate session): up-right = the next three opponents, up-left = the previous three\n"
          "  (padrouter rotate [next|prev]),\n"
          "or the C-stick (the speed of both sides): left = slower, right = faster (paused: right = one game tick, held 0.15 s,\n"
          "  repeating), down = 1x and running, up = pause / resume.\n"
          "       padrouter speed 1|0.5|0.25|0.125 | pause | resume | step [N]\n"
          "docs/PLAYTEST.md has the rest.\n", stderr);
}

int main(int argc, char **argv)
{
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        usage();
        return 0;
    }
    u16 ctl = PL_CONTROL_PORT;
    const char *env = getenv("PADROUTER_CONTROL_PORT");
    if (env) ctl = (u16)atoi(env);
    if (argc > 1 && argv[1][0] != '-') {
        const char *c = argv[1];
        char text[400] = { 0 };
        if (!strcmp(c, "switch") && argc == 3) snprintf(text, sizeof text, "switch %s", argv[2]);
        else if (!strcmp(c, "bot") && argc == 4) snprintf(text, sizeof text, "bot %s %s", argv[2], argv[3]);
        else if (!strcmp(c, "speed") && argc == 3) snprintf(text, sizeof text, "speed %s", argv[2]);
        else if (!strcmp(c, "sound") && argc <= 4) snprintf(text, sizeof text, "sound%s%s%s%s", argc > 2 ? " " : "", argc > 2 ? argv[2] : "",
                                                           argc > 3 ? " " : "", argc > 3 ? argv[3] : "");
        else if (!strcmp(c, "step") && argc <= 3) snprintf(text, sizeof text, "step %s", argc == 3 ? argv[2] : "1");
        else if (!strcmp(c, "pause") || !strcmp(c, "resume")) snprintf(text, sizeof text, "%s", c);
        else if (!strcmp(c, "mark")) {
            snprintf(text, sizeof text, "mark");
            for (int i = 2; i < argc; i++) {
                strncat(text, " ", sizeof text - strlen(text) - 1);
                strncat(text, argv[i], sizeof text - strlen(text) - 1);
            }
        } else if (!strcmp(c, "rotate") && argc <= 3) snprintf(text, sizeof text, "rotate%s%s", argc == 3 ? " " : "", argc == 3 ? argv[2] : "");
        else if (!strcmp(c, "status") || !strcmp(c, "place") || !strcmp(c, "lock") || !strcmp(c, "quit")) snprintf(text, sizeof text, "%s", c);
        else if (!strcmp(c, "measure")) return measure(argc > 2 ? atof(argv[2]) : 5.0, PL_CLIENT_PORT, PL_DSU_PORT);
        else if (!strcmp(c, "dsu-probe")) return dsu_probe(argc > 2 ? atof(argv[2]) : 5.0, PL_DSU_PORT);
        else {
            usage();
            return 2;
        }
        return command(text, ctl);
    }
    return serve(argc, argv);
}
