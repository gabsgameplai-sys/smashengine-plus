// hostrelay.c — see hostrelay.h. A port of the standalone relay's routing (slosh's Go relay with this project's
// additions; relay/main.go, catchup.go, limit.go there) to C. That relay is not in this repo: the relay/<file>.go
// references below say which part of it each piece comes from.
#if defined(_WIN32) && !defined(_CRT_RAND_S)
#define _CRT_RAND_S // rand_s, the CRT's system random source
#endif
#include "hostrelay.h"
#include "relay_wire.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#define HR_BAD_SOCKET ((intptr_t)INVALID_SOCKET)
#define HR_SOCK(fd) ((SOCKET)(fd))
static void hr_closesock(intptr_t fd) { closesocket((SOCKET)fd); }
static bool hr_sock_startup(void) {
    static bool started;
    if (!started) {
        WSADATA w;
        if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
        started = true;
    }
    return true;
}
static void hr_nonblocking(intptr_t fd) {
    u_long on = 1;
    ioctlsocket((SOCKET)fd, FIONBIO, &on);
}
static u64 hr_now_ms(void) { return (u64)GetTickCount64(); }
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#define HR_BAD_SOCKET ((intptr_t)-1)
#define HR_SOCK(fd) ((int)(fd))
static void hr_closesock(intptr_t fd) { close((int)fd); }
static bool hr_sock_startup(void) { return true; }
static void hr_nonblocking(intptr_t fd) { fcntl((int)fd, F_SETFL, fcntl((int)fd, F_GETFL, 0) | O_NONBLOCK); }
static u64 hr_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u;
}
#endif

// Seeds and room codes must be unguessable (relay/main.go randomU64: a room code is what guards a room).
static u64 hr_random64(void) {
    u64 v = 0;
#if defined(_WIN32)
    unsigned int a = 0, b = 0;
    rand_s(&a);
    rand_s(&b);
    v = ((u64)a << 32) | b;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    arc4random_buf(&v, sizeof v);
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(&v, sizeof v, 1, f) != 1) {
        // No system random source: the room still works, its code is just guessable.
        v = hr_now_ms() * 0x9E3779B97F4A7C15ull ^ (u64)(uintptr_t)&v;
    }
    if (f) fclose(f);
#endif
    return v;
}

// ---- constants (relay/main.go, catchup.go) -----------------------------------------------------------

#define HR_MAX_ROOMS 8
#define HR_MAX_SPECS 8                         // spectator addresses per room (catchup.go maxSpecs)
#define HR_ROOM_MEMBERS (RELAY_MAX_SLOTS + HR_MAX_SPECS)
#define HR_MAX_MEMBERS (HR_MAX_ROOMS * HR_ROOM_MEMBERS)
#define HR_ACTIVATE_MARGIN 8                   // activateMargin
#define HR_ACT_HISTORY 4                       // actHistory
#define HR_LOG_BATCH 16                        // logBatch
#define HR_LOG_LEAD 32                         // logLead
#define HR_BOUNDARY_MAX 256                    // a descriptor is 37 bytes today
#define HR_BANS 16
#define HR_LIMIT_KEYS 64

#define HR_DEF_SWEEP_MS 5000u                  // sweepEvery
#define HR_DEF_IDLE_MS 60000u                  // roomIdle
#define HR_DEF_ACT_DEADLINE_MS 5000u           // activateDeadline
#define HR_DEF_LOG_CAP 16384u                  // maxLogRecords
#define HR_DEF_LOG_BYTES (8u << 20)            // maxLogBytes
#define HR_DEF_LOG_BYTES_TOTAL (64u << 20)     // maxLogBytesTotal
#define HR_DEF_CREATE_BURST 4u                 // createBurst
#define HR_DEF_CREATE_PER_KSEC 200u            // createPerSec 0.2

// A client is its IPv4 address and port (relay/peer.go udpPeer: the address is the identity).
typedef struct HrPeer {
    u32 ip;   // network order
    u16 port; // network order
} HrPeer;
static bool peer_eq(HrPeer a, HrPeer b) { return a.ip == b.ip && a.port == b.port; }

typedef struct HrMember {
    bool used;
    HrPeer who;
    s32 room; // index into rooms
    u8 base, n, mask;
    bool listener;
    u8 addr;   // spectator address (RELAY_SPEC_BASE + id), 0 if never one
    u32 want;  // a listener's next log index (catchup.go listener.want), HR_NO_WANT until it asks
    u64 last_ms;
    // its ECHOs (relay_wire.h): its round trip to this relay, and what its direct probes to the other joiners measured
    u16 rtt_ms;
    u8 links;                       // slots it reported a link for
    u16 link_ms[RELAY_MAX_SLOTS];   // RELAY_RTT_NONE: no reply
} HrMember;
#define HR_NO_WANT 0xFFFFFFFFu

typedef struct HrAct {
    u32 req;
    u8 slot;
    HrPeer owner;
    HrPeer who[HR_ROOM_MEMBERS];
    u64 tick[HR_ROOM_MEMBERS];
    u8 nticks;
    u64 at;
    bool decided;
    u64 created;
} HrAct;

typedef struct HrAdmit { u8 slot; u64 at; } HrAdmit;

typedef struct HrRoom {
    bool used;
    u32 code;
    u8 cap, wait, next, clients;
    bool started;
    u64 seed;
    u64 touched;
    HrPeer slot_who[RELAY_MAX_SLOTS];
    bool slot_occ[RELAY_MAX_SLOTS];
    HrAct acts[HR_ACT_HISTORY]; // oldest first
    u8 nacts;
    // late joins (catchup.go)
    u8 boundary[HR_BOUNDARY_MAX];
    u32 bnd_len;
    u64 bnd_tick;
    u32 bnd_idx;
    bool bnd_ok;
    u8 **logs;       // ring of log_cap records, logs[(log_head + i) % log_cap] is index log_base + i
    u32 *log_len;
    u32 log_head, nlogs, log_base;
    u32 log_bytes;
    HrAdmit admits[RELAY_MAX_SLOTS];
    u8 nadmits;
    s32 specs[HR_MAX_SPECS]; // member index holding SpecBase+i, -1 when free
    char password[HOSTRELAY_PASSWORD_MAX + 1];
    HrPeer banned[HR_BANS];
    u64 banned_told[HR_BANS]; // when it was last told (a kicked client sends every tick until it notices)
    u8 nbanned;
} HrRoom;

typedef struct HrBucket { bool used; u32 key; u64 milli; u64 seen; } HrBucket;

struct HostRelay {
    HostRelayConfig cfg;
    char password[HOSTRELAY_PASSWORD_MAX + 1];
    intptr_t fd;
    u16 port;
    pthread_t thread;
    bool threaded;
    volatile bool stop;
    pthread_mutex_t mu;
    u64 now;          // the dispatch clock (ms)
    u64 next_sweep;
    HrRoom rooms[HR_MAX_ROOMS];
    HrMember members[HR_MAX_MEMBERS];
    u32 log_bytes;    // retained across every room
    HrBucket creates[HR_LIMIT_KEYS];
    HostRelayStats st;
};

static void hr_log(HostRelay *hr, const char *fmt, ...) {
    if (hr->cfg.quiet) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "hostrelay: ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static const char *code_str(u32 code, char out[RELAY_CODE_LEN + 1]) {
    relay_code_encode(code, out);
    return out;
}

// ---- the create rate (relay/limit.go): a token bucket per source IP ---------------------------------

static bool bucket_allow(HostRelay *hr, HrBucket *tab, u32 burst_n, u32 per_ksec, u32 key) {
    u64 burst = (u64)burst_n * 1000u;
    HrBucket *b = NULL, *free_b = NULL;
    for (u32 i = 0; i < HR_LIMIT_KEYS; i++) {
        if (tab[i].used && tab[i].key == key) b = &tab[i];
        else if (!tab[i].used && !free_b) free_b = &tab[i];
    }
    if (!b) {
        if (!free_b) return false; // the table is full of fresh sources: a flood, drop
        b = free_b;
        b->used = true, b->key = key, b->milli = burst, b->seen = hr->now;
    } else {
        b->milli += (hr->now - b->seen) * per_ksec / 1000u;
        if (b->milli > burst) b->milli = burst;
        b->seen = hr->now;
    }
    if (b->milli < 1000u) return false;
    b->milli -= 1000u;
    return true;
}
static bool limiter_allow(HostRelay *hr, u32 key) { return bucket_allow(hr, hr->creates, hr->cfg.create_burst, hr->cfg.create_per_ksec, key); }

static void bucket_sweep(HostRelay *hr, HrBucket *tab, u32 burst_n, u32 per_ksec) {
    u64 burst = (u64)burst_n * 1000u;
    for (u32 i = 0; i < HR_LIMIT_KEYS; i++) {
        HrBucket *b = &tab[i];
        if (b->used && (hr->now - b->seen) * per_ksec / 1000u + b->milli >= burst) b->used = false;
    }
}
static void limiter_sweep(HostRelay *hr) {
    bucket_sweep(hr, hr->creates, hr->cfg.create_burst, hr->cfg.create_per_ksec);
}

// ---- sending ----------------------------------------------------------------------------------------

static void send_raw(HostRelay *hr, HrPeer to, const u8 *buf, u32 len) {
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = to.ip;
    a.sin_port = to.port;
    sendto(HR_SOCK(hr->fd), (const char *)buf, (int)len, 0, (const struct sockaddr *)&a, sizeof a);
    hr->st.tx++;
}

static void send_msg(HostRelay *hr, HrPeer to, u8 kind, u32 room, const u8 *payload, u32 len) {
    u8 buf[RELAY_HDR_SIZE + RELAY_RX_BUFFER];
    if (!relay_pack(buf, sizeof buf, kind, 0, room) || len > sizeof buf - RELAY_HDR_SIZE) return;
    if (len) memcpy(buf + RELAY_HDR_SIZE, payload, len);
    send_raw(hr, to, buf, RELAY_HDR_SIZE + len);
}

static void send_refused(HostRelay *hr, HrPeer to, u32 room, u8 cap, u8 addr, u8 reason) {
    u8 p[5] = { RELAY_SLOT_REFUSED, 0, cap, addr, reason };
    send_msg(hr, to, RELAY_JOINED, room, p, 5);
}

// ---- rooms and members ------------------------------------------------------------------------------

static HrMember *member_of(HostRelay *hr, HrPeer p) {
    for (u32 i = 0; i < HR_MAX_MEMBERS; i++)
        if (hr->members[i].used && peer_eq(hr->members[i].who, p)) return &hr->members[i];
    return NULL;
}
static s32 member_index(HostRelay *hr, const HrMember *m) { return (s32)(m - hr->members); }
static HrRoom *room_of(HostRelay *hr, const HrMember *m) { return &hr->rooms[m->room]; }
static s32 room_index(HostRelay *hr, const HrRoom *r) { return (s32)(r - hr->rooms); }

static HrRoom *find_room(HostRelay *hr, u32 code) {
    for (u32 i = 0; i < HR_MAX_ROOMS; i++)
        if (hr->rooms[i].used && hr->rooms[i].code == code) return &hr->rooms[i];
    return NULL;
}
static u32 room_count(HostRelay *hr) {
    u32 n = 0;
    for (u32 i = 0; i < HR_MAX_ROOMS; i++) n += hr->rooms[i].used;
    return n;
}

static HrMember *new_member(HostRelay *hr, HrRoom *r, HrPeer who) {
    for (u32 i = 0; i < HR_MAX_MEMBERS; i++)
        if (!hr->members[i].used) {
            HrMember *m = &hr->members[i];
            memset(m, 0, sizeof *m);
            m->used = true;
            m->who = who;
            m->room = room_index(hr, r);
            m->want = HR_NO_WANT;
            m->last_ms = hr->now;
            m->rtt_ms = RELAY_RTT_NONE;
            return m;
        }
    return NULL;
}

static u8 listener_count(HostRelay *hr, const HrRoom *r) {
    u8 n = 0;
    s32 ri = room_index(hr, r);
    for (u32 i = 0; i < HR_MAX_MEMBERS; i++) n += hr->members[i].used && hr->members[i].room == ri && hr->members[i].listener;
    return n;
}
static u32 parties(HostRelay *hr, const HrRoom *r) { return (u32)r->clients + listener_count(hr, r); }

static u8 occupied_count(const HrRoom *r) {
    u8 n = 0;
    for (u32 i = 0; i < RELAY_MAX_SLOTS; i++) n += r->slot_occ[i];
    return n;
}

static s32 ban_index(const HrRoom *r, HrPeer p) {
    for (u32 i = 0; i < r->nbanned; i++)
        if (peer_eq(r->banned[i], p)) return (s32)i;
    return -1;
}
static bool banned(const HrRoom *r, HrPeer p) { return ban_index(r, p) >= 0; }

// eachMember (relay/main.go): every client holding a slot, once.
typedef void (*HrVisit)(HostRelay *hr, HrRoom *r, HrPeer to, void *ctx);
static void each_member(HostRelay *hr, HrRoom *r, HrVisit fn, void *ctx) {
    HrPeer seen[RELAY_MAX_SLOTS];
    u32 ns = 0;
    for (u32 i = 0; i < RELAY_MAX_SLOTS; i++) {
        if (!r->slot_occ[i]) continue;
        bool dup = false;
        for (u32 k = 0; k < ns; k++) dup |= peer_eq(seen[k], r->slot_who[i]);
        if (dup) continue;
        seen[ns++] = r->slot_who[i];
        fn(hr, r, r->slot_who[i], ctx);
    }
}
// eachParty: the members plus every listener (the admission exchange's set).
static void each_party(HostRelay *hr, HrRoom *r, HrVisit fn, void *ctx) {
    each_member(hr, r, fn, ctx);
    s32 ri = room_index(hr, r);
    for (u32 i = 0; i < HR_MAX_MEMBERS; i++)
        if (hr->members[i].used && hr->members[i].room == ri && hr->members[i].listener) fn(hr, r, hr->members[i].who, ctx);
}

static void send_joined(HostRelay *hr, HrPeer to, const HrRoom *r, const HrMember *m) {
    u8 p[4] = { m->base, m->n, r->cap, m->addr };
    send_msg(hr, to, RELAY_JOINED, r->code, p, m->addr ? 4u : 3u);
}

static void send_start(HostRelay *hr, HrPeer to, const HrRoom *r) {
    u8 p[10];
    p[0] = r->cap;
    p[1] = r->next;
    ss_w64(p + 2, r->seed);
    send_msg(hr, to, RELAY_START, r->code, p, 10);
}
static void visit_start(HostRelay *hr, HrRoom *r, HrPeer to, void *ctx) { (void)ctx; send_start(hr, to, r); }

static void room_start(HostRelay *hr, HrRoom *r) {
    char c[8];
    r->started = true;
    r->seed = hr_random64();
    if (!r->seed) r->seed = 1;
    hr_log(hr, "room %s: starting, %d lanes, %d streams", code_str(r->code, c), r->cap, r->next);
    each_member(hr, r, visit_start, NULL);
}

static HrMember *room_seat(HostRelay *hr, HrRoom *r, HrPeer from, u8 want) {
    if (want < 1) want = 1;
    if (r->next + want > r->cap) return NULL;
    HrMember *m = new_member(hr, r, from);
    if (!m) return NULL;
    m->base = r->next;
    m->n = want;
    for (u8 i = 0; i < want; i++) {
        r->slot_who[r->next] = from;
        r->slot_occ[r->next] = true;
        m->mask |= (u8)(1u << r->next);
        r->next++;
    }
    r->clients++;
    return m;
}

static u8 want_streams(const RelayHdr *h, u32 at) {
    if (h->payload_len > at && h->payload[at] >= 1 && h->payload[at] <= RELAY_MAX_SLOTS) return h->payload[at];
    return 1;
}

// A password field [u8 len, bytes] at `at`; "" when absent.
static void read_password(const RelayHdr *h, u32 at, char out[HOSTRELAY_PASSWORD_MAX + 1]) {
    out[0] = 0;
    if (h->payload_len <= at) return;
    u32 n = h->payload[at];
    if (n > HOSTRELAY_PASSWORD_MAX || h->payload_len < at + 1 + n) return;
    memcpy(out, h->payload + at + 1, n);
    out[n] = 0;
}

static void free_room_logs(HostRelay *hr, HrRoom *r) {
    if (r->logs) {
        u32 cap = hr->cfg.log_cap;
        for (u32 i = 0; i < r->nlogs; i++) free(r->logs[(r->log_head + i) % cap]);
        free(r->logs);
        free(r->log_len);
    }
    hr->log_bytes -= r->log_bytes;
    r->logs = NULL;
    r->log_len = NULL;
    r->nlogs = r->log_bytes = 0;
}

// The room and everyone in it are gone (empty, idle, or the host stopped).
static void collect_room(HostRelay *hr, HrRoom *r, const char *why) {
    char c[8];
    s32 ri = room_index(hr, r);
    for (u32 i = 0; i < HR_MAX_MEMBERS; i++)
        if (hr->members[i].used && hr->members[i].room == ri) hr->members[i].used = false;
    free_room_logs(hr, r);
    hr_log(hr, "room %s: %s, collected", code_str(r->code, c), why);
    memset(r, 0, sizeof *r);
}

static void drop_spec(HrRoom *r, s32 mi) {
    for (u32 i = 0; i < HR_MAX_SPECS; i++)
        if (r->specs[i] == mi) r->specs[i] = -1;
}

// handleLeave: free its slots and its spectator address; an emptied room is collected at once.
static void member_leave(HostRelay *hr, HrMember *m, const char *how) {
    char c[8];
    HrRoom *r = room_of(hr, m);
    s32 mi = member_index(hr, m);
    drop_spec(r, mi);
    for (u32 i = 0; i < RELAY_MAX_SLOTS; i++)
        if (m->mask & (1u << i)) r->slot_occ[i] = false;
    if (!m->listener && r->clients > 0) r->clients--;
    m->used = false;
    hr_log(hr, "room %s: a member %s, freeing mask %02x", code_str(r->code, c), how, m->mask);
    if (occupied_count(r) == 0) collect_room(hr, r, "empty");
}

// ---- CREATE / JOIN (relay/main.go handleCreate, handleJoin) -------------------------------------------

static void rejoin(HostRelay *hr, HrPeer from, HrMember *m) {
    HrRoom *r = room_of(hr, m);
    r->touched = hr->now;
    send_joined(hr, from, r, m);
    if (m->listener) return; // (its boundary comes with its PINGs)
    if (r->started) send_start(hr, from, r);
}

static void handle_create(HostRelay *hr, HrPeer from, const RelayHdr *h) {
    char c[8];
    HrMember *m = member_of(hr, from);
    if (m) {
        rejoin(hr, from, m);
        return;
    }
    if (room_count(hr) >= hr->cfg.max_rooms) {
        send_refused(hr, from, h->room, 0, 0, RELAY_REFUSE_SERVER_FULL);
        return;
    }
    if (!limiter_allow(hr, from.ip)) return;

    // payload: [streams, cap, wait, pwlen, pw...]
    u8 streams = want_streams(h, 0);
    u8 cap = 4;
    if (h->payload_len >= 2 && h->payload[1] >= 1) cap = h->payload[1];
    if (cap > RELAY_MAX_SLOTS) cap = RELAY_MAX_SLOTS;
    u8 wait = 2;
    if (h->payload_len >= 3 && h->payload[2] >= 1) wait = h->payload[2];

    HrRoom *r = NULL;
    for (u32 i = 0; i < HR_MAX_ROOMS && !r; i++)
        if (!hr->rooms[i].used) r = &hr->rooms[i];
    if (!r) {
        send_refused(hr, from, h->room, 0, 0, RELAY_REFUSE_SERVER_FULL);
        return;
    }
    memset(r, 0, sizeof *r);
    r->code = 0;
    while (!r->code || find_room(hr, r->code)) r->code = (u32)hr_random64(); // (r is not marked used yet, so it is not found)
    r->used = true;
    r->cap = cap;
    r->wait = wait;
    r->touched = hr->now;
    for (u32 i = 0; i < HR_MAX_SPECS; i++) r->specs[i] = -1;
    // The host's configured password wins; a CREATE's own applies when there is none (a standalone relay's way).
    if (hr->password[0]) snprintf(r->password, sizeof r->password, "%s", hr->password);
    else read_password(h, 3, r->password);
    m = room_seat(hr, r, from, streams);
    if (!m) {
        r->used = false;
        send_refused(hr, from, h->room, 0, 0, RELAY_REFUSE_FULL);
        return;
    }
    hr_log(hr, "room %s: created, %d lanes, waiting for %d clients (host holds %d)%s", code_str(r->code, c), cap, wait, streams,
           r->password[0] ? ", password set" : "");
    send_joined(hr, from, r, m);
    if (r->clients >= r->wait) room_start(hr, r);
}

static void send_boundary(HostRelay *hr, HrPeer to, HrRoom *r);

// admitListener (catchup.go): a late client is a member with no stream and a spectator address.
static void admit_listener(HostRelay *hr, HrPeer from, HrRoom *r) {
    char c[8];
    s32 id = -1;
    if (listener_count(hr, r) < hr->cfg.max_specs)
        for (u32 i = 0; i < HR_MAX_SPECS && id < 0; i++)
            if (r->specs[i] < 0) id = (s32)i;
    HrMember *m = id >= 0 ? new_member(hr, r, from) : NULL;
    if (!m) {
        hr_log(hr, "room %s: a spectator refused, %d already", code_str(r->code, c), (int)listener_count(hr, r));
        send_refused(hr, from, r->code, r->cap, 0, RELAY_REFUSE_FULL);
        return;
    }
    m->base = RELAY_SLOT_LISTENER;
    m->n = 0;
    m->listener = true;
    m->addr = (u8)(RELAY_SPEC_BASE + id);
    r->specs[id] = member_index(hr, m);
    r->touched = hr->now;
    hr_log(hr, "room %s: a client is spectating as address %d", code_str(r->code, c), m->addr);
    send_joined(hr, from, r, m);
    send_boundary(hr, from, r);
}

static void handle_join(HostRelay *hr, HrPeer from, const RelayHdr *h) {
    char c[8];
    HrMember *m = member_of(hr, from);
    if (m) {
        rejoin(hr, from, m);
        if (m->listener) send_boundary(hr, from, room_of(hr, m));
        return;
    }
    HrRoom *r = find_room(hr, h->room);
    if (!r && h->room == 0 && room_count(hr) == 1) // the address alone: the only room
        for (u32 i = 0; i < HR_MAX_ROOMS && !r; i++)
            if (hr->rooms[i].used) r = &hr->rooms[i];
    if (!r) {
        send_refused(hr, from, h->room, 0, 0, RELAY_REFUSE_NO_ROOM);
        return;
    }
    if (banned(r, from)) {
        send_refused(hr, from, r->code, r->cap, 0, RELAY_REFUSE_KICKED);
        return;
    }
    if (r->password[0]) {
        char pw[HOSTRELAY_PASSWORD_MAX + 1];
        read_password(h, 1, pw);
        if (strcmp(pw, r->password) != 0) {
            hr_log(hr, "room %s: a join with the wrong password", code_str(r->code, c));
            send_refused(hr, from, r->code, r->cap, 0, RELAY_REFUSE_PASSWORD);
            return;
        }
    }
    if (r->started) {
        admit_listener(hr, from, r);
        return;
    }
    m = room_seat(hr, r, from, want_streams(h, 0));
    if (!m) {
        hr_log(hr, "room %s: full", code_str(r->code, c));
        send_refused(hr, from, r->code, r->cap, 0, RELAY_REFUSE_FULL);
        return;
    }
    r->touched = hr->now;
    hr_log(hr, "room %s: joined as slots %d..%d (%d/%d clients)", code_str(r->code, c), m->base, m->base + m->n - 1, r->clients,
           r->wait);
    send_joined(hr, from, r, m);
    if (r->clients >= r->wait) room_start(hr, r);
}

// ---- the stream-admission exchange (relay/main.go, RELAY.md §6.3) -----------------------------------

static HrAct *find_act(HrRoom *r, u32 req) {
    for (u32 i = 0; i < r->nacts; i++)
        if (r->acts[i].req == req) return &r->acts[i];
    return NULL;
}
static HrAct *pending_act(HrRoom *r) { return r->nacts && !r->acts[r->nacts - 1].decided ? &r->acts[r->nacts - 1] : NULL; }

static void visit_where(HostRelay *hr, HrRoom *r, HrPeer to, void *ctx) {
    u8 p[4];
    ss_w32(p, ((const HrAct *)ctx)->req);
    send_msg(hr, to, RELAY_WHERE, r->code, p, 4);
}

static void send_activate(HostRelay *hr, HrPeer to, HrRoom *r, const HrAct *a) {
    u8 p[10];
    p[0] = a->slot;
    p[1] = peer_eq(to, a->owner) ? 1 : 0;
    ss_w64(p + 2, a->at);
    send_msg(hr, to, RELAY_ACTIVATE, r->code, p, 10);
}
static void visit_activate(HostRelay *hr, HrRoom *r, HrPeer to, void *ctx) { send_activate(hr, to, r, (const HrAct *)ctx); }

static void send_activate_refused(HostRelay *hr, HrPeer to, HrRoom *r) {
    u8 p[10] = { RELAY_SLOT_REFUSED };
    send_msg(hr, to, RELAY_ACTIVATE, r->code, p, 10);
}
static void visit_refused(HostRelay *hr, HrRoom *r, HrPeer to, void *ctx) { (void)ctx; send_activate_refused(hr, to, r); }

static void decide_activation(HostRelay *hr, HrRoom *r, HrAct *a) {
    char c[8];
    u64 newest = 0;
    for (u32 i = 0; i < a->nticks; i++)
        if (a->tick[i] > newest) newest = a->tick[i];
    a->at = newest + HR_ACTIVATE_MARGIN;
    a->decided = true;
    HrMember *om = member_of(hr, a->owner);
    if (om && room_of(hr, om) == r) {
        r->slot_who[a->slot] = om->who;
        r->slot_occ[a->slot] = true;
        om->mask |= (u8)(1u << a->slot);
        if (a->slot >= r->next) r->next = a->slot + 1;
        if (om->listener) { // a spectator just became a player
            om->listener = false;
            om->base = a->slot;
            om->n = 1;
            r->clients++;
            hr_log(hr, "room %s: a spectator seated as slot %d", code_str(r->code, c), a->slot);
        }
    }
    each_party(hr, r, visit_activate, a);
    if (r->nadmits == RELAY_MAX_SLOTS) {
        memmove(r->admits, r->admits + 1, sizeof r->admits[0] * (RELAY_MAX_SLOTS - 1));
        r->nadmits--;
    }
    r->admits[r->nadmits].slot = a->slot;
    r->admits[r->nadmits].at = a->at;
    r->nadmits++;
}

static void handle_activate_req(HostRelay *hr, HrPeer from, HrMember *m) {
    char c[8];
    HrRoom *r = room_of(hr, m);
    r->touched = hr->now;
    HrAct *a = pending_act(r);
    if (a) {
        each_party(hr, r, visit_where, a);
        return;
    }
    if (r->nacts && peer_eq(r->acts[r->nacts - 1].owner, from)) {
        send_activate(hr, from, r, &r->acts[r->nacts - 1]);
        return;
    }
    if (r->next >= r->cap) {
        hr_log(hr, "room %s: a stream asked for, none left (%d lanes)", code_str(r->code, c), r->cap);
        send_activate_refused(hr, from, r);
        return;
    }
    if (r->nacts == HR_ACT_HISTORY) {
        memmove(r->acts, r->acts + 1, sizeof r->acts[0] * (HR_ACT_HISTORY - 1));
        r->nacts--;
    }
    a = &r->acts[r->nacts++];
    memset(a, 0, sizeof *a);
    a->req = (u32)hr_random64();
    a->slot = r->next;
    a->owner = from;
    a->created = hr->now;
    hr_log(hr, "room %s: slot %d claimed, asking where everyone is", code_str(r->code, c), a->slot);
    each_party(hr, r, visit_where, a);
}

static void handle_here(HostRelay *hr, HrPeer from, HrMember *m, const RelayHdr *h) {
    char c[8];
    if (h->payload_len < 12) return;
    HrRoom *r = room_of(hr, m);
    r->touched = hr->now;
    HrAct *a = find_act(r, ss_r32(h->payload));
    if (!a) return;
    if (a->decided) {
        send_activate(hr, from, r, a);
        return;
    }
    u32 i = 0;
    while (i < a->nticks && !peer_eq(a->who[i], from)) i++;
    if (i == a->nticks) {
        if (a->nticks == HR_ROOM_MEMBERS) return;
        a->who[a->nticks++] = from;
    }
    a->tick[i] = ss_r64(h->payload + 4);
    if (a->nticks < parties(hr, r)) return;
    decide_activation(hr, r, a);
    hr_log(hr, "room %s: slot %d joins at tick %llu", code_str(r->code, c), a->slot, (unsigned long long)a->at);
}

// forceActivate (RELAY §8 2c): the deadline passed with a party silent.
static void force_activation(HostRelay *hr, HrRoom *r, HrAct *a) {
    char c[8];
    bool owner_here = false;
    for (u32 i = 0; i < a->nticks; i++) owner_here |= peer_eq(a->who[i], a->owner);
    if (!owner_here) {
        hr_log(hr, "room %s: activation for slot %d abandoned, its claimer dropped", code_str(r->code, c), a->slot);
        r->nacts--;
        each_party(hr, r, visit_refused, NULL);
        return;
    }
    decide_activation(hr, r, a);
    hr_log(hr, "room %s: slot %d force-joined at tick %llu", code_str(r->code, c), a->slot, (unsigned long long)a->at);
}

// ---- late joins: the boundary and the log (relay/catchup.go) ------------------------------------------

static void send_boundary(HostRelay *hr, HrPeer to, HrRoom *r) {
    if (!r->bnd_ok) return;
    u8 p[5 + HR_BOUNDARY_MAX + RELAY_MAX_SLOTS * 9];
    ss_w32(p, r->bnd_idx);
    p[4] = r->nadmits;
    memcpy(p + 5, r->boundary, r->bnd_len);
    u32 n = 5 + r->bnd_len;
    for (u32 i = 0; i < r->nadmits; i++, n += 9) {
        p[n] = r->admits[i].slot;
        ss_w64(p + n + 1, r->admits[i].at);
    }
    send_msg(hr, to, RELAY_BOUNDARY, r->code, p, n);
}

static void set_boundary(HostRelay *hr, HrRoom *r, const u8 *payload, u32 len) {
    char c[8];
    if (len < 8 || len > HR_BOUNDARY_MAX) return;
    u64 tick = ss_r64(payload);
    if (r->bnd_ok && tick <= r->bnd_tick) return;
    memcpy(r->boundary, payload, len);
    r->bnd_len = len;
    r->bnd_tick = tick;
    r->bnd_idx = r->log_base + r->nlogs;
    if (r->bnd_idx - r->log_base > HR_LOG_LEAD) r->bnd_idx -= HR_LOG_LEAD;
    else r->bnd_idx = r->log_base;
    r->bnd_ok = true;
    u8 keep = 0;
    for (u32 i = 0; i < r->nadmits; i++)
        if (r->admits[i].at > tick) r->admits[keep++] = r->admits[i];
    r->nadmits = keep;
    hr_log(hr, "room %s: boundary at tick %llu (log from %u)", code_str(r->code, c), (unsigned long long)tick, r->bnd_idx);
    s32 ri = room_index(hr, r);
    for (u32 i = 0; i < HR_MAX_MEMBERS; i++)
        if (hr->members[i].used && hr->members[i].room == ri && hr->members[i].listener) send_boundary(hr, hr->members[i].who, r);
}

static void send_log(HostRelay *hr, HrPeer to, HrRoom *r, u32 idx) {
    if (idx < r->log_base || idx >= r->log_base + r->nlogs) return;
    u32 k = (r->log_head + (idx - r->log_base)) % hr->cfg.log_cap;
    u8 p[4 + RELAY_MAX_PAYLOAD];
    u32 n = r->log_len[k];
    ss_w32(p, idx);
    memcpy(p + 4, r->logs[k], n);
    send_msg(hr, to, RELAY_LOG, r->code, p, 4 + n);
}

static void retain(HostRelay *hr, HrRoom *r, const u8 *payload, u32 len) {
    char c[8];
    u32 cap = hr->cfg.log_cap;
    if (len > RELAY_MAX_PAYLOAD) return;   // (send_log hands a record back in one LOG: dispatch drops longer datagrams already)
    if (hr->log_bytes >= hr->cfg.log_byte_cap_total) {
        if (r->bnd_ok) {
            r->bnd_ok = false;
            hr_log(hr, "room %s: log retention off, the budget is spent", code_str(r->code, c));
        }
        return;
    }
    if (!r->logs) {
        r->logs = calloc(cap, sizeof *r->logs);
        r->log_len = calloc(cap, sizeof *r->log_len);
        if (!r->logs || !r->log_len) {
            free(r->logs);
            free(r->log_len);
            r->logs = NULL;
            r->log_len = NULL;
            return;
        }
    }
    u8 *rec = malloc(len ? len : 1);
    if (!rec) return;
    memcpy(rec, payload, len);
    // Make room in the ring first, then trim to the byte caps (retain's loop).
    if (r->nlogs == cap) {
        u32 k = r->log_head;
        r->log_bytes -= r->log_len[k];
        hr->log_bytes -= r->log_len[k];
        free(r->logs[k]);
        r->log_head = (r->log_head + 1) % cap;
        r->nlogs--;
        r->log_base++;
    }
    u32 k = (r->log_head + r->nlogs) % cap;
    r->logs[k] = rec;
    r->log_len[k] = len;
    r->nlogs++;
    r->log_bytes += len;
    hr->log_bytes += len;
    while (r->nlogs > 1 && r->log_bytes > hr->cfg.log_byte_cap) {
        u32 h0 = r->log_head;
        r->log_bytes -= r->log_len[h0];
        hr->log_bytes -= r->log_len[h0];
        free(r->logs[h0]);
        r->log_head = (r->log_head + 1) % cap;
        r->nlogs--;
        r->log_base++;
    }
    if (r->bnd_ok && r->log_base > r->bnd_idx) {
        r->bnd_ok = false;
        hr_log(hr, "room %s: the match outran the retained log; joiners wait for the next boundary", code_str(r->code, c));
    }
    u32 idx = r->log_base + r->nlogs - 1;
    s32 ri = room_index(hr, r);
    for (u32 i = 0; i < HR_MAX_MEMBERS; i++) {
        HrMember *m = &hr->members[i];
        if (m->used && m->room == ri && m->listener && m->want == idx) {
            send_log(hr, m->who, r, idx);
            m->want++;
        }
    }
}

static void handle_logreq(HostRelay *hr, HrMember *m, const RelayHdr *h) {
    if (h->payload_len < 4 || !m->listener) return;
    HrRoom *r = room_of(hr, m);
    r->touched = hr->now;
    u32 want = ss_r32(h->payload);
    if (want < r->log_base) want = r->log_base;
    u32 end = r->log_base + r->nlogs, sent = 0;
    for (u32 idx = want; idx < end && sent < HR_LOG_BATCH; idx++, sent++) send_log(hr, m->who, r, idx);
    m->want = want + sent;
}

// handleSeat (catchup.go): a listener takes the lane its room agreed on.
static void handle_seat(HostRelay *hr, HrPeer from, HrMember *m, const RelayHdr *h) {
    char c[8];
    if (h->payload_len < 1) return;
    HrRoom *r = room_of(hr, m);
    r->touched = hr->now;
    u8 lane = h->payload[0];
    if (!m->listener) {
        if (m->n == 1 && m->base == lane) send_joined(hr, from, r, m);
        return;
    }
    if (lane >= r->cap || r->slot_occ[lane]) {
        hr_log(hr, "room %s: lane %d asked for, refused", code_str(r->code, c), lane);
        send_refused(hr, from, r->code, r->cap, m->addr, RELAY_REFUSE_FULL);
        return;
    }
    r->slot_who[lane] = m->who;
    r->slot_occ[lane] = true;
    m->mask |= (u8)(1u << lane);
    m->base = lane;
    m->n = 1;
    m->listener = false;
    r->clients++;
    if (lane >= r->next) r->next = lane + 1;
    hr_log(hr, "room %s: a spectator seated in lane %d (its address %d stays)", code_str(r->code, c), lane, m->addr);
    send_joined(hr, from, r, m);
}

// ---- DATA, PING, dispatch (relay/main.go) -------------------------------------------------------------

static void handle_data(HostRelay *hr, HrMember *m, const RelayHdr *h, const u8 *raw, u32 len) {
    HrRoom *r = room_of(hr, m);
    if (h->dest == RELAY_DEST_LOG) {
        r->touched = hr->now;
        retain(hr, r, h->payload, h->payload_len);
        return;
    }
    if (h->dest >= RELAY_SPEC_BASE && h->dest - RELAY_SPEC_BASE < HR_MAX_SPECS) {
        s32 to = r->specs[h->dest - RELAY_SPEC_BASE];
        if (to < 0 || !hr->members[to].used || hr->members[to].room != m->room) return;
        r->touched = hr->now;
        send_raw(hr, hr->members[to].who, raw, len);
        return;
    }
    if (h->dest >= RELAY_MAX_SLOTS || !r->slot_occ[h->dest]) return;
    r->touched = hr->now;
    send_raw(hr, r->slot_who[h->dest], raw, len);
}

static void handle_ping(HostRelay *hr, HrPeer from, HrMember *m) {
    HrRoom *r = room_of(hr, m);
    r->touched = hr->now;
    if (m->listener) {
        send_boundary(hr, from, r);
        return;
    }
    if (r->started) send_start(hr, from, r);
}

// ECHO (relay_wire.h): the token and the sender's address back. A member's own round trip and its direct links are kept
// for the room screen; a joiner of a room with two or more other joiners hears their addresses, to probe them directly.
static void handle_echo(HostRelay *hr, HrPeer from, const RelayHdr *h) {
    if (h->payload_len < RELAY_ECHO_MIN) return;
    const u8 *p = h->payload;
    HrMember *m = member_of(hr, from);
    u8 a[11 + 7 * RELAY_MAX_SLOTS];
    memcpy(a, p, 4);
    relay_put_addr(a + 4, from.ip, from.port);
    a[10] = 0;
    u32 len = 11;
    if (m) {
        HrRoom *r = room_of(hr, m);
        r->touched = hr->now;
        m->rtt_ms = ss_r16(p + 4);
        m->links = 0;
        for (u32 i = 0; i < p[6] && 7u + 3u * (i + 1) <= h->payload_len; i++) {
            u8 s = p[7 + 3 * i];
            if (s >= RELAY_MAX_SLOTS) continue;
            m->links |= (u8)(1u << s);
            m->link_ms[s] = ss_r16(p + 8 + 3 * i);
        }
        // the other joiners (not the host: lane 0, the app that made the room; not spectators), in a room of 3 or more
        u32 joiners = 0;
        for (u32 k = 0; k < HR_MAX_MEMBERS; k++) {
            const HrMember *o = &hr->members[k];
            joiners += o->used && o->room == m->room && !o->listener && o->base != 0;
        }
        if (!m->listener && m->base != 0 && joiners >= 2)
            for (u32 k = 0; k < HR_MAX_MEMBERS && a[10] < RELAY_MAX_SLOTS; k++) {
                const HrMember *o = &hr->members[k];
                if (!o->used || o == m || o->room != m->room || o->listener || o->base == 0) continue;
                u8 *e = a + 11 + 7 * a[10];
                e[0] = o->base;
                relay_put_addr(e + 1, o->who.ip, o->who.port);
                a[10]++;
            }
        len = 11 + 7u * a[10];
    }
    send_msg(hr, from, RELAY_ECHO, h->room, a, len);
}

static void dispatch(HostRelay *hr, HrPeer from, const u8 *raw, u32 len) {
    RelayHdr h;
    hr->st.rx++;
    // No client sends more than RELAY_MAX_PACKET (relay_wrap), and the standalone relay reads no more (relay/main.go readUDP):
    // a longer datagram is dropped whole, so nothing past it is routed or retained (a retained record goes back in one LOG,
    // send_log's buffer: one longer than RELAY_MAX_PAYLOAD overran it)
    if (len > RELAY_MAX_PACKET || !relay_unpack(raw, len, &h)) {
        hr->st.dropped++;
        return;
    }
    if (h.kind == RELAY_CREATE) {
        handle_create(hr, from, &h);
        return;
    }
    if (h.kind == RELAY_JOIN) {
        handle_join(hr, from, &h);
        return;
    }
    if (h.kind == RELAY_ECHO) {   // (anyone: a joiner measures before it is in)
        if (member_of(hr, from)) member_of(hr, from)->last_ms = hr->now;
        handle_echo(hr, from, &h);
        return;
    }
    HrMember *m = member_of(hr, from);
    if (!m || room_of(hr, m)->code != h.room) {
        // A kicked member hears why on its next datagram, so its client can say so.
        HrRoom *r = find_room(hr, h.room);
        s32 b = r ? ban_index(r, from) : -1;
        if (b >= 0 && h.kind != RELAY_LEAVE && hr->now - r->banned_told[b] >= 100) {
            r->banned_told[b] = hr->now;
            send_refused(hr, from, r->code, r->cap, 0, RELAY_REFUSE_KICKED);
        }
        hr->st.dropped++;
        return;
    }
    m->last_ms = hr->now;
    switch (h.kind) {
    case RELAY_DATA: handle_data(hr, m, &h, raw, len); break;
    case RELAY_ACTIVATE_REQ: handle_activate_req(hr, from, m); break;
    case RELAY_HERE: handle_here(hr, from, m, &h); break;
    case RELAY_LEAVE: member_leave(hr, m, "left"); break;
    case RELAY_PING: handle_ping(hr, from, m); break;
    case RELAY_BOUNDARY:
        if (!m->listener) {
            room_of(hr, m)->touched = hr->now;
            set_boundary(hr, room_of(hr, m), h.payload, h.payload_len);
        }
        break;
    case RELAY_LOGREQ: handle_logreq(hr, m, &h); break;
    case RELAY_SEAT: handle_seat(hr, from, m, &h); break;
    default: break;
    }
}

static void sweep(HostRelay *hr) {
    limiter_sweep(hr);
    for (u32 i = 0; i < HR_MAX_ROOMS; i++) {
        HrRoom *r = &hr->rooms[i];
        if (!r->used) continue;
        if (hr->now - r->touched >= hr->cfg.idle_ms) {
            collect_room(hr, r, "idle");
            continue;
        }
        HrAct *a = pending_act(r);
        if (a && hr->now - a->created >= hr->cfg.act_deadline_ms) force_activation(hr, r, a);
    }
}

// ---- the socket and the thread ------------------------------------------------------------------------

static void service_locked(HostRelay *hr, u64 now_ms) {
    hr->now = now_ms;
    u8 buf[RELAY_RX_BUFFER];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = (socklen_t)sizeof from;
        long n = (long)recvfrom(HR_SOCK(hr->fd), (char *)buf, (int)sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n < 0) break;
        if (fl < (socklen_t)sizeof from || from.sin_family != AF_INET) continue;
        HrPeer p = { from.sin_addr.s_addr, from.sin_port };
        dispatch(hr, p, buf, (u32)n);
    }
    if (now_ms >= hr->next_sweep) {
        sweep(hr);
        hr->next_sweep = now_ms + hr->cfg.sweep_ms;
    }
}

static void wait_readable(HostRelay *hr, u32 wait_ms) {
    if (!wait_ms) return;
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(HR_SOCK(hr->fd), &rd);
    struct timeval tv = { (long)(wait_ms / 1000), (long)(wait_ms % 1000) * 1000 };
    select((int)hr->fd + 1, &rd, NULL, NULL, &tv);
}

void hostrelay_service(HostRelay *hr, u64 now_ms, u32 wait_ms) {
    wait_readable(hr, wait_ms);
    pthread_mutex_lock(&hr->mu);
    service_locked(hr, now_ms);
    pthread_mutex_unlock(&hr->mu);
}

static void *thread_main(void *arg) {
    HostRelay *hr = arg;
    while (!hr->stop) {
        // Wakes at once on a datagram; the timeout only bounds how long a stop or a sweep waits.
        wait_readable(hr, 50);
        pthread_mutex_lock(&hr->mu);
        service_locked(hr, hr_now_ms());
        pthread_mutex_unlock(&hr->mu);
    }
    return NULL;
}

HostRelay *hostrelay_start(const HostRelayConfig *cfg, char *err, size_t errlen) {
    HostRelay *hr = calloc(1, sizeof *hr);
    if (!hr) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    hr->cfg = *cfg;
    HostRelayConfig *c = &hr->cfg;
    if (!c->port) c->port = HOSTRELAY_DEFAULT_PORT;
    if (!c->port_tries) c->port_tries = 16;
    if (!c->max_rooms) c->max_rooms = 1;
    if (!c->max_specs || c->max_specs > HR_MAX_SPECS) c->max_specs = HR_MAX_SPECS;
    if (c->max_rooms > HR_MAX_ROOMS) c->max_rooms = HR_MAX_ROOMS;
    if (!c->sweep_ms) c->sweep_ms = HR_DEF_SWEEP_MS;
    if (!c->idle_ms) c->idle_ms = HR_DEF_IDLE_MS;
    if (!c->act_deadline_ms) c->act_deadline_ms = HR_DEF_ACT_DEADLINE_MS;
    if (!c->log_cap) c->log_cap = HR_DEF_LOG_CAP;
    if (!c->log_byte_cap) c->log_byte_cap = HR_DEF_LOG_BYTES;
    if (!c->log_byte_cap_total) c->log_byte_cap_total = HR_DEF_LOG_BYTES_TOTAL;
    if (!c->create_burst) c->create_burst = HR_DEF_CREATE_BURST;
    if (!c->create_per_ksec) c->create_per_ksec = HR_DEF_CREATE_PER_KSEC;
    c->bind_ip = NULL; // (not kept: the caller's string)
    c->password = NULL;
    if (cfg->password) snprintf(hr->password, sizeof hr->password, "%s", cfg->password);

    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (cfg->bind_ip && cfg->bind_ip[0] && inet_pton(AF_INET, cfg->bind_ip, &a.sin_addr) != 1) {
        snprintf(err, errlen, "bad bind address '%s'", cfg->bind_ip);
        free(hr);
        return NULL;
    }
    hr->fd = HR_BAD_SOCKET;
    if (!hr_sock_startup()) {
        snprintf(err, errlen, "the network is unavailable");
        free(hr);
        return NULL;
    }
    for (u32 t = 0; t < c->port_tries && hr->fd == HR_BAD_SOCKET; t++) {
        u32 port = (u32)c->port + t;
        if (port > 65535) break;
        intptr_t fd = (intptr_t)socket(AF_INET, SOCK_DGRAM, 0);
        if (fd == HR_BAD_SOCKET) break;
        a.sin_port = htons((u16)port);
        if (bind(HR_SOCK(fd), (const struct sockaddr *)&a, sizeof a) != 0) {
            hr_closesock(fd);
            continue;
        }
        int rcv = 4 << 20; // a room's bursts between two wakes (netsock_udp.c's reason)
        setsockopt(HR_SOCK(fd), SOL_SOCKET, SO_RCVBUF, (const char *)&rcv, (socklen_t)sizeof rcv);
        hr_nonblocking(fd);
        hr->fd = fd;
        hr->port = (u16)port;
    }
    if (hr->fd == HR_BAD_SOCKET) {
        snprintf(err, errlen, "no free UDP port in %u..%u", (unsigned)c->port, (unsigned)(c->port + c->port_tries - 1));
        free(hr);
        return NULL;
    }
    pthread_mutex_init(&hr->mu, NULL);
    hr->now = c->manual ? 0 : hr_now_ms(); // (manual: the caller's clock, whatever its origin)
    hr->next_sweep = c->manual ? 0 : hr->now + c->sweep_ms;
    if (!c->manual) {
        if (pthread_create(&hr->thread, NULL, thread_main, hr) != 0) {
            snprintf(err, errlen, "cannot start the relay thread");
            hr_closesock(hr->fd);
            pthread_mutex_destroy(&hr->mu);
            free(hr);
            return NULL;
        }
        hr->threaded = true;
    }
    hr_log(hr, "listening on UDP %u%s", (unsigned)hr->port, hr->password[0] ? " (password set)" : "");
    return hr;
}

void hostrelay_stop(HostRelay *hr) {
    if (!hr) return;
    hr->stop = true;
    if (hr->threaded) pthread_join(hr->thread, NULL);
    for (u32 i = 0; i < HR_MAX_ROOMS; i++)
        if (hr->rooms[i].used) free_room_logs(hr, &hr->rooms[i]);
    hr_closesock(hr->fd);
    pthread_mutex_destroy(&hr->mu);
    free(hr);
}

u16 hostrelay_port(const HostRelay *hr) { return hr->port; }

void hostrelay_set_password(HostRelay *hr, const char *password) {
    pthread_mutex_lock(&hr->mu);
    snprintf(hr->password, sizeof hr->password, "%s", password ? password : "");
    for (u32 i = 0; i < HR_MAX_ROOMS; i++)
        if (hr->rooms[i].used) snprintf(hr->rooms[i].password, sizeof hr->rooms[i].password, "%s", hr->password);
    pthread_mutex_unlock(&hr->mu);
}

bool hostrelay_kick(HostRelay *hr, u32 room, u8 slot) {
    char c[8];
    bool done = false;
    pthread_mutex_lock(&hr->mu);
    HrRoom *r = room ? find_room(hr, room) : NULL;
    for (u32 i = 0; i < HR_MAX_ROOMS && !r && !room; i++)
        if (hr->rooms[i].used) r = &hr->rooms[i];
    if (r) {
        s32 mi = -1;
        if (slot < RELAY_MAX_SLOTS && r->slot_occ[slot]) {
            HrMember *m = member_of(hr, r->slot_who[slot]);
            if (m) mi = member_index(hr, m);
        } else if (slot >= RELAY_SPEC_BASE && slot - RELAY_SPEC_BASE < HR_MAX_SPECS) {
            mi = r->specs[slot - RELAY_SPEC_BASE];
        }
        if (mi >= 0 && hr->members[mi].used) {
            HrMember *m = &hr->members[mi];
            HrPeer who = m->who;
            u32 code = r->code;
            u8 cap = r->cap;
            if (r->nbanned < HR_BANS) r->banned_told[r->nbanned] = hr->now, r->banned[r->nbanned++] = who;
            hr_log(hr, "room %s: slot %d kicked", code_str(code, c), slot);
            member_leave(hr, m, "was kicked");
            send_refused(hr, who, code, cap, 0, RELAY_REFUSE_KICKED);
            done = true;
        }
    }
    pthread_mutex_unlock(&hr->mu);
    return done;
}

bool hostrelay_start_room(HostRelay *hr, u32 room) {
    bool done = false;
    pthread_mutex_lock(&hr->mu);
    HrRoom *r = room ? find_room(hr, room) : NULL;
    for (u32 i = 0; i < HR_MAX_ROOMS && !r && !room; i++)
        if (hr->rooms[i].used) r = &hr->rooms[i];
    if (r && !r->started && r->clients >= 2) {
        r->wait = r->clients;
        room_start(hr, r);
        done = true;
    }
    pthread_mutex_unlock(&hr->mu);
    return done;
}

u32 hostrelay_rooms(HostRelay *hr, HostRelayRoom *out, u32 max) {
    u32 n = 0;
    pthread_mutex_lock(&hr->mu);
    for (u32 i = 0; i < HR_MAX_ROOMS; i++) {
        HrRoom *r = &hr->rooms[i];
        if (!r->used) continue;
        if (n < max) {
            HostRelayRoom *o = &out[n];
            memset(o, 0, sizeof *o);
            o->code = r->code, o->cap = r->cap, o->wait = r->wait, o->clients = r->clients;
            o->started = r->started, o->has_password = r->password[0] != 0;
            for (u32 k = 0; k < HR_MAX_MEMBERS && o->nmembers < 16; k++) {
                HrMember *m = &hr->members[k];
                if (!m->used || m->room != (s32)i) continue;
                HostRelayMember *om = &o->members[o->nmembers++];
                om->base = m->base, om->n = m->n, om->mask = m->mask, om->addr = m->addr, om->listener = m->listener;
                om->last_ms = m->last_ms;
                om->rtt_ms = m->rtt_ms;
                om->links = m->links;
                memcpy(om->link_ms, m->link_ms, sizeof om->link_ms);
                struct in_addr ia;
                ia.s_addr = m->who.ip;
                inet_ntop(AF_INET, &ia, om->ip, sizeof om->ip);
                om->port = ntohs(m->who.port);
            }
        }
        n++;
    }
    pthread_mutex_unlock(&hr->mu);
    return n;
}

HostRelayStats hostrelay_stats(HostRelay *hr) {
    pthread_mutex_lock(&hr->mu);
    HostRelayStats s = hr->st;
    s.rooms = room_count(hr);
    s.log_bytes = hr->log_bytes;
    pthread_mutex_unlock(&hr->mu);
    return s;
}
