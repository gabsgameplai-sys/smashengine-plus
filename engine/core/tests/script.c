// core_script — the VM's execute flag (SOP_EXEC_AT / SOP_IF_EXEC), locals (SOP_IF_LOCAL /
// SOP_SET_LOCAL) and clock clear (SOP_CLOCK_CLEAR), run through script_step with a stub game module (no game data needed).
//
//   build/core_script
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"
#include "sm_entity.h"
#include "sm_sim.h"
#include "sm_world.h"

static int s_fail;
static int s_tick[16], s_now;

static void op(World *w, Entity *e, u32 sop, const u32 *args, u32 nargs)
{
    (void)w, (void)e, (void)args;
    if (nargs == 0 && sop < 16 && s_tick[sop] < 0) s_tick[sop] = s_now;   // marker op: record the tick
}

static void expect(const char *what, long got, long want)
{
    bool ok = got == want;
    if (!ok) s_fail++;
    printf("  %s  %-60s got %ld want %ld\n", ok ? "PASS" : "FAIL", what, got, want);
}

typedef struct Buf { u32 w[256]; u32 n; } Buf;
static u32 fb(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }
static void mark(Buf *b, u32 id) { b->w[b->n++] = SM_SCRIPT_HDR(SOP_GAME, 1), b->w[b->n++] = id; }
static void wait_abs(Buf *b, f32 f) { b->w[b->n++] = SM_SCRIPT_HDR(SOP_WAIT_ABS, 1), b->w[b->n++] = fb(f); }
static u32 if_exec(Buf *b, bool neg)
{
    b->w[b->n++] = SM_SCRIPT_HDR(SOP_IF_EXEC, neg ? 2 : 1);
    u32 t = b->n;
    b->w[b->n++] = 0;
    if (neg) b->w[b->n++] = 1;
    return t;
}
static u32 if_local(Buf *b, u32 slot, u32 test, u32 k)
{
    b->w[b->n++] = SM_SCRIPT_HDR(SOP_IF_LOCAL, 4), b->w[b->n++] = slot, b->w[b->n++] = test;
    u32 t = b->n;
    b->w[b->n++] = 0, b->w[b->n++] = k;
    return t;
}

static const Script *finish(Buf *b)
{
    b->w[b->n++] = SM_SCRIPT_HDR(SOP_END, 0);
    Script *s = calloc(1, sizeof *s);
    u32 *w = malloc(sizeof *w * b->n);
    memcpy(w, b->w, sizeof *w * b->n);
    s->name = "t", s->nwords = b->n, s->words = w;
    return s;
}

int main(void)
{
    // Ultimate's shape: frame(3) {guarded 1}; frame(5) execute(5) {guarded 2}; {!guarded 3};
    // frame(13) {guarded 4}. frame(N)/execute(N) are 0-based N - 1.
    Buf b = { 0 };
    wait_abs(&b, 2.0F);
    u32 t1 = if_exec(&b, false);
    mark(&b, 1);
    b.w[t1] = b.n;
    wait_abs(&b, 4.0F);
    b.w[b.n++] = SM_SCRIPT_HDR(SOP_EXEC_AT, 1), b.w[b.n++] = fb(4.0F);
    u32 t2 = if_exec(&b, false);
    mark(&b, 2);
    b.w[t2] = b.n;
    u32 t3 = if_exec(&b, true);
    mark(&b, 3);
    b.w[t3] = b.n;
    wait_abs(&b, 12.0F);
    u32 t4 = if_exec(&b, false);
    mark(&b, 4);
    b.w[t4] = b.n;
    const Script *sx = finish(&b);

    // Locals: local0 = 3, local1 = 2.5f; tests that hold mark 5, 7, 9; ones that fail skip 6, 8.
    Buf l = { 0 };
    l.w[l.n++] = SM_SCRIPT_HDR(SOP_SET_LOCAL, 2), l.w[l.n++] = 0, l.w[l.n++] = 3;
    l.w[l.n++] = SM_SCRIPT_HDR(SOP_SET_LOCAL, 2), l.w[l.n++] = 1, l.w[l.n++] = fb(2.5F);
    u32 k;
    k = if_local(&l, 0, SM_LTEST_EQ, 3), mark(&l, 5), l.w[k] = l.n;
    k = if_local(&l, 0, SM_LTEST_GT, 5), mark(&l, 6), l.w[k] = l.n;
    k = if_local(&l, 1, SM_LTEST_LT | SM_LTEST_F32, fb(3.0F)), mark(&l, 7), l.w[k] = l.n;
    k = if_local(&l, 2, SM_LTEST_TRUE, 0), mark(&l, 8), l.w[k] = l.n;               // local2 = 0
    k = if_local(&l, 2, SM_LTEST_TRUE | SM_LTEST_NOT, 0), mark(&l, 9), l.w[k] = l.n;
    const Script *sl = finish(&l);

    // Clock clear (Brawl's Frame Clear): the frame wait after it counts from the clear's animation frame.
    Buf c = { 0 };
    c.w[c.n++] = SM_SCRIPT_HDR(SOP_CLOCK_CLEAR, 0);
    wait_abs(&c, 4.0F);
    mark(&c, 10);
    const Script *sc = finish(&c);

    static GameModule mod;
    mod.name = "ultimate";
    mod.id = SM_GAME_ULTIMATE;
    mod.script_op = op;
    static MatchAssets as;
    match_assets_init(&as);
    match_assets_add_game(&as, &mod);
    ScriptId ix = match_assets_add_script(&as, sx), il = match_assets_add_script(&as, sl), ic = match_assets_add_script(&as, sc);
    static Sim sim;
    sim_init(&sim, &as, 0, 1);
    Entity e;
    memset(&e, 0, sizeof e);
    e.game = SM_GAME_ULTIMATE;
    ScriptThread th;

    // From frame 0: everything guarded runs on its frame, the negated guard never.
    memset(s_tick, -1, sizeof s_tick);
    script_start(&th, ix, 1.0F, 0.0F, false);
    for (s_now = 0; s_now < 20; s_now++) script_step(&sim.world, &e, &th, 1.0F, (f32)s_now);
    expect("played: frame(3) guard runs on frame 2", s_tick[1], 2);
    expect("played: after execute(5), frame 4", s_tick[2], 4);
    expect("played: !is_excute block skipped", s_tick[3], -1);
    expect("played: frame(13) guard, frame 12", s_tick[4], 12);

    // Entered at frame 8, fast-forwarding: the frame-3 guard is skipped; execute(5) (already
    // reached) turns execution back on, so the rest runs.
    memset(s_tick, -1, sizeof s_tick);
    script_start(&th, ix, 1.0F, 8.0F, true);
    expect("fast-forward: executes before execute(N)", script_executes(&th), 0);
    for (s_now = 0; s_now < 12; s_now++) script_step(&sim.world, &e, &th, 1.0F, 8.0F + (f32)s_now);
    expect("fast-forward: frame(3) guard skipped", s_tick[1], -1);
    expect("fast-forward: execute(5) reached, guard runs at entry", s_tick[2], 0);
    expect("fast-forward: !is_excute block skipped once executing", s_tick[3], -1);
    expect("fast-forward: frame(13) guard runs on frame 12 (tick 4)", s_tick[4], 4);
    expect("fast-forward: executes after execute(N)", script_executes(&th), 1);

    // Entered at frame 3.5, before execute(5)'s frame: guarded commands stay skipped until the
    // step that reaches frame(5) runs execute(5).
    ScriptThread t2x;
    script_start(&t2x, ix, 1.0F, 3.5F, true);
    memset(s_tick, -1, sizeof s_tick);
    s_now = 0;
    script_step(&sim.world, &e, &t2x, 1.0F, 3.5F);
    expect("fast-forward at 3.5: frame(3) guard skipped", s_tick[1], -1);
    expect("fast-forward at 3.5: still not executing", script_executes(&t2x), 0);
    s_now = 1;
    script_step(&sim.world, &e, &t2x, 1.0F, 4.5F);
    expect("fast-forward: next step passes frame(5), execute(5) turns it on", s_tick[2], 1);

    memset(s_tick, -1, sizeof s_tick);
    script_start(&th, il, 1.0F, 0.0F, false);
    s_now = 0;
    script_step(&sim.world, &e, &th, 1.0F, 0.0F);
    expect("local0 == 3", s_tick[5], 0);
    expect("local0 > 5 is false: skipped", s_tick[6], -1);
    expect("local1 < 3.0 (f32)", s_tick[7], 0);
    expect("local2 (0) is false: skipped", s_tick[8], -1);
    expect("!local2", s_tick[9], 0);
    script_set_local(&th, 99, 1);   // out of range: dropped, no write
    expect("thread locals", (long)th.local[0] + (long)(th.local[2] != 0), 3);

    // started on a step whose animation frame is 2 (a loop wrapped with an overshoot of 2): frame 4 comes at the animation's 6
    memset(s_tick, -1, sizeof s_tick);
    script_start(&th, ic, 1.0F, 0.0F, false);
    for (s_now = 0; s_now < 8; s_now++) script_step(&sim.world, &e, &th, 1.0F, 2.0F + (f32)s_now);
    expect("clock clear at frame 2: frame(4) at the animation's 6 (step 4)", s_tick[10], 4);

    printf("%s: %d failures\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
