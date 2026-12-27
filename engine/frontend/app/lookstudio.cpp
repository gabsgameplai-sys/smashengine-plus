// lookstudio.cpp — the look studio (studio.h; FRONTEND §3.13 "The look studio"; research/ui/look_studio.md): every
// knob between a fighter's baked layers and the select screen's pixels (css/look.h) in one window, in the app's Dear
// ImGui frame, in the other studios' manner. Two stages, drawn at the window's own resolution behind the controls:
//   1 lineup  the original twelve of every game (a row each) as the grid draws a cell, or as each bake's full portrait
//             with its alpha, over the live background (any preset), a neutral grey, black or a checkerboard, or the
//             backdrop alone: how the composite and the background meet;
//   2 select  the select screen itself (cssview_frame, the real path) on a copy of the content whose roster keeps only
//             those twelve per game, at the full roster's cell size (the lattice is the full one: nothing is
//             enlarged), with the players' hexagons and the Random button: P1's cursor follows the mouse (the lens),
//             a click locks P1 in or out, P2 can stay locked in; "whole roster" ($SM_LOOK_WHOLE=1) shows every fighter of
//             every open game on the unfiltered content instead (select stage only);
//   3 in-match  a live match of one game on its reference stage (Battlefield; Dream Land for SSB64), four of its twelve at a
//             time standing, drawn by the real match renderer (the app's own local session, main.c), with the same
//             fighters' portraits in a column beside it: the game look in the match and in the portraits side by side.
// The fighters (the "Fighters" section, $SM_LOOK_SET for screenshots): the original twelve by default, the skin set
// (kSkin: the faces and arms to judge skin by), or a free pick of twelve; "the twelve" below means whichever is shown.
// The game look (meshlook.h, [game.<game>] in the look file): a tab per game of sliders (the grade, the light, the game's
// own: Ultimate's LUT, Smash 4's time of day) that reach that game's fighters in every match and its game-lit portraits;
// live in all three stages.
// The controls: the look's keys by pipeline stage (bake light, portrait grade, the CSS composite, the hex tile, the
// name, the panels), each with its help, its value as the screen uses it (a key the file doesn't set shows the value
// it falls back to) and a reset per group; the background (its preset and a few of its own parameters); a loupe (L)
// that magnifies the frame's pixels under the mouse; undo / redo; A/B (the look file against the edits: the SAVED view
// is a still captured with the look file, so the swap is a texture swap, ab_* below); save, copy as TOML, revert. Keys:
// ctrl+Z / ctrl+shift+Z (ctrl+Y), ctrl+S, 1 / 2 the stages, B the A/B (hold: SAVED while held; tap: toggle), L the
// loupe, Tab hides the controls. Presentation tooling: nothing here reaches the session, the sim or netplay.
extern "C" {
#include "bakedart.h"
#include "bakeport.h"
#include "bg.h"
#include "css_int.h"
#include "csslattice.h"
#include "cssview.h"
#include "fsession.h"
#include "look.h"
#include "manifest.h"
#include "gfx.h"
#include "mesh.h"
#include "models.h"
#include "studio.h"
#include "ui_render.h"
BgParams *cssview_bg_params(void);
void cssview_set_bg_name(const char *name);
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "imgui.h"
#include "sm_assets.h"   // sm_hash64

namespace {

#define MAX_UNDO 96
#define KEEP_LAYERS ((size_t)1280 << 20)   // the decoded bakes kept for a fast re-composite (about 16 MB each)

ImTextureID tex_id(uintptr_t gl) { return (ImTextureID)(gl ? gl : mesh_blank_native()); }

// The original twelve (SSB64's roster), by the manifest's canonical id, in its select screen's order.
const char *const kTwelve[CSSV_LINEUP_COLS] = { "mario", "donkey_kong", "link", "samus", "yoshi", "kirby",
                                                "fox", "pikachu", "luigi", "ness", "captain_falcon", "jigglypuff" };
// The skin set: the fighters with the most visible skin (faces, arms) in the games that have them, for the per-game
// skin shading (research/sm4sh/graphics.md, research/ultimate/graphics.md); a game without one leaves its column empty.
const char *const kSkin[CSSV_LINEUP_COLS] = { "peach", "zelda", "marth", "link", "captain_falcon", "roy",
                                              "ike", "zero_suit_samus", "lucina", "robin", "wii_fit_trainer", "little_mac" };
const char *const kGameLabel[MGAME_COUNT] = { "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };
enum { SET_TWELVE, SET_SKIN, SET_CUSTOM };

enum { STAGE_LINEUP, STAGE_SELECT, STAGE_MATCH };

struct LS {
    bool inited, open;
    LookStudioEnv env;
    char path[1024];
    CssLook work, saved;           // the edits, the file
    std::vector<CssLook> undo;
    s32 ucur;
    // A/B (ab_* below): SAVED, the look file's picture, against EDITED, the live view with the edits
    bool ab_saved;                 // SAVED on screen now
    bool ab_latch;                 // what a release goes back to (a tap toggles it; a hold shows SAVED only while held)
    s32 ab_down;                   // 0 up, 1 held by the key, 2 by the button
    u64 ab_down_ns;
    MeshTarget *st, *ht;           // the SAVED still; the hold (the edits' last frame, shown while the saved look draws offscreen)
    u64 st_view;                   // the view the still shows (view_key)
    bool st_ok;
    s32 cap;                       // CAP_*: making the still
    u64 cap_frame, cap_ns, cap_view;
    CssLook cap_work;              // the edits when it started (an edit meanwhile abandons it)
    u64 view, view_since;          // this frame's view_key, the frame it last changed
    CssLook work_seen;             // the edits as last seen, the frame they last changed (a knob being dragged: no still made)
    u64 work_since;
    MeshTarget *shown;             // the target on screen this frame (the loupe's)
    // ($SM_LOOK_AB_BENCH=N: N frames of timed swaps once everything is in, logged)
    s32 bench_n, bench_i;
    bool bench_flip;
    u64 bench_prev_ns;
    s32 bench_prev_mode;           // the previous frame's: -1 none, 0 EDITED, 1 SAVED, 2 a swap frame
    f64 bench_sum[3];
    s32 bench_cnt[3];
    f64 bench_max[3];
    s32 stage;
    bool panel;                    // the controls shown (Tab)
    // the fighters shown (SET_*: the original twelve by default, the skin set, or a free pick of twelve manifest ids)
    s32 set;
    char custom[CSSV_LINEUP_COLS][48];
    // the set per game: content cells (-1 none), the games that have any
    s32 cells[MGAME_COUNT][CSSV_LINEUP_COLS];
    bool has[MGAME_COUNT];
    // stage 1
    s32 art, backdrop;
    f32 grey, colour, size;
    bool portraits, graded;
    // stage 2: the filtered copy and the session the view reads
    SessionContent *sc;
    FSession *fs;
    bool packed, p2_locked, p1_locked;
    bool whole;                    // the select stage shows the full roster (the copy filters nothing)
    s32 p1_cell;
    bool mouse_moved;
    // the game look's tab, stage 3: the page of four, full portraits or cells, the match running (game, page)
    s32 look_game, want_tab, page;
    bool match_full;
    bool m_on;
    s32 m_game, m_page;
    u64 m_tried;                   // the frame of the last start (a failed start is retried a second later)
    // the frame
    MeshTarget *t;
    // the loupe
    bool loupe;
    f32 zoom, loupe_size;
    // the background presets
    char presets[64][64];
    s32 npreset, sel;
    char save_as[64];
    bool keep;
    char status[400];
    u64 frame;
    LookStudioArgs args;
    char arg_view[16], arg_game[16], arg_fighter[48];
    // the portrait light's controls: the grade's game tab (or every game side by side), the arrangement last loaded,
    // the headers to open on the first frames ($SM_LOOK_OPEN, screenshots)
    s32 grade_game, grade_want, arrangement;
    bool grade_all;
    char open_groups[64];
};
LS S;

// --- the look: undo, A/B, the file ---------------------------------------------------------------------------------

void undo_push()
{
    if (S.ucur >= 0 && S.ucur < (s32)S.undo.size() && css_look_equal(&S.undo[(size_t)S.ucur], &S.work)) return;
    while ((s32)S.undo.size() > S.ucur + 1) S.undo.pop_back();
    if (S.undo.size() == MAX_UNDO) S.undo.erase(S.undo.begin());
    S.undo.push_back(S.work);
    S.ucur = (s32)S.undo.size() - 1;
}

void undo_go(s32 to)
{
    if (to < 0 || to >= (s32)S.undo.size()) return;
    S.ucur = to;
    S.work = S.undo[(size_t)to];
}

bool dirty() { return !css_look_equal(&S.work, &S.saved); }

// --- A/B -------------------------------------------------------------------------------------------------------------
// SAVED is a still: the view drawn with the look file into a target of its own (S.st), shown in place of the live view,
// so a swap costs a texture swap, never a re-composite (the look's keys are composite-time: bakedart re-composites every
// portrait for a new look). The still is taken
//   - while there are no unsaved edits: every settled frame IS the saved look's picture, so the frame's target is kept
//     as the still (a pointer swap; the next frame draws into the other one). Opening, saving and reverting land here.
//   - with edits, when the view changed (view_key: the stage, the fighters, the lineup's options, the window, the
//     background...) and it and the edits have rested 30 frames, or at once when SAVED is asked for: the edits' last frame is held on screen
//     (S.ht) while the stage draws with the look file offscreen until its portraits are composited, then kept as the still,
//     and the edits composited back (still held) - CAP_SAVED, CAP_BACK. An edit or a view change meanwhile abandons it.
// A stale still is never shown as SAVED: the live view dimmed, "SAVED (updating)". Stage 3's match is live in both: its
// game look is switched for the next frame's match (cheap: the match renderer reads it per draw); its portrait column is
// the still.
enum { CAP_NONE, CAP_SAVED, CAP_BACK };
#define AB_TAP_NS 250000000ull     // a press shorter than this toggles; longer shows SAVED while held
#define AB_REST 30                 // frames a changed view rests before the still is made again (with edits)

void ab_press(s32 src)
{
    if (S.ab_down) return;
    S.ab_down = src, S.ab_down_ns = SDL_GetTicksNS();
    S.ab_saved = !S.ab_latch;
}

void ab_release(s32 src)
{
    if (S.ab_down != src) return;
    S.ab_down = 0;
    if (SDL_GetTicksNS() - S.ab_down_ns < AB_TAP_NS) S.ab_latch = S.ab_saved;   // a tap: it stays
    else S.ab_saved = S.ab_latch;                                                 // a hold: back
}

// An edit puts the edits on screen.
void ab_edited() { S.ab_saved = S.ab_latch = false, S.ab_down = 0; }

// What the picture depends on besides the look (a change makes the still stale).
u64 view_key(u32 fw, u32 fh, bool panel)
{
    struct {
        s32 stage, set, art, backdrop, page, look_game, p1;
        f32 grey, colour, size;
        u32 fw, fh;
        u8 panel, portraits, graded, whole, packed, p1l, p2l, full;
    } k;
    memset(&k, 0, sizeof k);
    k.stage = S.stage, k.set = S.set, k.fw = fw, k.fh = fh;
    if (S.stage == STAGE_LINEUP) {
        k.art = S.art, k.backdrop = S.backdrop, k.grey = S.grey, k.colour = S.colour, k.size = S.size;
        k.portraits = S.portraits, k.graded = S.graded, k.panel = panel;
    } else if (S.stage == STAGE_SELECT) {   // (P1's cursor isn't: the still keeps it where it was; a lock is)
        k.whole = S.whole, k.packed = S.packed, k.p1l = S.p1_locked, k.p2l = S.p2_locked, k.p1 = S.p1_locked ? S.p1_cell : -1;
    } else {
        k.page = S.page, k.look_game = S.look_game, k.full = S.match_full, k.panel = panel;
    }
    u64 h = sm_hash64(&k, sizeof k, 0x6c6f6f6b6162ull);
    if (S.set == SET_CUSTOM) h = sm_hash64(S.custom, sizeof S.custom, h);
    const char *bg = css_bg_get();
    if (bg) h = sm_hash64(bg, strlen(bg), h);
    if (const BgParams *p = cssview_bg_params()) h = sm_hash64(p, sizeof *p, h);
    return h;
}

bool ab_settled() { return S.frame >= 12 && bakedart_pending() == 0 && models_portraits_pending(S.env.models) == 0; }
bool ab_fresh() { return S.st_ok && S.st && S.st_view == S.view; }

// After the stage is drawn into S.t: the still kept or made, and the target to show for EDITED.
MeshTarget *ab_after_draw(bool dirt)
{
    const bool settled = ab_settled();
    const f64 ms = (f64)(SDL_GetTicksNS() - S.cap_ns) * 1e-6;
    switch (S.cap) {
    case CAP_NONE:
        if (!dirt) {   // the frame is the saved look's: kept as the still
            if (!settled || !S.t) return S.t;
            std::swap(S.t, S.st);
            S.st_view = S.view, S.st_ok = true;
            return S.st;
        }
        if (!ab_fresh() && settled && S.t && (S.ab_saved || (S.frame >= S.view_since + AB_REST && S.frame >= S.work_since + AB_REST))) {
            std::swap(S.t, S.ht);   // (the edits' frame held)
            S.cap = CAP_SAVED, S.cap_frame = S.frame, S.cap_ns = SDL_GetTicksNS(), S.cap_view = S.view, S.cap_work = S.work;
            return S.ht;
        }
        return S.t;
    case CAP_SAVED:
        if (!dirt || S.view != S.cap_view || !css_look_equal(&S.work, &S.cap_work)) {
            SDL_Log("lookstudio: A/B: the saved still abandoned after %d frames (%s)", (int)(S.frame - S.cap_frame),
                    !dirt ? "no edits now" : S.view != S.cap_view ? "the view changed" : "an edit");
            S.cap = CAP_BACK, S.cap_frame = S.frame;
            return S.ht;
        }
        if (settled && S.frame >= S.cap_frame + 3 && S.t) {
            std::swap(S.t, S.st);
            S.st_view = S.view, S.st_ok = true;
            SDL_Log("lookstudio: A/B: the saved still made: %d frames, %.0f ms (the saved look composited offscreen)",
                    (int)(S.frame - S.cap_frame), ms);
            S.cap = CAP_BACK, S.cap_frame = S.frame, S.cap_ns = SDL_GetTicksNS();
        }
        return S.ht;
    default:   // CAP_BACK: the edits composited again, the hold shown meanwhile
        if (!settled || S.frame < S.cap_frame + 3) return S.ht;
        SDL_Log("lookstudio: A/B: the edits back: %d frames, %.0f ms", (int)(S.frame - S.cap_frame), ms);
        S.cap = CAP_NONE;
        return S.t;
    }
}

// The on-screen label and button (top middle of the view; there with the controls hidden too).
void ab_overlay(bool dirt, f32 view_w)
{
    const bool fresh = ab_fresh();
    ImGui::SetNextWindowPos(ImVec2(view_w * 0.5F, 6.0F), ImGuiCond_Always, ImVec2(0.5F, 0.0F));   // (top middle of the view)
    ImGui::SetNextWindowBgAlpha(0.72F);
    const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    if (ImGui::Begin("##lookab", NULL, fl)) {
        const bool sv = S.ab_saved;
        const ImVec4 col = sv ? ImVec4(0.85F, 0.52F, 0.08F, 1) : ImVec4(0.12F, 0.45F, 0.75F, 1);
        ImGui::PushStyleColor(ImGuiCol_Button, col);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(col.x * 1.15F, col.y * 1.15F, col.z * 1.15F, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(col.x * 0.8F, col.y * 0.8F, col.z * 0.8F, 1));
        ImGui::SetWindowFontScale(1.6F);
        const char *what = !sv ? "EDITED" : (dirt && !fresh) ? "SAVED (updating)" : "SAVED";
        char label[64];
        snprintf(label, sizeof label, "%s##ab", what);
        ImGui::Button(label, ImVec2(250.0F, 0.0F));
        if (ImGui::IsItemActivated()) ab_press(2);
        if (ImGui::IsItemDeactivated()) ab_release(2);
        ImGui::SetWindowFontScale(1.0F);
        ImGui::PopStyleColor(3);
        if (!dirt) ImGui::TextColored(ImVec4(0.7F, 1, 0.7F, 1), "no unsaved edits: SAVED and EDITED are the same");
        else if (sv && !fresh) ImGui::TextColored(ImVec4(1, 0.8F, 0.3F, 1), "drawing the saved look... (the edits dimmed meanwhile)");
        else if (S.cap != CAP_NONE) ImGui::TextDisabled("updating the saved picture");
        else if (sv) ImGui::TextDisabled("the look file (a still of this view; the edits are kept)");
        else ImGui::TextDisabled("your edits (unsaved)");
        ImGui::TextDisabled("B or this button: hold for SAVED, tap to toggle");
    }
    ImGui::End();
}

// $SM_LOOK_AB_BENCH: once everything is in, N frames that swap every 10th, each frame's time (the next frame's start
// minus its start: CPU and GPU with --vsync 0) kept by what it showed: EDITED, SAVED, or the frame that swapped.
void ab_bench(bool swapped)
{
    const u64 now = SDL_GetTicksNS();
    if (S.bench_prev_mode >= 0) {
        const f64 ms = (f64)(now - S.bench_prev_ns) * 1e-6;
        const s32 m = S.bench_prev_mode;
        S.bench_sum[m] += ms, S.bench_cnt[m]++;
        if (ms > S.bench_max[m]) S.bench_max[m] = ms;
    }
    S.bench_prev_ns = now;
    if (S.bench_i >= S.bench_n) {
        S.bench_prev_mode = -1;
        static const char *const kMode[3] = { "EDITED", "SAVED", "swap frames" };
        for (s32 m = 0; m < 3; m++)
            SDL_Log("lookstudio: A/B bench: %-11s %3d frames, %.2f ms mean, %.2f ms max", kMode[m], (int)S.bench_cnt[m],
                    S.bench_cnt[m] ? S.bench_sum[m] / S.bench_cnt[m] : 0.0, S.bench_max[m]);
        S.bench_n = 0;
        return;
    }
    S.bench_prev_mode = swapped ? 2 : S.ab_saved ? 1 : 0;
    S.bench_i++;
    S.bench_flip = S.bench_i % 10 == 0;   // (a tap, the next frame)
}

void save()
{
    char err[256] = "";
    if (css_look_save(&S.work, S.path, err, sizeof err)) {
        S.saved = S.work;
        snprintf(S.status, sizeof S.status, "saved %s", S.path);
    } else {
        snprintf(S.status, sizeof S.status, "save failed: %s", err);
    }
}

void copy_toml()
{
    char *t = css_look_write(&S.work);
    if (t && SDL_SetClipboardText(t)) snprintf(S.status, sizeof S.status, "copied the look as TOML (%d bytes)", (int)strlen(t));
    else snprintf(S.status, sizeof S.status, "copy failed");
    free(t);
}

// --- the twelve, the filtered content ------------------------------------------------------------------------------

// The set's id in column k ("" none).
const char *set_id(s32 k)
{
    if (S.set == SET_SKIN) return kSkin[k];
    if (S.set == SET_CUSTOM) return S.custom[k];
    return kTwelve[k];
}

void find_twelve()
{
    const SessionContent *c = S.env.content;
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        S.has[g] = false;
        for (s32 k = 0; k < CSSV_LINEUP_COLS; k++) S.cells[g][k] = -1;
    }
    if (!c || !c->manifest) return;
    for (s32 i = 0; i < c->ncells; i++) {
        const SessionCell *cell = &c->cells[i];
        const s32 g = cell->game;
        if (g < 0 || g >= MGAME_COUNT || cell->fighter < 0 || cell->fighter >= c->manifest->count) continue;
        const s32 e = session_cell_entry(c, i, g);
        if (e < 0) continue;
        const char *id = c->manifest->f[cell->fighter].id;
        for (s32 k = 0; k < CSSV_LINEUP_COLS; k++)
            if (set_id(k)[0] && !strcmp(id, set_id(k)) && S.cells[g][k] < 0) S.cells[g][k] = i, S.has[g] = true;
    }
}

bool kept(s32 cell)
{
    for (s32 g = 0; g < MGAME_COUNT; g++)
        for (s32 k = 0; k < CSSV_LINEUP_COLS; k++)
            if (S.cells[g][k] == cell) return true;
    return false;
}

// The copy's placement: every other cell unplaced; packed, each game's twelve moved onto the first slots of its band in
// reading order (the lattice's rows, then along them), so the band reads as a select screen of twelve at the full
// roster's cell size; else where the full roster puts them.
void build_select()
{
    if (!S.env.content || !S.env.content->css.ok) return;
    if (!S.sc) S.sc = (SessionContent *)malloc(sizeof(SessionContent));
    if (!S.fs) S.fs = (FSession *)calloc(1, sizeof(FSession));
    if (!S.sc || !S.fs) return;
    memcpy(S.sc, S.env.content, sizeof(SessionContent));
    CssLattice *L = &S.sc->css;
    const CssLattice *L0 = &S.env.content->css;
    for (s32 m = 0; m < CSS_LAT_MASKS && !S.whole; m++) {
        for (s32 i = 0; i < S.sc->ncells && i < CSS_LAT_CELLS; i++)
            if (!kept(i)) L->cell_slot[m][i] = -1;
        if (!S.packed) continue;
        for (s32 g = 0; g < MGAME_COUNT; g++) {
            std::vector<s32> slots, cells;
            for (s32 i = 0; i < S.sc->ncells && i < CSS_LAT_CELLS; i++) {
                if (S.sc->cells[i].game != g || L0->cell_slot[m][i] < 0) continue;
                slots.push_back(L0->cell_slot[m][i]);
                if (kept(i)) cells.push_back(i);
            }
            auto order = [&](s32 a, s32 b) {
                const CssLatSlot &x = L0->slot[a], &y = L0->slot[b];
                return x.j != y.j ? x.j < y.j : x.i < y.i;
            };
            std::sort(slots.begin(), slots.end(), order);
            std::sort(cells.begin(), cells.end(), [&](s32 a, s32 b) { return order(L0->cell_slot[m][a], L0->cell_slot[m][b]); });
            for (size_t k = 0; k < cells.size() && k < slots.size(); k++) L->cell_slot[m][cells[k]] = (s16)slots[k];
        }
    }
    MenuState *ms = &S.fs->st.menus;
    css_open(ms, S.sc);
    S.fs->st.phase = SESSION_CSS;
    S.fs->content = S.sc;
}

// P1 on a cell (its cursor at the cell's home), P2 locked in (or not).
void place_players()
{
    if (!S.sc) return;
    MenuState *m = &S.fs->st.menus;
    m->active[0] = 1, m->active[1] = S.p2_locked;
    m->ready[1] = S.p2_locked;
    // P2 on Kirby, the last game that has him; P1 on Mario, the first
    s32 p2 = -1, p1 = S.p1_cell;
    for (s32 g = MGAME_COUNT - 1; g >= 0 && p2 < 0; g--) p2 = S.cells[g][5];
    for (s32 g = 0; g < MGAME_COUNT && p1 < 0; g++) p1 = S.cells[g][0];
    if (p2 >= 0) {
        m->pick[1] = (s16)p2, m->game[1] = (u8)session_cell_game(S.sc, p2), m->costume[1] = CSS_COSTUME_DEFAULT;
        css_cursor_to_cell(m, S.sc, 1, p2);
    }
    if (p1 >= 0) {
        m->pick[0] = (s16)p1, m->game[0] = (u8)session_cell_game(S.sc, p1), m->costume[0] = CSS_COSTUME_DEFAULT;
        css_cursor_to_cell(m, S.sc, 0, p1);
    }
    m->ready[0] = S.p1_locked;
    m->hover = (u8)((S.p1_locked ? 0u : 1u) | (S.p2_locked ? 0u : 2u));
    m->rnd_hover = 0;
}

// P1's cursor to the mouse (UI units): the cell under it hovered, the Random button lit.
void mouse_player(f32 ux, f32 uy)
{
    MenuState *m = &S.fs->st.menus;
    m->cursor_x[0] = ux, m->cursor_y[0] = uy;
    m->rnd_hover &= (u8)~1u;
    if (m->ready[0]) return;   // (a locked cursor rests; the hexagon keeps the fighter)
    if (css_random_hit(m, S.sc, ux, uy)) {
        m->rnd_hover |= 1u, m->hover &= (u8)~1u;
        return;
    }
    const s32 c = css_hover_cell(m, S.sc, 0);
    if (c >= 0) {
        if (c != m->pick[0]) m->costume[0] = CSS_COSTUME_DEFAULT;
        m->pick[0] = (s16)c, m->game[0] = (u8)session_cell_game(S.sc, c), m->hover |= 1u;
        S.p1_cell = c;
    } else {
        m->hover &= (u8)~1u;
    }
}

// --- the controls --------------------------------------------------------------------------------------------------

const char *src_name(const CssLookKey *k)
{
    switch (k->src) {
    case CSS_LKS_BG: return "the background preset's";
    case CSS_LKS_STYLE: return "the style's";
    case CSS_LKS_PAL_DARK: return "the palette's darkest";
    case CSS_LKS_PAL_MID: return "the background's accent";
    case CSS_LKS_PAL_BRIGHT: return "the palette's brightest";
    case CSS_LKS_PAL_FG: return "the background's fg";
    case CSS_LKS_PAL_PAPER: return "the background's paper";
    default: return "the code's";
    }
}

// One key's widget: a set key edits the working look; an unset one shows the value the screen falls back to and an edit
// sets it. Returns true when an edit is finished (an undo step).
bool key_widget(s32 i, const CssLook *res, s32 only_game = -1)
{
    const CssLookKey *k = &kCssLookKeys[i];
    const bool set = css_look_is_set(&S.work, i);
    CssLook tmp = set ? S.work : *res;
    void *p = css_look_ptr(&tmp, k);
    bool changed = false, done = false;
    char label[80];
    snprintf(label, sizeof label, "%s%s##%d", k->name, set ? " *" : "", (int)i);
    ImGui::PushID(i);
    if (!set) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.72F, 0.74F, 0.8F, 1.0F));
    switch (k->type) {
    case CSS_LK_F: {
        const size_t nl = strlen(k->name);   // (the lights' turn and tilt in degrees)
        const bool deg = nl > 5 && (!strcmp(k->name + nl - 5, "_turn") || !strcmp(k->name + nl - 5, "_tilt"));
        changed = ImGui::SliderFloat(label, (f32 *)p, k->lo, k->hi, deg ? "%.0f deg" : "%.3f");
        break;
    }
    case CSS_LK_C: {
        f32 *c = (f32 *)p;
        changed = ImGui::ColorEdit3(label, c, ImGuiColorEditFlags_DisplayHex);
        for (int j = 0; changed && j < 3; j++) c[j] = floorf((c[j] < 0 ? 0 : c[j] > 1 ? 1 : c[j]) * 255.0F + 0.5F) / 255.0F;   // (the file's #rrggbb)
        break;
    }
    case CSS_LK_E: {
        s32 *v = (s32 *)p;
        const char *cur = *v >= 0 && *v <= (s32)k->hi ? k->names[*v] : "?";
        if (ImGui::BeginCombo(label, cur)) {
            for (s32 j = 0; k->names[j]; j++)
                if (ImGui::Selectable(k->names[j], j == *v)) *v = j, changed = true, done = true;
            ImGui::EndCombo();
        }
        break;
    }
    case CSS_LK_G: {
        f32 *v = (f32 *)p;
        if (only_game >= 0 && only_game < CSS_LOOK_GAMES) {   // (one game's slider: the grade's game tab)
            snprintf(label, sizeof label, "%s%s##%d_%d", k->name, set ? " *" : "", (int)i, (int)only_game);
            changed = ImGui::SliderFloat(label, &v[only_game], k->lo, k->hi, "%.3f");
            done |= ImGui::IsItemDeactivatedAfterEdit();
            break;
        }
        ImGui::TextUnformatted(label);
        for (s32 g = 0; g < CSS_LOOK_GAMES; g++) {
            char gl[48];
            snprintf(gl, sizeof gl, "  %s##g%d", kGameLabel[g], (int)g);
            changed |= ImGui::SliderFloat(gl, &v[g], k->lo, k->hi, "%.3f");
            done |= ImGui::IsItemDeactivatedAfterEdit();
        }
        break;
    }
    }
    if (k->type != CSS_LK_E && k->type != CSS_LK_G) done |= ImGui::IsItemDeactivatedAfterEdit();
    if (k->type == CSS_LK_C) done |= changed && !ImGui::IsAnyItemActive();
    if (!set) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("%s.%s: %s\n%s%s (right-click: back to the default)", k->group, k->name, k->help, set ? "set by the look" : "not set: ",
                          set ? "" : src_name(k));
    }
    if (ImGui::BeginPopupContextItem("ctx")) {
        if (ImGui::MenuItem("reset to the default", NULL, false, set)) css_look_reset_key(&S.work, i), done = true;
        ImGui::EndPopup();
    }
    ImGui::PopID();
    if (changed) {
        memcpy(css_look_ptr(&S.work, k), css_look_cptr(&tmp, k), k->type == CSS_LK_E ? sizeof(s32) : sizeof(f32) * (k->type == CSS_LK_C ? 3 : k->type == CSS_LK_G ? CSS_LOOK_GAMES : 1));
        S.work.set |= (CssLookBits)1 << i;
        ab_edited();
    }
    return done;
}

// The portrait light's controls in sections (the table's order is the file's; this is only how the studio groups them).
// A key of the group in no section is drawn after them, so a new key always has a knob.
struct LightSection {
    const char *title;
    const char *keys[8];
};
const LightSection kBakeSections[] = {
    { "key light", { "key", "key_turn", "key_tilt" } },
    { "fill light", { "fill", "fill_turn", "fill_tilt" } },
    { "second fill (0: none; behind: a kicker)", { "fill2" } },   // (+ its direction as two angles, then x, y, z)
    { "ambient", { "ambient", "sky", "ground" } },
    { "rim", { "rim", "rim_power" } },
    { "shading", { "wrap", "ao", "spec", "outline" } },
    { "tone", { "exposure", "saturation", "knee" } },
};
const LightSection kGradeSections[] = {
    { "light", { "key", "fill", "fill2", "ambient", "rim" } },
    { "shading", { "wrap", "ao", "spec", "outline" } },
    { "skin and face", { "face", "sss", "skin", "bounce" } },
    { "tone", { "exposure", "saturation", "contrast" } },
};

bool in_sections(const LightSection *sec, size_t n, const char *name)
{
    for (size_t j = 0; j < n; j++)
        for (const char *const *k = sec[j].keys; k < sec[j].keys + 8 && *k; k++)
            if (!strcmp(*k, name)) return true;
    return false;
}

// The second fill's direction as two angles (written into fill2_x, _y, _z): its turn about the vertical (0 in front, + from
// the right, 180 behind: a kicker) and its height (+ above, - below). True: an edit done.
bool fill2_angles(const CssLook *res)
{
    const s32 ix = css_look_find("bake", "fill2_x"), iy = css_look_find("bake", "fill2_y"), iz = css_look_find("bake", "fill2_z");
    if (ix < 0 || iy < 0 || iz < 0) return false;
    const bool set = css_look_is_set(&S.work, ix) || css_look_is_set(&S.work, iy) || css_look_is_set(&S.work, iz);
    f32 d[3];
    for (int j = 0; j < 3; j++) {
        const s32 i = j == 0 ? ix : j == 1 ? iy : iz;
        d[j] = *(const f32 *)css_look_cptr(css_look_is_set(&S.work, i) ? &S.work : res, &kCssLookKeys[i]);
    }
    const f32 deg = 180.0F / 3.14159265F;
    const f32 h = sqrtf(d[0] * d[0] + d[2] * d[2]);
    f32 az = atan2f(d[0], d[2]) * deg, el = atan2f(d[1], h) * deg;
    bool changed = false, done = false;
    ImGui::PushID("fill2ang");
    if (!set) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.72F, 0.74F, 0.8F, 1.0F));
    changed |= ImGui::SliderFloat(set ? "fill2 turn *" : "fill2 turn", &az, -180.0F, 180.0F, "%.0f deg");
    done |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("the second fill's direction about the vertical: 0 in front (the camera's side), + from the right,\n"
                          "- from the left, +-180 behind (a kicker); written as bake.fill2_x, _y, _z");
    changed |= ImGui::SliderFloat(set ? "fill2 height *" : "fill2 height", &el, -89.0F, 89.0F, "%.0f deg");
    done |= ImGui::IsItemDeactivatedAfterEdit();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("the second fill's height: + above, - below (the default: a bounce card low in front)");
    if (!set) ImGui::PopStyleColor();
    ImGui::PopID();
    if (changed) {
        const f32 a = az / deg, e = el / deg;
        const f32 v[3] = { cosf(e) * sinf(a), sinf(e), cosf(e) * cosf(a) };
        for (int j = 0; j < 3; j++) {
            const s32 i = j == 0 ? ix : j == 1 ? iy : iz;
            *(f32 *)css_look_ptr(&S.work, &kCssLookKeys[i]) = roundf(v[j] * 1000.0F) / 1000.0F;   // (the file stays short)
            S.work.set |= (CssLookBits)1 << i;
        }
        ab_edited();
    }
    return done;
}

// The PORTRAIT-LIGHT arrangements (research/ui/baked_portraits.md "Light arrangements and the face's softening"): each
// loads its keys onto the edits, every other arrangement key back to the look file's, as a starting point (nothing is
// saved until "save look").
struct Arrangement {
    const char *name, *toml;
};
const Arrangement kArrangements[] = {
    { "A1 the look file's light", "" },
    { "A2 second fill, low in front", "[bake]\nfill2 = 1.5\n" },
    { "A3 second fill, low left", "[bake]\nfill2 = 1.5\nfill2_x = -0.75\nfill2_y = -0.30\nfill2_z = 0.59\n" },
    { "A4 soft fill", "[bake]\nfill = 2.2\nwrap = 0.15\n" },
    { "A5 kicker", "[bake]\nrim = 0.5\nfill2 = 3\nfill2_x = -0.80\nfill2_y = 0.25\nfill2_z = -0.55\n" },
    { "A6 softbox", "[bake]\nkey = 0.8\nao = 1.1\nfill = 1.8\nwrap = 0.3\nexposure = 1.08\n" },
};
const char *const kArrangementKeys[] = { "key", "fill", "rim", "ao", "wrap", "exposure", "fill2", "fill2_x", "fill2_y", "fill2_z", NULL };

void load_arrangement(s32 a)
{
    if (a < 0 || a >= (s32)(sizeof kArrangements / sizeof kArrangements[0])) return;
    for (const char *const *n = kArrangementKeys; *n; n++) {
        const s32 i = css_look_find("bake", *n);
        if (i < 0) continue;
        const CssLookKey *k = &kCssLookKeys[i];
        memcpy(css_look_ptr(&S.work, k), css_look_cptr(&S.saved, k), sizeof(f32));
        S.work.set = (S.work.set & ~((CssLookBits)1 << i)) | (S.saved.set & ((CssLookBits)1 << i));
    }
    char err[128] = "";
    css_look_parse(&S.work, kArrangements[a].toml, err, sizeof err);
    S.arrangement = a, ab_edited();
    snprintf(S.status, sizeof S.status, "loaded the arrangement %s (not saved)%s%s", kArrangements[a].name, err[0] ? ": " : "", err);
}

// $SM_LOOK_OPEN (screenshots): the headers to open ("bake", "grade", ...; "nogame" closes the game look's).
bool want_open(const char *name) { return S.frame < 4 && S.open_groups[0] && strstr(S.open_groups, name); }

// One section's keys of a group (CSS_LK_G keys: one game's slider, or every game's when g < 0).
bool section_keys(const char *group, const LightSection &sec, const CssLook *res, s32 g)
{
    bool commit = false;
    for (const char *const *n = sec.keys; n < sec.keys + 8 && *n; n++) {
        const s32 i = css_look_find(group, *n);
        if (i >= 0) commit |= key_widget(i, res, g);
        if (!strcmp(group, "bake") && !strcmp(*n, "fill2")) {
            commit |= fill2_angles(res);
            if (ImGui::TreeNode("fill2 as x, y, z")) {
                for (const char *c : { "fill2_x", "fill2_y", "fill2_z" })
                    if (css_look_find("bake", c) >= 0) commit |= key_widget(css_look_find("bake", c), res);
                ImGui::TreePop();
            }
        }
    }
    return commit;
}

bool bake_group(const CssLook *res)
{
    bool commit = false;
    const s32 na = (s32)(sizeof kArrangements / sizeof kArrangements[0]);
    if (ImGui::BeginCombo("arrangement", S.arrangement >= 0 && S.arrangement < na ? kArrangements[S.arrangement].name : "(load one)")) {
        for (s32 a = 0; a < na; a++)
            if (ImGui::Selectable(kArrangements[a].name, a == S.arrangement)) load_arrangement(a), commit = true;
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("the portrait-light grid's arrangements (research/ui/baked_portraits.md): loads their values for\n"
                          "key fill rim ao wrap exposure fill2 and its direction, the rest of those back to the look file's;\n"
                          "a starting point, saved only by \"save look\"");
    const size_t ns = sizeof kBakeSections / sizeof kBakeSections[0];
    for (size_t j = 0; j < ns; j++) {
        ImGui::SeparatorText(kBakeSections[j].title);
        commit |= section_keys("bake", kBakeSections[j], res, -1);
    }
    bool other = false;
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        if (strcmp(k->group, "bake") || in_sections(kBakeSections, ns, k->name) || !strncmp(k->name, "fill2_", 6)) continue;
        if (!other) ImGui::SeparatorText("other"), other = true;
        commit |= key_widget(i, res);
    }
    return commit;
}

bool grade_group(const CssLook *res)
{
    bool commit = false;
    const size_t ns = sizeof kGradeSections / sizeof kGradeSections[0];
    ImGui::Checkbox("every game side by side", &S.grade_all);
    auto body = [&](s32 g) {
        for (size_t j = 0; j < ns; j++) {
            ImGui::SeparatorText(kGradeSections[j].title);
            commit |= section_keys("grade", kGradeSections[j], res, g);
        }
        bool other = false;
        for (s32 i = 0; i < kCssLookKeyCount; i++) {
            const CssLookKey *k = &kCssLookKeys[i];
            if (strcmp(k->group, "grade") || in_sections(kGradeSections, ns, k->name)) continue;
            if (!other) ImGui::SeparatorText("other"), other = true;
            commit |= key_widget(i, res, g);
        }
    };
    if (S.grade_all) {
        body(-1);
        return commit;
    }
    if (ImGui::BeginTabBar("grade_games")) {
        for (s32 g = 0; g < CSS_LOOK_GAMES; g++) {
            if (!ImGui::BeginTabItem(kGameLabel[g], NULL, S.grade_want == g ? ImGuiTabItemFlags_SetSelected : 0)) continue;
            if (S.grade_want >= 0 && S.grade_want != g) {   // (a tab asked for: ImGui opens on the first tab first)
                ImGui::EndTabItem();
                continue;
            }
            S.grade_game = g, S.grade_want = -1;
            body(g);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    return commit;
}

void look_panel()
{
    CssLook res;
    cssview_resolved_look(&res);
    bool commit = false;
    for (s32 g = 0; kCssLookGroups[g]; g++) {
        ImGui::PushID(g);
        if (want_open(kCssLookGroups[g])) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        const bool open = ImGui::CollapsingHeader(kCssLookGroupTitles[g], g == 2 || g == 3 ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        if (open) {
            s32 nset = 0;
            for (s32 i = 0; i < kCssLookKeyCount; i++)
                if (!strcmp(kCssLookKeys[i].group, kCssLookGroups[g]) && css_look_is_set(&S.work, i)) nset++;
            ImGui::BeginDisabled(nset == 0);
            if (ImGui::SmallButton("reset group to default")) css_look_reset_group(&S.work, kCssLookGroups[g]), commit = true;
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("%d set", (int)nset);
            if (g == 0 || g == 1) ImGui::TextDisabled("applied when the portraits are composited (a moment per change)");
            if (!strcmp(kCssLookGroups[g], "bake")) commit |= bake_group(&res);
            else if (!strcmp(kCssLookGroups[g], "grade")) commit |= grade_group(&res);
            else
                for (s32 i = 0; i < kCssLookKeyCount; i++)
                    if (!strcmp(kCssLookKeys[i].group, kCssLookGroups[g])) commit |= key_widget(i, &res);
        }
        ImGui::PopID();
    }
    if (commit) undo_push();
}

// --- the game look (meshlook.h) ------------------------------------------------------------------------------------

const char *const kSectionTitle[3] = { "grade (last, over the shaded colour)", "light", "the game's own" };

// One game-look key's widget (the CSS keys' manner: unset shows the default greyed; an edit sets it). True: an edit done.
bool game_key_widget(s32 g, s32 i)
{
    const GameLookKey *k = &kGameLookKeys[i];
    GameLookG *w = &S.work.game.g[g];
    const bool set = game_look_is_set(w, i);
    GameLookG def;
    game_look_default_g(&def);
    GameLookG tmp = set ? *w : def;
    f32 *p = (f32 *)((char *)&tmp + k->off);
    bool changed = false, done = false;
    char label[64];
    snprintf(label, sizeof label, "%s%s##gk%d", k->name, set ? " *" : "", (int)i);
    ImGui::PushID(1000 + i);
    if (!set) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.72F, 0.74F, 0.8F, 1.0F));
    if (k->type == GLK_C) {
        changed = ImGui::ColorEdit3(label, p, ImGuiColorEditFlags_DisplayHex);
        for (int j = 0; changed && j < 3; j++) p[j] = floorf((p[j] < 0 ? 0 : p[j] > 1 ? 1 : p[j]) * 255.0F + 0.5F) / 255.0F;
        done |= changed && !ImGui::IsAnyItemActive();
    } else {
        changed = ImGui::SliderFloat(label, p, k->lo, k->hi, !strcmp(k->name, "time") ? (*p < 0.0F ? "the match's" : "tick %.0f") : "%.3f");
    }
    done |= ImGui::IsItemDeactivatedAfterEdit();
    if (!set) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("game.%s.%s: %s\n%s (right-click: back to the default)", kGameLookGameKeys[g], k->name, k->help,
                          set ? "set by the look" : "not set: the game's own");
    if (ImGui::BeginPopupContextItem("ctx")) {
        if (ImGui::MenuItem("reset to the default", NULL, false, set)) game_look_reset_key(w, i), done = true;
        ImGui::EndPopup();
    }
    ImGui::PopID();
    if (changed) {
        memcpy((char *)w + k->off, (char *)&tmp + k->off, sizeof(f32) * (k->type == GLK_C ? 3 : 1));
        w->set |= 1u << i;
        ab_edited();
    }
    return done;
}

void game_look_panel()
{
    if (want_open("nogame")) ImGui::SetNextItemOpen(false, ImGuiCond_Always);
    if (!ImGui::CollapsingHeader("Game look (each game's fighters: in the match and its portraits)", ImGuiTreeNodeFlags_DefaultOpen)) return;
    bool commit = false;
    if (S.env.portrait_light) {
        int pl = *S.env.portrait_light;
        if (ImGui::Combo("portrait light", &pl, "studio\0warm\0rim\0flat\0portrait (the studio rig)\0game (lit as the match)\0"))
            *S.env.portrait_light = pl;
        if (pl != BAKE_LIGHT_GAME) ImGui::TextColored(ImVec4(1, 0.8F, 0.3F, 1), "the portraits use a studio rig: the game look reaches the match only");
    }
    ImGui::TextDisabled("the match: at once; the portraits: re-composited from the cache (no re-bake)");
    if (ImGui::BeginTabBar("games")) {
        for (s32 g = 0; g < GAME_LOOK_GAMES; g++) {
            GameLookG *w = &S.work.game.g[g];
            char tl[32];
            snprintf(tl, sizeof tl, "%s%s###tab%d", kGameLookGameLabels[g], w->set ? " *" : "", (int)g);
            if (!ImGui::BeginTabItem(tl, NULL, S.want_tab == g ? ImGuiTabItemFlags_SetSelected : 0)) continue;
            if (S.want_tab >= 0 && S.want_tab != g) {   // (a tab asked for elsewhere: ImGui opens on the first tab first)
                ImGui::EndTabItem();
                continue;
            }
            S.look_game = g, S.want_tab = -1;
            ImGui::BeginDisabled(!w->set);
            if (ImGui::SmallButton("reset this game")) game_look_default_g(w), commit = true;
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::SmallButton("copy grade to every game")) {
                for (s32 o = 0; o < GAME_LOOK_GAMES; o++) {
                    if (o == g) continue;
                    for (s32 i = 0; i < kGameLookKeyCount; i++) {
                        const GameLookKey *k = &kGameLookKeys[i];
                        if (k->section != GLK_GRADE) continue;
                        memcpy((char *)&S.work.game.g[o] + k->off, (char *)w + k->off, sizeof(f32));
                        S.work.game.g[o].set = (S.work.game.g[o].set & ~(1u << i)) | (w->set & (1u << i));
                    }
                }
                commit = true;
            }
            for (s32 sec = 0; sec < 3; sec++) {
                bool any = false;
                for (s32 i = 0; i < kGameLookKeyCount; i++) any |= kGameLookKeys[i].section == sec && (kGameLookKeys[i].games >> g & 1u);
                if (!any) continue;
                ImGui::SeparatorText(kSectionTitle[sec]);
                for (s32 i = 0; i < kGameLookKeyCount; i++)
                    if (kGameLookKeys[i].section == sec && (kGameLookKeys[i].games >> g & 1u)) commit |= game_key_widget(g, i);
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if (commit) undo_push();
}

// --- stage 3: the match ----------------------------------------------------------------------------------------------

// The page's fighters (up to four of the twelve that the game has).
s32 page_cells(s32 g, s32 page, s32 *out)
{
    s32 n = 0;
    for (s32 k = page * 4; k < page * 4 + 4 && k < CSSV_LINEUP_COLS; k++)
        if (S.cells[g][k] >= 0) out[n++] = S.cells[g][k];
    return n;
}

// The studio's match follows the tab and the page; one that ended (its results) starts again.
void match_update()
{
    const LookStudioMatch *mm = &S.env.match;
    if (!mm->start) return;
    if (S.stage != STAGE_MATCH) {
        if (S.m_on) mm->stop(mm->user), S.m_on = false;
        return;
    }
    const s32 ph = mm->phase(mm->user);
    const bool live = ph == SESSION_LOADING || ph == SESSION_MATCH;
    if (S.m_on && live && S.m_game == S.look_game && S.m_page == S.page) return;
    if (S.m_tried && S.frame < S.m_tried + 60 && !(S.m_game != S.look_game || S.m_page != S.page)) return;
    s32 cells[4];
    const s32 n = page_cells(S.look_game, S.page, cells);
    S.m_tried = S.frame ? S.frame : 1;
    S.m_game = S.look_game, S.m_page = S.page;
    S.m_on = n > 0 && mm->start(mm->user, S.look_game, cells, n);
    SDL_Log("lookstudio: %s match (%s, %d fighters, page %d; was phase %d)", S.m_on ? "a" : "no", kGameLookGameLabels[S.look_game], (int)n, (int)S.page, (int)ph);
    if (!S.m_on) snprintf(S.status, sizeof S.status, "no %s match: no reference stage or none of these fighters", kGameLookGameLabels[S.look_game < GAME_LOOK_GAMES ? S.look_game : 0]);
}

// A few of the background's own parameters (the .bgp preset's: not in the look file; "save preset as" writes one).
void background_panel()
{
    if (!ImGui::CollapsingHeader("Background (the .bgp preset: previewed live, not in the look file)")) return;
    BgParams *p = cssview_bg_params();
    static const char *const kShown[] = { "fg", "paper", "accent", "bg0", "bg1", "ink1", "ink2", "light", "exposure", "bloom",
                                          "bloom_thresh", "glow", "vignette", "grain", "speed", "frac_amt", "frac_light", "zoom_bg" };
    for (size_t j = 0; j < sizeof kShown / sizeof kShown[0]; j++) {
        const BgParamDef *d = bg_param_find(kShown[j]);
        if (!d) continue;
        f32 *v = bg_param_ptr(p, d);
        if (d->type == BP_C) ImGui::ColorEdit3(d->name, v, ImGuiColorEditFlags_DisplayHex);
        else if (d->type == BP_I) ImGui::SliderInt(d->name, (int *)v, (int)d->lo, (int)d->hi);
        else ImGui::SliderFloat(d->name, v, d->lo, d->hi, "%.3f");
    }
    if (ImGui::Button("reset to the preset") && S.sel >= 0) cssview_load_preset(S.presets[S.sel]);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    ImGui::InputText("##saveas", S.save_as, sizeof S.save_as);
    ImGui::SameLine();
    if (ImGui::Button("save preset as")) {
        if (!S.save_as[0] || strchr(S.save_as, '/')) snprintf(S.status, sizeof S.status, "a preset name, without a slash");
        else if (bg_preset_save(p, S.save_as)) {
            snprintf(S.status, sizeof S.status, "saved data/css/bg/%s.bgp", S.save_as);
            cssview_set_bg_name(S.save_as);
            S.npreset = css_bg_list(S.presets, 64);
        } else snprintf(S.status, sizeof S.status, "could not save %s", S.save_as);
    }
}

// The fighters every stage shows: the original twelve, the skin set, or a free pick (a column per manifest fighter, its
// row in each game that has it). A change re-finds the cells, rebuilds the select screen's copy and restarts the match.
void fighters_panel()
{
    if (!ImGui::CollapsingHeader("Fighters (stages 1-3)", ImGuiTreeNodeFlags_DefaultOpen)) return;
    bool changed = ImGui::RadioButton("the original twelve", &S.set, SET_TWELVE);
    ImGui::SameLine();
    changed |= ImGui::RadioButton("skin", &S.set, SET_SKIN);
    ImGui::SameLine();
    changed |= ImGui::RadioButton("custom", &S.set, SET_CUSTOM);
    if (S.set == SET_SKIN) ImGui::TextDisabled("Peach, Zelda, Marth, Link, Falcon, Roy, Ike, ZSS, Lucina, Robin, Wii Fit, Little Mac");
    const Manifest *mf = S.env.content ? S.env.content->manifest : NULL;
    if (S.set == SET_CUSTOM && mf) {
        for (s32 k = 0; k < CSSV_LINEUP_COLS; k++) {
            char label[16];
            snprintf(label, sizeof label, "column %d", (int)k + 1);
            const s32 cur = manifest_find(mf, S.custom[k]);
            if (ImGui::BeginCombo(label, cur >= 0 ? mf->f[cur].name : "(none)")) {
                if (ImGui::Selectable("(none)", cur < 0)) S.custom[k][0] = 0, changed = true;
                for (s32 i = 0; i < mf->count; i++) {
                    if (!mf->f[i].playable || strchr(mf->f[i].id, ':')) continue;
                    if (ImGui::Selectable(mf->f[i].name, i == cur)) {
                        snprintf(S.custom[k], sizeof S.custom[k], "%s", mf->f[i].id);
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
        }
    }
    if (changed) {
        find_twelve();
        S.p1_cell = -1;
        build_select();
        place_players();
        S.m_on = false, S.m_tried = 0;
    }
}

void stage_panel()
{
    if (S.stage == STAGE_LINEUP) {
        if (!ImGui::CollapsingHeader("Stage 1: lineup", ImGuiTreeNodeFlags_DefaultOpen)) return;
        ImGui::RadioButton("cell (as the grid draws it)", &S.art, 0);
        ImGui::SameLine();
        ImGui::RadioButton("full portrait (alpha)", &S.art, 1);
        if (S.art == 1) ImGui::Checkbox("graded like the cells (else plain, as the player's hexagon)", &S.graded);
        ImGui::Combo("backdrop", &S.backdrop, "background preset\0neutral grey\0black\0checkerboard\0");
        if (S.backdrop == CSSV_BACK_GREY) ImGui::SliderFloat("grey", &S.grey, 0.0F, 1.0F, "%.2f");
        ImGui::Checkbox("portraits", &S.portraits);
        ImGui::SliderFloat("colour (0 rest, 1 lit)", &S.colour, 0.0F, 1.0F, "%.2f");
        ImGui::SliderFloat("tile size", &S.size, 0.3F, 1.5F, "%.2f");
    } else if (S.stage == STAGE_MATCH) {
        if (!ImGui::CollapsingHeader("Stage 3: in-match", ImGuiTreeNodeFlags_DefaultOpen)) return;
        ImGui::TextDisabled("the game look's tab picks the game: %s on %s", kGameLookGameLabels[S.look_game],
                            S.look_game == 0 ? "Dream Land" : "Battlefield");
        ImGui::RadioButton("1-4", &S.page, 0);
        ImGui::SameLine();
        ImGui::RadioButton("5-8", &S.page, 1);
        ImGui::SameLine();
        ImGui::RadioButton("9-12", &S.page, 2);
        ImGui::SameLine();
        if (ImGui::SmallButton("restart")) S.m_on = false, S.m_tried = 0;
        ImGui::Checkbox("full portraits (else the cells)", &S.match_full);
        const s32 ph = S.env.match.phase ? S.env.match.phase(S.env.match.user) : -1;
        ImGui::TextDisabled("%s", ph == SESSION_MATCH ? "the match runs (everyone stands)" : ph == SESSION_LOADING ? "loading" : "no match");
    } else {
        if (!ImGui::CollapsingHeader("Stage 2: select screen", ImGuiTreeNodeFlags_DefaultOpen)) return;
        if (ImGui::Checkbox("whole roster (every fighter of every game)", &S.whole)) build_select(), place_players();
        ImGui::BeginDisabled(S.whole);
        if (ImGui::Checkbox("packed (the twelve at each band's top)", &S.packed)) build_select(), place_players();
        ImGui::EndDisabled();
        if (ImGui::Checkbox("P2 locked in", &S.p2_locked)) place_players();
        ImGui::SameLine();
        if (ImGui::Checkbox("P1 locked in (click)", &S.p1_locked)) place_players();
        const CssLattice *L = &S.env.content->css;
        ImGui::TextDisabled("the full roster's lattice: %d cells, radius %.2f UI units", (int)S.env.content->ncells, (double)L->R);
        ImGui::TextDisabled("the mouse is P1 (the lens, x%.1f: synced); a click locks in", (double)CSS_LENS_MAG);
    }
}

// The studio's own row at the top of the controls: the stage, the background preset, A/B, undo / redo, save, copy,
// revert, the loupe, close.
void header()
{
    ImGui::RadioButton("1 lineup", &S.stage, STAGE_LINEUP);
    ImGui::SameLine();
    ImGui::RadioButton("2 select screen", &S.stage, STAGE_SELECT);
    ImGui::SameLine();
    ImGui::RadioButton("3 in-match", &S.stage, STAGE_MATCH);
    ImGui::SameLine();
    if (ImGui::SmallButton("close")) lookstudio_close();
    ImGui::SetNextItemWidth(-90.0F);
    if (ImGui::BeginCombo("background", S.sel >= 0 ? S.presets[S.sel] : css_bg_get())) {
        for (s32 i = 0; i < S.npreset; i++)
            if (ImGui::Selectable(S.presets[i], i == S.sel) && cssview_load_preset(S.presets[i])) S.sel = i;
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("A/B: the SAVED / EDITED button over the view, or B (hold: SAVED while held; tap: toggle)");
    ImGui::BeginDisabled(S.ucur <= 0);
    if (ImGui::Button("undo")) undo_go(S.ucur - 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.ucur + 1 >= (s32)S.undo.size());
    if (ImGui::Button("redo")) undo_go(S.ucur + 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(dirty() ? "save look *" : "save look")) save();
    ImGui::SameLine();
    if (ImGui::Button("copy as toml")) copy_toml();
    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty());
    if (ImGui::Button("revert")) S.work = S.saved, undo_push();
    ImGui::EndDisabled();
    ImGui::Checkbox("loupe (L)", &S.loupe);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    ImGui::SliderFloat("##zoom", &S.zoom, 2.0F, 8.0F, "x%.0f");
    ImGui::SameLine();
    ImGui::TextDisabled("Tab hides this");
    ImGui::TextColored(ImVec4(0.6F, 0.85F, 1, 1), "%s", S.status);
    if (S.ab_saved) ImGui::TextColored(ImVec4(1, 0.8F, 0.3F, 1), "showing SAVED: the look file, not the edits (they are kept)");
    ImGui::Separator();
}

void keys()
{
    ImGuiIO &io = ImGui::GetIO();
    if (S.ab_down == 1 && !ImGui::IsKeyDown(ImGuiKey_B)) ab_release(1);   // (a release counts while typing too)
    if (io.WantTextInput) return;
    const bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) undo_go(io.KeyShift ? S.ucur + 1 : S.ucur - 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) undo_go(S.ucur + 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) save();
    if (ctrl) return;
    if (ImGui::IsKeyPressed(ImGuiKey_1, false)) S.stage = STAGE_LINEUP;
    if (ImGui::IsKeyPressed(ImGuiKey_2, false)) S.stage = STAGE_SELECT;
    if (ImGui::IsKeyPressed(ImGuiKey_3, false)) S.stage = STAGE_MATCH;
    if (ImGui::IsKeyPressed(ImGuiKey_B, false)) ab_press(1);
    if (ImGui::IsKeyPressed(ImGuiKey_L, false)) S.loupe = !S.loupe;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) S.panel = !S.panel;
}

// --- the stage -----------------------------------------------------------------------------------------------------

// Stage 3's portrait column (px: x, y, w, h): right of the match, left of the controls.
void match_column(u32 fw, u32 fh, f32 panel_px, f32 out[4])
{
    const f32 w = 0.2F * (f32)fw;
    out[0] = (f32)fw - panel_px - w, out[1] = 0.0F, out[2] = w, out[3] = (f32)fh;
}

// The frame in the target at the window's pixel size; in the lineup the area left of the controls.
void draw_stage(u32 fw, u32 fh, f32 panel_px)
{
    u32 tw = 0, th = 0;
    if (S.t) mesh_target_size(S.t, &tw, &th);   // (the targets swap with the still and the hold: each its own size)
    if (!S.t || tw != fw || th != fh) {
        mesh_target_destroy(S.t);
        S.t = mesh_target_create(fw, fh);
        if (S.t && gfx_backend_is_gl()) cssview_texture_nearest((u32)mesh_target_native(S.t));
    }
    if (!S.t) return;
    mesh_target_begin(S.t, 0.0F, 0.0F, 0.0F);
    if (S.stage == STAGE_LINEUP) {
        CssLineup l;
        memset(&l, 0, sizeof l);
        l.content = S.env.content;
        for (s32 g = 0; g < MGAME_COUNT && l.rows < CSSV_LINEUP_ROWS; g++) {
            if (!S.has[g]) continue;
            l.game[l.rows] = g;
            memcpy(l.cell[l.rows], S.cells[g], sizeof l.cell[0]);
            l.rows++;
        }
        l.art = S.art, l.full_graded = S.graded, l.backdrop = S.backdrop, l.grey = S.grey, l.portraits = S.portraits;
        l.colour = S.colour, l.size = S.size;
        l.area[0] = 0.0F, l.area[1] = 0.0F, l.area[2] = (f32)fw - panel_px, l.area[3] = (f32)fh;
        if (l.rows) cssview_lineup_frame(&l, S.env.models, fw, fh);
    } else if (S.stage == STAGE_MATCH) {   // the page's portraits, 2 x 2, in a column right of the match (match_column)
        CssLineup l;
        memset(&l, 0, sizeof l);
        l.content = S.env.content;
        s32 cells[4];
        const s32 n = page_cells(S.look_game, S.page, cells);
        l.rows = 2, l.cols = 2, l.no_labels = true;
        for (s32 r = 0; r < 2; r++) {
            l.game[r] = S.look_game;
            for (s32 c = 0; c < CSSV_LINEUP_COLS; c++) l.cell[r][c] = -1;
            for (s32 c = 0; c < 2; c++) l.cell[r][c] = r * 2 + c < n ? cells[r * 2 + c] : -1;
        }
        l.art = S.match_full ? 1 : 0, l.full_graded = false, l.backdrop = CSSV_BACK_GREY, l.grey = 0.42F, l.portraits = true;
        l.colour = 1.0F, l.size = 1.0F;
        f32 col[4];
        match_column(fw, fh, panel_px, col);
        memcpy(l.area, col, sizeof col);
        cssview_lineup_frame(&l, S.env.models, fw, fh);
    } else if (S.fs) {
        cssview_frame(S.fs, S.env.models, fw, fh);
    }
    mesh_target_end(S.t);
}

void apply_args()
{
    if (!strcmp(S.arg_view, "select")) S.stage = STAGE_SELECT;
    else if (!strcmp(S.arg_view, "match")) S.stage = STAGE_MATCH;
    for (s32 g = 0; g < GAME_LOOK_GAMES; g++)
        if (S.arg_game[0] && !strcmp(kManifestGameKeys[g], S.arg_game)) S.look_game = g, S.want_tab = g, S.grade_game = S.grade_want = g;
    else if (!strcmp(S.arg_view, "lineup")) S.stage = STAGE_LINEUP;
    if (S.arg_fighter[0]) {
        s32 g0 = -1;
        for (s32 g = 0; g < MGAME_COUNT; g++)
            if (S.arg_game[0] && !strcmp(kManifestGameKeys[g], S.arg_game)) g0 = g;
        for (s32 g = 0; g < MGAME_COUNT; g++) {
            if (g0 >= 0 && g != g0) continue;
            for (s32 k = 0; k < CSSV_LINEUP_COLS; k++)
                if (!strcmp(set_id(k), S.arg_fighter) && S.cells[g][k] >= 0 && (S.p1_cell < 0 || g == g0)) S.p1_cell = S.cells[g][k];
        }
    }
}

} // namespace

extern "C" void lookstudio_open(const LookStudioEnv *env, const LookStudioArgs *args)
{
    if (!S.inited) {
        S.inited = true;
        S.ucur = -1, S.stage = STAGE_LINEUP, S.panel = true, S.zoom = 4.0F, S.loupe_size = 300.0F;
        S.art = 0, S.backdrop = CSSV_BACK_PRESET, S.grey = 0.5F, S.portraits = true, S.colour = 0.0F, S.size = 1.0F;
        S.packed = true, S.p2_locked = true, S.p1_cell = -1, S.keep = true, S.sel = -1;
        S.look_game = MGAME_ULTIMATE, S.want_tab = MGAME_ULTIMATE, S.page = 0, S.match_full = true;
        S.grade_game = S.grade_want = MGAME_ULTIMATE, S.arrangement = -1;
        snprintf(S.save_as, sizeof S.save_as, "mine");
        S.set = SET_TWELVE;
        for (s32 k = 0; k < CSSV_LINEUP_COLS; k++) snprintf(S.custom[k], sizeof S.custom[k], "%s", kTwelve[k]);
    }
    S.env = *env;
    snprintf(S.path, sizeof S.path, "%s", env->path && env->path[0] ? env->path : cssview_look_path());
    char err[256] = "";
    if (!css_look_load(&S.saved, S.path, err, sizeof err)) snprintf(S.status, sizeof S.status, "%s: %s (the rest applies)", S.path, err);
    else snprintf(S.status, sizeof S.status, "%s", S.path);
    S.work = S.saved;
    S.undo.clear(), S.ucur = -1;
    undo_push();
    // (screenshots: $SM_LOOK_OPEN the headers to open, "bake,grade,nogame"; $SM_LOOK_ARRANGE an arrangement 0..5 loaded;
    // $SM_LOOK_EDIT look TOML with "|" for the line breaks, applied as edits, "[bake]|fill2 = 2"; neither saved)
    snprintf(S.open_groups, sizeof S.open_groups, "%s", SDL_getenv("SM_LOOK_OPEN") ? SDL_getenv("SM_LOOK_OPEN") : "");
    if (SDL_getenv("SM_LOOK_ARRANGE")) load_arrangement(atoi(SDL_getenv("SM_LOOK_ARRANGE"))), undo_push();
    if (const char *ed = SDL_getenv("SM_LOOK_EDIT")) {
        char t[1024], err[128] = "";
        snprintf(t, sizeof t, "%s", ed);
        for (char *c = t; *c; c++)
            if (*c == '|') *c = '\n';
        css_look_parse(&S.work, t, err, sizeof err);
        if (err[0]) snprintf(S.status, sizeof S.status, "SM_LOOK_EDIT: %s", err);
        undo_push();
    }
    if (args) {
        snprintf(S.arg_view, sizeof S.arg_view, "%s", args->view ? args->view : "");
        snprintf(S.arg_game, sizeof S.arg_game, "%s", args->game ? args->game : "");
        snprintf(S.arg_fighter, sizeof S.arg_fighter, "%s", args->fighter ? args->fighter : "");
    }
    // (screenshots: $SM_LOOK_WHOLE=1, the select stage on the whole roster)
    if (SDL_getenv("SM_LOOK_WHOLE")) S.whole = atoi(SDL_getenv("SM_LOOK_WHOLE")) != 0;
    const char *lz = SDL_getenv("SM_LOOK_LOUPE");   // (screenshots: the loupe on, at this zoom)
    if (lz) S.loupe = true, S.zoom = atof(lz) >= 2.0 ? (f32)atof(lz) : 4.0F;
    // (screenshots: the lineup's options, "full,graded,grey,black,checker,empty"; the controls hidden)
    const char *lo = SDL_getenv("SM_LOOK_LINEUP");
    if (lo) {
        if (strstr(lo, "full")) S.art = 1;
        if (strstr(lo, "graded")) S.graded = true;
        if (strstr(lo, "grey")) S.backdrop = CSSV_BACK_GREY;
        if (strstr(lo, "black")) S.backdrop = CSSV_BACK_BLACK;
        if (strstr(lo, "checker")) S.backdrop = CSSV_BACK_CHECKER;
        if (strstr(lo, "empty")) S.portraits = false;
    }
    if (SDL_getenv("SM_LOOK_PANEL") && !strcmp(SDL_getenv("SM_LOOK_PANEL"), "0")) S.panel = false;
    // (screenshots: stage 3's page "0".."2", "cells" for the cells instead of the full portraits)
    const char *mp = SDL_getenv("SM_LOOK_MATCH");
    if (mp) {
        if (mp[0] >= '0' && mp[0] <= '2') S.page = mp[0] - '0';
        if (strstr(mp, "cells")) S.match_full = false;
    }
    // (screenshots: the fighters, "twelve", "skin" or "custom:ID,ID,...": up to twelve manifest ids)
    const char *fs = SDL_getenv("SM_LOOK_SET");
    if (fs) {
        if (!strcmp(fs, "skin")) S.set = SET_SKIN;
        else if (!strcmp(fs, "twelve")) S.set = SET_TWELVE;
        else if (!strncmp(fs, "custom:", 7)) {
            S.set = SET_CUSTOM;
            memset(S.custom, 0, sizeof S.custom);
            const char *p = fs + 7;
            for (s32 k = 0; k < CSSV_LINEUP_COLS && *p; k++) {
                const char *e = strchr(p, ',');
                const size_t n = e ? (size_t)(e - p) : strlen(p);
                snprintf(S.custom[k], sizeof S.custom[k], "%.*s", (int)(n < sizeof S.custom[k] ? n : sizeof S.custom[k] - 1), p);
                p += n + (e ? 1 : 0);
            }
        }
    }
    bakedart_init();
    bakedart_set_budget_ms(30.0F);
    bakedart_set_full_max(96);
    bakedart_keep_layers(S.keep ? KEEP_LAYERS : 0);
    cssview_set_settle(true);
    S.npreset = css_bg_list(S.presets, 64);
    for (s32 i = 0; i < S.npreset; i++)
        if (!strcmp(S.presets[i], css_bg_get())) S.sel = i;
    find_twelve();
    apply_args();
    build_select();
    place_players();
    // A/B: EDITED on screen, the still made again ($SM_LOOK_AB=saved: SAVED latched, for screenshots; $SM_LOOK_AB_BENCH=N:
    // N frames of timed swaps once the still is in)
    S.ab_saved = S.ab_latch = SDL_getenv("SM_LOOK_AB") && !strcmp(SDL_getenv("SM_LOOK_AB"), "saved");
    S.ab_down = 0;
    S.st_ok = false, S.cap = CAP_NONE, S.view = 0, S.view_since = 0;
    S.bench_n = SDL_getenv("SM_LOOK_AB_BENCH") ? atoi(SDL_getenv("SM_LOOK_AB_BENCH")) : 0, S.bench_i = 0, S.bench_prev_mode = -1, S.bench_flip = false;
    memset(S.bench_sum, 0, sizeof S.bench_sum), memset(S.bench_cnt, 0, sizeof S.bench_cnt), memset(S.bench_max, 0, sizeof S.bench_max);
    S.mouse_moved = false;
    S.open = true;
    S.m_on = false, S.m_tried = 0;
    game_look_set_current(&S.work.game);
    match_update();   // (stage 3 from the start: the match's session exists before the first frame)
}

extern "C" void lookstudio_close(void)
{
    if (!S.open) return;
    S.open = false;
    if (S.m_on && S.env.match.stop) S.env.match.stop(S.env.match.user);
    S.m_on = false;
    cssview_set_look(&S.saved);   // (the select screen goes back to the look file: the edits not saved are dropped)
    bakedart_keep_layers(0);
    bakedart_set_budget_ms(0.0F);
    bakedart_set_full_max(0);
    cssview_set_settle(false);
}

extern "C" bool lookstudio_is_open(void) { return S.open; }

// The portraits still coming in (the busy below without the A/B's still and bench).
static bool lookstudio_busy_base(void)
{
    if (!S.open) return false;
    return S.frame < 12 || S.cap != CAP_NONE || (dirty() && !ab_fresh()) || bakedart_pending() > 0 || models_portraits_pending(S.env.models) > 0 ||
           (S.stage == STAGE_MATCH && S.m_on && S.env.match.phase && S.env.match.phase(S.env.match.user) != SESSION_MATCH);
}

extern "C" bool lookstudio_busy(void)
{
    if (!S.open) return false;
    return lookstudio_busy_base() || S.bench_n > 0;   // (the A/B's still made, the edits back; then $SM_LOOK_AB_BENCH's frames)
}

extern "C" void lookstudio_shutdown(void)
{
    if (!S.inited) return;
    lookstudio_close();
    mesh_target_destroy(S.t);
    mesh_target_destroy(S.st);
    mesh_target_destroy(S.ht);
    S.t = S.st = S.ht = S.shown = NULL;
    S.st_ok = false;
    free(S.sc), free(S.fs);
    S.sc = NULL, S.fs = NULL;
    S.undo.clear();
    S.inited = false;
}

extern "C" void lookstudio_frame(void)
{
    if (!S.open) return;
    S.frame++;
    ImGuiIO &io = ImGui::GetIO();
    const bool was_saved = S.ab_saved;
    keys();
    if (S.bench_flip) S.ab_saved = S.ab_latch = !S.ab_saved, S.bench_flip = false;
    // the look the stage draws with: the edits, or the look file while the A/B's still is made offscreen (and the game
    // look: the portraits'; the match's is set at the end, for the next frame's match)
    cssview_set_look(S.cap == CAP_SAVED ? &S.saved : &S.work);
    match_update();
    const f32 sx = io.DisplayFramebufferScale.x > 0.0F ? io.DisplayFramebufferScale.x : 1.0F;
    const f32 sy = io.DisplayFramebufferScale.y > 0.0F ? io.DisplayFramebufferScale.y : 1.0F;
    const u32 fw = (u32)(io.DisplaySize.x * sx + 0.5F), fh = (u32)(io.DisplaySize.y * sy + 0.5F);
    const f32 panel_w = 430.0F;
    const bool dirt = dirty();
    const u64 vk = view_key(fw, fh, S.panel);
    if (vk != S.view) S.view = vk, S.view_since = S.frame;
    if (!css_look_equal(&S.work, &S.work_seen)) S.work_seen = S.work, S.work_since = S.frame;
    // P1 follows the mouse over the screen (not over the controls); a click locks in or out
    const bool over_ui = io.WantCaptureMouse;
    if (io.MouseDelta.x != 0.0F || io.MouseDelta.y != 0.0F) S.mouse_moved = true;
    const bool mouse_in = io.MousePos.x >= 0.0F && io.MousePos.y >= 0.0F && io.MousePos.x < io.DisplaySize.x && io.MousePos.y < io.DisplaySize.y;
    if (S.stage == STAGE_SELECT && S.fs && S.mouse_moved && mouse_in && !over_ui) {
        f32 x0, y0, x1, y1;
        ui_render_visible(fw, fh, &x0, &y0, &x1, &y1);
        const f32 ux = x0 + io.MousePos.x * sx / (f32)fw * (x1 - x0), uy = y0 + io.MousePos.y * sy / (f32)fh * (y1 - y0);
        mouse_player(ux, uy);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            MenuState *m = &S.fs->st.menus;
            if (m->ready[0]) m->ready[0] = 0, S.p1_locked = false;
            else if (m->hover & 1u) m->ready[0] = 1, S.p1_locked = true, css_cursor_to_cell(m, S.sc, 0, m->pick[0]);
        }
    }
    draw_stage(fw, fh, S.panel && S.stage != STAGE_SELECT ? panel_w * sx : 0.0F);
    MeshTarget *live = ab_after_draw(dirt);
    // on screen: SAVED, the still (a stale one never: the live view dimmed, "SAVED (updating)"); else the live view
    const bool show_still = S.ab_saved && dirt && ab_fresh();
    const bool dim = S.ab_saved && dirt && !show_still;
    S.shown = show_still ? S.st : live;
    if (S.bench_n > 0 && !lookstudio_busy_base()) ab_bench(S.ab_saved != was_saved);
    if (S.env.match.set_rect) {   // stage 3: the match left of the portraits' column (from the next frame)
        f32 col[4];
        match_column(fw, fh, S.panel ? panel_w * sx : 0.0F, col);
        S.env.match.set_rect(S.env.match.user, 0, 0, S.stage == STAGE_MATCH ? (s32)col[0] : 0, (s32)fh);
    }
    if (S.shown && S.stage != STAGE_MATCH) {
        ImGui::GetBackgroundDrawList()->AddImage(tex_id(mesh_target_native(S.shown)), ImVec2(0, 0), io.DisplaySize, ImVec2(0, 1), ImVec2(1, 0));
        if (dim) ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 150));
    } else if (S.shown) {   // the match is the app's frame; the portraits' column over it
        f32 col[4];
        match_column(fw, fh, S.panel ? panel_w * sx : 0.0F, col);
        const ImVec2 p0(col[0] / sx, col[1] / sy), p1((col[0] + col[2]) / sx, (col[1] + col[3]) / sy);
        const f32 u0 = col[0] / (f32)fw, u1 = (col[0] + col[2]) / (f32)fw;
        ImGui::GetBackgroundDrawList()->AddImage(tex_id(mesh_target_native(S.shown)), p0, p1, ImVec2(u0, 1), ImVec2(u1, 0));
        if (dim) ImGui::GetBackgroundDrawList()->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 150));
        ImGui::GetBackgroundDrawList()->AddText(ImVec2(p0.x + 8, p0.y + 6), IM_COL32(255, 255, 255, 200), "the portraits (game-lit)");
    }
    ab_overlay(dirt, io.DisplaySize.x - (S.panel ? panel_w : 0.0F));
    if (S.panel) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - panel_w, 0.0F), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(panel_w, io.DisplaySize.y), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.86F);
        if (ImGui::Begin("Look studio", &S.panel, ImGuiWindowFlags_NoSavedSettings)) {
            header();
            ImGui::PushItemWidth(-150.0F);
            fighters_panel();
            stage_panel();
            game_look_panel();
            look_panel();
            background_panel();
            if (ImGui::CollapsingHeader("Memory")) {
                BakedArtStats st;
                bakedart_stats(&st);
                ImGui::Text("%d portraits (%d cells, %d full), %d pending", (int)st.entries, (int)st.cells, (int)st.fulls, (int)st.pending);
                ImGui::Text("%.0f MB composites, %.0f MB scratch on the GPU", (double)st.gpu_bytes / 1048576.0, (double)st.scratch_bytes / 1048576.0);
                ImGui::Text("%.0f MB decoded layers kept", (double)st.kept_bytes / 1048576.0);
                if (ImGui::Checkbox("keep the layers (a look change re-composites without reading the cache)", &S.keep))
                    bakedart_keep_layers(S.keep ? KEEP_LAYERS : 0);
            }
            ImGui::PopItemWidth();
        }
        ImGui::End();
    } else {   // (where the controls went)
        ImGui::GetForegroundDrawList()->AddText(ImVec2(8.0F, io.DisplaySize.y - 20.0F), IM_COL32(255, 255, 255, 150), "Tab: the look studio");
    }
    // the loupe: the frame's pixels round the mouse (or P1's cursor), magnified
    if (S.loupe && S.shown) {
        f32 mx = io.MousePos.x, my = io.MousePos.y;
        if (!S.mouse_moved || !mouse_in) {
            if (S.stage == STAGE_SELECT && S.fs) {
                f32 x0, y0, x1, y1;
                ui_render_visible(fw, fh, &x0, &y0, &x1, &y1);
                const MenuState *m = &S.fs->st.menus;
                mx = (m->cursor_x[0] - x0) / (x1 - x0) * io.DisplaySize.x, my = (m->cursor_y[0] - y0) / (y1 - y0) * io.DisplaySize.y;
            } else {
                mx = io.DisplaySize.x * 0.3F, my = io.DisplaySize.y * 0.3F;
            }
        }
        const f32 L = S.loupe_size, half = L * 0.5F / S.zoom;
        ImVec2 p0(mx + 24.0F, my + 24.0F);
        if (p0.x + L > io.DisplaySize.x) p0.x = mx - 24.0F - L;
        if (p0.y + L > io.DisplaySize.y) p0.y = my - 24.0F - L;
        const ImVec2 p1(p0.x + L, p0.y + L);
        const f32 u0 = (mx - half) / io.DisplaySize.x, u1 = (mx + half) / io.DisplaySize.x;
        const f32 v0 = 1.0F - (my - half) / io.DisplaySize.y, v1 = 1.0F - (my + half) / io.DisplaySize.y;
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled(ImVec2(p0.x - 3, p0.y - 3), ImVec2(p1.x + 3, p1.y + 3), IM_COL32(0, 0, 0, 230));
        dl->AddImage(tex_id(mesh_target_native(S.shown)), p0, p1, ImVec2(u0, v0), ImVec2(u1, v1));
        dl->AddRect(ImVec2(p0.x - 3, p0.y - 3), ImVec2(p1.x + 3, p1.y + 3), IM_COL32(255, 255, 255, 200), 0.0F, 0, 1.5F);
        dl->AddRect(ImVec2(mx - half, my - half), ImVec2(mx + half, my + half), IM_COL32(255, 255, 255, 140));
        char t[32];
        snprintf(t, sizeof t, "x%.0f", (double)S.zoom);
        dl->AddText(ImVec2(p0.x + 6, p0.y + 4), IM_COL32(255, 255, 255, 230), t);
    }
    // the next frame's match (stage 3) in the game look on screen: the match renderer reads it per draw, nothing to
    // composite; the next lookstudio_frame sets the portraits' again before they draw
    game_look_set_current(S.ab_saved ? &S.saved.game : &S.work.game);
}

#else // !SM_IMGUI

extern "C" void lookstudio_open(const LookStudioEnv *, const LookStudioArgs *) {}
extern "C" void lookstudio_close(void) {}
extern "C" bool lookstudio_is_open(void) { return false; }
extern "C" void lookstudio_frame(void) {}
extern "C" bool lookstudio_busy(void) { return false; }
extern "C" void lookstudio_shutdown(void) {}

#endif
