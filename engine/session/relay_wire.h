// relay_wire.h — the relay envelope and control messages (slosh src/relay_wire.c, RELAY.md §3).
//
// The room a player's app hosts (hostrelay.h; rooms are peer to peer, FRONTEND §4 decision 4) speaks the
// relay protocol of slosh, the project smashengine grew out of: magic 'SLRL', version 3, its bytes kept
// identical to slosh's. smashengine's own protocol is the packet inside (net.h "SENP"); the room never
// parses a DATA payload.
//
// Two properties are load-bearing (slosh relay_wire.c):
// - The envelope is strippable. A direct datagram is a bare payload; only the relay hop adds this.
// - The relay never parses DATA. Protocol packets self-identify their sender, so the envelope has a
//   destination and no source.
//
// Envelope (12 bytes, little-endian): u32 magic 'SLRL'  u8 ver  u8 kind  u8 dest  u8 flags  u32 room
//
// Control payloads, as the Go relay reads and writes them (slosh relay/main.go):
//   CREATE   c->r  [u8 streams, u8 cap, u8 wait (, u8 pwlen, pw...)]  streams this client brings, room lanes, clients
//                                                      to start, the room's password (none when absent)
//   JOIN     c->r  [u8 streams (, u8 pwlen, pw...)]    envelope room = the code (0: a host relay's only room)
//   JOINED   r->c  [u8 base, u8 n, u8 cap (, u8 addr (, u8 reason))]  base = SLOT_REFUSED / SLOT_LISTENER sentinels;
//                                                      addr: a spectator's address (8+id), our relays only (FRONTEND
//                                                      §3.11); reason: why a refusal (RELAY_REFUSE_*), our relays only
//   START    r->c  [u8 cap, u8 occupied, u64 seed]
//   ACTIVATE_REQ c->r  []                              a controller wants a stream (lobby only)
//   WHERE    r->c  [u32 req]                           freeze and answer HERE
//   HERE     c->r  [u32 req, u64 tick]
//   ACTIVATE r->c  [u8 slot, u8 mine, u64 T]           slot = SLOT_REFUSED releases the freeze
//   LEAVE, PING c->r  []
//   BOUNDARY c->r  [u64 tick, opaque...]               r->listener: [u32 log_idx, u8 nadmit, boundary..., nadmit x (u8 slot, u64 T)]
//   LOGREQ   c->r  [u32 idx]
//   LOG      r->c  [u32 idx, retained DATA payload]
//   SEAT     c->r  [u8 slot]                           a listener takes the lane its room agreed on (§3.11);
//                                                      answered with JOINED [slot, 1, cap, addr] or a refusal
//   ECHO     c->r  [u32 token, u16 rtt_ms, u8 n, n x (u8 slot, u16 ms)] (padded to RELAY_ECHO_MIN bytes)
//            r->c  [u32 token, u8 ip[4], u16 port, u8 n, n x (u8 slot, u8 ip[4], u16 port)]
//                                                      our relays only: the round trip to the relay (the token comes
//                                                      back; rtt_ms is the client's last measure, RELAY_RTT_NONE none),
//                                                      the client's address as the relay sees it, and in a room the
//                                                      embedded relay hosts with 3 or more players, the other joiners'
//                                                      addresses (their direct probes, below); the c->r entries are
//                                                      what those probes measured (RELAY_RTT_NONE: no reply).
//                                                      A relay without peers answers n = 0 and never longer than the ECHO.
//   (16 was PORTTEST, "test my port", which only the standalone relay answered: removed 2026-12-26, never sent.)
// Direct probes (no envelope; between the members of a room, never through a relay): RELAY_DPROBE_MAGIC
//   [u32 magic, u8 kind (0 ask, 1 answer), u8 from_slot, u16 0, u32 token]: the answer echoes the token.
//
// Our relays (hostrelay.h, FRONTEND §3.11) also route DATA with dest RELAY_SPEC_BASE + id to the member
// holding that spectator address. slosh's relay drops both SEAT and that DATA (additive to version 3).
//
// Size limits the relay imposes: it reads datagrams into a 524-byte buffer (MaxPacket = 12 + 512),
// so a client's datagram must be <= RELAY_MAX_PACKET or it is silently truncated. The relay's own
// LOG and BOUNDARY replies can exceed that by a few bytes, so a client's receive buffer is
// RELAY_RX_BUFFER.
#pragma once
#include "ss_base.h"

#define RELAY_MAGIC 0x4C524C53u // "SLRL"
#define RELAY_PROTO_VER 3
#define RELAY_HDR_SIZE 12
#define RELAY_MAX_PAYLOAD 512
#define RELAY_MAX_PACKET (RELAY_HDR_SIZE + RELAY_MAX_PAYLOAD)
#define RELAY_RX_BUFFER 2048
#define RELAY_DEFAULT_PORT "43434"      // UDP (HOSTRELAY_DEFAULT_PORT)

enum {
    RELAY_DATA = 0,
    RELAY_CREATE = 1,
    RELAY_JOIN = 2,
    RELAY_JOINED = 3,
    RELAY_START = 4,
    RELAY_ACTIVATE_REQ = 5,
    RELAY_WHERE = 6,
    RELAY_HERE = 7,
    RELAY_ACTIVATE = 8,
    RELAY_LEAVE = 9,
    RELAY_PING = 10,
    RELAY_BOUNDARY = 11,
    RELAY_LOG = 12,
    RELAY_LOGREQ = 13,
    RELAY_SEAT = 14,
    RELAY_ECHO = 15,
};

#define RELAY_RTT_NONE 0xFFFFu          // an ECHO's rtt_ms / a link's ms: not measured (or no reply)
#define RELAY_ECHO_MIN 12               // an ECHO's payload is padded to this (its answer is no longer)
#define RELAY_DPROBE_MAGIC 0x50444D53u  // "SMDP": a direct probe between two members
#define RELAY_DPROBE_SIZE 12

// Why a JOINED refuses (its fifth byte; a relay that sends three bytes: RELAY_REFUSE_UNKNOWN). The password and the
// kick are the embedded relay's (hostrelay.h); the reason byte is additive to version 3.
enum {
    RELAY_REFUSE_UNKNOWN = 0,
    RELAY_REFUSE_NO_ROOM = 1,     // no room with that code
    RELAY_REFUSE_FULL = 2,        // no lane or spectator address left
    RELAY_REFUSE_PASSWORD = 3,    // the room has a password and the JOIN's was not it
    RELAY_REFUSE_KICKED = 4,      // the host removed this client from the room
    RELAY_REFUSE_SERVER_FULL = 5, // the relay's room table is full
};
#define RELAY_PASSWORD_MAX 32

#define RELAY_SLOT_REFUSED 0xFFu
#define RELAY_SLOT_LISTENER 0xFEu
#define RELAY_DEST_LOG 0xFFu // DATA the relay retains for late joiners instead of routing
#define RELAY_MAX_SLOTS 8
#define RELAY_SPEC_BASE 8   // spectator addresses: DATA dest 8..15 (our relay)

typedef struct RelayHdr {
    u8 kind;
    u8 dest;
    u32 room;
    const u8 *payload;
    u32 payload_len;
} RelayHdr;

// Envelope. pack returns RELAY_HDR_SIZE (payload goes at buf + RELAY_HDR_SIZE), or 0 if it won't fit.
u32 relay_pack(u8 *buf, u32 cap, u8 kind, u8 dest, u32 room);
// Rejects wrong magic, wrong version, short, and nonzero reserved flags.
bool relay_unpack(const u8 *buf, u32 len, RelayHdr *out);
// A whole datagram: envelope + payload. Returns the total length, 0 if it won't fit or is too big
// for the relay's receive buffer.
u32 relay_wrap(u8 *buf, u32 cap, u8 kind, u8 dest, u32 room, const u8 *payload, u32 len);

// Room codes: 7 characters of base32 without 0/O/1/I/L, URL- and shell-safe, readable over voice.
#define RELAY_CODE_LEN 7
void relay_code_encode(u32 room, char out[RELAY_CODE_LEN + 1]);
bool relay_code_decode(const char *in, u32 *out); // case-insensitive; false on bad length or char

// Control payload parsers (false on a short payload).
typedef struct RelayJoined { u8 base, n, cap, addr, reason; } RelayJoined;   // addr 0: none (an older relay); reason: RELAY_REFUSE_*
typedef struct RelayStart { u8 cap, occupied; u64 seed; } RelayStart;
typedef struct RelayActivate { u8 slot; bool mine; u64 at; } RelayActivate;
bool relay_parse_joined(const RelayHdr *h, RelayJoined *out);
bool relay_parse_start(const RelayHdr *h, RelayStart *out);
bool relay_parse_where(const RelayHdr *h, u32 *req);
bool relay_parse_activate(const RelayHdr *h, RelayActivate *out);
// An ECHO's answer (r->c): the client's address as the relay sees it (network order) and the room's other joiners.
typedef struct RelayEcho {
    u32 token;
    u32 ip;
    u16 port;
    u8 n;
    struct { u8 slot; u32 ip; u16 port; } peer[RELAY_MAX_SLOTS];
} RelayEcho;
bool relay_parse_echo(const RelayHdr *h, RelayEcho *out);
// An address as an ECHO carries it (6 bytes at p): ip and port in network order.
void relay_put_addr(u8 *p, u32 ip, u16 port);
