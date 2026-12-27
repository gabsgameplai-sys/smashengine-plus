// relay_client.h — the client side of slosh's relay (RELAY.md §3.2, §6.5; slosh main.c np_lobby_*).
//
//   host:   CREATE [streams, cap, wait] ─▶ relay     allocates a room, host = slot 0
//           ◀─ JOINED [base, n, cap]  (envelope room = the code)
//   friend: JOIN(code) [streams] ──────▶ relay
//           ◀─ JOINED
//   all:    ◀─ START [cap, occupied, seed]   once `wait` clients are in
//
// Everything is UDP, so every request is re-sent until answered (the relay's handlers are
// idempotent for exactly this reason). "Host" is slot 0 and nothing more; there is no authority.
//
// The client owns no clock: callers pass monotonic milliseconds, so the lobby is testable and the
// browser build's rAF loop drives it the same way as a native one.
#pragma once
#include "netsock.h"
#include "relay_wire.h"

typedef enum RelayClientState {
    RC_IDLE,
    RC_JOINING, // CREATE/JOIN sent, waiting for JOINED
    RC_SEATED,  // JOINED, waiting for START
    RC_STARTED, // START received: session_create may run
    RC_LISTENER, // joined a room already playing: a member with no stream (late join), DATA only to/from its address
    RC_REFUSED,  // unknown room, full, a wrong password, the server's room table is full, or kicked (refuse_reason)
} RelayClientState;

// A direct link to another joiner of the room (the embedded relay lists them in its ECHO answers; relay_wire.h):
// probed, never used for the room's traffic. It measures whether direct links would beat the host leg
// (research/ui/netplay_hosting_plan.md phase 5, "measure first").
typedef struct RelayLink {
    bool on;
    u32 ip;           // network order, as the host's relay sees that joiner
    u16 port;
    u16 rtt_ms;       // smoothed, RELAY_RTT_NONE before its first answer
    bool answered;
    u64 first_ms, next_ms;
} RelayLink;
#define RELAY_LINK_GIVE_UP_MS 2000u   // a link probed this long without an answer reports "no reply"

typedef struct RelayClient {
    NetSock *sock;
    RelayClientState state;
    bool create;
    u8 streams, cap, wait;
    u32 room;
    char password[RELAY_PASSWORD_MAX + 1]; // sent with CREATE (sets it on a standalone relay) and JOIN; "" for none
    u8 refuse_reason;                      // RELAY_REFUSE_* once RC_REFUSED
    RelayJoined joined;
    RelayStart start;
    u64 next_send_ms;

    // stream admission (RELAY §6.3b): the relay's WHERE freezes this peer until ACTIVATE
    bool frozen;
    u32 where_req;
    u64 here_tick;
    bool here_set;

    // A listener taking a lane (FRONTEND §3.11): SEAT is re-sent until the relay's JOINED names it (the
    // state becomes RC_STARTED, joined.base the lane) or refuses it (seat_refused).
    bool seating;
    u8 seat_slot;
    bool seat_refused;

    // ECHO (relay_wire.h): the round trip to the relay (rtt_ms, smoothed; RELAY_RTT_NONE until the first answer and on a
    // relay that does not answer), this client's address as the relay sees it (seen_*, network order), the links.
    u64 now_ms;
    u64 echo_next_ms, echo_first_ms;
    bool echo_heard;
    u16 rtt_ms;
    u32 seen_ip;
    u16 seen_port;
    RelayLink link[RELAY_MAX_SLOTS];

    void *user;
    void (*on_data)(void *user, u8 dest, const u8 *payload, u32 len);
    void (*on_where)(void *user, u32 req); // freeze now; answer with relay_client_here
    void (*on_activate)(void *user, const RelayActivate *a);
    void (*on_boundary)(void *user, const u8 *payload, u32 len);
    void (*on_log)(void *user, u32 idx, const u8 *payload, u32 len);

    u64 st_rx, st_tx, st_bad, st_oversize;
} RelayClient;

void relay_client_init(RelayClient *rc, NetSock *sock);
// streams: pads this machine brings. cap: room lanes (1..8). wait: clients that start the room.
void relay_client_create(RelayClient *rc, u8 streams, u8 cap, u8 wait);
void relay_client_join(RelayClient *rc, u32 room, u8 streams); // room 0: a host relay's only room
// The room password for the next CREATE / JOIN (NULL or "": none; longer than RELAY_PASSWORD_MAX is cut).
void relay_client_set_password(RelayClient *rc, const char *password);
// Plain words for a refusal's reason.
const char *relay_refuse_text(u8 reason);
// Read every waiting datagram and run the resend/keepalive schedule.
void relay_client_poll(RelayClient *rc, u64 now_ms);
// Wrap `payload` in a DATA envelope to slot `dest` (RELAY_DEST_LOG = retain for late joiners).
// False if it can't go (not seated, or larger than the relay accepts).
bool relay_client_send_data(RelayClient *rc, u8 dest, const u8 *payload, u32 len);
void relay_client_boundary(RelayClient *rc, const u8 *payload, u32 len); // payload starts with u64 tick
void relay_client_logreq(RelayClient *rc, u32 idx);
void relay_client_leave(RelayClient *rc);
// A listener asks for lane `slot` (its room's seat, FRONTEND §3.11): SEAT until answered.
void relay_client_seat(RelayClient *rc, u8 slot);
// The round trip to the relay in ms (RELAY_RTT_NONE: not measured).
static inline u16 relay_client_rtt(const RelayClient *rc) { return rc->rtt_ms; }
// A direct link's round trip to the joiner in `slot`: its ms, RELAY_RTT_NONE when probed past RELAY_LINK_GIVE_UP_MS
// without an answer (*known false while it is still trying, or not probed at all).
u16 relay_client_link_ms(const RelayClient *rc, u8 slot, bool *known);
// This client's spectator address (8+id), 0 if it has none (seated at START, or an older relay).
static inline u8 relay_client_addr(const RelayClient *rc) { return rc->joined.addr; }
