// sm_harness.h — the trace-run driver the game simulators (ssb64sim, meleesim) share, with the
// rollback tests of FRONTEND §3.3 / §3.8 M0. Test tooling: never part of a sim step.
//
// A run steps a Sim over ticks [first, ticks) and writes one trace record per tick. The game's
// harness supplies three hooks:
//   prepare(t)  put tick t's inputs and fed match flow into the World. It is called before every
//               step, resimulated ones included, so it must depend on t alone.
//   rewind(t)   rewind the harness's own feed state (oracle bookkeeping such as how many RNG
//               draws of a tick it has served) to the start of tick t. That state is outside
//               the World by design (it is the test's, not the game's).
//   write(t)    write tick t's trace record.
//
// Options (harness_arg parses them):
//   --rollback-fuzz N SEED  N rollbacks at ticks drawn from SEED: save, step 1..8 ticks ahead,
//                           restore, and carry on, so every speculated tick is simulated again.
//                           Each resimulated tick's checksum and trace record must equal the
//                           speculative run's, and the trace written is the plain run's.
//   --snapshot-test         after every tick: save, load into a second Sim at another address
//                           (its World pre-filled with garbage), compare checksums, and step
//                           it; the next tick's checksum must agree.
//   --snapshot-out FILE T   after tick T, write the snapshot and its checksum to FILE.
//   --snapshot-in FILE      start from a snapshot written by another process: check its checksum,
//                           and continue from the tick after it (the trace covers those ticks).
//   --measure               report snapshot sizes and step/save/load/checksum times (stderr).
//   --tiebreak MODE SEED    the tiebreak rule (sm_world.h): faithful (the default, what traces
//                           check) or random, its draws keyed by SEED.
//   --xg-loopback           send same-game fighter pairs through the cross-game hit boundary
//   --phases FILE           also write, per tick, the trace record as it stood at each stage boundary of the
//                           tick (sim_phase marks: begin, act:eN, act.status:eN, stage, move:eN, collide.env:eN,
//                           collide:eN, place:eN, grab, detect, resolve, late, end; N = the entity that ran the
//                           stage) as {"tick":T,"phase":"act:e2","rec":{...}} lines, a stage that changed nothing
//                           as {"tick","phase","same":true}. For tools/phasefind.py; off costs nothing.
//   --phases-range A B      only ticks A..B for --phases (the files get big)
//   --no-trips              MatchRules.no_trips: Brawl's random trips off
//   --wide PCT              MatchRules.wide: every skeleton stretched along x by PCT / 100 (101 .. 250; sm_wide.h), the neck and up carried along
//   --items N               MatchRules.items: the item switch on at frequency N (1 .. 5; Smash 4's item module)
//   --input-opts P<n>:LIST  port n's (1-based) sim-side input options (sm_inopts.h: "P1:buffer=3,hold=off"; repeatable,
//                           one port each). Bound to the Sim for the run (sim_set_input_opts). Every port's options
//                           pin the shipped game where the engine's default differs (sm_inopts_pin_recorded: Melee's
//                           UCF off, SSB64's classic N64 layout) unless the option is given here; the trace suites pass
//                           it only for the option scenarios (tests/melee/ucf/).
//   --world-feed FILE       after every tick of the plain run, append the World (sim_save's bytes) to FILE (a FIFO
//                           normally) as a sm_worldfeed.h record: the app draws exactly the states the trace
//                           records (tools/sidebyside.py, docs/porting/sidebyside.md). Capture only: the trace
//                           written is unchanged.
//                           (sm_xhit.h, MatchRules.xg_loopback): the trace written must be
//                           byte-identical to the plain run's.
// A failed check prints to stderr and makes harness_run return nonzero.
#pragma once
#include <stdio.h>

#include "sm_sim.h"

typedef struct HarnessHooks {
    void (*prepare)(Sim *s, long t, void *user);
    void (*rewind)(Sim *s, long t, void *user);
    void (*write)(const Sim *s, long t, FILE *out, void *user);
    void *user;
} HarnessHooks;

typedef struct HarnessOpts {
    u32 fuzz_n, fuzz_seed;
    bool snapshot_test;
    const char *snap_out;
    long snap_at;
    const char *snap_in;
    bool measure;
    u8 tiebreak;                     // SM_TIEBREAK_*; 0 = faithful
    u32 tiebreak_seed;
    bool xg_loopback;                // MatchRules.xg_loopback
    bool no_trips;                   // MatchRules.no_trips (--no-trips)
    u8 items;                        // MatchRules.items (--items N)
    u8 wide;                         // MatchRules.wide (--wide PCT)
    const char *phases_out;          // --phases
    long phases_from, phases_to;     // --phases-range (to = 0: all)
    const char *world_feed;          // --world-feed
    u8 input_opts_set;               // --input-opts: bit per port given
    SmInputOpts input_opts[SM_MAX_PORTS];
} HarnessOpts;

// If argv[*i] is a harness option, consume it (and its arguments) and return true.
bool harness_arg(HarnessOpts *o, int argc, char **argv, int *i);
// "P<n>:LIST" (n 1..SM_MAX_PORTS) into opts[n - 1] over what it holds, its bit into *set. 0, or -1 with err (sm_inopts_parse's).
int harness_parse_input_opts(const char *arg, SmInputOpts opts[SM_MAX_PORTS], u8 *set, char *err, size_t errlen);
#define HARNESS_USAGE "[--rollback-fuzz N SEED] [--snapshot-test] [--snapshot-out FILE TICK] [--snapshot-in FILE] [--measure] [--tiebreak faithful|random SEED] [--xg-loopback] [--no-trips] [--phases FILE [--phases-range A B]] [--world-feed FILE] [--input-opts P1:buffer=3,hold=off]"

// Run ticks [0, ticks) (or from after a --snapshot-in snapshot). Returns 0 if every check passed.
int harness_run(Sim *s, const HarnessHooks *h, const HarnessOpts *o, long ticks, FILE *out);

// Monotonic clock in nanoseconds (for measurements).
u64 harness_now_ns(void);
// Report sizes and save/load/checksum times for s's current state, plus the step times given.
void harness_report(const Sim *s, const char *label, u64 step_ns_total, u64 step_ns_max, long nsteps);
