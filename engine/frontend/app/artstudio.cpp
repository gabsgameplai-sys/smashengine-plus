// artstudio.cpp — the art studio (studio.h; import/artfaces.h): where the face is in each Ultimate fighter's official render (chara_3),
// with an offset and a zoom, for the Launch Day poster select, in the app's Dear ImGui frame, in the pose studio's manner.
//   left    the Ultimate fighters (F: a face is set; c: a costume's own table);
//   centre  the selected fighter's render, big, with its face (green cross), and the window each preview cell shows of it (outlines):
//           click or drag to set the face, the wheel zooms, shift-drag moves the art (the offset);
//   right   the face, zoom, offset and the global target (where the face sits in a cell), "this costume only", reset, and under them
//           the render in the poster's cell and the player's box, plain (centred cover, as before) beside what the faces file makes.
// The cells are drawn with artface_window / artface_fit, the renderer's own (app/models.c image_hook). Edits go to the app's table
// (the poster select follows live) and to data/themes/launch_day/faces.toml on a save. Keys: ctrl+S save, ctrl+Z / ctrl+shift+Z (ctrl+Y)
// undo and redo, up / down the fighters, [ / ] the costumes. Presentation tooling: nothing here reaches the session, the sim or netplay.
extern "C" {
#include "artfaces.h"
#include "csslattice.h"
#include "fsession.h"
#include "manifest.h"
#include "mesh.h"
#include "models.h"
#include "studio.h"
#include "ui_render.h"
#include "uidl.h"
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"

namespace {

#define MAX_UNDO 64

ImTextureID tex_id(uintptr_t gl) { return (ImTextureID)(gl ? gl : mesh_blank_native()); }

struct AFighter {
    char id[48], label[32];
    s32 kind, ncost;
};

struct AS {
    bool open;
    ArtStudioEnv env;
    std::vector<AFighter> fs;
    s32 cur, costume;
    char filter[48];
    bool scope_costume;
    std::vector<ArtFaces *> undo;
    s32 ucur;
    std::string saved;   // the file as last saved
    char status[200];
    bool want_scroll;
    u32 iw, ih;          // the current render's size
    ArtStudioArgs args;
    bool args_done;
    bool dragging, moving;
    bool full;                   // the select screen preview over the window (F)
    // the poster select as the Launch Day theme draws it (css_step's draw list into a target), P1 on the fighter
    MenuState pm;
    bool pm_ready;
    UiDrawList *pdl;
    MeshTarget *pt;
    u32 seed;
    // the mask: painting it on the render, its overlay, its strokes' undo
    bool mask_mode;
    f32 brush;                   // radius in mask cells
    bool stroke;
    std::vector<u8> before;      // the mask as the stroke began
    struct MU { std::string id; std::vector<u8> before, after; };
    std::vector<MU> mundo;
    s32 mcur;
    MeshImage *mimg;             // the overlay (rebuilt when the mask changed)
    u32 mimg_gen;
    std::string mimg_id;
    u32 mgen, msaved_gen;        // edits made / as last saved
};
AS S;

ArtFaces *F() { return S.env.faces; }
ArtMasks *M() { return S.env.masks; }

const AFighter *cur_f() { return S.cur >= 0 && S.cur < (s32)S.fs.size() ? &S.fs[(size_t)S.cur] : NULL; }

void build_fighters()
{
    S.fs.clear();
    const SessionContent *c = S.env.content;
    if (!c || !c->manifest) return;
    for (s32 r = 0; r < c->nroster; r++) {
        const SessionFighter *f = &c->roster[r];
        if (f->game != MGAME_ULTIMATE || f->kind < 0 || f->fighter < 0 || f->fighter >= c->manifest->count) continue;
        AFighter a;
        memset(&a, 0, sizeof a);
        snprintf(a.id, sizeof a.id, "%s", c->manifest->f[f->fighter].id);
        snprintf(a.label, sizeof a.label, "%s", f->label);
        a.kind = f->kind, a.ncost = 8;
        bool dup = false;
        for (const AFighter &o : S.fs) dup |= !strcmp(o.id, a.id);
        if (!dup) S.fs.push_back(a);
    }
}

bool shown(const AFighter &f) { return !S.filter[0] || strcasestr(f.label, S.filter) || strcasestr(f.id, S.filter); }

u32 img_id(const AFighter &f, s32 cost) { return UI_IMG_ULT_RENDER(f.kind, cost < 0 ? 0 : cost > 7 ? 7 : cost); }

void undo_push()
{
    if (S.ucur >= 0 && S.ucur < (s32)S.undo.size()) {
        char *a = artfaces_text(S.undo[(size_t)S.ucur]), *b = artfaces_text(F());
        const bool same = a && b && !strcmp(a, b);
        free(a), free(b);
        if (same) return;
    }
    while ((s32)S.undo.size() > S.ucur + 1) free(S.undo.back()), S.undo.pop_back();
    if (S.undo.size() == MAX_UNDO) free(S.undo.front()), S.undo.erase(S.undo.begin());
    ArtFaces *s = (ArtFaces *)malloc(sizeof *s);
    *s = *F();
    S.undo.push_back(s);
    S.ucur = (s32)S.undo.size() - 1;
}

void undo_go(s32 to)
{
    if (to < 0 || to >= (s32)S.undo.size()) return;
    S.ucur = to;
    *F() = *S.undo[(size_t)to];
}

void commit()
{
    artfaces_prune(F());
    undo_push();
}

bool dirty()
{
    char *t = artfaces_text(F());
    const bool d = !t || S.saved != t || S.mgen != S.msaved_gen;
    free(t);
    return d;
}

void save()
{
    char err[160];
    artfaces_prune(F());
    if (artfaces_save(F(), S.env.path, err, sizeof err)) {
        if (M()) artmasks_save(M(), S.env.path);
        S.msaved_gen = S.mgen;
        char *t = artfaces_text(F());
        S.saved = t ? t : "";
        free(t);
        snprintf(S.status, sizeof S.status, "saved %s", S.env.path);
    } else {
        snprintf(S.status, sizeof S.status, "%s", err);
    }
}

void select_fighter(s32 i, s32 cost)
{
    if (i < 0 || i >= (s32)S.fs.size()) return;
    S.cur = i;
    S.costume = cost < 0 ? 0 : cost > 7 ? 7 : cost;
    S.want_scroll = true;
}

// The table an edit goes to, created: the fighter's, or with "this costume only" the costume's.
ArtFace *edit_table()
{
    const AFighter *f = cur_f();
    ArtFace *t = f ? artfaces_table(F(), f->id, S.scope_costume ? S.costume : -1) : NULL;
    if (t) t->kind = f->kind;   // (a table made here is found by the renderer through its kind, as a loaded one is by artfaces_bind)
    return t;
}

ArtFaceParams resolved()
{
    ArtFaceParams p;
    const AFighter *f = cur_f();
    if (f) artfaces_resolve(F(), f->id, S.costume, &p);
    else memset(&p, 0, sizeof p), p.zoom = 1.0F;
    return p;
}

// One preview cell: the render in a w x h rect at p over the poster's fill; with params (on) the faces file's window, else the plain
// centred cover (the renderer's: models.c image_hook).
void cell_preview(ImDrawList *dl, ImVec2 p, f32 w, f32 h, uintptr_t tex, const ArtFaceParams *ap)
{
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(26, 26, 36, 255));
    if (!tex || !S.iw || !S.ih) return;
    ArtFaceParams plain;
    memset(&plain, 0, sizeof plain);
    plain.face[0] = plain.face[1] = plain.target[0] = plain.target[1] = 0.5F, plain.zoom = 1.0F;
    const ArtFaceParams *use = ap && ap->on ? ap : &plain;
    f32 uv[4], clip[4] = { p.x, p.y, p.x + w, p.y + h };
    artface_window(use, (f32)S.iw / (f32)S.ih, w / h, uv);
    artface_fit(uv, clip);
    if (clip[2] > clip[0] && clip[3] > clip[1])
        dl->AddImage(tex_id(tex), ImVec2(clip[0], clip[1]), ImVec2(clip[2], clip[3]), ImVec2(uv[0], uv[1]), ImVec2(uv[2], uv[3]));
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), IM_COL32(110, 110, 130, 255));
}

// The poster's cell and the player's box, as the layout makes them (csslattice.h: pw, ph; panel_k).
void shapes(f32 *cell_aspect, f32 *box_aspect)
{
    *cell_aspect = 0.62F, *box_aspect = 0.62F;
    const SessionContent *c = S.env.content;
    if (c && c->css.ok && c->css.poster && c->css.pw > 0.0F && c->css.ph > 0.0F) *cell_aspect = c->css.pw / c->css.ph;
    if (c && c->css.ok && c->css.panel_k > 0.0F) *box_aspect = 1.0F / c->css.panel_k;
}

// ---- the mask ---------------------------------------------------------------------------------------------------------------

void mask_undo_apply(const AS::MU &u, bool use_after)
{
    ArtMask *mk = M() ? artmask_find(M(), u.id.c_str()) : NULL;
    const std::vector<u8> &v = use_after ? u.after : u.before;
    if (!mk || !mk->a || v.size() != (size_t)mk->w * mk->h) return;
    memcpy(mk->a, v.data(), v.size());
    S.mgen++;
    models_art_masks_changed(S.env.models);
}

void mask_overlay(ImDrawList *dl, ImVec2 o, f32 dw, f32 dh, const AFighter &f)
{
    ArtMask *mk = M() ? artmask_find(M(), f.id) : NULL;
    if (!mk || !mk->a) return;
    if (!S.mimg || S.mimg_id != f.id || S.mimg_gen != S.mgen) {
        if (S.mimg) mesh_image_destroy(S.mimg);
        std::vector<u8> px((size_t)mk->w * mk->h * 4);
        for (size_t i = 0; i < (size_t)mk->w * mk->h; i++)
            px[i * 4] = 60, px[i * 4 + 1] = 255, px[i * 4 + 2] = 120, px[i * 4 + 3] = (u8)(mk->a[i] * 0.55F);
        RmImage im;
        memset(&im, 0, sizeof im);
        im.w = mk->w, im.h = mk->h, im.rgba = px.data();
        S.mimg = mesh_image_upload(&im, true, false);
        S.mimg_id = f.id, S.mimg_gen = S.mgen;
    }
    if (S.mimg) dl->AddImage(tex_id(mesh_image_native(S.mimg)), o, ImVec2(o.x + dw, o.y + dh));
}

// A round brush of radius r (mask cells) at (cx, cy): paint (raise to full) or erase, with a soft edge.
void brush(ArtMask *mk, f32 cx, f32 cy, f32 r, bool erase)
{
    const s32 x0 = (s32)floorf(cx - r - 1.0F), x1 = (s32)ceilf(cx + r + 1.0F), y0 = (s32)floorf(cy - r - 1.0F), y1 = (s32)ceilf(cy + r + 1.0F);
    for (s32 y = y0; y <= y1; y++)
        for (s32 x = x0; x <= x1; x++) {
            if (x < 0 || y < 0 || x >= (s32)mk->w || y >= (s32)mk->h) continue;
            const f32 d = sqrtf(((f32)x + 0.5F - cx) * ((f32)x + 0.5F - cx) + ((f32)y + 0.5F - cy) * ((f32)y + 0.5F - cy));
            const f32 cov = fminf(fmaxf(r + 0.5F - d, 0.0F), 1.0F);
            if (cov <= 0.0F) continue;
            u8 &a = mk->a[(size_t)y * mk->w + (size_t)x];
            a = erase ? (u8)((f32)a * (1.0F - cov)) : (u8)fmaxf((f32)a, 255.0F * cov);
        }
}

// The masked fighters in layer order, bottom first (their `layers` place, else the poster's reading order above them).
std::vector<std::string> layer_order()
{
    struct E { std::string id; s32 z; };
    std::vector<E> v;
    const SessionContent *c = S.env.content;
    for (s32 i = 0; M() && i < M()->n; i++) {
        if (artmask_empty(&M()->m[i])) continue;
        s32 slot = i;
        const s32 cell = c ? session_cell_find_in(c, M()->m[i].id, MGAME_ULTIMATE) : -1;
        if (cell >= 0 && c->css.ok) slot = c->css.cell_slot[0][cell];
        v.push_back({ M()->m[i].id, artfaces_layer(F(), M()->m[i].id, slot) });
    }
    std::stable_sort(v.begin(), v.end(), [](const E &a, const E &b) { return a.z < b.z; });
    std::vector<std::string> out;
    for (const E &e : v) out.push_back(e.id);
    return out;
}

void set_layers(const std::vector<std::string> &ord)
{
    ArtFaces *a = F();
    a->nlayer = 0;
    for (const std::string &id : ord)
        if (a->nlayer < ARTMASK_MAX) snprintf(a->layer[a->nlayer++], ARTFACE_ID_MAX, "%s", id.c_str());
    commit();
}

void mask_panel()
{
    const AFighter *f = cur_f();
    ImGui::SeparatorText("the mask: the part that may leave the cell");
    ImGui::Checkbox("paint it (M)", &S.mask_mode);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    ImGui::SliderFloat("brush", &S.brush, 1.0F, 30.0F, "%.0f");
    ArtMask *mk = M() ? artmask_find(M(), f->id) : NULL;
    ImGui::SameLine();
    ImGui::BeginDisabled(!mk || artmask_empty(mk));
    if (ImGui::Button("clear") && mk) {
        AS::MU u;
        u.id = f->id, u.before.assign(mk->a, mk->a + (size_t)mk->w * mk->h);
        memset(mk->a, 0, (size_t)mk->w * mk->h);
        u.after.assign(mk->a, mk->a + (size_t)mk->w * mk->h);
        S.mundo.resize((size_t)(S.mcur + 1)), S.mundo.push_back(u), S.mcur = (s32)S.mundo.size() - 1;
        S.mgen++;
        models_art_masks_changed(S.env.models);
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("left drag paints, right drag (or alt) erases, the wheel sizes the brush; the poster draws it over the neighbours");
    // the layers: the masked fighters, the top first
    std::vector<std::string> ord = layer_order();
    if (ord.empty()) {
        ImGui::TextDisabled("no masks yet");
        return;
    }
    ImGui::TextUnformatted("layers (top first; the default is the poster's reading order, later on top)");
    ImGui::BeginChild("layers", ImVec2(0, 128), ImGuiChildFlags_Borders);
    for (s32 k = (s32)ord.size() - 1; k >= 0; k--) {
        ImGui::PushID(k);
        const bool me = f && ord[(size_t)k] == f->id;
        if (ImGui::Selectable(ord[(size_t)k].c_str(), me, 0, ImVec2(150, 0))) {
            for (s32 i = 0; i < (s32)S.fs.size(); i++)
                if (S.fs[(size_t)i].id == ord[(size_t)k]) select_fighter(i, S.costume);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(k + 1 >= (s32)ord.size());
        if (ImGui::SmallButton("up")) std::swap(ord[(size_t)k], ord[(size_t)k + 1]), set_layers(ord);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(k == 0);
        if (ImGui::SmallButton("down")) std::swap(ord[(size_t)k], ord[(size_t)k - 1]), set_layers(ord);
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void centre(f32 w, f32 h, uintptr_t tex)
{
    ImGui::BeginChild("render", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + avail.x, p0.y + avail.y), IM_COL32(20, 20, 26, 255));
    if (!tex || !S.iw || !S.ih) {
        ImGui::TextDisabled("the render is loading (or this fighter has none)");
        ImGui::EndChild();
        return;
    }
    const f32 ia = (f32)S.iw / (f32)S.ih;
    f32 dw = avail.x, dh = dw / ia;
    if (dh > avail.y) dh = avail.y, dw = dh * ia;
    const ImVec2 o(p0.x + (avail.x - dw) * 0.5F, p0.y + (avail.y - dh) * 0.5F);
    dl->AddRectFilled(o, ImVec2(o.x + dw, o.y + dh), IM_COL32(40, 40, 52, 255));
    dl->AddImage(tex_id(tex), o, ImVec2(o.x + dw, o.y + dh));
    if (cur_f()) mask_overlay(dl, o, dw, dh, *cur_f());
    // the window each preview cell shows
    const ArtFaceParams ap = resolved();
    f32 ca, ba;
    shapes(&ca, &ba);
    const f32 asp[2] = { ca, ba };
    const ImU32 col[2] = { IM_COL32(255, 200, 60, 230), IM_COL32(90, 200, 255, 230) };
    if (ap.on)
        for (int k = 0; k < 2; k++) {
            f32 uv[4];
            artface_window(&ap, ia, asp[k], uv);
            dl->AddRect(ImVec2(o.x + uv[0] * dw, o.y + uv[1] * dh), ImVec2(o.x + uv[2] * dw, o.y + uv[3] * dh), col[k], 0.0F, 0, 1.5F);
        }
    if (ap.on) {   // the face
        const ImVec2 c(o.x + ap.face[0] * dw, o.y + ap.face[1] * dh);
        dl->AddLine(ImVec2(c.x - 12, c.y), ImVec2(c.x + 12, c.y), IM_COL32(80, 255, 120, 255), 2.0F);
        dl->AddLine(ImVec2(c.x, c.y - 12), ImVec2(c.x, c.y + 12), IM_COL32(80, 255, 120, 255), 2.0F);
        dl->AddCircle(c, 8.0F, IM_COL32(80, 255, 120, 255), 24, 1.5F);
    }
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("art", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    ImGuiIO &io = ImGui::GetIO();
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    ArtFace *t;
    if (S.mask_mode && cur_f() && M()) {   // painting the mask: the face and zoom are left alone
        ArtMask *mk = artmask_get(M(), cur_f()->id, ia);
        if (mk) mk->kind = cur_f()->kind;   // (a new mask is found by the renderer through its kind)
        if (mk && mk->a) {
            const f32 mx = (io.MousePos.x - o.x) / dw * (f32)mk->w, my = (io.MousePos.y - o.y) / dh * (f32)mk->h;
            if (hov) {
                if (io.MouseWheel != 0.0F) S.brush = fminf(fmaxf(S.brush * (1.0F + io.MouseWheel * 0.1F), 1.0F), 30.0F);
                dl->AddCircle(io.MousePos, S.brush * dw / (f32)mk->w, IM_COL32(255, 255, 255, 200), 24, 1.0F);
            }
            if (act && (io.MouseDown[0] || io.MouseDown[1])) {
                if (!S.stroke) S.stroke = true, S.before.assign(mk->a, mk->a + (size_t)mk->w * mk->h);
                brush(mk, mx, my, S.brush, io.MouseDown[1] || io.KeyAlt);
                S.mgen++;
            }
            if (ImGui::IsItemDeactivated() && S.stroke) {
                S.stroke = false;
                AS::MU u;
                u.id = cur_f()->id, u.before = S.before, u.after.assign(mk->a, mk->a + (size_t)mk->w * mk->h);
                S.mundo.resize((size_t)(S.mcur + 1)), S.mundo.push_back(u), S.mcur = (s32)S.mundo.size() - 1;
                models_art_masks_changed(S.env.models);
            }
        }
        ImGui::EndChild();
        return;
    }
    if (hov && io.MouseWheel != 0.0F && (t = edit_table())) {   // the wheel zooms
        const ArtFaceParams r = resolved();
        f32 z = r.zoom * (1.0F + io.MouseWheel * 0.05F);
        t->zoom = z < 0.2F ? 0.2F : z > 8.0F ? 8.0F : z, t->set |= AF_ZOOM;
        if (!(t->set & AF_FACE) && !r.on) t->face[0] = t->face[1] = 0.5F, t->set |= AF_FACE;
        commit();
    }
    if (act && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0F) && io.KeyShift && (t = edit_table())) {   // shift-drag: the offset
        const ArtFaceParams r = resolved();
        f32 ra, ba2;
        shapes(&ra, &ba2);
        f32 uv[4];
        artface_window(&r, ia, ra, uv);
        const f32 ww = uv[2] - uv[0], wh = uv[3] - uv[1];
        // (the image moves with the mouse: the window the other way, as a share of the window's size)
        t->off[0] = r.off[0] + (io.MouseDelta.x / dw) / ww, t->off[1] = r.off[1] + (io.MouseDelta.y / dh) / wh, t->set |= AF_OFFSET;
        if (!(t->set & AF_FACE) && !r.on) t->face[0] = t->face[1] = 0.5F, t->set |= AF_FACE;
        S.moving = true;
    } else if (act && !io.KeyShift && (t = edit_table())) {   // click and drag: the face
        t->face[0] = fminf(fmaxf((io.MousePos.x - o.x) / dw, 0.0F), 1.0F), t->face[1] = fminf(fmaxf((io.MousePos.y - o.y) / dh, 0.0F), 1.0F);
        t->set |= AF_FACE;
        S.dragging = true;
    }
    if (ImGui::IsItemDeactivated() && (S.dragging || S.moving)) S.dragging = S.moving = false, commit();
    ImGui::EndChild();
}

// The Launch Day select screen (the poster layout: css.c emit_poster_*), P1 on the fighter being edited, drawn as the app draws it: the
// session's draw list through the UI renderer, here into a 1280 x 720 target (the layout's own 16:9).
void poster_preview(f32 w)
{
    const SessionContent *c = S.env.content;
    const AFighter *f = cur_f();
    ImGui::SeparatorText("the Launch Day select screen");
    if (!S.full) {
        ImGui::SameLine();
        if (ImGui::SmallButton("full window (F)")) S.full = true;
    }
    if (!c || !c->css.ok || !c->css.poster || !f) {
        ImGui::TextDisabled("the content isn't the poster layout (--art-studio asks for it: Ultimate only, --css-poster)");
        return;
    }
    if (!S.pdl) S.pdl = (UiDrawList *)calloc(1, sizeof *S.pdl);
    if (!S.pt) S.pt = mesh_target_create(1280, 720);
    if (!S.pdl || !S.pt) return;
    if (!S.pm_ready) css_open(&S.pm, c), S.pm_ready = true;
    const s32 cell = session_cell_find_in(c, f->id, MGAME_ULTIMATE);
    MenuState *m = &S.pm;
    for (s32 p = 0; p < UI_MAX_PLAYERS; p++) m->active[p] = 0, m->ready[p] = 0;
    m->hover = 0, m->rnd_hover = 0;
    if (cell >= 0) {
        m->active[0] = 1;
        m->pick[0] = (s16)cell, m->game[0] = MGAME_ULTIMATE, m->costume[0] = (s8)S.costume;
        css_cursor_to_cell(m, c, 0, cell);
        m->hover = 1;
    }
    PadFrame in[UI_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    S.pdl->count = 0;
    css_step(m, c, in, S.pdl, ++S.seed);
    mesh_target_begin(S.pt, 0.05F, 0.05F, 0.08F);
    ui_render_draw(S.pdl, 1280, 720);
    mesh_target_end(S.pt);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const f32 dw = w, dh = w * 9.0F / 16.0F;
    ImGui::Dummy(ImVec2(dw, dh));
    ImGui::GetWindowDrawList()->AddImage(tex_id(mesh_target_native(S.pt)), p0, ImVec2(p0.x + dw, p0.y + dh), ImVec2(0, 0), ImVec2(1, 1));
    // a click on a cell: that fighter (the cell under the point, by the layout's own hit test)
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("posterclick", ImVec2(dw, dh));
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        f32 x0, y0, x1, y1;
        ui_render_visible(1280, 720, &x0, &y0, &x1, &y1);
        const ImVec2 mp = ImGui::GetIO().MousePos;
        MenuState q = *m;
        q.cursor_x[0] = x0 + (mp.x - p0.x) / dw * (x1 - x0), q.cursor_y[0] = y0 + (mp.y - p0.y) / dh * (y1 - y0);
        const s32 hit = css_hover_cell(&q, c, 0);
        const s32 e = hit >= 0 ? session_cell_entry(c, hit, MGAME_ULTIMATE) : -1;
        if (e >= 0 && c->roster[e].fighter >= 0 && c->manifest && c->roster[e].fighter < c->manifest->count)
            for (s32 i = 0; i < (s32)S.fs.size(); i++)
                if (!strcmp(S.fs[(size_t)i].id, c->manifest->f[c->roster[e].fighter].id)) {
                    if (!shown(S.fs[(size_t)i])) S.filter[0] = 0;
                    select_fighter(i, S.costume);
                    break;
                }
    }
}

void right(f32 w, uintptr_t tex)
{
    const AFighter *f = cur_f();
    if (!f) return;
    ArtFace *t;
    const ArtFaceParams ap = resolved();
    ImGui::SeparatorText("the face");
    ImGui::Checkbox("this costume only", &S.scope_costume);
    ImGui::SameLine();
    ImGui::TextDisabled(S.scope_costume ? "(table c%d)" : "(every costume)", (int)S.costume);
    if (!ap.on) ImGui::TextColored(ImVec4(1.0F, 0.75F, 0.3F, 1), "no face set: cropped as before (centred); click the render to set it");
    f32 fc[2] = { ap.face[0], ap.face[1] };
    ImGui::SetNextItemWidth(170);
    if (ImGui::DragFloat2("face x, y", fc, 0.001F, 0.0F, 1.0F, "%.3f") && (t = edit_table())) t->face[0] = fc[0], t->face[1] = fc[1], t->set |= AF_FACE;
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    f32 z = ap.zoom;
    ImGui::SetNextItemWidth(170);
    if (ImGui::SliderFloat("zoom", &z, 0.5F, 4.0F, "%.2f") && (t = edit_table())) {
        t->zoom = z, t->set |= AF_ZOOM;
        if (!ap.on) t->face[0] = t->face[1] = 0.5F, t->set |= AF_FACE;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    f32 of[2] = { ap.off[0], ap.off[1] };
    ImGui::SetNextItemWidth(170);
    if (ImGui::DragFloat2("offset x, y", of, 0.002F, -1.0F, 1.0F, "%.3f") && (t = edit_table())) {
        t->off[0] = of[0], t->off[1] = of[1], t->set |= AF_OFFSET;
        if (!ap.on) t->face[0] = t->face[1] = 0.5F, t->set |= AF_FACE;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    const ArtFace *own = artfaces_find(F(), f->id, S.scope_costume ? S.costume : -1);
    ImGui::BeginDisabled(!own || !own->set);
    if (ImGui::Button("clear this table") && (t = edit_table())) t->set = 0, commit();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("wheel: zoom, shift-drag: the art");
    mask_panel();
    ImGui::SeparatorText("every fighter");
    f32 tg[2] = { F()->target[0], F()->target[1] };
    ImGui::SetNextItemWidth(170);
    if (ImGui::DragFloat2("face sits at (x, y of the cell)", tg, 0.002F, 0.0F, 1.0F, "%.3f")) F()->target[0] = tg[0], F()->target[1] = tg[1];
    if (ImGui::IsItemDeactivatedAfterEdit()) undo_push();
    // the poster's cell and the player's box, plain then as set
    ImGui::SeparatorText("the poster's cell | the player's box   (plain, then as set)");
    f32 ca, ba;
    shapes(&ca, &ba);
    f32 h = 190.0F;
    if ((2.0F * ca + 2.0F * ba) * h + 50.0F > w) h = (w - 50.0F) / (2.0F * ca + 2.0F * ba);   // (all four in the column)
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    f32 x = p.x;
    cell_preview(dl, ImVec2(x, p.y), h * ca, h, tex, NULL), x += h * ca + 8.0F;
    cell_preview(dl, ImVec2(x, p.y), h * ca, h, tex, &ap), x += h * ca + 18.0F;
    cell_preview(dl, ImVec2(x, p.y), h * ba, h, tex, NULL), x += h * ba + 8.0F;
    cell_preview(dl, ImVec2(x, p.y), h * ba, h, tex, &ap);
    ImGui::Dummy(ImVec2(w, h + 6.0F));
}

void list_panel(f32 w, f32 h)
{
    ImGui::SetNextItemWidth(w);
    ImGui::InputTextWithHint("##filter", "filter fighters (name, id)", S.filter, sizeof S.filter);
    ImGui::BeginChild("list", ImVec2(w, h - 28.0F), ImGuiChildFlags_Borders);
    for (s32 i = 0; i < (s32)S.fs.size(); i++) {
        const AFighter &f = S.fs[(size_t)i];
        if (!shown(f)) continue;
        const ArtFace *b = artfaces_find(F(), f.id, -1);
        bool anyc = false;
        for (s32 c = 0; c < f.ncost; c++) anyc |= artfaces_find(F(), f.id, c) != NULL;
        char lb[96];
        snprintf(lb, sizeof lb, "%c%c %s", b && (b->set & AF_FACE) ? 'F' : '-', anyc ? 'c' : ' ', f.label);
        if (ImGui::Selectable(lb, i == S.cur)) select_fighter(i, 0);
        if (i == S.cur && S.want_scroll) ImGui::SetScrollHereY(0.5F), S.want_scroll = false;
    }
    ImGui::EndChild();
}

void apply_args()
{
    if (S.args_done || S.fs.empty()) return;
    S.args_done = true;
    s32 pick = 0;
    if (S.args.fighter && S.args.fighter[0])
        for (s32 i = 0; i < (s32)S.fs.size(); i++)
            if (!strcmp(S.fs[(size_t)i].id, S.args.fighter) || !strcasecmp(S.fs[(size_t)i].label, S.args.fighter)) pick = i;
    select_fighter(pick, S.args.costume);
}

}   // namespace

extern "C" void artstudio_open(const ArtStudioEnv *env, const ArtStudioArgs *args)
{
    if (!env || !env->faces) return;
    memset(&S.status, 0, sizeof S.status);
    S.env = *env;
    S.args = args ? *args : ArtStudioArgs{ NULL, 0 };
    S.args_done = false;
    build_fighters();
    S.cur = -1, S.costume = 0, S.filter[0] = 0, S.scope_costume = false;
    S.undo.clear(), S.ucur = -1;
    char *t = artfaces_text(F());
    S.saved = t ? t : "";
    free(t);
    S.full = false;
    S.mundo.clear(), S.mcur = -1, S.mask_mode = false, S.brush = 6.0F, S.mgen = S.msaved_gen = 0;
    undo_push();
    snprintf(S.status, sizeof S.status, "%s", S.env.path ? S.env.path : "");
    S.open = true;
}

extern "C" void artstudio_close(void) { S.open = false; }
extern "C" bool artstudio_is_open(void) { return S.open; }

extern "C" bool artstudio_busy(void)
{
    if (!S.open) return false;
    if (S.fs.empty() || S.cur < 0) return !S.args_done;
    u32 w, h;
    const AFighter *f = cur_f();
    return f && !models_image_tex(S.env.models, img_id(*f, S.costume), &w, &h);
}

extern "C" void artstudio_shutdown(void)
{
    mesh_target_destroy(S.pt), S.pt = NULL;
    if (S.mimg) mesh_image_destroy(S.mimg), S.mimg = NULL;
    free(S.pdl), S.pdl = NULL;
    for (ArtFaces *u : S.undo) free(u);
    S.undo.clear();
    S.open = false;
}

extern "C" void artstudio_frame(void)
{
    if (!S.open) return;
    apply_args();
    ImGuiIO &io = ImGui::GetIO();
    const bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) save();
    if (!io.WantTextInput && !ctrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) S.full = !S.full;
    if (S.full && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) S.full = false;
    if (!io.WantTextInput && !ctrl && ImGui::IsKeyPressed(ImGuiKey_M, false)) S.mask_mode = !S.mask_mode;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false) && S.mask_mode) {   // (in the mask: its strokes)
        const bool redo = io.KeyShift;
        if (!redo && S.mcur >= 0 && S.mcur < (s32)S.mundo.size()) mask_undo_apply(S.mundo[(size_t)S.mcur], false), S.mcur--;
        else if (redo && S.mcur + 1 < (s32)S.mundo.size()) S.mcur++, mask_undo_apply(S.mundo[(size_t)S.mcur], true);
    } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) undo_go(io.KeyShift ? S.ucur + 1 : S.ucur - 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) undo_go(S.ucur + 1);
    if (!io.WantTextInput && !ctrl) {
        for (int d = -1; d <= 1; d += 2)
            if (ImGui::IsKeyPressed(d > 0 ? ImGuiKey_DownArrow : ImGuiKey_UpArrow)) {
                s32 i = S.cur + d;
                while (i >= 0 && i < (s32)S.fs.size() && !shown(S.fs[(size_t)i])) i += d;
                select_fighter(i, 0);
            }
        if (ImGui::IsKeyPressed(ImGuiKey_RightBracket)) select_fighter(S.cur, (S.costume + 1) % 8);
        if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) select_fighter(S.cur, (S.costume + 7) % 8);
    }
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::SetNextWindowBgAlpha(1.0F);
    ImGui::Begin("Art studio", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("ART STUDIO");
    const AFighter *f = cur_f();
    if (f) {
        ImGui::SameLine();
        ImGui::TextDisabled("   %s (%s)", f->label, f->id);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(140);
        s32 c = S.costume;
        if (ImGui::SliderInt("costume ([ ])", &c, 0, 7)) S.costume = c;
    }
    ImGui::SameLine(io.DisplaySize.x - 330);
    const bool d = dirty();
    ImGui::BeginDisabled(S.ucur <= 0);
    if (ImGui::Button("undo")) undo_go(S.ucur - 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.ucur + 1 >= (s32)S.undo.size());
    if (ImGui::Button("redo")) undo_go(S.ucur + 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(d ? "save *" : "save")) save();
    ImGui::SameLine();
    if (ImGui::Button("close")) artstudio_close();
    ImGui::TextColored(ImVec4(0.6F, 0.85F, 1, 1), "%s", S.status);
    if (!f) {
        ImGui::TextDisabled("no Ultimate fighters in this content");
        ImGui::End();
        return;
    }
    if (S.full) {   // the select screen alone, as large as the window allows (a click on a cell still picks it)
        ImGui::SameLine();
        if (ImGui::Button("back (F)")) S.full = false;
        const f32 avail_h = io.DisplaySize.y - ImGui::GetCursorPosY() - 10.0F;
        const f32 pw = fminf(io.DisplaySize.x - 16.0F, avail_h * 16.0F / 9.0F);
        ImGui::SetCursorPosX((io.DisplaySize.x - pw) * 0.5F);
        poster_preview(pw);
        ImGui::End();
        return;
    }
    u32 w = 0, h = 0;
    const uintptr_t tex = models_image_tex(S.env.models, img_id(*f, S.costume), &w, &h);
    S.iw = w, S.ih = h;
    const f32 H = io.DisplaySize.y - ImGui::GetCursorPosY() - 12.0F, left = 230.0F, rightw = 640.0F;
    const f32 area = io.DisplaySize.x - left - 24.0F, mid = area - rightw - 8.0F;
    ImGui::BeginChild("leftcol", ImVec2(left, H));
    list_panel(left - 8.0F, H);
    ImGui::EndChild();
    ImGui::SameLine();
    // right of the list: the render and the face's controls above, the select screen under both (it gets the whole width)
    const f32 prev_h = fminf(area * 9.0F / 16.0F + 40.0F, H * 0.52F), pw = (prev_h - 40.0F) * 16.0F / 9.0F, top_h = H - prev_h - 6.0F;
    ImGui::BeginChild("area", ImVec2(area, H), 0, ImGuiWindowFlags_NoScrollbar);
    centre(mid, top_h, tex);
    ImGui::SameLine();
    ImGui::BeginChild("rightcol", ImVec2(rightw, top_h));
    right(rightw - 16.0F, tex);
    ImGui::EndChild();
    poster_preview(pw);
    ImGui::EndChild();
    ImGui::End();
}

#else   // !SM_IMGUI

extern "C" void artstudio_open(const ArtStudioEnv *, const ArtStudioArgs *) {}
extern "C" void artstudio_close(void) {}
extern "C" bool artstudio_is_open(void) { return false; }
extern "C" void artstudio_frame(void) {}
extern "C" bool artstudio_busy(void) { return false; }
extern "C" void artstudio_shutdown(void) {}

#endif
