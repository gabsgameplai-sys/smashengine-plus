// netaddr.c (test) — the address kinds a host's room screen labels (netaddr.h), and that listing this machine's works.
#include "netaddr.h"

#include <stdio.h>

static int fails;
static u32 ip4(u32 a, u32 b, u32 c, u32 d) { return a << 24 | b << 16 | c << 8 | d; }
static void kind(const char *what, u32 ip, const char *ifname, NetAddrKind want)
{
    NetAddrKind k = netaddr_classify(ip, ifname);
    if (k != want) printf("netaddr: FAIL %s: %s, want %s\n", what, netaddr_kind_name(k), netaddr_kind_name(want)), fails++;
}

int main(void)
{
    kind("home LAN", ip4(192, 168, 1, 20), "en0", NETADDR_LAN);
    kind("office LAN", ip4(10, 0, 3, 7), "eth0", NETADDR_LAN);
    kind("172.16/12", ip4(172, 20, 0, 2), "Ethernet", NETADDR_LAN);
    kind("172.32 is public", ip4(172, 32, 0, 2), "Ethernet", NETADDR_PUBLIC);
    kind("Hamachi by range", ip4(25, 12, 34, 56), "utun4", NETADDR_HAMACHI);
    kind("Hamachi by name", ip4(7, 1, 2, 3), "Hamachi", NETADDR_HAMACHI);
    kind("Hamachi on Linux", ip4(25, 1, 2, 3), "ham0", NETADDR_HAMACHI);
    kind("Radmin by range", ip4(26, 5, 6, 7), "Ethernet 3", NETADDR_RADMIN);
    kind("Radmin by name", ip4(10, 1, 1, 1), "Radmin VPN", NETADDR_RADMIN);
    kind("Tailscale by range", ip4(100, 101, 7, 9), "utun3", NETADDR_TAILSCALE);
    kind("Tailscale's range ends at 100.127", ip4(100, 128, 0, 1), "en0", NETADDR_PUBLIC);
    kind("Tailscale by name", ip4(100, 64, 0, 1), "Tailscale", NETADDR_TAILSCALE);
    kind("ZeroTier on macOS (feth: by range only)", ip4(10, 147, 17, 3), "feth1234", NETADDR_LAN);
    kind("ZeroTier on Linux", ip4(10, 147, 17, 3), "ztabcdef12", NETADDR_ZEROTIER);
    kind("ZeroTier on Windows", ip4(172, 22, 1, 1), "ZeroTier One [8056c2e21c000001]", NETADDR_ZEROTIER);
    kind("a WireGuard tunnel", ip4(10, 8, 0, 2), "wg0", NETADDR_VPN);
    kind("a public address", ip4(203, 0, 113, 9), "en0", NETADDR_PUBLIC);
    if (!netaddr_unusable(ip4(127, 0, 0, 1)) || !netaddr_unusable(ip4(169, 254, 3, 4)) || netaddr_unusable(ip4(192, 168, 0, 1)))
        printf("netaddr: FAIL unusable\n"), fails++;
    NetLocalAddr a[16];
    s32 n = netaddr_list(a, 16);
    for (s32 i = 0; i < n; i++) {
        printf("netaddr: %-9s %-15s %s\n", netaddr_kind_name(a[i].kind), a[i].ip, a[i].ifname);
        if (i && a[i].kind < a[i - 1].kind) printf("netaddr: FAIL not sorted by kind\n"), fails++;
    }
    printf("%s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
