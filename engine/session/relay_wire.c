// relay_wire.c — the relay envelope. See relay_wire.h; kept in lockstep with slosh relay/wire.go.
#include "relay_wire.h"

u32 relay_pack(u8 *buf, u32 cap, u8 kind, u8 dest, u32 room) {
    if (cap < RELAY_HDR_SIZE) return 0;
    ss_w32(buf, RELAY_MAGIC);
    buf[4] = RELAY_PROTO_VER;
    buf[5] = kind;
    buf[6] = dest;
    buf[7] = 0; // flags: reserved, must be zero
    ss_w32(buf + 8, room);
    return RELAY_HDR_SIZE;
}

bool relay_unpack(const u8 *buf, u32 len, RelayHdr *out) {
    if (len < RELAY_HDR_SIZE || ss_r32(buf) != RELAY_MAGIC || buf[4] != RELAY_PROTO_VER || buf[7] != 0) return false;
    out->kind = buf[5];
    out->dest = buf[6];
    out->room = ss_r32(buf + 8);
    out->payload = buf + RELAY_HDR_SIZE;
    out->payload_len = len - RELAY_HDR_SIZE;
    return true;
}

u32 relay_wrap(u8 *buf, u32 cap, u8 kind, u8 dest, u32 room, const u8 *payload, u32 len) {
    if (len > RELAY_MAX_PAYLOAD || cap < RELAY_HDR_SIZE + len) return 0;
    relay_pack(buf, cap, kind, dest, room);
    if (len) memcpy(buf + RELAY_HDR_SIZE, payload, len);
    return RELAY_HDR_SIZE + len;
}

static const char b32[32] = { 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'J', 'K', 'M', 'N', 'P', 'Q', 'R', 'S',
                              'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '2', '3', '4', '5', '6', '7', '8', '9', '-' };

void relay_code_encode(u32 room, char out[RELAY_CODE_LEN + 1]) {
    for (int i = RELAY_CODE_LEN - 1; i >= 0; --i) {
        out[i] = b32[room & 31u];
        room >>= 5;
    }
    out[RELAY_CODE_LEN] = '\0';
}

bool relay_code_decode(const char *in, u32 *out) {
    u32 room = 0;
    for (int i = 0; i < RELAY_CODE_LEN; ++i) {
        char c = in[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        int v = -1;
        for (int j = 0; j < 32; ++j)
            if (b32[j] == c) { v = j; break; }
        if (v < 0) return false;
        room = (room << 5) | (u32)v;
    }
    if (in[RELAY_CODE_LEN] != '\0') return false;
    *out = room;
    return true;
}

bool relay_parse_joined(const RelayHdr *h, RelayJoined *out) {
    if (h->kind != RELAY_JOINED || h->payload_len < 3) return false;
    out->base = h->payload[0];
    out->n = h->payload[1];
    out->cap = h->payload[2];
    out->addr = h->payload_len >= 4 ? h->payload[3] : 0;
    out->reason = h->payload_len >= 5 ? h->payload[4] : RELAY_REFUSE_UNKNOWN;
    return true;
}

bool relay_parse_start(const RelayHdr *h, RelayStart *out) {
    if (h->kind != RELAY_START || h->payload_len < 10) return false;
    out->cap = h->payload[0];
    out->occupied = h->payload[1];
    out->seed = ss_r64(h->payload + 2);
    return true;
}

bool relay_parse_where(const RelayHdr *h, u32 *req) {
    if (h->kind != RELAY_WHERE || h->payload_len < 4) return false;
    *req = ss_r32(h->payload);
    return true;
}

bool relay_parse_activate(const RelayHdr *h, RelayActivate *out) {
    if (h->kind != RELAY_ACTIVATE || h->payload_len < 10) return false;
    out->slot = h->payload[0];
    out->mine = h->payload[1] != 0;
    out->at = ss_r64(h->payload + 2);
    return true;
}

// An address on the wire: the IPv4 address's four bytes in order (a.b.c.d), then the port as u16 little-endian. In
// memory both stay in network order (sockaddr_in's), so they go straight back to a socket.
static u32 wire_ip(const u8 *p) {
    u32 ip;
    memcpy(&ip, p, 4);
    return ip;
}
static u16 wire_port(const u8 *p) {
    u16 host = ss_r16(p), net;
    u8 b[2] = { (u8)(host >> 8), (u8)host };
    memcpy(&net, b, 2);
    return net;
}

bool relay_parse_echo(const RelayHdr *h, RelayEcho *out) {
    memset(out, 0, sizeof *out);
    if (h->kind != RELAY_ECHO || h->payload_len < 11) return false;
    const u8 *p = h->payload;
    out->token = ss_r32(p);
    out->ip = wire_ip(p + 4);
    out->port = wire_port(p + 8);
    u8 n = p[10];
    for (u32 i = 0; i < n && out->n < RELAY_MAX_SLOTS && 11u + 7u * (i + 1) <= h->payload_len; i++) {
        const u8 *e = p + 11 + 7 * i;
        out->peer[out->n].slot = e[0];
        out->peer[out->n].ip = wire_ip(e + 1);
        out->peer[out->n].port = wire_port(e + 5);
        out->n++;
    }
    return true;
}

void relay_put_addr(u8 *p, u32 ip, u16 port) {
    memcpy(p, &ip, 4);
    u8 b[2];
    memcpy(b, &port, 2);
    ss_w16(p + 4, (u16)((u16)b[0] << 8 | b[1]));
}
