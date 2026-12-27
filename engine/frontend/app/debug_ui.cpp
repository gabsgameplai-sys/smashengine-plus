// debug_ui.cpp — the UI theme panel (F3, in imgui_ui.cpp's frame): the backgrounds' parameters (flag.h's FlagParams, walked
// through its FlagParamDef table), the fonts and the palette, with Save / Reload / Defaults / Reseed. A saved file
// (data/themes/rot/flag.params) is read again at start. It only builds widgets: the ImGui backend is imgui_ui.cpp's.
#include "debug_ui.h"

#include <string.h>
extern "C" {
#include "flag.h"
#include "sm_path.h"
bool tx_set_font(int face, const char *file);   // engine/frontend/app/css/text.c: faces 0 UI, 1 title
const char *tx_font_file(int face);
void css_debug_extra_boxes(int n);   // engine/frontend/ui/css.c
int css_debug_extra_boxes_get(void);
}

void debug_ui_apply_saved_fonts(void)
{
    FlagParams *p = flag_params();
    if (p->font_body[0] && !tx_set_font(0, p->font_body)) p->font_body[0] = 0;
    if (p->font_title[0] && !tx_set_font(1, p->font_title)) p->font_title[0] = 0;
    if (p->font_sub[0] && !tx_set_font(4, p->font_sub)) p->font_sub[0] = 0;
    if (p->font_text[0] && !tx_set_font(5, p->font_text)) p->font_text[0] = 0;
}

#ifdef SM_IMGUI

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"


// data/fonts/*.ttf, rescanned when the picker opens
static std::vector<std::string> s_fonts;
static void scan_fonts(void)
{
    s_fonts.clear();
    char dir[4300];
    snprintf(dir, sizeof dir, "%s/fonts", sm_data_dir());
    if (DIR *d = opendir(dir)) {
        while (dirent *e = readdir(d)) {
            size_t n = strlen(e->d_name);
            if (n > 4 && !strcasecmp(e->d_name + n - 4, ".ttf")) s_fonts.push_back(e->d_name);
        }
        closedir(d);
    }
    std::sort(s_fonts.begin(), s_fonts.end());
}

// A combo over the font files; picking one swaps that face now and remembers it for Save.
static void font_combo(const char *label, int face, char *slot /* FlagParams.font_* */)
{
    if (ImGui::BeginCombo(label, tx_font_file(face))) {
        if (ImGui::IsWindowAppearing() || s_fonts.empty()) scan_fonts();
        for (const std::string &f : s_fonts) {
            bool cur = !strcmp(f.c_str(), tx_font_file(face));
            if (ImGui::Selectable(f.c_str(), cur) && tx_set_font(face, f.c_str())) snprintf(slot, 64, "%s", f.c_str());
            if (cur) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
}

static char s_status[160];
static double s_status_until;

static void status(const char *fmt, const char *arg)
{
    snprintf(s_status, sizeof s_status, fmt, arg);
    s_status_until = ImGui::GetTime() + 4.0;
}

bool debug_ui_panel(bool *show, bool *hide_shell, bool *show_panels, FakeDevices *fake, FakeNowPlaying *np,
                    const char *const *themes, s32 nthemes, char *theme, size_t theme_n, u32 *games)
{
    bool changed = false;
    if (*show) {
        FlagParams *p = flag_params();
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 400.0F, 20), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(380, 640), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("UI theme (F3)", show)) { ImGui::End(); return false; }
        if (nthemes > 0) {   // the room's first theme, picked before PLAY LOCAL / CREATE ROOM (the shell's THEME cycler's setting)
            s32 at = -1;
            for (s32 i = 0; i < nthemes; i++)
                if (!strcmp(themes[i], theme)) at = i;
            if (ImGui::BeginCombo("room theme", at >= 0 ? themes[at] : "(none)")) {
                for (s32 i = 0; i < nthemes; i++)
                    if (ImGui::Selectable(themes[i], i == at)) {
                        snprintf(theme, theme_n, "%s", themes[i]);
                        changed = true;
                    }
                ImGui::EndCombo();
            }
        }
        {   // which games the room loads (a debug view of every layout with any set of games: the theme's own games list still narrows it)
            static const char *const kGames[5] = { "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };
            ImGui::TextUnformatted("loaded games");
            for (u32 g = 0; g < 5; g++) {
                bool on = (*games >> g) & 1u;
                ImGui::SameLine();
                if (ImGui::Checkbox(kGames[g], &on)) {
                    const u32 m = on ? *games | 1u << g : *games & ~(1u << g);
                    if (m) *games = m;   // (at least one)
                }
            }
        }
        if (ImGui::Button("Save")) status(flag_save() ? "saved %s" : "SAVE FAILED: %s", flag_path());
        ImGui::SameLine();
        if (ImGui::Button("Reload")) status(flag_load() ? "loaded %s" : "no file at %s", flag_path());
        ImGui::SameLine();
        if (ImGui::Button("Defaults")) { flag_defaults(p); status("%s", "defaults restored (not saved)"); }
        ImGui::SameLine();
        if (ImGui::Button("Reseed")) p->seed = (s32)(SDL_GetTicks() % 10000);
        ImGui::SameLine();
        if (ImGui::Button("Reset sims")) { flag_reset_sims(); status("%s", "mouse simulations cleared"); }
        {   // the wings character select: test boxes after the players', to watch the row slide and the Random button squeeze (local, for the eye only)
            int n = css_debug_extra_boxes_get();
            ImGui::Text("wings test boxes: %d", n);
            ImGui::SameLine();
            if (ImGui::Button("-##tb")) css_debug_extra_boxes(n - 1);
            ImGui::SameLine();
            if (ImGui::Button("+##tb")) css_debug_extra_boxes(n + 1);
        }
        ImGui::Checkbox("hide menu (background only)", hide_shell);
        ImGui::Checkbox("show devices + volume on HOME", show_panels);
        if (ImGui::CollapsingHeader("Now playing", ImGuiTreeNodeFlags_DefaultOpen)) {
            static const char *const kVar[] = { "card above sliders", "art left of sliders", "ticker bar above", "music slider is the card", "bare hairline sliders", "vertical bars + icons" };
            ImGui::Checkbox("a song is playing", &np->on);
            ImGui::Combo("layout", &np->variant, kVar, 6);
            ImGui::InputText("title", np->title, sizeof np->title);
            ImGui::InputText("artist", np->artist, sizeof np->artist);
            ImGui::SliderInt("art seed", &np->art_seed, 0, 20);
        }
        if (ImGui::CollapsingHeader("Devices", ImGuiTreeNodeFlags_DefaultOpen)) {
            int mode = fake->on ? 1 : 0;
            ImGui::RadioButton("real connected devices", &mode, 0);
            ImGui::RadioButton("set them here", &mode, 1);
            fake->on = mode == 1;
            ImGui::BeginDisabled(!fake->on);
            ImGui::SliderInt("GameCube", &fake->gc, 0, 4);
            ImGui::SliderInt("generic (A B X Y)", &fake->pad, 0, 8);
            ImGui::SliderInt("generic (PlayStation)", &fake->ps, 0, 8);
            ImGui::Checkbox("keyboard", &fake->keys);
            ImGui::EndDisabled();
        }
        if (ImGui::GetTime() < s_status_until) ImGui::TextWrapped("%s", s_status);
        else ImGui::TextDisabled("%s", flag_path());
        ImGui::Separator();
        if (ImGui::CollapsingHeader("Fonts", ImGuiTreeNodeFlags_DefaultOpen)) {
            font_combo("UI font", 0, p->font_body);
            font_combo("title font", 1, p->font_title);
            font_combo("shell subheading", 4, p->font_sub);
            font_combo("shell body", 5, p->font_text);
            if (ImGui::Button("Rescan data/fonts")) scan_fonts();
            ImGui::SameLine();
            if (ImGui::Button("Built-in fonts")) {
                tx_set_font(0, "Orbitron.ttf"); tx_set_font(1, "Michroma-Regular.ttf");
                tx_set_font(4, "Orbitron.ttf"); tx_set_font(5, "Rajdhani-Medium.ttf");
                p->font_body[0] = p->font_title[0] = p->font_sub[0] = p->font_text[0] = 0;
            }
        }
        if (ImGui::CollapsingHeader("Palette (monochrome)", ImGuiTreeNodeFlags_DefaultOpen)) {
            static float hue = 235.0F, sat = 1.0F;
            static const struct { const char *name; float hue, sat; } kPresets[] = {
                { "Current", 235, 1.0F }, { "Cobalt", 222, 1.6F }, { "Azure", 205, 1.4F }, { "Ice", 195, 0.55F },
                { "Steel", 215, 0.45F }, { "Slate", 220, 0.22F }, { "Indigo", 250, 1.4F }, { "Deep", 228, 2.0F },
            };
            bool go = ImGui::SliderFloat("hue", &hue, 0.0F, 360.0F, "%.0f deg");
            go |= ImGui::SliderFloat("saturation", &sat, 0.0F, 2.5F);
            for (size_t i = 0; i < sizeof kPresets / sizeof kPresets[0]; i++) {
                if (i % 4) ImGui::SameLine();
                if (ImGui::Button(kPresets[i].name)) hue = kPresets[i].hue, sat = kPresets[i].sat, go = true;
            }
            if (go) flag_palette(p, hue, sat);   // (writes the colours below; edit them after for fine tuning)
        }
        s32 n = 0;
        const FlagParamDef *defs = flag_defs(&n);
        const char *group = nullptr;
        bool open = false;
        for (s32 i = 0; i < n; i++) {
            const FlagParamDef *d = &defs[i];
            if (!group || strcmp(group, d->group)) {
                if (open) ImGui::TreePop();
                group = d->group;
                open = ImGui::CollapsingHeader(group, ImGuiTreeNodeFlags_DefaultOpen);
                if (open) ImGui::TreePush(group);
            }
            if (!open) continue;
            char *b = (char *)p + d->off;
            switch (d->kind) {
            case FP_FLOAT:
                if (flag_def_count(d) == 4) {
                    static const char *const kTypes[4] = { "sway", "kink", "curl", "taut" };
                    ImGui::TextUnformatted("strand types (odds)");
                    for (s32 k = 0; k < 4; k++) ImGui::SliderFloat(kTypes[k], (float *)b + k, d->lo, d->hi);
                } else {
                    ImGui::SliderFloat(d->name, (float *)b, d->lo, d->hi);
                }
                break;
            case FP_INT: ImGui::SliderInt(d->name, (int *)b, (int)d->lo, (int)d->hi); break;
            case FP_BOOL: ImGui::Checkbox(d->name, (bool *)b); break;
            case FP_COLOR: ImGui::ColorEdit3(d->name, (float *)b); break;
            case FP_COLOR4: ImGui::ColorEdit4(d->name, (float *)b, ImGuiColorEditFlags_AlphaPreviewHalf); break;
            }
        }
        if (open) ImGui::TreePop();
        ImGui::End();
    }
    return changed;
}
#endif   // SM_IMGUI
