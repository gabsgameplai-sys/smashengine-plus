// prclient.c — the pad router as an input device (see prclient.h).
#include "prclient.h"

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "netsock.h"
#include "padlock.h"

#define HEARD_NS 1000000000ull   // a router silent this long is gone (its pads read as unplugged)

static struct {
    bool on;
    u16 port;
    NetSock sock;
    PlState st;
    bool have;
    u64 heard_ns, next_hello_ns, now_ns;
    u32 local_markers;
    u32 id;
    u8 bots;                       // the hello's: CPU lanes (high nibble), those fighting (low)
    u8 place_seq;                  // the newest place command counted (or skipped: older than this subscription)
    u32 places_waiting;            // place commands not yet taken (prclient_place_take)
    u8 rotate_seq;                 // the newest rotation counter counted (or skipped: older than this subscription)
    s32 rotate_waiting;            // rotation steps not yet taken (prclient_rotate_take), next minus previous
    u8 step_seq;                   // the newest step counter counted (or skipped: older than this subscription)
    u32 steps_waiting;             // the router's single steps not yet taken (prclient_step_take)
    u8 bot_seq;                    // the newest CPU command applied (or skipped: older than this subscription)
    struct { u8 lanes, op; } cmd[8];   // CPU commands not yet taken (prclient_bot_command)
    s32 ncmd;
    // the tick lock (prclient_lock_*): a client of the router on its own socket; `row` is the tick being read
    PlLock lk;
    bool lk_on, lk_row;
    u32 lk_match;
    bool lk_have_match;
    PlTickRow row;
    FILE *lk_log;
} s;

// the speed state with no router (the keys alone); the router's replaces it while it is heard. Kept across prclient_enable.
static PlRouter s_local;

static PrSampleFn s_sample_fn;   // (prclient_set_sample_hook; kept across prclient_enable)
static bool s_stamped;

void prclient_set_sample_hook(PrSampleFn fn) { s_sample_fn = fn; }
bool prclient_stamped(void) { return s_stamped; }

static void hello(u8 cmd)
{
    if (!s.sock.open) return;
    u8 buf[PL_HELLO_SIZE];
    PlHello h = { PL_ROLE_ENGINE, cmd, s.id, s.bots };
    pl_hello_write(buf, &h);
    netsock_send(&s.sock, buf, sizeof buf);
}

void prclient_enable(bool on, u16 port)
{
    if (!port) port = PL_CLIENT_PORT;
    if (on == s.on && port == s.port) return;
    if (s.on) {
        hello(PL_CMD_BYE);
        netsock_close(&s.sock);
        printf("padrouter: input off\n");
    }
    u32 markers = s.local_markers, places = s.places_waiting;
    s32 rotates = s.rotate_waiting;
    u8 bots = s.bots;
    if (s.lk_on) prclient_lock_enable(false);
    FILE *lk_log = s.lk_log;
    memset(&s, 0, sizeof s);
    s.local_markers = markers;
    s.places_waiting = places;
    s.rotate_waiting = rotates;
    s.bots = bots;
    s.lk_log = lk_log;
    s.on = on;
    s.port = port;
    if (!on) return;
#if !(defined(SM_DEV_TOOLS) && SM_DEV_TOOLS)
    // A release build opens no socket for it (research/release/network_ffmpeg_audit.md): the pad router is a developer tool
    // (--padrouter is refused; LocalSettings.padrouter, a setting another build saved, is ignored). The keys' local markers,
    // places, rotations, speed and sound below work without it, as with no router running.
    printf("padrouter: a developer tool, not in this build (SM_DEV_TOOLS is off): the padrouter setting is ignored\n");
    s.on = false;
    return;
#endif
    s.id = (u32)(uintptr_t)&s ^ 0x5A47u;
    if (!netsock_open_direct(&s.sock, 0, "127.0.0.1", port)) {
        printf("padrouter: no socket for 127.0.0.1:%d\n", (int)port);
        s.on = false;
        return;
    }
    printf("padrouter: input from 127.0.0.1:%d (tools/padrouter)\n", (int)port);
    fflush(stdout);
    hello(PL_CMD_HELLO);
}

bool prclient_enabled(void) { return s.on; }

void prclient_poll(u64 now_ns)
{
    if (!s.on) return;
    s.now_ns = now_ns;
    if (now_ns >= s.next_hello_ns) {
        hello(PL_CMD_HELLO);
        s.next_hello_ns = now_ns + PL_HELLO_EVERY_NS;
    }
    u8 buf[256];
    bool was = prclient_connected();
    s64 unix_to_ticks = 0;   // (the kernel's receive stamps are on the realtime clock: its offset to SDL's, read once a poll)
    bool have_off = false;
    for (;;) {
        u64 rx = 0;
        s32 n = s_sample_fn ? netsock_recv_at(&s.sock, buf, sizeof buf, &rx) : netsock_recv(&s.sock, buf, sizeof buf);
        if (n < 0) break;
        PlState st;
        if (!pl_state_read(buf, n, &st)) continue;
        if (s_sample_fn) {
            u64 at = now_ns;
            s_stamped = rx != 0;
            if (rx) {
                if (!have_off) {
                    SDL_Time real = 0;
                    SDL_GetCurrentTime(&real);
                    unix_to_ticks = (s64)SDL_GetTicksNS() - (s64)real, have_off = true;
                }
                const s64 t = (s64)rx + unix_to_ticks;
                at = t > 0 && (u64)t < now_ns ? (u64)t : now_ns;   // (never later than the poll that read it)
            }
            for (s32 p = 0; p < PL_PORTS; p++)
                if (st.pad[p].connected) s_sample_fn(p, at, &st.pad[p].st);
        }
        // a CPU command: each one once (every datagram carries the newest); the one already there when this side
        // subscribed (or heard the router again) is older than it, and skipped
        bool fresh = !s.have || now_ns - s.heard_ns >= HEARD_NS;
        if (!fresh && st.bot_seq != s.bot_seq && s.ncmd < (s32)(sizeof s.cmd / sizeof s.cmd[0])) {
            u8 lanes = 0, op = PL_BOT_NONE;
            for (s32 l = 0; l < PL_PORTS; l++)
                if (st.bot_op[l] != PL_BOT_NONE) lanes |= (u8)(1u << l), op = st.bot_op[l];
            if (lanes) s.cmd[s.ncmd].lanes = lanes, s.cmd[s.ncmd].op = op, s.ncmd++;
        }
        if (!fresh) s.places_waiting += (u8)(st.place_seq - s.place_seq);   // (a u8 counter: the commands since the last datagram)
        s.place_seq = st.place_seq;
        if (!fresh) s.rotate_waiting += (st.rotate_prev ? -1 : 1) * (s32)(u8)(st.rotate_seq - s.rotate_seq);
        s.rotate_seq = st.rotate_seq;
        if (!fresh) s.steps_waiting += (u8)(st.step_seq - s.step_seq);
        if (!st.paused || s.steps_waiting > PL_STEP_MAX) s.steps_waiting = st.paused ? PL_STEP_MAX : 0;   // (steps are of a pause)
        s.step_seq = st.step_seq;
        s.bot_seq = st.bot_seq;
        s.st = st;
        s.have = true;
        s.heard_ns = now_ns;
    }
    bool is = prclient_connected();
    if (is != was) {
        printf("padrouter: %s\n", is ? "router connected" : "router silent (pads unplugged)");
        fflush(stdout);
    }
}

bool prclient_connected(void) { return s.on && s.have && s.now_ns - s.heard_ns < HEARD_NS; }

bool prclient_status(s32 port, GcStatus *out)
{
    if (port < 0 || port >= PL_PORTS || !prclient_connected()) return false;
    const PlPad *p = s.lk_row ? &s.row.pad[port] : &s.st.pad[port];   // (a locked tick reads the row the router fixed for it)
    if (!p->connected) return false;
    *out = p->st;
    return true;
}

bool prclient_live(void) { return !prclient_connected() || (s.st.flags & PL_F_LIVE) != 0; }
s32 prclient_mode(void) { return prclient_connected() ? s.st.mode : -1; }
u32 prclient_markers(void) { return (s.have ? s.st.markers : 0) + s.local_markers; }

bool prclient_bot_command(u8 *lanes, s32 *op)
{
    if (!s.ncmd) return false;
    *lanes = s.cmd[0].lanes;
    *op = s.cmd[0].op;
    memmove(s.cmd, s.cmd + 1, sizeof s.cmd[0] * (size_t)--s.ncmd);
    return true;
}

u32 prclient_place_take(void)
{
    u32 n = s.places_waiting;
    s.places_waiting = 0;
    return n;
}

void prclient_place(void)
{
    if (prclient_connected()) hello(PL_CMD_PLACE);
    else s.places_waiting++;
}

s32 prclient_rotate_take(void)
{
    s32 n = s.rotate_waiting;
    s.rotate_waiting = 0;
    return n;
}

void prclient_rotate(bool prev)
{
    if (prclient_connected()) hello(prev ? PL_CMD_ROTATE_PREV : PL_CMD_ROTATE_NEXT);
    else s.rotate_waiting += prev ? -1 : 1;
}

void prclient_set_bots(u8 cpu_lanes, u8 on)
{
    u8 b = (u8)((cpu_lanes & 0x0Fu) << 4 | (on & cpu_lanes & 0x0Fu));
    if (b == s.bots) return;
    s.bots = b;
    if (s.on) hello(PL_CMD_HELLO);   // at once: the router logs the change
}

void prclient_mark(void)
{
    if (prclient_connected()) hello(PL_CMD_MARK);
    else s.local_markers++;
}

// --- the tick lock ---

#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
void prclient_lock_enable(bool on)
{
    if (on == s.lk_on) return;
    if (!on) {
        prclient_lock_report();
        pllock_close(&s.lk);
        s.lk_on = s.lk_row = false;
        return;
    }
    if (!s.on || !pllock_open(&s.lk, PL_ROLE_ENGINE, s.port)) {
        printf("padrouter: tick lock: no socket for 127.0.0.1:%d\n", (int)s.port);
        return;
    }
    s.lk_on = true;
    s.lk_have_match = false;
    printf("padrouter: tick lock on: each match tick's pads come from the router, the same ones the emulator's game gets\n");
    fflush(stdout);
}

bool prclient_lock_enabled(void) { return s.lk_on; }

PrLock prclient_lock_tick(u32 match, u32 tick)
{
    s.lk_row = false;
    if (!s.lk_on || !prclient_connected()) return PRLOCK_OFF;
    if (!s.lk_have_match || s.lk_match != match) {
        s.lk_have_match = true;
        s.lk_match = match;
        pllock_new_match(&s.lk);
        printf("padrouter: tick lock: match %u begins (epoch %u)\n", match, s.lk.epoch);
    }
    PlLockStatus st = PLL_WAIT;
    u64 t0 = pllock_now_ns();
    do {
        st = pllock_try(&s.lk, tick, &s.row);
        if (st != PLL_WAIT) break;
        SDL_DelayNS(50000);   // (the router answers in about a hundred microseconds when it does not hold the tick)
    } while (pllock_now_ns() - t0 < 1500000ull);
    static bool was_ok = true;
    if ((st != PLL_LIVE) != was_ok) {
        was_ok = st != PLL_LIVE;
        printf("padrouter: tick lock: tick %u: %s\n", tick, was_ok ? "the router answers again" : "the router is silent: live input until it answers");
        fflush(stdout);
    }
    if (st == PLL_WAIT) {
        static u32 told_match = ~0u;
        if (tick == 0 && told_match != match) {
            told_match = match;
            printf("padrouter: tick lock: the match's first tick waits for the emulator to reach its own\n");
            fflush(stdout);
        }
        return PRLOCK_WAIT;
    }
    if (st != PLL_OK) return PRLOCK_OFF;
    s.lk_row = true;
    if (s.lk_log) pllock_log_row(s.lk_log, &s.lk, tick, st, &s.row);
    return PRLOCK_READY;
}

void prclient_lock_end(void) { s.lk_row = false; }

void prclient_lock_log(FILE *f) { s.lk_log = f; }

void prclient_lock_report(void)
{
    const PlLock *l = &s.lk;
    if (!s.lk_on || !l->n_ok) return;
    printf("padrouter: tick lock: %llu ticks (%llu fixed here, %llu followed, %llu stale, %llu without the router); rtt avg %.0f us max %.0f us; "
           "follower age avg %.2f ms max %.2f ms\n", (unsigned long long)l->n_ok, (unsigned long long)l->n_first, (unsigned long long)l->n_follow,
           (unsigned long long)l->n_stale, (unsigned long long)l->n_live, (double)l->rtt_sum_ns / (double)l->n_ok * 1e-3,
           (double)l->rtt_max_ns * 1e-3, l->n_follow ? (double)l->age_sum_us / (double)l->n_follow * 1e-3 : 0.0, (double)l->age_max_us * 1e-3);
    fflush(stdout);
}

#else
// (a release build: no pad router, so no tick lock and no second socket; --tick-lock is refused)
void prclient_lock_enable(bool on) { (void)on; }
bool prclient_lock_enabled(void) { return false; }
PrLock prclient_lock_tick(u32 match, u32 tick) { (void)match, (void)tick; return PRLOCK_OFF; }
void prclient_lock_end(void) {}
void prclient_lock_log(FILE *f) { (void)f; }
void prclient_lock_report(void) {}
#endif

// --- the speed (padlink.h PlRouter.speed; docs/PLAYTEST.md "Speed, pause and step") ---

void prclient_speed(s32 *step, bool *paused)
{
    if (prclient_connected()) {
        *step = s.st.speed;
        *paused = s.st.paused != 0;
    } else {
        *step = s_local.speed;
        *paused = s_local.paused != 0;
    }
}

u32 prclient_step_take(void)
{
    u32 n;
    if (prclient_connected()) {
        n = s.steps_waiting;
        s.steps_waiting = 0;
    } else {
        n = s_local.steps;
        s_local.steps = 0;
    }
    return n;
}

void prclient_speed_cmd(s32 cmd)
{
    if (prclient_connected()) {   // the router holds the state: both sides hear it
        hello((u8)cmd);
        return;
    }
    switch (cmd) {
    case PL_CMD_SLOWER: if (!s_local.paused) plr_speed_slower(&s_local); break;
    case PL_CMD_FASTER: plr_speed_faster(&s_local); break;
    case PL_CMD_NORMAL: plr_speed_normal(&s_local); break;
    case PL_CMD_PAUSE: plr_pause_toggle(&s_local); break;
    case PL_CMD_STEP: plr_step(&s_local, 1); break;   // (steps counts them up; prclient_step_take clears)
    default: break;
    }
}

// --- the sound (padlink.h PlRouter.sound_off; docs/PLAYTEST.md "Sound") ---
//
// The router's state while it is heard (it holds both sides', so the pad combo, the CLI and these keys agree); else this side's
// own, kept in s_local beside the speed (--muted sets it at the start; the router's --sound-start says the same to the router).

void prclient_sound_start(bool engine_off)
{
    plr_sound_set(&s_local, PL_SIDE_ENGINE, engine_off);
    plr_sound_set(&s_local, PL_SIDE_EMU, false);
}

bool prclient_sound_off(void)
{
    if (prclient_connected()) return (s.st.flags & PL_F_SOUND_OFF) != 0;
    return plr_sound_off(&s_local, PL_SIDE_ENGINE);
}

s32 prclient_emu_sound_off(void)
{
    return prclient_connected() ? (s.st.flags & PL_F_OTHER_SOUND_OFF) != 0 : -1;
}

void prclient_sound_cmd(s32 side)
{
    if (side != PL_SIDE_ENGINE && side != PL_SIDE_EMU) return;
    if (prclient_connected()) {
        hello(side == PL_SIDE_ENGINE ? PL_CMD_SOUND_ENGINE : PL_CMD_SOUND_EMU);
        return;
    }
    if (side == PL_SIDE_ENGINE) plr_sound_toggle(&s_local, PL_SIDE_ENGINE);   // (the emulator's: no router to tell)
}
