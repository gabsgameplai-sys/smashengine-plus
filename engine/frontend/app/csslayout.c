// csslayout.c — see csslayout.h.
#include "csslayout.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "manifest.h"
#include "sm_path.h"

typedef struct FrameSet {
    CssFrame all;                  // the table's (frame_*)
    s32 n;
    char id[CSS_FRAME_FIGHTERS][40];
    CssFrame f[CSS_FRAME_FIGHTERS];
    CssFrame hex[CSS_FRAME_FIGHTERS];   // the fighter's framing in the hexagon window (hex_zoom, hex_x, hex_y)
    CssWingHex wh;                 // the table's wing_frame, hex_size, hex_zoom
} FrameSet;

static struct {
    char path[1024];
    s32 n;
    u32 games[CSS_TUNE_MAX];
    CssTune t[CSS_TUNE_MAX];
    FrameSet fr[CSS_TUNE_MAX];
    u32 gen;
} L;

const char *const kCssTeamPlaces[CSS_TEAM_PLACES] = { "partner", "poke_a", "poke_b", "trainer" };
static struct {
    u32 set[MGAME_COUNT];          // bit per place
    f32 v[MGAME_COUNT][CSS_TEAM_PLACES][4];
    u32 gen;
} T;
static const char *const kTeamAxes[4] = { "x", "y", "z", "yaw" };

static const CssFrame kNoFrame = { 1.0F, 0.0F, 0.0F };
static bool frame_is_id(const CssFrame *f) { return f->zoom == 1.0F && f->x == 0.0F && f->y == 0.0F; }

// A game set's default framing: zoom 0.8 with one or two games (the level rows' taller cells), else none.
static CssFrame frame_default(u32 games)
{
    s32 n = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++) n += (s32)((games >> g) & 1u);
    CssFrame f = kNoFrame;
    if (n >= 1 && n <= CSS_LAT_FLAT_GAMES) f.zoom = CSS_FRAME_FLAT_ZOOM;
    return f;
}
static bool frame_eq(const CssFrame *a, const CssFrame *b) { return a->zoom == b->zoom && a->x == b->x && a->y == b->y; }
static const CssWingHex kWingHexDefault = { false, CSS_WING_HEX_SIZE, CSS_WING_HEX_ZOOM };
static void fs_init(FrameSet *fs, u32 games)
{
    memset(fs, 0, sizeof *fs);
    fs->all = frame_default(games);
    fs->wh = kWingHexDefault;
}

static const struct { const char *key; size_t off; } kKeys[] = {
    { "aspect", offsetof(CssTune, aspect) }, { "r_max", offsetof(CssTune, r_max) },   { "wing_h", offsetof(CssTune, wing_h) },
    { "span0", offsetof(CssTune, span0) },   { "span1", offsetof(CssTune, span1) },   { "area_h", offsetof(CssTune, area_h) },
    { "center", offsetof(CssTune, center) }, { "tilt", offsetof(CssTune, tilt) },   { "wing_view_h", offsetof(CssTune, wing_view_h) },
    { "labels", offsetof(CssTune, labels) }, { "bottom_h", offsetof(CssTune, bottom_h) }, { "spread", offsetof(CssTune, spread) },
    { "mii_slow", offsetof(CssTune, mii_slow) },
};
#define NKEYS ((s32)(sizeof kKeys / sizeof kKeys[0]))

static void hand_over(void) { css_tune_set(L.games, L.t, L.n); }

void csslayout_name(u32 games, char *out, size_t n)
{
    size_t k = 0;
    out[0] = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if ((games >> g) & 1u) k += (size_t)snprintf(out + k, k < n ? n - k : 0, "%s%s", k ? "+" : "", kManifestGameKeys[g]);
}

static u32 parse_games(const char *s)
{
    u32 m = 0;
    char buf[128];
    snprintf(buf, sizeof buf, "%s", s);
    for (char *t = strtok(buf, "+ \t\""); t; t = strtok(NULL, "+ \t\""))
        for (s32 g = 0; g < MGAME_COUNT; g++)
            if (!strcmp(t, kManifestGameKeys[g])) m |= 1u << g;
    return m;
}

bool csslayout_load(const char *path)
{
    if (path) snprintf(L.path, sizeof L.path, "%s", path);
    else snprintf(L.path, sizeof L.path, "%s/css/layout.toml", sm_data_dir());
    L.n = 0;
    L.gen++;
    FILE *f = fopen(L.path, "rb");
    if (!f) {
        hand_over();
        return true;
    }
    char line[512];
    s32 cur = -1, ln = 0, fcur = -1, ftab = -1, team = -1;
    memset(&T.set, 0, sizeof T.set);
    T.gen++;
    bool ok = true;
    while (fgets(line, sizeof line, f)) {
        ln++;
        char *h = strchr(line, '#');
        if (h) *h = 0;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '\n' || *p == '\r') continue;
        if (*p == '[') {
            char *e = strchr(p, ']');
            if (!e) { SDL_Log("csslayout: %s:%d: a table without ']'", L.path, ln); ok = false; continue; }
            *e = 0;
            char *dot = strchr(p + 1, '.');
            if (dot) *dot = 0;
            team = -1;
            if (dot && !strcmp(p + 1, "team")) {   // [team.<game>]: the 3D preview's team places in that game
                cur = -1, fcur = -1;
                for (s32 g = 0; g < MGAME_COUNT; g++)
                    if (!strcmp(dot + 1, kManifestGameKeys[g])) team = g;
                if (team < 0) SDL_Log("csslayout: %s:%d: [team.%s] names no game", L.path, ln, dot + 1), ok = false;
                continue;
            }
            const u32 m = parse_games(p + 1);
            cur = -1, fcur = -1;
            if (dot && m) {   // [games.fighter]: one fighter's framing in that table (made if it isn't there yet)
                s32 t = 0;
                while (t < L.n && L.games[t] != m) t++;
                if (t == L.n && L.n < CSS_TUNE_MAX) L.games[L.n] = m, css_tune_default_for(m, &L.t[L.n]), fs_init(&L.fr[L.n], m), L.n++;
                FrameSet *fs = t < L.n ? &L.fr[t] : NULL;
                if (fs && fs->n < CSS_FRAME_FIGHTERS) {
                    fcur = fs->n++;
                    snprintf(fs->id[fcur], sizeof fs->id[0], "%s", dot + 1);
                    fs->f[fcur] = fs->hex[fcur] = kNoFrame;
                    ftab = t;
                }
                continue;
            }
            if (!m) { SDL_Log("csslayout: %s:%d: [%s] names no game", L.path, ln, p + 1); ok = false; continue; }
            if (L.n >= CSS_TUNE_MAX) continue;
            for (cur = 0; cur < L.n && L.games[cur] != m; cur++) {}
            if (cur == L.n) {
                L.n++;
                L.games[cur] = m;
                css_tune_default_for(m, &L.t[cur]);
                fs_init(&L.fr[cur], m);
            }
            continue;
        }
        char key[64];
        float v;
        {   // wing_frame = "hex" | "stand" (the one string key)
            char sv[16];
            if (cur >= 0 && fcur < 0 && sscanf(p, " wing_frame = \"%15[a-z]\"", sv) == 1) {
                if (!strcmp(sv, "hex") || !strcmp(sv, "stand")) L.fr[cur].wh.hex = sv[0] == 'h';
                else SDL_Log("csslayout: %s:%d: wing_frame \"%s\" (hex or stand)", L.path, ln, sv);
                continue;
            }
        }
        if (sscanf(p, " %63[a-z_0-9] = %f", key, &v) != 2) continue;
        if (team >= 0) {   // a team place's axis: <place>_<x|y|z|yaw>
            bool known = false;
            for (s32 q = 0; q < CSS_TEAM_PLACES && !known; q++) {
                const size_t n = strlen(kCssTeamPlaces[q]);
                if (strncmp(key, kCssTeamPlaces[q], n) || key[n] != '_') continue;
                for (s32 a = 0; a < 4 && !known; a++)
                    if (!strcmp(key + n + 1, kTeamAxes[a])) {
                        if (!(T.set[team] >> q & 1u)) memset(T.v[team][q], 0, sizeof T.v[team][q]);
                        T.v[team][q][a] = v, T.set[team] |= 1u << q, known = true;
                    }
            }
            if (!known) SDL_Log("csslayout: %s:%d: unknown team key %s", L.path, ln, key);
            continue;
        }
        if (fcur >= 0 && ftab >= 0) {   // a fighter's framing
            CssFrame *f = &L.fr[ftab].f[fcur], *hf = &L.fr[ftab].hex[fcur];
            if (!strcmp(key, "zoom")) f->zoom = v;
            else if (!strcmp(key, "x")) f->x = v;
            else if (!strcmp(key, "y")) f->y = v;
            else if (!strcmp(key, "hex_zoom")) hf->zoom = v;
            else if (!strcmp(key, "hex_x")) hf->x = v;
            else if (!strcmp(key, "hex_y")) hf->y = v;
            else SDL_Log("csslayout: %s:%d: unknown key %s (zoom, x, y, hex_zoom, hex_x, hex_y)", L.path, ln, key);
            continue;
        }
        if (cur < 0) continue;
        if (!strcmp(key, "hex_size")) {
            L.fr[cur].wh.size = v;
            continue;
        }
        if (!strcmp(key, "hex_zoom")) {
            L.fr[cur].wh.zoom = v;
            continue;
        }
        if (!strcmp(key, "frame_zoom") || !strcmp(key, "frame_x") || !strcmp(key, "frame_y")) {
            CssFrame *f = &L.fr[cur].all;
            if (key[6] == 'z') f->zoom = v;
            else if (key[6] == 'x') f->x = v;
            else f->y = v;
            continue;
        }
        bool known = false;
        for (s32 k = 0; k < NKEYS; k++)
            if (!strcmp(key, kKeys[k].key)) *(f32 *)((u8 *)&L.t[cur] + kKeys[k].off) = v, known = true;
        if (!known) SDL_Log("csslayout: %s:%d: unknown key %s", L.path, ln, key);
    }
    fclose(f);
    hand_over();
    SDL_Log("csslayout: %d layout tunes from %s", (int)L.n, L.path);
    return ok;
}

const char *csslayout_path(void) { return L.path; }

bool csslayout_save(void)
{
    if (!L.path[0]) snprintf(L.path, sizeof L.path, "%s/css/layout.toml", sm_data_dir());
    FILE *f = fopen(L.path, "wb");
    if (!f) return false;
    fprintf(f, "# layout.toml — the select screen's layout tunes by game set (engine/frontend/app/csslayout.h; the pose studio's layout lab\n"
               "# writes it). One table per set of games, their keys joined by \"+\"; a key left out keeps its default.\n");
    for (s32 i = 0; i < L.n; i++) {
        char name[96];
        CssTune d;
        css_tune_default_for(L.games[i], &d);   // (a key at its set's default is left out)
        csslayout_name(L.games[i], name, sizeof name);
        fprintf(f, "\n[%s]\n", name);
        for (s32 k = 0; k < NKEYS; k++) {
            const f32 v = *(const f32 *)((const u8 *)&L.t[i] + kKeys[k].off), dv = *(const f32 *)((const u8 *)&d + kKeys[k].off);
            if (v != dv) fprintf(f, "%s = %g\n", kKeys[k].key, (double)v);
        }
        const CssFrame *a = &L.fr[i].all, fd = frame_default(L.games[i]);
        if (a->zoom != fd.zoom) fprintf(f, "frame_zoom = %g\n", (double)a->zoom);
        if (a->x != fd.x) fprintf(f, "frame_x = %g\n", (double)a->x);
        if (a->y != fd.y) fprintf(f, "frame_y = %g\n", (double)a->y);
        const CssWingHex *wh = &L.fr[i].wh;
        if (wh->hex != kWingHexDefault.hex) fprintf(f, "wing_frame = \"%s\"\n", wh->hex ? "hex" : "stand");
        if (wh->size != kWingHexDefault.size) fprintf(f, "hex_size = %g\n", (double)wh->size);
        if (wh->zoom != kWingHexDefault.zoom) fprintf(f, "hex_zoom = %g\n", (double)wh->zoom);
        for (s32 q = 0; q < L.fr[i].n; q++) {
            const CssFrame *g = &L.fr[i].f[q], *h = &L.fr[i].hex[q];
            if (frame_is_id(g) && frame_is_id(h)) continue;
            fprintf(f, "\n[%s.%s]\n", name, L.fr[i].id[q]);
            if (g->zoom != 1.0F) fprintf(f, "zoom = %g\n", (double)g->zoom);
            if (g->x != 0.0F) fprintf(f, "x = %g\n", (double)g->x);
            if (g->y != 0.0F) fprintf(f, "y = %g\n", (double)g->y);
            if (h->zoom != 1.0F) fprintf(f, "hex_zoom = %g\n", (double)h->zoom);
            if (h->x != 0.0F) fprintf(f, "hex_x = %g\n", (double)h->x);
            if (h->y != 0.0F) fprintf(f, "hex_y = %g\n", (double)h->y);
        }
    }
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!T.set[g]) continue;
        fprintf(f, "\n[team.%s]\n", kManifestGameKeys[g]);
        for (s32 q = 0; q < CSS_TEAM_PLACES; q++)
            for (s32 a = 0; a < 4 && (T.set[g] >> q & 1u); a++) fprintf(f, "%s_%s = %g\n", kCssTeamPlaces[q], kTeamAxes[a], (double)T.v[g][q][a]);
    }
    fclose(f);
    return true;
}

// --- the team places ------------------------------------------------------------------------------------------------------

u32 csslayout_team_get(s32 game, f32 out[CSS_TEAM_PLACES][4])
{
    if (game < 0 || game >= MGAME_COUNT) return 0;
    for (s32 q = 0; q < CSS_TEAM_PLACES; q++)
        if (T.set[game] >> q & 1u) memcpy(out[q], T.v[game][q], sizeof out[q]);
    return T.set[game];
}

void csslayout_team_put(s32 game, s32 place, const f32 v[4])
{
    if (game < 0 || game >= MGAME_COUNT || place < 0 || place >= CSS_TEAM_PLACES) return;
    if (v) memcpy(T.v[game][place], v, sizeof T.v[game][place]), T.set[game] |= 1u << place;
    else T.set[game] &= ~(1u << place);
    T.gen++;
}

bool csslayout_get(u32 games, CssTune *out)
{
    for (s32 i = 0; i < L.n; i++)
        if (L.games[i] == games) {
            *out = L.t[i];
            return true;
        }
    return false;
}

void csslayout_put(u32 games, const CssTune *t)
{
    s32 i = 0;
    while (i < L.n && L.games[i] != games) i++;
    if (i == L.n) {
        if (L.n >= CSS_TUNE_MAX) return;
        L.n++;
        fs_init(&L.fr[i], games);
    }
    L.games[i] = games, L.t[i] = *t;
    hand_over();
}

void csslayout_remove(u32 games)
{
    for (s32 i = 0; i < L.n; i++)
        if (L.games[i] == games) {
            memmove(&L.games[i], &L.games[i + 1], (size_t)(L.n - i - 1) * sizeof L.games[0]);
            memmove(&L.t[i], &L.t[i + 1], (size_t)(L.n - i - 1) * sizeof L.t[0]);
            memmove(&L.fr[i], &L.fr[i + 1], (size_t)(L.n - i - 1) * sizeof L.fr[0]);
            L.n--;
            L.gen++;
            break;
        }
    hand_over();
}

// --- framing --------------------------------------------------------------------------------------------------------------

static s32 table_of(u32 games)
{
    for (s32 i = 0; i < L.n; i++)
        if (L.games[i] == games) return i;
    return -1;
}

u32 csslayout_frame_gen(void) { return L.gen; }

bool csslayout_frame_get(u32 games, const char *id, CssFrame *out)
{
    *out = id ? kNoFrame : frame_default(games);
    const s32 t = table_of(games);
    if (t < 0) return false;
    if (!id) {
        *out = L.fr[t].all;
        const CssFrame fd = frame_default(games);
        return !frame_eq(out, &fd);
    }
    for (s32 q = 0; q < L.fr[t].n; q++)
        if (!strcmp(L.fr[t].id[q], id)) {
            *out = L.fr[t].f[q];
            return !frame_is_id(out);
        }
    return false;
}

void csslayout_frame(u32 games, const char *id, CssFrame *out)
{
    CssFrame a, b;
    csslayout_frame_get(games, NULL, &a);
    csslayout_frame_get(games, id, &b);
    out->zoom = a.zoom * b.zoom, out->x = a.x + b.x, out->y = a.y + b.y;
}

void csslayout_frame_put(u32 games, const char *id, const CssFrame *f)
{
    s32 t = table_of(games);
    if (t < 0) {
        CssTune d;
        css_tune_default_for(games, &d);
        csslayout_put(games, &d);
        t = table_of(games);
        if (t < 0) return;
    }
    FrameSet *fs = &L.fr[t];
    L.gen++;
    if (!id) {
        fs->all = *f;
        return;
    }
    for (s32 q = 0; q < fs->n; q++)
        if (!strcmp(fs->id[q], id)) {
            fs->f[q] = *f;
            return;
        }
    if (frame_is_id(f) || fs->n >= CSS_FRAME_FIGHTERS) return;
    snprintf(fs->id[fs->n], sizeof fs->id[0], "%s", id);
    fs->hex[fs->n] = kNoFrame;
    fs->f[fs->n++] = *f;
}

// --- the wings' hexagon window ----------------------------------------------------------------------------------------------

// The table for these games, made (with the set's default tune) if there is none; -1 when the table is full.
static s32 table_made(u32 games)
{
    s32 t = table_of(games);
    if (t < 0) {
        CssTune d;
        css_tune_default_for(games, &d);
        csslayout_put(games, &d);
        t = table_of(games);
    }
    return t;
}

void csslayout_wing_hex(u32 games, CssWingHex *out)
{
    const s32 t = table_of(games);
    *out = t >= 0 ? L.fr[t].wh : kWingHexDefault;
    const char *env = SDL_getenv("SM_CSS_WING_FRAME");
    if (env && (!strcmp(env, "hex") || !strcmp(env, "stand"))) out->hex = env[0] == 'h';
}

void csslayout_wing_hex_put(u32 games, const CssWingHex *w)
{
    const s32 t = table_made(games);
    if (t >= 0) L.fr[t].wh = *w;
}

bool csslayout_hex_frame_get(u32 games, const char *id, CssFrame *out)
{
    *out = kNoFrame;
    const s32 t = table_of(games);
    for (s32 q = 0; t >= 0 && id && q < L.fr[t].n; q++)
        if (!strcmp(L.fr[t].id[q], id)) {
            *out = L.fr[t].hex[q];
            return !frame_is_id(out);
        }
    return false;
}

void csslayout_hex_frame_put(u32 games, const char *id, const CssFrame *f)
{
    const s32 t = id ? table_made(games) : -1;
    if (t < 0) return;
    FrameSet *fs = &L.fr[t];
    for (s32 q = 0; q < fs->n; q++)
        if (!strcmp(fs->id[q], id)) {
            fs->hex[q] = *f;
            return;
        }
    if (frame_is_id(f) || fs->n >= CSS_FRAME_FIGHTERS) return;
    snprintf(fs->id[fs->n], sizeof fs->id[0], "%s", id);
    fs->f[fs->n] = kNoFrame;
    fs->hex[fs->n++] = *f;
}
