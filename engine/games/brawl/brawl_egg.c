// brawl_egg.c — the victim's side of Yoshi's Egg Lay: Capture_Yoshi (0xEB, the tongue pulling the fighter in; the swallow then
// hides it) and Yoshi_Egg (0xEC, the egg it is laid as). Both are common statuses (sora_melee.rel: ftStatusUniqProcessCaptureYoshi,
// ftStatusUniqProcessYoshiEgg), any fighter can be the victim; Yoshi drives them with link events (brawl_ft_yoshi.c): 29 swallowed,
// 30 laid (the egg), 32 the egg is gone (Fighter::notifyEventLink). Claims brawl.yoshi.egg.*. Read with tools/brawl_lift.py.
#include <string.h>

#include "brawl_article.h"
#include "brawl_damage.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_uniq.h"

static void la_on(BrawlExt *x, int n) { x->la_bit[n / 32] |= 1u << (n % 32); }
static void la_off(BrawlExt *x, int n) { x->la_bit[n / 32] &= ~(1u << (n % 32)); }
static bool la_bit(const BrawlExt *x, int n) { return (x->la_bit[n / 32] >> (n % 32)) & 1; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// ref: Fighter::notifyEventLink case 29 (the swallow): the model off, the whole body intangible, no ground correction, the model held
// on the grabber's ThrowN (the position itself flies on with the last pull's speed: the probe's stop energy stays), LA-Bit 59
void brawl_egg_swallowed(World *w, Entity *v)
{
    BrawlExt *x = brawl_ext(v);
    x->hidden = 1;
    v->hit.body.state = 2;
    brawl_gfx_common_flash(w, v, 0);   // (the whole-body state change runs common script 0: probe reqCommon 0 on the victim at the swallow)
    x->correct = 0;
    la_on(x, 59);
}

// ref: ftStatusUniqProcessCaptureYoshi::exitStatus (0x80892394): LA-Bit 59 off; the model constraint (the ThrowN the victim was held on) is
// let go, the fighter's position taken from the node, and unless it goes on to the egg the pull's speed stops, the hold is cut and
// the model comes back
void brawl_egg_capture_exit(World *w, Entity *v, Entity *g, s32 next)
{
    (void)w;
    BrawlExt *x = brawl_ext(v);
    if (la_bit(x, 59) && g) {
        // the pose as this frame's script left it (the probe's egg is on the node of the frame the laying is on, not the last Place's)
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, g, m);
        s16 th = brawl_char(w, g)->bone_ref[0];
        Vec3 t = brawl_cext(g)->node_throw;
        if (th >= 0 && (u32)th < nb) t = v3(m[th].m[3][0], m[th].m[3][1], m[th].m[3][2]);
        v->posture.pos.x = t.x;
        v->posture.pos.y = t.y;   // (the egg: init places it on the node)
    }
    la_off(x, 59);
    x->hidden = 0;
    if (next != BST_YOSHI_EGG) {
        x->en[BRAWL_KE_STOP].speed[0] = x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        v->hit.body.state = 0;
    }
}

// ref: Fighter::notifyEventLink case 30 (the egg: changeStatusRequest(Yoshi_Egg)) and the lay's Attack.hitAbsolute (Throw Specifier 0's
// damage, with the freshness bonus: the probe's 7 x 1.05; a hit event, and the egg's checkDamage takes nothing else)
void brawl_egg_laid(World *w, Entity *g, Entity *v)
{
    BrawlExt *xg = brawl_ext(g), *xv = brawl_ext(v);
    xv->egg_by = (s8)entity_index(w, g);
    brawl_change_status(w, v, BST_YOSHI_EGG);
    const BrawlThrowSpec *t = &xg->throw_spec[0];
    if (!t->set) return;
    f32 dmg = t->damage * brawl_stale_mul(w, g, xg->status);
    v->fighter.percent += dmg;
    // (checkDamage: the lay's own hit takes IC 3441 x the log's damage, the throw's 7 before the freshness bonus, off the egg's time)
    xv->clat -= t->damage * icf(w, v, 3441);
    HitEvent *hev = hitlog_add(w, SM_HEV_HIT, (s8)entity_index(w, g), (s8)entity_index(w, v));
    if (hev) {
        hev->other = 0;
        hev->damage = dmg;
        hev->angle = t->angle;
    }
}

// Another game's Yoshi laid it (sm_xhit.h xg_egg): Brawl's own egg, Yoshi_Egg (its init's speeds, the clatter, the egg's hurtbox, its
// hits and its break are the common ICs, nothing of the Yoshi's), facing the layer as Link.getParentLr would, where the hold left it (the
// layer's tongue), after the lay's damage as the lay's own hit takes it (brawl_egg_laid: the damage, IC 3441 of it off the clatter). The
// egg article (wnYoshiTamago) is Brawl Yoshi's own: none is made for another game's layer, and the fighter stays drawn in the egg's motion
// instead of hidden in it, in the held pose it was laid in (divergence brawl.yoshi.xg-egg-model)
void brawl_xg_egg(World *w, Entity *v, const XEggLay *lay)
{
    BrawlExt *x = brawl_ext(v);
    x->egg_by = -1;
    const s32 held_motion = x->motion;
    if (v->situation == SM_GROUND) brawl_set_situation(w, v, SM_AIR);   // (Capture_Yoshi's victim is off the floor when it is laid)
    brawl_change_status(w, v, BST_YOSHI_EGG);
    if (x->status != BST_YOSHI_EGG) return;
    v->posture.facing = lay->facing;
    // (the egg's motion, 441, is a slot no fighter's own file fills: hidden in its egg it is never drawn. Drawn here, it keeps the
    // held pose it was laid in)
    x->hidden = 0;
    if (held_motion >= 0) brawl_change_motion(w, v, held_motion, 0.0F, 1.0F);
    const XHit *h = lay->hit;
    if (!h) return;
    v->fighter.percent += h->damage;
    x->clat -= h->damage * icf(w, v, 3441);
    HitEvent *hev = hitlog_add(w, SM_HEV_HIT, lay->layer, (s8)entity_index(w, v));
    if (hev) {
        hev->other = 0;
        hev->damage = h->damage;
        hev->angle = h->angle;
        hev->xg = h->self;
    }
}

// ref: ftStatusUniqProcessYoshiEgg::initStatus (0x808925CC)
bool brawl_egg_init(World *w, Entity *e, s32 status)
{
    if (status != BST_YOSHI_EGG) return false;
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    f32 pct = e->fighter.percent > 100.0F ? 100.0F : e->fighter.percent;
    f32 lr_before = (f32)e->posture.facing;
    brawl_change_kinetic(w, e, 0);
    BrawlEnergy *ct = &x->en[BRAWL_KE_CONTROL], *gr = &x->en[BRAWL_KE_GRAVITY];
    ct->speed[0] = icf(w, e, 3429) * lr_before;
    f32 mul = (1.0F - (1.0F - icf(w, e, 3442)) * (0.01F * pct)) * icf(w, e, 3027);
    ct->speed[1] = 0.0F;
    x->ctrl_mul = mul;
    gr->speed[1] = icf(w, e, 3430);
    x->ra_float[4] = mul;
    // Controller.startClatter(IC 3434 x the egg time multiplier (1), IC 3435 a frame, IC 3436 an input)
    x->clat = icf(w, e, 3434);
    x->clat_dec = icf(w, e, 3435);
    x->clat_in = icf(w, e, 3436);
    x->clat_x = x->clat_y = 0;
    // the facing: the grabber's (Link.getParentLr), the opposite of what the pull turned it to
    Entity *g = x->egg_by >= 0 && x->egg_by < w->nentities ? &w->entities[x->egg_by] : NULL;
    if (g) e->posture.facing = g->posture.facing;
    x->ra_float[6] = icf(w, e, 3433);
    x->ra_float[7] = x->post_scale != 0.0F ? x->post_scale : 1.0F;
    x->post_scale = (1.0F - icf(w, e, 3432)) * x->ra_float[7];
    // the egg's hurtbox: part 0 turned into a capsule of the data's, on node 304; every other part off
    Hits *h = &e->hit;
    f32 k = 1.0F / icf(w, e, 3096);
    Hurtbox *hu = &h->hurt[0];
    hu->bone = brawl_node(c, 304);
    hu->a = v3(k * icf(w, e, 3097), k * icf(w, e, 3098), k * icf(w, e, 3099));
    hu->b = v3(k * icf(w, e, 3100), k * icf(w, e, 3101), k * icf(w, e, 3102));
    hu->radius = k * icf(w, e, 3103);
    for (u32 i = 0; i < h->body.nhurt; i++) h->hurt[i].state = i == 0 ? SM_HURT_NORMAL : SM_HURT_NONE;
    h->body.state = 0;
    x->hidden = 1;
    brawl_change_motion(w, e, 441, 0.0F, 1.0F);
    return true;
}

// ref: ftStatusUniqProcessYoshiEgg::execStatus (0x80892B48): the egg takes IC 3431 of the damage; the clatter running out (or the
// mashing: RA-Float 8 is last frame's clatter, a drop of more than IC 3436 is an input) breaks it into a Fall; RA-Float 5 times the
// wiggle: on an input the egg's motion goes at IC 3438 for IC 3437 frames
bool brawl_egg_exec(World *w, Entity *e, s32 status)
{
    if (status != BST_YOSHI_EGG) return false;
    BrawlExt *x = brawl_ext(e);
    bool input = x->ra_float[8] - x->clat > icf(w, e, 3436);
    x->ra_float[8] = x->clat;
    if (x->clat <= 0.0F) {
        x->pending_status = BST_FALL;
    } else {
        f32 t5 = x->ra_float[5], f1 = t5;
        if (t5 > 0.0F) {
            f1 = t5 - 1.0F;
            if (f1 <= 0.0F && !input) {
                x->rate = 1.0F;
                f1 = 0.0F;
            }
        }
        if (f1 <= 0.0F && input) {
            x->rate = icf(w, e, 3438);
            f1 = icf(w, e, 3437);
        }
        x->ra_float[5] = f1;
    }
    return true;
}

// ref: ftStatusUniqProcessYoshiEgg::execFixPosCounter (0x80892D54): a change of situation sets the egg's kinetic (a floor: the
// ground one; the air: the drift, its stick multiplier kept); the egg grows from IC 3432 smaller over IC 3433 frames
bool brawl_egg_fixpos(World *w, Entity *e, s32 status)
{
    if (status != BST_YOSHI_EGG) return false;
    BrawlExt *x = brawl_ext(e);
    if (e->situation != x->ys_sit) {
        if (e->situation == SM_GROUND) {
            x->correct = 1;
            brawl_change_kinetic(w, e, 6);
        } else {
            x->correct = 5;
            brawl_change_kinetic(w, e, 0);
            x->ctrl_mul = x->ra_float[4];
        }
    }
    x->ys_sit = (u8)e->situation;
    if (!ra_bit(x, 16)) {
        f32 t11 = x->ra_float[6];
        if (t11 <= 0.0F) {
            ra_set(x, 16, true);
        } else {
            x->post_scale = (1.0F - icf(w, e, 3432) + (icf(w, e, 3433) - (t11 - 1.0F)) / icf(w, e, 3433) * icf(w, e, 3432)) *
                            (x->ra_float[7] * icf(w, e, 3096));
            x->ra_float[6] = t11 - 1.0F;
        }
    }
    return true;
}

// ref: ftStatusUniqProcessYoshiEgg::exitStatus (0x80893004): into a Fall (the egg broke): the breakout speed IC 3439 / 3440 in the air,
// brief invincibility IC 23123; always the size, the hurt parts and the model back, and the egg article told to go (link event 32)
bool brawl_egg_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status != BST_YOSHI_EGG) return false;
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (next == BST_FALL) {
        brawl_set_situation(w, e, SM_AIR);
        x->correct = 5;
        x->en[BRAWL_KE_CONTROL].speed[0] = icf(w, e, 3439);
        x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
        x->en[BRAWL_KE_GRAVITY].speed[1] = icf(w, e, 3440);
        x->en_on |= 1u << BRAWL_KE_GRAVITY;
        e->hit.body.intangible = brawl_ici(w, 23123);   // (Hit.setXluFrameGlobal: intangible frames)
        e->hit.body.timed = 2;
        // the shell breaks: its pieces (ef_yoshi 3, world placed at the fighter, from wnYoshiTamago::notifyEventLink) and the flash of the body-state change
        // (probe sp_yoshi_egglay_mash t372: reqNode id 5<<16|3 at the fighter's feet, reqCommon 0; claim brawl.yoshi.egg-break-fx)
        brawl_gfx_world(w, e, (5u << 16) | 3u, e->posture.pos, v3(0.0F, -1.5707964F, 0.0F), 1.0F);
        brawl_gfx_common_flash(w, e, 0);
    }
    x->post_scale = x->ra_float[7] == 1.0F ? 0.0F : x->ra_float[7];
    Hits *h = &e->hit;
    for (u32 i = 0; i < h->body.nhurt && i < c->nhurt; i++) {
        h->hurt[i].bone = c->hurt[i].bone;
        h->hurt[i].a = c->hurt[i].a;
        h->hurt[i].b = c->hurt[i].b;
        h->hurt[i].radius = c->hurt[i].radius;
        h->hurt[i].state = SM_HURT_NORMAL;
    }
    x->hidden = 0;
    if (x->egg_by >= 0 && x->egg_by < w->nentities) brawl_art_remove_index(w, &w->entities[x->egg_by], 1);   // (its egg article goes: Link.sendEventNodes(-1, {32}))
    x->egg_by = -1;
    return true;
}

// ref: ftStatusUniqProcessYoshiEgg::checkDamage (0x808932E4): a hit on the egg takes IC 3441 x its damage off the clatter and does nothing
// else (no launch, no hitstun); the damage itself comes in at IC 3431 (the DamageMul execStatus sets)
bool brawl_egg_hit(World *w, Entity *e, const BrawlDamage *d)
{
    BrawlExt *x = brawl_ext(e);
    if (x->status != BST_YOSHI_EGG) return false;
    f32 dmg = d->damage * icf(w, e, 3431);
    e->fighter.percent += dmg;
    x->clat -= dmg * icf(w, e, 3441);
    if (x->clat < 0.0F) x->clat = 0.0F;
    if (!(d->flags & BRAWL_DMG_NO_HITLAG)) e->fighter.hitlag = d->hitlag;
    return true;
}
