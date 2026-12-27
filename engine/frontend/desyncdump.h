// desyncdump.h — what a peer writes when the session's desync exchange latches (net.h: a confirmed tick's
// checksum differs from a peer's), and the diff of two peers' dumps (smdesync, `smdev desync A B`).
// Headless; never sim code: it reads saved states after the fact.
//
// A dump holds the confirmed snapshots still in the session's ring nearest the latched tick (up to
// DESYNC_STATES, each the full FsState + World bytes fsession_save writes) and the latch itself. The two
// peers latch on their own clocks, a few ticks apart, so their dumps overlap in ticks rather than match:
// the diff compares the ticks both hold, earliest first.
//
// Parts. A state is cut into named parts (desync_parts): FsState's fields (fs.room, fs.menus, fs.desc, ...),
// World's (world.rng, world.stage, world.players[1], world.game_ext[2], ...) and each entity's
// (world.entities[3].kin, .sm, .fighter, .game_ext, ...), each from its field's offset to the next one's,
// so together they cover every byte. The diff names the first part that differs at the first differing
// tick, the byte offset in it and the values there; the .txt beside a dump lists each part's hash.
//
// File (little-endian): char[8] "SMDESYNC", u32 version, u32 nstates, u64 build_id, u64 latch tick,
// u64 our sum, u64 the peer's sum, s32 the peer's stream, s32 ours, char[16] room, u64 state size,
// u64 sizeof(FsState), then per state: u64 tick, u64 checksum, state-size bytes.
#pragma once
#include <stdio.h>

#include "sm_types.h"

#define DESYNC_VERSION 1u
#define DESYNC_STATES 8
#define DESYNC_PREFIX "desync_"

typedef struct DesyncInfo {
    u64 build_id, tick, local_sum, remote_sum;
    s32 stream, me;
    char room[16];
} DesyncInfo;

typedef struct DesyncDump {
    DesyncInfo info;
    u64 state_size, fs_size;
    s32 n;
    u64 tick[DESYNC_STATES], sum[DESYNC_STATES];
    u8 *state[DESYNC_STATES];
    u8 *blob;
} DesyncDump;

typedef struct DesyncPart {
    char name[48];
    u32 off, size;
} DesyncPart;

// This build's parts of a state of fsession_state_size() bytes. Returns the count (at most cap).
s32 desync_parts(DesyncPart *out, s32 cap);
#define DESYNC_MAX_PARTS 640

// Write the states (ascending ticks) and their part hashes: `path` and `path` with ".txt" for ".smds".
bool desync_dump_write(const char *path, const DesyncInfo *info, s32 n, const u64 *ticks, const u64 *sums, const u8 *const *states,
                       char *err, size_t errlen);
bool desync_dump_read(const char *path, DesyncDump *d, char *err, size_t errlen);
void desync_dump_free(DesyncDump *d);

// Compare two dumps, the report to `out` (may be NULL). Returns 0 when the ticks both hold are equal, 1 when
// they differ (`first` gets "tick T: part (+offset)"), 2 when they can't be compared (another build or state
// size, no tick in common).
s32 desync_diff(const DesyncDump *a, const DesyncDump *b, FILE *out, char *first, size_t firstlen);
