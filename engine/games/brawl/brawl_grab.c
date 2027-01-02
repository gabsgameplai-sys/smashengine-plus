// brawl_grab.c — grabs and throws: catch boxes (PSA 06 0A), the Grab phase (the victim search and
// the catch), holding (Capture_Pulled, Capture_Wait: the victim is pulled to the grabber's ThrowN),
// throws (06 0E / 06 0F: Throw, Capture_Thrown and the throw's hit).
//
// The link between the two fighters is BrawlExt.catch_victim / captured_by (entity indices); the
// bone positions the capture reads are the ones Place left (BrawlExt.node_*).
#include <stdio.h>
#include <string.h>

#include "brawl_fxevent.h"
#include "sm_wide.h"
#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_cliff.h"
#include "brawl_damage.h"
#include "brawl_hit.h"
#include "brawl_hitfx.h"
#include "brawl_kirby_copy.h"
#include "brawl_math.h"
#include "brawl_script.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_sound.h"
#include "brawl_swallow.h"
#include "brawl_tread.h"
#include "brawl_uniq.h"

static f32 as_scalar(u32 v) { return (f32)(s32)v / 60000.0F; }

static Entity *partner(World *w, s8 idx)
{
    return (idx >= 0 && idx < w->nentities && w->entities[idx].kind == SM_KIND_FIGHTER) ? &w->entities[idx] : NULL;
}

// Throw_Kirby: the throws that carry the thrown fighter along (Kirby's forward and up throws, Meta Knight's up throw;
// ftStatusUniqProcessThrowKirby). A fighter's Catch_Wait override changes to it (Meta Knight's: 02 05 puts "never" on
// the common 10102 -> Throw, then its own 10102 -> 0xF1).
#define BST_THROW_KIRBY 0xF1

static void la_on(BrawlExt *x, int n) { x->la_bit[n / 32] |= 1u << (n % 32); }
static void la_off(BrawlExt *x, int n) { x->la_bit[n / 32] &= ~(1u << (n % 32)); }

// Clung_Captain / Clung_Ganon (0xCF / 0xE6): the victim of Falcon's and Ganondorf's Dive, clinging to the grabber's own status
static bool is_cling(s32 status) { return status == 0xCF || status == 0xE6 || (status >= 0xD6 && status <= 0xD8); }   // (+ Clung_Diddy, Clung_Damage_Diddy, Clung_Thrown_Diddy: Diddy's Monkey Flip)

// Catched_Ganon .. Catched_Air_End_Ganon (231..234, ftStatusUniqProcessCatched*Ganon): the victim of Ganondorf's Flame Choke. Held like a
// thrown fighter: updatePosThrown puts it under its HipN (the grabber's animation drives XRotN)
static bool is_catched_ganon(s32 status) { return status >= 0xE7 && status <= 0xEA; }

// Koopa_Dived (0xEE, ftStatusUniqProcessKoopaDived): the victim of Bowser's Flying Slam. Held like a thrown fighter (Capture_Thrown): its
// XRotN on the grabber's ThrowN, its position under its HipN (updatePosThrown), playing the grabber's motion 0x1BA (SpecialSZitabata)
static bool is_dived(s32 status) { return status == 0xEE; }

// Bitten_Wario_Start / Bitten_Wario / Bitten_Wario_End (0xCC..0xCE, ftStatusUniqProcessBittenWario*): the victim of Wario's Chomp. Held like a thrown
// fighter (updatePosThrown, the grabber's animation of the motions 394..399 + the size offset on its ThrowN); claim brawl.wario.bitten
static bool is_bitten(s32 status) { return status >= 0xCC && status <= 0xCE; }

// Yoshi's tongue holds in statuses of its own: Capture_Pulled_Yoshi (0x107) is the common Pulled's twin (the machinery below treats it as that)
static s32 cap_base(s32 status) { return status == 0x107 ? BST_CAPTURE_PULLED : status; }

// Capture_Wait_Yoshi / Capture_Damage_Yoshi (0x108 / 0x109, ftStatusUniqProcessCaptureWaitYoshi / DamageYoshi): the fighter in Yoshi's mouth, hidden, held
// like a thrown one (updatePosThrown), its body a sphere of 3 on node 302 (claim brawl.yoshi.capture-statuses)
static bool in_mouth(s32 status) { return status == 0x108 || status == 0x109; }

static bool is_capture(s32 status)
{
    status = cap_base(status);
    return in_mouth(status) || brawl_swallow_held(status) || status == BST_CAPTURE_PULLED || status == BST_CAPTURE_WAIT || status == 0x3F || status == BST_CAPTURE_THROWN ||
           is_cling(status) || is_catched_ganon(status) || is_dived(status) || is_bitten(status) || status == BST_CAPTURE_YOSHI || BRAWL_IS_SHOULDERED(status);
}

// the held ones; Kirby's victim stays one through its star and the throw (sw_kb), Dedede's is let go of at the star
static bool is_capture_x(const BrawlExt *x, s32 status) { return is_capture(status) || (x->sw_kb && brawl_swallow_status(status)); }

// --- script ops ---------------------------------------------------------------------------------------

// ref: soCollisionCatchModuleImpl::notifyEventAnimCmd (0x80756B6C): 06 0A creates catch box `id`
// (id, bone, size, offset x/y/z, the victim's status, target kinds), 06 0C clears one, 06 0D all;
// soCollisionAttackModuleImpl (06 0E Throw Specifier: use 0 the throw's hit, 1 the grab break's;
// 06 0F Throw Applier: the throw's hit on the held fighter).
void brawl_psa_grab(World *w, Entity *e, u32 ev, const u32 *pr, u32 np)
{
    BrawlExt *x = brawl_ext(e);
    u32 code = (ev >> 16) & 0xFF;
    switch (code) {
    case 0x0A:
        if (np >= 8 && pr[1] < BRAWL_CATCH_BOXES) {
            BrawlCatchBox *b = &x->catch_box[pr[1]];
            b->on = 1;
            b->art = 0;
            b->bone = brawl_node(brawl_char(w, e), (s32)pr[3]);
            b->size = as_scalar(pr[5]);
            b->off = v3(as_scalar(pr[7]), as_scalar(pr[9]), as_scalar(pr[11]));
            b->action = (s32)pr[13];
            b->target = (u8)pr[15];
        }
        break;
    case 0x0C:
        if (np >= 1 && pr[1] < BRAWL_CATCH_BOXES) x->catch_box[pr[1]].on = 0;
        break;
    case 0x0D:
        memset(x->catch_box, 0, sizeof x->catch_box);
        break;
    case 0x0E:
        if (np >= 8 && pr[1] < 2) {
            BrawlThrowSpec *t = &x->throw_spec[pr[1]];
            t->set = 1;
            t->damage = (f32)(s32)pr[5];
            t->angle = (s32)pr[7];
            t->kbg = (f32)(s32)pr[9];
            t->wkb = (f32)(s32)pr[11];
            t->bkb = (f32)(s32)pr[13];
            t->element = pr[15];
            // (argument 15, a flag the other fighters' throws set: Lucas's down throw clears it and its victim is in hitlag, probe hits_lucas_dthrow)
            t->hitlag = np >= 15 && pr[29] == 0;
            t->hitlag_mul = np >= 10 ? as_scalar(pr[19]) : 1.0F;
            t->se_level = np >= 13 ? (u8)(pr[23] & 3) : 0;
            t->se_type = np >= 13 ? (u8)(pr[25] & 0x1F) : 0;
        }
        break;
    case 0x0F:
        // ref: soCollisionAttackModuleImpl::hitAbsolute (0x80745990) only queues the absolute attack (flag +0x58); the collision
        // phase makes the hit after the whole script step, so a turn later in the same frame (a back throw's 05 00 reverse lr
        // follows 06 0F) is already made: the launch is in the facing after it. Claim brawl.grab.throw-lr.
        x->throw_pend = 1;
        break;
    default:
        break;
    }
}

// ref: soCollisionCatchModuleImpl::notifyEventAnimCmd on an article (Olimar's Pikmin: wnPikminPikmin's scripts make the catch boxes and the throws of the fighter that
// owns it): 06 0A makes a box of the fighter's on the article's bone, the others are the fighter's own
void brawl_pikmin_grab_op(World *w, Entity *art, u32 ev, const u32 *pr, u32 np)
{
    Entity *o = article_owner(w, art);
    if (!o || o->kind != SM_KIND_FIGHTER) return;
    u32 code = (ev >> 16) & 0xFF;
    if (code == 0x0A) {
        if (np >= 8 && pr[1] < BRAWL_CATCH_BOXES) {
            BrawlCatchBox *b = &brawl_ext(o)->catch_box[pr[1]];
            b->on = 1;
            b->art = (s16)(entity_index(w, art) + 1);
            b->bone = (s16)pr[3];
            b->size = as_scalar(pr[5]);
            b->off = v3(as_scalar(pr[7]), as_scalar(pr[9]), as_scalar(pr[11]));
            b->action = (s32)pr[13];
            b->target = (u8)pr[15];
        }
        return;
    }
    brawl_psa_grab(w, o, ev, pr, np);
}

// --- the Grab phase ---------------------------------------------------------------------------------------

// Whether `v` can be caught now. ref: Fighter::notifyEventChangeStatus (0x8083BDA0) ->
// soCollisionHitModuleImpl::setCheckCatch: every part together, off when the status's ftStatusData
// word 0 has bit 27 (LA-Bits 0x18 / 0x2C, also read there, aren't simulated: claim brawl.grab.catchable).
static bool catchable(World *w, const Entity *v)
{
    const BrawlExt *x = brawl_cext(v);
    const BrawlChar *c = brawl_char(w, v);
    if (x->sit_special || x->captured_by >= 0 || x->catch_victim >= 0) return false;
    if (x->status >= 0 && (u32)x->status < c->nactions && c->ft_status && (c->ft_status[x->status][0] & (1u << 27)))
        return false;
    return v->hit.body.state < 2 && v->hit.body.timed < 2;
}

// A catch box's centre: on TopN (bone 0, every box the traces saw) the grabber's position plus (lr * z, y) (the
// probe's box centres at the Catch frames); on another bone (Falco's, Yoshi's, Samus's, Lucas's hands),
// that bone's position plus the offset turned by its rotation, as a hitbox's (claim brawl.grab.catch-bone).
static Vec3 box_centre(const World *w, const Entity *g, const BrawlCatchBox *b)
{
    const BrawlChar *c = brawl_char(w, g);
    Vec3 tip;
    if (b->art > 0 && b->art <= w->nentities) {   // a Pikmin's box: the article's bone, as a hitbox of it is placed
        Vec3 p = brawl_art_bone_point(w, &w->entities[b->art - 1], b->bone, b->off);
        return v3(p.x, p.y, 0.0F);
    }
    // a tether's hook carries the catch node out (brawl_article.c: claim brawl.tether.tip)
    // (Zero Suit Samus's whip is out of the plane: its z is read)
    if (b->bone > 0 && b->bone == c->bone_ref[0] && brawl_art_tether_tip(w, g, (s32)b->on - 1, &tip)) return v3(tip.x, tip.y, c->base.kind == 0x18 ? tip.z : 0.0F);
    if (b->bone > 0 && b->bone != c->topn && b->bone < (s16)c->skel.njoints) {
        static Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, g, m);
        if (c->base.kind == 0x04) {
            // Yoshi's tongue boxes test the bone as the previous frame's pose has it (the probe's Egg Lay: the catches of six timings,
            // from frame 16 on, come one frame behind the current pose's; claim brawl.yoshi.tongue-lag)
            Mat43 root;
            brawl_skel_root(w, g, &root);
            f32 fr = brawl_cext(g)->frame - brawl_cext(g)->rate;
            nb = brawl_skel_pose_at(w, g, brawl_cext(g)->motion, fr < 0.0F ? 0.0F : fr, &root, m);
        }
        if ((u32)b->bone < nb) {
            const Mat43 *bm = &m[b->bone];
            Vec3 p = v3(bm->m[3][0], bm->m[3][1], 0.0F);
            const f32 *o = &b->off.x;
            for (int i = 0; i < 3; i++) {
                f32 l2 = bm->m[i][0] * bm->m[i][0] + bm->m[i][1] * bm->m[i][1] + bm->m[i][2] * bm->m[i][2];
                if (!(l2 > 0.0F) || o[i] == 0.0F) continue;
                f32 k = o[i] / sm_sqrtf(l2);
                p.x += bm->m[i][0] * k, p.y += bm->m[i][1] * k;
            }
            return p;
        }
    }
    // (TopN's offset turns with the model, not with lr: a pivot grab flips lr at once but the model turns later, so Samus's Catch_Turn boxes
    // 1..3, offset z = -20 / -12.5 / -5, sit in front of her: the probe's tether_samus_pivot_a; claim brawl.grab.topn-rot-lr)
    const BrawlExt *xg = brawl_cext(g);
    s32 lr = xg->rot_lr_on ? xg->rot_lr : g->posture.facing;
    const f32 wk = g->kind == SM_KIND_FIGHTER ? sm_wide_k_of(w->rules.wide) : 1.0F;   // (the wide rule: the offset from TopN stretches with the body)
    return v3(g->posture.pos.x + (f32)lr * b->off.z * wk, g->posture.pos.y + b->off.y, 0.0F);
}

// Catch box `b` against the victim's hurtboxes: a sphere at its centre, radius the box size.
static s32 box_hits(World *w, const Entity *g, const BrawlCatchBox *b, const Entity *v)
{
    const BrawlChar *cv = brawl_char(w, v);
    Vec3 p = box_centre(w, g, b);
    for (u32 j = 0; j < v->hit.body.nhurt; j++) {
        const Hurtbox *hu = &v->hit.hurt[j];
        if (hu->state == SM_HURT_NONE || hu->state == SM_HURT_INTANGIBLE) continue;
        // an arm or tail part (hurtbox region 1 or 2) can't be caught: Link's Clawshot reaches Fox's hand at the end of its reach and
        // doesn't grab (claim brawl.grab.catchable-parts; tests/brawl/tether_link_whiff)
        if (!(hu->flags & SM_HURTF_GRABBABLE)) continue;
        if (hit_test_capsules(p, p, g->kind == SM_KIND_FIGHTER && sm_wide_k_of(w->rules.wide) != 1.0F ? sm_wide_radius(sm_wide_k_of(w->rules.wide), b->size) : b->size, hu->wa, hu->wb, hu->radius * cv->model_scale)) return (s32)j;
    }
    return -1;
}

// The catch: the victim goes into the box's status (Capture_Pulled), the grabber into Catch_Pull.
// ref: soCatchModuleImpl::checkOrder (0x807704F4) -> soCaptureModuleImpl::check / capture
// (0x8077196C / 0x80770D80), then the grabber's status change (Catch_Pull's init clears the boxes).
static void catch_victim(World *w, Entity *g, u32 box, s32 hurt, Entity *v)
{
    BrawlExt *xg = brawl_ext(g), *xv = brawl_ext(v);
    s32 action = xg->catch_box[box].action;
    HitEvent *ev = hitlog_add(w, SM_HEV_GRAB, (s8)entity_index(w, g), (s8)entity_index(w, v));
    // (the event's hit index is the victim's hurtbox the sphere touched first: the probe's log_ci, claim brawl.grab.event-index)
    if (ev) ev->hitbox = (s8)(hurt >= 0 ? hurt : (s32)box);
    xg->catch_age = xg->catch_box[0].on ? (u8)(xg->catch_box[0].on - 1) : 0;   // (a tether's pull goes by it)
    memset(xg->catch_box, 0, sizeof xg->catch_box);
    xg->catch_victim = (s8)entity_index(w, v);
    xv->captured_by = (s8)entity_index(w, g);
    brawl_change_status(w, v, action);
    // (Yoshi's tongue pulls from its first frame, as a tether does: the victim's node is taken from its new pose below)
    // a tether's first pulled frame moves the victim by the node's offset from its new pose's XRotN (the pose Capture_Pulled
    // starts in), not the stale one Place left (claim brawl.tether.first-pull)
    Vec3 tipv;
    if (brawl_art_tether_tip(w, g, (s32)xg->catch_age, &tipv) || brawl_char(w, g)->base.kind == 0x0B || brawl_char(w, g)->base.kind == 0x06 || brawl_char(w, g)->base.kind == 0x16 || brawl_char(w, g)->base.kind == 0x04 || brawl_char(w, g)->base.kind == 0x05 || brawl_char(w, g)->base.kind == 0x25 || brawl_char(w, g)->base.kind == 0x15 || brawl_char(w, g)->base.kind == 0x0C || brawl_char(w, g)->base.kind == 0x21 || brawl_char(w, g)->base.kind == 0x1B || brawl_char(w, g)->base.kind == 0x19) {
        Mat43 vm[SM_MAX_BONES];
        u32 vn = brawl_skel_pose(w, v, vm);
        s16 xr = brawl_char(w, v)->xrotn;
        if (xr >= 0 && (u32)xr < vn) xv->node_xrot = v3(vm[xr].m[3][0], vm[xr].m[3][1], vm[xr].m[3][2]);
    }
    // (a dash grab's pull is its own status, Catch_Dash_Pull 0x37; a pivot grab's is the standing one, 0x35: the probe, Link's
    // Catch_Turn into Catch_Pull; claim brawl.grab.dash-pull)
    // (a fighter's own catch, like Falcon's Dive, goes to its cling: BrawlUniq.catch_status)
    s32 gs = brawl_special_catch_status(w, g, action);
    if (brawl_char(w, g)->base.kind == 0x19) {   // (the node the first pull reads is the Pikmin's place, not his hand's)
        const Entity *pk = brawl_pikmin_active(w, g, 0);
        if (pk) xg->node_throw = v3(pk->posture.pos.x, pk->posture.pos.y, 0.0F);
    }
    if (gs != BRAWL_CATCH_STAY) brawl_change_status(w, g, gs >= 0 ? gs : brawl_cext(g)->status == 0x36 ? 0x37 : BST_CATCH_PULL);   // (Olimar stays in his Catch: his Pikmin holds)
    // (changed from a link event in the middle of the frame, the status's subaction runs its first frame's events now, as
    // soMotionModuleImpl::changeMotion does: the probe's Falcon Dive hitbox on the cling's frame 2)
    if (gs >= 0 && gs != BRAWL_CATCH_STAY) brawl_psa_run_fresh(w, g);
    // (Lucario's Force Palm holds the victim from the throw's own first pose: the probe's first pull is the distance to the node of that pose)
    if (gs >= 0 && brawl_char(w, g)->base.kind == 0x21) {
        Mat43 gm[SM_MAX_BONES];
        u32 gn = brawl_skel_pose(w, g, gm);
        brawl_grab_nodes(w, g, gm, gn);
    }
}

// ref: soCollisionCatchModuleImpl::checkLog (0x80756728) / soCatchModuleImpl::notifyEventCollisionCatch
// (0x807705CC): of the fighters a box touches, the nearest in x in front of the grabber.
static void grab(World *w, Entity *g)
{
    if (g->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(g);
    bool any = false;
    for (u32 b = 0; b < BRAWL_CATCH_BOXES; b++) any |= x->catch_box[b].on != 0;
    if (!any || x->captured_by >= 0) return;
    s8 gi = (s8)entity_index(w, g);
    Entity *best = NULL;
    u32 best_box = 0;
    s32 best_hurt = -1;
    f32 best_d = 3.40282347e38F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        // (one player's bodies never grab each other: Popo and Nana; ARCHITECTURE §2.9)
        if (i == gi || v->kind != SM_KIND_FIGHTER || v->fighter.port == g->fighter.port) continue;
        s32 box = -1, hurt = -1;
        BrawlContactFeed feed;
        if (!entity_peer(v, g)) {
            // another game's fighter, or this game's on the other side of a split (sm_xhit.h): its game answers for its body; the box is a sphere, not swept
            if (!xg_grab_crossing(w, g, v)) continue;
            for (u32 b = 0; b < BRAWL_CATCH_BOXES && box < 0; b++) {
                const BrawlCatchBox *cb = &x->catch_box[b];
                Vec3 p = v3(g->posture.pos.x + (f32)g->posture.facing * cb->off.z, g->posture.pos.y + cb->off.y, 0.0F);
                // (Yoshi's tongue boxes ride the tongue's bone, a frame behind: box_centre, as for our own fighters. Placed at TopN they never reached
                // another game's fighter, research/crossgame.md §24.2)
                if (brawl_char(w, g)->base.kind == 0x04 && cb->bone > 0 && cb->bone != brawl_char(w, g)->topn) p = box_centre(w, g, cb);
                if (cb->on && xg_grab_reach(w, g, v, p, p, cb->size, true, true)) box = (s32)b;
            }
        } else if (w->xholds.n && xg_held_by(w, v) >= 0) {
            continue;   // held by another game's fighter
        } else if (oracle(w, v, "hit.contacts", &feed, sizeof feed)) {
            for (u32 k = 0; k < feed.n && k < BRAWL_FEED_CONTACTS; k++)
                if (feed.c[k].kind == SM_HEV_GRAB && feed.c[k].attacker == gi) box = feed.c[k].hitbox;
        } else if (catchable(w, v) && brawl_special_can_catch(w, g, v)) {
            // (of the boxes that touch, the one with the highest target kind (06 0A's 7th argument) names the event's hurtbox, the first of
            // equals: the probe's Flame Choke in the air, whose box 1 (kind 3) reaches only the head and box 0 (kind 2) the body, logs
            // [head, 1]; Falcon's Dive box 0 (kind 3) the head and box 1 (kind 1) the body, [head, 0]; claim brawl.grab.event-index)
            for (u32 b = 0; b < BRAWL_CATCH_BOXES; b++) {
                if (!x->catch_box[b].on) continue;
                // a box's target kind (06 0A's 7th argument): 1 reaches a grounded fighter only, 2 an airborne one only, 3 both (the probe: Kirby's Inhale
                // box 0 (kind 2) never catches the grounded Fox it overlaps for eight frames while box 1 (kind 3) does; claim brawl.grab.target-kind; scoped to Kirby: Yoshi's tongue box (Egg Lay) catches a standing fighter whatever its value)
                if (brawl_char(w, g)->base.kind == 0x05 && (x->catch_box[b].target == 1 && v->situation != SM_GROUND) || (brawl_char(w, g)->base.kind == 0x05 && x->catch_box[b].target == 2 && v->situation == SM_GROUND)) continue;
                if (w->rules.xg_loopback) {
                    // the loopback rule (sm_xhit.h): the victim's geometry through the boundary (brawl_xg_test_grab)
                    const BrawlCatchBox *cb = &x->catch_box[b];
                    Vec3 p = v3(g->posture.pos.x + (f32)g->posture.facing * cb->off.z, g->posture.pos.y + cb->off.y, 0.0F);
                    if (box < 0 && xg_grab_touch_loopback(w, g, v, p, p, cb->size)) box = (s32)b;
                } else {
                    s32 h = box_hits(w, g, &x->catch_box[b], v);
                    // (boxes on a bone other than TopN keep the first: Link's and Toon Link's hook boxes 0 / 1 / 2 have kinds 1 / 3 / 1 and the
                    // probe names box 0; our tip is fitted, so which of them touch isn't known)
                    bool top = x->catch_box[b].bone <= 0 || x->catch_box[b].bone == brawl_char(w, g)->topn;
                    if (h >= 0 && (box < 0 || (top && x->catch_box[b].target > x->catch_box[box].target))) box = (s32)b, hurt = h;
                }
            }
        }
        if (box < 0 || box >= BRAWL_CATCH_BOXES) continue;
        // (another game's fighter in our units: sm_xhit.h)
        f32 dx = (v->game == g->game ? v->posture.pos.x : v->posture.pos.x * xg_unit_ratio(w, v, g)) - g->posture.pos.x;
        if (dx * (f32)g->posture.facing < 0.0F) continue;   // front only
        f32 d = sm_absf(dx);
        if (d < best_d || (d == best_d && best && sm_tiebreak_prefer(w, entity_index(w, best), i, SM_TIE_GRAB))) {   // equally near: the first, or the tiebreak rule's draw
            best_d = d;
            best = v;
            best_box = (u32)box;
            best_hurt = hurt;
        }
    }
    if (!best) return;
    if (!entity_peer(best, g)) {
        // across games (or to our own body on a split's other side, which the boundary holds as it found it): xgame.grab_priority may
        // make it whiff; the victim takes its own captured pose
        if (!xg_capture(w, g, best)) return;
        const s32 action = x->catch_box[best_box].action;
        memset(x->catch_box, 0, sizeof x->catch_box);
        x->catch_victim = (s8)entity_index(w, best);
        // a fighter's own catch (Koopa Klaw, Flame Choke, Inhale, Egg Lay, Falcon Dive, Monkey Flip ..): the holder goes to its own catch status as at home
        // and holds the fighter until that move's throw (06 0F: brawl_throw_apply) or its end; its victim takes its own game's held pose
        const s32 gs = brawl_special_catch_status(w, g, action);
        if (gs >= 0 && gs != BRAWL_CATCH_STAY) {
            x->xg_special = 1;
            // (Kirby's Inhale: the mouthful is struggled out of on the boundary's grab timer, as Ultimate's: brawl_ft_kirby.c; the other moves
            // hold until their throw)
            xg_hold_carry(w, best, brawl_uniq_for(w, g) == &kBrawlUniqKirby && gs == 0x119);
            brawl_change_status(w, g, gs);
            brawl_psa_run_fresh(w, g);
            return;
        }
        x->xg_special = 0;
        brawl_change_status(w, g, BST_CATCH_PULL);
        return;
    }
    catch_victim(w, g, best_box, best_hurt, best);
}

// --- holding ---------------------------------------------------------------------------------------------

// ref: soCaptureModuleImpl::getNodeOffset (0x80771010): the grabber's ThrowN less the victim's
// XRotN, in x and y (the positions Place left). The first frame held reads none (the probe:
// 0.0009 / 0.006 on it, 5.4 on the next).
static Vec2 node_offset(World *w, Entity *v)
{
    BrawlExt *x = brawl_ext(v);
    Entity *g = partner(w, x->captured_by);
    if (!g || x->capture_first) {
        x->capture_first = 0;
        return (Vec2){ 0.0F, 0.0F };
    }
    const BrawlExt *xg = brawl_cext(g);
    return (Vec2){ xg->node_throw.x - x->node_xrot.x, xg->node_throw.y - x->node_xrot.y };
}

static s32 capture_motion(World *w, Entity *v, s32 hi, s32 lw);

static void capture_pull(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Vec2 o = node_offset(w, e);
    x->en[BRAWL_KE_STOP].speed[0] = o.x;
    x->en[BRAWL_KE_STOP].speed[1] = o.y;
    // ref: ftStatusUniqProcessCapturePulled::execStatus (0x8088460C), CaptureWait's and CaptureDamage's execStatusCommon: on the ground the
    // motion kind is asked again each frame (getMotionKind), and a change plays the other one from the same frame; the grabber's node
    // moving across the bar (a whip pulling the victim down and up again) turns the pose (claim brawl.grab.pulled-motion)
    s32 st = cap_base(x->status);
    // ref: ftStatusUniqProcessCapturePulled::execStatus (0x8088460C): getMotionKind's return value 1 (the node at the second bar, the
    // victim's y + 12.5 x scale (size kind 0), 8.5 x (1) or 0 (-1), + IC 3263) puts it in the air correction: a catch that lifts it off the
    // ground (Yoshi's tongue from the air) takes it up
    if (e->situation == SM_GROUND && (st == BST_CAPTURE_YOSHI || st == BST_CAPTURE_PULLED || st == BST_CAPTURE_WAIT || st == 0x3F) && x->captured_by >= 0) {   // (every status of the common: Ivysaur's whip lifts a victim in Capture_Damage)
        const Entity *g = partner(w, x->captured_by);
        s32 size = brawl_char(w, e)->icc[23193 - 23180];
        f32 sc = x->post_scale != 0.0F ? x->post_scale : 1.0F;   // (Posture.getScale: not the model's size)
        f32 bar = size == 1 ? e->posture.pos.y + 8.5F * sc : size == 0 ? e->posture.pos.y + 12.5F * sc : e->posture.pos.y;
        // (the bars use Posture.getScale, 1.0: not the model's 1.08; the probe's Fox is lifted by a tongue whose node is 0.17 under the bar
        // that would make; claim brawl.yoshi.pull-lift)
        f32 ny = g ? brawl_cext(g)->node_throw.y : 0.0F;
        if (g && ny >= bar + brawl_ic_basic_f(w, e, 3263)) {
            x->correct = 5;
            return;
        }
    }
    if (e->situation == SM_GROUND && (st == BST_CAPTURE_PULLED || st == BST_CAPTURE_YOSHI || st == BST_CAPTURE_WAIT || st == 0x3F) && x->captured_by >= 0) {
        s32 m = st == BST_CAPTURE_PULLED || st == BST_CAPTURE_YOSHI ? capture_motion(w, e, 126, 129) : st == BST_CAPTURE_WAIT ? capture_motion(w, e, 127, 130) : capture_motion(w, e, 128, 131);
        if (m != x->ra_int[0]) {
            x->ra_int[0] = m;
            brawl_change_motion(w, e, m, x->frame - x->rate, 1.0F);   // (the frame this update gave it is not played in the other)
        }
    }
}

// The held motion, Hi or Lw: Hi when the grabber's catch node (ThrowN) is at least the victim's y plus 8.5 times its
// scale plus IC 3263 (claim brawl.grab.pulled-motion).
// ref: ftStatusUniqProcessCapturePulled::getMotionKind (0x80883FC0): soCaptureModuleImpl::getCatchPosY (the
// parent's node y), the bar y + [0x80B0EF84] (8.5) x Posture scale under IC-Basic 23193 (CaptureSize) 0 or 1,
// y alone under -1; the second bar (12.5, [0x80B0EF80]) is only its return value, which initStatus drops.
static s32 capture_motion(World *w, Entity *v, s32 hi, s32 lw)
{
    const BrawlExt *x = brawl_cext(v);
    const Entity *g = partner(w, x->captured_by);
    if (!g) return hi;
    s32 size = brawl_char(w, v)->icc[23193 - 23180];
    f32 bar = v->posture.pos.y;
    // (Posture.getScale, 1.0 for a fighter whose model is drawn at another size: Fox's 1.08 put the bar 0.68 too high, and a grabber's node dipping across it, Ivysaur's
    // pummel, turned the pose two frames early; claim brawl.grab.pulled-motion)
    if (size == 0 || size == 1) bar = bar + 8.5F * (x->post_scale != 0.0F ? x->post_scale : 1.0F);
    f32 ny = brawl_cext(g)->node_throw.y;
    if (brawl_char(w, g)->base.kind == 0x04 && v->game == g->game && (size == 0 || size == 1)) bar = v->posture.pos.y + 8.5F;   // (Posture.getScale, claim brawl.yoshi.pull-lift)
    return ny >= bar + brawl_ic_basic_f(w, v, 3263) ? hi : lw;
}

// Status init / exec / fixpos / exit of the catch and capture statuses (false: not one of them).
bool brawl_grab_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (brawl_swallow_init(w, e, status)) return true;
    if (brawl_egg_init(w, e, status)) return true;
    if (brawl_ice_init(w, e, status)) return true;
    if (brawl_tread_init(w, e, status)) return true;
    const s32 orig = status;
    status = cap_base(status);
    if (in_mouth(status)) {
        brawl_egg_swallowed(w, e);   // (hidden, whole body intangible, no ground correction: ... initStatus's Visibility.setWhole(0), Ground.setCorrect(0))
        brawl_set_situation(w, e, SM_AIR);
        const BrawlChar *c = brawl_char(w, e);
        Hits *h = &e->hit;
        for (u32 i = 0; i < h->body.nhurt; i++) h->hurt[i].state = i == 0 ? SM_HURT_NORMAL : SM_HURT_INTANGIBLE;   // (Hit.setStatusAll(3), Hit.setStatus(0, 0))
        h->hurt[0].bone = brawl_node(c, 302);
        h->hurt[0].a = h->hurt[0].b = v3(0.0F, 0.0F, 0.0F);
        h->hurt[0].radius = 3.0F;
        h->body.state = 0;
        x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        return true;
    }
    switch (status) {
    case 0x37:
        // ref: ftStatusUniqProcessCatchDashPull (a dash grab's pull): the slide goes on as the stop energy, from the speed the
        // motion energy had, braking by IC 3004 (the probe: Link's -0.641 less 0.064 a frame, its motion off; claim
        // brawl.grab.dash-pull)
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, x->slide_x, 0.0F);
        x->en_on &= ~(1u << BRAWL_KE_MOTION);
        memset(x->catch_box, 0, sizeof x->catch_box);
        return true;
    case BST_CATCH_WAIT:
        // after a dash grab the slide goes on as the motion energy (mode 2: braking by IC 3004), from the stop energy's speed
        // one more step on (the probe: -0.282 on the last frame of the pull, -0.218 on Catch_Wait's first)
        if (x->prev_status == 0x37) {
            f32 s = x->slide_x, b = brawl_icf(w, 3004);
            s = s < -b ? s + b : s > b ? s - b : 0.0F;
            brawl_ke_reset(w, e, BRAWL_KE_MOTION, 2, s, 0.0F);
            x->en_on &= ~(1u << BRAWL_KE_STOP);
        }
        return true;
    case BST_CATCH_PULL:   // ref: ftStatusUniqProcessCatchPull::initStatus (0x808834CC): setCatch(-1)
        memset(x->catch_box, 0, sizeof x->catch_box);
        return true;
    case BST_CAPTURE_YOSHI:      // (ftStatusUniqProcessCaptureYoshi shares CapturePulled's initStatus)
        brawl_energy_reset(e, BRAWL_KE_STOP, 22, 0.0F, 0.0F, 0.0F);   // (resetEnergy(22), the stable speeds -1, switched on: the pull's)
        x->en[BRAWL_KE_STOP].stable[0] = x->en[BRAWL_KE_STOP].stable[1] = -1.0F;
        /* fall through */
    case BST_CAPTURE_PULLED: {   // ref: ftStatusUniqProcessCapturePulled::initStatus (0x80884150)
        if (orig == 0x107) {   // (Capture_Pulled_Yoshi: the same pull as the swallow's, probe hits_yoshi_fthrow)
            brawl_energy_reset(e, BRAWL_KE_STOP, 22, 0.0F, 0.0F, 0.0F);
            x->en[BRAWL_KE_STOP].stable[0] = x->en[BRAWL_KE_STOP].stable[1] = -1.0F;
        }
        Entity *g = partner(w, x->captured_by);
        if (g) e->posture.facing = -g->posture.facing;
        // ref: ftStatusUniqProcessCapturePulled::initStatus (0x80884150): Controller.startClatter(IC 23085 + damage x IC 3266,
        // IC 3259 a frame, IC 3260 an input): 90 frames at 0%, 8 less for each press or stick change (claim brawl.grab.clatter)
        x->clat = (f32)brawl_ici(w, 23085) + e->fighter.percent * brawl_icf(w, 3266);
        x->clat_dec = brawl_icf(w, 3259);
        x->clat_in = brawl_icf(w, 3260);
        x->clat_x = x->clat_y = 0;
        x->ra_int[0] = capture_motion(w, e, 126, 129);
        x->ra_int[2] = x->ra_int[0] + 6;
        // (the first frame held reads no offset, a tether's grab excepted: its first pulled frame moves, claim brawl.tether.first-pull)
        Vec3 tipv;
        x->capture_first = !(g && (brawl_art_tether_tip(w, g, (s32)brawl_cext(g)->catch_age, &tipv) || brawl_char(w, g)->base.kind == 0x0B || brawl_char(w, g)->base.kind == 0x06 || brawl_char(w, g)->base.kind == 0x16 || brawl_char(w, g)->base.kind == 0x25 || brawl_char(w, g)->base.kind == 0x15 || brawl_char(w, g)->base.kind == 0x0C || brawl_char(w, g)->base.kind == 0x21 || brawl_char(w, g)->base.kind == 0x1B || brawl_char(w, g)->base.kind == 0x19 || (g->game == e->game && (brawl_char(w, g)->base.kind == 0x04 || brawl_char(w, g)->base.kind == 0x05))));
        return true;
    }
    case 0x40: {   // ref: ftStatusUniqProcessCaptureCut::initStatus (0x80884D88): the held fighter is pushed away from the grabber, the
                   // speed IC 3269 (1.9) against its facing, as the stop energy on the ground (the control energy in the air); the
                   // probe: Marth's stop 1.9 then 0.11 less a frame. Claim brawl.grab.clatter
        f32 sx = brawl_icf(w, 3269) * -(f32)e->posture.facing;
        if (e->situation == SM_GROUND) brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sx, 0.0F);
        else brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sx, 0.0F);
        // (out of Donkey Kong's cargo, in the air: the type in force stays what the hold asked (the ground's 45), so the action's 0E 00 0 changes
        // to the air kinetic and gravity comes on; the probe's sp_donkey_cargo_*)
        if (e->situation == SM_GROUND || !BRAWL_IS_SHOULDERED(x->prev_status)) x->kinetic_asked = e->situation == SM_GROUND ? 45 : 0;   // (the action's own 0E 00 asks that type on the ground: it keeps the energies)
        x->en_on |= 1u << BRAWL_KE_DAMAGE;
        return true;
    }
    case 0x3B:   // ref: ftStatusUniqProcessCatchCut::initStatus (0x80883788): the stop energy on, the damage energy too (the probe's
                 // energy flags; the grabber's push of IC 3269 is not seen in its stop speed: divergence brawl.grab.cut-jostle)
        // (out of Donkey Kong's cargo the stop energy takes the walk's speed, the motion energy's, summed by the status change (kinetic type 45):
        // the probe's sp_donkey_cargo_walk has his 0.91 a frame go on, braking; the init's own write of IC 3269 is lost to that change in the game)
        // (Kirby's mouthful: the cut pushes him back, IC 3269 against his facing; probe sp_kirby_inhale_escape)
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0,
                       x->prev_status >= 0x120 && x->prev_status <= 0x129 && brawl_char(w, e)->base.kind == 0x01
                           ? x->en[BRAWL_KE_MOTION].speed[0] + x->en[BRAWL_KE_STOP].speed[0]
                           : brawl_char(w, e)->base.kind == 0x05 && x->prev_status >= 0x119 && x->prev_status <= 0x125 ? brawl_icf(w, 3269) * -(f32)e->posture.facing : 0.0F,
                       0.0F);
        x->en_on |= 1u << BRAWL_KE_DAMAGE;
        x->kinetic_asked = e->situation == SM_GROUND ? 45 : 0;   // (its action's own 0E 00 asks that type on the ground: it keeps the energies, as Capture_Cut's)
        if (e->situation == SM_GROUND) {   // (type 45 is the stop energy alone besides the outside ones: the hold's motion energy goes; claim brawl.grab.cut-kinetic)
            x->en_on &= ~(1u << BRAWL_KE_MOTION);
            x->en[BRAWL_KE_MOTION].speed[0] = x->en[BRAWL_KE_MOTION].speed[1] = 0.0F;
        } else if (x->prev_status >= 0x11E && x->prev_status <= 0x122 && brawl_char(w, e)->base.kind == 0x1B) {
            // (Diddy cut loose from his cling in the air falls: the air kinetic type with the gravity energy back; probe sp_diddy_s_hit_down, claim brawl.diddy.cling-cut)
            brawl_change_kinetic(w, e, 0);
            x->kinetic_asked = 0;
            x->en_on |= 1u << BRAWL_KE_DAMAGE;
        }
        return true;
    case 0xCF: case 0xE6: {   // ref: ftStatusUniqProcessClungCaptain / ClungGanon::initStatus (0x8088E048 / 0x80891A30): turned
                              // to face the grabber (Posture.setLr(-Link.getParentLr))
        Entity *g = partner(w, x->captured_by);
        if (g) e->posture.facing = -g->posture.facing;
        return true;
    }
    case 0xD6: {   // ref: ftStatusUniqProcessClungDiddy::initStatus (0x80890A34): turned to face the grabber (Posture.setLr(-Link.getParentLr)); the hold's
                   // clatter is IC 3423 + damage x IC 3424 frames (the owner's auto handicap, IC 3506, is 0 here), times IC 3426 in the air, 1 a frame and IC 3427
                   // an input. Claim brawl.diddy.cling
        Entity *gr = partner(w, x->captured_by);
        if (gr) e->posture.facing = -gr->posture.facing;
        f32 t = brawl_icf(w, 3423) + e->fighter.percent * brawl_icf(w, 3424);
        x->ra_float[4] = t;
        x->ra_float[5] = t * brawl_icf(w, 3426);
        x->clat = e->situation == SM_AIR ? t * brawl_icf(w, 3426) : t;
        x->clat_dec = 1.0F;
        x->clat_in = brawl_icf(w, 3427);
        x->clat_x = x->clat_y = 0;
        return true;
    }
    case 0xD7: case 0xD8:   // ref: ftStatusUniqProcessClungDamageDiddy / ClungThrownDiddy::initStatus (0x808911E4 / 0x80891358): the thrown hold (Capture.thrown); the
                            // second lets the grabber go (the link is cut)
        return true;
    case 0xD9:   // ref: ftStatusUniqProcessShoulderedDonkey::initStatus (0x808914AC), Shouldered_Donkey_Start: Controller.startClatter(IC 3400 +
                 // IC 3401 x percent, 0 a frame, IC 3402 an input), then Capture.thrown (the thrown-fighter hold: updatePosThrown puts the
                 // fighter under HipN; the pose is the grabber's animation); claim brawl.donkey.cargo-victim
        x->clat = brawl_icf(w, 3400) + brawl_icf(w, 3401) * e->fighter.percent;
        x->clat_dec = 0.0F;
        x->clat_in = brawl_icf(w, 3402);
        x->clat_x = x->clat_y = 0;
        return true;
    case 0xDA:    // ... Shouldered_Donkey: Motion.setKindOffset by IC 23192 (1: 1; 2, 3: 2; else 0), added to the motion index of its script;
        {            // the clatter runs from the frame it starts (execFixPosCounter's restart, also made below each frame)
            const Entity *gs = partner(w, x->captured_by);
            x->clat_dec = 1.0F;
            x->clat_in = brawl_icf(w, gs && gs->situation == SM_GROUND ? 3402 : 3403);
            x->clat_y = 0;
            s32 ic = brawl_ic_basic_i(w, e, 23192), off = ic <= 0 ? 0 : ic == 1 ? 1 : ic < 4 ? 2 : 0;
            if (off) brawl_change_motion(w, e, x->motion + off, x->frame, 1.0F);
        }
        return true;
    case 0xDB:   // ref: ftStatusUniqProcessShoulderedDonkeyThrown::initStatus (0x80891920): the kind offset 4 for an IC 23192 of 1
        if (brawl_ic_basic_i(w, e, 23192) == 1) brawl_change_motion(w, e, x->motion + 4, x->frame, 1.0F);
        return true;
    case 0xCC: case 0xCD: case 0xCE: {   // ref: ftStatusUniqProcessBittenWarioStart::initStatus (0x8088CCEC) / BittenWario (0x8088D334) / BittenWarioEnd
                                         // (0x8088DB54): the motion of the grabber's file (394 / 395 / 396 on the ground, 397 / 398 / 399 in the air; the size
                                         // kind adds 0, 6 or 12 by IC 23192) chosen by the grabber's situation; the Start turns to face it; the hold's
                                         // clatter IC 3375 + damage x IC 3376 frames (1 a frame, IC 3377 an input)
        const Entity *g = partner(w, x->captured_by);
        if (status == 0xCC && g) e->posture.facing = -g->posture.facing;
        s32 k = brawl_ici(w, 23192), off = k == 2 ? 12 : k == 1 ? 6 : 0, base = 394 + 1 * (status - 0xCC);
        x->ra_int[2] = base + off;
        x->ra_int[3] = base + 3 + off;
        x->ra_int[0] = g && g->situation == SM_GROUND ? 0 : 2;
        brawl_change_motion(w, e, x->ra_int[0] == 0 ? x->ra_int[2] : x->ra_int[3], 0.0F, 1.0F);
        if (status == 0xCC) x->ra_float[4] = x->end;   // (Motion.getEndFrame)
        if (status == 0xCD) {
            x->clat = brawl_icf(w, 3375) + e->fighter.percent * brawl_icf(w, 3376);
            x->clat_dec = 1.0F;
            x->clat_in = brawl_icf(w, 3377);
            x->clat_x = x->clat_y = 0;
        }
        return true;
    }
    case 0xEE:   // ref: ftStatusUniqProcessKoopaDived::initStatus (0x8089490C): Motion.setShareAnimObjKind(459), the kind offset 1 for a fighter whose
                 // IC 23192 is 1 (the Dx struggle), and the motion 0x1BA from its first frame
        brawl_change_motion(w, e, 0x1BA + (brawl_ici(w, 23192) == 1 ? 1 : 0), 0.0F, 1.0F);
        return true;
    case 0xE7: case 0xE8: {   // ref: ftStatusUniqProcessCatchedGanon::initStatus (0x80891BF0) / CatchedAirGanon (0x80891DE4): turned to face the grabber
        Entity *g = partner(w, x->captured_by);
        if (g) e->posture.facing = -g->posture.facing;
        if (status == 0xE7) x->ra_int[0] = 433;   // (the motion its action script goes on to play in Catched_Air_End_Ganon: RA-Basic 0)
        return true;
    }
    case BST_DAMAGE_FALL:   // ref: ftStatusUniqProcessDamageFall::initStatus (0x80872...): coming out of Catched_Air_End_Ganon (the Flame Choke's drop)
                            // the gravity energy's speed is -IC 3498 (3.2) and RA-Basic 0 (the no-action time) IC 23170; claim brawl.ganon.drop-speed
        if (x->prev_status == 0xEA) {
            x->en[BRAWL_KE_GRAVITY].speed[1] = -brawl_icf(w, 3498);
            x->ra_int[0] = brawl_ici(w, 23170);
        }
        brawl_damage_fall_enable(x);   // (setEnableTransition(1) at the init's end, the Hammer aside)
        return false;
    case BST_CAPTURE_THROWN:
        // (the thrown fighter is in the air with no ground correction while held: the probe's Kirby throws hold Fox below the floor (y -3.13) and
        // the game calls him airborne, jumps_used 1; brawl.kirby.grab-air)
        brawl_set_situation(w, e, SM_AIR);
        x->correct = 0;
        x->keep_air = 1;   // (no landing while held)
        return false;
    case BST_CAPTURE_WAIT:   // ref: CaptureWait execStatusCommon(127 CaptureWaitHi, 130 Lw): as Pulled
        x->ra_int[0] = capture_motion(w, e, 127, 130);
        return true;
    case 0x3F:   // Capture_Damage (a pummel's hit): CaptureDamageHi 128 / Lw 131, as Wait (the probe: Marth held low plays 131)
        // ref: ftStatusUniqProcessCaptureDamage::initStatus (0x80884C1C): RA-Basic 0 (the held motion kind of the status before) is mapped,
        // 126..128 to 128 and 129..131 to 131; the node is asked again by the next execStatus, not here
        x->ra_int[0] = x->ra_int[0] <= 128 ? 128 : x->ra_int[0] < 132 ? 131 : x->ra_int[0];
        return true;
    case BST_THROW: case BST_THROW_KIRBY: {   // ref: ftStatusUniqProcessThrow::initStatus (0x808838D4),
                                              // ftStatusUniqProcessThrowKirby::initStatus (0x80883B3C)
        Entity *v = partner(w, x->catch_victim);
        s32 idx = x->ra_int[0] - 114;
        // (Olimar's Throw is ftPikminStatusUniqProcessThrow, which keeps the base's victim handling but not the thrower's invincibility, and throws at the plain pace: the probe's
        // throws run at rate 1 and his body stays normal; claim brawl.pikmin.throw-rate)
        const bool olimar = brawl_char(w, e)->base.kind == 0x19;
        bool fixed = olimar || (idx >= 0 && idx < 31 && ((brawl_ic_basic_i(w, e, 23026) >> idx) & 1));
        f32 rate = 1.0F;
        // (another game's fighter: the throw at its own pace; the throw rate's weight is Brawl's rule, which
        // stops at the boundary, and the held fighter takes its own thrown pose: sm_xhit.h; ours on a split's other side keeps its captured one)
        // (another game's fighter: its own thrown pose on the hold point, XgRules.thrown; Throw's motions 114 .. 117 are B, F, Hi, Lw)
        if (v && v->game != e->game && idx >= 0 && idx < 4) {
            static const u8 kDir[4] = { XTHROW_B, XTHROW_F, XTHROW_HI, XTHROW_LW };
            xg_hold_thrown(w, e, v, kDir[idx]);
            xg_hold_hide(w, v, false);   // (out of Yoshi's mouth for the throw, as his own victims: leaving Capture_Wait_Yoshi shows them)
        }
        if (v && !entity_peer(v, e)) v = NULL;
        if (v) {
            // ref: Fighter::notifyEventLink case 11 (0x8083D35C): the victim's thrown motion and status,
            // its rate from its weight unless the throw is weight-independent
            BrawlExt *xv = brawl_ext(v);
            if (!fixed) {
                rate = 1.0F / (brawl_char(w, v)->weight * brawl_ic_basic_f(w, v, 3272));
                f32 lo = brawl_ic_basic_f(w, v, 3274), hi = brawl_ic_basic_f(w, v, 3273);
                if (rate < lo) rate = lo;
                if (rate > hi) rate = hi;
            }
            xv->ra_int[0] = 118 + idx;   // Capture_Thrown's script plays it (04 00 RA-Basic 0)
            brawl_change_status(w, v, BST_CAPTURE_THROWN);
            brawl_ext(v)->rate = rate;
            // (notifyEventLink case 11: thrown up (ThrownHi, 120) by Kirby (5) or Meta Knight (0x16), the victim
            // can't be KO'd off the top either: LA-Bit 41 No_Dead_Up on, 26 Loupe_Damage off; claim
            // brawl.throw.kirby)
            s32 k = brawl_char(w, e)->base.kind;
            if ((k == 0x05 || k == 0x16) && xv->ra_int[0] == 120) {
                la_on(xv, 41);
                la_off(xv, 26);
            }
        }
        if (status == BST_THROW_KIRBY) {
            // the carrying throw: no KO off the top through it (LA-Bit 41 No_Dead_Up; the status change clears it),
            // no magnifier on damage (26); the camera stays (not simulated); the thrower's motion at its own rate
            la_on(x, 41);
            la_off(x, 26);
        } else {
            x->ra_float[4] = rate;
        }
        if (olimar) return true;
        // the thrower's timed invincibility: soCollisionHitModule (slot 8) vt+0x80 with IC 23086 frames
        e->hit.body.invincible = brawl_ic_basic_i(w, e, 23086);
        e->hit.body.timed = 1;
        brawl_gfx_common_flash(w, e, 1);   // (the timed invincibility is a whole-body state change: common script 1, probe reqCommon 1 from notifyEventChangeCollisionHit at every throw's start)
        return true;
    }
    default:
        return false;
    }
}

// Whether a Brawl grabber in `status` still holds its victim: Catch_Pull to Catch_Attack and Throw (0x35..0x3A,
// 0x3C), or one of its own statuses (Donkey Kong's cargo carries the victim in his).
static bool grabber_holds(s32 status)
{
    return (status >= BST_CATCH_PULL && status <= 0x3A) || status == BST_THROW || status == BST_THROW_KIRBY ||
           status >= BRAWL_FIRST_OWN_STATUS;
}

bool brawl_grab_exec(World *w, Entity *e, s32 status)
{
    if (brawl_swallow_exec(w, e, status)) return true;
    if (brawl_egg_exec(w, e, status)) return true;
    if (brawl_ice_exec(w, e, status)) return true;
    if (brawl_tread_exec(w, e, status)) return true;
    status = cap_base(status);
    if (status == 0xD6 || status == 0xD7) {
        // A grabber that left the cling without a throw or a cut lets the victim go (as the pulled hold's: brawl.mods.hold-left)
        BrawlExt *x = brawl_ext(e);
        Entity *gr = partner(w, x->captured_by);
        if (!gr || gr->game != e->game || brawl_cext(gr)->catch_victim != entity_index(w, e) || brawl_cext(gr)->status < 0x11E || brawl_cext(gr)->status > 0x122) {
            if (gr && brawl_cext(gr)->catch_victim == entity_index(w, e)) brawl_ext(gr)->catch_victim = -1;
            x->captured_by = -1;
            brawl_change_status(w, e, e->situation == SM_GROUND ? BST_WAIT : BST_FALL);
            return true;
        }
        if (status == 0xD6) {
            // ref: ftStatusUniqProcessClungDiddy::execStatus (0x80890CB8): a stick flick sideways (within IC 23044 frames, the stick at least IC 3122 over) sets the
            // stop energy to IC 3428 that way (mode 6 in the air, 0 on the ground)
            f32 sx = x->pad.stick[0];
            if (sm_absf(sx) >= brawl_icf(w, 3122) && x->pad.flick[0] < (u8)brawl_ici(w, 23044) && x->pad.flick_dir[0] == (sx < 0.0F ? -1 : 1)) {
                x->pad.flick[0] = 255;   // (Controller.resetFlickX)
                brawl_ke_reset(w, e, BRAWL_KE_STOP, e->situation == SM_AIR ? 6 : 0, (sx < 0.0F ? -1.0F : 1.0F) * brawl_icf(w, 3428), 0.0F);
            }
        }
        return true;
    }
    if (is_bitten(status)) {
        // ref: ftStatusUniqProcessBittenWario::execStatus (0x8088D628) and the execFixPosCounter of the three (0x8088D000 / 0x8088D7E4 / 0x8088DDA8): mashing
        // (a stick flick within IC 23122 frames, or A / B pressed) plays the motion at IC 3378 for IC 3379 frames; the grabber changing situation
        // changes the motion to the other one at the same frame
        BrawlExt *x = brawl_ext(e);
        const Entity *g = partner(w, x->captured_by);
        if (status == 0xCD) {
            s32 n = x->ra_int[1] - 1;
            s32 thr = brawl_ici(w, 23122);
            bool flick = x->pad.flick[0] < thr || x->pad.flick[1] < thr;
            bool btn = (x->pad.trigger & (brawl_button_mask(0) | brawl_button_mask(1))) != 0;
            if (flick || btn) {
                x->rate = brawl_icf(w, 3378);
                n = (s32)brawl_icf(w, 3379);
            }
            if (n <= 0) x->rate = 1.0F;
            x->ra_int[1] = n;
        }
        s32 sit = g && g->situation == SM_GROUND ? 0 : 2;
        if (g && sit != x->ra_int[0]) {
            brawl_change_motion(w, e, sit == 0 ? x->ra_int[2] : x->ra_int[3], x->frame, status == 0xCD && x->ra_int[1] > 0 ? brawl_icf(w, 3378) : 1.0F);
            x->ra_int[0] = sit;
        }
        return true;
    }
    if (status != BST_CAPTURE_PULLED && status != BST_CAPTURE_WAIT && status != 0x3F && status != BST_CAPTURE_YOSHI) return false;
    // A grabber of Brawl's that left its hold without a throw or a cut (a variant's Catch_Pull whose script changes to
    // another action) lets go: the victim was held forever. Not a rule of
    // the game's (its grabbers never get there); the less glitchy choice (DESIGN §2.1), divergence
    // brawl.mods.hold-left. Another game's grabber is the cross-game layer's (sm_xhit.h).
    Entity *g = partner(w, brawl_ext(e)->captured_by);
    // (Olimar's Pikmin holds while he is still in his Catch, 0x34 / 0x36 / 0x38)
    bool olimar_catch = g && brawl_char(w, g)->base.kind == 0x19 && (brawl_cext(g)->status == 0x34 || brawl_cext(g)->status == 0x36 || brawl_cext(g)->status == 0x38);
    if (g && g->game == e->game && (brawl_cext(g)->catch_victim != entity_index(w, e) || !(grabber_holds(brawl_cext(g)->status) || olimar_catch))) {
        if (brawl_cext(g)->catch_victim == entity_index(w, e)) brawl_ext(g)->catch_victim = -1;
        brawl_change_status(w, e, e->situation == SM_GROUND ? BST_WAIT : BST_FALL);
        return true;
    }
    // (Capture_Yoshi pulls only until the swallow: LA-Bit 59, with no ground correction after it: airborne on the pull's speed)
    if (status == BST_CAPTURE_YOSHI && ((brawl_cext(e)->la_bit[1] >> (59 - 32)) & 1)) brawl_set_situation(w, e, SM_AIR);
    if (status != BST_CAPTURE_YOSHI || !((brawl_cext(e)->la_bit[1] >> (59 - 32)) & 1))
        capture_pull(w, e);   // ref: CapturePulled::execStatus (0x8088460C), CaptureWait execStatusCommon
    return true;
}

// Capture_Thrown's execFixPos (ref: 0x8088518C -> soCaptureModuleImpl::updatePosThrown 0x807715F0):
// the position goes under the thrown fighter's HipN, as this frame's pose has it (brawl_skel_pose:
// the thrower's animation, XRotN held on the thrower's ThrowN), by the capture height (the posture
// scale, 1 here, times BrawlChar.capture_h); z stays.
// The victims placed by the grabber's node (Capture.updatePosThrown): Capture_Thrown, Swallowed_Drink / _Capture, the bites, the mouths,
// Shouldered, Catched_Air_Ganon / _Fall_ / _End_ and Koopa_Dived. Their init statuses call Capture.thrown() (ref: soCaptureModuleImpl::thrown
// 0x80771484), which puts the victim under a model constraint (Link.setModelConstraintPosOrt) for as long as it is held.
static bool pos_thrown(s32 status)
{
    return status == BST_CAPTURE_THROWN || status == 0xD1 || status == 0xD2 || is_dived(status) || is_bitten(status) || in_mouth(status) ||
           BRAWL_IS_SHOULDERED(status) || (status >= 0xE8 && status <= 0xEA);
}

// ref: Fighter::checkDead (0x8083AE54): a fighter under a model constraint (Link.isModelConstraint) is tested against the blast zone by its
// model's node 301 (HipN), not its position: the Flame Choke's victim falling under Ganondorf lives until his KO although its position is
// already below the bottom line (the probe's sp_ganon_boost_air_off, tick 395). Claim brawl.ko.constrained-hip.
bool brawl_dead_check_pos(World *w, Entity *e, Vec3 *out)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (!pos_thrown(x->status) || !partner(w, x->captured_by) || c->hipn < 0) return false;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    if ((u32)c->hipn >= nb) return false;
    *out = v3(m[c->hipn].m[3][0], m[c->hipn].m[3][1], m[c->hipn].m[3][2]);
    return true;
}

bool brawl_grab_fixpos(World *w, Entity *e, s32 status)
{
    if (brawl_swallow_fixpos(w, e, status)) return true;
    if (brawl_egg_fixpos(w, e, status)) return true;
    if (brawl_ice_fixpos(w, e, status)) return true;
    if (status == BST_THROW_KIRBY) {
        // ref: ftStatusUniqProcessThrowKirby::execFixPos (0x80883D44): falling (the main energies' y below 0), above
        // the camera's top plus half the way to the blast line's (CameraController +0x150 / +0x160: Final Destination
        // 130 / 180) the fighter is in the air with no ground correction; below it, the air correction (5) that lands
        // it on a floor
        BrawlExt *x = brawl_ext(e);
        f32 vy = 0.0F;
        for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
            if ((x->en_on >> i) & 1) vy += x->en[i].speed[1];
        const Stage *st = world_stage(w);
        if (vy < 0.0F && st) {
            f32 top = st->camera.top, bar = top + 0.5F * sm_absf(st->blast.top - top);
            if (e->posture.pos.y > bar) {
                x->correct = 0;
                brawl_set_situation(w, e, SM_AIR);
            } else {
                x->correct = 5;
            }
        }
        return true;
    }
    if (in_mouth(status)) {
        // ref: ftStatusUniqProcessCaptureWaitYoshi::execFixPos -> soCaptureModuleImpl::updatePosThrown: the fighter's XRotN (its own pose) on the grabber's ThrowN
        BrawlExt *xm = brawl_ext(e);
        const Entity *g = partner(w, xm->captured_by);
        s16 xr = brawl_char(w, e)->xrotn;
        if (!g || xr < 0) return true;
        Mat43 mm[SM_MAX_BONES];
        u32 nbm = brawl_skel_pose(w, e, mm);
        if ((u32)xr < nbm) {
            e->posture.pos.x += brawl_cext(g)->node_throw.x - mm[xr].m[3][0];
            e->posture.pos.y += brawl_cext(g)->node_throw.y - mm[xr].m[3][1];
        }
        return true;
    }
    if (status == 0xD6) {   // ref: ftStatusUniqProcessClungDiddy::execFixPos (0x80890F74): the clatter run out lets go (Capture_Cut); a landing or a take-off while it runs moves the
                            // time to the other situation's scale (RA-Float 4 on the ground, 5 in the air)
        BrawlExt *x = brawl_ext(e);
        if (x->clat <= 0.0F) {
            brawl_change_status(w, e, 0x40);
            return true;
        }
        return true;
    }
    if (status == 0xDA) {   // ref: ftStatusUniqProcessShoulderedDonkey::execFixPosCounter (0x80891680): the hold's clatter started again every frame, 1
                            // a frame, IC 3402 an input with Donkey Kong on the ground (else IC 3403); only the stick's y quadrant starts over with it (a held up counts every frame, a held side once: the probe's sp_donkey_cargo_escape_*)
        BrawlExt *xs = brawl_ext(e);
        const Entity *gs = partner(w, xs->captured_by);
        xs->clat_dec = 1.0F;
        xs->clat_in = brawl_icf(w, gs && gs->situation == SM_GROUND ? 3402 : 3403);
        xs->clat_y = 0;
    }
    if (!pos_thrown(status)) return false;   // (Catched_Air_Ganon, _Fall_, _End_, Koopa_Dived: updatePosThrown)
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (!partner(w, x->captured_by) || c->hipn < 0) return true;
    {   // (Olimar's Pikmin throws: the thrown pose does not move the victim on its first frame, the probe's 395: it stays where it was held; claim brawl.pikmin.throw-first)
        const Entity *og = partner(w, x->captured_by);
        if (status == BST_CAPTURE_THROWN && og && brawl_char(w, og)->base.kind == 0x19 && x->frame < 0.5F) return true;
    }
    // (the Flame Choke's victim whose action script has just ended its status: the game's change comes before its fix position; the probe's
    // Catched_Air_End_Ganon stays where the last frame put it)
    if (status == 0xEA && (x->pending_status >= 0 || x->motion_ended)) return true;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    if ((u32)c->hipn >= nb) return true;
    e->posture.pos.x = m[c->hipn].m[3][0];
    e->posture.pos.y = m[c->hipn].m[3][1] - c->capture_h;
    return true;
}

// ref: soCatchModuleImpl::catchCut (0x8076FA44) as the grabbers' exits call it: a fighter still held is let go (link event 10: Capture_Cut),
// first given the power of the catch module's attack, index 1 of the absolute attacks (the 06 0E with use 1; claim brawl.grab.cut-damage)
static void catch_cut(World *w, Entity *e, bool status_mul)
{
    BrawlExt *x = brawl_ext(e);
    Entity *v = partner(w, x->catch_victim);
    x->catch_victim = -1;
    if (v && entity_peer(v, e) && brawl_cext(v)->captured_by == entity_index(w, e) && is_capture_x(brawl_cext(v), brawl_cext(v)->status)) {
        // (getPower: the base power times the status's freshness / staleness, as the throw's hit: the Flame Choke's 4 is 4.2 in the probe's
        // sp_ganon_boost_air_off)
        const BrawlThrowSpec *t = &x->throw_spec[1];
        // (a hold's own statuses, Catch_Pull and Catch_Wait, have no attack log: their power multiplier is 1; the probe's sp_popo_nana_grab: Fox's
        // use-1 power of 3 is Popo's 3 exactly when Nana's Blizzard cuts Fox's Catch_Wait)
        if (t->set && t->damage > 0.0F)
            v->fighter.percent += t->damage * ((status_mul ? brawl_stale_mul(w, e, x->status) : 1.0F) * brawl_element_power_mul(w, e, t->element));
        brawl_ext(v)->captured_by = -1;   // (its exit then has no grabber to cut again)
        brawl_change_status(w, v, 0x40);
    }
}

void brawl_catch_cut(World *w, Entity *e) { catch_cut(w, e, true); }

// The grabber's statuses that a broken hold (the victim into Capture_Cut / Capture_Jump) puts in Catch_Cut (0x3B, its Catch.catchCut): the grab's own, Donkey
// Kong's cargo (0x120..0x129), Diddy's cling (0x11E) and Kirby's Inhale (0x119..0x125). (An edit for Olimar's grab had made it every status of Diddy's
// and Olimar's 0x11E: `0x1B || 0x19 && 0x11E`)
static bool cut_to_catch_cut(World *w, const Entity *g, s32 gs)
{
    return gs == BST_CATCH_PULL || gs == 0x37 || gs == BST_CATCH_WAIT || gs == 0x3A || (gs >= 0x120 && gs <= 0x129) ||
           (brawl_char(w, g)->base.kind == 0x1B && gs == 0x11E) || (brawl_char(w, g)->base.kind == 0x05 && gs >= 0x119 && gs <= 0x125);
}

bool brawl_grab_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (brawl_swallow_exit(w, e, status, next)) return true;
    if (brawl_egg_exit(w, e, status, next)) return true;
    if (brawl_ice_exit(w, e, status, next)) return true;
    if (brawl_tread_exit(w, e, status, next)) return true;
    if (status == BST_CAPTURE_YOSHI) brawl_egg_capture_exit(w, e, partner(w, x->captured_by), next);
    // a dash grab's slide goes into its pull (brawl_grab_init 0x37): the motion energy's speed as this status leaves it
    if (status == 0x36) x->slide_x = x->en[BRAWL_KE_MOTION].speed[0];
    if (status == 0x37) x->slide_x = x->en[BRAWL_KE_STOP].speed[0];   // (and its pull's into Catch_Wait)
    // ref: ftStatusUniqProcessCatchPull::exitStatus (0x808834E8; Catch_Pull 0x35 and Catch_Dash_Pull 0x37 share it): out of it but into
    // Catch_Wait, and ftStatusUniqProcessCatchWait::exitStatus (0x808836E0; Catch_Wait 0x39 and Catch_Attack 0x3A share it): out of it but
    // into Catch_Wait, Catch_Attack, Catch_Cut, Throw or Throw_Kirby, Catch.catchCut(0, 0): a grabber hit while holding lets the held fighter
    // go (Capture_Cut, with its push) that tick (claim brawl.grab.hit-cut; the status table of every fighter in the dumps maps these four to
    // those two classes but Olimar's Catch_Wait, ftPikminStatusUniqProcessCatchWait, left to his own code). A fighter's own status next
    // (0x112 and on: Donkey Kong's cargo, entered from Catch_Wait in the probe's sp_donkey_cargo_*) is its grab's and keeps the hold.
    if (next < 0x112 && brawl_char(w, e)->base.kind != 0x19 &&
        (((status == BST_CATCH_PULL || status == 0x37) && next != BST_CATCH_WAIT) ||
         ((status == BST_CATCH_WAIT || status == 0x3A) && next != BST_CATCH_WAIT && next != 0x3A && next != 0x3B && next != BST_THROW && next != BST_THROW_KIRBY))) {
        catch_cut(w, e, false);
        return true;
    }
    if (status == BST_THROW && next != BST_WAIT && next != 0x3B) {
        // ref: ftStatusUniqProcessThrow::exitStatus (0x80883A84): out of a throw but into Wait or Catch_Cut, Catch.catchCut(0, 0):
        // a fighter still held (the throw cut before its release, the thrower hit) is let go (link event 10: Capture_Cut). With the
        // catch's send-cut flag up (setCatch raises it; only a script's setSendCutEvent(0) lowers it) catchCut first adds the power of
        // the catch module's attack to it: index 1 of the absolute attacks (every fighter's soCatchModuleImpl is built with 1), the
        // throw's 06 0E use 1, as for Donkey Kong's cargo (brawl_cargo_cut; claim brawl.grab.cut-damage)
        brawl_catch_cut(w, e);
        return true;
    }
    if (status == BST_THROW_KIRBY) {
        // ref: ftStatusUniqProcessThrowKirby::exitStatus (0x80883EA8): out of it but into Fall with the motion ended,
        // the hold is cut (Catch.catchCut: the held fighter let go)
        if (next != BST_FALL || !x->motion_ended) {
            Entity *v = partner(w, x->catch_victim);
            if (v && entity_peer(v, e) && brawl_cext(v)->captured_by == entity_index(w, e) && is_capture_x(brawl_cext(v), brawl_cext(v)->status))
                brawl_change_status(w, v, v->situation == SM_GROUND ? BST_WAIT : BST_FALL);
            x->catch_victim = -1;
        }
        return true;
    }
    if (in_mouth(status) && !in_mouth(next)) {   // (the swallowed fighter comes out: shown again, its parts back)
        x->hidden = 0;
        x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        x->la_bit[59 / 32] &= ~(1u << (59 % 32));
        const BrawlChar *c = brawl_char(w, e);
        Hits *h = &e->hit;
        for (u32 i = 0; i < h->body.nhurt && i < c->nhurt; i++) {
            h->hurt[i].bone = c->hurt[i].bone, h->hurt[i].a = c->hurt[i].a, h->hurt[i].b = c->hurt[i].b, h->hurt[i].radius = c->hurt[i].radius;
            h->hurt[i].state = SM_HURT_NORMAL;
        }
        h->body.state = 0;
    }
    if (is_capture_x(x, status) && !is_capture_x(x, next)) {   // thrownCut / captureCut, and the grabber's catchCut
        if (status == BST_CAPTURE_THROWN) x->keep_air = 0;
        // released from a throw: the position goes under HipN once more, from this frame's poses
        // (the probe: the throw's frame puts Fox at y -1.13 before the floor pushes him up)
        if (status == BST_CAPTURE_THROWN || is_dived(status) || is_bitten(status) || status == 0xDB) {
            brawl_grab_fixpos(w, e, status);
            // (the game's map correction ran for every fighter before the thrower's fixpos released this one: its
            // next one starts where it is now, not from where it was held; the probe: Meta Knight's up throw drops
            // Fox from y 14 onto the floor and he leaves it launched, not landed)
            e->posture.pos_prev = e->posture.pos;
            x->held_by = x->captured_by;
            x->held_tick = w->tick;
            x->held_motion = x->motion;
            x->held_frame = x->frame;
        }
        Entity *g = partner(w, x->captured_by);
        x->clat = 0.0F;   // (Controller.endClatter)
        if (g) {
            brawl_ext(g)->catch_victim = -1;
            // the hold broke (Capture_Cut 0x40, Capture_Jump 0x41): the grabber's Catch.catchCut puts it in Catch_Cut (0x3B)
            s32 gs = brawl_cext(g)->status;
            if ((next == 0x40 || next == 0x41) && cut_to_catch_cut(w, g, gs)) brawl_change_status(w, g, 0x3B);
        }
        x->captured_by = -1;
        return true;
    }
    return false;
}

// ref: soLinkModuleImpl::sendEventNodes (0x80775C40) from ftDiddyStatusUniqProcessSpecialSThrow::initStatus / exitStatus (events 34 and 35 with the
// ClungDamage / ClungThrown requests) and Fighter::notifyEventLink cases 34 / 35 (0x8083CEE8): the clung victim goes to Clung_Damage_Diddy (0xD7, RA-Basic 0 the
// event's value) or Clung_Thrown_Diddy (0xD8). Claim brawl.diddy.cling.
void brawl_cling_event(World *w, Entity *g, s32 event, s32 arg)
{
    Entity *v = partner(w, brawl_ext(g)->catch_victim);
    if (!v || v->game != g->game || brawl_cext(v)->captured_by != entity_index(w, g)) return;
    if (event == 34) {
        brawl_ext(v)->ra_int[0] = arg;
        brawl_change_status(w, v, 0xD7);
    } else if (event == 35) {
        brawl_change_status(w, v, 0xD8);
    }
}

// The clings' target (brawl_ft_captain.c cling_fixpos, brawl_ft_diddy.c cling_pin): the grabber moves itself onto the victim, which stays put. One of
// ours: its XRotN in its rest pose (the clung fighter plays the grabber's animation about it, brawl_skel.c thrown_pose). Another game's fighter (or
// our own body on a split's other side, held through the boundary): its own anchor where its captured pose has it. That was missing: only a Brawl
// victim was a target, so Falcon stayed in the air where the catch found him and the boundary pulled the victim's XRotN to his ThrowN, a Melee Fox
// left lying on the floor under him (FIX1226 FALCON-DIVE; brawl_xg_hold_point now leaves a clung victim where it is)
bool brawl_cling_target(World *w, const Entity *g, Vec2 *out)
{
    const BrawlExt *x = brawl_cext(g);
    Entity *v = partner(w, x->catch_victim);
    if (!v) return false;
    if (v->game == SM_GAME_BRAWL && entity_peer(v, g)) {
        const BrawlChar *cv = brawl_char(w, v);
        Mat43 vm[SM_MAX_BONES], root;
        brawl_skel_root(w, v, &root);
        u32 vn = brawl_skel_pose_clip(&cv->skel, NULL, 0.0F, cv->transn, false, &root, vm);
        if (cv->xrotn < 0 || (u32)cv->xrotn >= vn) return false;
        *out = (Vec2){ vm[cv->xrotn].m[3][0], vm[cv->xrotn].m[3][1] };
        return true;
    }
    Vec3 p;
    if (xg_held_by(w, v) != entity_index(w, g) || !xg_hold_anchor_at(w, v, g, &p)) return false;
    *out = (Vec2){ p.x, p.y };
    return true;
}

// ref: soCatchModuleImpl::clingCut (0x807700A4): the link to the clung victim is cut and the victim let go (its Clung status's exit does the rest, Capture_Cut from the
// grabber's side: the victim is pushed away as a cut hold's)
void brawl_cling_cut(World *w, Entity *g)
{
    BrawlExt *xg = brawl_ext(g);
    Entity *v = partner(w, xg->catch_victim);
    xg->catch_victim = -1;
    if (!v || v->game != g->game || brawl_cext(v)->captured_by != entity_index(w, g) || !is_cling(brawl_cext(v)->status)) return;
    brawl_ext(v)->captured_by = -1;   // (its exit then has no grabber to cut again)
    brawl_change_status(w, v, 0x40);
}

// --- Donkey Kong's cargo hold (the pair's link events) ---------------------------------------------------------------------------

// ref: soLinkModuleImpl::sendEventNodes (0x80775C40) from ftDonkeyStatusUniqProcessShoulderStart::initStatus (event 27: the victim goes to
// Shouldered_Donkey_Start) and ThrowCommon::initStatus (event 28 with the throw's motion: Shouldered_Donkey_Thrown, RA-Basic 0 the motion);
// Fighter::notifyEventLink cases 27 / 28 (0x8083CEE8).
void brawl_cargo_event(World *w, Entity *g, s32 event, s32 arg)
{
    Entity *v = partner(w, brawl_ext(g)->catch_victim);
    if (!v || v->game != g->game || brawl_cext(v)->captured_by != entity_index(w, g)) return;
    if (event == 27) {
        brawl_change_status(w, v, 0xD9);
    } else if (event == 28) {
        brawl_ext(v)->ra_int[0] = arg;
        brawl_change_status(w, v, 0xDB);
    }
}

// ref: soCatchModuleImpl::catchCut (0x8076FA44) as ShoulderStart::exitStatus calls it (0, 0): the grab break's hit (06 0E use 1, damage 6 for
// his cargo) is added to the victim's percent and the victim is let go (event 10: Capture_Cut). `damage` false: the cut came from the
// victim's side (it sent event 9 / 1107 with the send-cut flag off).
void brawl_cargo_cut(World *w, Entity *g, bool damage)
{
    BrawlExt *xg = brawl_ext(g);
    Entity *v = partner(w, xg->catch_victim);
    xg->catch_victim = -1;
    if (!v || v->game != g->game || brawl_cext(v)->captured_by != entity_index(w, g) || !BRAWL_IS_SHOULDERED(brawl_cext(v)->status)) return;
    if (damage && xg->throw_spec[1].set) v->fighter.percent += xg->throw_spec[1].damage;
    brawl_ext(v)->captured_by = -1;   // (its exit then has no grabber to cut again)
    brawl_change_status(w, v, 0x40);
}

// ref: soLinkModuleImpl::sendEventParents (0x80775838) from a script's 0F 03: Donkey Kong's notifyEventLink (m92:8EE4) puts him in
// Catch_Cut for event 1107 (the clatter ran out) while he is in a cargo status
void brawl_link_event_parent(World *w, Entity *v, s32 event)
{
    Entity *g = partner(w, brawl_cext(v)->captured_by);
    if (!g || g->game != v->game) return;
    s32 gs = brawl_cext(g)->status;
    if (brawl_special_link_event(w, g, v, event)) return;
    if (event == 1107 && gs >= 0x120 && gs <= 0x129) brawl_change_status(w, g, 0x3B);
}

// --- the throw -----------------------------------------------------------------------------------------------

// 06 0F: the throw's hit on the held fighter. ref: soCollisionAttackModuleImpl::hitAbsolute
// (0x80745990) -> soDamageModuleImpl::notifyEventCollisionHit, the normal pipeline: the damage with
// the freshness bonus, knockback on the victim's percent after it, no hitlag, launched in the
// thrower's facing direction; the victim's thrown part (BrawlChar.thrown_part).
// Egg Lay's lay of another game's fighter (brawl_ft_yoshi.c swallow_fix): Throw Specifier 0's damage with the freshness bonus, as brawl_egg_laid
// deals it, at ThrowN; the fighter's own game lays it in its own egg (xg_egg)
void brawl_xg_lay(World *w, Entity *e, Entity *v)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlThrowSpec *t = &x->throw_spec[0];
    XHit h;
    memset(&h, 0, sizeof h);
    h.credit = (s8)entity_index(w, e);
    h.damage = h.kb_damage = h.priority = t->set ? t->damage * brawl_stale_mul(w, e, x->status) : 0.0F;
    h.angle = (s16)t->angle;
    h.kb_mul = h.hitlag_mul = h.sdi_mul = 1.0F;
    h.element = SM_EL_NORMAL;
    h.dir = -(f32)e->posture.facing;
    h.pos = h.pos_prev = x->node_throw;
    x->catch_victim = -1;
    x->xg_special = 0;
    xg_egg(w, e, v, &h);
}

void brawl_throw_apply(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *v = partner(w, x->catch_victim);
    const BrawlThrowSpec *t = &x->throw_spec[0];
    if (!v || !t->set) return;
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    hb.damage = t->damage;
    hb.angle = (s16)t->angle;
    hb.kbg = t->kbg;
    hb.wkb = t->wkb;
    hb.bkb = t->bkb;
    if (!entity_peer(v, e) || w->rules.xg_loopback) {
        // another game's fighter, or ours on a split's other side (sm_xhit.h): the throw's hit (its power with the freshness bonus) as an
        // XHit at ThrowN, launched by its own game; under the loopback rule one of Brawl's the same way
        XHit h;
        memset(&h, 0, sizeof h);
        h.credit = (s8)entity_index(w, e);
        h.damage = h.kb_damage = h.priority = t->damage * (brawl_stale_mul(w, e, x->status) * brawl_element_power_mul(w, e, t->element));
        h.angle = hb.angle;
        h.kbg = hb.kbg;
        h.bkb = hb.bkb;
        h.wkb = hb.wkb;
        h.kb_mul = h.hitlag_mul = h.sdi_mul = 1.0F;
        h.element = t->element == BRAWL_ELEMENT_ELEC ? SM_EL_ELECTRIC : SM_EL_NORMAL;
        h.dir = -(f32)e->posture.facing;   // launched in the thrower's facing direction
        h.pos = h.pos_prev = x->node_throw;
        if (entity_peer(v, e)) {
            xg_throw_loopback(w, e, v, &h);   // (the pair's links part in their statuses' exits, as at home)
            return;
        }
        if (brawl_kirby_xg_star_hit(w, e)) {
            xg_held_damage(w, e, v, &h);   // (Kirby's spit and swallow: the star carries the fighter off, brawl_ft_kirby.c)
            return;
        }
        x->catch_victim = -1;
        xg_throw(w, e, v, &h);
        return;
    }
    s8 ai = (s8)entity_index(w, e), vi = (s8)entity_index(w, v);
    BrawlDamage d;
    memset(&d, 0, sizeof d);
    d.attacker = ai;
    // (the part the throw names is the victim's thrown part, RA-Basic 4 from link event 11: Zelda's, Captain Falcon's and Snake's
    // 1, so their Damage_Fly is drawn from part 1's height; claim brawl.grab.thrown-part)
    s8 tp = brawl_char(w, v)->thrown_part;
    d.hurtbox = tp > 0 && (u32)tp < v->hit.body.nhurt ? tp : 0;
    d.throw_ = 1;
    // (Donkey Kong's cargo throws (0x12A..0x12D) are neither fresh nor stale: the probe's sp_donkey_cargo_throw_* deal their 8, 8, 7, 6 flat; claim
    // brawl.donkey.cargo-throw)
    bool cargo_throw = brawl_char(w, e)->base.kind == 0x01 && x->status >= 0x12A && x->status <= 0x12D;
    d.damage = t->damage * (cargo_throw ? 1.0F : brawl_stale_mul(w, e, x->status) * brawl_element_power_mul(w, e, t->element));
    d.knockback = brawl_knockback(w, v, v->fighter.percent + d.damage, d.damage, &hb);
    d.hitstun = d.knockback * brawl_ic_basic_f(w, v, 2002);
    d.level = (u8)brawl_damage_level(w, v, d.hitstun);
    // (a throw from the air, the Dive's: the Sakurai angle is the airborne one, the probe's 45 degrees; claim brawl.captain.air-throw)
    d.angle = brawl_damage_angle(w, v, d.knockback, hb.angle, v->situation != SM_GROUND || e->situation != SM_GROUND);
    d.lr = -(f32)e->posture.facing;
    if (brawl_char(w, e)->base.kind == 0x19) {   // (Olimar's Pikmin throws, and it is the Pikmin that turns for a back throw: the launch goes the way it faces)
        const Entity *pk = brawl_pikmin_active(w, e, 0);
        if (pk) d.lr = -(f32)pk->posture.facing;
    }
    f32 speed = d.knockback * brawl_ic_basic_f(w, v, 2010);
    f32 s, co;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(d.angle), &s, &co);
    d.launch = (Vec2){ (-d.lr) * (speed * co), speed * s };
    d.hitlag = t->hitlag ? brawl_hitlag(w, v, d.damage, t->hitlag_mul) : 0;
    // (an electric throw, Ganondorf's Dark Dive's: the victim shakes in its damage status, as an electric hit's: brawl_hit.c)
    if (t->element == BRAWL_ELEMENT_ELEC) d.flags |= BRAWL_DMG_ELEC;
    HitEvent *hev = hitlog_add(w, SM_HEV_HIT, ai, vi);
    if (hev) {
        hev->other = d.hurtbox;
        hev->damage = d.damage;
        hev->angle = hb.angle;
    }
    // ref: soSoundModuleImpl::notifyEventCollisionHit, from the absolute attack's hit as from any other: the victim plays the specifier's hit sound
    // (its sound type and level; type 0, every ordinary throw's, plays none). The Flame Choke's (level 2, type 11) is sound 200 on the victim in the
    // probe's sp_ganon_boost_* (claim brawl.grab.throw-hit-se)
    if (t->se_type) brawl_sound_hit(w, v, ai, ((u32)t->se_type << 9) | ((u32)t->se_level << 6), d.damage);
    // ref: ftStatusUniqProcessCatchedAirEndGanon::checkDamage (0x808921A0, returns 1) and its siblings: the Flame Choke's victim takes the
    // throw's damage but isn't launched or put in a damage status: its own action script goes on to Damage_Fall when its motion ends
    // (the swallowed fighter the spit throws: Swallowed_Capture's and Swallowed_Thrown_Star's checkDamage take the damage and no reaction; the star is
    // what carries it off)
    if (is_catched_ganon(brawl_cext(v)->status) || brawl_swallow_status(brawl_cext(v)->status)) {
        BrawlDamage dd = d;
        dd.launch.y = 0.0F;   // (no quake from the throw itself: the move's Screenshake is the game's)
        brawl_throw_fx(w, v, ai, &dd, t->element);   // (Flame Choke's element 19: the DamageShien body script)
        v->fighter.percent += d.damage;
        return;
    }
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, ai, vi);
    if (ev) {
        ev->source = SM_HSRC_THROW;
        ev->damage = d.damage;
        ev->knockback = d.knockback;
        ev->launch_angle = d.angle;
        ev->launch = d.launch;
        memcpy(&ev->game[BRAWL_EV_HITSTUN_BITS], &d.hitstun, 4);
        if (d.flags & BRAWL_DMG_ELEC) ev->hitlag = -1;
        else if (d.hitlag > 0) ev->hitlag = d.hitlag;
        if (brawl_char(w, e)->base.kind == 0x19) {   // (the throw is the Pikmin's: the probe names it, attacker_item)
            const Entity *pk = brawl_pikmin_active(w, e, 0);
            if (pk) ev->game[BRAWL_EV_ITEM] = (s32)pk->art.id + 1;
        }
    }
    brawl_throw_fx(w, v, ai, &d, t->element);
    brawl_damage_apply(w, v, &d);
}

// --- grabs across games (sm_xhit.h; crossgame.md §2.10, §12) ------------------------------------------------
// Brawl's grabber: catch_victim names another game's fighter too, ThrowN (node_throw) is the hold point, no
// grab timer is simulated (the boundary's generic one stands in). Its victim: CaptureWaitHi's motion, idle
// while held, released into the throw's launch (resolve_hit's reaction on the XHit, as a throw) or a fall.

// Catch_Pull, CatchDash_Pull, Catch_Wait, Catch_Attack and Throw (0x35, 0x37, 0x39, 0x3A, 0x3C)
static bool holding_status(s32 s) { return s == BST_CATCH_PULL || s == 0x37 || s == BST_CATCH_WAIT || s == 0x3A || s == BST_THROW; }

bool brawl_xg_hold_point(const World *w, const Entity *g, Vec3 *out)
{
    (void)w;
    const BrawlExt *x = brawl_cext(g);
    // a cling (the Dives, Monkey Flip) carries the grabber onto its victim, which stays where it was caught: Clung_Captain has no position of
    // its own (soCatchModuleImpl::updatePosCling moves the grabber; brawl_cling_target)
    if (x->cling && x->pin_on) return false;
    // Kirby's star carrying another game's fighter (gone: it stays where the star left it), or his Inhale pulling it in
    if (x->xg_star) return brawl_kirby_xg_hold_point((World *)w, g, out);
    if (brawl_kirby_xg_hold_point((World *)w, g, out)) return true;
    *out = x->node_throw;
    return true;
}

s32 brawl_xg_holding(const World *w, const Entity *g)
{
    (void)w;
    const BrawlExt *x = brawl_cext(g);
    if (x->xg_star) return brawl_kirby_xg_holding((World *)w, g);   // (Kirby's star carries the fighter he spat or swallowed, whatever his status)
    if (x->xg_special && x->status >= BRAWL_FIRST_OWN_STATUS) return x->catch_victim;   // (a special catch: its own statuses hold it)
    // Donkey Kong's cargo (ShoulderStart 0x120 .. its four throws 0x12D, brawl_ft_donkey.c) holds on from his forward throw: the throws' 06 0F launch
    // the fighter (brawl_throw_apply) and leaving the cargo cuts it. Without it the boundary let another game's fighter go at the pickup and DK
    // carried nobody for ever (fuzz special_stuck 289, FUZZ-HNH)
    if (brawl_char(w, g)->base.kind == 0x01 && x->status >= 0x120 && x->status <= 0x12D) return x->catch_victim;
    return holding_status(x->status) ? x->catch_victim : -1;
}

void brawl_xg_let_go(World *w, Entity *g, u8 how)
{
    (void)how;
    BrawlExt *x = brawl_ext(g);
    const s32 vi = x->catch_victim;
    const bool special = x->xg_special && x->status >= BRAWL_FIRST_OWN_STATUS;
    x->catch_victim = -1;
    x->xg_special = 0;
    x->xg_star = 0;
    // a special catch's own statuses wait on the victim's link events, which another game's fighter never sends: its game letting go (an
    // escape, a hit, the carry cap) stands for them. Without it Wario chewed on in SpecialNBite (0x11A) with nothing in his mouth (fuzz
    // softlock 282, an SSB64 Mario) and Dedede stood in SpecialNSwallow (0x119) for ever (softlock 281, an SSB64 Pikachu)
    if (special && vi >= 0 && vi < w->nentities) {
        Entity *v = &w->entities[vi];
        // first as its own victim's broken hold does (brawl_grab_exit): Catch_Cut (Diddy's cling stayed on an SSB64 / Melee fighter let go: fuzz frozen_air 286)
        if (cut_to_catch_cut(w, g, x->status)) {
            brawl_change_status(w, g, 0x3B);
            return;
        }
        const s32 st = x->status;
        // the clatter ran out (ftWarioCommon::notifyEventLink case 15: Chomp's SpecialNBiteEnd); the held fighter got out (an inhaler's case 9:
        // out of the mouthful to Wait / Fall)
        brawl_special_link_event(w, g, v, 15);
        if (x->status == st) brawl_special_inhale_event(w, g, v, 9, 0.0F, 0.0F);
        // Kirby's and Dedede's SpecialNSwallow (0x119) waits for the victim to reach the mouth (event 20), which a fighter let go never does: the
        // hold is cut as its exitStatus cuts it anywhere else, to Wait / Fall
        if (x->status == st && brawl_kirby_copy_own_status(g) == 0x119) brawl_change_status(w, g, g->situation == SM_GROUND ? BST_WAIT : BST_FALL);
    }
    // Donkey Kong's cargo let go (the fighter got out): Catch_Cut, as his notifyEventLink does for the clatter run out (event 1107, brawl_link_event_parent)
    if (brawl_char(w, g)->base.kind == 0x01 && x->status >= 0x120 && x->status <= 0x129) {
        brawl_change_status(w, g, 0x3B);
        return;
    }
    if (holding_status(x->status) && x->status != BST_THROW) brawl_change_status(w, g, g->situation == SM_GROUND ? BST_WAIT : BST_FALL);
}

bool brawl_xg_capturable(const World *w, const Entity *v, const Entity *g)
{
    (void)g;
    const BrawlExt *x = brawl_cext(v);
    return catchable((World *)w, v) && x->status != BST_DEAD && x->status != BST_STANDBY && x->status != BST_REBIRTH;
}

// box_hits' test, on the box another game's grabber describes (a sphere where it stands)
bool brawl_xg_test_grab(World *w, Entity *v, const XHit *box, u32 hurt)
{
    const Hurtbox *hu = &v->hit.hurt[hurt];
    if (hu->state == SM_HURT_NONE || hu->state == SM_HURT_INTANGIBLE) return false;
    return hit_test_capsules(box->pos_prev, box->pos, box->radius, hu->wa, hu->wb, hu->radius * brawl_char(w, v)->model_scale);
}

void brawl_xg_capture(World *w, Entity *v, const Entity *g)
{
    (void)g;
    BrawlExt *x = brawl_ext(v);
    // Capture_Pulled's set-up first (its initStatus: the clatter, the capture motions in RA-Basic 0 / 2): without the clatter
    // Capture_Wait's script saw it run out on its first frame and broke the hold at once (an airborne victim into Capture_Jump,
    // whose motion the old RA-Basic 0 then overwrote with an empty slot: fuzzer bind_pose, motion 30)
    x->clat = (f32)brawl_ici(w, 23085) + v->fighter.percent * brawl_icf(w, 3266);
    x->clat_dec = brawl_icf(w, 3259);
    x->clat_in = brawl_icf(w, 3260);
    x->clat_x = x->clat_y = 0;
    x->ra_int[0] = capture_motion(w, v, 126, 129);
    x->ra_int[2] = x->ra_int[0] + 6;
    brawl_change_status(w, v, BST_CAPTURE_WAIT);
    if (x->status == BST_CAPTURE_WAIT) brawl_change_motion(w, v, x->ra_int[0], 0.0F, 1.0F);   // CaptureWaitHi (its script would play it)
    v->hit.reflect.mode = 0;
}

// Another game's throw has begun (sm_xhit.h XgRules.thrown): Capture_Thrown (its init: the air, no landing while held) on its own
// file's Thrown motion of that direction (118 B, 119 F, 120 Hi, 121 Lw: what a thrower of its own kind would lend it, notifyEventLink
// case 11), at rate 1 (the weight's rate is Brawl's rule, which stops at the boundary)
void brawl_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir)
{
    (void)g;
    static const s32 kMotion[4] = { 119, 118, 120, 121 };
    BrawlExt *x = brawl_ext(v);
    x->ra_int[0] = kMotion[dir <= XTHROW_LW ? dir : XTHROW_F];
    brawl_change_status(w, v, BST_CAPTURE_THROWN);
    if (x->status == BST_CAPTURE_THROWN) brawl_change_motion(w, v, x->ra_int[0], 0.0F, 1.0F);
}

Vec3 brawl_xg_hold_anchor(const World *w, const Entity *v)
{
    (void)w;
    const BrawlExt *x = brawl_cext(v);
    return v3(x->node_xrot.x - v->posture.pos.x, x->node_xrot.y - v->posture.pos.y, 0.0F);
}

void brawl_xg_held_hit(World *w, Entity *v, const XHit *h)
{
    (void)w;
    v->fighter.percent += h->damage;
}

void brawl_xg_release(World *w, Entity *v, u8 how, const XHit *h)
{
    if (how != XREL_THROW || !h) {
        brawl_change_status(w, v, v->situation == SM_GROUND ? BST_WAIT : BST_FALL);
        return;
    }
    // brawl_throw_apply's reaction on another game's throw (its power and the victim's own weight)
    Hitbox hb;
    brawl_xg_decode(h, &hb);
    s8 ai = h->attacker, vi = (s8)entity_index(w, v);
    BrawlDamage d;
    memset(&d, 0, sizeof d);
    d.attacker = ai;
    d.hurtbox = 0;
    d.throw_ = 1;
    d.damage = h->damage;
    d.knockback = brawl_knockback(w, v, v->fighter.percent + d.damage, h->kb_damage, &hb) * h->kb_mul;
    d.hitstun = d.knockback * brawl_ic_basic_f(w, v, 2002);
    d.level = (u8)brawl_damage_level(w, v, d.hitstun);
    d.angle = brawl_damage_angle(w, v, d.knockback, hb.angle, v->situation != SM_GROUND);
    d.lr = h->dir;
    f32 speed = d.knockback * brawl_ic_basic_f(w, v, 2010);
    f32 s, co;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(d.angle), &s, &co);
    d.launch = (Vec2){ (-d.lr) * (speed * co), speed * s };
    d.hitlag = 0;
    HitEvent *hev = hitlog_add(w, SM_HEV_HIT, ai, vi);
    if (hev) {
        hev->other = 0;
        hev->damage = d.damage;
        hev->angle = hb.angle;
        if (h->game != SM_GAME_BRAWL) hev->xg = h->self;   // (the loopback's is logged as its own)
    }
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, ai, vi);
    if (ev) {
        ev->source = SM_HSRC_THROW;
        ev->damage = d.damage;
        ev->knockback = d.knockback;
        ev->launch_angle = d.angle;
        ev->launch = d.launch;
        memcpy(&ev->game[BRAWL_EV_HITSTUN_BITS], &d.hitstun, 4);
    }
    brawl_damage_apply(w, v, &d);
}

// --- Place: the nodes the capture reads ------------------------------------------------------------------

void brawl_grab_nodes(World *w, Entity *e, const Mat43 *m, u32 nb)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    s16 th = c->bone_ref[0], xr = c->xrotn;
    if (th >= 0 && (u32)th < nb) x->node_throw = v3(m[th].m[3][0], m[th].m[3][1], m[th].m[3][2]);
    Vec3 tip;
    if (brawl_art_tether_tip(w, e, -1, &tip)) x->node_throw = tip;   // (a tether's hook carries the node: claim brawl.tether.tip)
    if (c->base.kind == 0x19 && x->catch_victim >= 0) {   // (Olimar's Pikmin holds the victim: its place is the node, the probe: the victim's XRotN stands on the Pikmin; claim brawl.pikmin.hold)
        const Entity *pk = brawl_pikmin_active(w, e, 0);
        if (pk) x->node_throw = v3(pk->posture.pos.x, pk->posture.pos.y, 0.0F);
    }
    if (xr >= 0 && (u32)xr < nb) x->node_xrot = v3(m[xr].m[3][0], m[xr].m[3][1], m[xr].m[3][2]);
}

void brawl_grab_phase(World *w, Entity *e)
{
    if (e->kind == SM_KIND_FIGHTER && brawl_ext(e)->throw_pend) {
        brawl_ext(e)->throw_pend = 0;
        brawl_throw_apply(w, e);
    }
    grab(w, e);
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(e);   // (the frames a catch box has been out: it was made on this frame's script step)
    for (u32 b = 0; b < BRAWL_CATCH_BOXES; b++)
        if (x->catch_box[b].on && x->catch_box[b].on < 255) x->catch_box[b].on++;
}
