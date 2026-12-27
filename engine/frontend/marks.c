// marks.c — the playtest marks (see marks.h).
#include "marks.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ptmarks_norm(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (; in && *in && k + 1 < n; in++)
        if (isalnum((unsigned char)*in)) out[k++] = (char)tolower((unsigned char)*in);
    if (n) out[k] = 0;
}

// One table's wanted keys.
typedef struct Fields {
    f32 x[PT_MARK_PORTS], y[PT_MARK_PORTS];
    s32 facing[PT_MARK_PORTS];
    bool hx, hy, hf;
} Fields;

// Reads `v` (after the `=`) as numbers: one, or a [list]. The count read (at most cap).
static s32 numbers(const char *v, f32 *out, s32 cap)
{
    while (*v == ' ' || *v == '\t') v++;
    bool list = *v == '[';
    if (list) v++;
    s32 n = 0;
    for (;;) {
        while (*v == ' ' || *v == '\t' || *v == ',') v++;
        if (!*v || *v == ']') break;
        char *end;
        double d = strtod(v, &end);
        if (end == v) return 0;
        if (n < cap) out[n] = (f32)d;
        n++;
        v = end;
        if (!list) break;
    }
    return n > cap ? cap : n;
}

// Lines of `text` as (table, key, value): calls f for each. The table is the header's text normalised per dotted part
// ("melee.final_destination" -> "melee.finaldestination"); `#` starts a comment (outside a "string").
typedef void (*LineFn)(void *user, const char *table, const char *key, const char *val);

static void each_line(const char *text, LineFn f, void *user)
{
    char table[96] = "";
    const char *p = text;
    while (*p) {
        char line[256];
        size_t n = 0;
        bool str = false;
        for (; *p && *p != '\n'; p++) {
            if (*p == '"') str = !str;
            if (*p == '#' && !str) {
                while (*p && *p != '\n') p++;
                break;
            }
            if (n + 1 < sizeof line) line[n++] = *p;
        }
        if (*p == '\n') p++;
        line[n] = 0;
        char *s = line;
        while (*s == ' ' || *s == '\t' || *s == '\r') s++;
        for (size_t e = strlen(s); e && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r'); e--) s[e - 1] = 0;
        if (!*s) continue;
        if (*s == '[') {
            char *close = strchr(s, ']');
            if (!close) continue;
            *close = 0;
            table[0] = 0;
            for (char *part = s + 1; part;) {
                char *dot = strchr(part, '.');
                if (dot) *dot = 0;
                char nm[48];
                ptmarks_norm(part, nm, sizeof nm);
                if (table[0]) strncat(table, ".", sizeof table - strlen(table) - 1);
                strncat(table, nm, sizeof table - strlen(table) - 1);
                part = dot ? dot + 1 : NULL;
            }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char key[32];
        for (size_t e = strlen(s); e && (s[e - 1] == ' ' || s[e - 1] == '\t'); e--) s[e - 1] = 0;
        snprintf(key, sizeof key, "%s", s);
        f(user, table, key, eq + 1);
    }
}

typedef struct Find {
    const char *game;                   // normalised
    char stage[48];                     // normalised; "" none
    char alias_table[64];               // "alias.<game>"
    char resolved[48];                  // the stage after the alias
    bool pass_alias;
    char game_table[64], stage_table[96];
    Fields g, s;
    bool have_game;
} Find;

static void alias_cb(void *user, const char *table, const char *key, const char *val)
{
    Find *f = user;
    if (strcmp(table, f->alias_table)) return;
    char k[48];
    ptmarks_norm(key, k, sizeof k);
    if (strcmp(k, f->stage)) return;
    const char *q = strchr(val, '"'), *e = q ? strchr(q + 1, '"') : NULL;
    if (!e) return;
    char raw[48];
    size_t n = (size_t)(e - q - 1);
    if (n >= sizeof raw) n = sizeof raw - 1;
    memcpy(raw, q + 1, n);
    raw[n] = 0;
    ptmarks_norm(raw, f->resolved, sizeof f->resolved);
}

static void fill(Fields *fl, const char *key, const char *val)
{
    f32 v[PT_MARK_PORTS];
    s32 n = numbers(val, v, PT_MARK_PORTS);
    if (!n) return;
    if (!strcmp(key, "x") && n == PT_MARK_PORTS) {
        memcpy(fl->x, v, sizeof v);
        fl->hx = true;
    } else if (!strcmp(key, "y")) {
        for (s32 i = 0; i < PT_MARK_PORTS; i++) fl->y[i] = n == PT_MARK_PORTS ? v[i] : v[0];
        fl->hy = true;
    } else if (!strcmp(key, "facing") && n == PT_MARK_PORTS) {
        for (s32 i = 0; i < PT_MARK_PORTS; i++) fl->facing[i] = v[i] < 0 ? -1 : 1;
        fl->hf = true;
    }
}

static void table_cb(void *user, const char *table, const char *key, const char *val)
{
    Find *f = user;
    if (!strcmp(table, f->game_table)) {
        f->have_game = true;
        fill(&f->g, key, val);
    } else if (f->stage_table[0] && !strcmp(table, f->stage_table)) {
        fill(&f->s, key, val);
    }
}

bool ptmarks_resolve(const char *text, const char *game, const char *stage, PtMark out[PT_MARK_PORTS])
{
    Find f;
    memset(&f, 0, sizeof f);
    char g[32];
    ptmarks_norm(game, g, sizeof g);
    ptmarks_norm(stage, f.stage, sizeof f.stage);
    snprintf(f.alias_table, sizeof f.alias_table, "alias.%s", g);
    snprintf(f.game_table, sizeof f.game_table, "%s", g);
    snprintf(f.resolved, sizeof f.resolved, "%s", f.stage);
    if (f.stage[0]) {
        each_line(text, alias_cb, &f);
        snprintf(f.stage_table, sizeof f.stage_table, "%s.%s", g, f.resolved);
    }
    each_line(text, table_cb, &f);
    if (!f.have_game) return false;
    const Fields *x = f.s.hx ? &f.s : &f.g, *y = f.s.hy ? &f.s : &f.g, *fc = f.s.hf ? &f.s : f.g.hf ? &f.g : NULL;
    if (!x->hx || !y->hy) return false;
    for (s32 i = 0; i < PT_MARK_PORTS; i++) {
        out[i].x = x->x[i];
        out[i].y = y->y[i];
        out[i].facing = fc ? fc->facing[i] : (x->x[i] > 0.0F ? -1 : 1);
    }
    return true;
}

bool ptmarks_resolve_file(const char *path, const char *game, const char *stage, PtMark out[PT_MARK_PORTS])
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    static char buf[16384];
    size_t n = fread(buf, 1, sizeof buf - 1, fp);
    fclose(fp);
    buf[n] = 0;
    return ptmarks_resolve(buf, game, stage, out);
}

size_t ptmarks_format(const PtMark *m, s32 n, char *out, size_t cap)
{
    size_t k = 0;
    if (cap) out[0] = 0;
    for (s32 i = 0; i < n && k + 1 < cap; i++) {
        int w = snprintf(out + k, cap - k, "%s%.4g,%.4g,%d", i ? ";" : "", (double)m[i].x, (double)m[i].y, (int)m[i].facing);
        if (w < 0 || (size_t)w >= cap - k) break;
        k += (size_t)w;
    }
    return k;
}

s32 ptmarks_parse(const char *s, PtMark out[PT_MARK_PORTS])
{
    s32 n = 0;
    while (s && *s && n < PT_MARK_PORTS) {
        char *e;
        double x = strtod(s, &e);
        if (*e != ',') return 0;
        double y = strtod(e + 1, &e);
        if (*e != ',') return 0;
        long fc = strtol(e + 1, &e, 10);
        out[n++] = (PtMark){ (f32)x, (f32)y, fc < 0 ? -1 : 1 };
        if (*e == ';') e++;
        else if (*e) return 0;
        s = e;
    }
    return n;
}
