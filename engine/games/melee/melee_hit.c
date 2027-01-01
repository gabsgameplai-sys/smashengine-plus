// melee_hit.c — Melee's hit rules on the core hit layer: hitboxes from subaction scripts,
// capsule hurtboxes, the shield, Place, the grab search, detection with Melee's order and
// geometry, knockback, the resolution pass (Fighter_procCollResolve) and trace export.
//
// The frame (ref: melee src/melee/ft/fighter.c Fighter_Create's procs, run phase-major):
//   0 procHitlag, 1 procAnim, 3 procInput -> the Act passes (melee_game.c)
//   4 procUpdate, 6 procMap              -> Move, Collide
//   9 procCollPos                        -> Place (hitbox and hurtbox positions)
//   12 procGrabColl                      -> Grab (catch boxes, then grab_cb / grabbed_cb at once)
//   13 procAttackColl                    -> Detect: each fighter as the victim, in list order,
//                                           then its knockback from the hits it took (8007AB48)
//   14 procCollResolve                   -> Resolve
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_effect.h"
#include "sm_wide.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_itco.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_script.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define CH(e) (&melee_cext(e)->h)

static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }
static f32 bitsf(u32 u) { f32 f; memcpy(&f, &u, 4); return f; }

// --- joints -------------------------------------------------------------------------------------

s32 melee_part_joint(const World *w, const Entity *e, s32 part)
{
    const MeleeChar *c = melee_char(w, e);
    return (part >= 0 && part < MELEE_PARTS) ? c->part_joint[part] : -1;
}

// A thrown fighter's XRotN follows the thrower's TransN2 (ref: ftCo_CapturePulled.c:ftCo_800DB368,
// an HSD position constraint).
static bool xrotn_cns(const World *w, const Entity *e, s32 *cj, Vec3 *cp)
{
    const MeleeHit *h = CH(e);
    if (!h->xrotn_cns || h->victim < 0 || h->victim >= w->nentities) return false;
    const Entity *t = &w->entities[h->victim];
    s32 tj = melee_part_joint(w, t, FTPART_TRANSN2);
    *cj = melee_part_joint(w, e, FTPART_XROTN);
    if (tj < 0 || *cj < 0) return false;
    MeleeMtx m;
    mskel_world_mtx(&melee_char(w, t)->skel, t->pose.bone, (u16)tj, &m);
    *cp = v3(m.m[0][3], m.m[1][3], m.m[2][3]);
    return true;
}

static void joint_mtx_raw(const World *w, const Entity *e, s32 joint, MeleeMtx *out);

// The wide rule (sm_wide.h) for one joint's matrix: stretched on x and z about the fighter's origin, or, from the neck up, carried
// to where the stretched neck is. `m` holds the unstretched matrix.
static void wide_joint(const World *w, const Entity *e, const MeleeChar *c, s32 joint, MeleeMtx *m)
{
    const f32 k = sm_wide_k_of(w->rules.wide);
    if (k == 1.0F || e->kind != SM_KIND_FIGHTER || c->neck < 0 || joint < 0 || joint >= c->skel.njoints) return;
    const f32 ox = e->posture.pos.x, oz = e->posture.pos.z;
    bool head = false;
    for (s32 a = joint, g = 0; a >= 0 && g < c->skel.njoints && !head; a = c->skel.parent[a], g++) head = a == c->neck;
    if (!head) {
        sm_wide_mtx34_body(m->m, k, ox, oz);
        return;
    }
    MeleeMtx nm;
    joint_mtx_raw(w, e, c->neck, &nm);
    sm_wide_mtx34_head(m->m, sm_wide_shift(k, ox, nm.m[0][3]), sm_wide_shift(k, oz, nm.m[2][3]));
}

void melee_joint_mtx(const World *w, const Entity *e, s32 joint, MeleeMtx *out)
{
    joint_mtx_raw(w, e, joint, out);
    wide_joint(w, e, melee_char(w, e), joint, out);
}

static void joint_mtx_raw(const World *w, const Entity *e, s32 joint, MeleeMtx *out)
{
    const MeleeChar *c = melee_char(w, e);
    if (joint >= c->skel.njoints) {
        const MeleeSpecials *sp = melee_specials(w, e);
        Vec3 vp;
        if (sp && sp->virtual_joint && sp->virtual_joint(w, e, joint, &vp)) {
            memset(out, 0, sizeof *out);
            out->m[0][0] = out->m[1][1] = out->m[2][2] = 1.0F;
            out->m[0][3] = vp.x, out->m[1][3] = vp.y, out->m[2][3] = vp.z;
            return;
        }
    }
    if (joint < 0 || joint >= c->skel.njoints) joint = 0;
    s32 cj;
    Vec3 cp;
    if (xrotn_cns(w, e, &cj, &cp)) mskel_world_mtx_cns(&c->skel, e->pose.bone, (u16)joint, cj, cp, out);
    else mskel_world_mtx(&c->skel, e->pose.bone, (u16)joint, out);
}

// ref: ftcommon.c:ftCommon_8007F804, fighter.c:Fighter_UnkApplyTransformation_8006C0F0, lbcollision.c:lbColl_8000805C / lbColl_80007BCC:
// a flat fighter's (x34_scale.z != 1: Mr. Game & Watch, whose root joint's x scale is his depth, melee_gw_depth) hurt, shield, reflect and
// absorb tests measure their radius in x44_mtx x the joint's matrix, x44_mtx being the root's SRT with its x scale the model scale times the
// root's inverse: the joint's matrix as if he were not flat (root x M_s'/M_s x root^-1). Their centres are put on his z by the callers.
static bool flat_fighter(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && melee_char(w, e)->base.kind == MELEE_FT_GAMEWATCH && e->pose.bone[0].s.x != e->pose.bone[0].s.y;
}
static void mtx_concat(const MeleeMtx *a, const MeleeMtx *b, MeleeMtx *out)   // PSMTXConcat: out = a x b
{
    MeleeMtx r;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 4; k++)
            r.m[i][k] = a->m[i][0] * b->m[0][k] + a->m[i][1] * b->m[1][k] + a->m[i][2] * b->m[2][k] + (k == 3 ? a->m[i][3] : 0.0F);
    *out = r;
}
static void hurt_mtx(const World *w, const Entity *e, s32 joint, MeleeMtx *out)
{
    melee_joint_mtx(w, e, joint, out);
    if (!flat_fighter(w, e)) return;
    MeleeMtx root, inv, d;
    melee_joint_mtx(w, e, 0, &root);
    mskel_mtx_inverse(&root, &inv);
    d = root;   // root x diag(s.y / s.x, 1, 1): the root's x axis at the model scale
    f32 k = e->pose.bone[0].s.y / e->pose.bone[0].s.x;
    for (int i = 0; i < 3; i++) d.m[i][0] *= k;
    mtx_concat(&d, &inv, &d);
    mtx_concat(&d, out, out);
}

void melee_world_all(const World *w, const Entity *e, MeleeMtx *out)
{
    const MeleeChar *c = melee_char(w, e);
    s32 cj;
    Vec3 cp;
    if (xrotn_cns(w, e, &cj, &cp)) mskel_world_all_cns(&c->skel, e->pose.bone, cj, cp, out);
    else mskel_world_all(&c->skel, e->pose.bone, out);
    if (e->kind == SM_KIND_FIGHTER) mskel_wide_all(c->skel.parent, c->neck, out, c->skel.njoints, sm_wide_k_of(w->rules.wide), e->posture.pos.x, e->posture.pos.z);
}

// ref: lb_00B0.c:lb_8000B1CC (a zero offset gives the joint's translation)
Vec3 melee_joint_point(const World *w, const Entity *e, s32 joint, Vec3 off)
{
    MeleeMtx m;
    melee_joint_mtx(w, e, joint, &m);
    if (off.x == 0.0F && off.y == 0.0F && off.z == 0.0F) return v3(m.m[0][3], m.m[1][3], m.m[2][3]);
    return mskel_mtx_point(&m, off);
}

// --- setup -------------------------------------------------------------------------------------

// ref: ftcoll.c:ftColl_8007B320 / 8007B4E0 (hurtboxes from ftData.x30)
static void hurt_reset(const World *w, Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    for (u32 i = 0; i < SM_HURTBOXES; i++) {
        Hurtbox *h = &e->hit.hurt[i];
        if (i >= c->nhurt) {
            memset(h, 0, sizeof *h);
            continue;
        }
        const MeleeHurtDesc *d = &c->hurt[i];
        h->state = SM_HURT_NORMAL;
        h->shape = SM_SHAPE_CAPSULE;
        h->placement = d->height;
        h->flags = d->grabbable ? SM_HURTF_GRABBABLE : 0;
        h->bone = d->joint;
        h->radius = d->radius;
    }
    e->hit.body.nhurt = c->nhurt;
    H(e)->hurt_custom = 0;   // x221A_b6
    H(e)->hurt_bare = 0;
    H(e)->hurt_off = 0;
}

void melee_hurt_init_bare(Entity *e, u32 i, s32 joint, u8 height, bool grabbable, f32 radius)
{
    if (i >= SM_HURTBOXES || i >= e->hit.body.nhurt) return;
    Hurtbox *h = &e->hit.hurt[i];
    h->bone = (s16)joint;
    h->placement = height;
    h->flags = grabbable ? SM_HURTF_GRABBABLE : 0;
    h->state = SM_HURT_NORMAL;
    h->radius = radius;
    H(e)->hurt_bare |= (u8)(1u << i);
    H(e)->hurt_custom = 1;
}

void melee_hurt_init(Entity *e, u32 i, s32 joint, u8 height, bool grabbable, Vec3 a, Vec3 b, f32 radius)
{
    melee_hurt_init_bare(e, i, joint, height, grabbable, radius);
    H(e)->hurt_bare &= (u8)~(1u << i);
    H(e)->hurt_off |= (u8)(1u << i);
    H(e)->hurt_a = a;
    H(e)->hurt_b = b;
}

// ref: fighter.c:Fighter_UnkInitReset_80067C98 (the hit fields)
void melee_hit_init(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    memset(&e->hit, 0, sizeof e->hit);
    memset(h, 0, sizeof *h);
    for (int i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    hurt_reset(w, e);
    e->hit.body.state = e->hit.body.timed = SM_HURT_NORMAL;
    e->hit.shield.health = CD(w, x260_startShieldHealth);
    h->attack_id = MOVE_DEFAULT;
    h->source = h->victim = h->hitlag_partner = h->thrown_owner = h->combo_victim = -1;
    h->flower = -1;
    h->thrown_team_owner = -1;
    h->pending_owner = -1;
    h->grab_bone = -1;
    h->shield_bone = -1;
    h->vibrate = 1.0F;
    h->time_since_hit = -1;
    h->dmg_scale = 1.0F;
    h->smash_since_hitbox = -1.0F;
    // ref: fighter.c:Fighter_UnkUpdateVecFromBones_8006876C (at Fighter_Create: the rest pose)
    s32 xr = melee_part_joint(w, e, FTPART_XROTN), tn = melee_part_joint(w, e, FTPART_TRANSN);
    if (xr >= 0 && tn >= 0) {
        h->hip_scale = e->pose.bone[xr].t.y / 8.55F;
        Vec3 a = melee_joint_point(w, e, xr, v3(0.0F, 0.0F, 0.0F)), b = melee_joint_point(w, e, tn, v3(0.0F, 0.0F, 0.0F));
        h->xrotn_off = v3(b.x - a.x, b.y - a.y, b.z - a.z);
    }
}

// ref: plstale.c:plStale_IncrementAttackInstance, ft_0881.c:ft_800890D0
static void set_move(World *w, Entity *e, s32 move_id)
{
    MeleeHit *h = H(e);
    if (move_id == MOVE_DEFAULT || move_id != h->attack_id) {
        MeleeWorld *mw = melee_world(w);
        if (mw->attack_instance == 0) mw->attack_instance = 1;   // plStale_InitAttackInstance
        h->attack_id = move_id;
        h->attack_instance = mw->attack_instance;
        mw->attack_instance = (u16)(mw->attack_instance + 1u);
        if (mw->attack_instance == 0) mw->attack_instance = 1;
    }
}

void melee_hitbox_clear_all(Entity *e) { hitbox_clear_all(&e->hit); }

void melee_body_set(Entity *e, s32 state) { e->hit.body.state = (u8)(state + 1); }

void melee_shield_set(Entity *e, s32 joint, Vec3 offset, f32 radius, u8 cb)
{
    MeleeHit *h = H(e);
    h->shield_on = 1;          // x221B_b0
    h->shield_flags = 0;       // x221B_b1..b4
    h->cb_shield_hit = cb;
    h->shield_bone = joint;
    h->shield_size = radius;
    h->shield_off = offset;
}

void melee_take_dmg_cb(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->cb_take_dmg == MCB_CATCH_WAIT_DAMAGED) h->cb_take_dmg = MCB_NONE;
    else if (h->cb_take_dmg == MCB_KIRBY_STAR_HIT) melee_kb_star_hit(w, e);
    else if (h->cb_take_dmg == MCB_HEAVY_DROP) melee_heavy_drop(w, e);
    else if (h->cb_take_dmg == MCB_SWING_HIT) melee_swing_hit(w, e);
    else if (h->cb_take_dmg == MCB_FFLOWER_HIT) melee_fflower_hit(w, e);
    else if (h->cb_take_dmg == MCB_SCOPE_START_HIT) melee_scope_start_hit(w, e);
    else if (h->cb_take_dmg == MCB_SCOPE_HIT) melee_scope_hit(w, e);
    else if (h->cb_take_dmg == MCB_FAN_HIT) melee_fan_hit(w, e);
    else if (h->cb_take_dmg >= MCB_SPECIAL) melee_specials_callback(w, e, h->cb_take_dmg, NULL);
}

// ref: ftcoll.c:ftColl_8007B760 (timed intangibility), ftColl_8007B7A4 (timed invincibility)
void melee_body_timed_intangible(Entity *e, s32 frames)
{
    HitBody *b = &e->hit.body;
    if (b->intangible < frames) b->intangible = frames;
    b->timed = SM_HURT_INTANGIBLE;
}

void melee_body_timed_invincible(Entity *e, s32 frames)
{
    HitBody *b = &e->hit.body;
    if (b->invincible < frames) b->invincible = frames;
    if (b->timed != SM_HURT_INTANGIBLE) b->timed = SM_HURT_INVINCIBLE;
}

// ref: ftcoll.c:ftColl_8007B0C0
void melee_hurt_set_all(Entity *e, s32 state)
{
    for (u32 i = 0; i < e->hit.body.nhurt && i < SM_HURTBOXES; i++) e->hit.hurt[i].state = (u8)(state + 1);
    H(e)->hurt_done = 0;   // ftColl_8007B0C0 also clears skip_update_pos
}

// ref: fighter.c:Fighter_ChangeMotionState, the hit fields it resets, in its order
void melee_hit_change_motion(World *w, Entity *e, s32 msid, u32 mflags, s32 move_id)
{
    (void)msid;
    MeleeHit *h = H(e);
    if (!(mflags & MF_SKIP_HIT)) hitbox_clear_all(&e->hit);
    if (!(mflags & MF_SKIP_THROW_EXCEPTION)) h->thrown_owner = -1;
    if (h->pending_owner >= 0) {
        // x21EC, later in Fighter_ChangeMotionState: fn_800DE798 -> ftColl_8007B8CC
        h->thrown_owner = h->pending_owner;
        h->thrown_team_owner = w->entities[h->pending_owner].fighter.port;
        h->pending_owner = -1;
    }
    if (!(mflags & MF_KEEP_HIT_STATUS)) {
        e->hit.body.state = SM_HURT_NORMAL;
        // ftColl_8007B0C0 only when a capsule was set to another state (x221A_b5)
        bool modified = false;
        for (u32 i = 0; i < e->hit.body.nhurt && i < SM_HURTBOXES; i++) modified |= e->hit.hurt[i].state != SM_HURT_NORMAL;
        if (modified) melee_hurt_set_all(e, 0);
    }
    if (h->hurt_custom) hurt_reset(w, e);   // ftColl_8007B4E0
    if (!(mflags & MF_SKIP_HITSTUN) && h->hitstun) {
        h->hitstun = 0;
        h->combo_timer = CD(w, x4CC);
    }
    h->armor1 = 0.0F;         // dmg.armor1
    h->dmg_scale = 1.0F;      // dmg.x182c_behavior
    h->kb = 0.0F;
    h->kb_launch = 0.0F;
    h->phantom_kb = 0.0F;
    h->shield_drain = 0;      // x221A_b7
    h->shield_on = 0;         // x221B_b0
    h->ps_start = 0;          // x221C_b3
    h->shield_unk0 = 0.0F;    // shield_unk0
    h->ps_reflect = 0;        // reflecting
    e->hit.reflect.mode = 0;  // reflecting (the fighter's reflector)
    h->absorb_on = 0;         // x2218_b6 (the absorber)
    if (h->turn != 0) {       // dmg.x18F4, x2220_b4: a motion change ends a cape's turn
        h->turn = 0;
        h->cape_turning = 0;
    }
    if (!(mflags & (1u << 19))) h->no_cape_turn = 0;   // x2222_b2 (Ft_MF_Unk19 keeps it)
    h->capture_mask = 0;      // x1A6A
    h->no_react = 0;          // x2220_b3
    h->grab_enabled = 0;      // x221E_b6
    h->x2225_b1 = 0;
    h->hp_armor = 0;          // x221C_b4
    h->smash_state = 0;       // ftCo_800DEEA8
    h->smash_since_hitbox = -1.0F;
    h->dead = 0;              // x2219_b1
    h->no_blast = 0;          // x2219_b2
    h->top_ko = 0;            // x2222_b3
    e->hit.shield.active = 0;
    if (msid != MS_WAIT && msid != MS_WALKSLOW && msid != MS_WALKMIDDLE && msid != MS_WALKFAST) h->jab_window = 0.0F;
    set_move(w, e, move_id);
    // callbacks (the end of Fighter_ChangeMotionState)
    h->cb_hitlag = h->cb_post_hitlag = h->cb_shield_hit = h->cb_take_dmg = h->cb_accessory1 = MCB_NONE;
    h->cb_pre_hitlag = h->cb_deal_dmg = h->cb_accessory4 = h->cb_hurt_detect = MCB_NONE;
    h->cb_take_dmg2 = MCB_NONE;
    // x21EC: a callback armed before the change runs once inside it, before the new script
    if (h->cb_x21ec == MCB_ATTACKLW3_CALL) {
        // ref: ftCo_AttackLw3.c:callUnk -> ft_0881.c:ft_800892A0 (inlineC0: the same move id takes a
        // new instance; ft_80089824 is the stats')
        MeleeWorld *mw = melee_world(w);
        h->cb_x21ec = MCB_NONE;
        if (mw->attack_instance == 0) mw->attack_instance = 1;
        h->attack_instance = mw->attack_instance;
        mw->attack_instance = (u16)(mw->attack_instance + 1u);
        if (mw->attack_instance == 0) mw->attack_instance = 1;
    }
    if (h->cb_x21ec >= MCB_SPECIAL) {
        u8 id = h->cb_x21ec;
        h->cb_x21ec = MCB_NONE;
        melee_specials_callback(w, e, id, NULL);
    }
    h->cb_accessory4 = h->cb_reflect = MCB_NONE;
}

// --- percent, hitlag --------------------------------------------------------------------------

void melee_take_damage(Entity *e, f32 dmg)
{
    e->fighter.percent += dmg;
    if (e->fighter.percent > 999.0F) e->fighter.percent = 999.0F;
}

f32 melee_calc_hitlag(const World *w, s32 dmg, s32 msid, f32 mul)
{
    s32 tmp = (s32)(dmg * CD(w, x198) + CD(w, x19C));
    f32 r = (f32)(s32)(tmp * mul);
    if ((u32)msid - MS_SQUAT <= 1u) r = (f32)(s32)(r * CD(w, x1A0));
    return r;
}

static void post_hitlag(World *w, Entity *e)
{
    switch (H(e)->cb_post_hitlag) {
    case MCB_DAMAGE_EXIT_HITLAG: melee_damage_on_exit_hitlag(w, e); break;
    case MCB_GUARD_EXIT_HITLAG: melee_guard_on_exit_hitlag(w, e); break;
    default:
        if (H(e)->cb_post_hitlag >= MCB_SPECIAL) melee_specials_callback(w, e, H(e)->cb_post_hitlag, NULL);
        break;
    }
}

// ref: fighter.c:Fighter_UnkRecursiveFunc_8006D044 (pre_hitlag_cb: none in the common states)
void melee_hitlag_enter(World *w, Entity *e)
{
    for (int guard = 0; guard < SM_MAX_ENTITIES; guard++) {
        MeleeHit *h = H(e);
        if (h->cb_pre_hitlag >= MCB_SPECIAL) melee_specials_callback(w, e, h->cb_pre_hitlag, NULL);
        h->in_hitlag = 1;
        e->fighter.hitlag = (s32)h->hitlag;
        if (h->hitlag_partner < 0 || h->partner_hitlag) return;
        Entity *p = &w->entities[h->hitlag_partner];
        H(p)->partner_hitlag = 1;
        e = p;
    }
}

// ref: fighter.c:Fighter_8006D10C (with its inlines: the partner leaves hitlag too)
void melee_hitlag_exit(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    post_hitlag(w, e);
    h->in_hitlag = 0;
    if (h->hitlag_partner >= 0 && !h->partner_hitlag) {
        Entity *p = &w->entities[h->hitlag_partner];
        MeleeHit *ph = H(p);
        if (ph->partner_hitlag) {
            if (!ph->allow_sdi && ph->freeze == 0.0F) {   // Fighter_8006CFE0
                post_hitlag(w, p);
                ph->in_hitlag = 0;
                if (ph->hitlag_partner >= 0 && !ph->partner_hitlag) {
                    Entity *q = &w->entities[ph->hitlag_partner];
                    if (H(q)->partner_hitlag && !H(q)->allow_sdi) { post_hitlag(w, q); H(q)->in_hitlag = 0; H(q)->partner_hitlag = 0; }
                }
            }
            ph->partner_hitlag = 0;
        }
    }
}

// ref: ftCo_0C35.c:ftCo_800C37A0 — a cape's turn: TransN turns half a circle over x648 frames, then the
// facing flips (the turn callback x21F8: none in the states we simulate)
static void cape_turn_tick(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->turn == 0) return;
    s32 tn = melee_part_joint(w, e, FTPART_TRANSN);
    s32 total = CD(w, x648);
    f32 rot_y = (f32)(MELEE_PI * (f64)(f32)(total - h->turn) / (f64)(f32)total);
    h->turn -= 1;
    if (tn >= 0) e->pose.bone[tn].r[1] = rot_y;
    if (h->turn == 0) {
        h->cape_turning = 0;
        e->posture.facing = -e->posture.facing;
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);
        if (tn >= 0) e->pose.bone[tn].r[1] = 0.0F;
    }
}

// ref: fighter.c:Fighter_procHitlag (pass 0): the freeze (dmg.x1954) counts down first, then the hitlag,
// which ends the frozen state only once the freeze is over; then a cape's turn
void melee_hit_proc_hitlag(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->freeze > 0.0F) {
        h->freeze -= 1.0F;
        if (h->freeze <= 0.0F) {
            h->freeze = 0.0F;
            if (!h->allow_sdi && !h->partner_hitlag) melee_hitlag_exit(w, e);
        }
    }
    if (h->partner_cut) {   // ref: Fighter_8006CFE0: a partner's freeze whose pair was parted ends here
        if (h->partner_hitlag) {
            h->partner_hitlag = 0;
            if (!h->allow_sdi && h->freeze == 0.0F) melee_hitlag_exit(w, e);
        }
        h->partner_cut = 0;
    }
    if (h->hitlag > 0.0F) {
        h->hitlag -= 1.0F;
        if (h->hitlag <= 0.0F) {
            h->hitlag = 0.0F;
            if (h->kb_hitlag) melee_sfx_damage_play(w, e);   // ftCo_80090718: the launch's sounds
            h->kb_hitlag = 0;
            if (h->freeze == 0.0F && !h->partner_hitlag) melee_hitlag_exit(w, e);
            h->allow_sdi = 0;
        }
    }
    cape_turn_tick(w, e);
    e->fighter.hitlag = (s32)h->hitlag;
}

// ref: fighter.c:Fighter_procAnim, the timers before the animation
void melee_hit_proc_anim_timers(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    HitBody *b = &e->hit.body;
    if (b->intangible) {
        b->intangible--;
        if (b->intangible == 0 && !h->x2221_b0) b->timed = b->invincible ? SM_HURT_INVINCIBLE : SM_HURT_NORMAL;
    }
    if (b->invincible) {
        b->invincible--;
        if (b->invincible == 0) b->timed = (h->x2221_b0 || b->intangible) ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
    }
    // ref: fighter.c:Fighter_procAnim — the healing (dmg.x18F0) takes a percent a frame, with its sound (0x7D) each time
    if (h->heal) {
        h->heal--;
        if (e->fighter.percent > 0.0F) {
            e->fighter.percent -= 1.0F;
            melee_sfx_play(w, e, 0x7D, 0x7F, 0x40);
        }
        if (e->fighter.percent <= 0.0F) {
            e->fighter.percent = 0.0F;
            h->heal = 0;
        }
    }
    melee_flower_tick(w, e);
    if (!h->in_hitlag) {
        if (h->smash_since_hitbox != -1.0F) h->smash_since_hitbox += 1.0F;
        if (h->time_since_hit != -1) h->time_since_hit++;
        // ftColl_800764DC: the combo counter's end
        if (h->combo_timer) h->combo_timer--;
        if (h->combo_victim >= 0) {
            const Entity *v = &w->entities[h->combo_victim];
            if (v->game != e->game || (!CH(v)->hitstun && CH(v)->combo_timer == 0)) h->combo_victim = -1;
        }
    }
}

// ref: ftcommon.c:ftCommon_ApplyGroundedKnockbackFriction / ApplyShieldKnockbackFriction
static f32 toward_zero(f32 v, f32 friction)
{
    if (v < 0.0F) {
        v = v + friction;
        if (v > 0.0F) v = 0.0F;
    } else {
        v = v - friction;
        if (v < 0.0F) v = 0.0F;
    }
    return v;
}

// ref: fighter.c:Fighter_procUpdate, knockback and shield-push decay (not in hitlag)
void melee_hit_proc_update(World *w, Entity *e)
{
    Kinetics *k = &e->kin;
    Vec3 *kb = &k->ch[KIN_KNOCKBACK];
    Vec2 n = e->coll.floor_normal;
    if (kb->x != 0.0F || kb->y != 0.0F) {
        if (e->situation == SM_AIR) {
            f32 x = kb->x, y = kb->y;
            f32 ang = melee_atan2f(y, x);
            if (sm_sqrtf(x * x + y * y) < CD(w, x204_knockbackFrameDecay)) {
                kb->x = kb->y = 0.0F;
            } else {
                kb->x -= CD(w, x204_knockbackFrameDecay) * melee_cosf(ang);
                kb->y -= CD(w, x204_knockbackFrameDecay) * melee_sinf(ang);
            }
            k->ch[KIN_KNOCKBACK_GROUND].x = 0.0F;
        } else {
            f32 *gk = &k->ch[KIN_KNOCKBACK_GROUND].x;
            if (*gk == 0.0F) *gk = kb->x;
            *gk = toward_zero(*gk, melee_env_friction_mul(w, e) * ATTR(w, e, ground_friction) * CD(w, x200));
            kb->x = n.y * *gk;
            kb->y = -n.x * *gk;
        }
    }
    Vec3 *sp = &k->ch[KIN_PUSH];
    if (sp->x != 0.0F || sp->y != 0.0F) {
        if (e->situation == SM_AIR) {
            f32 x = sp->x, y = sp->y;
            f32 ang = melee_atan2f(y, x);
            if (sm_sqrtf(x * x + y * y) < CD(w, x3E8_shieldKnockbackFrameDecay)) {
                // ref: the decomp's @bug: the knockback's y is zeroed instead of the push's
                sp->x = kb->y = 0.0F;
            } else {
                sp->x -= CD(w, x3E8_shieldKnockbackFrameDecay) * melee_cosf(ang);
                sp->y -= CD(w, x3E8_shieldKnockbackFrameDecay) * melee_sinf(ang);
            }
            k->ch[KIN_GAME3].x = 0.0F;
        } else {
            f32 *gp = &k->ch[KIN_GAME3].x;
            if (*gp == 0.0F) *gp = sp->x;
            *gp = toward_zero(*gp, melee_env_friction_mul(w, e) * ATTR(w, e, ground_friction) *
                                       CD(w, x3EC_shieldGroundFrictionMultiplier));
            sp->x = n.y * *gp;
            sp->y = -n.x * *gp;
        }
    }
}

// ref: fighter.c:Fighter_procUpdate after the integration: ftColl_80076528 (the push that ends an
// infinite on the same move) and hitlag_cb
void melee_hit_proc_update_hitlag(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->combo_push) {
        h->combo_push--;
        if (h->victim < 0 && e->situation == SM_GROUND) {
            f32 v = (s32)h->combo_count < CD(w, x4C8) ? CD(w, x4D0) : CD(w, x4D4);
            f32 t = (f32)e->posture.facing * v;
            Vec2 n = e->coll.floor_normal;
            e->posture.pos.x = -(n.y * t - e->posture.pos.x);
            e->posture.pos.y = -(-n.x * t - e->posture.pos.y);
        }
    }
    switch (h->cb_hitlag) {
    case MCB_DAMAGE_HITLAG: melee_damage_on_every_hitlag(w, e); break;
    case MCB_GUARD_HITLAG: melee_guard_on_every_hitlag(w, e); break;
    default:
        if (h->cb_hitlag >= MCB_SPECIAL) melee_specials_callback(w, e, h->cb_hitlag, NULL);
        break;
    }
}

// --- staling (ref: ft_0881.c:ft_80089118 / ft_80089228, plstale.c) --------------------------------

static f32 stale_mul(const World *w, const Entity *e, s32 move_id)
{
    if (move_id == MOVE_DEFAULT) return 1.0F;
    // PlCo.dat pData[3]: the reduction for each earlier use, newest first
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr tab = be_u32(data_ptr(a, world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_PDATA]) + 3 * 4);
    const StaleQueue *q = melee_stale_queue((World *)w, (Entity *)e);   // the player's (Popo's and Nana's)
    f32 m = 1.0F;
    s32 cur = q->next != 0 ? q->next - 1 : MELEE_STALE - 1;
    for (int i = 0; i < 9; i++) {
        if (q->e[cur].move == 0) return m;
        if (q->e[cur].move == move_id) m -= be_f32(data_ptr(a, tab + 4u * (u32)i));
        cur = cur != 0 ? cur - 1 : MELEE_STALE - 1;
    }
    return m;
}

f32 melee_stale_mul(const World *w, const Entity *fighter, s32 move_id) { return stale_mul(w, fighter, move_id); }


MeleeReflectDesc melee_reflect_desc(const u8 *p)
{
    MeleeReflectDesc d;
    d.joint = (s32)be_u32(p + 0x0);
    d.max_damage = be_s32(p + 0x4);
    d.offset = v3(be_f32(p + 0x8), be_f32(p + 0xC), be_f32(p + 0x10));
    d.size = be_f32(p + 0x14);
    d.damage_mul = be_f32(p + 0x18);
    d.speed_mul = be_f32(p + 0x1C);
    d.behavior = be_u8(p + 0x20);
    return d;
}

// ref: ftcoll.c:ftColl_CreateReflectHit
void melee_reflect_create(World *w, Entity *e, const MeleeReflectDesc *d, u8 cb)
{
    (void)w;
    MeleeHit *h = H(e);
    Reflector *r = &e->hit.reflect;
    r->mode = SM_RFL_REFLECT;
    h->cb_reflect = cb;
    r->max_damage = d->max_damage;
    r->dmg_mul = d->damage_mul;
    r->speed_mul = d->speed_mul;
    r->keep_owner = (u8)d->behavior;
    h->reflect_keep = 0;   // x2218_b4 = false
    r->bone = (s16)d->joint;   // fp->parts[x0_bone_id]
    r->radius = d->size;
    r->offset = d->offset;
}

MeleeAbsorbDesc melee_absorb_desc(const u8 *p)
{
    MeleeAbsorbDesc d;
    d.joint = (s32)be_u32(p + 0x0);
    d.offset = v3(be_f32(p + 0x4), be_f32(p + 0x8), be_f32(p + 0xC));
    d.size = be_f32(p + 0x10);
    return d;
}

// ref: ftcoll.c:ftColl_CreateAbsorbHit
void melee_absorb_create(World *w, Entity *e, const MeleeAbsorbDesc *d)
{
    (void)w;
    MeleeHit *h = H(e);
    h->absorb_on = 1;
    h->absorb_reflectables = 0;
    h->absorb_bone = d->joint;   // fp->parts[x0_bone_id]
    h->absorb_size = d->size;
    h->absorb_off = d->offset;
    h->absorb_done = 0;
}

// ref: plstale.c:plStale_UpdateStaleMovesFromFighter
static void stale_push(World *w, Entity *atk, const Entity *vic)
{
    if (atk == vic) return;
    const MeleeHit *h = CH(atk);
    if (h->attack_id == MOVE_DEFAULT) return;
    StaleQueue *q = melee_stale_queue(w, atk);
    for (int i = 0; i < MELEE_STALE; i++)
        if (q->e[i].move == h->attack_id && q->e[i].instance == (u16)h->attack_instance) return;
    q->e[q->next].move = h->attack_id;
    q->e[q->next].instance = (u16)h->attack_instance;
    q->next = (u8)(q->next == MELEE_STALE - 1 ? 0 : q->next + 1);
}

// ref: ftcoll.c:ftColl_8007ABD0 (the smash-charge multiplier, then staling at creation)
static void hitbox_damage(World *w, Entity *e, Hitbox *hb, u32 raw)
{
    MeleeHit *h = H(e);
    f32 dmg = (f32)raw;
    if (h->smash_state == 3) dmg = dmg * (((h->smash_damage_mul - 1.0F) * (h->smash_frames / h->smash_hold)) + 1.0F);
    hb->game = (hb->game & ~(u32)MELEE_HBG_UNSTALED) | ((u32)(s32)dmg & MELEE_HBG_UNSTALED);
    f32 m = stale_mul(w, e, h->attack_id);
    hb->damage = m != 1.0F ? dmg * m : dmg;
}

void melee_hitbox_set_damage(World *w, Entity *e, u32 id, u32 raw) { hitbox_damage(w, e, &e->hit.hb[id & 3], raw); }

// ref: ft_0881.c:ft_800892A0 — the same move again as a new instance (it stales once more)
void melee_new_attack_instance(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    s32 id = h->attack_id;
    h->attack_id = -1;   // set_move then takes it as a new move
    set_move(w, e, id);
}

// --- script ops (ref: ftaction.c) ------------------------------------------------------------------

static void place_hitbox(World *w, Entity *e, Hitbox *hb);

bool melee_hit_script_op(World *w, Entity *e, u32 op, const u32 *a, u32 n)
{
    MeleeHit *h = H(e);
    switch (op) {
    case MELEE_SOP_HITBOX: { // ref: ftAction_8007121C
        if (n < 25) return true;
        if (a[20] && h->thrown_owner < 0) return true;   // spawn_hitbox_skip.xF_b4: only while thrown
        u32 id = a[0] & 3;
        Hitbox *hb = &e->hit.hb[id];
        h->hb_world &= (u8)~(1u << id);   // the command sets the capsule's jobj and offset again
        if (hitbox_activate(&e->hit, id, (u8)a[1])) {
            // HitCapsule.victims_2 (phantom) follows victims_1: copied or cleared with it
            s32 same = -1;
            for (u32 i = 0; i < 4; i++)
                if (i != id && e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].group == hb->group) { same = (s32)i; break; }
            h->smash_frames = h->smash_frames;   // (no-op: keeps the field order readable)
            (void)same;
        }
        s32 bone = (s32)a[2];
        hb->bone = (s16)(a[3] ? melee_part_joint(w, e, bone) : bone);
        hb->shape = SM_SHAPE_SPHERE;
        // The tunable arguments (lab mode, melee_game.h): as decoded unless an edit or the match's pack names them.
        const bool tuned = n >= 27 && (w->params.n || sim_ofc(w)->pack || sm_param_on);   // (sm_param_on: lab mode notes the reads, the values are the same)
#define MVA(slot, i, sgn) (tuned ? melee_move_arg(w, e, a[26], (slot), a[i], (sgn)) : a[i])
        hitbox_damage(w, e, hb, MVA(MOVE_DAMAGE, 4, false));
        hb->radius = 0.003906f * (f32)MVA(MOVE_SIZE, 5, false);
        hb->offset = v3(0.003906f * (f32)(s32)MVA(MOVE_Z_OFFSET, 6, true), 0.003906f * (f32)(s32)MVA(MOVE_Y_OFFSET, 7, true),
                        0.003906f * (f32)(s32)MVA(MOVE_X_OFFSET, 8, true));
        hb->angle = (s16)MVA(MOVE_ANGLE, 9, false);
        hb->kbg = (f32)MVA(MOVE_KB_GROWTH, 10, false);
        hb->wkb = (f32)MVA(MOVE_KB_WEIGHT, 11, false);
        hb->bkb = (f32)MVA(MOVE_KB_BASE, 12, false);
        hb->element = (u8)a[13];
        hb->shield_damage = (f32)(s32)MVA(MOVE_SHIELD_DAMAGE, 14, true);
#undef MV
        hb->flags = (a[18] ? SM_HBF_AIR : 0) | (a[17] ? SM_HBF_GROUND : 0) | (a[22] ? SM_HBF_CLANK : 0) |
                    (a[23] ? SM_HBF_REBOUND : 0) | (hb->element == MELEE_EL_CATCH ? SM_HBF_GRAB : 0);
        hb->game = (hb->game & MELEE_HBG_UNSTALED) | MELEE_HBG_FIGHTERS | MELEE_HBG_X42B7 |
                   (a[24] ? MELEE_HBG_GRABBED_ONLY : 0) | (a[21] ? MELEE_HBG_IGNORE_SCALE : 0);
        hb->hitlag_mul = hb->sdi_mul = 1.0F;
        hb->move = h->attack_id;
        hb->instance = h->attack_instance;
        hb->part = (u8)a[15];                // sfx severity (ftColl_80078384 and the hit effect)
        hb->target = (u8)a[16];              // sfx kind
        // A hitbox made after Place this frame is placed at once (HSD_GObj_CurrentInvokedProc > 9).
        if (melee_world(w)->phase >= MELEE_PHASE_PLACE) place_hitbox(w, e, hb);
        if (h->smash_since_hitbox == -1.0F) h->smash_since_hitbox = 0.0F;   // ftCommon_80080484
        return true;
    }
    case MELEE_SOP_HITBOX_DAMAGE: // ref: ftAction_8007162C
        if (n >= 2) {
            u32 dmg = n >= 3 && (w->params.n || sim_ofc(w)->pack || sm_param_on) ? melee_move_arg(w, e, a[2], MOVE_DAMAGE, a[1], false) : a[1];
            hitbox_damage(w, e, &e->hit.hb[a[0] & 3], dmg);
        }
        return true;
    case MELEE_SOP_HITBOX_SIZE: // ref: ftAction_8007169C
        if (n >= 2) {
            u32 sz = n >= 3 && (w->params.n || sim_ofc(w)->pack || sm_param_on) ? melee_move_arg(w, e, a[2], MOVE_SIZE, a[1], false) : a[1];
            e->hit.hb[a[0] & 3].radius = 0.003906f * (f32)sz;
        }
        return true;
    case MELEE_SOP_HITBOX_FLAG: { // ref: ftAction_80071708
        if (n < 3) return true;
        Hitbox *hb = &e->hit.hb[a[0] & 3];
        u32 bit = a[1] == 0 ? MELEE_HBG_FIGHTERS : a[1] == 1 ? MELEE_HBG_X42B7 : 0;
        if (bit) hb->game = a[2] ? (hb->game | bit) : (hb->game & ~bit);
        return true;
    }
    case MELEE_SOP_HITBOX_REMOVE: // ref: ftAction_80071784 -> ftColl_8007AFC8
        if (n >= 1) e->hit.hb[a[0] & 3].state = SM_HB_OFF;
        return true;
    case MELEE_SOP_HITBOX_CLEAR: // ref: ftAction_800717D8 -> ftColl_8007AFF8
        hitbox_clear_all(&e->hit);
        return true;
    case MELEE_SOP_THROW_FLAG: { // ref: ftAction_800718A4 / 80071908 / 8007192C / 80071974
        if (n < 1 || (s32)a[0] < 0) return true;
        h->throw_flags |= 1 << a[0];
        if (n >= 2 && a[1]) h->cmd_timer = e->scripts[0].timer;
        return true;
    }
    case MELEE_SOP_BODY_STATE: // ref: ftAction_80071A14 -> ftColl_8007B62C
        if (n >= 1) melee_body_set(e, (s32)a[0]);
        return true;
    case MELEE_SOP_HURTBOX_ALL: // ref: ftAction_80071A58 -> ftColl_8007B0C0
        if (n >= 1) melee_hurt_set_all(e, (s32)a[0]);
        return true;
    case MELEE_SOP_HURTBOX_BONE: // ref: ftAction_80071A9C -> ftColl_8007B128 (the first hurtbox on the joint)
        if (n >= 2)
            for (u32 i = 0; i < e->hit.body.nhurt; i++)
                if (e->hit.hurt[i].bone == (s16)a[0]) { e->hit.hurt[i].state = (u8)(a[1] + 1); break; }
        return true;
    case MELEE_SOP_JAB_COMBO: // ref: ftAction_80071AE8 (x197C: a held item that says so)
        if (n >= 1 && !a[0]) h->jab_combo = 1;
        return true;
    case MELEE_SOP_JAB_RAPID: // ref: ftAction_80071B28
        if (n >= 1) h->jab_rapid = (u8)a[0];
        return true;
    case MELEE_SOP_THROW_HITBOX: { // ref: ftAction_80071E04 (Fighter.xDF4[idx])
        if (n < 9) return true;
        u32 i = a[0] & 1;
        MeleeThrowHit *t = &h->throw_hit[i];
        f32 dmg = (f32)a[1];
        if (h->smash_state == 3) dmg = dmg * (((h->smash_damage_mul - 1.0F) * (h->smash_frames / h->smash_hold)) + 1.0F);
        t->unstaled = (u32)(s32)dmg;
        f32 m = stale_mul(w, e, h->attack_id);
        t->damage = m != 1.0F ? dmg * m : dmg;
        t->angle = (s32)a[2];
        t->kbg = a[3];
        t->wkb = a[4];
        t->bkb = a[5];
        t->element = a[6];
        return true;
    }
    case MELEE_SOP_SELF_DAMAGE: // ref: ftAction_80072... (ftCommon: Fighter_TakeDamage)
        if (n >= 1) melee_take_damage(e, (f32)(s32)a[0]);
        return true;
    case MELEE_SOP_SMASH_CHARGE: // ref: ftAction (ftCo_800DEF38 family): frames, damage_rate/256
        if (n >= 3) melee_smash_charge_op(w, e, (s32)a[0], 0.003906f * (f32)a[1], (s32)a[2]);
        return true;
    default:
        return false;
    }
}

// --- Place (ref: fighter.c:Fighter_procCollPos -> ftColl_8007AE80 / ftColl_8007AD18) ---------------

static void place_hitbox(World *w, Entity *e, Hitbox *hb)
{
    if (hb->state == SM_HB_OFF) return;
    if (H(e)->hb_world & (1u << (hb - e->hit.hb))) return;   // a world-placed capsule (hb_off): its fighter's code places it
    Vec3 off = hb->offset;   // x43_b1 divides by Fighter.x34_scale.y, which is 1
    Vec3 p = hb->bone < 0 ? off : melee_joint_point(w, e, hb->bone, off);   // no joint: the offset is the position
    if (hb->state == SM_HB_NEW) {
        hb->pos = hb->pos_prev = p;
        hb->state = SM_HB_FIRST;
    } else {
        hb->state = SM_HB_SWEPT;
        hb->pos_prev = hb->pos;
        hb->pos = p;
    }
}

static const MeleeHurtDesc kBareHurt;   // a capsule set up anew with no offsets (melee_hurt_init_bare)

// The capsule i's description: the fighter's data, a bare one, or one set up with offsets (melee_hurt_init)
static MeleeHurtDesc hurt_desc(const Entity *e, const MeleeChar *c, u32 i)
{
    const MeleeHit *h = &melee_cext(e)->h;
    if ((h->hurt_off >> i) & 1) {
        MeleeHurtDesc d = kBareHurt;
        d.a = h->hurt_a;
        d.b = h->hurt_b;
        return d;
    }
    return (h->hurt_bare >> i) & 1 ? kBareHurt : c->hurt[i];
}

static void place_hurt(Entity *e, const MeleeChar *c, const MeleeMtx *mtx)
{
    for (u32 i = 0; i < e->hit.body.nhurt; i++) {
        Hurtbox *hu = &e->hit.hurt[i];
        MeleeHurtDesc dd = hurt_desc(e, c, i);
        const MeleeHurtDesc *d = &dd;
        s32 j = hu->bone >= 0 && hu->bone < c->skel.njoints ? hu->bone : 0;
        hu->pos = v3(mtx[j].m[0][3], mtx[j].m[1][3], mtx[j].m[2][3]);
        hu->a = (d->a.x == 0.0F && d->a.y == 0.0F && d->a.z == 0.0F) ? hu->pos : mskel_mtx_point(&mtx[j], d->a);
        hu->b = (d->b.x == 0.0F && d->b.y == 0.0F && d->b.z == 0.0F) ? hu->pos : mskel_mtx_point(&mtx[j], d->b);
    }
}

// The game computes a hurt capsule's ends lazily (skip_update_pos, cleared in procUpdate by
// ftColl_8007AF28 and by a hurt state reset, ftColl_8007B0C0): on its first test, and at the
// latest at the end of procCollResolve (ftCo_800A0DA4 -> lbColl_800083C4). The stored ends are
// what the probe reads. Place computes them all from its pose; one first touched after a motion
// change takes the pose then current.
static void hurt_touch(World *w, Entity *e, u32 i)
{
    MeleeHit *h = H(e);
    if (h->hurt_done & (1u << i)) return;
    h->hurt_done |= (u16)(1u << i);
    melee_dyn_hurt_seen(w, e, i);
    if (!h->pose_moved) return;
    const MeleeChar *c = melee_char(w, e);
    Hurtbox *hu = &e->hit.hurt[i];
    MeleeHurtDesc dd = hurt_desc(e, c, i);
    const MeleeHurtDesc *d = &dd;
    MeleeMtx m;
    melee_joint_mtx(w, e, hu->bone, &m);
    hu->pos = v3(m.m[0][3], m.m[1][3], m.m[2][3]);
    hu->a = (d->a.x == 0.0F && d->a.y == 0.0F && d->a.z == 0.0F) ? hu->pos : mskel_mtx_point(&m, d->a);
    hu->b = (d->b.x == 0.0F && d->b.y == 0.0F && d->b.z == 0.0F) ? hu->pos : mskel_mtx_point(&m, d->b);
}

static void refresh_hurt(World *w, Entity *e)
{
    for (u32 i = 0; i < e->hit.body.nhurt && i < SM_HURTBOXES; i++) hurt_touch(w, e, i);
}

static void rules_place(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        melee_item_place(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    melee_world(w)->phase = MELEE_PHASE_PLACE;
    melee_leg_ik(w, e);            // Fighter_procIK (phase 7)
    melee_catch_accessory(w, e);   // Fighter_procAccessory (phase 8)
    {
        const MeleeSpecials *sp = melee_specials(w, e);   // accessory2_cb / accessory3_cb (in hitlag)
        if (sp && sp->accessory2) sp->accessory2(w, e, H(e)->in_hitlag != 0);
    }
    // Fighter_procCollPos: accessory4_cb, outside hitlag
    if (!H(e)->in_hitlag && H(e)->cb_accessory4 >= MCB_SPECIAL) melee_specials_callback(w, e, H(e)->cb_accessory4, NULL);
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_ITEM_THROW_ACC) melee_item_throw_acc(w, e);
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_KIRBY_STAR_ACC) melee_kb_star_acc(w, e);
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_YOSHI_EGG_ACC) melee_yoshiegg_acc(w, e);
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_SHOT_ACC) melee_itco_shot_acc(w, e, melee_held_item(w, e));
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_LGUN_ACC) melee_itco_lgun_acc(w, e, melee_held_item(w, e));
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_FFLOWER_ACC) melee_fflower_acc(w, e);
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_SCOPE_RAPID_ACC) melee_scope_rapid_acc(w, e);
    else if (!H(e)->in_hitlag && H(e)->cb_accessory4 == MCB_SCOPE_FIRE_ACC) melee_scope_fire_acc(w, e);
    const MeleeChar *c = melee_char(w, e);
    MeleeMtx mtx[SM_MAX_BONES];
    melee_world_all(w, e, mtx);
    for (int i = 0; i < 4; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        if (H(e)->hb_world & (1u << i)) {
            // ref: ftColl_8007AD18 with a cleared jobj: the capsule's offset is its world centre
            Vec3 p = H(e)->hb_off[i];
            if (hb->state == SM_HB_NEW) {
                hb->pos = hb->pos_prev = p;
                hb->state = SM_HB_FIRST;
            } else {
                hb->state = SM_HB_SWEPT;
                hb->pos_prev = hb->pos;
                hb->pos = p;
            }
            continue;
        }
        s32 j = hb->bone >= 0 && hb->bone < c->skel.njoints ? hb->bone : 0;
        Vec3 off = hb->offset;
        if (hb->bone >= c->skel.njoints) {   // a part past the skeleton (the hookshot's tip)
            MeleeMtx vm;
            melee_joint_mtx(w, e, hb->bone, &vm);
            Vec3 vp = (off.x == 0.0F && off.y == 0.0F && off.z == 0.0F) ? v3(vm.m[0][3], vm.m[1][3], vm.m[2][3]) : mskel_mtx_point(&vm, off);
            if (hb->state == SM_HB_NEW) {
                hb->pos = hb->pos_prev = vp;
                hb->state = SM_HB_FIRST;
            } else {
                hb->state = SM_HB_SWEPT;
                hb->pos_prev = hb->pos;
                hb->pos = vp;
            }
            continue;
        }
        Vec3 p = (off.x == 0.0F && off.y == 0.0F && off.z == 0.0F) ? v3(mtx[j].m[0][3], mtx[j].m[1][3], mtx[j].m[2][3])
                                                                   : mskel_mtx_point(&mtx[j], off);
        if (hb->bone < 0) p = off;   // jobj NULL (ftColl_8007B8A8): the offset is the world position
        if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->state = SM_HB_SWEPT;
            hb->pos_prev = hb->pos;
            hb->pos = p;
        }
    }
    // Hurtboxes: the capsule's ends in world space (ref: lbColl_8000805C's lazy lb_8000B1CC).
    place_hurt(e, c, mtx);
    H(e)->hurt_done = 0;
    H(e)->pose_moved = 0;
    // The shield's position is computed by its first test of the frame (lbColl_80007BCC; the
    // guard states' physics clear skip_update_pos, ftColl_8007AEE0).
    H(e)->shield_done = 0;
    // A thrown fighter's own hitbox (ref: ft_07C1.c:ft_8007C224): not simulated yet (items and
    // fighters hit by a thrown fighter belong to a later scenario).
}

// --- geometry (ref: lb/lbcollision.c) ------------------------------------------------------------

static bool approx_zero(f32 x) { return x < 0.00001f && x > -0.00001f; }

// ref: lbColl_80005EBC: squared distance from c to segment a-b, and the segment parameter
static f32 seg_point_dist2(Vec3 a, Vec3 b, Vec3 c, f32 *t)
{
    Vec3 d1 = v3(b.x - a.x, b.y - a.y, b.z - a.z);
    Vec3 d2 = v3(a.x - c.x, a.y - c.y, a.z - c.z);
    f32 dd = d1.x * d1.x + d1.y * d1.y + d1.z * d1.z;
    f32 dp = d1.x * d2.x + d1.y * d2.y + d1.z * d2.z;
    f32 s = -dp / dd;
    if (s > 1.0F) s = 1.0F;
    else if (s < 0.0F) s = 0.0F;
    f32 x = d1.x * s + a.x - c.x, y = d1.y * s + a.y - c.y, z = d1.z * s + a.z - c.z;
    *t = s;
    return x * x + y * y + z * z;
}

// Broad phase shared by the capsule tests: the swept segment's box grown by r against two points.
static bool bbox_miss(Vec3 s0, Vec3 s1, Vec3 p, Vec3 q, f32 r)
{
    if (s0.x > s1.x) {
        if (s0.x + r < p.x && s0.x + r < q.x) return true;
        if (s1.x - r > p.x && s1.x - r > q.x) return true;
    } else {
        if (s0.x - r > p.x && s0.x - r > q.x) return true;
        if (s1.x + r < p.x && s1.x + r < q.x) return true;
    }
    if (s0.y > s1.y) {
        if (s0.y + r < p.y && s0.y + r < q.y) return true;
        if (s1.y - r > p.y && s1.y - r > q.y) return true;
    } else {
        if (s0.y - r > p.y && s0.y - r > q.y) return true;
        if (s1.y + r < p.y && s1.y + r < q.y) return true;
    }
    if (s0.z > s1.z) {
        if (s0.z + r < p.z && s0.z + r < q.z) return true;
        if (s1.z - r > p.z && s1.z - r > q.z) return true;
    } else {
        if (s0.z - r > p.z && s0.z - r > q.z) return true;
        if (s1.z + r < p.z && s1.z + r < q.z) return true;
    }
    return false;
}

// Closest points of segments a0-a1 and b0-b1 (the shared solve of lbColl_80006E58 / 80006094).
static void seg_closest(Vec3 a0, Vec3 a1, Vec3 b0, Vec3 b1, f32 *pa, f32 *pb)
{
    Vec3 d1 = v3(a1.x - a0.x, a1.y - a0.y, a1.z - a0.z);
    Vec3 d2 = v3(b1.x - b0.x, b1.y - b0.y, b1.z - b0.z);
    Vec3 r = v3(a0.x - b0.x, a0.y - b0.y, a0.z - b0.z);
    f32 aa = d1.z * d1.z + (d1.x * d1.x + d1.y * d1.y);
    f32 bb = d2.z * d2.z + (d2.x * d2.x + d2.y * d2.y);
    f32 ab = d1.z * d2.z + (d1.x * d2.x + d1.y * d2.y);
    f32 br = d2.z * r.z + (d2.x * r.x + d2.y * r.y);
    f32 ar = d1.z * r.z + (d1.x * r.x + d1.y * r.y);
    f32 den = aa * bb - ab * ab;
    f32 s, t;
    if (approx_zero(bb)) {
        if (approx_zero(aa)) {
            s = t = 0.0F;
        } else {
            t = 0.0F;
            s = -ar / aa;
            if (s > 1.0F) s = 1.0F;
            else if (s < 0.0F) s = 0.0F;
        }
    } else if (approx_zero(den)) {
        // parallel: the end of a nearer the middle of b, projected onto b
        Vec3 m = v3(0.5F * d2.x + b0.x, 0.5F * d2.y + b0.y, 0.5F * d2.z + b0.z);
        Vec3 u = v3(a0.x - m.x, a0.y - m.y, a0.z - m.z), v = v3(a1.x - m.x, a1.y - m.y, a1.z - m.z);
        f32 du = u.z * u.z + (u.x * u.x + u.y * u.y), dv = v.z * v.z + (v.x * v.x + v.y * v.y);
        Vec3 e = du < dv ? a0 : a1;
        s = du < dv ? 0.0F : 1.0F;
        f32 dot = d2.z * (b0.z - e.z) + (d2.x * (b0.x - e.x) + d2.y * (b0.y - e.y));
        t = -dot / bb;
        if (t > 1.0F) t = 1.0F;
        else if (t < 0.0F) t = 0.0F;
    } else {
        s = (ab * br - bb * ar) / den;
        t = (aa * br - ab * ar) / den;
        if (s > 1.0F || s < 0.0F || t > 1.0F || t < 0.0F) {
            f32 ta, tb, sa, sb, da, db;
            sa = s < 0.0F ? 0.0F : 1.0F;
            da = seg_point_dist2(b0, b1, s < 0.0F ? a0 : a1, &ta);
            tb = t < 0.0F ? 0.0F : 1.0F;
            db = seg_point_dist2(a0, a1, t < 0.0F ? b0 : b1, &sb);
            if (da < db) { s = sa; t = ta; }
            else { s = sb; t = tb; }
        }
    }
    *pa = s;
    *pb = t;
}

// ref: lbColl_80006E58: the swept hitbox (from h0 to h1, radius hr) against the capsule c0-c1 of
// radius cr in the space of `m` (the radius is measured there, so it scales with the joint); the
// overlap (Hitbox coll_distance) is returned through *overlap.
static bool test_capsule(Vec3 h0, Vec3 h1, f32 hr, Vec3 c0, Vec3 c1, f32 cr, const MeleeMtx *m, f32 broad,
                         f32 *overlap)
{
    if (bbox_miss(h0, h1, c0, c1, cr * broad + hr)) return false;
    f32 s, t;
    seg_closest(h0, h1, c0, c1, &s, &t);
    Vec3 hc = v3((h1.x - h0.x) * s + h0.x, (h1.y - h0.y) * s + h0.y, (h1.z - h0.z) * s + h0.z);
    Vec3 cc = v3((c1.x - c0.x) * t + c0.x, (c1.y - c0.y) * t + c0.y, (c1.z - c0.z) * t + c0.z);
    Vec3 d = v3(hc.x - cc.x, hc.y - cc.y, hc.z - cc.z);
    f32 dist = sm_sqrtf(d.z * d.z + (d.x * d.x + d.y * d.y));
    if (approx_zero(dist)) {
        *overlap = (hr + cr) - dist;
        return true;
    }
    MeleeMtx inv;
    mskel_mtx_inverse(m, &inv);
    Vec3 lh = mskel_mtx_point(&inv, hc), lc = mskel_mtx_point(&inv, cc);
    Vec3 ld = v3(lh.x - lc.x, lh.y - lc.y, lh.z - lc.z);
    f32 local = sm_sqrtf(ld.z * ld.z + (ld.x * ld.x + ld.y * ld.y));
    f32 scaled = (cr * dist) / local;
    f32 allowed = hr + scaled;
    *overlap = allowed - dist;
    return !(allowed < dist);
}

// The point of contact test_capsule's geometry names (lbColl_80006E58's hurt_coll_pos): on the capsule's
// surface toward the hitbox, the capsule's radius measured in the joint's space. Read-only: the hit
// sparks' position (melee_effect.h), never a gameplay input.
static Vec3 capsule_contact(Vec3 h0, Vec3 h1, Vec3 c0, Vec3 c1, f32 cr, const MeleeMtx *m)
{
    f32 s, t;
    seg_closest(h0, h1, c0, c1, &s, &t);
    Vec3 hc = v3((h1.x - h0.x) * s + h0.x, (h1.y - h0.y) * s + h0.y, (h1.z - h0.z) * s + h0.z);
    Vec3 cc = v3((c1.x - c0.x) * t + c0.x, (c1.y - c0.y) * t + c0.y, (c1.z - c0.z) * t + c0.z);
    Vec3 d = v3(hc.x - cc.x, hc.y - cc.y, hc.z - cc.z);
    f32 dist = sm_sqrtf(d.z * d.z + (d.x * d.x + d.y * d.y));
    if (approx_zero(dist)) return hc;
    MeleeMtx inv;
    mskel_mtx_inverse(m, &inv);
    Vec3 lh = mskel_mtx_point(&inv, hc), lc = mskel_mtx_point(&inv, cc);
    Vec3 ld = v3(lh.x - lc.x, lh.y - lc.y, lh.z - lc.z);
    f32 local = sm_sqrtf(ld.z * ld.z + (ld.x * ld.x + ld.y * ld.y));
    f32 scaled = local > 0.0F ? (cr * dist) / local : cr;
    f32 k = scaled / dist;
    return v3(cc.x + k * d.x, cc.y + k * d.y, cc.z + k * d.z);
}

Vec3 melee_capsule_contact(Vec3 h0, Vec3 h1, Vec3 c0, Vec3 c1, f32 cr, const MeleeMtx *m) { return capsule_contact(h0, h1, c0, c1, cr, m); }

// A hitbox's contact with one of a fighter's hurt capsules (a spark's position).
static Vec3 hurt_contact(const World *w, const Hitbox *hb, const Entity *vic, u32 hurt)
{
    if ((hb->game & MELEE_HBG_ITEMS_ONLY) || hurt >= vic->hit.body.nhurt) return hb->pos;
    const Hurtbox *hu = &vic->hit.hurt[hurt];
    MeleeMtx m;
    hurt_mtx(w, vic, hu->bone, &m);
    return capsule_contact(hb->pos_prev, hb->pos, hu->a, hu->b, hu->radius, &m);
}

// The midpoint of two swept hitboxes' closest points (ftColl_8007699C's clank spark). Read-only.
static Vec3 swept_mid(Vec3 a0, Vec3 a1, Vec3 b0, Vec3 b1)
{
    f32 s, t;
    seg_closest(a0, a1, b0, b1, &s, &t);
    Vec3 p = v3((a1.x - a0.x) * s + a0.x, (a1.y - a0.y) * s + a0.y, (a1.z - a0.z) * s + a0.z);
    Vec3 q = v3((b1.x - b0.x) * t + b0.x, (b1.y - b0.y) * t + b0.y, (b1.z - b0.z) * t + b0.z);
    return v3(0.5F * (p.x + q.x), 0.5F * (p.y + q.y), 0.5F * (p.z + q.z));
}

// ref: lbColl_80006094: two swept hitboxes (a0->a1 radius ra, b0->b1 radius rb) meet
static bool test_swept_pair(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb)
{
    f32 r = ra + rb;
    if (bbox_miss(a0, a1, b0, b1, r)) return false;
    f32 s, t;
    seg_closest(a0, a1, b0, b1, &s, &t);
    Vec3 p = v3((a1.x - a0.x) * s + a0.x, (a1.y - a0.y) * s + a0.y, (a1.z - a0.z) * s + a0.z);
    Vec3 q = v3((b1.x - b0.x) * t + b0.x, (b1.y - b0.y) * t + b0.y, (b1.z - b0.z) * t + b0.z);
    f32 x = p.x - q.x, y = p.y - q.y, z = p.z - q.z;
    return !(r * r < z * z + (x * x + y * y));
}

// --- detection hooks (ref: ftcoll.c:ftColl_80078C70 and the handlers it calls) ---------------------

// Fighter state that ftColl_80078C70 reads to skip a pair.
static bool can_target(World *w, const Entity *atk, const Entity *vic)
{
    (void)w;
    if (atk->kind != SM_KIND_FIGHTER || vic->kind != SM_KIND_FIGHTER) return false;
    const MeleeHit *ah = CH(atk);
    if (ah->thrown_owner >= 0) {
        if (vic->fighter.port == ah->thrown_team_owner) return false;   // the thrower's hitboxes and ours don't meet
        if (ah->thrown_owner == entity_index(w, vic)) return false;
        return true;
    }
    return atk->fighter.port != vic->fighter.port;
}

static bool hitbox_applies(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    (void)w;
    if (!(hb->game & MELEE_HBG_FIGHTERS) || (hb->game & MELEE_HBG_ITEMS_ONLY) || hb->element == MELEE_EL_CATCH) return false;
    if (!((hb->flags & SM_HBF_AIR) && vic->situation == SM_AIR) && !((hb->flags & SM_HBF_GROUND) && vic->situation == SM_GROUND))
        return false;
    // hit_grabbed_victim_only: only the fighter the attacker holds (once the grab resolved)
    const MeleeHit *ah = CH(atk);
    if ((hb->game & MELEE_HBG_GRABBED_ONLY) && ah->victim >= 0 && !ah->holding && ah->victim != entity_index(w, vic))
        return false;
    return true;
}

// ref: ftColl_80078C70's clank condition, then lbColl_80007AFC. `a` attacks, `b` is scanned.
static bool test_clank(World *w, const Entity *a, const Hitbox *ha, const Entity *b, const Hitbox *hb)
{
    if (!(ha->flags & SM_HBF_CLANK) || !(hb->flags & SM_HBF_CLANK)) return false;
    if (ha->element == MELEE_EL_INERT || hb->element == MELEE_EL_INERT) return false;
    if (CH(b)->victim >= 0 && CH(b)->holding) return false;                // x221B_b5
    if (CH(a)->victim == entity_index(w, b)) return false;                  // the attacker holds us
    return test_swept_pair(hb->pos_prev, hb->pos, hb->radius, ha->pos_prev, ha->pos, ha->radius);
}

// ref: ftcoll.c:updateClankDamage
static void clank_damage(Entity *e, const Hitbox *hb, s32 dmg, const World *w, Vec3 other, bool other_first)
{
    MeleeHit *h = H(e);
    if (dmg > h->clank) {
        h->clank = dmg;
        if ((hb->flags & SM_HBF_REBOUND) && e->situation == SM_GROUND) {
            h->rebound = (f32)dmg * CD(w, x3D0) + CD(w, x3D4);
            h->clank_dir = (other_first ? other.x > e->posture.pos.x : e->posture.pos.x < other.x) ? 1.0F : -1.0F;
        }
    }
}

static s32 env_dmg(f32 d) { return d != 0.0F ? ((s32)d ? (s32)d : 1) : 0; }

// ref: ftcoll.c:ftColl_8007699C (other = fp0, the attacker; self = fp1, the fighter scanned). One
// side of it: `self`'s hitbox (damage mine) against `other`'s (damage theirs); the tester (fp1) is the
// side the game handles first.
static void clank_side(World *w, Entity *self, const Hitbox *hs, u8 group_s, f32 mine, Entity *other, u8 group_o, f32 theirs,
                       bool tester, Vec3 mid, bool slash, Entity *sfx_on)
{
    s32 range = CD(w, x3CC);
    if ((s32)mine - range < (s32)theirs) {
        melee_gfx_at(w, self, 0x41C, mid, 0.0F, 0.0F);
        hitbox_record_group(&self->hit, group_s, (s8)entity_index(w, other), SM_REC_CLANK, group_o, MELEE_HIT_RECORDS);
        clank_damage(self, hs, env_dmg(mine), w, other->posture.pos, !tester);
        if (!tester && sfx_on) melee_sfx_clank(w, sfx_on, slash);   // ftColl_800784B4
    }
}

static void on_clank(World *w, Entity *other, u32 ho, Entity *self, u32 hs)
{
    Hitbox *h0 = &other->hit.hb[ho], *h1 = &self->hit.hb[hs];
    s8 oi = (s8)entity_index(w, other), si = (s8)entity_index(w, self);
    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, oi, si);
    if (ev) {
        ev->hitbox = (s8)ho;
        ev->other = (s8)hs;
        ev->damage = h0->damage;
        ev->game[0] = (s32)fbits(h1->damage);
    }
    Vec3 mid = melee_gfx_live(w) ? swept_mid(h1->pos_prev, h1->pos, h0->pos_prev, h0->pos) : v3(0, 0, 0);
    bool slash = h0->element == MELEE_EL_SLASH && h1->element == MELEE_EL_SLASH;
    clank_side(w, self, h1, h1->group, h1->damage, other, h0->group, h0->damage, true, mid, slash, self);
    clank_side(w, other, h0, h0->group, h0->damage, self, h1->group, h1->damage, false, mid, slash, self);
}

// The shield bubble's joint matrix, and its centre as the first test of the frame computes it
// (lbColl_80007BCC: shield_hit.skip_update_pos)
static void shield_place(World *w, const Entity *vic, MeleeMtx *m)
{
    const MeleeHit *vh = CH(vic);
    const MeleeChar *c = melee_char(w, vic);
    s32 j = vh->shield_bone >= 0 ? vh->shield_bone : c->shield_joint;
    if (j >= 0 && j == c->opt_att_part && c->opt_att_parent >= 0) {
        // Link's and Young Link's Wait bubble is on the optional part their OnLoad hangs on parts[x1] (MeleeChar.opt_att_*), an empty
        // root in our skeleton: its matrix is the parent's times the copied joint's own (its scale, Link's (2.24, 2.81, 1), Young Link's
        // (2.81, 3.44, 1), shapes the bubble in the capsule test; claim melee.link.passive-shield)
        MeleeMtx pm, lm;
        melee_joint_mtx(w, vic, c->opt_att_parent, &pm);
        mskel_srt_mtx(&lm, c->opt_att_s, c->opt_att_r, c->opt_att_t);
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 4; k++)
                m->m[r][k] = pm.m[r][0] * lm.m[0][k] + pm.m[r][1] * lm.m[1][k] + pm.m[r][2] * lm.m[2][k] + (k == 3 ? pm.m[r][3] : 0.0F);
    } else {
        melee_joint_mtx(w, vic, j, m);
    }
    if (!vh->shield_done) {
        Entity *v = (Entity *)vic;
        Vec3 off = vh->shield_off;
        v->hit.shield.pos = (off.x == 0.0F && off.y == 0.0F && off.z == 0.0F) ? v3(m->m[0][3], m->m[1][3], m->m[2][3])
                                                                            : mskel_mtx_point(m, off);
        if (flat_fighter(w, vic)) v->hit.shield.pos.z = vic->posture.pos.z;
        H(v)->shield_done = 1;
    }
    if (flat_fighter(w, vic)) hurt_mtx(w, vic, j, m);
}

// ref: ftcoll.c:ftColl_80078C70's shield branch (x221B_b3: from the front only; x221B_b4: only
// hitboxes with x42_b4), then lbColl_80007BCC at shield_hit (bone, offset)
// The hitbox's radius in a test: an item's is scaled by its own scale (lbColl_8000805C / lbColl_80007BCC take
// item->scl as the hit scale; a fighter's is its x34_scale.y, 1)
static f32 hit_radius(const World *w, const Entity *atk, const Hitbox *hb)
{
    if (atk->kind == SM_KIND_ARTICLE && atk->game == SM_GAME_MELEE) return hb->radius * melee_citem(atk)->scale.x;
    const f32 k = sm_wide_k_of(w->rules.wide);
    return k != 1.0F && atk->kind == SM_KIND_FIGHTER ? sm_wide_radius(k, hb->radius) : hb->radius;   // (the wide rule's approximation of an elongated hit shape)
}

static bool test_shield(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    const MeleeHit *vh = CH(vic);
    if (vh->shield_flags & MELEE_SHIELD_FRONT) {
        if (vic->posture.facing == -1 ? vic->posture.pos.x < atk->posture.pos.x : vic->posture.pos.x > atk->posture.pos.x)
            return false;
    }
    if ((vh->shield_flags & MELEE_SHIELD_B4) && !(hb->game & MELEE_HBG_X42B4)) return false;
    if (hb->game & MELEE_HBG_ITEMS_ONLY) return true;
    MeleeMtx m;
    shield_place(w, vic, &m);
    f32 ov;
    return test_capsule(hb->pos_prev, hb->pos, hit_radius(w, atk, hb), vic->hit.shield.pos, vic->hit.shield.pos,
                        CH(vic)->shield_size, &m, 20.0F, &ov);
}

// What the victim's side of a contact knows of its attacker: read from it (native), or from its
// XHit (across the boundary, sm_xhit.h). The attacker's own state is only ever written back through
// back_apply.
typedef struct MeleeAtk {
    const Entity *e;         // the attacker (its core fields only: posture, situation)
    s8 index, credit;        // its entity; the fighter a hit is credited to (a thrown fighter's thrower)
    s8 xg;                   // its XHit (World.xhits), -1 native
    u8 cross;                // another game's fighter
    u8 phantom_seen;         // this hitbox already phantomed the victim (HitCapsule.victims_2)
    u8 _pad[3];
} MeleeAtk;

static MeleeAtk atk_native(World *w, const Entity *atk, u32 i, const Entity *vic)
{
    const MeleeHit *ah = CH(atk);
    s8 ai = (s8)entity_index(w, atk), vi = (s8)entity_index(w, vic);
    MeleeAtk a = { atk, ai, ah->thrown_owner >= 0 ? (s8)ah->thrown_owner : ai, -1, 0, (ah->phantom[i] & (1u << vi)) != 0, { 0 } };
    return a;
}

// ftCommon_CalcHitlag as Melee gives an attacker of its own game for damage d (no crouch, no
// vibration), with a shield's minimum and the cap: what a cross-game attacker is told.
static s32 attacker_hitlag_mul(const World *w, s32 d, f32 min, f32 mul)
{
    f32 f = melee_calc_hitlag(w, d, -1, mul);
    if (f < min) f = min;
    if (f > CD(w, x194_unkHitLagFrames)) f = CD(w, x194_unkHitLagFrames);
    return (s32)f;
}

static s32 attacker_hitlag(const World *w, s32 d, f32 min) { return attacker_hitlag_mul(w, d, min, 1.0F); }

static void stale_push(World *w, Entity *atk, const Entity *vic);

// The attacker's side of a contact (the writes ftColl_80076CBC / 80076ED8 / 80078C70 make to fp0):
// its hitbox group's record, what it dealt, its phantom memory, its staling. Across the boundary
// the victim's game decided its hitlag and push (r->cross).
static void back_apply(World *w, Entity *atk, u32 i, Entity *vic, const XHitResult *r)
{
    MeleeHit *ah = H(atk);
    const Hitbox *hb = &atk->hit.hb[i];
    s8 vi = (s8)entity_index(w, vic);
    switch (r->contact) {
    case SM_XC_TOUCH:
        // an inert hitbox only notes the fighter it touched (unk_gobj; x221C_b5 on a shield) for its
        // owner's Resolve, whose callbacks read that fighter (another game's too: Raptor Boost's lunge needs only that
        // a fighter was touched, Peach Bomber's shield check reads its game first; the playtest 2026-12-31: Falcon's
        // side special passed through every other game's fighter)
        if (r->record == SM_REC_SHIELD) ah->x221C_b5 = 1;
        ah->unk_gobj = (u8)(vi + 1);
        break;
    case SM_XC_PHANTOM:
        for (u32 k = 0; k < 4; k++)
            if (atk->hit.hb[k].state != SM_HB_OFF && atk->hit.hb[k].group == hb->group) ah->phantom[k] |= 1u << vi;
        break;
    case SM_XC_HIT:
        hitbox_record_group(&atk->hit, hb->group, vi, SM_REC_HURT, 0, MELEE_HIT_RECORDS);
        if (r->cross) {
            if (r->dealt > ah->xg_dealt) ah->xg_dealt = r->dealt;
            if (r->hitlag > ah->xg_hitlag) ah->xg_hitlag = r->hitlag;
            if (r->counted) stale_push(w, atk, vic);   // the combo counter reads the victim: Melee's only
        } else {
            if (r->dealt > ah->dealt) ah->dealt = r->dealt;
            if (r->counted) melee_stale_push(w, atk, vic);
        }
        break;
    case SM_XC_SHIELD:
        hitbox_record_group(&atk->hit, hb->group, vi, SM_REC_SHIELD, 0, MELEE_HIT_RECORDS);
        if (r->cross) {
            if (r->hitlag > ah->xg_hitlag) ah->xg_hitlag = r->hitlag;
            if (r->dealt > ah->xg_shield) {
                ah->xg_shield = r->dealt;
                if (atk->situation == SM_GROUND) ah->xg_push_x = r->push_x;
            }
        } else if (r->dealt > ah->shield_dealt) {
            ah->shield_dealt = r->dealt;
            if (atk->situation == SM_GROUND) {
                ah->shield_push = r->native[0];
                ah->shield_push_dir = r->native[1];
            }
        }
        if (r->hitlag_min != 0.0F) ah->hitlag_min = r->hitlag_min;
        break;
    default:
        break;
    }
}

// ref: ftcoll.c:ftColl_80076CBC (fp0 = attacker, fp1 = the shielding fighter), the shielding
// fighter's side; what fp0 gets is left in *r
static void shield_contact(World *w, const MeleeAtk *a, const Hitbox *hb, u32 i, Entity *vic, XHitResult *r)
{
    MeleeHit *vh = H(vic);
    const Entity *atk = a->e;
    s8 vi = (s8)entity_index(w, vic);
    if (hb->element == MELEE_EL_INERT) {
        // ftColl_80078C70: an inert hitbox on a shield only marks the touch (x221C_b5, unk_gobj)
        r->contact = SM_XC_TOUCH;
        r->record = SM_REC_SHIELD;
        return;
    }
    r->contact = SM_XC_SHIELD;
    HitEvent *ev = hitlog_add(w, SM_HEV_SHIELD, a->index, vi);
    if (ev) {
        ev->hitbox = (s8)i;
        ev->damage = hb->damage;
        ev->game[0] = (s32)hb->shield_damage;
        ev->game[1] = (s32)fbits(vic->hit.shield.health);
        ev->xg = a->xg;
    }
    s32 d = env_dmg(hb->damage);
    r->dealt = d;
    r->native[0] = vh->lightshield * (f32)d;   // the attacker's shield push (on the ground)
    r->native[1] = vic->posture.pos.x > atk->posture.pos.x ? 1.0F : -1.0F;
    if (d > vh->shield_hit) {
        vh->shield_hit = d;
        vh->shield_hit_dir = vic->posture.pos.x > atk->posture.pos.x ? -1.0F : 1.0F;
        vh->shield_element = hb->element;
        vh->shield_attacker = a->index;
    }
    if (melee_gfx_live(w)) {   // ftColl_80076CBC: efSync_Spawn(1052 / 27) at hit->hurt_coll_pos
        Vec3 at = vic->hit.shield.pos;
        if (!(hb->game & MELEE_HBG_ITEMS_ONLY)) {
            MeleeMtx m;
            melee_joint_mtx(w, vic, vh->shield_bone >= 0 ? vh->shield_bone : melee_char(w, vic)->shield_joint, &m);
            at = capsule_contact(hb->pos_prev, hb->pos, vic->hit.shield.pos, vic->hit.shield.pos, vh->shield_size, &m);
        }
        melee_gfx_at(w, vic, vh->ps_window ? 27u : 0x41Cu, at, 0.0F, 0.0F);
    }
    if (!vh->ps_window) {
        s32 t = d + (s32)hb->shield_damage;
        vh->shield_taken += t < 0 ? 0 : t;
    } else {
        // the powershield (ref: ftCo_80094138, ftCo_800BFFD0(118)): no shield damage, a longer
        // window for the powershield's own reflect and the guard's release
        MV_I(vic, 0x1C) = CD(w, x2B8);     // mv.co.guard.x1C
        MV_F(vic, 0x10) = 0.0F;            // mv.co.guard.x10
    }
    if (vh->shield_unk0 != 0.0F) r->hitlag_min = vh->hitlag_min = vh->shield_unk0;   // x1964 from shield_unk0
    if (a->cross) {
        // another game's attacker: its hitlag and push as Melee gives its own (ftCommon_8007E2A4)
        r->hitlag = attacker_hitlag(w, d, vh->hitlag_min);
        if (r->native[0] != 0.0F) {
            f32 v = (r->native[0] * CD(w, x3E0)) + CD(w, x3E4);
            r->push_x = r->native[1] < 0.0F ? v : -v;
        }
    }
}

static void on_shield(World *w, Entity *atk, u32 i, Entity *vic)
{
    MeleeAtk a = atk_native(w, atk, i, vic);
    XHitResult r;
    memset(&r, 0, sizeof r);
    shield_contact(w, &a, &atk->hit.hb[i], i, vic, &r);
    back_apply(w, atk, i, vic, &r);
}

// ref: ftcoll.c:ftColl_80076ED8 (fp0 = attacker, fp1 = victim, hurt = the capsule touched), the
// victim's side; what fp0 gets is left in *r. True when the game's returns true: a hit, or a
// phantom's first touch (whose caller then plays the hit sound, melee_sound.c).
// ref: ftcoll.c:ftColl_80076640 (x221C_b4): the damage a fighter in hp armor takes after its hp wears down; false if all absorbed
static bool hp_armor_take(MeleeHit *vh, f32 *dmg)
{
    if (vh->hp_armor) {
        vh->hp_armor_hp -= *dmg;
        if (vh->hp_armor_hp < 0.0F) {
            *dmg = -vh->hp_armor_hp;
            vh->hp_armor = 0;
        }
    }
    return !vh->hp_armor;
}

static bool contact_v(World *w, const MeleeAtk *a, const Hitbox *hb, u32 i, Entity *vic, u32 hurt, f32 overlap,
                      XHitResult *r)
{
    MeleeHit *vh = H(vic);
    const Hurtbox *hu = &vic->hit.hurt[hurt];
    s8 ai = a->index, vi = (s8)entity_index(w, vic);
    bool phantom = overlap < CD(w, x7A8);
    // another game's hitbox keeps no phantom memory, so its tip is a miss (research/crossgame.md §4)
    if (phantom && a->cross) return false;
    HitEvent *ev = hitlog_add(w, SM_HEV_HIT, ai, vi);
    if (ev) {
        ev->hitbox = (s8)i;
        ev->other = (s8)hurt;
        ev->damage = hb->damage;
        ev->game[1] = phantom;
        ev->game[2] = (s32)fbits(overlap);
        ev->game[3] = hu->state;
        ev->xg = a->xg;
    }
    // ftColl_800765F0: holding someone else, or frozen, changes the damage taken
    f32 dmg = hb->damage;
    if (vh->victim >= 0 && !vh->holding && vh->victim != ai) dmg *= CD(w, x128);
    if (vic->sm.id == MS_DAMAGEICE) dmg *= CD(w, x714);
    dmg *= vh->dmg_scale;   // dmg.x182c_behavior
    bool normal = vic->hit.body.state == SM_HURT_NORMAL && vic->hit.body.timed == SM_HURT_NORMAL && hu->state == SM_HURT_NORMAL;
    if (phantom) {
        if (vh->damage_log_n == 0 && vh->phantom_frames == 0.0F && !a->phantom_seen) {
            f32 half = 0.5F * dmg;
            if (!(s32)half && dmg != 0.0F) half = 1.0F;
            r->contact = SM_XC_PHANTOM;   // the attacker's group remembers the victim (victims_2)
            if (normal) {
                if ((s32)half > vh->phantom_applied) vh->phantom_applied = (s32)half;
                if (ev) ev->game[0] = 2;   // a tip-log entry (ftColl_8007AB80)
                if (vh->phantom_log_n < MELEE_DMG_LOG) {
                    MeleeDmgEntry *d = &vh->phantom_log[vh->phantom_log_n++];
                    d->attacker = a->credit;
                    d->hitbox_owner = ai;
                    d->hitbox = (s8)i;
                    d->hurt = (s8)hurt;
                    u32 cnt = hb->game & MELEE_HBG_UNSTALED, len = cnt >> 1;
                    d->unstaled = (len == 0 && cnt != 0) ? 1 : len;
                    d->damage = half;
                    d->xg = a->xg;
                }
            }
            melee_sfx_play(w, vic, 85, 0x7F, 0x40);   // ftColl_80078488: the phantom's own sound
            return true;
        }
        return false;
    }
    vh->phantom_log_n = 0;   // dmg_log1_idx = 0
    s32 idmg = env_dmg(dmg);
    r->contact = SM_XC_HIT;   // the group's record, and the largest damage dealt
    r->dealt = idmg;
    if (!normal) {
        if (melee_gfx_live(w)) melee_gfx_at(w, vic, 0x41C, hurt_contact(w, hb, vic, hurt), 0.0F, 0.0F);
        return true;
    }
    if (!hp_armor_take(vh, &dmg)) {   // worn down by the stone's hp: no damage, no reaction, but the hit is staled
        r->counted = 1;
        return true;
    }
    vh->percent_temp += dmg;
    if (idmg > vh->applied) vh->applied = idmg;
    if (ev) ev->game[0] = 1;
    if (vh->damage_log_n < MELEE_DMG_LOG) {
        MeleeDmgEntry *d = &vh->damage_log[vh->damage_log_n++];
        d->attacker = a->credit;
        d->hitbox_owner = ai;
        d->hitbox = (s8)i;
        d->hurt = (s8)hurt;
        d->unstaled = hb->game & MELEE_HBG_UNSTALED;
        d->damage = hb->damage;
        d->xg = a->xg;
    }
    r->counted = 1;   // staleness and the combo counter (ftColl_8007891C)
    return true;
}

static bool contact(World *w, Entity *atk, u32 i, Entity *vic, u32 hurt, f32 overlap)
{
    MeleeAtk a = atk_native(w, atk, i, vic);
    XHitResult r;
    memset(&r, 0, sizeof r);
    bool ok = contact_v(w, &a, &atk->hit.hb[i], i, vic, hurt, overlap, &r);
    back_apply(w, atk, i, vic, &r);
    return ok;
}

// ref: ftcoll.c:ftColl_8007891C: staleness and the combo counter (ftColl_800763C0)
// The staling of a hit on another game's fighter (a throw's across the boundary): the queue only, as
// back_apply does (the combo counter is Melee's own victims').
void melee_stale_push_xg(World *w, Entity *atk, const Entity *vic) { stale_push(w, atk, vic); }

void melee_stale_push(World *w, Entity *atk, Entity *vic)
{
    MeleeHit *ah = H(atk);
    s8 vi = (s8)entity_index(w, vic);
    stale_push(w, atk, vic);
    if (atk == vic) return;
    if (ah->combo_victim < 0) {
        ah->combo_move = ah->attack_id;
        ah->combo_count = 1;
        ah->combo_victim = vi;
    } else if (ah->combo_victim == vi) {
        if (ah->attack_id != MOVE_DEFAULT && ah->combo_move == ah->attack_id) {
            ah->combo_count++;
            if ((s32)ah->combo_count >= CD(w, x4C4)) ah->combo_push = (u16)CD(w, x4D8);
        } else {
            ah->combo_count = 0;
            ah->combo_move = ah->attack_id;
        }
    }
}

// ref: ftcoll.c:ftColl_80076640 (damage without a hitbox: a throw's)
void melee_add_damage(Entity *vic, f32 dmg)
{
    MeleeHit *vh = H(vic);
    s32 idmg = env_dmg(dmg);
    if (!hp_armor_take(vh, &dmg)) return;
    vh->percent_temp += dmg;
    if (idmg > vh->applied) vh->applied = idmg;
}

// ref: ftcoll.c:ftColl_8007B868 (the fighter-wide hit status: 0 normal)
s32 melee_hit_status(const Entity *e)
{
    s32 s = e->hit.body.state - 1, t = e->hit.body.timed - 1;
    return s > t ? s : t;
}

// ref: ftCo_Damage.c:ftCo_Damage_CalcKnockback (crouch cancel, ice, smash charge, armor)
void melee_calc_knockback(const World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->kb == 0.0F) return;
    if (e->sm.id == MS_SQUAT || e->sm.id == MS_SQUATWAIT) h->kb *= CD(w, kb_squat_mul);
    if (e->sm.id == MS_DAMAGEICE) h->kb *= CD(w, kb_ice_mul);
    if (h->smash_state == 2) h->kb *= CD(w, kb_smashcharge_mul);
    // dmg.armor0 / armor1: Nana's (ftnana.c:ftNn_Init_OnDeath, ftIceClimberAttributes.xC8, at every
    // spawn); the other armors (metal, a move's) aren't simulated
    f32 armor0 = 0.0F;
    if (melee_char(w, e)->base.kind == MELEE_FT_NANA)
        armor0 = be_f32(data_ptr(world_data(w, SM_GAME_MELEE), melee_char(w, e)->ext_attr) + 0xC8);
    h->kb -= armor0 > h->armor1 ? armor0 : h->armor1;   // the larger of dmg.armor0 and dmg.armor1 (Yoshi's double jump)
    if (h->kb < CD(w, kb_min)) h->kb = CD(w, kb_min);
}

// ref: lbColl_8000805C then ftColl_80076ED8
static bool test_hurt(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic, const Hurtbox *hu)
{
    MeleeHit *vh = H((Entity *)vic);
    if (hu->state != SM_HURT_INTANGIBLE) {
        hurt_touch(w, (Entity *)vic, (u32)(hu - vic->hit.hurt));
        // lbColl_80007ECC / lbColl_8000805C: a flat fighter's (x34_scale.z != 1, Mr. Game & Watch) capsule ends are put on its
        // z (the x44_mtx path) when a hitbox tests them; the per-frame refresh (lbColl_800083C4) leaves them
        if (melee_char(w, vic)->base.kind == MELEE_FT_GAMEWATCH) {
            Hurtbox *m = &((Entity *)vic)->hit.hurt[hu - vic->hit.hurt];
            m->a.z = m->b.z = vic->posture.pos.z;
        }
    }
    if (hb->game & MELEE_HBG_ITEMS_ONLY) {
        vh->last_overlap = 5.0F;
        return true;
    }
    MeleeMtx m;
    hurt_mtx(w, vic, hu->bone, &m);
    return test_capsule(hb->pos_prev, hb->pos, hit_radius(w, atk, hb), hu->a, hu->b, hu->radius, &m, 3.0F,
                        &vh->last_overlap);
}

// ref: ftcoll.c:ftColl_80078C70: an inert hitbox (Peach Bomber's) only notes the fighter it
// touched (unk_gobj), for its owner's hurtbox_detect_cb in Resolve
static void on_hurt(World *w, Entity *atk, u32 i, Entity *vic, u32 hurt)
{
    // ftColl_80078C70: an inert hitbox deals nothing, it notes whom it touched (unk_gobj, read by
    // hurtbox_detect_cb in Resolve: Raptor Boost's catch)
    if (atk->hit.hb[i].element == MELEE_EL_INERT) {
        H(atk)->unk_gobj = (u8)(entity_index(w, vic) + 1);
        return;
    }
    if (contact(w, atk, i, vic, hurt, H(vic)->last_overlap)) {
        // ftColl_80078C70 -> the hit sound, played by the fighter hit (ftColl_80078384's test:
        // x1988, x198C or the capsule not taking hits plays the "tink")
        const Hitbox *hb = &atk->hit.hb[i];
        const HitBody *b = &vic->hit.body;
        bool tink = b->state != SM_HURT_NORMAL || b->timed != SM_HURT_NORMAL || vic->hit.hurt[hurt].state != SM_HURT_NORMAL;
        melee_sfx_hit(w, vic, hb->target, hb->part, tink);
    }
}

static bool shield_up(World *w, const Entity *vic)
{
    (void)w;
    return CH(vic)->shield_on != 0;
}

static const HitDetect kDetect = {
    .records = MELEE_HIT_RECORDS,
    .clank = 1,
    .clank_grounded_only = 1,
    .clank_later_only = 1,
    .can_target = can_target,
    .hitbox_applies = hitbox_applies,
    .test_clank = test_clank,
    .test_shield = test_shield,
    .test_hurt = test_hurt,
    .on_clank = on_clank,
    .on_shield = on_shield,
    .on_hurt = on_hurt,
    .shield_up = shield_up,
};

// --- the cross-game boundary (sm_xhit.h; research/crossgame.md §2) ------------------------------------
// Melee's side: its hitboxes described as XHits (ftColl_80078C70's attacker-side tests), what a foreign
// (or, in the loopback, a Melee) hitbox does to a Melee fighter (the handlers above, on the XHit), and
// what comes back to a Melee attacker (back_apply). Melee's element ids are the shared enum's first 17.

// An XHit as the Hitbox Melee's victim code reads: the attacker's own words when it is Melee's, else
// the shared fields (another game's element with no Melee meaning is a normal hit).
static void xg_decode(const XHit *x, Hitbox *hb)
{
    memset(hb, 0, sizeof *hb);
    bool own = x->game == SM_GAME_MELEE;
    hb->state = SM_HB_SWEPT;
    hb->shape = SM_SHAPE_SPHERE;
    hb->group = x->group;
    hb->element = x->element < SM_EL_COUNT ? (u8)x->element : MELEE_EL_NORMAL;
    hb->angle = x->angle;
    hb->flags = own ? x->native[2]
                    : ((x->flags & XHF_GROUND) ? SM_HBF_GROUND : 0) | ((x->flags & XHF_AIR) ? SM_HBF_AIR : 0) |
                          ((x->flags & XHF_CLANK) ? SM_HBF_CLANK : 0) | ((x->flags & XHF_REBOUND) ? SM_HBF_REBOUND : 0);
    hb->radius = x->radius;
    hb->damage = x->damage;
    hb->kbg = x->kbg;
    hb->bkb = x->bkb;
    hb->wkb = x->wkb;
    hb->shield_damage = x->shield_damage;
    hb->hitlag_mul = x->hitlag_mul;
    hb->sdi_mul = x->sdi_mul;
    hb->trip = x->trip;
    hb->game = own ? x->native[0] : (MELEE_HBG_FIGHTERS | ((u32)(s32)x->kb_damage & MELEE_HBG_UNSTALED));
    hb->part = own ? (u8)x->native[1] : 0;
    hb->target = own ? (u8)(x->native[1] >> 8) : 0;
    hb->pos = x->pos;
    hb->pos_prev = x->pos_prev;
}

// A damage log entry's hitbox: the attacker's own, or its XHit's (across the boundary).
static const Hitbox *entry_hitbox(World *w, const MeleeDmgEntry *d, Hitbox *tmp, const XHit **xh)
{
    *xh = d->xg >= 0 ? xg_get(w, d->xg) : NULL;
    if (*xh) {
        xg_decode(*xh, tmp);
        return tmp;
    }
    return &w->entities[d->hitbox_owner].hit.hb[d->hitbox];
}

// Knockback's d: the unstaled damage; another game's is its XHit's (Brawl's is staled, and not whole).
static f32 entry_kb_damage(const MeleeDmgEntry *d, const XHit *xh)
{
    return xh && xh->game != SM_GAME_MELEE ? xh->kb_damage : (f32)d->unstaled;
}

static u32 xg_item_out(World *w, const Entity *it, const Entity *t, XHit *out);
static void xg_item_back(World *w, Entity *it, const XHit *x, const XHitResult *r);

static u32 xg_out(World *w, const Entity *atk, const Entity *t, XHit *out)
{
    if (atk->kind == SM_KIND_ARTICLE && t->kind == SM_KIND_FIGHTER) return xg_item_out(w, atk, t, out);
    if (atk->kind != SM_KIND_FIGHTER || t->kind != SM_KIND_FIGHTER || !can_target(w, atk, t)) return 0;
    const MeleeHit *ah = CH(atk);
    s8 ai = (s8)entity_index(w, atk), ti = (s8)entity_index(w, t);
    s8 credit = ah->thrown_owner >= 0 ? (s8)ah->thrown_owner : ai;
    const Entity *ce = &w->entities[credit];
    u32 m = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &atk->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & SM_HBF_GRAB)) continue;
        if (!hitbox_applies(w, atk, hb, t) || !hitbox_may_hit(hb, ti)) continue;
        XHit *x = &out[i];
        memset(x, 0, sizeof *x);
        x->credit = credit;
        x->group = hb->group;
        x->element = hb->element;   // Melee's ids are the shared enum's
        x->angle = hb->angle;
        x->flags = ((hb->flags & SM_HBF_GROUND) ? XHF_GROUND : 0) | ((hb->flags & SM_HBF_AIR) ? XHF_AIR : 0) |
                   ((hb->flags & SM_HBF_REBOUND) ? XHF_REBOUND : 0) | (hb->element == MELEE_EL_INERT ? XHF_INERT : 0);
        // clanks: both hitboxes' clank flag, neither inert, and (Melee's rule, each side for itself) grounded
        if ((hb->flags & SM_HBF_CLANK) && hb->element != MELEE_EL_INERT && atk->situation == SM_GROUND) x->flags |= XHF_CLANK;
        if (ah->phantom[i] & (1u << ti)) x->flags |= XHF_PHANTOM_SEEN;
        if (ah->victim >= 0 && ah->holding) x->flags |= XHF_HOLDING;
        if (ah->victim == ti) x->flags |= XHF_HOLDS_TARGET;
        x->damage = hb->damage;
        x->kb_damage = (f32)(hb->game & MELEE_HBG_UNSTALED);
        x->kbg = hb->kbg;
        x->bkb = hb->bkb;
        x->wkb = hb->wkb;
        x->kb_mul = 1.0F;
        x->hitlag_mul = hb->hitlag_mul;
        x->sdi_mul = hb->sdi_mul;
        x->shield_damage = hb->shield_damage;
        x->dir = t->posture.pos.x > ce->posture.pos.x ? -1.0F : 1.0F;   // ftColl_8007A06C: by the credited fighter
        x->priority = hb->damage;
        x->pos = hb->pos;
        x->pos_prev = hb->pos_prev;
        x->radius = hb->radius;
        x->hitlag = attacker_hitlag(w, env_dmg(hb->damage), 0.0F);
        x->native[0] = hb->game;
        x->native[1] = (u32)hb->part | ((u32)hb->target << 8);
        x->native[2] = hb->flags;
        m |= 1u << i;
    }
    return m;
}

static void xg_back_hook(World *w, Entity *atk, const XHit *x, const XHitResult *r)
{
    if (atk->kind == SM_KIND_ARTICLE) {
        xg_item_back(w, atk, x, r);
        return;
    }
    if (x->hitbox < 0 || x->target < 0) return;
    back_apply(w, atk, (u32)x->hitbox, &w->entities[x->target], r);
}

static MeleeAtk atk_xg(World *w, const XHit *x, const Entity *vic)
{
    const Entity *atk = &w->entities[x->attacker];
    MeleeAtk a = { atk, x->attacker, x->credit, x->self, xg_cross(atk, vic), (x->flags & XHF_PHANTOM_SEEN) != 0, { 0 } };
    return a;
}

static bool xg_test_shield(World *w, Entity *vic, const XHit *x)
{
    Hitbox hb;
    xg_decode(x, &hb);
    return test_shield(w, &w->entities[x->attacker], &hb, vic);   // reads the attacker's position only
}

static bool xg_test_hurt(World *w, Entity *vic, const XHit *x, u32 hurt)
{
    Hitbox hb;
    xg_decode(x, &hb);
    return test_hurt(w, &w->entities[x->attacker], &hb, vic, &vic->hit.hurt[hurt]);
}

// test_clank on two XHits, `mine` the tester's (fp1). The game's asymmetric grab conditions hold for
// Melee pairs; between two games either side holding stops it.
static bool xg_test_clank(World *w, const XHit *mine, const XHit *theirs)
{
    (void)w;
    if ((mine->flags & XHF_HOLDING) || (theirs->flags & XHF_HOLDS_TARGET)) return false;
    if (mine->game != theirs->game && ((theirs->flags & XHF_HOLDING) || (mine->flags & XHF_HOLDS_TARGET))) return false;
    return test_swept_pair(mine->pos_prev, mine->pos, mine->radius, theirs->pos_prev, theirs->pos, theirs->radius);
}

static void xg_in(World *w, Entity *vic, const XHit *x, u8 kind, u32 hurt)
{
    Hitbox hb;
    xg_decode(x, &hb);
    MeleeAtk a = atk_xg(w, x, vic);
    XHitResult r;
    memset(&r, 0, sizeof r);
    if (kind == SM_XC_SHIELD) {
        shield_contact(w, &a, &hb, (u32)x->hitbox, vic, &r);
        xg_back(w, x, &r);
        return;
    }
    if (hb.element == MELEE_EL_INERT) {   // on_hurt: an inert hitbox's touch
        r.contact = SM_XC_TOUCH;
        r.record = SM_REC_HURT;
        xg_back(w, x, &r);
        return;
    }
    if (contact_v(w, &a, &hb, (u32)x->hitbox, vic, hurt, H(vic)->last_overlap, &r)) {
        const HitBody *b = &vic->hit.body;
        bool tink = b->state != SM_HURT_NORMAL || b->timed != SM_HURT_NORMAL || vic->hit.hurt[hurt].state != SM_HURT_NORMAL;
        // another game's hit sounds as its own game plays it (crossgame.md §2.13); the tink of an invincible body is this one's
        if (a.cross && !tink) xg_sound_hit(w, vic, x);
        else melee_sfx_hit(w, vic, hb.target, hb.part, tink);
    }
    if (a.cross && r.contact == SM_XC_HIT) {
        // the attacker's hitlag as Melee gives its own attacker (crossgame.md §2.6); none for a hitbox
        // without hitlag. xgame.hitlag LONGER: the victim takes the attacker game's own if longer.
        // (the pair's hitlag multiplier, xg.hit.hitlag_mul, as on the victim's own freeze through XHit.hitlag_mul; 1 by default)
        r.hitlag = (x->flags & XHF_NO_HITLAG) ? 0 : attacker_hitlag_mul(w, r.dealt, 0.0F, xg_hit_hitlag_mul(w, &w->entities[x->attacker], vic));
        if (w->rules.xg_hitlag == SM_XG_HITLAG_LONGER && r.counted && (f32)x->hitlag > H(vic)->hitlag_min)
            H(vic)->hitlag_min = (f32)x->hitlag;
    }
    xg_back(w, x, &r);
}

static void xg_clank(World *w, Entity *self, const XHit *mine, Entity *other, const XHit *theirs, bool tester)
{
    if (tester) {   // the game's single event, fp0 (the other) as the attacker
        HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, (s8)entity_index(w, other), (s8)entity_index(w, self));
        if (ev) {
            ev->hitbox = theirs->hitbox;
            ev->other = mine->hitbox;
            ev->damage = theirs->priority;
            ev->game[0] = (s32)fbits(mine->priority);
            ev->xg = theirs->self;
        }
    }
    const XHit *t = tester ? mine : theirs, *o = tester ? theirs : mine;   // fp1, fp0
    Vec3 mid = melee_gfx_live(w) ? swept_mid(t->pos_prev, t->pos, o->pos_prev, o->pos) : v3(0, 0, 0);
    bool slash = mine->element == SM_EL_SLASH && theirs->element == SM_EL_SLASH;
    // ftColl_800784B4's sound plays on fp1; across games the boundary plays the clank's one sound (crossgame.md §2.13)
    Entity *sfx_on = other->game != self->game ? NULL : tester ? self : other;
    clank_side(w, self, &self->hit.hb[mine->hitbox], mine->group, mine->priority, other, theirs->group, theirs->priority, tester,
               mid, slash, sfx_on);
}

static s32 xg_hitlag_left(const World *w, const Entity *e)
{
    (void)w;
    return e->fighter.hitlag;   // counts down at the start of a tick; it moves on the tick it reaches 0
}

// Another game's article turned by a Melee reflector (Fox's, a powershield's): the reflector's side of
// on_item_reflect (reflect_dir, for its cb_reflect in Resolve).
// Another game's article against Melee's reflector (test_reflect's capsule, its centre placed on its first test of the frame) and
// absorber (Fighter.absorb_hit, test_absorb's; on while absorb_on, absorbable shots, or reflectable ones with x2218_b7).
static u8 xg_test_reflect(World *w, Entity *vic, const XHit *x)
{
    if (vic->kind != SM_KIND_FIGHTER) return 0;
    MeleeHit *vh = H(vic);
    MeleeMtx m;
    f32 ov;
    if (vic->hit.reflect.mode && (x->flags & XHF_REFLECTABLE)) {
        Reflector *rf = &vic->hit.reflect;
        melee_joint_mtx(w, vic, rf->bone, &m);
        if (!vh->reflect_done) {
            rf->pos = mskel_mtx_point(&m, rf->offset);
            if (flat_fighter(w, vic)) rf->pos.z = vic->posture.pos.z;
            vh->reflect_done = 1;
        }
        hurt_mtx(w, vic, rf->bone, &m);
        if (test_capsule(x->pos_prev, x->pos, x->radius, rf->pos, rf->pos, rf->radius, &m, 20.0F, &ov)) return SM_RFL_REFLECT;
    }
    if (vh->absorb_on && ((x->flags & XHF_ABSORBABLE) || (vh->absorb_reflectables && (x->flags & XHF_REFLECTABLE)))) {
        melee_joint_mtx(w, vic, vh->absorb_bone, &m);
        if (!vh->absorb_done) {
            vh->absorb_pos = mskel_mtx_point(&m, vh->absorb_off);
            if (flat_fighter(w, vic)) vh->absorb_pos.z = vic->posture.pos.z;
            vh->absorb_done = 1;
        }
        hurt_mtx(w, vic, vh->absorb_bone, &m);
        if (test_capsule(x->pos_prev, x->pos, x->radius, vh->absorb_pos, vh->absorb_pos, vh->absorb_size, &m, 20.0F, &ov)) return SM_RFL_ABSORB;
    }
    return 0;
}

static void xg_reflected(World *w, Entity *e, const XHit *h, bool absorbed)
{
    if (h->attacker < 0) return;
    if (absorbed) {   // (on_item_absorb's fighter side: the side it came from, and an absorbable shot's damage for the heal)
        MeleeHit *vh = H(e);
        const Entity *a = &w->entities[h->attacker];
        vh->absorb_dir = e->posture.pos.x > a->posture.pos.x * xg_unit_ratio(w, a, e) ? -1.0F : 1.0F;
        if (h->flags & XHF_ABSORBABLE) {
            vh->absorb_damage += env_dmg(h->damage);
            vh->absorb_hits++;
        }
        return;
    }
    const Entity *a = &w->entities[h->attacker];
    f32 vx = a->kin.ch[KIN_SELF].x;
    H(e)->reflect_dir = vx != 0.0F ? (vx > 0.0F ? -1.0F : 1.0F)
                                   : (a->posture.pos.x * xg_unit_ratio(w, a, e) > e->posture.pos.x ? -1.0F : 1.0F);
}

// --- hit sounds across games (crossgame.md §2.13; cosmetic) ---------------------------------------------------------
// Melee's hit sound kinds (lbColl_803B9880's rows; the hitbox's sfx_kind, Hitbox.target) as the shared ones. The names are
// the ids' (claim melee.audio.hit-sfx-kinds): 1 punch, 2 kick, 3 slash, 4 coin, 5 the home-run bat, 6 the paper fan,
// 7 electric, 8 fire, 10 the turnip's thud; 0 and 9 play nothing; 11-13 are one fighter's or item's own.
static const u8 kSndOut[14] = { SM_SK_NONE, SM_SK_PUNCH, SM_SK_KICK, SM_SK_SLASH, SM_SK_COIN, SM_SK_BAT, SM_SK_FAN,
                                SM_SK_ELECTRIC, SM_SK_FIRE, SM_SK_NONE, SM_SK_HEAVY, SM_SK_PUNCH, SM_SK_PUNCH, SM_SK_PUNCH };
static u32 snd_in(u32 shared)
{
    switch (shared) {
    case SM_SK_KICK: return 2;
    case SM_SK_SLASH: return 3;
    case SM_SK_COIN: return 4;
    case SM_SK_BAT: return 5;
    case SM_SK_FAN: return 6;
    case SM_SK_ELECTRIC: case SM_SK_MAGIC: return 7;
    case SM_SK_FIRE: case SM_SK_BOMB: return 8;
    default: return 1;   // punch, and what Melee has no sound for (ice, water, heavy blows)
    }
}

// A fighter's or an item's hitbox (h->hitbox, read off its own entity this tick); a throw's hit (hitbox -1) has no kind
static const Hitbox *snd_hitbox(const Entity *atk, const XHit *h)
{
    return h->hitbox >= 0 && h->hitbox < SM_HITBOXES ? &atk->hit.hb[h->hitbox] : NULL;
}

static u32 xg_sound_kind(const World *w, const Entity *atk, const XHit *h)
{
    (void)w;
    const Hitbox *hb = snd_hitbox(atk, h);
    return hb && hb->target < 14 && hb->part < 3 ? xsnd(kSndOut[hb->target], hb->part) : 0;
}

static bool xg_play_hit(World *w, Entity *emitter, const Entity *atk, const XHit *h, bool native, u32 ks)
{
    if (native) {
        const Hitbox *hb = snd_hitbox(atk, h);
        return hb && melee_sfx_hit(w, emitter, hb->target, hb->part, false);   // ref: lbColl_80005BB0
    }
    u32 lv = xsnd_level(ks);
    return melee_sfx_hit(w, emitter, snd_in(xsnd_kind(ks)), lv > 2 ? 2 : lv, false);
}

// ref: ftColl_800784B4: two slashing hitboxes play one of 107-109, anything else 0x6A
static void xg_play_clank(World *w, Entity *e, const XHit *mine, const XHit *theirs)
{
    melee_sfx_clank(w, e, mine->element == SM_EL_SLASH && theirs->element == SM_EL_SLASH);
}

const XgRules kMeleeXgRules = {
    .sound_kind = xg_sound_kind,
    .play_hit = xg_play_hit,
    .play_clank = xg_play_clank,
    .clank_later_only = 1,
    .grab_priority = SM_XG_GRAB_WINS,   // (Fighter_procGrabColl runs before the hit detection)
    .articles = 1,
    .capturable = melee_xg_capturable,
    .capture = melee_xg_capture,
    .held = melee_xg_held,
    .thrown = melee_xg_thrown,
    .hold_anchor = melee_xg_hold_anchor,
    .pinned = melee_xg_pinned,
    .held_hit = melee_xg_held_hit,
    .release = melee_xg_release,
    .egg = melee_xg_egg,
    .hold_point = melee_xg_hold_point,
    .holding = melee_xg_holding,
    .let_go = melee_xg_let_go,
    .hold_timer = melee_xg_hold_timer,
    .reflected = xg_reflected,
    .test_reflect = xg_test_reflect,
    .out = xg_out,
    .back = xg_back_hook,
    .test_shield = xg_test_shield,
    .test_hurt = xg_test_hurt,
    .test_clank = xg_test_clank,
    .in = xg_in,
    .clank = xg_clank,
    .ledge_held = melee_ledge_held,
    .ledge_release = melee_ledge_release,
    .jostle_box = melee_jostle_box,
    .hitlag_left = xg_hitlag_left,
};

// --- items against fighters (ref: ftcoll.c:ftColl_8007925C and the handlers it calls) -------------

// (Melee's own items only: another game's article comes through the boundary, its XHit read instead)
static bool is_item(const World *w, s32 i) { return i >= 0 && i < w->nentities && w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_MELEE; }

// ItemCommonData (it_804D6D28): the velocity under which a hit's direction is by position
static f32 itco_f(const World *w, u32 off)
{
    const u8 *c = data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
    return be_f32(c + off);
}

// The item's hit direction (its xCB8 and the victim's): by its velocity, or by position when slow.
static f32 item_dir(const World *w, const Entity *it, const Entity *vic, u32 slow_off, bool victims)
{
    f32 vx = it->kin.ch[KIN_SELF].x;
    if (victims) {   // the victim's launch side (ftColl_8007A06C)
        if (sm_absf(vx) < itco_f(w, slow_off)) return vic->posture.pos.x > it->posture.pos.x ? -1.0F : 1.0F;
        return vx < 0.0F ? 1.0F : -1.0F;
    }
    // the item's own xCB8 (ftColl_80077688 / 80077C60)
    if (sm_absf(vx) < itco_f(w, slow_off)) return it->posture.pos.x > vic->posture.pos.x ? -1.0F : 1.0F;
    return vx < 0.0F ? -1.0F : 1.0F;
}

// HitEvent.game[MELEE_EV_ITEM]: an item attacker's id and owner, kept with the event because the
// item may be gone by the end of the frame: (Item.x1C & 0xFFFFFF) | (owner port + 1) << 24 | 1 << 30 (so an ownerless item 0, the
// first crate, is still named), 0 = none.
// (The core's HitEvent.owner carries the credited fighter for every game; this tag is the trace's.)
static s32 item_tag(World *w, const Entity *it)
{
    const Entity *o = melee_item_owner(w, it);
    s32 port = o ? o->fighter.port : -1;
    return (s32)((it->art.id & 0xFFFFFFu) | ((u32)(port + 1) << 24) | (1u << 30));
}

static HitEvent *item_event(World *w, u8 kind, Entity *it, u32 j, Entity *vic)
{
    HitEvent *ev = hitlog_add(w, kind, (s8)entity_index(w, it), (s8)entity_index(w, vic));
    if (ev) {
        ev->hitbox = (s8)j;
        ev->damage = it->hit.hb[j].damage;
        ev->game[MELEE_EV_ITEM] = item_tag(w, it);
    }
    return ev;
}

// ref: itcoll.c:it_8026FAC4 -> lbColl_80008688: an item hitbox group's record of `victim`. The
// modes that time the record (2 shield with x41_b6, 4 clank / 5 hit with x41_b5, 7 reflect, 8)
// give it the hitbox's rehit rate (x40_b4), after which it lapses (lbColl_80008A5C); the others
// keep it for good (a new record) or leave its timer (an existing one).
static void item_record(Entity *it, const Hitbox *src, s8 victim, u8 flag, u8 clank_group, bool timed)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &it->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->group != src->group) continue;
        u32 j;
        for (j = 0; j < MELEE_HIT_RECORDS; j++)
            if (hb->rec[j].victim == victim) break;
        bool found = j < MELEE_HIT_RECORDS;
        if (!found) {
            for (j = 0; j < MELEE_HIT_RECORDS; j++)
                if (hb->rec[j].victim < 0) break;
            if (j == MELEE_HIT_RECORDS) j = 0;
            hb->rec[j].victim = victim;
            hb->rec[j].flags = 0;
            hb->rec[j].rehit = 0;
        }
        hb->rec[j].flags |= flag;
        if (flag & SM_REC_CLANK) hb->rec[j].clank_group = clank_group;
        if (timed) hb->rec[j].rehit = hb->rehit;
    }
}

// ref: itcoll.c:it_8026FAC4: the record goes to every item of the same ignore id (itself included)
static void item_record_shared(World *w, Entity *it, const Hitbox *src, s8 victim, u8 flag, u8 clank_group, bool timed)
{
    u32 id = melee_item(it)->ignore_id;
    if (!id) {
        item_record(it, src, victim, flag, clank_group, timed);
        return;
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_MELEE && melee_item(o)->ignore_id == id)
            item_record(o, src, victim, flag, clank_group, timed);
    }
}

// ref: ftcoll.c:ftColl_80077464 (the item met the fighter's reflector)
static void on_item_reflect(World *w, Entity *it, u32 j, Entity *vic)
{
    Hitbox *hb = &it->hit.hb[j];
    MeleeItem *m = melee_item(it);
    MeleeHit *vh = H(vic);
    s8 vi = (s8)entity_index(w, vic);
    item_record_shared(w, it, hb, vi, SM_REC_REFLECT, 0, true);   // it_8026FAC4 mode 7
    item_event(w, SM_HEV_REFLECT, it, j, vic);
    s32 dmg = env_dmg(hb->damage);
    f32 vx = it->kin.ch[KIN_SELF].x;
    f32 hitdir = vx != 0.0F ? (vx > 0.0F ? -1.0F : 1.0F) : (it->posture.pos.x > vic->posture.pos.x ? -1.0F : 1.0F);
    m->reflect_dir = vic->posture.pos.x > it->posture.pos.x ? -1.0F : 1.0F;
    if (dmg > vic->hit.reflect.max_damage) {
        if (hb->game & MELEE_HBG_X41B5) {
            if (dmg > m->reflect_over) m->reflect_over = dmg;
        } else if (dmg > m->dmg_dealt) {
            m->dmg_dealt = dmg;
        }
        vh->reflect_over = dmg;
    } else {
        // recorded for the item's resolution (Item_80269F14 hands it over: article_hand_over)
        it->art.outcome |= SM_AOUT_REFLECT;
        it->art.by = entity_handle(w, vic);
        it->art.dmg_mul = vic->hit.reflect.dmg_mul;
        it->art.speed_mul = vic->hit.reflect.speed_mul;
        if (vic->hit.reflect.keep_owner) m->flags |= MIT_REFLECT_KEEP;
        if (vh->reflect_keep) m->flags |= MIT_KEEP_OWNER;   // x2218_b4 -> xDCC_b1
    }
    vh->reflect_dir = hitdir;
}

// ref: ftcoll.c:ftColl_80077688 (the item hit the fighter's shield)
static void on_item_shield(World *w, Entity *it, u32 j, Entity *vic)
{
    Hitbox *hb = &it->hit.hb[j];
    MeleeItem *m = melee_item(it);
    MeleeHit *vh = H(vic);
    s8 ii = (s8)entity_index(w, it), vi = (s8)entity_index(w, vic);
    item_record_shared(w, it, hb, vi, SM_REC_SHIELD, 0, (hb->game & MELEE_HBG_X41B6) != 0);   // mode 1 / 2
    HitEvent *ev = item_event(w, SM_HEV_SHIELD, it, j, vic);
    if (ev) {
        ev->game[0] = (s32)hb->shield_damage;
        ev->game[1] = (s32)fbits(vic->hit.shield.health);
    }
    s32 dmg = env_dmg(hb->damage);
    if (dmg > m->dmg_dealt) {
        m->shield_dmg = dmg;   // xC50
        if (vh->shield_unk0 != 0.0F) m->hitlag_floor = vh->shield_unk0;   // (item->xCC0 = fp->shield_unk1: the counter's 11 frames for the shot too)
        // xDCE_b5: the hitbox bounces off shields (x42_b3), unless this shield stops that (x221B_b2)
        bool no_bounce = (vh->shield_flags & MELEE_SHIELD_B2) != 0;
        m->flags &= ~(u32)MIT_SHIELD_BOUNCE;
        if (!no_bounce && (hb->game & MELEE_HBG_BOUNCE)) m->flags |= MIT_SHIELD_BOUNCE;
        m->victim = vi;
        m->out_dir = item_dir(w, it, vic, 0xD4, false);
        if (m->flags & MIT_SHIELD_BOUNCE) {
            // ref: lbColl_80007DD8 -> lbColl_800077A0: where the hitbox's sweep (pos_prev to pos)
            // first touches the shield sphere (radius: the shield's size through its joint's
            // matrix, plus the hitbox's), the outward normal there (xC58) and its angle to the
            // sweep (xC54); Item_80269DC8 bounces the item when that angle is under 90 + x degrees
            MeleeMtx sm;
            shield_place(w, vic, &sm);   // a fed contact hasn't run the shield test
            f32 dist = CH(vic)->shield_size *
                       sm_sqrtf(sm.m[0][0] * sm.m[0][0] + sm.m[1][0] * sm.m[1][0] + sm.m[2][0] * sm.m[2][0]);
            const MeleeArticle *ar = melee_item_article(w, it);
            f32 off = dist + hb->radius * (ar ? ar->scl : 1.0F);
            Vec3 a = vic->hit.shield.pos, b = hb->pos_prev;
            Vec3 cb = v3_sub(hb->pos, b), ba = v3_sub(b, a);
            if (cb.x != 0.0F || cb.y != 0.0F || cb.z != 0.0F) {
                f32 dcb = cb.x * cb.x + cb.y * cb.y + cb.z * cb.z, s = 0.0F;
                if (!(dcb < 0.00001F && dcb > -0.00001F)) {
                    f32 n0 = 2.0F * cb.x * ba.x + 2.0F * cb.y * ba.y + 2.0F * cb.z * ba.z;
                    f32 n1 = n0 * n0 - (4.0F * dcb * -(off * off - (ba.x * ba.x + ba.y * ba.y + ba.z * ba.z)));
                    if (n1 < 0.0F) n1 = 0.0F;
                    s = (-n0 - sm_sqrtf(n1)) / (2.0F * dcb);
                }
                Vec3 n = v3(s * cb.x + ba.x, s * cb.y + ba.y, s * cb.z + ba.z);
                f32 l = sm_sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
                m->shield_normal = l > 0.0F ? v3(n.x / l, n.y / l, n.z / l) : v3(0.0F, 0.0F, 0.0F);
                f32 ll = sm_sqrtf(m->shield_normal.x * m->shield_normal.x + m->shield_normal.y * m->shield_normal.y) *
                         sm_sqrtf(cb.x * cb.x + cb.y * cb.y);
                f32 cs = ll != 0.0F ? (m->shield_normal.x * cb.x + m->shield_normal.y * cb.y) / ll : 1.0F;
                if (cs > 1.0F) cs = 1.0F;
                if (cs < -1.0F) cs = -1.0F;
                m->shield_angle = ll != 0.0F ? melee_acosf(cs) : 0.0F;   // lbVector_AngleXY
            } else {
                m->shield_angle = (f32)MELEE_PI;
                m->shield_normal = v3(0.0F, 0.0F, 0.0F);
            }
            if (vh->shield_flags & MELEE_SHIELD_COUNTER) {
                // a counter's shield (x221B_b1) sends it off at x2D0 degrees, bounce forced (xDCE_b4)
                f32 r = CD(w, x2D0) * (f32)(MELEE_PI / 180.0);
                f32 cr = melee_cosf(r);
                m->shield_angle = 0.0F;
                m->shield_normal = v3(m->shield_normal.x >= 0.0F ? cr : -cr, melee_sinf(r), 0.0F);
                m->flags |= MIT_BOUNCE_FORCED;
            }
        }
    }
    // ref: ftcoll.c:ftColl_80077688: a counter's hitlag floor (shield_unk1, Marth's x60: 11) reaches an item's hitbox with x42_b4 (the probe: Marth's
    // counter stops 11 frames for any shot; claim melee.marth.counter-item-hitlag)
    if (vh->shield_unk0 != 0.0F && (hb->game & MELEE_HBG_X42B4)) vh->hitlag_min = vh->shield_unk0;
    s32 t = dmg + (s32)hb->shield_damage;
    vh->shield_taken += t < 0 ? 0 : t;
    if (dmg > vh->shield_hit) {
        vh->shield_hit = dmg;
        vh->shield_hit_dir = vic->posture.pos.x > it->posture.pos.x ? -1.0F : 1.0F;
        vh->shield_element = hb->element;
        vh->shield_attacker = ii;
    }
}

// ref: ftcoll.c:ftColl_80077970 (the item's hitbox j met the fighter's hitbox k)
static void on_item_clank(World *w, Entity *it, u32 j, Entity *vic, u32 k)
{
    Hitbox *ih = &it->hit.hb[j], *fh = &vic->hit.hb[k];
    MeleeItem *m = melee_item(it);
    s8 ii = (s8)entity_index(w, it), vi = (s8)entity_index(w, vic);
    HitEvent *ev = item_event(w, SM_HEV_CLANK, it, j, vic);
    if (ev) {
        ev->other = (s8)k;
        ev->game[0] = (s32)fbits(fh->damage);
    }
    s32 range = CD(w, x3CC);
    if ((s32)fh->damage - range < (s32)ih->damage) {
        hitbox_record_group(&vic->hit, fh->group, ii, SM_REC_CLANK, ih->group, MELEE_HIT_RECORDS);   // ftColl_80076808
        clank_damage(vic, fh, env_dmg(fh->damage), w, it->posture.pos, false);
    }
    if ((s32)ih->damage - range < (s32)fh->damage) {
        item_record_shared(w, it, ih, vi, SM_REC_CLANK, fh->group, (ih->game & MELEE_HBG_X41B5) != 0);   // mode 3 / 4
        s32 d = env_dmg(ih->damage);
        if (d > m->clank_dmg) {
            m->victim = vi;
            m->clank_dmg = d;
            m->out_dir = item_dir(w, it, vic, 0xD4, false);
        }
    }
}

// ref: plstale.c:plStale_UpdateStaleMovesFromItem (the owner's queue, the item's move instance)
static void item_stale_push(World *w, Entity *it, const Entity *vic)
{
    MeleeItem *m = melee_item(it);
    Entity *o = melee_item_owner(w, it);
    if (!o || o == vic || m->attack_id == MOVE_DEFAULT) return;
    StaleQueue *q = melee_stale_queue(w, o);
    for (int i = 0; i < MELEE_STALE; i++)
        if (q->e[i].move == m->attack_id && q->e[i].instance == (u16)m->attack_instance) return;
    q->e[q->next].move = m->attack_id;
    q->e[q->next].instance = (u16)m->attack_instance;
    q->next = (u8)(q->next == MELEE_STALE - 1 ? 0 : q->next + 1);
}

// ref: ftcoll.c:ftColl_80077C60 (the item's hitbox j touched hurtbox `hurt`); false stops the
// fighter's hurtbox loop without a hit (the item kinds here always hit)
static bool item_contact(World *w, Entity *it, u32 j, Entity *vic, u32 hurt, f32 overlap)
{
    Hitbox *hb = &it->hit.hb[j];
    MeleeItem *m = melee_item(it);
    MeleeHit *vh = H(vic);
    const Hurtbox *hu = &vic->hit.hurt[hurt];
    s8 ii = (s8)entity_index(w, it), vi = (s8)entity_index(w, vic);
    bool phantom = overlap < CD(w, x7A8);
    HitEvent *ev = item_event(w, SM_HEV_HIT, it, j, vic);
    if (ev) {
        ev->other = (s8)hurt;
        ev->game[1] = phantom;
        ev->game[2] = (s32)fbits(overlap);
        ev->game[3] = hu->state;
    }
    f32 raw = melee_item_hit_damage(w, it, hb);   // it_8026B1D4 (a thrown item adds a speed term)
    f32 dmg = raw;
    if (vh->victim >= 0 && !vh->holding) dmg *= CD(w, x128);
    if (vic->sm.id == MS_DAMAGEICE) dmg *= CD(w, x714);
    dmg *= vh->dmg_scale;   // dmg.x182c_behavior
    bool normal = vic->hit.body.state == SM_HURT_NORMAL && vic->hit.body.timed == SM_HURT_NORMAL && hu->state == SM_HURT_NORMAL;
    if (phantom) {
        if (vh->damage_log_n == 0 && vh->phantom_frames == 0.0F && !(m->phantom[j] & (1u << vi))) {
            for (s32 oi = 0; oi < w->nentities; oi++) {   // it_8026FC00: every item of the same ignore id
                Entity *o = &w->entities[oi];
                if (o != it && !(m->ignore_id && o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_MELEE &&
                                 melee_item(o)->ignore_id == m->ignore_id))
                    continue;
                for (u32 k = 0; k < 4; k++)
                    if (o->hit.hb[k].state != SM_HB_OFF && o->hit.hb[k].group == hb->group) melee_item(o)->phantom[k] |= 1u << vi;
            }
            if (normal) {
                s32 si = (s32)dmg;
                f32 half = 0.5F * (f32)si;
                if (!(s32)half && si != 0) half = 1.0F;
                s32 ri = (s32)raw;
                f32 hr = (f32)(ri / 2);
                if (hr == 0.0F && ri != 0) hr = 1.0F;
                if ((s32)half > vh->phantom_applied) vh->phantom_applied = (s32)half;
                if (ev) ev->game[0] = 2;
                if (vh->phantom_log_n < MELEE_DMG_LOG) {
                    MeleeDmgEntry *d = &vh->phantom_log[vh->phantom_log_n++];
                    d->attacker = d->hitbox_owner = ii;
                    d->hitbox = (s8)j;
                    d->hurt = (s8)hurt;
                    d->unstaled = (u32)hr;
                    d->damage = half;
                    d->xg = -1;
                }
            }
        }
        return true;
    }
    vh->phantom_log_n = 0;
    item_record_shared(w, it, hb, vi, SM_REC_HURT, 0, (hb->game & MELEE_HBG_X41B5) != 0);   // it_8026FAC4 mode 0 / 5
    if (dmg > (f32)m->dmg_dealt) {
        m->dmg_dealt = (s32)dmg;
        m->victim = vi;
        m->out_dir = item_dir(w, it, vic, 0xD4, false);
    }
    if (normal) {
        s32 cnt = env_dmg(dmg);
        if (!hp_armor_take(vh, &dmg)) {
            item_stale_push(w, it, vic);   // ftColl_80078998 follows the absorbed hit too
            return true;
        }
        vh->percent_temp += dmg;
        if (cnt > vh->applied) vh->applied = cnt;
        if (ev) ev->game[0] = 1;
        if (vh->damage_log_n < MELEE_DMG_LOG) {
            MeleeDmgEntry *d = &vh->damage_log[vh->damage_log_n++];
            d->attacker = d->hitbox_owner = ii;
            d->hitbox = (s8)j;
            d->hurt = (s8)hurt;
            d->unstaled = (u32)raw;   // size_of_xC = (size_t) raw_dmg
            d->damage = hb->damage;
            d->xg = -1;
        }
        item_stale_push(w, it, vic);   // ftColl_80078998 (the combo counter isn't kept for items)
    } else if (melee_gfx_live(w)) {
        melee_gfx_at(w, vic, 0x41C, hurt_contact(w, hb, vic, hurt), 0.0F, 0.0F);   // the invincible body's (no parent)
    }
    return true;
}

// ref: lbColl_80007BCC on Fighter.reflect_hit: the reflector bubble's centre is computed by its
// first test after the reflector states' physics asked for it (ftColl_8007AEF8)
static bool test_reflect(World *w, const Entity *it, const Hitbox *hb, Entity *vic)
{
    MeleeHit *vh = H(vic);
    MeleeMtx m;
    Reflector *rf = &vic->hit.reflect;
    melee_joint_mtx(w, vic, rf->bone, &m);   // fp->parts[ReflectDesc.x0_bone_id]
    if (!vh->reflect_done) {
        rf->pos = mskel_mtx_point(&m, rf->offset);
        if (flat_fighter(w, vic)) rf->pos.z = vic->posture.pos.z;
        vh->reflect_done = 1;
    }
    hurt_mtx(w, vic, rf->bone, &m);
    f32 ov;
    f32 r = hb->radius * melee_citem(it)->scale.x;   // hit->scale * item->scl
    return test_capsule(hb->pos_prev, hb->pos, r, rf->pos, rf->pos, rf->radius, &m, 20.0F, &ov);
}

// ref: lbColl_80007BCC on Fighter.absorb_hit: its centre is computed by its first test after the
// absorbing states' physics asked for it (ftColl_8007AF10)
static bool test_absorb(World *w, const Entity *it, const Hitbox *hb, Entity *vic)
{
    MeleeHit *vh = H(vic);
    MeleeMtx m;
    melee_joint_mtx(w, vic, vh->absorb_bone, &m);
    if (!vh->absorb_done) {
        vh->absorb_pos = mskel_mtx_point(&m, vh->absorb_off);
        if (flat_fighter(w, vic)) vh->absorb_pos.z = vic->posture.pos.z;
        vh->absorb_done = 1;
    }
    hurt_mtx(w, vic, vh->absorb_bone, &m);
    f32 ov;
    f32 r = hb->radius * melee_citem(it)->scale.x;
    return test_capsule(hb->pos_prev, hb->pos, r, vh->absorb_pos, vh->absorb_pos, vh->absorb_size, &m, 20.0F, &ov);
}

// ref: ftcoll.c:ftColl_8007925C's absorb branch: the item is recorded (it_8026FAC4 mode 6) and taken
// (xC90_absorbGObj: its absorbed logic in its Resolve); the fighter notes the side it came from and, for an
// absorbable one (x42_b0), its damage
static void on_item_absorb(World *w, Entity *it, u32 j, Entity *vic)
{
    Hitbox *hb = &it->hit.hb[j];
    MeleeHit *vh = H(vic);
    s8 vi = (s8)entity_index(w, vic);
    item_record_shared(w, it, hb, vi, SM_REC_ABSORB, 0, true);
    item_event(w, SM_HEV_ABSORB, it, j, vic);
    s32 dmg = env_dmg(hb->damage);
    it->art.outcome |= SM_AOUT_ABSORB;
    it->art.by = entity_handle(w, vic);
    vh->absorb_dir = vic->posture.pos.x > it->posture.pos.x ? -1.0F : 1.0F;
    if (!(hb->flags & SM_HBF_ABSORBABLE)) return;
    vh->absorb_damage += dmg;
    vh->absorb_hits++;
}

static bool item_applies(const Entity *it, const Hitbox *hb, const Entity *vic)
{
    if (hb->state == SM_HB_OFF || !(hb->game & MELEE_HBG_FIGHTERS)) return false;
    if (!((hb->flags & SM_HBF_AIR) && vic->situation == SM_AIR) && !((hb->flags & SM_HBF_GROUND) && vic->situation == SM_GROUND))
        return false;
    if ((hb->game & MELEE_HBG_FACING) && (f32)vic->posture.facing == melee_citem(it)->facing) return false;
    return true;
}

static int by_serial(const void *a, const void *b)
{
    u32 x = *(const u32 *)a >> 8, y = *(const u32 *)b >> 8;
    return x < y ? -1 : x > y;
}

// The items in their list order (spawn order, as HSD_GObjPLinkHead[ITEM] keeps them).
static u32 items_in_order(const World *w, u32 *out)
{
    u32 n = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_MELEE)
            out[n++] = (w->entities[i].art.id << 8) | (u32)i;
    qsort(out, n, sizeof out[0], by_serial);
    for (u32 k = 0; k < n; k++) out[k] &= 0xFF;
    return n;
}

// --- the boundary (sm_xhit.h): an item on another game's fighter ---------------------------------------------
// ftColl_8007925C's rules as XHits: a hitbox that hits fighters (item_applies), not on its owner's player,
// not recorded for the fighter; its damage as dealt, the raw damage as knockback's d; sent by its velocity (or
// position when slow: item_dir, in its units); a shield stops a shieldable one, a reflector turns a
// reflectable one. Phantom tips and clanks with the fighter's hitboxes don't cross.
static u32 xg_item_out(World *w, const Entity *it, const Entity *t, XHit *out)
{
    if (!is_item(w, entity_index(w, it)) || t->game == SM_GAME_MELEE) return 0;
    const Entity *o = melee_item_owner(w, it);
    s8 ti = (s8)entity_index(w, t);
    if ((o && o->fighter.port == t->fighter.port) || article_credit_port(w, entity_index(w, it)) == t->fighter.port) return 0;
    f32 k = xg_unit_ratio(w, t, it), tx = t->posture.pos.x * k, vx = it->kin.ch[KIN_SELF].x;
    u32 m = 0;
    for (u32 i = 0; i < 4; i++) {
        const Hitbox *hb = &it->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || !item_applies(it, hb, t) || !hitbox_may_hit(hb, ti)) continue;
        XHit *x = &out[i];
        memset(x, 0, sizeof *x);
        x->credit = (s8)article_credit(w, entity_index(w, it));
        x->group = hb->group;
        x->element = hb->element < SM_EL_COUNT ? hb->element : SM_EL_NORMAL;
        x->angle = hb->angle;
        x->flags = XHF_ARTICLE | ((hb->flags & SM_HBF_GROUND) ? XHF_GROUND : 0) | ((hb->flags & SM_HBF_AIR) ? XHF_AIR : 0) |
                   ((hb->game & MELEE_HBG_SHIELDABLE) ? XHF_SHIELDABLE : 0) | ((hb->flags & SM_HBF_REFLECTABLE) ? XHF_REFLECTABLE : 0) |
                   ((hb->flags & SM_HBF_ABSORBABLE) ? XHF_ABSORBABLE : 0);
        // (the damage item_contact deals its own victims: a thrown item adds its speed term, it_8026B1D4; the hitbox's alone left a
        // smash-thrown turnip at 2 on another game's fighter against 8 on Melee's)
        x->damage = x->kb_damage = x->priority = melee_item_hit_damage(w, it, hb);
        x->kbg = hb->kbg;
        x->bkb = hb->bkb;
        x->wkb = hb->wkb;
        x->kb_mul = x->hitlag_mul = x->sdi_mul = 1.0F;
        x->shield_damage = hb->shield_damage;
        // item_dir(.., 0x78, true): by its velocity, by position when slow
        x->dir = sm_absf(vx) < itco_f(w, 0x78) ? (tx > it->posture.pos.x ? -1.0F : 1.0F) : (vx < 0.0F ? 1.0F : -1.0F);
        x->pos = hb->pos;
        x->pos_prev = hb->pos_prev;
        x->radius = hb->radius * melee_citem(it)->scale.x;
        x->hitlag = attacker_hitlag(w, env_dmg(hb->damage), 0.0F);
        m |= 1u << i;
    }
    return m;
}

// What the other game decided for the item's hitbox: its record and the outcome its Resolve reads
// (item_contact's and on_item_shield's writes: dmg_dealt / shield_dmg, the victim, the side), staling its
// owner on a hit.
static void xg_item_back(World *w, Entity *it, const XHit *x, const XHitResult *r)
{
    if (x->hitbox < 0 || x->target < 0 || x->hitbox >= SM_HITBOXES) return;
    Hitbox *hb = &it->hit.hb[x->hitbox];
    MeleeItem *m = melee_item(it);
    const Entity *vic = &w->entities[x->target];
    f32 vx = it->kin.ch[KIN_SELF].x, tx = vic->posture.pos.x * xg_unit_ratio(w, vic, it);
    f32 side = sm_absf(vx) < itco_f(w, 0xD4) ? (it->posture.pos.x > tx ? -1.0F : 1.0F) : (vx < 0.0F ? -1.0F : 1.0F);
    s32 dmg = env_dmg(hb->damage);
    if (r->contact == SM_XC_HIT) {
        item_record(it, hb, x->target, SM_REC_HURT, 0, (hb->game & MELEE_HBG_X41B5) != 0);
        if (hb->damage > (f32)m->dmg_dealt) {
            m->dmg_dealt = (s32)hb->damage;
            m->victim = x->target;
            m->out_dir = side;
        }
        if (r->counted) item_stale_push(w, it, vic);
    } else if (r->contact == SM_XC_SHIELD) {
        item_record(it, hb, x->target, SM_REC_SHIELD, 0, (hb->game & MELEE_HBG_X41B6) != 0);
        if (dmg > m->dmg_dealt) {
            m->shield_dmg = dmg;
            m->flags &= ~(u32)MIT_SHIELD_BOUNCE;   // (no bounce off another game's shield)
            m->victim = x->target;
            m->out_dir = side;
        }
    }
}

void melee_item_detect_fighter(World *w, Entity *vic)
{
    MeleeHit *vh = H(vic);
    s8 vi = (s8)entity_index(w, vic);
    u32 order[SM_MAX_ENTITIES];
    u32 n = items_in_order(w, order);
    for (u32 k = 0; k < n; k++) {
        Entity *it = &w->entities[order[k]];
        const Entity *owner = melee_item_owner(w, it);
        if (owner && owner->fighter.port == vic->fighter.port && !(melee_citem(it)->flags & MIT_HITS_OWNER)) continue;   // ftLib_IsSamePlayer (xDCD_b5 off)
        if (hit_other_body_object(w, it, vic)) continue;   // (the player's other body's: research/crossgame.md §18.16)
        // the fighter's hitboxes that can clank with an item (x42_b5, against the item's situation)
        u32 own = 0;
        if (!(vh->victim >= 0 && vh->holding)) {
            for (u32 i = 0; i < 4; i++) {
                const Hitbox *fh = &vic->hit.hb[i];
                if (fh->state == SM_HB_OFF || (fh->game & MELEE_HBG_ITEMS_ONLY) || fh->element == MELEE_EL_CATCH ||
                    !(fh->game & MELEE_HBG_FIGHTERS))
                    continue;
                if (!((fh->flags & SM_HBF_AIR) && it->situation == SM_AIR) && !((fh->flags & SM_HBF_GROUND) && it->situation == SM_GROUND))
                    continue;
                if (!hitbox_may_hit(fh, (s8)order[k])) continue;
                own |= 1u << i;
            }
        }
        for (u32 j = 0; j < 4; j++) {
            Hitbox *hb = &it->hit.hb[j];
            if (!item_applies(it, hb, vic) || !hitbox_may_hit(hb, vi)) continue;
            if (hb->element != MELEE_EL_INERT && (hb->game & MELEE_HBG_X42B4)) {
                if (vic->hit.reflect.mode && (hb->flags & SM_HBF_REFLECTABLE) && test_reflect(w, it, hb, vic)) {
                    on_item_reflect(w, it, j, vic);
                    continue;
                }
                // the absorber (x2218_b6): absorbable items (x42_b0), or reflectable ones with x2218_b7
                if (vh->absorb_on && ((hb->flags & SM_HBF_ABSORBABLE) || (vh->absorb_reflectables && (hb->flags & SM_HBF_REFLECTABLE))) &&
                    test_absorb(w, it, hb, vic)) {
                    on_item_absorb(w, it, j, vic);
                    continue;
                }
            }
            if (own) {
                bool met = false;
                for (u32 i = 0; i < 4 && !met; i++) {
                    if (!(own & (1u << i))) continue;
                    Hitbox *fh = &vic->hit.hb[i];
                    if (hb->element == MELEE_EL_INERT || fh->element == MELEE_EL_INERT) continue;   // touches: none here
                    if (!(hb->flags & SM_HBF_CLANK) || !(fh->flags & SM_HBF_CLANK)) continue;
                    if (test_swept_pair(hb->pos_prev, hb->pos, hb->radius * melee_citem(it)->scale.x, fh->pos_prev, fh->pos, fh->radius)) {
                        on_item_clank(w, it, j, vic, i);
                        met = true;
                    }
                }
                if (met) continue;
            }
            if (hb->element != MELEE_EL_INERT && vh->shield_on && (hb->game & MELEE_HBG_SHIELDABLE)) {
                // (a front-only shield, x221B_b3, and x221B_b4 belong to special guards)
                if (test_shield(w, it, hb, vic)) {
                    on_item_shield(w, it, j, vic);
                    continue;
                }
            }
            if (hb->element == MELEE_EL_INERT) continue;   // touches (xDCE_b6): none here
            if (vic->hit.body.state == SM_HURT_INTANGIBLE || vic->hit.body.timed == SM_HURT_INTANGIBLE) continue;
            for (u32 h = 0; h < vic->hit.body.nhurt; h++) {
                const Hurtbox *hu = &vic->hit.hurt[h];
                if ((hb->game & MELEE_HBG_GRABBABLE) && !(hu->flags & SM_HURTF_GRABBABLE)) continue;
                if (hu->state == SM_HURT_INTANGIBLE) continue;
                if (!test_hurt(w, it, hb, vic, hu)) continue;
                if (item_contact(w, it, j, vic, h, vh->last_overlap)) {
                    // ftColl_8007925C: the hit sound, as a fighter's hitbox plays it (melee_sound.c)
                    const HitBody *b = &vic->hit.body;
                    bool tink = b->state != SM_HURT_NORMAL || b->timed != SM_HURT_NORMAL || hu->state != SM_HURT_NORMAL;
                    melee_sfx_hit(w, vic, hb->target, hb->part, tink);
                }
                break;
            }
        }
    }
}

// --- knockback (ref: ftcoll.c:ftColl_80079AB0, ftColl_8007A06C) --------------------------------

// The formula at percent p (the victim's whole percent plus the frame's damage)
static f32 knockback_p(const World *w, f32 kbg, f32 wkb, f32 bkb, f32 unstaled, f32 p, f32 weight)
{
    f32 wgt = weight * CD(w, xF4);
    f32 inner;
    if (wkb != 0.0F) {
        f32 x118 = CD(w, x118);
        inner = x118 * CD(w, x110) + CD(w, x114) * (x118 * wkb);
    } else {
        inner = CD(w, x110) * p + CD(w, x114) * (unstaled * p);
    }
    f32 xf8 = CD(w, xF8);
    f32 r = 1.0F * (1.0F * (1.0F * ((0.01F * kbg * (CD(w, x11C) * ((xf8 - ((wgt * xf8) / (1.0F + wgt))) * inner) +
                                                     CD(w, x120))) +
                                    bkb)));
    const f32 km = sm_rule_f(SM_P_RULE_KB_MUL, SM_PARAM_GAME_MELEE, (u32)w->tick);   // (rule.kb.mul: the rhythm fight's mode only; 1 the game's own)
    if (km != 1.0F) r *= km;
    if (r >= CD(w, x108)) r = CD(w, x108);
    return r;
}

static f32 knockback_w(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, f32 unstaled, f32 weight)
{
    s32 count = (s32)vic->fighter.percent;
    return knockback_p(w, kbg, wkb, bkb, unstaled, (f32)count + CH(vic)->percent_temp, weight);
}

f32 melee_knockback_at(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, f32 d, f32 percent_before, f32 damage)
{
    s32 count = (s32)percent_before;
    return knockback_p(w, kbg, wkb, bkb, d, (f32)count + damage, ATTR(w, vic, weight));
}

static f32 knockback(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, f32 unstaled)
{
    return knockback_w(w, vic, kbg, wkb, bkb, unstaled, ATTR(w, vic, weight));
}

f32 melee_knockback(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, u32 unstaled)
{
    return knockback(w, vic, kbg, wkb, bkb, (f32)unstaled);
}

// ref: ftcoll.c:ftColl_80079AB0 with an explicit weight (a throw's: ftCommonData.x10C)
f32 melee_knockback_weight(const World *w, const Entity *vic, f32 kbg, f32 wkb, f32 bkb, u32 unstaled, f32 weight)
{
    return knockback_w(w, vic, kbg, wkb, bkb, (f32)unstaled, weight);
}

// ref: ftColl_8007A06C over one of the victim's logs: the strongest entry decides the reaction
static void pick_strongest(World *w, Entity *vic, const MeleeDmgEntry *log, u32 n, bool phantom)
{
    if (n == 0) return;
    MeleeHit *vh = H(vic);
    f32 best = -1.0F;
    u32 bi = 0;
    for (u32 i = 0; i < n; i++) {
        Hitbox tmp;
        const XHit *xh;
        const Hitbox *hb = entry_hitbox(w, &log[i], &tmp, &xh);
        f32 kb = knockback(w, vic, hb->kbg, hb->wkb, hb->bkb, entry_kb_damage(&log[i], xh));
        // the spark of every entry of the real log (ftColl_8007A06C -> spawnHitEffect; cosmetic)
        if (!phantom && melee_gfx_live(w))
            melee_gfx_hit_spark(w, vic, hb->element, hb->part, hurt_contact(w, hb, vic, (u32)log[i].hurt), log[i].damage,
                                kb >= CD(w, x3F0));
        // equal knockback: the first logged (the lower port) wins; the tiebreak rule may draw
        if (kb > best || (kb == best && sm_tiebreak_prefer(w, log[bi].attacker, log[i].attacker, SM_TIE_TRAJECTORY))) {
            vh->x221C_b0 = !is_item(w, log[i].attacker) && vh->victim >= 0 && !vh->holding && vh->victim == log[i].attacker;
            best = kb;
            bi = i;
        }
    }
    const MeleeDmgEntry *d = &log[bi];
    const Entity *atk = &w->entities[d->attacker];
    Hitbox tmp;
    const XHit *xh;
    const Hitbox *hb = entry_hitbox(w, d, &tmp, &xh);
    // an item's by its velocity unless slow (it_804D6D28->x78_float), a fighter's by position (across
    // the boundary: the side its XHit names, the same test)
    f32 dir = is_item(w, d->attacker) ? item_dir(w, atk, vic, 0x78, true)
            : xh                      ? xh->dir
                                      : (vic->posture.pos.x > atk->posture.pos.x ? -1.0F : 1.0F);
    s32 angle = hb->angle;
    if (hb->angle == 0x16A) {   // 362: toward the point of contact
        const Hurtbox *hu = &vic->hit.hurt[d->hurt];
        Vec3 cp = hb->pos;    // the contact point is approximated by the hitbox centre
        f32 dx = 0.5F * (hu->a.x + hu->b.x) - cp.x, dy = 0.5F * (hu->a.y + hu->b.y) - cp.y;
        dir = dx < 0.0F ? 1.0F : -1.0F;
        f32 adx = dx < 0.0F ? -dx : dx;
        angle = adx < 1e-5F ? 0 : (s32)(melee_atanf(dy / adx) * 57.29578F);
    }
    if (phantom) {
        vh->phantom_kb = best;
        return;
    }
    vh->kb_dir = dir;
    vh->kb_angle = angle;
    vh->hurt_height = vic->hit.hurt[d->hurt].placement;
    vh->kb = best;
    vh->element = hb->element;
    vh->source = d->attacker;
    vh->hit_damage = d->damage;
    if (vh->element == MELEE_EL_ELECTRIC) vh->vibrate = CD(w, x1A4);
    // another game's hitbox brings its own hitlag multiplier (Brawl's), or none at all
    if (xh && xh->game != SM_GAME_MELEE) vh->vibrate = (xh->flags & XHF_NO_HITLAG) ? 0.0F : vh->vibrate * xh->hitlag_mul;
}

// Oracle feeding (ARCHITECTURE §5.1): "hit.contacts" serves the tick's traced contacts on this
// victim instead of detecting them, so resolution is tested apart from detection and geometry.
// Fed contacts: which hurt capsules the game's tests computed (their stored ends keep the pose of
// the test). A hitbox that could test us went through the capsules in order up to the one it hit,
// or through all of them when it hit nothing; one that met the shield or clanked tested none.
static bool fed_phantom(const World *w, const MeleeContactFeed *feed, u32 k)
{
    return feed->c[k].kind == SM_HEV_HIT && bitsf(feed->ov[k]) < CD(w, x7A8);
}

static void fed_touches(World *w, Entity *e, const MeleeContactFeed *feed)
{
    if (e->hit.body.state == SM_HURT_INTANGIBLE || e->hit.body.timed == SM_HURT_INTANGIBLE) return;
    s8 vi = (s8)entity_index(w, e);
    for (s32 ai = 0; ai < w->nentities; ai++) {
        const Entity *a = &w->entities[ai];
        if (ai == vi || a->kind != SM_KIND_FIGHTER || !can_target(w, a, e)) continue;
        u32 groups_met = 0;   // a contact records the hitbox's group: its other hitboxes stop testing us
        for (u32 i = 0; i < SM_HITBOXES && i < 4; i++) {
            const Hitbox *hb = &a->hit.hb[i];
            if (hb->state == SM_HB_OFF || !hitbox_applies(w, a, hb, e) || !hitbox_may_hit(hb, vi)) continue;
            if (groups_met & (1u << (hb->group & 31))) continue;
            s32 last = (s32)e->hit.body.nhurt - 1;
            for (u32 k = 0; k < feed->n && k < MELEE_FEED_CONTACTS; k++) {
                if (feed->c[k].attacker != ai || ((u32)feed->c[k].hitbox & 3) != i) continue;
                last = feed->c[k].kind == SM_HEV_HIT ? feed->c[k].other : -1;
                // a phantom (tip) contact doesn't record the group: its other hitboxes go on testing us
                // (as hit_contact: only SM_XC_HIT records it)
                if (!fed_phantom(w, feed, k)) groups_met |= 1u << (hb->group & 31);
                break;
            }
            for (s32 k = 0; k <= last && k < (s32)e->hit.body.nhurt; k++)
                if (e->hit.hurt[k].state != SM_HURT_INTANGIBLE) hurt_touch(w, e, (u32)k);
        }
    }
    // the items' tests (ftColl_8007925C): each hitbox goes through the capsules up to its hit, or
    // through all of them when it met nothing; one that was reflected, clanked or shielded, none
    u32 order[SM_MAX_ENTITIES];
    u32 n = items_in_order(w, order);
    // an item with an ignore id records its contact on every item of that id (it_8026FAC4): the ones tested after it
    // in this pass skip us, as the game's do
    struct { u32 id, groups; } streams[8];
    u32 nstreams = 0;
    for (u32 q = 0; q < n; q++) {
        s32 ai = (s32)order[q];
        const Entity *it = &w->entities[ai];
        const Entity *owner = melee_item_owner(w, it);
        if (owner && owner->fighter.port == e->fighter.port && !(melee_citem(it)->flags & MIT_HITS_OWNER)) continue;
        if (hit_other_body_object(w, it, e)) continue;
        u32 groups_met = 0;   // a contact records the hitbox's group: its other hitboxes skip us
        u32 sid = melee_citem(it)->ignore_id;
        for (u32 i = 0; i < 4; i++) {
            const Hitbox *hb = &it->hit.hb[i];
            if (!item_applies(it, hb, e) || !hitbox_may_hit(hb, vi) || hb->element == MELEE_EL_INERT) continue;
            if (groups_met & (1u << (hb->group & 31))) continue;
            bool stream_skip = false;
            if (sid)
                for (u32 k = 0; k < nstreams; k++)
                    if (streams[k].id == sid && (streams[k].groups & (1u << (hb->group & 31)))) stream_skip = true;
            if (stream_skip) continue;
            s32 last = (s32)e->hit.body.nhurt - 1;
            for (u32 k = 0; k < feed->n && k < MELEE_FEED_CONTACTS; k++) {
                if (feed->c[k].attacker != ai || ((u32)feed->c[k].hitbox & 3) != i) continue;
                last = feed->c[k].kind == SM_HEV_HIT ? feed->c[k].other : -1;
                // a phantom (tip) contact doesn't record the group: its other hitboxes go on testing us
                // (as hit_contact: only SM_XC_HIT records it)
                if (!fed_phantom(w, feed, k)) {
                    groups_met |= 1u << (hb->group & 31);
                    if (sid) {
                        u32 j;
                        for (j = 0; j < nstreams; j++)
                            if (streams[j].id == sid) break;
                        if (j == nstreams && nstreams < SM_ARRAY_COUNT(streams)) streams[nstreams++] = (typeof(streams[0])){ sid, 0 };
                        if (j < nstreams) streams[j].groups |= 1u << (hb->group & 31);
                    }
                }
                break;
            }
            for (s32 k = 0; k <= last && k < (s32)e->hit.body.nhurt; k++)
                if (e->hit.hurt[k].state != SM_HURT_INTANGIBLE) hurt_touch(w, e, (u32)k);
        }
    }
}

static void rules_detect(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        melee_world(w)->phase = MELEE_PHASE_DETECT;
        melee_item_detect(w, e);   // Item_80269C5C (proc 13, after the fighters'): melee_itemhit.c
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    melee_world(w)->phase = MELEE_PHASE_DETECT;
    MeleeHit *h = H(e);
    if (h->dead) return;   // Fighter_procAttackColl: not while x2219_b1 (dead, reviving)
    h->damage_log_n = 0;   // ftColl_800765E0
    MeleeContactFeed feed;
    if (oracle(w, e, "hit.contacts", &feed, sizeof feed)) {
        // item attackers by id, in this World (one spawned and ended this tick exists only here)
        u32 n = 0;
        for (u32 i = 0; i < feed.n && i < MELEE_FEED_CONTACTS; i++) {
            if (feed.item[i] >= 0) {
                s32 ai = -1;
                for (s32 k = 0; k < w->nentities; k++)
                    if (w->entities[k].kind == SM_KIND_ARTICLE && w->entities[k].art.id == (u32)feed.item[i]) ai = k;
                if (ai < 0) continue;   // an item the engine doesn't simulate
                feed.c[i].attacker = (s8)ai;
            }
            feed.c[n] = feed.c[i];
            feed.ov[n] = feed.ov[i];
            feed.item[n] = feed.item[i];
            n++;
        }
        feed.n = n;
        fed_touches(w, e, &feed);
        // a flat fighter's capsules a live hostile item hitbox tests are put on its z (test_hurt does it unfed)
        if (melee_char(w, e)->base.kind == MELEE_FT_GAMEWATCH && feed.n == 0 && e->hit.body.state == SM_HURT_NORMAL && e->hit.body.timed == SM_HURT_NORMAL) {
            bool tested = false;
            for (s32 k = 0; k < w->nentities && !tested; k++) {
                const Entity *it = &w->entities[k];
                if (it->kind != SM_KIND_ARTICLE || it->game != SM_GAME_MELEE) continue;
                const Entity *own = melee_item_owner(w, it);
                if (own && own->fighter.port == e->fighter.port) continue;
                for (u32 j = 0; j < 4; j++)
                    if (item_applies(it, &it->hit.hb[j], e)) tested = true;
            }
            for (u32 i = 0; tested && i < e->hit.body.nhurt && i < SM_HURTBOXES; i++)
                if (e->hit.hurt[i].state != SM_HURT_INTANGIBLE) e->hit.hurt[i].a.z = e->hit.hurt[i].b.z = e->posture.pos.z;
        }
        // the fighters' contacts (ftColl_80078C70) come before the items' (ftColl_8007925C)
        for (int pass = 0; pass < 2; pass++) {
            for (u32 i = 0; i < feed.n && i < MELEE_FEED_CONTACTS; i++) {
                Entity *atk = &w->entities[feed.c[i].attacker];
                bool item = atk->kind == SM_KIND_ARTICLE;
                if (item != (pass == 1)) continue;
                u32 hb = (u32)feed.c[i].hitbox & 3;
                u8 kind = feed.c[i].kind;
                if (item) {
                    if (kind == SM_HEV_HIT) item_contact(w, atk, hb, e, (u32)feed.c[i].other, bitsf(feed.ov[i]));
                    else if (kind == SM_HEV_SHIELD) on_item_shield(w, atk, hb, e);
                    else if (kind == SM_HEV_CLANK) on_item_clank(w, atk, hb, e, (u32)feed.c[i].other & 3);
                    else if (kind == SM_HEV_REFLECT) on_item_reflect(w, atk, hb, e);
                    else if (kind == SM_HEV_ABSORB) on_item_absorb(w, atk, hb, e);
                    continue;
                }
                if (kind == SM_HEV_HIT) contact(w, atk, hb, e, (u32)feed.c[i].other, bitsf(feed.ov[i]));
                else if (kind == SM_HEV_SHIELD) on_shield(w, atk, hb, e);
                else if (kind == SM_HEV_CLANK) on_clank(w, atk, hb, e, (u32)feed.c[i].other & 3);
                else if (kind == MELEE_HEV_DETECT) H(atk)->unk_gobj = (u8)(entity_index(w, e) + 1);
            }
        }
    } else {
        hit_detect_victim(w, e, &kDetect);
        melee_item_detect_fighter(w, e);
    }
    // ftColl_8007AB48 / 8007AB80
    pick_strongest(w, e, h->damage_log, h->damage_log_n, false);
    h->phantom_kb = 0.0F;
    pick_strongest(w, e, h->phantom_log, h->phantom_log_n, true);
    melee_flower_detect(w, e);   // ftColl_8007BBCC -> ftCommon_8007FC7C
}

// --- Grab (ref: fighter.c:Fighter_procGrabColl, ftColl_80078A2C) -----------------------------------

static void rules_grab(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    melee_world(w)->phase = MELEE_PHASE_GRAB;
    MeleeHit *h = H(e);
    if (!h->grab_enabled) return;
    h->victim = -1;
    h->grab_dist = 3.40282347e+38F;   // F32_MAX
    s8 me = (s8)entity_index(w, e);
    for (s32 oi = 0; oi < w->nentities; oi++) {
        Entity *o = &w->entities[oi];
        if (oi == me || o->kind != SM_KIND_FIGHTER || o->fighter.port == e->fighter.port) continue;
        if (!entity_peer(o, e)) {
            // another game's fighter, or this game's on the other side of a split (sm_xhit.h): its game answers for its body; the common grab and
            // Egg Lay's tongue only (the other command grabs' callbacks read their victim as Melee's)
            const bool common = h->cb_grab == MCB_CATCH_GRAB && h->cb_grabbed == MCB_CAPTURE_GRABBED;   // (Egg Lay's tongue too: melee_ft_yoshi_lay.c)
            if ((!common && !melee_ys_lay_grab(h->cb_grab)) || !xg_grab_crossing(w, e, o)) continue;
            for (int i = 0; i < 4; i++) {
                Hitbox *hb = &e->hit.hb[i];
                if (hb->state == SM_HB_OFF || hb->element != MELEE_EL_CATCH || !hitbox_may_hit(hb, (s8)oi)) continue;
                if (!xg_grab_reach(w, e, o, hb->pos_prev, hb->pos, hb->radius, (hb->flags & SM_HBF_GROUND) != 0, (hb->flags & SM_HBF_AIR) != 0))
                    continue;
                f32 d = sm_absf(o->posture.pos.x * xg_unit_ratio(w, o, e) - e->posture.pos.x);
                if (d < h->grab_dist || (d == h->grab_dist && sm_tiebreak_prefer(w, h->victim, oi, SM_TIE_GRAB))) {
                    h->victim = oi;
                    h->hitlag_partner = -1;
                    h->holding = 1;
                    h->grab_dist = d;
                }
                break;
            }
            continue;
        }
        const MeleeHit *oh = CH(o);
        if (oh->dead) continue;   // x2219_b1
        if (w->xholds.n && xg_held_by(w, o) >= 0) continue;   // held by another game's fighter
        if (o->hit.body.state != SM_HURT_NORMAL || o->hit.body.timed != SM_HURT_NORMAL) continue;
        if (oh->capture_mask & h->catch_mask) continue;
        bool done = false;
        for (int i = 0; i < 4 && !done; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->element != MELEE_EL_CATCH) continue;
            if (!((hb->flags & SM_HBF_AIR) && o->situation == SM_AIR) && !((hb->flags & SM_HBF_GROUND) && o->situation == SM_GROUND))
                continue;
            if (!hitbox_may_hit(hb, (s8)oi)) continue;
            for (u32 j = 0; j < o->hit.body.nhurt; j++) {
                const Hurtbox *hu = &o->hit.hurt[j];
                if (!(hu->flags & SM_HURTF_GRABBABLE) || hu->state != SM_HURT_NORMAL) continue;   // lbColl_80007ECC: Enabled
                hurt_touch(w, o, j);
                MeleeMtx m;
                melee_joint_mtx(w, o, hu->bone, &m);
                f32 ov;
                if (!test_capsule(hb->pos_prev, hb->pos, hb->radius, hu->a, hu->b, hu->radius, &m, 3.0F, &ov)) continue;
                done = true;
                // ft_80084CE4: a wall between the two blocks the grab
                if (melee_env_wall_between(w, e, o)) break;
                hitbox_record_group(&e->hit, hb->group, (s8)oi, SM_REC_HURT, 0, MELEE_HIT_RECORDS);
                f32 d = o->posture.pos.x - e->posture.pos.x;
                if (d < 0.0F) d = -d;
                if (d < h->grab_dist || (d == h->grab_dist && sm_tiebreak_prefer(w, h->victim, oi, SM_TIE_GRAB))) {   // equally near: the first, or the tiebreak rule's draw
                    h->victim = oi;
                    h->hitlag_partner = oi;
                    h->holding = 1;
                    h->grab_dist = d;
                }
                break;
            }
        }
    }
    if (h->victim >= 0 && !entity_peer(&w->entities[h->victim], e)) {
        // across games (or to our own body on a split's other side, which the boundary holds as it found it): xgame.grab_priority may
        // make it whiff; the victim takes its own captured pose
        Entity *v = &w->entities[h->victim];
        if (!xg_capture(w, e, v)) {
            h->victim = h->hitlag_partner = -1;
            h->holding = 0;
            return;
        }
        melee_sfx_play(w, e, melee_sfx_field(w, e, 0x30), 0x7F, 0x40);
        melee_catch_on_grab_xg(w, e);
        return;
    }
    if (h->victim >= 0) {
        Entity *v = &w->entities[h->victim];
        HitEvent *ev = hitlog_add(w, SM_HEV_GRAB, me, (s8)h->victim);
        if (ev) {
            ev->hitbox = -1;
            for (int i = 0; i < 4 && ev->hitbox < 0; i++)
                if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].element == MELEE_EL_CATCH &&
                    hitbox_record(&e->hit.hb[i], (s8)h->victim))
                    ev->hitbox = (s8)i;
        }
        if (!h->x2225_b1) melee_sfx_play(w, e, melee_sfx_field(w, e, 0x30), 0x7F, 0x40);   // Fighter_procGrabColl: FtSFX.x30
        melee_catch_on_grab(w, e, v);
    }
}

// --- Resolve (ref: fighter.c:Fighter_procCollResolve) ---------------------------------------------

static void resolve(World *w, Entity *e, HitCtx *c)
{
    (void)c;
    if (e->kind == SM_KIND_ARTICLE) {
        melee_item_resolve(w, e);   // Item_8026A294 (proc 14, after the fighters')
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    melee_world(w)->phase = MELEE_PHASE_RESOLVE;
    MeleeHit *h = H(e);
    s32 msid_before = e->sm.id;
    s32 applied = 0;
    if (h->unk_gobj) hitlog_add(w, MELEE_HEV_DETECT, (s8)entity_index(w, e), (s8)(h->unk_gobj - 1));
    bool kb_hitlag = false, broke = false, phantom = false;
    s32 xg_lag = 0;   // the attacker hitlag other games' victims decided (sm_xhit.h), when that is the frame's
    f32 percent_before = e->fighter.percent;
    ShieldState *sh = &e->hit.shield;
    // shield regeneration, or the shield's damage
    if (!h->shield_drain) {
        if (sh->health < CD(w, x260_startShieldHealth)) {
            sh->health += CD(w, x27C);
            if (sh->health > CD(w, x260_startShieldHealth)) sh->health = CD(w, x260_startShieldHealth);
        }
    }
    if (h->shield_drain) {
        sh->health -= (CD(w, x284) * ((f32)h->shield_taken *
                                      (1.0F - ((h->lightshield * (CD(w, x2E0) - CD(w, x2DC))) + CD(w, x2DC))))) +
                      CD(w, x288);
        if (sh->health < 0.0F) {
            broke = true;
            sh->health = CD(w, x280_unkShieldHealth);
        }
    }
    if (h->phantom_frames > 0.0F) {
        h->phantom_frames -= 1.0F;
        if (h->phantom_frames <= 0.0F && h->kb == 0.0F) h->phantom_frames = 0.0F;
    }
    // The outcome event (the probe's, from the fields at procCollResolve's entry): a damage event
    // when damage or knockback was taken, else a rebound event for a lost clank.
    f32 kb = h->kb, pt = h->percent_temp;
    s32 ev_index = -1;
    if (kb != 0.0F || pt != 0.0F) {
        HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, kb != 0.0F ? (s8)h->source : -1, (s8)entity_index(w, e));
        if (ev) {
            ev_index = (s32)(ev - w->hitlog.ev);
            ev->source = SM_HSRC_HIT;
            ev->angle = (s16)h->kb_angle;
            ev->game[MELEE_EV_KB_RAW] = (s32)fbits(kb);
            ev->game[MELEE_EV_PERCENT_TEMP] = (s32)fbits(pt);
            ev->game[MELEE_EV_ELEMENT] = (s32)h->element;
            ev->game[MELEE_EV_APPLIED] = h->applied;
            if (kb != 0.0F && is_item(w, h->source)) ev->game[MELEE_EV_ITEM] = item_tag(w, &w->entities[h->source]);
        }
    } else if (h->clank) {
        HitEvent *ev = hitlog_add(w, SM_HEV_REBOUND, -1, (s8)entity_index(w, e));
        if (ev) {
            ev_index = (s32)(ev - w->hitlog.ev);
            ev->game[0] = h->clank;
        }
    }
    h->launch_event = (s16)ev_index;
    if (kb != 0.0F) {
        h->phantom_frames = 0.0F;
        melee_take_damage(e, h->percent_temp);   // Fighter_UnkTakeDamage_8006CC30
        melee_calc_knockback(w, e);
        melee_kb_hat_hit(w, e, false);           // ftKb_SpecialN_800F5BA4: Kirby's ability may come off
        if (h->cb_take_dmg2 == MCB_YOSHI_EGG_HIT) melee_yoshiegg_hit(w, e);   // take_dmg_2_cb
        else if (h->cb_take_dmg2 == MCB_ICE_HIT) melee_ice_hit(w, e);
        if (!h->no_kb) {
            switch (h->x1828) {
            case 0: melee_damage_react(w, e); break;
            case 1: melee_catch_release_launch(w, e); break;
            case 2: melee_damage_no_react(w, e); break;
            case 3: if (melee_damage_hit_while_launched(w, e)) melee_damage_no_react(w, e); break;
            default: break;
            }
            applied = h->applied;
            kb_hitlag = true;
            // ftCo_80090594 (the model's shake) and ftCommon_8007ED50 (rumble): presentation
        } else {
            melee_damage_no_react(w, e);
        }
    } else if (h->phantom_kb != 0.0F) {
        applied = h->phantom_applied;
        phantom = true;
    } else if (h->shield_hit) {
        if (broke) melee_shieldbreak_enter(w, e);
        else if (h->cb_shield_hit == MCB_GUARD_SHIELD_HIT) melee_guard_on_shield_hit(w, e);
        else if (h->cb_shield_hit >= MCB_SPECIAL) melee_specials_callback(w, e, h->cb_shield_hit, NULL);
        applied = h->shield_hit;
    } else if (h->clank) {
        // ref: ftCommon_8007DB58 then ftCo_Rebound.c:ftCo_80099D9C
        if (h->rebound != 0.0F && h->victim < 0) melee_rebound_enter(w, e);
        applied = h->clank;
    } else if (h->dealt || h->xg_dealt) {
        if (w->rules.turbo & 1) h->turbo_conn = 1;   // (Turbo Mode: the move has connected)
        applied = h->dealt;   // deal_dmg_cb: none in the common states
        xg_lag = h->xg_hitlag;
        if (h->cb_deal_dmg == MCB_FAN_DEAL) melee_fan_deal(w, e);
        else if (h->cb_deal_dmg >= MCB_SPECIAL) melee_specials_callback(w, e, h->cb_deal_dmg, NULL);
    } else if (h->shield_dealt || h->xg_shield) {
        if ((w->rules.turbo & 2) && !h->turbo_conn) h->turbo_conn = 2;   // (Turbo Mode's shield bit)
        applied = h->shield_dealt;
        xg_lag = h->xg_hitlag;
    } else if (h->reflect_over) {
        melee_shieldbreak_enter(w, e);   // ftCo_80098C9C: too strong to reflect
    } else if (h->reflect_dir != 0.0F) {
        // reflect_hit_cb (the reflector reflected a projectile)
        if (h->cb_reflect >= MCB_SPECIAL) melee_specials_callback(w, e, h->cb_reflect, NULL);
    } else if (h->absorb_dir != 0.0F) {
        // ftData_OnAbsorb[kind] (Ness's PSI Magnet heals and turns, Game & Watch's bucket fills)
        const MeleeSpecials *sp = melee_specials(w, e);
        if (sp && sp->on_absorb) sp->on_absorb(w, e);
    } else if (h->unk_gobj) {
        // hurtbox_detect_cb (after reflect and absorb)
        if (h->cb_hurt_detect >= MCB_SPECIAL)
            melee_specials_callback(w, e, h->cb_hurt_detect, &w->entities[h->unk_gobj - 1]);
    }
    if (h->launch_event >= 0) ev_index = h->launch_event;   // (a held fighter's event may have taken the first place)
    h->launch_event = -1;
    if (kb == 0.0F && h->percent_temp != 0.0F) {
        melee_take_damage(e, h->percent_temp);   // damage without knockback
        melee_kb_hat_hit(w, e, true);            // ftKb_SpecialN_800F5C34
    }
    // (another game's hitbox that brings no hitlag, XHF_NO_HITLAG, sets vibrate to 0, which no Melee hit does: with no
    // hitlag of its own it takes Melee's no-hitlag branch, so it doesn't zero a hitlag already running, which then never
    // reached its exit: Smash 4 Ness's PK Fire left a Melee victim in_hitlag for good)
    const bool lagless = applied && h->vibrate == 0.0F && xg_lag <= 0 && h->hitlag_min <= 0.0F;
    if ((applied || xg_lag > 0) && !lagless) {
        h->hitlag = applied ? melee_calc_hitlag(w, applied, msid_before, h->vibrate) : 0.0F;
        if (h->hitlag < (f32)xg_lag) h->hitlag = (f32)xg_lag;
        if (h->hitlag < h->hitlag_min) h->hitlag = h->hitlag_min;
        if (h->hitlag > 0.0F) {
            if (h->hitlag > CD(w, x194_unkHitLagFrames)) h->hitlag = CD(w, x194_unkHitLagFrames);
            h->allow_sdi = 1;
            if (kb_hitlag) h->kb_hitlag = 1;
            if (phantom) h->phantom_frames = h->hitlag;
            if (!h->in_hitlag) melee_hitlag_enter(w, e);
        }
    } else {
        melee_sfx_damage_play(w, e);   // ftCo_80090718: no hitlag, the launch's sounds at once
    }
    e->fighter.hitlag = (s32)h->hitlag;
    if (ev_index >= 0) {
        HitEvent *ev = &w->hitlog.ev[ev_index];
        ev->hitlag = (s32)h->hitlag;
        if (ev->kind == SM_HEV_DAMAGE) {
            ev->damage = e->fighter.percent - percent_before;
            ev->game[MELEE_EV_STATE] = e->sm.id;
        } else {
            ev->game[1] = e->sm.id;
        }
    }
    // The attacker's push off a shield (ref: ftCommon_8007E2A4: along the floor)
    if (h->shield_push != 0.0F) {
        f32 v = (h->shield_push * CD(w, x3E0)) + CD(w, x3E4);
        f32 *gp = &e->kin.ch[KIN_GAME3].x;
        *gp = h->shield_push_dir < 0.0F ? v : -v;
        Vec2 n = e->coll.floor_normal;
        e->kin.ch[KIN_PUSH].x = n.y * *gp;
        e->kin.ch[KIN_PUSH].y = -n.x * *gp;
    } else if (h->xg_push_x != 0.0F) {
        // off another game's shield: the push its game computed, along the floor as Melee's
        f32 *gp = &e->kin.ch[KIN_GAME3].x;
        *gp = h->xg_push_x;
        Vec2 n = e->coll.floor_normal;
        e->kin.ch[KIN_PUSH].x = n.y * *gp;
        e->kin.ch[KIN_PUSH].y = -n.x * *gp;
    }
    // clear the frame's accumulators
    h->xg_dealt = h->xg_hitlag = h->xg_shield = 0;
    h->xg_push_x = 0.0F;
    h->percent_temp = 0.0F;
    h->applied = 0;
    h->x1828 = 0;
    h->kb = 0.0F;
    h->phantom_kb = 0.0F;
    h->phantom_applied = 0;
    h->dealt = 0;
    h->clank = 0;
    h->rebound = 0.0F;
    h->x221C_b5 = 0;
    h->unk_gobj = 0;
    h->shield_dealt = 0;
    h->shield_push = 0.0F;
    h->shield_taken = 0;
    h->shield_hit = 0;
    h->shield_attacker = -1;
    h->vibrate = 1.0F;
    h->hitlag_min = 0.0F;
    h->damage_log_n = h->phantom_log_n = 0;
    h->reflect_over = 0;
    h->reflect_dir = 0.0F;
    h->absorb_dir = 0.0F;
    h->absorb_damage = h->absorb_hits = 0;
    refresh_hurt(w, e);   // ftCo_800A0DA4
}

static const HitStage kResolve[] = { resolve };

// Late: each damage event's attacker-side hitlag, once every fighter resolved (the probe reads
// it at the end of the tick).
static void rules_late(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    melee_world(w)->phase = MELEE_PHASE_LATE;
    s8 me = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind == SM_HEV_DAMAGE && ev->source == SM_HSRC_HIT && ev->attacker == me) ev->hitlag_attacker = (s32)H(e)->hitlag;
    }
    // Fighter_procDynamics (after procCollResolve): not while in hitlag (x2219_b5)
    if (!H(e)->in_hitlag) melee_dyn_step(w, e);
    melee_dyn_frame_end(w, e);

}

const HitRules kMeleeHitRules = {
    .place = rules_place,
    .grab = rules_grab,
    .detect = rules_detect,
    .resolve = { kResolve, SM_ARRAY_COUNT(kResolve) },
    .late = rules_late,
};

void melee_log_launch(World *w, Entity *e, s32 attacker, f32 kb, s32 angle, f32 launch_angle)
{
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, (s8)attacker, (s8)entity_index(w, e));
    if (!ev) return;
    ev->source = SM_HSRC_THROW;
    ev->knockback = kb;
    ev->angle = (s16)angle;
    ev->launch_angle = launch_angle;
    ev->game[MELEE_EV_KB_RAW] = (s32)fbits(kb);
    ev->game[MELEE_EV_HAS_ANGLE] = 1;
    H(e)->launch_event = (s16)(ev - w->hitlog.ev);
}

// --- trace export (probes/TRACE.md §2.1, as probes/dolphin/melee_probe.c prints it) ---------------

static const char *hurt_name(s32 s)
{
    return s == SM_HURT_NORMAL ? "normal" : s == SM_HURT_INVINCIBLE ? "invincible" : s == SM_HURT_INTANGIBLE ? "intangible"
                                                                                                            : "unknown";
}

static void f3(FILE *o, Vec3 v) { fprintf(o, "[%.9g,%.9g,%.9g]", v.x, v.y, v.z); }

void melee_trace_hitbox(const World *w, FILE *o, const Hitbox *hb, int id, bool first)
{
    fprintf(o, "%s{\"id\":%d,\"group\":%u,\"bone\":%d,\"pos\":", first ? "" : ",", id, hb->group, hb->bone);
    f3(o, hb->pos);
    fputs(",\"pos_prev\":", o);
    f3(o, hb->pos_prev);
    fprintf(o, ",\"size\":%.9g,\"damage\":%.9g,\"angle\":%d,\"kbg\":%u,\"bkb\":%u,\"wkb\":%u,\"element\":%u,\"shield_damage\":%d",
            hb->radius, hb->damage, hb->angle, (u32)hb->kbg, (u32)hb->bkb, (u32)hb->wkb, hb->element, (s32)hb->shield_damage);
    fputs(",\"flags\":[", o);
    int nf = 0;
    if (hb->flags & SM_HBF_GROUND) fprintf(o, "%s\"ground\"", nf++ ? "," : "");
    if (hb->flags & SM_HBF_AIR) fprintf(o, "%s\"air\"", nf++ ? "," : "");
    if (hb->flags & SM_HBF_CLANK) fprintf(o, "%s\"clank\"", nf++ ? "," : "");
    if (hb->flags & SM_HBF_REBOUND) fprintf(o, "%s\"rebound\"", nf++ ? "," : "");
    fputs("],\"hit\":[", o);
    int nh = 0;
    for (int r = 0; r < MELEE_HIT_RECORDS; r++) {
        const HitRecord *rec = &hb->rec[r];
        if (rec->victim < 0 || !rec->flags) continue;
        // victims are fighters (their port) or items (-1, as the probe's port_of_fp)
        const Entity *ve = &w->entities[rec->victim];
        fprintf(o, "%s%d", nh++ ? "," : "", ve->kind == SM_KIND_FIGHTER ? ve->fighter.port : -1);
    }
    fprintf(o, "],\"x\":{\"melee\":{\"state\":%u,\"unstaled\":%u,\"offset\":", hb->state == SM_HB_NEW ? 1 : hb->state,
            hb->game & MELEE_HBG_UNSTALED);
    f3(o, hb->offset);
    fputs("}}}", o);
}

void melee_trace_hits(const World *w, const Entity *e, FILE *o)
{
    const MeleeHit *h = CH(e);
    const MeleeChar *c = melee_char(w, e);
    for (int pass = 0; pass < 2; pass++) {
        fputs(pass ? ",\"grabboxes\":[" : ",\"hitboxes\":[", o);
        bool first = true;
        for (int i = 0; i < 4; i++) {
            const Hitbox *hb = &e->hit.hb[i];
            if (hb->state == SM_HB_OFF || ((hb->element == MELEE_EL_CATCH) != (pass == 1))) continue;
            Hitbox shown = *hb;
            if (h->hb_world & (1u << i)) shown.bone = -1;   // HitCapsule.jobj cleared: the probe prints bone -1
            melee_trace_hitbox(w, o, &shown, i, first);
            first = false;
        }
        fputc(']', o);
    }
    fputs(",\"hurtboxes\":[", o);
    for (u32 i = 0; i < e->hit.body.nhurt; i++) {
        const Hurtbox *hu = &e->hit.hurt[i];
        fprintf(o, "%s{\"id\":%u,\"bone\":%d,\"shape\":\"capsule\",\"a\":", i ? "," : "", i, hu->bone);
        f3(o, hu->a);
        fputs(",\"b\":", o);
        f3(o, hu->b);
        fprintf(o, ",\"size\":%.9g,\"state\":\"%s\",\"x\":{\"melee\":{\"height\":%u,\"grabbable\":%d}}}", hu->radius,
                hurt_name(hu->state), hu->placement, (hu->flags & SM_HURTF_GRABBABLE) ? 1 : 0);
    }
    s32 body = e->hit.body.state - 1, timed = e->hit.body.timed - 1, st = 0;
    if (body > st) st = body;
    if (timed > st) st = timed;
    fprintf(o, "],\"body\":{\"state\":\"%s\",\"intangible\":%d,\"invincible\":%d,\"x\":{\"melee\":{\"script\":%d,"
               "\"timed\":%d,\"x221D_b6\":0}}}",
            hurt_name(st + 1), e->hit.body.intangible, e->hit.body.invincible, body, timed);
    fprintf(o, ",\"shield\":{\"active\":%s,\"health\":%.9g,\"size\":%.9g,\"x\":{\"melee\":{\"lightshield\":%.9g,\"pos\":",
            h->shield_drain ? "true" : "false", e->hit.shield.health, h->shield_size, h->lightshield);
    f3(o, e->hit.shield.pos);
    fputs("}}}", o);
    fprintf(o, ",\"reflect\":{\"active\":%s,\"size\":%.9g,\"x\":{\"melee\":{\"pos\":", e->hit.reflect.mode ? "true" : "false",
            e->hit.reflect.radius);
    f3(o, e->hit.reflect.pos);
    fputs("}}}", o);
    const StaleQueue *sq = melee_stale_queue((World *)w, (Entity *)e);   // the player's
    fputs(",\"stale\":{\"queue\":[", o);
    for (int i = 0; i < MELEE_STALE; i++)
        fprintf(o, "%s{\"move\":%d,\"instance\":%u}", i ? "," : "", sq->e[i].move, sq->e[i].instance);
    fprintf(o, "],\"next\":%u}", sq->next);
    (void)c;
}

void melee_trace_events(const World *w, FILE *o)
{
    const HitLog *l = &w->hitlog;
    if (!l->n) return;
    fputs(",\"events\":[", o);
    for (u32 i = 0; i < l->n; i++) {
        const HitEvent *e = &l->ev[i];
        const char *name = e->kind == SM_HEV_HIT ? "hit" : e->kind == SM_HEV_SHIELD ? "shield" : e->kind == SM_HEV_CLANK ? "clank"
                         : e->kind == SM_HEV_GRAB ? "grab" : e->kind == SM_HEV_DAMAGE ? "damage" : e->kind == SM_HEV_REBOUND ? "rebound"
                         : e->kind == MELEE_HEV_DI ? "di" : e->kind == MELEE_HEV_SDI ? "sdi"
                         : e->kind == SM_HEV_REFLECT ? "reflect" : e->kind == SM_HEV_ABSORB ? "absorb"
                         : e->kind == MELEE_HEV_DETECT ? "detect" : "?";
        fprintf(o, "%s{\"type\":\"%s\"", i ? "," : "", name);
        if (e->kind == SM_HEV_DAMAGE && e->source == SM_HSRC_THROW) fputs(",\"source\":\"throw\"", o);
        bool attacker = e->attacker >= 0 && e->kind != SM_HEV_REBOUND && e->kind != MELEE_HEV_DI && e->kind != MELEE_HEV_SDI;
        if (attacker && e->game[MELEE_EV_ITEM]) {
            // an item: its id, and its owner's port (probes/TRACE.md §2.2)
            u32 tag = (u32)e->game[MELEE_EV_ITEM];
            fprintf(o, ",\"attacker_item\":%u", tag & 0xFFFFFFu);
            if ((tag >> 24) & 0x3F) fprintf(o, ",\"attacker\":%d", (s32)((tag >> 24) & 0x3F) - 1);
        } else if (attacker) {
            fprintf(o, ",\"attacker\":%d", w->entities[e->attacker].fighter.port);
        }
        if (e->victim >= 0) fprintf(o, ",\"victim\":%d", w->entities[e->victim].fighter.port);
        switch (e->kind) {
        case SM_HEV_HIT:
            fprintf(o, ",\"hitbox\":%d,\"hurtbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"phantom\":%s,\"coll_distance\":%.9g}}",
                    e->hitbox, e->other, e->damage, e->game[1] ? "true" : "false", bitsf((u32)e->game[2]));
            break;
        case SM_HEV_CLANK:
            fprintf(o, ",\"hitbox\":%d,\"victim_hitbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"victim_damage\":%.9g}}",
                    e->hitbox, e->other, e->damage, bitsf((u32)e->game[0]));
            break;
        case SM_HEV_SHIELD:
            fprintf(o, ",\"hitbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"shield_damage\":%d,\"shield_health\":%.9g}}",
                    e->hitbox, e->damage, e->game[0], bitsf((u32)e->game[1]));
            break;
        case SM_HEV_GRAB:
            fprintf(o, ",\"hitbox\":%d", e->hitbox);
            break;
        case SM_HEV_REFLECT:
        case SM_HEV_ABSORB:
            fprintf(o, ",\"hitbox\":%d,\"damage\":%.9g", e->hitbox, e->damage);
            break;
        case SM_HEV_DAMAGE:
            if (e->source == SM_HSRC_THROW) {
                fprintf(o, ",\"knockback\":%.9g,\"angle\":%d", e->knockback, e->angle);
                if (e->game[MELEE_EV_HAS_ANGLE]) fprintf(o, ",\"launch_angle\":%.9g", e->launch_angle);
                fprintf(o, ",\"launch\":[%.9g,%.9g]", e->launch.x, e->launch.y);
                if (e->hitstun >= 0) fprintf(o, ",\"hitstun\":%d", e->hitstun);
                fprintf(o, ",\"x\":{\"melee\":{\"knockback_raw\":%.9g}}", bitsf((u32)e->game[MELEE_EV_KB_RAW]));
                break;
            }
            fprintf(o, ",\"damage\":%.9g", e->damage);
            if (bitsf((u32)e->game[MELEE_EV_KB_RAW]) != 0.0F) {
                if (e->game[MELEE_EV_LAUNCHED]) fprintf(o, ",\"knockback\":%.9g", e->knockback);
                fprintf(o, ",\"angle\":%d", e->angle);
                if (e->game[MELEE_EV_LAUNCHED]) {
                    if (e->game[MELEE_EV_HAS_ANGLE]) fprintf(o, ",\"launch_angle\":%.9g", e->launch_angle);
                    fprintf(o, ",\"launch\":[%.9g,%.9g]", e->launch.x, e->launch.y);
                    if (e->hitstun >= 0) fprintf(o, ",\"hitstun\":%d", e->hitstun);
                }
            }
            fprintf(o, ",\"hitlag\":%d,\"x\":{\"melee\":{\"knockback_raw\":%.9g,\"percent_temp\":%.9g,\"element\":%d,"
                       "\"hitlag_damage\":%d,\"launched\":%s,\"state\":%d}}",
                    e->hitlag, bitsf((u32)e->game[MELEE_EV_KB_RAW]), bitsf((u32)e->game[MELEE_EV_PERCENT_TEMP]),
                    e->game[MELEE_EV_ELEMENT], e->game[MELEE_EV_APPLIED], e->game[MELEE_EV_LAUNCHED] ? "true" : "false",
                    e->game[MELEE_EV_STATE]);
            if (e->hitlag_attacker >= 0) fprintf(o, ",\"hitlag_attacker\":%d", e->hitlag_attacker);
            break;
        case SM_HEV_REBOUND:
            fprintf(o, ",\"hitlag\":%d,\"x\":{\"melee\":{\"clank_damage\":%d,\"state\":%d}}", e->hitlag, e->game[0], e->game[1]);
            break;
        case MELEE_HEV_DI:
            fprintf(o, ",\"di\":[%.9g,%.9g],\"launch\":[%.9g,%.9g],\"asdi\":[%.9g,%.9g],\"x\":{\"melee\":{\"cstick\":[%.9g,%.9g],"
                       "\"launch_before\":[%.9g,%.9g]}}",
                    bitsf((u32)e->game[0]), bitsf((u32)e->game[1]), e->launch.x, e->launch.y, bitsf((u32)e->game[2]),
                    bitsf((u32)e->game[3]), bitsf((u32)e->game[4]), bitsf((u32)e->game[5]), bitsf((u32)e->game[6]),
                    bitsf((u32)e->game[7]));
            break;
        case MELEE_HEV_SDI:
            fprintf(o, ",\"sdi\":[%.9g,%.9g],\"x\":{\"melee\":{\"stick\":[%.9g,%.9g]}}", bitsf((u32)e->game[0]),
                    bitsf((u32)e->game[1]), bitsf((u32)e->game[2]), bitsf((u32)e->game[3]));
            break;
        default:
            break;
        }
        fputc('}', o);
    }
    fputc(']', o);
}

// --- shared with the item damage layer (melee_itemhit.c) -------------------------------------------

bool melee_test_capsule(Vec3 h0, Vec3 h1, f32 hr, Vec3 c0, Vec3 c1, f32 cr, const MeleeMtx *m, f32 broad,
                        f32 *overlap)
{
    return test_capsule(h0, h1, hr, c0, c1, cr, m, broad, overlap);
}

bool melee_test_swept_pair(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb)
{
    return test_swept_pair(a0, a1, ra, b0, b1, rb);
}

void melee_hurt_touch(World *w, Entity *e, u32 i) { hurt_touch(w, e, i); }

void melee_item_record(Entity *it, const Hitbox *src, s8 victim, u8 flag, u8 clank_group, bool timed)
{
    item_record(it, src, victim, flag, clank_group, timed);
}

void melee_fighter_record(Entity *e, const Hitbox *hb, s8 victim, u8 flag)
{
    hitbox_record_group(&e->hit, hb->group, victim, flag, 0, MELEE_HIT_RECORDS);
}

