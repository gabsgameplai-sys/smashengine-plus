// brawl_cliff.c — Brawl's ledges: the catch test, occupancy, the ledge statuses and the revival.
//
// There is no Brawl decomp; each rule was read from the function named in its `// ref:` (RSBE01 rev 2,
// BrawlFuncMap.map names, disassembled from a RAM dump) and checked against the Dolphin probe's ledge
// traces (tests/brawl/ledge_*.txt, rebirth.txt). Claims brawl.cliff.* and brawl.rebirth.*.
#include "brawl_uniq.h"
#include "brawl_cliff.h"

#include <string.h>

#include "sm_param.h"
#include "sm_player.h"
#include "sm_split.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "sm_sim.h"
#include "sm_stage.h"

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// --- the catch test ---------------------------------------------------------------------------------

// ref: soGroundModuleImpl::notifyEventChangeStatus (0x80735704): the cliff check kind is the status
// data's word 3 bits 21..23; Fighter::notifyEventChangeStatus selects hang data entry 0
// (soGroundModuleImpl::selectCliffHangData 0x80731c5c).
void brawl_cliff_status(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    u32 d3 = (status >= 0 && (u32)status < c->nactions && c->status_data) ? c->status_data[status][3] : 0;
    x->cliff_check = (u8)((d3 >> 21) & 7);
    x->cliff_sel = 0;
    x->shape_front = 0;   // soGroundShapeImpl::clearSetting: the shape flags go
    x->shape_fix = 0;
}

typedef struct Box { f32 x0, y0, x1, y1; } Box;

// ref: grCollStatus::getCliffCheckBox (0x80135950): the hang data entry's box over the anchor (the ECB's
// bottom point, which is the position), in front by `width` and behind by width * IC 3196 in the "both
// sides" mode (2), in front only in mode 0.
static Box catch_box(World *w, Entity *e, Vec2 at, int mode)
{
    const BrawlChar *c = brawl_char(w, e);
    const BrawlExt *x = brawl_cext(e);
    const f32 *d = c->cliff_box[x->cliff_sel < c->ncliff ? x->cliff_sel : 0];
    f32 offx = d[0], offy = d[1], wd = d[2], h = d[3], back = d[2] * icf(w, e, 3196);
    if (e->posture.facing < 0) offx = -offx, wd = -wd;
    else back = -back;
    f32 px = at.x + offx, py = at.y + offy;
    f32 ax = mode == 2 ? px + back : px, bx = px + wd;
    Box b = { ax < bx ? ax : bx, py < py + h ? py : py + h, ax < bx ? bx : ax, py < py + h ? py + h : py };
    return b;
}

static bool in_box(const Box *b, Vec2 p) { return p.x >= b->x0 && p.x <= b->x1 && p.y >= b->y0 && p.y <= b->y1; }

static bool seg_cross(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
{
    f32 d1x = b.x - a.x, d1y = b.y - a.y, d2x = d.x - c.x, d2y = d.y - c.y;
    f32 den = d1x * d2y - d1y * d2x;
    if (den == 0.0F) return false;
    f32 t = ((c.x - a.x) * d2y - (c.y - a.y) * d2x) / den;
    f32 u = ((c.x - a.x) * d1y - (c.y - a.y) * d1x) / den;
    return t >= 0.0F && t <= 1.0F && u >= 0.0F && u <= 1.0F;
}

// ref: grCollisionTest::checkCliffRayReach (0x80120bb0): the ledge must be in sight from the ECB's
// centre: a ray to the ledge vertex 0.5 below it (on the outer wall when there is one) that crosses
// no other line of another collision object, nor a floor, ceiling or inner wall of the ledge's own
// (the ledge's line and its outer wall aside).
static bool ray_reach(const Stage *st, Vec2 from, s32 line, bool right, Vec2 v)
{
    s32 wall = right ? st->lines[line].next : st->lines[line].prev;
    Vec2 to = { v.x, v.y - 0.5F };
    if (wall >= 0 && st->lines[wall].kind == (right ? SM_LINE_RWALL : SM_LINE_LWALL)) {
        Vec2 a = stage_line_p0(st, wall), b = stage_line_p1(st, wall);
        if (b.y != a.y) to.x = a.x + (b.x - a.x) * (to.y - a.y) / (b.y - a.y);
    } else {
        wall = -1;
    }
    for (s32 i = 0; i < st->nlines; i++) {
        if (i == line || i == wall || stage_line_absent(st, i)) continue;
        const StageLine *l = &st->lines[i];
        bool same = l->object == st->lines[line].object;
        if (same && l->kind == (right ? SM_LINE_RWALL : SM_LINE_LWALL)) continue;   // outer walls don't block
        for (s32 k = 0; k + 1 < l->nverts; k++)
            if (seg_cross(from, to, stage_line_vert(st, i, k), stage_line_vert(st, i, k + 1))) return false;
    }
    return true;
}

// The player holding `line`, or -1 (ref: grCollisionManager::checkCliffOverlap 0x80112dbc: the hang
// table's key is the whole line; fighters of the same player share it).
static s32 holder(World *w, const Entity *e, s32 line)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || !entity_peer(o, e)) continue;
        if (brawl_cext(o)->cliff_hold == line) return o->fighter.port;
    }
    return -1;
}

typedef struct Cand { s32 line; bool right; Vec2 v; f32 d2; } Cand;

static void consider(Cand *c, s32 line, bool right, Vec2 v, Vec2 at)
{
    f32 dx = v.x - at.x, dy = v.y - at.y, d2 = dx * dx + dy * dy;
    if (c->line >= 0 && !(d2 < c->d2)) return;   // ref: grCollisionTest::updateCliffInfo: the nearest
    *c = (Cand){ line, right, v, d2 };
}

// ref: soGroundShapeOperatorAir::setting (0x8073b3e0), grCollisionTest::testCliffCheck (0x80120640)
void brawl_cliff_check(World *w, Entity *e, Vec2 pre)
{
    BrawlExt *x = brawl_ext(e);
    x->st_cliff = 0;
    const BrawlChar *c = brawl_char(w, e);
    u32 kind = x->cliff_check;
    if (kind == 0 || kind > 4 || !c->ncliff || !world_stage(w)) return;
    // kinds 3 and 4 ("on drop") check only on a frame the position went down
    if ((kind == 3 || kind == 4) && !(pre.y < e->posture.pos_prev.y)) return;
    int mode = (kind == 2 || kind == 4) ? 2 : 0;
    // the stick's side (screen space): past 0.75 right 1, left 0, else 2
    f32 sx = x->pad.stick[0];
    int stk = sx > 0.75F ? 1 : sx < -0.75F ? 0 : 2;
    bool lr_right = e->posture.facing > 0;
    Box b0 = catch_box(w, e, (Vec2){ e->posture.pos_prev.x, e->posture.pos_prev.y }, mode);
    Box b1 = catch_box(w, e, pre, mode);
    Box sw = { b0.x0 < b1.x0 ? b0.x0 : b1.x0, b0.y0 < b1.y0 ? b0.y0 : b1.y0, b0.x1 > b1.x1 ? b0.x1 : b1.x1,
               b0.y1 > b1.y1 ? b0.y1 : b1.y1 };
    Stage view = world_stage_view(w);
    const Stage *st = &view;
    Cand front = { -1, false, { 0, 0 }, 0 }, back = front;
    for (s32 i = 0; i < st->nlines; i++) {
        const StageLine *l = &st->lines[i];
        if (l->kind != SM_LINE_FLOOR || stage_line_absent(st, i)) continue;
        u32 fl = stage_line_flags(st, i, 0);
        bool L = (fl & SM_SURF_LEDGE_L) != 0, R = (fl & SM_SURF_LEDGE_R) != 0;
        // a ledge whose outer neighbour is a floor or an inner wall isn't one
        if (L && l->prev >= 0 && (st->lines[l->prev].kind == SM_LINE_FLOOR || st->lines[l->prev].kind == SM_LINE_RWALL)) L = false;
        if (R && l->next >= 0 && (st->lines[l->next].kind == SM_LINE_FLOOR || st->lines[l->next].kind == SM_LINE_LWALL)) R = false;
        Vec2 vl = stage_line_p0(st, i), vr = stage_line_p1(st, i);
        bool inl = L && in_box(&sw, vl), inr = R && in_box(&sw, vr);
        // facing right, a left ledge is in front and a right one behind; facing left the reverse. A
        // back catch is off while the stick is held past 0.75 away from the ledge.
        if (lr_right) {
            if (inl) consider(&front, i, false, vl, pre);
            else if (mode == 2 && stk != 1 && inr) consider(&back, i, true, vr, pre);
        } else {
            if (inr) consider(&front, i, true, vr, pre);
            else if (mode == 2 && stk != 0 && inl) consider(&back, i, false, vl, pre);
        }
    }
    Vec2 centre = { e->posture.pos.x, e->posture.pos.y + 0.5F * x->ecb_h };
    const Cand *pick = NULL;
    if (front.line >= 0 && ray_reach(st, centre, front.line, front.right, front.v)) pick = &front;
    else if (back.line >= 0 && ray_reach(st, centre, back.line, back.right, back.v)) pick = &back;
    if (!pick) return;
    x->cliff_pos = pick->v;
    // another game's fighter on it (the shared holder query): exclusive, as for Brawl's own
    if (xg_ledge_taken(w, e, pick->line, pick->right ? -1 : 1)) return;
    s32 h = holder(w, e, pick->line);
    if (h >= 0 && h != e->fighter.port) {   // held by another player: no catch (no trumping) ...
        // ... unless it caught the ledge on this same frame and the tiebreak rule draws it for e
        // (sm_ledge_tie): it lets go into Fall, with its regrab lockout (the catch's exitStatus)
        Entity *o = NULL;
        for (s32 i = 0; i < w->nentities && !o; i++)
            if (w->entities[i].kind == SM_KIND_FIGHTER && entity_peer(&w->entities[i], e) && brawl_cext(&w->entities[i])->cliff_hold == pick->line)
                o = &w->entities[i];
        if (!o || !sm_ledge_tie(w, o, e)) return;
        brawl_change_status(w, o, BST_FALL);
    }
    x->cliff_line = (s16)pick->line;
    x->cliff_dir = pick->right ? 1 : -1;
    x->st_cliff = 1;
}

// ref: soGroundModuleImpl::isStCliff (0x80732138): setting 3 and !grCollStatus::checkCliffEntryOverlap
bool brawl_cliff_st(World *w, Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    if (!x->st_cliff || x->cliff_line < 0) return false;
    // another game's fighter took it since the check found it (st_cliff is the last ground correction's): a Zero Suit Samus let go of the
    // ledge by an Ultimate fighter's trump went on to catch it from her Fall at once, both on it (XG-LEDGE)
    if (xg_ledge_taken(w, e, x->cliff_line, x->cliff_dir > 0 ? -1 : 1)) return false;
    s32 h = holder(w, e, x->cliff_line);
    return h < 0 || h == e->fighter.port;
}

// ref: soGroundModuleImpl::entryCliff / grCollStatus::entryCliffHang (0x80135890), leaveCliff /
// leaveCliffHang (0x80135910)
void brawl_cliff_entry(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->cliff_hold = x->cliff_line;
    sm_ledge_catch_mark(w, e);   // for a same-frame catch of this ledge (the tiebreak rule)
}

void brawl_cliff_leave(World *w, Entity *e)
{
    (void)w;
    brawl_ext(e)->cliff_hold = -1;
}

// --- the ledge statuses -------------------------------------------------------------------------------

static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_on(BrawlExt *x, int n) { x->ra_bit[n / 32] |= 1u << (n % 32); }
static bool la_bit(const BrawlExt *x, int n) { return (x->la_bit[n / 32] >> (n % 32)) & 1; }
static void la_on(BrawlExt *x, int n) { x->la_bit[n / 32] |= 1u << (n % 32); }
static void la_off(BrawlExt *x, int n) { x->la_bit[n / 32] &= ~(1u << (n % 32)); }

enum { LA_BIT_CATCH_CLIFF = 2 };   // Flag_Catch_Cliff
enum { LA_BIT_DEAD_END = 0, LA_BIT_NO_DEAD = 1, LA_DEAD_REBIRTH_WAIT_FRAME = 0x2A };   // Flag_Dead_End, Flag_No_Dead, Int_Dead_Rebirth_Wait_Frame
enum { SUB_CLIFF_CATCH = 213 };

// ref: ftStatusUniqProcessCliff::isLeaveCliffStatus (0x8087b134): Cliff_Catch .. Cliff_Jump1 keep the ledge
static bool keeps_cliff(s32 next) { return next >= BST_CLIFF_CATCH && next <= BST_CLIFF_JUMP1; }

// ref: ftStatusUniqProcessCliffCatchMove::execFixPos (0x8087b4b4): the model tilts about x toward the ledge's point while the
// motion carries the fighter there: Posture.setRot(-lr * deg(atan2(ledge - pos) - atan2(-TransN.y, -TransN.z * lr)), 0, 0), kept
// 0 while the ledge is nearer in x than TransN's depth; exitStatus sets it back to 0
// The pose is made before the fix-position part, so the model wears the tilt set a tick earlier (RA-Float 0 keeps it; the probe's
// Fire Fox catch, ticks 290-292): `now` (the init) wears it at once.
static void catch_move_tilt(World *w, Entity *e, bool now)
{
    BrawlExt *x = brawl_ext(e);
    f32 dx = x->cliff_pos.x - e->posture.pos.x, dy = x->cliff_pos.y - e->posture.pos.y;
    if (!now) x->rot_x = x->ra_float[0];
    x->ra_float[0] = 0.0F;
    if (now) x->rot_x = 0.0F;
    if (!(dx * dx + dy * dy >= 1e-10F)) return;
    f32 lr = (f32)e->posture.facing;
    Vec3 tn = brawl_transn_now(w, e);   // (Motion.getTransNTranslate: the animation's own TransN at this frame)
    if (!(sm_absf(tn.z) < sm_absf(dx))) return;
    f32 a1 = brawl_atan2_fidx(dy, dx), a2 = brawl_atan2_fidx(-tn.y, -tn.z * lr);
    x->ra_float[0] = -lr * ((a1 - a2) * (360.0F / 256.0F));
    if (now) x->rot_x = x->ra_float[0];
}

// ref: ftStatusUniqProcessCliffCatchMove::initStatus (0x8087b1c0): facing the stage, the catch motion
// frozen at its frame 0, the fighter placed so that the model's reference node 301 stays where it
// was; the ledge is taken (entryCliff). The motion energy (kinetic type 20) then brings the fighter
// to the ledge plus TransN in RA-Basic 0 + 1 steps.
static void catch_move_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (!brawl_cliff_st(w, e)) return;
    s16 node = brawl_node(c, 301);
    Mat43 m[SM_MAX_BONES];
    // (the fall's lean, the 2nd animation, is gone by then: the probe's catch starts from HipN's place
    // in the fall motion alone, whatever the lean)
    s32 lean = x->motion2;
    x->motion2 = -1;
    u32 n = brawl_skel_pose_unwide(w, e, m);   // (the wide rule leaves the ledge placement to the body's own bones)
    x->motion2 = lean;
    bool have = node >= 0 && (u32)node < n;
    Vec3 p0 = have ? v3(m[node].m[3][0], m[node].m[3][1], m[node].m[3][2]) : e->posture.pos;
    e->posture.facing = x->cliff_dir > 0 ? -1 : 1;
    x->shape_front = 1;   // setShapeFlag(9): the ground shape's side toward the wall is pulled in
    brawl_change_motion(w, e, SUB_CLIFF_CATCH, 0.0F, 0.0F);
    if (have) {
        // The node overrides outlast the status (ftUtil::setXAngle's Model.setNodeRotate stays set until a uniq process
        // drops it a frame later: x->xangle_on 2), so the catch motion's frame 0 is posed with them like the fall it
        // leaves: Fire Fox's end keeps its aim on XRotN, which moves node 301 by 3.6 in y (ledge_recov_fox_firefox)
        Vec3 keep = e->posture.pos;
        e->posture.pos = v3(0.0F, 0.0F, 0.0F);
        n = brawl_skel_pose_unwide(w, e, m);
        e->posture.pos = keep;
        if ((u32)node < n) {
            e->posture.pos.x = p0.x - m[node].m[3][0];
            e->posture.pos.y = p0.y - m[node].m[3][1];
        }
    }
    catch_move_tilt(w, e, true);
    brawl_cliff_entry(w, e);
}

static void rebirth_init(World *w, Entity *e);
static void rebirth_exec(World *w, Entity *e);

static const f32 kVineReach = 60.45F;   // (Ivysaur's Vine Whip: the probe's catches end at 59.87 / 60.25 from the ledge, its failures at 60.68 and more)
static bool lasso_init(World *w, Entity *e, s32 status);
static bool lasso_exec(World *w, Entity *e, s32 status);
static bool lasso_exit(World *w, Entity *e, s32 status, s32 next);

bool brawl_cliff_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status >= BST_LASSO_REACH && status <= BST_LASSO_FAILURE) return lasso_init(w, e, status);
    if (status == BST_REBIRTH) {
        rebirth_init(w, e);
        return true;
    }
    if (status == BST_CLIFF_CATCH_MOVE) {
        catch_move_init(w, e);
        return true;
    }
    if (status < BST_CLIFF_CATCH || status > BST_CLIFF_JUMP3) return false;
    // ref: ftStatusUniqProcessCliff::initStatus (0x8087a638)
    if (!brawl_cliff_st(w, e)) return true;
    if (status == BST_CLIFF_WAIT) {
        // the hang time (IC 23048 below IC 3193 percent, else IC 23049) and the ledge's timed
        // intangibility (IC 23051; soCollisionHitModuleImpl::setXluFrameGlobal)
        x->ra_int[0] = brawl_ic_basic_i(w, e, e->fighter.percent < icf(w, e, 3193) ? 23048 : 23049);
        e->hit.body.intangible = brawl_ic_basic_i(w, e, 23051);
        // rule.ledge.regrab_limit (research/rules/knobs.md): past `limit` catches in one airtime a catch gives no intangibility (Project
        // M's "Ledge Invincibility Is Zero after 5 Ledge Grabs"); the count restarts on the ground and on a hit (brawl_rule_cliff_reset)
        s32 limit = brawl_rule_i(w, SM_P_RULE_LEDGE_REGRAB_LIMIT, -1);
        if (limit >= 0) {
            if (x->rule_cliff_catches < 255) x->rule_cliff_catches++;
            if (x->rule_cliff_catches > limit) e->hit.body.intangible = 0;
        }
        e->hit.body.timed = 2;
        // the whole-body state change runs common script 0 (the white flash; probe: reqCommon 0 from notifyEventChangeCollisionHit on the catch)
        brawl_gfx_common_flash(w, e, 0);
    } else if (status == BST_CLIFF_CATCH) {
        Vec3 t = brawl_transn_now(w, e);
        e->posture.pos.x = x->cliff_pos.x + t.z * (f32)e->posture.facing;
        e->posture.pos.y = x->cliff_pos.y + t.y;
    }
    if (status != BST_CLIFF_JUMP2) la_on(x, LA_BIT_CATCH_CLIFF);
    if (status >= BST_CLIFF_CATCH && status <= BST_CLIFF_JUMP1) x->shape_front = 1;
    return true;
}

// ref: ftStatusUniqProcessCliff::execStatus (0x8087a924), Cliff_Wait only: the stick's options (RA-Bit 19:
// it has been neutral since the catch; 20 a flick up: jump; 16 up or forward: climb; 17 back or down:
// drop) and the hang timer (RA-Bit 18: Damage_Fall)
bool brawl_cliff_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status >= BST_LASSO_REACH && status <= BST_LASSO_FAILURE) return lasso_exec(w, e, status);
    if (status == BST_REBIRTH) {
        rebirth_exec(w, e);
        return true;
    }
    if (status == BST_CLIFF_CATCH_MOVE) {   // ref: ftStatusUniqProcessCliffCatchMove::execStatus 0x8087b498
        x->ra_int[0]--;
        return true;
    }
    if (status < BST_CLIFF_CATCH || status > BST_CLIFF_JUMP3) return false;
    if (status != BST_CLIFF_WAIT) return true;
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1], dz = icf(w, e, 3194), up = icf(w, e, 3138);
    if (sm_absf(sx) < dz && sm_absf(sy) < dz) {
        ra_on(x, 19);
    } else if (sy >= up && (s32)x->pad.flick[1] < brawl_ic_basic_i(w, e, 23035)) {
        if (ra_bit(x, 19)) ra_on(x, 20);
    } else if (ra_bit(x, 19)) {
        f32 dir = brawl_ic_basic_f(w, e, 1021);   // atan2(y, |x|)
        f32 a = icf(w, e, 3195);
        if (dir > a) {
            if (sy >= up) ra_on(x, 16);
        } else if (dir > -a && sx * (f32)e->posture.facing >= 0.0F) {
            ra_on(x, 16);
        } else {
            ra_on(x, 17);
        }
    }
    if (x->ra_int[0] > 0) x->ra_int[0]--;
    if (x->ra_int[0] <= 0) ra_on(x, 18);
    return true;
}

// ref: ftStatusUniqProcessCliff::execFixPos (0x8087ac7c): out of Cliff_Catch, Attack, Climb, Escape or
// Jump1, once the motion's TransN has come up to the ledge (both components >= -0.03) the fighter is
// on the ground: root motion on the floor (motion energy mode 2), the ledge released, RA-Bit 21.
bool brawl_cliff_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == BST_LASSO_REACH) {   // one frame, two for a far ledge (the probe's wire and whip scenarios): Hang follows as the next frame starts
        if (brawl_char(w, e)->base.kind == 0x19 && x->la_int[70] > 1000 && brawl_owner_article(w, e, 2) && x->ra_int[8] + 1 == brawl_art(brawl_owner_article(w, e, 2))->la_int[0]) brawl_olimar_tether(w, e, BST_LASSO_HANG);   // (a Chain that falls short: the Pikmin go on to 48 after as many ticks as it carries Pikmin (10 of length a tick), event 2109, the status stays)
        // (Ivysaur's vine grows until it reaches the ledge from where she is now: brawl_ivysaur_reach_done)
        const bool ivy = brawl_char(w, e)->base.kind == 0x1F && brawl_cliff_st(w, e);
        const s32 n = ++x->ra_int[8];
        if (ivy ? brawl_ivysaur_reach_done(n, (e->posture.pos.x - x->cliff_pos.x) * (x->cliff_dir > 0 ? 1.0F : -1.0F), e->posture.pos.y - x->cliff_pos.y)
                : n >= (x->la_int[70] > 0 ? x->la_int[70] : x->ra_float[7] > 44.0F ? 2 : 1)) {
            x->pending_status = BST_LASSO_HANG;
            // Ivysaur's Vine Whip reaches 60 (+0.45) from where she is when it ends; farther away it falls short (Air_Lasso_Failure)
            // the Clawshot's chain ran out before it reached the ledge (wnLassoStatusUniqProcessReach::execFixPos: event 2109 at the last node)
            if (brawl_claw_reach_fails(brawl_char(w, e)->base.kind, x->la_int[70])) x->pending_status = BST_LASSO_FAILURE;
            if (ivy) {
                f32 dx = e->posture.pos.x - x->cliff_pos.x, dy = e->posture.pos.y - x->cliff_pos.y;
                if (sm_sqrtf(dx * dx + dy * dy) >= kVineReach) x->pending_status = BST_LASSO_FAILURE;
            }
        }
        return true;
    }
    if (status == BST_LASSO_REWIND && brawl_char(w, e)->base.kind == 0x1F && x->ra_int[8] >= x->la_int[71] + 1) x->pending_status = BST_CLIFF_WAIT;   // (N + 1 ticks on a rope of N nodes)
    // Olimar's Rewind lasts as many ticks as the rope has links (3 or 4); Cliff_Wait starts with him 2.58 out from the ledge's point and 4.78 below it
    if (status == BST_LASSO_REWIND && brawl_char(w, e)->base.kind == 0x19 && x->ra_int[8] >= (x->la_int[71] >= 4 ? 4 : 3)) {
        x->pending_status = BST_CLIFF_WAIT;
        e->posture.pos = v3(x->cliff_pos.x + (x->cliff_dir > 0 ? 1.0F : -1.0F) * 2.58F, x->cliff_pos.y - 4.78F, 0.0F);
        brawl_olimar_tether(w, e, BST_CLIFF_WAIT);
    }
    if (status >= BST_LASSO_HANG && status <= BST_LASSO_FAILURE) return true;
    if (status == BST_CLIFF_CATCH_MOVE) {
        catch_move_tilt(w, e, false);
        return true;
    }
    if (status < BST_CLIFF_CATCH || status > BST_CLIFF_JUMP3) return false;
    if (status == BST_CLIFF_WAIT || status > BST_CLIFF_JUMP1) return true;
    // rule.ledge.occupancy (research/rules/knobs.md; Project M's ledge possession): a getup already on the stage keeps the ledge taken
    // (holder: no one else catches it) until half its motion has played. Only the rule leaves a grounded getup holding the ledge.
    if (status != BST_CLIFF_CATCH && x->cliff_hold >= 0 && e->situation == SM_GROUND && x->frame >= 0.5F * x->end &&
        brawl_rule_i(w, SM_P_RULE_LEDGE_OCCUPANCY, 0) == 1)
        brawl_cliff_leave(w, e);
    BrawlEnergy *en = &x->en[BRAWL_KE_MOTION];
    if (!x->st_cliff || en->mode != 11) return true;
    Vec3 t = brawl_transn_now(w, e);
    if (!(t.z >= -0.03F && t.y >= -0.03F)) return true;
    en->mode = 2;
    x->shape_front = 0;
    brawl_set_situation(w, e, SM_GROUND);
    e->coll.floor_line = x->cliff_hold;
    if (brawl_rule_i(w, SM_P_RULE_LEDGE_OCCUPANCY, 0) != 1 || x->frame >= 0.5F * x->end) brawl_cliff_leave(w, e);   // (the rule: above)
    x->st_cliff = 0;
    ra_on(x, 21);
    return true;
}

bool brawl_cliff_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (status >= BST_LASSO_REACH && status <= BST_LASSO_FAILURE) return lasso_exit(w, e, status, next);
    if (status == BST_DEAD) {
        // ref: ftStatusUniqProcessDead::exitStatus (0x8087dab4): the revival wait (IC 23098, the top KOs' own) and LA-Bit 0;
        // Fighter::onDeadEnd -> ftManager::setDead starts the revival operator with it
        x->la_int[LA_DEAD_REBIRTH_WAIT_FRAME] = brawl_dead_rebirth_wait(w, e);   // (the top KOs' own: IC 43026's, 43027's)
        la_on(x, LA_BIT_DEAD_END);
        x->revive_wait = (s16)x->la_int[LA_DEAD_REBIRTH_WAIT_FRAME];
        // a Trainer's Pokemon: the next one is sent out after the wait (the probe: the player's record is gone 114 ticks after the death, 61 of them the plain wait and the descent the rest;
        // divergence brawl.pokemon.trainer for the Trainer's own part)
        if (x->poke_on && brawl_can_swap(w, e)) x->revive_wait += 53;
        x->revive_state = 1;
        return true;
    }
    if (status == BST_REBIRTH) {
        // ref: ftStatusUniqProcessRebirth::exitStatus (0x8087ebac): the invincibility after the platform
        // (IC 23102), the KO check back on
        la_off(x, LA_BIT_NO_DEAD);
        x->ko_counted = 0;   // back in play: the next KO counts
        e->hit.body.invincible = brawl_ic_basic_i(w, e, 23102);
        e->hit.body.timed = e->hit.body.intangible > 0 ? 2 : 1;
        brawl_gfx_common_flash(w, e, 1);   // (the hit module's change to invincible runs common script 1: probe, every respawn, notifyEventChangeCollisionHit)
        return true;
    }
    if (status == BST_CLIFF_CATCH_MOVE) {   // ref: ftStatusUniqProcessCliffCatchMove::exitStatus 0x8087b6b4
        x->rot_x = 0.0F;
        if (!keeps_cliff(next)) {
            brawl_cliff_leave(w, e);
            x->la_int[BRAWL_LA_CLIFF_NO_CATCH_FRAME] = brawl_ic_basic_i(w, e, 23050);
        }
        return true;
    }
    if (status < BST_CLIFF_CATCH || status > BST_CLIFF_JUMP3) return false;
    // ref: ftStatusUniqProcessCliff::exitStatus (0x8087b018): the regrab lockout (IC 23050) when the
    // status had the catch flag
    if (la_bit(x, LA_BIT_CATCH_CLIFF)) x->la_int[BRAWL_LA_CLIFF_NO_CATCH_FRAME] = brawl_ic_basic_i(w, e, 23050);
    la_off(x, LA_BIT_CATCH_CLIFF);
    if (!keeps_cliff(next)) brawl_cliff_leave(w, e);
    return true;
}

// --- the air tether: Air_Lasso_Reach / Hang / Rewind / Failure (0x80..0x83) -----------------------------------------------------
// Zero Suit Samus's Plasma Whip and Plasma Wire, used near a ledge, end their motion in these statuses (the move's script asks
// requirement 0x271A, a ledge in the large hang box the move selects: brawl_psa.c 08 02): Reach (one frame, facing the ledge), Hang
// (she dangles from the whip, the ledge taken), Rewind (the whip pulls her up), then Cliff_Wait. The game hangs her on a Havok rope
// whose swing isn't readable (as for the other tethers, divergence brawl.tether.hook-model): here she swings from where she was along
// an arc to straight below the ledge, the depth and the pace fitted to the probe's six ledge scenarios (claim brawl.zss.hang,
// divergence brawl.zss.hang-swing).
// ref: ftStatusUniqProcessAirLassoReach::initStatus (0x8089544C), ::execFixPos (0x80895574), AirLassoHang::initStatus (0x80894C00),
// ::execStatus (0x80894CB4), ::exitStatus (0x80894F8C), AirLassoRewind::initStatus (0x808950F8), ::exitStatus (0x8089529C)

// the depth she hangs at below the ledge by how far she was from it when the whip took (the probe's wire and whip scenarios)
static f32 lasso_depth(f32 dist)
{
    static const f32 kD[5][2] = { { 26.8F, 34.62F }, { 33.6F, 39.62F }, { 40.5F, 44.62F }, { 47.7F, 54.62F }, { 54.9F, 59.62F } };
    if (dist <= kD[0][0]) return kD[0][1];
    for (int i = 1; i < 5; i++)
        if (dist <= kD[i][0]) return kD[i - 1][1] + (kD[i][1] - kD[i - 1][1]) * (dist - kD[i - 1][0]) / (kD[i][0] - kD[i - 1][0]);
    return kD[4][1];
}

// Samus's Grapple Beam as the air tether (Z-air near a ledge, article 7 in actions 7 / 5 / 6): the beam grows a node a frame out of her cannon to
// the ledge, so Reach lasts more frames the farther she is (1 to 6 for 26 to 50 units: the probe's six presses under Final Destination's right
// ledge, tests/brawl/tether_samus_zair_ledge*); she hangs at a depth below the ledge the chain's whole nodes make (2 a node, 23.63 at the hang below
// the ledge), and Rewind takes one frame of 2 units for each of them
static s32 samus_reach_frames(f32 dist)
{
    return dist < 27.3F ? 1 : dist < 30.65F ? 2 : dist < 35.9F ? 3 : dist < 41.65F ? 4 : dist < 47.0F ? 5 : 6;
}
static s32 samus_rewind_frames(s32 reach)
{
    static const s32 kT[6] = { 4, 6, 9, 12, 15, 19 };
    return kT[(reach < 1 ? 1 : reach > 6 ? 6 : reach) - 1];
}

static bool lasso_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // ftStatusUniqProcessAirLasso::initStatus (0x80894AD0), every one of them: RA-Basic 1 is the hang time (a status change clears it)
    x->ra_int[1] = brawl_char(w, e)->lasso_time;
    if (brawl_char(w, e)->base.kind == 0x19 && status <= BST_LASSO_HANG) brawl_olimar_tether(w, e, status);
    // her whip takes the status the tether is in (Set Remote Article SubAction RA-Basic 0 / 1 in the actions' scripts: the probe's whip is in
    // action 7 in Reach, 5 in Hang, 6 in Rewind, with no motion of its own)
    // (Ivysaur's Vine Whip, article 2, the same: its Failure is the vine's status 8, which runs on to the end of the status)
    s32 kind = brawl_char(w, e)->base.kind;
    bool clawshot = brawl_claw_tether(kind);
    if (status >= BST_LASSO_REACH && (status <= BST_LASSO_REWIND || (status == BST_LASSO_FAILURE && (kind == 0x1F || clawshot)))) {
        // (Samus's Grapple Beam is her article 7, the Clawshot Link's 3 and Toon Link's 4: the RA-Basic 0 their Air_Lasso scripts set)
        Entity *wh = brawl_owner_article(w, e, kind == 0x03 ? 7 : kind == 0x02 ? 3 : kind == 0x29 ? 4 : 2);
        if (wh) {
            if (status == BST_LASSO_REACH && brawl_char(w, e)->base.kind != 0x03 && !clawshot) brawl_art_change_motion(w, wh, -1);
            // (the Clawshot's chain motion starts over from its first frame and stops at its last: the probe's Toon Link hook 0 then 1)
            if (status == BST_LASSO_REACH && clawshot) brawl_art(wh)->frame = 0.0F;
            brawl_art_change_status(w, wh, status == BST_LASSO_REACH ? 7 : status == BST_LASSO_HANG ? 5 : status == BST_LASSO_REWIND ? 6 : 8);
        }
    }
    switch (status) {
    case BST_LASSO_REACH: {   // facing the ledge; the whip's reach takes a second frame when the ledge is over about 44 away
        if (brawl_cliff_st(w, e)) e->posture.facing = x->cliff_dir > 0 ? -1 : 1;
        f32 dx = e->posture.pos.x - x->cliff_pos.x, dy = e->posture.pos.y - x->cliff_pos.y;
        x->ra_float[7] = sm_sqrtf(dx * dx + dy * dy);
        x->ra_int[8] = 0;
        x->la_int[70] = clawshot ? brawl_claw_reach_ticks(kind, (Vec2){ e->posture.pos.x, e->posture.pos.y }, x->cliff_pos) :
                        brawl_char(w, e)->base.kind == 0x03 ? samus_reach_frames(x->ra_float[7]) : brawl_char(w, e)->base.kind == 0x0E ? 4 : brawl_char(w, e)->base.kind == 0x1F ? 10 :
                        brawl_char(w, e)->base.kind == 0x19 ? brawl_olimar_reach_ticks((Vec2){ e->posture.pos.x, e->posture.pos.y }, x->cliff_pos, brawl_owner_article(w, e, 2) ? brawl_art(brawl_owner_article(w, e, 2))->la_int[0] : 3) : 0;
        if (brawl_char(w, e)->base.kind == 0x19) x->la_int[71] = brawl_olimar_rope_links((Vec2){ e->posture.pos.x, e->posture.pos.y }, x->cliff_pos);   // (Samus's Reach lasts by the distance; Sheik's Chain 4 ticks at every distance the probe tried, 47 to 65)
        return true;
    }
    case BST_LASSO_HANG: {
        if (brawl_cliff_st(w, e)) brawl_cliff_entry(w, e);
        if (clawshot) x->la_int[71] = brawl_claw_nodes(kind, (Vec2){ e->posture.pos.x, e->posture.pos.y }, x->cliff_pos);   // (the chain's nodes: its length)
        if (kind == 0x1F) {   // (Ivysaur's vine: its nodes of 14 by her distance now)
            f32 vx = e->posture.pos.x - x->cliff_pos.x, vy = e->posture.pos.y - x->cliff_pos.y;
            x->la_int[71] = brawl_ivysaur_nodes(sm_sqrtf(vx * vx + vy * vy));
        }
        // no energy moves her: the rope does (the probe's flags: only the ground movement's); Olimar's go on for the first tick (lasso_exec)
        if (brawl_char(w, e)->base.kind != 0x19) x->en_on = 1u << BRAWL_KE_GROUND_MOVEMENT;
        // the swing's start (her place now) and its depth below the ledge
        Vec2 l = x->cliff_pos;
        f32 dx = e->posture.pos.x - l.x, dy = e->posture.pos.y - l.y;
        x->ra_float[5] = e->posture.pos.x;
        x->ra_float[6] = e->posture.pos.y;
        x->ra_float[7] = brawl_char(w, e)->base.kind == 0x03 ? 23.63F + 2.0F * (f32)samus_rewind_frames(x->la_int[70]) :
                         brawl_char(w, e)->base.kind == 0x0E ? 50.81F : lasso_depth(sm_sqrtf(dx * dx + dy * dy));   // (Sheik's Chain: the probe, 50.81 below the ledge's point (49.8 below the stage's top, -50.09) at rest whatever the throw)
        x->ra_int[8] = 0;
        return true;
    }
    case BST_LASSO_REWIND:
        x->ra_int[8] = 0;
        return true;
    default:
        return true;
    }
}

static bool lasso_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    Vec2 l = x->cliff_pos;
    f32 out = x->cliff_dir > 0 ? 1.0F : -1.0F;   // the ledge's outer side
    if (status == BST_LASSO_HANG && brawl_char(w, e)->base.kind == 0x1F) {
        // Ivysaur's rope swing, from the probe's template (brawl_ft_ivylasso.c): relative to the ledge, x outward
        s32 t = ++x->ra_int[8];   // (the first tick of the status is the place it began at; its first step is the template's second place)
        Vec3 r = brawl_ivysaur_swing(x->la_int[71], t, (x->ra_float[5] - l.x) * out, x->ra_float[6] - l.y);
        e->posture.pos = v3(l.x + out * r.x, l.y + r.y, r.z);
        return true;
    }
    if (status == BST_LASSO_HANG && brawl_char(w, e)->base.kind == 0x19) {
        // Olimar's Chain: the first tick of the status is one more step of the fall (the Reach's energies), then the rope takes him: the probe's swings
        // (brawl_ft_olilasso.c), relative to the ledge, x outward
        // (the status is entered in the fix-position part of the last Reach tick after its energies moved him: its first full tick is the rope's first)
        s32 t = x->ra_int[8]++;
        x->en_on = 1u << BRAWL_KE_GROUND_MOVEMENT;
        if (t == 0) {
            x->ra_float[5] = (e->posture.pos.x - l.x) * out;
            x->ra_float[6] = e->posture.pos.y - l.y;
        }
        Vec3 r = brawl_olimar_swing(x->la_int[71], t + 1, x->ra_float[5], x->ra_float[6]);
        e->posture.pos = v3(l.x + out * r.x, l.y + r.y, out * r.z);   // (the depth wobble mirrors with the ledge: the probe's left ledge)
        return true;
    }
    if ((status == BST_LASSO_HANG || status == BST_LASSO_REWIND) && brawl_claw_tether(brawl_char(w, e)->base.kind)) {
        // the Clawshot (brawl_ft_linklasso.c): the swing to the rest place, then Rewind climbs the chain and Cliff_Wait starts at its own place
        // (the status begins in the fix-position part of the tick before: its first full tick here is the game's second)
        s32 kind = brawl_char(w, e)->base.kind, t = ++x->ra_int[8];
        Vec3 r;
        if (status == BST_LASSO_HANG) {
            r = brawl_claw_hang(kind, x->la_int[71], t);
        } else {
            bool done;
            r = brawl_claw_rewind(kind, x->la_int[71], t, &done);
            if (done) {
                e->posture.pos = v3(l.x + out * r.x, l.y + r.y, 0.0F);
                brawl_change_status(w, e, BST_CLIFF_WAIT);
                return true;
            }
        }
        e->posture.pos = v3(l.x + out * r.x, l.y + r.y, out * r.z);
        return true;
    }
    if (status == BST_LASSO_HANG) {
        s32 t = x->ra_int[8]++;
        if (t == 0) {   // (the first frame is one more step of the fall she was in)
            e->posture.pos.x += 0.62F * out;
            e->posture.pos.y -= 1.43F;
            return true;
        }
        // the arc: her angle below the ledge's level goes to 86 degrees and the rope to its depth, fast at first and settled by 48 frames
        f32 r0x = (x->ra_float[5] - l.x) * out, r0y = x->ra_float[6] - l.y;
        f32 a0 = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(r0y, r0x));
        bool shk = brawl_char(w, e)->base.kind == 0x0E;
        f32 a1 = shk ? -1.5387F : -1.5013F;   // (Sheik's Chain hangs a little in from straight below, and swings in quicker: the probe)
        f32 r0 = sm_sqrtf(r0x * r0x + r0y * r0y), r1 = x->ra_float[7];
        f32 u = (f32)t / (shk ? 40.0F : 48.0F);
        if (u > 1.0F) u = 1.0F;
        f32 v = 1.0F - u;
        f32 s = 1.0F - v * sm_sqrtf(v);
        f32 a = a0 + (a1 - a0) * s, r = r0 + (r1 - r0) * s;
        f32 sa, ca;
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(a), &sa, &ca);
        e->posture.pos.x = l.x + out * r * ca;
        e->posture.pos.y = l.y + r * sa;
        return true;
    }
    if (status == BST_LASSO_REWIND && brawl_char(w, e)->base.kind == 0x1F) {
        // Ivysaur's: two more ticks of the swing, up the rope a node a tick, then Cliff_Wait starts 1.626 out from the ledge point and 10.46 below it (the probe)
        s32 t = ++x->ra_int[8];   // (step N + 1 puts her where Cliff_Wait begins; the status follows in this tick's fix-position part, brawl_cliff_fixpos)
        Vec3 r = brawl_ivysaur_rewind(x->la_int[71], t);
        e->posture.pos = v3(l.x + out * r.x, l.y + r.y, r.z);
        return true;
    }
    if (status == BST_LASSO_REWIND && brawl_char(w, e)->base.kind == 0x19) {
        // Olimar's: two ticks at rest, then up the rope 10 a tick (the chain's nodes), and Cliff_Wait starts 2.58 out and 4.78 below the ledge's point after as many
        // ticks as the rope has links (3 or 4: the probe)
        s32 k = ++x->ra_int[8];   // (the first full tick of the status is the second of the game's)
        s32 n = x->la_int[71] >= 4 ? 4 : 3;
        Vec2 rest = brawl_olimar_rest(n);
        if (k >= 2 && k < n) e->posture.pos = v3(l.x + out * rest.x, l.y + rest.y + 10.0F * (f32)(k - 1), 0.0F);
        return true;
    }
    if (status == BST_LASSO_REWIND) {
        // up the rope five a frame for its last two frames, then the hang below the ledge (Cliff_Wait: the probe's place)
        s32 t = ++x->ra_int[8];
        if (brawl_char(w, e)->base.kind == 0x03) {   // Samus: up the beam 2 a frame, then the hang below the ledge (the probe's place)
            if (t < samus_rewind_frames(x->la_int[70])) e->posture.pos.y += 2.0F;
            else {
                e->posture.pos = v3(l.x + out * 1.06F, l.y - 23.63F, e->posture.pos.z);
                brawl_change_status(w, e, BST_CLIFF_WAIT);
            }
            return true;
        }
        if (brawl_char(w, e)->base.kind == 0x0E) {   // Sheik's Chain: two ticks of Rewind, then Cliff_Wait starts 24.81 below the ledge's point and 1.45 in from it (the probe's catch)
            if (t >= 2) {
                e->posture.pos = v3(l.x - out * 1.45F, l.y - 24.81F, e->posture.pos.z);
                brawl_change_status(w, e, BST_CLIFF_WAIT);
            }
            return true;
        }
        if (t == 2 || t == 3) e->posture.pos.y += 5.0F;
        if (t >= 4) {
            e->posture.pos = v3(l.x + out * 1.06F, l.y - 23.94F, e->posture.pos.z);
            brawl_change_status(w, e, BST_CLIFF_WAIT);
        }
        return true;
    }
    return true;
}

static bool lasso_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (brawl_char(w, e)->base.kind == 0x19 && status <= BST_LASSO_REWIND && next != BST_CLIFF_WAIT && (next < BST_LASSO_REACH || next > BST_LASSO_REWIND))
        brawl_olimar_tether_cut(w, e);
    // ref: AirLassoHang::exitStatus / Rewind: out of the rope the ledge is let go (Rewind into Cliff_Wait keeps it)
    if ((status == BST_LASSO_HANG && next != BST_LASSO_REWIND) || (status == BST_LASSO_REWIND && next != BST_CLIFF_WAIT)) brawl_cliff_leave(w, e);
    // Sheik's Chain goes with the tether (the probe: the line is gone on the tick Cliff_Wait starts, and when a hit or a jump ends the hang; it used to stay in the air
    // at the ledge for ever; claim brawl.sheik.chain-life)
    if (brawl_char(w, e)->base.kind == 0x0E && (next < BST_LASSO_REACH || next > BST_LASSO_FAILURE)) brawl_art_remove_index(w, e, 2);
    return true;
}

// --- the revival --------------------------------------------------------------------------------------
// Dead -> Standby -> Rebirth (the platform) -> Fall. There is no stock count here: the core's stock rules
// (sim_rules_enable) take a fighter with none left out of the match; any other is revived, as the game
// revives a fighter with stocks left (ref: ftManager::setDead 0x80816018, mlFtEvent::notifyEventDead).


// ref: stLoaderPlayer::entryEntityRebirth (0x809481f8) and stPositions::getPlayerReStartPos: the stage's
// restart point (Rebirth<k>N), shifted by 16 * {0, 1, -1, 2}[fighters already reviving] on a stage whose
// restart points coincide (isReStartSamePoint), facing the camera's centre.
static Vec2 rebirth_point(World *w, Entity *e, s32 *facing)
{
    const Stage *st = world_stage(w);
    Vec2 p = { 0.0F, 0.0F };
    bool any = false, same = true;
    Vec2 first = { 0.0F, 0.0F };
    for (s32 i = 0; st && i < st->npoints; i++) {
        const StagePoint *sp = &st->points[i];
        if (sp->kind != SM_POINT_RESPAWN) continue;
        Vec2 q = { sp->pos.x, sp->pos.y };
        if (!any) first = q, p = q;
        else if (q.x != first.x || q.y != first.y) same = false;
        if (sp->index == e->fighter.port) p = q;
        any = true;
    }
    if (any && same) {
        static const f32 kShift[4] = { 0.0F, 1.0F, -1.0F, 2.0F };
        s32 n = 0;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *o = &w->entities[i];
            if (o != e && o->kind == SM_KIND_FIGHTER && o->game == e->game && o->fighter.port != e->fighter.port && brawl_cext(o)->status == BST_REBIRTH) n++;   // (the climbers are one owner)
        }
        p.x += 16.0F * kShift[n & 3];
    }
    p = split_revival_point(w, e, p);   // (a split match: inside the body's own half, research/crossgame.md §18.14)
    f32 mid = st ? 0.5F * (st->camera.left + st->camera.right) : 0.0F;
    *facing = p.x <= mid ? 1 : -1;
    return p;
}

// ref: Fighter::onStart (0x80837480), which ftManager::startFighter runs for a rebirth too: the fighters' own long-term work variables (LA-Basic 57 and up,
// LA-Float 5 and up, LA-Bit 56 and up: a stored Charge Shot or Giant Punch charge, Wario's bike timer, ...) start from zero again. What they held
// before the KO does not come back with the fighter; the common ones below those numbers (jumps, the regrab lockout, the shield) are set where
// they are used. Their effects end by the fighter's own processUpdate (BrawlUniq.update) reading the cleared variable. Claim brawl.fx.ko-reset
static void onstart_reset_work(BrawlExt *x)
{
    for (int i = 57; i < SM_ARRAY_COUNT(x->la_int); i++) x->la_int[i] = 0;
    for (int i = 5; i < SM_ARRAY_COUNT(x->la_float); i++) x->la_float[i] = 0.0F;
    x->la_bit[1] &= 0x00FFFFFFu;
    for (int i = 2; i < SM_ARRAY_COUNT(x->la_bit); i++) x->la_bit[i] = 0;
    x->nattr_ov = 0;   // P+Ex attribute range edits belong to the fighter, not the rebirth
    x->power_mul = 1.0F;
    brawl_poke_start(x);   // (a Pokemon's stamina comes back into its LA-Floats, brawl_ft_poke.c)
}

// ref: stOperatorFighterRebirth::processBegin (0x8094ffa4), once per game frame: the wait counts down
// to 0, then the next frame the fighter enters (ftManager::startFighter's rebirth path: start damage,
// jumps, the Rebirth status at the restart point)
bool brawl_rebirth_tick(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->status != BST_STANDBY || !x->revive_state) return false;
    if (x->revive_state == 1) {
        if (x->revive_wait > 0) x->revive_wait--;
        if (x->revive_wait == 0) x->revive_state = 2;
        if (x->poke_on && x->revive_wait == 52 && brawl_can_swap(w, e)) {   // the plain wait is over: the Trainer's ball comes down to the restart point (the platform's descent, 53 ticks to the next Pokemon)
            s32 rf;
            Vec2 rp = rebirth_point(w, e, &rf);
            brawl_pkball_make(w, e, e->fighter.port, 2, v3(rp.x, rp.y, 0.0F), 0);
            brawl_poke_trainer_event(w, e, 1, 0, &rp);   // (his Miss begins with the ball)
        }
        return false;
    }
    x->revive_state = 0;
    Entity *orig = e;
    if (x->poke_on) {   // (the KO's end: ftPokemonStaminaModule::incStaminaDead, brawl_ft_poke.c: the KO'd Pokemon's, whoever comes out)
        brawl_poke_dead(e);
        Entity *next = brawl_ko_handover(w, e);
        if (next) {
            e = next;
            x = brawl_ext(e);
            x->ko_counted = 1;
        }
    }
    s32 facing;
    Vec2 p = rebirth_point(w, e, &facing);
    // The Ice Climbers come down side by side on the platform, Popo 3 ahead of its middle and Nana 3 behind (the probe's sp_popo_s_edge: x +3 and -3 around the
    // restart point, both facing the camera's centre; claim brawl.popo.rebirth-offset)
    if (brawl_char(w, e)->base.kind == 0x0F && player_partner(w, e->fighter.port)) p.x += (f32)facing * 3.0F;
    else if (e->fighter.role == SM_BODY_PARTNER) p.x -= (f32)facing * 3.0F;
    e->posture.pos = e->posture.pos_prev = v3(p.x, p.y, 0.0F);
    e->posture.facing = facing;
    e->fighter.percent = 0.0F;   // the start damage (gmPlayerInitData; 0 in these matches)
    e->fighter.hitlag = 0;
    x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = 0;
    memset(&x->en[BRAWL_KE_DAMAGE], 0, sizeof x->en[BRAWL_KE_DAMAGE]);
    onstart_reset_work(x);
    if (e != orig) x->la_bit[1] |= 1u << (62 - 32);   // (the Pokemon sent out after a KO: its Rebirth action plays SpecialLwOut, the ball opening; LA-Bit 62)
    brawl_gfx_kill_all(w, e);   // (Fighter::onStart / the status change: the effects it had before the KO)
    brawl_change_status(w, e, BST_REBIRTH);
    brawl_poke_rebirth(w, e);   // (Charizard's tail flame: claim brawl.charizard.tail-flame)
    // Fighter::onStart zeroes the jumps; the air situation then counts the first one
    x->la_int[1] = 1;
    if (x->poke_on && e != orig) {
        // the next Pokemon's record appears when the platform has come down (the probe: the blank lasts the wait and the descent, and the Rebirth status starts at
        // the restart point with its hold to run; claim brawl.pokemon.ko-handover)
        e->posture.pos = e->posture.pos_prev = v3(p.x, p.y, 0.0F);
        if (e != &w->entities[0] && entity_index(w, e) > entity_index(w, orig)) e->sm.frame = -1;   // (it is stepped later in this frame: its first record is state frame 0)
        else e->sm.frame = 0;
        x->ra_int[0] = x->ra_int[1] + 1;
        ra_on(x, 16);
        la_off(x, LA_BIT_NO_DEAD);
        // (the hold is counted in RA-Basic 2 from RA-Bit 16, which the game's body had two ticks before its record shows: the hold ends 239 ticks after the record, not
        // 240; brawl.pokemon.ko-handover)
        x->ra_int[2] = 1;
    }
    return true;
}

// ref: ftStatusUniqProcessRebirth::initStatus (0x8087de0c): the platform starts 100 above the restart
// point and comes down to it in IC 23100 frames (RA-Basic 0 counts, RA-Basic 1 the length; RA-Float 4/5
// the start, 6/7 the end); no KO meanwhile (LA-Bit 1); the whole body off (hit state 3)
static void rebirth_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    Vec3 p = e->posture.pos;
    x->ra_float[6] = p.x;
    x->ra_float[7] = p.y;
    p.y += 100.0F;
    e->posture.pos = e->posture.pos_prev = p;
    x->ra_float[4] = p.x;
    x->ra_float[5] = p.y;
    x->ra_int[0] = 0;
    x->ra_int[1] = brawl_ic_basic_i(w, e, 23100);
    la_on(x, LA_BIT_NO_DEAD);
    e->hit.body.state = 3;
    // ref: initStatus's reqCommon(33) (the fighter's pulsing white flash, brawl_vfx.c kFlash33) and attachEffect(ef_common 98, scale 1.1: the platform
    // model, on the fighter's root, ends with the status); claims brawl.rebirth.platform-fx, brawl.rebirth.flash
    brawl_gfx_common_flash(w, e, 33);
    // (a Pokemon with its Trainer: the platform is the ball's own effect, asked for as the ball is thrown 49 ticks before: brawl_art_poke.c brawl_pkball_rows)
    if (!(x->poke_on && w->players[e->fighter.port].n >= 2)) brawl_gfx_attach(w, e, 98, 1.1F);
    if (brawl_char(w, e)->base.kind == 0x19) brawl_olimar_antenna(w, e);
}

// ref: ftStatusUniqProcessRebirth::execStatus (0x8087e704): along a cubic Bezier from the start to the
// point with inner control points 0.68 and 0.95 of the way; the frame after the last step RA-Bit 16
// (arrived: the action script's wait and stick terms start) and the KO check back on
static void rebirth_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (ra_bit(x, 16)) return;
    s32 i = ++x->ra_int[0], n = x->ra_int[1];
    if (i > n) {
        ra_on(x, 16);
        la_off(x, LA_BIT_NO_DEAD);
        return;
    }
    f32 t = n > 0 ? (f32)i / (f32)n : 1.0F, u = 1.0F - t;
    f32 b0 = u * u * u, b1 = 3.0F * u * u * t, b2 = 3.0F * u * t * t, b3 = t * t * t;
    for (int k = 0; k < 2; k++) {
        f32 p0 = x->ra_float[4 + k], p3 = x->ra_float[6 + k];
        f32 p1 = p0 + 0.68F * (p3 - p0), p2 = p0 + 0.95F * (p3 - p0);
        f32 v = b0 * p0 + b1 * p1 + b2 * p2 + b3 * p3;
        if (k == 0) e->posture.pos.x = v;
        else e->posture.pos.y = v;
    }
}

static bool in_ko_flow(s32 s) { return s == BST_DEAD || s == BST_STANDBY || s == BST_REBIRTH; }

void brawl_rebirth_respawn(World *w, Entity *e)
{
    brawl_ext(e)->ko_counted = 1;
    if (!in_ko_flow(brawl_cext(e)->status)) brawl_change_status(w, e, BST_DEAD);
}

bool brawl_rebirth_reviving(const World *w, const Entity *e)
{
    (void)w;
    const BrawlExt *x = brawl_cext(e);
    return x->ko_counted && in_ko_flow(x->status);
}

// XgRules.ledge_release: another game's catch took the ledge (xgame.ledge_trump TRUMP): Brawl has no
// trumped state, so it lets go into Fall, with its regrab lockout (the catch's exitStatus), as when a
// same-frame catch is drawn against it.
void brawl_ledge_release(World *w, Entity *e)
{
    if (e->game != SM_GAME_BRAWL || brawl_cext(e)->cliff_hold < 0) return;
    brawl_change_status(w, e, BST_FALL);
}

// XgRules.ledge_held: the line this fighter occupies (entryCliff .. leaveCliff) and its facing there (a
// right end, cliff_dir +1, is held facing left)
s32 brawl_ledge_held(const World *w, const Entity *e, s32 *facing)
{
    (void)w;
    const BrawlExt *x = brawl_cext(e);
    if (e->game != SM_GAME_BRAWL || x->cliff_hold < 0) return -1;
    *facing = x->cliff_dir > 0 ? -1 : 1;
    return x->cliff_hold;
}
