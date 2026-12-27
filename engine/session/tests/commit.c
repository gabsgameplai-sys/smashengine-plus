// commit.c — a commit (a lab-mode parameter edit) travelling beside its pad frame (net.h NetCommit, session_commit;
// research/ui/lab_commit_wire.md), over the in-memory lossy channel, two full peers:
//   1. both machines queue commits at different ticks; over latency, jitter, loss and duplication every confirmed checksum
//      is identical on both, the final states are byte-identical, and each sim holds the values committed;
//   2. a commit arriving for a tick the receiver already simulated is a misprediction: it rolls back (st_commit_miss),
//      and the same run's resim re-applies it (the values survive);
//   3. with no commit queued no packet carries the commit flag, and nothing is counted received;
//   4. negative control: a peer whose sim drops commits (no apply_commits) must desync, and the latch must fire;
//   5. a malformed commit section (a record outside the frames' window, an empty list, a cut-off list) is a bad packet.
//
//   build/session_commit
#include <stdio.h>
#include <stdlib.h>

#include "../session.h"
#include "lossy_chan.h"
#include "mock_sim.h"

typedef struct Peer {
    s32 me;
    Session *s;
    MockSim sim;
    SessionSimIface iface;
    u64 *sums;
    u64 flagged_pkts; // packets this machine sent that carried NET_FLAG_COMMIT
    u64 pkts;
} Peer;

typedef struct Duo {
    Chan *ch;
    Peer pr[2];
    u64 now;
} Duo;

static int s_fail;

static void check(const char *what, bool ok) {
    if (!ok) s_fail++;
    printf("  %s  %s\n", ok ? "PASS" : "FAIL", what);
}

static Duo *g_duo;

static void hook_send(void *user, s32 src, s32 dest, const u8 *buf, u32 len) {
    Peer *p = (Peer *)user;
    (void)src;
    p->pkts++;
    if (len > 8 && (buf[8] & NET_FLAG_COMMIT)) p->flagged_pkts++;
    if (dest >= 0) chan_push(g_duo->ch, g_duo->now, dest, buf, len);
}

static void hook_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes) {
    Peer *p = (Peer *)user;
    (void)in; (void)lanes;
    p->sums[tick] = sum;
}

typedef struct Plan {
    const char *name;
    s32 latency, jitter, loss_pct, dup_pct;
    u64 iters;
    bool commits;      // queue commits on the schedule below
    bool deaf1;        // peer 1's sim drops commits (the negative control)
} Plan;

// The schedule: machine 0 sets param[0] and param[1], machine 1 sets param[2]; some at a tick the other side will already
// have simulated on a guess.
static void maybe_commit(Duo *d, Peer *p, u64 tick) {
    if (p->me == 0 && tick == 40) session_commit(p->s, 0, 0xFFFFFFFFu, 3);
    if (p->me == 0 && tick == 90) session_commit(p->s, 1, 0, 5);
    if (p->me == 1 && tick == 65) session_commit(p->s, 2, 0, 7);
    if (p->me == 0 && tick == 140) session_commit(p->s, 0, 0, 0);   // back to zero
    (void)d;
}

static void deaf_apply(void *sim, const SessionCommit *c, s32 n) { (void)sim; (void)c; (void)n; }

static int run(const Plan *pl, Duo *d) {
    memset(d, 0, sizeof *d);
    g_duo = d;
    d->ch = (Chan *)calloc(1, sizeof(Chan));
    d->ch->rng = 0xC0FFEE;
    d->ch->latency = pl->latency, d->ch->jitter = pl->jitter, d->ch->loss_pct = pl->loss_pct, d->ch->dup_pct = pl->dup_pct;
    for (s32 i = 0; i < 2; ++i) {
        Peer *p = &d->pr[i];
        p->me = i;
        p->sums = (u64 *)calloc(pl->iters + 1, sizeof(u64));
        mock_init(&p->sim, i, 0x5eed1234u);
        p->iface = mock_iface;
        if (pl->deaf1 && i == 1) p->iface.apply_commits = deaf_apply;
        SessionConfig c;
        session_config_defaults(&c);
        c.lanes = 2, c.streams = 2, c.local_stream = i, c.delay = 2, c.max_predict = 8, c.time_sync = false;
        SessionHooks h = { .user = p, .send = hook_send, .confirmed = hook_confirmed };
        p->s = session_create(&c, &p->iface, &p->sim, &h);
    }
    u64 cap = pl->iters * 4 + 400;
    while (d->now < cap) {
        ++d->now;
        for (s32 i = 0; i < 2; ++i) {
            Peer *p = &d->pr[i];
            u8 buf[CHAN_PKT];
            u32 len;
            while (chan_pull(d->ch, d->now, i, buf, &len)) session_recv(p->s, buf, len);
            if (pl->commits) maybe_commit(d, p, p->s->tick);
            PadFrame local[NET_MAX_STREAMS];
            memset(local, 0, sizeof local);
            local[i] = mock_script(i, net_next_local_tick(&p->s->net, i));
            session_frame(p->s, local, p->s->tick < pl->iters);
        }
        if (d->pr[0].s->tick == pl->iters && d->pr[1].s->tick == pl->iters && d->pr[0].s->net.ck_noted_thru >= pl->iters &&
            d->pr[1].s->net.ck_noted_thru >= pl->iters)
            break;
    }
    return d->now < cap;
}

static bool sums_equal(const Duo *d, u64 iters) {
    for (u64 t = 1; t <= iters; ++t)
        if (d->pr[0].sums[t] != d->pr[1].sums[t]) return false;
    return true;
}

static void free_duo(Duo *d) {
    for (s32 i = 0; i < 2; ++i) session_destroy(d->pr[i].s), free(d->pr[i].sums);
    free(d->ch);
}

int main(void) {
    static Duo d;

    printf("commits over a lossy channel\n");
    Plan a = { "lossy", 3, 2, 5, 3, 400, true, false };
    check("converges", run(&a, &d));
    check("every confirmed checksum matches", sums_equal(&d, a.iters));
    check("no desync latch", !d.pr[0].s->net.desynced && !d.pr[1].s->net.desynced);
    check("no gap drops or bad packets", !d.pr[0].s->net.st_gap_drop && !d.pr[1].s->net.st_gap_drop && !d.pr[0].s->net.st_bad_pkt && !d.pr[1].s->net.st_bad_pkt);
    check("both sims hold param[1] = 5 (machine 0's commit)", d.pr[0].sim.st.param[1] == 5 && d.pr[1].sim.st.param[1] == 5);
    check("both sims hold param[2] = 7 (machine 1's commit)", d.pr[0].sim.st.param[2] == 7 && d.pr[1].sim.st.param[2] == 7);
    check("both sims hold param[0] = 0 (set to 3, then back)", d.pr[0].sim.st.param[0] == 0 && d.pr[1].sim.st.param[0] == 0);
    check("each machine received the other's commits", d.pr[0].s->net.st_commits_in > 0 && d.pr[1].s->net.st_commits_in > 0);
    check("a late commit was a misprediction on some peer", d.pr[0].s->net.st_commit_miss + d.pr[1].s->net.st_commit_miss > 0);
    check("...and it rolled back", d.pr[0].s->net.st_rollbacks + d.pr[1].s->net.st_rollbacks > 0);
    check("some packets carried the flag, not all", d.pr[0].flagged_pkts > 0 && d.pr[0].flagged_pkts < d.pr[0].pkts);
    MockState x, y;
    session_snapshot(d.pr[0].s, a.iters, &x);
    session_snapshot(d.pr[1].s, a.iters, &y);
    check("final states are byte-identical", memcmp(&x, &y, sizeof x) == 0);
    free_duo(&d);

    printf("a clean channel\n");
    Plan b = { "clean", 0, 0, 0, 0, 300, true, false };
    check("converges", run(&b, &d));
    check("checksums match", sums_equal(&d, b.iters) && !d.pr[0].s->net.desynced && !d.pr[1].s->net.desynced);
    check("with input delay covering the latency a commit is not a misprediction", d.pr[0].s->net.st_commit_miss + d.pr[1].s->net.st_commit_miss == 0);
    free_duo(&d);

    printf("no commits queued\n");
    Plan c = { "none", 3, 2, 5, 3, 300, false, false };
    check("converges", run(&c, &d));
    check("no packet carried the commit flag", d.pr[0].flagged_pkts == 0 && d.pr[1].flagged_pkts == 0);
    check("nothing counted received", d.pr[0].s->net.st_commits_in == 0 && d.pr[1].s->net.st_commits_in == 0);
    check("checksums match", sums_equal(&d, c.iters));
    free_duo(&d);

    printf("negative control: a sim that drops commits\n");
    Plan e = { "deaf", 3, 2, 0, 0, 300, true, true };
    run(&e, &d);
    check("the desync latch fires on both sides", d.pr[0].s->net.desynced && d.pr[1].s->net.desynced);
    check("the checksums diverge", !sums_equal(&d, e.iters));
    free_duo(&d);

    printf("malformed commit sections\n");
    {
        NetState n;
        net_init(&n, 2, 0, 2, 8);
        u8 pkt[128];
        memset(pkt, 0, sizeof pkt);
        // a packet from stream 1 to stream 0: one frame (tick 3), flag set, then a commit section
        ss_w32(pkt, NET_MAGIC);
        pkt[4] = NET_PROTO_VER, pkt[5] = 1, pkt[6] = 0, pkt[7] = 1, pkt[8] = NET_FLAG_COMMIT;
        ss_w64(pkt + 12, 3);   // latest
        u8 *sec = pkt + NET_HDR_SIZE + PAD_WIRE_SIZE;
        sec[0] = 1, sec[1] = 1;   // one record, back = 1: outside a one-frame window
        u64 bad0 = n.st_bad_pkt;
        net_recv_packet(&n, pkt, NET_HDR_SIZE + PAD_WIRE_SIZE + 1 + NET_COMMIT_WIRE);
        check("a record outside the frames' window is a bad packet", n.st_bad_pkt == bad0 + 1);
        sec[0] = 0;
        bad0 = n.st_bad_pkt;
        net_recv_packet(&n, pkt, NET_HDR_SIZE + PAD_WIRE_SIZE + 1);
        check("a flag with an empty list is a bad packet", n.st_bad_pkt == bad0 + 1);
        sec[0] = 1, sec[1] = 0;
        bad0 = n.st_bad_pkt;
        net_recv_packet(&n, pkt, NET_HDR_SIZE + PAD_WIRE_SIZE + 1 + NET_COMMIT_WIRE - 1);
        check("a cut-off record is a bad packet", n.st_bad_pkt == bad0 + 1);
        sec[0] = 1, sec[1] = 0;
        ss_w32(sec + 2, 0x1234), ss_w32(sec + 6, 9), ss_w32(sec + 10, 0xABCD);
        bad0 = n.st_bad_pkt;
        net_recv_packet(&n, pkt, NET_HDR_SIZE + PAD_WIRE_SIZE + 1 + NET_COMMIT_WIRE);
        check("a well-formed one is accepted and stored on its tick", n.st_bad_pkt == bad0 && n.cring[1][3 % NET_RING].valid &&
                                                                       n.cring[1][3 % NET_RING].key == 0x1234 && n.cring[1][3 % NET_RING].value == 0xABCD);
    }

    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail ? 1 : 0;
}
