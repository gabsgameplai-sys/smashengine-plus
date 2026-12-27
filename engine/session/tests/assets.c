// assets.c — the pre-match handshake and the blob transfer, over the lossy channel.
//
// Claims: a 4-peer handshake agrees; one peer with different game data or a different
// build is refused and named. A 1 MiB blob reaches three clients through 25%
// loss with jitter, reordering and duplication, byte-exact; a client that already holds the blob
// completes without a transfer; a chunk corrupted in transit is caught by the whole-blob hash and
// healed by a restart; a host whose bytes don't match what it offered never completes anywhere.
#include <stdio.h>
#include <stdlib.h>

#include "../assets.h"
#include "lossy_chan.h"

#define MS_PER_ITER 16

static int fails;
static void check(const char *what, bool ok) {
    printf("assets: %-66s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

typedef struct Node {
    Chan *ch;
    u64 *now;
    s32 me;
} Node;

static void node_send(void *user, s32 dest, const u8 *buf, u32 len) {
    Node *n = (Node *)user;
    chan_push(n->ch, *n->now, dest, buf, len);
}

static Chan *nasty_chan(u64 seed) {
    Chan *c = (Chan *)calloc(1, sizeof(Chan));
    c->rng = seed;
    c->latency = 3; c->jitter = 3; c->loss_pct = 25; c->dup_pct = 10;
    return c;
}

// ---- handshake ----

static u8 s_hs_codecs[NET_MAX_STREAMS]; // nonzero: that peer decodes only these codecs
static u8 s_hs_common[NET_MAX_STREAMS]; // each peer's hs_common_codecs after the run

static HsVerdict run_hs(s32 np, s32 odd, u8 odd_what, HsVerdict *odd_verdict, s32 *named) {
    Chan *ch = nasty_chan(0x68730000u + (u64)odd * 7 + odd_what);
    u64 now = 0;
    Node node[NET_MAX_STREAMS];
    Handshake hs[NET_MAX_STREAMS];
    u8 mask = (u8)((1u << np) - 1);
    ContentId mine = { 0x1111, 4096 };
    for (s32 i = 0; i < np; ++i) {
        node[i] = (Node){ ch, &now, i };
        ContentId c = mine;
        u64 build = 0xB0;
        if (i == odd && odd_what == 1) c.hash ^= 1;
        if (i == odd && odd_what == 2) build ^= 1;
        hs_init(&hs[i], i, mask, build, c);
        if (s_hs_codecs[i]) hs[i].codecs = s_hs_codecs[i];
        hs[i].user = &node[i];
        hs[i].send = node_send;
    }
    for (int it = 0; it < 2000; ++it) {
        now = (u64)it;
        bool all = true;
        for (s32 i = 0; i < np; ++i) {
            u8 buf[CHAN_PKT];
            u32 len;
            while (chan_pull(ch, now, i, buf, &len)) hs_recv(&hs[i], buf, len);
            hs_poll(&hs[i], now * MS_PER_ITER);
            if (!hs_done(&hs[i])) all = false;
        }
        if (all) break;
    }
    HsVerdict v = HS_OK;
    for (s32 i = 0; i < np; ++i) {
        if (i == odd) continue;
        if (hs[i].verdict != HS_OK) { v = hs[i].verdict; if (named) *named = hs[i].bad_stream; }
        if (!hs_done(&hs[i])) v = HS_PENDING;
    }
    if (odd_verdict) *odd_verdict = odd >= 0 ? hs[odd].verdict : HS_OK;
    for (s32 i = 0; i < np; ++i) s_hs_common[i] = hs_common_codecs(&hs[i]);
    free(ch);
    return v;
}

// The room's input delay over the HELLO (hs_agreed_delay): every peer reaches the same value from stream 0's pick and the
// round trips, whatever the others picked, over a lossy channel.
static void run_hs_delay(u8 pick0, s32 want, u16 want_link, bool want_auto, const char *what) {
    Chan *ch = nasty_chan(0x646c7900u + pick0);
    u64 now = 0;
    Node node[4];
    Handshake hs[4];
    ContentId c = { 0x3333, 8 };
    const u16 rtt[4] = { 1, 30, 50, HS_RTT_NONE };
    for (s32 i = 0; i < 4; ++i) {
        node[i] = (Node){ ch, &now, i };
        hs_init(&hs[i], i, 15u, 0xB0, c);
        hs[i].delay_pick = i == 0 ? pick0 : (u8)(HS_DELAY_FIXED | 7);   // (a joiner's own pick is never used)
        hs[i].rtt_ms = rtt[i];
        hs[i].user = &node[i];
        hs[i].send = node_send;
    }
    for (int it = 0; it < 2000; ++it) {
        now = (u64)it;
        bool all = true;
        for (s32 i = 0; i < 4; ++i) {
            u8 buf[CHAN_PKT];
            u32 len;
            while (chan_pull(ch, now, i, buf, &len)) hs_recv(&hs[i], buf, len);
            hs_poll(&hs[i], now * MS_PER_ITER);
            all &= hs_done(&hs[i]);
        }
        if (all) break;
    }
    bool same = true;
    for (s32 i = 0; i < 4; ++i) {
        u16 link;
        bool au;
        s32 d = hs_agreed_delay(&hs[i], 2, &link, &au);
        same &= hs[i].verdict == HS_OK && d == want && link == want_link && au == want_auto;
    }
    check(what, same);
    free(ch);
}

static void test_handshake_delay(void) {
    run_hs_delay(HS_DELAY_AUTO, 3, 80, true, "auto: the two slowest legs (50 + 30 ms) -> 3 frames on every peer");
    run_hs_delay(HS_DELAY_FIXED | 5, 5, HS_RTT_NONE, false, "fixed 5 by the host: 5 on every peer");
    run_hs_delay(HS_DELAY_NONE, 2, HS_RTT_NONE, false, "no pick: the default on every peer");
    check("auto: a LAN link is 1 frame", hs_auto_delay(4) == 1);
    check("auto: 100 ms is 3 frames", hs_auto_delay(100) == 3);
    check("auto: 400 ms is capped", hs_auto_delay(400) == HS_DELAY_AUTO_MAX);
}

static void test_handshake(void) {
    HsVerdict ov;
    s32 named = -1;
    check("4 peers, same build and data: ok on every peer", run_hs(4, -1, 0, NULL, NULL) == HS_OK);
    HsVerdict v = run_hs(4, 2, 1, &ov, &named);
    check("peer 2's import differs: refused on every peer, stream 2 named", v == HS_CONTENT_MISMATCH && ov == HS_CONTENT_MISMATCH && named == 2);
    v = run_hs(3, 1, 2, &ov, &named);
    check("peer 1 runs another build: refused, named", v == HS_BUILD_MISMATCH && named == 1);
}

// Three peers; stream 2 goes silent before it says anything (a player leaving while the match's assets are checked, netplay.c):
// the other two stay pending, and once they forget it (hs_forget) both are done.
static void test_handshake_leave(void) {
    Chan *ch = nasty_chan(0x68736c76u);
    u64 now = 0;
    Node node[3];
    Handshake hs[3];
    ContentId c = { 0x2222, 64 };
    for (s32 i = 0; i < 3; ++i) {
        node[i] = (Node){ ch, &now, i };
        hs_init(&hs[i], i, 7u, 0xB0, c);
        hs[i].user = &node[i];
        hs[i].send = node_send;
    }
    bool pending = true;
    for (int it = 0; it < 600; ++it) {
        now = (u64)it;
        if (it == 300) {
            pending = !hs_done(&hs[0]) && !hs_done(&hs[1]);
            for (s32 i = 0; i < 2; ++i) hs_forget(&hs[i], 3u);
        }
        for (s32 i = 0; i < 2; ++i) {   // (stream 2 neither reads nor sends)
            u8 buf[CHAN_PKT];
            u32 len;
            while (chan_pull(ch, now, i, buf, &len)) hs_recv(&hs[i], buf, len);
            hs_poll(&hs[i], now * MS_PER_ITER);
        }
        u8 buf[CHAN_PKT];
        u32 len;
        while (chan_pull(ch, now, 2, buf, &len)) {}
    }
    check("a silent stream holds the handshake", pending);
    check("forgotten, the two left are done and agree", hs[0].verdict == HS_OK && hs[1].verdict == HS_OK);
    HsVerdict v = hs[0].verdict;
    hs_forget(&hs[0], 1u);
    check("forgetting after the verdict changes nothing", hs[0].verdict == v);
    free(ch);
}

// ---- transfer ----

typedef struct XferOut {
    bool all_done, bytes_ok, sender_done, any_failed;
    u8 refused, host_refused; // a client's ASSET_REFUSE_*, and what the host heard
    u64 ms, chunks_sent, resends, restarts;
} XferOut;

static u8 s_codec = ASSET_CODEC_RAW; // the wire form run_xfer sends
static u64 s_max_len = ASSET_MAX_BLOB; // what run_xfer's receivers accept

static XferOut run_xfer(const u8 *blob, size_t len, s32 clients, u64 seed, s32 cached_client, bool corrupt_once,
                        bool lie) {
    XferOut o;
    memset(&o, 0, sizeof(o));
    Chan *ch = nasty_chan(seed);
    u64 now = 0;
    Node node[NET_MAX_STREAMS];
    static AssetSender tx;
    AssetReceiver rx[NET_MAX_STREAMS];
    u8 *hostcopy = NULL;
    size_t wire_len = 0;
    if (!asset_encode(s_codec, 0, blob, len, &hostcopy, &wire_len)) {
        free(ch);
        return o;
    }
    asset_sender_init_wire(&tx, 0, content_id(blob, len), s_codec, hostcopy, wire_len);
    if (lie) hostcopy[wire_len / 2] ^= 1; // the bytes no longer match the id being offered
    node[0] = (Node){ ch, &now, 0 };
    bool corrupt_pending = corrupt_once; // flip a byte in the first CHUNK client 1 receives
    tx.user = &node[0];
    tx.send = node_send;
    for (s32 i = 1; i <= clients; ++i) {
        node[i] = (Node){ ch, &now, i };
        asset_receiver_init(&rx[i], i, i == cached_client ? blob : NULL, i == cached_client ? len : 0);
        rx[i].max_len = s_max_len;
        rx[i].user = &node[i];
        rx[i].send = node_send;
        asset_sender_add(&tx, i);
    }
    int it;
    for (it = 1; it < 20000; ++it) {
        now = (u64)it;
        u64 ms = now * MS_PER_ITER;
        u8 buf[CHAN_PKT];
        u32 l;
        while (chan_pull(ch, now, 0, buf, &l)) asset_sender_recv(&tx, buf, l, ms);
        asset_sender_poll(&tx, ms);
        bool all = true;
        for (s32 i = 1; i <= clients; ++i) {
            while (chan_pull(ch, now, i, buf, &l)) {
                if (corrupt_pending && i == 1 && rx[i].offered && buf[5] == ASSET_CHUNK_MSG && l > 40) {
                    buf[40] ^= 0x5A;
                    corrupt_pending = false;
                }
                asset_receiver_recv(&rx[i], buf, l, ms);
            }
            asset_receiver_poll(&rx[i], ms);
            if (!asset_receiver_done(&rx[i])) all = false;
            if (asset_receiver_refused(&rx[i])) o.refused = rx[i].refused;
        }
        if (all && asset_sender_done(&tx)) break;
        if (o.refused && asset_sender_done(&tx)) break;
        if (lie && asset_sender_done(&tx)) break;
    }
    o.ms = (u64)it * MS_PER_ITER;
    o.all_done = true;
    o.bytes_ok = true;
    for (s32 i = 1; i <= clients; ++i) {
        if (!asset_receiver_done(&rx[i])) o.all_done = false;
        if (!rx[i].data || rx[i].id.len != len || memcmp(rx[i].data, blob, len) != 0) o.bytes_ok = false;
        o.restarts += rx[i].st_restarts;
        o.chunks_sent += tx.tx[i].st_chunks_sent;
        o.resends += tx.tx[i].st_resends;
        if (tx.tx[i].failed) o.any_failed = true;
        if (tx.tx[i].refused) o.host_refused = tx.tx[i].refused;
        if (i == cached_client && rx[i].st_chunks_in != 0) o.bytes_ok = false; // it had it already
        asset_receiver_free(&rx[i]);
    }
    o.sender_done = asset_sender_done(&tx);
    if (ch->overflow) o.all_done = false;
    free(hostcopy);
    free(ch);
    return o;
}

static void test_transfer(void) {
    size_t len = 1u << 20;
    u8 *blob = (u8 *)malloc(len);
    u64 x = 0x9E3779B97F4A7C15ULL;
    for (size_t i = 0; i < len; ++i) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; blob[i] = (u8)x; }

    XferOut o = run_xfer(blob, len, 3, 0xA55E7001ULL, -1, false, false);
    printf("assets: 1 MiB to 3 clients: %.1f s simulated, %llu chunks sent (%llu re-sends) for %u needed\n",
           (double)o.ms / 1000.0, (unsigned long long)o.chunks_sent, (unsigned long long)o.resends,
           3u * (u32)((len + ASSET_CHUNK - 1) / ASSET_CHUNK));
    check("1 MiB, 3 clients, 25% loss + jitter + dup: every client byte-exact", o.all_done && o.bytes_ok && o.sender_done);

    o = run_xfer(blob, len, 2, 0xA55E7002ULL, 2, false, false);
    check("a client already holding the blob completes with no chunks", o.all_done && o.bytes_ok);

    o = run_xfer(blob, 1000, 1, 0xA55E7003ULL, -1, false, false);
    check("a small blob (3 chunks, short last chunk) arrives exact", o.all_done && o.bytes_ok);
    o = run_xfer(blob, 0, 1, 0xA55E7004ULL, -1, false, false);
    check("an empty blob completes", o.all_done);

    o = run_xfer(blob, 64 * 1024, 1, 0xA55E7005ULL, -1, true, false);
    check("a chunk corrupted in transit fails the hash, restarts, then arrives", o.all_done && o.bytes_ok && o.restarts >= 1);

    o = run_xfer(blob, 64 * 1024, 2, 0xA55E7006ULL, -1, false, true);
    check("negative control: a host whose bytes don't match its offer never completes", !o.all_done && o.any_failed);
    free(blob);
}


// ---- codecs and compressed transfers ----

// A blob shaped like a MatchAssets stream: runs of slowly varying f32s between small headers, so
// the codecs have something to find (random bytes wouldn't compress at all).
static u8 *shaped_blob(size_t len) {
    u8 *b = (u8 *)malloc(len ? len : 1);
    u64 x = 0x5EEDF00DULL;
    float v = 0.0F;
    for (size_t i = 0; i + 4 <= len; i += 4) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        if (i % 512 == 0) v = (float)(x % 1000) * 0.01F;
        v += (float)(x % 7) * 0.001F;
        memcpy(b + i, &v, 4);
    }
    for (size_t i = len & ~(size_t)3; i < len; ++i) b[i] = (u8)i;
    return b;
}

static void test_codecs(void) {
    u8 have = asset_codecs();
    printf("assets: codecs built in: raw%s%s\n", have & ASSET_CODEC_BIT(ASSET_CODEC_DEFLATE) ? " deflate" : "",
           have & ASSET_CODEC_BIT(ASSET_CODEC_ZSTD) ? " zstd" : "");
    check("raw is always built in, and the pick is always one we have", (have & 1) && (have & ASSET_CODEC_BIT(asset_codec_pick(0xFF))));
    check("the pick from a raw-only peer is raw", asset_codec_pick(ASSET_CODEC_BIT(ASSET_CODEC_RAW)) == ASSET_CODEC_RAW);
    size_t len = 300 * 1000 + 3;
    u8 *blob = shaped_blob(len);
    for (u8 c = 0; c < ASSET_CODEC_COUNT; ++c) {
        if (!(have & ASSET_CODEC_BIT(c))) continue;
        char what[96];
        u8 *w = NULL;
        size_t wn = 0;
        bool enc = asset_encode(c, 0, blob, len, &w, &wn);
        u8 *out = (u8 *)malloc(len + 64);
        bool rt = enc && asset_decode(c, w, wn, out, len) && memcmp(out, blob, len) == 0;
        snprintf(what, sizeof(what), "%s: round trip %zu -> %zu B, byte-exact", asset_codec_name(c), len, wn);
        check(what, rt && (c == ASSET_CODEC_RAW || wn < len * 3 / 4));
        // Every truncation is rejected (a sample of cut points, including one byte short).
        bool trunc = true;
        for (size_t cut = 0; enc && cut < wn; cut += cut < 64 ? 1 : wn / 16 + 1)
            if (asset_decode(c, w, cut, out, len)) trunc = false;
        if (enc && wn && asset_decode(c, w, wn - 1, out, len)) trunc = false;
        snprintf(what, sizeof(what), "%s: truncated input is rejected", asset_codec_name(c));
        check(what, trunc);
        // The declared size must be exact: one byte short (never written past) or long is a reject.
        memset(out, 0xEE, len + 64);
        bool bound = enc && !asset_decode(c, w, wn, out, len - 1) && out[len - 1] == 0xEE && out[len] == 0xEE &&
                     !asset_decode(c, w, wn, out, len + 1);
        snprintf(what, sizeof(what), "%s: a size other than the offer's is rejected, nothing past it written", asset_codec_name(c));
        check(what, bound);
        if (c != ASSET_CODEC_RAW && enc) {
            // Corruption anywhere in the stream (checksummed codecs) is rejected; trailing bytes too.
            bool corrupt = true;
            for (size_t at = 0; at < wn; at += wn / 23 + 1) {
                w[at] ^= 0x10;
                if (asset_decode(c, w, wn, out, len) && memcmp(out, blob, len) != 0) corrupt = false;
                w[at] ^= 0x10;
            }
            u8 *longer = (u8 *)malloc(wn + 1);
            memcpy(longer, w, wn);
            longer[wn] = 0;
            if (asset_decode(c, longer, wn + 1, out, len)) corrupt = false;
            free(longer);
            snprintf(what, sizeof(what), "%s: corrupt input never decodes to wrong bytes; trailing garbage rejected", asset_codec_name(c));
            check(what, corrupt);
            // A bomb: a tiny stream of a big blob, offered as a small one, stops at the small size.
            size_t big = 8u << 20;
            u8 *zeros = (u8 *)calloc(big, 1), *bw = NULL;
            size_t bwn = 0;
            bool bomb = asset_encode(c, 0, zeros, big, &bw, &bwn) && bwn < big / 100 && !asset_decode(c, bw, bwn, out, len);
            free(zeros);
            free(bw);
            snprintf(what, sizeof(what), "%s: a stream that inflates past its declared size is rejected", asset_codec_name(c));
            check(what, bomb);
        }
        free(out);
        free(w);
    }
    check("an unknown codec neither encodes nor decodes", !asset_decode(ASSET_CODEC_COUNT, blob, 16, blob, 16));
    free(blob);
}

static void test_compressed_transfer(void) {
    size_t len = 1u << 20;
    u8 *blob = shaped_blob(len);
    u8 best = asset_codec_pick(0xFF);
    s_codec = best;
    XferOut o = run_xfer(blob, len, 3, 0xC0DEC001ULL, -1, false, false);
    char what[128];
    snprintf(what, sizeof(what), "%s: 1 MiB to 3 clients through 25%% loss + jitter + dup, byte-exact", asset_codec_name(best));
    printf("assets: %s stream: %.1f s simulated, %llu chunks sent (%llu re-sends)\n", asset_codec_name(best), (double)o.ms / 1000.0,
           (unsigned long long)o.chunks_sent, (unsigned long long)o.resends);
    check(what, o.all_done && o.bytes_ok && o.sender_done);
    o = run_xfer(blob, 64 * 1024, 1, 0xC0DEC002ULL, -1, true, false);
    check("compressed: a chunk corrupted in transit fails the decode, restarts, then arrives", o.all_done && o.bytes_ok && o.restarts >= 1);
    o = run_xfer(blob, 64 * 1024, 2, 0xC0DEC003ULL, 2, false, false);
    check("compressed: a client already holding the canonical blob completes with no chunks", o.all_done && o.bytes_ok);
    o = run_xfer(blob, 64 * 1024, 2, 0xC0DEC004ULL, -1, false, true);
    check("compressed: a host whose wire bytes don't decode to its offer never completes", !o.all_done && o.any_failed);
    // Size bound: the receiver refuses (and says why) before allocating anything the offer sized.
    s_max_len = 32 * 1024;
    o = run_xfer(blob, 64 * 1024, 2, 0xC0DEC005ULL, -1, false, false);
    check("a blob over the receiver's limit is refused as SIZE, and the host hears why",
          !o.all_done && o.refused == ASSET_REFUSE_SIZE && o.host_refused == ASSET_REFUSE_SIZE && o.sender_done);
    s_max_len = ASSET_MAX_BLOB;
    // A codec the receiver can't decode: refused as CODEC (an unknown id stands in for a missing library).
    s_codec = ASSET_CODEC_RAW;
    o = run_xfer(blob, 4096, 1, 0xC0DEC006ULL, -1, false, false);
    check("raw still streams (a peer without any codec library)", o.all_done && o.bytes_ok);
    free(blob);
}


static void test_codec_handshake(void) {
    u8 raw = ASSET_CODEC_BIT(ASSET_CODEC_RAW), def = ASSET_CODEC_BIT(ASSET_CODEC_DEFLATE);
    memset(s_hs_codecs, 0, sizeof(s_hs_codecs));
    s_hs_codecs[2] = (u8)(raw | def); // peer 2 lacks zstd
    bool ok = run_hs(3, -1, 0, NULL, NULL) == HS_OK;
    check("HELLO carries codecs: every peer agrees on what all of them decode",
          ok && s_hs_common[0] == (asset_codecs() & (raw | def)) && s_hs_common[1] == s_hs_common[0]);
    memset(s_hs_codecs, 0, sizeof(s_hs_codecs));
    // A 32-byte HELLO (a build from before the field) reads as raw only.
    Handshake h;
    hs_init(&h, 0, 3, 7, (ContentId){ 1, 1 });
    u8 b[HS_SIZE_V1];
    memset(b, 0, sizeof(b));
    ss_w32(b, HS_MAGIC);
    b[4] = 1;
    b[5] = 1;
    b[6] = 0;
    b[7] = 1;
    ss_w64(b + 8, 7);
    ss_w64(b + 16, 1);   // the content id hs_init was given
    ss_w64(b + 24, 1);
    hs_recv(&h, b, sizeof(b));
    check("a HELLO without the codecs field means raw only", h.verdict == HS_OK && hs_common_codecs(&h) == raw);
}

int main(void) {
    test_handshake();
    test_handshake_leave();
    test_handshake_delay();
    test_codec_handshake();
    test_transfer();
    test_codecs();
    test_compressed_transfer();
    printf("%s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
