// melee_catch.c — Melee's grabs and throws (ref: melee src/melee/ft/kinds/ftCommon/ftCo_Catch*.c,
// ftCo_Capture*.c, ftCo_Throw.c, ftCo_Thrown.c, ftCo_0D8E.c, ftCo_0D95.c).
//
// A grab pairs two fighters: the holder (Fighter.x221B_b5, MeleeHit.holding) and the held one,
// each pointing at the other (victim_gobj, MeleeHit.victim). The held fighter follows the
// holder's grab joint (the shield joint, capturedamage.x18) through its own XRotN; once thrown,
// its XRotN is pinned to the thrower's TransN2 (an HSD position constraint, see
// melee_hit.c:melee_joint_mtx) and it plays the thrower's Thrown animation and script until the
// throw's script releases it with the throw's hitbox (xDF4) as knockback.
//
// Link's tethers, Yoshi's egg, Kirby's and Bowser's command grabs are not simulated: their grabs behave as
// the common one and warn once. Samus's Grapple Beam is melee_ft_samus_grapple.c (its tip is the grab joint).
#include <stdio.h>

#include "melee_effect.h"
#include "melee_env.h"
#include "melee_ft_samus.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_specials.h"

#define H(e) (&melee_ext(e)->h)
#define CH(e) (&melee_cext(e)->h)
#define X(e) melee_ext(e)
#define IN(e) (&melee_ext((Entity *)(e))->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define PAD_A (1u << 8)
#define PAD_X (1u << 10)
#define PAD_Y (1u << 11)
#define PAD_LR (1u << 31)

// ftCo_SM_* (the common animation of each state)
enum { SM_CATCH = 242, SM_CATCHDASH = 243, SM_CATCHWAIT = 244, SM_CATCHATTACK = 245, SM_CATCHCUT = 246,
       SM_THROWF = 247, SM_THROWB = 248, SM_THROWHI = 249, SM_THROWLW = 250, SM_CAPTUREPULLEDHI = 251,
       SM_CAPTUREWAITHI = 252, SM_CAPTUREDAMAGEHI = 253, SM_CAPTUREPULLEDLW = 254, SM_CAPTUREWAITLW = 255,
       SM_CAPTUREDAMAGELW = 256, SM_CAPTURECUT = 257, SM_CAPTUREJUMP = 258, SM_THROWNF = 262, SM_THROWNB = 263,
       SM_THROWNHI = 264, SM_THROWNLW = 265 };

// mv.co.* (ftCommon/types.h)
#define CW_FRAMES(e) MV_F(e, 0x0)     // capturewait.x0
#define CW_SLOW(e) MV_F(e, 0x4)       // capturewait.x4: frames the mash shake plays
#define CW_MASHED(e) MV_I(e, 0x8)     // capturewait.x8
#define CW_JUMP(e) MV_U8(e, 0xC)      // capturewait.xC: jump pressed early
#define FT_X4(e) MV_I(e, 0x4)         // fighterthrow.x4: the throw stopped for an aerial release
#define FT_X8(e) MV_I(e, 0x8)         // fighterthrow.x8
#define TH_XC(e) MV_F(e, 0xC)         // throw_.xC (Vec3): TransN's offset when the throw stopped
#define TN_STOP(e) MV_I(e, 0x0)       // thrown.unk_bool: the throw waits on the thrower
#define TN_TIMER(e) MV_F(e, 0x4)      // thrown.anim_timer
#define TN_JUMP(e) MV_U8(e, 0xC)      // thrown.xC
#define MV_U8(e, off) ((e)->sm.vars[(off)])

// (another game's fighter held across games is the boundary's, not a partner: xpartner, sm_xhit.h)
static Entity *partner(World *w, Entity *e)
{
    s32 v = H(e)->victim;
    return (v >= 0 && v < w->nentities && entity_peer(&w->entities[v], e)) ? &w->entities[v] : NULL;
}

// The fighter e holds across games (its victim naming another game's fighter), else NULL.
static Entity *xpartner(World *w, Entity *e)
{
    s32 v = H(e)->victim;
    return (v >= 0 && v < w->nentities && !entity_peer(&w->entities[v], e)) ? &w->entities[v] : NULL;   // (or ours on a split's other side: the boundary's too)
}

// e lets go of the fighter it held across games (its own side of the pair cleared; how: sm_xhit.h XREL_*).
static bool xg_drop(World *w, Entity *e, u8 how)
{
    Entity *v = xpartner(w, e);
    if (!v) return false;
    MeleeHit *h = H(e);
    h->hitlag_partner = -1;
    h->victim = -1;
    h->holding = 0;
    h->x221B_b7 = 0;
    xg_let_go(w, e, v, how);
    return true;
}

static void warn_kind(World *w, const Entity *e)
{
    s32 k = melee_char(w, e)->base.kind;
    // Yoshi (egg), Kirby, Bowser: their own grabs (Link and Young Link: melee_ft_hookshot.c)
    if ((k == 14 || k == 4 || k == 5) &&
        sim_warn_once(w, MELEE_WARN_FEATURE | 0x400 | (u32)k))
        fprintf(stderr, "melee: %s's own grab is not modelled; the common one stands in\n", melee_char(w, e)->base.name);
}

// The world position of a joint (lb_8000B1CC with no offset).
static Vec3 joint_pos(World *w, Entity *e, s32 joint) { return melee_joint_point(w, e, joint, v3(0.0F, 0.0F, 0.0F)); }
static bool is_samus(World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_SAMUS; }

static s32 shield_joint(World *w, Entity *e) { return melee_char(w, e)->shield_joint; }

// ref: ftcommon.c:ftCommon_8007E2F4
static void set_capture_mask(Entity *e, u16 m) { H(e)->capture_mask = m; }

// --- releasing ---------------------------------------------------------------------------------------

// Drop the XRotN constraint (lb_8000C390) and put XRotN's translation back.
static void uncns(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!h->xrotn_cns) return;
    s32 xr = melee_part_joint(w, e, FTPART_XROTN);
    h->xrotn_cns = 0;
    if (xr >= 0) e->pose.bone[xr].t = h->xrotn_saved;
}

// Where a freed held fighter goes: from the holder's ECB centre to `to`, collided. throw_release: a thrown fighter's
// (ftCo_800DDDE4, mpColl_800471F8: it may be put on the floor it was thrown through; its situation is not changed)
static void place_freed(World *w, Entity *holder, Entity *e, Vec3 to, bool throw_release)
{
    MeleeExt *x = X(e);
    const Diamond *hd = &holder->coll.diamond;
    Vec3 from = v3(holder->posture.pos.x, holder->posture.pos.y + 0.5F * (hd->top + hd->bottom), holder->posture.pos.z);
    x->coll_cur = from;                                      // CollData.last_pos after begin()
    e->coll.diamond = (Diamond){ 0 };                        // mpColl_80043670: the ECB history cleared
    e->posture.pos = to;
    if (throw_release && holder->sm.id != MS_THROWLW) {
        // ftCo_800DDDE4: the plain air collision (mpColl_800471F8) from the holder's centre; the fighter keeps its
        // situation (the launch's own collision lands it). (A down throw into the floor keeps the projecting one below,
        // which the Fox scenarios were traced with.)
        melee_env_unlock_ecb(e);
        melee_env_air(w, e, 0, true);
        e->pose.bone[0].t = e->posture.pos;
        return;
    }
    bool on;
    // ref: ftCo_800DC920: a release point at most x3BC above (or anywhere below) a floor of the holder's chain is put on
    // that floor (mpColl_80043680: its collision history starts there), whatever situation the freed fighter is in
    s32 fl;
    f32 fd;
    if (!throw_release && holder->coll.floor_line >= 0 && melee_env_floor_under(w, to, &fl, &fd) &&
        melee_env_lines_connected(w, fl, holder->coll.floor_line) && fd >= CD(w, x3BC)) {
        e->posture.pos = v3(to.x, to.y + fd, to.z);
        x->coll_cur = x->coll_last = e->posture.pos;
        e->coll.diamond = (Diamond){ 0 };
        e->coll.floor_line = fl;
        e->pose.bone[0].t = e->posture.pos;
        return;
    }
    if (e->situation == SM_GROUND) {
        on = melee_env_air_ecb(w, e, 0, true, 5);   // mpColl_80048654
    } else {
        melee_env_unlock_ecb(e);
        on = melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true);   // mpColl_800477E0
    }
    if (on) {
        if (e->situation != SM_GROUND) melee_land_from_air(w, e);
    } else {
        if (e->situation != SM_AIR) melee_to_air(e);
        e->posture.pos = to;
        if (throw_release && sm_absf(to.x - from.x) > 1.0F) {
            // ref: ftCo_800DDDE4: mpColl_800471F8 (landing allowed): a thrown fighter put through the floor lands where the
            // sweep from the holder crosses it, its situation unchanged (the snap above reaches only what is over a floor; a straight drop is left to the fighter's own first collision, which lands it)
            x->coll_cur = from;
            e->coll.diamond = (Diamond){ 0 };
            u8 sdi = x->h.allow_sdi;
            x->h.allow_sdi = 0;
            melee_env_air(w, e, 0, true);
            x->h.allow_sdi = sdi;
            x->coll_last = x->coll_cur = e->posture.pos;
            e->coll.ignore_line = -1;
            e->coll.floor_line = -1;
        }
    }
    e->pose.bone[0].t = e->posture.pos;
}

// ref: ftCo_CaptureCut.c:ftCo_800DC920(holder, held): part the pair
void melee_catch_release(World *w, Entity *holder, Entity *held)
{
    if (held->game != holder->game) {   // held across games: its own game lets it go (sm_xhit.h)
        xg_drop(w, holder, XREL_DROP);
        return;
    }
    MeleeHit *hh = H(holder), *vh = H(held);
    // Fighter_UnkSetFlag_8006CFBC on both: one frozen as the other's hitlag partner leaves that freeze at its next hitlag
    // proc (the links below go; the held fighter knocked out of the grab by a third one's hit no longer ends the holder's)
    if (hh->partner_hitlag) hh->partner_cut = 1;
    if (vh->partner_hitlag) vh->partner_cut = 1;
    hh->hitlag_partner = -1;
    hh->victim = -1;
    hh->holding = 0;
    hh->x221B_b7 = 0;
    if (vh->xrotn_cns) {
        s32 xr = melee_part_joint(w, held, FTPART_XROTN);
        Vec3 p = joint_pos(w, held, xr);
        p.x += FACING(held) * vh->xrotn_off.z;   // x34_scale.y is 1
        p.y += vh->xrotn_off.y;
        p.z = 0.0F;
        uncns(w, held);
        // the floor under that point (mpLib_8005199C_Floor) is not searched: the collision below
        // from the holder's centre stands in
        place_freed(w, holder, held, p, false);
    }
    vh->hitlag_partner = -1;
    vh->victim = -1;
    vh->holding = 0;
    vh->x221B_b7 = 0;
}

// ref: ftCo_800DCE34
static void release_pair(World *w, Entity *holder, Entity *held)
{
    melee_catch_release(w, holder, held);
    holder->pose.bone[0].t = holder->posture.pos;
}

// ref: ftcommon.c:ftCommon_8007D92C
static void wait_or_fall(World *w, Entity *e)
{
    if (e->situation == SM_AIR) melee_fall_enter(w, e);
    else melee_wait_enter(w, e, 0.0F);
}

// --- Catch (ref: ftCo_Catch.c) --------------------------------------------------------------------

// ref: ftCo_800D8C54
static void catch_enter(World *w, Entity *e, s32 msid)
{
    MeleeHit *h = H(e);
    warn_kind(w, e);
    SACC(e) = v3(0.0F, 0.0F, 0.0F);
    MV_F(e, 0x0) = 0.0F;   // catch_.x0
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    // ftCommon_8007E2D0(fp, 1, fn_800D9CE8, fn_800D8BFC, fn_800DAADC)
    h->grab_enabled = 1;
    h->catch_mask = 1;
    h->cb_grab = MCB_CATCH_GRAB;
    h->cb_grabbed = MCB_CAPTURE_GRABBED;
}

// ref: ftCo_Catch_CheckInput (the item grab, ftCo_800951D0, is the items aspect's)
bool melee_gate_catch(World *w, Entity *e)
{
    if (melee_held_catch_gate(w, e, MELEE_HC_CATCH)) return true;   // ftCo_800951D0: a held item is thrown
    if ((IN(e)->held[0] & PAD_LR) && (IN(e)->pressed & PAD_A)) {
        catch_enter(w, e, MS_CATCH);
        return true;
    }
    return false;
}

// ref: ftCo_800D8A38 (Dash, Run)
bool melee_gate_catch_dash(World *w, Entity *e)
{
    if (melee_held_catch_gate(w, e, MELEE_HC_DASH)) return true;   // ftCo_80095254
    if ((IN(e)->held[0] & PAD_LR) && (IN(e)->pressed & PAD_A)) {
        catch_enter(w, e, MS_CATCHDASH);
        return true;
    }
    return false;
}

// ref: ftCo_800D8AE0 (AttackDash's early frames: holding the shield turns it into a grab)
bool melee_gate_catch_dash_from_attack(World *w, Entity *e)
{
    if (melee_held_catch_gate(w, e, MELEE_HC_DASH_ATTACK)) return true;   // ftCo_800952DC
    if ((IN(e)->held[0] & PAD_LR) && MV_I(e, 0x0) != 0) {
        catch_enter(w, e, MS_CATCHDASH);
        return true;
    }
    if (MV_I(e, 0x0) != 0) MV_I(e, 0x0)--;
    return false;
}

// ref: ftCo_800D8B9C (GuardOn, GuardReflect: A grabs out of the shield while x24 lasts)
bool melee_gate_catch_guard(World *w, Entity *e)
{
    if ((IN(e)->pressed & PAD_A) && MV_I(e, 0x24) != 0) {
        catch_enter(w, e, MS_CATCHDASH);
        return true;
    }
    if (MV_I(e, 0x24) != 0) MV_I(e, 0x24)--;
    return false;
}

static void catch_anim(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->catch_anim && sp->catch_anim(w, e)) return;   // fn_800D8EC8 / fn_800D9228 (Link's chain)
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// ref: ftCo_Catch_Phys: friction x64 times the ground's
static void catch_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, CD(w, x64) * ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

// ref: ftCo_CatchDash_Phys (ft_80085030: root motion along the facing)
static void catchdash_phys(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, CD(w, x64) * ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

// ref: ft_800841B8(gobj, fn_800D8E30): stop at edges; Fall if the floor goes
static void catch_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

// A holding state's collision: off the floor, the pair parts and both fall (fn_800DA004).
static void hold_coll(World *w, Entity *e)
{
    if (melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) return;
    xg_drop(w, e, XREL_DROP);
    Entity *v = partner(w, e);
    if (v) {
        melee_catch_release(w, e, v);
        melee_fall_enter(w, v);
    }
    melee_fall_enter(w, e);
}

// --- the grab ----------------------------------------------------------------------------------------

static void capturepulled_enter(World *w, Entity *e, Entity *holder);

// ref: ftCo_CatchPull.c:fn_800D9CE8 (grab_cb)
static void catchpull_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    GRV(e) = 0.0F;
    f32 frame = X(e)->anim_frame;
    s32 next = e->sm.id == MS_CATCH ? MS_CATCHPULL : MS_CATCHDASHPULL;
    if (e->sm.id == MS_CATCH && melee_char(w, e)->base.kind == MELEE_FT_YOSHI) {
        // Yoshi's tongue: the pull starts at the frame (x12C[frame - x124]) where it retracts from how far it has come out
        const u8 *ya = melee_special_attr(w, e);
        f32 lo = be_f32(ya + 0x124), hi = be_f32(ya + 0x128);
        if (frame >= lo && frame < hi) frame = (f32)ya[0x12C + (s32)(frame - lo)];
    }
    const MeleeSpecials *sp = melee_specials(w, e);
    s32 own = sp && sp->catch_pull ? sp->catch_pull(w, e) : -1;   // Link: the chain pulls, the tip is the grab joint
    h->grab_bone = own >= 0 ? own : shield_joint(w, e);
    h->throw_flags = 0;
    melee_change_motion(w, e, next, MF_UPDATE_CMD, frame, 1.0F, 0.0F);
    h->cb_accessory1 = own >= 0 ? MCB_NONE : MCB_CATCH_PULL_ACC;   // fn_800DA190: not for Link, Young Link, Samus
    h->x221B_b7 = 0;
}

// A grab resolved (ref: fighter.c:Fighter_procGrabColl: grab_cb then grabbed_cb)
void melee_catch_on_grab(World *w, Entity *e, Entity *victim)
{
    // ftColl_80078754: the grab's credit (dmg.x18c4_source_ply) is bookkeeping
    u8 grab = H(e)->cb_grab, grabbed = H(e)->cb_grabbed;
    if (grab == MCB_CATCH_GRAB) catchpull_enter(w, e);
    else if (grab >= MCB_SPECIAL) melee_specials_callback(w, e, grab, victim);            // grab_cb(gobj)
    if (grabbed == MCB_CAPTURE_GRABBED) capturepulled_enter(w, victim, e);
    else if (grabbed >= MCB_SPECIAL) melee_specials_callback(w, e, grabbed, victim);      // grabbed_cb(victim, gobj)
}

// The grabber's half of melee_catch_on_grab for another game's fighter (the boundary holds it: sm_xhit.h)
void melee_catch_on_grab_xg(World *w, Entity *e)
{
    u8 grab = H(e)->cb_grab;
    if (grab == MCB_CATCH_GRAB) {
        catchpull_enter(w, e);
        // (Yoshi's grab holds another game's fighter in his mouth, out of sight to the throw's release as his own victims: capture_hold_setup; from the catch,
        // not the pull's end. The playtest 2026-12-30, yoshi-fox note 7)
        Entity *v = xpartner(w, e);
        if (v && melee_char(w, e)->base.kind == MELEE_FT_YOSHI) xg_hold_hide(w, v, true);
    } else if (melee_ys_lay_grab(grab)) melee_ys_lay_grab_xg(w, e, xpartner(w, e));   // (Egg Lay's tongue: Yoshi's side only)
}

// ref: ftCo_CatchPull.c:fn_800DA054 (accessory1_cb): a held fighter drifting out of reach cuts the
// grab; one behind the holder's grab joint drags the holder toward it
static void keep_in_reach(World *w, Entity *e)
{
    Entity *v = partner(w, e);
    if (!v || CH(v)->xrotn_cns) return;
    MeleeHit *h = H(e);
    Vec3 self = joint_pos(w, e, h->grab_bone);
    Vec3 vp = joint_pos(w, v, melee_part_joint(w, v, FTPART_XROTN));
    f32 facing = FACING(e);
    f32 dx = vp.x - self.x;
    f32 dy = (vp.y - self.y) + h->x2170;
    if (dx * facing > CD(w, x34C) || sm_absf(dy) > CD(w, x350)) {
        melee_catchcut_enter(w, e, true);
    } else if (dx * facing < 0.0F) {
        f32 s = sm_absf(dx), max = ATTR(w, e, walk_max_vel);
        if (s > max) s = max;
        GRV(e) = dx > 0.0F ? s : -s;
    }
}

static void capturewait_enter(World *w, Entity *e);

// ref: ftCo_CatchPull.c:fn_800DA1D8
static void catchwait_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    GRV(e) = 0.0F;
    melee_change_motion(w, e, MS_CATCHWAIT, MF_NONE, 0.0F, 1.0F, 0.0F);
    h->cb_accessory1 = MCB_CATCH_PULL_ACC;
    h->cb_take_dmg = MCB_CATCH_WAIT_DAMAGED;
    h->x221B_b7 = 0;
    h->grab_bone = shield_joint(w, e);
    set_capture_mask(e, 0x1FF);
    // efAsync_Spawn(gobj, &fp->x60C, 1, 0x41D, parts[x8->x11].joint): the grab's spark on the shield joint (presentation)
    melee_gfx_joint(w, e, 0x41D, MEK_ATTACH, shield_joint(w, e), v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
    Entity *v = partner(w, e);
    if (v) capturewait_enter(w, v);   // fn_800DB6C8
}

// ref: ftCo_CatchPull.c:fn_800DA2B0 (back from a pummel)
static void catchwait_reenter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    melee_change_motion(w, e, MS_CATCHWAIT, MF_NONE, 0.0F, 1.0F, 0.0F);
    h->cb_accessory1 = MCB_CATCH_PULL_ACC;
    h->cb_take_dmg = MCB_CATCH_WAIT_DAMAGED;
    set_capture_mask(e, 0x1FF);
}

static void catchpull_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->catch_pull_done) {
        if (!sp->catch_pull_done(w, e)) return;
    } else if (melee_anim_remaining(e)) {
        if (!(h->throw_flags & (1 << 3))) return;
        h->throw_flags &= ~(1 << 3);
    }
    catchwait_enter(w, e);
}

// --- pummel and throws (ref: ftCo_CatchAttack.c, ftCo_Throw.c) --------------------------------------

// ref: ftCo_CatchAttack.c:fn_800DA4FC
static void catchattack_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    GRV(e) = 0.0F;
    melee_change_motion(w, e, MS_CATCHATTACK, MF_NONE, 0.0F, 1.0F, 0.0F);
    h->cb_accessory1 = MCB_CATCH_PULL_ACC;
    h->cb_take_dmg = MCB_CATCH_WAIT_DAMAGED;
    set_capture_mask(e, 0x1FF);
}

static void catchattack_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) catchwait_reenter(w, e);
}

static void thrown_enter(World *w, Entity *e, s32 msid, f32 speed);

// ref: ftCo_Throw.c:ftCo_800DD398 / 800DD4B0
static void throw_enter(World *w, Entity *e, s32 msid)
{
    MeleeHit *h = H(e);
    Entity *v = partner(w, e);
    s32 idx = msid - MS_THROWF;
    s32 vmsid = idx + MS_THROWNF;
    f32 speed = 1.0F;
    if (v && !(ATTR(w, e, weight_independent_throws_mask) & (1u << idx)))
        speed = 1.0F / (ATTR(w, v, weight) * CD(w, x37C));
    // Bowser's down throw of Peach and Zelda (ThrownLwWomen) is his
    CMD_VAR(e, 0) = 0;
    h->throw_flags = 0;
    FT_X4(e) = FT_X8(e) = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, speed, 0.0F);
    melee_anim_step(w, e);
    set_capture_mask(e, 0x1FF);
    if (v) thrown_enter(w, v, vmsid, speed);
    // Kirby's up throw: neither fighter is KO'd by the blast zones (x2219_b2) until its pause (throw_flags), the jump
    // taking both past the top
    if (msid == MS_THROWHI && melee_char(w, e)->base.kind == MELEE_FT_KIRBY) {
        H(e)->no_blast = 1;
        if (v) H(v)->no_blast = 1;
    }
    Entity *xv = xpartner(w, e);
    if (xv) xg_hold_thrown(w, e, xv, (u8)idx);   // (another game's fighter: its own thrown pose, no mashing out of the throw; idx is F, B, Hi, Lw as XTHROW_*)
    if (xv) xg_hold_hide(w, xv, false);   // (out of Yoshi's mouth for the throw, as his own victims: the thrown statuses leave fp->invisible off, ftCo_Thrown.c ftCo_800DE3FC)
    melee_body_timed_invincible(e, CD(w, x348));   // ftColl_8007B7A4
}

// ref: ftCo_Throw.c:ftCo_800DD1E4: the stick (or the C-stick, ftCo_800DF7F4 and friends, not read
// yet) smashed toward a direction throws that way
static bool gate_throw(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    f32 t = CD(w, x98);
    s32 msid = e->sm.id;
    if ((in->lstick[1][0] < t && in->lstick[0][0] >= t) || (in->lstick[1][0] > -t && in->lstick[0][0] <= -t))
        msid = in->lstick[0][0] * FACING(e) > 0.0F ? MS_THROWF : MS_THROWB;
    else if (in->lstick[1][1] < CD(w, attackhi3_stick_threshold_y) && in->lstick[0][1] >= CD(w, attackhi3_stick_threshold_y))
        msid = MS_THROWHI;
    else if (in->lstick[1][1] > CD(w, xB0) && in->lstick[0][1] <= CD(w, xB0))
        msid = MS_THROWLW;
    if (msid == e->sm.id) return false;
    throw_enter(w, e, msid);
    return true;
}

static void catchwait_interrupt(World *w, Entity *e)
{
    if (IN(e)->pressed & PAD_A) {   // fn_800DA4C0
        catchattack_enter(w, e);
        if (is_samus(w, e)) melee_ss_grapple_drop(w, e);   // it_802BAC3C
        return;
    }
    if (gate_throw(w, e) && is_samus(w, e)) melee_ss_grapple_drop(w, e);
}

static void throw_release(World *w, Entity *e, Entity *v, bool arg);
static void thrown_launch(World *w, Entity *e, Entity *thrower, bool down);
static void melee_xg_throw(World *w, Entity *e, Entity *v);

// ref: ftCo_Throw.c:ftCo_800DD724: the script turns the thrower (b4) and lets go (b3)
static void throw_flags(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 4)) {
        h->throw_flags &= ~(1 << 4);
        e->posture.facing = -e->posture.facing;
    }
    if (h->throw_flags & (1 << 3)) {
        h->throw_flags &= ~(1 << 3);
        set_capture_mask(e, 0);
        Entity *xv = xpartner(w, e);
        if (xv) melee_xg_throw(w, e, xv);   // another game's fighter: the throw's hit as an XHit (sm_xhit.h)
        Entity *v = partner(w, e);
        if (v) {
            throw_release(w, e, v, true);                  // ftCo_800DE2A8
            thrown_launch(w, v, e, e->sm.id == MS_THROWLW); // ftCo_800DE7C0
        }
    }
    if (CMD_VAR(e, 0) != 0 && FT_X4(e) == 0) {
        // the aerial throw's pause (the thrown fighter's animation waits at this frame)
        FT_X4(e) = 1;
        CMD_VAR(e, 0) = 0;
        MeleeExt *x = X(e);
        MV_F(e, 0xC) = x->transn_off.x;
        MV_F(e, 0x10) = x->transn_off.y;
        MV_F(e, 0x14) = x->transn_off.z;
        melee_set_anim_rate(e, 0.0F);
        Entity *v = partner(w, e);
        if (v) {
            // ref: ftCo_800DE920
            TN_STOP(v) = 1;
            if (X(v)->anim_frame == X(e)->anim_frame) {
                melee_set_anim_rate(v, 0.0F);
                TN_TIMER(v) = 0.0F;
            } else {
                TN_TIMER(v) = X(e)->anim_frame;
            }
        }
        if (e->sm.id == MS_THROWHI && melee_char(w, e)->base.kind == MELEE_FT_KIRBY) {
            h->no_blast = 0;
            if (v) H(v)->no_blast = 0;
        }
    }
}

static void throw_anim(World *w, Entity *e)
{
    // ThrowB/Hi/Lw: Fox's and Falco's blaster shots (ftFx_Throw_Anim, before ftCo_800DD724);
    // ThrowF: Mewtwo's shadow ball (ftMt_SpecialN_Shoot)
    s32 k = melee_char(w, e)->base.kind;
    if (e->sm.id == MS_THROWF) melee_mewtwo_throw_shoot(w, e);
    if (e->sm.id != MS_THROWF && (k == MELEE_FT_FOX || k == MELEE_FT_FALCO)) melee_fox_throw_anim(w, e);
    throw_flags(w, e);
    if (!melee_anim_remaining(e)) {
        // ref: ftCo_ThrowF_Anim: x2222_b0 (only Donkey Kong's) carries the thrown fighter (ftCo_8009B56C); the
        // item follow-up of a heavy item is the items'
        if (e->sm.id == MS_THROWF && k == MELEE_FT_DONKEY) melee_cargo_enter(w, e);
        else wait_or_fall(w, e);
    }
}

// ref: ftCo_ThrowF_Phys: grounded, root motion (ft_80085004); airborne (a throw whose script lifts the thrower, Kirby's
// forward, back and up throws), the root motion's speed in both axes (ft_80085134), or the speed it had when the throw
// stopped for the release
static void throw_phys(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (e->situation == SM_AIR) {
        if (FT_X4(e) != 0) {
            SELF(e).x = MV_F(e, 0x14) * FACING(e);
            SELF(e).y = MV_F(e, 0x10);
        } else {
            SELF(e).x = x->transn_off.z * FACING(e);   // ft_80085134
            SELF(e).y = x->transn_off.y;
        }
        return;
    }
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * (f32)x->facing_prev - GRV(e);
    else melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

// ref: ftCo_Thrown.c:ftCo_800DE974: the thrown fighter's animation goes on with the thrower's, a step at once
// (ftAnim_8006EBA4)
static void thrown_resume(World *w, Entity *v)
{
    TN_STOP(v) = 0;
    melee_set_anim_rate(v, 1.0F);
    melee_anim_step(w, v);
}

// ref: fn_800DD568 / fn_800DD5EC after their animation steps: the state's animation callback (ftCo_ThrowF_Anim and the
// others': the script's pause flag, cmd_vars[0], taken now, and the release), then the animation runs on, the thrown fighter's
// with it, and the thrower stands on the floor it reached (ftCommon_8007D7FC). (Without the callback, the pause flag set by
// the steps was taken on the next frame instead: the animations stopped there and the thrower stayed airborne on the floor.)
static void throw_landed(World *w, Entity *e)
{
    s32 msid = e->sm.id;
    throw_anim(w, e);
    if (e->sm.id != msid) return;   // (the callback ended the throw: the next state is in charge)
    melee_set_anim_rate(e, 1.0F);
    FT_X4(e) = 0;
    FT_X8(e) = 1;
    Entity *v = partner(w, e);
    if (v) thrown_resume(w, v);
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
}

// ref: ftCo_ThrowF_Coll and the other throws' (the same): in the air, stopped for the release, a landing restarts the
// animation (fn_800DD568: the thrower stays airborne until its script sets it down); before the stop, a landing on a solid
// floor (fn_800DD6E4: not a platform) runs the animation on to the stop (the script's cmd_vars[0]) and sets the thrower
// down there (fn_800DD5EC); after it, the air collision alone (ft_80083B68)
static void throw_coll(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (FT_X4(e) != 0) {
            if (melee_env_air(w, e, 0, true)) {   // ft_80083C00 -> fn_800DD568
                melee_set_anim_rate(e, 1.0F);
                melee_anim_step(w, e);
                throw_landed(w, e);
            }
        } else if (FT_X8(e) == 0) {
            if (melee_env_air(w, e, 0, false)) {   // ft_80083CE4(fn_800DD6E4) -> fn_800DD5EC
                // (the game loops until the script sets cmd_vars[0]; bounded here by the motion's length)
                for (s32 n = 0; CMD_VAR(e, 0) == 0 && melee_anim_remaining(e) && n < 1000; n++) melee_anim_step(w, e);
                throw_landed(w, e);
            }
        } else {
            melee_env_air(w, e, 0, true);   // ft_80083B68
        }
        return;
    }
    if (melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) return;
    // fn_800DD684
    xg_drop(w, e, XREL_DROP);
    Entity *v = partner(w, e);
    if (v) {
        melee_catch_release(w, e, v);
        melee_fall_enter(w, v);
    }
    melee_fall_enter(w, e);
}

// The throw's hit (xDF4[0]) as an XHit: its own words (the element) for its own victims (the loopback).
static void throw_xhit(World *w, Entity *e, const MeleeThrowHit *t, XHit *x)
{
    memset(x, 0, sizeof *x);
    x->credit = (s8)entity_index(w, e);
    x->damage = x->priority = t->damage;
    x->kb_damage = (f32)t->unstaled;
    x->kbg = (f32)t->kbg;
    x->wkb = (f32)t->wkb;
    x->bkb = (f32)t->bkb;
    x->angle = (s16)t->angle;
    x->element = t->element < SM_EL_COUNT ? (u16)t->element : SM_EL_NORMAL;
    x->kb_mul = x->hitlag_mul = x->sdi_mul = 1.0F;
    x->dir = -FACING(e);
    x->native[0] = t->element;
}

// ref: ftCo_Throw.c:ftCo_800DDDE4(thrower, thrown, arg): the throw's hitbox on the thrown fighter
static void throw_release(World *w, Entity *e, Entity *v, bool arg)
{
    MeleeHit *h = H(e), *vh = H(v);
    const MeleeThrowHit *t = &h->throw_hit[0];
    Entity *ep = h->x221B_b7 ? v : e, *vp = h->x221B_b7 ? e : v;   // fp3 (the one throwing), fp4
    h->hitlag_partner = -1;
    h->victim = -1;
    h->holding = 0;
    h->x221B_b7 = 0;
    melee_stale_push(w, e, v);   // ftColl_8007891C: staleness and the combo count
    if (v->hit.body.state != SM_HURT_NORMAL) melee_body_set(v, 0);
    Vec3 vec = joint_pos(w, ep, melee_part_joint(w, ep, FTPART_TRANSN2));
    if (w->rules.xg_loopback) {
        // the loopback rule (sm_xhit.h): the throw's hit through the boundary, as the victim's release takes it
        XHit x;
        throw_xhit(w, e, t, &x);
        x.pos = x.pos_prev = vec;
        xg_throw_loopback(w, e, v, &x);
    } else {
        f32 damage = melee_hit_status(v) == 0 ? t->damage : 0.0F;
        melee_add_damage(v, damage);   // ftColl_80076640
        vh->kb = melee_knockback_weight(w, v, (f32)t->kbg, (f32)t->wkb, (f32)t->bkb, t->unstaled, CD(w, x10C));
        vh->kb_angle = t->angle;
        vh->kb_dir = -FACING(e);
        vh->hurt_height = 1;
        vh->element = t->element;
        vh->source = entity_index(w, e);
        melee_calc_knockback(w, v);   // ftCo_Damage_CalcKnockback
    }
    melee_to_air(vp);             // ftCommon_8007D5D4
    if (CH(vp)->xrotn_cns) {
        uncns(w, vp);
        if (arg) {
            vec.x += FACING(vp) * CH(vp)->xrotn_off.z;
            vec.y += CH(vp)->xrotn_off.y;
            vec.z = 0.0F;
        }
        place_freed(w, ep, vp, vec, true);
    }
    vh->hitlag_partner = -1;
    vh->victim = -1;
    vh->x221B_b7 = 0;
}

// ref: ftCo_Thrown.c:ftCo_800DE7C0: the launch (ThrowLw's is DamageFlyTop) and DI
static void thrown_launch(World *w, Entity *e, Entity *thrower, bool down)
{
    MeleeHit *h = H(e);
    (void)thrower;
    // x21EC (fn_800DE798): the launch's motion change makes us thrown by the thrower again
    // (ftColl_8007B8CC): the damage states' thrown-only hitboxes hit bystanders
    h->pending_owner = (s8)entity_index(w, thrower);
    f32 facing = (h->kb_angle > 90 && h->kb_angle < 270) ? -h->kb_dir : 0.0F;
    melee_log_launch(w, e, entity_index(w, thrower), h->kb, h->kb_angle, 0.0F);
    melee_damage_launch(w, e, down ? MS_DAMAGEFLYTOP : -1, facing);
    h->launch_event = -1;
    melee_damage_di(w, e);   // ftCo_8008E5A4
}

// --- the held fighter (ref: ftCo_CapturePulled.c, ftCo_CaptureWait.c) --------------------------------

// The holder's grab joint less our XRotN (fn_800DAC78).
static Vec3 grab_offset(World *w, Entity *e)
{
    Entity *hd = partner(w, e);
    if (!hd) return v3(0.0F, 0.0F, 0.0F);
    Vec3 a = joint_pos(w, hd, CH(hd)->grab_bone);
    Vec3 b = joint_pos(w, e, melee_part_joint(w, e, FTPART_XROTN));
    return v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

// ref: fn_800DAA40: grounded, the holder's grab height is remembered (x2170); airborne, we snap
static void snap_to_grab(World *w, Entity *e)
{
    Entity *hd = partner(w, e);
    if (!hd) return;
    Vec3 d = grab_offset(w, e);
    if (e->situation == SM_GROUND) {
        H(hd)->x2170 = d.y + e->posture.pos.y - hd->posture.pos.y;
    } else {
        H(hd)->x2170 = 0.0F;
        e->posture.pos = v3_add(e->posture.pos, d);
    }
}

// ref: fn_800DAD18: follow the grab joint; true if it is too far above to stay grounded
static bool follow_grab(World *w, Entity *e)
{
    Vec3 d = grab_offset(w, e);
    bool up = d.y > CD(w, x3C4);   // x34_scale.y is 1
    e->posture.pos = v3_add(e->posture.pos, d);
    return up;
}

// ref: ftCo_CapturePulled.c:fn_800DA8E4 + fn_800DAADC (grabbed_cb)
static void capturepulled_enter(World *w, Entity *e, Entity *holder)
{
    MeleeHit *h = H(e);
    s32 msid = e->situation == SM_GROUND ? MS_CAPTUREPULLEDLW : MS_CAPTUREPULLEDHI;
    // ftCo_ReleaseItemAndVictim: no items; a held fighter of ours goes (not simulated)
    h->hitlag_partner = entity_index(w, holder);
    h->victim = entity_index(w, holder);
    h->holding = 0;
    h->x221B_b7 = 0;
    e->posture.facing = -holder->posture.facing;
    // the grab's length: percent, the holder's standing and handicap (research/melee/claims.toml
    // melee.grab.timer: first place, handicap 9 as the probe's matches start)
    f32 v = CD(w, x360) * (CD(w, x364) - (f32)(0 + 1));
    f32 s3 = CD(w, x358) * (CD(w, x35C) - 9.0F) + CD(w, x354);
    s3 = s3 + v;
    melee_grab_init(e, (e->fighter.percent * CD(w, x368)) + s3);
    MV_F(e, 0x0) = 0.0F;
    MV_U8(e, 0xC) = 0;
    MV_F(e, 0x4) = 0.0F;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    melee_stop_velocities(e);   // ftCommon_8007E2FC
    set_capture_mask(e, 0x1FF);
    snap_to_grab(w, e);
    // the state's collision, now (fp->coll_cb)
    const StateDef *d = entity_state(w, e);
    if (d && d->map) d->map(w, e);
    e->pose.bone[0].t = e->posture.pos;
}

static void capturepulledhi_phys(World *w, Entity *e) { follow_grab(w, e); }

// ref: fn_800DB230_inline: to the air, CapturePulledHi
static void capture_to_air(World *w, Entity *e, s32 msid)
{
    melee_to_air(e);
    melee_env_unlock_ecb(e);
    melee_change_motion(w, e, msid, MF_UPDATE_CMD, X(e)->anim_frame, 1.0F, 0.0F);
    snap_to_grab(w, e);
    if (!CH(e)->xrotn_cns) {
        if (melee_env_air(w, e, 0, true)) {
            // fn_800DAECC: landed at once
        }
    }
    e->pose.bone[0].t = e->posture.pos;
}

static void capturepulledlw_phys(World *w, Entity *e)
{
    if (follow_grab(w, e)) capture_to_air(w, e, MS_CAPTUREPULLEDHI);
}

// ref: ftCo_CapturePulledHi_Coll (ft_80083C00(gobj, fn_800DAECC)): landing turns it Lw
static void capturepulledhi_coll(World *w, Entity *e)
{
    if (CH(e)->xrotn_cns) return;
    if (!melee_env_air(w, e, 0, true)) return;
    melee_land_from_air(w, e);   // ftCommon_AirToGroundStateChange
    melee_change_motion(w, e, MS_CAPTUREPULLEDLW, MF_UPDATE_CMD, X(e)->anim_frame, 1.0F, 0.0F);
    snap_to_grab(w, e);
}

static void capturepulledlw_coll(World *w, Entity *e)
{
    if (CH(e)->xrotn_cns) return;
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) capture_to_air(w, e, MS_CAPTUREPULLEDHI);
}

// ref: ftCo_CaptureWait.c:fn_800DB5D8 (and the same tail of fn_800DB790 / fn_800DBAE4): the held fighter's capture mask, and
// in Yoshi's mouth hidden, with one intangible-but-for-an-egg hurtbox on XRotN (ftYs_Init_8012BAC0: ftYoshiAttributes.x120
// over the model scale); fn_800DB6C8's ftCo_800DB368 pins XRotN to Yoshi's TransN2, our position following it (ftCo_800DB464)
static void capture_hold_setup(World *w, Entity *e)
{
    Entity *hd = partner(w, e);
    if (hd && melee_char(w, hd)->base.kind == MELEE_FT_YOSHI) {
        X(e)->invisible = 1;
        H(e)->cb_accessory1 = MCB_THROWN_ACC;
        melee_hurt_set_all(e, 2);
        melee_hurt_init(e, 0, melee_part_joint(w, e, FTPART_XROTN), 1, false, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F),
                        be_f32(melee_special_attr(w, hd) + 0x120) / ATTR(w, e, model_scaling));
        melee_pin_xrotn(w, e);
    }
    set_capture_mask(e, 0x1FF);
}

// ref: ftCo_CaptureWait.c:fn_800DB6C8 (the Yoshi egg hurtbox and the tether items are theirs)
static void capturewait_enter(World *w, Entity *e)
{
    s32 msid = e->sm.id == MS_CAPTUREPULLEDHI ? MS_CAPTUREWAITHI : MS_CAPTUREWAITLW;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    Entity *hd = partner(w, e);   // fn_800DB6C8: the holder's tether item (Samus's beam: state 5 again)
    if (hd && is_samus(w, hd)) melee_ss_pull_again(w, hd);
    capture_hold_setup(w, e);
}

// --- the held fighter hit (ref: ftCo_0DC2.c, CaptureDamageHi / CaptureDamageLw) ---------------------------------------
// A hit that leaves no reaction (a pummel, any hit under the held fighter's x3C0 threshold: melee_catch_hit_pair) plays the
// flinch animation in place of CaptureWait. Its frames run the grab's timer and the mash (fn_800DB8A4) but never check it:
// a grab that runs out during the flinch breaks on the first CaptureWait frame after it.

// ref: ftCo_0DC2.c:ftCo_800DC284 / ftCo_800DC3A4 (from ftCo_Damage.c:ftCo_8008E9D0, motions 0xE0 / 0xE1 and 0xE3 / 0xE4)
void melee_capturedamage_try(World *w, Entity *e)
{
    s32 s = e->sm.id, msid;
    if (s == MS_CAPTUREWAITHI || s == MS_CAPTUREDAMAGEHI) msid = MS_CAPTUREDAMAGEHI;
    else if (s == MS_CAPTUREWAITLW || s == MS_CAPTUREDAMAGELW) msid = MS_CAPTUREDAMAGELW;
    else return;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    CW_SLOW(e) = 0.0F;   // capturedamage.x4: the mash shake's frames
    capture_hold_setup(w, e);
}

// ref: ftCo_CaptureWait.c:fn_800DB8A4
static void capture_timer_step(World *w, Entity *e)
{
    CW_FRAMES(e) += 1.0F;
    H(e)->grab_timer -= CD(w, grab_timer_decrement);
    CW_MASHED(e) = melee_grab_mash(w, e, CD(w, x3A8));
}

// ref: ftCo_CaptureDamageHi_Anim / ftCo_CaptureDamageLw_Anim, back to CaptureWait (fn_800DB790 / fn_800DBAE4)
static void capturedamage_anim(World *w, Entity *e)
{
    capture_timer_step(w, e);
    if (melee_anim_remaining(e)) return;
    melee_change_motion(w, e, e->sm.id == MS_CAPTUREDAMAGEHI ? MS_CAPTUREWAITHI : MS_CAPTUREWAITLW, MF_NONE, 0.0F, 1.0F, 0.0F);
    capture_hold_setup(w, e);
}

// The game's CaptureDamage switches between Hi and Lw (fn_800DC404, fn_800DC624, ftCo_CaptureDamageLw_Phys) without the
// situation change its CaptureWait does (ftCommon_8007D7FC / the to-air of fn_800DB230); ours changes it as CaptureWait does.

// ref: ftCo_CaptureDamageLw_Phys (fn_800DAD18; too far above the floor: CaptureDamageHi)
static void capturedamagelw_phys(World *w, Entity *e)
{
    if (follow_grab(w, e)) {
        capture_to_air(w, e, MS_CAPTUREDAMAGEHI);
        capture_hold_setup(w, e);
    }
}

// ref: ftCo_CaptureDamageHi_Coll (ft_80083C00(gobj, fn_800DC384) -> fn_800DC404)
static void capturedamagehi_coll(World *w, Entity *e)
{
    if (CH(e)->xrotn_cns) return;
    if (!melee_env_air(w, e, 0, true)) return;
    melee_land_from_air(w, e);
    melee_change_motion(w, e, MS_CAPTUREDAMAGELW, MF_UPDATE_CMD, X(e)->anim_frame, 1.0F, 0.0F);
    capture_hold_setup(w, e);
    snap_to_grab(w, e);   // fn_800DAA40
}

// ref: ftCo_CaptureDamageLw_Coll (ft_8008403C(gobj, fn_800DC624))
static void capturedamagelw_coll(World *w, Entity *e)
{
    if (CH(e)->xrotn_cns) return;
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) {
        capture_to_air(w, e, MS_CAPTUREDAMAGEHI);
        capture_hold_setup(w, e);
    }
}

static void capturejump_enter(World *w, Entity *e);

// ref: ftCo_CaptureCut.c:ftCo_CaptureCut_Enter
static void capturecut_enter(World *w, Entity *e)
{
    Entity *hd = partner(w, e);
    if (hd) melee_catch_release(w, hd, e);
    if (e->situation == SM_GROUND) GRV(e) = -FACING(e) * CD(w, x370);
    else SELF(e).x = -FACING(e) * CD(w, x370);
    melee_change_motion(w, e, MS_CAPTURECUT, MF_NONE, 0.0F, 1.0F, 0.0F);
}

void melee_capturecut_enter(World *w, Entity *e) { capturecut_enter(w, e); }

// ref: ftCo_CaptureWaitHi_Anim: the grab runs out (and mashing shortens it)
static void capturewait_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    capture_timer_step(w, e);
    if (h->grab_timer <= 0.0F) {
        Entity *hd = partner(w, e);
        bool yo = hd && melee_char(w, hd)->base.kind == MELEE_FT_YOSHI;
        if (hd && !yo) melee_catchcut_enter(w, hd, false);
        if (CW_JUMP(e) != 0 || (LSY(e) >= CD(w, tap_jump_threshold) && melee_tap_jump(w, e))) capturejump_enter(w, e);
        else capturecut_enter(w, e);
        if (yo) melee_catchcut_enter(w, hd, false);
        return;
    }
    if (CW_SLOW(e) != 0.0F) {
        CW_SLOW(e) -= 1.0F;
        if (CW_SLOW(e) <= 0.0F && CW_MASHED(e) == 0) {
            melee_set_anim_rate(e, 1.0F);
            CW_SLOW(e) = 0.0F;
        }
    }
    if (CW_SLOW(e) <= 0.0F && CW_MASHED(e) != 0) {
        CW_SLOW(e) = CD(w, x3B0);
        melee_set_anim_rate(e, CD(w, shouldered_anim_rate));
    }
}

// ref: fn_800DC014: an early jump press escapes into CaptureJump
static void capturewait_interrupt(World *w, Entity *e)
{
    if (CW_FRAMES(e) < CD(w, x3AC) && (IN(e)->pressed & (PAD_X | PAD_Y))) CW_JUMP(e) = 1;
}

static void capturewaithi_phys(World *w, Entity *e) { follow_grab(w, e); }

static void capturewaitlw_phys(World *w, Entity *e)
{
    if (follow_grab(w, e)) capture_to_air(w, e, MS_CAPTUREWAITHI);
}

static void capturewaithi_coll(World *w, Entity *e)
{
    if (CH(e)->xrotn_cns) return;
    if (!melee_env_air(w, e, 0, true)) return;
    melee_land_from_air(w, e);   // fn_800DBBF8
    melee_change_motion(w, e, MS_CAPTUREWAITLW, MF_UPDATE_CMD, X(e)->anim_frame, 1.0F, 0.0F);
    set_capture_mask(e, 0x1FF);
    snap_to_grab(w, e);
}

static void capturewaitlw_coll(World *w, Entity *e)
{
    if (CH(e)->xrotn_cns) return;
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) capture_to_air(w, e, MS_CAPTUREWAITHI);
}

static void capturecut_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) wait_or_fall(w, e);
}

static void capturecut_phys(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        melee_gr_deaccel(e, CD(w, x36C) * ATTR(w, e, ground_friction));
        melee_self_from_ground(w, e);
    } else {
        melee_phys_air(w, e);
    }
}

// ref: ftCo_CaptureCut_Coll: in the air ft_80083910 (the grounded ECB, mpColl_800474E0; land, else
// a ledge)
static void capturecut_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_to_air(e);   // fn_800DC8D8
    } else if (melee_env_air_ecb(w, e, melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true, 5)) {
        melee_land_from_air(w, e);   // fn_800DC8FC
    } else {
        melee_cliff_catch(w, e);
    }
}

// ref: ftCo_CaptureJump.c:fn_800DC070
static void capturejump_enter(World *w, Entity *e)
{
    Entity *hd = partner(w, e);
    melee_to_air(e);
    SELF(e).x = -FACING(e) * CD(w, x374);
    SELF(e).y = CD(w, x378);
    MV_F(e, 0x0) = 0.0F;
    if (hd) melee_catch_release(w, hd, e);
    melee_change_motion(w, e, MS_CAPTUREJUMP, MF_NONE, 0.0F, 1.0F, 0.0F);
}

static void capturejump_anim(World *w, Entity *e)
{
    MV_F(e, 0x0) += 1.0F;
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftCo_CaptureJump_IASA (only the aerials and the double jump are simulated)
static void capturejump_interrupt(World *w, Entity *e)
{
    if (MV_F(e, 0x0) < CD(w, x3B8)) return;
    if (melee_gate_special_air(w, e)) return;
    if (melee_gate_item_catch(w, e)) return;   // ftCo_800D7100
    if (melee_gate_escape_air(w, e)) return;
    if (melee_gate_attack_air(w, e)) return;
    melee_gate_jumpaerial(w, e);
}

static void capturejump_coll(World *w, Entity *e)
{
    // ftCo_AirCatchHit_Coll: land (mpColl_800471F8: no ledges)
    if (melee_env_air(w, e, 0, true)) melee_landing_enter(w, e);
}

// --- CatchCut (ref: ftCo_CatchCut.c) --------------------------------------------------------------

// ref: ftCo_800DA698: the holder lets go (and, with `both`, the held fighter too)
void melee_catchcut_enter(World *w, Entity *e, bool both)
{
    if (e->situation == SM_AIR) {
        SELF(e).x = -FACING(e) * CD(w, x374);
        SELF(e).y = CD(w, x378);
    } else {
        GRV(e) = -FACING(e) * CD(w, x370);
    }
    Entity *v = partner(w, e);
    if (both) xg_drop(w, e, XREL_CUT);   // held across games: its own game's grab break (sm_xhit.h)
    melee_change_motion(w, e, MS_CATCHCUT, MF_NONE, 0.0F, 1.0F, 0.0F);
    if (both && v) capturecut_enter(w, v);
}

static void catchcut_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) wait_or_fall(w, e);
}

static void catchcut_phys(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        melee_gr_deaccel(e, CD(w, x64) * ATTR(w, e, ground_friction));
        melee_self_from_ground(w, e);
    } else {
        melee_phys_air(w, e);   // ft_80084DB0
    }
}

static void catchcut_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
        return;
    }
    // ft_8008370C(gobj, ft_80082B1C): landing into Wait, or Landing when falling fast; else a ledge
    if (melee_env_air(w, e, melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true)) {
        melee_land_from_air(w, e);
        melee_landing_enter(w, e);
    } else {
        melee_cliff_catch(w, e);
    }
}

// --- thrown (ref: ftCo_Thrown.c) -----------------------------------------------------------------------

// ref: ftCo_CapturePulled.c:ftCo_800DB368: XRotN pinned to the thrower's TransN2
static void pin_xrotn(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->xrotn_cns) return;
    s32 xr = melee_part_joint(w, e, FTPART_XROTN);
    if (xr < 0) return;
    BonePose *b = &e->pose.bone[xr];
    for (int i = 0; i < 4; i++) b->r[i] = 0.0F;   // ftParts_JObjSetRotation(jobj, {0, 0, 0, 0})
    b->flags &= ~(u32)SM_BONE_QUAT;
    h->xrotn_saved = b->t;
    h->xrotn_cns = 1;
}

// ref: ftCo_Thrown.c:ftCo_800DE3FC
static void thrown_enter(World *w, Entity *e, s32 msid, f32 speed)
{
    MeleeHit *h = H(e);
    Entity *t = partner(w, e);
    if (!t) return;
    pin_xrotn(w, e);
    e->posture.facing = t->posture.facing;
    TN_STOP(e) = 0;
    melee_change_motion_src(w, e, msid, MF_NONE, 0.0F, speed, 0.0F, t);
    if (melee_char(w, t)->base.kind == MELEE_FT_YOSHI) melee_body_set(e, 2);   // ftColl_8007B62C(gobj, 2): a fighter Yoshi throws is intangible
    h->thrown_owner = entity_index(w, t);   // ftColl_8007B8CC
    h->thrown_team_owner = t->fighter.port;
    h->grab_timer = 0.0F;
    h->cb_accessory1 = MCB_THROWN_ACC;
    set_capture_mask(e, 0x1FF);
    // ftCommon_8007E358: the hip's translation the thrown animation eases from
    s32 hip = melee_part_joint(w, e, FTPART_HIPN);
    if (hip >= 0) h->hip_smooth = e->pose.bone[hip].t;
    melee_anim_step(w, e);
}

// ref: ftcommon.c:ftCommon_8007E3EC: the thrown hip eases toward the animation's by x1A6C
static void hip_ease(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    s32 hip = melee_part_joint(w, e, FTPART_HIPN);
    if (hip < 0) return;
    Vec3 *t = &e->pose.bone[hip].t;
    Vec3 d = v3(t->x - h->hip_smooth.x, t->y - h->hip_smooth.y, t->z - h->hip_smooth.z);
    h->hip_smooth.x += d.x * h->hip_scale;
    h->hip_smooth.y += d.y * h->hip_scale;
    h->hip_smooth.z += d.z * h->hip_scale;
    *t = h->hip_smooth;
}

// ref: ftCo_Thrown.c:ftCo_800DE5A4
static void thrown_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (TN_STOP(e)) {
        if (TN_TIMER(e) != 0.0F && TN_TIMER(e) == X(e)->anim_frame) {
            melee_set_anim_rate(e, 0.0F);
            TN_TIMER(e) = 0.0F;
            hip_ease(w, e);
        }
    } else {
        hip_ease(w, e);
    }
    if (h->grab_timer != 0.0F) {
        h->grab_timer -= CD(w, grab_timer_decrement);
        melee_grab_mash(w, e, CD(w, x3C8));
        if (h->grab_timer <= 0.0F) {
            if (TN_JUMP(e) || (LSY(e) >= CD(w, tap_jump_threshold) && melee_tap_jump(w, e))) capturejump_enter(w, e);
            else capturecut_enter(w, e);
        }
    }
}

// ref: ftCo_800DE508 (accessory1_cb): our position is where XRotN is, less the rest offset
static void thrown_follow(World *w, Entity *e)
{
    const MeleeHit *h = CH(e);
    Vec3 p = joint_pos(w, e, melee_part_joint(w, e, FTPART_XROTN));
    p.x = (FACING(e) * h->xrotn_off.z) + p.x;
    p.y += h->xrotn_off.y;
    p.z = 0.0F;
    e->posture.pos = p;
}

// --- grabs across games (sm_xhit.h; crossgame.md §2.10, §12) ------------------------------------------------
// Melee's grabber: MeleeHit.victim names another game's fighter too (partner() doesn't hand it out; xpartner
// does), its grab joint is the hold point, and the grab timer is its own formula over the victim's percent,
// counted by the boundary with the victim's mashing (the victim's own capturewait_anim doesn't run). Its
// victim: CaptureWait's pose, idle while held, released into the throw's launch (the knockback on its own
// weight, not the throw weight constant x10C, which is Melee's rule for its own victims), CaptureCut, or a
// fall. The command grabs (Falcon Dive, Dark Dive: MCB_CA_CATCH) take only their own game's fighters.

// ref: ftCo_800DDDE4 for another game's fighter: the throw's hit (xDF4[0]) at TransN2 as an XHit; the
// thrower's side as there (its staling; no hitlag partner)
static void melee_xg_throw(World *w, Entity *e, Entity *v)
{
    MeleeHit *h = H(e);
    const MeleeThrowHit *t = &h->throw_hit[0];
    h->hitlag_partner = -1;
    h->victim = -1;
    h->holding = 0;
    h->x221B_b7 = 0;
    melee_stale_push_xg(w, e, v);
    XHit x;
    throw_xhit(w, e, t, &x);
    x.pos = x.pos_prev = joint_pos(w, e, melee_part_joint(w, e, FTPART_TRANSN2));
    xg_throw(w, e, v, &x);
}

// Egg Lay's lay of another game's fighter (ftCo_800DE2CC's throw hit, xDF4[0] at TransN2: its damage only, no launch): the
// boundary ends the hold and the fighter's own game lays it in its own egg (xg_egg)
void melee_xg_lay(World *w, Entity *e, Entity *v)
{
    MeleeHit *h = H(e);
    const MeleeThrowHit *t = &h->throw_hit[0];
    h->hitlag_partner = -1;
    h->victim = -1;
    h->holding = 0;
    h->x221B_b7 = 0;
    melee_stale_push_xg(w, e, v);
    XHit x;
    throw_xhit(w, e, t, &x);
    x.pos = x.pos_prev = joint_pos(w, e, melee_part_joint(w, e, FTPART_TRANSN2));
    xg_egg(w, e, v, &x);
}

static bool holding_state(s32 s)
{
    return s == MS_CATCHPULL || s == MS_CATCHDASHPULL || s == MS_CATCHWAIT || s == MS_CATCHATTACK || (s >= MS_THROWF && s <= MS_THROWLW);
}

bool melee_catch_xg_drop(World *w, Entity *e) { return xg_drop(w, e, XREL_DROP); }

bool melee_xg_hold_point(const World *w, const Entity *g, Vec3 *out)
{
    Entity *e = (Entity *)g;
    // (Egg Lay's: the tongue's tip, TransN2, which its own victim's XRotN follows: ftCo_800DB368)
    s32 j = melee_ys_lay_holding(w, g) ? melee_part_joint((World *)w, e, FTPART_TRANSN2)
          : CH(g)->grab_bone >= 0 ? CH(g)->grab_bone : shield_joint((World *)w, e);
    *out = joint_pos((World *)w, e, j);
    return true;
}

// Donkey Kong's cargo (ThrowFWait0 .. ThrowAirFLw, 351..368, melee_ft_donkey.c): it holds on from his ThrowF, its throws let go through
// throw_flags (melee_xg_throw). Without it the boundary let another game's fighter go at the lift and DK carried nobody for ever (fuzz
// special_stuck ThrowFWait0, FUZZ-HNH)
static bool cargo_state(const World *w, const Entity *g)
{
    return g->sm.id >= 351 && g->sm.id <= 368 && melee_char((World *)w, (Entity *)g)->base.kind == MELEE_FT_DONKEY;
}

s32 melee_xg_holding(const World *w, const Entity *g)
{
    return holding_state(g->sm.id) || cargo_state(w, g) || melee_ys_lay_holding(w, g) ? CH(g)->victim : -1;
}

void melee_xg_let_go(World *w, Entity *g, u8 how)
{
    (void)how;
    MeleeHit *h = H(g);
    h->hitlag_partner = -1;
    h->victim = -1;
    h->holding = 0;
    h->x221B_b7 = 0;
    // the holder's CatchCut (ftCo_800DA698), as when its own victim's grab runs out; a throw plays out (the cargo's too, 361..368)
    if ((holding_state(g->sm.id) && !(g->sm.id >= MS_THROWF && g->sm.id <= MS_THROWLW)) || (cargo_state(w, g) && g->sm.id <= 360)) melee_catchcut_enter(w, g, false);
}

// capturepulled_enter's grab length (claim melee.grab.timer), counted down by grab_timer_decrement, each mash
// taking x3A8 off (melee_grab_mash's amount)
bool melee_xg_hold_timer(const World *w, const Entity *g, const Entity *v, f32 *frames, f32 *dec, f32 *mash)
{
    (void)g;
    f32 s3 = CD(w, x358) * (CD(w, x35C) - 9.0F) + CD(w, x354) + CD(w, x360) * (CD(w, x364) - 1.0F);
    *frames = v->fighter.percent * CD(w, x368) + s3;
    *dec = CD(w, grab_timer_decrement);
    *mash = CD(w, x3A8);
    return true;
}

bool melee_xg_capturable(const World *w, const Entity *v, const Entity *g)
{
    (void)w, (void)g;
    const MeleeHit *h = CH(v);
    return !h->dead && v->hit.body.state == SM_HURT_NORMAL && v->hit.body.timed == SM_HURT_NORMAL && !(h->capture_mask & 1) &&
           h->victim < 0 && !h->xrotn_cns && h->thrown_owner < 0;
}

void melee_xg_capture(World *w, Entity *v, const Entity *g)
{
    (void)g;
    s32 msid = v->situation == SM_GROUND ? MS_CAPTUREWAITLW : MS_CAPTUREWAITHI;
    melee_change_motion(w, v, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, v);
    melee_stop_velocities(v);
    set_capture_mask(v, 0x1FF);
    H(v)->grab_timer = 0.0F;
}

void melee_xg_held(World *w, Entity *v) { melee_anim_step(w, v); }

// Another game's throw has begun (sm_xhit.h XgRules.thrown): ThrownF / B / Hi / Lw on its own animation and script (thrown_enter's,
// with no thrower of ours to lend its subaction: the victim's own stands in, as for a thrower without a parts clip), in the air
// so the hold point carries it (thrown_enter's XRotN pin)
void melee_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir)
{
    (void)g;
    MeleeHit *h = H(v);
    melee_to_air(v);
    melee_change_motion(w, v, MS_THROWNF + (dir <= XTHROW_LW ? dir : XTHROW_F), MF_NONE, 0.0F, 1.0F, 0.0F);
    TN_STOP(v) = 0;
    set_capture_mask(v, 0x1FF);
    s32 hip = melee_part_joint(w, v, FTPART_HIPN);
    if (hip >= 0) h->hip_smooth = v->pose.bone[hip].t;
    melee_anim_step(w, v);
}

// the root joint follows the position (as the end of procUpdate sets it: HSD_JObjSetTranslate)
void melee_xg_pinned(World *w, Entity *v)
{
    (void)w;
    v->pose.bone[0].t = v->posture.pos;
}

Vec3 melee_xg_hold_anchor(const World *w, const Entity *v)
{
    Vec3 p = joint_pos((World *)w, (Entity *)v, melee_part_joint((World *)w, (Entity *)v, FTPART_XROTN));
    return v3(p.x - v->posture.pos.x, p.y - v->posture.pos.y, 0.0F);
}

void melee_xg_held_hit(World *w, Entity *v, const XHit *h)
{
    (void)w;
    melee_add_damage(v, h->damage);
}

// Another game's Yoshi laid it (sm_xhit.h xg_egg): Melee's own egg, YoshiEgg (its hurtbox, the timer and its mash, the egg's hits, the break),
// on Melee Yoshi's numbers (melee_ys_egg_enter_xg), facing the layer, after the lay's damage (ftCo_800DE2CC's throw hit: the damage alone)
void melee_xg_egg(World *w, Entity *v, const XEggLay *lay)
{
    set_capture_mask(v, 0);
    v->pose.bone[0].t = v->posture.pos;   // (its collision didn't run while held: its ECB history starts again where it was laid, place_freed)
    place_freed(w, v, v, v->posture.pos, false);
    if (lay->hit && melee_hit_status(v) == 0) melee_add_damage(v, lay->hit->damage);
    melee_ys_egg_enter_xg(w, v, lay->facing);
}

// ftCo_800DDDE4's victim half and ftCo_800DE7C0 on another game's throw
void melee_xg_release(World *w, Entity *v, u8 how, const XHit *x)
{
    MeleeHit *vh = H(v);
    if (how == XREL_THROW && x && x->game == SM_GAME_MELEE) {
        // the loopback's (one of ours thrown by one of ours): throw_release's damage and knockback on its own
        // words (the throw weight constant x10C, the raw element); throw_release does the rest as at home
        f32 damage = melee_hit_status(v) == 0 ? x->damage : 0.0F;
        melee_add_damage(v, damage);
        vh->kb = melee_knockback_weight(w, v, x->kbg, x->wkb, x->bkb, (u32)x->kb_damage, CD(w, x10C));
        vh->kb_angle = x->angle;
        vh->kb_dir = x->dir;
        vh->hurt_height = 1;
        vh->element = x->native[0];
        vh->source = x->attacker;
        melee_calc_knockback(w, v);
        return;
    }
    set_capture_mask(v, 0);
    // its collision didn't run while held: its ECB history starts again where it stands (place_freed); a throw's release takes
    // the plain air collision as a Melee thrower's does (ftCo_800DDDE4), from its own centre: a hold point under the floor
    // (Brawl's ThrowN, SSB64 Kirby's back throw) put it there, and the launch's first collision landed it at once (DownBound)
    v->pose.bone[0].t = v->posture.pos;
    place_freed(w, v, v, v->posture.pos, how == XREL_THROW && x);
    if (how == XREL_CUT) {
        capturecut_enter(w, v);
        return;
    }
    if (how != XREL_THROW || !x) {
        wait_or_fall(w, v);
        return;
    }
    if (v->hit.body.state != SM_HURT_NORMAL) melee_body_set(v, 0);
    f32 damage = melee_hit_status(v) == 0 ? x->damage : 0.0F;
    f32 kb = melee_knockback_at(w, v, x->kbg, x->wkb, x->bkb, x->kb_damage, v->fighter.percent, damage) * x->kb_mul;
    melee_add_damage(v, damage);
    vh->kb = kb;
    vh->kb_angle = x->angle;
    vh->kb_dir = x->dir;
    vh->hurt_height = 1;
    vh->element = x->element < SM_EL_COUNT ? (u8)x->element : MELEE_EL_NORMAL;
    vh->source = x->credit;
    melee_calc_knockback(w, v);
    melee_to_air(v);
    f32 facing = (vh->kb_angle > 90 && vh->kb_angle < 270) ? -vh->kb_dir : 0.0F;
    melee_log_launch(w, v, x->credit, vh->kb, vh->kb_angle, 0.0F);
    melee_damage_launch(w, v, -1, facing);
    vh->launch_event = -1;
    melee_damage_di(w, v);
}

// --- for the fighters' own grabs (melee_ft_*.c) ---------------------------------------------------------

// ref: ftCo_CapturePulled.c:ftCo_800DB500: while XRotN is pinned, its translation to restore
// follows the animation when the animation moves it (lb_8000B074: the joint has an AObj)
void melee_catch_anim_pinned(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!h->xrotn_cns) return;
    s32 xr = melee_part_joint(w, e, FTPART_XROTN);
    if (xr < 0) return;
    const MeleeExt *x = X(e);
    const MeleeAnimPlayer *p = x->blend_frames == 0.0F ? &x->player[0] : &x->player[1];
    if (!p->active || p->no_anim) return;
    if (mskel_drives(p, world_clip(w, p->clip), (u16)xr, melee_char(w, e)->part_joint))
        h->xrotn_saved = e->pose.bone[xr].t;   // HSD_JObjGetTranslation(parts[XRotN].joint)
}

void melee_throw_release(World *w, Entity *thrower, Entity *thrown, bool arg) { throw_release(w, thrower, thrown, arg); }
void melee_pin_xrotn(World *w, Entity *e) { pin_xrotn(w, e); }

// ref: ftCo_Thrown.c:ftCo_800DE7C0 with no victim (no x21EC): the launch and DI
void melee_thrown_launch_plain(World *w, Entity *e, Entity *thrower, bool upward)
{
    MeleeHit *h = H(e);
    f32 facing = (h->kb_angle > 90 && h->kb_angle < 270) ? -h->kb_dir : 0.0F;
    melee_log_launch(w, e, entity_index(w, thrower), h->kb, h->kb_angle, 0.0F);
    melee_damage_launch(w, e, upward ? MS_DAMAGEFLYTOP : -1, facing);
    h->launch_event = -1;
    melee_damage_di(w, e);
}

// ref: fighter.c:Fighter_procAccessory (after Collide, not in hitlag)
void melee_catch_accessory(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->in_hitlag) return;
    switch (h->cb_accessory1) {
    case MCB_CATCH_PULL_ACC: keep_in_reach(w, e); break;
    case MCB_THROWN_ACC: thrown_follow(w, e); break;
    case MCB_KIRBY_INHALED_ACC: melee_kb_inhaled_acc(w, e); break;
    default:
        if (h->cb_accessory1 < MCB_SPECIAL) return;
        melee_specials_callback(w, e, h->cb_accessory1, NULL);
        break;
    }
    e->pose.bone[0].t = e->posture.pos;
}

// --- a hit on a grab pair (ref: ftCo_Damage.c:ftCo_8008EC90's pair branch) --------------------------

// The holder's second throw hitbox on the held fighter (ref: ftCo_Thrown.c:ftCo_800DE854):
// knockback, damage and staleness, no launch.
static void held_throw1_kb(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    Entity *t = partner(w, e);
    if (!t) return;
    const MeleeThrowHit *th = &CH(t)->throw_hit[1];
    h->kb = melee_knockback_weight(w, e, (f32)th->kbg, (f32)th->wkb, (f32)th->bkb, th->unstaled, ATTR(w, e, weight));
    h->kb_angle = th->angle;
    h->kb_dir = -FACING(t);
    h->hurt_height = 1;
    h->element = th->element;
    melee_take_damage(e, th->damage);
    melee_stale_push(w, t, e);
}

// The same, launching (ref: ftCo_CaptureCut.c:ftCo_800DCFD4)
static void held_throw1_launch(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    Entity *t = partner(w, e);
    if (!t) return;
    const MeleeThrowHit *th = &CH(t)->throw_hit[1];
    if (e->hit.body.state != SM_HURT_NORMAL) melee_body_set(e, 0);
    melee_to_air(e);
    melee_stale_push(w, t, e);
    h->kb = melee_knockback_weight(w, e, (f32)th->kbg, (f32)th->wkb, (f32)th->bkb, th->unstaled, ATTR(w, e, weight));
    h->kb_angle = th->angle;
    h->kb_dir = -FACING(t);
    h->hurt_height = 1;
    h->element = th->element;
    melee_take_damage(e, th->damage);
    melee_calc_knockback(w, e);
    // the real game logs a damage at its launch: the held fighter's comes before the holder's (logged at its own
    // resolve here): the two swap places
    s16 holder_ev = H(t)->launch_event;
    melee_log_launch(w, e, entity_index(w, t), h->kb, h->kb_angle, 0.0F);
    s16 mine = h->launch_event;
    if (holder_ev >= 0 && mine > holder_ev) {
        HitEvent tmp = w->hitlog.ev[holder_ev];
        w->hitlog.ev[holder_ev] = w->hitlog.ev[mine];
        w->hitlog.ev[mine] = tmp;
        H(t)->launch_event = mine;
        h->launch_event = holder_ev;
    }
    melee_damage_launch(w, e, -1, 0.0F);
    h->launch_event = -1;
}

// ref: ftCo_Throw.c:ftCo_800DE2F0: a holder hit out of its grab takes ftCommonData.x380's
// hitbox; its fields are not read yet
// ref: ftCo_Throw.c:ftCo_800DE2F0 (after ftCommon_8007DB58): the holder of a fighter knocked out of its hold takes the
// common data's fixed hit (ftCommonData.x380: damage, angle, growth, weight-set and base knockback, element) and is
// launched by it, facing unchanged. Unmodelled, the holder stayed in CatchWait with nobody held, for good (fuzz,
// stuck_status nana 216). The hit's attribution (ftColl_800788D4: no attacker) is the engine's default here
static void holder_break_launch(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    const u8 *cd = melee_common(w);
    melee_take_dmg_cb(w, e);
    const u32 dmg = ftCommonData_x380_damage(cd);
    h->kb = melee_knockback(w, e, (f32)ftCommonData_x380_unkC(cd), (f32)ftCommonData_x380_unk10(cd), (f32)ftCommonData_x380_unk14(cd), dmg);
    h->kb_angle = ftCommonData_x380_kb_angle(cd);
    h->kb_dir = FACING(e);
    h->hurt_height = 1;
    h->element = ftCommonData_x380_element(cd);
    melee_take_damage(e, (f32)dmg);
    melee_calc_knockback(w, e);
    melee_damage_launch(w, e, -1, 0.0F);
}

void melee_catch_hit_pair(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    Entity *o = partner(w, e);
    if (!o) return;
    MeleeHit *oh = H(o);
    bool small_self = h->x221C_b0 || h->percent_temp < (f32)CD(w, x3C0);   // inlineB1
    bool small_other = oh->x221C_b0 || oh->percent_temp < (f32)CD(w, x3C0);
    if (!h->holding) {
        // the held fighter was hit
        if (small_self) {
            if (oh->kb != 0.0F) {
                if (melee_damage_hit_while_launched(w, o)) {
                    melee_damage_no_react(w, e);
                    h->applied = oh->applied;
                    h->vibrate = oh->vibrate;
                    oh->x1828 = 3;
                    return;
                }
                held_throw1_kb(w, e);
                release_pair(w, o, e);
                melee_damage_launch(w, e, -1, 0.0F);
                oh->x1828 = 1;
                return;
            }
            if (h->applied != 0) {
                // the holder freezes with us
                oh->hitlag = melee_calc_hitlag(w, h->applied, o->sm.id, oh->vibrate);
                oh->allow_sdi = 1;
                oh->in_hitlag = 1;   // directly: the pre-hitlag callback and x2219_b5, no partner walk
            }
            IN(e)->pressed = IN(e)->released = 0;
            melee_damage_no_react(w, e);
            return;
        }
        if (oh->kb != 0.0F) {
            release_pair(w, o, e);
            melee_damage_launch(w, e, -1, 0.0F);
            oh->x1828 = 1;
            return;
        }
        release_pair(w, o, e);
        melee_damage_launch(w, e, -1, 0.0F);
        holder_break_launch(w, o);
        return;
    }
    // the holder was hit
    if (melee_damage_hit_while_launched(w, e)) {
        if (oh->kb != 0.0F) {
            if (small_other) {
                oh->applied = h->applied;
                oh->vibrate = h->vibrate;
                if (melee_damage_hit_while_launched(w, e)) melee_damage_no_react(w, e);
                oh->x1828 = 2;
                return;
            }
            release_pair(w, e, o);
            melee_damage_launch(w, e, -1, 0.0F);
            oh->x1828 = 1;
            return;
        }
        if (melee_damage_hit_while_launched(w, e)) melee_damage_no_react(w, e);
        return;
    }
    if (oh->kb != 0.0F) {
        if (small_other) held_throw1_kb(w, o);
        release_pair(w, e, o);
        melee_damage_launch(w, e, -1, 0.0F);
        oh->x1828 = 1;
        return;
    }
    held_throw1_launch(w, o);
    release_pair(w, e, o);
    melee_damage_launch(w, e, -1, 0.0F);
}

// x1828 == 1: the held fighter of a pair that was hit launches (ftCommon_8007DB58, ftCo_8008E908)
void melee_catch_release_launch(World *w, Entity *e) { melee_damage_launch(w, e, -1, 0.0F); }

// --- the carried fighter (ref: ftCo_Shouldered.c; the carrier is Donkey Kong's cargo hold, melee_ft_donkey.c) ---------

// ftCo_SM_ShoulderedWait .. ShoulderedTurn, ThrownFF .. ThrownFLw (the carrier's own animations: DK's file)
enum { SM_SHOULDEREDWAIT = 267, SM_THROWNFF = 272 };
// mv.co.shouldered: x0 the mash shake's frames left (float), x4 mashed this frame
#define SH_SHAKE(e) MV_F(e, 0x0)
#define SH_MASHED(e) MV_I(e, 0x4)

// ref: ftCo_Shouldered.c:ftCo_8009C5A4: the carried fighter plays msid (the carrier's animation), at rest
void melee_shouldered_set(World *w, Entity *dk, s32 msid)
{
    Entity *v = partner(w, dk);
    if (!v) return;
    if (v->sm.id == msid && msid == MS_SHOULDEREDWAIT) return;
    melee_change_motion_src(w, v, msid, MF_NONE, 0.0F, 1.0F, 0.0F, dk);   // (x2222_b6, Ft_MF_FreezeState: metal only)
    melee_stop_velocities(v);   // ftCommon_8007E2FC
    set_capture_mask(v, 0x1FF);
    H(v)->cb_accessory1 = MCB_THROWN_ACC;   // ftCo_800DB464: the same body as ftCo_800DE508
}

// ref: ftCo_8009C640: the carry begins: the fighter's own grab timer (only its mashing takes it down)
void melee_shouldered_enter(World *w, Entity *dk, s32 msid)
{
    Entity *xv = xpartner(w, dk);
    if (xv) xg_hold_carry(w, xv, true);   // (another game's fighter, or ours on a split's other side: the boundary carries it off the floor)
    Entity *v = partner(w, dk);
    if (!v) return;
    melee_grab_init(v, (f32)(s32)(v->fighter.percent * CD(w, x4A0) + CD(w, x4A4)));
    SH_SHAKE(v) = 0.0F;
    SH_MASHED(v) = 0;
    melee_shouldered_set(w, dk, msid);
}

// ref: ftCo_800DE3FC for a cargo throw (the carried fighter is thrown by the carrier: ThrownFF .. ThrownFLw)
void melee_cargo_thrown(World *w, Entity *dk, s32 msid)
{
    Entity *v = partner(w, dk);
    if (v) thrown_enter(w, v, msid, 1.0F);
}

// The target takes the source's second throw hitbox (xDF4[1]): knockback on its own weight, the damage, the
// reaction's inputs; no launch (ftCo_800DE854's body without the staling)
static void throw1_hit(World *w, Entity *target, Entity *source, f32 kb_dir)
{
    MeleeHit *h = H(target);
    const MeleeThrowHit *th = &H(source)->throw_hit[1];
    h->kb = melee_knockback_weight(w, target, (f32)th->kbg, (f32)th->wkb, (f32)th->bkb, th->unstaled, ATTR(w, target, weight));
    h->kb_angle = th->angle;
    h->kb_dir = kb_dir;
    h->hurt_height = 1;
    h->element = th->element;
    melee_take_damage(target, th->damage);
    melee_calc_knockback(w, target);
}

// ref: ftCo_Shouldered_Anim's escape and ftCo_8009C744: both fighters take the other's second throw hitbox and are
// launched; the carried fighter is let go between them. (The damage log, ftColl_80078710, is bookkeeping.)
static void shouldered_escape(World *w, Entity *v, Entity *dk)
{
    // the carrier is hit by the carried fighter's hitbox, facing as it does
    throw1_hit(w, dk, v, FACING(dk));
    melee_log_launch(w, dk, entity_index(w, v), H(dk)->kb, H(dk)->kb_angle, 0.0F);
    melee_damage_launch(w, dk, -1, 0.0F);   // ftCo_8008E908(gobj1, 0)
    H(dk)->launch_event = -1;
    // the carried fighter, parted from it, by the carrier's
    release_pair(w, dk, v);                  // ftCo_800DC920
    throw1_hit(w, v, dk, -FACING(dk));
    melee_log_launch(w, v, entity_index(w, dk), H(v)->kb, H(v)->kb_angle, 0.0F);
    melee_damage_launch(w, v, -1, 0.0F);
    H(v)->launch_event = -1;
}

// ref: ftCo_Shouldered_Anim: every mash takes x4A8 off the grab timer (more in the air), and shakes the shoulder
static void shouldered_anim(World *w, Entity *e)
{
    Entity *dk = partner(w, e);
    if (!dk) return;
    f32 mash = dk->situation == SM_GROUND ? CD(w, x4A8) : CD(w, x4A8) * CD(w, x4AC);
    SH_MASHED(e) = melee_grab_mash(w, e, mash);
    if (H(e)->grab_timer <= 0.0F) {
        shouldered_escape(w, e, dk);
        return;
    }
    if (SH_SHAKE(e) != 0.0F) {
        SH_SHAKE(e) -= 1.0F;
        if (SH_SHAKE(e) <= 0.0F && !SH_MASHED(e)) {
            melee_set_anim_rate(e, 1.0F);
            SH_SHAKE(e) = 0.0F;
        }
    }
    if (SH_SHAKE(e) <= 0.0F && SH_MASHED(e) && e->sm.id == MS_SHOULDEREDWAIT) {
        SH_SHAKE(e) = CD(w, x3B0);
        melee_set_anim_rate(e, CD(w, shouldered_anim_rate));
    }
}

// The throw pieces a cargo throw state shares with the common ones (ftCo_800DD724, ftCo_ThrowF_Phys)
void melee_throw_flags(World *w, Entity *e) { throw_flags(w, e); }
void melee_throw_phys(World *w, Entity *e) { throw_phys(w, e); }

// --- the table ----------------------------------------------------------------------------------------

const MeleeStateDef *melee_catch_state_def(s32 msid)
{
#define D(id, name, sm, upd, intr, phys, map)                                                                        \
    case id: {                                                                                                     \
        static const MeleeStateDef s = { { name, id, -1, upd, intr, phys, map }, sm, MOVE_DEFAULT };                \
        return &s;                                                                                                 \
    }
#define DM(id, name, sm, move, upd, intr, phys, map)                                                                 \
    case id: {                                                                                                     \
        static const MeleeStateDef s = { { name, id, -1, upd, intr, phys, map }, sm, move };                        \
        return &s;                                                                                                 \
    }
    switch (msid) {
    D(MS_CATCH, "Catch", SM_CATCH, catch_anim, NULL, catch_phys, catch_coll)
    D(MS_CATCHPULL, "CatchPull", SM_CATCH, catchpull_anim, NULL, catch_phys, hold_coll)
    D(MS_CATCHDASH, "CatchDash", SM_CATCHDASH, catch_anim, NULL, catchdash_phys, catch_coll)
    D(MS_CATCHDASHPULL, "CatchDashPull", SM_CATCHDASH, catchpull_anim, NULL, catch_phys, hold_coll)
    D(MS_CATCHWAIT, "CatchWait", SM_CATCHWAIT, NULL, catchwait_interrupt, catch_phys, hold_coll)
    DM(MS_CATCHATTACK, "CatchAttack", SM_CATCHATTACK, MOVE_CATCHATTACK, catchattack_anim, NULL, catch_phys, hold_coll)
    D(MS_CATCHCUT, "CatchCut", SM_CATCHCUT, catchcut_anim, NULL, catchcut_phys, catchcut_coll)
    DM(MS_THROWF, "ThrowF", SM_THROWF, MOVE_THROWF, throw_anim, NULL, throw_phys, throw_coll)
    DM(MS_THROWB, "ThrowB", SM_THROWB, MOVE_THROWB, throw_anim, NULL, throw_phys, throw_coll)
    DM(MS_THROWHI, "ThrowHi", SM_THROWHI, MOVE_THROWHI, throw_anim, NULL, throw_phys, throw_coll)
    DM(MS_THROWLW, "ThrowLw", SM_THROWLW, MOVE_THROWLW, throw_anim, NULL, throw_phys, throw_coll)
    D(MS_CAPTUREPULLEDHI, "CapturePulledHi", SM_CAPTUREPULLEDHI, NULL, NULL, capturepulledhi_phys, capturepulledhi_coll)
    D(MS_CAPTUREWAITHI, "CaptureWaitHi", SM_CAPTUREWAITHI, capturewait_anim, capturewait_interrupt, capturewaithi_phys, capturewaithi_coll)
    D(MS_CAPTUREDAMAGEHI, "CaptureDamageHi", SM_CAPTUREDAMAGEHI, capturedamage_anim, NULL, capturewaithi_phys, capturedamagehi_coll)
    D(MS_CAPTUREPULLEDLW, "CapturePulledLw", SM_CAPTUREPULLEDLW, NULL, NULL, capturepulledlw_phys, capturepulledlw_coll)
    D(MS_CAPTUREWAITLW, "CaptureWaitLw", SM_CAPTUREWAITLW, capturewait_anim, capturewait_interrupt, capturewaitlw_phys, capturewaitlw_coll)
    D(MS_CAPTUREDAMAGELW, "CaptureDamageLw", SM_CAPTUREDAMAGELW, capturedamage_anim, NULL, capturedamagelw_phys, capturedamagelw_coll)
    D(MS_CAPTURECUT, "CaptureCut", SM_CAPTURECUT, capturecut_anim, NULL, capturecut_phys, capturecut_coll)
    D(MS_CAPTUREJUMP, "CaptureJump", SM_CAPTUREJUMP, capturejump_anim, capturejump_interrupt, melee_phys_air, capturejump_coll)
    D(MS_THROWNF, "ThrownF", SM_THROWNF, thrown_anim, NULL, NULL, NULL)
    D(MS_THROWNB, "ThrownB", SM_THROWNB, thrown_anim, NULL, NULL, NULL)
    D(MS_THROWNHI, "ThrownHi", SM_THROWNHI, thrown_anim, NULL, NULL, NULL)
    D(MS_THROWNLW, "ThrownLw", SM_THROWNLW, thrown_anim, NULL, NULL, NULL)
    D(MS_SHOULDEREDWAIT, "ShoulderedWait", SM_SHOULDEREDWAIT, shouldered_anim, NULL, NULL, NULL)
    D(MS_SHOULDEREDWALKSLOW, "ShoulderedWalkSlow", SM_SHOULDEREDWAIT + 1, shouldered_anim, NULL, NULL, NULL)
    D(MS_SHOULDEREDWALKMIDDLE, "ShoulderedWalkMiddle", SM_SHOULDEREDWAIT + 2, shouldered_anim, NULL, NULL, NULL)
    D(MS_SHOULDEREDWALKFAST, "ShoulderedWalkFast", SM_SHOULDEREDWAIT + 3, shouldered_anim, NULL, NULL, NULL)
    D(MS_SHOULDEREDTURN, "ShoulderedTurn", SM_SHOULDEREDWAIT + 4, shouldered_anim, NULL, NULL, NULL)
    D(MS_THROWNFF, "ThrownFF", SM_THROWNFF, thrown_anim, NULL, NULL, NULL)
    D(MS_THROWNFB, "ThrownFB", SM_THROWNFF + 1, thrown_anim, NULL, NULL, NULL)
    D(MS_THROWNFHI, "ThrownFHi", SM_THROWNFF + 2, thrown_anim, NULL, NULL, NULL)
    D(MS_THROWNFLW, "ThrownFLw", SM_THROWNFF + 3, thrown_anim, NULL, NULL, NULL)
    default: return NULL;
    }
#undef D
#undef DM
}
