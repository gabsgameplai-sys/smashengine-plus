// assets.h — the pre-match handshake and the reliable blob transfer between peers (FRONTEND §3.1, §3.11).
//
// Every peer must simulate from identical game data. MatchAssets is built from the match descriptor plus a peer's
// own cache/, is immutable, and is hashed. Each friend imports from their own dumps: the handshake exchanges (build
// id, content hash) and refuses to start on any mismatch, naming the peer that differs. No peer ever sends another
// game data: a game someone lacks is not offered in the room (netplay.h, the content rounds).
//
// The transfer is for session state: a spectator's snapshot and an agreed content epoch's table (spectate.h), sent
// by a seated peer over the same unreliable datagram path the session uses (relay DATA or a direct socket).
//
// The blob is opaque bytes here; its identity is ContentId (FNV-1a 64 over the bytes, plus the
// length). A transfer carries it in a wire form (a codec: raw, deflate or zstd), but every identity
// stays on the canonical bytes: the HELLO's content id, the transfer's id and the receiver's final
// check are all the ContentId of the decoded blob, so the codec never touches determinism.
//
// Neither owns a clock: callers pass monotonic milliseconds, so the lossy-channel tests drive them with a fake one.
//
// ---- HELLO (magic "SEHS" v1), peer to peer, one per destination stream ----
//   u32 magic u8 ver u8 src u8 0 u8 heard_mask   u64 build_id   u64 content_hash   u64 content_len
//   u8 codecs  u8 delay_pick  u16 rtt_ms  u8 drop_s
// `heard_mask` is the streams whose HELLO the sender has received: a peer keeps sending to a stream
// until that stream's HELLO shows our bit, so the exchange terminates without a third message.
// `codecs` is the mask of asset codecs the sender decodes (bit per ASSET_CODEC_*). A 32-byte HELLO
// (from before the field) reads as raw only; the build id is what refuses such an older build.
// `delay_pick` is the sender's choice of the room's input delay (HS_DELAY_*; only stream 0's counts: netplay.h) and
// `rtt_ms` its round trip to the room's relay (HS_RTT_NONE: unknown), from which every peer works out the same
// automatic delay (hs_agreed_delay). `drop_s` is the sender's choice of how many seconds the room waits for a player whose
// input stopped before it drops them (0: no choice, the driver's default; only stream 0's counts: hs_agreed_drop_s).
//
// ---- blob transfer (magic "SEAS" v4), a seated peer -> a spectator, reliable over an unreliable pipe ----
//   header: u32 magic u8 ver u8 type u8 src u8 dest  u64 blob_hash (the canonical blob's)
//   OFFER  u64 blob_len  u64 wire_len  u32 chunk_size  u32 nchunks  u8 codec
//   CHUNK  u32 idx  u16 len  data[len]            (len <= ASSET_CHUNK, 490: 512 B with the headers,
//                                                   the relay's payload limit)
//   ACK    u32 have_thru  u8 status  u8 epoch  u8 reason  u8 0  u8[480] sack
//          have_thru = wire chunks 0..have_thru-1 all held; sack bit i = chunk have_thru+i held;
//          epoch counts the receiver's restarts after a whole-blob failure (a wire form that doesn't
//          decode, or a bad hash); reason says why a REFUSED receiver won't take the offer
// Selective-repeat ARQ: a window of up to ASSET_SACK_BITS chunks in flight. A chunk is re-sent after
// an RTO that follows the measured round trip, or sooner once a chunk sent a reorder margin after it
// has been acked and a round trip has passed (RACK, RFC 8985, by time). Sending is paced by a token
// bucket (`burst` chunks a 60 Hz poll, refilled by elapsed time, so a caller that runs late and
// polls back to back doesn't dump its backlog at once), so a transfer can't flood the relay's
// shared 1024-datagram inbox. A receiver that already holds the blob (by
// its canonical id: an earlier transfer or the cached blob) answers the OFFER with "complete" at once.
//
#pragma once
#include "net.h"

typedef struct ContentId {
    u64 hash;
    u64 len;
} ContentId;

ContentId content_id(const u8 *data, size_t len);
static inline bool content_eq(ContentId a, ContentId b) { return a.hash == b.hash && a.len == b.len; }

// Which packet family a datagram payload belongs to (the protocol's, the handshake's, a transfer's).
#define HS_MAGIC 0x53484553u    // "SEHS"
#define ASSET_MAGIC 0x53414553u // "SEAS"
static inline bool hs_is_packet(const u8 *b, u32 n) { return n >= 4 && ss_r32(b) == HS_MAGIC; }
static inline bool asset_is_packet(const u8 *b, u32 n) { return n >= 4 && ss_r32(b) == ASSET_MAGIC; }

// ---- codecs: a transfer's wire form ----
// RAW is always there. DEFLATE (zlib) and ZSTD are there when the build found the library
// (SS_HAVE_ZLIB, SS_HAVE_ZSTD); the host picks the best codec every client's HELLO lists.
enum { ASSET_CODEC_RAW = 0, ASSET_CODEC_DEFLATE = 1, ASSET_CODEC_ZSTD = 2, ASSET_CODEC_COUNT };
#define ASSET_CODEC_BIT(c) ((u8)(1u << (c)))
// The largest canonical blob a receiver accepts by default (network input: an OFFER's length is
// never trusted beyond this), and the largest wire form it accepts for a blob of n bytes.
#define ASSET_MAX_BLOB ((u64)512 << 20)
static inline u64 asset_wire_bound(u8 codec, u64 n) { return codec == ASSET_CODEC_RAW ? n : n + n / 16 + 4096; }
u8 asset_codecs(void);        // the codecs this build decodes (and encodes)
u8 asset_codec_pick(u8 mask); // the preferred codec in mask (RAW if none other)
const char *asset_codec_name(u8 codec);
// Encode src into a heap buffer (*out, caller frees). level 0 = the codec's default for streams.
// False if the codec isn't built in or the encoder fails.
bool asset_encode(u8 codec, s32 level, const u8 *src, size_t n, u8 **out, size_t *outn);
// Decode into dst, which must come out exactly dstn bytes. False unless the input is one
// well-formed stream of the codec that decodes to exactly dstn bytes with nothing left over; never
// writes past dst + dstn.
bool asset_decode(u8 codec, const u8 *src, size_t n, u8 *dst, size_t dstn);

// ---- handshake ----

#define HS_SIZE_V1 32
#define HS_SIZE_V2 36   // (before drop_s)
#define HS_SIZE 37

typedef enum HsVerdict {
    HS_PENDING,
    HS_OK,
    HS_BUILD_MISMATCH,
    HS_CONTENT_MISMATCH, // a friend's import differs
} HsVerdict;

// Handshake.flags: what a peer has that the room's presentation depends on (the frontend's; the session only carries them)
#define HS_FLAG_NIGHT_PACK 0x01u   // the night pack (sm_path.h): without it on a peer the room stays at day (netplay.h "The night pack")
#define HS_DELAY_NONE 0       // delay_pick: no choice (not the host, or a test)
#define HS_DELAY_AUTO 0x40    // from the round trips
#define HS_DELAY_FIXED 0x80   // | frames (1..HS_DELAY_MAX)
#define HS_DELAY_MAX 8
#define HS_DELAY_AUTO_MAX 4   // the automatic delay's ceiling: beyond it rollback covers the rest
#define HS_RTT_NONE 0xFFFFu

typedef struct Handshake {
    s32 me;         // our (primary) stream
    u8 delay_pick;  // HS_DELAY_* (set before the first hs_poll)
    u16 rtt_ms;     // our round trip to the room's relay (HS_RTT_NONE)
    u8 drop_s;      // the room's drop timeout in seconds, our choice (0 none; only stream 0's counts)
    u8 flags;       // HS_FLAG_*: what this machine has (byte 6 of the HELLO; set before the first hs_poll)
    u8 peers_mask;  // the streams we must hear from (one per remote machine)
    u8 codecs;      // the asset codecs we decode (hs_init: asset_codecs(); a test may narrow it)
    u64 build_id;
    ContentId content; // our own import
    u8 heard;          // streams whose HELLO we hold
    u8 acked_us;       // streams whose HELLO showed our bit
    u64 next_ms;
    HsVerdict verdict;
    s32 bad_stream;    // who differed
    ContentId theirs[NET_MAX_STREAMS];
    u64 their_build[NET_MAX_STREAMS];
    u8 their_codecs[NET_MAX_STREAMS];
    u8 their_delay_pick[NET_MAX_STREAMS];
    u16 their_rtt[NET_MAX_STREAMS];
    u8 their_drop_s[NET_MAX_STREAMS];
    u8 their_flags[NET_MAX_STREAMS];
    void *user;
    void (*send)(void *user, s32 dest, const u8 *buf, u32 len);
} Handshake;

void hs_init(Handshake *h, s32 me, u8 peers_mask, u64 build_id, ContentId content);
void hs_recv(Handshake *h, const u8 *buf, u32 len);
void hs_poll(Handshake *h, u64 now_ms);
// Streams that left the room while the handshake was pending (`still`: the ones here now): no longer waited for, and done
// when everyone left was heard. A mismatch already found stands.
void hs_forget(Handshake *h, u8 still);
// Done when every peer has been heard and every peer has heard us, or on the first mismatch.
static inline bool hs_done(const Handshake *h) { return h->verdict != HS_PENDING; }
const char *hs_verdict_name(HsVerdict v);
// The codecs we and every peer heard so far decode (meaningful once the verdict is HS_OK).
u8 hs_common_codecs(const Handshake *h);
// The room's input delay once the verdict is HS_OK, the same on every peer: stream 0's fixed pick, or with its auto
// pick the frames that cover half the slowest link's round trip (the two slowest round trips to the relay, a link
// between two members being both legs), at least 1 and at most HS_DELAY_AUTO_MAX; `def` when stream 0 picked nothing
// or no round trip is known. *worst_ms: that link (HS_RTT_NONE: none), *automatic: the delay came from it.
s32 hs_agreed_delay(const Handshake *h, s32 def, u16 *worst_ms, bool *automatic);
// The room's drop timeout (seconds) once the verdict is HS_OK: stream 0's choice, 0 when it made none.
u8 hs_agreed_drop_s(const Handshake *h);
// The automatic delay for a link of `worst_ms` (hs_agreed_delay's rule; the room screen's estimate before the start).
s32 hs_auto_delay(u16 worst_ms);

// ---- transfer ----

#define ASSET_CHUNK 490          // 16 + 6 + 490 = 512, the relay's payload limit
#define ASSET_SACK_BITS 3840     // the largest window: 1.9 MB of chunks in flight (an ACK is 504 B)
#define ASSET_DEFAULT_WINDOW ASSET_SACK_BITS
#define ASSET_DEFAULT_BURST 48
#define ASSET_DEFAULT_RTO_MS 250 // until the first round-trip sample
#define ASSET_MIN_RTO_MS 80
#define ASSET_MAX_RTO_MS 2000

enum { ASSET_OFFER = 1, ASSET_CHUNK_MSG = 2, ASSET_ACK = 3 };
enum { ASSET_ST_RECEIVING = 0, ASSET_ST_COMPLETE = 1, ASSET_ST_BAD_HASH = 2, ASSET_ST_REFUSED = 3 };
// Why a receiver refused an offer (ACK.reason with ASSET_ST_REFUSED).
enum { ASSET_REFUSE_NONE = 0, ASSET_REFUSE_CODEC = 1, ASSET_REFUSE_SIZE = 2, ASSET_REFUSE_MEMORY = 3 };

typedef struct AssetTx {
    bool active, complete, failed;
    bool heard;                   // an ACK came
    u8 refused;                   // the receiver's ASSET_REFUSE_* when it refused the offer
    u32 base;                     // chunks 0..base-1 acked
    u8 sack[ASSET_SACK_BITS / 8]; // relative to base
    u32 slot_idx[ASSET_SACK_BITS];
    u64 slot_sent[ASSET_SACK_BITS]; // ms, 0 = never sent
    u8 slot_tries[ASSET_SACK_BITS];
    u64 next_offer_ms;
    u32 restarts;
    u8 epoch;
    u64 srtt, rttvar;             // ms, from chunks acked after a single send (0: no sample yet)
    u64 tokens, tokens_at;        // pacing: thousandths of a chunk the bucket held at tokens_at ms
    u64 st_chunks_sent, st_resends, st_rack, st_rtt_samples; // st_rack: re-sends RACK decided (the rest timed out)
} AssetTx;

typedef struct AssetSender {
    const u8 *data;  // the wire form
    ContentId id;    // the canonical blob's
    u64 wire_len;
    u8 codec;
    u32 nchunks;
    s32 me;
    u32 window;      // chunks in flight
    u32 burst;       // chunks a client per 1/60 s: the pacing bucket's size and rate
    AssetTx tx[NET_MAX_ADDRS]; // by address: seated streams and spectators (net.h)
    void *user;
    void (*send)(void *user, s32 dest, const u8 *buf, u32 len);
} AssetSender;

// A transfer of `wire` (wire_len bytes of `codec`) that decodes to the blob named `id`. The sender
// keeps pointing at `wire`, which must outlive the transfer.
void asset_sender_init_wire(AssetSender *s, s32 me, ContentId id, u8 codec, const u8 *wire, size_t wire_len);
void asset_sender_add(AssetSender *s, s32 dest_stream); // one per client machine
void asset_sender_recv(AssetSender *s, const u8 *buf, u32 len, u64 now_ms);
void asset_sender_poll(AssetSender *s, u64 now_ms);
bool asset_sender_done(const AssetSender *s); // every client complete (or failed)
// A client that failed (refused the offer, or kept failing the whole-blob check), or -1.
s32 asset_sender_failed(const AssetSender *s);
// The current retransmit timeout for a client, ms.
u64 asset_sender_rto(const AssetSender *s, s32 dest);

typedef struct AssetReceiver {
    s32 me;
    s32 src;          // the host stream, learned from the OFFER
    ContentId id;     // the canonical blob's
    u64 wire_len;
    u8 codec;
    u64 max_len;      // the largest blob accepted (asset_receiver_init: ASSET_MAX_BLOB)
    u32 chunk_size, nchunks;
    u8 *data;         // the canonical blob once complete, held in memory for the session
    u8 *wire;         // the wire form while receiving
    u8 *have;         // bitmap, nchunks bits
    u32 have_thru;
    u8 status;
    u8 epoch;
    u8 refused;       // ASSET_REFUSE_* once status is ASSET_ST_REFUSED
    bool offered;
    bool ack_due;
    bool from_lookup; // completed from the cached blob, without a transfer
    u64 next_ack_ms;
    u64 st_chunks_in, st_dups, st_restarts;
    void *user;
    void (*send)(void *user, s32 dest, const u8 *buf, u32 len);
} AssetReceiver;

// `cached` (may be NULL) is a blob this client already holds; an OFFER with its hash completes
// without a transfer.
void asset_receiver_init(AssetReceiver *r, s32 me, const u8 *cached, size_t cached_len);
void asset_receiver_recv(AssetReceiver *r, const u8 *buf, u32 len, u64 now_ms);
void asset_receiver_poll(AssetReceiver *r, u64 now_ms);
static inline bool asset_receiver_done(const AssetReceiver *r) { return r->status == ASSET_ST_COMPLETE; }
static inline bool asset_receiver_refused(const AssetReceiver *r) { return r->status == ASSET_ST_REFUSED; }
void asset_receiver_free(AssetReceiver *r);
