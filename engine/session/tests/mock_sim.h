// mock_sim.h — a small deterministic simulation behind SessionSimIface, for the session tests.
//
// It stands where World will after M0. It is sensitive to every input bit (so a misprediction
// changes the state and a missed rollback shows up in the checksum), uses f32 math under
// -ffp-contract=off like the real sim, and carries a bulk region so snapshots aren't trivially
// small. Three deliberately broken variants are the negative controls every harness needs
// (FRONTEND §1.7):
//   MOCK_CORRUPT_INPUT  instance 1 flips a button in lane 0 from `corrupt_from` on, resims
//                       included: slosh's desync-insurance mutation, the shape of a real
//                       determinism bug the protocol can't see.
//   MOCK_NONDET         instance 1's step drifts from `corrupt_from` on: a sim that computes
//                       differently on one machine (the "deliberately desyncing sim").
//   MOCK_LEAKY          state that lives outside save()/load() (a `static` in a sim path, the
//                       thing FRONTEND §3.3 rule 1 forbids). Honest until a rollback happens,
//                       then peers that resimmed different amounts diverge.
#pragma once
#include "../session.h"

#define MOCK_BULK 2048

enum { MOCK_HONEST = 0, MOCK_CORRUPT_INPUT, MOCK_NONDET, MOCK_LEAKY };

typedef struct MockState {
    u64 tick;
    u32 rng;
    u32 hist;
    s32 pos[NET_MAX_STREAMS][2];
    s32 vel[NET_MAX_STREAMS][2];
    float fx[NET_MAX_STREAMS];
    u16 prev_buttons[NET_MAX_STREAMS];
    u32 param[4];   // set by commits (key 0..3 = value); each lane's y position moves by param[lane & 3] a tick
    u8 bulk[MOCK_BULK];
} MockState;

typedef struct MockSim {
    MockState st;
    s32 instance;
    s32 mode;
    u64 corrupt_from;
    u32 leak; // MOCK_LEAKY: mutable state the snapshot doesn't cover
} MockSim;

static inline void mock_init(MockSim *m, s32 instance, u32 seed) {
    memset(m, 0, sizeof(*m));
    m->instance = instance;
    m->st.rng = seed ? seed : 1u;
    for (s32 i = 0; i < NET_MAX_STREAMS; ++i) m->st.pos[i][0] = i * 1000;
}

static inline u32 mock_xs(u32 *s) {
    u32 x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}

static void mock_step(void *sim, const PadFrame *inputs, s32 n) {
    MockSim *m = (MockSim *)sim;
    MockState *s = &m->st;
    PadFrame in[NET_MAX_STREAMS];
    memcpy(in, inputs, sizeof(PadFrame) * (size_t)n);
    s->tick++;
    if (m->mode == MOCK_CORRUPT_INPUT && m->instance == 1 && s->tick >= m->corrupt_from) in[0].buttons ^= PAD_A;
    for (s32 l = 0; l < n; ++l) {
        const PadFrame *f = &in[l];
        u16 press = (u16)(f->buttons & ~s->prev_buttons[l]);
        s->vel[l][0] += f->sx;
        s->vel[l][1] += f->sy + (f->buttons & PAD_A ? 40 : 0) - (f->r >> 3);
        s->pos[l][1] += (s32)s->param[l & 3];
        s->vel[l][0] -= s->vel[l][0] / 8; // friction, integer
        s->vel[l][1] -= s->vel[l][1] / 8;
        s->pos[l][0] += s->vel[l][0] + f->cx;
        s->pos[l][1] += s->vel[l][1] + f->cy;
        s->fx[l] = s->fx[l] * 0.96875f + (float)f->sx * 0.125f - (float)f->l * 0.0625f;
        if (press & PAD_B) s->pos[l][0] ^= (s32)(mock_xs(&s->rng) & 0xff);
        s->bulk[(s->tick * 31u + (u64)l * 7u) % MOCK_BULK] ^= (u8)(f->buttons ^ (u16)f->sx);
        s->prev_buttons[l] = f->buttons;
        s->hist = (s->hist ^ (u32)(f->buttons | ((u32)(u8)f->sx << 16) | ((u32)(u8)f->cy << 24))) * 16777619u;
    }
    if (m->mode == MOCK_NONDET && m->instance == 1 && s->tick >= m->corrupt_from) s->pos[0][0] += 1;
    if (m->mode == MOCK_LEAKY) {
        m->leak++; // counts step() calls, including resims: differs by machine under rollback
        s->hist += m->leak & 1u;
    }
}

// A commit: key 0..3 sets param[key] to the value (owner unused). Anything else is ignored, as a sim's checker would.
static void mock_apply(void *sim, const SessionCommit *c, s32 n) {
    MockState *s = &((MockSim *)sim)->st;
    for (s32 i = 0; i < n; ++i)
        if (c[i].key < 4) s->param[c[i].key] = c[i].value;
}

static void mock_save(void *sim, void *buf) { memcpy(buf, &((MockSim *)sim)->st, sizeof(MockState)); }
static void mock_load(void *sim, const void *buf) { memcpy(&((MockSim *)sim)->st, buf, sizeof(MockState)); }

static const SessionSimIface mock_iface = {
    .state_size = sizeof(MockState),
    .save = mock_save,
    .load = mock_load,
    .step = mock_step,
    .checksum = NULL, // pointer-free, zero-initialized POD: the session's FNV over save() bytes is valid
    .apply_commits = mock_apply,
};

// Scripted input: deterministic per (stream, tick), and changing often enough that prediction
// keeps missing.
static inline PadFrame mock_script(s32 stream, u64 t) {
    PadFrame f;
    memset(&f, 0, sizeof(f));
    u64 k = t * 2654435761u + (u64)stream * 40503u;
    u64 phase = (t / (u64)(5 + stream * 3)) + (u64)stream;
    f.sx = (s8)((phase % 3 == 0) ? 90 : (phase % 3 == 1) ? -70 : 0);
    f.sy = (s8)((phase % 5 == 0) ? 60 : 0);
    f.cx = (s8)(((k >> 7) % 11 == 0) ? 127 : 0);
    f.buttons = (u16)((phase % 4 == 1 ? PAD_A : 0) | ((k >> 5) % 13 == 0 ? PAD_B : 0) | (phase % 7 == 3 ? PAD_R : 0));
    f.r = (u8)(phase % 7 == 3 ? 200 : 0);
    return f;
}
