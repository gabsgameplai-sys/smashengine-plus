// gcadapter.c — the Wii U GameCube adapter read directly (see gcadapter.h).
#include "gcadapter.h"

#include <stdint.h>
#include <string.h>

#include "inputlog.h"

#define GC_VID 0x057e
#define GC_PID 0x0337
// A scan (SDL_hid_enumerate) runs on the main thread and can block for 100+ ms on Windows (SetupAPI), so it runs only when the
// adapter reader starts, when SDL's device-change count moves (a hotplug notice; where SDL has no notices it moves every few
// seconds by itself), and after a read error, each followed by FOLLOWUP_SCANS more RESCAN_NS apart (a device can be announced
// before it opens). It used to run every 2 s while no adapter was open: a 120 ms hitch every 2 s for a player without one.
#define RESCAN_NS 2000000000ull
#define FOLLOWUP_SCANS 2
#define NO_SCAN UINT64_MAX
#define NO_REPORT_GIVEUP_NS 1500000000ull

static struct {
    bool enabled, failed;
    SDL_hid_device *dev;
    u64 opened_ns, next_scan_ns;   // (NO_SCAN: none due until a device change)
    u8 followups;                  // scans still to come RESCAN_NS apart
    Uint32 change_count;
    bool got_report;
    s32 open_fails;
    GcRaw raw[GC_PORTS];
    GcRaw pressed[GC_PORTS];   // b1 / b2: the buttons pressed in a report since the last gcadapter_status_take
    GcPort port[GC_PORTS];
    u32 drained;
    GcSampleFn sample_fn;
    u8 bytes[GC_PORTS][9];     // each port's nine bytes in the newest report (the device page; the input log)
    bool log;                  // gcadapter_set_log
    u8 logged[GC_PORTS][9];    // the bytes the log's last line for the port showed
    bool logged_any[GC_PORTS];
    u64 reports;               // reports parsed since the adapter opened
    u32 logged_scan;           // what the log last said about SDL's hid list (log_adapters; 0 nothing yet)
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
    memset(s.bytes, 0, sizeof s.bytes);
    memset(s.logged_any, 0, sizeof s.logged_any);
    s.got_report = false;
    s.reports = 0;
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
        s.next_scan_ns = 0;
        s.followups = FOLLOWUP_SCANS;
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

// The input log's view of the USB side (a scan's, when it differs from the last one logged): the adapters SDL's hid list shows.
// The official adapter (and copies in Wii U mode) is 057e:0337; copies switched to PC mode show up as other devices, which this
// reader doesn't read (SDL's GameCube driver does, and it is off while this reader is on: FRONTEND §3.9 "Known limits").
static void log_adapters(const SDL_hid_device_info *list)
{
    static const struct { u16 vid, pid; const char *what; } kOther[] = {
        { 0x0079, 0x1843, "a GameCube adapter in PC mode (DragonRise/EVORETRO 0079:1843)" },
        { 0x0079, 0x1844, "a GameCube adapter in PC mode (DragonRise/EVORETRO 0079:1844)" },
        { 0x0079, 0x1846, "a GameCube adapter in PC mode (DragonRise/EVORETRO 0079:1846)" },
    };
    s32 n = 0;
    for (const SDL_hid_device_info *d = list; d; d = d->next) n++;
    u32 other = 0;
    for (size_t k = 0; k < sizeof kOther / sizeof kOther[0]; k++) {
        SDL_hid_device_info *o = SDL_hid_enumerate(kOther[k].vid, kOther[k].pid);
        if (o) other |= 1u << k;
        SDL_hid_free_enumeration(o);
    }
    const u32 sig = (u32)n << 8 | other | 0x80000000u;
    if (sig == s.logged_scan) return;   // (what the last scan's lines said)
    s.logged_scan = sig;
    SDL_Log("inputlog: SDL's hid list has %d device%s 057e:0337 (the Wii U GameCube adapter)%s", (int)n, n == 1 ? "" : "s",
            n ? "" : ": none (no adapter, its switch on PC, no USB access to it, or another program holds it)");
    for (size_t k = 0; k < sizeof kOther / sizeof kOther[0]; k++)
        if (other >> k & 1u)
            SDL_Log("inputlog: SDL's hid list has %s: the direct reader doesn't read it; SDL's generic gamepad support may (its GameCube "
                    "driver is off)", kOther[k].what);
}

static void try_open(u64 now)
{
    const Uint32 cc = SDL_hid_device_change_count();
    if (cc != s.change_count) {
        s.change_count = cc;
        s.next_scan_ns = now;
        s.followups = FOLLOWUP_SCANS;
    }
    if (s.next_scan_ns == NO_SCAN || now < s.next_scan_ns) return;
    if (s.followups) s.followups--, s.next_scan_ns = now + RESCAN_NS;
    else s.next_scan_ns = NO_SCAN;
    SDL_hid_device_info *list = SDL_hid_enumerate(GC_VID, GC_PID), *d;
    bool found = list != NULL;
    if (s.log) log_adapters(list);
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

// The input log's line for each port whose bytes changed enough since its last one (inputlog.h), and for a port that emptied.
static void log_report(u64 now)
{
    for (s32 i = 0; i < GC_PORTS; i++) {
        const bool here = s.port[i].connected;
        if (!here && (!s.logged_any[i] || !s.logged[i][0])) continue;   // (an empty port: once, as it empties)
        if (s.logged_any[i] && !inputlog_adapter_due(s.logged[i], s.bytes[i])) continue;
        GcStatus st;
        memset(&st, 0, sizeof st);
        if (here) st = gcpad_status(&s.raw[i], &s.port[i].origin);
        char line[200];
        inputlog_adapter_port(s.bytes[i], &st, line, sizeof line);
        SDL_Log("inputlog: %.3f s report %llu adapter port %d: %s", (double)now / 1e9, (unsigned long long)s.reports, (int)i + 1, line);
        memcpy(s.logged[i], s.bytes[i], 9);
        s.logged_any[i] = true;
    }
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
            s.next_scan_ns = now, s.followups = FOLLOWUP_SCANS;   // (unplugged, or a glitch: look again, then on the next notice)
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
        for (s32 i = 0; i < GC_PORTS; i++) memcpy(s.bytes[i], pkt + 1 + 9 * i, 9);
        s.reports++;
        if (s.log) log_report(now);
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

bool gcadapter_port_bytes(s32 port, u8 out[9])
{
    SDL_LockMutex(s_mu);
    const bool ok = port >= 0 && port < GC_PORTS && s.dev && s.port[port].connected;
    if (ok) memcpy(out, s.bytes[port], 9);
    SDL_UnlockMutex(s_mu);
    return ok;
}

void gcadapter_set_log(bool on)
{
    if (!s_mu) s_mu = SDL_CreateMutex();
    SDL_LockMutex(s_mu);
    s.log = on;
    memset(s.logged_any, 0, sizeof s.logged_any);
    s.logged_scan = 0;
    s.next_scan_ns = 0;   // (the next poll looks again, and logs what it finds)
    SDL_UnlockMutex(s_mu);
    if (on)
        SDL_Log("inputlog: on. The GameCube adapter is %s", s.enabled && !s.failed ? "read directly (SDL's GameCube driver off)"
                                                            : s.failed ? "read by SDL's GameCube driver (the direct reader gave up)"
                                                                       : "not read directly (the GAMECUBE ADAPTER setting, the pad router or --no-pads)");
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
