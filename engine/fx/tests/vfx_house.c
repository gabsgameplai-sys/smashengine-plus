// The house effects (engine/fx/vfx_house.h) headless, through the VFX layer as the app drives it: a hit
// spark event makes particles and quads, a resimulation that repeats it doesn't restart it, one that drops
// it fades its particles within a few frames, every effect kind draws, and the particles die out.
#include <stdio.h>
#include <string.h>

#include "vfx.h"
#include "vfx_house.h"

static int s_fail;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            s_fail++;                                                             \
        }                                                                         \
    } while (0)

static u32 fb(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static SimEvent hev(u32 tick, s32 entity, u32 seq, u32 kind, u32 a0)
{
    SimEvent e;
    memset(&e, 0, sizeof e);
    e.tick = tick, e.entity = entity, e.seq = VFXH_SEQ0 + seq, e.game = VFX_HOUSE_GAME, e.kind = kind, e.nargs = 8;
    e.args[0] = a0;
    e.args[1] = fb(10.0F), e.args[2] = fb(20.0F), e.args[3] = fb(0.0F);
    e.args[4] = fb(8.0F);                        // the fighter's size
    e.args[5] = fb(1.0F), e.args[6] = fb(0.5F);  // a direction
    e.args[7] = fb(100.0F);                      // a KO beam's length
    return e;
}

// one session step of tick t with these events
static void step(Vfx *v, u64 t, const SimEvent *evs, u32 n)
{
    vfx_step_begin(v, t);
    for (u32 i = 0; i < n; i++) vfx_event(v, &evs[i]);
    vfx_step_end(v, t);
}

static u32 quads(Vfx *v)
{
    VfxView view;
    const f32 id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -100, 1 };
    const f32 pr[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, -1, 0, 0, -2, 0 };
    vfx_view_from_gl(&view, id, pr, 640, 480);
    const VfxDrawList *dl = vfx_draw(v, NULL, &view);
    return dl->quads;
}

int main(void)
{
    VfxHouseSetup hs;
    memset(&hs, 0, sizeof hs);
    hs.games = 1u << SM_GAME_BRAWL;
    for (int p = 0; p < 4; p++) hs.port_rgb[p][0] = hs.port_rgb[p][1] = hs.port_rgb[p][2] = 1.0F;
    Vfx v;
    vfx_init(&v);
    VfxHouse *h = vfx_house_create(&hs, NULL);
    VfxGame g = vfx_house_game(h);
    vfx_set_game(&v, VFX_HOUSE_GAME, &g);

    // a strong electric spark on tick 10: particles, quads
    SimEvent spark = hev(10, 1, 0, VFXH_EV_HIT, VFXH_EL_ELEC | 2u << 8);
    step(&v, 10, &spark, 1);
    vfx_frame(&v, 11, 10, NULL);
    VfxHouseStats st = vfx_house_stats(h);
    CHECK(st.sparks == 1);
    CHECK(st.particles > 10);
    CHECK(quads(&v) > 10);
    // a resimulation of tick 10 that repeats it (moved by a hair): confirmed, not restarted
    vfx_loaded(&v, 10);
    spark.args[1] = fb(10.01F);
    step(&v, 10, &spark, 1);
    CHECK(vfx_house_stats(h).sparks == 1);
    // one that drops it: its particles fade within a few frames
    vfx_loaded(&v, 10);
    step(&v, 10, NULL, 0);
    CHECK(vfx_house_stats(h).cancelled == 1);
    for (u64 t = 12; t < 16; t++) vfx_frame(&v, t, t - 1, NULL);
    CHECK(vfx_house_stats(h).particles == 0);
    // every kind spawns and draws
    SimEvent all[6] = { hev(20, 0, 0, VFXH_EV_HIT, VFXH_EL_FIRE), hev(20, 0, 1, VFXH_EV_SHIELD, 1), hev(20, 1, 0, VFXH_EV_CLANK, 0),
                        hev(20, 2, 0, VFXH_EV_LAND, 0), hev(20, 3, 0, VFXH_EV_DASH, 0), hev(20, 4, 0, VFXH_EV_KO, 2) };
    step(&v, 20, all, 6);
    vfx_frame(&v, 21, 20, NULL);
    st = vfx_house_stats(h);
    CHECK(st.sparks == 2 && st.shield_hits == 1 && st.clanks == 1 && st.dust == 2 && st.kos == 1);
    CHECK(quads(&v) > 40);
    // and they all die out (the KO blast lasts longest, about a second)
    for (u64 t = 22; t < 22 + 8 * 20; t++) vfx_frame(&v, t, t - 1, NULL);
    CHECK(vfx_house_stats(h).particles == 0);
    CHECK(quads(&v) == 0);
    vfx_free(&v);
    if (s_fail) {
        fprintf(stderr, "%d checks failed\n", s_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
