// rhythm_sections.c — the rhythm studio's section notes file: see rhythm_sections.h.
#include "rhythm_sections.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void rh_sections_free(RhSections *s)
{
    for (s32 i = 0; i < s->n; i++) free(s->v[i].text);
    free(s->v);
    s->v = NULL, s->n = s->cap = 0;
}

static char *dup_n(const char *t, size_t n)
{
    char *d = malloc(n + 1);
    if (!d) return NULL;
    memcpy(d, t, n);
    d[n] = 0;
    return d;
}

bool rh_sections_add(RhSections *s, f64 start_ms, f64 end_ms, const char *text)
{
    if (s->n >= RH_SECTIONS_MAX) return false;
    if (s->n == s->cap) {
        const s32 cap = s->cap ? s->cap * 2 : 16;
        RhSection *v = realloc(s->v, (size_t)cap * sizeof *v);
        if (!v) return false;
        s->v = v, s->cap = cap;
    }
    if (!text) text = "";
    char *t = dup_n(text, strlen(text));
    if (!t) return false;
    if (end_ms < start_ms) {
        const f64 x = start_ms;
        start_ms = end_ms, end_ms = x;
    }
    s->v[s->n++] = (RhSection){ start_ms, end_ms, t };
    return true;
}

void rh_sections_sort(RhSections *s)
{
    for (s32 i = 1; i < s->n; i++) {   // (insertion: stable, and the lists are short)
        const RhSection x = s->v[i];
        s32 j = i;
        while (j > 0 && (s->v[j - 1].start_ms > x.start_ms || (s->v[j - 1].start_ms == x.start_ms && s->v[j - 1].end_ms > x.end_ms))) {
            s->v[j] = s->v[j - 1];
            j--;
        }
        s->v[j] = x;
    }
}

// --- writing -------------------------------------------------------------------------------------------------------------------------------

typedef struct Buf {
    char *p;
    size_t n, cap;
    bool oom;
} Buf;

static void put(Buf *b, const char *t, size_t n)
{
    if (b->oom) return;
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (b->n + n + 1 > cap) cap *= 2;
        char *p = realloc(b->p, cap);
        if (!p) {
            b->oom = true;
            return;
        }
        b->p = p, b->cap = cap;
    }
    memcpy(b->p + b->n, t, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void putf(Buf *b, const char *fmt, ...)
{
    char t[256];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    if (n > 0) put(b, t, (size_t)n < sizeof t ? (size_t)n : sizeof t - 1);
}

// A TOML basic string: quotes, backslashes and control characters escaped; UTF-8 bytes as they are.
static void put_str(Buf *b, const char *s)
{
    put(b, "\"", 1);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"': put(b, "\\\"", 2); break;
        case '\\': put(b, "\\\\", 2); break;
        case '\n': put(b, "\\n", 2); break;
        case '\t': put(b, "\\t", 2); break;
        case '\r': put(b, "\\r", 2); break;
        default:
            if (*p < 0x20 || *p == 0x7F) putf(b, "\\u%04X", (unsigned)*p);
            else put(b, (const char *)p, 1);
        }
    }
    put(b, "\"", 1);
}

char *rh_sections_text(const RhSections *s)
{
    Buf b = { 0 };
    putf(&b, "# The rhythm studio's section notes (FRONTEND.md \"The rhythm studio\"): text on spans of the song, in song seconds.\n");
    putf(&b, "# Beside the takes, never part of the chart: the rhythm mode doesn't read it.\n");
    putf(&b, "format = %d\n", RH_SECTIONS_FORMAT);
    for (s32 i = 0; i < s->n; i++) {
        const RhSection *e = &s->v[i];
        putf(&b, "\n[[section]]\nstart = %.3f\nend = %.3f\ntext = ", e->start_ms / 1000.0, e->end_ms / 1000.0);
        put_str(&b, e->text ? e->text : "");
        put(&b, "\n", 1);
    }
    if (b.oom) {
        free(b.p);
        return NULL;
    }
    return b.p;
}

// --- reading -------------------------------------------------------------------------------------------------------------------------------

typedef struct Rd {
    const char *p;
    s32 line;
    char *err;
    size_t errlen;
} Rd;

static int fail(Rd *r, const char *fmt, ...)
{
    char m[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    snprintf(r->err, r->errlen, "line %d: %s", (int)r->line, m);
    return -1;
}

static void skip_ws(Rd *r)
{
    while (*r->p == ' ' || *r->p == '\t') r->p++;
}

// The rest of the line: spaces, then a comment or the end of the line (or file). -1: something else there.
static int end_line(Rd *r)
{
    skip_ws(r);
    if (*r->p == '#')
        while (*r->p && *r->p != '\n') r->p++;
    if (*r->p == '\r') r->p++;
    if (*r->p == '\n') {
        r->p++, r->line++;
        return 0;
    }
    return *r->p ? fail(r, "unexpected text after the value") : 0;
}

static void put_utf8(Buf *b, u32 c)
{
    char u[4];
    size_t n;
    if (c < 0x80) u[0] = (char)c, n = 1;
    else if (c < 0x800) u[0] = (char)(0xC0 | (c >> 6)), u[1] = (char)(0x80 | (c & 0x3F)), n = 2;
    else if (c < 0x10000) u[0] = (char)(0xE0 | (c >> 12)), u[1] = (char)(0x80 | ((c >> 6) & 0x3F)), u[2] = (char)(0x80 | (c & 0x3F)), n = 3;
    else
        u[0] = (char)(0xF0 | (c >> 18)), u[1] = (char)(0x80 | ((c >> 12) & 0x3F)), u[2] = (char)(0x80 | ((c >> 6) & 0x3F)), u[3] = (char)(0x80 | (c & 0x3F)),
        n = 4;
    put(b, u, n);
}

// A string value at r->p (any of TOML's four kinds) into b. -1: malformed.
static int read_str(Rd *r, Buf *b)
{
    const char q = *r->p;
    const bool multi = r->p[1] == q && r->p[2] == q, literal = q == '\'';
    r->p += multi ? 3 : 1;
    if (multi) {   // (a newline right after the opening quotes is dropped)
        if (*r->p == '\r' && r->p[1] == '\n') r->p++;
        if (*r->p == '\n') r->p++, r->line++;
    }
    put(b, "", 0);
    for (;;) {
        const char c = *r->p;
        if (!c) return fail(r, "an unclosed string");
        if (c == q && (!multi || (r->p[1] == q && r->p[2] == q))) {
            r->p += multi ? 3 : 1;
            if (multi)   // (""""a"""" style: up to two quotes right before the closing ones belong to the string)
                for (int k = 0; k < 2 && *r->p == q; k++) put(b, &q, 1), r->p++;
            break;
        }
        if (c == '\n') {
            if (!multi) return fail(r, "a newline inside a one-line string (write \\n)");
            r->line++;
        }
        if (c == '\\' && !literal) {
            const char e = r->p[1];
            r->p += 2;
            switch (e) {
            case 'n': put(b, "\n", 1); break;
            case 't': put(b, "\t", 1); break;
            case 'r': put(b, "\r", 1); break;
            case 'b': put(b, "\b", 1); break;
            case 'f': put(b, "\f", 1); break;
            case 'e': put(b, "\x1b", 1); break;
            case '"': put(b, "\"", 1); break;
            case '\\': put(b, "\\", 1); break;
            case 'u':
            case 'U': {
                const int nd = e == 'u' ? 4 : 8;
                u32 cp = 0;
                for (int k = 0; k < nd; k++) {
                    const char h = r->p[k];
                    if (!isxdigit((unsigned char)h)) return fail(r, "a bad \\%c escape", e);
                    cp = cp * 16 + (u32)(isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10));
                }
                if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return fail(r, "\\%c%.*s isn't a character", e, nd, r->p);
                r->p += nd;
                put_utf8(b, cp);
                break;
            }
            default:
                if (multi && (e == '\n' || e == ' ' || e == '\t' || e == '\r')) {   // a line-ending backslash: the whitespace after it dropped
                    r->p--;
                    while (*r->p == ' ' || *r->p == '\t' || *r->p == '\r' || *r->p == '\n') r->line += *r->p == '\n', r->p++;
                    break;
                }
                return fail(r, "an unknown escape \\%c", e ? e : '0');
            }
            continue;
        }
        put(b, r->p, 1);
        r->p++;
    }
    if (b->oom) return fail(r, "out of memory");
    if (b->n > RH_SECTION_TEXT_MAX) return fail(r, "a text over %d bytes", RH_SECTION_TEXT_MAX);
    return 0;
}

int rh_sections_parse(RhSections *s, const char *text, char *err, size_t errlen)
{
    rh_sections_free(s);
    Rd r = { text, 1, err, errlen };
    bool in_sec = false, other = false, has_end = false, has_start = false;
    Buf val = { 0 };
    int rc = 0;
#define FINISH_SECTION()                                                                                                                        \
    do {                                                                                                                                       \
        if (in_sec) {                                                                                                                          \
            RhSection *e = &s->v[s->n - 1];                                                                                                    \
            if (!has_start) { rc = fail(&r, "a [[section]] without a start"); goto out; }                                                       \
            if (!has_end) e->end_ms = e->start_ms;                                                                                              \
            if (e->end_ms < e->start_ms) { const f64 x = e->start_ms; e->start_ms = e->end_ms, e->end_ms = x; }                                \
        }                                                                                                                                      \
    } while (0)
    for (;;) {
        while (*r.p == ' ' || *r.p == '\t' || *r.p == '\r' || *r.p == '\n') r.line += *r.p == '\n', r.p++;
        if (!*r.p) break;
        if (*r.p == '#') {
            while (*r.p && *r.p != '\n') r.p++;
            continue;
        }
        if (*r.p == '[') {   // a table: [[section]] a note; anything else read past (a later format's)
            FINISH_SECTION();
            const bool arr = r.p[1] == '[';
            const char *a = r.p + (arr ? 2 : 1);
            const char *z = strchr(a, ']');
            const char *nl = strchr(a, '\n');
            if (!z || (nl && nl < z)) { rc = fail(&r, "an unclosed table header"); goto out; }
            while (*a == ' ' || *a == '\t') a++;
            const char *ze = z;
            while (ze > a && (ze[-1] == ' ' || ze[-1] == '\t')) ze--;
            const bool sec = arr && ze - a == 7 && !strncmp(a, "section", 7);
            r.p = z + 1 + (arr && z[1] == ']' ? 1 : 0);
            if (sec) {
                if (!rh_sections_add(s, 0.0, 0.0, "")) {
                    rc = s->n >= RH_SECTIONS_MAX ? fail(&r, "more than %d notes", RH_SECTIONS_MAX) : fail(&r, "out of memory");
                    goto out;
                }
                in_sec = true, other = false, has_start = has_end = false;
            } else
                in_sec = false, other = true;
            if ((rc = end_line(&r))) goto out;
            continue;
        }
        // key = value
        const char *k = r.p;
        while (isalnum((unsigned char)*r.p) || *r.p == '_' || *r.p == '-') r.p++;
        const size_t kn = (size_t)(r.p - k);
        if (!kn) { rc = fail(&r, "not key = value"); goto out; }
        skip_ws(&r);
        if (*r.p != '=') { rc = fail(&r, "not key = value"); goto out; }
        r.p++;
        skip_ws(&r);
        char key[32];
        snprintf(key, sizeof key, "%.*s", (int)(kn < sizeof key - 1 ? kn : sizeof key - 1), k);
        if (*r.p == '"' || *r.p == '\'') {
            val.n = 0, val.oom = false;
            if ((rc = read_str(&r, &val))) goto out;
            if (in_sec && !strcmp(key, "text")) {
                RhSection *e = &s->v[s->n - 1];
                char *t = dup_n(val.p ? val.p : "", val.n);
                if (!t) { rc = fail(&r, "out of memory"); goto out; }
                free(e->text);
                e->text = t;
            } else if (in_sec && (!strcmp(key, "start") || !strcmp(key, "end"))) {
                rc = fail(&r, "%s is a number of seconds", key);
                goto out;
            }
        } else {   // a number (or a value of a later format's: read past to the line's end)
            const char *v = r.p;
            char *e = NULL;
            errno = 0;
            const double x = strtod(v, &e);
            const bool num = e != v && isfinite(x);
            const bool want = !other && ((in_sec && (!strcmp(key, "start") || !strcmp(key, "end"))) || (!in_sec && !strcmp(key, "format")));
            if (want && !num) { rc = fail(&r, "%s isn't a number", key); goto out; }
            if (want) {
                r.p = e;
                if (!in_sec) {
                    if (x > RH_SECTIONS_FORMAT) { rc = fail(&r, "format %g is newer than this build reads (%d)", x, RH_SECTIONS_FORMAT); goto out; }
                } else if (!strcmp(key, "start")) s->v[s->n - 1].start_ms = x * 1000.0, has_start = true;
                else s->v[s->n - 1].end_ms = x * 1000.0, has_end = true;
            } else {
                while (*r.p && *r.p != '\n' && *r.p != '#') r.p++;
            }
        }
        if ((rc = end_line(&r))) goto out;
    }
    FINISH_SECTION();
out:
#undef FINISH_SECTION
    free(val.p);
    if (rc) rh_sections_free(s);
    return rc;
}

int rh_sections_load(RhSections *s, const char *path, char *err, size_t errlen)
{
    rh_sections_free(s);
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (errno == ENOENT) return 0;
        snprintf(err, errlen, "%s: %s", path, strerror(errno));
        return -1;
    }
    Buf b = { 0 };
    char tmp[65536];
    for (size_t n; (n = fread(tmp, 1, sizeof tmp, f)) > 0;) put(&b, tmp, n);
    fclose(f);
    if (b.oom) {
        free(b.p);
        snprintf(err, errlen, "%s: out of memory", path);
        return -1;
    }
    char e[200] = "";
    const int rc = rh_sections_parse(s, b.p ? b.p : "", e, sizeof e);
    free(b.p);
    if (rc) snprintf(err, errlen, "%s: %s", path, e);
    return rc;
}

bool rh_sections_save(const RhSections *s, const char *path, char *err, size_t errlen)
{
    if (s->n == 0) {   // (no notes: no file)
        if (remove(path) != 0 && errno != ENOENT) return snprintf(err, errlen, "can't remove %s: %s", path, strerror(errno)), false;
        return true;
    }
    char *t = rh_sections_text(s);
    if (!t) return snprintf(err, errlen, "out of memory"), false;
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        snprintf(err, errlen, "can't write %s: %s", tmp, strerror(errno));
        free(t);
        return false;
    }
    const size_t n = strlen(t);
    bool ok = fwrite(t, 1, n, f) == n;
    ok = (fclose(f) == 0) && ok;
    free(t);
    if (!ok || rename(tmp, path) != 0) {
        snprintf(err, errlen, "can't write %s: %s", path, strerror(errno));
        remove(tmp);
        return false;
    }
    return true;
}
