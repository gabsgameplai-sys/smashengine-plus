// brawl_wall.c — Brawl's walls and ceilings for fighters: the ground module's touch queries (requirement 0x0C, the
// wall jump and cling terms), the general terms 10001 / 10002, and ftStatusUniqProcessPassive, the one uniq process of
// the techs, the wall jump, the wall cling and the wall and ceiling stops (statuses 0x60..0x6C).
//
// There is no Brawl decomp; each rule was read from the function named in its `// ref:` (RSBE01 rev 2, BrawlFuncMap.map
// names, lifted from a RAM dump with tools/brawl_lift.py) and checked against the Dolphin probe's traces
// (tests/brawl/wall_*.txt). Claims brawl.wall.*.
#include "brawl_wall.h"

#include "brawl_env.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_piece.h"
#include "sm_sim.h"
#include "sm_stage.h"

static Vec2 v2(f32 x, f32 y) { Vec2 r = { x, y }; return r; }
static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }

// The summed speed of the enabled energies (Kinetic.getSumSpeed: attribute -1 all of them, 1 the fighter's own: not the
// floor's carry or the jostle's push).
static void sum_speed(const BrawlExt *x, f32 out[2], bool own)
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++) {
        if (!((x->en_on >> i) & 1)) continue;
        if (own && (i == BRAWL_KE_GROUND_MOVEMENT || i == BRAWL_KE_JOSTLE)) continue;
        out[0] += x->en[i].speed[0];
        out[1] += x->en[i].speed[1];
    }
}

// --- the ground module's touch queries -----------------------------------------------------------------------------
// The map correction's contacts this frame (CollState.mask_curr) stand for grCollStatus's touch flags: the engine's
// right wall (SM_COLL_RWALL, a line facing right) is the one on the body's left, Brawl's touch kind 2.

bool brawl_ground_touch(const World *w, const Entity *e, u32 mask)
{
    (void)w;
    const BrawlExt *x = brawl_cext(e);
    u32 m = e->coll.mask_curr;
    if ((mask & 1) && (m & SM_COLL_CEIL)) return true;
    if ((mask & 2) && ((m & SM_COLL_RWALL) || x->wall_attach > 0)) return true;
    if ((mask & 4) && ((m & SM_COLL_LWALL) || x->wall_attach < 0)) return true;
    // (the floor: also the collision status the last map correction left, which a script's 09 00 2 after it does not clear: Snake's DownBoundU
    // sets the air situation on Down's frame 1, then Down's script asks isTouch(8) before its Fall, which the game's does not take;
    // sp_snake_dsmash_c35 / c70, claim brawl.env.correct-ground-op)
    if ((mask & 8) && (e->situation == SM_GROUND || x->mc_ground)) return true;
    return false;
}

static s32 touch_line(const Entity *e, u32 kind)
{
    const BrawlExt *x = brawl_cext(e);
    if (kind == 2) return x->wall_attach > 0 ? x->wall_line : e->coll.rwall_line;
    if (kind == 4) return x->wall_attach < 0 ? x->wall_line : e->coll.lwall_line;
    if (kind == 1) return e->coll.ceil_line;
    return e->coll.floor_line;
}

// ref: soGroundModuleImpl::isAttachable (0x8073477C): the touched line of the kind (ceiling, floor, left or right wall, in
// that order of the mask's bits) without its material's no-wall-jump flag (0x80; claim brawl.stage.collision-format)
bool brawl_ground_attachable(const World *w, const Entity *e, u32 mask)
{
    u32 kind = (mask & 1) ? 1 : (mask & 8) ? 8 : (mask & 2) ? 2 : (mask & 4) ? 4 : 0;
    if (!kind || !world_stage(w)) return false;
    s32 line = touch_line(e, kind);
    if (line < 0 || line >= world_stage(w)->nlines) return false;
    return !(world_line_flags(w, world_stage(w), line, 0) & SM_SURF_NO_WALLJUMP);
}

// ref: soGroundModuleImpl::getTouchNormal (0x807323B8)
Vec2 brawl_ground_touch_normal(const World *w, const Entity *e, u32 mask)
{
    const BrawlExt *x = brawl_cext(e);
    Vec2 n = { 0.0F, 0.0F };
    if ((mask & 1) && brawl_ground_touch(w, e, 1)) n = v2(n.x + e->coll.ceil_normal.x, n.y + e->coll.ceil_normal.y);
    if ((mask & 2) && brawl_ground_touch(w, e, 2)) {
        Vec2 k = x->wall_attach > 0 ? x->wall_n : e->coll.rwall_normal;
        n = v2(n.x + k.x, n.y + k.y);
    }
    if ((mask & 4) && brawl_ground_touch(w, e, 4)) {
        Vec2 k = x->wall_attach < 0 ? x->wall_n : e->coll.lwall_normal;
        n = v2(n.x + k.x, n.y + k.y);
    }
    if (n.x != 0.0F || n.y != 0.0F) {
        f32 r = brawl_rsqrtf(n.x * n.x + n.y * n.y);
        n = v2(n.x * r, n.y * r);
    }
    return n;
}

// The side of a wall touched now: 1 kind 2 (on the body's left), -1 kind 4, 0 none; *bad when that wall can't be jumped
// or clung to (the terms fail at once).
static f32 wall_side(const World *w, const Entity *e, bool *bad)
{
    *bad = false;
    if (brawl_ground_touch(w, e, 2)) {
        *bad = !brawl_ground_attachable(w, e, 2);
        return 1.0F;
    }
    if (brawl_ground_touch(w, e, 4)) {
        *bad = !brawl_ground_attachable(w, e, 4);
        return -1.0F;
    }
    return 0.0F;
}

// The wall's tilt from upright in degrees as the cling sees it (positive leaning over the fighter's back)
static f32 wall_tilt(Vec2 n, f32 dir) { return 90.0F + 57.29578F * (-dir * brawl_atan2_rad(n.x, n.y)); }

// ref: ftGeneralTermDisideModuleImpl::checkEstablishSub (0x8085CF04) case 10001: touching a wall that can be jumped from
// (not the one jumped from last while LA-Basic 4 counts down), moving sideways at IC 3085 or more, and the stick away
// from it past IC 3223 or flicked away within IC 23070 frames, or the stick flicked up past IC 3138 within IC 23035
// frames, or the jump button pressed. Claim brawl.wall.jump-term.
bool brawl_wall_jump_term(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlPad *p = brawl_pad(e);
    bool bad;
    f32 dir = wall_side(w, e, &bad);
    if (bad || dir == 0.0F) return false;
    if (dir == x->la_float[2] && x->la_int[4] > 0) return false;
    f32 s[2];
    sum_speed(x, s, false);
    if (!(sm_absf(s[0]) >= icf(w, e, 3085))) return false;
    f32 lim = icf(w, e, 3223);
    s32 fw = ici(w, e, 23070);
    if (dir == 1.0F && (p->stick[0] >= lim || ((s32)p->flick[0] < fw && p->flick_dir[0] == 1))) return true;
    if (dir == -1.0F && (p->stick[0] <= -lim || ((s32)p->flick[0] < fw && p->flick_dir[0] == -1))) return true;
    if (p->stick[1] >= icf(w, e, 3138) && (s32)p->flick[1] < ici(w, e, 23035)) return true;
    return (p->trigger & brawl_button_mask(2)) != 0;
}

// ref: ftGeneralTermDisideModuleImpl::checkEstablishSub case 10002: touching a wall that can be clung to, LA-Basic 11 (the
// time since the last cling) out, the stick held toward the wall past IC 3223, not rising, and the wall leaning between
// IC 3229 and IC 3228 degrees. Claim brawl.wall.cling-term.
bool brawl_wall_cling_term(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlPad *p = brawl_pad(e);
    bool bad;
    f32 dir = wall_side(w, e, &bad);
    if (bad || dir == 0.0F || x->la_int[11] > 0) return false;
    f32 lim = icf(w, e, 3223);
    if (dir == 1.0F ? !(p->stick[0] <= -lim) : !(p->stick[0] >= lim)) return false;
    f32 s[2];
    sum_speed(x, s, true);
    if (s[1] > 0.0F) return false;
    f32 t = wall_tilt(brawl_ground_touch_normal(w, e, dir == 1.0F ? 2 : 4), dir);
    return t < icf(w, e, 3228) && t > icf(w, e, 3229);
}

// --- ftUtil's placements --------------------------------------------------------------------------------------------

// ref: ftUtil::adjustWall (0x8089E390): face `lr`; move along x by the shape's side toward the wall (left for side > 0) and
// TransN's depth at the motion's frame times side x mul; the shape remade with its sides at the least (Min_LR) and, with fix
// (its first argument 1), held (Fix), and the map correction from where the fighter was; off a floor it no longer touches, airborne.
void brawl_adjust_wall(World *w, Entity *e, bool fix, f32 lr, f32 side, f32 mul)
{
    if (lr != 0.0F) e->posture.facing = lr > 0.0F ? 1 : -1;
    brawl_ext(e)->rot_lr_on = 0;   // (Posture.updateRotYLr: the model turns with it)
    Vec3 from = e->posture.pos;
    f32 d = side > 0.0F ? e->coll.diamond.left : e->coll.diamond.right;
    e->posture.pos.x += d + mul * (brawl_transn_now(w, e).z * side);
    brawl_env_adjust(w, e, from, true, fix);
    if (e->situation == SM_GROUND && !(e->coll.mask_curr & SM_COLL_FLOOR)) brawl_set_situation(w, e, SM_AIR);
}

// ref: ftUtil::adjustCeil (0x8089E634): face `lr`; up by the shape's height and TransN's height at the motion's frame; the shape's top
// at the least, or reaching the ceiling it touched (Min_U), held with fix, and the map correction from where the fighter was.
void brawl_adjust_ceil(World *w, Entity *e, bool fix, f32 lr)
{
    if (lr != 0.0F) e->posture.facing = lr > 0.0F ? 1 : -1;
    brawl_ext(e)->rot_lr_on = 0;
    Vec3 from = e->posture.pos;
    e->posture.pos.y += (e->coll.diamond.top - e->coll.diamond.bottom) + brawl_transn_now(w, e).y;
    brawl_env_adjust(w, e, from, false, fix);
}

// The contact effect (ftUtil::getAirGroundTouchInfo: the touched point and its normal): at the body's side toward the wall
// (or its top for the ceiling), turned to the normal
void brawl_wall_touch_effect(World *w, Entity *e, u32 id, u32 kind)
{
    Vec2 n = brawl_ground_touch_normal(w, e, kind);
    if (n.x == 0.0F && n.y == 0.0F) return;
    const Diamond *d = &e->coll.diamond;
    Vec3 p = e->posture.pos;
    if (kind == 1) p.y += d->top;
    else {
        p.x += kind == 2 ? d->left : d->right;
        p.y += d->side_y;
    }
    brawl_gfx_world(w, e, id, p, v3(0.0F, 0.0F, brawl_atan2_rad(-n.x, n.y)), 1.0F);
}

// ref: soGroundModuleImpl::attach (0x807348E0): the touched wall of the kind is held (the touch reads it while the fighter
// clings; its normal kept for the tilt check)
static void attach(World *w, Entity *e, u32 kind)
{
    BrawlExt *x = brawl_ext(e);
    if (x->wall_attach == (kind == 2 ? 1 : -1)) return;   // (held already: Attach_Wall into its wait)
    s32 line = touch_line(e, kind);
    Vec2 n = brawl_ground_touch_normal(w, e, kind);
    if (line < 0 || (n.x == 0.0F && n.y == 0.0F)) return;
    x->wall_attach = kind == 2 ? 1 : -1;
    x->wall_line = (s16)line;
    x->wall_n = n;
}

// ref: ftUtil::setAngleWallNormal (0x8089DFC8): the wall's normal (kind 4's, else kind 2's, else straight up) turned by 90 x lr
// degrees; XRotN (node 302) leans by lr x its angle. Returns the angle (degrees).
static f32 angle_wall_normal(World *w, Entity *e)
{
    f32 lr = (f32)e->posture.facing;
    Vec2 n = brawl_ground_touch(w, e, 4) ? brawl_ground_touch_normal(w, e, 4) : brawl_ground_touch(w, e, 2) ? brawl_ground_touch_normal(w, e, 2) : v2(0.0F, 1.0F);
    f32 s, c;
    brawl_sincos_rad(0.017453292F * (90.0F * lr), &s, &c);
    Vec2 r = { n.x * c - n.y * s, n.x * s + n.y * c };
    f32 deg = 57.29578F * (lr * brawl_atan2_rad(r.x, r.y));
    brawl_xangle_set(e, deg);
    return deg;
}

static f32 touch_dir(const World *w, const Entity *e)
{
    return brawl_ground_touch(w, e, 4) ? -1.0F : brawl_ground_touch(w, e, 2) ? 1.0F : 0.0F;
}

// --- ftStatusUniqProcessPassive -------------------------------------------------------------------------------------

// ref: ftStatusUniqProcessPassive::initStatus (0x808796DC). The ground techs (0x60, 0x61) only start their effect there
// (not made here: their scripts choose the motion).
void brawl_wall_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case BST_PASSIVE_WALL: {
        brawl_change_motion(w, e, 0xC1, 0.0F, 1.0F);
        f32 dir = touch_dir(w, e);
        brawl_adjust_wall(w, e, true, dir, dir, 1.0F);
        e->hit.body.intangible = ici(w, e, 23056);   // (Hit.setXluFrameGlobal: intangible at once)
        e->hit.body.timed = 2;
        brawl_wall_touch_effect(w, e, 44, dir > 0.0F ? 2 : 4);
        break;
    }
    case BST_PASSIVE_WALL_JUMP: {
        f32 dir = touch_dir(w, e);
        f32 frame = 0.0F;
        if (x->motion == 0xC1) frame = x->frame;   // (out of Passive_Wall, its frame goes on)
        else brawl_wall_touch_effect(w, e, 44, dir > 0.0F ? 2 : 4);
        brawl_change_motion(w, e, 0xC2, frame, 1.0F);
        if (dir != 0.0F) brawl_adjust_wall(w, e, true, dir, dir, 1.0F);
        e->hit.body.intangible = ici(w, e, 23056);
        e->hit.body.timed = 2;
        break;
    }
    case BST_PASSIVE_CEIL:
        brawl_change_motion(w, e, 0xC3, 0.0F, 1.0F);
        brawl_adjust_ceil(w, e, true, (f32)e->posture.facing);
        brawl_wall_touch_effect(w, e, 44, 1);
        break;
    case BST_STOP_WALL: {
        brawl_change_motion(w, e, 0xD2, 0.0F, 1.0F);
        f32 lr = (f32)e->posture.facing;
        brawl_adjust_wall(w, e, true, lr, -lr, -1.0F);
        break;
    }
    case BST_STOP_CEIL:
        brawl_change_motion(w, e, 0xD3, 0.0F, 1.0F);
        brawl_adjust_ceil(w, e, true, (f32)e->posture.facing);
        break;
    case BST_WALL_JUMP: {
        brawl_change_motion(w, e, 0xC2, 0.0F, 1.0F);
        f32 dir = touch_dir(w, e);
        if (dir != 0.0F) {
            brawl_adjust_wall(w, e, true, dir, dir, 1.0F);
            brawl_wall_touch_effect(w, e, 135, dir > 0.0F ? 2 : 4);
        }
        x->la_float[2] = dir;                       // LA-Float 2 Wall_Jump_Dir
        x->la_int[4] = ici(w, e, 23069);            // LA-Basic 4 Wall_Jump_Past_Frame
        break;
    }
    case BST_ATTACH_WALL: {
        brawl_change_motion(w, e, 0xC4, 0.0F, 1.0F);
        f32 dir = touch_dir(w, e);
        attach(w, e, dir == -1.0F ? 4 : 2);
        brawl_adjust_wall(w, e, true, dir, dir, 1.0F);
        brawl_wall_touch_effect(w, e, 135, dir == -1.0F ? 4 : 2);
        break;
    }
    case BST_ATTACH_WALL_WAIT: {
        // LA-Basic 12 Attach_Wall_Count: each cling of the airtime lasts IC 23074 x IC 3230^(count - 1) frames (RA-Basic 2)
        s32 n = x->la_int[12]++;
        f32 t = (f32)ici(w, e, 23074);
        for (s32 i = 1; i < n; i++) t *= icf(w, e, 3230);
        x->ra_int[2] = (s32)t;
        attach(w, e, e->posture.facing < 0 ? 4 : 2);
        break;
    }
    default:
        break;
    }
}

// ref: ftStatusUniqProcessPassive::execStop (0x8087A2A4): the lean is kept through a hitlag
void brawl_wall_exec_stop(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status < BST_PASSIVE || status > BST_DETACH_WALL_JUMP) return;
    BrawlExt *x = brawl_ext(e);
    if (x->ra_float[4] != 0.0F) brawl_xangle_set(e, x->ra_float[4]);
}

// ref: ftStatusUniqProcessPassive::execFixPos (0x8087A304): the wall techs and the wall jump lean with the wall while their
// motion is held (rate 0); the cling leans with it every frame and lets go (Fall) once it tilts out of IC 3229..3228
bool brawl_wall_fixpos(World *w, Entity *e, s32 status)
{
    if (status < BST_PASSIVE || status > BST_DETACH_WALL_JUMP) return false;
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case BST_PASSIVE_WALL: case BST_PASSIVE_WALL_JUMP: case BST_WALL_JUMP:
        if (x->rate == 0.0F) x->ra_float[4] = angle_wall_normal(w, e);
        break;
    case BST_ATTACH_WALL: case BST_ATTACH_WALL_WAIT: {
        f32 lr = (f32)e->posture.facing;
        x->ra_float[4] = angle_wall_normal(w, e);
        f32 t = wall_tilt(brawl_ground_touch_normal(w, e, lr == 1.0F ? 2 : 4), lr);
        if (!(t < icf(w, e, 3228)) || t <= icf(w, e, 3229)) x->pending_status = BST_FALL;   // (Status.changeStatusRequest)
        break;
    }
    default:
        break;
    }
    return true;
}

// ref: ftStatusUniqProcessPassive::exitStatus (0x8087A544): Stop_Ceil leaves the gravity energy's speed at 0 (+0xC); a clung
// wall is let go out of the cling
void brawl_wall_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    // the clung wall is let go, but its touch stays until the next map correction (grCollStatus's flags: the probe's Diddy Kong pushing
    // off with the stick away goes from Detach_Wall straight into Wall_Jump, its first transition check still touching the wall)
    if (x->wall_attach && next != BST_ATTACH_WALL && next != BST_ATTACH_WALL_WAIT) {
        if (x->wall_attach > 0) {
            e->coll.mask_curr |= SM_COLL_RWALL;
            e->coll.rwall_line = x->wall_line;
            e->coll.rwall_normal = x->wall_n;
        } else {
            e->coll.mask_curr |= SM_COLL_LWALL;
            e->coll.lwall_line = x->wall_line;
            e->coll.lwall_normal = x->wall_n;
        }
        x->wall_attach = 0;
    }
    if (status == BST_STOP_CEIL) x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
}

// ref: Fighter::notifyEventChangeSituation (0x8083C6E4): any situation but the air zeroes LA-Basic 3 (Wall_Jump_Count), 4
// (Wall_Jump_Past_Frame), 11 (No_Attach_Wall_Frame), 12 (Attach_Wall_Count) and LA-Float 2 (Wall_Jump_Dir)
void brawl_wall_situation(Entity *e, Situation s)
{
    if (s == SM_AIR) return;
    BrawlExt *x = brawl_ext(e);
    x->la_int[3] = x->la_int[4] = x->la_int[11] = x->la_int[12] = 0;
    x->la_float[2] = 0.0F;
}
