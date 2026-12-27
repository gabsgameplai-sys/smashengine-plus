// netaddr.h — this machine's IPv4 addresses, labelled by the kind of network they are on: what a host's room screen
// lists as "the addresses to share" (research/ui/netplay_hosting_plan.md phase 2).
//
// The embedded relay (hostrelay.h) listens on every interface, so a joiner can reach the host at any address the two
// machines share a network on: the LAN, a VPN adapter (Hamachi, Tailscale, ZeroTier, Radmin and the like), or a
// public address (which needs the host's router to forward the UDP port). The kind comes from the interface's name
// where it says so, else from the address's range. IPv4 only: the relays route IPv4.
#pragma once
#include "ss_base.h"

typedef enum NetAddrKind {
    NETADDR_LAN,        // a private range (10/8, 172.16/12, 192.168/16) on an ordinary adapter
    NETADDR_HAMACHI,    // 25.0.0.0/8, or an adapter named Hamachi (ham0 on Linux)
    NETADDR_TAILSCALE,  // 100.64.0.0/10, or an adapter named Tailscale
    NETADDR_ZEROTIER,   // an adapter named ZeroTier (zt* on Linux; macOS names it feth, so there it reads as a LAN)
    NETADDR_RADMIN,     // 26.0.0.0/8, or an adapter named Radmin
    NETADDR_VPN,        // a private range on a tunnel adapter (utun, tun, tap, wg, ppp, ipsec)
    NETADDR_PUBLIC,     // anything else: reachable from the internet only if the port is forwarded to this machine
    NETADDR_KINDS
} NetAddrKind;

typedef struct NetLocalAddr {
    char ip[16];        // dotted IPv4
    char ifname[64];    // the adapter's name (its friendly name on Windows)
    NetAddrKind kind;
} NetLocalAddr;

// The kind of `ip` (host byte order) on an adapter named `ifname` (NULL or "": unknown). Pure: the tests call it.
NetAddrKind netaddr_classify(u32 ip, const char *ifname);
// Addresses no other machine can use to reach this one: 0.0.0.0, loopback (127/8), link-local (169.254/16).
bool netaddr_unusable(u32 ip);
// A short upper-case label for the kind ("LAN", "HAMACHI", ..., "PUBLIC").
const char *netaddr_kind_name(NetAddrKind k);
// This machine's usable IPv4 addresses on adapters that are up, sorted by kind (LAN first, public last), at most
// `max`. Returns how many were written (0 when the platform has none or cannot say).
s32 netaddr_list(NetLocalAddr *out, s32 max);
