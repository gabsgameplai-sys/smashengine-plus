// lumen.c — see lumen.h. The LMB reader started as backdrop_sm4sh_flame.c's (the select screen's flame); flx2 was read
// against count3to1, the one movie the game ships in both formats (research/sm4sh/claims.toml sm4sh.lumen.flx2).
#include "lumen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

enum {
    LM_TAG_SYMBOLS = 0xF001, LM_TAG_COLORS = 0xF002, LM_TAG_XFORMS = 0xF003, LM_TAG_POSITIONS = 0xF103,
    LM_TAG_BOUNDS = 0xF004, LM_TAG_SHAPE = 0xF022, LM_TAG_GRAPHIC = 0xF024, LM_TAG_SPRITE = 0x0027,
    LM_TAG_FRAMELABEL = 0x002B, LM_TAG_KEYFRAME = 0xF105, LM_TAG_PLACE = 0x0004, LM_TAG_REMOVE = 0x0005,
    LM_TAG_ACTION = 0x000C, LM_TAG_END = 0xFF00,
};

struct LmOp {          // one PlaceObject / RemoveObject of an LMB frame
    bool remove;
    u16 flags, blend, depth, clip;
    s32 chr, name;     // character, symbol (-1 none)
    s32 xf;            // matrix index, or -1
    bool xf_pos;       // xf is a position (translation only)
    s32 cmul, cadd;    // colour indices, or -1
};

#define GROW(arr, n, cap) do { if ((n) >= (cap)) { (cap) = (cap) ? (cap) * 2 : 64; (arr) = realloc((arr), (size_t)(cap) * sizeof *(arr)); } } while (0)

static const f32 kIdent[6] = { 1, 0, 0, 1, 0, 0 };
static const f32 kOne[4] = { 1, 1, 1, 1 }, kZero[4] = { 0, 0, 0, 0 };

static bool in_range(u32 n, u32 off, u32 len) { return off <= n && len <= n - off; }

static void add_graphic(LmMovie *m, u32 atlas, const f32 *v4, u32 nv, const u16 *idx, u32 ni)
{
    GROW(m->graphics, m->ngraphics, m->cap_graphics);
    LmGraphic *g = &m->graphics[m->ngraphics++];
    g->atlas = atlas, g->nv = nv, g->ni = ni, g->v = m->nverts / 4, g->i = m->nidx;
    for (u32 k = 0; k < nv * 4; k++) {
        GROW(m->verts, m->nverts, m->cap_verts);
        m->verts[m->nverts++] = v4[k];
    }
    for (u32 k = 0; k < ni; k++) {
        GROW(m->idx, m->nidx, m->cap_idx);
        m->idx[m->nidx++] = idx[k];
    }
    if (atlas + 1 > m->natlas && atlas < 4096) m->natlas = atlas + 1;
}

static void build_idmap(LmMovie *m)
{
    s32 hi = -1;
    for (u32 i = 0; i < m->nshapes; i++) hi = m->shapes[i].id > hi ? m->shapes[i].id : hi;
    for (u32 i = 0; i < m->nsprites; i++) hi = m->sprites[i].id > hi ? m->sprites[i].id : hi;
    if (hi < 0 || hi > 1 << 20) return;   // (ids past this are looked up by a scan)
    m->nidmap = (u32)hi + 1;
    m->idmap = malloc(m->nidmap * sizeof *m->idmap);
    for (u32 i = 0; i < m->nidmap; i++) m->idmap[i] = -1;
    for (u32 i = 0; i < m->nshapes; i++)
        if (m->shapes[i].id >= 0) m->idmap[m->shapes[i].id] = (s32)(i << 1);
    for (u32 i = 0; i < m->nsprites; i++)
        if (m->sprites[i].id >= 0) m->idmap[m->sprites[i].id] = (s32)(i << 1 | 1);
}

const LmSprite *lm_sprite(const LmMovie *m, s32 id)
{
    if (id < 0) return NULL;
    if (m->idmap) {
        if ((u32)id >= m->nidmap || m->idmap[id] < 0 || !(m->idmap[id] & 1)) return NULL;
        return &m->sprites[m->idmap[id] >> 1];
    }
    for (u32 i = 0; i < m->nsprites; i++)
        if (m->sprites[i].id == id) return &m->sprites[i];
    return NULL;
}

const LmShape *lm_shape(const LmMovie *m, s32 id)
{
    if (id < 0) return NULL;
    if (m->idmap) {
        if ((u32)id >= m->nidmap || m->idmap[id] < 0 || (m->idmap[id] & 1)) return NULL;
        return &m->shapes[m->idmap[id] >> 1];
    }
    for (u32 i = 0; i < m->nshapes; i++)
        if (m->shapes[i].id == id) return &m->shapes[i];
    return NULL;
}

static const char *sym(const LmMovie *m, s32 i, u32 *len)
{
    if (i < 0 || (u32)i >= m->nsyms) { *len = 0; return ""; }
    *len = m->sym_len[i];
    return m->flx ? m->sym_txt + m->sym_off[i] : (const char *)m->b + m->sym_off[i];
}

bool lm_sym_is(const LmMovie *m, s32 i, const char *s)
{
    u32 len;
    const char *p = sym(m, i, &len);
    return i >= 0 && strlen(s) == len && !memcmp(p, s, len);
}

// ---- LMB ------------------------------------------------------------------------------------------------------------

static bool lmb_sprite(LmMovie *m, u32 p, u32 *end)
{
    const u8 *b = m->b;
    if (!in_range(m->n, p, 28)) return false;
    u32 nl = be_u32(b + p + 12), nf = be_u32(b + p + 16), nk = be_u32(b + p + 20);
    if (nl > 4096 || nf > 100000 || nk > 100000) return false;
    GROW(m->sprites, m->nsprites, m->cap_sprites);
    LmSprite *s = &m->sprites[m->nsprites];
    memset(s, 0, sizeof *s);
    s->id = be_s32(b + p);
    s->stop = -1;
    s->labels = calloc(nl ? nl : 1, sizeof *s->labels);
    s->frame_at = calloc(nf + 1, sizeof *s->frame_at);
    s->nlabels = nl;
    s->nframes = nf;
    m->nsprites++;   // (counted now: lm_free frees it whatever happens below)
    p += 28;
    for (u32 i = 0; i < nl; i++, p += 20) {
        if (!in_range(m->n, p, 20) || be_u32(b + p) != LM_TAG_FRAMELABEL) return false;
        s->labels[i].name = be_s32(b + p + 8);
        s->labels[i].frame = be_u32(b + p + 12);
    }
    u32 fi = 0;
    for (u32 f = 0; f < nf + nk; f++) {
        if (!in_range(m->n, p, 16)) return false;
        bool key = be_u32(b + p) == LM_TAG_KEYFRAME;   // (keyframes repeat the frames' state: the replay skips them)
        u32 nch = be_u32(b + p + 12);
        p += 16;
        if (!key && fi < nf) s->frame_at[fi++] = m->nops;
        for (u32 c = 0; c < nch; c++) {
            if (!in_range(m->n, p, 8)) return false;
            u32 t = be_u32(b + p), words = be_u32(b + p + 4), q = p + 8;
            if (words > m->n / 4 || !in_range(m->n, q, words * 4)) return false;
            p = q + words * 4;
            if (t == LM_TAG_PLACE) {
                if (words * 4 < 48) return false;
                const u8 *o = b + q;
                for (u32 k = 0; k < 2; k++)   // a colour matrix, then the unknown F014: tags of their own after the 48 bytes
                    if (be_u32(o + 40 + 4 * k)) {
                        if (!in_range(m->n, p, 8)) return false;
                        p += 8 + be_u32(b + p + 4) * 4;
                    }
                if (key) continue;
                GROW(m->ops, m->nops, m->cap_ops);
                LmOp *op = &m->ops[m->nops++];
                memset(op, 0, sizeof *op);
                op->chr = be_s32(o), op->name = be_s32(o + 12);
                op->flags = be_u16(o + 16), op->blend = be_u16(o + 18), op->depth = be_u16(o + 20), op->clip = be_u16(o + 22);
                u16 pf = be_u16(o + 28);
                s16 pid = be_s16(o + 30);
                op->xf = pf == 0xFFFF ? -1 : pid;
                op->xf_pos = pf == 0x8000;
                op->cmul = be_s32(o + 32), op->cadd = be_s32(o + 36);
            } else if (t == LM_TAG_REMOVE && !key) {
                if (words < 2) return false;
                GROW(m->ops, m->nops, m->cap_ops);
                LmOp *op = &m->ops[m->nops++];
                memset(op, 0, sizeof *op);
                op->remove = true;
                op->depth = be_u16(b + q + 4);
            } else if (t == LM_TAG_ACTION && !key && s->stop < 0 && fi > 0) {
                s->stop = (s32)(fi - 1);
            }
        }
    }
    for (; fi < nf; fi++) s->frame_at[fi] = m->nops;
    s->frame_at[nf] = m->nops;
    *end = p;
    return true;
}

bool lm_load_lmb(LmMovie *m, const u8 *b, u32 n, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    m->b = b, m->n = n, m->fps = 60, m->width = 1920, m->height = 1080;
    if (n < 0x48 || memcmp(b, "LMB", 3)) { snprintf(err, errlen, "not a Lumen movie (LMB)"); return false; }
    u32 p = 0x40;
    while (in_range(n, p, 8)) {
        u32 t = be_u32(b + p), words = be_u32(b + p + 4), d = p + 8;
        if (t == LM_TAG_END) break;
        if (words > n / 4 || !in_range(n, d, words * 4)) break;
        u32 cnt = words ? be_u32(b + d) : 0;
        if (t == LM_TAG_SYMBOLS && cnt < n) {
            m->sym_off = calloc(cnt + 1, sizeof *m->sym_off), m->sym_len = calloc(cnt + 1, sizeof *m->sym_len);
            u32 q = d + 4;
            for (u32 i = 0; i < cnt && in_range(n, q, 4); i++) {
                u32 len = be_u32(b + q);
                if (!in_range(n, q + 4, len)) break;
                m->sym_off[i] = q + 4, m->sym_len[i] = len;
                q += 4 + ((len + 4) & ~3u);
                m->nsyms = i + 1;
            }
        } else if (t == LM_TAG_COLORS && cnt < n && in_range(n, d + 4, cnt * 8)) m->colors = b + d + 4, m->ncolors = cnt;
        else if (t == LM_TAG_XFORMS && cnt < n && in_range(n, d + 4, cnt * 24)) m->xf = b + d + 4, m->nxf = cnt;
        else if (t == LM_TAG_POSITIONS && cnt < n && in_range(n, d + 4, cnt * 8)) m->pos = b + d + 4, m->npos = cnt;
        else if (t == LM_TAG_BOUNDS && cnt < n && in_range(n, d + 4, cnt * 16)) {
            free(m->bounds);
            m->bounds = malloc((cnt ? cnt : 1) * 4 * sizeof *m->bounds), m->nbounds = cnt;
            for (u32 i = 0; i < cnt * 4; i++) m->bounds[i] = be_f32(b + d + 4 + 4 * i);
        } else if (t == LM_TAG_SHAPE) {
            if (!in_range(n, d, 20)) break;
            GROW(m->shapes, m->nshapes, m->cap_shapes);
            LmShape *s = &m->shapes[m->nshapes++];
            s->id = be_s32(b + d), s->bounds = be_s32(b + d + 8), s->g = m->ngraphics, s->ng = be_u32(b + d + 16);
            u32 q = d + 20;
            for (u32 g = 0; g < s->ng; g++) {
                if (!in_range(n, q, 20) || be_u32(b + q) != LM_TAG_GRAPHIC) { snprintf(err, errlen, "LMB: bad graphic"); lm_free(m); return false; }
                u32 nv = be_u16(b + q + 14), ni = be_u32(b + q + 16);
                if (ni > n || !in_range(n, q + 20, nv * 16 + ni * 2)) { snprintf(err, errlen, "LMB: bad graphic"); lm_free(m); return false; }
                f32 *v = malloc((nv ? nv : 1) * 16);
                u16 *ix = malloc((ni ? ni : 1) * 2);
                for (u32 k = 0; k < nv * 4; k++) v[k] = be_f32(b + q + 20 + 4 * k);
                for (u32 k = 0; k < ni; k++) ix[k] = be_u16(b + q + 20 + nv * 16 + 2 * k);
                add_graphic(m, be_u32(b + q + 8), v, nv, ix, ni);
                free(v), free(ix);
                q += 8 + be_u32(b + q + 4) * 4;
            }
            p = q;
            continue;
        } else if (t == LM_TAG_SPRITE) {
            u32 end;
            if (!lmb_sprite(m, d, &end)) { snprintf(err, errlen, "LMB: bad sprite"); lm_free(m); return false; }
            p = end;
            continue;
        }
        p = d + words * 4;
    }
    if (!m->nsprites) { snprintf(err, errlen, "LMB: no sprites"); lm_free(m); return false; }
    m->root = m->sprites[m->nsprites - 1].id;
    build_idmap(m);
    return true;
}

static void lmb_color(const LmMovie *m, s32 i, f32 out[4], f32 dflt)
{
    for (int k = 0; k < 4; k++) out[k] = dflt;
    if (i < 0 || (u32)i >= m->ncolors) return;
    for (int k = 0; k < 4; k++) out[k] = (f32)be_s16(m->colors + 8 * i + 2 * k) / 256.0F;
}

// Replay an LMB sprite's frames 0..frame into a by-depth table (on: the entry's chr >= 0 ... see `on`).
static void lmb_replay(const LmMovie *m, const LmSprite *s, u32 frame, LmEntry *list, bool *on)
{
    memset(on, 0, LM_MAX_DEPTH * sizeof *on);
    if (!s->nframes) return;
    if (frame >= s->nframes) frame = s->nframes - 1;
    for (u32 f = 0; f <= frame; f++)
        for (u32 o = s->frame_at[f]; o < s->frame_at[f + 1]; o++) {
            const LmOp *op = &m->ops[o];
            if (op->depth >= LM_MAX_DEPTH) continue;
            LmEntry *e = &list[op->depth];
            if (op->remove) { on[op->depth] = false; continue; }
            if (op->flags & 1) {   // place: a new object at this depth
                memset(e, 0, sizeof *e);
                on[op->depth] = true;
                e->chr = op->chr, e->name = op->name, e->blend = op->blend, e->clip = op->clip, e->depth = op->depth, e->birth = f;
                memcpy(e->m, kIdent, sizeof e->m);
                lmb_color(m, -1, e->cmul, 1.0F);
                lmb_color(m, -1, e->cadd, 0.0F);
            }
            if (!on[op->depth]) continue;
            if (op->xf >= 0) {
                if (op->xf_pos && (u32)op->xf < m->npos) {
                    memcpy(e->m, kIdent, sizeof e->m);
                    e->m[4] = be_f32(m->pos + 8 * op->xf), e->m[5] = be_f32(m->pos + 8 * op->xf + 4);
                } else if (!op->xf_pos && (u32)op->xf < m->nxf)
                    for (int k = 0; k < 6; k++) e->m[k] = be_f32(m->xf + 24 * op->xf + 4 * k);
            }
            if (op->cmul >= 0) lmb_color(m, op->cmul, e->cmul, 1.0F);
            if (op->cadd >= 0) lmb_color(m, op->cadd, e->cadd, 0.0F);
        }
}

// ---- flx2 -----------------------------------------------------------------------------------------------------------

typedef struct FlxTable { const u8 *p; u32 n; } FlxTable;

static f32 half_to_f32(u16 h)
{
    u32 s = (u32)(h >> 15), e = (h >> 10) & 31u, f = h & 1023u;
    f32 v;
    if (e == 0) v = (f32)f * (1.0F / 16777216.0F);                    // subnormal: f x 2^-24
    else if (e == 31) v = f ? 0.0F : 65504.0F;                        // (inf / nan: never in a movie's matrix)
    else v = ldexpf((f32)(f | 1024u), (int)e - 25);
    return s ? -v : v;
}

typedef struct FlxXf { u32 off; f32 m[6]; } FlxXf;
typedef struct TlstImg { f32 uv[4]; u32 atlas; char name[64]; } TlstImg;

static bool tlst_read(const u8 *b, u32 n, TlstImg **out, u32 *count, char *err, size_t errlen)
{
    *out = NULL, *count = 0;
    if (!b || n < 16 || memcmp(b, "TLST", 4)) { snprintf(err, errlen, "texlist: not a TLST"); return false; }
    u32 ver = be_u32(b + 4), cnt = be_u16(b + 8), eo = be_u16(b + 12), so = be_u16(b + 14);
    if (!cnt || so <= eo || so > n || (so - eo) / cnt < 32) { snprintf(err, errlen, "texlist: bad header"); return false; }
    u32 stride = (so - eo) / cnt;
    TlstImg *t = calloc(cnt, sizeof *t);
    for (u32 i = 0; i < cnt; i++) {
        const u8 *e = b + eo + stride * i;
        u32 no = be_u32(e);
        for (int k = 0; k < 4; k++) t[i].uv[k] = be_f32(e + 8 + 4 * k);
        t[i].atlas = ver >= 2 ? be_u16(e + 28) : be_u32(e + 28);
        if (so + no < n) {
            u32 k = 0;
            while (so + no + k < n && b[so + no + k] && k + 1 < sizeof t[i].name) t[i].name[k] = (char)b[so + no + k], k++;
        }
    }
    *out = t, *count = cnt;
    return true;
}

static const FlxXf *flx_xf(const FlxXf *x, u32 n, u32 off)
{
    u32 lo = 0, hi = n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (x[mid].off < off) lo = mid + 1;
        else hi = mid;
    }
    return lo < n && x[lo].off == off ? &x[lo] : NULL;
}

bool lm_load_flx(LmMovie *m, const u8 *b, u32 n, const u8 *tlst, u32 tn, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    m->flx = true;
    if (n < 0x6C || memcmp(b, "flx2", 4)) { snprintf(err, errlen, "not a flx2 movie"); return false; }
    m->fps = be_u16(b + 8), m->width = be_u16(b + 10), m->height = be_u16(b + 12);
    u16 H[16];
    for (int i = 0; i < 16; i++) H[i] = be_u16(b + 0x0E + 2 * i);
    const u32 nspr = H[0], ncol = H[2], nbnd = H[3], nkeys = H[6], nent = H[7], nlab = H[9], nfr = H[10], nimg = H[11], nsym = H[12];
    // the size-prefixed tables, in order; the text tables (dynamic text fields H[4], their styles H[5]) only when counted
    const u32 ntext = H[4], nstyle = H[5], nx = (ntext ? 1u : 0u) + (nstyle ? 1u : 0u);
    u32 ntab = 7 + nx + nkeys + 2 + 1 + nimg + 1 + nsym;
    FlxTable *T = calloc(ntab, sizeof *T);
    u32 p = 0x68;
    for (u32 i = 0; i < ntab; i++) {
        if (!in_range(n, p, 4) || !in_range(n, p + 4, be_u32(b + p))) { snprintf(err, errlen, "flx2: table %u runs past the file", (unsigned)i); free(T); return false; }
        T[i].p = b + p + 4, T[i].n = be_u32(b + p);
        p += 4 + T[i].n;
    }
    TlstImg *tex = NULL;
    u32 ntex = 0;
    bool ok = false;
    u16 *kact = NULL;
    FlxXf *xfs = NULL;
    u32 nxfs = 0, cap_xfs = 0;
    u32 *img_shape = NULL;
    const FlxTable *Tspr = &T[0], *Txf = &T[1], *Tcol = &T[2], *Tbnd = &T[3], *Tkey = &T[4 + nx], *Tent = &T[5 + nx];
    const FlxTable *Tlists = &T[7 + nx], *Tlab = &T[7 + nx + nkeys], *Tmap = &T[8 + nx + nkeys], *Timg = &T[10 + nx + nkeys];
    const FlxTable *Tsym = &T[11 + nx + nkeys + nimg];
    if (Tspr->n < nspr * 24 || Tcol->n < ncol * 12 || Tbnd->n < nbnd * 20 || Tkey->n < nkeys * 8 || Tent->n < nent * 16 ||
        Tlab->n < nlab * 8 || Tmap->n < nfr * 2 || !nspr) {
        snprintf(err, errlen, "flx2: a table is shorter than its count");
        goto done;
    }
    if (!tlst_read(tlst, tn, &tex, &ntex, err, errlen)) goto done;
    // symbols and image names
    {
        size_t tot = 0;
        for (u32 i = 0; i < nsym; i++) tot += Tsym[i].n + 1;
        m->sym_txt = calloc(tot + 1, 1);
        m->sym_off = calloc(nsym + 1, sizeof *m->sym_off), m->sym_len = calloc(nsym + 1, sizeof *m->sym_len);
        size_t at = 0;
        for (u32 i = 0; i < nsym; i++) {
            u32 len = 0;
            while (len < Tsym[i].n && Tsym[i].p[len]) len++;
            memcpy(m->sym_txt + at, Tsym[i].p, len);
            m->sym_off[i] = (u32)at, m->sym_len[i] = len;
            at += len + 1;
        }
        m->nsyms = nsym;
    }
    // transforms, by their byte offset
    for (u32 q = 0; q < Txf->n;) {
        const u8 *x = Txf->p;
        u8 f = x[q];
        u32 need = 1 + ((f & 1) ? 4 : 0) + ((f & 2) ? 4 : 0) + ((f & 4) ? 4 : 0) + ((f & 8) ? 4 : 0) + ((f & 16) ? 2 : 0) + ((f & 32) ? 2 : 0);
        if (f & 0xC0) { snprintf(err, errlen, "flx2: transform flag %02x not known", f); goto done; }
        if (q + need > Txf->n) break;
        GROW(xfs, nxfs, cap_xfs);
        FlxXf *o = &xfs[nxfs++];
        o->off = q;
        memcpy(o->m, kIdent, sizeof o->m);
        u32 r = q + 1;
        if (f & 1) o->m[4] = be_f32(x + r), r += 4;
        if (f & 2) o->m[5] = be_f32(x + r), r += 4;
        if (f & 4) o->m[0] = o->m[3] = be_f32(x + r), r += 4;
        if (f & 8) o->m[3] = be_f32(x + r), r += 4;
        if (f & 16) o->m[1] = half_to_f32(be_u16(x + r)), r += 2;
        if (f & 32) o->m[2] = half_to_f32(be_u16(x + r)), r += 2;
        q = r;
    }
    // bounds
    m->nbounds = nbnd;
    m->bounds = malloc((nbnd ? nbnd : 1) * 4 * sizeof *m->bounds);
    for (u32 i = 0; i < nbnd; i++) {
        const u8 *e = Tbnd->p + 20 * i;
        f32 x = be_f32(e + 4), y = be_f32(e + 8), w = be_f32(e + 12), h = be_f32(e + 16);
        m->bounds[4 * i] = x, m->bounds[4 * i + 1] = y, m->bounds[4 * i + 2] = x + w, m->bounds[4 * i + 3] = y + h;
    }
    // sprites (ids = their index), then a shape for each (image, bounds) pair the entries use
    img_shape = calloc((size_t)(nimg ? nimg : 1) * (nbnd ? nbnd : 1), sizeof *img_shape);   // shape id + 1, 0 none
    kact = calloc(nkeys ? nkeys : 1, sizeof *kact);
    for (u32 k = 0; k < nkeys; k++) kact[k] = be_u16(Tkey->p + 8 * k);
    u32 lab = 0;
    for (u32 si = 0; si < nspr; si++) {
        const u8 *e = Tspr->p + 24 * si;
        u32 nf = be_u16(e + 4), nk = be_u16(e + 6), nl = be_u16(e + 8), fs = be_u32(e + 12), ks = be_u32(e + 16);
        if (fs + nf > nfr || ks + nk > nkeys || lab + nl > nlab) { snprintf(err, errlen, "flx2: sprite %u out of range", (unsigned)si); goto done; }
        GROW(m->sprites, m->nsprites, m->cap_sprites);
        LmSprite *s = &m->sprites[m->nsprites++];
        memset(s, 0, sizeof *s);
        s->id = (s32)si, s->nframes = nf, s->stop = -1;
        s->nlabels = nl;
        s->labels = calloc(nl ? nl : 1, sizeof *s->labels);
        for (u32 i = 0; i < nl; i++, lab++) s->labels[i].frame = be_u32(Tlab->p + 8 * lab), s->labels[i].name = be_s32(Tlab->p + 8 * lab + 4);
        s->frame_at = calloc(nf + 1, sizeof *s->frame_at);
        u32 prev_at = 0, prev_n = 0;
        for (u32 f = 0; f < nf; f++) {
            u32 key = be_u16(Tmap->p + 2 * (fs + f));
            if (key >= nk) { snprintf(err, errlen, "flx2: sprite %u frame %u: key %u of %u", (unsigned)si, (unsigned)f, (unsigned)key, (unsigned)nk); goto done; }
            u32 kk = ks + key;
            if (s->stop < 0 && kact[kk] != 0xFFFF) s->stop = (s32)f;
            u32 cnt = be_u16(Tkey->p + 8 * kk + 2);
            const FlxTable *L = &Tlists[kk];
            if (L->n < cnt * 2) { snprintf(err, errlen, "flx2: key %u's list is short", (unsigned)kk); goto done; }
            s->frame_at[f] = m->nents;
            for (u32 j = 0; j < cnt; j++) {   // (the list is top first: stored bottom first)
                u32 ei = be_u16(L->p + 2 * (cnt - 1 - j));
                if (ei >= nent) { snprintf(err, errlen, "flx2: entry %u of %u", (unsigned)ei, (unsigned)nent); goto done; }
                const u8 *pe = Tent->p + 16 * ei;
                u16 kind = be_u16(pe), slot = be_u16(pe + 2), chr = be_u16(pe + 4), blend = be_u16(pe + 8);
                u16 xo = be_u16(pe + 10), ci = be_u16(pe + 12), bnd = be_u16(pe + 14);
                GROW(m->ents, m->nents, m->cap_ents);
                LmEntry *o = &m->ents[m->nents++];
                memset(o, 0, sizeof *o);
                o->name = -1, o->depth = j;
                o->blend = blend == 9 ? LM_BLEND_ADD : blend;   // (count3to1's blur_2: 8 in its .lm, 9 in its .flx)
                memcpy(o->m, kIdent, sizeof o->m);
                memcpy(o->cmul, kOne, sizeof o->cmul);
                memcpy(o->cadd, kZero, sizeof o->cadd);
                if (xo != 0xFFFF) {
                    const FlxXf *x = flx_xf(xfs, nxfs, xo);
                    if (x) memcpy(o->m, x->m, sizeof o->m);
                }
                if (ci != 0xFFFF && ci < ncol) {
                    const u8 *c = Tcol->p + 12 * ci;   // multiply a r g b (percent), add a r g b (0..255)
                    o->cmul[3] = (f32)c[0] / 100.0F, o->cmul[0] = (f32)c[1] / 100.0F, o->cmul[1] = (f32)c[2] / 100.0F, o->cmul[2] = (f32)c[3] / 100.0F;
                    o->cadd[3] = (f32)be_s16(c + 4) / 255.0F, o->cadd[0] = (f32)be_s16(c + 6) / 255.0F;
                    o->cadd[1] = (f32)be_s16(c + 8) / 255.0F, o->cadd[2] = (f32)be_s16(c + 10) / 255.0F;
                }
                if (kind == 0) {   // an image: a quad of its texlist rectangle over the bounds
                    if (chr >= nimg || bnd >= nbnd) { m->nents--; continue; }
                    u32 *slot_id = &img_shape[(size_t)chr * nbnd + bnd];
                    if (!*slot_id) {
                        char name[64] = "";
                        u32 len = Timg[chr].n < sizeof name - 1 ? Timg[chr].n : (u32)sizeof name - 1;
                        memcpy(name, Timg[chr].p, len);
                        const TlstImg *ti = NULL;
                        for (u32 t = 0; t < ntex && !ti; t++)
                            if (!strcmp(tex[t].name, name)) ti = &tex[t];
                        if (!ti) { snprintf(err, errlen, "flx2: image \"%s\" not in the texlist", name); goto done; }
                        const f32 *bb = &m->bounds[4 * bnd];
                        const f32 v[16] = { bb[0], bb[1], ti->uv[0], ti->uv[1], bb[2], bb[1], ti->uv[2], ti->uv[1],
                                            bb[2], bb[3], ti->uv[2], ti->uv[3], bb[0], bb[3], ti->uv[0], ti->uv[3] };
                        static const u16 ix[6] = { 0, 1, 2, 0, 2, 3 };
                        GROW(m->shapes, m->nshapes, m->cap_shapes);
                        LmShape *sh = &m->shapes[m->nshapes++];
                        sh->id = (s32)(nspr + m->nshapes - 1), sh->bounds = (s32)bnd, sh->g = m->ngraphics, sh->ng = 1;
                        add_graphic(m, ti->atlas, v, 4, ix, 6);
                        *slot_id = (u32)sh->id + 1;
                    }
                    o->chr = (s32)(*slot_id - 1);
                } else if (kind == 1 || kind == 2) o->chr = chr < nspr ? (s32)chr : -1;
                else o->chr = -1;   // (kind 4: a text field, chr its index in the text table; not drawn here)
                // the instance: the same slot and character in the frame before is the same object (its birth)
                o->birth = f;
                o->depth = (u32)slot << 16 | (u32)kind;   // (the identity, until the list's place replaces it below)
                if (f > 0)
                    for (u32 q = prev_at; q < prev_at + prev_n; q++)
                        if (m->ents[q].chr == o->chr && m->ents[q].depth == o->depth) { o->birth = m->ents[q].birth; break; }
            }
            prev_at = s->frame_at[f], prev_n = m->nents - prev_at;
        }
        s->frame_at[nf] = m->nents;
    }
    m->root = 0;
    build_idmap(m);
    // the identities served their purpose: depth becomes the list's place (bottom first)
    for (u32 si = 0; si < m->nsprites; si++)
        for (u32 f = 0; f < m->sprites[si].nframes; f++)
            for (u32 e = m->sprites[si].frame_at[f]; e < m->sprites[si].frame_at[f + 1]; e++) m->ents[e].depth = e - m->sprites[si].frame_at[f];
    ok = true;
done:
    free(T), free(tex), free(kact), free(xfs), free(img_shape);
    if (!ok) lm_free(m);
    return ok;
}

void lm_free(LmMovie *m)
{
    for (u32 i = 0; i < m->nsprites; i++) free(m->sprites[i].frame_at), free(m->sprites[i].labels);
    free(m->sym_off), free(m->sym_len), free(m->sym_txt), free(m->bounds), free(m->verts), free(m->idx), free(m->graphics),
        free(m->shapes), free(m->sprites), free(m->ops), free(m->ents), free(m->idmap);
    memset(m, 0, sizeof *m);
}

// ---- playing ----------------------------------------------------------------------------------------------------------

s32 lm_label(const LmMovie *m, s32 sprite, const char *label)
{
    const LmSprite *s = lm_sprite(m, sprite);
    for (u32 i = 0; s && i < s->nlabels; i++)
        if (lm_sym_is(m, s->labels[i].name, label)) return (s32)s->labels[i].frame;
    return -1;
}

u32 lm_display(const LmMovie *m, s32 sprite, u32 frame, LmEntry *out, u32 max)
{
    const LmSprite *s = lm_sprite(m, sprite);
    if (!s || !s->nframes) return 0;
    if (frame >= s->nframes) frame = s->nframes - 1;
    u32 n = 0;
    if (m->flx) {
        for (u32 e = s->frame_at[frame]; e < s->frame_at[frame + 1] && n < max; e++) out[n++] = m->ents[e];
        return n;
    }
    LmEntry *list = malloc(LM_MAX_DEPTH * sizeof *list);
    bool *on = malloc(LM_MAX_DEPTH * sizeof *on);
    lmb_replay(m, s, frame, list, on);
    for (u32 d = 0; d < LM_MAX_DEPTH && n < max; d++)
        if (on[d]) out[n++] = list[d];
    free(list), free(on);
    return n;
}

s32 lm_child(const LmMovie *m, s32 sprite, u32 frame, const char *name, f32 m_out[6])
{
    LmEntry *list = malloc(LM_MAX_DEPTH * sizeof *list);
    u32 n = lm_display(m, sprite, frame, list, LM_MAX_DEPTH);
    s32 r = -1;
    for (u32 i = 0; i < n && r < 0; i++)
        if (lm_sym_is(m, list[i].name, name)) {
            r = list[i].chr;
            if (m_out) memcpy(m_out, list[i].m, sizeof list[i].m);
        }
    free(list);
    return r;
}

u32 lm_playhead(const LmMovie *m, s32 sprite, u32 age)
{
    const LmSprite *s = lm_sprite(m, sprite);
    if (!s || !s->nframes) return 0;
    if (s->stop >= 0 && age >= (u32)s->stop) return (u32)s->stop;
    return age % s->nframes;
}

u32 lm_end_frame(const LmMovie *m, s32 sprite)
{
    const LmSprite *s = lm_sprite(m, sprite);
    if (!s || !s->nframes) return 0;
    return s->stop >= 0 ? (u32)s->stop : s->nframes - 1;
}

static void mat_mul(const f32 p[6], const f32 l[6], f32 o[6])
{
    f32 r[6] = { p[0] * l[0] + p[2] * l[1], p[1] * l[0] + p[3] * l[1], p[0] * l[2] + p[2] * l[3], p[1] * l[2] + p[3] * l[3],
                 p[0] * l[4] + p[2] * l[5] + p[4], p[1] * l[4] + p[3] * l[5] + p[5] };
    memcpy(o, r, sizeof r);
}

// A mask's screen rectangle (its shape's bounds through its matrix).
static void mask_rect(const LmMovie *m, const LmShape *sh, const f32 mt[6], f32 r[4])
{
    f32 b[4] = { -1e9F, -1e9F, 1e9F, 1e9F };
    if (sh->bounds >= 0 && (u32)sh->bounds < m->nbounds) memcpy(b, &m->bounds[4 * sh->bounds], sizeof b);
    f32 x0 = mt[0] * b[0] + mt[2] * b[1] + mt[4], y0 = mt[1] * b[0] + mt[3] * b[1] + mt[5];
    f32 x1 = mt[0] * b[2] + mt[2] * b[3] + mt[4], y1 = mt[1] * b[2] + mt[3] * b[3] + mt[5];
    r[0] = fminf(x0, x1), r[1] = fminf(y0, y1), r[2] = fmaxf(x0, x1), r[3] = fmaxf(y0, y1);
}

static void draw_rec(const LmMovie *m, s32 id, u32 frame, const f32 pm[6], const f32 pcm[4], const f32 pca[4], u16 pblend,
                     const f32 pclip[4], s32 only, const LmDrawCb *cb, int level)
{
    if (level > 16) return;
    LmEntry *list = malloc(LM_MAX_DEPTH * sizeof *list);
    u32 n = lm_display(m, id, frame, list, LM_MAX_DEPTH);
    f32 clip[4];
    memcpy(clip, pclip, sizeof clip);
    u32 clip_until = 0;
    for (u32 i = 0; i < n; i++) {
        const LmEntry *e = &list[i];
        if (clip_until && e->depth > clip_until) memcpy(clip, pclip, sizeof clip), clip_until = 0;
        if (only >= 0 && e->chr != only) continue;
        f32 mt[6], cm[4], ca[4];
        mat_mul(pm, e->m, mt);
        for (int k = 0; k < 4; k++) cm[k] = pcm[k] * e->cmul[k], ca[k] = pcm[k] * e->cadd[k] + pca[k];
        u16 blend = e->blend ? e->blend : pblend;
        const LmShape *sh = lm_shape(m, e->chr);
        if (e->clip) {   // a mask: the depths above it up to its clip depth draw only inside it
            if (sh) {
                f32 r[4];
                mask_rect(m, sh, mt, r);
                clip[0] = fmaxf(pclip[0], r[0]), clip[1] = fmaxf(pclip[1], r[1]);
                clip[2] = fminf(pclip[2], r[2]), clip[3] = fminf(pclip[3], r[3]);
                clip_until = e->clip;
            }
            continue;
        }
        if (sh) {
            for (u32 g = sh->g; g < sh->g + sh->ng; g++) cb->graphic(cb->user, m, &m->graphics[g], mt, cm, ca, blend, clip);
        } else if (lm_sprite(m, e->chr)) {
            u32 age = frame >= e->birth ? frame - e->birth : 0;
            u32 f = lm_playhead(m, e->chr, age);
            if (cb->child_frame) f = cb->child_frame(cb->user, m, e->chr, f);
            if (cb->child_at && (f = cb->child_at(cb->user, m, id, i, e->chr, f)) == LM_SKIP) continue;
            draw_rec(m, e->chr, f, mt, cm, ca, blend, clip, -1, cb, level + 1);
        }
    }
    free(list);
}

void lm_draw(const LmMovie *m, s32 sprite, u32 frame, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4], u16 blend,
             const f32 clip[4], s32 only, const LmDrawCb *cb)
{
    static const f32 kAll[4] = { -1e9F, -1e9F, 1e9F, 1e9F };
    if (!m || !cb || !cb->graphic) return;
    draw_rec(m, sprite, frame, mtx ? mtx : kIdent, cmul ? cmul : kOne, cadd ? cadd : kZero, blend, clip ? clip : kAll, only, cb, 0);
}

u32 lm_graphic_tris(const LmMovie *m, const LmGraphic *g, const f32 mt[6], f32 *out, u32 max)
{
    u32 n = 0;
    for (u32 k = 0; k < g->ni && n < max; k++) {
        u32 vi = m->idx[g->i + k];
        if (vi >= g->nv) continue;
        const f32 *sv = &m->verts[(g->v + vi) * 4];
        f32 *o = &out[4 * n++];
        o[0] = mt[0] * sv[0] + mt[2] * sv[1] + mt[4];
        o[1] = mt[1] * sv[0] + mt[3] * sv[1] + mt[5];
        o[2] = sv[2], o[3] = sv[3];
    }
    return n;
}
