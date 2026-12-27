// gcadapter.c — the Wii U GameCube adapter read directly (see gcadapter.h).
#include "gcadapter.h"

#include <string.h>

#define GC_VID 0x057e
#define GC_PID 0x0337
#define RESCAN_NS 2000000000ull        // look for an adapter this often, besides hotplug notices
#define NO_REPORT_GIVEUP_NS 1500000000ull

static struct {
    bool enabled, failed;
    SDL_hid_device *dev;
    u64 opened_ns, last_scan_ns;
    Uint32 change_count;
    bool got_report;
    s32 open_fails;
    GcRaw raw[GC_PORTS];
    GcRaw pressed[GC_PORTS];   // b1 / b2: the buttons pressed in a report since the last gcadapter_status_take
    GcPort port[GC_PORTS];
    u32 drained;
    GcSampleFn sample_fn;
} s;
static SDL_Mutex *s_mu;   // (created on the first enable, on the main thread, before any sampler thread)

void gcadapter_set_sample_hook(GcSampleFn fn)
{
    SDL_LockMutex(s_mu);
    s.sample_fn = fn;
    SDL_UnlockMutex(s_mu);
}

static void close_dev(void)
{
    if (s.dev) SDL_hid_close(s.dev);
    s.dev = NULL;
    memset(s.port, 0, sizeof s.port);
    memset(s.raw, 0, sizeof s.raw);
    s.got_report = false;
}

void gcadapter_enable(bool on)
{
    if (!s_mu) s_mu = SDL_CreateMutex();
    SDL_LockMutex(s_mu);
    if (on == s.enabled && !s.failed && (on || !s.dev)) {
        SDL_UnlockMutex(s_mu);
        return;
    }
    s.enabled = on;
    s.failed = false;
    s.open_fails = 0;
    if (on) {
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE, "0");   // SDL's driver lets go of it
        s.last_scan_ns = 0;
    } else {
        close_dev();
        SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE);    // SDL's driver takes it again
    }
    SDL_UnlockMutex(s_mu);
}

bool gcadapter_enabled(void) { return s.enabled && !s.failed; }
bool gcadapter_open(void) { return s.dev != NULL; }

// The adapter can't be opened (another program holds it, or no libusb access): SDL's driver gets it.
static void give_up(const char *why)
{
    SDL_Log("gcadapter: %s; handing the adapter back to SDL's driver (calibrated axes, clicks from misc3/misc4)", why);
    close_dev();
    s.failed = true;
    SDL_ResetHint(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE);
}

static void try_open(u64 now)
{
    Uint32 cc = SDL_hid_device_change_count();
    if (cc == s.change_count && s.last_scan_ns && now - s.last_scan_ns < RESCAN_NS) return;
    s.change_count = cc;
    s.last_scan_ns = now;
    SDL_hid_device_info *list = SDL_hid_enumerate(GC_VID, GC_PID), *d;
    bool found = list != NULL;
    for (d = list; d && !s.dev; d = d->next) {
        s.dev = SDL_hid_open_path(d->path);
        if (!s.dev) {
            SDL_Log("gcadapter: %s: open failed: %s", d->path, SDL_GetError());
            continue;
        }
        // ref: dolphin GCAdapter.cpp AddGCAdapter: the 0x13 command starts the reports
        u8 init = 0x13;
        if (SDL_hid_write(s.dev, &init, 1) != 1) {
            SDL_Log("gcadapter: %s: init write failed: %s", d->path, SDL_GetError());
            SDL_hid_close(s.dev);
            s.dev = NULL;
            continue;
        }
        s.opened_ns = now;
        s.got_report = false;
        SDL_Log("gcadapter: opened the GameCube adapter (raw reports, console origin)");
    }
    SDL_hid_free_enumeration(list);
    if (found && !s.dev && ++s.open_fails >= 2) give_up("the adapter is there but won't open");
}

// Reads what the adapter queued; false when it closed.
static bool drain(u64 now)
{
    u8 pkt[64];
    for (;;) {
        int n = SDL_hid_read_timeout(s.dev, pkt, sizeof pkt, 0);
        if (n == 0) break;
        if (n < 0) {
            SDL_Log("gcadapter: read failed (%s); closed", SDL_GetError());
            close_dev();
            return false;
        }
        GcRaw r[GC_PORTS];
        if (!gcpad_parse_report(pkt, n, r)) continue;
        // Every report in order: a port's first one after it connects is its origin.
        for (s32 i = 0; i < GC_PORTS; i++) {
            bool was = s.port[i].connected;
            if (gcpad_port_update(&s.port[i], &r[i], now) != was)
                SDL_Log("gcadapter: port %d %s", (int)i + 1, was ? "unplugged" : r[i].type == 2 ? "wireless controller" : "controller");
        }
        for (s32 i = 0; i < GC_PORTS; i++) {
            s.pressed[i].b1 |= (u8)(r[i].b1 & ~s.raw[i].b1);
            s.pressed[i].b2 |= (u8)(r[i].b2 & ~s.raw[i].b2);
        }
        memcpy(s.raw, r, sizeof r);
        s.got_report = true;
        s.drained++;
        if (s.sample_fn)
            for (s32 i = 0; i < GC_PORTS; i++)
                if (s.port[i].connected) {
                    const GcStatus st = gcpad_status(&s.raw[i], &s.port[i].origin);
                    s.sample_fn(i, now, &st);
                }
    }
    return true;
}

void gcadapter_poll(u64 now)
{
    SDL_LockMutex(s_mu);
    s.drained = 0;
    if (s.enabled && !s.failed && !s.dev) try_open(now);
    if (s.enabled && !s.failed && s.dev && drain(now) && !s.got_report && now - s.opened_ns > NO_REPORT_GIVEUP_NS) give_up("no reports from the adapter");
    SDL_UnlockMutex(s_mu);
}

void gcadapter_pump(u64 now)
{
    SDL_LockMutex(s_mu);
    if (s.enabled && !s.failed && s.dev) drain(now);
    SDL_UnlockMutex(s_mu);
}

bool gcadapter_status(s32 port, GcStatus *out)
{
    SDL_LockMutex(s_mu);
    const bool ok = port >= 0 && port < GC_PORTS && s.dev && s.port[port].connected;
    if (ok) *out = gcpad_status(&s.raw[port], &s.port[port].origin);
    SDL_UnlockMutex(s_mu);
    return ok;
}

bool gcadapter_status_take(s32 port, GcStatus *out)
{
    SDL_LockMutex(s_mu);
    const bool ok = port >= 0 && port < GC_PORTS && s.dev && s.port[port].connected;
    if (ok) {
        GcRaw r = s.raw[port];
        r.b1 |= s.pressed[port].b1, r.b2 |= s.pressed[port].b2;
        *out = gcpad_status(&r, &s.port[port].origin);
    }
    if (port >= 0 && port < GC_PORTS) s.pressed[port].b1 = s.pressed[port].b2 = 0;
    SDL_UnlockMutex(s_mu);
    return ok;
}

bool gcadapter_raw(s32 port, GcRaw *raw, GcRaw *origin)
{
    SDL_LockMutex(s_mu);
    const bool ok = port >= 0 && port < GC_PORTS && s.dev && s.port[port].connected;
    if (ok && raw) *raw = s.raw[port];
    if (ok && origin) *origin = s.port[port].origin;
    SDL_UnlockMutex(s_mu);
    return ok;
}

bool gcadapter_reorigin(s32 port)
{
    SDL_LockMutex(s_mu);
    const bool ok = port >= 0 && port < GC_PORTS && s.dev && s.port[port].connected;
    if (ok) {
        s.port[port].origin = s.raw[port];
        SDL_Log("gcadapter: port %d re-origined", (int)port + 1);
    }
    SDL_UnlockMutex(s_mu);
    return ok;
}

void gcadapter_shutdown(void)
{
    SDL_LockMutex(s_mu);
    close_dev();
    SDL_UnlockMutex(s_mu);
}
