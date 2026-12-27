// brawl_ft_donkey.c — Donkey Kong's specials (brawl_uniq.h): Giant Punch (0x112 start, 0x12E charge loop, 0x12F cancel, 0x130 the punch),
// Headbutt (0x113), Spinning Kong (0x114) and Hand Slap (0x115 start, 0x131 loop, 0x132 end). The classes are ft_donkey.rel's
// ftDonkeyStatusUniqProcess* (read with tools/brawl_lift.py from a dump with him in it); the constants are IC-Basic 4000+ / 24000+
// (kDonkeyParams, brawl_article.c). Giant Punch's charge, its stored amount and the cancel are the action scripts' (LA-Basic 64 counts the
// loops); the cargo hold (0x117..0x129, 0x12A..0x12D) runs on its scripts alone and the Final Smash is not ported.
// Checked against the Dolphin probe (tests/brawl/sp_donkey_*).
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "sm_env.h"

enum {
    DK_N = 0x112, DK_S = 0x113, DK_HI = 0x114, DK_LW = 0x115, DK_N_LOOP = 0x12E, DK_N_CANCEL = 0x12F, DK_N_ATTACK = 0x130,
    DK_LW_LOOP = 0x131, DK_LW_END = 0x132,
    // the cargo hold (Shoulder*; 0x117..0x11F are the heavy-item carry, SuperLift*): start, wait, walk, turn, jump squats, jump, fall, landing,
    // fall; the four throws
    DK_LIFT_WALK = 0x118, DK_SH_START = 0x120, DK_SH_WALK = 0x122, DK_SH_LAST = 0x129, DK_TH_F = 0x12A, DK_TH_LW = 0x12D,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void on(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }

// Kinetic.getSumSpeed: the enabled energies' speeds added
static void sum_speed(const BrawlExt *x, f32 out[2], bool gravity)
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++) {
        if (!((x->en_on >> i) & 1) || (i == BRAWL_KE_GRAVITY && !gravity)) continue;
        out[0] += x->en[i].speed[0];
        out[1] += x->en[i].speed[1];
    }
}

// --- Headbutt -----------------------------------------------------------------------------------------------------

// ref: ftDonkeyStatusUniqProcessSpecialS::initStatus (0x81094030) / execStatus (0x810941dc): on the ground the grounded special kind (6);
// in the air kind 10 with the stop energy's brake IC 4003 and the gravity IC 4004 (accelerating down, no speed of its own), the gravity
// energy off until the script raises RA-Bit 17 (the headbutt's hit frames); the start also divides the horizontal speed by IC 4002.
static void headbutt(World *w, Entity *e, bool from_init)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s, true);
    if (!air(e)) {
        brawl_change_kinetic(w, e, 6);
        return;
    }
    brawl_change_kinetic(w, e, 10);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP], *g = &x->en[BRAWL_KE_GRAVITY];
    if (from_init) {
        st->speed[0] = s[0] / icf(w, e, 4002);
        st->speed[1] = 0.0F;
    }
    st->brake[0] = icf(w, e, 4003);
    st->brake[1] = 0.0F;
    if (from_init) g->speed[1] = 0.0F;
    g->accel[1] = -icf(w, e, 4004);
    if (from_init || !ra_bit(x, 17)) off(x, BRAWL_KE_GRAVITY);
}

// --- Spinning Kong -------------------------------------------------------------------------------------------------

// The control energy of the spin on the floor (mode 5: the dash's, with its own top speed IC 4008 and stick acceleration IC 4010, none
// of the dash's added acceleration) or in the air (mode 0: top IC 4009, acceleration IC 4011); its speed the others' sum.
static void spin_control(World *w, Entity *e, bool floor)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *c = &x->en[BRAWL_KE_CONTROL];
    f32 keep = c->speed[0];   // (the probe: the speed builds up over the spin's frames with the stick: the reset leaves it)
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, floor ? 5 : 0, 0.0F, 0.0F);
    c->speed[0] = keep;
    x->ctrl_mul = icf(w, e, floor ? 4010 : 4011);
    c->stable[0] = c->limit[0] = icf(w, e, floor ? 4008 : 4009);
    c->stable[1] = c->limit[1] = 0.0F;
}

// the control energy's speed: the enabled energies' (not gravity's) horizontal sum, its own included; its added acceleration none
static void spin_speed(BrawlExt *x)
{
    f32 s[2];
    sum_speed(x, s, false);
    x->en[BRAWL_KE_CONTROL].speed[0] = s[0];
    x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    x->ctrl_add = 0.0F;
}

// ref: ftDonkeyStatusUniqProcessSpecialHi::initStatus (0x8109442c): kind 50 (everything off but the ground movement), the control energy,
// and in the air gravity from IC 4006 (up) accelerating by IC 4007 times the normal fall
static void spin_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 pre[2];
    sum_speed(x, pre, false);   // (the speed the fall or run brought, the control energy's included: the probe's off-stage spin keeps its drift)
    brawl_change_kinetic(w, e, 50);
    x->en_on = 1u << BRAWL_KE_GROUND_MOVEMENT;
    spin_control(w, e, !air(e));
    if (air(e)) {
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4006));
        g->speed[1] = icf(w, e, 4006);
        g->accel[1] = icf(w, e, 4007) * -icf(w, e, 3023);
        on(x, BRAWL_KE_GRAVITY);
    }
    x->en[BRAWL_KE_CONTROL].speed[0] = pre[0];
    x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    x->ctrl_add = 0.0F;
    on(x, BRAWL_KE_CONTROL);
}

// ref: ...SpecialHi::execFixPos (0x8109471c): every frame the gravity (normal once the script raises RA-Bit 17) and the control energy
// for the floor (touching it: no gravity) or the air
static void spin_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    g->accel[1] = ra_bit(x, 17) ? -icf(w, e, 3023) : icf(w, e, 4007) * -icf(w, e, 3023);
    bool floor = !air(e);
    spin_control(w, e, floor);
    if (floor) off(x, BRAWL_KE_GRAVITY);
    else on(x, BRAWL_KE_GRAVITY);
    spin_speed(x);
}

// --- Hand Slap -----------------------------------------------------------------------------------------------------

// The floor's height under x: the fighter's floor line (soGroundModuleImpl::getDownCorrectPos), else the fighter's height.
static f32 floor_at(const World *w, const Entity *e, f32 x)
{
    f32 dist;
    Vec2 n;
    u32 fl;
    Vec2 p = { x, e->posture.pos.y };
    if (e->coll.floor_line >= 0 && env_floor_project(w, e->coll.floor_line, p, &dist, &n, &fl)) return p.y + dist;
    return e->posture.pos.y;
}

// ref: ftDonkeyStatusUniqProcessSpecialLwLoop::execFixPosCounter (0x81094aa0): when the script raises RA-Bit 17 (the frames of each slap)
// the bit goes off and, on the floor, each live hitbox moves to its place along the floor ahead of him: IC 4013 apart (the first at
// -1.5 spacings, plus IC 4014 forward), 2 above the floor under it
static void slap_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 17)) return;
    x->ra_bit[0] &= ~(1u << 17);
    if (air(e)) return;
    f32 lr = (f32)(e->posture.facing < 0 ? -1 : 1), sc = brawl_char(w, e)->model_scale;
    f32 sp = icf(w, e, 4013), fw = icf(w, e, 4014);
    for (u32 i = 0; i < 4 && i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        f32 px = e->posture.pos.x + (sp * (f32)i - 1.5F * sp + fw * lr) * sc;
        f32 fy = floor_at(w, e, px);
        hb->offset = v3(0.0F, fy - e->posture.pos.y + 2.0F, (px - e->posture.pos.x) * lr);
    }
}

static bool dk_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case DK_SH_START:   // ref: ftDonkeyStatusUniqProcessShoulderStart::initStatus (0x81097238): Link.sendEventNodes(0, event 27) puts the victim in
                        // Shouldered_Donkey_Start, Capture.setIgnoreCatching(1), Hit.setInvincibleFrameGlobal(IC 23086)
        brawl_cargo_event(w, e, 27, 0);
        // (another game's fighter, or ours on a split's other side: the boundary carries it off the floor, sm_xhit.h)
        if (x->catch_victim >= 0 && x->catch_victim < w->nentities && !entity_peer(&w->entities[x->catch_victim], e)) xg_hold_carry(w, &w->entities[x->catch_victim], true);
        e->hit.body.invincible = brawl_ic_basic_i(w, e, 23086);
        e->hit.body.timed = 1;
        return true;
    case DK_SH_WALK: case DK_LIFT_WALK: brawl_cargo_walk_init(w, e, status == DK_LIFT_WALK); return true;   // ref: ShoulderWalk::initStatus (0x81097388), SuperLiftWalk (0x81096D64)
    case DK_TH_F: case DK_TH_F + 1: case DK_TH_F + 2: case DK_TH_LW:   // ref: ThrowCommon::initStatus (0x810975AC): event 28 with the victim's throw motion (RA-Basic 0 - 57)
        brawl_cargo_event(w, e, 28, x->ra_int[0] - 57);   // (the event carries RA-Basic 0 less 57: the victim's own throw motions 423..426)
        return true;
    case DK_N_ATTACK: {   // ref: ftDonkeyStatusUniqProcessSpecialNAttack::initStatus (0x809e8fe0): RA-Basic 3 = the charge (capped at IC 24000) x IC 24001
        s32 c = x->la_int[64];
        if (c > brawl_ic_basic_i(w, e, 24000)) c = brawl_ic_basic_i(w, e, 24000);
        x->ra_int[3] = c * brawl_ic_basic_i(w, e, 24001);
        return true;
    }
    case DK_S: headbutt(w, e, true); return true;
    case DK_HI: spin_init(w, e); return true;
    default: return false;
    }
}

static bool dk_exec(World *w, Entity *e, s32 status)
{
    if (status == DK_SH_WALK || status == DK_LIFT_WALK) {   // ref: ShoulderWalk::execStatus (0x81097418), SuperLiftWalk (0x81096DF4)
        brawl_cargo_walk_exec(w, e, status == DK_LIFT_WALK);
        return true;
    }
    if (status == DK_S) {
        headbutt(w, e, false);
        return true;
    }
    return false;
}

static bool dk_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status >= DK_SH_START && status <= DK_SH_LAST) {
        // ref: ShoulderStart / ShoulderCommon::exitStatus (0x81096F88): into another cargo status nothing happens; into a throw RA-Basic 0
        // is its motion (480 + the throw) for ThrowCommon's init; out of the cargo (any other status) Catch.catchCut(0, 0): the grab
        // break's damage to the victim and the victim let go
        if (next >= DK_SH_START && next <= DK_SH_LAST) return true;
        if (next >= DK_TH_F && next <= DK_TH_LW) {
            brawl_ext(e)->ra_int[0] = 480 + (next - DK_TH_F);
            return true;
        }
        brawl_cargo_cut(w, e, true);
        return true;
    }
    if (status >= DK_TH_F && status <= DK_TH_LW) {   // ref: ThrowCommon::exitStatus (0x810976D8): Catch.catchCut(0, 0)
        brawl_cargo_cut(w, e, true);
        return true;
    }
    (void)next;
    if (status == DK_N_ATTACK) {   // ref: ...SpecialNAttack::exitStatus (0x809e9090): the charge is spent
        brawl_ext(e)->la_int[64] = 0;
        return true;
    }
    return false;
}

static bool dk_fixpos(World *w, Entity *e, s32 status)
{
    switch (status) {
    case DK_HI: spin_fixpos(w, e); return true;
    case DK_LW_LOOP: slap_fixpos(w, e); return true;
    default: return false;
    }
}

// ref: ftDonkeyTransactor::processUpdate (0x809e8d60): while the stored charge (LA-Basic 64) is full (IC 24000 loops) a smoke effect (ef_donkey 4,
// PtcDonkeyGiantPunchSmoke, 0x20004) follows bone 34 and the body flashes (common-effect script 26); LA-Bit 61 says it is on. It goes when the charge
// drops below full (the punch spends it). The flash's end isn't asked for (the script ends itself). Claim brawl.donkey.charge-effect.
static void dk_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    bool on_ = (x->la_bit[61 / 32] >> (61 % 32)) & 1;
    bool full = x->la_int[64] >= brawl_ic_basic_i(w, e, 24000);
    if (full && !on_) {
        f32 f[10] = { 0 };
        s32 iv[10] = { 0 };
        iv[0] = 0x20004, iv[1] = 34, f[8] = 1.0F;
        brawl_gfx_event(w, e, 0x11010000u, f, iv, 10);
        brawl_gfx_common_flash(w, e, 26);
        x->la_bit[61 / 32] |= 1u << (61 % 32);
    } else if (!full && on_) {
        f32 f[3] = { 0 };
        s32 iv[3] = { 0x20004, 0, 0 };
        brawl_gfx_event(w, e, 0x11150000u, f, iv, 3);
        x->la_bit[61 / 32] &= ~(1u << (61 % 32));
    }
}

// The air Hand Slap: down-B in the air starts nothing (the probe's sp_donkey_slap_air: he stays in his jump; he has no SpecialAirLw motion). The
// term is in the common special terms and fires here; the game's reason for not making the change isn't found (divergence brawl.donkey.air-lw).
static bool dk_refuse(World *w, Entity *e, s32 action)
{
    (void)w;
    return action == DK_LW && air(e);
}

const BrawlUniq kBrawlUniqDonkey = { .kind = 0x01, .init = dk_init, .exec = dk_exec, .exit = dk_exit, .fixpos = dk_fixpos, .refuse = dk_refuse, .update = dk_update };
