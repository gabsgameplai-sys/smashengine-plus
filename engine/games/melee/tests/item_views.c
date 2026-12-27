// melee_item_views — what the presentation reads off Melee items, over traced scenarios run as meleesim runs them
// (meleesim_embed.h; PB-X-MELEE):
//   - PK Fire's bolt (kind 66) is drawn at its launch angle: it_802AA054 sets the root JObj's rotation z, which the
//     renderer draws from MeleeItem.spin for a spin-level-0 item, so spin follows rot.z (specials_ness_s_air);
//   - Young Link's arrow in flight shows its two trail models (melee_arrow_trail_view, it_802A7D8C): one from its second
//     flight frame, both from its third, the first at the tail, none once it has stuck (specials_clink_n).
//
//   melee_item_views [--iso melee.iso] [--traces DIR]
// SKIPs (passes) without the disc or the traces (DIR: build-sim/melee/specials of the main checkout, or $SM_TRACES).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_ft_link.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_specials.h"
#include "meleesim_embed.h"
#include "sm_imagepath.h"

static int s_fail;

#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: ");                                                                                          \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

typedef struct Seen {
    s32 pkfire_ticks, pkfire_bad;
    f32 pkfire_rot;
    s32 trail_flight[3];   // flight ticks with 0, 1, 2 trail models
    s32 trail_bad, trail_stuck;
} Seen;

static void after_tick(const Sim *s, long t, void *user)
{
    (void)t;
    Seen *v = user;
    const World *w = &s->world;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_MELEE) continue;
        const MeleeItem *m = melee_citem(e);
        if (e->art.kind == 66) {   // It_Kind_Ness_PKFire
            v->pkfire_ticks++;
            v->pkfire_rot = m->rot.z;
            if (m->spin != m->rot.z || m->rot.z == 0.0F) v->pkfire_bad++;
        }
        if (e->art.kind == IT_CLINK_ARROW) {
            MeleeMtx tm[2];
            s32 n = melee_arrow_trail_view(w, e, tm);
            if (m->msid == 1) {
                v->trail_flight[n]++;
                // the first model at the tail (it_802A7E40's x24: the position before this tick's move, within one
                // step of the arrow), 0.02 behind it in z
                for (s32 k = 0; k < n; k++) {
                    f32 dx = tm[k].m[0][3] - e->posture.pos.x, dy = tm[k].m[1][3] - e->posture.pos.y;
                    if (dx * dx + dy * dy > 15.0F * 15.0F * (f32)((k + 1) * (k + 1)) || fabsf(tm[k].m[2][3] + 0.02F) > 1e-4F)
                        v->trail_bad++;
                }
            } else if (n) {
                v->trail_stuck++;
            }
        }
    }
}

static int run(const char *iso, const char *traces, const char *name, Seen *v)
{
    char script[512], trace[512];
    snprintf(script, sizeof script, "%s/tests/melee/%s.txt", SM_SOURCE_DIR, name);
    snprintf(trace, sizeof trace, "%s/%s.exp.jsonl", traces, name);
    FILE *f = fopen(trace, "rb");
    if (!f) return printf("SKIP: no %s\n", trace), 1;
    fclose(f);
    char *argv[] = { "meleesim", "--iso", (char *)iso, "--inputs", script, "--trace", trace, "--out", "/dev/null", NULL };
    MeleesimEmbed em = { NULL, after_tick, v };
    memset(v, 0, sizeof *v);
    int rc = meleesim_main(9, argv, &em);
    CHECK(rc == 0, "%s: meleesim exit %d", name, rc);
    return 0;
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    char traces[512];
    const char *env = getenv("SM_TRACES");
    snprintf(traces, sizeof traces, "%s/melee/specials", env && *env ? env : SM_SOURCE_DIR "/build-sim");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--traces") && i + 1 < argc) snprintf(traces, sizeof traces, "%s", argv[++i]);
    }
    FILE *f = fopen(iso, "rb");
    if (!f) return printf("SKIP: no disc %s\n", iso), 0;
    fclose(f);
    static Seen v;
    if (run(iso, traces, "specials_ness_s_air", &v)) return 0;
    CHECK(v.pkfire_ticks > 0, "specials_ness_s_air: no PK Fire bolt");
    CHECK(v.pkfire_bad == 0, "specials_ness_s_air: the bolt's spin is not its launch angle on %d ticks (rot.z %g)",
          v.pkfire_bad, (double)v.pkfire_rot);
    if (run(iso, traces, "specials_clink_n", &v)) return 0;
    CHECK(v.trail_flight[1] > 0 && v.trail_flight[2] > v.trail_flight[1], "specials_clink_n: trail models in flight: %d none, %d one, %d two",
          v.trail_flight[0], v.trail_flight[1], v.trail_flight[2]);
    CHECK(v.trail_bad == 0, "specials_clink_n: %d trail models away from the arrow's tail", v.trail_bad);
    CHECK(v.trail_stuck == 0, "specials_clink_n: %d ticks of trail models on a stuck arrow", v.trail_stuck);
    printf(s_fail ? "melee_item_views: %d failures\n" : "melee_item_views: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
