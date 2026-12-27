// prcpu.h — the pad router's CPU commands for an emulator probe (docs/PLAYTEST.md §2).
//
// A probe that drives the emulator's own CPU players (probes/dolphin's Melee probe; SSB64's and Brawl's can follow)
// subscribes to tools/padrouter as a PL_ROLE_EMU_CPU client (padlink.h): it says hello every PL_HELLO_EVERY_NS with
// its CPU lanes and those fighting (PlHello.bots, for the router's `status` and its log's "emu_cpus" events), and
// applies each new CPU command of the router's stream (the chord + B / X / Y / A, `padrouter bot`) to its lanes with
// the rule our app uses (pl_bot_apply). Its pads are ignored (the emulator reads them elsewhere: DSU for Dolphin).
// It also sees the router's place command (the chord + Start, `padrouter place`, our app's F8): prcpu_place_pending()
// is true once per command, and the probe then puts every fighter at its mark (docs/PLAYTEST.md "place"; the marks
// come on the probe's command line, `--marks "x,y,facing;..."`, resolved from data/playtest/marks.toml by emu_match.py).
// POSIX sockets, non-blocking, no threads: poll it from the emulator's frame or field callback.
#pragma once
#include "padlink.h"

typedef struct PrCpu {
    int fd;          // -1: closed
    u32 id;
    u8 cpu_lanes;    // the probe's CPU players (bit per lane, P1 = bit 0)
    u8 live;         // those fighting now
    u8 bot_seq;      // the newest command applied (or skipped: older than the subscription)
    u8 place_seq;    // the newest place command counted (or skipped: older than the subscription)
    u32 places;      // place commands not yet taken (prcpu_place_pending)
    u8 speed, paused;     // the router's speed state: the step (padlink.h PL_SPEED_STEPS) and whether paused (prcpu_speed)
    u8 step_seq;          // the newest step counter counted (or skipped: older than the subscription)
    u32 steps;            // steps not yet taken (prcpu_step_take)
    u8 flags;             // the newest datagram's flags (PL_F_*: the sound, prcpu_sound_off)
    bool have;       // heard the router since subscribing
    u64 heard_ns, next_hello_ns;
} PrCpu;

// Subscribe to the router's client port on 127.0.0.1 (0 = PL_CLIENT_PORT). False when no socket could be made.
bool prcpu_open(PrCpu *c, u16 port, u8 cpu_lanes, u8 live);
// Say hello when due and read every datagram waiting. True when `live` changed (a command reached a CPU lane).
bool prcpu_poll(PrCpu *c, u64 now_ns);
// True once per place command of the router since the last call (several in between count as one): the probe puts
// every fighter at its mark at its next game tick. The command that was already there at subscription is skipped.
bool prcpu_place_pending(PrCpu *c);
// The router's speed (docs/PLAYTEST.md "Speed, pause and step"): the step (0..3: 1x, 0.5x, 0.25x, 0.125x) and whether paused,
// as the newest datagram says. A router not heard for PL_CLIENT_TIMEOUT_NS (or never) reads as 1x, running: a probe never stays
// slow or paused for a router that is gone.
void prcpu_speed(const PrCpu *c, u64 now_ns, s32 *step, bool *paused);
// True once per step the router has asked for (while paused): the probe then lets one game tick run. None wait past a resume; at most PL_STEP_MAX wait.
bool prcpu_step_take(PrCpu *c);
// The router's sound state for the emulator's side (docs/PLAYTEST.md "Sound"; PL_F_SOUND_OFF): 1 muted, 0 heard, -1 no router
// heard for PL_CLIENT_TIMEOUT_NS (or never: the probe keeps its own start state then).
s32 prcpu_sound_off(const PrCpu *c, u64 now_ns);
// Report a change made outside the router (the probe's own start state, say): a hello at once.
void prcpu_set(PrCpu *c, u8 live);
void prcpu_close(PrCpu *c);
u64 prcpu_now_ns(void);   // CLOCK_MONOTONIC
