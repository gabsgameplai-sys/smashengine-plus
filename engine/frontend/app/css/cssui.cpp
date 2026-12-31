// cssui.cpp — the character select view's developer panel (cssview.h; the former cssmock mockup's background
// panel): presets, randomize, save, the transition, and every parameter of bg_params.c's table by group.
// Drawn inside the app's ImGui frame (imgui_ui.cpp), shown from the F3 inspector's "CSS panel" toggle.
// Local presentation: nothing here reaches the session. Without Dear ImGui in the build, a stub.
extern "C" {
#include "bg.h"
#include "cssview.h"
#include "css_int.h"
#include "csslattice.h"
#include "look.h"
#include "themelook.h"
#include "sm_path.h"
#include "../flag.h"
BgParams *cssview_bg_params(void);
void cssview_set_bg_name(const char *name);
void cssview_play(s32 dir);
void cssview_set_body_font(s32 which);
const char *tx_font_file(s32 face);
bool tx_set_font(s32 face, const char *file);
}

#ifdef SM_IMGUI
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#include "imgui.h"

static char s_names[64][64], s_save[64] = "mine";
static int s_npreset = -1, s_sel = -1, s_rand_seed = 1, s_font;
static char s_status[160];

// ---- per-theme overrides (cssview.h "Per-theme look") ----

// A key's label coloured as the theme sees it: orange, a saved override of the active theme's; yellow, edited and not saved.
static void mark_push(bool marked, bool differs)
{
    if (!cssview_theme_dir()[0] || !(marked || differs)) return;
    ImGui::PushStyleColor(ImGuiCol_Text, marked && differs ? ImVec4(1.0F, 0.62F, 0.2F, 1.0F) : differs ? ImVec4(1.0F, 0.9F, 0.3F, 1.0F) : ImVec4(0.7F, 0.6F, 0.5F, 1.0F));
}
static void mark_pop(bool marked, bool differs)
{
    if (!cssview_theme_dir()[0] || !(marked || differs)) return;
    ImGui::PopStyleColor();
}
static void style_slider(const char *label, f32 *field, f32 lo, f32 hi, const char *fmt)
{
    const s32 i = cssview_style_key_index(field);
    const bool m = i >= 0 && cssview_theme_style_marked(i), d = i >= 0 && cssview_theme_style_differs(i);
    mark_push(m, d);
    ImGui::SliderFloat(label, field, lo, hi, fmt);
    mark_pop(m, d);
    if (m || d) {
        ImGui::SameLine();
        ImGui::TextColored(m && d ? ImVec4(1.0F, 0.62F, 0.2F, 1.0F) : ImVec4(1.0F, 0.9F, 0.3F, 1.0F), "%s", m && d ? "T" : d ? "t" : "");
    }
}

// theme.toml's `background` value of a theme folder ("" none).
static bool theme_background(const char *dir, char *out, size_t n)
{
    char path[640], line[512];
    snprintf(path, sizeof path, "%s/theme.toml", dir);
    FILE *f = fopen(path, "r");
    out[0] = 0;
    if (!f) return false;
    while (fgets(line, sizeof line, f)) {
        const char *q = line;
        while (*q == ' ' || *q == '\t') q++;
        if (strncmp(q, "background", 10) || (q[10] != ' ' && q[10] != '=' && q[10] != '\t')) continue;
        const char *a = strchr(q, '"'), *b = a ? strchr(a + 1, '"') : NULL;
        if (a && b && (size_t)(b - a) < n) snprintf(out, n, "%.*s", (int)(b - a - 1), a + 1);
        break;
    }
    fclose(f);
    return out[0] != 0;
}
// The preset a background value stands for after its '@' ("" when it has none).
static const char *bg_look_part(const char *bg)
{
    const char *at = strchr(bg, '@');
    return at ? at + 1 : "";
}
// Whether another theme (the folders beside the active one, and the shipped data/themes) names the preset in its background.
static bool preset_shared(const char *preset)
{
    if (!preset[0]) return false;
    char roots[2][640], me[512];
    snprintf(me, sizeof me, "%s", cssview_theme_dir());
    snprintf(roots[0], sizeof roots[0], "%s", me);
    char *sl = strrchr(roots[0], '/');
    if (sl) *sl = 0;
    snprintf(roots[1], sizeof roots[1], "%s/themes", sm_data_dir());
    for (int r = 0; r < 2; r++) {
        DIR *d = opendir(roots[r]);
        if (!d) continue;
        while (struct dirent *e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            char dir[1100], bg[256];
            snprintf(dir, sizeof dir, "%s/%s", roots[r], e->d_name);
            if (!strcmp(dir, me) || !theme_background(dir, bg, sizeof bg)) continue;
            if (!strcmp(bg_look_part(bg), preset) || !strcmp(bg, preset)) {
                closedir(d);
                return true;
            }
        }
        closedir(d);
    }
    return false;
}
// Rewrite theme.toml's `background` line to `value` (appended when it has none).
static bool theme_set_background(const char *dir, const char *value)
{
    char path[640], tmp[660];
    snprintf(path, sizeof path, "%s/theme.toml", dir);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = (char *)calloc((size_t)n + 1, 1);
    if (!t || fread(t, 1, (size_t)n, f) != (size_t)n) return fclose(f), free(t), false;
    fclose(f);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *o = fopen(tmp, "w");
    if (!o) return free(t), false;
    bool done = false;
    for (char *p = t; *p;) {
        char *e = strchr(p, '\n');
        const size_t len = e ? (size_t)(e - p) + 1 : strlen(p);
        const char *q = p;
        while (*q == ' ' || *q == '\t') q++;
        if (!done && !strncmp(q, "background", 10) && (q[10] == ' ' || q[10] == '=' || q[10] == '\t')) fprintf(o, "background = \"%s\"\n", value), done = true;
        else fwrite(p, 1, len, o);
        p += len;
    }
    if (!done) fprintf(o, "background = \"%s\"\n", value);
    bool ok = fclose(o) == 0 && rename(tmp, path) == 0;
    free(t);
    return ok;
}
static bool valid_preset_name(const char *n)
{
    if (!n[0] || strlen(n) >= 48) return false;
    for (const char *k = n; *k; k++)
        if (!((*k >= 'a' && *k <= 'z') || (*k >= 'A' && *k <= 'Z') || (*k >= '0' && *k <= '9') || *k == '_' || *k == '-')) return false;
    return true;
}

// The panel's contents (the window's, and the pose studio's layout lab's): presets, style, the background's parameters.
extern "C" void cssview_imgui_body(void)
{
    BgParams *p = cssview_bg_params();
    if (s_npreset < 0) {
        s_npreset = css_bg_list(s_names, 64);
        for (int i = 0; i < s_npreset; i++)
            if (!strcmp(s_names[i], css_bg_get())) s_sel = i;
    }
    {
        f32 vms = 0, bms = 0;
        cssview_timing(&vms, &bms);
        ImGui::Text("%.2f ms view (%.2f ms background)   %.0f fps", (double)vms, (double)bms, (double)ImGui::GetIO().Framerate);
        if (ImGui::Button("play intro")) cssview_play(1);
        ImGui::SameLine();
        if (ImGui::Button("play outro")) cssview_play(-1);
        if (ImGui::Combo("body font", &s_font, "Rajdhani\0Orbitron\0")) cssview_set_body_font(s_font);
        {   // Rajdhani's weights for the body face (data/fonts/Rajdhani-*.ttf; F3's UI theme panel, Fonts, keeps a pick with its Save)
            static const char *const kW[] = { "Light", "Regular", "Medium", "SemiBold", "Bold" };
            const char *cur = tx_font_file(0);
            s32 at = -1;
            for (s32 i = 0; i < 5; i++) {
                char f[48];
                snprintf(f, sizeof f, "Rajdhani-%s.ttf", kW[i]);
                if (!strcmp(cur, f)) at = i;
            }
            if (ImGui::BeginCombo("Rajdhani weight", at >= 0 ? kW[at] : cur)) {
                for (s32 i = 0; i < 5; i++) {
                    char f[48];
                    snprintf(f, sizeof f, "Rajdhani-%s.ttf", kW[i]);
                    if (ImGui::Selectable(kW[i], i == at)) {
                        const bool ok = tx_set_font(0, f);
                        if (ok) snprintf(flag_params()->font_body, sizeof flag_params()->font_body, "%s", f);   // (what the save keeps)
                        snprintf(s_status, sizeof s_status, ok ? "body: %s (not saved)" : "could not load %s", f);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("save weight")) snprintf(s_status, sizeof s_status, flag_save() ? "saved %s" : "could not save %s", flag_path());
        }
        if (ImGui::BeginCombo("preset", s_sel >= 0 ? s_names[s_sel] : "(custom)")) {
            for (int i = 0; i < s_npreset; i++)
                if (ImGui::Selectable(s_names[i], i == s_sel)) {
                    s_sel = i;
                    snprintf(s_status, sizeof s_status, css_bg_try(s_names[i]) ? "loaded %s" : "could not load %s", s_names[i]);
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("rescan")) s_npreset = css_bg_list(s_names, 64);
        {   // the theme: tier 1, its background preset
            const char *tn = cssview_theme_name(), *td = cssview_theme_dir();
            if (td[0]) {
                ImGui::TextColored(ImVec4(1.0F, 0.62F, 0.2F, 1.0F), "Active theme: %s", tn[0] ? tn : td);
                ImGui::SameLine();
                ImGui::TextDisabled("(orange: this theme's saved overrides; yellow: edited, not saved)");
                char bg[256];
                const bool has = theme_background(td, bg, sizeof bg);
                const char *own = has ? bg_look_part(bg) : "";
                if (has) ImGui::TextDisabled("theme background: %s", bg);
                if (own[0] && !preset_shared(own)) {
                    if (ImGui::Button("save preset for this theme")) {
                        snprintf(s_status, sizeof s_status, bg_preset_save(p, own) ? "saved data/css/bg/%s.bgp (this theme's)" : "could not save %s", own);
                        s_npreset = css_bg_list(s_names, 64);
                    }
                    ImGui::SameLine();
                    ImGui::TextDisabled("(%s: only this theme names it)", own);
                } else if (has && !strstr(bg, ".png") && !strstr(bg, ".jpg") && !strstr(bg, ".mp4")) {
                    static char nm[48];
                    if (!nm[0]) {
                        const char *base = strrchr(td, '/');
                        snprintf(nm, sizeof nm, "%s_look", base ? base + 1 : td);
                    }
                    ImGui::InputText("##newpreset", nm, sizeof nm);
                    ImGui::SameLine();
                    if (ImGui::Button("save as new preset for this theme")) {
                        char base[256], nb[300];
                        snprintf(base, sizeof base, "%.*s", (int)(strchr(bg, '@') ? (size_t)(strchr(bg, '@') - bg) : strlen(bg)), bg);
                        snprintf(nb, sizeof nb, "%s@%s", base, nm);
                        if (!valid_preset_name(nm)) snprintf(s_status, sizeof s_status, "preset names: letters, digits, _ and -");
                        else if (!bg_preset_save(p, nm)) snprintf(s_status, sizeof s_status, "could not save %s", nm);
                        else if (!theme_set_background(td, nb)) snprintf(s_status, sizeof s_status, "saved the preset; could not update theme.toml");
                        else snprintf(s_status, sizeof s_status, "saved data/css/bg/%s.bgp; theme.toml background = %s", nm, nb), cssview_set_bg_name(nm);
                        s_npreset = css_bg_list(s_names, 64);
                    }
                    ImGui::TextDisabled("(%s is shared or a bare name: a preset of this theme's own)", has ? bg : "");
                }
            } else {
                ImGui::TextDisabled("No theme active: saves go to the global files");
            }
        }
        ImGui::InputText("##save", s_save, sizeof s_save);
        ImGui::SameLine();
        if (ImGui::Button("save preset for all (named)")) {
            snprintf(s_status, sizeof s_status, bg_preset_save(p, s_save) ? "saved data/css/bg/%s.bgp" : "could not save %s", s_save);
            s_npreset = css_bg_list(s_names, 64);
            cssview_set_bg_name(s_save);
        }
        ImGui::InputInt("##seed", &s_rand_seed);
        ImGui::SameLine();
        if (ImGui::Button("randomize shapes")) {
            bg_randomize(p, (unsigned)s_rand_seed++);
            s_sel = -1;
        }
        ImGui::SameLine();
        if (ImGui::Button("defaults")) bg_params_default(p), s_sel = -1;
        if (s_status[0]) ImGui::TextDisabled("%s", s_status);
        if (ImGui::CollapsingHeader("Cells and names (the look)", ImGuiTreeNodeFlags_DefaultOpen)) {   // look keys (data/css/look.toml)
            static CssLook l;
            cssview_get_look(&l);
            bool ch = false;
            // every key of the [roster], [tile], [composite], [name], [panel] and [cursor] tables (look.c kCssLookKeys: its range and help), by table;
            // the [game.*] tables stay in the look studio. A key's colour says what the active theme does with it (mark_push). The roster
            // region first: its on/off (the gradient behind the grid of the Brawl, Smash 4 and Ultimate themes), blend mode, and the masked
            // background's extent (window).
            static const struct { const char *group, *title; } kGroups[] = { { "roster", "Roster region (gradient, blend, masked background)" }, { "tile", "Tile" }, { "composite", "Composite" }, { "name", "Name" }, { "panel", "Panel (players' boxes: fill, glow and emblem blends)" }, { "cursor", "Cursor" } };
            for (const auto &g : kGroups) {
                if (!ImGui::TreeNodeEx(g.title, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed)) continue;
                for (s32 k = 0; k < kCssLookKeyCount; k++) {
                    const CssLookKey *ck = &kCssLookKeys[k];
                    if (strcmp(ck->group, g.group)) continue;
                    char label[96];
                    snprintf(label, sizeof label, "%s##lk%d", ck->name, (int)k);
                    const bool mk = cssview_theme_look_marked(k), df = cssview_theme_look_differs(k);
                    bool c = false;
                    mark_push(mk, df);
                    if (ck->type == CSS_LK_F) {
                        c = ImGui::SliderFloat(label, (f32 *)css_look_ptr(&l, ck), ck->lo, ck->hi, "%.3f");
                    } else if (ck->type == CSS_LK_C) {
                        c = ImGui::ColorEdit3(label, (f32 *)css_look_ptr(&l, ck), ImGuiColorEditFlags_DisplayHex);
                    } else if (ck->type == CSS_LK_E) {
                        s32 *v = (s32 *)css_look_ptr(&l, ck);
                        const char *const *nm = ck->names;
                        if (ImGui::BeginCombo(label, nm && *v >= 0 && *v <= (s32)ck->hi ? nm[*v] : "?")) {
                            for (s32 i = 0; nm && nm[i]; i++)
                                if (ImGui::Selectable(nm[i], i == *v)) *v = i, c = true;
                            ImGui::EndCombo();
                        }
                    }
                    mark_pop(mk, df);
                    if (c) css_look_mark(&l, k), ch = true;
                    if (ImGui::IsItemHovered() && ck->help) ImGui::SetTooltip("%s", ck->help);
                }
                ImGui::TreePop();
            }
            if (ch) cssview_set_look(&l);
            char err[160] = "";
            if (cssview_theme_dir()[0]) {
                if (ImGui::Button("save look for this theme")) snprintf(s_status, sizeof s_status, cssview_theme_save(CSS_TH_LOOK, err, sizeof err) ? "saved %s/look.toml" : "could not save: %s", cssview_theme_dir());
                ImGui::SameLine();
                if (ImGui::Button("reset this theme's look")) cssview_theme_reset(CSS_TH_LOOK), snprintf(s_status, sizeof s_status, "this theme's look overrides removed");
                ImGui::SameLine();
            }
            if (ImGui::Button("save look for all themes")) snprintf(s_status, sizeof s_status, cssview_save_global(CSS_TH_LOOK, err, sizeof err) ? "saved %s" : "could not save %s", cssview_look_path());
            ImGui::TextDisabled("(%s under the theme's look.toml; the look studio has every key)", cssview_look_path());
        }
        if (ImGui::CollapsingHeader("Style", ImGuiTreeNodeFlags_DefaultOpen)) {
            CssStyle *st = &g_css_style;
            style_slider("in transition s", &st->trans_in_s, 0.1F, 5.0F, "%.2f");
            style_slider("out transition s", &st->trans_out_s, 0.1F, 5.0F, "%.2f");
            style_slider("landing width", &st->land_w, 0.01F, 0.6F, "%.3f");
            style_slider("lens follow /s", &st->lens_follow, 1.0F, 60.0F, "%.1f");
            style_slider("lens grow /s", &st->lens_fade, 1.0F, 60.0F, "%.1f");
            style_slider("cell gap", &st->cell_gap, 0.7F, 1.0F, "%.3f");
            style_slider("outline width", &st->outline_w, 0.0F, 8.0F, "%.2f");
            style_slider("empty outline width", &st->empty_outline_w, 0.0F, 8.0F, "%.2f");
            style_slider("outline grey (empty)", &st->outline_dim, 0.0F, 1.0F, "%.2f");
            style_slider("outline grey (landed)", &st->outline_lit, 0.0F, 1.0F, "%.2f");
            style_slider("slice tint", &st->slice_tint, 0.0F, 0.6F, "%.3f");
            style_slider("name size", &st->name_scale, 0.3F, 2.0F, "%.2f");
            char serr[160] = "";
            if (cssview_theme_dir()[0]) {
                if (ImGui::Button("save style for this theme")) snprintf(s_status, sizeof s_status, cssview_theme_save(CSS_TH_STYLE, serr, sizeof serr) ? "saved %s/style.txt" : "could not save: %s", cssview_theme_dir());
                ImGui::SameLine();
                if (ImGui::Button("reset this theme's style")) cssview_theme_reset(CSS_TH_STYLE), snprintf(s_status, sizeof s_status, "this theme's style overrides removed");
                ImGui::SameLine();
            }
            if (ImGui::Button("save style for all themes")) snprintf(s_status, sizeof s_status, cssview_save_global(CSS_TH_STYLE, serr, sizeof serr) ? "saved data/css/style.txt" : "could not save the style");
            if (ImGui::Button("reload files")) cssview_theme_reload();
            ImGui::SameLine();
            if (ImGui::Button("style defaults")) css_style_default(st);
        }
        ImGui::TextDisabled("the cell aspect, size and room per game set: the pose studio's layout lab (data/css/layout.toml); fixed in\n"
                            "csslattice.h: lens magnification %.2f, radius %.1f cells, lean %.2f", (double)CSS_LENS_MAG, (double)CSS_LENS_R, (double)CSS_LENS_FOLLOW);
        const char *group = "";
        bool openg = false;
        for (int i = 0; i < kBgParamCount; i++) {
            const BgParamDef *d = &kBgParams[i];
            if (strcmp(d->group, group)) {
                group = d->group;
                // $SM_CSS_PANEL_GROUP=NAME opens that group and scrolls to it (headless captures of the panel)
                static const char *const want = getenv("SM_CSS_PANEL_GROUP");
                const bool pick = want && !strcmp(want, group);
                openg = ImGui::CollapsingHeader(group, !strcmp(group, "Palette") || pick ? ImGuiTreeNodeFlags_DefaultOpen : 0);
                if (pick) ImGui::SetScrollHereY(0.0F);
            }
            if (!openg) continue;
            float *v = bg_param_ptr(p, d);
            bool changed = false;
            if (d->type == BP_C) changed = ImGui::ColorEdit3(d->name, v, ImGuiColorEditFlags_DisplayHex);
            else if (d->type == BP_I) changed = ImGui::SliderInt(d->name, (int *)v, (int)d->lo, (int)d->hi);
            else changed = ImGui::SliderFloat(d->name, v, d->lo, d->hi, "%.3f");
            if (changed) s_sel = -1;
        }
    }
}

extern "C" void cssview_imgui_panel(bool *open)
{
    if (!open || !*open) return;
    ImGui::SetNextWindowPos(ImVec2(490, 40), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(380, 720), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Character select view", open)) cssview_imgui_body();
    ImGui::End();
}
#else
extern "C" void cssview_imgui_panel(bool *open) { (void)open; }
extern "C" void cssview_imgui_body(void) {}
#endif
