// sm4sh_figure.c — Smash 4's trophies: the list, the text and the model (sm4sh_figure.h).
#include "sm4sh_figure.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>


// --- MSBT ---

static u32 rd32(const u8 *p, bool be)
{
    return be ? (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3] : (u32)p[3] << 24 | (u32)p[2] << 16 | (u32)p[1] << 8 | p[0];
}
static u32 rd16(const u8 *p, bool be) { return be ? (u32)p[0] << 8 | p[1] : (u32)p[1] << 8 | p[0]; }

static int cmp_entry(const void *a, const void *b)
{
    return strcmp(((const Sm4shMsbtEntry *)a)->label, ((const Sm4shMsbtEntry *)b)->label);
}

// The string [s, e) as UTF-8: UTF-16 units (tags 0x0E ... and their ends 0x0F skipped) or UTF-8 bytes.
static char *msbt_text(const u8 *s, const u8 *e, bool be, bool utf16)
{
    char *out = malloc((size_t)(e - s) * 2 + 4);
    size_t o = 0;
    if (!utf16) {
        for (; s < e && *s; s++) out[o++] = (char)*s;
        out[o] = 0;
        return out;
    }
    while (s + 1 < e) {
        u32 c = rd16(s, be);
        s += 2;
        if (c == 0) break;
        if (c == 0x0E) {   // a tag: u16 group, u16 type, u16 parameter bytes, the parameters
            if (s + 6 > e) break;
            s += 6 + rd16(s + 4, be);
            continue;
        }
        if (c == 0x0F) {   // a tag's end: u16 group, u16 type
            s += 4;
            continue;
        }
        if (c >= 0xD800 && c < 0xDC00 && s + 1 < e) {
            u32 d = rd16(s, be);
            if (d >= 0xDC00 && d < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00), s += 2;
        }
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) out[o++] = (char)(0xC0 | c >> 6), out[o++] = (char)(0x80 | (c & 63));
        else if (c < 0x10000) out[o++] = (char)(0xE0 | c >> 12), out[o++] = (char)(0x80 | (c >> 6 & 63)), out[o++] = (char)(0x80 | (c & 63));
        else out[o++] = (char)(0xF0 | c >> 18), out[o++] = (char)(0x80 | (c >> 12 & 63)), out[o++] = (char)(0x80 | (c >> 6 & 63)), out[o++] = (char)(0x80 | (c & 63));
    }
    out[o] = 0;
    return out;
}

bool sm4sh_msbt_parse(const u8 *b, u32 n, const char *prefix, Sm4shMsbt *out)
{
    memset(out, 0, sizeof *out);
    if (!b || n < 0x20 || memcmp(b, "MsgStdBn", 8)) return false;
    bool be = b[8] == 0xFE && b[9] == 0xFF;
    bool utf16 = b[0x0C] != 0;
    u32 lbl = 0, lbl_n = 0, txt = 0, txt_n = 0;
    for (u32 p = 0x20; p + 16 <= n;) {
        u32 sz = rd32(b + p + 4, be);
        if ((u64)p + 16 + sz > n) return false;
        if (!memcmp(b + p, "LBL1", 4)) lbl = p + 16, lbl_n = sz;
        else if (!memcmp(b + p, "TXT2", 4)) txt = p + 16, txt_n = sz;
        p += 16 + sz;
        p = (p + 15) & ~15u;
    }
    if (!lbl || !txt || lbl_n < 4 || txt_n < 4) return false;
    u32 nstr = rd32(b + txt, be);
    if (4 + 4ull * nstr > txt_n) return false;
    u32 ngroups = rd32(b + lbl, be);
    if (4 + 8ull * ngroups > lbl_n) return false;
    size_t plen = prefix ? strlen(prefix) : 0;
    u32 cap = 0;
    for (u32 g = 0; g < ngroups; g++) {
        u32 cnt = rd32(b + lbl + 4 + 8 * g, be), q = rd32(b + lbl + 8 + 8 * g, be);
        for (u32 i = 0; i < cnt; i++) {
            if (q + 1 > lbl_n) goto bad;
            u32 l = b[lbl + q];
            if (q + 1 + l + 4 > lbl_n) goto bad;
            u32 idx = rd32(b + lbl + q + 1 + l, be);
            const char *name = (const char *)b + lbl + q + 1;
            q += 5 + l;
            if (idx >= nstr || (prefix && (l < plen || strncmp(name, prefix, plen)))) continue;
            u32 a = rd32(b + txt + 4 + 4 * idx, be);
            u32 z = idx + 1 < nstr ? rd32(b + txt + 8 + 4 * idx, be) : txt_n;
            if (a > z || z > txt_n) continue;
            if (out->n == cap) {
                cap = cap ? cap * 2 : 256;
                out->e = realloc(out->e, sizeof *out->e * cap);
            }
            out->e[out->n].label = strndup(name, l);
            out->e[out->n].text = msbt_text(b + txt + a, b + txt + z, be, utf16);
            out->n++;
        }
    }
    qsort(out->e, out->n, sizeof *out->e, cmp_entry);
    return true;
bad:
    sm4sh_msbt_free(out);
    return false;
}

const char *sm4sh_msbt_find(const Sm4shMsbt *m, const char *label)
{
    Sm4shMsbtEntry key = { (char *)label, NULL };
    const Sm4shMsbtEntry *e = m->n ? bsearch(&key, m->e, m->n, sizeof *m->e, cmp_entry) : NULL;
    return e ? e->text : NULL;
}

void sm4sh_msbt_free(Sm4shMsbt *m)
{
    for (u32 i = 0; i < m->n; i++) free(m->e[i].label), free(m->e[i].text);
    free(m->e);
    memset(m, 0, sizeof *m);
}

// --- the list ---

typedef struct FigWalk { Sm4shFigure *f; u32 n, cap; } FigWalk;

static void fig_walk(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    FigWalk *w = user;
    // model/figure/<Id>/body/c00/model.nud; the stand is the base every trophy shares
    static const char kHead[] = "model/figure/", kTail[] = "/body/c00/model.nud";
    size_t pl = strlen(path), tl = sizeof kTail - 1;
    if (strncmp(path, kHead, sizeof kHead - 1) || pl < sizeof kHead + tl || strcmp(path + pl - tl, kTail)) return;
    size_t l = pl - tl - (sizeof kHead - 1);
    const char *id = path + sizeof kHead - 1;
    if (memchr(id, '/', l) || l >= SM4SH_FIGURE_ID_MAX || (l == 5 && !strncmp(id, "stand", 5))) return;
    if (w->n == w->cap) {
        w->cap = w->cap ? w->cap * 2 : 128;
        w->f = realloc(w->f, sizeof *w->f * w->cap);
    }
    Sm4shFigure *f = &w->f[w->n++];
    memset(f, 0, sizeof *f);
    snprintf(f->id, sizeof f->id, "%.*s", (int)l, id);
}

// Lines joined with `sep` (the game wraps its descriptions by hand).
static void join_lines(char *dst, size_t cap, const char *src, const char *sep)
{
    size_t o = 0;
    bool pending = false;
    for (; *src && o + 4 < cap; src++) {
        if (*src == '\n' || *src == '\r') {
            pending = true;
            continue;
        }
        if (pending && o)
            for (const char *s = sep; *s && o + 4 < cap; s++) dst[o++] = *s;
        pending = false;
        dst[o++] = *src;
    }
    dst[o] = 0;
}

static int cmp_fig(const void *a, const void *b)
{
    const Sm4shFigure *x = a, *y = b;
    int c = strcasecmp(x->name[0] ? x->name : x->id, y->name[0] ? y->name : y->id);
    return c ? c : strcmp(x->id, y->id);
}

static bool msbt_file(Sm4shFs *fs, const char *path, const char *prefix, Sm4shMsbt *m)
{
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    if (!b) return false;
    bool ok = sm4sh_msbt_parse(b, n, prefix, m);
    free(b);
    return ok;
}

u32 sm4sh_figure_list(Sm4shFs *fs, Sm4shFigure **out)
{
    *out = NULL;
    if (!fs) return 0;
    FigWalk w = { 0 };
    sm4sh_fs_walk_prefix(fs, "model/figure/", fig_walk, &w);
    Sm4shMsbt names, info;
    bool has_names = msbt_file(fs, "ui/message/menu.msbt", "MmenFigN_", &names);
    bool has_info = msbt_file(fs, "ui/message/figure.msbt", "Mfig", &info);
    for (u32 i = 0; i < w.n; i++) {
        Sm4shFigure *f = &w.f[i];
        char lab[80];
        const char *t;
        snprintf(lab, sizeof lab, "MmenFigN_%s", f->id);
        if (has_names && (t = sm4sh_msbt_find(&names, lab))) join_lines(f->name, sizeof f->name, t, " ");
        if (!has_info) continue;
        snprintf(lab, sizeof lab, "MfigI_%s", f->id);
        if ((t = sm4sh_msbt_find(&info, lab))) join_lines(f->desc, sizeof f->desc, t, " ");
        snprintf(lab, sizeof lab, "MfigD_%s", f->id);
        if ((t = sm4sh_msbt_find(&info, lab))) join_lines(f->series, sizeof f->series, t, " / ");
        snprintf(lab, sizeof lab, "MfigR_%s", f->id);
        if ((t = sm4sh_msbt_find(&info, lab))) join_lines(f->released, sizeof f->released, t, ", ");
    }
    if (has_names) sm4sh_msbt_free(&names);
    if (has_info) sm4sh_msbt_free(&info);
    if (w.n) qsort(w.f, w.n, sizeof *w.f, cmp_fig);
    u32 k = w.n;
    *out = w.f;
    return k;
}

// --- the model ---

bool sm4sh_figure_import(Sm4shFs *fs, const char *id, Sm4shFighterModel *m, char *err, size_t errlen)
{
    char name[SM4SH_FIGURE_ID_MAX + 8];
    snprintf(name, sizeof name, "figure:%s", id);
    return sm4sh_fighter_model_import(fs, name, 0, m, err, errlen);
}
