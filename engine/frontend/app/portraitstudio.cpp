// portraitstudio.cpp — the portrait studio (studio.h; FRONTEND §3.13 "Portrait crops"): the character select's
// portrait crops (import/portraitparams.h) edited live, in the app's Dear ImGui frame, in the skin studio's manner.
//   left    the game's fighters: how each crop was found (registered, from costume 0, the head rule, ...) and
//           whether the parameters touch it (F: the fighter's table, cN: a costume's);
//   centre  the selected fighter's full-body render with the registered portrait (green), the found crop (yellow)
//           and the layer's crop (magenta): drag it to move, drag a corner or turn the wheel to resize (the cell's
//           45:43 kept), right-drag to pan the view, ctrl+wheel to zoom it; under it the game's roster as cells
//           under the current parameters (click one to select it);
//   right   the cell as the select screen draws it (its hexagon, the name, and under the lens's 1.6x), the global
//           and per-game zoom and offset, the fighter's anchor, offset, zoom, rect and globals, save, undo, redo.
// A drag edits the fighter's offset and zoom (relative to its anchor's rect, so the globals still apply on top), or
// its rect when the crop is pinned. "This costume only" edits the costume's own table. Keys: ctrl+Z / ctrl+shift+Z
// (ctrl+Y) undo and redo, ctrl+S save, F the found crop (the parameters off) while held, up / down the fighters,
// [ / ] the costumes. The roster's renders are kept at most 640 px (the selected one in full).
// Presentation tooling: nothing here reaches the session, the sim or netplay.
extern "C" {
#include "sm_str.h"
#include "csslattice.h"
#include "fsession.h"
#include "importer.h"
#include "mesh.h"
#include "models.h"
#include "portrait.h"
#include "studio.h"
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "imgui.h"

namespace {

#define SMALL_MAX 640       // px, the roster's renders (longer side)
#define MAX_UNDO 64

ImTextureID tex_id(uintptr_t gl) { return (ImTextureID)(gl ? gl : mesh_blank_native()); }

struct Fighter { s32 kind; char id[PORTRAIT_PARAMS_ID_MAX]; char label[32]; s32 ncost; };

struct Item {                       // one costume's render and what was found in it
    s32 game, kind, costume;
    bool full;                      // the render at full size (the selected one), else at most SMALL_MAX
    int st;                         // 0 wanted, 1 loading, 2 ready, 3 failed
    RmImage render, tmpl;
    PortraitInfo found, found0;
    bool have0;
    PortraitBases bases;
    MeshImage *tex_render, *tex_layer;
    u64 layer_for;                  // what tex_layer was cropped for (0: nothing yet)
    PortraitInfo info;              // that layer's
    u64 seen;                       // the frame it was last asked for
};

struct Job {
    PortraitJob pj;
    Item *it;
    PortraitBases bases;
    SDL_Thread *thr;
    SDL_AtomicInt done;
};

struct PStudio {
    bool inited, open;
    PortraitStudioEnv env;
    char path[1024];
    PortraitParams *w, *saved;      // the working parameters and what the file holds
    PortraitParams *undo[MAX_UNDO];
    s32 nundo, ucur;
    s32 games[MGAME_COUNT], ngames, game;
    std::vector<Fighter> fs;
    s32 cur, costume;
    bool scope_costume, show_found, show_bases;
    char filter[64];
    char status[300];
    std::vector<Item *> items;
    Job *job;
    u64 frame;
    // the render view
    f32 vzoom, vpanx, vpany;
    int drag;                       // 0 none, 1 move, 2 resize, 3 pan
    ImVec2 drag_m0;
    RmFitRect drag_c0;
    bool edited;                    // since the last undo step
    PortraitStudioArgs args;
    char arg_fighter[64];
    bool args_pending;
    bool want_scroll;
};
PStudio S;

// --- the fighters and their items ------------------------------------------------------------------------------

void build_games()
{
    S.ngames = 0;
    const SessionContent *c = S.env.content;
    if (!c) return;
    for (s32 g = MGAME_MELEE; g <= MGAME_ULTIMATE; g++) {
        bool any = false;
        for (s32 r = 0; r < c->nroster && !any; r++) any = c->roster[r].game == g && c->roster[r].kind >= 0;
        if (any && portrait_game(g)) S.games[S.ngames++] = g;
    }
}

void build_fighters()
{
    S.fs.clear();
    const SessionContent *c = S.env.content;
    if (!c || !c->manifest) return;
    models_bind_portrait_ids(c);
    for (s32 r = 0; r < c->nroster; r++) {
        const SessionFighter *f = &c->roster[r];
        if (f->game != S.game || f->kind < 0 || f->fighter < 0 || f->fighter >= c->manifest->count) continue;
        bool dup = false;
        for (const Fighter &o : S.fs) dup |= o.kind == f->kind;
        if (dup) continue;
        Fighter F;
        memset(&F, 0, sizeof F);
        F.kind = f->kind;
        snprintf(F.id, sizeof F.id, "%s", c->manifest->f[f->fighter].id);
        snprintf(F.label, sizeof F.label, "%s", f->label);
        F.ncost = portrait_costumes(S.game, f->kind);
        if (F.ncost <= 0) continue;
        S.fs.push_back(F);
    }
}

void item_free(Item *it)
{
    rm_image_free(&it->render), rm_image_free(&it->tmpl);
    mesh_image_destroy(it->tex_render), mesh_image_destroy(it->tex_layer);
    delete it;
}

Item *item_get(s32 game, s32 kind, s32 costume, bool full)
{
    for (Item *it : S.items)
        if (it->game == game && it->kind == kind && it->costume == costume && it->full == full) {
            it->seen = S.frame;
            return it;
        }
    Item *it = new Item();
    memset((void *)it, 0, sizeof *it);
    it->game = game, it->kind = kind, it->costume = costume, it->full = full, it->seen = S.frame;
    S.items.push_back(it);
    return it;
}

void items_clear()
{
    if (S.job) {   // (its item goes with the rest: the job's result is dropped)
        SDL_WaitThread(S.job->thr, NULL);
        portrait_job_free(&S.job->pj);
        delete S.job;
        S.job = NULL;
    }
    for (Item *it : S.items) item_free(it);
    S.items.clear();
}

void unpremultiply(RmImage *im)
{
    for (size_t i = 0; i < (size_t)im->w * im->h; i++) {
        u8 *p = im->rgba + 4 * i;
        if (p[3] && p[3] < 255)
            for (int c = 0; c < 3; c++) {
                u32 v = ((u32)p[c] * 255u + p[3] / 2u) / p[3];
                p[c] = (u8)(v > 255u ? 255u : v);
            }
    }
}

int job_thread(void *user)
{
    Job *j = (Job *)user;
    portrait_job_run(&j->pj);   // (registration only when nothing was cached)
    portrait_bases(j->pj.game, &j->pj.render, &j->bases);
    if (!j->it->full && j->pj.render.rgba) {   // the roster's copy: smaller
        u32 w = j->pj.render.w, h = j->pj.render.h, m = w > h ? w : h;
        if (m > SMALL_MAX) {
            RmImage s;
            if (rm_fit_crop(&j->pj.render, RmFitRect{ 0, 0, 1, 1 }, false, w * SMALL_MAX / m, h * SMALL_MAX / m, &s)) {
                unpremultiply(&s);
                rm_image_free(&j->pj.render);
                j->pj.render = s;
            }
        }
    }
    SDL_SetAtomicInt(&j->done, 1);
    return 0;
}

// A finished load taken in; the next wanted item started (the selected one first, then what the roster shows).
void pump()
{
    if (S.job && SDL_GetAtomicInt(&S.job->done)) {
        Job *j = S.job;
        SDL_WaitThread(j->thr, NULL);
        Item *it = j->it;
        PortraitJob *pj = &j->pj;
        if (pj->ok || pj->render.rgba) {
            it->found = pj->found;
            it->have0 = pj->costume > 0 && pj->have_info0;
            if (it->have0) it->found0 = pj->info0;
            it->bases = j->bases;
            it->render = pj->render, pj->render = RmImage{ 0, 0, NULL };
            it->tmpl = pj->tmpl, pj->tmpl = RmImage{ 0, 0, NULL };
            it->st = 2;
            if (!pj->have_found) portrait_store_found(it->game, it->kind, it->costume, &pj->found);   // registered here: kept
        } else {
            it->st = 3;
        }
        portrait_job_free(pj);
        delete j;
        S.job = NULL;
    }
    if (S.job) return;
    Item *next = NULL;
    for (Item *it : S.items)   // the selected first
        if (it->st == 0 && it->full && it->seen + 1 >= S.frame) next = it;
    for (Item *it : S.items)
        if (!next && it->st == 0 && it->seen + 1 >= S.frame) next = it;
    if (!next) return;
    s32 dom = next->game + 1;   // the game's importer lock (models.c PORTRAIT_DOMAIN)
    if (S.env.imp && !importer_try_lock(S.env.imp, dom)) return;
    Job *j = new Job();
    memset((void *)j, 0, sizeof *j);
    bool ok = portrait_job_prepare(&j->pj, next->game, next->kind, next->costume);
    if (S.env.imp) importer_unlock(S.env.imp, dom);
    if (!ok) {
        portrait_job_free(&j->pj);
        delete j;
        next->st = 3;
        return;
    }
    j->it = next;
    next->st = 1;
    j->thr = SDL_CreateThread(job_thread, "portraitstudio", j);
    if (!j->thr) {
        portrait_job_free(&j->pj);
        delete j;
        next->st = 3;
        return;
    }
    S.job = j;
}

// --- the parameters --------------------------------------------------------------------------------------------

const Fighter *cur_fighter() { return S.cur >= 0 && S.cur < (s32)S.fs.size() ? &S.fs[(size_t)S.cur] : NULL; }

PortraitAdjust adjust_of(const Fighter *f, s32 costume)
{
    if (S.show_found) return portrait_params_resolve(S.saved, -1, NULL, -1);   // (no game: the identity)
    return portrait_params_resolve(S.w, S.game, f ? f->id : NULL, costume);
}

// The layer of an item under the working parameters; its texture kept until they change.
const PortraitInfo *item_layer(Item *it, const Fighter *f)
{
    if (it->st != 2) return NULL;
    PortraitAdjust a = adjust_of(f, it->costume);
    u64 key = portrait_adjust_hash(&a) ^ 0x9E3779B97F4A7C15ull;
    if (it->tex_layer && it->layer_for == key) return &it->info;
    RmImage layer;
    PortraitInfo info;
    if (!portrait_crop_layer(it->game, &a, &it->found, it->have0 ? &it->found0 : NULL, &it->render, &it->tmpl, &it->bases, &layer, &info)) {
        it->layer_for = key;
        return NULL;
    }
    unpremultiply(&layer);   // (ImGui blends straight alpha)
    if (it->tex_layer) mesh_image_update(it->tex_layer, layer.rgba, layer.w, layer.h);
    else it->tex_layer = mesh_image_upload(&layer, true, false);
    rm_image_free(&layer);
    it->info = info;
    it->layer_for = key;
    return &it->info;
}

void undo_push()
{
    if (S.ucur >= 0 && S.ucur < S.nundo && portrait_params_equal(S.undo[S.ucur], S.w)) return;
    for (s32 i = S.ucur + 1; i < S.nundo; i++) free(S.undo[i]);
    S.nundo = S.ucur + 1;
    if (S.nundo == MAX_UNDO) {
        free(S.undo[0]);
        memmove(S.undo, S.undo + 1, sizeof S.undo[0] * (MAX_UNDO - 1));
        S.nundo--;
    }
    S.undo[S.nundo] = (PortraitParams *)malloc(sizeof(PortraitParams));
    *S.undo[S.nundo] = *S.w;
    S.ucur = S.nundo++;
}

void undo_go(s32 to)
{
    if (to < 0 || to >= S.nundo) return;
    S.ucur = to;
    *S.w = *S.undo[to];
}

void commit()
{
    portrait_params_sort(S.w);
    undo_push();
    S.edited = false;
}

bool dirty() { return !portrait_params_equal(S.w, S.saved); }

bool write_text(const char *path, const char *text, char *err, size_t errlen)
{
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return snprintf(err, errlen, "%s: %s", tmp, strerror(errno)), false;
    size_t n = strlen(text);
    bool ok = fwrite(text, 1, n, f) == n;
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, path) != 0) {
        snprintf(err, errlen, "%s: %s", path, strerror(errno));
        remove(tmp);
        return false;
    }
    return true;
}

void save()
{
    portrait_params_sort(S.w);
    char *text = portrait_params_write(S.w);
    char err[256] = "";
    if (text && write_text(S.path, text, err, sizeof err)) {
        *S.saved = *S.w;
        portrait_params_set(S.w);   // the app's layers follow (re-imported under their new keys)
        if (S.env.models) models_portraits_reset(S.env.models);
        snprintf(S.status, sizeof S.status, "saved %s", S.path);
    } else {
        snprintf(S.status, sizeof S.status, "save failed: %s", err);
    }
    free(text);
}

// The table an edit of the selected fighter goes to.
PortraitTweak *edit_table()
{
    const Fighter *f = cur_fighter();
    return f ? portrait_params_get(S.w, S.game, f->id, S.scope_costume ? S.costume : -1) : NULL;
}

// The selected layer's crop set to C (normalized in its costume's render): the edited table's rect when it is
// pinned, else its offset and zoom relative to the anchor's rect, the globals inverted out first.
void set_final(const Item *it, RmFitRect C)
{
    const Fighter *f = cur_fighter();
    PortraitTweak *t = edit_table();
    if (!f || !t || it->st != 2) return;
    PortraitAdjust a = portrait_params_resolve(S.w, S.game, f->id, S.costume);
    RmFitRect T = C;
    if (a.globals) {   // undo the globals' nudge: T is what they move to C
        f32 h = (C.y1 - C.y0) * a.gzoom, w = (C.x1 - C.x0) * a.gzoom;
        f32 cx = (C.x0 + C.x1) * 0.5F, cy = (C.y0 + C.y1) * 0.5F - a.gdy * h;
        T = RmFitRect{ cx - w * 0.5F, cy - h * 0.5F, cx + w * 0.5F, cy + h * 0.5F };
    }
    if (a.rect) {
        RmFitRect r = T;
        // the fighter's rect lives in costume 0's render: carried back as the crop carries it forward
        if (t->costume < 0 && S.costume > 0 && it->have0 && it->found.method != PORTRAIT_FROM_ICON && it->found0.method != PORTRAIT_FROM_ICON) {
            f32 dx, dy, z;
            portrait_rect_relative(it->found.crop, T, &dx, &dy, &z);
            if (it->found.flip != it->found0.flip) dx = -dx;
            r = portrait_rect_nudge(it->found0.crop, dx, dy, z);
        }
        portrait_rect_to(r, t->rect);
        t->set |= PT_RECT;
    } else {
        RmFitRect B = it->found.crop;
        bool icon = it->found.method == PORTRAIT_FROM_ICON;
        if (a.anchor == PORTRAIT_ANCHOR_BODY && it->bases.body_ok) B = it->bases.body;
        else if ((a.anchor == PORTRAIT_ANCHOR_HEAD || icon) && it->bases.head_ok) B = it->bases.head;
        f32 dx, dy, z;
        portrait_rect_relative(B, T, &dx, &dy, &z);
        t->off[0] = dx, t->off[1] = dy, t->zoom = z;
        t->set |= PT_OFFSET | PT_ZOOM;
    }
    portrait_tweak_normalize(t);
    S.edited = true;
}

void select_fighter(s32 i, s32 costume)
{
    if (i < 0 || i >= (s32)S.fs.size()) return;
    S.cur = i;
    S.costume = costume < 0 ? 0 : costume >= S.fs[(size_t)i].ncost ? S.fs[(size_t)i].ncost - 1 : costume;
    S.vzoom = 1.0F, S.vpanx = S.vpany = 0.0F;
    S.want_scroll = true;
}

void switch_game(s32 g)
{
    if (g == S.game && !S.fs.empty()) return;
    items_clear();
    S.game = g;
    build_fighters();
    S.cur = -1;
    select_fighter(0, 0);
}

// --- drawing ---------------------------------------------------------------------------------------------------

// A cell as the select screen draws it (cssview.c draw_cells, cell_name): the hexagon (0.9 of the circumradius R,
// stretched CSS_LAT_SX x CSS_LAT_SY, turned CSS_LATTICE_DEG), the art covering it (1.9 R tall at the layer's aspect,
// at least 1.75 R wide), the name at its lower right with a paper-coloured shadow.
void draw_cell(ImDrawList *dl, ImVec2 c, f32 R, const MeshImage *tex, const char *label, ImU32 outline)
{
    const bool tuned = S.env.content && S.env.content->css.ok && S.env.content->css.sx > 0.0F;
    const f32 sx = tuned ? S.env.content->css.sx : CSS_LAT_SX, sy = tuned ? S.env.content->css.sy : CSS_LAT_SY, rot = (S.env.content && S.env.content->css.ok ? S.env.content->css.tilt : CSS_LATTICE_DEG) * 3.14159265F / 180.0F, cr = cosf(rot), sr = sinf(rot);
    ImVec2 hex[6];
    for (int k = 0; k < 6; k++) {
        f32 an = 3.14159265F / 6.0F + (f32)k * 3.14159265F / 3.0F, rr = 0.9F * R;
        f32 lx = rr * sx * cosf(an), ly = rr * sy * sinf(an);
        hex[k] = ImVec2(c.x + lx * cr - ly * sr, c.y + lx * sr + ly * cr);
    }
    dl->AddConvexPolyFilled(hex, 6, IM_COL32(52, 50, 58, 255));
    if (tex && mesh_image_native(tex)) {
        f32 h = 1.9F * R * sy, w = h * ((f32)PORTRAIT_W / (f32)PORTRAIT_H), wmin = 1.75F * R * sx;
        if (w < wmin) h *= wmin / w, w = wmin;
        dl->PushTexture(tex_id(mesh_image_native(tex)));
        dl->PrimReserve(18, 7);
        ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(c, ImVec2(0.5F, 0.5F), IM_COL32_WHITE);
        for (int k = 0; k < 6; k++) dl->PrimWriteVtx(hex[k], ImVec2((hex[k].x - c.x) / w + 0.5F, (hex[k].y - c.y) / h + 0.5F), IM_COL32_WHITE);
        for (int k = 0; k < 6; k++) {
            dl->PrimWriteIdx(base);
            dl->PrimWriteIdx((ImDrawIdx)(base + 1 + k));
            dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (k + 1) % 6));
        }
        dl->PopTexture();
    }
    dl->AddPolyline(hex, 6, outline, ImDrawFlags_Closed, R > 40.0F ? 2.0F : 1.0F);
    // the name (cell_name: the best split into two lines at a space, right-aligned)
    if (!label || !label[0]) return;
    ImFont *font = ImGui::GetFont();
    f32 h0 = 0.2F * R * (sx < sy ? sx : sy);
    if (h0 < 7.0F) return;
    char a[64], b[64] = "";
    snprintf(a, sizeof a, "%s", label);
    if (strchr(label, ' ')) {
        f32 best = 1e30F;
        for (const char *p = strchr(label, ' '); p; p = strchr(p + 1, ' ')) {
            char l1[64], l2[64];
            snprintf(l1, sizeof l1, "%.*s", (int)(p - label), label), snprintf(l2, sizeof l2, "%s", p + 1);
            f32 w1 = font->CalcTextSizeA(h0, 1e9F, 0, l1).x, w2 = font->CalcTextSizeA(h0, 1e9F, 0, l2).x;
            if ((w1 > w2 ? w1 : w2) < best) best = w1 > w2 ? w1 : w2, memcpy(a, l1, sizeof a), memcpy(b, l2, sizeof b);
        }
    }
    const char *line[2] = { b[0] ? a : NULL, b[0] ? b : a };
    f32 room = 1.5F * R * sx, wmax = 0;
    for (int i = 0; i < 2; i++)
        if (line[i]) {
            f32 lw = font->CalcTextSizeA(h0, 1e9F, 0, line[i]).x;
            wmax = lw > wmax ? lw : wmax;
        }
    f32 th = h0 * (wmax > room ? room / wmax : 1.0F);
    for (int i = 0; i < 2; i++) {
        if (!line[i]) continue;
        f32 lw = font->CalcTextSizeA(th, 1e9F, 0, line[i]).x;
        f32 lx = 0.74F * R * sx - lw, ly = 0.42F * R * sy - th - (i == 0 ? 1.18F * th : 0.0F);
        ImVec2 p(c.x + lx * cr - ly * sr, c.y + lx * sr + ly * cr);
        f32 o = th * 0.09F > 1.0F ? th * 0.09F : 1.0F;
        for (int q = 0; q < 4; q++)
            dl->AddText(font, th, ImVec2(p.x + (q & 1 ? o : -o), p.y + (q & 2 ? o : -o)), IM_COL32(236, 230, 214, 200), line[i]);
        dl->AddText(font, th, p, IM_COL32(24, 22, 28, 255), line[i]);
    }
}

void rect_outline(ImDrawList *dl, ImVec2 o, f32 sx, f32 sy, RmFitRect r, ImU32 col, f32 th)
{
    dl->AddRect(ImVec2(o.x + r.x0 * sx, o.y + r.y0 * sy), ImVec2(o.x + r.x1 * sx, o.y + r.y1 * sy), col, 0.0F, 0, th);
}

const char *method_short(const PortraitInfo *pi)
{
    if (!pi) return "...";
    return portrait_method_name(pi->method);
}

// The fighters: the method and whether the parameters touch it.
void fighter_panel(f32 h)
{
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "filter", S.filter, sizeof S.filter);
    ImGui::BeginChild("fighters", ImVec2(0, h - 34.0F), ImGuiChildFlags_Borders);
    for (s32 i = 0; i < (s32)S.fs.size(); i++) {
        const Fighter &f = S.fs[(size_t)i];
        if (S.filter[0] && !sm_strcasestr(f.label, S.filter) && !sm_strcasestr(f.id, S.filter)) continue;
        Item *it = item_get(S.game, f.kind, 0, false);
        char tabs[24] = "";
        s32 nc = 0;
        bool ft = false;
        for (s32 k = 0; k < S.w->n; k++) {
            const PortraitTweak *t = &S.w->t[k];
            if (t->game != S.game || strcmp(t->id, f.id)) continue;
            if (t->costume < 0) ft = true;
            else nc++;
        }
        if (ft && nc) snprintf(tabs, sizeof tabs, "F+%dc", (int)nc);
        else if (ft) snprintf(tabs, sizeof tabs, "F");
        else if (nc) snprintf(tabs, sizeof tabs, "%dc", (int)nc);
        char line[160];
        snprintf(line, sizeof line, "%-16s %-10s %s", f.label, it->st == 2 ? method_short(&it->found) : it->st == 3 ? "no art" : "...", tabs);
        bool sel = i == S.cur;
        if (tabs[0]) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.6F, 0.95F, 1.0F));
        if (ImGui::Selectable(line, sel)) select_fighter(i, 0);
        if (tabs[0]) ImGui::PopStyleColor();
        if (sel && S.want_scroll) ImGui::SetScrollHereY(0.4F), S.want_scroll = false;
    }
    ImGui::EndChild();
}

// The selected costume's render with the rects, and the crop's handles.
void view_panel(f32 w, f32 h)
{
    const Fighter *f = cur_fighter();
    ImGui::BeginChild("view", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!f) {
        ImGui::TextDisabled("no fighter");
        ImGui::EndChild();
        return;
    }
    Item *it = item_get(S.game, f->kind, S.costume, true);
    if (it->st != 2) {
        ImGui::TextDisabled(it->st == 3 ? "%s costume %d: no render" : "loading %s costume %d...", f->label, (int)S.costume);
        ImGui::EndChild();
        return;
    }
    if (!it->tex_render) it->tex_render = mesh_image_upload(&it->render, true, false);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    f32 W = (f32)it->render.w, H = (f32)it->render.h;
    f32 fit = avail.x / W < avail.y / H ? avail.x / W : avail.y / H;
    f32 s = fit * S.vzoom;
    f32 iw = W * s, ih = H * s;
    ImVec2 o(p0.x + (avail.x - iw) * 0.5F + S.vpanx, p0.y + (avail.y - ih) * 0.5F + S.vpany);
    dl->PushClipRect(p0, ImVec2(p0.x + avail.x, p0.y + avail.y), true);
    // a checker under the render's transparency
    const f32 cs = 16.0F;
    for (f32 y = p0.y; y < p0.y + avail.y; y += cs)
        for (f32 x = p0.x; x < p0.x + avail.x; x += cs) {
            bool odd = ((int)((x - p0.x) / cs) + (int)((y - p0.y) / cs)) & 1;
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cs, y + cs), odd ? IM_COL32(44, 44, 50, 255) : IM_COL32(36, 36, 42, 255));
        }
    dl->AddImage(tex_id(mesh_image_native(it->tex_render)), o, ImVec2(o.x + iw, o.y + ih));
    const PortraitInfo *li = item_layer(it, f);
    bool icon_layer = li && li->method == PORTRAIT_FROM_ICON && !(li->adjust & PORTRAIT_ADJ_RENDER);
    if (S.show_bases) {
        if (it->bases.head_ok) rect_outline(dl, o, iw, ih, it->bases.head, IM_COL32(90, 200, 255, 140), 1.0F);
        if (it->bases.body_ok) rect_outline(dl, o, iw, ih, it->bases.body, IM_COL32(110, 120, 255, 140), 1.0F);
    }
    if (it->found.method == PORTRAIT_REGISTERED || it->found.method == PORTRAIT_FROM_COSTUME0 || it->found.method == PORTRAIT_SILHOUETTE_MAP)
        rect_outline(dl, o, iw, ih, it->found.tmpl, IM_COL32(80, 230, 120, 200), 1.0F);
    if (!icon_layer) rect_outline(dl, o, iw, ih, it->found.crop, IM_COL32(255, 220, 60, 230), 1.5F);
    // the layer's crop: drag, corners, wheel
    RmFitRect C = li && !icon_layer ? li->crop : it->found.crop;
    ImVec2 c0(o.x + C.x0 * iw, o.y + C.y0 * ih), c1(o.x + C.x1 * iw, o.y + C.y1 * ih);
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("canvas", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    bool hov = ImGui::IsItemHovered();
    ImVec2 m = io.MousePos;
    const f32 hs = 7.0F;
    ImVec2 corner[4] = { c0, ImVec2(c1.x, c0.y), ImVec2(c0.x, c1.y), c1 };
    int hc = -1;
    for (int k = 0; k < 4; k++)
        if (fabsf(m.x - corner[k].x) < hs + 2 && fabsf(m.y - corner[k].y) < hs + 2) hc = k;
    bool inside = m.x >= c0.x && m.x <= c1.x && m.y >= c0.y && m.y <= c1.y;
    bool editable = !S.show_found && !icon_layer;
    if (hov && S.drag == 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && editable && (hc >= 0 || inside)) {
        S.drag = hc >= 0 ? 2 : 1, S.drag_m0 = m, S.drag_c0 = C;
    }
    if (hov && S.drag == 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) S.drag = 3, S.drag_m0 = m;
    if (S.drag == 1 || S.drag == 2) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            RmFitRect N = S.drag_c0;
            if (S.drag == 1) {
                f32 dx = (m.x - S.drag_m0.x) / iw, dy = (m.y - S.drag_m0.y) / ih;
                N = RmFitRect{ N.x0 + dx, N.y0 + dy, N.x1 + dx, N.y1 + dy };
            } else {   // about the centre, the aspect kept: the farther of the mouse's two distances
                f32 cx = (N.x0 + N.x1) * 0.5F, cy = (N.y0 + N.y1) * 0.5F, hw = (N.x1 - N.x0) * 0.5F, hh = (N.y1 - N.y0) * 0.5F;
                f32 mx = fabsf((m.x - o.x) / iw - cx), my = fabsf((m.y - o.y) / ih - cy);
                f32 k = hw > 0 && hh > 0 ? (mx / hw > my / hh ? mx / hw : my / hh) : 1.0F;
                if (k < 0.02F) k = 0.02F;
                N = RmFitRect{ cx - hw * k, cy - hh * k, cx + hw * k, cy + hh * k };
            }
            set_final(it, N);
        } else {
            S.drag = 0;
            commit();
        }
    } else if (S.drag == 3) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) S.vpanx += io.MouseDelta.x, S.vpany += io.MouseDelta.y;
        else S.drag = 0;
    }
    if (hov && io.MouseWheel != 0.0F) {
        if (io.KeyCtrl || io.KeySuper) {   // the view
            S.vzoom *= powf(1.15F, io.MouseWheel);
            S.vzoom = S.vzoom < 0.25F ? 0.25F : S.vzoom > 12.0F ? 12.0F : S.vzoom;
        } else if (editable) {   // the crop about its centre
            f32 k = powf(1.0F / 1.06F, io.MouseWheel);
            f32 cx = (C.x0 + C.x1) * 0.5F, cy = (C.y0 + C.y1) * 0.5F, hw = (C.x1 - C.x0) * 0.5F * k, hh = (C.y1 - C.y0) * 0.5F * k;
            set_final(it, RmFitRect{ cx - hw, cy - hh, cx + hw, cy + hh });
            commit();
        }
    }
    ImU32 mc = S.show_found ? IM_COL32(255, 220, 60, 255) : IM_COL32(255, 80, 220, 255);
    if (!icon_layer) {
        dl->AddRect(c0, c1, mc, 0.0F, 0, 2.5F);
        if (editable)
            for (int k = 0; k < 4; k++)
                dl->AddRectFilled(ImVec2(corner[k].x - hs * 0.5F, corner[k].y - hs * 0.5F), ImVec2(corner[k].x + hs * 0.5F, corner[k].y + hs * 0.5F),
                                  hc == k ? IM_COL32_WHITE : mc);
    }
    dl->PopClipRect();
    // the legend
    ImGui::SetCursorScreenPos(ImVec2(p0.x + 6, p0.y + 4));
    ImGui::TextColored(ImVec4(0.3F, 0.9F, 0.45F, 1), "portrait");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.86F, 0.24F, 1), "found");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.31F, 0.86F, 1), "layer");
    ImGui::SameLine();
    ImGui::TextDisabled("%s c%d  %ux%u  %s%s%s%s", f->label, (int)S.costume, (unsigned)it->found.render_w, (unsigned)it->found.render_h,
                        method_short(&it->found), it->found.flip ? "  mirrored" : "", icon_layer ? "  (the icon's art: an anchor or rect crops the CSP)" : "",
                        S.show_found ? "  [found]" : "");
    ImGui::EndChild();
}

// The game's roster as cells under the working parameters.
void roster_panel(f32 w, f32 h)
{
    ImGui::BeginChild("roster", ImVec2(w, h), ImGuiChildFlags_Borders);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    f32 avail = ImGui::GetContentRegionAvail().x;
    const f32 R = 46.0F, dx = 2.0F * R * CSS_LAT_SX * 0.9F * 0.866F + 4.0F, dy = R * CSS_LAT_SY * 1.4F;
    s32 cols = (s32)((avail - R) / dx);
    if (cols < 1) cols = 1;
    s32 n = (s32)S.fs.size(), rows = (n + cols - 1) / cols;
    ImGui::Dummy(ImVec2(avail, rows * dy + R));
    f32 top = ImGui::GetWindowPos().y, bottom = top + ImGui::GetWindowHeight();
    for (s32 i = 0; i < n; i++) {
        const Fighter &f = S.fs[(size_t)i];
        s32 r = i / cols, c = i % cols;
        ImVec2 cc(p0.x + R + c * dx + (r & 1 ? dx * 0.5F : 0.0F), p0.y + R + r * dy);
        if (cc.y + R < top || cc.y - R > bottom) continue;   // off screen: not asked for
        Item *it = item_get(S.game, f.kind, 0, false);
        item_layer(it, &f);
        bool sel = i == S.cur;
        draw_cell(dl, cc, R, it->st == 2 ? it->tex_layer : NULL, f.label, sel ? IM_COL32(255, 80, 220, 255) : IM_COL32(150, 150, 165, 200));
        if (ImGui::IsMouseHoveringRect(ImVec2(cc.x - R * 0.8F, cc.y - R * 0.8F), ImVec2(cc.x + R * 0.8F, cc.y + R * 0.8F)) && ImGui::IsWindowHovered()) {
            ImGui::SetTooltip("%s (%s)  %s", f.label, f.id, it->st == 2 ? portrait_method_name(it->found.method) : "...");
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) select_fighter(i, 0);
        }
    }
    ImGui::EndChild();
}

bool slider(const char *label, f32 *v, f32 lo, f32 hi, const char *fmt)
{
    ImGui::SetNextItemWidth(170);
    bool ch = ImGui::SliderFloat(label, v, lo, hi, fmt);
    if (ch) *v = portrait_q(*v), S.edited = true;
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    return ch;
}

void controls_panel(f32 w)
{
    const Fighter *f = cur_fighter();
    ImGui::SeparatorText("cell");
    if (f) {   // the selected costume's cell, and under the lens
        Item *it = item_get(S.game, f->kind, S.costume, true);
        item_layer(it, f);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        const f32 R1 = 58.0F, R2 = R1 * CSS_LENS_MAG;
        ImGui::Dummy(ImVec2(w, 2.0F * R2 + 8.0F));
        dl->AddRectFilled(p, ImVec2(p.x + w - 8.0F, p.y + 2.0F * R2 + 8.0F), IM_COL32(18, 16, 24, 255), 6.0F);
        draw_cell(dl, ImVec2(p.x + R1 + 14.0F, p.y + R2 + 4.0F), R1, it->st == 2 ? it->tex_layer : NULL, f->label, IM_COL32(170, 170, 180, 220));
        draw_cell(dl, ImVec2(p.x + 2.0F * R1 + R2 + 34.0F, p.y + R2 + 4.0F), R2, it->st == 2 ? it->tex_layer : NULL, f->label, IM_COL32(255, 255, 255, 230));
        ImGui::TextDisabled("at rest | under the lens (x%.1f)", (double)CSS_LENS_MAG);
    }
    ImGui::SeparatorText("globals (every fighter)");
    {
        PortraitParams *p = S.w;
        f32 z = p->zoom, oy = p->offset_y;
        if (slider("zoom##all", &z, 0.3F, 2.5F, "all games zoom %.3f")) p->zoom = z < PORTRAIT_ZOOM_MIN ? PORTRAIT_ZOOM_MIN : z;
        if (slider("offset##all", &oy, -1.0F, 1.5F, "all games offset y %.3f")) p->offset_y = oy;
        f32 gz = p->game_zoom[S.game], go = p->game_offset_y[S.game];
        char l1[48], l2[48];
        snprintf(l1, sizeof l1, "%s zoom %%.3f", kManifestGameKeys[S.game]);
        snprintf(l2, sizeof l2, "%s offset y %%.3f", kManifestGameKeys[S.game]);
        if (slider("zoom##game", &gz, 0.3F, 2.5F, l1)) p->game_zoom[S.game] = gz < PORTRAIT_ZOOM_MIN ? PORTRAIT_ZOOM_MIN : gz;
        if (slider("offset##game", &go, -1.0F, 1.5F, l2)) p->game_offset_y[S.game] = go;
        if (ImGui::Button("more upper body")) {   // a starting point: zoomed out, the crop moved down
            p->game_zoom[S.game] = 0.75F, p->game_offset_y[S.game] = 0.3F;
            commit();
        }
        ImGui::SameLine();
        if (ImGui::Button("reset globals")) {
            p->zoom = 1.0F, p->offset_y = 0.0F, p->game_zoom[S.game] = 1.0F, p->game_offset_y[S.game] = 0.0F;
            commit();
        }
    }
    if (!f) return;
    ImGui::SeparatorText("fighter");
    ImGui::Text("%s  (%s)", f->label, f->id);
    if (f->ncost > 1) {
        ImGui::SetNextItemWidth(170);
        s32 c = S.costume;
        if (ImGui::SliderInt("costume", &c, 0, f->ncost - 1)) S.costume = c;
    }
    ImGui::Checkbox("this costume only", &S.scope_costume);
    ImGui::SameLine();
    ImGui::TextDisabled(S.scope_costume ? "(table c%d)" : "(every costume)", (int)S.costume);
    const PortraitTweak *ft = portrait_params_find(S.w, S.game, f->id, S.scope_costume ? S.costume : -1);
    PortraitAdjust a = portrait_params_resolve(S.w, S.game, f->id, S.costume);
    PortraitTweak cur;
    memset(&cur, 0, sizeof cur);
    if (ft) cur = *ft;
    else cur.zoom = 1.0F;
    // the anchor
    int an = (cur.set & PT_ANCHOR) ? cur.anchor : PORTRAIT_ANCHOR_FACE;
    ImGui::SetNextItemWidth(170);
    if (ImGui::Combo("anchor", &an, "face (found)\0head (head rule)\0body (centred)\0")) {
        PortraitTweak *t = edit_table();
        if (t) {
            t->anchor = (u8)an;
            if (an == PORTRAIT_ANCHOR_FACE) t->set &= (u8)~PT_ANCHOR;
            else t->set |= PT_ANCHOR;
            t->set &= (u8)~(PT_OFFSET | PT_ZOOM);   // (relative to the old anchor: meaningless now)
            portrait_tweak_normalize(t);
            commit();
        }
    }
    // pinned: the crop as an explicit rect
    bool pinned = a.rect != 0;
    if (ImGui::Checkbox("pin as rect", &pinned)) {
        Item *it = item_get(S.game, f->kind, S.costume, true);
        const PortraitInfo *li = item_layer(it, f);
        PortraitTweak *t = edit_table();
        if (t && li) {
            RmFitRect C = li->crop;
            if (pinned) {
                t->set |= PT_RECT;   // (set_final then fills it from the crop as it is)
                portrait_rect_to(C, t->rect);
                portrait_tweak_normalize(t);
                set_final(it, C);
            } else {
                t->set &= (u8)~PT_RECT;
                portrait_tweak_normalize(t);
                set_final(it, C);
            }
            commit();
        }
    }
    bool g = a.globals;
    if (ImGui::Checkbox("globals apply", &g)) {
        PortraitTweak *t = edit_table();
        if (t) t->globals = g, t->set |= PT_GLOBALS, portrait_tweak_normalize(t), commit();
    }
    if (cur.set & PT_GLOBALS) {
        ImGui::SameLine();
        if (ImGui::SmallButton("default")) {
            PortraitTweak *t = edit_table();
            if (t) t->set &= (u8)~PT_GLOBALS, portrait_tweak_normalize(t), commit();
        }
    }
    // the numbers
    if (cur.set & PT_RECT) {
        f32 r[3] = { cur.rect[0], cur.rect[1], cur.rect[2] };
        ImGui::SetNextItemWidth(220);
        if (ImGui::DragFloat3("rect cx cy h", r, 0.002F, -1.0F, 2.0F, "%.4f")) {
            PortraitTweak *t = edit_table();
            if (t) memcpy(t->rect, r, sizeof r), portrait_tweak_normalize(t), S.edited = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    } else {
        f32 off[2] = { cur.off[0], cur.off[1] }, z = cur.zoom;
        ImGui::SetNextItemWidth(220);
        if (ImGui::DragFloat2("offset x y", off, 0.002F, -3.0F, 3.0F, "%.4f")) {
            PortraitTweak *t = edit_table();
            if (t) t->off[0] = off[0], t->off[1] = off[1], t->set |= PT_OFFSET, portrait_tweak_normalize(t), S.edited = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::SetNextItemWidth(220);
        if (ImGui::DragFloat("zoom", &z, 0.002F, PORTRAIT_ZOOM_MIN, PORTRAIT_ZOOM_MAX, "%.4f")) {
            PortraitTweak *t = edit_table();
            if (t) t->zoom = z, t->set |= PT_ZOOM, portrait_tweak_normalize(t), S.edited = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    }
    if (ImGui::Button(S.scope_costume ? "reset this costume" : "reset fighter")) {
        PortraitTweak *t = edit_table();
        if (t) t->set = 0, portrait_tweak_normalize(t), commit();
    }
    ImGui::SameLine();
    ImGui::Checkbox("show found (F)", &S.show_found);
    ImGui::SameLine();
    ImGui::Checkbox("bases", &S.show_bases);
    if (!S.scope_costume) {
        const PortraitTweak *ct = portrait_params_find(S.w, S.game, f->id, S.costume);
        if (ct && S.costume >= 0 && (ct->set & (PT_RECT | PT_OFFSET | PT_ZOOM | PT_ANCHOR)))
            ImGui::TextColored(ImVec4(1, 0.7F, 0.3F, 1), "costume %d's own table overrides some of these", (int)S.costume);
    }
    ImGui::TextDisabled("adjust: %s anchor, %s, zoom %.3f, offset %.3f %.3f%s", kPortraitAnchorNames[a.anchor], a.rect ? "rect" : "no rect", (double)a.zoom,
                        (double)a.dx, (double)a.dy, a.globals ? ", globals on" : ", globals off");
}

void file_bar()
{
    ImGui::SeparatorText("file");
    ImGui::BeginDisabled(!dirty());
    if (ImGui::Button("save (ctrl+S)")) save();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.ucur <= 0);
    if (ImGui::Button("undo")) undo_go(S.ucur - 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.ucur + 1 >= S.nundo);
    if (ImGui::Button("redo")) undo_go(S.ucur + 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty());
    if (ImGui::Button("revert")) *S.w = *S.saved, commit();
    ImGui::EndDisabled();
    ImGui::TextDisabled("%s%s", S.path, dirty() ? "  (unsaved)" : "");
    if (ImGui::CollapsingHeader("the file as it would be saved")) {
        char *text = portrait_params_write(S.w);
        if (text) ImGui::TextUnformatted(text);
        free(text);
    }
}

void keys()
{
    ImGuiIO &io = ImGui::GetIO();
    bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) undo_go(io.KeyShift ? S.ucur + 1 : S.ucur - 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) undo_go(S.ucur + 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) save();
    if (io.WantTextInput) return;
    if (!ctrl) S.show_found = ImGui::IsKeyDown(ImGuiKey_F) || (S.show_found && !ImGui::IsKeyReleased(ImGuiKey_F));
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) select_fighter(S.cur + 1, 0);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) select_fighter(S.cur - 1, 0);
    const Fighter *f = cur_fighter();
    if (f && ImGui::IsKeyPressed(ImGuiKey_RightBracket)) S.costume = (S.costume + 1) % f->ncost;
    if (f && ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) S.costume = (S.costume + f->ncost - 1) % f->ncost;
}

void apply_args()
{
    if (!S.args_pending || S.fs.empty()) return;
    S.args_pending = false;
    if (S.arg_fighter[0])
        for (s32 i = 0; i < (s32)S.fs.size(); i++)
            if (!strcasecmp(S.fs[(size_t)i].id, S.arg_fighter) || !strcasecmp(S.fs[(size_t)i].label, S.arg_fighter)) select_fighter(i, S.args.costume);
}

// Forget items nobody asked for in a while (the roster's off-screen renders), keeping the memory bounded.
void items_trim()
{
    if (S.items.size() < 160) return;
    std::vector<Item *> keep;
    for (Item *it : S.items) {
        if (it->st != 1 && it->seen + 600 < S.frame) item_free(it);
        else keep.push_back(it);
    }
    S.items.swap(keep);
}

} // namespace

extern "C" void portraitstudio_open(const PortraitStudioEnv *env, const PortraitStudioArgs *args)
{
    if (!S.inited) {
        S.inited = true;
        S.w = (PortraitParams *)malloc(sizeof(PortraitParams));
        S.saved = (PortraitParams *)malloc(sizeof(PortraitParams));
        portrait_params_default(S.w);
        S.vzoom = 1.0F;
        S.cur = -1;
        S.ucur = -1;
        S.game = -1;
    }
    S.env = *env;
    snprintf(S.path, sizeof S.path, "%s", env->path ? env->path : "data/css/portraits.toml");
    char err[256] = "";
    if (portrait_params_load(S.w, S.path, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "%s: %s (the parameters in use instead; a save overwrites it)", S.path, err);
        *S.w = *portrait_params_current();
        portrait_params_default(S.saved);
    } else {
        *S.saved = *S.w;
        snprintf(S.status, sizeof S.status, "%s: %d fighter and costume tables", S.path, (int)S.w->n);
    }
    for (s32 i = 0; i < S.nundo; i++) free(S.undo[i]);
    S.nundo = 0, S.ucur = -1;
    undo_push();
    S.open = true;
    build_games();
    s32 g = S.ngames ? S.games[0] : -1;
    for (s32 i = 0; i < S.ngames; i++)
        if (S.games[i] == MGAME_ULTIMATE) g = S.games[i];
    for (s32 i = 0; args && args->game && i < S.ngames; i++)
        if (!strcmp(kManifestGameKeys[S.games[i]], args->game)) g = S.games[i];
    if (args) {
        S.args = *args;
        snprintf(S.arg_fighter, sizeof S.arg_fighter, "%s", args->fighter ? args->fighter : "");
        S.args.fighter = NULL;
        S.args_pending = true;
    }
    if (g < 0) {
        snprintf(S.status, sizeof S.status, "no game with derived portraits is open (Melee, Brawl, Smash 4, Ultimate)");
        return;
    }
    S.game = -1;
    switch_game(g);
    apply_args();
}

extern "C" void portraitstudio_close(void) { S.open = false; }

extern "C" bool portraitstudio_is_open(void) { return S.open; }

extern "C" bool portraitstudio_busy(void)
{
    if (!S.open) return false;
    if (S.job || S.args_pending || S.frame < 4) return true;   // (the first frames ask for what is shown)
    s32 n = 0;
    for (Item *it : S.items) n += it->st < 2 && it->seen + 1 >= S.frame;
    return n > 0;
}

extern "C" void portraitstudio_shutdown(void)
{
    if (!S.inited) return;
    items_clear();
    for (s32 i = 0; i < S.nundo; i++) free(S.undo[i]);
    S.nundo = 0;
    free(S.w), free(S.saved);
    S.w = S.saved = NULL;
    S.inited = S.open = false;
}

extern "C" void portraitstudio_frame(void)
{
    if (!S.open) return;
    S.frame++;
    pump();
    apply_args();
    items_trim();
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::SetNextWindowBgAlpha(1.0F);
    ImGui::Begin("Portrait studio", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                              ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("PORTRAIT STUDIO");
    for (s32 i = 0; i < S.ngames; i++) {
        ImGui::SameLine();
        if (ImGui::RadioButton(kManifestGameKeys[S.games[i]], S.game == S.games[i])) switch_game(S.games[i]);
    }
    if (S.job) ImGui::SameLine(), ImGui::TextColored(ImVec4(1, 0.85F, 0.3F, 1), "loading...");
    ImGui::SameLine(io.DisplaySize.x - 70);
    if (ImGui::Button("close")) portraitstudio_close();
    ImGui::TextColored(ImVec4(0.6F, 0.85F, 1, 1), "%s", S.status);
    if (S.game < 0 || S.fs.empty() || !S.w) {
        ImGui::End();
        return;
    }
    keys();
    f32 top = ImGui::GetCursorPosY(), H = io.DisplaySize.y - top - 8.0F;
    f32 left = 300.0F, right = 420.0F, mid = io.DisplaySize.x - left - right - 32.0F;
    ImGui::BeginChild("leftcol", ImVec2(left, H));
    fighter_panel(H);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("center", ImVec2(mid, H));
    view_panel(mid, H * 0.6F);
    roster_panel(mid, H * 0.4F - 6.0F);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("rightcol", ImVec2(right, H));
    controls_panel(right - 16.0F);
    file_bar();
    ImGui::EndChild();
    ImGui::End();
}

#else // !SM_IMGUI

extern "C" void portraitstudio_open(const PortraitStudioEnv *, const PortraitStudioArgs *) {}
extern "C" void portraitstudio_close(void) {}
extern "C" bool portraitstudio_is_open(void) { return false; }
extern "C" void portraitstudio_frame(void) {}
extern "C" bool portraitstudio_busy(void) { return false; }
extern "C" void portraitstudio_shutdown(void) {}

#endif
