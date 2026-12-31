// text.c — the character select view's type (css_int.h tx_*): Orbitron for the UI and small text (face 0, the body; a
// different file with tx_set_font, flag.params' font_body), Michroma for titles, Rajdhani Bold for the select screen's fighter
// names (look.h name font "rajdhani_bold"), rasterized with stb_truetype from data/fonts (OFL, with
// their licences). Ported from the former cssmock mockup's text.c, which used SDL_ttf; stb_truetype needs no
// library, so the Windows and web builds get the same type.
//
// Glyphs are rasterized once per (face, size bucket) into a single-channel atlas and drawn as quads in
// colour; a size between buckets draws the next larger one scaled down. The atlas starts over when it
// fills. `h` is the cap height and `y` the top of the capitals; Latin is set in capitals. Without the
// font files tx_ready is false and draw.c keeps the stroke font.
//
// Glyph fallback (FRONTEND §3.12 "Song metadata"): a code point past ASCII that the face lacks (kana, kanji, full-width forms,
// U+2606 and the like, in songs' names) is taken from a fallback font, loaded the first time one is needed and rasterized into
// the same atlas one glyph at a time. The fallback is a font the system already has (macOS Hiragino Sans, Windows Yu Gothic /
// Meiryo, Linux Noto Sans CJK), else a freely licensed one the player drops into data/fonts (Noto Sans JP / CJK, OFL); the next
// in the list loads when the loaded ones lack a code point. Its glyphs are scaled so its capitals' height is the face's and sit
// on the face's baseline, so a mixed line reads at one size. ASCII never looks at it.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "css_int.h"
#include "gfx.h"
#include "text_int.h"
#include "sm_path.h"

// The app's one stb_truetype implementation (lyttext.c and nightterm.c use it through the header).
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "stb_truetype.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

enum { NFACE = 7, NFACE_REQ = 6, FACE_ORBITRON = 2, FACE_NAME = 3, FACE_SUB = 4, FACE_TEXT = 5, FACE_IMPACT = 6, NBUCKET = 13, NCACHE = 1 << 13, MAXQ = 1 << 15 };
// (the body face was Rajdhani SemiBold until the release's UI font, Orbitron: research/ui/ship_plan.md; FACE_ORBITRON stays for
// the look's "orbitron" when the body is set in another file)
static const char *const kFile[NFACE] = { "Orbitron.ttf", "Michroma-Regular.ttf", "Orbitron.ttf", "Rajdhani-Bold.ttf", "Orbitron.ttf", "Rajdhani-Medium.ttf", "Anton-Regular.ttf" };
// (faces 4 and 5 are the shell's subheading and body roles: flag.params font_sub / font_text; face 6 the meme face, loaded on its first use: tx_impact_face)
static char s_file[NFACE][96];   // a face's file chosen at run time (tx_set_font); empty: kFile's
static const f32 kBucket[NBUCKET] = { 10, 13, 16, 20, 25, 32, 40, 50, 64, 80, 100, 128, 160 };   // em size, px

typedef struct Glyph { u32 key; s16 x, y, w, h, ox, oy; f32 adv; } Glyph;   // atlas rect; offset from (pen, baseline)

// The fallback fonts, in order of preference: the system's own, then a drop-in in data/fonts (a bare name below). "\xE3..." is
// Hiragino Sans W4 (ヒラギノ角ゴシック W4: the weight nearest the faces' strokes), whose file name is Japanese.
static const char *const kFallback[] = {
#if defined(__APPLE__)
    "/System/Library/Fonts/\xE3\x83\x92\xE3\x83\xA9\xE3\x82\xAE\xE3\x83\x8E\xE8\xA7\x92\xE3\x82\xB4\xE3\x82\xB7\xE3\x83\x83\xE3\x82\xAF W4.ttc",
    "/System/Library/Fonts/Hiragino Sans GB.ttc",
    "/System/Library/Fonts/PingFang.ttc",
    "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    "/Library/Fonts/Arial Unicode.ttf",
    "/System/Library/Fonts/Apple Symbols.ttf",
#elif defined(_WIN32)
    "%WINDIR%/Fonts/YuGothM.ttc",
    "%WINDIR%/Fonts/meiryo.ttc",
    "%WINDIR%/Fonts/msgothic.ttc",
    "%WINDIR%/Fonts/msyh.ttc",
    "%WINDIR%/Fonts/seguisym.ttf",
#elif !defined(__EMSCRIPTEN__)
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
#endif
    "NotoSansJP-Medium.ttf", "NotoSansJP-Regular.ttf", "NotoSansJP-VariableFont_wght.ttf", "NotoSansCJKjp-Medium.otf",
    "NotoSansCJKjp-Regular.otf", "NotoSansCJK-Medium.ttc", "NotoSansCJK-Regular.ttc",
};
enum { NFALLBACK = (s32)(sizeof kFallback / sizeof kFallback[0]), NFB = 4 };

static struct {
    bool ready;
    u8 *data[NFACE];
    stbtt_fontinfo font[NFACE];
    f32 cap[NFACE];                  // cap height per px of em
    Glyph cache[NCACHE];
    s32 pen_x, pen_y, row_h;         // shelf packer
    TVert q[MAXQ * 6];
    s32 nq;
    s32 face, body;
    // the blend modes (look.h CSS_LOOK_BLEND_*): each quad's; a flush draws the normal ones first (in order), then
    // each other mode's together (one copy of the target for the modes that read it)
    s32 mode;
    u8 qmode[MAXQ];
    TVert q2[MAXQ * 6];
    // the fallback fonts loaded so far (kFallback's, in order) and how far down the list the loading got
    s32 nfb, fb_tried;
    u8 *fb_data[NFB];
    stbtt_fontinfo fb[NFB];
    f32 fb_cap[NFB];
} T;

// The text shader body (VERTEX / FRAGMENT), shared by text_gl.c and text_gpu.c.
const char *const tx_glsl =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec2 a_uv;\n"
    "layout(location = 2) in vec4 a_col;\n"
    "uniform vec4 u_xf;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_col;\n"
    "void main() { v_uv = a_uv; v_col = a_col; gl_Position = vec4(a_pos * u_xf.xy + u_xf.zw, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "in vec4 v_col;\n"
    "uniform sampler2D u_tex, u_dst;\n"
    "uniform int u_mode;   // look.h CSS_LOOK_BLEND_*\n"
    "layout(location = 0) out vec4 o;\n"
    "vec3 soft(vec3 d, vec3 s) { return mix(d - (1.0 - 2.0 * s) * d * (1.0 - d), d + (2.0 * s - 1.0) * (sqrt(d) - d), step(0.5, s)); }\n"
    "void main() {\n"
    "  float a = v_col.a * texture(u_tex, v_uv).r;\n"
    "  if (u_mode <= 1) { o = vec4(v_col.rgb, a); return; }       // normal, add: the blend state does it\n"
    "  if (u_mode <= 3) { o = vec4(v_col.rgb * a, a); return; }   // multiply, screen: premultiplied into the blend state\n"
    "  vec3 d = texelFetch(u_dst, ivec2(gl_FragCoord.xy), 0).rgb, s = v_col.rgb, r;\n"
    "  if (u_mode == 4) r = mix(2.0 * d * s, 1.0 - 2.0 * (1.0 - d) * (1.0 - s), step(0.5, d));   // overlay\n"
    "  else if (u_mode == 5) r = soft(d, s);\n"
    "  else if (u_mode == 6) r = abs(d - s);                       // difference\n"
    "  else if (u_mode == 7) {   // contrast: black or white, whichever is furthest from the luminance under the letter\n"
    "    float l = dot(d, vec3(0.2126, 0.7152, 0.0722));\n"
    "    r = vec3(1.0 - smoothstep(0.42, 0.58, l));\n"
    "  } else r = mix(vec3(1.0), vec3(0.0), smoothstep(0.42, 0.58, d));   // furthest: per channel, the end furthest from it\n"
    "  o = vec4(r, a);\n"
    "}\n"
    "#endif\n";

#ifdef SM_GPU
#define TX_BACKEND(call, ...) (gfx_backend_is_gl() ? tx_gl_##call(__VA_ARGS__) : tx_gpu_##call(__VA_ARGS__))
#else
#define TX_BACKEND(call, ...) tx_gl_##call(__VA_ARGS__)
#endif
bool tx_backend_init(void) { return TX_BACKEND(init); }
void tx_backend_atlas_clear(void) { TX_BACKEND(atlas_clear); }
void tx_backend_atlas_write(s32 x, s32 y, s32 w, s32 h, const u8 *px) { TX_BACKEND(atlas_write, x, y, w, h, px); }
void tx_backend_draw(const TVert *src, s32 nq, const s32 count[], f32 W, f32 H) { TX_BACKEND(draw, src, nq, count, W, H); }

static void atlas_clear(void)
{
    memset(T.cache, 0, sizeof T.cache);
    T.pen_x = T.pen_y = T.row_h = 0;
    tx_backend_atlas_clear();
}

static u8 *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = n > 0 ? malloc((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) free(b), b = NULL;
    fclose(f);
    return b;
}

// A font's cap height per px of em ('H'; 0.7 em without one).
static f32 cap_of(const stbtt_fontinfo *fi)
{
    int x0, y0, x1, y1;
    return stbtt_GetCodepointBox(fi, 'H', &x0, &y0, &x1, &y1) ? (f32)y1 * stbtt_ScaleForMappingEmToPixels(fi, 1.0F) : 0.7F;
}

// kFallback[i]'s path: absolute, %WINDIR% expanded, or a bare name in data/fonts.
static void fallback_path(s32 i, char *out, size_t n)
{
    const char *f = kFallback[i];
    if (!strncmp(f, "%WINDIR%", 8)) {
        const char *w = getenv("WINDIR");
        snprintf(out, n, "%s%s", w && w[0] ? w : "C:/Windows", f + 8);
    } else if (f[0] == '/') snprintf(out, n, "%s", f);
    else snprintf(out, n, "%s/fonts/%s", sm_data_dir(), f);
}

// The loaded fallback font that has cp (its glyph index in *gi), loading the next ones on the list while none does; -1 none.
static s32 fallback(u32 cp, int *gi)
{
    for (s32 i = 0; i < T.nfb; i++)
        if ((*gi = stbtt_FindGlyphIndex(&T.fb[i], (int)cp)) != 0) return i;
    while (T.fb_tried < NFALLBACK && T.nfb < NFB) {
        char path[1024];
        fallback_path(T.fb_tried++, path, sizeof path);
        u8 *data = read_file(path);
        const int off = data ? stbtt_GetFontOffsetForIndex(data, 0) : -1;
        const s32 i = T.nfb;
        if (!data || off < 0 || !stbtt_InitFont(&T.fb[i], data, off)) {
            free(data);
            continue;
        }
        T.fb_data[i] = data, T.fb_cap[i] = cap_of(&T.fb[i]), T.nfb++;
        fprintf(stderr, "cssview: fallback font %s\n", path);
        if ((*gi = stbtt_FindGlyphIndex(&T.fb[i], (int)cp)) != 0) return i;
    }
    return -1;
}

bool tx_init(void)
{
    if (T.ready) return true;
    for (s32 f = 0; f < NFACE_REQ; f++) {   // (the meme face, FACE_IMPACT, loads on its first use: tx_impact_face)
        char path[1024];
        snprintf(path, sizeof path, "%s/fonts/%s", sm_data_dir(), s_file[f][0] ? s_file[f] : kFile[f]);
        T.data[f] = read_file(path);
        if (!T.data[f] || !stbtt_InitFont(&T.font[f], T.data[f], stbtt_GetFontOffsetForIndex(T.data[f], 0))) {
            fprintf(stderr, "cssview: font %s missing or unreadable (keeping the stroke font)\n", path);
            return false;
        }
        int x0, y0, x1, y1;
        f32 s = stbtt_ScaleForMappingEmToPixels(&T.font[f], 1.0F);
        T.cap[f] = stbtt_GetCodepointBox(&T.font[f], 'H', &x0, &y0, &x1, &y1) ? (f32)y1 * s : 0.7F;
    }
    if (!tx_backend_init()) return false;
    atlas_clear();
    T.ready = true;
    return true;
}

bool tx_ready(void) { return T.ready; }

// The meme face (the MLG cinematic's words, app/mlg_hype.c): Impact as the player's own system has it (it can't be shipped: its licence), else Anton
// (SIL OFL, data/fonts/Anton-Regular.ttf, OFL-anton.txt), loaded the first time it is asked for. Rajdhani Bold (face 3) when neither reads.
static const char *const kImpact[] = {
#if defined(__APPLE__)
    "/System/Library/Fonts/Supplemental/Impact.ttf", "/Library/Fonts/Impact.ttf",
#elif defined(_WIN32)
    "%WINDIR%/Fonts/impact.ttf",
#elif !defined(__EMSCRIPTEN__)
    "/usr/share/fonts/truetype/msttcorefonts/Impact.ttf", "/usr/share/fonts/truetype/msttcorefonts/impact.ttf", "/usr/share/fonts/TTF/impact.ttf",
#endif
    "Anton-Regular.ttf",
};
static s32 s_impact = -1;   // -1 not tried; else the face to draw in (FACE_IMPACT or FACE_NAME)
static bool s_impact_system;
s32 tx_impact_face(bool *system)
{
    if (s_impact < 0 && T.ready) {
        s_impact = FACE_NAME;
        for (size_t i = 0; i < sizeof kImpact / sizeof kImpact[0] && s_impact == FACE_NAME; i++) {
            char path[1024];
            const char *f = kImpact[i];
            if (!strncmp(f, "%WINDIR%", 8)) {
                const char *w = getenv("WINDIR");
                snprintf(path, sizeof path, "%s%s", w && w[0] ? w : "C:/Windows", f + 8);
            } else if (f[0] == '/') snprintf(path, sizeof path, "%s", f);
            else snprintf(path, sizeof path, "%s/fonts/%s", sm_data_dir(), f);
            u8 *data = !getenv("SM_NO_SYSTEM_IMPACT") || f[0] != '/' ? read_file(path) : NULL;   // ($SM_NO_SYSTEM_IMPACT=1: the shipped face, as a machine without Impact)
            if (!data || !stbtt_InitFont(&T.font[FACE_IMPACT], data, stbtt_GetFontOffsetForIndex(data, 0))) {
                free(data);
                continue;
            }
            T.data[FACE_IMPACT] = data, T.cap[FACE_IMPACT] = cap_of(&T.font[FACE_IMPACT]);
            s_impact = FACE_IMPACT, s_impact_system = f[0] == '/' || f[0] == '%';
            fprintf(stderr, "cssview: the meme face is %s\n", path);
        }
    }
    if (system) *system = s_impact == FACE_IMPACT && s_impact_system;
    return s_impact < 0 ? FACE_NAME : s_impact;
}

// (mockup) The file a face is set in, and a swap to another from data/fonts: the glyph atlas starts over. Call between
// frames (nothing queued).
const char *tx_font_file(s32 face) { return face >= 0 && face < NFACE ? (s_file[face][0] ? s_file[face] : kFile[face]) : ""; }
bool tx_set_font(s32 face, const char *file)
{
    if (!T.ready || face < 0 || face >= NFACE || !file || strchr(file, '/')) return false;
    char path[1024];
    snprintf(path, sizeof path, "%s/fonts/%s", sm_data_dir(), file);
    u8 *data = read_file(path);
    stbtt_fontinfo info;
    if (!data || !stbtt_InitFont(&info, data, stbtt_GetFontOffsetForIndex(data, 0))) { free(data); return false; }
    int x0, y0, x1, y1;
    f32 sc = stbtt_ScaleForMappingEmToPixels(&info, 1.0F);
    free(T.data[face]);
    T.data[face] = data;
    T.font[face] = info;
    T.cap[face] = stbtt_GetCodepointBox(&info, 'H', &x0, &y0, &x1, &y1) ? (f32)y1 * sc : 0.7F;
    snprintf(s_file[face], sizeof s_file[face], "%s", file);
    atlas_clear();
    return true;
}
void tx_font(s32 face) { T.face = face == DR_FONT_TITLE ? 1 : T.body; }
void tx_face(s32 f)
{
    T.face = f == CSS_LOOK_FONT_TITLE ? 1 : f == CSS_LOOK_FONT_RAJDHANI ? 0 : f == CSS_LOOK_FONT_ORBITRON ? FACE_ORBITRON :
             f == CSS_LOOK_FONT_RAJDHANI_BOLD ? FACE_NAME : T.body;
}

void tx_blend(s32 mode)
{
    if (mode < 0 || mode >= CSS_LOOK_BLEND_COUNT) mode = CSS_LOOK_BLEND_NORMAL;
    T.mode = mode;
}
void tx_body(s32 which) { T.body = which ? FACE_ORBITRON : 0, T.face = T.body; }

static u32 next_cp(const char **s)
{
    const u8 *p = (const u8 *)*s;
    u32 c = *p++;
    if (c >= 0xF0 && p[0] && p[1] && p[2]) c = ((c & 7u) << 18) | ((p[0] & 63u) << 12) | ((p[1] & 63u) << 6) | (p[2] & 63u), p += 3;
    else if (c >= 0xE0 && p[0] && p[1]) c = ((c & 15u) << 12) | ((p[0] & 63u) << 6) | (p[1] & 63u), p += 2;
    else if (c >= 0xC0 && p[0]) c = ((c & 31u) << 6) | (p[0] & 63u), p += 1;
    *s = (const char *)p;
    if (c >= 'a' && c <= 'z') c -= 32;   // capitals, as the stroke font
    return c;
}

// The bucket for a cap height h in face f, and the scale from it.
static s32 bucket(s32 f, f32 h, f32 *k)
{
    s32 b = 0;
    while (b < NBUCKET - 1 && kBucket[b] * T.cap[f] < h) b++;
    *k = h / (kBucket[b] * T.cap[f]);
    return b;
}

static const Glyph *glyph(s32 f, s32 b, u32 cp)
{
    const u32 key = (cp << 8) | ((u32)f << 4) | (u32)b | 0x80u;
    u32 i = (key * 2654435761u) >> 19;
    for (s32 n = 0; n < NCACHE; n++, i = (i + 1) & (NCACHE - 1)) {
        if (T.cache[i].key == key) return &T.cache[i];
        if (!T.cache[i].key) break;
    }
    const stbtt_fontinfo *fi = &T.font[f];
    int gi = stbtt_FindGlyphIndex(fi, (int)cp);
    f32 s = stbtt_ScaleForMappingEmToPixels(fi, kBucket[b]);
    if (!gi && cp >= 0x80) {   // not in the face: the fallback's, its capitals the face's height
        const s32 k = fallback(cp, &gi);
        if (k >= 0) fi = &T.fb[k], s = stbtt_ScaleForMappingEmToPixels(fi, kBucket[b] * T.cap[f] / T.fb_cap[k]);
        else if (T.fb_tried >= NFALLBACK || T.nfb >= NFB) {   // in none of them: remembered as nothing (no ink, no advance)
            T.cache[i] = (Glyph){ key, 0, 0, 0, 0, 0, 0, 0.0F };
            return &T.cache[i];
        }
    }
    if (!gi && cp != ' ') return NULL;
    int adv, lsb, x0, y0, x1, y1;
    stbtt_GetGlyphHMetrics(fi, gi, &adv, &lsb);
    stbtt_GetGlyphBitmapBox(fi, gi, s, s, &x0, &y0, &x1, &y1);
    Glyph g = { key, 0, 0, 0, 0, (s16)x0, (s16)y0, (f32)adv * s };
    s32 w = x1 - x0, h = y1 - y0;
    if (w > 0 && h > 0) {
        if (T.pen_x + w + 1 > TX_ATLAS) T.pen_x = 0, T.pen_y += T.row_h + 1, T.row_h = 0;
        if (T.pen_y + h > TX_ATLAS || w + 1 > TX_ATLAS) {   // full: start over
            atlas_clear();
            return glyph(f, b, cp);
        }
        u8 *a = calloc((size_t)w, (size_t)h);
        stbtt_MakeGlyphBitmap(fi, a, w, h, w, s, s, gi);
        tx_backend_atlas_write(T.pen_x, T.pen_y, w, h, a);
        free(a);
        g.x = (s16)T.pen_x, g.y = (s16)T.pen_y, g.w = (s16)w, g.h = (s16)h;
        T.pen_x += w + 1;
        if (h > T.row_h) T.row_h = h;
    }
    T.cache[i] = g;
    return &T.cache[i];
}

f32 tx_width(f32 h, const char *s)
{
    f32 w = 0;
    while (*s) {
        u32 cp = next_cp(&s);
        f32 k;
        s32 b = bucket(T.face, h, &k);
        const Glyph *g = glyph(T.face, b, cp);
        if (g) w += g->adv * k;
    }
    return w;
}

void tx_text(f32 x, f32 y, f32 h, u32 col, const char *s) { tx_text_rot(x, y, h, col, s, 0.0F); }

// For the shell (uitext.c): a string in an explicit face (0 the body, 1 Michroma, 2 Orbitron, 3 Rajdhani Bold; the look's current
// face and blend mode are left as they were), and its width without rasterizing anything (the advances are linear
// in the size, so one scale serves every bucket). Same capitals folding and the same pen as tx_text.
void tx_text_face(s32 face, f32 x, f32 y, f32 h, u32 col, const char *s)
{
    if (face < 0 || face >= NFACE) face = 0;
    const s32 f0 = T.face, m0 = T.mode;
    T.face = face, T.mode = CSS_LOOK_BLEND_NORMAL;
    tx_text_rot(x, y, h, col, s, 0.0F);
    T.face = f0, T.mode = m0;
}

f32 tx_measure(s32 face, f32 h, const char *s)
{
    if (!T.ready || face < 0 || face >= NFACE || T.cap[face] <= 0.0F) return 0.0F;
    const f32 k = stbtt_ScaleForMappingEmToPixels(&T.font[face], 1.0F) * h / T.cap[face];
    f32 w = 0;
    while (*s) {
        const u32 cp = next_cp(&s);
        int gi = stbtt_FindGlyphIndex(&T.font[face], (int)cp), adv, lsb;
        if (!gi && cp >= 0x80) {   // the fallback's (glyph): its capitals at h
            const s32 fb = fallback(cp, &gi);
            if (fb < 0) continue;
            stbtt_GetGlyphHMetrics(&T.fb[fb], gi, &adv, &lsb);
            w += (f32)adv * stbtt_ScaleForMappingEmToPixels(&T.fb[fb], 1.0F) * h / T.fb_cap[fb];
            continue;
        }
        if (!gi && cp != ' ') continue;
        stbtt_GetGlyphHMetrics(&T.font[face], gi, &adv, &lsb);
        w += (f32)adv * k;
    }
    return w;
}

// Rotated by `ang` (radians, screen y down) about (x, y), the top-left of the capitals, and squeezed along the line to `sx`
// of its width (glyphs and advances; 1 none).
static void text_xf(f32 x, f32 y, f32 h, u32 col, const char *s, f32 ang, f32 sx)
{
    const f32 ux = cosf(ang), uy = sinf(ang), nx = -uy, ny = ux;   // along the line, down the glyphs
    f32 pen = 0;
    while (*s) {
        u32 cp = next_cp(&s);
        f32 k;
        s32 b = bucket(T.face, h, &k);
        const Glyph *g = glyph(T.face, b, cp);
        if (!g) continue;
        if (g->w && T.nq < MAXQ) {
            // the baseline is at y + h (the cap height)
            const f32 x0 = pen + (f32)g->ox * k * sx, y0 = h + (f32)g->oy * k, x1 = x0 + (f32)g->w * k * sx, y1 = y0 + (f32)g->h * k;
            const f32 u0 = (f32)g->x / TX_ATLAS, v0 = (f32)g->y / TX_ATLAS, u1 = (f32)(g->x + g->w) / TX_ATLAS, v1 = (f32)(g->y + g->h) / TX_ATLAS;
#define TV(lx, ly, u, v) (TVert){ x + ux * (lx) + nx * (ly), y + uy * (lx) + ny * (ly), u, v, col }
            T.qmode[T.nq] = (u8)T.mode;
            TVert *q = &T.q[6 * T.nq++];
            q[0] = TV(x0, y0, u0, v0), q[1] = TV(x1, y0, u1, v0), q[2] = TV(x1, y1, u1, v1);
            q[3] = q[0], q[4] = q[2], q[5] = TV(x0, y1, u0, v1);
#undef TV
        }
        pen += g->adv * k * sx;
    }
}

void tx_text_rot(f32 x, f32 y, f32 h, u32 col, const char *s, f32 ang) { text_xf(x, y, h, col, s, ang, 1.0F); }

void tx_text_face_sx(s32 face, f32 x, f32 y, f32 h, u32 col, const char *s, f32 sx)
{
    if (face < 0 || face >= NFACE) face = 0;
    const s32 f0 = T.face, m0 = T.mode;
    T.face = face, T.mode = CSS_LOOK_BLEND_NORMAL;
    text_xf(x, y, h, col, s, 0.0F, sx);
    T.face = f0, T.mode = m0;
}

void tx_text_face_rot(s32 face, f32 x, f32 y, f32 h, u32 col, const char *s, f32 ang)
{
    if (face < 0 || face >= NFACE) face = 0;
    const s32 f0 = T.face, m0 = T.mode;
    T.face = face, T.mode = CSS_LOOK_BLEND_NORMAL;
    tx_text_rot(x, y, h, col, s, ang);
    T.face = f0, T.mode = m0;
}

void tx_flush(f32 W, f32 H)
{
    if (!T.nq) return;
    // the quads by mode: the normal ones in their order first, then each other mode's
    s32 count[CSS_LOOK_BLEND_COUNT] = { 0 };
    for (s32 i = 0; i < T.nq; i++) count[T.qmode[i]]++;
    const TVert *src = T.q;
    if (count[CSS_LOOK_BLEND_NORMAL] != T.nq) {
        s32 at[CSS_LOOK_BLEND_COUNT], o = 0;
        for (s32 m = 0; m < CSS_LOOK_BLEND_COUNT; m++) at[m] = o, o += count[m];
        for (s32 i = 0; i < T.nq; i++) memcpy(&T.q2[6 * at[T.qmode[i]]++], &T.q[6 * i], 6 * sizeof(TVert));
        src = T.q2;
    }
    tx_backend_draw(src, T.nq, count, W, H);
    T.nq = 0;
}
