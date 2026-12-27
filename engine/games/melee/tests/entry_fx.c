// melee_entry_fx — the match start's entrance as the presentation sees it (PB-M-SPAWN; ref: ft/ft_0C31.c):
//   - entering EntryStart emits effect 0x43E (on the root, the fighter's scale as its argument) and colour animation 0x75,
//     once (ftCo_800C6408);
//   - the trophy stand (melee_entry_stand) is there only in EntryStart and EntryEnd, its Y scale rising from 0 to
//     trophy_scale and back down (EntryStart_Phys / EntryEnd_Phys), turned a quarter toward the facing;
//   - after EntryEnd the fighter falls from the stand's last height (the game leaves it there);
//   - 0x43E's model (EfCoData desc 0x24) colours its rings through its texture animation's TEV colour tracks
//     (tobj.c:TObjUpdateFunc HSD_A_T_KONST_* / TEV0_*): imported frame by frame, its stage constants change (its pink
//     ring; before PB-X-MELEE every frame kept the desc's own colours).
// The timing itself is traced (tests/melee/entry_battle.txt).
//
//   melee_entry_fx [--iso melee.iso]
// SKIPs (passes) without the disc.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_dat.h"
#include "melee_effect.h"
#include "melee_hsd.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_specials.h"
#include "sm_sim.h"
#include "sm_imagepath.h"

static int s_fail;
static Sim s_sim;
static s32 s_gfx43e, s_ca75;
static f32 s_gfx_arg;

#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: ");                                                                                          \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

static void emit(void *user, const SimEvent *ev)
{
    (void)user;
    if (ev->kind == MELEE_EV_GFX && (ev->args[0] & 0xFFFF) == 0x43E) {
        s_gfx43e++;
        memcpy(&s_gfx_arg, &ev->args[5], sizeof s_gfx_arg);
    }
    if (ev->kind == MELEE_EV_COLANIM && ev->args[0] == 0x75 && ev->args[2] == 0) s_ca75++;
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    static MatchAssets a;
    match_assets_init(&a);
    if (melee_match_begin(&a, err, sizeof err)) return printf("FAIL: setup %s\n", err), 1;
    s32 chr = melee_match_add_char(&a, MELEE_FT_MARIO);
    if (chr < 0 || melee_match_set_stage(&a, "battle", err, sizeof err)) return printf("FAIL: setup\n"), 1;
    melee_match_end(&a);
    sim_init(&s_sim, &a, 0, 4 + MELEE_ITEM_SLOTS);
    s_sim.events = (SimEventSink){ emit, NULL };
    World *w = &s_sim.world;
    w->tick = (u32)-1;
    Entity *e = melee_spawn_fighter(w, (CharId)chr, 0, v3(0.0F, 8.0F, 0.0F), 1);
    if (!e) return printf("FAIL: spawn\n"), 1;
    melee_ext(e)->in.disabled = 1;
    player_add_body(w, e, SM_BODY_LEADER);
    melee_entry_begin(w, e);

    Vec3 p, s;
    f32 ry, last_sy = -1.0F, top = 0.0F;
    s32 rises = 0, sinks = 0, shown = 0, wrong_state = 0;
    f32 y_end = 0.0F;
    bool ended = false;
    for (s32 t = 0; t < 80 && !ended; t++) {
        sim_step(&s_sim, NULL);
        bool st = melee_entry_stand(w, e, &p, &s, &ry);
        bool in = e->sm.id == MS_ENTRYSTART || e->sm.id == MS_ENTRYEND;
        if (st != in) wrong_state++;
        if (st) {
            shown++;
            if (s.y > last_sy + 1e-6F) rises++;
            if (s.y < last_sy - 1e-6F) sinks++;
            if (s.y > top) top = s.y;
            CHECK(fabsf(ry - 1.5707964F) < 1e-5F && fabsf(s.x - s.z) < 1e-6F, "tick %d: stand turn %g, scale %g/%g", t, (double)ry,
                  (double)s.x, (double)s.z);
            last_sy = s.y;
        }
        if (!in && e->sm.id != MS_ENTRY && shown) {
            ended = true;
            // the trace: 8 + the stand's 1/30th (0.0399) less Mario's first fall step (0.095) = 7.9449; put back on the spawn
            // point it would be 7.905
            y_end = e->posture.pos.y;
            CHECK(y_end > 7.93F && y_end < 7.96F, "the fall's first tick at %g (7.9449 in the game)", (double)y_end);
        }
    }
    CHECK(s_gfx43e == 1 && s_ca75 == 1, "EntryStart: effect 0x43E x%d, colour animation 0x75 x%d", s_gfx43e, s_ca75);
    CHECK(fabsf(s_gfx_arg - e->pose.bone[0].s.x) < 1e-5F, "0x43E's scale argument %g", (double)s_gfx_arg);
    CHECK(wrong_state == 0 && shown >= 58, "stand shown %d ticks, %d outside EntryStart/EntryEnd", shown, wrong_state);
    CHECK(rises >= 28 && sinks >= 28, "stand rises %d, sinks %d", rises, sinks);
    CHECK(top > 0.5F && top <= 1.0F, "stand's full Y scale %g (trophy_scale)", (double)top);
    CHECK(ended, "the entrance did not end");

    // 0x43E's model: EfCoData's table (root 0), EF_EffectDesc 0x24 at table + 8 + 20 * 0x24 (lifetime, joint, animjoint,
    // matanim); its DObjs imported at every third frame
    {
        u32 size;
        u8 *buf = melee_read_file("EfCoData.dat", &size);
        static DataArena arena;
        static MeleeDat dat;
        CHECK(buf != NULL, "EfCoData.dat");
        if (buf) {
            data_arena_init(&arena, size + (64u << 10));
            bool ok = melee_dat_load(&arena, buf, size, &dat) && dat.nroots;
            free(buf);
            CHECK(ok, "EfCoData.dat: load");
            DataAddr e = ok ? dat.roots[0] + 8 + 20 * 0x24 : 0;
            DataAddr joint = e ? be_u32(data_ptr(&arena, e + 4)) : 0, matanim = e ? be_u32(data_ptr(&arena, e + 12)) : 0;
            static HsdModel hm;
            if (joint && hsd_model_open(&hm, &arena, joint, matanim)) {
                // the pink ring: a stage constant of pink (ff b2 cc) whose alpha (a HSD_A_T_KONST_A track) starts at 0
                // and reaches 0x99 and more
                s32 pink_in = 0;
                for (u32 k = 0; k < hm.ndobj; k++) {
                    u8 a0[RM_STAGES] = { 0 }, amax[RM_STAGES] = { 0 };
                    bool pink[RM_STAGES] = { false };
                    for (u32 f = 0; f < 60; f += 3) {
                        static RmModel rm;
                        rm_init(&rm);
                        s32 part = hsd_model_dobj(&hm, k, &rm, (f32)f, NULL);
                        if (part >= 0 && rm.p[part].ndraws) {
                            const RmDraw *d = &rm.d[rm.p[part].first_draw];
                            for (u32 q = 0; q < d->nstages && q < RM_STAGES; q++) {
                                const u8 *c = d->stage[q].k;
                                if (f == 0) a0[q] = c[3];
                                if (c[3] > amax[q]) amax[q] = c[3];
                                if (c[0] == 0xFF && c[1] == 0xB2 && c[2] == 0xCC) pink[q] = true;
                            }
                        }
                        rm_free(&rm);
                    }
                    for (u32 q = 0; q < RM_STAGES; q++)
                        if (pink[q] && a0[q] == 0 && amax[q] >= 0x99) pink_in++;
                }
                CHECK(pink_in > 0, "0x43E (desc 0x24): no pink konst colour fading in (its TEV colour tracks)");
                hsd_model_close(&hm);
            } else {
                CHECK(0, "0x43E (desc 0x24): model");
            }
        }
    }

    // The trophy stand (PlCo.dat ftLoadCommonData pData[16]): its bump-mapped mesh sends GX_VA_NBT where the normal goes
    // (after the position, before the texture index). Read in GXAttr number order, the normals came from the texture index
    // bytes and were all zero (the importer's stand-in +z): a dark, flat stand (PB-M-ROY). Its side faces outward.
    {
        u32 size;
        u8 *buf = melee_read_file("PlCo.dat", &size);
        static DataArena arena;
        static MeleeDat dat;
        CHECK(buf != NULL, "PlCo.dat");
        if (buf) {
            data_arena_init(&arena, size + (64u << 10));
            bool ok = melee_dat_load(&arena, buf, size, &dat);
            free(buf);
            DataAddr pd = ok ? melee_dat_root(&dat, "ftLoadCommonData") : 0;
            DataAddr joint = pd ? be_u32(data_ptr(&arena, pd + 16 * 4)) : 0;
            static HsdModel hm;
            if (joint && hsd_model_open(&hm, &arena, joint, 0)) {
                u32 nv = 0, flat = 0, outward = 0, side = 0;
                for (u32 k = 0; k < hm.ndobj; k++) {
                    static RmModel rm;
                    rm_init(&rm);
                    hsd_model_dobj(&hm, k, &rm, 0.0F, NULL);
                    for (u32 i = 0; i < rm.nv; i++) {
                        const RmVertex *v = &rm.v[i];
                        nv++;
                        if (v->nrm[0] == 0 && v->nrm[1] == 0 && v->nrm[2] == 127) flat++;
                        f32 r = sqrtf(v->pos[0] * v->pos[0] + v->pos[2] * v->pos[2]);
                        if (r > 4.0F && abs(v->nrm[1]) < 64) {   // a side vertex: its normal points away from the axis
                            side++;
                            if ((v->pos[0] * v->nrm[0] + v->pos[2] * v->nrm[2]) > 0.0F) outward++;
                        }
                    }
                    rm_free(&rm);
                }
                CHECK(nv > 0 && flat * 4 < nv, "stand: %u of %u vertices with the stand-in normal (+z)", flat, nv);
                CHECK(side > 0 && outward * 10 >= side * 9, "stand: %u of %u side vertices face outward", outward, side);
                hsd_model_close(&hm);
            } else {
                CHECK(0, "stand (PlCo pData[16]): model");
            }
        }
    }

    printf(s_fail ? "melee_entry_fx: %d failures\n" : "melee_entry_fx: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
