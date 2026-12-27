// padlock.c — the tick-lock client (see padlock.h).
#include "padlock.h"

#if defined(_WIN32)

bool pllock_open(PlLock *l, u8 role, u16 port) { (void)role, (void)port; l->fd = -1; return false; }
void pllock_close(PlLock *l) { (void)l; }
void pllock_new_match(PlLock *l) { (void)l; }
PlLockStatus pllock_try(PlLock *l, u32 tick, PlTickRow *out) { (void)l, (void)tick, (void)out; return PLL_LIVE; }
PlLockStatus pllock_get(PlLock *l, u32 tick, u64 max_wait_ns, PlTickRow *out) { (void)l, (void)tick, (void)max_wait_ns, (void)out; return PLL_LIVE; }
u64 pllock_now_ns(void) { return 0; }
void pllock_log_row(FILE *f, const PlLock *l, u32 tick, PlLockStatus st, const PlTickRow *row) { (void)f, (void)l, (void)tick, (void)st, (void)row; }

#else

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

u64 pllock_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}

bool pllock_open(PlLock *l, u8 role, u16 port)
{
    memset(l, 0, sizeof *l);
    l->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (l->fd < 0) return false;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port ? port : PL_CLIENT_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(l->fd, (struct sockaddr *)&a, sizeof a) < 0) {   // (a connected UDP socket: only the router's datagrams)
        close(l->fd);
        l->fd = -1;
        return false;
    }
    fcntl(l->fd, F_SETFL, fcntl(l->fd, F_GETFL) | O_NONBLOCK);
    l->role = role == PL_ROLE_ENGINE ? PL_ROLE_ENGINE : PL_ROLE_EMU;
    l->id = (u32)(pllock_now_ns() ^ ((u64)getpid() << 20)) | 1u;
    return true;
}

static void send_req(PlLock *l, u32 tick, u8 flags)
{
    u8 buf[PL_TICKREQ_SIZE];
    PlTickReq r = { l->role, flags, l->id, l->epoch, tick, l->seq };
    pl_tickreq_write(buf, &r);
    (void)!send(l->fd, buf, sizeof buf, 0);
}

void pllock_close(PlLock *l)
{
    if (l->fd < 0) return;
    send_req(l, 0, PL_TQ_BYE);
    close(l->fd);
    l->fd = -1;
}

void pllock_new_match(PlLock *l)
{
    l->epoch++;
    l->pending = false;
}

PlLockStatus pllock_try(PlLock *l, u32 tick, PlTickRow *out)
{
    if (l->fd < 0 || !l->epoch) return PLL_LIVE;
    u64 now = pllock_now_ns();
    if (l->dead && now < l->retry_ns) {
        l->n_live++;
        return PLL_LIVE;
    }
    if (!l->pending || l->p_tick != tick) {
        l->probing = l->dead;   // (a try after the router was lost gives up sooner)
        l->seq++;
        l->pending = true;
        l->p_tick = tick;
        l->p_sent_ns = l->heard_ns = now;
        send_req(l, tick, 0);
    }
    u8 buf[128];
    for (;;) {
        ssize_t n = recv(l->fd, buf, sizeof buf, 0);
        if (n <= 0) break;
        PlTickRow row;
        if (!pl_tickrow_read(buf, (s32)n, &row)) continue;
        if (row.seq != l->seq || row.epoch != l->epoch || row.tick != tick) continue;   // (an answer to an older request)
        l->heard_ns = now;
        l->dead = false;
        if (row.kind == PL_TK_HOLD) continue;
        l->pending = false;
        l->rtt_ns = pllock_now_ns() - l->p_sent_ns;
        *out = row;
        l->n_ok++;
        if (row.flags & PL_TKF_FIRST) l->n_first++;
        else l->n_follow++;
        if (row.flags & PL_TKF_STALE) l->n_stale++;
        l->rtt_sum_ns += l->rtt_ns;
        if (l->rtt_ns > l->rtt_max_ns) l->rtt_max_ns = l->rtt_ns;
        l->age_sum_us += row.age_us;
        if (row.age_us > l->age_max_us) l->age_max_us = row.age_us;
        return PLL_OK;
    }
    u64 quiet = now - l->heard_ns;
    if (quiet >= (l->probing ? PLL_PROBE_NS : PL_LOCK_DEAD_NS)) {   // the router is gone: live input
        l->pending = false;
        l->dead = true;
        l->retry_ns = now + PLL_RETRY_NS;
        l->n_live++;
        return PLL_LIVE;
    }
    if (quiet >= PLL_RESEND_NS && now - l->p_sent_ns >= PLL_RESEND_NS) {   // (a lost datagram: ask again)
        l->p_sent_ns = now;
        send_req(l, tick, 0);
    }
    l->n_wait_polls++;
    return PLL_WAIT;
}

void pllock_log_row(FILE *f, const PlLock *l, u32 tick, PlLockStatus st, const PlTickRow *row)
{
    const char *how = st != PLL_OK ? "LIVE" : (row->flags & PL_TKF_STALE) ? "STALE" : (row->flags & PL_TKF_FIRST) ? "FIRST" : "FOLLOW";
    fprintf(f, "t=%.6f k=%u e=%u %s rtt=%.1f age=%u", (double)pllock_now_ns() * 1e-9, tick, l->epoch, how, (double)l->rtt_ns * 1e-3,
            st == PLL_OK ? row->age_us : 0u);
    for (s32 p = 0; p < PL_PORTS; p++) {
        const PlPad *q = &row->pad[p];
        if (st != PLL_OK || !q->connected) fprintf(f, " p%d=-", (int)p + 1);
        else fprintf(f, " p%d=%d,%d,%d,%d,%u,%u,%u", (int)p + 1, q->st.sx, q->st.sy, q->st.cx, q->st.cy, q->st.l, q->st.r, q->st.buttons);
    }
    fputc('\n', f);
    fflush(f);
}

PlLockStatus pllock_get(PlLock *l, u32 tick, u64 max_wait_ns, PlTickRow *out)
{
    if (l->fd < 0) return PLL_LIVE;
    if (!max_wait_ns) max_wait_ns = tick == 0 ? PLL_START_WAIT_NS : PLL_WAIT_NS;
    u64 t0 = pllock_now_ns();
    for (;;) {
        PlLockStatus s = pllock_try(l, tick, out);
        if (s != PLL_WAIT) return s;
        u64 now = pllock_now_ns();
        if (now - t0 >= max_wait_ns) {
            l->pending = false;
            l->dead = true;
            l->retry_ns = now + PLL_RETRY_NS;
            l->n_live++;
            return PLL_LIVE;
        }
        struct pollfd p = { l->fd, POLLIN, 0 };
        poll(&p, 1, 20);
    }
}

#endif
