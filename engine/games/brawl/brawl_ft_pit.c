// brawl_ft_pit.c — Pit's specials (brawl_uniq.h): Palutena's Bow (0x112 start, 0x117 / 0x118 / 0x119 / 0x11A the charge and the aim, 0x116 the
// Final Smash), Angel Ring (0x113 start, 0x11B the spin, 0x11C end), Wings of Icarus (0x114 start, 0x11D flight, 0x11E end), Mirror Shield
// (0x115 start, 0x11F hold, 0x120 end). Most of each special is the moveset (the PSA scripts: motions, hitboxes, reflectors, the arrow and the
// bow as articles, brawl_art_pit.c); the code that is native is ft_pit.rel's (module 112 in our dumps, unnamed): the Angel Ring's spin rate and
// the bow's turn about its hand (SpecialSRevolve), the Mirror Shield's tilt (SpecialLwHold), Wings of Icarus's flight energies
// (ftPitKineticTransactor::changeKinetic, kinetic types 100..103), and the fall carried out of the flight (SpecialHiFly::exitStatus).
// Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_pit_*). Constants:
// brawl_article.c kPitParams (claim brawl.pit.params).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum {
    PIT_N = 0x112, PIT_S = 0x113, PIT_HI = 0x114, PIT_LW = 0x115, PIT_S_HOLD = 0x11B, PIT_S_END = 0x11C, PIT_HI_FLY = 0x11D, PIT_HI_END = 0x11E,
    PIT_LW_HOLD = 0x11F, PIT_LW_END = 0x120,
};
enum { NODE_RHAVE = 72, NODE_SHIELD = 46, SUB_LW_HOLD = 491 };

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// --- kinetic types (ref: ftPitKineticTransactor::changeKinetic 0x80A65110: 100..103; the rest are the base class's) -------------------------

// The air control and gravity of the base type 0 (ftKineticTransactor::changeKineticSub 0x8086B604): gravity from the vertical speed,
// the control energy (mode 0) from the horizontal
static void air_control(World *w, Entity *e, const f32 sum[2])
{
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
}

static bool pit_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *ctl = &x->en[BRAWL_KE_CONTROL], *gr = &x->en[BRAWL_KE_GRAVITY], *st = &x->en[BRAWL_KE_STOP];
    (void)prev;
    switch (type) {
    case 100:   // the bow's air start and charge: the air control, its top speed IC 3029 x IC 4000, none on y
        air_control(w, e, sum);
        ctl->stable[0] = icf(w, e, 3029) * icf(w, e, 4000);
        ctl->stable[1] = -1.0F;
        return true;
    case 101:   // the Angel Ring in the air: as 100 with IC 4007
        air_control(w, e, sum);
        ctl->stable[0] = icf(w, e, 3029) * icf(w, e, 4007);
        ctl->stable[1] = -1.0F;
        return true;
    case 102:   // the Wings of Icarus's air start: the air control with its speed x IC 4009, gravity's speed x IC 4010
        air_control(w, e, sum);
        ctl->speed[0] *= icf(w, e, 4009);
        gr->speed[1] *= icf(w, e, 4010);
        return true;
    case 103:   // the flight: gravity from the vertical speed with its terminal speed IC 4017, the control energy (mode 11: the stick on both
                // axes) with its own top speeds IC 4012 / 4015, brakes IC 4013 / 4016 and accelerations IC 4011 / 4014, and the stop energy
                // (mode 6) from the horizontal speed
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 11, 0.0F, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
        gr->stable[1] = icf(w, e, 4017);
        x->ctrl_mul = icf(w, e, 4011);
        x->ctrl_add = 0.0F;
        ctl->stable[0] = icf(w, e, 4012);
        ctl->stable[1] = icf(w, e, 4015);
        ctl->brake[0] = icf(w, e, 4013);
        ctl->brake[1] = icf(w, e, 4016);
        x->ctrl_mul_y = icf(w, e, 4014);
        (void)st;
        return true;
    default:
        return false;
    }
}

// ref: ftPitKineticTransactor::updateEnergy (0x80A65618): the flight's control energy adds IC 4018 to its acceleration (+0x40, which the energy
// applies to both axes, in the direction of the stick) on the frame the stick crossed its flick threshold on x (the flick counter is 0), else
// nothing; its +0x48 set alongside from the y flick is never read
static void pit_energy(World *w, Entity *e, int id, int post)
{
    BrawlExt *x = brawl_ext(e);
    if (x->kinetic != 103 || id != BRAWL_KE_CONTROL || post) return;
    f32 add = icf(w, e, 4018);
    x->ctrl_add = (x->pad.flick[0] & 255) == 0 ? add : 0.0F;
}

// --- Angel Ring (ftPitStatusUniqProcessSpecialSRevolve) ------------------------------------------------------------------------------------

// m112:e00c: the bow's hand (node 72) turned about x by RA-Float 4 degrees
static void revolve_apply(Entity *e)
{
    static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    brawl_node_override(e, NODE_RHAVE, brawl_ext(e)->ra_float[4], one);
}

// ref: SpecialSRevolve::initStatus (0x8109170C): RA-Float 4 the animation's rotation of the hand, RA-Float 5 the spin rate IC 4003 (degrees a frame)
static void revolve_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_float[4] = brawl_skel_node_rx(w, e, NODE_RHAVE);
    x->ra_float[5] = icf(w, e, 4003);
}

// ref: SpecialSRevolve::execStatus (0x810917B0): a press of B adds IC 4006 to the rate; the rate falls by IC 4004 a frame (at most IC 4005) and the
// spin ends once it is down to IC 4008
static void revolve_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 r = x->ra_float[5];
    if (x->pad.trigger & brawl_button_mask(1)) r += icf(w, e, 4006);
    if (r - icf(w, e, 4004) <= icf(w, e, 4008)) {
        x->pending_status = PIT_S_END;
        return;
    }
    r -= icf(w, e, 4004);
    if (r > icf(w, e, 4005)) r = icf(w, e, 4005);
    x->ra_float[5] = r;
    x->ra_float[4] += r;
    revolve_apply(e);
}

// --- Mirror Shield (ftPitStatusUniqProcessSpecialLwHold) -------------------------------------------------------------------------------------

// m112:e3cc: the shield node (46) scaled IC 4026 along x
static void shield_apply(World *w, Entity *e)
{
    const f32 sc[3] = { icf(w, e, 4026), 1.0F, 1.0F };
    brawl_node_override(e, NODE_SHIELD, brawl_skel_node_rx(w, e, NODE_SHIELD), sc);   // (its rotation as the animation has it)
}

// ref: SpecialLwHold::execStatus (0x81091BA4): RA-Float 4 follows the stick's y (up only, at most IC 4024 / 25) by IC 4025 of the gap a frame,
// and sets the hold motion's frame at that share of its length (the shield angled up)
static void shield_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sy = x->pad.stick[1], top = icf(w, e, 4024) / 25.0F;
    f32 target = sy < 0.0F ? 0.0F : sy > top ? top : sy;
    f32 t = x->ra_float[4];
    f32 step = (target - t) * icf(w, e, 4025);
    brawl_set_motion_frame(w, e, (t + step) * brawl_motion_end(w, e, SUB_LW_HOLD));
    x->ra_float[4] = t + step;
    shield_apply(w, e);
}

// --- the hooks -------------------------------------------------------------------------------------------------------------------------------

static bool pit_init(World *w, Entity *e, s32 status)
{
    if (status == PIT_S_HOLD) revolve_init(w, e);
    else if (status == PIT_LW_HOLD) shield_apply(w, e);
    return false;
}

static bool pit_exec(World *w, Entity *e, s32 status)
{
    if (status == PIT_S_HOLD) revolve_exec(w, e);
    else if (status == PIT_LW_HOLD) shield_exec(w, e);
    return false;
}

static bool pit_exec_stop(World *w, Entity *e, s32 status)
{
    if (status == PIT_S_HOLD) revolve_apply(e);
    else if (status == PIT_LW_HOLD) shield_apply(w, e);
    return false;
}

// ref: SpecialHiFly::exitStatus (0x81091A74): LA-Float 19 (the flight's fall carried on) times IC 4022
static bool pit_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (status == PIT_HI_FLY) brawl_ext(e)->la_float[19] *= icf(w, e, 4022);
    return false;
}

// --- the fighter's own (ftPit: onStart 0x8108CF4C, processUpdate 0x8108D084, notifyEventChangeSituation 0x8108D2B0) ------------------------------

static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }

// onStart: LA-Float 19 (the flight's fuel, in frames) IC 24003, LA-Float 20 (the Mirror Shield's health) IC 4027, LA-Float 21 (the strongest hit
// it took this frame) 0, LA-Basic 65 (a sound handle) -1 (taken as the marker that it ran: a value of 0 never stays); processUpdate: the fuel
// grows IC 4023 a frame up to IC 24003 and the shield's health IC 4028 up to IC 4027, except while the shield is being raised or held
static void pit_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->la_int[65] == 0) {
        x->la_float[19] = (f32)ici(w, e, 24003);
        x->la_bit[1] &= ~(1u << (61 - 32));
        x->la_float[20] = icf(w, e, 4027);
        x->la_float[21] = 0.0F;
        x->la_int[65] = -1;
    }
    f32 f = x->la_float[19] + icf(w, e, 4023);
    if (f > (f32)ici(w, e, 24003)) f = (f32)ici(w, e, 24003);
    x->la_float[19] = f;
    x->la_float[21] = 0.0F;
    if (x->status != PIT_LW && x->status != PIT_LW_HOLD) {
        f32 h = x->la_float[20] + icf(w, e, 4028);
        x->la_float[20] = h > icf(w, e, 4027) ? icf(w, e, 4027) : h;
    }
}

// notifyEventChangeSituation: LA-Bit 61 (flying) goes off on any situation but the air
static void pit_situation(World *w, Entity *e, Situation s)
{
    (void)w;
    if (s != SM_AIR) brawl_ext(e)->la_bit[1] &= ~(1u << (61 - 32));
}

const BrawlUniq kBrawlUniqPit = { .kind = 0x17, .init = pit_init, .exec = pit_exec, .exit = pit_exit, .exec_stop = pit_exec_stop,
                                  .kinetic = pit_kinetic, .energy = pit_energy, .update = pit_update, .situation = pit_situation };
