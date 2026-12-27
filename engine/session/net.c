// net.c — the rollback protocol. See net.h for the design; slosh src/net.c for the history of
// every rule kept here.
#include "net.h"

void net_init(NetState *n, s32 occupied_count, s32 local_stream, s32 delay, s32 max_predict) {
    memset(n, 0, sizeof(*n));
    if (occupied_count < 1) occupied_count = 1;
    if (occupied_count > NET_MAX_STREAMS) occupied_count = NET_MAX_STREAMS;
    n->delay = delay;
    n->max_predict = max_predict;
    n->resim_from = SS_TICK_NONE;
    n->desync_stream = -1;
    for (s32 s = 0; s < occupied_count; ++s) n->occupied[s] = true;
    n->local[local_stream] = true;
    n->local_primary = local_stream;
    // Ticks 1..delay are neutral on every peer (the rings are zeroed and a zero PadFrame IS
    // neutral), so every stream starts known through `delay` and nothing before delay+1 is sent.
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
        n->have_thru[p] = (u64)delay;
        for (s32 q = 0; q < NET_MAX_STREAMS; ++q) n->acked_thru[p][q] = (u64)delay;
    }
}

void net_init_listener(NetState *n, u8 occupied_mask, u64 at_tick, s32 delay, s32 max_predict) {
    memset(n, 0, sizeof(*n));
    n->delay = delay;
    n->max_predict = max_predict;
    n->resim_from = SS_TICK_NONE;
    n->desync_stream = -1;
    n->local_primary = -1; // the empty set
    // The joiner starts simulating at the boundary, so every frontier starts there too; leaving it
    // at `delay` strands the joiner behind a gap forever (slosh net.c listener note).
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
        n->occupied[p] = (occupied_mask & (1u << p)) != 0;
        n->have_thru[p] = at_tick;
        for (s32 q = 0; q < NET_MAX_STREAMS; ++q) n->acked_thru[p][q] = at_tick;
    }
    n->ck_noted_thru = at_tick;
}

void net_local_claim(NetState *n, s32 stream) {
    if (stream < 0 || stream >= NET_MAX_STREAMS || !n->occupied[stream]) return;
    n->local[stream] = true;
    if (n->local_primary < 0 || stream < n->local_primary) n->local_primary = stream;
}

u64 net_next_local_tick(const NetState *n, s32 stream) { return n->have_thru[stream] + 1; }

// Highest tick with authoritative input from every occupied stream. No stream at all is a closed
// gate: a wrong "yes" is a desync, a wrong "no" is a stall.
u64 net_confirmed(const NetState *n) {
    u64 c = 0;
    bool any = false;
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
        if (!n->occupied[p]) continue;
        // a retired stream is known forever once its frames below the retirement are
        if (n->gone_from[p] && n->have_thru[p] + 1 >= n->gone_from[p]) continue;
        if (!any || n->have_thru[p] < c) c = n->have_thru[p];
        any = true;
    }
    return any ? c : 0;
}

// Refuse to predict deeper than max_predict (the snapshot ring must keep the rollback target), and
// refuse to stamp a frame that would fall outside a peer's redundant send window.
bool net_can_advance(const NetState *n, u64 sim_tick) {
    if (sim_tick + 1 > net_confirmed(n) + (u64)n->max_predict) return false;
    for (s32 s = 0; s < NET_MAX_STREAMS; ++s) {
        if (!n->local[s] || !n->occupied[s]) continue;
        for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
            if (n->local[p] || !n->occupied[p] || n->gone_from[p]) continue;   // a retired peer acks nothing
            if (net_next_local_tick(n, s) > n->acked_thru[p][s] + NET_SEND_WINDOW) return false;
        }
    }
    return true;
}

u64 net_local_input_commit(NetState *n, s32 stream, const PadFrame *in, const NetCommit *commit) {
    u64 t = net_next_local_tick(n, stream);
    n->ring[stream][t % NET_RING] = *in;
    NetCommit *c = &n->cring[stream][t % NET_RING];
    memset(c, 0, sizeof *c); // always rewritten: the slot held the tick NET_RING ago
    if (commit && commit->valid) *c = *commit, c->valid = 1;
    n->have_thru[stream] = t;
    return t;
}

u64 net_local_input(NetState *n, s32 stream, const PadFrame *in) { return net_local_input_commit(n, stream, in, NULL); }

bool net_input_commit_for(NetState *n, s32 stream, u64 tick, PadFrame *out, NetCommit *commit) {
    NetCommit *used = &n->cused[stream][tick % NET_RING];
    memset(commit, 0, sizeof *commit);
    // An unoccupied stream contributes neutral, authoritatively.
    if (!n->occupied[stream]) {
        memset(out, 0, sizeof(*out));
        n->used[stream][tick % NET_RING] = *out;
        *used = *commit;
        if (tick > n->used_thru[stream]) n->used_thru[stream] = tick;
        return true;
    }
    if (net_retired(n, stream, tick)) {
        *out = n->gone_frame[stream];
        n->used[stream][tick % NET_RING] = *out;
        *used = *commit;
        if (tick > n->used_thru[stream]) n->used_thru[stream] = tick;
        return true;
    }
    bool auth = tick <= n->have_thru[stream];
    if (auth) *out = n->ring[stream][tick % NET_RING], *commit = n->cring[stream][tick % NET_RING];
    else *out = n->ring[stream][n->have_thru[stream] % NET_RING]; // plain repeat of the pad; no commit is predicted
    n->used[stream][tick % NET_RING] = *out;
    *used = *commit;
    if (tick > n->used_thru[stream]) n->used_thru[stream] = tick;
    return auth;
}

// Exactly net_init's trick at a later tick. T must be in the future for this peer; a tick already
// simulated is refused rather than fudged, and the caller re-requests (slosh RELAY §6.3).
bool net_admit(NetState *n, s32 stream, u64 at_tick, bool mine) {
    if (stream < 0 || stream >= NET_MAX_STREAMS || n->occupied[stream]) return false;
    if (n->used_thru[stream] > at_tick) {
        n->st_admit_late++;
        return false;
    }
    n->occupied[stream] = true;
    n->have_thru[stream] = at_tick;
    if (mine) {
        n->local[stream] = true;
        if (n->local_primary < 0 || stream < n->local_primary) n->local_primary = stream;
        for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
            n->acked_thru[p][stream] = at_tick;
            n->ack_assumed[p][stream] = false;
        }
    } else {
        // We have no word from them about our streams yet: a placeholder their first real ack
        // replaces outright.
        for (s32 s = 0; s < NET_MAX_STREAMS; ++s) {
            n->acked_thru[stream][s] = at_tick;
            n->ack_assumed[stream][s] = true;
        }
    }
    n->st_admits++;
    return true;
}

// One frame of a remote stream in order (packets and injection share it): the next contiguous tick
// only; a tick already simulated on a guess that differs schedules a resim.
static void take_frame(NetState *n, s32 src, u64 t, const PadFrame *f, const NetCommit *c) {
    if (t <= n->have_thru[src]) {
        n->st_frames_dup++;
        return;
    }
    if (t != n->have_thru[src] + 1) {
        n->st_gap_drop++;
        return;
    }
    n->ring[src][t % NET_RING] = *f;
    NetCommit *slot = &n->cring[src][t % NET_RING];
    memset(slot, 0, sizeof *slot); // always rewritten: the slot held the tick NET_RING ago
    if (c && c->valid) *slot = *c, slot->valid = 1, n->st_commits_in++;
    n->have_thru[src] = t;
    n->st_frames_in++;
    // the moment of truth: was this tick already simulated on a guess? (the pad, and the commit: a guess has none)
    if (t <= n->used_thru[src]) {
        bool commit_miss = !commit_eq(&n->cused[src][t % NET_RING], slot);
        if (commit_miss) n->st_commit_miss++;
        if (commit_miss || !pad_eq(&n->used[src][t % NET_RING], f)) {
            n->st_pred_miss++;
            if (n->resim_from == SS_TICK_NONE || t < n->resim_from) n->resim_from = t;
        } else {
            n->st_pred_ok++;
        }
    }
}

void net_inject(NetState *n, s32 stream, u64 first, const PadFrame *frames, u32 count) {
    if (stream < 0 || stream >= NET_MAX_STREAMS || !n->occupied[stream] || n->local[stream] || n->gone_from[stream]) return;
    for (u32 i = 0; i < count; ++i) take_frame(n, stream, first + i, &frames[i], NULL);   // (a leave report carries no commits)
}

void net_inject_commit(NetState *n, s32 stream, u64 tick, const PadFrame *frame, const NetCommit *commit) {
    if (stream < 0 || stream >= NET_MAX_STREAMS || !n->occupied[stream] || n->local[stream] || n->gone_from[stream]) return;
    take_frame(n, stream, tick, frame, commit);
}

bool net_retire(NetState *n, s32 stream, u64 from_tick, const PadFrame *fill) {
    if (stream < 0 || stream >= NET_MAX_STREAMS || !n->occupied[stream] || n->local[stream] || n->gone_from[stream]) return false;
    if (from_tick == 0 || n->have_thru[stream] + 1 < from_tick || from_tick <= n->ck_noted_thru) return false;
    // The frames it sent for from_tick and later are superseded: whatever the sim consumed for those
    // ticks (a prediction, or the frame itself) is checked against the fill.
    for (u64 t = from_tick; t <= n->used_thru[stream]; ++t)
        if (!pad_eq(&n->used[stream][t % NET_RING], fill) || n->cused[stream][t % NET_RING].valid) {   // (the fill has no commit)
            if (n->resim_from == SS_TICK_NONE || t < n->resim_from) n->resim_from = t;
            break;
        }
    n->gone_from[stream] = from_tick;
    n->gone_frame[stream] = *fill;
    n->peer_tick_known[stream] = false;   // out of time sync
    n->peer_ck_tick[stream] = 0;
    return true;
}

u64 net_take_resim(NetState *n) {
    u64 r = n->resim_from;
    n->resim_from = SS_TICK_NONE;
    if (r != SS_TICK_NONE) n->st_rollbacks++;
    return r;
}

// ---- desync exchange ----

static void ck_compare(NetState *n, s32 p, u64 tick, u64 local, u64 remote) {
    if (local == remote) {
        n->st_ck_ok++;
        return;
    }
    if (!n->desynced) { // latch the FIRST mismatch; later ones are echoes
        n->desynced = true;
        n->desync_tick = tick;
        n->desync_local = local;
        n->desync_remote = remote;
        n->desync_stream = p;
    }
}

// `<=` and not `==`: noting catches up in batches and can jump past a parked tick.
static void ck_resolve(NetState *n, s32 p) {
    u64 t = n->peer_ck_tick[p];
    if (t == 0 || t > n->ck_noted_thru) return;
    if (n->ck_tick[t % NET_CK_RING] == t) ck_compare(n, p, t, n->ck_sum[t % NET_CK_RING], n->peer_ck_sum[p]);
    n->peer_ck_tick[p] = 0;
}

void net_note_checksum(NetState *n, u64 tick, u64 sum) {
    if (tick != n->ck_noted_thru + 1) return; // in order, no gaps
    n->ck_tick[tick % NET_CK_RING] = tick;
    n->ck_sum[tick % NET_CK_RING] = sum;
    n->ck_noted_thru = tick;
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p) ck_resolve(n, p);
}

// ---- time sync ----

void net_sync_sample(NetState *n, u64 sim_tick) {
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
        if (n->local[p] || !n->occupied[p] || !n->peer_tick_known[p] || n->gone_from[p]) continue;
        s64 d = (s64)sim_tick - (s64)n->peer_tick[p];
        if (d > 1000) d = 1000;
        if (d < -1000) d = -1000;
        // EMA with alpha 1/8 in 1/16 tick units. Local scheduling only, never enters the sim.
        n->adv_local[p] += ((s32)d * 16 - n->adv_local[p]) / 8;
    }
}

s32 net_sync_ahead_q(const NetState *n) {
    s32 worst = 0;
    bool any = false;
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
        if (n->local[p] || !n->occupied[p] || !n->peer_tick_known[p] || n->gone_from[p]) continue;
        s32 a = (n->adv_local[p] - n->adv_remote[p]) / 2;
        if (!any || a > worst) worst = a;
        any = true;
    }
    return any ? worst : 0;
}

// ---- wire ----

u32 net_make_packet(NetState *n, s32 src, s32 dest, u64 sim_tick, u8 *buf, u32 cap) {
    bool listener = dest < 0;
    u64 hi = n->have_thru[src];
    u64 lo = listener ? (u64)n->delay + 1 : n->acked_thru[dest][src] + 1;
    if (lo + NET_SEND_WINDOW <= hi + 1) lo = hi + 1 - NET_SEND_WINDOW;
    u32 nframes = lo <= hi ? (u32)(hi - lo + 1) : 0;
    bool ck = n->ck_noted_thru > 0;
    u32 ncommits = 0;
    for (u64 t = lo; t <= hi && nframes; ++t)
        if (n->cring[src][t % NET_RING].valid) ncommits++;
    u32 need = NET_HDR_SIZE + nframes * PAD_WIRE_SIZE + (ck ? NET_CK_SIZE : 0) + (ncommits ? 1 + ncommits * NET_COMMIT_WIRE : 0);
    if (cap < need) return 0;

    s32 adv = listener ? 0 : n->adv_local[dest];
    if (adv > 32767) adv = 32767;
    if (adv < -32768) adv = -32768;

    u8 *p = buf;
    ss_w32(p, NET_MAGIC);
    p[4] = NET_PROTO_VER;
    p[5] = (u8)src;
    p[6] = listener ? (u8)NET_DEST_LISTENER : (u8)dest;
    p[7] = (u8)nframes;
    p[8] = (u8)((ck ? NET_FLAG_CK : 0) | (ncommits ? NET_FLAG_COMMIT : 0));
    p[9] = 0;
    ss_w16(p + 10, (u16)(s16)adv);
    ss_w64(p + 12, hi);
    ss_w64(p + 20, listener ? 0 : n->have_thru[dest]);
    ss_w64(p + 28, sim_tick);
    p += NET_HDR_SIZE;
    for (u64 t = lo; t <= hi && nframes; ++t) {
        pad_write(p, &n->ring[src][t % NET_RING]);
        p += PAD_WIRE_SIZE;
    }
    if (ck) {
        u64 t = n->ck_noted_thru;
        ss_w64(p, t);
        ss_w64(p + 8, n->ck_sum[t % NET_CK_RING]);
        p += NET_CK_SIZE;
    }
    if (ncommits) {
        *p++ = (u8)ncommits;
        for (u64 t = lo; t <= hi; ++t) {
            const NetCommit *c = &n->cring[src][t % NET_RING];
            if (!c->valid) continue;
            *p++ = (u8)(hi - t);
            ss_w32(p, c->key);
            ss_w32(p + 4, c->owner);
            ss_w32(p + 8, c->value);
            p += 12;
        }
    }
    n->st_pkt_out++;
    return (u32)(p - buf);
}

void net_recv_packet(NetState *n, const u8 *buf, u32 len) {
    if (len < NET_HDR_SIZE || ss_r32(buf) != NET_MAGIC || buf[4] != NET_PROTO_VER || buf[9] != 0) {
        n->st_bad_pkt++;
        return;
    }
    s32 src = buf[5];
    s32 dest = buf[6];
    u32 nframes = buf[7];
    u32 flags = buf[8];
    s32 adv = (s16)ss_r16(buf + 10);
    u64 latest = ss_r64(buf + 12);
    u64 ack = ss_r64(buf + 20);
    u64 sim_tick = ss_r64(buf + 28);
    u32 need = NET_HDR_SIZE + nframes * PAD_WIRE_SIZE + ((flags & NET_FLAG_CK) ? NET_CK_SIZE : 0);
    // the commit section: a count, then that many records (its size is known only once the count is read)
    u32 ncommits = 0;
    if ((flags & NET_FLAG_COMMIT) && len > need) ncommits = buf[need];
    if (flags & NET_FLAG_COMMIT) need += 1 + ncommits * NET_COMMIT_WIRE;
    bool to_listener = (u32)dest == NET_DEST_LISTENER;
    // `dest` must be one of ours (or the listener marker), and `src` an occupied stream that isn't.
    if (len < need || src >= NET_MAX_STREAMS || (flags & ~(NET_FLAG_CK | NET_FLAG_COMMIT)) != 0 || ((flags & NET_FLAG_COMMIT) && (ncommits == 0 || ncommits > nframes)) ||
        (!to_listener && (dest >= NET_MAX_STREAMS || !n->local[dest])) || !n->occupied[src] || n->local[src] ||
        latest < (u64)nframes) {
        n->st_bad_pkt++;
        return;
    }
    if (n->gone_from[src]) return;   // retired: its frames past the agreed tick are not the room's
    n->st_pkt_in++;

    if (!to_listener && ack <= n->have_thru[dest]) {
        if (n->ack_assumed[src][dest]) {
            n->acked_thru[src][dest] = ack;
            n->ack_assumed[src][dest] = false;
        } else if (ack > n->acked_thru[src][dest]) {
            n->acked_thru[src][dest] = ack;
        }
    }

    // time sync: newest tick wins (reordering must not drag it back); the advantage they report is
    // the latest one we hear, which is noise the EMA on their side already smoothed.
    if (!n->peer_tick_known[src] || sim_tick > n->peer_tick[src]) {
        n->peer_tick[src] = sim_tick;
        n->peer_tick_known[src] = true;
        if (!to_listener) n->adv_remote[src] = adv;
    }

    // The commit records, by the tick each names (a record whose `back` is outside the frames' window is a bad packet).
    const u8 *cp = buf + NET_HDR_SIZE + nframes * PAD_WIRE_SIZE + ((flags & NET_FLAG_CK) ? NET_CK_SIZE : 0);
    if (ncommits) {
        cp++;
        for (u32 i = 0; i < ncommits; ++i)
            if (cp[i * NET_COMMIT_WIRE] >= nframes) {
                n->st_bad_pkt++;
                return;
            }
    }
    const u8 *p = buf + NET_HDR_SIZE;
    for (u64 t = latest - nframes + 1; nframes && t <= latest; ++t, p += PAD_WIRE_SIZE) {
        PadFrame f;
        pad_read(p, &f);
        NetCommit c;
        memset(&c, 0, sizeof c);
        for (u32 i = 0; i < ncommits; ++i) {
            const u8 *r = cp + i * NET_COMMIT_WIRE;
            if ((u64)r[0] != latest - t) continue;
            c.valid = 1, c.key = ss_r32(r + 1), c.owner = ss_r32(r + 5), c.value = ss_r32(r + 9);
            break;
        }
        take_frame(n, src, t, &f, &c);
    }
    p = buf + NET_HDR_SIZE + nframes * PAD_WIRE_SIZE;

    if (flags & NET_FLAG_CK) {
        u64 ck_tick = ss_r64(p);
        u64 ck_sum = ss_r64(p + 8);
        if (ck_tick > 0) {
            n->peer_ck_tick[src] = ck_tick; // newest claim wins
            n->peer_ck_sum[src] = ck_sum;
            ck_resolve(n, src);
        }
    }
}
