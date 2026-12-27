// prcpu.c — the pad router's CPU commands for an emulator probe (see prcpu.h).
#include "prcpu.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

u64 prcpu_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}

static void hello(PrCpu *c, u8 cmd)
{
    if (c->fd < 0) return;
    u8 buf[PL_HELLO_SIZE];
    PlHello h = { PL_ROLE_EMU_CPU, cmd, c->id, (u8)((c->cpu_lanes & 0x0Fu) << 4 | (c->live & c->cpu_lanes & 0x0Fu)) };
    pl_hello_write(buf, &h);
    send(c->fd, buf, sizeof buf, 0);
}

bool prcpu_open(PrCpu *c, u16 port, u8 cpu_lanes, u8 live)
{
    memset(c, 0, sizeof *c);
    c->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (c->fd < 0) return false;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port ? port : PL_CLIENT_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    // connected: send() goes to the router and recv() takes only its datagrams (a router not running yet just
    // means refused sends until it is)
    if (connect(c->fd, (struct sockaddr *)&a, sizeof a) < 0 || fcntl(c->fd, F_SETFL, fcntl(c->fd, F_GETFL) | O_NONBLOCK) < 0) {
        close(c->fd);
        c->fd = -1;
        return false;
    }
    c->id = (u32)getpid() ^ 0xC0DEu;
    c->cpu_lanes = cpu_lanes & PL_BOT_ALL;
    c->live = live & c->cpu_lanes;
    return true;
}

bool prcpu_poll(PrCpu *c, u64 now_ns)
{
    if (c->fd < 0) return false;
    if (now_ns >= c->next_hello_ns) {
        hello(c, PL_CMD_HELLO);
        c->next_hello_ns = now_ns + PL_HELLO_EVERY_NS;
    }
    u8 was = c->live, buf[256];
    for (;;) {
        ssize_t n = recv(c->fd, buf, sizeof buf, 0);
        if (n < 0) break;   // (EAGAIN: nothing waiting; ECONNREFUSED: no router yet)
        PlState st;
        if (!pl_state_read(buf, (s32)n, &st)) continue;
        // each command once (every datagram carries the newest); the one already there when this probe subscribed
        // is older than it, and skipped. (A restarted router starts again at seq 0, whose lanes are all PL_BOT_NONE.)
        if (c->have && st.bot_seq != c->bot_seq)
            for (s32 l = 0; l < PL_PORTS; l++)
                if (st.bot_op[l] != PL_BOT_NONE) {
                    // every lane of one command has the same op; apply it to them together (a toggle of several
                    // lanes is "all on if any is off")
                    u8 lanes = 0;
                    for (s32 k = 0; k < PL_PORTS; k++)
                        if (st.bot_op[k] != PL_BOT_NONE) lanes |= (u8)(1u << k);
                    c->live = pl_bot_apply(c->cpu_lanes, c->live, lanes, st.bot_op[l]);
                    break;
                }
        if (c->have) c->places += (u8)(st.place_seq - c->place_seq);
        if (c->have) c->steps += (u8)(st.step_seq - c->step_seq);
        if (c->steps > PL_STEP_MAX) c->steps = PL_STEP_MAX;
        if (!st.paused) c->steps = 0;   // (steps are of a pause: a resumed router leaves none waiting)
        c->step_seq = st.step_seq;
        c->speed = st.speed;
        c->paused = st.paused;
        c->flags = st.flags;
        c->place_seq = st.place_seq;
        c->bot_seq = st.bot_seq;
        c->have = true;
        c->heard_ns = now_ns;
    }
    if (c->live == was) return false;
    hello(c, PL_CMD_HELLO);   // at once: the router logs the change
    return true;
}

s32 prcpu_sound_off(const PrCpu *c, u64 now_ns)
{
    if (c->fd < 0 || !c->have || now_ns - c->heard_ns >= PL_CLIENT_TIMEOUT_NS) return -1;
    return (c->flags & PL_F_SOUND_OFF) != 0;
}

bool prcpu_place_pending(PrCpu *c)
{
    bool p = c->places != 0;
    c->places = 0;
    return p;
}

void prcpu_speed(const PrCpu *c, u64 now_ns, s32 *step, bool *paused)
{
    bool alive = c->fd >= 0 && c->have && now_ns - c->heard_ns <= PL_CLIENT_TIMEOUT_NS;
    *step = alive ? c->speed : 0;
    *paused = alive && c->paused;
}

bool prcpu_step_take(PrCpu *c)
{
    if (!c->steps) return false;
    c->steps--;
    return true;
}

void prcpu_set(PrCpu *c, u8 live)
{
    live &= c->cpu_lanes;
    if (live == c->live) return;
    c->live = live;
    hello(c, PL_CMD_HELLO);
}

void prcpu_close(PrCpu *c)
{
    if (c->fd < 0) return;
    hello(c, PL_CMD_BYE);
    close(c->fd);
    c->fd = -1;
}
