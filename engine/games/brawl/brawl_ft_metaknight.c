// brawl_ft_metaknight.c — Meta Knight's specials (brawl_uniq.h): Mach Tornado (0x112 start, 0x117 spin, 0x118 end),
// Drill Rush (0x113 start, 0x119 rush, 0x11A end), Shuttle Loop (0x114, 0x11D loop, 0x11E end: scripts alone) and
// Dimensional Cape (0x115, 0x11C: scripts alone). Most of his specials run on his own kinetic types, 100..107
// (ftMetaknightKineticTransactor::changeKinetic, sora_melee.rel 0x80A63A28) and their energy updates (its
// updateEnergySub methods, called per energy by the kinetic type); the uniq processes are the spin's rate (0x117) and
// the drill's pitch (0x119, 0x11A). Read with tools/brawl_lift.py from the mariomk dump; which update runs for which
// type and energy was traced live (BRAWL_PROBE_TRACEFN on the methods: the controller energy for 100/101/106, gravity
// for 101, the motion energy for 104). Checked against the Dolphin probe (tests/brawl/sp_metaknight_*). Constants:
// brawl_article.c kMetaknightParams (claim brawl.metaknight.params).
#include "brawl_uniq.h"

#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "sm_env.h"

enum {
    MK_N_START = 0x112, MK_S_START = 0x113, MK_HI = 0x114, MK_LW = 0x115, MK_N_SPIN = 0x117, MK_N_END = 0x118,
    MK_S_RUSH = 0x119, MK_S_END = 0x11A,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static f32 lr(const Entity *e) { return (f32)e->posture.facing; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}

// Situation.setKind(2) with Ground.setCorrect(5): off the ground, the air correction
static void to_air(World *w, Entity *e)
{
    brawl_set_situation(w, e, SM_AIR);
    brawl_ext(e)->correct = 5;
}

// --- kinetic types ------------------------------------------------------------------------------------------------

// ref: ftMetaknightKineticTransactor::changeKinetic (0x80A63A28). `sum` is the main energies' speed
// (ftKineticTransactHelper::preHelpProcess); a type entered from its own pair keeps it, else it is scaled.
static bool mk_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *ctl = &x->en[BRAWL_KE_CONTROL], *gr = &x->en[BRAWL_KE_GRAVITY], *st = &x->en[BRAWL_KE_STOP];
    bool spin = prev == 100 || prev == 101, drill = prev == 102 || prev == 103;
    switch (type) {
    case 100:   // the spin on the ground: the controller (mode 17) x IC 4003, top speed IC 4004, braking IC 4007
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 17, spin ? sum[0] : sum[0] * icf(w, e, 4001), 0.0F);
        x->ctrl_mul = icf(w, e, 4003);
        ctl->stable[0] = icf(w, e, 4004), ctl->stable[1] = -1.0F;
        ctl->brake[0] = icf(w, e, 4007), ctl->brake[1] = -1.0F;
        return true;
    case 101:   // the spin in the air: the controller (mode 0) x IC 4005, top speed IC 4006; gravity from the speed
                // (+ IC 4000 on entering) falling by IC 4008 to at most IC 4009
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, spin ? sum[0] : sum[0] * icf(w, e, 4001), 0.0F);
        x->ctrl_mul = icf(w, e, 4005);
        ctl->stable[0] = icf(w, e, 4006), ctl->stable[1] = -1.0F;
        ctl->brake[0] = icf(w, e, 4007), ctl->brake[1] = -1.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, spin ? sum[1] : sum[1] + icf(w, e, 4000));
        gr->accel[1] = icf(w, e, 4008);
        gr->stable[1] = icf(w, e, 4009);
        return true;
    case 102: case 103:   // the drill's start: the stop energy (ground mode 0, air mode 6) x IC 4017, kept (no
                          // stable, no limit); in the air gravity from IC 4018 on entering, by IC 4019
        brawl_ke_reset(w, e, BRAWL_KE_STOP, type == 102 ? 0 : 6, drill ? sum[0] : sum[0] * icf(w, e, 4017), 0.0F);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = st->stable[1] = -1.0F;
        st->limit[0] = st->limit[1] = -1.0F;
        if (type == 103) {
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, drill ? sum[1] : icf(w, e, 4018));
            gr->accel[1] = icf(w, e, 4019);
        }
        return true;
    case 104:   // the rush: root motion turned by the pitch (motion mode 5, its angle set each frame: mk_energy)
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 5, 0.0F, 0.0F);
        x->en[BRAWL_KE_MOTION].stable[0] = 0.0F;
        return true;
    case 105:   // the cape's start: the stop energy (mode 6) from the speed x IC 4021 and y x IC 4022, kept
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0] * icf(w, e, 4021), sum[1] * icf(w, e, 4022));
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = st->stable[1] = -1.0F;
        st->limit[0] = st->limit[1] = -1.0F;
        return true;
    case 106:   // the cape's move: the controller on both axes (mode 11) x IC 4023 / 4025, top speeds IC 4024 /
                // 4026, from the speed; gravity reset and off
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 11, 0.0F, 0.0F);
        x->ctrl_mul = icf(w, e, 4023), x->ctrl_add = 0.0F;
        x->ctrl_mul_y = icf(w, e, 4025);
        ctl->stable[0] = icf(w, e, 4024), ctl->stable[1] = icf(w, e, 4026);
        ctl->speed[0] = sum[0], ctl->speed[1] = sum[1];
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, 0.0F);
        x->en_on &= ~(1u << BRAWL_KE_GRAVITY);
        return true;
    case 107:   // the common type 17 (root motion on both axes, mode 4) from the speed it had (the probe: SpecialLwAttack's
                // first frame keeps the cape's -2.5 before TransN moves it)
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 4, sum[0], sum[1]);
        x->en_on |= 1u << BRAWL_KE_MOTION;
        return true;
    default:
        return false;
    }
}

// ref: the transactor's updateEnergySub methods, by the type (traced live: see the file's head)
static void mk_energy(World *w, Entity *e, int id, int post)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[id];
    s32 k = x->kinetic;
    if ((k == 100 || k == 101) && id == BRAWL_KE_CONTROL && !post) {
        // (0x80A64300 / 0x80A644FC) moving into a wall: x turns round, y stops, and the fighter faces the other way
        bool wall = (en->speed[0] >= 0.0F && e->coll.rwall_line >= 0) || (en->speed[0] <= 0.0F && e->coll.lwall_line >= 0);
        if (wall) {
            en->speed[1] = 0.0F;
            en->speed[0] = -en->speed[0];
            e->posture.facing = (s8)-e->posture.facing;
        }
    } else if (k == 101 && id == BRAWL_KE_GRAVITY && !post) {
        // (0x80A64164) a press of B (RA-Bit 16, Mach Tornado's exec) after IC 24000 frames of the spin (RA-Basic 3,
        // counted by its script) lifts the fall by IC 4010; the rise is at most IC 4011
        if (x->ra_int[3] >= ici(w, e, 24000) && ra_bit(x, 16)) {
            en->speed[1] += icf(w, e, 4010);
            ra_set(x, 16, false);
            x->ra_int[3] = 0;
        }
        if (en->speed[1] > icf(w, e, 4011)) en->speed[1] = icf(w, e, 4011);
    } else if (k == 104 && id == BRAWL_KE_MOTION && !post) {
        // (0x80A646F8) the root motion turned by the body's pitch
        en->stable[0] = 0.017453292F * (-x->rot_x * (lr(e) < 0.0F ? -1.0F : 1.0F));
    } else if (k == 106 && id == BRAWL_KE_CONTROL && post && e->situation == SM_GROUND) {
        // (0x80A6480C) on the ground: moving up takes it off the ground, moving down stops y
        if (en->speed[1] > 0.0F) to_air(w, e);
        else if (en->speed[1] < 0.0F) en->speed[1] = 0.0F;
    }
}

// --- Mach Tornado -------------------------------------------------------------------------------------------------

// ref: ftMetaknightStatusUniqProcessSpecialNSpin::execStatus (0x80A63708): while RA-Basic 2 (IC 24001, set by the
// script) counts down, the spin's rate falls by IC 4014 a frame; a press of B marks RA-Bit 16, and once the script's
// RA-Basic 3 passes IC 24000 the press adds IC 4012 to the rate (taking a grounded spin into the air), within
// 0..IC 4013. After, the rate falls by IC 4015. The script ends the spin when the rate is at most IC 4016.
static void spin_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->ra_int[2] >= 0) {
        x->ra_int[2]--;
        f32 r = x->rate;
        if (x->pad.trigger & brawl_button_mask(1)) ra_set(x, 16, true);
        f32 v = r - icf(w, e, 4014);
        if (x->ra_int[3] >= ici(w, e, 24000) && ra_bit(x, 16)) {
            if (e->situation == SM_GROUND) {
                brawl_change_kinetic(w, e, 101);
                to_air(w, e);
            }
            v = r - icf(w, e, 4014) + icf(w, e, 4012);
        }
        if (v < 0.0F) v = 0.0F;
        else if (v > icf(w, e, 4013)) v = icf(w, e, 4013);
        x->rate = v;
    } else {
        f32 v = x->rate - icf(w, e, 4015);
        x->rate = v < 0.0F ? 0.0F : v;
    }
}

// --- Drill Rush ---------------------------------------------------------------------------------------------------

// ref: ftMetaknightStatusUniqProcessSpecialSRush::execStatus (m111 0x810E229C): the stick's y pitches the body by
// IC 4020 degrees a frame (Posture rot x), which turns the rush (mk_energy, type 104)
static void rush_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sy = x->pad.stick[1];
    if (sy == 0.0F) return;
    sy = sy < -1.0F ? -1.0F : sy > 1.0F ? 1.0F : sy;
    x->rot_x += -sy * icf(w, e, 4020);
}

// ref: SpecialSRush::exitStatus (0x810E23AC): out of the drill the pitch goes; into its end (0x11A) a floor at the
// fighter's feet takes it to the ground
static void rush_exit(World *w, Entity *e, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (next != MK_S_END) {
        x->rot_x = 0.0F;
        return;
    }
    f32 d;
    s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 0.5F }, &d);
    if (line >= 0 && d >= -(0.5F + 0.02F)) {   // (d: the floor's height over the point, so <= 0 here)
        brawl_set_situation(w, e, SM_GROUND);
        e->coll.floor_line = line;
    }
}

// ref: ftMetaknightStatusUniqProcessSpecialSEnd::execStatus (0x810E2544): the pitch unwinds by 2 / RA-Basic 2 of
// itself a frame (RA-Basic 2 = IC 24002, the script's), 0 when RA-Basic 2 is 0; exitStatus (0x810E26D4) clears it
static void send_exec(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t = x->ra_int[2];
    if (t <= 0) x->rot_x = 0.0F;
    else x->rot_x = x->rot_x - 2.0F * x->rot_x / (f32)t;
}

// --- the phases ---------------------------------------------------------------------------------------------------

static bool mk_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case MK_N_SPIN: spin_exec(w, e); return true;
    case MK_S_RUSH: rush_exec(w, e); return true;
    case MK_S_END: send_exec(e); return true;
    default: return false;
    }
}

static bool mk_exit(World *w, Entity *e, s32 status, s32 next)
{
    switch (status) {
    case MK_S_RUSH: rush_exit(w, e, next); return true;
    case MK_S_END: brawl_ext(e)->rot_x = 0.0F; return true;
    default: return false;
    }
}

// The attack log of his statuses (getFtStatusData(0x16, status), the table at 0x80B87FD0 in the mariomk dump: log
// kind 2): Mach Tornado 19 (the start forces), Drill Rush 58, Shuttle Loop 59 (0x114 forces, the loop goes on),
// SpecialLw's attack 60 (0x11B), the Final Smash 61; the cape (0x115, 0x11C) and the ends 0x11A / 0x11E log nothing.
static bool mk_log(s32 status, u8 *id, bool *force)
{
    static const u8 kId[] = { 19, 58, 59, 0, 61, 19, 19, 58, 0, 60, 0, 59, 0 };   // 0x112..0x11E
    static const u8 kForce[] = { 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 };
    if (status < 0x112 || status > 0x11E || !kId[status - 0x112]) return false;
    *id = kId[status - 0x112];
    *force = kForce[status - 0x112];
    return true;
}

const BrawlUniq kBrawlUniqMetaknight = { .kind = 0x16, .exec = mk_exec, .exit = mk_exit, .log = mk_log,
                                         .kinetic = mk_kinetic, .energy = mk_energy };
