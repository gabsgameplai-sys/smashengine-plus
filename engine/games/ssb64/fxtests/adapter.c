// adapter.c — SSB64's effects adapter (ssb64_vfx.h) over the shared effects layer (vfx.h). SKIPs without the ROM.
//
//   ssb64fx_adapter [ROM]
//
//   1. Loading: with all twelve fighters, every effect manager desc's model builds from the ROM's files, and the
//      colour animations' scripts are read from overlay 2.
//   2. Rollback through the queue (FxQueue): two effects (a SetOff particle and a DamageSlash model) spawned on a
//      tick; a resimulation that emits them again (one moved by a unit) confirms both, nothing restarts; one that
//      emits only the first cancels the second, which fades out and is gone; finalising leaves the first alone.
//   3. A scripted scene (Mario vs Fox on Dream Land, the sim's own events routed into the adapter): a jab plays a
//      hit spark (a particle effect), a shield its bubble (a model effect, drawn), a KO its blast (a particle and a
//      model), and every event of the scene is one the adapter takes; the draw list fills with the match camera.
//   4. Cost: the adapter's step and draw list per frame over the scene (headless, no GPU).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sm_sim.h"
#include "ssb64_effect.h"
#include "ssb64_game.h"
#include "ssb64_rom.h"
#include "ssb64_stage.h"
#include "ssb64_vfx.h"
#include "vfx.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static double now_ms(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static u32 fb(f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}

static SimEvent efx_event(u32 tick, s32 entity, u32 seq, u32 efx, f32 x, f32 y, s32 i1)
{
    SimEvent e;
    memset(&e, 0, sizeof e);
    e.tick = tick;
    e.entity = entity;
    e.seq = seq;
    e.game = SM_GAME_SSB64;
    e.kind = SSB64_EV_EFX;
    e.nargs = 8;
    u32 a[8] = { efx, fb(x), fb(y), fb(0.0F), 1, fb(0.3F), (u32)i1, 0 };
    memcpy(e.args, a, sizeof a);
    return e;
}

// A side camera on the stage's middle, as the match draws it (SSB64 units).
static void camera(VfxView *v, f32 cx, f32 cy)
{
    f32 view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -cx, -cy, -9000, 1 };
    f32 fy = 1.0F / tanf(15.0F * 3.14159265F / 180.0F), n = 256.0F, f = 39936.0F;
    f32 proj[16] = { fy / (4.0F / 3.0F), 0, 0, 0, 0, fy, 0, 0, 0, 0, (f + n) / (n - f), -1, 0, 0, 2 * f * n / (n - f), 0 };
    vfx_view_from_gl(v, view, proj, 640, 480);
}

// --- the scene (as tests/effects.c builds it) ---------------------------------------------------------------
static Vfx s_vfx;
static u64 s_tick;
static u32 s_events;
static void sink(void *user, const SimEvent *ev)
{
    (void)user;
    if (ev->game == SM_GAME_SSB64 && ev->kind >= SSB64_EV_EFX && ev->kind <= SSB64_EV_AFTERIMAGE) s_events++;
    vfx_event(&s_vfx, ev);
}
static SmPad s_pads[2];
static double s_cost_ms, s_cost_worst;
static u32 s_cost_n, s_quads_max;

static void step(Sim *s, s32 n)
{
    for (s32 i = 0; i < n; i++) {
        vfx_step_begin(&s_vfx, s_tick);
        sim_step_pads(s, s_pads, 2);
        vfx_step_end(&s_vfx, s_tick);
        double t0 = now_ms();
        vfx_frame(&s_vfx, s_tick + 1, s_tick, &s->world);
        VfxView v;
        camera(&v, 0.0F, 600.0F);
        const VfxDrawList *dl = vfx_draw(&s_vfx, &s->world, &v);
        double dt = now_ms() - t0;
        s_cost_ms += dt, s_cost_n++;
        if (dt > s_cost_worst) s_cost_worst = dt;
        if (dl->quads > s_quads_max) s_quads_max = dl->quads;
        s_tick++;
    }
}
static Entity *fighter(Sim *s, s32 port)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        if (s->world.entities[i].kind == SM_KIND_FIGHTER && s->world.entities[i].fighter.port == port) return &s->world.entities[i];
    return NULL;
}
static void place(Sim *s, f32 gap)
{
    Entity *m = fighter(s, 0), *f = fighter(s, 1);
    f->posture.pos = m->posture.pos;
    f->posture.pos.x += gap * (f32)m->posture.facing;
    f->posture.pos_prev = f->posture.pos;
    f->coll.floor_line = m->coll.floor_line;
    f->posture.facing = -m->posture.facing;
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }

    // 1. every desc builds, the colour animations read
    Ssb64VfxSetup all;
    memset(&all, 0, sizeof all);
    for (s32 i = 0; i < 8; i++) all.fighter_kinds[i] = -1;
    all.gkind = SSB64_GR_PUPUPU;
    double t0 = now_ms();
    for (s32 k = 0; k < 8; k++) all.fighter_kinds[all.nfighters++] = k;
    Ssb64Vfx *m = ssb64_vfx_create(&all, NULL);
    CHECK(m != NULL, "the adapter didn't load");
    if (!m) return 1;
    Ssb64VfxCheck c = ssb64_vfx_check(m);
    VfxGame g = ssb64_vfx_game(m);
    g.destroy(g.self);
    all.nfighters = 0;
    for (s32 k = 8; k < 12; k++) all.fighter_kinds[all.nfighters++] = k;
    m = ssb64_vfx_create(&all, NULL);
    Ssb64VfxCheck c2 = ssb64_vfx_check(m);
    g = ssb64_vfx_game(m);
    g.destroy(g.self);
    double load_ms = now_ms() - t0;
    // the two halves load the common files each; a fighter's descs build in the half that has the fighter (the items'
    // models, with the Poke Ball's throw and Kirby's captured and lost stars, in the half with Kirby, Pikachu or Jigglypuff).
    u64 none = c.model_mask & ~(c.built_mask | c2.built_mask);
    u32 nnone = 0;
    for (u32 d = 0; d < 64; d++) nnone += (none >> d) & 1;
    CHECK(c.descs >= 50, "only %u model descs", c.descs);
    CHECK(nnone == 0, "%u model descs build with neither half", nnone);
    CHECK(c.colanims >= 70, "only %u colour animations read", c.colanims);
    printf("loading: %u model descs (%u built with fighters 0-7, %u with 8-11; %u triangles), %u colour animations, %.1f ms\n",
           c.descs, c.built, c2.built, c.tris + c2.tris, c.colanims, load_ms);

    // 2. rollback through the queue
    Ssb64VfxSetup one;
    memset(&one, 0, sizeof one);
    for (s32 i = 0; i < 8; i++) one.fighter_kinds[i] = -1;
    one.fighter_kinds[0] = 0, one.fighter_kinds[1] = 1, one.nfighters = 2;
    one.gkind = SSB64_GR_PUPUPU;
    vfx_init(&s_vfx);
    m = ssb64_vfx_create(&one, NULL);
    g = ssb64_vfx_game(m);
    vfx_set_game(&s_vfx, SM_GAME_SSB64, &g);
    SimEvent a = efx_event(10, 0, 0, SSB64_EFX_SET_OFF, 100.0F, 200.0F, 12), b = efx_event(10, 0, 1, SSB64_EFX_DAMAGE_SLASH, 300.0F, 200.0F, 12);
    vfx_frame(&s_vfx, 10, 0, NULL);
    vfx_step_begin(&s_vfx, 10);
    vfx_event(&s_vfx, &a);
    vfx_event(&s_vfx, &b);
    vfx_step_end(&s_vfx, 10);
    vfx_frame(&s_vfx, 11, 0, NULL);
    Ssb64VfxStats st = ssb64_vfx_stats(m);
    VfxStats vs = vfx_stats(&s_vfx);
    CHECK(st.spawned == 2 && st.particles >= 1 && st.models >= 1, "spawn: %u events, %u particles, %u models", st.spawned,
          st.particles, st.models);
    u32 live0 = st.live;
    // a resimulation that emits both again (the spark a unit away): confirmed, not restarted
    vfx_loaded(&s_vfx, 10);
    vfx_step_begin(&s_vfx, 10);
    SimEvent a2 = efx_event(10, 0, 0, SSB64_EFX_SET_OFF, 101.0F, 200.0F, 12);
    vfx_event(&s_vfx, &a2);
    vfx_event(&s_vfx, &b);
    vfx_step_end(&s_vfx, 10);
    vfx_frame(&s_vfx, 11, 0, NULL);
    st = ssb64_vfx_stats(m);
    vs = vfx_stats(&s_vfx);
    CHECK(st.spawned == 2 && st.cancelled == 0, "a confirming resimulation: %u spawned, %u cancelled", st.spawned, st.cancelled);
    CHECK(vs.confirmed_again == 2, "%llu confirmed again, want 2", (unsigned long long)vs.confirmed_again);
    // a misprediction: the second effect isn't emitted again
    vfx_loaded(&s_vfx, 10);
    vfx_step_begin(&s_vfx, 10);
    vfx_event(&s_vfx, &a2);
    vfx_step_end(&s_vfx, 10);
    st = ssb64_vfx_stats(m);
    CHECK(st.cancelled == 1, "a misprediction cancelled %u, want 1", st.cancelled);
    u32 live_cancel = st.live;
    for (u32 f = 0; f < 12; f++) vfx_frame(&s_vfx, 12 + f, 0, NULL);
    st = ssb64_vfx_stats(m);
    CHECK(live0 > 0 && live_cancel > 0, "nothing live before the fade (%u, %u)", live0, live_cancel);
    // the slash model faded out (models live counted in live): what's left is the spark's particles at most
    u32 models_live = 0;
    {
        VfxView v;
        camera(&v, 0.0F, 0.0F);
        const VfxDrawList *dl = vfx_draw(&s_vfx, NULL, &v);
        for (u32 i = 0; i < dl->nop; i++) models_live += dl->op[i].kind == VFX_OP_TRIS && dl->op[i].count > 6;
    }
    CHECK(models_live == 0, "the cancelled model still draws (%u ops)", models_live);
    vfx_frame(&s_vfx, 40, 30, NULL);
    vs = vfx_stats(&s_vfx);
    CHECK(vs.finals >= 1, "nothing was finalised");
    printf("rollback: spawned 2, confirmed again %llu, cancelled %u (faded out), finalised %llu\n",
           (unsigned long long)vs.confirmed_again, st.cancelled, (unsigned long long)vs.finals);
    vfx_free(&s_vfx);

    // 3. the scene
    MatchAssets *ma = malloc(sizeof *ma);
    match_assets_init(ma);
    ssb64_match_begin(ma);
    s32 c0 = ssb64_match_add_char(ma, 0), c1 = ssb64_match_add_char(ma, 1);
    CHECK(c0 >= 0 && c1 >= 0, "the fighters did not load");
    CHECK(!ssb64_match_set_stage(ma, SSB64_GR_PUPUPU, err, sizeof err), "stage: %s", err);
    ssb64_match_end(ma);
    static Sim sim;
    SimSlot slots[2] = { { (CharId)c0, 0 }, { (CharId)c1, 1 } };
    sim_init(&sim, ma, 0, 2 + 16);
    CHECK(sim_start_match(&sim, slots, 2), "sim_start_match");
    vfx_init(&s_vfx);
    vfx_bind_world(&s_vfx, &sim.world);
    m = ssb64_vfx_create(&one, NULL);
    g = ssb64_vfx_game(m);
    vfx_set_game(&s_vfx, SM_GAME_SSB64, &g);
    sim.events = (SimEventSink){ sink, NULL };
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, 30);
    // a jab that hits: a hit spark (particles)
    Ssb64VfxStats s0 = ssb64_vfx_stats(m);
    place(&sim, 140.0F);
    step(&sim, 2);
    s_pads[0].buttons = SM_PAD_A;
    step(&sim, 1);
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, 8);
    Ssb64VfxStats s1 = ssb64_vfx_stats(m);
    CHECK(s1.particles > s0.particles, "the jab's spark made no particles");
    CHECK(ssb64_vfx_particles(m)->nptcl > 0, "no particle alive after the jab");
    step(&sim, 60);
    // a shield: its bubble (a model effect) while held
    place(&sim, 140.0F);
    s_pads[1].buttons = SM_PAD_L;   // (the shield in both of SSB64's layouts)
    s1 = ssb64_vfx_stats(m);
    step(&sim, 12);
    Ssb64VfxStats s2 = ssb64_vfx_stats(m);
    CHECK(s2.models > s1.models, "the shield made no model effect");
    u32 tris_shield = 0;
    {
        VfxView v;
        camera(&v, 0.0F, 600.0F);
        const VfxDrawList *dl = vfx_draw(&s_vfx, &sim.world, &v);
        for (u32 i = 0; i < dl->nop; i++)
            if (dl->op[i].kind == VFX_OP_TRIS) tris_shield += dl->op[i].count / 3;
    }
    CHECK(tris_shield > 0, "the shield draws nothing");
    memset(s_pads, 0, sizeof s_pads);
    step(&sim, 40);
    // a KO: the blast
    s2 = ssb64_vfx_stats(m);
    {
        const Stage *sg = world_stage(&sim.world);
        Entity *f = fighter(&sim, 1);
        f->posture.pos.x = sg->blast.right + 100.0F;
        f->posture.pos.y = 500.0F;
        f->situation = SM_AIR;
        f->coll.floor_line = -1;
    }
    f32 shake_max = 0.0F;
    u32 shake_frames = 0;
    for (u32 i = 0; i < 40; i++) {   // the KO's quake (efManagerQuakeMakeEffect(2)): the camera shakes, then settles
        step(&sim, 1);
        f32 o[2];
        if (vfx_camera_shake(&s_vfx, SM_GAME_SSB64, &sim.world, 5000.0F, o)) {
            shake_frames++;
            f32 mag = sqrtf(o[0] * o[0] + o[1] * o[1]);
            if (mag > shake_max) shake_max = mag;
        }
    }
    CHECK(shake_frames >= 10 && shake_max > 5.0F, "the KO's quake shook the camera %u frames, at most %.2f units", shake_frames, shake_max);
    Ssb64VfxStats s3 = ssb64_vfx_stats(m);
    CHECK(s3.models > s2.models && s3.particles > s2.particles, "the KO made no blast (%u models, %u particles)",
          s3.models - s2.models, s3.particles - s2.particles);
    step(&sim, 60);
    {
        f32 o[2];
        vfx_camera_shake(&s_vfx, SM_GAME_SSB64, &sim.world, 5000.0F, o);
        CHECK(fabsf(o[0]) + fabsf(o[1]) < 1.0F, "the camera is still off by %.2f, %.2f units a second later", o[0], o[1]);
    }
    printf("quake: the KO shook the camera for %u frames, up to %.1f units\n", shake_frames, shake_max);
    Ssb64VfxStats sf = ssb64_vfx_stats(m);
    CHECK(sf.spawned == s_events, "the adapter took %u of the scene's %u effect events", sf.spawned, s_events);
    printf("scene: %u effect events, %u particle effects, %u model effects, %u not played, shield %u triangles\n",
           s_events, sf.particles, sf.models, sf.unknown, tris_shield);
    printf("cost: %.4f ms a frame (step and draw list) on average, %.3f ms at worst, over %u frames; most %u quads\n",
           s_cost_ms / (s_cost_n ? s_cost_n : 1), s_cost_worst, s_cost_n, s_quads_max);
    vfx_free(&s_vfx);
    match_assets_free(ma);
    free(ma);
    ssb64_rom_close();
    if (s_fail) { printf("%d failures\n", s_fail); return 1; }
    printf("ok\n");
    return 0;
}
