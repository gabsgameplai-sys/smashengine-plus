// melee_ft_kirby.c — Kirby's own code (ref: melee src/melee/ft/kinds/ftKirby, and the held fighter's states in
// ftCommon/ftCo_CaptureKirby.c, ftCo_CaptureWaitKirby.c, ftCo_ThrownKirby.c):
//   - the multi-jump (melee_ft_jumps.c), with the heavier "Met" jumps of the Captain, Sheik, Ice Climbers and Samus hats;
//   - neutral B, the Inhale (ftkirbyspecialn.c): the mouth that catches a fighter, the pull, the mouthful (walk, turn,
//     jump, struggle), the swallow (the victim comes out as the Copy Star and Kirby takes his ability) and the spit
//     (the Star the victim flies as). Items are not inhaled (the sim's items here are articles of fighters);
//   - the hat bookkeeping: gaining it (ftKb_SpecialN_800F1BAC), losing it (a taunt, a hit, ftKb_SpecialN_800F5D04),
//     the copied neutral special's entry (melee_ft_kirby_copy.c);
//   - the held fighter's states CaptureKirby, CaptureWaitKirby, ThrownKirbyStar, ThrownCopyStar, ThrownKirby.
// Side B, up B and down B are the template's (melee_ft_tmpl_rows.c) until their ports.
// Effects, sounds, the mouth variants of the model and the star's model are presentation and left out.
#include <string.h>

#include "melee_env.h"
#include "melee_ft_jumps.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define V(e) melee_kb_vars(e)
#define PAD_A (1u << 8)
#define PAD_B (1u << 9)

// the motion flags of the inhale's states (ref: ftkirbyspecialn.c, ftKirby/forward.h)
#define MF_KEEP_SFX (1u << 9)
#define MF_N_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX)                    // ftKb_MF_SpecialN_Coll
#define MF_N_CAPTURE_COLL (MF_N_COLL | MF_SKIP_MODEL)                   // ftKb_MF_SpecialN_Capture_Coll
#define MF_N_EATFALL_COLL (MF_GROUND_AIR_COLL | MF_SKIP_MODEL)          // ftKb_MF_SpecialN_EatFall_Coll
#define MF_N_LOOP_COLL (MF_N_CAPTURE_COLL | MF_SKIP_HIT | MF_KEEP_SFX)  // ftKb_MF_SpecialN_Loop_Coll
#define MF_N_LOOP_RUMBLE_COLL (MF_N_LOOP_COLL | (1u << 11))             // + Ft_MF_SkipRumble
#define MF_EAT_START (MF_KEEP_GFX | MF_SKIP_MODEL | MF_KEEP_SFX)        // 0x212
#define MF_EAT_TURN (MF_KEEP_GFX | MF_SKIP_MODEL | MF_SKIP_MAT_ANIM)    // 0x92
#define MF_EAT_FALL (MF_SKIP_MODEL | MF_SKIP_MAT_ANIM)                  // 0x90
enum { MOVE_N = 18 };   // FtMoveId

// mv.kb.specialhi (the jump squat's: x0 short hop, x4 the jump input)
enum { MV_EJ_SHORT = 0x0, MV_EJ_INPUT = 0x4 };
// mv.co.capturekirby (ref: ftCommon/types.h; the held fighter's), at fp+2340
enum { CK_OFF_X = 0x0, CK_OFF_Y = 0x4, CK_X8_X = 0x8, CK_X8_Y = 0xC, CK_X10_X = 0x10, CK_X10_Y = 0x14, CK_MASH = 0x18,
       CK_SCALE = 0x2C };
// mv.co.thrownkirby (the star's)
enum { TK_THROWER = 0x0, TK_X4 = 0x4, TK_X8 = 0x8, TK_XC = 0xC, TK_X10 = 0x10, TK_MASH = 0x14, TK_FLAGS = 0x18,
       TK_SCALE = 0x1C, TK_BOX = 0x28 };
enum { TKF_COPY = 1u << 0, TKF_LOSE_HAT = 1u << 1 };
// the callbacks of Kirby's row
enum { MCB_KB_GRAB = MCB_KB_BASE + 0, MCB_KB_GRAB_AIR, MCB_KB_GRABBED };

static Entity *partner_of(World *w, Entity *e)
{
    s32 v = H(e)->victim;
    return (v >= 0 && v < w->nentities) ? &w->entities[v] : NULL;
}

// ref: fighter.c:Fighter_UpdateModelScale: x34_scale.z (Game & Watch's flat depth, ftGw_Init_OnLoad) stands for the model's x
static void model_scale_reset(World *w, Entity *e)
{
    f32 s = ATTR(w, e, model_scaling);
    e->pose.bone[0].s = v3(melee_char(w, e)->base.kind == MELEE_FT_GAMEWATCH ? melee_gw_depth(w, e) : s, s, s);
}

// --- the hat ------------------------------------------------------------------------------------------

static bool has_hat(const Entity *e) { return melee_kb_cvars(e)->hat != MELEE_FT_KIRBY; }

// =====================================================================================================
// Multi-jump (ref: ftCo_JumpAerialF1.c; ftCo_Attack100.c:ftCo_800D7268 -> ftKb_SpecialN_800F1CD8)
// =====================================================================================================

// ref: ftKb_SpecialN_800F1CA0: the hats whose jumps are the "Met" set
static bool met_hat(const Entity *e)
{
    switch (melee_kb_cvars(e)->hat) {
    case MELEE_FT_CAPTAIN:
    case MELEE_FT_SEAK:
    case MELEE_FT_POPO:
    case MELEE_FT_NANA:
    case MELEE_FT_SAMUS: return true;
    default: return false;
    }
}
s32 melee_kb_jump_set(const Entity *e) { return met_hat(e) ? 1 : 0; }   // words past x2C (ftCo_800D7268)


// =====================================================================================================
// Neutral B: the Inhale (ref: ftkirbyspecialn.c)
// =====================================================================================================

// ref: ftKb_SpecialN_800F5B5C: the mouth
static Vec3 mouth(World *w, Entity *k)
{
    Vec3 p = k->posture.pos;
    p.x += KBA(w, k, specialn_x_offset_inhaled) * FACING(k);
    p.y += KBA(w, k, specialn_y_offset_inhaled);
    return p;
}

static void death_cbs(Entity *e) { (void)e; }   // ftKb_SpecialN_800F9070: death3_cb / death1_cb (the ability's end on a KO)

// ref: ftCommon_8007E2D0(fp, 16, grab, item, ftCo_800BD1DC) + x2225_b1
static void grab_setup(Entity *e, bool air)
{
    MeleeHit *h = H(e);
    h->grab_enabled = 1;
    h->catch_mask = 16;
    h->cb_grab = air ? MCB_KB_GRAB_AIR : MCB_KB_GRAB;
    h->cb_grabbed = MCB_KB_GRABBED;
    h->x2225_b1 = 1;
}

static void set_mask(Entity *e) { H(e)->capture_mask = 0x1FF; }   // ftCommon_8007E2F4(fp, 0x1FF)

// ref: ftKb_SpecialN_800F5F68 / 800F6070 (ftKb_SpecialN_Enter / ftKb_SpecialAirN_Enter without a hat)
static void inhale_enter(World *w, Entity *e, bool air)
{
    KbVars *v = V(e);
    MeleeHit *h = H(e);
    h->throw_flags = 0;
    CMD_VAR(e, 0) = CMD_VAR(e, 1) = 0;
    v->victim_kind = 4;
    v->loop_timer = (s32)KBA(w, e, jumpaerial_unk);
    const MeleeChar *c = melee_char(w, e);
    for (s32 i = 0; i < 3; i++) v->walk_frames[i] = melee_action_length(w, c, 311 + i);   // EatWalkSlow/Middle/Fast
    melee_change_motion(w, e, air ? KB_MS_AIRN : KB_MS_N, MF_NONE, 0.0F, 1.0F, 0.0F);
    h->no_cape_turn = 1;   // x2222_b2
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    grab_setup(e, air);
}
// ref: ftKb_SpecialN_Anim / ftKb_SpecialAirN_Anim: the mouth opens, then the loop
static void n_start_anim_common(World *w, Entity *e, bool air)
{
    (void)w;
    if (CMD_VAR(e, 0) != 0) CMD_VAR(e, 0) = 0;   // the wind effect (efAsync_Spawn)
    if (!melee_anim_remaining(e)) {
        melee_change_motion(w, e, air ? KB_MS_AIRNLOOP : KB_MS_NLOOP, MF_EAT_START, 0.0F, 1.0F, 0.0F);
        H(e)->no_cape_turn = 1;
        grab_setup(e, air);
    }
}
static void n_anim(World *w, Entity *e) { n_start_anim_common(w, e, false); }
static void airn_anim(World *w, Entity *e) { n_start_anim_common(w, e, true); }

// ref: ftKb_SpecialNLoop_IASA / ftKb_SpecialAirNLoop_IASA: held at least xE4 frames, then until B is let go
static void loop_iasa_common(World *w, Entity *e, bool air)
{
    (void)w;
    KbVars *v = V(e);
    if (v->loop_timer != 0) {
        v->loop_timer--;
        return;
    }
    if (!(IN(e)->held[0] & PAD_B)) melee_change_motion(w, e, air ? KB_MS_AIRNEND : KB_MS_NEND, MF_NONE, 0.0F, 1.0F, 0.0F);
}
static void loop_iasa(World *w, Entity *e) { loop_iasa_common(w, e, false); }
static void airloop_iasa(World *w, Entity *e) { loop_iasa_common(w, e, true); }
static void loop_anim(World *w, Entity *e) { (void)w, (void)e; }

static void nend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void airnend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);   // ftCo_Fall_Enter
}

// --- the catch (ref: fn_800F6210 / fn_800F6318: grab_cb) ---------------------------------------------

static void grabbed_fighter(World *w, Entity *e, bool air)
{
    melee_change_motion(w, e, air ? KB_MS_AIRNCAPTURE0 : KB_MS_NCAPTURE0, MF_EAT_START, 0.0F, 1.0F, 0.0F);
    H(e)->no_cape_turn = 1;
    V(e)->flags &= ~KBF_ITEM;
    set_mask(e);
}

// ref: ftCo_800BD1DC: the held fighter, drawn toward the mouth (`k` is the Kirby)
static void inhaled_enter(World *w, Entity *k, Entity *v)
{
    MeleeHit *h = H(v);
    // ftCo_ReleaseItemAndVictim: the held fighter has no item or fighter of his own here
    h->hitlag_partner = h->victim = entity_index(w, k);
    h->holding = 0;   // x221B_b5
    h->x221B_b7 = 0;
    v->posture.facing = -k->posture.facing;
    melee_change_motion(w, v, CO_MS_CAPTUREKIRBY, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_to_air(v);   // ftCommon_8007D5D4
    Vec3 m = mouth(w, k);
    MV_F(v, CK_X8_X) = KBA(w, k, specialn_z_offset_inhaled);
    MV_F(v, CK_X8_Y) = KBA(w, k, specialn_gravity_of_inhaled);
    MV_F(v, CK_OFF_X) = v->posture.pos.x - m.x;
    MV_F(v, CK_OFF_Y) = v->posture.pos.y - m.y;
    MV_F(v, CK_X10_X) = KBA(w, k, specialn_velocity_outer_grab_box);
    MV_F(v, CK_X10_Y) = KBA(w, k, specialn_velocity_inner_grab_box);
    MV_F(v, CK_SCALE + 0) = v->pose.bone[0].s.x;
    MV_F(v, CK_SCALE + 4) = v->pose.bone[0].s.y;
    MV_F(v, CK_SCALE + 8) = v->pose.bone[0].s.z;
    h->x2226_b2 = 1;
    melee_grab_init(v, KBA(w, k, specialn_base_duration));   // ftCommon_InitGrab(fp, 0, x5C)
    set_mask(v);
    melee_anim_step(w, v);   // ftAnim_8006EBA4
    melee_stop_velocities(v);   // ftCommon_8007E2FC
    h->cb_accessory1 = MCB_KIRBY_INHALED_ACC;
}

// ref: ftCo_800BD39C (accessory1_cb): the offset to the mouth closes by at most the grab boxes' speeds each frame, the
// model shrinking as it nears
void melee_kb_inhaled_acc(World *w, Entity *v)
{
    Entity *k = partner_of(w, v);
    if (!k || !H(v)->x2226_b2) return;
    Vec3 pos = v3(MV_F(v, CK_OFF_X), MV_F(v, CK_OFF_Y), 0.0F);
    // inlineB0: the shrink
    f32 dist = melee_sqrtf(pos.x * pos.x + pos.y * pos.y + pos.z * pos.z);
    f32 near = MV_F(v, CK_X8_X);
    if (dist < near) {
        f32 g = MV_F(v, CK_X8_Y);
        f32 s = (1.0F - g) + (dist / near) * g;
        v->pose.bone[0].s = v3(s * MV_F(v, CK_SCALE + 0), s * MV_F(v, CK_SCALE + 4), s * MV_F(v, CK_SCALE + 8));
    }
    // inlineB1: the step
    f32 lim_x = MV_F(v, CK_X10_X), lim_y = MV_F(v, CK_X10_Y);
    if (sm_absf(pos.x) > lim_x) pos.x = lim_x * (pos.x < 0.0F ? -1.0F : 1.0F);
    if (sm_absf(pos.y) > lim_y) pos.y = lim_y * (pos.y < 0.0F ? -1.0F : 1.0F);
    MV_F(v, CK_OFF_X) -= pos.x;
    MV_F(v, CK_OFF_Y) -= pos.y;
    Vec3 m = mouth(w, k);
    v->posture.pos.x = m.x + MV_F(v, CK_OFF_X);
    v->posture.pos.y = m.y + MV_F(v, CK_OFF_Y);
    v->posture.pos.z = m.z;
}

// ref: ftCo_800BD620: the held fighter inside (invisible, pinned to the mouth)
static void capturewait_enter(World *w, Entity *v)
{
    MeleeHit *h = H(v);
    h->x2226_b2 = 0;
    melee_pin_xrotn(w, v);   // ftCo_800DB368(Kirby's fp, the victim's)
    melee_change_motion(w, v, CO_MS_CAPTUREWAITKIRBY, MF_SKIP_MODEL | MF_SKIP_MAT_ANIM, 0.0F, 1.0F, 0.0F);
    model_scale_reset(w, v);   // Fighter_UpdateModelScale
    h->cb_accessory1 = MCB_THROWN_ACC;   // ftCo_800DB464
    X(v)->invisible = 1;
    melee_body_set(v, 2);   // ftColl_8007B62C(gobj, 2)
    melee_to_air(v);
    set_mask(v);
    melee_anim_step(w, v);
    melee_stop_velocities(v);
}

// ref: ftKb_SpecialN_800F5EA8: the victim has come to the mouth
static void capture_anim_common(World *w, Entity *e, bool air)
{
    Entity *v = partner_of(w, e);
    if (!v) return;
    Vec3 m = mouth(w, e);
    f32 dx = v->posture.pos.x - m.x, dy = v->posture.pos.y - m.y, dz = v->posture.pos.z - m.z;
    f32 r = KBA(w, e, specialn_inhale_velocity);
    if (dx * dx + dy * dy + dz * dz < r * r) {
        capturewait_enter(w, v);
        melee_change_motion(w, e, air ? KB_MS_EATAIR : KB_MS_EAT, MF_SKIP_MODEL, 0.0F, 1.0F, 0.0F);
        death_cbs(e);
        set_mask(e);
    }
}
static void capture_anim(World *w, Entity *e) { capture_anim_common(w, e, false); }
static void aircapture_anim(World *w, Entity *e) { capture_anim_common(w, e, true); }

// --- the mouthful ----------------------------------------------------------------------------------------

static void eatwait_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, KB_MS_EATWAIT, MF_SKIP_MODEL, 0.0F, 1.0F, 0.0F);
    death_cbs(e);
    melee_anim_step(w, e);
    set_mask(e);
}
static void eatfall_enter(World *w, Entity *e)   // ftKb_SpecialAirNCaptured_Anim / fn_800F6450
{
    melee_to_air(e);
    melee_change_motion(w, e, KB_MS_EATFALL, MF_EAT_FALL, 0.0F, 1.0F, 0.0F);
    death_cbs(e);
    melee_anim_step(w, e);
    set_mask(e);
}
static void eatlanding_enter(World *w, Entity *e)   // fn_800F6528
{
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    melee_change_motion(w, e, KB_MS_EATLANDING, MF_KEEP_GFX | MF_SKIP_MODEL, 0.0F, 1.0F, 0.0F);
    death_cbs(e);
    melee_anim_step(w, e);
}

static void eat_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) eatwait_enter(w, e);
}
static void aireat_anim(World *w, Entity *e)   // ftKb_SpecialAirNCaptured_Anim
{
    if (!melee_anim_remaining(e)) eatfall_enter(w, e);
}
static void eatlanding_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) eatwait_enter(w, e);
}
static void eatturn_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        e->posture.facing = -e->posture.facing;
        eatwait_enter(w, e);
    }
}
static void aireatturn_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        e->posture.facing = -e->posture.facing;
        eatfall_enter(w, e);
    }
}
static void nothing_anim(World *w, Entity *e) { (void)w, (void)e; }

// the held fighter's tug on the Kirby (ref: ftKb_SpecialN_800F598C / 800F5A04)
static void tug_hop(World *w, Entity *k, s32 dir)
{
    if (k->situation != SM_GROUND) return;
    melee_to_air(k);   // ftKb_SpecialS_800F6BB0: ground to air, EatFall
    melee_change_motion(w, k, KB_MS_EATFALL, MF_N_EATFALL_COLL, X(k)->anim_frame, 1.0F, 0.0F);
    death_cbs(k);
    set_mask(k);
    SELF(k).y = KBA(w, k, specialn_stop_momentum) * (f32)dir;
}
static void tug_side(World *w, Entity *k, s32 dir)
{
    f32 v = KBA(w, k, specialn_stop_momentum) * (f32)dir;
    if (k->situation == SM_GROUND) GRV(k) = v;
    else SELF(k).x = v;
}

// ref: ftCo_800BD6EC and ftCo_CaptureWaitKirby_IASA's stick part: the held fighter's stick moves the Kirby that is still
// (EatWait or EatFall)
static void tug(World *w, Entity *v, Entity *k)
{
    if (k->sm.id != KB_MS_EATWAIT && k->sm.id != KB_MS_EATFALL) return;
    MeleeInput *in = IN(v);
    if (in->lstick[0][1] >= CD(w, tap_jump_threshold) && (s32)in->timer_ly < CD(w, tap_jump_window)) {
        in->timer_ly = 254;
        tug_hop(w, k, 1);
        return;
    }
    if (in->lstick[0][1] <= CD(w, x464) && (s32)in->timer_ly < CD(w, x468) && melee_on_platform(w, k)) {
        in->timer_ly = 254;
        tug_hop(w, k, -1);
        melee_pass_floor(w, k);   // mpUpdateFloorSkip
    }
    f32 ax = sm_absf(in->lstick[0][0]);
    if (ax >= CD(w, dash_smash_stick_threshold) && (s32)in->timer_lx < CD(w, dash_smash_window) + (s32)CD(w, x44)) {
        in->timer_lx = 254;
        tug_side(w, k, in->lstick[0][0] < 0.0F ? -1 : 1);
    }
}

// ref: ftCo_CaptureWaitKirby_IASA: the struggle
static void capturewait_iasa(World *w, Entity *v)
{
    Entity *k = partner_of(w, v);
    if (!k) return;
    MeleeHit *h = H(v);
    tug(w, v, k);
    h->grab_timer -= KBA(w, k, specialn_duration_divisor);
    MV_I(v, CK_MASH) = melee_grab_mash(w, v, KBA(w, k, specialn_inhale_resistance)) ? 1 : 0;   // ftCommon_GrabMash
    if (h->grab_timer <= 0.0F) {
        v->posture.facing = -k->posture.facing;   // ftKb_SpecialN_800F5A60
        model_scale_reset(w, v);   // HSD_JObjSetScale(jobj, &scale)
        melee_capturecut_enter(w, v);
        melee_catchcut_enter(w, k, false);   // ftCo_800DA698(kirby, 0)
    }
}

// --- EatWait's choices (ref: ftKb_EatWait_IASA) -------------------------------------------------------------

static void eat_change(World *w, Entity *e, s32 msid, u32 mflags)
{
    melee_change_motion(w, e, msid, mflags, 0.0F, 1.0F, 0.0F);
    H(e)->no_cape_turn = 1;   // x2222_b2
    death_cbs(e);
    melee_anim_step(w, e);
    set_mask(e);
}

static bool eatwait_turn_gate(World *w, Entity *e, bool air)
{
    f32 sx = LSX(e);
    if (sm_absf(sx) < KBA(w, e, specialn_x_axis_range_walk)) sx = 0.0F;
    if ((sx < 0.0F && FACING(e) == 1.0F) || (sx > 0.0F && FACING(e) == -1.0F)) {
        melee_change_motion(w, e, air ? KB_MS_EATTURNAIR : KB_MS_EATTURN, MF_EAT_TURN, 0.0F, 1.0F, 0.0F);
        death_cbs(e);
        melee_anim_step(w, e);
        set_mask(e);
        return true;
    }
    return false;
}

static void walk_enter(World *w, Entity *e, s32 msid, f32 anim_start)
{
    KbVars *v = V(e);
    melee_walk_start(w, e, msid, MF_SKIP_MODEL, anim_start, v->walk_frames[0], v->walk_frames[1], v->walk_frames[2],
                     ATTR(w, e, slow_walk_max), ATTR(w, e, mid_walk_point), ATTR(w, e, fast_walk_min),
                     KBA(w, e, specialn_walk_speed));   // ftWalkCommon_800DFCA4
    set_mask(e);
}

static void eatwait_iasa(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    if (!(V(e)->flags & KBF_ITEM)) {
        // ftKb_EatWait_FighterEat: B, or the stick down
        if (H(e)->victim >= 0 && ((in->pressed & PAD_B) || LSY(e) < -KBA(w, e, specialn_y_axis_range_jump))) {
            eat_change(w, e, KB_MS_NDRINK0, MF_KEEP_GFX);
            return;
        }
        // ftKb_EatWait_FighterSpit: A
        if (H(e)->victim >= 0 && (in->pressed & PAD_A)) {
            eat_change(w, e, KB_MS_NSPIT0, MF_KEEP_GFX | MF_SKIP_MODEL);
            return;
        }
    }
    if (eatwait_turn_gate(w, e, false)) return;
    s32 jump = melee_jump_input_kind(w, e);
    if (jump != 0) {
        MV_I(e, MV_EJ_INPUT) = jump;
        MV_I(e, MV_EJ_SHORT) = 0;
        melee_change_motion(w, e, KB_MS_EATJUMP1, MF_EAT_TURN, 0.0F, 1.0F, 0.0F);
        death_cbs(e);
        melee_anim_step(w, e);
        set_mask(e);
        return;
    }
    if (melee_walk_stick(w, e)) walk_enter(w, e, KB_MS_EATWALKSLOW, 0.0F);
}

// ref: ftKb_SpecialAirNCaptureWait_IASA: in the air only B, A and the turn
static void eatfall_iasa(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    if (!(V(e)->flags & KBF_ITEM)) {
        if (H(e)->victim >= 0 && ((in->pressed & PAD_B) || LSY(e) < -KBA(w, e, specialn_y_axis_range_jump))) {
            eat_change(w, e, KB_MS_AIRNDRINK0, MF_KEEP_GFX);
            return;
        }
        if (H(e)->victim >= 0 && (in->pressed & PAD_A)) {
            eat_change(w, e, KB_MS_AIRNSPIT0, MF_KEEP_GFX | MF_SKIP_MODEL);
            return;
        }
    }
    eatwait_turn_gate(w, e, true);
}

// ref: ftKb_EatWalk_IASA
static void eatwalk_iasa(World *w, Entity *e)
{
    s32 jump = melee_jump_input_kind(w, e);
    if (jump != 0) {
        MV_I(e, MV_EJ_INPUT) = jump;
        MV_I(e, MV_EJ_SHORT) = 0;
        melee_change_motion(w, e, KB_MS_EATJUMP1, MF_KEEP_GFX | MF_SKIP_MODEL | MF_SKIP_MAT_ANIM, 0.0F, 1.0F, 0.0F);
        death_cbs(e);
        melee_anim_step(w, e);
        set_mask(e);
        return;
    }
    if (melee_stop_walk_input(w, e)) {   // ft_8008A1FC
        eatwait_enter(w, e);
        return;
    }
    f32 start;
    if (melee_walk_switch(w, e, &start)) walk_enter(w, e, KB_MS_EATWALKSLOW, start);   // ftWalkCommon_800DFEC8
}

// ref: ftKb_EatJump1_IASA (ftCo_KneeBend_Check_ShortHop) / ftKb_EatJump1_Anim
static void eatjump1_iasa(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    s32 kind = MV_I(e, MV_EJ_INPUT);
    if ((!(in->held[0] & ((1u << 10) | (1u << 11))) && kind == 3) ||
        (LSY(e) < CD(w, tap_jump_release_threshold) && kind == 1) ||
        (in->cstick[0][1] < CD(w, tap_jump_release_threshold) && kind == 2))
        MV_I(e, MV_EJ_SHORT) = 1;
}
static void eatjump1_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_to_air(e);
    melee_change_motion(w, e, KB_MS_EATJUMP2, MF_EAT_FALL, 0.0F, 1.0F, 0.0F);
    death_cbs(e);
    melee_anim_step(w, e);
    melee_jump_takeoff(w, e, KBA(w, e, specialn_jump_height));   // ftCo_800CB110(gobj, true, x80)
}

// --- physics ---------------------------------------------------------------------------------------------

static void ground_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }   // ft_80084F3C
static void air_phys(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }          // ft_80084EEC
static void airn_phys(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }

// --- collisions -------------------------------------------------------------------------------------------

static bool ground_ok(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }   // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                      // ft_80081D0C

// a ground state running off the floor / an air state landing: the counterpart, the animation going on (ftCommon_GroundToAirStateChange)
static void to_air_state(World *w, Entity *e, s32 msid, u32 mf)
{
    melee_ground_to_air(w, e, msid, mf);
}
static void to_ground_state(World *w, Entity *e, s32 msid, u32 mf)
{
    melee_air_to_ground(w, e, msid, mf);
}

// the inhale's start/loop ground-air switches also carry the grab setup (fn_800F6588 / 6638 / 66E8 / 6798)
static void n_coll(World *w, Entity *e)
{
    if (ground_ok(w, e)) return;
    to_air_state(w, e, KB_MS_AIRN, MF_N_LOOP_COLL);
    grab_setup(e, true);
}
static void airn_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    melee_change_motion(w, e, KB_MS_N, MF_N_LOOP_COLL, X(e)->anim_frame, 1.0F, 0.0F);
    grab_setup(e, false);
}
static void nloop_coll(World *w, Entity *e)
{
    if (ground_ok(w, e)) return;
    melee_to_air(e);
    melee_change_motion(w, e, KB_MS_AIRNLOOP, MF_N_LOOP_RUMBLE_COLL, X(e)->anim_frame, 1.0F, 0.0F);
    grab_setup(e, true);
}
static void airnloop_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, KB_MS_NLOOP, MF_N_LOOP_RUMBLE_COLL);
    grab_setup(e, false);
}
static void nend_coll(World *w, Entity *e)
{
    if (!ground_ok(w, e)) to_air_state(w, e, KB_MS_AIRNEND, MF_N_COLL);
}
static void airnend_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) to_ground_state(w, e, KB_MS_NEND, MF_N_COLL);
}
// the catch states (and the others of the mouthful that keep the capture mask)
static void switch_to_air(World *w, Entity *e, s32 msid, u32 mf, bool mask)
{
    to_air_state(w, e, msid, mf);
    death_cbs(e);
    if (mask) set_mask(e);
}
static void switch_to_ground(World *w, Entity *e, s32 msid, u32 mf, bool mask)
{
    to_ground_state(w, e, msid, mf);
    death_cbs(e);
    if (mask) set_mask(e);
}
#define COLL_PAIR(ground_fn, air_fn, gmsid, amsid, mf, mask)                                       \
    static void ground_fn(World *w, Entity *e) { if (!ground_ok(w, e)) switch_to_air(w, e, amsid, mf, mask); } \
    static void air_fn(World *w, Entity *e) { if (air_landed(w, e)) switch_to_ground(w, e, gmsid, mf, mask); }
COLL_PAIR(capture0_coll, aircapture0_coll, KB_MS_NCAPTURE0, KB_MS_AIRNCAPTURE0, MF_N_CAPTURE_COLL, true)
COLL_PAIR(capture1_coll, aircapture1_coll, KB_MS_NCAPTURE1, KB_MS_AIRNCAPTURE1, MF_N_CAPTURE_COLL, true)
COLL_PAIR(eat_coll, aireat_coll, KB_MS_EAT, KB_MS_EATAIR, MF_N_CAPTURE_COLL, true)
COLL_PAIR(spit0_coll, airspit0_coll, KB_MS_NSPIT0, KB_MS_AIRNSPIT0, MF_N_CAPTURE_COLL, true)
COLL_PAIR(spit1_coll, airspit1_coll, KB_MS_NSPIT1, KB_MS_AIRNSPIT1, MF_N_CAPTURE_COLL, true)
COLL_PAIR(drink0_coll, airdrink0_coll, KB_MS_NDRINK0, KB_MS_AIRNDRINK0, MF_N_COLL, true)
COLL_PAIR(drink1_coll, airdrink1_coll, KB_MS_NDRINK1, KB_MS_AIRNDRINK1, MF_N_COLL, true)
#undef COLL_PAIR
static void eatturn_coll(World *w, Entity *e)
{
    if (!ground_ok(w, e)) switch_to_air(w, e, KB_MS_EATTURNAIR, MF_N_CAPTURE_COLL, false);
}
static void aireatturn_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) switch_to_ground(w, e, KB_MS_EATTURN, MF_N_CAPTURE_COLL, true);
}
// EatWait runs off its floor: EatFall (ftKb_SpecialS_800F6BB0); EatFall lands: EatLanding (fn_800F6528)
static void eatwait_coll(World *w, Entity *e)
{
    if (!ground_ok(w, e)) switch_to_air(w, e, KB_MS_EATFALL, MF_N_EATFALL_COLL, true);
}
static void eatfall_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) eatlanding_enter(w, e);
}
// the walk, the squat and the landing run off the floor into EatFall (fn_800F6450)
static void eatwalk_coll(World *w, Entity *e)
{
    if (!ground_ok(w, e)) eatfall_enter(w, e);
}

// =====================================================================================================
// The held fighter (ref: ftCo_CaptureKirby.c, ftCo_CaptureWaitKirby.c, ftCo_ThrownKirby.c)
// =====================================================================================================

static Entity *thrower_of(World *w, Entity *v)
{
    s32 t = MV_I(v, TK_THROWER);
    return (t >= 0 && t < w->nentities) ? &w->entities[t] : NULL;
}

// ref: ftKb_SpecialN_800F58AC / 800F58D8: the star's first velocity (and what slows it) — the spit's, the swallow's
static f32 star_velocity(World *w, Entity *k, Entity *v, bool copy)
{
    f32 face = FACING(v);
    if (!copy) {
        SELF(v) = v3(-face * KBA(w, k, specialn_ground_spit_initial_horizontal_velocity), 0.0F, 0.0F);
        return KBA(w, k, specialn_spit_deceleration_rate);
    }
    f32 a = KBA(w, k, specialn_spit_out_release_angle);
    f32 s = KBA(w, k, specialn_swallow_star_vertical_velocity);
    SELF(v) = v3(face * (s * melee_cosf(a)), s * melee_sinf(a), 0.0F);
    return KBA(w, k, specialn_swallow_star_gravity);
}

// ref: ftKb_SpecialN_800F5820: the star's collision box
static Diamond star_box(World *w, Entity *k, f32 scale)
{
    Diamond d;
    d.top = KBA(w, k, specialn_unk1) * scale;
    d.bottom = KBA(w, k, specialn_swallow_star_y_release) * scale;
    d.left = KBA(w, k, specialn_unk2) * scale;
    d.side_y = KBA(w, k, specialn_unk3) * scale;
    d.right = KBA(w, k, specialn_unk4) * scale;
    (void)KBA(w, k, specialn_unk5);
    return d;
}

void melee_kb_star_pop(World *w, Entity *v);

// ref: ftCo_800BDB58 / ftCo_800BE000 (inlineB2): the swallowed (copy) or spat (Kirby's) fighter becomes the star
static void star_enter(World *w, Entity *v, Entity *k, bool copy)
{
    MeleeHit *h = H(v);
    v->posture.facing = -k->posture.facing;
    MV_I(v, TK_THROWER) = entity_index(w, k);
    MV_F(v, TK_X8) = 0.0F;
    MV_F(v, TK_X4) = star_velocity(w, k, v, copy);
    model_scale_reset(w, v);
    Vec3 sc = v->pose.bone[0].s;
    melee_change_motion_src(w, v, copy ? CO_MS_THROWNCOPYSTAR : CO_MS_THROWNKIRBYSTAR, MF_SKIP_THROW_EXCEPTION, 0.0F, 1.0F, 0.0F, k);
    MV_I(v, TK_THROWER) = entity_index(w, k);   // (the motion change cleared the vars)
    MV_F(v, TK_X8) = 0.0F;
    MV_F(v, TK_X4) = copy ? KBA(w, k, specialn_swallow_star_gravity) : KBA(w, k, specialn_spit_deceleration_rate);
    MV_F(v, TK_SCALE + 0) = sc.x;
    MV_F(v, TK_SCALE + 4) = sc.y;
    MV_F(v, TK_SCALE + 8) = sc.z;
    h->cb_take_dmg = MCB_KIRBY_STAR_HIT;
    set_mask(v);
    X(v)->invisible = 1;
    melee_body_set(v, 2);
    melee_grab_init(v, copy ? KBA(w, k, specialn_frames_in_swallow_star) : KBA(w, k, specialn_star_base_duration));
    melee_anim_step(w, v);
    melee_to_air(v);
    MV_I(v, TK_FLAGS) = (copy ? TKF_COPY : 0);
    // the star's model (ftCommon_SetAccessory) is presentation; its box:
    Diamond b = star_box(w, k, ATTR(w, v, xDC));   // (the star accessory's scale, ftCo_DatAttrs.xDC, is what the box takes)
    memcpy(&v->sm.vars[TK_BOX], &b, sizeof b);
    if (!copy) melee_hitbox_set_damage(w, v, 0, (u32)ATTR(w, v, kirby_b_star_damage));   // ftColl_8007ABD0(fp->x914, ..)
    else melee_hitbox_clear_all(v);   // ftColl_8007AFF8
}

// ref: ftCo_ThrownKirbyStar_Phys / ftCo_ThrownCopyStar_Phys (inlineA0 and the mash)
static void star_phys(World *w, Entity *v)
{
    MeleeHit *h = H(v);
    Entity *k = thrower_of(w, v);
    f32 vx = SELF(v).x, vy = SELF(v).y;
    f32 mag = melee_sqrtf(vx * vx + vy * vy);
    f32 dec = MV_F(v, TK_X4);
    if (mag > dec) {
        SELF(v).x = (vx * (mag - dec)) / mag;
        SELF(v).y = (vy * (mag - dec)) / mag;
        v->posture.facing = SELF(v).y < 0.0F ? -1 : 1;   // (the game's: the facing follows the sign of the vertical speed)
    } else {
        SELF(v).x = 0.0F;
    }
    if (k) {
        h->grab_timer -= KBA(w, k, specialn_star_duration_divisor);
        MV_I(v, TK_MASH) = melee_grab_mash(w, v, KBA(w, k, specialn_star_deceleration_rate)) ? 1 : 0;
    }
    if (h->grab_timer <= 0.0F) {
        melee_kb_star_pop(w, v);
    }
}

// ref: ftCo_ThrownKirbyStar_Coll / ftCo_800BDA74: bounces off the stage by the star's own box; one that turns it back
// pops it
static void star_coll(World *w, Entity *v)
{
    Diamond box;
    memcpy(&box, &v->sm.vars[TK_BOX], sizeof box);
    bool floor = melee_env_air_box(w, v, MELEE_AIR_STAY_AIRBORNE, false, &box);   // ft_800824A0
    u32 fl = X(v)->env_flags;
    Vec2 n = { 0.0F, 0.0F };
    if (floor) n = v->coll.floor_normal;
    else if (fl & MELEE_COLLIDE_RWALL_MASK) n = v->coll.rwall_normal;
    else if (fl & MELEE_COLLIDE_LWALL_MASK) n = v->coll.lwall_normal;
    else if (fl & (MELEE_COLLIDE_CEIL_PUSH | MELEE_COLLIDE_CEIL_HUG)) n = v->coll.ceil_normal;
    if (n.x != 0.0F || n.y != 0.0F) {
        f32 ox = SELF(v).x, oy = SELF(v).y;
        f32 d = 2.0F * (ox * n.x + oy * n.y);   // lbVector_Mirror
        SELF(v).x = ox - d * n.x;
        SELF(v).y = oy - d * n.y;
        if (ox * SELF(v).x + oy * SELF(v).y < 0.0F) {
            melee_kb_star_pop(w, v);
            MV_F(v, TK_X8) = n.x < 0.0F ? -1.0F : 1.0F;
        }
    }
}

// ref: ftCo_800BE494: out of the star (ThrownKirby)
void melee_kb_star_pop(World *w, Entity *v)
{
    MeleeHit *h = H(v);
    Entity *k = thrower_of(w, v);
    u32 flags = (u32)MV_I(v, TK_FLAGS);
    f32 side = MV_F(v, TK_X8);
    melee_change_motion(w, v, CO_MS_THROWNKIRBY, 1u << 6, 0.0F, 1.0F, 0.0F);
    MV_I(v, TK_THROWER) = k ? entity_index(w, k) : -1;
    MV_I(v, TK_FLAGS) = (s32)flags;
    h->cb_take_dmg = MCB_KIRBY_STAR_HIT;
    set_mask(v);
    X(v)->invisible = 0;
    melee_body_set(v, 0);
    if (!(flags & TKF_COPY)) {
        if (k) {
            SELF(v).y = KBA(w, k, specialn_opponent_vertical_velocity);
            f32 hx = KBA(w, k, specialn_opponent_horizontal_velocity);
            SELF(v).x = side != 0.0F ? side * hx : hx * (SELF(v).x < 0.0F ? -1.0F : 1.0F);
        }
    } else if (melee_char(w, v)->base.kind == MELEE_FT_KIRBY && (flags & TKF_LOSE_HAT) && !(V(v)->flags & KBF_HAT_X8)) {
        melee_kb_lose_hat(w, v, false);
    }
    MV_F(v, TK_X10) = k ? KBA(w, k, specialn_spit_spin) : 0.0F;
    melee_grab_init(v, MV_F(v, TK_X10));
    MV_F(v, TK_XC) = k ? KBA(w, k, specialn_gravity_of_inhaled) : 0.0F;
    MV_F(v, TK_SCALE + 0) = v->pose.bone[0].s.x;
    MV_F(v, TK_SCALE + 4) = v->pose.bone[0].s.y;
    MV_F(v, TK_SCALE + 8) = v->pose.bone[0].s.z;
    melee_anim_step(w, v);
    melee_to_air(v);
    h->cb_accessory4 = MCB_KIRBY_STAR_ACC;
}

// ref: ftCo_800BE6AC (accessory4_cb): the model grows back from the star's size
void melee_kb_star_acc(World *w, Entity *v)
{
    f32 xc = MV_F(v, TK_XC), x10 = MV_F(v, TK_X10);
    if (x10 == 0.0F) return;
    f32 f = ((x10 - H(v)->grab_timer) / x10) * xc;
    f32 s = (1.0F - xc) - -f;
    v->pose.bone[0].s = v3(s * MV_F(v, TK_SCALE + 0), s * MV_F(v, TK_SCALE + 4), s * MV_F(v, TK_SCALE + 8));
    (void)w;
}
void melee_kb_star_hit(World *w, Entity *v) { model_scale_reset(w, v); }

// ref: ftCo_ThrownKirby_Phys
static void thrownkirby_phys(World *w, Entity *v)
{
    MeleeHit *h = H(v);
    Entity *k = thrower_of(w, v);
    if (k) h->grab_timer -= KBA(w, k, specialn_star_duration_divisor);
    if (!(MV_I(v, TK_FLAGS) & TKF_COPY)) {
        if (h->grab_timer <= 0.0F) {
            model_scale_reset(w, v);
            melee_fall_enter(w, v);   // ftCo_Fall_Enter
        }
    } else {
        model_scale_reset(w, v);
        melee_fall_enter(w, v);
    }
}

const MeleeStateDef *melee_capturekirby_state_def(s32 msid)
{
    static const MeleeStateDef k[5] = {
        { { "CaptureKirby", CO_MS_CAPTUREKIRBY, -1, NULL, NULL, NULL, NULL }, 287, MOVE_DEFAULT },   // ftCo_SM_DamageFall
        { { "CaptureWaitKirby", CO_MS_CAPTUREWAITKIRBY, -1, NULL, capturewait_iasa, NULL, NULL }, -1, MOVE_DEFAULT },
        { { "ThrownKirbyStar", CO_MS_THROWNKIRBYSTAR, -1, NULL, NULL, star_phys, star_coll }, 285, MOVE_DEFAULT },
        { { "ThrownCopyStar", CO_MS_THROWNCOPYSTAR, -1, NULL, NULL, star_phys, star_coll }, 284, MOVE_DEFAULT },
        { { "ThrownKirby", CO_MS_THROWNKIRBY, -1, NULL, NULL, thrownkirby_phys, NULL }, 287, MOVE_DEFAULT },
    };
    return msid >= CO_MS_CAPTUREKIRBY && msid <= CO_MS_THROWNKIRBY ? &k[msid - CO_MS_CAPTUREKIRBY] : NULL;
}

// =====================================================================================================
// The swallow and the spit (ref: ftKb_SpecialNDrink_Anim, ftKb_SpecialNSpit_Anim)
// =====================================================================================================

// ref: ftCo_800BD9E0: the kind the swallowed fighter gives
static s32 swallowed_kind(World *w, Entity *k, Entity *v)
{
    s32 kind = melee_char(w, v)->base.kind;
    if (kind == MELEE_FT_KIRBY) {
        if (V(v)->hat != MELEE_FT_KIRBY) MV_I(v, TK_FLAGS) |= 0;   // ftCo_800BDA50: his hat comes off when he pops out
        return V(v)->hat;
    }
    if (kind == 28 || kind == 29 || kind == 30) return V(k)->hat;   // Ft_Kind_Boy, Girl, Sandbag
    if (kind == MELEE_FT_NANA) return MELEE_FT_POPO;
    return kind;
}

static void drink_anim_common(World *w, Entity *e, bool air)
{
    Entity *v = partner_of(w, e);
    if (CMD_VAR(e, 0) != 0 && v) {
        H(e)->capture_mask = 0;   // ftCommon_8007E2F4(fp, 0)
        melee_throw_release(w, e, v, false);   // ftCo_800DE2CC
        star_enter(w, v, e, true);              // ftCo_800BE000
        if (melee_char(w, v)->base.kind == MELEE_FT_KIRBY && V(v)->hat != MELEE_FT_KIRBY) MV_I(v, TK_FLAGS) |= (s32)TKF_LOSE_HAT;
        V(e)->victim_kind = swallowed_kind(w, e, v);
        melee_kb_set_hat(w, e, V(e)->victim_kind, true);
        CMD_VAR(e, 0) = 0;
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void drink_anim(World *w, Entity *e) { drink_anim_common(w, e, false); }
static void airdrink_anim(World *w, Entity *e) { drink_anim_common(w, e, true); }

static void spit_anim_common(World *w, Entity *e, bool air)
{
    Entity *v = partner_of(w, e);
    if (CMD_VAR(e, 0) != 0 && v) {
        H(e)->capture_mask = 0;
        melee_throw_release(w, e, v, false);   // ftCo_800DE2CC
        star_enter(w, v, e, false);            // ftCo_800BDB58
        H(v)->thrown_owner = entity_index(w, e);   // ftColl_8007B8CC(victim, Kirby)
        CMD_VAR(e, 0) = 0;
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void spit_anim(World *w, Entity *e) { spit_anim_common(w, e, false); }
static void airspit_anim(World *w, Entity *e) { spit_anim_common(w, e, true); }

// ref: ftkirby.c:ftKb_SpecialN_800F1BAC
void melee_kb_set_hat(World *w, Entity *e, s32 kind, bool sound)
{
    KbVars *v = V(e);
    (void)sound;
    const KbCopy *c = melee_kb_copy(kind);
    if (!c) return;   // an ability that isn't simulated: the swallow gives nothing
    if (v->hat != kind) {
        v->hat = kind;
        v->pill_prev = v->pill_prev2 = 9;   // ftKb_SpecialN_800F190C: the new ability's variables begin afresh
        melee_kb_copy_vars_clear(e);
        if (c->on_gain) c->on_gain(w, e);
    }
}

bool melee_kb_star_view(const World *w, const Entity *e, f32 fall, f32 fall_max, f32 life, Vec3 *pos)
{
    const KbVars *v = melee_kb_cvars(e);
    s32 n = v->star_tick ? (s32)w->tick - (v->star_tick - 1) : -1;
    if (n < 0 || (f32)n > life) return false;
    f32 dir = (v->flags & KBF_STAR_LEFT) ? -1.0F : 1.0F;
    f32 vy = KBA(w, e, specialn_ability_loss_star_z), x = v->star_x, y = v->star_y;
    for (s32 i = 0; i < n; i++) {   // ref: it_80272860 (gravity, clamped) then the move
        x += KBA(w, e, specialn_ability_loss_star_y) * dir;
        y += vy;
        vy -= fall;
        if (vy < -fall_max) vy = -fall_max;
    }
    *pos = (Vec3){ x, y, 0.0F };
    return true;
}

s32 melee_kb_hat_kind(const Entity *e) { return melee_kb_cvars(e)->hat; }

// ref: ftKb_SpecialN_800F5D04: the ability ends (the hat's articles and effects with it, its variables afresh) and, when it was
// lost to a taunt or a hit, comes out as a star item (an item that only takes its serial here)
void melee_kb_lose_hat(World *w, Entity *e, bool star)
{
    KbVars *v = V(e);
    const KbCopy *c = melee_kb_copy(v->hat);
    if (c && c->reset) c->reset(w, e);                 // ftKb_SpecialN_800F19AC
    v->pill_prev = v->pill_prev2 = 9;                  // ftKb_SpecialN_800F190C
    if (c && c->on_lose) c->on_lose(w, e);             // ftKb_SpecialN_800EEEC4
    if (v->hat != MELEE_FT_KIRBY && star) {
        (void)melee_item_take_serial(w);               // it_802ADA1C: the star (ability_loss_star_x/y/z), a cosmetic item here
        v->star_tick = (s32)w->tick + 1;               // (drawn from these three: melee_kb_star_view)
        v->star_x = e->posture.pos.x;
        v->star_y = e->posture.pos.y + KBA(w, e, specialn_ability_loss_star_x);
        v->flags = e->posture.facing < 0 ? v->flags | KBF_STAR_LEFT : v->flags & ~KBF_STAR_LEFT;
        melee_sfx_play(w, e, 0x22305, 0x7F, 0x40);
    }
    v->hat = MELEE_FT_KIRBY;
    melee_kb_copy_vars_clear(e);
}

// ref: ftKb_SpecialN_800F5BA4 (a hit with knockback) / 800F5C34 (damage without): the odds of losing the ability to a hit
static bool hat_hit_chance(World *w, Entity *e, bool nokb)
{
    KbVars *v = V(e);
    if (v->hat == MELEE_FT_KIRBY || (v->flags & KBF_HAT_X8) || H(e)->victim >= 0) return false;
    return rng_gameplay(w, entity_index(w, e), nokb ? "kb_hat_hit_nokb" : "kb_hat_hit",
                        (u32)(s32)KBA(w, e, specialn_odds_lose_ability_on_hit)) == 0;
}

void melee_kb_hat_hit(World *w, Entity *e, bool in_action)
{
    if (melee_char(w, e)->base.kind != MELEE_FT_KIRBY) return;
    if (!in_action) {
        if (H(e)->element == MELEE_EL_CAPE) return;
        if (hat_hit_chance(w, e, false)) melee_kb_lose_hat(w, e, true);
        return;
    }
    if (!hat_hit_chance(w, e, true)) return;
    s32 msid = e->sm.id;
    if (msid >= 399 && msid < 544) {   // in one of the copied moves: the move ends
        melee_damage_no_react(w, e);   // ftCo_8008EC90 (no knockback)
        melee_kb_lose_hat(w, e, true);
        if (e->situation == SM_GROUND) melee_wait_enter(w, e, 0.0F);
        else melee_fall_enter(w, e);
        return;
    }
    melee_kb_lose_hat(w, e, true);
}

// =====================================================================================================
// The row
// =====================================================================================================

static void special_n(World *w, Entity *e)
{
    const KbCopy *c = has_hat(e) ? melee_kb_copy(V(e)->hat) : NULL;
    if (c && c->enter) c->enter(w, e);
    else inhale_enter(w, e, false);
}
static void special_air_n(World *w, Entity *e)
{
    const KbCopy *c = has_hat(e) ? melee_kb_copy(V(e)->hat) : NULL;
    if (c && c->enter_air) c->enter_air(w, e);
    else inhale_enter(w, e, true);
}

// ref: ftKb_Init_OnDeath: no ability, a draw (hat.x4 = HSD_Randi(5) + 1)
static void on_spawn(World *w, Entity *e)
{
    KbVars *v = V(e);
    memset(v, 0, sizeof *v);
    melee_kb_copy_vars_clear(e);
    v->hat = MELEE_FT_KIRBY;
    v->hat_x4 = (s32)rng_gameplay(w, entity_index(w, e), "kb_death", 5) + 1;
}

// ref: ftCo_Landing.c:ftCo_Landing_Enter (Kirby's x64: the air Hammer is spent until he lands; xCC: the air Toad's rise)
static void on_landing(World *w, Entity *e, bool allow_interrupt)
{
    (void)w, (void)allow_interrupt;
    V(e)->flags &= ~KBF_SIDEB_USED;
    if (V(e)->hat == MELEE_FT_PEACH) melee_kb_copy_vars(e)->pe.air_used = 0;   // u.kb.xCC (the vars are the hat's: only Peach's has it)
}

// ref: ftKb_Init_UnkMotionStates3 (ftData_UnkMotionStates3, each frame): the hat's own (Bowser's fuel comes back)
static void per_frame(World *w, Entity *e)
{
    const KbCopy *c = has_hat(e) ? melee_kb_copy(V(e)->hat) : NULL;
    if (c && c->per_frame) c->per_frame(w, e);
}

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_KB_GRAB: grabbed_fighter(w, e, false); break;
    case MCB_KB_GRAB_AIR: grabbed_fighter(w, e, true); break;
    case MCB_KB_GRABBED: if (other) inhaled_enter(w, e, other); break;
    default:
        if (id < MCB_KB_BASE) melee_kb_copy_callback(w, e, id, other);   // the hat's donor's
        else melee_kb_sp_callback(w, e, id, other);                       // Final Cutter's, Hammer's, Stone's
        break;
    }
}

#define ST(ms, nm, sm, a, i, p, c) [(ms) - MS_COUNT] = { { nm, ms, -1, a, i, p, c }, sm, MOVE_N }
static const MeleeStateDef kStates[] = {
    MELEE_MULTIJUMP_STATE(KB_MS_JUMPAERIALF1 + 0, "JumpAerialF1", 295 + 0),
    MELEE_MULTIJUMP_STATE(KB_MS_JUMPAERIALF1 + 1, "JumpAerialF2", 295 + 1),
    MELEE_MULTIJUMP_STATE(KB_MS_JUMPAERIALF1 + 2, "JumpAerialF3", 295 + 2),
    MELEE_MULTIJUMP_STATE(KB_MS_JUMPAERIALF1 + 3, "JumpAerialF4", 295 + 3),
    MELEE_MULTIJUMP_STATE(KB_MS_JUMPAERIALF1 + 4, "JumpAerialF5", 295 + 4),
    [KB_MS_JUMPAERIALF1MET + 0 - MS_COUNT] = { { "JumpAerialF1Met", KB_MS_JUMPAERIALF1MET + 0, -1, melee_multijump_anim, melee_jumpaerial_interrupt, melee_multijump_phys, melee_multijump_coll }, 300, MOVE_DEFAULT },
    [KB_MS_JUMPAERIALF1MET + 1 - MS_COUNT] = { { "JumpAerialF2Met", KB_MS_JUMPAERIALF1MET + 1, -1, melee_multijump_anim, melee_jumpaerial_interrupt, melee_multijump_phys, melee_multijump_coll }, 301, MOVE_DEFAULT },
    [KB_MS_JUMPAERIALF1MET + 2 - MS_COUNT] = { { "JumpAerialF3Met", KB_MS_JUMPAERIALF1MET + 2, -1, melee_multijump_anim, melee_jumpaerial_interrupt, melee_multijump_phys, melee_multijump_coll }, 302, MOVE_DEFAULT },
    [KB_MS_JUMPAERIALF1MET + 3 - MS_COUNT] = { { "JumpAerialF4Met", KB_MS_JUMPAERIALF1MET + 3, -1, melee_multijump_anim, melee_jumpaerial_interrupt, melee_multijump_phys, melee_multijump_coll }, 303, MOVE_DEFAULT },
    [KB_MS_JUMPAERIALF1MET + 4 - MS_COUNT] = { { "JumpAerialF5Met", KB_MS_JUMPAERIALF1MET + 4, -1, melee_multijump_anim, melee_jumpaerial_interrupt, melee_multijump_phys, melee_multijump_coll }, 304, MOVE_DEFAULT },
    [KB_MS_ATTACKDASH - MS_COUNT] = { { "AttackDash", KB_MS_ATTACKDASH, -1, melee_kb_attackdash_anim, melee_kb_attackdash_interrupt,
                                        melee_kb_attackdash_phys, melee_kb_attackdash_coll }, 52, MOVE_ATTACKDASH },
    [KB_MS_ATTACKDASHAIR - MS_COUNT] = { { "AttackDashAir", KB_MS_ATTACKDASHAIR, -1, melee_kb_attackdashair_anim, NULL,
                                           melee_kb_attackdashair_phys, melee_kb_attackdashair_coll }, 52, MOVE_ATTACKDASH },
    ST(KB_MS_N, "SpecialN", 305, n_anim, NULL, ground_phys, n_coll),
    ST(KB_MS_NLOOP, "SpecialNLoop", 306, loop_anim, loop_iasa, ground_phys, nloop_coll),
    ST(KB_MS_NEND, "SpecialNEnd", 307, nend_anim, NULL, ground_phys, nend_coll),
    ST(KB_MS_NCAPTURE0, "SpecialNCapture0", 308, capture_anim, NULL, ground_phys, capture0_coll),
    ST(KB_MS_NCAPTURE1, "SpecialNCapture1", 308, nothing_anim, NULL, ground_phys, capture1_coll),
    ST(KB_MS_EAT, "Eat", 309, eat_anim, NULL, ground_phys, eat_coll),
    ST(KB_MS_EATWAIT, "EatWait", 310, nothing_anim, eatwait_iasa, ground_phys, eatwait_coll),
    ST(KB_MS_EATWALKSLOW, "EatWalkSlow", 311, melee_walk_anim, eatwalk_iasa, melee_walk_phys, eatwalk_coll),
    ST(KB_MS_EATWALKMIDDLE, "EatWalkMiddle", 312, melee_walk_anim, eatwalk_iasa, melee_walk_phys, eatwalk_coll),
    ST(KB_MS_EATWALKFAST, "EatWalkFast", 313, melee_walk_anim, eatwalk_iasa, melee_walk_phys, eatwalk_coll),
    ST(KB_MS_EATTURN, "EatTurn", 317, eatturn_anim, NULL, ground_phys, eatturn_coll),
    ST(KB_MS_EATJUMP1, "EatJump1", 314, eatjump1_anim, eatjump1_iasa, ground_phys, eatwalk_coll),
    ST(KB_MS_EATJUMP2, "EatJump2", 315, nothing_anim, NULL, melee_jump_phys, eatfall_coll),
    ST(KB_MS_EATLANDING, "EatLanding", 316, eatlanding_anim, NULL, ground_phys, eatwalk_coll),
    ST(KB_MS_NDRINK0, "SpecialNDrink0", 318, drink_anim, NULL, ground_phys, drink0_coll),
    ST(KB_MS_NDRINK1, "SpecialNDrink1", 318, nothing_anim, NULL, ground_phys, drink1_coll),
    ST(KB_MS_NSPIT0, "SpecialNSpit0", 319, spit_anim, NULL, ground_phys, spit0_coll),
    ST(KB_MS_NSPIT1, "SpecialNSpit1", 319, nothing_anim, NULL, ground_phys, spit1_coll),
    ST(KB_MS_AIRN, "SpecialAirN", 320, airn_anim, NULL, airn_phys, airn_coll),
    ST(KB_MS_AIRNLOOP, "SpecialAirNLoop", 321, loop_anim, airloop_iasa, airn_phys, airnloop_coll),
    ST(KB_MS_AIRNEND, "SpecialAirNEnd", 307, airnend_anim, NULL, airn_phys, airnend_coll),
    ST(KB_MS_AIRNCAPTURE0, "SpecialAirNCapture0", 308, aircapture_anim, NULL, air_phys, aircapture0_coll),
    ST(KB_MS_AIRNCAPTURE1, "SpecialAirNCapture1", 308, nothing_anim, NULL, air_phys, aircapture1_coll),
    ST(KB_MS_EATAIR, "EatAir", 309, aireat_anim, NULL, air_phys, aireat_coll),
    ST(KB_MS_EATFALL, "EatFall", 310, nothing_anim, eatfall_iasa, air_phys, eatfall_coll),
    ST(KB_MS_AIRNDRINK0, "SpecialAirNDrink0", 318, airdrink_anim, NULL, air_phys, airdrink0_coll),
    ST(KB_MS_AIRNDRINK1, "SpecialAirNDrink1", 318, nothing_anim, NULL, air_phys, airdrink1_coll),
    ST(KB_MS_AIRNSPIT0, "SpecialAirNSpit0", 319, airspit_anim, NULL, air_phys, airspit0_coll),
    ST(KB_MS_AIRNSPIT1, "SpecialAirNSpit1", 319, nothing_anim, NULL, air_phys, airspit1_coll),
    ST(KB_MS_EATTURNAIR, "EatTurnAir", 317, aireatturn_anim, NULL, air_phys, aireatturn_coll),
};
#undef ST

const MeleeSpecials kMeleeSpecialsKirby = {
    .states = kStates,
    .nstates = SM_ARRAY_COUNT(kStates),
    .state_more = melee_kb_copy_state,
    .special_n = special_n,
    .special_air_n = special_air_n,
    .special_s = melee_kb_s_enter,
    .special_air_s = melee_kb_s_enter_air,
    .special_hi = melee_kb_hi_enter,
    .special_air_hi = melee_kb_hi_enter_air,
    .special_lw = melee_kb_lw_enter,
    .special_air_lw = melee_kb_lw_enter_air,
    .jump_aerial = melee_multijump_gate,   // ftKb_Init_OnLoad: can_multijump
    .on_spawn = on_spawn,
    .on_death = on_spawn,
    .on_landing = on_landing,
    .per_frame = per_frame,
    .callback = callback,
    .items = kKbItemDefs,
    .nitems = KB_NITEMS,
};
