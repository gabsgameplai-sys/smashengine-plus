// brawl_ft_yoshi.c — Yoshi's specials (brawl_uniq.h): Egg Lay (0x112 the tongue, 0x117 / 0x118 the swallow and the egg's laying;
// its victim's Yoshi_Egg status is brawl_grab.c's), Egg Roll (0x113 start, 0x119 loop, 0x11A end, 0x11B turn, 0x11C the hop),
// Egg Throw (0x114; the egg is brawl_art_yoshi.c's) and Yoshi Bomb (0x115 start, 0x11D / 0x11E the drop, 0x11F landing), and the
// double jump's armor (Jump_Aerial). The classes are ft_yoshi.rel's (module 95 in our dumps, named from the live vtables) but
// SpecialNSwallow's (sora_melee.rel); the constants are IC-Basic 4000+ of ftYoshiExtendParamAccesser (kYoshiParams,
// brawl_article.c; claim brawl.yoshi.params), read below by the byte offset of the block the code names ("blk(0, 0x2C)" is
// [[getData(4) + 0x7C] + 0x2C]). Read with tools/brawl_lift.py, checked against the Dolphin probe (tests/brawl/sp_yoshi_*).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_cliff.h"
#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum {
    Y_N = 0x112, Y_S_START = 0x113, Y_HI = 0x114, Y_LW = 0x115, Y_FINAL_START = 0x116, Y_SWALLOW = 0x117, Y_LAY = 0x118,
    Y_S_LOOP = 0x119, Y_S_END = 0x11A, Y_S_TURN = 0x11B, Y_S_HOP = 0x11C, Y_AIR_LW = 0x11D, Y_AIR_LW2 = 0x11E, Y_LW_LANDING = 0x11F,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static void on(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }
static f32 fabsf_(f32 v) { return v < 0.0F ? -v : v; }

// --- the constants ------------------------------------------------------------------------------------------------------

// ftYoshiExtendParamAccesser (m95:afa0): the block `b` (0 = [getData(4)+0x7C] .. 4 = +0x8C: data header words 31..35) at a byte
// offset is the floats' IC-Basic id 4000 + k, k counting the float slots in the order of the pointer table, or an int slot.
static s32 blk_ic(int b, u32 off)
{
    switch (b) {
    case 0:
        if (off >= 0x0C && off <= 0x58) return 4000 + (s32)(off - 0x0C) / 4;
        if (off >= 0x60 && off <= 0x90) return 4020 + (s32)(off - 0x60) / 4;
        if (off >= 0x98 && off <= 0xA0) return 4033 + (s32)(off - 0x98) / 4;
        return -1;
    case 1: return off <= 0x34 ? 4036 + (s32)off / 4 : -1;
    case 2: return off <= 0x08 ? 4050 + (s32)off / 4 : -1;
    case 3: return off <= 0x64 ? 4053 + (s32)off / 4 : -1;
    case 4: return off == 4 || off == 8 ? 4079 + (s32)(off - 4) / 4 : -1;
    default: return -1;
    }
}
static f32 blk(World *w, Entity *e, int b, u32 off)
{
    s32 ic = blk_ic(b, off);
    return ic < 0 ? 0.0F : icf(w, e, ic);
}
// the ints: block 0 +0 / +4 / +8 / +0x5C / +0x94 are IC-Basic 24000..24004, block 4 +0 24005
static s32 blki(World *w, Entity *e, int b, u32 off)
{
    s32 k = b == 4 ? 5 : off == 0 ? 0 : off == 4 ? 1 : off == 8 ? 2 : off == 0x5C ? 3 : 4;
    return brawl_ic_basic_i(w, e, 24000 + k);
}

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// --- Egg Roll (ftYoshiStatusUniqProcessSpecialS*) -----------------------------------------------------------------------
// RA-Basic 0 the frames left, 1 / 7 the egg shell's frames (m95:ff04), 2 its stretch (m95:100c4), 3 hits counted (m95:1080c),
// 4 the turn's dust, 6 the grounded frames in a row, 8 the status to go on to (-1 none); RA-Float 4 the speed at a turn's start,
// 5 the roll's angle, 6 the speed along the ground, 7 the turn's braking, 8 the facing to take (0 none).

// ref: m95:ff04 (the egg shell's visibility, a step of the model's visibility table a frame while RA-Bit 17 / 18 ask): only its work
// variables are kept (the shell is drawn from them: brawl_vfx / models)
static void shell_step(BrawlExt *x)
{
    bool b18 = ra_bit(x, 18);
    s32 r26 = x->ra_int[7], r27 = x->ra_int[1];
    if (b18) {
        r26 = x->ra_int[7] + 1, r27 = 0;
    } else if (ra_bit(x, 17)) {
        r27 = x->ra_int[1] + 1;
    }
    if (r27 >= 0 && r27 <= 13) {
        // Visibility.set(1, tbl_810a0c40[r27]): the shell blinks in over its 14 frames (claim brawl.yoshi.egg-visibility)
        static const u8 kShell[14] = { 0, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 1 };
        x->vis_sw1 = (u8)(kShell[r27] + 1);
        if (b18) {
            ra_set(x, 17, false), ra_set(x, 18, false);
            r27 = -1;
        }
    } else {
        ra_set(x, 17, false), ra_set(x, 18, false);
    }
    x->ra_int[1] = r27;
    x->ra_int[7] = r26;
}

// ref: m95:100c4: RA-Basic 2 counts 0 .. 4 (the stretch's frames; the node scale it sets is (1, 1, 1))
static void stretch_step(Entity *e)
{
    // ref: m95:100c4: Model.setNodeScale(2, {1, 1, 1}) with y times the table at m95 0x810A0C7C and z times 0x810A0C8C by RA-Basic 2
    // while it is 0 .. 3: y .65 .7 .8 1, z 1.1 1.35 1.3 1.2 (XRotN's z is the facing: the squash after a landing or a bounce);
    // RA-Basic 2 counts on to 4
    static const f32 kX[4] = { 0.65F, 0.7F, 0.8F, 1.0F }, kY[4] = { 1.1F, 1.35F, 1.3F, 1.2F };
    BrawlExt *x = brawl_ext(e);
    s32 t = x->ra_int[2];
    f32 sc[3] = { 1.0F, 1.0F, 1.0F };
    static const f32 zero[3] = { 0.0F, 0.0F, 0.0F };
    if (t >= 0 && t < 4) sc[1] = kX[t], sc[2] = kY[t], t++;
    brawl_node_override_ex(e, 1, 2, 0, zero, sc);
    x->ra_int[2] = t;
}

// ref: m95:10704: the roll's angle kept within one turn (Model.setNodeRotateX(3, degrees) is the egg's tumble: cosmetic)
static void roll_angle(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 a = x->ra_float[5];
    if (a < 0.0F) a += 6.2831855F;
    if (a > 6.2831855F) a -= 6.2831855F;
    x->ra_float[5] = a;
    static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    brawl_node_override(e, 3, 57.29578F * a, one);   // (the model's node 3, YRotN here: the egg rolls about the screen's axis)
}

// ref: m95:fdd8: the countdown (RA-Basic 0); true when it has run out
static bool roll_time_up(BrawlExt *x)
{
    s32 r4 = x->ra_int[0] - 1;
    bool up = r4 <= 0;
    if (up) r4 = 0;
    x->ra_int[0] = r4;
    return up;
}

// ref: m95:fe54: a press of B once IC 24002's share of the roll is gone (RA-Basic 0 < IC 24000 - IC 24001)
static bool roll_cancel(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    return x->ra_int[0] < blki(w, e, 0, 0) - blki(w, e, 0, 4) && (x->pad.trigger & brawl_button_mask(1)) != 0;
}

// ref: m95:101b8 (the shell put away on the way to the next roll status): the facing RA-Float 8 asks for
static void roll_leave(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->ra_float[8] != 0.0F) e->posture.facing = x->ra_float[8] > 0.0F ? 1 : -1;
    x->ra_float[8] = 0.0F;
}

// ref: m95:108cc: the roll's hitboxes (ids 0 and 1) hit with (int)(blk(0, 0x7C) * (blk(0, 0x78) + |speed|)), at least 1
static void roll_power(World *w, Entity *e)
{
    f32 s[2];
    sum_speed(brawl_ext(e), s);
    if (e->hit.hb[0].state == SM_HB_OFF) return;
    s32 p = (s32)(blk(w, e, 0, 0x7C) * (blk(w, e, 0, 0x78) + fabsf_(s[0])));
    if (p < 1) p = 1;
    for (int i = 0; i < 2; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = (f32)p;
}

// ref: m95:1080c
static void roll_hits(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 r29 = x->ra_int[3] + 1;
    if (r29 >= blki(w, e, 0, 0x94) && e->hit.hb[0].state != SM_HB_OFF) r29 = 0;
    x->ra_int[3] = r29;
}

// the wall the roll is facing (Ground.isTouch(4) with lr 1, else 2)
static bool wall_ahead(const Entity *e, f32 lr)
{
    return (e->coll.mask_curr & (lr == 1.0F ? SM_COLL_RWALL : SM_COLL_LWALL)) != 0;
}

static void clear_attacks(Entity *e)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].state = SM_HB_OFF;
}

static void to_air(World *w, Entity *e)
{
    brawl_set_situation(w, e, SM_AIR);
    brawl_ext(e)->correct = 5;
}

// The model's node rotation outlasts a status change (our override is cleared by one): put it back for the next roll status
static void node_keep(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    if (x->ra_float[5] != 0.0F) brawl_node_override(e, 3, 57.29578F * x->ra_float[5], one);
    // ... and the squash it last set (RA-Basic 2 has counted on past its table index)
    static const f32 kX[4] = { 0.65F, 0.7F, 0.8F, 1.0F }, kY[4] = { 1.1F, 1.35F, 1.3F, 1.2F }, zero[3] = { 0.0F, 0.0F, 0.0F };
    s32 t = x->ra_int[2] - 1;
    if (t >= 0 && t < 4) {
        f32 sc[3] = { 1.0F, kX[t], kY[t] };
        brawl_node_override_ex(e, 1, 2, 0, zero, sc);
    }
}

// The kinetic types of its own (ref: m95:144b8): 100 the roll on the ground (the stop energy from the summed speed, accelerating
// by IC 4008 along the facing up to IC 4010, braking IC 4009, at most IC 4011), 101 in the air (gravity from the fall, the control
// energy drifting at IC 4012 x the stick up to IC 4014 at most IC 4015 more)
static bool yoshi_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    switch (type) {
    case 100: {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F);
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        st->accel[0] = blk(w, e, 0, 0x2C) * (f32)e->posture.facing, st->accel[1] = 0.0F;
        st->stable[0] = blk(w, e, 0, 0x34), st->stable[1] = 0.0F;
        st->brake[0] = blk(w, e, 0, 0x30), st->brake[1] = 0.0F;
        st->limit[0] = blk(w, e, 0, 0x38), st->limit[1] = 0.0F;
        return true;
    }
    case 101: {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        BrawlEnergy *ct = &x->en[BRAWL_KE_CONTROL], *gr = &x->en[BRAWL_KE_GRAVITY];
        x->ctrl_mul = blk(w, e, 0, 0x98);
        ct->limit[0] = blk(w, e, 0, 0x48), ct->limit[1] = 0.0F;
        ct->stable[0] = blk(w, e, 0, 0x44), ct->stable[1] = 0.0F;
        gr->accel[1] = -blk(w, e, 0, 0x24);
        gr->limit[1] = blk(w, e, 0, 0x28);
        gr->stable[1] = blk(w, e, 0, 0x28);
        return true;
    }
    default: return false;
    }
}

// ref: SpecialSStart::initStatus (m95/0x8108BA2C): the start takes off even from the ground (the hop): situation air, correct 5;
// the facing the stick's sign (left on a neutral one); RA-Float 6 the roll's first speed: IC 4001 in the air, IC 4000 on the
// ground, times IC 4005 for a quick tap of the stick (its flick age under IC 4017)
static void s_start_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) to_air(w, e);
    f32 lr = x->pad.stick[0] > 0.0F ? 1.0F : -1.0F;
    e->posture.facing = lr > 0.0F ? 1 : -1;
    f32 f30 = air(e) ? blk(w, e, 0, 0x10) : blk(w, e, 0, 0x0C);
    if ((f32)x->pad.flick_nr[0] < blk(w, e, 0, 0x50)) f30 *= blk(w, e, 0, 0x20);
    x->ra_float[6] = f30;
    x->ra_int[0] = blki(w, e, 0, 0);
    x->ra_int[1] = x->ra_int[2] = -1;
    x->ra_int[3] = 0;
    x->ra_float[5] = 0.0F;
    x->ra_float[8] = 0.0F;
    x->ra_int[4] = x->ra_int[5] = x->ra_int[6] = 0;
    brawl_change_kinetic(w, e, 50);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, blk(w, e, 0, 0x14));
    x->en[BRAWL_KE_GRAVITY].accel[1] = -blk(w, e, 0, 0x24);
    on(x, BRAWL_KE_GRAVITY);
    // (the stop energy is reset but not switched on: the probe's SpecialSStart has it off)
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, f30 * lr, 0.0F);
    off(x, BRAWL_KE_STOP);
}

// ref: SpecialSStart::execFixPosCounter (0x8108BDF8)
static void s_start_fix(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY], *st = &x->en[BRAWL_KE_STOP];
    if (air(e)) {
        gr->accel[1] = -blk(w, e, 0, 0x24);
        gr->limit[1] = blk(w, e, 0, 0x28);
        gr->stable[1] = blk(w, e, 0, 0x28);
        x->ra_float[8] = 0.0F;
    } else {
        gr->speed[0] = gr->speed[1] = gr->accel[0] = gr->accel[1] = 0.0F;
        st->speed[0] = st->speed[1] = st->accel[0] = st->accel[1] = 0.0F;
        x->ra_float[8] = 0.0F;
        x->ra_int[6] = 0;
    }
}

// ref: SpecialSLoop::initStatus (0x8108C068)
static void s_loop_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) {
        x->correct = 1;
        brawl_change_kinetic(w, e, 100);
    } else {
        x->correct = 5;
        brawl_change_kinetic(w, e, 101);
    }
    brawl_gfx_common_flash(w, e, 35);   // ref: probe reqCommon 35 from this initStatus: the egg's yellow / white blink (claim brawl.yoshi.roll-blink)
    x->ra_int[8] = -1;
}

// ref: SpecialSLoop::execStatus (0x8108C1E4)
static void s_loop_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_float[8] = 0.0F;
    shell_step(x);
    stretch_step(e);
    roll_hits(w, e);
    roll_power(w, e);
    x->ra_float[5] += 0.25132743F * (blk(w, e, 0, 0x90) * fabsf_(x->ra_float[6]));
    roll_angle(e);
    if (roll_time_up(x)) x->ra_int[8] = 282;
    if (roll_cancel(w, e)) {
        x->ra_float[8] = 0.0F;
        x->ra_int[8] = 282;
    }
}

// ref: SpecialSLoop::execFixPosCounter (0x8108C390)
static void s_loop_fix(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    f32 lr = (f32)e->posture.facing, t4 = x->ra_float[6];
    bool ground = !air(e);
    if (ground) {
        f32 st = x->pad.stick[0];
        // a stick pushed the other way (more than IC 4014) while rolling on the ground turns it round
        if (x->ra_int[6] != 0 && s[0] != 0.0F && fabsf_(st) > blk(w, e, 0, 0x54)) {
            f32 f29 = st > 0.0F ? 1.0F : -1.0F;
            if (lr != f29) {
                clear_attacks(e);
                x->ra_float[8] = f29;
                x->ra_float[4] = s[0];
                x->ra_float[7] = -0.05F * s[0];
                x->ra_int[4] = 0;
                x->ra_int[8] = 283;
                roll_angle(e);
            }
        }
    }
    bool wall = wall_ahead(e, lr);
    f32 sy, sx;
    bool r21;
    if (wall) {
        x->ra_int[8] = 282;
        sy = blk(w, e, 0, 0x68);
        sx = s[0] * -blk(w, e, 0, 0x64);
        r21 = false;
    } else {
        sy = s[1], sx = s[0];
        r21 = ground;
        if (e->situation != x->ys_sit) {   // Situation.isSituationChanged
            if (!air(e)) {
                f32 t26 = fabsf_(s[1] * blk(w, e, 0, 0x6C));
                if (t26 < blk(w, e, 0, 0x70)) {   // lands to roll on: the ground loop's motion, the roll's speed kept
                    brawl_change_motion(w, e, 469, x->frame, 0.0F);
                    f32 f30 = t4;
                    if (fabsf_(t4) < 0.01F) f30 = 0.01F;
                    x->ra_float[5] += 0.25132743F * (blk(w, e, 0, 0x90) * fabsf_(f30));
                    roll_angle(e);
                    sy = 0.0F;
                    sx = f30 * lr;
                    r21 = true;
                } else {                          // bounces
                    f32 st = x->pad.stick[0];
                    sx = s[0];
                    if (fabsf_(st) > blk(w, e, 0, 0x54)) {
                        f32 f28 = st > 0.0F ? 1.0F : -1.0F;
                        e->posture.facing = f28 > 0.0F ? 1 : -1;
                        sx = blk(w, e, 0, 0x74) * fabsf_(st) * f28;
                    }
                    roll_angle(e);
                    sy = t26;
                    r21 = false;
                }
                x->ra_int[2] = 0;
            } else {                              // runs off an edge: the air loop's motion
                brawl_change_motion(w, e, 472, x->frame, 0.0F);
                roll_angle(e);
                sy = s[1], sx = s[0];
                r21 = false;
            }
        }
    }
    x->ra_float[6] = fabsf_(sx);
    if (r21) {
        brawl_set_situation(w, e, SM_GROUND);
        x->correct = 1;
        brawl_change_kinetic(w, e, 100);
        x->en[BRAWL_KE_STOP].speed[0] = sx, x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        x->ra_int[6]++;
    } else {
        to_air(w, e);
        brawl_change_kinetic(w, e, 101);
        x->en[BRAWL_KE_CONTROL].speed[0] = sx, x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
        x->en[BRAWL_KE_GRAVITY].speed[1] = sy;
        x->ra_int[6] = 0;
    }
}

// ref: SpecialSEnd::initStatus (0x8108CCF0): on the ground the stop energy at IC 4034 (0.7) of the speed, in the air that with the
// vertical speed halved (IC 4035's 0.5) into the gravity energy
static void s_end_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (!air(e)) {
        brawl_change_kinetic(w, e, 6);
        x->en[BRAWL_KE_STOP].speed[0] = s[0] * blk(w, e, 0, 0x88), x->en[BRAWL_KE_STOP].speed[1] = s[1];
    } else {
        brawl_change_kinetic(w, e, 10);
        x->en[BRAWL_KE_STOP].speed[0] = s[0] * blk(w, e, 0, 0x88), x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        x->en[BRAWL_KE_GRAVITY].speed[1] = s[1] * blk(w, e, 0, 0x8C);
    }
    if (x->ra_float[8] != 0.0F) e->posture.facing = x->ra_float[8] > 0.0F ? 1 : -1;
    x->ra_float[8] = 0.0F;
}

// ref: SpecialSEnd::execFixPosCounter (0x8108CFFC): a change of situation redoes the base kinetic
static void s_end_fix(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->situation != x->ys_sit) {
        if (!air(e)) brawl_change_kinetic(w, e, 6);
        else brawl_change_kinetic(w, e, 10);
    }
    x->ra_float[8] = 0.0F;
    if (air(e)) x->ra_int[6] = 0;
    // The egg breaks at frame 13 (SpecialSEnd's other thread: the shell off, Yoshi's body shown, the break's effect): the egg's tumble ends with
    // it, he comes out upright (game frames of the End; playtest 2026-10-23). Until then the shell still turns. Claim brawl.yoshi.roll-end-upright.
    if (x->frame >= 13.0F && x->nov[0].on) {
        x->nov[0].on = 0;
        x->ra_float[5] = 0.0F;
    }
}

// ref: SpecialSTurn::initStatus (0x8108D238)
static void s_turn_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) {
        x->correct = 1;
        brawl_change_kinetic(w, e, 100);
        x->en[BRAWL_KE_STOP].accel[0] = x->ra_float[7], x->en[BRAWL_KE_STOP].accel[1] = 0.0F;
    } else {
        x->correct = 5;
    }
    x->ra_int[8] = -1;
}

// ref: SpecialSTurn::execStatus (0x8108D3B0): the turn runs till the speed has reversed to more than 0.7 of what it was
static void s_turn_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    f32 t4 = x->ra_float[4];
    shell_step(x);
    stretch_step(e);
    x->ra_float[5] += 0.25132743F * blk(w, e, 0, 0x58);
    roll_angle(e);
    bool up = roll_time_up(x);
    if (up || roll_cancel(w, e)) {
        x->ra_int[8] = 282;
    } else if ((t4 > 0.0F && s[0] < 0.0F) || (t4 <= 0.0F && s[0] > 0.0F)) {
        if (fabsf_(s[0]) > 0.7F * fabsf_(t4)) {
            x->ra_int[8] = 281;
            roll_leave(e);
        }
    }
}

// ref: SpecialSTurn::execFixPosCounter (0x8108D82C)
static void s_turn_fix(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    bool touch = wall_ahead(e, s[0] > 0.0F ? 1.0F : -1.0F);
    bool ground = !air(e);
    f32 sx = s[0];
    if (touch) {   // a wall: thrown back at half the speed
        x->en[BRAWL_KE_STOP].speed[0] = s[0] * -blk(w, e, 0, 0x64), x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        to_air(w, e);
        x->ra_int[8] = 282;
        ground = false;
    } else if (ground) {
        // (stays rolling)
    } else {
        to_air(w, e);
        x->ra_int[8] = 281;
        roll_leave(e);
        x->ra_float[6] = fabsf_(s[0]);
    }
    if (ground) {
        x->correct = fabsf_(sx) > blk(w, e, 0, 0x60) ? 1 : 2;
        x->ra_int[4]++;
    }
}

// ref: SpecialAirSJump::initStatus (0x8108DDCC): the hop that opens the roll, in the air with the control energy at the roll's speed
static void s_hop_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx, sy;
    if (!air(e)) {
        sy = 0.0F;
        sx = x->ra_float[6] * (f32)e->posture.facing;
    } else {
        f32 s[2];
        sum_speed(x, s);
        sx = s[0], sy = s[1];
    }
    brawl_change_kinetic(w, e, 101);
    x->en[BRAWL_KE_CONTROL].speed[0] = sx, x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    x->en[BRAWL_KE_GRAVITY].speed[1] = sy;
    x->ra_int[8] = -1;
}

// ref: SpecialAirSJump::execStatus (0x8108DF90)
static void s_hop_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_float[8] = 0.0F;
    x->ra_int[6] = 0;
    x->ra_float[5] += 0.10471976F * blk(w, e, 0, 0x18);
    roll_angle(e);
    if (roll_time_up(x) || roll_cancel(w, e)) x->ra_int[8] = 282;
    shell_step(x);
    stretch_step(e);
}

// ref: SpecialAirSJump::execFixPosCounter (0x8108E0BC): the hop ends on the floor (a soft one goes on to the roll along it, a hard one
// bounces) or on a wall
static void s_hop_fix(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    f32 t3 = x->ra_float[6], lr = (f32)e->posture.facing, sx, sy, f31;
    if (wall_ahead(e, lr)) {
        x->ra_int[8] = 282;
        sx = s[0] * -blk(w, e, 0, 0x64);
        sy = blk(w, e, 0, 0x68);
        f31 = t3;
    } else {
        sx = s[0], sy = s[1], f31 = t3;
        if (!air(e)) {
            f32 t10 = fabsf_(s[1] * blk(w, e, 0, 0x6C));
            f32 f30 = lr;
            if (t10 < blk(w, e, 0, 0x70)) {
                x->correct = 1;
                sx = s[0];
                if (fabsf_(s[0]) < 0.01F) sx = 0.01F * lr;
                f32 st = x->pad.stick[0];
                sy = 0.0F;
                f30 = lr;
                if (fabsf_(st) > blk(w, e, 0, 0x54)) {
                    f30 = st > 0.0F ? 1.0F : -1.0F;
                    e->posture.facing = f30 > 0.0F ? 1 : -1;
                    sx = blk(w, e, 0, 0x74) * fabsf_(st) * f30;
                    sy = 0.0F;
                }
            } else {
                roll_angle(e);
                to_air(w, e);
                sx = s[0], sy = t10;
                f30 = lr;
            }
            x->ra_int[8] = 281;
            f31 = blk(w, e, 0, 0x1C);
            if ((f32)x->pad.flick_nr[0] < blk(w, e, 0, 0x50)) f31 = blk(w, e, 0, 0x1C) * blk(w, e, 0, 0x20);
            x->ra_int[2] = 0;
            sx = f31 * f30;
        }
    }
    x->ra_float[6] = f31;
    x->en[BRAWL_KE_CONTROL].speed[0] = sx, x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    x->en[BRAWL_KE_GRAVITY].speed[1] = sy;
}

// --- Yoshi Bomb -------------------------------------------------------------------------------------------------------------

// ref: SpecialAirLw::execStatus (0x8108EA28): cliff check kind 3; once the script raises RA-Bit 17 (the plunge) the air control
// kinetic, no control energy, and the fall at the constant speed IC 4050 (-5) with no acceleration
static void air_lw_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->cliff_check = 3;
    x->groups |= 1u << 10;
    if (ra_bit(x, 17)) {
        brawl_change_kinetic(w, e, 0);
        off(x, BRAWL_KE_CONTROL);
        x->en[BRAWL_KE_GRAVITY].speed[1] = blk(w, e, 2, 0);
        x->en[BRAWL_KE_GRAVITY].accel[1] = 0.0F;
    }
}

// --- Egg Throw (ftYoshiStatusUniqProcessSpecialHi) -------------------------------------------------------------------------

// ref: SpecialHi::initStatus (0x8108E620): on the ground the ground special's kinetic; in the air the air special's with the boost the
// throw gives: gravity energy at the rising speed IC 4036 (1.8) the first time (LA-Basic 64 counts the throws since the ground; from
// IC 4040 (5) of them none), later throws that of LA-Float 19, the last boost times IC 4039 (0.84); its gravity IC 4037, its fall limit
// IC 4038 or the boost if higher
static void hi_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) {
        x->correct = 1;
        brawl_change_kinetic(w, e, 6);
        return;
    }
    s32 n = x->la_int[64];
    f32 f31, f1;
    if ((f32)n >= blk(w, e, 1, 0x10)) {
        f31 = 0.0F;
    } else {
        f1 = n == 0 ? blk(w, e, 1, 0) : x->la_float[19];
        f31 = f1;
    }
    x->correct = 5;
    brawl_change_kinetic(w, e, 10);
    BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY];
    f1 = blk(w, e, 1, 8);
    if (f31 != 0.0F) {
        gr->speed[1] = f31;
        if (f1 < f31) f1 = f31;
    }
    gr->accel[1] = -blk(w, e, 1, 4);
    gr->stable[1] = blk(w, e, 1, 8);
    gr->limit[1] = f1;
    x->la_float[19] = f31 * blk(w, e, 1, 0xC);
    x->la_int[64]++;
}

// the throws since the ground are counted from the ground (LA-Basic 64); ref: Fighter::notifyEventChangeSituation resets the multi-jump block's work
static void yoshi_situation(World *w, Entity *e, Situation s)
{
    (void)w;
    if (s != SM_AIR) brawl_ext(e)->la_int[64] = 0;
}

// --- Egg Lay (ftYoshiStatusUniqProcessSpecialNSwallow, sora_melee.rel) ------------------------------------------------------

static Entity *linked(World *w, Entity *g)
{
    s8 i = brawl_cext(g)->catch_victim;
    return i >= 0 && i < w->nentities && w->entities[i].game == SM_GAME_BRAWL ? &w->entities[i] : NULL;   // (another game's fighter held: its own game answers for it)
}

// ref: SpecialNSwallow::execFixPosCounter (0x80A12568): RA-Bit 18 (the swallow, SpecialN2 frame 6) sends the victim link event 29 and goes
// off; RA-Bit 19 (the laying, frame 25) makes the egg's article, sends event 30 (the victim becomes the egg) and hits it with the
// throw's damage
static void swallow_fix(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *v = linked(w, e);
    {   // another game's fighter, held by the boundary: in the mouth, out of sight, then laid in its own game's egg (no shell article of ours)
        s8 i = x->catch_victim;
        Entity *xv = i >= 0 && i < w->nentities && !entity_peer(&w->entities[i], e) && xg_held_by(w, &w->entities[i]) == entity_index(w, e) ? &w->entities[i] : NULL;
        if (xv && ra_bit(x, 18)) xg_hold_hide(w, xv, true);
        if (xv && ra_bit(x, 19)) brawl_xg_lay(w, e, xv);
    }
    if (ra_bit(x, 18)) {
        if (v) brawl_egg_swallowed(w, v);
        ra_set(x, 18, false);
    }
    if (ra_bit(x, 19)) {
        if (v) {
            brawl_art_make(w, e, 1, NULL);   // (the egg's shell, then the link event 30)
            brawl_egg_laid(w, e, v);
        }
        ra_set(x, 19, false);
    }
}

// ref: SpecialNSwallow::exitStatus (0x80A12760): out of the swallow into the laying (0x118) or 0x15B keeps the hold, any other way
// Catch.catchCut: a fighter still in the mouth is let go (Capture_Cut)
static void swallow_exit(World *w, Entity *e, s32 next)
{
    if (next == Y_LAY || next == 0x15B) return;
    Entity *v = linked(w, e);
    if (v && brawl_cext(v)->status == BST_CAPTURE_YOSHI) brawl_change_status(w, v, 0x40);
    brawl_ext(e)->catch_victim = -1;
}

// --- the hooks --------------------------------------------------------------------------------------------------------------

// ref: ftYoshiStatusUniqProcessCatchPull::initStatus (m95:fb5c; his entry override of Catch_Pull / Catch_Dash_Pull has no Change Subaction): the pull
// motion (108 from Catch, 109 from Catch_Dash, 110 from Catch_Turn) starts at the frame the tongue's table gives for the frame the catch motion was
// at: {lo, hi, table} of Yoshi's data (the sections yoshiCatchData / yoshiCatchDashData / yoshiCatchTurnData; claim brawl.yoshi.catch-pull-frame);
// outside lo .. hi the frame goes on
static void catch_pull_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    static const f32 kCatch[11] = { 46, 44, 42, 40, 38, 36, 34, 33, 32, 31, 29 };
    static const f32 kDash[12] = { 35, 34, 32, 30, 29, 28, 27, 26, 25, 24, 23, 22 };
    static const f32 kTurn[11] = { 26, 26, 25, 25, 24, 24, 23, 22, 21, 21, 20 };
    s32 sub;
    const f32 *tbl;
    f32 lo, hi;
    switch (x->prev_status) {
    case 0x34: sub = 108, tbl = kCatch, lo = 16, hi = 26; break;
    case 0x36: sub = 109, tbl = kDash, lo = 10, hi = 21; break;
    case 0x38: sub = 110, tbl = kTurn, lo = 9, hi = 19; break;
    default: return;
    }
    f32 f = x->frame;
    if (f >= lo && f <= hi) f = tbl[(s32)(f - lo)];
    brawl_change_motion(w, e, sub, f, 1.0F);
}

static bool yoshi_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // the visibility the roll set is the motion's own again outside it (a motion change resets it; Loop / Turn / End set the shell on at their init)
    if (!(status == Y_S_START || (status >= Y_S_LOOP && status <= Y_S_HOP))) x->vis_sw1 = 0;
    else if (status == Y_S_LOOP || status == Y_S_TURN || status == Y_S_END) x->vis_sw1 = 2;   // ref: Visibility.set(1, 1) in their initStatus
    switch (status) {
    case Y_S_START: s_start_init(w, e); break;
    case Y_S_LOOP: s_loop_init(w, e); node_keep(e); break;
    case Y_S_END: s_end_init(w, e); node_keep(e); break;
    case Y_S_TURN: s_turn_init(w, e); node_keep(e); break;
    case Y_S_HOP: s_hop_init(w, e); node_keep(e); break;
    case Y_LW: x->keep_air = 1; break;   // Situation.setKeepAir(1)
    case Y_HI: hi_init(w, e); break;
    default: return false;
    }
    x->ys_sit = (u8)e->situation;
    x->ys_entry = 1;
    return true;
}

// his overrides of common statuses: the pull's motion; the shell a roll left behind goes with a common status
static bool yoshi_init_common(World *w, Entity *e, s32 status)
{
    brawl_ext(e)->vis_sw1 = 0;
    // ref: ftStatusUniqProcessAttackAirInheritJumpAerialM / EscapeAir...::initStatus (0x8089D138 / 0x8089D50C): out of the flutter (motion 25 / 26) the
    // kinetic is 79 until the blended-in animation ends (execFixPos: then 19); Escape_Air's own motion is 70 (its override has no Change Subaction)
    s32 old = brawl_ext(e)->motion;
    bool flut = (status == 0x21 || status == 0x33) && (old == 25 || old == 26);
    brawl_ext(e)->force2nd = flut;
    if (status == 0x21) brawl_change_motion(w, e, 70, 0.0F, 1.0F);
    if (flut) brawl_change_kinetic(w, e, 79);
    brawl_ext(e)->flut_kin = flut;
    if (status == 0x35 || status == 0x37) catch_pull_init(w, e);
    return true;
}

// ref: ftYoshiStatusUniqProcessCatchPull::exitStatus (m95:fcc0): into Catch_Wait the pull sends the held fighter its link event 1106 (Capture_Pulled_Yoshi
// goes on to Capture_Wait_Yoshi); any other way out cuts the hold (the common exit)
static void yoshi_exit_common(World *w, Entity *e, s32 status, s32 next)
{
    // ref: ftYoshiStatusUniqProcessGuard::exitStatus (m95:f3e0) and EscapeFB::exitStatus (m95:f798): the shield's / dodge's egg breaks (Effect.req ef_yoshi 3 on
    // the fighter) when the next status is none of Guard_On, Guard, Guard_Damage, Escape_F, Escape_B (EscapeFB: anything but Guard); claim brawl.yoshi.shield-egg-fx
    bool broke = false;
    if (status == 0x1B) broke = !(next == 0x1A || next == 0x1B || next == 0x1D || next == 0x1F || next == 0x20);
    else if (status == 0x1F || status == 0x20) broke = next != 0x1B;
    if (broke) brawl_gfx_world(w, e, (5u << 16) | 3u, e->posture.pos, v3(0.0F, 0.0F, 0.0F), 1.0F);
    if ((status == 0x35 || status == 0x37) && next == 0x39) {
        s8 vi = brawl_cext(e)->catch_victim;
        if (vi >= 0 && vi < w->nentities && w->entities[vi].game == SM_GAME_BRAWL && brawl_cext(&w->entities[vi])->status == 0x107) brawl_change_status(w, &w->entities[vi], 0x108);
        // (another game's fighter goes into the mouth at the same point: out of sight as Capture_Wait_Yoshi's Visibility.setWhole(0) hides ours, to the throw's
        // release. The playtest 2026-12-30, yoshi-fox note 7)
        else if (vi >= 0 && vi < w->nentities && xg_held_by(w, &w->entities[vi]) == entity_index(w, e)) xg_hold_hide(w, &w->entities[vi], true);
    }
}

// ref: ...InheritJumpAerialM::execFixPos (0x8089D418): the second animation over, the kinetic goes to 19
static bool yoshi_fixpos_common(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if ((status == 0x21 || status == 0x33) && x->flut_kin && (x->motion2 < 0 || x->frame2 >= x->end2)) {
        x->flut_kin = 0;
        x->motion2 = -1;
        brawl_change_kinetic(w, e, 19);
    }
    return false;
}

static bool yoshi_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    x->ys_entry = 0;
    switch (status) {
    case Y_S_START: shell_step(x); break;
    case Y_S_LOOP: s_loop_exec(w, e); break;
    case Y_S_END: shell_step(x); stretch_step(e); break;
    case Y_S_TURN: s_turn_exec(w, e); break;
    case Y_S_HOP: s_hop_exec(w, e); break;
    case Y_AIR_LW: case Y_AIR_LW2: air_lw_exec(w, e); break;
    default: return false;
    }
    return true;
}

// the exit of a roll status: the shell is put away when the next is one of the roll's (0x113, 0x119 .. 0x11C) and the facing taken
static bool yoshi_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (status == Y_LW) x->keep_air = 0;
    if (status == Y_SWALLOW || status == Y_LAY) swallow_exit(w, e, next);
    if (status == Y_S_START || status == Y_S_LOOP || status == Y_S_END || status == Y_S_TURN || status == Y_S_HOP)
        if (next == Y_S_START || (next >= Y_S_LOOP && next <= Y_S_HOP)) {
            roll_leave(e);
            if (status != Y_S_END) x->vis_sw1 = 1;   // ref: m95:101b8: Visibility.set(1, 0) unless leaving the End
        }
    return false;
}

static bool yoshi_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // the execFixPosCounters don't run on the frame their status starts (the probe: the air Egg Roll's first RA-Float 6 is the hop's);
    // Yoshi Bomb's plain execFixPos does (brawl_psa.c asks every ported fighter's on entry)
    if (x->ys_entry && status != Y_LW) return true;
    switch (status) {
    case Y_S_START: s_start_fix(w, e); break;
    case Y_S_LOOP: s_loop_fix(w, e); break;
    case Y_S_END: s_end_fix(w, e); break;
    case Y_S_TURN: s_turn_fix(w, e); break;
    case Y_S_HOP: s_hop_fix(w, e); break;
    case Y_LW:
        if (ra_bit(x, 16)) x->keep_air = 0;   // Situation.setKeepAir(0)
        break;
    case Y_SWALLOW: case Y_LAY: swallow_fix(w, e); break;
    default: return false;
    }
    x->ys_sit = (u8)e->situation;
    // execFixPos of the roll statuses: go on to the status the counter asked for
    if ((status == Y_S_LOOP || status == Y_S_TURN || status == Y_S_HOP) && x->ra_int[8] != -1) x->pending_status = x->ra_int[8];
    return true;
}

// The Egg Lay's tongue (its catch boxes name the victim's status 235, Capture_Yoshi): Yoshi goes on to the swallow
static s32 yoshi_catch_status(World *w, Entity *g, s32 action)
{
    (void)w;
    (void)g;
    return action == 235 ? Y_SWALLOW : -1;
}

const BrawlUniq kBrawlUniqYoshi = { .kind = 0x04, .init = yoshi_init, .init_common = yoshi_init_common, .fixpos_common = yoshi_fixpos_common, .exit_common = yoshi_exit_common, .exec = yoshi_exec, .exit = yoshi_exit, .fixpos = yoshi_fixpos,
                                    .kinetic = yoshi_kinetic, .catch_status = yoshi_catch_status,
                                    .situation = yoshi_situation };
