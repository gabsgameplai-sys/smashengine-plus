// ssb64_guard.c — SSB64's shield and rolls: GuardOn, Guard, GuardOff, GuardSetOff (shield stun),
// EscapeF/B, and the shield break (ShieldBreakFly/Fall/Down/Stand, then FuraFura). Each follows the
// decomp's status of the same name (`// ref:` src/ft/ftcommon/ftcommonguard1.c, guard2.c, escape.c,
// shieldbreak*.c, furafura.c).
//
// While shielding the game poses the fighter from a per-octant shield animation (the attributes'
// shield_anim_joints: an AObjEvent32 stream per joint, played at the stick angle's fraction of the
// octant), blended toward the attributes' dobj_lookup pose by how far the stick leans
// (ftCommonGuardInitJoints / UpdateJoints). The pose moves the hurtboxes and the shield (YRotN).
#include <string.h>

#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_sound.h"
#include "ssb64_states.h"

#define GUARD_RELEASE_LAG 8
#define GUARD_DECAY_INT 16
#define GUARD_SETOFF_MUL 1.62F      // US (JP 1.75)
#define GUARD_SETOFF_ADD 4.0F
#define GUARD_VEL_MUL 2.0F
#define ESCAPE_STICK_RANGE_MIN 56
#define ESCAPE_BUFFER_TICS_MAX 4
#define GUARD_ANGLE_MAX 359.0F      // FTCOMMON_GUARD_ANGLE_MAX
enum { KIND_YOSHI = 6 };

// ref: ftCommonGuardUpdateShieldCollision: YRotN's scale from the shield's health
static void shield_scale(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    f32 mul = (ssb64_char(w, e)->base.kind == KIND_YOSHI) ? 1.0F : (e->hit.shield.health / 55.0F);
    f32 s = (((0.65F * mul) + 0.35F) * ATTR(w, e, shield_size)) / 30.0F;
    x->shield_scale = s;
    e->pose.bone[SSB64_JOINT_YROTN].s = v3(s, s, s);
}

// ref: ftCommonGuardUpdateShieldAngle: the stick's angle (forward = 0, up = 90, clamped to 359) as an octant and
// the degrees into it, and its lean (0 at rest, 1 at the rim)
static void shield_angle(Entity *e)
{
    SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    f32 sx = (f32)S64_STICK_X(e), sy = (f32)S64_STICK_Y(e);
    f32 r = syUtilsArcTan2(sy, sx * (f32)S64_LR(e));
    if (r < 0.0F) r += F_CST_DTOR32(360.0F);
    f32 d = F_CLC_RTOD32(r);
    if (d < 0.0F) d = 0.0F;
    if (d > GUARD_ANGLE_MAX) d = GUARD_ANGLE_MAX;
    v->angle_i = (s32)(d / 45.0F);
    v->angle_f = d - ((f32)v->angle_i * 45.0F);
    f32 range = sm_sqrtf((sx * sx) + (sy * sy)) / F_CONTROLLER_RANGE_MAX;
    if (range > 1.0F) range = 1.0F;
    v->rotate_range = range;
}

// One joint's shield pose: entry `entry` of the octant's shield animation at angle_f (ref: gcAddDObjAnimJoint +
// gcPlayDObjAnimJoint; lbCommonPlayTranslateScaledDObjAnim for Luigi's translation factors), then blended toward the
// lookup pose `index` by the stick's lean (ref: ftCommonGuardGetJointTransform / GetJointTransformScale). A channel
// the stream doesn't animate keeps the joint's value, as the game's DObj does.
static void shield_pose(World *w, Entity *e, s32 joint, s32 entry, s32 index)
{
    const SSB64Char *c = ssb64_char(w, e);
    const SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    BonePose *b = &e->pose.bone[joint];
    Vec3 sc = ssb64_skel_translate_scale(&c->skel, &ssb64_ext(e)->tree, joint);
    const Clip *cl = (v->angle_i >= 0 && v->angle_i < 8 && entry < c->shield_nstreams) ? world_clip(w, c->shield_clips[v->angle_i]) : NULL;
    for (u16 i = 0; cl && i < cl->ntracks; i++) {
        const AnimTrack *tr = &cl->tracks[i];
        if (tr->joint != (u16)entry) continue;
        f32 val = anim_track_eval(tr, v->angle_f);
        switch (tr->channel) {
        case SM_CH_ROT_X: b->r[0] = val; break;
        case SM_CH_ROT_Y: b->r[1] = val; break;
        case SM_CH_ROT_Z: b->r[2] = val; break;
        case SM_CH_TRA_X: b->t.x = val * sc.x; break;
        case SM_CH_TRA_Y: b->t.y = val * sc.y; break;
        case SM_CH_TRA_Z: b->t.z = val * sc.z; break;
        case SM_CH_SCA_X: b->s.x = val; break;
        case SM_CH_SCA_Y: b->s.y = val; break;
        case SM_CH_SCA_Z: b->s.z = val; break;
        default: break;
        }
    }
    DataPtr d = data_ptr(world_data(w, SM_GAME_SSB64), FTAttributes_dobj_lookup_v(ssb64_attr(w, e))) + (u32)index * DObjDesc_SIZE;
    f32 k = v->rotate_range;
    f32 rx = DObjDesc_rotate_x(d), ry = DObjDesc_rotate_y(d), rz = DObjDesc_rotate_z(d);
    f32 tx = DObjDesc_translate_x(d) * sc.x, ty = DObjDesc_translate_y(d) * sc.y, tz = DObjDesc_translate_z(d) * sc.z;
    b->r[0] = ((b->r[0] - rx) * k) + rx;
    b->r[1] = ((b->r[1] - ry) * k) + ry;
    b->r[2] = ((b->r[2] - rz) * k) + rz;
    b->t.x = ((b->t.x - tx) * k) + tx;
    b->t.y = ((b->t.y - ty) * k) + ty;
    b->t.z = ((b->t.z - tz) * k) + tz;
}

static s32 count_present(const SSB64Tree *t, s32 from)
{
    s32 n = 0;
    for (s32 j = from; j < SSB64_JOINTS; j++) n += t->present[j];
    return n;
}

// ref: ftCommonGuardUpdateJoints (GuardOn, GuardOff): YRotN only, from the shield animation's last entry
static void guard_update_joints(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    if (!e->hit.shield.active || !x->tree.present[SSB64_JOINT_YROTN]) return;
    shield_angle(e);
    s32 n = count_present(&x->tree, SSB64_JOINT_XROTN) - 1;
    shield_pose(w, e, SSB64_JOINT_YROTN, n, n);
    shield_scale(w, e);
}

// ref: ftCommonGuardInitJoints (Guard, GuardSetOff): every joint the shield animation drives,
// then YRotN. The shield animation replaces the motion's (FTAnimDesc.is_anim_joint). GuardSetOff
// keeps the angle Guard last took.
static void guard_init_joints(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    if (e->sm.id != SSB64_ST_GUARDSETOFF) shield_angle(e);
    x->is_anim_joint = 1;
    const SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    // lbCommonAddDObjAnimJointAll sets the fighter's anim_frame to the shield angle's fraction (angle_f)
    x->anim_frame = v->angle_f;
    // Which joints the octant's shield animation has streams for: its per-joint table, in tree order from XRotN.
    s32 oct = (v->angle_i >= 0 && v->angle_i < 8) ? v->angle_i : 0;
    vaddr32 table = FTAttributes_shield_anim_joints_v(ssb64_attr(w, e), oct);
    DataPtr tp = table ? data_ptr(world_data(w, SM_GAME_SSB64), table) : NULL;
    s8 entry[SSB64_JOINTS];
    for (s32 j = 0; j < SSB64_JOINTS; j++) entry[j] = -1;
    if (tp && x->tree.present[SSB64_JOINT_XROTN]) {
        s32 root = SSB64_JOINT_XROTN, k = 0;
        for (s32 j = root; j >= 0 && k < 64; k++) {
            if (be_u32(tp + 4u * (u32)k) != 0) entry[j] = (s8)k;
            // pre-order within XRotN's subtree (ref: lbCommonGetTreeDObjNextFromRoot)
            if (x->tree.child[j] >= 0) j = x->tree.child[j];
            else if (j == root) j = -1;
            else if (x->tree.next[j] >= 0) j = x->tree.next[j];
            else {
                for (;;) {
                    s32 p = x->tree.parent[j];
                    if (p == root || p < 0) { j = -1; break; }
                    if (x->tree.next[p] >= 0) { j = x->tree.next[p]; break; }
                    j = p;
                }
            }
        }
    }
    s32 index = 1;
    for (s32 j = SSB64_JOINT_COMMON; j < SSB64_JOINTS; j++) {
        if (!x->tree.present[j]) continue;
        if (entry[j] >= 0) shield_pose(w, e, j, entry[j], index);
        index++;
    }
    if (x->tree.present[SSB64_JOINT_YROTN] && entry[SSB64_JOINT_YROTN] >= 0) shield_pose(w, e, SSB64_JOINT_YROTN, entry[SSB64_JOINT_YROTN], index);
    shield_scale(w, e);
}

// ref: ftCommonGuardCheckScheduleRelease
static void schedule_release(Entity *e)
{
    if (!(e->input.hold & SM_BTN_Z)) S64_VARS(e, SSB64GuardVars)->is_release = 1;
}

static bool is_yoshi(World *w, const Entity *e) { return ssb64_char(w, e)->base.kind == 6; }   // nFTKindYoshi

// ref: ftCommonGuardUpdateShieldVars: the shield decays by 1 every 16 frames; releasing it waits
// for the release lag
static void update_shield_vars(World *w, Entity *e)
{
    SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    if (!e->hit.shield.active) return;
    if (v->shield_decay_wait != 0 && --v->shield_decay_wait == 0) {
        e->hit.shield.health -= 1.0F;
        if (e->hit.shield.health == 0.0F) { e->hit.shield.active = 0; return; }
        v->shield_decay_wait = GUARD_DECAY_INT;
    }
    if (v->release_lag != 0) v->release_lag--;
    if (v->release_lag == 0 && v->is_release) {
        // ref: ftCommonGuardUpdateShieldVars: the shield's effect goes (Yoshi's egg breaks at YRotN if it was up)
        if (is_yoshi(w, e) && e->sm.id != SSB64_ST_GUARDON)
            ssb64_fx_at(w, e, SSB64_EFX_EGG_BREAK, ssb64_fx_joint(e, SSB64_JOINT_YROTN, v3(0.0F, 0.0F, 0.0F)), 0, 0.0F, 0);
        if (is_yoshi(w, e)) ssb64_parts_reset_all(e);   // ftParamResetModelPartAll: Yoshi out of his egg
        ssb64_fx_stop(w, e, SSB64_EFX_NONE);
        e->hit.shield.active = 0;
    }
}

static void guardoff_set(World *w, Entity *e);

// ref: ftCommonGuardSetStatus
static void guard_set(World *w, Entity *e)
{
    SSB64GuardVars keep = *S64_VARS(e, SSB64GuardVars);
    ssb64_set_status(w, e, SSB64_ST_GUARD, 0.0F, 1.0F, SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_MODELPART);
    *S64_VARS(e, SSB64GuardVars) = keep;
    e->hit.shield.active = 1;
    guard_init_joints(w, e);
}

// ref: ftCommonGuardOnSetStatus
static void guardon_set(World *w, Entity *e, s32 slide)
{
    ssb64_set_status(w, e, SSB64_ST_GUARDON, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    if (e->hit.shield.health != 0.0F) e->hit.shield.active = 1;   // (Yoshi's egg: his character)
    // ref: ftCommonGuardOnSetStatus: efManagerShieldMakeEffect (Yoshi's egg comes at GuardOn's end)
    if (e->hit.shield.health != 0.0F && !is_yoshi(w, e)) ssb64_fx_attach(w, e, SSB64_EFX_SHIELD, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);
    guard_update_joints(w, e);
    SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    v->release_lag = GUARD_RELEASE_LAG;
    v->shield_decay_wait = GUARD_DECAY_INT;
    v->is_release = 0;
    v->slide_tics = slide;
    v->is_setoff = 0;
    ssb64_sfx_play(w, e, SSB64_FGM_GUARD_ON);
}

bool ssb64_gate_guard_on_dashrun(World *w, Entity *e, s32 slide)
{
    if ((e->input.hold & SM_BTN_Z) && e->hit.shield.health != 0.0F) {
        guardon_set(w, e, slide);
        return true;
    }
    return false;
}
bool ssb64_gate_guard_on(World *w, Entity *e) { return ssb64_gate_guard_on_dashrun(w, e, 0); }

// ref: ftCommonGuardOnProcUpdate
static void guardon_update(World *w, Entity *e)
{
    schedule_release(e);
    update_shield_vars(w, e);
    if (e->hit.shield.health == 0.0F) { ssb64_shieldbreak_set(w, e); return; }
    if (S64_ANIM_FRAME(e) <= 0.0F) {
        if (S64_VARS(e, SSB64GuardVars)->is_release) guardoff_set(w, e);
        else {
            // ref: ftCommonGuardOnProcUpdate: Yoshi's egg shield (efManagerYoshiShieldMakeEffect)
            if (is_yoshi(w, e)) {
                ssb64_fx_attach(w, e, SSB64_EFX_YOSHI_SHIELD, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);
                ssb64_parts_hide_all(e);   // ftParamHideModelPartAll: only the egg shows
            }
            guard_set(w, e);
        }
    } else {
        guard_update_joints(w, e);
    }
}

// ref: ftCommonGuardProcUpdate
static void guard_update(World *w, Entity *e)
{
    schedule_release(e);
    update_shield_vars(w, e);
    if (e->hit.shield.health == 0.0F) ssb64_shieldbreak_set(w, e);
    else if (S64_VARS(e, SSB64GuardVars)->is_release || !e->hit.shield.active) guardoff_set(w, e);
    else guard_init_joints(w, e);
}

// ref: ftCommonEscapeGetStatus / ftCommonEscapeSetStatus
void ssb64_escape_set(World *w, Entity *e, s32 st, s32 buffer)
{
    ssb64_ext(e)->proc_status = 4;   // ftCommonEscapeProcStatus: flag1 = 0
    ssb64_set_status(w, e, st, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->is_jostle_ignore = 1;
    S64_VARS(e, SSB64EscapeVars)->itemthrow_buffer_tics = buffer;
}

s32 ssb64_escape_status(const Entity *e)
{
    if (s64_iabs(S64_STICK_X(e)) >= ESCAPE_STICK_RANGE_MIN && ((const SSB64Ext *)e->game_ext)->tap_stick_x < ESCAPE_BUFFER_TICS_MAX)
        return ((S64_STICK_X(e) * S64_LR(e)) >= 0) ? SSB64_ST_ESCAPEF : SSB64_ST_ESCAPEB;
    return -1;
}

// ref: ftCommonEscapeCheckInterruptSpecialNDonkey: a roll out of the Giant Punch's charge
bool ssb64_gate_escape_special_n_donkey(World *w, Entity *e)
{
    s32 st = ssb64_escape_status(e);
    if (st == -1) return false;
    ssb64_escape_set(w, e, st, 0);
    return true;
}

// ref: ftCommonEscapeCheckInterruptDash
bool ssb64_gate_escape_dash(World *w, Entity *e)
{
    if (e->input.tap & SM_BTN_Z) { ssb64_escape_set(w, e, SSB64_ST_ESCAPEF, 0); return true; }
    return false;
}

bool ssb64s_gate_guard_kneebend(World *w, Entity *e);   // ssb64_states.c
bool ssb64s_gate_guard_pass(World *w, Entity *e);

// ref: ftCommonGuardCommonProcInterrupt (item throws belong to the items aspect)
static void guard_interrupt(World *w, Entity *e)
{
    if (ssb64_item_throw_guard(w, e)) return;   // ref: ftCommonLightThrowCheckInterruptGuardOn
    s32 st = ssb64_escape_status(e);
    if (st != -1) { ssb64_escape_set(w, e, st, 5); return; }   // ref: ftCommonEscapeCheckInterruptGuard
    // ref: ftCommonCatchCheckInterruptGuard: A grabs out of the shield
    if ((e->input.tap & SM_BTN_A) && FTAttributes_is_have_catch(ssb64_attr(w, e))) {
        s32 setoff = S64_VARS(e, SSB64GuardVars)->is_setoff;
        ssb64_catch_set(w, e);
        ssb64_ext(e)->is_shield_catch = (u8)setoff;
        return;
    }
    if (ssb64s_gate_guard_kneebend(w, e)) return;
    ssb64s_gate_guard_pass(w, e);
}

// ref: ftCommonGuardOffSetStatus
static void guardoff_set(World *w, Entity *e)
{
    u8 shield = e->hit.shield.active;
    SSB64GuardVars keep = *S64_VARS(e, SSB64GuardVars);
    ssb64_set_status(w, e, SSB64_ST_GUARDOFF, 0.0F, 1.0F, SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_MODELPART);
    ssb64_play_anim_events(w, e);
    *S64_VARS(e, SSB64GuardVars) = keep;
    e->hit.shield.active = shield;
    guard_update_joints(w, e);
    ssb64_sfx_play(w, e, SSB64_FGM_GUARD_OFF);
}

// ref: ftCommonGuardOffProcUpdate
static void guardoff_update(World *w, Entity *e)
{
    update_shield_vars(w, e);
    if (e->hit.shield.health == 0.0F) ssb64_shieldbreak_set(w, e);
    else if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_set(w, e);
    else guard_update_joints(w, e);
}

// ref: ftCommonGuardSetOffSetStatus: shield stun of damage * 1.62 + 4 frames, pushed back at
// twice that
void ssb64_guard_setoff_set(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    SSB64GuardVars keep = *S64_VARS(e, SSB64GuardVars);
    ssb64_set_status(w, e, SSB64_ST_GUARDSETOFF, 0.0F, 1.0F,
                     SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_MODELPART);
    SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    *v = keep;
    v->setoff_frames = (x->shield_damage * GUARD_SETOFF_MUL) + GUARD_SETOFF_ADD;
    // rule.shield.stun_mode (research/rules/knobs.md): 1 Brawl's formula (int)(2 + 1.15 x 0.3 x damage), 2 Melee's (damage + 4.45) /
    // 2.235 for a hard shield (brawl_guard.c, melee_guard.c); the push stays SSB64's own (below, from its own frames)
    const s32 sm = sm_rule_i(SM_P_RULE_SHIELD_STUN_MODE, SM_PARAM_GAME_SSB64, (u32)w->tick, 0);
    const f32 own = v->setoff_frames;
    if (sm == 1) v->setoff_frames = (f32)(s32)(2.0F + 1.15F * ((f32)x->shield_damage * 0.3F));
    else if (sm == 2) v->setoff_frames = (f32)(s32)(((f32)x->shield_damage + 4.45F) / 2.235F);
    S64_VEL_GROUND(e).x = ((S64_LR(e) == x->shield_lr) ? -1.0F : 1.0F) * (own * GUARD_VEL_MUL);
    e->hit.shield.active = 1;
    v->is_setoff = 1;
}

// ref: ftCommonGuardSetOffProcUpdate
static void guardsetoff_update(World *w, Entity *e)
{
    SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    schedule_release(e);
    v->setoff_frames -= 1.0F;
    if (v->setoff_frames <= 0.0F) {
        if (v->is_release) guardoff_set(w, e);
        else guard_set(w, e);
    } else {
        guard_init_joints(w, e);
    }
}

// ref: ftCommonEscapeProcInterrupt (ftCommonLightThrowCheckInterruptEscape)
static void escape_interrupt(World *w, Entity *e)
{
    ssb64_item_throw_escape(w, e, &S64_VARS(e, SSB64EscapeVars)->itemthrow_buffer_tics);
}

// ref: ftCommonGuardSetStatusFromEscape: Yoshi's roll ends straight in the shield (GuardOn set and replaced at once)
static void guard_from_escape_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, SSB64_ST_GUARDON, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    if (e->hit.shield.health != 0.0F) {
        // Yoshi only reaches here: efManagerYoshiShieldMakeEffect, ftParamHideModelPartAll (his hurtboxes' intangibility is
        // the shield, as in guardon_update)
        ssb64_fx_attach(w, e, SSB64_EFX_YOSHI_SHIELD, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);
        ssb64_parts_hide_all(e);
        e->hit.shield.active = 1;
    }
    guard_update_joints(w, e);
    SSB64GuardVars *v = S64_VARS(e, SSB64GuardVars);
    v->release_lag = GUARD_RELEASE_LAG;
    v->shield_decay_wait = GUARD_DECAY_INT;
    v->is_release = 0;
    v->slide_tics = 0;
    v->is_setoff = 0;
    guard_set(w, e);
}

// ref: ftCommonEscapeProcUpdate (ftCommonGuardCheckInterruptEscape: Yoshi holding Z with shield left goes back into it)
static void escape_update(World *w, Entity *e)
{
    if (S64_FLAG(e, 1) != 0) {
        S64_FLAG(e, 1) = 0;
        S64_LR(e) = -S64_LR(e);
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) {
        S64_VEL_AIR(e) = v3(0.0F, 0.0F, 0.0F);
        S64_VEL_GROUND(e) = v3(0.0F, 0.0F, 0.0F);
        if (is_yoshi(w, e) && (e->input.hold & SM_BTN_Z) && e->hit.shield.health != 0.0F) guard_from_escape_set(w, e);
        else ssb64s_wait_set(w, e);
    }
}

// --- shield break (ref: ftcommonshieldbreakfly.c, fall.c, down.c, stand.c, ftcommonfurafura.c) ---

// ref: ftCommonShieldBreakFlyCommonSetStatus / SetStatus: launched straight up
void ssb64_shieldbreak_set(World *w, Entity *e)
{
    // the shield's burst at YRotN (Yoshi's egg explodes and breaks at TopN)
    if (ssb64_fx_live(w)) {
        if (is_yoshi(w, e)) {
            ssb64_fx_at(w, e, SSB64_EFX_YOSHI_EGG_EXPLODE, e->posture.pos, 0, 0.0F, 0);
            ssb64_fx_at(w, e, SSB64_EFX_EGG_BREAK, e->posture.pos, 0, 0.0F, 0);
        } else {
            ssb64_fx_at(w, e, SSB64_EFX_SHIELD_BREAK, ssb64_fx_joint(e, SSB64_JOINT_YROTN, v3(0.0F, 0.0F, 0.0F)), 0, 0.0F, 0);
        }
    }
    ssb64_shieldbreak_fly_set(w, e);
}

// ref: ftCommonShieldBreakFlySetStatus (a reflector's break comes here directly)
void ssb64_shieldbreak_fly_set(World *w, Entity *e)
{
    ssb64s_set_air(e);
    ssb64_set_status(w, e, SSB64_ST_SHIELDBREAKFLY, 0.0F, 1.0F, SSB64_PRESERVE_DAMAGEPLAYER);
    ssb64_play_anim_events(w, e);
    S64_VEL_AIR(e).x = 0.0F;
    S64_VEL_AIR(e).y = ATTR(w, e, shield_break_vel_y);
    ssb64_fx_colanim(w, e, SSB64_COLANIM_SHIELDBREAKFLY, 0);
    ssb64_sfx_play(w, e, SSB64_FGM_SHIELD_BREAK);
}

// ref: ftCommonDownBounceCheckUpOrDown (joint 4's pitch)
static bool face_down(const Entity *e)
{
    f32 rx = e->pose.bone[SSB64_JOINT_COMMON].r[0];
    rx /= F_CST_DTOR32(360.0F);
    rx -= (f32)(s32)rx;
    return (rx < -0.5F) || ((rx > 0.0F) && (rx < 0.5F));
}

static void shieldbreak_down_set(World *w, Entity *e)
{
    if (e->situation == SM_AIR) ssb64s_set_ground(e);
    ssb64_set_status(w, e, face_down(e) ? SSB64_ST_SHIELDBREAKDOWND : SSB64_ST_SHIELDBREAKDOWNU, 0.0F, 1.0F,
                     SSB64_PRESERVE_HITSTATUS);
    ssb64_sfx_downbounce(w, e);   // ref: ftCommonDownBounceUpdateEffects
    ssb64_fx_param(w, e, SSB64_EFK_IMPACT_WAVE, SSB64_JOINT_TOPN, v3(0.0F, 0.0F, 0.0F));
}

static void shieldbreak_landing_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) shieldbreak_down_set(w, e);   // ref: mpCommonProcFighterLanding
}

static void shieldbreak_fly_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;
    ssb64_set_status(w, e, SSB64_ST_SHIELDBREAKFALL, 0.0F, 1.0F, SSB64_PRESERVE_DAMAGEPLAYER | SSB64_PRESERVE_HITSTATUS);
    ssb64s_clamp_air_x_max(w, e);
}

static void shieldbreak_down_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;
    ssb64_set_status(w, e, (e->sm.id == SSB64_ST_SHIELDBREAKDOWND) ? SSB64_ST_SHIELDBREAKSTANDD : SSB64_ST_SHIELDBREAKSTANDU,
                     0.0F, 1.0F, SSB64_PRESERVE_HITSTATUS);
}

// ref: ftCommonCaptureTrappedUpdateBreakoutVars: buttons or a new stick direction each count once
void ssb64_breakout_mash(Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    if (e->input.tap & (SM_BTN_A | SM_BTN_B | SM_BTN_Z)) x->breakout_wait--;
    s8 lr = x->breakout_lr, ud = x->breakout_ud;
    if (S64_STICK_X(e) < -40) x->breakout_lr = -1;
    if (S64_STICK_X(e) > 40) x->breakout_lr = +1;
    if (S64_STICK_Y(e) < -40) x->breakout_ud = -1;
    if (S64_STICK_Y(e) > 40) x->breakout_ud = +1;
    if (x->breakout_lr != lr || x->breakout_ud != ud) x->breakout_wait--;
}

// ref: ftCommonFuraFuraSetStatus: dizzy for 400 - percent (at least 0) + 90 frames, less by mashing
static void shieldbreak_stand_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;
    SSB64Ext *x = ssb64_ext(e);
    ssb64_set_status(w, e, SSB64_ST_FURAFURA, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    e->hit.shield.health = 30.0F;
    s32 wait = 400 - (s32)e->fighter.percent;
    if (wait <= 0) wait = 0;
    x->breakout_wait = wait + 90;   // FTCOMMON_FURAFURA_BREAKOUT_WAIT_MIN (US)
    x->breakout_lr = x->breakout_ud = 0;
}

// ref: ftCommonFuraFuraProcUpdate: each mash counts four frames
static void furafura_update(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    e->hit.shield.health = 30.0F;
    x->breakout_wait--;
    s32 before = x->breakout_wait;
    ssb64_breakout_mash(e);
    x->breakout_wait += (x->breakout_wait - before) * 3;
    if (x->breakout_wait <= 0) ssb64s_wait_set(w, e);
}

// ref: ftCommonFuraSleepProcUpdate: as the stun, each mash counts four frames
static void furasleep_update(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    x->breakout_wait--;
    s32 before = x->breakout_wait;
    ssb64_breakout_mash(e);
    x->breakout_wait += (x->breakout_wait - before) * 3;
    if (x->breakout_wait <= 0) ssb64s_wait_set(w, e);
}

// ref: ftCommonFuraSleepSetStatus (a hit of the sleep element: Jigglypuff's song): asleep for 300 - percent (at
// least 0) + 75 frames, less by mashing
void ssb64_furasleep_set(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    ssb64_set_status(w, e, SSB64_ST_FURASLEEP, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    s32 wait = 300 - (s32)e->fighter.percent;   // FTCOMMON_FURASLEEP_BREAKOUT_WAIT_DEFAULT
    if (wait <= 0) wait = 0;
    x->breakout_wait = wait + 75;               // FTCOMMON_FURASLEEP_BREAKOUT_WAIT_MIN (US)
    x->breakout_lr = x->breakout_ud = 0;
    ssb64_fx_colanim(w, e, SSB64_COLANIM_FURASLEEP, 0);
}

#define S(id, name, upd, intr, phys, map) [id] = { name, id, -1, upd, intr, phys, map }
const StateDef kSSB64GuardStates[SSB64_ST_COUNT] = {
    S(SSB64_ST_GUARDON, "GuardOn", guardon_update, guard_interrupt, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_GUARD, "Guard", guard_update, guard_interrupt, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_GUARDOFF, "GuardOff", guardoff_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_GUARDSETOFF, "GuardSetOff", guardsetoff_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_ESCAPEF, "EscapeF", escape_update, escape_interrupt, ssb64s_phys_ground_transn, ssb64s_map_fall_on_edge_break),
    S(SSB64_ST_ESCAPEB, "EscapeB", escape_update, escape_interrupt, ssb64s_phys_ground_transn, ssb64s_map_fall_on_edge_break),
    S(SSB64_ST_SHIELDBREAKFLY, "ShieldBreakFly", shieldbreak_fly_update, NULL, ssb64s_phys_air_friction, shieldbreak_landing_map),
    S(SSB64_ST_SHIELDBREAKFALL, "ShieldBreakFall", NULL, NULL, ssb64s_phys_air_friction, shieldbreak_landing_map),
    S(SSB64_ST_SHIELDBREAKDOWND, "ShieldBreakDownD", shieldbreak_down_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_SHIELDBREAKDOWNU, "ShieldBreakDownU", shieldbreak_down_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_SHIELDBREAKSTANDD, "ShieldBreakStandD", shieldbreak_stand_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_SHIELDBREAKSTANDU, "ShieldBreakStandU", shieldbreak_stand_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_FURAFURA, "FuraFura", furafura_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
    S(SSB64_ST_FURASLEEP, "FuraSleep", furasleep_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_ground_break),
};
