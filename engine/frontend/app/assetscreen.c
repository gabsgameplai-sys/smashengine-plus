// assetscreen.c — see assetscreen.h. A page of the shell (immediate mode on its draw list, trophyscreen.c's palette and
// text helpers), the thumbnails and the viewer's model drawn after the list by assetscreen_scene.
#include "assetscreen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_thread.h>

#include "asset.h"
#include "assetthumb.h"
#include "mesh.h"
#include "ui/ui.h"
#include "ui_render.h"

// --- palette and text (the shell's, as trophyscreen.c) ------------------------------------------------------------------------

#define C_BG ui_rgba(12, 13, 20, 255)
#define C_PANEL ui_rgba(22, 24, 36, 240)
#define C_FRAME ui_rgba(78, 82, 120, 255)
#define C_BTN ui_rgba(34, 37, 56, 255)
#define C_BTN_FOCUS ui_rgba(60, 68, 110, 255)
#define C_TEXT ui_rgba(232, 232, 242, 255)
#define C_DIM ui_rgba(140, 142, 165, 255)
#define C_FAINT ui_rgba(80, 82, 98, 255)
#define C_ACCENT ui_rgba(255, 214, 110, 255)
#define C_TRACED ui_rgba(120, 220, 140, 255)
#define C_INFERRED ui_rgba(240, 200, 110, 255)
#define C_UNKNOWN ui_rgba(230, 120, 120, 255)

static void txt_face(UiDrawList *dl, u32 face, f32 x, f32 y, f32 h, u32 col, const char *s)
{
    char piece[UI_TEXT_MAX];
    size_t n = strlen(s), k = UI_TEXT_MAX - 1;
    for (size_t at = 0; at < n; at += k) {
        snprintf(piece, sizeof piece, "%.*s", (int)k, s + at);
        uidl_text_face(dl, face, x, y, h, col, piece);
        x += ui_text_w_face(face, piece, h);
    }
}
static void txt(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s) { txt_face(dl, UI_FACE_BODY, x, y, h, col, s); }
static f32 txt_w(const char *s, f32 h) { return ui_text_w_face(UI_FACE_BODY, s, h); }
static void txt_fit(UiDrawList *dl, u32 face, f32 x, f32 y, f32 w, f32 h, u32 col, const char *s)
{
    f32 tw = ui_text_w_face(face, s, h);
    if (tw > w && tw > 0.0F) h *= w / tw;
    txt_face(dl, face, x, y, h, col, s);
}
// Words wrapped to a width, down to ymax; returns the y after the last line.
static f32 wrap(UiDrawList *dl, f32 x, f32 y, f32 w, f32 h, f32 lh, f32 ymax, u32 col, const char *s)
{
    char line[256] = "";
    size_t nl = 0;
    const char *p = s;
    while (*p && y + lh <= ymax) {
        const char *e = p;
        while (*e && *e != ' ') e++;
        char word[128];
        size_t wl = (size_t)(e - p) < sizeof word - 1 ? (size_t)(e - p) : sizeof word - 1;
        memcpy(word, p, wl);
        word[wl] = 0;
        char trial[400];
        snprintf(trial, sizeof trial, "%s%s%s", line, nl ? " " : "", word);
        if (nl && txt_w(trial, h) > w) {
            txt_fit(dl, UI_FACE_BODY, x, y, w, h, col, line);   // (a word longer than the line shrinks to fit it)
            y += lh;
            snprintf(line, sizeof line, "%s", word);
        } else snprintf(line, sizeof line, "%s", trial);
        nl = strlen(line);
        p = e;
        while (*p == ' ') p++;
    }
    if (nl && y + lh <= ymax) {
        txt_fit(dl, UI_FACE_BODY, x, y, w, h, col, line);
        y += lh;
    }
    return y;
}
static void frame_rect(UiDrawList *dl, UiRect r, u32 fill, u32 border)
{
    uidl_rect(dl, r.x, r.y, r.w, r.h, fill);
    uidl_border(dl, r.x, r.y, r.w, r.h, border);
}
static u32 ev_col(u8 ev) { return ev == ASSET_EV_TRACED ? C_TRACED : ev == ASSET_EV_INFERRED ? C_INFERRED : C_UNKNOWN; }

// --- state --------------------------------------------------------------------------------------------------------------------

static const char *const kGameLabel[MGAME_COUNT] = { "SUPER SMASH BROS.", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };

typedef struct Node {
    char path[ASSET_GROUP_MAX];   // "Stages/Fountain of Dreams"
    s16 depth;
    s32 parent;
    bool open;
    s32 count;                    // assets at or under it
} Node;

#define COLS 6
#define ROWS 4
#define THUMBS 64   // thumbnails kept on the GPU
#define LOADED 6    // models kept loaded by the viewer

enum { FOCUS_TREE, FOCUS_GRID, FOCUS_VIEW };

static struct {
    bool up;
    s32 games[MGAME_COUNT], ngames, gi;
    s32 tree_game;   // the game the tree below is of
    Node *nodes;
    s32 nnodes;
    s32 sel_node, tree_top;
    s32 tree_snap;   // the selection the tree last scrolled to (it follows the selection only when that moves)
    s32 *items;      // the selected node's assets (game indices)
    s32 nitems, items_node;
    s32 grid_sel, grid_top;
    s32 focus;
    // the viewer
    s32 cur;         // game index shown, -1
    AssetInfo info;
    AssetRef ref;
    bool loaded, failed;
    bool pending;    // its model is being read on the worker (PREPARE_JOB); loaded when that ends
    s32 clip;
    f32 frame;
    bool playing;
    u32 flags;
    u8 light;
    f32 yaw, pitch, dist;
    f32 last_mx, last_my;
    bool dragging;
    u64 last_ns;
    // screenshots: held view
    bool held;
    // the 3D rectangles (UI space) the scene pass fills
    UiRect view_rect, cells[COLS * ROWS];
    s32 cell_item[COLS * ROWS];
    s32 ncells;
    // thumbnails on the GPU
    struct { s32 game, idx; MeshImage *im; bool failed; u64 used; } th[THUMBS];
    u64 tick;
    struct { s32 game, idx; } loaded_ring[LOADED];
    bool thumbs_all;   // render every visible thumbnail this frame (screenshots)
    struct { s32 game, idx; } prepared[32];   // the last items the worker read (a hint: the provider knows for sure)
    s32 nprepared;
} S = { .tree_snap = -1, .cur = -1, .items_node = -1, .tree_game = -1, .dist = 1.0F, .yaw = 0.6F, .pitch = 0.3F, .clip = -1 };

static void refresh_games(void)
{
    S.ngames = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (asset_count(g) > 0) S.games[S.ngames++] = g;
    if (S.gi >= S.ngames) S.gi = 0;
}

bool assetscreen_available(void)
{
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (asset_count(g) > 0) return true;
    return false;
}

static s32 node_find(const char *path)
{
    for (s32 i = 0; i < S.nnodes; i++)
        if (!strcmp(S.nodes[i].path, path)) return i;
    return -1;
}

static int node_cmp(const void *a, const void *b) { return strcmp(((const Node *)a)->path, ((const Node *)b)->path); }

// The tree of a game's groups: every prefix of every asset's group path is a node.
static void build_tree(s32 game)
{
    free(S.nodes);
    S.nodes = NULL;
    S.nnodes = 0;
    s32 cap = 0, n = asset_count(game);
    for (s32 i = 0; i < n; i++) {
        AssetInfo in;
        if (!asset_info(game, i, &in)) continue;
        char path[ASSET_GROUP_MAX];
        snprintf(path, sizeof path, "%s", in.group[0] ? in.group : "Other");
        for (char *c = path;; c++) {
            if (*c && *c != '/') continue;
            char keep = *c;
            *c = 0;
            s32 at = -1;
            for (s32 k = S.nnodes - 1; k >= 0 && k >= S.nnodes - 64; k--)   // (the same groups come in runs: look back a little first)
                if (!strcmp(S.nodes[k].path, path)) at = k;
            if (at < 0) at = node_find(path);
            if (at < 0) {
                if (S.nnodes == cap) {
                    cap = cap ? cap * 2 : 256;
                    S.nodes = realloc(S.nodes, sizeof *S.nodes * (size_t)cap);
                }
                Node *nd = &S.nodes[S.nnodes++];
                memset(nd, 0, sizeof *nd);
                snprintf(nd->path, sizeof nd->path, "%s", path);
                at = S.nnodes - 1;
            }
            S.nodes[at].count++;
            *c = keep;
            if (!keep) break;
        }
    }
    qsort(S.nodes, (size_t)S.nnodes, sizeof *S.nodes, node_cmp);
    for (s32 i = 0; i < S.nnodes; i++) {
        Node *nd = &S.nodes[i];
        nd->depth = 0;
        for (const char *c = nd->path; *c; c++) nd->depth += *c == '/';
        char par[ASSET_GROUP_MAX];
        snprintf(par, sizeof par, "%s", nd->path);
        char *slash = strrchr(par, '/');
        nd->parent = -1;
        if (slash) {
            *slash = 0;
            nd->parent = node_find(par);
        }
    }
    S.tree_game = game;
    S.sel_node = S.tree_top = 0;
    S.tree_snap = -1;
    S.items_node = -1;
}

static bool visible(s32 i)
{
    for (s32 p = S.nodes[i].parent; p >= 0; p = S.nodes[p].parent)
        if (!S.nodes[p].open) return false;
    return true;
}

static void build_items(s32 game)
{
    if (S.items_node == S.sel_node) return;
    free(S.items);
    S.items = NULL;
    S.nitems = 0;
    S.items_node = S.sel_node;
    S.grid_sel = S.grid_top = 0;
    if (S.sel_node < 0 || S.sel_node >= S.nnodes) return;
    const char *path = S.nodes[S.sel_node].path;
    size_t pl = strlen(path);
    s32 n = asset_count(game), cap = 0;
    for (s32 i = 0; i < n; i++) {
        AssetInfo in;
        if (!asset_info(game, i, &in)) continue;
        if (strncmp(in.group, path, pl) || (in.group[pl] && in.group[pl] != '/')) continue;
        if (S.nitems == cap) {
            cap = cap ? cap * 2 : 64;
            S.items = realloc(S.items, sizeof *S.items * (size_t)cap);
        }
        S.items[S.nitems++] = i;
    }
}

// --- the worker: a provider's prepare (asset.h) off the render thread ----------------------------------------------------------
// One item at a time. A model's files are read and parsed there while the UI keeps drawing; the render thread then only uploads it
// (the provider's load). Interactive only: a screenshot (thumbs_all) loads in place, so its frame holds what it asked for.

static struct {
    SDL_Thread *th;
    SDL_AtomicInt done;
    s32 game, idx;          // -1: idle
    const AssetProvider *p;
    int index;
} J = { .idx = -1 };

static int job_thread(void *u)
{
    (void)u;
    J.p->prepare(J.p->ctx, J.index);
    SDL_SetAtomicInt(&J.done, 1);   // (a full barrier: the provider's writes are seen by the render thread after it reads this)
    return 0;
}

static bool prepared(s32 game, s32 idx)
{
    for (s32 i = 0; i < S.nprepared; i++)
        if (S.prepared[i].game == game && S.prepared[i].idx == idx) return true;
    return false;
}

static void prepared_forget(s32 game, s32 idx)
{
    for (s32 i = 0; i < S.nprepared; i++)
        if (S.prepared[i].game == game && S.prepared[i].idx == idx) S.prepared[i] = S.prepared[--S.nprepared], i--;
}

static void job_finish(void)
{
    SDL_WaitThread(J.th, NULL);
    J.th = NULL;
    if (S.nprepared == (s32)(sizeof S.prepared / sizeof S.prepared[0])) memmove(&S.prepared[0], &S.prepared[1], sizeof S.prepared[0] * (size_t)--S.nprepared);
    S.prepared[S.nprepared].game = J.game, S.prepared[S.nprepared].idx = J.idx, S.nprepared++;
    J.idx = -1;
}

// Whether the worker is busy (finishing a job that has ended).
static bool job_busy(void)
{
    if (J.idx < 0) return false;
    if (!SDL_GetAtomicInt(&J.done)) return true;
    job_finish();
    return false;
}

static void job_wait(void)
{
    if (J.idx >= 0) job_finish();
}


// The provider of game index `idx` when it reads off the render thread (and this isn't a screenshot), else NULL.
static const AssetProvider *async_provider(s32 game, s32 idx, int *index)
{
    int slot;
    if (S.thumbs_all || !asset_locate(game, idx, &slot, index)) return NULL;
    const AssetProvider *p = asset_provider_at(slot);
    return p && p->prepare ? p : NULL;
}

static bool job_start(s32 game, s32 idx)
{
    int index;
    const AssetProvider *p = async_provider(game, idx, &index);
    if (!p || job_busy()) return false;
    SDL_SetAtomicInt(&J.done, 0);
    J.game = game, J.idx = idx, J.p = p, J.index = index;
    J.th = SDL_CreateThread(job_thread, "assetprep", NULL);
    if (!J.th) {   // (no thread: read it here)
        p->prepare(p->ctx, index);
        SDL_SetAtomicInt(&J.done, 1);
        J.th = NULL;
        if (S.nprepared < (s32)(sizeof S.prepared / sizeof S.prepared[0])) S.prepared[S.nprepared].game = game, S.prepared[S.nprepared].idx = idx, S.nprepared++;
        J.idx = -1;
    }
    return true;
}

static void unload_game_index(s32 game, s32 idx)
{
    if (J.idx == idx && J.game == game) job_wait();
    prepared_forget(game, idx);
    int slot, index;
    if (!asset_locate(game, idx, &slot, &index)) return;
    asset_ref_unload((AssetRef){ (s16)slot, index });
}

static void thumbs_drop(void)
{
    for (int i = 0; i < THUMBS; i++) {
        if (S.th[i].im) mesh_image_destroy(S.th[i].im);
        memset(&S.th[i], 0, sizeof S.th[i]);
        S.th[i].idx = -1;
    }
}

void assetscreen_release(void)
{
    job_wait();
    S.pending = false;
    thumbs_drop();
    for (int i = 0; i < LOADED; i++)
        if (S.loaded_ring[i].idx >= 0 && S.up) unload_game_index(S.loaded_ring[i].game, S.loaded_ring[i].idx);
    for (int i = 0; i < LOADED; i++) S.loaded_ring[i].idx = -1;
    free(S.nodes), free(S.items);
    S.nodes = NULL, S.items = NULL;
    S.nnodes = S.nitems = 0;
    S.items_node = S.tree_game = S.cur = -1;
    S.up = false;
}

static void view_reset(void)
{
    if (S.held) return;
    S.yaw = 0.6F, S.pitch = 0.3F, S.dist = 1.0F;
}

// Load the viewer's item (S.ref) on this thread: after the worker read it, only its upload.
static void view_load(void)
{
    const AssetProvider *p = asset_provider_at(S.ref.slot);
    S.loaded = p && p->load && p->load(p->ctx, S.ref.index);
    S.failed = !S.loaded;
    asset_ref_info(S.ref, &S.info);   // (after the load: bounds, clips)
    if (!S.held && S.info.nclips && S.loaded) S.clip = 0, S.playing = true;
}

// Show game index `idx` in the viewer (load it; the last LOADED stay loaded).
static void show(s32 game, s32 idx)
{
    if (S.cur == idx && S.tree_game == game) return;
    S.cur = idx;
    S.loaded = S.failed = false;
    if (!S.held) S.clip = -1, S.frame = 0.0F, S.playing = false;
    view_reset();
    int slot, index;
    if (!asset_locate(game, idx, &slot, &index)) return;
    S.ref = (AssetRef){ (s16)slot, index };
    bool held = false;
    for (int i = 0; i < LOADED; i++) held |= S.loaded_ring[i].idx == idx && S.loaded_ring[i].game == game;
    if (!held) {
        if (S.loaded_ring[LOADED - 1].idx >= 0) unload_game_index(S.loaded_ring[LOADED - 1].game, S.loaded_ring[LOADED - 1].idx);
        memmove(&S.loaded_ring[1], &S.loaded_ring[0], sizeof S.loaded_ring[0] * (LOADED - 1));
        S.loaded_ring[0].game = game, S.loaded_ring[0].idx = idx;
    }
    S.pending = false;
    int pi;
    if (async_provider(game, idx, &pi) && !prepared(game, idx)) {   // (read on the worker; view_poll loads it when that ends)
        S.pending = true;
        asset_ref_info(S.ref, &S.info);
        job_start(game, idx);
        return;
    }
    view_load();
}

// The viewer's item read on the worker: start it when the worker is free, load it when it's read.
static void view_poll(void)
{
    if (!S.pending || S.cur < 0) return;
    if (S.thumbs_all) job_wait();   // (a screenshot waits for the worker)
    if (job_busy()) return;
    if (!prepared(S.tree_game, S.cur) && job_start(S.tree_game, S.cur)) return;
    S.pending = false;
    view_load();
}

bool assetscreen_open(Shell *sh, s32 game, const char *spec)
{
    refresh_games();
    if (!S.ngames) return false;
    if (!S.up)
        for (int i = 0; i < LOADED; i++) S.loaded_ring[i].idx = -1;
    if (!S.up) thumbs_drop();
    s32 gi = 0;
    if (game >= 0) {
        gi = -1;
        for (s32 i = 0; i < S.ngames; i++)
            if (S.games[i] == game) gi = i;
        if (gi < 0) return false;
    }
    S.gi = gi;
    s32 g = S.games[gi];
    build_tree(g);
    S.focus = FOCUS_TREE;
    if (spec && spec[0]) {
        AssetRef r;
        AssetInfo in;
        if (strchr(spec, '#') && asset_lookup(spec, &r) && asset_ref_info(r, &in)) {   // an id: the viewer on it
            s32 at = node_find(in.group);
            for (s32 p = at; p >= 0; p = S.nodes[p].parent) S.nodes[p].open = true;
            S.sel_node = at;
            build_items(g);
            for (s32 i = 0; i < S.nitems; i++) {
                AssetInfo t;
                if (asset_info(g, S.items[i], &t) && !strcmp(t.id, in.id)) S.grid_sel = i;
            }
            S.focus = FOCUS_VIEW;
        } else {
            s32 at = node_find(spec);
            if (at < 0) return false;
            for (s32 p = at; p >= 0; p = S.nodes[p].parent) S.nodes[p].open = true;
            S.sel_node = at;
            S.focus = FOCUS_GRID;
        }
    }
    S.up = true;
    shell_open(sh, SHELL_ASSETS);
    return true;
}

void assetscreen_set_view(s32 clip, f32 frame, u32 flags, f32 yaw_deg, s32 light)
{
    S.held = true;
    S.clip = clip, S.frame = frame, S.flags = flags, S.playing = false;
    S.yaw = yaw_deg * 3.14159265F / 180.0F;
    if (light >= 0 && light < ASSET_LIGHT_COUNT) S.light = (u8)light;
    S.thumbs_all = true;
}

void assetscreen_thumbs_all(void) { S.thumbs_all = true; }

// --- the page -----------------------------------------------------------------------------------------------------------------

#define ROW_H 6.2F

static const char *const kLight[ASSET_LIGHT_COUNT] = { "GAME", "STUDIO", "FLAT", "BACK" };

// The shown asset's id to the clipboard (for notes; `--assets ID` opens it again), with the shell's message.
static void copy_id(Shell *sh, u64 now_ns)
{
    if (!S.info.id[0]) return;
    SDL_SetClipboardText(S.info.id);
    snprintf(sh->message, sizeof sh->message, "COPIED %s", S.info.id);
    sh->message_ns = now_ns;
}

bool assetscreen_page(Shell *sh, UiDrawList *dl, const f32 vis[4], u64 now_ns)
{
    S.ncells = 0;
    refresh_games();
    uidl_rect(dl, vis[0], vis[1], vis[2] - vis[0], vis[3] - vis[1], C_BG);
    uidl_text_face(dl, UI_FACE_TITLE, 8.0F, 6.0F, 7.0F, C_TEXT, "ASSETS");
    UiRect back = { 270.0F, 5.0F, 42.0F, 9.0F };
    bool hover_back = ui_hit(back, sh->mx, sh->my);
    frame_rect(dl, back, hover_back ? C_BTN_FOCUS : C_BTN, hover_back ? C_ACCENT : C_FRAME);
    txt(dl, back.x + (back.w - txt_w("BACK", 3.6F)) * 0.5F, back.y + 2.6F, 3.6F, C_TEXT, "BACK");
    if (sh->clicked && hover_back) return true;
    if (!S.ngames) {
        txt(dl, 8.0F, 24.0F, 3.6F, C_DIM, "NO ASSETS: OPEN A GAME THAT HAS A CATALOGUE (MELEE).");
        return sh->back;
    }
    s32 g = S.games[S.gi];
    if (S.tree_game != g) build_tree(g);

    // the game tabs
    {
        f32 x = 12.0F + ui_text_w_face(UI_FACE_TITLE, "ASSETS", 7.0F);
        for (s32 i = 0; i < S.ngames; i++) {
            const char *lbl = kGameLabel[S.games[i]];
            f32 w = txt_w(lbl, 3.8F) + 6.0F;
            UiRect t = { x, 7.0F, w, 8.0F };
            bool on = i == S.gi;
            if (sh->clicked && ui_hit(t, sh->mx, sh->my) && i != S.gi) {
                S.gi = i;
                g = S.games[i];
                build_tree(g);
                S.focus = FOCUS_TREE;
            }
            frame_rect(dl, t, on ? C_BTN_FOCUS : C_BTN, on ? C_ACCENT : C_FRAME);
            txt(dl, t.x + 3.0F, t.y + 2.2F, 3.8F, on ? C_ACCENT : C_DIM, lbl);
            x += w + 2.0F;
        }
        char total[48];
        snprintf(total, sizeof total, "%d ASSETS", asset_count(g));
        txt(dl, x + 4.0F, 9.0F, 3.2F, C_FAINT, total);
    }

    // input: keys of the viewer (shell.key: the last other key pressed)
    s32 key = sh->key;
    const f32 top_y = 20.0F, bottom_y = 166.0F;
    UiRect tree = { 6.0F, top_y, 92.0F, bottom_y - top_y };

    // --- the tree ---
    s32 vis_rows[1024], nvis = 0;
    for (s32 i = 0; i < S.nnodes && nvis < 1024; i++)
        if (visible(i)) vis_rows[nvis++] = i;
    s32 at = 0;
    for (s32 k = 0; k < nvis; k++)
        if (vis_rows[k] == S.sel_node) at = k;
    if (S.focus == FOCUS_TREE) {
        if (sh->nav_dy && nvis) at = (at + sh->nav_dy + nvis) % nvis, S.sel_node = vis_rows[at];
        Node *nd = S.nnodes ? &S.nodes[S.sel_node] : NULL;
        bool has_kids = nd && S.sel_node + 1 < S.nnodes && S.nodes[S.sel_node + 1].parent == S.sel_node;
        if (nd && sh->nav_dx > 0) {
            if (has_kids && !nd->open) nd->open = true;
            else S.focus = FOCUS_GRID;
        } else if (nd && sh->nav_dx < 0) {
            if (nd->open) nd->open = false;
            else if (nd->parent >= 0) S.sel_node = nd->parent;
        } else if (nd && sh->accept) {
            if (has_kids) nd->open = !nd->open;
            else S.focus = FOCUS_GRID;
        } else if (sh->back) return true;
    }
    frame_rect(dl, tree, C_PANEL, S.focus == FOCUS_TREE ? C_ACCENT : C_FRAME);
    {
        s32 rows = (s32)((tree.h - 4.0F) / ROW_H);
        nvis = 0;
        for (s32 i = 0; i < S.nnodes && nvis < 1024; i++)
            if (visible(i)) vis_rows[nvis++] = i;
        for (s32 k = 0; k < nvis; k++)
            if (vis_rows[k] == S.sel_node) at = k;
        if (S.sel_node != S.tree_snap) {   // (only when the selection moved: the wheel scrolls past it)
            if (at < S.tree_top) S.tree_top = at;
            if (at >= S.tree_top + rows) S.tree_top = at - rows + 1;
            S.tree_snap = S.sel_node;
        }
        if (S.tree_top > nvis - rows) S.tree_top = nvis - rows;
        if (S.tree_top < 0) S.tree_top = 0;
        if (ui_hit(tree, sh->mx, sh->my)) {
            if (sh->wheel_up) S.tree_top = S.tree_top > 3 ? S.tree_top - 3 : 0;
            if (sh->wheel_down && S.tree_top + rows < nvis) S.tree_top += 3;
        }
        for (s32 r = 0; r < rows && S.tree_top + r < nvis; r++) {
            s32 i = vis_rows[S.tree_top + r];
            Node *nd = &S.nodes[i];
            UiRect row = { tree.x + 1.5F, tree.y + 2.0F + (f32)r * ROW_H, tree.w - 5.0F, ROW_H - 0.5F };
            bool on = i == S.sel_node;
            bool kids = i + 1 < S.nnodes && S.nodes[i + 1].parent == i;
            if (sh->clicked && ui_hit(row, sh->mx, sh->my)) {
                if (on && kids) nd->open = !nd->open;
                S.sel_node = i;
                S.focus = FOCUS_TREE;
            }
            if (on) frame_rect(dl, row, C_BTN_FOCUS, S.focus == FOCUS_TREE ? C_ACCENT : C_FRAME);
            f32 x = row.x + 1.0F + 3.0F * (f32)nd->depth;
            if (kids) txt(dl, x, row.y + 1.4F, 3.0F, C_FAINT, nd->open ? "-" : "+");
            const char *leaf = strrchr(nd->path, '/');
            leaf = leaf ? leaf + 1 : nd->path;
            char lbl[ASSET_GROUP_MAX + 16];
            snprintf(lbl, sizeof lbl, "%s (%d)", leaf, (int)nd->count);
            txt_fit(dl, UI_FACE_BODY, x + 3.0F, row.y + 1.2F, row.x + row.w - x - 4.0F, 3.3F, on ? C_TEXT : C_DIM, lbl);
        }
        if (nvis > rows) {
            f32 th = tree.h - 4.0F, kh = th * (f32)rows / (f32)nvis;
            uidl_rect(dl, tree.x + tree.w - 2.5F, tree.y + 2.0F + th * (f32)S.tree_top / (f32)nvis, 1.2F, kh, C_FRAME);
        }
    }
    build_items(g);

    // --- the grid ---
    UiRect area = { 102.0F, top_y, 212.0F, bottom_y - top_y };
    if (S.focus == FOCUS_GRID) {
        if (sh->nav_dx < 0 && S.grid_sel % COLS == 0) S.focus = FOCUS_TREE;
        else if (sh->nav_dx) S.grid_sel += sh->nav_dx;
        S.grid_sel += sh->nav_dy * COLS;
        if (S.grid_sel < 0) S.grid_sel = 0;
        if (S.grid_sel >= S.nitems) S.grid_sel = S.nitems - 1;
        if (S.nitems && sh->accept) S.focus = FOCUS_VIEW;
        else if (sh->back) S.focus = FOCUS_TREE;
    } else if (S.focus == FOCUS_VIEW) {
        if (sh->back) S.focus = FOCUS_GRID;
        if (sh->nav_dx && S.nitems) S.grid_sel = (S.grid_sel + sh->nav_dx + S.nitems) % S.nitems;
        if (sh->nav_dy && S.info.nclips) {
            S.clip += sh->nav_dy;
            if (S.clip < -1) S.clip = (s32)S.info.nclips - 1;
            if (S.clip >= (s32)S.info.nclips) S.clip = -1;
            S.frame = 0.0F;
        }
        if (sh->accept) S.playing = !S.playing;
        if (key == SDL_SCANCODE_W) S.flags ^= ASSET_DRAW_WIRE;
        if (key == SDL_SCANCODE_X) S.flags ^= ASSET_DRAW_BOUNDS;
        if (key == SDL_SCANCODE_L) S.light = (u8)((S.light + 1) % ASSET_LIGHT_COUNT);
        if (key == SDL_SCANCODE_R) S.yaw = 0.6F, S.pitch = 0.3F, S.dist = 1.0F;
        if (key == SDL_SCANCODE_LEFTBRACKET) S.playing = false, S.frame = fmaxf(S.frame - 1.0F, 0.0F);
        if (key == SDL_SCANCODE_RIGHTBRACKET) S.playing = false, S.frame += 1.0F;
        if (key == SDL_SCANCODE_HOME) S.frame = 0.0F, S.playing = true;   // restart (an effect replays from its spawn)
    }
    if (key == SDL_SCANCODE_C) copy_id(sh, now_ns);   // (the grid's selection too: the info panel shows it)
    if (S.focus != FOCUS_VIEW) {
        f32 cw = area.w / COLS, ch = area.h / ROWS;
        if (S.grid_sel < S.grid_top) S.grid_top = S.grid_sel - S.grid_sel % COLS;
        if (S.grid_sel >= S.grid_top + COLS * ROWS) S.grid_top = S.grid_sel - S.grid_sel % COLS - COLS * (ROWS - 1);
        // The wheel scrolls a row and Page Up / Down a page; the selection moves with the rows so the keep-it-visible
        // rule above doesn't pull the grid back to it next frame.
        s32 rows = 0;
        if (ui_hit(area, sh->mx, sh->my)) rows = (sh->wheel_down ? 1 : 0) - (sh->wheel_up ? 1 : 0);
        if (key == SDL_SCANCODE_PAGEDOWN) rows = ROWS;
        if (key == SDL_SCANCODE_PAGEUP) rows = -ROWS;
        for (; rows > 0 && S.grid_top + COLS * ROWS < S.nitems; rows--) S.grid_top += COLS, S.grid_sel += COLS;
        for (; rows < 0 && S.grid_top >= COLS; rows++) S.grid_top -= COLS, S.grid_sel -= COLS;
        if (S.grid_sel >= S.nitems) S.grid_sel = S.nitems - 1;
        if (S.grid_sel < 0) S.grid_sel = 0;
        if (S.grid_top < 0) S.grid_top = 0;
        for (s32 k = 0; k < COLS * ROWS && S.grid_top + k < S.nitems; k++) {
            s32 i = S.grid_top + k;
            UiRect cell = { area.x + (f32)(k % COLS) * cw + 0.8F, area.y + (f32)(k / COLS) * ch + 0.8F, cw - 1.6F, ch - 1.6F };
            bool on = i == S.grid_sel;
            if (sh->clicked && ui_hit(cell, sh->mx, sh->my)) {
                if (on) S.focus = FOCUS_VIEW;
                S.grid_sel = i;
                if (S.focus != FOCUS_VIEW) S.focus = FOCUS_GRID;
            }
            frame_rect(dl, cell, ui_rgba(8, 8, 28, 255), on ? (S.focus == FOCUS_GRID ? C_ACCENT : C_TEXT) : C_FRAME);
            AssetInfo in;
            if (!asset_info(g, S.items[i], &in)) continue;
            uidl_rect(dl, cell.x + 1.0F, cell.y + cell.h - 2.2F, 2.0F, 1.2F, ev_col(in.evidence));
            txt_fit(dl, UI_FACE_BODY, cell.x + 3.6F, cell.y + cell.h - 3.6F, cell.w - 4.6F, 2.6F, on ? C_TEXT : C_DIM, in.name);
            S.cells[S.ncells] = (UiRect){ cell.x + 1.0F, cell.y + 1.0F, cell.w - 2.0F, cell.h - 5.4F };
            S.cell_item[S.ncells++] = S.items[i];
        }
        char pos[64];
        snprintf(pos, sizeof pos, "%d / %d IN %s", S.nitems ? (int)S.grid_sel + 1 : 0, (int)S.nitems,
                 S.nnodes ? S.nodes[S.sel_node].path : "");
        txt_fit(dl, UI_FACE_BODY, area.x, bottom_y + 1.8F, area.w, 3.0F, C_DIM, pos);
        txt_fit(dl, UI_FACE_BODY, 8.0F, 172.0F, 304.0F, 2.8F, C_FAINT,
                "ARROWS: MOVE   WHEEL / PG UP PG DN: SCROLL   C: COPY ID   ENTER / A: OPEN   ESC / B: BACK   (GREEN TRACED FROM THE GAME'S CODE, AMBER INFERRED, RED NOT YET UNDERSTOOD)");
        if (S.cur >= 0) {   // (the viewer's model stays loaded in the ring; nothing shows now)
            S.cur = -1;
        }
        return false;
    }

    // --- the viewer ---
    if (S.nitems) show(g, S.items[S.grid_sel]);
    UiRect box = { 102.0F, top_y, 128.0F, 122.0F }, info = { 234.0F, top_y, 80.0F, bottom_y - top_y };
    frame_rect(dl, box, ui_rgba(8, 8, 28, 255), C_ACCENT);
    S.view_rect = (UiRect){ box.x + 1.0F, box.y + 1.0F, box.w - 2.0F, box.h - 2.0F };
    if (S.pending) txt(dl, box.x + 6.0F, box.y + box.h * 0.5F, 3.4F, C_DIM, "LOADING...");
    else if (S.failed) txt(dl, box.x + 6.0F, box.y + box.h * 0.5F, 3.4F, C_DIM, "THIS ASSET DID NOT LOAD");
    // orbit (drag) and zoom (wheel)
    if (ui_hit(box, sh->mx, sh->my)) {
        if (sh->clicked) S.dragging = true, S.last_mx = sh->mx, S.last_my = sh->my;
        if (sh->wheel_up) S.dist *= 0.88F;
        if (sh->wheel_down) S.dist /= 0.88F;
    }
    if (S.dragging) {
        if (!sh->mouse_down) S.dragging = false;
        S.yaw -= (sh->mx - S.last_mx) * 0.04F;
        S.pitch += (sh->my - S.last_my) * 0.03F;
        S.pitch = fmaxf(fminf(S.pitch, 1.5F), -1.5F);
        S.last_mx = sh->mx, S.last_my = sh->my;
    }
    // time: the clip plays at 60 frames a second
    if (S.playing && S.last_ns && !S.held) S.frame += (f32)((double)(now_ns - S.last_ns) * 1e-9 * 60.0);
    S.last_ns = now_ns;
    AssetClip clip;
    memset(&clip, 0, sizeof clip);
    const AssetProvider *p = asset_provider_at(S.ref.slot);
    bool has_clip = S.clip >= 0 && p && p->clip && p->clip(p->ctx, S.ref.index, S.clip, &clip);
    if (has_clip && clip.frames > 0.0F && S.frame > clip.frames) S.frame = clip.loops ? fmodf(S.frame, clip.frames) : clip.frames;
    {   // the clip line and the toggles
        char line[160];
        if (has_clip) snprintf(line, sizeof line, "CLIP %d/%d %s  FRAME %.0f/%.0f%s%s", (int)S.clip + 1, (int)S.info.nclips, clip.name, (double)S.frame,
                               (double)clip.frames, clip.loops ? " LOOP" : "", S.playing ? "" : "  PAUSED");
        else snprintf(line, sizeof line, "%s", S.info.nclips ? "REST POSE (UP / DOWN: CLIPS)" : "NO CLIPS");
        txt_fit(dl, UI_FACE_BODY, box.x, box.y + box.h + 2.0F, box.w, 3.0F, C_DIM, line);
        if (has_clip && clip.frames > 0.0F) {   // the scrub bar (click to seek)
            UiRect bar = { box.x, box.y + box.h + 6.5F, box.w, 2.0F };
            uidl_rect(dl, bar.x, bar.y, bar.w, bar.h, C_BTN);
            uidl_rect(dl, bar.x, bar.y, bar.w * fminf(S.frame / clip.frames, 1.0F), bar.h, C_ACCENT);
            if (sh->clicked && ui_hit((UiRect){ bar.x, bar.y - 1.5F, bar.w, bar.h + 3.0F }, sh->mx, sh->my))
                S.frame = (sh->mx - bar.x) / bar.w * clip.frames, S.playing = false;
        }
        snprintf(line, sizeof line, "W WIRE %s   X BOUNDS %s   L LIGHT %s   R RESET   C COPY ID", S.flags & ASSET_DRAW_WIRE ? "ON" : "OFF",
                 S.flags & ASSET_DRAW_BOUNDS ? "ON" : "OFF", kLight[S.light]);
        txt_fit(dl, UI_FACE_BODY, box.x, box.y + box.h + 10.5F, box.w, 2.8F, C_FAINT, line);
    }
    txt_fit(dl, UI_FACE_BODY, 8.0F, 172.0F, 304.0F, 2.8F, C_FAINT,
            "LEFT RIGHT: PREVIOUS / NEXT   UP DOWN: CLIP   SPACE: PLAY / PAUSE   [ ]: STEP   HOME: RESTART   DRAG: ORBIT   WHEEL: ZOOM   ESC: GRID");

    // the info panel: name, group, id, role and evidence, the note
    frame_rect(dl, info, C_PANEL, C_FRAME);
    f32 tx = info.x + 3.0F, tw = info.w - 6.0F, y = info.y + 3.0F, ymax = info.y + info.h - 2.0F;
    y = wrap(dl, tx, y, tw, 3.6F, 4.2F, y + 13.0F, C_ACCENT, S.info.name) + 1.0F;
    y = wrap(dl, tx, y, tw, 2.6F, 3.2F, y + 10.0F, C_DIM, S.info.group) + 1.5F;
    txt(dl, tx, y, 2.6F, C_FAINT, "ID");
    if (S.info.id[0]) {   // the copy button, beside the label
        UiRect cb = { tx + tw - 18.0F, y - 0.8F, 18.0F, 4.2F };
        bool hov = ui_hit(cb, sh->mx, sh->my);
        frame_rect(dl, cb, hov ? C_BTN_FOCUS : C_BTN, hov ? C_ACCENT : C_FRAME);
        txt(dl, cb.x + (cb.w - txt_w("COPY ID", 2.5F)) * 0.5F, cb.y + 0.9F, 2.5F, hov ? C_TEXT : C_DIM, "COPY ID");
        if (sh->clicked && hov) copy_id(sh, now_ns);
    }
    y = wrap(dl, tx, y + 4.6F, tw, 2.7F, 3.2F, y + 14.4F, C_TEXT, S.info.id) + 1.5F;
    char line[160];
    snprintf(line, sizeof line, "%s%s%s  |  %s", S.info.role[0] ? "ROLE " : "", S.info.role, S.info.role[0] ? "" : "ROLE NOT YET UNDERSTOOD",
             asset_kind_name(S.info.kind));
    txt_fit(dl, UI_FACE_BODY, tx, y, tw, 2.7F, C_DIM, line);
    y += 3.8F;
    snprintf(line, sizeof line, "EVIDENCE: %s", asset_evidence_name(S.info.evidence));
    txt(dl, tx, y, 2.8F, ev_col(S.info.evidence), line);
    y += 3.8F;
    y = wrap(dl, tx, y, tw, 2.5F, 3.0F, y + 18.0F, C_DIM, S.info.ref) + 1.5F;
    uidl_rect(dl, tx, y - 0.5F, tw, 0.5F, C_FRAME);
    y += 1.5F;
    if (S.info.has_bounds) {
        snprintf(line, sizeof line, "SIZE %.1f x %.1f x %.1f", (double)(S.info.bmax[0] - S.info.bmin[0]), (double)(S.info.bmax[1] - S.info.bmin[1]),
                 (double)(S.info.bmax[2] - S.info.bmin[2]));
        txt(dl, tx, y, 2.6F, C_FAINT, line);
        y += 3.6F;
    }
    wrap(dl, tx, y, tw, 2.5F, 3.0F, ymax, C_TEXT, S.info.note);
    return false;
}

// --- the scene: thumbnails and the viewer --------------------------------------------------------------------------------------

static void ui_to_px(const UiRect *r, u32 fb_w, u32 fb_h, const f32 vis[4], s32 *px, s32 *py, s32 *pw, s32 *ph)
{
    f32 sx = (f32)fb_w / (vis[2] - vis[0]), sy = (f32)fb_h / (vis[3] - vis[1]);
    *px = (s32)floorf((r->x - vis[0]) * sx), *pw = (s32)ceilf(r->w * sx);
    *ph = (s32)ceilf(r->h * sy), *py = (s32)fb_h - (s32)floorf((r->y - vis[1]) * sy) - *ph;
}

static MeshImage *thumb(s32 game, s32 idx, bool may_render)
{
    for (int i = 0; i < THUMBS; i++)
        if (S.th[i].idx == idx && S.th[i].game == game && (S.th[i].im || S.th[i].failed)) {
            S.th[i].used = S.tick;
            return S.th[i].im;
        }
    if (!may_render) return NULL;
    int slot, index;
    if (!asset_locate(game, idx, &slot, &index)) return NULL;
    AssetRef r = { (s16)slot, index };
    RmImage im;
    bool was_cur = S.cur == idx;
    bool ok;
    int pi;
    if (async_provider(game, idx, &pi) && !prepared(game, idx)) {   // a model to read first: from the cache, or on the worker
        if (!asset_thumb_get(r, &im, false)) {
            if (!S.pending) job_start(game, idx);   // (the viewer's item goes first)
            return NULL;   // (not tried yet: asked again next frame)
        }
        ok = true;
    } else
        ok = asset_thumb_get(r, &im, true);
    bool in_ring = false;
    for (int i = 0; i < LOADED; i++) in_ring |= S.loaded_ring[i].idx == idx && S.loaded_ring[i].game == game;
    if (!was_cur && !in_ring) asset_ref_unload(r), prepared_forget(game, idx);   // (a thumbnail's model goes again)
    int victim = 0;
    for (int i = 1; i < THUMBS; i++)
        if (S.th[i].used < S.th[victim].used) victim = i;
    if (S.th[victim].im) mesh_image_destroy(S.th[victim].im);
    S.th[victim].game = game, S.th[victim].idx = idx, S.th[victim].used = S.tick;
    S.th[victim].im = ok ? mesh_image_upload(&im, true, false) : NULL;
    S.th[victim].failed = !ok;
    if (ok) rm_image_free(&im);
    return S.th[victim].im;
}

void assetscreen_prepare(void)
{
    if (!S.up) return;
    view_poll();
    if (S.tree_game < 0 || S.focus == FOCUS_VIEW) return;
    s32 g = S.tree_game;
    if (job_busy()) return;   // (a thumbnail's model is being read; the grid draws on)
    int budget = S.thumbs_all ? 1 << 20 : 2;   // (a few new thumbnails a frame: the grid fills in while browsing)
    for (s32 k = 0; k < S.ncells && budget > 0; k++) {
        if (thumb(g, S.cell_item[k], false)) continue;
        bool tried = false;
        for (int i = 0; i < THUMBS; i++) tried |= S.th[i].idx == S.cell_item[k] && S.th[i].game == g;
        if (tried) continue;
        thumb(g, S.cell_item[k], true);
        budget--;
    }
}

void assetscreen_scene(u32 fb_w, u32 fb_h, const f32 vis[4])
{
    if (!S.up || S.tree_game < 0) return;
    S.tick++;
    s32 g = S.tree_game;
    if (S.focus != FOCUS_VIEW) {
        for (s32 k = 0; k < S.ncells; k++) {
            MeshImage *im = thumb(g, S.cell_item[k], false);   // (rendered between frames: assetscreen_prepare)
            if (!im) continue;
            // the cell in clip space, the picture centred square in it
            const UiRect *c = &S.cells[k];
            f32 side = fminf(c->w, c->h);
            UiRect sq = { c->x + (c->w - side) * 0.5F, c->y + (c->h - side) * 0.5F, side, side };
            f32 x0 = (sq.x - vis[0]) / (vis[2] - vis[0]) * 2.0F - 1.0F, x1 = (sq.x + sq.w - vis[0]) / (vis[2] - vis[0]) * 2.0F - 1.0F;
            f32 y0 = 1.0F - (sq.y + sq.h - vis[1]) / (vis[3] - vis[1]) * 2.0F, y1 = 1.0F - (sq.y - vis[1]) / (vis[3] - vis[1]) * 2.0F;
            f32 clip[4] = { x0, y0, x1, y1 }, uv[4] = { 0.0F, 1.0F, 1.0F, 0.0F }, tint[4] = { 1, 1, 1, 1 };
            mesh_image_draw(im, clip, uv, tint);
        }
        mesh_viewport_reset(fb_w, fb_h);
        return;
    }
    if (!S.loaded || S.cur < 0) return;
    const AssetProvider *p = asset_provider_at(S.ref.slot);
    if (!p || !p->draw) return;
    s32 px, py, pw, ph;
    ui_to_px(&S.view_rect, fb_w, fb_h, vis, &px, &py, &pw, &ph);
    if (pw <= 0 || ph <= 0) return;
    AssetDraw d;
    f32 view[16], proj[16];
    asset_frame(&S.info, S.yaw, S.pitch, S.dist, (f32)pw / (f32)ph, view, proj);
    asset_draw_init(&d, view, proj);
    d.clip = S.clip, d.frame = S.frame, d.flags = S.flags, d.light = S.light;
    d.ndc_rect[0] = (f32)px / (f32)fb_w * 2.0F - 1.0F, d.ndc_rect[1] = (f32)py / (f32)fb_h * 2.0F - 1.0F;
    d.ndc_rect[2] = (f32)(px + pw) / (f32)fb_w * 2.0F - 1.0F, d.ndc_rect[3] = (f32)(py + ph) / (f32)fb_h * 2.0F - 1.0F;
    mesh_viewport(px, py, pw, ph, true);
    mesh_scissor(true, px, py, pw, ph);
    if (S.info.kind == ASSET_KIND_EFFECT && p->effect_replay) p->effect_replay(p->ctx, S.ref.index, S.frame, &d);
    else p->draw(p->ctx, S.ref.index, &d);
    mesh_scissor(false, 0, 0, 0, 0);
    mesh_viewport_reset(fb_w, fb_h);
}
