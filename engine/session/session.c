// session.c — the rollback session. See session.h for the contract and the frame order.
#include "session.h"

#include <stdlib.h>

void session_config_defaults(SessionConfig *c) {
    memset(c, 0, sizeof(*c));
    c->lanes = 2;
    c->streams = 2;
    c->local_stream = 0;
    c->delay = NET_DEFAULT_DELAY;
    c->max_predict = NET_DEFAULT_MAX_PREDICT;
    c->ring_slots = SNAP_DEFAULT_SLOTS;
    c->time_sync = true;
    c->sync_threshold_q = 16;
    c->sync_interval = 60;
}

u64 session_sim_checksum(const SessionSimIface *sim_if, void *sim, void *scratch) {
    if (sim_if->checksum) return sim_if->checksum(sim);
    sim_if->save(sim, scratch);
    return ss_fnv1a(SS_FNV_BASIS, scratch, sim_if->state_size);
}

// Save the live sim into the ring slot for `tick`, with its checksum.
static void save_tick(Session *s, u64 tick) {
    u8 *slot = snap_slot(&s->ring, tick);
    s->sim_if->save(s->sim, slot);
    if (s->sim_if->checksum_state) { // hashed when first asked for (snap_sum): once a tick, however often it is resimulated
        snap_commit_lazy(&s->ring, tick);
        return;
    }
    u64 sum = s->sim_if->checksum ? s->sim_if->checksum(s->sim) : ss_fnv1a(SS_FNV_BASIS, slot, s->ring.size);
    snap_commit(&s->ring, tick, sum);
}

Session *session_create(const SessionConfig *cfg, const SessionSimIface *sim_if, void *sim, const SessionHooks *hooks) {
    if (cfg->lanes < 1 || cfg->lanes > NET_MAX_STREAMS) return NULL;
    if (cfg->ring_slots < (u32)cfg->max_predict + 2) return NULL;
    Session *s = (Session *)calloc(1, sizeof(Session));
    if (!s) return NULL;
    s->cfg = *cfg;
    s->sim_if = sim_if;
    s->sim = sim;
    if (hooks) s->hooks = *hooks;
    s->scratch = (u8 *)malloc(NET_MAX_PACKET);
    if (!s->scratch || !snap_init(&s->ring, cfg->ring_slots, sim_if->state_size)) {
        session_destroy(s);
        return NULL;
    }
    s->ring.hash = sim_if->checksum_state;
    s->ring.hash_user = sim;
    if (cfg->local_stream < 0) {
        net_init_listener(&s->net, cfg->listener_mask, cfg->listener_tick, cfg->delay, cfg->max_predict);
        s->tick = cfg->listener_tick;
    } else {
        net_init(&s->net, cfg->streams, cfg->local_stream, cfg->delay, cfg->max_predict);
    }
    save_tick(s, s->tick); // the first rollback needs somewhere to land
    snap_sum(&s->ring, s->tick, &s->tick0_sum);
    // A listener starts with its first tick already confirmed (net_init_listener): its checksum is what
    // the desync exchange claims until the next tick is noted, so it must be in the ring, not a zero.
    if (cfg->local_stream < 0) {
        s->net.ck_tick[s->tick % NET_CK_RING] = s->tick;
        s->net.ck_sum[s->tick % NET_CK_RING] = s->tick0_sum;
    }
    return s;
}

void session_destroy(Session *s) {
    if (!s) return;
    snap_free(&s->ring);
    free(s->scratch);
    free(s);
}

void session_recv(Session *s, const u8 *buf, u32 len) { net_recv_packet(&s->net, buf, len); }

bool session_admit(Session *s, s32 stream, u64 at_tick, bool mine) { return net_admit(&s->net, stream, at_tick, mine); }

bool session_snapshot(const Session *s, u64 tick, void *out) {
    const u8 *p = snap_get(&s->ring, tick);
    if (!p) return false;
    memcpy(out, p, s->ring.size);
    return true;
}

static void simulate(Session *s, u64 tick) {
    PadFrame in[NET_MAX_STREAMS];
    SessionCommit cm[NET_MAX_STREAMS];
    s32 nc = 0;
    for (s32 l = 0; l < s->cfg.lanes; ++l) {
        NetCommit c;
        net_input_commit_for(&s->net, l, tick, &in[l], &c);
        if (c.valid) cm[nc++] = (SessionCommit){ l, c.key, c.owner, c.value };
    }
    if (nc && s->sim_if->apply_commits) s->sim_if->apply_commits(s->sim, cm, nc);
    s->sim_if->step(s->sim, in, s->cfg.lanes);
    save_tick(s, tick);
}

bool session_commit(Session *s, u32 key, u32 owner, u32 value) {
    if (s->pending.valid || s->net.local_primary < 0) return false;
    s->pending = (NetCommit){ 1, key, owner, value };
    return true;
}

// Restore rb-1 and resimulate forward to the current tick.
static void rollback(Session *s, u64 rb) {
    u64 target = s->tick;
    const u8 *base = snap_get(&s->ring, rb - 1);
    if (!base) { // max_predict < ring_slots should make this impossible
        s->st_restore_fail++;
        return;
    }
    s->sim_if->load(s->sim, base);
    for (u64 t = rb; t <= target; ++t) {
        simulate(s, t);
        s->st_resim_ticks++;
    }
    u64 depth = target - rb + 1;
    if (depth > s->st_max_depth) s->st_max_depth = depth;
}

static void send_all(Session *s) {
    NetState *n = &s->net;
    if (!s->hooks.send) return;
    for (s32 src = 0; src < NET_MAX_STREAMS; ++src) {
        if (!n->local[src] || !n->occupied[src]) continue;
        for (s32 d = 0; d < NET_MAX_STREAMS; ++d) {
            if (n->local[d] || !n->occupied[d] || n->gone_from[d]) continue;
            u32 len = net_make_packet(n, src, d, s->tick, s->scratch, NET_MAX_PACKET);
            if (len) s->hooks.send(s->hooks.user, src, d, s->scratch, len);
        }
        if (s->cfg.listener_every > 0 && n->have_thru[src] >= s->log_thru[src] + (u64)s->cfg.listener_every) {
            u32 len = net_make_packet(n, src, -1, s->tick, s->scratch, NET_MAX_PACKET);
            if (len) s->hooks.send(s->hooks.user, src, -1, s->scratch, len);
            s->log_thru[src] = n->have_thru[src];
        }
    }
}

// Note every newly confirmed, simulated tick: the desync exchange and the recorder.
static void confirm_walk(Session *s) {
    NetState *n = &s->net;
    u64 lim = net_confirmed(n);
    if (lim > s->tick) lim = s->tick;
    while (net_ck_next(n) <= lim) {
        u64 t = net_ck_next(n);
        u64 sum;
        if (!snap_sum(&s->ring, t, &sum)) { // aged out: max_predict should forbid it
            s->st_note_stuck++;
            break;
        }
        PadFrame in[NET_MAX_STREAMS];
        for (s32 l = 0; l < s->cfg.lanes; ++l) {
            in[l] = n->used[l][t % NET_RING];
            // rec.c's licence: at confirmation, what the sim consumed IS the authoritative input.
            if (n->occupied[l] && !net_retired(n, l, t) && !pad_eq(&in[l], &n->ring[l][t % NET_RING])) s->st_used_stale++;
        }
        SessionCommit cm[NET_MAX_STREAMS];
        s32 nc = 0;
        for (s32 l = 0; l < s->cfg.lanes; ++l) {
            const NetCommit *used = &n->cused[l][t % NET_RING];
            if (n->occupied[l] && !net_retired(n, l, t) && !commit_eq(used, &n->cring[l][t % NET_RING])) s->st_used_stale++;
            if (used->valid) cm[nc++] = (SessionCommit){ l, used->key, used->owner, used->value };
        }
        net_note_checksum(n, t, sum);
        if (nc && s->hooks.confirmed_commits) s->hooks.confirmed_commits(s->hooks.user, t, cm, nc);
        if (s->hooks.confirmed) s->hooks.confirmed(s->hooks.user, t, sum, in, s->cfg.lanes);
    }
}

SessionStep session_frame(Session *s, const PadFrame local[NET_MAX_STREAMS], bool want_advance) {
    NetState *n = &s->net;
    s->st_frames++;

    // 2. rollback + resim if a prediction was contradicted
    u64 rb = net_take_resim(n);
    if (rb != SS_TICK_NONE && rb <= s->tick) rollback(s, rb);

    // 3. decide, and stamp local input for tick+delay once per local stream
    SessionStep res = SESSION_IDLE;
    bool adv = false;
    if (want_advance) {
        if (!net_can_advance(n, s->tick)) {
            res = SESSION_STALLED;
            s->st_stalls++;
        } else if (s->cfg.time_sync && net_sync_ahead_q(n) > s->cfg.sync_threshold_q &&
                   s->tick >= s->last_hold_tick + (u64)s->cfg.sync_interval) {
            res = SESSION_HELD;
            s->st_holds++;
            s->last_hold_tick = s->tick;
        } else {
            adv = true;
            // A stream admitted at a later tick (a seat, FRONTEND §3.11) starts stamping once it is
            // due: the frame stamped while simulating tick T is for T + 1 + delay, never later, so an
            // admission never adds to its input delay. From net_init on, every stream is due each tick.
            for (s32 st = 0; st < NET_MAX_STREAMS; ++st)
                if (n->local[st] && n->occupied[st] && net_next_local_tick(n, st) <= s->tick + 1 + (u64)n->delay) {
                    bool take = st == n->local_primary && s->pending.valid;   // the queued commit goes on the primary stream
                    net_local_input_commit(n, st, &local[st], take ? &s->pending : NULL);
                    if (take) memset(&s->pending, 0, sizeof s->pending);
                }
        }
    }

    // 4. send, always
    send_all(s);

    // 5. advance
    if (adv) {
        s->tick++;
        simulate(s, s->tick);
        s->st_advanced++;
        res = SESSION_ADVANCED;
    }

    // 6. confirmed walk; then time sync samples where we now stand
    confirm_walk(s);
    net_sync_sample(n, s->tick);
    return res;
}
