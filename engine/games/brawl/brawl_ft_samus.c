// brawl_ft_samus.c — Samus's specials (brawl_uniq.h): the Charge Shot (0x117 start, 0x118 hold, 0x119 cancel, 0x11A fire, the air 0x11B / 0x11C),
// the Missile and Super Missile (0x113 start, 0x122..0x125), the Screw Attack (0x114) and the Bomb (0x115 start, 0x11D..0x121). The classes are
// ft_samus.rel's (module 94 in our dumps, ftSamusStatusUniqProcess*, ftSamusTransactor in sora_melee.rel) and the weapons' (brawl_art_samus.c).
// Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_samus_*). The constants are
// IC-Basic 4000+ / 24000+ (kSamusParams, brawl_article.c; claim brawl.samus.params). Claims brawl.samus.*.
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum {
    SA_N = 0x112, SA_S = 0x113, SA_HI = 0x114, SA_LW = 0x115, SA_FINAL = 0x116,
    SA_N_START = 0x117, SA_N_HOLD = 0x118, SA_N_CANCEL = 0x119, SA_N_FIRE = 0x11A, SA_N_AIR_START = 0x11B, SA_N_AIR_FIRE = 0x11C,
    SA_LW_G = 0x11D, SA_LW_A = 0x11E, SA_LW_BOUNCE = 0x11F, SA_LW_G2 = 0x120, SA_LW_A2 = 0x121,
    SA_S_G = 0x122, SA_S_A = 0x123, SA_SS_G = 0x124, SA_SS_A = 0x125,
    // her articles
    SA_ART_CSHOT = 0,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static bool la_bit(const BrawlExt *x, int n) { return (x->la_bit[n / 32] >> (n % 32)) & 1; }
static void la_set(BrawlExt *x, int n, bool v)
{
    if (v) x->la_bit[n / 32] |= 1u << (n % 32);
    else x->la_bit[n / 32] &= ~(1u << (n % 32));
}

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// ref: m94:10878 / m94:f574: the four main energies off
static void clear_main(BrawlExt *x)
{
    x->en_on &= ~((1u << BRAWL_KE_MOTION) | (1u << BRAWL_KE_GRAVITY) | (1u << BRAWL_KE_CONTROL) | (1u << BRAWL_KE_STOP));
}

// clearAll(work[2]): the RA variables
static void clear_ra(BrawlExt *x)
{
    memset(x->ra_int, 0, sizeof x->ra_int);
    memset(x->ra_float, 0, sizeof x->ra_float);
    memset(x->ra_bit, 0, sizeof x->ra_bit);
}

// Article.removeExist: her Charge Shot goes
static void remove_shot(World *w, Entity *e) { brawl_art_remove_index(w, e, SA_ART_CSHOT); }

// --- the Charge Shot ----------------------------------------------------------------------------------------------------------

// ref: ftSamusStatusUniqProcessSpecialNStart::initStatus (0x80A05FE0), SpecialAirNStart's (0x80A06210): a special that just began clears the work
// variables, LA-Basic 66 (the frames of the current level), sets RA-Bit 16 (the motion starts over) and RA-Bit 20 when it began in the air.
// LA-Basic 65 (the level) is kept: it is the stored charge.
static void n_start_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (!la_bit(x, 62)) return;
    clear_ra(x);
    x->la_int[66] = 0;
    ra_set(x, 16, true);
    ra_set(x, 20, air(e));
    la_set(x, 62, false);
}

// ref: SpecialNFire::initStatus (0x80A06A34), SpecialAirNFire's (0x80A06C5C): the level is moved to LA-Basic 66 (the shot's) unless the other fire
// status handed it over, and LA-Basic 65 is cleared
static void n_fire_init(World *w, Entity *e, s32 other)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (x->prev_status != other) {
        x->la_int[66] = x->la_int[65];
        x->la_int[65] = 0;
    }
}

// the charge and the shot it holds are dropped (the exits' common ending)
static void n_reset(World *w, Entity *e)
{
    brawl_ext(e)->la_int[65] = 0;
    remove_shot(w, e);
}

// ref: SpecialNStart::exitStatus (0x80A06118): the hold, the fire and the air start keep the charge; anything else drops it
static void n_start_exit(World *w, Entity *e, s32 next)
{
    if (next == SA_N_HOLD || next == SA_N_FIRE || next == SA_N_AIR_START) return;
    n_reset(w, e);
}

// ref: SpecialNHold::exitStatus (0x80A06854): out to the shield (Guard_On 0x1A, 0x1E..0x20) or the cancel the charge is stored: the shot is
// removed and a full charge flashes (reqCommon 26); to the fires it goes on; anything else drops it
static void n_hold_exit(World *w, Entity *e, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (next == 0x1A || next == 0x1E || next == 0x1F || next == 0x20 || next == SA_N_CANCEL) {
        remove_shot(w, e);
        if (x->la_int[65] >= ici(w, e, 24000)) {   // a full charge flashes as it is stored; the glow at the cannon is sa_update's
            brawl_gfx_common_flash(w, e, 26);
        }
        return;
    }
    if (next == SA_N_FIRE || next == SA_N_AIR_FIRE) return;
    n_reset(w, e);
}

// ref: SpecialNHold::execFixPosCounter (0x80A06430): LA-Basic 66 counts the frames of a level (IC 4001 = 16, so a level every 17th), LA-Basic
// 65 the levels up to IC 24000 (7), where she stops charging (the cancel, on the ground); B fires, the shield cancels
static void n_hold_counter(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->la_int[66]++;
    bool go = true;
    if ((f32)x->la_int[66] > icf(w, e, 4001)) {
        x->la_int[66] = 0;
        x->la_int[65]++;
        if (x->la_int[65] >= ici(w, e, 24000)) {
            x->la_int[65] = ici(w, e, 24000);
            if (!air(e)) {
                brawl_change_status(w, e, SA_N_CANCEL);
                go = false;
            }
        }
    }
    if (!go) return;
    if (x->pad.trigger & brawl_button_mask(1)) {
        brawl_change_motion(w, e, 0x1CE, 0.0F, 1.0F);
        brawl_change_status(w, e, SA_N_FIRE);
    } else if (x->pad.trigger & brawl_button_mask(3)) {
        brawl_change_status(w, e, 0x1A);
    }
}

// ref: SpecialNHold::execFixPos (0x80A0670C): the shot she holds shows the level (its LA-Float 1)
static void n_hold_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *a = brawl_owner_article(w, e, SA_ART_CSHOT);
    if (a) brawl_art(a)->la_float[1] = (f32)x->la_int[65] / (f32)ici(w, e, 24000);
}

// ref: SpecialAirNFire::execStatus (0x80A06D34): once the script raises RA-Bit 18 (frame 2) the stop energy's x becomes IC 4000 x the level x lr
// (a recoil against the facing), its y as it was
static void n_air_fire_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 18)) return;
    x->en[BRAWL_KE_STOP].speed[0] = icf(w, e, 4000) * (f32)x->la_int[66] * (f32)e->posture.facing;
    ra_set(x, 18, false);
}

// --- the Missiles ------------------------------------------------------------------------------------------------------------

// ref: ftSamusStatusUniqProcessSpecialS::initStatus (0x810857A0): the start (LA-Bit 62) clears the variables and sets RA-Bit 18; the energies
// are reset by the situation: on the ground the stop energy alone, in the air the stop energy (mode 9, the speed over IC 4028, braking IC 4029)
// and gravity at the speed she had
static void s_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    bool is_air = status == SA_S_A || status == SA_SS_A;
    if (la_bit(x, 62)) {
        // (the start: the energies as the first block sets them; the status switch after it changes nothing the probe shows: the stop energy
        // keeps the walk's speed over IC 4028, claim brawl.samus.missile-start)
        clear_ra(x);
        ra_set(x, 18, true);
        ra_set(x, 16, false);
        clear_main(x);
        if (!is_air) {
            brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0] / icf(w, e, 4028), 0.0F);
        } else {
            brawl_ke_reset(w, e, BRAWL_KE_STOP, 9, s[0] / icf(w, e, 4028), 0.0F);
            x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4029);
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
        }
        la_set(x, 62, false);
        return;
    }
    // a change between the ground and air statuses: the energies from her speed
    clear_main(x);
    if (!is_air) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0], 0.0F);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 9, s[0], 0.0F);
        x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4029);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
    }
}

// ref: ftSamusStatusUniqProcessSpecialS::execFixPos (0x81085DB4): once the script raises RA-Bit 16 (the motion's frame 22 / 15 / 24) the missile is
// made: article 2 (the Super Missile's 6) if it can be
static void s_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 16)) return;
    u32 index = (status == SA_SS_G || status == SA_SS_A) ? 6u : 2u;
    brawl_art_make(w, e, index, NULL);
    ra_set(x, 16, false);
}

// --- the Screw Attack --------------------------------------------------------------------------------------------------------

// ref: ftSamusStatusUniqProcessSpecialHi::initStatus (0x81083C68): the four energies off; on the ground RA-Bit 18 and the stop energy at her
// speed; in the air gravity at the rise IC 4006 (2.5) and the control energy at her speed (multiplier IC 4004, stable and top speed IC 4005)
static void hi_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    clear_main(x);
    if (!air(e)) {
        ra_set(x, 18, true);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0], 0.0F);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4006));
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
        x->ctrl_mul = icf(w, e, 4004);
        x->ctrl_add = 0.0F;
        x->en[BRAWL_KE_CONTROL].stable[0] = icf(w, e, 4005);
        x->en[BRAWL_KE_CONTROL].limit[0] = icf(w, e, 4005);
    }
}

// ref: SpecialHi::exitStatus (0x81084264): Landing_Fall_Special's lag IC 4009 frames and its drift factor IC 4007
static void hi_exit(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->la_float[0] = icf(w, e, 4009);
    x->la_float[1] = icf(w, e, 4007);
}

// ref: SpecialHi::execStatus (0x81083FCC): at RA-Bit 16 (the take-off, frame 4) the motion energy (mode 4, root motion) and the control energy
// (IC 4003 x lr) take over, the stop energy is dropped and the ground correction is the air's; the stick (past IC 4008) turns her until RA-Bit 17
static void hi_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (ra_bit(x, 16)) {
        ra_set(x, 16, false);
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 4, 0.0F, 0.0F);
        // (the motion energy was off since the status began: its first update takes TransN's movement since the motion's start, the lift-off
        // frame's whole 11.6 and not its 6.5; the motion starts at TransN 0; claim brawl.samus.hi-first-move)
        x->transn = v3(0.0F, 0.0F, 0.0F);   // (the frame update after this takes TransN's movement from there)
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, icf(w, e, 4003) * (f32)e->posture.facing, 0.0F);
        x->ctrl_add = 0.0F;
        x->en_on &= ~(1u << BRAWL_KE_STOP);
        x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        x->correct = 5;
    }
    if (!ra_bit(x, 17) && sm_absf(x->pad.stick[0]) > icf(w, e, 4008)) {
        e->posture.facing = x->pad.stick[0] > 0.0F ? 1 : -1;   // Posture.setStickLR(0), updateRotYLr
        x->rot_lr_on = 0;
        brawl_special_lr_changed(w, e, x->status);
    }
}

// --- the Bomb ----------------------------------------------------------------------------------------------------------------

// ref: m94:f63c (0x81084488), run by the Bomb's statuses when LA-Bit 62 says it just started: the work variables cleared, RA-Bit 21 up (the
// action's first subaction change starts the motion over), the main energies off. On the ground the stop energy at her speed x IC 4016 and the
// morph's motion from frame 0 (frame 3 from a crouch, with RA-Bit 16); in the air (or the bomb jump's second status, which launches by the angle
// LA-Float 19 at IC 4023) gravity and the control energy take her speed
static void lw_start(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    bool sit_air = air(e);
    clear_ra(x);
    ra_set(x, 21, true);
    ra_set(x, 16, false);
    clear_main(x);
    f32 sy = 0.0F, sx = 0.0F, f30 = 0.0F, f31 = 0.0F;
    bool ctrl = false;
    if (x->status != SA_LW_A2) {
        if (!sit_air) {
            brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0] * icf(w, e, 4016), 0.0F);
            f32 f0 = 0.0F;
            // (getPrevStatusKind(0) skips the start status 0x115 that handed over: sa_init keeps the one before it in LA-Basic 61)
            if ((x->prev_status == SA_LW ? x->la_int[61] : x->prev_status) == 0x12) {
                ra_set(x, 16, true);
                f0 = 3.0F;
            }
            brawl_change_motion(w, e, 0x1DA, f0, 1.0F);
        } else {
            sy = icf(w, e, 4011);
            sx = s[0] * icf(w, e, 4017);
            f30 = icf(w, e, 4013);
            f31 = icf(w, e, 4015);
            ctrl = true;
        }
    } else {
        f32 ang = x->la_float[19], sn, cs;
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &sn, &cs);
        sy = icf(w, e, 4023) * sn;
        sx = icf(w, e, 4023) * cs;
        f30 = f31 = icf(w, e, 4025);
        ctrl = true;
    }
    if (ctrl) {
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sx, 0.0F);
        x->ctrl_mul = f31;
        x->en[BRAWL_KE_CONTROL].stable[0] *= f30;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sy);
    }
}

// the RA bits the air morph left, put back after the ground status's script replay (see sa_exit)
static void lw_land_restore(BrawlExt *x)
{
    if (!la_bit(x, 58)) return;
    la_set(x, 58, false);
    x->ra_bit[0] = (u32)x->la_int[60];
}

// ref: ftSamusStatusUniqProcessSpecialGroundLw::initStatus (0x8108491C): the start (LA-Bit 62), then the energies again: with RA-Bit 17 (the
// morph's roll) the control energy in mode 10 (multiplier IC 4014, stable IC 4012 x its own) and RA-Bit 18, else the stop energy at her speed;
// the situation is the ground's (setKind 0) and the ground correction 1
static void lw_g_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (la_bit(x, 62)) {
        lw_start(w, e);
        la_set(x, 62, false);
    }
    f32 s[2];
    sum_speed(x, s);
    clear_main(x);
    if (ra_bit(x, 17)) {
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 10, s[0], 0.0F);
        x->ctrl_mul = icf(w, e, 4014);
        x->en[BRAWL_KE_CONTROL].stable[0] *= icf(w, e, 4012);
        ra_set(x, 18, true);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0], 0.0F);
        ra_set(x, 18, false);
    }
    brawl_set_situation(w, e, SM_GROUND);
    x->correct = 1;
}

// ref: SpecialGroundLw::execStatus (0x81084C38): without RA-Bit 17 the stop energy is set again once (RA-Bit 18); RA-Bit 16 (the morph's hop,
// frame 3) throws her up: the control energy in mode 10 (as above), gravity at IC 4010, and the air status
static void lw_g_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    lw_land_restore(x);
    if (!ra_bit(x, 17) && ra_bit(x, 18)) {
        f32 s[2];
        sum_speed(x, s);
        clear_main(x);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0], 0.0F);
        ra_set(x, 18, false);
    }
    if (ra_bit(x, 16)) {
        f32 s[2];
        sum_speed(x, s);
        clear_main(x);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 10, s[0], 0.0F);
        x->ctrl_mul = icf(w, e, 4014);
        x->en[BRAWL_KE_CONTROL].stable[0] *= icf(w, e, 4012);
        x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;   // (its speed went to the control energy: the probe shows it at 0)
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4010));
        la_set(x, 59, true);   // (the status change is a request: it is carried out after the frame's move, lw_g_fixpos; claim brawl.samus.hop-request)
        ra_set(x, 16, false);
    }
}

// the Bomb is made in the fix position once RA-Bit 20 is up (the status other than the bomb jump's)
static void lw_bomb(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->status == SA_LW_G2 || x->status == SA_LW_A2 || !ra_bit(x, 20)) return;
    brawl_art_make(w, e, 1, NULL);
    ra_set(x, 20, false);
}

// ref: SpecialGroundLw::execFixPos (0x81084F90): on the ground RA-Bit 19 (the motion's end) and the stick down past IC 4021 crouch her
static void lw_g_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    lw_land_restore(x);
    if (la_bit(x, 59)) {
        la_set(x, 59, false);
        brawl_change_status(w, e, SA_LW_A);
        return;
    }
    if (!air(e) && ra_bit(x, 19) && x->pad.stick[1] < icf(w, e, 4021)) {
        ra_set(x, 19, false);
        brawl_change_status(w, e, 0x12);
    }
    lw_bomb(w, e);
}

// ref: ftSamusStatusUniqProcessSpecialAirLw::initStatus (0x81085178): the start (LA-Bit 62), then the control energy (multiplier IC 4015,
// stable IC 4013 x its own; the bomb jump's IC 4025 for both) and gravity at her speed; she is in the air, the ground correction is 5
static void lw_a_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (la_bit(x, 62)) {
        lw_start(w, e);
        la_set(x, 62, false);
    }
    f32 s[2];
    sum_speed(x, s);
    clear_main(x);
    f32 f30, f31;
    if (x->status != SA_LW_A2) {
        f30 = icf(w, e, 4013);
        f31 = icf(w, e, 4015);
    } else {
        f30 = f31 = icf(w, e, 4025);
    }
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
    x->ctrl_mul = f31;
    x->en[BRAWL_KE_CONTROL].stable[0] *= f30;
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
    brawl_set_situation(w, e, SM_AIR);
    x->correct = 5;
}

// ref: the Bomb's blast reached her (wnSamusBomb::notifyEventCollisionSearch -> Fighter::notifyEventLink 2104, m94:9F40): in the neutral or
// her Bomb statuses the launch angle (LA-Float 19) leans away from the bomb by how far she is from it (over IC 4027, at most 1, times IC 4022
// off straight up) and she goes to the bomb jump (0x11F)
void brawl_samus_bomb_jump(World *w, Entity *e, Vec3 bomb)
{
    BrawlExt *x = brawl_ext(e);
    s32 st = x->status;
    // (the lifted switch lists 0x11E, her air morph, too: laying another bomb does not stop the blast from throwing her, claim
    // brawl.samus.bomb-jump-while-laying. The probe's bomb that goes off under her at the top of the hop in sp_samus_bomb_two misses by
    // a knife edge of the hurt capsules, divergence brawl.samus.bomb-two-apex)
    bool ok = st == SA_LW || st == SA_LW_G || st == SA_LW_A;
    if (st >= 0 && st < 0x19) {
        static const u8 kA[] = { 0, 1, 3, 4, 5, 6, 7, 8, 0xA, 0xB, 0xC, 0xD, 0xE, 0xF, 0x11, 0x12, 0x15, 0x16, 0x17, 0x18 };
        for (u32 i = 0; i < sizeof kA; i++)
            if (kA[i] == st) ok = true;
    }
    if (!ok) return;
    f32 f1 = (e->posture.pos.x - bomb.x) / icf(w, e, 4027);
    if (f1 >= 1.0F) f1 = 1.0F;
    if (f1 <= -1.0F) f1 = -1.0F;
    x->la_float[19] = 1.5707964F - icf(w, e, 4022) * f1;
    brawl_change_status(w, e, SA_LW_BOUNCE);
}

// --- dispatch -------------------------------------------------------------------------------------------------------------------

// Whether the stick is smashed (the Super Missile): at least 0.6 sideways (the same bar as the side special's) with the stick's crossing
// of the flick threshold fewer than 4 frames old. The counter is flick_nr: a Dash's ResetFlickX (the stick pushed from rest runs the
// special out of a Dash) doesn't clear it. Probe sweeps tests/brawl/sp_samus_smissile_{k,t}, claim brawl.samus.smash-input
static bool smash_input(const Entity *e)
{
    const BrawlPad *p = brawl_pad(e);
    return sm_absf(p->stick[0]) >= 0.6F && p->flick_nr[0] < 4;
}

static bool sa_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    // the start statuses (no script of their own; their transition picks the situation's status at once). LA-Bit 62: "a special just began"
    case SA_N: la_set(x, 62, true); brawl_change_status(w, e, air(e) ? SA_N_AIR_START : SA_N_START); return true;
    case SA_S:
        la_set(x, 62, true);
        brawl_change_status(w, e, smash_input(e) ? (air(e) ? SA_SS_A : SA_SS_G) : (air(e) ? SA_S_A : SA_S_G));
        return true;
    case SA_LW: la_set(x, 62, true); x->la_int[61] = x->prev_status; brawl_change_status(w, e, air(e) ? SA_LW_A : SA_LW_G); return true;
    case SA_LW_BOUNCE:
        // (the bomb jump's own status change clears the energies' speeds, which the probe's trace shows at 0; the Missile's start keeps the
        // disabled motion energy's, claim brawl.samus.bounce-clear)
        for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        la_set(x, 62, true);
        brawl_change_status(w, e, SA_LW_A2);
        return true;   // (the bomb jump always starts in the air: the probe)
    case SA_N_START: case SA_N_AIR_START: n_start_init(w, e); return true;
    case SA_N_FIRE: n_fire_init(w, e, SA_N_AIR_FIRE); return true;
    case SA_N_AIR_FIRE: n_fire_init(w, e, SA_N_FIRE); return true;
    case SA_S_G: case SA_S_A: case SA_SS_G: case SA_SS_A: s_init(w, e, status); return true;
    case SA_HI: hi_init(w, e); return true;
    case SA_LW_G: case SA_LW_G2: lw_g_init(w, e); return true;
    case SA_LW_A: case SA_LW_A2: lw_a_init(w, e); return true;
    default: break;
    }
    return false;
}

// ref: ftSamus::processUpdate (ft_samus.rel m94:9224, 0x8107e070), every frame out of hitlag whatever the status: while the charge level (LA-Basic 65) is
// at IC 24000 the glow ef_samus 6 follows node 43 (offset -8) from one request (the handle in LA-Basic 64), and it is killed (Effect.kill) the first
// frame the level is below that again (the shot is fired, the charge dropped, or the KO's rebirth reset it: brawl_rebirth_tick). Claims
// brawl.samus.charge-effects, brawl.fx.ko-reset
static void sa_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    bool full = x->la_int[65] >= ici(w, e, 24000);
    if (full && !x->la_int[64]) {
        f32 f[10] = { 0 };
        s32 iv[10] = { 0 };
        iv[0] = (4 << 16) | 6, iv[1] = 43, f[2] = -8.0F, f[8] = 1.0F;
        brawl_gfx_event(w, e, 0x11010000u, f, iv, 10);
        x->la_int[64] = 1;
    } else if (!full && x->la_int[64]) {
        f32 f[3] = { 0 };
        s32 iv[3] = { (4 << 16) | 6, 0, 0 };
        brawl_gfx_event(w, e, 0x11150000u, f, iv, 3);
        x->la_int[64] = 0;
    }
}

static bool sa_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case SA_N_AIR_FIRE: n_air_fire_exec(w, e); return true;
    case SA_HI: hi_exec(w, e); return true;
    case SA_LW_G: case SA_LW_G2: lw_g_exec(w, e); return true;
    default: break;
    }
    return false;
}

static bool sa_exit(World *w, Entity *e, s32 status, s32 next)
{
    switch (status) {
    case SA_N_START: n_start_exit(w, e, next); return true;
    case SA_N_HOLD: n_hold_exit(w, e, next); return true;
    case SA_N_FIRE: if (next != SA_N_AIR_FIRE) n_reset(w, e); return true;
    case SA_N_AIR_START:
        if (next != SA_N_START && next != SA_N_AIR_FIRE) n_reset(w, e);
        return true;
    case SA_N_AIR_FIRE: if (next != SA_N_FIRE) n_reset(w, e); return true;
    case SA_HI: hi_exit(w, e); return true;
    case SA_LW_A: case SA_LW_A2:
        // The morph's motion goes on across the landing (the ground status asks for it "true"): the game's script thread goes on with it. Ours
        // starts the new status's thread over and runs its events up to the frame again, which would set RA-Bits 16 and 20 (the hop, the bomb)
        // once more: the bits as they stand are put back at the new status's first frame (claim brawl.samus.morph-land)
        if (next == SA_LW_G || next == SA_LW_G2) {
            BrawlExt *x = brawl_ext(e);
            x->la_int[60] = (s32)x->ra_bit[0];
            la_set(x, 58, true);
        }
        return true;
    default: break;
    }
    return false;
}

static bool sa_fixpos(World *w, Entity *e, s32 status)
{
    switch (status) {
    case SA_N_HOLD: n_hold_counter(w, e); if (brawl_ext(e)->status == SA_N_HOLD) n_hold_fixpos(w, e); return true;
    case SA_S_G: case SA_S_A: case SA_SS_G: case SA_SS_A: s_fixpos(w, e, status); return true;
    case SA_LW_G: case SA_LW_G2: lw_g_fixpos(w, e); return true;
    case SA_LW_A: lw_bomb(w, e); return true;
    default: break;
    }
    return false;
}

// Neutral B (0x112, which hands over to SpecialNStart in the same tick) never turns her toward the stick, though its status data carries the
// start turn: the game's trace of tilts of 0.2 to 0.55 against her facing keeps it (claim brawl.samus.neutral-b-no-turn)
static bool sa_no_start_turn(s32 status) { return status == SA_N; }

const BrawlUniq kBrawlUniqSamus = { .no_start_turn = sa_no_start_turn, .kind = 0x03, .init = sa_init, .exec = sa_exec, .exit = sa_exit, .fixpos = sa_fixpos, .update = sa_update };
