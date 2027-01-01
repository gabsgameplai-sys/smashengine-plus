// session.h — the rollback session (FRONTEND §3.1, §3.3): the driver that owns the protocol state,
// the snapshot ring and the tick, over an abstract simulation.
//
// The session never sees engine/core. It drives anything that satisfies SessionSimIface, which is
// the contract M0 must make World fit (FRONTEND §3.8):
//
//   state_size  bytes of one snapshot. Fixed for the session.
//   save(sim, buf)      copy the complete mutable sim state into buf (state_size bytes). Everything
//                       that step() reads and writes must be in it: no statics, no heap state the
//                       copy misses (FRONTEND §3.3 rule 1). May be a memcpy of a POD.
//   load(sim, buf)      make the sim exactly the state save() wrote. After load(save(x)), step()
//                       must behave identically to x's step(), bit for bit.
//   step(sim, in, n)    advance one tick on n PadFrames, one per lane (lane i = stream i;
//                       unoccupied lanes get a zero frame). Pure function of (state, inputs): no
//                       I/O, no allocation, no wall clock, no reading of the ring (rules 2 and 4).
//   checksum(sim)       optional. A hash of the current state that is EQUAL ON EVERY MACHINE for
//                       equal states, so it must not cover pointer values (FRONTEND §2.2 #1). NULL
//                       means the session hashes the save() bytes with FNV-1a 64, which is only
//                       valid for a pointer-free, padding-zeroed state.
//
// The tick number lives in the session, not the sim; a sim that keeps its own tick counter is fine
// as long as it's inside the saved state.
//
// One frame, from the driver's side (slosh net.c's order, FRONTEND §3.1):
//   1. deliver every arrived packet with session_recv
//   2. session_frame(): resim if a prediction was contradicted; stamp local input; send to every
//      peer stream (ALWAYS, even when stalled: packets carry acks and the desync exchange); advance
//      one tick if allowed; walk newly confirmed ticks (checksum exchange, recorder hook).
#pragma once
#include "net.h"
#include "snap.h"

// One commit for a tick (net.h NetCommit), handed to the sim in lane order before the tick's step. The session does not
// read the three words; they are the sim's (a lab-mode parameter edit: key, owner, and an f32's bits).
typedef struct SessionCommit {
    s32 lane;
    u32 key, owner, value;
} SessionCommit;

typedef struct SessionSimIface {
    size_t state_size;
    void (*save)(void *sim, void *buf);
    void (*load)(void *sim, const void *buf);
    void (*step)(void *sim, const PadFrame *inputs, s32 ninputs);
    u64 (*checksum)(void *sim); // optional
    // optional. The commits stamped on the tick about to be simulated (n >= 1, lane order), called before step() on
    // every simulation of that tick, resims included, so a rollback that restores the snapshot replays them. A sim that
    // takes none leaves it NULL and the commits are dropped.
    void (*apply_commits)(void *sim, const SessionCommit *commits, s32 n);
    // optional. The checksum of a state save() wrote, from its bytes: it must equal checksum() of the sim it was saved
    // from. Given it, the session hashes a tick's snapshot once, when the tick is confirmed (or its sum otherwise asked
    // for), instead of after every simulation of it: a rollback's resimulated ticks are saved but not hashed.
    u64 (*checksum_state)(void *sim, const void *state);
} SessionSimIface;

typedef struct SessionConfig {
    s32 lanes;        // PadFrames per step (the sim's player count), 1..NET_MAX_STREAMS
    s32 streams;      // streams occupied from tick 0: 0..streams-1
    s32 local_stream; // this machine's first stream; -1 = a listener (see listener_*)
    s32 delay;        // input delay in ticks (default 2)
    s32 max_predict;  // rollback depth cap (default 8)
    u32 ring_slots;   // snapshot ring size (default 16), must exceed max_predict + 1
    // Frame-advantage time sync (FRONTEND §3.3). When this peer runs ahead of its slowest peer by
    // more than sync_threshold_q (1/16 ticks), it holds one frame, at most once per sync_interval
    // ticks. Defaults: on, 16 (one frame), 60.
    bool time_sync;
    s32 sync_threshold_q;
    s32 sync_interval;
    // A late joiner (listener): owns no stream, starts at listener_tick with this occupancy mask.
    u8 listener_mask;
    u64 listener_tick;
    // Emit a packet addressed to NO stream (dest -1) per local stream every this many new frames;
    // 0 = off. Under the relay it becomes a retained LOG record a late joiner replays (slosh
    // NET_LOG_EVERY = 4); in-process it reaches members that own no stream yet.
    s32 listener_every;
} SessionConfig;

typedef struct SessionHooks {
    void *user;
    // Send one protocol packet from our stream `src` to peer stream `dest` (-1 = listener). The
    // transport maps a stream to a destination (relay envelope dest, or a direct address).
    void (*send)(void *user, s32 src, s32 dest, const u8 *buf, u32 len);
    // A tick became confirmed: final, gapless, in order. `inputs` is what the sim consumed for it
    // (lanes wide), which at confirmation is the authoritative input. The recorder hangs here.
    void (*confirmed)(void *user, u64 tick, u64 checksum, const PadFrame *inputs, s32 lanes);
    // optional. The commits stamped on a confirmed tick (n >= 1, lane order), called just before `confirmed` for that tick
    // and not at all for a tick with none. At confirmation they are the authoritative ones. The recorder hangs here too.
    void (*confirmed_commits)(void *user, u64 tick, const SessionCommit *commits, s32 n);
} SessionHooks;

typedef enum SessionStep {
    SESSION_ADVANCED, // simulated one new tick
    SESSION_STALLED,  // the protocol refused (prediction cap or send window)
    SESSION_HELD,     // time sync spent this frame letting a slower peer catch up
    SESSION_IDLE,     // the driver didn't ask to advance
} SessionStep;

typedef struct Session {
    SessionConfig cfg;
    const SessionSimIface *sim_if;
    void *sim;
    SessionHooks hooks;
    NetState net;
    SnapRing ring;
    u64 tick;
    u64 tick0_sum;
    u64 last_hold_tick;
    u8 *scratch; // pkt buffer
    u64 log_thru[NET_MAX_STREAMS]; // listener_every's clock (have_thru never regresses)
    NetCommit pending;             // a local commit waiting for the next stamped tick (session_commit)

    // stats (the tests assert on these; the net panel shows them)
    u64 st_frames, st_advanced, st_stalls, st_holds;
    u64 st_resim_ticks, st_max_depth;
    u64 st_restore_fail, st_note_stuck, st_used_stale;
} Session;

void session_config_defaults(SessionConfig *c);
// The sim must already be at tick 0 (built from the match descriptor); it's snapshotted here.
Session *session_create(const SessionConfig *cfg, const SessionSimIface *sim_if, void *sim, const SessionHooks *hooks);
void session_destroy(Session *s);

// Deliver one received protocol packet (the caller routed it here by net_is_packet).
void session_recv(Session *s, const u8 *buf, u32 len);
// Queue one commit from this machine's primary stream: it is stamped on the next tick that stream stamps (the same input
// delay as its pad), applied by this machine when it simulates that tick and by every peer when the frame arrives. One may
// wait at a time: false (nothing queued) when one already does, or when this machine has no stream; the driver retries.
bool session_commit(Session *s, u32 key, u32 owner, u32 value);
// One frame. `local` is indexed by stream and read only for this machine's streams.
SessionStep session_frame(Session *s, const PadFrame local[NET_MAX_STREAMS], bool want_advance);

// Admit a stream at a tick the room agreed on (slosh RELAY §6.3); `mine` if our pad claimed it.
bool session_admit(Session *s, s32 stream, u64 at_tick, bool mine);
// Claim another stream occupied from tick 0 for this machine (a second pad on the couch).
static inline void session_local_claim(Session *s, s32 stream) { net_local_claim(&s->net, stream); }

static inline bool session_desynced(const Session *s) { return s->net.desynced; }
static inline u64 session_confirmed(const Session *s) { return s->net.ck_noted_thru; }
// Our advantage over the slowest peer, in ticks (time sync's input; the net panel's "frames ahead").
static inline float session_frames_ahead(const Session *s) { return (float)net_sync_ahead_q(&s->net) / 16.0f; }
// The session's checksum rule, for anyone outside it (replay, catch-up): the iface's checksum(),
// else FNV-1a 64 over save() into `scratch` (state_size bytes).
u64 session_sim_checksum(const SessionSimIface *sim_if, void *sim, void *scratch);
// Copy the confirmed snapshot of `tick` out of the ring (tests; the F2 rewind). False if evicted.
bool session_snapshot(const Session *s, u64 tick, void *out);
