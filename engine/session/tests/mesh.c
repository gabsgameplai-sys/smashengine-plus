// mesh.c — N full peers over the in-memory lossy channel (slosh selftest.c netcode battery,
// FRONTEND §3.8 M2).
//
// Every run drives the shipped Session (the same session_frame the app calls) over a channel with
// latency, jitter, loss and duplication, and asserts, per slosh's netcode mandate:
//   (a) confirmed-tick checksums identical on every peer, every tick;
//   (b) rollbacks happened where the channel makes them inevitable, and not where the input delay
//       covers the latency;
//   (c) the final confirmed states are byte-identical (memcmp, not only checksums);
// plus harness health (no channel overflow, no failed restore, no gap drops, no bad packets, the
// recorder's licence). Mutation runs invert (a): the sums MUST diverge and the desync latch MUST
// fire on both sides. A detector that has never seen a desync is one nobody has tested.
#include <stdio.h>
#include <stdlib.h>

#include "../session.h"
#include "lossy_chan.h"
#include "mock_sim.h"

#define MAX_MACHINES NET_MAX_STREAMS

typedef struct Mesh Mesh;

typedef struct Peer {
    Mesh *mesh;
    s32 me;
    Session *s;
    MockSim sim;
    u64 *sums;  // confirmed checksum per tick (the (a) evidence)
    u64 max_note;
    bool admitted;
    u64 lead_sum, lead_n; // time-sync evidence: tick minus the slowest other peer, per iteration
} Peer;

typedef struct Run {
    const char *name;
    s32 machines;   // default 2
    s32 couch_slot; // >0: machine 0 also owns this stream from tick 0
    s32 latency, jitter, loss_pct, dup_pct;
    s32 delay, max_predict;
    u64 seed;
    u64 iters;
    s32 mode;           // MOCK_*
    u64 corrupt_tick;
    s32 expect_rollbacks; // -1 don't care, 0 none, 1 some
    bool time_sync;
    s32 skew_every;     // >0: machine 0's clock runs fast, one extra frame every N iterations
    s32 admit_slot, admit_owner;
    u64 admit_when, admit_at;
} Run;

struct Mesh {
    Chan *ch;
    Peer pr[MAX_MACHINES];
    s8 owner[NET_MAX_STREAMS];
    s32 np, ns;
    u64 now;
};

static void hook_send(void *user, s32 src, s32 dest, const u8 *buf, u32 len) {
    Peer *self = (Peer *)user;
    Mesh *m = self->mesh;
    (void)src;
    if (dest >= 0) {
        chan_push(m->ch, m->now, m->owner[dest], buf, len);
        return;
    }
    // Addressed to no stream: every machine that owns no occupied stream yet hears it.
    for (s32 i = 0; i < m->np; ++i) {
        if (i == self->me) continue;
        bool has = false;
        for (s32 s = 0; s < NET_MAX_STREAMS; ++s)
            if (m->pr[i].s->net.local[s] && m->pr[i].s->net.occupied[s]) has = true;
        if (!has) chan_push(m->ch, m->now, i, buf, len);
    }
}

static void hook_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes) {
    Peer *p = (Peer *)user;
    (void)in; (void)lanes;
    if (tick <= p->max_note) p->sums[tick] = sum;
}

// One frame of one machine: deliver, then session_frame with this machine's scripted pads.
static void peer_frame(Mesh *m, Peer *p, const Run *r) {
    u8 buf[CHAN_PKT];
    u32 len;
    Session *s = p->s;
    if (r->admit_slot > 0 && !p->admitted && s->tick == r->admit_when) {
        p->admitted = session_admit(s, r->admit_slot, r->admit_at, r->admit_owner == p->me);
        if (!p->admitted) p->admitted = true, p->sums[0] = 0xBAD; // flagged below
    }
    while (chan_pull(m->ch, m->now, p->me, buf, &len)) session_recv(s, buf, len);
    PadFrame local[NET_MAX_STREAMS];
    memset(local, 0, sizeof(local));
    for (s32 st = 0; st < NET_MAX_STREAMS; ++st)
        if (s->net.local[st] && s->net.occupied[st]) local[st] = mock_script(st, net_next_local_tick(&s->net, st));
    session_frame(s, local, s->tick < r->iters);
}

typedef struct MeshOut {
    u64 rollbacks, resim, stalls, holds, depth;
    double lead;
} MeshOut;

static int run_mesh(const Run *r, MeshOut *out) {
    int bad = 0;
    Mesh *m = (Mesh *)calloc(1, sizeof(Mesh));
    m->ch = (Chan *)calloc(1, sizeof(Chan));
    m->np = r->machines > 0 ? r->machines : 2;
    m->ns = r->couch_slot > 0 ? r->couch_slot + 1 : m->np;
    for (s32 s = 0; s < NET_MAX_STREAMS; ++s) m->owner[s] = (s8)(s < m->np ? s : 0);
    if (r->couch_slot > 0) m->owner[r->couch_slot] = 0;
    if (r->admit_slot > 0) m->owner[r->admit_slot] = (s8)r->admit_owner;
    s32 occ = r->admit_slot > 0 ? r->admit_slot : m->ns;
    m->ch->rng = r->seed;
    m->ch->latency = r->latency;
    m->ch->jitter = r->jitter;
    m->ch->loss_pct = r->loss_pct;
    m->ch->dup_pct = r->dup_pct;

    for (s32 i = 0; i < m->np; ++i) {
        Peer *p = &m->pr[i];
        p->mesh = m;
        p->me = i;
        p->max_note = r->iters;
        p->sums = (u64 *)calloc(r->iters + 1, sizeof(u64));
        mock_init(&p->sim, i, 0x5eed1234u);
        p->sim.mode = r->mode;
        p->sim.corrupt_from = r->corrupt_tick;
        SessionConfig c;
        session_config_defaults(&c);
        c.lanes = m->ns;
        c.streams = occ;
        c.local_stream = i;
        c.delay = r->delay;
        c.max_predict = r->max_predict ? r->max_predict : NET_DEFAULT_MAX_PREDICT;
        c.time_sync = r->time_sync;
        c.listener_every = r->admit_slot > 0 ? 1 : 0;
        SessionHooks h = { .user = p, .send = hook_send, .confirmed = hook_confirmed };
        p->s = session_create(&c, &mock_iface, &p->sim, &h);
        if (r->couch_slot > 0 && i == 0) session_local_claim(p->s, r->couch_slot);
    }

    u64 hard_cap = r->iters * 4 + 400;
    while (m->now < hard_cap) {
        ++m->now;
        for (s32 i = 0; i < m->np; ++i) {
            peer_frame(m, &m->pr[i], r);
            if (i == 0 && r->skew_every > 0 && m->now % (u64)r->skew_every == 0) peer_frame(m, &m->pr[i], r);
        }
        // time-sync evidence: how far machine 0 leads machine 1 while both are still running
        if (m->np >= 2 && m->pr[0].s->tick < r->iters && m->pr[1].s->tick < r->iters) {
            s64 d = (s64)m->pr[0].s->tick - (s64)m->pr[1].s->tick;
            m->pr[0].lead_sum += (u64)(d < 0 ? -d : d);
            m->pr[0].lead_n++;
        }
        bool done = true;
        for (s32 i = 0; i < m->np; ++i)
            if (m->pr[i].s->tick != r->iters || m->pr[i].s->net.ck_noted_thru < r->iters) done = false;
        if (done) break;
    }
    if (m->now >= hard_cap) { bad++; printf("  %s: never converged\n", r->name); }

    // harness health: these failing means the run proves nothing
    if (m->ch->overflow) { bad++; printf("  %s: channel overflow\n", r->name); }
    for (s32 i = 0; i < m->np; ++i) {
        Session *s = m->pr[i].s;
        if (s->st_restore_fail || s->st_note_stuck || s->st_used_stale) { bad++; printf("  %s: peer %d restore/note/stale\n", r->name, i); }
        if (s->net.st_gap_drop || s->net.st_bad_pkt) { bad++; printf("  %s: peer %d gap %llu bad %llu\n", r->name, i, (unsigned long long)s->net.st_gap_drop, (unsigned long long)s->net.st_bad_pkt); }
    }

    // (a) confirmed checksums, every peer against peer 0
    u64 noted = r->iters;
    for (s32 i = 0; i < m->np; ++i)
        if (m->pr[i].s->net.ck_noted_thru < noted) noted = m->pr[i].s->net.ck_noted_thru;
    u64 diverged_at = 0;
    for (u64 t = 1; t <= noted && !diverged_at; ++t)
        for (s32 i = 1; i < m->np; ++i)
            if (m->pr[0].sums[t] != m->pr[i].sums[t]) { diverged_at = t; break; }

    u64 rollbacks = 0, resim = 0, stalls = 0, holds = 0, depth = 0;
    for (s32 i = 0; i < m->np; ++i) {
        Session *s = m->pr[i].s;
        rollbacks += s->net.st_rollbacks;
        resim += s->st_resim_ticks;
        stalls += s->st_stalls;
        holds += s->st_holds;
        if (s->st_max_depth > depth) depth = s->st_max_depth;
    }

    if (r->admit_slot > 0) {
        for (s32 i = 0; i < m->np; ++i) {
            NetState *n = &m->pr[i].s->net;
            if (m->pr[i].sums[0] == 0xBAD || n->st_admits != 1 || n->st_admit_late) bad++;
            if (!n->occupied[r->admit_slot] || n->have_thru[r->admit_slot] <= r->admit_at) bad++;
        }
    }

    bool honest = r->mode == MOCK_HONEST;
    if (honest) {
        if (diverged_at) { bad++; printf("  %s: diverged at %llu\n", r->name, (unsigned long long)diverged_at); }
        for (s32 i = 0; i < m->np; ++i) {
            NetState *n = &m->pr[i].s->net;
            if (n->desynced) { bad++; printf("  %s: peer %d desync latch on an honest run\n", r->name, i); }
            if (n->st_ck_ok == 0) { bad++; printf("  %s: peer %d never compared a checksum\n", r->name, i); }
            if (r->expect_rollbacks == 0 && n->st_pred_miss) bad++;
        }
        if (r->expect_rollbacks == 1 && rollbacks == 0) { bad++; printf("  %s: expected rollbacks\n", r->name); }
        if (r->expect_rollbacks == 0 && rollbacks != 0) { bad++; printf("  %s: expected no rollbacks\n", r->name); }
        // (c) byte-identical at the newest common confirmed tick
        u64 fin = noted;
        for (s32 i = 0; i < m->np; ++i)
            if (m->pr[i].s->tick < fin) fin = m->pr[i].s->tick;
        MockState a, b;
        if (!session_snapshot(m->pr[0].s, fin, &a)) bad++;
        for (s32 i = 1; i < m->np; ++i)
            if (!session_snapshot(m->pr[i].s, fin, &b) || memcmp(&a, &b, sizeof(a)) != 0) { bad++; printf("  %s: final state differs (peer %d)\n", r->name, i); }
    } else {
        // The mutation: the sums MUST diverge at or after the corrupt tick (for LEAKY, after the
        // first rollback) and the exchange MUST latch on both sides of the broken peer.
        u64 from = r->mode == MOCK_LEAKY ? 1 : r->corrupt_tick;
        if (diverged_at == 0 || diverged_at < from) { bad++; printf("  %s: no divergence (at %llu)\n", r->name, (unsigned long long)diverged_at); }
        if (!m->pr[0].s->net.desynced || !m->pr[1].s->net.desynced) { bad++; printf("  %s: latch did not fire on both\n", r->name); }
        if (m->pr[0].s->net.desynced && m->pr[0].s->net.desync_tick < from) bad++;
    }

    double lead = m->pr[0].lead_n ? (double)m->pr[0].lead_sum / (double)m->pr[0].lead_n : 0.0;
    if (out) {
        out->rollbacks = rollbacks; out->resim = resim; out->stalls = stalls;
        out->holds = holds; out->depth = depth; out->lead = lead;
    }
    printf("mesh[%-16s] peers=%d streams=%d loss=%d%% lat=%d+%d dup=%d%% t=%llu rb=%llu resim=%llu depth=%llu "
           "stall=%llu hold=%llu lead=%.2f pkt=%llu/%llu drop=%llu ck_ok=%llu%s%s\n",
           r->name, m->np, m->ns, r->loss_pct, r->latency, r->jitter, r->dup_pct, (unsigned long long)m->pr[0].s->tick,
           (unsigned long long)rollbacks, (unsigned long long)resim, (unsigned long long)depth, (unsigned long long)stalls,
           (unsigned long long)holds, lead, (unsigned long long)m->ch->delivered, (unsigned long long)m->ch->sent,
           (unsigned long long)m->ch->dropped, (unsigned long long)m->pr[0].s->net.st_ck_ok,
           m->pr[0].s->net.desynced ? " DESYNC-LATCHED" : "", bad ? " BAD" : "");

    for (s32 i = 0; i < m->np; ++i) {
        session_destroy(m->pr[i].s);
        free(m->pr[i].sums);
    }
    free(m->ch);
    free(m);
    return bad;
}

// Collapsing acked_thru back to one number per peer leaves the couch mesh run passing (both
// streams are stamped in lockstep), so ack attribution needs its own test (slosh selftest).
static int test_ack_attribution(void) {
    int bad = 0;
    NetState *couch = (NetState *)calloc(1, sizeof(NetState));
    NetState *far = (NetState *)calloc(1, sizeof(NetState));
    net_init(couch, 3, 0, 2, 8);
    net_local_claim(couch, 2);
    net_init(far, 3, 1, 2, 8);
    for (int i = 0; i < 20; ++i) {
        PadFrame f = mock_script(1, (u64)i);
        net_local_input(far, 1, &f);
    }
    // far claims to hold couch's stream 0 through 9 and stream 2 through 5
    far->have_thru[0] = 9;
    far->have_thru[2] = 5;
    // an ack is only believed for frames the couch has actually stamped
    for (int i = 0; i < 12; ++i) { PadFrame z = {0}; net_local_input(couch, 0, &z); net_local_input(couch, 2, &z); }
    u8 buf[NET_MAX_PACKET];
    u32 len = net_make_packet(far, 1, 0, 30, buf, sizeof(buf));
    net_recv_packet(couch, buf, len);
    len = net_make_packet(far, 1, 2, 30, buf, sizeof(buf));
    net_recv_packet(couch, buf, len);
    if (couch->acked_thru[1][0] != 9 || couch->acked_thru[1][2] != 5) bad++;
    if (couch->st_bad_pkt) bad++;
    printf("ack attribution: stream0 acked %llu (want 9), stream2 acked %llu (want 5) %s\n",
           (unsigned long long)couch->acked_thru[1][0], (unsigned long long)couch->acked_thru[1][2], bad ? "BAD" : "ok");
    free(couch);
    free(far);
    return bad;
}

// Negative control for the whole harness: a driver that never rolls back must be caught. Built by
// running a latency channel with prediction but discarding every resim request.
static int test_no_rollback_driver_is_caught(void) {
    Chan *ch = (Chan *)calloc(1, sizeof(Chan));
    ch->rng = 0x6e6f7262ULL;
    ch->latency = 5;
    MockSim sim[2];
    Session *s[2];
    for (int i = 0; i < 2; ++i) {
        mock_init(&sim[i], i, 0x5eed1234u);
        SessionConfig c;
        session_config_defaults(&c);
        c.local_stream = i;
        s[i] = session_create(&c, &mock_iface, &sim[i], NULL);
    }
    u8 buf[CHAN_PKT];
    u32 len;
    for (u64 now = 1; now < 800; ++now) {
        for (int i = 0; i < 2; ++i) {
            while (chan_pull(ch, now, i, buf, &len)) session_recv(s[i], buf, len);
            s[i]->net.resim_from = SS_TICK_NONE; // the sabotage: forget every misprediction
            PadFrame local[NET_MAX_STREAMS] = {{0}};
            local[i] = mock_script(i, net_next_local_tick(&s[i]->net, i));
            session_frame(s[i], local, s[i]->tick < 600);
            for (int d = 0; d < 2; ++d) {
                if (d == i) continue;
                u32 l = net_make_packet(&s[i]->net, i, d, s[i]->tick, buf, sizeof(buf));
                chan_push(ch, now, d, buf, l);
            }
        }
    }
    int caught = s[0]->net.desynced && s[1]->net.desynced;
    printf("negative control: a driver that skips rollback %s (desync latched at tick %llu)\n",
           caught ? "is caught" : "WAS NOT CAUGHT", (unsigned long long)s[0]->net.desync_tick);
    for (int i = 0; i < 2; ++i) session_destroy(s[i]);
    free(ch);
    return caught ? 0 : 1;
}

int main(void) {
    int fails = 0;
    MeshOut rb;
    Run r;
#define RESET() memset(&r, 0, sizeof(r)); r.iters = 600; r.delay = 2; r.time_sync = true
    // input delay covering the latency: a rollback here would be the protocol inventing work
    RESET(); r.name = "tight"; r.latency = 1; r.seed = 0x6e657431ULL; r.expect_rollbacks = 0;
    fails += run_mesh(&r, &rb);
    // latency past the delay: prediction and rollback carry the game
    RESET(); r.name = "latency"; r.latency = 5; r.seed = 0x6e657432ULL; r.expect_rollbacks = 1;
    fails += run_mesh(&r, &rb);
    // M2's bar: 25% loss with jitter (reordering) and duplication
    RESET(); r.name = "nasty"; r.latency = 5; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x6e657433ULL; r.expect_rollbacks = 1;
    fails += run_mesh(&r, &rb);
    // worse still, at the thinnest input delay
    RESET(); r.name = "brutal"; r.latency = 6; r.jitter = 5; r.loss_pct = 40; r.dup_pct = 25; r.delay = 1; r.seed = 0x6e657434ULL; r.expect_rollbacks = 1;
    fails += run_mesh(&r, &rb);
    // a long session: 10 minutes of ticks at 60 Hz through the nasty channel
    RESET(); r.name = "nasty-10min"; r.iters = 36000; r.latency = 4; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x6c6f6e67ULL; r.expect_rollbacks = 1;
    fails += run_mesh(&r, &rb);
    // four and eight peers, full mesh
    RESET(); r.name = "4-peer-nasty"; r.machines = 4; r.latency = 5; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x34706565ULL; r.expect_rollbacks = 1;
    fails += run_mesh(&r, &rb);
    RESET(); r.name = "8-peer-nasty"; r.machines = 8; r.latency = 4; r.jitter = 3; r.loss_pct = 20; r.dup_pct = 5; r.seed = 0x38706565ULL; r.expect_rollbacks = 1;
    fails += run_mesh(&r, &rb);
    // the couch: two machines, three streams
    RESET(); r.name = "couch"; r.couch_slot = 2; r.latency = 5; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x636f7563ULL; r.expect_rollbacks = 1;
    fails += run_mesh(&r, &rb);
    // a stream admitted mid-session, three machines, the third silent until tick 220
    RESET(); r.name = "admit"; r.machines = 3; r.latency = 5; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x6e657437ULL;
    r.expect_rollbacks = 1; r.admit_slot = 2; r.admit_owner = 2; r.admit_when = 200; r.admit_at = 220;
    fails += run_mesh(&r, &rb);
    // the mutations: input corruption (slosh's desync insurance), a nondeterministic sim, and a
    // sim with state outside its snapshot
    RESET(); r.name = "mut-input"; r.latency = 5; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x6e657435ULL; r.mode = MOCK_CORRUPT_INPUT; r.corrupt_tick = 137; r.expect_rollbacks = -1;
    fails += run_mesh(&r, &rb);
    RESET(); r.name = "mut-nondet-sim"; r.latency = 5; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x6e6f6e64ULL; r.mode = MOCK_NONDET; r.corrupt_tick = 300; r.expect_rollbacks = -1;
    fails += run_mesh(&r, &rb);
    RESET(); r.name = "mut-leaky-sim"; r.latency = 5; r.jitter = 4; r.loss_pct = 25; r.dup_pct = 10; r.seed = 0x6c65616bULL; r.mode = MOCK_LEAKY; r.expect_rollbacks = -1;
    fails += run_mesh(&r, &rb);

    // Time sync (FRONTEND §3.3): machine 0's clock runs ~1.1% fast. Without sync it drifts ahead
    // until the prediction cap stops it and then stalls, so it carries every rollback; with sync
    // it holds a frame now and then and the lead stays near zero. Both runs must stay in lockstep;
    // the comparison is the claim.
    {
        RESET(); r.name = "skew-nosync"; r.iters = 3000; r.latency = 3; r.jitter = 2; r.loss_pct = 5; r.seed = 0x736b6577ULL; r.skew_every = 90; r.time_sync = false; r.expect_rollbacks = -1;
        fails += run_mesh(&r, &rb);
        MeshOut off = rb;
        RESET(); r.name = "skew-sync"; r.iters = 3000; r.latency = 3; r.jitter = 2; r.loss_pct = 5; r.seed = 0x736b6577ULL; r.skew_every = 90; r.time_sync = true; r.expect_rollbacks = -1;
        fails += run_mesh(&r, &rb);
        // With sync: the lead collapses, the fast peer stops hitting the prediction cap, the
        // rollbacks get shallower and the total resimulated work drops.
        int ok = rb.holds > 0 && rb.lead * 2.0 < off.lead && rb.stalls < off.stalls && rb.depth < off.depth &&
                 rb.resim < off.resim && off.holds == 0;
        printf("time sync: lead %.2f -> %.2f ticks, stalls %llu -> %llu, max depth %llu -> %llu, resim %llu -> %llu, "
               "holds %llu %s\n", off.lead, rb.lead, (unsigned long long)off.stalls, (unsigned long long)rb.stalls,
               (unsigned long long)off.depth, (unsigned long long)rb.depth, (unsigned long long)off.resim,
               (unsigned long long)rb.resim, (unsigned long long)rb.holds, ok ? "ok" : "BAD");
        fails += !ok;
    }

    fails += test_ack_attribution();
    fails += test_no_rollback_driver_is_caught();
    printf("%s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
