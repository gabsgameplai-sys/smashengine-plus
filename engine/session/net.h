// net.h — the rollback protocol (FRONTEND §1.1, §3.3). A port of slosh src/net.c.
//
// Peers exchange INPUTS ONLY and everyone simulates everything. This file is the whole protocol:
// per-stream input rings, sequencing, acks, prediction, the rollback-depth decision, the desync
// exchange and frame-advantage time sync. It has NO transport, no sim knowledge and no wall clock.
// session.c drives it; the tests drive the same session over an in-memory lossy channel, and the
// app drives it over UDP. Nothing here can tell which, which is what makes the tests proof.
//
// Decisions kept from slosh, and why (its header has the long form):
// - No NACKs. Every packet redundantly carries the sender's frames from the receiver's last ack
//   forward, capped at NET_SEND_WINDOW, and net_can_advance refuses to stamp a frame that would
//   fall outside the window, so any loss is healed by the next packet that arrives.
// - Rollback only on a real misprediction. `used` records what the sim consumed; an arriving frame
//   that matches it costs nothing.
// - Input delay is symmetric. Ticks 1..delay are neutral by convention and never sent; the input
//   stamped while simulating tick T is for T+delay.
// - Desync exchange: every packet carries the newest (tick, checksum) of a CONFIRMED tick. A
//   mismatch latches `desynced` and is never cleared.
// - A machine owns a SET of streams (the couch). Acks are per (peer stream, our stream), which is
//   why the header carries `dest`. Unoccupied streams are authoritative-neutral.
//
// Changed from slosh:
// - PadFrame (8 B, integers) replaces f32 input_frame. Prediction is a plain repeat of the last
//   confirmed frame, with no stick decay: integers compare exactly and repeat is what GGPO does.
// - Prediction depth is a runtime setting (default 8, FRONTEND §3.3), not a constant.
// - Frame-advantage time sync (slosh never built it): every packet carries the sender's sim tick
//   and its smoothed advantage over the destination. See net_sync_*.
// - New magic "SENP" and version 2 (version 1 had no commits): an smashengine packet and a slosh packet reject each other.
//
// Wire format (explicit little-endian):
//   u32 magic 'SENP'  u8 ver  u8 src  u8 dest  u8 nframes  u8 flags  u8 reserved(0)
//   s16 adv_q     sender's smoothed advantage over `dest`'s machine, 1/16 tick units
//   u64 latest    tick of the newest frame; frames cover latest-nframes+1..latest
//   u64 ack       highest contiguous tick the sender holds of the DESTINATION stream
//   u64 sim_tick  sender's current sim tick (time sync)
//   nframes x PadFrame (8 B)
//   flags&1: u64 ck_tick, u64 ck_sum
//   flags&2: u8 ncommits, then ncommits x { u8 back, u32 key, u32 owner, u32 value }   (13 B each)
//            a commit (a lab-mode parameter edit, research/ui/lab_commit_wire.md) belongs to tick latest - back, a tick
//            inside the frames' window; it travels with that tick's frame, so it is delivered when the frame is
// Largest packet: 36 + 16*8 + 16 + 1 + 16*13 = 389 B, under the relay's 512 B payload cap.
//
// `dest` duplicates the relay envelope's dest byte on purpose: the envelope is strippable (a direct
// datagram has none), so anything the protocol needs lives in its own header.
#pragma once
#include "pad.h"

#define NET_MAX_STREAMS 8 // = the relay's maxSlots; 8-player Smash is the ceiling
// A room's addresses (FRONTEND §3.11): 0..7 its streams, 8..15 its spectators (the relay's listener
// addresses, SpecBase + id). Streams carry input; an address outside them only receives the room's
// other traffic (the snapshot, the feed).
#define NET_SPEC_BASE NET_MAX_STREAMS
#define NET_MAX_SPECS 8
#define NET_MAX_ADDRS (NET_SPEC_BASE + NET_MAX_SPECS)
#define NET_RING 128      // input history per stream (power of two)
#define NET_SEND_WINDOW 16
#define NET_CK_RING 64
#define NET_MAX_PACKET 512 // payload budget under the relay (relay MaxPacket 524 - envelope 12)
#define NET_HDR_SIZE 36
#define NET_CK_SIZE 16
#define NET_PROTO_VER 2
#define NET_MAGIC 0x504E4553u // "SENP"
#define NET_FLAG_CK 1u
#define NET_FLAG_COMMIT 2u
#define NET_COMMIT_WIRE 13 // one commit record
#define NET_DEST_LISTENER 0xFFu // packet to a member that owns no stream (slosh RELAY §6.3a)

#define NET_DEFAULT_DELAY 2
#define NET_DEFAULT_MAX_PREDICT 8

// A commit: one opaque edit a stream stamps on a tick beside its pad (the session hands it to the sim before the tick's
// step). The protocol does not read `key`, `owner` or `value` (32 bits, the sim's own meaning); it only delivers them
// with the frame they were stamped on, and treats a commit that arrives for a tick already simulated without it as a
// misprediction, like a pad. `valid` is 0 for no commit, which a prediction always is.
typedef struct NetCommit {
    u32 valid;
    u32 key, owner, value;
} NetCommit;

static inline bool commit_eq(const NetCommit *a, const NetCommit *b) {
    if (!a->valid || !b->valid) return a->valid == b->valid;
    return a->key == b->key && a->owner == b->owner && a->value == b->value;
}

typedef struct NetState {
    s32 delay;
    s32 max_predict;

    bool local[NET_MAX_STREAMS]; // streams this machine stamps
    s32 local_primary;           // lowest local stream, -1 for a listener
    bool occupied[NET_MAX_STREAMS];

    // ring[s][t % NET_RING] is authoritative for t <= have_thru[s] (contiguous by construction).
    // used[] is what the sim actually consumed for a tick, authoritative or predicted.
    PadFrame ring[NET_MAX_STREAMS][NET_RING];
    u64 have_thru[NET_MAX_STREAMS];
    PadFrame used[NET_MAX_STREAMS][NET_RING];
    u64 used_thru[NET_MAX_STREAMS];
    // The commit stamped on each tick, beside ring[] (authoritative for t <= have_thru[s]) and beside used[] (what the
    // sim consumed: none for a predicted tick).
    NetCommit cring[NET_MAX_STREAMS][NET_RING];
    NetCommit cused[NET_MAX_STREAMS][NET_RING];

    // acked_thru[peer][ours]: what each peer stream has acked of each of our streams.
    u64 acked_thru[NET_MAX_STREAMS][NET_MAX_STREAMS];
    bool ack_assumed[NET_MAX_STREAMS][NET_MAX_STREAMS]; // placeholder from net_admit

    u64 resim_from; // earliest contradicted tick, SS_TICK_NONE if none

    // desync exchange
    u64 ck_tick[NET_CK_RING];
    u64 ck_sum[NET_CK_RING];
    u64 ck_noted_thru;
    u64 peer_ck_tick[NET_MAX_STREAMS]; // 0 = no pending claim
    u64 peer_ck_sum[NET_MAX_STREAMS];
    bool desynced; // latched, never cleared
    u64 desync_tick, desync_local, desync_remote;
    s32 desync_stream; // which peer stream reported the mismatching sum

    // time sync (1/16 tick fixed point). peer_tick is the newest sim tick a stream's machine has
    // reported; adv_local is our smoothed (tick - peer_tick); adv_remote is what that peer last
    // reported of its own advantage over us.
    u64 peer_tick[NET_MAX_STREAMS];
    bool peer_tick_known[NET_MAX_STREAMS];
    s32 adv_local[NET_MAX_STREAMS];
    s32 adv_remote[NET_MAX_STREAMS];

    // Retired streams (a player who left, FRONTEND §3.10): from gone_from[s] on, stream s is
    // authoritatively gone_frame[s] on every peer; 0 = not retired. Packets from it are ignored.
    u64 gone_from[NET_MAX_STREAMS];
    PadFrame gone_frame[NET_MAX_STREAMS];

    // stats
    u64 st_rollbacks, st_pred_miss, st_pred_ok;
    u64 st_pkt_in, st_pkt_out, st_frames_in, st_frames_dup;
    u64 st_bad_pkt, st_gap_drop, st_ck_ok;
    u64 st_admits, st_admit_late;
    u64 st_commits_in, st_commit_miss; // commits received, and those that arrived for an already simulated tick
} NetState;

// Streams 0..occupied_count-1 are occupied from tick 0; `local_stream` is this machine's.
void net_init(NetState *n, s32 occupied_count, s32 local_stream, s32 delay, s32 max_predict);
// A member that arrived after the session started: owns no stream, simulates from `at_tick`.
void net_init_listener(NetState *n, u8 occupied_mask, u64 at_tick, s32 delay, s32 max_predict);
// Claim another stream occupied from tick 0 (a second pad on the same machine).
void net_local_claim(NetState *n, s32 stream);
// Admit a stream at a scheduled future tick (slosh RELAY §6.3). Refuses a tick already simulated.
bool net_admit(NetState *n, s32 stream, u64 at_tick, bool mine);

// Retire an occupied remote stream from `from_tick` on: every tick >= from_tick reads `fill`,
// authoritatively. The caller (the room's leave agreement) must already hold the stream's input
// through from_tick - 1 (net_inject). A tick simulated on a guess that `fill` contradicts rolls back.
// Refused (false) for a local or unoccupied stream, a tick not after what this peer confirmed, or
// frames still missing below from_tick.
bool net_retire(NetState *n, s32 stream, u64 from_tick, const PadFrame *fill);
static inline bool net_retired(const NetState *n, s32 stream, u64 tick) {
    return n->gone_from[stream] && tick >= n->gone_from[stream];
}
// Frames of a remote stream learned out of band (another peer's copy, in a leave report): ticks
// first..first+count-1, taken exactly as if they had arrived in that stream's packets.
void net_inject(NetState *n, s32 stream, u64 first, const PadFrame *frames, u32 count);
// One such frame with the commit stamped on it (NULL: none), for a catch-up that holds the confirmed commits.
void net_inject_commit(NetState *n, s32 stream, u64 tick, const PadFrame *frame, const NetCommit *commit);

u64 net_next_local_tick(const NetState *n, s32 stream);
u64 net_confirmed(const NetState *n);
bool net_can_advance(const NetState *n, u64 sim_tick);
u64 net_local_input(NetState *n, s32 stream, const PadFrame *in);
// The same, stamping `commit` (NULL: none) on the tick beside the pad.
u64 net_local_input_commit(NetState *n, s32 stream, const PadFrame *in, const NetCommit *commit);
// The same, and the commit for the tick: the authoritative one when the tick is, else none.
bool net_input_commit_for(NetState *n, s32 stream, u64 tick, PadFrame *out, NetCommit *commit);
u64 net_take_resim(NetState *n);

void net_note_checksum(NetState *n, u64 tick, u64 sum);
static inline u64 net_ck_next(const NetState *n) { return n->ck_noted_thru + 1; }

// Build the packet carrying our stream `src` to stream `dest` (-1 = a listener: full window, no
// ack). Returns the byte count, 0 if cap is too small.
u32 net_make_packet(NetState *n, s32 src, s32 dest, u64 sim_tick, u8 *buf, u32 cap);
void net_recv_packet(NetState *n, const u8 *buf, u32 len);
static inline bool net_is_packet(const u8 *buf, u32 len) { return len >= 4 && ss_r32(buf) == NET_MAGIC; }

// ---- time sync ----
// Called once per frame with our current sim tick: folds (tick - peer_tick) into each peer's
// smoothed local advantage.
void net_sync_sample(NetState *n, u64 sim_tick);
// How far ahead of the slowest peer we run, in 1/16 ticks: max over peers of
// (adv_local - adv_remote) / 2. One-way latency appears in both terms and cancels.
s32 net_sync_ahead_q(const NetState *n);
