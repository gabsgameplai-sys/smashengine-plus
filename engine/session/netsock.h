// netsock.h — the transport seam (slosh src/net_sock.c, FRONTEND §1.2).
//
// A datagram pipe to ONE destination. Under the relay every peer has the same destination address,
// so peers are told apart by the envelope's dest slot. One backend, netsock_udp.c: BSD sockets
// (macOS, Linux) and Winsock (Windows).
//
// Contract:
// - netsock_ready is not "is the socket open": a direct-mode host has no destination until the
//   joiner's first packet. Gate dialing on it.
// - netsock_recv returns whole datagrams or nothing, never a partial one or a concatenation.
// - Delivery is unreliable and unordered (UDP semantics). The protocol heals loss itself; a
//   reliable channel would only add head-of-line blocking.
#pragma once
#include "ss_base.h"

typedef struct NetSock {
    intptr_t fd; // SOCKET on Windows
    u8 dest[16]; // struct sockaddr_in, opaque above the backend
    bool open;
    bool have_dest; // direct-mode host: none until first contact
    bool learn;
    bool stamps; // the kernel's receive times are on (netsock_recv_at)
} NetSock;

// Dial the relay at its UDP port (43434 by default).
bool netsock_open_relay(NetSock *s, const char *host, const char *port);
// Direct, no relay (two peers): bind_port != 0 with ip NULL binds and learns its peer
// from the first datagram; otherwise ip:port names the peer (bind_port may still pin our port).
bool netsock_open_direct(NetSock *s, u16 bind_port, const char *ip, u16 port);
bool netsock_ready(const NetSock *s);
void netsock_send(NetSock *s, const u8 *buf, u32 len);
s32 netsock_recv(NetSock *s, u8 *buf, u32 cap); // bytes, or -1 if none waiting
// netsock_recv with the datagram's arrival time as the kernel stamped it (SO_TIMESTAMP: ns since the Unix epoch, the realtime clock), or
// *rx_unix_ns 0 where there is none (Windows, a datagram queued before the first call turned the stamps on).
s32 netsock_recv_at(NetSock *s, u8 *buf, u32 cap, u64 *rx_unix_ns);
// A datagram to another address than the destination (an IPv4 address and port, both in network order, as
// netsock_recv_from gives them): the relay client's direct probes between a room's members (relay_client.h).
void netsock_send_to(NetSock *s, u32 ip, u16 port, const u8 *buf, u32 len);
// netsock_recv with the sender's IPv4 address and port (network order).
s32 netsock_recv_from(NetSock *s, u8 *buf, u32 cap, u32 *ip, u16 *port);
// Whether ip:port (network order) is the destination this socket dials.
u16 netsock_local_port(const NetSock *s);       // 0 if unknown
void netsock_close(NetSock *s);
