// theme.c — see theme.h. Tool-side (file I/O), never sim code: what reaches the session is SessionTheme.
#include "theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#include "sm_cache.h"
#include "sm_filepack.h"
#include "sm_path.h"
#include "gamedata.h"
#include "skinlabel.h"

// --- the definition ------------------------------------------------------------------------------------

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

static int end_line(Parser *ps)
{
    skip_ws(ps);
    if (*ps->p == '#')
        while (*ps->p && *ps->p != '\n') ps->p++;
    if (*ps->p == '\n') {
        ps->p++;
        ps->line++;
        return 0;
    }
    if (!*ps->p) return 0;
    return fail(ps, "unexpected text at end of line");
}

static bool is_bare(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }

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

// A scalar value as text: a "string" (escapes: \" \\), or a bare number / true / false.
static int read_scalar(Parser *ps, char *out, size_t n, bool *quoted)
{
    skip_ws(ps);
    size_t k = 0;
    *quoted = *ps->p == '"';
    if (*quoted) {
        ps->p++;
        while (*ps->p && *ps->p != '"' && *ps->p != '\n') {
            char c = *ps->p++;
            if (c == '\\' && *ps->p && *ps->p != '\n') c = *ps->p++;
            if (k + 1 >= n) return fail(ps, "string too long");
            out[k++] = c;
        }
        if (*ps->p != '"') return fail(ps, "unterminated string");
        ps->p++;
    } else {
        while (is_bare(*ps->p) || *ps->p == '.' || *ps->p == '+') {
            if (k + 1 >= n) return fail(ps, "value too long");
            out[k++] = *ps->p++;
        }
        if (!k) return fail(ps, "expected a value");
    }
    out[k] = 0;
    return 0;
}

// ["a", "b"] on one line.
static int read_list(Parser *ps, char out[][THEME_PATH_MAX], s32 max, s32 *count)
{
    skip_ws(ps);
    if (*ps->p != '[') return fail(ps, "expected a list [\"...\", ...]");
    ps->p++;
    *count = 0;
    for (;;) {
        skip_ws(ps);
        if (*ps->p == ']') {
            ps->p++;
            return 0;
        }
        if (*count >= max) return fail(ps, "too many entries in the list");
        bool q;
        if (read_scalar(ps, out[*count], THEME_PATH_MAX, &q)) return -1;
        if (!q) return fail(ps, "list entries are strings");
        (*count)++;
        skip_ws(ps);
        if (*ps->p == ',') ps->p++;
        else if (*ps->p != ']') return fail(ps, "expected ',' or ']'");
    }
}

// A file the definition names: its index (added once), or -1 with err for a path that leaves the folder.
static bool is_bare(char c);

// "song:<id>": a song of the content folder's library (songs.toml).
static bool song_ref(const char *path)
{
    if (strncmp(path, "song:", 5) || !path[5]) return false;
    for (const char *p = path + 5; *p; p++)
        if (!is_bare(*p)) return false;
    return strlen(path) < 48;
}

bool theme_game_ref(const char *path, s32 *game, char *song, size_t n)
{
    if (strncmp(path, "game:", 5)) return false;
    const char *g = path + 5, *c = strchr(g, ':');
    if (!c || !c[1] || strlen(path) >= 64) return false;
    s32 at = -1;
    for (s32 i = 0; i < MGAME_COUNT; i++)
        if (strlen(kManifestGameKeys[i]) == (size_t)(c - g) && !strncmp(g, kManifestGameKeys[i], (size_t)(c - g))) at = i;
    if (at < 0) return false;
    for (const char *p = c + 1; *p; p++)
        if (!is_bare(*p)) return false;
    if (game) *game = at;
    if (song && n) snprintf(song, n, "%s", c + 1);
    return true;
}

static s32 add_file(ThemeDef *d, Parser *ps, const char *path)
{
    if (!song_ref(path) && !theme_game_ref(path, NULL, NULL, 0) && (!path[0] || path[0] == '/' || path[0] == '\\' || strstr(path, "..") || strchr(path, ':'))) {
        fail(ps, "a file must be a relative path inside the theme's folder");
        return -1;
    }
    for (s32 i = 0; i < d->nfiles; i++)
        if (!strcmp(d->files[i], path)) return i;
    if (d->nfiles >= THEME_MAX_FILES) {
        fail(ps, "too many files (64 at most)");
        return -1;
    }
    snprintf(d->files[d->nfiles], THEME_PATH_MAX, "%s", path);
    return d->nfiles++;
}

static bool has_ext(const char *p, const char *const *exts)
{
    const char *dot = strrchr(p, '.');
    if (!dot) return false;
    for (; *exts; exts++) {
        const char *a = dot + 1, *b = *exts;
        while (*a && *b && ((*a | 32) == *b)) a++, b++;
        if (!*a && !*b) return true;
    }
    return false;
}

static const char *const kAudioExt[] = { "wav", "ogg", "mp3", "opus", NULL };
static const char *const kImageExt[] = { "png", "jpg", "jpeg", NULL };
static const char *const kVideoExt[] = { "mp4", "m4v", "mov", "webm", "mkv", NULL };

ThemeFileKind theme_file_kind(const char *path)
{
    if (!strncmp(path, "song:", 5)) {   // a library song (audio only), or its art ("song:<id>:art")
        const char *c = strchr(path + 5, ':');
        return c && !strcmp(c, ":art") ? THEME_FILE_IMAGE : THEME_FILE_AUDIO;
    }
    if (theme_game_ref(path, NULL, NULL, 0)) return THEME_FILE_AUDIO;   // a game's own track (from that game's files)
    return has_ext(path, kAudioExt) ? THEME_FILE_AUDIO : has_ext(path, kImageExt) ? THEME_FILE_IMAGE
         : has_ext(path, kVideoExt) ? THEME_FILE_VIDEO : THEME_FILE_OTHER;
}

static int audio_file(ThemeDef *d, Parser *ps, const char *path, s32 *out)
{
    if (!has_ext(path, kAudioExt) && !song_ref(path)) return fail(ps, "an audio file is .wav, .ogg, .opus or .mp3 (or \"song:<id>\")");
    *out = add_file(d, ps, path);
    return *out < 0 ? -1 : 0;
}

// Music and clips: audio, or a video (its sound).
static int media_file(ThemeDef *d, Parser *ps, const char *path, s32 *out)
{
    if (!has_ext(path, kAudioExt) && !has_ext(path, kVideoExt) && !song_ref(path) && !theme_game_ref(path, NULL, NULL, 0))
        return fail(ps, "a sound is .wav, .ogg, .opus or .mp3, or a video (.mp4, .m4v, .mov, .webm, .mkv), or a library song (\"song:<id>\"), "
                        "or a game's own track (\"game:<game>:<track>\")");
    *out = add_file(d, ps, path);
    return *out < 0 ? -1 : 0;
}

bool theme_fallback(const ThemeDef *d, s32 video, s32 *still, s32 *audio)
{
    *still = *audio = -1;
    for (s32 i = 0; d && i < d->nfallbacks; i++)
        if (d->fallbacks[i].video == video) {
            *still = d->fallbacks[i].still;
            *audio = d->fallbacks[i].audio;
            return true;
        }
    return false;
}

static bool sound_key_ok(const char *k)
{
    static const char *const kCat[] = { "hit", "voice", "step", "sfx", "all" };
    for (size_t i = 0; i < SM_ARRAY_COUNT(kCat); i++)
        if (!strcmp(k, kCat[i])) return true;
    const char *c = strchr(k, ':');
    if (!c || !c[1]) return false;
    bool game = false;
    for (s32 g = 0; g < MGAME_COUNT; g++) game |= strlen(kManifestGameKeys[g]) == (size_t)(c - k) && !strncmp(k, kManifestGameKeys[g], (size_t)(c - k));
    char *end;
    (void)strtoul(c + 1, &end, 0);
    return game && !*end;
}

enum { SEC_TOP, SEC_FEATURED, SEC_SOUNDS, SEC_FALLBACKS, SEC_COSTUME, SEC_PROPS, SEC_SONG, SEC_STAGEMOD, SEC_CREDIT, SEC_CHAOS };

// A key that no longer means anything (2026-12-22, FRONTEND §3.12 "The music pool"; since 2026-12-23 "Music (2026-12-23)": a match
// plays the stage's game music, at night maybe the night playlist, the same under every theme, the weird themes' set stages apart):
// its value is read (a list or a scalar) and dropped, with a note.
static int ignore_key(Parser *ps, const char *key)
{
    char list[THEME_MAX_META][THEME_PATH_MAX];
    s32 n;
    bool q;
    skip_ws(ps);
    if (*ps->p == '[' ? read_list(ps, list, THEME_MAX_META, &n) : read_scalar(ps, list[0], THEME_PATH_MAX, &q)) return -1;
    fprintf(stderr, "theme: line %d: `%s` is read and ignored (a match plays the stage's game music, at night maybe the night playlist: playlist.toml)\n", ps->line, key);
    return 0;
}

// A stage key: "<game>:<stage>" with a known game.
static bool stage_key_ok(const char *val)
{
    const char *c = strchr(val, ':');
    bool game = false;
    for (s32 g = 0; c && g < MGAME_COUNT; g++)
        game |= strlen(kManifestGameKeys[g]) == (size_t)(c - val) && !strncmp(val, kManifestGameKeys[g], (size_t)(c - val));
    return game && c[1] && strlen(val) < 48;
}

const ThemeSong *theme_song(const ThemeDef *d, s32 file)
{
    for (s32 i = 0; d && file >= 0 && i < d->nsongs; i++)
        if (d->songs[i].file == file) return &d->songs[i];
    return NULL;
}

// `start = <seconds>`: a plain number, at least 0 and under a day.
static int read_start(Parser *ps, f32 *out)
{
    char val[32];
    bool q;
    if (read_scalar(ps, val, sizeof val, &q)) return -1;
    char *end = NULL;
    double v = q ? -1.0 : strtod(val, &end);
    if (q || !end || *end || end == val || !(v >= 0.0 && v < 86400.0)) return fail(ps, "start is seconds into the file (a number, e.g. 42.5)");
    *out = (f32)v;
    return 0;
}

// A song's `start` or `end` (seconds into the file); the two checked against each other on the later one's line (an end
// past the file's own end is the writer's check, smsong parse: the text alone doesn't know the file's length).
static int read_song_time(Parser *ps, bool is_end, bool *has_start, f32 *start, bool *has_end, f32 *end, u16 *end_line_out)
{
    if (!is_end) {
        if (read_start(ps, start)) return -1;
        *has_start = true;
    } else {
        char val[32];
        bool q;
        if (read_scalar(ps, val, sizeof val, &q)) return -1;
        char *e = NULL;
        double v = q ? -1.0 : strtod(val, &e);
        if (q || !e || *e || e == val || !(v > 0.0 && v < 86400.0)) return fail(ps, "end is seconds into the file where it stops (a number, e.g. 182.5)");
        *end = (f32)v;
        *has_end = true;
        *end_line_out = (u16)(ps->line < 65535 ? ps->line : 65535);
    }
    if (*has_start && *has_end && !(*end > *start)) return fail(ps, "a song's end comes after its start");
    return 0;
}

// songs.toml's music-pool keys of before 2026-12-23 (`weight = 1.5`, 0 .. 65.535; `day` / `night = true|false`): their values
// checked and nothing kept (a match's music is the game's and the night playlist's since: FRONTEND §3.12 "Music (2026-12-23)").
static int check_pool_key(Parser *ps, const char *key)
{
    const bool wk = !strcmp(key, "weight"), dk = !strcmp(key, "day");
    char val[32];
    bool q;
    if (read_scalar(ps, val, sizeof val, &q)) return -1;
    if (wk) {
        char *e = NULL;
        double v = q ? -1.0 : strtod(val, &e);
        if (q || !e || *e || e == val || !(v >= 0.0 && v <= 65.535)) return fail(ps, "weight is a number from 0 to 65.535 (read and ignored)");
        return 0;
    }
    if (q || (strcmp(val, "true") && strcmp(val, "false"))) return fail(ps, dk ? "day = true or false (read and ignored)" : "night = true or false (read and ignored)");
    return 0;
}

// A plain number in [lo, hi].
static int read_num(Parser *ps, f32 lo, f32 hi, f32 *out, const char *msg)
{
    char val[32];
    bool q;
    if (read_scalar(ps, val, sizeof val, &q)) return -1;
    char *end = NULL;
    double v = q ? -1.0 : strtod(val, &end);
    if (q || !end || *end || end == val || !(v >= (double)lo && v <= (double)hi)) return fail(ps, msg);
    *out = (f32)v;
    return 0;
}

// "#rrggbb" into rgb.
static bool parse_rgb(const char *v, u8 rgb[3])
{
    if (strlen(v) != 7 || v[0] != '#') return false;
    for (s32 i = 0; i < 3; i++) {
        u32 x = 0;
        for (s32 k = 0; k < 2; k++) {
            const char ch = v[1 + 2 * i + k];
            const s32 d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
            if (d < 0) return false;
            x = x * 16u + (u32)d;
        }
        rgb[i] = (u8)x;
    }
    return true;
}

// One key of a weird theme's [stage_mod] (app/stagemod.h).
static int stage_mod_kv(ThemeStageMod *m, Parser *ps, const char *key)
{
    if (!strcmp(key, "tint_amount")) return read_num(ps, 0.0F, 1.0F, &m->tint_amount, "tint_amount is 0 to 1");
    if (!strcmp(key, "light")) return read_num(ps, 0.0F, 1.5F, &m->light, "light is 0 to 1.5 (1: as it is)");
    if (!strcmp(key, "vignette")) return read_num(ps, 0.0F, 1.0F, &m->vignette, "vignette is 0 to 1");
    if (!strcmp(key, "glass")) return read_num(ps, 0.0F, 1.0F, &m->glass, "glass is 0 to 1");
    if (!strcmp(key, "sfx_pitch")) return read_num(ps, 0.5F, 2.0F, &m->sfx_pitch, "sfx_pitch is 0.5 to 2 (1: as it is)");
    if (!strcmp(key, "rim")) {
        char rv[THEME_PATH_MAX];
        bool rq;
        if (read_scalar(ps, rv, sizeof rv, &rq)) return -1;
        if (!rq || !parse_rgb(rv, m->rim)) return fail(ps, "rim = \"#rrggbb\"");
        m->has_rim = true;
        return 0;
    }
    if (!strcmp(key, "silhouette")) {
        char sv[THEME_PATH_MAX];
        bool sq;
        if (read_scalar(ps, sv, sizeof sv, &sq)) return -1;
        if (sq || (strcmp(sv, "true") && strcmp(sv, "false"))) return fail(ps, "silhouette = true or false");
        m->silhouette = !strcmp(sv, "true");
        return 0;
    }
    if (!strcmp(key, "hide")) {
        char list[4][THEME_PATH_MAX];
        s32 n;
        if (read_list(ps, list, 4, &n)) return -1;
        for (s32 i = 0; i < n; i++) {
            if (!strcmp(list[i], "stage")) m->hide |= THEME_HIDE_STAGE;
            else return fail(ps, "hide: \"stage\" (the stage and its background)");
        }
        return 0;
    }
    char val[THEME_PATH_MAX];
    bool q;
    if (read_scalar(ps, val, sizeof val, &q)) return -1;
    if (!strcmp(key, "tint")) {
        if (!q || !parse_rgb(val, m->tint)) return fail(ps, "tint = \"#rrggbb\"");
        return 0;
    }
    return fail(ps, "unknown key in [stage_mod] (tint, tint_amount, light, vignette, hide, silhouette, glass, rim, sfx_pitch)");
}

// One key of a [[song]] block.
static int song_kv(ThemeDef *d, ThemeSong *sg, Parser *ps, const char *key)
{
    char val[THEME_PATH_MAX];
    bool q;
    if (!strcmp(key, "start") || !strcmp(key, "end"))
        return read_song_time(ps, key[0] == 'e', &sg->has_start, &sg->start, &sg->has_end, &sg->end, &sg->end_line);
    // where a song plays and its share there are songs.toml's alone (the same under every theme)
    if (!strcmp(key, "stages") || !strcmp(key, "weight") || !strcmp(key, "day") || !strcmp(key, "night")) return ignore_key(ps, key);
    if (read_scalar(ps, val, sizeof val, &q)) return -1;
    if (!q) return fail(ps, "expected a string");
    if (!strcmp(key, "file")) {
        if (sg->file >= 0) return fail(ps, "[[song]] has a file already");
        s32 f;
        if (media_file(d, ps, val, &f)) return -1;
        for (s32 i = 0; i < d->nsongs; i++)
            if (d->songs[i].file == f) return fail(ps, "that file has a [[song]] already");
        sg->file = f;
    } else if (!strcmp(key, "title")) {
        snprintf(sg->title, sizeof sg->title, "%s", val);
    } else if (!strcmp(key, "artist")) {
        snprintf(sg->artist, sizeof sg->artist, "%s", val);
    } else if (!strcmp(key, "art")) {
        if (!has_ext(val, kImageExt)) return fail(ps, "art is a .png or .jpg");
        if ((sg->art = add_file(d, ps, val)) < 0) return -1;
    } else {
        return fail(ps, "unknown key in [[song]] (file, title, artist, art, stages, start, end, weight, day, night)");
    }
    return 0;
}

// A costume tag: a group ("skin"), "group.*" or "group.part", lower case (the taxonomy itself is checked where the
// rule is used: an unknown label there is skipped with a log line).
static bool costume_tag_ok(const char *t)
{
    if (!t[0] || strlen(t) >= 24) return false;
    s32 dots = 0;
    for (const char *p = t; *p; p++) {
        if (*p == '.') dots++;
        else if (*p == '*') {
            if (p[1] || p == t || p[-1] != '.') return false;
        } else if (!((*p >= 'a' && *p <= 'z') || *p == '_')) {
            return false;
        }
    }
    return dots <= 1 && t[strlen(t) - 1] != '.';
}

static int costume_tags(Parser *ps, char out[][24], s32 *n)
{
    char list[THEME_COSTUME_TAGS][THEME_PATH_MAX];
    if (read_list(ps, list, THEME_COSTUME_TAGS, n)) return -1;
    for (s32 i = 0; i < *n; i++) {
        if (!costume_tag_ok(list[i])) return fail(ps, "a costume tag is a group (\"skin\"), \"group.*\" or \"group.part\"");
        snprintf(out[i], 24, "%s", list[i]);
    }
    return 0;
}

// One key of a [[costume]] rule.
static int costume_kv(ThemeCostume *c, Parser *ps, const char *key)
{
    char val[THEME_PATH_MAX];
    bool q;
    if (!strcmp(key, "targets")) return costume_tags(ps, c->targets, &c->ntargets);
    if (!strcmp(key, "exclude")) return costume_tags(ps, c->exclude, &c->nexclude);
    if (read_scalar(ps, val, sizeof val, &q)) return -1;
    if (!strcmp(key, "color")) {
        f32 lab[3];
        if (!q || !sk_parse_hex(val, lab)) return fail(ps, "color = \"#rrggbb\"");
        snprintf(c->color, sizeof c->color, "%s", val);
    } else if (!strcmp(key, "mode")) {
        if (!q || sk_mode_parse(val) < 0) return fail(ps, "mode = \"natural\", \"bold\" or \"force\"");
        snprintf(c->mode, sizeof c->mode, "%s", val);
    } else if (!strcmp(key, "keep_shading")) {
        if (q || (strcmp(val, "true") && strcmp(val, "false"))) return fail(ps, "keep_shading = true or false");
        c->keep_shading = !strcmp(val, "true");
    } else {
        return fail(ps, "unknown key in [[costume]] (targets, color, mode, keep_shading, exclude)");
    }
    return 0;
}

int theme_parse(ThemeDef *d, const char *text, char *err, size_t errlen)
{
    memset(d, 0, sizeof *d);
    d->menu = d->menu_alt = d->bg_file = d->random_art = d->menu_track_game = -1;
    d->group = THEME_GROUP_USER, d->order = 500;
    d->menu_alt_chance = -1.0F;   // (not given: half and half)
    Parser ps = { text, 1, err, errlen };
    s32 sec = SEC_TOP;
    while (*ps.p) {
        skip_ws(&ps);
        if (*ps.p == '#' || *ps.p == '\n' || *ps.p == '\r' || !*ps.p) {
            if (end_line(&ps)) return -1;
            continue;
        }
        if (*ps.p == '[') {
            bool arr = ps.p[1] == '[';
            ps.p += arr ? 2 : 1;
            char name[32];
            if (read_key(&ps, name, sizeof name)) return -1;
            if (*ps.p++ != ']' || (arr && *ps.p++ != ']')) return fail(&ps, "expected ']'");
            if (arr && !strcmp(name, "featured")) {
                if (d->nfeatured >= THEME_MAX_FEATURED) return fail(&ps, "too many [[featured]] stages (8 at most)");
                d->nfeatured++;
                sec = SEC_FEATURED;
            } else if (arr && !strcmp(name, "song")) {
                if (d->nsongs >= THEME_MAX_SONGS) return fail(&ps, "too many [[song]] blocks (32 at most)");
                ThemeSong *sg = &d->songs[d->nsongs++];
                memset(sg, 0, sizeof *sg);
                sg->file = sg->art = -1;
                sec = SEC_SONG;
            } else if (arr && !strcmp(name, "props")) {
                if (d->nprops >= THEME_MAX_PROPS) return fail(&ps, "too many [[props]] (8 at most)");
                d->nprops++;
                sec = SEC_PROPS;
            } else if (arr && !strcmp(name, "credit")) {   // an attribution card (credits.h)
                if (d->ncredit >= CREDIT_DECL_MAX) return fail(&ps, "too many [[credit]] blocks (12 at most)");
                d->ncredit++;
                sec = SEC_CREDIT;
            } else if (!arr && !strcmp(name, "sounds")) {
                sec = SEC_SOUNDS;
            } else if (!arr && !strcmp(name, "fallbacks")) {
                sec = SEC_FALLBACKS;
            } else if (!arr && !strcmp(name, "stage_mod")) {
                if (d->stage_mod.on) return fail(&ps, "[stage_mod] twice");
                d->stage_mod.on = true;
                d->stage_mod.light = 1.0F;
                sec = SEC_STAGEMOD;
            } else if (!arr && !strcmp(name, "chaos")) {   // the match's hectic look (app/mlgchaos.h)
                if (d->chaos.on) return fail(&ps, "[chaos] twice");
                d->chaos.on = true;
                d->chaos.shake = d->chaos.hue = d->chaos.blasts = 1.0F;
                sec = SEC_CHAOS;
            } else if (!strcmp(name, "costume")) {   // [[costume]] (or one [costume])
                if (d->ncostume >= THEME_MAX_COSTUME) return fail(&ps, "too many [[costume]] rules (8 at most)");
                ThemeCostume *c = &d->costume[d->ncostume++];
                memset(c, 0, sizeof *c);
                c->keep_shading = true;
                snprintf(c->mode, sizeof c->mode, "natural");
                sec = SEC_COSTUME;
            } else {
                return fail(&ps, "unknown table (featured, song, credit, sounds, fallbacks, costume, props, stage_mod, chaos)");
            }
            if (end_line(&ps)) return -1;
            continue;
        }
        char key[THEME_PATH_MAX];
        if (read_key(&ps, key, sizeof key)) return -1;
        skip_ws(&ps);
        if (*ps.p++ != '=') return fail(&ps, "expected '='");
        skip_ws(&ps);
        char val[THEME_PATH_MAX];
        bool q = false;
        if (sec == SEC_TOP) {
            if (!strcmp(key, "victory")) {   // the victory-song pool, removed (2026-11): read and ignored, so older themes still load
                char list[8][THEME_PATH_MAX];
                s32 n;
                if (read_list(&ps, list, 8, &n)) return -1;
            } else if (!strcmp(key, "games")) {   // the games a room on this theme loads (the host's pick: themes_first in the app)
                char list[8][THEME_PATH_MAX];
                s32 n;
                if (read_list(&ps, list, 8, &n)) return -1;
                d->games = 0;
                for (s32 i = 0; i < n; i++) {
                    const u32 b = gamedata_parse_games(list[i]);
                    if (!b) return fail(&ps, "games: ssb64, melee, brawl, sm4sh, ultimate");
                    d->games |= b;
                }
            } else if (!strcmp(key, "requires")) {   // the games a room must have to offer it (session_content_attach_themes)
                char list[8][THEME_PATH_MAX];
                s32 n;
                if (read_list(&ps, list, 8, &n)) return -1;
                d->requires = 0;
                for (s32 i = 0; i < n; i++) {
                    const u32 b = gamedata_parse_games(list[i]);
                    if (!b) return fail(&ps, "requires: ssb64, melee, brawl, sm4sh, ultimate");
                    d->requires |= b;
                }
            } else if (!strcmp(key, "night_only")) {   // a weird theme: offered at night only (session_theme_offered)
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (q || (strcmp(val, "true") && strcmp(val, "false"))) return fail(&ps, "night_only = true or false");
                d->night_only = !strcmp(val, "true");
            } else if (!strcmp(key, "unlisted")) {   // in no list (theme_lib_set)
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (q || (strcmp(val, "true") && strcmp(val, "false"))) return fail(&ps, "unlisted = true or false");
                d->unlisted = !strcmp(val, "true");
            } else if (!strcmp(key, "group")) {   // the lists' group (theme_lib_set's order)
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (!q || (strcmp(val, "default") && strcmp(val, "weird") && strcmp(val, "special")))
                    return fail(&ps, "group = \"default\", \"weird\" or \"special\"");
                d->group = !strcmp(val, "default") ? THEME_GROUP_DEFAULT : !strcmp(val, "weird") ? THEME_GROUP_WEIRD : THEME_GROUP_SPECIAL;
            } else if (!strcmp(key, "order")) {   // the place in the group
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                char *end = NULL;
                const long o = q ? -1 : strtol(val, &end, 10);
                if (q || !end || *end || end == val || o < 0 || o > 999) return fail(&ps, "order = 0..999");
                d->order = (s16)o;
            } else if (!strcmp(key, "css_disco")) {   // the select screen's disco box (local presentation)
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (q || (strcmp(val, "true") && strcmp(val, "false"))) return fail(&ps, "css_disco = true or false");
                d->css_disco = !strcmp(val, "true");
            } else if (!strcmp(key, "placeholder")) {   // planned, not made yet
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (q || (strcmp(val, "true") && strcmp(val, "false"))) return fail(&ps, "placeholder = true or false");
                d->placeholder = !strcmp(val, "true");
            } else if (!strcmp(key, "game_mode")) {   // a special mode's own flow (the Rhythm Game's song select)
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (!q || (strcmp(val, "rhythm") && strcmp(val, "half_n_half") && strcmp(val, "subspace"))) return fail(&ps, "game_mode = \"rhythm\", \"half_n_half\" or \"subspace\"");
                if (!strcmp(val, "rhythm")) d->rhythm = true;
                else if (!strcmp(val, "subspace")) d->mode = THEME_MODE_PVE;
                else d->mode = THEME_MODE_HALF;
            } else if (!strcmp(key, "wide")) {   // the wide rule (research/ui/weeb_wide.md): a factor 1.01 .. 2.5
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                char *end = NULL;
                const double v = q ? 0.0 : strtod(val, &end);
                if (q || !end || *end || end == val || v < 1.01 || v > 2.5) return fail(&ps, "wide = 1.01 .. 2.5 (the stretch on x and z)");
                d->wide = (u8)(v * 100.0 + 0.5);
            } else if (!strcmp(key, "victory_bpm")) {   // the victory screen's song's tempo (the dance's loop: app/weeb_victor.h)
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                char *end = NULL;
                const double v = q ? 0.0 : strtod(val, &end);
                if (q || !end || *end || end == val || v < 40.0 || v > 240.0) return fail(&ps, "victory_bpm = 40 .. 240");
                d->victory_bpm = (f32)v;
            } else if (!strcmp(key, "victory_beat")) {   // the song's first beat, seconds into it
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                char *end = NULL;
                const double v = q ? 0.0 : strtod(val, &end);
                if (q || !end || *end || end == val || v < 0.0 || v > 10.0) return fail(&ps, "victory_beat = 0 .. 10 (seconds)");
                d->victory_beat = (f32)v;
            } else if (!strcmp(key, "victory_pass")) {   // beats a forward pass of the dance takes
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                char *end = NULL;
                const double v = q ? 0.0 : strtod(val, &end);
                if (q || !end || *end || end == val || v < 0.25 || v > 4.0) return fail(&ps, "victory_pass = 0.25 .. 4 (beats)");
                d->victory_pass = (f32)v;
            } else if (!strcmp(key, "description")) {
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (!q || strlen(val) >= sizeof d->description) return fail(&ps, "description = \"...\" (up to 95 bytes)");
                snprintf(d->description, sizeof d->description, "%s", val);
            } else if (!strcmp(key, "stage")) {   // a weird theme's set stage (party_weird_stage): first in d->set
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (!q || !stage_key_ok(val)) return fail(&ps, "stage = \"<game>:<stage>\" (ssb64, melee, brawl, sm4sh, ultimate)");
                if (d->nset && d->set[0][0]) return fail(&ps, "stage twice");
                if (!d->nset) d->nset = 1;
                snprintf(d->set[0], sizeof d->set[0], "%s", val);
            } else if (!strcmp(key, "stage_alt")) {   // its alternatives, in order, after it
                char list[THEME_MAX_SET][THEME_PATH_MAX];
                s32 n;
                if (d->nset > 1) return fail(&ps, "stage_alt twice");
                if (read_list(&ps, list, THEME_MAX_SET - 1, &n)) return -1;
                if (!d->nset) d->nset = 1;   // (the set stage's slot, filled by `stage`)
                for (s32 i = 0; i < n; i++) {
                    if (!stage_key_ok(list[i])) return fail(&ps, "a stage is \"<game>:<stage>\" (ssb64, melee, brawl, sm4sh, ultimate)");
                    snprintf(d->set[d->nset++], sizeof d->set[0], "%s", list[i]);
                }
            } else if (!strcmp(key, "music")) {   // the set stage's tracks (party_weird_track)
                char list[THEME_SET_TRACKS][THEME_PATH_MAX];
                s32 n;
                if (d->nmusic) return fail(&ps, "music twice");
                if (read_list(&ps, list, THEME_SET_TRACKS, &n)) return -1;
                for (s32 i = 0; i < n; i++) {
                    if (!strcmp(list[i], "menu")) d->music[d->nmusic++] = THEME_MUSIC_MENU;   // the menu's own song goes on into the match
                    else if (media_file(d, &ps, list[i], &d->music[d->nmusic++])) return -1;
                }
            } else if (!strcmp(key, "menu_alt_chance")) {
                if (read_num(&ps, 0.0F, 1.0F, &d->menu_alt_chance, "menu_alt_chance is 0 to 1")) return -1;
            } else if (!strcmp(key, "songs")) {   // (until 2026-12-22: the songs the theme offered on their stages)
                if (ignore_key(&ps, key)) return -1;
            } else {
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (!q) return fail(&ps, "expected a string");
                if (!strcmp(key, "name")) snprintf(d->name, sizeof d->name, "%s", val);
                else if (!strcmp(key, "menu_music")) {
                    if (!strcmp(val, "shell")) d->menu_shell = true;   // the shell's own song goes on into the room (no file)
                    else if (media_file(d, &ps, val, &d->menu)) return -1;
                } else if (!strcmp(key, "menu_alt")) {   // the menu's second song (menu_alt_chance of the visits)
                    if (media_file(d, &ps, val, &d->menu_alt)) return -1;
                } else if (!strcmp(key, "menu_track")) {   // a game's own track on the menus (app/audio.c menu_track)
                    const char *c = strchr(val, ':');
                    s32 game = -1;
                    for (s32 g = 0; c && g < MGAME_COUNT; g++)
                        if (strlen(kManifestGameKeys[g]) == (size_t)(c - val) && !strncmp(val, kManifestGameKeys[g], (size_t)(c - val))) game = g;
                    bool ok = game >= 0 && c[1] && strlen(c + 1) < sizeof d->menu_track;
                    for (const char *k = c ? c + 1 : ""; ok && *k; k++)
                        ok = (*k >= 'a' && *k <= 'z') || (*k >= 'A' && *k <= 'Z') || (*k >= '0' && *k <= '9') || *k == '_';
                    if (!ok) return fail(&ps, "menu_track = \"<game>:<track id>\" (ssb64, melee, brawl, sm4sh, ultimate; the id letters, digits and _)");
                    d->menu_track_game = game;
                    snprintf(d->menu_track, sizeof d->menu_track, "%s", c + 1);
                } else if (!strcmp(key, "background")) {
                    snprintf(d->background, sizeof d->background, "%s", val);
                    d->bg = THEME_BG_DEFAULT;
                    if (has_ext(val, kImageExt) || has_ext(val, kVideoExt)) {   // (an image or a video: the player tells)
                        d->bg = THEME_BG_IMAGE;
                        if ((d->bg_file = add_file(d, &ps, val)) < 0) return -1;
                    } else {
                        bool known = false;
                        // "<preset>@<look>": a game backdrop and a data/css/bg preset that colours the screens over it and the
                        // backdrop itself (a night variant; local presentation: the id stays the backdrop's)
                        const char *at = strchr(val, '@');
                        const size_t base = at ? (size_t)(at - val) : strlen(val);
                        if (at) {
                            bool ok = at[1] && strlen(at + 1) < 48;
                            for (const char *k = at + 1; ok && *k; k++)
                                ok = (*k >= 'a' && *k <= 'z') || (*k >= 'A' && *k <= 'Z') || (*k >= '0' && *k <= '9') || *k == '_' || *k == '-';
                            if (!ok) return fail(&ps, "background: \"<preset>@<look>\" names a data/css/bg preset in letters, digits, _ and -");
                        }
                        for (u8 b = 0; b < THEME_BG_COUNT; b++)
                            if (b != THEME_BG_IMAGE && strlen(kThemeBgNames[b]) == base && !strncmp(val, kThemeBgNames[b], base)) d->bg = b, known = true;
                        if (!known) return fail(&ps, "background: a preset (default, rainbow, night, sunset, grid, flag, melee_menu, brawl_css, brawl_subspace, ssb64_css, sm4sh_flame, sm4sh_css, sm4sh_sky, ultimate_flame, ultimate_css, ultimate_smash, trophy_rain:melee / brawl / sm4sh, roster_spin:ssb64, mlg, dmca), a .png/.jpg or a video");
                    }
                } else if (!strcmp(key, "cell_window")) {   // a game backdrop shown through the select screen's cells (local presentation: nothing synced)
                    bool known = false;
                    for (u8 b = 0; b < THEME_BG_COUNT; b++)
                        if (b != THEME_BG_IMAGE && !strcmp(val, kThemeBgNames[b])) known = true;
                    if (!known || strlen(val) >= sizeof d->cell_window)
                        return fail(&ps, "cell_window: a game backdrop's name as `background` takes (ultimate_flame, sm4sh_flame, brawl_css, ...), without a look");
                    snprintf(d->cell_window, sizeof d->cell_window, "%s", val);
                } else if (!strcmp(key, "character_select")) {   // the select screen's layout (csslattice.h "The poster layout")
                    if (!strcmp(val, "default")) d->css_poster = 0;
                    else if (!strcmp(val, "ultimate_launch")) d->css_poster = 1;
                    else if (!strcmp(val, "train")) d->css_poster = 2;   // (csslattice.h "The train layout")
                    else if (!strcmp(val, "profile")) d->css_poster = 3;   // (ui/cssprofile.h)
                    else return fail(&ps, "character_select: default, ultimate_launch, train or profile");
                } else if (!strcmp(key, "train_scale")) {   // the train layout's figure sizes (local presentation: nothing synced)
                    if (!strcmp(val, "fit")) d->train_rel = false;
                    else if (!strcmp(val, "relative")) d->train_rel = true;
                    else return fail(&ps, "train_scale: fit or relative");
                } else if (!strcmp(key, "ko_cinematic")) {   // the final blow's cinematic (ui/mlgcine.h)
                    if (strcmp(val, "mlg")) return fail(&ps, "ko_cinematic: mlg");
                    d->cine = THEME_CINE_MLG;
                } else if (!strcmp(key, "victory_screen")) {   // the theme's own night victory screen (app/weeb_victor.h): local presentation
                    if (strcmp(val, "dance")) return fail(&ps, "victory_screen: dance");
                    d->victory_screen = THEME_VICTORY_DANCE;
                } else if (!strcmp(key, "victory_song")) {   // its song: a library song ("song:<id>"), not one of `files`
                    if (strncmp(val, "song:", 5) || !val[5] || strlen(val) >= sizeof d->victory_song) return fail(&ps, "victory_song: \"song:<id>\" (the song library)");
                    snprintf(d->victory_song, sizeof d->victory_song, "%s", val);
                } else if (!strcmp(key, "sound_pack")) {   // not one of `files`: local presentation, nothing the room agrees on
                    if (!val[0] || val[0] == '/' || strstr(val, "..") || strchr(val, '\\') || !strstr(val, ".toml"))
                        return fail(&ps, "sound_pack: a .toml in the theme's folder");
                    snprintf(d->sound_pack, sizeof d->sound_pack, "%s", val);
                } else if (!strcmp(key, "narrator")) {   // a voice folder under data_night/victory/voice (app/narrator.h): local presentation
                    if (!val[0] || strlen(val) >= sizeof d->narrator) return fail(&ps, "narrator: a voice's folder name");
                    for (const char *c = val; *c; c++)
                        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-'))
                            return fail(&ps, "narrator: letters, digits, _ and - only");
                    snprintf(d->narrator, sizeof d->narrator, "%s", val);
                } else if (!strcmp(key, "random_art")) {   // the character select's Random button (FRONTEND §3.13)
                    if (!has_ext(val, kImageExt) && !has_ext(val, kVideoExt))
                        return fail(&ps, "random_art: an image (.png, .jpg) or a video (.mp4, .m4v, .mov, .webm, .mkv)");
                    if ((d->random_art = add_file(d, &ps, val)) < 0) return -1;
                } else {
                    return fail(&ps, "unknown key (name, game_mode, wide, background, cell_window, css_disco, menu_music, menu_track, songs, random_art, character_select, train_scale, games, requires, night_only, unlisted, group, order, placeholder, description, stage, stage_alt, music, ko_cinematic, victory_screen, victory_song, victory_bpm, victory_beat, victory_pass, sound_pack, narrator)");
                }
            }
        } else if (sec == SEC_FEATURED) {
            ThemeFeatured *f = &d->featured[d->nfeatured - 1];
            if (!strcmp(key, "tracks")) {   // (until 2026-12-22: the featured stage's own tracks)
                if (ignore_key(&ps, key)) return -1;
            } else if (!strcmp(key, "stage")) {
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                const char *c = strchr(val, ':');
                bool game = false;
                for (s32 g = 0; c && g < MGAME_COUNT; g++)
                    game |= strlen(kManifestGameKeys[g]) == (size_t)(c - val) && !strncmp(val, kManifestGameKeys[g], (size_t)(c - val));
                if (!q || !game || !c[1]) return fail(&ps, "stage = \"<game>:<stage>\" (ssb64, melee, brawl, sm4sh, ultimate)");
                snprintf(f->stage, sizeof f->stage, "%s", val);
            } else {
                return fail(&ps, "unknown key in [[featured]] (stage, tracks)");
            }
        } else if (sec == SEC_FALLBACKS) {
            // "clip.mp4" = ["clip.png", "clip.ogg"]: a still and/or an audio file, in either order
            if (theme_file_kind(key) != THEME_FILE_VIDEO) return fail(&ps, "a [fallbacks] key is a video file");
            if (d->nfallbacks >= THEME_MAX_FALLBACKS) return fail(&ps, "too many fallbacks (16 at most)");
            char list[2][THEME_PATH_MAX];
            s32 n;
            if (read_list(&ps, list, 2, &n)) return -1;
            s32 vf = add_file(d, &ps, key);
            if (vf < 0) return -1;
            for (s32 i = 0; i < d->nfallbacks; i++)
                if (d->fallbacks[i].video == vf) return fail(&ps, "that video has fallbacks already");
            s32 still = -1, audio = -1;
            for (s32 i = 0; i < n; i++) {
                ThemeFileKind k = theme_file_kind(list[i]);
                if (k == THEME_FILE_IMAGE && still < 0) {
                    if ((still = add_file(d, &ps, list[i])) < 0) return -1;
                } else if (k == THEME_FILE_AUDIO && audio < 0) {
                    if ((audio = add_file(d, &ps, list[i])) < 0) return -1;
                } else {
                    return fail(&ps, "a fallback is one image (.png, .jpg) and/or one sound (.wav, .ogg, .opus, .mp3)");
                }
            }
            d->fallbacks[d->nfallbacks].video = vf;
            d->fallbacks[d->nfallbacks].still = still;
            d->fallbacks[d->nfallbacks].audio = audio;
            d->nfallbacks++;
        } else if (sec == SEC_SOUNDS) {
            if (read_scalar(&ps, val, sizeof val, &q)) return -1;
            if (!q) return fail(&ps, "expected a file");
            if (strlen(key) >= sizeof d->sounds[0].key || !sound_key_ok(key)) return fail(&ps, "a sound key is hit, voice, step, sfx, all or \"<game>:<id>\"");
            if (d->nsounds >= THEME_MAX_SOUNDS) return fail(&ps, "too many sounds (32 at most)");
            snprintf(d->sounds[d->nsounds].key, sizeof d->sounds[0].key, "%s", key);
            if (audio_file(d, &ps, val, &d->sounds[d->nsounds].file)) return -1;
            d->nsounds++;
        } else if (sec == SEC_COSTUME) {
            if (costume_kv(&d->costume[d->ncostume - 1], &ps, key)) return -1;
        } else if (sec == SEC_SONG) {
            if (song_kv(d, &d->songs[d->nsongs - 1], &ps, key)) return -1;
        } else if (sec == SEC_CREDIT) {
            CreditDecl *cd = &d->credit[d->ncredit - 1];
            char cerr[96];
            if (*ps.p == '[') {   // urls = [...], lines = [...]
                char list[CREDIT_LINES + CREDIT_URLS][THEME_PATH_MAX];
                s32 n;
                if (read_list(&ps, list, CREDIT_LINES + CREDIT_URLS, &n)) return -1;
                for (s32 i = 0; i < n; i++) {
                    const int r = credit_decl_set(cd, key, list[i], cerr, sizeof cerr);
                    if (r < 0) return fail(&ps, cerr);
                    if (!r) return fail(&ps, "unknown key in [[credit]] (title, image, for, artist, author, url, urls, licence, notes, lines)");
                }
            } else {
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                const int r = credit_decl_set(cd, key, val, cerr, sizeof cerr);
                if (r < 0) return fail(&ps, cerr);
                if (!r) return fail(&ps, "unknown key in [[credit]] (title, image, for, artist, author, url, urls, licence, notes, lines)");
            }
        } else if (sec == SEC_CHAOS) {
            f32 *dst = !strcmp(key, "shake") ? &d->chaos.shake : !strcmp(key, "hue") ? &d->chaos.hue : !strcmp(key, "blasts") ? &d->chaos.blasts : NULL;
            if (!dst) return fail(&ps, "unknown key in [chaos] (shake, hue, blasts)");
            if (read_num(&ps, 0.0F, 2.0F, dst, "[chaos] strengths are 0 to 2 (1 the default, 0 off)")) return -1;
        } else if (sec == SEC_STAGEMOD) {
            if (stage_mod_kv(&d->stage_mod, &ps, key)) return -1;
        } else { // [[props]]: kept as written
            if (read_scalar(&ps, val, sizeof val, &q)) return -1;
            if (strlen(key) >= sizeof d->props[0].kv[0].key) return fail(&ps, "key too long");
            ThemeProp *pr = &d->props[d->nprops - 1];
            if (pr->n >= THEME_MAX_KV) return fail(&ps, "too many keys");
            ThemeKV *kv = &pr->kv[pr->n++];
            snprintf(kv->key, sizeof kv->key, "%s", key);
            snprintf(kv->value, sizeof kv->value, "%s", val);
        }
        if (end_line(&ps)) return -1;
    }
    if (!d->name[0]) {
        snprintf(err, errlen, "no name");
        return -1;
    }
    for (s32 i = 0; i < d->ncostume; i++)
        if (!d->costume[i].ntargets || !d->costume[i].color[0]) {
            snprintf(err, errlen, "[[costume]] %d needs targets and a color", (int)i + 1);
            return -1;
        }
    if (d->nset && !d->set[0][0]) {
        snprintf(err, errlen, "stage_alt without a stage");
        return -1;
    }
    bool menu_in_music = false;
    for (s32 i = 0; i < d->nmusic; i++) menu_in_music |= d->music[i] == THEME_MUSIC_MENU;
    if (menu_in_music && d->menu < 0 && d->menu_alt < 0) {
        snprintf(err, errlen, "music = [\"menu\"] without a menu_music");
        return -1;
    }
    if (d->menu_shell && (d->menu_alt >= 0 || d->menu_track[0] || menu_in_music)) {
        snprintf(err, errlen, "menu_music = \"shell\" with menu_alt, menu_track or music = [\"menu\"]");
        return -1;
    }
    if (d->menu_alt >= 0 && d->menu < 0) {
        snprintf(err, errlen, "menu_alt without a menu_music");
        return -1;
    }
    if (d->menu_alt >= 0 && d->menu_alt_chance < 0.0F) d->menu_alt_chance = 0.5F;
    if (d->nmusic && !d->nset) {
        snprintf(err, errlen, "music without a stage (a weird theme's set stage's tracks)");
        return -1;
    }
    for (s32 i = 0; i < d->ncredit; i++)
        if (!d->credit[i].card.title[0]) {
            snprintf(err, errlen, "[[credit]] %d has no title", (int)i + 1);
            return -1;
        }
    for (s32 i = 0; i < d->nfeatured; i++)
        if (!d->featured[i].stage[0]) {
            snprintf(err, errlen, "[[featured]] %d has no stage", (int)i + 1);
            return -1;
        }
    for (s32 i = 0; i < d->nsongs; i++)
        if (d->songs[i].file < 0) {
            snprintf(err, errlen, "[[song]] %d has no file", (int)i + 1);
            return -1;
        }
    return 0;
}

// --- files ---------------------------------------------------------------------------------------------

// (loose, or in a pack beside a folder above it: sm_filepack.h; NUL-terminated)
static u8 *read_all(const char *path, size_t *len) { return smfile_read(path, len); }

void theme_file_label(const char *path, char *out, size_t n)
{
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    if (!strncmp(b, "song:", 5)) b += 5;   // a library song: its id
    else if (!strncmp(b, "game:", 5) && strrchr(b, ':')[1]) b = strrchr(b, ':') + 1;   // a game's track: the track's id
    const char *dot = strrchr(b, '.');
    if (!dot) dot = strchr(b, ':');
    size_t k = 0;
    for (const char *p = b; *p && p != dot && k + 1 < n; p++) {
        char c = *p;
        if (c == '_' || c == '-') c = ' ';
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        out[k++] = c;
    }
    out[k] = 0;
}

// The folder holding a theme's folder (its content folder): the songs.toml there is its library.
static void parent_dir(const char *dir, char *out, size_t n)
{
    snprintf(out, n, "%s", dir);
    size_t L = strlen(out);
    while (L > 1 && (out[L - 1] == '/' || out[L - 1] == '\\')) out[--L] = 0;
    char *b = strrchr(out, '/');
#ifdef _WIN32
    char *b2 = strrchr(out, '\\');
    if (b2 > b) b = b2;
#endif
    if (b) *b = 0;
    else snprintf(out, n, ".");
}

// A theme's "song:<id>" files from the library: their paths, metadata and art (added as files after the
// definition's own), and the id mixed with every entry used, so peers whose libraries differ there don't
// share it.
static void resolve_library(Theme *t, const char *dir, const char *libdir)
{
    ThemeDef *d = &t->def;
    bool any = false;
    for (s32 i = 0; i < d->nfiles && !any; i++) any = !strncmp(d->files[i], "song:", 5);
    if (!any) return;
    char err[160];
    if (libdir) snprintf(t->libdir, sizeof t->libdir, "%s", libdir);
    else parent_dir(dir, t->libdir, sizeof t->libdir);
    SongLib *lib = theme_songlib_load(t->libdir, err, sizeof err);
    if (!lib) fprintf(stderr, "theme: %s/songs.toml: %s\n", t->libdir, err);
    s32 nown = d->nfiles;
    for (s32 i = 0; i < nown; i++) {
        if (strncmp(d->files[i], "song:", 5) || strchr(d->files[i] + 5, ':')) continue;
        const SongLibSong *ls = lib ? theme_songlib_song(lib, d->files[i] + 5) : NULL;
        char mix[1024];
        if (!ls) {
            fprintf(stderr, "theme: %s: %s isn't in %s/songs.toml\n", dir, d->files[i], t->libdir);
            snprintf(mix, sizeof mix, "%d|missing", (int)i);
            t->id = sm_hash64(mix, strlen(mix), t->id);
            continue;
        }
        snprintf(t->lpath[i], sizeof t->lpath[i], "%s", ls->file);
        snprintf(mix, sizeof mix, "%d|%s|%s|%s|%s|%s", (int)i, ls->id, ls->file, ls->title, ls->artist, ls->art);
        t->id = sm_hash64(mix, strnlen(mix, sizeof mix), t->id);
        ThemeSong *sg = NULL;
        for (s32 j = 0; j < d->nsongs; j++)
            if (d->songs[j].file == i) sg = &d->songs[j];
        if (!sg) {
            if (d->nsongs >= THEME_MAX_META) continue;
            sg = &d->songs[d->nsongs++];
            memset(sg, 0, sizeof *sg);
            sg->file = i;
            sg->art = -1;
        }
        sg->lib = true;
        if (!sg->title[0]) snprintf(sg->title, sizeof sg->title, "%s", ls->title);
        if (!sg->artist[0]) snprintf(sg->artist, sizeof sg->artist, "%s", ls->artist);
        if (!sg->has_start && ls->has_start) sg->has_start = true, sg->start = ls->start;
        if (!sg->has_end && ls->has_end) sg->has_end = true, sg->end = ls->end;   // (an end at or before a block's own start: the player
                                                                                  // ignores it, logged: themeplay song_window)
        if (sg->art < 0 && ls->art[0] && d->nfiles < THEME_MAX_FILES) {
            s32 a = d->nfiles++;
            snprintf(d->files[a], THEME_PATH_MAX, "%s:art", d->files[i]);
            snprintf(t->lpath[a], sizeof t->lpath[a], "%s", ls->art);
            sg->art = a;
        }
    }
    theme_songlib_free(lib);
}

// The night playlist's songs (`ids`, in its order): every theme carries them as its "song:<id>" files (d->offer), so every theme
// plays the same playlist.
static void offer_library(ThemeDef *d, char (*ids)[48], s32 nids)
{
    for (s32 k = 0; k < nids; k++) {
        char ref[56];
        snprintf(ref, sizeof ref, "song:%s", ids[k]);
        s32 f = -1;
        for (s32 i = 0; i < d->nfiles; i++)
            if (!strcmp(d->files[i], ref)) f = i;
        if (f < 0) {
            if (d->nfiles >= THEME_MAX_FILES) return;
            f = d->nfiles++;
            snprintf(d->files[f], THEME_PATH_MAX, "%s", ref);
        }
        bool dup = false;
        for (s32 j = 0; j < d->noffer; j++) dup |= d->offer[j] == f;
        if (!dup && d->noffer < THEME_MAX_META) d->offer[d->noffer++] = f;
    }
}

static int theme_load_offering(Theme *t, const char *dir, const char *libdir, char (*ids)[48], s32 nids, char *err, size_t errlen);
int theme_load(Theme *t, const char *dir, char *err, size_t errlen) { return theme_load_offering(t, dir, NULL, NULL, 0, err, errlen); }

// libdir: the content folder whose songs.toml the theme's "song:" files come from (NULL: the folder holding it).
static int theme_load_offering(Theme *t, const char *dir, const char *libdir, char (*ids)[48], s32 nids, char *err, size_t errlen)
{
    memset(t, 0, sizeof *t);
    snprintf(t->dir, sizeof t->dir, "%s", dir);
    const char *b = strrchr(dir, '/');
#ifdef _WIN32
    const char *b2 = strrchr(dir, '\\');
    if (b2 > b) b = b2;
#endif
    snprintf(t->folder, sizeof t->folder, "%s", b ? b + 1 : dir);
    char path[640];
    snprintf(path, sizeof path, "%s/theme.toml", dir);
    size_t n;
    u8 *text = read_all(path, &n);
    if (!text) {
        snprintf(err, errlen, "no theme.toml");
        return -1;
    }
    t->id = sm_hash64(text, n, 0x54484D45ull);
    int r = theme_parse(&t->def, (const char *)text, err, errlen);
    free(text);
    if (r) return -1;
    offer_library(&t->def, ids, nids);
    if (nids > 0) {   // the playlist, in order: peers with other playlists don't share the theme (its songs' file indices differ)
        u64 h = sm_hash64("playlist", 8, t->id);
        for (s32 k = 0; k < nids; k++) h = sm_hash64(ids[k], strnlen(ids[k], 48), h);
        t->id = h;
    }
    resolve_library(t, dir, libdir);
    if (!t->id) t->id = 1;
    for (s32 i = 0; i < t->def.nfiles; i++) {
        if (theme_game_ref(t->def.files[i], NULL, NULL, 0)) {   // a game's own track: every peer "has" it (the room's games decide)
            t->fhash[i] = sm_hash64(t->def.files[i], strlen(t->def.files[i]), 0x54484D47ull) | 1;
            continue;
        }
        // (the content's hash, remembered by the file's stat identity: the night playlist's songs are every theme's files, and a
        // launch read and hashed each once a theme, 4 GB in 450 ms; now a changed file is read again, research/perf/launch.md)
        char fp[700];
        u64 fh, fl;
        if (!theme_file_path(t, i, fp, sizeof fp) || !sm_cache_file_hash(fp, 0x54484D46ull, &fh, &fl)) continue;
        t->fhash[i] = fh ? fh : 1;
        t->fsize[i] = fl;
    }
    return 0;
}

bool theme_file_path(const Theme *t, s32 file, char *out, size_t n)
{
    if (!t || file < 0 || file >= t->def.nfiles || theme_game_ref(t->def.files[file], NULL, NULL, 0)) return false;   // (no file of ours)
    if (!strncmp(t->def.files[file], "song:", 5)) {
        if (!t->lpath[file][0]) return false;
        theme_lib_path(t->libdir, t->lpath[file], out, n);   // (a bundle's night-only songs: the night pack's)
    } else {
        snprintf(out, n, "%s/%s", t->dir, t->def.files[file]);
    }
    return true;
}

u8 *theme_file_read(const Theme *t, s32 file, size_t *len)
{
    char path[700];
    if (!theme_file_path(t, file, path, sizeof path)) return NULL;
    return read_all(path, len);
}

// --- folders -------------------------------------------------------------------------------------------

// A shipped package's own content folder (tools/ship/ship.sh): content/ beside its data/. False from a build tree or without one.
static bool bundled_content_dir(char *out, size_t n)
{
    if (!sm_packaged()) return false;
    const char *data = sm_data_dir();
    const char *slash = strrchr(data, '/');
    if (!slash) return false;
    snprintf(out, n, "%.*s/content", (int)(slash - data), data);
#ifdef _WIN32
    const DWORD a = GetFileAttributesA(out);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(out, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

const char *theme_user_dir(const char *setting, char *out, size_t n)
{
    const char *env = getenv("SM_THEMES_DIR");
    char bundled[1100];
    if (setting && setting[0]) snprintf(out, n, "%s", setting);
    else if (env && env[0]) snprintf(out, n, "%s", env);
    else if (bundled_content_dir(bundled, sizeof bundled)) snprintf(out, n, "%s", bundled);
    else if (!sm_cache_path(out, n, "themes")) {
        char exe[512];
        if (sm_exe_dir(exe, sizeof exe)) snprintf(out, n, "%s/themes", exe);
        else snprintf(out, n, "themes");
    }
    return out;
}

const char *theme_sample_dir(char *out, size_t n)
{
    snprintf(out, n, "%s/themes", sm_data_dir());
    return out;
}

const char *theme_night_dir(char *out, size_t n)
{
    if (sm_night_pack()) snprintf(out, n, "%s/themes", sm_night_dir());
    else if (n) out[0] = 0;
    return out;
}

static bool is_dir(const char *p)
{
#ifdef _WIN32
    const DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool theme_shipped_folder(const char *folder, char *out, size_t n)
{
    char base[1024];
    snprintf(out, n, "%s/%s", theme_sample_dir(base, sizeof base), folder);
    if (is_dir(out)) return true;
    if (!theme_night_dir(base, sizeof base)[0]) return false;
    snprintf(out, n, "%s/%s", base, folder);
    return is_dir(out);
}

const char *theme_lib_path(const char *libdir, const char *rel, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", libdir, rel);
    if (!sm_night_pack()) return out;
    FILE *f = fopen(out, "rb");
    if (f) {
        fclose(f);
        return out;
    }
    char alt[1100];
    snprintf(alt, sizeof alt, "%s/content/%s", sm_night_dir(), rel);
    if ((f = fopen(alt, "rb"))) {
        fclose(f);
        snprintf(out, n, "%s", alt);
    }
    return out;
}

// The subfolders of a directory (names into out, at most max).
static s32 subdirs(const char *dir, char out[][64], s32 max)
{
    s32 n = 0;
#ifdef _WIN32
    char pat[600];
    snprintf(pat, sizeof pat, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.' && n < max)
            snprintf(out[n++], 64, "%s", fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.') continue;
        char p[700];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat sb;
        if (stat(p, &sb) == 0 && S_ISDIR(sb.st_mode)) snprintf(out[n++], 64, "%s", e->d_name);
    }
    closedir(d);
#endif
    // a fixed order (the directory's own isn't)
    for (s32 i = 1; i < n; i++)
        for (s32 j = i; j > 0 && strcmp(out[j - 1], out[j]) > 0; j--) {
            char tmp[64];
            memcpy(tmp, out[j], 64);
            memcpy(out[j], out[j - 1], 64);
            memcpy(out[j - 1], tmp, 64);
        }
    return n;
}

// The night playlist (the first folder's playlist.toml: the user content folder; FRONTEND §3.12 "Music (2026-12-23)"): its song ids
// in order, those the library has, once each (one it lacks is left out, logged).
static s32 playlist_songs(const char *libdir, char (*ids)[48], s32 max)
{
    char err[200];
    s32 n = 0;
    if (theme_playlist_load(libdir, ids, max, &n, err, sizeof err)) {
        fprintf(stderr, "theme: %s/playlist.toml: %s (no night playlist)\n", libdir, err);
        return 0;
    }
    if (!n) return 0;
    SongLib *sl = theme_songlib_load(libdir, err, sizeof err);
    s32 kept = 0;
    for (s32 i = 0; i < n; i++) {
        if (!sl || !theme_songlib_song(sl, ids[i])) {
            fprintf(stderr, "theme: %s/playlist.toml: %s isn't in songs.toml (left out)\n", libdir, ids[i]);
            continue;
        }
        if (kept != i) memcpy(ids[kept], ids[i], 48);
        kept++;
    }
    theme_songlib_free(sl);
    return kept;
}

s32 theme_lib_scan(ThemeLib *lib, const char *const *dirs, s32 ndirs)
{
    // one library for every folder: the first one's (the user content folder; the samples have none of their own)
    const char *libdir = NULL;
    for (s32 k = 0; k < ndirs && !libdir; k++)
        if (dirs[k] && dirs[k][0]) libdir = dirs[k];
    char (*staged)[48] = malloc(THEME_MAX_PLAYLIST * sizeof *staged);
    s32 nst = libdir ? playlist_songs(libdir, staged, THEME_MAX_PLAYLIST) : 0;
    for (s32 k = 0; k < ndirs; k++) {
        if (!dirs[k] || !dirs[k][0]) continue;
        char names[THEME_MAX_LIB * 2][64];
        s32 n = subdirs(dirs[k], names, THEME_MAX_LIB * 2);
        if (lib->n >= THEME_MAX_LIB && n > 0) fprintf(stderr, "theme: the library is full (%d): the folders of %s are not loaded\n", THEME_MAX_LIB, dirs[k]);
        for (s32 i = 0; i < n && lib->n < THEME_MAX_LIB; i++) {
            Theme *t = malloc(sizeof *t);
            char dir[600], err[200];
            snprintf(dir, sizeof dir, "%s/%s", dirs[k], names[i]);
            if (theme_load_offering(t, dir, libdir, staged, nst, err, sizeof err)) {
                if (strcmp(err, "no theme.toml")) {
                    size_t L = strlen(lib->errors);
                    snprintf(lib->errors + L, sizeof lib->errors - L, "%s%s: %s", L ? "; " : "", names[i], err);
                    fprintf(stderr, "theme: %s: %s\n", dir, err);
                }
                free(t);
                continue;
            }
            if (theme_lib_find(lib, t->id)) {
                free(t);
                continue;
            }
            char sd[512], nd[512];
            t->sample = !strcmp(dirs[k], theme_sample_dir(sd, sizeof sd)) || !strcmp(dirs[k], theme_night_dir(nd, sizeof nd));   // (the night pack's are shipped ones too)
            lib->t[lib->n++] = t;
        }
    }
    free(staged);
    return lib->n;
}

void theme_lib_free(ThemeLib *lib)
{
    for (s32 i = 0; i < lib->n; i++) free(lib->t[i]);
    memset(lib, 0, sizeof *lib);
}

const Theme *theme_lib_find(const ThemeLib *lib, u64 id)
{
    for (s32 i = 0; lib && i < lib->n; i++)
        if (lib->t[i]->id == id) return lib->t[i];
    return NULL;
}

static bool same_ci(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y) return false;
    }
    return !*a && !*b;
}

// Shipped themes renamed since (data/themes): the old name or folder, the new folder. A setting or --theme naming the old one
// still finds it.
static const char *const kRenamed[][2] = {
    { "Melee Menu", "melee" }, { "melee_menu", "melee" },     // (2026-12: the default themes, one per game)
    { "Brawl Select", "brawl" }, { "brawl_select", "brawl" },
};

u64 theme_lib_named(const ThemeLib *lib, const char *name)
{
    for (s32 i = 0; lib && name && name[0] && i < lib->n; i++)
        if (same_ci(lib->t[i]->def.name, name) || same_ci(lib->t[i]->folder, name)) return lib->t[i]->id;
    for (size_t k = 0; name && k < sizeof kRenamed / sizeof kRenamed[0]; k++)
        if (same_ci(name, kRenamed[k][0])) return theme_lib_named(lib, kRenamed[k][1]);
    return 0;
}

void theme_session(const Theme *t, SessionTheme *o)
{
    const ThemeDef *d = &t->def;
    memset(o, 0, sizeof *o);
    o->id = t->id;
    size_t k = 0;
    for (const char *p = d->name; *p && k + 1 < sizeof o->label; p++) o->label[k++] = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : *p;
    for (s32 i = 0; i < d->nfiles; i++) {
        if (t->fhash[i]) o->files |= 1ull << i;
        o->fhash[i] = t->fhash[i];
        theme_file_label(d->files[i], o->flabel[i], THEME_LABEL);
    }
    o->bg = d->bg;
    o->requires = d->requires;
    o->menu = (s8)d->menu;
    o->menu_alt = (s8)d->menu_alt;
    o->menu_alt_pm = d->menu_alt >= 0 ? (u16)(d->menu_alt_chance * 1000.0F + 0.5F) : 0;
    o->nfeatured = (u8)d->nfeatured;
    for (s32 i = 0; i < THEME_MAX_FEATURED; i++) {
        o->featured[i] = -1;
    }
    for (s32 i = 0; i < d->nfeatured; i++) {
        const char *c = strchr(d->featured[i].stage, ':');
        o->fgame[i] = 0xFF;
        for (s32 g = 0; c && g < MGAME_COUNT; g++)
            if (strlen(kManifestGameKeys[g]) == (size_t)(c - d->featured[i].stage) && !strncmp(d->featured[i].stage, kManifestGameKeys[g], (size_t)(c - d->featured[i].stage)))
                o->fgame[i] = (u8)g;
        theme_stage_norm(c ? c + 1 : "", o->fkey[i], sizeof o->fkey[i]);
    }
    // songs: metadata, then the night playlist
    for (s32 i = 0; i < THEME_MAX_SONGS; i++) o->sfile[i] = -1;
    for (s32 i = 0; i < THEME_MAX_PLAYLIST; i++) o->play[i] = -1;
    for (s32 i = 0; i < d->nsongs && o->nsongs < THEME_MAX_SONGS; i++) {
        const ThemeSong *sg = &d->songs[i];
        if (sg->title[0] || sg->artist[0] || sg->art >= 0) {
            SessionSong *m = &o->song[o->nsongs];
            o->sfile[o->nsongs++] = (s8)sg->file;
            theme_song_text(sg->title, m->title, sizeof m->title);
            theme_song_text(sg->artist, m->artist, sizeof m->artist);
            m->art = (s8)sg->art;
        }
    }
    // the playlist's songs in its order (d->offer): the same songs under every theme (FRONTEND §3.12 "Music (2026-12-23)")
    for (s32 i = 0; i < d->noffer && o->nplay < THEME_MAX_PLAYLIST; i++) o->play[o->nplay++] = (s8)d->offer[i];
    o->costume = d->ncostume > 0;   // a theme costume on the select screen
    // a weird theme: night only, the set stage's keys (resolved by session_content_attach_themes) and its tracks
    o->night_only = d->night_only ? 1u : 0u;
    for (s32 i = 0; i < THEME_MAX_SET; i++) o->set_stages[i] = -1;
    o->nset = (u8)d->nset;
    for (s32 i = 0; i < d->nset && i < THEME_MAX_SET; i++) {
        const char *st = d->set[i], *c = strchr(st, ':');
        o->sgame[i] = 0xFF;
        for (s32 g = 0; c && g < MGAME_COUNT; g++)
            if (strlen(kManifestGameKeys[g]) == (size_t)(c - st) && !strncmp(st, kManifestGameKeys[g], (size_t)(c - st))) o->sgame[i] = (u8)g;
        theme_stage_norm(c ? c + 1 : "", o->skey[i], sizeof o->skey[i]);
    }
    o->cine = d->cine;
    o->mode = d->mode;
    o->wide = d->wide;
    for (s32 k = 0; k < THEME_SET_TRACKS; k++) o->music[k] = (s8)(k < d->nmusic ? d->music[k] : -1);
}

// --- song text -----------------------------------------------------------------------------------------

// One UTF-8 code point at *p (advancing it); U+FFFD for a malformed byte.
static u32 utf8_next(const char **p)
{
    const u8 *s = (const u8 *)*p;
    u32 c = s[0];
    s32 n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0) {
        (*p)++;
        return 0xFFFD;
    }
    c = n ? c & (0x3Fu >> n) : c;
    for (s32 i = 1; i <= n; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *p += i;
            return 0xFFFD;
        }
        c = c << 6 | (s[i] & 0x3Fu);
    }
    *p += n + 1;
    return c;
}

// Latin-1 Supplement and Latin Extended-A letters without their accents (U+00C0..U+017F), upper case; NULL none.
static const char *fold_latin(u32 c, char one[2])
{
    static const char *const k[] = {
        "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",   // C0
        "D", "N", "O", "O", "O", "O", "O", "X", "O", "U", "U", "U", "U", "Y", "TH", "SS",  // D0
    };
    if (c >= 0xC0 && c < 0xE0) return k[c - 0xC0];
    if (c >= 0xE0 && c < 0x100) return c == 0xF7 ? "/" : c == 0xFF ? "Y" : k[c - 0xE0];
    // U+0100..U+017F in pairs (capital, small) mostly: the base letter of each
    static const char kExtA[] = "AAAAAACCCCCCCCDDDDEEEEEEEEEEGGGGGGGGHHHHIIIIIIIIII..JJKKKLLLLLLLLLLNNNNNNNNNOOOOOO..RRRRRRSSSSSSSSTTTTTTUUUUUUUUUUUUWWYYYZZZZZZS";
    if (c >= 0x100 && c < 0x180) {
        if (c == 0x132 || c == 0x133) return "IJ";
        if (c == 0x152 || c == 0x153) return "OE";
        one[0] = kExtA[c - 0x100];
        one[1] = 0;
        return one[0] == '.' ? "" : one;
    }
    return NULL;
}

// Kept as written (UTF-8): a code point the text layer draws from a fallback font when the theme's face lacks it (FRONTEND §3.12
// "Song metadata": kana, kanji, full-width punctuation, symbols such as U+2606). Not controls, combining marks (an accent left
// over from a folded letter), zero-width and direction marks, variation selectors or the byte order mark.
static bool keep_cp(u32 c)
{
    if (c < 0xA0 || c == 0xFFFD || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF) return false;
    if (c >= 0x300 && c <= 0x36F) return false;
    if ((c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F)) return false;
    if ((c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || (c >= 0xE0000 && c <= 0xE01EF)) return false;
    return true;
}

void theme_song_text(const char *utf8, char *out, size_t n)
{
    size_t k = 0;
    bool space = true;   // (no leading space)
    for (const char *p = utf8 ? utf8 : ""; *p && k + 1 < n;) {
        u32 c = utf8_next(&p);
        const char *r = NULL;
        char one[5] = { 0 };
        if (c >= 'a' && c <= 'z') one[0] = (char)(c - 32), r = one;
        else if (c >= 0x20 && c < 0x7F) one[0] = (char)c, r = one;
        else if (c == '\t' || c == 0xA0 || c == 0x3000) r = " ";
        else if ((c >= 0x2010 && c <= 0x2015) || c == 0x2212 || c == 0xB7 || c == 0x2022) r = "-";
        else if (c == 0x2018 || c == 0x2019 || c == 0x201A || c == 0x2032 || c == 0xB4) r = "'";
        else if (c == 0x201C || c == 0x201D || c == 0x201E || c == 0x2033 || c == 0xAB || c == 0xBB) r = "\"";
        else if (c == 0x2026) r = "...";
        else if (c == 0xD7) r = "X";
        else if (c == 0x2116) r = "NO.";
        else if ((c >= 0xFF10 && c <= 0xFF19) || (c >= 0xFF21 && c <= 0xFF3A) || (c >= 0xFF41 && c <= 0xFF5A)) {   // full-width letters and digits
            u32 a = c - 0xFF01 + 0x21;                                                                                 // (full-width punctuation is kept)
            one[0] = (char)(a >= 'a' && a <= 'z' ? a - 32 : a);
            r = one;
        } else if ((r = fold_latin(c, one)) == NULL && keep_cp(c)) {
            // whole or not at all: a cut never splits a code point
            const size_t len = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
            if (k + len + 1 > n) break;
            if (len == 2) one[0] = (char)(0xC0 | c >> 6), one[1] = (char)(0x80 | (c & 63));
            else if (len == 3) one[0] = (char)(0xE0 | c >> 12), one[1] = (char)(0x80 | (c >> 6 & 63)), one[2] = (char)(0x80 | (c & 63));
            else one[0] = (char)(0xF0 | c >> 18), one[1] = (char)(0x80 | (c >> 12 & 63)), one[2] = (char)(0x80 | (c >> 6 & 63)), one[3] = (char)(0x80 | (c & 63));
            r = one;
        }
        for (; r && *r && k + 1 < n; r++) {
            if (*r == ' ') {
                if (space) continue;
                space = true;
            } else {
                space = false;
            }
            out[k++] = *r;
        }
    }
    while (k && out[k - 1] == ' ') k--;
    if (n) out[k] = 0;
}

const char *const kThemeGroupNames[THEME_GROUPS] = { "DEFAULT THEMES", "YOUR THEMES", "WEIRD", "SPECIAL MODES" };

// The lists' order: a before b.
static bool theme_before(const Theme *a, const Theme *b)
{
    if (a->def.group != b->def.group) return a->def.group < b->def.group;
    if (a->def.order != b->def.order) return a->def.order < b->def.order;
    const int c = strcmp(a->def.name, b->def.name);
    return c ? c < 0 : a->id < b->id;
}

void theme_lib_set(const ThemeLib *lib, SessionThemeSet *set, u64 first)
{
    memset(set, 0, sizeof *set);
    set->first = first;
    // by group (THEME_GROUP_*), then `order`, then name (then id), the first SESSION_MAX_THEMES (research/ui/ship_plan.md
    // "Themes": the default themes, then the weird ones, then the special modes; a user's own after the default themes)
    const Theme *order[THEME_MAX_LIB];
    s32 n = 0;
    for (s32 i = 0; lib && i < lib->n; i++) {
        const Theme *t = lib->t[i];
        if (t->def.unlisted && t->id != first) continue;
        s32 at = n;
        while (at > 0 && theme_before(t, order[at - 1])) at--;
        memmove(&order[at + 1], &order[at], (size_t)(n - at) * sizeof order[0]);
        order[at] = t;
        n++;
    }
    for (s32 i = SESSION_MAX_THEMES; i < n; i++)   // (past the cap: the one the room starts on still gets in)
        if (order[i]->id == first) order[SESSION_MAX_THEMES - 1] = order[i];
    for (s32 i = 0; i < n && set->n < SESSION_MAX_THEMES; i++) theme_session(order[i], &set->t[set->n++]);
    if (n > SESSION_MAX_THEMES) fprintf(stderr, "theme: %d themes, the room offers the first %d in list order\n", (int)n, SESSION_MAX_THEMES);
}

// --- the song library (songs.toml) -----------------------------------------------------------------------

static bool lib_path_ok(const char *p)
{
    return p[0] && p[0] != '/' && p[0] != '\\' && !strstr(p, "..") && !strchr(p, ':');
}

int theme_songlib_parse(SongLib *lib, const char *text, char *err, size_t errlen)
{
    char dir[sizeof lib->dir], inv[sizeof lib->inventory];
    memcpy(dir, lib->dir, sizeof dir);
    memcpy(inv, lib->inventory, sizeof inv);
    memset(lib, 0, sizeof *lib);
    memcpy(lib->dir, dir, sizeof dir);
    memcpy(lib->inventory, inv, sizeof inv);
    Parser ps = { text, 1, err, errlen };
    SongLibSong *song = NULL;
    SongLibTrack *track = NULL;
    bool top = true;
    while (*ps.p) {
        skip_ws(&ps);
        if (*ps.p == '#' || *ps.p == '\n' || *ps.p == '\r' || !*ps.p) {
            if (end_line(&ps)) return -1;
            continue;
        }
        if (*ps.p == '[') {
            ps.p++;
            char kind[16], id[64];
            if (read_key(&ps, kind, sizeof kind)) return -1;
            if (*ps.p++ != '.') return fail(&ps, "expected [song.<id>] or [track.\"<game>:<id>\"]");
            if (read_key(&ps, id, sizeof id)) return -1;
            if (*ps.p++ != ']') return fail(&ps, "expected ']'");
            top = false;
            song = NULL;
            track = NULL;
            if (!strcmp(kind, "song")) {
                for (const char *c = id; *c; c++)
                    if (!is_bare(*c)) return fail(&ps, "a song id is letters, digits, '_' and '-'");
                if (strlen(id) >= sizeof song->id) return fail(&ps, "song id too long");
                if (theme_songlib_song(lib, id)) return fail(&ps, "that song is defined already");
                if (lib->nsongs >= SONGLIB_MAX) return fail(&ps, "too many songs (256 at most)");
                song = &lib->songs[lib->nsongs++];
                snprintf(song->id, sizeof song->id, "%s", id);
            } else if (!strcmp(kind, "track")) {
                if (!stage_key_ok(id)) return fail(&ps, "a track is \"<game>:<track id>\" (ssb64, melee, brawl, sm4sh, ultimate)");
                for (s32 i = 0; i < lib->ntracks; i++)
                    if (!strcmp(lib->tracks[i].key, id)) return fail(&ps, "that track is defined already");
                if (lib->ntracks >= SONGLIB_MAX) return fail(&ps, "too many tracks (256 at most)");
                track = &lib->tracks[lib->ntracks++];
                snprintf(track->key, sizeof track->key, "%s", id);
            } else {
                return fail(&ps, "unknown table (song, track)");
            }
            if (end_line(&ps)) return -1;
            continue;
        }
        char key[32], val[THEME_PATH_MAX];
        bool q;
        if (read_key(&ps, key, sizeof key)) return -1;
        skip_ws(&ps);
        if (*ps.p++ != '=') return fail(&ps, "expected '='");
        skip_ws(&ps);
        if (top) {
            if (strcmp(key, "version")) return fail(&ps, "unknown key (version)");
            if (read_scalar(&ps, val, sizeof val, &q)) return -1;
            if (q || strcmp(val, "1")) return fail(&ps, "version = 1");
        } else if (song && !strcmp(key, "stages")) {   // (read and ignored since 2026-12-23: where it plays is the night playlist)
            char list[THEME_SONG_STAGES][THEME_PATH_MAX];
            s32 n;
            if (read_list(&ps, list, THEME_SONG_STAGES, &n)) return -1;
            for (s32 i = 0; i < n; i++)
                if (!stage_key_ok(list[i])) return fail(&ps, "a stage is \"<game>:<stage>\"");
        } else if (song && (!strcmp(key, "start") || !strcmp(key, "end"))) {
            if (read_song_time(&ps, key[0] == 'e', &song->has_start, &song->start, &song->has_end, &song->end, &song->end_line)) return -1;
        } else if (song && (!strcmp(key, "weight") || !strcmp(key, "day") || !strcmp(key, "night"))) {
            if (check_pool_key(&ps, key)) return -1;   // (read and ignored since 2026-12-23)
        } else {
            if (read_scalar(&ps, val, sizeof val, &q)) return -1;
            if (!q) return fail(&ps, "expected a string");
            char *title = song ? song->title : track->title, *artist = song ? song->artist : track->artist;
            char *art = song ? song->art : track->art;
            if (!strcmp(key, "title")) snprintf(title, THEME_SONG_STR, "%s", val);
            else if (!strcmp(key, "artist")) snprintf(artist, THEME_SONG_STR, "%s", val);
            else if (!strcmp(key, "art")) {
                if (!lib_path_ok(val) || !has_ext(val, kImageExt)) return fail(&ps, "art is a .png or .jpg inside the content folder");
                snprintf(art, THEME_PATH_MAX, "%s", val);
            } else if (!strcmp(key, "url")) {
                if (strncmp(val, "http://", 7) && strncmp(val, "https://", 8)) return fail(&ps, "url starts with http:// or https://");
                if (strlen(val) >= CREDIT_URL) return fail(&ps, "url too long");
                snprintf(song ? song->url : track->url, CREDIT_URL, "%s", val);
            } else if (!strcmp(key, "credit")) {
                snprintf(song ? song->credit : track->credit, CREDIT_NAME, "%s", val);
            } else if (song && !strcmp(key, "file")) {
                if (!lib_path_ok(val) || !has_ext(val, kAudioExt)) return fail(&ps, "file is a .wav, .ogg, .opus or .mp3 inside the content folder");
                snprintf(song->file, sizeof song->file, "%s", val);
            } else {
                return fail(&ps, song ? "unknown key in [song] (file, title, artist, art, url, credit, stages, start, end, weight, day, night)" : "unknown key in [track] (title, artist, art, url, credit)");
            }
        }
        if (end_line(&ps)) return -1;
    }
    for (s32 i = 0; i < lib->nsongs; i++)
        if (!lib->songs[i].file[0]) {
            snprintf(err, errlen, "song %s has no file", lib->songs[i].id);
            return -1;
        }
    return 0;
}

SongLib *theme_songlib_load(const char *dir, char *err, size_t errlen)
{
    SongLib *lib = calloc(1, sizeof *lib);
    if (!lib) return NULL;
    snprintf(lib->dir, sizeof lib->dir, "%s", dir);
    char path[600];
    snprintf(path, sizeof path, "%s/songs.toml", dir);
    size_t n;
    u8 *text = read_all(path, &n);
    if (!text) return lib;   // none: an empty library
    if (theme_songlib_parse(lib, (const char *)text, err, errlen)) {
        free(text);
        free(lib);
        return NULL;
    }
    free(text);
    return lib;
}

// --- the night playlist (playlist.toml) ---------------------------------------------------------------

// Blanks, newlines and comments inside a list.
static void skip_space_lines(Parser *ps)
{
    for (;;) {
        skip_ws(ps);
        if (*ps->p == '#')
            while (*ps->p && *ps->p != '\n') ps->p++;
        if (*ps->p != '\n') return;
        ps->p++;
        ps->line++;
    }
}

int theme_playlist_parse(const char *text, char (*ids)[48], s32 max, s32 *n, char *err, size_t errlen)
{
    Parser ps = { text, 1, err, errlen };
    bool version = false, night = false;
    *n = 0;
    while (*ps.p) {
        skip_ws(&ps);
        if (*ps.p == '#' || *ps.p == '\n' || *ps.p == '\r' || !*ps.p) {
            if (end_line(&ps)) return -1;
            continue;
        }
        char key[32], val[64];
        bool q;
        if (read_key(&ps, key, sizeof key)) return -1;
        skip_ws(&ps);
        if (*ps.p++ != '=') return fail(&ps, "expected '='");
        skip_ws(&ps);
        if (!strcmp(key, "version")) {
            if (read_scalar(&ps, val, sizeof val, &q)) return -1;
            if (q || strcmp(val, "1")) return fail(&ps, "version = 1");
            version = true;
        } else if (!strcmp(key, "night")) {
            if (night) return fail(&ps, "night twice");
            night = true;
            if (*ps.p != '[') return fail(&ps, "night = [\"<song id>\", ...]");
            ps.p++;
            for (;;) {
                skip_space_lines(&ps);
                if (*ps.p == ']') {
                    ps.p++;
                    break;
                }
                if (read_scalar(&ps, val, sizeof val, &q)) return -1;
                if (!q) return fail(&ps, "a song id is a string");
                bool bare = val[0] && strlen(val) < 48;
                for (const char *c = val; *c; c++) bare &= is_bare(*c);
                if (!bare) return fail(&ps, "a song id is letters, digits, '_' and '-' (songs.toml's [song.<id>])");
                bool dup = false;
                for (s32 i = 0; i < *n; i++) dup |= !strcmp(ids[i], val);
                if (!dup) {
                    if (*n >= max) return fail(&ps, "too many songs in the playlist (32 at most)");
                    snprintf(ids[(*n)++], 48, "%s", val);
                }
                skip_space_lines(&ps);
                if (*ps.p == ',') ps.p++;
                else if (*ps.p != ']') return fail(&ps, "expected ',' or ']'");
            }
        } else {
            return fail(&ps, "unknown key (version, night)");
        }
        if (end_line(&ps)) return -1;
    }
    if (!version) {
        snprintf(err, errlen, "no version = 1");
        return -1;
    }
    return 0;
}

int theme_playlist_load(const char *dir, char (*ids)[48], s32 max, s32 *n, char *err, size_t errlen)
{
    char path[600];
    snprintf(path, sizeof path, "%s/playlist.toml", dir);
    *n = 0;
    size_t len;
    u8 *text = read_all(path, &len);
    if (!text) return 0;   // none: an empty playlist
    const int r = theme_playlist_parse((const char *)text, ids, max, n, err, errlen);
    free(text);
    if (r) *n = 0;
    return r;
}

struct SongLibInv {
    s32 n, cap;
    struct { char id[48]; char title[THEME_SONG_STR]; } *e;
};

void theme_songlib_free(SongLib *lib)
{
    if (!lib) return;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (lib->inv[g]) free(lib->inv[g]->e), free(lib->inv[g]);
    free(lib);
}

const SongLibSong *theme_songlib_song(const SongLib *lib, const char *id)
{
    for (s32 i = 0; lib && i < lib->nsongs; i++)
        if (!strcmp(lib->songs[i].id, id)) return &lib->songs[i];
    return NULL;
}

void theme_songlib_set_inventory(SongLib *lib, const char *dir)
{
    if (lib) snprintf(lib->inventory, sizeof lib->inventory, "%s", dir ? dir : "");
}

// The inventory's records (tools/inventory/inventory.py: {"tracks": [{"id": ..., "title": ...}, ...], ...}): a
// small JSON reader, enough for that file (strings with escapes, numbers, literals, nesting).
typedef struct Js {
    const char *p, *end;
    bool bad;
} Js;

static void js_ws(Js *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\n' || *j->p == '\r' || *j->p == '\t')) j->p++;
}

static void js_put(char *out, size_t n, size_t *k, u32 c)
{
    char b[4];
    s32 m = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (m == 1) b[0] = (char)c;
    else if (m == 2) b[0] = (char)(0xC0 | c >> 6), b[1] = (char)(0x80 | (c & 0x3F));
    else if (m == 3) b[0] = (char)(0xE0 | c >> 12), b[1] = (char)(0x80 | ((c >> 6) & 0x3F)), b[2] = (char)(0x80 | (c & 0x3F));
    else b[0] = (char)(0xF0 | c >> 18), b[1] = (char)(0x80 | ((c >> 12) & 0x3F)), b[2] = (char)(0x80 | ((c >> 6) & 0x3F)), b[3] = (char)(0x80 | (c & 0x3F));
    if (*k + (size_t)m < n) memcpy(out + *k, b, (size_t)m), *k += (size_t)m;
}

static u32 js_hex4(Js *j)
{
    u32 v = 0;
    for (s32 i = 0; i < 4; i++) {
        char c = j->p < j->end ? *j->p++ : 0;
        v = v << 4 | (u32)(c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : (j->bad = true, 0));
    }
    return v;
}

// A string at j->p (its opening quote), into out (NULL: skipped).
static void js_string(Js *j, char *out, size_t n)
{
    size_t k = 0;
    if (j->p >= j->end || *j->p != '"') {
        j->bad = true;
        return;
    }
    j->p++;
    while (j->p < j->end && *j->p != '"') {
        char c = *j->p++;
        if (c != '\\') {
            if (out && k + 1 < n) out[k++] = c;
            continue;
        }
        char e = j->p < j->end ? *j->p++ : 0;
        u32 u = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : (u32)(u8)e;
        if (e == 'u') {
            u = js_hex4(j);
            if (u >= 0xD800 && u < 0xDC00 && j->p + 1 < j->end && j->p[0] == '\\' && j->p[1] == 'u') {
                j->p += 2;
                u32 lo = js_hex4(j);
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            }
        }
        if (out) js_put(out, n, &k, u);
    }
    if (j->p >= j->end) j->bad = true;
    else j->p++;
    if (out && n) out[k < n ? k : n - 1] = 0;
}

static void js_skip(Js *j, s32 depth)
{
    js_ws(j);
    if (j->p >= j->end || depth > 64) {
        j->bad = true;
        return;
    }
    char c = *j->p;
    if (c == '"') {
        js_string(j, NULL, 0);
    } else if (c == '{' || c == '[') {
        char close = c == '{' ? '}' : ']';
        j->p++;
        js_ws(j);
        if (j->p < j->end && *j->p == close) {
            j->p++;
            return;
        }
        while (!j->bad) {
            js_ws(j);
            if (c == '{') {
                js_string(j, NULL, 0);
                js_ws(j);
                if (j->p >= j->end || *j->p++ != ':') j->bad = true;
            }
            js_skip(j, depth + 1);
            js_ws(j);
            if (j->p < j->end && *j->p == ',') j->p++;
            else if (j->p < j->end && *j->p == close) {
                j->p++;
                return;
            } else j->bad = true;
        }
    } else {
        while (j->p < j->end && *j->p != ',' && *j->p != '}' && *j->p != ']' && *j->p != ' ' && *j->p != '\n') j->p++;
    }
}

static void inv_add(SongLibInv *inv, const char *id, const char *title)
{
    if (!id[0] || !title[0]) return;
    if (inv->n == inv->cap) {
        s32 cap = inv->cap ? inv->cap * 2 : 256;
        void *e = realloc(inv->e, (size_t)cap * sizeof *inv->e);
        if (!e) return;
        inv->e = e, inv->cap = cap;
    }
    snprintf(inv->e[inv->n].id, sizeof inv->e[0].id, "%s", id);
    snprintf(inv->e[inv->n].title, sizeof inv->e[0].title, "%s", title);
    inv->n++;
}

// A game's titles: <inventory>/<game>.json's "tracks" (id, title), empty when there is none.
static SongLibInv *inv_load(SongLib *lib, s32 g)
{
    if (lib->inv[g]) return lib->inv[g];
    SongLibInv *inv = lib->inv[g] = calloc(1, sizeof *inv);
    char dir[600], path[700];
    if (lib->inventory[0]) snprintf(dir, sizeof dir, "%s", lib->inventory);
    else if (!sm_cache_path(dir, sizeof dir, "inventory/data")) return inv;
    snprintf(path, sizeof path, "%s/%s.json", dir, kManifestGameKeys[g]);
    size_t n;
    u8 *b = read_all(path, &n);
    if (!b) return inv;
    Js j = { (const char *)b, (const char *)b + n, false };
    js_ws(&j);
    if (j.p < j.end && *j.p == '{') {
        j.p++;
        while (!j.bad) {
            js_ws(&j);
            if (j.p < j.end && *j.p == '}') break;
            char key[32];
            js_string(&j, key, sizeof key);
            js_ws(&j);
            if (j.p >= j.end || *j.p++ != ':') break;
            js_ws(&j);
            if (!strcmp(key, "tracks") && j.p < j.end && *j.p == '[') {
                j.p++;
                while (!j.bad) {
                    js_ws(&j);
                    if (j.p < j.end && *j.p == ']') {
                        j.p++;
                        break;
                    }
                    if (j.p >= j.end || *j.p != '{') {
                        j.bad = true;
                        break;
                    }
                    j.p++;
                    char id[48] = "", title[THEME_SONG_STR] = "";
                    while (!j.bad) {
                        js_ws(&j);
                        if (j.p < j.end && *j.p == '}') {
                            j.p++;
                            break;
                        }
                        char k2[16];
                        js_string(&j, k2, sizeof k2);
                        js_ws(&j);
                        if (j.p >= j.end || *j.p++ != ':') j.bad = true;
                        js_ws(&j);
                        if (!strcmp(k2, "id") && j.p < j.end && *j.p == '"') js_string(&j, id, sizeof id);
                        else if (!strcmp(k2, "title") && j.p < j.end && *j.p == '"') js_string(&j, title, sizeof title);
                        else js_skip(&j, 1);
                        js_ws(&j);
                        if (j.p < j.end && *j.p == ',') j.p++;
                    }
                    inv_add(inv, id, title);
                    js_ws(&j);
                    if (j.p < j.end && *j.p == ',') j.p++;
                }
            } else {
                js_skip(&j, 0);
            }
            js_ws(&j);
            if (j.p < j.end && *j.p == ',') j.p++;
        }
    }
    if (j.bad) fprintf(stderr, "theme: %s: not the inventory's JSON; its titles are skipped\n", path);
    free(b);
    return inv;
}

static const SongLibTrack *lib_track(const SongLib *lib, s32 game, const char *id)
{
    char key[80];
    snprintf(key, sizeof key, "%s:%s", kManifestGameKeys[game], id);
    for (s32 i = 0; lib && i < lib->ntracks; i++)
        if (!strcmp(lib->tracks[i].key, key)) return &lib->tracks[i];
    return NULL;
}

static const char *const kGameNames[MGAME_COUNT] = { "Super Smash Bros.", "Super Smash Bros. Melee", "Super Smash Bros. Brawl",
                                                     "Super Smash Bros. for Wii U", "Super Smash Bros. Ultimate" };

bool theme_songlib_track_art(const SongLib *lib, s32 game, const char *id, char *out, size_t n)
{
    if (game < 0 || game >= MGAME_COUNT) return false;
    const SongLibTrack *t = lib_track(lib, game, id);
    if (!t || !t->art[0]) return false;
    snprintf(out, n, "%s/%s", lib->dir, t->art);
    FILE *f = fopen(out, "rb");
    if (f) fclose(f);
    return f != NULL;
}

bool theme_songlib_track(SongLib *lib, s32 game, const char *id, SessionSong *out)
{
    memset(out, 0, sizeof *out);
    out->art = -1;
    if (game < 0 || game >= MGAME_COUNT) return false;
    const SongLibTrack *t = lib_track(lib, game, id);
    const char *title = t && t->title[0] ? t->title : NULL;
    // the shipped table's (data/music/track_equiv.toml, gamedata.h: a player's machine has no inventory, and the table names the
    // tracks the inventory knows only by a code, "R03_ELECTRO"), else the inventory's
    char eq[SONG_TEXT];
    if (!title && gamedata_track_title(game, id, eq, sizeof eq)) title = eq;
    if (!title && lib) {
        const SongLibInv *inv = inv_load(lib, game);
        for (s32 i = 0; inv && i < inv->n && !title; i++)
            if (!strcmp(inv->e[i].id, id)) title = inv->e[i].title;
    }
    char idt[SESSION_TRACK_ID];
    theme_file_label(id, idt, sizeof idt);   // ("hyaku" -> "HYAKU")
    theme_song_text(title ? title : idt, out->title, sizeof out->title);
    theme_song_text(t && t->artist[0] ? t->artist : kGameNames[game], out->artist, sizeof out->artist);
    char path[700];
    if (theme_songlib_track_art(lib, game, id, path, sizeof path)) out->art = 0;
    return title != NULL || (t && t->artist[0]);
}

static void credit_text(CreditCard *c, const char *title, const char *artist, const char *url, const char *credit)
{
    snprintf(c->title, sizeof c->title, "%s", title);
    snprintf(c->artist, sizeof c->artist, "%s", artist);
    if (url[0]) snprintf(c->url[c->nurl++], CREDIT_URL, "%s", url);
    if (credit[0]) snprintf(c->lines[c->nlines++], CREDIT_LINE, "%s", credit);
}

bool theme_songlib_track_credit(const SongLib *lib, s32 game, const char *id, CreditCard *out)
{
    const SongLibTrack *t = game >= 0 && game < MGAME_COUNT ? lib_track(lib, game, id) : NULL;
    if (!t || (!t->url[0] && !t->credit[0])) return false;
    credit_text(out, t->title, t->artist, t->url, t->credit);
    return true;
}

static bool same_text(const char *a, const char *b)   // (SessionSong text is capitalised and cut: compare that way)
{
    char x[THEME_SONG_STR], y[THEME_SONG_STR];
    theme_song_text(a, x, sizeof x);
    theme_song_text(b, y, sizeof y);
    return !strcmp(x, y);
}

bool theme_songlib_song_credit(const SongLib *lib, const char *title, const char *artist, CreditCard *out)
{
    for (s32 i = 0; lib && title && title[0] && i < lib->nsongs; i++) {
        const SongLibSong *s = &lib->songs[i];
        if ((!s->url[0] && !s->credit[0]) || !same_text(s->title, title) || !same_text(s->artist, artist ? artist : "")) continue;
        credit_text(out, s->title, s->artist, s->url, s->credit);
        return true;
    }
    return false;
}
