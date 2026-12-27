// melee_ucf — the UCF 0.84 option (melee_ucf.c, research/ui/controls_plan.md 4.2.1) reaches the sim from the player's input
// options: a Fox on Final Destination, standing facing right, flicks the stick left through the tilt-turn zone (one tick at
// -30, then -80), and a raw stick of (80, 4) is read.
// Checks:
//   - with the options all default (zero: the game's own, which for UCF is on, as Slippi plays) the flick is a dashback (Dash
//     on the -80 tick) and (80, 4) reads 1.0;
//   - with UCF set off it is a slow Turn (no Dash that tick) and (80, 4) reads 0.9875; set on, as the default;
//   - a room rule forcing UCF off (sm_inopts_apply_rule) over a player who has it on gives the vanilla result, one forcing
//     the game default gives UCF;
//   - the trace harnesses' pin (sm_inopts_pin_recorded) turns a default player's UCF off and leaves a set one alone.
// (Every UCF rule against the game, both ways: the tests/melee/ucf suite entries.)
//
//   melee_ucf [--iso melee.iso]
// SKIPs (passes) without the disc.
#include <stdio.h>
#include <string.h>

#include "melee_game.h"
#include "melee_specials.h"
#include "sm_inopts.h"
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

typedef struct Result { s32 state_flick; f32 stick_card; } Result;

static Result run(const MatchAssets *a, s32 fox, const SmInputOpts *o)
{
    Result r = { -1, 0.0F };
    sim_init(&s_sim, a, 0, 2 + MELEE_ITEM_SLOTS);
    sim_set_input_opts(&s_sim, 0, o);
    World *w = &s_sim.world;
    w->tick = (u32)-1;
    Entity *e = melee_spawn_fighter(w, (CharId)fox, 0, v3(0.0F, 0.0F, 0.0F), 1);
    if (!e) return r;
    melee_ext(e)->in.disabled = 0;
    player_add_body(w, e, SM_BODY_LEADER);
    s32 ei = (s32)(e - w->entities);
    for (s32 t = 0; t < 140; t++) {
        InputRaw in[1];
        memset(in, 0, sizeof in);
        if (t == 80) in[0].stick_x = -30;           // standing (landed from the spawn's fall), facing right: the tilt zone
        if (t >= 81 && t < 100) in[0].stick_x = -80;
        if (t == 120) in[0].stick_x = 80, in[0].stick_y = 4;
        sim_step(&s_sim, in);
        w = &s_sim.world;
        const Entity *f = &w->entities[ei];
        if (t == 81) r.state_flick = f->sm.id;
        if (t == 120) r.stick_card = melee_cext(f)->in.lstick[0][0];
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

    SmInputOpts def = { 0 }, off = { 0 }, on = { 0 }, forced = { 0 }, room_default = { 0 };
    sm_inopts_set(&off, SM_INOPT_UCF, SM_INV_OFF);
    sm_inopts_set(&on, SM_INOPT_UCF, SM_INV_ON);
    SmInputRule rule;
    sm_inrule_init(&rule, SM_INRULE_CHOOSE);
    sm_inrule_set(&rule, SM_INOPT_UCF, SM_INRULE_FORCE, SM_INV_OFF);
    forced = on;
    sm_inopts_apply_rule(&forced, &rule);
    sm_inrule_set(&rule, SM_INOPT_UCF, SM_INRULE_DEFAULT, 0);
    room_default = off;
    sm_inopts_apply_rule(&room_default, &rule);

    Result rd = run(&a, fox, &def), roff = run(&a, fox, &off), ron = run(&a, fox, &on);
    Result rf = run(&a, fox, &forced), rr = run(&a, fox, &room_default);
    check(rd.state_flick == MS_DASH, "default: the flick through the tilt zone is a dashback (UCF on by default)");
    check(rd.stick_card == 1.0F, "default: (80, 4) reads 1.0 (UCF's cardinals)");
    check(roff.state_flick == MS_TURN, "UCF off: the flick is a slow Turn");
    check(roff.stick_card == 0.9875F, "UCF off: (80, 4) reads 0.9875");
    check(ron.state_flick == MS_DASH && ron.stick_card == 1.0F, "UCF on: as the default");
    check(rf.state_flick == MS_TURN && rf.stick_card == 0.9875F, "a room forcing UCF off over a player's on: vanilla");
    check(rr.state_flick == MS_DASH && rr.stick_card == 1.0F, "a room forcing the game default over a player's off: UCF");

    SmInputOpts pin_def = { 0 }, pin_on = on;
    sm_inopts_pin_recorded(&pin_def);
    sm_inopts_pin_recorded(&pin_on);
    check(!sm_inopts_flag(&pin_def, SM_INF_UCF, true), "the harness pin turns a default player's UCF off");
    check(sm_inopts_flag(&pin_on, SM_INF_UCF, true), "the harness pin leaves a set UCF alone");

    printf("%s: default state %d stick %.4f | off %d %.4f | on %d %.4f | forced off %d %.4f | room default %d %.4f\n",
           s_fail ? "FAIL" : "PASS", rd.state_flick, rd.stick_card, roff.state_flick, roff.stick_card, ron.state_flick,
           ron.stick_card, rf.state_flick, rf.stick_card, rr.state_flick, rr.stick_card);
    return s_fail ? 1 : 0;
}
