// labpanel.cpp — the lab mode panel (see labpanel.h).
#include "labpanel.h"

#ifdef SM_IMGUI

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "imgui.h"
#include "labpanel_ult.h"

extern "C" {
#include "applog.h"
#include "brawl_game.h"
#include "labchart.h"
#include "melee_game.h"
#include "melee_script.h"
#include "sm_pack.h"
#include "sm4sh_tune.h"
#include "sm_path.h"
#include "ssb64_tune.h"
}

// The panel's own widget state: the value each slider shows while it is held (it follows the room's value otherwise).
static float s_edit[SM_P_COUNT];

static float effective(const ParamState &ps, u32 sym)
{
    f32 v;
    return sm_param_committed(&ps, sym, SM_PARAM_OWNER_ALL, &v) ? v : kSmParams[sym].def;
}

// A key's name for the Pending list: a registry name, or its key space's own.
static void key_label(u32 key, char *out, size_t n)
{
    if (key < SM_P_COUNT) {
        snprintf(out, n, "%s", kSmParams[key].name);
        return;
    }
    const SmParamKeySpace *ks = sm_param_keyspace(key >> SM_PK_SHIFT);
    if (!ks || !ks->name || !ks->name(key & 0xFFFFFFu, out, n)) snprintf(out, n, "key %08x", (unsigned)key);
}

static void owner_label(u32 key, u32 owner, char *out, size_t n)
{
    if (owner == SM_PARAM_OWNER_ALL) {
        snprintf(out, n, "all");
        return;
    }
    const SmParamKeySpace *ks = key >= SM_P_COUNT ? sm_param_keyspace(key >> SM_PK_SHIFT) : NULL;
    if (ks && ks->owner_name && ks->owner_name(owner, out, n)) return;
    snprintf(out, n, owner == SM_PARAM_COMMON ? "common" : "%04x", (unsigned)owner);
}

static void params_tab(LabCtl *lab, const FSession *s)
{
    const bool in_match = s && s->st.phase == SESSION_MATCH;
    const ParamState &ps = s->sim.world.params;
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else if (!in_match) ImGui::TextDisabled("Edits start with a match; they last for that match.");
    else ImGui::TextDisabled("Edits last for this match. Release the slider (or rest on it) to apply.");
    static char filter[48];
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "filter", filter, sizeof filter);
    const char *group = NULL;
    bool open = false;
    for (u32 sym = 1; sym < SM_P_COUNT; sym++) {
        const SmParamDef &d = kSmParams[sym];
        if (filter[0] && !strstr(d.name, filter) && !strstr(d.label, filter) && !strstr(d.group, filter)) continue;
        if (!group || strcmp(group, d.group)) {
            group = d.group;
            open = ImGui::CollapsingHeader(d.group, filter[0] ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        }
        if (!open) continue;
        ImGui::PushID((int)sym);
        const bool match_only = d.when == SM_PW_MATCH && in_match;   // read once when the match began
        ImGui::BeginDisabled(!lab->can_edit || !in_match || match_only);
        float cur = effective(ps, sym);
        LabSlider &sl = lab->slider[sym];
        // the slider follows the room's value until it is grabbed
        if (!sl.was_active) s_edit[sym] = cur;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.55F);
        ImGui::SliderFloat("##v", &s_edit[sym], d.min, d.max, "%.3g");
        const bool active = ImGui::IsItemActive();
        const bool typing = active && ImGui::GetIO().WantTextInput;
        if (lab_slider_step(&sl, active, typing, s_edit[sym], ImGui::GetIO().MousePos.x, ImGui::GetTime()))
            lab_push(lab, sym, SM_PARAM_OWNER_ALL, s_edit[sym]);
        ImGui::SameLine();
        ImGui::BeginDisabled(cur == d.def);
        if (ImGui::SmallButton("reset")) lab_push(lab, sym, SM_PARAM_OWNER_ALL, d.def), s_edit[sym] = d.def;
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextUnformatted(d.label);
        ImGui::EndDisabled();
        if (match_only && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Read once when the match starts: applies next match.");
        ImGui::PopID();
    }
}

// The Melee attribute browser: one tab for the Melee fighters in this match. A fighter, then its tunable attribute fields as
// sliders around the shipped value; a commit is keyed by the field's byte offset and the fighter's kind (melee_tune.c).
static void melee_tab(LabCtl *lab, const FSession *s)
{
    const World &w = s->sim.world;
    const bool in_match = s->st.phase == SESSION_MATCH;
    struct Who { const Entity *e; u32 kind; const char *name; } who[SESSION_MAX_PLAYERS * 2];
    int nwho = 0;
    for (s32 i = 0; in_match && i < w.nentities && nwho < (int)SM_ARRAY_COUNT(who); i++) {
        u32 kind;
        const char *name;
        if (!melee_fighter_info(&w, &w.entities[i], &kind, &name)) continue;
        bool seen = false;
        for (int k = 0; k < nwho; k++) seen |= who[k].kind == kind;
        if (!seen) who[nwho++] = { &w.entities[i], kind, name };
    }
    if (!nwho) {
        ImGui::TextDisabled("%s", in_match ? "No Melee fighter in this match." : "Start a match with a Melee fighter to tune its attributes.");
        return;
    }
    int cur = 0;
    for (int k = 0; k < nwho; k++)
        if ((s32)who[k].kind + 1 == lab->mattr_sel) cur = k;
    if ((s32)who[cur].kind + 1 != lab->mattr_sel) {   // a new fighter: its sliders start from what the room says
        lab->mattr_sel = (s32)who[cur].kind + 1;
        memset(lab->mattr, 0, sizeof lab->mattr);
    }
    ImGui::SetNextItemWidth(160);
    if (ImGui::BeginCombo("fighter", who[cur].name)) {
        for (int k = 0; k < nwho; k++)
            if (ImGui::Selectable(who[k].name, k == cur)) lab->mattr_sel = (s32)who[k].kind + 1, memset(lab->mattr, 0, sizeof lab->mattr);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##mf", "filter", lab->mattr_filter, sizeof lab->mattr_filter);
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else ImGui::TextDisabled("Sliders run from 0 to three times the shipped value. Edits last for this match; Save as a pack keeps them.");
    const Entity *e = who[cur].e;
    const u32 kind = who[cur].kind;
    const u8 *shipped = melee_attr_shipped(&w, e), *now = melee_attr_now(&w, e);
    static float s_edit[LAB_MATTR_FIELDS];
    ImGui::BeginChild("fields", ImVec2(0, 0), ImGuiChildFlags_Borders);
    const u32 nf = melee_attr_tunable_count();
    for (u32 i = 0; i < nf && i < LAB_MATTR_FIELDS; i++) {
        const char *name;
        u32 off;
        bool is_count;
        if (!melee_attr_tunable(i, &name, &off, &is_count)) continue;
        if (lab->mattr_filter[0] && !strstr(name, lab->mattr_filter)) continue;
        const float ship = melee_attr_read(shipped, off, is_count), cur_v = melee_attr_read(now, off, is_count);
        float lo, hi;
        lab_attr_range(ship, is_count, &lo, &hi);
        ImGui::PushID((int)i);
        LabSlider &sl = lab->mattr[i];
        if (!sl.was_active) s_edit[i] = cur_v;
        ImGui::BeginDisabled(!lab->can_edit);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4F);
        if (is_count) {
            int v = (int)(s_edit[i] + 0.5F);
            ImGui::SliderInt("##v", &v, (int)lo, (int)hi);
            s_edit[i] = (float)v;
        } else {
            ImGui::SliderFloat("##v", &s_edit[i], lo, hi, "%.4g");
        }
        const bool active = ImGui::IsItemActive();
        const bool typing = active && ImGui::GetIO().WantTextInput;
        if (lab_slider_step(&sl, active, typing, s_edit[i], ImGui::GetIO().MousePos.x, ImGui::GetTime()))
            lab_push(lab, SM_PK(SM_PK_MELEE_ATTR, off), kind, s_edit[i]);
        ImGui::SameLine();
        ImGui::BeginDisabled(cur_v == ship);
        if (ImGui::SmallButton("reset")) lab_push(lab, SM_PK(SM_PK_MELEE_ATTR, off), kind, ship), s_edit[i] = ship;
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("%s%s", name, cur_v != ship ? "  *" : "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("shipped %.6g, now %.6g", (double)ship, (double)cur_v);
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// The Melee move browser: a fighter, an action of its that has hitbox commands, and each command's numeric arguments (damage, size,
// offsets, angle, knockback, shield damage) as sliders around the shipped value. A commit is keyed by the fighter's kind, the
// command's byte offset in its file and the argument's slot (melee_game.h "move parameters"), so it reaches the sim as the command runs.
static const char *short_action(const char *nm, char *out, size_t n)
{
    const char *a = strstr(nm, "_ACTION_");
    snprintf(out, n, "%s", a ? a + 8 : nm);
    char *t = strstr(out, "_figatree");
    if (t) *t = 0;
    return out;
}

static void moves_tab(LabCtl *lab, const FSession *s)
{
    const World &w = s->sim.world;
    const bool in_match = s->st.phase == SESSION_MATCH;
    struct Who { const Entity *e; u32 kind; const char *name; } who[SESSION_MAX_PLAYERS * 2];
    int nwho = 0;
    for (s32 i = 0; in_match && i < w.nentities && nwho < (int)SM_ARRAY_COUNT(who); i++) {
        u32 kind;
        const char *name;
        if (!melee_fighter_info(&w, &w.entities[i], &kind, &name)) continue;
        bool seen = false;
        for (int k = 0; k < nwho; k++) seen |= who[k].kind == kind;
        if (!seen) who[nwho++] = { &w.entities[i], kind, name };
    }
    if (!nwho) {
        ImGui::TextDisabled("%s", in_match ? "No Melee fighter in this match." : "Start a match with a Melee fighter to tune its moves.");
        return;
    }
    int cur = 0;
    for (int k = 0; k < nwho; k++)
        if ((s32)who[k].kind + 1 == lab->mmove_sel) cur = k;
    // The actions that have hitbox commands, listed once per fighter (the scripts do not change in a match).
    static u32 s_actions[1024];
    static u32 s_nactions;
    static s32 s_for_kind = -1;
    const Entity *e = who[cur].e;
    if ((s32)who[cur].kind + 1 != lab->mmove_sel || s_for_kind != (s32)who[cur].kind) {
        lab->mmove_sel = (s32)who[cur].kind + 1;
        lab->mmove_action = -1;
        memset(lab->mmove, 0, sizeof lab->mmove);
        s_for_kind = (s32)who[cur].kind;
        s_nactions = 0;
        MeleeMoveBox probe[LAB_MMOVE_BOXES];
        for (u32 a = 0, n = melee_move_count(&w, e); a < n && s_nactions < SM_ARRAY_COUNT(s_actions); a++)
            if (melee_move_boxes(&w, e, a, probe, LAB_MMOVE_BOXES)) s_actions[s_nactions++] = a;
    }
    ImGui::SetNextItemWidth(130);
    if (ImGui::BeginCombo("fighter", who[cur].name)) {
        for (int k = 0; k < nwho; k++)
            if (ImGui::Selectable(who[k].name, k == cur)) lab->mmove_sel = (s32)who[k].kind + 1, s_for_kind = -1;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##mvf", "filter actions (attack, smash, throw...)", lab->mmove_filter, sizeof lab->mmove_filter);
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else ImGui::TextDisabled("Each action's hitbox commands. Edits last for this match; Save as a pack keeps them.");
    ImGui::BeginChild("actions", ImVec2(ImGui::GetContentRegionAvail().x * 0.38F, 0), ImGuiChildFlags_Borders);
    for (u32 i = 0; i < s_nactions; i++) {
        char tmp[96];
        const char *nm = short_action(melee_move_name(&w, e, s_actions[i]), tmp, sizeof tmp);
        if (lab->mmove_filter[0] && !strstr(nm, lab->mmove_filter)) continue;
        if (ImGui::Selectable(nm, lab->mmove_action == (s32)s_actions[i])) lab->mmove_action = (s32)s_actions[i], memset(lab->mmove, 0, sizeof lab->mmove);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("boxes", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (lab->mmove_action < 0) {
        ImGui::TextDisabled("Pick an action.");
    } else {
        MeleeMoveBox boxes[LAB_MMOVE_BOXES];
        const u32 nb = melee_move_boxes(&w, e, (u32)lab->mmove_action, boxes, LAB_MMOVE_BOXES);
        static float s_unused;
        (void)s_unused;
        for (u32 b = 0; b < nb; b++) {
            const MeleeMoveBox &bx = boxes[b];
            ImGui::PushID((int)b);
            ImGui::SeparatorText("");
            ImGui::Text("%s  hitbox %u  (command at 0x%x)", bx.op == MELEE_SOP_HITBOX ? "create" : bx.op == MELEE_SOP_HITBOX_DAMAGE ? "set damage" : "set size",
                        (unsigned)bx.id, (unsigned)bx.off);
            for (u32 slot = 0; slot < MOVE_SLOTS; slot++) {
                if (!bx.has[slot]) continue;
                static const s32 kLo[MOVE_SLOTS] = { 0, 0, -32768, -32768, -32768, 0, 0, 0, 0, -128 };
                static const s32 kHi[MOVE_SLOTS] = { 1023, 65535, 32767, 32767, 32767, 511, 511, 511, 511, 127 };
                const bool is_signed = kLo[slot] < 0;
                const s32 ship = is_signed ? (s32)bx.base[slot] : (s32)bx.base[slot];
                const s32 now = (s32)melee_move_effective(&w, e, &bx, slot);
                s32 lo, hi;
                lab_int_range(ship, kLo[slot], kHi[slot], &lo, &hi);
                ImGui::PushID((int)slot);
                LabSlider &sl = lab->mmove[(b * MOVE_SLOTS + slot) % LAB_MMOVE_SLIDERS];
                static s32 s_edit[LAB_MMOVE_SLIDERS];
                s32 &ed = s_edit[(b * MOVE_SLOTS + slot) % LAB_MMOVE_SLIDERS];
                if (!sl.was_active) ed = now;
                ImGui::BeginDisabled(!lab->can_edit);
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45F);
                ImGui::SliderInt("##v", &ed, lo, hi);
                const bool active = ImGui::IsItemActive();
                const bool typing = active && ImGui::GetIO().WantTextInput;
                const u32 key = SM_PK(SM_PK_MELEE_MOVE, (bx.off >> 2) << 5 | slot);
                if (lab_slider_step(&sl, active, typing, (float)ed, ImGui::GetIO().MousePos.x, ImGui::GetTime())) lab_push(lab, key, who[cur].kind, (float)ed);
                ImGui::SameLine();
                ImGui::BeginDisabled(now == ship);
                if (ImGui::SmallButton("reset")) lab_push(lab, key, who[cur].kind, (float)ship), ed = ship;
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::Text("%s%s", melee_move_slot_name(slot), now != ship ? "  *" : "");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("shipped %d, now %d", (int)ship, (int)now);
                ImGui::PopID();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

// --- SSB64: the fighter attributes and the hit values (ssb64_tune.h), the same shape as the Melee tabs. The tabs keep their widget
// state here, not in LabCtl: it is reset whenever the fighter changes.
struct Ssb64Who { const Entity *e; u32 kind; const char *name; };

static int ssb64_fighters(const FSession *s, Ssb64Who *who, int cap)
{
    const World &w = s->sim.world;
    int n = 0;
    for (s32 i = 0; s->st.phase == SESSION_MATCH && i < w.nentities && n < cap; i++) {
        u32 kind;
        const char *name;
        if (!ssb64_fighter_info(&w, &w.entities[i], &kind, &name)) continue;
        bool seen = false;
        for (int k = 0; k < n; k++) seen |= who[k].kind == kind;
        if (!seen) who[n++] = { &w.entities[i], kind, name };
    }
    return n;
}

static void ssb64_tab(LabCtl *lab, const FSession *s)
{
    const World &w = s->sim.world;
    Ssb64Who who[SESSION_MAX_PLAYERS * 2];
    const int nwho = ssb64_fighters(s, who, (int)SM_ARRAY_COUNT(who));
    if (!nwho) {
        ImGui::TextDisabled("%s", s->st.phase == SESSION_MATCH ? "No SSB64 fighter in this match." : "Start a match with an SSB64 fighter to tune its attributes.");
        return;
    }
    static s32 s_sel = -1;
    static char s_filter[48];
    static LabSlider s_sl[LAB_MATTR_FIELDS];
    static float s_ed[LAB_MATTR_FIELDS];
    int cur = 0;
    for (int k = 0; k < nwho; k++)
        if ((s32)who[k].kind == s_sel) cur = k;
    if ((s32)who[cur].kind != s_sel) s_sel = (s32)who[cur].kind, memset(s_sl, 0, sizeof s_sl);
    ImGui::SetNextItemWidth(160);
    if (ImGui::BeginCombo("fighter##s64", who[cur].name)) {
        for (int k = 0; k < nwho; k++)
            if (ImGui::Selectable(who[k].name, k == cur)) s_sel = (s32)who[k].kind, memset(s_sl, 0, sizeof s_sl);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##s64f", "filter", s_filter, sizeof s_filter);
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else ImGui::TextDisabled("Sliders run from 0 to three times the shipped value. Edits last for this match; Save as a pack keeps them. (at spawn) fields reach a fighter when it is made.");
    const Entity *e = who[cur].e;
    const u32 kind = who[cur].kind;
    const u8 *shipped = ssb64_attr_shipped(&w, e), *now = ssb64_attr_now(&w, e);
    ImGui::BeginChild("s64fields", ImVec2(0, 0), ImGuiChildFlags_Borders);
    for (u32 i = 0, nf = ssb64_attr_tunable_count(); i < nf && i < LAB_MATTR_FIELDS; i++) {
        const char *name;
        u32 off;
        u8 fk;
        bool at_spawn;
        if (!ssb64_attr_tunable(i, &name, &off, &fk, &at_spawn)) continue;
        if (s_filter[0] && !strstr(name, s_filter)) continue;
        const bool is_count = fk != SSB64_AK_F32;
        const float ship = ssb64_attr_read(shipped, off, fk), cur_v = ssb64_attr_read(now, off, fk);
        float lo, hi;
        lab_attr_range(ship, is_count, &lo, &hi);
        ImGui::PushID((int)i);
        LabSlider &sl = s_sl[i];
        if (!sl.was_active) s_ed[i] = cur_v;
        ImGui::BeginDisabled(!lab->can_edit);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4F);
        if (is_count) {
            int v = (int)(s_ed[i] + 0.5F);
            ImGui::SliderInt("##v", &v, (int)lo, (int)hi);
            s_ed[i] = (float)v;
        } else {
            ImGui::SliderFloat("##v", &s_ed[i], lo, hi, "%.4g");
        }
        const bool active = ImGui::IsItemActive();
        const bool typing = active && ImGui::GetIO().WantTextInput;
        if (lab_slider_step(&sl, active, typing, s_ed[i], ImGui::GetIO().MousePos.x, ImGui::GetTime()))
            lab_push(lab, SM_PK(SM_PK_SSB64_ATTR, off), kind, s_ed[i]);
        ImGui::SameLine();
        ImGui::BeginDisabled(cur_v == ship);
        if (ImGui::SmallButton("reset")) lab_push(lab, SM_PK(SM_PK_SSB64_ATTR, off), kind, ship), s_ed[i] = ship;
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("%s%s%s", name, at_spawn ? " (at spawn)" : "", cur_v != ship ? "  *" : "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("shipped %.6g, now %.6g", (double)ship, (double)cur_v);
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// The SSB64 move browser: a fighter's motions that have hitbox events or a throw, and each event's arguments as sliders around the
// shipped value. A commit is keyed by the fighter's kind, the event's byte offset in its MainMotion file and the slot.
static void ssb64_moves_tab(LabCtl *lab, const FSession *s)
{
    const World &w = s->sim.world;
    Ssb64Who who[SESSION_MAX_PLAYERS * 2];
    const int nwho = ssb64_fighters(s, who, (int)SM_ARRAY_COUNT(who));
    if (!nwho) {
        ImGui::TextDisabled("%s", s->st.phase == SESSION_MATCH ? "No SSB64 fighter in this match." : "Start a match with an SSB64 fighter to tune its moves.");
        return;
    }
    enum { MAXBOX = 16, SLIDERS = MAXBOX * SSB64_MV_SLOTS };
    static s32 s_sel = -1, s_built = -1, s_action = -1;
    static u32 s_actions[512], s_nactions;
    static char s_filter[48];
    static LabSlider s_sl[SLIDERS];
    static s32 s_ed[SLIDERS];
    int cur = 0;
    for (int k = 0; k < nwho; k++)
        if ((s32)who[k].kind == s_sel) cur = k;
    s_sel = (s32)who[cur].kind;
    const Entity *e = who[cur].e;
    if (s_built != s_sel) {   // the motions that have hitbox events, listed once per fighter (the scripts do not change in a match)
        s_built = s_sel, s_action = -1, s_nactions = 0;
        memset(s_sl, 0, sizeof s_sl);
        Ssb64MoveBox probe[MAXBOX];
        for (u32 a = 0, n = ssb64_move_count(&w, e); a < n && s_nactions < SM_ARRAY_COUNT(s_actions); a++)
            if (ssb64_move_boxes(&w, e, a, probe, MAXBOX)) s_actions[s_nactions++] = a;
    }
    ImGui::SetNextItemWidth(130);
    if (ImGui::BeginCombo("fighter##s64m", who[cur].name)) {
        for (int k = 0; k < nwho; k++)
            if (ImGui::Selectable(who[k].name, k == cur)) s_sel = (s32)who[k].kind;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##s64mf", "filter motions (Attack, Throw, Special...)", s_filter, sizeof s_filter);
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else ImGui::TextDisabled("Each motion's hitbox events and throws. Edits last for this match; a hitbox already out keeps its values.");
    ImGui::BeginChild("s64actions", ImVec2(ImGui::GetContentRegionAvail().x * 0.38F, 0), ImGuiChildFlags_Borders);
    for (u32 i = 0; i < s_nactions; i++) {
        const char *nm = ssb64_move_name(&w, e, s_actions[i]);
        if (s_filter[0] && !strstr(nm, s_filter)) continue;
        if (ImGui::Selectable(nm[0] ? nm : "?", s_action == (s32)s_actions[i])) s_action = (s32)s_actions[i], memset(s_sl, 0, sizeof s_sl);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("s64boxes", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (s_action < 0) {
        ImGui::TextDisabled("Pick a motion.");
    } else {
        Ssb64MoveBox boxes[MAXBOX];
        const u32 nb = ssb64_move_boxes(&w, e, (u32)s_action, boxes, MAXBOX);
        for (u32 b = 0; b < nb; b++) {
            const Ssb64MoveBox &bx = boxes[b];
            ImGui::PushID((int)b);
            ImGui::SeparatorText("");
            ImGui::Text("%s  (at 0x%x)", bx.op == 12 ? "throw" : bx.op == 7 ? "set offset" : bx.op == 8 ? "set damage" : bx.op == 9 ? "set size" : "hitbox",
                        (unsigned)bx.off);
            for (u32 slot = 0; slot < SSB64_MV_SLOTS; slot++) {
                if (!bx.has[slot]) continue;
                const s32 ship = bx.base[slot];
                const u32 key = SM_PK(SM_PK_SSB64_MOVE, SSB64_MOVE_FILE(bx.off, slot));
                f32 cv;
                const s32 now = sm_param_committed(&w.params, key, who[cur].kind, &cv) ? (s32)cv : ship;
                s32 lo, hi;
                ssb64_int_range(ship, slot, &lo, &hi);
                ImGui::PushID((int)slot);
                const u32 si = (b * SSB64_MV_SLOTS + slot) % SLIDERS;
                LabSlider &sl = s_sl[si];
                s32 &ed = s_ed[si];
                if (!sl.was_active) ed = now;
                ImGui::BeginDisabled(!lab->can_edit);
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45F);
                ImGui::SliderInt("##v", &ed, lo, hi);
                const bool active = ImGui::IsItemActive();
                const bool typing = active && ImGui::GetIO().WantTextInput;
                if (lab_slider_step(&sl, active, typing, (float)ed, ImGui::GetIO().MousePos.x, ImGui::GetTime())) lab_push(lab, key, who[cur].kind, (float)ed);
                ImGui::SameLine();
                ImGui::BeginDisabled(now == ship);
                if (ImGui::SmallButton("reset")) lab_push(lab, key, who[cur].kind, (float)ship), ed = ship;
                ImGui::EndDisabled();
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::Text("%s%s", ssb64_move_slot_name(slot), now != ship ? "  *" : "");
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("shipped %d, now %d", (int)ship, (int)now);
                ImGui::PopID();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

// The Recent tab: the grouped "recently used" chart (labchart.h): per player, a group per move the fighter started, newest first,
// with all the move's parameters listed from the moment it starts (value, default, edit state, last read), then the player's
// Other section (read, but in no listed group). Nothing expires; rows not read for a few seconds are dimmed. A flat list of every
// read is one checkbox away. A row picked opens an editor under the chart that commits through the same queue as the other tabs.
static const s32 kMoveLo[MOVE_SLOTS] = { 0, 0, -32768, -32768, -32768, 0, 0, 0, 0, -128 };
static const s32 kMoveHi[MOVE_SLOTS] = { 1023, 65535, 32767, 32767, 32767, 511, 511, 511, 511, 127 };

// A Melee entity of fighter kind `kind` in the match (for its shipped attribute block and its scripts), or NULL.
static const Entity *melee_entity_of(const World &w, u32 kind)
{
    for (s32 i = 0; i < w.nentities; i++) {
        u32 k;
        const char *nm;
        if (melee_fighter_info(&w, &w.entities[i], &k, &nm) && k == kind) return &w.entities[i];
    }
    return NULL;
}

// The players a Melee owner (a fighter kind) belongs to, as "P1 P3", for the owner column.
static void melee_players(const FSession *s, u32 kind, char *out, size_t n)
{
    out[0] = 0;
    const World &w = s->sim.world;
    for (s32 i = 0; i < w.nentities; i++) {
        u32 k;
        const char *nm;
        const Entity &e = w.entities[i];
        if (!melee_fighter_info(&w, &e, &k, &nm) || k != kind || e.fighter.port < 0) continue;
        size_t l = strlen(out);
        snprintf(out + l, n - l, "%sP%d", l ? " " : "", (int)e.fighter.port + 1);
    }
}

// The last value the recorder holds for a parameter (what the sim read on its newest read), for a move argument no commit has patched yet.
static bool recorder_last(SmParamId id, f32 *out)
{
    static SmParamRec recs[4096];
    for (u32 i = 0, n = sm_param_recent(recs, SM_ARRAY_COUNT(recs)); i < n; i++)
        if (recs[i].id == id) return *out = recs[i].last, true;
    return false;
}

// recent_range for the Brawl key spaces (brawl_tune.c): the data's value and a slider range around it.
static bool brawl_range(const World &w, u32 key, u32 owner, f32 *lo, f32 *hi, f32 *ship, bool *whole)
{
    f32 l = 0.0F, h = 0.0F;
    if (!brawl_tune_shipped(&w, key, owner, ship, whole, &l, &h)) {
        // a move argument no commit has patched yet (or no fighter of that kind in the match): its last read is the data's value
        if ((key >> SM_PK_SHIFT) != SM_PK_BRAWL_MOVE) return false;
        const u32 ri = brawl_tune_move_recorder_index(key & 0xFFFFFFu);
        if (!recorder_last(sm_param_id(SM_PARAM_GAME_BRAWL, owner, SM_PARAM_T_MOVE, ri), ship)) return false;
    }
    if (*whole) {
        s32 a, b;
        lab_int_range((s32)(*ship < 0 ? *ship - 0.5F : *ship + 0.5F), (s32)(l < -1000.0F ? -1000.0F : l), (s32)(h > 1000.0F ? 1000.0F : h), &a, &b);
        *lo = (f32)a, *hi = (f32)b;
    } else {
        lab_attr_range(*ship, false, lo, hi);
        if (*lo < l) *lo = l;
        if (*hi > h) *hi = h;
    }
    return true;
}

// The editor's range and starting (shipped) value for a picked key. False when there is nothing to edit it against.
static bool recent_range(const FSession *s, u32 key, u32 owner, f32 *lo, f32 *hi, f32 *ship, bool *whole)
{
    const World &w = s->sim.world;
    *whole = false;
    if (key < SM_P_COUNT) {
        *lo = kSmParams[key].min, *hi = kSmParams[key].max, *ship = kSmParams[key].def;
        return true;
    }
    const u32 space = key >> SM_PK_SHIFT, index = key & 0xFFFFFFu;
    if (space == SM_PK_BRAWL_IC_F || space == SM_PK_BRAWL_IC_I || space == SM_PK_BRAWL_MOVE || space == SM_PK_BRAWL_TIME)
        return brawl_range(w, key, owner, lo, hi, ship, whole);
    if (space == SM_PK_SSB64_ATTR || space == SM_PK_SSB64_MOVE) return ssb64_tune_range(&w, key, owner, lo, hi, ship, whole);
    if (space == SM_PK_SM4SH_FP || space == SM_PK_SM4SH_CP || space == SM_PK_SM4SH_MOVE)   // Smash 4: the value the recorder saw the data hold
        return sm4sh_tune_shipped(key, owner, ship) && sm4sh_tune_range(key, *ship, lo, hi, whole);
    if (space >= SM_PK_ULT_FP && space <= SM_PK_ULT_MOVE) return labpanel_ult_range(w, key, owner, lo, hi, ship, whole);   // (Ultimate: labpanel_ult.cpp)
    const Entity *e = melee_entity_of(w, owner);
    if (!e) return false;
    if (space == SM_PK_MELEE_ATTR) {
        for (u32 i = 0, n = melee_attr_tunable_count(); i < n; i++) {
            const char *nm;
            u32 off;
            bool cnt;
            if (!melee_attr_tunable(i, &nm, &off, &cnt) || off != index) continue;
            *ship = melee_attr_read(melee_attr_shipped(&w, e), off, cnt);
            lab_attr_range(*ship, cnt, lo, hi);
            *whole = cnt;
            return true;
        }
        return false;
    }
    if (space == SM_PK_MELEE_MOVE) {   // the command's decoded value: found in the fighter's scripts once per pick
        static u32 s_for_key, s_for_owner;
        static bool s_found;
        static s32 s_base;
        const u32 slot = index & 31u, off = (index >> 5) << 2;
        if (slot >= MOVE_SLOTS) return false;
        if (s_for_key != key || s_for_owner != owner) {
            s_for_key = key, s_for_owner = owner, s_found = false;
            MeleeMoveBox boxes[LAB_MMOVE_BOXES];
            for (u32 a = 0, n = melee_move_count(&w, e); a < n && !s_found; a++)
                for (u32 b = 0, nb = melee_move_boxes(&w, e, a, boxes, LAB_MMOVE_BOXES); b < nb; b++)
                    if (boxes[b].off == off && boxes[b].has[slot]) {
                        s_base = kMoveLo[slot] < 0 ? (s32)(s16)boxes[b].base[slot] : (s32)boxes[b].base[slot];
                        s_found = true;
                        break;
                    }
        }
        if (!s_found) return false;
        s32 l, h;
        lab_int_range(s_base, kMoveLo[slot], kMoveHi[slot], &l, &h);
        *lo = (f32)l, *hi = (f32)h, *ship = (f32)s_base, *whole = true;
        return true;
    }
    return false;
}

// The group table (data/lab/groups_melee.toml), loaded the first time the tab draws.
static LabGroups s_groups;
static int s_groups_state;   // 0 not loaded, 1 loaded, -1 failed (s_groups_err says why)
static char s_groups_err[256];
static LabChart s_chart;

static const LabGroups *lab_groups(void)
{
    if (!s_groups_state) {
        char path[1024];
        snprintf(path, sizeof path, "%s/lab/groups_melee.toml", sm_data_dir());
        s_groups_state = lab_groups_load(&s_groups, path, s_groups_err, sizeof s_groups_err) ? -1 : 1;
        if (s_groups_state < 0) memset(&s_groups, 0, sizeof s_groups);
    }
    return &s_groups;
}

static const float kStaleS = 3.0F;   // a row (or a group) not read (entered) for this long is drawn dimmed

static bool row_matches(const LabChartRow &r, const char *f)
{
    return !f[0] || strstr(r.label, f) || strstr(r.name, f) || strstr(r.sub, f);
}

static void ago(char *out, size_t n, u32 now, u32 tick, bool read)
{
    if (!read) snprintf(out, n, "not yet");
    else snprintf(out, n, "%.1fs", (double)(now - tick) / SM_PARAM_SEC_TICKS);
}

// One parameter row: label | value | default | edit state | last read. Picking it opens the editor under the chart.
static void chart_row(LabCtl *lab, const LabChartRow &r, u32 now, int id)
{
    const bool stale = !r.read || (float)(now - r.last_tick) / SM_PARAM_SEC_TICKS > kStaleS;
    ImGui::TableNextRow();
    ImGui::PushID(id);
    ImGui::TableNextColumn();
    if (stale) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    char text[160];
    if (r.kind == LAB_ROW_OTHER && r.sub[0]) snprintf(text, sizeof text, "%s  (in %s)", r.label, r.sub);
    else snprintf(text, sizeof text, "%s", r.label);
    if (ImGui::Selectable(text, lab->recent_sel == r.id, ImGuiSelectableFlags_SpanAllColumns))
        lab->recent_sel = r.id, memset(&lab->recent_slider, 0, sizeof lab->recent_slider);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s%s%s\nid %016llx%s%s", r.name, r.sub[0] ? "\n" : "", r.sub, (unsigned long long)r.id,
                          r.editable ? "" : "\nread-only: lab mode has no commit path for it yet", r.read ? "" : "\nnot read yet this match");
    ImGui::TableNextColumn();
    ImGui::Text("%.4g", (double)r.value);
    ImGui::TableNextColumn();
    if (r.shipped == r.shipped) ImGui::Text("%.4g", (double)r.shipped);   // (NaN: unknown)
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(!r.editable ? "read-only" : r.by[0] ? r.by : "");
    ImGui::TableNextColumn();
    char a[24];
    ago(a, sizeof a, now, r.last_tick, r.read);
    ImGui::TextUnformatted(a);
    if (stale) ImGui::PopStyleColor();
    ImGui::PopID();
}

// A group's rows: its fields, its hitbox arguments under one node per subaction ("AttackS4S hitboxes, damage 15 15 12"), then the
// shared physics its includes brought.
static void chart_group_rows(LabCtl *lab, const LabChart &c, const LabChartGroup &gr, const char *filter)
{
    for (u32 i = 0; i < gr.nrows;) {
        const LabChartRow &r = c.rows[gr.row0 + i];
        if (r.kind != LAB_ROW_HITBOX) {
            if (row_matches(r, filter)) chart_row(lab, r, c.now, (int)(gr.row0 + i));
            i++;
            continue;
        }
        u32 j = i, shown = 0;
        char dmg[64] = "";
        bool hot = false;
        for (; j < gr.nrows && c.rows[gr.row0 + j].kind == LAB_ROW_HITBOX && !strcmp(c.rows[gr.row0 + j].sub, r.sub); j++) {
            const LabChartRow &h = c.rows[gr.row0 + j];
            shown += row_matches(h, filter);
            hot |= h.read && (float)(c.now - h.last_tick) / SM_PARAM_SEC_TICKS <= kStaleS;
            if (strstr(h.label, " damage")) {
                size_t l = strlen(dmg);
                if (l < sizeof dmg - 8) snprintf(dmg + l, sizeof dmg - l, " %.0f", (double)h.value);
            }
        }
        if (shown) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            char node[128];
            snprintf(node, sizeof node, "%s hitboxes%s%s###hb%u", r.sub, dmg[0] ? ", damage" : "", dmg, (unsigned)(gr.row0 + i));
            if (!hot) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            const bool open = ImGui::TreeNodeEx(node, ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_DefaultOpen);
            if (!hot) ImGui::PopStyleColor();
            if (open) {
                for (u32 k = i; k < j; k++)
                    if (row_matches(c.rows[gr.row0 + k], filter)) chart_row(lab, c.rows[gr.row0 + k], c.now, (int)(gr.row0 + k));
                ImGui::TreePop();
            }
        }
        i = j;
    }
}

static void chart_view(LabCtl *lab, const FSession *s, float height)
{
    const World &w = s->sim.world;
    const LabGroups *g = lab_groups();
    lab_chart_build(&s_chart, g, &w, s->sim.pack);
    const LabChart &c = s_chart;
    if (s_groups_state < 0) ImGui::TextColored(ImVec4(1.0F, 0.6F, 0.4F, 1.0F), "No action groups (%s): every read is under Other.", s_groups_err);
    if (!c.ngroups) {
        ImGui::TextWrapped("Nothing yet. A Melee fighter's moves list their parameters here as they start (Fox has every move "
                           "grouped; other fighters' specials land under Other). Brawl's reads and the engine's own constants are "
                           "listed under \"Shared / no player\"; SSB64, Smash 4 and Ultimate fighters note nothing yet.");
        return;
    }
    if (!ImGui::BeginTable("chart", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit,
                           ImVec2(0, height)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("parameter", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("value");
    ImGui::TableSetupColumn("default");
    ImGui::TableSetupColumn("edit");
    ImGui::TableSetupColumn("last read");
    ImGui::TableHeadersRow();
    const char *filter = lab->recent_filter;
    u32 i = 0;
    while (i < c.ngroups) {
        const u32 p = c.groups[i].player;
        u32 end = i;
        while (end < c.ngroups && c.groups[end].player == p) end++;
        if (lab->recent_player && (u32)lab->recent_player != p + 1) {
            i = end;
            continue;
        }
        char head[96];
        if (p < SM_PARAM_PLAYERS) snprintf(head, sizeof head, "P%u  %s###player%u", (unsigned)p + 1, c.groups[i].fighter, (unsigned)p);
        else snprintf(head, sizeof head, "Shared / no player###shared");
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        ImGui::TableNextColumn();
        const bool popen = ImGui::TreeNodeEx(head, ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_DefaultOpen);
        // follow the newest move: when a player's newest group changes, it opens and the previous newest closes (the rest stay as
        // the user left them)
        u32 lead = i;   // the newest group that is not an idle state's
        while (lead < end && c.groups[lead].def >= 0 && g->g[c.groups[lead].def].quiet) lead++;
        if (lead >= end || c.groups[lead].def < 0) lead = i;
        const s32 newest = c.groups[lead].def >= 0 ? c.groups[lead].def + 1 : 0, was_newest = p < SM_PARAM_PLAYERS ? lab->recent_newest[p] : 0;
        const bool newest_changed = p < SM_PARAM_PLAYERS && newest != was_newest;
        if (p < SM_PARAM_PLAYERS) lab->recent_newest[p] = newest;
        if (popen) {
            for (u32 k = i; k < end; k++) {
                const LabChartGroup &gr = c.groups[k];
                if (p >= SM_PARAM_PLAYERS) {   // the shared section: its rows directly
                    chart_group_rows(lab, c, gr, filter);
                    continue;
                }
                u32 match = 0;
                for (u32 r = 0; r < gr.nrows; r++) match += row_matches(c.rows[gr.row0 + r], filter);
                if (filter[0] && !match && !strstr(gr.title, filter)) continue;
                const bool stale = (float)(c.now - gr.last_tick) / SM_PARAM_SEC_TICKS > kStaleS;
                char a[24], node[160];
                ago(a, sizeof a, c.now, gr.last_tick, true);
                char times[16] = "";
                if (gr.count > 1) snprintf(times, sizeof times, " x%u", (unsigned)gr.count);
                if (gr.def >= 0) snprintf(node, sizeof node, "%s   %s%s###g%u_%d", gr.title, gr.via, times, (unsigned)p, (int)gr.def);
                else snprintf(node, sizeof node, "%s   %u read outside the groups above###g%u_other", gr.title, (unsigned)gr.nrows, (unsigned)p);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (stale) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                if (lab->recent_expand_all) ImGui::SetNextItemOpen(true);
                else if (gr.def >= 0 && newest_changed && k == lead) ImGui::SetNextItemOpen(true);             // the move just started
                else if (gr.def >= 0 && newest_changed && gr.def + 1 == was_newest) ImGui::SetNextItemOpen(false); // the one before it
                else ImGui::SetNextItemOpen(k == lead || gr.def < 0, ImGuiCond_Once);   // (Other: open at first, it is what the groups missed)
                const bool open = ImGui::TreeNodeEx(node, ImGuiTreeNodeFlags_SpanAllColumns);
                if (stale) ImGui::PopStyleColor();
                if (gr.def >= 0 && ImGui::IsItemHovered())
                    ImGui::SetTooltip("entered %u time(s), last as %s, %s ago%s%s", (unsigned)gr.count, gr.via, a, g->g[gr.def].ref[0] ? "\ndecomp: " : "",
                                      g->g[gr.def].ref);
                ImGui::TableSetColumnIndex(4);   // (the group's own "last": when its move last started, or its newest read)
                if (stale) ImGui::TextDisabled("%s", a);
                else ImGui::TextUnformatted(a);
                if (open) {
                    chart_group_rows(lab, c, gr, filter);
                    ImGui::TreePop();
                }
            }
            ImGui::TreePop();
        }
        i = end;
    }
    ImGui::EndTable();
}

// The flat list: every parameter read this match, newest first (the chart's rows without the groups).
static void flat_view(LabCtl *lab, const FSession *s, float height)
{
    const World &w = s->sim.world;
    static SmParamRec rec[LAB_RECENT_MAX];
    const u32 now = (u32)w.tick;
    const u32 n = sm_param_recent(rec, LAB_RECENT_MAX);
    if (!ImGui::BeginTable("recent", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit,
                           ImVec2(0, height)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("parameter", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("owner");
    ImGui::TableSetupColumn("value");
    ImGui::TableSetupColumn("set by");
    ImGui::TableSetupColumn("last read");
    ImGui::TableSetupColumn("ticks");
    ImGui::TableHeadersRow();
    for (u32 i = 0; i < n; i++) {
        const SmParamRec &r = rec[i];
        if (lab->recent_player && (!r.ctx || sm_param_ctx_player(r.ctx) + 1 != (u32)lab->recent_player)) continue;
        char nm[96], ow[48], players[24] = "";
        u32 key, cown;
        const bool editable = lab_recent_describe(r.id, nm, sizeof nm, ow, sizeof ow, &key, &cown);
        const char *label = r.label ? sm_param_label_text(r.label) : NULL;
        if (lab->recent_filter[0] && !strstr(nm, lab->recent_filter) && !(label && strstr(label, lab->recent_filter)) && !strstr(ow, lab->recent_filter))
            continue;
        if (sm_param_game(r.id) == SM_PARAM_GAME_MELEE) melee_players(s, sm_param_owner(r.id), players, sizeof players);
        const char *by = "";
        f32 v;
        if (editable && sm_param_committed(&w.params, key, cown, &v)) by = "edit";
        else if (editable && s->sim.pack && sm_pack_find(s->sim.pack, key, cown, &v)) by = "pack";
        const bool stale = (float)(now - r.last_tick) / SM_PARAM_SEC_TICKS > kStaleS;
        ImGui::TableNextRow();
        ImGui::PushID((int)i);
        ImGui::TableNextColumn();
        char row[160];
        snprintf(row, sizeof row, "%s%s%s", nm, label ? "  " : "", label ? label : "");
        if (!editable || stale) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (ImGui::Selectable(row, lab->recent_sel == r.id, ImGuiSelectableFlags_SpanAllColumns))
            lab->recent_sel = r.id, memset(&lab->recent_slider, 0, sizeof lab->recent_slider);
        if (!editable || stale) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s%s\nid %016llx, %u reads since the list was cleared", nm, editable ? "" : "\n(not editable yet: no commit path for it)",
                              (unsigned long long)r.id, (unsigned)r.count);
        ImGui::TableNextColumn();
        ImGui::Text("%s%s%s", ow, players[0] ? " " : "", players);
        ImGui::TableNextColumn();
        ImGui::Text("%.4g", (double)r.last);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(by);
        ImGui::TableNextColumn();
        ImGui::Text("%.1fs", (double)(now - r.last_tick) / SM_PARAM_SEC_TICKS);
        ImGui::TableNextColumn();
        ImGui::Text("%u", (unsigned)r.ticks);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

static void recent_tab(LabCtl *lab, const FSession *s)
{
    const World &w = s->sim.world;
    if (s->st.phase != SESSION_MATCH) {
        ImGui::TextDisabled("Start a match: each move's parameters are listed here as the move starts.");
        return;
    }
    // the toolbar: player, text filter, grouped / flat, clear, the developer's log
    char pl[48] = "all players";
    if (lab->recent_player) {
        snprintf(pl, sizeof pl, "P%d", (int)lab->recent_player);
        for (s32 i = 0; i < w.nentities; i++) {
            u32 k;
            const char *nm;
            if (w.entities[i].fighter.port + 1 == lab->recent_player &&
                (melee_fighter_info(&w, &w.entities[i], &k, &nm) || brawl_tune_fighter(&w, &w.entities[i], &k, &nm)))
                snprintf(pl, sizeof pl, "P%d %s", (int)lab->recent_player, nm);
        }
    }
    ImGui::SetNextItemWidth(110);
    if (ImGui::BeginCombo("##player", pl)) {
        if (ImGui::Selectable("all players", lab->recent_player == 0)) lab->recent_player = 0;
        for (s32 i = 0; i < w.nentities; i++) {
            const Entity &e = w.entities[i];
            if (e.kind != SM_KIND_FIGHTER || e.fighter.port < 0 || e.fighter.port >= SM_PARAM_PLAYERS) continue;
            u32 k;
            const char *nm = "";
            if (!melee_fighter_info(&w, &e, &k, &nm)) brawl_tune_fighter(&w, &e, &k, &nm);
            char t[48];
            snprintf(t, sizeof t, "P%d %s", (int)e.fighter.port + 1, nm);
            if (ImGui::Selectable(t, lab->recent_player == e.fighter.port + 1)) lab->recent_player = e.fighter.port + 1;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 250);
    ImGui::InputTextWithHint("##rf", "filter (jump, damage, gravity...)", lab->recent_filter, sizeof lab->recent_filter);
    ImGui::SameLine();
    ImGui::Checkbox("flat", &lab->recent_flat);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("every parameter read this match in one list, newest first");
    ImGui::SameLine();
    ImGui::Checkbox("all", &lab->recent_expand_all);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("every group open (else the newest move's group opens as it starts)");
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) sm_param_clear(), lab->recent_sel = 0, lab->recent_note[0] = 0;
    ImGui::SameLine();
    if (ImGui::SmallButton("Log")) {
        const char *dir = applog_dir();
        if (!dir || !dir[0]) snprintf(lab->recent_note, sizeof lab->recent_note, "No log folder: start the app with --log-dir to write the log.");
        else {
            char path[1024];
            snprintf(path, sizeof path, "%s/lab_ungrouped_%u.tsv", dir, (unsigned)w.tick);
            FILE *f = fopen(path, "w");
            const u32 lines = f ? labchart_write_log(f, &s_chart, lab_groups(), &w) : 0;
            if (f) fclose(f);
            if (f) snprintf(lab->recent_note, sizeof lab->recent_note, "%u ungrouped read(s) written to %s", (unsigned)lines, path);
            else snprintf(lab->recent_note, sizeof lab->recent_note, "Could not write %s", path);
        }
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("write, per fighter and action, what was read that its group does not list (a file to extend data/lab/groups_melee.toml from)");
    if (lab->recent_note[0]) ImGui::TextDisabled("%s", lab->recent_note);

    const float editor_h = lab->recent_sel ? ImGui::GetFrameHeightWithSpacing() * 3.6F : 0.0F;
    if (lab->recent_flat) flat_view(lab, s, -editor_h);
    else chart_view(lab, s, -editor_h);
    if (!lab->recent_sel) return;
    // the editor for the picked row (it stays while the row scrolls out of the window)
    char nm[96], ow[48];
    u32 key, cown;
    const bool editable = lab_recent_describe(lab->recent_sel, nm, sizeof nm, ow, sizeof ow, &key, &cown);
    ImGui::SeparatorText(nm);
    f32 lo, hi, ship;
    bool whole;
    if (!editable || !recent_range(s, key, cown, &lo, &hi, &ship, &whole)) {
        ImGui::TextDisabled("%s", editable ? "Its fighter is not in this match." : "Read by the sim, but lab mode has no commit path for it yet.");
        if (ImGui::SmallButton("close")) lab->recent_sel = 0;
        return;
    }
    f32 cur = ship, v;
    if (sm_param_committed(&w.params, key, cown, &v)) cur = v;
    else if (s->sim.pack && sm_pack_find(s->sim.pack, key, cown, &v)) cur = v;
    LabSlider &sl = lab->recent_slider;
    if (!sl.was_active) lab->recent_edit = cur;
    ImGui::BeginDisabled(!lab->can_edit);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45F);
    if (whole) {
        int iv = (int)(lab->recent_edit + (lab->recent_edit < 0 ? -0.5F : 0.5F));
        ImGui::SliderInt("##rv", &iv, (int)lo, (int)hi);
        lab->recent_edit = (float)iv;
    } else {
        ImGui::SliderFloat("##rv", &lab->recent_edit, lo, hi, "%.4g");
    }
    const bool active = ImGui::IsItemActive();
    const bool typing = active && ImGui::GetIO().WantTextInput;   // (ctrl+click types a value: it commits when the entry ends)
    if (lab_slider_step(&sl, active, typing, lab->recent_edit, ImGui::GetIO().MousePos.x, ImGui::GetTime())) lab_push(lab, key, cown, lab->recent_edit);
    ImGui::SameLine();
    ImGui::BeginDisabled(cur == ship);
    if (ImGui::SmallButton("reset")) lab_push(lab, key, cown, ship), lab->recent_edit = ship;
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("close")) lab->recent_sel = 0;
    ImGui::TextDisabled("%s%sshipped %.6g, now %.6g. Ctrl+click the slider to type a value.", ow, ow[0] ? ": " : "", (double)ship, (double)cur);
}

static const char *pack_label(const PackLib *lib, u64 hash, char *buf, size_t n)
{
    if (!hash) return "the engine's own values";
    const PackEntry *e = packlib_find_hash(lib, hash);
    if (e) return e->name;
    snprintf(buf, n, "a pack (%016llx), not in your list", (unsigned long long)hash);
    return buf;
}

// The Brawl attribute browser: a Brawl fighter in this match, then its tunable IC-Basic constants (attributes by the data's field names,
// its specials' constants by their IC numbers) as sliders around the shipped value; a commit is keyed by the IC number and the fighter's
// kind (brawl_tune.c). The common parameters and every hitbox argument are reached from the Recent tab once read.
static void brawl_tab(LabCtl *lab, const FSession *s)
{
    const World &w = s->sim.world;
    const bool in_match = s->st.phase == SESSION_MATCH;
    struct Who { const Entity *e; u32 kind; const char *name; } who[SESSION_MAX_PLAYERS * 2];
    int nwho = 0;
    for (s32 i = 0; in_match && i < w.nentities && nwho < (int)SM_ARRAY_COUNT(who); i++) {
        u32 kind;
        const char *name;
        if (!brawl_tune_fighter(&w, &w.entities[i], &kind, &name)) continue;
        bool seen = false;
        for (int k = 0; k < nwho; k++) seen |= who[k].kind == kind;
        if (!seen) who[nwho++] = { &w.entities[i], kind, name };
    }
    if (!nwho) {
        ImGui::TextDisabled("%s", in_match ? "No Brawl fighter in this match." : "Start a match with a Brawl fighter to tune its attributes.");
        return;
    }
    enum { ROWS = 400 };
    static int s_sel = -1;
    static char s_filter[48];
    static LabSlider s_sl[ROWS];
    static float s_edit[ROWS];
    static BrawlTuneRow rows[ROWS];
    int cur = 0;
    for (int k = 0; k < nwho; k++)
        if ((s32)who[k].kind == s_sel) cur = k;
    if ((s32)who[cur].kind != s_sel) s_sel = (s32)who[cur].kind, memset(s_sl, 0, sizeof s_sl);
    ImGui::SetNextItemWidth(160);
    if (ImGui::BeginCombo("fighter", who[cur].name)) {
        for (int k = 0; k < nwho; k++)
            if (ImGui::Selectable(who[k].name, k == cur)) s_sel = (s32)who[k].kind, memset(s_sl, 0, sizeof s_sl);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##bf", "filter", s_filter, sizeof s_filter);
    if (!lab->can_edit) ImGui::TextDisabled("Spectating: you can look, not change.");
    else ImGui::TextDisabled("Sliders run from 0 to three times the shipped value. Edits last for this match; Save as a pack keeps them.");
    const u32 kind = who[cur].kind;
    const u32 n = brawl_tune_rows(&w, who[cur].e, rows, ROWS);
    ImGui::BeginChild("bfields", ImVec2(0, 0), ImGuiChildFlags_Borders);
    for (u32 i = 0; i < n; i++) {
        const BrawlTuneRow &r = rows[i];
        if (s_filter[0] && !strstr(r.name, s_filter) && !strstr(r.label, s_filter)) continue;
        float lo, hi;
        if (r.is_int) {
            s32 a, b;
            lab_int_range((s32)r.shipped, r.shipped < 0.0F ? -100000 : 0, 100000, &a, &b);
            lo = (float)a, hi = (float)b;
        } else {
            lab_attr_range(r.shipped, false, &lo, &hi);
        }
        ImGui::PushID((int)i);
        LabSlider &sl = s_sl[i];
        if (!sl.was_active) s_edit[i] = r.now;
        ImGui::BeginDisabled(!lab->can_edit);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4F);
        if (r.is_int) {
            int v = (int)(s_edit[i] + (s_edit[i] < 0 ? -0.5F : 0.5F));
            ImGui::SliderInt("##v", &v, (int)lo, (int)hi);
            s_edit[i] = (float)v;
        } else {
            ImGui::SliderFloat("##v", &s_edit[i], lo, hi, "%.4g");
        }
        const bool active = ImGui::IsItemActive();
        const bool typing = active && ImGui::GetIO().WantTextInput;
        if (lab_slider_step(&sl, active, typing, s_edit[i], ImGui::GetIO().MousePos.x, ImGui::GetTime())) lab_push(lab, r.key, kind, s_edit[i]);
        ImGui::SameLine();
        ImGui::BeginDisabled(r.now == r.shipped);
        if (ImGui::SmallButton("reset")) lab_push(lab, r.key, kind, r.shipped), s_edit[i] = r.shipped;
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("%s%s", r.name, r.now != r.shipped ? "  *" : "");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nshipped %.6g, now %.6g", r.label, (double)r.shipped, (double)r.now);
        ImGui::PopID();
    }
    ImGui::EndChild();
}

static void packs_tab(LabCtl *lab, const FSession *s)
{
    PackStore *ps = lab->packs;
    if (!ps) {
        ImGui::TextDisabled("This machine has no pack folders.");
        return;
    }
    const PackLib *lib = packstore_lib(ps);
    const u64 cur = s->st.phase == SESSION_MATCH ? s->st.desc.pack : fsession_room_pack(s);
    char tmp[96];
    ImGui::Text("This match plays: %s", pack_label(lib, cur, tmp, sizeof tmp));
    ImGui::Text("Your next game: %s", pack_label(lib, lab->next_pack, tmp, sizeof tmp));
    ImGui::TextDisabled(lab->in_room ? "In a room the pack is the host's: the host's pick applies to the room's next match (while it is at the character select) and everyone receives it. Your pick is also the game or room you start next."
                                     : "A pack chosen here is used by the next game you start, or the room you host.");
    if (ImGui::BeginTable("packs", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable, ImVec2(0, 190))) {
        ImGui::TableSetupColumn("pack", ImGuiTableColumnFlags_WidthStretch, 3.0F);
        ImGui::TableSetupColumn("game");
        ImGui::TableSetupColumn("entries");
        ImGui::TableSetupColumn("from");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (u32 i = 0; i <= lib->n; i++) {   // row 0: none
            const PackEntry *e = i ? &lib->e[i - 1] : NULL;
            ImGui::TableNextRow();
            ImGui::PushID((int)i);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e ? e->name : "none");
            if (e && e->description[0] && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", e->description);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e ? e->game : "");
            ImGui::TableNextColumn();
            if (e) ImGui::Text("%u", (unsigned)e->n);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(!e ? "" : e->shipped ? "shipped" : e->cached ? "received" : "yours");
            ImGui::TableNextColumn();
            const u64 h = e ? e->hash : 0;
            ImGui::BeginDisabled(lab->next_pack == h);
            if (ImGui::SmallButton(lab->next_pack == h ? "next" : "use next")) lab->next_pack = h, lab->next_pack_set = true;
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::SeparatorText("Save this match's edits");
    const ParamState &ps_edits = s->sim.world.params;
    ImGui::TextDisabled("%u edit(s) in this match, over %s. Saved as a new pack in your packs folder.", (unsigned)ps_edits.n, pack_label(lib, cur, tmp, sizeof tmp));
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6F);
    ImGui::InputTextWithHint("##savename", "name", lab->save_name, sizeof lab->save_name);
    ImGui::SameLine();
    const bool can_save = s->st.phase == SESSION_MATCH && lab->save_name[0] && (ps_edits.n || cur);
    ImGui::BeginDisabled(!can_save);
    if (ImGui::Button("Save as a pack")) {
        const SmPack *base = cur ? packstore_get(ps, cur) : NULL;
        u64 saved = 0;
        if (lab_save_pack(ps, base, &ps_edits, lab->save_name, lab->save_note, sizeof lab->save_note, &saved)) lab->next_pack = saved, lab->next_pack_set = true;
    }
    ImGui::EndDisabled();
    if (lab->save_note[0]) ImGui::TextWrapped("%s", lab->save_note);
}

static void pending_tab(LabCtl *lab, const FSession *s)
{
    const ParamState &ps = s->sim.world.params;
    ImGui::Text("%u of %d edits in this match%s", (unsigned)ps.n, (int)SM_PARAM_COMMIT_CAP, lab->nq ? "  (sending...)" : "");
    if (ImGui::BeginTable("pending", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("parameter", ImGuiTableColumnFlags_WidthStretch, 3.0F);
        ImGui::TableSetupColumn("owner");
        ImGui::TableSetupColumn("value");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (u32 i = 0; i < ps.n; i++) {
            const ParamCommit &c = ps.e[i];
            char nm[96], ow[48];
            key_label(c.sym, nm, sizeof nm);
            owner_label(c.sym, c.owner, ow, sizeof ow);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(nm);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(ow);
            ImGui::TableNextColumn();
            ImGui::Text("%.4g", (double)c.value);
            ImGui::TableNextColumn();
            if (c.sym < SM_P_COUNT) {   // a registry value goes back to its default; a game's own key has no known default here
                ImGui::PushID((int)i);
                ImGui::BeginDisabled(!lab->can_edit);
                if (ImGui::SmallButton("revert")) lab_push(lab, c.sym, c.owner, kSmParams[c.sym].def);
                ImGui::EndDisabled();
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
}

// The recorder (sm_param.h) runs while the panel is up in a match, and its contents belong to one match: a new match (or a world
// tick that went back: a loaded state) starts it empty. Presentation only: the sim never reads it.
static void recorder_frame(LabCtl *lab, const FSession *s)
{
    const bool on = lab->show && s && s->st.phase == SESSION_MATCH;
    if (on) {
        const u64 match = (u64)s->st.phase_tick << 1 | 1;
        const u32 t = (u32)s->sim.world.tick;
        if ((lab->recent_match && match != lab->recent_match) || t < lab->recent_tick) sm_param_clear(), lab->recent_sel = 0;
        lab->recent_match = match;
        lab->recent_tick = t;
    }
    if (on != sm_param_on) sm_param_enable(on);
}

static char s_want_tab[24];

void labpanel_select_tab(const char *name) { snprintf(s_want_tab, sizeof s_want_tab, "%s", name ? name : ""); }

// Whether the tab titled `title` is the one asked for (labpanel_select_tab): it is selected once, then the user's clicks rule.
static ImGuiTabItemFlags want(const char *title)
{
    if (!s_want_tab[0] || strncasecmp(title, s_want_tab, strlen(s_want_tab))) return 0;
    s_want_tab[0] = 0;
    return ImGuiTabItemFlags_SetSelected;
}

void labpanel_frame(LabCtl *lab, const FSession *s)
{
    recorder_frame(lab, s);
    if (!lab->show) return;
    // on the right edge: the pause menu holds the left side (PAUSE-CAM, 2026-12-20); the pivot keeps the window's right side there
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 10.0F, 40.0F), ImGuiCond_FirstUseEver, ImVec2(1.0F, 0.0F));
    ImGui::SetNextWindowSize(ImVec2(480, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.92F);
    if (ImGui::Begin("Lab mode", &lab->show)) {
        if (!s) {
            ImGui::TextDisabled("No session: start a game to tune it.");
        } else if (ImGui::BeginTabBar("labtabs")) {
            if (ImGui::BeginTabItem("Recent", NULL, want("Recent"))) {
                recent_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Parameters", NULL, want("Parameters"))) {
                params_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Pending changes", NULL, want("Pending changes"))) {
                pending_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Melee fighters", NULL, want("Melee fighters"))) {
                melee_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Melee moves", NULL, want("Melee moves"))) {
                moves_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Brawl fighters", NULL, want("Brawl fighters"))) {
                brawl_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("SSB64 fighters", NULL, want("SSB64 fighters"))) {
                ssb64_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("SSB64 moves", NULL, want("SSB64 moves"))) {
                ssb64_moves_tab(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Ultimate fighters", NULL, want("Ultimate fighters"))) {
                labpanel_ult_fighters(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Ultimate moves", NULL, want("Ultimate moves"))) {
                labpanel_ult_moves(lab, s);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Packs", NULL, want("Packs"))) {
                packs_tab(lab, s);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

#else // !SM_IMGUI

void labpanel_frame(LabCtl *, const FSession *) {}

#endif
