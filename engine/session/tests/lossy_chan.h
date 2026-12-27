// lossy_chan.h — slosh's in-memory channel (selftest.c netcode harness), for the session tests.
//
// One-way latency, jitter, loss and duplication; reordering falls out of jitter (a later packet can
// draw a smaller total delay). It stands exactly where a UDP socket or a DataChannel stands, and
// the protocol can't tell the difference.
#pragma once
#include <stdlib.h>

#include "../ss_base.h"

#define CHAN_CAP 4096
#define CHAN_PKT 600

typedef struct ChanPkt {
    u8 buf[CHAN_PKT];
    u32 len;
    u64 due; // iteration at which it becomes deliverable
    u8 dest; // machine index
    u8 live;
} ChanPkt;

typedef struct Chan {
    ChanPkt pkt[CHAN_CAP];
    u64 rng;
    s32 latency, jitter; // one-way delay: latency + rand[0..jitter]
    s32 loss_pct, dup_pct;
    u64 sent, dropped, delivered, overflow;
} Chan;

static inline u64 chan_rand(u64 *s) {
    u64 x = *s;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    return *s = x;
}

static void chan_push(Chan *c, u64 now, s32 dest, const u8 *buf, u32 len) {
    c->sent++;
    if ((s32)(chan_rand(&c->rng) % 100) < c->loss_pct) {
        c->dropped++;
        return;
    }
    s32 copies = (s32)(chan_rand(&c->rng) % 100) < c->dup_pct ? 2 : 1;
    for (s32 k = 0; k < copies; ++k) {
        u64 due = now + (u64)c->latency + (c->jitter > 0 ? chan_rand(&c->rng) % (u64)(c->jitter + 1) : 0);
        ChanPkt *slot = NULL;
        for (s32 i = 0; i < CHAN_CAP; ++i)
            if (!c->pkt[i].live) { slot = &c->pkt[i]; break; }
        if (!slot || len > CHAN_PKT) { // full: counted, and the runs assert it stayed 0
            c->overflow++;
            return;
        }
        memcpy(slot->buf, buf, len);
        slot->len = len;
        slot->due = due;
        slot->dest = (u8)dest;
        slot->live = 1;
    }
}

// Pull one due packet for `dest`, oldest-due first within the scan (order among equal-due packets
// is slot order, which is itself arbitrary: more reordering).
static bool chan_pull(Chan *c, u64 now, s32 dest, u8 *buf, u32 *len) {
    for (s32 i = 0; i < CHAN_CAP; ++i) {
        ChanPkt *p = &c->pkt[i];
        if (p->live && p->dest == (u8)dest && p->due <= now) {
            memcpy(buf, p->buf, p->len);
            *len = p->len;
            p->live = 0;
            c->delivered++;
            return true;
        }
    }
    return false;
}
