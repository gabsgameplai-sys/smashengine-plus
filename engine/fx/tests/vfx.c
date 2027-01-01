// The visual effects layer under rollback (engine/fx/vfx.h): what a predicted tick's effect does when
// a resimulation repeats it, drops it or changes it; the display clock; the late spawn's age. Then
// Melee's adapter (melee_vfx.h) headless on the disc's banks (skipped without the disc): a hit spark
// makes particles, a cancel fades them away, a confirmation doesn't restart them.
#include "sm_imagepath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_game.h"
#include "melee_vfx.h"
#include "vfx.h"

static int s_fail;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            s_fail++;                                                             \
        }                                                                         \
    } while (0)

// --- a recording adapter --------------------------------------------------------------------------

typedef struct Rec {
    u32 spawns, cancels, finals, steps;
    u32 last_age;
    u32 live[64];   // per spawn id: 1 alive, 2 cancelled
    u32 next;
} Rec;

static bool r_want(void *self, const SimEvent *ev) { (void)self; return ev->kind == 7; }
// identity: args[0]; args[1] is a position that may move by a hair between runs
static bool r_same(void *self, const SimEvent *a, const SimEvent *b) { (void)self; return a->kind == b->kind && a->args[0] == b->args[0]; }
static void r_spawn(void *self, FxInst *fi, const World *w, u32 age)
{
    (void)w;
    Rec *r = self;
    r->spawns++;
    r->last_age = age;
    fi->user = ++r->next;
    if (fi->user < 64) r->live[fi->user] = 1;
}
static void r_cancel(void *self, FxInst *fi)
{
    Rec *r = self;
    r->cancels++;
    if (fi->user < 64) r->live[fi->user] = 2;
}
static void r_final(void *self, FxInst *fi) { (void)fi; ((Rec *)self)->finals++; }
static void r_step(void *self, const World *w) { (void)w; ((Rec *)self)->steps++; }

static SimEvent ev(u32 tick, s32 entity, u32 seq, u32 id, u32 pos)
{
    SimEvent e;
    memset(&e, 0, sizeof e);
    e.tick = tick, e.entity = entity, e.seq = seq, e.game = SM_GAME_MELEE, e.kind = 7, e.nargs = 2;
    e.args[0] = id, e.args[1] = pos;
    return e;
}

// One session tick: begin, the events, end.
static void tick(Vfx *v, u64 t, const SimEvent *evs, u32 n)
{
    vfx_step_begin(v, t);
    for (u32 i = 0; i < n; i++) vfx_event(v, &evs[i]);
    vfx_step_end(v, t);
}

static void test_queue(void)
{
    Vfx v;
    vfx_init(&v);
    Rec r;
    memset(&r, 0, sizeof r);
    VfxGame g;
    memset(&g, 0, sizeof g);
    g.self = &r, g.want = r_want, g.same = r_same, g.spawn = r_spawn, g.cancel = r_cancel, g.final = r_final, g.step = r_step;
    vfx_set_game(&v, SM_GAME_MELEE, &g);

    // ticks 0..9 predicted: an effect on tick 5, another on 7
    for (u64 t = 0; t < 10; t++) {
        SimEvent e[1];
        u32 n = 0;
        if (t == 5) e[n++] = ev(5, 0, 0, 100, 1);
        if (t == 7) e[n++] = ev(7, 1, 0, 200, 1);
        tick(&v, t, e, n);
        vfx_frame(&v, t + 1, 0, NULL);
    }
    CHECK(r.spawns == 2);
    CHECK(r.steps == 10);   // one display step per tick shown
    CHECK(r.last_age == 0); // in play a new effect has no catch-up

    // rollback to 4: the resimulation repeats tick 5's effect (moved a hair) but not tick 7's
    vfx_loaded(&v, 4);
    for (u64 t = 4; t < 10; t++) {
        SimEvent e[1];
        u32 n = 0;
        if (t == 5) e[n++] = ev(5, 0, 0, 100, 2);
        tick(&v, t, e, n);
    }
    CHECK(r.spawns == 2);               // no restart of the confirmed one
    CHECK(r.cancels == 1);              // the dropped one cancelled
    CHECK(r.live[1] == 1 && r.live[2] == 2);
    CHECK(v.q.confirmed_again == 1);
    CHECK(r.steps == 10);               // a resimulation never steps effects

    // rollback to 8: the resimulation finds a new effect on tick 8 (a late hit): spawned with its age
    vfx_loaded(&v, 8);
    for (u64 t = 8; t < 10; t++) {
        SimEvent e[1];
        u32 n = 0;
        if (t == 8) e[n++] = ev(8, 1, 0, 300, 1);
        tick(&v, t, e, n);
    }
    CHECK(r.spawns == 3);
    CHECK(r.last_age == 2);             // ticks 8 and 9 were shown without it

    // rollback to 8 again: tick 8's key now carries another effect: the old one goes, the new one comes
    vfx_loaded(&v, 8);
    for (u64 t = 8; t < 10; t++) {
        SimEvent e[1];
        u32 n = 0;
        if (t == 8) e[n++] = ev(8, 1, 0, 301, 1);
        tick(&v, t, e, n);
    }
    CHECK(r.spawns == 4 && r.cancels == 2);

    // the display clock: a gap steps at most VFX_MAX_CATCHUP, a rewind never steps back
    u32 s0 = r.steps;
    vfx_frame(&v, 100, 0, NULL);
    CHECK(r.steps == s0 + VFX_MAX_CATCHUP);
    vfx_frame(&v, 50, 0, NULL);
    CHECK(r.steps == s0 + VFX_MAX_CATCHUP);
    vfx_frame(&v, 51, 0, NULL);
    CHECK(r.steps == s0 + VFX_MAX_CATCHUP + 1);

    // finalization: every instance up to the confirmed tick, once
    vfx_frame(&v, 51, 20, NULL);
    CHECK(r.finals >= 2);
    VfxStats st = vfx_stats(&v);
    CHECK(st.spawned == 4 && st.cancelled == 2);
    vfx_free(&v);
    printf("vfx queue: %u spawns, %u cancels, %u finals, %u steps\n", r.spawns, r.cancels, r.finals, r.steps);
}

// --- Melee's adapter on the disc's banks ------------------------------------------------------------

static void test_melee(const char *iso)
{
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP melee adapter: %s\n", err);
        return;
    }
    MeleeVfxSetup st;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    st.fighter_kinds[0] = 1;   // Fox
    st.nfighters = 1;
    st.stage = "last";
    MeleeVfx *m = melee_vfx_create(&st, NULL);   // no GPU: particles simulate, nothing uploads
    CHECK(m != NULL);
    if (!m) return;
    Vfx v;
    vfx_init(&v);
    VfxGame g = melee_vfx_game(m);
    vfx_set_game(&v, SM_GAME_MELEE, &g);
    MptSystem *ps = melee_vfx_particles(m);

    // a normal hit spark at a world position, predicted on tick 10
    SimEvent spark;
    memset(&spark, 0, sizeof spark);
    spark.tick = 10, spark.entity = 1, spark.seq = 0, spark.game = SM_GAME_MELEE, spark.kind = MELEE_EV_HIT_SPARK, spark.nargs = 8;
    f32 pos[3] = { 10.0F, 5.0F, 0.0F }, dmg = 4.0F, facing = -1.0F;
    spark.args[0] = 0;   // normal
    spark.args[1] = 1;   // severity 1
    memcpy(&spark.args[2], pos, 12);
    memcpy(&spark.args[5], &dmg, 4);
    memcpy(&spark.args[6], &facing, 4);
    spark.args[7] = 0;
    for (u64 t = 0; t < 12; t++) {
        tick(&v, t, t == 10 ? &spark : NULL, t == 10);
        vfx_frame(&v, t + 1, 0, NULL);
    }
    u32 n_after = ps->nptcl + ps->ngen;
    CHECK(n_after > 0);
    // a resimulation repeats it: nothing restarts (the particle count carries on falling or rising
    // by the particles' own lives, no new burst)
    MeleeVfxStats s0 = melee_vfx_stats(m);
    vfx_loaded(&v, 9);
    for (u64 t = 9; t < 12; t++) tick(&v, t, t == 10 ? &spark : NULL, t == 10);
    MeleeVfxStats s1 = melee_vfx_stats(m);
    CHECK(s1.spawned == s0.spawned);
    // one that doesn't: the spark is cancelled, its particles fade out within a few frames
    vfx_loaded(&v, 9);
    for (u64 t = 9; t < 12; t++) tick(&v, t, NULL, 0);
    CHECK(melee_vfx_stats(m).cancelled == 1);
    for (u64 t = 12; t < 18; t++) vfx_frame(&v, t + 1, 0, NULL);
    CHECK(ps->nptcl == 0);
    printf("melee adapter: %u particles/generators after the spark; cancelled and faded\n", n_after);
    vfx_free(&v);
}

// The match's pause (vfx_hold): the display clock passes held ticks without stepping the adapters, a frame spanning a pause's edge
// steps only its unheld ticks, and a late spawn's age leaves the held ticks out.
static void test_hold(void)
{
    Vfx v;
    vfx_init(&v);
    Rec r;
    memset(&r, 0, sizeof r);
    VfxGame g;
    memset(&g, 0, sizeof g);
    g.self = &r, g.want = r_want, g.same = r_same, g.spawn = r_spawn, g.cancel = r_cancel, g.final = r_final, g.step = r_step;
    vfx_set_game(&v, SM_GAME_MELEE, &g);
    for (u64 t = 0; t < 30; t++) {   // ticks 10..19 paused, one frame a tick
        SimEvent e[1];
        u32 n = 0;
        if (t == 5) e[n++] = ev(5, 0, 0, 100, 1);
        tick(&v, t, e, n);
        vfx_hold(&v, t, t >= 10 && t < 20);
        vfx_frame(&v, t + 1, 0, NULL);
    }
    CHECK(r.steps == 20);
    CHECK(v.held == 10);
    CHECK(vfx_held(&v, 15) && !vfx_held(&v, 9) && !vfx_held(&v, 20));
    for (u64 t = 30; t < 36; t++) tick(&v, t, NULL, 0), vfx_hold(&v, t, t >= 32 && t < 34);
    vfx_frame(&v, 36, 0, NULL);   // one frame over ticks 30..35, two of them paused
    CHECK(r.steps == 24);
    vfx_loaded(&v, 31);   // a rollback finds an effect on tick 31: shown since over 32..35, two of them held
    for (u64 t = 31; t < 36; t++) {
        SimEvent e[1];
        u32 n = 0;
        if (t == 31) e[n++] = ev(31, 0, 0, 200, 1);
        tick(&v, t, e, n);
    }
    CHECK(r.spawns == 2);
    CHECK(r.last_age == 3);   // (ticks 31..35 shown, 32 and 33 held)
    vfx_free(&v);
}

int main(int argc, char **argv)
{
    test_queue();
    test_hold();
    const char *iso = argc > 1 ? argv[1] : getenv("MELEE_ISO");
    if (!iso) iso = SM_IMAGE_MELEE();
    test_melee(iso);
    if (s_fail) {
        fprintf(stderr, "%d checks failed\n", s_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
