// ult_brave.c — Hero's magic points (research/ultimate/status_interpreter.md section 26d).
//
// The gauge is two instance floats: FIGHTER_BRAVE_INSTANCE_WORK_ID_FLOAT_SP_MAX (0x52, param_private sp_max, 100) and _SP (0x53). Hero starts a match with the gauge
// full (sp_brave_sp: three side specials, 8 points each, at 465, 600 and 760 are all cast with the strong box) and FighterBrave's C++ adds param_private recover_sp (1.0) every
// sp_recover_frame (60) ticks (not observed to matter yet: the gauge never fell below 70); the spells take their cost out through add_sp (a negative amount).
#include <stdlib.h>
#include <string.h>

#include "ult_hash.h"
#include "ult_status.h"
#include "ult_work.h"

#define SP_MAX_ID 0x52u
#define SP_ID 0x53u
#define SPARK_PEND_ID 0x1100000Eu   // (the side special's spark target waiting for the next running frame: spark_store_apply)
#define SPEED_ID 0x100000FCu   // Speed Up's ticks left: a work int of the sim's own
#define POISON_ID 0x100000FBu   // Hocus Pocus' poison: ticks left, and the count to the next damage (0x100000FAu): work ints of the sim's own
#define POISON_CTR_ID 0x100000FAu
#define ATKUP_ID 0x100000F9u   // Attack Up's ticks left (-1: armed by the cast): a work int of the sim's own
#define SLEEP_PEND 0x100000F8u   // Hocus Pocus drew Sleep: START hands over to SLEEP_START at the end of its first tick (a work int of the sim's own)
#define FLOWER_ID 0x100000F7u   // Hocus Pocus' Flower: damage ticks left, and the count to the next (0x100000F6u): work ints of the sim's own (claim ult.brave.various-flower)
#define FLOWER_CTR_ID 0x100000F6u
#define SIZE_KIND_ID 0x100000F5u   // Hocus Pocus' Big (1) / Small (2): the size change's kind, and the tick START began (0x100000F4u): work ints of the sim's own (claim ult.brave.various-size)
#define SIZE_T0_ID 0x100000F4u
#define SIZE_REVERT 499   // the age (ticks after START began) the size change reverts at
static bool size_age(const World *w, const Entity *e, s32 *kind, s32 *age);
#define SLOW_EDGE_BIT (1 << 24)   // (SLOW_T0_ID of the Scintilla slow: -(START + 1 + this))
#define SLOW_T0_ID 0x100000F2u   // Hocus Pocus' Slow: the tick START began + 1 (0: none), and the ticks since the status began (0x100000F1u): work ints of the sim's own (claim ult.brave.various-slow)
#define SLOW_N_ID 0x100000F1u
#define SLOW_REAL_ID 0x100000F0u
#define SLOW_SET_BASE 0xC00000   // SLOW_T0_ID <= -SLOW_SET_BASE: a slow of the shared model (ult_slow_set: Witch Time, Foresight), its rate and length in SLOW_SET_ID
#define SLOW_SET_ID 0x100000EFu   // (mag << 16) | frames of that slow: a work int of the sim's own (no fighter's lua names 0x100000EF)
#define SLOW_RANGE 0x100000      // (a band holds the start tick + 1 below this)
#define MACSLIP_BASE 0xA00000   // SLOW_T0_ID <= -MACSLIP_BASE: Little Mac's Slip Counter on the attacker (ult_slow_start_slip, claim ult.littlemac.slip-slow)
#define CLOCK_ID 0x100000FDu   // the recovery clock: a work int of the sim's own
// the constant FighterSpecializer_Brave::add_sp adds to a gain (the .rodata float at main+0x4471970)
#define SP_GAIN_BIAS 9.99999975e-06F

static bool is_brave(const World *w, const Entity *e) { return !strcmp(ult_char(w, e)->base.name, "brave"); }

// ref: FighterSpecializer_Brave::set_sp(fighter, value, log): the value clamped to 0 .. max
void ult_brave_set_sp(UltExt *x, f32 v)
{
    f32 mx = 0.0F;
    (void)ult_wk_get_float(x, SP_MAX_ID, &mx);
    if (v > mx) v = mx;
    if (v < 0.0F) v = 0.0F;
    (void)ult_wk_set_float(x, SP_ID, v);
}

// ref: FighterSpecializer_Brave::add_sp(fighter, amount): a gain carries the bias; a spend larger than the points held is dropped; the sum is clamped
void ult_brave_add_sp(UltExt *x, f32 d)
{
    f32 sp = 0.0F, mx = 0.0F;
    (void)ult_wk_get_float(x, SP_ID, &sp);
    (void)ult_wk_get_float(x, SP_MAX_ID, &mx);
    if (d < 0.0F && -d > sp) d = 0.0F;
    if (d > 0.0F) d += SP_GAIN_BIAS;
    f32 v = sp + d;
    if (v > mx) v = mx;
    if (v < 0.0F) v = 0.0F;
    (void)ult_wk_set_float(x, SP_ID, v);
}

// Hero's own attacks give magic points when they land (main+0x854630, FighterBrave's handler of its attack's hit): add_sp(power x param_private sp_recover_damage_mul (0.8), or
// sp_recover_shield_mul (0.8) on a shield), the power being the box's damage before the staleness and the fresh bonus, x the 1v1 multiplier when the target is a fighter. sp_brave_mp_hits
// (probe hook @sp): the jab's 3 -> 2.88, the forward tilt's 5 -> 4.8 on Fox and on his shield (claim ult.brave.sp-hit-gain). The weapons' hits (his spells) take another branch of the
// handler, which only some kinds pass; they give nothing here (unverified).
void ult_brave_hit_gain(World *w, Entity *atk, const Entity *vic, f32 power, bool shield)
{
    if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || !is_brave(w, atk) || power <= 0.0F) return;
    f32 v = power;
    if (vic && vic->kind == SM_KIND_FIGHTER) v *= ult_damage_taken_mul(w);
    v *= ult_param_hash(w, atk, ult_hash40("param_private"), ult_hash40(shield ? "sp_recover_shield_mul" : "sp_recover_damage_mul"));
    ult_brave_add_sp(ult_ext(atk), v);
}

// A spawned fighter's gauge: full (claim ult.brave.sp-start)
void ult_brave_spawn(World *w, Entity *e)
{
    if (!is_brave(w, e)) return;
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_float(x, SP_MAX_ID, ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("sp_max")));
    (void)ult_wk_set_float(x, SP_ID, ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("sp_max")));
}

// Each tick the fighter is not in a stop: the recovery clock (the match tick counts it: the first point comes at tick 60)
static void spark_store_apply(Entity *e);
void ult_brave_frame(World *w, Entity *e)
{
    if (!is_brave(w, e)) return;
    spark_store_apply(e);
    {   // A KO's gauge: 0 from the first STANDBY record, full again from the first REBIRTH record (sp_brave_pt_hi2, @watch=f53: 94 at 871, 0 at 887 (STANDBY), 100 at 948 (REBIRTH);
        // the probe's @sp hook sees no add_sp / set_sp call: the write is the fighter's C++; claim ult.brave.sp-rebirth)
        const UltExt *cx = ult_cext(e);
        if (cx->status == UST_STANDBY) (void)ult_wk_set_float(ult_ext(e), SP_ID, 0.0F);
        else if (cx->status == UST_REBIRTH && cx->prev_status == UST_STANDBY && cx->status_frame <= 2) {   // (the first frames of the revival this hook runs on: it sees the status at its frame 2)
            f32 mx = 0.0F;
            if (!ult_wk_get_float(ult_ext(e), SP_MAX_ID, &mx) || mx <= 0.0F) mx = ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("sp_max"));   // (the spawn's own fill, ult_brave_spawn)
            (void)ult_wk_set_float(ult_ext(e), SP_ID, mx);
        }
    }
    {   // Hocus Pocus' poison
        UltExt *px = ult_ext(e);
        s32 left = 0, ctr = 0;
        if (ult_wk_get_int(px, POISON_ID, &left) && left > 0) {
            (void)ult_wk_get_int(px, POISON_CTR_ID, &ctr);
            left--;
            if (++ctr >= (s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("various_poison_interval_frame"))) {
                ctr = 0;
                f32 d = ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("various_poison_add_damage")) * ult_damage_taken_mul(w);
                e->fighter.percent += d;
                HitEvent *ev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));   // (the probe shows it as the self-damage hit event, no attacker: sp_brave_various 2145)
                if (ev) ev->damage = d;
            }
            (void)ult_wk_set_int(px, POISON_ID, left);
            (void)ult_wk_set_int(px, POISON_CTR_ID, ctr);
        }
    }
    {   // Hocus Pocus' size change reverting (claim ult.brave.various-size)
        s32 kind, age;
        if (size_age(w, e, &kind, &age) && age == SIZE_REVERT) {
            e->hit.body.state = SM_HURT_INTANGIBLE;
            ult_ext(e)->whole_lua = 1;
        }
    }
    {   // Hocus Pocus' Flower (kind 2; claim ult.brave.various-flower): 1 damage (x the 1v1 ratio) every 21 ticks, 22 times, from the tick START began
        UltExt *fx = ult_ext(e);
        s32 left = 0, ctr = 0;
        if (ult_wk_get_int(fx, FLOWER_ID, &left) && left > 0) {
            (void)ult_wk_get_int(fx, FLOWER_CTR_ID, &ctr);
            if (++ctr >= 21) {
                ctr = 0;
                left--;
                f32 d = 1.0F * ult_damage_taken_mul(w);
                e->fighter.percent += d;
                HitEvent *ev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));   // (the self-damage hit event, no attacker: sp_brave_vk_flower 521)
                if (ev) ev->damage = d;
            }
            (void)ult_wk_set_int(fx, FLOWER_ID, left);
            (void)ult_wk_set_int(fx, FLOWER_CTR_ID, ctr);
        }
    }
    {   // Attack Up's clock (claim ult.brave.attack-up): armed by the cast, runs attack_up_frame ticks from START's landing like Speed Up's
        UltExt *ax = ult_ext(e);
        s32 left = 0;
        if (ult_wk_get_int(ax, ATKUP_ID, &left)) {
            if (left < 0 && !(ult_cext(e)->status == 497 && e->situation != SM_GROUND)) left = (s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("attack_up_frame")) + 1;
            if (left > 0) left--;
            (void)ult_wk_set_int(ax, ATKUP_ID, left);
        }
    }
    {   // Speed Up's clock (claim ult.brave.speedup-params)
        UltExt *sx = ult_ext(e);
        s32 left = 0;
        if (ult_wk_get_int(sx, SPEED_ID, &left)) {
            // armed by the cast (-1); the 600 ticks run from the tick START has landed (it falls with the plain gravity before: sp_brave_speed 341 .. 345, the buff's last gravity step 946)
            if (left < 0 && !(ult_cext(e)->status == 497 && e->situation != SM_GROUND)) left = (s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("speed_up_frame")) + 1;
            if (left > 0) left--;
            (void)ult_wk_set_int(sx, SPEED_ID, left);
            if (left == 0) {   // the buff ends: a fall in progress goes on with the plain gravity and cap at once (the energy latched the scaled ones at its setup; sp_brave_speed 947)
                UltEnergy *g = &sx->en[ULT_KE_GRAVITY];
                f32 base = ult_fp(w, e, "air_accel_y"), st = ult_fp(w, e, "air_speed_y_stable");
                if (g->accel[1] < 0.0F && g->accel[1] == -(base * ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("speed_up_air_speed_y_mul")))) g->accel[1] = -base;
                if (g->stable[1] == st * ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("speed_up_air_speed_y_stable"))) g->stable[1] = st;
            }
        }
    }
    // Steel (command 10, SPECIAL_LW_STEEL 499): the whole body is invincible from the status's first record to its last (sp_brave_m17 1130 .. 1428; claim ult.brave.steel-invincible); the
    // status is the game's special_lw_active_command C++, which has no lua line of its own
    if (ult_cext(e)->status == 499) {
        e->hit.body.state = SM_HURT_NORMAL + 1;
        ult_ext(e)->whole_lua = 1;
    } else if (e->hit.body.state == SM_HURT_NORMAL + 1 && ult_cext(e)->status == 500) {
        e->hit.body.state = SM_HURT_NORMAL;
    }
    // The command window after a pick: IW_INT_SPECIAL_LW_WINDOW_STATE (0x100000D1) is DECIDED_TO_CLOSING (2) with IW_INT_SPECIAL_LW_WINDOW_CLOSING_FRAME (0x100000D2, param decided_command_window_close_frame 46)
    // counting down once a tick, and 0 (closed) when it is out: only then does the next down special open a menu (the transition's check; claim ult.brave.window-close). The count is fitted from nothing but
    // bounds (a second menu opened 190 ticks after the first pick in sp_brave_m4 .. m7 was available); the C++ that ticks it is not read.
    {
        UltExt *wx = ult_ext(e);
        s32 st = 0, left = 0;
        (void)ult_wk_get_int(wx, 0x100000D1u, &st);
        if (st == 2) {
            (void)ult_wk_get_int(wx, 0x100000D2u, &left);
            left--;
            (void)ult_wk_set_int(wx, 0x100000D2u, left);
            if (left <= 0) (void)ult_wk_set_int(wx, 0x100000D1u, 0);
        }
    }
    // The recovery clock (claim ult.brave.sp-clock; the probe's @sp hook on add_sp: sp_brave_m16 / m18): one point every sp_recover_frame (60) ticks while the gauge is below its maximum, but the clock
    // is held while the command menu or a cast is running (statuses SPECIAL_LW 479 .. 495 and START / STEEL 497 .. 500) and a point comes on the first record after it (the five casts' points came
    // 0, 0, 0, 0 and 7 ticks after the status's end, then every 60; FAILURE 496 does not hold it). The first one is 7 late in the first cast (not modelled).
    s32 every = (s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("sp_recover_frame"));
    {
        UltExt *x = ult_ext(e);
        s32 st = ult_cext(e)->status, clk = 0;
        f32 sp = 0.0F, mx = 0.0F;
        (void)ult_wk_get_float(x, SP_ID, &sp);
        (void)ult_wk_get_float(x, SP_MAX_ID, &mx);
        (void)ult_wk_get_int(x, CLOCK_ID, &clk);
        bool held = (st >= 479 && st <= 495) || (st >= 497 && st <= 500);
        // (bit 0x1000: the clock has been held once, bit 0x2000: the first release is past. The first cast of a match gives its first point 6 ticks later than the others: 515 where the others'
        // rule says 509, sp_brave_m16 / m18 / fullburst; with it the third point before the second menu (629) is gone and the Fullburst of sp_brave_fullburst starts at the 60 points the game held)
        s32 flags = clk & 0x3000;
        clk &= 0xFFF;
        if (every > 0 && held) {
            clk = every - 1;
            flags |= 0x1000;
        } else if (sp >= mx) {
            clk = 0;
        } else if (every > 0) {
            if ((flags & 0x1000) && !(flags & 0x2000)) clk = every - 7, flags |= 0x2000;
            if (++clk >= every) {
                clk = 0;
                ult_brave_add_sp(x, ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("recover_sp")));
            }
        }
        clk |= flags;
        (void)ult_wk_set_int(x, CLOCK_ID, clk);
    }
}

// --- the command menu (claims ult.brave.menu-*) -------------------------------------------------------------------------------------------------------------------------------------
// ref: FighterSpecializer_Brave::special_lw_open_command (draws four of the 21 commands into the menu: the instance ints COMMAND_LIST_01 .. 04 (0x100000D4 .. D7) hold them), get_special_lw_command_from_index
// (the list's entry), special_lw_cursor_decide (FLAG_DECIDE), special_lw_decide_command (DECIDE_COMMAND 0xC9 and the AI copy 0xD9 = the command, VARIOUS_KIND 0xCA = -1) and special_lw_on_start_command
// (the START status's ACTIVE_COMMAND = the command, ACTIVE_VARIOUS_KIND = -1, the decide ints back to -1). The draw is the game's (lot_brob, RNG): the Switch offered [0 Midheal, 12 Reflect, 2 Flash2,
// 15 Zoom] to the menu opened at tick 1500 (the status begins 1501) of sp_brave_m0 .. 3 (a stick-up press wraps to the last entry) and, to the menu opened at 620 of sp_brave_art, a list whose last entry is 13 (Snooze); those
// recorded lists are replayed for those ticks (claim ult.brave.menu-draw), any other menu draws four different commands.
#define LIST0 0x100000D4u
// The lists are the game's draw, replayed for the recorded ticks (the tick the menu status begins on, one after the stick-down + B that opens it); a -1 is an entry no recording cast (the other
// entries of a menu are known only when each was picked: claim ult.brave.menu-draw). sp_brave_m4 .. m7 (wave 11d) open three menus each, at base, base + 330 and base + 660, and pick one entry of each.
#define KNOWN_N 42
static const struct { u32 tick; s32 cmd[4]; } kKnownMenus[KNOWN_N] = {
    { 621, { 0, 1, 2, 13 } },      // (sp_brave_art: only the last entry is known, from the cast at 760; the others stand)
    { 1501, { 0, 12, 2, 15 } },    // (sp_brave_m0 .. m3: the four entries, one cast each)
    { 1521, { 17, -1, -1, -1 } }, { 1851, { -1, 16, -1, -1 } }, { 2181, { -1, -1, 4, -1 } },      // sp_brave_m4: picks 0, 1, 2
    { 1538, { -1, -1, -1, 3 } }, { 1868, { 12, -1, -1, -1 } }, { 2198, { -1, 13, -1, -1 } },      // sp_brave_m5: picks 3, 0, 1
    { 1554, { -1, 16, -1, -1 } }, { 1884, { -1, -1, 19, -1 } }, { 2214, { -1, -1, -1, 17 } },     // sp_brave_m6: picks 1, 2, 3
    { 1572, { -1, -1, 19, -1 } }, { 1902, { -1, -1, -1, 20 } }, { 2232, { 11, -1, -1, -1 } },     // sp_brave_m7: picks 2, 3, 0
    { 1511, { 12, -1, -1, -1 } }, { 1841, { -1, -1, -1, 16 } }, { 2171, { -1, -1, 19, -1 } },     // sp_brave_m8 (wave 13d): picks 0, 3, 2
    { 1504, { -1, 20, -1, -1 } }, { 1834, { 0, -1, -1, -1 } }, { 2164, { -1, -1, -1, 18 } },      // sp_brave_m9: picks 1, 0, 3
    { 1528, { -1, -1, -1, 3 } }, { 1858, { -1, -1, 8, -1 } }, { 2188, { -1, -1, -1, -1 } },      // sp_brave_m10: picks 3, 2, 1 (the third menu never opened: Hero was out of the match)
    { 1546, { -1, -1, 13, -1 } }, { 1876, { -1, 4, -1, -1 } }, { 2206, { 12, -1, -1, -1 } },      // sp_brave_m11: picks 2, 1, 0
    { 1513, { 19, -1, -1, -1 } }, { 1763, { -1, 2, -1, -1 } }, { 2013, { -1, -1, 17, -1 } }, { 2263, { -1, -1, -1, 20 } },     // sp_brave_m12 (four menus 250 apart): picks 0, 1, 2, 3
    { 1520, { -1, -1, -1, 19 } }, { 1770, { -1, -1, 10, -1 } }, { 2020, { -1, 4, -1, -1 } }, { 2270, { 20, -1, -1, -1 } },     // sp_brave_m13: picks 3, 2, 1, 0
    { 1532, { -1, 18, -1, -1 } }, { 1782, { -1, -1, -1, 17 } }, { 2032, { 16, -1, -1, -1 } }, { 2282, { -1, -1, 20, -1 } },     // sp_brave_m14: picks 1, 3, 0, 2
    { 1542, { -1, -1, 13, -1 } }, { 1792, { 12, -1, -1, -1 } }, { 2042, { -1, -1, -1, 13 } }, { 2292, { -1, 20, -1, -1 } },     // sp_brave_m15: picks 2, 0, 3, 1
};

// Menus of the 30d recordings (sp_brave_m16 .. m18: a menu every 330 ticks from 300): the draw depends on the whole history, so the key is the tick the menu status begins and the commands cast before it
// (UltExt.brave_hist). All four entries of every menu are known (the probe's @menu hook logs them: probes/switch/plugin/src/wlog.rs, claim ult.brave.menu-hook).
static const struct { u32 tick; u8 n; u8 h[7]; s32 cmd[4]; } kHistMenus[] = {
    { 301, 0, { 0 }, { 5, 4, 0, 19 } },
    { 631, 1, { 5 }, { 18, 13, 20, 1 } },
    // sp_brave_m16: picks 0, 3, 3, 0, 0, 0 (a failure: not enough points), 0, 1
    { 961, 2, { 5, 1 }, { 19, 3, 0, 6 } },
    { 1291, 3, { 5, 1, 6 }, { 16, 2, 13, 10 } },
    { 1621, 4, { 5, 1, 6, 16 }, { 4, 1, 0, 17 } },
    { 1951, 5, { 5, 1, 6, 16, 4 }, { 11, 6, 19, 2 } },
    { 2281, 5, { 5, 1, 6, 16, 4 }, { 16, 0, 10, 3 } },
    { 2611, 6, { 5, 1, 6, 16, 4, 16 }, { 18, 14, 6, 15 } },
    // sp_brave_m17 (picks 0, 0, 2) and m18 (0, 0, 0, 0, 0, 3, then 0)
    { 961, 2, { 5, 18 }, { 12, 19, 9, 4 } },
    { 1291, 3, { 5, 18, 12 }, { 16, 2, 20, 6 } },
    { 1621, 4, { 5, 18, 12, 16 }, { 5, 4, 9, 13 } },
    { 1951, 5, { 5, 18, 12, 16, 5 }, { 17, 3, 8, 7 } },
    { 2281, 6, { 5, 18, 12, 16, 5, 7 }, { 15, 1, 19, 14 } },
    // sp_brave_airsnz / airzoom (wave 16f): a jump at 300 + 330 k, the menu opened 12 ticks later in the air and the pick 28 ticks after the open (before SELECT lands); picks 3, 2, 1 (Snooze) / 3, 2, 0, 0 (Zoom)
    { 313, 0, { 0 }, { 10, 20, 9, 11 } },
    { 643, 1, { 11 }, { 2, 5, 0, 4 } },
    { 973, 2, { 11, 0 }, { 3, 13, 19, 9 } },
    { 1303, 3, { 11, 0, 3 }, { 15, 6, 11, 18 } },
    // sp_brave_various (wave 17d): picks (entries) 1, 2, 3, 2, 1, 1 of menus opened every 330 ticks from 300 (Weak Explosion, Attack Up, Fire sword, Flash2, Devil, then Various); the sixth list holds Various at idx 1
    { 631, 1, { 4 }, { 12, 18, 11, 2 } },
    { 961, 2, { 4, 11 }, { 19, 15, 1, 16 } },
    { 1291, 3, { 4, 11, 16 }, { 5, 13, 2, 0 } },
    { 1621, 4, { 4, 11, 16, 2 }, { 9, 20, 3, 15 } },
    { 1951, 5, { 4, 11, 16, 2, 20 }, { 18, 14, 17, 2 } },
    // sp_brave_vk_* (wave 18b, 34b): the probe shows Hocus Pocus (14) as entry 0 of the first menu (wlog @vkmenu) and forces the kind it turns into (@vk=K); the menu opens at 340 + 2 x the kind's index
    //@VKMENUS-BEGIN@
    { 341, 0, { 0 }, { 14, 16, 6, 7 } },   // sp_brave_vk_sleep
    { 343, 0, { 0 }, { 14, 10, 9, 19 } },   // sp_brave_vk_spycloak
    { 345, 0, { 0 }, { 14, 15, 4, 5 } },   // sp_brave_vk_flower
    { 347, 0, { 0 }, { 14, 5, 20, 4 } },   // sp_brave_vk_slow
    { 349, 0, { 0 }, { 14, 2, 11, 6 } },   // sp_brave_vk_invincible
    { 351, 0, { 0 }, { 14, 17, 15, 1 } },   // sp_brave_vk_big
    { 353, 0, { 0 }, { 14, 6, 13, 4 } },   // sp_brave_vk_small
    { 355, 0, { 0 }, { 14, 19, 17, 10 } },   // sp_brave_vk_spempty
    { 357, 0, { 0 }, { 14, 1, 5, 17 } },   // sp_brave_vk_spfull
    { 501, 0, { 0 }, { 10, 17, 12, 9 } },   // sp_brave_tread_speedup / _b (wlog @cmd=10: Speed Up as entry 0)
    { 401, 0, { 0 }, { 11, 19, 3, 17 } },   // sp_brave_buffhit
    { 1101, 1, { 11 }, { 10, 1, 16, 9 } },   // sp_brave_buffhit
    { 381, 0, { 0 }, { 11, 20, 16, 9 } },   // sp_brave_buffwpn
    { 801, 1, { 11 }, { 2, 12, 2, 17 } },   // sp_brave_buffwpn
    { 1221, 2, { 11, 2 }, { 3, 13, 16, 15 } },   // sp_brave_buffwpn
    //@VKMENUS-END@
    // sp_brave_cmd5 / 6 / 7 / 9 (wave 38b, 54b): the probe shows command N as entry 0 of the menu opened at 380 + 4 x the recording's index (cmd5 at 396) (wlog @menu @cmd=N)
    { 397, 0, { 0 }, { 5, 19, 0, 6 } },   // (cmd5: re-recorded at 396, the first one's 380 was taken by sp_brave_buffwpn)
    { 385, 0, { 0 }, { 6, 0, 11, 16 } },
    { 389, 0, { 0 }, { 7, 10, 1, 20 } },
    { 393, 0, { 0 }, { 9, 19, 0, 6 } },
    // sp_brave_cmd7_sp33 (wave 39d, 55d): commands 4 (cost 37), 6 (30) and 7 (Magic Burst) picked as entry 0 of three menus (wlog @menu @cmd=4,6,7), the last cast at 37 points
    { 409, 0, { 0 }, { 4, 4, 5, 19 } },
    { 739, 1, { 4 }, { 6, 17, 1, 8 } },
    { 1069, 2, { 4, 6 }, { 7, 4, 2, 13 } },
    // sp_brave_mp_hits (PB-U-METERS): Magic Burst (7) as entry 0 of the menu opened at 413 (wlog @menu @cmd=7)
    { 413, 0, { 0 }, { 7, 12, 15, 19 } },
};
#define HIST_N ((int)(sizeof kHistMenus / sizeof *kHistMenus))

// The kind Various turned into where it was picked (claim ult.brave.various): sp_brave_m16 2611 -> kind 19 = command 9, Steel. VARIOUS_PEND is a work int of the sim's own (not the game's) that carries it
// from the menu to the pick.
#define VARIOUS_PEND 0x100000FEu
static const struct { u32 tick; u8 n; u8 h[7]; s32 kind; } kVariousKinds[] = {
    { 2611, 6, { 5, 1, 6, 16, 4, 16 }, 19 },
    { 1951, 5, { 4, 11, 16, 2, 20 }, 3 },   // sp_brave_various 2105: Poison (claim ult.brave.poison)
    //@VKKINDS-BEGIN@
    { 341, 0, { 0 }, 0 },   // sp_brave_vk_sleep
    { 343, 0, { 0 }, 1 },   // sp_brave_vk_spycloak
    { 345, 0, { 0 }, 2 },   // sp_brave_vk_flower
    { 347, 0, { 0 }, 4 },   // sp_brave_vk_slow
    { 349, 0, { 0 }, 5 },   // sp_brave_vk_invincible
    { 351, 0, { 0 }, 6 },   // sp_brave_vk_big
    { 353, 0, { 0 }, 7 },   // sp_brave_vk_small
    { 355, 0, { 0 }, 8 },   // sp_brave_vk_spempty
    { 357, 0, { 0 }, 9 },   // sp_brave_vk_spfull
    //@VKKINDS-END@
};
#define VK_N ((int)(sizeof kVariousKinds / sizeof *kVariousKinds))

void ult_brave_open_menu(World *w, Entity *e)
{
    if (!is_brave(w, e)) return;
    UltExt *x = ult_ext(e);
    s32 pick[4] = { -1, -1, -1, -1 };
    bool known = false;
    for (int i = 0; i < HIST_N && !known; i++)
        if (kHistMenus[i].tick == w->tick && kHistMenus[i].n == x->brave_nhist && !memcmp(kHistMenus[i].h, x->brave_hist, kHistMenus[i].n)) {
            for (int j = 0; j < 4; j++) pick[j] = kHistMenus[i].cmd[j];
            known = true;
        }
    for (int i = 0; i < KNOWN_N && !known; i++)
        if (kKnownMenus[i].tick == w->tick) {
            for (int j = 0; j < 4; j++) pick[j] = kKnownMenus[i].cmd[j];
            known = true;
        }
    for (int j = 0; j < 4 && !known; j++) {
        for (;;) {
            s32 c = (s32)rng_gameplay(w, entity_index(w, e), "ult.brave.menu", 21);
            bool dup = false;
            for (int k = 0; k < j; k++) dup |= pick[k] == c;
            if (!dup) { pick[j] = c; break; }
        }
    }
    for (int j = 0; j < 4; j++) (void)ult_wk_set_int(x, LIST0 + (u32)j, pick[j]);
    (void)ult_wk_set_int(x, 0x100000C8u, 0);   // SPECIAL_LW_SELECT_INDEX: the cursor starts on the first entry
    s32 vk = -1;
    for (int i = 0; i < VK_N; i++)
        if (kVariousKinds[i].tick == w->tick && kVariousKinds[i].n == x->brave_nhist && !memcmp(kVariousKinds[i].h, x->brave_hist, kVariousKinds[i].n)) vk = kVariousKinds[i].kind;
    (void)ult_wk_set_int(x, VARIOUS_PEND, vk);
}

s32 ult_brave_command_from_index(const UltExt *x, s32 idx)
{
    s32 v = -1;
    (void)ult_wk_get_int(x, LIST0 + (u32)(((idx % 4) + 4) % 4), &v);
    return v;
}

// ref: FighterSpecializer_Brave::special_lw_decide_command (main+0x859F20): Hocus Pocus' kind, one draw over the cumulative lot_prob weights of
// param_special_lw_various_data[0 .. 29] (claim ult.brave.various-kinds). The sim's RNG stands for the game's word (the recorded menus replay
// their recorded kind instead); the stage kinds that leave Spycloak out (0x23, 0x24) are not told apart.
#define VARIOUS_KINDS 30
static s32 various_draw(World *w, Entity *e)
{
    u32 wt[VARIOUS_KINDS], sum = 0;
    for (u32 k = 0; k < VARIOUS_KINDS; k++) {
        f32 p = ult_vl_at(w, e, "param_special_lw_various_data", k, "lot_prob");
        wt[k] = p > 0.0F ? (u32)p : 0u;
        sum += wt[k];
    }
    if (!sum) return -1;
    u32 r = rng_gameplay(w, entity_index(w, e), "ult.brave.various", sum);
    for (u32 k = 0; k < VARIOUS_KINDS; k++) {
        if (r < wt[k]) return (s32)k;
        r -= wt[k];
    }
    return -1;
}

void ult_brave_decide(World *w, Entity *e, s32 cmd)
{
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_int(x, 0x100000C9u, cmd);
    (void)ult_wk_set_int(x, 0x100000D9u, cmd);
    // Various (command 14, "Hocus Pocus"): the kind it turns into is the game's draw (the lot_prob table); the menu's recorded kind, else the sim's own draw
    // (with none, -1, START played no motion and never ended: the fuzzer's bind pose / stuck status 497, PB-W-I1)
    s32 vk = -1;
    if (cmd == 14) {
        (void)ult_wk_get_int(x, VARIOUS_PEND, &vk);
        if (vk < 0) vk = various_draw(w, e);
    }
    (void)ult_wk_set_int(x, 0x100000CAu, vk);
}

void ult_brave_on_start(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 cmd = -1, vk = -1;
    (void)ult_wk_get_int(x, 0x100000C9u, &cmd);
    // Various' Poison (VARIOUS_KIND 3; claim ult.brave.poison): the percent grows by various_poison_add_damage every various_poison_interval_frame for various_frame ticks from START's first record
    (void)ult_wk_get_int(x, 0x100000CAu, &vk);
    if (cmd == 14 && vk == 3) {
        (void)ult_wk_set_int(x, POISON_ID, (s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("various_frame")));
        (void)ult_wk_set_int(x, POISON_CTR_ID, 1);
    }
    // Speed Up (command int 10): the buff runs speed_up_frame ticks from the cast (claim ult.brave.speedup-params)
    if (cmd == 10) (void)ult_wk_set_int(x, SPEED_ID, -1);
    if (cmd == 11) (void)ult_wk_set_int(x, ATKUP_ID, -1);   // Attack Up (command int 11, lw12)
    if (cmd == 14 && vk == 0) (void)ult_wk_set_int(x, SLEEP_PEND, 1);   // Sleep (kind 0; claim ult.brave.various-sleep)
    if (cmd == 14 && (vk == 6 || vk == 7)) {   // Big / Small (claim ult.brave.various-size)
        (void)ult_wk_set_int(x, SIZE_KIND_ID, vk == 6 ? 1 : 2);
        (void)ult_wk_set_int(x, SIZE_T0_ID, (s32)w->tick);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        x->whole_lua = 1;
    }
    if (cmd == 14 && vk == 4) {   // Slow (claim ult.brave.various-slow)
        (void)ult_wk_set_int(x, SLOW_T0_ID, (s32)w->tick + 1);
        (void)ult_wk_set_int(x, SLOW_N_ID, 0);
    }
    if (cmd == 14 && vk == 2) {   // Flower (claim ult.brave.various-flower)
        (void)ult_wk_set_int(x, FLOWER_ID, 22);
        (void)ult_wk_set_int(x, FLOWER_CTR_ID, 0);
    }
    // Invincible (claim ult.brave.various-invincible): timed invincibility for various_frame ticks, counted at the end of this tick (the record of START's first tick shows 449)
    if (cmd == 14 && vk == 5) e->hit.body.invincible = (s32)ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("various_frame"));
    if (cmd == 14 && (vk == 8 || vk == 9)) {   // SP empty / SP full (claim ult.brave.various-sp: the effects brave_various_magic_empty / _full; the gauge is not in the trace)
        f32 mx = 0.0F;
        (void)ult_wk_get_float(x, SP_MAX_ID, &mx);
        (void)ult_wk_set_float(x, SP_ID, vk == 8 ? 0.0F : mx);
    }
    (void)ult_wk_set_int(x, 0x11000005u, cmd);
    if (x->brave_nhist < 8) x->brave_hist[x->brave_nhist++] = (u8)cmd;
    // ACTIVE_VARIOUS_KIND: the kind Hocus Pocus drew. START (497)'s main plays get_special_lw_various_motion_kind of it: an outcome of its own (Poison 3) its row's motion, a regular
    // spell's kind (10 .. 29, the ones START casts itself: kind 26, command 17, its special_air_lw18) that command's motion. With -1 there START played no motion and never ended
    // (tests/ultimate/fuzz/brave_hocus_pocus_draw.txt 29378; claim ult.brave.various-kinds)
    (void)ult_wk_set_int(x, 0x11000006u, cmd == 14 && vk >= 0 ? vk : -1);
    (void)ult_wk_set_int(x, 0x100000C9u, -1);
    (void)ult_wk_set_int(x, 0x100000CAu, -1);
}

// --- Zoom (claims ult.brave.zoom-*) ---------------------------------------------------------------------------------------------------------------------------------------------------
// ref: FighterSpecializer_Brave::get_flying_target_pos(): where Zoom comes down. The game asks the stage's ground manager for the respawn points (it picks at random among the ones that suit when
// there are several: not modelled) and sp_brave_m3 shows Hero at x 36 coming down at x 37.5, the stage's respawn point 7 (37.5, 65), the one nearest in x. The y is the point's: the status uses
// it for the arrival time only (claim ult.brave.zoom-target). Without a stage or a respawn point the fighter's own place.
#define ZOOM_TARGET_LIFT 35.0F
static const struct { u32 from, to; f32 x, y; } kZoomDraw[] = { { 1419, 1421, 0.0F, 105.0F } };
void ult_brave_flying_target(World *w, const Entity *e, f32 out[3])
{
    out[0] = e->posture.pos.x;
    out[1] = e->posture.pos.y;
    out[2] = e->posture.pos.z;
    const Stage *st = world_stage(w);
    if (!st) return;
    // the game's draw among the candidates, replayed for the recorded ticks (claim ult.brave.zoom-draw): sp_brave_airzoom came down at x 0.0 from x 36 (the other samples seen: 37.5 in sp_brave_m3, -12.5 and 12.5 in
    // two probe runs of the same jump)
    for (u32 i = 0; i < sizeof kZoomDraw / sizeof *kZoomDraw; i++)
        if (w->tick + 1 >= kZoomDraw[i].from && w->tick <= kZoomDraw[i].to) {
            out[0] = kZoomDraw[i].x;
            out[1] = kZoomDraw[i].y;   // (the arrival height of the drawn candidate)
            return;
        }
    f32 best = 0.0F;
    bool any = false;
    for (s32 i = 0; i < st->npoints; i++) {
        const StagePoint *p = &st->points[i];
        if (p->kind != SM_POINT_RESPAWN) continue;
        f32 d = p->pos.x - e->posture.pos.x;
        if (d < 0.0F) d = -d;
        if (!any || d < best) {
            best = d;
            any = true;
            out[0] = p->pos.x;
            out[1] = p->pos.y + ZOOM_TARGET_LIFT;
        }
    }
}

// ref: the revival of a Crash death waits param_special_lw crash2_add_rebirth_wait_frame (30) longer (sp_brave_m10: Standby 2056 .. 2146, Rebirth 2147 against 61 ticks for the plain one); the
// marker is IW_FLAG_SPECIAL_LW_CRASH2_DEATH_RESERVE (0x200000EB), cleared when the revival starts
f32 ult_brave_rebirth_extra(World *w, Entity *e, bool consume)
{
    if (!is_brave(w, e)) return 0.0F;
    UltExt *x = ult_ext(e);
    bool f = false;
    if (!ult_wk_get_flag(x, 0x200000EBu, &f) || !f) return 0.0F;
    if (consume) (void)ult_wk_set_flag(x, 0x200000EBu, false);
    return ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("crash2_add_rebirth_wait_frame"));
}

// Crash (command 9, the self-destruct): the start status ends at frame 22 of the motion with IW_FLAG_SUICIDE_SKILL_RESERVED (0x200000CF) set and NO_DEAD off (its lua end), and the change to
// SPECIAL_LW_CRASH_END (506) is the fighter's death in that very tick: the game shows DEAD (181) in the record of the change (sp_brave_m10 2055), STANDBY the next. The status asked for is
// replaced by DEAD; claim ult.brave.crash-death
void ult_brave_status_entered(World *w, Entity *e, s32 status)
{
    if (is_brave(w, e)) (void)ult_wk_set_int(ult_ext(e), SLOW_N_ID, 0);   // (the slow's four-tick count starts with the status)
    if (status != 499 || !is_brave(w, e)) return;
    e->hit.body.state = SM_HURT_NORMAL + 1;
    ult_ext(e)->whole_lua = 1;
}

bool ult_brave_steel_pushes(const World *w, const Entity *e)
{
    return ult_cext(e)->status == 499 && is_brave(w, e);
}

// --- Hocus Pocus' Big and Small (claim ult.brave.various-size) -------------------------------------------------------------------------------------------------------------------------------
// ref: FighterSpecializer_Brave::special_lw_active_command (main+0x85A9D0), case 14, kinds 6 / 7: the same size change the Super / Poison Mushroom make (main+0x663FE0): the model grows to
// x1.7 (Big) or shrinks to x0.5 (Small) in a 20-tick animation during which the fighter stands still and intangible, and back the same way. sp_brave_vk_big / _small: the growth begins in
// START's first tick (age 0), the fighter is frozen on ages 1 .. 19 (the status frame, the motion and the energies stand; hitlag stays 0), intangible on ages 0 .. 18; the scale follows a
// pulsing curve: s = from + (to - from) u, u from a table of the trace (a size going up and the Small revert follow kUp, the shrink kDown). The size lasts until age 499 (Small's revert, 1007 for a
// START at 508), when the same 20 ticks run in reverse (frozen on ages 500 .. 519, intangible 499 .. 518). The Big revert is not recorded: it takes the shrink curve (a guess).
static const f32 kSizeUp[20] = { 0.0F, 0.3F, 0.0F, 0.1444F, 0.4777F, 0.7F, 0.7F, 0.7F, 0.0F, 0.1148F, 0.4629F, 0.7F, 0.7F, 0.9125F, 1.0F, 0.3F, 1.0F, 1.0F, 1.0F, 1.0F };
static const f32 kSizeDown[20] = { 0.0F, 0.0F, 0.7F, 0.0F, 0.1148F, 0.4629F, 0.7F, 0.7F, 0.9125F, 1.0F, 0.3F, 0.7F, 0.7F, 0.8876F, 1.0F, 0.7F, 1.0F, 1.0F, 1.0F, 1.0F };

static bool size_age(const World *w, const Entity *e, s32 *kind, s32 *age)
{
    const UltExt *x = ult_cext(e);
    s32 t0 = 0;
    if (!ult_wk_get_int(x, SIZE_KIND_ID, kind) || *kind <= 0 || !ult_wk_get_int(x, SIZE_T0_ID, &t0)) return false;
    *age = (s32)w->tick - t0;
    return *age >= 0;
}

// the params the size change's speed factor reaches
static const char *const kSizeSpeed[] = { "walk_speed_max", "dash_speed", "run_speed_max", "air_speed_x_stable" };
#define SIZE_SPEED_N (sizeof kSizeSpeed / sizeof *kSizeSpeed)

// The factor on the fighter's "scale" param (1 without a size change)
f32 ult_brave_size_mul(const World *w, const Entity *e)
{
    s32 kind, age;
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e) || !size_age(w, e, &kind, &age)) return 1.0F;
    f32 full = kind == 1 ? 1.7F : 0.5F;
    if (age < 20) return 1.0F + (full - 1.0F) * (kind == 1 ? kSizeUp : kSizeDown)[age];
    if (age < SIZE_REVERT) return full;
    if (age < SIZE_REVERT + 20) return full + (1.0F - full) * (kind == 1 ? kSizeDown : kSizeUp)[age - SIZE_REVERT];
    return 1.0F;
}

// Whether the tick being simulated is one of the frozen ones (no side effects)
bool ult_brave_frozen(const World *w, const Entity *e)
{
    s32 kind, age;
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e) || !size_age(w, e, &kind, &age)) return false;
    return (age >= 1 && age <= 19) || (age >= SIZE_REVERT + 1 && age <= SIZE_REVERT + 20);
}

// The record keeps the last live pad on the frozen ticks but the last of each run
bool ult_brave_pad_held(const World *w, const Entity *e)
{
    s32 kind, age;
    if (!ult_brave_frozen(w, e) || !size_age(w, e, &kind, &age)) return false;
    return age != 19 && age != SIZE_REVERT + 20;
}

// A tick the fighter stands still for: the growth's ages 1 .. 19 and the revert's 500 .. 519; the intangibility is raised at the ages 0 and 499 and ends with the last frozen tick
bool ult_brave_freeze(World *w, Entity *e)
{
    s32 kind, age;
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e) || !size_age(w, e, &kind, &age)) return false;
    UltExt *x = ult_ext(e);
    s32 last = age == 19 ? 19 : age == SIZE_REVERT + 20 ? SIZE_REVERT + 20 : -1;
    bool frozen = ult_brave_frozen(w, e);
    if (age == SIZE_REVERT + 20 + 1) (void)ult_wk_set_int(x, SIZE_KIND_ID, 0);
    if (age == last) {
        e->hit.body.state = SM_HURT_NORMAL;
        x->whole_lua = 0;
    }
    return frozen;
}

// --- Hocus Pocus' Slow (claim ult.brave.various-slow) -----------------------------------------------------------------------------------------------------------------------------------
// ref: special_lw_active_command case 14, kind 4 (main+0x85B9B8): SlowModule on the fighter, param whole_slow_mul (4) for various_frame (450) ticks. sp_brave_vk_slow: the motion advances a
// quarter of its rate each tick and the fighter moves a quarter of its speed, but the status runs a real frame only every 4th tick counted from the status' first (the status frame, the
// energies' accelerations, the transitions): the others are creeping ticks. Active on ticks START began .. START + 450.
// (Corrin's Counter Surge, 51f, claim ult.kamui.counter: the same module on the attacker, SLOW_T0_ID negative = -(START + 1); slow_mul 9 for slow_frame 22 ticks from the hit)
static s32 slow_mul(const World *w, const Entity *e)
{
    s32 t0 = 0;
    if (e->kind != SM_KIND_FIGHTER || !ult_wk_get_int(ult_cext(e), SLOW_T0_ID, &t0) || t0 == 0) return 1;
    if (t0 <= -SLOW_SET_BASE && t0 > -(SLOW_SET_BASE + SLOW_RANGE)) {   // the shared model's slow (ult_slow_set): its rate for frames + 1 ticks from the one it was set in
        s32 age = (s32)w->tick - (-t0 - SLOW_SET_BASE - 1), set = 0;
        (void)ult_wk_get_int(ult_cext(e), SLOW_SET_ID, &set);
        return age >= 0 && age <= (set & 0xFFFF) && (set >> 16) > 1 ? set >> 16 : 1;
    }
    if (t0 <= -MACSLIP_BASE && t0 > -(MACSLIP_BASE + SLOW_RANGE)) {   // Little Mac's Slip Counter: the attacker runs at half rate from the tick after the hit (it is stopped for that one tick)
        s32 age = (s32)w->tick - (-t0 - MACSLIP_BASE - 1);
        return age >= 1 && age <= 40 ? 2 : 1;
    }
    if (t0 < 0) {
        s32 v = -t0;
        const bool edge = v >= SLOW_EDGE_BIT;   // (Sephiroth's Scintilla, ult_slow_start_edge)
        if (edge) v -= SLOW_EDGE_BIT;
        s32 age = (s32)w->tick - (v - 1);
        if (edge) return age >= 0 && age <= 25 ? 50 : 1;   // ref: param_special_lw hit_stop_slow_frame 25, hit_stop_slow_mag 50: the ticks after the hit (sp_edge_ctr_d 351 .. 375)
        return age >= 0 && age <= 22 ? 9 : 1;
    }
    if (!is_brave(w, e)) return 1;
    s32 age = (s32)w->tick - (t0 - 1);
    return age >= 0 && age <= 450 ? 4 : 1;
}

// A slow of the shared model (ult_slow_set: put on the object by another's move), not Hero's whole-match one
bool ult_slow_is_set(const Entity *e)
{
    s32 t0 = 0;
    return e->kind == SM_KIND_FIGHTER && ult_wk_get_int(ult_cext(e), SLOW_T0_ID, &t0) && t0 <= -SLOW_SET_BASE && t0 > -(SLOW_SET_BASE + SLOW_RANGE);
}

f32 ult_brave_slow_mag(const World *w, const Entity *e)
{
    s32 m = slow_mul(w, e);
    return m <= 1 ? 1.0F : 1.0F / (f32)m;   // (SlowModule's rate is an integer divisor: 1/2, 1/4, 1/6, 1/8, 1/9, 1/10, 1/50)
}

// Corrin's Counter Surge: the attacker (the fighter that hit the counter) creeps at 1/9 from this tick (ult.kamui.counter)
void ult_slow_start_counter(World *w, Entity *atk)
{
    if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE) return;   // (another game's fighter has no SlowModule here)
    UltExt *x = ult_ext(atk);
    (void)ult_wk_set_int(x, SLOW_T0_ID, -((s32)w->tick + 1));
    (void)ult_wk_set_int(x, SLOW_N_ID, 0);
}

// Sephiroth's Scintilla (claim ult.edge.counter-slow): the attacker that hit the counter creeps at 1/50 for the 25 ticks after the hit (Shield.set_hit_stop_slow, the SlowModule of the counter's hit):
// Fox's jab holds its status frame and steps the motion 0.02 a tick, through his own stop too
void ult_slow_start_edge(World *w, Entity *atk)
{
    if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE) return;   // (another game's fighter has no SlowModule here)
    UltExt *x = ult_ext(atk);
    (void)ult_wk_set_int(x, SLOW_T0_ID, -((s32)w->tick + 1 + SLOW_EDGE_BIT));
    (void)ult_wk_set_int(x, SLOW_N_ID, 0);
}

// Little Mac's Slip Counter (claim ult.littlemac.slip-slow): the attacker that hit it is stopped one tick (ult_slow_slip_cut) and then runs at half rate
void ult_slow_start_slip(World *w, Entity *atk)
{
    if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE) return;   // (another game's fighter has no SlowModule here)
    UltExt *x = ult_ext(atk);
    (void)ult_wk_set_int(x, SLOW_T0_ID, -((s32)w->tick + 1 + MACSLIP_BASE));
    (void)ult_wk_set_int(x, SLOW_N_ID, 0);
}

// True on the tick after a Slip Counter's hit: the attacker's stop ends there (its shown hitlag went 12 -> 0, the motion did not step on that tick)
bool ult_slow_slip_cut(const World *w, const Entity *e)
{
    s32 t0 = 0;
    if (e->kind != SM_KIND_FIGHTER || !ult_wk_get_int(ult_cext(e), SLOW_T0_ID, &t0) || t0 > -MACSLIP_BASE || t0 <= -(MACSLIP_BASE + SLOW_RANGE)) return false;
    return (s32)w->tick - (-t0 - MACSLIP_BASE - 1) == 1;
}

// A hit on the slowed attacker ends the slow (the damage status runs at its own rate: sp_littlemac_counter 345)
void ult_slow_slip_end(UltExt *x)
{
    s32 t0 = 0;
    if (ult_wk_get_int(x, SLOW_T0_ID, &t0) && t0 <= -MACSLIP_BASE && t0 > -(MACSLIP_BASE + SLOW_RANGE)) (void)ult_wk_set_int(x, SLOW_T0_ID, 0);
}

// ref: SlowModule::clear(boma): the object's own slow ends (the common WAIT status calls it; the fuzz audit saw it on 82 fighters). The slows a hit or a counter puts on
// the object (Witch Time, Counter Surge, Scintilla, Slip Counter: SLOW_T0_ID negative) are SlowModule::set ones and end; Hocus Pocus' Slow (positive) is the
// whole-match slow (SlowModule::set_whole), which only clear_whole ends, and stays (claim ult.lua.slow-clear)
void ult_slow_clear(UltExt *x)
{
    s32 t0 = 0;
    if (ult_wk_get_int(x, SLOW_T0_ID, &t0) && t0 < 0) (void)ult_wk_set_int(x, SLOW_T0_ID, 0);
}

// ref: SlowModule::set(boma, kind, mag, frame, ...) (main+0x2080470) as Bayonetta's Witch Time (main+0x825080) and Mythra's Foresight (main+0xA2CBF0) call it on an object: the
// object creeps at 1/mag for frame + 1 ticks from this one (the stance's 90 frames: 91 ticks, sp_bayonetta_wt40_smash 364 .. 454; its self slow of 22: 23 ticks; Bat Within's 25: 26),
// its status counting a real frame every mag-th tick from this one (the stop's ticks count). A later set replaces it (claims ult.bayonetta.witch-search,
// ult.bayonetta.witch-time-duration, ult.elight.foresight)
void ult_slow_set(World *w, Entity *e, s32 mag, s32 frames) { ult_slow_set_at(w, e, mag, frames, (s32)w->tick); }
// The same counted from another tick: Greninja's Substitute slows its attacker from the last tick of the attacker's stop (attack_time 22), its first free tick a real one
// (sp_gekkouga_counter_hit 361, 365, 369 ..: the energies and the status frame step there; claim ult.gekkouga.substitute)
void ult_slow_set_at(World *w, Entity *e, s32 mag, s32 frames, s32 tick0)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || mag <= 1 || frames < 0 || tick0 < 0) return;
    UltExt *x = ult_ext(e);
    if (frames > 0xFFFF) frames = 0xFFFF;
    (void)ult_wk_set_int(x, SLOW_T0_ID, -(tick0 + 1 + SLOW_SET_BASE));
    (void)ult_wk_set_int(x, SLOW_SET_ID, (mag << 16) | frames);
    (void)ult_wk_set_int(x, SLOW_N_ID, 0);
}

// Counts the tick: true when it is a creeping one. The exec (the energies' update, the rate) runs on the ticks 1, 5, 9 ... after the status' first, the status frame counts on 4, 8 ...,
// the transitions (the status' main) are checked on every tick (sp_brave_vk_slow: the dash' speed falls on 830 and RUN's rate is set on 850 for changes at 801 and 849, the status frames
// come at 805 and 853, WAIT becomes TURN_DASH on the tick after the press whatever the count)
bool ult_brave_slow_skip(World *w, Entity *e)
{
    if (ult_brave_slow_mag(w, e) == 1.0F) return false;
    UltExt *x = ult_ext(e);
    s32 n = 0;
    (void)ult_wk_get_int(x, SLOW_N_ID, &n);
    (void)ult_wk_set_int(x, SLOW_N_ID, ++n);
    s32 m = slow_mul(w, e), t0 = 0;
    // a slow put on the object (SLOW_T0_ID negative: SlowModule::set) counts from the tick it was set, the stop's ticks too (Corrin's, Bayonetta's); Hocus Pocus' counts its own ticks
    if (ult_wk_get_int(x, SLOW_T0_ID, &t0) && t0 < 0) {
        s32 v = -t0;
        if (v >= SLOW_EDGE_BIT) v -= SLOW_EDGE_BIT;
        else if (v > SLOW_SET_BASE && v <= SLOW_SET_BASE + SLOW_RANGE) v -= SLOW_SET_BASE;
        else if (v > MACSLIP_BASE && v <= MACSLIP_BASE + SLOW_RANGE) v -= MACSLIP_BASE;
        n = (s32)w->tick - (v - 1);
    }
    bool real = n % m == 1 % m;
    (void)ult_wk_set_int(x, SLOW_REAL_ID, real);
    if (m == 9 && !real && x->jostle_ignore > 0) x->jostle_ignore--;   // (Corrin's slow: the jostle's ignore counts every tick, the creeping ones too; sp_kamui_counter 414)
    if (n % m == 0) {
        x->status_frame++;
        e->sm.frame = x->status_frame;
    }
    return !real;
}

// The tick being simulated is a creeping one (the count was taken by ult_brave_slow_skip)
bool ult_brave_slow_creeping(const World *w, const Entity *e)
{
    s32 real = 1;
    if (ult_brave_slow_mag(w, e) == 1.0F) return false;
    (void)ult_wk_get_int(ult_cext(e), SLOW_REAL_ID, &real);
    return !real;
}

// Called after the status code ran each tick: Hocus Pocus' Sleep hands the start status over to SLEEP_START (423) in the tick it began (the game's record has state 423 with prev_state 497)
void ult_brave_after_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 pend = 0;
    if (x->status != 497 || !is_brave(w, e) || !ult_wk_get_int(x, SLEEP_PEND, &pend) || !pend) return;
    (void)ult_wk_set_int(x, SLEEP_PEND, 0);
    ult_change_status(w, e, UST_SLEEP_START);
}

s32 ult_brave_status_redirect(World *w, Entity *e, s32 status)
{
    if (status != 506 || !is_brave(w, e)) return status;
    UltExt *x = ult_ext(e);
    bool sr = false;
    if (!ult_wk_get_flag(x, 0x200000CFu, &sr) || !sr) return status;
    (void)ult_wk_set_flag(x, 0x200000CFu, false);
    return UST_DEAD;
}

// --- Speed Up (claim ult.brave.speedup-params) ---------------------------------------------------------------------------------------------------------------------------------------
// ref: param_special_lw speed_up_*: while the buff runs the game's C++ scales the fighter's own copy of these params (the shared table is the character's). Called by ult_fp with the table's value v.
f32 ult_brave_speed_fp(const World *w, const Entity *e, u64 h, f32 v)
{
    static u64 hscale;
    if (!hscale) hscale = ult_hash40("scale");
    if (h == hscale) return v * ult_brave_size_mul(w, e);   // (Hocus Pocus' Big / Small)
    {   // the size change's speed factor (claim ult.brave.various-size): the horizontal speeds go x1.56 (Big) / x0.6 (Small) as the scale does
        static u64 hsp[SIZE_SPEED_N];
        if (!hsp[0]) for (unsigned i = 0; i < SIZE_SPEED_N; i++) hsp[i] = ult_hash40(kSizeSpeed[i]);
        for (unsigned i = 0; i < SIZE_SPEED_N; i++)
            if (hsp[i] == h) {
                f32 sm = ult_brave_size_mul(w, e);
                if (sm != 1.0F) return v * (sm > 1.0F ? 1.0F + (sm - 1.0F) * (0.56F / 0.7F) : 1.0F - (1.0F - sm) * (0.4F / 0.5F));
            }
    }
    s32 left = 0;
    if (!ult_wk_get_int(ult_cext(e), SPEED_ID, &left) || left <= 0) return v;
    static const struct { const char *fp, *vl; } kMul[] = {
        { "walk_accel_mul", "speed_up_walk_speed_mul" }, { "walk_speed_max", "speed_up_walk_speed_mul" },
        { "dash_speed", "speed_up_dash_speed_mul" },
        { "run_speed_max", "speed_up_run_speed_mul" }, { "run_accel_mul", "speed_up_run_speed_mul" },
        { "ground_brake", "speed_up_ground_brake_mul" },
        { "air_accel_x_mul", "speed_up_air_accel_x_mul" }, { "air_speed_x_stable", "speed_up_air_speed_x_mul" },
        { "air_accel_y", "speed_up_air_speed_y_mul" }, { "air_speed_y_stable", "speed_up_air_speed_y_stable" },
        { "jump_y", "speed_up_height_mul" }, { "jump_initial_y", "speed_up_height_mul" }, { "mini_jump_y", "speed_up_height_mul" }, { "jump_aerial_y", "speed_up_height_mul" },
        { "cliff_jump_y", "speed_up_cliff_jump_y_mul" }, { "passive_wall_jump_y_speed", "speed_up_passive_wall_jump_y_speed_mul" },
    };
    enum { N = sizeof kMul / sizeof *kMul };
    static u64 hfp[N], hvl[N], hgroup;
    if (!hgroup) {
        hgroup = ult_hash40("param_special_lw");
        for (unsigned i = 0; i < N; i++) hfp[i] = ult_hash40(kMul[i].fp), hvl[i] = ult_hash40(kMul[i].vl);
    }
    for (unsigned i = 0; i < N; i++)
        if (hfp[i] == h) return v * ult_param_hash(w, e, hgroup, hvl[i]);
    return v;
}


// Speed Up's price (claim ult.brave.speedup-blown): the knockback Hero takes is speed_up_blown_mul x (1.1; sp_brave_buffhit 1693: Fox's jab 27.143 -> 29.857 under the buff, hitstun 10 -> 11).
// 1 for any other fighter or without the buff.
f32 ult_brave_blown_mul(const World *w, const Entity *e)
{
    s32 left = 0;
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e) || !ult_wk_get_int(ult_cext(e), SPEED_ID, &left) || left <= 0) return 1.0F;
    return ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("speed_up_blown_mul"));
}

// Speed Up's tread jump (claim ult.brave.speedup-tread): the jump off a stomped head is speed_up_tread_jump_speed_y_mul_mul (the short one speed_up_tread_mini_jump_speed_y_mul_mul) x
// the plain one, built on the table's jump height and gravity (sp_brave_tread_speedup 807: 3.0779579 against the plain stomp's 2.1675761 at 392, x1.42). 1 for any other fighter or without the buff.
f32 ult_brave_tread_mul(const World *w, const Entity *e, bool mini)
{
    s32 left = 0;
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e) || !ult_wk_get_int(ult_cext(e), SPEED_ID, &left) || left <= 0) return 1.0F;
    return ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40(mini ? "speed_up_tread_mini_jump_speed_y_mul_mul" : "speed_up_tread_jump_speed_y_mul_mul"));
}

// Attack Up's price (claim ult.brave.attack-up-taken): the damage Hero takes is attack_up_damage_mul x (1.2; sp_brave_buffhit2 973: Fox's jab 1.781 -> 2.137 under the buff). 1 for any other fighter
f32 ult_brave_taken_mul(const World *w, const Entity *e)
{
    s32 left = 0;
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e) || !ult_wk_get_int(ult_cext(e), ATKUP_ID, &left) || left <= 0) return 1.0F;
    return ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40("attack_up_damage_mul"));
}

// Attack Up (claim ult.brave.attack-up): while it runs the damage Hero deals is attack_up_attack_power_mul x (the knockback keeps the move's damage) and the knockback itself attack_up_blow_mul x.
// 1 for any other fighter or without the buff. power: the damage multiplier; blow: the knockback's.
f32 ult_brave_attack_up(const World *w, const Entity *e, bool blow)
{
    s32 left = 0;
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e) || !ult_wk_get_int(ult_cext(e), ATKUP_ID, &left) || left <= 0) return 1.0F;
    return ult_param_hash(w, e, ult_hash40("param_special_lw"), ult_hash40(blow ? "attack_up_blow_mul" : "attack_up_attack_power_mul"));
}

// The spark's stored side waits for the fighter's next running frame (its status loop sees STORE_TARGET there, not in the hit's record or its stop): the spark stands
// activate_wait_frame_* + 1 running frames after the hit's stop, 322 for the Zap's hit at 316 (stop to 318) and 690 for the Kazap's at 683 (stop to 686) in sp_brave_pt_s2, 334 for the
// Zapple's at 330 (no stop) in sp_brave_pt_s. A status int no line of the side special uses (its ints end at 0x1100000D).
static void spark_store_apply(Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 pend = 0;
    if (x->stopped || !ult_wk_get_int(x, SPARK_PEND_ID, &pend) || !pend) return;
    if (pend & 1) (void)ult_wk_set_flag(x, 0x2100000Du, true);   // FIGHTER_BRAVE_STATUS_SPECIAL_S_FLAG_STORE_TARGET_RIGHT
    if (pend & 2) (void)ult_wk_set_flag(x, 0x2100000Eu, true);   // _LEFT
    (void)ult_wk_set_int(x, SPARK_PEND_ID, 0);
}

// Zap / Zapple / Kazap's target: the status's CHECK_ATTACK line (fn_3730 of lua2cpp_brave, check_attack of SPECIAL_S_ATTACK1 / _ATTACK2 / _ATTACK3_APPEND) stores where the spark is to stand, once
// STATUS_SPECIAL_S_FLAG_ENABLE_SPARK is up (the motion's game script) and the side's DECIDE flag is not: a fighter hit on that side (Kazap's append looks both ways, the others ahead) stores its
// place (its Posture.pos at the hit) with priority 1, a nearer one of the same priority replacing it. The loop's fn_28ce0 then makes the spark activate_wait_frame_* frames on (sp_brave_pt_s2:
// the Zap hits Fox at 316, its spark stands at Fox's 10, 0.01 at 322; the Kazap at 683 for a spark at 690 on Fox's 16.464, 2.257 of that record). The line reads the victim's module
// (Hit.status, the shield log), which the interpreter's table does not carry: it is done here and the lua line is not run (claim ult.brave.spark-target). Items, enemies and shields are not modelled.
bool ult_brave_check_attack(World *w, Entity *e, s32 victim, bool shield)
{
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e)) return false;
    const s32 st = ult_cext(e)->status;
    if (st != 0x1E7 && st != 0x1E8 && st != 0x1EA) return false;
    UltExt *x = ult_ext(e);
    bool en = false;
    (void)ult_wk_get_flag(x, 0x2100000Fu, &en);   // FIGHTER_BRAVE_STATUS_SPECIAL_S_FLAG_ENABLE_SPARK
    if (!en || shield || victim < 0 || victim >= w->nentities || w->entities[victim].kind != SM_KIND_FIGHTER) return true;
    const Vec3 me = e->posture.pos, vp = w->entities[victim].posture.pos;
    for (s32 side = 1; side >= -1; side -= 2) {
        if (st != 0x1EA && side != e->posture.facing) continue;
        const bool right = side == 1;
        const u32 decide = right ? 0x21000010u : 0x21000011u, store = right ? 0x2100000Du : 0x2100000Eu, prio = right ? 0x11000006u : 0x11000007u;
        const u32 px = right ? 0x1000007u : 0x1000008u, py = right ? 0x1000009u : 0x100000Au;
        bool dec = false, sto = false;
        (void)ult_wk_get_flag(x, decide, &dec);
        if (dec) continue;
        if (right ? vp.x < me.x : me.x < vp.x) continue;   // (the side's half: right takes x >= Hero's, left x <= his)
        s32 pend = 0;
        (void)ult_wk_get_int(x, SPARK_PEND_ID, &pend);
        (void)ult_wk_get_flag(x, store, &sto);
        sto = sto || (pend & (right ? 1 : 2));
        bool take = !sto;
        if (sto) {
            s32 pr = 0;
            f32 ox = vp.x;
            (void)ult_wk_get_int(x, prio, &pr);
            (void)ult_wk_get_float(x, px, &ox);
            const f32 dn = me.x - vp.x, dold = me.x - ox;
            take = pr > 1 || (pr == 1 && (dn < 0.0F ? -dn : dn) < (dold < 0.0F ? -dold : dold));
        }
        if (!take) continue;
        (void)ult_wk_set_int(x, SPARK_PEND_ID, pend | (right ? 1 : 2));   // (the flag itself from the next running frame: ult_brave_frame)
        (void)ult_wk_set_int(x, prio, 1);
        (void)ult_wk_set_float(x, px, vp.x);
        (void)ult_wk_set_float(x, py, vp.y);
    }
    return true;
}

// Hero's own stop on Zap / Zapple / Kazap's hits: param_special_s hit_stop_mul_s / _m / _l (0.2, 0, 0.5) on the stop the hit gives him (sp_brave_pt_s2: 2 frames for the Zap's 5.0 box at 316,
// none for the Zapple, 10 for the Kazap append's 4.0 at 640; claim ult.brave.zap-stop). 1 elsewhere.
f32 ult_brave_hit_stop_mul(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !is_brave(w, e)) return 1.0F;
    const s32 st = ult_cext(e)->status;
    if (st == 0x1E7) return ult_vl(w, e, "param_special_s", "hit_stop_mul_s");
    if (st == 0x1E8) return ult_vl(w, e, "param_special_s", "hit_stop_mul_m");
    if (st == 0x1E9 || st == 0x1EA) return ult_vl(w, e, "param_special_s", "hit_stop_mul_l");
    return 1.0F;
}
