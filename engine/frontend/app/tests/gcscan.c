// gcscan.c — when the GameCube adapter reader scans for an adapter (engine/frontend/app/gcadapter.c try_open).
// A scan (SDL_hid_enumerate) can block the main thread for 100+ ms on Windows, so it must run only when the reader starts,
// when SDL's device-change count moves, and after a read error, each with its follow-ups, never on a timer while no adapter
// is plugged in (0.5.0 hitched 120 ms every 2 s for a player without one). SDL's hid calls are stubbed: no device is touched.
#include <stdio.h>

#define SDL_hid_enumerate stub_hid_enumerate
#define SDL_hid_free_enumeration stub_hid_free_enumeration
#define SDL_hid_device_change_count stub_hid_device_change_count
#define SDL_hid_open_path stub_hid_open_path
#define SDL_hid_close stub_hid_close
#define SDL_hid_write stub_hid_write
#define SDL_hid_read_timeout stub_hid_read_timeout
#include "../gcadapter.c"

static int g_scans, g_adapter_there, g_read_fail;
static Uint32 g_changes;
static SDL_hid_device_info g_info;
static char g_path[] = "stub";
static int g_dev_token;

SDL_hid_device_info *SDL_hid_enumerate(unsigned short vid, unsigned short pid)
{
    (void)pid;
    if (vid == GC_VID) g_scans++;
    if (vid != GC_VID || !g_adapter_there) return NULL;
    memset(&g_info, 0, sizeof g_info);
    g_info.path = g_path;
    return &g_info;
}
void SDL_hid_free_enumeration(SDL_hid_device_info *d) { (void)d; }
Uint32 SDL_hid_device_change_count(void) { return g_changes; }
SDL_hid_device *SDL_hid_open_path(const char *path) { (void)path; return (SDL_hid_device *)&g_dev_token; }
int SDL_hid_close(SDL_hid_device *d) { (void)d; return 0; }
int SDL_hid_write(SDL_hid_device *d, const unsigned char *data, size_t n) { (void)d, (void)data; return (int)n; }
int SDL_hid_read_timeout(SDL_hid_device *d, unsigned char *data, size_t n, int ms)
{
    (void)d, (void)ms;
    static int flip;
    if (g_read_fail) return -1;
    if ((flip ^= 1) == 0) return 0;   // (one report per drain: the reader reads until the queue is empty)
    memset(data, 0, n);
    data[0] = 0x21;   // an empty report: keeps the reader from giving up for "no reports"
    return 37;
}

static int g_fail;
static void expect(const char *what, int got, int want)
{
    printf("%-58s %d (want %d)%s\n", what, got, want, got == want ? "" : "  FAIL");
    if (got != want) g_fail = 1;
}

static u64 g_now;
static void run_s(double sec)   // poll at 60 Hz
{
    for (u64 end = g_now + (u64)(sec * 1e9); g_now < end; g_now += 16666667ull) gcadapter_poll(g_now);
}

int main(void)
{
    gcadapter_enable(true);
    run_s(60.0);
    expect("no adapter, no device changes, 60 s: scans", g_scans, 1 + FOLLOWUP_SCANS);
    g_scans = 0;
    g_changes++;
    run_s(10.0);
    expect("one device change (not the adapter): scans", g_scans, 1 + FOLLOWUP_SCANS);
    g_scans = 0;
    g_adapter_there = 1;
    g_changes++;
    run_s(1.0);
    expect("the adapter plugged in: scans before it opened", g_scans, 1);
    expect("the adapter is open", gcadapter_open(), 1);
    g_scans = 0;
    run_s(30.0);
    expect("adapter open, 30 s: scans", g_scans, 0);
    g_read_fail = 1, g_adapter_there = 0;
    run_s(0.1);
    g_read_fail = 0;
    expect("a read error: the adapter closed", gcadapter_open(), 0);
    g_scans = 0;
    run_s(30.0);
    expect("after the read error, 30 s: scans", g_scans, FOLLOWUP_SCANS);
    gcadapter_enable(false);
    if (g_fail) return 1;
    printf("PASS\n");
    return 0;
}
