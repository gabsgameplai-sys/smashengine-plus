// themepack.c — see themepack.h.
#include "themepack.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const kPackEventNames[PK_EVENT_COUNT] = {
    "hit", "hit_small", "hit_medium", "hit_big", "hit_stun_small", "hit_stun_big", "swing_small", "swing_big", "jump", "dodge",
    "grabbed", "upsmash_high", "death", "respawn", "ko_cheer", "match_intro", "go", "stray", "menu_accept", "menu_back",
    "css_pick", "quickscope", "crowd_long",
};

typedef struct Ps {
    const char *p;
    s32 line;
    char *err;
    size_t errlen;
} Ps;

static int fail(Ps *s, const char *msg)
{
    if (s->err && s->errlen) snprintf(s->err, s->errlen, "line %d: %s", (int)s->line, msg);
    return -1;
}

static void skip_ws(Ps *s)
{
    while (*s->p == ' ' || *s->p == '\t' || *s->p == '\r') s->p++;
}

// After a value: the rest of the line is blank or a comment.
static bool end_of_line(Ps *s)
{
    skip_ws(s);
    if (*s->p == '#') while (*s->p && *s->p != '\n') s->p++;
    return *s->p == '\n' || !*s->p;
}

// A basic string ("..." with \" \\ \n \t escapes) into out.
static int parse_string(Ps *s, char *out, size_t n)
{
    if (*s->p != '"') return fail(s, "a string in quotes expected");
    s->p++;
    size_t k = 0;
    while (*s->p && *s->p != '"' && *s->p != '\n') {
        char c = *s->p++;
        if (c == '\\') {
            c = *s->p++;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c != '"' && c != '\\') return fail(s, "unknown escape in a string");
        }
        if (k + 1 >= n) return fail(s, "the string is too long");
        out[k++] = c;
    }
    if (*s->p != '"') return fail(s, "unterminated string");
    s->p++;
    out[k] = 0;
    return 0;
}

static bool path_ok(const char *v)
{
    if (!*v || v[0] == '/' || v[0] == '\\' || strchr(v, ':') || strchr(v, '\\')) return false;
    for (const char *q = v; *q; q++)
        if (q[0] == '.' && q[1] == '.' && (q == v || q[-1] == '/') && (q[2] == '/' || !q[2])) return false;
    return true;
}

static int parse_number(Ps *s, f64 *out)
{
    char *end = NULL;
    const f64 v = strtod(s->p, &end);
    if (end == s->p || !isfinite(v)) return fail(s, "a number expected");
    s->p = end;
    *out = v;
    return 0;
}

static u16 clip_index(ThemePack *p, const char *path)
{
    for (u32 i = 0; i < p->nclips; i++)
        if (!strcmp(p->clips[i], path)) return (u16)i;
    snprintf(p->clips[p->nclips], PACK_PATH_MAX, "%s", path);
    return (u16)p->nclips++;
}

enum { SEC_NONE, SEC_MUSIC, SEC_IMAGE, SEC_CUE };

int themepack_parse(ThemePack *p, const char *text, char *err, size_t errlen)
{
    memset(p, 0, sizeof *p);
    Ps s = { text, 1, err, errlen };
    int sec = SEC_NONE;
    PackCue *cur = NULL;
    bool cur_on = false, cur_files = false;
    for (;;) {
        skip_ws(&s);
        if (!*s.p) break;
        if (*s.p == '\n') { s.p++, s.line++; continue; }
        if (*s.p == '#') { while (*s.p && *s.p != '\n') s.p++; continue; }
        if (*s.p == '[') {
            const bool dbl = s.p[1] == '[';
            s.p += dbl ? 2 : 1;
            const char *a = s.p;
            while (*s.p && *s.p != ']' && *s.p != '\n') s.p++;
            char name[32];
            const size_t n = (size_t)(s.p - a);
            if (n == 0 || n >= sizeof name) return fail(&s, "unknown table");
            memcpy(name, a, n), name[n] = 0;
            while (n && (name[strlen(name) - 1] == ' ')) name[strlen(name) - 1] = 0;
            if (*s.p != ']' || (dbl && s.p[1] != ']')) return fail(&s, "malformed table header");
            s.p += dbl ? 2 : 1;
            if (!end_of_line(&s)) return fail(&s, "unexpected text after a table header");
            if (cur && (!cur_on || !cur_files)) {   // (the previous cue's end)
                s.line = cur->line;
                return fail(&s, !cur_on ? "a [[cue]] without `on`" : "a [[cue]] without `files`");
            }
            cur = NULL;
            if (!dbl && !strcmp(name, "music")) sec = SEC_MUSIC;
            else if (!dbl && !strcmp(name, "image")) sec = SEC_IMAGE;
            else if (dbl && !strcmp(name, "cue")) {
                if (p->ncues >= PACK_CUES_MAX) return fail(&s, "too many cues");
                cur = &p->cue[p->ncues++];
                cur->chance = 1.0F;
                cur->line = (u16)s.line;
                cur_on = cur_files = false;
                sec = SEC_CUE;
            } else return fail(&s, "unknown table (music, image, [[cue]])");
            continue;
        }
        // key = value
        const char *k0 = s.p;
        while (isalnum((unsigned char)*s.p) || *s.p == '_' || *s.p == '-') s.p++;
        char key[32];
        const size_t kn = (size_t)(s.p - k0);
        if (kn == 0 || kn >= sizeof key) return fail(&s, "a key expected");
        memcpy(key, k0, kn), key[kn] = 0;
        skip_ws(&s);
        if (*s.p != '=') return fail(&s, "`=` expected");
        s.p++;
        skip_ws(&s);
        if (sec == SEC_NONE) return fail(&s, "a key outside any table");
        if (sec == SEC_MUSIC || sec == SEC_IMAGE) {
            char *dst = NULL;
            if (sec == SEC_MUSIC && !strcmp(key, "cinematic")) dst = p->music_cinematic;
            else if (sec == SEC_MUSIC && !strcmp(key, "victory")) dst = p->music_victory;
            else if (sec == SEC_IMAGE && !strcmp(key, "hit_marker")) dst = p->hit_marker;
            else return fail(&s, sec == SEC_MUSIC ? "unknown key (cinematic, victory)" : "unknown key (hit_marker)");
            char v[PACK_PATH_MAX];
            if (parse_string(&s, v, sizeof v)) return -1;
            if (!path_ok(v)) return fail(&s, "a path relative to the pack's folder, without \"..\"");
            memcpy(dst, v, strlen(v) + 1);
        } else {
            if (!strcmp(key, "on")) {
                char v[32];
                if (parse_string(&s, v, sizeof v)) return -1;
                s32 ev = -1;
                for (s32 i = 0; i < PK_EVENT_COUNT; i++)
                    if (!strcmp(v, kPackEventNames[i])) ev = i;
                if (ev < 0) return fail(&s, "unknown event");
                cur->on = (u8)ev, cur_on = true;
            } else if (!strcmp(key, "files")) {
                if (*s.p != '[') return fail(&s, "an array of strings expected");
                s.p++;
                cur->nfiles = 0;
                for (;;) {   // (the array may span lines)
                    while (*s.p == ' ' || *s.p == '\t' || *s.p == '\r' || *s.p == '\n' || *s.p == ',' || *s.p == '#') {
                        if (*s.p == '#') while (*s.p && *s.p != '\n') s.p++;
                        else if (*s.p == '\n') s.line++, s.p++;
                        else s.p++;
                    }
                    if (*s.p == ']') { s.p++; break; }
                    char v[PACK_PATH_MAX];
                    if (parse_string(&s, v, sizeof v)) return -1;
                    if (!path_ok(v)) return fail(&s, "a path relative to the pack's folder, without \"..\"");
                    if (cur->nfiles >= PACK_FILES_MAX) return fail(&s, "too many files in a cue");
                    if (p->nclips >= PACK_CLIPS_MAX) { u32 i; for (i = 0; i < p->nclips && strcmp(p->clips[i], v); i++) {} if (i == p->nclips) return fail(&s, "too many clips in the pack"); }
                    cur->clip[cur->nfiles++] = clip_index(p, v);
                }
                if (!cur->nfiles) return fail(&s, "a cue without files");
                cur_files = true;
            } else if (!strcmp(key, "chance") || !strcmp(key, "gain_db") || !strcmp(key, "cooldown")) {
                f64 v;
                if (parse_number(&s, &v)) return -1;
                if (key[0] == 'c' && key[1] == 'h') {
                    if (v < 0.0 || v > 1.0) return fail(&s, "chance is 0 .. 1");
                    cur->chance = (f32)v;
                } else if (key[0] == 'g') {
                    if (v < -60.0 || v > 24.0) return fail(&s, "gain_db is -60 .. 24");
                    cur->gain_db = (f32)v;
                } else {
                    if (v < 0.0 || v > 600.0) return fail(&s, "cooldown is 0 .. 600 seconds");
                    cur->cooldown = (f32)v;
                }
            } else if (!strcmp(key, "replace")) {
                if (!strncmp(s.p, "true", 4)) cur->replace = true, s.p += 4;
                else if (!strncmp(s.p, "false", 5)) cur->replace = false, s.p += 5;
                else return fail(&s, "true or false expected");
            } else return fail(&s, "unknown key (on, files, chance, gain_db, replace, cooldown)");
        }
        if (!end_of_line(&s)) return fail(&s, "unexpected text after a value");
    }
    if (cur && (!cur_on || !cur_files)) {
        s.line = cur->line;
        return fail(&s, !cur_on ? "a [[cue]] without `on`" : "a [[cue]] without `files`");
    }
    return 0;
}

s32 themepack_next_cue(const ThemePack *p, PackEvent on, s32 from)
{
    for (s32 i = from < 0 ? 0 : from; i < (s32)p->ncues; i++)
        if (p->cue[i].on == on) return i;
    return -1;
}

bool themepack_has(const ThemePack *p, PackEvent on) { return themepack_next_cue(p, on, 0) >= 0; }

bool themepack_replaces(const ThemePack *p, PackEvent on)
{
    for (s32 i = themepack_next_cue(p, on, 0); i >= 0; i = themepack_next_cue(p, on, i + 1))
        if (p->cue[i].replace) return true;
    return false;
}
