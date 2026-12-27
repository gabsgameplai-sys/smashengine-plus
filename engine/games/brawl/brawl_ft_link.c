// brawl_ft_link.c — Link's specials (brawl_uniq.h): Hero's Bow (0x112), Gale Boomerang (0x113, catch 0x119), Spin Attack (0x114 start,
// 0x117 hold, 0x118 spin) and Remote Bomb (0x115). The statuses' classes are ft_link.rel's (module 93 in our dumps,
// ftLinkStatusUniqProcess*; the kinetic overrides are ftLinkKineticTransactor::changeKinetic, m93:ecc8); the weapons are the bow
// (wnLinkBow, kind 4), its arrow (wnLinkBowArrow, 5), the boomerang (wnLinkBoomerang, 3) and the bomb item (brawl_art_link.c).
// Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_link_*).
// Constants: brawl_article.c kLinkParams (claim brawl.link.params).
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum {
    LINK_N = 0x112, LINK_S = 0x113, LINK_HI_START = 0x114, LINK_LW = 0x115, LINK_FINAL_START = 0x116, LINK_HI_HOLD = 0x117,
    LINK_HI = 0x118, LINK_S2 = 0x119,
};

#define LINK_PHASE_MEMO 60   /* a spare LA-Basic slot: the bow phase the last fix position saw, plus one (0 none) */
static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }

// --- kinetic types ------------------------------------------------------------------------------------------------

// ref: ftLinkKineticTransactor::changeKinetic (m93:ecc8, 0x81090d74): types 100 and up are Link's own. 100 is the air Spin Attack
// (m93:ee14): the common air type 0 (the main energies' speed carried), then gravity's speed set to IC 4005 unless RA-Bit 16 (the rise
// is already under way: the spin's second status), its fall IC 3023 x IC 4006, and the control energy's stick acceleration IC 4008 with
// its top speed times IC 4009.
static bool link_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    switch (type) {
    case 100: {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY];
        if (!ra_bit(x, 16)) gr->speed[1] = icf(w, e, 4005);
        gr->accel[1] = -icf(w, e, 3023) * icf(w, e, 4006);
        x->ctrl_mul = icf(w, e, 4008);
        brawl_control_mul_x(e, 1.0F, icf(w, e, 4009));
        // Toon Link's air Spin Attack runs with the wind and jostle energies off in the probe (Link's keeps them on; both are m93:ee14 / m121:edcc
        // with the same script, so the cause is not found: claim brawl.toonlink.spin-energies); RA-Bit 13 is what keeps them off
        if (brawl_char(w, e)->base.kind == 0x29) x->ra_bit[0] |= 1u << 13;
        return true;
    }
    default: return false;
    }
}

// --- the statuses ---------------------------------------------------------------------------------------------------

static bool link_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case LINK_S:   // ref: SpecialBoomerang::initStatus (m93:f4bc): a flick of the stick sideways (|x| from 0.8, its age under 7: the common data's
                   // +0x18, +0x1c + +0x20) makes it a smash throw (RA-Bit 17)
        if ((x->pad.stick[0] < 0.0F ? -x->pad.stick[0] : x->pad.stick[0]) >= 0.8F && (f32)(x->pad.flick_nr[0] & 255) < 7.0F)
            x->ra_bit[0] |= 1u << 17;
        return true;
    case LINK_N:   // ref: SpecialBow::initStatus (0x809E9670): the motion's rate is the bow data's second float (IC 4001)
        x->rate = icf(w, e, 4001);
        x->la_int[LINK_PHASE_MEMO] = 0;
        return true;
    case LINK_HI:   // ref: SpecialRSlashEnd::initStatus (m93:f348): the held charge (RA-Basic 0 frames of IC 24000) adds to the power up to IC 4004
        x->atk_mul_status = 1.0F + (f32)x->ra_int[0] / (f32)ici(w, e, 24000) * (icf(w, e, 4004) - 1.0F);
        return true;
    default: return false;
    }
}

static void ra_set(BrawlExt *x, int n, f32 v) { x->ra_float[n] = v; }

// ref: SpecialBow::execStatus (0x809E96D8): RA-Basic 0 is the phase (0 the draw: RA-Float 4, the charge, counts a frame once RA-Bit 19 is up,
// the script's end of the draw; 1 the hold: it is at least the bow data's first float, IC 4000, the frames of a full charge), and the motion
// energy is on every frame
static bool link_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status != LINK_N) return false;
    if (x->ra_int[0] == 0) {
        if (ra_bit(x, 19)) ra_set(x, 4, x->ra_float[4] + 1.0F);
    } else if (x->ra_int[0] == 1) {
        if (x->ra_float[4] < icf(w, e, 4000)) ra_set(x, 4, icf(w, e, 4000));
    }
    x->en_on |= 1u << BRAWL_KE_MOTION;
    return true;
}

// ref: SpecialBow::execFixPos (0x809E9814): the motion energy is reset every frame to rest: mode 2 (braking by traction) on the floor, 4
// (root motion on both axes) off it
static bool link_fixpos(World *w, Entity *e, s32 status)
{
    if (status == LINK_LW) {   // ref: SpecialBomb::execFixPos (m93:f750): the bomb is made and taken into the hand
        brawl_link_bomb_make(w, e);
        return true;
    }
    if (status != LINK_N) return false;
    BrawlExt *x = brawl_ext(e);
    // the bow's motion changes (the draw to the hold, the hold to the shot) restart the status's kinetic type: the probe's slide of the draw
    // goes to the stop energy and the motion energy is off on that tick (claim brawl.link.bow-kinetic)
    if (x->la_int[LINK_PHASE_MEMO] != x->ra_int[0] + 1) {
        if (x->la_int[LINK_PHASE_MEMO] != 0) {
            x->kinetic_asked = -1;
            brawl_change_kinetic(w, e, e->situation == SM_AIR ? 10 : 6);
        }
        x->la_int[LINK_PHASE_MEMO] = x->ra_int[0] + 1;
    }
    u32 was = x->en_on;
    brawl_ke_reset(w, e, BRAWL_KE_MOTION, e->situation == SM_AIR ? 4 : 2, 0.0F, 0.0F);
    x->en_on = ((x->en_on & ~(1u << BRAWL_KE_MOTION)) | (was & (1u << BRAWL_KE_MOTION)));   // (the reset leaves the energy as it was: on from the next exec)
    return true;
}

static bool link_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    (void)next;
    switch (status) {
    case LINK_S:   // ref: SpecialBoomerang::exitStatus (m93:f630): the boomerang still in the hand goes with the move (none once it is thrown: LA-Bit 61)
        if (!((x->la_bit[1] >> 29) & 1)) brawl_art_remove_index(w, e, 2);
        return true;
    case LINK_N:   // ref: SpecialBow::exitStatus (0x809E98EC): the bow and its arrow go (Article.removeExist of both kinds)
        brawl_link_unlink(w, e);
        return true;
    case LINK_HI_START: case LINK_HI_HOLD: case LINK_HI:   // (Toon Link's air spin's RA-Bit 13, set in link_kinetic, goes with the move)
        x->ra_bit[0] &= ~(1u << 13);
        return false;
    default: return false;
    }
}

// ref: ftLink::notifyEventLink (m93:997c) case 2104 from the boomerang (sendEventParents): the statuses 0..0x18 but 2, 9, 0x10, 0x13 and 0x14 go
// to the catch (SpecialS2, 0x119)
bool brawl_link_catch(World *w, Entity *owner)
{
    s32 st = brawl_ext(owner)->status;
    if (st < 0 || st > 0x18 || st == 2 || st == 9 || st == 0x10 || st == 0x13 || st == 0x14) return false;
    brawl_change_status(w, owner, LINK_S2);
    return true;
}

const BrawlUniq kBrawlUniqLink = { .kind = 0x02, .init = link_init, .exec = link_exec, .fixpos = link_fixpos, .exit = link_exit, .kinetic = link_kinetic };
// Toon Link (ftKind 0x29) runs the same classes (ftToonLinkStatusUniqProcessSpecialBow / Boomerang / RSlashEnd / Bomb, the kinetic type 100 at
// m121:edcc, the parameter accessor m121:ac20 with the same words): only his constants and weapons differ (brawl_article.c)
const BrawlUniq kBrawlUniqToonLink = { .kind = 0x29, .init = link_init, .exec = link_exec, .fixpos = link_fixpos, .exit = link_exit, .kinetic = link_kinetic };
