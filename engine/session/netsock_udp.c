// netsock_udp.c — the transport seam: one non-blocking UDP socket (slosh
// src/net_udp.c), with the Winsock differences for the Windows client (FRONTEND §4 decision 2).
// Everything sockaddr-shaped lives here; above the seam there is no address type at all.
#include "netsock.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#define SOCK(fd) ((SOCKET)(fd))
#define SS_BAD_SOCKET ((intptr_t)INVALID_SOCKET)
static void closesock(intptr_t fd) { closesocket((SOCKET)fd); }
static bool sock_startup(void) {
    static bool started;
    if (!started) {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
        started = true;
    }
    return true;
}
static void set_nonblocking(intptr_t fd) {
    u_long on = 1;
    ioctlsocket((SOCKET)fd, FIONBIO, &on);
}
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#define SS_BAD_SOCKET ((intptr_t)-1)
#define SOCK(fd) ((int)(fd))
static void closesock(intptr_t fd) { close((int)fd); }
static bool sock_startup(void) { return true; }
static void set_nonblocking(intptr_t fd) { fcntl((int)fd, F_SETFL, fcntl((int)fd, F_GETFL, 0) | O_NONBLOCK); }
#endif

_Static_assert(sizeof(struct sockaddr_in) <= 16, "NetSock.dest holds a sockaddr_in");

static struct sockaddr_in *dest_of(NetSock *s) { return (struct sockaddr_in *)(void *)s->dest; }

static bool make_socket(NetSock *s, u16 bind_port) {
    if (!sock_startup()) return false;
    s->fd = (intptr_t)socket(AF_INET, SOCK_DGRAM, 0);
    if (s->fd == SS_BAD_SOCKET) return false;
    set_nonblocking(s->fd);
    // Room for a snapshot transfer's bursts between two polls (a 60 Hz caller reads once a
    // frame, and a stalled frame lets hundreds of datagrams queue): the default (macOS: 786 KB of
    // mbufs, a few hundred datagrams) drops them. Best effort; the OS may clamp it.
    int rcv = 4 << 20;
    setsockopt(SOCK(s->fd), SOL_SOCKET, SO_RCVBUF, (const char *)&rcv, (socklen_t)sizeof(rcv));
    if (bind_port) {
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        a.sin_port = htons(bind_port);
        if (bind(SOCK(s->fd), (const struct sockaddr *)&a, sizeof(a)) != 0) {
            closesock(s->fd);
            return false;
        }
    }
    return true;
}

bool netsock_open_relay(NetSock *s, const char *host, const char *port) {
    struct addrinfo hints, *res = NULL;
    memset(s, 0, sizeof(*s));
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET; // IPv4 only, as slosh: v6 arrives with a later pass
    hints.ai_socktype = SOCK_DGRAM;
    if (!sock_startup() || getaddrinfo(host, port, &hints, &res) != 0 || !res) return false;
    if (!make_socket(s, 0)) {
        freeaddrinfo(res);
        return false;
    }
    memcpy(s->dest, res->ai_addr, sizeof(struct sockaddr_in));
    freeaddrinfo(res);
    // A relay on this machine (a host's own client of its embedded relay, hostrelay.h): the socket takes loopback only, so
    // nothing on the network reaches it (unbound, its first send would bind it to every interface).
    if ((ntohl(dest_of(s)->sin_addr.s_addr) >> 24) == 127) {
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(SOCK(s->fd), (const struct sockaddr *)&a, sizeof(a)) != 0) {
            closesock(s->fd);
            return false;
        }
    }
    s->open = true;
    s->have_dest = true;
    return true;
}

bool netsock_open_direct(NetSock *s, u16 bind_port, const char *ip, u16 port) {
    memset(s, 0, sizeof(*s));
    if (!make_socket(s, bind_port)) return false;
    if (ip == NULL) {
        s->learn = true; // the joiner's first packet is the destination
    } else {
        struct sockaddr_in *d = dest_of(s);
        d->sin_family = AF_INET;
        d->sin_port = htons(port);
        if (inet_pton(AF_INET, ip, &d->sin_addr) != 1) {
            closesock(s->fd);
            return false;
        }
        s->have_dest = true;
    }
    s->open = true;
    return true;
}

bool netsock_ready(const NetSock *s) { return s->open && s->have_dest; }

void netsock_send(NetSock *s, const u8 *buf, u32 len) {
    if (!netsock_ready(s)) return;
    sendto(SOCK(s->fd), (const char *)buf, (int)len, 0, (const struct sockaddr *)dest_of(s), sizeof(struct sockaddr_in));
}

s32 netsock_recv(NetSock *s, u8 *buf, u32 cap) {
    if (!s->open) return -1;
    struct sockaddr_in from;
    socklen_t fl = (socklen_t)sizeof(from);
    long r = (long)recvfrom(SOCK(s->fd), (char *)buf, (int)cap, 0, (struct sockaddr *)&from, &fl);
    if (r <= 0) return -1;
    // Only the FIRST packet teaches a direct-mode host where to reply; after that a stray datagram
    // from elsewhere can't redirect the session.
    if (s->learn && !s->have_dest) {
        memcpy(s->dest, &from, sizeof(from));
        s->have_dest = true;
    }
    return (s32)r;
}

s32 netsock_recv_at(NetSock *s, u8 *buf, u32 cap, u64 *rx_unix_ns) {
    *rx_unix_ns = 0;
#ifdef _WIN32
    return netsock_recv(s, buf, cap);
#else
    if (!s->open) return -1;
    if (!s->stamps) {
        int on = 1;
        setsockopt(SOCK(s->fd), SOL_SOCKET, SO_TIMESTAMP, &on, sizeof on);
        s->stamps = true;
    }
    struct sockaddr_in from;
    struct iovec io = { buf, cap };
    union { struct cmsghdr h; u8 b[CMSG_SPACE(sizeof(struct timeval)) + 64]; } ctl;
    struct msghdr m = { 0 };
    m.msg_name = &from, m.msg_namelen = (socklen_t)sizeof(from);
    m.msg_iov = &io, m.msg_iovlen = 1;
    m.msg_control = ctl.b, m.msg_controllen = sizeof ctl.b;
    long r = (long)recvmsg(SOCK(s->fd), &m, 0);
    if (r <= 0) return -1;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_TIMESTAMP) {
            struct timeval tv;
            memcpy(&tv, CMSG_DATA(c), sizeof tv);
            *rx_unix_ns = (u64)tv.tv_sec * 1000000000ull + (u64)tv.tv_usec * 1000ull;
        }
    if (s->learn && !s->have_dest) {   // (as netsock_recv)
        memcpy(s->dest, &from, sizeof(from));
        s->have_dest = true;
    }
    return (s32)r;
#endif
}

void netsock_send_to(NetSock *s, u32 ip, u16 port, const u8 *buf, u32 len) {
    if (!s->open) return;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip;
    a.sin_port = port;
    sendto(SOCK(s->fd), (const char *)buf, (int)len, 0, (const struct sockaddr *)&a, sizeof a);
}

s32 netsock_recv_from(NetSock *s, u8 *buf, u32 cap, u32 *ip, u16 *port) {
    *ip = 0, *port = 0;
    if (!s->open) return -1;
    struct sockaddr_in from;
    socklen_t fl = (socklen_t)sizeof(from);
    long r = (long)recvfrom(SOCK(s->fd), (char *)buf, (int)cap, 0, (struct sockaddr *)&from, &fl);
    if (r <= 0) return -1;
    if (from.sin_family == AF_INET) *ip = from.sin_addr.s_addr, *port = from.sin_port;
    if (s->learn && !s->have_dest) {   // (as netsock_recv)
        memcpy(s->dest, &from, sizeof(from));
        s->have_dest = true;
    }
    return (s32)r;
}

u16 netsock_local_port(const NetSock *s) {
    struct sockaddr_in a;
    socklen_t l = (socklen_t)sizeof(a);
    if (!s->open || getsockname(SOCK(s->fd), (struct sockaddr *)&a, &l) != 0) return 0;
    return ntohs(a.sin_port);
}

void netsock_close(NetSock *s) {
    if (s->open) closesock(s->fd);
    s->open = false;
}
