// resmusic.c — see resmusic.h.
#include "resmusic.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_path.h"
#include "ui/paperfx.h"

// --- the TOML subset ----------------------------------------------------------------------------------------------

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

// A "string" value into out (an escaped quote kept as the quote); the rest of the line after it in *rest.
static bool str_value(const char *v, char *out, size_t n, const char **rest)
{
    if (*v != '"') return false;
    size_t k = 0;
    for (v++; *v && *v != '"'; v++) {
        if (*v == '\\' && v[1]) v++;
        if (k + 1 < n) out[k++] = *v;
    }
    out[k] = 0;
    if (rest) *rest = *v == '"' ? v + 1 : v;
    return *v == '"';
}

// An array of strings on one line (`["a", "b"]`) into list (at most RM_LIST); the count.
static s32 str_array(const char *v, char list[][RM_ID])
{
    s32 n = 0;
    if (*v != '[') return 0;
    v++;
    while (*v && *v != ']') {
        while (*v == ' ' || *v == ',') v++;
        if (*v != '"') break;
        const char *rest;
        char tmp[RM_ID];
        if (!str_value(v, tmp, sizeof tmp, &rest)) break;
        if (n < RM_LIST) snprintf(list[n++], RM_ID, "%s", tmp);
        v = rest;
    }
    return n;
}

static RmTheme *theme_get(RmGame *g, const char *id)
{
    for (s32 i = 0; i < g->ntheme; i++)
        if (!strcmp(g->theme[i].id, id)) return &g->theme[i];
    if (g->ntheme >= RM_THEMES) return NULL;
    RmTheme *t = &g->theme[g->ntheme++];
    memset(t, 0, sizeof *t);
    snprintf(t->id, sizeof t->id, "%s", id);
    return t;
}

enum { SEC_NONE, SEC_GAME, SEC_THEME, SEC_FIGHTER, SEC_RESULTS, SEC_AFTER };

int resmusic_parse(ResMusic *t, const char *text, char *err, size_t errlen)
{
    memset(t, 0, sizeof *t);
    RmGame *g = NULL;
    RmTheme *th = NULL;
    s32 sec = SEC_NONE;
    s32 lineno = 0;
    const char *p = text;
    char line[2048];
    while (*p) {
        size_t n = strcspn(p, "\n");
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
        p += n + (p[n] ? 1 : 0);
        lineno++;
        char *l = trim(line);
        if (!*l || *l == '#') continue;
        if (*l == '[') {
            char *e = strchr(l, ']');
            if (!e) {
                snprintf(err, errlen, "line %d: unterminated table header", lineno);
                return -1;
            }
            *e = 0;
            char *name = l + 1;
            g = NULL, th = NULL, sec = SEC_NONE;
            char *dot = strchr(name, '.');
            if (dot) *dot = 0;
            for (s32 i = 0; i < MGAME_COUNT; i++)
                if (!strcmp(name, kManifestGameKeys[i])) g = &t->game[i], g->present = true;
            if (!g) continue;   // another table: skipped
            if (!dot) sec = SEC_GAME;
            else if (!strncmp(dot + 1, "theme.", 6)) sec = SEC_THEME, th = theme_get(g, dot + 7);
            else if (!strcmp(dot + 1, "fighter")) sec = SEC_FIGHTER;
            else if (!strcmp(dot + 1, "results")) sec = SEC_RESULTS;
            else if (!strcmp(dot + 1, "after")) sec = SEC_AFTER;
            continue;
        }
        char *eq = strchr(l, '=');
        if (!eq || !g || sec == SEC_NONE) continue;
        *eq = 0;
        char *key = trim(l), *val = trim(eq + 1);
        switch (sec) {
        case SEC_GAME:
            if (!strcmp(key, "default")) str_value(val, g->def, sizeof g->def, NULL);
            break;
        case SEC_THEME:
            if (!th) break;
            if (!strcmp(key, "seconds")) th->seconds = (f32)atof(val);
            else if (!strcmp(key, "loop") && *val == '[') th->loops = true;   // (a string: "UNVERIFIED ..." is not a loop)
            break;
        case SEC_FIGHTER:
            if (g->nfighter < RM_FIGHTERS) {
                snprintf(g->fighter[g->nfighter].fighter, RM_ID, "%s", key);
                if (str_value(val, g->fighter[g->nfighter].theme, RM_ID, NULL)) g->nfighter++;
            }
            break;
        case SEC_RESULTS:
            if (!strcmp(key, "id")) str_value(val, g->results, sizeof g->results, NULL);
            else if (!strcmp(key, "seconds")) g->results_seconds = (f32)atof(val);
            break;
        case SEC_AFTER:
            if (!strcmp(key, "loops_replace_results")) g->nreplace = str_array(val, g->replace);
            else if (!strcmp(key, "silent")) g->nsilent = str_array(val, g->silent);
            break;
        default: break;
        }
    }
    return 0;
}

int resmusic_load(ResMusic *t, char *err, size_t errlen)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/victory/themes.toml", sm_data_dir());
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "%s: can't open", path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = n > 0 ? malloc((size_t)n + 1) : NULL;
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        snprintf(err, errlen, "%s: can't read", path);
        return -1;
    }
    buf[n] = 0;
    fclose(f);
    int r = resmusic_parse(t, buf, err, errlen);
    free(buf);
    return r;
}

// --- the cue -------------------------------------------------------------------------------------------------------

static bool in_list(const char (*list)[RM_ID], s32 n, const char *id)
{
    for (s32 i = 0; i < n; i++)
        if (!strcmp(list[i], id)) return true;
    return false;
}

static const char *theme_of(const RmGame *g, const char *fighter)
{
    for (s32 i = 0; i < g->nfighter; i++)
        if (!strcmp(g->fighter[i].fighter, fighter)) return g->fighter[i].theme;
    return NULL;
}

bool resmusic_cue(const ResMusic *t, const Manifest *mf, s32 game, const char *fighter, ResCue *out)
{
    memset(out, 0, sizeof *out);
    out->game = game;
    if (!t || game < 0 || game >= MGAME_COUNT || !t->game[game].present) return false;
    const RmGame *g = &t->game[game];
    // the fighter's own entry; else its parent's (a form: Nana, Giga Bowser, Wario-Man); else the game's default
    const char *id = fighter ? fighter : "";
    const char *jingle = theme_of(g, id);
    char owner[RM_ID];
    snprintf(owner, sizeof owner, "%s", id);
    if (!jingle && mf) {
        s32 i = manifest_find(mf, id);
        if (i >= 0 && mf->f[i].forms_of[0]) {
            jingle = theme_of(g, mf->f[i].forms_of);
            if (jingle) snprintf(owner, sizeof owner, "%s", mf->f[i].forms_of);
        }
    }
    const bool is_default = !jingle && g->def[0];
    if (is_default) jingle = g->def;
    const bool silent = in_list(g->silent, g->nsilent, id) || in_list(g->silent, g->nsilent, owner);
    const bool replace = in_list(g->replace, g->nreplace, id) || in_list(g->replace, g->nreplace, owner);
    if (jingle && !silent) {
        snprintf(out->jingle, sizeof out->jingle, "%s", jingle);
        for (s32 i = 0; i < g->ntheme; i++)
            if (!strcmp(g->theme[i].id, jingle)) {
                out->jingle_seconds = g->theme[i].seconds;
                out->jingle_loops = g->theme[i].loops;
            }
    }
    if (replace && out->jingle[0]) out->jingle_loops = true;
    if (!out->jingle_loops && g->results[0]) {   // (a jingle that loops is the screen's music: no results theme after it)
        snprintf(out->results, sizeof out->results, "%s", g->results);
        out->results_seconds = g->results_seconds;
    }
    return out->jingle[0] || out->results[0];
}

bool resmusic_cue_of(const ResMusic *t, const FsState *st, const SessionContent *c, ResCue *out)
{
    memset(out, 0, sizeof *out);
    const s32 w = st->stats.winner;
    if (w < 0 || w >= SESSION_MAX_PLAYERS || !st->desc.slot[w].active || !party_contest(st)) return false;
    const MatchSlot *sl = &st->desc.slot[w];
    const Manifest *mf = c ? c->manifest : NULL;
    s32 f = sl->fighter;
    if (f < 0 && c) {   // (a slot without the manifest index: the roster's)
        s32 r = session_roster_find(c, sl->game, sl->kind);
        f = r >= 0 ? c->roster[r].fighter : -1;
    }
    const char *id = mf && f >= 0 && f < mf->count ? mf->f[f].id : "";
    return resmusic_cue(t, mf, sl->game, id, out);
}

RmPhase resmusic_phase_at(const ResCue *c, u32 elapsed)
{
    if (c->jingle[0]) {
        if (c->jingle_loops) return RM_JINGLE;
        if (elapsed < (u32)(c->jingle_seconds * 60.0F + 0.999F)) return RM_JINGLE;
    }
    return c->results[0] ? RM_RESULTS : RM_NONE;
}

u32 resmusic_start_tick(const FsState *st)
{
    const u32 seed = paper_seed(st->seed, st->match_count, st->stats.winner);
    return paper_land_tick(paper_anim_of(seed)) + 2u;
}

bool resmusic_enabled(void)
{
    static s32 on = -1;
    if (on < 0) {
        const char *e = getenv("SM_RES_MUSIC");
        on = !(e && e[0] == '0');
    }
    return on == 1;
}
