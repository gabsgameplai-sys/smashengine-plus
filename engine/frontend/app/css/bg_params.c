// bg_params.c — the character select background's parameter table, presets and randomizer (bg.h;
// ported from the former cssmock mockup).
#include <dirent.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../backdrop.h"
#include "bg.h"

#include "sm_path.h"

// Presets live in data/css/bg (sm_data_dir); a name with a slash is a path to a .bgp file (a theme's own).
static void preset_path(char *out, size_t n, const char *name)
{
    if (strchr(name, '/') || strchr(name, 92)) snprintf(out, n, "%s", name);
    else snprintf(out, n, "%s/css/bg/%s.bgp", sm_data_dir(), name);
}

#define F(g, n, lo, hi) { g, #n, BP_F, offsetof(BgParams, n), lo, hi, false }
#define FG(g, n, lo, hi) { g, #n, BP_F, offsetof(BgParams, n), lo, hi, true }
#define I(g, n, lo, hi) { g, #n, BP_I, offsetof(BgParams, n), lo, hi, false }
#define IG(g, n, lo, hi) { g, #n, BP_I, offsetof(BgParams, n), lo, hi, true }
#define C(g, n) { g, #n, BP_C, offsetof(BgParams, n), 0, 1, false }

const BgParamDef kBgParams[] = {
    C("Palette", bg0), C("Palette", bg1), C("Palette", ink0), C("Palette", ink1), C("Palette", ink2),
    C("Palette", light), C("Palette", accent), C("Palette", hud), C("Palette", fg), C("Palette", paper),
    F("Palette", bg_radius, 0.2F, 3.0F), F("Palette", glow_ink, 0.0F, 1.0F), F("Palette", frac_add, 0.0F, 1.0F),

    F("Composition", focus_x, 0.0F, 1.0F), F("Composition", focus_y, 0.0F, 1.0F), F("Composition", cam_dist, 2.0F, 20.0F),
    F("Composition", fov, 20.0F, 110.0F), F("Composition", sway, 0.0F, 1.0F), F("Composition", spin, -1.0F, 1.0F),
    F("Composition", speed, 0.0F, 3.0F), IG("Composition", seed, 0, 9999),

    IG("Spikes", spikes, 0, 800), IG("Spikes", spike_sides, 3, 8), FG("Spikes", spike_len, 0.2F, 12.0F),
    FG("Spikes", spike_len_pow, 0.2F, 6.0F), FG("Spikes", spike_width, 0.01F, 0.4F), FG("Spikes", spike_bend, 0.0F, 1.5F),
    FG("Spikes", spike_twist, 0.0F, 6.0F), FG("Spikes", spike_jag, 0.0F, 1.0F), FG("Spikes", spike_flat, 0.0F, 0.95F), FG("Spikes", fan, 0.0F, 1.0F),
    FG("Spikes", fan_tilt, -90.0F, 90.0F), FG("Spikes", fan_yaw, -180.0F, 180.0F), FG("Spikes", fan_spread, 0.0F, 1.0F),
    FG("Spikes", needles, 0.0F, 1.0F), F("Spikes", pulse, 0.0F, 0.5F),

    FG("Core", core_size, 0.0F, 2.5F), FG("Core", core_spikes, 0.0F, 2.0F),

    F("Material", tone_base, 0.0F, 1.0F), F("Material", diffuse, 0.0F, 1.5F), F("Material", metal, 0.0F, 2.0F),
    F("Material", spec, 0.0F, 6.0F), F("Material", shininess, 2.0F, 400.0F), F("Material", rim, 0.0F, 4.0F),
    F("Material", fog, 0.0F, 0.5F), F("Material", light_az, -180.0F, 180.0F), F("Material", light_el, -90.0F, 90.0F),
    F("Material", needle_glow, 0.0F, 6.0F),

    I("Ribbons", ribbons, 0, 64), I("Ribbons", strands, 1, 8), F("Ribbons", rib_width, 0.01F, 1.5F),
    F("Ribbons", rib_len, 0.2F, 6.3F), F("Ribbons", rib_radius, 0.2F, 8.0F), F("Ribbons", rib_twist, 0.0F, 6.0F),
    F("Ribbons", rib_curl, 0.0F, 3.0F), F("Ribbons", rib_height, 0.0F, 3.0F), F("Ribbons", rib_speed, 0.0F, 2.0F),
    F("Ribbons", rib_alpha, 0.0F, 1.0F), F("Ribbons", rib_edge, 0.0F, 6.0F), F("Ribbons", rib_accent, 0.0F, 1.0F), F("Ribbons", rib_tone, 0.0F, 2.0F), F("Ribbons", rib_swoop, 0.0F, 1.0F),

    I("Fractal", frac_layers, 0, 5), I("Fractal", flame_seed, 0, 9999), F("Fractal", frac_amt, 0.0F, 2.0F),
    F("Fractal", frac_light, 0.0F, 3.0F), F("Fractal", frac_scale, 0.2F, 4.0F), F("Fractal", frac_sharp, 0.3F, 4.0F),
    I("Fractal", flame_sym, 0, 12), I("Fractal", flame_res, 128, 1024), F("Fractal", flame_morph, 0.0F, 1.0F),
    F("Fractal", flame_rate, 0.0F, 2.0F), F("Fractal", frac_zoom, 0.0F, 2.0F), F("Fractal", frac_color, 0.0F, 1.0F),
    F("Fractal", frac_accent, 0.0F, 1.0F),
    F("Fractal", frac_speed, 0.0F, 1.0F), F("Fractal", cloud_amt, 0.0F, 2.0F), F("Fractal", cloud_scale, 0.2F, 8.0F),
    F("Fractal", cloud_warp, 0.0F, 3.0F), F("Fractal", erase, 0.0F, 1.0F),

    F("Post", zoom_bg, 0.0F, 1.0F), F("Post", zoom_fg, 0.0F, 1.0F), F("Post", bloom, 0.0F, 3.0F),
    F("Post", bloom_thresh, 0.0F, 3.0F), F("Post", glow, 0.0F, 2.0F), F("Post", glow_size, 0.5F, 3.0F), F("Post", exposure, 0.2F, 3.0F), F("Post", grain, 0.0F, 0.4F),
    F("Post", vignette, 0.0F, 1.5F), F("Post", chroma, 0.0F, 0.02F), F("Post", supersample, 0.5F, 2.0F), F("Post", layer_res, 0.25F, 1.0F), I("Post", update_every, 1, 4),

    F("Split tint", split_amt, 0.0F, 1.0F), F("Split tint", split_soft, 0.0F, 0.5F), C("Split tint", split_left), C("Split tint", split_right),

    F("Backdrop", bd_on, 0.0F, 1.0F), C("Backdrop", bd_base), C("Backdrop", bd_ink), F("Backdrop", bd_gain, 1.0F, 4.0F),

    F("Ultimate triangles", ut_on, 0.0F, 1.0F), C("Ultimate triangles", ut_top), C("Ultimate triangles", ut_bot),
    C("Ultimate triangles", ut_white), C("Ultimate triangles", ut_black), F("Ultimate triangles", ut_bright, 0.0F, 4.0F),
    F("Ultimate triangles", ut_alpha, 0.0F, 3.0F), F("Ultimate triangles", ut_speed, 0.0F, 6.0F), F("Ultimate triangles", ut_spin, 0.0F, 6.0F),
    F("Ultimate triangles", ut_drift, 0.0F, 4.0F), F("Ultimate triangles", ut_size, 0.2F, 3.0F), F("Ultimate triangles", ut_density, 0.0F, 1.0F),
    F("Ultimate triangles", ut_spread, 0.2F, 2.0F), F("Ultimate triangles", ut_fov, 15.0F, 100.0F),
    F("Ultimate select backdrop", uc_band, 0.0F, 1.0F),
    F("Brawl backdrop", bb_glow, 0.0F, 1.5F), F("Brawl backdrop", bb_speed, 0.0F, 4.0F), F("Brawl backdrop", bb_zoom, 0.5F, 2.0F),
    F("Brawl backdrop", bb_pan_x, -40.0F, 40.0F), F("Brawl backdrop", bb_pan_y, -40.0F, 40.0F), F("Brawl backdrop", bb_outline, 0.0F, 1.0F),
    C("Brawl backdrop", bb_field_tint), F("Brawl backdrop", bb_field_mul, 0.0F, 3.0F), F("Brawl backdrop", bb_field_gain, 0.0F, 4.0F), F("Brawl backdrop", bb_field_alpha, 0.0F, 1.0F),
    C("Brawl backdrop", bb_disc_tint), F("Brawl backdrop", bb_disc_mul, 0.0F, 3.0F), F("Brawl backdrop", bb_disc_gain, 0.0F, 4.0F), F("Brawl backdrop", bb_disc_alpha, 0.0F, 2.0F),
    C("Brawl backdrop", bb_solid_tint), F("Brawl backdrop", bb_solid_mul, 0.0F, 3.0F), F("Brawl backdrop", bb_solid_gain, 0.0F, 4.0F), F("Brawl backdrop", bb_solid_alpha, 0.0F, 2.0F),
    C("Brawl backdrop", bb_glass_tint), F("Brawl backdrop", bb_glass_mul, 0.0F, 3.0F), F("Brawl backdrop", bb_glass_gain, 0.0F, 4.0F), F("Brawl backdrop", bb_glass_alpha, 0.0F, 2.0F),
    F("Brawl trophy background", sb_brawl_speed, 0.0F, 1.0F), F("Brawl trophy background", sb_brawl_start, 0.0F, 600.0F),

    F("HUD", hud_amt, 0.0F, 1.0F), F("HUD", hud_alpha, 0.0F, 1.0F),

    F("Grid", grid_wave, 0.0F, 40.0F), F("Grid", grid_wavelen, 100.0F, 2500.0F), F("Grid", grid_wave_speed, 0.0F, 3.0F),
    F("Grid", grid_jitter, 0.0F, 30.0F), F("Grid", grid_jitter_scale, 40.0F, 1000.0F), F("Grid", grid_jitter_speed, 0.0F, 2.0F),
    F("Grid", grid_bright_amp, 0.0F, 16.0F), F("Grid", grid_bright_push, -60.0F, 60.0F), F("Grid", grid_bright_thresh, 0.0F, 1.0F), I("Grid", grid_src, 0, 1), F("Grid", cell_aspect, 0.7F, 1.4F), F("Grid", face_zoom, 1.0F, 1.8F),
    F("Grid", grid_rigid, 0.0F, 1.0F), I("Grid", lens_rigid, 0, 1), I("Grid", lens_profile, 0, 1), F("Grid", lens_follow, 0.0F, 1.0F),

    // one block per group: the panel starts a header wherever the group changes
    F("Composite", comp_black, 0.0F, 0.5F), F("Composite", comp_white, 0.5F, 1.0F), F("Composite", comp_gamma, 0.3F, 3.0F),
    F("Composite", comp_bright, -0.5F, 0.5F), F("Composite", comp_contrast, 0.0F, 2.0F),
    F("Composite", comp_grade, 0.0F, 1.0F), F("Composite", comp_duo, 0.0F, 1.0F),
    F("Composite", comp_ishadow, 0.0F, 1.0F), F("Composite", comp_ishadow_size, 1.0F, 40.0F), F("Composite", comp_ishadow_tint, 0.0F, 1.0F),
    F("Composite", comp_rim, 0.0F, 3.0F),

    F("Panel", panel_size, 1.5F, 4.0F), F("Panel", panel_angle, -60.0F, 60.0F),
    F("Panel", panel_pop, 0.1F, 2.0F),
};
const s32 kBgParamCount = (s32)(sizeof kBgParams / sizeof kBgParams[0]);

static void rgb(f32 *c, u32 hex) { c[0] = (f32)((hex >> 16) & 255) / 255.0F, c[1] = (f32)((hex >> 8) & 255) / 255.0F, c[2] = (f32)(hex & 255) / 255.0F; }

// "Abyss": the first inspiration piece, black to deep green to mint.
void bg_params_default(BgParams *p)
{
    memset(p, 0, sizeof *p);
    rgb(p->bg0, 0x3d5a4c), rgb(p->bg1, 0x050b09), rgb(p->ink0, 0x020605), rgb(p->ink1, 0x1d3b33), rgb(p->ink2, 0x9fdcc6);
    rgb(p->light, 0xd8fff0), rgb(p->accent, 0x6ff0c8), rgb(p->hud, 0xd0f5e6);
    rgb(p->fg, 0xc8d2e6), rgb(p->paper, 0x04080e);
    p->bg_radius = 1.1F;
    p->focus_x = 0.36F, p->focus_y = 0.52F, p->cam_dist = 7.0F, p->fov = 55.0F, p->sway = 0.25F, p->spin = 0.06F, p->speed = 1.0F;
    p->seed = 7;
    p->spikes = 180, p->spike_sides = 4, p->spike_len = 5.0F, p->spike_len_pow = 2.2F, p->spike_width = 0.09F;
    p->spike_bend = 0.25F, p->spike_twist = 0.6F, p->spike_jag = 0.45F, p->spike_flat = 0.0F, p->fan = 0.65F, p->fan_tilt = 25.0F, p->fan_yaw = 20.0F;
    p->fan_spread = 0.18F, p->needles = 0.3F, p->pulse = 0.05F;
    p->core_size = 0.9F, p->core_spikes = 0.5F;
    p->tone_base = 0.08F, p->diffuse = 0.45F, p->metal = 0.9F, p->spec = 2.2F, p->shininess = 80.0F, p->rim = 1.2F, p->fog = 0.05F;
    p->light_az = 35.0F, p->light_el = 40.0F, p->needle_glow = 1.5F;
    p->ribbons = 10, p->strands = 1, p->rib_width = 0.35F, p->rib_len = 2.4F, p->rib_radius = 2.2F, p->rib_twist = 1.2F;
    p->rib_curl = 0.6F, p->rib_height = 0.6F, p->rib_speed = 0.15F, p->rib_alpha = 0.95F, p->rib_edge = 1.5F, p->rib_accent = 0.0F, p->rib_tone = 1.0F, p->rib_swoop = 0.5F;
    p->frac_layers = 2, p->flame_seed = 1, p->frac_amt = 0.6F, p->frac_light = 0.6F, p->frac_scale = 1.0F, p->frac_sharp = 1.2F;
    p->flame_sym = 0, p->flame_res = 512, p->flame_morph = 0.0F, p->flame_rate = 0.3F, p->frac_zoom = 0.0F;
    p->frac_color = 0.65F, p->frac_accent = 0.0F;
    p->frac_speed = 0.1F, p->cloud_amt = 0.8F, p->cloud_scale = 1.6F, p->cloud_warp = 1.2F, p->erase = 0.45F;
    p->zoom_bg = 0.35F, p->zoom_fg = 0.08F, p->bloom = 0.8F, p->bloom_thresh = 0.7F, p->exposure = 1.0F, p->grain = 0.08F;
    p->vignette = 0.6F, p->chroma = 0.003F, p->supersample = 1.5F, p->layer_res = 0.5F, p->update_every = 1;
    p->glow_size = 1.5F;
    p->split_soft = 0.08F;   // the split tint (split_amt) is off
    p->bd_gain = 1.0F;
    // the game's own look: red field (24,0,0)..(138,0,1) and red triangles, read as linear values (backdrop_ult_smash.c)
    rgb(p->ut_white, 0xff0000);
    for (s32 j = 0; j < 2; j++) {
        const f32 lin[2][3] = { { 24.0F / 255.0F, 0.0F, 0.0F }, { 138.0F / 255.0F, 0.0F, 1.0F / 255.0F } };
        for (s32 k = 0; k < 3; k++) {
            const f32 c = lin[j][k], e = c <= 0.0031308F ? c * 12.92F : 1.055F * powf(c, 1.0F / 2.4F) - 0.055F;
            (j ? p->ut_bot : p->ut_top)[k] = e;
        }
    }
    p->ut_bright = p->ut_alpha = p->ut_speed = p->ut_spin = p->ut_drift = p->ut_size = p->ut_density = p->ut_spread = 1.0F;
    p->ut_fov = 45.0F;
    p->uc_band = 1.0F;   // Ultimate's select backdrop: its bar and band, as the game draws them
    p->sb_brawl_speed = 0.1F, p->sb_brawl_start = 60.0F;   // Brawl's trophy background: ten times slower, from a minute in, where its clouds are (backdrop_stagebg.c)
    p->bb_glow = 0.45F, p->bb_speed = 1.0F, p->bb_zoom = 1.0F;   // Brawl's backdrop: the game's own picture
    for (f32 *t = p->bb_field_tint; t <= p->bb_glass_tint; t += 6) {   // (the four parts' blocks are 6 floats apart)
        t[0] = t[1] = t[2] = 1.0F, t[3] = 1.0F, t[5] = 1.0F;
    }
    p->hud_amt = 0.6F, p->hud_alpha = 0.7F;
    p->grid_wave = 1.5F, p->grid_wavelen = 700.0F, p->grid_wave_speed = 0.5F;
    p->grid_jitter = 1.0F, p->grid_jitter_scale = 220.0F, p->grid_jitter_speed = 0.15F;
    p->grid_bright_amp = 8.0F, p->grid_bright_push = 14.0F, p->grid_bright_thresh = 0.2F, p->comp_rim = 0.8F, p->comp_grade = 0.2F, p->comp_duo = 0.0F,
    p->comp_black = 0.0F, p->comp_white = 1.0F, p->comp_gamma = 1.0F, p->comp_bright = 0.0F, p->comp_contrast = 1.0F;
    p->comp_ishadow = 0.6F, p->comp_ishadow_size = 12.0F, p->comp_ishadow_tint = 0.5F;
    p->cell_aspect = 0.875F, p->face_zoom = 1.4F, p->grid_rigid = 1.0F, p->lens_rigid = 0, p->lens_profile = 1, p->lens_follow = 0.4F;
    p->panel_size = 2.4F, p->panel_angle = 0.0F, p->panel_pop = 0.55F;
}

void bg_params_brawl(const BgParams *p, BackdropBrawl *s)
{
    s->glow = p->bb_glow, s->speed = p->bb_speed, s->zoom = p->bb_zoom, s->pan[0] = p->bb_pan_x, s->pan[1] = p->bb_pan_y, s->outline = p->bb_outline;
    const f32 *part[4] = { p->bb_field_tint, p->bb_disc_tint, p->bb_solid_tint, p->bb_glass_tint };   // each: tint[3], mul, gain, alpha
    for (int g = 0; g < 4; g++) {
        memcpy(s->tint[g], part[g], sizeof s->tint[g]);
        s->mul[g] = part[g][3], s->gain[g] = part[g][4], s->alpha[g] = part[g][5];
    }
}

f32 *bg_param_ptr(BgParams *p, const BgParamDef *d) { return (f32 *)((char *)p + d->off); }

const BgParamDef *bg_param_find(const char *name)
{
    for (s32 i = 0; i < kBgParamCount; i++)
        if (!strcmp(kBgParams[i].name, name)) return &kBgParams[i];
    return NULL;
}

bool bg_param_set(BgParams *p, const char *name, const char *v)
{
    const BgParamDef *d = bg_param_find(name);
    if (!d) return false;
    void *ptr = (char *)p + d->off;
    while (*v == ' ') v++;
    if (d->type == BP_I) *(s32 *)ptr = atoi(v);
    else if (d->type == BP_F) *(f32 *)ptr = (f32)atof(v);
    else if (*v == '#') rgb((f32 *)ptr, (u32)strtoul(v + 1, NULL, 16));
    else {
        f32 *c = ptr;
        if (sscanf(v, "%f %f %f", &c[0], &c[1], &c[2]) != 3) return false;
    }
    return true;
}

static int cmp_name(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

s32 bg_preset_list(char names[][64], s32 max)
{
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/css/bg", sm_data_dir());
    DIR *d = opendir(dir);
    s32 n = 0;
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d)) && n < max;) {
        size_t len = strlen(e->d_name);
        if (len < 5 || len - 4 >= 64 || strcmp(e->d_name + len - 4, ".bgp")) continue;
        memcpy(names[n], e->d_name, len - 4);
        names[n++][len - 4] = 0;
    }
    closedir(d);
    qsort(names, (size_t)n, 64, cmp_name);
    return n;
}

bool bg_preset_load(BgParams *p, const char *name)
{
    char path[1024], line[256];
    preset_path(path, sizeof path, name);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bg_params_default(p);   // anything the file leaves out
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='), *hash = line[0] == '#' ? line : NULL;
        if (!eq || hash) continue;
        *eq = 0;
        char *k = line, *v = eq + 1, *e;
        while (*k == ' ') k++;
        for (e = k + strlen(k); e > k && (e[-1] == ' ' || e[-1] == '\t'); e--) *(e - 1) = 0;
        v[strcspn(v, "\r\n")] = 0;
        if (!bg_param_set(p, k, v)) fprintf(stderr, "bg: %s: unknown or bad '%s'\n", name, k);
    }
    fclose(f);
    return true;
}

bool bg_preset_save(const BgParams *pc, const char *name)
{
    char path[1024];
    preset_path(path, sizeof path, name);
    FILE *f = fopen(path, "w");
    if (!f) return false;
    BgParams *p = (BgParams *)pc;
    fprintf(f, "# character select background preset (engine/frontend/app/css/bg.h)\n");
    for (s32 i = 0; i < kBgParamCount; i++) {
        const BgParamDef *d = &kBgParams[i];
        f32 *v = bg_param_ptr(p, d);
        if (d->type == BP_I) fprintf(f, "%s = %d\n", d->name, *(s32 *)v);
        else if (d->type == BP_F) fprintf(f, "%s = %g\n", d->name, v[0]);
        else fprintf(f, "%s = #%02x%02x%02x\n", d->name, (u32)(v[0] * 255 + 0.5F), (u32)(v[1] * 255 + 0.5F), (u32)(v[2] * 255 + 0.5F));
    }
    fclose(f);
    return true;
}

// Shapes only: the palette, post and HUD stay, so a random roll stays in the current colour scheme.
void bg_randomize(BgParams *p, u32 seed)
{
    u32 s = seed * 2654435761u + 1;
#define R() (s ^= s << 13, s ^= s >> 17, s ^= s << 5, (f32)(s & 0xffffff) / 16777216.0F)
    static const char *const kGroups[] = { "Composition", "Spikes", "Core", "Ribbons", "Fractal" };
    for (s32 i = 0; i < kBgParamCount; i++) {
        const BgParamDef *d = &kBgParams[i];
        bool pick = false;
        for (size_t g = 0; g < sizeof kGroups / sizeof kGroups[0]; g++) pick |= !strcmp(d->group, kGroups[g]);
        if (!pick || d->type == BP_C || !strcmp(d->name, "speed") || !strcmp(d->name, "cam_dist") || !strcmp(d->name, "fov")) continue;
        f32 *v = bg_param_ptr(p, d), r = R();
        // stay in the useful middle of each range, not its extremes
        f32 lo = d->lo + (d->hi - d->lo) * 0.1F, hi = d->lo + (d->hi - d->lo) * 0.6F;
        if (d->type == BP_I) *(s32 *)v = (s32)(lo + (hi - lo) * r + 0.5F);
        else *v = lo + (hi - lo) * r;
    }
    p->seed = (s32)(seed % 10000);
    p->focus_x = 0.3F + 0.4F * R(), p->focus_y = 0.35F + 0.3F * R();
    p->spikes = 60 + (s32)(R() * 300), p->ribbons = (s32)(R() * 18), p->frac_layers = 1 + (s32)(R() * 3);
#undef R
}
