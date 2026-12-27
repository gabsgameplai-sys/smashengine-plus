// m64input.c — mupen64plus-input-padrouter: a mupen64plus input plugin that reads tools/padrouter's stream
// (docs/PLAYTEST.md). Built against the core's API headers (~/emulator_codebases/n64/install/include/mupen64plus)
// by tools/emu_match.py (--padrouter) and CMake; probes/n64/m64probe loads it with --input-plugin.
//
// It subscribes to the router as its emulator client (padlink.h "SMPC", role emu) and answers each GetKeys with
// the newest pad the router sent: neutral whenever the router routes to our app instead, and when the router has been
// silent for a second (as our app's pads read as unplugged then). The GameCube pad is mapped
// to the N64 pad as our app maps it for SSB64 (padlink.c pl_n64_buttons), so a press does the same on both sides.
// No SDL, no window, no keyboard: the four controllers are present and read nothing else.
//   $PADROUTER_PORT   the router's client port (default 26761)
//   $PADROUTER_N64_LOG a file: every change of what GetKeys returns, for tests
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define M64P_PLUGIN_PROTOTYPES 1
#include "m64p_common.h"
#include "m64p_plugin.h"
#include "m64p_types.h"

#include "padlink.h"

#define PLUGIN_NAME "smashengine padrouter input"
#define PLUGIN_VERSION 0x010000
#define INPUT_PLUGIN_API_VERSION 0x020100

static struct {
    int fd;
    struct sockaddr_in router;
    PlState st;
    bool have;
    u64 next_hello, heard_ns;   // heard_ns: when the router's newest datagram arrived
    CONTROL *controls;
    FILE *log;
    u32 last_keys[4];
    void (*debug)(void *, int, const char *);
    void *debug_ctx;
} s = { .fd = -1 };

static u64 now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}

static void msg(int level, const char *text)
{
    if (s.debug) s.debug(s.debug_ctx, level, text);
}

static void hello(u8 cmd)
{
    if (s.fd < 0) return;
    u8 buf[PL_HELLO_SIZE];
    PlHello h = { PL_ROLE_EMU, cmd, (u32)getpid(), 0 };
    pl_hello_write(buf, &h);
    sendto(s.fd, buf, sizeof buf, 0, (struct sockaddr *)&s.router, sizeof s.router);
}

static void pump(void)
{
    if (s.fd < 0) return;
    u64 t = now_ns();
    if (t >= s.next_hello) {
        hello(PL_CMD_HELLO);
        s.next_hello = t + PL_HELLO_EVERY_NS;
    }
    u8 buf[256];
    for (;;) {
        ssize_t n = recv(s.fd, buf, sizeof buf, 0);
        if (n <= 0) break;
        PlState st;
        if (pl_state_read(buf, (s32)n, &st)) {
            s.st = st;
            s.have = true;
            s.heard_ns = t;
        }
    }
}

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *ctx, void (*debug)(void *, int, const char *))
{
    (void)core;
    s.debug = debug;
    s.debug_ctx = ctx;
    const char *p = getenv("PADROUTER_PORT");
    s.fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (s.fd < 0) return M64ERR_SYSTEM_FAIL;
    fcntl(s.fd, F_SETFL, fcntl(s.fd, F_GETFL) | O_NONBLOCK);
    memset(&s.router, 0, sizeof s.router);
    s.router.sin_family = AF_INET;
    s.router.sin_port = htons((u16)(p ? atoi(p) : PL_CLIENT_PORT));
    s.router.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const char *lp = getenv("PADROUTER_N64_LOG");
    if (lp) s.log = fopen(lp, "w");
    hello(PL_CMD_HELLO);
    char m[128];
    snprintf(m, sizeof m, "padrouter input: reading 127.0.0.1:%d", ntohs(s.router.sin_port));
    msg(M64MSG_INFO, m);
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL PluginShutdown(void)
{
    hello(PL_CMD_BYE);
    if (s.fd >= 0) close(s.fd);
    s.fd = -1;
    if (s.log) fclose(s.log);
    s.log = NULL;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api, const char **name, int *caps)
{
    if (type) *type = M64PLUGIN_INPUT;
    if (version) *version = PLUGIN_VERSION;
    if (api) *api = INPUT_PLUGIN_API_VERSION;
    if (name) *name = PLUGIN_NAME;
    if (caps) *caps = 0;
    return M64ERR_SUCCESS;
}

EXPORT void CALL InitiateControllers(CONTROL_INFO info)
{
    s.controls = info.Controls;
    for (int i = 0; i < 4; i++) {
        info.Controls[i].Present = 1;
        info.Controls[i].RawData = 0;
        info.Controls[i].Plugin = PLUGIN_NONE;   // no pak
        info.Controls[i].Type = CONT_TYPE_STANDARD;
    }
}

EXPORT void CALL GetKeys(int control, BUTTONS *keys)
{
    pump();
    keys->Value = 0;
    if (control < 0 || control >= PL_PORTS || !s.have) return;
    // A router silent for PL_LOCK_DEAD_NS (1 s) is gone: a neutral pad, as our app's, not its last state held forever
    // (prclient.c HEARD_NS). A router that comes back is heard again at once.
    if (now_ns() - s.heard_ns >= PL_LOCK_DEAD_NS) {
        if (s.log && s.last_keys[control]) {
            s.last_keys[control] = 0;
            fprintf(s.log, "%.3f port %d keys %08x live %d silent\n", (double)now_ns() * 1e-9, control + 1, 0u, 0);
            fflush(s.log);
        }
        return;
    }
    keys->Value = pl_n64_buttons(&s.st.pad[control]);   // (neutral when the router routes to our app)
    if (s.log && keys->Value != s.last_keys[control]) {
        s.last_keys[control] = keys->Value;
        fprintf(s.log, "%.3f port %d keys %08x live %d\n", (double)now_ns() * 1e-9, control + 1, keys->Value,
                (s.st.flags & PL_F_LIVE) != 0);
        fflush(s.log);
    }
}

EXPORT void CALL ControllerCommand(int control, unsigned char *command) { (void)control, (void)command; }
EXPORT void CALL ReadController(int control, unsigned char *command) { (void)control, (void)command; }
EXPORT int CALL RomOpen(void)
{
    pump();
    return 1;
}
EXPORT void CALL RomClosed(void) {}
EXPORT void CALL SDL_KeyDown(int keymod, int keysym) { (void)keymod, (void)keysym; }
EXPORT void CALL SDL_KeyUp(int keymod, int keysym) { (void)keymod, (void)keysym; }
