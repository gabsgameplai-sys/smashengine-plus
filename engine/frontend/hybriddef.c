// hybriddef.c — see hybriddef.h (research/crossgame.md §19).
#include "hybriddef.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "sm_path.h"

u32 hybrid_def_hash(const void *p, size_t n)
{
    const u8 *b = p;
    u32 h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

// A bare or quoted token: the quotes taken off (false on an unterminated quote).
static bool unquote(char *s, char **out)
{
    s = trim(s);
    if (*s == '"') {
        char *q = strchr(s + 1, '"');
        if (!q) return false;
        *q = 0;
        *out = s + 1;
        return true;
    }
    *out = s;
    return true;
}

// The body of a fighter (its id or the game's kind name), added when new: -1 with err.
static s32 body_of(HybridDef *d, const char *who, s32 mgame, const SessionContent *c, char *err, size_t errlen, s32 line)
{
    s32 cell = session_cell_find_in(c, who, mgame), e = session_cell_entry(c, cell, mgame);
    if (e < 0 || !c->roster[e].ok) {
        snprintf(err, errlen, "line %d: no playable %s fighter '%s'", (int)line, session_game_label(mgame), who);
        return -1;
    }
    s32 kind = c->roster[e].kind;
    for (s32 k = 0; k < d->nbodies; k++)
        if (d->kind[k] == kind) return k;
    if (d->nbodies >= SM_HYBRID_BODIES) {
        snprintf(err, errlen, "line %d: '%s' would be a %dth fighter (at most the base and %d donors)", (int)line, who,
                 (int)d->nbodies + 1, SM_HYBRID_BODIES - 1);
        return -1;
    }
    d->kind[d->nbodies] = (s16)kind;
    d->body_game[d->nbodies] = d->game;
    return d->nbodies++;
}

int hybrid_def_parse(HybridDef *d, const char *id, const char *text, size_t len, const SessionContent *c, char *err, size_t errlen)
{
    memset(d, 0, sizeof *d);
    memset(d->owner, SM_HY_BASE, sizeof d->owner);
    for (s32 g = SM_HYG_COUNT; g < SM_HYG_SLOTS; g++) d->owner[g] = 0;
    snprintf(d->name, sizeof d->name, "%s", id);
    d->hash = hybrid_def_hash(text, len);
    char *buf = malloc(len + 1);
    if (!buf) return snprintf(err, errlen, "out of memory"), -1;
    memcpy(buf, text, len);
    buf[len] = 0;
    // the entries of the tables are resolved once the whole file is read (the game and the base may come after them)
    enum { TOP, GROUPS, STATES } sec = TOP;
    s32 mgame = -1, line = 0, rc = -1;
    char base[64] = "";
    struct Pending { char key[48], who[64]; u8 states; s32 line; } *pend = calloc(256, sizeof *pend);
    s32 npend = 0;
    if (!pend) goto out;
    for (char *save = NULL, *ln = strtok_r(buf, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
        line++;
        char *hash = NULL;
        for (char *p = ln, q = 0; *p; p++) {   // a comment outside quotes
            if (*p == '"') q = !q;
            else if (*p == '#' && !q) {
                hash = p;
                break;
            }
        }
        if (hash) *hash = 0;
        char *s = trim(ln);
        if (!*s) continue;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (!e) {
                snprintf(err, errlen, "line %d: unterminated table", (int)line);
                goto out;
            }
            *e = 0;
            char *name = trim(s + 1);
            if (!strcmp(name, "groups")) sec = GROUPS;
            else if (!strcmp(name, "states")) sec = STATES;
            else {
                snprintf(err, errlen, "line %d: unknown table [%s] (groups, states)", (int)line, name);
                goto out;
            }
            continue;
        }
        char *eq = strchr(s, '=');
        char *k = NULL, *v = NULL;
        if (!eq || (*eq = 0, !unquote(s, &k)) || !unquote(eq + 1, &v) || !*k || !*v) {
            snprintf(err, errlen, "line %d: expected key = \"value\"", (int)line);
            goto out;
        }
        if (sec == TOP) {
            if (!strcmp(k, "name")) snprintf(d->name, sizeof d->name, "%s", v);
            else if (!strcmp(k, "game")) mgame = gamedata_parse_game(v);
            else if (!strcmp(k, "base")) snprintf(base, sizeof base, "%s", v);
            else {
                snprintf(err, errlen, "line %d: unknown key '%s' (name, game, base)", (int)line, k);
                goto out;
            }
            if (!strcmp(k, "game") && mgame < 0) {
                snprintf(err, errlen, "line %d: no game '%s'", (int)line, v);
                goto out;
            }
            continue;
        }
        if (npend >= 256) {
            snprintf(err, errlen, "line %d: too many entries", (int)line);
            goto out;
        }
        snprintf(pend[npend].key, sizeof pend[npend].key, "%s", k);
        snprintf(pend[npend].who, sizeof pend[npend].who, "%s", v);
        pend[npend].states = sec == STATES;
        pend[npend++].line = line;
    }
    if (mgame < 0 || !base[0]) {
        snprintf(err, errlen, "a definition names its game and its base");
        goto out;
    }
    if (!(c->games >> mgame & 1u)) {
        snprintf(err, errlen, "%s isn't open (no game data)", session_game_label(mgame));
        goto out;
    }
    const GameModule *gm = fsession_game_module(mgame);
    if (!gm || !gm->hybrid) {
        snprintf(err, errlen, "%s fighters can't be hybrids yet (Melee only: research/crossgame.md §19)", session_game_label(mgame));
        goto out;
    }
    d->game = (u8)fsession_sm_game(mgame);
    if (body_of(d, base, mgame, c, err, errlen, 0) != 0) goto out;
    for (s32 i = 0; i < npend; i++) {
        s32 b = body_of(d, pend[i].who, mgame, c, err, errlen, pend[i].line);
        if (b < 0) goto out;
        if (!pend[i].states) {
            const char *why = NULL;
            s32 g = hybrid_group_parse(pend[i].key, &why);
            if (g < 0) {
                snprintf(err, errlen, "line %d: %s%s%s", (int)pend[i].line, why ? why : "no group '", why ? "" : pend[i].key, why ? "" : "'");
                goto out;
            }
            d->owner[g] = (u8)b;
            continue;
        }
        char *end = NULL;
        long n = strtol(pend[i].key, &end, 10);
        s32 st = end && !*end ? (s32)n : hybrid_state_by_name(gm, pend[i].key);
        if (st < 0 || !gm->state_def || !gm->state_def(st)) {
            snprintf(err, errlen, "line %d: no %s state '%s' (its common states' names)", (int)pend[i].line, gm->name, pend[i].key);
            goto out;
        }
        if (d->nraw >= SM_HYBRID_RAW) {
            snprintf(err, errlen, "line %d: at most %d states", (int)pend[i].line, SM_HYBRID_RAW);
            goto out;
        }
        d->raw[d->nraw].state = (s16)st;
        d->raw[d->nraw++].body = (u8)b;
    }
    d->on = 1;
    rc = 0;
out:
    free(pend);
    free(buf);
    if (rc) memset(d, 0, sizeof *d);
    return rc;
}

int hybrid_def_load(HybridDef *d, const char *ref, const SessionContent *c, char *err, size_t errlen)
{
    char path[1024], id[64];
    bool is_path = strchr(ref, '/') != NULL || (strlen(ref) > 5 && !strcmp(ref + strlen(ref) - 5, ".toml"));
    if (is_path) snprintf(path, sizeof path, "%s", ref);
    else snprintf(path, sizeof path, "%s/hybrids/%s.toml", sm_data_dir(), ref);
    const char *slash = strrchr(path, '/');
    snprintf(id, sizeof id, "%s", slash ? slash + 1 : path);
    char *dot = strrchr(id, '.');
    if (dot && !strcmp(dot, ".toml")) *dot = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return snprintf(err, errlen, "hybrid %s: can't open %s", ref, path), -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = n >= 0 && n < (1 << 20) ? malloc((size_t)n + 1) : NULL;
    size_t got = text ? fread(text, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!text || got != (size_t)n) {
        free(text);
        return snprintf(err, errlen, "hybrid %s: can't read %s", ref, path), -1;
    }
    char e2[200];
    int rc = hybrid_def_parse(d, id, text, (size_t)n, c, e2, sizeof e2);
    free(text);
    if (rc) snprintf(err, errlen, "hybrid %s (%s): %s", id, path, e2);
    return rc;
}
