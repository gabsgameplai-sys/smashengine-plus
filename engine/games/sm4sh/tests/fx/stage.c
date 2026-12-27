// Smash 4's stage effect banks in a match (sm4sh_vfx.h, claim sm4sh.stage.ambient-sets): a stage's effect bank and locators on
// the game's data start the stage's ambient sets at the places its effect_locator.xmb names, they keep running, a rollback that
// re-derives the same ticks confirms them instead of starting them again, and the number of emitters drawing at once equals
// the instanced draws of the game's own frame (Castle Siege 8, Norfair 4, Delfino Plaza 2, Boxing Ring 5: the draw logs of
// research/sm4sh/omega_backgrounds.md section 5). Exit 77 (skip) without the game image.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_game.h"
#include "sm4sh_vfx.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(cond, ...)                                          \
    do {                                                          \
        if (!(cond)) {                                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);  \
            fprintf(stderr, __VA_ARGS__);                         \
            fprintf(stderr, "\n");                                \
            s_fail++;                                             \
        }                                                         \
    } while (0)

static World s_world;

typedef struct Form { const char *folder; u32 sets, drawing, ticks; } Form;

// Runs `ticks` session ticks of the stage's effects; returns the stats at the end.
static Sm4shVfxStats run(const char *folder, u32 ticks, bool rollback)
{
    Sm4shVfxStats none;
    memset(&none, 0, sizeof none);
    Sm4shVfxSetup st;
    memset(&st, 0, sizeof st);
    st.stage = folder;
    Sm4shVfx *v = sm4sh_vfx_create(&st, NULL);
    if (!v) return none;
    Vfx vfx;
    vfx_init(&vfx);
    VfxGame g = sm4sh_vfx_game(v);
    vfx_set_game(&vfx, SM_GAME_SM4SH, &g);
    vfx_bind_world(&vfx, &s_world);
    for (u32 t = 0; t < ticks; t++) {
        s_world.tick = t;
        vfx_step_begin(&vfx, t);
        sm4sh_vfx_derive(v, &vfx, &s_world, t);
        vfx_step_end(&vfx, t);
        vfx_frame(&vfx, t + 1, t, &s_world);
        if (rollback && t == ticks / 2) {   // the session re-simulates the last 4 ticks and derives the same requests again
            for (u32 b = t - 3; b <= t; b++) {
                s_world.tick = b;
                vfx_step_begin(&vfx, b);
                sm4sh_vfx_derive(v, &vfx, &s_world, b);
                vfx_step_end(&vfx, b);
            }
        }
    }
    Sm4shVfxStats s = sm4sh_vfx_stats(v);
    vfx_free(&vfx);
    return s;
}

int main(void)
{
    char err[256];
    if (sm4sh_open(SM_IMAGE_SM4SH(), err, sizeof err)) {
        fprintf(stderr, "sm4sh_fx_stage: no game image (%s): skipped\n", err);
        return 77;
    }
    static const Form kForms[] = {
        { "end/XEmblem", 3, 8, 420 },    // Castle Siege: Ishi, KemuriB, KemuriC (section 00): the game's 8 instanced draws
        { "end/XNorfair", 2, 4, 420 },    // Norfair: Hinoko and Smoke: 4
        { "end/XDolpic", 1, 2, 420 },     // Delfino Plaza's fountain: 2
        { "end/PunchOut", 5, 5, 420 },    // Boxing Ring: four fires and dustA: 5
        { "end/PunchOut2", 5, 5, 420 },    // (the twin folder, the same bank)
        { "end/Metroid", 1, 5, 420 },     // Pyrosphere's Hinoko: the game's 5 (Taiki is not drawn)
        { "end/Angeland", 6, 12, 420 },   // the temple's six splashes (the game draws 10: open)
        { "end/Galaxy", 1, 4, 420 },     // the ship's smoke on its carrier
        { "end/XStarfox", 1, 1, 420 },   // the rotating space of particles
        { "end/Midgar_f", 1, 10, 420 },    // the factory's smoke
        { "end/Cave", 0, 0, 100 },       // no bank: nothing
    };
    for (size_t i = 0; i < sizeof kForms / sizeof *kForms; i++) {
        Sm4shVfxStats s = run(kForms[i].folder, kForms[i].ticks, false);
        CHECK(s.stage_sets == kForms[i].sets, "%s: %u ambient sets (want %u)", kForms[i].folder, s.stage_sets, kForms[i].sets);
        CHECK(s.started == kForms[i].sets, "%s: %u started (want %u)", kForms[i].folder, s.started, kForms[i].sets);
        CHECK(s.stage_drawing_peak == kForms[i].drawing, "%s: %u emitters drawing at most (the game's frame: %u)", kForms[i].folder,
              s.stage_drawing_peak, kForms[i].drawing);
    }
    // a rollback that derives the same ticks again does not start the sets twice
    Sm4shVfxStats a = run("end/XEmblem", 300, false), b = run("end/XEmblem", 300, true);
    CHECK(a.started == 3 && b.started == 3, "rollback: %u / %u started (want 3)", a.started, b.started);
    if (s_fail) return 1;
    printf("sm4sh_fx_stage: ok\n");
    return 0;
}
