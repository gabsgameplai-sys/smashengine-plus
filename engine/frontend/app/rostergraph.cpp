// rostergraph.cpp — the Roster graph (rostergraph.h): drawing and dragging the roster order's points in Dear ImGui.
#include "rostergraph.h"

#if defined(SM_IMGUI) || defined(CSSMOCK_IMGUI)
#include <stdio.h>

#include "imgui.h"

static float step01(float v)   // 0..100 at the file's step of 0.1
{
    v = v < 0.0F ? 0.0F : v > 100.0F ? 100.0F : v;
    return (float)(int)(v * 10.0F + 0.5F) / 10.0F;
}

int roster_graph_draw(RosterGraph *g, float w, float h)
{
    int out = 0;
    ImGui::TextDisabled("x: popular as a video game (left: more)   y: Nintendo relevance (above the line: the Nintendo block; higher: "
                        "nearer its band's top)");
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (w > 0.0F) avail.x = w;
    if (h > 0.0F) avail.y = h;
    if (avail.x < 200) avail.x = 200;
    if (avail.y < 150) avail.y = 150;
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1 = ImVec2(p0.x + avail.x, p0.y + avail.y);
    ImGui::InvisibleButton("roster graph", avail);
    const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float pad = 14.0F, gx0 = p0.x + pad, gy0 = p0.y + pad, gw = avail.x - 2 * pad, gh = avail.y - 2 * pad;
    auto to_px = [&](float x, float y) { return ImVec2(gx0 + (1.0F - x / 100.0F) * gw, gy0 + (1.0F - y / 100.0F) * gh); };
    dl->AddRectFilled(p0, p1, IM_COL32(18, 20, 28, 255));
    for (int t = 0; t <= 100; t += 25) {   // the grid, and the Nintendo line at y = 50
        const ImVec2 a = to_px((float)t, 0), b = to_px((float)t, 100), c = to_px(0, (float)t), d = to_px(100, (float)t);
        dl->AddLine(a, b, IM_COL32(60, 64, 80, 255));
        dl->AddLine(c, d, t == 50 ? IM_COL32(230, 180, 90, 255) : IM_COL32(60, 64, 80, 255), t == 50 ? 2.0F : 1.0F);
    }
    dl->AddText(ImVec2(gx0 + 4, to_px(0, 50).y - 16), IM_COL32(230, 180, 90, 255), "Nintendo block");
    dl->AddText(ImVec2(gx0 + 4, to_px(0, 50).y + 2), IM_COL32(120, 170, 230, 255), "guests");
    // pick: the nearest point under the mouse, then follow the mouse while held
    const ImVec2 m = ImGui::GetIO().MousePos;
    int near_k = -1;
    float near_d = 10.0F * 10.0F;
    for (int k = 0; k < g->n; k++) {
        const ImVec2 q = to_px(g->x[k], g->y[k]);
        const float d = (q.x - m.x) * (q.x - m.x) + (q.y - m.y) * (q.y - m.y);
        if (d < near_d) near_d = d, near_k = k;
    }
    if (ImGui::IsItemActivated() && near_k >= 0) g->drag = near_k, g->sel = near_k, out |= ROSTER_GRAPH_BEGAN;
    if (!held && g->drag >= 0) g->drag = -1, out |= ROSTER_GRAPH_ENDED;
    if (g->drag >= 0 && g->drag < g->n) {
        const float x = step01((1.0F - (m.x - gx0) / gw) * 100.0F), y = step01((1.0F - (m.y - gy0) / gh) * 100.0F);
        if (x != g->x[g->drag] || y != g->y[g->drag]) g->x[g->drag] = x, g->y[g->drag] = y, out |= ROSTER_GRAPH_MOVED;
    }
    for (int pass = 0; pass < 2; pass++)   // the others, then the selected and hovered on top
        for (int k = 0; k < g->n; k++) {
            const bool hi = k == g->sel || k == near_k || k == g->drag;
            if ((pass == 1) != hi) continue;
            const ImVec2 q = to_px(g->x[k], g->y[k]);
            const ImU32 col = g->y[k] >= 50.0F ? IM_COL32(240, 150, 90, 255) : IM_COL32(110, 170, 240, 255);
            dl->AddCircleFilled(q, hi ? 6.0F : 4.0F, col);
            if (hi) dl->AddCircle(q, 9.0F, IM_COL32(255, 255, 255, 220), 0, 1.5F);
            char label[64];
            if (g->nf) snprintf(label, sizeof label, "%s (%d)", g->name[k], g->nf[k]);
            else snprintf(label, sizeof label, "%s", g->name[k]);
            dl->AddText(ImVec2(q.x + 7, q.y - 7), hi ? IM_COL32(255, 255, 255, 255) : IM_COL32(200, 205, 220, 150), label);
        }
    if (hovered && near_k >= 0 && g->drag < 0)
        ImGui::SetTooltip("%s: x %.1f, y %.1f%s\ndrag to move; click to select", g->name[near_k], (double)g->x[near_k], (double)g->y[near_k],
                          g->y[near_k] >= 50.0F ? " (Nintendo block)" : " (guests)");
    return out;
}

int roster_list_drag_target(int i, int n)
{
    if (!ImGui::IsItemActive() || ImGui::IsItemHovered()) return -1;
    const int j = i + (ImGui::GetMouseDragDelta(0).y < 0.0F ? -1 : 1);
    if (j < 0 || j >= n) return -1;
    ImGui::ResetMouseDragDelta();
    return j;
}

#endif
