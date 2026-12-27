// stagemod.c — see stagemod.h. Render thread; presentation only.
#include "stagemod.h"

#include <math.h>

#include "mesh.h"
#include "rmodel.h"
#include "sm_sim.h"
#include "tri2d.h"

#define VIG_SEG 48
#define MAX_VERTS (6 * 3 + 6 * VIG_SEG + 1500)

static struct {
    MeshImage *white;
    bool tried;
    u32 nv;
    Tri2dVert v[MAX_VERTS];
} G;

static bool white_up(void)
{
    if (G.white) return true;
    if (G.tried) return false;
    G.tried = true;
    u8 px[4] = { 255, 255, 255, 255 };
    RmImage im = { 1, 1, px };
    G.white = mesh_image_upload(&im, false, false);
    return G.white != NULL;
}

static void vert(f32 x, f32 y, const f32 c[4])
{
    if (G.nv >= MAX_VERTS) return;
    Tri2dVert *o = &G.v[G.nv++];
    o->x = x, o->y = y, o->u = 0.5F, o->v = 0.5F;
    for (int k = 0; k < 4; k++) o->mul[k] = c[k], o->add[k] = 0.0F;
}

static void screen(const f32 c[4])
{
    vert(-1.0F, -1.0F, c), vert(1.0F, -1.0F, c), vert(1.0F, 1.0F, c);
    vert(-1.0F, -1.0F, c), vert(1.0F, 1.0F, c), vert(-1.0F, 1.0F, c);
}

static void flush(Tri2dBlend blend)
{
    if (G.nv) tri2d_draw(G.white, G.v, G.nv, blend);
    G.nv = 0;
}

bool stagemod_hides_stage(const ThemeStageMod *m) { return m && m->on && ((m->hide & THEME_HIDE_STAGE) || m->silhouette); }

bool stagemod_silhouette(const ThemeStageMod *m) { return m && m->on && m->silhouette; }

bool stagemod_visible(const ThemeStageMod *m)
{
    return m && m->on && (m->tint_amount > 0.0F || m->vignette > 0.0F || m->light < 0.999F || m->light > 1.001F);
}

void stagemod_draw(const ThemeStageMod *m, f32 aspect)
{
    if (!stagemod_visible(m) || !white_up()) return;
    G.nv = 0;
    if (m->light < 1.0F) {   // a black veil
        const f32 c[4] = { 0.0F, 0.0F, 0.0F, 1.0F - m->light };
        screen(c);
    }
    if (m->tint_amount > 0.0F) {
        const f32 c[4] = { (f32)m->tint[0] / 255.0F, (f32)m->tint[1] / 255.0F, (f32)m->tint[2] / 255.0F, m->tint_amount };
        screen(c);
    }
    if (m->vignette > 0.0F) {   // a ring from a clear ellipse in the middle to the corners (past them), black at its outer edge
        const f32 in[4] = { 0.0F, 0.0F, 0.0F, 0.0F }, out[4] = { 0.0F, 0.0F, 0.0F, m->vignette };
        // (the screen's own shape: an ellipse on a wide picture, slightly rounder than it)
        const f32 ry = 0.62F, rx = aspect > 1.0F ? 0.62F + 0.08F * (1.0F - 1.0F / aspect) : 0.62F, k = 1.6F;
        for (s32 i = 0; i < VIG_SEG; i++) {
            const f32 a0 = 6.2831853F * (f32)i / (f32)VIG_SEG, a1 = 6.2831853F * (f32)(i + 1) / (f32)VIG_SEG;
            const f32 c0 = cosf(a0), s0 = sinf(a0), c1 = cosf(a1), s1 = sinf(a1);
            vert(rx * c0, ry * s0, in), vert(k * c0, k * s0, out), vert(k * c1, k * s1, out);
            vert(rx * c0, ry * s0, in), vert(k * c1, k * s1, out), vert(rx * c1, ry * s1, in);
        }
    }
    flush(TRI2D_ALPHA);
    if (m->light > 1.0F) {   // brighter: white added
        const f32 c[4] = { 1.0F, 1.0F, 1.0F, 0.5F * (m->light - 1.0F) };
        screen(c);
        flush(TRI2D_ADD);
    }
}

// --- the silhouette ---------------------------------------------------------------------------------------------------------
//
// The stage's own models are left out (hides_stage) and its collision drawn instead as solid shapes: a floor is a slab from its
// surface down to the ceiling under it (the main stage's underside; a floor with none under it gets a plain depth), a
// drop-through platform a thin slab, with a thin bright rim on every floor's upper edge and a faint glow above it. Collision
// is every game's own in the same Stage form, so one path covers all five (see data/themes/README.md "Weird themes" for why
// not the models: which of a stage's layers are "background" is per game and several games' stages don't say).
// ref: research/ui/mlg_theme.md "Look"

typedef struct Sil {
    const f32 *vp;   // world -> clip (a game camera), or NULL: the fixed camera
    Vec2 cc, ch;
    f32 sc;
    bool bad;        // a corner behind the camera: the shape isn't drawn
} Sil;

static Vec2 sil_clip(Sil *s, Vec2 p)
{
    p.x *= s->sc, p.y *= s->sc;
    if (!s->vp) return (Vec2){ (p.x - s->cc.x) / s->ch.x, (p.y - s->cc.y) / s->ch.y };
    const f32 *m = s->vp;
    const f32 w = m[3] * p.x + m[7] * p.y + m[15];
    if (w <= 1e-4F) {
        s->bad = true;
        return (Vec2){ 0, 0 };
    }
    return (Vec2){ (m[0] * p.x + m[4] * p.y + m[12]) / w, (m[1] * p.x + m[5] * p.y + m[13]) / w };
}

// A quad a b c d (in order round it) in world units with a colour at each corner. Clipped against the camera's near side in clip space (a long slab seen
// from a close, turned camera has corners behind the eye: the part in front is still drawn), then fanned into triangles.
typedef struct SilV { f32 x, y, w, c[4]; } SilV;

static SilV sil_vert(const Sil *s, Vec2 p, const f32 col[4])
{
    SilV o;
    p.x *= s->sc, p.y *= s->sc;
    if (!s->vp) o.x = (p.x - s->cc.x) / s->ch.x, o.y = (p.y - s->cc.y) / s->ch.y, o.w = 1.0F;
    else {
        const f32 *m = s->vp;
        o.w = m[3] * p.x + m[7] * p.y + m[15];
        o.x = m[0] * p.x + m[4] * p.y + m[12], o.y = m[1] * p.x + m[5] * p.y + m[13];
    }
    for (int k = 0; k < 4; k++) o.c[k] = col[k];
    return o;
}

static void sil_quad(Sil *s, Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4])
{
    const SilV in[4] = { sil_vert(s, a, ca), sil_vert(s, b, cb), sil_vert(s, c, cc), sil_vert(s, d, cd) };
    SilV out[8];
    int n = 0;
    const f32 eps = 1e-3F;
    for (int i = 0; i < 4; i++) {   // Sutherland-Hodgman against w >= eps
        const SilV *p = &in[i], *q = &in[(i + 1) & 3];
        const bool pin = p->w >= eps, qin = q->w >= eps;
        if (pin && n < 8) out[n++] = *p;
        if (pin != qin && n < 8) {
            const f32 t = (eps - p->w) / (q->w - p->w);
            SilV o;
            o.x = p->x + (q->x - p->x) * t, o.y = p->y + (q->y - p->y) * t, o.w = eps;
            for (int k = 0; k < 4; k++) o.c[k] = p->c[k] + (q->c[k] - p->c[k]) * t;
            out[n++] = o;
        }
    }
    if (n < 3) return;
    if (G.nv + (u32)(n - 2) * 3 > MAX_VERTS) flush(TRI2D_ALPHA);   // (a full batch is drawn and the next begins: over-blending keeps the order)
    for (int i = 1; i + 1 < n; i++) {
        const SilV *t[3] = { &out[0], &out[i], &out[i + 1] };
        for (int k = 0; k < 3; k++) vert(t[k]->x / t[k]->w, t[k]->y / t[k]->w, t[k]->c);
    }
}

// The ceiling just under (x, ytop) among the stage's lines: its height there, or -1e30 when there is none.
static f32 sil_below(const Stage *st, f32 x, f32 ytop)
{
    f32 best = -1e30F;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_CEIL || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            const Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            const f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
            if (x < x0 - 0.01F || x > x1 + 0.01F || x1 - x0 < 1e-4F) continue;
            const f32 y = a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
            if (y < ytop - 0.01F && y > best) best = y;
        }
    }
    return best;
}

void stagemod_silhouette_draw(const World *w, const ThemeStageMod *m, f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch)
{
    if (!world_stage(w) || !white_up()) return;
    const Stage view = world_stage_view(w), *st = &view;   // (as it is this frame: the moving platforms where they are)
    G.nv = 0;
    Sil s = { vp, cc, ch, stage_scale, false };
    const f32 bw = st->bounds.right - st->bounds.left;
    const f32 span = bw > 1.0F ? bw : 100.0F;
    const f32 rim = span * 0.0048F, glow = span * 0.016F, plat = span * 0.013F, deep = span * 0.07F;
    const f32 fill[4] = { 0.012F, 0.010F, 0.018F, 1.0F - (m ? m->glass : 0.0F) };   // (glass: the background shows through)
    // the rim and its glow: a cold white-blue, or the theme's `rim` colour (a hot edge toward white, a fading edge toward the colour)
    f32 rimc[4] = { 0.92F, 0.98F, 1.0F, 1.0F }, rimlo[4] = { 0.55F, 0.80F, 1.0F, 1.0F };
    f32 glow0[4] = { 0.75F, 0.95F, 1.0F, 0.0F }, glow1[4] = { 0.75F, 0.95F, 1.0F, 0.30F };
    if (m && m->has_rim) {
        for (int i = 0; i < 3; i++) {
            const f32 c = (f32)m->rim[i] / 255.0F;
            rimc[i] = c + (1.0F - c) * 0.35F, rimlo[i] = c * 0.85F, glow0[i] = glow1[i] = c;
        }
        glow1[3] = 0.38F;
    }
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            if (a.x > b.x) {
                const Vec2 t = a;
                a = b, b = t;
            }
            if (b.x - a.x < 1e-4F) continue;
            const bool pass = (stage_line_flags(st, l, i) & SM_SURF_PASS) != 0;
            f32 ba = a.y - (pass ? plat : deep), bb = b.y - (pass ? plat : deep);
            if (!pass) {   // down to the ceiling under each end when the stage has one
                const f32 ca = sil_below(st, a.x + 0.02F, a.y), cb = sil_below(st, b.x - 0.02F, b.y);
                if (ca > -1e29F) ba = ca;
                if (cb > -1e29F) bb = cb;
                if (ca > -1e29F && cb < -1e29F) bb = b.y - (a.y - ca);
                if (cb > -1e29F && ca < -1e29F) ba = a.y - (b.y - cb);
            }
            sil_quad(&s, a, b, (Vec2){ b.x, bb }, (Vec2){ a.x, ba }, fill, fill, fill, fill);
            sil_quad(&s, (Vec2){ a.x, a.y + glow }, (Vec2){ b.x, b.y + glow }, b, a, glow0, glow0, glow1, glow1);
            sil_quad(&s, a, b, (Vec2){ b.x, b.y - rim }, (Vec2){ a.x, a.y - rim }, rimc, rimc, rimlo, rimlo);
        }
    }
    flush(TRI2D_ALPHA);
}

// --- flat shapes for others (simplegfx.h: the SIMPLE graphics' stage) ------------------------------------------------------------------

static Sil s_flat;

void stagemod_flat_begin(f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch)
{
    s_flat = (Sil){ vp, cc, ch, stage_scale, false };
    G.nv = 0;
}

void stagemod_flat_quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, const f32 ca[4], const f32 cb[4], const f32 cc[4], const f32 cd[4])
{
    if (white_up()) sil_quad(&s_flat, a, b, c, d, ca, cb, cc, cd);
}

void stagemod_flat_end(void) { flush(TRI2D_ALPHA); }

f32 stagemod_ceiling_under(const Stage *st, f32 x, f32 y) { return sil_below(st, x, y); }

// --- the stage bursting into faces (the MLG final blow's KO; research/ui/mlg_theme.md "The KO") ------------------------------------------------
//
// The silhouette's slabs, cut into a few hundred irregular triangles (a grid whose inner corners are jittered, each cell two triangles), each
// flat-shaded in a rainbow colour and flung from the KO's point: a shock front goes out from it (a triangle waits for it), then each moves with
// its own velocity, slowing, with gravity, spins and tumbles (its width follows a cosine, both sides lit), shrinks and fades. A pure function of
// the time t (seconds since the burst began) and the stage: no state, no rand (a hash of the triangle's number).
#define BURST_TRIS 560
#define BURST_DEPTH 2.4F   // the chunks run this much deeper than the silhouette's slab: the part below it appears as the faces leave (an underbelly the flat shape never showed)
static Tri2dVert s_burst[BURST_TRIS * 3 + 6];

static u32 bhash(u32 x)
{
    x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
    return x;
}
static f32 bunit(u32 x) { return (f32)(bhash(x) & 0xffffffU) / 16777216.0F; }

static void rainbow(f32 h, f32 out[3])
{
    h = h - floorf(h);
    const f32 x = h * 6.0F;
    const s32 i = (s32)x;
    const f32 f = x - (f32)i;
    static const f32 tab[6][3] = { { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 }, { 0, 1, 1 }, { 0, 0, 1 }, { 1, 0, 1 } };
    const f32 *a = tab[i % 6], *b = tab[(i + 1) % 6];
    for (int k = 0; k < 3; k++) out[k] = 0.15F + 0.85F * (a[k] + (b[k] - a[k]) * f);
}

typedef struct BSlab { Vec2 a, b, c, d; } BSlab;   // top-left, top-right, bottom-right, bottom-left (world units)

static s32 burst_slabs(const Stage *st, BSlab *out, s32 cap, f32 span)
{
    const f32 plat = span * 0.013F, deep = span * 0.07F;
    s32 n = 0;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts && n < cap; i++) {
            Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            if (a.x > b.x) {
                const Vec2 t = a;
                a = b, b = t;
            }
            if (b.x - a.x < 1e-4F) continue;
            const bool pass = (stage_line_flags(st, l, i) & SM_SURF_PASS) != 0;
            f32 ba = a.y - (pass ? plat : deep), bb = b.y - (pass ? plat : deep);
            if (!pass) {
                const f32 ca = sil_below(st, a.x + 0.02F, a.y), cb = sil_below(st, b.x - 0.02F, b.y);
                if (ca > -1e29F) ba = ca;
                if (cb > -1e29F) bb = cb;
                if (ca > -1e29F && cb < -1e29F) bb = b.y - (a.y - ca);
                if (cb > -1e29F && ca < -1e29F) ba = a.y - (b.y - cb);
            }
            out[n++] = (BSlab){ a, b, (Vec2){ b.x, bb }, (Vec2){ a.x, ba } };
        }
    }
    return n;
}

static Vec2 bslab_at(const BSlab *s, f32 u, f32 v)
{
    const Vec2 t = { s->a.x + (s->b.x - s->a.x) * u, s->a.y + (s->b.y - s->a.y) * u };
    const Vec2 bo = { s->d.x + (s->c.x - s->d.x) * u, s->d.y + (s->c.y - s->d.y) * u };
    return (Vec2){ t.x + (bo.x - t.x) * v, t.y + (bo.y - t.y) * v };
}

void stagemod_burst_draw(const World *w, f32 stage_scale, const f32 vp[16], Vec2 cc, Vec2 ch, Vec2 ko, f32 t, u32 key)
{
    // (the slabs are read from the stage at the burst's first frames and kept: the World's stage changes under the results' hand-over)
    static struct { u32 key; bool have; s32 ns; f32 span; BSlab slabs[48]; } C;
    if (!white_up()) return;
    if (!C.have || C.key != key) {
        const Stage *st = world_stage(w);
        if (!st) return;
        const f32 bw = st->bounds.right - st->bounds.left;
        C.span = bw > 1.0F ? bw : 100.0F;
        C.ns = burst_slabs(st, C.slabs, 48, C.span);
        C.key = key, C.have = C.ns > 0;
    }
    const f32 span = C.span;
    BSlab *slabs = C.slabs;
    const s32 ns = C.ns;
    if (!ns) return;
    f32 area = 0.0F;
    for (s32 i = 0; i < ns; i++) {
        const f32 sw = slabs[i].b.x - slabs[i].a.x, sh = (slabs[i].a.y - slabs[i].d.y + slabs[i].b.y - slabs[i].c.y) * 0.5F;
        area += sw * (sh > 0.0F ? sh : 0.0F) * BURST_DEPTH;
    }
    f32 cs = sqrtf(area / (BURST_TRIS * 0.5F * 0.85F) + 1e-6F);
    u32 ntri = 0;
    Sil sl = { vp, cc, ch, stage_scale, false };
    for (int pass = 0; pass < 2; pass++) {   // (a second try with bigger cells when the first count overflowed)
        ntri = 0;
        bool over = false;
        for (s32 si = 0; si < ns && !over; si++) {
            const BSlab *S = &slabs[si];
            const f32 sw = S->b.x - S->a.x, sh = (S->a.y - S->d.y + S->b.y - S->c.y) * 0.5F;
            const s32 nu = (s32)(sw / cs + 0.5F) < 1 ? 1 : (s32)(sw / cs + 0.5F), nv = (s32)(sh * BURST_DEPTH / cs + 0.5F) < 1 ? 1 : (s32)(sh * BURST_DEPTH / cs + 0.5F);
            if (ntri + (u32)(nu * nv * 2) > BURST_TRIS) {
                over = true;
                break;
            }
            for (s32 j = 0; j < nv; j++)
                for (s32 i = 0; i < nu; i++) {
                    Vec2 q[4];   // the cell's corners: jittered inner nodes (shared with the neighbour: the node's own hash)
                    for (int k = 0; k < 4; k++) {
                        const s32 ni = i + (k == 1 || k == 2), nj = j + (k >= 2);
                        f32 u = (f32)ni / (f32)nu, v = (f32)nj / (f32)nv * BURST_DEPTH;
                        const u32 nh = (u32)(si * 7919 + nj * 131 + ni * 17);
                        if (ni > 0 && ni < nu) u += (bunit(nh * 2 + 1) - 0.5F) * 0.7F / (f32)nu;
                        if (nj > 0 && nj < nv) v += (bunit(nh * 2 + 2) - 0.5F) * 0.7F * BURST_DEPTH / (f32)nv;
                        q[k] = bslab_at(S, u, v);
                    }
                    const bool flip = bhash((u32)(si * 977 + j * 53 + i)) & 1u;
                    const Vec2 tri[2][3] = { { q[0], q[1], flip ? q[3] : q[2] }, { q[2], q[3], flip ? q[1] : q[0] } };
                    for (int h = 0; h < 2; h++) {
                        const Vec2 *tp = tri[h];
                        const u32 id = (u32)(si * 100003 + j * 1009 + i * 2 + h);
                        const Vec2 cen = { (tp[0].x + tp[1].x + tp[2].x) / 3.0F, (tp[0].y + tp[1].y + tp[2].y) / 3.0F };
                        Vec2 dir = { cen.x - ko.x, cen.y - ko.y };
                        const f32 dist = sqrtf(dir.x * dir.x + dir.y * dir.y);
                        if (dist > 1e-3F) dir.x /= dist, dir.y /= dist;
                        else dir = (Vec2){ 0.0F, 1.0F };
                        const f32 tt = t - dist / (span * 3.5F) - bunit(id * 3 + 5) * 0.08F;
                        f32 ang = 0.0F, sx = 1.0F, sy = 1.0F, alpha = 1.0F, px = 0.0F, py = 0.0F, light = 1.0F;
                        const f32 hue = bunit(id * 5 + 1);
                        const bool extra = (q[0].y + q[2].y) * 0.0F + (f32)(j + 0.5F) / (f32)nv * BURST_DEPTH > 1.0F;
                        if (extra && tt <= 0.0F) continue;   // (the underbelly: only once it is thrown)
                        if (tt > 0.0F) {
                            const f32 spd = span * (0.35F + 0.9F * bunit(id * 7 + 2)), slow = tt / (1.0F + 1.6F * tt);
                            const f32 wr = (bunit(id * 11 + 3) - 0.5F) * 16.0F, tw = (3.0F + 7.0F * bunit(id * 13 + 4)) * (bunit(id * 17 + 5) < 0.5F ? -1.0F : 1.0F);
                            px = dir.x * spd * slow * 1.3F + (bunit(id * 19 + 6) - 0.5F) * span * 0.15F * slow;
                            py = dir.y * spd * slow * 1.3F + span * 0.18F * slow - span * 0.55F * tt * tt * 0.5F;   // (gravity: the fall starts after the throw)
                            ang = wr * tt / (1.0F + 0.8F * tt);
                            const f32 tum = tw * tt / (1.0F + 0.8F * tt);
                            sy = fabsf(cosf(tum)) * 0.9F + 0.1F;
                            light = 0.6F + 0.4F * fabsf(cosf(tum));
                            const f32 k = tt / 1.6F;
                            sx = 1.0F + 0.9F * (k < 0.4F ? k / 0.4F : 1.0F) - 0.6F * (k > 0.7F ? (k > 1.0F ? 1.0F : (k - 0.7F) / 0.3F) : 0.0F);
                            const f32 f = (tt - 0.45F) / 1.2F;
                            alpha = (extra ? (tt * 8.0F > 1.0F ? 1.0F : tt * 8.0F) : 1.0F) * (f <= 0.0F ? 1.0F : f >= 1.0F ? 0.0F : 1.0F - f * f * (3.0F - 2.0F * f));
                        }
                        if (alpha <= 0.002F) continue;
                        f32 rgb[3];
                        rainbow(hue + 0.12F * (tt > 0.0F ? tt : 0.0F), rgb);
                        const f32 col[4] = { rgb[0] * light, rgb[1] * light, rgb[2] * light, alpha };
                        const f32 ca = cosf(ang), sa = sinf(ang);
                        Vec2 p[3];
                        for (int k = 0; k < 3; k++) {
                            f32 lx = (tp[k].x - cen.x) * sx, ly = (tp[k].y - cen.y) * sx * sy;   // (the tumble squeezes it across its axis)
                            p[k] = (Vec2){ cen.x + px + lx * ca - ly * sa, cen.y + py + lx * sa + ly * ca };
                        }
                        sl.bad = false;
                        const Vec2 c0 = sil_clip(&sl, p[0]), c1 = sil_clip(&sl, p[1]), c2 = sil_clip(&sl, p[2]);
                        if (sl.bad || ntri >= BURST_TRIS) continue;
                        const Vec2 cp[3] = { c0, c1, c2 };
                        for (int k = 0; k < 3; k++) {
                            Tri2dVert *o = &s_burst[ntri * 3 + (u32)k];
                            o->x = cp[k].x, o->y = cp[k].y, o->u = 0.5F, o->v = 0.5F;
                            for (int m = 0; m < 4; m++) o->mul[m] = col[m], o->add[m] = 0.0F;
                        }
                        ntri++;
                    }
                }
        }
        if (!over) break;
        cs *= 1.35F;
    }
    if (ntri) tri2d_draw(G.white, s_burst, ntri * 3, TRI2D_ALPHA);
}
