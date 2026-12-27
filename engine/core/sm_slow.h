// sm_slow.h — a fighter's own time scale: it runs at 1/mag of the match's speed for a number of ticks
// (Bayonetta's Witch Time on the attacker and on herself; Ultimate's slows are the same idea).
//
// The model (claim sm4sh.bayonetta.witch-time-slow): every tick still runs, but what advances by
// frames advances by the rate: the motion's frame, the motion scripts' clock, the energies' changes and
// the distance the energies move the fighter. A game's tick takes the tick's rate once (sm_slow_begin)
// and scales its steps with it; whole-frame counters advance when sm_slow_frame says a frame has passed.
// It holds no pointers; a game keeps it in its fighter state (it is part of the snapshot).
#pragma once
#include "sm_types.h"

typedef struct SmSlow {
    u8 mag;          // the divisor (8: 1/8); 0 or 1 = full speed
    u8 _pad[3];      // explicit padding: always zero (sm_entity.h)
    s32 left;        // ticks still slowed, this tick's included
    f32 now;         // this tick's rate (sm_slow_begin)
    f32 acc;         // the fraction of a frame passed (sm_slow_frame)
} SmSlow;

// Slow for `ticks` ticks from the next sm_slow_begin. A new slow replaces the one running.
static inline void sm_slow_set(SmSlow *s, u8 mag, s32 ticks)
{
    s->mag = mag;
    s->left = ticks > 0 ? ticks : 0;
}

static inline void sm_slow_clear(SmSlow *s)
{
    s->mag = 0;
    s->left = 0;
    s->now = 1.0F;
    s->acc = 0.0F;
}

// The tick's start: its rate (1/mag while slowed, else 1), and one tick of the slow used.
static inline f32 sm_slow_begin(SmSlow *s)
{
    if (s->left > 0 && s->mag > 1) {
        s->now = 1.0F / (f32)s->mag;   // (a power of two for 2, 4, 8: the steps sum exactly)
        s->left--;
    } else {
        s->now = 1.0F;
        s->left = 0;
        s->acc = 0.0F;
    }
    return s->now;
}

// The tick's rate as sm_slow_begin set it (1 for a state never begun).
static inline f32 sm_slow_rate(const SmSlow *s) { return s->now > 0.0F ? s->now : 1.0F; }

// Counts the tick's rate; true when a whole frame has passed (every tick at full speed, every mag-th slowed).
static inline bool sm_slow_frame(SmSlow *s)
{
    f32 r = sm_slow_rate(s);
    if (r >= 1.0F) return true;
    s->acc += r;
    if (s->acc >= 1.0F) {
        s->acc -= 1.0F;
        return true;
    }
    return false;
}
