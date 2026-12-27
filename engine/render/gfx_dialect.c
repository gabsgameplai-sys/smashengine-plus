// gfx_dialect.c — GL-style GLSL to Vulkan-style GLSL (gfx_dialect.h).
#include "gfx_dialect.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Buf {
    char *s;
    size_t n, cap;
} Buf;

static void buf_add(Buf *b, const char *p, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        b->cap = (b->n + n + 1) * 2;
        b->s = realloc(b->s, b->cap);
    }
    memcpy(b->s + b->n, p, n);
    b->n += n;
    b->s[b->n] = 0;
}
static void buf_puts(Buf *b, const char *p) { buf_add(b, p, strlen(p)); }

static bool id_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

// p starts with the whole word w
static bool word_at(const char *p, const char *w)
{
    size_t n = strlen(w);
    return !strncmp(p, w, n) && !id_char(p[n]);
}

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    return p;
}

static void fail(GfxDialectInfo *o, const char *msg, const char *near)
{
    snprintf(o->error, sizeof o->error, "%s: %.60s", msg, near);
}

// Locations the source fixed itself: `layout(... location = N ...) in|out`.
static void explicit_locations(const char *pre, unsigned *used_in, unsigned *used_out)
{
    *used_in = *used_out = 0;
    for (const char *q = strstr(pre, "layout"); q; q = strstr(q + 6, "layout")) {
        const char *open = skip_ws(q + 6);
        if (*open != '(') continue;
        const char *close = strchr(open, ')');
        if (!close) break;
        const char *loc = NULL;
        for (const char *r = open; r < close; r++)
            if (word_at(r, "location")) loc = r;
        if (!loc) continue;
        const char *eq = strchr(loc, '=');
        if (!eq || eq > close) continue;
        int n = atoi(eq + 1);
        const char *c = skip_ws(close + 1);
        if (n < 0 || n >= 32) continue;
        if (word_at(c, "in")) *used_in |= 1u << n;
        else if (word_at(c, "out")) *used_out |= 1u << n;
    }
}

// The next free location at or after *next that the source didn't take.
static int take_location(int *next, unsigned used)
{
    while (*next < 32 && (used & (1u << *next))) (*next)++;
    return (*next)++;
}

static bool word_in(const char *w, size_t n, const char *const *list, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (strlen(list[i]) == n && !strncmp(w, list[i], n)) return true;
    return false;
}
// precision qualifiers (dropped) and interpolation qualifiers (kept)
static bool is_precision(const char *w, size_t n)
{
    static const char *const q[] = { "highp", "mediump", "lowp" };
    return word_in(w, n, q, 3);
}
static bool is_interp(const char *w, size_t n)
{
    static const char *const q[] = { "flat", "smooth", "noperspective", "centroid", "invariant" };
    return word_in(w, n, q, 5);
}

// A global declaration statement starting with uniform / in / out (after optional interpolation qualifiers), up to
// its ';'. Returns the ';' or NULL when the text isn't a plain declaration (a function prototype's `out` parameter,
// an initialiser, a block).
static const char *decl_end(const char *t)
{
    for (const char *p = t; *p; p++) {
        if (*p == ';') return p;
        if (*p == '(' || *p == ')' || *p == '{' || *p == '}' || *p == '=') return NULL;
    }
    return NULL;
}

static int array_count(const char *name)
{
    const char *br = strchr(name, '[');
    if (!br) return 1;
    int n = atoi(br + 1);
    return n > 0 ? n : 1;
}

char *gfx_dialect_rewrite(const char *pre, bool fragment, const GfxDialectInfo *vs, GfxDialectInfo *out)
{
    memset(out, 0, sizeof *out);
    Buf body = { 0 }, members = { 0 };
    unsigned used_in, used_out;
    explicit_locations(pre, &used_in, &used_out);
    for (int i = 0; fragment && vs && i < vs->nvaryings; i++) used_in |= 1u << vs->varying_location[i];   // (taken by the matched ones)
    int next_in = 0, next_out = 0, nbinding = 0, depth = 0;
    long hoist = -1;   // where the uniform block goes: in front of the first function
    char seen[GFX_DIALECT_MAX * 2][GFX_DIALECT_NAME];
    int nseen = 0;
    const char *p = pre;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        const char *t = skip_ws(p);
        const char *stmt_end = NULL;   // the ';' of a declaration starting here
        bool storage_uniform = false, storage_in = false, storage_out = false;
        if (depth == 0 && *t && *t != '#') {
            const char *w = t;
            for (;;) {   // interpolation qualifiers come first: flat in vec3 v;
                const char *e = w;
                while (id_char(*e)) e++;
                if (e > w && is_interp(w, (size_t)(e - w))) {
                    w = skip_ws(e);
                    continue;
                }
                break;
            }
            storage_uniform = word_at(w, "uniform");
            storage_in = word_at(w, "in");
            storage_out = word_at(w, "out");
            if (storage_uniform || storage_in || storage_out) {
                stmt_end = decl_end(t);
                if (!stmt_end) {
                    const char *semi = strchr(t, ';'), *eq = strchr(t, '='), *par = strchr(t, '(');
                    if (storage_uniform && semi && eq && eq < semi && (!par || par > eq)) {
                        fail(out, "a uniform with an initialiser can't go in a block", t);
                        free(body.s);
                        free(members.s);
                        return NULL;
                    }
                    storage_uniform = storage_in = storage_out = false;
                }
            }
        }
        if (stmt_end) {
            // the statement as one string (it may span lines); `rest` is the text after the storage keyword
            char stmt[512];
            size_t sl = (size_t)(stmt_end - t);
            if (sl >= sizeof stmt) {
                fail(out, "declaration too long", t);
                free(body.s);
                free(members.s);
                return NULL;
            }
            memcpy(stmt, t, sl);
            stmt[sl] = 0;
            for (char *c = stmt; *c; c++)
                if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';
            // tokens: qualifiers, [interp], storage, [precision], type, names
            char interp[24] = "";
            char *q = stmt;
            for (;;) {
                while (*q == ' ') q++;
                char *e = q;
                while (id_char(*e)) e++;
                size_t n = (size_t)(e - q);
                if (!n) break;
                if (is_interp(q, n)) {
                    if (n < sizeof interp - 2) snprintf(interp, sizeof interp, "%.*s ", (int)n, q);
                    q = e;
                    continue;
                }
                break;
            }
            while (*q == ' ') q++;
            q += storage_uniform ? 7 : storage_in ? 2 : 3;   // the storage keyword
            for (;;) {   // precision qualifiers after it
                while (*q == ' ') q++;
                char *e = q;
                while (id_char(*e)) e++;
                size_t n = (size_t)(e - q);
                if (n && is_precision(q, n)) {
                    q = e;
                    continue;
                }
                break;
            }
            char type[GFX_DIALECT_NAME];
            int k = 0;
            while (*q && *q != ' ' && k < GFX_DIALECT_NAME - 1) type[k++] = *q++;
            type[k] = 0;
            bool is_sampler = !strncmp(type, "sampler", 7);
            int nnames = 0;
            while (*q) {
                while (*q == ' ' || *q == ',') q++;
                if (!*q) break;
                char name[GFX_DIALECT_NAME], base[GFX_DIALECT_NAME];
                k = 0;
                while (*q && *q != ',' && *q != ' ' && k < GFX_DIALECT_NAME - 1) name[k++] = *q++;
                name[k] = 0;
                nnames++;
                strcpy(base, name);
                char *br = strchr(base, '[');
                if (br) *br = 0;
                if (storage_uniform) {
                    bool dup = false;   // (the same uniform declared twice: once is enough)
                    for (int i = 0; i < nseen; i++)
                        if (!strcmp(seen[i], base)) dup = true;
                    if (dup) continue;
                    if (nseen < GFX_DIALECT_MAX * 2) strcpy(seen[nseen++], base);
                    if (is_sampler) {
                        if (out->nsamplers >= GFX_DIALECT_MAX) {
                            fail(out, "too many samplers", base);
                            free(body.s);
                            free(members.s);
                            return NULL;
                        }
                        char l[160];
                        snprintf(l, sizeof l, "layout(set = %d, binding = %d) uniform %s %s;\n", fragment ? 2 : 0, nbinding, type, name);
                        buf_puts(&body, l);
                        strcpy(out->sampler_name[out->nsamplers], base);
                        out->sampler_binding[out->nsamplers++] = nbinding;
                        nbinding += array_count(name);
                    } else {
                        char l[160];
                        snprintf(l, sizeof l, "    %s %s;\n", type, name);
                        buf_puts(&members, l);
                        out->nuniforms++;
                    }
                } else {
                    // a varying or an attribute / output
                    int loc;
                    if (storage_in && fragment) {   // fragment input: where the vertex stage put the same name
                        loc = -1;
                        for (int i = 0; vs && i < vs->nvaryings; i++)
                            if (!strcmp(vs->varying_name[i], base)) loc = vs->varying_location[i];
                        if (loc < 0) loc = take_location(&next_in, used_in);
                        else used_in |= 1u << loc;
                    } else if (storage_in) {
                        loc = take_location(&next_in, used_in);
                    } else {
                        loc = take_location(&next_out, used_out);
                    }
                    char l[200];
                    snprintf(l, sizeof l, "layout(location = %d) %s%s %s %s;\n", loc, interp, storage_in ? "in" : "out", type, name);
                    buf_puts(&body, l);
                    if ((storage_out && !fragment) || (storage_in && fragment)) {
                        if (out->nvaryings < GFX_DIALECT_MAX) {
                            strcpy(out->varying_name[out->nvaryings], base);
                            out->varying_location[out->nvaryings++] = loc;
                        }
                    }
                }
            }
            if (!nnames) {
                fail(out, "declaration without a name", t);
                free(body.s);
                free(members.s);
                return NULL;
            }
            // the statement ended at stmt_end, maybe lines later: continue after it
            const char *after = stmt_end + 1;
            while (*after == ' ' || *after == '\t' || *after == '\r') after++;
            if (*after == '\n') after++;
            p = after;
            continue;
        }
        // not a declaration we rewrite: pass the line through, and watch the brace depth and the first function
        if (depth == 0 && hoist < 0 && *t && *t != '#' && strncmp(t, "layout", 6) && strncmp(t, "struct", 6)) {
            const char *par = strchr(t, '(');
            const char *eq = strchr(t, '=');
            const char *brace = strchr(t, '{');
            if (par && (!eq || eq > par) && (!brace || brace > par) && par < p + len) {
                // two identifiers before '(' : a return type and a name
                const char *e = par;
                while (e > t && *(e - 1) == ' ') e--;
                const char *b = e;
                while (b > t && id_char(*(b - 1))) b--;
                const char *c = b;
                while (c > t && *(c - 1) == ' ') c--;
                if (b < e && c > t && id_char(*(c - 1)) && strncmp(t, "const", 5)) hoist = (long)body.n;
            }
        }
        buf_add(&body, p, len);
        buf_puts(&body, "\n");
        for (size_t i = 0; i < len; i++) {
            if (p[i] == '{') depth++;
            else if (p[i] == '}') depth--;
        }
        p += len + (eol ? 1 : 0);
    }
    // the block goes in front of the first function (so structs declared before it are visible); a source with
    // no function (a test) gets it at the end
    if (hoist < 0) hoist = (long)body.n;
    Buf res = { 0 };
    buf_add(&res, body.s ? body.s : "", (size_t)hoist);
    if (members.s) {
        char hd[96];
        snprintf(hd, sizeof hd, "layout(std140, set = %d, binding = 0) uniform Params {\n", fragment ? 3 : 1);
        buf_puts(&res, hd);
        buf_puts(&res, members.s);
        buf_puts(&res, "};\n");
    }
    if (body.s) buf_add(&res, body.s + hoist, body.n - (size_t)hoist);
    free(body.s);
    free(members.s);
    if (!res.s) res.s = calloc(1, 1);
    return res.s;
}
