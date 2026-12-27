// spectate.h — spectators and late joiners (FRONTEND §3.11): the netplay driver's half that serves
// spectators (every seated peer) and the half that is one (a machine that joined a room already
// playing). netplay.c calls these; they read and write the Netplay they are given.
//
// "SMSP" packets, beside the session's own (net.c knows nothing of them). All little-endian:
//   header   u32 magic 'SMSP'  u8 ver(1)  u8 kind  u8 from (address)  u8 to (address)
//   HELLO    spectator -> each stream   u64 build_id  u8 codecs  u8 flags(1: no content yet)  u16 0
//   INFO     seated -> spectator        u64 build_id  u64 seed  u64 confirmed  u8 lanes  u8 occupied
//                                       u8 0  u8 codecs  u8 leaving  u8 gone  u16 0  u64 content hash
//                                       u64 content len  8 x u64 gone tick
//   SNAPREQ  spectator -> its source    u32 nonce  u8 0
//   SNAPMETA source -> spectator        u32 nonce  u64 tick  u64 checksum  u64 blob hash  u64 blob len
//            (the blob follows as an asset transfer, assets.h "SEAS", to the spectator's address)
//   FEED     seated -> spectator/log    u8 lanes  u8 n  u16 0  u32 0  u64 first
//                                       n x lanes x PadFrame  u64 checksum of tick first + n - 1
//   CONTREQ  spectator -> seated        (nothing): the room's agreed content (normal mode), as a transfer:
//                                       u32 'SMCT'  MGAME_COUNT x u64 reference hashes  the agreed content table
//   GAPREQ   spectator -> seated        u64 first  u16 count
//   SEATREQ  spectator -> host          (nothing)
//   SEAT     host -> spectator          u8 lane (0xFF: the room is full)
// The relay's boundary (host, tick 0, for the log fallback): u64 0  u32 'SMBD'  then INFO's body.
#pragma once
#include "netplay.h"

#define SPEC_MAGIC 0x50534D53u   // "SMSP"
#define SPEC_BOUNDARY_MAGIC 0x44424D53u   // "SMBD"
#define SPEC_VER 4               // 4: a FEED's header has no reserved word (11 bytes, was 16); 3: PACKREQ, and the content blob names the room's param pack; 2: a FEED may carry commits (flag bit 0 of its third body byte)
#define SPEC_HDR 8
#define SPEC_FEED_EVERY 4        // confirmed ticks between FEEDs (and log records)
#define SPEC_FEED_COMMIT 14      // one commit in a FEED: u8 tick index, u8 lane, u32 key, u32 owner, u32 value
#define SPEC_FEED_MAX 16         // ticks a FEED carries at most (fewer when the lanes don't fit 512 B)
#define SPEC_DELAY 6             // a spectator's default distance behind its confirmed frontier
#define SPEC_FULL 0xFFu          // SEAT: no lane free

enum { SP_HELLO = 1, SP_INFO, SP_SNAPREQ, SP_SNAPMETA, SP_FEED, SP_GAPREQ, SP_SEATREQ, SP_SEAT, SP_UNUSED, SP_CONTREQ, SP_PACKREQ };

static inline bool spec_is_packet(const u8 *b, u32 n) { return n >= SPEC_HDR && ss_r32(b) == SPEC_MAGIC && b[4] == SPEC_VER; }

// --- both halves ---
bool spec_init(Netplay *np);            // allocate the rings (false: out of memory)
void spec_free(Netplay *np);
void spec_recv(Netplay *np, const u8 *buf, u32 len);
// An asset transfer packet ("SEAS") for a spectator transfer: to a spectator (its rx) or from one (an
// ACK to our transfer to it). False if it isn't one of ours (netplay.c's own transfers take it).
bool spec_asset_recv(Netplay *np, const u8 *buf, u32 len);

// --- seated ---
// A confirmed tick (the session's hook): kept for the feed; a seat that took effect is scheduled.
void spec_confirmed(Netplay *np, u64 tick, u64 sum, const PadFrame *in, s32 lanes);
// The commits stamped on a confirmed tick (a lab-mode edit): staged here, recorded by the spec_confirmed for the same tick,
// which the session calls right after. A FEED carries them beside the pads.
void spec_commits(Netplay *np, u64 tick, const SessionCommit *commits, s32 n);
// After each session frame: admissions due, the feed, INFOs, transfers, the log, the boundary.
void spec_serve(Netplay *np);
// The host's stream: a seat frame to stamp instead of the pad (true), once per grant.
bool spec_seat_frame(Netplay *np, PadFrame *f);
// The streams in the room now (net occupancy, not retired), for masks that used to be 0..streams-1.
u8 spec_room_mask(const Netplay *np);
// The session starts (start_session): the log's tick 0 boundary and the seat watch.
void spec_session_started(Netplay *np, u8 present);

// --- spectator ---
// JOINED as a listener: start watching (addr 0: a relay that can't route to it: the log only).
void spec_watch_begin(Netplay *np, u8 addr);
// One 60 Hz frame of a spectator: catch up, step confirmed ticks, ask for gaps and a seat.
SessionStep spec_watch_frame(Netplay *np);
// The relay's boundary and log records (the log fallback).
void spec_on_boundary(Netplay *np, const u8 *payload, u32 len);
void spec_on_log(Netplay *np, u32 idx, const u8 *payload, u32 len);
// A spectator just seated: its confirmed input into the new session until the peers' packets carry on.
void spec_player_catchup(Netplay *np);
