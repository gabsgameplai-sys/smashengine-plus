// simplegfx.c — see simplegfx.h. Render thread; presentation only (reads the World, writes nothing to it).
//
// Every game's collision is in the same Stage form (sm_stage.h), so one path draws all five games' stages: the World's stage view
// (world_stage_view: its objects' transforms and on/off this frame) through stagemod's flat shapes (one tri2d batch, the program the
// HUD's movies already use: no pipeline of its own). Sizes are fractions of the stage's collision width, so a stage in any game's
// units reads the same.
#include "simplegfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sm_sim.h"
#include "stagemod.h"

// The colours (straight alpha). Solid ground a cool grey with a light top edge; drop-through platforms teal; the walls a lighter
// edge on the ground's sides (the ones without a wall jump darker); ceilings a darker underside; ledges yellow; the blast zone faint red.
static const f32 kGround[4] = { 0.235F, 0.262F, 0.320F, 1.0F }, kGroundLo[4] = { 0.150F, 0.168F, 0.212F, 1.0F };
static const f32 kGroundTop[4] = { 0.800F, 0.840F, 0.900F, 1.0F };
static const f32 kPlat[4] = { 0.150F, 0.420F, 0.460F, 1.0F }, kPlatTop[4] = { 0.560F, 0.920F, 0.950F, 1.0F };
static const f32 kWall[4] = { 0.520F, 0.560F, 0.640F, 1.0F }, kWallNoJump[4] = { 0.360F, 0.380F, 0.430F, 1.0F };
static const f32 kCeil[4] = { 0.330F, 0.350F, 0.410F, 1.0F };
static const f32 kLedge[4] = { 1.000F, 0.850F, 0.250F, 1.0F };
static const f32 kBlast[4] = { 0.850F, 0.250F, 0.300F, 0.30F };

// Where the shapes go (simplegfx_shapes' sink): stagemod's flat batch when drawing, a test's counter otherwise.
static SimpleQuadFn s_fn;
static void *s_fu;
static void emit(Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4]) { s_fn(s_fu, a, b, c, d, ca, cb, cc, cd); }
static void quad1(Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 col[4]) { emit(a, b, c, d, col, col, col, col); }

// A band of width `wd` along a -> b (its middle on the line).
static void band(Vec2 a, Vec2 b, f32 wd, const f32 col[4])
{
    f32 dx = b.x - a.x, dy = b.y - a.y;
    const f32 l2 = dx * dx + dy * dy;
    if (l2 < 1e-12F) return;
    const f32 h = wd * 0.5F / sqrtf(l2);
    const Vec2 n = { -dy * h, dx * h };
    quad1((Vec2){ a.x + n.x, a.y + n.y }, (Vec2){ b.x + n.x, b.y + n.y }, (Vec2){ b.x - n.x, b.y - n.y }, (Vec2){ a.x - n.x, a.y - n.y }, col);
}

static void square(Vec2 c, f32 r, const f32 col[4])
{
    quad1((Vec2){ c.x - r, c.y - r }, (Vec2){ c.x + r, c.y - r }, (Vec2){ c.x + r, c.y + r }, (Vec2){ c.x - r, c.y + r }, col);
}

// Is line l one of the stage's own (not a runtime piece: Steve's blocks have their models), on this frame?
static bool line_shown(const Stage *st, s32 l)
{
    if (st->npieces && l >= st->piece_line0) return false;
    return !stage_line_absent(st, l) && stage_line_on(st, l);
}

// --- the solid ground's bodies: the closed loops of lines (floor, wall, ceiling, wall...) filled as polygons ----------------------------
//
// A stage's solid ground is a loop of lines joined end to end (StageLine.prev / next: the line at the low / high end). A loop that
// closes is filled (ear clipping: its corners in order, the inside on the left), shaded from the ground's colour at its top to a
// darker one at its bottom. A floor that isn't on a closed loop (a lone line, a loop broken by a missing link) gets a slab instead.

#define LOOP_LINES 256
#define LOOP_VERTS 1024

static Vec2 s_pv[LOOP_VERTS];
static s32 s_pi[LOOP_VERTS];
static s32 s_ll[LOOP_LINES];

static f32 cross3(Vec2 a, Vec2 b, Vec2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

// The loop through floor `start`, entered at its low end: its corners into s_pv (each line's vertices from the end it is entered
// at, its last left to the next line) and its lines into s_ll. 0 when it doesn't close.
static s32 trace_loop(const Stage *st, s32 start, s32 *nlines_out)
{
    s32 n = 0, nl = 0, l = start;
    bool fwd = true;   // entered at the low end, left at the high end
    for (s32 step = 0; step < LOOP_LINES; step++) {
        if (l < 0 || l >= st->nlines || !line_shown(st, l)) return 0;
        const s32 nv = st->lines[l].nverts;
        const Vec2 v0 = stage_line_vert(st, l, 0), lo = stage_line_end(st, l, false);
        const bool low_first = (v0.x - lo.x) * (v0.x - lo.x) + (v0.y - lo.y) * (v0.y - lo.y) < 1e-6F;
        for (s32 k = 0; k + 1 < nv; k++) {
            if (n >= LOOP_VERTS) return 0;
            const s32 j = fwd == low_first ? k : nv - 1 - k;
            s_pv[n++] = stage_line_vert(st, l, j);
        }
        s_ll[nl++] = l;
        const s32 nx = fwd ? st->lines[l].next : st->lines[l].prev;
        if (nx == start) {
            *nlines_out = nl;
            return st->lines[start].prev == l ? n : 0;
        }
        if (nx < 0 || nx >= st->nlines) return 0;
        if (st->lines[nx].prev == l) fwd = true;
        else if (st->lines[nx].next == l) fwd = false;
        else return 0;
        l = nx;
    }
    return 0;
}

static void ground_col(f32 y, f32 y0, f32 y1, f32 out[4])
{
    const f32 t = y1 - y0 > 1e-4F ? (y - y0) / (y1 - y0) : 1.0F;
    for (int k = 0; k < 4; k++) out[k] = kGroundLo[k] + (kGround[k] - kGroundLo[k]) * t;
}

// Fill the polygon s_pv[0..n) (simple, either winding). False when it can't be clipped into ears (it crosses itself): nothing drawn.
static bool fill_poly(s32 n)
{
    // drop repeated corners
    s32 m = 0;
    for (s32 i = 0; i < n; i++) {
        const Vec2 p = s_pv[i], q = m ? s_pv[m - 1] : s_pv[n - 1];
        if ((p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y) > 1e-8F) s_pv[m++] = p;
    }
    n = m;
    // and corners on a straight run (a floor of several lines): they are neither ears nor in the way, but the ear test would stall on them
    for (bool again = true; again && n > 3;) {
        again = false;
        for (s32 i = 0; i < n && n > 3; i++) {
            const Vec2 a = s_pv[(i + n - 1) % n], b = s_pv[i], c = s_pv[(i + 1) % n];
            const f32 cr = cross3(a, b, c), lab = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y), lbc = (c.x - b.x) * (c.x - b.x) + (c.y - b.y) * (c.y - b.y);
            if (cr * cr <= 1e-10F * lab * lbc) {
                for (s32 k = i; k + 1 < n; k++) s_pv[k] = s_pv[k + 1];
                n--, again = true;
            }
        }
    }
    if (n < 3) return false;
    f32 area = 0.0F, y0 = 1e30F, y1 = -1e30F;
    for (s32 i = 0; i < n; i++) {
        const Vec2 a = s_pv[i], b = s_pv[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
        y0 = a.y < y0 ? a.y : y0, y1 = a.y > y1 ? a.y : y1;
    }
    if (area > -1e-6F && area < 1e-6F) return false;
    for (s32 i = 0; i < n; i++) s_pi[i] = area > 0.0F ? i : n - 1 - i;   // counter-clockwise
    // ears: a convex corner with no other corner inside its triangle
    s32 left = n, guard = 0;
    static s32 tri[LOOP_VERTS * 3];
    s32 nt = 0;
    for (s32 i = 0; left > 3 && guard < 4 * n * n; guard++) {
        const s32 ia = s_pi[(i + left - 1) % left], ib = s_pi[i % left], ic = s_pi[(i + 1) % left];
        const Vec2 a = s_pv[ia], b = s_pv[ib], c = s_pv[ic];
        bool ear = cross3(a, b, c) > 1e-9F;
        for (s32 k = 0; ear && k < left; k++) {
            const s32 ip = s_pi[k];
            if (ip == ia || ip == ib || ip == ic) continue;
            const Vec2 p = s_pv[ip];
            if (cross3(a, b, p) >= 0.0F && cross3(b, c, p) >= 0.0F && cross3(c, a, p) >= 0.0F) ear = false;
        }
        if (ear) {
            if (nt + 3 > (s32)SM_ARRAY_COUNT(tri)) return false;
            tri[nt++] = ia, tri[nt++] = ib, tri[nt++] = ic;
            for (s32 k = i % left; k + 1 < left; k++) s_pi[k] = s_pi[k + 1];
            left--;
            i = i % left;
        } else {
            i = (i + 1) % left;
        }
    }
    if (left != 3) return false;
    tri[nt++] = s_pi[0], tri[nt++] = s_pi[1], tri[nt++] = s_pi[2];
    for (s32 t = 0; t < nt; t += 3) {
        const Vec2 a = s_pv[tri[t]], b = s_pv[tri[t + 1]], c = s_pv[tri[t + 2]];
        f32 ca[4], cb[4], cc[4];
        ground_col(a.y, y0, y1, ca), ground_col(b.y, y0, y1, cb), ground_col(c.y, y0, y1, cc);
        emit(a, b, c, c, ca, cb, cc, cc);
    }
    return true;
}

void simplegfx_shapes(const Stage *st, SimpleQuadFn fn, void *u)
{
    s_fn = fn, s_fu = u;
    const f32 bw = st->bounds.right - st->bounds.left;
    const f32 span = bw > 1.0F ? bw : 100.0F;
    const f32 edge = span * 0.0045F, plat = span * 0.012F, deep = span * 0.06F, lr = span * 0.0075F;
    // the blast zone: faint lines (the KO's edge)
    {
        const StageRect *b = &st->blast;
        const f32 bl = edge * 1.5F;
        if (b->right > b->left && b->top > b->bottom) {
            band((Vec2){ b->left, b->bottom }, (Vec2){ b->right, b->bottom }, bl, kBlast);
            band((Vec2){ b->left, b->top }, (Vec2){ b->right, b->top }, bl, kBlast);
            band((Vec2){ b->left, b->bottom }, (Vec2){ b->left, b->top }, bl, kBlast);
            band((Vec2){ b->right, b->bottom }, (Vec2){ b->right, b->top }, bl, kBlast);
        }
    }
    // the solid ground's closed loops, filled; then a slab for each floor on none (a solid floor down to the ceiling under it, else a
    // plain depth; a drop-through platform a thin slab)
    static u8 *filled;
    static s32 filled_cap;
    if (st->nlines > filled_cap) {
        u8 *f = realloc(filled, (size_t)st->nlines);
        if (f) filled = f, filled_cap = st->nlines;
    }
    const bool loops = filled && st->nlines <= filled_cap;
    if (loops) memset(filled, 0, (size_t)st->nlines);
    for (s32 l = 0; loops && l < st->nlines; l++) {
        if (filled[l] || st->lines[l].kind != SM_LINE_FLOOR || !line_shown(st, l) || (stage_line_flags(st, l, 0) & SM_SURF_PASS)) continue;
        s32 nl = 0;
        const s32 n = trace_loop(st, l, &nl);
        if (n >= 3 && fill_poly(n))
            for (s32 k = 0; k < nl; k++) filled[s_ll[k]] = 1;
    }
    for (s32 l = 0; l < st->nlines; l++) {
        if ((loops && filled[l]) || st->lines[l].kind != SM_LINE_FLOOR || !line_shown(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            if (a.x > b.x) {
                const Vec2 t = a;
                a = b, b = t;
            }
            if (b.x - a.x < 1e-4F) continue;
            const bool pass = (stage_line_flags(st, l, i) & SM_SURF_PASS) != 0;
            f32 ba = a.y - (pass ? plat : deep), bb = b.y - (pass ? plat : deep);
            if (!pass) {
                const f32 ca = stagemod_ceiling_under(st, a.x + 0.02F, a.y), cb = stagemod_ceiling_under(st, b.x - 0.02F, b.y);
                if (ca > -1e29F) ba = ca;
                if (cb > -1e29F) bb = cb;
                if (ca > -1e29F && cb < -1e29F) bb = b.y - (a.y - ca);
                if (cb > -1e29F && ca < -1e29F) ba = a.y - (b.y - cb);
            }
            const f32 *top = pass ? kPlat : kGround, *bot = pass ? kPlat : kGroundLo;
            emit(a, b, (Vec2){ b.x, bb }, (Vec2){ a.x, ba }, top, top, bot, bot);
        }
    }
    // the edges: walls, ceilings, then the floors' tops over them (what a fighter stands on reads first), then the ledges
    for (s32 l = 0; l < st->nlines; l++) {
        const u8 k = st->lines[l].kind;
        if (k == SM_LINE_FLOOR || !line_shown(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            const Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            const u32 f = stage_line_flags(st, l, i);
            band(a, b, edge, k == SM_LINE_CEIL ? kCeil : (f & SM_SURF_NO_WALLJUMP) ? kWallNoJump : kWall);
        }
    }
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || !line_shown(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            const Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            band(a, b, edge * 1.4F, (stage_line_flags(st, l, i) & SM_SURF_PASS) ? kPlatTop : kGroundTop);
        }
    }
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || !line_shown(st, l)) continue;
        const s32 nseg = stage_line_nsegs(st, l);
        // (sm_stage.h: a ledge is grabbable at the line end its flag names; debug_world.c draws them the same way)
        if (stage_line_surf(st, l, 0)->flags & SM_SURF_LEDGE_L) square(stage_line_end(st, l, false), lr, kLedge);
        if ((stage_line_surf(st, l, nseg - 1)->flags & SM_SURF_LEDGE_R) || (stage_line_surf(st, l, 0)->flags & SM_SURF_LEDGE_R))
            square(stage_line_end(st, l, true), lr, kLedge);
    }
}

static void flat_sink(void *u, Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4])
{
    (void)u;
    stagemod_flat_quad(a, b, c, d, ca, cb, cc, cd);
}

void simplegfx_stage_draw(const World *w, f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch)
{
    if (!world_stage(w)) return;
    const Stage view = world_stage_view(w);   // (as it is this frame: the moving platforms where they are)
    stagemod_flat_begin(stage_scale, vp, cc, ch);
    simplegfx_shapes(&view, flat_sink, NULL);
    stagemod_flat_end();
}
