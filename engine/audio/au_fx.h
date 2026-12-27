// au_fx.h — the presentation's queue of cosmetic events under rollback (ARCHITECTURE §2.1 rule 3,
// FRONTEND §3.3). A port of slosh's src/fx.c, over the engine's SimEvent.
//
// A tick can be simulated many times: a sound that a predicted tick started must play once, and
// stop if a resimulation shows it never happened. The sim is deterministic, so a correct resim
// re-emits the same events with the same keys:
//   key = (session tick, entity, per-entity seq, kind)
// The session tick (monotonic across the session, fsession's st.tick), not the World's, which
// restarts every match.
//
// Lifecycle, driven by the session's step and load (FSessionPresent):
//   fx_step_begin(q, T)  before simulating session tick T;
//   fx_event(q, ev)      the Sim's event sink during that step (buffered);
//   fx_step_end(q, T)    after it: a key already known is confirmed again (no re-fire); a new key
//                        spawns an instance (on_spawn); any unconfirmed instance at or before T was
//                        a misprediction and is cancelled (on_cancel). Instances older than
//                        FX_LIFE ticks are dropped from the queue (their playback continues).
//   fx_rollback(q, T)    after a snapshot load whose next tick is T: instances at T or later lose
//                        their confirmation until a resim vouches for them again.
//   fx_finalize(q, C)    every frame, with the newest tick no rollback can reach any more (netplay:
//                        the confirmed tick; local play: the current one): instances at or before
//                        C become final (on_final, once). Stops wait for this (au_mix.h).
// Only events the owner wants (FxHooks.want) take a slot; the rest (effects, rumble) pass by.
// Presentation state only: never in a World, never hashed, no SDL (the tests drive it headless).
#pragma once
#include "sm_sim.h"

#define FX_MAX 512
#define FX_LIFE 24          // ticks an instance stays cancellable: > the session's prediction cap
#define FX_PENDING 256      // events buffered during one step

typedef struct FxInst {
    u8 alive, confirmed, final;
    u8 _pad;
    u64 tick;               // the session tick it was emitted on
    SimEvent ev;            // the event (ev.tick is the World's)
    u32 user;               // the owner's handle (a voice or instance id), 0 = none
} FxInst;

typedef struct FxHooks {
    void *user;
    bool (*want)(void *user, const SimEvent *ev);
    void (*on_spawn)(void *user, FxInst *fi);      // a new event (a predicted or a real tick)
    void (*on_cancel)(void *user, FxInst *fi);     // a resim didn't re-emit it
    void (*on_final)(void *user, FxInst *fi);      // no rollback can cancel it any more
    // Optional: whether a re-emitted event with the same key is the same event (NULL: kind, game and
    // every argument equal). A visual effect compares its identity only, so a resim that moves a
    // spark by a hair confirms it instead of restarting it.
    bool (*same)(void *user, const SimEvent *a, const SimEvent *b);
} FxHooks;

typedef struct FxQueue {
    FxInst inst[FX_MAX];
    SimEvent pending[FX_PENDING];
    u32 npending, dropped;
    u64 step_tick;
    bool in_step;
    FxHooks hooks;
    u64 spawned, cancelled, finals, confirmed_again;   // counters (tests, debug UI)
} FxQueue;

void fx_init(FxQueue *q, const FxHooks *hooks);
// Forget every instance without callbacks (a new session).
void fx_clear(FxQueue *q);
void fx_step_begin(FxQueue *q, u64 tick);
void fx_event(FxQueue *q, const SimEvent *ev);
void fx_step_end(FxQueue *q, u64 tick);
void fx_rollback(FxQueue *q, u64 next_tick);
void fx_finalize(FxQueue *q, u64 confirmed_tick);
// A SimEventSink that feeds fx_event (user = the FxQueue).
SimEventSink fx_sink(FxQueue *q);
