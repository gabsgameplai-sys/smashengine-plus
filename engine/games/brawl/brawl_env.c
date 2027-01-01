// brawl_env.c — see brawl_env.h.
#include "brawl_env.h"
#include "brawl_gimmick.h"

#include "brawl_cliff.h"
#include "brawl_damage.h"
#include "brawl_game.h"
#include "brawl_ground.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_be.h"

// The fixed body: bottom at the origin, 5 wide either side and 16 tall, the shape the probe shows while a
// fighter enters (Entry's plain rhombus); also the floor push-out's reference height.
static const Diamond kBody = { .top = 16.0F, .bottom = 0.0F, .side_y = 8.0F, .left = -5.0F, .right = 5.0F };

void brawl_env_spawn(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    e->coll.diamond = e->coll.diamond_prev = kBody;
    e->coll.floor_line = -1;
    e->coll.ignore_line = -1;
    e->coll.floor_normal = (Vec2){ 0.0F, 1.0F };
    x->ecb_center = (Vec2){ 0.0F, 0.5F * kBody.top };
    x->ecb_half_w = kBody.right;
    x->ecb_h = kBody.top;
    if (world_stage(w)) {
        f32 d;
        s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &d);
        if (line >= 0 && d < 2.0F) e->coll.floor_line = line;
    }
}

static bool fed(World *w, Entity *e, BrawlCollOracle *o)
{
    if (!oracle(w, e, "collide", o, sizeof *o)) return false;
    e->posture.pos = o->pos;
    return true;
}

// ref: soGroundShapeImpl::updateRhombusModify (0x80739ba4) and calcRhombusModify (0x80739a80): the ground
// shape from the fighter's ECB bones (this frame's pose, before the leg IK) relative to its position:
// left / right the bones' extremes in x (at least 0.5, 1 after the final clamps, either side; widened to
// the data's minimum width about the position), top their highest point (at least 1), bottom the
// position (flag Ground on the ground and ledge; in the air the bones' lowest point but never above the
// position), the side points at mid-height plus the data's offset; Front_Fix (the ledge statuses) pulls
// the side facing the wall in to 0.1. Entry uses the plain kind (updateRhombus), kept as the fixed body.
// Claim brawl.ecb.rhombus.
static Diamond rhombus(World *w, Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    const BrawlExt *x = brawl_cext(e);
    if (x->status == BST_ENTRY || c->ecb_bone[0] < 0) return kBody;
    if (x->status == BST_ICE) {
        // ref: ftStatusUniqProcessIce::initStatus (0x8088AE5C): Ground.modifyRhombus(node 302's y + IC 3110, its y - IC 3110, IC 3110): the block, a
        // square on the frozen pose's node (claim brawl.freeze.shape)
        Mat43 m[SM_MAX_BONES];
        u32 n = brawl_skel_pose_raw(w, e, m);
        s16 b = brawl_node(c, 302);
        f32 r = brawl_ice_radius(w, e);
        f32 ny = b >= 0 && (u32)b < n ? m[b].m[3][1] - e->posture.pos.y : 0.0F;
        return (Diamond){ .top = ny + r, .bottom = ny - r, .side_y = ny, .left = -r, .right = r };
    }
    Mat43 m[SM_MAX_BONES];
    u32 n = brawl_skel_pose_raw(w, e, m);
    f32 L = 3.40282347e38F, D = 0.0F, R = 1.17549435e-38F, U = 1.17549435e-38F;
    for (int i = 0; i < BRAWL_ECB_BONES && c->ecb_bone[i] >= 0; i++) {
        u32 b = (u32)c->ecb_bone[i];
        if (b >= n) continue;
        f32 dx = m[b].m[3][0] - e->posture.pos.x, dy = m[b].m[3][1] - e->posture.pos.y;
        if (dx < L) L = dx;
        if (dx > R) R = dx;
        if (dy < D) D = dy;
        if (dy > U) U = dy;
    }
    f32 minw = c->ecb_min_w > 1.0F ? c->ecb_min_w : 1.0F, minh = c->ecb_min_h > 1.0F ? c->ecb_min_h : 1.0F;
    if (sm_absf(R - L) < minw) {
        L = -0.5F * minw;
        R = 0.5F * minw > 0.5F ? 0.5F * minw : 0.5F;
    } else if (R < 0.5F) {
        R = 0.5F;
    }
    if (L > -0.5F) L = -0.5F;
    if (sm_absf(U - D) < minh) {
        f32 mid = 0.5F * (U + D);
        U = mid + 0.5F * minh;
        D = mid - 0.5F * minh;
    }
    if (U < 1.0F) U = 1.0F;
    if (D < 0.0F || e->situation != SM_AIR) D = 0.0F;
    f32 side = 0.5F * (U + D) + c->ecb_side;
    if (sm_absf(U - D) < 1.0F) {
        U += 1.0F;
        side = 0.5F * (U + D);
    }
    if (U < 1.0F) U = 1.0F;
    if (L > -1.0F) L = -1.0F;
    if (R < 1.0F) R = 1.0F;
    if (U < D) U = D + 1.0F;
    if (side > U || side < D) side = 0.5F * (U + D);
    if (U - side < 0.001F || side - D < 0.001F) side = 0.5F * (U + D);
    if (x->shape_front) {
        if (e->posture.facing < 0) L = -0.1F;
        else R = 0.1F;
    }
    return (Diamond){ .top = U, .bottom = D, .side_y = side, .left = L, .right = R };
}

// The edge policy of the ground correction. ref: soGroundShapeOperatorGroundCliffStop::setting (0x8073ae5c, kind 2: the
// edge stops the fighter on both sides) and GroundOttotto::setting (0x8073b088, kind 3: Wait, Walk, Run, the attacks,
// Escape's neighbours): the side byte of grCollStatus +0xc is 1 or 0 (that side free) when the stick is past 0.75 to the
// right or left and 2 (neither free) otherwise. So a stick not pushed hard toward the edge the fighter is moving over
// holds it there (a roll that ends at the edge, a walk), and a dash or run with the stick past 0.75 runs off.
// Claim brawl.env.ottotto-stop.
// Both kinds first ask ftGroundConditionCheckerImpl::isConditionNoCliffStop (0x8089DB24): a fighter whose damage energy is on and moves
// faster than IC 3297 (a shield's push, a slide out of a hit) has no edge stop and slides off (the probe: Popo pushed off Final
// Destination's edge in Wait, sp_popo_nana_stray tick 318; claim brawl.env.no-cliff-stop). The other half of the test, standing on a
// moving ground area (getOnMovementGroundArea), is not modelled.
// (isConditionNoCliffStop's damage half: the energy on and faster than IC 3297)
static bool no_cliff_stop(const World *w, const Entity *e, const BrawlExt *x)
{
    if (x->correct != 2 && x->correct != 3) return false;
    const BrawlEnergy *d = &x->en[BRAWL_KE_DAMAGE];
    f32 lim = brawl_ic_basic_f((World *)w, (Entity *)e, 3297);
    return ((x->en_on >> BRAWL_KE_DAMAGE) & 1) && d->speed[0] * d->speed[0] + d->speed[1] * d->speed[1] > lim * lim;
}

static EdgePolicy ground_edge(World *w, const Entity *e, const BrawlExt *x)
{
    if (no_cliff_stop(w, e, x)) return SM_EDGE_RUN_OFF;
    if (x->correct == 2) return SM_EDGE_STOP;
    if (x->correct != 3) return SM_EDGE_RUN_OFF;
    f32 sx = x->pad.stick[0], dx = e->posture.pos.x - e->posture.pos_prev.x;
    if ((sx > 0.75F && dx >= 0.0F) || (sx < -0.75F && dx <= 0.0F)) return SM_EDGE_RUN_OFF;
    return SM_EDGE_STOP;
}

// The floor line that goes on from a line's low / high end: its link, else (getNextVirtual: a joint between two collisions, as
// Green Hill's pieces are joined to the ground while they stand, m72:a174) a floor line standing now whose other end is at the
// same point. -1 if none.
static s32 walk_next(const World *w, s32 line, bool high, Vec2 at)
{
    s32 next = env_line_link(w, line, high);
    if (next >= 0) return next;
    Stage st = world_stage_view(w);
    for (s32 l = 0; l < st.nlines; l++) {
        Vec2 q;
        if (l == line || env_line_kind(w, l) != SM_LINE_FLOOR || !env_line_end(w, l, !high, &q)) continue;
        if (sm_absf(q.x - at.x) < 0.01F && sm_absf(q.y - at.y) < 0.01F) return l;
    }
    return -1;
}

// The floor's end the fighter faces, followed past floors linked on (grCollStatus::isOttotto's getNextSameAttr walk); false when
// he isn't grounded on a floor or that end runs on into another floor (no drop there).
static bool ottotto_edge(const World *w, const Entity *e, Vec2 *edge)
{
    s32 line = e->coll.floor_line;
    if (e->situation != SM_GROUND || line < 0) return false;
    bool right = e->posture.facing > 0;
    for (int i = 0; i < 100; i++) {
        if (!env_line_end(w, line, right, edge)) return false;
        s32 next = walk_next(w, line, right, *edge);   // (a joint's line too: Green Hill's pieces, stage_greenhill_slope_run tick 474)
        if (next < 0 || next == e->coll.floor_line || env_line_kind(w, next) != SM_LINE_FLOOR) return true;
        line = next;
    }
    return false;
}

// ref: soGroundModuleImpl::isOttotto (0x807321D0) -> grCollStatus::isOttotto (0x801345E0): the floor's end on the side the fighter
// faces (the coll status's lr) is within `dist` of him and nothing floor-like follows it. The Ottoto term (requirement 0x3A,
// soGeneralTermDisideModuleImpl::checkEstablishSub case 58) asks it with 1.5. Claim brawl.env.ottotto.
bool brawl_ottotto(const World *w, const Entity *e, f32 dist)
{
    Vec2 edge;
    if (!ottotto_edge(w, e, &edge)) return false;
    f32 d = e->posture.facing > 0 ? edge.x - e->posture.pos.x : e->posture.pos.x - edge.x;
    return d <= dist;
}

// ref: ftStatusUniqProcessOttotto::initStatus (0x80898F3C): unless the fighter has no edge stop (isConditionNoCliffStop), he is
// put back from the edge (grCollStatus::getOttottoRecoveryPos(1.6), 0x801348D8): to 1.6 inside the floor's end, on the floor, when
// that end is within 1.6 (the probe: Fox's dash stopped at 86.866 on Final Destination, whose end is 86.876, and Ottoto put him at
// 85.276, misc_tech_edge_cancel tick 242)
void brawl_ottotto_recover(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Vec2 edge;
    if (no_cliff_stop(w, e, x) || !ottotto_edge(w, e, &edge)) return;
    f32 lr = e->posture.facing > 0 ? 1.0F : -1.0F, d = (edge.x - e->posture.pos.x) * lr;
    if (d > 1.6F) return;
    Vec2 p = { edge.x - 1.6F * lr, e->posture.pos.y };
    f32 fd;
    if (!env_floor_project(w, e->coll.floor_line, p, &fd, NULL, NULL)) return;
    e->posture.pos.x = p.x;
    e->posture.pos.y = p.y + fd;   // (on the line itself: the probe's 0.64 on that frame, the floor offset's 0.65 from the next)
}

// A body that slides off for want of the edge stop (the grCollStatus flag the setting clears) leaves the frame its bottom passes the floor's end:
// the probe's Popo went 0.056 past it (sp_popo_nana_stray tick 318), where the 0.1 slop of the other projections kept him on a frame more. A run
// off by the stick (R.O.B.'s get-up, Lucario's Extreme Speed at the edge) keeps the 0.1 (their traces). Claim brawl.env.run-off-slop.
f32 brawl_line_slop_run(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && no_cliff_stop(w, e, brawl_cext(e)) ? 0.001F : 0.0F;
}

// ref: ftStatusUniqProcessIce::initStatus (0x8088AE5C): Ground.modifyRhombus replaces the ground shape (the previous one too) with the ice block; a block that
// is partly in the floor it forms on is on it from that moment (the probe: Fox frozen standing on Final Destination is 0.2229 higher in the hit's own
// frame, the block's bottom on the floor line, and the hitlag that follows leaves it there). Claim brawl.freeze.shape.
void brawl_env_ice_shape(World *w, Entity *e)
{
    e->coll.diamond = rhombus(w, e);
    e->coll.diamond_prev = e->coll.diamond;
    if (!world_stage(w)) return;
    f32 bot = e->coll.diamond.bottom, d, up;
    Vec2 mid = { e->posture.pos.x, e->posture.pos.y + bot + kBody.side_y };
    s32 line = env_floor_below(w, mid, &d);
    if (line < 0 || (world_line_flags(w, world_stage(w), line, 0) & SM_SURF_PASS)) return;
    if (env_floor_project(w, line, (Vec2){ e->posture.pos.x, e->posture.pos.y + bot }, &up, NULL, NULL) && up > 0.0F && up < kBody.side_y) {
        e->posture.pos.y += up;
        e->posture.pos_prev.y = e->posture.pos.y;
    }
}

// A floor line's ends, low x first; false unless it is a floor at least 0.1 wide (getNextGroundLine's test).
static bool walk_line(const World *w, s32 line, Vec2 *a, Vec2 *b)
{
    return line >= 0 && env_line_kind(w, line) == SM_LINE_FLOOR && env_line_end(w, line, false, a) && env_line_end(w, line, true, b) &&
           b->x - a->x >= 0.1F;
}

bool brawl_floor_y_follow(const World *w, s32 line, f32 x, f32 *y)
{
    Vec2 a, b;
    for (int i = 0; i < 16 && walk_line(w, line, &a, &b); i++) {
        if (x >= a.x && x <= b.x) {
            *y = a.y + (b.y - a.y) * ((x - a.x) / (b.x - a.x));
            return true;
        }
        bool high = x > b.x;
        line = walk_next(w, line, high, high ? b : a);
    }
    return false;
}

// The ground move's walk along the floor (ref: grCollisionTest::testGround 0x8011be5c, its checkMoveLenXDown / getNextGroundLine
// loop): the frame's move on the ground is a length (the speed, turned along the floor with its length kept by
// brawl_kinetics_update) walked from the start along the floor line; at the line's end the rest goes on along the linked floor line,
// on its own slope (getNextGroundLine: the next line a floor, at least 0.1 wide). Past a floor's end with no such line the body
// leaves by the frame's flat move (the speed's x, y unchanged: the probe's Squirtle runs off Yoshi's Island's edge slope 2.683 to
// the side and no lower, sp_squirtle_s_slope_r tick 250). Only a move along the floor line it starts on is walked; any other (a root
// motion's rise, a carry) is left to the shared correction. Claim brawl.env.ground-walk.
static void ground_walk(World *w, Entity *e)
{
    s32 line = e->coll.floor_line;
    Vec2 a, b;
    if (!walk_line(w, line, &a, &b)) return;
    Vec2 d = { e->posture.pos.x - e->posture.pos_prev.x, e->posture.pos.y - e->posture.pos_prev.y };
    f32 l2 = d.x * d.x + d.y * d.y;
    if (l2 <= 1e-10F) return;
    f32 sx = b.x - a.x, sy = b.y - a.y, sl = sm_sqrtf(sx * sx + sy * sy);
    f32 full = sm_sqrtf(l2), len = full;
    // (not along the line: kinetics leave a move flat on a floor within 0.9999 of level, so up to 0.015 of the length across is taken)
    if (sm_absf(d.x * sy - d.y * sx) > 0.015F * full * sl) return;
    f32 t = (e->posture.pos_prev.x - a.x) / sx;
    if (t < -0.001F || t > 1.001F) return;
    f32 dir = d.x < 0.0F ? -1.0F : 1.0F;
    Vec2 p = { e->posture.pos_prev.x, a.y + t * sy };
    f32 off = e->posture.pos_prev.y - p.y;   // (the floor offset)
    for (int guard = 0; guard < 64; guard++) {
        f32 nx = p.x + dir * len * (sx / sl);
        Vec2 end = dir > 0.0F ? b : a;
        if (dir > 0.0F ? nx <= end.x : nx >= end.x) {
            p = (Vec2){ nx, p.y + dir * len * (sy / sl) };
            break;
        }
        f32 ex = end.x - p.x, ey = end.y - p.y;
        len -= sm_sqrtf(ex * ex + ey * ey);
        p = end;
        line = walk_next(w, line, dir > 0.0F, end);
        if (!walk_line(w, line, &a, &b)) {
            e->posture.pos.x = e->posture.pos_prev.x + dir * full;
            e->posture.pos.y = e->posture.pos_prev.y;
            return;
        }
        if (len <= 1e-5F) break;
        sx = b.x - a.x;
        sy = b.y - a.y;
        sl = sm_sqrtf(sx * sx + sy * sy);
    }
    e->posture.pos.x = p.x;
    e->posture.pos.y = p.y + off;
    // (the correction goes on from the line walked onto: a joint has no link the shared step would follow)
    if (line != e->coll.floor_line) {
        e->coll.floor_line = line;
        e->coll.floor_normal = (Vec2){ -sy / sl, sx / sl };
    }
}

void brawl_env_update(World *w, Entity *e)
{
    // the shape: last frame's final one is the sweep's start (grCollStatus::updateRhombus)
    brawl_ice_collide(w, e);
    e->coll.diamond_prev = e->coll.diamond;
    BrawlExt *x = brawl_ext(e);
    x->miss_step = 0;
    if (!x->shape_fix) e->coll.diamond = rhombus(w, e);   // (Fix: the shape ftUtil::adjustWall / adjustCeil made is held)
    x->ecb_center = (Vec2){ 0.0F, e->coll.diamond.side_y };
    x->ecb_half_w = e->coll.diamond.right - e->coll.diamond.left;
    x->ecb_h = e->coll.diamond.top - e->coll.diamond.bottom;
    BrawlCollOracle o;
    Vec2 pre = { e->posture.pos.x, e->posture.pos.y };
    if (fed(w, e, &o)) {
        // the ledge statuses set and leave situation 1 themselves; the ledge test still runs on the
        // fed result (its box from this frame's own movement)
        if (e->situation == SM_LEDGE) {
            x->st_cliff = x->cliff_hold >= 0;
            return;
        }
        x->st_cliff = 0;
        if (o.situation == 0 || o.situation == 2) {
            Situation s = o.situation == 0 ? SM_GROUND : SM_AIR;
            if (s != e->situation) brawl_set_situation(w, e, s);
        }
        if (e->situation == SM_AIR && world_stage(w) && !(x->status >= 0x80 && x->status <= 0x82)) brawl_cliff_check(w, e, pre);   // (hanging from the whip, the ledge found stays found)
        return;
    }
    if (!world_stage(w)) return;
    if (e->situation == SM_LEDGE) {
        // ref: soGroundShapeOperatorCliff (correct kind 4): the ledge's motion energy places the
        // fighter; the collision status stays on the ledge it holds (grCollisionTest::testCliff; moving
        // ledges aren't simulated)
        x->st_cliff = x->cliff_hold >= 0;
        x->coll_reset = 1;
        return;
    }
    // Off a ledge the collision status starts over (grCollStatus reset: the previous rhombus is seeded
    // as +-0.1 about the last centre), so the first sweep can't catch the ledge's own corner, which the
    // fighter left 0.004 below its floor (the probe's Cliff_Jump2 goes up past it)
    if (x->coll_reset) {
        f32 cy = e->coll.diamond_prev.side_y;
        e->coll.diamond_prev = (Diamond){ .top = cy + 0.1F, .bottom = cy - 0.1F, .side_y = cy, .left = -0.1F, .right = 0.1F };
        x->coll_reset = 0;
    }
    if (!(x->status >= 0x80 && x->status <= 0x82)) x->st_cliff = 0;   // (on the whip, the ledge found stays found)
    // ref: soGroundModuleImpl::update (0x80730EC4): the correction's operator is the correct kind's (1 Ground, 2 GroundCliffStop,
    // 3 GroundOttotto, 8 GroundCliffStopFront), not the situation's: a status whose script set the air situation after the last correction
    // without a correct kind of its own (Snake's DownBoundU, 09 00 2 on its frame 1) is put back on the floor it stands on by the next one
    // (the probe's Snake in Down: situation 2 on Down's frame 1, 0 again on frame 2; sp_snake_dsmash_c35 / c70; claim brawl.env.correct-ground-op).
    // Only a body standing on its floor line (within 0.1 of it, not rising) is taken back: no traced case has a ground kind in the air
    // further off a floor.
    if (e->situation == SM_AIR && (x->correct == 1 || x->correct == 2 || x->correct == 3 || x->correct == 8) &&
        e->kin.ch[0].y <= 0.0F && e->coll.floor_line >= 0) {
        f32 d;
        if (env_floor_project(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y + e->coll.diamond.bottom }, &d, NULL, NULL) &&
            d > -0.1F && d < 0.1F)
            brawl_set_situation(w, e, SM_GROUND);
    }
    if (e->situation == SM_GROUND) {
        // ref: soGroundModuleImpl (the ground correction the status data selects); the movement
        // statuses all run off edges
        // the air correction (kind 5, a script's 08 00 5) on the ground: a frame that doesn't move the body down into
        // the floor leaves it (the probe: Meta Knight's Shuttle Loop leaves the ground the frame its root motion's
        // y stops pushing down, tests/brawl/sp_metaknight_shuttle; claim brawl.env.correct-air)
        // correct kind 2 (JumpSquat's, Entry's, GlideLanding's) holds the fighter at a floor's end; 3 (Wait, Walk,
        // Run, the attacks) runs off it (the probe: Meta Knight's GlideLanding slide stops at Final Destination's
        // edge, tests/brawl/sp_metaknight_shuttle_air; claim brawl.env.cliff-stop)
        if (x->correct == 5 && e->kin.ch[0].y >= 0.0F) brawl_set_situation(w, e, SM_AIR);
        else if ((ground_walk(w, e), !env_ground(w, e, ground_edge(w, e, x)))) {
            brawl_set_situation(w, e, SM_AIR);
            x->miss_step = 1;   // (Ground.isMissStepR / L: off the floor's end; the 0x72 flags of the ground shape)
        }
    } else if ((x->status == 0x81 || x->status == 0x82) && brawl_char(w, e)->base.kind == 0x1F) {
        // Ivysaur on her vine (Air_Lasso_Hang, Rewind): her place is the rope's, the map does not move it (the probe's rewind ends 1.6 out from the ledge's wall,
        // where her body's side would be pushed out to 4.9; the swing does not meet the stage's underside)
    } else if (x->correct == 0 && x->status >= BRAWL_FIRST_OWN_STATUS && brawl_uniq_for(w, e)) {
        // correct kind 0, no correction: a ported fighter's own status that sets none (the Dive's cling holds Ganondorf under the
        // floor for its whole length; the probe) neither pushes the body out nor lands it. Claim brawl.env.correct-none.
    } else {
        // An airborne body whose origin is inside a floor (below the line, the body's middle above
        // it) is put back on top, still airborne: the probe's Fox, released from a throw at y -1.13,
        // is at 0.65 (the floor 0.64 plus the floor offset) on that frame and flies on. Claim
        // brawl.env.floor-pushout.
        // The body's bottom is the shape's (the position in the air).
        f32 bot = e->coll.diamond.bottom, bot0 = e->coll.diamond_prev.bottom;
        // (a position a uniq fix position set by hand, the Dive's cling, doesn't move the ground module's previous shape: the
        // correction goes from where the last one left the fighter; the probe's Falcon lands on the throw's second tick)
        Vec3 sweep_from = e->posture.pos_prev;
        bool tele = x->fix_tele;
        if (tele) e->posture.pos_prev = v3(e->posture.pos_prev.x, x->tele_from.y, e->posture.pos_prev.z);   // (the height only: the sweep stays where the fighter is)
        x->fix_tele = 0;
        Vec2 mid = { e->posture.pos.x, e->posture.pos.y + bot + kBody.side_y };
        // (only a body already inside at the frame's start: one crossing the floor this frame lands; and
        // only a solid floor: the probe's Fox full-hops up through Smashville's platform, his middle above
        // it for frames, and goes on rising, tests/brawl/stage_village)
        // On another game's stage, a floor that moved up into the body this frame (Corneria's Great Fox, Lylat Cruise's tilting ship) was
        // under the body's bottom at the frame's start where the floor was then: not inside, the body's move ran into it, and the shared
        // sweep, whose start the floor carries (sm_env.c remap_carry), lands it. Tested against the floor's new place alone the start was
        // inside, and the push-out held the body on the line in the air for good while the floor rose (the standing check, PORTING §9.2).
        // Brawl's own stages keep the probe-fitted rule.
        f32 d, up, up0;
        Vec2 prev_bot = { e->posture.pos_prev.x, e->posture.pos_prev.y + bot0 }, carry = { 0.0F, 0.0F };
        s32 line = env_floor_below(w, mid, &d);
        if (line >= 0 && !(world_line_flags(w, world_stage(w), line, 0) & SM_SURF_PASS) &&
            env_floor_project(w, line, (Vec2){ e->posture.pos.x, e->posture.pos.y + bot }, &up, NULL, NULL) &&
            up > 0.0F && up < kBody.side_y &&
            env_floor_project(w, line, prev_bot, &up0, NULL, NULL) &&
            up0 > 0.0F &&
            !(world_assets(w)->stage_game != e->game && env_floor_carry(w, line, prev_bot, &carry) && carry.y > 0.0F && up0 - carry.y <= 0.0F)) {
            e->posture.pos.y += up + 0.01F;
            e->posture.pos_prev.y = e->posture.pos.y;
        }
        Vec2 pre = { e->posture.pos.x, e->posture.pos.y };
        // ground correct kind 6 (Correct_Air_Passable, which Pass's script sets) is the air operator with
        // grCollStatus::setPassableCheck(0), so every drop-through floor is passed while it lasts (ref:
        // soGroundShapeOperatorAirPassable::setting 0x8073b658; claim brawl.pass.ignore-line)
        u32 ev = env_air(w, e, x->correct == 6 ? SM_AIR_DROP_PASS : 0);
        if (tele) e->posture.pos_prev = sweep_from;
        // the ignored line (Pass's 08 07) is let go once the body no longer reaches it where the fighter is (ref:
        // grCollisionTestRhombus::updateIgnoreLine 0x80125e44: removeIgnoreLineWithNeighbor when the rhombus
        // doesn't intersect it and its centre projects onto it)
        if (e->coll.ignore_line >= 0 && !(ev & SM_ENV_LANDED)) {
            f32 up;
            if (env_floor_project(w, e->coll.ignore_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &up, NULL, NULL) &&
                (up < e->coll.diamond.bottom || up > e->coll.diamond.top))
                e->coll.ignore_line = -1;
        }
        // a wall or a ledge corner pushes the shape out sideways by its depth and 0.01 more (ref:
        // grCollisionTester::testCollisionMoveSlatingLineMoveYLeftDown 0x8013022c; claim
        // brawl.env.wall-push)
        if ((ev & SM_ENV_HIT_WALL) && e->posture.pos.x != pre.x) e->posture.pos.x += e->posture.pos.x > pre.x ? 0.01F : -0.01F;
        if ((ev & SM_ENV_LANDED) && !x->keep_air) {
            brawl_set_situation(w, e, SM_GROUND);
            brawl_ext(e)->landed = 1;
        } else if (!(x->status >= 0x80 && x->status <= 0x82)) {
            brawl_cliff_check(w, e, pre);
        }
    }
}

// The height of a line at x (false off its ends)
static bool line_y_at(const World *w, s32 line, f32 x, f32 *y)
{
    Stage view = world_stage_view(w);
    if (line < 0 || line >= view.nlines) return false;
    for (s32 i = 0; i + 1 < view.lines[line].nverts; i++) {
        Vec2 a = stage_line_vert(&view, line, i), b = stage_line_vert(&view, line, i + 1);
        f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
        if (x < lo || x > hi || hi == lo) continue;
        *y = a.y + (b.y - a.y) * ((x - a.x) / (b.x - a.x));
        return true;
    }
    return false;
}

// ref: ftUtil::adjustWall / adjustCeil (0x8089E390 / 0x8089E634): setShapeFlag(Min_LR or Min_U), Ground.update(1), test(0) and
// getCorrectPos, then (fix) setShapeFlag(Fix): the shape made again at the new place, held from then on (until the status changes:
// brawl_cliff_status), and the map correction from `from` to where the fighter now is. soGroundShapeImpl::updateRhombusModify
// (0x80739BA4) with Min_LR: the sides at +-1, but a side whose wall the last correction touched reaches as far as the old shape
// did, 0.01 past it; with Min_U the bottom at the place and the top at 2, or as far as the old shape's top with a ceiling
// touched. (The flags' two-frame memory of a touch isn't modelled: the shape is held at once.) Claim brawl.wall.adjust-shape.
void brawl_env_adjust(World *w, Entity *e, Vec3 from, bool min_lr, bool fix)
{
    BrawlExt *x = brawl_ext(e);
    const Diamond old = e->coll.diamond;
    const u32 m = e->coll.mask_curr;
    Vec3 p = e->posture.pos;
    Diamond d = rhombus(w, e);
    if (min_lr) {
        d.left = (m & SM_COLL_RWALL) ? (from.x + old.left) - p.x - 0.01F : -1.0F;
        d.right = (m & SM_COLL_LWALL) ? 0.01F + ((from.x + old.right) - p.x) : 1.0F;
        if (d.left > -1.0F) d.left = -1.0F;
        if (d.right < 1.0F) d.right = 1.0F;
    } else {
        f32 U = (m & SM_COLL_CEIL) ? 0.01F + ((from.y + old.top) - p.y) : 2.0F, D = 0.0F;
        f32 side = brawl_char(w, e)->ecb_side + 0.5F * (U + D);
        if (sm_absf(U - D) < 1.0F) {
            U += 1.0F;
            side = 0.5F * (U + D);
        }
        if (U < 1.0F) U = 1.0F;
        if (side > U || side < D) side = 0.5F * (U + D);
        if (U - side < 0.001F || side - D < 0.001F) side = 0.5F * (U + D);
        d.top = U;
        d.bottom = D;
        d.side_y = side;
    }
    e->coll.diamond = e->coll.diamond_prev = d;
    x->ecb_center = (Vec2){ 0.0F, d.side_y };
    x->ecb_half_w = d.right - d.left;
    x->ecb_h = d.top - d.bottom;
    x->shape_fix = fix;
    if (!world_stage(w)) return;
    Vec3 keep = e->posture.pos_prev;
    s32 ceil = e->coll.ceil_line;
    e->posture.pos_prev = from;
    u32 ev = env_air(w, e, 0);
    if ((ev & SM_ENV_HIT_WALL) && e->posture.pos.x != p.x) e->posture.pos.x += e->posture.pos.x > p.x ? 0.01F : -0.01F;
    e->posture.pos_prev = keep;
    // (the test's correction of a top left on the touched ceiling: 0.01 under it, as the frame's correction leaves it; the probe's Mario
    // in Stop_Ceil, tests/brawl/wall_mario_jump)
    f32 cy;
    if (!min_lr && (m & SM_COLL_CEIL) && line_y_at(w, ceil, e->posture.pos.x, &cy) && e->posture.pos.y + d.top > cy - 0.01F)
        e->posture.pos.y = cy - 0.01F - d.top;
}

static void ground_motions(World *w, const MatchAssets *a, DataAddr d);

void brawl_ground_step(World *w)
{
    const MatchAssets *a = world_assets(w);
    brawl_gr_step(w);   // the stages whose module moves their collision by its own rules (brawl_ground.h)
    DataAddr d = a->game_words[SM_GAME_BRAWL][BRAWL_WORD_STAGE];
    if (d) ground_motions(w, a, d);
    brawl_gimmick_step(w);   // (Green Hill's pieces, Hanenbow's leaves: brawl_gimmick.h)
}

static void ground_motions(World *w, const MatchAssets *a, DataAddr d)
{
    (void)a;
    const DataArena *ar = world_data(w, SM_GAME_BRAWL);
    const u8 *p = data_ptr(ar, d);
    u32 n = be_u32(p);
    for (u32 i = 0; i < n; i++) {
        const u8 *m = p + 4 + 16 * i;
        s32 obj = (s32)be_u32(m);
        u32 period = be_u32(m + 4), phase = be_u32(m + 8);
        if (obj < 0 || obj >= w->stage.nobjects || !period) continue;
        u32 f = (u32)((w->tick + phase) % period), fp = f ? f - 1 : period - 1;
        const u8 *x = data_ptr(ar, be_u32(m + 12) + 24u * f), *xp = data_ptr(ar, be_u32(m + 12) + 24u * fp);
        StageObject *o = &w->stage.obj[obj];
        o->offset = (Vec2){ be_f32(x), be_f32(x + 4) };
        for (int k = 0; k < 4; k++) o->lin[k] = be_f32(x + 8 + 4 * k);
        o->vel = (Vec2){ be_f32(x) - be_f32(xp), be_f32(x + 4) - be_f32(xp + 4) };
    }
}
