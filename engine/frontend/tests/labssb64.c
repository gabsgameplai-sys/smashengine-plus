// frontend_labssb64 — lab mode's Recent list and editor for SSB64 (SKIPs without the SSB64 ROM): Mario walks and jabs Fox in a plain
// Sim with the recorder on.
//
//   frontend_labssb64 [ROM]
//
//   1. the list names what the sim read: attributes ("ssb64.attr.walk_speed_mul", owner mario) and the jab's hitbox arguments
//      ("ssb64.move.<offset>.damage"), all described as editable with the commit key and owner the panel pushes;
//   2. the editor's range for each (ssb64_tune_range) holds its shipped value, and committing the described key and owner
//      with another value makes the sim read it (attributes: the block the sim reads; moves: Fox's damage after the jab);
//   3. a commit the key space refuses (an unknown index, NaN) is refused by sm_param_validate, so a room's commit path drops it.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "labctl.h"
#include "sm_imagepath.h"
#include "sm_param.h"
#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ssb64_tune.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static Sim s_sim;

static Entity *fighter(s32 port)
{
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++)
        if (s_sim.world.entities[i].kind == SM_KIND_FIGHTER && s_sim.world.entities[i].fighter.port == port) return &s_sim.world.entities[i];
    return NULL;
}

// A match with the recorder on; Mario jabs Fox (placed in reach) on ticks 3 and 4, then walks from tick 30.
static void play(MatchAssets *a, const ParamState *commits, bool record)
{
    sim_init(&s_sim, a, 0, 2 + 16);
    SimSlot slots[2] = { { 0, 0 }, { 1, 1 } };
    sim_start_match(&s_sim, slots, 2);
    sm_param_enable(record);
    sm_param_clear();
    for (int t = 0; t < 30; t++) sim_step_pads(&s_sim, (SmPad[2]){ { 0 } }, 2);
    Entity *m = fighter(0), *f = fighter(1);
    f->posture.pos = m->posture.pos;
    f->posture.pos.x += 70.0F * (f32)m->posture.facing;
    f->posture.pos_prev = f->posture.pos;
    f->coll.floor_line = m->coll.floor_line;
    f->posture.facing = -m->posture.facing;
    if (commits) s_sim.world.params = *commits;
    for (int t = 0; t < 60; t++) {
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        if (t == 3 || t == 4) pads[0].buttons = SM_PAD_A;
        if (t >= 30) pads[0].sx = 45;
        sim_step_pads(&s_sim, pads, 2);
    }
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    ssb64_match_begin(a);
    ssb64_match_add_char(a, 0);
    ssb64_match_add_char(a, 1);
    if (ssb64_match_set_stage(a, SSB64_GR_PUPUPU, err, sizeof err)) {
        printf("FAIL: stage: %s\n", err);
        return 1;
    }
    ssb64_match_end(a);

    printf("the Recent list\n");
    play(a, NULL, true);
    const f32 pct0 = fighter(1)->fighter.percent;
    static SmParamRec recs[512];
    const u32 n = sm_param_recent(recs, 512);
    u32 nattr = 0, nmove = 0, bad = 0, bad_range = 0;
    SmParamId walk_id = 0, dmg_id = 0;
    for (u32 i = 0; i < n; i++) {
        const SmParamId id = recs[i].id;
        if (sm_param_game(id) != SM_PARAM_GAME_SSB64) continue;
        char nm[96], ow[32];
        u32 key, own;
        const bool ed = lab_recent_describe(id, nm, sizeof nm, ow, sizeof ow, &key, &own);
        if (strncmp(nm, "ssb64.", 6) || (strcmp(ow, "mario") && strcmp(ow, "fox")) || !ed || own != sm_param_owner(id)) bad++;
        f32 lo, hi, ship;
        bool whole;
        if (!ssb64_tune_range(&s_sim.world, key, own, &lo, &hi, &ship, &whole) || ship < lo || ship > hi || lo >= hi) bad_range++;
        if (sm_param_table(id) == SM_PK_SSB64_ATTR) {
            nattr++;
            if (!strcmp(nm, "ssb64.attr.walk_speed_mul") && !strcmp(ow, "mario")) walk_id = id;
        } else {
            nmove++;
            if (strstr(nm, ".damage") && !strcmp(ow, "mario") && !strncmp(nm, "ssb64.move.", 11)) dmg_id = id;
        }
    }
    printf("  (%u attribute rows, %u move rows)\n", nattr, nmove);
    check(nattr >= 6 && nmove >= 5, "attributes and the jab's arguments are listed");
    check(bad == 0, "every row: named ssb64.*, owner a fighter, described as editable with its own key and owner");
    check(bad_range == 0, "every row's editor range holds its shipped value");
    check(walk_id != 0 && dmg_id != 0, "Mario's walk_speed_mul and the jab's damage are among them");

    printf("committing what the list describes\n");
    {
        char nm[96], ow[32];
        u32 key, own;
        lab_recent_describe(walk_id, nm, sizeof nm, ow, sizeof ow, &key, &own);
        static ParamState ps;
        memset(&ps, 0, sizeof ps);
        f32 lo, hi, ship;
        bool whole;
        ssb64_tune_range(&s_sim.world, key, own, &lo, &hi, &ship, &whole);
        sm_param_commit(&ps, key, own, ship * 2.0F);
        play(a, &ps, false);
        check(fabsf(FTAttributes_walk_speed_mul(ssb64_attr_now(&s_sim.world, fighter(0))) - ship * 2.0F) < 1e-5F, "the attribute row's key and owner: the sim reads the new value");
        lab_recent_describe(dmg_id, nm, sizeof nm, ow, sizeof ow, &key, &own);
        memset(&ps, 0, sizeof ps);
        sm_param_commit(&ps, key, own, 40.0F);
        play(a, &ps, false);
        printf("  (Fox %.0f%% -> %.0f%%)\n", (double)pct0, (double)fighter(1)->fighter.percent);
        check(fighter(1)->fighter.percent > pct0, "the damage row's key and owner: Fox takes more from the jab");
    }

    printf("refused commits\n");
    {
        f32 v = 1.0F;
        check(sm_param_validate(SM_PK(SM_PK_SSB64_ATTR, 0x7C), &v) == SM_PC_BAD_SYM, "a cosmetic attribute");
        check(sm_param_validate(SM_PK(SM_PK_SSB64_ATTR, 0x20), &(f32){ NAN }) == SM_PC_BAD_VALUE, "NaN");
        check(sm_param_validate(SM_PK(SM_PK_SSB64_MOVE, 14), &v) == SM_PC_BAD_SYM, "an unused move slot");
        check(sm_param_validate(SM_PK(SM_PK_SSB64_ATTR, 0x20), &v) == SM_PC_OK, "a tunable one is accepted");
    }
    sm_param_enable(false);
    sm_param_clear();
    match_assets_free(a);
    free(a);
    ssb64_rom_close();
    printf(s_fail ? "%d failures\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
