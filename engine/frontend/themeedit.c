// themeedit.c — see themeedit.h.
#include "themeedit.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void app(char **out, size_t *len, const char *s, size_t n)
{
    *out = realloc(*out, *len + n + 1);
    memcpy(*out + *len, s, n);
    *len += n;
    (*out)[*len] = 0;
}

static void appf(char **out, size_t *len, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void appf(char **out, size_t *len, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (k > 0) app(out, len, tmp, (size_t)k < sizeof tmp ? (size_t)k : sizeof tmp - 1);
}

bool theme_costume_equal(const ThemeCostume *a, const ThemeCostume *b)
{
    if (a->ntargets != b->ntargets || a->nexclude != b->nexclude || a->keep_shading != b->keep_shading) return false;
    if (strcmp(a->color, b->color) || strcmp(a->mode[0] ? a->mode : "natural", b->mode[0] ? b->mode : "natural")) return false;
    for (s32 i = 0; i < a->ntargets; i++)
        if (strcmp(a->targets[i], b->targets[i])) return false;
    for (s32 i = 0; i < a->nexclude; i++)
        if (strcmp(a->exclude[i], b->exclude[i])) return false;
    return true;
}

static void tag_list(char **out, size_t *len, const char *key, char tags[][24], s32 n)
{
    appf(out, len, "%s = [", key);
    for (s32 i = 0; i < n; i++) appf(out, len, "%s\"%s\"", i ? ", " : "", tags[i]);
    app(out, len, "]\n", 2);
}

void theme_costume_format(const ThemeCostume *c, char **out, size_t *len)
{
    app(out, len, "[[costume]]\n", 12);
    tag_list(out, len, "targets", (char(*)[24])c->targets, c->ntargets);
    appf(out, len, "color = \"%s\"\n", c->color);
    appf(out, len, "mode = \"%s\"\n", c->mode[0] ? c->mode : "natural");
    appf(out, len, "keep_shading = %s\n", c->keep_shading ? "true" : "false");
    if (c->nexclude) tag_list(out, len, "exclude", (char(*)[24])c->exclude, c->nexclude);
}

// --- the file's lines and tables -------------------------------------------------------------------------------

typedef struct Line { size_t at, len; bool blank, comment, header, costume; } Line;

static Line *split(const char *text, s32 *nout)
{
    s32 n = 0, cap = 64;
    Line *l = malloc(sizeof *l * (size_t)cap);
    for (size_t p = 0; text[p];) {
        size_t e = p;
        while (text[e] && text[e] != '\n') e++;
        if (n == cap) cap *= 2, l = realloc(l, sizeof *l * (size_t)cap);
        Line *x = &l[n++];
        memset(x, 0, sizeof *x);
        x->at = p, x->len = e - p + (text[e] == '\n');
        size_t q = p;
        while (q < e && (text[q] == ' ' || text[q] == '\t' || text[q] == '\r')) q++;
        x->blank = q == e;
        x->comment = text[q] == '#';
        x->header = text[q] == '[';
        if (x->header) {
            size_t r = q;
            while (r < e && text[r] == '[') r++;
            while (r < e && (text[r] == ' ' || text[r] == '\t')) r++;
            x->costume = !strncmp(text + r, "costume", 7) && (text[r + 7] == ']' || text[r + 7] == ' ' || text[r + 7] == '\t');
        }
        p = text[e] ? e + 1 : e;
    }
    *nout = n;
    return l;
}

// The first line of a table: its header's, or the comment block right above it.
static s32 attached(const Line *l, s32 h)
{
    s32 s = h;
    while (s > 0 && l[s - 1].comment) s--;
    return s;
}

// [a, b) lines' text without the trailing blank lines.
static void span(char **out, size_t *len, const char *text, const Line *l, s32 a, s32 b)
{
    while (b > a && l[b - 1].blank) b--;
    if (b <= a) return;
    size_t from = l[a].at, to = l[b - 1].at + l[b - 1].len;
    app(out, len, text + from, to - from);
    if (text[to - 1] != '\n') app(out, len, "\n", 1);
}

char *theme_costume_rewrite(const char *text, const ThemeCostume *rules, const s32 *orig, s32 n)
{
    s32 nl;
    Line *l = split(text, &nl);
    // the costume tables' spans [start, end), and the first one's start
    s32 ncs = 0, cs[THEME_MAX_COSTUME * 4][2];
    for (s32 i = 0; i < nl; i++) {
        if (!l[i].header || !l[i].costume) continue;
        s32 s = attached(l, i), e = i + 1;
        while (e < nl && !l[e].header) e++;
        if (e < nl) e = attached(l, e);
        if (ncs < (s32)(sizeof cs / sizeof cs[0])) cs[ncs][0] = s, cs[ncs][1] = e, ncs++;
    }
    // the original rules, to tell an unchanged one
    ThemeDef *def = malloc(sizeof *def);
    char err[160];
    bool parsed = theme_parse(def, text, err, sizeof err) == 0 && def->ncostume == ncs;
    char *out = NULL;
    size_t len = 0;
    app(&out, &len, "", 0);
    s32 first = ncs ? cs[0][0] : nl;
    // before the first rule (its trailing blank lines kept as they were when the rules follow)
    if (first > 0) {
        size_t to = l[first - 1].at + l[first - 1].len;
        app(&out, &len, text, to);
        if (text[to - 1] != '\n') app(&out, &len, "\n", 1);
        if (!ncs && n && !l[first - 1].blank) app(&out, &len, "\n", 1);
    }
    bool wrote = false;
    for (s32 i = 0; i < n; i++) {
        if (wrote) app(&out, &len, "\n", 1);
        s32 o = orig ? orig[i] : -1;
        if (parsed && o >= 0 && o < ncs && theme_costume_equal(&rules[i], &def->costume[o])) span(&out, &len, text, l, cs[o][0], cs[o][1]);
        else theme_costume_format(&rules[i], &out, &len);
        wrote = true;
    }
    // the rest: everything after the first rule that isn't a rule
    bool sep = wrote;
    for (s32 i = first; i < nl;) {
        s32 k = -1;
        for (s32 c = 0; c < ncs; c++)
            if (cs[c][0] == i) k = c;
        if (k >= 0) {
            i = cs[k][1];
            continue;
        }
        s32 e = i;
        while (e < nl) {
            bool starts = false;
            for (s32 c = 0; c < ncs; c++) starts |= cs[c][0] == e;
            if (starts) break;
            e++;
        }
        // a non-costume stretch [i, e)
        s32 a = i;
        while (a < e && l[a].blank) a++;
        if (a < e) {
            if (sep) app(&out, &len, "\n", 1);
            span(&out, &len, text, l, a, e);
            sep = true;
        }
        i = e;
    }
    free(def);
    free(l);
    return out;
}

char *theme_new_text(const char *name, const ThemeCostume *rules, s32 n)
{
    char *out = NULL;
    size_t len = 0;
    appf(&out, &len, "# %s: a theme made in the skin studio (FRONTEND §3.18).\n", name);
    appf(&out, &len, "name = \"%s\"\n", name);
    for (s32 i = 0; i < n; i++) {
        app(&out, &len, "\n", 1);
        theme_costume_format(&rules[i], &out, &len);
    }
    return out;
}
