// core_inopts — the players' sim-side input options and the room's rules over them (sm_inopts.h,
// research/ui/controls_plan.md §2, §6), no game data:
//   1. a zeroed SmInputOpts is every game's default; each option's get / set round-trips over its whole range, a value out of
//      range is refused, and a flag's "set" bit is what tells the game's default from off;
//   2. the text forms: parse / format round trips, names and value names, errors on unknown names or values;
//   3. sanitize drops what a bad wire byte or file could hold;
//   4. the room's rules: CHOOSE keeps, DEFAULT zeroes, FORCE sets; their text form; sanitize;
//   5. the Sim binds them per port for the match: sim_init zeroes them, sim_set_input_opts sets a port's, sm_entity_input_opts
//      reads a fighter's player's, sim_copy_context carries them to a second Sim, and none of it is in a snapshot (sim_save's
//      bytes are the same with and without options);
//   6. the harness's --input-opts parses P<n>:LIST.
//
//   build/core_inopts
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_harness.h"
#include "sm_inopts.h"
#include "sm_sim.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    if (!ok) s_fail++;
    printf("  %s  %s\n", ok ? "PASS" : "FAIL", what);
}

static Sim s_a, s_b;

int main(void)
{
    printf("values\n");
    SmInputOpts o;
    memset(&o, 0, sizeof o);
    check(sm_inopts_is_default(&o), "a zeroed SmInputOpts is the defaults");
    bool all = true;
    for (s32 i = 0; i < SM_INOPT_COUNT; i++) {
        check(sm_inopts_get(&o, (SmInOpt)i) == 0, sm_inopt_name((SmInOpt)i));
        for (s32 v = 0; v <= sm_inopt_max((SmInOpt)i); v++) {
            SmInputOpts t = o;
            all &= sm_inopts_set(&t, (SmInOpt)i, v) && sm_inopts_get(&t, (SmInOpt)i) == v;
            all &= (v == 0) == sm_inopts_is_default(&t);
        }
        SmInputOpts t = o;
        all &= !sm_inopts_set(&t, (SmInOpt)i, sm_inopt_max((SmInOpt)i) + 1) && !sm_inopts_set(&t, (SmInOpt)i, -1) && sm_inopts_is_default(&t);
    }
    check(all, "every option's values round-trip; out of range refused and nothing changed");
    sm_inopts_set(&o, SM_INOPT_TAP_JUMP, SM_INV_OFF);
    check(o.set == SM_INF_TAP_JUMP && o.on == 0 && !sm_inopts_flag(&o, SM_INF_TAP_JUMP, true), "tap jump off: set, value 0, effective off");
    check(sm_inopts_flag(&o, SM_INF_HOLD_BUFFER, true) && !sm_inopts_flag(&o, SM_INF_HOLD_BUFFER, false), "an unset flag is the game's default");
    sm_inopts_set(&o, SM_INOPT_TAP_JUMP, SM_INV_DEFAULT);
    check(sm_inopts_is_default(&o), "back to the default clears the bit");
    check(sm_inopts_buffer(&o, 10) == 10, "buffer 0: the game's");
    sm_inopts_set(&o, SM_INOPT_BUFFER, 3);
    check(sm_inopts_buffer(&o, 10) == 3, "buffer 3");

    printf("text\n");
    memset(&o, 0, sizeof o);
    char err[300], txt[300];
    check(sm_inopts_parse(&o, "buffer=3, hold=off,shorthop=on,tapjump=false,cstick_hold=on,ab_smash=1,ucf=default,cstick=tilt,sensitivity=low,layout=n64", err, sizeof err) == 0, "parse a full list");
    check(o.buffer == 3 && sm_inopts_get(&o, SM_INOPT_HOLD_BUFFER) == SM_INV_OFF && sm_inopts_get(&o, SM_INOPT_SHORTHOP_MACRO) == SM_INV_ON &&
              sm_inopts_get(&o, SM_INOPT_TAP_JUMP) == SM_INV_OFF && sm_inopts_get(&o, SM_INOPT_AB_SMASH) == SM_INV_ON &&
              sm_inopts_get(&o, SM_INOPT_UCF) == 0 && o.cstick == SM_CSTICK_TILT && o.sens == SM_SENS_LOW && o.layout == SM_LAYOUT_N64,
          "the parsed values");
    sm_inopts_format(&o, txt, sizeof txt);
    printf("    %s\n", txt);
    SmInputOpts back;
    memset(&back, 0, sizeof back);
    check(sm_inopts_parse(&back, txt, err, sizeof err) == 0 && !memcmp(&back, &o, sizeof o), "format then parse is the same bytes");
    SmInputOpts z;
    memset(&z, 0, sizeof z);
    check(!sm_inopts_format(&z, txt, sizeof txt)[0], "the defaults format as nothing");
    check(sm_inopts_parse(&z, "bufer=3", err, sizeof err) != 0, "an unknown name is an error");
    printf("    (%s)\n", err);
    check(sm_inopts_parse(&z, "buffer=31", err, sizeof err) != 0 && sm_inopts_parse(&z, "hold=maybe", err, sizeof err) != 0 &&
              sm_inopts_parse(&z, "cstick=sideways", err, sizeof err) != 0 && sm_inopts_parse(&z, "buffer", err, sizeof err) != 0,
          "bad values are errors");

    printf("sanitize\n");
    SmInputOpts bad = { 99, 0xFF, 0xFF, 77, 9, 5, 40, 11 };
    sm_inopts_sanitize(&bad);
    check(bad.buffer == 0 && bad.set == SM_INF_ALL && bad.on == SM_INF_ALL && !bad.cstick && !bad.sens && !bad.layout && !bad.pack_buffer && !bad.delay,
          "out-of-range fields zeroed, bits past the flags dropped");
    SmInputOpts onx = { 0, SM_INF_UCF, SM_INF_UCF | SM_INF_TAP_JUMP, 0, 0, 0, 0, 0 };
    sm_inopts_sanitize(&onx);
    check(onx.on == SM_INF_UCF, "an `on` bit without its `set` bit is dropped");

    printf("input delay\n");
    {
        SmInputOpts d;
        memset(&d, 0, sizeof d);
        check(sm_inopt_max(SM_INOPT_DELAY) == SM_INOPT_DELAY_MAX && SM_INOPT_DELAY_MAX == 10, "the input delay is 0..10 ticks");
        check(sm_inopts_parse(&d, "delay=6", err, sizeof err) == 0 && d.delay == 6 && !strcmp(sm_inopts_format(&d, txt, sizeof txt), "delay=6"),
              "delay=6 parses and formats");
        check(sm_inopts_parse(&d, "delay=11", err, sizeof err) != 0, "delay=11 is out of range");
        SmInputRule rd;
        sm_inrule_init(&rd, SM_INRULE_DEFAULT);
        check(!sm_inrule_own(SM_INOPT_DELAY) && !sm_inrule_sets(&rd, SM_INOPT_DELAY) && !sm_inrule_set(&rd, SM_INOPT_DELAY, SM_INRULE_FORCE, 3) &&
                  sm_inrule_parse(&rd, "delay=force:3", err, sizeof err) != 0,
              "a room has no rule over the input delay");
        SmInputOpts kd = d;
        sm_inopts_apply_rule(&kd, &rd);
        check(kd.delay == 6, "a room's DEFAULT rules keep the player's delay");
    }

    printf("room rules\n");
    SmInputRule r;
    sm_inrule_init(&r, SM_INRULE_NEW_ROOM);
    check(SM_INRULE_NEW_ROOM == SM_INRULE_CHOOSE && !sm_inrule_sets(&r, SM_INOPT_BUFFER), "a new room: players choose");
    SmInputOpts pl;
    memset(&pl, 0, sizeof pl);
    sm_inopts_parse(&pl, "buffer=5,hold=off,ucf=on,cstick=special", err, sizeof err);
    SmInputOpts kept = pl;
    sm_inopts_apply_rule(&kept, &r);
    check(!memcmp(&kept, &pl, sizeof pl), "CHOOSE keeps the player's");
    check(sm_inrule_parse(&r, "buffer=force:1,hold=default,tapjump=force:off,cstick=choose", err, sizeof err) == 0, "parse rules");
    check(sm_inrule_sets(&r, SM_INOPT_BUFFER) && sm_inrule_sets(&r, SM_INOPT_HOLD_BUFFER) && sm_inrule_sets(&r, SM_INOPT_TAP_JUMP) &&
              !sm_inrule_sets(&r, SM_INOPT_CSTICK) && !sm_inrule_sets(&r, SM_INOPT_UCF),
          "set by room: the forced and defaulted ones only");
    SmInputOpts ap = pl;
    sm_inopts_apply_rule(&ap, &r);
    check(ap.buffer == 1 && sm_inopts_get(&ap, SM_INOPT_HOLD_BUFFER) == 0 && sm_inopts_get(&ap, SM_INOPT_TAP_JUMP) == SM_INV_OFF &&
              sm_inopts_get(&ap, SM_INOPT_UCF) == SM_INV_ON && ap.cstick == SM_CSTICK_SPECIAL,
          "FORCE sets, DEFAULT zeroes, CHOOSE keeps");
    sm_inrule_format(&r, SM_INRULE_CHOOSE, txt, sizeof txt);
    printf("    %s\n", txt);
    SmInputRule r2;
    sm_inrule_init(&r2, SM_INRULE_CHOOSE);
    check(sm_inrule_parse(&r2, txt, err, sizeof err) == 0 && !memcmp(&r, &r2, sizeof r), "rules format then parse is the same bytes");
    check(sm_inrule_parse(&r2, "buffer=force:31", err, sizeof err) != 0 && sm_inrule_parse(&r2, "buffer=always", err, sizeof err) != 0 &&
              sm_inrule_parse(&r2, "nope=default", err, sizeof err) != 0,
          "bad rules are errors");
    SmInputRule rb;
    memset(&rb, 0x7F, sizeof rb);
    sm_inrule_sanitize(&rb);
    bool clean = true;
    for (s32 i = 0; i < SM_INOPT_COUNT; i++) clean &= rb.mode[i] == SM_INRULE_CHOOSE && rb.value[i] == 0;
    check(clean, "sanitize: unknown modes become CHOOSE");
    SmInputRule rf;
    sm_inrule_init(&rf, SM_INRULE_FORCE);
    rf.value[SM_INOPT_BUFFER] = 200;
    sm_inrule_sanitize(&rf);
    check(rf.mode[SM_INOPT_BUFFER] == SM_INRULE_DEFAULT && rf.mode[SM_INOPT_UCF] == SM_INRULE_FORCE, "sanitize: a forced value out of range becomes DEFAULT");

    printf("the buffer in a pack (research/ui/controls_plan.md §4.3.1)\n");
    {
        SmInputOpts q;
        memset(&q, 0, sizeof q);
        check(sm_inopts_parse(&q, "pack_buffer=game", err, sizeof err) == 0 && q.pack_buffer == SM_INOPT_PACKBUF_GAME &&
                  !strcmp(sm_inopts_format(&q, txt, sizeof txt), "pack_buffer=game"),
              "pack_buffer=game parses and formats back");
        check(sm_inopts_parse(&q, "pack_buffer=4", err, sizeof err) == 0 && q.pack_buffer == 4 && sm_inopts_parse(&q, "pack_buffer=32", err, sizeof err) != 0,
              "pack_buffer=4; past the game's own value refused");
        check(sm_inopt_pack_option(SM_INOPT_BUFFER) == SM_INOPT_PACK_BUFFER && sm_inopt_pack_option(SM_INOPT_UCF) < 0 &&
                  sm_inopt_pack_option(SM_INOPT_PACK_BUFFER) < 0,
              "only the buffer has an \"in a pack\" option");
        // the pack takes the buffer over: 0 is one frame, the game's own 0, frames as given; nothing taken over: unchanged
        static const struct { u8 buffer, pack, want; } kTake[] = { { 7, 0, 1 }, { 7, SM_INOPT_PACKBUF_GAME, 0 }, { 0, 5, 5 }, { 3, 1, 1 } };
        bool take = true;
        for (u32 i = 0; i < SM_ARRAY_COUNT(kTake); i++) {
            SmInputOpts t;
            memset(&t, 0, sizeof t);
            t.buffer = kTake[i].buffer, t.pack_buffer = kTake[i].pack;
            SmInputOpts u = t;
            sm_inopts_take_pack(&u, 0);
            take &= !memcmp(&u, &t, sizeof t);
            sm_inopts_take_pack(&t, SM_INOPT_BIT(SM_INOPT_BUFFER));
            take &= t.buffer == kTake[i].want && t.pack_buffer == kTake[i].pack;
            sm_inopts_take_pack(&t, SM_INOPT_BIT(SM_INOPT_BUFFER));
            take &= t.buffer == kTake[i].want;   // (idempotent)
        }
        check(take, "sm_inopts_take_pack: the buffer from pack_buffer (0: 1 frame, GAME: 0), idempotent; no controls: unchanged");
        // the room's buffer rule decides the buffer in a pack too; it has no rule of its own
        SmInputRule rr;
        sm_inrule_init(&rr, SM_INRULE_DEFAULT);
        check(rr.mode[SM_INOPT_PACK_BUFFER] == SM_INRULE_CHOOSE && sm_inrule_sets(&rr, SM_INOPT_PACK_BUFFER) && !sm_inrule_own(SM_INOPT_PACK_BUFFER),
              "a room of defaults: no rule of its own for the buffer in a pack, but \"set by room\" through the buffer's");
        check(!sm_inrule_set(&rr, SM_INOPT_PACK_BUFFER, SM_INRULE_FORCE, 3) && sm_inrule_parse(&rr, "pack_buffer=default", err, sizeof err) != 0,
              "a rule for the buffer in a pack itself is refused");
        sm_inrule_format(&rr, SM_INRULE_CHOOSE, txt, sizeof txt);
        check(!strstr(txt, "pack_buffer"), "the rules' text never names it");
        SmInputOpts t;
        memset(&t, 0, sizeof t);
        t.buffer = 6, t.pack_buffer = 4;
        SmInputOpts td = t;
        sm_inopts_apply_rule(&td, &rr);
        sm_inopts_take_pack(&td, SM_INOPT_BIT(SM_INOPT_BUFFER));
        check(td.buffer == 0, "the room's DEFAULT over a pack's buffer: the game's own");
        sm_inrule_init(&rr, SM_INRULE_CHOOSE);
        sm_inrule_set(&rr, SM_INOPT_BUFFER, SM_INRULE_FORCE, 8);
        SmInputOpts tf = t;
        sm_inopts_apply_rule(&tf, &rr);
        sm_inopts_take_pack(&tf, SM_INOPT_BIT(SM_INOPT_BUFFER));
        check(tf.buffer == 8, "the room's FORCE 8 over a pack's buffer: 8");
        sm_inrule_set(&rr, SM_INOPT_BUFFER, SM_INRULE_CHOOSE, 0);
        SmInputOpts tc = t;
        sm_inopts_apply_rule(&tc, &rr);
        sm_inopts_take_pack(&tc, SM_INOPT_BIT(SM_INOPT_BUFFER));
        check(tc.buffer == 4, "players choose: the player's buffer in a pack");
        SmInputRule rs;
        memset(&rs, 0, sizeof rs);
        rs.mode[SM_INOPT_PACK_BUFFER] = SM_INRULE_FORCE, rs.value[SM_INOPT_PACK_BUFFER] = 3;
        sm_inrule_sanitize(&rs);
        check(rs.mode[SM_INOPT_PACK_BUFFER] == SM_INRULE_CHOOSE && !rs.value[SM_INOPT_PACK_BUFFER], "sanitize: a rule of its own becomes CHOOSE");
    }

    printf("the Sim\n");
    // (a Sim without assets: only the step context and the World's header are used)
    s_a.magic = SIM_MAGIC;
    memset(s_a.input_opts, 0xEE, sizeof s_a.input_opts);
    MatchAssets none;
    match_assets_init(&none);
    sim_init(&s_a, &none, 1, 4);
    bool zero = true;
    for (s32 p = 0; p < SM_MAX_PORTS; p++) zero &= sm_inopts_is_default(sm_port_input_opts(&s_a.world, p));
    check(zero, "sim_init: every port's options are the defaults");
    size_t n = sim_state_size(&s_a);
    u8 *snap0 = malloc(n), *snap1 = malloc(n);
    sim_save(&s_a, snap0);
    sim_set_input_opts(&s_a, 1, &ap);
    sim_save(&s_a, snap1);
    check(!memcmp(snap0, snap1, n), "the options are not in a snapshot (World bytes unchanged)");
    check(!memcmp(sm_port_input_opts(&s_a.world, 1), &ap, sizeof ap) && sm_inopts_is_default(sm_port_input_opts(&s_a.world, 0)), "a port's own");
    check(sm_inopts_is_default(sm_port_input_opts(&s_a.world, -1)) && sm_inopts_is_default(sm_port_input_opts(&s_a.world, SM_MAX_PORTS)),
          "out-of-range ports read the defaults");
    Entity e;
    memset(&e, 0, sizeof e);
    e.fighter.port = 1;
    check(sm_entity_input_opts(&s_a.world, &e) == sm_port_input_opts(&s_a.world, 1), "a fighter reads its player's");
    s_b.magic = SIM_MAGIC;
    sim_init(&s_b, &none, 1, 4);
    sim_copy_context(&s_b, &s_a);
    check(!memcmp(s_b.input_opts, s_a.input_opts, sizeof s_a.input_opts), "sim_copy_context carries them");
    sim_load(&s_b, snap1);
    check(!memcmp(sm_port_input_opts(&s_b.world, 1), &ap, sizeof ap), "a snapshot loaded keeps the bound options");
    sim_set_input_opts(&s_a, 1, NULL);
    check(sm_inopts_is_default(sm_port_input_opts(&s_a.world, 1)), "NULL: back to the defaults");
    SmInputOpts insane = { 200, 0xFF, 0xFF, 200, 200, 200, 200, 9 };
    sim_set_input_opts(&s_a, 2, &insane);
    check(sm_port_input_opts(&s_a.world, 2)->buffer == 0 && sm_port_input_opts(&s_a.world, 2)->set == SM_INF_ALL, "bound values are sanitized");
    free(snap0);
    free(snap1);

    printf("harness\n");
    SmInputOpts hopts[SM_MAX_PORTS];
    memset(hopts, 0, sizeof hopts);
    u8 set = 0;
    check(harness_parse_input_opts("P2:buffer=4,ucf=off", hopts, &set, err, sizeof err) == 0 && set == 2 && hopts[1].buffer == 4 &&
              sm_inopts_get(&hopts[1], SM_INOPT_UCF) == SM_INV_OFF && sm_inopts_is_default(&hopts[0]),
          "--input-opts P2:buffer=4,ucf=off");
    check(harness_parse_input_opts("P9:buffer=4", hopts, &set, err, sizeof err) != 0 && harness_parse_input_opts("buffer=4", hopts, &set, err, sizeof err) != 0,
          "a bad port is an error");

    printf(s_fail ? "core_inopts: %d FAILED\n" : "core_inopts: all passed\n", s_fail);
    return s_fail ? 1 : 0;
}
