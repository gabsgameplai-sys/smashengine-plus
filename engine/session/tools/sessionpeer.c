// sessionpeer — a headless netplay peer: the whole M3 transport path with the mock sim standing in
// for World (FRONTEND §3.8 M3, before M0/M1 give it a real match to play).
//
//   room:   sessionpeer --host-room PORT [--slots 4] [--wait 2] [--code-file PATH]   (this peer hosts the room,
//           hostrelay.h, and joins it over loopback)        |  sessionpeer --relay HOST:PORT --room CODE|-  (joins it)
//   direct: sessionpeer --host PORT            |  sessionpeer --join IP:PORT        (two peers)
//   common: [--ticks N] [--delay N] [--record PATH]
//           [--mutate] [--no-sync] [--unpaced] [--timeout SEC]
//   replay: sessionpeer --replay PATH
//
// Sequence: lobby (the room's CREATE/JOIN until START, or the direct socket) -> handshake (build id,
// content hash) -> the rollback session over the mock sim, seeded from START's seed, at
// 60 Hz -> a drain so peers confirm each other's last ticks -> one RESULT line.
//
// Exit status: 0 clean, 2 desync latched, 1 anything else (handshake refused, timeout, I/O).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../assets.h"
#include "../hostrelay.h"
#include "../netsock.h"
#include "../relay_client.h"
#include "../replay.h"
#include "../session.h"
#include "../tests/mock_sim.h"

#ifdef _WIN32
#include <windows.h>
static u64 now_ms(void) { return (u64)GetTickCount64(); }
static void sleep_ms(u32 ms) { Sleep(ms); }
#else
#include <time.h>
static u64 now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u;
}
static void sleep_ms(u32 ms) {
    struct timespec ts = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}
#endif

#define BUILD_ID 0x534d534553530001ULL // bump when the session wire or the mock sim changes

typedef struct Peer {
    bool relay;
    NetSock sock;
    RelayClient rc;
    s32 me;
    Handshake hs;
    bool host;
    Session *s;
    FILE *rec_file;
    ReplayWriter rec;
    bool recording;
} Peer;

static Peer P;

static void out_payload(s32 dest, const u8 *buf, u32 len) {
    if (P.relay) relay_client_send_data(&P.rc, dest < 0 ? (u8)RELAY_DEST_LOG : (u8)dest, buf, len);
    else if (dest >= 0) netsock_send(&P.sock, buf, len); // direct: one peer, no log to retain
}

static void hook_send(void *user, s32 src, s32 dest, const u8 *buf, u32 len) {
    (void)user; (void)src;
    out_payload(dest, buf, len);
}

static void pre_send(void *user, s32 dest, const u8 *buf, u32 len) {
    (void)user;
    out_payload(dest, buf, len);
}

static void hook_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes) {
    (void)user;
    if (P.recording) replay_tick(&P.rec, tick, sum, in, lanes);
}

static void dispatch(const u8 *buf, u32 len) {
    if (net_is_packet(buf, len)) {
        if (P.s) session_recv(P.s, buf, len);
    } else if (hs_is_packet(buf, len)) {
        hs_recv(&P.hs, buf, len);
    }
}

static void on_data(void *user, u8 dest, const u8 *payload, u32 len) {
    (void)user; (void)dest;
    dispatch(payload, len);
}

static void pump(void) {
    if (P.relay) {
        relay_client_poll(&P.rc, now_ms());
    } else {
        u8 buf[RELAY_RX_BUFFER];
        s32 n;
        while ((n = netsock_recv(&P.sock, buf, sizeof(buf))) >= 0) dispatch(buf, (u32)n);
    }
}

static int usage(void) {
    fprintf(stderr, "usage: sessionpeer (--host-room PORT | --relay HOST:PORT --room CODE|- | --host PORT | --join IP:PORT | --replay PATH) [options]\n");
    return 1;
}

static u8 *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    rewind(f);
    u8 *d = (u8 *)malloc(l > 0 ? (size_t)l : 1);
    *n = d ? fread(d, 1, (size_t)l, f) : 0;
    fclose(f);
    return d;
}

static void rebuild(void *user, const ReplayHeader *h, void *sim) {
    (void)user;
    mock_init((MockSim *)sim, 0, (u32)h->seed);
}

static int do_replay(const char *path) {
    size_t n;
    u8 *d = read_file(path, &n);
    if (!d) { fprintf(stderr, "replay: cannot read %s\n", path); return 1; }
    MockSim m;
    MockState scratch;
    ReplayResult r = replay_verify(d, n, &mock_iface, &m, &scratch, rebuild, NULL);
    printf("REPLAY status=%s ticks=%llu first_bad=%llu\n", replay_status_name(r.status),
           (unsigned long long)r.ticks_replayed, (unsigned long long)r.first_bad_tick);
    free(d);
    return (r.status == REPLAY_OK || r.status == REPLAY_OK_UNCLOSED) ? 0 : 1;
}

int main(int argc, char **argv) {
    const char *relay = NULL, *room = NULL, *join = NULL, *code_file = NULL, *record = NULL;
    bool create = false, mutate = false, unpaced = false, sync = true;
    u32 host_port = 0, room_port = 0, slots = 4, wait = 2, timeout_s = 120;
    u64 ticks = 1800;
    s32 delay = NET_DEFAULT_DELAY;
    memset(&P, 0, sizeof(P));
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--relay") && v) relay = v, ++i;
        else if (!strcmp(a, "--host-room") && v) room_port = (u32)atoi(v), create = true, ++i;
        else if (!strcmp(a, "--room") && v) room = v, ++i;
        else if (!strcmp(a, "--host") && v) host_port = (u32)atoi(v), ++i;
        else if (!strcmp(a, "--join") && v) join = v, ++i;
        else if (!strcmp(a, "--slots") && v) slots = (u32)atoi(v), ++i;
        else if (!strcmp(a, "--wait") && v) wait = (u32)atoi(v), ++i;
        else if (!strcmp(a, "--code-file") && v) code_file = v, ++i;
        else if (!strcmp(a, "--ticks") && v) ticks = (u64)atoll(v), ++i;
        else if (!strcmp(a, "--delay") && v) delay = atoi(v), ++i;
        else if (!strcmp(a, "--record") && v) record = v, ++i;
        else if (!strcmp(a, "--mutate")) mutate = true;
        else if (!strcmp(a, "--no-sync")) sync = false;
        else if (!strcmp(a, "--unpaced")) unpaced = true;
        else if (!strcmp(a, "--timeout") && v) timeout_s = (u32)atoi(v), ++i;
        else if (!strcmp(a, "--replay") && v) return do_replay(v);
        else return usage();
    }

    // ---- lobby ----
    u64 seed = 0x5eed1234u;
    s32 streams = 2, lanes = 2;
    u64 deadline = now_ms() + (u64)timeout_s * 1000u;
    HostRelay *hr = NULL;
    char room_addr[32];
    if (room_port) {   // this peer hosts the room: the room server on its own thread, joined over loopback like anyone
        HostRelayConfig hc;
        memset(&hc, 0, sizeof(hc));
        hc.port = (u16)room_port;
        hc.quiet = true;
        char herr[160];
        if (!(hr = hostrelay_start(&hc, herr, sizeof(herr)))) { fprintf(stderr, "cannot host a room: %s\n", herr); return 1; }
        printf("HOSTING on UDP %u\n", (unsigned)hostrelay_port(hr));
        fflush(stdout);
        snprintf(room_addr, sizeof(room_addr), "127.0.0.1:%u", (unsigned)hostrelay_port(hr));
        relay = room_addr;
    }
    if (relay) {
        char host[256], port[16] = RELAY_DEFAULT_PORT;
        snprintf(host, sizeof(host), "%s", relay);
        char *colon = strrchr(host, ':');
        if (colon) { *colon = '\0'; snprintf(port, sizeof(port), "%s", colon + 1); }
        if (!netsock_open_relay(&P.sock, host, port)) { fprintf(stderr, "cannot reach %s\n", relay); return 1; }
        P.relay = true;
        relay_client_init(&P.rc, &P.sock);
        P.rc.on_data = on_data;
        if (create) {
            relay_client_create(&P.rc, 1, (u8)slots, (u8)wait);
        } else {
            u32 code = 0;   // (- : the host's only room)
            if (!room || (strcmp(room, "-") && !relay_code_decode(room, &code))) { fprintf(stderr, "bad room code\n"); return 1; }
            relay_client_join(&P.rc, code, 1);
        }
        bool announced = false;
        while (P.rc.state != RC_STARTED) {
            pump();
            if (P.rc.state == RC_REFUSED || P.rc.state == RC_LISTENER) { fprintf(stderr, "the room refused us (or it already started)\n"); return 1; }
            if (P.rc.state == RC_SEATED && !announced) {
                char c[RELAY_CODE_LEN + 1];
                relay_code_encode(P.rc.room, c);
                printf("ROOM %s slot %u\n", c, P.rc.joined.base);
                fflush(stdout);
                if (code_file) { FILE *f = fopen(code_file, "w"); if (f) { fprintf(f, "%s\n", c); fclose(f); } }
                announced = true;
            }
            if (now_ms() > deadline) { fprintf(stderr, "timeout in lobby\n"); return 1; }
            sleep_ms(5);
        }
        P.me = P.rc.joined.base;
        streams = P.rc.start.occupied;
        lanes = P.rc.start.cap;
        seed = P.rc.start.seed;
    } else if (host_port || join) {
        if (join) {
            char ip[64];
            snprintf(ip, sizeof(ip), "%s", join);
            char *colon = strrchr(ip, ':');
            if (!colon) return usage();
            *colon = '\0';
            if (!netsock_open_direct(&P.sock, 0, ip, (u16)atoi(colon + 1))) return 1;
            P.me = 1;
        } else {
            if (!netsock_open_direct(&P.sock, (u16)host_port, NULL, 0)) { fprintf(stderr, "cannot bind %u\n", host_port); return 1; }
            P.me = 0;
        }
    } else {
        return usage();
    }
    P.host = P.me == 0;
    printf("SEATED stream %d of %d (lanes %d) seed %016llx\n", P.me, streams, lanes, (unsigned long long)seed);
    fflush(stdout);

    // ---- handshake ----
    // This peer's "import" stands in as a fixed synthetic blob identity.
    ContentId content = { 0x4d6f636b53696dULL, 1 };
    u8 peers_mask = (u8)((1u << streams) - 1);
    // Direct mode: the host has nowhere to send until the joiner's first datagram teaches it.
    hs_init(&P.hs, P.me, peers_mask, BUILD_ID, content);
    P.hs.send = pre_send;
    while (!hs_done(&P.hs)) {
        pump();
        hs_poll(&P.hs, now_ms());
        if (now_ms() > deadline) { fprintf(stderr, "timeout in handshake\n"); return 1; }
        sleep_ms(2);
    }
    if (P.hs.verdict != HS_OK) {
        printf("REFUSED %s (stream %d)\n", hs_verdict_name(P.hs.verdict), P.hs.bad_stream);
        return 1;
    }
    // ---- the session ----
    MockSim sim;
    mock_init(&sim, P.me, (u32)(seed ^ (seed >> 32)));
    if (mutate) { sim.mode = MOCK_NONDET; sim.instance = 1; sim.corrupt_from = ticks / 3; }
    SessionConfig c;
    session_config_defaults(&c);
    c.lanes = lanes;
    c.streams = streams;
    c.local_stream = P.me;
    c.delay = delay;
    c.time_sync = sync;
    c.listener_every = P.relay ? 4 : 0; // slosh's log schedule: the room retains it for late joiners
    SessionHooks h = { .send = hook_send, .confirmed = hook_confirmed };
    P.s = session_create(&c, &mock_iface, &sim, &h);
    if (!P.s) { fprintf(stderr, "session_create failed\n"); return 1; }
    if (record) {
        P.rec_file = fopen(record, "wb");
        ReplayHeader rh = { .lanes = (u32)lanes, .seed = (u32)(seed ^ (seed >> 32)), .build_id = BUILD_ID,
                            .assets_hash = content.hash, .tick0_checksum = P.s->tick0_sum };
        P.recording = P.rec_file && replay_begin(&P.rec, &rh, P.rec_file);
    }

    u64 t0 = now_ms(), frame = 0, drain_until = 0;
    for (;;) {
        pump();
        PadFrame local[NET_MAX_STREAMS];
        memset(local, 0, sizeof(local));
        local[P.me] = mock_script(P.me, net_next_local_tick(&P.s->net, P.me));
        session_frame(P.s, local, P.s->tick < ticks);
        frame++;
        u64 t = now_ms();
        if (P.s->tick >= ticks && P.s->net.ck_noted_thru >= ticks) {
            // Keep talking for a second: the other peers still need our acks and checksums.
            if (!drain_until) drain_until = t + 1000;
            else if (t >= drain_until) break;
        }
        if (t > deadline) { fprintf(stderr, "timeout at tick %llu (confirmed %llu)\n", (unsigned long long)P.s->tick, (unsigned long long)P.s->net.ck_noted_thru); break; }
        if (unpaced) sleep_ms(1);
        else {
            u64 due = t0 + (frame * 1000u) / 60u;
            if (due > t) sleep_ms((u32)(due - t));
        }
    }
    if (P.recording) { replay_end(&P.rec); fclose(P.rec_file); }
    if (P.relay) relay_client_leave(&P.rc);
    u64 sum = 0;
    snap_sum(&P.s->ring, ticks, &sum);
    NetState *n = &P.s->net;
    printf("RESULT tick=%llu confirmed=%llu checksum=%016llx desync=%d desync_tick=%llu rollbacks=%llu resim=%llu "
           "max_depth=%llu stalls=%llu holds=%llu ck_ok=%llu pkt_in=%llu pkt_out=%llu seconds=%.1f\n",
           (unsigned long long)P.s->tick, (unsigned long long)n->ck_noted_thru, (unsigned long long)sum, n->desynced ? 1 : 0,
           (unsigned long long)n->desync_tick, (unsigned long long)n->st_rollbacks, (unsigned long long)P.s->st_resim_ticks,
           (unsigned long long)P.s->st_max_depth, (unsigned long long)P.s->st_stalls, (unsigned long long)P.s->st_holds,
           (unsigned long long)n->st_ck_ok, (unsigned long long)n->st_pkt_in, (unsigned long long)n->st_pkt_out,
           (double)(now_ms() - t0) / 1000.0);
    int rc = n->desynced ? 2 : (n->ck_noted_thru >= ticks ? 0 : 1);
    session_destroy(P.s);
    netsock_close(&P.sock);
    if (hr) {   // (the room outlives this peer a little: the others may still be draining through it)
        sleep_ms(2000);
        hostrelay_stop(hr);
    }
    return rc;
}
