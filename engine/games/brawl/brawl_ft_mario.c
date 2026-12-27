// brawl_ft_mario.c — Mario's specials (brawl_uniq.h): Fireball (0x112, the article in brawl_article.c), Cape (0x113),
// Super Jump Punch (0x114) and F.L.U.D.D. (0x115 start, 0x117 hold, 0x118 shoot; the article and its water in
// brawl_article.c). The classes are ft_mario.rel's (module 91 in our dumps) and sora_melee.rel's ftMarioStatusUniqProcess*:
// only SpecialS and SpecialLwShoot have code (SpecialN and SpecialHi's classes are empty: their motion is the scripts and
// the kinetic types 63..65 of the common ftKineticTransactor, brawl_status.c). The constants are IC-Basic 4000+
// (kMarioParams, brawl_article.c). Read with tools/brawl_lift.py, checked against the Dolphin probe (tests/brawl/sp_mario_*).
// Luigi shares Mario's Super Jump Punch and fireball classes (brawl_ft_luigi.c).
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum { MARIO_N = 0x112, MARIO_S = 0x113, MARIO_HI = 0x114, MARIO_LW_START = 0x115, MARIO_LW_HOLD = 0x117, MARIO_LW_SHOOT = 0x118 };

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
static void on(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// --- Cape ----------------------------------------------------------------------------------------------------------

// ref: ftMarioStatusUniqProcessSpecialS::initStatus (m91 0x8108DB10): RA-Bit 18 is whether the motion is the ground one
// (SpecialS, 0x1D0). In the air the stop energy (mode 6) takes the speed's x / IC 4008 and brakes by IC 4009, gravity the
// speed's y; control and motion go off.
static void cape_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    // (a side special turns to the stick as it starts: Posture.setStickLR(0); claim brawl.special.stick-turn)
    if (sm_absf(x->pad.stick[0]) > 0.001F) e->posture.facing = x->pad.stick[0] > 0.0F ? 1 : -1;
    ra_set(x, 18, x->motion == 0x1D0);
    if (!air(e)) return;
    f32 s[2];
    sum_speed(x, s);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] / icf(w, e, 4008), 0.0F);
    x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4009);
    x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
    // (soKineticUtility::clearUnableEnergy: the energy's speed is cleared as it goes off)
    for (int k = BRAWL_KE_MOTION; k <= BRAWL_KE_CONTROL; k += BRAWL_KE_CONTROL - BRAWL_KE_MOTION) {
        x->en[k].speed[0] = x->en[k].speed[1] = 0.0F;
        off(x, k);
    }
}

// ref: ...SpecialS::execStatus (m91 0x8108DD68): in the air gravity stays on; once RA-Bit 17 (the script raises it when the
// cape swings) the first air cape of an airtime (LA-Bit 61 off) lifts at IC 4010, a later one holds the fall (speed 0) at
// gravity IC 4011 and top speed IC 4012; before it, the usual gravity IC 3023 and terminal speed IC 3024. RA-Bit 18 marks
// the lift done.
static void cape_exec(World *w, Entity *e)
{
    if (!air(e)) return;
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    on(x, BRAWL_KE_GRAVITY);
    if (ra_bit(x, 17)) {
        if (!ra_bit(x, 18)) {
            ra_set(x, 18, true);
            f32 v = 0.0F;
            if (!la_bit(x, 61)) {
                la_set(x, 61, true);
                v = icf(w, e, 4010);
            }
            g->speed[1] = v;
        }
        g->accel[1] = -icf(w, e, 4011);
        g->limit[1] = icf(w, e, 4012);
    } else {
        g->accel[1] = -icf(w, e, 3023);
        g->limit[1] = icf(w, e, 3024);
    }
}

// --- F.L.U.D.D. -----------------------------------------------------------------------------------------------------

// ref: ...SpecialLwShoot::initStatus (m91 0x8108D8FC): the article's charge LA-Float 1 = the charge (LA-Basic 64) over IC 24000
// (brawl_article.c), and the recoil: Kinetic.addSpeed(-charge x IC 4014, 0)
static void shoot_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 ratio = (f32)x->la_int[64] / (f32)ici(w, e, 24000);
    brawl_art_fludd_charge(w, e, ratio);
    brawl_add_speed(w, e, -((f32)x->la_int[64] * icf(w, e, 4014)), 0.0F);
}

// --- dispatch -------------------------------------------------------------------------------------------------------

static bool mario_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case MARIO_S: cape_init(w, e); break;
    case MARIO_LW_SHOOT: shoot_init(w, e); break;
    default: return false;
    }
    return true;
}

// The ground Super Jump Punch's frame 2 sets the situation to air (09 00 2) on the floor it stands on, and the map correction puts
// him back (the probe: situation 2 on its frame 2, 0 on the next, then 0C 04 takes off for good; claim brawl.mario.hi-takeoff):
// until RA-Bit 17 (the loop that runs 0C 04), a ground-motion Hi that is air and not rising lands again. Shared with Luigi.
void brawl_mario_hi_land(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->situation == SM_AIR && x->motion == 0x1D2 && !ra_bit(x, 17) && e->coll.floor_line >= 0 &&
        e->posture.pos.y <= e->posture.pos_prev.y)
        brawl_set_situation(w, e, SM_GROUND);
}

static bool mario_exec(World *w, Entity *e, s32 status)
{
    if (status == MARIO_HI) brawl_mario_hi_land(w, e);
    if (status != MARIO_S) return status == MARIO_HI;
    cape_exec(w, e);
    return true;
}

// ref: ...SpecialS::exitStatus (m91 0x8108DF48): Article.removeExist(0), the cape
static bool mario_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (status != MARIO_S) return false;
    brawl_art_remove_index(w, e, 0);
    return true;
}

// ref: ftMario::notifyEventChangeSituation (m91 0x81089134): Fighter's, then LA-Bit 61 (the cape's lift used) off on any
// situation but the air
static void mario_situation(World *w, Entity *e, Situation s)
{
    (void)w;
    if (s != SM_AIR) la_set(brawl_ext(e), 61, false);
}

// ref: ftMario::processUpdate (m91:98f8, 0x81089044), every frame out of hitlag: while F.L.U.D.D. (article 2) is out, LA-Basic 65 counts down (the actions
// set it to IC 24002 = 300 when F.L.U.D.D. is idle and to -1 while it is in use); on the frame it reaches 1 the article goes to its status 2 (the put-away
// motion, then Terminate Instance). The probe (zz8): the pack is put away 300 frames after Mario returned to Wait (state 2 on 617 + 300, gone 8 ticks later);
// without it the article stayed on his back for good. Claim brawl.mario.fludd-putaway
static void mario_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!brawl_art_exists(w, e, 2)) return;
    Entity *pack = brawl_owner_article(w, e, 2);
    if (pack && brawl_art(pack)->status == 2 && brawl_art_motion_ends_now(w, pack)) {   // (the put-away's Terminate Instance, after its motion)
        brawl_art_remove(w, pack);
        return;
    }
    s32 t = x->la_int[65];
    if (t > 0) {
        if (t - 1 == 0) {
            Entity *a = brawl_owner_article(w, e, 2);
            if (a) brawl_art_change_status(w, a, 2), brawl_art(a)->fresh = 1;   // (the article's own update for this tick has passed in the game: the motion starts next tick)
        }
        x->la_int[65] = t - 1;
    }
}

const BrawlUniq kBrawlUniqMario = { .kind = 0x00, .init = mario_init, .exec = mario_exec, .exit = mario_exit,
                                    .situation = mario_situation, .update = mario_update };
