// selpicks.c — see selpicks.h. A small reader for the file's own subset of TOML (comments, `version = N`, [game] and
// [game.fighter] tables, `key = [ ... ]` arrays of strings or inline tables, over several lines).
#include "selpicks.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kGames[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

s32 selpicks_game(const char *name)
{
    for (s32 i = 0; i < 5; i++)
        if (!strcmp(name, kGames[i])) return i;
    return -1;
}

void selpicks_init(SelPicks *t) { memset(t, 0, sizeof *t); }

void selpicks_free(SelPicks *t)
{
    free(t->set);
    memset(t, 0, sizeof *t);
}

void selpicks_copy(SelPicks *dst, const SelPicks *src)
{
    selpicks_init(dst);
    if (src) dst->source = src->source, dst->start = src->start;
    if (!src || src->n <= 0) return;
    dst->set = malloc(sizeof *dst->set * (size_t)src->n);
    if (!dst->set) return;
    memcpy(dst->set, src->set, sizeof *dst->set * (size_t)src->n);
    dst->n = dst->cap = src->n;
}

const SelPickSet *selpicks_find(const SelPicks *t, const char *game, const char *fighter)
{
    for (s32 i = 0; t && game && fighter && i < t->n; i++)
        if (!strcmp(t->set[i].game, game) && !strcmp(t->set[i].fighter, fighter)) return &t->set[i];
    return NULL;
}

static SelPickSet *set_for(SelPicks *t, const char *game, const char *fighter)
{
    for (s32 i = 0; i < t->n; i++)
        if (!strcmp(t->set[i].game, game) && !strcmp(t->set[i].fighter, fighter)) return &t->set[i];
    if (t->n == t->cap) {
        s32 cap = t->cap ? t->cap * 2 : 64;
        SelPickSet *s = realloc(t->set, sizeof *s * (size_t)cap);
        if (!s) return NULL;
        t->set = s, t->cap = cap;
    }
    SelPickSet *s = &t->set[t->n++];
    memset(s, 0, sizeof *s);
    snprintf(s->game, sizeof s->game, "%s", game);
    snprintf(s->fighter, sizeof s->fighter, "%s", fighter);
    return s;
}

// --- the reader --------------------------------------------------------------------------------------------

typedef struct Rd {
    const char *err_dst;
    char *err;
    size_t errlen;
    s32 line;
} Rd;

static void note(Rd *r, const char *what)
{
    if (r->err && r->err[0] == 0) snprintf(r->err, r->errlen, "line %d: %s", (int)r->line, what);
}

static bool id_ok(const char *id)
{
    size_t n = strlen(id);
    if (!n || n >= SELP_ID_MAX) return false;
    if (!strcmp(id, "name")) return true;
    const char *c = strchr(id, ':');
    if (!c || c == id || !c[1]) return false;
    for (const char *p = id; *p; p++) {
        if (p == c) continue;
        if (!(isalnum((unsigned char)*p) || *p == '_' || *p == '.' || *p == '-')) return false;
    }
    char g[16];
    size_t gn = (size_t)(c - id);
    if (gn >= sizeof g) return false;
    memcpy(g, id, gn), g[gn] = 0;
    return selpicks_game(g) >= 0;
}

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// Skip blanks; *p at the next token.
static const char *ws(const char *p, const char *e)
{
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) p++;
    return p;
}

// A "string" at p (p at the quote): into out. Returns past the closing quote, NULL if malformed.
static const char *str(const char *p, const char *e, char *out, size_t n)
{
    size_t k = 0;
    for (p++; p < e && *p != '"'; p++) {
        if (*p == '\n') return NULL;
        if (*p == '\\' && p + 1 < e) p++;
        if (k + 1 < n) out[k++] = *p;
        else return NULL;
    }
    if (p >= e) return NULL;
    out[k] = 0;
    return p + 1;
}

// An inline table { key = value, ... } at p (at '{'): one pick. Returns past '}' (NULL if unterminated); *ok whether it is usable.
static const char *inline_table(Rd *r, const char *p, const char *e, SelPick *out, bool *ok)
{
    *ok = false;
    SelPick k;
    memset(&k, 0, sizeof k);
    k.gain = 1.0F;
    bool have_id = false, bad = false;
    for (p = ws(p + 1, e); p < e && *p != '}'; p = ws(p, e)) {
        char key[16];
        size_t kn = 0;
        while (p < e && (isalnum((unsigned char)*p) || *p == '_')) {
            if (kn + 1 < sizeof key) key[kn++] = *p;
            p++;
        }
        key[kn] = 0;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        if (!kn || p >= e || *p != '=') {
            note(r, "a pick needs `key = value` pairs");
            bad = true;
            while (p < e && *p != '}') p++;
            break;
        }
        for (p++; p < e && (*p == ' ' || *p == '\t'); p++) {}
        if (p < e && *p == '"') {
            char v[SELP_ID_MAX + 8];
            const char *q = str(p, e, v, sizeof v);
            if (!q) {
                note(r, "a string that doesn't end");
                bad = true;
                p++;
                continue;
            }
            p = q;
            if (!strcmp(key, "id")) {
                if (id_ok(v)) snprintf(k.id, sizeof k.id, "%s", v), have_id = true;
                else {
                    note(r, "a pick's id is \"name\" or \"<game>:<name>\"");
                    bad = true;
                }
            } else {
                note(r, "unknown key");
                bad = true;
            }
        } else {
            char *endp;
            double d = strtod(p, &endp);
            if (endp == p || !isfinite(d)) {
                note(r, "a number was expected");
                bad = true;
                while (p < e && *p != ',' && *p != '}') p++;
                continue;
            }
            p = endp;
            if (!strcmp(key, "at")) k.at = clampf((f32)d, 0.0F, SELP_AT_MAX);
            else if (!strcmp(key, "gain")) k.gain = clampf((f32)d, 0.0F, 1.0F);
            else if (!strcmp(key, "pitch")) k.pitch = clampf((f32)d, -24.0F, 24.0F);
            else {
                note(r, "unknown key");
                bad = true;
            }
        }
    }
    if (p >= e) return NULL;
    if (!have_id && !bad) note(r, "a pick without an id");
    *ok = have_id && !bad;
    if (*ok) *out = k;
    return p + 1;
}

// The value after `key =` for a fighter: an array of strings (version 1) or inline tables (version 2).
static void fill(Rd *r, SelPicks *t, const char *game, const char *fighter, const char *p, const char *e, bool* any)
{
    SelPickSet tmp;
    memset(&tmp, 0, sizeof tmp);
    p = ws(p, e);
    if (p >= e || *p != '[') {
        note(r, "an array was expected");
        return;
    }
    for (p = ws(p + 1, e); p < e && *p != ']'; p = ws(p, e)) {
        SelPick k;
        bool ok = false;
        memset(&k, 0, sizeof k);
        k.gain = 1.0F;
        if (*p == '"') {
            char v[SELP_ID_MAX + 8];
            const char *q = str(p, e, v, sizeof v);
            if (!q) {
                note(r, "a string that doesn't end");
                return;
            }
            p = q;
            if (id_ok(v)) snprintf(k.id, sizeof k.id, "%s", v), ok = true;
            else note(r, "a pick's id is \"name\" or \"<game>:<name>\"");
        } else if (*p == '{') {
            p = inline_table(r, p, e, &k, &ok);
            if (!p) {
                note(r, "a pick's `{` doesn't close");
                return;
            }
        } else {
            note(r, "a pick is a string or a { ... } table");
            return;
        }
        if (!ok) continue;
        if (tmp.n >= SELP_MAX) {
            note(r, "more than 16 picks: the rest are ignored");
            continue;
        }
        tmp.pick[tmp.n++] = k;
    }
    if (!tmp.n) return;
    SelPickSet *s = set_for(t, game, fighter);
    if (!s) return;
    s->n = tmp.n;
    memcpy(s->pick, tmp.pick, sizeof s->pick);
    *any = true;
}

int selpicks_parse(SelPicks *t, const char *text, size_t len, char *err, size_t errlen)
{
    Rd r = { NULL, err, errlen, 0 };
    if (err && errlen) err[0] = 0;
    char game[16] = "", fighter[48] = "";
    s32 version = 2;
    int sets = 0;
    const char *p = text, *end = text + len;
    while (p < end) {
        r.line++;
        const char *eol = memchr(p, '\n', (size_t)(end - p));
        const char *le = eol ? eol : end;
        // the logical line: a `key = [` array goes on over lines until its brackets balance (strings and comments skipped)
        char buf[16384];
        size_t bn = 0;
        s32 depth = 0, hdr = -1;   // hdr: the line's first character is `[` (a table header: its brackets aren't an array's)
        bool instr = false;
        const char *q = p;
        for (;;) {
            for (; q < le; q++) {
                char c = *q;
                if (instr) {
                    if (c == '\\' && q + 1 < le) {
                        if (bn + 2 < sizeof buf) buf[bn++] = c, buf[bn++] = *++q;
                        continue;
                    }
                    if (c == '"') instr = false;
                } else if (c == '"') instr = true;
                else if (c == '#') break;
                if (!instr && c != '"') {
                    if (hdr < 0 && c != ' ' && c != '\t' && c != '\r') hdr = c == '[';
                    if (c == '[' && hdr == 0) depth++;
                    else if (c == ']' && depth > 0) depth--;
                }
                if (bn + 1 < sizeof buf) buf[bn++] = c;
            }
            if (depth > 0 && eol && le < end) {   // continues on the next line
                const char *nx = le + 1;
                const char *ne = memchr(nx, '\n', (size_t)(end - nx));
                if (bn + 1 < sizeof buf) buf[bn++] = ' ';
                q = nx;
                le = ne ? ne : end;
                eol = ne;
                r.line++;
                continue;
            }
            break;
        }
        buf[bn] = 0;
        p = eol ? eol + 1 : end;
        char *s = buf;
        while (*s == ' ' || *s == '\t' || *s == '\r') s++;
        size_t sl = strlen(s);
        while (sl && (s[sl - 1] == ' ' || s[sl - 1] == '\t' || s[sl - 1] == '\r')) s[--sl] = 0;
        if (!sl) continue;
        if (s[0] == '[') {
            char *close = strchr(s, ']');
            if (!close) {
                note(&r, "a table header without `]`");
                game[0] = 0;
                continue;
            }
            *close = 0;
            char *dot = strchr(s + 1, '.');
            if (dot) *dot = 0;
            snprintf(game, sizeof game, "%s", s + 1);
            snprintf(fighter, sizeof fighter, "%s", dot ? dot + 1 : "");
            if (selpicks_game(game) < 0) {
                note(&r, "unknown game");
                game[0] = 0;
            }
            for (char *c = fighter; *c; c++)
                if (!(isalnum((unsigned char)*c) || *c == '_' || *c == '-')) {
                    note(&r, "bad fighter id");
                    game[0] = 0;
                    break;
                }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) {
            note(&r, "`key = value` expected");
            continue;
        }
        *eq = 0;
        char *key = s;
        size_t kl = strlen(key);
        while (kl && (key[kl - 1] == ' ' || key[kl - 1] == '\t')) key[--kl] = 0;
        const char *val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;
        if (!game[0] && !fighter[0] && (!strcmp(key, "source") || !strcmp(key, "victory_start"))) {
            char v[32];
            const char *q = *val == '"' ? str(val, val + strlen(val), v, sizeof v) : NULL;
            const bool src = !strcmp(key, "source");
            if (q && src && !strcmp(v, "victory")) t->source = SELP_SOURCE_VICTORY;
            else if (q && src && !strcmp(v, "picks")) t->source = SELP_SOURCE_PICKS;
            else if (q && !src && !strcmp(v, "after_call")) t->start = SELP_START_AFTER_CALL;
            else if (q && !src && !strcmp(v, "lock")) t->start = SELP_START_LOCK;
            else note(&r, src ? "source is \"victory\" or \"picks\"" : "victory_start is \"after_call\" or \"lock\"");
            continue;
        }
        if (!game[0] && !fighter[0] && s == key && !strcmp(key, "version")) {
            version = atoi(val);
            if (version < 1 || version > 2) {
                snprintf(err, errlen, "version %d isn't one this build reads (1, 2)", version);
                return -1;
            }
            continue;
        }
        if (!game[0]) continue;                        // (inside a table that was skipped)
        bool any = false;
        const char *ve = val + strlen(val);
        if (fighter[0] && !strcmp(key, "sounds")) fill(&r, t, game, fighter, val, ve, &any);   // version 2
        else if (!fighter[0]) {                                                                   // version 1: [game] fighter = [..]
            bool good = kl > 0 && kl < sizeof fighter;
            for (size_t i = 0; good && i < kl; i++) good = isalnum((unsigned char)key[i]) || key[i] == '_' || key[i] == '-';
            if (good) fill(&r, t, game, key, val, ve, &any);
            else note(&r, "bad fighter id");
        } else note(&r, "unknown key");
        sets += any;
    }
    return sets;
}

int selpicks_load(SelPicks *t, const char *path, char *err, size_t errlen)
{
    if (err && errlen) err[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = n >= 0 && n < (4 << 20) ? malloc((size_t)n + 1) : NULL;
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        fclose(f);
        snprintf(err, errlen, "can't read it");
        return -1;
    }
    fclose(f);
    b[n] = 0;
    int r = selpicks_parse(t, b, (size_t)n, err, errlen);
    free(b);
    return r < 0 ? -1 : 1;
}
