// playtest.h — a local session recorded and replayed, its markers, and the playtest HUD line (docs/PLAYTEST.md).
//
// `smdev verify` plays our app and the original game side by side through tools/padrouter. Our side's session is
// recorded (--record FILE: the netplay replay format, replay.h, with a local descriptor) so that whatever the
// playtest report points at can be played again exactly (--replay FILE [--replay-seek TICK]):
//   - what is recorded is the frame each tick stepped with (after the select screen's barrier answers), the
//     tick's checksum, the session's seed and the quick match's setup (fighters, costumes, stage);
//   - a replay rebuilds the session from those, checks tick 0's checksum, feeds the frames and checks every
//     tick's checksum (the first divergence is logged and shown); it waits for a match's assets where the
//     recording answered the loading barrier, so the replayed ticks are the recorded ones;
//   - an F2 rewind ends the recording (the ticks would no longer be one line), as does a second session.
// Markers (the router's pad combo, `padrouter mark`, or F9 here) are written next to the recording as
// "<n> <tick>" lines in FILE.markers, and shown on the HUD for two seconds, also when replayed.
#pragma once
#include <stdio.h>

#include "pad.h"
#include "replay.h"
#include "uidl.h"

#define PT_DESC_MAGIC "smashengine-local 1\n"
#define PT_MAX_MARKERS 256

typedef struct PtRecord {
    ReplayWriter w;
    FILE *f, *markers;
    bool on, stopped;
    char path[1024];
} PtRecord;

// Start recording at the session's start tick: `desc` is the quick match's setup (key=value lines after
// PT_DESC_MAGIC), `tick0` the session's checksum before its first step.
bool pt_record_begin(PtRecord *r, const char *path, u32 lanes, u64 seed, u64 tick0, u64 start_tick, const char *desc);
// A stepped tick (the session's tick after the step) and the frame it stepped with. A gap (a rewind) ends it.
void pt_record_tick(PtRecord *r, u64 tick, u64 checksum, const PadFrame *in, s32 lanes);
void pt_record_marker(PtRecord *r, u32 n, u64 tick);
void pt_record_end(PtRecord *r);

typedef struct PtReplay {
    u8 *data;
    size_t n, off, next_off;
    ReplayHeader h;
    PadFrame in[NET_MAX_STREAMS], next[NET_MAX_STREAMS];
    u64 next_sum;
    SessionCommit commits[NET_MAX_STREAMS];   // the next tick's committed parameters (replay.h v2), applied before its step
    s32 ncommits;
    u64 tick;          // the session tick the next record steps to
    u64 seek;          // --replay-seek: run unpaced up to here
    bool on, staged, ended, diverged;
    u64 diverged_at;
    u32 nmarkers;
    struct { u32 n; u64 tick; } markers[PT_MAX_MARKERS];
    // FILE.places (notes.h match.smrep.places): the place commands the recording's session ran, each applied after its tick
    u32 nplaces;
    struct { u64 tick; s32 port, facing; f32 x, y; } places[PT_MAX_MARKERS];
} PtReplay;

bool pt_replay_open(PtReplay *p, const char *path, char *err, size_t errlen);
// The value of `key` in the replay's descriptor (false if absent).
bool pt_replay_desc(const PtReplay *p, const char *key, char *out, size_t n);
// The next tick's frame (lanes wide) and its recorded checksum (its commits in p->commits); false at the end of the recording.
bool pt_replay_peek(PtReplay *p, PadFrame *in, s32 lanes, u64 *want);
// The peeked tick was stepped: check the session's checksum against the recording's (logs the first divergence).
void pt_replay_stepped(PtReplay *p, u64 tick, u64 got);
void pt_replay_free(PtReplay *p);

// The HUD line: the router's routing (prclient.h), the CPUs (--bots: each fighting or idle; a toggle shown big for
// two seconds, "P3 CPU ON"), the newest marker for two seconds, the replay's progress.
typedef struct PtHud {
    u32 marker_n;
    u64 marker_until_ns;
    u8 cpu_lanes, cpu_on, cpu_flash;   // the --bots lanes, those fighting, those just toggled (a bit per player)
    u64 cpu_until_ns;
    char note[48];                     // a short note for two seconds ("PLACED", "PLACE: NOT WHILE RECORDING")
    bool note_ok;                      // it went well (green), else amber
    u64 note_until_ns;
    char speed[16];                    // "0.25x" / "PAUSED" / "PAUSED 0.25x" while the speed is not 1x running (pt_hud_speed); else ""
    u64 step_until_ns;                 // a single step just ran: "STEP" beside it for a moment
    u32 step_n;                        // the steps run since the pause began (shown with STEP)
    char rot[2][96];                   // --rotate-list: the rotation's position and its three opponents, two small lines ("" off)
} PtHud;
// The rotation's lines (docs/PLAYTEST.md "Rotating the opponents"): `pos` the batch (1-based) of `nbatches`, `names` P2-P4's fighters.
void pt_hud_rotation(PtHud *h, s32 pos, s32 nbatches, const char *const names[3]);
// The speed badge (docs/PLAYTEST.md "Speed, pause and step"): `step` 0..3 and `paused` as the router says; `stepped` ticks were just run.
void pt_hud_speed(PtHud *h, s32 step, bool paused, u32 stepped, u64 now_ns);
void pt_hud_note(PtHud *h, const char *text, bool ok, u64 now_ns);
void pt_hud_marker(PtHud *h, u32 n, u64 now_ns);
void pt_hud_cpus(PtHud *h, u8 lanes, u8 on, u8 flash, u64 now_ns);
void pt_hud_draw(const PtHud *h, const PtReplay *rp, u64 tick, u64 now_ns, f32 x0, f32 y0, f32 x1, UiDrawList *dl);
