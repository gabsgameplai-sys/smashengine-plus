// app_prclient_stamps — the pad router's datagrams keep their arrival times (prclient.h prclient_set_sample_hook, netsock_recv_at): a fake
// router on a free localhost port (never the router's own ports) answers the client's hello with datagrams 3 ms apart; one poll then reads
// them all, and each sample carries its own arrival time on SDL's clock, not the poll's.
#include <stdio.h>
#include <string.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include "prclient.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

#define N 6
static u64 got_ns[64];
static u16 got_btn[64];
static int ngot;

static void hook(s32 port, u64 ns, const GcStatus *st)
{
    if (port == 0 && ngot < 64) got_ns[ngot] = ns, got_btn[ngot] = st->buttons, ngot++;
}

int main(void)
{
    if (!SDL_Init(0)) return printf("SDL_Init: %s\n", SDL_GetError()), 1;
    // the fake router: 127.0.0.1, a port the system picks
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK), a.sin_port = 0;
    socklen_t al = sizeof a;
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof a) || getsockname(fd, (struct sockaddr *)&a, &al)) return printf("no socket\n"), 1;
    const u16 port = ntohs(a.sin_port);
    CHECK(port < PL_DSU_PORT || port > PL_CONTROL_PORT, "the fake router's port is none of the router's own");
    struct timeval tv = { 2, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    prclient_set_sample_hook(hook);
    prclient_enable(true, port);   // (says hello)
    struct sockaddr_in cl;
    socklen_t cll = sizeof cl;
    u8 buf[256];
    const long hn = recvfrom(fd, buf, sizeof buf, 0, (struct sockaddr *)&cl, &cll);
    CHECK(hn > 0, "the client's hello reaches the fake router");
    prclient_poll(SDL_GetTicksNS());   // (turns the receive stamps on before the datagrams come)
    u64 sent[N];
    for (int i = 0; i < N; i++) {
        PlState st;
        memset(&st, 0, sizeof st);
        st.flags = PL_F_LIVE, st.seq = (u32)i + 1;
        st.pad[0].connected = true, st.pad[0].st.buttons = (u16)(i & 1 ? PAD_A : 0);
        st.pad[0].st.sx = (s8)(i * 10);
        u8 out[PL_STATE_SIZE];
        pl_state_write(out, &st);
        SDL_DelayPrecise(3000000);
        sent[i] = SDL_GetTicksNS();
        sendto(fd, out, sizeof out, 0, (struct sockaddr *)&cl, cll);
    }
    SDL_DelayPrecise(8000000);
    const u64 poll = SDL_GetTicksNS();
    prclient_poll(poll);   // (one poll reads them all, as a frame's would)
    double worst = 0.0, gap_min = 1e9;
    for (int i = 0; i < ngot && i < N; i++) {
        const double d = ((double)got_ns[i] - (double)sent[i]) / 1e6;
        worst = d > worst ? d : -d > worst ? -d : worst;
        if (i) gap_min = SDL_min(gap_min, ((double)got_ns[i] - (double)got_ns[i - 1]) / 1e6);
    }
    CHECK(ngot == N && prclient_stamped(), "every datagram a sample, with the kernel's receive stamp");
    CHECK(ngot == N && worst < 1.0 && gap_min > 2.0, "each sample at its datagram's arrival (within 1 ms), not the poll's time");
    printf("    (arrival - send: worst %.3f ms; the poll came %.1f ms after the last)\n", worst, ((double)poll - (double)sent[N - 1]) / 1e6);
    prclient_enable(false, 0);
    prclient_set_sample_hook(NULL);
    close(fd);
    SDL_Quit();
    printf(fails ? "FAILED (%d)\n" : "PASSED\n", fails);
    return fails != 0;
}
