// melee_env.c — see melee_env.h.
//
// The ECB (ref: melee src/melee/mp/mpcoll.c) is the box of six bones' world positions relative
// to the fighter's position, padded, re-centred when narrow, with its bottom pinned to the feet
// on the ground and kept (locked) for a few frames after leaving it. CollData keeps the current
// shape (Entity.coll.diamond) and the desired one (MeleeExt.ecb_desired); a move interpolates the
// first toward the second across its sub-steps.
#include "melee_env.h"

#include <string.h>

#include "melee_game.h"
#include "melee_item.h"
#include "melee_stage.h"

// ref: mplib.c mpLib_803BF248: traction per floor material (the same table for every stage)
static const f32 kMaterialFriction[20] = { 1.0F, 1.0F, 1.5F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F,
                                           1.0F, 1.0F, 0.1F, 0.9F, 1.0F, 0.2F, 1.0F, 0.1F, 1.0F, 1.0F };

f32 melee_env_friction_mul(const World *w, const Entity *e)
{
    // ref: mpcoll.c:mpColl_8004CA6C (Ice Climbers always 1.0: kinds 10, 11)
    const MeleeChar *c = melee_char(w, e);
    if (c->base.kind == 10 || c->base.kind == 11) return 1.0F;
    if (e->coll.floor_line < 0) return 1.0F;
    u32 m = e->coll.floor_material & 0xFF;
    return m < SM_ARRAY_COUNT(kMaterialFriction) ? kMaterialFriction[m] : 1.0F;
}

u32 melee_material_out(u32 native)
{
    f32 f = native < SM_ARRAY_COUNT(kMaterialFriction) ? kMaterialFriction[native] : 1.0F;
    return f <= 0.2F ? SM_MAT_ICE : f < 1.0F ? SM_MAT_SLIPPERY : f > 1.0F ? SM_MAT_GRIPPY : SM_MAT_NORMAL;
}

u32 melee_material_in(u32 shared)
{
    switch (shared) {
    case SM_MAT_ICE: return 12;        // traction 0.1
    case SM_MAT_SLIPPERY: return 13;   // 0.9
    case SM_MAT_GRIPPY: return 2;      // 1.5
    default: return 0;
    }
}

u32 melee_surface_in(u32 surf, u8 kind)
{
    bool ledge = kind == SM_LINE_FLOOR && (surf & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R));
    return ledge ? MELEE_LINE_LEDGE << 16 : 0u;
}

bool melee_env_floor_edge(const World *w, const Entity *e, bool right, Vec2 *out)
{
    return right ? env_floor_edge_r(w, e->coll.floor_line, out) : env_floor_edge_l(w, e->coll.floor_line, out);
}

bool melee_env_floor_walk(const World *w, s32 line, Vec3 pos, f32 dist, Vec3 *out)
{
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    if (line < 0 || line >= st.nlines || st.lines[line].kind != SM_LINE_FLOOR) return false;
    Vec2 a = stage_line_p0(&st, line), b = stage_line_p1(&st, line);
    f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
    if (pos.x < lo || pos.x > hi || a.x == b.x) return false;   // mpLib_8004DD90_Floor: not over the line
    f32 y = a.y + (pos.x - a.x) * (b.y - a.y) / (b.x - a.x);
    Vec3 cur = v3(pos.x, y, pos.z);
    f32 rem = dist > 0.0F ? dist : -dist;
    for (s32 guard = 0; guard < 64; guard++) {
        Vec2 e2 = dist > 0.0F ? stage_line_p1(&st, line) : stage_line_p0(&st, line);
        f32 dx = e2.x - cur.x, dy = e2.y - cur.y;
        f32 d = sm_sqrtf(dx * dx + dy * dy);
        if (!(d > rem)) {
            s32 nl = dist > 0.0F ? st.lines[line].next : st.lines[line].prev;
            if (nl < 0 || st.lines[nl].kind != SM_LINE_FLOOR) return false;
            rem -= d;
            line = nl;
            cur = v3(e2.x, e2.y, pos.z);
            continue;
        }
        if (d < 0.0001F) *out = cur;
        else {
            f32 t = rem / d;
            *out = v3(cur.x + t * dx, cur.y + t * dy, cur.z);
        }
        return true;
    }
    return false;
}

bool melee_env_floor_under(const World *w, Vec3 p, s32 *line, f32 *dist)
{
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    s32 best = -1;
    f32 best_d = 0.0F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
        f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
        if (a.x == b.x || p.x < lo || p.x > hi || !(p.y >= a.y && p.y >= b.y)) continue;
        f32 d = a.y + (p.x - a.x) * (b.y - a.y) / (b.x - a.x) - p.y;
        if (best < 0 || d > best_d) best = l, best_d = d;
    }
    if (best < 0) return false;
    *line = best;
    *dist = best_d;
    return true;
}

bool melee_env_lines_connected(const World *w, s32 start, s32 target)
{
    if (start == target) return true;
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    if (start < 0 || start >= st.nlines) return false;
    u8 kind = st.lines[start].kind;
    for (s32 l = st.lines[start].next, guard = 0; l >= 0 && l < st.nlines && st.lines[l].kind == kind && guard < 64; l = st.lines[l].next, guard++)
        if (l == target) return true;
    return false;
}

static f32 cross2(Vec2 a, Vec2 b, Vec2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

bool melee_env_wall_between(const World *w, const Entity *a, const Entity *b)
{
    const Stage *st0 = world_stage(w);
    if (!st0) return false;
    Stage st = world_stage_view(w);
    const Diamond *da = &a->coll.diamond, *db = &b->coll.diamond;
    Vec2 p = { a->posture.pos.x, a->posture.pos.y + (da->top + da->bottom) * 0.5F };
    Vec2 q = { b->posture.pos.x, b->posture.pos.y + (db->top + db->bottom) * 0.5F };
    // Attacker right of the victim: walls facing right (the fighter's left walls), else left.
    u8 kind = p.x > q.x ? SM_LINE_LWALL : SM_LINE_RWALL;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != kind || !stage_line_on(&st, l)) continue;
        for (s32 s = 0; s < stage_line_nsegs(&st, l); s++) {
            Vec2 u = stage_line_vert(&st, l, s), v = stage_line_vert(&st, l, s + 1);
            f32 d1 = cross2(p, q, u), d2 = cross2(p, q, v), d3 = cross2(u, v, p), d4 = cross2(u, v, q);
            if (((d1 > 0.0F && d2 < 0.0F) || (d1 < 0.0F && d2 > 0.0F)) && ((d3 > 0.0F && d4 < 0.0F) || (d3 < 0.0F && d4 > 0.0F)))
                return true;
        }
    }
    return false;
}

// --- the ECB ----------------------------------------------------------------------------------

static inline void update_min_max(f32 *min, f32 *max, f32 v)
{
    // ref: mpcoll.c update_min_max (a value can move one side only)
    if (*min > v) *min = v;
    else if (*max < v) *max = v;
}

// ref: mpcoll.c:mpColl_80042384 (sanitize the desired shape)
static void ecb_sanitize(Diamond *d)
{
    if (sm_absf(d->top - d->bottom) < 1.0F) {
        d->top += 1.0F;
        d->side_y = 0.5F * (d->top + d->bottom);
    }
    if (d->top < 1.0F) d->top = 1.0F;
    if (d->left > -1.0F) d->left = -1.0F;
    if (d->right < 1.0F) d->right = 1.0F;
    if (d->top < d->bottom) d->top = 1.0F + d->bottom;
    if (d->side_y > d->top || d->side_y < d->bottom) d->side_y = 0.5F * (d->top + d->bottom);
    if (d->top - d->side_y < 0.001F || d->side_y - d->bottom < 0.001F) d->side_y = 0.5F * (d->top + d->bottom);
}

// ref: mpcoll.c:mpColl_LoadECB_JObj, with the bottom lock of mpColl_LoadECB_inline
static void load_ecb(World *w, Entity *e, u32 flags)
{
    MeleeExt *x = melee_ext(e);
    const MeleeChar *c = melee_char(w, e);
    Diamond *d = &x->ecb_desired;
    f32 saved_bottom = d->bottom;
    Vec3 cur = x->coll_cur;
    f32 left, right, bottom, top;
    for (int i = 0; i < 6; i++) {
        Vec3 v = mskel_world_pos(&c->skel, e->pose.bone, (u16)c->ecb_bones[i]);
        f32 dx = v.x - cur.x, dy = v.y - cur.y;
        if (i == 0) {
            left = right = dx;
            bottom = top = dy;
        } else {
            update_min_max(&left, &right, dx);
            update_min_max(&bottom, &top, dy);
        }
    }
    if (!(flags & MELEE_ECB_NO_PAD)) {
        left -= 2.0F;
        right += 2.0F;
        bottom -= 2.0F;
        top += 2.0F;
    }
    const f32 min_w = 10.0F, min_h = 10.0F; // ecb_source.x12C / x128: 10 × Fighter.x34_scale.y
    f32 m = 4.0F > min_w ? 4.0F : min_w, s = sm_absf(right - left);
    if (s < m) {
        right = 0.5F * s;
        left = -right;
    }
    m = 4.0F > min_h ? 4.0F : min_h;
    s = sm_absf(top - bottom);
    if (s < m) {
        f32 half = 0.5F * s, mid = 0.5F * (top + bottom);
        top = mid + half;
        bottom = mid - half;
    }
    if (flags & MELEE_ECB_NARROW) {
        left = -1.0F;
        right = 1.0F;
    } else {
        right = right < 2.0F ? 2.0F : right;
        left = left > -2.0F ? -2.0F : left;
    }
    if (flags & MELEE_ECB_GROUNDED) {
        bottom = 0.0F;
        if (flags & MELEE_ECB_SHORT) top = 2.0F;
    } else {
        if (bottom < 0.0F) bottom = 0.0F;
        if (flags & MELEE_ECB_SHORT) {
            f32 mid = 0.5F * (bottom + top);
            bottom = mid - 1.0F;
            top = mid + 1.0F;
            if (bottom < 0.0F) {
                bottom = 0.0F;
                top = 2.0F;
            }
        }
    }
    d->top = top;
    d->bottom = bottom;
    d->left = left;
    d->right = right;
    d->side_y = c->ecb_side_y + 0.5F * (bottom + top);
    if (x->ecb_locked && !(flags & MELEE_ECB_NO_LOCK)) d->bottom = saved_bottom;
    ecb_sanitize(d);
}

void melee_env_place(World *w, Entity *e, s32 floor_line)
{
    MeleeExt *x = melee_ext(e);
    x->ecb_lock = 0;
    x->ecb_locked = 0;
    x->env_flags = 0;
    x->coll_facing = -1;
    x->ledge_left = x->ledge_right = -1;
    x->coll_cur = x->coll_last = e->posture.pos;
    e->coll.floor_line = -1;
    e->coll.floor_normal = (Vec2){ 0.0F, 1.0F };
    e->coll.ceil_line = e->coll.lwall_line = e->coll.rwall_line = e->coll.cliff_line = e->coll.ignore_line = -1;
    e->coll.mask_prev = e->coll.mask_curr = e->coll.mask_stat = 0;
    Vec2 n;
    u32 fl = 0;
    f32 dy = 0.0F;
    bool ground = floor_line >= 0 && env_floor_project(w, floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &dy, &n, &fl);
    load_ecb(w, e, MELEE_ECB_NO_PAD | (ground ? MELEE_ECB_GROUNDED : 0));
    e->coll.diamond = e->coll.diamond_prev = x->ecb_desired;
    if (!ground) {
        melee_to_air(e);
        return;
    }
    e->posture.pos.y += dy;
    x->coll_cur = x->coll_last = e->posture.pos;
    e->coll.floor_line = floor_line;
    e->coll.floor_normal = n;
    e->coll.floor_flags = fl;
    x->env_flags |= MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG;
    melee_land(w, e);
}

void melee_env_lock_ecb(Entity *e, s32 frames)
{
    MeleeExt *x = melee_ext(e);
    x->ecb_lock = frames;
    x->ecb_locked = 1;
}

void melee_env_unlock_ecb(Entity *e)
{
    MeleeExt *x = melee_ext(e);
    x->ecb_lock = 0;
    x->ecb_locked = 0;
}

// --- ledges ---------------------------------------------------------------------------------------

// LINE_FLAG_LEDGE, from the line's raw flags (StageVertex.game_flags = hi | lo << 16). The game's
// ledge search reads only this flag (mplib.c:mpLib_80051BA8_Floor); SM_SURF_LEDGE_* are narrowed.
static bool ledge_line(const Stage *st, s32 l)
{
    // a runtime piece's top (sm_piece.h) carries no raw flags: its shared ledge flags stand in
    if (!stage_line_own(st, l))
        return st->lines[l].kind == SM_LINE_FLOOR && stage_line_on(st, l) && (stage_line_flags(st, l, 0) & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R));
    return st->lines[l].kind == SM_LINE_FLOOR && stage_line_on(st, l) &&
           ((st->verts[st->lines[l].v0].game_flags >> 16) & MELEE_LINE_LEDGE);
}

Vec2 melee_env_ledge_corner(const World *w, s32 line, s32 facing)
{
    Stage st = world_stage_view(w);
    // Walk the floor chain to its end on the ledge's side (mpLib_80053ECC_Floor: prev links while
    // they are floors; mpLib_80053DA4_Floor: next links), then that line's end vertex.
    for (s32 guard = 0; guard < st.nlines; guard++) {
        s32 n = melee_line_link(w, &st, line, facing < 0);
        if (n < 0 || st.lines[n].kind != SM_LINE_FLOOR) break;
        line = n;
    }
    return facing > 0 ? stage_line_p0(&st, line) : stage_line_p1(&st, line);
}

// ref: mplib.c:mpLib_80051BA8_Floor — the ledge line whose box overlaps the query box: of those,
// for dir 1 the smallest first-vertex x, for -1 the largest second-vertex x. `contact` is that
// vertex, its x clamped into the box.
static s32 ledge_search(const Stage *st, s32 skip, s32 dir, f32 left, f32 bottom, f32 right, f32 top, Vec2 *contact)
{
    s32 found = -1;
    f32 best = dir > 0 ? 3.4028235e38F : -3.4028235e38F;
    Vec2 at = { 0.0F, 0.0F };
    for (s32 l = 0; l < st->nlines; l++) {
        if (l == skip || !ledge_line(st, l)) continue;
        Vec2 a = stage_line_p0(st, l), b = stage_line_p1(st, l);
        f32 ll = a.x > b.x ? b.x : a.x, lr = a.x > b.x ? a.x : b.x;
        f32 lb = a.y > b.y ? b.y : a.y, lt = a.y > b.y ? a.y : b.y;
        if (!(sm_absf((lr + ll) - (right + left)) < (lr - ll) + (right - left))) continue;
        if (!(sm_absf((lt + lb) - (top + bottom)) < (lt - lb) + (top - bottom))) continue;
        if (dir > 0 ? best > a.x : best < b.x) {
            best = dir > 0 ? a.x : b.x;
            found = l;
            at = dir > 0 ? a : b;
        }
    }
    if (found >= 0) {
        if (at.x > right) at.x = right;
        else if (at.x < left) at.x = left;
        *contact = at;
    }
    return found;
}

// ref: mpcoll.c:mpColl_80044164 (dir 1: a left end, for a fighter facing right) and mpColl_800443C4
// (dir -1). The box spans the sub-step's move widened by the fighter's ledge-snap box (ftData.x44:
// x reach past the ECB's side, y offset and height). The line-of-sight tests from the ECB's top and
// bottom to the ledge only fail on a line of another collision joint; they aren't run
// (research/melee/divergences.toml melee.ledge.joint-los).
static bool ledge_probe_ex(World *w, Entity *e, Vec2 prev, Vec2 pos, const Diamond *d, s32 dir, s32 *out, f32 add_y, f32 add_h)
{
    const MeleeChar *c = melee_char(w, e);
    Stage st = world_stage_view(w);
    f32 half = 0.5F * (c->ledge_snap_h + add_h), sx = c->ledge_snap_x, sy = c->ledge_snap_y + add_y;
    f32 left, right, bottom, top;
    if (dir > 0) {
        if (prev.x < pos.x) { left = prev.x; right = sx + (pos.x + d->right); }
        else { left = pos.x; right = sx + (prev.x + d->right); }
    } else {
        sx = -sx;
        if (prev.x > pos.x) { right = prev.x; left = sx + (pos.x + d->left); }
        else { right = pos.x; left = sx + (prev.x + d->left); }
    }
    if (prev.y < pos.y) { bottom = (prev.y + sy) - half; top = half + (pos.y + sy); }
    else { bottom = (pos.y + sy) - half; top = half + (prev.y + sy); }
    Vec2 contact;
    s32 l = ledge_search(&st, e->coll.ignore_line, dir, left, bottom, right, top, &contact);
    if (l < 0) return false;
    Vec2 edge = melee_env_ledge_corner(w, l, dir);
    if (dir > 0 ? !(contact.x - edge.x < 5.0F) : !(edge.x - contact.x < 5.0F)) return false;
    if (dir > 0 ? !(pos.x < edge.x) : !(pos.x > edge.x)) return false;   // ecb.bottom.x is 0
    if (!(pos.y + d->bottom < edge.y)) return false;
    *out = l;
    return true;
}
static bool ledge_probe(World *w, Entity *e, Vec2 prev, Vec2 pos, const Diamond *d, s32 dir, s32 *out)
{
    return ledge_probe_ex(w, e, prev, pos, d, dir, out, 0.0F, 0.0F);
}

// ref: ftCo_AirCatch.c:ftCo_800C3A14 — a ledge test with the snap box grown by (add_y, add_h) on the side the fighter faces,
// from the position he is at; a ledge there sets the flag and the ledge for melee_cliff_catch_enter
bool melee_env_ledge_snap(World *w, Entity *e, f32 add_y, f32 add_h)
{
    MeleeExt *x = melee_ext(e);
    s32 dir = e->posture.facing > 0 ? 1 : -1;
    Vec2 prev = { x->coll_last.x, x->coll_last.y }, pos = { x->coll_cur.x, x->coll_cur.y };
    s32 *slot = dir > 0 ? &x->ledge_left : &x->ledge_right;
    if (!ledge_probe_ex(w, e, prev, pos, &e->coll.diamond, dir, slot, add_y, add_h)) return false;
    x->env_flags |= dir > 0 ? MELEE_COLLIDE_LLEDGE_GRAB : MELEE_COLLIDE_RLEDGE_GRAB;
    return true;
}

// ref: mpcoll.c:mpColl_80046904 (its end: after a sub-step that didn't land, while falling)
void melee_env_ledge(World *w, Entity *e, Vec2 prev, Vec2 pos, const Diamond *d)
{
    MeleeExt *x = melee_ext(e);
    if (x->env_flags & (MELEE_COLLIDE_LEFT_EDGE | MELEE_COLLIDE_RIGHT_EDGE)) return;
    if (!(pos.y < prev.y)) return;
    if ((x->coll_facing == 1 || x->coll_facing == 0) && ledge_probe(w, e, prev, pos, d, 1, &x->ledge_left))
        x->env_flags |= MELEE_COLLIDE_LLEDGE_GRAB;
    if ((x->coll_facing == -1 || x->coll_facing == 0) && ledge_probe(w, e, prev, pos, d, -1, &x->ledge_right))
        x->env_flags |= MELEE_COLLIDE_RLEDGE_GRAB;
}

// Oracle feeding: the ledge line whose end on the `dir` side is nearest p.
static s32 nearest_ledge(const World *w, Vec3 p, s32 dir)
{
    Stage st = world_stage_view(w);
    s32 best = -1;
    f32 bd = 0.0F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (!ledge_line(&st, l)) continue;
        Vec2 v = dir > 0 ? stage_line_p0(&st, l) : stage_line_p1(&st, l);
        f32 dd = (v.x - p.x) * (v.x - p.x) + (v.y - p.y) * (v.y - p.y);
        if (best < 0 || dd < bd) { best = l; bd = dd; }
    }
    return best;
}

// --- oracle feeding ---------------------------------------------------------------------------

static bool fed(World *w, Entity *e, MeleeCollOracle *o)
{
    if (!oracle(w, e, "collide", o, sizeof *o)) return false;
    MeleeExt *x = melee_ext(e);
    x->coll_cur = o->pos;
    x->env_flags = o->env_flags;
    e->coll.floor_line = o->floor_line;
    e->coll.floor_normal = (Vec2){ 0.0F, 1.0F };
    e->coll.floor_flags = 0;
    e->coll.floor_material = 0;
    const Stage *st = world_stage(w);
    if (st && o->floor_line >= 0 && o->floor_line < st->nlines) {
        Vec2 n;
        u32 fl;
        if (env_floor_project(w, o->floor_line, (Vec2){ o->pos.x, o->pos.y }, NULL, &n, &fl)) {
            e->coll.floor_normal = n;
            e->coll.floor_flags = fl;
        }
        e->coll.floor_material = st->verts[st->lines[o->floor_line].v0].material;
    }
    // The shape reaches its desired form unless the game's sweep stopped early (landing), which
    // the trace doesn't say; the fed ECB is the desired one.
    e->coll.diamond_prev = e->coll.diamond;
    e->coll.diamond = x->ecb_desired;
    // The trace has the ledge flags but not the ledges: take the grabbable end nearest the fighter.
    if (o->env_flags & MELEE_COLLIDE_LLEDGE_GRAB) x->ledge_left = nearest_ledge(w, o->pos, 1);
    if (o->env_flags & MELEE_COLLIDE_RLEDGE_GRAB) x->ledge_right = nearest_ledge(w, o->pos, -1);
    return true;
}

// --- the resolver -------------------------------------------------------------------------------

// Grounded move through the core resolver with Melee's rules. Returns true while on a floor.
static bool resolve_ground(World *w, Entity *e, MeleeGround mode)
{
    MeleeExt *x = melee_ext(e);
    if (!world_stage(w)) return true;
    e->posture.pos_prev = x->coll_last;
    e->posture.pos = x->coll_cur;
    e->coll.diamond_prev = e->coll.diamond;
    e->coll.diamond = x->ecb_desired;
    EdgePolicy edge = mode == MELEE_GROUND_TEETER ? SM_EDGE_TEETER : mode == MELEE_GROUND_STOP ? SM_EDGE_STOP : SM_EDGE_RUN_OFF;
    s32 floor_line = e->coll.floor_line;
    Vec2 floor_normal = e->coll.floor_normal;
    u32 floor_flags = e->coll.floor_flags, floor_material = e->coll.floor_material;
    bool on = env_ground(w, e, edge);
    if (!on && !(e->coll.mask_stat & SM_COLL_FLOOREDGE)) {
        // Left the floor: Melee keeps it as the fighter's floor (see resolve_air).
        e->coll.floor_line = floor_line;
        e->coll.floor_normal = floor_normal;
        e->coll.floor_flags = floor_flags;
        e->coll.floor_material = floor_material;
    }
    u32 m = e->coll.mask_stat;
    // Melee's edge snaps put the fighter on the edge vertex, z included (ref: mpcoll.c:
    // mpColl_8004A678_Floor sets Collide_Edge; mpColl_8004A45C_Floor sets Collide_RightEdge at a
    // floor's left end and Collide_LeftEdge at its right end).
    if (m & (SM_COLL_FLOOREDGE | SM_COLL_EDGESTOP_L | SM_COLL_EDGESTOP_R)) e->posture.pos.z = 0.0F;
    if (m & SM_COLL_FLOOREDGE) {
        x->env_flags |= MELEE_COLLIDE_EDGE;
        on = false;
    }
    if (m & SM_COLL_EDGESTOP_L) x->env_flags |= MELEE_COLLIDE_RIGHT_EDGE;
    if (m & SM_COLL_EDGESTOP_R) x->env_flags |= MELEE_COLLIDE_LEFT_EDGE;
    if (on) x->env_flags |= MELEE_COLLIDE_FLOOR_PUSH;
    x->coll_cur = e->posture.pos;
    return on;
}

// Airborne move through the core resolver. Returns true if a floor was touched (landed).
static bool resolve_air(World *w, Entity *e, u32 air_flags, bool land_platforms)
{
    MeleeExt *x = melee_ext(e);
    if (!world_stage(w)) return false;
    e->posture.pos_prev = x->coll_last;
    e->posture.pos = x->coll_cur;
    e->coll.diamond_prev = e->coll.diamond;
    e->coll.diamond = x->ecb_desired;
    // Melee's CollData.floor only changes when a floor is touched: while airborne it keeps the
    // last floor (-1 after spawning), where the core tracks the floor below.
    s32 floor_line = e->coll.floor_line;
    Vec2 floor_normal = e->coll.floor_normal;
    u32 floor_flags = e->coll.floor_flags, floor_material = e->coll.floor_material;
    u32 flags = land_platforms ? 0 : (SM_AIR_DROP_PASS | SM_AIR_PASS_PER_LINE);
    // flags 1 (mpcoll.c:mpColl_80046904's stay_airborne): a floor pushes out but is not landed on
    if (air_flags & MELEE_AIR_STAY_AIRBORNE) flags |= SM_AIR_PROJECT;
    // flags 4: the ledge probe after each sub-step (melee_env_ledge)
    if (air_flags & (MELEE_AIR_LEDGE | MELEE_AIR_LEDGE_BOTH | MELEE_AIR_LEDGE_SET)) flags |= SM_AIR_ALLOW_CLIFF;
    u32 ev = env_air(w, e, flags);
    x->coll_cur = e->posture.pos;
    // the walls and the ceiling met (ref: mpcoll.c:mpColl_80046904): a side pushed out of is Collide_*WallPush, and Hug when
    // its side point's sweep crossed the wall (what the wall jump and the wall tech read); the top point's sweep through a
    // ceiling is CeilingHug (the ceiling tech's)
    u32 m = e->coll.mask_stat;
    if (m & SM_COLL_LWALL) x->env_flags |= MELEE_COLLIDE_LWALL_PUSH;   // (a wall facing left: the ECB's right point)
    if (m & SM_COLL_LWALL_HUG) x->env_flags |= MELEE_COLLIDE_LWALL_HUG;
    if (m & SM_COLL_RWALL) x->env_flags |= MELEE_COLLIDE_RWALL_PUSH;
    if (m & SM_COLL_RWALL_HUG) x->env_flags |= MELEE_COLLIDE_RWALL_HUG;
    if (m & SM_COLL_CEIL) x->env_flags |= MELEE_COLLIDE_CEIL_PUSH;
    if (m & SM_COLL_CEIL_HUG) x->env_flags |= MELEE_COLLIDE_CEIL_PUSH | MELEE_COLLIDE_CEIL_HUG;
    if (ev & SM_ENV_LANDED) {
        x->env_flags |= MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG;
        return true;
    }
    e->coll.floor_line = floor_line;
    e->coll.floor_normal = floor_normal;
    e->coll.floor_flags = floor_flags;
    e->coll.floor_material = floor_material;
    return false;
}

// --- the moves ----------------------------------------------------------------------------------

// mpCollEnd: a move that ended on a floor (or stopped at its edge) tells the floor's joint (its
// callback: mpColl_80043268), kind 1 from an airborne move, 2 from a grounded one.
static void contact(World *w, Entity *e, bool touched, bool air)
{
    MeleeExt *x = melee_ext(e);
    u32 edge = MELEE_COLLIDE_EDGE | MELEE_COLLIDE_LEFT_EDGE | MELEE_COLLIDE_RIGHT_EDGE;
    if (touched || (x->env_flags & edge))
        melee_ground_contact(w, e->coll.floor_line, air ? 1 : 2, (Vec2){ x->coll_cur.x, x->coll_cur.y });
}

// mpCollSetFacingDir: the ledge-grabbing moves say which ledges they look for
static void set_coll_facing(Entity *e, u32 air_flags)
{
    MeleeExt *x = melee_ext(e);
    if (air_flags & MELEE_AIR_LEDGE_BOTH) x->coll_facing = 0;
    else if (air_flags & MELEE_AIR_LEDGE) x->coll_facing = (s8)(e->posture.facing < 0 ? -1 : 1);
}

static void begin(World *w, Entity *e, u32 ecb_flags)
{
    MeleeExt *x = melee_ext(e);
    x->coll_last = x->coll_cur;              // CollData.last_pos
    x->coll_cur = e->posture.pos;            // CollData.cur_pos
    load_ecb(w, e, ecb_flags);
    x->env_flags = 0;
}

bool melee_env_ground(World *w, Entity *e, MeleeGround mode, u32 ecb_flags)
{
    MeleeExt *x = melee_ext(e);
    MeleeCollOracle o;
    begin(w, e, ecb_flags);
    bool on;
    if (fed(w, e, &o)) {
        // The trace's `ground` is ground/air; a teeter snap leaves the fighter grounded but
        // reports no floor contact, with Collide_Edge (ref: mpcoll.c:mpColl_8004ACE4, flags 1).
        // A floor contact counts even when a script already made the fighter airborne this frame
        // (DownBound: the ground move still finds the floor, env_flags says so).
        on = (o.ground != 0 || (o.env_flags & (MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG))) &&
             !(o.env_flags & MELEE_COLLIDE_EDGE);
    } else {
        on = resolve_ground(w, e, mode);
    }
    e->posture.pos = x->coll_cur;
    contact(w, e, on, false);
    return on;
}

// Fighter attribute x17C (the stomp check's height), noted for the lab's chart only while an item can be landed on: with none the
// check decides nothing, and the read would show in every air state's chart
static f32 stomp_height(const World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *it = &w->entities[i];
        if (it->kind == SM_KIND_ARTICLE && it->game == SM_GAME_MELEE && melee_citem(it)->stompable) return ATTR(w, e, x17C);
    }
    return ftCo_DatAttrs_x17C(melee_attr(w, e));
}

// ref: ft_0819.c:ft_800819A8 (Fighter_procHitlag) / ft_80081938 (its spawn): the ECB bottom's span where the frame starts
void melee_stomp_begin(const World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    x->stomp_prev[0] = e->coll.diamond.left + x->coll_cur.x;
    x->stomp_prev[1] = e->coll.diamond.right + x->coll_cur.x;
    x->stomp_prev[2] = e->posture.pos.y + stomp_height(w, e);
}

// ref: lb_0146.c:lb_80014638 — the fighter's ECB bottom, moved from `a` (shifted by the item's own move) to `b`, crossed the item's
// top going down within its span
static bool stomp_crosses(const f32 a0[3], const f32 b[3], const f32 box[5])
{
    f32 a[3] = { a0[0] + box[0], a0[1] + box[0], a0[2] + box[1] };
    if (a[2] < b[2]) return false;
    if (a[2] < box[4] || b[2] > box[4]) return false;
    f32 d = b[2] - a[2];
    f32 t = (d < 0.0F ? -d : d) < 0.01F ? 1.0F : (box[4] - a[2]) / d;
    if (t * (b[0] - a[0]) + a[0] > box[3]) return false;
    if (t * (b[1] - a[1]) + a[1] < box[2]) return false;
    return true;
}

// ref: ft_0819.c:ft_80081A00 — after an air collision: every item that can be stepped on (xDD0_flag.b0) whose top the ECB bottom
// crossed takes the fighter (xCFC, xCD0, xCB0) and the fighter bounces off (ftCo_800C703C: self_vel eased from (vx, x6D0) over x6CC
// frames); the collision then counts as no landing. Not while out of play (Fighter.x2219_b1) or under x2223_b4 (the hazard flag,
// melee.pikachu.zip-flags).
static bool stomp_check(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    if (x->h.dead) return false;   // x2219_b1
    x->stomp_cur[0] = e->coll.diamond.left + x->coll_cur.x;
    x->stomp_cur[1] = e->coll.diamond.right + x->coll_cur.x;
    x->stomp_cur[2] = e->posture.pos.y + stomp_height(w, e);
    bool hit = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *it = &w->entities[i];
        if (it->kind != SM_KIND_ARTICLE || it->game != SM_GAME_MELEE || !melee_item(it)->stompable) continue;
        MeleeItem *m = melee_item(it);
        if (!stomp_crosses(x->stomp_prev, x->stomp_cur, m->stomp_box)) continue;
        m->stomp_dir = it->posture.pos.x > e->posture.pos.x ? -1.0F : 1.0F;
        m->stomper = (s32)entity_index(w, e) + 1;
        m->src_port = e->fighter.port;
        hit = true;
    }
    if (!hit) return false;
    const u8 *cd = melee_common(w);
    x->xA4 = v3(e->kin.ch[KIN_SELF].x, ftCommonData_x6D0(cd), 0.0F);
    x->stomp_total = x->stomp_left = ftCommonData_x6CC(cd);
    return true;
}

bool melee_env_air(World *w, Entity *e, u32 air_flags, bool land_platforms)
{
    return melee_env_air_ecb(w, e, air_flags, land_platforms, MELEE_ECB_NO_PAD | 2);   // mpColl_LoadECB: flags 6
}

bool melee_env_air_ecb(World *w, Entity *e, u32 air_flags, bool land_platforms, u32 ecb_flags)
{
    MeleeExt *x = melee_ext(e);
    MeleeCollOracle o;
    // ref: ft_081B.c:ft_80081DD4 / 80081F2C / 80082084: while an SDI nudge is allowed (hitlag of a
    // hit) the move stays airborne (mpColl_800477E0: flags 1)
    if (x->h.allow_sdi) air_flags = MELEE_AIR_STAY_AIRBORNE;
    set_coll_facing(e, air_flags);
    begin(w, e, ecb_flags);
    bool landed;
    if (fed(w, e, &o)) {
        landed = o.ground != 0;
    } else {
        landed = resolve_air(w, e, air_flags, land_platforms);
    }
    e->posture.pos = x->coll_cur;
    contact(w, e, landed, true);
    if (stomp_check(w, e)) return false;
    return landed;
}

// A move with a fixed ECB instead of the bones' (ref: mpcoll.c:mpColl_80042C58: the desired ECB
// is the box as given, no lock or sanitizing), for moves whose body is a ball (Rollout).
static void begin_box(Entity *e, const Diamond *box)
{
    MeleeExt *x = melee_ext(e);
    x->coll_last = x->coll_cur;
    x->coll_cur = e->posture.pos;
    x->ecb_desired = *box;
    x->env_flags = 0;
}

bool melee_env_ground_box(World *w, Entity *e, MeleeGround mode, const Diamond *box)
{
    MeleeExt *x = melee_ext(e);
    MeleeCollOracle o;
    begin_box(e, box);
    bool on;
    if (fed(w, e, &o))
        on = (o.ground != 0 || (o.env_flags & (MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG))) &&
             !(o.env_flags & MELEE_COLLIDE_EDGE);
    else
        on = resolve_ground(w, e, mode);
    e->posture.pos = x->coll_cur;
    contact(w, e, on, false);
    return on;
}

bool melee_env_air_box(World *w, Entity *e, u32 air_flags, bool land_platforms, const Diamond *box)
{
    MeleeExt *x = melee_ext(e);
    MeleeCollOracle o;
    set_coll_facing(e, air_flags);
    begin_box(e, box);
    bool landed = fed(w, e, &o) ? o.ground != 0 : resolve_air(w, e, air_flags, land_platforms);
    e->posture.pos = x->coll_cur;
    contact(w, e, landed, true);
    if (stomp_check(w, e)) return false;
    return landed;
}

// ref: ft_081B.c:ft_80081B38 (ECB source and default shape), then ft_80082A68 (is there a floor
// within 10 units below the spawn point?)
void melee_env_spawn(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    x->ecb_lock = 0;
    x->ecb_locked = 0;
    x->coll_cur = x->coll_last = e->posture.pos;
    x->env_flags = 0;
    x->coll_facing = -1;                  // mpColl_SetECBSource_JObj
    x->ledge_left = x->ledge_right = -1;
    e->coll.floor_line = -1;
    e->coll.floor_normal = (Vec2){ 0.0F, 1.0F };
    // mpColl_SetECBSource_JObj: the first shape
    Diamond d0 = { .top = 8.0F, .bottom = 0.0F, .side_y = 4.0F, .left = -4.0F, .right = 4.0F };
    e->coll.diamond = e->coll.diamond_prev = x->ecb_desired = d0;
    // ft_80082A68
    x->coll_cur = e->posture.pos;
    x->coll_last = x->coll_cur;
    x->coll_last.y += 10.0F;
    x->coll_cur.y -= 10.0F;
    load_ecb(w, e, MELEE_ECB_NO_PAD | 2);
    Vec3 keep = e->posture.pos;
    bool landed = resolve_air(w, e, 0, true);
    e->posture.pos = landed ? x->coll_cur : keep;
    if (landed) melee_land(w, e);
    else melee_to_air(e);
}
