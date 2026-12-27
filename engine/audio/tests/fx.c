// audio_fx — the rollback event queue (au_fx.h) on a toy deterministic "sim": each tick emits one
// event per set input bit (the sound a button would start), keyed as the engine keys them.
//   1. plain run: every event spawns once, nothing is cancelled;
//   2. a mispredicted input: the predicted tick emitted a sound, the rollback's resim doesn't:
//      it is cancelled exactly once, and never spawned again;
//   3. negative control: a rollback whose resim re-emits the same events re-confirms them, with no
//      second spawn and no cancel;
//   4. a changed payload under the same key cancels the old event and spawns the new;
//   5. finality: fx_finalize reports each event once, only for ticks at or before the confirmed
//      tick; a resim can still cancel a non-final event;
//   6. the queue's `want` filter keeps unwanted kinds out.
#include <stdio.h>
#include <string.h>

#include "au_fx.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Counts { int spawn[64], cancel[64], final[64]; } Counts;
static Counts s_c;

static bool want(void *u, const SimEvent *ev) { (void)u; return ev->kind != 99; }
static void on_spawn(void *u, FxInst *fi) { (void)u; s_c.spawn[fi->tick]++; }
static void on_cancel(void *u, FxInst *fi) { (void)u; s_c.cancel[fi->tick]++; }
static void on_final(void *u, FxInst *fi) { (void)u; s_c.final[fi->tick]++; }

// The toy sim: state = the tick; step(input) emits, for entity 0, a "sound" per set bit of the
// input (kind 1, arg = bit), and always one kind-99 event (an effect the audio doesn't want).
static void step(FxQueue *q, u64 tick, u32 input, u32 payload)
{
    fx_step_begin(q, tick);
    u32 seq = 0;
    for (u32 b = 0; b < 4; b++) {
        if (!(input & (1u << b))) continue;
        SimEvent ev = { (u32)tick, 0, seq++, 2, 1, 2, { b, payload } };
        fx_event(q, &ev);
    }
    SimEvent fx = { (u32)tick, 0, seq++, 2, 99, 0, { 0 } };
    fx_event(q, &fx);
    fx_step_end(q, tick);
}

int main(void)
{
    static FxQueue q;
    FxHooks h = { NULL, want, on_spawn, on_cancel, on_final, NULL };
    fx_init(&q, &h);
    u32 inputs[32] = { 0 };
    inputs[3] = 1;
    inputs[5] = 2;
    inputs[9] = 1 | 4;
    // 1. plain run to tick 12
    for (u64 t = 0; t <= 12; t++) step(&q, t, inputs[t], 0);
    CHECK(q.spawned == 4, "spawned %llu", (unsigned long long)q.spawned);
    CHECK(q.cancelled == 0, "cancelled %llu", (unsigned long long)q.cancelled);
    // 2. tick 13 is predicted with button 0 held (the sound plays), but the real input had none:
    //    restore to 13 and resimulate 13..15 with the truth
    step(&q, 13, 1, 0);
    step(&q, 14, 0, 0);
    CHECK(s_c.spawn[13] == 1, "predicted sound spawned once: %d", s_c.spawn[13]);
    fx_rollback(&q, 13);
    step(&q, 13, 0, 0);
    CHECK(s_c.cancel[13] == 1, "mispredicted sound cancelled once: %d", s_c.cancel[13]);
    step(&q, 14, 0, 0);
    step(&q, 15, 0, 0);
    CHECK(s_c.spawn[13] == 1 && s_c.cancel[13] == 1, "no respawn, no second cancel");
    // 3. negative control: tick 16 predicted with button 1, and the truth agrees: a rollback to 16
    //    (another peer's input was late) re-emits it: confirmed, not spawned again, not cancelled
    step(&q, 16, 2, 0);
    step(&q, 17, 0, 0);
    fx_rollback(&q, 16);
    step(&q, 16, 2, 0);
    step(&q, 17, 0, 0);
    CHECK(s_c.spawn[16] == 1, "the confirmed sound played exactly once: %d", s_c.spawn[16]);
    CHECK(s_c.cancel[16] == 0, "and was never cancelled: %d", s_c.cancel[16]);
    CHECK(q.confirmed_again >= 1, "re-confirmed by the resim");
    // 4. same key, other payload (a different pick): the old is cancelled, the new spawns
    step(&q, 18, 1, 7);
    fx_rollback(&q, 18);
    step(&q, 18, 1, 8);
    CHECK(s_c.spawn[18] == 2 && s_c.cancel[18] == 1, "payload change: spawn %d cancel %d", s_c.spawn[18], s_c.cancel[18]);
    // 5. finality: confirm through 16; 18 is not final yet, and a resim can still cancel it
    fx_finalize(&q, 16);
    CHECK(s_c.final[16] == 1 && s_c.final[18] == 0, "final 16: %d, 18: %d", s_c.final[16], s_c.final[18]);
    CHECK(s_c.final[13] == 0, "a cancelled event never becomes final");
    fx_finalize(&q, 16);
    CHECK(s_c.final[16] == 1, "finalized once");
    fx_rollback(&q, 18);
    step(&q, 18, 0, 0);
    CHECK(s_c.cancel[18] == 2, "the non-final one cancelled: %d", s_c.cancel[18]);
    fx_finalize(&q, 30);
    CHECK(s_c.final[18] == 0, "nothing left at 18");
    // 6. the unwanted kind never took a slot: spawns count only kind-1 events
    u64 expect = 4 + 1 + 1 + 2;   // plain run, tick 13, tick 16, tick 18 twice
    CHECK(q.spawned == expect, "spawned %llu, expected %llu", (unsigned long long)q.spawned, (unsigned long long)expect);
    // Expiry: an instance older than FX_LIFE leaves the queue (as final) and can't be cancelled
    step(&q, 40, 1, 0);
    for (u64 t = 41; t <= 40 + FX_LIFE; t++) step(&q, t, 0, 0);
    CHECK(s_c.final[40] == 1, "expired as final: %d", s_c.final[40]);
    if (s_fail) {
        printf("audio_fx: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_fx: ok (spawned %llu, cancelled %llu, finals %llu)\n", (unsigned long long)q.spawned,
           (unsigned long long)q.cancelled, (unsigned long long)q.finals);
    return 0;
}
