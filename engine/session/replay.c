// replay.c — recording and headless replay. See replay.h.
#include "replay.h"

#include <stdlib.h>

#define TICKS_OFFSET 56

static void w_bytes(ReplayWriter *w, const void *p, size_t n) {
    if (w->failed) return;
    if (w->len + n > w->cap) {
        size_t cap = w->cap ? w->cap : 4096;
        while (cap < w->len + n) cap *= 2;
        u8 *d = (u8 *)realloc(w->data, cap);
        if (!d) { w->failed = true; return; }
        w->data = d;
        w->cap = cap;
    }
    memcpy(w->data + w->len, p, n);
    w->len += n;
    if (w->file && fwrite(p, 1, n, w->file) != n) w->failed = true;
}

bool replay_begin(ReplayWriter *w, const ReplayHeader *h, FILE *file) {
    memset(w, 0, sizeof(*w));
    w->file = file;
    w->lanes = h->lanes;
    w->next_tick = h->start_tick + 1;
    if (h->lanes < 1 || h->lanes > NET_MAX_STREAMS || h->desc_len > REPLAY_MAX_DESC) {
        w->failed = true;
        return false;
    }
    u8 b[REPLAY_FIXED_HEADER];
    memcpy(b, "SMREPLAY", 8);
    ss_w32(b + 8, REPLAY_VERSION);
    ss_w32(b + 12, h->lanes);
    ss_w64(b + 16, h->seed);
    ss_w64(b + 24, h->build_id);
    ss_w64(b + 32, h->assets_hash);
    ss_w64(b + 40, h->tick0_checksum);
    ss_w64(b + 48, h->start_tick);
    ss_w64(b + TICKS_OFFSET, 0); // patched in replay_end
    ss_w32(b + 64, h->desc_len);
    w_bytes(w, b, sizeof(b));
    if (h->desc_len) w_bytes(w, h->desc, h->desc_len);
    return !w->failed;
}

void replay_commits(ReplayWriter *w, u64 tick, const SessionCommit *c, s32 n) {
    if (n > NET_MAX_STREAMS) n = NET_MAX_STREAMS;
    w->pend_tick = tick;
    w->npend = n > 0 ? n : 0;
    for (s32 i = 0; i < w->npend; ++i) w->pend[i] = c[i];
}

void replay_tick(ReplayWriter *w, u64 tick, u64 checksum, const PadFrame *in, s32 lanes) {
    if (w->failed) return;
    if (tick != w->next_tick || (u32)lanes != w->lanes) { // a gap means a caller is wrong: stop, loudly
        w->failed = true;
        return;
    }
    u8 rec[10 + 8 * NET_MAX_STREAMS + 12 * NET_MAX_STREAMS];
    u8 mask = 0, cmask = 0;
    size_t n = 10;
    for (s32 l = 0; l < lanes; ++l) {
        if (pad_eq(&w->prev[l], &in[l])) continue;
        mask |= (u8)(1u << l);
        pad_write(rec + n, &in[l]);
        n += 8;
        w->prev[l] = in[l];
    }
    if (w->npend && w->pend_tick == tick)
        for (s32 i = 0; i < w->npend; ++i) {   // lane order, as the session hands them over
            const SessionCommit *c = &w->pend[i];
            if (c->lane < 0 || c->lane >= lanes || (cmask & (1u << c->lane))) continue;
            cmask |= (u8)(1u << c->lane);
            ss_w32(rec + n, c->key);
            ss_w32(rec + n + 4, c->owner);
            ss_w32(rec + n + 8, c->value);
            n += 12;
        }
    w->npend = 0;
    ss_w64(rec, checksum);
    rec[8] = mask;
    rec[9] = cmask;
    w_bytes(w, rec, n);
    w->next_tick = tick + 1;
    w->ticks++;
    if (w->file && w->ticks % 60 == 0) fflush(w->file); // durability can't wait for a tidy close
}

void replay_end(ReplayWriter *w) {
    if (w->failed || !w->data) return;
    ss_w64(w->data + TICKS_OFFSET, w->ticks);
    if (w->file) {
        u8 b[8];
        ss_w64(b, w->ticks);
        long end = ftell(w->file);
        if (end >= 0 && fseek(w->file, TICKS_OFFSET, SEEK_SET) == 0) {
            fwrite(b, 1, 8, w->file);
            fseek(w->file, end, SEEK_SET);
        }
        fflush(w->file);
    }
}

void replay_free(ReplayWriter *w) {
    free(w->data);
    memset(w, 0, sizeof(*w));
}

bool replay_parse_header(const u8 *data, size_t n, ReplayHeader *h, size_t *body_off) {
    memset(h, 0, sizeof(*h));
    if (n < REPLAY_FIXED_HEADER || memcmp(data, "SMREPLAY", 8) != 0) return false;
    h->version = ss_r32(data + 8);
    h->lanes = ss_r32(data + 12);
    h->seed = ss_r64(data + 16);
    h->build_id = ss_r64(data + 24);
    h->assets_hash = ss_r64(data + 32);
    h->tick0_checksum = ss_r64(data + 40);
    h->start_tick = ss_r64(data + 48);
    h->ticks = ss_r64(data + TICKS_OFFSET);
    h->desc_len = ss_r32(data + 64);
    if (h->version < REPLAY_VERSION_MIN || h->version > REPLAY_VERSION || h->lanes < 1 || h->lanes > NET_MAX_STREAMS) return false;
    if (h->desc_len > REPLAY_MAX_DESC || REPLAY_FIXED_HEADER + (size_t)h->desc_len > n) return false;
    h->desc = data + REPLAY_FIXED_HEADER;
    *body_off = REPLAY_FIXED_HEADER + h->desc_len;
    return true;
}

ReplayResult replay_verify(const u8 *data, size_t n, const SessionSimIface *sim_if, void *sim, void *scratch,
                           ReplayRebuild rebuild, void *user) {
    ReplayResult r;
    memset(&r, 0, sizeof(r));
    ReplayHeader h;
    size_t off;
    if (!replay_parse_header(data, n, &h, &off)) {
        r.status = REPLAY_BAD_HEADER;
        return r;
    }
    rebuild(user, &h, sim);
    u64 got0 = session_sim_checksum(sim_if, sim, scratch);
    if (got0 != h.tick0_checksum) {
        r.status = REPLAY_TICK0_MISMATCH;
        r.first_bad_tick = h.start_tick;
        r.want = h.tick0_checksum;
        r.got = got0;
        return r;
    }
    PadFrame in[NET_MAX_STREAMS];
    memset(in, 0, sizeof(in));
    u64 tick = h.start_tick;
    // Driven by the bytes, not the header's count: a crashed game never patched it, and that's the
    // case this tool exists for. A partial trailing record is the crash itself and ends cleanly.
    const size_t head = h.version >= 2 ? 10 : 9;   // v1 has no commit_mask byte
    while (off + head <= n) {
        u64 want = ss_r64(data + off);
        u8 mask = data[off + 8];
        u8 cmask = h.version >= 2 ? data[off + 9] : 0;
        size_t need = head;
        for (u32 l = 0; l < h.lanes; ++l) {
            if (mask & (1u << l)) need += 8;
            if (cmask & (1u << l)) need += 12;
        }
        if (off + need > n) break;
        size_t p = off + head;
        for (u32 l = 0; l < h.lanes; ++l)
            if (mask & (1u << l)) { pad_read(data + p, &in[l]); p += 8; }
        SessionCommit cm[NET_MAX_STREAMS];
        s32 nc = 0;
        for (u32 l = 0; l < h.lanes; ++l)
            if (cmask & (1u << l)) {
                cm[nc++] = (SessionCommit){ (s32)l, ss_r32(data + p), ss_r32(data + p + 4), ss_r32(data + p + 8) };
                p += 12;
            }
        off += need;
        if (nc && sim_if->apply_commits) sim_if->apply_commits(sim, cm, nc);
        sim_if->step(sim, in, (s32)h.lanes);
        tick++;
        u64 got = session_sim_checksum(sim_if, sim, scratch);
        if (got != want) {
            r.status = REPLAY_DIVERGED;
            r.first_bad_tick = tick;
            r.want = want;
            r.got = got;
            return r;
        }
        r.ticks_replayed++;
    }
    if (h.ticks == 0) r.status = REPLAY_OK_UNCLOSED;
    else if (r.ticks_replayed != h.ticks) r.status = REPLAY_TRUNCATED;
    else r.status = REPLAY_OK;
    return r;
}

const char *replay_status_name(ReplayStatus s) {
    switch (s) {
    case REPLAY_OK: return "ok";
    case REPLAY_OK_UNCLOSED: return "ok (log never closed)";
    case REPLAY_BAD_HEADER: return "bad header";
    case REPLAY_TICK0_MISMATCH: return "tick-0 mismatch (content, build or descriptor differs; the sim is not implicated)";
    case REPLAY_DIVERGED: return "diverged";
    case REPLAY_TRUNCATED: return "truncated";
    }
    return "?";
}
