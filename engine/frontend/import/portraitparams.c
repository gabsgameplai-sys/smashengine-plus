// portraitparams.c — see portraitparams.h.
#include "portraitparams.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"   // sm_hash64

const char *const kPortraitAnchorNames[PORTRAIT_ANCHOR_COUNT] = { "face", "head", "body" };
// manifest.c's kManifestGameKeys (this library doesn't link the manifest)
static const char *const kGameKeys[MGAME_COUNT] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

f32 portrait_q(f32 v)
{
    if (!(v == v)) return 0.0F;   // NaN
    if (v > 1000.0F) v = 1000.0F;
    if (v < -1000.0F) v = -1000.0F;
    return (f32)lrintf(v * 10000.0F) / 10000.0F;
}

static f32 qzoom(f32 z)
{
    z = portrait_q(z);
    return z < PORTRAIT_ZOOM_MIN ? PORTRAIT_ZOOM_MIN : z > PORTRAIT_ZOOM_MAX ? PORTRAIT_ZOOM_MAX : z;
}

void portrait_params_default(PortraitParams *p)
{
    memset(p, 0, sizeof *p);
    p->zoom = 1.0F;
    for (s32 g = 0; g < MGAME_COUNT; g++) p->game_zoom[g] = 1.0F;
}

static bool default_globals(u8 anchor, bool rect) { return !rect && anchor != PORTRAIT_ANCHOR_BODY; }

void portrait_tweak_normalize(PortraitTweak *t)
{
    if (!(t->set & PT_ZOOM)) t->zoom = 1.0F;
    else t->zoom = qzoom(t->zoom);
    if (!(t->set & PT_OFFSET)) t->off[0] = t->off[1] = 0.0F;
    else t->off[0] = portrait_q(t->off[0]), t->off[1] = portrait_q(t->off[1]);
    if (!(t->set & PT_ANCHOR) || t->anchor >= PORTRAIT_ANCHOR_COUNT) t->anchor = PORTRAIT_ANCHOR_FACE, t->set &= (u8)~PT_ANCHOR;
    if (!(t->set & PT_RECT)) t->rect[0] = t->rect[1] = t->rect[2] = 0.0F;
    else {
        for (int k = 0; k < 3; k++) t->rect[k] = portrait_q(t->rect[k]);
        if (t->rect[2] < 0.01F) t->rect[2] = 0.01F;
    }
    if (!(t->set & PT_GLOBALS)) t->globals = false;
}

static int cmp_tweak(const void *a, const void *b)
{
    const PortraitTweak *x = a, *y = b;
    if (x->game != y->game) return x->game < y->game ? -1 : 1;
    int c = strcmp(x->id, y->id);
    if (c) return c;
    return x->costume < y->costume ? -1 : x->costume > y->costume;
}

void portrait_params_sort(PortraitParams *p)
{
    s32 o = 0;
    for (s32 i = 0; i < p->n; i++) {
        portrait_tweak_normalize(&p->t[i]);
        if (p->t[i].set) p->t[o++] = p->t[i];
    }
    for (s32 i = o; i < p->n; i++) memset(&p->t[i], 0, sizeof p->t[i]);
    p->n = o;
    qsort(p->t, (size_t)p->n, sizeof p->t[0], cmp_tweak);
}

const PortraitTweak *portrait_params_find(const PortraitParams *p, s32 game, const char *id, s32 costume)
{
    if (!id) return NULL;
    for (s32 i = 0; i < p->n; i++)
        if (p->t[i].game == game && p->t[i].costume == costume && !strcmp(p->t[i].id, id)) return &p->t[i];
    return NULL;
}

PortraitTweak *portrait_params_get(PortraitParams *p, s32 game, const char *id, s32 costume)
{
    PortraitTweak *t = (PortraitTweak *)portrait_params_find(p, game, id, costume);
    if (t || !id || p->n >= PORTRAIT_PARAMS_MAX || strlen(id) >= PORTRAIT_PARAMS_ID_MAX) return t;
    t = &p->t[p->n++];
    memset(t, 0, sizeof *t);
    snprintf(t->id, sizeof t->id, "%s", id);
    t->game = (s8)game, t->costume = (s8)costume;
    portrait_tweak_normalize(t);
    return t;
}

bool portrait_params_equal(const PortraitParams *a, const PortraitParams *b)
{
    if (a->zoom != b->zoom || a->offset_y != b->offset_y || a->n != b->n) return false;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (a->game_zoom[g] != b->game_zoom[g] || a->game_offset_y[g] != b->game_offset_y[g]) return false;
    for (s32 i = 0; i < a->n; i++) {
        const PortraitTweak *x = &a->t[i], *y = &b->t[i];
        if (x->game != y->game || x->costume != y->costume || strcmp(x->id, y->id) || x->set != y->set || x->anchor != y->anchor ||
            x->globals != y->globals || x->zoom != y->zoom || x->off[0] != y->off[0] || x->off[1] != y->off[1] || x->rect[0] != y->rect[0] ||
            x->rect[1] != y->rect[1] || x->rect[2] != y->rect[2])
            return false;
    }
    return true;
}

// --- parsing ----------------------------------------------------------------------------------------------

typedef struct Ps { const char *p; int line; char *err; size_t errlen; } Ps;

static int fail(Ps *ps, const char *msg)
{
    snprintf(ps->err, ps->errlen, "line %d: %s", ps->line, msg);
    return -1;
}
static void skip_ws(Ps *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r') ps->p++;
}
static int end_line(Ps *ps)
{
    skip_ws(ps);
    if (*ps->p == '#')
        while (*ps->p && *ps->p != '\n') ps->p++;
    if (*ps->p == '\n') {
        ps->p++, ps->line++;
        return 0;
    }
    return *ps->p ? fail(ps, "unexpected text at end of line") : 0;
}
static bool bare(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }
static int read_key(Ps *ps, char *out, size_t n)
{
    size_t k = 0;
    skip_ws(ps);
    if (*ps->p == '"') {
        ps->p++;
        while (*ps->p && *ps->p != '"' && *ps->p != '\n') {
            if (k + 1 >= n) return fail(ps, "key too long");
            out[k++] = *ps->p++;
        }
        if (*ps->p != '"') return fail(ps, "unterminated quoted key");
        ps->p++;
    } else {
        while (bare(*ps->p)) {
            if (k + 1 >= n) return fail(ps, "key too long");
            out[k++] = *ps->p++;
        }
    }
    out[k] = 0;
    skip_ws(ps);
    return k ? 0 : fail(ps, "expected a key");
}
static int read_num(Ps *ps, f32 *out)
{
    skip_ws(ps);
    char *end;
    double v = strtod(ps->p, &end);
    if (end == ps->p) return fail(ps, "expected a number");
    ps->p = end;
    *out = (f32)v;
    return 0;
}
static int expect(Ps *ps, char c)
{
    skip_ws(ps);
    if (*ps->p != c) {
        char m[32];
        snprintf(m, sizeof m, "expected '%c'", c);
        return fail(ps, m);
    }
    ps->p++;
    return 0;
}
static int read_nums(Ps *ps, f32 *out, int n)
{
    if (expect(ps, '[')) return -1;
    for (int i = 0; i < n; i++)
        if (read_num(ps, &out[i]) || (i + 1 < n && expect(ps, ','))) return -1;
    skip_ws(ps);
    if (*ps->p == ',') ps->p++;   // a trailing comma
    return expect(ps, ']');
}

static s32 game_of(const char *s)
{
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (!strcmp(s, kGameKeys[g])) return g;
    return -1;
}

int portrait_params_parse(PortraitParams *p, const char *text, char *err, size_t errlen)
{
    portrait_params_default(p);
    Ps ps = { text ? text : "", 1, err, errlen };
    s32 game = -2;                      // -2 none yet, -1 [global], else a game table
    PortraitTweak *cur = NULL;          // a fighter or costume table
    while (*ps.p) {
        skip_ws(&ps);
        if (*ps.p == '\n' || *ps.p == '#' || !*ps.p) {
            if (end_line(&ps)) goto bad;
            continue;
        }
        if (*ps.p == '[') {
            ps.p++;
            char part[3][PORTRAIT_PARAMS_ID_MAX];
            int np = 0;
            for (;;) {
                if (np == 3) {
                    fail(&ps, "too many parts in the table name");
                    goto bad;
                }
                if (read_key(&ps, part[np++], sizeof part[0])) goto bad;
                if (*ps.p == '.') {
                    ps.p++;
                    continue;
                }
                if (expect(&ps, ']')) goto bad;
                break;
            }
            cur = NULL;
            if (np == 1 && !strcmp(part[0], "global")) {
                game = -1;
            } else {
                game = game_of(part[0]);
                if (game < 0) {
                    fail(&ps, "unknown game (global, ssb64, melee, brawl, sm4sh, ultimate)");
                    goto bad;
                }
                if (np >= 2) {
                    s32 costume = -1;
                    if (np == 3) {
                        char *end;
                        long c = part[2][0] == 'c' ? strtol(part[2] + 1, &end, 10) : -1;
                        if (part[2][0] != 'c' || !part[2][1] || *end || c < 0 || c > 120) {
                            fail(&ps, "a costume table is c<N>");
                            goto bad;
                        }
                        costume = (s32)c;
                    }
                    if (portrait_params_find(p, game, part[1], costume)) {
                        fail(&ps, "table defined twice");
                        goto bad;
                    }
                    cur = portrait_params_get(p, game, part[1], costume);
                    if (!cur) {
                        fail(&ps, "too many tables");
                        goto bad;
                    }
                }
            }
            if (end_line(&ps)) goto bad;
            continue;
        }
        char key[32];
        if (read_key(&ps, key, sizeof key) || expect(&ps, '=')) goto bad;
        skip_ws(&ps);
        if (game == -2) {
            fail(&ps, "a value outside a table");
            goto bad;
        }
        if (!cur) {   // [global] or [<game>]
            f32 v;
            if (read_num(&ps, &v)) goto bad;
            if (!strcmp(key, "zoom")) {
                if (game < 0) p->zoom = qzoom(v);
                else p->game_zoom[game] = qzoom(v);
            } else if (!strcmp(key, "offset_y")) {
                if (game < 0) p->offset_y = portrait_q(v);
                else p->game_offset_y[game] = portrait_q(v);
            } else {
                fail(&ps, "unknown key (zoom, offset_y)");
                goto bad;
            }
        } else if (!strcmp(key, "zoom")) {
            if (read_num(&ps, &cur->zoom)) goto bad;
            cur->set |= PT_ZOOM;
        } else if (!strcmp(key, "offset")) {
            if (read_nums(&ps, cur->off, 2)) goto bad;
            cur->set |= PT_OFFSET;
        } else if (!strcmp(key, "rect")) {
            if (read_nums(&ps, cur->rect, 3)) goto bad;
            cur->set |= PT_RECT;
        } else if (!strcmp(key, "anchor")) {
            char s[16];
            if (*ps.p != '"' || read_key(&ps, s, sizeof s)) {
                fail(&ps, "anchor is a string");
                goto bad;
            }
            s32 a = -1;
            for (s32 i = 0; i < PORTRAIT_ANCHOR_COUNT; i++)
                if (!strcmp(s, kPortraitAnchorNames[i])) a = i;
            if (a < 0) {
                fail(&ps, "anchor is face, head or body");
                goto bad;
            }
            cur->anchor = (u8)a;
            cur->set |= PT_ANCHOR;
        } else if (!strcmp(key, "globals")) {
            if (!strncmp(ps.p, "true", 4)) cur->globals = true, ps.p += 4;
            else if (!strncmp(ps.p, "false", 5)) cur->globals = false, ps.p += 5;
            else {
                fail(&ps, "expected true or false");
                goto bad;
            }
            cur->set |= PT_GLOBALS;
        } else {
            fail(&ps, "unknown key (zoom, offset, anchor, rect, globals)");
            goto bad;
        }
        if (end_line(&ps)) goto bad;
    }
    portrait_params_sort(p);
    return 0;
bad:
    portrait_params_default(p);
    return -1;
}

int portrait_params_load(PortraitParams *p, const char *path, char *err, size_t errlen)
{
    portrait_params_default(p);
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = malloc(n > 0 ? (size_t)n + 1 : 1);
    size_t got = s && n > 0 ? fread(s, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!s) return -1;
    s[got] = 0;
    int r = portrait_params_parse(p, s, err, errlen);
    free(s);
    return r;
}

// --- writing ----------------------------------------------------------------------------------------------

typedef struct Buf { char *s; size_t n, cap; } Buf;

static void put(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Buf *b, const char *fmt, ...)
{
    va_list ap;
    for (;;) {
        va_start(ap, fmt);
        int k = vsnprintf(b->s ? b->s + b->n : NULL, b->s ? b->cap - b->n : 0, fmt, ap);
        va_end(ap);
        if (k < 0) return;
        if (b->s && b->n + (size_t)k < b->cap) {
            b->n += (size_t)k;
            return;
        }
        size_t cap = (b->cap ? b->cap * 2 : 4096) + (size_t)k;
        char *ns = realloc(b->s, cap);
        if (!ns) return;
        b->s = ns, b->cap = cap;
    }
}

// A number on the file's grid: at most 4 decimals, no trailing zeros ("1", "0.25", "-0.0125").
static const char *num(char *out, f32 v)
{
    snprintf(out, 24, "%.4f", (double)portrait_q(v));
    char *dot = strchr(out, '.');
    if (dot) {
        char *e = out + strlen(out) - 1;
        while (e > dot && *e == '0') *e-- = 0;
        if (e == dot) *e = 0;
    }
    if (!strcmp(out, "-0")) strcpy(out, "0");
    return out;
}

static bool bare_id(const char *s)
{
    if (!*s) return false;
    for (; *s; s++)
        if (!bare(*s)) return false;
    return true;
}

char *portrait_params_write(const PortraitParams *in)
{
    PortraitParams *p = malloc(sizeof *p);
    if (!p) return NULL;
    *p = *in;
    portrait_params_sort(p);
    Buf b = { 0 };
    char a[24], c[24], d[24];
    put(&b, "# data/css/portraits.toml - the character select's portrait crops (FRONTEND 3.13 \"Portrait crops\",\n"
            "# engine/frontend/import/portraitparams.h). Numbers only; written by the portrait studio (--portrait-studio).\n"
            "#\n"
            "# Empty: every layer is the crop found in the game's render (the defaults: zoom 1, offset 0, no overrides).\n"
            "# Tables, all optional:\n"
            "#   [global]                 zoom, offset_y         every game\n"
            "#   [<game>]                 zoom, offset_y         melee, brawl, sm4sh, ultimate (with [global]: zooms multiply, offsets add)\n"
            "#   [<game>.<id>]            anchor, rect, offset, zoom, globals   one fighter (canonical id, or a pack fighter's quoted)\n"
            "#   [<game>.<id>.c<N>]       the same, costume N only\n");
    if (p->zoom != 1.0F || p->offset_y != 0.0F) {
        put(&b, "\n[global]\n");
        if (p->zoom != 1.0F) put(&b, "zoom = %s\n", num(a, p->zoom));
        if (p->offset_y != 0.0F) put(&b, "offset_y = %s\n", num(a, p->offset_y));
    }
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (p->game_zoom[g] != 1.0F || p->game_offset_y[g] != 0.0F) {
            put(&b, "\n[%s]\n", kGameKeys[g]);
            if (p->game_zoom[g] != 1.0F) put(&b, "zoom = %s\n", num(a, p->game_zoom[g]));
            if (p->game_offset_y[g] != 0.0F) put(&b, "offset_y = %s\n", num(a, p->game_offset_y[g]));
        }
        for (s32 i = 0; i < p->n; i++) {
            const PortraitTweak *t = &p->t[i];
            if (t->game != g) continue;
            put(&b, bare_id(t->id) ? "\n[%s.%s" : "\n[%s.\"%s\"", kGameKeys[g], t->id);
            if (t->costume >= 0) put(&b, ".c%d", (int)t->costume);
            put(&b, "]\n");
            if (t->set & PT_ANCHOR) put(&b, "anchor = \"%s\"\n", kPortraitAnchorNames[t->anchor]);
            if (t->set & PT_RECT) put(&b, "rect = [%s, %s, %s]\n", num(a, t->rect[0]), num(c, t->rect[1]), num(d, t->rect[2]));
            if (t->set & PT_OFFSET) put(&b, "offset = [%s, %s]\n", num(a, t->off[0]), num(c, t->off[1]));
            if (t->set & PT_ZOOM) put(&b, "zoom = %s\n", num(a, t->zoom));
            if (t->set & PT_GLOBALS) put(&b, "globals = %s\n", t->globals ? "true" : "false");
        }
    }
    free(p);
    if (!b.s) put(&b, "%s", "");
    return b.s;
}

// --- resolving ----------------------------------------------------------------------------------------------

PortraitAdjust portrait_params_resolve(const PortraitParams *p, s32 game, const char *id, s32 costume)
{
    PortraitAdjust a;
    memset(&a, 0, sizeof a);
    a.zoom = 1.0F;
    const PortraitTweak *tab[2] = { portrait_params_find(p, game, id, -1), costume >= 0 ? portrait_params_find(p, game, id, costume) : NULL };
    u8 set = 0;
    bool globals = false;
    for (int i = 0; i < 2; i++) {
        const PortraitTweak *t = tab[i];
        if (!t) continue;
        if (t->set & PT_ZOOM) a.zoom = t->zoom;
        if (t->set & PT_OFFSET) a.dx = t->off[0], a.dy = t->off[1];
        if (t->set & PT_ANCHOR) a.anchor = t->anchor;
        if (t->set & PT_RECT) memcpy(a.r, t->rect, sizeof a.r), a.rect = (u8)(i == 0 ? 1 : 2);
        if (t->set & PT_GLOBALS) globals = t->globals;
        set |= t->set;
    }
    a.globals = (set & PT_GLOBALS) ? globals : default_globals(a.anchor, a.rect != 0);
    a.gzoom = 1.0F, a.gdy = 0.0F;
    if (a.globals && game >= 0 && game < MGAME_COUNT) {
        a.gzoom = qzoom(p->zoom * p->game_zoom[game]);
        a.gdy = portrait_q(p->offset_y + p->game_offset_y[game]);
    }
    if (a.rect) a.anchor = PORTRAIT_ANCHOR_FACE, a.dx = a.dy = 0.0F, a.zoom = 1.0F;   // the rect wins
    return a;
}

bool portrait_adjust_identity(const PortraitAdjust *a)
{
    return a->anchor == PORTRAIT_ANCHOR_FACE && !a->rect && a->zoom == 1.0F && a->dx == 0.0F && a->dy == 0.0F && a->gzoom == 1.0F &&
           a->gdy == 0.0F;
}

u64 portrait_adjust_hash(const PortraitAdjust *a)
{
    if (portrait_adjust_identity(a)) return 0;
    struct { u32 anchor, rect; f32 zoom, dx, dy, r[3], gzoom, gdy; } k;
    memset(&k, 0, sizeof k);
    k.anchor = a->anchor, k.rect = a->rect;
    k.zoom = a->zoom, k.dx = a->dx, k.dy = a->dy;
    if (a->rect) memcpy(k.r, a->r, sizeof k.r);
    k.gzoom = a->gzoom, k.gdy = a->gdy;
    u64 h = sm_hash64(&k, sizeof k, 0x5054524144ull);
    return h ? h : 1;
}

// --- rect math ----------------------------------------------------------------------------------------------

RmFitRect portrait_rect_nudge(RmFitRect r, f32 dx, f32 dy, f32 zoom)
{
    f32 w = r.x1 - r.x0, h = r.y1 - r.y0;
    f32 cx = (r.x0 + r.x1) * 0.5F + dx * w, cy = (r.y0 + r.y1) * 0.5F + dy * h;
    if (zoom < PORTRAIT_ZOOM_MIN) zoom = PORTRAIT_ZOOM_MIN;
    w /= zoom, h /= zoom;
    return (RmFitRect){ cx - w * 0.5F, cy - h * 0.5F, cx + w * 0.5F, cy + h * 0.5F };
}

void portrait_rect_relative(RmFitRect from, RmFitRect to, f32 *dx, f32 *dy, f32 *zoom)
{
    f32 fw = from.x1 - from.x0, fh = from.y1 - from.y0, th = to.y1 - to.y0;
    *dx = fw > 0.0F ? ((to.x0 + to.x1) - (from.x0 + from.x1)) * 0.5F / fw : 0.0F;
    *dy = fh > 0.0F ? ((to.y0 + to.y1) - (from.y0 + from.y1)) * 0.5F / fh : 0.0F;
    *zoom = th > 0.0F ? fh / th : 1.0F;
}

RmFitRect portrait_rect_from(const f32 r[3], f32 aspect, u32 w, u32 h)
{
    f32 hh = r[2], ww = w ? hh * (f32)h * aspect / (f32)w : hh;
    return (RmFitRect){ r[0] - ww * 0.5F, r[1] - hh * 0.5F, r[0] + ww * 0.5F, r[1] + hh * 0.5F };
}

void portrait_rect_to(RmFitRect r, f32 out[3])
{
    out[0] = (r.x0 + r.x1) * 0.5F, out[1] = (r.y0 + r.y1) * 0.5F, out[2] = r.y1 - r.y0;
}

RmFitRect portrait_rect_contain(RmFitRect box, f32 aspect, u32 w, u32 h)
{
    f32 bw = (box.x1 - box.x0) * (f32)w, bh = (box.y1 - box.y0) * (f32)h;   // pixels
    if (bw > bh * aspect) bh = bw / aspect;
    f32 c[3] = { (box.x0 + box.x1) * 0.5F, (box.y0 + box.y1) * 0.5F, h ? bh / (f32)h : 1.0F };
    return portrait_rect_from(c, aspect, w, h);
}
