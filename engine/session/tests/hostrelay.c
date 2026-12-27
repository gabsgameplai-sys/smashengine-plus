// hostrelay.c — the embedded relay (engine/session/hostrelay.h) over real loopback sockets.
//
// The standalone relay's server, catch-up and spectator cases (ported from its relay/server_test.go, catchup_test.go,
// spectate_test.go; that relay is not in this repo), each run against hostrelay in manual mode: the test owns the clock, so the deadline
// and sweep cases step time instead of sleeping. Then what the embedded relay adds: the room password,
// the kick, joining by address alone, the port fallback, and the relay client (relay_client.h) against
// the threaded relay.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "../hostrelay.h"
#include "../netsock.h"
#include "../relay_client.h"
#include "../relay_wire.h"

static int fails;
static const char *cur;
static void check(const char *what, bool ok) {
    if (!ok) {
        printf("hostrelay: %-28s %s FAIL\n", cur, what);
        fails++;
    }
}

static void sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

// ---- a relay under test, and its clients --------------------------------------------------------------

static HostRelay *hr;
static u64 T; // the relay's clock (manual mode)
static char port_str[8];

static void start_with(HostRelayConfig c) {
    char err[128];
    c.manual = true;
    c.quiet = !getenv("HR_VERBOSE");
    c.port = 47300; // (well clear of 26760-26762)
    c.port_tries = 200;
    if (!c.max_rooms) c.max_rooms = 8; // the standalone relay's cases make several rooms
    hr = hostrelay_start(&c, err, sizeof err);
    if (!hr) {
        printf("hostrelay: cannot start: %s\n", err);
        exit(1);
    }
    snprintf(port_str, sizeof port_str, "%u", (unsigned)hostrelay_port(hr));
    T = 1000;
}
static void start(void) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    start_with(c);
}
static void stop(void) {
    hostrelay_stop(hr);
    hr = NULL;
}

#define MAX_CLIENTS 24
typedef struct Cli { NetSock s; bool open; } Cli;
static Cli clis[MAX_CLIENTS];
static int ncli;

static Cli *client(void) {
    Cli *c = &clis[ncli++];
    if (!netsock_open_relay(&c->s, "127.0.0.1", port_str)) {
        printf("hostrelay: client socket failed\n");
        exit(1);
    }
    c->open = true;
    return c;
}
static void close_clients(void) {
    for (int i = 0; i < ncli; i++)
        if (clis[i].open) netsock_close(&clis[i].s);
    ncli = 0;
}

static void pump(void) { hostrelay_service(hr, T, 0); }

static void send_msg(Cli *c, u8 kind, u8 dest, u32 room, const u8 *p, u32 n) {
    u8 buf[RELAY_MAX_PACKET];
    u32 len = relay_wrap(buf, sizeof buf, kind, dest, room, p, n);
    u64 rx = hostrelay_stats(hr).rx;
    netsock_send(&c->s, buf, len);
    // Until the relay has read it: loopback delivery is not always immediate, and a case that steps the
    // clock next must not let a sweep overtake its own datagram.
    for (int t = 0; t < 500; t++) {
        pump();
        if (hostrelay_stats(hr).rx > rx) return;
        sleep_ms(1);
    }
    check("the relay never read a datagram", false);
}

typedef struct Msg { RelayHdr h; u8 raw[RELAY_RX_BUFFER]; u32 len; } Msg;

// One datagram within `ms`, or false ("nothing arrives" is a result several cases assert).
static bool recv_within(Cli *c, Msg *m, int ms) {
    for (int t = 0; t <= ms; t++) {
        pump();
        s32 n = netsock_recv(&c->s, m->raw, sizeof m->raw);
        if (n >= 0) {
            m->len = (u32)n;
            if (!relay_unpack(m->raw, m->len, &m->h)) {
                check("the relay sent a malformed envelope", false);
                return false;
            }
            return true;
        }
        sleep_ms(1);
    }
    return false;
}
static bool recv_any(Cli *c, Msg *m) { return recv_within(c, m, 300); }
static bool quiet(Cli *c) {
    Msg m;
    return !recv_within(c, &m, 60);
}

// Drains until the wanted kind arrives (recvKind).
static bool recv_kind(Cli *c, u8 kind, Msg *m) {
    for (int i = 0; i < 8; i++) {
        if (!recv_any(c, m)) break;
        if (m->h.kind == kind) return true;
    }
    char w[64];
    snprintf(w, sizeof w, "never received kind %d", kind);
    check(w, false);
    memset(m, 0, sizeof *m);
    static const u8 zero[16];
    m->h.payload = zero;
    return false;
}
static const u8 *P(const Msg *m) { return m->h.payload; }

// seat: a room of 4 lanes waiting for 2 clients, with two members.
static u32 seat(Cli **a, Cli **b) {
    Msg m;
    *a = client();
    send_msg(*a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(*a, RELAY_JOINED, &m);
    check("creator got base 0, n 1, cap 4", P(&m)[0] == 0 && P(&m)[1] == 1 && P(&m)[2] == 4);
    u32 room = m.h.room;
    *b = client();
    send_msg(*b, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(*b, RELAY_JOINED, &m);
    check("joiner got slot 1", P(&m)[0] == 1);
    return room;
}
static u32 seat_started(Cli **a, Cli **b) {
    Msg m;
    u32 room = seat(a, b);
    recv_kind(*a, RELAY_START, &m);
    recv_kind(*b, RELAY_START, &m);
    return room;
}

static void here(Cli *c, u32 room, u32 req, u64 tick) {
    u8 p[12];
    ss_w32(p, req);
    ss_w64(p + 4, tick);
    send_msg(c, RELAY_HERE, 0, room, p, 12);
}

#define CASE(name) static void name(void)
#define RUN(name)                                                                                                                \
    do {                                                                                                                         \
        cur = #name;                                                                                                             \
        int before = fails;                                                                                                      \
        name();                                                                                                                  \
        close_clients();                                                                                                         \
        if (hr) stop();                                                                                                          \
        printf("hostrelay: %-40s %s\n", #name, fails == before ? "ok" : "FAIL");                                                \
    } while (0)

// ---- relay/server_test.go -----------------------------------------------------------------------------

CASE(start_agrees_on_seed) {
    start();
    Cli *a, *b;
    Msg ma, mb;
    seat(&a, &b);
    recv_kind(a, RELAY_START, &ma);
    recv_kind(b, RELAY_START, &mb);
    check("START is 10 bytes", ma.h.payload_len >= 10 && mb.h.payload_len >= 10);
    check("lanes agree (4)", P(&ma)[0] == 4 && P(&mb)[0] == 4);
    check("streams agree (2)", P(&ma)[1] == 2 && P(&mb)[1] == 2);
    check("seeds agree and are not zero", ss_r64(P(&ma) + 2) == ss_r64(P(&mb) + 2) && ss_r64(P(&ma) + 2) != 0);
}

CASE(data_routes_verbatim) {
    start();
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    static const char payload[] = "an opaque net.c packet, never parsed here";
    send_msg(a, RELAY_DATA, 1, room, (const u8 *)payload, sizeof payload);
    check("slot 1 received", recv_any(b, &m));
    check("DATA, byte for byte", m.h.kind == RELAY_DATA && m.h.payload_len == sizeof payload && !memcmp(P(&m), payload, sizeof payload));
}

CASE(stranger_cannot_inject) {
    start();
    Cli *a, *b;
    u32 room = seat_started(&a, &b);
    Cli *s = client();
    send_msg(s, RELAY_DATA, 1, room, (const u8 *)"injected", 8);
    check("a non-member's DATA was not routed", quiet(b));
}

CASE(dials_are_idempotent) {
    start();
    Msg m1, m2;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m1);
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m2);
    check("a re-sent CREATE re-answers the same room", m1.h.room == m2.h.room && P(&m1)[0] == P(&m2)[0]);
    u32 room = m1.h.room;
    Cli *b = client();
    send_msg(b, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m1);
    send_msg(b, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m2);
    check("a re-sent JOIN keeps its slot", P(&m1)[0] == P(&m2)[0]);
}

CASE(unknown_room_is_refused) {
    start();
    Msg m;
    Cli *c = client();
    send_msg(c, RELAY_JOIN, 0, 0x12345678u, NULL, 0);
    recv_kind(c, RELAY_JOINED, &m);
    check("a refusal, saying no such room", P(&m)[0] == RELAY_SLOT_REFUSED && m.h.payload_len >= 5 && P(&m)[4] == RELAY_REFUSE_NO_ROOM);
}

CASE(join_after_start_spectates) {
    start();
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    Cli *late = client();
    send_msg(late, RELAY_JOIN, 0, room, NULL, 0);
    recv_kind(late, RELAY_JOINED, &m);
    check("the listener sentinel, no streams, the room's cap", P(&m)[0] == RELAY_SLOT_LISTENER && P(&m)[1] == 0 && P(&m)[2] == 4);
}

CASE(leave_frees_the_room) {
    start();
    Msg m;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m);
    u32 room = m.h.room;
    send_msg(a, RELAY_LEAVE, 0, room, NULL, 0);
    Cli *b = client();
    send_msg(b, RELAY_JOIN, 0, room, NULL, 0);
    recv_kind(b, RELAY_JOINED, &m);
    check("the emptied room is gone", P(&m)[0] == RELAY_SLOT_REFUSED);
}

CASE(couch_client_gets_a_run) {
    start();
    Msg m;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 2, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m);
    check("couch client base 0, n 2", P(&m)[0] == 0 && P(&m)[1] == 2);
    Cli *b = client();
    send_msg(b, RELAY_JOIN, 0, m.h.room, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m);
    check("joiner base 2, n 1", P(&m)[0] == 2 && P(&m)[1] == 1);
    recv_kind(a, RELAY_START, &m);
    check("START: 4 lanes, 3 streams", P(&m)[0] == 4 && P(&m)[1] == 3);
}

CASE(activate_names_one_tick) {
    start();
    Cli *a, *b;
    Msg wa, wb, ha, hb;
    u32 room = seat_started(&a, &b);
    send_msg(a, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    recv_kind(a, RELAY_WHERE, &wa);
    recv_kind(b, RELAY_WHERE, &wb);
    u32 req = ss_r32(P(&wa));
    check("one request", req == ss_r32(P(&wb)));
    here(a, room, req, 100);
    here(b, room, req, 137);
    recv_kind(a, RELAY_ACTIVATE, &ha);
    recv_kind(b, RELAY_ACTIVATE, &hb);
    check("both: slot 2 at 137 + margin", P(&ha)[0] == 2 && P(&hb)[0] == 2 && ss_r64(P(&ha) + 2) == 145 && ss_r64(P(&hb) + 2) == 145);
    check("mine only for the requester", P(&ha)[1] == 1 && P(&hb)[1] == 0);
}

CASE(here_reanswered_after_decision) {
    start();
    Cli *a, *b;
    Msg w, m;
    u32 room = seat_started(&a, &b);
    send_msg(a, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    recv_kind(a, RELAY_WHERE, &w);
    recv_kind(b, RELAY_WHERE, &m);
    u32 req = ss_r32(P(&w));
    here(a, room, req, 50);
    here(b, room, req, 50);
    recv_kind(a, RELAY_ACTIVATE, &m);
    recv_kind(b, RELAY_ACTIVATE, &m);
    here(b, room, req, 50);
    recv_kind(b, RELAY_ACTIVATE, &m);
    check("the re-answer names the same tick", ss_r64(P(&m) + 2) == 58);
}

CASE(activate_refused_when_full) {
    start();
    Msg m;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 2, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m);
    u32 room = m.h.room;
    Cli *b = client();
    send_msg(b, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m);
    recv_kind(a, RELAY_START, &m);
    recv_kind(b, RELAY_START, &m);
    send_msg(a, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    recv_kind(a, RELAY_ACTIVATE, &m);
    check("no free lane: a refusal", P(&m)[0] == RELAY_SLOT_REFUSED);
}

CASE(create_rate_limited) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.create_burst = 2;
    c.create_per_ksec = 1;
    start_with(c);
    Msg m;
    for (int i = 0; i < 2; i++) {
        Cli *x = client();
        send_msg(x, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
        recv_kind(x, RELAY_JOINED, &m);
        check("a fresh room", P(&m)[0] == 0);
    }
    Cli *third = client();
    send_msg(third, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    check("the third CREATE is dropped, not answered", quiet(third));
}

CASE(create_rate_spares_the_resend) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.create_burst = 1;
    c.create_per_ksec = 1;
    start_with(c);
    Msg m1, m2;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m1);
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m2);
    check("a member's re-sent CREATE is not throttled", m1.h.room == m2.h.room && P(&m2)[0] != RELAY_SLOT_REFUSED);
}

CASE(room_cap_refuses_create) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.max_rooms = 1; // a host app's: one room
    start_with(c);
    Msg m;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m);
    Cli *b = client();
    send_msg(b, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(b, RELAY_JOINED, &m);
    check("a second room is refused (server full)", P(&m)[0] == RELAY_SLOT_REFUSED && P(&m)[4] == RELAY_REFUSE_SERVER_FULL);
}

static HostRelayConfig fast_deadline(void) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.sweep_ms = 30;
    c.act_deadline_ms = 60;
    return c;
}

CASE(activation_forced_when_member_drops) {
    start_with(fast_deadline());
    Cli *a, *b;
    Msg w, ha, hb;
    u32 room = seat_started(&a, &b);
    send_msg(a, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    recv_kind(a, RELAY_WHERE, &w);
    recv_kind(b, RELAY_WHERE, &hb);
    here(a, room, ss_r32(P(&w)), 200);
    check("nothing decided before the deadline", quiet(a));
    T += 100;
    recv_kind(a, RELAY_ACTIVATE, &ha);
    recv_kind(b, RELAY_ACTIVATE, &hb);
    check("both told slot 2 at the claimer's tick + margin",
          P(&ha)[0] == 2 && P(&hb)[0] == 2 && ss_r64(P(&ha) + 2) == 208 && ss_r64(P(&hb) + 2) == 208);
}

CASE(activation_abandoned_when_claimer_drops) {
    start_with(fast_deadline());
    Cli *a, *b;
    Msg w, m;
    u32 room = seat_started(&a, &b);
    send_msg(a, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    recv_kind(a, RELAY_WHERE, &w);
    recv_kind(b, RELAY_WHERE, &m);
    u32 req = ss_r32(P(&w));
    here(b, room, req, 90);
    T += 100;
    recv_kind(b, RELAY_ACTIVATE, &m);
    check("the survivor gets a refusal", P(&m)[0] == RELAY_SLOT_REFUSED);
    send_msg(b, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    recv_kind(b, RELAY_WHERE, &w);
    u32 req2 = ss_r32(P(&w));
    check("a fresh claim is a new exchange", req2 != req);
    here(b, room, req2, 90);
    T += 100;
    recv_kind(b, RELAY_ACTIVATE, &m);
    check("the lane was not consumed (slot 2)", P(&m)[0] == 2);
}

CASE(idle_room_is_collected) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.sweep_ms = 10;
    c.idle_ms = 500;
    start_with(c);
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    T += 1000;
    pump();
    Cli *x = client();
    send_msg(x, RELAY_JOIN, 0, room, NULL, 0);
    recv_kind(x, RELAY_JOINED, &m);
    check("a room nobody touched is gone", P(&m)[0] == RELAY_SLOT_REFUSED);
}

// ---- relay/catchup_test.go ----------------------------------------------------------------------------

static void boundary(u8 out[37], u64 tick, u8 fill) {
    ss_w64(out, tick);
    memset(out + 8, fill, 29);
}

static Cli *spectator(u32 room) {
    Msg m;
    Cli *c = client();
    send_msg(c, RELAY_JOIN, 0, room, NULL, 0);
    recv_kind(c, RELAY_JOINED, &m);
    check("a listener seat", P(&m)[0] == RELAY_SLOT_LISTENER);
    return c;
}

CASE(boundary_newest_wins) {
    start();
    Cli *a, *b;
    Msg m;
    u8 d[37];
    u32 room = seat_started(&a, &b);
    boundary(d, 100, 0xAA), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    send_msg(b, RELAY_BOUNDARY, 0, room, d, 37);
    boundary(d, 300, 0xBB), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    boundary(d, 200, 0xCC), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    Cli *late = spectator(room);
    recv_kind(late, RELAY_BOUNDARY, &m);
    check("the newest boundary (300), body intact, no admissions",
          m.h.payload_len >= 42 && ss_r64(P(&m) + 5) == 300 && P(&m)[13] == 0xBB && P(&m)[4] == 0);
}

CASE(log_retained_and_served) {
    start();
    Cli *a, *b;
    Msg m;
    u8 d[37];
    u32 room = seat_started(&a, &b);
    boundary(d, 10, 0x11), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    for (int i = 0; i < 5; i++) send_msg(a, RELAY_DATA, RELAY_DEST_LOG, room, (const u8[]){ (u8)i, 0xF0, 0x0D }, 3);
    check("a log record is not routed to a member", quiet(b));
    Cli *late = spectator(room);
    recv_kind(late, RELAY_BOUNDARY, &m);
    u8 idx[4] = { 0 };
    send_msg(late, RELAY_LOGREQ, 0, room, idx, 4);
    for (int i = 0; i < 5; i++) {
        recv_kind(late, RELAY_LOG, &m);
        check("record by index, byte for byte",
              ss_r32(P(&m)) == (u32)i && m.h.payload_len == 7 && P(&m)[4] == (u8)i && P(&m)[5] == 0xF0 && P(&m)[6] == 0x0D);
    }
    send_msg(a, RELAY_DATA, RELAY_DEST_LOG, room, (const u8[]){ 0x99 }, 1);
    recv_kind(late, RELAY_LOG, &m);
    check("the caught-up listener is fed live", ss_r32(P(&m)) == 5 && P(&m)[4] == 0x99);
}

// A datagram as it comes: any length up to the receive buffer, the envelope's own (send_msg goes through relay_wrap, which
// refuses what is too long).
static void send_raw(Cli *c, const u8 *buf, u32 len) {
    u64 rx = hostrelay_stats(hr).rx;
    netsock_send(&c->s, buf, len);
    for (int t = 0; t < 500; t++) {
        pump();
        if (hostrelay_stats(hr).rx > rx) return;
        sleep_ms(1);
    }
    check("the relay never read a raw datagram", false);
}

// A log record longer than one LOG can carry back (RELAY_MAX_PAYLOAD) overran send_log's buffer when a listener asked for
// it. A datagram past RELAY_MAX_PACKET is dropped whole now, as the standalone relay reads no more.
CASE(oversize_datagram_dropped) {
    start();
    Cli *a, *b;
    Msg m;
    u8 d[37];
    u32 room = seat_started(&a, &b);
    boundary(d, 10, 0x11), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    static u8 big[RELAY_RX_BUFFER - 16];
    memset(big, 0xAB, sizeof big);
    relay_pack(big, sizeof big, RELAY_DATA, RELAY_DEST_LOG, room);
    const u64 dropped = hostrelay_stats(hr).dropped;
    send_raw(a, big, sizeof big);
    check("an oversize datagram is counted dropped", hostrelay_stats(hr).dropped == dropped + 1);
    relay_pack(big, sizeof big, RELAY_DATA, 1, room);
    send_raw(a, big, sizeof big);
    check("and not routed", quiet(b));
    send_msg(a, RELAY_DATA, RELAY_DEST_LOG, room, (const u8[]){ 0x42 }, 1);
    Cli *late = spectator(room);
    recv_kind(late, RELAY_BOUNDARY, &m);
    u8 idx[4] = { 0 };
    send_msg(late, RELAY_LOGREQ, 0, room, idx, 4);
    recv_kind(late, RELAY_LOG, &m);
    check("the log holds only the record that fits", ss_r32(P(&m)) == 0 && m.h.payload_len == 5 && P(&m)[4] == 0x42);
    check("and nothing after it", quiet(late));
}

// Garbage from members and strangers alike (random lengths and bytes, then valid envelopes with random kinds, slots,
// rooms and payloads): the relay keeps routing the room. With -fsanitize=address this is the parsers' memory check.
CASE(garbage_never_breaks_the_relay) {
    start();
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    Cli *late = spectator(room);
    Cli *stranger = client();
    Cli *who[4] = { a, b, late, stranger };
    u64 x = 0x9E3779B97F4A7C15ull;
    u8 buf[RELAY_RX_BUFFER];
    for (int i = 0; i < 3000; i++) {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        u32 len = (u32)(x % (i & 1 ? RELAY_MAX_PACKET + 64 : sizeof buf));
        for (u32 k = 0; k < len; k++) {
            x ^= x << 13, x ^= x >> 7, x ^= x << 17;
            buf[k] = (u8)(x >> 24);
        }
        if (i % 3 && len >= RELAY_HDR_SIZE) {   // an envelope the relay reads past: its kind, slot and room from the noise
            u8 kind = buf[0] % 16, dest = buf[1];
            relay_pack(buf, sizeof buf, kind == RELAY_CREATE || kind == RELAY_LEAVE ? RELAY_PING : kind, dest, buf[2] & 1 ? room : ss_r32(buf + 8));
        }
        Cli *c = who[x % 4];
        netsock_send(&c->s, buf, len);
        if (i % 16 == 0) pump();
    }
    for (int t = 0; t < 50; t++) pump(), sleep_ms(1);
    for (int i = 0; i < 4; i++)   // (drain what the garbage was answered with)
        while (recv_within(who[i], &m, 5)) {}
    // the room is still whole: a's DATA reaches b (b may have been seated elsewhere by a SEAT: it still holds a lane)
    send_msg(a, RELAY_DATA, 1, room, (const u8[]){ 7, 7, 7 }, 3);
    bool got = false;
    for (int i = 0; i < 8 && !got; i++)
        if (recv_any(b, &m)) got = m.h.kind == RELAY_DATA && m.h.payload_len == 3 && P(&m)[0] == 7;
    check("the room still routes after the garbage", got);
}

CASE(logreq_resumes_and_is_batched) {
    start();
    Cli *a, *b;
    Msg m;
    u8 d[37];
    u32 room = seat_started(&a, &b);
    boundary(d, 1, 0x22), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    for (int i = 0; i < 16 + 4; i++) send_msg(a, RELAY_DATA, RELAY_DEST_LOG, room, (const u8[]){ (u8)i }, 1);
    Cli *late = spectator(room);
    recv_kind(late, RELAY_BOUNDARY, &m);
    u8 idx[4];
    ss_w32(idx, 3);
    send_msg(late, RELAY_LOGREQ, 0, room, idx, 4);
    recv_kind(late, RELAY_LOG, &m);
    check("resumed at index 3", ss_r32(P(&m)) == 3);
    int got = 1;
    while (recv_within(late, &m, 60))
        if (m.h.kind == RELAY_LOG) got++;
    check("one batch of 16", got == 16);
}

CASE(log_retention_outruns_boundary) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.log_cap = 4;
    start_with(c);
    Cli *a, *b;
    Msg m;
    u8 d[37];
    u32 room = seat_started(&a, &b);
    boundary(d, 10, 0x33), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    for (int i = 0; i < 64; i++) send_msg(a, RELAY_DATA, RELAY_DEST_LOG, room, (const u8[]){ (u8)i }, 1);
    Cli *late = spectator(room);
    check("no boundary over a trimmed log", quiet(late));
    boundary(d, 900, 0x44), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    recv_kind(late, RELAY_BOUNDARY, &m);
    check("the next boundary reaches the waiting listener", ss_r64(P(&m) + 5) == 900);
}

CASE(spectator_seated_at_next_select) {
    start();
    Cli *a, *b;
    Msg m;
    u8 d[37];
    u32 room = seat_started(&a, &b);
    boundary(d, 50, 0x55), send_msg(a, RELAY_BOUNDARY, 0, room, d, 37);
    Cli *late = spectator(room);
    recv_kind(late, RELAY_BOUNDARY, &m);
    send_msg(late, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    Cli *all[3] = { a, b, late };
    for (int i = 0; i < 3; i++) {
        recv_kind(all[i], RELAY_WHERE, &m);
        here(all[i], room, ss_r32(P(&m)), 400);
    }
    recv_kind(late, RELAY_ACTIVATE, &m);
    check("seated as slot 2, mine, at 408", P(&m)[0] == 2 && P(&m)[1] == 1 && ss_r64(P(&m) + 2) == 408);
    send_msg(a, RELAY_DATA, 2, room, (const u8[]){ 0xAB }, 1);
    recv_kind(late, RELAY_DATA, &m);
    check("its lane's DATA reaches it", m.h.payload_len == 1 && P(&m)[0] == 0xAB);
    Cli *later = spectator(room);
    recv_kind(later, RELAY_BOUNDARY, &m);
    check("the next joiner hears the admission", P(&m)[4] == 1 && P(&m)[5 + 37] == 2 && ss_r64(P(&m) + 5 + 37 + 1) == 408);
}

// ---- relay/spectate_test.go ---------------------------------------------------------------------------

static u8 spectator_addr(Cli *c, u32 room) {
    Msg m;
    send_msg(c, RELAY_JOIN, 0, room, NULL, 0);
    recv_kind(c, RELAY_JOINED, &m);
    check("a listener seat with an address", P(&m)[0] == RELAY_SLOT_LISTENER && m.h.payload_len >= 4);
    return P(&m)[3];
}

CASE(spectator_gets_address_and_data) {
    start();
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    Cli *s1 = client(), *s2 = client();
    u8 a1 = spectator_addr(s1, room), a2 = spectator_addr(s2, room);
    check("addresses 8 and 9", a1 == RELAY_SPEC_BASE && a2 == RELAY_SPEC_BASE + 1);
    check("a re-sent JOIN keeps the address", spectator_addr(s1, room) == a1);
    while (recv_within(s1, &m, 20)) {} // (the re-sent JOIN's own replies)
    send_msg(a, RELAY_DATA, a2, room, (const u8[]){ 0xC0, 0xDE }, 2);
    recv_kind(s2, RELAY_DATA, &m);
    check("DATA to an address reaches it", m.h.payload_len == 2 && P(&m)[0] == 0xC0 && m.h.dest == a2);
    send_msg(s1, RELAY_DATA, 1, room, (const u8[]){ 0x51 }, 1);
    recv_kind(b, RELAY_DATA, &m);
    check("a spectator's DATA reaches a lane", P(&m)[0] == 0x51);
    send_msg(a, RELAY_DATA, RELAY_SPEC_BASE + 5, room, (const u8[]){ 1 }, 1);
    Cli *stranger = client();
    send_msg(stranger, RELAY_DATA, a1, room, (const u8[]){ 2 }, 1);
    bool got = false;
    while (recv_within(s1, &m, 60)) got |= m.h.kind == RELAY_DATA;
    check("nothing it was not sent", !got);
}

CASE(seat_routes_lane_keeps_address) {
    start();
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    Cli *late = client();
    u8 sa = spectator_addr(late, room);
    send_msg(late, RELAY_SEAT, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(late, RELAY_JOINED, &m);
    check("a taken lane is refused", P(&m)[0] == RELAY_SLOT_REFUSED);
    send_msg(late, RELAY_SEAT, 0, room, (const u8[]){ 4 }, 1);
    recv_kind(late, RELAY_JOINED, &m);
    check("a lane past the cap is refused", P(&m)[0] == RELAY_SLOT_REFUSED);
    send_msg(late, RELAY_SEAT, 0, room, (const u8[]){ 2 }, 1);
    recv_kind(late, RELAY_JOINED, &m);
    check("seated: [2 1 4 addr]", P(&m)[0] == 2 && P(&m)[1] == 1 && P(&m)[2] == 4 && P(&m)[3] == sa);
    send_msg(late, RELAY_SEAT, 0, room, (const u8[]){ 2 }, 1);
    recv_kind(late, RELAY_JOINED, &m);
    check("a re-sent SEAT is answered again", P(&m)[0] == 2);
    send_msg(a, RELAY_DATA, 2, room, (const u8[]){ 0xAA }, 1);
    recv_kind(late, RELAY_DATA, &m);
    check("its lane routes to it", P(&m)[0] == 0xAA);
    send_msg(a, RELAY_DATA, sa, room, (const u8[]){ 0xBB }, 1);
    recv_kind(late, RELAY_DATA, &m);
    check("and so does its address", P(&m)[0] == 0xBB);
    Cli *next = client();
    check("the next spectator gets another address", spectator_addr(next, room) != sa);
    send_msg(late, RELAY_LEAVE, 0, room, NULL, 0);
    Cli *again = client();
    check("after the leave its address is free again", spectator_addr(again, room) == sa);
}

CASE(ninth_spectator_refused) {
    start();
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    for (int i = 0; i < 8; i++) {
        Cli *c = client();
        check("addresses in order", spectator_addr(c, room) == RELAY_SPEC_BASE + i);
    }
    Cli *c = client();
    send_msg(c, RELAY_JOIN, 0, room, NULL, 0);
    recv_kind(c, RELAY_JOINED, &m);
    check("a ninth spectator is refused", P(&m)[0] == RELAY_SLOT_REFUSED);
}

CASE(collected_room_returns_log_budget) {
    start();
    Cli *a, *b;
    u8 rec[100];
    u32 room = seat_started(&a, &b);
    for (int i = 0; i < 10; i++) {
        memset(rec, i, sizeof rec);
        send_msg(a, RELAY_DATA, RELAY_DEST_LOG, room, rec, sizeof rec);
    }
    check("1000 bytes retained", hostrelay_stats(hr).log_bytes == 1000);
    send_msg(a, RELAY_LEAVE, 0, room, NULL, 0);
    send_msg(b, RELAY_LEAVE, 0, room, NULL, 0);
    check("the budget is returned with the room", hostrelay_stats(hr).log_bytes == 0 && hostrelay_stats(hr).rooms == 0);
}

// ---- the embedded relay's own ------------------------------------------------------------------------

static u32 put_pw(u8 *p, const char *pw) {
    p[0] = (u8)strlen(pw);
    memcpy(p + 1, pw, p[0]);
    return 1 + p[0];
}

CASE(password_gates_join) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.password = "hunter2";
    start_with(c);
    Msg m;
    u8 p[40];
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 3 }, 3);
    recv_kind(a, RELAY_JOINED, &m);
    u32 room = m.h.room;
    Cli *none = client();
    send_msg(none, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(none, RELAY_JOINED, &m);
    check("no password: refused, saying so", P(&m)[0] == RELAY_SLOT_REFUSED && P(&m)[4] == RELAY_REFUSE_PASSWORD);
    Cli *wrong = client();
    p[0] = 1;
    send_msg(wrong, RELAY_JOIN, 0, room, p, 1 + put_pw(p + 1, "hunter3"));
    recv_kind(wrong, RELAY_JOINED, &m);
    check("a wrong password: refused", P(&m)[0] == RELAY_SLOT_REFUSED && P(&m)[4] == RELAY_REFUSE_PASSWORD);
    Cli *right = client();
    send_msg(right, RELAY_JOIN, 0, room, p, 1 + put_pw(p + 1, "hunter2"));
    recv_kind(right, RELAY_JOINED, &m);
    check("the right password: seated", P(&m)[0] == 1);
    hostrelay_set_password(hr, NULL);
    send_msg(none, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(none, RELAY_JOINED, &m);
    check("password cleared: seated", P(&m)[0] == 2);
}

CASE(create_password_on_a_relay_without_one) {
    start();
    Msg m;
    u8 p[40] = { 1, 4, 2 };
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, p, 3 + put_pw(p + 3, "pw"));
    recv_kind(a, RELAY_JOINED, &m);
    u32 room = m.h.room;
    Cli *b = client();
    send_msg(b, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m);
    check("the CREATE's password applies", P(&m)[0] == RELAY_SLOT_REFUSED && P(&m)[4] == RELAY_REFUSE_PASSWORD);
    HostRelayRoom rooms[2];
    check("the room screen says it has one", hostrelay_rooms(hr, rooms, 2) == 1 && rooms[0].has_password);
}

CASE(join_by_address_alone) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.max_rooms = 1;
    start_with(c);
    Msg m;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 2 }, 3);
    recv_kind(a, RELAY_JOINED, &m);
    u32 room = m.h.room;
    Cli *b = client();
    send_msg(b, RELAY_JOIN, 0, 0, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m);
    check("room 0 joins the only room, and JOINED names its code", P(&m)[0] == 1 && m.h.room == room);
}

CASE(kick_removes_and_tells) {
    start();
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    Cli *s = spectator(room);
    check("kick of an empty slot is false", !hostrelay_kick(hr, room, 3));
    check("kick slot 1", hostrelay_kick(hr, 0, 1));
    recv_kind(b, RELAY_JOINED, &m);
    check("the kicked member hears why", P(&m)[0] == RELAY_SLOT_REFUSED && P(&m)[4] == RELAY_REFUSE_KICKED);
    send_msg(b, RELAY_DATA, 0, room, (const u8[]){ 0x77 }, 1);
    check("its DATA is dropped, and not answered again so soon", quiet(a) && quiet(b));
    T += 200;
    send_msg(b, RELAY_DATA, 0, room, (const u8[]){ 0x77 }, 1);
    recv_kind(b, RELAY_JOINED, &m);
    check("but answered with the kick again later", P(&m)[4] == RELAY_REFUSE_KICKED);
    send_msg(a, RELAY_DATA, 1, room, (const u8[]){ 0x78 }, 1);
    check("its lane no longer routes", quiet(b));
    send_msg(b, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m);
    check("it cannot come back", P(&m)[0] == RELAY_SLOT_REFUSED && P(&m)[4] == RELAY_REFUSE_KICKED);
    check("kick a spectator by its address", hostrelay_kick(hr, room, RELAY_SPEC_BASE));
    while (recv_within(s, &m, 30) && !(m.h.kind == RELAY_JOINED && P(&m)[0] == RELAY_SLOT_REFUSED)) {}
    check("the spectator hears it", m.h.kind == RELAY_JOINED && P(&m)[4] == RELAY_REFUSE_KICKED);
    HostRelayRoom rooms[1];
    check("one member left", hostrelay_rooms(hr, rooms, 1) == 1 && rooms[0].nmembers == 1 && rooms[0].clients == 1);
}

// The host's room screen (research/ui/netplay_hosting_plan.md phase 2): a spectator cap, and START before the room is full.
CASE(spectator_cap_refuses_more) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.max_specs = 1;
    start_with(c);
    Cli *a, *b;
    Msg m;
    u32 room = seat_started(&a, &b);
    spectator(room);
    Cli *s2 = client();
    send_msg(s2, RELAY_JOIN, 0, room, NULL, 0);
    recv_kind(s2, RELAY_JOINED, &m);
    check("the second spectator is refused FULL", P(&m)[0] == RELAY_SLOT_REFUSED && m.h.payload_len >= 5 && P(&m)[4] == RELAY_REFUSE_FULL);
}

CASE(start_room_before_full) {
    start();
    Msg m;
    Cli *a = client();
    send_msg(a, RELAY_CREATE, 0, 0, (const u8[]){ 1, 4, 4 }, 3);
    recv_kind(a, RELAY_JOINED, &m);
    u32 room = m.h.room;
    check("one client cannot start", !hostrelay_start_room(hr, room));
    Cli *b = client();
    send_msg(b, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(b, RELAY_JOINED, &m);
    check("two of four wait", quiet(a));
    check("the host starts it", hostrelay_start_room(hr, 0));
    recv_kind(a, RELAY_START, &m);
    check("START keeps the cap, two streams", P(&m)[0] == 4 && P(&m)[1] == 2);
    recv_kind(b, RELAY_START, &m);
    check("the joiner starts too", m.h.kind == RELAY_START);
    check("not twice", !hostrelay_start_room(hr, room));
    Cli *c = client();
    send_msg(c, RELAY_JOIN, 0, room, (const u8[]){ 1 }, 1);
    recv_kind(c, RELAY_JOINED, &m);
    check("a later joiner watches", P(&m)[0] == RELAY_SLOT_LISTENER);
}

CASE(kick_mid_activation_unblocks) {
    start();
    Cli *a, *b;
    Msg w, m;
    u32 room = seat_started(&a, &b);
    send_msg(a, RELAY_ACTIVATE_REQ, 0, room, NULL, 0);
    recv_kind(a, RELAY_WHERE, &w);
    recv_kind(b, RELAY_WHERE, &m);
    hostrelay_kick(hr, room, 1);
    here(a, room, ss_r32(P(&w)), 70);
    recv_kind(a, RELAY_ACTIVATE, &m);
    check("the exchange decides without the kicked member", P(&m)[0] == 1 || P(&m)[0] == 2);
}

CASE(port_fallback) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.manual = true;
    c.quiet = true;
    c.port = 47300;
    c.port_tries = 200;
    char err[128];
    HostRelay *x = hostrelay_start(&c, err, sizeof err);
    c.port = hostrelay_port(x);
    HostRelay *y = hostrelay_start(&c, err, sizeof err);
    check("a taken port moves to the next free one", x && y && hostrelay_port(y) > hostrelay_port(x));
    c.port_tries = 1;
    HostRelay *z = hostrelay_start(&c, err, sizeof err);
    check("one try on a taken port fails with a message", !z && err[0]);
    hostrelay_stop(y);
    hostrelay_stop(x);
}

// The relay client and the threaded relay: a password, the address alone, a kick seen by relay_client.
CASE(client_against_threaded_relay) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.quiet = true;
    c.port = 47300;
    c.port_tries = 200;
    c.password = "abc";
    char err[128];
    hr = hostrelay_start(&c, err, sizeof err);
    check("started", hr != NULL);
    if (!hr) return;
    snprintf(port_str, sizeof port_str, "%u", (unsigned)hostrelay_port(hr));
    NetSock sh, sj, sx;
    RelayClient host, join, bad;
    netsock_open_relay(&sh, "127.0.0.1", port_str);
    netsock_open_relay(&sj, "127.0.0.1", port_str);
    netsock_open_relay(&sx, "127.0.0.1", port_str);
    relay_client_init(&host, &sh);
    relay_client_init(&join, &sj);
    relay_client_init(&bad, &sx);
    relay_client_create(&host, 1, 2, 2);
    relay_client_join(&join, 0, 1);
    relay_client_set_password(&join, "abc");
    relay_client_join(&bad, 0, 1);
    relay_client_set_password(&bad, "abd");
    u64 now = 0;
    for (int i = 0; i < 400 && !(host.state == RC_STARTED && join.state == RC_STARTED && bad.state == RC_REFUSED); i++, now += 5) {
        relay_client_poll(&host, now);
        if (host.state >= RC_SEATED) {
            relay_client_poll(&join, now);
            relay_client_poll(&bad, now);
        }
        sleep_ms(5);
    }
    check("host and joiner started", host.state == RC_STARTED && join.state == RC_STARTED && host.start.seed == join.start.seed);
    check("the wrong password is refused with its reason", bad.state == RC_REFUSED && bad.refuse_reason == RELAY_REFUSE_PASSWORD);
    check("the kick", hostrelay_kick(hr, 0, 1));
    relay_client_send_data(&join, 0, (const u8 *)"x", 1);
    for (int i = 0; i < 100 && join.state != RC_REFUSED; i++, now += 5) {
        relay_client_poll(&join, now);
        sleep_ms(5);
    }
    check("the kicked client is told", join.state == RC_REFUSED && join.refuse_reason == RELAY_REFUSE_KICKED);
    netsock_close(&sh);
    netsock_close(&sj);
    netsock_close(&sx);
}

static HostRelay *threaded(void) {
    HostRelayConfig c;
    memset(&c, 0, sizeof c);
    c.quiet = true;
    c.port = 47300;
    c.port_tries = 200;
    char err[128];
    HostRelay *r = hostrelay_start(&c, err, sizeof err);
    if (r) snprintf(port_str, sizeof port_str, "%u", (unsigned)hostrelay_port(r));
    return r;
}

// ECHO: every client learns its round trip and its address; in a room of three players the two joiners hear each
// other's addresses, probe each other directly, and report it; the host's room view has both.
CASE(echo_and_direct_links) {
    hr = threaded();
    check("started", hr != NULL);
    if (!hr) return;
    NetSock s[3];
    RelayClient c[3];
    for (int i = 0; i < 3; i++) netsock_open_relay(&s[i], "127.0.0.1", port_str), relay_client_init(&c[i], &s[i]);
    relay_client_create(&c[0], 1, 4, 4);   // (waits for 4: the room stays gathering)
    relay_client_join(&c[1], 0, 1);
    relay_client_join(&c[2], 0, 1);
    u64 now = 1000;
    bool known = false;
    for (int i = 0; i < 800; i++, now += 5) {
        relay_client_poll(&c[0], now);
        if (c[0].state >= RC_SEATED) relay_client_poll(&c[1], now), relay_client_poll(&c[2], now);
        bool k1, k2;
        relay_client_link_ms(&c[1], c[2].joined.base, &k1);
        relay_client_link_ms(&c[2], c[1].joined.base, &k2);
        if (k1 && k2 && i > 400) { known = true; break; }   // (and a couple of ECHOs since, to report them)
        sleep_ms(5);
    }
    check("everyone is seated", c[0].state == RC_SEATED && c[1].state == RC_SEATED && c[2].state == RC_SEATED);
    for (int i = 0; i < 3; i++) check("a round trip to the relay", relay_client_rtt(&c[i]) != RELAY_RTT_NONE && relay_client_rtt(&c[i]) < 200);
    const u8 *ip = (const u8 *)&c[1].seen_ip;
    check("seen at its loopback address", ip[0] == 127 && ip[3] == 1 && c[1].seen_port != 0);
    check("the host hears no joiner's address", !c[0].link[1].on && !c[0].link[2].on);
    check("both links measured", known);
    bool k;
    u16 ms = relay_client_link_ms(&c[1], c[2].joined.base, &k);
    check("the direct link answered", k && ms != RELAY_RTT_NONE);
    HostRelayRoom r;
    check("one room", hostrelay_rooms(hr, &r, 1) == 1);
    int with_rtt = 0, with_link = 0;
    for (int i = 0; i < r.nmembers; i++) {
        with_rtt += r.members[i].rtt_ms != RELAY_RTT_NONE;
        for (u8 sl = 0; sl < RELAY_MAX_SLOTS; sl++)
            with_link += (r.members[i].links >> sl & 1u) && r.members[i].link_ms[sl] != RELAY_RTT_NONE;
    }
    check("the room view has every round trip", with_rtt == 3);
    check("and both joiners' direct links", with_link == 2);
    for (int i = 0; i < 3; i++) netsock_close(&s[i]);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    RUN(start_agrees_on_seed);
    RUN(data_routes_verbatim);
    RUN(stranger_cannot_inject);
    RUN(dials_are_idempotent);
    RUN(unknown_room_is_refused);
    RUN(join_after_start_spectates);
    RUN(leave_frees_the_room);
    RUN(couch_client_gets_a_run);
    RUN(activate_names_one_tick);
    RUN(here_reanswered_after_decision);
    RUN(activate_refused_when_full);
    RUN(create_rate_limited);
    RUN(create_rate_spares_the_resend);
    RUN(room_cap_refuses_create);
    RUN(activation_forced_when_member_drops);
    RUN(activation_abandoned_when_claimer_drops);
    RUN(idle_room_is_collected);
    RUN(boundary_newest_wins);
    RUN(log_retained_and_served);
    RUN(oversize_datagram_dropped);
    RUN(garbage_never_breaks_the_relay);
    RUN(logreq_resumes_and_is_batched);
    RUN(log_retention_outruns_boundary);
    RUN(spectator_seated_at_next_select);
    RUN(spectator_gets_address_and_data);
    RUN(seat_routes_lane_keeps_address);
    RUN(ninth_spectator_refused);
    RUN(collected_room_returns_log_budget);
    RUN(password_gates_join);
    RUN(create_password_on_a_relay_without_one);
    RUN(join_by_address_alone);
    RUN(kick_removes_and_tells);
    RUN(kick_mid_activation_unblocks);
    RUN(spectator_cap_refuses_more);
    RUN(start_room_before_full);
    RUN(port_fallback);
    RUN(client_against_threaded_relay);
    RUN(echo_and_direct_links);
    printf("%s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
