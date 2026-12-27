// netaddr.c — this machine's IPv4 addresses and their kinds (see netaddr.h).
#include "netaddr.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#endif

static bool name_has(const char *lower, const char *word) { return strstr(lower, word) != NULL; }
static bool name_starts(const char *lower, const char *pre) { return strncmp(lower, pre, strlen(pre)) == 0; }

NetAddrKind netaddr_classify(u32 ip, const char *ifname)
{
    char n[64] = "";
    for (s32 i = 0; ifname && ifname[i] && i < 63; i++) n[i] = (char)tolower((unsigned char)ifname[i]), n[i + 1] = 0;
    // the adapter's name first: the VPN clients name theirs
    if (name_has(n, "hamachi") || name_starts(n, "ham")) return NETADDR_HAMACHI;
    if (name_has(n, "radmin")) return NETADDR_RADMIN;
    if (name_has(n, "zerotier") || name_starts(n, "zt")) return NETADDR_ZEROTIER;
    if (name_has(n, "tailscale")) return NETADDR_TAILSCALE;
    // then the ranges the VPN services hand out
    const u32 a = ip >> 24, b = (ip >> 16) & 0xFFu;
    if (a == 25) return NETADDR_HAMACHI;
    if (a == 26) return NETADDR_RADMIN;
    if (a == 100 && (b & 0xC0u) == 64) return NETADDR_TAILSCALE;   // 100.64.0.0/10
    const bool tunnel = name_starts(n, "utun") || name_starts(n, "tun") || name_starts(n, "tap") || name_starts(n, "wg") ||
                        name_starts(n, "ppp") || name_starts(n, "ipsec") || name_has(n, "wireguard") || name_has(n, "vpn");
    const bool priv = a == 10 || (a == 172 && (b & 0xF0u) == 16) || (a == 192 && b == 168);
    if (tunnel) return NETADDR_VPN;
    return priv ? NETADDR_LAN : NETADDR_PUBLIC;
}

bool netaddr_unusable(u32 ip)
{
    const u32 a = ip >> 24, b = (ip >> 16) & 0xFFu;
    return ip == 0 || a == 127 || (a == 169 && b == 254) || a >= 224;
}

const char *netaddr_kind_name(NetAddrKind k)
{
    static const char *const names[NETADDR_KINDS] = { "LAN", "HAMACHI", "TAILSCALE", "ZEROTIER", "RADMIN", "VPN", "PUBLIC" };
    return k >= 0 && k < NETADDR_KINDS ? names[k] : "?";
}

static void add(NetLocalAddr *out, s32 max, s32 *n, u32 ip, const char *ifname)
{
    if (netaddr_unusable(ip) || *n >= max) return;
    char s[16];
    snprintf(s, sizeof s, "%u.%u.%u.%u", (unsigned)(ip >> 24), (unsigned)((ip >> 16) & 0xFFu), (unsigned)((ip >> 8) & 0xFFu),
             (unsigned)(ip & 0xFFu));
    for (s32 i = 0; i < *n; i++)
        if (!strcmp(out[i].ip, s)) return;   // (an address on two adapters: once)
    NetLocalAddr *o = &out[(*n)++];
    snprintf(o->ip, sizeof o->ip, "%s", s);
    snprintf(o->ifname, sizeof o->ifname, "%s", ifname ? ifname : "");
    o->kind = netaddr_classify(ip, ifname);
}

static int by_kind(const void *x, const void *y)
{
    const NetLocalAddr *a = x, *b = y;
    if (a->kind != b->kind) return (int)a->kind - (int)b->kind;
    return strcmp(a->ip, b->ip);
}

s32 netaddr_list(NetLocalAddr *out, s32 max)
{
    s32 n = 0;
#ifdef _WIN32
    ULONG len = 16384;
    for (s32 tries = 0; tries < 3; tries++) {
        IP_ADAPTER_ADDRESSES *aa = malloc(len);
        if (!aa) return 0;
        ULONG r = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, aa, &len);
        if (r == ERROR_BUFFER_OVERFLOW) {
            free(aa);
            continue;
        }
        if (r == NO_ERROR) {
            for (IP_ADAPTER_ADDRESSES *p = aa; p; p = p->Next) {
                if (p->OperStatus != IfOperStatusUp) continue;
                char name[64] = "";
                WideCharToMultiByte(CP_UTF8, 0, p->FriendlyName, -1, name, (int)sizeof name, NULL, NULL);
                for (IP_ADAPTER_UNICAST_ADDRESS *u = p->FirstUnicastAddress; u; u = u->Next) {
                    const struct sockaddr *sa = u->Address.lpSockaddr;
                    if (!sa || sa->sa_family != AF_INET) continue;
                    add(out, max, &n, ntohl(((const struct sockaddr_in *)sa)->sin_addr.s_addr), name);
                }
            }
        }
        free(aa);
        break;
    }
#else
    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs) != 0) return 0;
    for (struct ifaddrs *p = ifs; p; p = p->ifa_next) {
        if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET || !(p->ifa_flags & IFF_UP)) continue;
        add(out, max, &n, ntohl(((const struct sockaddr_in *)p->ifa_addr)->sin_addr.s_addr), p->ifa_name);
    }
    freeifaddrs(ifs);
#endif
    qsort(out, (size_t)n, sizeof *out, by_kind);
    return n;
}
