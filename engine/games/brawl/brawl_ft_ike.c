// brawl_ft_ike.c — Ike's specials (brawl_uniq.h): Eruption (0x112 start, 0x117 loop, 0x118 / 0x119 end), Quick Draw (0x113 start,
// 0x11A hold, 0x11B dash, 0x11C attack, 0x11D end), Aether (0x114 / 0x11E / 0x11F / 0x120), Counter (0x115, 0x121 hit).
// SpecialN's classes are in sora_melee.rel (ftIkeStatusUniqProcessSpecialN*: the same code as Marth's Shield Breaker with Ike's constants);
// SpecialS, SpecialHi, SpecialLw, Final and wnIkeSword are ft_ike.rel's (module 119 in our dumps, named from the live vtables). Read with
// tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_ike_*). Constants:
// brawl_article.c kIkeParams (claim brawl.ike.params).
#include "brawl_uniq.h"
#include "sm_xhit.h"

#include <string.h>

#include "brawl_cliff.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "sm_hit.h"

enum {
    IKE_N_START = 0x112, IKE_S_START = 0x113, IKE_HI1 = 0x114, IKE_LW = 0x115, IKE_FINAL_START = 0x116, IKE_N_LOOP = 0x117,
    IKE_N_END = 0x118, IKE_N_END_MAX = 0x119, IKE_S_HOLD = 0x11A, IKE_S_DASH = 0x11B, IKE_S_ATTACK = 0x11C, IKE_S_END = 0x11D,
    IKE_HI2 = 0x11E, IKE_HI3 = 0x11F, IKE_HI4 = 0x120, IKE_LW_HIT = 0x121,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static s32 sit_kind(const Entity *e) { return air(e) ? 2 : 0; }   // Situation.getKind: 0 ground, 2 air
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }   // "+5 &= ~128"

// soKineticUtility::clearUnableEnergy
static void clear_unable(BrawlExt *x, int id)
{
    BrawlEnergy *en = &x->en[id];
    en->speed[0] = en->speed[1] = en->accel[0] = en->accel[1] = 0.0F;
    off(x, id);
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

// Attack.setPower for every live attack part (the uniq processes' power override at their fix position).
static void set_power(Entity *e, f32 power)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state != SM_HB_OFF) hb->damage = power;
    }
}

// --- Eruption (ftIkeStatusUniqProcessSpecialN*) -------------------------------------------------------------------

// The start's energies for its situation: the stop energy (air: mode 6, ground: mode 0) from the summed speed's x (times k), braking by
// IC 4001 with no acceleration or stable speed; in the air gravity from the rising speed only. RA-Basic 2 holds the situation.
static void eruption_energies(World *w, Entity *e, f32 k, bool from_init)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    if (air(e)) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] * k, 0.0F);
        st->accel[0] = st->accel[1] = 0.0F;
        st->brake[0] = icf(w, e, 4001);
        st->brake[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1] < 0.0F && from_init ? 0.0F : s[1]);
        x->ra_int[2] = 2;
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0] * k, 0.0F);
        if (from_init) {
            st->accel[0] = st->accel[1] = 0.0F;
            st->brake[0] = icf(w, e, 4001);
            st->brake[1] = 0.0F;
        } else {
            off(x, BRAWL_KE_GRAVITY);
        }
        st->stable[0] = st->stable[1] = 0.0F;
        x->ra_int[2] = 0;
    }
}

// ref: ftIkeStatusUniqProcessSpecialNStart::initStatus (0x80AABF28): the speed x IC 4000 kept; the control and motion energies off
static void eruption_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    eruption_energies(w, e, icf(w, e, 4000), true);
    off(x, BRAWL_KE_CONTROL);
    off(x, BRAWL_KE_MOTION);
}

// ref: ftIkeStatusUniqProcessSpecialNLoop::initStatus (0x80AAC5D0): the charge is IC 24000 loops of the loop motion's end frame (30
// of its 31 frames); RA-Basic 0 counts the frames (the action's concurrent loop) and RA-Bit 17 ends it
static void eruption_loop_init(World *w, Entity *e) { brawl_ext(e)->ra_int[1] = ici(w, e, 24000) * 30; }

// ref: ftIkeStatusUniqProcessSpecialNEnd::initStatus (0x80AACA08): the motion energy on
static void eruption_end_init(Entity *e) { brawl_ext(e)->en_on |= 1u << BRAWL_KE_MOTION; }

// ref: ftIkeStatusUniqProcessSpecialNEnd::execFixPos (0x80AACA4C): every attack part's power is IC 24001 + (RA-Basic 0 / 30, the
// charge's whole seconds) x IC 24002
static void eruption_end_fixpos(World *w, Entity *e)
{
    s32 frames = brawl_ext(e)->ra_int[0];
    set_power(e, (f32)(ici(w, e, 24001) + (frames / 30) * ici(w, e, 24002)));
}

// ref: ftIkeStatusUniqProcessSpecialNEndMax::execFixPos (0x80AACC0C): the full charge's recoil, once: Damage.addDamage(IC 4002) as
// the first attack part is out (RA-Bit 18 says it was dealt)
static void eruption_max_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->hit.hb[0].state != SM_HB_OFF && !ra_bit(x, 18)) {
        e->fighter.percent += icf(w, e, 4002);
        ra_set(x, 18, true);
    }
}

// --- Quick Draw (ftIkeStatusUniqProcessSpecialS) ------------------------------------------------------------------

// The dash's energies for its situation (init and a change of situation): the stop energy (air: mode 6, ground: mode 0) at `sx`,
// braking by IC 4008 (air) / 4007 (ground), no limit; gravity, control and motion off. RA-Basic 0 holds the situation.
static void quick_dash_energies(World *w, Entity *e, f32 sx)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    brawl_ke_reset(w, e, BRAWL_KE_STOP, air(e) ? 6 : 0, sx, 0.0F);
    st->brake[0] = icf(w, e, air(e) ? 4008 : 4007);
    st->brake[1] = 0.0F;
    st->limit[0] = -1.0F;
    st->limit[1] = 0.0F;
    clear_unable(x, BRAWL_KE_GRAVITY);
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
    x->ra_int[0] = sit_kind(e);
}

// The attack's and the end's energies (L81098b48 / L81099194): in the air the stop energy (mode 6) at the summed speed's x times a
// factor and gravity from its y, on the ground the stop energy (mode 0) and no gravity; control and motion off on a change.
static void quick_after_energies(World *w, Entity *e, f32 sx, const f32 s[2], bool change)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    if (air(e)) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sx, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sx, 0.0F);
        clear_unable(x, BRAWL_KE_GRAVITY);
    }
    st->limit[0] = -1.0F;
    st->limit[1] = 0.0F;
    x->ra_int[0] = sit_kind(e);
    if (change) {
        clear_unable(x, BRAWL_KE_CONTROL);
        clear_unable(x, BRAWL_KE_MOTION);
    }
}

// ref: ftIkeStatusUniqProcessSpecialS::initStatus (m119 0x81098640)
static void quick_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    f32 lr = (f32)e->posture.facing;
    switch (status) {
    case IKE_S_START:   // a falling start keeps IC 4014 of its fall
        if (air(e) && s[1] < 0.0F) brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1] * icf(w, e, 4014));
        break;
    case IKE_S_DASH: {   // the speed IC 4003 / 4004 plus the charge (RA-Basic 2 frames) x IC 4005 / 4006, along the facing
        f32 n = (f32)x->ra_int[2];
        quick_dash_energies(w, e, lr * (air(e) ? icf(w, e, 4004) + n * icf(w, e, 4006) : icf(w, e, 4003) + n * icf(w, e, 4005)));
        break;
    }
    case IKE_S_ATTACK:   // Attack.setPowerAddStatus(RA-Basic 1 x IC 4011): the hold's frames add to the power
        x->atk_add_status = (f32)x->ra_int[1] * icf(w, e, 4011);
        quick_after_energies(w, e, s[0] * icf(w, e, air(e) ? 4010 : 4009), s, false);
        break;
    case IKE_S_END:
        quick_after_energies(w, e, s[0] * icf(w, e, air(e) ? 4013 : 4012), s, false);
        break;
    default: break;
    }
}

// ref: ftIkeStatusUniqProcessSpecialS::execStatus (m119 0x81098D48): a change of situation resets the energies (the dash keeps its
// speed with the other braking; the attack's RA-Bit 21 takes its speed down to the end's factor first)
static void quick_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (status == IKE_S_DASH) {
        if (sit_kind(e) != x->ra_int[0]) quick_dash_energies(w, e, s[0]);
        return;
    }
    // the search's status change came after the frame's hitbox placement: the attack's hitboxes are placed afresh on the next frame
    // (the probe's pos_prev equals pos then, no sweep from the pose they were made with; claim brawl.ike.quickdraw-search)
    if (status == IKE_S_ATTACK && e->sm.frame == 1)
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state == SM_HB_FIRST) e->hit.hb[i].state = SM_HB_NEW;
    if (status == IKE_S_ATTACK && ra_bit(x, 21)) {
        x->en[BRAWL_KE_STOP].speed[0] = s[0] * icf(w, e, air(e) ? 4013 : 4012);
        ra_set(x, 21, false);
    }
    if ((status == IKE_S_ATTACK || status == IKE_S_END) && sit_kind(e) != x->ra_int[0]) {
        sum_speed(x, s);
        quick_after_energies(w, e, s[0], s, true);
    }
}

// The Search the dash holds (m119 0x8109954C: Search.set(0, 0, {0, IC 4016, IC 4015, IC 4017}): a sphere of radius IC 4017 (x 0, y IC 4016,
// z IC 4015 in its bone's space), on the body's YRotN node (bone reference 3, the XRotN's child 11 at 11.24 up the body: the
// probe's search hit fits the sphere there on the ground and in the air, tests/brawl/sp_ike_quickdraw_hit_charged and _air_slash; the
// fit is by the transitions' ticks, claim brawl.ike.quickdraw-search): an opponent's hurtbox in it makes notifyEventCollisionSearch set
// RA-Bit 19 and the search check change the status to SpecialSAttack (0x11C). As Snake's C4 start looks for its Inert Collision
// (brawl_ft_snake.c).
static bool quick_search(World *w, Entity *e)
{
    const BrawlChar *ch = brawl_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    s32 bone = ch->bone_ref[3];
    if (bone < 0 || (u32)bone >= nb) return false;
    Vec3 c = mat43_apply(&m[bone], v3(0.0F, icf(w, e, 4016), icf(w, e, 4015)));
    f32 r = icf(w, e, 4017);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f == e || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_BRAWL) continue;
        const HitBody *body = &f->hit.body;
        if (body->state >= 2 || body->timed >= 2) continue;
        for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &f->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(c, c, r, hu->wa, hu->wb, hu->radius)) return true;
        }
    }
    return false;
}

// ref: ftIkeStatusUniqProcessSpecialS::execFixPos (m119 0x8109941C): a grounded dash at a ledge ends (Ground.isStCliff)
static void quick_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == IKE_S_DASH && x->pending_status < 0 && e->situation == SM_GROUND && brawl_cliff_st(w, e)) x->pending_status = IKE_S_END;
}

// ftIke::notifyEventCollisionSearch / SearchCheck (m119 0x81092838 / 0x81092950): a fighter in the dash's search sphere sets RA-Bit 19
// and changes the status to SpecialSAttack, after the frame's contacts (the probe: the hurtboxes of that tick are still the dash's pose)
static void ike_late(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status != IKE_S_DASH || e->fighter.hitlag > 0 || !quick_search(w, e)) return;
    ra_set(x, 19, true);
    brawl_change_status(w, e, IKE_S_ATTACK);
    brawl_psa_run_fresh(w, e);
    brawl_sound_step(w, e, true);   // the effect thread's frame 0 is on the change tick too (the probe: the attack's Sword Glow)
}

// --- Aether (ftIkeStatusUniqProcessSpecialHi) ---------------------------------------------------------------------

// The control energy of the wind-up and of the fall after the jump (mode 11 on the ground, else 0, at `sx`): the air drift with its
// stable speed the fighter's maximum air speed (attribute 0x7C, IC 3029) and 100 on y (ref: SpecialHi::initStatus m119 0x81097168;
// mulXSpeedMax by IC 4019 is called before that line overwrites the stable speed, so it changes nothing)
static void aether_control(World *w, Entity *e, f32 sx, bool ground)
{
    BrawlExt *x = brawl_ext(e);
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, ground ? 11 : 0, sx, 0.0F);
    x->en[BRAWL_KE_CONTROL].stable[0] = icf(w, e, 3029);
    x->en[BRAWL_KE_CONTROL].stable[1] = 100.0F;
}

static void aether_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case IKE_HI1:
        aether_control(w, e, 0.0F, !air(e));
        x->ra_int[0] = sit_kind(e);
        clear_unable(x, BRAWL_KE_STOP);
        clear_unable(x, BRAWL_KE_GRAVITY);
        clear_unable(x, BRAWL_KE_MOTION);
        break;
    case IKE_HI2:   // the jump is the motion's own root motion (mode 3 on the ground, 5 turned and scaled in the air)
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, air(e) ? 5 : 3, 0.0F, 0.0F);
        clear_unable(x, BRAWL_KE_STOP);
        clear_unable(x, BRAWL_KE_CONTROL);
        clear_unable(x, BRAWL_KE_GRAVITY);
        break;
    case IKE_HI4:
        clear_unable(x, BRAWL_KE_CONTROL);
        clear_unable(x, BRAWL_KE_MOTION);
        break;
    default: break;
    }
}

// ref: ftIkeStatusUniqProcessSpecialHi::execStatus (m119 0x81097550)
static void aether_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (status == IKE_HI1 && sit_kind(e) != x->ra_int[0]) {   // a change of situation redoes the control energy at the summed x
        aether_control(w, e, s[0], !air(e));
        x->ra_int[0] = sit_kind(e);
    }
    if (status == IKE_HI2) {
        // the rise: while the script's RA-Bit 17 and 20 are up, the root motion is scaled by IC 4018 going up (else 1)
        if (ra_bit(x, 17) && ra_bit(x, 20)) x->en[BRAWL_KE_MOTION].stable[1] = x->en[BRAWL_KE_MOTION].speed[1] > 0.0F ? icf(w, e, 4018) : 1.0F;
        if (ra_bit(x, 18)) {   // the fall's drift
            aether_control(w, e, 0.0F, false);
            ra_set(x, 18, false);
        }
    }
}

// --- Counter (ftIkeStatusUniqProcessSpecialLw) --------------------------------------------------------------------

// ref: SpecialLw::initStatus / execStatus (m119 0x81097BBC / 0x81097FDC): on the ground the stop energy (mode 0) at the summed x with
// gravity and control off; in the air the stop energy (mode 6) at the speed x IC 4021 (at the start) braking IC 4022, gravity from
// rest (from the speed's y after a change of situation) at -IC 4023 up to IC 4024, control off. RA-Basic 0 holds the situation.
static void counter_energies(World *w, Entity *e, bool from_init)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (air(e)) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, from_init ? s[0] * icf(w, e, 4021) : s[0], 0.0F);
        x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4022);
        x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, from_init ? 0.0F : s[1]);
        x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4023);
        x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4024);
        clear_unable(x, BRAWL_KE_CONTROL);
        x->ra_int[0] = 2;
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0], 0.0F);
        clear_unable(x, BRAWL_KE_GRAVITY);
        clear_unable(x, BRAWL_KE_CONTROL);
        x->ra_int[0] = 0;
    }
}

// ref: SpecialLw::execFixPos (m119 0x8109831C): the counter part is up while the script's RA-Bit 17 is (RA-Bit 18 says it's up)
static void counter_fixpos(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 18)) {
        if (ra_bit(x, 17)) x->counter = 1, ra_set(x, 18, true);
    } else if (!ra_bit(x, 17)) {
        x->counter = 0;
        ra_set(x, 18, false);
    }
}

// A contact on the counter part (ftIke::notifyEventCollisionShieldCheck, m119 0x810926DC): in SpecialLw with RA-Bit 19 set by the
// shield event Ike goes to SpecialLwHit facing the attacker (RA-Float 5) and both fighters stop IC 24007 frames (16). The hit's init
// (SpecialLw::initStatus 0x121 branch) makes the countered power x IC 4025 within IC 4027..4028 (IC 4026 / 4029 under g_ftManager
// +0x68: not read here) and the fix position powers every attack part with it. As Marth's (brawl_ft_marth.c). Claim brawl.ike.counter.
static void ike_countered(World *w, Entity *e, Entity *atk, f32 damage)
{
    BrawlExt *x = brawl_ext(e);
    s32 stop = ici(w, e, 24007);
    // (notifyEventCollisionShieldCheck's Posture.setLr(RA-Float 5): he turns to the attacker)
    // (another game's attacker: its x in Brawl's units, xg_unit_ratio)
    f32 ax = atk->game == e->game ? atk->posture.pos.x : atk->posture.pos.x * xg_unit_ratio(w, atk, e);
    if (ax != e->posture.pos.x) e->posture.facing = ax > e->posture.pos.x ? 1 : -1;
    x->counter = 0;
    x->counter_dmg = damage;
    brawl_change_status(w, e, IKE_LW_HIT);
    brawl_psa_run_fresh(w, e);
    if (e->fighter.hitlag < stop) e->fighter.hitlag = stop;
    if (atk->fighter.hitlag < stop) atk->fighter.hitlag = stop;
}

// The counter part's sphere (the Shield data of SpecialLw, IC 4030..4033: TopN-relative offset x y z and size; node IC 24008 is 0, TopN):
// SpecialLw's shield part is a sphere of radius 10 at 8.7 up, the one a hitbox must touch, whichever side it comes from.
static bool ike_counter_sphere(World *w, const Entity *e, Vec3 *c, f32 *r)
{
    Entity *m = (Entity *)e;   // (the parameter reads take a mutable fighter; they don't change it)
    f32 lr = (f32)e->posture.facing;
    *c = v3(e->posture.pos.x + icf(w, m, 4032) * lr, e->posture.pos.y + icf(w, m, 4031), e->posture.pos.z - icf(w, m, 4030) * lr);
    *r = icf(w, m, 4033);
    return true;
}

// --- dispatch -----------------------------------------------------------------------------------------------------

static bool ike_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case IKE_N_START: eruption_init(w, e); break;
    case IKE_N_LOOP: eruption_loop_init(w, e); break;
    case IKE_N_END: case IKE_N_END_MAX: eruption_end_init(e); break;
    case IKE_S_START: case IKE_S_DASH: case IKE_S_ATTACK: case IKE_S_END: quick_init(w, e, status); break;
    case IKE_HI1: case IKE_HI2: case IKE_HI4: aether_init(w, e, status); break;
    case IKE_LW: counter_energies(w, e, true); break;
    case IKE_LW_HIT: {
        f32 p = x->counter_dmg * icf(w, e, 4025);
        if (p < icf(w, e, 4027)) p = icf(w, e, 4027);
        if (p > icf(w, e, 4028)) p = icf(w, e, 4028);
        x->ra_float[4] = p;
        break;
    }
    default: break;
    }
    return true;
}

static bool ike_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case IKE_N_START:
        if (sit_kind(e) != brawl_ext(e)->ra_int[2]) eruption_energies(w, e, 1.0F, false);
        break;
    case IKE_S_DASH: case IKE_S_ATTACK: case IKE_S_END: quick_exec(w, e, status); break;
    case IKE_HI1: case IKE_HI2: aether_exec(w, e, status); break;
    case IKE_LW:
        if (sit_kind(e) != brawl_ext(e)->ra_int[0]) counter_energies(w, e, false);
        break;
    default: break;
    }
    return true;
}

static bool ike_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)w;
    (void)next;
    if (status == IKE_LW) {   // ref: SpecialLw::exitStatus (m119 0x81098534)
        brawl_ext(e)->counter = 0;
        return true;
    }
    return false;
}

static bool ike_fixpos(World *w, Entity *e, s32 status)
{
    switch (status) {
    case IKE_N_END: eruption_end_fixpos(w, e); return true;
    case IKE_N_END_MAX: eruption_max_fixpos(w, e); return true;
    case IKE_S_DASH: quick_fixpos(w, e, status); return true;
    case IKE_LW: counter_fixpos(e); return true;
    case IKE_LW_HIT:   // every attack part at the countered power (SpecialLw::execFixPos)
        if (brawl_ext(e)->ra_float[4] > 0.0F) set_power(e, (f32)(s32)brawl_ext(e)->ra_float[4]);
        return true;
    default: return false;
    }
}

// The attack log of Ike's statuses (getFtStatusData(0x22, status), read from the ikefox dump's table: log kind 2 for all): Eruption 19
// (0x112 forces, the loop and ends go on), Quick Draw 58 (0x113 forces), Aether 59 (0x114 forces), Counter 60 (0x115 forces, the hit
// goes on), the Final Smash 61 (0x116 forces). Claim brawl.hit.log-id.
static bool ike_log(s32 status, u8 *id, bool *force)
{
    static const u8 kId[] = { 19, 58, 59, 60, 61, 19, 19, 19, 58, 58, 58, 58, 59, 59, 59, 60, 61, 61, 61, 61, 61 };   // 0x112..0x126
    static const u8 kForce[] = { 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    if (status < 0x112 || status > 0x126) return false;
    *id = kId[status - 0x112];
    *force = kForce[status - 0x112];
    return true;
}

const BrawlUniq kBrawlUniqIke = { .kind = 0x22, .init = ike_init, .exec = ike_exec, .exit = ike_exit, .fixpos = ike_fixpos,
                                  .log = ike_log, .countered = ike_countered, .late = ike_late,
                                  .counter_sphere = ike_counter_sphere };
