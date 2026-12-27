// brawl_swallow.c — the fighter inside an inhale: Swallowed (0xD0, pulled into the mouth), Swallowed_Drink (0xD1, down the throat), Swallowed_Capture
// (0xD2, held inside, struggling), Swallowed_Thrown_Star (0xD3, spat out as a star), Swallowed_Thrown (0xD4, flung out of the star) and
// Swallowed_Canceled (0xD5, escaped). The classes are sora_melee.rel's ftStatusUniqProcessSwallowed* (0x8088E208 ..); the parent is the grabber (King
// Dedede here; Kirby's inhale takes the same statuses with the IC 3381.. numbers). Claims brawl.dedede.swallow.*.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_hit.h"
#include "brawl_kirby_copy.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_swallow.h"
#include "brawl_uniq.h"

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

// Posture.getScale: the base scale, 1 but for a Mega Mushroom's and the like (the model's size attribute is not part of it: the probe's Dedede walks the
// eating walk at his full speed, Fox's 1.08 and Dedede's 0.95 change nothing here)
static f32 pscale(const Entity *e)
{
    f32 s = brawl_cext(e)->post_scale;
    return s != 0.0F ? s : 1.0F;
}

static Entity *parent(World *w, const Entity *e)
{
    s8 g = brawl_cext(e)->captured_by;
    return g >= 0 && g < w->nentities && w->entities[g].kind == SM_KIND_FIGHTER ? &w->entities[g] : NULL;
}

bool brawl_swallow_status(s32 status) { return status >= BST_SWALLOWED && status <= BST_SWALLOWED_CANCEL; }
bool brawl_swallow_held(s32 status) { return status >= BST_SWALLOWED && status <= BST_SWALLOWED_CAPTURE; }

// The inhaling fighter's constants: Dedede's (ftKind 32) IC 3404.., Kirby's (5) 3381..; a Kirby with Dedede's copy uses Dedede's
static int ic_base(const Entity *g, const BrawlExt *x)
{
    (void)x;
    (void)g;
    return 3404;   // (Kirby's inhale is not ported)
}

static void clear_main_energies(BrawlExt *x)
{
    // soKineticUtility::clearUnableEnergy: the energy is switched off and its speed cleared
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_DAMAGE; i++)
        if (i != BRAWL_KE_WIND) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    x->en_on &= ~((1u << BRAWL_KE_MOTION) | (1u << BRAWL_KE_GRAVITY) | (1u << BRAWL_KE_CONTROL) | (1u << BRAWL_KE_STOP) | (1u << BRAWL_KE_DAMAGE));
}

// ref: ftStatusUniqProcessSwallowed::initStatus (0x8088E208): turned to face the inhaler, the pull's distances to the mouth kept in RA-Float 7 / 8
// (x and y from the node the link holds, IC 3404 / 3405 times the inhaler's scale, the victim's height less 8.4 of its scale below the node), No_Dead
static void swallowed_init(World *w, Entity *e, Entity *g)
{
    BrawlExt *x = brawl_ext(e);
    clear_main_energies(x);
    e->posture.facing = -g->posture.facing;
    int b = ic_base(g, x);
    f32 sc = pscale(g);
    f32 vs = pscale(e);
    Vec3 n = brawl_cext(g)->node_throw;
    f32 lr = (f32)g->posture.facing;
    x->ra_int[0] = entity_index(w, g);
    x->ra_int[1] = brawl_char(w, g)->base.kind;
    ra_set(x, 19, false);
    x->ra_float[7] = e->posture.pos.x - (n.x + icf(w, e, b) * sc * lr);
    x->ra_float[8] = e->posture.pos.y - (n.y + icf(w, e, b + 1) * sc - vs * 8.4F);
    la_set(x, 1, true);
    la_set(x, 41, true);
    // (the trace: situation 2 from the first frame while the body stays on the floor line: the map correction puts a body that is pulled
    // below it back on top and keeps it airborne; claim brawl.dedede.swallow-air)
    brawl_set_situation(w, e, SM_AIR);
    x->keep_air = 1;
    x->ra_int[3] = 204;   // (Swallowed_Drink's motion: the probe's for Fox, Bowser, Donkey Kong, Ganondorf and Pikachu alike; Swallowed itself plays 41)
}

// ref: ...Swallowed::execStatus (0x8088E708): the remaining offsets shrink by IC 3406 (x) and IC 3407 (y) a frame, each clamped on its own; the
// victim is put at the node plus the offsets (and the inhaler's scale-sized rest) and, once the distance left is within IC 3408 (or both steps were
// whole), RA-Bit 18 says it arrived
static void swallowed_exec(World *w, Entity *e, Entity *g)
{
    BrawlExt *x = brawl_ext(e);
    int b = ic_base(g, x);
    f32 vxm = icf(w, e, b + 2), vym = icf(w, e, b + 3), reach = icf(w, e, b + 4);
    f32 rx = x->ra_float[7], ry = x->ra_float[8];
    f32 d2 = rx * rx + ry * ry;
    f32 dist = sm_sqrtf(d2);
    bool done;
    if (dist <= reach) {
        done = true;
    } else {
        f32 sx = rx, sy = ry;
        bool wx = true, wy = true;
        if (sm_absf(rx) > vxm) {
            sx = vxm * (rx < 0.0F ? -1.0F : 1.0F);
            wx = false;
        }
        if (sm_absf(ry) > vym) {
            sy = vym * (ry < 0.0F ? -1.0F : 1.0F);
            wy = false;
        }
        x->ra_float[7] = rx - sx;
        x->ra_float[8] = ry - sy;
        Vec3 n = brawl_cext(g)->node_throw;
        f32 sc = pscale(g);
        f32 lr = (f32)g->posture.facing;
        e->posture.pos.x = n.x + icf(w, e, b) * sc * lr + (rx - sx);
        e->posture.pos.y = n.y + icf(w, e, b + 1) * sc + (ry - sy) - pscale(e) * 8.4F;
        done = wx && wy;
        // the map correction keeps the pulled body on the floor line whatever the target's depth (the probe: y 0.65 for the whole pull while the
        // target sits 7 below it); ours only pushes a body that is within its own depth out, so the floor is held here (claim brawl.dedede.swallow-air)
        f32 d;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &d) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + d + 0.01F;
            if (e->posture.pos.y < floor_y) e->posture.pos.y = floor_y;
        }
    }
    if (done) ra_set(x, 18, true);
}

static void thrown_hold(World *w, Entity *e)
{
    // ref: soCaptureModuleImpl::updatePosThrown (0x807715F0): the fighter's HipN goes under the thrown pose
    const BrawlChar *c = brawl_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    if (c->hipn >= 0 && (u32)c->hipn < nb) {
        e->posture.pos.x = m[c->hipn].m[3][0];
        e->posture.pos.y = m[c->hipn].m[3][1] - c->capture_h;
    }
}

static bool dd_init(World *w, Entity *e, s32 status)
{
    if (!brawl_swallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    Entity *g = parent(w, e);
    switch (status) {
    case BST_SWALLOWED:
        if (g) swallowed_init(w, e, g);
        break;
    case BST_SWALLOWED_DRINK:
        // ref: ...SwallowedDrink::initStatus (0x8088EE80): the energies cleared, held as a thrown fighter, the whole body intangible, No_Dead
        clear_main_energies(x);
        brawl_hit_set_body(w, e, 2);   // (the game's probe: script 0 flash on both fighters at the catch)
        la_set(x, 1, true);
        la_set(x, 41, true);
        break;
    case BST_SWALLOWED_CAPTURE:
        // ref: ...SwallowedCapture::initStatus (0x8088F07C): the model and effects off; Controller.startClatter(IC 3411, IC 3410 a frame)
        clear_main_energies(x);
        e->hit.body.state = 2;   // (the status change cleared the whole-body state Drink set; Capture keeps it: Drink's exit cancels it only for other statuses)
        x->hidden = 1;
        x->clat = icf(w, e, 3411);
        x->clat_dec = icf(w, e, 3410);
        x->clat_in = icf(w, e, 3409);
        x->clat_x = x->clat_y = 0;
        la_set(x, 1, true);
        la_set(x, 41, true);
        break;
    case BST_SWALLOWED_STAR:
        // ref: ...SwallowedThrownStar::initStatus (0x8088FF50): facing against the inhaler's direction (RA-Float 9), intangible and hidden, the
        // clatter IC 3414 frames at IC 3413 a frame, linked to the star (RA-Basic 2)
        e->posture.facing = (s8)(x->ra_float[9] < 0.0F ? 1 : -1);
        x->en_on |= 1u << BRAWL_KE_DAMAGE;   // (the probe: the damage energy is on, still at rest)
        e->hit.body.state = 2;
        x->hidden = 1;
        x->clat = icf(w, e, 3414);
        x->clat_dec = icf(w, e, 3413);
        x->clat_in = 0.0F;
        x->clat_x = x->clat_y = 0;
        break;
    case BST_SWALLOWED_THROWN: {
        // ref: ...SwallowedThrown::initStatus (0x8088F98C): out of the star, shown, hurtable; the stop energy (mode 6) at IC 3416 against the facing (or the star's
        // speed, RA-Bit 16) and the gravity energy at IC 3417; the clatter IC 3415 frames
        brawl_hit_set_body(w, e, 0);
        x->hidden = 0;
        f32 sx, sy;
        if (!ra_bit(x, 16)) {
            sx = icf(w, e, 3416) * (x->ra_float[4] != 0.0F ? x->ra_float[4] : -(f32)e->posture.facing);
            sy = icf(w, e, 3417);
        } else {
            sx = x->ra_float[5];
            sy = x->ra_float[6];
        }
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sx, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sy);
        x->clat = icf(w, e, 3415);
        x->clat_dec = icf(w, e, 3413);
        x->clat_in = icf(w, e, 3412);
        x->clat_x = x->clat_y = 0;
        break;
    }
    case BST_SWALLOWED_CANCEL: {
        // ref: ...SwallowedCancel::initStatus (0x808905BC): shown, facing the way the inhaler does, put at its node IC 3418 across and IC 3419 up, and thrown
        // out at IC 3420 along IC 3421 radians (stop energy mode 6 against the facing, gravity for the rise); the clatter IC 3422 frames
        x->hidden = 0;
        brawl_hit_set_body(w, e, 0);
        if (g) {
            // (the node is the inhaler's ThrowN, which in the eating statuses no animation moves: it stays at the model's origin, the probe's x -31.86 y 0.65 for
            // Dedede standing there; ours poses it a body-height lower, so the position is used)
            Vec3 n = g->posture.pos;
            f32 lr = (f32)g->posture.facing;
            e->posture.facing = g->posture.facing;
            e->posture.pos = v3(n.x + lr * icf(w, e, 3418), n.y + icf(w, e, 3419), n.z);
            e->posture.pos_prev = e->posture.pos;
            f32 sn, cs;
            brawl_sincos_rad(icf(w, e, 3421), &sn, &cs);
            brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, -lr * (icf(w, e, 3420) * cs), 0.0F);
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 3420) * sn);
        }
        x->captured_by = -1;
        x->en_on |= 1u << BRAWL_KE_DAMAGE;
        x->clat = icf(w, e, 3422);
        x->clat_dec = icf(w, e, 3413);
        x->clat_in = icf(w, e, 3412);
        x->clat_x = x->clat_y = 0;
        break;
    }
    default: break;
    }
    return true;
}

static bool dd_exec(World *w, Entity *e, s32 status)
{
    if (!brawl_swallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    Entity *g = parent(w, e);
    if (brawl_swallow_held(status) && e->situation != SM_AIR) brawl_set_situation(w, e, SM_AIR);
    switch (status) {
    case BST_SWALLOWED:
        if (g) swallowed_exec(w, e, g);
        break;
    case BST_SWALLOWED_CAPTURE:
        // ref: ...SwallowedCapture::execStatus (0x8088F27C): until the spit (RA-Bit 17) it faces the way the inhaler does not, turning with him
        if (!ra_bit(x, 17) && g) e->posture.facing = -g->posture.facing;
        break;
    case BST_SWALLOWED_STAR: {
        // ref: ...SwallowedThrownStar::execStatus (0x80890218): held on the star (Link.adjustModelConstraintPosture); out of it when the clatter is up
        Entity *s = x->ra_int[2] >= 0 && x->ra_int[2] < w->nentities ? &w->entities[x->ra_int[2]] : NULL;
        if (s && s->kind == SM_KIND_ARTICLE) e->posture.pos = v3(s->posture.pos.x, s->posture.pos.y, e->posture.pos.z);
        if (x->clat <= 0.0F) x->pending_status = BST_SWALLOWED_THROWN;
        break;
    }
    case BST_SWALLOWED_THROWN:
        // ref: ...SwallowedThrown::execStatus (0x8088FDFC): into Fall when the clatter is up (at once for a star's)
        if (ra_bit(x, 16) || x->clat <= 0.0F) x->pending_status = BST_FALL;
        break;
    case BST_SWALLOWED_CANCEL:
        if (x->clat <= 0.0F) x->pending_status = BST_FALL;
        break;
    default: break;
    }
    return true;
}

static bool dd_fixpos(World *w, Entity *e, s32 status)
{
    if (!brawl_swallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    Entity *g = parent(w, e);
    switch (status) {
    case BST_SWALLOWED:
        // ref: ...Swallowed::execFixPos (0x8088EC50): arrived: the inhaler's link event 20 and on down the throat
        if (ra_bit(x, 18) && g) {
            ra_set(x, 18, false);
            brawl_special_inhale_event(w, g, e, 20, 0.0F, 0.0F);
            x->pending_status = BST_SWALLOWED_DRINK;
        }
        break;
    case BST_SWALLOWED_DRINK:
    case BST_SWALLOWED_CAPTURE:
        thrown_hold(w, e);
        if (status == BST_SWALLOWED_CAPTURE && x->clat <= 0.0F && g) {
            // ref: ...SwallowedCapture::execFixPos (0x8088F6A4): the struggle won: Swallowed_Canceled (Dedede's)
            brawl_hit_set_body(w, e, 0);
            x->pending_status = BST_SWALLOWED_CANCEL;
        }
        break;
    default: break;
    }
    return true;
}

static bool dd_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (!brawl_swallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    Entity *g = parent(w, e);
    if (brawl_swallow_held(status) && !brawl_swallow_held(next)) {
        x->keep_air = 0;
        la_set(x, 1, false);    // No_Dead / No_Dead_Up: the held statuses' init raised them; the fighter is mortal again once out (the probe's KO of the spat fighter)
        la_set(x, 41, false);
    }
    switch (status) {
    case BST_SWALLOWED:
        if (next != BST_SWALLOWED_DRINK) goto cut;
        break;
    case BST_SWALLOWED_DRINK:
        if (next != BST_SWALLOWED_CAPTURE) {
            brawl_hit_set_body(w, e, 0);
            x->hidden = 0;
            goto cut;
        }
        break;
    case BST_SWALLOWED_CAPTURE:
        if (next == BST_SWALLOWED_STAR) {
            x->ra_float[9] = g ? (f32)g->posture.facing : x->ra_float[9];
        } else {
            brawl_hit_set_body(w, e, 0);
        }
        x->hidden = 0;
        goto cut;
    case BST_SWALLOWED_STAR:
        // ref: ...SwallowedThrownStar::exitStatus (0x808902D4): into Swallowed_Thrown the star's speed and the facing are kept; the star told to go (event 25)
        if (next == BST_SWALLOWED_THROWN) {
            Entity *s = x->ra_int[2] >= 0 && x->ra_int[2] < w->nentities ? &w->entities[x->ra_int[2]] : NULL;
            if (s && s->kind == SM_KIND_ARTICLE) {
                x->ra_float[5] = brawl_cart(s)->speed[0];
                x->ra_float[6] = brawl_cart(s)->speed[1];
                e->posture.pos = v3(s->posture.pos.x, s->posture.pos.y, e->posture.pos.z);   // (Link.adjustModelConstraintPosture once more: the star has moved)
            }
        }
        {
            Entity *s = x->ra_int[2] >= 0 && x->ra_int[2] < w->nentities ? &w->entities[x->ra_int[2]] : NULL;
            if (s && s->kind == SM_KIND_ARTICLE) brawl_dedede_star_release(w, s);
        }
        brawl_hit_set_body(w, e, 0);
        x->hidden = 0;
        break;
    default: break;
    }
    return true;
cut:
    // Capture.captureCut: the hold is let go; the inhaler is told with link event 9 (the cut), which ends its eating (Fighter::notifyEventLink case 9)
    if (g && brawl_cext(g)->catch_victim == entity_index(w, e)) {
        brawl_special_inhale_event(w, g, e, 9, 0.0F, 0.0F);
        brawl_ext(g)->catch_victim = -1;
    }
    if (next != BST_SWALLOWED_CANCEL) x->captured_by = -1;   // (Swallowed_Canceled's init still reads the parent: it lets go itself)
    x->clat = 0.0F;
    return true;
}

// ref: Fighter::notifyEventLink (0x8083BDA0) cases 19, 22, 23, 26, 54 for a fighter linked as a swallowed one
void brawl_swallow_event(World *w, Entity *v, s32 event, f32 a, f32 b, s32 star)
{
    BrawlExt *x = brawl_ext(v);
    switch (event) {
    case 19:   // down the throat: Swallowed_Drink goes on to Swallowed_Capture
        if (x->status == BST_SWALLOWED_DRINK) brawl_change_status(w, v, BST_SWALLOWED_CAPTURE);
        break;
    case 22: ra_set(x, 17, true); break;   // spat: the struggle is over
    case 23:   // the star: RA-Basic 2 its handle, RA-Bit 16 a flag; Swallowed_Thrown_Star
        x->ra_int[2] = star;
        if (a != 0.0F) ra_set(x, 16, true);
        brawl_change_status(w, v, BST_SWALLOWED_STAR);
        break;
    case 26: brawl_change_status(w, v, BST_SWALLOWED_THROWN); break;
    case 54: x->hidden = 1; break;   // Visibility.setWhole(0)
    default: (void)b; break;
    }
}

// --- the dispatch: Kirby's inhale holds its victim with brawl_swallow_kirby.c's machine (sw_kb), King Dedede's with the one above ------------------------------
static bool kirby_grabber(World *w, const BrawlExt *x)
{
    s8 g = x->captured_by;
    return g >= 0 && g < w->nentities && w->entities[g].kind == SM_KIND_FIGHTER && brawl_kirby_copy_code_kind(w, &w->entities[g]) == 0x05;   // (Kirby's Dedede copy: Dedede's)
}

bool brawl_swallow_init(World *w, Entity *e, s32 status)
{
    if (!brawl_swallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    if (status == BST_SWALLOWED) x->sw_kb = kirby_grabber(w, x) ? 1 : 0;
    return x->sw_kb ? brawl_kswallow_init(w, e, status) : dd_init(w, e, status);
}

bool brawl_swallow_exec(World *w, Entity *e, s32 status)
{
    if (!brawl_swallow_status(status)) return false;
    if (brawl_ext(e)->sw_kb) {
        brawl_kswallow_exec(w, e, status);
        return true;
    }
    return dd_exec(w, e, status);
}

bool brawl_swallow_fixpos(World *w, Entity *e, s32 status)
{
    if (!brawl_swallow_status(status)) return false;
    return brawl_ext(e)->sw_kb ? brawl_kswallow_fixpos(w, e, status) : dd_fixpos(w, e, status);
}

bool brawl_swallow_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (!brawl_swallow_status(status)) return false;
    BrawlExt *x = brawl_ext(e);
    bool r = x->sw_kb ? brawl_kswallow_exit(w, e, status, next) : dd_exit(w, e, status, next);
    if (!brawl_swallow_status(next)) x->sw_kb = 0;
    return r;
}
