// melee_smash_fx — what a charging smash attack hands the presentation (PB-M-FX; ref: ft/ft_0DF0.c:ftCo_800DF0D0, ftCo_800DEF38,
// ftaction.c:ftAction_80073008):
//   - the script's charge command names the colour animation (0x77: the flashing yellow body and its particles); the charge
//     starts it once, on the tick the fighter's input phase sees A held (the tick its animation rate goes to 0), and the
//     release (here the full charge) ends it on the tick the animation runs again;
//   - the sound 0x7B plays once the charge passes ftCommonData x7C8 frames (traced: tick 209 of the scenario, in tests/melee/
//     specials_smash_charge.txt's trace).
//
//   melee_smash_fx [--iso melee.iso] [--traces DIR]
// SKIPs (passes) without the disc or the trace (DIR: build-sim/melee/specials of the main checkout, or $SM_TRACES).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_game.h"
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

static struct {
    Sim *sim;
    long starts, resets, late_starts;
    long start_tick, reset_tick, rate0_tick, rate_back_tick;
    f32 last_rate;
} S;

static void emit(void *user, const SimEvent *ev)
{
    (void)user;
    if (ev->kind != MELEE_EV_COLANIM || ev->entity != 0 || ev->nargs < 3 || ev->args[0] != 0x77) return;
    if (ev->args[2]) {
        S.resets++;
        S.reset_tick = (long)S.sim->world.tick;
    } else {
        S.starts++;
        S.start_tick = (long)S.sim->world.tick;
        if (ev->nargs >= 4 && ev->args[3]) S.late_starts++;
    }
}

static void setup(Sim *s, const char *stage, const s32 *kinds, void *user)
{
    (void)stage, (void)kinds, (void)user;
    S.sim = s;
    s->events = (SimEventSink){ emit, NULL };
    S.last_rate = 1.0F;
}

static void after_tick(const Sim *s, long t, void *user)
{
    (void)user;
    const Entity *e = &s->world.entities[0];
    if (e->kind != SM_KIND_FIGHTER) return;
    f32 rate = melee_cext(e)->anim_rate;
    if (rate == 0.0F && S.last_rate != 0.0F && !S.rate0_tick) S.rate0_tick = t;
    if (rate != 0.0F && S.last_rate == 0.0F && S.rate0_tick && !S.rate_back_tick) S.rate_back_tick = t;
    S.last_rate = rate;
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    char traces[512], script[512], trace[512];
    const char *env = getenv("SM_TRACES");
    snprintf(traces, sizeof traces, "%s/melee/specials", env ? env : SM_BUILD_SIM);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--traces") && i + 1 < argc) snprintf(traces, sizeof traces, "%s", argv[++i]);
    }
    snprintf(script, sizeof script, "%s/tests/melee/specials_smash_charge.txt", SM_SOURCE_DIR);
    snprintf(trace, sizeof trace, "%s/specials_smash_charge.exp.jsonl", traces);
    FILE *f = fopen(iso, "rb");
    if (!f) return printf("SKIP: no disc %s\n", iso), 0;
    fclose(f);
    f = fopen(trace, "rb");
    if (!f) return printf("SKIP: no %s\n", trace), 0;
    fclose(f);
    char *sargv[] = { "meleesim", "--iso", (char *)iso, "--inputs", script, "--trace", trace, "--out", "/dev/null", NULL };
    MeleesimEmbed em = { setup, after_tick, NULL };
    int rc = meleesim_main(9, sargv, &em);
    CHECK(rc == 0, "meleesim exit %d", rc);
    CHECK(S.starts == 1 && S.late_starts == 1, "the charge's colour animation 0x77 started %ld times (%ld late)", S.starts, S.late_starts);
    CHECK(S.resets == 1, "the charge's colour animation 0x77 ended %ld times", S.resets);
    CHECK(S.rate0_tick && S.start_tick == S.rate0_tick, "it started on tick %ld, the animation stopped on %ld (traced 204)", S.start_tick,
          S.rate0_tick);
    CHECK(S.rate_back_tick && S.reset_tick == S.rate_back_tick, "it ended on tick %ld, the animation ran again on %ld", S.reset_tick,
          S.rate_back_tick);
    printf(s_fail ? "melee_smash_fx: %d failures\n" : "melee_smash_fx: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
