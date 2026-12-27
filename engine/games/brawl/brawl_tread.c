// brawl_tread.c — the footstool. A fighter in the air presses jump while his area 1 (a box at his feet) meets another fighter's area 2 (the
// upper half of that fighter's rhombus, grown): the CHK_AIR_TREAD_JUMP group's terms (Fighter.pac statusAnimCmd_AIRChkTreadJump, group 16)
// ask requirement 0x2713 and take Tread_Jump (0x6D). Its init links him to the other fighter (Link.link 3, event 6: Tread_Damage 0x6E on the
// ground, Tread_Damage_Air 0x70 in the air) and holds his model on that fighter's node 300 (a model constraint) for the Step_Jump motion; its
// exit puts him where the model was and its script goes on to Jump (0x0B) with RA-Bit 7, whose kinetic type 1 starts the footstool jump
// (brawl_status.c). Read with tools/brawl_lift.py (ftUtil::checkTread, ftAreaModuleImpl::check / update / setAreaData, soAreaInstance::update,
// ftStatusUniqProcessTread::, Fighter::notifyEventLink cases 6 and 7) and traced in Dolphin (tests/brawl/tread_*). Claims brawl.tread.*.
#include "brawl_tread.h"

#include "brawl_damage.h"
#include "brawl_skel.h"
#include "brawl_status.h"

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// ftStatusData word 0 (Fighter::isTreadPassive, ftUtil::checkTread, Fighter::notifyEventLink read it)
static u32 ft_status0(const World *w, const Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    s32 st = brawl_cext(e)->status;
    return st >= 0 && (u32)st < c->nactions && c->ft_status ? c->ft_status[st][0] : 0u;
}

// ref: Fighter::isTreadPassive (0x8083CDF8): on the ground, a ledge or in the air (not out of play), a status whose ftStatusData bits 29-30
// aren't 2, and the hit status normal (Hit.getTotalStatus(0) == 0: neither invincible nor intangible)
static bool tread_passive(const World *w, const Entity *v)
{
    if (brawl_cext(v)->sit_special) return false;
    if (((ft_status0(w, v) >> 29) & 3u) == 2u) return false;
    return v->hit.body.state == 0 && v->hit.body.timed == 0;
}

// Area 2's box (soAreaInstance::update 0x807B1800, shapes 2..4 from Ground.getRhombus): shape 2 the whole rhombus, 3 its upper half (from
// the side points up), 4 its lower half, each grown by the record's {w, h} (the height on the open side: shape 3 reaches h over the top).
// The rectangle is centered between the left and right points.
static bool passive_box(const World *w, const Entity *v, f32 b[4])
{
    const BrawlChar *c = brawl_char(w, v);
    const Diamond *d = &v->coll.diamond;
    f32 px = v->posture.pos.x, py = v->posture.pos.y;
    f32 cx = px + 0.5F * (d->left + d->right), wd = c->tread_pas[0] + (d->right - d->left);
    f32 y0, y1;
    switch (c->tread_pas_shape) {
    case 2: {
        f32 hh = c->tread_pas[1] + (d->top - d->bottom), cy = py + 0.5F * (d->top + d->bottom);
        y0 = cy - 0.5F * hh, y1 = cy + 0.5F * hh;
        break;
    }
    case 3: y0 = py + d->side_y, y1 = y0 + c->tread_pas[1] + (d->top - d->side_y); break;
    case 4: y1 = py + d->side_y, y0 = y1 - (c->tread_pas[1] + (d->side_y - d->bottom)); break;
    default: return false;
    }
    b[0] = cx - 0.5F * wd, b[1] = y0, b[2] = cx + 0.5F * wd, b[3] = y1;
    return true;
}

// Area 1's box: shape 0, a rectangle {x, y} (x along the facing with flag 4) from the position, {w, h} its size (gfAreaRectangle::setShape
// 0x8001133C: half of each either side). The posture scale (1 here) would scale it; area 1 isn't on a node for any fighter checked (flag 1).
static bool active_box(const World *w, const Entity *e, f32 b[4])
{
    const BrawlChar *c = brawl_char(w, e);
    if (c->tread_act_shape != 0) return false;
    f32 ox = c->tread_act[0] * ((c->tread_act_flags & 4) ? (f32)e->posture.facing : 1.0F);
    f32 cx = e->posture.pos.x + ox, cy = e->posture.pos.y + c->tread_act[1];
    b[0] = cx - 0.5F * c->tread_act[2], b[1] = cy - 0.5F * c->tread_act[3];
    b[2] = cx + 0.5F * c->tread_act[2], b[3] = cy + 0.5F * c->tread_act[3];
    return true;
}

// ref: ftAreaModuleImpl::check (0x80858E00): the contact of area 1 with another fighter's area 2 (area 1's target mask has bit 2, area 2's
// kind) makes that fighter the target (LA-Basic 7 Tread_Target_Id); not one of the same team in a team match without team attack (no teams
// here). Another fighter's contact with area 3 (an item's or the stage's) would set LA-Bit 5 (Tread_No_Trigger): none here.
s32 brawl_tread_find(const World *w, const Entity *e, const f32 *act)
{
    f32 a[4], b[4];
    if (act) {
        for (int k = 0; k < 4; k++) a[k] = act[k];
    } else if (!active_box(w, e, a)) {
        return -1;
    }
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f == e || f->kind != SM_KIND_FIGHTER || f->game != e->game || f->fighter.port == e->fighter.port) continue;
        if (!tread_passive(w, f) || !passive_box(w, f, b)) continue;
        if (a[0] <= b[2] && b[0] <= a[2] && a[1] <= b[3] && b[1] <= a[3]) return i;
    }
    return -1;
}

// ref: ftUtil::checkTread (0x8089EF34): a target, not in Tread_Jump itself, a status whose ftStatusData bit 3 is clear; the press (mode 0)
// needs LA-Bit 5 clear, the no-trigger contact (mode 1) needs it set and the summed speed falling; then the target's isTreadPassive
bool brawl_tread_check(World *w, Entity *e, s32 mode)
{
    BrawlExt *x = brawl_ext(e);
    x->la_int[7] = -1;
    if (x->status == BST_TREAD_JUMP || ((ft_status0(w, e) >> 3) & 1u)) return false;
    if (mode != 0) return false;   // (no item or stage tread areas: LA-Bit 5 is never set)
    s32 t = brawl_tread_find(w, e, NULL);
    x->la_int[7] = t;
    return t >= 0;
}

bool brawl_tread_linked(const Entity *e) { return brawl_cext(e)->tread_target > 0; }

// ref: Fighter::notifyEventLink case 6 (0x8083CEE8): the reply's +4 and +6 set (the treader keeps his Tread_Jump_Count); ftStatusData bits
// 29-30 of 1: no constraint (+5 clear) and no reaction; else the constraint on its node 300 and Tread_Damage / Tread_Damage_Air
bool brawl_tread_link_event(World *w, Entity *v)
{
    if (((ft_status0(w, v) >> 29) & 3u) == 1u) return false;
    brawl_change_status(w, v, v->situation == SM_GROUND ? BST_TREAD_DAMAGE : BST_TREAD_DAMAGE_AIR);
    return true;
}

// ref: ftValueAccesser::getVariableFloatCore (0x808548A4) case 34: IC 3013 (the jump's speed) and, after a footstool (LA-Basic 5
// Tread_Jump_Count n > 0), (IC 3013 + the summed speed's y x IC 3142) x IC 3226^(n + 1). The game's pow is libm's double; this multiplies
// in f32 (a float step at most, divergence brawl.tread.pow).
f32 brawl_tread_jump_speed_ic(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 v = icf(w, e, 3013);
    s32 n = x->la_int[5];
    if (n <= 0) return v;
    f32 vy = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) vy += x->en[i].speed[1];
    v += vy * icf(w, e, 3142);
    f32 m = 1.0F, k = icf(w, e, 3226);
    for (s32 i = 0; i < n + 1; i++) m *= k;
    return v * m;
}

// ref: ftStatusUniqProcessTread::removeConstraint (0x8087BC94), Tread_Jump's exitStatus (0x8087BAEC): the model constraint off
// (adjustModelConstraintPosture, removeModelConstraint) puts the fighter where his model was, on the trodden fighter's node 300, depth 0;
// then unlink. The node is the trodden fighter's pose of this frame (the probe: Fox on Fox's Tread_Damage, 1.13 in front of him and 10.38
// over his feet; claim brawl.tread.constraint).
bool brawl_tread_model_place(const World *w, const Entity *e, Vec3 *out)
{
    const BrawlExt *x = brawl_cext(e);
    if (x->status != BST_TREAD_JUMP || x->tread_target <= 0 || x->tread_target > w->nentities) return false;
    const Entity *v = &w->entities[x->tread_target - 1];
    if (v->kind != SM_KIND_FIGHTER) return false;
    static Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, v, m);
    s16 n = brawl_node(brawl_char(w, v), 300);
    if (n < 0 || (u32)n >= nb) return false;
    *out = v3(m[n].m[3][0], m[n].m[3][1], m[n].m[3][2]);
    return true;
}

static void remove_constraint(World *w, Entity *e)
{
    Vec3 p;
    if (brawl_tread_model_place(w, e, &p)) {
        e->posture.pos.x = p.x;
        e->posture.pos.y = p.y;
        e->posture.pos.z = 0.0F;
    }
    brawl_ext(e)->tread_target = 0;
}

bool brawl_tread_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == BST_TREAD_JUMP) {
        // ref: ftStatusUniqProcessTread::initStatus (0x8087B7D8): Link.link(3, LA-Basic 7) and the event; with the constraint the Step_Jump
        // motion (52) from frame 0 and the model on the node; without it RA-Bit 16 (the script jumps at once) and the reply's place (the
        // treader's own). RA-Float 4 = the reply's 1.0 (the jump's multiplier)
        s32 t = x->la_int[7];
        Entity *v = t >= 0 && t < w->nentities ? &w->entities[t] : NULL;
        if (v && v->kind == SM_KIND_FIGHTER) {
            if (brawl_tread_link_event(w, v)) {
                brawl_change_motion(w, e, 52, 0.0F, 1.0F);
                x->tread_target = (s8)(t + 1);
            } else {
                x->ra_bit[0] |= 1u << 16;
            }
            x->ra_float[4] = 1.0F;
        }
        return true;
    }
    if (status == BST_TREAD_FALL) {   // ... Tread_Fall: RA-Basic 1 = IC 3021, the frames before its groups come on (its script)
        x->ra_int[1] = (s32)icf(w, e, 3021);
        return true;
    }
    return false;
}

bool brawl_tread_exec(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status != BST_TREAD_FALL) return false;
    BrawlExt *x = brawl_ext(e);   // ref: ftStatusUniqProcessTread::execStatus (0x8087BA7C)
    if (x->ra_int[1] > 0) x->ra_int[1]--;
    return true;
}

bool brawl_tread_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (status == BST_TREAD_JUMP) {
        if (brawl_tread_linked(e)) remove_constraint(w, e);
        return true;
    }
    if (status == BST_TREAD_DAMAGE || status == BST_TREAD_DAMAGE_AIR) {
        // ref: Tread_Damage's exitStatus: Link.sendEventNodes(3, event 7): a treader still in Tread_Jump on it leaves the constraint
        // (Fighter::notifyEventLink case 7)
        s32 me = entity_index(w, e);
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *j = &w->entities[i];
            if (j->kind != SM_KIND_FIGHTER || j->game != e->game || brawl_cext(j)->tread_target != me + 1) continue;
            if (brawl_cext(j)->status == BST_TREAD_JUMP) remove_constraint(w, j);
        }
        return true;
    }
    return false;
}
