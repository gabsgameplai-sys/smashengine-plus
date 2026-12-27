// brawl_swallow_kirby.c — the fighter Kirby's Inhale holds (brawl_swallow.c dispatches to it by the victim's sw_kb): Swallowed (0xD0), Swallowed_Drink (0xD1), Swallowed_Capture (0xD2) and the ways out,
// Swallowed_Thrown_Star (0xD3, spat), Swallowed_Thrown (0xD4) and Swallowed_Canceled (0xD5; Dedede's). The classes are
// ftStatusUniqProcessSwallowed* (sora_melee.rel), lifted with tools/brawl_lift.py (docs/porting/brawl.md step 4) and checked against the Dolphin
// probe (tests/brawl/sp_kirby_inhale_hit and the spit / swallow ones). The constants are the common IC-Basic 3381..3395 (Kirby) and 3404..3417
// (Dedede, not ported). Claims brawl.kirby.swallowed-*.
#include "brawl_uniq.h"
#include "brawl_swallow.h"

#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum { SW_SWALLOWED = 0xD0, SW_DRINK = 0xD1, SW_CAPTURE = 0xD2, SW_STAR = 0xD3, SW_THROWN = 0xD4, SW_CANCELED = 0xD5 };

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static void la_set(BrawlExt *x, int n, bool v)
{
    if (v) x->la_bit[n / 32] |= 1u << (n % 32);
    else x->la_bit[n / 32] &= ~(1u << (n % 32));
}

static bool kswallow_status(s32 status) { return status >= SW_SWALLOWED && status <= SW_CANCELED; }

static Entity *grabber(World *w, const BrawlExt *x)
{
    s8 g = x->captured_by;
    return g >= 0 && g < w->nentities && w->entities[g].kind == SM_KIND_FIGHTER ? &w->entities[g] : NULL;
}

static f32 scale_of(const BrawlExt *x) { return x->post_scale != 0.0F ? x->post_scale : 1.0F; }

// The star the victim is linked to (Link.link(0, star)), NULL once it is gone
static Entity *star_of(World *w, const BrawlExt *x)
{
    s32 i = (s32)x->sw_star - 1;
    return i >= 0 && i < w->nentities && brawl_is_article(&w->entities[i]) ? &w->entities[i] : NULL;
}

// Fighter::notifyEventLink case 23 (Kirby's spit and swallow): the victim goes into the star, RA-Basic 2 the star's, RA-Bit 16 the swallow's
void brawl_swallow_star(World *w, Entity *victim, Entity *star, bool drink)
{
    BrawlExt *x = brawl_ext(victim);
    x->sw_star = (s16)(entity_index(w, star) + 1);
    x->sw_kb = 1;
    x->sw_drink = drink ? 1 : 0;
    brawl_change_status(w, victim, SW_STAR);
}

// Hit.setXluGlobal(0) / cancelXluGlobal(0): every part of the body intangible, and back
static void xlu(World *w, Entity *e, bool on)
{
    Hits *h = &e->hit;
    for (u32 i = 0; i < h->body.nhurt && i < SM_HURTBOXES; i++) h->hurt[i].state = on ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
    brawl_hit_set_body(w, e, on ? 2 : 0);   // (the whole-body state change runs common script 0: probe reqCommon 0 on both fighters at the catch)
}

// (the drink's setXluGlobal stays through the later status changes in the game; ours resets the parts, so re-applying them must not flash again)
static void xlu_again(Entity *e)
{
    Hits *h = &e->hit;
    for (u32 i = 0; i < h->body.nhurt && i < SM_HURTBOXES; i++) h->hurt[i].state = SM_HURT_INTANGIBLE;
    h->body.state = 2;
}

// ref: the Swallowed statuses' initStatus (0x8088E208, 0x8088EE80, 0x8088F07C, 0x8088F98C, 0x8088FF50)
bool brawl_kswallow_init(World *w, Entity *e, s32 status)
{
    if (!kswallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    Entity *g = grabber(w, x);
    // clearUnableEnergy of the stop, gravity, control and damage energies (the first three statuses' initStatus)
    for (int i = 0; i < 4; i++) {
        int id = i == 0 ? BRAWL_KE_STOP : i == 1 ? BRAWL_KE_GRAVITY : i == 2 ? BRAWL_KE_CONTROL : BRAWL_KE_DAMAGE;
        if (status >= SW_STAR) continue;
        x->en[id].speed[0] = x->en[id].speed[1] = 0.0F;
        x->en_on &= ~(1u << id);
    }
    switch (status) {
    case SW_SWALLOWED: {
        // the parent's lr turned round, RA-Basic 1 its ftKind, RA-Basic 3 the motion by the sizes (41 for a victim smaller than the parent's scale: 204
        // the Dedede/Kirby-size case), RA-Float 7 / 8 the offset of the victim from the place it falls towards (the mouth: IC 3381 ahead of the
        // parent's TopN, IC 3382 up, less 3.4 times the victim's scale), the fall's bookkeeping
        if (g) e->posture.facing = -g->posture.facing;
        x->ra_int[1] = 5;
        ra_set(x, 19, false);
        f32 ps = g ? scale_of(brawl_cext(g)) : 1.0F, ss = scale_of(x);
        f32 gx = g ? g->posture.pos.x : e->posture.pos.x, gy = g ? g->posture.pos.y : e->posture.pos.y;
        f32 glr = g ? (f32)g->posture.facing : 1.0F;
        x->ra_float[7] = e->posture.pos.x - (gx + icf(w, e, 3381) * ps * glr);
        x->ra_float[8] = e->posture.pos.y - (gy + icf(w, e, 3382) * ps - ss * 3.4F);
        la_set(x, 1, true);    // No_Dead
        la_set(x, 41, true);   // No_Dead_Up
        x->ra_int[3] = ss < ps ? 41 : 204;
        return true;
    }
    case SW_DRINK:
        // ref: Capture.thrown(), Hit.setXluGlobal(0): held like a thrown fighter, intangible
        xlu(w, e, true);
        la_set(x, 1, true);
        la_set(x, 41, true);
        return true;
    case SW_CAPTURE:
        // ref: ftStatusUniqProcessSwallowedCapture::initStatus: hidden, the clatter IC 3388 frames, IC 3387 less a frame, IC 3386 less an input
        x->hidden = 1;
        xlu_again(e);
        x->clat = icf(w, e, 3388);
        x->clat_dec = icf(w, e, 3387);
        x->clat_in = icf(w, e, 3386);
        x->clat_x = x->clat_y = 0;
        la_set(x, 1, true);
        la_set(x, 41, true);
        return true;
    case SW_STAR: {
        x->en_on |= 1u << BRAWL_KE_DAMAGE;   // (the probe has the damage energy on through the star flight; the lifted init does not show who turns it on)
        // ref: ftStatusUniqProcessSwallowedThrownStar::initStatus (0x8088FF50): turned against the lr Kirby had, intangible and hidden, the clatter IC 3391
        // (spit) / 3392 (swallow) frames, IC 3390 less a frame, IC 3389 less an input; linked to the star
        e->posture.facing = x->sw_lr < 0.0F ? 1 : -1;
        xlu_again(e);
        x->hidden = 1;
        x->clat = icf(w, e, x->sw_drink ? 3392 : 3391);
        x->clat_dec = icf(w, e, 3390);
        x->clat_in = icf(w, e, 3389);
        x->clat_x = x->clat_y = 0;
        return true;
    }
    case SW_THROWN: {
        // ref: ftStatusUniqProcessSwallowedThrown::initStatus (0x8088F98C): shown again; a spat one leaves the star at IC 3394 x its lr's opposite across and
        // IC 3395 up (the stop energy mode 6, gravity from that speed up), a swallowed one at the star's own speed; the clatter IC 3393 frames
        x->hidden = 0;
        xlu(w, e, false);
        f32 vx, vy;
        if (!x->sw_drink) {
            vx = icf(w, e, 3394) * -(f32)e->posture.facing;
            vy = icf(w, e, 3395);
        } else {
            vx = x->sw_vel[0];
            vy = x->sw_vel[1];
        }
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, vx, 0.0F);
        x->en_on |= 1u << BRAWL_KE_STOP;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy);
        x->en_on |= 1u << BRAWL_KE_GRAVITY;
        x->clat = icf(w, e, 3393);
        x->clat_dec = icf(w, e, 3390);
        x->clat_in = icf(w, e, 3389);
        x->clat_x = x->clat_y = 0;
        return true;
    }
    default: return true;
    }
}

// The Swallowed fall: the offset to the mouth shrinks by at most IC 3383 across and IC 3384 up a frame; inside IC 3385 or fully gone it is done
// ref: ftStatusUniqProcessSwallowed::execStatus (0x8088E708)
static void swallowed_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Entity *g = grabber(w, x);
    f32 t4 = x->ra_float[7], t5 = x->ra_float[8];
    f32 vx = icf(w, e, 3383), vy = icf(w, e, 3384), thr = icf(w, e, 3385);
    f32 len = sm_sqrtf(t4 * t4 + t5 * t5);
    bool done;
    if (len <= thr) {
        done = true;
    } else {
        f32 sx = t4, sy = t5;
        bool fx = true, fy = true;
        if (sm_absf(t4) > vx) sx = (t4 < 0.0F ? -1.0F : 1.0F) * vx, fx = false;
        if (sm_absf(t5) > vy) sy = (t5 < 0.0F ? -1.0F : 1.0F) * vy, fy = false;
        x->ra_float[7] = t4 - sx;
        x->ra_float[8] = t5 - sy;
        if (g) {
            f32 ps = scale_of(brawl_cext(g)), ss = scale_of(x);
            e->posture.pos.x = g->posture.pos.x + icf(w, e, 3381) * ps * (f32)g->posture.facing + (t4 - sx);
            e->posture.pos.y = g->posture.pos.y + icf(w, e, 3382) * ps + (t5 - sy) - ss * 3.4F;
        }
        done = fx && fy;
    }
    if (done) ra_set(x, 18, true);
}

void brawl_kswallow_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case SW_SWALLOWED: swallowed_exec(w, e); break;
    case SW_CAPTURE: {
        // ref: ftStatusUniqProcessSwallowedCapture::execStatus (0x8088F27C): facing against Kirby's, until the link event 22 (RA-Bit 17)
        const Entity *g = grabber(w, x);
        if (g && !ra_bit(x, 17)) e->posture.facing = -g->posture.facing;
        break;
    }
    case SW_STAR: {
        // ref: ftStatusUniqProcessSwallowedThrownStar::execStatus (0x80890218): held on the star as it stood after the last update; the clatter run out lets go
        Entity *a = star_of(w, x);
        if (a) {
            e->posture.pos.x = a->posture.pos.x;
            e->posture.pos.y = a->posture.pos.y;
        }
        if (x->clat <= 0.0F) x->pending_status = SW_THROWN;   // (Status.changeStatusRequest: taken in the collision step)
        break;
    }
    case SW_THROWN:
        // ref: ftStatusUniqProcessSwallowedThrown::execStatus (0x8088FDFC): a swallowed one falls at once; a spat one when its clatter has run out
        if (x->sw_drink || x->clat <= 0.0F) x->pending_status = e->situation == SM_GROUND ? 0 : 14;
        break;
    default: break;
    }
}

// ref: updatePosThrown for the statuses that hold like a thrown fighter (brawl_grab.c); the Swallowed's own fix position
bool brawl_kswallow_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    Entity *g = grabber(w, x);
    switch (status) {
    case SW_SWALLOWED:
        // ref: ftStatusUniqProcessSwallowed::execFixPos (0x8088EC50): at the mouth the parent gets the event 20 (Fighter::notifyEventLink: Kirby goes on to
        // SpecialNSwallow, 0x11A) and the victim goes into the drink
        if (ra_bit(x, 18)) {
            if (g) brawl_kirby_swallow_arrived(w, g);
            brawl_change_status(w, e, SW_DRINK);
        }
        return true;
    case SW_CAPTURE:
        // ref: ftStatusUniqProcessSwallowedCapture::execFixPos (0x8088F6A4): held like a thrown fighter; the clatter run out lets go (Capture_Cut)
        if (!ra_bit(x, 17) && x->clat <= 0.0F) {
            e->hit.body.state = 0;
            xlu(w, e, false);
            brawl_change_status(w, e, 0x40);
        }
        return false;   // (the caller's updatePosThrown follows)
    default: return false;
    }
}

bool brawl_kswallow_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (!kswallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    (void)w;
    // (Capture.captureCut / thrownCut put the air map correction back (5): the held fighter, below the floor inside Kirby, comes out on it)
    if (!kswallow_status(next)) x->correct = 5;
    // (the cut hands the fighter back to its air kinetics: gravity and control on, Capture_Cut then pushes it)
    if (status == SW_CAPTURE && next == 0x40) {
        x->ra_bit[0] &= ~(1u << 13);   // (the status data's kinetic type 50 raised RA-Bit 13: no wind or jostle)
        brawl_change_kinetic(w, e, 0);
    }
    switch (status) {
    case SW_DRINK:
        if (next != SW_CAPTURE) {
            xlu(w, e, false);
            x->hidden = 0;
        }
        break;
    case SW_CAPTURE:
        if (next == SW_STAR) {
            // ref: ftStatusUniqProcessSwallowedCapture::exitStatus (0x8088F7F0): Kirby's lr is kept for the star
            const Entity *g = grabber(w, x);
            x->sw_lr = g ? (f32)g->posture.facing : 1.0F;
        } else {
            xlu(w, e, false);
            x->hidden = 0;
        }
        break;
    case SW_STAR: {
        // ref: ftStatusUniqProcessSwallowedThrownStar::exitStatus (0x808902D4): out of it into Swallowed_Thrown the star's speed is kept for a swallowed one
        // and the model lets go of it where the star is now; the star is told (event 25: it goes) and the link is cut
        Entity *a = star_of(w, x);
        if (a) {
            if (next == SW_THROWN) {
                x->sw_vel[0] = brawl_cart(a)->speed[0];
                x->sw_vel[1] = brawl_cart(a)->speed[1];
                e->posture.pos.x = a->posture.pos.x;
                e->posture.pos.y = a->posture.pos.y;
                e->posture.facing = a->posture.facing > 0 ? -1 : 1;
            }
            brawl_art(a)->remove = 1;
        }
        x->sw_star = 0;
        xlu(w, e, false);
        x->hidden = 0;
        break;
    }
    default: break;
    }
    // The star and the throw out of it are not "held" statuses for the capture bookkeeping that follows (brawl_grab_exit: sw_kb is cleared by then), so the link to
    // Kirby would stay: every hit of his on the released fighter was then taken as a hit on the fighter he holds (damage only, brawl_hit.c) and the swallowed
    // fighter flinched from nothing. Leaving them for any other status lets go: Capture.thrownCut. Claim brawl.kirby.swallow-release
    if ((status == SW_STAR || status == SW_THROWN) && !kswallow_status(next)) {
        Entity *g = grabber(w, x);
        if (g && brawl_cext(g)->catch_victim == entity_index(w, e)) brawl_ext(g)->catch_victim = -1;
        x->captured_by = -1;
    }
    return false;   // (the capture bookkeeping of brawl_grab_exit follows)
}
