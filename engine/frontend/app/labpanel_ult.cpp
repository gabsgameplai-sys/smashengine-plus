// labpanel_ult.cpp — the lab mode panel's Ultimate tabs (labpanel.cpp calls these): a fighter's fighter_param values and
// vl.prc values, and its moves' ATTACK arguments, as sliders around the shipped value. A commit is keyed by the fighter's kind
// (ult_tune.h), so it reaches the sim as the value is read.
#include "labpanel_ult.h"

#ifdef SM_IMGUI

#include <stdio.h>
#include <string.h>

#include "imgui.h"

extern "C" {
#include "ult_tune.h"
}

namespace {

enum { MAX_SLIDERS = 4096, MAX_EVENTS = 4096 };

struct Who { const Entity *e; u32 kind; const char *name; };

// The Ultimate fighters of the match, one per kind.
int fighters(const World &w, bool in_match, Who *who, int cap)
{
    int n = 0;
    for (s32 i = 0; in_match && i < w.nentities && n < cap; i++) {
        u32 kind;
        const char *name;
        if (!ult_tune_fighter_info(&w, &w.entities[i], &kind, &name)) continue;
        bool seen = false;
        for (int k = 0; k < n; k++) seen |= who[k].kind == kind;
        if (!seen) who[n++] = { &w.entities[i], kind, name };
    }
    return n;
}

int pick(const Who *who, int n, s32 *sel, const char *label, int width)
{
    int cur = 0;
    for (int k = 0; k < n; k++)
        if ((s32)who[k].kind + 1 == *sel) cur = k;
    ImGui::SetNextItemWidth((float)width);
    if (ImGui::BeginCombo(label, who[cur].name)) {
        for (int k = 0; k < n; k++)
            if (ImGui::Selectable(who[k].name, k == cur)) *sel = (s32)who[k].kind + 1;
        ImGui::EndCombo();
    }
    return cur;
}

// One value row: slider, reset, name. `ship` is the shipped value, `now` the one the sim reads; the slider commits through lab_push.
void value_row(LabCtl *lab, LabSlider &sl, float &ed, u32 key, u32 owner, const char *name, float ship, float now, float lo, float hi, bool whole)
{
    if (ship < lo) lo = ship;
    if (ship > hi) hi = ship;
    if (now < lo) lo = now;
    if (now > hi) hi = now;
    if (!sl.was_active) ed = now;
    ImGui::BeginDisabled(!lab->can_edit);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4F);
    if (whole) {
        int v = (int)(ed + (ed < 0 ? -0.5F : 0.5F));
        ImGui::SliderInt("##v", &v, (int)lo, (int)hi);
        ed = (float)v;
    } else {
        ImGui::SliderFloat("##v", &ed, lo, hi, "%.4g");
    }
    const bool active = ImGui::IsItemActive();
    const bool typing = active && ImGui::GetIO().WantTextInput;
    if (lab_slider_step(&sl, active, typing, ed, ImGui::GetIO().MousePos.x, ImGui::GetTime())) lab_push(lab, key, owner, ed);
    ImGui::SameLine();
    ImGui::BeginDisabled(now == ship);
    if (ImGui::SmallButton("reset")) lab_push(lab, key, owner, ship), ed = ship;
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Text("%s%s", name, now != ship ? "  *" : "");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("shipped %.6g, now %.6g", (double)ship, (double)now);
}

const Entity *entity_of(const World &w, u32 kind)
{
    for (s32 i = 0; i < w.nentities; i++) {
        u32 k;
        const char *nm;
        if (ult_tune_fighter_info(&w, &w.entities[i], &k, &nm) && k == kind) return &w.entities[i];
    }
    return NULL;
}

}   // namespace

void labpanel_ult_fighters(LabCtl *lab, const FSession *s)
{
    static s32 sel;
    static char filter[48];
    static LabSlider sliders[MAX_SLIDERS];
    static float edits[MAX_SLIDERS];
    const World &w = s->sim.world;
    const bool in_match = s->st.phase == SESSION_MATCH;
    Who who[SESSION_MAX_PLAYERS * 2];
    const int n = fighters(w, in_match, who, (int)(sizeof who / sizeof who[0]));
    if (!n) {
        ImGui::TextDisabled("%s", in_match ? "No Ultimate fighter in this match." : "Start a match with an Ultimate fighter to tune it.");
        return;
    }
    const s32 before = sel;
    const int cur = pick(who, n, &sel, "fighter", 160);
    if (before != (s32)who[cur].kind + 1 && sel == before) sel = (s32)who[cur].kind + 1;
    static s32 s_for = -1;
    if (s_for != sel) s_for = sel, memset(sliders, 0, sizeof sliders);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##uf", "filter", filter, sizeof filter);
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else ImGui::TextDisabled("Physics and timing apply from the next time a state sets them up; edits last for this match.");
    const Entity *e = who[cur].e;
    const u32 kind = who[cur].kind;
    ImGui::BeginChild("ufields", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (ImGui::CollapsingHeader("Physics and timing (fighter_param)", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (u32 i = 0, nf = ult_tune_fp_count(); i < nf && i < MAX_SLIDERS; i++) {
            const char *name;
            bool whole;
            f32 flo, fhi;
            if (!ult_tune_fp_info(i, &name, &whole, &flo, &fhi) || !ult_tune_fp_has(&w, e, i)) continue;
            if (filter[0] && !strstr(name, filter)) continue;
            const float ship = ult_tune_fp_shipped(&w, e, i), now = ult_tune_fp_now(&w, e, i);
            float lo, hi;
            lab_attr_range(ship, whole, &lo, &hi);
            if (lo < flo) lo = flo;
            if (hi > fhi) hi = fhi;
            ImGui::PushID((int)i);
            value_row(lab, sliders[i], edits[i], ult_tune_fp_key(i), kind, name, ship, now, lo, hi, whole);
            ImGui::PopID();
        }
    }
    if (ImGui::CollapsingHeader("This fighter's own values (vl.prc)", filter[0] ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
        const u32 nv = ult_tune_vl_count(&w, e);
        ImGuiListClipper clip;
        clip.Begin((int)nv);
        // (with a filter every row's name is looked at: the rows are few then, the clipper only skips when none is asked)
        auto draw = [&](u32 i) {
            char name[128];
            u32 index;
            f32 ship, now;
            if (!ult_tune_vl_entry(&w, e, i, name, sizeof name, &index, &ship, &now)) return;
            if (filter[0] && !strstr(name, filter)) return;
            float lo, hi;
            lab_attr_range(ship, false, &lo, &hi);
            ImGui::PushID((int)i);
            const u32 slot = MAX_SLIDERS / 2 + i % (MAX_SLIDERS / 2);
            value_row(lab, sliders[slot], edits[slot], ult_tune_vl_key(index), kind, name + 7, ship, now, lo, hi, false);
            ImGui::PopID();
        };
        if (filter[0]) {
            for (u32 i = 0; i < nv; i++) draw(i);
        } else {
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) draw((u32)i);
        }
    }
    ImGui::EndChild();
}

void labpanel_ult_moves(LabCtl *lab, const FSession *s)
{
    static s32 sel;
    static char filter[48];
    static s32 script_first = -1, script_count;   // the picked script's events (ordinals are in script order)
    static char picked[96];
    static LabSlider sliders[ULT_MV_SLOTS * 32];
    static float edits[ULT_MV_SLOTS * 32];
    const World &w = s->sim.world;
    const bool in_match = s->st.phase == SESSION_MATCH;
    Who who[SESSION_MAX_PLAYERS * 2];
    const int n = fighters(w, in_match, who, (int)(sizeof who / sizeof who[0]));
    if (!n) {
        ImGui::TextDisabled("%s", in_match ? "No Ultimate fighter in this match." : "Start a match with an Ultimate fighter to tune its moves.");
        return;
    }
    const int cur = pick(who, n, &sel, "fighter", 130);
    static s32 s_for = -1;
    if (s_for != (s32)who[cur].kind) s_for = (s32)who[cur].kind, picked[0] = 0, script_first = -1, memset(sliders, 0, sizeof sliders);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##um", "filter scripts (attack, special, throw...)", filter, sizeof filter);
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else ImGui::TextDisabled("Each script's ATTACK events. Edits last for this match; a hitbox made after the edit uses it.");
    const Entity *e = who[cur].e;
    const u32 kind = who[cur].kind;
    const u32 nev = ult_tune_ev_count(&w, e);
    if (script_first < 0) {   // a fighter's first look opens on its first jab, the most edited move
        for (u32 i = 0; i < nev && script_first < 0; i++) {
            UltTuneEv ev;
            if (!ult_tune_ev_info(&w, e, i, &ev) || !strstr(ev.label, "attack11")) continue;
            u32 j = i + 1;
            for (UltTuneEv nx; j < nev && ult_tune_ev_info(&w, e, j, &nx) && !strcmp(nx.script, ev.script); j++) {}
            snprintf(picked, sizeof picked, "%s", ev.script);
            script_first = (s32)i, script_count = (s32)(j - i);
        }
    }
    ImGui::BeginChild("uscripts", ImVec2(ImGui::GetContentRegionAvail().x * 0.38F, 0), ImGuiChildFlags_Borders);
    for (u32 i = 0; i < nev;) {
        UltTuneEv ev;
        if (!ult_tune_ev_info(&w, e, i, &ev)) break;
        u32 j = i + 1;   // the script's events follow one another
        for (UltTuneEv nx; j < nev && ult_tune_ev_info(&w, e, j, &nx) && !strcmp(nx.script, ev.script); j++) {}
        if (!filter[0] || strstr(ev.script, filter)) {
            char line[128];
            snprintf(line, sizeof line, "%s  (%u)", ev.label, (unsigned)(j - i));
            if (ImGui::Selectable(line, !strcmp(picked, ev.script))) {
                snprintf(picked, sizeof picked, "%s", ev.script);
                script_first = (s32)i, script_count = (s32)(j - i);
                memset(sliders, 0, sizeof sliders);
            }
        }
        i = j;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("uevents", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (script_first < 0) {
        ImGui::TextDisabled("Pick a script.");
    } else {
        for (s32 b = 0; b < script_count && b < 32; b++) {
            const u32 ord = (u32)(script_first + b);
            UltTuneEv ev;
            if (!ult_tune_ev_info(&w, e, ord, &ev)) break;
            ImGui::PushID((int)ord);
            ImGui::SeparatorText("");
            ImGui::Text("%s  hitbox %u  (event %u, word %u)", ev.abs ? "throw hit" : "create", (unsigned)ev.hitbox, (unsigned)ord, (unsigned)ev.pc);
            for (u32 slot = 0; slot < ULT_MV_SLOTS; slot++) {
                if (!ev.has[slot]) continue;
                f32 flo, fhi;
                bool whole;
                if (!ult_tune_mv_range(slot, &flo, &fhi, &whole)) continue;
                const float ship = ev.base[slot], now = ult_tune_ev_now(&w, e, ord, slot);
                float lo, hi;
                lab_attr_range(ship, false, &lo, &hi);
                if (ship < 0 || flo < 0) {   // signed ones (angle, offsets): around the shipped value
                    const float span = (ship < 0 ? -ship : ship) * 2.0F < 90.0F ? 90.0F : (ship < 0 ? -ship : ship) * 2.0F;
                    lo = ship - span, hi = ship + span;
                }
                if (lo < flo) lo = flo;
                if (hi > fhi) hi = fhi;
                ImGui::PushID((int)slot);
                const u32 si = (u32)b * ULT_MV_SLOTS + slot;
                value_row(lab, sliders[si], edits[si], ult_tune_move_key(ord, slot), kind, ult_tune_mv_name(slot), ship, now, lo, hi, whole);
                ImGui::PopID();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

bool labpanel_ult_range(const World &w, u32 key, u32 owner, f32 *lo, f32 *hi, f32 *ship, bool *whole)
{
    const Entity *e = entity_of(w, owner);
    if (!e) return false;
    const u32 space = key >> SM_PK_SHIFT, index = key & 0xFFFFFFu;
    if (space == SM_PK_ULT_FP) {
        const char *nm;
        f32 flo, fhi;
        if (!ult_tune_fp_info(index, &nm, whole, &flo, &fhi) || !ult_tune_fp_has(&w, e, index)) return false;
        *ship = ult_tune_fp_shipped(&w, e, index);
        lab_attr_range(*ship, *whole, lo, hi);
        if (*lo < flo) *lo = flo;
        if (*hi > fhi) *hi = fhi;
        return true;
    }
    if (space == SM_PK_ULT_VL) {
        for (u32 i = 0, nv = ult_tune_vl_count(&w, e); i < nv; i++) {
            char nm[128];
            u32 idx;
            f32 sh, now;
            if (!ult_tune_vl_entry(&w, e, i, nm, sizeof nm, &idx, &sh, &now) || idx != index) continue;
            *ship = sh, *whole = false;
            lab_attr_range(sh, false, lo, hi);
            return true;
        }
        return false;
    }
    if (space == SM_PK_ULT_MOVE) {
        UltTuneEv ev;
        const u32 slot = index & 15u;
        f32 flo, fhi;
        if (!ult_tune_ev_info(&w, e, index >> 4, &ev) || !ev.has[slot] || !ult_tune_mv_range(slot, &flo, &fhi, whole)) return false;
        *ship = ev.base[slot];
        lab_attr_range(*ship, false, lo, hi);
        if (*ship < 0 || flo < 0) {
            const float m = *ship < 0 ? -*ship : *ship, span = m * 2.0F < 90.0F ? 90.0F : m * 2.0F;
            *lo = *ship - span, *hi = *ship + span;
        }
        if (*lo < flo) *lo = flo;
        if (*hi > fhi) *hi = fhi;
        return true;
    }
    return false;
}

#endif
