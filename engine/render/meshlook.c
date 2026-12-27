// meshlook.c — the per-game look's keys, its [game.<game>] tables, the current look and its shader side (meshlook.h).
// Pure C, no GL.
#include "meshlook.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const kGameLookGameKeys[GAME_LOOK_GAMES] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
const char *const kGameLookGameLabels[GAME_LOOK_GAMES] = { "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };

#define O(f) offsetof(GameLookG, f)
#define ALL 0x1F
#define S4U 0x18   // Smash 4 and Ultimate (the per-pixel games)
// The defaults change nothing: x 1, + 0, white.
const GameLookKey kGameLookKeys[] = {
    { "exposure", GLK_F, GLK_GRADE, O(exposure), 1.0F, 0.25F, 4.0F, ALL, "x the light (linear), after the shading" },
    { "contrast", GLK_F, GLK_GRADE, O(contrast), 1.0F, 0.0F, 2.0F, ALL, "contrast about mid grey" },
    { "gamma", GLK_F, GLK_GRADE, O(gamma), 1.0F, 0.3F, 3.0F, ALL, "gamma (> 1 lifts the mid tones)" },
    { "saturation", GLK_F, GLK_GRADE, O(saturation), 1.0F, 0.0F, 2.5F, ALL, "x the chroma (OKLab)" },
    { "temperature", GLK_F, GLK_GRADE, O(temperature), 0.0F, -1.0F, 1.0F, ALL, "white balance: - cooler (blue) .. + warmer (amber)" },
    { "tint", GLK_F, GLK_GRADE, O(tint), 0.0F, -1.0F, 1.0F, ALL, "white balance: - green .. + magenta" },
    { "black", GLK_F, GLK_GRADE, O(black), 0.0F, 0.0F, 0.5F, ALL, "levels: the input black point" },
    { "white", GLK_F, GLK_GRADE, O(white), 1.0F, 0.5F, 1.0F, ALL, "levels: the input white point" },
    { "key", GLK_F, GLK_LIGHT, O(key), 1.0F, 0.0F, 3.0F, ALL, "x the directional lights (SSB64's one light, the GameCube/Wii channel lights, light.bin's, LightChr)" },
    { "ambient", GLK_F, GLK_LIGHT, O(ambient), 1.0F, 0.0F, 3.0F, ALL, "x the ambient (the channel ambient, Smash 4's hemisphere, Ultimate's probes): the shadow side" },
    { "ambient_color", GLK_C, GLK_LIGHT, O(ambient_color), 1.0F, 0.0F, 1.0F, ALL, "x the ambient's colour (white: the stage's own)" },
    { "rim", GLK_F, GLK_LIGHT, O(rim), 1.0F, 0.0F, 4.0F, S4U, "x the rim (Smash 4's fresnel hemisphere, Ultimate's scene rim)" },
    { "rim_color", GLK_C, GLK_LIGHT, O(rim_color), 1.0F, 0.0F, 1.0F, S4U, "x the rim's colour" },
    { "spec", GLK_F, GLK_LIGHT, O(spec), 1.0F, 0.0F, 4.0F, 0x1E, "x the highlights (GX specular lights, the per-pixel games' GGX and reflections; the portraits' highlight layer)" },
    { "ao", GLK_F, GLK_LIGHT, O(ao), 1.0F, 0.0F, 2.0F, S4U, "x how much the occlusion darkens (Ultimate's PRM, Smash 4's maps; the portraits' baked AO)" },
    { "wrap", GLK_F, GLK_LIGHT, O(wrap), 0.0F, -0.5F, 1.0F, ALL, "+ the diffuse wrap: a softer terminator, a lighter shadow side (- harder)" },
    { "lut", GLK_F, GLK_GAME, O(lut), 1.0F, 0.0F, 1.0F, 0x10, "the stage's colour grading LUT: 0 off .. 1 the game's" },
    { "lut_gain", GLK_F, GLK_GAME, O(lut_gain), 1.0F, 0.5F, 2.0F, 0x10, "x the colour going into the LUT (the post's exposure)" },
    { "time", GLK_F, GLK_GAME, O(time), -1.0F, -1.0F, 7200.0F, 0x08,
      "light.bin's tick: -1 follows the match (the portraits: 400, a match's start); else a fixed time of the stage's day" },
};
const s32 kGameLookKeyCount = (s32)(sizeof kGameLookKeys / sizeof kGameLookKeys[0]);
_Static_assert(sizeof kGameLookKeys / sizeof kGameLookKeys[0] <= 32, "GameLookG.set holds a bit per key");

static void key_default(GameLookG *g, const GameLookKey *k)
{
    f32 *p = (f32 *)((char *)g + k->off);
    p[0] = k->def;
    if (k->type == GLK_C) p[1] = p[2] = k->def;
}

void game_look_default_g(GameLookG *g)
{
    memset(g, 0, sizeof *g);
    for (s32 i = 0; i < kGameLookKeyCount; i++) key_default(g, &kGameLookKeys[i]);
}

void game_look_default(GameLook *l)
{
    for (s32 g = 0; g < GAME_LOOK_GAMES; g++) game_look_default_g(&l->g[g]);
}

s32 game_look_find(const char *name)
{
    for (s32 i = 0; i < kGameLookKeyCount; i++)
        if (!strcmp(kGameLookKeys[i].name, name)) return i;
    return -1;
}

void game_look_reset_key(GameLookG *g, s32 k)
{
    if (k < 0 || k >= kGameLookKeyCount) return;
    key_default(g, &kGameLookKeys[k]);
    g->set &= ~(1u << k);
}

static size_t key_bytes(const GameLookKey *k) { return sizeof(f32) * (k->type == GLK_C ? 3u : 1u); }

bool game_look_equal(const GameLook *a, const GameLook *b)
{
    for (s32 g = 0; g < GAME_LOOK_GAMES; g++) {
        const GameLookG *x = &a->g[g], *y = &b->g[g];
        if (x->set != y->set) return false;
        for (s32 i = 0; i < kGameLookKeyCount; i++) {
            const GameLookKey *k = &kGameLookKeys[i];
            if (game_look_is_set(x, i) && memcmp((const char *)x + k->off, (const char *)y + k->off, key_bytes(k))) return false;
        }
    }
    return true;
}

s32 game_look_game(const char *table)
{
    if (strncmp(table, "game.", 5)) return -1;
    for (s32 g = 0; g < GAME_LOOK_GAMES; g++)
        if (!strcmp(table + 5, kGameLookGameKeys[g])) return g;
    return -1;
}

static const char *ws(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static bool num(const char **s, f32 *out)
{
    char *e;
    errno = 0;
    float v = strtof(*s, &e);
    if (e == *s || errno) return false;
    *out = v, *s = e;
    return true;
}

bool game_look_parse_kv(GameLook *l, s32 g, const char *key, const char *val)
{
    const s32 i = game_look_find(key);
    if (g < 0 || g >= GAME_LOOK_GAMES || i < 0) return false;
    const GameLookKey *k = &kGameLookKeys[i];
    f32 t[3];
    const char *s = ws(val);
    if (k->type == GLK_F) {
        if (!num(&s, &t[0]) || *ws(s)) return false;
    } else if (*s == '"') {   // "#rrggbb"
        const char *e = strchr(s + 1, '"');
        if (!e || *ws(e + 1) || e - s - 1 != 7 || s[1] != '#') return false;
        u32 v = 0;
        for (s32 j = 2; j < 8; j++) {
            char ch = s[j];
            u32 d = ch >= '0' && ch <= '9' ? (u32)(ch - '0') : ch >= 'a' && ch <= 'f' ? (u32)(ch - 'a' + 10) : ch >= 'A' && ch <= 'F' ? (u32)(ch - 'A' + 10) : 99;
            if (d > 15) return false;
            v = v << 4 | d;
        }
        t[0] = (f32)((v >> 16) & 255) / 255.0F, t[1] = (f32)((v >> 8) & 255) / 255.0F, t[2] = (f32)(v & 255) / 255.0F;
    } else if (*s == '[') {   // [r, g, b]
        s++;
        for (s32 j = 0; j < 3; j++) {
            s = ws(s);
            if (!num(&s, &t[j])) return false;
            s = ws(s);
            if (j < 2 && *s++ != ',') return false;
        }
        s = ws(s);
        if (*s == ',') s = ws(s + 1);
        if (*s != ']' || *ws(s + 1)) return false;
    } else {
        return false;
    }
    memcpy((char *)&l->g[g] + k->off, t, key_bytes(k));
    l->g[g].set |= 1u << i;
    return true;
}

typedef struct Buf { char *p; size_t n, cap; } Buf;
static void put(Buf *b, const char *fmt, ...)
{
    va_list ap, aq;
    va_start(ap, fmt);
    va_copy(aq, ap);
    int m = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (m >= 0 && b->n + (size_t)m + 1 > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 512;
        while (c < b->n + (size_t)m + 1) c *= 2;
        char *q = realloc(b->p, c);
        if (q) b->p = q, b->cap = c;
    }
    if (m >= 0 && b->n + (size_t)m + 1 <= b->cap) {
        vsnprintf(b->p + b->n, (size_t)m + 1, fmt, aq);
        b->n += (size_t)m;
    }
    va_end(aq);
}

// The shortest decimal that reads back as the same float.
static void shortest(char *t, size_t n, f32 v)
{
    for (int p = 1; p <= 9; p++) {
        snprintf(t, n, "%.*g", p, (double)v);
        if (strtof(t, NULL) == v) return;
    }
}

static u32 c8(f32 v) { return (u32)((v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v) * 255.0F + 0.5F); }

char *game_look_write(const GameLook *l)
{
    Buf b = { 0 };
    for (s32 g = 0; g < GAME_LOOK_GAMES; g++) {
        const GameLookG *x = &l->g[g];
        if (!x->set) continue;
        put(&b, "\n[game.%s]\n", kGameLookGameKeys[g]);
        for (s32 i = 0; i < kGameLookKeyCount; i++) {
            const GameLookKey *k = &kGameLookKeys[i];
            if (!game_look_is_set(x, i)) continue;
            const f32 *p = (const f32 *)((const char *)x + k->off);
            if (k->type == GLK_C) {
                put(&b, "%s = \"#%02x%02x%02x\"\n", k->name, c8(p[0]), c8(p[1]), c8(p[2]));
            } else {
                char t[32];
                shortest(t, sizeof t, p[0]);
                put(&b, "%s = %s\n", k->name, t);
            }
        }
    }
    return b.p;
}

static GameLook s_cur;
static bool s_cur_init;
static u64 s_gen = 1;

const GameLook *game_look_current(void)
{
    if (!s_cur_init) game_look_default(&s_cur), s_cur_init = true;
    return &s_cur;
}

void game_look_set_current(const GameLook *l)
{
    GameLook d;
    if (!l) game_look_default(&d), l = &d;
    if (s_cur_init && game_look_equal(&s_cur, l)) return;
    s_cur = *l;
    s_cur_init = true;
    s_gen++;
}

u64 game_look_gen(void) { return s_gen; }

// The keys the shaders apply (the rest scale the view's lights on the CPU: key, ambient, ambient_color, time).
#define SHADER_KEYS 0x3F8FFu   // exposure..white, rim, rim_color, spec, ao, wrap, lut, lut_gain

void game_look_mesh(const GameLookG *g, MeshLook *o)
{
    memset(o, 0, sizeof *o);
    o->on = (g->set & SHADER_KEYS) != 0;
    o->grade[0] = g->exposure, o->grade[1] = g->black, o->grade[2] = g->white, o->grade[3] = g->gamma;
    o->grade2[0] = g->contrast, o->grade2[1] = g->saturation;
    // white balance: amber against blue, magenta against green, at the same luminance
    f32 r = 1.0F + 0.3F * g->temperature + 0.1F * g->tint, gg = 1.0F - 0.25F * g->tint, b = 1.0F - 0.3F * g->temperature + 0.1F * g->tint;
    f32 y = 0.2126F * r + 0.7152F * gg + 0.0722F * b;
    if (y < 1e-3F) y = 1e-3F;
    o->wb[0] = r / y, o->wb[1] = gg / y, o->wb[2] = b / y;
    o->light[0] = g->spec, o->light[1] = g->rim, o->light[2] = g->ao, o->light[3] = g->wrap;
    memcpy(o->rim_col, g->rim_color, sizeof o->rim_col);
    o->lut[0] = g->lut_gain, o->lut[1] = g->lut;
}

static void set_lerp(const GameLightSet *a, const GameLightSet *b, f32 t, GameLightSet *o)
{
    *o = *a;
    const f32 *pa = (const f32 *)&a->dir[0][0], *pb = (const f32 *)&b->dir[0][0];
    f32 *po = (f32 *)&o->dir[0][0];
    const size_t nf = (sizeof *a - offsetof(GameLightSet, dir)) / sizeof(f32);
    for (size_t i = 0; i < nf; i++) po[i] = pa[i] + (pb[i] - pa[i]) * t;
    if (b->n > o->n) o->n = b->n;
}

void game_light_at(const GameLight *l, f32 tick, GameLightSet *out)
{
    if (l->model != GAME_LIGHT_SM4SH || l->s4_period <= 0.0F || tick < 0.0F) {
        *out = l->set;
        return;
    }
    f32 x = tick / l->s4_period;
    x -= (f32)(s64)x;
    x *= (f32)GAME_LIGHT_S4_SAMPLES;
    s32 i = (s32)x;
    if (i >= GAME_LIGHT_S4_SAMPLES) i = GAME_LIGHT_S4_SAMPLES - 1;
    set_lerp(&l->s4[i], &l->s4[(i + 1) % GAME_LIGHT_S4_SAMPLES], x - (f32)i, out);
}
