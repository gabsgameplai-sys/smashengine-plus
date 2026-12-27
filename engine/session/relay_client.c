// relay_client.c — see relay_client.h.
#include "relay_client.h"

#include <stdio.h>

#define JOIN_RESEND_MS 250
#define LOBBY_PING_MS 1000
#define PLAY_PING_MS 5000 // DATA keeps NAT and the room warm during play; this is only a floor
#define ECHO_FAST_MS 100   // ECHO until the first answer (the round trip should be known by the START)...
#define ECHO_FAST_FOR_MS 2000   // ... for this long (a relay that never answers: slosh's)
#define ECHO_MS 1000
#define DPROBE_MS 500

static void send_ctl(RelayClient *rc, u8 kind, const u8 *payload, u32 len) {
    u8 buf[RELAY_MAX_PACKET];
    u32 n = relay_wrap(buf, sizeof(buf), kind, 0, rc->room, payload, len);
    if (n) {
        netsock_send(rc->sock, buf, n);
        rc->st_tx++;
    }
}

void relay_client_init(RelayClient *rc, NetSock *sock) {
    memset(rc, 0, sizeof(*rc));
    rc->sock = sock;
    rc->state = RC_IDLE;
    rc->rtt_ms = RELAY_RTT_NONE;
}

// A round-trip sample into a smoothed value (RFC 6298's 1/8 gain, the first sample taken whole).
static u16 rtt_smooth(u16 old, u64 sample) {
    if (sample >= RELAY_RTT_NONE) sample = RELAY_RTT_NONE - 1;
    if (old == RELAY_RTT_NONE) return (u16)sample;
    s32 d = (s32)sample - (s32)old;
    return (u16)((s32)old + d / 8);
}

u16 relay_client_link_ms(const RelayClient *rc, u8 slot, bool *known) {
    *known = false;
    if (slot >= RELAY_MAX_SLOTS || !rc->link[slot].on) return RELAY_RTT_NONE;
    const RelayLink *l = &rc->link[slot];
    if (l->answered) {
        *known = true;
        return l->rtt_ms;
    }
    *known = rc->now_ms >= l->first_ms + RELAY_LINK_GIVE_UP_MS;
    return RELAY_RTT_NONE;
}

static void on_echo(RelayClient *rc, const RelayHdr *h) {
    RelayEcho e;
    if (!relay_parse_echo(h, &e)) return;
    u32 sample = (u32)rc->now_ms - e.token;
    if (sample < 60000u) rc->rtt_ms = rtt_smooth(rc->rtt_ms, sample);
    rc->echo_heard = true;
    rc->seen_ip = e.ip, rc->seen_port = e.port;
    bool listed[RELAY_MAX_SLOTS] = { false };
    for (u32 i = 0; i < e.n; i++) {
        u8 s = e.peer[i].slot;
        if (s >= RELAY_MAX_SLOTS || (rc->state == RC_STARTED && s == rc->joined.base)) continue;
        listed[s] = true;
        RelayLink *l = &rc->link[s];
        if (l->on && l->ip == e.peer[i].ip && l->port == e.peer[i].port) continue;
        *l = (RelayLink){ .on = true, .ip = e.peer[i].ip, .port = e.peer[i].port, .rtt_ms = RELAY_RTT_NONE,
                          .first_ms = rc->now_ms, .next_ms = rc->now_ms };
    }
    for (u32 s = 0; s < RELAY_MAX_SLOTS; s++)
        if (!listed[s]) rc->link[s].on = false;
}

// A direct probe (relay_wire.h): an ask from a listed joiner's address is answered; an answer is a link's sample.
static void on_dprobe(RelayClient *rc, const u8 *b, u32 len, u32 ip, u16 port) {
    if (len < RELAY_DPROBE_SIZE) return;
    u8 kind = b[4], from = b[5];
    if (from >= RELAY_MAX_SLOTS) return;
    RelayLink *l = &rc->link[from];
    if (!l->on || l->ip != ip) return;   // (only the room's listed joiners: the port may differ behind a NAT)
    if (kind == 0) {
        u8 a[RELAY_DPROBE_SIZE];
        memcpy(a, b, RELAY_DPROBE_SIZE);
        a[4] = 1;
        a[5] = rc->joined.base;
        netsock_send_to(rc->sock, ip, port, a, RELAY_DPROBE_SIZE);
    } else if (kind == 1) {
        u32 sample = (u32)rc->now_ms - ss_r32(b + 8);
        if (sample < 60000u) {
            l->rtt_ms = rtt_smooth(l->answered ? l->rtt_ms : RELAY_RTT_NONE, sample);
            l->answered = true;
        }
    }
}

static void send_echo(RelayClient *rc) {
    u8 p[7 + 3 * RELAY_MAX_SLOTS + RELAY_ECHO_MIN] = { 0 };
    ss_w32(p, (u32)rc->now_ms);
    ss_w16(p + 4, rc->rtt_ms);
    u32 n = 0;
    for (u8 s = 0; s < RELAY_MAX_SLOTS; s++) {
        bool known;
        u16 ms = relay_client_link_ms(rc, s, &known);
        if (!known) continue;
        p[7 + 3 * n] = s;
        ss_w16(p + 8 + 3 * n, ms);
        n++;
    }
    p[6] = (u8)n;
    u32 len = 7 + 3 * n;
    send_ctl(rc, RELAY_ECHO, p, len < RELAY_ECHO_MIN ? RELAY_ECHO_MIN : len);
}

void relay_client_create(RelayClient *rc, u8 streams, u8 cap, u8 wait) {
    rc->create = true;
    rc->streams = streams;
    rc->cap = cap;
    rc->wait = wait;
    rc->room = 0;
    rc->state = RC_JOINING;
    rc->next_send_ms = 0;
}

void relay_client_join(RelayClient *rc, u32 room, u8 streams) {
    rc->create = false;
    rc->streams = streams;
    rc->room = room;
    rc->state = RC_JOINING;
    rc->next_send_ms = 0;
}

void relay_client_set_password(RelayClient *rc, const char *password) {
    snprintf(rc->password, sizeof rc->password, "%s", password ? password : "");
}

const char *relay_refuse_text(u8 reason) {
    switch (reason) {
    case RELAY_REFUSE_NO_ROOM: return "no room with that code";
    case RELAY_REFUSE_FULL: return "the room is full";
    case RELAY_REFUSE_PASSWORD: return "wrong room password";
    case RELAY_REFUSE_KICKED: return "the host removed you from the room";
    case RELAY_REFUSE_SERVER_FULL: return "the relay has no room for another room";
    default: return "unknown room, or full";
    }
}

// [u8 len, bytes] at p; returns the bytes written.
static u32 put_password(const RelayClient *rc, u8 *p) {
    u32 n = (u32)strlen(rc->password);
    p[0] = (u8)n;
    memcpy(p + 1, rc->password, n);
    return 1 + n;
}

static void on_datagram(RelayClient *rc, const u8 *buf, u32 len) {
    RelayHdr h;
    if (!relay_unpack(buf, len, &h)) {
        rc->st_bad++;
        return;
    }
    rc->st_rx++;
    switch (h.kind) {
    case RELAY_DATA:
        if (rc->on_data && (rc->state == RC_SEATED || rc->state == RC_STARTED || rc->state == RC_LISTENER))
            rc->on_data(rc->user, h.dest, h.payload, h.payload_len);
        break;
    case RELAY_JOINED: {
        RelayJoined j;
        if (!relay_parse_joined(&h, &j)) break;
        // Kicked: the relay says so on whatever this client sends after (hostrelay_kick), in any state.
        if (j.base == RELAY_SLOT_REFUSED && j.reason == RELAY_REFUSE_KICKED && rc->state != RC_IDLE) {
            rc->state = RC_REFUSED;
            rc->refuse_reason = j.reason;
            rc->seating = false;
            break;
        }
        if (rc->state == RC_LISTENER && rc->seating) { // the answer to SEAT (FRONTEND §3.11)
            if (j.base == rc->seat_slot && j.n == 1) {
                rc->joined = j;
                rc->state = RC_STARTED;
                rc->seating = false;
            } else if (j.base == RELAY_SLOT_REFUSED) {
                rc->seat_refused = true;
                rc->seating = false;
            }
            break;
        }
        if (rc->state != RC_JOINING) break;
        if (j.base == RELAY_SLOT_REFUSED) {
            rc->state = RC_REFUSED;
            rc->refuse_reason = j.reason;
        } else if (j.base == RELAY_SLOT_LISTENER) {
            rc->joined = j;
            rc->room = h.room;
            rc->state = RC_LISTENER;
        } else {
            rc->joined = j;
            rc->room = h.room; // CREATE's answer is where the host learns its code
            rc->state = RC_SEATED;
            rc->next_send_ms = 0;
        }
        break;
    }
    case RELAY_START: {
        RelayStart s;
        if (!relay_parse_start(&h, &s)) break;
        if (rc->state == RC_SEATED) {
            rc->start = s;
            rc->state = RC_STARTED;
        }
        break;
    }
    case RELAY_WHERE: {
        u32 req;
        if (!relay_parse_where(&h, &req)) break;
        if (!rc->frozen || req != rc->where_req) {
            rc->frozen = true;
            rc->where_req = req;
            rc->here_set = false;
            if (rc->on_where) rc->on_where(rc->user, req);
        }
        break;
    }
    case RELAY_ACTIVATE: {
        RelayActivate a;
        if (!relay_parse_activate(&h, &a)) break;
        rc->frozen = false; // a refusal releases the freeze too (relay forceActivate)
        rc->here_set = false;
        if (rc->on_activate) rc->on_activate(rc->user, &a);
        break;
    }
    case RELAY_BOUNDARY:
        if (rc->on_boundary) rc->on_boundary(rc->user, h.payload, h.payload_len);
        break;
    case RELAY_ECHO:
        on_echo(rc, &h);
        break;
    case RELAY_LOG:
        if (rc->on_log && h.payload_len >= 4) rc->on_log(rc->user, ss_r32(h.payload), h.payload + 4, h.payload_len - 4);
        break;
    default:
        break;
    }
}

void relay_client_poll(RelayClient *rc, u64 now_ms) {
    u8 buf[RELAY_RX_BUFFER];
    s32 n;
    u32 ip;
    u16 port;
    rc->now_ms = now_ms;
    while ((n = netsock_recv_from(rc->sock, buf, sizeof(buf), &ip, &port)) >= 0) {
        if ((u32)n >= RELAY_DPROBE_SIZE && ss_r32(buf) == RELAY_DPROBE_MAGIC) on_dprobe(rc, buf, (u32)n, ip, port);
        else on_datagram(rc, buf, (u32)n);
    }
    if (!netsock_ready(rc->sock)) return;
    // The round trip to the relay, from the first CREATE / JOIN on (the auto input delay wants it by the START).
    const bool live = rc->state == RC_JOINING || rc->state == RC_SEATED || rc->state == RC_STARTED || rc->state == RC_LISTENER;
    if (live && now_ms >= rc->echo_next_ms) {
        if (!rc->echo_first_ms) rc->echo_first_ms = now_ms;
        send_echo(rc);
        rc->echo_next_ms = now_ms + (!rc->echo_heard && now_ms - rc->echo_first_ms < ECHO_FAST_FOR_MS ? ECHO_FAST_MS : ECHO_MS);
    }
    for (u32 s = 0; live && s < RELAY_MAX_SLOTS; s++) {   // the direct probes
        RelayLink *l = &rc->link[s];
        if (!l->on || now_ms < l->next_ms) continue;
        u8 a[RELAY_DPROBE_SIZE] = { 0 };
        ss_w32(a, RELAY_DPROBE_MAGIC);
        a[4] = 0;
        a[5] = rc->joined.base;
        ss_w32(a + 8, (u32)now_ms);
        netsock_send_to(rc->sock, l->ip, l->port, a, RELAY_DPROBE_SIZE);
        l->next_ms = now_ms + DPROBE_MS;
    }
    if (now_ms < rc->next_send_ms) return;
    switch (rc->state) {
    case RC_JOINING:
        // The password rides only when there is one, so a client without one sends what it always has.
        if (rc->create) {
            u8 p[4 + RELAY_PASSWORD_MAX] = { rc->streams, rc->cap, rc->wait };
            send_ctl(rc, RELAY_CREATE, p, rc->password[0] ? 3 + put_password(rc, p + 3) : 3);
        } else {
            u8 p[2 + RELAY_PASSWORD_MAX] = { rc->streams };
            send_ctl(rc, RELAY_JOIN, p, rc->password[0] ? 1 + put_password(rc, p + 1) : 1);
        }
        rc->next_send_ms = now_ms + JOIN_RESEND_MS;
        break;
    case RC_LISTENER:
        if (rc->seating) {
            send_ctl(rc, RELAY_SEAT, &rc->seat_slot, 1);
            rc->next_send_ms = now_ms + JOIN_RESEND_MS;
            break;
        }
        // fallthrough: a listener PINGs until it has its boundary (relay handlePing)
    case RC_SEATED:
        send_ctl(rc, RELAY_PING, NULL, 0);
        rc->next_send_ms = now_ms + LOBBY_PING_MS;
        break;
    case RC_STARTED:
        send_ctl(rc, RELAY_PING, NULL, 0);
        rc->next_send_ms = now_ms + PLAY_PING_MS;
        break;
    default:
        break;
    }
    // A frozen peer re-sends HERE until ACTIVATE lands: the room's liveness depends on it.
    if (rc->frozen && rc->here_set) {
        u8 p[12];
        ss_w32(p, rc->where_req);
        ss_w64(p + 4, rc->here_tick);
        send_ctl(rc, RELAY_HERE, p, 12);
    }
}

bool relay_client_send_data(RelayClient *rc, u8 dest, const u8 *payload, u32 len) {
    if (rc->state != RC_SEATED && rc->state != RC_STARTED && rc->state != RC_LISTENER) return false;
    u8 buf[RELAY_MAX_PACKET];
    u32 n = relay_wrap(buf, sizeof(buf), RELAY_DATA, dest, rc->room, payload, len);
    if (!n) {
        rc->st_oversize++;
        return false;
    }
    netsock_send(rc->sock, buf, n);
    rc->st_tx++;
    return true;
}


void relay_client_boundary(RelayClient *rc, const u8 *payload, u32 len) {
    if (len >= 8) send_ctl(rc, RELAY_BOUNDARY, payload, len);
}

void relay_client_logreq(RelayClient *rc, u32 idx) {
    u8 p[4];
    ss_w32(p, idx);
    send_ctl(rc, RELAY_LOGREQ, p, 4);
}

void relay_client_seat(RelayClient *rc, u8 slot) {
    if (rc->state != RC_LISTENER) return;
    rc->seating = true;
    rc->seat_refused = false;
    rc->seat_slot = slot;
    rc->next_send_ms = 0;
}

void relay_client_leave(RelayClient *rc) {
    send_ctl(rc, RELAY_LEAVE, NULL, 0);
    rc->state = RC_IDLE;
}
