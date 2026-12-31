// csslattice.c — the character select's hex lattice, placement and lenses (csslattice.h). Sim code:
// no libm, no libc sort (an insertion sort with total orders), no I/O.
#include <stdlib.h>
#include <string.h>

#include "../fsession.h"
#include "ult_fighters.h"
#include "css_roster_order.h"   // kCssRosterOrder: data/css/roster_order.txt, compiled in (CMakeLists.txt)

_Static_assert(CSS_LAT_CELLS == SESSION_MAX_CELLS, "the lattice holds every cell");
_Static_assert(CSS_LAT_GAMES == MGAME_COUNT, "a slice per game");

#define SQRT3 1.7320508F
static const f32 kCornerCos[6] = { 0.8660254F, 0.0F, -0.8660254F, -0.8660254F, 0.0F, 0.8660254F };   // 30 + 60 k degrees
static const f32 kCornerSin[6] = { 0.5F, 1.0F, 0.5F, -0.5F, -1.0F, -0.5F };
static const s32 kDir[6][2] = { { 1, 0 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { 0, -1 }, { 1, -1 } };

static s32 floor_s32(f32 x)
{
    s32 i = (s32)x;
    return (f32)i > x ? i - 1 : i;
}

void css_lat_hex(const CssLattice *L, f32 cx, f32 cy, f32 k, f32 out[12])
{
    for (s32 c = 0; c < 6; c++) {
        f32 lx = L->R * k * L->sx * kCornerCos[c], ly = L->R * k * L->sy * kCornerSin[c];
        out[2 * c] = cx + lx * L->tc - ly * L->ts;
        out[2 * c + 1] = cy + lx * L->ts + ly * L->tc;
    }
}

s32 css_lat_find(const CssLattice *L, s32 i, s32 j)
{
    for (s32 q = 0; q < L->nslot; q++)
        if (L->slot[q].i == i && L->slot[q].j == j) return q;
    return -1;
}

// ---- the roster order (the compiled-in roster_order.txt) ----

// The local preview's order text (css_lattice_order_override), NULL: the compiled-in one.
static const char *s_order_override;

void css_lattice_order_override(const char *text) { s_order_override = text; }
const char *css_lattice_order_text(void) { return s_order_override ? s_order_override : kCssRosterOrder; }
const char *css_lattice_order_compiled(void) { return kCssRosterOrder; }

// A decimal number ("98.6") from p, before end; *ok false without digits. The same bytes on every peer (no libm,
// no locale).
static f32 parse_num(const char *p, const char *end, bool *ok)
{
    while (p < end && *p == ' ') p++;
    s32 whole = 0, frac = 0, scale = 1;
    bool any = false, dot = false;
    for (; p < end; p++) {
        if (*p >= '0' && *p <= '9') {
            any = true;
            if (!dot) whole = whole * 10 + (*p - '0');
            else if (scale < 100000) frac = frac * 10 + (*p - '0'), scale *= 10;
        } else if (*p == '.' && !dot) dot = true;
        else break;
    }
    *ok = any;
    return (f32)whole + (f32)frac / (f32)scale;
}

// "Name (x, y): id id ..." per line, '#' comments. y >= 50: the Nintendo block.
void css_order_parse(const char *text, CssOrder *o)
{
    memset(o, 0, sizeof *o);
    const char *p = text;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        const char *colon = memchr(p, ':', len);
        if (p[0] != '#' && colon && o->nfr < CSS_ORDER_MAX_FR) {
            s32 fr = o->nfr++;
            const char *paren = colon;
            while (paren > p && *paren != '(') paren--;
            const char *name_end = *paren == '(' ? paren : colon;
            while (name_end > p && name_end[-1] == ' ') name_end--;
            size_t nl = (size_t)(name_end - p);
            if (nl > sizeof o->name[0] - 1) nl = sizeof o->name[0] - 1;
            memcpy(o->name[fr], p, nl);
            // (x, y) in the parentheses; a line without them sits mid-way along x, at the bottom
            o->x[fr] = 50.0F, o->y[fr] = 0.0F;
            if (*paren == '(') {
                bool ok;
                f32 v = parse_num(paren + 1, colon, &ok);
                if (ok) o->x[fr] = v;
                const char *comma = memchr(paren, ',', (size_t)(colon - paren));
                if (comma && (v = parse_num(comma + 1, colon, &ok), ok)) o->y[fr] = v;
            }
            o->nin[fr] = o->y[fr] >= 50.0F;
            s16 rank = 0;
            const char *q = colon + 1, *end = p + len;
            while (q < end) {
                while (q < end && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
                const char *s = q;
                while (q < end && *q != ' ' && *q != '\t' && *q != '\r') q++;
                if (q > s && o->nid < CSS_ORDER_MAX_ID) {
                    CssOrderId *e = &o->id[o->nid++];
                    size_t n = (size_t)(q - s) < sizeof e->id - 1 ? (size_t)(q - s) : sizeof e->id - 1;
                    memcpy(e->id, s, n);
                    e->id[n] = 0;
                    e->fr = (s16)fr, e->rank = rank++;
                }
            }
        }
        p += len + (eol ? 1 : 0);
    }
}

// A display name in snake_case: "Chun-Li" -> "chun_li".
static void snake(const char *s, char *out, size_t n)
{
    size_t k = 0;
    bool sep = false;
    for (; *s && k + 1 < n; s++) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum) {
            sep = k > 0;
            continue;
        }
        if (sep && k + 2 < n) out[k++] = '_';
        sep = false;
        out[k++] = c;
    }
    out[k] = 0;
}

static s32 order_find(const CssOrder *o, const char *id, const bool *used)
{
    for (s32 i = 0; i < o->nid; i++)
        if ((!used || !used[i]) && !strcmp(o->id[i].id, id)) return i;
    return -1;
}

// ---- sorting: an insertion sort (stable) by a total order ----

typedef struct SortCtx {
    const CssLattice *L;
    const s32 *key0, *key1, *key2;   // per cell (the cell order)
} SortCtx;

static void isort(s32 *a, s32 n, const SortCtx *x, int (*cmp)(const SortCtx *, s32, s32))
{
    for (s32 i = 1; i < n; i++) {
        s32 v = a[i], j = i - 1;
        while (j >= 0 && cmp(x, a[j], v) > 0) a[j + 1] = a[j], j--;
        a[j + 1] = v;
    }
}

static int cmp_cells(const SortCtx *x, s32 a, s32 b)
{
    if (x->key0[a] != x->key0[b]) return x->key0[a] - x->key0[b];
    if (x->key1[a] != x->key1[b]) return x->key1[a] - x->key1[b];
    if (x->key2[a] != x->key2[b]) return x->key2[a] - x->key2[b];
    return a - b;
}

// Column by column: by where a slot lies along the rows (half-cell buckets), then down.
s32 css_lat_column(const CssLattice *L, f32 x, f32 y)
{
    const f32 col = 0.5F * SQRT3 * L->R * L->sx;
    return floor_s32((x * L->tc + y * L->ts) / col + 0.5F);
}
static s32 column_of(const CssLattice *L, const CssLatSlot *s) { return css_lat_column(L, s->x, s->y); }
static int cmp_columns(const SortCtx *x, s32 a, s32 b)
{
    const CssLatSlot *sa = &x->L->slot[a], *sb = &x->L->slot[b];
    s32 ua = column_of(x->L, sa), ub = column_of(x->L, sb);
    if (ua != ub) return ua - ub;
    if (sa->j != sb->j) return sa->j - sb->j;
    return a - b;
}

// An insertion sort (stable) of a by key[a[k]] ascending, ties by the index itself: a total order.
static void ksort(s32 *a, s32 n, const f32 *key)
{
    for (s32 i = 1; i < n; i++) {
        s32 v = a[i], j = i - 1;
        while (j >= 0 && (key[a[j]] > key[v] || (key[a[j]] == key[v] && a[j] > v))) a[j + 1] = a[j], j--;
        a[j + 1] = v;
    }
}

bool css_lat_in_convex(const f32 *poly, s32 n, f32 x, f32 y)
{
    bool pos = false, neg = false;
    for (s32 k = 0; k < n; k++) {
        const f32 ax = poly[2 * k], ay = poly[2 * k + 1], bx = poly[2 * ((k + 1) % n)], by = poly[2 * ((k + 1) % n) + 1];
        const f32 c = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
        pos |= c > 0.0F, neg |= c < 0.0F;
    }
    return !(pos && neg);
}

// The Random button's hexagon (CssLattice.rnd) at cell radius R: the lattice's six neighbour directions at
// CSS_RANDOM_K cells, the right three (right, lower right, upper right) moved CSS_RANDOM_E cells along the rows and
// the left three back; placed with its rightmost corner at x = xr and its lowest at y = yb.
static void random_poly(const CssLattice *L, f32 R, f32 xr, f32 yb, f32 out[12])
{
    const f32 nd = sm_sqrtf(L->ax * L->ax + L->ay * L->ay), k = CSS_RANDOM_K * R / nd, e = CSS_RANDOM_E * R;
    const f32 ux = L->ax / nd, uy = L->ay / nd;
    f32 mx = -1e30F, my = -1e30F;
    for (s32 j = 0; j < 6; j++) {
        const f32 s = j >= 2 && j <= 4 ? -e : e;
        const f32 x = ((f32)kDir[j][0] * L->ax + (f32)kDir[j][1] * L->bx) * k + s * ux;
        const f32 y = ((f32)kDir[j][0] * L->ay + (f32)kDir[j][1] * L->by) * k + s * uy;
        out[2 * j] = x, out[2 * j + 1] = y;
        mx = mx > x ? mx : x, my = my > y ? my : y;
    }
    for (s32 j = 0; j < 6; j++) out[2 * j] += xr - mx, out[2 * j + 1] += yb - my;
}

// The wings' Random button: the hexagon of the rows' direction (corners left and right, flat top and bottom, turned with the rows' tilt), `wl`
// wide along the rows, as tall as the band lets it be once turned. Its corners relative to its middle; the returned width is the turned shape's.
static f32 wing_hex(const CssLattice *L, f32 wl, f32 out[12], f32 *maxx)
{
    const f32 a = 0.5F * wl, b = (0.5F * L->wing_rh - 0.25F * wl * L->ts) / L->tc;
    const f32 s = 0.5774F * b < a ? 0.5774F * b : a, f = a - s;   // (the ends' slants are a regular hexagon's: only the flat top and bottom grow, until the width is under theirs)
    const f32 lx[6] = { a, f, -f, -a, -f, f }, ly[6] = { 0.0F, b, b, 0.0F, -b, -b };
    f32 x0 = 1e30F, x1 = -1e30F;
    for (s32 k = 0; k < 6; k++) {
        out[2 * k] = lx[k] * L->tc - ly[k] * L->ts, out[2 * k + 1] = lx[k] * L->ts + ly[k] * L->tc;
        x0 = x0 < out[2 * k] ? x0 : out[2 * k], x1 = x1 > out[2 * k] ? x1 : out[2 * k];
    }
    *maxx = x1;
    return x1 - x0;
}

// The `wl` whose turned shape is `w` wide.
static f32 wing_fit(const CssLattice *L, f32 w)
{
    f32 lo = 0.2F, hi = 3.0F * L->wing_rh, tmp[12], mx;
    for (s32 k = 0; k < 28; k++) {
        const f32 mid = 0.5F * (lo + hi);
        if (wing_hex(L, mid, tmp, &mx) < w) lo = mid;
        else hi = mid;
    }
    return 0.5F * (lo + hi);
}

void css_wing_random(const CssLattice *L, f32 w, f32 out[12])
{
    f32 mx;
    wing_hex(L, wing_fit(L, w), out, &mx);
    for (s32 k = 0; k < 6; k++) out[2 * k] += L->wing_rx - mx, out[2 * k + 1] += L->wing_ry;
}

f32 css_wing_slice(const CssLattice *L) { return L->wing_slice; }

f32 css_wing_frame(const CssLattice *L)
{
    const f32 bw = 1.8F * L->panel_r;   // (the box's width)
    return L->tune.wing_view_h > bw ? L->tune.wing_view_h : bw;
}

// ---- the wings' hexagon window (presentation: the view and the layout lab) ----

f32 css_wing_hex_aspect(const CssLattice *L) { return SQRT3 * 0.5F * L->sx / L->sy; }   // (width sqrt3 r sx over height 2 r sy)

f32 css_wing_hex(const CssLattice *L, f32 h, f32 cx, f32 bottom, f32 out[12])
{
    const f32 r = 0.5F * h / L->sy;
    f32 low = 0.0F;
    for (s32 c = 0; c < 6; c++) {
        const f32 lx = r * L->sx * kCornerCos[c], ly = r * L->sy * kCornerSin[c];
        out[2 * c] = lx * L->tc - ly * L->ts, out[2 * c + 1] = lx * L->ts + ly * L->tc;
        if (out[2 * c + 1] > low) low = out[2 * c + 1];
    }
    const f32 cy = bottom - low;
    for (s32 c = 0; c < 6; c++) out[2 * c] += cx, out[2 * c + 1] += cy;
    return cy;
}

static f32 fmin_(f32 a, f32 b) { return a < b ? a : b; }
static f32 fmax_(f32 a, f32 b) { return a > b ? a : b; }

void css_hex_framing(const f32 crop[4], const f32 body[4], f32 img_aspect, f32 win_aspect, f32 zoom_max, f32 zoom_mul, f32 dx, f32 dy, f32 out[4],
                     f32 *zoom_out)
{
    const f32 ch = fmax_(crop[3] - crop[1], 1e-3F), bh = fmax_(body[3] - body[1], 1e-3F);
    // how much of the figure the crop holds: 0 at CSS_HEX_SHARE_SQUAT or more (a squat fighter), 1 at CSS_HEX_SHARE_TALL or less (a tall one)
    const f32 t = fmin_(fmax_((CSS_HEX_SHARE_SQUAT - ch / bh) / (CSS_HEX_SHARE_SQUAT - CSS_HEX_SHARE_TALL), 0.0F), 1.0F);
    f32 cut = body[1] + (CSS_HEX_CUT_SQUAT + (CSS_HEX_CUT_TALL - CSS_HEX_CUT_SQUAT) * t) * bh;   // (the cut line, v)
    // never above the crop's bottom (as far as the figure goes): a crop low in the picture (Brawl's Olimar's, under his Pikmin's leaf, the
    // silhouette's top) keeps all of it
    cut = fmax_(cut, fmin_(crop[3], body[3] + CSS_HEX_MARGIN * bh));
    // the window: its bottom on the cut line, its top the crop's (the portrait's own headroom) but never further over the silhouette
    // than CSS_HEX_MARGIN of its height (a squat fighter's loose crop), CSS_HEX_HEADROOM of the window above that
    const f32 top0 = fmax_(crop[1], body[1] - CSS_HEX_MARGIN * bh), ia = fmax_(img_aspect, 1e-3F);
    f32 sh = fmax_((cut - top0) / (1.0F - CSS_HEX_HEADROOM), 1e-2F), top = top0 - CSS_HEX_HEADROOM * sh;
    // a squat (round) fighter is fitted across too: the window at least CSS_HEX_FIT_W of the silhouette's width (as far as it is squat),
    // the figure kept in the middle of what that adds
    const f32 wide = (1.0F - t) * CSS_HEX_FIT_W * (body[2] - body[0]) * ia / fmax_(win_aspect, 1e-3F);
    if (wide > sh) top -= 0.5F * (wide - sh), sh = wide;
    if (sh > zoom_max * ch) sh = zoom_max * ch;
    sh *= zoom_mul > 0.0F ? zoom_mul : 1.0F;   // (about its top)
    const f32 sw = sh * win_aspect / ia, mx = 0.5F * (crop[0] + crop[2]);
    out[0] = mx - 0.5F * sw + dx * sw, out[2] = mx + 0.5F * sw + dx * sw;
    out[1] = top + dy * sh, out[3] = top + sh + dy * sh;
    if (zoom_out) *zoom_out = sh / ch;
}

// ---- the lattice at one size ----

typedef struct Build {
    s32 K, ni, nj;
    s16 *lut;            // (i + 2K) + (j + K) * ni -> slot, -1
    s32 cap;             // slots the lut covers
    f32 top;             // the roster's top edge (UI units): the slices layout leaves a strip for the slice labels
    bool strip;          // the players' hexagons in a row of their own along the bottom (no flowers)
    bool wings;          // the wings layout: the roster above the players' row of eight boxes, no Random button
    f32 mx;              // a margin taken off both sides of the roster's area (UI units): the centring (css_lattice_build)
} Build;

static s32 lut_at(const Build *b, s32 i, s32 j)
{
    i += 2 * b->K, j += b->K;
    if (i < 0 || j < 0 || i >= b->ni || j >= b->nj) return -1;
    return b->lut[i + j * b->ni];
}

// The roster slots and flowers at radius R; returns the capacity (slots that aren't a flower's).
static s32 lattice_at(CssLattice *L, Build *b, f32 R, bool zig)
{
    const f32 W = UI_SPACE_W, H = UI_SPACE_H, u = UI_SPACE_H / 1080.0F;
    L->R = R;
    L->ox = W * 0.5F, L->oy = H * 0.5F;
    L->ax = SQRT3 * R * L->sx * L->tc, L->ay = SQRT3 * R * L->sx * L->ts;
    L->bx = SQRT3 * R * L->sx * 0.5F * L->tc - 1.5F * R * L->sy * L->ts;
    L->by = SQRT3 * R * L->sx * 0.5F * L->ts + 1.5F * R * L->sy * L->tc;
    s32 K = (s32)(W / R) + 4;
    if (K * 4 + 1 > b->ni || K * 2 + 1 > b->nj) {   // grow the scratch lut
        free(b->lut);
        b->ni = 4 * K + 1, b->nj = 2 * K + 1;
        b->lut = malloc((size_t)b->ni * (size_t)b->nj * sizeof *b->lut);
    }
    b->K = K;
    for (s32 n = 0; n < b->ni * b->nj; n++) b->lut[n] = -1;
    f32 hx[12];
    css_lat_hex(L, 0.0F, 0.0F, 1.0F, hx);
    const bool wg = b->wings;
    // the roster's area: the tune's span of the usable width (less the centring's margins), and its share of the height above the
    // players' row, the rest split above and below (the game labels stay just above it: label_y)
    const f32 ux0 = 6.0F * u, uw = W - 2.0F * u - ux0;
    const f32 xl = ux0 + L->tune.span0 * uw + b->mx, xr = ux0 + L->tune.span1 * uw - b->mx;
    const f32 yt0 = b->top, yb0 = H - L->tune.bottom_h - (wg ? L->tune.wing_h : 0.0F), cut = (1.0F - L->tune.area_h) * (yb0 - yt0);
    const f32 yt = yt0 + 0.5F * cut, yb = yb0 - 0.5F * cut;
    L->label_y = yt - 0.5F * CSS_SLICE_HEAD;
    if (wg) L->oy = 0.5F * (yt + yb);   // (the roster's own middle)
    // The Random button: its wide hexagon in the bottom-right corner (as far from the edge and the bar as the players'
    // hexagons are from the bar), and the same hexagon grown by a quarter cell, which no roster cell may touch.
    // The row (b->strip): the players' hexagons centred along the bottom, above the rules bar, a corner distance
    // of CSS_ROW_PANEL_K cells each (corners along the lattice's neighbours: about 2 r wide, 1.9 r tall). The
    // roster leaves a notch round the row and fills the rest of the bottom.
    const f32 pr = CSS_ROW_PANEL_K * R, pgap = 0.2F * pr, row_w = (f32)CSS_LAT_PLAYERS * 2.0F * pr + (f32)(CSS_LAT_PLAYERS - 1) * pgap;
    const f32 pcy = yb - 0.95F * pr - 1.2F, pad = 0.25F * R, ny0 = pcy - 0.95F * pr - pad;
    // The Random button: its wide hexagon in the bottom-right corner (as far from the edge and the bar as the players'
    // hexagons are from the bar), and the same hexagon grown by a quarter cell, which no roster cell may touch. A row
    // that would reach it moves left; one too wide for that (big cells: a small roster) keeps its place and the
    // button sits above its right end instead.
    f32 rp[12], rpad[12], rcx = 0.5F * W;
    for (s32 up = 0; up < 2 && !wg; up++) {
        random_poly(L, R, W - 1.2F, up ? ny0 - 1.2F : yb - 1.2F, rp);
        f32 mx = 0.0F, my = 0.0F, rx0 = 1e30F;
        for (s32 c = 0; c < 6; c++) mx += rp[2 * c] / 6.0F, my += rp[2 * c + 1] / 6.0F;
        for (s32 c = 0; c < 6; c++) {
            f32 dx = rp[2 * c] - mx, dy = rp[2 * c + 1] - my, d = sm_sqrtf(dx * dx + dy * dy), k = d > 1e-6F ? (d + pad) / d : 1.0F;
            rpad[2 * c] = mx + dx * k, rpad[2 * c + 1] = my + dy * k;
            rx0 = rx0 < rpad[2 * c] ? rx0 : rpad[2 * c];
        }
        rcx = 0.5F * W;
        if (!b->strip || up || rcx + 0.5F * row_w + pad + pgap <= rx0) break;
        rcx = rx0 - pgap - pad - 0.5F * row_w;
        if (rcx - 0.5F * row_w - pad >= xl) break;
    }
    L->rnd_ok = true;
    if (!wg) memcpy(L->rnd, rp, sizeof L->rnd);
    const f32 nx0 = rcx - 0.5F * row_w - pad, nx1 = rcx + 0.5F * row_w + pad;
    L->nslot = 0;
    for (s32 j = -K; j <= K; j++)
        for (s32 i = -2 * K; i <= 2 * K; i++) {
            f32 x = L->ox + (f32)i * L->ax + (f32)j * L->bx, y = L->oy + (f32)i * L->ay + (f32)j * L->by;
            bool full = wg || !css_lat_in_convex(rpad, 6, x, y);
            for (s32 c = 0; c < 6 && full; c++)
                if (x + hx[2 * c] < xl || x + hx[2 * c] > xr || y + hx[2 * c + 1] < yt || y + hx[2 * c + 1] > yb ||
                    (!wg && b->strip && x + hx[2 * c] > nx0 && x + hx[2 * c] < nx1 && y + hx[2 * c + 1] > ny0) ||
                    (!wg && css_lat_in_convex(rpad, 6, x + hx[2 * c], y + hx[2 * c + 1])))
                    full = false;
            if (full && !wg) {   // (a corner of the button inside the cell)
                f32 cell[12];
                for (s32 c = 0; c < 12; c++) cell[c] = hx[c] + ((c & 1) ? y : x);
                for (s32 c = 0; c < 6 && full; c++) full = !css_lat_in_convex(cell, 6, rpad[2 * c], rpad[2 * c + 1]);
            }
            if (!full) continue;
            if (L->nslot >= CSS_LAT_SLOTS) return 0;   // too small a cell (never the fit's)
            CssLatSlot *s = &L->slot[L->nslot];
            memset(s, 0, sizeof *s);
            s->x = x, s->y = y, s->i = (s16)i, s->j = (s16)j, s->owner = -1;
            b->lut[(i + 2 * K) + (j + K) * b->ni] = (s16)L->nslot++;
        }
    if (wg) {   // the columns of boxes down both edges (ports alternate sides), the roster between them
        L->strip = true, L->wings = true, L->rect = true;
        const f32 m = CSS_WING_M, g = CSS_WING_GAP, ph = L->tune.wing_h - 2.0F * m;
        // The Random button: its left part (the black one, the "?" centred on the line between the corners next to its left point, room to spare
        // beyond it) is the narrowest it gets; its widest has the picture a 16:9 beside that part. (wing_hex needs the height.) The row of eight
        // boxes fits between the stock count (the narrowest width, at the left end) and the Random button at its widest (the right end).
        L->wing_rh = 0.85F * ph;   // (a little under the band)
        L->wing_slice = 0.85F * 0.5F * L->wing_rh / L->tc;
        f32 tmp[12], tmx;
        L->wing_rw0 = wing_hex(L, L->wing_slice, tmp, &tmx);
        f32 wl1 = L->wing_slice + (16.0F / 9.0F) * L->wing_rh;   // (the picture is as tall as the hexagon at that width: 16:9 of it, a little less for the end's slants)
        for (s32 k = 0; k < 4; k++) wl1 = L->wing_slice + (16.0F / 9.0F) * 0.92F * 2.0F * ((0.5F * L->wing_rh - 0.25F * wl1 * L->ts) / L->tc);
        L->wing_rw1 = wing_hex(L, wl1, tmp, &tmx);
        const f32 pw = (W - 2.0F * m - L->wing_rw0 - L->wing_rw1 - 9.0F * g) * 0.125F;
        L->wing_h = L->tune.wing_h, L->panel_r = pw / 1.8F, L->panel_k = ph / pw;
        L->wing_cx = 0.5F * (W + L->wing_rw0 - L->wing_rw1), L->wing_pitch = pw + g;   // (centred between the stock count and the wide button)
        L->wing_rx = W - m, L->wing_ry = H - L->tune.bottom_h - m - 0.5F * ph,
        css_wing_random(L, L->wing_rw1, L->rnd);
        // the stock count's box: the room the row keeps at its left end (the Random button's narrowest width), as tall as the button
        L->rules[0] = m, L->rules[1] = L->wing_ry - 0.5F * L->wing_rh, L->rules[2] = L->wing_rw0, L->rules[3] = L->wing_rh;
        for (s32 p = 0; p < CSS_LAT_PLAYERS; p++) {
            const f32 x = L->wing_cx + ((f32)p - 0.5F * (f32)(CSS_LAT_PLAYERS - 1)) * (pw + g), y = H - L->tune.bottom_h - m - 0.5F * ph;
            for (s32 k = 0; k < 7; k++) L->flower[p][k] = -1;
            L->panel[p][0] = x, L->panel[p][1] = y;
        }
        return L->nslot;
    }
    // The row: clear of the roster, so it never moves for a join.
    if (b->strip) {
        L->strip = true;
        L->panel_r = pr;
        for (s32 p = 0; p < CSS_LAT_PLAYERS; p++) {
            for (s32 k = 0; k < 7; k++) L->flower[p][k] = -1;
            L->panel[p][0] = rcx - 0.5F * row_w + pr + (f32)p * (2.0F * pr + pgap), L->panel[p][1] = pcy;
        }
        return L->nslot;
    }
    // Four flowers down the left edge: the slot nearest each spot whose six neighbours are slots too,
    // clear of the flowers before it.
    for (s32 p = 0; p < CSS_LAT_PLAYERS; p++) {
        for (s32 k = 0; k < 7; k++) L->flower[p][k] = -1;
        // one column down the left edge; with cells too big for four flowers in a column (zig), two columns,
        // P1 and P3 at the edge, P2 and P4 a flower further in, interleaved
        f32 tx = 2.6F * R + (zig && (p & 1) ? 3.6F * R : 0.0F), ty = H * ((f32)p + 0.5F) / (f32)CSS_LAT_PLAYERS, bd = 1e30F;
        s32 best = -1;
        for (s32 q = 0; q < L->nslot; q++) {
            const CssLatSlot *c = &L->slot[q];
            if (c->owner >= 0) continue;
            f32 d = (c->x - tx) * (c->x - tx) + (c->y - ty) * (c->y - ty);
            if (d >= bd) continue;
            bool ok = true;
            for (s32 k = 0; k < 6 && ok; k++) {
                s32 nq = lut_at(b, c->i + kDir[k][0], c->j + kDir[k][1]);
                ok = nq >= 0 && L->slot[nq].owner < 0;
            }
            if (ok) bd = d, best = q;
        }
        // the four stack down the left edge (a flower pushed further in means the cells are too big for it)
        if (best < 0 || L->slot[best].x > tx + 1.9F * R || (!zig && L->slot[best].x > 4.5F * R)) return 0;
        L->flower[p][0] = (s16)best, L->slot[best].owner = (s8)p;
        for (s32 k = 0; k < 6; k++) {
            s32 nq = lut_at(b, L->slot[best].i + kDir[k][0], L->slot[best].j + kDir[k][1]);
            L->flower[p][k + 1] = (s16)nq, L->slot[nq].owner = (s8)p;
        }
    }
    // The strip left of the flowers is not the grid's: a cut 1.3 cells left of the flower centres,
    // interpolated down the screen between them.
    f32 fx[CSS_LAT_PLAYERS], fy[CSS_LAT_PLAYERS];
    for (s32 p = 0; p < CSS_LAT_PLAYERS; p++) fx[p] = L->slot[L->flower[p][0]].x - 1.3F * R, fy[p] = L->slot[L->flower[p][0]].y;
    s16 remap[CSS_LAT_SLOTS];
    s32 n = 0, cap = 0;
    for (s32 q = 0; q < L->nslot; q++) {
        CssLatSlot *s = &L->slot[q];
        bool keep = true;
        if (s->owner < 0) {
            f32 cut = fx[0];
            if (s->y >= fy[CSS_LAT_PLAYERS - 1]) cut = fx[CSS_LAT_PLAYERS - 1];
            else
                for (s32 k = 0; k + 1 < CSS_LAT_PLAYERS; k++)
                    if (s->y >= fy[k] && s->y < fy[k + 1]) cut = fx[k] + (fx[k + 1] - fx[k]) * (s->y - fy[k]) / (fy[k + 1] - fy[k]);
            if (zig) cut = fx[0] < fx[2] ? fx[0] : fx[2];   // two columns: only left of the edge column
            keep = s->x >= cut;
        }
        remap[q] = keep ? (s16)n : -1;
        if (keep) {
            L->slot[n++] = *s;
            cap += s->owner < 0;
        }
    }
    L->nslot = n;
    for (s32 p = 0; p < CSS_LAT_PLAYERS; p++)
        for (s32 k = 0; k < 7; k++) L->flower[p][k] = remap[L->flower[p][k]];
    return cap;
}

// ---- placement: a franchise's cells as one compact blob (csslattice.h "Placement") ----
//
// A region (a game's band in the slices layout, every free slot in the merged one) is filled like this:
//   1. The spare slots (the region holds whole column buckets, so a few more than its cells) are its bottom-right
//      corner (largest x + y), left empty; above them, the leftover area holds the cells the order doesn't name
//      in reading order. A corner cut keeps the rest connected.
//   2. Each franchise (a run of the cell order) is grown in turn, Mario's first, then by y (overlap with
//      Nintendo's audience) highest first, x (popularity) highest first. One at a time rather than all at once:
//      grown together, a blob can be walled in by its neighbours while free slots remain elsewhere; grown in
//      turn with the rule in 3, it can't. Its target: across the region, x highest at the left (normalized over
//      the region's franchises); down, (100 - y) / 100 of the height left free by 1 (the whole band unless a
//      game has many unnamed cells), so a franchise sits at about the same height in every game. Both are inset
//      by the blob's radius. Mario's seed is the region's top-left slot (smallest x + y).
//   3. The seed: the free slot nearest the target that isn't a cut vertex of the free region and lies in a part of
//      it with room for the whole blob. The blob grows a slot at a time to the free neighbour nearest its centroid,
//      less a bonus per neighbour it already has (round, no spurs), preferring slots whose taking leaves the free
//      region connected (cut vertices only when every candidate is one).
//   Kept connected, the free region always touches a growing blob (the blob and what is left of the region were
//   one connected piece), so a blob is never blocked. Only after an earlier blob had to cut the free region can a
//   blob find no part big enough: it then takes the free slot nearest its centroid (split), and the region is
//   placed again with that franchise re-seeded right after Mario's, while the region is still open (at most
//   BLOB_RETRIES times; frontend_csslattice checks no franchise ends split).
//   4. In each blob the franchise's first fighter takes its top-left slot (smallest x + y), the rest follow in
//      reading order (row by row along the tilted rows).
// Everything is f32 compares of positions every peer computes alike, ties broken by indices: a total order.

#define BLOB_FREE (-1)
#define BLOB_LEFT (-2)    // the leftover area
#define BLOB_EMPTY (-3)   // a spare slot
#define BLOB_RETRIES 8    // re-seedings of a region whose franchise had to split

typedef struct PlaceCtx {
    const s16 (*nb)[6];   // per slot: its six lattice neighbours' slots, -1 none
    const s16 *fr;        // per cell: its franchise, -1 not named
    const f32 *frx, *fry; // per franchise: the map
    s32 mario;            // the franchise anchored top-left, -1
} PlaceCtx;

typedef struct Region {   // a placement's scratch (region-local indices)
    s32 n;
    s32 slot[CSS_LAT_SLOTS];
    s16 loc[CSS_LAT_SLOTS];   // global slot -> local, -1 (all -1 between placements)
    s16 nb[CSS_LAT_SLOTS][6];
    s16 own[CSS_LAT_SLOTS];   // BLOB_*, or the group growing there
    s16 own0[CSS_LAT_SLOTS];  // own before the franchises grow (an attempt starts from it)
    f32 x[CSS_LAT_SLOTS], y[CSS_LAT_SLOTS], key[CSS_LAT_SLOTS];
    s32 ord[CSS_LAT_SLOTS], blob[CSS_LAT_SLOTS], left[CSS_LAT_CELLS];
    // the free region's cut vertices and parts (blob_cuts)
    s32 disc[CSS_LAT_SLOTS], low[CSS_LAT_SLOTS], parent[CSS_LAT_SLOTS], stack[CSS_LAT_SLOTS], comp[CSS_LAT_SLOTS], csize[CSS_LAT_SLOTS];
    u8 it[CSS_LAT_SLOTS], cut[CSS_LAT_SLOTS];
} Region;

// The free slots' cut vertices (Tarjan, iterative) and connected parts (comp: the part's root, csize[root] its size).
static void blob_cuts(Region *g)
{
    s32 t = 0;
    for (s32 k = 0; k < g->n; k++) g->disc[k] = -1, g->cut[k] = 0, g->comp[k] = -1;
    for (s32 root = 0; root < g->n; root++) {
        if (g->own[root] != BLOB_FREE || g->disc[root] >= 0) continue;
        s32 sp = 0, kids = 0, size = 1;
        g->stack[sp++] = root, g->parent[root] = -1, g->disc[root] = g->low[root] = t++, g->it[root] = 0, g->comp[root] = root;
        while (sp) {
            s32 u = g->stack[sp - 1];
            if (g->it[u] < 6) {
                s32 v = g->nb[u][g->it[u]++];
                if (v < 0 || g->own[v] != BLOB_FREE) continue;
                if (g->disc[v] < 0) {
                    g->parent[v] = u, g->disc[v] = g->low[v] = t++, g->it[v] = 0, g->comp[v] = root, size++;
                    g->stack[sp++] = v;
                    kids += u == root;
                } else if (v != g->parent[u] && g->disc[v] < g->low[u]) g->low[u] = g->disc[v];
            } else {
                sp--;
                s32 p = g->parent[u];
                if (p < 0) continue;
                if (g->low[u] < g->low[p]) g->low[p] = g->low[u];
                if (p != root && g->low[u] >= g->disc[p]) g->cut[p] = 1;
            }
        }
        g->cut[root] = kids > 1;
        g->csize[root] = size;
    }
}

static f32 d2(f32 ax, f32 ay, f32 bx, f32 by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by); }

// Places cells[0..nc) (the cell order: franchises as runs, the unnamed last) on slots[0..ns) (ns >= nc).
static void place_blobs(CssLattice *L, s32 mask, const PlaceCtx *x, Region *g, const s32 *slots, s32 ns, const s32 *cells, s32 nc)
{
    if (ns > CSS_LAT_SLOTS) ns = CSS_LAT_SLOTS;
    if (nc > ns) nc = ns;
    g->n = ns;
    f32 a0 = 1e30F, a1 = -1e30F, y0 = 1e30F, y1 = -1e30F;
    for (s32 k = 0; k < ns; k++) {
        const CssLatSlot *s = &L->slot[slots[k]];
        g->slot[k] = slots[k], g->loc[slots[k]] = (s16)k, g->own[k] = BLOB_FREE, g->x[k] = s->x, g->y[k] = s->y;
        f32 a = s->x * L->tc + s->y * L->ts;
        a0 = a < a0 ? a : a0, a1 = a > a1 ? a : a1;
        y0 = s->y < y0 ? s->y : y0, y1 = s->y > y1 ? s->y : y1;
    }
    for (s32 k = 0; k < ns; k++)
        for (s32 d = 0; d < 6; d++) {
            s32 q = x->nb[slots[k]][d];
            g->nb[k][d] = q >= 0 ? g->loc[q] : -1;
        }
    // the franchises' runs and the unnamed cells
    s32 ng = 0, gs[CSS_ORDER_MAX_FR + 1], gc[CSS_ORDER_MAX_FR + 1], nleft = 0;
    f32 xmin = 1e30F, xmax = -1e30F, gkey[CSS_ORDER_MAX_FR + 1];
    for (s32 a = 0; a < nc;) {
        s32 f = x->fr[cells[a]], e = a + 1;
        while (e < nc && x->fr[cells[e]] == f) e++;
        if (f < 0 || ng >= CSS_ORDER_MAX_FR + 1)
            for (s32 k = a; k < e; k++) g->left[nleft++] = cells[k];
        else {
            gs[ng] = a, gc[ng] = e - a;
            gkey[ng] = f == x->mario ? -1e9F : -(x->fry[f] * 1000.0F + x->frx[f]);
            xmin = x->frx[f] < xmin ? x->frx[f] : xmin, xmax = x->frx[f] > xmax ? x->frx[f] : xmax;
            ng++;
        }
        a = e;
    }
    // 1. the spare corner, then the leftover area above it
    for (s32 k = 0; k < ns; k++) g->ord[k] = k, g->key[k] = -(g->x[k] + g->y[k]);
    ksort(g->ord, ns, g->key);
    s32 spare = ns - nc;
    for (s32 k = 0; k < spare; k++) g->own[g->ord[k]] = BLOB_EMPTY;
    for (s32 k = 0; k < nleft; k++) g->blob[k] = g->ord[spare + k], g->own[g->ord[spare + k]] = BLOB_LEFT;
    for (s32 k = 0; k < ns; k++) g->key[k] = (f32)L->slot[g->slot[k]].j * 4096.0F + g->x[k];   // reading order
    ksort(g->blob, nleft, g->key);
    for (s32 k = 0; k < nleft; k++) L->cell_slot[mask][g->left[k]] = (s16)g->slot[g->blob[k]];
    // 2. the franchises in turn, their targets over the slots left free (the leftover area and the spare corner aside)
    f32 fy0 = 1e30F, fy1 = -1e30F;
    for (s32 k = 0; k < ns; k++)
        if (g->own[k] == BLOB_FREE) fy0 = g->y[k] < fy0 ? g->y[k] : fy0, fy1 = g->y[k] > fy1 ? g->y[k] : fy1;
    if (fy0 > fy1) fy0 = y0, fy1 = y1;
    for (s32 k = 0; k < ns; k++) g->own0[k] = g->own[k];
    s32 go[CSS_ORDER_MAX_FR + 1];
    for (s32 k = 0; k < ng; k++) go[k] = k;
    ksort(go, ng, gkey);
    const s32 first = ng > 0 && x->fr[cells[gs[go[0]]]] == x->mario ? 1 : 0;   // Mario stays first
    const f32 sp = SQRT3 * L->R * L->sx, R2 = L->R * L->R;
    for (s32 attempt = 0;; attempt++) {
        s32 failed = -1;
        for (s32 k = 0; k < ns; k++) g->own[k] = g->own0[k];
        for (s32 o = 0; o < ng; o++) {
            s32 gi = go[o], f = x->fr[cells[gs[gi]]], n = gc[gi];
            f32 rb = 0.5F * sp * sm_sqrtf((f32)n);
            f32 u = xmax > xmin ? (xmax - x->frx[f]) / (xmax - xmin) : 0.5F, v = (100.0F - x->fry[f]) / 100.0F;
            u = u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u, v = v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v;
            f32 ha = a1 - a0 - 2.0F * rb, hy = fy1 - fy0 - 2.0F * rb;
            f32 ta = ha > 0.0F ? a0 + rb + u * ha : 0.5F * (a0 + a1), ty = hy > 0.0F ? fy0 + rb + v * hy : 0.5F * (fy0 + fy1);
            f32 tx = (ta - ty * L->ts) / L->tc;
            // 3. the seed
            blob_cuts(g);
            s32 seed = -1, tier = 4;
            f32 bd = 0.0F;
            for (s32 k = 0; k < ns; k++) {
                if (g->own[k] != BLOB_FREE) continue;
                s32 t;
                f32 d;
                if (f == x->mario) t = 0, d = g->x[k] + g->y[k];
                else t = g->cut[k] ? 2 : g->csize[g->comp[k]] < n ? 1 : 0, d = d2(g->x[k], g->y[k], tx, ty);
                if (t < tier || (t == tier && d < bd)) tier = t, bd = d, seed = k;
            }
            if (seed < 0) break;
            s32 have = 0;
            f32 sx = 0.0F, sy = 0.0F;
            for (s32 claim = seed; claim >= 0;) {
                g->own[claim] = (s16)gi, g->blob[have++] = claim, sx += g->x[claim], sy += g->y[claim];
                if (have >= n) break;
                blob_cuts(g);
                f32 cx = sx / (f32)have, cy = sy / (f32)have, bs = 0.0F;
                s32 bcut = 2;
                claim = -1;
                for (s32 b = 0; b < have; b++)
                    for (s32 dd = 0; dd < 6; dd++) {
                        s32 q = g->nb[g->blob[b]][dd];
                        if (q < 0 || g->own[q] != BLOB_FREE) continue;
                        s32 mine = 0;
                        for (s32 e = 0; e < 6; e++) mine += g->nb[q][e] >= 0 && g->own[g->nb[q][e]] == gi;
                        f32 sc = d2(g->x[q], g->y[q], cx, cy) - 0.35F * R2 * (f32)mine;
                        s32 cut = g->cut[q];
                        if (cut < bcut || (cut == bcut && (sc < bs || (sc == bs && q < claim)))) bcut = cut, bs = sc, claim = q;
                    }
                if (claim < 0) {   // blocked (the free region was cut earlier): carry on nearest the centroid, split
                    for (s32 k = 0; k < ns; k++)
                        if (g->own[k] == BLOB_FREE && (claim < 0 || d2(g->x[k], g->y[k], cx, cy) < bs)) bs = d2(g->x[k], g->y[k], cx, cy), claim = k;
                    if (failed < 0) failed = o;
                }
            }
            // 4. the first fighter top-left, the rest in reading order
            s32 tl = 0;
            for (s32 k = 1; k < have; k++) {
                f32 ka = g->x[g->blob[k]] + g->y[g->blob[k]], kb = g->x[g->blob[tl]] + g->y[g->blob[tl]];
                if (ka < kb || (ka == kb && g->blob[k] < g->blob[tl])) tl = k;
            }
            s32 t0 = g->blob[tl];
            g->blob[tl] = g->blob[0], g->blob[0] = t0;
            ksort(g->blob + 1, have - 1, g->key);
            for (s32 k = 0; k < have; k++) L->cell_slot[mask][cells[gs[gi] + k]] = (s16)g->slot[g->blob[k]];
        }
        if (failed <= first || attempt >= BLOB_RETRIES) break;
        // re-seeding: the franchise that split grows next time right after Mario, while the region is open
        s32 gf = go[failed];
        for (s32 k = failed; k > first; k--) go[k] = go[k - 1];
        go[first] = gf;
    }
    for (s32 k = 0; k < ns; k++) g->loc[slots[k]] = -1;
}

// The slices placement's spread (css_lattice_build sets it for level rows whose fit the height limits, kept at the whole width): the
// column buckets left over after every band has its own are shared out among the bands by their cells, so each band is a little wider
// and the spare slots fall inside the bands (their bottoms) instead of piling up as empty columns at the right.
static bool s_spread;

// The slices layout's placement for one joined mask (csslattice.h): each game's cells (a run of `cells`, in game
// order) take whole column buckets of the free slots, left to right, CSS_SLICE_GAP buckets between two games, and
// are placed in their band as blobs. `write` false only tests that every slice fits.
static bool place_slices(CssLattice *L, s32 mask, const s32 *cells, s32 ncells, const s8 *cg, const SortCtx *sx, const PlaceCtx *px,
                         Region *rg, bool write)
{
    s32 avail[CSS_LAT_SLOTS], col[CSS_LAT_SLOTS], na = 0;
    for (s32 q = 0; q < L->nslot; q++)
        if (L->slot[q].owner < 0 || !((mask >> L->slot[q].owner) & 1)) avail[na++] = q;
    isort(avail, na, sx, cmp_columns);
    for (s32 k = 0; k < na; k++) col[k] = column_of(L, &L->slot[avail[k]]);
    if (write)
        for (s32 g = 0; g < CSS_LAT_GAMES; g++) L->band[mask][g][0] = L->band[mask][g][1] = -1;
    // the spread: a dry run's spare buckets (after the last band), shared out by the bands' cells
    s32 spare = 0, nb = 0, left = 0;
    if (write && s_spread) {
        s32 at = 0, last = -1;
        for (s32 a = 0; a < ncells;) {
            s32 e = a + 1;
            while (e < ncells && cg[cells[e]] == cg[cells[a]]) e++;
            if (na - at < e - a) break;
            s32 end = at + (e - a);
            while (end < na && col[end] == col[end - 1]) end++;
            last = end, at = end, nb++;
            for (s32 gap = 0; gap < CSS_SLICE_GAP && at < na; gap++) {
                const s32 c0 = col[at];
                while (at < na && col[at] == c0) at++;
            }
            a = e;
        }
        for (s32 k = last; k >= 0 && k < na; k++)
            if (k == last || col[k] != col[k - 1]) spare++;
        left = ncells;
    }
    s32 at = 0;   // the next free slot (avail order)
    for (s32 a = 0; a < ncells;) {
        s32 e = a + 1, g = cg[cells[a]];
        while (e < ncells && cg[cells[e]] == g) e++;
        s32 n = e - a;
        if (at >= na || na - at < n) return false;
        // whole buckets from `at` until they hold n
        s32 end = at + n;
        while (end < na && col[end] == col[end - 1]) end++;
        if (spare > 0 && left > 0) {   // (the spread: this band's share of the spare buckets, the last band the rest)
            s32 more = e >= ncells ? spare : (s32)((s64)spare * n / left);
            spare -= more, left -= n;
            for (; more > 0 && end < na; more--) {
                const s32 c0 = col[end];
                while (end < na && col[end] == c0) end++;
            }
        }
        if (write) {
            place_blobs(L, mask, px, rg, avail + at, end - at, cells + a, n);
            if (g >= 0 && g < CSS_LAT_GAMES) L->band[mask][g][0] = (s16)col[at], L->band[mask][g][1] = (s16)col[end - 1];
        }
        // the seam: skip CSS_SLICE_GAP buckets
        at = end;
        for (s32 gap = 0; gap < CSS_SLICE_GAP && at < na; gap++) {
            s32 c0 = col[at];
            while (at < na && col[at] == c0) at++;
        }
        a = e;
    }
    return true;
}

// ---- the poster layout (csslattice.h "The poster layout") ----

// The Ultimate poster's order (the game's own select screen: when each fighter joined the series, an echo beside its original, the
// Miis last): manifest ids. A pack's id the content lacks is skipped; the Pokemon Trainer's three forms stand in for it.
static const char *const kUltOrder[] = {
    "mario", "donkey_kong", "link", "samus", "dark_samus", "yoshi", "kirby", "fox", "pikachu", "luigi", "ness", "captain_falcon",
    "jigglypuff", "peach", "daisy", "bowser", "ice_climbers", "sheik", "zelda", "dr_mario", "pichu", "falco", "marth", "lucina",
    "young_link", "ganondorf", "mewtwo", "roy", "chrom", "mr_game_and_watch", "meta_knight", "pit", "dark_pit", "zero_suit_samus",
    "wario", "snake", "ike", "pokemon_trainer", "diddy_kong", "lucas", "sonic", "king_dedede", "olimar", "lucario",
    "rob", "toon_link", "wolf", "villager", "mega_man", "wii_fit_trainer", "rosalina", "little_mac", "greninja", "mii", "palutena", "pac_man",
    "robin", "shulk", "bowser_jr", "duck_hunt", "ryu", "ken", "cloud", "corrin", "bayonetta", "inkling", "ridley", "simon", "richter",
    "king_k_rool", "isabelle", "incineroar", "piranha_plant", "joker", "hero", "banjo_and_kazooie", "terry", "byleth", "min_min",
    "steve", "sephiroth", "pyra", "kazuya", "sora",
};

// Slots kept for fighters the select shows but the engine can't offer yet (no cell: broken, or hidden): "mii" is one slot all three Miis
// share. A fighter that does have a cell is placed by its cell instead.
static const struct { const char *id, *label, *kind; } kUltReserve[] = { { "olimar", "OLIMAR", "pikmin" }, { "ryu", "RYU", "ryu" }, { "ken", "KEN", "ken" }, { "mii", "MIIS", "miifighter" } };

// --- the layout's tune (csslattice.h CssTune) ----------------------------------------------------------------------------

static struct { s32 n; u32 games[CSS_TUNE_MAX]; CssTune t[CSS_TUNE_MAX]; } s_tunes;

void css_tune_default(CssTune *t)
{
    *t = (CssTune){ CSS_CELL_ASPECT, CSS_LAT_R_MAX, CSS_WING_H, 0.0F, 1.0F, 1.0F, 1.0F, -1.0F, CSS_WING_VIEW_H, 0.0F, 0.0F, 0.0F, CSS_MII_SLOW };
}

void css_tune_set(const u32 *games, const CssTune *tunes, s32 n)
{
    s_tunes.n = 0;
    for (s32 i = 0; i < n && s_tunes.n < CSS_TUNE_MAX; i++) s_tunes.games[s_tunes.n] = games[i], s_tunes.t[s_tunes.n++] = tunes[i];
}

void css_tune_default_for(u32 games, CssTune *t)
{
    css_tune_default(t);
    s32 n = 0;
    for (s32 g = 0; g < CSS_LAT_GAMES; g++) n += (s32)((games >> g) & 1u);
    if (n >= 1 && n <= CSS_LAT_FLAT_GAMES) t->aspect = CSS_TUNE_FLAT_ASPECT, t->r_max = CSS_TUNE_FLAT_R_MAX, t->wing_h = CSS_TUNE_FLAT_WING_H,
                                            t->wing_view_h = CSS_TUNE_FLAT_WING_VIEW_H;
}

bool css_tune_for(u32 games, CssTune *out)
{
    css_tune_default_for(games, out);
    for (s32 i = 0; i < s_tunes.n; i++)
        if (s_tunes.games[i] == games) {
            *out = s_tunes.t[i];
            return true;
        }
    return false;
}

static f32 clampf_(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// The content's games, its tune and what follows from it: the rows' tilt (level with CSS_LAT_FLAT_GAMES games or fewer having cells,
// unless the tune says; exact constants, no libm here: cos and sin of 0 and of 10 degrees) and the cells' stretch.
static void lat_tilt(CssLattice *L, const SessionContent *c)
{
    u32 games = 0;
    for (s32 i = 0; i < c->ncells; i++)
        for (s32 g = 0; g < CSS_LAT_GAMES; g++)
            if (c->cells[i].entry[g] >= 0) games |= 1u << g;
    s32 n = 0;
    for (s32 g = 0; g < CSS_LAT_GAMES; g++) n += (s32)((games >> g) & 1u);
    L->games = games;
    css_tune_for(games, &L->tune);
    CssTune *t = &L->tune;
    t->aspect = clampf_(t->aspect, 0.3F, 2.0F), t->r_max = clampf_(t->r_max, 2.0F, 30.0F), t->wing_h = clampf_(t->wing_h, 20.0F, 90.0F);
    t->wing_view_h = clampf_(t->wing_view_h, 10.0F, 90.0F), t->mii_slow = clampf_(t->mii_slow, 0.1F, 1.0F);
    t->spread = t->spread > 0.5F ? 1.0F : 0.0F, t->labels = t->labels > 0.5F ? 1.0F : 0.0F, t->bottom_h = clampf_(t->bottom_h, 0.0F, 30.0F);
    t->span0 = clampf_(t->span0, 0.0F, 0.9F), t->span1 = clampf_(t->span1, t->span0 + 0.1F, 1.0F), t->area_h = clampf_(t->area_h, 0.2F, 1.0F);
    const bool flat = t->tilt < 0.0F ? n <= CSS_LAT_FLAT_GAMES : t->tilt < 5.0F;
    L->tilt = flat ? 0.0F : CSS_LATTICE_DEG, L->tc = flat ? 1.0F : CSS_LAT_COS, L->ts = flat ? 0.0F : CSS_LAT_SIN;
    L->sx = sm_sqrtf(t->aspect), L->sy = 1.0F / L->sx;
}

static bool cell_is(const SessionContent *c, s32 i, const char *id)
{
    const Manifest *mf = c->manifest;
    if (!mf || c->cells[i].fighter < 0 || c->cells[i].fighter >= mf->count) return false;
    const ManifestFighter *f = &mf->f[c->cells[i].fighter];
    char k[64];
    snake(f->name, k, sizeof k);
    return !strcmp(f->id, id) || !strcmp(k, id);
}


// Cells as tall rectangles in four rows round a central hole. False (the hex lattice is built): the flag is clear, the
// layout isn't slices, the cells aren't all one game's, or they don't fit.
static bool poster_build(SessionContent *c)
{
    CssLattice *L = &c->css;
    const s32 n = c->ncells;
    if (!(c->flags & SESSION_CONTENT_CSS_POSTER) || !session_css_slices(c) || n <= 0 || n > CSS_LAT_CELLS) return false;
    for (s32 i = 0; i < n; i++)
        if (c->cells[i].game < 0 || c->cells[i].game != c->cells[0].game) return false;
    // the reserved slots (kUltReserve): an Ultimate content's fighters without a cell
    s32 resv[8], nres = 0;
    if (c->cells[0].game == MGAME_ULTIMATE)
        for (s32 q = 0; q < (s32)(sizeof kUltReserve / sizeof kUltReserve[0]) && nres < 8; q++) {
            bool have = false;
            for (s32 i = 0; i < n && !have; i++) have = cell_is(c, i, kUltReserve[q].id);
            if (!strcmp(kUltReserve[q].id, "mii"))
                for (s32 i = 0; i < n && !have; i++) have = cell_is(c, i, "mii_brawler") || cell_is(c, i, "mii_swordfighter") || cell_is(c, i, "mii_gunner");
            if (!have) resv[nres++] = q;
        }
    const s32 total = n + nres;
    // the fewest columns that hold the cells: rows 0 and 3 are C wide, rows 1 and 2 are s either side of the hole
    s32 C = 12, side = 0, hole_cols = 9;
    for (; C <= 60; C++) {
        hole_cols = (C & 1) ? 9 : 10;
        side = (C - hole_cols) / 2;
        if (2 * C + 4 * side >= total) break;
    }
    if (C > 60 || side < 1) return false;
    const f32 W = UI_SPACE_W, H = UI_SPACE_H, mx = 2.0F, gx = 0.6F, gy = 0.8F, top = 2.5F, bottom = H - 2.0F;
    const f32 pw = (W - 2.0F * mx - (f32)(C - 1) * gx) / (f32)C;
    f32 ph = (bottom - top - 3.0F * gy) * 0.25F;
    if (ph > pw / 0.34F) ph = pw / 0.34F;   // the launch artwork's proportions: about 1 wide to 2.9 tall
    const f32 y0 = top + ((bottom - top) - (4.0F * ph + 3.0F * gy)) * 0.5F;
    memset(L, 0, sizeof *L);
    lat_tilt(L, c);
    L->poster = true, L->rect = true, L->pw = pw, L->ph = ph;
    s32 at = 0;
    for (s32 row = 0; row < 4; row++) {
        const f32 cy = y0 + (f32)row * (ph + gy) + 0.5F * ph;
        for (s32 col = 0; col < C && at < total; col++) {
            if ((row == 1 || row == 2) && col >= side && col < C - side) continue;
            CssLatSlot *sl = &L->slot[at];
            sl->x = mx + (f32)col * (pw + gx) + 0.5F * pw, sl->y = cy, sl->owner = -1;
            sl->i = (s16)col, sl->j = (s16)row;
            at++;
        }
    }
    L->nslot = total;
    L->hole[0] = mx + (f32)side * (pw + gx), L->hole[1] = y0 + ph + gy;
    L->hole[2] = (f32)hole_cols * (pw + gx) - gx, L->hole[3] = 2.0F * ph + gy;
    // the central block: the stock count along its top, the eight players' boxes filling the rest (four columns, two rows), no title and
    // no Random button
    const s32 pcols = 4, prows = (CSS_LAT_PLAYERS + pcols - 1) / pcols;
    const f32 pg = 1.2F, rh = CSS_POSTER_RULES_H, bw = (L->hole[2] - (f32)(pcols + 1) * pg) / (f32)pcols;
    const f32 bh = (L->hole[3] - (f32)(prows + 1) * pg - rh) / (f32)prows, pr = bw / 1.6F;
    L->rules[2] = L->hole[2] - 2.0F * pg < 60.0F ? L->hole[2] - 2.0F * pg : 60.0F, L->rules[3] = rh;
    L->rules[0] = L->hole[0] + 0.5F * (L->hole[2] - L->rules[2]), L->rules[1] = L->hole[1] + pg;
    L->panel_k = bh / bw;
    L->R = pr / CSS_ROW_PANEL_K;
    L->strip = true, L->panel_r = pr;
    for (s32 p = 0; p < CSS_LAT_PLAYERS; p++) {
        const s32 col = p % pcols, row = p / pcols;
        for (s32 k = 0; k < 7; k++) L->flower[p][k] = -1;
        L->panel[p][0] = L->hole[0] + pg + 0.5F * bw + (f32)col * (bw + pg);
        L->panel[p][1] = L->hole[1] + 2.0F * pg + rh + 0.5F * bh + (f32)row * (bh + pg);
    }
    L->rnd_ok = false;
    // Each cell's slot: the game's own select order (kUltOrder: fighters as they joined, echoes beside theirs, the Miis last),
    // cells it doesn't name after, in the cells' order. A cell matches by its manifest id or its display name in snake_case.
    s32 rank[CSS_LAT_CELLS], used_rank[128] = { 0 }, rrank[8];
    for (s32 i = 0; i < n; i++) {
        s32 r = -1;
        for (s32 q = 0; q < (s32)(sizeof kUltOrder / sizeof kUltOrder[0]) && r < 0 && c->cells[0].game == MGAME_ULTIMATE; q++)
            if (!used_rank[q] && cell_is(c, i, kUltOrder[q])) r = q, used_rank[q] = 1;
        rank[i] = r >= 0 ? r : 1000 + i;
    }
    for (s32 k = 0; k < nres; k++) {   // a reserved slot stands where its id is in the order
        rrank[k] = 1000;
        for (s32 q = 0; q < (s32)(sizeof kUltOrder / sizeof kUltOrder[0]); q++)
            if (!strcmp(kUltOrder[q], kUltReserve[resv[k]].id)) rrank[k] = q;
    }
    s32 pos[CSS_LAT_CELLS];   // cell -> its place in reading order: the cells and reserved slots ranked before it
    for (s32 i = 0; i < n; i++) {
        pos[i] = 0;
        for (s32 j = 0; j < n; j++) pos[i] += rank[j] < rank[i];
        for (s32 k = 0; k < nres; k++) pos[i] += rrank[k] < rank[i];
    }
    L->nres = nres;
    for (s32 k = 0; k < nres; k++) {
        s32 at2 = 0;
        for (s32 j = 0; j < n; j++) at2 += rank[j] < rrank[k];
        for (s32 j = 0; j < nres; j++) at2 += rrank[j] < rrank[k] || (rrank[j] == rrank[k] && j < k);
        L->res[k].slot = (s16)at2;
        snprintf(L->res[k].label, sizeof L->res[k].label, "%s", kUltReserve[resv[k]].label);
        L->res[k].kind = -1;
        for (s32 q = 0; q < ULT_NKINDS; q++)
            if (kUltKindNames[q] && !strcmp(kUltKindNames[q], kUltReserve[resv[k]].kind)) L->res[k].kind = (s16)q;
    }
    for (s32 m = 0; m < CSS_LAT_MASKS; m++) {
        for (s32 i = 0; i < CSS_LAT_CELLS; i++) L->cell_slot[m][i] = i < n ? (s16)pos[i] : (s16)-1;
        for (s32 g = 0; g < CSS_LAT_GAMES; g++) L->band[m][g][0] = L->band[m][g][1] = -1;
    }
    for (s32 i = 0; i < CSS_LAT_CELLS; i++) L->franchise[i] = -1;
    L->ok = true;
    return true;
}

// ---- the train layout (csslattice.h "The train layout") ----

void css_train_box(const CssLattice *L, s32 q, f32 out[4])
{
    const CssLatSlot *s = &L->slot[q];
    const f32 base = L->tbase0 + (f32)s->j * L->tpitch;
    out[0] = s->x - 0.5F * L->pw, out[1] = base - L->ph, out[2] = s->x + 0.5F * L->pw, out[3] = base;
}

s32 css_train_hit(const CssLattice *L, f32 x, f32 y)
{
    if (!L->ok || !L->train) return -1;
    // the slots are row by row, top first: the last one holding the point is in the front-most row (a row's boxes don't overlap)
    for (s32 q = L->nslot - 1; q >= 0; q--) {
        f32 b[4];
        css_train_box(L, q, b);
        if (x >= b[0] && x < b[2] && y >= b[1] && y <= b[3]) return q;
    }
    return -1;
}

// Boxes in a row: rows alternate C and C - 1 (the stagger), the last row what is left.
static s32 train_row_n(s32 C, s32 r) { return (r & 1) ? C - 1 : C; }

// The cells (cells: the slices' order) as figures standing in overlapping rows, over the wings' players' row and Random button
// (lattice_at's, at CSS_TRAIN_R). False: the flag is clear or nothing fits (the hex lattice is built).
static bool train_build(SessionContent *c, const s32 *cells)
{
    CssLattice *L = &c->css;
    const s32 n = c->ncells;
    if (!(c->flags & (SESSION_CONTENT_CSS_TRAIN | SESSION_CONTENT_CSS_PROFILE)) || n <= 0 || n > CSS_LAT_SLOTS) return false;
    Build b = { 0, 0, 0, NULL, 0, CSS_TRAIN_TOP, true, true, 0.0F };
    const s32 nhex = lattice_at(L, &b, CSS_TRAIN_R, false);
    free(b.lut);
    if (nhex <= 0) return false;
    const f32 W = UI_SPACE_W, x0 = CSS_TRAIN_MARGIN, x1 = W - CSS_TRAIN_MARGIN;
    const f32 yt = CSS_TRAIN_TOP, yb = UI_SPACE_H - L->tune.bottom_h - L->tune.wing_h - CSS_TRAIN_FOOT, hav = yb - yt;
    // the fit: per row count, the widest row's boxes across the screen and the rows' least pitch down it; the tallest figure wins
    s32 rows = 0, C = 0;
    f32 fh = 0.0F;
    for (s32 r = 1; r <= CSS_TRAIN_ROWS_MAX && r <= n; r++) {
        const s32 cc = (n + r / 2 + r - 1) / r;   // the least C whose rows hold n: ceil(r / 2) C + floor(r / 2) (C - 1)
        if (r > 1 && cc < 2) break;
        const f32 cw = (x1 - x0) / (f32)cc, hw = cw * CSS_TRAIN_ASPECT, hh = hav / (1.0F + (f32)(r - 1) * CSS_TRAIN_SHOW);
        const f32 h = hw < hh ? hw : hh;
        if (h > fh) fh = h, rows = r, C = cc;
    }
    if (rows <= 0 || fh <= 0.0F) return false;
    const f32 cw = (x1 - x0) / (f32)C;
    f32 pitch = rows > 1 ? (hav - fh) / (f32)(rows - 1) : 0.0F;
    if (pitch > CSS_TRAIN_SHOW_MAX * fh) pitch = CSS_TRAIN_SHOW_MAX * fh;
    const f32 total = fh + (f32)(rows - 1) * pitch, top = yt + 0.5F * (hav - total);
    L->train = true, L->ok = true, L->profile = (c->flags & SESSION_CONTENT_CSS_PROFILE) != 0;
    L->pw = cw, L->ph = fh, L->tpitch = pitch, L->tbase0 = top + fh, L->trows = rows, L->tcols = C;
    const f32 vis = rows > 1 && pitch < fh ? pitch : fh;   // a back row's visible strip (the home's height is its middle)
    s32 at = 0;
    for (s32 r = 0; r < rows && at < n; r++) {
        s32 k = train_row_n(C, r);
        if (k > n - at) k = n - at;
        const f32 base = L->tbase0 + (f32)r * pitch, left = 0.5F * W - 0.5F * (f32)k * cw;
        for (s32 i = 0; i < k; i++, at++) {
            CssLatSlot *s = &L->slot[at];
            memset(s, 0, sizeof *s);
            s->x = left + ((f32)i + 0.5F) * cw, s->y = base - fh + 0.5F * vis;
            s->i = (s16)i, s->j = (s16)r, s->owner = -1;
        }
    }
    for (s32 q = at; q < CSS_LAT_SLOTS; q++) memset(&L->slot[q], 0, sizeof L->slot[q]);
    L->nslot = at;
    for (s32 m = 0; m < CSS_LAT_MASKS; m++) {
        for (s32 i = 0; i < CSS_LAT_CELLS; i++) L->cell_slot[m][i] = -1;
        for (s32 k = 0; k < n; k++) L->cell_slot[m][cells[k]] = (s16)k;
        for (s32 g = 0; g < CSS_LAT_GAMES; g++) L->band[m][g][0] = L->band[m][g][1] = -1;
    }
    return true;
}

void css_lattice_build(SessionContent *c)
{
    CssLattice *L = &c->css;
    if (poster_build(c)) return;
    memset(L, 0, sizeof *L);
    if (c->ncells <= 0) return;
    lat_tilt(L, c);
    CssOrder *op = malloc(sizeof *op);
    if (!op) return;
    css_order_parse(css_lattice_order_text(), op);
    // Each cell's place in the order: block (0 Nintendo, 1 guests, 2 not named)
    // franchise, rank. The slices layout puts the game first (key0 = game * 8 + block). A pack's new fighter the
    // order names (by its id's name after the pack's key, or its display name in snake_case) is in its franchise.
    s32 *key0 = malloc(4 * CSS_LAT_CELLS * sizeof *key0), *key1 = key0 + CSS_LAT_CELLS, *key2 = key1 + CSS_LAT_CELLS, *cells = key2 + CSS_LAT_CELLS;
    s8 cg[CSS_LAT_CELLS];
    if (!key0) {
        free(op);
        return;
    }
    u8 used[CSS_ORDER_MAX_ID] = { 0 };   // per order entry: bit 1 + game (bit 0: a merged cell) already matched
    // Each cell's game from its entries (what a content table carries): slices, the one game it has; merged, -1.
    bool slices = false;
    for (s32 i = 0; i < c->ncells; i++) {
        SessionCell *cl = &c->cells[i];
        s32 g1 = -1, n = 0;
        for (s32 g = 0; g < MGAME_COUNT; g++)
            if (cl->entry[g] >= 0) g1 = g, n++;
        cl->game = (s8)(session_css_slices(c) && n == 1 ? g1 : -1);
        slices |= cl->game >= 0;
    }
    for (s32 i = 0; i < c->ncells; i++) {
        s32 e = -1, g = c->cells[i].game;
        u8 bit = (u8)(1u << (g >= 0 && g < CSS_LAT_GAMES ? g + 1 : 0));
        const Manifest *m = c->manifest;
        bool used_x[CSS_ORDER_MAX_ID];
        for (s32 k = 0; k < op->nid; k++) used_x[k] = (used[k] & bit) != 0;
        if (m && c->cells[i].fighter >= 0 && c->cells[i].fighter < m->count) {
            const ManifestFighter *f = &m->f[c->cells[i].fighter];
            e = order_find(op, f->id, used_x);
            if (e < 0) {
                char k[64];
                snake(f->name, k, sizeof k);
                e = order_find(op, k, used_x);
            }
            if (e >= 0) used[e] |= bit;
        }
        L->franchise[i] = e >= 0 ? op->id[e].fr : -1;
        L->nintendo[i] = e >= 0 && op->nin[op->id[e].fr];
        s32 blk = e >= 0 ? (L->nintendo[i] ? 0 : 1) : 2;
        cg[i] = (s8)(slices ? g : -1);
        key0[i] = slices ? (g < 0 ? CSS_LAT_GAMES : g) * 8 + blk : blk;
        key1[i] = e < 0 ? 0 : op->id[e].fr;
        key2[i] = e < 0 ? i : op->id[e].rank;
        cells[i] = i;
    }
    L->nfranchise = op->nfr;
    memcpy(L->fr_name, op->name, sizeof L->fr_name);
    SortCtx sx = { L, key0, key1, key2 };
    isort(cells, c->ncells, &sx, cmp_cells);
    L->slices = slices;
    if (train_build(c, cells)) {   // (the train layout: figures in rows, in this order; no hex placement)
        free(key0), free(op);
        return;
    }

    // The fit: the largest cell whose slots hold every cell (slices: every band) with all four flowers reserved.
    const bool wings = true;   // (the default layout: the row of boxes along the bottom; the poster was built apart above)
    Build b = { 0, 0, 0, NULL, 0, slices && L->tune.labels > 0.5F ? CSS_SLICE_HEAD : 2.0F * UI_SPACE_H / 1080.0F, slices || wings, wings, 0.0F };
    bool fit = false;
    f32 fit_r = 0.0F;
    bool fit_zig = false;
    for (s32 k = 0; k <= 340 && !fit; k++) {
        f32 R = (f32)(360 - k) / 12.0F;
        if (R > L->tune.r_max) continue;   // (the cap: a roster of a game or two isn't drawn with huge cells; the tune's)
        for (s32 zig = 0; zig < 2 && !fit; zig++) {
            fit = lattice_at(L, &b, R, zig != 0) >= c->ncells &&
                  (!slices || place_slices(L, CSS_LAT_MASKS - 1, cells, c->ncells, cg, &sx, NULL, NULL, false));
            if (fit) fit_r = R, fit_zig = zig != 0;
        }
    }
    // The centring: at that size the roster may not need the screen's width (a game or two under the cap): the area is narrowed
    // from both sides as far as the same cells still fit (bisected), so the roster, its bands and their labels sit in the middle.
    // Level rows whose fit the height limits (not the cap) keep the whole width instead: they hold only whole rows, so up to a row's
    // worth of slots is spare, and narrowing would cut columns off both sides; the spare slots stay empty at the bands' bottoms.
    const bool capped = fit_r + 0.5F / 12.0F > L->tune.r_max;
    s_spread = fit && L->tune.center > 0.5F && L->tune.spread > 0.5F && !capped && L->ts == 0.0F;   // (the tune's spread, off by default)
    if (fit && L->tune.center > 0.5F && !s_spread) {
        f32 lo = 0.0F, hi = 0.5F * UI_SPACE_W;
        for (s32 it = 0; it < 16; it++) {
            b.mx = 0.5F * (lo + hi);
            const bool ok = lattice_at(L, &b, fit_r, fit_zig) >= c->ncells &&
                            (!slices || place_slices(L, CSS_LAT_MASKS - 1, cells, c->ncells, cg, &sx, NULL, NULL, false));
            if (ok) lo = b.mx;
            else hi = b.mx;
        }
        b.mx = lo;
        lattice_at(L, &b, fit_r, fit_zig);
    }
    // the slots' neighbours, from the fit's lut
    s16 (*nb)[6] = fit ? malloc((size_t)L->nslot * sizeof *nb) : NULL;
    Region *rg = nb ? malloc(sizeof *rg) : NULL;
    s16 *frs = rg ? malloc(CSS_LAT_CELLS * sizeof *frs) : NULL;
    if (frs) {
        // (the fit's lut indexes the slots before lattice_at cut the flowers' strip: a lut of its own, over the scratch)
        for (s32 n = 0; n < b.ni * b.nj; n++) b.lut[n] = -1;
        for (s32 q = 0; q < L->nslot; q++) b.lut[(L->slot[q].i + 2 * b.K) + (L->slot[q].j + b.K) * b.ni] = (s16)q;
        for (s32 q = 0; q < L->nslot; q++)
            for (s32 d = 0; d < 6; d++) nb[q][d] = (s16)lut_at(&b, L->slot[q].i + kDir[d][0], L->slot[q].j + kDir[d][1]);
        for (s32 q = 0; q < CSS_LAT_SLOTS; q++) rg->loc[q] = -1;
        for (s32 i = 0; i < c->ncells; i++) frs[i] = L->franchise[i];
    }
    free(b.lut);
    if (!frs) {
        free(nb), free(rg), free(key0), free(op);
        memset(L, 0, sizeof *L);
        return;
    }
    s32 mario = -1;
    for (s32 f = 0; f < op->nfr && mario < 0; f++)
        if (!strcmp(op->name[f], "Mario")) mario = f;
    PlaceCtx px = { (const s16(*)[6])nb, frs, op->x, op->y, mario };
    // Placement for each set of joined players (the slices layout's row of hexagons reserves nothing: one for all).
    for (s32 mask = 0; mask < CSS_LAT_MASKS; mask++) {
        for (s32 i = 0; i < CSS_LAT_CELLS; i++) L->cell_slot[mask][i] = -1;
        if (slices && L->strip && mask > 0) {
            memcpy(L->cell_slot[mask], L->cell_slot[0], sizeof L->cell_slot[0]);
            memcpy(L->band[mask], L->band[0], sizeof L->band[0]);
            continue;
        }
        if (slices) {
            place_slices(L, mask, cells, c->ncells, cg, &sx, &px, rg, true);
            continue;
        }
        for (s32 g = 0; g < CSS_LAT_GAMES; g++) L->band[mask][g][0] = L->band[mask][g][1] = -1;
        s32 avail[CSS_LAT_SLOTS], na = 0;
        for (s32 q = 0; q < L->nslot; q++)
            if (L->slot[q].owner < 0 || !((mask >> L->slot[q].owner) & 1)) avail[na++] = q;
        place_blobs(L, mask, &px, rg, avail, na, cells, c->ncells);
    }
    free(nb), free(rg), free(frs), free(key0), free(op);
    L->ok = true;
}

// ---- lenses ----

static void lens_one(const CssLens *l, f32 x, f32 y, f32 *ox, f32 *oy)
{
    *ox = x, *oy = y;
    if (l->d <= 1e-3F) return;
    f32 dx = x - l->x, dy = y - l->y, r2 = dx * dx + dy * dy;
    if (r2 >= l->r * l->r || r2 < 1e-12F) return;
    // fisheye: magnification d + 1 at the centre, the ring out to the radius shrunk to pay for it
    f32 t = sm_sqrtf(r2) / l->r, s = (l->d + 1.0F) / (l->d * t + 1.0F);
    *ox = l->x + dx * s, *oy = l->y + dy * s;
}

void css_lens_prepare(CssLens *l, s32 n)
{
    for (s32 i = 1; i < n; i++)
        for (s32 k = 0; k < i; k++) lens_one(&l[k], l[i].x, l[i].y, &l[i].x, &l[i].y);
}

void css_lens_warp(const CssLens *l, s32 n, f32 x, f32 y, f32 *ox, f32 *oy)
{
    for (s32 i = 0; i < n; i++) lens_one(&l[i], x, y, &x, &y);
    *ox = x, *oy = y;
}

void css_lens_tile(const CssLens *l, s32 n, f32 x, f32 y, f32 h, f32 *ox, f32 *oy, f32 *scale)
{
    css_lens_warp(l, n, x, y, ox, oy);
    *scale = 1.0F;
    bool near = false;
    for (s32 i = 0; i < n && !near; i++) {
        f32 dx = x - l[i].x, dy = y - l[i].y, rr = l[i].r + h;
        near = l[i].d > 1e-3F && dx * dx + dy * dy < rr * rr;
    }
    if (!near) return;
    // the warped hexagon's area (shoelace) over the hexagon's, 3 sqrt(3) / 2 h^2
    static const f32 hx[6] = { 1.0F, 0.5F, -0.5F, -1.0F, -0.5F, 0.5F };
    static const f32 hy[6] = { 0.0F, 0.86602540F, 0.86602540F, 0.0F, -0.86602540F, -0.86602540F };
    f32 px[6], py[6], a = 0.0F;
    for (s32 k = 0; k < 6; k++) css_lens_warp(l, n, x + h * hx[k], y + h * hy[k], &px[k], &py[k]);
    for (s32 k = 0; k < 6; k++) a += px[k] * py[(k + 1) % 6] - px[(k + 1) % 6] * py[k];
    f32 ratio = 0.5F * a / (2.59807621F * h * h);
    f32 k = sm_sqrtf(ratio > 0.0F ? ratio : 0.0F);
    const f32 hi = CSS_LENS_MAG + 0.5F;
    *scale = k < 0.2F ? 0.2F : k > hi ? hi : k;
}
