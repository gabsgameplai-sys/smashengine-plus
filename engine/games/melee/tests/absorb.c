// melee_absorb — the absorber (melee_absorb_create, ref: ftcoll.c:ftColl_CreateAbsorbHit and ftColl_8007925C's
// absorb branch), first held up by the test on a standing Ness, then made by Ness's own PSI Magnet (down B,
// melee_ft_ness.c; Game & Watch's bucket is still a template): Fox fires a laser at a standing Ness on Final Destination whose absorber, made from
// his attributes' x98_PSI_MAGNET_ABSORPTION, is held up by the test each frame (as the magnet's states do).
// Checks:
//   - the laser is absorbed (an absorb event, the laser gone), never hits Ness (no hit event on him);
//   - Ness's OnAbsorb (melee_ft_ness.c, ftNs_Init_OnAbsorb's heal) heals him by (int)(damage * x94);
//   - Ness turns toward the laser's side (AbsorbAttr.x1A40);
//   - a control run without the absorber is hit by the same laser;
//   - Ness holding down B takes the same laser with his magnet (SpecialLwHit) and is healed.
//
//   melee_absorb [--iso melee.iso]
// SKIPs (passes) without the disc.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_game.h"
#include "melee_item.h"
#include "melee_specials.h"
#include "sm_sim.h"
#include "sm_imagepath.h"

static Sim s_sim;
static int s_fail;

static void fail(const char *what, const char *detail)
{
    printf("FAIL %s: %s\n", what, detail);
    s_fail++;
}

static Entity *spawn(World *w, s32 chr, s32 port, f32 x, s32 facing)
{
    w->tick = (u32)-1;
    Entity *e = melee_spawn_fighter(w, (CharId)chr, port, v3(x, 0.0F, 0.0F), facing);
    if (!e) return NULL;
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    return e;
}

typedef struct Result { bool absorbed, hit, magnet_hit; f32 percent; s32 facing; s32 lasers; } Result;
enum { HELD_UP, NONE, MAGNET };   // the absorber held up by the test, none, Ness's own PSI Magnet (down B held)

static Result run(const MatchAssets *a, s32 fox, s32 ness, int mode)
{
    Result r = { 0 };
    sim_init(&s_sim, a, 0, 4 + MELEE_ITEM_SLOTS);
    World *w = &s_sim.world;
    Entity *f = spawn(w, fox, 0, -30.0F, 1);
    Entity *n = spawn(w, ness, 1, 30.0F, 1);   // facing away: the absorb turns him
    if (!f || !n) {
        fail("setup", "spawn");
        return r;
    }
    s32 ni = (s32)(n - w->entities);
    n->fighter.percent = 30.0F;
    MeleeAbsorbDesc d = melee_absorb_desc(melee_special_attr(w, n) + ftNessAttributes_x98_PSI_MAGNET_ABSORPTION_OFF);
    for (s32 t = 0; t < 160; t++) {
        InputRaw in[2];
        memset(in, 0, sizeof in);
        if (t >= 60 && t < 62) in[0].buttons = SM_BTN_B;   // after the spawn's landing: a grounded laser
        if (mode == MAGNET && t >= 40 && t < 130) {
            in[1].buttons = SM_BTN_B;                       // down B, held: SpecialLwStart -> Hold (its absorber)
            if (t == 40) in[1].stick_y = -127;
        }
        w = &s_sim.world;
        n = &w->entities[ni];
        if (mode == HELD_UP) {
            melee_absorb_create(w, n, &d);
            melee_ext(n)->h.absorb_done = 0;   // ftColl_8007AF10: the magnet's physics ask for its centre again
        }
        sim_step(&s_sim, in);
        w = &s_sim.world;
        for (u32 k = 0; k < w->hitlog.n; k++) {
            const HitEvent *ev = &w->hitlog.ev[k];
            if (ev->victim != ni) continue;
            if (ev->kind == SM_HEV_ABSORB) r.absorbed = true;
            if (ev->kind == SM_HEV_HIT) r.hit = true;
        }
        if (w->entities[ni].sm.id == 369) r.magnet_hit = true;   // ftNs_MS_SpecialLwHit (OnAbsorb)
    }
    n = &w->entities[ni];
    r.percent = n->fighter.percent;
    r.facing = n->posture.facing;
    for (s32 k = 0; k < w->nentities; k++)
        if (w->entities[k].kind == SM_KIND_ARTICLE && !w->entities[k].link.freed) r.lasers++;
    return r;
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
    if (melee_match_begin(&a, err, sizeof err)) { fail("setup", err); return 1; }
    s32 fox = melee_match_add_char(&a, MELEE_FT_FOX), ness = melee_match_add_char(&a, MELEE_FT_NESS);
    if (fox < 0 || ness < 0 || melee_match_set_stage(&a, "last", err, sizeof err)) { fail("setup", "chars or stage"); return 1; }
    melee_match_end(&a);

    Result on = run(&a, fox, ness, HELD_UP), off = run(&a, fox, ness, NONE), mag = run(&a, fox, ness, MAGNET);
    char buf[160];
    if (!on.absorbed) fail("absorber", "no absorb event on Ness");
    if (on.hit) fail("absorber", "the laser hit Ness through the absorber");
    if (on.lasers != 0) fail("absorber", "the laser is still out");
    if (!(on.percent < 30.0F)) {
        snprintf(buf, sizeof buf, "Ness's percent %.2f: not healed", on.percent);
        fail("absorber", buf);
    }
    if (on.facing != -1) fail("absorber", "Ness didn't turn toward the laser");
    if (!off.hit || off.absorbed) fail("control", "without the absorber the laser should hit Ness");
    if (!mag.absorbed || mag.hit || !mag.magnet_hit || !(mag.percent < 30.0F))
        fail("magnet", "Ness's PSI Magnet (melee_ft_ness.c) should take the laser into SpecialLwHit and heal him");
    printf("%s: absorbed %d hit %d percent %.2f facing %d | control hit %d percent %.2f | magnet absorbed %d hit-state %d "
           "percent %.2f\n", s_fail ? "FAIL" : "PASS", on.absorbed, on.hit, on.percent, on.facing, off.hit, off.percent,
           mag.absorbed, mag.magnet_hit, mag.percent);
    return s_fail ? 1 : 0;
}
