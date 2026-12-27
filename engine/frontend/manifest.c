// manifest.c — reader for data/fighters.toml. A small TOML subset; unknown keys are errors so a
// typo in the manifest fails loudly instead of silently dropping an alias.
#include "manifest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const kManifestGameKeys[MGAME_COUNT] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
const char *const kManifestStatusNames[4] = { "", "verified", "unverified", "broken" };
const char *const kManifestSpecialsNames[4] = { "", "verified", "partial", "approximate" };

typedef struct Parser {
    const char *p;
    int line;
    char *err;
    size_t errlen;
} Parser;

static int fail(Parser *ps, const char *msg)
{
    snprintf(ps->err, ps->errlen, "line %d: %s", ps->line, msg);
    return -1;
}

static void skip_ws(Parser *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r') ps->p++;
}

// Skip whitespace, a comment, and the end of the line. Returns -1 if other text remains.
static int end_line(Parser *ps)
{
    skip_ws(ps);
    if (*ps->p == '#') while (*ps->p && *ps->p != '\n') ps->p++;
    if (*ps->p == '\n') { ps->p++; ps->line++; return 0; }
    if (!*ps->p) return 0;
    return fail(ps, "unexpected text at end of line");
}

static bool is_bare(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }

// A bare or quoted key/id.
static int read_key(Parser *ps, char *out, size_t n)
{
    size_t k = 0;
    if (*ps->p == '"') {
        ps->p++;
        while (*ps->p && *ps->p != '"' && *ps->p != '\n') {
            if (k + 1 >= n) return fail(ps, "key too long");
            out[k++] = *ps->p++;
        }
        if (*ps->p != '"') return fail(ps, "unterminated quoted key");
        ps->p++;
    } else {
        while (is_bare(*ps->p)) {
            if (k + 1 >= n) return fail(ps, "key too long");
            out[k++] = *ps->p++;
        }
    }
    out[k] = 0;
    return k ? 0 : fail(ps, "expected a key");
}

static int read_string(Parser *ps, char *out, size_t n)
{
    skip_ws(ps);
    if (*ps->p != '"') return fail(ps, "expected a string");
    ps->p++;
    size_t k = 0;
    while (*ps->p && *ps->p != '"' && *ps->p != '\n') {
        char c = *ps->p++;
        if (c == '\\' && *ps->p) c = *ps->p++;
        if (k + 1 >= n) return fail(ps, "string too long");
        out[k++] = c;
    }
    if (*ps->p != '"') return fail(ps, "unterminated string");
    ps->p++;
    out[k] = 0;
    return 0;
}

static int expect(Parser *ps, char c)
{
    skip_ws(ps);
    if (*ps->p != c) {
        char msg[32];
        snprintf(msg, sizeof msg, "expected '%c'", c);
        return fail(ps, msg);
    }
    ps->p++;
    return 0;
}

// game = { kind = "...", partner = "...", status = "...", specials = "..." }
static int read_game(Parser *ps, ManifestFighter *f, int g)
{
    if (expect(ps, '{')) return -1;
    for (;;) {
        skip_ws(ps);
        if (*ps->p == '}') { ps->p++; break; }
        char key[32];
        if (read_key(ps, key, sizeof key) || expect(ps, '=')) return -1;
        char *dst, status[16], specials[16];
        if (!strcmp(key, "kind")) dst = f->kind[g];
        else if (!strcmp(key, "partner")) dst = f->partner[g];
        else if (!strcmp(key, "status")) dst = status;
        else if (!strcmp(key, "specials")) dst = specials;
        else return fail(ps, "unknown key in game table");
        if (read_string(ps, dst, dst == status || dst == specials ? sizeof status : MANIFEST_KIND_MAX)) return -1;
        if (dst == specials) {
            f->specials[g] = MSPECIALS_NONE;
            for (u8 k = 1; k < 4; k++)
                if (!strcmp(specials, kManifestSpecialsNames[k])) f->specials[g] = k;
            if (f->specials[g] == MSPECIALS_NONE) return fail(ps, "specials must be verified, partial or approximate");
        }
        if (dst == status) {
            f->status[g] = MSTATUS_NONE;
            for (u8 k = 1; k < 4; k++)
                if (!strcmp(status, kManifestStatusNames[k])) f->status[g] = k;
            if (f->status[g] == MSTATUS_NONE) return fail(ps, "status must be verified, unverified or broken");
        }
        skip_ws(ps);
        if (*ps->p == ',') ps->p++;
    }
    return f->kind[g][0] ? 0 : fail(ps, "game table without kind");
}

static int read_number(Parser *ps, f32 *out)
{
    skip_ws(ps);
    char *end;
    double d = strtod(ps->p, &end);
    if (end == ps->p) return fail(ps, "expected a number");
    ps->p = end;
    *out = (f32)d;
    return 0;
}

int manifest_parse(Manifest *m, const char *text, char *err, size_t errlen)
{
    memset(m, 0, sizeof *m);
    Parser ps = { text, 1, err, errlen };
    ManifestFighter *cur = NULL;
    while (*ps.p) {
        skip_ws(&ps);
        if (*ps.p == '#' || *ps.p == '\n' || !*ps.p) {
            if (end_line(&ps)) return -1;
            continue;
        }
        if (*ps.p == '[') {
            ps.p++;
            char table[16];
            if (read_key(&ps, table, sizeof table)) return -1;
            if (strcmp(table, "fighter") || *ps.p != '.') return fail(&ps, "only [fighter.<id>] tables are allowed");
            ps.p++;
            if (m->count == MANIFEST_MAX_FIGHTERS) return fail(&ps, "too many fighters");
            cur = &m->f[m->count];
            if (read_key(&ps, cur->id, sizeof cur->id) || expect(&ps, ']')) return -1;
            if (manifest_find(m, cur->id) >= 0) return fail(&ps, "duplicate fighter id");
            cur->playable = true;
            m->count++;
            if (end_line(&ps)) return -1;
            continue;
        }
        if (!cur) return fail(&ps, "key outside a [fighter.<id>] table");
        char key[32];
        if (read_key(&ps, key, sizeof key) || expect(&ps, '=')) return -1;
        int g = -1;
        for (int i = 0; i < MGAME_COUNT; i++)
            if (!strcmp(key, kManifestGameKeys[i])) g = i;
        if (g >= 0) {
            if (read_game(&ps, cur, g)) return -1;
        } else if (!strcmp(key, "name")) {
            if (read_string(&ps, cur->name, sizeof cur->name)) return -1;
        } else if (!strcmp(key, "forms_of")) {
            if (read_string(&ps, cur->forms_of, sizeof cur->forms_of)) return -1;
        } else if (!strcmp(key, "echo_of")) {
            if (read_string(&ps, cur->echo_of, sizeof cur->echo_of)) return -1;
        } else if (!strcmp(key, "base")) {
            if (read_string(&ps, cur->base, sizeof cur->base)) return -1;
        } else if (!strcmp(key, "playable")) {
            skip_ws(&ps);
            if (!strncmp(ps.p, "true", 4)) { cur->playable = true; ps.p += 4; }
            else if (!strncmp(ps.p, "false", 5)) { cur->playable = false; ps.p += 5; }
            else return fail(&ps, "expected true or false");
        } else if (!strcmp(key, "portrait_anchor")) {
            if (expect(&ps, '[') || read_number(&ps, &cur->anchor[0]) || expect(&ps, ',') ||
                read_number(&ps, &cur->anchor[1]) || expect(&ps, ']'))
                return -1;
            cur->has_anchor = true;
        } else {
            return fail(&ps, "unknown key");
        }
        if (end_line(&ps)) return -1;
    }
    // Relations must name fighters that exist.
    for (s32 i = 0; i < m->count; i++) {
        const ManifestFighter *f = &m->f[i];
        const char *rel[3] = { f->forms_of, f->echo_of, f->base };
        for (int k = 0; k < 3; k++)
            if (rel[k][0] && manifest_find(m, rel[k]) < 0) {
                snprintf(err, errlen, "fighter %s: relation names unknown fighter %s", f->id, rel[k]);
                return -1;
            }
        if (!f->name[0]) {
            snprintf(err, errlen, "fighter %s has no name", f->id);
            return -1;
        }
    }
    return 0;
}

int manifest_load(Manifest *m, const char *path, char *err, size_t errlen)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        snprintf(err, errlen, "cannot open %s", path);
        return -1;
    }
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    size_t got = buf ? fread(buf, 1, (size_t)n, fp) : 0;
    fclose(fp);
    if (!buf) {
        snprintf(err, errlen, "out of memory");
        return -1;
    }
    buf[got] = 0;
    int r = manifest_parse(m, buf, err, errlen);
    free(buf);
    return r;
}

s32 manifest_find(const Manifest *m, const char *id)
{
    for (s32 i = 0; i < m->count; i++)
        if (!strcmp(m->f[i].id, id)) return i;
    return -1;
}

s32 manifest_find_kind(const Manifest *m, ManifestGame g, const char *kind)
{
    for (s32 i = 0; i < m->count; i++)
        if (!strcmp(m->f[i].kind[g], kind)) return i;
    return -1;
}
