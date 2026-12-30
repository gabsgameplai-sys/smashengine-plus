// assets.c — handshake and asset transfer. See assets.h.
#include "assets.h"

#include <stdlib.h>

#define HS_VER 1
#define HS_RESEND_MS 100
#define ASSET_VER 4   // 4: no OFFER hint, no HOLD status
#define ASSET_HDR 16
#define ASSET_OFFER_SIZE (ASSET_HDR + 8 + 8 + 4 + 4 + 1)
#define ASSET_ACK_SIZE (ASSET_HDR + 4 + 1 + 1 + 1 + 1 + ASSET_SACK_BITS / 8)
#define ASSET_ACK_EVERY 16 // fresh chunks between the receiver's immediate ACKs

_Static_assert(ASSET_HDR + 6 + ASSET_CHUNK <= 512, "a CHUNK fits the relay's 512-byte payload");
_Static_assert(ASSET_ACK_SIZE <= 512, "an ACK fits the relay's 512-byte payload");
_Static_assert(ASSET_OFFER_SIZE <= 512, "an OFFER fits the relay's 512-byte payload");

ContentId content_id(const u8 *data, size_t len) {
    ContentId c = { ss_fnv1a(SS_FNV_BASIS, data, len), (u64)len };
    return c;
}

// ---- handshake ----

void hs_init(Handshake *h, s32 me, u8 peers_mask, u64 build_id, ContentId content) {
    memset(h, 0, sizeof(*h));
    h->me = me;
    h->peers_mask = (u8)(peers_mask & ~(1u << me));
    h->codecs = asset_codecs();
    h->build_id = build_id;
    h->content = content;
    h->bad_stream = -1;
    h->rtt_ms = HS_RTT_NONE;
    if (!h->peers_mask) h->verdict = HS_OK; // alone in the room
}

static void hs_send_to(Handshake *h, s32 dest) {
    u8 b[HS_SIZE];
    memset(b, 0, sizeof(b));
    ss_w32(b, HS_MAGIC);
    b[4] = HS_VER;
    b[5] = (u8)h->me;
    b[6] = h->flags;   // (HS_FLAG_*; once the asset mode)
    b[7] = h->heard;
    ss_w64(b + 8, h->build_id);
    ss_w64(b + 16, h->content.hash);
    ss_w64(b + 24, h->content.len);
    b[32] = h->codecs;
    b[33] = h->delay_pick;
    ss_w16(b + 34, h->rtt_ms);
    b[36] = h->drop_s;
    if (h->send) h->send(h->user, dest, b, HS_SIZE);
}

static void hs_judge(Handshake *h, s32 p) {
    if (h->verdict != HS_PENDING) return;
    if (h->their_build[p] != h->build_id) h->verdict = HS_BUILD_MISMATCH;
    else if (!content_eq(h->theirs[p], h->content)) h->verdict = HS_CONTENT_MISMATCH;
    if (h->verdict != HS_PENDING) h->bad_stream = p;
}

void hs_recv(Handshake *h, const u8 *b, u32 len) {
    if (len < HS_SIZE_V1 || ss_r32(b) != HS_MAGIC || b[4] != HS_VER) return;
    s32 p = b[5];
    if (p >= NET_MAX_STREAMS || !(h->peers_mask & (1u << p))) return;
    bool first = !(h->heard & (1u << p));
    h->heard |= (u8)(1u << p);
    if (b[7] & (1u << h->me)) h->acked_us |= (u8)(1u << p);
    h->their_build[p] = ss_r64(b + 8);
    h->theirs[p].hash = ss_r64(b + 16);
    h->theirs[p].len = ss_r64(b + 24);
    h->their_codecs[p] = (u8)((len >= HS_SIZE_V2 ? b[32] : 0) | ASSET_CODEC_BIT(ASSET_CODEC_RAW));
    h->their_delay_pick[p] = len >= HS_SIZE_V2 ? b[33] : HS_DELAY_NONE;
    h->their_rtt[p] = len >= HS_SIZE_V2 ? ss_r16(b + 34) : (u16)HS_RTT_NONE;
    h->their_drop_s[p] = len >= HS_SIZE ? b[36] : 0;
    h->their_flags[p] = b[6];
    hs_judge(h, p);
    // Answer at once when they haven't heard us yet, or when we're finished (their final ack may
    // have been lost and we no longer poll).
    if (first || !(b[7] & (1u << h->me)) || h->verdict != HS_PENDING) hs_send_to(h, p);
    if (h->verdict == HS_PENDING && h->heard == h->peers_mask && h->acked_us == h->peers_mask) h->verdict = HS_OK;
}

void hs_forget(Handshake *h, u8 still) {
    if (h->verdict != HS_PENDING || !(h->peers_mask & ~still)) return;
    h->peers_mask &= still;
    h->heard &= still;
    h->acked_us &= still;
    if (h->heard == h->peers_mask && h->acked_us == h->peers_mask) h->verdict = HS_OK;
}

void hs_poll(Handshake *h, u64 now_ms) {
    if (h->verdict != HS_PENDING || now_ms < h->next_ms) return;
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p)
        if ((h->peers_mask & (1u << p)) && !(h->acked_us & h->heard & (1u << p))) hs_send_to(h, p);
    h->next_ms = now_ms + HS_RESEND_MS;
}

u8 hs_common_codecs(const Handshake *h) {
    u8 m = h->codecs;
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p)
        if (h->heard & (1u << p)) m &= h->their_codecs[p];
    return (u8)(m | ASSET_CODEC_BIT(ASSET_CODEC_RAW));
}

s32 hs_auto_delay(u16 worst_ms) {
    if (worst_ms == HS_RTT_NONE) return 0;
    s32 d = (s32)(((u32)worst_ms * 60u + 1999u) / 2000u);   // frames of half the round trip, rounded up (integers: every peer alike)
    return d < 1 ? 1 : d > HS_DELAY_AUTO_MAX ? HS_DELAY_AUTO_MAX : d;
}

s32 hs_agreed_delay(const Handshake *h, s32 def, u16 *worst_ms, bool *automatic) {
    *worst_ms = HS_RTT_NONE;
    *automatic = false;
    u8 pick = h->me == 0 ? h->delay_pick : h->their_delay_pick[0];
    if (pick & HS_DELAY_FIXED) {
        s32 d = pick & 0x3F;
        return d < 1 ? 1 : d > HS_DELAY_MAX ? HS_DELAY_MAX : d;
    }
    if (pick != HS_DELAY_AUTO) return def;
    // the two slowest legs among the room's members (ours and every peer's we heard)
    u16 a = HS_RTT_NONE, b = HS_RTT_NONE;   // the slowest, the next
    for (s32 p = 0; p < NET_MAX_STREAMS; ++p) {
        u16 r = p == h->me ? h->rtt_ms : (h->heard & (1u << p)) ? h->their_rtt[p] : (u16)HS_RTT_NONE;
        if (r == HS_RTT_NONE) continue;
        if (a == HS_RTT_NONE || r > a) b = a, a = r;
        else if (b == HS_RTT_NONE || r > b) b = r;
    }
    if (a == HS_RTT_NONE) return def;
    u32 w = (u32)a + (b == HS_RTT_NONE ? 0u : b);
    *worst_ms = (u16)(w >= HS_RTT_NONE ? HS_RTT_NONE - 1 : w);
    *automatic = true;
    return hs_auto_delay(*worst_ms);
}

u8 hs_agreed_drop_s(const Handshake *h) { return h->me == 0 ? h->drop_s : h->their_drop_s[0]; }

const char *hs_verdict_name(HsVerdict v) {
    switch (v) {
    case HS_PENDING: return "pending";
    case HS_OK: return "ok";
    case HS_BUILD_MISMATCH: return "a peer runs a different build";
    case HS_CONTENT_MISMATCH: return "a peer's imported game data differs";
    }
    return "?";
}

// ---- transfer: shared ----

static void asset_hdr(u8 *b, u8 type, s32 src, s32 dest, u64 hash) {
    ss_w32(b, ASSET_MAGIC);
    b[4] = ASSET_VER;
    b[5] = type;
    b[6] = (u8)src;
    b[7] = (u8)dest;
    ss_w64(b + 8, hash);
}

static inline bool bit_get(const u8 *m, u32 i) { return (m[i >> 3] >> (i & 7)) & 1u; }
static inline void bit_set(u8 *m, u32 i) { m[i >> 3] |= (u8)(1u << (i & 7)); }

// ---- sender ----

void asset_sender_init_wire(AssetSender *s, s32 me, ContentId id, u8 codec, const u8 *wire, size_t wire_len) {
    memset(s, 0, sizeof(*s));
    s->me = me;
    s->data = wire;
    s->id = id;
    s->codec = codec;
    s->wire_len = wire_len;
    s->nchunks = (u32)((wire_len + ASSET_CHUNK - 1) / ASSET_CHUNK);
    s->window = ASSET_DEFAULT_WINDOW;
    s->burst = ASSET_DEFAULT_BURST;
}

void asset_sender_add(AssetSender *s, s32 dest) {
    if (dest < 0 || dest >= NET_MAX_ADDRS || dest == s->me) return;
    memset(&s->tx[dest], 0, sizeof(AssetTx));
    s->tx[dest].active = true;
}

u64 asset_sender_rto(const AssetSender *s, s32 dest) {
    const AssetTx *t = &s->tx[dest];
    if (!t->st_rtt_samples) return ASSET_DEFAULT_RTO_MS;
    u64 rto = t->srtt + 4 * t->rttvar;
    return rto < ASSET_MIN_RTO_MS ? ASSET_MIN_RTO_MS : rto > ASSET_MAX_RTO_MS ? ASSET_MAX_RTO_MS : rto;
}

static void send_offer(AssetSender *s, s32 dest) {
    u8 b[ASSET_OFFER_SIZE];
    asset_hdr(b, ASSET_OFFER, s->me, dest, s->id.hash);
    ss_w64(b + ASSET_HDR, s->id.len);
    ss_w64(b + ASSET_HDR + 8, s->wire_len);
    ss_w32(b + ASSET_HDR + 16, ASSET_CHUNK);
    ss_w32(b + ASSET_HDR + 20, s->nchunks);
    b[ASSET_HDR + 24] = s->codec;
    s->send(s->user, dest, b, ASSET_OFFER_SIZE);
}

static void send_chunk(AssetSender *s, s32 dest, u32 idx) {
    u8 b[ASSET_HDR + 6 + ASSET_CHUNK];
    u64 off = (u64)idx * ASSET_CHUNK;
    u32 n = (u32)(s->wire_len - off < ASSET_CHUNK ? s->wire_len - off : ASSET_CHUNK);
    asset_hdr(b, ASSET_CHUNK_MSG, s->me, dest, s->id.hash);
    ss_w32(b + ASSET_HDR, idx);
    ss_w16(b + ASSET_HDR + 4, (u16)n);
    memcpy(b + ASSET_HDR + 6, s->data + off, n);
    s->send(s->user, dest, b, ASSET_HDR + 6 + n);
}

// A round-trip sample from a chunk the receiver now holds, if it went out exactly once (Karn: a
// re-sent chunk's ACK can't say which copy it answers). RFC 6298's smoothing.
static void rtt_sample(AssetTx *t, u32 idx, u64 now) {
    u32 slot = idx % ASSET_SACK_BITS;
    if (t->slot_idx[slot] != idx || t->slot_tries[slot] != 1 || !t->slot_sent[slot] || now < t->slot_sent[slot]) return;
    u64 r = now - t->slot_sent[slot];
    if (!t->st_rtt_samples) {
        t->srtt = r;
        t->rttvar = r / 2;
    } else {
        u64 d = r > t->srtt ? r - t->srtt : t->srtt - r;
        t->rttvar = (3 * t->rttvar + d) / 4;
        t->srtt = (7 * t->srtt + r) / 8;
    }
    t->st_rtt_samples++;
    t->slot_tries[slot] = 2; // one sample per chunk
}

// Whether the sender already knew the receiver holds chunk idx.
static bool tx_held(const AssetTx *t, u32 idx) {
    return idx < t->base || (idx - t->base < ASSET_SACK_BITS && bit_get(t->sack, idx - t->base));
}

void asset_sender_recv(AssetSender *s, const u8 *b, u32 len, u64 now) {
    if (len < ASSET_ACK_SIZE || ss_r32(b) != ASSET_MAGIC || b[4] != ASSET_VER || b[5] != ASSET_ACK) return;
    s32 src = b[6];
    if (src >= NET_MAX_ADDRS || b[7] != (u8)s->me || ss_r64(b + 8) != s->id.hash) return;
    AssetTx *t = &s->tx[src];
    if (!t->active || t->complete || t->failed) return;
    t->heard = true;
    u32 have = ss_r32(b + ASSET_HDR);
    u8 status = b[ASSET_HDR + 4];
    u8 epoch = b[ASSET_HDR + 5];
    u8 reason = b[ASSET_HDR + 6];
    const u8 *sack = b + ASSET_HDR + 8;
    if (status == ASSET_ST_REFUSED) {
        t->failed = true;
        t->refused = reason ? reason : ASSET_REFUSE_CODEC;
        return;
    }
    // The receiver bumps its epoch each time the whole blob fails and it starts over. A newer epoch
    // resets our view even if the ACK announcing the failure was lost; an older one is a stale,
    // reordered ACK from before the restart.
    s8 age = (s8)(u8)(epoch - t->epoch);
    if (age < 0) return;
    if (age > 0) {
        t->epoch = epoch;
        if (++t->restarts > 4) t->failed = true;
        t->base = 0;
        memset(t->sack, 0, sizeof(t->sack));
        memset(t->slot_sent, 0, sizeof(t->slot_sent));
        memset(t->slot_tries, 0, sizeof(t->slot_tries));
    }
    if (status == ASSET_ST_COMPLETE) {
        t->complete = true;
        return;
    }
    if (status == ASSET_ST_BAD_HASH || t->failed) return;
    if (have > s->nchunks || have < t->base) return; // a stale, reordered ACK
    // One round-trip sample per ACK: the newest chunk it newly reports, whose arrival most likely
    // sent it. (Sampling every chunk an ACK covers would pull rttvar to nothing, and the RTO with it.)
    u32 newest = UINT32_MAX;
    for (u32 i = ASSET_SACK_BITS; i-- > 0 && newest == UINT32_MAX;)
        if (bit_get(sack, i) && have + i < s->nchunks && !tx_held(t, have + i)) newest = have + i;
    if (newest == UINT32_MAX && have > t->base && !tx_held(t, have - 1)) newest = have - 1;
    if (newest != UINT32_MAX) rtt_sample(t, newest, now);
    if (have > t->base) {
        t->base = have;
        memcpy(t->sack, sack, sizeof(t->sack));
    } else {
        for (u32 i = 0; i < sizeof(t->sack); ++i) t->sack[i] |= sack[i]; // reordered ACKs only add
    }
}

void asset_sender_poll(AssetSender *s, u64 now) {
    u32 win = s->window > ASSET_SACK_BITS ? ASSET_SACK_BITS : s->window;
    for (s32 d = 0; d < NET_MAX_ADDRS; ++d) {
        AssetTx *t = &s->tx[d];
        if (!t->active || t->complete || t->failed) continue;
        u64 rto = asset_sender_rto(s, d);
        // OFFER until the first ACK (base or sack moving is the evidence), then only as a keepalive
        if (now >= t->next_offer_ms) {
            send_offer(s, d);
            t->next_offer_ms = now + rto * 2;
        }
        // Pacing: `burst` chunks per 1/60 s, in thousandths of a chunk, holding at most one burst.
        u64 cap = (u64)s->burst * 1000;
        if (!t->tokens_at || now < t->tokens_at) t->tokens = cap;
        else t->tokens += (now - t->tokens_at) * (u64)s->burst * 60;
        if (t->tokens > cap) t->tokens = cap;
        t->tokens_at = now ? now : 1;
        u32 budget = (u32)(t->tokens / 1000), spent = 0;
        u32 end = t->base + win < s->nchunks ? t->base + win : s->nchunks;
        // RACK: a chunk sent a reorder margin before one the receiver already holds, and a round
        // trip ago, was lost, so it goes again without waiting out the RTO. The margin covers the
        // path's own reordering (jitter); without it a burst's neighbours looked lost.
        u64 reo = t->st_rtt_samples ? t->srtt / 4 + t->rttvar : 0;
        if (reo < 8) reo = 8;
        u64 newest_acked = 0;
        for (u32 idx = t->base; idx < end; ++idx) {
            u32 slot = idx % ASSET_SACK_BITS;
            if (bit_get(t->sack, idx - t->base) && t->slot_idx[slot] == idx && t->slot_sent[slot] > newest_acked)
                newest_acked = t->slot_sent[slot];
        }
        for (u32 idx = t->base; idx < end && budget; ++idx) {
            if (bit_get(t->sack, idx - t->base)) continue;
            u32 slot = idx % ASSET_SACK_BITS;
            bool fresh = t->slot_idx[slot] != idx || t->slot_sent[slot] == 0;
            u64 sent = t->slot_sent[slot];
            bool lost = t->st_rtt_samples && sent + reo <= newest_acked && now >= sent + t->srtt + reo;
            if (!fresh && !lost && now < sent + rto) continue;
            if (!fresh) t->st_resends++, t->st_rack += lost && now < sent + rto;
            send_chunk(s, d, idx);
            t->slot_tries[slot] = fresh ? 1 : 3; // 1: one copy out (samples); 3: re-sent (never)
            t->slot_idx[slot] = idx;
            t->slot_sent[slot] = now ? now : 1;
            t->st_chunks_sent++;
            budget--;
            spent++;
        }
        t->tokens -= (u64)spent * 1000;
    }
}

bool asset_sender_done(const AssetSender *s) {
    for (s32 d = 0; d < NET_MAX_ADDRS; ++d)
        if (s->tx[d].active && !s->tx[d].complete && !s->tx[d].failed) return false;
    return true;
}

s32 asset_sender_failed(const AssetSender *s) {
    for (s32 d = 0; d < NET_MAX_ADDRS; ++d)
        if (s->tx[d].active && s->tx[d].failed) return d;
    return -1;
}

// ---- receiver ----

void asset_receiver_init(AssetReceiver *r, s32 me, const u8 *cached, size_t cached_len) {
    memset(r, 0, sizeof(*r));
    r->me = me;
    r->src = -1;
    r->max_len = ASSET_MAX_BLOB;
    if (cached) {
        r->data = (u8 *)malloc(cached_len ? cached_len : 1);
        if (r->data) {
            memcpy(r->data, cached, cached_len);
            r->id = content_id(cached, cached_len);
        }
    }
}

void asset_receiver_free(AssetReceiver *r) {
    free(r->data);
    free(r->wire);
    free(r->have);
    r->data = r->wire = r->have = NULL;
}

static void send_ack(AssetReceiver *r) {
    if (r->src < 0) return;
    u8 b[ASSET_ACK_SIZE];
    asset_hdr(b, ASSET_ACK, r->me, r->src, r->id.hash);
    ss_w32(b + ASSET_HDR, r->have_thru);
    b[ASSET_HDR + 4] = r->status;
    b[ASSET_HDR + 5] = r->epoch;
    b[ASSET_HDR + 6] = r->refused;
    b[ASSET_HDR + 7] = 0;
    u8 *sack = b + ASSET_HDR + 8;
    memset(sack, 0, ASSET_SACK_BITS / 8);
    if (r->have && r->status == ASSET_ST_RECEIVING) {
        u32 n = r->nchunks - r->have_thru < ASSET_SACK_BITS ? r->nchunks - r->have_thru : ASSET_SACK_BITS;
        for (u32 i = 0; i < n; ++i)
            if (bit_get(r->have, r->have_thru + i)) bit_set(sack, i);
    }
    r->send(r->user, r->src, b, sizeof(b));
    r->ack_due = false;
}

// Every wire chunk is here: decode (bounded by the OFFER's length, already checked against max_len)
// and verify the canonical bytes against the offered id.
static void finish(AssetReceiver *r) {
    bool ok = false;
    u8 *out = (u8 *)malloc(r->id.len ? (size_t)r->id.len : 1);
    if (out && asset_decode(r->codec, r->wire, (size_t)r->wire_len, out, (size_t)r->id.len))
        ok = content_eq(content_id(out, (size_t)r->id.len), r->id);
    if (ok) {
        free(r->data);
        r->data = out;
        r->status = ASSET_ST_COMPLETE;
        free(r->wire);
        free(r->have);
        r->wire = r->have = NULL;
    } else {
        // Every chunk arrived and the whole didn't decode or verify. Say so once, then start over;
        // the sender restarts from chunk 0 on hearing it.
        free(out);
        r->status = ASSET_ST_BAD_HASH;
        send_ack(r);
        memset(r->have, 0, (r->nchunks + 7) / 8);
        r->have_thru = 0;
        r->status = ASSET_ST_RECEIVING;
        r->epoch++;
        r->st_restarts++;
    }
}

// The wire buffers of the offer in r (its sizes checked), and the ACK that starts the chunks.
static void begin_receiving(AssetReceiver *r);

static void refuse(AssetReceiver *r, u8 reason) {
    free(r->wire);
    free(r->have);
    r->wire = r->have = NULL;
    r->status = ASSET_ST_REFUSED;
    r->refused = reason;
    send_ack(r);
}

void asset_receiver_recv(AssetReceiver *r, const u8 *b, u32 len, u64 now) {
    if (len < ASSET_HDR || ss_r32(b) != ASSET_MAGIC || b[4] != ASSET_VER || b[7] != (u8)r->me) return;
    u8 type = b[5];
    s32 src = b[6];
    u64 hash = ss_r64(b + 8);
    if (src >= NET_MAX_ADDRS) return;
    if (type == ASSET_OFFER && len >= ASSET_OFFER_SIZE) {
        u64 blob_len = ss_r64(b + ASSET_HDR), wire_len = ss_r64(b + ASSET_HDR + 8);
        u32 chunk = ss_r32(b + ASSET_HDR + 16), n = ss_r32(b + ASSET_HDR + 20);
        u8 codec = b[ASSET_HDR + 24];
        r->src = src;
        if (r->offered && r->id.hash == hash && r->id.len == blob_len) { // a re-sent OFFER: re-ACK
            send_ack(r);
            return;
        }
        ContentId want = { hash, blob_len };
        // Already held (the cached blob): nothing to transfer. A receiver takes one blob after another (a content
        // epoch's table, a snapshot), so this is asked of every new offer.
        if (r->data && content_eq(r->id, want)) {
            r->offered = true;
            r->from_lookup = true;
            r->status = ASSET_ST_COMPLETE;
            send_ack(r);
            return;
        }
        if (chunk != ASSET_CHUNK || wire_len > (u64)n * chunk || (wire_len + chunk - 1) / chunk != n) return;
        free(r->data);
        free(r->wire);
        free(r->have);
        r->data = r->wire = r->have = NULL;
        r->id = want;
        r->wire_len = wire_len;
        r->codec = codec;
        r->chunk_size = chunk;
        r->nchunks = n;
        r->have_thru = 0;
        r->offered = true;
        r->from_lookup = false;
        r->st_chunks_in = r->st_dups = 0; // per blob (restarts count for the receiver's life)
        r->status = ASSET_ST_RECEIVING;
        // Network input: refuse (and say why, so the host can report it) before allocating anything
        // sized by the offer.
        if (codec >= ASSET_CODEC_COUNT || !(asset_codecs() & ASSET_CODEC_BIT(codec))) {
            refuse(r, ASSET_REFUSE_CODEC);
            return;
        }
        if (blob_len > r->max_len || wire_len > asset_wire_bound(codec, blob_len) || (size_t)wire_len != wire_len) {
            refuse(r, ASSET_REFUSE_SIZE);
            return;
        }
        begin_receiving(r);
        return;
    }
    if (type == ASSET_CHUNK_MSG && r->offered && hash == r->id.hash && src == r->src && len >= ASSET_HDR + 6) {
        if (r->status != ASSET_ST_RECEIVING) { r->ack_due = true; return; }
        u32 idx = ss_r32(b + ASSET_HDR);
        u32 n = ss_r16(b + ASSET_HDR + 4);
        u64 off = (u64)idx * r->chunk_size;
        if (idx >= r->nchunks || len < ASSET_HDR + 6 + n) return;
        u64 want = r->wire_len - off < r->chunk_size ? r->wire_len - off : r->chunk_size;
        if (n != want) return;
        if (bit_get(r->have, idx)) {
            r->st_dups++;
        } else {
            memcpy(r->wire + off, b + ASSET_HDR + 6, n);
            bit_set(r->have, idx);
            r->st_chunks_in++;
            while (r->have_thru < r->nchunks && bit_get(r->have, r->have_thru)) r->have_thru++;
            if (r->have_thru == r->nchunks) finish(r);
        }
        r->ack_due = true;
        // ACK every few fresh chunks at once so the sender's window keeps sliding; the rest ride on
        // the poll.
        if (r->st_chunks_in % ASSET_ACK_EVERY == 0 || r->status != ASSET_ST_RECEIVING) {
            send_ack(r);
            r->next_ack_ms = now + ASSET_DEFAULT_RTO_MS / 4;
        }
    }
}

static void begin_receiving(AssetReceiver *r) {
    r->status = ASSET_ST_RECEIVING;
    r->wire = (u8 *)malloc(r->wire_len ? (size_t)r->wire_len : 1);
    r->have = (u8 *)calloc((r->nchunks + 7) / 8 + 1, 1);
    if (!r->wire || !r->have) {
        refuse(r, ASSET_REFUSE_MEMORY);
        return;
    }
    if (r->nchunks == 0) finish(r);
    send_ack(r);
}

void asset_receiver_poll(AssetReceiver *r, u64 now) {
    if (r->src < 0) return;
    // ACK when something new arrived, and periodically regardless so a lost final ACK is recovered.
    if (r->ack_due || now >= r->next_ack_ms) {
        send_ack(r);
        r->next_ack_ms = now + ASSET_DEFAULT_RTO_MS / 4;
    }
}
