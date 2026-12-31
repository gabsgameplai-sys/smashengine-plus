// brawl_ft_peach.c — Peach's specials and her float (brawl_uniq.h): Toad (0x112, the hit 0x11D), Peach Bomber (0x113 start, 0x117 the hop, 0x118 the
// butt, 0x119 the end), Peach Parasol (0x114 start, 0x11A open and fall, 0x11B end, 0x11C landing), Vegetable (0x115) and the float (0x11E, Fuwafuwa).
// Peach has almost no status code of her own: ftPeachStatusUniqProcess exists for AttackS4Start (the smash's weapon lottery) and SpecialLw
// (the vegetable lottery) and Final; the rest runs on the action scripts, the status data (kinetic type, situation) and the kinetic types
// 100..110 of ftPeachKineticTransactor::changeKinetic (ft_peach.rel, module 103 in our dumps; read with tools/brawl_lift.py, docs/porting/brawl.md
// step 4, checked against the Dolphin probe: tests/brawl/sp_peach_*). The constants are IC-Basic 4000+ / 24000+ (kPeachParams, brawl_article.c;
// claim brawl.peach.params). Her weapons (Toad and the umbrella: brawl_art_peach.c) and the vegetables are articles / items.
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_sound.h"
#include "brawl_status.h"
#include "sm_hit.h"

enum {
    PE_N = 0x112, PE_S = 0x113, PE_HI = 0x114, PE_LW = 0x115, PE_FINAL = 0x116, PE_S_JUMP = 0x117, PE_S_BUTT = 0x118, PE_S_END = 0x119,
    PE_HI_OPEN = 0x11A, PE_HI_END = 0x11B, PE_HI_LAND = 0x11C, PE_N_HIT = 0x11D, PE_FLOAT = 0x11E,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool la_bit(const BrawlExt *x, int n) { return (x->la_bit[n / 32] >> (n % 32)) & 1; }
static void la_set(BrawlExt *x, int n, bool v)
{
    if (v) x->la_bit[n / 32] |= 1u << (n % 32);
    else x->la_bit[n / 32] &= ~(1u << (n % 32));
}
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }

// The main energies' summed speed at the status change (soKineticModuleImpl::getSumSpeed): the kinetic hook is given it.
static f32 side(const Entity *e) { return e->posture.facing > 0 ? 1.0F : -1.0F; }

// --- the kinetic types ---------------------------------------------------------------------------------------------

// ref: ftPeachKineticTransactor::changeKinetic (m103 / sora_melee.rel 0x80A3C1F0) and its changeKineticSub per type 100 .. 110. The offsets of the
// transactor the code writes (+0x7c / +0x80) are the gravity energy's acceleration and terminal speed; the control energy's acceleration and top
// speed (+0xB0 / +0xB8); the stop energy's acceleration, stable speed, brake and limit (+0x108 / +0x110 / +0x118 / +0x120). Claim brawl.peach.kinetic.
static bool pe_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *ct = &x->en[BRAWL_KE_CONTROL], *gr = &x->en[BRAWL_KE_GRAVITY], *st = &x->en[BRAWL_KE_STOP];
    switch (type) {
    case 100:   // Parasol, air start: the drift at IC 4023 of the speed, gravity at rest and accelerating -IC 4024
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0] * icf(w, e, 4023), 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, 0.0F);
        gr->accel[1] = -icf(w, e, 4024);
        return true;
    case 101:   // Parasol, after the start: the root motion in the air, from the speed, steered by the stick (pe_energy) and scaled by IC 4022
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 5, sum[0], sum[1]);
        x->en[BRAWL_KE_MOTION].stable[0] = 0.0F;
        x->en[BRAWL_KE_MOTION].stable[1] = icf(w, e, 4022);
        return true;
    case 102:   // Parasol open: the drift and the fall from the speed, gravity slowed to IC 4026 of its acceleration and terminal speed
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, 0.0F);   // (the lifted call passes the summed y as the x of the gravity's vector and 0 as its y: it falls from rest)
        gr->accel[1] *= icf(w, e, 4026);
        gr->stable[1] *= icf(w, e, 4026);
        return true;
    case 103: {   // Bomber, ground start: the run at +- IC 4005 accelerating +- IC 4006 up to IC 4007, the root motion at rest
        f32 k = side(e) < 0.0F ? 1.0F : -1.0F;   // (the lifted code negates when lr >= 0)
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, k * icf(w, e, 4005), 0.0F);
            ct->accel[0] = k * icf(w, e, 4006);
        ct->accel[1] = 0.0F;
        ct->stable[0] = icf(w, e, 4007);
        ct->stable[1] = 0.0F;
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 6, 0.0F, 0.0F);
        return true;
    }
    case 104:   // Bomber, air start: gravity from IC 4008 up, the root motion at rest
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4008));
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 6, 0.0F, 0.0F);
        return true;
    case 105: {   // Bomber, the hop (0x117): the stop energy at IC 4009 (IC 4010 with RA-Bit 16) across, gravity IC 4011 up, accelerating -IC 4012
        f32 v = ra_bit(x, 16) ? icf(w, e, 4010) : icf(w, e, 4009);
        if (side(e) < 0.0F) v = -v;
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, v, 0.0F);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = st->stable[1] = -1.0F;
        st->limit[0] = st->limit[1] = -1.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4011));
        gr->accel[1] = -icf(w, e, 4012);
        gr->stable[1] = icf(w, e, 4013);
        return true;
    }
    case 106:   // Bomber, the butt's hop: the speed kept in the stop energy, braking IC 4014; gravity from the y, accelerating -IC 4015
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0F;
        st->brake[0] = icf(w, e, 4014);
        st->brake[1] = 0.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        gr->accel[1] = -icf(w, e, 4015);
        gr->stable[1] = icf(w, e, 4013);
        return true;
    case 107: {   // Bomber, the butt (0x118): the drift IC 4016 across, the rise IC 4017
        f32 v = icf(w, e, 4016);
        if (side(e) < 0.0F) v = -v;
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, v, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4017));
        return true;
    }
    case 108:   // Toad in the air (start): the stop energy from the speed over IC 4000, braking IC 4001 across; gravity from the y
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0] / icf(w, e, 4000), 0.0F);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0F;
        st->brake[0] = icf(w, e, 4001);
        st->brake[1] = -1.0F;
        st->limit[0] = st->limit[1] = -1.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        return true;
    case 109:   // Toad in the air (the hold): the stop energy as it was; the first time only (LA-Bit 61) gravity IC 4002 up, accelerating -IC 4003 to IC 4004
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0F;
        st->brake[0] = icf(w, e, 4001);
        st->brake[1] = -1.0F;
        st->limit[0] = st->limit[1] = -1.0F;
        if (!la_bit(x, 61)) {
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4002));
            la_set(x, 61, true);
        } else {
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, 0.0F);
        }
        gr->accel[1] = -icf(w, e, 4003);
        gr->stable[1] = icf(w, e, 4004);
        return true;
    case 110:   // the float: the drift alone, from the speed
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        return true;
    default: return false;
    }
}

// ref: the transactor's updateEnergy overrides (m103:e794 / ed5c, 0x81098EA8 / 0x81099470): in the Parasol's rise (101) the root motion is turned by the stick
// as the steered motion (mode 7) does it, from IC 4020 of its x (0.625) up to IC 4021 degrees (18) at full tilt, the larger angle held, the sign opposite the
// stick; in the open parasol (102) the drift is IC 4025 (1.2) times the air drift's acceleration and top speed when the stick is past IC 3145, none otherwise.
// Claim brawl.peach.parasol-energy.
static void pe_energy(World *w, Entity *e, int id, int post)
{
    BrawlExt *x = brawl_ext(e);
    s32 k = x->kinetic;
    if (post) return;
    if (k == 101 && id == BRAWL_KE_MOTION) {
        BrawlEnergy *mo = &x->en[BRAWL_KE_MOTION];
        f32 sx = x->pad.stick[0], th = icf(w, e, 4020);
        if (sm_absf(sx) > th) {
            f32 deg = (sm_absf(sx) - th) / (1.0F - th) * icf(w, e, 4021);
            f32 a = sx > 0.0F ? -(0.017453292F * deg) : 0.017453292F * deg;
            if (sm_absf(a) > sm_absf(mo->stable[0])) mo->stable[0] = a;
        }
    } else if (k == 102 && id == BRAWL_KE_CONTROL) {
        BrawlEnergy *ct = &x->en[BRAWL_KE_CONTROL];
        if (sm_absf(x->pad.stick[0]) >= icf(w, e, 3145)) {
            x->ctrl_mul = icf(w, e, 3027) * icf(w, e, 4025);
            ct->stable[0] = icf(w, e, 3029) * icf(w, e, 4025);
        } else {
            x->ctrl_mul = 0.0F;
            x->ctrl_add = 0.0F;
            ct->stable[0] = 0.0F;
        }
    }
}

// ref: ftPeachTransactor::notifyEventChangeSituation (0x80A3BD14): LA-Bit 61 (Toad's one-time rise) goes off on any situation but the air.
// LA-Bit 62 (the float used: Fuwafuwa's first event sets it, and her group script's three float terms require it off) goes off on the
// ground alone: ft_peach.rel's other situation handler (unnamed in the map; at 0x81093A00 in the probe's dump of a match) clears it for
// situation 0, not the air (2) or a ledge (1). Without it she floated once a match: the second float from the ground (the stick down with the
// jump held) and every later one were refused (Smash 4 playtest 2026-12-28 18:44 note 2's check; sp_peach_float_ground; claim brawl.peach.float-used)
static void pe_situation(World *w, Entity *e, Situation s)
{
    (void)w;
    if (s != SM_AIR) la_set(brawl_ext(e), 61, false);
    if (s == SM_GROUND) la_set(brawl_ext(e), 62, false);
}

// ref: the Vegetable's group terms (SpecialLw 10100) in Peach's own group script (data header word 22): not in the air (group 11 never) and not holding
// an item (group 1, requirement !0x1F)
static bool pe_refuse(World *w, Entity *e, s32 action)
{
    (void)w;
    return action == PE_LW && air(e);
}

static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}

// The Search the hop holds (SpecialSJump's Inert Collision: bone 0, kind 7, radius 3.5 at the origin): an opponent's hurtbox in it.
static bool bomber_search(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!x->inert_on) return false;
    f32 lr = (f32)e->posture.facing;
    Vec3 c = v3(e->posture.pos.x + x->inert_off.z * lr, e->posture.pos.y + x->inert_off.y, e->posture.pos.z - x->inert_off.x * lr);
    // (swept from the previous frame's place, as an attack part is: the probe's search hit fits it)
    Vec3 c0 = v3(e->posture.pos_prev.x + x->inert_off.z * lr, e->posture.pos_prev.y + x->inert_off.y, e->posture.pos_prev.z - x->inert_off.x * lr);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f == e || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_BRAWL) continue;
        const HitBody *body = &f->hit.body;
        if (body->state >= 2 || body->timed >= 2) continue;
        for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &f->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(c0, c, x->inert_size, hu->wa, hu->wb, hu->radius)) return true;
        }
    }
    return false;
}

// ref: ftPeach::notifyEventCollisionSearch / SearchCheck (m103:95a4 / 9660, 0x81093CB8 / 0x81093D74): in the hop (0x117) a search hit sets RA-Bit 17 and
// the check changes the status to the butt (0x118), after the frame's contacts. Claim brawl.peach.bomber-search.
static void pe_late(World *w, Entity *e, s32 status)
{
    if (status != PE_S_JUMP || e->fighter.hitlag > 0 || !bomber_search(w, e)) return;
    ra_set(brawl_ext(e), 17, true);
    brawl_change_status(w, e, PE_S_BUTT);
}

// ref: ftPeachTransactor::notifyEventCollisionShield / ShieldCheck (0x80A3BDEC / 0x80A3BE98): in Toad (0x112) a contact on the counter part sends her to the hit
// (0x11D) and both stop: the hit stop of the contact (the defender's value of its power). Claim brawl.peach.counter.
static void pe_countered(World *w, Entity *e, Entity *atk, f32 damage)
{
    BrawlExt *x = brawl_ext(e);
    (void)atk;
    x->counter = 0;
    brawl_change_status(w, e, PE_N_HIT);
    brawl_psa_run_fresh(w, e);
    (void)damage;
    // (the stop is 10 frames whatever the contact: the probe's jab (2.1) and forward smash (15.75) both; claim brawl.peach.counter)
    if (e->fighter.hitlag < 10) e->fighter.hitlag = 10;
}

// Toad's counter part as a sphere: no data for it was found, so it is fitted to the probe's scenarios. Fox's blaster (sp_peach_n_laser) is met the tick its
// hitbox first reaches 42..49 on the way to a Peach at 60 (facing it), and the jab (sp_peach_n_hit, hit_air) is met on the ground at its first frame but not
// when she is 17 up: a sphere of radius 7 in front of her (10 across, 9.25 up) fits all three; the hurt capsules alone meet the blaster two ticks late
// (claim brawl.peach.counter-sphere).
static bool pe_counter_sphere(World *w, const Entity *e, Vec3 *c, f32 *r)
{
    (void)w;
    *c = v3(e->posture.pos.x + 10.0F * (f32)e->posture.facing, e->posture.pos.y + 9.25F, e->posture.pos.z);
    *r = 7.0F;
    return true;
}

// ref: ftPeachKineticTransactor::changeKinetic (0x80A3C1F0): a kinetic change from type 106 (the butt's hop) first takes the vertical speed over IC 4019
// (2) (and sets the control energy from the horizontal over IC 4018; the probe's x carries over unchanged, so only the y is made). Claim brawl.peach.hop-end.
static bool pe_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)status; (void)next;
    BrawlExt *x = brawl_ext(e);
    if (x->kinetic == 106) x->en[BRAWL_KE_GRAVITY].speed[1] /= icf(w, e, 4019);
    return false;
}

// ref: ftPeachStatusUniqProcessAttackS4Start::initStatus (0x810979D8): the forward smash's weapon (club, pan, racket: LA-Basic 64 of the script) is drawn
// again, randi(3), until it differs from the last one. Claim brawl.peach.fsmash-weapon.
static bool pe_init_common(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == 0xBD) {   // Dead: Toad's one-time rise (LA-Bit 61) does not carry over to the next stock (Fighter::onStart clears the LA bits)
        la_set(x, 61, false);
        return false;
    }
    if (status != 0x2A) return false;
    s32 t;
    do {
        t = (s32)rng_gameplay(w, entity_index(w, e), "peach_fsmash", 3);
    } while (t == x->la_int[64]);
    x->la_int[64] = t;
    return false;   // (the status goes on as the common one)
}

// ref: ftPeachStatusUniqProcessSpecialLw::initStatus (0x81099A54): the vegetable lottery (brawl_art_peach.c)
static bool pe_init(World *w, Entity *e, s32 status)
{
    if (status == PE_LW) brawl_peach_lw_init(w, e);
    return true;
}

// The air Item_Throw (the override of action 0x9B) goes on over a landing: the game's throw lands in its own status and the landing group (9) does not take it
// (the probe: the turnip thrown in a jump, Peach lands at state frame 29 of 30 and stays in Item_Throw). Claim brawl.peach.throw-landing.
static void pe_exec_common(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status == 0x9B) brawl_ext(e)->groups &= ~(1u << 9);
}

const BrawlUniq kBrawlUniqPeach = { .kind = 0x0C, .exit = pe_exit, .kinetic = pe_kinetic, .situation = pe_situation, .refuse = pe_refuse, .late = pe_late, .countered = pe_countered, .energy = pe_energy, .init_common = pe_init_common, .init = pe_init, .exec_common = pe_exec_common, .counter_sphere = pe_counter_sphere };
