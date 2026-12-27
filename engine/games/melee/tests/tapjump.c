// melee_tapjump — Melee's tap jump option (SmInputOpts SM_INF_TAP_JUMP, melee_tap_jump; research/ui/controls_plan.md §4.2)
// reaches the sim from the player's input options. A Fox on Final Destination, landed from the spawn and standing, runs one
// script per case; each case is run with the options all default (zero: the game's own, tap jump on), set on, set off, and
// with a room rule forcing it off over a player who has it on:
//   - ground: the stick flicked up jumps (KneeBend) with tap jump on, never with it off;
//   - X: X jumps either way;
//   - double jump: after an X jump, the stick flicked up in the air jumps again (JumpAerial) only with tap jump on; X does
//     either way;
//   - out of shield: in a held (digital) shield, the stick flicked up jumps (KneeBend) only with tap jump on; X does either
//     way, and so does the C-stick up (ftCo_800CB024's JumpInput_CStick: its own input, not gated by tap jump);
//   - up smash: from standing, the stick flicked up with A on the next tick is an up smash (AttackHi4) either way: with tap
//     jump on out of the KneeBend the flick started (the jump-cancelled up smash), with it off straight from Wait;
//   - running: the relaxed threshold of Dash / Run (fn_800CAF78) jumps only with tap jump on.
//
//   melee_tapjump [--iso melee.iso]
// SKIPs (passes) without the disc.
#include <stdio.h>
#include <string.h>

#include "melee_game.h"
#include "melee_specials.h"
#include "sm_inopts.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "sm_imagepath.h"

static Sim s_sim;
static int s_fail;

static void check(bool ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        s_fail++;
    }
}

enum { C_GROUND, C_X, C_AERIAL, C_AERIAL_X, C_GUARD, C_GUARD_X, C_GUARD_C, C_UPSMASH, C_RUN, C_COUNT };
static const char *kCase[C_COUNT] = { "ground", "x", "aerial", "aerial_x", "guard", "guard_x", "guard_c", "upsmash", "run" };

// One tick's input of case c at tick t (the script starts at tick 80, Fox standing).
static void script(s32 c, s32 t, InputRaw *in)
{
    memset(in, 0, sizeof *in);
    if (t < 80) return;
    switch (c) {
    case C_GROUND: if (t >= 80 && t < 84) in->stick_y = 80; break;
    case C_X: if (t == 80) in->buttons = SM_BTN_X; break;
    case C_AERIAL:
    case C_AERIAL_X:
        if (t == 80) in->buttons = SM_BTN_X;   // a full hop: X held through the squat
        if (t > 80 && t < 86) in->buttons = SM_BTN_X;
        if (t >= 100 && t < 104) {
            if (c == C_AERIAL) in->stick_y = 80;
            else if (t == 100) in->buttons = SM_BTN_X;
        }
        break;
    case C_GUARD:
    case C_GUARD_X:
    case C_GUARD_C:
        if (t < 110) in->buttons = SM_BTN_L, in->l_analog = 255;
        if (t >= 95 && t < 99) {
            if (c == C_GUARD) in->stick_y = 80;
            else if (c == C_GUARD_C) in->cstick_y = 80;
            else if (t == 95) in->buttons |= SM_BTN_X;
        }
        break;
    case C_UPSMASH:
        if (t >= 80 && t < 84) in->stick_y = 80;
        if (t == 81) in->buttons = SM_BTN_A;
        break;
    case C_RUN:
        if (t >= 80 && t < 120) in->stick_x = 80;   // dash, then run
        if (t >= 100 && t < 104) in->stick_y = 60;   // 0.75: past the relaxed threshold, the stick still right
        break;
    }
}

// The states case c visits in its window (t0 .. t0 + 8, from the input of interest): whether it jumped (KneeBend), double
// jumped (JumpAerial) and up smashed. The running case: knee, a jump before the stick went up; aerial, the relaxed jump.
typedef struct Result { bool knee, aerial, hi4; } Result;

static Result run(const MatchAssets *a, s32 fox, const SmInputOpts *o, s32 c)
{
    Result r = { false, false, false };
    sim_init(&s_sim, a, 0, 2 + MELEE_ITEM_SLOTS);
    sim_set_input_opts(&s_sim, 0, o);
    World *w = &s_sim.world;
    w->tick = (u32)-1;
    Entity *e = melee_spawn_fighter(w, (CharId)fox, 0, v3(0.0F, 0.0F, 0.0F), 1);
    if (!e) return r;
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    s32 ei = (s32)(e - w->entities);
    s32 t0 = c == C_AERIAL || c == C_AERIAL_X ? 100 : c == C_GUARD || c == C_GUARD_X || c == C_GUARD_C ? 95 : 80;
    for (s32 t = 0; t < 130; t++) {
        InputRaw in[1];
        script(c, t, &in[0]);
        sim_step(&s_sim, in);
        w = &s_sim.world;
        const Entity *f = &w->entities[ei];
        if (c == C_RUN) {
            if (t >= 80 && t < 100) r.knee |= f->sm.id == MS_KNEEBEND;
            if (t >= 100 && t < 108) r.aerial |= f->sm.id == MS_KNEEBEND;
        } else if (t >= t0 && t < t0 + 8) {
            r.knee |= f->sm.id == MS_KNEEBEND;
            r.aerial |= f->sm.id == MS_JUMPAERIALF || f->sm.id == MS_JUMPAERIALB;
            r.hi4 |= f->sm.id == MS_ATTACKHI4;
        }
    }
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
    if (melee_match_begin(&a, err, sizeof err)) { printf("FAIL setup: %s\n", err); return 1; }
    s32 fox = melee_match_add_char(&a, MELEE_FT_FOX);
    if (fox < 0 || melee_match_set_stage(&a, "last", err, sizeof err)) { printf("FAIL setup: fox or stage\n"); return 1; }
    melee_match_end(&a);

    SmInputOpts def = { 0 }, on = { 0 }, off = { 0 }, forced;
    sm_inopts_set(&on, SM_INOPT_TAP_JUMP, SM_INV_ON);
    sm_inopts_set(&off, SM_INOPT_TAP_JUMP, SM_INV_OFF);
    SmInputRule rule;
    sm_inrule_init(&rule, SM_INRULE_CHOOSE);
    sm_inrule_set(&rule, SM_INOPT_TAP_JUMP, SM_INRULE_FORCE, SM_INV_OFF);
    forced = on;
    sm_inopts_apply_rule(&forced, &rule);
    const SmInputOpts *opts[4] = { &def, &on, &off, &forced };
    static const char *kOpt[4] = { "default", "on", "off", "room forces off" };

    for (s32 c = 0; c < C_COUNT; c++) {
        for (s32 k = 0; k < 4; k++) {
            Result r = run(&a, fox, opts[k], c);
            bool tap = k < 2;   // default and on: the game's tap jump
            char what[128];
            printf("%-8s %-15s knee %d aerial %d hi4 %d\n", kCase[c], kOpt[k], r.knee, r.aerial, r.hi4);
            snprintf(what, sizeof what, "%s, tap jump %s", kCase[c], kOpt[k]);
            switch (c) {
            case C_GROUND: check(r.knee == tap, what); break;
            case C_X: check(r.knee, what); break;
            case C_AERIAL: check(r.aerial == tap, what); break;
            case C_AERIAL_X: check(r.aerial, what); break;
            case C_GUARD: check(r.knee == tap, what); break;
            case C_GUARD_X: check(r.knee, what); break;
            case C_GUARD_C: check(r.knee, what); break;
            case C_UPSMASH: check(r.hi4 && r.knee == tap, what); break;
            case C_RUN: check(!r.knee && r.aerial == tap, what); break;
            }
        }
    }
    printf("%s\n", s_fail ? "FAIL" : "PASS");
    return s_fail ? 1 : 0;
}
