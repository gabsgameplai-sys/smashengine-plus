// flag.c — "broken objects slowly eaten by tiny insects": a torn banner, drawn only as a glowing white
// outline over a dark ground. The cloth is a (u, v) sheet (u along the flag from the pole, v across it)
// carried through a travelling wave and a ribbon-style twist (the XMB wave of ui_ios_experiments/wave:
// a strip rotating about its own length pinches to a line and flares open). Its free end is torn:
// a ragged edge with a few deep rips, and a fringe of split hairs, each a thin curling thread with
// small green lights that crawl along it and flicker.
//
// Everything is built on the CPU each frame as camera-facing quads (a soft profile in the fragment
// shader gives the glow) and drawn additively, so crossings of the cloth through itself brighten.
#include "flag.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "gfx.h"
#include "gfx_gl.h"
#include "gfx_gpu2d.h"
#include "sm_path.h"

#define MAX_VERTS 262144

typedef struct FVert { f32 x, y, qx, qy, r, g, b, a; } FVert;

// The strands are streamed each frame and added (ONE, ONE): on SDL_GPU into the open screen pass, on GL (a machine that fell back to it,
// or a build without SM_GPU) through one program and a streamed vertex buffer. `prog` is set when either backend's init worked.
#ifdef SM_GPU
static struct { GfxProgram *prog; GfxVertexLayout lay; } s_f;
#else
static struct { void *prog; } s_f;
#endif
static struct { GLuint prog, vao, vbo, vao_bd, vbo_bd; } s_gl;   // (vao_bd / vbo_bd: the LOW tier's kept backdrop, flag_draw)
static bool s_gl_bd, s_gl_reuse;   // flag_gl_flush: into the kept backdrop's buffer; draw it as it is (no upload)
static FVert *s_v;
static s32 s_n;
static f32 s_pxw, s_pxh, s_scale;   // framebuffer size, and pixels per 720p pixel


static f32 clampf(f32 v, f32 lo, f32 hi);

// ---- parameters --------------------------------------------------------------------------------------
static FlagParams P;
FlagParams *flag_params(void) { return &P; }

void flag_defaults(FlagParams *p)
{
    *p = (FlagParams){
        .bg_mode = 0,
        .disc_yaw = 0.12F, .disc_pitch = 0.18F, .disc_zoom = 1.0F, .disc_x = 0.0F, .disc_y = 0.0F,
        .disc_cracks = 6, .disc_spread = 2.4F, .disc_impact = 0.2F, .disc_branches = 3, .disc_lost = 0.0F, .disc_epi_x = 2.55F, .disc_epi_y = 1.35F, .disc_sep = 0.16F, .disc_wobble = 0.7F, .disc_scale = 4.6F,
        .disc_wind = 1.0F, .disc_wisp = 0.55F, .disc_tracks = 0.28F, .disc_hole = 0.13F, .disc_eaten = 0.34F,
        .disc_spin = 0.5F, .disc_speed = 1.0F, .disc_hairs = 1,
        .key_zoom = 0.80F, .key_unit = 0.262F, .key_height = 0.48F, .key_taper = 0.78F,
        .key_speed = 1.0F, .key_spin = 1.0F, .key_depth = 1.0F, .key_missing = 0.06F, .key_wind = 1.0F, .key_eaten = 0.30F, .key_hairs = 1,
        .btn_wisp = true, .btn_shade = 0.8F, .btn_shadow = 3.0F, .btn_fill = 0.55F, .btn_jitter = 0.45F, .btn_eaten = 0.26F, .btn_overshoot = 7.0F, .btn_ghosts = 0.75F, .btn_hairs = 3,
        .btn_insects = 0.6F, .btn_width = 1.2F, .btn_glow = 7.0F,
        .label_size = 3.0F, .label_alpha = 1.0F, .btn_cut = 5.0F, .btn_style = 1, .btn_strands = 4, .btn_spread = 1.1F, .btn_rip_every = 40.0F, .btn_rip_amp = 2.2F, .btn_eaten_glow = 0.45F,
        .insect_duty = 0.62F, .insect_dim = 0.12F, .insect_soft = 0.0F, .insect_twinkle = 1.0F, .insect_twrate = 1.0F, .insect_halo = 1.0F, .insect_core = 3.0F, .insect_hot = 0.65F,
        .insect_mode = 0, .strike_period = 4.5F, .strike_bite = 1.0F, .strike_shot = 1.0F,
        .wind = 1.0F, .yaw = -0.30F, .pitch = 0.22F, .zoom = 1.30F, .off_x = 0.0F, .off_y = 0.0F,
        .length = 3.0F, .half = 0.58F, .taper = 0.22F,
        .wave_amp = 0.36F, .wave_freq = 0.95F, .sway = 0.8F, .twist = 0.50F, .twist_freq = 0.75F,
        .tear = 1.0F,
        .edge_strands = 22, .weft_strands = 84, .fray_start = 0.26F, .fray_spread = 0.38F,
        .len_min = 0.20F, .len_range = 0.62F, .edge_inset = 0.22F,
        .weave_amp = 2.1F, .weave_cross = 0.6F, .weave_drift = 0.35F,
        .type_weights = { 1.0F, 1.0F, 1.0F, 1.0F },
        .hairs = 3, .hair_len = 1.0F,
        .brightness = 1.0F, .core_w = 1.0F, .glow_w = 1.0F, .glow_alpha = 0.22F, .grad_top = 0.035F, .grad_bottom = 0.0F, .grad_right = 0.02F, .mouse_on = true, .mouse_radius = 150.0F, .mouse_push = 5.0F, .mouse_spin = 3.0F, .mouse_drag = 0.35F, .mouse_restore = 0.3F, .mouse_cloth = 1.0F, .mouse_discpos = 0.08F, .mouse_discrot = 1.0F, .haze = 0.22F, .haze_w = 9.0F, .hair_bright = 1.0F,
        .white = { 0.92F, 0.95F, 1.00F }, .hair_tint = { 0.80F, 0.88F, 0.90F },
        .insect_chance = 0.88F, .insect_size = 1.0F, .insect_speed = 1.0F, .insect_flicker = 1.0F, .motes = 70,
        .green = { 0.20F, 1.00F, 0.30F },
        .bg = { 0.055F, 0.060F, 0.085F },
        .seed = 0, .pause = false,
    };
    shell_colors_default(&p->ui);
    flag_palette(p, 235.0F, 1.0F);
}

#define FP(g, n, k, lo, hi) { g, #n, k, offsetof(FlagParams, n), lo, hi }
static const FlagParamDef kDefs[] = {
    FP("Background", bg_mode, FP_INT, 0, 2),
    FP("Mouse", mouse_on, FP_BOOL, 0, 1), FP("Mouse", mouse_radius, FP_FLOAT, 0.0F, 400.0F), FP("Mouse", mouse_push, FP_FLOAT, 0.0F, 20.0F),
    FP("Mouse", mouse_spin, FP_FLOAT, 0.0F, 12.0F), FP("Mouse", mouse_drag, FP_FLOAT, 0.0F, 3.0F), FP("Mouse", mouse_restore, FP_FLOAT, 0.0F, 2.0F), FP("Mouse", mouse_cloth, FP_FLOAT, 0.0F, 4.0F), FP("Mouse", mouse_discpos, FP_FLOAT, 0.0F, 1.0F), FP("Mouse", mouse_discrot, FP_FLOAT, 0.0F, 6.0F),
    FP("Shell", label_size, FP_FLOAT, 2.0F, 16.0F), FP("Shell", label_alpha, FP_FLOAT, 0.0F, 1.0F),
    FP("Button wisps", btn_wisp, FP_BOOL, 0, 1), FP("Button wisps", btn_shade, FP_FLOAT, 0.0F, 1.0F), FP("Button wisps", btn_shadow, FP_FLOAT, 0.0F, 10.0F), FP("Button wisps", btn_fill, FP_FLOAT, 0.0F, 1.0F), FP("Button wisps", btn_width, FP_FLOAT, 0.4F, 4.0F),
    FP("Button wisps", btn_glow, FP_FLOAT, 0.0F, 20.0F), FP("Button wisps", btn_jitter, FP_FLOAT, 0.0F, 1.5F), FP("Button wisps", btn_eaten, FP_FLOAT, 0.0F, 0.6F),
    FP("Button wisps", btn_overshoot, FP_FLOAT, 0.0F, 14.0F), FP("Button wisps", btn_ghosts, FP_FLOAT, 0.0F, 1.0F), FP("Button wisps", btn_hairs, FP_INT, 0, 10),
    FP("Button wisps", btn_insects, FP_FLOAT, 0.0F, 1.0F), FP("Button wisps", btn_eaten_glow, FP_FLOAT, 0.0F, 1.0F),
    FP("Button wisps", btn_cut, FP_FLOAT, 0.0F, 8.0F), FP("Button wisps", btn_style, FP_INT, 0, 1), FP("Button wisps", btn_strands, FP_INT, 1, 8), FP("Button wisps", btn_spread, FP_FLOAT, 0.0F, 4.0F),
    FP("Button wisps", btn_rip_every, FP_FLOAT, 8.0F, 120.0F), FP("Button wisps", btn_rip_amp, FP_FLOAT, 0.0F, 8.0F),
    FP("Keys", key_zoom, FP_FLOAT, 0.3F, 2.5F), FP("Keys", key_unit, FP_FLOAT, 0.10F, 0.50F), FP("Keys", key_height, FP_FLOAT, 0.2F, 1.6F), FP("Keys", key_taper, FP_FLOAT, 0.4F, 1.0F),
    FP("Keys", key_speed, FP_FLOAT, 0.0F, 6.0F), FP("Keys", key_spin, FP_FLOAT, 0.0F, 6.0F), FP("Keys", key_depth, FP_FLOAT, 0.0F, 2.5F), FP("Keys", key_missing, FP_FLOAT, 0.0F, 0.8F),
    FP("Keys", key_wind, FP_FLOAT, 0.0F, 3.0F), FP("Keys", key_eaten, FP_FLOAT, 0.0F, 0.8F), FP("Keys", key_hairs, FP_INT, 0, 4),
    FP("Disc", disc_yaw, FP_FLOAT, -1.4F, 1.4F), FP("Disc", disc_pitch, FP_FLOAT, -1.4F, 1.4F), FP("Disc", disc_zoom, FP_FLOAT, 0.4F, 2.5F),
    FP("Disc", disc_x, FP_FLOAT, -1.0F, 1.0F), FP("Disc", disc_y, FP_FLOAT, -1.0F, 1.0F),
    FP("Disc", disc_cracks, FP_INT, 2, 14), FP("Disc", disc_spread, FP_FLOAT, 0.6F, 4.5F), FP("Disc", disc_impact, FP_FLOAT, 0.0F, 0.6F), FP("Disc", disc_branches, FP_INT, 0, 8), FP("Disc", disc_lost, FP_FLOAT, 0.0F, 1.0F), FP("Disc", disc_epi_x, FP_FLOAT, -4.0F, 4.0F), FP("Disc", disc_epi_y, FP_FLOAT, -3.0F, 3.0F),
    FP("Disc", disc_scale, FP_FLOAT, 1.0F, 9.0F), FP("Disc", disc_sep, FP_FLOAT, 0.0F, 1.0F), FP("Disc", disc_wobble, FP_FLOAT, 0.0F, 1.5F),
    FP("Disc", disc_wind, FP_FLOAT, 0.0F, 3.0F), FP("Disc", disc_wisp, FP_FLOAT, 0.0F, 1.0F), FP("Disc", disc_tracks, FP_FLOAT, 0.0F, 1.0F),
    FP("Disc", disc_hole, FP_FLOAT, 0.02F, 0.3F), FP("Disc", disc_eaten, FP_FLOAT, 0.0F, 0.8F),
    FP("Disc", disc_spin, FP_FLOAT, 0.0F, 2.0F), FP("Disc", disc_speed, FP_FLOAT, 0.0F, 4.0F), FP("Disc", disc_hairs, FP_INT, 0, 6),
    FP("Wind & camera", wind, FP_FLOAT, 0.0F, 4.0F), FP("Wind & camera", pause, FP_BOOL, 0, 1),
    FP("Wind & camera", yaw, FP_FLOAT, -1.4F, 1.4F), FP("Wind & camera", pitch, FP_FLOAT, -1.0F, 1.0F),
    FP("Wind & camera", zoom, FP_FLOAT, 0.4F, 3.0F), FP("Wind & camera", off_x, FP_FLOAT, -1.0F, 1.0F),
    FP("Wind & camera", off_y, FP_FLOAT, -1.0F, 1.0F),
    FP("Cloth", length, FP_FLOAT, 1.0F, 5.0F), FP("Cloth", half, FP_FLOAT, 0.2F, 1.2F), FP("Cloth", taper, FP_FLOAT, -0.5F, 0.8F),
    FP("Cloth", wave_amp, FP_FLOAT, 0.0F, 1.2F), FP("Cloth", wave_freq, FP_FLOAT, 0.2F, 3.0F), FP("Cloth", sway, FP_FLOAT, 0.0F, 2.5F),
    FP("Cloth", twist, FP_FLOAT, 0.0F, 1.6F), FP("Cloth", twist_freq, FP_FLOAT, 0.1F, 2.5F), FP("Cloth", tear, FP_FLOAT, 0.0F, 3.0F),
    FP("Fray", edge_strands, FP_INT, 0, 60), FP("Fray", weft_strands, FP_INT, 0, 200),
    FP("Fray", fray_start, FP_FLOAT, 0.0F, 0.9F), FP("Fray", fray_spread, FP_FLOAT, 0.0F, 0.8F),
    FP("Fray", len_min, FP_FLOAT, 0.05F, 1.0F), FP("Fray", len_range, FP_FLOAT, 0.0F, 1.2F), FP("Fray", edge_inset, FP_FLOAT, 0.0F, 0.8F),
    FP("Fray", weave_amp, FP_FLOAT, 0.0F, 6.0F), FP("Fray", weave_cross, FP_FLOAT, 0.0F, 2.0F), FP("Fray", weave_drift, FP_FLOAT, 0.0F, 3.0F),
    FP("Fray", type_weights, FP_FLOAT, 0.0F, 1.0F),   // (4 floats: sway, kink, curl, taut; drawn as 4 sliders)
    FP("Fray", hairs, FP_INT, 0, 8), FP("Fray", hair_len, FP_FLOAT, 0.0F, 3.0F),
    FP("Light", brightness, FP_FLOAT, 0.0F, 3.0F), FP("Light", core_w, FP_FLOAT, 0.2F, 4.0F), FP("Light", glow_w, FP_FLOAT, 0.0F, 4.0F),
    FP("Light", glow_alpha, FP_FLOAT, 0.0F, 1.0F), FP("Light", grad_top, FP_FLOAT, 0.0F, 0.2F), FP("Light", grad_bottom, FP_FLOAT, 0.0F, 0.2F), FP("Light", grad_right, FP_FLOAT, 0.0F, 0.2F), FP("Light", haze, FP_FLOAT, 0.0F, 1.0F), FP("Light", haze_w, FP_FLOAT, 2.0F, 24.0F), FP("Light", hair_bright, FP_FLOAT, 0.0F, 3.0F),
    FP("Light", white, FP_COLOR, 0, 1), FP("Light", hair_tint, FP_COLOR, 0, 1), FP("Light", bg, FP_COLOR, 0, 1),
    FP("Insects", insect_duty, FP_FLOAT, 0.05F, 1.0F), FP("Insects", insect_dim, FP_FLOAT, 0.0F, 1.0F), FP("Insects", insect_soft, FP_FLOAT, 0.0F, 1.0F),
    FP("Insects", insect_twinkle, FP_FLOAT, 0.0F, 1.0F), FP("Insects", insect_twrate, FP_FLOAT, 0.0F, 4.0F),
    FP("Insects", insect_halo, FP_FLOAT, 0.0F, 3.0F), FP("Insects", insect_core, FP_FLOAT, 0.5F, 10.0F), FP("Insects", insect_hot, FP_FLOAT, 0.0F, 1.0F),
    FP("Insects", insect_mode, FP_INT, 0, 1), FP("Insects", strike_period, FP_FLOAT, 1.5F, 20.0F), FP("Insects", strike_bite, FP_FLOAT, 0.0F, 3.0F), FP("Insects", strike_shot, FP_FLOAT, 0.0F, 4.0F),
    FP("Insects", insect_chance, FP_FLOAT, 0.0F, 1.0F), FP("Insects", insect_size, FP_FLOAT, 0.2F, 4.0F),
    FP("Insects", insect_speed, FP_FLOAT, 0.0F, 6.0F), FP("Insects", insect_flicker, FP_FLOAT, 0.0F, 4.0F),
    FP("Insects", motes, FP_INT, 0, 400), FP("Insects", green, FP_COLOR, 0, 1),
    FP("Seed", seed, FP_INT, 0, 9999),
    FP("Button colours", ui.btn, FP_COLOR4, 0, 1), FP("Button colours", ui.btn_focus, FP_COLOR4, 0, 1), FP("Button colours", ui.btn_off, FP_COLOR4, 0, 1),
    FP("Button colours", ui.stroke, FP_COLOR4, 0, 1), FP("Button colours", ui.stroke_focus, FP_COLOR4, 0, 1), FP("Button colours", ui.panel, FP_COLOR4, 0, 1),
    FP("Button colours", ui.text, FP_COLOR4, 0, 1), FP("Button colours", ui.dim, FP_COLOR4, 0, 1), FP("Button colours", ui.faint, FP_COLOR4, 0, 1),
};
// ---- the monochrome palette ---------------------------------------------------------------------------
static void rgb2hsv(const f32 *c, f32 *h, f32 *sa, f32 *v)
{
    f32 mx = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
    f32 mn = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
    f32 d = mx - mn;
    *v = mx, *sa = mx > 0 ? d / mx : 0, *h = 0;
    if (d > 1e-6F) *h = mx == c[0] ? 60.0F * fmodf((c[1] - c[2]) / d + 6.0F, 6.0F) : mx == c[1] ? 60.0F * ((c[2] - c[0]) / d + 2.0F) : 60.0F * ((c[0] - c[1]) / d + 4.0F);
}
static void hsv2rgb(f32 h, f32 sa, f32 v, f32 *o)
{
    h = fmodf(h, 360.0F);
    if (h < 0) h += 360.0F;
    f32 c = v * sa, x = c * (1.0F - fabsf(fmodf(h / 60.0F, 2.0F) - 1.0F)), m = v - c, r, g, b;
    s32 k = (s32)(h / 60.0F);
    r = k == 0 || k == 5 ? c : k == 1 || k == 4 ? x : 0.0F;
    g = k == 1 || k == 2 ? c : k == 0 || k == 3 ? x : 0.0F;
    b = k == 3 || k == 4 ? c : k == 2 || k == 5 ? x : 0.0F;
    if (k == 0) r = c, g = x, b = 0; else if (k == 1) r = x, g = c, b = 0; else if (k == 2) r = 0, g = c, b = x;
    else if (k == 3) r = 0, g = x, b = c; else if (k == 4) r = x, g = 0, b = c; else r = c, g = 0, b = x;
    o[0] = r + m, o[1] = g + m, o[2] = b + m;
}

void flag_palette(FlagParams *p, f32 hue, f32 sat)
{
    ShellColors d;
    shell_colors_default(&d);
    // each colour keeps its value (and alpha) and takes the hue; saturation scales
    f32 *dst[] = { p->ui.btn, p->ui.btn_focus, p->ui.btn_off, p->ui.stroke, p->ui.panel, p->ui.text, p->ui.dim, p->ui.faint };
    const f32 *src[] = { d.btn, d.btn_focus, d.btn_off, d.stroke, d.panel, d.text, d.dim, d.faint };
    for (size_t i = 0; i < sizeof dst / sizeof dst[0]; i++) {
        f32 h, sa, v;
        rgb2hsv(src[i], &h, &sa, &v);
        hsv2rgb(hue, clampf(sa * sat, 0.0F, 1.0F), v, dst[i]);
        dst[i][3] = src[i][3];
    }
    hsv2rgb(hue, clampf(0.45F * sat, 0.0F, 1.0F), 1.0F, p->ui.stroke_focus);   // the accent: a bright tint of the hue
    p->ui.stroke_focus[3] = 1.0F;
    hsv2rgb(hue, clampf(0.80F * sat, 0.0F, 1.0F), 1.0F, p->green);              // the insects
    hsv2rgb(hue, clampf(0.07F * sat, 0.0F, 1.0F), 0.97F, p->white);
    hsv2rgb(hue, clampf(0.20F * sat, 0.0F, 1.0F), 0.90F, p->hair_tint);
}

const FlagParamDef *flag_defs(s32 *n) { *n = (s32)(sizeof kDefs / sizeof kDefs[0]); return kDefs; }

const char *flag_path(void)
{
    static char path[4200];
    const char *over = getenv("SM_FLAG_PARAMS");   // (a test's own file)
    if (over && over[0]) { snprintf(path, sizeof path, "%s", over); return path; }
    snprintf(path, sizeof path, "%s/themes/rot/flag.params", sm_data_dir());
    return path;
}

// how many floats a def holds
s32 flag_def_count(const FlagParamDef *d) { return d->kind == FP_COLOR4 ? 4 : d->kind == FP_COLOR ? 3 : d->off == offsetof(FlagParams, type_weights) ? 4 : 1; }

bool flag_save(void)
{
    char dir[4300];
    if (!getenv("SM_FLAG_PARAMS")) {
        snprintf(dir, sizeof dir, "%s/themes", sm_data_dir());
        mkdir(dir, 0755);
        snprintf(dir, sizeof dir, "%s/themes/rot", sm_data_dir());
        mkdir(dir, 0755);
    }
    FILE *f = fopen(flag_path(), "w");
    if (!f) return false;
    fprintf(f, "# rot banner theme (engine/frontend/app/flag.c); written by the debug UI\n");
    for (size_t i = 0; i < sizeof kDefs / sizeof kDefs[0]; i++) {
        const FlagParamDef *d = &kDefs[i];
        if (d->off == offsetof(FlagParams, bg_mode)) continue;   // (drawn each time the shell opens, never saved)
        const char *b = (const char *)&P + d->off;
        fprintf(f, "%s =", d->name);
        if (d->kind == FP_INT) fprintf(f, " %d", *(const s32 *)b);
        else if (d->kind == FP_BOOL) fprintf(f, " %d", *(const bool *)b ? 1 : 0);
        else for (s32 k = 0; k < flag_def_count(d); k++) fprintf(f, " %.5g", ((const f32 *)b)[k]);
        fprintf(f, "\n");
    }
    if (P.font_body[0]) fprintf(f, "font_body = %s\n", P.font_body);
    if (P.font_title[0]) fprintf(f, "font_title = %s\n", P.font_title);
    if (P.font_sub[0]) fprintf(f, "font_sub = %s\n", P.font_sub);
    if (P.font_text[0]) fprintf(f, "font_text = %s\n", P.font_text);
    return fclose(f) == 0;
}

bool flag_load(void)
{
    FILE *f = fopen(flag_path(), "r");
    if (!f) return false;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq) continue;
        *eq = 0;
        char *name = line, *val = eq + 1;
        for (char *e = name + strlen(name); e > name && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        char *dst = !strcmp(name, "font_body") ? P.font_body : !strcmp(name, "font_title") ? P.font_title :
                    !strcmp(name, "font_sub") ? P.font_sub : !strcmp(name, "font_text") ? P.font_text : NULL;
        if (dst) {
            while (*val == ' ') val++;
            val[strcspn(val, "\r\n")] = 0;
            snprintf(dst, 64, "%s", val);
            continue;
        }
        for (size_t i = 0; i < sizeof kDefs / sizeof kDefs[0]; i++) {
            const FlagParamDef *d = &kDefs[i];
            if (strcmp(d->name, name)) continue;
            if (d->off == offsetof(FlagParams, bg_mode)) break;   // (an older file's line: read and ignored)
            char *b = (char *)&P + d->off;
            if (d->kind == FP_INT) *(s32 *)b = (s32)strtol(val, NULL, 10);
            else if (d->kind == FP_BOOL) *(bool *)b = strtol(val, NULL, 10) != 0;
            else {
                char *q = val;
                for (s32 k = 0; k < flag_def_count(d); k++) ((f32 *)b)[k] = strtof(q, &q);
            }
        }
    }
    fclose(f);
    return true;
}

// ---- the background drawn by chance -------------------------------------------------------------------
// Local presentation: an unsynced random source is fine here; nothing of it reaches a session, the sim or the wire.
s32 flag_bg_pick(u32 r)
{
    const u32 x = r % 100u;
    return x < 90u ? 0 : x < 95u ? 1 : 2;
}

static s32 bg_forced(void)
{
    const char *e = getenv("SM_FLAG_BG");
    if (!e || !e[0]) return -1;
    if (!strcmp(e, "banner") || !strcmp(e, "0")) return 0;
    if (!strcmp(e, "disc") || !strcmp(e, "1")) return 1;
    if (!strcmp(e, "keys") || !strcmp(e, "2")) return 2;
    return -1;
}

void flag_bg_roll(bool random)
{
    const s32 f = bg_forced();
    if (f >= 0) { P.bg_mode = f; return; }
    if (!random) { P.bg_mode = 0; return; }
    static u32 n;
    u64 x = (u64)time(NULL) * 0x9E3779B97F4A7C15ull ^ (u64)clock() ^ (u64)(++n) * 0xBF58476D1CE4E5B9ull;
    x ^= x >> 31, x *= 0x94D049BB133111EBull, x ^= x >> 29;
    P.bg_mode = flag_bg_pick((u32)(x >> 16));
}

s32 flag_bg_mode(void) { return P.bg_mode; }

// ---- hashing and noise -----------------------------------------------------------------------------
static u32 hash_u(u32 x)
{
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
static f32 hash_f(u32 x) { return (f32)(hash_u(x) & 0xFFFFFF) / 16777215.0F; }
static f32 smooth(f32 t) { return t * t * (3.0F - 2.0F * t); }
static f32 vnoise(f32 x, u32 seed)
{
    f32 fl = floorf(x), f = x - fl;
    u32 i = (u32)(s32)fl;
    return hash_f(i * 747796405U + seed) * (1.0F - smooth(f)) + hash_f((i + 1) * 747796405U + seed) * smooth(f);
}
static f32 fbm(f32 x, u32 seed)
{
    f32 a = 0.5F, s = 0;
    for (s32 o = 0; o < 5; o++, x *= 2.07F, a *= 0.5F) s += a * vnoise(x, seed + (u32)o * 977U);
    return s;   // ~0..0.97
}
static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---- the cloth -----------------------------------------------------------------------------------------

// The torn end: how far in from u = 1 the cloth stops at height v (-1..1). A ragged baseline, plus rips.
static f32 tear_depth(f32 v)
{
    f32 d = 0.06F + 0.16F * fbm(v * 3.1F + 11.0F, 5);
    d += 0.05F * (vnoise(v * 23.0F, 9) - 0.5F);   // fine teeth
    static const f32 rip_v[] = { -0.62F, -0.18F, 0.27F, 0.71F };
    static const f32 rip_d[] = { 0.30F, 0.42F, 0.24F, 0.34F };
    for (s32 i = 0; i < 4; i++) {
        f32 x = (v - rip_v[i]) / 0.035F;
        d += rip_d[i] * expf(-x * x) * (0.5F + 0.5F * smooth(clampf(1.0F - fabsf(x) * 0.3F, 0, 1)));
    }
    return d * P.tear;
}

// A cloth point to the world: the wave and the twist.
typedef struct V3 { f32 x, y, z; } V3;

// What the mouse has done to the cloth: a grid of displacements (and velocities) over (u, v), a damped wave that carries on
// with the wind's animation instead of replacing it. The pole edge is pinned.
#define CG_U 36
#define CG_V 14
static struct { V3 d, v; } s_cg[CG_V][CG_U];
static bool s_cg_live, s_cg_skip;
static V3 cloth_d(f32 u, f32 v)
{
    f32 fu = clampf(u, 0, 1.3F) / 1.3F * (CG_U - 1), fv = (clampf(v, -1, 1) + 1.0F) * 0.5F * (CG_V - 1);
    s32 i0 = (s32)fu, j0 = (s32)fv;
    if (i0 > CG_U - 2) i0 = CG_U - 2;
    if (j0 > CG_V - 2) j0 = CG_V - 2;
    f32 a = fu - (f32)i0, b = fv - (f32)j0;
    V3 r = { 0, 0, 0 };
    for (s32 k = 0; k < 4; k++) {
        f32 wgt = ((k & 1) ? a : 1.0F - a) * ((k & 2) ? b : 1.0F - b);
        const V3 *d = &s_cg[j0 + (k >> 1)][i0 + (k & 1)].d;
        r.x += d->x * wgt, r.y += d->y * wgt, r.z += d->z * wgt;
    }
    f32 pin = clampf(u / 0.2F, 0, 1);
    pin = pin * pin * (3.0F - 2.0F * pin);
    return (V3){ r.x * pin, r.y * pin, r.z * pin };
}
static V3 cloth(f32 u, f32 v, f32 t)
{
    t *= 0.38F * P.wind;   // the wind: wave and twist run slowly (flicker and flutter keep real time)
    f32 s = clampf(u, 0, 1.3F);
    f32 amp = 0.04F + P.wave_amp * powf(s, 1.3F);
    f32 w1 = sinf(6.2832F * (P.wave_freq * s) - 1.5F * t + 0.7F * v);
    f32 w2 = sinf(6.2832F * (2.3F * s) - 2.6F * t + 1.9F * v + 1.3F);
    f32 z = amp * (w1 + 0.35F * w2);
    f32 sway = P.sway * amp * sinf(6.2832F * (0.95F * s) - 1.5F * t + 1.4F) + 0.3F * amp * sinf(6.2832F * (1.9F * s) - 2.4F * t);
    f32 th = P.twist * powf(s, 1.2F) * sinf(6.2832F * (P.twist_freq * s) - 0.7F * t + 0.4F);   // the ribbon's twist
    f32 half = P.half * (1.0F - P.taper * s);
    V3 p = { -1.45F + P.length * s, sway + v * half * cosf(th), z + v * half * sinf(th) };
    if (s_cg_live && !s_cg_skip) {
        V3 d = cloth_d(u, v);
        p.x += d.x, p.y += d.y, p.z += d.z;
    }
    return p;
}

// World to clip, with a slight yaw and pitch so the swell shows in depth.
static struct { f32 yaw, pit, zx, zy, ox, oy; } s_cam;   // the camera of the background being drawn

static void project(V3 p, f32 *cx, f32 *cy, f32 *depth)
{
    const f32 yaw = s_cam.yaw, pit = s_cam.pit;
    f32 cyw = cosf(yaw), syw = sinf(yaw), cp = cosf(pit), sp = sinf(pit);
    f32 x = p.x * cyw + p.z * syw, z = -p.x * syw + p.z * cyw;
    f32 y = p.y * cp - z * sp;
    z = p.y * sp + z * cp;
    f32 s = 2.1F / (3.4F + z);
    *cx = (x * s * s_cam.zx + s_cam.ox) * (s_pxh / s_pxw);
    *cy = (y + 0.02F) * s * s_cam.zy + s_cam.oy;
    *depth = z;
}

// ---- the mouse -----------------------------------------------------------------------------------------
// The mouse acts through each background's own state, not by nudging drawn points: a frame in which the cursor moved leaves an
// event (where, and the clip-space move), and every background turns it into an impulse on what it is made of (the cloth, the
// pieces of the disc, the keys, the buttons' outlines), which then lives on in that state. Seen end on, the mouse's ray is a
// point on the screen, so "hit" is a screen distance (mev_reach), nearer things (which project larger) reach farther.
static struct { f32 x, y, mx, my; bool on; } s_mev;   // this frame's move of the cursor, clip space
static f32 s_mdt = 0.016F, s_mpx, s_mpy;
static bool s_mhave;

static s32 s_reset_sims;   // set by flag_reset_sims; each simulation clears itself at its next build

void flag_reset_sims(void) { s_reset_sims = 7; }   // 1: cloth, 2: disc, 4: keys

void flag_mouse(f32 cx, f32 cy, bool present, f32 dt)
{
    s_mdt = dt < 0.0005F ? 0.016F : dt > 0.1F ? 0.1F : dt;
    s_mev.on = false;
    if (!present || !P.mouse_on) { s_mhave = false; return; }
    f32 mx = cx - s_mpx, my = cy - s_mpy;
    if (s_mhave && mx * mx + my * my > 1e-10F) s_mev = (typeof(s_mev)){ cx, cy, mx, my, true };
    s_mpx = cx, s_mpy = cy, s_mhave = true;
}

// How hard this frame's move reaches a clip point (0..1): a smooth falloff of the screen distance, scale = how large the thing reads.
static f32 mev_reach(f32 cx, f32 cy, f32 scale)
{
    if (!s_mev.on || s_scale <= 0.0F) return 0.0F;
    f32 dx = (cx - s_mev.x) * s_pxw * 0.5F / s_scale, dy = (cy - s_mev.y) * s_pxh * 0.5F / s_scale, R = P.mouse_radius * scale;
    f32 d2 = dx * dx + dy * dy;
    if (R < 1.0F || d2 >= R * R) return 0.0F;
    f32 q = 1.0F - sqrtf(d2) / R;
    return q * q;
}

// The cursor's move as world units at a depth under the current camera (x, y), given the perspective scale s there.
static void mev_world(f32 s, f32 zx, f32 zy, f32 *wx, f32 *wy)
{
    *wx = s_mev.mx * (s_pxw / s_pxh) / (s * zx + 1e-4F), *wy = s_mev.my / (s * zy + 1e-4F);
}

// ---- quads ---------------------------------------------------------------------------------------------
static void put(f32 x, f32 y, f32 qx, f32 qy, const f32 c[4])
{
    if (s_n >= MAX_VERTS) return;
    s_v[s_n++] = (FVert){ x, y, qx, qy, c[0], c[1], c[2], c[3] };
}

// A soft round point of diameter d.
static void dot(f32 x, f32 y, f32 d, const f32 c[4])
{
    f32 hx = d * s_scale * 0.5F / (s_pxw * 0.5F), hy = d * s_scale * 0.5F / (s_pxh * 0.5F);
    put(x - hx, y - hy, -1, -1, c); put(x + hx, y - hy, 1, -1, c); put(x + hx, y + hy, 1, 1, c);
    put(x - hx, y - hy, -1, -1, c); put(x + hx, y + hy, 1, 1, c); put(x - hx, y + hy, -1, 1, c);
}

// A glowing polyline in cloth space: a wide dim pass and a narrow bright one.
// A polyline as one ribbon of constant width w (720p pixels): the points share their joint vertices (the offset mitred, so a bend
// does not thin or pinch) and there is no overlap to add up into a bead. The colour's alpha varies from point to point.
static void ribbon(const f32 *px0, const f32 *py0, const f32 *al0, s32 n, f32 w, const f32 tint[3])
{
    if (n < 2) return;
    const f32 *px = px0, *py = py0, *al = al0;
    if (n > 256) n = 256;
    const f32 hwx = s_pxw * 0.5F, hwy = s_pxh * 0.5F, hw = w * s_scale * 0.5F;
    f32 lx_[2], ly_[2];   // (unused scratch to keep the arrays below simple)
    (void)lx_, (void)ly_;
    static f32 L[2][256], R[2][256];   // clip positions of the two edges, [0] x, [1] y
    if (n > 256) n = 256;
    f32 pvx = 0, pvy = 0;   // the previous segment's direction, in pixels
    f32 sx[256], sy[256];   // each segment's unit direction in pixels
    for (s32 i = 0; i + 1 < n; i++) {
        f32 dx = (px[i + 1] - px[i]) * hwx, dy = (py[i + 1] - py[i]) * hwy, l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-4F) dx = pvx, dy = pvy, l = 1.0F;
        sx[i] = dx / l, sy[i] = dy / l;
        pvx = sx[i], pvy = sy[i];
    }
    for (s32 i = 0; i < n; i++) {
        f32 tx, ty, m = 1.0F;
        if (i == 0) tx = sx[0], ty = sy[0];
        else if (i == n - 1) tx = sx[n - 2], ty = sy[n - 2];
        else {
            tx = sx[i - 1] + sx[i], ty = sy[i - 1] + sy[i];
            f32 tl = sqrtf(tx * tx + ty * ty);
            if (tl < 1e-3F) tx = sx[i], ty = sy[i], tl = 1.0F;
            tx /= tl, ty /= tl;
            f32 c = tx * sx[i] + ty * sy[i];   // cos of half the bend
            m = 1.0F / (c < 0.4F ? 0.4F : c);  // miter, limited
        }
        f32 ox = -ty * hw * m, oy = tx * hw * m;
        L[0][i] = px[i] + ox / hwx, L[1][i] = py[i] + oy / hwy;
        R[0][i] = px[i] - ox / hwx, R[1][i] = py[i] - oy / hwy;
    }
    for (s32 i = 0; i + 1 < n; i++) {
        f32 c0[4] = { tint[0], tint[1], tint[2], al[i] }, c1[4] = { tint[0], tint[1], tint[2], al[i + 1] };
        put(L[0][i], L[1][i], -1, 0, c0), put(R[0][i], R[1][i], 1, 0, c0), put(R[0][i + 1], R[1][i + 1], 1, 0, c1);
        put(L[0][i], L[1][i], -1, 0, c0), put(R[0][i + 1], R[1][i + 1], 1, 0, c1), put(L[0][i + 1], L[1][i + 1], -1, 0, c1);
    }
}

// fade drives the bright core; fade_glow (NULL: the same) the soft glow round it, so a stretch can lose its core and keep a lighter glow.
static void glow_emit2(const f32 *px, const f32 *py, const f32 *pz, const f32 *fade, const f32 *fade_glow, s32 n, f32 core_w, f32 glow_w, f32 bright, const f32 tint[3])
{
    f32 ag[256], ac[256], ah[256];
    if (n > 256) n = 256;
    for (s32 i = 0; i < n; i++) {
        f32 dep = 0.78F + 0.22F * clampf(1.0F - pz[i], 0, 1.6F);   // nearer: a little brighter
        f32 k = bright * dep * P.brightness;
        ac[i] = k * fade[i], ag[i] = k * (fade_glow ? fade_glow[i] : fade[i]) * P.glow_alpha;
        ah[i] = ag[i] * P.haze;
    }
    if (P.haze > 0.0F) ribbon(px, py, ah, n, glow_w * P.glow_w * P.haze_w, tint);   // the haze: a very wide, very faint pass, so the dark is lit blue near strands
    ribbon(px, py, ag, n, glow_w * P.glow_w, tint);
    ribbon(px, py, ac, n, core_w * P.core_w, tint);
}
static void glow_emit(const f32 *px, const f32 *py, const f32 *pz, const f32 *fade, s32 n, f32 core_w, f32 glow_w, f32 bright, const f32 tint[3])
{
    glow_emit2(px, py, pz, fade, NULL, n, core_w, glow_w, bright, tint);
}

// A glowing polyline in cloth space: a wide dim pass and a narrow bright one.
static void glow_line(const f32 (*uv)[2], const f32 *fade, s32 n, f32 t, f32 core_w, f32 glow_w, f32 bright, const f32 tint[3])
{
    f32 px[160], py[160], pz[160];
    for (s32 i = 0; i < n; i++) project(cloth(uv[i][0], uv[i][1], t), &px[i], &py[i], &pz[i]);
    glow_emit(px, py, pz, fade, n, core_w, glow_w, bright, tint);
}

// The same for points already in the world.
static void glow_world(const V3 *pts, const f32 *fade, s32 n, f32 core_w, f32 glow_w, f32 bright, const f32 tint[3])
{
    f32 px[160], py[160], pz[160];
    for (s32 i = 0; i < n; i++) project(pts[i], &px[i], &py[i], &pz[i]);
    glow_emit(px, py, pz, fade, n, core_w, glow_w, bright, tint);
}

#define WHITE P.white
#define HAIR P.hair_tint

static f32 ssf(f32 a, f32 b, f32 x) { return smooth(clampf((x - a) / (b - a), 0, 1)); }

// A green light of the insects: a soft halo and a hot core.
// How lit an insect is at time t, from its own flicker: `rate` steps a second, a hashed value per step, lit when it is above 1 - duty
// (the steps cross-faded when insect_soft > 0), dim otherwise; and the fast shimmer on top. ph is its own phase.
static f32 insect_flick(u32 sd, f32 t, f32 rate, f32 ph)
{
    f32 x = t * rate + ph * 50.0F, k = floorf(x), f = x - k;
    f32 h0 = hash_f((u32)(s32)k * 31U + sd), h1 = hash_f((u32)((s32)k + 1) * 31U + sd);
    f32 hard = h0 > 1.0F - P.insect_duty ? 1.0F : 0.0F;
    f32 sv = h0 + (h1 - h0) * smooth(f);
    f32 soft = ssf(1.0F - P.insect_duty - 0.12F, 1.0F - P.insect_duty + 0.12F, sv);
    f32 on = hard + (soft - hard) * clampf(P.insect_soft, 0.0F, 1.0F);
    return P.insect_dim + (1.0F - P.insect_dim) * on;
}
static f32 insect_twink(f32 t, f32 pr, f32 ph)
{
    f32 sh = 0.5F - 0.5F * sinf(t * (20.0F + 30.0F * pr) * P.insect_twrate + ph * 90.0F);
    return 1.0F - P.insect_twinkle * 0.35F * sh;
}

static void insect_at(f32 cx, f32 cy, f32 life, f32 size);
static void insect(f32 u, f32 v, f32 t, f32 life, f32 size)
{
    f32 cx, cy, dz;
    project(cloth(u, v, t), &cx, &cy, &dz);
    insect_at(cx, cy, life, size);
}
static void insect_at(f32 cx, f32 cy, f32 life, f32 size)
{
    f32 cg[4] = { P.green[0], P.green[1], P.green[2], 0.70F * life * P.insect_halo };
    f32 hot = P.insect_hot;
    f32 cc[4] = { P.green[0] * (1.0F - hot) + hot, P.green[1] * (1.0F - hot) + hot, P.green[2] * (1.0F - hot) + hot, 1.00F * life };
    dot(cx, cy, size * P.insect_size, cg);
    dot(cx, cy, P.insect_core, cc);
}

// One split hair: a short curling thread that leaves the cloth at (u0, v0), heading along v by dirv.
static void hair(f32 u0, f32 v0, f32 dirv, u32 sd, f32 lenscale, f32 t)
{
    f32 r0 = hash_f(sd), r1 = hash_f(sd + 1), r2 = hash_f(sd + 2), r3 = hash_f(sd + 3);
    f32 len = (0.010F + 0.17F * r2 * r2 * r2 + 0.02F * r3) * lenscale * P.hair_len;
    const s32 K = 8;
    f32 uv[8][2], fd[8];
    f32 u = u0, v = v0, curl = (r3 - 0.5F) * 6.0F;
    for (s32 k = 0; k < K; k++) {
        f32 kf = (f32)k / (K - 1);
        uv[k][0] = u, uv[k][1] = v;
        fd[k] = 0.80F * (1.0F - kf) * (1.0F - kf) + 0.04F;
        f32 flut = 0.045F * sinf(t * (0.8F + 0.9F * r1) + r0 * 40.0F + kf * 5.0F) * kf;
        u += len / K * (0.55F + 0.45F * cosf(curl * kf));
        v += (len / K) * (dirv * 2.0F + 1.6F * sinf(curl * kf + r0 * 6.28F)) * 0.9F + flut * 0.5F;
    }
    glow_line(uv, fd, K, t, 0.8F, 4.0F, (0.5F + 0.35F * r1) * P.hair_bright, HAIR);
}

// ---- strikes: the insect that lands, shoots off, and leaves a bite that travels ---------------------------------------
// Variant B of the insects. One event on an outline: the insect appears at a point and flickers in, darts away with a short trail,
// and where it landed a bite opens that travels along the outline the way the crawling insect did, the outline there losing its
// core (and keeping a lighter glow), then heals. Each outline has its own stream of events, a pure function of the time.
typedef struct Strike { bool on; f32 phase, pos, dir; u32 seed; } Strike;

static Strike strike_at(u32 sd, f32 t, f32 chance)
{
    f32 period = P.strike_period < 1.5F ? 1.5F : P.strike_period;
    f32 u = (t + hash_f(sd + 5U) * period) / period, k = floorf(u);
    u32 ks = sd * 131U + (u32)k * 977U + 7U;
    Strike st;
    st.phase = (u - k) * period;
    st.pos = hash_f(ks + 1U);
    st.dir = hash_f(ks + 2U) < 0.5F ? -1.0F : 1.0F;
    st.seed = ks;
    st.on = hash_f(ks + 3U) < chance && st.phase < 3.0F;
    return st;
}

// How much of the outline at distance d (of a closed outline of length per) is bitten, 0..1. The bite starts where the insect landed
// and travels on at `speed` (outline units a second) up to `maxlen`, with soft ends of width `soft`, then heals.
static f32 strike_bite(const Strike *st, f32 d, f32 per, f32 speed, f32 maxlen, f32 soft)
{
    if (!st->on || st->phase < 0.18F) return 0.0F;
    f32 len = speed * (st->phase - 0.18F);
    if (len > maxlen) len = maxlen;
    f32 rel = (d - st->pos * per) * st->dir;
    rel = fmodf(rel + per * 1.5F, per) - per * 0.5F;
    f32 a = ssf(-0.9F * soft, 0.3F * soft, rel) * (1.0F - ssf(len - 0.3F * soft, len + 0.9F * soft, rel));
    return a * (1.0F - ssf(1.8F, 3.0F, st->phase));
}

// The insect of a strike: 0 before it lands, then (flickering in) at the landing point, then shooting off. Gives how visible it is
// and how far along its dart it is (0..1, fast then slow); life 0 when it is not to be drawn.
static void strike_insect(const Strike *st, f32 *life, f32 *dart)
{
    *life = 0.0F, *dart = 0.0F;
    if (!st->on) return;
    f32 ph = st->phase;
    if (ph < 0.18F) {
        f32 fl = hash_f((u32)floorf(ph * 60.0F) * 31U + st->seed) > 0.3F ? 1.0F : 0.25F;
        *life = ssf(0.0F, 0.10F, ph) * fl;
    } else if (ph < 0.78F) {
        f32 tau = ph - 0.18F;
        *dart = 1.0F - expf(-tau * 7.0F);
        *life = 1.0F - ssf(0.10F, 0.60F, tau);
    }
}

#define NP 48
// A woven strand: cloth-space points from (us, vs) to ue, weaving across v. type picks the character:
// 0 sway (slow, wide), 1 kink (fast, small), 2 curl (straight then hooks away at its end), 3 taut (nearly straight).
static void strand(u32 sd, bool edge, f32 side, f32 v_mid, f32 us, f32 ue, f32 t)
{
    f32 r[8];
    for (s32 i = 0; i < 8; i++) r[i] = hash_f(sd + (u32)i * 7919U);
    f32 wsum = P.type_weights[0] + P.type_weights[1] + P.type_weights[2] + P.type_weights[3] + 1e-6F, pick = r[0] * wsum;
    s32 type = 3;
    for (s32 i = 0; i < 4; i++) { if (pick < P.type_weights[i]) { type = i; break; } pick -= P.type_weights[i]; }
    f32 amp = P.weave_amp * (type == 0 ? 0.05F + 0.09F * r[1] : type == 1 ? 0.010F + 0.025F * r[1] : type == 2 ? 0.02F + 0.04F * r[1] : 0.004F + 0.012F * r[1]);
    f32 frq = type == 0 ? 1.2F + 2.4F * r[2] : type == 1 ? 9.0F + 12.0F * r[2] : type == 2 ? 2.0F + 3.0F * r[2] : 2.0F + 4.0F * r[2];
    f32 ph = r[3] * 6.28F + t * P.weave_drift * (r[4] - 0.5F);   // the weave drifts slowly
    f32 curl = type == 2 ? (r[5] < 0.5F ? -1.0F : 1.0F) * (0.10F + 0.22F * r[6]) : 0.0F;
    f32 br = (edge ? 0.80F : 0.42F) * (0.6F + 0.4F * r[7]);
    f32 uv[NP][2], fd[NP];
    for (s32 k = 0; k < NP; k++) {
        f32 kf = (f32)k / (NP - 1);
        f32 u = us + (ue - us) * kf;
        f32 ramp = ssf(0.0F, 0.55F, kf);
        f32 v = v_mid;
        if (edge) v = side * (1.0F - P.edge_inset * powf(clampf((u - 0.28F) / 0.8F, 0, 1.5F), 1.3F) * (0.25F + 0.75F * r[1]));   // the edge frays inward
        v += amp * ramp * (sinf(6.2832F * frq * (u - us) + ph) + P.weave_cross * sinf(6.2832F * frq * 0.43F * (u - us) + 2.0F * ph + 1.0F));
        if (type == 2) v += curl * powf(clampf((kf - 0.62F) / 0.38F, 0, 1), 2.0F) * -side;
        uv[k][0] = u, uv[k][1] = v;
        f32 fin = edge ? 1.0F : ssf(0.0F, 0.25F, kf);
        fd[k] = fin * (powf(1.0F - kf, 1.4F) * 0.96F + 0.04F);
    }
    Strike sk = strike_at(sd + 41U, t, P.insect_mode == 1 ? P.insect_chance * 0.45F : 0.0F);
    if (sk.on)   // B: the bite a strike leaves travels along the strand (its core lost, a lighter glow kept by the minimum fade)
        for (s32 k = 0; k < NP; k++) fd[k] *= 1.0F - 0.92F * strike_bite(&sk, (f32)k, (f32)NP, 16.0F, 22.0F * P.strike_bite, 3.0F);
    glow_line(uv, fd, NP, t, type == 3 ? 1.2F : 0.9F, 5.0F, br, WHITE);

    // split hairs along the strand's far half, and at its end
    for (s32 h = 0; h < P.hairs; h++) {
        u32 hs = sd * 31U + (u32)h * 101U;
        f32 pk = h == 0 ? 0.97F : 0.45F + 0.5F * hash_f(hs);
        s32 k = (s32)(pk * (NP - 1));
        f32 sl = (uv[k][1] - uv[k > 0 ? k - 1 : 0][1]) / ((ue - us) / (NP - 1) + 1e-5F);
        hair(uv[k][0], uv[k][1], clampf(sl, -1.0F, 1.0F) * 0.4F + (hash_f(hs + 5) - 0.5F) * 0.9F, hs, h == 0 ? 1.0F : 0.55F, t);
    }
    if (P.insect_mode == 1) {
        // B: the insect lands on the strand, flickers and darts off; where it landed the strand is bitten, the bite travelling along it
        f32 life, dart;
        strike_insect(&sk, &life, &dart);
        if (life > 0.01F) {
            f32 fk = sk.pos * (NP - 1);
            s32 k0 = (s32)fk > NP - 2 ? NP - 2 : (s32)fk;
            f32 fr = fk - (f32)k0, cx, cy, dz;
            project(cloth(uv[k0][0] + (uv[k0 + 1][0] - uv[k0][0]) * fr, uv[k0][1] + (uv[k0 + 1][1] - uv[k0][1]) * fr, t), &cx, &cy, &dz);
            f32 th = hash_f(sk.seed + 11U) * 6.2832F, dd = 0.16F * P.strike_shot * dart, asp = s_pxh / s_pxw;
            f32 hx = cx + cosf(th) * dd * asp, hy = cy + sinf(th) * dd;
            if (dart > 0.02F) {
                f32 tx[6], ty[6], tz[6], tf[6];
                for (s32 k = 0; k < 6; k++) {
                    f32 f = (f32)k / 5.0F;
                    tx[k] = cx + (hx - cx) * f, ty[k] = cy + (hy - cy) * f, tz[k] = 0.5F, tf[k] = f * f * life;
                }
                glow_emit(tx, ty, tz, tf, 6, 0.9F, 5.0F, 1.1F, P.green);
            }
            insect_at(hx, hy, life * 1.6F, 11.0F);
        }
    } else
    if (r[7] > 1.0F - P.insect_chance) {
        f32 pr = r[2], pos = fmodf(r[5] + t * P.insect_speed * (0.015F + 0.05F * pr), 1.0F);
        f32 fk = pos * (NP - 1);
        s32 k0 = (s32)fk > NP - 2 ? NP - 2 : (s32)fk;
        f32 fr = fk - (f32)k0;
        f32 rate = 6.0F + 12.0F * pr;
        f32 on = insect_flick(sd, t, rate * P.insect_flicker, r[5]);
        f32 tw = insect_twink(t, pr, r[5]);
        insect(uv[k0][0] + (uv[k0 + 1][0] - uv[k0][0]) * fr, uv[k0][1] + (uv[k0 + 1][1] - uv[k0][1]) * fr, t, on * tw * fd[k0] * 1.4F, 10.0F + 6.0F * pr);
    }
}

typedef struct Edge { f32 uv[200][2]; f32 fade[200]; } Edge;

// The cursor's move pushes the cloth under it along the move (and toward the camera a little); the grid then rings and settles.
static void cloth_mouse_update(f32 t)
{
    if (s_reset_sims & 1) memset(s_cg, 0, sizeof s_cg), s_cg_live = false, s_reset_sims &= ~1;
    if (s_mev.on) {
        s_cg_skip = true;
        for (s32 j = 0; j < CG_V; j++)
            for (s32 i = 0; i < CG_U; i++) {
                V3 p = cloth(1.3F * (f32)i / (CG_U - 1), -1.0F + 2.0F * (f32)j / (CG_V - 1), t);
                f32 cx, cy, dz;
                project(p, &cx, &cy, &dz);
                f32 f = mev_reach(cx, cy, 1.0F);
                if (f <= 0.0F) continue;
                f32 wx, wy;
                mev_world(2.1F / (3.4F + dz), s_cam.zx, s_cam.zy, &wx, &wy);
                V3 *v = &s_cg[j][i].v;
                const f32 g = f * P.mouse_push * P.mouse_cloth * 0.04F;
                v->x += wx * g, v->y += wy * g, v->z -= sqrtf(wx * wx + wy * wy) * g * 0.7F;
            }
        s_cg_skip = false;
    }
    const f32 ks = P.mouse_restore * 0.2F, drag = 0.15F + P.mouse_drag, c2 = 6.0F, hh = s_mdt * 0.5F;
    bool live = false;
    for (s32 sub = 0; sub < 2; sub++) {
        static V3 acc[CG_V][CG_U];
        for (s32 j = 0; j < CG_V; j++)
            for (s32 i = 0; i < CG_U; i++) {
                const V3 *c = &s_cg[j][i].d, *l = &s_cg[j][i > 0 ? i - 1 : i].d, *r = &s_cg[j][i < CG_U - 1 ? i + 1 : i].d,
                         *dn = &s_cg[j > 0 ? j - 1 : j][i].d, *up = &s_cg[j < CG_V - 1 ? j + 1 : j][i].d;
                acc[j][i] = (V3){ c2 * (l->x + r->x + dn->x + up->x - 4.0F * c->x) - ks * c->x, c2 * (l->y + r->y + dn->y + up->y - 4.0F * c->y) - ks * c->y,
                                  c2 * (l->z + r->z + dn->z + up->z - 4.0F * c->z) - ks * c->z };
            }
        for (s32 j = 0; j < CG_V; j++)
            for (s32 i = 0; i < CG_U; i++) {
                V3 *d = &s_cg[j][i].d, *v = &s_cg[j][i].v;
                v->x += (acc[j][i].x - drag * v->x) * hh, v->y += (acc[j][i].y - drag * v->y) * hh, v->z += (acc[j][i].z - drag * v->z) * hh;
                d->x = clampf(d->x + v->x * hh, -0.35F, 0.35F), d->y = clampf(d->y + v->y * hh, -0.35F, 0.35F), d->z = clampf(d->z + v->z * hh, -0.35F, 0.35F);
                if (fabsf(d->x) + fabsf(d->y) + fabsf(d->z) + fabsf(v->x) + fabsf(v->y) + fabsf(v->z) > 1e-4F) live = true;
            }
    }
    s_cg_live = live;
}

static void build(f32 t)
{
    static Edge E;
    // the pole edge and its hem: the only whole outline left
    { f32 pts[48][2], pf[48];
      for (s32 i = 0; i < 48; i++) pts[i][0] = 0.0F, pts[i][1] = -1.0F + 2.0F * (f32)i / 47, pf[i] = 1.0F;
      glow_line(pts, pf, 48, t, 1.5F, 11.0F, 1.0F, WHITE);
      for (s32 i = 0; i < 48; i++) pts[i][0] = 0.018F, pf[i] = 0.35F;
      glow_line(pts, pf, 48, t, 1.0F, 6.0F, 0.8F, WHITE); }

    // the top and bottom edges: whole at the pole, thinning out as strands peel off them
    for (s32 sd = 0; sd < 2; sd++) {
        f32 side = sd ? -1.0F : 1.0F;
        for (s32 i = 0; i < 160; i++) {
            f32 u = 0.62F * (f32)i / 159;
            E.uv[i][0] = u, E.uv[i][1] = side;
            E.fade[i] = 1.0F - 0.80F * ssf(0.18F, 0.62F, u);
        }
        glow_line(E.uv, E.fade, 160, t, 1.5F, 11.0F, 1.0F, WHITE);
    }
    // strands peeling off both edges, then the weft that has come undone between them
    for (s32 sd = 0; sd < 2; sd++)
        for (s32 j = 0; j < P.edge_strands; j++) {
            u32 seed = (u32)(sd * 1000 + j) * 2654435761U + 3U + (u32)P.seed * 7919U;
            f32 r0 = hash_f(seed), r1 = hash_f(seed + 1);
            f32 us = P.fray_start + P.fray_spread * powf(r0, 1.1F);
            f32 ue = us + P.len_min + P.len_range * r1;
            strand(seed, true, sd ? -1.0F : 1.0F, 0, us, ue > 1.14F ? 1.14F : ue, t);
        }
    for (s32 j = 0; j < P.weft_strands; j++) {
        u32 seed = (u32)j * 40503U + 77777U + (u32)P.seed * 7919U;
        f32 r0 = hash_f(seed), r1 = hash_f(seed + 1);
        f32 v = -0.94F + 1.88F * ((f32)j + r0) / (f32)(P.weft_strands > 0 ? P.weft_strands : 1);
        f32 us = 0.50F + 0.30F * r1;
        f32 ue = 1.0F - tear_depth(v) * (0.5F + 0.5F * r0) + 0.12F * hash_f(seed + 2);
        if (ue < us + 0.12F) ue = us + 0.12F;
        strand(seed, false, 0, v, us, ue, t);
    }
    // a few motes loose in the air past the end, drifting off the cloth
    for (s32 m = 0; m < P.motes; m++) {
        u32 sd = (u32)m * 40503U + 9001U;
        f32 a = hash_f(sd), b = hash_f(sd + 1), c = hash_f(sd + 2);
        f32 ph = fmodf(a + t * (0.02F + 0.035F * c), 1.0F);
        f32 v = 1.0F - 2.0F * b;
        f32 u = 1.0F - tear_depth(v) + 0.04F + 0.45F * ph;
        f32 v2 = v + 0.25F * sinf(ph * 6.0F + b * 20.0F) * ph;
        f32 cx, cy, dz;
        project(cloth(u, v2, t), &cx, &cy, &dz);
        f32 on = hash_f((u32)floorf(t * (5.0F + 8.0F * c)) * 17U + sd) > 0.45F ? 1.0F : 0.0F;
        f32 al = on * (1.0F - ph);
        f32 cg[4] = { P.green[0], P.green[1], P.green[2], 0.50F * al }, cc[4] = { P.green[0] * 0.35F + 0.65F, P.green[1] * 0.35F + 0.65F, P.green[2] * 0.35F + 0.65F, 0.9F * al };
        dot(cx, cy, 9.0F, cg);
        dot(cx, cy, 2.5F, cc);
    }
}

// ---- the shattered disc -------------------------------------------------------------------------------
// A disc with its centre in the screen's top right corner that was hit near the middle, the way a real one breaks: a handful
// of jagged cracks run from the impact out through the rim, fanned over one side (and a stray on the other), leaving a few
// big pieces, one of them most of the disc. They have hardly moved, a crack opens a little, and short hairline fractures
// wander off the cracks without splitting anything. The hub and the data tracks are arcs about the centre kept where they
// cross a piece. Each piece is a wisp: its outline broken and fading, ghost strands running on past its corners, hairs and
// insects, all leaning with the wind.
#define DPOLY 120
#define DCR 14   // most cracks
#define DCP 24   // most points of a crack

typedef struct Cell { f32 x[DPOLY], y[DPOLY]; s32 n; f32 cx, cy, area; } Cell;

static bool in_poly(const Cell *p, f32 x, f32 y)   // even-odd: the pieces can be concave
{
    bool in = false;
    for (s32 i = 0, j = p->n - 1; i < p->n; j = i++)
        if (((p->y[i] > y) != (p->y[j] > y)) && x < (p->x[j] - p->x[i]) * (y - p->y[i]) / (p->y[j] - p->y[i]) + p->x[i]) in = !in;
    return in;
}

typedef struct Piece { V3 c; f32 cth, sth, ctx, stx, cty, sty, ph, flut; } Piece;

// A point of a piece in its own frame (about its middle) into the world: tumbled, placed, rippled by the wind.
static V3 piece_pt(const Piece *pc, f32 x, f32 y, f32 k, f32 tw)
{
    f32 x1 = x * pc->cth - y * pc->sth, y1 = x * pc->sth + y * pc->cth;
    f32 y2 = y1 * pc->ctx, z2 = y1 * pc->stx;
    f32 x3 = x1 * pc->cty + z2 * pc->sty, z3 = -x1 * pc->sty + z2 * pc->cty;
    f32 rip = sinf(tw * 1.6F + k * 0.30F + pc->ph) * pc->flut;
    return (V3){ pc->c.x + x3 + rip * -0.35F, pc->c.y + y2 + rip * -0.2F, pc->c.z + z3 + rip };
}

// A split hair leaving a piece at p, heading along d (a unit vector in the world), curling and fluttering.
static void hair_world(V3 p, V3 d, u32 sd, f32 t)
{
    f32 r0 = hash_f(sd), r1 = hash_f(sd + 1U), r2 = hash_f(sd + 2U);
    f32 len = (0.02F + 0.16F * r2 * r2 * r2) * P.hair_len;
    const s32 K = 7;
    V3 w[7];
    f32 fd[7], curl = (r1 - 0.5F) * 4.0F;
    V3 q = p;
    for (s32 k = 0; k < K; k++) {
        f32 kf = (f32)k / (K - 1);
        w[k] = q;
        fd[k] = 0.8F * (1.0F - kf) * (1.0F - kf) + 0.04F;
        f32 a = curl * kf + 0.5F * sinf(t * (0.8F + r0) + r0 * 40.0F + kf * 4.0F) * kf;
        f32 ca = cosf(a), sa = sinf(a);
        q.x += (d.x * ca - d.y * sa) * len / K;
        q.y += (d.x * sa + d.y * ca) * len / K;
        q.z += (r0 - 0.5F) * len / K * 0.6F;
    }
    glow_world(w, fd, K, 0.8F, 4.0F, (0.5F + 0.35F * r1) * P.hair_bright, HAIR);
}

// What the mouse has done to a piece: shifted (offset, velocity, in disc radii), turned in the plane and tipped. A weak spring
// (mouse_restore) eases it back toward its place over many seconds; until then it keeps what the cursor gave it.
typedef struct DMs { f32 ox, oy, vx, vy, th, w, tx, txv, ty, tyv; } DMs;

// The pieces' outlines as last drawn, in the disc's plane (disc radii), for the pieces to push each other out of the way.
static struct { f32 x[DPOLY], y[DPOLY]; s32 n; f32 cx, cy, r, mass; bool ok, moved; } s_dp[DCR];

static bool poly_has(s32 a, f32 px, f32 py)
{
    bool in = false;
    for (s32 i = 0, j = s_dp[a].n - 1; i < s_dp[a].n; j = i++)
        if (((s_dp[a].y[i] > py) != (s_dp[a].y[j] > py)) && px < (s_dp[a].x[j] - s_dp[a].x[i]) * (py - s_dp[a].y[i]) / (s_dp[a].y[j] - s_dp[a].y[i]) + s_dp[a].x[i]) in = !in;
    return in;
}

// For a point inside piece b: the way out through its nearest edge (a unit normal) and how far.
static f32 poly_out(s32 b, f32 px, f32 py, f32 *nx, f32 *ny)
{
    f32 best = 1e9F;
    for (s32 i = 0, j = s_dp[b].n - 1; i < s_dp[b].n; j = i++) {
        f32 ex = s_dp[b].x[i] - s_dp[b].x[j], ey = s_dp[b].y[i] - s_dp[b].y[j], l2 = ex * ex + ey * ey;
        if (l2 < 1e-10F) continue;
        f32 u = clampf(((px - s_dp[b].x[j]) * ex + (py - s_dp[b].y[j]) * ey) / l2, 0, 1), qx = s_dp[b].x[j] + ex * u - px, qy = s_dp[b].y[j] + ey * u - py, d = sqrtf(qx * qx + qy * qy);
        if (d < best) best = d, *nx = qx / (d + 1e-6F), *ny = qy / (d + 1e-6F);   // the way out: toward the nearest edge
    }
    return best;
}

static void build_disc(f32 t)
{
    const f32 tw = t * 0.38F * P.wind * P.disc_speed;
    const u32 sd0 = (u32)P.seed * 7919U + 4242U;
    const s32 K = P.disc_cracks < 2 ? 2 : P.disc_cracks > DCR ? DCR : P.disc_cracks;
    const f32 S = P.disc_scale, wob = P.disc_wobble;
    const f32 wx = -0.88F, wy = -0.47F;   // the wind: toward the lower left
    // where it was hit: a point a little off the centre, toward the visible side; every crack starts there
    const f32 a0 = 3.6F;
    const f32 ix = P.disc_impact * cosf(a0), iy = P.disc_impact * sinf(a0);
    // the cracks: jagged lines out from the impact to the rim, fanned over a sector (one stray on the far side)
    f32 ca[DCR];
    for (s32 i = 0; i < K; i++) {
        f32 u = (f32)i / (f32)(K - 1);
        ca[i] = a0 + (u - 0.5F) * P.disc_spread + (hash_f(sd0 + (u32)i * 31U) - 0.5F) * (P.disc_spread / (f32)K) * 0.8F;
    }
    if (K >= 5) ca[K - 1] = a0 + 3.0F + (hash_f(sd0 + 77U) - 0.5F) * 1.2F;
    for (s32 i = 1; i < K; i++)   // sorted by angle
        for (s32 j = i; j > 0 && ca[j] < ca[j - 1]; j--) { f32 tmp = ca[j]; ca[j] = ca[j - 1]; ca[j - 1] = tmp; }
    static f32 ckx[DCR][DCP], cky[DCR][DCP];
    s32 ckn[DCR];
    for (s32 i = 0; i < K; i++) {
        u32 cs = sd0 + (u32)i * 6151U + 5U;
        f32 h = ca[i], px = ix, py = iy;
        s32 n = 0;
        ckx[i][n] = px, cky[i][n] = py, n++;
        while (n < DCP) {
            f32 st = 0.07F + 0.07F * hash_f(cs + (u32)n * 3U);
            h += (hash_f(cs + (u32)n * 3U + 1U) - 0.5F) * 0.6F * wob;
            f32 qx = px + st * cosf(h), qy = py + st * sinf(h);
            if (qx * qx + qy * qy >= 1.0F || n == DCP - 1) {   // out through the rim: the last point lies on it
                f32 dx = qx - px, dy = qy - py, A = dx * dx + dy * dy, B = 2.0F * (px * dx + py * dy), C = px * px + py * py - 1.0F;
                f32 disc = B * B - 4.0F * A * C;
                f32 s2 = disc > 0 && A > 1e-9F ? (-B + sqrtf(disc)) / (2.0F * A) : 1.0F;
                if (qx * qx + qy * qy < 1.0F) { f32 l = sqrtf(qx * qx + qy * qy); qx /= l, qy /= l; }
                else qx = px + dx * s2, qy = py + dy * s2;
                ckx[i][n] = qx, cky[i][n] = qy, n++;
                break;
            }
            px = qx, py = qy;
            ckx[i][n] = px, cky[i][n] = py, n++;
        }
        ckn[i] = n;
    }
    // the angular span each piece keeps of the rim: the widest is the big one that stays put
    s32 big = 0;
    f32 span[DCR], bigspan = -1.0F;
    for (s32 i = 0; i < K; i++) {
        s32 n2 = (i + 1) % K;
        f32 ea = atan2f(cky[i][ckn[i] - 1], ckx[i][ckn[i] - 1]), eb = atan2f(cky[n2][ckn[n2] - 1], ckx[n2][ckn[n2] - 1]), da = eb - ea;
        while (da <= 0.0F) da += 6.2832F;
        span[i] = da;
        if (da > bigspan) bigspan = da, big = i;
    }
    static DMs dms[DCR];
    if (s_reset_sims & 2) memset(dms, 0, sizeof dms), memset(s_dp, 0, sizeof s_dp), s_reset_sims &= ~2;
    {   // collisions among the outlines last drawn: a vertex of one inside another is pushed out (the lighter piece more) and the push turns it too
        for (s32 a = 0; a < DCR; a++)
            for (s32 b = a + 1; b < DCR; b++) {
                if (!s_dp[a].ok || !s_dp[b].ok || (!s_dp[a].moved && !s_dp[b].moved)) continue;   // only what the mouse has stirred sets the others off
                f32 dx = s_dp[a].cx - s_dp[b].cx, dy = s_dp[a].cy - s_dp[b].cy, rr = s_dp[a].r + s_dp[b].r;
                if (dx * dx + dy * dy > rr * rr) continue;
                f32 pa[2] = { 0, 0 }, pb[2] = { 0, 0 }, ta = 0, tb = 0;
                s32 na = 0, nb = 0;
                for (s32 pass = 0; pass < 2; pass++) {   // a's vertices in b, then b's in a
                    const s32 v = pass ? b : a, o = pass ? a : b;
                    for (s32 k = 0; k < s_dp[v].n; k++) {
                        f32 px = s_dp[v].x[k], py = s_dp[v].y[k], nx = 0, ny = 0;
                        if (!poly_has(o, px, py)) continue;
                        f32 d = poly_out(o, px, py, &nx, &ny);
                        // the vertex leaves o along (nx, ny) by d: o gives way the other way, in proportion to its lightness
                        f32 tq = (px - s_dp[v].cx) * ny - (py - s_dp[v].cy) * nx;
                        if (pass) { pb[0] += nx * d, pb[1] += ny * d, nb++, tb += tq * d, pa[0] -= nx * d, pa[1] -= ny * d, na++; }
                        else { pa[0] += nx * d, pa[1] += ny * d, na++, ta += tq * d, pb[0] -= nx * d, pb[1] -= ny * d, nb++; }
                    }
                }
                f32 wa = 1.0F / s_dp[a].mass, wb = 1.0F / s_dp[b].mass, sa = wa / (wa + wb), sb = 1.0F - sa;
                if (na) { f32 k = 0.7F * sa / (f32)na; dms[a].ox += pa[0] * k, dms[a].oy += pa[1] * k, dms[a].vx += pa[0] * k * 6.0F, dms[a].vy += pa[1] * k * 6.0F, dms[a].w += ta * k * 6.0F; }
                if (nb) { f32 k = 0.7F * sb / (f32)nb; dms[b].ox += pb[0] * k, dms[b].oy += pb[1] * k, dms[b].vx += pb[0] * k * 6.0F, dms[b].vy += pb[1] * k * 6.0F, dms[b].w += tb * k * 6.0F; }
                (void)ta, (void)tb;
            }
        for (s32 a = 0; a < DCR; a++) s_dp[a].ok = false;
    }
    {
        const f32 ks = P.mouse_restore * 0.5F, dr = 0.8F + P.mouse_drag, hh = s_mdt;
        for (s32 i = 0; i < DCR; i++) {
            DMs *d = &dms[i];
            d->vx += (-ks * d->ox - dr * d->vx) * hh, d->vy += (-ks * d->oy - dr * d->vy) * hh, d->w += (-ks * d->th - dr * d->w) * hh;
            d->txv += (-ks * d->tx - dr * d->txv) * hh, d->tyv += (-ks * d->ty - dr * d->tyv) * hh;
            d->ox += d->vx * hh, d->oy += d->vy * hh, d->th += d->w * hh, d->tx += d->txv * hh, d->ty += d->tyv * hh;
        }
    }
    for (s32 w = 0; w < K; w++) {
        const s32 w2 = (w + 1) % K;
        u32 ps = sd0 + (u32)w * 4517U + 13U;
        if (w != big && hash_f(ps) < P.disc_lost) continue;   // gone
        static Cell cl;
        Cell *c = &cl;
        c->n = 0;
        for (s32 j = 0; j < ckn[w]; j++) c->x[c->n] = ckx[w][j], c->y[c->n] = cky[w][j], c->n++;                  // out along its first crack
        {
            f32 ea = atan2f(cky[w][ckn[w] - 1], ckx[w][ckn[w] - 1]);
            s32 arcn = (s32)(span[w] / 0.14F);
            if (arcn > 44) arcn = 44;
            for (s32 k = 1; k <= arcn; k++) {                                                                      // along the rim
                f32 a = ea + span[w] * (f32)k / (f32)(arcn + 1);
                c->x[c->n] = cosf(a), c->y[c->n] = sinf(a), c->n++;
            }
        }
        for (s32 j = ckn[w2] - 1; j >= 1 && c->n < DPOLY; j--) c->x[c->n] = ckx[w2][j], c->y[c->n] = cky[w2][j], c->n++;   // back along the next
        // the area and its centre of mass
        f32 ar = 0, mx = 0, my = 0;
        for (s32 k = 0; k < c->n; k++) {
            s32 k1 = (k + 1) % c->n;
            f32 cr = c->x[k] * c->y[k1] - c->x[k1] * c->y[k];
            ar += cr, mx += (c->x[k] + c->x[k1]) * cr, my += (c->y[k] + c->y[k1]) * cr;
        }
        if (fabsf(ar) < 1e-3F) continue;
        c->area = ar * 0.5F, c->cx = mx / (3.0F * ar), c->cy = my / (3.0F * ar);
        f32 h1 = hash_f(ps + 3U), h2 = hash_f(ps + 4U), h3 = hash_f(ps + 5U), h4 = hash_f(ps + 6U), h5 = hash_f(ps + 7U);
        // where it sits: eased off its place away from the impact (the big piece hardly moves)
        f32 vx = c->cx - ix, vy = c->cy - iy, vl = sqrtf(vx * vx + vy * vy) + 1e-4F;
        f32 big_k = 1.0F - 0.85F * fminf(1.0F, fabsf(c->area) / 1.6F);
        f32 push = P.disc_sep * (0.3F + 0.7F * h4) * (0.25F + vl) * 0.5F * big_k * (0.85F + 0.15F * sinf(tw * 0.8F + h5 * 6.28F));
        Piece pc;
        DMs *dm = &dms[w];
        pc.c = (V3){ P.disc_epi_x + (c->cx + vx / vl * push + dm->ox) * S, P.disc_epi_y + (c->cy + vy / vl * push + dm->oy) * S, (h3 - 0.5F) * 0.5F * P.disc_sep * big_k };
        f32 sway = sinf(tw * 0.5F + h4 * 6.28F) * 0.05F * P.disc_wind * (0.2F + big_k) * (0.3F + vl);
        pc.c.x += wx * sway, pc.c.y += wy * sway;
        f32 sp = P.disc_spin * big_k;
        f32 th = dm->th + (h1 - 0.5F) * 0.20F * sp + sp * 0.05F * sinf(tw * 0.4F + h2 * 6.28F), tx = dm->tx + sp * 0.35F * (h2 - 0.5F) * (0.6F + 0.4F * sinf(tw * 0.5F + h3 * 6.28F)),
            ty = dm->ty + sp * 0.35F * (h3 - 0.5F) * (0.6F + 0.4F * sinf(tw * 0.45F + h1 * 6.28F));
        pc.cth = cosf(th), pc.sth = sinf(th), pc.ctx = cosf(tx), pc.stx = sinf(tx), pc.cty = cosf(ty), pc.sty = sinf(ty);
        pc.ph = h4 * 6.28F;
        pc.flut = 0.03F * P.disc_wind * (0.5F + h5) * (0.4F + big_k);
        {   // this pose's outline in the disc's plane, for next frame's collisions (a pair is only tested when the mouse has stirred one of them)
            f32 cs = cosf(th), sn = sinf(th), mx0 = c->cx + vx / vl * push + dm->ox, my0 = c->cy + vy / vl * push + dm->oy, rmax = 0.0F;
            s_dp[w].n = c->n;
            for (s32 k = 0; k < c->n; k++) {
                f32 ax = c->x[k] - c->cx, ay = c->y[k] - c->cy;
                s_dp[w].x[k] = mx0 + ax * cs - ay * sn, s_dp[w].y[k] = my0 + ax * sn + ay * cs;
                f32 rd = sqrtf(ax * ax + ay * ay);
                if (rd > rmax) rmax = rd;
            }
            s_dp[w].cx = mx0, s_dp[w].cy = my0, s_dp[w].r = rmax, s_dp[w].mass = 0.3F + fabsf(c->area);
            s_dp[w].ok = true;
            s_dp[w].moved = fabsf(dm->vx) + fabsf(dm->vy) + fabsf(dm->w) + fabsf(dm->ox) + fabsf(dm->oy) + fabsf(dm->th) > 1e-3F;
        }
        {   // off the screen: skip
            f32 sx, sy, sz;
            project(pc.c, &sx, &sy, &sz);
            if (fabsf(sx) > 2.6F || fabsf(sy) > 2.6F) continue;
        }
        // the outline about the piece's middle; the rim's short edges are sampled once, the cracks three times
        V3 w3[DPOLY * 3];
        f32 fd[DPOLY * 3];
        s32 m = 0;
        for (s32 k = 0; k < c->n && m < DPOLY * 3 - 4; k++) {
            s32 k1 = (k + 1) % c->n;
            f32 ax = c->x[k] - c->cx, ay = c->y[k] - c->cy, bx = c->x[k1] - c->cx, by = c->y[k1] - c->cy;
            bool rimedge = c->x[k] * c->x[k] + c->y[k] * c->y[k] > 0.995F && c->x[k1] * c->x[k1] + c->y[k1] * c->y[k1] > 0.995F;
            s32 steps = rimedge ? 1 : 2;
            for (s32 q = 0; q < steps; q++) {
                f32 f = (f32)q / (f32)steps;
                w3[m] = piece_pt(&pc, (ax + (bx - ax) * f) * S, (ay + (by - ay) * f) * S, (f32)m, tw);
                m++;
            }
        }
        w3[m] = w3[0], m++;
        for (s32 k = 0; k < m; k++) {
            f32 nz = vnoise((f32)k * 0.5F + h2 * 40.0F + tw * 0.15F, (u32)P.seed + 31U);
            fd[k] = 0.05F + 0.95F * ssf(P.disc_eaten - 0.08F, P.disc_eaten + 0.08F, nz);
        }
        if (s_mev.on) {   // the cursor passing over any part of the piece (or its middle) shoves it along and spins it
            f32 fm = 0.0F, ccx, ccy, cdz;
            project(pc.c, &ccx, &ccy, &cdz);
            fm = mev_reach(ccx, ccy, 1.0F);
            for (s32 k = 0; k < m; k += 2) {
                f32 px2, py2, pz2;
                project(w3[k], &px2, &py2, &pz2);
                f32 fk = mev_reach(px2, py2, 1.0F);
                if (fk > fm) fm = fk;
            }
            if (fm > 0.0F) {
                f32 sc = 2.1F / (3.4F + cdz), wx2, wy2, rx = (ccx - s_mev.x) * (s_pxw / s_pxh) / (sc * s_cam.zx), ry = (ccy - s_mev.y) / (sc * s_cam.zy), mass = 1.0F / (0.3F + fabsf(c->area));
                mev_world(sc, s_cam.zx, s_cam.zy, &wx2, &wy2);
                dm->vx = clampf(dm->vx + wx2 / S * fm * P.mouse_push * mass * P.mouse_discpos, -0.25F, 0.25F), dm->vy = clampf(dm->vy + wy2 / S * fm * P.mouse_push * mass * P.mouse_discpos, -0.25F, 0.25F);
                dm->w = clampf(dm->w + (rx * wy2 - ry * wx2) / S * fm * P.mouse_discrot * mass, -5.0F, 5.0F);
            }
        }
        for (s32 s0 = 0; s0 < m - 1; s0 += 120) {
            s32 cnt = m - s0 < 121 ? m - s0 : 121;
            glow_world(&w3[s0], &fd[s0], cnt, 1.1F, 8.0F, 0.90F, WHITE);
        }
        // hairline fractures that do not split it: short jagged lines off the two cracks, into the piece
        for (s32 side = 0; side < 2; side++) {
            const s32 ck = side ? w2 : w;
            if (ckn[ck] < 4) continue;
            for (s32 b = 0; b < P.disc_branches; b++) {
                u32 bs = sd0 + (u32)ck * 977U + (u32)side * 313U + (u32)b * 131U + 9U;
                if (hash_f(bs) > 0.75F) continue;
                s32 v = 1 + (s32)(hash_f(bs + 1U) * (f32)(ckn[ck] - 2));
                f32 dx = ckx[ck][v + 1] - ckx[ck][v - 1], dy = cky[ck][v + 1] - cky[ck][v - 1], dl = sqrtf(dx * dx + dy * dy) + 1e-5F;
                f32 hd = atan2f(dy, dx) + (side ? -1.0F : 1.0F) * (0.45F + 0.7F * hash_f(bs + 2U));
                f32 px = ckx[ck][v], py = cky[ck][v], len = 0.07F + 0.22F * hash_f(bs + 3U) * hash_f(bs + 4U) * (0.6F + wob);
                V3 bw[6];
                f32 bf[6];
                (void)dl;
                for (s32 q = 0; q < 6; q++) {
                    f32 f = (f32)q / 5.0F;
                    bw[q] = piece_pt(&pc, (px - c->cx) * S, (py - c->cy) * S, (f32)q * 1.7F + (f32)b, tw);
                    bf[q] = 0.75F * (1.0F - f) + 0.05F;
                    hd += (hash_f(bs + 10U + (u32)q) - 0.5F) * 0.9F * wob;
                    px += cosf(hd) * len / 5.0F, py += sinf(hd) * len / 5.0F;
                }
                glow_world(bw, bf, 6, 0.9F, 5.0F, 0.6F, WHITE);
            }
        }
        // ghost strands: each crack runs on past its corners, a little off its line, and fades out
        for (s32 k = 0; k < c->n; k++) {
            s32 k1 = (k + 1) % c->n;
            if (c->x[k] * c->x[k] + c->y[k] * c->y[k] > 0.995F && c->x[k1] * c->x[k1] + c->y[k1] * c->y[k1] > 0.995F) continue;
            f32 ax = c->x[k] - c->cx, ay = c->y[k] - c->cy, bx = c->x[k1] - c->cx, by = c->y[k1] - c->cy;
            f32 ex2 = bx - ax, ey2 = by - ay, L = sqrtf(ex2 * ex2 + ey2 * ey2);
            if (L < 0.015F) continue;
            u32 es = ps * 17U + (u32)k * 53U;
            for (s32 g = 0; g < 2; g++) {
                f32 gr = hash_f(es + (u32)g * 7U), over = fminf(0.10F + 0.35F * hash_f(es + 20U + (u32)g), 0.30F / (L * S + 1e-3F)), off = (hash_f(es + 40U + (u32)g) - 0.5F) * 0.02F * P.disc_wisp;
                if (gr > 0.35F + 0.65F * P.disc_wisp) continue;
                const s32 M = 9;
                V3 gw[9];
                f32 gf[9];
                f32 nx = -ey2 / L, ny = ex2 / L;
                for (s32 q = 0; q < M; q++) {
                    f32 f = -over + (1.0F + 2.0F * over) * (f32)q / (f32)(M - 1);
                    f32 env = sinf(3.14159F * (f32)q / (f32)(M - 1));
                    gw[q] = piece_pt(&pc, (ax + ex2 * f + nx * off * (1.0F + 2.0F * env)) * S, (ay + ey2 * f + ny * off * (1.0F + 2.0F * env)) * S, (f32)q * 2.0F + (f32)g, tw);
                    gf[q] = env * env * (0.35F + 0.4F * hash_f(es + 60U + (u32)g));
                }
                glow_world(gw, gf, M, 0.9F, 5.0F, 0.65F, HAIR);
            }
        }
        // the hub and the data tracks: arcs about the disc's centre, kept where they cross the piece
        for (s32 ring = 0; ring < 5; ring++) {
            const bool hub = ring < 2;
            f32 rr, br;
            if (hub) rr = P.disc_hole * (ring ? 1.22F : 1.0F), br = ring ? 0.55F : 0.9F;
            else {
                if (P.disc_tracks < 0.01F) continue;
                rr = 0.45F + 0.17F * (f32)(ring - 2) + (hash_f(sd0 + (u32)ring * 11U) - 0.5F) * 0.05F, br = P.disc_tracks;
            }
            V3 tp[128];
            f32 tf[128];
            s32 tn = 0;
            const s32 TQ = 110;
            for (s32 q = 0; q <= TQ; q++) {
                f32 a = 6.2832F * (f32)q / (f32)TQ, xx = rr * cosf(a), yy = rr * sinf(a);
                bool inside = in_poly(c, xx, yy);
                if (inside && tn < 127) {
                    tp[tn] = piece_pt(&pc, (xx - c->cx) * S, (yy - c->cy) * S, (f32)q * 0.5F, tw);
                    tf[tn] = (hub ? 0.9F : 0.6F + 0.3F * vnoise((f32)q * 0.15F + (f32)ring * 9.0F, sd0 + 5U));
                    tn++;
                }
                if ((!inside || q == TQ) && tn > 1) glow_world(tp, tf, tn, hub ? 0.9F : 0.8F, 4.0F, br, hub ? WHITE : HAIR);
                if (!inside) tn = 0;
            }
        }
        // split hairs: streaming away on the wind
        for (s32 q = 0; q < P.disc_hairs; q++) {
            u32 hs = ps * 31U + (u32)q * 101U;
            s32 k = (s32)(hash_f(hs) * (f32)(m - 1));
            if (fd[k] < 0.5F) continue;
            V3 d = { (w3[k].x - pc.c.x) * 0.7F + wx * 0.9F, (w3[k].y - pc.c.y) * 0.7F + wy * 0.9F, 0 };
            f32 dlen = sqrtf(d.x * d.x + d.y * d.y) + 1e-4F;
            d.x /= dlen, d.y /= dlen;
            hair_world(w3[k], d, hs + 7U, t);
        }
        // insects walking the outline
        if (hash_f(ps + 9U) > 1.0F - P.insect_chance) {
            f32 pr = hash_f(ps + 10U), pos = fmodf(hash_f(ps + 11U) + t * P.insect_speed * (0.012F + 0.04F * pr), 1.0F);
            f32 fk = pos * (f32)(m - 1);
            s32 k0 = (s32)fk > m - 2 ? m - 2 : (s32)fk;
            f32 fr = fk - (f32)k0, rate = 6.0F + 12.0F * pr;
            f32 on = insect_flick(ps, t, rate * P.insect_flicker, hash_f(ps + 11U));
            f32 twk = insect_twink(t, pr, hash_f(ps + 12U));
            V3 p = { w3[k0].x + (w3[k0 + 1].x - w3[k0].x) * fr, w3[k0].y + (w3[k0 + 1].y - w3[k0].y) * fr, w3[k0].z + (w3[k0 + 1].z - w3[k0].z) * fr };
            f32 cx, cy, dz;
            project(p, &cx, &cy, &dz);
            insect_at(cx, cy, on * twk * fd[k0] * 1.6F, 14.0F + 8.0F * pr);
        }
    }
    // loose motes streaming off from the hub on the wind
    for (s32 mo = 0; mo < P.motes; mo++) {
        u32 sd = (u32)mo * 40503U + 9001U;
        f32 b = hash_f(sd + 1U), c = hash_f(sd + 2U);
        f32 ph = fmodf(hash_f(sd + 3U) + t * (0.02F + 0.035F * c), 1.0F);
        f32 r = (0.25F + 1.0F * b) * S * 0.9F + 0.5F * ph;
        f32 a = 3.1416F + 1.7F * (hash_f(sd + 4U) - 0.3F);   // down and left of the hub
        V3 p = { P.disc_epi_x + r * cosf(a) + wx * ph * 0.6F, P.disc_epi_y + r * sinf(a) + wy * ph * 0.6F, (c - 0.5F) * 0.6F };
        f32 cx, cy, dz;
        project(p, &cx, &cy, &dz);
        f32 on = hash_f((u32)floorf(t * (5.0F + 8.0F * c)) * 17U + sd) > 0.45F ? 1.0F : 0.0F;
        f32 al = on * (1.0F - ph);
        f32 cg[4] = { P.green[0], P.green[1], P.green[2], 0.50F * al }, cc[4] = { P.green[0] * 0.35F + 0.65F, P.green[1] * 0.35F + 0.65F, P.green[2] * 0.35F + 0.65F, 0.9F * al };
        dot(cx, cy, 9.0F, cg);
        dot(cx, cy, 2.5F, cc);
    }
}

// ---- the scattered keyboard ---------------------------------------------------------------------------
// A full-size keyboard (function row, main block, navigation cluster, numpad), each keycap a little truncated pyramid
// drawn as glowing edges: the base, the smaller top, the four sides and a dish across the top. Every key has been knocked
// off its slot, a few a little and a few far, tumbled and lifted, and the whole board lies at a slant. The outlines are
// eaten away in places, hairs stream off the corners, insects walk the edges, all in the wind.
typedef struct KeyDef { f32 x, y, w, h; } KeyDef;

static s32 layout_keys(KeyDef *k)
{
    s32 n = 0;
#define KADD(x_, y_, w_, h_) k[n++] = (KeyDef){ (x_), (y_), (w_), (h_) }
    KADD(0, 0, 1, 1);                                                                      // Esc
    for (s32 i = 0; i < 4; i++) KADD(2.0F + (f32)i, 0, 1, 1), KADD(6.5F + (f32)i, 0, 1, 1), KADD(11.0F + (f32)i, 0, 1, 1);   // F1..F12
    for (s32 i = 0; i < 3; i++) KADD(15.25F + (f32)i, 0, 1, 1);                            // PrtSc ScrLk Pause
    for (s32 i = 0; i < 13; i++) KADD((f32)i, 1.5F, 1, 1);                                 // ` 1..0 - =
    KADD(13, 1.5F, 2, 1);                                                                  // Backspace
    for (s32 i = 0; i < 3; i++) KADD(15.25F + (f32)i, 1.5F, 1, 1);                         // Ins Home PgUp
    for (s32 i = 0; i < 4; i++) KADD(18.5F + (f32)i, 1.5F, 1, 1);                          // NumLock / * -
    KADD(0, 2.5F, 1.5F, 1);                                                                // Tab
    for (s32 i = 0; i < 12; i++) KADD(1.5F + (f32)i, 2.5F, 1, 1);
    KADD(13.5F, 2.5F, 1.5F, 1);                                                            // backslash
    for (s32 i = 0; i < 3; i++) KADD(15.25F + (f32)i, 2.5F, 1, 1);                         // Del End PgDn
    for (s32 i = 0; i < 3; i++) KADD(18.5F + (f32)i, 2.5F, 1, 1);                          // 7 8 9
    KADD(21.5F, 2.5F, 1, 2);                                                               // numpad +
    KADD(0, 3.5F, 1.75F, 1);                                                               // Caps
    for (s32 i = 0; i < 11; i++) KADD(1.75F + (f32)i, 3.5F, 1, 1);
    KADD(12.75F, 3.5F, 2.25F, 1);                                                          // Enter
    for (s32 i = 0; i < 3; i++) KADD(18.5F + (f32)i, 3.5F, 1, 1);                          // 4 5 6
    KADD(0, 4.5F, 2.25F, 1);                                                               // LShift
    for (s32 i = 0; i < 10; i++) KADD(2.25F + (f32)i, 4.5F, 1, 1);
    KADD(12.25F, 4.5F, 2.75F, 1);                                                          // RShift
    KADD(16.25F, 4.5F, 1, 1);                                                              // Up
    for (s32 i = 0; i < 3; i++) KADD(18.5F + (f32)i, 4.5F, 1, 1);                          // 1 2 3
    KADD(21.5F, 4.5F, 1, 2);                                                               // numpad Enter
    for (s32 i = 0; i < 3; i++) KADD(1.25F * (f32)i, 5.5F, 1.25F, 1);                      // Ctrl Win Alt
    KADD(3.75F, 5.5F, 6.25F, 1);                                                           // Space
    for (s32 i = 0; i < 4; i++) KADD(10.0F + 1.25F * (f32)i, 5.5F, 1.25F, 1);              // Alt Win Menu Ctrl
    for (s32 i = 0; i < 3; i++) KADD(15.25F + (f32)i, 5.5F, 1, 1);                         // Left Down Right
    KADD(18.5F, 5.5F, 2, 1);                                                               // 0
    KADD(20.5F, 5.5F, 1, 1);                                                               // .
#undef KADD
    return n;
}

// The sets of keys that stay together when the board is pushed apart (0: a key on its own).
enum { KG_NONE, KG_ARROWS, KG_WASD, KG_NUMPAD, KG_F1, KG_F2, KG_F3, KG_LEFT, KG_NAV, KG_PRINT, KG_RMOD, KG_COUNT };
static bool kat(const KeyDef *k, f32 x, f32 y) { return fabsf(k->x - x) < 0.05F && fabsf(k->y - y) < 0.05F; }
static s32 key_group(const KeyDef *k)
{
    if (k->x >= 18.4F && k->y >= 1.4F) return KG_NUMPAD;
    if (k->x >= 15.2F && k->x < 18.4F && k->y >= 4.4F) return KG_ARROWS;                   // up, left, down, right
    if (k->x >= 15.2F && k->x < 18.4F && k->y >= 1.4F) return KG_NAV;                      // Ins Home PgUp / Del End PgDn
    if (k->x >= 15.2F && k->y < 0.1F) return KG_PRINT;                                    // PrtSc ScrLk Pause
    if (kat(k, 2.5F, 2.5F) || kat(k, 1.75F, 3.5F) || kat(k, 2.75F, 3.5F) || kat(k, 3.75F, 3.5F)) return KG_WASD;
    if (k->y < 0.1F && k->x >= 1.9F && k->x < 5.1F) return KG_F1;                         // the F key islands
    if (k->y < 0.1F && k->x >= 6.4F && k->x < 10.6F) return KG_F2;
    if (k->y < 0.1F && k->x >= 10.9F && k->x < 14.1F) return KG_F3;
    if (kat(k, 0, 1.5F) || kat(k, 0, 2.5F) || kat(k, 0, 3.5F) || kat(k, 0, 4.5F) || kat(k, 0, 5.5F) || kat(k, 1.25F, 5.5F) || kat(k, 2.5F, 5.5F)) return KG_LEFT;   // tilde, tab, caps, shift, ctrl win alt
    if (k->y >= 5.4F && k->x >= 9.9F && k->x < 15.0F) return KG_RMOD;
    return KG_NONE;
}

// A rotation about x, then y, then z (angles in radians), as a row-major 3x3, and a vector through it.
static void rot3(f32 ax, f32 ay, f32 az, f32 m[9])
{
    f32 cx = cosf(ax), sx = sinf(ax), cy = cosf(ay), sy = sinf(ay), cz = cosf(az), sz = sinf(az);
    m[0] = cz * cy, m[1] = cz * sy * sx - sz * cx, m[2] = cz * sy * cx + sz * sx;
    m[3] = sz * cy, m[4] = sz * sy * sx + cz * cx, m[5] = sz * sy * cx - cz * sx;
    m[6] = -sy, m[7] = cy * sx, m[8] = cy * cx;
}
static V3 mul3(const f32 m[9], f32 x, f32 y, f32 z) { return (V3){ m[0] * x + m[1] * y + m[2] * z, m[3] * x + m[4] * y + m[5] * z, m[6] * x + m[7] * y + m[8] * z }; }

// One drifting body (an island of keys, or a single key): where it is and how it is turned at time tk. A pure function of the
// time, so nothing is stored: it drifts at a constant velocity across a field wider than the view by its own radius on each
// side and wraps there, so it goes wholly out of sight before it reappears on the other side. Each has its own depth, which is
// what makes some bigger than others.
typedef struct KBody { f32 x, y, z, kw, m[9]; } KBody;

// What the mouse has done to a body: knocked along (an offset that the drift carries on from, with its velocity) and turned (angles
// added to its tumble, with their rates). Nothing pulls it back: it keeps the new course, losing speed only slowly (mouse_drag).
typedef struct KMs { f32 ox, oy, vx, vy, ax, ay, az, wx, wy, wz; } KMs;

static KBody body_state(u32 bs, f32 R, f32 slow, f32 tk, const KMs *ms)
{
    KBody b;
    const f32 aspect = s_pxw / s_pxh, zoom = P.key_zoom;
    f32 hz = hash_f(bs + 1U);
    b.z = (hz - 0.35F) * 3.3F * P.key_depth;
    f32 dsc = (3.4F + b.z) / 2.1F;                       // 1 / the perspective scale at this depth
    f32 hx = aspect * dsc / zoom, hy = dsc / zoom - 0.02F;   // the half-extent of the view at this depth
    f32 lx = 2.0F * (hx + R), ly = 2.0F * (hy + R);
    f32 sp = (0.05F + 0.10F * hash_f(bs + 2U)) * slow, dir = hash_f(bs + 3U) * 6.2832F;
    f32 u = fmodf(hash_f(bs + 4U) * lx + cosf(dir) * sp * tk + ms->ox, lx), v = fmodf(hash_f(bs + 5U) * ly + sinf(dir) * sp * tk + ms->oy, ly);
    if (u < 0) u += lx;
    if (v < 0) v += ly;
    b.x = -hx - R + u, b.y = -hy - R + v;
    const f32 spin = 0.22F * P.key_spin * slow;
    rot3(hash_f(bs + 6U) * 6.2832F + (hash_f(bs + 9U) - 0.5F) * 2.0F * spin * tk + ms->ax, hash_f(bs + 7U) * 6.2832F + (hash_f(bs + 10U) - 0.5F) * 2.0F * spin * tk + ms->ay,
         hash_f(bs + 8U) * 6.2832F + (hash_f(bs + 11U) - 0.5F) * 2.0F * spin * tk + ms->az, b.m);
    f32 sc = 2.1F / (3.4F + b.z);
    b.kw = clampf(sqrtf(sc / 0.62F), 0.7F, 1.35F);       // nearer reads thicker
    return b;
}

static void build_keys(f32 t)
{
    const f32 tk = t * P.key_speed;
    const u32 sd0 = (u32)P.seed * 7919U + 777U;
    const f32 U = P.key_unit, gap = 0.14F * U;
    const f32 wx = -0.88F, wy = -0.47F;
    KeyDef kd[140];
    const s32 nk = layout_keys(kd);
    // each key's slot on the board, and the islands' middles and reach
    f32 slx[140], sly[140], gcx[KG_COUNT] = { 0 }, gcy[KG_COUNT] = { 0 }, grad[KG_COUNT] = { 0 };
    s32 gid[140], gnn[KG_COUNT] = { 0 };
    for (s32 i = 0; i < nk; i++) {
        f32 rowf = kd[i].y < 0.1F ? 0.0F : kd[i].y - 0.5F;
        slx[i] = (kd[i].x + kd[i].w * 0.5F - 11.25F) * U;
        sly[i] = (2.5F - (rowf + (kd[i].h - 1.0F) * 0.5F)) * U;
        gid[i] = key_group(&kd[i]);
        if (gid[i]) gcx[gid[i]] += slx[i], gcy[gid[i]] += sly[i], gnn[gid[i]]++;
    }
    for (s32 g = 1; g < KG_COUNT; g++)
        if (gnn[g]) gcx[g] /= (f32)gnn[g], gcy[g] /= (f32)gnn[g];
    for (s32 i = 0; i < nk; i++)
        if (gid[i]) {
            f32 dx = slx[i] - gcx[gid[i]], dy = sly[i] - gcy[gid[i]], r = sqrtf(dx * dx + dy * dy) + 0.6F * U * kd[i].w;
            if (r > grad[gid[i]]) grad[gid[i]] = r;
        }
    // the bodies: the islands (rigid, heavier, a little slower) and every other key on its own
    KBody body[KG_COUNT + 140];
    f32 brad[KG_COUNT + 140];
    static KMs kms[KG_COUNT + 140];
    if (s_reset_sims & 4) memset(kms, 0, sizeof kms), s_reset_sims &= ~4;
    {   // the state the mouse left: carried on one frame
        const f32 dk = expf(-s_mdt * P.mouse_drag), dw = expf(-s_mdt * P.mouse_drag * 1.5F);
        for (s32 i = 0; i < KG_COUNT + 140; i++) {
            KMs *k = &kms[i];
            k->ox = fmodf(k->ox + k->vx * s_mdt, 64.0F), k->oy = fmodf(k->oy + k->vy * s_mdt, 64.0F);
            k->ax = fmodf(k->ax + k->wx * s_mdt, 6.2832F), k->ay = fmodf(k->ay + k->wy * s_mdt, 6.2832F), k->az = fmodf(k->az + k->wz * s_mdt, 6.2832F);
            k->vx *= dk, k->vy *= dk, k->wx *= dw, k->wy *= dw, k->wz *= dw;
        }
    }
    for (s32 g = 1; g < KG_COUNT; g++)
        if (gnn[g]) brad[g] = grad[g] + 0.3F * U, body[g] = body_state(sd0 + (u32)g * 6151U + 13U, brad[g], 0.6F, tk, &kms[g]);
    for (s32 i = 0; i < nk; i++)
        if (!gid[i]) brad[KG_COUNT + i] = 0.9F * U * kd[i].w + P.key_height * U + 0.1F, body[KG_COUNT + i] = body_state(sd0 + (u32)(KG_COUNT + i) * 6151U + 13U, brad[KG_COUNT + i], 1.0F, tk, &kms[KG_COUNT + i]);
    if (s_mev.on)   // the cursor's move hits whatever it passes over: a shove along the move and a spin from where it struck
        for (s32 bi = 0; bi < KG_COUNT + 140; bi++) {
            const bool real = bi < KG_COUNT ? (bi >= 1 && gnn[bi]) : (bi - KG_COUNT < nk && !gid[bi - KG_COUNT]);
            if (!real) continue;
            f32 cx, cy, dz;
            project((V3){ body[bi].x, body[bi].y, body[bi].z }, &cx, &cy, &dz);
            f32 sc = 2.1F / (3.4F + dz), f = mev_reach(cx, cy, body[bi].kw);
            if (f <= 0.0F) continue;
            f32 wx, wy, rx = (cx - s_mev.x) * (s_pxw / s_pxh) / (sc * s_cam.zx), ry = (cy - s_mev.y) / (sc * s_cam.zy), mass = 1.0F / (0.4F + 3.0F * brad[bi]);
            mev_world(sc, s_cam.zx, s_cam.zy, &wx, &wy);
            KMs *k = &kms[bi];
            k->vx = clampf(k->vx + wx * f * P.mouse_push * mass, -2.0F, 2.0F), k->vy = clampf(k->vy + wy * f * P.mouse_push * mass, -2.0F, 2.0F);
            k->wz = clampf(k->wz + (rx * wy - ry * wx) * f * P.mouse_spin * mass * 4.0F, -5.0F, 5.0F);
            k->wy = clampf(k->wy + wx * f * P.mouse_spin * mass, -5.0F, 5.0F), k->wx = clampf(k->wx - wy * f * P.mouse_spin * mass, -5.0F, 5.0F);
        }
    {   // collisions: each key is a few circles (a long key a row of them) in its body's plane; a body the mouse has set moving pushes what it meets
        typedef struct { f32 x, y, z, r; s32 bi; } KC;
        static KC kc[600];
        s32 ncc = 0;
        for (s32 i = 0; i < nk && ncc < 592; i++) {
            if (hash_f(sd0 + (u32)i * 2909U + 5U) < P.key_missing) continue;
            const s32 bi = gid[i] ? gid[i] : KG_COUNT + i;
            const KBody *B = &body[bi];
            f32 rx = gid[i] ? slx[i] - gcx[gid[i]] : 0.0F, ry = gid[i] ? sly[i] - gcy[gid[i]] : 0.0F;
            const bool alongx = kd[i].w >= kd[i].h;
            f32 lng = alongx ? kd[i].w : kd[i].h, sht = alongx ? kd[i].h : kd[i].w;
            s32 nc2 = (s32)ceilf(lng / sht - 0.01F);
            if (nc2 < 1) nc2 = 1;
            if (nc2 > 7) nc2 = 7;
            for (s32 c = 0; c < nc2; c++) {
                f32 off = (((f32)c + 0.5F) / (f32)nc2 - 0.5F) * lng * U;
                V3 q = mul3(B->m, rx + (alongx ? off : 0.0F), ry + (alongx ? 0.0F : off), 0.0F);
                kc[ncc++] = (KC){ B->x + q.x, B->y + q.y, B->z, 0.5F * U * sht * 0.92F, bi };
            }
        }
        for (s32 a = 0; a < ncc; a++)
            for (s32 b = a + 1; b < ncc; b++) {
                if (kc[a].bi == kc[b].bi || fabsf(kc[a].z - kc[b].z) > 0.35F) continue;
                f32 dx = kc[a].x - kc[b].x, dy = kc[a].y - kc[b].y, rr = kc[a].r + kc[b].r;
                if (dx * dx + dy * dy >= rr * rr) continue;
                KMs *ka = &kms[kc[a].bi], *kb = &kms[kc[b].bi];
                const f32 act = 4e-4F;   // only a body that is moving (the mouse set it going) sets others off
                if (ka->vx * ka->vx + ka->vy * ka->vy + ka->wz * ka->wz + ka->wx * ka->wx + ka->wy * ka->wy < act &&
                    kb->vx * kb->vx + kb->vy * kb->vy + kb->wz * kb->wz + kb->wx * kb->wx + kb->wy * kb->wy < act)
                    continue;
                f32 d = sqrtf(dx * dx + dy * dy) + 1e-5F, nx = dx / d, ny = dy / d, pen = rr - d;
                f32 ma = 0.4F + 3.0F * brad[kc[a].bi], mb = 0.4F + 3.0F * brad[kc[b].bi], sa = (1.0F / ma) / (1.0F / ma + 1.0F / mb), sb = 1.0F - sa;
                f32 ta = (kc[a].x - body[kc[a].bi].x) * ny - (kc[a].y - body[kc[a].bi].y) * nx, tb = (kc[b].x - body[kc[b].bi].x) * ny - (kc[b].y - body[kc[b].bi].y) * nx;
                ka->ox += nx * pen * sa * 0.5F, ka->oy += ny * pen * sa * 0.5F, ka->vx = clampf(ka->vx + nx * pen * sa * 3.0F, -2.0F, 2.0F), ka->vy = clampf(ka->vy + ny * pen * sa * 3.0F, -2.0F, 2.0F);
                kb->ox -= nx * pen * sb * 0.5F, kb->oy -= ny * pen * sb * 0.5F, kb->vx = clampf(kb->vx - nx * pen * sb * 3.0F, -2.0F, 2.0F), kb->vy = clampf(kb->vy - ny * pen * sb * 3.0F, -2.0F, 2.0F);
                ka->wz = clampf(ka->wz + ta * pen * sa * 6.0F, -5.0F, 5.0F), kb->wz = clampf(kb->wz - tb * pen * sb * 6.0F, -5.0F, 5.0F);
            }
    }
    for (s32 i = 0; i < nk; i++) {
        u32 ks = sd0 + (u32)i * 2909U + 5U;
        if (hash_f(ks) < P.key_missing) continue;
        f32 h2 = hash_f(ks + 2U), h3 = hash_f(ks + 3U), h5 = hash_f(ks + 5U);
        const s32 g = gid[i];
        const KBody *B = &body[g ? g : KG_COUNT + i];
        const f32 relx = g ? slx[i] - gcx[g] : 0.0F, rely = g ? sly[i] - gcy[g] : 0.0F, kw = B->kw;
        // the cap: a base, a smaller top shifted a touch back, and a dish across it
        f32 bw = kd[i].w * U - gap, bd = kd[i].h * U - gap, H = P.key_height * U;
        f32 tx = bw * 0.5F * P.key_taper, ty = bd * 0.5F * P.key_taper * 0.92F, tyo = bd * 0.06F;
        const f32 bc[4][2] = { { -bw * 0.5F, -bd * 0.5F }, { bw * 0.5F, -bd * 0.5F }, { bw * 0.5F, bd * 0.5F }, { -bw * 0.5F, bd * 0.5F } };
        const f32 tc[4][2] = { { -tx, -ty + tyo }, { tx, -ty + tyo }, { tx, ty + tyo }, { -tx, ty + tyo } };
        // a point of the cap, in the body's frame (the top toward the camera when the body is unturned), into the world
#define KXF(lx, ly, lz, out)                                                                                                              \
    do {                                                                                                                                  \
        V3 q_ = mul3(B->m, relx + (lx), rely + (ly), -(lz));                                                                              \
        f32 gx = B->x + q_.x, gy = B->y + q_.y;                                                                                           \
        f32 rip = sinf(tk * 1.4F + gx * 1.1F + gy * 0.7F) * 0.03F * P.key_wind;                                                           \
        (out) = (V3){ gx, gy, B->z + q_.z + rip };                                                                                        \
    } while (0)
        V3 base[5], top[5];
        for (s32 k = 0; k < 4; k++) { KXF(bc[k][0], bc[k][1], 0.0F, base[k]); KXF(tc[k][0], tc[k][1], H, top[k]); }
        base[4] = base[0], top[4] = top[0];
        f32 bright = 0.55F + 0.45F * h5;
        f32 fb[5], ft[5];
        for (s32 k = 0; k < 5; k++) {
            f32 nb = vnoise((f32)k * 0.7F + h2 * 30.0F + tk * 0.04F, (u32)P.seed + 11U), nt = vnoise((f32)k * 0.7F + h3 * 30.0F + tk * 0.04F + 9.0F, (u32)P.seed + 12U);
            fb[k] = 0.05F + 0.95F * ssf(P.key_eaten - 0.08F, P.key_eaten + 0.08F, nb);
            ft[k] = 0.05F + 0.95F * ssf(P.key_eaten - 0.08F, P.key_eaten + 0.08F, nt);
        }
        // one line weight for the whole cap, scaled by the body's depth (kw): nearer keys read thicker, farther ones thinner
        Strike ks_strike = strike_at(ks + 31U, t, P.insect_mode == 1 ? P.insect_chance * 0.4F : 0.0F);
        if (P.insect_mode == 1)   // the bite a strike leaves, travelling round the top's four edges
            for (s32 k = 0; k < 5; k++) ft[k] *= 1.0F - strike_bite(&ks_strike, (f32)k, 4.0F, 1.4F, 2.2F * P.strike_bite, 0.35F);
        glow_world(base, fb, 5, 1.3F * kw, 8.0F * kw, 0.75F * bright, WHITE);
        glow_world(top, ft, 5, 1.3F * kw, 8.0F * kw, 1.0F * bright, WHITE);
        for (s32 k = 0; k < 4; k++) {   // the sides, thin at the base to thick at the top
            V3 sv[5];
            f32 sf[5];
            for (s32 q = 0; q < 5; q++) {
                f32 f = (f32)q / 4.0F;
                sv[q] = (V3){ base[k].x + (top[k].x - base[k].x) * f, base[k].y + (top[k].y - base[k].y) * f, base[k].z + (top[k].z - base[k].z) * f };
                sf[q] = (fb[k] + (ft[k] - fb[k]) * f) * (0.7F + 0.2F * f);
            }
            glow_world(sv, sf, 5, 1.3F * kw, 8.0F * kw, 0.8F * bright, WHITE);
        }
        {   // the dish: a curve across the top, sagging in the middle
            V3 dv[7];
            f32 df[7];
            for (s32 k = 0; k < 7; k++) {
                f32 f = (f32)k / 6.0F, sag = 0.10F * H * (1.0F - (2.0F * f - 1.0F) * (2.0F * f - 1.0F));
                KXF((-tx * 0.75F) + tx * 1.5F * f, tyo, H - sag, dv[k]);
                df[k] = 0.25F + 0.45F * sinf(3.14159F * f);
            }
            glow_world(dv, df, 7, 0.9F * kw, 5.0F * kw, 0.7F * bright, HAIR);
        }
        // a split hair off a corner, streaming downwind
        for (s32 q = 0; q < P.key_hairs; q++) {
            u32 hs = ks * 31U + (u32)q * 101U;
            s32 c = (s32)(hash_f(hs) * 4.0F) & 3;
            V3 d = { (top[c].x - (top[0].x + top[2].x) * 0.5F) * 2.0F / (U + 1e-4F) + wx * 0.9F, (top[c].y - (top[0].y + top[2].y) * 0.5F) * 2.0F / (U + 1e-4F) + wy * 0.9F, 0 };
            f32 dl = sqrtf(d.x * d.x + d.y * d.y) + 1e-4F;
            d.x /= dl, d.y /= dl;
            hair_world(top[c], d, hs + 7U, t);
        }
        if (P.insect_mode == 0) {
            // A: an insect walking the top's edge
            if (hash_f(ks + 9U) > 1.0F - P.insect_chance * 0.6F) {
                f32 pr = hash_f(ks + 10U), pos = fmodf(hash_f(ks + 11U) + t * P.insect_speed * (0.04F + 0.10F * pr), 1.0F);
                f32 fk = pos * 4.0F;
                s32 k0 = (s32)fk > 3 ? 3 : (s32)fk;
                f32 fr = fk - (f32)k0, rate = 6.0F + 12.0F * pr;
                f32 on = insect_flick(ks, t, rate * P.insect_flicker, hash_f(ks + 11U));
                f32 twk = insect_twink(t, pr, hash_f(ks + 12U));
                V3 p = { top[k0].x + (top[k0 + 1].x - top[k0].x) * fr, top[k0].y + (top[k0 + 1].y - top[k0].y) * fr, top[k0].z + (top[k0 + 1].z - top[k0].z) * fr };
                f32 cx, cy, dz;
                project(p, &cx, &cy, &dz);
                insect_at(cx, cy, on * twk * ft[k0] * 1.6F, (11.0F + 6.0F * pr) * kw);
            }
        } else {
            // B: the insect lands on the top's edge, flickers, and darts off with a trail
            f32 life, dart;
            strike_insect(&ks_strike, &life, &dart);
            if (life > 0.01F) {
                f32 fk = ks_strike.pos * 4.0F;
                s32 k0 = (s32)fk > 3 ? 3 : (s32)fk;
                f32 fr = fk - (f32)k0;
                V3 p = { top[k0].x + (top[k0 + 1].x - top[k0].x) * fr, top[k0].y + (top[k0 + 1].y - top[k0].y) * fr, top[k0].z + (top[k0 + 1].z - top[k0].z) * fr };
                f32 th = hash_f(ks_strike.seed + 11U) * 6.2832F, dd = 3.0F * U * P.strike_shot * dart;
                V3 hd = { p.x + cosf(th) * dd, p.y + sinf(th) * dd, p.z - 0.6F * dd };
                if (dart > 0.02F) {
                    V3 tw3[6];
                    f32 tf[6];
                    for (s32 k = 0; k < 6; k++) {
                        f32 f = (f32)k / 5.0F;
                        tw3[k] = (V3){ p.x + (hd.x - p.x) * f, p.y + (hd.y - p.y) * f, p.z + (hd.z - p.z) * f };
                        tf[k] = f * f * life;
                    }
                    glow_world(tw3, tf, 6, 0.9F * kw, 5.0F * kw, 1.1F, P.green);
                }
                f32 cx, cy, dz;
                project(hd, &cx, &cy, &dz);
                insect_at(cx, cy, life * 1.6F, 11.0F * kw);
            }
        }
#undef KXF
    }
    // loose motes drifting across the view
    for (s32 mo = 0; mo < P.motes; mo++) {
        u32 sd = (u32)mo * 40503U + 9001U;
        f32 a = hash_f(sd) * 2.0F - 1.0F, b = hash_f(sd + 1U) * 2.0F - 1.0F, c = hash_f(sd + 2U);
        f32 ph = fmodf(hash_f(sd + 3U) + t * (0.02F + 0.035F * c), 1.0F);
        V3 p = { a * 2.6F + wx * ph * 0.7F, b * 1.5F + wy * ph * 0.7F, (c - 0.3F) * 2.0F };
        f32 cx, cy, dz;
        project(p, &cx, &cy, &dz);
        f32 on = hash_f((u32)floorf(t * (5.0F + 8.0F * c)) * 17U + sd) > 0.45F ? 1.0F : 0.0F;
        f32 al = on * (1.0F - ph);
        f32 cg[4] = { P.green[0], P.green[1], P.green[2], 0.50F * al }, cc[4] = { P.green[0] * 0.35F + 0.65F, P.green[1] * 0.35F + 0.65F, P.green[2] * 0.35F + 0.65F, 0.9F * al };
        dot(cx, cy, 9.0F, cg);
        dot(cx, cy, 2.5F, cc);
    }
}

// ---- drawing (both backends compile this one body) ---------------------------------------------------------
static const char *const kGlsl =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec2 a_q;\n"
    "layout(location = 2) in vec4 a_col;\n"
    "out vec2 v_q;\nout vec4 v_col;\n"
    "void main() { gl_Position = vec4(a_pos, 0.0, 1.0); v_q = a_q; v_col = a_col; }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_q;\nin vec4 v_col;\nout vec4 o_col;\n"
    "void main() {\n"
    "    float r2 = dot(v_q, v_q);\n"
    "    float a = exp(-r2 * 3.2) * (1.0 - smoothstep(0.55, 1.0, r2));\n"
    "    o_col = vec4(v_col.rgb * (v_col.a * a), 1.0);\n"
    "}\n"
    "#endif\n";

static bool flag_gl_init(void)
{
    s_gl.prog = gfx_gl_program(kGlsl, "flag");
    if (!s_gl.prog) return false;
    glGenVertexArrays(1, &s_gl.vao);
    glGenBuffers(1, &s_gl.vbo);
    glGenVertexArrays(1, &s_gl.vao_bd);
    glGenBuffers(1, &s_gl.vbo_bd);
    for (int k = 0; k < 2; k++) {
        glBindVertexArray(k ? s_gl.vao_bd : s_gl.vao);
        glBindBuffer(GL_ARRAY_BUFFER, k ? s_gl.vbo_bd : s_gl.vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(FVert), (const void *)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(FVert), (const void *)8);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(FVert), (const void *)16);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

static void flag_gl_flush(void)
{
    if (!s_gl.prog || s_n <= 0) return;
    GLint prev_vao = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
    if (!s_gl_reuse) {
        glBindBuffer(GL_ARRAY_BUFFER, s_gl_bd ? s_gl.vbo_bd : s_gl.vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)s_n * sizeof(FVert)), NULL, GL_STREAM_DRAW);   // (orphaned: no wait on last frame's)
        glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)((size_t)s_n * sizeof(FVert)), s_v);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glBlendEquation(GL_FUNC_ADD);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glUseProgram(s_gl.prog);
    glBindVertexArray(s_gl_bd ? s_gl.vao_bd : s_gl.vao);
    glDrawArrays(GL_TRIANGLES, 0, s_n);
    glBindVertexArray((GLuint)prev_vao);
    glUseProgram(0);
    gfx_gl_overlay_state();   // (the 2D renderers' state back: alpha blending)
}

bool flag_init(void)
{
    flag_defaults(&P);
    flag_load();
    flag_bg_roll(false);   // (the first frame: $SM_FLAG_BG's mode or the banner; the app draws one when the shell opens)
    if (gfx_backend_is_gl()) {
        if (!flag_gl_init()) return false;
        s_v = malloc((size_t)MAX_VERTS * sizeof(FVert));
        s_f.prog = (void *)&s_gl;   // (the "is drawable" mark; the GL objects are s_gl's)
        return s_v != NULL;
    }
#ifndef SM_GPU
    return false;
#else
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !gpu2d_compile(dev, kGlsl, "flag", &s_f.prog)) return false;
    s_v = malloc((size_t)MAX_VERTS * sizeof(FVert));
    GfxVertexLayout *l = &s_f.lay;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(FVert);
    l->nattrs = 3;
    l->attr[0].location = 0, l->attr[0].buffer = 0, l->attr[0].offset = 0, l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[1].location = 1, l->attr[1].buffer = 0, l->attr[1].offset = 8, l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[2].location = 2, l->attr[2].buffer = 0, l->attr[2].offset = 16, l->attr[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    gpu2d_warm(dev, s_f.prog, l, GFX_PRIM_TRIANGLES, 1u << G2D_ADD_ONE);
    return s_v != NULL;
#endif
}

void flag_shutdown(void)
{
    free(s_v);
    s_v = NULL;
    if (s_gl.prog) {
        glDeleteProgram(s_gl.prog);
        glDeleteBuffers(1, &s_gl.vbo);
        glDeleteVertexArrays(1, &s_gl.vao);
        glDeleteBuffers(1, &s_gl.vbo_bd);
        glDeleteVertexArrays(1, &s_gl.vao_bd);
    } else {
#ifdef SM_GPU
        GfxDevice *dev = gfx_gpu_current();
        if (dev && s_f.prog) gfx_program_destroy(gfx_gpu_device(dev), s_f.prog);
#endif
    }
    memset(&s_f, 0, sizeof s_f);
    memset(&s_gl, 0, sizeof s_gl);
}

static void flush_quads(void)
{
    if (s_gl.prog) {
        flag_gl_flush();
        return;
    }
#ifdef SM_GPU
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !s_f.prog || s_n <= 0 || !gfx_gpu_pass(dev)) return;
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, s_v, (u32)s_n * (u32)sizeof(FVert), &vb)) return;   // (may have split the pass: fetch it after)
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, s_f.prog, &s_f.lay, GFX_PRIM_TRIANGLES, G2D_ADD_ONE) : NULL;
    if (!pl) return;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    gpu2d_push(gfx_gpu_cmdbuf(dev), s_f.prog, &u);
    SDL_DrawGPUPrimitives(rp, (Uint32)s_n, 1, 0, 0);
#endif
}

static bool s_lite;
void flag_set_lite(bool on) { s_lite = on; }

void flag_draw(f32 t, u32 fb_w, u32 fb_h)
{
    if (!s_f.prog) return;
    static f32 s_last_t;
    if (P.pause) t = s_last_t; else s_last_t = t;
    // LOW (flag_set_lite): every other frame draws the vertices the last one built, so the strands' CPU work (most of the shell's
    // frame on a slow machine) halves and they move at 30 updates a second. GL keeps them in a buffer of their own and draws it again
    // with no upload; SDL_GPU keeps a copy (the wisp buttons reuse s_v) and streams it again.
    static FVert *s_keep;
    static s32 s_keep_n = -1;
    static u32 s_keep_w, s_keep_h, s_lite_frame;
    if (!s_lite) s_keep_n = -1;
    else if (s_keep_n >= 0 && s_keep_w == fb_w && s_keep_h == fb_h && (++s_lite_frame & 1u)) {
        s_n = s_keep_n;
        if (s_gl.prog) {
            s_gl_bd = s_gl_reuse = true;
            flush_quads();
            s_gl_bd = s_gl_reuse = false;
        } else if (s_keep) {
            memcpy(s_v, s_keep, (size_t)s_keep_n * sizeof *s_v);
            flush_quads();
        }
        return;
    }
    s_pxw = (f32)fb_w, s_pxh = (f32)fb_h, s_scale = (f32)fb_h / 720.0F;
    s_n = 0;
    {   // the backdrop gradient: the strands' blue, added over the flat background, strongest at the top right
        f32 mx = fmaxf(P.green[0], fmaxf(P.green[1], P.green[2])), k = mx > 1e-3F ? 1.0F / mx : 1.0F;
        const f32 cx[4] = { -1, 1, 1, -1 }, cy[4] = { 1, 1, -1, -1 };
        f32 cc[4][4];
        for (s32 i = 0; i < 4; i++) {
            f32 a = (cy[i] > 0 ? P.grad_top : P.grad_bottom) + (cx[i] > 0 ? P.grad_right : 0.0F);
            cc[i][0] = P.green[0] * k, cc[i][1] = P.green[1] * k, cc[i][2] = P.green[2] * k, cc[i][3] = a < 0.0F ? 0.0F : a;
        }
        if (P.grad_top > 0 || P.grad_bottom > 0 || P.grad_right > 0) {
            put(cx[0], cy[0], 0, 0, cc[0]), put(cx[1], cy[1], 0, 0, cc[1]), put(cx[2], cy[2], 0, 0, cc[2]);
            put(cx[0], cy[0], 0, 0, cc[0]), put(cx[2], cy[2], 0, 0, cc[2]), put(cx[3], cy[3], 0, 0, cc[3]);
        }
    }
    if (P.bg_mode == 2) {
        s_cam.yaw = 0.0F, s_cam.pit = 0.0F, s_cam.zx = s_cam.zy = P.key_zoom, s_cam.ox = 0.0F, s_cam.oy = 0.0F;   // flat on: the bodies carry their own depth
        build_keys(t);
    } else if (P.bg_mode == 1) {
        s_cam.yaw = P.disc_yaw, s_cam.pit = P.disc_pitch, s_cam.zx = s_cam.zy = P.disc_zoom, s_cam.ox = P.disc_x, s_cam.oy = P.disc_y;
        build_disc(t);
    } else {
        s_cam.yaw = P.yaw, s_cam.pit = P.pitch, s_cam.zx = P.zoom * 0.81F, s_cam.zy = P.zoom, s_cam.ox = P.off_x, s_cam.oy = P.off_y;
        cloth_mouse_update(t);
        build(t);
    }
    if (s_lite && s_gl.prog) {
        s_keep_n = s_n, s_keep_w = fb_w, s_keep_h = fb_h;
        s_gl_bd = true;
        flush_quads();
        s_gl_bd = false;
        return;
    }
    if (s_lite && (s_keep || (s_keep = malloc((size_t)MAX_VERTS * sizeof *s_keep)))) {
        memcpy(s_keep, s_v, (size_t)s_n * sizeof *s_v);
        s_keep_n = s_n, s_keep_w = fb_w, s_keep_h = fb_h;
    }
    flush_quads();
}

// ---- wisp buttons ---------------------------------------------------------------------------------------
// The shell's buttons drawn the way the backgrounds draw their outlines: the frame is a glowing line that wanders a little,
// breaks where it has been eaten away, runs on past its corners as ghost strands, sprouts a few short hairs, and has
// insects walking it. A focused button is brighter, whole and busier; a disabled one dim and mostly eaten.
// Everything here is in the shell's 320x180 UI space, mapped to clip space with the visible rectangle.
static f32 s_whx = 160.0F, s_why = 90.0F;

static void ui2clip(f32 u, f32 v, f32 *x, f32 *y) { *x = (u - 160.0F) / s_whx, *y = -(v - 90.0F) / s_why; }

static void wisp_line2(const f32 *ux, const f32 *uy, const f32 *fd, const f32 *fdg, s32 n, f32 core, f32 glow, f32 bright, const f32 tint[3])
{
    f32 px[256], py[256], pz[256];
    if (n > 256) n = 256;
    for (s32 i = 0; i < n; i++) ui2clip(ux[i], uy[i], &px[i], &py[i]), pz[i] = 0.5F;
    glow_emit2(px, py, pz, fd, fdg, n, core, glow, bright, tint);
}
static void wisp_line(const f32 *ux, const f32 *uy, const f32 *fd, s32 n, f32 core, f32 glow, f32 bright, const f32 tint[3])
{
    wisp_line2(ux, uy, fd, NULL, n, core, glow, bright, tint);
}

// The cut corner: the size of the slope that replaces a button's bottom right corner (UI units), the same rule the shell uses for its fill.
static f32 cut_size(f32 w, f32 h)
{
    if (P.btn_cut <= 0.0F) return 0.0F;
    f32 c = P.btn_cut;
    if (c > 0.55F * h) c = 0.55F * h;
    if (c > 0.30F * w) c = 0.30F * w;
    return c;
}
static f32 s_cut;   // the cut of the button being drawn
static f32 wisp_perim(f32 w, f32 h, f32 c) { return 2.0F * (w + h) - 2.0F * c + c * 1.41421356F; }

// The point at distance d round the outline (clockwise from the top left: top, right, the diagonal cut, bottom, left), and its
// outward normal.
static const f32 *s_poly;   // a polygon's corners (UI units) being outlined in place of a button's rectangle (flag_wisp_poly), or NULL
static s32 s_npoly;
static f32 s_ppx, s_ppy, s_pper;   // its centre and perimeter

static f32 poly_perimeter(const f32 *xy, s32 n)
{
    f32 per = 0.0F;
    for (s32 i = 0; i < n; i++) {
        const f32 dx = xy[2 * ((i + 1) % n)] - xy[2 * i], dy = xy[2 * ((i + 1) % n) + 1] - xy[2 * i + 1];
        per += sqrtf(dx * dx + dy * dy);
    }
    return per;
}

// The polygon's point at distance d round it (from its first corner, in the order given) and its outward normal.
static void poly_pt(f32 d, f32 *ox, f32 *oy, f32 *nx, f32 *ny)
{
    d = fmodf(d, s_pper);
    if (d < 0) d += s_pper;
    for (s32 i = 0; i < s_npoly; i++) {
        const s32 j = (i + 1) % s_npoly;
        const f32 ex = s_poly[2 * j] - s_poly[2 * i], ey = s_poly[2 * j + 1] - s_poly[2 * i + 1], el = sqrtf(ex * ex + ey * ey);
        if (d <= el || i == s_npoly - 1) {
            const f32 f = el > 1e-4F ? d / el : 0.0F;
            *ox = s_poly[2 * i] + ex * f, *oy = s_poly[2 * i + 1] + ey * f;
            f32 qx = el > 1e-4F ? ey / el : 0.0F, qy = el > 1e-4F ? -ex / el : -1.0F;   // a normal; the side away from the centre
            if ((*ox - s_ppx) * qx + (*oy - s_ppy) * qy < 0.0F) qx = -qx, qy = -qy;
            *nx = qx, *ny = qy;
            return;
        }
        d -= el;
    }
    *ox = s_poly[0], *oy = s_poly[1], *nx = 0, *ny = -1;
}

static void perim_pt(f32 x, f32 y, f32 w, f32 h, f32 d, f32 *ox, f32 *oy, f32 *nx, f32 *ny)
{
    if (s_poly) {
        poly_pt(d, ox, oy, nx, ny);
        return;
    }
    const f32 c = s_cut, per = wisp_perim(w, h, c), dl = c * 1.41421356F, k = 0.70710678F;
    d = fmodf(d, per);
    if (d < 0) d += per;
    if (d < w) { *ox = x + d, *oy = y, *nx = 0, *ny = -1; return; }
    d -= w;
    if (d < h - c) { *ox = x + w, *oy = y + d, *nx = 1, *ny = 0; return; }
    d -= h - c;
    if (d < dl) { *ox = x + w - d * k, *oy = y + h - c + d * k, *nx = k, *ny = k; return; }
    d -= dl;
    if (d < w - c) { *ox = x + w - c - d, *oy = y + h, *nx = 0, *ny = 1; return; }
    d -= w - c;
    *ox = x, *oy = y + h - d, *nx = -1, *ny = 0;
}

static void wisp_rect(const ShellWisp *w, f32 t)
{
    const f32 x = w->x, y = w->y, rw = w->w, rh = w->h, cut = s_poly ? 0.0F : cut_size(w->w, w->h), per = s_poly ? s_pper : wisp_perim(w->w, w->h, cut);
    s_cut = cut;
    const u32 sd = (u32)w->id * 2654435761U + (u32)P.seed * 977U + 5U;
    const s32 st = w->state;   // 0 normal, 1 focused, 2 disabled
    // the colour: the palette's stroke, brought up to a glow (the focused one: the accent)
    f32 tint[3];
    const f32 *c0 = st == 1 ? P.ui.stroke_focus : P.ui.stroke;
    const f32 *c = c0;
    f32 mx = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
    for (s32 k = 0; k < 3; k++) tint[k] = mx > 1e-3F ? c[k] / mx * 0.95F : 0.9F;
    const f32 bright = (st == 1 ? 1.15F : st == 2 ? 0.28F : 0.62F);
    const f32 eaten = P.btn_eaten * (st == 1 ? 0.25F : st == 2 ? 2.2F : 1.0F);
    // the outline. Style 0: one line that wanders sideways. Style 1: several thin strands that weave about each other round the
    // perimeter and part at evenly spaced rips, still closing into the shape. Either way a stretch the mask has eaten loses its
    // bright core and keeps only a lighter glow (btn_eaten_glow), not a gap.
    // variant B of the insects: the strikes on this button (two streams when it is focused)
    Strike s0 = strike_at(sd + 11U, t, st == 2 ? 0.0F : st == 1 ? 0.95F : P.btn_insects), s1 = strike_at(sd + 23U, t, st == 1 ? 0.9F : 0.0F);
    const s32 NS = P.btn_style == 1 && !s_poly ? (P.btn_strands < 1 ? 1 : P.btn_strands > 8 ? 8 : P.btn_strands) : 1;   // (a polygon: one line, the select screen has hundreds)
    const f32 stepmin = NS > 1 ? 4.0F : 3.4F;
    f32 step = per / 190.0F < stepmin ? stepmin : per / 190.0F;
    const s32 npts = (s32)(per / step) + 2;
    const f32 sp = P.btn_spread;
    const s32 rips = P.btn_style == 1 && !s_poly ? (s32)(per / (P.btn_rip_every > 6.0F ? P.btn_rip_every : 6.0F) + 0.5F) : 0;
    for (s32 si = 0; si < NS; si++) {
        f32 ux[256], uy[256], fd[256], fg[256];
        s32 n = 0;
        u32 ss = sd * 7U + (u32)si * 131U + 3U;
        const f32 base = NS > 1 ? ((f32)si - (f32)(NS - 1) * 0.5F) * (sp / (f32)NS) * 2.0F : 0.0F;
        const s32 k1 = 2 + (s32)(hash_f(ss + 1U) * 5.0F), k2 = 3 + (s32)(hash_f(ss + 2U) * 7.0F);   // whole turns round the perimeter, so the strand closes
        const f32 ph1 = hash_f(ss + 3U) * 6.2832F, ph2 = hash_f(ss + 4U) * 6.2832F, drift = (hash_f(ss + 5U) - 0.5F) * 0.5F;
        for (s32 q = 0; q < npts && n < 255; q++) {
            f32 d = per * (f32)q / (f32)(npts - 1);
            f32 px, py, nx, ny, ax, ay, bx, by, dummy0, dummy1;
            perim_pt(x, y, rw, rh, d, &px, &py, &dummy0, &dummy1);
            perim_pt(x, y, rw, rh, d - 1.6F, &ax, &ay, &nx, &ny);   // the normal there and 1.6 on: averaged, so it turns smoothly at a corner
            perim_pt(x, y, rw, rh, d + 1.6F, &bx, &by, &dummy0, &dummy1);
            f32 mx = 0, my = 0;
            {   // the second normal
                f32 ex, ey, n2x, n2y;
                perim_pt(x, y, rw, rh, d + 1.6F, &ex, &ey, &n2x, &n2y);
                mx = nx + n2x, my = ny + n2y;
            }
            f32 ml = sqrtf(mx * mx + my * my);
            if (ml < 1e-3F) mx = nx, my = ny, ml = 1.0F;
            mx /= ml, my /= ml;
            f32 off = base;
            if (NS > 1) {
                off += 0.5F * (sp / (f32)NS) * (sinf(6.2832F * (f32)k1 * d / per + ph1 + t * drift) + 0.6F * sinf(6.2832F * (f32)k2 * d / per + ph2 - t * drift * 0.7F));
            } else {
                off += (vnoise(d * 0.20F + (f32)(sd & 1023U) + t * 0.30F, sd) - 0.5F) * 2.0F * P.btn_jitter;
            }
            f32 rip_fade = 1.0F;
            for (s32 r = 0; r < rips; r++) {   // a rip: the strands part, and some of them snap
                f32 rc = ((f32)r + 0.5F + (hash_f(sd * 5U + (u32)r * 17U) - 0.5F) * 0.5F) * per / (f32)rips;
                f32 dd = fmodf(d - rc + per * 1.5F, per) - per * 0.5F;
                f32 wr = 2.2F + 2.6F * hash_f(sd * 3U + (u32)r * 29U);
                f32 bell = expf(-(dd / wr) * (dd / wr));
                f32 dir = hash_f(ss + 40U + (u32)r) < 0.5F ? -1.0F : 1.0F;
                off += dir * P.btn_rip_amp * bell * (0.4F + hash_f(ss + 60U + (u32)r));
                if (hash_f(ss + 80U + (u32)r) < 0.45F) rip_fade *= 1.0F - 0.85F * bell;
            }
            ux[n] = px + mx * off, uy[n] = py + my * off;
            f32 nz = vnoise(d * 0.09F + (f32)(sd & 511U) * 3.0F + (f32)si * 17.0F + t * 0.18F, sd + 1U + (u32)si);
            f32 gate = ssf(eaten - 0.07F, eaten + 0.07F, nz) * rip_fade;
            if (P.insect_mode == 1) {   // the bite a strike leaves, travelling along
                f32 b0 = strike_bite(&s0, d, per, 9.0F, 16.0F * P.strike_bite, 1.0F), b1 = strike_bite(&s1, d, per, 9.0F, 16.0F * P.strike_bite, 1.0F);
                gate *= 1.0F - (b0 > b1 ? b0 : b1);
            }
            fd[n] = 0.06F + 0.94F * gate;                                             // the core
            fg[n] = P.btn_eaten_glow + (1.0F - P.btn_eaten_glow) * gate * 1.0F;      // the glow: a floor of lighter glow where it was eaten
            fg[n] = fg[n] > 1.0F ? 1.0F : fg[n];
            n++;
        }
        if (n > 1) ux[n - 1] = ux[0], uy[n - 1] = uy[0], fd[n - 1] = fd[0], fg[n - 1] = fg[0];
        wisp_line2(ux, uy, fd, fg, n, P.btn_width * (NS > 1 ? 0.7F : 1.0F), P.btn_glow * (NS > 1 ? 0.75F : 1.0F), bright * (NS > 1 ? 0.85F : 1.0F), tint);
    }
    // ghost strands: past each corner, along both edges, a little off the line, fading out
    const f32 q7 = 0.70710678F;
    const f32 cx[5] = { x, x + rw, x + rw, x + rw - cut, x }, cy[5] = { y, y, y + rh - cut, y + rh, y + rh };
    const f32 dirs[5][2][2] = { { { -1, 0 }, { 0, -1 } }, { { 1, 0 }, { 0, -1 } }, { { 0, 1 }, { q7, -q7 } }, { { -q7, q7 }, { 1, 0 } }, { { -1, 0 }, { 0, 1 } } };
    if (st != 2 && !s_poly)
        for (s32 k = 0; k < 5; k++)
            for (s32 e = 0; e < 2; e++) {
                if (cut < 0.3F && k == 3) continue;   // (no cut: the two corners are one)
                u32 gs = sd * 31U + (u32)(k * 2 + e) * 211U;
                if (hash_f(gs) > P.btn_ghosts) continue;
                f32 over = P.btn_overshoot * (0.35F + 0.65F * hash_f(gs + 1U)) * (st == 1 ? 1.4F : 1.0F);
                f32 off = (hash_f(gs + 2U) - 0.5F) * 1.4F, curl = (hash_f(gs + 3U) - 0.5F) * 1.2F;
                f32 gx[8], gy[8], gf[8];
                for (s32 q = 0; q < 8; q++) {
                    f32 f = (f32)q / 7.0F;
                    gx[q] = cx[k] + dirs[k][e][0] * over * f - dirs[k][e][1] * (off + curl * f * f);
                    gy[q] = cy[k] + dirs[k][e][1] * over * f + dirs[k][e][0] * (off + curl * f * f);
                    gf[q] = 0.75F * (1.0F - f) * (1.0F - f) + 0.05F;
                }
                wisp_line(gx, gy, gf, 8, P.btn_width * 0.8F, P.btn_glow * 0.7F, bright * 0.85F, tint);
            }
    // split hairs off the perimeter, short and curling outward
    for (s32 q = 0; q < (s_poly ? 0 : P.btn_hairs) && st != 2; q++) {
        u32 hs = sd * 17U + (u32)q * 301U;
        f32 px, py, nx, ny;
        perim_pt(x, y, rw, rh, hash_f(hs) * per, &px, &py, &nx, &ny);
        f32 len = 1.2F + 3.2F * hash_f(hs + 1U) * hash_f(hs + 2U), curl = (hash_f(hs + 3U) - 0.5F) * 3.0F;
        f32 hx[6], hy[6], hf[6];
        f32 ax = px, ay = py;
        for (s32 k = 0; k < 6; k++) {
            f32 f = (f32)k / 5.0F, a = curl * f + 0.4F * sinf(t * (0.9F + hash_f(hs + 4U)) + hash_f(hs + 5U) * 20.0F) * f;
            hx[k] = ax, hy[k] = ay, hf[k] = 0.8F * (1.0F - f) * (1.0F - f) + 0.04F;
            f32 dx = nx * cosf(a) - ny * sinf(a), dy = nx * sinf(a) + ny * cosf(a);
            ax += dx * len / 5.0F, ay += dy * len / 5.0F;
        }
        wisp_line(hx, hy, hf, 6, P.btn_width * 0.7F, P.btn_glow * 0.6F, bright * 0.7F, tint);
    }
    if (P.insect_mode == 0) {
        // A: insects walking the outline: two on a focused button, one on some of the others
        s32 ni = st == 1 ? 2 : st == 2 ? 0 : (hash_f(sd + 99U) < P.btn_insects ? 1 : 0);
        for (s32 q = 0; q < ni; q++) {
            u32 is = sd * 13U + (u32)q * 71U;
            f32 pr = hash_f(is), d = hash_f(is + 1U) * per + t * P.insect_speed * (3.0F + 7.0F * pr) * (q ? -1.0F : 1.0F);
            f32 px, py, nx, ny, cxx, cyy;
            perim_pt(x, y, rw, rh, d, &px, &py, &nx, &ny);
            ui2clip(px, py, &cxx, &cyy);
            f32 rate = 6.0F + 12.0F * pr;
            f32 on = insect_flick(is, t, rate * P.insect_flicker, hash_f(is + 2U));
            f32 twk = insect_twink(t, pr, hash_f(is + 3U));
            insect_at(cxx, cyy, on * twk * 1.5F, 7.5F);
        }
    } else {
        // B: the insect that lands, flickers, and shoots off outward with a trail
        const Strike *ss[2] = { &s0, &s1 };
        for (s32 q = 0; q < 2; q++) {
            f32 life, dart;
            strike_insect(ss[q], &life, &dart);
            if (life <= 0.01F) continue;
            f32 px, py, nx, ny;
            perim_pt(x, y, rw, rh, ss[q]->pos * per, &px, &py, &nx, &ny);
            f32 th = atan2f(ny, nx) + (hash_f(ss[q]->seed + 11U) - 0.5F) * 2.2F, dist = 9.0F * P.strike_shot * dart;
            f32 hx = px + cosf(th) * dist, hy = py + sinf(th) * dist, cxx, cyy;
            if (dart > 0.02F) {   // a trail from where it landed to where it is, bright at the head
                f32 tx[6], ty[6], tf[6];
                for (s32 k = 0; k < 6; k++) {
                    f32 f = (f32)k / 5.0F;
                    tx[k] = px + (hx - px) * f, ty[k] = py + (hy - py) * f, tf[k] = f * f * life;
                }
                wisp_line(tx, ty, tf, 6, P.btn_width * 0.8F, P.btn_glow * 0.6F, 1.1F, P.green);
            }
            ui2clip(hx, hy, &cxx, &cyy);
            insect_at(cxx, cyy, life * 1.6F, 7.5F);
        }
    }
}

void flag_wisps(const ShellWisp *ws, s32 n, f32 t, const f32 vis[4], u32 fb_w, u32 fb_h)
{
    if (!s_f.prog || !P.btn_wisp || n <= 0) return;
    s_pxw = (f32)fb_w, s_pxh = (f32)fb_h, s_scale = (f32)fb_h / 720.0F;
    s_whx = (vis[2] - vis[0]) * 0.5F, s_why = (vis[3] - vis[1]) * 0.5F;
    s_n = 0;
    for (s32 i = 0; i < n; i++) wisp_rect(&ws[i], t);
    flush_quads();
}

// A polygon's outline drawn as a button's is (flag_wisp_begin .. flag_wisp_end): the select screen's hexagons in the Flag theme.
void flag_wisp_begin(const f32 vis[4], u32 fb_w, u32 fb_h)
{
    s_n = 0;
    if (!s_f.prog) return;   // (not gated on btn_wisp: that is the shell's buttons' switch)
    s_pxw = (f32)fb_w, s_pxh = (f32)fb_h, s_scale = (f32)fb_h / 720.0F;
    s_whx = (vis[2] - vis[0]) * 0.5F, s_why = (vis[3] - vis[1]) * 0.5F;
    s_n = 0;
}

void flag_wisp_poly(const f32 *xy, s32 n, s32 state, u32 id, f32 t)
{
    if (!s_f.prog || n < 3 || n > 64) return;
    f32 x0 = xy[0], y0 = xy[1], x1 = xy[0], y1 = xy[1];
    s_ppx = s_ppy = 0.0F;
    for (s32 i = 0; i < n; i++) {
        x0 = xy[2 * i] < x0 ? xy[2 * i] : x0, x1 = xy[2 * i] > x1 ? xy[2 * i] : x1;
        y0 = xy[2 * i + 1] < y0 ? xy[2 * i + 1] : y0, y1 = xy[2 * i + 1] > y1 ? xy[2 * i + 1] : y1;
        s_ppx += xy[2 * i] / (f32)n, s_ppy += xy[2 * i + 1] / (f32)n;
    }
    s_poly = xy, s_npoly = n, s_pper = poly_perimeter(xy, n);
    const f32 haze0 = P.haze;
    P.haze = 0.0F;   // (no wide faint halo: the stream's budget)
    const ShellWisp w = { x0, y0, x1 - x0, y1 - y0, state, id };
    wisp_rect(&w, t);
    P.haze = haze0;
    s_poly = NULL;
    if (s_n > 24000) flush_quads(), s_n = 0;   // (the stream the draw writes into is small: in chunks)
}

void flag_wisp_end(void)
{
    flush_quads();
    s_n = 0;
}

