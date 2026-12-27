// replay.h — match recording and headless replay (slosh src/rec.c, FRONTEND §1.5, §3.4).
//
// What is recorded is INPUT, not state: the sim is deterministic, so the inputs replay to exactly
// the state that occurred. A checksum per tick rides along, so a divergence is reported at the tick
// it first appears rather than as a wrong-looking match later.
//
// RECORD AT CONFIRMATION, NEVER AT SIMULATION. Under rollback a tick is simulated several times and
// the early passes ran on guesses. The writer hangs off the session's confirmed hook, which is
// gapless, in order and final, so this file needs no rollback handling at all.
//
// TICK 0 IS RECONSTRUCTED, NOT REPLAYED. The header carries what rebuilds it (the match descriptor,
// the seed, the lane count) and the recorded tick-0 checksum verifies the rebuild before a single
// tick runs. A mismatch there means the content, the build or the descriptor differs, and says so,
// instead of surfacing as a mysterious tick-1 divergence. The header also carries the build id and
// the MatchAssets content hash (FRONTEND §3.4), so a replay against different game data is refused
// by name.
//
// File format v2 (explicit little-endian; v1, without commits, is still read):
//   char[8] "SMREPLAY"   u32 version   u32 lanes
//   u64 seed   u64 build_id   u64 assets_hash   u64 tick0_checksum
//   u64 start_tick           tick the state was rebuilt at (0, or a boundary for a late joiner)
//   u64 ticks                patched at close; 0 = never closed (a crash)
//   u32 desc_len   desc_len bytes of match descriptor (opaque here; MatchDesc lands with M0/M4)
//   records, one per tick from start_tick+1:
//     u64 checksum   u8 changed_mask   u8 commit_mask   one PadFrame (8 B) per lane whose frame changed,
//     then per lane in commit_mask: u32 key, u32 owner, u32 value (a commit stamped on that tick, net.h NetCommit)
//   (v1 has no commit_mask byte.)
// Idle input costs 10 bytes a tick.
#pragma once
#include <stdio.h>

#include "session.h"

#define REPLAY_VERSION 2u
#define REPLAY_VERSION_MIN 1u   // the oldest this reads
#define REPLAY_FIXED_HEADER 68 // through desc_len
#define REPLAY_MAX_DESC 65536

typedef struct ReplayHeader {
    u32 version;
    u32 lanes;
    u64 seed, build_id, assets_hash;
    u64 tick0_checksum;
    u64 start_tick;
    u64 ticks;
    u32 desc_len;
    const u8 *desc; // points into the parsed buffer (or the writer's copy)
} ReplayHeader;

// A writer appends to memory and, if given, to a file (flushed once a second of ticks so a crash
// loses at most that). It never touches the sim: a failure sets `failed` and goes quiet.
typedef struct ReplayWriter {
    u8 *data;
    size_t len, cap;
    FILE *file;
    bool failed;
    u64 next_tick;
    u64 ticks;
    u32 lanes;
    PadFrame prev[NET_MAX_STREAMS]; // delta baseline
    u64 pend_tick;                  // the tick the staged commits are for
    SessionCommit pend[NET_MAX_STREAMS];
    s32 npend;
} ReplayWriter;

bool replay_begin(ReplayWriter *w, const ReplayHeader *h, FILE *file);
// One confirmed tick, `lanes` wide. Ticks must arrive gapless and in order (the hook guarantees it).
void replay_tick(ReplayWriter *w, u64 tick, u64 checksum, const PadFrame *inputs, s32 lanes);
// Stage the commits stamped on `tick`; the replay_tick for that tick writes them. Call before replay_tick, once per tick.
void replay_commits(ReplayWriter *w, u64 tick, const SessionCommit *commits, s32 n);
// Patch the tick count into the header (memory, and the file if seekable).
void replay_end(ReplayWriter *w);
void replay_free(ReplayWriter *w);

bool replay_parse_header(const u8 *data, size_t n, ReplayHeader *h, size_t *body_off);

typedef enum ReplayStatus {
    REPLAY_OK,             // every checksum matched
    REPLAY_OK_UNCLOSED,    // the log was never closed (a crash); everything present matched
    REPLAY_BAD_HEADER,
    REPLAY_TICK0_MISMATCH, // the rebuild differs from the recording: content, build or descriptor
    REPLAY_DIVERGED,       // first_bad_tick names the tick
    REPLAY_TRUNCATED,      // header claims more ticks than the body holds
} ReplayStatus;

typedef struct ReplayResult {
    ReplayStatus status;
    u64 first_bad_tick;
    u64 ticks_replayed;
    u64 want, got; // checksums at the failure
} ReplayResult;

// Rebuild the sim at the header's start tick from the header (descriptor, seed, lanes).
typedef void (*ReplayRebuild)(void *user, const ReplayHeader *h, void *sim);

// Replay headless and unpaced, checking every tick. `scratch` is state_size bytes the caller owns
// (only used when the iface has no checksum()). The same loop is the catch-up engine.
ReplayResult replay_verify(const u8 *data, size_t n, const SessionSimIface *sim_if, void *sim, void *scratch,
                           ReplayRebuild rebuild, void *user);
const char *replay_status_name(ReplayStatus s);
