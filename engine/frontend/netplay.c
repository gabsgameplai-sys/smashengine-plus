// netplay.c — see netplay.h.
#include "netplay.h"
#include "packlib.h"

#include "picks.h"
#include "spectate.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
u64 netplay_now_ms(void) { return (u64)GetTickCount64(); }
u64 netplay_now_ns(void)
{
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (u64)((double)c.QuadPart * (1e9 / (double)f.QuadPart));
}
void netplay_sleep_ms(u32 ms) { Sleep(ms); }
#else
#include <time.h>
u64 netplay_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u;
}
u64 netplay_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}
void netplay_sleep_ms(u32 ms)
{
    struct timespec ts = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}
#endif

#include "applog.h"
#include "desyncdump.h"
#include "gamedata.h"
#include "importq.h"
#include "report.h"
#include "sm_cache.h"

#define PRE_SESSION_TIMEOUT_MS 60000u

const char *netplay_phase_name(NetplayPhase p)
{
    switch (p) {
    case NP_LOBBY: return "lobby";
    case NP_HANDSHAKE: return "handshake";
    case NP_CONTENT: return "content";
    case NP_PLAYING: return "playing";
    case NP_FAILED: return "failed";
    case NP_CLOSED: return "closed";
    case NP_CATCHUP: return "catching up";
    }
    return "?";
}

void netplay_build_mismatch(u64 theirs, bool host, char *out, size_t n)
{
    // The ids count up (netplay.h's history): a smaller one is an older build.
    unsigned ours = (unsigned)(NETPLAY_BUILD_ID & 0xFFFFu), other = (unsigned)(theirs & 0xFFFFu);
    if (host)
        snprintf(out, n, ours < other ? "your build (%02x) is older than the host's (%02x) - update smashengine"
                                      : "your build (%02x) is newer than the host's (%02x) - the host needs to update", ours, other);
    else if (ours < other)
        snprintf(out, n, "your build (%02x) is older than a player's (%02x) - update smashengine", ours, other);
    else
        snprintf(out, n, "a player's build (%02x) is older than yours (%02x) - they need to update", other, ours);
}

static void fail(Netplay *np, const char *msg)
{
    np->phase = NP_FAILED;
    snprintf(np->status, sizeof np->status, "%s", msg);
    fprintf(stderr, "netplay: %s\n", msg);
}
void np_fail(Netplay *np, const char *msg);
void np_fail(Netplay *np, const char *msg) { fail(np, msg); }

// --- transport -------------------------------------------------------------------------------------

// --- away: the peers keep hearing from this one through a long frame -----------------------------------
//
// A frame of the app can take seconds (a load from a slow drive, a cold import cache: 43 s once on a PC whose games are on a
// USB disk). The peers take a stream they haven't heard from for NETPLAY_SILENCE_MS as gone (leave_step) and play on without
// it; the host waits at the LOADING barrier only for streams still in the room. So while netplay_frame hasn't run for
// NETPLAY_AWAY_MS, a thread sends each peer an "SMKA" datagram every NETPLAY_AWAY_MS / 2 (u32 magic, u8 version 1, u8 from):
// the peer counts it as hearing from this stream (dispatch) and nothing else. It sends only (the datagrams that come in
// wait for the frame), through the transport under `mu`, which netplay_frame holds throughout and every other send or receive
// of the main thread takes too (the thread only tries it); it reads only what the main thread publishes for it (`on`, `to`,
// `pumped`, `state`). Liveness only: no input, no tick, nothing the session sees.
//
// The datagram (u32 magic, u8 version 1, u8 from, u8 state, u16 ms) says what the peer is doing, for the others' pause screen
// (netplay_gap): NP_GAP_BUSY (a long frame), NP_GAP_LOADING (one in a match's LOADING), or, sent by the main thread itself,
// NP_GAP_RESUMING with the milliseconds its countdown has left (the others hold for it too, so the room resumes together).

#define AWAY_MAGIC 0x414B4D53u   // "SMKA"
#define AWAY_SIZE 9

struct NpAway {
    pthread_t th;
    pthread_mutex_t mu;          // the transport (recursive: a receive's dispatch sends)
    bool started;
    atomic_bool quit, on;        // on: a seated player in play (NP_PLAYING), so there is a room to stay in
    atomic_uint to;              // the streams to keep hearing from this one (a bit each)
    atomic_ullong pumped;        // netplay_now_ms() of the last netplay_frame
    atomic_uint sent;            // datagrams sent (the log line once it's back)
    atomic_uint me;              // this peer's stream
    atomic_uint state;           // what it says it is doing (NP_GAP_BUSY or NP_GAP_LOADING)
    atomic_ullong blackout;      // a test's network outage: nothing goes out before this netplay_now_ms()
};

static void away_make(u8 *b, s32 from, u8 state, u32 ms)
{
    ss_w32(b, AWAY_MAGIC);
    b[4] = 1, b[5] = (u8)from, b[6] = state;
    ss_w16(b + 7, (u16)(ms > 0xFFFFu ? 0xFFFFu : ms));
}

static void out_raw_locked(Netplay *np, s32 dest, const u8 *buf, u32 len)
{
    if (np->blackout_until && np->now < np->blackout_until) return;   // (a test's outage)
    if (np->cfg.mode == NP_LOOP) np->cfg.loop_send(np->cfg.loop_user, dest, buf, len);
    else if (np->relay) relay_client_send_data(&np->rc, dest < 0 ? (u8)RELAY_DEST_LOG : (u8)dest, buf, len);
    else if (dest >= 0 && dest < NET_MAX_STREAMS) netsock_send(&np->sock, buf, len); // direct: one peer, nothing to retain
}

static void out_raw(Netplay *np, s32 dest, const u8 *buf, u32 len)
{
    if (np->away) pthread_mutex_lock(&np->away->mu);
    out_raw_locked(np, dest, buf, len);
    if (np->away) pthread_mutex_unlock(&np->away->mu);
}

static bool away_is_packet(const u8 *buf, u32 len) { return len >= AWAY_SIZE && ss_r32(buf) == AWAY_MAGIC && buf[4] == 1; }

static void *away_main(void *user)
{
    Netplay *np = user;
    struct NpAway *w = np->away;
    u64 next = 0;
    while (!atomic_load(&w->quit)) {
        netplay_sleep_ms(NETPLAY_AWAY_MS / 5);
        const u64 now = netplay_now_ms();
        if (!atomic_load(&w->on) || now < atomic_load(&w->pumped) + NETPLAY_AWAY_MS || now < next) continue;
        next = now + NETPLAY_AWAY_MS / 2;
        if (now < atomic_load(&w->blackout)) continue;
        u8 b[AWAY_SIZE];
        away_make(b, (s32)atomic_load(&w->me), (u8)atomic_load(&w->state), 0);
        const u32 to = atomic_load(&w->to);
        if (pthread_mutex_trylock(&w->mu)) continue;   // (the main thread is in a frame or a send: it is back)
        for (s32 g = 0; g < NET_MAX_STREAMS; g++)
            if (to >> g & 1u) out_raw_locked(np, g, b, sizeof b), atomic_fetch_add(&w->sent, 1u);
        pthread_mutex_unlock(&w->mu);
    }
    return NULL;
}

// (netplay_create, the network modes: the loopback tests' router delivers in order on one thread)
static void away_start(Netplay *np)
{
    struct NpAway *w = calloc(1, sizeof *w);
    if (!w) return;
    pthread_mutexattr_t at;
    pthread_mutexattr_init(&at);
    pthread_mutexattr_settype(&at, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&w->mu, &at);
    pthread_mutexattr_destroy(&at);
    atomic_init(&w->quit, false), atomic_init(&w->on, false), atomic_init(&w->to, 0u);
    atomic_init(&w->pumped, netplay_now_ms()), atomic_init(&w->sent, 0u), atomic_init(&w->me, 0u);
    atomic_init(&w->state, (unsigned)NP_GAP_BUSY), atomic_init(&w->blackout, 0ull);
    np->away = w;
    if (pthread_create(&w->th, NULL, away_main, np)) {   // (none: a long frame may cost the room this peer, as before)
        pthread_mutex_destroy(&w->mu);
        free(w);
        np->away = NULL;
        return;
    }
    w->started = true;
}

static void away_stop(Netplay *np)
{
    struct NpAway *w = np->away;
    if (!w) return;
    atomic_store(&w->quit, true);
    if (w->started) pthread_join(w->th, NULL);
    pthread_mutex_destroy(&w->mu);
    free(w);
    np->away = NULL;
}

// The end of netplay_frame: what the thread may send, and when the frame last ran. A frame that comes back after the thread
// spoke says how long it was away.
static void away_publish(Netplay *np)
{
    struct NpAway *w = np->away;
    if (!w) return;
    const u64 now = netplay_now_ms(), was = atomic_load(&w->pumped);
    const u32 sent = atomic_exchange(&w->sent, 0u);
    if (sent) {
        printf("AWAY %.1f s (a long frame): %u \"still here\" datagrams sent to the peers\n", (double)(now - was) / 1000.0, (unsigned)sent);
        fflush(stdout);
    }
    u32 to = 0;
    const bool on = np->phase == NP_PLAYING && !np->watching && np->me >= 0 && np->s;
    for (s32 g = 0; on && g < np->streams && g < NET_MAX_STREAMS; g++)
        if (g != np->me && !np->s->net.gone_from[g]) to |= 1u << g;
    atomic_store(&w->me, (unsigned)(np->me >= 0 ? np->me : 0));
    atomic_store(&w->state, (unsigned)(on && np->fs && np->fs->st.phase == SESSION_LOADING ? NP_GAP_LOADING : NP_GAP_BUSY));
    if (np->blackout_until) atomic_store(&w->blackout, (unsigned long long)(netplay_now_ms() + (np->blackout_until > np->now ? np->blackout_until - np->now : 0)));
    atomic_store(&w->to, to);
    atomic_store(&w->on, on && to != 0);
    atomic_store(&w->pumped, now);
}

static u32 rnd(Netplay *np)
{
    u64 x = np->rng;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    np->rng = x;
    return (u32)(x >> 32);
}

// Every outgoing payload. With artificial conditions it may be dropped, or wait in the queue.
static void out_payload(Netplay *np, s32 dest, const u8 *buf, u32 len)
{
    const NetplayConfig *c = &np->cfg;
    if (!c->latency_ms && !c->jitter_ms && !c->loss_pct && !c->bandwidth_kbs) {
        out_raw(np, dest, buf, len);
        return;
    }
    if (c->loss_pct && rnd(np) % 100u < c->loss_pct) return;
    if (len > NET_MAX_PACKET) return;
    u64 sent_at = np->now;
    if (c->bandwidth_kbs) { // the uplink sends one datagram after another (28 bytes of UDP/IP headers each)
        const u64 now_us = np->now * 1000u, busy_us = (u64)(len + 28u) * 1000000u / ((u64)c->bandwidth_kbs * 1024u);
        if (np->bw_free_us < now_us) np->bw_free_us = now_us;
        if (np->bw_free_us - now_us > (u64)NETPLAY_BW_QUEUE_MS * 1000u) {
            np->bw_dropped++;
            return;
        }
        np->bw_free_us += busy_us;
        sent_at = np->bw_free_us / 1000u;
    }
    if (np->outq_n == np->outq_cap) {
        u32 cap = np->outq_cap ? np->outq_cap * 2 : 1024;
        void *q = realloc(np->outq, sizeof *np->outq * cap);
        if (!q) return;
        np->outq = q;
        np->outq_cap = cap;
    }
    struct NpOut *o = &np->outq[np->outq_n++];
    o->due = sent_at + c->latency_ms + (c->jitter_ms ? rnd(np) % (c->jitter_ms + 1) : 0);
    o->dest = dest;
    o->len = len;
    memcpy(o->buf, buf, len);
}

static void flush_out(Netplay *np)
{
    u32 k = 0;
    for (u32 i = 0; i < np->outq_n; i++) {
        struct NpOut *o = &np->outq[i];
        if (o->due <= np->now) out_raw(np, o->dest, o->buf, o->len);
        else np->outq[k++] = *o;
    }
    np->outq_n = k;
}

static void pre_send(void *user, s32 dest, const u8 *buf, u32 len) { out_payload((Netplay *)user, dest, buf, len); }

static void hook_send(void *user, s32 src, s32 dest, const u8 *buf, u32 len)
{
    (void)src;
    out_payload((Netplay *)user, dest, buf, len);
}

static void content_packet(Netplay *np, const u8 *buf, u32 len);
void np_leave_tell_gone(Netplay *np, s32 g);
static bool leave_is_packet(const u8 *buf, u32 len);
static void leave_recv(Netplay *np, const u8 *buf, u32 len);

// A datagram of the room's pack transfer: stream to stream (a spectator's transfer has a spectator address at one end).
static bool pack_asset_recv(Netplay *np, const u8 *b, u32 len)
{
    if (len < 16 || np->watching || np->me < 0) return false;
    u8 src = b[6], dest = b[7];
    if (src >= NET_MAX_STREAMS || dest != (u8)np->me) return false;
    if (np->pack_tx && src != 0) {   // the host's sender: a player's ACK
        asset_sender_recv(np->pack_tx, b, len, np->now);
        return true;
    }
    if (np->pack_rx_on && src == 0) {   // a player's receiver: the host's OFFER and CHUNKs
        asset_receiver_recv(&np->pack_rx, b, len, np->now);
        return true;
    }
    return false;
}

static void dispatch(Netplay *np, const u8 *buf, u32 len)
{
    if (np->blackout_until && np->now < np->blackout_until) return;   // (a test's outage)
    if (spec_is_packet(buf, len)) {
        spec_recv(np, buf, len);
    } else if (asset_is_packet(buf, len) && pack_asset_recv(np, buf, len)) {
        // the room's param pack, host to player
    } else if (asset_is_packet(buf, len) && spec_asset_recv(np, buf, len)) {
        // a spectator's transfer (spectate.c)
    } else if (net_is_packet(buf, len)) {
        u8 src = len > 5 ? buf[5] : 0xFF;
        if (src < NET_MAX_STREAMS) {
            np->heard_ms[src] = np->now;
            np->input_ms[src] = np->now;
            np->rx_pkts[src]++;
            if (np->s && np->s->net.gone_from[src] && np->phase == NP_PLAYING) np_leave_tell_gone(np, src);
            if ((np->leaving >> src) & 1u) return;   // its leave is being agreed: its frames are frozen
        }
        if (np->s) session_recv(np->s, buf, len);
    } else if (leave_is_packet(buf, len)) {
        leave_recv(np, buf, len);
    } else if (away_is_packet(buf, len)) {   // a peer through a long frame of its own, or counting down: still here
        const u8 from = buf[5];
        if (from < NET_MAX_STREAMS && from != (u8)np->me) {
            np->heard_ms[from] = np->now;
            if (np->s && np->s->net.gone_from[from] && np->phase == NP_PLAYING) np_leave_tell_gone(np, from);
            struct NpAwayIn *a = &np->away_in[from];
            a->ms = np->now;
            a->state = buf[6];
            a->resume_until = buf[6] == NP_GAP_RESUMING ? np->now + ss_r16(buf + 7) : 0;
        }
    } else if (hs_is_packet(buf, len)) {
        // Two exchanges share the HELLO format; the build id (bytes 8..15) says which one.
        if (len < 16) return;
        u64 id = ss_r64(buf + 8);
        if (id == np->hs.build_id) hs_recv(&np->hs, buf, len);
        else if (np->mhs_active && id == np->mhs.build_id) hs_recv(&np->mhs, buf, len);
        // another build of this program ("SMFNET" and another number; a match's exchange mixes its id whole):
        // said plainly at the handshake rather than timing out on HELLOs that never match. Not in the lobby: a peer's
        // first HELLO can come in the same read as the relay's START, before this side's handshake has its id (the
        // HELLO is sent again)
        else if (np->phase != NP_LOBBY && (id >> 16) == (NETPLAY_BUILD_ID >> 16) && !np->peer_build && len > 5)
            np->peer_build = id, np->peer_build_stream = buf[5];
    } else if (cx_is_packet(buf, len)) {
        content_packet(np, buf, len);
    }
}

static void on_data(void *user, u8 dest, const u8 *payload, u32 len)
{
    (void)dest;
    dispatch((Netplay *)user, payload, len);
}

void netplay_deliver(Netplay *np, const u8 *buf, u32 len) { dispatch(np, buf, len); }

static void on_boundary(void *user, const u8 *payload, u32 len) { spec_on_boundary((Netplay *)user, payload, len); }
static void on_log(void *user, u32 idx, const u8 *payload, u32 len) { spec_on_log((Netplay *)user, idx, payload, len); }

void netplay_pump(Netplay *np, u64 now_ms)
{
    np->now = now_ms;
    if (np->away) pthread_mutex_lock(&np->away->mu);
    if (np->cfg.mode == NP_LOOP) {
        // (the test's router delivers by netplay_deliver)
    } else if (np->relay) {
        relay_client_poll(&np->rc, now_ms);
    } else {
        u8 buf[RELAY_RX_BUFFER];
        s32 n;
        while ((n = netsock_recv(&np->sock, buf, sizeof buf)) >= 0) dispatch(np, buf, (u32)n);
    }
    flush_out(np);
    if (np->away) pthread_mutex_unlock(&np->away->mu);
}

// --- setup -----------------------------------------------------------------------------------------

static bool split_hostport(const char *in, char *host, size_t hn, char *port, size_t pn, const char *def_port)
{
    snprintf(host, hn, "%s", in ? in : "");
    snprintf(port, pn, "%s", def_port ? def_port : "");
    char *colon = strrchr(host, ':');
    if (colon) {
        *colon = 0;
        snprintf(port, pn, "%s", colon + 1);
    }
    return port[0] != 0;
}

// A reference match per game the content has (its first runnable fighter on its default stage):
// their MatchAssets hashes go into normal mode's content id, so two imports that differ are refused
// at connect time. 0 if one can't be built.
static u64 reference_assets_hash(const SessionContent *c, AssetCache *cache)
{
    u64 h = 0x5245464Eull;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(c->games & (1u << g))) continue;
        s32 r = 0;
        while (r < c->nroster && !(c->roster[r].game == g && c->roster[r].ok)) r++;
        if (r == c->nroster || c->default_stage[g] < 0) return 0;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = fsession_sm_game(g);
        k.stage = c->stages[c->default_stage[g]].gkind;
        k.nchars = 1;
        k.games[0] = fsession_sm_game(g);
        k.kinds[0] = c->roster[r].kind;
        for (s32 i = 1; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
        AssetEntry *e = asset_cache_get(cache, &k, true);
        if (!e) return 0;
        h = sm_hash64(&e->hash, sizeof e->hash, h);
    }
    return h;
}

ContentId netplay_content_id(const SessionContent *c, AssetCache *cache)
{
    static u8 table[sizeof(((Netplay *)0)->table)];   // the same capacity HELLO uses
    size_t n = session_content_table(c, table, sizeof table);
    u64 ref = reference_assets_hash(c, cache);
    ContentId id = { ref ? sm_hash64(table, n, ref) : 0, n };
    return id;
}

static void begin_handshake(Netplay *np)
{
    np->host = np->me == 0;
    // The content is negotiated after the HELLO (the content rounds); its HELLO carries none.
    ContentId content = { 0, 0 };
    u8 mask = (u8)((1u << np->streams) - 1u);
    hs_init(&np->hs, np->me, mask, NETPLAY_BUILD_ID, content);
    np->hs.flags = np->cfg.no_night_pack ? 0u : HS_FLAG_NIGHT_PACK;   // (the night pack: netplay_night_blocked)
    np->hs.send = pre_send;
    np->hs.user = np;
    // The room's input delay: the host's choice and every member's round trip to the relay ride the HELLO.
    if (np->me == 0)
        np->hs.delay_pick = np->cfg.delay == NETPLAY_DELAY_AUTO ? HS_DELAY_AUTO
                          : (u8)(HS_DELAY_FIXED | (np->cfg.delay < 1 ? 1 : np->cfg.delay > HS_DELAY_MAX ? HS_DELAY_MAX : np->cfg.delay));
    if (np->me == 0)   // the room's drop timeout: the host's
        np->hs.drop_s = (u8)(np->cfg.drop_s < NETPLAY_DROP_S_MIN ? (np->cfg.drop_s ? NETPLAY_DROP_S_MIN : NETPLAY_DROP_S)
                             : np->cfg.drop_s > NETPLAY_DROP_S_MAX ? NETPLAY_DROP_S_MAX : np->cfg.drop_s);
    np->hs.rtt_ms = np->relay ? relay_client_rtt(&np->rc) : (u16)HS_RTT_NONE;
    // (a test's artificial latency delays this peer's room traffic, not its ECHO: it counts in the leg the same way)
    if (np->hs.rtt_ms != HS_RTT_NONE && np->cfg.latency_ms)
        np->hs.rtt_ms = (u16)(np->hs.rtt_ms + np->cfg.latency_ms < HS_RTT_NONE ? np->hs.rtt_ms + np->cfg.latency_ms : HS_RTT_NONE - 1);
    np->phase = NP_HANDSHAKE;
    np->phase_deadline = np->now + PRE_SESSION_TIMEOUT_MS;
    snprintf(np->status, sizeof np->status, "stream %d of %d: handshake", (int)np->me, (int)np->streams);
    printf("SEATED stream %d of %d (lanes %d) seed %016llx\n", (int)np->me, (int)np->streams, (int)np->lanes,
           (unsigned long long)np->seed);
    fflush(stdout);
}

Netplay *netplay_create(const NetplayConfig *cfg, char *err, size_t errlen)
{
    Netplay *np = calloc(1, sizeof *np);
    np->cfg = *cfg;
    if (!np->cfg.slots) np->cfg.slots = 2;
    if (!np->cfg.delay) np->cfg.delay = NET_DEFAULT_DELAY;
    np->delay = np->cfg.delay > 0 ? np->cfg.delay : NET_DEFAULT_DELAY;
    np->rng = 0x9E3779B97F4A7C15ull ^ (u64)(uintptr_t)np;
    np->now = netplay_now_ms();
    np->harvested = 0;
    np->app_ready = true;
    np->night_want = -1;
    if (!spec_init(np)) {
        snprintf(err, errlen, "out of memory");
        spec_free(np);
        free(np);
        return NULL;
    }
    if (!np->cfg.wait) np->cfg.wait = 2;
    if (np->cfg.wait > np->cfg.slots) np->cfg.wait = np->cfg.slots;
    char host[256], port[32];
    switch (cfg->mode) {
    case NP_RELAY_HOST:
    case NP_RELAY_JOIN: {
        char relay_addr[64];
        const char *relay = cfg->relay;
        if (cfg->mode == NP_RELAY_HOST) {
            // This app runs the room (hostrelay.h) on a thread of its own, and the host joins it over loopback like anyone.
            HostRelayConfig hc;
            memset(&hc, 0, sizeof hc);
            hc.bind_ip = cfg->host_bind;
            hc.port = cfg->host_port;
            hc.password = cfg->password;
            hc.max_specs = cfg->max_specs;
            char herr[160];
            np->hostrelay = hostrelay_start(&hc, herr, sizeof herr);
            if (!np->hostrelay) {
                snprintf(err, errlen, "cannot host a room: %s", herr);
                free(np);
                return NULL;
            }
            snprintf(relay_addr, sizeof relay_addr, "127.0.0.1:%u", (unsigned)hostrelay_port(np->hostrelay));
            relay = relay_addr;
            printf("HOSTING on UDP %u\n", (unsigned)hostrelay_port(np->hostrelay));
            fflush(stdout);
        }
        if (!relay || !relay[0]) {
            snprintf(err, errlen, "no address to join (--relay HOST[:PORT]: the host's)");
            free(np);
            return NULL;
        }
        split_hostport(relay, host, sizeof host, port, sizeof port, RELAY_DEFAULT_PORT);
        snprintf(np->dialed, sizeof np->dialed, "%s:%s", host, port);
        if (!netsock_open_relay(&np->sock, host, port)) {
            snprintf(err, errlen, "cannot reach %s", relay);
            hostrelay_stop(np->hostrelay);
            free(np);
            return NULL;
        }
        np->relay = true;
        relay_client_init(&np->rc, &np->sock);
        np->rc.on_data = on_data;
        np->rc.on_boundary = on_boundary;
        np->rc.on_log = on_log;
        np->rc.user = np;
        // (the host's room has the password already: it checks a joiner's JOIN against it)
        relay_client_set_password(&np->rc, cfg->password);
        if (cfg->mode == NP_RELAY_HOST) {
            relay_client_create(&np->rc, 1, np->cfg.slots, np->cfg.wait);
        } else {
            u32 code = 0;   // (no code: the host's only room)
            bool by_address = !cfg->room || !cfg->room[0] || !strcmp(cfg->room, "-");
            if (!by_address && !relay_code_decode(cfg->room, &code)) {
                snprintf(err, errlen, "bad room code '%s'", cfg->room);
                netsock_close(&np->sock);
                free(np);
                return NULL;
            }
            relay_client_join(&np->rc, code, 1);
        }
        np->phase = NP_LOBBY;
        np->phase_deadline = np->now + PRE_SESSION_TIMEOUT_MS * 10;
        snprintf(np->status, sizeof np->status, "%s: %s", relay, cfg->mode == NP_RELAY_HOST ? "opening the room" : "joining");
        break;
    }
    case NP_LOOP:
        np->lanes = np->cfg.slots;
        snprintf(np->room_code, sizeof np->room_code, "LOOP");
        if (np->cfg.loop_me < 0) {
            spec_watch_begin(np, np->cfg.loop_addr);
        } else {
            np->me = np->cfg.loop_me;
            np->streams = np->cfg.loop_streams;
            np->seed = np->cfg.loop_seed;
            begin_handshake(np);
        }
        break;
    case NP_DIRECT_HOST:
    case NP_DIRECT_JOIN: {
        if (!split_hostport(cfg->direct, host, sizeof host, port, sizeof port, NULL)) {
            snprintf(err, errlen, "--direct wants HOST:PORT (or :PORT to listen)");
            free(np);
            return NULL;
        }
        bool ok = cfg->mode == NP_DIRECT_HOST ? netsock_open_direct(&np->sock, (u16)atoi(port), NULL, 0)
                                              : netsock_open_direct(&np->sock, 0, host, (u16)atoi(port));
        if (!ok) {
            snprintf(err, errlen, "cannot open the socket for %s", cfg->direct);
            free(np);
            return NULL;
        }
        np->me = cfg->mode == NP_DIRECT_HOST ? 0 : 1;
        np->streams = np->lanes = 2;
        np->seed = 0x5eed64d1u;
        begin_handshake(np);
        if (cfg->mode == NP_DIRECT_HOST)
            snprintf(np->status, sizeof np->status, "listening on UDP %s: waiting for a peer", port);
        break;
    }
    }
    if (np->phase == NP_FAILED) {
        snprintf(err, errlen, "%s", np->status);
        netplay_destroy(np);
        return NULL;
    }
    if (cfg->mode != NP_LOOP) away_start(np);
    return np;
}

void netplay_destroy(Netplay *np)
{
    if (!np) return;
    away_stop(np);   // (first: nothing sends behind the teardown)
    free(np->agreed);
    free(np->cnext);
    free(np->cthemes);
    free(np->cpicks);
    if (np->pack_tx) free(np->pack_tx);
    if (np->pack_wire && np->pack_wire != np->pack_blob) free(np->pack_wire);
    free(np->pack_blob);
    asset_receiver_free(&np->pack_rx);
    if (np->recording) {
        replay_end(&np->rec);
        replay_free(&np->rec);
    }
    if (np->rec_file) fclose(np->rec_file);
    if (np->sums_file) fclose(np->sums_file);
    if (np->relay) relay_client_leave(&np->rc);
    hostrelay_stop(np->hostrelay);   // (after our LEAVE went out: the room goes with the host)
    session_destroy(np->s);
    fsession_free(np->fs);
    free(np->fs);
    if (!np->host) asset_receiver_free(&np->rx);
    spec_free(np);
    netsock_close(&np->sock);
    free(np->outq);
    free(np);
}

// --- the session -----------------------------------------------------------------------------------

const MatchAssets *np_get_assets(void *user, const MatchKey *k);
const MatchAssets *np_get_assets(void *user, const MatchKey *k)
{
    Netplay *np = user;
    AssetEntry *e = asset_cache_get(np->cfg.cache, k, false);   // a lookup: never a build in a tick
    return e ? e->assets : NULL;
}

// The FSession behind SessionSimIface, with the negative control inside the step (so resims
// repeat it, as a real nondeterminism would).
static void np_save(void *sim, void *buf) { (void)fsession_save_ring(((Netplay *)sim)->fs, buf); }   // (the ring's: FSession.snap_hw)
static void np_load(void *sim, const void *buf) { fsession_load_ring(((Netplay *)sim)->fs, buf); }
static u64 np_checksum(void *sim) { return fsession_checksum(((Netplay *)sim)->fs); }
static u64 np_checksum_state(void *sim, const void *state) { (void)sim; return fsession_checksum_state(state); }
static void np_step(void *sim, const PadFrame *in, s32 n)
{
    Netplay *np = sim;
    PadFrame pads[SESSION_MAX_PLAYERS];
    memset(pads, 0, sizeof pads);
    if (n > SESSION_MAX_PLAYERS) n = SESSION_MAX_PLAYERS;
    if (n > 0) memcpy(pads, in, sizeof(PadFrame) * (size_t)n);
    if (np->cfg.mutate_from && np->fs->st.tick >= np->cfg.mutate_from) pads[0].sx = (s8)(pads[0].sx ^ 0x21);
    const u64 t0 = netplay_now_ns();
    const bool resim = np->s && np->pace_hi && np->s->tick <= np->pace_hi;   // (a rollback steps with the session at its newest tick; a new tick is past it)
    fsession_step(np->fs, pads);
    const u64 dt = netplay_now_ns() - t0;
    if (resim) np->pace.resim_ns += dt;
    else np->pace.step_ns += dt;
}

NetplayPace netplay_pace_take(Netplay *np)
{
    NetplayPace p = { 0 };
    if (!np) return p;
    p.rollbacks = np->pace.rollbacks, p.resim_ticks = np->pace.resim_ticks, p.depth_max = np->pace.depth_max;
    p.resim_ns = np->pace.resim_ns, p.step_ns = np->pace.step_ns;
    p.stall_who = np->pace.stall_who, p.stall_busy = np->pace.stall_busy;
    memset(&np->pace, 0, sizeof np->pace);
    return p;
}

static void np_apply_commits(void *sim, const SessionCommit *c, s32 n) { fsession_apply_commits(((Netplay *)sim)->fs, c, n); }

static void hook_confirmed_commits(void *user, u64 tick, const SessionCommit *c, s32 n)
{
    Netplay *np = user;
    if (np->recording) replay_commits(&np->rec, tick, c, n);
    spec_commits(np, tick, c, n);
}

static void hook_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes)
{
    Netplay *np = user;
    np->last_confirmed_sum = sum;
    np->last_confirmed_tick = tick;
    if (np->sums_file) fprintf(np->sums_file, "%llu %016llx\n", (unsigned long long)tick, (unsigned long long)sum);
    if (np->cfg.on_sum) np->cfg.on_sum(np->cfg.sum_user, tick, sum);
    if (np->recording) replay_tick(&np->rec, tick, sum, in, lanes);
    spec_confirmed(np, tick, sum, in, lanes);
}

bool netplay_commit(Netplay *np, u32 key, u32 owner, f32 value)
{
    if (np->phase != NP_PLAYING || !np->s) return false;
    u32 bits;
    memcpy(&bits, &value, sizeof bits);
    return session_commit(np->s, key, owner, bits);
}

// For spectate.c: a session over this Netplay's FSession (netplay's iface and hooks), and its sends.
Session *np_session_new(Netplay *np, const SessionConfig *c);
Session *np_session_new(Netplay *np, const SessionConfig *c)
{
    np->iface = (SessionSimIface){ fsession_state_size(), np_save, np_load, np_step, np_checksum, np_apply_commits, np_checksum_state };
    SessionHooks h = { .user = np, .send = hook_send, .confirmed = hook_confirmed, .confirmed_commits = hook_confirmed_commits };
    return session_create(c, &np->iface, np, &h);
}
void np_send(Netplay *np, s32 dest, const u8 *buf, u32 len);
void np_send(Netplay *np, s32 dest, const u8 *buf, u32 len) { out_payload(np, dest, buf, len); }

static void start_session(Netplay *np)
{
    np->fs = calloc(1, sizeof *np->fs);
    FSessionAssets fa = { np_get_assets, np };
    u32 seed = (u32)(np->seed ^ (np->seed >> 32)) | 1u;
    fsession_init(np->fs, np->cfg.content, fa, seed);
    fsession_set_packs(np->fs, np->cfg.packs);
    // The room's streams: the all-ready barrier waits for each (FRONTEND §3.10). Every peer sets the same.
    u8 present = (u8)((1u << np->streams) - 1u);
    fsession_set_room(np->fs, present);
    np->fs->networked = true;
    for (s32 i = 0; i < NET_MAX_STREAMS; i++) np->heard_ms[i] = np->input_ms[i] = np->now, np->block_ms[i] = 0;
    if (!np->drop_ms) np->drop_ms = NETPLAY_DROP_S * 1000u;   // (a spectator's: the room's is the host's HELLO)
    np->frame_ms = np->now;
    SessionConfig c;
    session_config_defaults(&c);
    c.lanes = np->lanes > SESSION_MAX_PLAYERS ? SESSION_MAX_PLAYERS : np->lanes;
    c.streams = np->streams;
    c.local_stream = np->me;
    c.delay = np->delay;
    if (np->cfg.caller_sync) c.time_sync = false;   // (the app's net_pace does it)
    // (no per-stream log records: the relay's log holds the room's FEED records, spectate.c)
    c.listener_every = 0;
    spec_session_started(np, present);
    np->s = np_session_new(np, &c);
    if (!np->s) {
        fail(np, "session_create failed");
        return;
    }
    if (np->cfg.sums_path) np->sums_file = fopen(np->cfg.sums_path, "w");
    const char *rec = np->cfg.record_path;
    if (!rec && np->cfg.record_dir && sm_cache_mkdirs(np->cfg.record_dir)) {   // the playtest's: every session, by date and room
        char stamp[40];
        applog_stamp(stamp, sizeof stamp);
        snprintf(np->rec_path, sizeof np->rec_path, "%s/" RECORDING_PREFIX "%s_%s_s%d.smrep", np->cfg.record_dir, stamp,
                 np->room_code[0] ? np->room_code : "direct", (int)np->me);
        applog_rotate(np->cfg.record_dir, RECORDING_PREFIX, ".smrep", APPLOG_KEEP - 1);
        rec = np->rec_path;
    }
    if (rec) {
        np->rec_file = fopen(rec, "wb");
        // (the room's streams ride the seed's high half: a replay rebuilds tick 0 with them, smpeer --replay)
        ReplayHeader rh = { .lanes = (u32)c.lanes, .seed = seed | (u64)present << 32, .build_id = NETPLAY_BUILD_ID,
                            .assets_hash = np->cagreed, .tick0_checksum = np->s->tick0_sum,
                            .desc_len = (u32)np->table_len, .desc = np->table };
        np->recording = np->rec_file && replay_begin(&np->rec, &rh, np->rec_file);
        if (np->recording && np->rec_path[0]) printf("RECORDING %s\n", np->rec_path);
    }
    np->phase = NP_PLAYING;
    np->win_start = np->now;
    snprintf(np->status, sizeof np->status, "playing: stream %d of %d", (int)np->me, (int)np->streams);
    printf("PLAYING stream %d of %d seed %08x state %zu B\n", (int)np->me, (int)np->streams, seed, np->iface.state_size);
    fflush(stdout);
}

// --- content negotiation (normal mode; netplay.h) -----------------------------------------------------

static void parts_of(const Netplay *np, const SessionContent *out[MGAME_COUNT])
{
    if (np->cfg.parts)
        for (s32 g = 0; g < MGAME_COUNT; g++) out[g] = np->cfg.parts[g];
    else gamedata_parts(out);
}

static CxExchange *cx_of(Netplay *np, s32 stage) { return &np->cx[stage]; }

// The streams still in the room (not retired, no leave being agreed): a content round is between them.
static u8 present_mask(const Netplay *np)
{
    u8 m = 0;
    for (s32 s = 0; s < np->streams; s++)
        if (!np->gone_tick[s] && !((np->leaving >> s) & 1u)) m |= (u8)(1u << s);
    return (u8)(m | (1u << np->me));
}

static void cx_begin(Netplay *np, s32 stage, const void *payload, u16 len)
{
    CxExchange *x = cx_of(np, stage);
    x->send = pre_send;
    x->user = np;
    cx_start(x, np->me, present_mask(np), (u8)stage, payload, len, np->now);
    np->cstage = stage;
}

// --- the UI themes in the content rounds (netplay.h) ---

static const SessionThemeSet *local_themes(const Netplay *np) { return np->cfg.themes ? np->cfg.themes : gamedata_themes(); }

// Stage A's theme part: u8 n, u64 first, n x (u64 id, u64 file bits). Returns its length.
static size_t themes_summary(const Netplay *np, u8 *out, size_t cap)
{
    const SessionThemeSet *ts = local_themes(np);
    s32 n = ts ? ts->n : 0;
    if (n > SESSION_MAX_THEMES) n = SESSION_MAX_THEMES;
    while (n > 0 && (size_t)(9 + 16 * n) > cap) n--;
    if (cap < 9) return 0;
    out[0] = (u8)n;
    ss_w64(out + 1, ts ? ts->first : 0);
    for (s32 i = 0; i < n; i++) {
        ss_w64(out + 9 + 16 * i, ts->t[i].id);
        ss_w64(out + 17 + 16 * i, ts->t[i].files);
    }
    return (size_t)(9 + 16 * n);
}

// After stage A: the themes every peer has, each with the files every peer has (stream 0's first theme).
static void themes_agree(Netplay *np, const u8 *const parts[], const size_t lens[], const s32 streams[], s32 n)
{
    const SessionThemeSet *mine = local_themes(np);
    if (!np->cthemes) np->cthemes = malloc(sizeof *np->cthemes);
    SessionThemeSet *ag = np->cthemes;
    memset(ag, 0, sizeof *ag);
    for (s32 i = 0; mine && i < mine->n; i++) {
        SessionTheme t = mine->t[i];
        bool all = true;
        for (s32 k = 0; k < n && all; k++) {
            const u8 *p = parts[k];
            size_t l = lens[k];
            bool found = false;
            u32 cnt = l >= 9 ? p[0] : 0;
            for (u32 j = 0; j < cnt && 9 + 16 * (size_t)(j + 1) <= l; j++)
                if (ss_r64(p + 9 + 16 * j) == t.id) found = true, t.files &= ss_r64(p + 17 + 16 * j);
            all = found;
        }
        if (all && ag->n < SESSION_MAX_THEMES) ag->t[ag->n++] = t;
    }
    for (s32 k = 0; k < n; k++)
        if (streams[k] == 0 && lens[k] >= 9) ag->first = ss_r64(parts[k] + 1);
}

// Stage B's theme part: per agreed theme (its order), the hash of its agreed files' content hashes.
static u64 theme_files_hash(const SessionTheme *t)
{
    u64 h = t->id;
    for (s32 f = 0; f < THEME_MAX_FILES; f++)
        if ((t->files >> f) & 1u) h = sm_hash64(&t->fhash[f], 8, h ^ (u64)f);
    return h;
}

// --- the host's stage picks in the content rounds (picks.h; netplay.h) ---

// The host's picks for the room: its own picks file resolved against its own content (every part it has,
// unfiltered), as bytes; empty for the other peers and without picks.
static size_t local_picks(Netplay *np, u8 *out, size_t cap)
{
    if (np->me != 0 || (!gamedata_picks() && !gamedata_stage_list())) return 0;
    const SessionContent *parts[MGAME_COUNT];
    parts_of(np, parts);
    SessionContent *c = malloc(sizeof *c);
    SessionPicks *sp = malloc(sizeof *sp);
    char err[160];
    size_t n = 0;
    if (session_content_assemble(c, np->cfg.manifest, parts, NULL, np->cfg.content ? np->cfg.content->flags : 0, err, sizeof err) == 0 &&
        gamedata_resolve_picks(c, sp)) {
        n = picks_encode(sp, out, cap);
        if (!n) fprintf(stderr, "netplay: the stage picks don't fit the content round (%u bytes at most); the room offers every stage\n",
                        (unsigned)cap);
    }
    free(sp);
    free(c);
    return n;
}

// Stage A's companions: the host's picks in NP_PICKS_CHUNKS exchanges (u8 chunk count, then its bytes).
static void picks_begin(Netplay *np)
{
    enum { CHUNK = CX_MAX_PAYLOAD - 1 };
    u8 *blob = malloc(CHUNK * NP_PICKS_CHUNKS);
    size_t n = local_picks(np, blob, CHUNK * NP_PICKS_CHUNKS);
    u8 nch = (u8)((n + CHUNK - 1) / CHUNK);
    for (s32 k = 0; k < NP_PICKS_CHUNKS; k++) {
        u8 b[CX_MAX_PAYLOAD];
        size_t at = (size_t)k * CHUNK, len = at < n ? (n - at < CHUNK ? n - at : CHUNK) : 0;
        b[0] = nch;
        if (len) memcpy(b + 1, blob + at, len);
        CxExchange *x = cx_of(np, 3 + k);
        x->send = pre_send;
        x->user = np;
        cx_start(x, np->me, present_mask(np), (u8)(3 + k), b, (u16)(1 + len), np->now);
    }
    free(blob);
}

static bool picks_done(Netplay *np)
{
    for (s32 k = 0; k < NP_PICKS_CHUNKS; k++)
        if (!cx_done(cx_of(np, 3 + k))) return false;
    return true;
}

// Stream 0's picks, once every chunk exchange is done: np->cpicks (NULL: none).
static void picks_take(Netplay *np)
{
    free(np->cpicks);
    np->cpicks = NULL;
    u8 *blob = malloc((CX_MAX_PAYLOAD - 1) * NP_PICKS_CHUNKS);
    size_t n = 0;
    s32 nch = -1;
    for (s32 k = 0; k < NP_PICKS_CHUNKS; k++) {
        CxExchange *x = cx_of(np, 3 + k);
        const u8 *p = np->me == 0 ? x->payload : x->their[0];
        u16 l = np->me == 0 ? x->len : x->their_len[0];
        if (l < 1) break;
        if (nch < 0) nch = p[0];
        if (k < nch) memcpy(blob + n, p + 1, (size_t)(l - 1)), n += (size_t)(l - 1);
    }
    SessionPicks *sp = malloc(sizeof *sp);
    if (n && picks_decode(blob, n, sp) && (sp->games || sp->nstacks || sp->ncss)) np->cpicks = sp;
    else {
        if (n) fprintf(stderr, "netplay: the host's stage picks are malformed; the room offers every stage\n");
        free(sp);
    }
    free(blob);
}

// The content round begins here: our summary (its 8 leading bytes: the host's param pack hash, zero from the others).
static void round_begin(Netplay *np)
{
    const SessionContent *parts[MGAME_COUNT];
    parts_of(np, parts);
    u8 b[CX_MAX_PAYLOAD];
    // The 8 leading bytes: the host's pack (stream 0's wins, like the content flags; the others send zero). One this machine
    // does not hold is not offered.
    u64 mine = np->me == 0 ? np->cfg.pack_hash : 0;
    if (mine && !(np->cfg.packs && packstore_has(np->cfg.packs, mine))) {
        fprintf(stderr, "netplay: the pack %016llx is not in this machine's packs; the room plays without one\n", (unsigned long long)mine);
        mine = 0;
    }
    ss_w64(b, mine);
    size_t n = session_content_summary(parts, np->cfg.content ? np->cfg.content->flags : 0, b + 10, SESSION_SUMMARY_MAX);
    _Static_assert(10 + SESSION_SUMMARY_MAX <= CX_MAX_PAYLOAD, "the summary fits the content exchange's payload");
    ss_w16(b + 8, (u16)n);
    n += 2;
    n += themes_summary(np, b + 10 + (n - 2), sizeof b - 10 - (n - 2));
    for (s32 st = 0; st < NP_CX_STAGES; st++) cx_of(np, st)->active = false;
    free(np->cnext);
    np->cnext = NULL;
    picks_begin(np);
    cx_begin(np, 0, b, (u16)(8 + n));
}

// Per game in c, the MatchAssets hash of its reference match (its first runnable fighter on its default
// stage). False while one is still being built (asset_cache_want: the importer's job); 0 where one can't be.
static bool ref_hashes(Netplay *np, const SessionContent *c, u64 out[MGAME_COUNT])
{
    bool ready = true;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        out[g] = 0;
        if (!(c->games & (1u << g))) continue;
        s32 r = 0;
        while (r < c->nroster && !(c->roster[r].game == g && c->roster[r].ok)) r++;
        if (r == c->nroster || c->default_stage[g] < 0) continue;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = fsession_sm_game(g);
        k.stage = c->stages[c->default_stage[g]].gkind;
        k.nchars = 1;
        k.games[0] = fsession_sm_game(g);
        k.kinds[0] = c->roster[r].kind;
        for (s32 i = 1; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
        AssetEntry *e = asset_cache_want(np->cfg.cache, &k, true);
        if (e) out[g] = e->hash;
        else if (np->cfg.cache->async.submit && np->cfg.cache->can_build) ready = false;
    }
    return ready;
}

static bool assemble(Netplay *np)
{
    const SessionContent *parts[MGAME_COUNT];
    parts_of(np, parts);
    if (!np->cnext) np->cnext = malloc(sizeof *np->cnext);
    char err[160];
    if (session_content_assemble(np->cnext, np->cfg.manifest, parts, &np->cfilter, np->cflags, err, sizeof err) == 0) {
        session_content_apply_picks(np->cnext, np->cpicks);   // the host's (picks.h): every peer's list alike
        session_content_attach_themes(np->cnext, np->cthemes);
        return true;
    }
    free(np->cnext);
    np->cnext = NULL;
    return false;
}

// For spectate.c (FRONTEND §3.11): the reference hashes of a content, this
// machine's own content, the room's agreed content (its parts, unfiltered), and a spectator seated taking up the rounds.
bool np_ref_hashes(Netplay *np, const SessionContent *c, u64 out[MGAME_COUNT]);
bool np_ref_hashes(Netplay *np, const SessionContent *c, u64 out[MGAME_COUNT]) { return ref_hashes(np, c, out); }
bool np_own_content(Netplay *np, SessionContent *c);
bool np_own_content(Netplay *np, SessionContent *c)
{
    const SessionContent *parts[MGAME_COUNT];
    parts_of(np, parts);
    char err[160];
    if (session_content_assemble(c, np->cfg.manifest, parts, NULL, np->cfg.content ? np->cfg.content->flags : 0, err, sizeof err)) return false;
    SessionPicks *sp = malloc(sizeof *sp);
    if (gamedata_resolve_picks(c, sp)) session_content_apply_picks(c, sp);
    free(sp);
    session_content_attach_themes(c, local_themes(np));
    return true;
}
void np_content_seated(Netplay *np);
void np_content_seated(Netplay *np)
{
    // Its content is the room's (the one it watched); its own parts don't start a round now.
    np->cstage = 3;
    if (np->agreed && np->cfg.content && np->agreed != np->cfg.content) *np->cfg.content = *np->agreed;
}

// A round that couldn't agree on anything ends the connection.
static void round_abandon(Netplay *np, const char *why)
{
    snprintf(np->cnote, sizeof np->cnote, "%s", why);
    np->cstage = 3;
    fail(np, why);
}

static void round_done(Netplay *np)
{
    SessionContent *c = np->cnext;
    np->cnext = NULL;
    c->pack_hash = np->cpack;
    free(np->agreed);
    np->agreed = c;
    np->cstage = 3;
    // the agreed stage list (the host's picks govern it: picks.h), one line, for the e2e
    char sl[4096] = "";   // (every game's picks: Smash 4's alone pass 1 KB)
    for (s32 i = 0; i < c->nstages && strlen(sl) + 40 < sizeof sl; i++)
        snprintf(sl + strlen(sl), sizeof sl - strlen(sl), "%s%s:%s%s", i ? "|" : "", kManifestGameKeys[c->stages[i].game], c->stages[i].label,
                 c->stages[i].ok ? "" : "(no)");
    printf("STAGES round 0: %s\n", sl);
    char games[64] = "";
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (c->games & (1u << g)) snprintf(games + strlen(games), sizeof games - strlen(games), "%s%s", games[0] ? "," : "", kManifestGameKeys[g]);
    *np->cfg.content = *c;
    np->table_len = session_content_table(np->cfg.content, np->table, sizeof np->table);
    printf("CONTENT round 0: %s, %d cells, %d stages (hash %016llx)%s%s\n", games, (int)c->ncells, (int)c->nstages,
           (unsigned long long)np->cagreed, np->cnote[0] ? "; " : "", np->cnote);
    fflush(stdout);
    start_session(np);
}

// The games a content summary says its sender has (session_content_summary's layout: 12 header bytes, then per game a
// have byte and, when set, 32 bytes of fighter bits, a u16 stage count and (count + 7) / 8 bytes of stage bits), as MGAME
// bits; 0 for a malformed one.
static u32 summary_games(const u8 *b, size_t n)
{
    u32 games = 0;
    size_t at = 12;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (at >= n) return 0;
        if (b[at++]) {
            games |= 1u << g;
            at += 32;
            if (at + 2 > n) return 0;
            at += 2 + ((size_t)(b[at] | b[at + 1] << 8) + 7) / 8;
        }
    }
    return games;
}

// Why the content round found nothing to play: no game every player has (and who lacks what), else no
// fighter and stage in common. Said plainly instead of letting a player wait on a stream that will never come: no
// peer ever sends another its game data.
static void summaries_missing(const Netplay *np, const u8 *const sum[], const size_t len[], const s32 who[], s32 n, char *out, size_t cap)
{
    u32 all = (1u << MGAME_COUNT) - 1u;
    u32 have[NET_MAX_STREAMS];
    for (s32 i = 0; i < n; i++) all &= have[i] = summary_games(sum[i], len[i]);
    if (all) {
        snprintf(out, cap, "no game with a fighter and a stage that every player has");
        return;
    }
    size_t at = (size_t)snprintf(out, cap, "no game that every player has (nobody sends game data):");
    for (s32 i = 0; i < n && at < cap; i++) {
        at += (size_t)snprintf(out + at, cap - at, "%s %s ", i ? ";" : "", who[i] == np->me ? "you have" : "a peer has");
        bool any = false;
        for (s32 g = 0; g < MGAME_COUNT && at < cap; g++)
            if (have[i] >> g & 1u) at += (size_t)snprintf(out + at, cap - at, "%s%s", any ? ", " : "", session_game_label(g)), any = true;
        if (!any && at < cap) at += (size_t)snprintf(out + at, cap - at, "none");
    }
}

// --- the room's param pack (packlib.h) ------------------------------------------------------------------------------------
// Between the agreed table and the room: the host (stream 0) sends the pack to every player over the asset transfer, a player
// that already holds the identical text answers at once, and the room plays when every player has said (an exchange) that it
// holds a pack of the agreed hash. A pack that does not parse, or hashes to something else, ends the round.

static void pack_xfer_send(void *user, s32 dest, const u8 *buf, u32 len) { out_payload((Netplay *)user, dest, buf, len); }

static void pack_begin(Netplay *np)
{
    PackStore *ps = np->cfg.packs;
    u8 mask = present_mask(np);
    if (np->me == 0) {
        size_t len = 0;
        u8 *text = ps ? packstore_text(ps, np->cpack, &len) : NULL;
        if (!text) {
            round_abandon(np, "the room's pack is no longer on the host");
            return;
        }
        u8 codec = asset_codec_pick((u8)(hs_common_codecs(&np->hs) & asset_codecs()));
        u8 *wire = NULL;
        size_t wn = 0;
        if (codec == ASSET_CODEC_RAW || !asset_encode(codec, 0, text, len, &wire, &wn)) codec = ASSET_CODEC_RAW, wire = text, wn = len;
        np->pack_blob = text;
        np->pack_wire = wire;
        np->pack_tx = calloc(1, sizeof *np->pack_tx);
        if (!np->pack_tx) {
            round_abandon(np, "out of memory sending the room's pack");
            return;
        }
        asset_sender_init_wire(np->pack_tx, np->me, content_id(text, len), codec, wire, wn);
        np->pack_tx->send = pack_xfer_send;
        np->pack_tx->user = np;
        np->pack_tx->burst = 16;
        for (s32 s = 1; s < NET_MAX_STREAMS; s++)
            if ((mask >> s) & 1u) asset_sender_add(np->pack_tx, s);
    } else {
        size_t cl = 0;
        u8 *cached = ps ? packstore_text(ps, np->cpack, &cl) : NULL;   // (identical text completes at the OFFER)
        asset_receiver_init(&np->pack_rx, np->me, cached, cl);
        np->pack_rx.max_len = SM_PACK_MAX_FILE;   // (a pack's text, not ASSET_MAX_BLOB: the OFFER's length is allocated)
        free(cached);
        np->pack_rx.send = pack_xfer_send;
        np->pack_rx.user = np;
        np->pack_rx_on = true;
    }
}

// True when every player holds the pack and the room may play.
static bool pack_step(Netplay *np)
{
    PackStore *ps = np->cfg.packs;
    if (np->pack_tx) asset_sender_poll(np->pack_tx, np->now);
    if (np->pack_rx_on) {
        asset_receiver_poll(&np->pack_rx, np->now);
        if (asset_receiver_refused(&np->pack_rx)) {
            round_abandon(np, "this machine refused the room's pack");
            return false;
        }
        if (asset_receiver_done(&np->pack_rx)) {
            char err[200];
            if (!(np->pack_rx.from_lookup && packstore_has(ps, np->cpack)) &&
                !packstore_receive(ps, np->pack_rx.data, (size_t)np->pack_rx.id.len, np->cpack, err, sizeof err)) {
                char m[260];
                snprintf(m, sizeof m, "the host's pack: %s", err);
                round_abandon(np, m);
                return false;
            }
            np->pack_rx_on = false;
            asset_receiver_free(&np->pack_rx);
        } else {
            u32 pct = np->pack_rx.nchunks ? (u32)((u64)np->pack_rx.have_thru * 100 / np->pack_rx.nchunks) : 0;
            snprintf(np->status, sizeof np->status, "receiving the room's param pack (%u%%)", (unsigned)pct);
        }
    }
    if (np->pack_tx && asset_sender_failed(np->pack_tx) >= 0) {
        round_abandon(np, "a player could not take the room's pack");
        return false;
    }
    CxExchange *x = cx_of(np, NP_CX_PACK);
    if (!x->active && ps && packstore_has(ps, np->cpack)) {   // this machine holds it: say so
        u8 b[8];
        ss_w64(b, np->cpack);
        x->send = pre_send;
        x->user = np;
        cx_start(x, np->me, present_mask(np), (u8)NP_CX_PACK, b, sizeof b, np->now);
    }
    if (!x->active || !cx_done(x)) return false;
    for (s32 s = 0; s < np->streams; s++)
        if (s != np->me && (x->peers >> s & 1u) && (x->their_len[s] != 8 || ss_r64(x->their[s]) != np->cpack)) {
            round_abandon(np, "a player holds a different pack");
            return false;
        }
    // (Not also asset_sender_done: a player says it holds the pack only once it has all of it, and by then its receiver may be
    // gone, so a lost last ACK would never be answered and the host would wait for it forever.)
    return true;
}

// --- the host's change of the pack after the room began --------------------------------------------------------------------
// The choice itself is synced state: the host stamps two system frames (PAD_SYS_PACK, high half then low, at a character select)
// and every session latches RoomState.pack, which the next match's descriptor names. What is left to the driver is the pack's
// text: the host serves it to every player (the room-start transfer's sender), a player that lacks it receives it as soon as its
// state names it, and a match whose descriptor names a pack this machine lacks cannot start (match_assets, fsession_can_enter_match).

// Free what the current live transfer holds.
static void pack_live_reset(Netplay *np)
{
    if (np->pack_tx) {
        free(np->pack_tx);
        np->pack_tx = NULL;
    }
    if (np->pack_wire && np->pack_wire != np->pack_blob) free(np->pack_wire);
    free(np->pack_blob);
    np->pack_blob = np->pack_wire = NULL;
    if (np->pack_rx_on) asset_receiver_free(&np->pack_rx);
    np->pack_rx_on = false;
}

// The host starts serving `hash` to every player (it holds it). False when it cannot.
static bool pack_live_serve(Netplay *np, u64 hash)
{
    PackStore *ps = np->cfg.packs;
    size_t len = 0;
    u8 *text = ps ? packstore_text(ps, hash, &len) : NULL;
    if (!text) return false;
    pack_live_reset(np);
    u8 codec = asset_codec_pick((u8)(hs_common_codecs(&np->hs) & asset_codecs()));
    u8 *wire = NULL;
    size_t wn = 0;
    if (codec == ASSET_CODEC_RAW || !asset_encode(codec, 0, text, len, &wire, &wn)) codec = ASSET_CODEC_RAW, wire = text, wn = len;
    np->pack_blob = text;
    np->pack_wire = wire;
    np->pack_tx = calloc(1, sizeof *np->pack_tx);
    if (!np->pack_tx) return false;
    asset_sender_init_wire(np->pack_tx, np->me, content_id(text, len), codec, wire, wn);
    np->pack_tx->send = pack_xfer_send;
    np->pack_tx->user = np;
    np->pack_tx->burst = 16;
    u8 mask = present_mask(np);
    for (s32 s = 1; s < NET_MAX_STREAMS; s++)
        if ((mask >> s) & 1u) asset_sender_add(np->pack_tx, s);
    return true;
}

bool netplay_set_pack(Netplay *np, u64 hash)
{
    if (!np || np->me != 0 || np->watching || np->phase != NP_PLAYING || !np->fs) return false;
    if (hash && !(np->cfg.packs && packstore_has(np->cfg.packs, hash))) return false;
    if (np->fs->st.phase != SESSION_CSS) return false;   // (a pack changes only between matches, at the character select)
    if (fsession_room_pack(np->fs) == hash && !np->pack_want_on) return true;
    if (hash && !pack_live_serve(np, hash)) return false;
    if (!hash) pack_live_reset(np);
    np->pack_want = hash;
    np->pack_want_on = true;
    np->pack_stamp = 2;
    np->pack_stamp_tick = 0;
    return true;
}

// The host's next frame for the pack change, if one is owed.
static bool pack_frame(Netplay *np, PadFrame *f)
{
    if (!np->pack_want_on || !np->fs || np->fs->st.phase != SESSION_CSS) return false;
    if (np->pack_stamp) {
        *f = pad_sys_pack(np->pack_stamp == 2 ? 0 : 1, np->pack_stamp == 2 ? (u32)(np->pack_want >> 32) : (u32)np->pack_want);
        if (--np->pack_stamp == 0) np->pack_stamp_tick = np->s->tick;
        return true;
    }
    return false;
}

// Once per frame: the host checks its change took (a frame dropped as the phase moved on is stamped again) and every player
// fetches the pack its state names.
static void pack_live_step(Netplay *np)
{
    if (!np->fs || np->me < 0 || np->watching || np->cstage != 3) return;
    PackStore *ps = np->cfg.packs;
    const u64 want = fsession_room_pack(np->fs);
    if (np->me == 0) {
        if (np->pack_want_on && !np->pack_stamp) {
            if (np->fs->st.room.pack_set && np->fs->st.room.pack == np->pack_want) np->pack_want_on = false;
            else if (np->fs->st.phase == SESSION_CSS && np->s->tick > np->pack_stamp_tick + 120) np->pack_stamp = 2;
        }
        if (np->pack_tx) {
            asset_sender_poll(np->pack_tx, np->now);
            if (asset_sender_failed(np->pack_tx) >= 0) {
                pack_live_reset(np);
                fail(np, "a player could not take the room's new pack");
            }
        }
        return;
    }
    if (np->lpack != want) {   // the host chose another: drop what was in flight
        pack_live_reset(np);
        np->lpack = want;
        if (want && !(ps && packstore_has(ps, want))) {
            asset_receiver_init(&np->pack_rx, np->me, NULL, 0);
            np->pack_rx.max_len = SM_PACK_MAX_FILE;
            np->pack_rx.send = pack_xfer_send;
            np->pack_rx.user = np;
            np->pack_rx_on = true;
        }
    }
    if (np->pack_rx_on) {
        asset_receiver_poll(&np->pack_rx, np->now);
        if (asset_receiver_refused(&np->pack_rx)) {
            fail(np, "this machine refused the room's new pack");
            return;
        }
        if (asset_receiver_done(&np->pack_rx)) {
            char err[200];
            if (!packstore_receive(ps, np->pack_rx.data, (size_t)np->pack_rx.id.len, want, err, sizeof err)) {
                char m[260];
                snprintf(m, sizeof m, "the host's new pack: %s", err);
                fail(np, m);
                return;
            }
            pack_live_reset(np);
        }
    }
}

static void round_step(Netplay *np)
{
    for (s32 st = 0; st < NP_CX_STAGES; st++) cx_poll(&np->cx[st], np->now);
    if (np->cstage == 4) {   // the room's pack, then the room
        if (pack_step(np)) round_done(np);
        return;
    }
    if (np->cstage >= 3) return;
    CxExchange *x = cx_of(np, np->cstage);
    if (x->active && (x->peers & ~present_mask(np))) {
        // A player left during the round: it ends the connection.
        round_abandon(np, "a player left during a content change");
        return;
    }
    if (np->cstage == 0) {
        if (!cx_done(x) || !picks_done(np)) return;
        picks_take(np);
        const u8 *sum[NET_MAX_STREAMS], *thm[NET_MAX_STREAMS];
        size_t len[NET_MAX_STREAMS], tlen[NET_MAX_STREAMS];
        s32 n = 0, who[NET_MAX_STREAMS];
        np->cpack = 0;
        for (s32 s = 0; s < np->streams; s++) {
            if (!((x->peers | (1u << np->me)) >> s & 1u)) continue;
            const u8 *p = s == np->me ? x->payload : x->their[s];
            u16 l = s == np->me ? x->len : x->their_len[s];
            u16 sl = l >= 10 ? ss_r16(p + 8) : 0;
            if (l < 10 || 10u + sl > l) {
                round_abandon(np, "a peer sent a malformed content summary");
                return;
            }
            if (s == 0) np->cpack = ss_r64(p);   // stream 0's pack
            sum[n] = p + 10;
            len[n] = sl;
            thm[n] = p + 10 + sl;
            tlen[n] = (size_t)(l - 10 - sl);
            who[n++] = s;
        }
        themes_agree(np, thm, tlen, who, n);
        if (!session_content_filter(sum, len, n, &np->cfilter, &np->cflags)) {
            round_abandon(np, "a peer sent a malformed content summary");
            return;
        }
        np->cnote[0] = 0;
        if (!assemble(np)) {
            char m[200];
            summaries_missing(np, sum, len, who, n, m, sizeof m);
            round_abandon(np, m);
            return;
        }
        np->cstage = 1;
        x = cx_of(np, 1);
        x->active = false;
    }
    if (np->cstage == 1) {
        if (!x->active) {
            if (!ref_hashes(np, np->cnext, np->cref)) return;   // building (the importer)
            // per game the reference hash, then the themes' file hashes
            u8 b[8 * MGAME_COUNT + 1 + 8 * SESSION_MAX_THEMES];
            for (s32 g = 0; g < MGAME_COUNT; g++) ss_w64(b + 8 * g, np->cref[g]);
            s32 nt = np->cthemes ? np->cthemes->n : 0;
            b[8 * MGAME_COUNT] = (u8)nt;
            for (s32 i = 0; i < nt; i++) ss_w64(b + 8 * MGAME_COUNT + 1 + 8 * i, theme_files_hash(&np->cthemes->t[i]));
            size_t at = 8 * MGAME_COUNT + 1 + 8 * (size_t)nt;
            cx_begin(np, 1, b, (u16)at);
            return;
        }
        if (!cx_done(x)) return;
        u32 drop = 0;
        for (s32 g = 0; g < MGAME_COUNT; g++) {
            if (!(np->cnext->games & (1u << g))) continue;
            bool same = np->cref[g] != 0;
            s32 who = -1;
            for (s32 s = 0; s < np->streams && same; s++)
                if (s != np->me && (x->peers >> s & 1u) && (x->their_len[s] < 8 * MGAME_COUNT || ss_r64(x->their[s] + 8 * g) != np->cref[g])) same = false, who = s;
            if (same) continue;
            drop |= 1u << g;
            snprintf(np->cnote + strlen(np->cnote), sizeof np->cnote - strlen(np->cnote), "%s%s left out: %s", np->cnote[0] ? "; " : "",
                     session_game_label(g), who >= 0 ? "a player's copy differs (another version?)" : "its reference match didn't build");
        }
        // the themes: one whose files differ on some peer is left out (presentation: nothing else changes)

        s32 nt = np->cthemes ? np->cthemes->n : 0, kept = 0;
        for (s32 i = 0; i < nt; i++) {
            const SessionTheme *t = &np->cthemes->t[i];
            u64 mine = theme_files_hash(t);
            bool same = true;
            for (s32 s = 0; s < np->streams && same; s++) {
                if (s == np->me || !(x->peers >> s & 1u)) continue;
                const u8 *p = x->their[s];
                size_t l = x->their_len[s], at = 8 * MGAME_COUNT + 1 + 8 * (size_t)i;
                same = l >= at + 8 && p[8 * MGAME_COUNT] == nt && ss_r64(p + at) == mine;
            }
            if (same) {
                np->cthemes->t[kept++] = *t;
                continue;
            }
            snprintf(np->cnote + strlen(np->cnote), sizeof np->cnote - strlen(np->cnote), "%stheme %s left out: a player's files differ",
                     np->cnote[0] ? "; " : "", t->label);

        }
        if (np->cthemes) np->cthemes->n = kept;
        np->cfilter.games &= ~drop;
        if (!assemble(np)) {
            round_abandon(np, np->cnote);
            return;
        }
        u8 *table = malloc(sizeof np->table);
        size_t tn = session_content_table(np->cnext, table, sizeof np->table);
        u64 h = sm_hash64(table, tn < sizeof np->table ? tn : sizeof np->table, 0x434E5447ull);
        free(table);
        for (s32 g = 0; g < MGAME_COUNT; g++) h = sm_hash64(&np->cref[g], 8, h ^ (u64)g);
        h = sm_hash64(&np->cpack, 8, h ^ 0x5041434Bull);   // the room's pack is part of what every peer must agree on
        np->cagreed = h;
        u8 b[8];
        ss_w64(b, h);
        cx_begin(np, 2, b, sizeof b);
        return;
    }
    if (np->cstage == 2) {
        if (!cx_done(x)) return;
        for (s32 s = 0; s < np->streams; s++)
            if (s != np->me && (x->peers >> s & 1u) && (x->their_len[s] != 8 || ss_r64(x->their[s]) != np->cagreed)) {
                char m[120];
                snprintf(m, sizeof m, "stream %d computed a different content (another build's manifest?)", (int)s);
                round_abandon(np, m);
                return;
            }
        if (np->cpack) {   // the room has a pack: every player must hold it before the room plays
            np->cstage = 4;
            pack_begin(np);
            return;
        }
        round_done(np);
    }
}

static void content_packet(Netplay *np, const u8 *buf, u32 len)
{
    u8 st;
    if (!cx_peek(buf, len, &st) || st >= NP_CX_STAGES) return;
    cx_recv(cx_of(np, st), buf, len);
}

// --- pre-session phases ------------------------------------------------------------------------------

static void lobby_step(Netplay *np)
{
    RelayClient *rc = &np->rc;
    if (rc->state == RC_REFUSED) {
        char m[200];
        if (np->cfg.mode == NP_RELAY_HOST) snprintf(m, sizeof m, "this app's room refused: %s", relay_refuse_text(rc->refuse_reason));
        else snprintf(m, sizeof m, "%s refused: %s", np->dialed, relay_refuse_text(rc->refuse_reason));
        fail(np, m);
        return;
    }
    // Nothing at all from the address dialed: say so, and what usually fixes it, rather than wait silently.
    if (!np->lobby_ms) np->lobby_ms = np->now ? np->now : 1;   // (from the first lobby frame: the caller may load content after create)
    const u32 reply_ms = np->cfg.reply_ms ? np->cfg.reply_ms : NETPLAY_REPLY_MS;
    if (rc->state == RC_JOINING && rc->st_rx == 0 && np->now - np->lobby_ms >= reply_ms) {
        char m[300], port[16];
        const char *colon = strrchr(np->dialed, ':');
        snprintf(port, sizeof port, "%s", colon ? colon + 1 : RELAY_DEFAULT_PORT);
        const bool by_address = np->cfg.mode == NP_RELAY_JOIN && (!np->cfg.room || !np->cfg.room[0] || !strcmp(np->cfg.room, "-"));
        if (by_address)
            snprintf(m, sizeof m, "no reply from %s after %u s: the host's port is not reachable. Use a VPN or forward UDP %s on the host's router",
                     np->dialed, (unsigned)(reply_ms / 1000u), port);
        else
            snprintf(m, sizeof m, "no reply from the room at %s after %u s: it is not running, or UDP %s is blocked on the way", np->dialed,
                     (unsigned)(reply_ms / 1000u), port);
        fail(np, m);
        return;
    }
    if (rc->state == RC_LISTENER) { // the room is already playing: watch it (FRONTEND §3.11)
        relay_code_encode(rc->room, np->room_code);
        printf("ROOM %s spectator\n", np->room_code);
        fflush(stdout);
        np->lanes = rc->joined.cap;
        spec_watch_begin(np, relay_client_addr(rc));
        return;
    }
    if (rc->state == RC_SEATED && !np->room_code[0]) {
        relay_code_encode(rc->room, np->room_code);
        printf("ROOM %s slot %u\n", np->room_code, rc->joined.base);
        fflush(stdout);
        if (np->cfg.code_path) {
            FILE *f = fopen(np->cfg.code_path, "w");
            if (f) {
                fprintf(f, "%s\n", np->room_code);
                fclose(f);
            }
        }
        snprintf(np->status, sizeof np->status, "room %s: waiting for the other player", np->room_code);
    }
    if (rc->state == RC_STARTED) {
        // The automatic input delay wants this member's round trip to the relay in its HELLO: the ECHO went out with the
        // JOIN, so its answer is normally in by now; a relay that does not answer ECHO (slosh's) costs this wait once.
        if (!rc->echo_heard && rc->echo_first_ms && np->now - rc->echo_first_ms < NETPLAY_ECHO_WAIT_MS) return;
        if (!np->room_code[0]) relay_code_encode(rc->room, np->room_code);   // (a joiner whose JOINED and START came at once)
        np->me = rc->joined.base;
        np->streams = rc->start.occupied;
        np->lanes = rc->start.cap;
        np->seed = rc->start.seed;
        begin_handshake(np);
    }
}

static void handshake_step(Netplay *np)
{
    if (np->peer_build) {
        char m[160];
        netplay_build_mismatch(np->peer_build, np->peer_build_stream == 0, m, sizeof m);
        fail(np, m);
        return;
    }
    hs_poll(&np->hs, np->now);
    if (!hs_done(&np->hs)) return;
    if (np->hs.verdict != HS_OK) {
        char m[160];
        snprintf(m, sizeof m, "refused: %s (stream %d)", hs_verdict_name(np->hs.verdict), (int)np->hs.bad_stream);
        fail(np, m);
        return;
    }
    np->delay = hs_agreed_delay(&np->hs, NET_DEFAULT_DELAY, &np->delay_link_ms, &np->delay_auto);
    np->delay_agreed = true;
    const u8 drop_s = hs_agreed_drop_s(&np->hs);
    np->drop_ms = (drop_s ? drop_s : NETPLAY_DROP_S) * 1000u;
    printf("DROP after %u s without a player's input\n", (unsigned)(np->drop_ms / 1000u));
    if (np->delay_auto) printf("DELAY %d auto (the slowest link %u ms)\n", (int)np->delay, (unsigned)np->delay_link_ms);
    else printf("DELAY %d fixed\n", (int)np->delay);
    fflush(stdout);
    np->phase = NP_CONTENT;
    np->phase_deadline = np->now + PRE_SESSION_TIMEOUT_MS;
    snprintf(np->status, sizeof np->status, "agreeing on the games and fighters everyone has");
    round_begin(np);
}

static void content_step(Netplay *np)
{
    round_step(np);
}

// --- per-match assets --------------------------------------------------------------------------------

// Make this match's assets present and agreed, outside the tick. Returns whether they are, for the
// LOADING barrier's ready frame (FRONTEND §3.10): present here, the descriptor's tick confirmed, and
// (normal mode) every peer's hash equal; true outside LOADING.
static bool match_assets(Netplay *np)
{
    FSession *fs = np->fs;
    NetplayConfig *c = &np->cfg;
    MatchKey k;
    if (!fsession_pending_key(fs, &k) || fs->st.phase != SESSION_LOADING) return true;
    u64 L = fs->st.phase_tick;
    if (fs->st.desc.pack && !(c->packs && packstore_has(c->packs, fs->st.desc.pack))) {   // the host's pack, still on its way
        if (np->pack_rx_on && np->pack_rx.nchunks)
            snprintf(np->status, sizeof np->status, "receiving the host's param pack (%u%%)", (unsigned)((u64)np->pack_rx.have_thru * 100 / np->pack_rx.nchunks));
        else
            snprintf(np->status, sizeof np->status, "waiting for the host's param pack");
        return false;
    }
    bool confirmed = net_confirmed(&np->s->net) >= L + 1;   // the step that latched the descriptor
    AssetEntry *e = asset_cache_want(c->cache, &k, true);
    if (!e) {
        snprintf(np->status, sizeof np->status, c->cache->async.submit ? "building this match's assets" : "cannot build this match's assets");
        return false;
    }
    if (confirmed && (!np->mhs_active || np->mhs_tick != L)) {
        u8 mask = spec_room_mask(np);   // the streams in the room now (a leaver's, a seat's)
        hs_init(&np->mhs, np->me, mask, NETPLAY_BUILD_ID ^ ((L + 1) * 0x9E3779B97F4A7C15ull),
                (ContentId){ e->hash, 0 });
        np->mhs.send = pre_send;
        np->mhs.user = np;
        np->mhs_active = true;
        np->mhs_tick = L;
    }
    if (np->mhs_active && np->mhs_tick == L) {
        hs_forget(&np->mhs, spec_room_mask(np));   // (a stream retired since it began: its answer never comes)
        hs_poll(&np->mhs, np->now);
        if (hs_done(&np->mhs) && np->mhs.verdict != HS_OK) {
            snprintf(np->status, sizeof np->status, "match assets differ from stream %d's: %s", (int)np->mhs.bad_stream,
                     hs_verdict_name(np->mhs.verdict));
            return false;
        }
    }
    return confirmed && np->mhs_active && np->mhs_tick == L && hs_done(&np->mhs) && np->mhs.verdict == HS_OK;
}

// --- players leaving (FRONTEND §3.10) -----------------------------------------------------------------
//
// "SMLV" packets, beside the session's own (net.c knows nothing of them):
//   u32 magic  u8 ver(1)  u8 kind (1 REPORT, 2 BYE)  u8 from  u8 gone  u64 last  u8 n  n x PadFrame
// REPORT: `from` holds `gone`'s input through `last`; the frames are ticks last-n+1..last of it. BYE: `from`
// is leaving (gone == from), and its frames are its own last ones. Every remaining peer reports until it
// holds every remaining peer's report; the leaver's stream is then retired at max(last) + 1, the first tick
// for which no remaining peer received its input. Everyone reads the same reports, so everyone retires it
// at the same tick; no peer can have confirmed that tick (its frames stop below it).

#define LEAVE_MAGIC 0x564C4D53u   // "SMLV"
#define LEAVE_HDR 17
#define LEAVE_REPORT_MS 100u
#define LEAVE_LINGER_MS 2000u     // reports keep going this long after agreement (a peer that lost ours)

static bool leave_is_packet(const u8 *buf, u32 len) { return len >= LEAVE_HDR && ss_r32(buf) == LEAVE_MAGIC && buf[4] == 1; }

static u32 leave_make(Netplay *np, u8 kind, s32 gone, u8 *buf)
{
    NetState *n = &np->s->net;
    u64 last = n->have_thru[gone];
    u64 first = last >= (u64)NETPLAY_LEAVE_FRAMES ? last - NETPLAY_LEAVE_FRAMES + 1 : 1;
    if (first <= (u64)n->delay) first = (u64)n->delay + 1;   // ticks 1..delay are neutral by convention
    u32 cnt = last >= first ? (u32)(last - first + 1) : 0;
    ss_w32(buf, LEAVE_MAGIC);
    buf[4] = 1;
    buf[5] = kind;
    buf[6] = (u8)np->me;
    buf[7] = (u8)gone;
    ss_w64(buf + 8, last);
    buf[16] = (u8)cnt;
    for (u32 i = 0; i < cnt; i++) pad_write(buf + LEAVE_HDR + i * PAD_WIRE_SIZE, &n->ring[gone][(first + i) % NET_RING]);
    return LEAVE_HDR + cnt * PAD_WIRE_SIZE;
}

static void room_closed(Netplay *np, const char *why)
{
    if (np->phase == NP_CLOSED) return;
    np->phase = NP_CLOSED;
    snprintf(np->status, sizeof np->status, "%s", why);
    printf("CLOSED %s\n", why);
    fflush(stdout);
}
void np_closed(Netplay *np, const char *why);
void np_closed(Netplay *np, const char *why) { room_closed(np, why); }

static void leave_begin(Netplay *np, s32 g, const char *how)
{
    if (g < 0 || g >= np->streams || g == np->me || np->lv[g].active || !np->s || np->s->net.gone_from[g]) return;
    if (g == 0) { // the host: the room closes (FRONTEND §3.10 has the way to migrate)
        room_closed(np, "the host left: the room is closed");
        return;
    }
    struct NpLeave *l = &np->lv[g];
    memset(l, 0, sizeof *l);
    l->active = true;
    np->leaving |= (u8)(1u << g);
    printf("LEAVING stream %d (%s) at tick %llu\n", (int)g, how, (unsigned long long)np->s->tick);
    fflush(stdout);
}

static void leave_recv(Netplay *np, const u8 *buf, u32 len)
{
    if (np->phase != NP_PLAYING || !np->s) return;
    u8 kind = buf[5], from = buf[6], gone = buf[7], cnt = buf[16];
    u64 last = ss_r64(buf + 8);
    if (from >= NET_MAX_STREAMS || gone >= NET_MAX_STREAMS || len < LEAVE_HDR + (u32)cnt * PAD_WIRE_SIZE || (kind != 1 && kind != 2) ||
        cnt > last || (kind == 2 && from != gone))
        return;
    np->heard_ms[from] = np->now;
    if (gone == np->me) {
        // The others are retiring this machine (its input stopped reaching them for the room's drop timeout, or the host dropped
        // it): once one remaining peer reports, they all agree, so there is no room left to play in.
        if (kind == 1) room_closed(np, "this machine was dropped from the room: its input stopped reaching the others");
        return;
    }
    if (np->s->net.gone_from[gone]) return;   // settled
    // the leaver's frames this report holds, as if they had come from it (the next contiguous ones only)
    PadFrame f[256];
    for (u32 i = 0; i < cnt; i++) pad_read(buf + LEAVE_HDR + i * PAD_WIRE_SIZE, &f[i]);
    if (cnt) net_inject(&np->s->net, gone, last - cnt + 1, f, cnt);
    leave_begin(np, gone, kind == 2 ? "bye" : "report");
    if (kind == 1 && np->lv[gone].active) {
        np->lv[gone].last[from] = last;
        np->lv[gone].have |= (u8)(1u << from);
    }
}

// A packet from a stream already retired: it was away and is back. It is told (a REPORT naming it), at most every LEAVE_REPORT_MS,
// so it closes instead of waiting for a room that no longer plays it.
static void leave_tell_gone(Netplay *np, s32 g)
{
    if (!np->s || g < 0 || g >= NET_MAX_STREAMS || g == np->me || !np->s->net.gone_from[g] || np->now < np->lv[g].next_send) return;
    u8 buf[LEAVE_HDR + NETPLAY_LEAVE_FRAMES * PAD_WIRE_SIZE];
    u32 len = leave_make(np, 1, g, buf);
    out_payload(np, g, buf, len);
    np->lv[g].next_send = np->now + LEAVE_REPORT_MS;
}
void np_leave_tell_gone(Netplay *np, s32 g);
void np_leave_tell_gone(Netplay *np, s32 g) { leave_tell_gone(np, g); }

static void leave_step(Netplay *np)
{
    if (np->phase != NP_PLAYING || !np->s) return;
    NetState *n = &np->s->net;
    // the drop timeout (netplay_gap): nothing heard at all, or the session waiting for the stream's input that long (a peer whose
    // app is stuck says "still here" but stamps nothing); a peer counting down to resume is coming back
    const u64 drop = np->drop_ms ? np->drop_ms : NETPLAY_DROP_S * 1000u;
    for (s32 g = 0; g < np->streams; g++) {
        if (g == np->me || n->gone_from[g] || np->lv[g].active) continue;
        if (np->away_in[g].resume_until > np->now) continue;
        if (np->now > np->heard_ms[g] + drop) leave_begin(np, g, "silent");
        else if (np->block_ms[g] && np->now >= np->block_ms[g] + drop) leave_begin(np, g, "no input");
    }
    if (np->phase != NP_PLAYING) return;
    for (s32 g = 0; g < np->streams; g++) {
        struct NpLeave *l = &np->lv[g];
        if (!l->active) continue;
        if (l->done && np->now > l->done_ms + LEAVE_LINGER_MS) continue;
        // ours: what we hold of it now (frozen: its packets are ignored since the leave began; only other
        // reports can extend it)
        l->last[np->me] = n->have_thru[g];
        l->have |= (u8)(1u << np->me);
        if (np->now >= l->next_send) {
            u8 buf[LEAVE_HDR + NETPLAY_LEAVE_FRAMES * PAD_WIRE_SIZE];
            u32 len = leave_make(np, 1, g, buf);
            for (s32 d = 0; d < np->streams; d++)   // (the leaver too: one only away, back, learns it was dropped)
                if (d != np->me && (d == g || (!n->gone_from[d] && !np->lv[d].active))) out_payload(np, d, buf, len);
            l->next_send = np->now + LEAVE_REPORT_MS;
        }
        if (l->done) continue;
        // every remaining peer's report in: retire at the first tick nobody has
        u8 remaining = 0;
        for (s32 d = 0; d < np->streams; d++)
            if (!n->gone_from[d] && !np->lv[d].active) remaining |= (u8)(1u << d);
        if ((l->have & remaining) != remaining) continue;
        u64 mx = 0;
        for (s32 d = 0; d < np->streams; d++)
            if (((remaining >> d) & 1u) && l->last[d] > mx) mx = l->last[d];
        if (n->have_thru[g] < mx) continue;   // a report's frames not in yet (a gap): the next ones fill it
        PadFrame gone = pad_sys(PAD_SYS_GONE);
        if (!net_retire(n, g, mx + 1, &gone)) {
            char m[96];
            snprintf(m, sizeof m, "cannot retire stream %d at tick %llu", (int)g, (unsigned long long)(mx + 1));
            fail(np, m);
            return;
        }
        l->done = true;
        l->done_ms = np->now;
        l->tick = mx + 1;
        np->gone_tick[g] = mx + 1;
        np->leaving &= (u8)~(1u << g);
        printf("GONE stream %d at tick %llu (reports from %02x)\n", (int)g, (unsigned long long)(mx + 1), (unsigned)l->have);
        fflush(stdout);
    }
}

void netplay_leave(Netplay *np)
{
    if (!np || np->said_bye) return;
    np->said_bye = true;
    if (np->phase != NP_PLAYING || !np->s) return;
    u8 buf[LEAVE_HDR + NETPLAY_LEAVE_FRAMES * PAD_WIRE_SIZE];
    u32 len = leave_make(np, 2, np->me, buf);
    for (s32 k = 0; k < 3; k++)   // three copies: a lost BYE costs the others the silence timeout
        for (s32 d = 0; d < np->streams; d++)
            if (d != np->me && !np->s->net.gone_from[d]) out_raw(np, d, buf, len);
    printf("BYE stream %d at tick %llu\n", (int)np->me, (unsigned long long)np->s->tick);
    fflush(stdout);
}

bool netplay_set_input_opts(Netplay *np, const SmInputOpts want[MGAME_COUNT])
{
    if (!np) return false;
    memcpy(np->opts_want, want, sizeof np->opts_want);
    np->opts_on = true;
    memset(np->opt_stamp.sent, 0, sizeof(u64) * FS_OPT_PIECES);
    np->opt_stamp.done_sent = 0;
    return true;
}

bool netplay_set_input_rule(Netplay *np, const SmInputRule *want)
{
    if (!np) return false;
    np->inrule_want = *want;
    np->inrule_on = true;
    memset(np->opt_stamp.sent + FS_OPT_PIECES, 0, sizeof(u64) * SM_INOPT_COUNT);
    return true;
}

bool netplay_set_theme_rotation(Netplay *np, u32 allow, bool repeat)
{
    if (!np || !np->host) return false;
    if (!np->rot_on || np->rot_allow != allow || np->rot_repeat != repeat) np->rot_sent = 0;   // (a change goes out at once)
    np->rot_on = true, np->rot_allow = allow, np->rot_repeat = repeat;
    return true;
}

bool netplay_request_night(Netplay *np, bool night)
{
    if (!np || !np->host || !np->fs) return false;
    np->night_req = night ? 2 : 1;
    return true;
}

// Who in the room lacks the night pack (netplay.h "The night pack"): a lane present in the room or granted a seat whose HELLO (or,
// for a lane a spectator was seated on, that spectator's HELLO) said so, this machine itself, or a spectator still watching.
bool netplay_night_blocked(const Netplay *np, char *who, size_t n)
{
    if (who && n) who[0] = 0;
    if (!np || !np->host || !np->fs) return false;
    const RoomState *r = &np->fs->st.room;
    const u8 lanes = (u8)((r->present | r->seat) & ~r->gone);
    for (s32 l = 0; l < NET_MAX_STREAMS; l++) {
        if (!((lanes >> l) & 1u)) continue;
        bool lacks;
        if (l == np->me) lacks = np->cfg.no_night_pack;
        else if ((np->night_lane_set >> l) & 1u) lacks = ((np->night_lane_lack >> l) & 1u) != 0;
        else if ((np->hs.heard >> l) & 1u) lacks = !(np->hs.their_flags[l] & HS_FLAG_NIGHT_PACK);
        else continue;   // (not heard yet: nothing known)
        if (!lacks) continue;
        if (who && n) snprintf(who, n, "NIGHT: P%d HAS NO NIGHT PACK", (int)l + 1);
        return true;
    }
    for (s32 i = 0; i < NET_MAX_SPECS; i++) {
        const NpSpecOut *o = &np->spec[i];
        if (!o->active || np->grant[i].stamped || (o->flags & HS_FLAG_NIGHT_PACK)) continue;   // (a seated one counts by its lane)
        if (who && n) snprintf(who, n, "NIGHT: A SPECTATOR HAS NO NIGHT PACK");
        return true;
    }
    return false;
}

// The room's first day theme for one that can't stay on a night-only theme (party_day_theme: the host's first theme when it is a day
// one, else the Default, else the first day one). -1: none.
static s32 night_day_theme(const SessionContent *c)
{
    const u8 t = c ? party_day_theme(c) : (u8)PARTY_NONE;
    return t != (u8)PARTY_NONE ? (s32)t : -1;
}

// The host's night frame (outside a match and a barrier): the room's mode is the host's choice unless someone lacks the night pack
// (netplay_night_blocked), then day. Then, the same way, a night-only theme left by day for the first day theme, and back.
static bool night_frame(Netplay *np, PadFrame *f)
{
    FSession *fs = np->fs;
    if (!np->host || !fs || fs->st.phase == SESSION_MATCH) return false;
    if (np->night_req) np->night_want = np->night_req == 2 ? 1 : 0, np->night_req = 0;
    const bool now = session_night(&fs->st);
    if (np->night_want < 0) np->night_want = now ? 1 : 0;
    char who[48];
    const bool blocked = netplay_night_blocked(np, who, sizeof who);
    const bool want = np->night_want == 1 && !blocked;
    if (want != now) {
        if (np->night_sent && fs->st.tick < np->night_sent + FS_OPT_RESEND_TICKS) return false;   // (one in flight: its tick is not here yet)
        np->night_sent = fs->st.tick ? fs->st.tick : 1;
        // (the day frame itself moves a night-only theme to the first day theme, party_night_set: remember it to give it back)
        const SessionContent *c0 = fs->content;
        const u8 th0 = fs->st.party.theme;
        if (!want && blocked && c0 && th0 < c0->nthemes && c0->themes[th0].night_only && night_day_theme(c0) >= 0)
            np->night_theme_back = (u8)(th0 + 1), np->night_theme_day = (u8)night_day_theme(c0);
        printf("NIGHT frame %s stamped at tick %llu%s%s\n", want ? "night" : "day", (unsigned long long)np->s->tick, blocked ? ": " : "", blocked ? who : "");
        fflush(stdout);
        *f = pad_sys_night(want);
        return true;
    }
    np->night_sent = 0;
    const SessionContent *c = fs->content;
    const u8 th = fs->st.party.theme;
    s32 to = -1;
    if (!now && blocked && c && th < c->nthemes && c->themes[th].night_only) {   // a night-only theme by day: the first day theme
        to = night_day_theme(c);
        if (to >= 0 && !np->night_theme_back) np->night_theme_back = (u8)(th + 1), np->night_theme_day = (u8)to;
    } else if (now && np->night_theme_back && th == np->night_theme_day) {   // night again: back to it
        to = np->night_theme_back - 1;
    } else if (now || th != np->night_theme_day) {
        np->night_theme_back = 0;   // (the host has moved the room elsewhere since: nothing to give back)
    }
    if (to < 0 || to == th) return false;
    if (np->night_theme_sent && fs->st.tick < np->night_theme_sent + FS_OPT_RESEND_TICKS) return false;
    np->night_theme_sent = fs->st.tick ? fs->st.tick : 1;
    if (now) np->night_theme_back = 0;
    printf("NIGHT theme %d -> %d stamped at tick %llu\n", (int)th, (int)to, (unsigned long long)np->s->tick);
    fflush(stdout);
    *f = pad_sys_theme((u8)to);
    return true;
}

bool netplay_request_theme(Netplay *np, s32 theme)
{
    if (!np || !np->host || !np->fs || theme < 0 || theme >= 24) return false;
    np->theme_req = (u8)(theme + 1);
    return true;
}

bool netplay_night_pending(const Netplay *np, bool *night)
{
    if (!np || !np->host || !np->night_req) return false;
    *night = np->night_req == 2;
    return true;
}

// This stream's frame for the tick being stamped: the pad, or while this view shows the all-ready barrier
// open, a ready frame once our side is ready and a neutral one before (FRONTEND §3.10).
static PadFrame barrier_frame(Netplay *np, const PadFrame *pad)
{
    PadFrame f;
    memset(&f, 0, sizeof f);
    FSession *fs = np->fs;
    s32 kind = fs ? fsession_barrier_kind(fs) : 0;
    if (!kind) {
        if (pack_frame(np, &f)) return f;        // the host's change of the room's pack
        if (spec_seat_frame(np, &f)) return f;   // the host grants a seat (FRONTEND §3.11)
        if (night_frame(np, &f)) return f;   // the host's day / night, over no match's input (and the night pack's rule)
        if (np->host && np->theme_req && fs && fs->st.phase != SESSION_MATCH) {   // the host's pick from the shell's theme list
            const u8 theme = (u8)(np->theme_req - 1);
            np->theme_req = 0;
            if (theme != fs->st.party.theme) return pad_sys_theme(theme);
        }
        // the players' input options and the host's room rules over them (stamped while the state lacks them, never in a match)
        if (fs && np->inrule_on && np->host && fsession_inrule_frame(fs, &np->inrule_want, &np->opt_stamp, &f)) return f;
        if (fs && np->rot_on && np->host && fsession_rot_frame(fs, np->rot_allow, np->rot_repeat, &np->rot_sent, &f)) return f;   // (the theme rotation)
        if (fs && np->opts_on && !np->watching && np->me >= 0 && fsession_opts_frame(fs, np->me, np->opts_want, &np->opt_stamp, &f)) return f;
        if (pad) f = *pad;
        pad_sanitize(&f);
        return f;
    }
    bool confirmed = net_confirmed(&np->s->net) >= fs->st.phase_tick + 1;   // the step that opened it
    const bool cant = (kind == 3 && np->event_cant) || (kind == 2 && np->load_cant);   // (the match can't load here: FsState RoomState.load_cant)
    bool ready = confirmed && (kind == 1 || (np->assets_ready && np->app_ready) || (kind == 2 && np->load_cant));
    if (ready) {
        if (!np->ready_sent_tick) {
            printf("READY stream %d for %s at tick %llu\n", (int)np->me, kind == 1 ? "the stage select" : kind == 3 ? "the special event" : "the match",
                   (unsigned long long)np->s->tick);
            fflush(stdout);
        }
        np->ready_sent_tick = np->s->tick;
        return !cant ? pad_sys(PAD_SYS_READY) : kind == 2 ? pad_sys_ready_noload() : pad_sys_ready_cant();
    }
    return f;
}

// --- stats -------------------------------------------------------------------------------------------

static void stats_update(Netplay *np, u64 resim_before)
{
    NetState *n = &np->s->net;
    NetplayStats *st = &np->st;
    u64 resim_now = np->s->st_resim_ticks;
    if (resim_now > resim_before) st->last_depth = resim_now - resim_before;
    st->rollbacks = n->st_rollbacks;
    st->resim_ticks = resim_now;
    st->max_depth = np->s->st_max_depth;
    st->confirmed = net_confirmed(n);
    st->stalls = np->s->st_stalls;
    st->holds = np->s->st_holds;
    st->frames_ahead = session_frames_ahead(np->s);
    st->desynced = n->desynced;
    st->desync_tick = n->desync_tick;
    st->desync_stream = n->desync_stream;
    if (np->now - np->win_start >= 1000) {
        f32 secs = (f32)(np->now - np->win_start) / 1000.0F;
        st->resim_per_sec = (f32)(resim_now - np->win_resim) / secs;
        st->rollbacks_per_sec = (f32)(n->st_rollbacks - np->win_rb) / secs;
        np->win_start = np->now;
        np->win_resim = resim_now;
        np->win_rb = n->st_rollbacks;
    }
    // Ping: the round trip from stamping an input to that peer acking it.
    u64 h = n->have_thru[np->me];
    for (u64 t = np->stamped_thru + 1; t <= h; t++) np->stamp_ms[t % NP_PING_RING] = np->now;
    if (h > np->stamped_thru) np->stamped_thru = h;
    for (s32 d = 0; d < np->streams; d++) {
        if (d == np->me) continue;
        u64 a = n->acked_thru[d][np->me];
        if (a <= np->acked_seen[d] || a > np->stamped_thru || a + NP_PING_RING <= np->stamped_thru) continue;
        np->acked_seen[d] = a;
        f32 sample = (f32)(np->now - np->stamp_ms[a % NP_PING_RING]);
        st->ping_ms[d] = st->ping_ms[d] > 0.0F ? st->ping_ms[d] * 0.8F + sample * 0.2F : sample;
        if (np->ping_last[d] > 0.0F) {   // (RFC 3550 6.4.1: J += (|D| - J) / 16)
            f32 dv = sample - np->ping_last[d];
            st->jitter_ms[d] += ((dv < 0.0F ? -dv : dv) - st->jitter_ms[d]) / 16.0F;
        }
        np->ping_last[d] = sample;
    }
}

// The latched desync (net.h): said once, and with desync_dir the confirmed snapshots still in the ring nearest
// its tick written for the other peer's to be diffed against (desyncdump.h). Reads the ring; never steps.
static void desync_note(Netplay *np)
{
    const NetState *n = &np->s->net;
    np->desync_noted = true;
    printf("DESYNC at tick %llu: ours %016llx, stream %d's %016llx (room %s, stream %d)\n", (unsigned long long)n->desync_tick,
           (unsigned long long)n->desync_local, (int)n->desync_stream, (unsigned long long)n->desync_remote,
           np->room_code[0] ? np->room_code : "-", (int)np->me);
    fflush(stdout);
    if (!np->cfg.desync_dir || !sm_cache_mkdirs(np->cfg.desync_dir)) return;
    const Session *s = np->s;
    u64 conf = session_confirmed(s), lo = s->tick >= s->ring.slots ? s->tick - s->ring.slots + 1 : 0;
    // the DESYNC_STATES confirmed ticks still in the ring nearest the latched one, ascending
    u64 cand[64], ticks[DESYNC_STATES], sums[DESYNC_STATES];
    const u8 *states[DESYNC_STATES];
    s32 nc = 0, k = 0;
    for (u64 t = lo; t <= conf && t <= s->tick && nc < 64; t++)
        if (snap_get(&s->ring, t)) cand[nc++] = t;
#define DIST(t) ((t) > n->desync_tick ? (t) - n->desync_tick : n->desync_tick - (t))
    while (k < DESYNC_STATES && nc > 0) {
        s32 best = 0;
        for (s32 i = 1; i < nc; i++)
            if (DIST(cand[i]) < DIST(cand[best])) best = i;
        ticks[k++] = cand[best];
        cand[best] = cand[--nc];
    }
#undef DIST
    for (s32 i = 1; i < k; i++)   // (a handful: insertion sort)
        for (s32 j = i; j > 0 && ticks[j - 1] > ticks[j]; j--) {
            u64 t = ticks[j];
            ticks[j] = ticks[j - 1];
            ticks[j - 1] = t;
        }
    for (s32 i = 0; i < k; i++) {
        states[i] = snap_get(&s->ring, ticks[i]);
        snap_sum(&s->ring, ticks[i], &sums[i]);
    }
    DesyncInfo info = { NETPLAY_BUILD_ID, n->desync_tick, n->desync_local, n->desync_remote, n->desync_stream, np->me, "" };
    snprintf(info.room, sizeof info.room, "%s", np->room_code);
    char stamp[40], err[200];
    applog_stamp(stamp, sizeof stamp);
    applog_rotate(np->cfg.desync_dir, DESYNC_PREFIX, ".smds", APPLOG_KEEP - 1);
    applog_rotate(np->cfg.desync_dir, DESYNC_PREFIX, ".txt", APPLOG_KEEP - 1);
    snprintf(np->desync_path, sizeof np->desync_path, "%s/" DESYNC_PREFIX "%s_%s_s%d.smds", np->cfg.desync_dir, stamp,
             np->room_code[0] ? np->room_code : "direct", (int)np->me);
    if (!desync_dump_write(np->desync_path, &info, k, ticks, sums, states, err, sizeof err)) {
        fprintf(stderr, "netplay: desync dump: %s\n", err);
        np->desync_path[0] = 0;
        return;
    }
    printf("DESYNC dump %s (%d states, ticks %llu..%llu)\n", np->desync_path, (int)k, (unsigned long long)(k ? ticks[0] : 0),
           (unsigned long long)(k ? ticks[k - 1] : 0));
    fflush(stdout);
}

// One NETSTATS line (stats_every_ms): the session's counters since the last line and each peer's ping and
// input packets per second (a peer sends one a frame, ~60/s: fewer is loss or a slow peer).
static void stats_line(Netplay *np)
{
    const NetState *n = &np->s->net;
    const NetplayStats *st = &np->st;
    f64 secs = np->stats_ms ? (f64)(np->now - np->stats_ms) / 1000.0 : 0.0;
    char peers[400] = "";
    for (s32 d = 0; d < np->streams; d++) {
        if (d == np->me) continue;
        size_t l = strlen(peers);
        u64 rx = np->rx_pkts[d] - np->rx_seen[d];
        np->rx_seen[d] = np->rx_pkts[d];
        snprintf(peers + l, sizeof peers - l, " s%d %.0fms %.0f/s%s", (int)d, (double)st->ping_ms[d], secs > 0.0 ? (f64)rx / secs : 0.0,
                 n->gone_from[d] ? " gone" : np->lv[d].active ? " leaving" : "");
    }
    struct NpStatsMark now = { st->rollbacks, st->resim_ticks, st->stalls, st->holds, n->st_pkt_in, n->st_pkt_out,
                               n->st_frames_dup, n->st_gap_drop, n->st_bad_pkt };
#define D(f) (unsigned long long)(now.f - np->stats_prev.f)
    fprintf(stderr,
            "NETSTATS tick %llu confirmed %llu | ping, input pkts:%s | rollbacks +%llu (total %llu), depth max %llu last %llu, resim +%llu "
            "ticks | stalls +%llu holds +%llu, asset holds %llu | pkts in +%llu out +%llu, resent frames +%llu, gaps +%llu, bad +%llu | "
            "ahead %.2f\n",
            (unsigned long long)np->s->tick, (unsigned long long)st->confirmed, peers, D(rollbacks), (unsigned long long)st->rollbacks,
            (unsigned long long)st->max_depth, (unsigned long long)st->last_depth, D(resim), D(stalls), D(holds),
            (unsigned long long)st->asset_holds, D(pkt_in), D(pkt_out), D(dup), D(gap), D(bad), (double)st->frames_ahead);
#undef D
    np->stats_prev = now;
    np->stats_ms = np->now;
}

// --- the frame ---------------------------------------------------------------------------------------

u16 netplay_host_port(const Netplay *np) { return np && np->hostrelay ? hostrelay_port(np->hostrelay) : 0; }

bool netplay_kick(Netplay *np, u8 slot)
{
    if (!np || !np->hostrelay || (slot < RELAY_MAX_SLOTS && (s32)slot == np->me)) return false;
    const bool ok = hostrelay_kick(np->hostrelay, np->rc.room, slot);
    // a player: its stream's retirement starts now (the others hear this host's REPORTs) rather than at the drop timeout
    if (ok && slot < NET_MAX_STREAMS && np->phase == NP_PLAYING && np->s) leave_begin(np, slot, "removed by the host");
    return ok;
}

// --- gaps: the pause screen, the countdown, the drop (netplay.h "GAPS", FRONTEND §3.10 "Gaps") --------------------------------

// The streams the session waits for now: their input is a whole prediction window behind this machine's tick, or they don't
// ack what this machine sent (they don't hear it).
static u8 gap_blocking(const Netplay *np)
{
    const NetState *n = &np->s->net;
    u8 m = 0;
    for (s32 p = 0; p < np->streams && p < NET_MAX_STREAMS; p++) {
        if (p == np->me || !n->occupied[p] || n->local[p] || n->gone_from[p]) continue;
        if (np->s->tick + 1 > n->have_thru[p] + (u64)n->max_predict) m |= (u8)(1u << p);
        else if (np->me >= 0 && net_next_local_tick(n, np->me) > n->acked_thru[p][np->me] + NET_SEND_WINDOW) m |= (u8)(1u << p);
    }
    return m;
}

static bool gap_in_match(const Netplay *np) { return np->fs && np->fs->st.phase == SESSION_MATCH && np->fs->st.timer == 0; }

// The latest a peer's countdown runs to (0 none).
static u64 gap_peer_resume(const Netplay *np)
{
    u64 r = 0;
    for (s32 g = 0; g < np->streams && g < NET_MAX_STREAMS; g++)
        if (g != np->me && !np->s->net.gone_from[g] && np->away_in[g].resume_until > np->now && np->away_in[g].resume_until > r)
            r = np->away_in[g].resume_until;
    return r;
}

static void gap_countdown(Netplay *np, const char *why)
{
    np->resume_until = np->now + NETPLAY_RESUME_MS;
    np->resume_sent = 0;
    printf("RESUME countdown %u ms (%s) at tick %llu\n", (unsigned)NETPLAY_RESUME_MS, why, (unsigned long long)np->s->tick);
    fflush(stdout);
}

// Before the step: whether this frame may advance. This machine back from a long frame of its own, or the input it waited a gap
// for back: the countdown (in a match), told to the others; a peer's countdown holds this machine too.
static bool gap_pre(Netplay *np)
{
    const u64 away = np->frame_ms && np->now > np->frame_ms ? np->now - np->frame_ms : 0;
    np->frame_ms = np->now;
    if (away >= NETPLAY_GAP_MS) {   // this machine was the one away: nobody else was waiting on anyone
        for (s32 g = 0; g < NET_MAX_STREAMS; g++) {
            np->block_ms[g] = 0;
            if (np->heard_ms[g] < np->now) np->heard_ms[g] = np->now;   // (what they sent meanwhile may have overflowed the socket)
        }
        np->stall_ms = 0, np->gap_shown = false;
        printf("AWAY back after %.1f s at tick %llu\n", (double)away / 1000.0, (unsigned long long)np->s->tick);
        fflush(stdout);
        if (gap_in_match(np)) gap_countdown(np, "this machine was away");
    }
    const u8 who = gap_blocking(np);
    if (np->stall_ms && np->gap_shown && !who) {   // the input came back
        printf("GAP over after %.1f s at tick %llu\n", (double)(np->now - np->stall_ms) / 1000.0, (unsigned long long)np->s->tick);
        fflush(stdout);
        if (!np->gap_resumed && gap_in_match(np)) gap_countdown(np, "the gap is over");
        np->stall_ms = 0, np->gap_shown = false;
    }
    if (np->resume_until > np->now && np->now >= np->resume_sent + 100u) {   // ours, to the others (a lost one: the next)
        u8 b[AWAY_SIZE];
        away_make(b, np->me, NP_GAP_RESUMING, (u32)(np->resume_until - np->now));
        for (s32 d = 0; d < np->streams && d < NET_MAX_STREAMS; d++)
            if (d != np->me && !np->s->net.gone_from[d]) out_payload(np, d, b, AWAY_SIZE);
        np->resume_sent = np->now;
    }
    if (np->resume_until && np->resume_until <= np->now) np->resume_until = 0;
    return np->resume_until > np->now || gap_peer_resume(np) > np->now;
}

// After the step: the stall's length and whom it waits for (the screen, the drop timeout).
static void gap_post(Netplay *np, SessionStep r)
{
    const u8 who = gap_blocking(np);
    for (s32 g = 0; g < NET_MAX_STREAMS; g++) {
        if (!((who >> g) & 1u)) np->block_ms[g] = 0;
        else if (!np->block_ms[g]) np->block_ms[g] = np->now;
    }
    if (r != SESSION_STALLED || !who) {
        if (r == SESSION_ADVANCED || r == SESSION_IDLE) np->stall_ms = 0, np->gap_shown = false;
        return;
    }
    if (!np->stall_ms) np->stall_ms = np->now, np->gap_resumed = false;
    np->pace.stall_who |= who;   // (the pacing log: whom this frame waited for, and whether they said they were busy)
    for (s32 g = 0; g < NET_MAX_STREAMS; g++)
        if (((who >> g) & 1u) && np->away_in[g].ms && np->now <= np->away_in[g].ms + NETPLAY_AWAY_MS + 250u) np->pace.stall_busy |= (u8)(1u << g);
    for (s32 g = 0; g < NET_MAX_STREAMS; g++)
        if (((who >> g) & 1u) && np->away_in[g].resume_until > np->now) np->gap_resumed = true;
    if (np->now >= np->stall_ms + NETPLAY_GAP_MS) {
        if (!np->gap_shown || np->gap_who != who) {
            printf("GAP waiting for streams %02x since %.1f s at tick %llu\n", (unsigned)who, (double)(np->now - np->stall_ms) / 1000.0,
                   (unsigned long long)np->s->tick);
            fflush(stdout);
        }
        np->gap_shown = true;
        np->gap_who = who;
    }
}

bool netplay_gap(const Netplay *np, NetplayGap *out)
{
    memset(out, 0, sizeof *out);
    if (!np || np->phase != NP_PLAYING) return false;
    out->drop_ms = np->drop_ms ? np->drop_ms : NETPLAY_DROP_S * 1000u;
    if (np->watching) {   // a spectator: the players' confirmed input stopped coming
        if (np->w.state != NW_WATCH || !np->w.frontier_ms || np->now < np->w.frontier_ms + NETPLAY_GAP_MS) return false;
        out->waiting = out->spectating = true;
        out->waited_ms = (u32)(np->now - np->w.frontier_ms);
        return true;
    }
    if (!np->s) return false;
    const u64 peer = gap_peer_resume(np), until = np->resume_until > peer ? np->resume_until : peer;
    if (until > np->now) out->resuming = true, out->resume_ms = (u32)(until - np->now);
    if (np->gap_shown && np->stall_ms) out->waiting = true, out->waited_ms = (u32)(np->now - np->stall_ms);
    if (!out->waiting && !out->resuming) return false;
    out->who = np->gap_who;
    u64 first = 0;   // the soonest drop
    for (s32 g = 0; g < NET_MAX_STREAMS; g++) {
        if (!((out->who >> g) & 1u)) continue;
        const struct NpAwayIn *a = &np->away_in[g];
        if (a->resume_until > np->now) out->why[g] = NP_GAP_RESUMING;
        else if (np->now >= np->heard_ms[g] + 500u) out->why[g] = NP_GAP_LOST;
        else if (np->now < a->ms + 1000u) out->why[g] = a->state == NP_GAP_LOADING ? NP_GAP_LOADING : NP_GAP_BUSY;
        else out->why[g] = NP_GAP_DEAF;
        u64 at = np->heard_ms[g] + out->drop_ms;
        if (np->block_ms[g] && np->block_ms[g] + out->drop_ms < at) at = np->block_ms[g] + out->drop_ms;
        if (!first || at < first) first = at;
    }
    if (out->waiting) out->drop_in_ms = first > np->now ? (u32)(first - np->now) : 0;
    out->can_drop = np->host && out->waiting;
    return true;
}

bool netplay_drop(Netplay *np, u8 streams)
{
    if (!np || !np->host || np->watching || np->phase != NP_PLAYING || !np->s) return false;
    bool any = false;
    for (s32 g = 0; g < np->streams && g < NET_MAX_STREAMS; g++) {
        if (!((streams >> g) & 1u) || g == np->me || np->s->net.gone_from[g] || np->lv[g].active) continue;
        printf("DROP stream %d by the host at tick %llu\n", (int)g, (unsigned long long)np->s->tick);
        fflush(stdout);
        if (np->hostrelay) (void)hostrelay_kick(np->hostrelay, np->rc.room, (u8)g);   // (its own relay: the dropped peer is told)
        leave_begin(np, g, "dropped by the host");
        any = true;
    }
    return any;
}

void netplay_test_blackout(Netplay *np, u32 ms)
{
    if (!np) return;
    np->blackout_until = np->now + ms;
    printf("BLACKOUT %u ms at tick %llu\n", (unsigned)ms, np->s ? (unsigned long long)np->s->tick : 0ull);
    fflush(stdout);
}

void netplay_test_away(Netplay *np, bool loading)
{
    if (!np || !np->s || np->me < 0) return;
    u8 b[AWAY_SIZE];
    away_make(b, np->me, loading ? NP_GAP_LOADING : NP_GAP_BUSY, 0);
    for (s32 g = 0; g < np->streams && g < NET_MAX_STREAMS; g++)
        if (g != np->me && !np->s->net.gone_from[g]) out_raw(np, g, b, AWAY_SIZE);
}

bool netplay_start_room(Netplay *np)
{
    return np && np->hostrelay && np->phase == NP_LOBBY && hostrelay_start_room(np->hostrelay, np->rc.room);
}

static void links_line(Netplay *np);

static SessionStep frame(Netplay *np, const PadFrame *pad, bool want_advance, u64 now_ms);

SessionStep netplay_frame(Netplay *np, const PadFrame *pad, bool want_advance, u64 now_ms)
{
    if (np->away) pthread_mutex_lock(&np->away->mu);   // (the whole frame: the spectators' relay requests use the transport too)
    const SessionStep r = frame(np, pad, want_advance, now_ms);
    away_publish(np);
    if (np->away) pthread_mutex_unlock(&np->away->mu);
    return r;
}

static SessionStep frame(Netplay *np, const PadFrame *pad, bool want_advance, u64 now_ms)
{
    netplay_pump(np, now_ms);
    if (np->hostrelay && np->now - np->links_ms >= NETPLAY_LINKS_MS) links_line(np);
    // The host removed this peer (hostrelay_kick): its relay answers everything it sends with that.
    if (np->relay && np->rc.state == RC_REFUSED && np->rc.refuse_reason == RELAY_REFUSE_KICKED && np->phase != NP_LOBBY &&
        np->phase != NP_FAILED)
        room_closed(np, relay_refuse_text(RELAY_REFUSE_KICKED));
    switch (np->phase) {
    case NP_LOBBY: lobby_step(np); break;
    case NP_HANDSHAKE: handshake_step(np); break;
    case NP_CONTENT: content_step(np); break;
    case NP_PLAYING: break;
    case NP_CATCHUP: break;
    case NP_FAILED:
    case NP_CLOSED: return SESSION_IDLE;
    }
    if (np->watching) { // a spectator: no stream, confirmed ticks only (spectate.c)
        SessionStep r = (np->phase == NP_CATCHUP || np->phase == NP_PLAYING) ? spec_watch_frame(np) : SESSION_IDLE;
        if (r == SESSION_ADVANCED) asset_cache_tick(np->cfg.cache);
        flush_out(np);
        return r;
    }
    if (np->phase != NP_PLAYING) {
        if (np->phase != NP_FAILED && np->phase != NP_CLOSED && np->phase != NP_LOBBY && np->now > np->phase_deadline)
            fail(np, "timed out before play");
        flush_out(np);
        return SESSION_IDLE;
    }
    hs_poll(&np->hs, np->now); // late HELLO answers ride on hs_recv; this is a no-op once done
    leave_step(np);
    if (np->phase != NP_PLAYING) {
        flush_out(np);
        return SESSION_IDLE;
    }
    np->assets_ready = match_assets(np);
    bool waiting = fsession_barrier_waiting(np->fs);
    if (!waiting) np->ready_sent_tick = 0;
    else if (!np->assets_ready || !np->app_ready) np->st.asset_holds++;
    spec_player_catchup(np);   // (a spectator just seated: its confirmed input until the peers' carries on)
    round_step(np);
    pack_live_step(np);
    if (np->phase != NP_PLAYING) {
        flush_out(np);
        return SESSION_IDLE;
    }
    PadFrame local[NET_MAX_STREAMS];
    memset(local, 0, sizeof local);
    local[np->me] = barrier_frame(np, pad);
    u64 before = np->s->st_resim_ticks;
    const bool hold = gap_pre(np);   // (the countdown after a gap: nothing advances)
    SessionStep r = session_frame(np->s, local, want_advance && !hold);
    if (np->s->st_resim_ticks > before) {   // (the pacing counters: one rollback at most a session_frame)
        const u32 d = (u32)(np->s->st_resim_ticks - before);
        np->pace.rollbacks++, np->pace.resim_ticks += d;
        if (d > np->pace.depth_max) np->pace.depth_max = d;
    }
    if (np->s->tick > np->pace_hi) np->pace_hi = np->s->tick;
    gap_post(np, r);
    if (r == SESSION_ADVANCED) asset_cache_tick(np->cfg.cache);
    spec_serve(np);   // spectators: admissions, the feed, snapshots, the log (FRONTEND §3.11)
    match_assets(np); // start this frame's build or transfer now rather than next frame
    stats_update(np, before);
    if (np->st.desynced && !np->desync_noted) desync_note(np);
    if (np->cfg.stats_every_ms && np->now - np->stats_ms >= np->cfg.stats_every_ms) stats_line(np);
    flush_out(np);
    return r;
}

bool netplay_set_delay(Netplay *np, s32 delay)
{
    if (!np || np->cfg.mode != NP_RELAY_HOST || np->phase != NP_LOBBY) return false;
    np->cfg.delay = delay == NETPLAY_DELAY_AUTO ? delay : delay < 1 ? 1 : delay > HS_DELAY_MAX ? HS_DELAY_MAX : delay;
    if (delay != NETPLAY_DELAY_AUTO) np->delay = np->cfg.delay;
    return true;
}

s32 netplay_links(Netplay *np, NetplayLink *out, s32 max)
{
    if (!np || !np->hostrelay) return 0;
    HostRelayRoom r;
    if (hostrelay_rooms(np->hostrelay, &r, 1) < 1) return 0;
    const HostRelayMember *pl[RELAY_MAX_SLOTS];
    s32 n = 0, k = 0;
    for (s32 i = 0; i < r.nmembers && n < RELAY_MAX_SLOTS; i++)
        if (!r.members[i].listener) pl[n++] = &r.members[i];
    if (n < 3) return 0;
    for (s32 i = 0; i < n; i++)
        for (s32 j = i + 1; j < n; j++) {
            const HostRelayMember *a = pl[i]->base <= pl[j]->base ? pl[i] : pl[j], *b = a == pl[i] ? pl[j] : pl[i];
            if (k >= max) return k;
            NetplayLink *l = &out[k++];
            *l = (NetplayLink){ .a = a->base, .b = b->base, .via_host_ms = RELAY_RTT_NONE, .direct_ms = RELAY_RTT_NONE };
            l->host_leg = a->base == 0;
            if (a->rtt_ms != RELAY_RTT_NONE && b->rtt_ms != RELAY_RTT_NONE) l->via_host_ms = (u16)(a->rtt_ms + b->rtt_ms);
            if (l->host_leg) continue;
            // the two ends' reports of the probes between them: the better answer (a NAT may let one way through only)
            const bool ra = (a->links >> b->base) & 1u, rb = (b->links >> a->base) & 1u;
            const u16 ma = ra ? a->link_ms[b->base] : (u16)RELAY_RTT_NONE, mb = rb ? b->link_ms[a->base] : (u16)RELAY_RTT_NONE;
            l->direct_known = ra || rb;
            l->direct_ms = ma < mb ? ma : mb;
        }
    return k;
}

s32 netplay_delay_estimate(Netplay *np, u16 *worst_ms)
{
    *worst_ms = HS_RTT_NONE;
    if (!np || !np->hostrelay) return 0;
    HostRelayRoom r;
    if (hostrelay_rooms(np->hostrelay, &r, 1) < 1) return 0;
    u16 a = HS_RTT_NONE, b = HS_RTT_NONE;
    for (s32 i = 0; i < r.nmembers; i++) {
        u16 v = r.members[i].listener ? (u16)HS_RTT_NONE : r.members[i].rtt_ms;
        if (v == HS_RTT_NONE) continue;
        if (a == HS_RTT_NONE || v > a) b = a, a = v;
        else if (b == HS_RTT_NONE || v > b) b = v;
    }
    if (a == HS_RTT_NONE) return 0;
    u32 w = (u32)a + (b == HS_RTT_NONE ? 0u : b);
    *worst_ms = (u16)(w >= HS_RTT_NONE ? HS_RTT_NONE - 1 : w);
    return hs_auto_delay(*worst_ms);
}

// A host's LINKS lines (3-4 players): the log of netplay_links, for the player and the problem reports.
static void links_line(Netplay *np)
{
    NetplayLink l[RELAY_MAX_SLOTS * RELAY_MAX_SLOTS / 2];
    s32 n = netplay_links(np, l, (s32)(sizeof l / sizeof l[0]));
    np->links_ms = np->now;
    for (s32 i = 0; i < n; i++) {
        char via[16], dir[32];
        if (l[i].via_host_ms == RELAY_RTT_NONE) snprintf(via, sizeof via, "-");
        else snprintf(via, sizeof via, "%u ms", (unsigned)l[i].via_host_ms);
        if (l[i].host_leg) {
            printf("LINKS p%d-p%d host leg %s\n", (int)l[i].a + 1, (int)l[i].b + 1, via);
            continue;
        }
        if (!l[i].direct_known) snprintf(dir, sizeof dir, "probing");
        else if (l[i].direct_ms == RELAY_RTT_NONE) snprintf(dir, sizeof dir, "no reply");
        else snprintf(dir, sizeof dir, "%u ms", (unsigned)l[i].direct_ms);
        printf("LINKS p%d-p%d via host %s direct %s\n", (int)l[i].a + 1, (int)l[i].b + 1, via, dir);
    }
    if (n) fflush(stdout);
}
