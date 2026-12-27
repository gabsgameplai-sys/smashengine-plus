// hostrelay.h — the room inside the host's app (research/ui/netplay_hosting_plan.md, phase 1): the "relay" in this
// layer's file names is this embedded room server, the only one the project ships (rooms are peer to peer: no server).
//
// A host starting a room runs this on a UDP port and joins it over loopback like any other client
// (relay_client.h aimed at 127.0.0.1). Joiners dial the host's address the same way. It speaks the
// standalone relay's protocol it was ported from (slosh's Go relay with this project's additions, not in
// this repo; relay_wire.h) and routes the same way (the relay/<file>.go names are that relay's):
//   - rooms with codes, CREATE / JOIN / START, slot runs for couch clients (relay/main.go);
//   - the stream-admission exchange ACTIVATE_REQ / WHERE / HERE / ACTIVATE and its deadline;
//   - listeners, spectator addresses, SEAT, the boundary and the retained log (relay/catchup.go);
//   - the CREATE rate and the room-table cap (relay/limit.go).
//
// It never parses a DATA payload: routing reads the 12-byte envelope and nothing else (relay/main.go
// header), so it has no contact with the sim and cannot desync anybody.
//
// ECHO (relay_wire.h): a client's round trip and its address as seen here; a 3-4 player room's joiners also hear
// each other's addresses, to measure direct links (never used for the room's traffic).
//
// Two additions over the standalone relay's v3 protocol:
//   - a room password (optional, off by default): CREATE [streams, cap, wait, pwlen, pw...] can set it,
//     JOIN [streams, pwlen, pw...] must match it. Here the host's config sets it
//     (a CREATE's own password applies when the config has none).
//   - refusals say why: JOINED [SLOT_REFUSED, 0, cap, addr, reason] (RELAY_REFUSE_*), and a kicked
//     member hears it on its next datagram. Clients that read three bytes are unaffected.
// A JOIN for room code 0 joins the relay's only room (a host relay has one), so a joiner can dial
// the address alone.
//
// Threads: hostrelay_start runs it on a thread of its own (never the sim's); every public call is
// safe from any thread. With cfg.manual the caller drives it instead (hostrelay_service: tests).
#pragma once
#include "relay_wire.h"

#define HOSTRELAY_DEFAULT_PORT 43434
#define HOSTRELAY_PASSWORD_MAX RELAY_PASSWORD_MAX

typedef struct HostRelayConfig {
    const char *bind_ip;   // NULL or "": every interface
    u16 port;              // 0: HOSTRELAY_DEFAULT_PORT
    u16 port_tries;        // ports tried upward from `port` when it is taken (0: 16; 1: that port only)
    const char *password;  // NULL or "": none
    u8 max_rooms;          // 0: 1 (one room per host app)
    u8 max_specs;          // spectators a room admits (0: 8, the spectator addresses there are); more are refused FULL
    bool manual;           // no thread: the caller calls hostrelay_service
    bool quiet;            // no log lines on stderr
    // Tunables, 0 = the standalone relay's defaults (relay/main.go, catchup.go): tests shrink them.
    u32 sweep_ms, act_deadline_ms, idle_ms;
    u32 log_cap, log_byte_cap, log_byte_cap_total;
    u32 create_burst;            // CREATEs a source may send at once (default 4)
    u32 create_per_ksec;         // and the refill, per 1000 s (default 200: one every 5 s)
} HostRelayConfig;

typedef struct HostRelay HostRelay;

// Open the socket (trying ports upward from cfg->port) and, unless cfg->manual, start the thread.
// NULL with a message in err when no port could be bound.
HostRelay *hostrelay_start(const HostRelayConfig *cfg, char *err, size_t errlen);
void hostrelay_stop(HostRelay *hr); // stops the thread, closes the socket, frees everything
u16 hostrelay_port(const HostRelay *hr);
// Manual mode: read what is waiting (up to wait_ms for the first datagram), dispatch it, and sweep
// when due. now_ms is the caller's monotonic clock, so a test can step time.
void hostrelay_service(HostRelay *hr, u64 now_ms, u32 wait_ms);

// The room's password for joins from now on ("" or NULL: none). Members already in stay.
void hostrelay_set_password(HostRelay *hr, const char *password);

// Remove the member holding `slot` (a lane 0..7, or a spectator address 8..15) from its room: its
// slots are freed, its datagrams are dropped from then on, and it is answered with a refusal
// (RELAY_REFUSE_KICKED) so its client can say so. The others notice its silence as they would a
// player who vanished. room 0: the only room. False when nobody holds that slot.
bool hostrelay_kick(HostRelay *hr, u32 room, u8 slot);

// Start a room that is still gathering with the clients it has (its START goes out as when the last expected client
// joins; the lanes stay the room's cap, so a later joiner watches and can take a free seat). room 0: the only room.
// False when there is no such room, it has started already, or fewer than 2 clients are in.
bool hostrelay_start_room(HostRelay *hr, u32 room);

// A copy of the rooms for a host's room screen.
typedef struct HostRelayMember {
    u8 base, n;        // its run at JOIN (base RELAY_SLOT_LISTENER for a spectator)
    u8 mask;           // every lane it holds
    u8 addr;           // its spectator address, 0 if none
    bool listener;
    u64 last_ms;       // when it last sent anything
    char ip[16];       // its address as seen here (dotted IPv4), and port
    u16 port;
    // From its ECHOs (relay_wire.h): its round trip to this relay (RELAY_RTT_NONE: none yet; the host leg), and, in a
    // room of 3 or more players, what its direct probes to the other joiners measured (bit s of `links`: slot s
    // reported; link_ms[s] RELAY_RTT_NONE: no reply).
    u16 rtt_ms;
    u8 links;
    u16 link_ms[RELAY_MAX_SLOTS];
} HostRelayMember;
typedef struct HostRelayRoom {
    u32 code;
    u8 cap, wait, clients;
    bool started, has_password;
    u8 nmembers;
    HostRelayMember members[16];
} HostRelayRoom;
// Fills up to `max` rooms; returns how many there are.
u32 hostrelay_rooms(HostRelay *hr, HostRelayRoom *out, u32 max);

// Totals since start (log retention bytes, datagrams).
typedef struct HostRelayStats { u64 rx, tx, dropped; u32 rooms, log_bytes; } HostRelayStats;
HostRelayStats hostrelay_stats(HostRelay *hr);
