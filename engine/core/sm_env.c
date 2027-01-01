// sm_env.c — the core swept-diamond environment resolver (sm_env.h, ARCHITECTURE §2.7).
//
// Written from SSB64's map-collision code as the specification (decomp src/mp/mpprocess.c,
// mpcollision.c, mpcommon.c); `ref:` comments name the function each piece reproduces. The
// structure is ours: one crossing test and one projection for all four line kinds (each kind
// is a rotation/mirror of the floor case), one wall routine for both walls, and the ground and
// air procedures written against the core Stage and CollState. Game differences go through
// EnvRules.
#include "sm_env.h"

#include "sm_sim.h"

#define EPS 0.001F        // SSB64's crossing/projection tolerance (units)
#define FAR 65536.0F
#define MAX_WALLS 5       // walls collected per test (64: sMPProcessMultiWallCollideLineIDs)
#define MAX_SUBSTEPS 64   // guard for absurd deltas; 64 needs at most 11

// --- geometry primitives --------------------------------------------------------------------

// Each line kind has a frame: u along the surface, v along its outward normal, so every kind
// is "a floor" in its own frame. The maps are rotations/mirrors, so they are exact in f32.
static inline Vec2 to_frame(u8 kind, Vec2 p)
{
    switch (kind) {
    case SM_LINE_FLOOR: return p;
    case SM_LINE_CEIL: return (Vec2){ p.x, -p.y };
    case SM_LINE_RWALL: return (Vec2){ p.y, p.x };
    default: return (Vec2){ p.y, -p.x }; // SM_LINE_LWALL
    }
}

static inline Vec2 from_frame(u8 kind, Vec2 q)
{
    switch (kind) {
    case SM_LINE_FLOOR: return q;
    case SM_LINE_CEIL: return (Vec2){ q.x, -q.y };
    case SM_LINE_RWALL: return (Vec2){ q.y, q.x };
    default: return (Vec2){ -q.y, q.x };
    }
}

static inline bool is_fc(u8 kind) { return kind == SM_LINE_FLOOR || kind == SM_LINE_CEIL; }
static inline f32 minf(f32 a, f32 b) { return a < b ? a : b; }
static inline f32 maxf(f32 a, f32 b) { return a < b ? b : a; }
static inline Vec2 v2(f32 x, f32 y) { return (Vec2){ x, y }; }

// Does the move d1 -> d2 cross segment s1-s2 from its open side (v >= 0 side) into its solid
// side? All in the line's frame; the segment is not level (s1.y != s2.y).
// ref: mpcollision.c:mpCollisionCheckFloorSurfaceTilt (Ceil/RWall/LWall variants are its mirrors)
static bool cross_tilt(Vec2 s1, Vec2 s2, Vec2 d1, Vec2 d2, Vec2 *out)
{
    f32 sdu = s2.x - s1.x, sdv = s2.y - s1.y;
    f32 ddu = d1.x - d2.x, ddv = d1.y - d2.y;
    f32 vnear = minf(s1.y, s2.y), vfar = maxf(s1.y, s2.y);
    f32 unear = minf(s1.x, s2.x), ufar = maxf(s1.x, s2.x);

    if (sdu == 0.0F) return false; // degenerate (the game halts on these)
    if (ddv > 0.0F) {
        if (vfar + EPS < d2.y || d1.y < vnear - EPS) return false;
    } else if (vfar + EPS < d1.y || d2.y < vnear - EPS) {
        return false;
    }
    if (ddu > 0.0F) {
        if (ufar < d2.x || d1.x < unear) return false;
    } else if (ufar < d1.x || d2.x < unear) {
        return false;
    }
    // The end must be inside the solid side.
    if (d2.y - (s1.y + ((d2.x - s1.x) / sdu) * sdv) > -EPS) return false;

    f32 l1 = s1.y + ((d1.x - s1.x) / sdu) * sdv;
    if (d1.y - l1 < EPS) {
        // Start on the surface (within tolerance): the hit is the start. Start below: no hit.
        if (-EPS < d1.y - l1 && d1.x <= ufar && unear <= d1.x) {
            *out = v2(d1.x, l1);
            return true;
        }
        return false;
    }
    f32 vdu = s1.x - d1.x, vdv = s1.y - d1.y;
    f32 num = (ddv * vdu) - (ddu * vdv);
    f32 scale = (sdv * ddu) - (sdu * ddv);
    f32 t = num / scale;
    if (t < 0.0F) {
        if (t < -EPS) return false;
        num = 0.0F;
    } else if (t > 1.0F) {
        if (t > 1.001F) return false;
        num = scale;
    }
    f32 t2 = ((sdu * vdv) - (sdv * vdu)) / scale;
    if (t2 < -EPS || t2 > 1.001F) return false;
    f32 inv = 1.0F / scale;
    *out = v2(s1.x + num * sdu * inv, s1.y + num * sdv * inv);
    return true;
}

// Level segment at v = sv from u1 to u2, crossed by a move going into the solid (d2.y < d1.y).
// ref: mpcollision.c:mpCollisionCheckFCSurfaceFlat / mpCollisionCheckLRSurfaceFlat
static bool cross_flat(f32 u1, f32 u2, f32 sv, Vec2 d1, Vec2 d2, Vec2 *out)
{
    f32 ddv = d1.y - d2.y, ddu = d1.x - d2.x;
    if (sv - EPS > d1.y || d2.y >= sv) return false;
    f32 unear = minf(u1, u2), ufar = maxf(u1, u2);
    if (ddu > 0.0F) {
        if (ufar < d2.x || d1.x < unear) return false;
    } else if (ufar < d1.x || d2.x < unear) {
        return false;
    }
    f32 u = (((sv - d1.y) / ddv) * ddu) + d1.x;
    if (u < unear || u > ufar) return false;
    *out = v2(u, sv);
    return true;
}

typedef struct Hit { s32 line, seg; Vec2 p; } Hit;

// Nearest crossing (by distance along the kind's normal axis from a) of the move a -> b with
// any line of `kind`. The caller filters the winner; a rejected nearest hit is not replaced by
// the next one, as in the game.
// ref: mpcollision.c:mpCollisionCheck{Floor,Ceil,RWall,LWall}LineCollisionSame
typedef struct Env Env;
static Vec2 remap_start(const Env *v, s32 line, Vec2 a);

// `rv`: a move from last frame's position (the first sub-step's prev -> pos), whose start each
// line carries with its own movement this frame (EnvRules.remap); NULL for a probe of the present.
// A ceiling segment's lean against a slope `steep` (> 0: EnvRules.ceil_side_slope; SIDE_ANY: any slope): 0 not steeper (or flat,
// or not a ceiling), +1 steeper and leaning so that it stops a move to the right (its normal points left: a left-facing wall,
// SM_LINE_LWALL), -1 the mirror.
#define SIDE_ANY (-1.0F)
static s32 steep_ceil(const Stage *st, s32 l, s32 s, f32 steep)
{
    if (steep == 0.0F || st->lines[l].kind != SM_LINE_CEIL) return 0;
    Vec2 a = stage_line_vert(st, l, s), b = stage_line_vert(st, l, s + 1);
    f32 dx = b.x - a.x, dy = b.y - a.y;
    if (dx == 0.0F || dy == 0.0F || (steep > 0.0F && sm_absf(dy) <= steep * sm_absf(dx))) return 0;
    return (dy / dx) < 0.0F ? 1 : -1;
}

// sweep_ex's ceiling filter: STEEP_SKIP leaves out the ceiling segments steeper than `steep`, STEEP_L / STEEP_R takes only those
// leaning as a left- / right-facing wall (steep_ceil).
enum { STEEP_ANY = 0, STEEP_SKIP, STEEP_L, STEEP_R };

static bool sweep_ex(const Stage *st, u8 kind, Vec2 a0, Vec2 b, Hit *hit, const Env *rv, bool skip_pass, f32 steep, s32 steep_mode)
{
    f32 best = FAR * FAR;
    bool found = false;
    bool fc = is_fc(kind);
    for (s32 l = 0; l < st->nlines; l++) {
        const StageLine *ln = &st->lines[l];
        if (ln->kind != kind) continue;
        const StageObject *ob = &st->objects[ln->object];
        if (ob->flags & SM_OBJ_OFF) continue;
        // A translated object is tested in its own frame (base vertices, the query shifted); one
        // with a linear part in world space, without the cull.
        bool lin = stage_obj_linear(ob);
        Vec2 o = lin ? v2(0.0F, 0.0F) : ob->offset;
        Vec2 a = rv ? remap_start(rv, l, a0) : a0;
        Vec2 la = v2(a.x - o.x, a.y - o.y), lb = v2(b.x - o.x, b.y - o.y);
        f32 ca = fc ? la.y : la.x, cb = fc ? lb.y : lb.x;
        if (!lin && (ln->lo > maxf(ca, cb) + EPS || ln->hi < minf(ca, cb) - EPS)) continue; // cull
        Vec2 d1 = to_frame(kind, la), d2 = to_frame(kind, lb);
        for (s32 s = 0; s < ln->nverts - 1; s++) {
            Vec2 w1 = st->verts[ln->v0 + s].pos, w2 = st->verts[ln->v0 + s + 1].pos;
            if (lin) { w1 = stage_obj_point(ob, w1); w2 = stage_obj_point(ob, w2); }
            if (skip_pass && (stage_line_flags(st, l, s) & SM_SURF_PASS)) continue;
            if (steep_mode != STEEP_ANY) {
                s32 k = steep_ceil(st, l, s, steep);
                if (steep_mode == STEEP_SKIP ? k != 0 : k != (steep_mode == STEEP_L ? 1 : -1)) continue;
            }
            Vec2 s1 = to_frame(kind, w1), s2 = to_frame(kind, w2);
            Vec2 q;
            bool ok = (s1.y == s2.y) ? (d2.y < d1.y && cross_flat(s1.x, s2.x, s1.y, d1, d2, &q))
                                     : cross_tilt(s1, s2, d1, d2, &q);
            if (!ok) continue;
            f32 dist = sm_absf(q.y - d1.y);
            if (dist >= best) continue;
            best = dist;
            found = true;
            Vec2 p = from_frame(kind, q);
            hit->line = l;
            hit->seg = s;
            hit->p = v2(p.x + o.x, p.y + o.y);
        }
    }
    return found;
}
static bool sweep(const Stage *st, u8 kind, Vec2 a0, Vec2 b, Hit *hit, const Env *rv) { return sweep_ex(st, kind, a0, b, hit, rv, false, 0.0F, STEEP_ANY); }

// project_slop for a line whose object has a linear part: the same on its world vertices.
static bool project_world(const Stage *st, s32 l, Vec2 p, f32 *dist, s32 *seg, f32 slop)
{
    const StageLine *ln = &st->lines[l];
    bool fc = is_fc(ln->kind);
    f32 pa = fc ? p.x : p.y, pc = fc ? p.y : p.x;
    Vec2 v0 = stage_line_vert(st, l, 0), vn = stage_line_vert(st, l, ln->nverts - 1);
    f32 a0 = fc ? v0.x : v0.y, a1 = fc ? vn.x : vn.y;
    f32 nearv = minf(a0, a1), farv = maxf(a0, a1);
    if (pa <= nearv - slop || farv + slop <= pa) return false;
    if (pa <= nearv) pa = nearv;
    else if (farv <= pa) pa = farv;
    s32 s = 0;
    Vec2 va = v0, vb = stage_line_vert(st, l, 1);
    for (; s < ln->nverts - 2; s++) {
        f32 x1 = fc ? va.x : va.y, x2 = fc ? vb.x : vb.y;
        if ((x1 <= pa && pa <= x2) || (x2 <= pa && pa <= x1)) break;
        va = vb;
        vb = stage_line_vert(st, l, s + 2);
    }
    f32 sa = fc ? va.x : va.y, sb = fc ? vb.x : vb.y;
    f32 ca = fc ? va.y : va.x, cb = fc ? vb.y : vb.x;
    if (dist) *dist = (ca + ((pa - sa) / (sb - sa)) * (cb - ca)) - pc;
    if (seg) *seg = s;
    return true;
}

// Distance from p to the line across its normal axis (y for floors/ceilings, x for walls):
// positive when the line is above/right of p. p must lie within the line's extent along it
// (0.001 slack, then clamped). ref: mpcollision.c:mpCollisionGetFCCommon / mpCollisionGetLRCommon
static bool project_slop(const Stage *st, s32 l, Vec2 p, f32 *dist, s32 *seg, f32 slop)
{
    const StageLine *ln = &st->lines[l];
    bool fc = is_fc(ln->kind);
    const StageObject *ob = &st->objects[ln->object];
    if (ob->flags & SM_OBJ_OFF) return false;
    if (stage_obj_linear(ob)) return project_world(st, l, p, dist, seg, slop);
    Vec2 o = ob->offset;
    f32 pa = fc ? p.x - o.x : p.y - o.y, pc = fc ? p.y - o.y : p.x - o.x;
    const StageVertex *v = &st->verts[ln->v0];
    f32 a0 = fc ? v[0].pos.x : v[0].pos.y, a1 = fc ? v[ln->nverts - 1].pos.x : v[ln->nverts - 1].pos.y;
    f32 nearv = minf(a0, a1), farv = maxf(a0, a1);
    if (pa <= nearv - slop || farv + slop <= pa) return false;
    if (pa <= nearv) pa = nearv;
    else if (farv <= pa) pa = farv;
    s32 s = 0;
    for (; s < ln->nverts - 2; s++) {
        f32 x1 = fc ? v[s].pos.x : v[s].pos.y, x2 = fc ? v[s + 1].pos.x : v[s + 1].pos.y;
        if ((x1 <= pa && pa <= x2) || (x2 <= pa && pa <= x1)) break;
    }
    f32 sa = fc ? v[s].pos.x : v[s].pos.y, sb = fc ? v[s + 1].pos.x : v[s + 1].pos.y;
    f32 ca = fc ? v[s].pos.y : v[s].pos.x, cb = fc ? v[s + 1].pos.y : v[s + 1].pos.x;
    if (dist) *dist = (ca + ((pa - sa) / (sb - sa)) * (cb - ca)) - pc;
    if (seg) *seg = s;
    return true;
}

// Project within the rules' line-end slop (the core's EPS by default).
#define PROJECT(st_, l_, p_, d_, s_) project_slop((st_), (l_), (p_), (d_), (s_), v->slop)

// Outward unit normal of a segment. ref: mpcollision.c:mpCollisionGetFCAngle / mpCollisionGetLRAngle
static Vec2 seg_normal(const Stage *st, s32 l, s32 s)
{
    const StageLine *ln = &st->lines[l];
    Vec2 a = st->verts[ln->v0 + s].pos, b = st->verts[ln->v0 + s + 1].pos;
    const StageObject *ob = &st->objects[ln->object];
    if (stage_obj_linear(ob)) { a = stage_obj_point(ob, a); b = stage_obj_point(ob, b); }
    Vec2 n;
    switch (ln->kind) {
    case SM_LINE_FLOOR: n = (b.y == a.y) ? v2(0.0F, 1.0F) : v2(-(b.y - a.y) / (b.x - a.x), 1.0F); break;
    case SM_LINE_CEIL: n = (b.y == a.y) ? v2(0.0F, -1.0F) : v2((b.y - a.y) / (b.x - a.x), -1.0F); break;
    case SM_LINE_RWALL: n = (b.x == a.x) ? v2(1.0F, 0.0F) : v2(1.0F, -(b.x - a.x) / (b.y - a.y)); break;
    default: n = (b.x == a.x) ? v2(-1.0F, 0.0F) : v2(-1.0F, (b.x - a.x) / (b.y - a.y)); break;
    }
    f32 len = sm_sqrtf(n.x * n.x + n.y * n.y);
    return v2(n.x / len, n.y / len);
}

static inline bool line_ok(const Stage *st, s32 l) { return l >= 0 && l < st->nlines; }
static inline s32 line_kind(const Stage *st, s32 l) { return line_ok(st, l) ? st->lines[l].kind : -1; }
// The line linked at a line's low / high end (EnvRules.line_link, else StageLine.prev / next).
static inline s32 line_link(const World *w, const EnvRules *r, const Stage *st, s32 l, bool high)
{
    // a runtime piece's lines link inside their own box (sm_piece.h): no game's link data covers them
    if (r && r->line_link && stage_line_own(st, l)) return r->line_link(w, st, l, high);
    return high ? st->lines[l].next : st->lines[l].prev;
}
#define LINK(v_, l_, high_) line_link((v_)->w, (v_)->r, (v_)->st, (l_), (high_))

// --- resolver state -------------------------------------------------------------------------

struct Env {
    World *w;
    const Stage *st;
    const EnvRules *r;
    Entity *e;
    CollState *c;
    Vec2 prev;          // this sub-step's start position
    Diamond dprev;      // body shape at prev
    Vec2 pos;           // working position
    bool end;           // stop sub-stepping (64 is_coll_end)
    u32 touched;        // walls met this sub-step (64 mask_unk)
    u32 hug, pushed;    // air sub-step: walls whose side-point sweep crossed them / that pushed the body (SM_COLL_*WALL_HUG)
    u32 air_flags;
    f32 slop;           // line-end slop for projections (EnvRules.line_slop)
    s32 walls[MAX_WALLS];
    s32 nwalls;
    bool remap;         // this sub-step's moves start from last frame (the first): EnvRules.remap applies
    bool left_floor;    // a ground step ran off its floor's end (not stopped by a wall): the sub-steps still to come are made at once
};

static Vec2 remap_start(const Env *v, s32 line, Vec2 a)
{
    return v && v->remap && v->r->remap && stage_line_own(v->st, line) ? v->r->remap(v->w, v->st, line, a) : a;
}
#define RV(v_) ((v_)->remap ? (v_) : NULL)

// A ceiling sweep under EnvRules.ceil_side_slope: `mode` STEEP_SKIP for the top point (the steep segments left out),
// STEEP_L / STEEP_R for a side point (every sloped segment leaning that way).
static bool sweep_ceil(const Env *v, Vec2 a, Vec2 b, Hit *hit, const Env *rv, s32 mode)
{
    f32 k = v->r->ceil_side_slope;
    if (!(k > 0.0F)) return sweep_ex(v->st, SM_LINE_CEIL, a, b, hit, rv, false, 0.0F, STEEP_ANY);
    return sweep_ex(v->st, SM_LINE_CEIL, a, b, hit, rv, false, mode == STEEP_SKIP ? k : SIDE_ANY, mode);
}

// Diamond points.
static inline Vec2 pt_bottom(Vec2 p, const Diamond *d) { return v2(p.x, p.y + d->bottom); }
static inline Vec2 pt_top(Vec2 p, const Diamond *d) { return v2(p.x, p.y + d->top); }
// The side point that meets a wall of this kind: a LWALL (facing left) meets the right point.
static inline Vec2 pt_side(u8 wall, Vec2 p, const Diamond *d)
{
    return v2(p.x + (wall == SM_LINE_LWALL ? d->right : d->left), p.y + d->side_y);
}
// +1 when a wall of this kind limits x from above (LWALL), -1 from below (RWALL).
static inline f32 wall_sign(u8 wall) { return wall == SM_LINE_LWALL ? 1.0F : -1.0F; }
static inline f32 half_width(u8 wall, const Diamond *d) { return wall == SM_LINE_LWALL ? d->right : -d->left; }
static inline u32 wall_bit(u8 wall) { return wall == SM_LINE_LWALL ? SM_COLL_LWALL : SM_COLL_RWALL; }
static inline u32 hug_bit(u8 wall) { return wall == SM_LINE_LWALL ? SM_COLL_LWALL_HUG : SM_COLL_RWALL_HUG; }

// Distance to add to put a point on a floor (EnvRules.floor_offset above it).
static inline f32 floor_dy(const Env *v, f32 dist) { return v->r->floor_offset != 0.0F ? dist + v->r->floor_offset : dist; }

static void set_floor_surface(Env *v, s32 line, s32 seg)
{
    const StageVertex *sv = stage_line_surf(v->st, line, seg);
    v->c->floor_flags = stage_line_flags(v->st, line, seg);
    v->c->floor_material = sv->material;
    s32 piece = v->w ? stage_line_piece(v->st, line) : -1;
    if (piece >= 0) {
        // a runtime piece's top: its shared material in the body's game's ids (sm_piece.h)
        u32 m = v->w->pieces.p[piece].material;
        v->c->floor_material = v->r->material_in ? v->r->material_in(m) : 0u;
    }
    v->c->floor_normal = seg_normal(v->st, line, seg);
}

// Floor below the bottom point, for airborne bodies and after leaving the ground.
// ref: mpprocess.c:mpProcessSetCollProjectFloorID
static void project_floor(Env *v)
{
    CollState *c = v->c;
    Vec2 b = pt_bottom(v->pos, &c->diamond);
    s32 best = -1, bseg = 0;
    f32 bdist = FAR * FAR, gdist = 0.0F;
    // ref: mpcollision.c:mpCollisionCheckProjectFloor
    for (s32 l = 0; l < v->st->nlines; l++) {
        const StageLine *ln = &v->st->lines[l];
        if (ln->kind != SM_LINE_FLOOR) continue;
        const StageObject *ob = &v->st->objects[ln->object];
        if (ob->flags & SM_OBJ_OFF) continue;
        bool lin = stage_obj_linear(ob);
        Vec2 o = lin ? v2(0.0F, 0.0F) : ob->offset;
        Vec2 p = v2(b.x - o.x, b.y - o.y);
        if (!lin && ln->lo > p.y) continue;
        const StageVertex *vv = &v->st->verts[ln->v0];
#define PV(k_) (lin ? stage_obj_point(ob, vv[(k_)].pos) : vv[(k_)].pos)
        f32 x1 = PV(0).x, x2 = PV(ln->nverts - 1).x;
        if (!((x1 <= p.x && x2 >= p.x) || (x2 <= p.x && x1 >= p.x))) continue;
        s32 s = 0;
        for (; s < ln->nverts - 2; s++) {
            f32 a = PV(s).x, bb = PV(s + 1).x;
            if ((a <= p.x && bb >= p.x) || (bb <= p.x && a >= p.x)) break;
        }
        Vec2 s1 = PV(s), s2 = PV(s + 1);
#undef PV
        f32 fy = s1.y + ((p.x - s1.x) / (s2.x - s1.x)) * (s2.y - s1.y);
        f32 d = fy - p.y;
        if (fy <= p.y && sm_absf(d) < bdist) {
            best = l;
            bseg = s;
            bdist = sm_absf(d);
            gdist = d;
        }
    }
    c->floor_line = best;
    if (best >= 0) {
        c->floor_dist = gdist;
        set_floor_surface(v, best, bseg);
    }
}

// --- walls ----------------------------------------------------------------------------------

static void add_wall(Env *v, s32 line)
{
    for (s32 i = 0; i < v->nwalls; i++)
        if (v->walls[i] == line) return;
    if (v->nwalls < MAX_WALLS) v->walls[v->nwalls++] = line;
}

// Collect the walls of one kind the diamond moved into this sub-step: its facing side point,
// bottom and top swept, plus its two current lower/upper edges. Grounded bodies ignore the
// wall hanging from their own floor's end on that side; airborne ones also pick up a wall
// whose ceiling/floor corner the side point went through.
// ref: mpprocess.c:mpProcessCheckTestLWallCollision (ground), ..AdjNew (air), R mirrors
static bool wall_test(Env *v, u8 kind, bool air)
{
    const Stage *st = v->st;
    const Diamond *d = &v->c->diamond, *dp = &v->dprev;
    bool left = kind == SM_LINE_LWALL;
    Hit h, h2;
    s32 excl = -1;
    v->nwalls = 0;
    if (air) {
        v->touched &= ~wall_bit(kind);
    } else if (line_ok(st, v->c->floor_line)) {
        excl = left ? LINK(v, v->c->floor_line, false) : LINK(v, v->c->floor_line, true);
    }
    Vec2 sp = pt_side(kind, v->prev, dp), sc = pt_side(kind, v->pos, d);
    Vec2 bp = pt_bottom(v->prev, dp), bc = pt_bottom(v->pos, d);
    Vec2 tp = pt_top(v->prev, dp), tc = pt_top(v->pos, d);
    const Vec2 segs[5][2] = { { sp, sc }, { bp, bc }, { tp, tc }, { bc, sc }, { tc, sc } };
    for (s32 i = 0; i < 5; i++)
        if (sweep(st, kind, segs[i][0], segs[i][1], &h, i < 3 ? RV(v) : NULL) && h.line != excl) {
            add_wall(v, h.line);
            if (air && i == 0) v->hug |= hug_bit(kind);   // ref: melee mpcoll.c:mpColl_80044E10_RightWall (Collide_RightWallHug)
        }

    if (air) {
        // Side point through a ceiling whose end on this side turns down into such a wall.
        if (sweep_ceil(v, sp, sc, &h, RV(v), STEEP_SKIP)) {
            s32 e = left ? LINK(v, h.line, false) : LINK(v, h.line, true);
            if (line_kind(st, e) == kind &&
                (!sweep_ceil(v, tp, tc, &h2, RV(v), STEEP_SKIP) || h2.line != h.line) &&
                (!sweep_ceil(v, tc, sc, &h2, NULL, STEEP_SKIP) || h2.line != h.line))
                add_wall(v, e);
        }
        // Side point through a sloped ceiling leaning this way, or inside one by no more than this sub-step's move (its rise across the
        // slope) and a unit, or by any amount when last tick's place was outside but for 3 units (the shape growing into it: the sweep
        // starts from this tick's shape): a wall to it (EnvRules.ceil_side_slope;
        // every slope, not only the steep ones the top leaves alone: past a steep segment the top is above the next, shallower one,
        // FD's lines 3 and 2, and the side point is what meets it).
        if (v->r->ceil_side_slope > 0.0F) {
            if (sweep_ceil(v, sp, sc, &h, RV(v), left ? STEEP_L : STEEP_R)) {
                add_wall(v, h.line);
                v->hug |= hug_bit(kind);
            }
            {
                f32 depth = sm_absf(v->pos.x - v->prev.x) + sm_absf(v->pos.y - v->prev.y) / v->r->ceil_side_slope + 1.0F, s = wall_sign(kind);
                for (s32 l = 0; l < st->nlines; l++) {
                    const StageLine *ln = &st->lines[l];
                    if (ln->kind != SM_LINE_CEIL || (st->objects[ln->object].flags & SM_OBJ_OFF)) continue;
                    for (s32 k = 0; k < ln->nverts - 1; k++) {
                        if (steep_ceil(st, l, k, SIDE_ANY) != (left ? 1 : -1)) continue;
                        Vec2 a = stage_line_vert(st, l, k), b = stage_line_vert(st, l, k + 1);
                        if (sc.y < minf(a.y, b.y)) continue;
                        f32 in;
                        if (sc.y <= maxf(a.y, b.y)) in = s * (sc.x - (a.x + ((sc.y - a.y) / (b.y - a.y)) * (b.x - a.x)));
                        else if (sp.y <= maxf(a.y, b.y)) in = s * (sc.x - (a.y > b.y ? a.x : b.x));   // (risen past its upper end: that corner)
                        else continue;
                        // (or the side point was at most the shape's growth inside it last tick, however far this move went: a fast
                        // Quick Attack under FD's edge, 11 a tick, with the shape 1.1 wider)
                        f32 in0 = FAR;
                        if (sp.y >= minf(a.y, b.y) && sp.y <= maxf(a.y, b.y)) in0 = s * (sp.x - (a.x + ((sp.y - a.y) / (b.y - a.y)) * (b.x - a.x)));
                        if (in > 0.0F && (in <= depth || in0 <= 3.0F)) add_wall(v, l);
                    }
                }
            }
        }
        // Side point through a solid floor whose end on this side turns down into such a wall.
        if (sweep(st, SM_LINE_FLOOR, sp, sc, &h, RV(v)) && !(stage_line_flags(st, h.line, h.seg) & SM_SURF_PASS)) {
            s32 e = left ? LINK(v, h.line, false) : LINK(v, h.line, true);
            if (line_kind(st, e) == kind &&
                (!sweep(st, SM_LINE_FLOOR, bp, bc, &h2, RV(v)) || h2.line != h.line) &&
                (!sweep(st, SM_LINE_FLOOR, bc, sc, &h2, NULL) || h2.line != h.line))
                add_wall(v, e);
        }
    }
    if (v->nwalls) v->c->mask_curr |= wall_bit(kind);
    return v->nwalls != 0;
}

// Push the diamond out of the collected walls: the tightest x limit over each wall's ends,
// its crossings with the diamond's bottom/side/top, and its vertices against the diamond's edges.
// ref: mpprocess.c:mpProcessRunLWallCollision / ..AdjNew, R mirrors
static void wall_run(Env *v, u8 kind, bool air)
{
    const Stage *st = v->st;
    const Diamond *d = &v->c->diamond;
    CollState *c = v->c;
    f32 s = wall_sign(kind), hw = half_width(kind, d);
    f32 limit = s * FAR;
    s32 lline = -1, lseg = 0;
    f32 dist;
    s32 seg;
    // A body rising against a sloped ceiling met as a wall (wall_test) slides up along it by its whole move: the side point's
    // height is the start's plus the move's length along the segment (Smash 4: a launch up into FD's underside, 6.0 a tick
    // along it at 6.05 of speed, mech_ceil2_j471a3 501 .. 503; claim sm4sh.env.steep-ceiling-side). Not rising: stopped.
    if (air && v->pos.y > v->prev.y)
        for (s32 i = 0; i < v->nwalls; i++) {
            s32 l = v->walls[i];
            if (st->lines[l].kind != SM_LINE_CEIL) continue;
            const f32 ys = v->prev.y + d->side_y;
            for (s32 k = 0; k < st->lines[l].nverts - 1; k++) {
                if (steep_ceil(st, l, k, SIDE_ANY) != (kind == SM_LINE_LWALL ? 1 : -1)) continue;
                Vec2 a = stage_line_vert(st, l, k), b = stage_line_vert(st, l, k + 1);
                if (ys < minf(a.y, b.y) - 1.0F || ys > maxf(a.y, b.y)) continue;
                f32 tx = b.x - a.x, ty = b.y - a.y, tl = sm_sqrtf(tx * tx + ty * ty);
                if (ty < 0.0F) tx = -tx, ty = -ty;
                f32 mx = v->pos.x - v->prev.x, my = v->pos.y - v->prev.y;
                if (mx * tx + my * ty <= 0.0F) continue;
                v->pos.y = v->prev.y + sm_sqrtf(mx * mx + my * my) * (ty / tl);
                i = v->nwalls;
                break;
            }
        }
    f32 yb = v->pos.y + d->bottom, yc = v->pos.y + d->side_y, yt = v->pos.y + d->top;

#define TAKE(x_, l_, P_)                                                                            \
    do {                                                                                            \
        if (s * (x_) < s * limit && PROJECT(st, (l_), (P_), NULL, &seg)) { limit = (x_); lline = (l_); lseg = seg; } \
    } while (0)

    for (s32 i = 0; i < v->nwalls; i++) {
        s32 l = v->walls[i];
        if (st->lines[l].kind == SM_LINE_CEIL) {   // a sloped ceiling (wall_test): the side point's height on its segments leaning this way
            const StageLine *ln = &st->lines[l];
            for (s32 k = 0; k < ln->nverts - 1; k++) {
                if (steep_ceil(st, l, k, SIDE_ANY) != (kind == SM_LINE_LWALL ? 1 : -1)) continue;
                Vec2 a = stage_line_vert(st, l, k), b = stage_line_vert(st, l, k + 1);
                if (yc < minf(a.y, b.y)) continue;
                // (above the segment's upper end, the side point stops at that corner: the slide goes on along the wall above)
                f32 x = yc > maxf(a.y, b.y) ? (a.y > b.y ? a.x : b.x) - s * hw : a.x + ((yc - a.y) / (b.y - a.y)) * (b.x - a.x) - s * hw;
                if (s * x < s * limit) { limit = x; lline = l; lseg = k; }
            }
            continue;
        }
        Vec2 up = stage_line_end(st, l, true);
        if (up.y < yb) { // wall entirely below the body
            TAKE(up.x, l, up);
            continue;
        }
        Vec2 dn = stage_line_end(st, l, false);
        if (yt < dn.y) { // entirely above
            TAKE(dn.x, l, dn);
            continue;
        }
        const Vec2 pts[3] = { v2(v->pos.x, yb), pt_side(kind, v->pos, d), v2(v->pos.x, yt) };
        for (s32 k = 0; k < 3; k++) {
            if (PROJECT(st, l, pts[k], &dist, &seg)) {
                f32 x = v->pos.x + dist;
                if (s * x < s * limit) { limit = x; lline = l; lseg = seg; }
            }
        }
        for (s32 k = 0; k < st->lines[l].nverts; k++) {
            Vec2 vp = stage_line_vert(st, l, k);
            f32 x;
            if (yb <= vp.y && vp.y <= yc) x = vp.x - s * (((vp.y - yb) * hw) / (yc - yb));
            else if (yc <= vp.y && vp.y <= yt) x = vp.x - s * (((yt - vp.y) * hw) / (yt - yc));
            else continue;
            TAKE(x, l, vp);
        }
    }
#undef TAKE
    if (lline >= 0) {
        if (kind == SM_LINE_LWALL) { c->lwall_line = lline; c->lwall_normal = seg_normal(st, lline, lseg); }
        else { c->rwall_line = lline; c->rwall_normal = seg_normal(st, lline, lseg); }
    }
    if (s * v->pos.x > s * limit) {
        v->pos.x = limit;
        if (air) {
            c->mask_stat |= wall_bit(kind);
            v->pushed |= wall_bit(kind);
        }
    }
    if (air) v->touched |= wall_bit(kind);
}

// --- floor and ceiling corrections near walls -----------------------------------------------

// A grounded body whose side point pokes into a wall rising from (or near) its floor slides
// back along the floor until the side point touches the wall.
// ref: mpprocess.c:mpProcessRunFloorEdgeAdjust (+ Check/Adjust L and R)
static void floor_edge_adjust(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    const Diamond *d = &c->diamond;
    Hit h;
    f32 dist;
    s32 seg;
    for (s32 side = 0; side < 2; side++) {
        u8 kind = side == 0 ? SM_LINE_LWALL : SM_LINE_RWALL;
        if (!line_ok(st, c->floor_line)) return;
        f32 s = wall_sign(kind), hw = half_width(kind, d);
        s32 excl = side == 0 ? LINK(v, c->floor_line, false) : LINK(v, c->floor_line, true);
        if (!sweep(st, kind, pt_bottom(v->pos, d), pt_side(kind, v->pos, d), &h, NULL) || h.line == excl) continue;
        s32 ewall = h.line;
        Vec2 sp = pt_side(kind, v->pos, d);
        if (PROJECT(st, ewall, sp, NULL, NULL)) {
            Vec2 n = c->floor_normal;
            Vec2 from = v2(sp.x + 2.0F * (-s * n.y * hw), sp.y + 2.0F * (s * n.x * hw));
            if (sweep(st, kind, from, sp, &h, NULL)) {
                Vec2 q = v2(h.p.x - s * hw, v->pos.y + d->bottom);
                if (PROJECT(st, c->floor_line, q, &dist, &seg)) {
                    v->pos.y += dist;
                    v->pos.x = q.x;
                    set_floor_surface(v, c->floor_line, seg);
                }
            }
        } else {
            // Side point above the wall: find where the floor meets the wall's top corner.
            // (SSB64's right-side version overwrites its probe start and never hits; we use
            // the mirror of the left side. ref: mpProcessFloorEdgeRAdjust)
            Vec2 up = stage_line_end(st, ewall, true);
            up.x -= s * 2.0F;
            Vec2 to = v2(up.x - s * 2.0F * hw, up.y - 2.0F * (d->side_y - d->bottom));
            if (sweep(st, SM_LINE_FLOOR, up, to, &h, NULL)) {
                Vec2 q = v2(h.p.x, v->pos.y + d->bottom);
                if (PROJECT(st, c->floor_line, q, &dist, &seg)) {
                    v->pos.y += dist;
                    v->pos.x = q.x;
                    set_floor_surface(v, c->floor_line, seg);
                }
            }
        }
    }
}

// Same for a ceiling: the side point pokes into a wall hanging near the ceiling.
// ref: mpprocess.c:mpProcessRunCeilEdgeAdjust
static void ceil_edge_adjust(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    const Diamond *d = &c->diamond;
    Hit h;
    f32 dist;
    for (s32 side = 0; side < 2; side++) {
        u8 kind = side == 0 ? SM_LINE_LWALL : SM_LINE_RWALL;
        if (!line_ok(st, c->ceil_line)) return;
        f32 s = wall_sign(kind), hw = half_width(kind, d);
        s32 excl = side == 0 ? LINK(v, c->ceil_line, true) : LINK(v, c->ceil_line, false);
        if (!sweep(st, kind, pt_top(v->pos, d), pt_side(kind, v->pos, d), &h, NULL) || h.line == excl) continue;
        Vec2 sp = pt_side(kind, v->pos, d);
        Vec2 n = c->ceil_normal;
        Vec2 from = v2(sp.x + 2.0F * (s * n.y * hw), sp.y + 2.0F * (-s * n.x * hw));
        if (sweep(st, kind, from, sp, &h, NULL)) {
            Vec2 q = v2(h.p.x - s * hw, v->pos.y + d->top);
            s32 seg;
            if (PROJECT(st, c->ceil_line, q, &dist, &seg)) {
                v->pos.y += dist;
                v->pos.x = q.x;
                c->ceil_normal = seg_normal(st, c->ceil_line, seg);
            }
        }
    }
}

// --- floors ---------------------------------------------------------------------------------

// Snap the bottom point onto floor_line. Past its end: an inside corner (the line linked there
// is a wall rising on that side) pins the body to the corner; otherwise the body is left at the
// end's height, not on the floor (the caller applies its edge policy).
// ref: mpprocess.c:mpProcessCheckTestFloorCollisionNew, mpProcessSetCollideFloor
// A point past a floor line's end moves along the chain of floors linked there, one direction
// only (ref: melee mplib.c:mpLib_8004DD90_Floor); the slop applies only where no floor continues.
static s32 follow_links(const Env *v, s32 line, Vec2 b)
{
    const Stage *st = v->st;
    s32 dir = 0;
    for (int guard = 0; guard < 64; guard++) {
        s32 link = -1;
        if (b.x < stage_line_end(st, line, false).x && dir != 1) { link = LINK(v, line, false); dir = -1; }
        else if (b.x > stage_line_end(st, line, true).x && dir != -1) { link = LINK(v, line, true); dir = 1; }
        if (line_kind(st, link) != SM_LINE_FLOOR) break;
        line = link;
    }
    return line;
}

static bool floor_snap(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    const Diamond *d = &c->diamond;
    f32 dist;
    s32 seg = 0;
    c->mask_stat &= ~(u32)SM_COLL_FLOOR;
    // a floor that's gone (its object off: a stage part hidden or sunk, a runtime piece removed) holds nobody
    if (!line_ok(st, c->floor_line) || !stage_line_on(st, c->floor_line)) return false;
    Vec2 b = pt_bottom(v->pos, d);
    if (v->r->floor_follow_links) c->floor_line = follow_links(v, c->floor_line, b);
    if (PROJECT(st, c->floor_line, b, &dist, &seg)) {
        v->pos.y += floor_dy(v, dist);
        c->floor_dist = 0.0F;
        c->mask_stat |= SM_COLL_FLOOR;
        set_floor_surface(v, c->floor_line, seg);
        return true;
    }
    Vec2 e = stage_line_end(st, c->floor_line, false);
    bool at_low = v->pos.x <= e.x;
    if (!at_low) e = stage_line_end(st, c->floor_line, true);
    s32 link = LINK(v, c->floor_line, !at_low);
    if (v->r->floor_follow_links && line_kind(st, link) == SM_LINE_FLOOR && PROJECT(st, link, b, &dist, &seg)) {
        c->floor_line = link;
        v->pos.y += floor_dy(v, dist);
        c->floor_dist = 0.0F;
        c->mask_stat |= SM_COLL_FLOOR;
        set_floor_surface(v, link, seg);
        return true;
    }
    bool corner = line_kind(st, link) == (at_low ? SM_LINE_RWALL : SM_LINE_LWALL);
    if (!v->r->leave_keeps_y || corner) v->pos.y = e.y - d->bottom;
    if (corner) {
        v->pos.x = e.x;
        PROJECT(st, c->floor_line, e, NULL, &seg);
        set_floor_surface(v, c->floor_line, seg);
        c->mask_stat |= SM_COLL_FLOOR;
        c->floor_dist = 0.0F;
        return true;
    }
    return false;
}

// Put the body on floor_line after landing: projected, or at the nearer end.
// ref: mpprocess.c:mpProcessSetLandingFloor
static void floor_land(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    const Diamond *d = &c->diamond;
    f32 dist;
    s32 seg;
    Vec2 b = pt_bottom(v->pos, d);
    if (v->r->land_origin && d->bottom > 0.0F) b = v->pos;
    if (v->r->land_follow_links && line_ok(st, c->floor_line)) c->floor_line = follow_links(v, c->floor_line, b);
    if (PROJECT(st, c->floor_line, b, &dist, &seg)) {
        v->pos.y += floor_dy(v, dist);
    } else {
        Vec2 e = stage_line_end(st, c->floor_line, false);
        bool high = e.x <= v->pos.x;
        if (high) e = stage_line_end(st, c->floor_line, true);
        v->pos.y = e.y - d->bottom;
        v->pos.x = e.x;
        // (the end's own segment when the projection misses the end itself: seg was left unset and read as an index,
        // smfuzz's sanitizer pass, Melee Nana's ice block landing on Pokemon Stadium)
        if (!PROJECT(st, c->floor_line, e, NULL, &seg)) {
            Vec2 p0 = stage_line_p0(st, c->floor_line), p1 = stage_line_p1(st, c->floor_line);
            bool last_is_high = p1.x >= p0.x;
            seg = high == last_is_high ? stage_line_nsegs(st, c->floor_line) - 1 : 0;
        }
    }
    set_floor_surface(v, c->floor_line, seg);
    c->mask_stat |= SM_COLL_FLOOR;
    c->floor_dist = 0.0F;
}

// A grounded bottom point that crossed a floor other than its own moves onto it (slope and
// step transitions, walking onto a connected rising line).
// ref: mpprocess.c:mpProcessCheckTestFloorCollision
// Are two floors one chain (ref: melee mplib.c:mpLinesConnected: along the floor links both ways)?
static bool floors_connected(const Env *v, s32 from, s32 to)
{
    if (!line_ok(v->st, from)) return false;
    for (int dir = 0; dir < 2; dir++) {
        s32 l = from;
        for (int guard = 0; guard < 64; guard++) {
            l = LINK(v, l, dir == 1);
            if (line_kind(v->st, l) != SM_LINE_FLOOR) break;
            if (l == to) return true;
        }
    }
    return false;
}

static bool floor_cross(Env *v, s32 own)
{
    Hit h;
    Vec2 bc = pt_bottom(v->pos, &v->c->diamond);
    bool hit = sweep(v->st, SM_LINE_FLOOR, pt_bottom(v->prev, &v->dprev), bc, &h, RV(v)) && h.line != own;
    if (v->r->ground_cross_mid) {
        // ref: melee mpcoll.c:mpColl_8004A908_Floor: a floor of the own floor's chain doesn't count,
        // and a second sweep runs from the previous shape's middle, so a floor sinking onto the
        // body (a shrinking platform) is found
        if (hit && floors_connected(v, own, h.line)) hit = false;
        if (!hit) {
            Vec2 mid = v2(v->prev.x, v->prev.y + 0.5F * (v->dprev.top + v->dprev.bottom));
            hit = sweep(v->st, SM_LINE_FLOOR, mid, bc, &h, RV(v)) && h.line != own && !floors_connected(v, own, h.line);
            if (hit && v->r->ground_cross_rising) {
                const StageLine *ln = &v->st->lines[h.line];
                hit = ln->object >= 0 && v->st->objects[ln->object].vel.y > 0.0F;
            }
        }
    }
    if (!hit) return false;
    v->c->mask_curr |= SM_COLL_FLOOR;
    v->c->floor_line = h.line;
    set_floor_surface(v, h.line, h.seg);
    return true;
}

static bool may_land(const Env *v, s32 line, u32 surf)
{
    if (!(surf & SM_SURF_PASS)) return true;
    return line != v->c->ignore_line && !(v->air_flags & SM_AIR_DROP_PASS);
}

// Airborne bottom point crossing a floor (or, next to a wall just met, dropping below the
// floor that wall rises from). ref: mpprocess.c:mpProcessCheckTestFloorCollisionAdjNew
static bool floor_test(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    Hit h;
    f32 dist;
    s32 seg;
    c->mask_stat &= ~(u32)SM_COLL_FLOOR;
    Vec2 bc = pt_bottom(v->pos, &c->diamond), b0 = pt_bottom(v->prev, &v->dprev);
    if (v->r->land_at_offset) {   // Melee: the body lands when it comes down to its standing height
        bc.y -= v->r->floor_offset;   // (only the end point: a body standing at that height may start the fall)
    }
    // (Melee's platform callback is asked of each line before the nearest is picked, mpLib.c:mpCheckFloor: a platform let through hides no solid floor under it)
    if (sweep_ex(st, SM_LINE_FLOOR, b0, bc, &h, RV(v), (v->air_flags & (SM_AIR_DROP_PASS | SM_AIR_PASS_PER_LINE)) == (SM_AIR_DROP_PASS | SM_AIR_PASS_PER_LINE), 0.0F, STEEP_ANY)) {
        c->floor_line = h.line;
        set_floor_surface(v, h.line, h.seg);
        if (may_land(v, h.line, c->floor_flags)) {
            c->mask_curr |= SM_COLL_FLOOR;
            return true;
        }
    }
    s32 wall = (v->touched & SM_COLL_LWALL) ? c->lwall_line : (v->touched & SM_COLL_RWALL) ? c->rwall_line : -1;
    if (line_ok(st, wall) && line_kind(st, wall) != SM_LINE_CEIL) {   // (not a sloped ceiling met as a wall)
        s32 l = LINK(v, wall, false); // the line at the wall's bottom end
        if (line_kind(st, l) == SM_LINE_FLOOR && PROJECT(st, l, bc, &dist, &seg) && dist > 0.0F) {
            c->floor_line = l;
            set_floor_surface(v, l, seg);
            if (may_land(v, l, c->floor_flags)) {
                c->mask_curr |= SM_COLL_FLOOR;
                return true;
            }
        }
    }
    return false;
}

// --- ceilings -------------------------------------------------------------------------------

// ref: mpprocess.c:mpProcessCheckTestCeilCollisionAdjNew
static bool ceil_test(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    Hit h;
    f32 dist;
    s32 seg;
    c->mask_stat &= ~(u32)SM_COLL_CEIL;
    Vec2 tc = pt_top(v->pos, &c->diamond);
    if (sweep_ceil(v, pt_top(v->prev, &v->dprev), tc, &h, RV(v), STEEP_SKIP)) {
        c->ceil_line = h.line;
        c->ceil_normal = seg_normal(st, h.line, h.seg);
        c->mask_curr |= SM_COLL_CEIL;
        c->mask_stat |= SM_COLL_CEIL_HUG;   // ref: melee mpcoll.c:mpColl_80044AD8_Ceiling (Collide_CeilingHug)
        return true;
    }
    s32 wall = (v->touched & SM_COLL_LWALL) ? c->lwall_line : (v->touched & SM_COLL_RWALL) ? c->rwall_line : -1;
    if (line_ok(st, wall) && line_kind(st, wall) != SM_LINE_CEIL) {
        s32 l = LINK(v, wall, true); // the line at the wall's top end
        if (line_kind(st, l) == SM_LINE_CEIL && PROJECT(st, l, tc, &dist, &seg) && dist < 0.0F) {
            c->ceil_line = l;
            c->ceil_normal = seg_normal(st, l, seg);
            c->mask_curr |= SM_COLL_CEIL;
            return true;
        }
    }
    return false;
}

// ref: mpprocess.c:mpProcessRunCeilCollisionAdjNew
static void ceil_run(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    const Diamond *d = &c->diamond;
    f32 dist;
    s32 seg;
    Vec2 t = pt_top(v->pos, d);
    if (PROJECT(st, c->ceil_line, t, &dist, &seg)) {
        v->pos.y += dist;
        c->ceil_normal = seg_normal(st, c->ceil_line, seg);
        c->mask_stat |= SM_COLL_CEIL;
        return;
    }
    Vec2 e = stage_line_end(st, c->ceil_line, false);
    bool at_low = v->pos.x <= e.x;
    if (!at_low) e = stage_line_end(st, c->ceil_line, true);
    s32 link = at_low ? LINK(v, c->ceil_line, false) : LINK(v, c->ceil_line, true);
    v->pos.y = e.y - d->top;
    if (line_kind(st, link) == (at_low ? SM_LINE_RWALL : SM_LINE_LWALL)) {
        v->pos.x = e.x;
        PROJECT(st, c->ceil_line, e, NULL, &seg);
        c->ceil_normal = seg_normal(st, c->ceil_line, seg);
        c->mask_stat |= SM_COLL_CEIL;
    }
}

// --- edges (grounded, end of the floor line) ------------------------------------------------

// Teeter: facing the edge and not pushing hard past it, snap to a point just inside the edge
// if the body there would not overlap a wall. ref: mpcommon.c:mpCommonCheckSetFighterCliffEdge
static bool edge_teeter(Env *v, s32 line)
{
    const Stage *st = v->st;
    const EnvRules *r = v->r;
    CollState *c = v->c;
    const Diamond *d = &c->diamond;
    Entity *e = v->e;
    Hit h;
    f32 dist;
    s32 seg;
    if (!line_ok(st, line)) return false;
    Vec2 edge = stage_line_end(st, line, false);
    Vec2 p;
    if (v->pos.x <= edge.x) {
        if (e->posture.facing != -1 || e->input.stick_x <= -r->edge_teeter_stick_away) return false;
        p = v2(edge.x + r->edge_teeter_inset, edge.y);
        if (!PROJECT(st, line, p, &dist, &seg)) return false;
        p.y += floor_dy(v, dist);
        if (sweep(st, SM_LINE_LWALL, p, v2(p.x + d->right, p.y + d->side_y - d->bottom), &h, NULL)) return false;
    } else {
        if (e->posture.facing != 1 || e->input.stick_x >= r->edge_teeter_stick_away) return false;
        edge = stage_line_end(st, line, true);
        p = v2(edge.x - r->edge_teeter_inset, edge.y);
        if (!PROJECT(st, line, p, &dist, &seg)) return false;
        p.y += floor_dy(v, dist);
        if (sweep(st, SM_LINE_RWALL, p, v2(p.x + d->left, p.y + d->side_y - d->bottom), &h, NULL)) return false;
    }
    v->pos = v2(p.x, p.y - d->bottom);
    c->floor_line = line;
    set_floor_surface(v, line, seg);
    c->floor_dist = 0.0F;
    c->mask_stat |= SM_COLL_FLOOREDGE;
    return true;
}

// Stop at the edge unless a wall is in the way. ref: mpcommon.c:mpCommonCheckSetFighterEdge
static bool edge_stop(Env *v, s32 line)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    const Diamond *d = &c->diamond;
    f32 k = v->r->edge_stop_wall_probe;
    Hit h;
    s32 seg = 0;
    if (!line_ok(st, line)) return false;
    Vec2 edge = stage_line_end(st, line, false);
    if (v->pos.x <= edge.x) {
        PROJECT(st, line, edge, NULL, &seg);
        if (sweep(st, SM_LINE_LWALL, v2(edge.x + k, edge.y + k), v2(edge.x + d->right, edge.y + d->side_y - d->bottom), &h, NULL))
            return false;
    } else {
        edge = stage_line_end(st, line, true);
        PROJECT(st, line, edge, NULL, &seg);
        if (sweep(st, SM_LINE_RWALL, v2(edge.x - k, edge.y + k), v2(edge.x + d->left, edge.y + d->side_y - d->bottom), &h, NULL))
            return false;
    }
    v->pos = v2(edge.x, edge.y - d->bottom + v->r->floor_offset);   // standing as on the floor (floor_dy)
    c->floor_line = line;
    set_floor_surface(v, line, seg);
    c->floor_dist = 0.0F;
    c->mask_stat |= v->pos.x <= stage_line_end(st, line, false).x ? SM_COLL_EDGESTOP_L : SM_COLL_EDGESTOP_R;
    return true;
}

// --- ledges ---------------------------------------------------------------------------------

// On another game's stage the ledge is that game's: Brawl, Smash 4 and Ultimate end a floor in a short line of its own that
// carries the ledge (8 units on Brawl's Battlefield, 5 on Ultimate's), the rest of the floor being other lines, and their
// fighters catch the corner from a box around them. A game whose catch is a probe that must cross a ledge-flagged floor
// (SSB64: one CLIFF line from edge to edge on its own stages) then caught only where the probe crossed that short piece:
// SSB64's Mario, whose probe is 400 ahead of him, had to fall 250 .. 400 past Ultimate Battlefield's corner, and never
// caught it from where a player recovers to (XG-LEDGE). The floor it crossed counts as the ledge's line when the floors
// joined to it toward the faced end, each line's end on the next one's start, run to a line carrying the ledge: the
// catch takes that line (its end the ledge reach is measured to). Only on another game's stage: a game's own stages keep
// its own data's lines.
static bool foreign_ledge_line(const Env *v, Hit *h, s32 f, u32 need)
{
    const MatchAssets *a = world_assets(v->w);
    if (!a->stage_game || a->stage_game == v->e->game) return false;
    const Stage *st = v->st;
    s32 l = h->line;
    for (s32 k = 0; k < 64; k++) {
        s32 n = f == 1 ? st->lines[l].prev : st->lines[l].next;
        if (n < 0 || n >= st->nlines || n == h->line || st->lines[n].kind != SM_LINE_FLOOR || !stage_line_on(st, n)) return false;
        Vec2 join = stage_line_end(st, l, f == -1), from = stage_line_end(st, n, f == 1);
        if (sm_absf(join.x - from.x) > 0.01F || sm_absf(join.y - from.y) > 0.01F) return false;
        if (stage_line_flags(st, n, f == 1 ? 0 : stage_line_nsegs(st, n) - 1) & need) {
            h->line = n;
            return true;
        }
        l = n;
    }
    return false;
}

// The ledge probe (cliffcatch offset, mirrored by facing) swept over the sub-step must cross a
// ledge-flagged floor near the end the body faces (foreign_ledge_line on another game's stage).
// ref: mpprocess.c:mpProcessCheckTestLCliffCollision / R
static bool ledge_test(Env *v)
{
    const Stage *st = v->st;
    CollState *c = v->c;
    s32 f = v->e->posture.facing;
    if (f != 1 && f != -1) return false;
    Vec2 off = v2((f32)f * c->cliffcatch.x, c->cliffcatch.y);
    Hit h;
    if (!sweep(st, SM_LINE_FLOOR, v2(v->prev.x + off.x, v->prev.y + off.y), v2(v->pos.x + off.x, v->pos.y + off.y), &h, RV(v)))
        return false;
    u32 need = f == 1 ? SM_SURF_LEDGE_L : SM_SURF_LEDGE_R;
    if (!(stage_line_flags(st, h.line, h.seg) & need) && !foreign_ledge_line(v, &h, f, need)) return false;
    Vec2 edge = stage_line_end(st, h.line, f == -1);
    if ((f32)f * (h.p.x - edge.x) >= v->r->ledge_reach) return false;
    u32 bit = f == 1 ? SM_COLL_CLIFF_L : SM_COLL_CLIFF_R;
    c->cliff_line = h.line;
    c->mask_curr |= bit;
    c->mask_stat |= bit;
    return true;
}

// A holder that caught the ledge on this same frame doesn't block it when the tiebreak rule draws the
// ledge for this body (sm_ledge_tie); the game's catch then lets the holder go (SSB64 cliffcatch_set).
static bool ledge_taken(const Env *v)
{
    if (!v->r->ledge_occupancy) return false;
    for (s32 i = 0; i < v->w->nentities; i++) {
        const Entity *o = &v->w->entities[i];
        if (o == v->e || o->situation != SM_LEDGE || !entity_peer(o, v->e)) continue;
        if (o->coll.cliff_line == v->c->cliff_line && o->posture.facing == v->e->posture.facing && !sm_ledge_tie(v->w, o, v->e))
            return true;
    }
    // other games' holders (their own ledge state, their own view's lines: research/crossgame.md §1.5)
    return xg_ledge_taken(v->w, v->e, v->c->cliff_line, v->e->posture.facing);
}

// --- sub-step procedures --------------------------------------------------------------------

// ref: mpcommon.c:mpCommonRunFighterAllCollisions
static u32 ground_step(Env *v, u32 edge)
{
    CollState *c = v->c;
    s32 own = c->floor_line;
    bool on = false;
    if (edge == SM_EDGE_RUN_OFF && v->r->line_slop_run && v->e) { f32 s = v->r->line_slop_run(v->w, v->e); if (s > 0.0F) v->slop = s; }
    for (u8 pass = 0; pass < (v->r->wall_passes ? v->r->wall_passes : 1); pass++) {
        if (wall_test(v, SM_LINE_LWALL, false)) { wall_run(v, SM_LINE_LWALL, false); v->end = true; }
        if (wall_test(v, SM_LINE_RWALL, false)) { wall_run(v, SM_LINE_RWALL, false); v->end = true; }
    }
    if (v->r->ground_ceiling && ceil_test(v)) ceil_run(v);
    if (floor_snap(v)) {
        floor_edge_adjust(v);
        on = true;
    } else {
        // a floor that's gone can't be teetered or stopped on: the body runs off it (falls), whatever the line
        if (edge != SM_EDGE_RUN_OFF && (!line_ok(v->st, own) || !stage_line_on(v->st, own))) edge = SM_EDGE_RUN_OFF;
        if (edge == SM_EDGE_TEETER) {
            edge_teeter(v, own);
            v->end = true;
        } else if (edge == SM_EDGE_STOP && edge_stop(v, own)) {
            on = true;
        } else {
            if (!v->end) v->left_floor = true;
            v->end = true;
        }
        if (!(c->mask_stat & SM_COLL_FLOOREDGE) && !on) project_floor(v);
    }
    if (floor_cross(v, own)) {
        floor_land(v);
        floor_edge_adjust(v);
        on = true;
        c->mask_stat &= ~(u32)SM_COLL_FLOOREDGE;
        v->end = false;
    }
    return on || (c->mask_stat & SM_COLL_FLOOREDGE);
}

// ref: mpcommon.c:mpCommonRunFighterSpecialCollisions
static u32 air_step(Env *v, u32 flags)
{
    CollState *c = v->c;
    u32 res = 0;
    v->touched = 0;
    v->hug = v->pushed = 0;
    for (u8 pass = 0; pass < (v->r->wall_passes ? v->r->wall_passes : 1); pass++) {
        if (wall_test(v, SM_LINE_LWALL, true)) wall_run(v, SM_LINE_LWALL, true);
        if (wall_test(v, SM_LINE_RWALL, true)) wall_run(v, SM_LINE_RWALL, true);
    }
    // A wall's hug holds while the sub-step that ends pushes out of that side: one that doesn't drops the side's hug,
    // an earlier sub-step's included (ref: melee mpcoll.c:mpColl_80046904, the wall masks cleared at its end)
    c->mask_stat |= v->hug;
    if (!(v->pushed & SM_COLL_LWALL)) c->mask_stat &= ~(u32)SM_COLL_LWALL_HUG;
    if (!(v->pushed & SM_COLL_RWALL)) c->mask_stat &= ~(u32)SM_COLL_RWALL_HUG;
    if (ceil_test(v)) {
        ceil_run(v);
        if (c->mask_stat & SM_COLL_CEIL) ceil_edge_adjust(v);
        if ((flags & SM_AIR_CEIL_HEAVY) && v->e->kin.ch[KIN_SELF].y >= v->r->ceil_heavy_vel_y) {
            c->mask_curr |= SM_COLL_CEIL_HEAVY;
            res |= SM_ENV_CEIL_HEAVY;
            v->end = true;
        }
    }
    if (floor_test(v)) {
        if (flags & SM_AIR_PROJECT) {
            // Touch without landing. ref: mpprocess.c:mpProcessSetCollideFloor
            if (floor_snap(v)) floor_edge_adjust(v);
            else project_floor(v);
        } else {
            floor_land(v);
            floor_edge_adjust(v);
            v->end = true;
            return SM_ENV_LANDED;
        }
    } else {
        project_floor(v);
    }
    if ((flags & SM_AIR_ALLOW_CLIFF) && v->r->ledge) {
        v->r->ledge(v->w, v->e, v->prev, v->pos, &c->diamond);
        return res;
    }
    if ((flags & SM_AIR_ALLOW_CLIFF) && ledge_test(v)) {
        if (ledge_taken(v)) {
            c->mask_curr &= ~(u32)(SM_COLL_CLIFF_L | SM_COLL_CLIFF_R);
            c->mask_stat &= ~(u32)(SM_COLL_CLIFF_L | SM_COLL_CLIFF_R);
            return res;
        }
        v->end = true;
        return res | SM_ENV_CLIFF;
    }
    return res;
}

// --- the stage game's line hooks through another game's view ---------------------------------------
// The stage game's line_link, remap and line_speed name its own lines in its own units, and read the stage as it sees
// it. A fighter of another game walks its own view (sm_assets.h StageView: scaled by k, its polylines perhaps split):
// these run the hook as the stage's game (Sim.view_game 0), the point in the stage's units and the line as the stage's
// own, and give the answer back in the view's. A split view's links stay the view's own (a segment's neighbours are
// segments the stage doesn't have).

// The stage's own line for a line of the running game's view, the view (NULL: the stage itself) and the stage game's
// rules; -1 when the line is a runtime piece's or the stage game has no rules.
static s32 stage_side(const World *w, s32 line, const StageView **sv, const EnvRules **sr)
{
    const MatchAssets *a = world_assets(w);
    *sv = world_view_for(w, sim_ofc(w)->view_game);
    *sr = a->stage_game && a->games[a->stage_game] ? &a->games[a->stage_game]->env : NULL;
    if (!*sr) return -1;
    s32 ls = *sv && (*sv)->line_orig ? (*sv)->line_orig[line] : line;
    return ls >= 0 && stage_line_own(&a->stage, ls) ? ls : -1;
}

// Run the stage game's code (it sees its own stage); returns the running game to give back.
static GameId as_stage(const World *w)
{
    Sim *s = (Sim *)sim_ofc(w);
    GameId was = s->view_game;
    s->view_game = 0;
    return was;
}
static void as_game(const World *w, GameId was) { ((Sim *)sim_ofc(w))->view_game = was; }

static s32 link_via_stage(const World *w, const Stage *st, s32 line, bool high)
{
    const StageView *sv;
    const EnvRules *sr;
    s32 ls = stage_side(w, line, &sv, &sr);
    if (ls < 0 || !sr->line_link || (sv && sv->split)) return high ? st->lines[line].next : st->lines[line].prev;
    GameId was = as_stage(w);
    Stage own = world_stage_view(w);
    s32 r = sr->line_link(w, &own, ls, high);
    as_game(w, was);
    return r;   // (an unsplit view numbers the stage's lines as the stage does)
}

static Vec2 remap_via_stage(const World *w, const Stage *st, s32 line, Vec2 p)
{
    (void)st;
    const StageView *sv;
    const EnvRules *sr;
    s32 ls = stage_side(w, line, &sv, &sr);
    if (ls < 0 || !sr->remap) return p;
    f32 k = sv ? sv->k : 1.0F;
    GameId was = as_stage(w);
    Stage own = world_stage_view(w);
    Vec2 q = sr->remap(w, &own, ls, (Vec2){ p.x / k, p.y / k });
    as_game(w, was);
    return (Vec2){ q.x * k, q.y * k };
}

static void stage_contact(World *w, s32 line, s32 kind, Vec2 p)
{
    const StageView *sv;
    const EnvRules *sr;
    s32 ls = stage_side(w, line, &sv, &sr);
    if (ls < 0 || !sr->line_contact) return;
    f32 k = sv ? sv->k : 1.0F;
    GameId was = as_stage(w);
    sr->line_contact(w, ls, kind, (Vec2){ p.x / k, p.y / k });
    as_game(w, was);
}

// A foreign stage whose game has no remap of its own: a move from last frame starts where the line carried it this frame (the
// stage game's own rule for a point of that line, EnvRules.line_speed through env_floor_carry: a tilt's turn too; else its object's
// translation, StageObject.vel in the view's units), so a floor rising into a falling body meets it instead of passing it
// (research/crossgame.md §17: tools xgamesim --stand found every other game's fighters falling through SSB64's, Smash 4's and
// Ultimate's rising platforms, and Smash 4's and Brawl's through Lylat Cruise's tilting ship, whose turn the translation
// left out). The games' own rules on their own stages are left as they are.
static Vec2 remap_carry(const World *w, const Stage *st, s32 line, Vec2 p)
{
    Vec2 v;
    if (env_floor_carry(w, line, p, &v)) return v2(p.x + v.x, p.y + v.y);
    s32 o = st->lines[line].object;
    if (o < 0 || o >= SM_STAGE_OBJ_CAP) return p;
    v = st->objects[o].vel;
    return v2(p.x + v.x, p.y + v.y);
}

// Split pos_prev -> pos into equal sub-steps and run `step` on each until one ends the move.
// ref: mpprocess.c:mpProcessUpdateMain
static u32 run(World *w, Entity *e, u32 (*step)(Env *, u32), u32 arg, u32 air_flags)
{
    CollState *c = &e->coll;
    Stage view = world_stage_view(w);
    // The body's rules are its game's; how the stage's lines link and move is the stage's game's
    // (research/crossgame.md §1.3): a fighter on another game's stage takes those two hooks from it.
    const EnvRules *body = &entity_game(w, e)->env;
    EnvRules mixed;
    const MatchAssets *ma = world_assets(w);
    if (ma->stage_game && ma->stage_game != e->game && ma->games[ma->stage_game]) {
        const EnvRules *sr = &ma->games[ma->stage_game]->env;
        // those hooks name the stage game's own lines in its own units: on a view that scales or splits
        // them (sm_assets.h StageView) they run through it (link_via_stage, remap_via_stage)
        const StageView *sv = world_view_for(w, e->game);
        bool as_is = !sv || (sv->k == 1.0F && !sv->split);
        mixed = *body;
        mixed.line_link = !sr->line_link ? NULL : as_is ? sr->line_link : link_via_stage;
        mixed.remap = !sr->remap ? remap_carry : as_is ? sr->remap : remap_via_stage;
        body = &mixed;
    }
    Env v = { .w = w, .st = &view, .r = body, .e = e, .c = c, .air_flags = air_flags };
    v.slop = v.r->line_slop > 0.0F ? v.r->line_slop : EPS;
    c->mask_prev = c->mask_curr;
    c->mask_curr = 0;
    c->mask_stat = 0;

    Vec3 *pos = &e->posture.pos;
    const Vec3 *prev = &e->posture.pos_prev;
    c->pos_diff = v3_sub(*pos, *prev);
    f32 dx = sm_absf(c->pos_diff.x), dy = sm_absf(c->pos_diff.y);
    s32 n = 1;
    Vec2 add = v2(c->pos_diff.x, c->pos_diff.y);
    f32 big = maxf(dx, dy);
    Diamond target = c->diamond;
    if (v.r->diamond_substeps) {
        // ref: melee mpcoll.c:mpColl_80043754 (the shape's change counts like movement)
        const Diamond *a = &c->diamond_prev;
        f32 sx = maxf(sm_absf(target.left - a->left), sm_absf(target.right - a->right));
        f32 sy = maxf(sm_absf(target.top - a->top), sm_absf(target.side_y - a->side_y));
        big = maxf(maxf(dx, sx), maxf(dy, sy));
        c->diamond = c->diamond_prev;
    }
    if (big > v.r->substep_max) {
        f32 q = big / v.r->substep_max;
        n = q < (f32)(MAX_SUBSTEPS - 1) ? (s32)q + 1 : MAX_SUBSTEPS;
        add = v2(c->pos_diff.x / (f32)n, c->pos_diff.y / (f32)n);
    }
    v.pos = v2(prev->x, prev->y);
    u32 res = 0;
    for (s32 i = 0; i < n && !v.end; i++) {
        v.prev = v.pos;
        v.remap = i == 0 && v.r->remap;   // ref: melee mpcoll.c:mpColl_80043754 (CollData.x38)
        if (v.r->diamond_substeps) {
            // ref: melee mpcoll.c:mpCollInterpolateECB
            Diamond *d = &c->diamond;
            f32 t = 1.0F / (f32)(n - i);
            v.dprev = *d;
            d->top += t * (target.top - d->top);
            d->bottom += t * (target.bottom - d->bottom);
            d->side_y += t * (target.side_y - d->side_y);
            d->left += t * (target.left - d->left);
            d->right += t * (target.right - d->right);
        } else {
            v.dprev = i == 0 ? c->diamond_prev : c->diamond;
        }
        if (i == 0) {
            v.pos.x += c->carry.x;
            v.pos.y += c->carry.y;
        }
        v.pos.x += add.x;
        v.pos.y += add.y;
        res = step(&v, arg);
        // a body that runs off its floor's end keeps the whole frame's move (EnvRules.leave_keeps_move): the rest of the sub-steps
        // are plain air moves the ground step doesn't undo
        if (v.left_floor && v.r->leave_keeps_move) {
            v.pos.x += add.x * (f32)(n - 1 - i);
            v.pos.y += add.y * (f32)(n - 1 - i);
        }
    }
    pos->x = v.pos.x;
    pos->y = v.pos.y;
    // another game's fighter on the stage's floor: the stage's script hears of it (EnvRules.line_contact)
    if (e->kind == SM_KIND_FIGHTER && ma->stage_game && ma->stage_game != e->game && ma->games[ma->stage_game] &&
        ma->games[ma->stage_game]->env.line_contact && (c->mask_stat & SM_COLL_FLOOR) && c->floor_line >= 0) {
        bool landed = step == air_step && (res & SM_ENV_LANDED);
        if (landed || (step == ground_step && res)) stage_contact(w, c->floor_line, landed ? 1 : 2, v.pos);
    }
    return res;
}

bool env_ground(World *w, Entity *e, EdgePolicy edge)
{
    const GameModule *g = entity_game(w, e);
    if (g->env.ground) return g->env.ground(w, e, edge);
    return run(w, e, ground_step, (u32)edge, 0) != 0;
}

u32 env_air(World *w, Entity *e, u32 flags)
{
    const GameModule *g = entity_game(w, e);
    if (g->env.air) return g->env.air(w, e, flags);
    u32 res = run(w, e, air_step, flags, flags);
    if (e->coll.mask_curr & (SM_COLL_LWALL | SM_COLL_RWALL)) res |= SM_ENV_HIT_WALL;
    if (e->coll.mask_curr & SM_COLL_CEIL) res |= SM_ENV_HIT_CEIL;
    return res;
}

// --- queries --------------------------------------------------------------------------------

bool env_floor_edge_l(const World *w, s32 line, Vec2 *out)
{
    Stage st = world_stage_view(w);
    if (line_kind(&st, line) != SM_LINE_FLOOR) return false;
    *out = stage_line_end(&st, line, false);
    return true;
}

bool env_floor_edge_r(const World *w, s32 line, Vec2 *out)
{
    Stage st = world_stage_view(w);
    if (line_kind(&st, line) != SM_LINE_FLOOR) return false;
    *out = stage_line_end(&st, line, true);
    return true;
}

bool env_floor_project(const World *w, s32 line, Vec2 p, f32 *dist, Vec2 *normal, u32 *flags)
{
    s32 seg;
    Stage st = world_stage_view(w);
    if (line_kind(&st, line) != SM_LINE_FLOOR || !project_slop(&st, line, p, dist, &seg, EPS)) return false;
    if (normal) *normal = seg_normal(&st, line, seg);
    if (flags) *flags = stage_line_flags(&st, line, seg);
    return true;
}

bool env_line_speed(const World *w, s32 line, Vec2 *out)
{
    Stage st = world_stage_view(w);
    if (!line_ok(&st, line) || !stage_line_on(&st, line)) return false;
    *out = st.objects[st.lines[line].object].vel;
    return true;
}

bool env_floor_carry(const World *w, s32 line, Vec2 p, Vec2 *out)
{
    const StageView *sv;
    const EnvRules *sr;
    Stage st = world_stage_view(w);
    if (!line_ok(&st, line) || !stage_line_on(&st, line)) return false;
    s32 ls = stage_side(w, line, &sv, &sr);
    if (ls < 0 || !sr->line_speed) {
        *out = st.objects[st.lines[line].object].vel;
        return true;
    }
    f32 k = sv ? sv->k : 1.0F;
    Vec2 sp = { 0.0F, 0.0F };
    GameId was = as_stage(w);
    bool ok = sr->line_speed(w, ls, (Vec2){ p.x / k, p.y / k }, &sp);
    as_game(w, was);
    if (!ok) return false;
    *out = (Vec2){ sp.x * k, sp.y * k };
    return true;
}

s32 env_line_kind(const World *w, s32 line)
{
    Stage st = world_stage_view(w);
    if (!line_ok(&st, line) || !stage_line_on(&st, line)) return -1;
    return st.lines[line].kind;
}

s32 env_line_link(const World *w, s32 line, bool high)
{
    Stage st = world_stage_view(w);
    if (!line_ok(&st, line)) return -1;
    return high ? st.lines[line].next : st.lines[line].prev;
}

bool env_line_end(const World *w, s32 line, bool high, Vec2 *out)
{
    Stage st = world_stage_view(w);
    if (!line_ok(&st, line)) return false;
    *out = stage_line_end(&st, line, high);
    return true;
}

bool env_line_project(const World *w, s32 line, Vec2 p, f32 *dist, Vec2 *normal)
{
    s32 seg;
    Stage st = world_stage_view(w);
    if (!line_ok(&st, line) || !project_slop(&st, line, p, dist, &seg, EPS)) return false;
    if (normal) *normal = seg_normal(&st, line, seg);
    return true;
}

bool env_line_sweep(const World *w, u8 kind, Vec2 a, Vec2 b, Vec2 *at, s32 *line)
{
    Stage st = world_stage_view(w);
    Hit h;
    if (!sweep(&st, kind, a, b, &h, NULL)) return false;
    if (at) *at = h.p;
    if (line) *line = h.line;
    return true;
}

s32 env_floor_below(const World *w, Vec2 p, f32 *dist)
{
    CollState tmp = { 0 };
    Stage st = world_stage_view(w);
    Env v = { .st = &st, .c = &tmp, .pos = p };
    project_floor(&v);
    if (dist) *dist = tmp.floor_dist;
    return tmp.floor_line;
}
