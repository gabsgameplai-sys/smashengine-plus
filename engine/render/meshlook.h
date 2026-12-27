// meshlook.h — the per-game look (FRONTEND §3.13 "The look studio", research/ui/look_studio.md "The game look"): a set of
// knobs per game that changes how that game's fighters look, in the match (the model pass: models.c's fighters' view and
// mesh_gl.c's grade) and in the baked portraits (bakedart.c's game-lit composite). Saved in data/css/look.toml under
// [game.<game>] tables (css/look.c reads and writes them through the functions here).
//
// Presentation only: nothing here enters the sim, the session or netplay. A key left unset keeps today's look exactly
// (no grade in the shader, every light gain x 1).
//
// Pure C, no GL: the file's parse and write are tested headless (app/tests/look.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GAME_LOOK_GAMES 5   // ManifestGame order: SSB64, Melee, Brawl, Smash 4, Ultimate
extern const char *const kGameLookGameKeys[GAME_LOOK_GAMES];    // "ssb64", "melee", "brawl", "sm4sh", "ultimate"
extern const char *const kGameLookGameLabels[GAME_LOOK_GAMES];  // "SSB64", "Melee", ...

// One game's look. The grade runs last over the shaded colour (gamma space in, gamma space out): exposure and white
// balance in linear light, the saturation as OKLab chroma, then levels (black, white), gamma and contrast about mid grey.
typedef struct GameLookG {
    f32 exposure, contrast, gamma, saturation, temperature, tint, black, white;   // the grade
    f32 key, ambient, ambient_color[3], rim, rim_color[3], spec, ao, wrap;          // the light
    f32 lut, lut_gain;             // Ultimate: the stage's colour LUT's strength (0 off .. 1 the game's) and a gain before it
    f32 time;                      // Smash 4: light.bin's tick (-1: the match's own tick; the portraits' 400)
    u32 set;                       // bit per key (kGameLookKeys order)
} GameLookG;
typedef struct GameLook { GameLookG g[GAME_LOOK_GAMES]; } GameLook;

enum { GLK_F, GLK_C };   // float, colour (3 floats)
enum { GLK_GRADE, GLK_LIGHT, GLK_GAME };   // the studio's sections
typedef struct GameLookKey {
    const char *name;
    u8 type, section;
    size_t off;                    // in GameLookG
    f32 def, lo, hi;               // a colour's default is white
    u8 games;                      // bit per game it applies to (the studio shows only those)
    const char *help;
} GameLookKey;
extern const GameLookKey kGameLookKeys[];
extern const s32 kGameLookKeyCount;

void game_look_default(GameLook *l);
void game_look_default_g(GameLookG *g);
s32 game_look_find(const char *name);
static inline bool game_look_is_set(const GameLookG *g, s32 k) { return (g->set >> k & 1u) != 0; }
void game_look_reset_key(GameLookG *g, s32 k);
bool game_look_equal(const GameLook *a, const GameLook *b);
// A game's table: its key from the TOML table name "game.<key>", -1 none.
s32 game_look_game(const char *table);
// One "key = value" line of game g's table: false on an unknown key or a bad value (nothing changed then).
bool game_look_parse_kv(GameLook *l, s32 g, const char *key, const char *val);
// The tables of the set keys ("[game.ssb64]\nkey = value\n..."), appended by the caller (malloc'd; NULL when none set).
char *game_look_write(const GameLook *l);

// The current look: the look file's (loaded with the select screen's look at start: cssview), or the look studio's edits.
// The match renderer and the portraits read it every frame; gen changes whenever it does.
const GameLook *game_look_current(void);
void game_look_set_current(const GameLook *l);
u64 game_look_gen(void);

// The shader's side (mesh_gl.c mesh_set_look, bakedart.c's game-lit composite): the grade and the per-pixel light factors.
typedef struct MeshLook {
    bool on;                       // false: none of it (the shaders skip the grade: today's pixels)
    f32 grade[4];                  // exposure, black, white, gamma
    f32 grade2[4];                 // contrast, saturation, 0, 0
    f32 wb[3];                     // white balance gains (linear)
    f32 light[4];                  // RM_PIXEL: x specular, x rim, x occlusion strength, + wrap
    f32 rim_col[3];                // x the rim's colour
    f32 lut[2];                    // the gain before the LUT, x its strength
} MeshLook;
void game_look_mesh(const GameLookG *g, MeshLook *out);

// The grade in GLSL (both the model pass's fragment shader and the portraits' composite): uniforms u_lkg (exposure,
// black, white, gamma), u_lkh (contrast, saturation), u_lkw (white balance); lk_grade(c) of a gamma-space colour.
#define MESHLOOK_GLSL                                                                                                      \
    "uniform vec4 u_lkg, u_lkh;\n"                                                                                         \
    "uniform vec3 u_lkw;\n"                                                                                                \
    "vec3 lk_lin(vec3 c) { c = max(c, vec3(0.0)); return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c)); }\n" \
    "vec3 lk_srgb(vec3 c) { c = max(c, vec3(0.0)); return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c)); }\n" \
    "vec3 lk_grade(vec3 c) {\n"                                                                                            \
    "    vec3 l = lk_lin(c) * u_lkw * u_lkg.x;\n"                                                                          \
    "    if (u_lkh.y != 1.0) {\n"                                                                                          \
    "        vec3 lms = pow(max(vec3(dot(l, vec3(0.4122214708, 0.5363325363, 0.0514459929)), dot(l, vec3(0.2119034982, 0.6806995451, 0.1073969566)),\n" \
    "                                dot(l, vec3(0.0883024619, 0.2817188376, 0.6299787005))), vec3(0.0)), vec3(1.0 / 3.0));\n" \
    "        vec3 lab = vec3(dot(lms, vec3(0.2104542553, 0.7936177850, -0.0040720468)), dot(lms, vec3(1.9779984951, -2.4285922050, 0.4505937099)),\n" \
    "                        dot(lms, vec3(0.0259040371, 0.7827717662, -0.8086757660)));\n"                                \
    "        lab.yz *= u_lkh.y;\n"                                                                                         \
    "        vec3 k = vec3(lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z, lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z,\n" \
    "                      lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z);\n"                                       \
    "        k = k * k * k;\n"                                                                                             \
    "        l = vec3(dot(k, vec3(4.0767416621, -3.3077115913, 0.2309699292)), dot(k, vec3(-1.2684380046, 2.6097574011, -0.3413193665)),\n" \
    "                 dot(k, vec3(-0.0041960863, -0.7034186147, 1.7076127010)));\n"                                        \
    "    }\n"                                                                                                              \
    "    vec3 s = lk_srgb(l);\n"                                                                                           \
    "    s = clamp((s - u_lkg.y) / max(u_lkg.z - u_lkg.y, 1e-3), 0.0, 1.0);\n"                                             \
    "    s = pow(s, vec3(1.0 / max(u_lkg.w, 1e-3)));\n"                                                                    \
    "    return clamp((s - 0.5) * u_lkh.x + 0.5, 0.0, 1.0);\n"                                                             \
    "}\n"

// The overlay's hue rotation (mesh.h MeshOverlay.hue) in GLSL, after MESHLOOK_GLSL (it uses lk_lin / lk_srgb): the colour into OKLab, its
// chroma plane turned by `ang`, scaled up and a wash of the turned hue's own colour added (so a grey or white body takes the hue too), mixed
// in by `amt`, back to a gamma-space colour.
#define MESH_HUE_GLSL                                                                                                      \
    "vec3 ov_hue(vec3 c, float ang, float amt) {\n"                                                                        \
    "    vec3 l = lk_lin(c);\n"                                                                                            \
    "    vec3 lms = pow(max(vec3(dot(l, vec3(0.4122214708, 0.5363325363, 0.0514459929)), dot(l, vec3(0.2119034982, 0.6806995451, 0.1073969566)),\n" \
    "                            dot(l, vec3(0.0883024619, 0.2817188376, 0.6299787005))), vec3(0.0)), vec3(1.0 / 3.0));\n" \
    "    vec3 lab = vec3(dot(lms, vec3(0.2104542553, 0.7936177850, -0.0040720468)), dot(lms, vec3(1.9779984951, -2.4285922050, 0.4505937099)),\n" \
    "                    dot(lms, vec3(0.0259040371, 0.7827717662, -0.8086757660)));\n"                                    \
    "    vec2 r = vec2(cos(ang), sin(ang));\n"                                                                            \
    "    vec2 ab = vec2(lab.y * r.x - lab.z * r.y, lab.y * r.y + lab.z * r.x) * 1.35 + r * (0.13 * min(lab.x * 1.6, 1.0));\n" \
    "    lab.yz = mix(lab.yz, ab, clamp(amt, 0.0, 1.0));\n"                                                               \
    "    vec3 k = vec3(lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z, lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z,\n" \
    "                  lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z);\n"                                           \
    "    k = k * k * k;\n"                                                                                                 \
    "    l = vec3(dot(k, vec3(4.0767416621, -3.3077115913, 0.2309699292)), dot(k, vec3(-1.2684380046, 2.6097574011, -0.3413193665)),\n" \
    "             dot(k, vec3(-0.0041960863, -0.7034186147, 1.7076127010)));\n"                                            \
    "    return clamp(lk_srgb(l), 0.0, 1.0);\n"                                                                            \
    "}\n"

// The reference light a game's portraits are lit with (bakedart.c's game-lit composite): its fighters' light on its
// reference stage (Battlefield; Dream Land for SSB64) as the match renderer builds it (models.c models_game_light).
// World space; colours as the model pass takes them (the stage gains in).
enum { GAME_LIGHT_N64, GAME_LIGHT_GX, GAME_LIGHT_SM4SH, GAME_LIGHT_ULT };
#define GAME_LIGHT_MAX 4
#define GAME_LIGHT_S4_SAMPLES 96   // Smash 4's day cycle sampled (the time key)
#define GAME_LIGHT_VERSION 1u
typedef struct GameLightSet {
    u32 n;
    f32 dir[GAME_LIGHT_MAX][3], col[GAME_LIGHT_MAX][3];   // toward the light (unit), colour
    f32 spec_dir[3], spec_col[3];                         // GX: the highlight's light (black: none)
    f32 ambient[3];
    f32 amb_sky[3], amb_ground[3], fres_sky[3], fres_ground[3];   // Smash 4
} GameLightSet;
typedef struct GameLight {
    u32 version;
    u8 model;                      // GAME_LIGHT_*
    u8 ok, lut_ok, _pad;
    GameLightSet set;              // the reference (Smash 4: at tick 400)
    f32 sh[3][4], rim_scene[4];    // Ultimate: the ambient probes' L1 harmonics (x, y, z, constant), the scene's rim
    f32 s4_period;                 // Smash 4: the light cycle's length in ticks (0: no cycle)
    GameLightSet s4[GAME_LIGHT_S4_SAMPLES];
    u8 lut[16 * 16 * 16 * 3];      // Ultimate: the stage's grading LUT
} GameLight;
// The set at a Smash 4 tick (the samples, linear between, looping); the reference set otherwise.
void game_light_at(const GameLight *l, f32 tick, GameLightSet *out);

#ifdef __cplusplus
}
#endif
