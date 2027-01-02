// ssb64_ft_donkey.c — Donkey Kong's own statuses: the Giant Punch (special N: start, the charging loop,
// the punch and the fully charged punch, ground and air), the Spinning Kong (special HI: always entered in the
// air, a ground press hops him off the floor) and the Hand Slap (special LW: start, a loop that goes on while B
// is tapped, end). The Giant Punch's charge is kept between uses in the fighter's passive vars
// (SSB64PassiveVars.donkey), the stored charge of ssb64_states.h.
// His cargo hold (ThrowFWait .. ThrowAirFF, 235..245) is further down: the carry that follows the forward throw.
// ref: src/ft/ftchar/ftdonkey/ftdonkeyspecialn.c, ftdonkeyspecialhi.c, ftdonkeyspeciallw.c, ftdonkeythrowf*.c,
//      ftdonkey.h, ftdonkeystatus.h
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_states.h"

enum {
    DK_THROWFWAIT = 235, DK_THROWFWALKSLOW, DK_THROWFWALKMIDDLE, DK_THROWFWALKFAST, DK_THROWFTURN, DK_THROWFKNEEBEND,
    DK_THROWFFALL, DK_THROWFLANDING, DK_THROWFDAMAGE, DK_THROWFF, DK_THROWAIRFF,
};
enum {
    DK_SPECIALNSTART = 222, DK_SPECIALAIRNSTART, DK_SPECIALNLOOP, DK_SPECIALAIRNLOOP, DK_SPECIALNEND, DK_SPECIALAIRNEND,
    DK_SPECIALNFULL, DK_SPECIALAIRNFULL, DK_SPECIALHI, DK_SPECIALAIRHI, DK_SPECIALLWSTART, DK_SPECIALLWLOOP,
    DK_SPECIALLWEND,
};
// ref: ftdonkey.h FTDONKEY_GIANTPUNCH_*
#define GIANTPUNCH_CHARGE_MAX 10
#define GIANTPUNCH_CHARGE_DAMAGE_MUL 2    // each charge level adds this to the punch's new hitboxes
#define GIANTPUNCH_CHARGE_ANIM_SPEED 2.0F // the full charge's loop plays at double speed
#define GIANTPUNCH_VEL_MUL 8.0F           // the grounded punch's ground speed per level

// ref: ftdonkey.h FTDONKEY_SPINNINGKONG_* (the US build's air speed)
#define SPINNINGKONG_GROUND_ACCEL 0.025F
#define SPINNINGKONG_GROUND_VEL_MAX 26.0F
#define SPINNINGKONG_AIR_VEL_Y 20.3F
#define SPINNINGKONG_AIR_ACCEL 0.05F
#define SPINNINGKONG_AIR_VEL_MAX 38.0F
#define SPINNINGKONG_START_GRAVITY_MUL 0.07F
#define SPINNINGKONG_END_GRAVITY_MUL 1.0F
#define SPINNINGKONG_FALLSPECIAL_DRIFT 1.0F
#define SPINNINGKONG_LANDING_LAG 0.3F

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
#define PV(e) (&S64_PASSIVE(e)->donkey)

// Kirby's copied Giant Punch is this code on his own statuses (nFTKirbyStatusCopyDonkeySpecialN*: the same eight in the
// same order, KIRBY_OFF on) and his own stored charge (FTKirbyPassiveVars.copydonkey_charge_level): ftkirbycopydonkeyspecialn.c
// is ftdonkeyspecialn.c with those names. The N statuses below take their ids through ST().
#define KIRBY_OFF 20
static bool K(const World *w, const Entity *e) { return ssb64_char(w, e)->base.kind == 8; }   // nFTKindKirby
#define ST(w, e, id) ((id) + (K(w, e) ? KIRBY_OFF : 0))
#define CHARGE(w, e) (*(K(w, e) ? &S64_PASSIVE(e)->kirby.copydonkey_charge_level : &PV(e)->charge_level))

// ref: ftdonkey.h ftDonkeySpecialNStatusVars
typedef struct DonkeyNVars { s32 charge_level; s32 is_release, is_charging, is_cancel; } DonkeyNVars;
#define NV(e) S64_VARS(e, DonkeyNVars)

static bool tap_ba(const Entity *e) { return (e->input.tap & (SM_BTN_B | SM_BTN_A)) != 0; }

static void loop_set(World *w, Entity *e);
static void air_loop_set(World *w, Entity *e);
static void end_set(World *w, Entity *e);
static void air_end_set(World *w, Entity *e);

// ref: ftDonkeySpecialNProcDamage: a hit while charging loses the charge
void ssb64_donkey_n_proc_damage(World *w, Entity *e)
{
    CHARGE(w, e) = 0;
}

// ref: ftDonkeySpecialNStartProcUpdate / ftDonkeySpecialAirNStartProcUpdate
static void start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) loop_set(w, e); }
static void air_start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) air_loop_set(w, e); }

// ref: ftDonkeySpecialNStartProcInterrupt: B or A during the start releases at once
static void start_interrupt(World *w, Entity *e)
{
    (void)w;
    if (tap_ba(e)) NV(e)->is_release = 1;
}

// ref: ftDonkeySpecialNStartSwitchStatusAir / ftDonkeySpecialAirNStartSwitchStatusGround
static void start_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;   // mpCommonProcFighterOnEdge
    ssb64s_set_air(e);
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALAIRNSTART), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_DONKEY_N;
    ssb64s_clamp_air_x_max(w, e);
}
static void air_start_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonProcFighterLanding
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALNSTART), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_DONKEY_N;
}

// ref: ftDonkeySpecialNLoopProcUpdate: each time the loop's animation comes round, a level is added
// (from the second round); the tenth makes it full: the loop speeds up and DK stops charging
static void loop_update(World *w, Entity *e)
{
    f32 f = S64_ANIM_FRAME(e);
    if (!((f >= 0.0F) && (f < S64_ANIM_SPEED(e)))) return;
    DonkeyNVars *v = NV(e);
    if (v->is_charging && CHARGE(w, e) < GIANTPUNCH_CHARGE_MAX) {
        CHARGE(w, e)++;
        if (CHARGE(w, e) == GIANTPUNCH_CHARGE_MAX) {
            S64_ANIM_SPEED(e) = GIANTPUNCH_CHARGE_ANIM_SPEED;   // gcSetAnimSpeed
            ssb64_fx_colanim(w, e, SSB64_COLANIM_SPECIALN_CHARGE, 0);
            v->is_cancel = 1;
        }
    }
    if (v->is_cancel) ssb64s_wait_or_fall(w, e);
    else if (v->is_release) {
        if (e->situation == SM_AIR) air_end_set(w, e);
        else end_set(w, e);
    } else v->is_charging = 1;
}

// ref: ftDonkeySpecialNLoopProcInterrupt: on the ground a roll (the stick tapped sideways) keeps the
// charge; B or A punches; Z (the shield) stores it
static void loop_interrupt(World *w, Entity *e)
{
    if ((e->situation != SM_GROUND) || !ssb64_gate_escape_special_n_donkey(w, e)) {
        if (tap_ba(e)) NV(e)->is_release = 1;
        if (e->input.tap & SM_BTN_Z) NV(e)->is_cancel = 1;
    }
}

// ref: ftDonkeySpecialNLoopSetProcDamageAnimSpeed
static void loop_set_damage_speed(World *w, Entity *e)
{
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_DONKEY_N;
    if (CHARGE(w, e) == GIANTPUNCH_CHARGE_MAX) S64_ANIM_SPEED(e) = GIANTPUNCH_CHARGE_ANIM_SPEED;
}

// ref: ftDonkeySpecialNLoopSwitchStatusAir / ftDonkeySpecialAirNLoopSwitchStatusGround (PRESERVE_RUMBLE: none here)
static void loop_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALAIRNLOOP), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    loop_set_damage_speed(w, e);
    ssb64s_clamp_air_x_max(w, e);
}
static void air_loop_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALNLOOP), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    loop_set_damage_speed(w, e);
}

// ref: ftDonkeySpecialNLoopSetStatus / ftDonkeySpecialAirNLoopSetStatus
static void loop_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALNLOOP), 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    loop_set_damage_speed(w, e);
}
static void air_loop_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALAIRNLOOP), 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL | SSB64_PRESERVE_COLANIM);
    loop_set_damage_speed(w, e);
}

// ref: ftDonkeySpecialNEndProcUpdate: an uncharged-to-partly charged punch adds 2 damage a level to each
// hitbox its script makes (the full punch's script has its own)
static void end_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) <= 0.0F) {
        ssb64s_wait_or_fall(w, e);
        return;
    }
    if (e->sm.id == ST(w, e, DK_SPECIALNEND) || e->sm.id == ST(w, e, DK_SPECIALAIRNEND)) {
        for (int i = 0; i < 4; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_NEW) hb->damage += (f32)(NV(e)->charge_level * GIANTPUNCH_CHARGE_DAMAGE_MUL);
        }
    }
}

// ref: ftDonkeySpecialAirNEndSwitchStatusGround: a landing punch carries on on the ground, its hitboxes kept
static void air_end_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    s32 st = (e->sm.id == ST(w, e, DK_SPECIALAIRNEND)) ? ST(w, e, DK_SPECIALNEND) : ST(w, e, DK_SPECIALNFULL);
    ssb64_set_status(w, e, st, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM | SSB64_PRESERVE_HIT);
}

// ref: ftDonkeySpecialNGetStatusChargeLevelReset: the punch takes the stored charge
static void take_charge(World *w, Entity *e)
{
    NV(e)->charge_level = CHARGE(w, e);
    CHARGE(w, e) = 0;
}

// ref: ftDonkeySpecialNEndSetStatus: on the ground the punch slides 8 units a level
static void end_set(World *w, Entity *e)
{
    s32 st = ST(w, e, (CHARGE(w, e) == GIANTPUNCH_CHARGE_MAX) ? DK_SPECIALNFULL : DK_SPECIALNEND);
    ssb64_set_status(w, e, st, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    S64_VEL_GROUND(e).x = (f32)CHARGE(w, e) * GIANTPUNCH_VEL_MUL;
    take_charge(w, e);
}

// ref: ftDonkeySpecialAirNEndSetStatus
static void air_end_set(World *w, Entity *e)
{
    s32 st = ST(w, e, (CHARGE(w, e) == GIANTPUNCH_CHARGE_MAX) ? DK_SPECIALAIRNFULL : DK_SPECIALAIRNEND);
    ssb64_set_status(w, e, st, 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL | SSB64_PRESERVE_COLANIM);
    take_charge(w, e);
}

// ref: ftDonkeySpecialNInitStatusVars: a full stored charge punches at once
static void init_vars(World *w, Entity *e)
{
    DonkeyNVars *v = NV(e);
    v->is_release = (CHARGE(w, e) == GIANTPUNCH_CHARGE_MAX);
    v->is_charging = 0;
    v->is_cancel = 0;
}

// ref: ftDonkeySpecialNStartSetStatus / ftDonkeySpecialAirNStartSetStatus
static void start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALNSTART), 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_DONKEY_N;
    ssb64_play_anim_events(w, e);
    init_vars(w, e);
}
static void air_start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, DK_SPECIALAIRNSTART), 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_DONKEY_N;
    ssb64_play_anim_events(w, e);
    init_vars(w, e);
}

// --- special HI: the Spinning Kong (ref: ftdonkeyspecialhi.c) ----------------------------------------------

// ref: ftDonkeySpecialHiProcUpdate (ftAnimEndSetWait) / ftDonkeySpecialAirHiProcUpdate: the air spin ends helpless
// (FallSpecial: the full drift, an accelerating fall, no lag-skipping landing, 0.3 of the landing's animation,
// interruptible)
static void hi_update(World *w, Entity *e) { ssb64s_anim_end_wait(w, e); }
static void hi_air_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) <= 0.0F)
        ssb64_fallspecial_set(w, e, SPINNINGKONG_FALLSPECIAL_DRIFT, true, false, SPINNINGKONG_LANDING_LAG, true);
}

// ref: ftDonkeySpecialHiProcPhysics: a landed spin steers along the ground
static void hi_physics(World *w, Entity *e)
{
    (void)w;
    S64_VEL_GROUND(e).x += ((f32)S64_STICK_X(e) * SPINNINGKONG_GROUND_ACCEL * (f32)LR(e));   // ftPhysicsApplyClampGroundVelStickRange(0)
    if (S64_VEL_GROUND(e).x < -SPINNINGKONG_GROUND_VEL_MAX) S64_VEL_GROUND(e).x = -SPINNINGKONG_GROUND_VEL_MAX;
    else if (S64_VEL_GROUND(e).x > SPINNINGKONG_GROUND_VEL_MAX) S64_VEL_GROUND(e).x = SPINNINGKONG_GROUND_VEL_MAX;
    ssb64s_ground_transfer_air(e);
}

// ref: ftDonkeySpecialAirHiProcPhysics: nearly weightless until the script's flag 1, then full gravity; the stick steers
static void hi_air_physics(World *w, Entity *e)
{
    f32 mul = (FLAG(e, 1) != 0) ? SPINNINGKONG_END_GRAVITY_MUL : SPINNINGKONG_START_GRAVITY_MUL;
    ssb64s_gravity(e, ATTR(w, e, gravity) * mul, ATTR(w, e, tvel_base));
    ssb64s_air_x_stick(e, 0, SPINNINGKONG_AIR_ACCEL, SPINNINGKONG_AIR_VEL_MAX);
}

// ref: ftDonkeySpecialHiProcMap (mpCommonProcFighterOnFloor -> ftDonkeySpecialHiSwitchStatusAir)
static void hi_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, DK_SPECIALAIRHI, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);   // (PRESERVE_RUMBLE)
    if (S64_VEL_AIR(e).x < -SPINNINGKONG_AIR_VEL_MAX) S64_VEL_AIR(e).x = -SPINNINGKONG_AIR_VEL_MAX;
    else if (S64_VEL_AIR(e).x > SPINNINGKONG_AIR_VEL_MAX) S64_VEL_AIR(e).x = SPINNINGKONG_AIR_VEL_MAX;
}

// ref: ftDonkeySpecialAirHiProcMap (mpCommonProcFighterCliff -> ftDonkeySpecialAirHiSwitchStatusGround): a ledge
// is caught; landing carries the spin on along the ground
static void hi_air_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
    if (ev & SM_ENV_CLIFF) {
        ssb64s_cliffcatch_set(w, e);
    } else if (ev & SM_ENV_LANDED) {
        ssb64s_set_ground(e);
        ssb64_set_status(w, e, DK_SPECIALHI, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
        if (S64_VEL_GROUND(e).x < -SPINNINGKONG_GROUND_VEL_MAX) S64_VEL_GROUND(e).x = -SPINNINGKONG_GROUND_VEL_MAX;   // ftPhysicsClampGroundVel
        else if (S64_VEL_GROUND(e).x > SPINNINGKONG_GROUND_VEL_MAX) S64_VEL_GROUND(e).x = SPINNINGKONG_GROUND_VEL_MAX;
    }
}

// ref: ftDonkeySpecialHiSetStatusFlagGA: the air status in either case (the helpless spin has no ground start)
static void hi_enter(World *w, Entity *e)
{
    ssb64_set_status(w, e, DK_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    if (S64_VEL_AIR(e).x < -SPINNINGKONG_AIR_VEL_MAX) S64_VEL_AIR(e).x = -SPINNINGKONG_AIR_VEL_MAX;
    else if (S64_VEL_AIR(e).x > SPINNINGKONG_AIR_VEL_MAX) S64_VEL_AIR(e).x = SPINNINGKONG_AIR_VEL_MAX;
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
    FLAG(e, 1) = 0;
    // (status_vars.donkey.specialhi.unk_0x0 = 9: never read)
}
// ref: ftDonkeySpecialHiSetStatus: from the ground he leaves the floor with no upward speed
static void hi_set(World *w, Entity *e)
{
    ssb64s_set_air(e);
    S64_VEL_AIR(e).y = 0.0F;
    hi_enter(w, e);
}
// ref: ftDonkeySpecialAirHiSetStatus
static void hi_air_set(World *w, Entity *e)
{
    S64_VEL_AIR(e).y = SPINNINGKONG_AIR_VEL_Y;
    hi_enter(w, e);
}

// --- special LW: the Hand Slap (ref: ftdonkeyspeciallw.c) -------------------------------------------------

// ref: ftdonkey.h ftDonkeySpecialLwStatusVars
typedef struct DonkeyLwVars { s32 is_loop; } DonkeyLwVars;
#define LV(e) S64_VARS(e, DonkeyLwVars)

static void lw_loop_set(World *w, Entity *e);
static void lw_end_set(World *w, Entity *e);

// ref: ftDonkeySpecialLwStartProcUpdate (ftAnimEndCheckSetStatus)
static void lw_start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) lw_loop_set(w, e); }

// ref: ftDonkeySpecialLwLoopProcUpdate: each round of the slapping loop checks whether B was tapped during the last
// one (the tap is spent), else the slap ends
static void lw_loop_update(World *w, Entity *e)
{
    f32 f = S64_ANIM_FRAME(e);
    if ((f >= 0.0F) && (f < S64_ANIM_SPEED(e))) {
        if (LV(e)->is_loop != 0) LV(e)->is_loop = 0;
        else lw_end_set(w, e);
    }
}

// ref: ftDonkeySpecialLwLoopProcInterrupt
static void lw_loop_interrupt(World *w, Entity *e)
{
    (void)w;
    if (e->input.tap & SM_BTN_B) LV(e)->is_loop = 1;
}

// ref: ftDonkeySpecialLwLoopSetStatus / ftDonkeySpecialLwEndSetStatus / ftDonkeySpecialLwStartSetStatus
static void lw_loop_set(World *w, Entity *e) { ssb64_set_status(w, e, DK_SPECIALLWLOOP, 0.0F, 1.0F, SSB64_PRESERVE_NONE); }
static void lw_end_set(World *w, Entity *e) { ssb64_set_status(w, e, DK_SPECIALLWEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE); }
static void lw_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, DK_SPECIALLWSTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    LV(e)->is_loop = 0;
}


// --- the cargo hold: ThrowF's end shoulders the victim, and DK carries it ---------------------------------------
// ref: ftdonkeythrowf{wait,walk,turn,kneebend,fall,landing,damage,f}.c, ftcommonthrow.c:ftCommonThrowProcUpdate (the
// pickup's end), ftcommoncapture.c:ftCommonCaptureShoulderedSetStatus (the victim). DK's A or B throws forward (turned
// round first, in the air, with the stick held back); the carried fighter hangs on his heavy-item joint
// (ssb64_thrown_physics) until the throw's release event or its mashing out.
#define THROWFFALL_SKIPLANDING_VEL_Y_MAX (-20.0F)   // FTCOMMON_THROWFFALL_SKIPLANDING_VEL_Y_MAX
#define THROWFF_TURN_STICK_RANGE_MIN 20             // FTCOMMON_THROWFF_TURN_STICK_RANGE_MIN
#define THROWFF_TURN_FRAMES 6                       // FTCOMMON_THROWFF_TURN_FRAMES
#define THROWFLANDING_FRAMES 4.0F
#define KNEEBEND_SHORTHOP_FRAMES 3.0F               // FTCOMMON_KNEEBEND_SHORTHOP_FRAMES
#define KB_INPUT_STICK 1                            // FTCOMMON_KNEEBEND_INPUT_TYPE_*
#define KB_INPUT_BUTTON 2
#define STICKBUFFER_TICS_MAX 254

// ref: ftcommon.h ftCommonThrowFStatusVars / ftCommonThrowFFStatusVars
typedef struct DonkeyThrowFVars { f32 kneebend_frame, landing_frame; s32 input_source, jump_force, is_shorthop; } DonkeyThrowFVars;
typedef struct DonkeyThrowFFVars { s32 is_turn, turn_tics; } DonkeyThrowFFVars;
#define TV(e) S64_VARS(e, DonkeyThrowFVars)
#define FV(e) S64_VARS(e, DonkeyThrowFFVars)

bool ssb64_donkey_carrying(const Entity *e) { return e->sm.id >= DK_THROWFWAIT && e->sm.id <= DK_THROWFDAMAGE; }
bool ssb64_donkey_cargo(const Entity *e) { return e->sm.id >= DK_THROWFWAIT && e->sm.id <= DK_THROWAIRFF; }

static void throwf_fall_set(World *w, Entity *e);
static void throwf_wait_set(World *w, Entity *e);
static void throwf_walk_param(World *w, Entity *e, f32 frame_begin);

// ref: ftDonkeyThrowFWaitSetStatus
static void throwf_wait_set(World *w, Entity *e)
{
    if (e->situation == SM_AIR) ssb64s_set_ground(e);
    ssb64_set_status(w, e, DK_THROWFWAIT, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
}
void ssb64_donkey_throwf_wait_set(World *w, Entity *e) { throwf_wait_set(w, e); }

// ref: ftDonkeyThrowFFSetStatus (is_turn: the air throw backwards turns DK round first, six frames)
static void throwf_f_set(World *w, Entity *e, bool is_turn)
{
    bool ground = e->situation == SM_GROUND;
    ssb64_set_status(w, e, ground ? DK_THROWFF : DK_THROWAIRFF, 0.0F, 1.0F, ground ? SSB64_PRESERVE_NONE : SSB64_PRESERVE_FASTFALL);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->capture_immune_mask = SSB64_CATCH_MASK_ALL;
    FLAG(e, 2) = 0;
    FV(e)->is_turn = is_turn;
    if (is_turn) {
        LR(e) = -LR(e);
        FV(e)->turn_tics = THROWFF_TURN_FRAMES;
    }
    // another game's cargo: its own thrown pose (forward: the turn has faced him the way he throws) until the release
    Entity *xv = ssb64_xg_held(w, e, ssb64_ext(e)->catch_partner);
    if (xv) xg_hold_thrown(w, e, xv, XTHROW_F);
}

// ref: ftDonkeyThrowFFCheckInterruptThrowFCommon
static bool throwf_f_check(World *w, Entity *e)
{
    if (!(e->input.tap & (SM_BTN_A | SM_BTN_B))) return false;
    bool is_turn = (s64_iabs(S64_STICK_X(e)) >= THROWFF_TURN_STICK_RANGE_MIN) && ((S64_STICK_X(e) * LR(e)) < 0) &&
                   (e->situation == SM_AIR);
    throwf_f_set(w, e, is_turn);
    return true;
}

// ref: ftDonkeyThrowFKneeBendSetStatus
static void throwf_kneebend_set(World *w, Entity *e, s32 input_source)
{
    ssb64_set_status(w, e, DK_THROWFKNEEBEND, 0.0F, 0.0F, SSB64_PRESERVE_NONE);
    DonkeyThrowFVars *v = TV(e);
    v->jump_force = S64_STICK_Y(e);
    v->kneebend_frame = 0.0F;
    v->input_source = input_source;
    v->is_shorthop = 0;
}

// ref: ftDonkeyThrowFKneeBendCheckInterruptThrowFCommon
static bool throwf_kneebend_check(World *w, Entity *e)
{
    s32 src = ssb64s_kneebend_input_common(w, e);
    if (src == 0) return false;
    throwf_kneebend_set(w, e, src);
    return true;
}

// ref: ftDonkeyThrowFFallCheckInterruptPass (the drop through a platform, into ThrowFFall at frame 1)
static bool throwf_pass_check(World *w, Entity *e)
{
    if (!ssb64s_input_pass(e)) return false;
    ssb64s_pass_set_param(w, e, DK_THROWFFALL, 1.0F, SSB64_PRESERVE_NONE);
    return true;
}

// ref: ftDonkeyThrowFTurnSetStatus / ftDonkeyThrowFTurnCheckInterruptThrowFCommon
static void throwf_turn_set(World *w, Entity *e)
{
    FLAG(e, 1) = 0;
    ssb64_set_status(w, e, DK_THROWFTURN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static bool throwf_turn_check(World *w, Entity *e)
{
    if (!ssb64s_input_turn(e)) return false;
    throwf_turn_set(w, e);
    return true;
}

// ref: ftDonkeyThrowFWalkSetStatusParam / Default (ThrowFWalkSlow + the common walk status's offset)
static void throwf_walk_param(World *w, Entity *e, f32 frame_begin)
{
    s32 st = DK_THROWFWALKSLOW + (ssb64s_walk_status(S64_STICK_X(e)) - SSB64_ST_WALKSLOW);
    ssb64_set_status(w, e, st, frame_begin, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// ref: ftDonkeyThrowFWaitProcInterrupt: a held heavy item's throw (ftCommonHeavyThrowCheckInterruptCommon), the throw, the
// jump, a drop, a turn, the walk
static void throwf_wait_interrupt(World *w, Entity *e)
{
    if (ssb64_item_heavythrow_check(w, e) || throwf_f_check(w, e) || throwf_kneebend_check(w, e) || throwf_pass_check(w, e) || throwf_turn_check(w, e)) return;
    if (ssb64s_input_walk(e)) throwf_walk_param(w, e, 0.0F);
}

// ref: ftDonkeyThrowFWalkGetWalkAnimLength
static f32 throwf_walk_anim_length(const World *w, Entity *e, s32 st)
{
    switch (st) {
    case DK_THROWFWALKSLOW: return ATTR(w, e, throw_walkslow_anim_length);
    case DK_THROWFWALKMIDDLE: return ATTR(w, e, throw_walkmiddle_anim_length);
    default: return ATTR(w, e, throw_walkfast_anim_length);
    }
}

// ref: ftDonkeyThrowFWalkProcInterrupt: the same exits, then the walk speed the stick asks for
static void throwf_walk_interrupt(World *w, Entity *e)
{
    if (ssb64_item_heavythrow_check(w, e) || throwf_f_check(w, e) || throwf_kneebend_check(w, e) || throwf_pass_check(w, e)) return;
    if (ssb64s_input_wait(e)) {   // ftDonkeyThrowFWaitCheckInterruptThrowFWalk
        throwf_wait_set(w, e);
        return;
    }
    s32 st = DK_THROWFWALKSLOW + (ssb64s_walk_status(s64_iabs(S64_STICK_X(e))) - SSB64_ST_WALKSLOW);
    if (st != e->sm.id) {
        f32 div = throwf_walk_anim_length(w, e, e->sm.id);
        f32 mul = throwf_walk_anim_length(w, e, st);
        throwf_walk_param(w, e, (f32)(s32)(mul * (S64_ANIM_FRAME(e) / div)));
    }
}

// ref: ftDonkeyThrowFTurnProcUpdate / ProcInterrupt
static void throwf_turn_update(World *w, Entity *e)
{
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        LR(e) = -LR(e);
        S64_VEL_GROUND(e).x = -S64_VEL_GROUND(e).x;
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) throwf_wait_set(w, e);   // ftAnimEndCheckSetStatus
}
static void throwf_turn_interrupt(World *w, Entity *e)
{
    if (ssb64_item_heavythrow_check(w, e) || throwf_f_check(w, e)) return;
    throwf_kneebend_check(w, e);
}

// ref: ftDonkeyThrowFJumpSetStatus: the squat ends in an air status with the jump's velocity
static void throwf_jump_set(World *w, Entity *e)
{
    DonkeyThrowFVars kv = *TV(e);
    ssb64s_set_air(e);
    ssb64_set_status(w, e, DK_THROWFFALL, 0.0F, 0.0F, SSB64_PRESERVE_NONE);
    s32 vx, vy;
    if (kv.input_source == KB_INPUT_BUTTON) ssb64s_jump_force_button(S64_STICK_X(e), &vx, &vy, kv.is_shorthop != 0);
    else {
        vx = S64_STICK_X(e);
        vy = kv.jump_force;
    }
    S64_VEL_AIR(e).y = (vy * ATTR(w, e, jump_height_mul)) + ATTR(w, e, jump_height_base);
    S64_VEL_AIR(e).x = vx * ATTR(w, e, jump_vel_x);
    ssb64_ext(e)->tap_stick_y = STICKBUFFER_TICS_MAX;
}

// ref: ftDonkeyThrowFKneeBendProcUpdate / ProcInterrupt
static void throwf_kneebend_update(World *w, Entity *e)
{
    DonkeyThrowFVars *v = TV(e);
    v->kneebend_frame += 1.0F;
    if ((v->input_source == KB_INPUT_BUTTON) && (v->kneebend_frame <= KNEEBEND_SHORTHOP_FRAMES) && ssb64s_kneebend_button_release(e))
        v->is_shorthop = 1;
    if (ATTR(w, e, kneebend_anim_length) <= v->kneebend_frame) throwf_jump_set(w, e);
}
static void throwf_kneebend_interrupt(World *w, Entity *e)
{
    if (ssb64_item_heavythrow_check(w, e) || throwf_f_check(w, e)) return;
    DonkeyThrowFVars *v = TV(e);
    if (v->jump_force < S64_STICK_Y(e)) v->jump_force = S64_STICK_Y(e);
}

// ref: ftDonkeyThrowFFallSetStatus
static void throwf_fall_set(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) ssb64s_set_air(e);
    ssb64_set_status(w, e, DK_THROWFFALL, 0.0F, 0.0F, SSB64_PRESERVE_FASTFALL);
    ssb64s_clamp_air_x_max(w, e);
}
static void throwf_fall_interrupt(World *w, Entity *e) { if (!ssb64_item_heavythrow_check(w, e)) throwf_f_check(w, e); }

// ref: ftDonkeyThrowFLandingSetStatus / ProcUpdate (the landing lasts the one frame: the counter starts at 1)
static void throwf_landing_set(World *w, Entity *e)
{
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, DK_THROWFLANDING, 0.0F, 0.0F, SSB64_PRESERVE_NONE);
    TV(e)->landing_frame = 0.0F;
}
static void throwf_landing_update(World *w, Entity *e)
{
    DonkeyThrowFVars *v = TV(e);
    v->landing_frame += 1.0F;
    if (v->landing_frame <= THROWFLANDING_FRAMES) throwf_wait_set(w, e);
}

// ref: ftDonkeyThrowFFallProcMap: a landing from a hard fall costs the landing status
static void throwf_fall_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonCheckFighterLanding
    if (S64_VEL_AIR(e).y > THROWFFALL_SKIPLANDING_VEL_Y_MAX) throwf_wait_set(w, e);
    else throwf_landing_set(w, e);
}

// ref: ftDonkeyThrowFCommonProcMap (mpCommonProcFighterOnFloor: walking off an edge falls)
static void throwf_common_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) throwf_fall_set(w, e);
}

// ref: ftDonkeyThrowFDamageSetStatus: a hit that doesn't launch him flinches him in place, the victim held
void ssb64_donkey_throwf_damage_set(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    f32 resist = (x->knockback_resist_status < x->knockback_resist_passive) ? x->knockback_resist_passive : x->knockback_resist_status;
    x->damage_knockback -= resist;
    if (x->damage_knockback <= 0.0F) x->damage_knockback = 0.0F;
    ssb64_damage_launch(w, e, DK_THROWFDAMAGE, x->damage_queue, x->damage_knockback, x->damage_angle, x->damage_lr,
                        x->damage_index, x->damage_element, x->damage_player, false);
    Entity *v = ssb64_partner(w, x->catch_partner);
    if (v) ssb64_thrown_physics(w, v);   // ftCommonThrownProcPhysics + the parts transform
}

// Another game's cargo is gone (sm_xhit.h let_go). Mashed out (cut), he is thrown back as at home (ref: ftcommoncapture.c:
// ftCommonCaptureShoulderedProcInterrupt, ftCommonCaptureApplyCatchKnockback: on his own percent and weight); let go by its
// own game (a third party's hit, a KO), he stops carrying (in his flinch, once it ends: throwf_damage_update's carry is empty)
void ssb64_donkey_xg_let_go(World *w, Entity *e, bool cut)
{
    if (cut) {
        f32 kb = ssb64_knockback(w, (s32)e->fighter.percent, 0, 0, 30, 100, 0, ATTR(w, e, weight));
        ssb64_damage_launch(w, e, -1, 0, kb, 361, LR(e), 1, SSB64_ELEMENT_NORMAL, -1, true);
    } else if (e->sm.id != DK_THROWFDAMAGE) {
        ssb64s_wait_or_fall(w, e);
    }
}

// ref: ftDonkeyThrowFDamageProcUpdate: out of hitstun he is carrying again (falling, if airborne)
static void throwf_damage_update(World *w, Entity *e)
{
    SSB64DamageVars *v = S64_VARS(e, SSB64DamageVars);
    v->hitstun_tics = (s32)((f32)v->hitstun_tics - 1.0F);
    if (ssb64_ext(e)->is_hitstun) e->fighter.hitstun = v->hitstun_tics;   // (the trace reads the status's counter)
    if (v->hitstun_tics <= 0) {
        if (e->situation == SM_AIR) throwf_fall_set(w, e);
        else throwf_wait_set(w, e);
    }
}

// ref: ftDonkeyThrowFFProcUpdate: the model's turn, the release of the cargo, the end
static void throwf_f_update(World *w, Entity *e)
{
    DonkeyThrowFFVars *v = FV(e);
    if (v->is_turn != 0) {
        v->turn_tics--;
        f32 t = (f32)v->turn_tics / (f32)THROWFF_TURN_FRAMES;
        e->posture.rot.y = (LR(e) == +1) ? (F_CST_DTOR32(90.0F) - (t * F_CST_DTOR32(180.0F)))
                                         : (F_CST_DTOR32(-90.0F) + (t * F_CST_DTOR32(180.0F)));
        if (v->turn_tics == 0) v->is_turn = 0;
    }
    if (FLAG(e, 2) != 0) {
        SSB64Ext *x = ssb64_ext(e);
        Entity *vic = ssb64_partner(w, x->catch_partner);
        Entity *xv = ssb64_xg_held(w, e, x->catch_partner);
        if (xv) ssb64_xg_throw(w, e, xv, -LR(e));   // (another game's cargo: the throw's hit, launched by its own game)
        if (vic) {
            ssb64_thrown_physics(w, vic);
            ssb64_thrown_release_update(w, vic, -LR(e), 0, true);
        }
        FLAG(e, 2) = 0;
        x->catch_partner = -1;
        x->capture_immune_mask = SSB64_CATCH_MASK_NONE;
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_or_fall(w, e);
}

// ref: ftDonkeyThrowFFSwitchStatusAir / ftDonkeyThrowAirFFSwitchStatusGround: the throw carries on across an edge or a
// landing at the same frame
static void throwf_f_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;   // mpCommonProcFighterOnFloor
    ssb64s_set_air(e);
    ssb64_set_status(w, e, DK_THROWAIRFF, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
    ssb64_ext(e)->capture_immune_mask = SSB64_CATCH_MASK_ALL;
}
static void throwf_airf_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonProcFighterLanding
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, DK_THROWFF, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
    FV(e)->is_turn = 0;
    ssb64_ext(e)->capture_immune_mask = SSB64_CATCH_MASK_ALL;
}

// --- the table (ref: ftdonkeystatus.h dFTDonkeySpecialStatusDescs) -----------------------------------
#define S(id, name, upd, intr, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys, map }
static const StateDef kDonkeyStates[] = {
    S(DK_SPECIALNSTART, "SpecialNStart", start_update, start_interrupt, ssb64s_phys_ground_friction, start_map),
    S(DK_SPECIALAIRNSTART, "SpecialAirNStart", air_start_update, start_interrupt, ssb64s_phys_air_friction, air_start_map),
    S(DK_SPECIALNLOOP, "SpecialNLoop", loop_update, loop_interrupt, ssb64s_phys_ground_friction, loop_map),
    S(DK_SPECIALAIRNLOOP, "SpecialAirNLoop", loop_update, loop_interrupt, ssb64s_phys_air_friction, air_loop_map),
    S(DK_SPECIALNEND, "SpecialNEnd", end_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(DK_SPECIALAIRNEND, "SpecialAirNEnd", end_update, NULL, ssb64s_phys_air_friction, air_end_map),
    S(DK_SPECIALNFULL, "SpecialNFull", end_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(DK_SPECIALAIRNFULL, "SpecialAirNFull", end_update, NULL, ssb64s_phys_air_friction, air_end_map),
    S(DK_SPECIALHI, "SpecialHi", hi_update, NULL, hi_physics, hi_map),
    S(DK_SPECIALAIRHI, "SpecialAirHi", hi_air_update, NULL, hi_air_physics, hi_air_map),
    S(DK_SPECIALLWSTART, "SpecialLwStart", lw_start_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(DK_SPECIALLWLOOP, "SpecialLwLoop", lw_loop_update, lw_loop_interrupt, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(DK_SPECIALLWEND, "SpecialLwEnd", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(DK_THROWFWAIT, "ThrowFWait", NULL, throwf_wait_interrupt, ssb64s_phys_ground_friction, throwf_common_map),
    S(DK_THROWFWALKSLOW, "ThrowFWalkSlow", NULL, throwf_walk_interrupt, ssb64s_walk_physics, throwf_common_map),
    S(DK_THROWFWALKMIDDLE, "ThrowFWalkMiddle", NULL, throwf_walk_interrupt, ssb64s_walk_physics, throwf_common_map),
    S(DK_THROWFWALKFAST, "ThrowFWalkFast", NULL, throwf_walk_interrupt, ssb64s_walk_physics, throwf_common_map),
    S(DK_THROWFTURN, "ThrowFTurn", throwf_turn_update, throwf_turn_interrupt, ssb64s_phys_ground_friction, throwf_common_map),
    S(DK_THROWFKNEEBEND, "ThrowFKneeBend", throwf_kneebend_update, throwf_kneebend_interrupt, ssb64s_phys_ground_friction, throwf_common_map),
    S(DK_THROWFFALL, "ThrowFFall", NULL, throwf_fall_interrupt, ssb64s_phys_air_drift_fastfall, throwf_fall_map),
    S(DK_THROWFLANDING, "ThrowFLanding", throwf_landing_update, NULL, ssb64s_phys_ground_friction, throwf_common_map),
    S(DK_THROWFDAMAGE, "ThrowFDamage", throwf_damage_update, NULL, ssb64_damage_physics, ssb64s_map_update_kinetics),
    S(DK_THROWFF, "ThrowFF", throwf_f_update, NULL, ssb64s_phys_ground_friction, throwf_f_map),
    S(DK_THROWAIRFF, "ThrowAirFF", throwf_f_update, NULL, ssb64s_phys_air_drift, throwf_airf_map),
};

const StateDef *ssb64_donkey_state(s32 status)
{
    const StateDef *ht = ssb64_item_dk_heavythrow_state(status);   // HeavyThrowF .. B4 (246..249: ssb64_ft_link.c)
    if (ht) return ht;
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kDonkeyStates) || !kDonkeyStates[k].name) return NULL;
    return &kDonkeyStates[k];
}

// Kirby's copied Giant Punch (ssb64_ft_kirby.c): the eight N statuses on his ids, the same code (see ST()).
const StateDef *ssb64_kirby_copydonkey_state(s32 status)
{
    static StateDef copy[8];
    s32 k = status - KIRBY_OFF - DK_SPECIALNSTART;
    if (k < 0 || k >= 8) return NULL;
    if (!copy[k].name) {
        copy[k] = kDonkeyStates[DK_SPECIALNSTART + k - SSB64_ST_SPECIALSTART];
        copy[k].native_id = status;
    }
    return &copy[k];
}
void ssb64_kirby_copydonkey_set(World *w, Entity *e, bool air)
{
    if (air) air_start_set(w, e);
    else start_set(w, e);
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindDonkey]).
bool ssb64_donkey_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_N: if (enter) start_set(w, e); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) air_start_set(w, e); return true;
    case SSB64_SPECIAL_HI: if (enter) hi_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) hi_air_set(w, e); return true;
    case SSB64_SPECIAL_LW: if (enter) lw_set(w, e); return true;
    default: return false;   // no air down special
    }
}
