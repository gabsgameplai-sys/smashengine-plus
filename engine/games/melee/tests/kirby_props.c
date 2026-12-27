// melee_kirby_props — what the renderer draws of Kirby's copy abilities (the owner's playtest of 2026-11-28, second session:
// grey Pikachu, Pichu, Marth and Roy hats, no Falco hat, no sword, no blaster; PB-M-KIRBYFX):
//   - a jobj hat draws only its FtPartsDesc's list 0 (and the DObjs no list names): the low-poly, metal and spare lists stay
//     hidden (ftParts_8007487C with costume 0, then ftKb_UnkIntBoolFunc0's ftParts_80074CA0 for list 0);
//   - the hat files' props load: Marth's / Roy's sword (hat_dynamics[0]) and Fox's / Falco's blaster article;
//   - the parts hats (ftKb_LoadHatParts: Donkey Kong, Jigglypuff, Mewtwo, Falco, Mr. Game & Watch) load from Kirby's costume
//     files, Falco's with his two optional parts (48 joints: 46 + hat_dynamics[1]'s two);
//   - over traced scenarios, the sword shows through the copied Shield Breaker only, the copied blaster while it is out.
//
//   melee_kirby_props [--iso melee.iso] [--traces DIR]
// SKIPs (passes) without the disc; the scenario part SKIPs without the traces (DIR: build-sim/melee/specials, or $SM_TRACES).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_game.h"
#include "melee_kirby.h"
#include "melee_model.h"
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

typedef struct Seen { s32 sword, sword_off, gun; } Seen;

static void after_tick(const Sim *s, long t, void *user)
{
    (void)t;
    Seen *v = user;
    const World *w = &s->world;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE) continue;
        if (melee_char(w, e)->base.kind != MELEE_FT_KIRBY) continue;
        s32 sw = melee_kb_mars_sword_view(w, e), joint = -1;
        if (sw) v->sword++;
        else if (melee_kb_hat_kind(e) == MELEE_FT_MARS) v->sword_off++;
        if (melee_fox_gun_view(w, e, &joint) == MELEE_FT_FALCO && joint == 44) v->gun++;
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
    snprintf(traces, sizeof traces, "%s/melee/specials", env ? env : SM_BUILD_SIM);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--traces") && i + 1 < argc) snprintf(traces, sizeof traces, "%s/melee/specials", argv[++i]);
    }
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    // the hats' DObjs drawn: list 0 of each file (Pikachu 0-6, 18, 19; Pichu 0-4, 14, 15; Marth 0-4; Roy 0-13; Zelda 0-2)
    static const struct { s32 kind; u32 parts; } kHats[] = {
        { MELEE_FT_PIKACHU, 9 }, { MELEE_FT_PICHU, 7 }, { MELEE_FT_MARS, 5 }, { MELEE_FT_EMBLEM, 14 }, { MELEE_FT_ZELDA, 3 },
        { MELEE_FT_MARIO, 7 }, { MELEE_FT_CAPTAIN, 6 }, { MELEE_FT_GANON, 5 },
    };
    for (u32 i = 0; i < sizeof kHats / sizeof kHats[0]; i++) {
        MeleeItemModel m;
        bool ok = melee_kb_hat_model_load(&m, kHats[i].kind, MELEE_KB_HAT_MODEL, err, sizeof err);
        CHECK(ok, "hat %d: %s", (int)kHats[i].kind, err);
        if (ok) CHECK(m.nparts == kHats[i].parts, "hat %d: %u DObjs drawn, want %u (list 0)", (int)kHats[i].kind, m.nparts, kHats[i].parts);
        melee_item_model_free(&m);
    }
    static const struct { s32 kind, what; } kProps[] = {
        { MELEE_FT_MARS, MELEE_KB_HAT_SWORD }, { MELEE_FT_EMBLEM, MELEE_KB_HAT_SWORD },
        { MELEE_FT_FOX, MELEE_KB_HAT_GUN }, { MELEE_FT_FALCO, MELEE_KB_HAT_GUN },
    };
    for (u32 i = 0; i < sizeof kProps / sizeof kProps[0]; i++) {
        MeleeItemModel m;
        bool ok = melee_kb_hat_model_load(&m, kProps[i].kind, kProps[i].what, err, sizeof err);
        CHECK(ok && m.nparts > 0, "hat %d prop %d: %s", (int)kProps[i].kind, (int)kProps[i].what, ok ? "no parts" : err);
        melee_item_model_free(&m);
    }
    {
        MeleeItemModel m;
        CHECK(!melee_kb_hat_model_load(&m, MELEE_FT_FALCO, MELEE_KB_HAT_MODEL, err, sizeof err), "Falco's hat loaded as a joint tree");
        melee_item_model_free(&m);
    }
    static const s32 kParts[] = { MELEE_FT_FALCO, MELEE_FT_DONKEY, MELEE_FT_PURIN, MELEE_FT_MEWTWO, MELEE_FT_GAMEWATCH };
    for (u32 i = 0; i < sizeof kParts / sizeof kParts[0]; i++) {
        CHECK(melee_kb_parts_hat(kParts[i]), "kind %d is a parts hat", (int)kParts[i]);
        for (s32 c = 0; c < (kParts[i] == MELEE_FT_FALCO ? 6 : 1); c++) {
            static MeleeFighterModel fm;
            bool ok = melee_kb_copy_model_load(&fm, kParts[i], c, err, sizeof err);
            CHECK(ok, "parts hat %d costume %d: %s", (int)kParts[i], (int)c, err);
            if (ok && kParts[i] == MELEE_FT_FALCO)
                CHECK(fm.hsd.tree.n == 48 && fm.nmodels == 1, "Falco's parts hat: %u joints, %u models", fm.hsd.tree.n, (unsigned)fm.nmodels);
            if (ok) melee_fighter_model_free(&fm);
        }
    }
    {   // his Game & Watch copy's sausages and pan: the hat's own colours (flat black body, a grey rim), not the plain model's
        static DataArena da;
        MeleeItemTint t;
        melee_kb_gw_item_tint(&da, 0, &t);
        CHECK(t.dif[0] == 0 && t.dif[1] == 0 && t.dif[2] == 0 && t.dif[3] == 255, "Kirby's G&W tint: diffuse %02x%02x%02x%02x", t.dif[0], t.dif[1],
              t.dif[2], t.dif[3]);
        CHECK(t.outline[0] == 255 && t.outline[1] == 255 && t.outline[2] == 255 && t.outline[3] == 128, "Kirby's G&W tint: outline %02x%02x%02x%02x", t.outline[0], t.outline[1], t.outline[2],
              t.outline[3]);
    }
    static Seen v;
    if (!run(iso, traces, "specials_kirby_copy_mars", &v)) {
        CHECK(v.sword > 20 && v.sword_off > 0, "specials_kirby_copy_mars: the sword shows on %d ticks, not on %d with the hat", v.sword,
              v.sword_off);
    }
    if (!run(iso, traces, "specials_kirby_copy_falco", &v)) CHECK(v.gun > 10, "specials_kirby_copy_falco: the blaster shows on %d ticks", v.gun);
    printf(s_fail ? "melee_kirby_props: %d failures\n" : "melee_kirby_props: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
