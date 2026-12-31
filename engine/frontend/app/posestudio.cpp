// posestudio.cpp — the pose studio (studio.h; FRONTEND §3.13 "The pose studio"): the baked portraits' still, camera and
// the select screen's live-fighter sequence (import/bakeseq.h) hand-picked per fighter, in the app's Dear ImGui frame,
// in the portrait studio's manner. Edits data/css/portrait_bake.toml (only the tables edited; the rest of the file,
// comments included, byte for byte: bake_specs_rewrite).
//   top     the games;
//   left    the game's fighters: curated (C: the fighter's table sets a still, camera or sequence key; +Nc costume
//           tables) or the defaults;
//   centre  two tabs (G), the column's full height: the fighter's animations or the select screen (below);
//   right, bottom  the 3D view (under the controls, a bar between them): the bake's square as the camera sees it (left-drag orbits, right-drag pans the target, the
//           wheel dollies, shift+wheel the lens), showing the still (what the bake captures), the animation being
//           browsed, or the sequence; the cell's crop over it (magenta) when the fighter has a bake for this camera.
//           The mouse has three modes: camera (Esc), crop (C: drag the magenta rect to move it, a corner or the wheel
//           over it to zoom; outside it the camera as before) and head (T: drag a box round the head, the face anchor's
//           base in place of the bake's detection). The centre's two tabs (G): the fighter's animations (searchable: every
//           animation it has, models_bake_motions), the scrubber and what a frame can become (the still, the idle loop,
//           the select motion and its range, the face), and a range of it (I / O: set in / set out on the still, the
//           idle loop, the select motion or the select idle loop; the loops' mode and seam, a preview of the loop); or the select screen itself (cssview_frame, the real path, on the full roster) with the working
//           parameters, the fighter being edited under P1's lens; a click on a cell edits that fighter;
//   right   (top, scrolled) the cell as the grid shows it (at rest and under the lens; its crop live), the crop's numbers (anchor,
//           zoom, offset, the head mark) and the globals ([global] and [<game>] crop_zoom / crop_offset, on top of
//           every fighter's own crop), the player's hexagon as the select screen shows it (the still, then the live
//           model: hover replays, press locks in, the spin), the sequence's settings, the camera's numbers, re-bake,
//           save, undo.
// The crop, the head mark and the globals are composite-time (bakedart crops the cell again from the same bake): live,
// no re-bake. Keys: ctrl+Z / ctrl+shift+Z (ctrl+Y) undo and redo, ctrl+S save, up / down the fighters, [ / ] the
// costumes, space press / release, R replay the hover, P play / pause the scrubber, left / right a frame, C / T / B / M / K / Esc
// the mouse's mode (K: a group's bodies in the grid cell's own placement, cell_bodies), G the select screen tab, I / O set in / out (the range's track). Presentation tooling: nothing here reaches the session, the sim or netplay.
extern "C" {
#include "sm_str.h"
#include "bakedart.h"
#include "bakeport.h"
#include "bakeseq.h"
#include "csslattice.h"
#include "cssview.h"
#include "csslayout.h"
#include "ui_render.h"
#include "fsession.h"
#include "importer.h"
#include "manifest.h"
#include "mesh.h"
#include "models.h"
#include "skinlabel.h"
#include "sm_cache.h"
#include "sm_path.h"
#include "studio.h"
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"
#include "rostergraph.h"


namespace {

#define MAX_UNDO 48
#define MAX_MOTIONS 2048
#define TMP_DIR "/tmp/smashengine/posestudio"
#define HO_FADE 0.3F   // cssview.c's: the still fades out over this once the live model shows
#define KEEP_LAYERS ((size_t)1024 << 20)   // decoded bakes kept: a crop edit crops again without reading the cache

ImTextureID tex_id(uintptr_t gl) { return (ImTextureID)(gl ? gl : mesh_blank_native()); }

// A fighter of the game (its manifest id).
struct PFighter { s32 kind; char id[48]; char label[32]; s32 ncost; };

enum { VIEW_STILL, VIEW_BROWSE, VIEW_SEQUENCE };
enum { MOUSE_CAMERA, MOUSE_CROP, MOUSE_HEAD, MOUSE_POP, MOUSE_BODY, MOUSE_CELLBODY };   // what a left-drag in the 3D view does (MOUSE_POP: a
                                                                         // click picks a bone; MOUSE_BODY: a group's body, picked and moved in the
                                                                         // shared placement, `bodies`; MOUSE_CELLBODY: the same in the grid cell's
                                                                         // own, `cell_bodies`, the view showing the cell's render)

struct PS {
    bool inited, open;
    PoseStudioEnv env;
    char path[1024];
    BakeSpecs *w, *saved;          // the working parameters and what the file holds
    std::string saved_text;        // the file as read (a save rewrites it)
    std::vector<BakeSpecs *> undo;
    s32 ucur;
    s32 games[MGAME_COUNT], ngames, game;
    std::vector<PFighter> fs;
    s32 cur, costume;
    bool scope_costume;
    char filter[64], mfilter[64];
    u64 csig;                      // the content the lists were built from (a game imported: built again)
    char status[400];
    u64 frame;
    f64 last_ms;
    // the fighter's motions
    u64 mkey;
    bool mok;
    std::vector<std::string> motions;
    // the browser
    char browse[48];
    f32 bframe, blen, speed;
    bool playing;
    // a range of the browsed motion (I / O): the track it goes to (BSEQ_*), and the loop's preview and its clock
    bool css_full;   // the select screen over the whole window (F)
    // the layout lab (L): the select screen with the layout's tune for the games picked (csslayout.h), live under the controllers
    bool lab, lab_pads;
    u32 lab_seed;
    f64 lab_acc, lab_last;
    char lab_status[160];
    s32 lab_fighter;               // the lab's framing: the roster entry whose own framing is edited (-1 none)
    // the select screen tab's own content (PoseStudioEnv.content_for): its "loaded games" (ManifestGame bits; 0: the app's
    // content as it is) in its layout (0 hex, SESSION_CONTENT_CSS_POSTER / _TRAIN / _PROFILE)
    SessionContent *own;
    u32 css_games, css_layout;
    s32 rtrack;
    bool lpreview;
    f32 lclock;
    s32 view;
    f32 overlay;                   // the bake drawn over the 3D view (0 off)
    // the automatic camera (the bake's framing of the still) and the posed box
    u64 akey;
    bool aok;
    BakeSpec fit_spec;   // the framing to fit before the next frame (auto_camera: the fit reads the GPU back, which can't happen mid-frame)
    bool fit_want;
    f32 acam[6], amn[3], amx[3];
    // the 3D view, the panel preview
    MeshTarget *vt, *pt, *bt_;   // (bt_: the player's box preview, player_preview)
    u32 vw, ph_;
    // the panel's sequence
    BakeSeq q;
    bool pressed, loop;
    f32 loop_t;                    // seconds since the loop's hover
    bool loop_sel;                 // the loop's press has played its select motion
    f32 fixed_t, fixed_press;      // $SM_POSE_STUDIO_T (screenshots)
    // the camera drag
    bool cam_drag;
    // the mouse's mode, the crop's drag (1 move, 2 a corner, 3 the head's box)
    s32 mouse;
    s32 cdrag;
    s32 body_sel = 1;              // a group's body being placed (BakeGroup index, 1.. : the primary stays at the origin)
    s32 bdrag = -1;                // the body under a drag in the 3D view (-1 none)
    u64 cell_asked;                // the cell's spec (bake_spec_hash) the cell-bodies mode last re-baked for (cell_rebake)
    s32 cell_edits;                // (screenshots: $SM_POSE_STUDIO_CELL_BODIES, applied once the fighter is up)
    f32 cell_edit[BAKE_BODIES - 1][BAKE_BODY_F];
    ImVec2 cdrag_m0;
    f32 cdrag_r0[4];
    BakeSpecs *pushed;             // what bakedart has (push_specs)
    // the pop-out (MOUSE_POP): the still's bone layer through the view's camera (pick_capture, before a frame), the hovered bone,
    // the overlay; hover_force (screenshots: $SM_POSE_STUDIO_HOVER "u,v" in the view) in place of the mouse
    bool pick_want, pick_ok;
    u64 pick_key, ov_key;
    BakeSpec pick_spec;
    f32 pick_view[16], pick_proj[16];
    MeshTarget *pick_t;
    std::vector<u16> pick_px;
    std::vector<u8> pick_rg, pick_label, pick_ovpx;
    std::vector<BakeSlot> pick_slot;
    std::vector<BakeBone> pick_bone;
    MeshImage *pick_ov;
    s32 hover_bone;
    u8 hover_label;
    f32 hover_force[2];
    // the select screen tab
    bool css_on, css_lens;
    f32 split;       // the 3D view's share of the right column's height (at its bottom, under the controls; the bar between them)
    FSession *cfs;
    MeshTarget *ct, *cmt;          // the select screen; the poster / profile layouts' model scenes (cmt: see css_panel)
    UiDrawList *dl2d, *dlm;        // their draw list split: everything but the model scenes, and those alone
    u32 ctw, cth;
    // this frame's resolved parameters and the motions' lengths (have: the model can be posed)
    BakeSpec spec;
    BakeSeqLens lens;
    bool have;
    // a re-bake
    SDL_Process *bake_pid;   // the running re-bake (SDL's processes: posix_spawn isn't on Windows)
    s32 bake_game, bake_kind;
    char bake_log[1024];
    // args
    PoseStudioArgs args;
    char arg_fighter[64], arg_motion[48], arg_view[16];
    bool args_pending, want_scroll;
};
PS S;
bool range_loop(const BakeSpec *s, s32 track, BakeSpec *ds);

// --- the fighters --------------------------------------------------------------------------------------------------

// Roster entry r's fighter as the studio lists it (false: not one it can pose): a fighter of the manifest.
bool studio_fighter(const SessionContent *c, s32 r, PFighter *F)
{
    const SessionFighter *f = &c->roster[r];
    if (f->kind < 0) return false;
    memset(F, 0, sizeof *F);
    F->kind = f->kind;
    if (f->kind > 255 || !c->manifest || f->fighter < 0 || f->fighter >= c->manifest->count) return false;
    snprintf(F->id, sizeof F->id, "%s", c->manifest->f[f->fighter].id);
    snprintf(F->label, sizeof F->label, "%s", f->label);
    F->ncost = f->ncostumes > 0 ? f->ncostumes : 1;
    return true;
}

// What the lists are built from: the roster's kinds and costume counts.
u64 content_sig()
{
    const SessionContent *c = S.env.content;
    if (!c) return 0;
    u64 k = 1469598103934665603ull;
    auto mix = [&](u64 v) { k = (k ^ v) * 1099511628211ull; };
    mix((u64)c->nroster), mix((u64)(uintptr_t)c->manifest);
    for (s32 r = 0; r < c->nroster; r++) mix((u64)(u32)c->roster[r].kind << 16 | (u64)c->roster[r].ncostumes << 8 | (u64)(u32)c->roster[r].game);
    return k;
}

void build_games()
{
    S.ngames = 0;
    const SessionContent *c = S.env.content;
    if (!c) return;
    for (s32 g = MGAME_SSB64; g <= MGAME_ULTIMATE; g++) {
        bool any = false;
        PFighter F;
        for (s32 r = 0; r < c->nroster && !any; r++) any = c->roster[r].game == g && studio_fighter(c, r, &F);
        if (any) S.games[S.ngames++] = g;
    }
}

// The game's fighters, in roster order.
void build_fighters()
{
    S.fs.clear();
    const SessionContent *c = S.env.content;
    if (!c) return;
    for (s32 r = 0; r < c->nroster; r++) {
        PFighter F;
        if (c->roster[r].game != S.game || !studio_fighter(c, r, &F)) continue;
        bool dup = false;
        for (const PFighter &o : S.fs) dup |= o.kind == F.kind || !strcmp(o.id, F.id);
        if (!dup) S.fs.push_back(F);
    }
}

// Whether the list shows fighter i (the text filter).
bool shown(s32 i)
{
    if (i < 0 || i >= (s32)S.fs.size()) return false;
    const PFighter &f = S.fs[(size_t)i];
    return !S.filter[0] || sm_strcasestr(f.label, S.filter) || sm_strcasestr(f.id, S.filter);
}

const PFighter *cur_fighter() { return S.cur >= 0 && S.cur < (s32)S.fs.size() ? &S.fs[(size_t)S.cur] : NULL; }

// The pose studio's keys: a table that sets any of them is curated.
const u32 kCurated = BS_POSE | BS_FACE | BS_CAMERA | BS_STILL_PLAY | BS_IDLE | BS_SELECT | BS_SELECT_FRAMES | BS_SELECT_IDLE | BS_BLEND | BS_YAW | BS_FOV;

// --- the parameters ------------------------------------------------------------------------------------------------

BakeSpec resolved()
{
    const PFighter *f = cur_fighter();
    return bake_spec_resolve(S.w, S.game, f ? f->id : "", S.costume);
}

// The table an edit goes to: the fighter's, or with "this costume only" the costume's.
BakeSpecTable *edit_table()
{
    const PFighter *f = cur_fighter();
    return f ? bake_specs_table(S.w, S.game, f->id, S.scope_costume ? S.costume : -1) : NULL;
}

bool specs_equal(const BakeSpecs *a, const BakeSpecs *b)
{
    for (int pass = 0; pass < 2; pass++) {
        const BakeSpecs *x = pass ? b : a, *y = pass ? a : b;
        for (s32 i = 0; i < x->n; i++) {
            if (!x->t[i].set) continue;
            const BakeSpecTable *t = bake_specs_find(y, x->t[i].game, x->t[i].id, x->t[i].costume);
            if (!t || !bake_spec_table_equal(&x->t[i], t)) return false;
        }
    }
    return true;
}

bool dirty() { return !specs_equal(S.w, S.saved); }

void undo_push()
{
    if (S.ucur >= 0 && S.ucur < (s32)S.undo.size() && specs_equal(S.undo[(size_t)S.ucur], S.w)) return;
    while ((s32)S.undo.size() > S.ucur + 1) free(S.undo.back()), S.undo.pop_back();
    if (S.undo.size() == MAX_UNDO) free(S.undo.front()), S.undo.erase(S.undo.begin());
    BakeSpecs *s = (BakeSpecs *)malloc(sizeof(BakeSpecs));
    *s = *S.w;
    S.undo.push_back(s);
    S.ucur = (s32)S.undo.size() - 1;
}

// The app's portraits under the working parameters, when they changed (every frame: a drag is live; a crop only crops
// the cells again, bakedart_set_specs).
void push_specs()
{
    if (!S.pushed || (S.pushed->n == S.w->n && !memcmp(S.pushed->t, S.w->t, sizeof(BakeSpecTable) * (size_t)S.w->n))) return;
    bakedart_set_specs(S.w);
    S.pushed->n = S.w->n;
    memcpy(S.pushed->t, S.w->t, sizeof(BakeSpecTable) * (size_t)S.w->n);
}

// An edit done: empty tables dropped, an undo step, the app's portraits under the working parameters.
void commit()
{
    bake_specs_prune(S.w);
    undo_push();
    push_specs();
}

void undo_go(s32 to)
{
    if (to < 0 || to >= (s32)S.undo.size()) return;
    S.ucur = to;
    *S.w = *S.undo[(size_t)to];
    push_specs();
}

// --- the cell's crop -------------------------------------------------------------------------------------------------

// The crop under spec s from the bake's own rects (what bakedart crops: bakeport_cell_rect), normalized in its square.
bool crop_of(const BakedTex *bt, const BakeSpec *s, f32 out[4])
{
    if (!bt || !bt->bake_w || !bt->bake_h) return false;
    BakePortrait bp;
    memset(&bp, 0, sizeof bp);
    bp.w = bt->bake_w, bp.h = bt->bake_h, bp.head_method = bt->head_method;
    memcpy(bp.head, bt->bake_head, sizeof bp.head);
    memcpy(bp.body, bt->bake_body, sizeof bp.body);
    bakeport_cell_rect(&bp, s, out);
    return true;
}

// The crop set to C (normalized in the bake's square): the edited table's zoom and offset relative to its anchor's
// rect, the globals (crop_zoom, crop_offset) inverted out first, so they still apply on top (portraitstudio's set_final).
void set_crop(const BakedTex *bt, const f32 C[4])
{
    BakeSpecTable *t = edit_table();
    const f32 cw = C[2] - C[0], ch = C[3] - C[1];
    if (!t || cw < 1e-4F || ch < 1e-4F) return;
    const BakeSpec s = resolved();
    BakeSpec b = s;   // the anchor's rect: no zoom, no offset, no globals
    b.zoom = 1.0F, b.off[0] = b.off[1] = 0.0F, b.crop_zoom = 1.0F, b.crop_off[0] = b.crop_off[1] = 0.0F;
    f32 B0[4];
    if (!crop_of(bt, &b, B0)) return;
    const f32 zg = s.crop_zoom > 0.0F ? s.crop_zoom : 1.0F;
    f32 z = (B0[3] - B0[1]) / (ch * zg);
    z = z < 0.1F ? 0.1F : z > 10.0F ? 10.0F : z;
    t->s.zoom = z;
    t->s.off[0] = ((C[0] + C[2]) - (B0[0] + B0[2])) * 0.5F / cw - s.crop_off[0];
    t->s.off[1] = ((C[1] + C[3]) - (B0[1] + B0[3])) * 0.5F / ch - s.crop_off[1];
    t->set |= BS_ZOOM | BS_OFFSET;
}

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

// The file as a save would write it (NULL: the file read doesn't parse).
char *file_text() { return bake_specs_rewrite(S.saved_text.c_str(), S.w); }

void save()
{
    char *text = file_text();
    char err[256] = "";
    // never write what the parser (the studio's next open, portraitbake, the select screen) can't read back
    BakeSpecs *chk = text ? (BakeSpecs *)calloc(1, sizeof(BakeSpecs)) : NULL;
    if (chk && bake_specs_parse(chk, text, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "not saved: the file wouldn't read back (%s)", err);
        free(chk), free(text);
        return;
    }
    free(chk);
    if (text && write_text(S.path, text, err, sizeof err)) {
        S.saved_text = text;
        *S.saved = *S.w;
        snprintf(S.status, sizeof S.status, "saved %s", S.path);
    } else {
        snprintf(S.status, sizeof S.status, "save failed: %s", text ? err : "the file read doesn't parse");
    }
    free(text);
}

// --- the fighter's motions, the automatic camera -------------------------------------------------------------------

u64 fkey() { return (u64)(u32)S.game << 40 | (u64)(u32)(cur_fighter() ? cur_fighter()->kind : 0) << 16 | (u64)(u32)S.costume; }

void load_motions()
{
    const PFighter *f = cur_fighter();
    if (!f) return;
    if (S.mkey != fkey()) S.mkey = fkey(), S.mok = false, S.motions.clear();
    if (S.mok) return;
    static char names[MAX_MOTIONS][48];
    s32 n = models_bake_motions(S.env.models, S.game, f->kind, S.costume, names, MAX_MOTIONS);
    if (n < 0) return;
    for (s32 i = 0; i < n; i++) S.motions.push_back(names[i]);
    // the ones mostly picked first, in this order: the wins (win*, pinned at the top), the taunts (appeal*), the idles
    // (wait*); then the rest
    auto group = [](const std::string &m) { return !m.compare(0, 3, "win") ? 0 : !m.compare(0, 6, "appeal") ? 1 : !m.compare(0, 4, "wait") ? 2 : 3; };
    std::stable_sort(S.motions.begin(), S.motions.end(), [&](const std::string &a, const std::string &b) { return group(a) < group(b); });
    S.mok = true;
}

// A model-space point through the view's camera into the 3D view's square (0..1 both, y down); false behind the eye.
bool view_pt(const f32 view[16], const f32 proj[16], const f32 p[3], f32 *u, f32 *v)
{
    f32 e[4], c[4];
    for (int r = 0; r < 4; r++) e[r] = view[r] * p[0] + view[4 + r] * p[1] + view[8 + r] * p[2] + view[12 + r];
    for (int r = 0; r < 4; r++) c[r] = proj[r] * e[0] + proj[4 + r] * e[1] + proj[8 + r] * e[2] + proj[12 + r] * e[3];
    if (c[3] <= 1e-4F) return false;
    *u = 0.5F + 0.5F * c[0] / c[3], *v = 0.5F - 0.5F * c[1] / c[3];
    return true;
}

// A group body's place into the working table (the primary stays at the origin): the table's own set of places when it has none
// yet, started from what the spec resolves to.
void body_put(const BakeSpec *s, int i, const f32 b[BAKE_BODY_F])
{
    BakeSpecTable *t = edit_table();
    if (!t || i < 0 || i >= s->nbody) return;
    if (!(t->set & BS_BODIES)) memcpy(t->s.body, s->body, sizeof t->s.body), t->s.nbody_set = s->nbody, t->set |= BS_BODIES;
    memcpy(t->s.body[i], b, sizeof(f32) * BAKE_BODY_F);
}

// The same in the grid cell's own placement (cell_bodies): cs is the cell's spec (bake_spec_cell of the resolved one); the first edit
// seeds the table's cell_bodies from it (bakeseq.h bake_table_cell_body_put).
void cell_body_put(const BakeSpec *cs, int i, const f32 b[BAKE_BODY_F]) { bake_table_cell_body_put(edit_table(), cs, i, b); }

// Whether the 3D view and the bodies' fields address the grid cell's placement (the cell-bodies mode, a group's primary).
bool cell_mode(const BakeSpec *s) { return S.mouse == MOUSE_CELLBODY && s->nbody; }

ModelsBake *pose_of(const BakeSpec *s, const char *motion, f32 frame, bool face)
{
    const PFighter *f = cur_fighter();
    if (!f) return NULL;
    ModelsBakePose p;
    memset(&p, 0, sizeof p);
    snprintf(p.motion, sizeof p.motion, "%s", motion);
    p.frame = frame, p.yaw = s->yaw;
    if (face) snprintf(p.expr, sizeof p.expr, "%s", s->face), p.expr_frame = s->face_frame;
    char err[128];
    ModelsBake *b = models_bake_begin(S.env.models, S.game, f->kind, S.costume, &p, err, sizeof err);
    const BakeGroup *g = b && s->nbody ? bake_group_of_kind(S.game, f->kind) : NULL;
    if (g && !models_bake_group(S.env.models, b, g, s->body, &p)) {   // (a body still importing: not yet)
        models_bake_end(b);
        return NULL;
    }
    return b;
}

// The bake's automatic framing of the still (portraitbake's: bake_camera_auto on the posed box).
// The fit reads pixels back (models_bake_fit), which submits the frame's command buffer: mid-frame that presents the swapchain image
// half drawn (the whole window flashes black). So in a frame a changed framing only asks (fit_spec), and posestudio_pre_frame fits it
// before the next frame begins; meanwhile the last camera stays.
void auto_camera(const BakeSpec *s, bool fit)
{
    char b[480];
    int bn = snprintf(b, sizeof b, "%llx|%s@%g|%g|%g|%s@%g", (unsigned long long)fkey(), s->motion, (double)s->frame, (double)s->yaw, (double)s->fov, s->face,
                      (double)s->face_frame);
    for (int i = 0; i < s->nbody && bn + 40 < (int)sizeof b; i++)   // (a group's bodies move the framing)
        bn += snprintf(b + bn, sizeof b - (size_t)bn, "|%g,%g,%g,%g,%g", (double)s->body[i][0], (double)s->body[i][1], (double)s->body[i][2],
                       (double)s->body[i][3], (double)s->body[i][4]);
    u64 k = 1469598103934665603ull;
    for (const char *c = b; *c; c++) k = (k ^ (u8)*c) * 1099511628211ull;
    if (k == S.akey && S.aok) return;
    if (!fit) {
        S.fit_spec = *s, S.fit_want = true;
        return;
    }
    S.fit_want = false;
    S.akey = k, S.aok = false;
    ModelsBake *bk = pose_of(s, s->motion[0] ? s->motion : "wait", s->frame, true);
    if (!bk) return;
    if (models_bake_fit(S.env.models, bk, S.amn, S.amx)) {
        bake_camera_auto(S.amn, S.amx, s->fov, S.acam);
        S.aok = true;
    }
    models_bake_end(bk);
}

// The camera the bake (and the live panel) use under the working parameters: the spec's, else the automatic one, its
// projection widened to the hexagon's frame (bakeport.h bake_frame_projection: the square is the hexagon's bounding box).
bool camera(const BakeSpec *s, f32 cam[6], f32 view[16], f32 proj[16])
{
    auto_camera(s, false);
    if (s->has_cam) memcpy(cam, s->cam, sizeof(f32) * 6);
    else if (S.aok) memcpy(cam, S.acam, sizeof(f32) * 6);
    else return false;
    bake_camera_matrices(cam, s->fov, S.aok ? S.amn : NULL, S.aok ? S.amx : NULL, view, proj);
    if (S.aok) bake_frame_projection(view, proj, S.amn, S.amx);   // the hexagon's frame round it, as portraitbake bakes it
    return true;
}

// --- the panel's sequence ------------------------------------------------------------------------------------------

void replay()
{
    bake_seq_reset(&S.q, 0);   // (another key next step: the hover again)
    S.loop_t = 0.0F, S.loop_sel = false;
    S.pressed = false;
}

void step_sequence(const BakeSpec *s, f32 dt, BakeSeqLens *lens, bool *have)
{
    const PFighter *f = cur_fighter();
    *have = f && models_seq_lengths(S.env.models, S.game, f->kind, S.costume, s, lens);
    u64 key = fkey() + 1;
    if (S.fixed_t >= 0.0F) {   // a fixed clock (screenshots): from the hover, pressed from fixed_press on
        bake_seq_reset(&S.q, key);
        if (*have)
            for (f32 t = 0.0F; t <= S.fixed_t * 60.0F; t += 1.0F)
                bake_seq_step(&S.q, s, lens, key, true, S.fixed_press >= 0.0F && t >= S.fixed_press * 60.0F, t > 0.0F ? 1.0F : 0.0F);
        return;
    }
    if (S.loop && *have) {   // the loop: hover, press after 1.5 s, its select motion, back in idle 1.5 s, again
        S.loop_t += dt / 60.0F;
        if (!S.pressed && S.loop_t >= 1.5F && !S.loop_sel) S.pressed = true;
        if (S.pressed && S.q.phase == BSEQ_SELECTING) S.loop_sel = true;
        if (S.loop_sel && S.q.phase == BSEQ_LOOP && S.q.prev < 0) {
            static f32 idle_t;
            idle_t += dt / 60.0F;
            if (idle_t > 1.5F) idle_t = 0.0F, replay();
        }
        if (S.pressed && lens->len[BSEQ_SELECT] < 0.0F && S.loop_t > 4.0F) replay();   // (no select motion)
    }
    bake_seq_step(&S.q, s, lens, key, *have, S.pressed, dt);
}

// --- drawing helpers -----------------------------------------------------------------------------------------------

// A textured convex polygon: the image's uv rect u mapped onto the box (cx, cy, w, h), clipped to poly.
void tex_poly(ImDrawList *dl, uintptr_t tex, const ImVec2 *poly, int n, ImVec2 c, f32 w, f32 h, const f32 u[4], f32 alpha)
{
    if (!tex || n < 3) return;
    dl->PushTexture(tex_id(tex));
    dl->PrimReserve((n - 2) * 3, n);
    ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
    ImU32 col = IM_COL32(255, 255, 255, (int)(alpha * 255.0F + 0.5F));
    for (int k = 0; k < n; k++) {
        f32 s = (poly[k].x - c.x) / w + 0.5F, t = (poly[k].y - c.y) / h + 0.5F;
        dl->PrimWriteVtx(poly[k], ImVec2(u[0] + (u[2] - u[0]) * s, u[1] + (u[3] - u[1]) * t), col);
    }
    for (int k = 1; k + 1 < n; k++) dl->PrimWriteIdx(base), dl->PrimWriteIdx((ImDrawIdx)(base + k)), dl->PrimWriteIdx((ImDrawIdx)(base + k + 1));
    dl->PopTexture();
}

const SessionContent *css_content();
// The select screen's rows' tilt (degrees): the select screen tab's content's lattice (CssLattice.tilt), else the default.
f32 ps_tilt()
{
    const SessionContent *c = css_content();
    return c && c->css.ok ? c->css.tilt : CSS_LATTICE_DEG;
}

// A select-screen layout a preview draws its cell in: the lattice's stretch along the rows and across them, the rows' tilt (degrees),
// and the game set whose framing (layout.toml) the cell takes.
struct PsLay {
    f32 sx, sy, tilt;
    u32 games;
};
// The select screen tab's content's (as the grid is now).
PsLay ps_lay_current()
{
    const SessionContent *cc = css_content();
    const bool ok = cc && cc->css.ok && cc->css.sx > 0.0F;
    return PsLay{ ok ? cc->css.sx : CSS_LAT_SX, ok ? cc->css.sy : CSS_LAT_SY, ps_tilt(), ok ? cc->css.games : 0u };
}
// A set of games' layout (its layout.toml table, else the default for that many games: csslattice.c's own rule).
PsLay ps_lay_for(u32 games)
{
    CssTune t;
    css_tune_for(games, &t);
    s32 n = 0;
    for (s32 g = 0; g < CSS_LAT_GAMES; g++) n += (s32)((games >> g) & 1u);
    const bool flat = t.tilt < 0.0F ? n <= CSS_LAT_FLAT_GAMES : t.tilt < 5.0F;
    const f32 a = t.aspect < 0.3F ? 0.3F : t.aspect > 2.0F ? 2.0F : t.aspect, sx = sqrtf(a);
    return PsLay{ sx, 1.0F / sx, flat ? 0.0F : CSS_LATTICE_DEG, games };
}

// The part of a convex polygon inside the rect (x0, y0, x1, y1), in place (p holds 16 points).
static int clip_to_rect(ImVec2 *p, int n, f32 x0, f32 y0, f32 x1, f32 y1)
{
    ImVec2 q[16];
    for (int side = 0; side < 4 && n >= 3; side++) {
        int m = 0;
        for (int i = 0; i < n && m < 15; i++) {
            const ImVec2 A = p[i], B = p[(i + 1) % n];
            const f32 da = side == 0 ? A.x - x0 : side == 1 ? x1 - A.x : side == 2 ? A.y - y0 : y1 - A.y;
            const f32 db = side == 0 ? B.x - x0 : side == 1 ? x1 - B.x : side == 2 ? B.y - y0 : y1 - B.y;
            if (da >= 0.0F) q[m++] = A;
            if ((da >= 0.0F) != (db >= 0.0F)) {
                const f32 t = da / (da - db);
                q[m++] = ImVec2(A.x + (B.x - A.x) * t, A.y + (B.y - A.y) * t);
            }
        }
        n = m;
        for (int i = 0; i < n; i++) p[i] = q[i];
    }
    return n;
}

// A cell as the select screen draws it (cssview.c draw_cells: the hexagon, 0.9 of R stretched by the layout's sx x sy and turned by
// its tilt; the art 1.9 R tall at its aspect, at least 1.75 R wide), bt's picture with its crop (bt.cell) in it. pop: a pop-out's
// picture (pop.pop; pop.cell the same crop's place in it, pop.pop_rect what it covers), drawn past the hexagon in the select screen's
// pieces (bake_pop_pieces). art (optional): the art's quad's size (px), for a drag over it.
void draw_cell(ImDrawList *dl, ImVec2 c, f32 R, const BakedTex *bt, const char *label, ImU32 outline, const BakeSpec *sp, const PsLay &L,
               const BakedTex *pop = NULL, ImVec2 *art = NULL)
{
    const f32 sx = L.sx, sy = L.sy, rot = L.tilt * 3.14159265F / 180.0F, cr = cosf(rot), sr = sinf(rot);
    ImVec2 hex[6];
    f32 vtx[6][2];
    for (int k = 0; k < 6; k++) {
        f32 an = 3.14159265F / 6.0F + (f32)k * 3.14159265F / 3.0F, rr = 0.9F * R;
        f32 lx = rr * sx * cosf(an), ly = rr * sy * sinf(an);
        vtx[k][0] = lx * cr - ly * sr, vtx[k][1] = lx * sr + ly * cr;
        hex[k] = ImVec2(c.x + vtx[k][0], c.y + vtx[k][1]);
    }
    BakeExpand ex;
    const bool expands = bake_spec_expands(sp) && bake_expand_geom(vtx, sp->expand, 1.8F * 0.9F * R, &ex);   // (the select screen's: cssview.c draw_tile)
    dl->AddConvexPolyFilled(hex, 6, IM_COL32(52, 50, 58, 255));
    if (bt) {
        f32 asp = (bt->cell[2] - bt->cell[0]) * (f32)bt->w / fmaxf((bt->cell[3] - bt->cell[1]) * (f32)bt->h, 1e-3F);
        f32 h = 1.9F * R * sy, w = h * asp, wmin = 1.75F * R * sx;
        if (w < wmin) h *= wmin / w, w = wmin;
        if (art) *art = ImVec2(w, h);
        if (expands) {   // the picture's crop grown by what the expanded edges reach, over the hexagon with those edges pushed out
            const f32 *u = bt->cell, du = (u[2] - u[0]) / w, dv = (u[3] - u[1]) / h;
            const f32 nu[4] = { fmaxf(0.0F, u[0] - ex.grow[0] * du), fmaxf(0.0F, u[1] - ex.grow[1] * dv), fminf(1.0F, u[2] + ex.grow[2] * du),
                                fminf(1.0F, u[3] + ex.grow[3] * dv) };
            const f32 x0 = c.x - 0.5F * w - (u[0] - nu[0]) / du, x1 = c.x + 0.5F * w + (nu[2] - u[2]) / du;
            const f32 y0 = c.y - 0.5F * h - (u[1] - nu[1]) / dv, y1 = c.y + 0.5F * h + (nu[3] - u[3]) / dv;
            ImVec2 eh[6];
            for (int k = 0; k < 6; k++) eh[k] = ImVec2(c.x + ex.hex[2 * k], c.y + ex.hex[2 * k + 1]);
            tex_poly(dl, bt->tex, eh, 6, ImVec2(0.5F * (x0 + x1), 0.5F * (y0 + y1)), x1 - x0, y1 - y0, nu, 1.0F);
        } else {
            tex_poly(dl, bt->tex, hex, 6, c, w, h, bt->cell, 1.0F);
        }
        if (pop && pop->pop) {   // the pop-out (cssview.c draw_pop): its picture past the hexagon, piece by piece
            const f32 *u = pop->cell, du = (u[2] - u[0]) / w, dv = (u[3] - u[1]) / h;
            if (du > 0.0F && dv > 0.0F) {
                const f32 x0 = c.x - 0.5F * w - u[0] / du, y0 = c.y - 0.5F * h - u[1] / dv, x1 = x0 + 1.0F / du, y1 = y0 + 1.0F / dv;
                const f32 rect[4] = { x0, y0, x1, y1 };
                const f32 keep[4] = { x0 + pop->pop_rect[0] / du, y0 + pop->pop_rect[1] / dv, x0 + pop->pop_rect[2] / du, y0 + pop->pop_rect[3] / dv };
                f32 hx[12], pts[6 * 2 * BAKE_POP_PIECE_PTS];
                s32 np[6];
                for (int k = 0; k < 6; k++) hx[2 * k] = hex[k].x, hx[2 * k + 1] = hex[k].y;
                const s32 m = bake_pop_pieces(hx, 6, rect, pop->pop_rect[2] > pop->pop_rect[0] ? keep : NULL, pts, np, 6);
                static const f32 kAll[4] = { 0.0F, 0.0F, 1.0F, 1.0F };
                for (s32 k = 0; k < m; k++) {
                    ImVec2 q[16];
                    for (s32 i = 0; i < np[k]; i++) q[i] = ImVec2(pts[2 * BAKE_POP_PIECE_PTS * k + 2 * i], pts[2 * BAKE_POP_PIECE_PTS * k + 2 * i + 1]);
                    const int n = clip_to_rect(q, np[k], x0, y0, x1, y1);   // (nothing past the picture's own edge: ImGui's sampler would smear it)
                    if (n >= 3) tex_poly(dl, pop->pop, q, n, ImVec2(0.5F * (x0 + x1), 0.5F * (y0 + y1)), x1 - x0, y1 - y0, kAll, 1.0F);
                }
            }
        }
    }
    if (expands) {   // debug: the expanded hexagon (cyan) and the expanded edges (yellow), their amounts by the edge
        ImVec2 eh[6];
        for (int k = 0; k < 6; k++) eh[k] = ImVec2(c.x + ex.hex[2 * k], c.y + ex.hex[2 * k + 1]);
        dl->AddPolyline(eh, 6, IM_COL32(60, 220, 255, 150), ImDrawFlags_Closed, 1.0F);
        for (int r = 0; r < 6; r++) {
            if (sp->expand[r] <= 0.0F) continue;
            const int k = ex.edge[r];
            dl->AddLine(hex[k], hex[(k + 1) % 6], IM_COL32(255, 220, 60, 255), 3.0F);
            if (R > 30.0F) {
                char tx[16];
                snprintf(tx, sizeof tx, "%.2f", (double)sp->expand[r]);
                ImVec2 m((hex[k].x + hex[(k + 1) % 6].x) * 0.5F, (hex[k].y + hex[(k + 1) % 6].y) * 0.5F);
                dl->AddText(ImVec2(m.x + (m.x - c.x) * 0.1F - 10.0F, m.y + (m.y - c.y) * 0.1F - 6.0F), IM_COL32(255, 220, 60, 255), tx);
            }
        }
    }
    dl->AddPolyline(hex, 6, outline, ImDrawFlags_Closed, R > 40.0F ? 2.0F : 1.0F);
    if (label && R > 30.0F && cssview_names()) {
        f32 th = 0.2F * R;
        ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(th, 1e9F, 0, label);
        ImVec2 p(c.x + 0.7F * R - ts.x, c.y + 0.38F * R - th);
        dl->AddText(ImGui::GetFont(), th, ImVec2(p.x + 1, p.y + 1), IM_COL32(236, 230, 214, 200), label);
        dl->AddText(ImGui::GetFont(), th, p, IM_COL32(24, 22, 28, 255), label);
    }
}

// --- the re-bake -----------------------------------------------------------------------------------------------------

// rebuild: every bake of the fighter's costumes made again (the button's); false: only the ones the cache lacks (the cell-bodies mode's: a
// new cell placement is a new key, the still's bake stays as it is)
void rebake(bool all, bool rebuild = true)
{
    const PFighter *f = cur_fighter();
    if (!f || S.bake_pid) return;
    SDL_CreateDirectory(TMP_DIR);   // (and its parents; portable)
    char spec[512], out[512], exe[1024], tool[1100], games[16], cost[16];
    snprintf(spec, sizeof spec, "%s/working_spec.toml", TMP_DIR);
    snprintf(out, sizeof out, "%s/bake", TMP_DIR);
    snprintf(S.bake_log, sizeof S.bake_log, "%s/bake.log", TMP_DIR);
    char *text = file_text();
    char err[256];
    if (!text || !write_text(spec, text, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "re-bake: can't write %s", spec);
        free(text);
        return;
    }
    free(text);
    if (!sm_exe_dir(exe, sizeof exe)) snprintf(exe, sizeof exe, ".");
#ifdef _WIN32
    snprintf(tool, sizeof tool, "%s/portraitbake.exe", exe);
#else
    snprintf(tool, sizeof tool, "%s/portraitbake", exe);
#endif
    snprintf(games, sizeof games, "%s", kManifestGameKeys[S.game]);
    snprintf(cost, sizeof cost, "%d", (int)S.costume);
    const char *argv[20];
    int n = 0;
    argv[n++] = tool, argv[n++] = "--out", argv[n++] = out, argv[n++] = "--games", argv[n++] = games, argv[n++] = "--fighters", argv[n++] = f->id;
    if (!all) argv[n++] = "--costumes", argv[n++] = cost;
    argv[n++] = "--spec", argv[n++] = spec;
    if (rebuild) argv[n++] = "--rebuild";
    argv[n] = NULL;
    // its output (stdout and stderr) into the log file
    SDL_IOStream *log = SDL_IOFromFile(S.bake_log, "wb");
    SDL_PropertiesID pr = SDL_CreateProperties();
    SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)argv);
    if (log) {
        SDL_SetNumberProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(pr, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, log);
        SDL_SetBooleanProperty(pr, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    }
    SDL_Process *proc = SDL_CreateProcessWithProperties(pr);
    SDL_DestroyProperties(pr);
    if (log) SDL_CloseIO(log);   // (the child has its own handle)
    if (!proc) {
        snprintf(S.status, sizeof S.status, "re-bake: %s: %s", tool, SDL_GetError());
        return;
    }
    S.bake_pid = proc, S.bake_game = S.game, S.bake_kind = f->kind;
    snprintf(S.status, sizeof S.status, "re-baking %s %s (%s)...", kManifestGameKeys[S.game], f->id, all ? "every costume" : cost);
}

void bake_poll()
{
    if (!S.bake_pid) return;
    int st = 0;
    if (!SDL_WaitProcess(S.bake_pid, false, &st)) return;   // (still running)
    SDL_DestroyProcess(S.bake_pid);
    S.bake_pid = NULL;
    bakedart_forget(S.bake_game, S.bake_kind);   // (read again: the new bake)
    // the log's last line (portraitbake's summary)
    char last[256] = "";
    FILE *fl = fopen(S.bake_log, "rb");
    if (fl) {
        char line[256];
        while (fgets(line, sizeof line, fl))
            if (strstr(line, "portraitbake:") || strstr(line, "baked in")) snprintf(last, sizeof last, "%s", line);
        fclose(fl);
    }
    size_t k = strlen(last);
    while (k && (last[k - 1] == '\n' || last[k - 1] == '\r')) last[--k] = 0;
    snprintf(S.status, sizeof S.status, "re-bake %s: %s (log %s)", st == 0 ? "done" : "failed", last, S.bake_log);
}

// The cell-bodies mode keeps the grid cell's bake up with its placement: once an edit is done (no drag, no field held), a cell spec the
// cache has no bake for is baked (portraitbake on this costume, without --rebuild: the cell's new key alone is made; the still's is
// in the cache already). One re-bake at a time; a spec asked for once isn't asked again (a failed bake isn't retried in a loop).
void cell_rebake()
{
    const PFighter *f = cur_fighter();
    const BakeSpec s = resolved();
    if (!f || !cell_mode(&s) || !bake_spec_has_cell(&s) || S.bake_pid || S.bdrag >= 0 || ImGui::IsAnyItemActive()) return;
    const BakeSpec cs = bake_spec_cell(&s);
    const u64 h = bake_spec_hash(&cs) ^ fkey();
    if (h == S.cell_asked || bakedart_full_cell(S.game, f->kind, S.costume, f->id, false, NULL) != BAKEDART_NONE) return;
    S.cell_asked = h;
    rebake(false, false);
}

// --- the panels ----------------------------------------------------------------------------------------------------

void select_fighter(s32 i, s32 costume)
{
    if (i < 0 || i >= (s32)S.fs.size()) return;
    S.cur = i;
    S.costume = costume < 0 ? 0 : costume >= S.fs[(size_t)i].ncost ? S.fs[(size_t)i].ncost - 1 : costume;
    S.want_scroll = true;
    S.browse[0] = 0, S.bframe = 0.0F, S.playing = false;
    if (S.view == VIEW_BROWSE) S.view = VIEW_SEQUENCE;
    replay();
}

void switch_game(s32 g)
{
    if (g == S.game && !S.fs.empty()) return;
    // the same fighter in the other game when it has one: by id (the games mostly share them), else by name
    PFighter was;
    const PFighter *c = cur_fighter();
    bool had = c != NULL;
    if (had) was = *c;
    S.game = g;
    build_fighters();
    S.cur = -1;
    s32 same = -1;
    for (s32 i = 0; had && i < (s32)S.fs.size() && same < 0; i++)
        if (!strcmp(S.fs[(size_t)i].id, was.id)) same = i;
    for (s32 i = 0; had && i < (s32)S.fs.size() && same < 0; i++)
        if (!strcasecmp(S.fs[(size_t)i].label, was.label)) same = i;
    if (same >= 0) {
        if (!shown(same)) S.filter[0] = 0;   // (the list shows it)
        select_fighter(same, 0);
        return;
    }
    s32 first = 0;   // (the first the list shows)
    while (first < (s32)S.fs.size() && !shown(first)) first++;
    select_fighter(first < (s32)S.fs.size() ? first : 0, 0);
}

void fighter_panel(f32 h)
{
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", "filter fighters (name, id)", S.filter, sizeof S.filter);
    s32 ncur = 0;
    for (const PFighter &f : S.fs) {
        bool c = false;
        for (s32 k = 0; k < S.w->n && !c; k++) c = S.w->t[k].game == S.game && !strcmp(S.w->t[k].id, f.id) && (S.w->t[k].set & kCurated);
        ncur += c;
    }
    ImGui::TextDisabled("%d of %d curated (C), +Nc costume tables", (int)ncur, (int)S.fs.size());
    ImGui::BeginChild("fighters", ImVec2(0, h - 80.0F), ImGuiChildFlags_Borders);
    ImGui::SeparatorText(kManifestGameKeys[S.game]);
    for (s32 i = 0; i < (s32)S.fs.size(); i++) {
        const PFighter &f = S.fs[(size_t)i];
        if (!shown(i)) continue;
        bool cur = false;
        s32 nc = 0;
        for (s32 k = 0; k < S.w->n; k++) {
            const BakeSpecTable *t = &S.w->t[k];
            if (t->game != S.game || strcmp(t->id, f.id)) continue;
            cur |= (t->set & kCurated) != 0;
            nc += t->costume >= 0 && t->set;
        }
        char tabs[24] = "";
        if (nc) snprintf(tabs, sizeof tabs, "+%dc", (int)nc);
        char line[128];
        snprintf(line, sizeof line, "%s %-18s %-8s %s", cur ? "C" : "-", f.label, cur ? "curated" : "default", tabs);
        bool sel = i == S.cur;
        if (cur) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55F, 0.95F, 0.6F, 1.0F));
        ImGui::PushID(i);
        if (ImGui::Selectable(line, sel)) select_fighter(i, 0);
        ImGui::PopID();
        if (cur) ImGui::PopStyleColor();
        if (sel && S.want_scroll) ImGui::SetScrollHereY(0.4F), S.want_scroll = false;
    }
    ImGui::EndChild();
}

// The 3D view: the bake's square with the working camera.
// --- the pop-out (MOUSE_POP, B): bones picked on the model --------------------------------------------------------------

#define PICK_N 384   // the bone layer's side in the studio (a hover's resolution)

// The still's bone layer through the view's camera, as the bake makes it (portraitbake bone_layer): a SLOT capture and a REGION
// capture read back, each pixel's (tag, slot) a code into pick_slot (its joints and weights on pick_bone), its region's label.
// The read-back submits the frame's command buffer, so it runs before a frame (posestudio_pre_frame), asked for by pick_request.
u64 pick_key_of(const BakeSpec *s, const f32 view[16], const f32 proj[16])
{
    u64 k = 1469598103934665603ull ^ fkey();
    auto mix = [&](const void *p, size_t n) {
        for (size_t i = 0; i < n; i++) k = (k ^ ((const u8 *)p)[i]) * 1099511628211ull;
    };
    mix(s->motion, strlen(s->motion)), mix(&s->frame, 4), mix(&s->yaw, 4), mix(s->face, strlen(s->face)), mix(&s->face_frame, 4);
    mix(view, 64), mix(proj, 64), mix(s->body, sizeof s->body), mix(&s->nbody, 1);
    return k;
}

void pick_request(const BakeSpec *s, const f32 view[16], const f32 proj[16])
{
    const u64 k = pick_key_of(s, view, proj);
    if (k == S.pick_key && S.pick_ok) return;
    S.pick_spec = *s, S.pick_want = true;
    memcpy(S.pick_view, view, sizeof S.pick_view), memcpy(S.pick_proj, proj, sizeof S.pick_proj);
}

void pick_capture()
{
    S.pick_want = false;
    const BakeSpec *s = &S.pick_spec;
    const u64 k = pick_key_of(s, S.pick_view, S.pick_proj);
    ModelsBake *b = pose_of(s, s->motion[0] ? s->motion : "wait", s->frame, true);
    if (!b) return;   // (still importing: asked again next frame)
    S.pick_key = k, S.pick_ok = false;
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, S.pick_proj, S.pick_view);
    memcpy(v.view, S.pick_view, sizeof v.view);
    v.light_dir = (Vec3){ 0.0F, 0.0F, 1.0F };
    v.light_col[0] = v.light_col[1] = v.light_col[2] = 1.0F;
    if (!S.pick_t) S.pick_t = mesh_target_create_float(PICK_N, PICK_N);
    std::vector<f32> px((size_t)PICK_N * PICK_N * 4), rg((size_t)PICK_N * PICK_N * 4);
    bool ok = S.pick_t != NULL;
    for (int pass = 0; pass < 2 && ok; pass++) {
        mesh_target_begin(S.pick_t, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(pass ? MESH_CAPTURE_REGION : MESH_CAPTURE_SLOT);
        models_bake_draw(S.env.models, b, &v);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(S.pick_t);
        ok = mesh_target_read(S.pick_t, pass ? rg.data() : px.data());
    }
    if (!ok) {
        models_bake_end(b);
        return;
    }
    // the bones: every body's after the last
    S.pick_bone.clear();
    s32 base[4];
    for (s32 body = 0; body < 4; body++) {
        base[body] = -1;
        const s32 n = models_bake_bones(b, body, NULL, NULL, 0);
        if (n <= 0) continue;
        char(*nm)[32] = (char(*)[32])malloc(sizeof *nm * (size_t)n);
        std::vector<s16> par((size_t)n);
        models_bake_bones(b, body, nm, par.data(), n);
        base[body] = (s32)S.pick_bone.size();
        for (s32 j = 0; j < n; j++) {
            BakeBone o;
            memset(&o, 0, sizeof o);
            snprintf(o.name, sizeof o.name, "%s", nm[(size_t)j]);
            o.parent = par[(size_t)j] >= 0 && par[(size_t)j] < n ? (s16)(base[body] + par[(size_t)j]) : -1;
            o.body = (u8)body;
            S.pick_bone.push_back(o);
        }
        free(nm);
    }
    // the slots met, and each pixel's code (rows top first: the target's are bottom-up)
    S.pick_slot.assign(1, BakeSlot{});
    S.pick_px.assign((size_t)PICK_N * PICK_N, 0);
    S.pick_rg.assign((size_t)PICK_N * PICK_N, 0);
    std::vector<std::pair<u32, u16>> seen;
    for (u32 y = 0; y < PICK_N; y++)
        for (u32 x = 0; x < PICK_N; x++) {
            const size_t si = ((size_t)(PICK_N - 1 - y) * PICK_N + x) * 4, di = (size_t)y * PICK_N + x;
            if (rg[si + 3] >= 0.5F) S.pick_rg[di] = (u8)(rg[si] + 0.5F);
            if (px[si + 3] < 0.5F) continue;
            const u32 slot = (u32)(px[si] + 0.5F), tag = (u32)(px[si + 1] + 0.5F);
            if (!tag || slot >= 65536u || tag >= 65536u) continue;
            const u32 key = tag << 16 | slot;
            u16 code = 0;
            bool found = false;
            for (const auto &e : seen)
                if (e.first == key) code = e.second, found = true;
            if (!found) {
                s32 body;
                u16 jt[BAKE_SLOT_INFL];
                f32 wt[BAKE_SLOT_INFL];
                const s32 n = models_bake_slot(b, tag, slot, &body, jt, wt, BAKE_SLOT_INFL);
                if (n > 0 && body >= 0 && body < 4 && base[body] >= 0 && S.pick_slot.size() < 65535u) {
                    BakeSlot o;
                    memset(&o, 0, sizeof o);
                    f32 tot = 0.0F;
                    for (s32 q = 0; q < n; q++) tot += wt[q];
                    for (s32 q = 0; q < n; q++) {
                        const u32 jj = (u32)base[body] + jt[q];
                        o.joint[q] = (u16)(jj < S.pick_bone.size() ? jj : 0);
                        o.weight[q] = (u8)(tot > 0.0F ? wt[q] / tot * 255.0F + 0.5F : 0.0F);
                    }
                    code = (u16)S.pick_slot.size();
                    S.pick_slot.push_back(o);
                }
                seen.push_back({ key, code });
            }
            S.pick_px[di] = code;
        }
    // the regions' labels (this costume's: models_bake_labels)
    const f32(*mean)[3] = NULL;
    const u32 *count = NULL;
    const SkLabels *lab = models_bake_labels(b, &mean, &count);
    S.pick_label.assign(256, 0);
    for (u32 r = 1; lab && r <= lab->nreg && r < 256; r++) S.pick_label[r] = lab->reg[r].label;
    models_bake_end(b);
    S.pick_ok = !S.pick_bone.empty();
    S.ov_key = 0;
}

// The joints a spec's pop-out takes on the picked bones (bakeport_popout_joints), and each slot's share in them (>= 0.5: in).
void pick_select(const BakeSpec *s, std::vector<u8> &sel)
{
    sel.assign(S.pick_bone.size(), 0);
    if (S.pick_bone.empty()) return;
    BakePortrait t;
    memset(&t, 0, sizeof t);
    t.bone = S.pick_bone.data(), t.nbone = (u32)S.pick_bone.size();
    bakeport_popout_joints(&t, s, sel.data());
}
f32 slot_share(const BakeSlot &sl, const std::vector<u8> &sel)
{
    f32 tot = 0.0F, in = 0.0F;
    for (int k = 0; k < BAKE_SLOT_INFL; k++) tot += sl.weight[k], in += sel[sl.joint[k]] ? sl.weight[k] : 0;
    return tot > 0.0F ? in / tot : 0.0F;
}

// The picked pixel under a point of the view (normalized), its main bone (-1 none) and its region's label (0 none).
s32 pick_at(f32 u, f32 v, u8 *label)
{
    *label = 0;
    if (!S.pick_ok || u < 0.0F || v < 0.0F || u >= 1.0F || v >= 1.0F) return -1;
    const size_t i = (size_t)(v * PICK_N) * PICK_N + (size_t)(u * PICK_N);
    *label = S.pick_label.empty() ? 0 : S.pick_label[S.pick_rg[i]];
    const u16 c = S.pick_px[i];
    return c && S.pick_slot[c].weight[0] ? (s32)S.pick_slot[c].joint[0] : -1;
}

// The overlay over the 3D view: the pop-out's parts (magenta, by their share) and the hovered bone's subtree (cyan).
void pick_overlay(const BakeSpec *s)
{
    if (!S.pick_ok) return;
    u64 k = S.pick_key ^ (u64)(u32)(S.hover_bone + 1) * 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < s->npop; i++)
        for (const char *c = s->pop[i]; *c; c++) k = (k ^ (u8)*c) * 1099511628211ull;
    for (int i = 0; i < s->npop_add + s->npop_rem; i++)
        for (const char *c = i < s->npop_add ? s->pop_add[i] : s->pop_rem[i - s->npop_add]; *c; c++) k = (k ^ (u8)*c) * 1099511628211ull ^ (u64)i;
    if (k == S.ov_key && S.pick_ov) return;
    S.ov_key = k;
    std::vector<u8> sel, hov;
    pick_select(s, sel);
    hov.assign(S.pick_bone.size(), 0);
    if (S.hover_bone >= 0) {
        BakeSpec h;
        memset(&h, 0, sizeof h);
        h.npop = 1;
        snprintf(h.pop[0], sizeof h.pop[0], "%s", S.pick_bone[(size_t)S.hover_bone].name);
        pick_select(&h, hov);
    }
    std::vector<f32> ws(S.pick_slot.size()), wh(S.pick_slot.size());
    for (size_t i = 1; i < S.pick_slot.size(); i++) ws[i] = slot_share(S.pick_slot[i], sel), wh[i] = slot_share(S.pick_slot[i], hov);
    const SkTaxonomy *tax = sk_taxonomy();
    S.pick_ovpx.assign((size_t)PICK_N * PICK_N * 4, 0);
    for (size_t i = 0; i < (size_t)PICK_N * PICK_N; i++) {
        const u16 c = S.pick_px[i];
        f32 a = c ? (ws[c] >= 0.5F ? 1.0F : 0.0F) : 0.0F;
        const u8 lb = S.pick_label.empty() ? 0 : S.pick_label[S.pick_rg[i]];
        for (int q = 0; q < s->npop_add + s->npop_rem && lb && tax; q++) {   // (the regions forced in or out: bakeport_popout's rule)
            const char *pat = q < s->npop_add ? s->pop_add[q] : s->pop_rem[q - s->npop_add];
            const char *nm = sk_label_name(tax, lb);
            const size_t pn = strlen(pat);
            const bool hit = nm && (pn && pat[pn - 1] == '*' ? !strncmp(nm, pat, pn - 1) : !strcmp(nm, pat) || sk_label_in(tax, lb, pat));
            if (hit) a = q < s->npop_add ? 1.0F : 0.0F;
        }
        u8 *o = &S.pick_ovpx[i * 4];
        if (c && wh[c] >= 0.5F) o[0] = 60, o[1] = 230, o[2] = 255, o[3] = 150;
        else if (a > 0.0F) o[0] = 255, o[1] = 60, o[2] = 220, o[3] = 120;
    }
    if (S.pick_ov) S.pick_ov = mesh_image_update(S.pick_ov, S.pick_ovpx.data(), PICK_N, PICK_N);
    else {
        RmImage im = { PICK_N, PICK_N, S.pick_ovpx.data() };
        S.pick_ov = mesh_image_upload(&im, true, false);
    }
}

// A bone clicked: alone in the pop-out (or out of it, when it was the only one), or with shift added to it / taken out of it.
void pop_toggle(const char *name, bool add)
{
    const BakeSpec s = resolved();
    BakeSpecTable *t = edit_table();
    if (!t || !name || !name[0]) return;
    BakeSpec n = s;
    s32 at = -1;
    for (s32 i = 0; i < n.npop; i++)
        if (!strcmp(n.pop[i], name)) at = i;
    if (add) {
        if (at >= 0) {
            for (s32 i = at; i + 1 < n.npop; i++) memcpy(n.pop[i], n.pop[i + 1], sizeof n.pop[i]);
            n.npop--;
        } else if (n.npop < BAKE_POP_BONES) {
            snprintf(n.pop[n.npop++], sizeof n.pop[0], "%s", name);
        } else {
            snprintf(S.status, sizeof S.status, "a pop-out holds at most %d bones", BAKE_POP_BONES);
            return;
        }
    } else {
        const bool only = at >= 0 && n.npop == 1;
        n.npop = only ? 0 : 1;
        if (!only) snprintf(n.pop[0], sizeof n.pop[0], "%s", name);
    }
    t->s.npop = n.npop, memcpy(t->s.pop, n.pop, sizeof t->s.pop), t->set |= BS_POPOUT;
    commit();
}

// A region pattern into popout_add (which 0) or popout_remove (1): added, or taken out when it's there.
void pop_region(const char *pat, int which)
{
    const BakeSpec s = resolved();
    BakeSpecTable *t = edit_table();
    if (!t || !pat || !pat[0] || strlen(pat) >= BAKE_POP_REGION) return;
    char(*L)[BAKE_POP_REGION] = which ? t->s.pop_rem : t->s.pop_add;
    u8 *n = which ? &t->s.npop_rem : &t->s.npop_add;
    const u64 bit = which ? BS_POPOUT_REMOVE : BS_POPOUT_ADD;
    if (!(t->set & bit)) {   // (from what the table inherits)
        *n = which ? s.npop_rem : s.npop_add;
        memcpy(L, which ? s.pop_rem : s.pop_add, sizeof t->s.pop_add);
    }
    s32 at = -1;
    for (s32 i = 0; i < *n; i++)
        if (!strcmp(L[i], pat)) at = i;
    if (at >= 0) {
        for (s32 i = at; i + 1 < *n; i++) memcpy(L[i], L[i + 1], BAKE_POP_REGION);
        (*n)--;
    } else if (*n < BAKE_POP_REGIONS) {
        snprintf(L[(*n)++], BAKE_POP_REGION, "%s", pat);
    }
    t->set |= bit;
    commit();
}

// The pop-out's panel: the bones (each with what its subtree takes), the regions added and removed, clear.
void popout_panel(const PFighter *f, const BakeSpec *s)
{
    ImGui::SeparatorText("the pop-out (live: no re-bake)");
    ImGui::TextDisabled("parts that stand past the hexagon (over the neighbours): bones picked on the model (B), each with its subtree");
    if (ImGui::Button(S.mouse == MOUSE_POP ? "picking bones... (B)" : "pick bones (B)")) S.mouse = S.mouse == MOUSE_POP ? MOUSE_CAMERA : MOUSE_POP;
    ImGui::SameLine();
    BakeSpecTable *t;
    const BakeSpecTable *et = bake_specs_find(S.w, S.game, f->id, S.scope_costume ? S.costume : -1);
    ImGui::BeginDisabled(!et || !(et->set & (BS_POPOUT | BS_POPOUT_ADD | BS_POPOUT_REMOVE)));
    if (ImGui::Button("clear the pop-out") && (t = edit_table())) t->set &= ~(u64)(BS_POPOUT | BS_POPOUT_ADD | BS_POPOUT_REMOVE), commit();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("none") && (t = edit_table())) t->s.npop = 0, t->set |= BS_POPOUT, commit();
    std::vector<u8> sel;
    pick_select(s, sel);
    for (s32 i = 0; i < s->npop; i++) {
        ImGui::PushID(i);
        if (ImGui::SmallButton("x")) {
            pop_toggle(s->pop[i], true);
            ImGui::PopID();
            break;
        }
        ImGui::SameLine();
        // the subtree's names (what this bone takes): its descendants on the picked bones
        std::string sub;
        s32 nsub = 0;
        BakeSpec one;
        memset(&one, 0, sizeof one);
        one.npop = 1;
        snprintf(one.pop[0], sizeof one.pop[0], "%s", s->pop[i]);
        std::vector<u8> os;
        pick_select(&one, os);
        for (size_t j = 0; j < os.size(); j++)
            if (os[j] && strcmp(S.pick_bone[j].name, s->pop[i]) && S.pick_bone[j].body == 0) {
                if (nsub < 12) sub += (nsub ? ", " : "") + std::string(S.pick_bone[j].name);
                nsub++;
            }
        const bool found = !os.empty() && std::find(os.begin(), os.end(), 1) != os.end();
        ImGui::TextColored(found || !S.pick_ok ? ImVec4(1, 0.5F, 0.9F, 1) : ImVec4(1, 0.4F, 0.3F, 1), "%s", s->pop[i]);
        ImGui::SameLine();
        if (!S.pick_ok) ImGui::TextDisabled("(pick bones to see its subtree)");
        else if (!found) ImGui::TextDisabled("(no such bone on this model)");
        else ImGui::TextDisabled("+ %d: %s%s", (int)nsub, sub.c_str(), nsub > 12 ? ", ..." : "");
        ImGui::PopID();
    }
    if (!s->npop) ImGui::TextDisabled(s->npop_add ? "no bones (the regions alone)" : "none: the plain hexagon");
    if (bake_spec_expands(s)) ImGui::TextDisabled("(not drawn: \"stretch the hexagon\" is on)");
    static char rbuf[BAKE_POP_REGION];
    ImGui::SetNextItemWidth(140);
    ImGui::InputTextWithHint("##region", "hair, mark.*", rbuf, sizeof rbuf);
    ImGui::SameLine();
    if (ImGui::Button("+ add region")) pop_region(rbuf, 0);
    ImGui::SameLine();
    if (ImGui::Button("- remove region")) pop_region(rbuf, 1);
    for (int w = 0; w < 2; w++) {
        const s32 n = w ? s->npop_rem : s->npop_add;
        if (!n) continue;
        ImGui::TextUnformatted(w ? "removed:" : "added:");
        for (s32 i = 0; i < n; i++) {
            const char *p = w ? s->pop_rem[i] : s->pop_add[i];
            ImGui::SameLine();
            ImGui::PushID(w * 16 + i);
            if (ImGui::SmallButton(p)) pop_region(p, w);
            ImGui::PopID();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(click one to take it out)");
    }
    ImGui::TextDisabled("in the 3D view (B): click a bone alone, shift+click adds it / takes it out; A / X: the region under the cursor added / removed");
}

void view_panel(f32 w, f32 h)
{
    const PFighter *f = cur_fighter();
    ImGui::BeginChild("view3d", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::RadioButton("still (the bake)", &S.view, VIEW_STILL);
    ImGui::SameLine();
    ImGui::RadioButton("browse", &S.view, VIEW_BROWSE);
    ImGui::SameLine();
    ImGui::RadioButton("sequence", &S.view, VIEW_SEQUENCE);
    BakeSpec s = resolved();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::SliderFloat("bake over it", &S.overlay, 0.0F, 1.0F, "%.2f");
    ImGui::SameLine();
    ImGui::TextDisabled("  camera: %s", s.has_cam ? "the spec's" : "automatic (drag to set)");
    ImGui::TextDisabled("mouse:");
    ImGui::SameLine();
    ImGui::RadioButton("camera (Esc)", &S.mouse, MOUSE_CAMERA);
    ImGui::SameLine();
    ImGui::RadioButton("crop (C)", &S.mouse, MOUSE_CROP);
    ImGui::SameLine();
    ImGui::RadioButton("mark the head (T)", &S.mouse, MOUSE_HEAD);
    ImGui::SameLine();
    ImGui::RadioButton("pop-out (B)", &S.mouse, MOUSE_POP);
    if (s.nbody) {   // a group fighter: its bodies picked and moved in the view, in the shared placement or the grid cell's own
        ImGui::TextDisabled("a group's bodies:");
        ImGui::SameLine();
        ImGui::RadioButton("bodies (M)", &S.mouse, MOUSE_BODY);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the shared placement (bodies): the player's box still, its idle / select sequences and the live model%s",
                                                      s.cell.set & BC_BODIES ? "" : ", and the grid cell (it has no placement of its own)");
        ImGui::SameLine();
        ImGui::RadioButton("cell bodies (K)", &S.mouse, MOUSE_CELLBODY);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the grid cell's own placement (cell_bodies): the select screen's grid alone; the view shows the cell's render");
    }
    const bool cellm = cell_mode(&s);
    if (cellm) s = bake_spec_cell(&s);   // (the view: the grid cell's own render, its spec)
    const s32 vmode = cellm ? VIEW_STILL : S.view;   // (the cell is a still: its bake's pose)
    ImVec2 avail = ImGui::GetContentRegionAvail();
    f32 side = avail.x < avail.y ? avail.x : avail.y;
    f32 sc = ImGui::GetIO().DisplayFramebufferScale.x;
    u32 px = (u32)(side * sc);
    if (!f || px < 16) {
        ImGui::EndChild();
        return;
    }
    if (!S.vt || S.vw != px) {
        mesh_target_destroy(S.vt);
        S.vt = mesh_target_create(px, px);
        S.vw = px;
    }
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 o(p0.x + (avail.x - side) * 0.5F, p0.y + (avail.y - side) * 0.5F);
    f32 cam[6], view[16], proj[16];
    // The browsed motion is framed by its own first frame: the camera is fitted to the pose it is asked for, and a motion that
    // moves its root through a scene (Ultimate's Joker's wins, the bus) left the spec's framing a long way from the model
    BakeSpec cs = s;
    if (vmode == VIEW_BROWSE && S.browse[0] && !s.has_cam) snprintf(cs.motion, sizeof cs.motion, "%s", S.browse), cs.frame = 0.0F, cs.face[0] = 0;
    bool have_cam = camera(&cs, cam, view, proj);
    bool drawn = false;
    mesh_target_begin(S.vt, 0.16F, 0.17F, 0.21F);
    if (have_cam) {
        BakeSeq q;
        bake_seq_reset(&q, 1);
        q.phase = BSEQ_PLAY, q.cur = BSEQ_STILL, q.prev = -1;
        BakeSpec ds = s;
        if (vmode == VIEW_STILL) {
            ModelsBake *b = pose_of(&s, s.motion[0] ? s.motion : "wait", s.frame, true);
            if (b) q.cur_t = bake_seq_frame(s.frame, models_bake_length(b)), models_bake_end(b);
            q.cur_f[0] = q.cur_t;
            drawn = models_seq_draw(S.env.models, S.game, f->kind, S.costume, false, &ds, &q, view, proj, 0.0F, s.fx ? MODELS_FX_SLOT_STUDIO : -1);   // (effects only on the spec's opt-in: fx)
        } else if (vmode == VIEW_BROWSE && S.browse[0]) {
            snprintf(ds.motion, sizeof ds.motion, "%s", S.browse);
            ds.face[0] = 0, q.cur_t = S.bframe, q.cur_f[0] = S.bframe;
            if (S.lpreview && range_loop(&s, S.rtrack, &ds)) {   // the range's loop, its seam blended
                BakeLoopFrame lf;
                bake_seq_loop_frame(&ds, BAKE_LOOP_IDLE, S.blen, S.lclock, &lf);
                q.cur = BSEQ_IDLE, q.cur_t = S.lclock, q.cur_f[0] = lf.f, q.cur_f[1] = lf.f2, q.cur_f[2] = lf.w;
            }
            drawn = models_seq_draw(S.env.models, S.game, f->kind, S.costume, false, &ds, &q, view, proj, (f32)(S.last_ms * 0.06), s.fx ? MODELS_FX_SLOT_STUDIO : -1);
        } else if (vmode == VIEW_SEQUENCE && S.q.phase >= BSEQ_PLAY) {
            drawn = models_seq_draw(S.env.models, S.game, f->kind, S.costume, false, &s, &S.q, view, proj, (f32)(S.last_ms * 0.06), s.fx ? MODELS_FX_SLOT_STUDIO : -1);
        }
    }
    mesh_target_end(S.vt);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + avail.x, p0.y + avail.y), IM_COL32(20, 20, 26, 255));
    dl->AddImage(tex_id(mesh_target_native(S.vt)), o, ImVec2(o.x + side, o.y + side), ImVec2(0, 1), ImVec2(1, 0));
    // the cell's crop (live: the working parameters on the bake's rects), the head and the silhouette's box of the bake
    // (when it was baked with this camera)
    BakedTex bt;
    f32 cr[4] = { 0, 0, 0, 0 };
    const bool baked = cellm ? bakedart_full_cell(S.game, f->kind, S.costume, f->id, false, &bt) == BAKEDART_READY   // (the cell's own bake)
                             : bakedart_get(S.game, f->kind, S.costume, f->id, false, &bt);
    const bool crop_ok = baked && crop_of(&bt, &s, cr);
    ImVec2 c0(o.x + cr[0] * side, o.y + cr[1] * side), c1(o.x + cr[2] * side, o.y + cr[3] * side);
    const f32 hs = 8.0F;
    ImVec2 corner[4] = { c0, ImVec2(c1.x, c0.y), ImVec2(c0.x, c1.y), c1 };
    if (baked) {
        if (S.overlay > 0.0F) dl->AddImage(tex_id(bt.tex), o, ImVec2(o.x + side, o.y + side), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(S.overlay * 255.0F)));
        dl->AddRect(ImVec2(o.x + bt.body[0] * side, o.y + bt.body[1] * side), ImVec2(o.x + bt.body[2] * side, o.y + bt.body[3] * side), IM_COL32(0, 220, 255, 150), 0.0F, 0, 1.0F);
        if (S.mouse != MOUSE_CAMERA && crop_ok) {   // the head the face anchor centres on: marked (yellow) or detected (blue)
            const f32 *hd = s.has_head ? s.head : bt.bake_head;
            if (s.has_head || bt.head_method != BAKE_HEAD_NONE)
                dl->AddRect(ImVec2(o.x + hd[0] * side, o.y + hd[1] * side), ImVec2(o.x + hd[2] * side, o.y + hd[3] * side),
                            s.has_head ? IM_COL32(255, 220, 60, 230) : IM_COL32(90, 160, 255, 200), 0.0F, 0, 1.5F);
        }
        if (crop_ok) {
            dl->AddRect(c0, c1, IM_COL32(255, 80, 220, 230), 0.0F, 0, S.mouse == MOUSE_CROP ? 2.5F : 2.0F);
            if (S.mouse == MOUSE_CROP)
                for (int k = 0; k < 4; k++)
                    dl->AddRectFilled(ImVec2(corner[k].x - hs * 0.5F, corner[k].y - hs * 0.5F), ImVec2(corner[k].x + hs * 0.5F, corner[k].y + hs * 0.5F),
                                      IM_COL32(255, 80, 220, 255));
        }
    }
    if (cellm && crop_ok) {   // the grid cell's hexagon in its crop (the select screen's layout as the tab has it), in the cell mode's orange
        const PsLay L = ps_lay_current();
        f32 hv[12];
        bake_cell_hex(cr, L.sx, L.sy, L.tilt, hv);
        ImVec2 hx[6];
        for (int k = 0; k < 6; k++) hx[k] = ImVec2(o.x + hv[2 * k] * side, o.y + hv[2 * k + 1] * side);
        dl->AddPolyline(hx, 6, IM_COL32(255, 150, 50, 230), ImDrawFlags_Closed, 2.5F);
    } else if (!cellm) {   // the player's hexagon this square frames (the bake and the live panel both fill the square)
        const f32 tw = ps_tilt() * 3.14159265F / 180.0F, hr = side * 0.5F;
        ImVec2 hx[6], hc(o.x + side * 0.5F, o.y + side * 0.5F);
        for (int k = 0; k < 6; k++) hx[k] = ImVec2(hc.x + hr * cosf((f32)k * 3.14159265F / 3.0F + tw), hc.y + hr * sinf((f32)k * 3.14159265F / 3.0F + tw));
        f32 hv[12], fr[3];
        for (int k = 0; k < 6; k++) hv[2 * k] = hx[k].x, hv[2 * k + 1] = hx[k].y;
        bake_frame_square(hv, 6, hc.x, hc.y, fr);
        f32 g = side / fr[2];   // (the hexagon scaled so its frame is the square)
        for (int k = 0; k < 6; k++) hx[k] = ImVec2(hc.x + (hx[k].x - hc.x) * g, hc.y + (hx[k].y - hc.y) * g);
        dl->AddPolyline(hx, 6, IM_COL32(230, 70, 70, 160), ImDrawFlags_Closed, 2.0F);
    }
    if (S.mouse == MOUSE_POP && have_cam) {   // the pop-out: the bone layer of the still (the view shows it), the parts and the hover over it
        pick_request(&s, view, proj);
        const ImVec2 mp = ImGui::GetIO().MousePos;
        f32 u = (mp.x - o.x) / side, v = (mp.y - o.y) / side;
        if (S.hover_force[0] >= 0.0F) u = S.hover_force[0], v = S.hover_force[1];
        // (AllowWhenBlockedByActiveItem: on the click's release frame the view's own button below is still the active item, and
        // a plain IsWindowHovered is false then, so the click found no bone)
        S.hover_bone = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) || S.hover_force[0] >= 0.0F
                           ? pick_at(u, v, &S.hover_label) : -1;
        pick_overlay(&s);
        if (S.pick_ok && S.pick_ov) dl->AddImage(tex_id(mesh_image_native(S.pick_ov)), o, ImVec2(o.x + side, o.y + side));
        if (S.hover_bone >= 0) {
            const SkTaxonomy *tax = sk_taxonomy();
            const char *ln = S.hover_label && tax ? sk_label_name(tax, S.hover_label) : NULL;
            char tip[160];
            snprintf(tip, sizeof tip, "%s%s%s%s", S.pick_bone[(size_t)S.hover_bone].name, S.pick_bone[(size_t)S.hover_bone].body ? " (another body)" : "",
                     ln ? "   region " : "", ln ? ln : "");
            const ImVec2 tp(o.x + u * side + 14.0F, o.y + v * side + 10.0F), ts = ImGui::CalcTextSize(tip);
            dl->AddRectFilled(ImVec2(tp.x - 3, tp.y - 2), ImVec2(tp.x + ts.x + 3, tp.y + ts.y + 2), IM_COL32(10, 10, 14, 220), 3.0F);
            dl->AddText(tp, IM_COL32(120, 235, 255, 255), tip);
        }
        if (!S.pick_ok) dl->AddText(ImVec2(o.x + 8, o.y + 8), IM_COL32(255, 220, 120, 255), "(the bones: posing...)");
    }
    // a group's bodies (M, or K the cell's): a marker at each one's middle, the one being placed lit; the click below picks, the drag moves
    const BakeGroup *bgrp = s.nbody && (S.mouse == MOUSE_BODY || cellm) && have_cam ? bake_group_of_kind(S.game, f->kind) : NULL;
    f32 bmid[BAKE_BODIES][2];
    bool bvis[BAKE_BODIES] = { false, false, false, false };
    for (int j = 0; bgrp && j < bgrp->n && j <= s.nbody; j++) {
        const f32 *pl = j ? s.body[j - 1] : NULL, sc = pl && pl[2] > 0.0F ? pl[2] : 1.0F;
        const f32 P[3] = { pl ? pl[0] * bgrp->unit : 0.0F, (pl ? pl[1] : 0.0F) * bgrp->unit + 0.4F * bgrp->unit * sc, pl ? pl[3] * bgrp->unit : 0.0F };
        bvis[j] = view_pt(view, proj, P, &bmid[j][0], &bmid[j][1]);
        if (!bvis[j]) continue;
        const ImVec2 c(o.x + bmid[j][0] * side, o.y + bmid[j][1] * side);
        const bool sel = j == S.body_sel;
        const ImU32 other = cellm ? IM_COL32(255, 150, 50, 220) : IM_COL32(120, 235, 255, 200);   // (orange: the cell's placement; cyan: the shared one)
        dl->AddCircle(c, sel ? 13.0F : 9.0F, sel ? IM_COL32(255, 220, 60, 255) : j ? other : IM_COL32(150, 150, 160, 160), 0, sel ? 3.0F : 2.0F);
        dl->AddText(ImVec2(c.x + 15.0F, c.y - 7.0F), IM_COL32(255, 255, 255, 220), bgrp->kind[j]);
    }
    dl->AddRect(o, ImVec2(o.x + side, o.y + side), IM_COL32(120, 120, 140, 255));
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("vp", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    bool hov = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    ImGuiIO &io = ImGui::GetIO();
    // the crop (C) and the head's box (T) before the camera: a drag they start is theirs
    const ImVec2 m = io.MousePos;
    int hc = -1;
    for (int k = 0; k < 4 && S.mouse == MOUSE_CROP && crop_ok; k++)
        if (fabsf(m.x - corner[k].x) < hs + 2 && fabsf(m.y - corner[k].y) < hs + 2) hc = k;
    const bool inside = crop_ok && m.x >= c0.x && m.x <= c1.x && m.y >= c0.y && m.y <= c1.y;
    if (hov && S.cdrag == 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (S.mouse == MOUSE_CROP && (hc >= 0 || inside)) S.cdrag = hc >= 0 ? 2 : 1, S.cdrag_m0 = m, memcpy(S.cdrag_r0, cr, sizeof cr);
        else if (S.mouse == MOUSE_HEAD && crop_ok) S.cdrag = 3, S.cdrag_m0 = m;
    }
    if (S.mouse == MOUSE_POP && hov && S.cdrag == 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
        ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0F).x * ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0F).x +
                ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0F).y * ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0F).y < 9.0F &&
        S.hover_bone >= 0)
        pop_toggle(S.pick_bone[(size_t)S.hover_bone].name, io.KeyShift);
    if (S.mouse == MOUSE_POP && hov && S.hover_label && !io.WantTextInput) {   // the region under the cursor: A into the pop-out, X out of it
        const SkTaxonomy *tax = sk_taxonomy();
        const char *ln = tax ? sk_label_name(tax, S.hover_label) : NULL;
        if (ln && ImGui::IsKeyPressed(ImGuiKey_A, false)) pop_region(ln, 0);
        if (ln && ImGui::IsKeyPressed(ImGuiKey_X, false)) pop_region(ln, 1);
    }
    if (bgrp) {   // pick the body nearest the click (the primary stays), then drag it: across and up, shift: across and in depth
        if (hov && S.bdrag < 0 && S.cdrag == 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            int best = -1;
            f32 bd = 0.2F * side;
            for (int j = 0; j < bgrp->n && j <= s.nbody; j++) {
                const f32 d = bvis[j] ? hypotf(m.x - (o.x + bmid[j][0] * side), m.y - (o.y + bmid[j][1] * side)) : 1e9F;
                if (d < bd) bd = d, best = j;
            }
            if (best >= 1) S.body_sel = best, S.bdrag = best;
        }
        if (S.bdrag >= 1 && S.bdrag <= s.nbody) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                f32 b[BAKE_BODY_F];
                memcpy(b, s.body[S.bdrag - 1], sizeof b);
                const f32 u = bgrp->unit, h = 0.1F * u;
                const int ax2 = io.KeyShift ? 3 : 1;   // (the second axis: y, or z with shift)
                const f32 P[3] = { b[0] * u, b[1] * u, b[3] * u };
                f32 a0[2], a1[2], a2[2];
                f32 Q[3] = { P[0] + h, P[1], P[2] }, R[3] = { P[0], P[1], P[2] };
                R[ax2 == 1 ? 1 : 2] += h;
                if (view_pt(view, proj, P, &a0[0], &a0[1]) && view_pt(view, proj, Q, &a1[0], &a1[1]) && view_pt(view, proj, R, &a2[0], &a2[1])) {
                    const f32 e1x = (a1[0] - a0[0]) * side / h, e1y = (a1[1] - a0[1]) * side / h;   // pixels per model unit along x and the second axis
                    const f32 e2x = (a2[0] - a0[0]) * side / h, e2y = (a2[1] - a0[1]) * side / h;
                    const f32 det = e1x * e2y - e1y * e2x;
                    if (fabsf(det) > 1e-6F) {
                        const f32 dx = (io.MouseDelta.x * e2y - io.MouseDelta.y * e2x) / det, d2 = (e1x * io.MouseDelta.y - e1y * io.MouseDelta.x) / det;
                        b[0] += dx / u, b[ax2] += d2 / u;
                        if (cellm) cell_body_put(&s, S.bdrag - 1, b);
                        else body_put(&s, S.bdrag - 1, b);
                    }
                }
            } else {
                S.bdrag = -1;
                commit();
            }
        }
    }
    bool wheel_used = false;
    if (S.cdrag == 1 || S.cdrag == 2) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && crop_ok) {
            f32 N[4];
            memcpy(N, S.cdrag_r0, sizeof N);
            if (S.cdrag == 1) {
                const f32 dx = (m.x - S.cdrag_m0.x) / side, dy = (m.y - S.cdrag_m0.y) / side;
                N[0] += dx, N[2] += dx, N[1] += dy, N[3] += dy;
            } else {   // about the centre, the cell's aspect kept: the farther of the mouse's two distances
                const f32 cx = (N[0] + N[2]) * 0.5F, cy = (N[1] + N[3]) * 0.5F, hw = (N[2] - N[0]) * 0.5F, hh = (N[3] - N[1]) * 0.5F;
                const f32 mx = fabsf((m.x - o.x) / side - cx), my = fabsf((m.y - o.y) / side - cy);
                f32 k = hw > 0 && hh > 0 ? fmaxf(mx / hw, my / hh) : 1.0F;
                k = k < 0.05F ? 0.05F : k;
                N[0] = cx - hw * k, N[2] = cx + hw * k, N[1] = cy - hh * k, N[3] = cy + hh * k;
            }
            set_crop(&bt, N);
        } else {
            S.cdrag = 0;
            commit();
        }
    } else if (S.cdrag == 3) {
        const ImVec2 a(fminf(S.cdrag_m0.x, m.x), fminf(S.cdrag_m0.y, m.y)), b(fmaxf(S.cdrag_m0.x, m.x), fmaxf(S.cdrag_m0.y, m.y));
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            dl->AddRect(a, b, IM_COL32(255, 220, 60, 255), 0.0F, 0, 2.0F);
        } else {
            S.cdrag = 0;
            BakeSpecTable *t = edit_table();
            if (t && b.x - a.x > 4.0F && b.y - a.y > 4.0F) {
                const f32 h4[4] = { (a.x - o.x) / side, (a.y - o.y) / side, (b.x - o.x) / side, (b.y - o.y) / side };
                memcpy(t->s.head, h4, sizeof h4), t->s.has_head = true, t->set |= BS_HEAD;
                commit();
            }
        }
    }
    if (S.mouse == MOUSE_CROP && hov && inside && io.MouseWheel != 0.0F && !io.KeyShift && S.cdrag == 0) {   // the crop about its centre
        const f32 k = powf(1.0F / 1.06F, io.MouseWheel), cx = (cr[0] + cr[2]) * 0.5F, cy = (cr[1] + cr[3]) * 0.5F;
        const f32 hw = (cr[2] - cr[0]) * 0.5F * k, hh = (cr[3] - cr[1]) * 0.5F * k;
        const f32 N[4] = { cx - hw, cy - hh, cx + hw, cy + hh };
        set_crop(&bt, N);
        commit();
        wheel_used = true;
    }
    if (S.mouse == MOUSE_CROP && io.MouseWheel != 0.0F) wheel_used = true;   // (crop mode: the wheel is the crop's alone,
                                                                              // never the camera's, inside the rect or not)
    const bool left_cam = S.cdrag == 0 && S.mouse != MOUSE_HEAD && S.bdrag < 0;   // (in crop mode a drag outside the rect still orbits)
    // (the cell-bodies mode leaves the camera alone: the view is the cell's camera, and a drag would set the still's `camera`)
    if (have_cam && !cellm && !wheel_used && (active || (hov && io.MouseWheel != 0.0F))) {
        f32 c2[6];
        memcpy(c2, cam, sizeof c2);
        f32 fov = s.fov;
        bool ch = false;
        if (active && left_cam && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0F)) {
            c2[3] -= io.MouseDelta.x * 0.3F, c2[4] += io.MouseDelta.y * 0.3F;
            c2[4] = c2[4] < -89.0F ? -89.0F : c2[4] > 89.0F ? 89.0F : c2[4];
            ch = true;
        }
        if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 2.0F) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 2.0F))) {
            f32 k = c2[5] * 2.0F * tanf(fov * 0.5F * 3.14159265F / 180.0F) / side;   // world units a pixel at the target
            f32 r[3] = { view[0], view[4], view[8] }, u[3] = { view[1], view[5], view[9] };   // the camera's right and up
            for (int j = 0; j < 3; j++) c2[j] += -io.MouseDelta.x * k * r[j] + io.MouseDelta.y * k * u[j];
            ch = true;
        }
        if (hov && io.MouseWheel != 0.0F && !wheel_used) {
            if (io.KeyShift) fov = fov * powf(0.95F, io.MouseWheel), fov = fov < 2.0F ? 2.0F : fov > 90.0F ? 90.0F : fov;
            else c2[5] *= powf(0.92F, io.MouseWheel);
            ch = true;
        }
        BakeSpecTable *t = ch ? edit_table() : NULL;
        if (t) {
            memcpy(t->s.cam, c2, sizeof c2), t->s.has_cam = true, t->set |= BS_CAMERA;
            if (fov != s.fov) t->s.fov = fov, t->set |= BS_FOV;
            S.cam_drag = true;
            if (!active) commit(), S.cam_drag = false;   // (the wheel: a step each)
        }
    }
    if (S.cam_drag && !active) commit(), S.cam_drag = false;
    ImGui::SetCursorScreenPos(ImVec2(p0.x + 6, p0.y + avail.y - 22));
    const char *hint = S.mouse == MOUSE_CROP ? "crop: drag the magenta rect to move it, a corner or the wheel over it to zoom   outside it: drags orbit and pan (the wheel does nothing)"
                       : S.mouse == MOUSE_HEAD ? "head: drag a box round the head (the face anchor centres on it)   right-drag: pan"
                       : S.mouse == MOUSE_BODY ? "bodies: click a body (its marker) and drag it across and up   shift-drag: across and in depth   drag elsewhere: orbit   fields below"
                       : cellm ? "cell bodies: click a body (its marker) and drag it across and up   shift-drag: across and in depth   the camera is the cell's (fixed here)   fields below"
                       : S.mouse == MOUSE_POP ? "pop-out: click a bone (its subtree, cyan) to pop it out alone, shift+click to add or take it out (magenta: the pop-out)   A / X: the region under the cursor in / out   drag: orbit"
                                               : "drag: orbit   right-drag: pan   wheel: dolly   shift+wheel: lens   C: crop   T: mark the head";
    ImGui::TextDisabled("%s   %s", hint, !have_cam ? "(loading)"
                                           : drawn ? (S.mouse != MOUSE_CAMERA && !crop_ok ? (cellm ? (S.bake_pid ? "(the cell's bake: baking...)" : "(no bake of the cell yet)")
                                                                                                  : "(no bake for this camera: re-bake to crop)")
                                                                                         : "")
                                                   : "(posing)");
    if (s.nbody && (S.mouse == MOUSE_BODY || cellm)) {   // which placement is being edited, over the view's top
        const char *what = cellm ? "editing THE GRID CELL's bodies (cell_bodies): the grid alone; the player's box and the live model keep theirs"
                         : s.cell.set & BC_BODIES ? "editing THE SHARED bodies (bodies): the player's box and the live model (the grid cell has its own: K)"
                                                  : "editing THE SHARED bodies (bodies): the player's box, the live model and the grid cell (K: the cell's own)";
        const f32 wrap = side - 16.0F;
        const ImVec2 tp(o.x + 8.0F, o.y + 6.0F), ts = ImGui::CalcTextSize(what, NULL, false, wrap);
        dl->AddRectFilled(ImVec2(tp.x - 4, tp.y - 3), ImVec2(tp.x + ts.x + 4, tp.y + ts.y + 3), cellm ? IM_COL32(90, 45, 10, 230) : IM_COL32(10, 50, 70, 230), 3.0F);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), tp, cellm ? IM_COL32(255, 190, 110, 255) : IM_COL32(140, 230, 255, 255), what, NULL, wrap);
    }
    ImGui::EndChild();
}

// --- a range of an animation: set in / set out on a track, its loop ------------------------------------------------------

const char *const kRangeTrack[BSEQ_TRACKS] = { "still", "idle", "select", "select idle" };

// The browsed motion's range on `track` under s as a loop in ds's idle track (ds.idle = the browsed motion): the still's
// A whole win sequence in one press (the user's: "a convenient button ... that automatically sets wins 1-3 on a fighter,
// using the melee trick for melee and the normal win and win_wait for the other games"): the table's sequence keys
// replaced. Melee: still winN@-5, idle winN's [-5, -1] pingponged at 0.1x, select winN to out -5, select idle linked.
// Brawl, Smash 4, Ultimate: still winN_wait@0, idle winN_wait, select winN (whole), back to winN_wait.
void set_win(s32 n)
{
    BakeSpecTable *t = edit_table();
    if (!t) return;
    const u64 seq = BS_POSE | BS_STILL_PLAY | BS_IDLE | BS_IDLE_FRAMES | BS_IDLE_LOOP | BS_IDLE_SEAM | BS_IDLE_SPEED | BS_SELECT |
                    BS_SELECT_FRAMES | BS_SELECT_IDLE | BS_SELECT_IDLE_FRAMES | BS_SELECT_IDLE_LOOP | BS_SELECT_IDLE_SEAM |
                    BS_SELECT_IDLE_SPEED | BS_SELECT_IDLE_LINK;
    t->set &= ~seq;
    snprintf(t->s.select, sizeof t->s.select, "win%d", (int)n);
    t->set |= BS_SELECT;
    if (S.game == MGAME_MELEE) {
        snprintf(t->s.motion, sizeof t->s.motion, "win%d", (int)n), t->s.frame = -5.0F;
        snprintf(t->s.idle, sizeof t->s.idle, "win%d", (int)n);
        t->s.loop_from[0] = -5.0F, t->s.loop_to[0] = -1.0F, t->s.loop_mode[0] = BAKE_LOOP_PINGPONG, t->s.loop_speed[0] = 0.1F;
        t->s.select_from = 0.0F, t->s.select_to = -5.0F;
        t->set |= BS_POSE | BS_IDLE | BS_IDLE_FRAMES | BS_IDLE_LOOP | BS_IDLE_SPEED | BS_SELECT_FRAMES;
    } else {
        snprintf(t->s.motion, sizeof t->s.motion, "win%d_wait", (int)n), t->s.frame = 0.0F;
        snprintf(t->s.idle, sizeof t->s.idle, "win%d_wait", (int)n);
        t->set |= BS_POSE | BS_IDLE;
    }
    commit();
}

// The track an edit of `tr` goes to: the select idle linked (select_idle_link) is the idle loop itself.
s32 edit_track(const BakeSpec *s, s32 tr) { return tr == BSEQ_SELECT_IDLE && s->select_idle_link ? BSEQ_IDLE : tr; }

// Link the select idle to the idle (its keys dropped from the table: the idle's apply), or unlink it (a copy of the
// idle's motion, part, mode, seam and speed as its own, to edit from there). Linked from the select idle's own track
// (from_select), the select idle's motion and loop are copied to the idle first, so the loop being edited is the one kept.
void set_link(const BakeSpec &s, bool on, bool from_select = false)
{
    BakeSpecTable *t = edit_table();
    if (!t) return;
    const u64 own = BS_SELECT_IDLE | BS_SELECT_IDLE_FRAMES | BS_SELECT_IDLE_LOOP | BS_SELECT_IDLE_SEAM | BS_SELECT_IDLE_SPEED;
    if (on && from_select && !s.select_idle_link && s.select_idle[0]) {   // the select idle's own loop becomes the idle's
        snprintf(t->s.idle, sizeof t->s.idle, "%s", s.select_idle);
        t->s.loop_from[0] = s.loop_from[1], t->s.loop_to[0] = s.loop_to[1], t->s.loop_mode[0] = s.loop_mode[1];
        t->s.loop_seam[0] = s.loop_seam[1], t->s.loop_speed[0] = s.loop_speed[1];
        t->set |= BS_IDLE | BS_IDLE_FRAMES | BS_IDLE_LOOP | BS_IDLE_SEAM | BS_IDLE_SPEED;
    }
    t->s.select_idle_link = on, t->set |= BS_SELECT_IDLE_LINK;
    if (on) t->set &= ~own;
    else {
        snprintf(t->s.select_idle, sizeof t->s.select_idle, "%s", bake_seq_motion(&s, S.game, BSEQ_IDLE));
        t->s.loop_from[1] = s.loop_from[0], t->s.loop_to[1] = s.loop_to[0], t->s.loop_mode[1] = s.loop_mode[0];
        t->s.loop_seam[1] = s.loop_seam[0], t->s.loop_speed[1] = s.loop_speed[0];
        t->set |= own;
    }
    commit();
}

// [frame, frame + still_play] and the select's [from, to] wrapped; the loops as the spec closes them. False when the
// track plays another motion (the preview loops the whole browsed motion).
bool range_loop(const BakeSpec *s, s32 track, BakeSpec *ds)
{
    snprintf(ds->idle, sizeof ds->idle, "%s", S.browse);
    ds->loop_from[0] = 0.0F, ds->loop_to[0] = -1.0F, ds->loop_mode[0] = BAKE_LOOP_WRAP, ds->loop_seam[0] = 0.0F, ds->loop_speed[0] = 1.0F;
    track = edit_track(s, track);
    if (strcmp(bake_seq_motion(s, S.game, track), S.browse)) return true;
    switch (track) {
    case BSEQ_STILL:
        ds->loop_from[0] = s->frame;
        ds->loop_to[0] = s->still_play < 0.0F ? -1.0F : s->still_play > 0.0F ? bake_seq_frame(s->frame, S.blen) + s->still_play : s->frame;
        break;
    case BSEQ_SELECT: ds->loop_from[0] = s->select_from, ds->loop_to[0] = s->select_to; break;
    case BSEQ_IDLE:
    case BSEQ_SELECT_IDLE: {
        s32 k = track == BSEQ_IDLE ? BAKE_LOOP_IDLE : BAKE_LOOP_SELECT_IDLE;
        ds->loop_from[0] = s->loop_from[k], ds->loop_to[0] = s->loop_to[k], ds->loop_mode[0] = s->loop_mode[k], ds->loop_seam[0] = s->loop_seam[k];
        ds->loop_speed[0] = s->loop_speed[k];
        break;
    }
    default: break;
    }
    return true;
}

// Set in (out false) or out at frame fr of the browsed motion, on the range track: the still (its frame; out: how far
// it plays on, still_play), the idle loop (idle_frames), the select motion (select_frames), the select idle loop
// (select_idle_frames). A track that played another motion takes the browsed one, its range reset first.
void set_range(bool out, f32 fr)
{
    BakeSpecTable *t = edit_table();
    if (!t || !S.browse[0]) return;
    BakeSpec s = resolved();
    const s32 tr = edit_track(&s, S.rtrack);
    bool same = !strcmp(bake_seq_motion(&s, S.game, tr), S.browse);
    switch (tr) {
    case BSEQ_STILL:
        if (!out || !same) snprintf(t->s.motion, sizeof t->s.motion, "%s", S.browse), t->s.frame = out ? 0.0F : fr, t->set |= BS_POSE;
        if (out) {
            f32 f0 = same ? bake_seq_frame(s.frame, S.blen) : 0.0F;
            t->s.still_play = fr > f0 ? fr - f0 : 0.0F, t->set |= BS_STILL_PLAY;
        }
        break;
    case BSEQ_SELECT:
        if (!same) snprintf(t->s.select, sizeof t->s.select, "%s", S.browse), t->s.select_from = 0.0F, t->s.select_to = -1.0F;
        else t->s.select_from = s.select_from, t->s.select_to = s.select_to;
        if (out) t->s.select_to = fr;
        else t->s.select_from = fr;
        t->set |= BS_SELECT | BS_SELECT_FRAMES;
        break;
    case BSEQ_IDLE:
    case BSEQ_SELECT_IDLE: {
        s32 k = tr == BSEQ_IDLE ? BAKE_LOOP_IDLE : BAKE_LOOP_SELECT_IDLE;
        char *name = k ? t->s.select_idle : t->s.idle;
        if (!same) {
            snprintf(name, BAKE_NAME, "%s", S.browse);
            t->s.loop_from[k] = 0.0F, t->s.loop_to[k] = -1.0F;
            t->set |= k ? BS_SELECT_IDLE : BS_IDLE;
        } else {
            t->s.loop_from[k] = s.loop_from[k], t->s.loop_to[k] = s.loop_to[k];
        }
        if (out) t->s.loop_to[k] = fr;
        else t->s.loop_from[k] = fr;
        t->set |= k ? BS_SELECT_IDLE_FRAMES : BS_IDLE_FRAMES;
        break;
    }
    default: return;
    }
    commit();
}

// The range's part of the scrubber: the track, set in / out, the loop's mode and seam, the preview.
void range_controls(const BakeSpec &s, f32 fr)
{
    ImGui::SeparatorText("a range (I in, O out)");
    for (s32 k = 0; k < BSEQ_TRACKS; k++) {
        if (k) ImGui::SameLine();
        ImGui::RadioButton(kRangeTrack[k], &S.rtrack, k);
    }
    if (ImGui::Button("set in (I)")) set_range(false, fr);
    ImGui::SameLine();
    if (ImGui::Button("set out (O)")) set_range(true, fr);
    ImGui::SameLine();
    if (ImGui::Checkbox("preview the loop", &S.lpreview)) S.lclock = 0.0F, S.view = VIEW_BROWSE;
    BakeSpec ds = s;
    bool same = !strcmp(bake_seq_motion(&s, S.game, S.rtrack), S.browse);
    range_loop(&s, S.rtrack, &ds);
    const f32 *rg = S.rtrack == BSEQ_SELECT ? &s.select_from : S.rtrack == BSEQ_STILL ? &s.frame : &s.loop_from[S.rtrack == BSEQ_SELECT_IDLE];
    f32 a = same ? bake_seq_frame(ds.loop_from[0], S.blen) : rg[0];   // (another motion's: as written)
    f32 b = same ? bake_seq_frame(ds.loop_to[0], S.blen) : S.rtrack == BSEQ_STILL ? s.still_play : S.rtrack == BSEQ_SELECT ? s.select_to : s.loop_to[S.rtrack == BSEQ_SELECT_IDLE];
    ImGui::TextDisabled("%s: %s  [%g, %g]%s", kRangeTrack[S.rtrack], bake_seq_motion(&s, S.game, S.rtrack)[0] ? bake_seq_motion(&s, S.game, S.rtrack) : "(none)",
                        (double)a, (double)(same && b < a ? a : b), same ? "" : "  (another motion: set in / out takes this one)");
    if (S.rtrack == BSEQ_IDLE || S.rtrack == BSEQ_SELECT_IDLE) {
        s32 k = edit_track(&s, S.rtrack) == BSEQ_IDLE ? BAKE_LOOP_IDLE : BAKE_LOOP_SELECT_IDLE;
        BakeSpecTable *t;
        bool link = s.select_idle_link;
        if (ImGui::Checkbox("select idle = idle (linked)", &link)) set_link(s, link, S.rtrack == BSEQ_SELECT_IDLE);
        if (link && S.rtrack == BSEQ_SELECT_IDLE) ImGui::TextDisabled("linked: this edits the idle loop");
        f32 spd = s.loop_speed[k];
        ImGui::SetNextItemWidth(130);
        if (ImGui::DragFloat("loop speed", &spd, 0.005F, 0.01F, 8.0F, "%.3fx", ImGuiSliderFlags_AlwaysClamp) && (t = edit_table()))
            t->s.loop_speed[k] = spd, t->set |= k ? BS_SELECT_IDLE_SPEED : BS_IDLE_SPEED;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        int mode = s.loop_mode[k];
        ImGui::SetNextItemWidth(130);
        if (ImGui::Combo("its loop", &mode, "wrap\0pingpong\0hold\0") && (t = edit_table()))
            t->s.loop_mode[k] = (u8)mode, t->set |= k ? BS_SELECT_IDLE_LOOP : BS_IDLE_LOOP, commit();
        if (mode == BAKE_LOOP_WRAP) {
            ImGui::SameLine();
            f32 seam = s.loop_seam[k];
            ImGui::SetNextItemWidth(130);
            if (ImGui::DragFloat("seam", &seam, 0.25F, 0.0F, 120.0F, "%.0f frames", ImGuiSliderFlags_AlwaysClamp) && (t = edit_table()))
                t->s.loop_seam[k] = seam, t->set |= k ? BS_SELECT_IDLE_SEAM : BS_IDLE_SEAM;
            if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        }
        ImGui::TextDisabled("wrap: back to in (seam: the end crossfades into the start)");
        ImGui::TextDisabled("pingpong: there and back   hold: stops on out");
    }
    if (S.lpreview) {
        BakeLoopFrame lf;
        bake_seq_loop_frame(&ds, BAKE_LOOP_IDLE, S.blen, S.lclock, &lf);
        ImGui::TextDisabled("loop preview: frame %.1f%s", (double)lf.f, lf.w > 0.0F ? "  (the seam)" : "");
    }
}

void browser_panel(f32 w, f32 h)
{
    const PFighter *f = cur_fighter();
    ImGui::BeginChild("browser", ImVec2(w, h), ImGuiChildFlags_Borders);
    if (!f) {
        ImGui::EndChild();
        return;
    }
    load_motions();
    f32 lw = 220.0F;
    ImGui::BeginChild("motions", ImVec2(lw, 0));
    ImGui::SetNextItemWidth(-1);
    char hint[64];
    snprintf(hint, sizeof hint, "search %d animations", (int)S.motions.size());
    ImGui::InputTextWithHint("##mfilter", hint, S.mfilter, sizeof S.mfilter);
    ImGui::BeginChild("mlist", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (!S.mok) ImGui::TextDisabled("loading the model...");
    BakeSpec s = resolved();
    for (const std::string &m : S.motions) {
        if (S.mfilter[0] && !sm_strcasestr(m.c_str(), S.mfilter)) continue;
        // (the shared names match Ultimate's spelling: "win1_wait" is its win_1_wait)
        auto same = [](const char *a, const char *b) {
            while (*a || *b) {
                if (*a == '_') { a++; continue; }
                if (*b == '_') { b++; continue; }
                if (*a++ != *b++) return false;
            }
            return true;
        };
        const char *tag = same(m.c_str(), bake_seq_motion(&s, S.game, BSEQ_STILL)) ? "  [still]"
                          : same(m.c_str(), bake_seq_motion(&s, S.game, BSEQ_IDLE)) ? "  [idle]"
                          : same(m.c_str(), bake_seq_motion(&s, S.game, BSEQ_SELECT)) ? "  [select]"
                          : s.select_idle[0] && same(m.c_str(), s.select_idle) ? "  [select idle]"
                                                                               : "";
        char line[96];
        snprintf(line, sizeof line, "%s%s", m.c_str(), tag);
        if (ImGui::Selectable(line, !strcmp(S.browse, m.c_str()))) {
            snprintf(S.browse, sizeof S.browse, "%s", m.c_str());
            S.bframe = 0.0F, S.view = VIEW_BROWSE;
        }
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("scrub", ImVec2(0, 0));
    if (!S.browse[0]) {
        ImGui::TextDisabled("pick an animation on the left to scrub it");
    } else {
        ModelsBake *b = pose_of(&s, S.browse, 0.0F, false);
        S.blen = b ? models_bake_length(b) : 0.0F;
        models_bake_end(b);
        ImGui::Text("%s  (%.0f frames)", S.browse, (double)S.blen + 1.0);
        if (ImGui::Button(S.playing ? "pause (P)" : "play (P)")) S.playing = !S.playing;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        ImGui::DragFloat("speed", &S.speed, 0.01F, 0.05F, 4.0F, "%.2fx");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##frame", &S.bframe, 0.0F, S.blen > 0.0F ? S.blen : 1.0F, "frame %.1f"))
            S.view = VIEW_BROWSE, S.playing = false, S.lpreview = false;
        f32 fr = roundf(S.bframe * 2.0F) * 0.5F;   // (frames on a half-frame grid in the file)
        ImGui::PushID("range");   // (its "still", "idle" ... radios beside the "this frame as" buttons)
        range_controls(s, fr);
        ImGui::PopID();
        ImGui::SeparatorText("this frame as");
        BakeSpecTable *t = NULL;
        if (ImGui::Button("still")) {
            if ((t = edit_table())) snprintf(t->s.motion, sizeof t->s.motion, "%s", S.browse), t->s.frame = fr, t->set |= BS_POSE, commit();
        }
        ImGui::SameLine();
        if (ImGui::Button("still (its end)")) {
            if ((t = edit_table())) snprintf(t->s.motion, sizeof t->s.motion, "%s", S.browse), t->s.frame = -1.0F, t->set |= BS_POSE, commit();
        }
        ImGui::SameLine();
        if (ImGui::Button("face")) {
            if ((t = edit_table())) snprintf(t->s.face, sizeof t->s.face, "%s", S.browse), t->s.face_frame = fr, t->set |= BS_FACE, commit();
        }
        if (ImGui::Button("idle loop")) {
            if ((t = edit_table())) snprintf(t->s.idle, sizeof t->s.idle, "%s", S.browse), t->set |= BS_IDLE, commit();
        }
        ImGui::SameLine();
        if (ImGui::Button("select (whole)")) {
            if ((t = edit_table())) {
                snprintf(t->s.select, sizeof t->s.select, "%s", S.browse), t->set |= BS_SELECT;
                t->s.select_from = 0.0F, t->s.select_to = -1.0F, t->set |= BS_SELECT_FRAMES;
                commit();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("select from here")) {
            if ((t = edit_table())) {
                if (strcmp(t->s.select, S.browse) || !(t->set & BS_SELECT)) snprintf(t->s.select, sizeof t->s.select, "%s", S.browse), t->s.select_to = -1.0F;
                t->set |= BS_SELECT | BS_SELECT_FRAMES, t->s.select_from = fr;
                commit();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("select to here")) {
            if ((t = edit_table())) {
                if (strcmp(t->s.select, S.browse) || !(t->set & BS_SELECT)) snprintf(t->s.select, sizeof t->s.select, "%s", S.browse), t->s.select_from = 0.0F;
                t->set |= BS_SELECT | BS_SELECT_FRAMES, t->s.select_to = fr;
                commit();
            }
        }
        if (ImGui::Button("select idle loop")) {
            if ((t = edit_table())) {   // (its own loop: unlinked)
                snprintf(t->s.select_idle, sizeof t->s.select_idle, "%s", S.browse), t->set |= BS_SELECT_IDLE;
                t->s.select_idle_link = false, t->set |= BS_SELECT_IDLE_LINK;
                commit();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("select idle = idle (link)")) set_link(s, true);
        ImGui::TextDisabled("still: %s@%g%s   idle: %s   select: %s [%g, %g]   select idle: %s", bake_seq_motion(&s, S.game, BSEQ_STILL),
                            (double)s.frame, s.face[0] ? " (face)" : "", bake_seq_motion(&s, S.game, BSEQ_IDLE), bake_seq_motion(&s, S.game, BSEQ_SELECT),
                            (double)s.select_from, (double)s.select_to, s.select_idle[0] ? s.select_idle : "(back to idle)");
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

// The player's hexagon as the select screen draws it (cssview.c draw_panel_hex, handoff): the still (the bake's
// silhouette box) in the hexagon, the live model in the square the bake fills, the still fading out above it.
void panel_preview(f32 w, const BakeSpec *s, bool have_lens)
{
    const PFighter *f = cur_fighter();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    f32 H = w * 0.78F, r = H * 0.47F;
    ImGui::Dummy(ImVec2(w, H));
    ImVec2 c(p.x + w * 0.5F, p.y + H * 0.5F);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + H), IM_COL32(26, 30, 44, 255), 6.0F);
    const f32 tw = ps_tilt() * 3.14159265F / 180.0F;
    ImVec2 hex[6], clip[6];
    for (int k = 0; k < 6; k++) {
        f32 an = (f32)k * 3.14159265F / 3.0F + tw;
        hex[k] = ImVec2(c.x + r * cosf(an), c.y + r * sinf(an));
        clip[k] = ImVec2(c.x + 0.94F * r * cosf(an), c.y + 0.94F * r * sinf(an));
    }
    dl->AddConvexPolyFilled(hex, 6, IM_COL32(36, 34, 42, 235));
    BakedTex bt;
    bool baked = f && bakedart_get(S.game, f->kind, S.costume, f->id, false, &bt);
    f32 still = 1.0F, cam[6];
    if (!baked && f) {   // no bake for the working spec (its camera moved): the live model alone, with the working camera
        memset(&bt, 0, sizeof bt);
        bt.w = bt.h = 1, bt.body[2] = bt.body[3] = 1.0F;
        if (!camera(s, cam, bt.view, bt.proj)) f = NULL;
    }
    if (f) {
        // the bake is the hexagon's frame (the square holding it: cssview.c draw_panel_hex); the live model in the same
        // square with the bake's camera
        f32 hv[12], fr[3];
        for (int k = 0; k < 6; k++) hv[2 * k] = hex[k].x, hv[2 * k + 1] = hex[k].y;
        bake_frame_square(hv, 6, c.x, c.y, fr);
        static const f32 kAll[4] = { 0.0F, 0.0F, 1.0F, 1.0F };
        ImVec2 ic(c.x, c.y);
        f32 iw = fr[2], ih = fr[2], fw = fr[2], fh = fr[2], x0 = fr[0], y0 = fr[1];
        if (S.q.phase >= BSEQ_PLAY && have_lens) {
            f32 sc = ImGui::GetIO().DisplayFramebufferScale.x;
            u32 tw2 = (u32)(w * sc), th2 = (u32)(H * sc);
            static u32 pw, ph;
            if (!S.pt || pw != tw2 || ph != th2) mesh_target_destroy(S.pt), S.pt = mesh_target_create(tw2, th2), pw = tw2, ph = th2;
            mesh_target_begin(S.pt, 0.0F, 0.0F, 0.0F);
            mesh_target_clear(S.pt, 0.0F, 0.0F, 0.0F, 0.0F);
            f32 proj[16];
            memcpy(proj, bt.proj, sizeof proj);
            proj[0] = proj[5] / (fw / fh);
            s32 vx = (s32)((x0 - p.x) * sc), vy = (s32)((p.y + H - (y0 + fh)) * sc), vw = (s32)(fw * sc), vh = (s32)(fh * sc);
            mesh_viewport(vx, vy, vw, vh, true);
            models_seq_draw(S.env.models, S.game, f->kind, S.costume, false, s, &S.q, bt.view, proj, (f32)(S.last_ms * 0.06), s->fx ? MODELS_FX_SLOT_STUDIO_CELL : -1);
            mesh_target_end(S.pt);
            dl->AddImage(tex_id(mesh_target_native(S.pt)), p, ImVec2(p.x + w, p.y + H), ImVec2(0, 1), ImVec2(1, 0));
            still = 1.0F - fminf(fmaxf((S.q.live + 1.0F) / 60.0F / HO_FADE, 0.0F), 1.0F);
        }
        if (still > 0.0F && baked) tex_poly(dl, bt.tex, clip, 6, ic, iw, ih, kAll, still);
        dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + fw, y0 + fh), IM_COL32(255, 255, 255, 40));
        if (!baked) dl->AddText(ImVec2(p.x + 8, p.y + 6), IM_COL32(230, 180, 90, 255), "no bake for this camera and still yet: re-bake");
    }
    dl->AddPolyline(hex, 6, IM_COL32(230, 70, 70, 255), ImDrawFlags_Closed, 3.0F);
    if (S.pressed || (S.fixed_t >= 0.0F && S.fixed_press >= 0.0F && S.fixed_t >= S.fixed_press)) {
        f32 bw = 0.84F * r;
        dl->AddRectFilled(ImVec2(c.x - bw, c.y + 0.05F * r), ImVec2(c.x + bw, c.y + 0.22F * r), IM_COL32(220, 60, 60, 220));
        ImVec2 ts = ImGui::CalcTextSize("READY");
        dl->AddText(ImVec2(c.x - ts.x * 0.5F, c.y + 0.135F * r - ts.y * 0.5F), IM_COL32_WHITE, "READY");
    }
    if (f) {
        ImVec2 ts = ImGui::CalcTextSize(f->label);
        dl->AddText(ImVec2(c.x - ts.x * 0.5F, c.y + 0.36F * r), IM_COL32(235, 235, 240, 255), f->label);
    }
}

bool dragf(const char *label, f32 *v, f32 speed, f32 lo, f32 hi, const char *fmt)
{
    ImGui::SetNextItemWidth(150);
    bool ch = ImGui::DragFloat(label, v, speed, lo, hi, fmt);
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    return ch;
}

// Whether the last item (a picture in a scrolling column) has the wheel: only once it is clicked, until the mouse leaves it. The wheel
// is then its alone; otherwise the column scrolls and the picture isn't touched.
bool item_wheel()
{
    static ImGuiID with;
    const ImGuiID id = ImGui::GetItemID();
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (ImGui::IsItemActivated()) with = id;
    else if (with == id && !hov && !act) with = 0;
    if (with != id) return false;
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);   // (the column behind doesn't scroll)
    return true;
}

// The player's box in the wings as the select screen draws it (cssview.c draw_panel_hex, FRONTEND §3.13 "The wings' standing fighters"):
// the frame square (grey), a box under the feet, the still placed by the player's frame (bakeport.h bake_player_frame), the live
// model over it in the draw area (CSS_LIVE_MARGIN frames round the square) cut to the fighter's limits. Edits (live: no re-bake):
// a drag on the fighter or its feet handle moves it (player_offset), the wheel (item_wheel) zooms about the feet (player_zoom); the limit lines
// (draw_top, draw_left, draw_right; at the canvas's edges, faint, while unset) are dragged to set them.
void player_preview(f32 w, const BakeSpec *s, bool have_lens)
{
    const PFighter *f = cur_fighter();
    if (!f) return;
    ImGui::SeparatorText("the player's box (live: no re-bake)");
    ImGui::TextDisabled("drag: move   click, then wheel: zoom");
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const f32 H = w * 0.95F, F = 0.5F * w, fl = p.x + 0.25F * w, ft = p.y + 0.24F * H;
    const ImVec2 p1(p.x + w, p.y + H);
    ImGui::InvisibleButton("##playerbox", ImVec2(w, H));
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive(), wheel = item_wheel();
    dl->AddRectFilled(p, p1, IM_COL32(20, 22, 32, 255), 6.0F);
    if (wheel) dl->AddRect(p, p1, IM_COL32(255, 210, 90, 230), 6.0F, 0, 2.0F);
    const f32 feet = ft + BAKE_PLAYER_FEET * F;
    dl->AddRect(ImVec2(fl, ft), ImVec2(fl + F, ft + F), IM_COL32(255, 255, 255, 40));
    dl->AddRectFilled(ImVec2(fl + 0.05F * F, feet - 0.56F * F), ImVec2(fl + 0.95F * F, feet + 0.02F * F), IM_COL32(36, 34, 42, 235));
    dl->AddRect(ImVec2(fl + 0.05F * F, feet - 0.56F * F), ImVec2(fl + 0.95F * F, feet + 0.02F * F), IM_COL32(230, 70, 70, 255), 0.0F, 0, 2.0F);
    // the limits on the canvas (unset: its edges)
    const f32 ytop = s->has_limit[BAKE_LIMIT_TOP] ? ft - s->limit[BAKE_LIMIT_TOP] * F : p.y + 2.0F;
    const f32 xl = s->has_limit[BAKE_LIMIT_LEFT] ? fl - s->limit[BAKE_LIMIT_LEFT] * F : p.x + 2.0F;
    const f32 xr = s->has_limit[BAKE_LIMIT_RIGHT] ? fl + F + s->limit[BAKE_LIMIT_RIGHT] * F : p1.x - 2.0F;
    BakedTex bt;
    const bool baked = bakedart_get(S.game, f->kind, S.costume, f->id, false, &bt);
    f32 pf[3] = { 0.0F, 0.0F, 1.0F };
    if (baked) bake_player_frame(bt.bake_body, s->has_head ? s->head : bt.head_method != BAKE_HEAD_NONE ? bt.bake_head : NULL, bt.bake_feet_x, s, pf);
    const f32 sx0 = fl + F * pf[0], sy0 = ft + F * pf[1], sd = F * pf[2];
    // the clip (the select screen's: the still to the box's bottom, the live model to the frame's)
    const f32 cx0 = fmaxf(xl, p.x), cx1 = fminf(xr, p1.x), cy0 = fmaxf(ytop, p.y);
    f32 still = 1.0F;
    if (baked && S.q.phase >= BSEQ_PLAY && have_lens) {
        const f32 sc = ImGui::GetIO().DisplayFramebufferScale.x;
        const u32 tw = (u32)(w * sc), th = (u32)(H * sc);
        static u32 pw, ph;
        if (!S.bt_ || pw != tw || ph != th) mesh_target_destroy(S.bt_), S.bt_ = mesh_target_create(tw, th), pw = tw, ph = th;
        mesh_target_begin(S.bt_, 0.0F, 0.0F, 0.0F);
        mesh_target_clear(S.bt_, 0.0F, 0.0F, 0.0F, 0.0F);
        f32 proj[16];
        memcpy(proj, bt.proj, sizeof proj);
        const f32 m = CSS_LIVE_MARGIN * F / fmaxf(sd, 1.0F), k = 1.0F / (1.0F + 2.0F * m);   // (models.c seq_scene's draw area)
        for (int j = 0; j < 4; j++) proj[j * 4 + 0] *= k, proj[j * 4 + 1] *= k;
        const f32 gx0 = sx0 - m * sd, gy1 = sy0 + sd + m * sd, gs = sd * (1.0F + 2.0F * m);
        mesh_viewport((s32)((gx0 - p.x) * sc), (s32)((p.y + H - gy1) * sc), (s32)(gs * sc), (s32)(gs * sc), false);
        const f32 cy1 = ft + F;
        mesh_scissor(true, (s32)((cx0 - p.x) * sc), (s32)((p.y + H - cy1) * sc), (s32)((cx1 - cx0) * sc), (s32)((cy1 - cy0) * sc));
        mesh_clear_depth();
        models_seq_draw(S.env.models, S.game, f->kind, S.costume, false, s, &S.q, bt.view, proj, (f32)(S.last_ms * 0.06), s->fx ? MODELS_FX_SLOT_STUDIO_CELL : -1);
        mesh_target_end(S.bt_);
        dl->AddImage(tex_id(mesh_target_native(S.bt_)), p, p1, ImVec2(0, 1), ImVec2(1, 0));
        still = 1.0F - fminf(fmaxf((S.q.live + 1.0F) / 60.0F / HO_FADE, 0.0F), 1.0F);
    }
    if (baked && still > 0.0F) {
        dl->PushClipRect(ImVec2(cx0, cy0), ImVec2(cx1, feet + 0.02F * F), true);
        dl->AddImage(tex_id(bt.tex), ImVec2(sx0, sy0), ImVec2(sx0 + sd, sy0 + sd), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(still * 255.0F)));
        dl->PopClipRect();
    }
    const ImU32 kSet = IM_COL32(90, 220, 255, 230), kUnset = IM_COL32(90, 220, 255, 70);
    dl->AddLine(ImVec2(p.x, ytop), ImVec2(p1.x, ytop), s->has_limit[BAKE_LIMIT_TOP] ? kSet : kUnset, 2.0F);
    dl->AddLine(ImVec2(xl, p.y), ImVec2(xl, p1.y), s->has_limit[BAKE_LIMIT_LEFT] ? kSet : kUnset, 2.0F);
    dl->AddLine(ImVec2(xr, p.y), ImVec2(xr, p1.y), s->has_limit[BAKE_LIMIT_RIGHT] ? kSet : kUnset, 2.0F);
    dl->AddLine(ImVec2(fl, feet), ImVec2(fl + F, feet), IM_COL32(255, 255, 255, 60));
    const ImVec2 hnd(fl + 0.5F * F, feet);   // the feet handle (the body's axis on the feet's line)
    dl->AddCircle(hnd, 7.0F, IM_COL32(255, 210, 90, 230), 0, 2.0F);
    if (!baked) dl->AddText(ImVec2(p.x + 8, p.y + 6), IM_COL32(230, 180, 90, 255), "no bake yet");
    // the mouse
    static int mode = 0;   // 0 none, 1 move, 2 top, 3 left, 4 right
    const ImGuiIO &io = ImGui::GetIO();
    if (ImGui::IsItemActivated()) {
        const ImVec2 mp = io.MousePos;
        mode = fabsf(mp.y - ytop) < 6.0F ? 2 : fabsf(mp.x - xl) < 6.0F ? 3 : fabsf(mp.x - xr) < 6.0F ? 4 : 1;
    }
    BakeSpecTable *t;
    if (act && (io.MouseDelta.x != 0.0F || io.MouseDelta.y != 0.0F) && (t = edit_table())) {
        const ImVec2 mp = io.MousePos;
        if (mode == 1) {
            if (!(t->set & BS_PLAYER_OFFSET)) t->s.player_off[0] = s->player_off[0], t->s.player_off[1] = s->player_off[1];
            t->s.player_off[0] += io.MouseDelta.x / F, t->s.player_off[1] += io.MouseDelta.y / F, t->set |= BS_PLAYER_OFFSET;
        } else if (mode == 2) {
            t->s.limit[BAKE_LIMIT_TOP] = fminf(fmaxf((ft - mp.y) / F, -1.0F), 4.0F), t->s.has_limit[BAKE_LIMIT_TOP] = true, t->set |= BS_DRAW_TOP;
        } else if (mode == 3) {
            t->s.limit[BAKE_LIMIT_LEFT] = fminf(fmaxf((fl - mp.x) / F, -1.0F), 4.0F), t->s.has_limit[BAKE_LIMIT_LEFT] = true, t->set |= BS_DRAW_LEFT;
        } else if (mode == 4) {
            t->s.limit[BAKE_LIMIT_RIGHT] = fminf(fmaxf((mp.x - fl - F) / F, -1.0F), 4.0F), t->s.has_limit[BAKE_LIMIT_RIGHT] = true, t->set |= BS_DRAW_RIGHT;
        }
    }
    if (ImGui::IsItemDeactivated()) commit(), mode = 0;
    if (wheel && hov && io.MouseWheel != 0.0F && (t = edit_table())) {
        if (!(t->set & BS_PLAYER_ZOOM)) t->s.player_zoom = s->player_zoom;
        t->s.player_zoom = fminf(fmaxf(t->s.player_zoom * powf(1.03F, io.MouseWheel), 0.2F), 5.0F), t->set |= BS_PLAYER_ZOOM;
        commit();
    }
    if (hov && !act) ImGui::SetTooltip(wheel ? "the wheel zooms the fighter until the mouse leaves the box\ndrag: move it   a blue line: set a limit"
                                         : "drag the fighter (or its feet handle) to move it, a blue line to set a limit\nclick, then the wheel zooms it (before that the wheel scrolls the column)");
    // the typed values
    f32 o[2] = { s->player_off[0], s->player_off[1] }, z = s->player_zoom;
    ImGui::SetNextItemWidth(150);
    if (ImGui::DragFloat2("offset##player", o, 0.002F, -1.0F, 1.0F, "%.3f") && (t = edit_table()))
        t->s.player_off[0] = o[0], t->s.player_off[1] = o[1], t->set |= BS_PLAYER_OFFSET;
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    ImGui::SameLine();
    if (dragf("zoom##player", &z, 0.005F, 0.2F, 5.0F, "%.3f") && (t = edit_table())) t->s.player_zoom = z, t->set |= BS_PLAYER_ZOOM;
    static const char *const kLim[3] = { "ceiling##lim", "left##lim", "right##lim" };
    static const u64 kBit[3] = { BS_DRAW_TOP, BS_DRAW_LEFT, BS_DRAW_RIGHT };
    for (int k = 0; k < 3; k++) {
        bool on = s->has_limit[k];
        if (k) ImGui::SameLine();
        if (ImGui::Checkbox(kLim[k], &on) && (t = edit_table())) {
            if (on) t->s.limit[k] = k == BAKE_LIMIT_TOP ? 0.2F : 0.5F, t->s.has_limit[k] = true, t->set |= kBit[k];
            else t->s.has_limit[k] = false, t->set &= ~kBit[k];
            commit();
        }
        if (on) {
            f32 v = s->limit[k];
            ImGui::SameLine();
            char id[24];
            snprintf(id, sizeof id, "##limv%d", k);
            ImGui::SetNextItemWidth(70);
            if (ImGui::DragFloat(id, &v, 0.005F, -1.0F, 4.0F, "%.2f") && (t = edit_table())) t->s.limit[k] = v, t->s.has_limit[k] = true, t->set |= kBit[k];
            if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        }
    }
    const BakeSpecTable *et = edit_table();
    ImGui::BeginDisabled(!et || !(et->set & (BS_PLAYER_ZOOM | BS_PLAYER_OFFSET | BS_DRAW_TOP | BS_DRAW_LEFT | BS_DRAW_RIGHT)));
    if (ImGui::Button("reset the player's box") && (t = edit_table())) t->set &= ~(u64)(BS_PLAYER_ZOOM | BS_PLAYER_OFFSET | BS_DRAW_TOP | BS_DRAW_LEFT | BS_DRAW_RIGHT), commit();
    ImGui::EndDisabled();
    ImGui::TextDisabled("limits in frames past the frame's edges (the grey square); offset in frames, y down; scale %.3f", (double)pf[2]);
}

// A global's crop_zoom and crop_offset ([global]: game -1; [<game>]) as sliders.
void global_crop(s32 game, const char *name)
{
    const BakeSpecTable *g = bake_specs_find(S.w, game, "", -1);
    f32 z = g && (g->set & BS_CROP_ZOOM) ? g->s.crop_zoom : 1.0F;
    f32 o[2] = { g && (g->set & BS_CROP_OFFSET) ? g->s.crop_off[0] : 0.0F, g && (g->set & BS_CROP_OFFSET) ? g->s.crop_off[1] : 0.0F };
    char l1[64], l2[64];
    snprintf(l1, sizeof l1, "%s zoom##gz%d", name, (int)game);
    snprintf(l2, sizeof l2, "%s offset x, y##go%d", name, (int)game);
    BakeSpecTable *t;
    ImGui::SetNextItemWidth(200);
    if (ImGui::SliderFloat(l1, &z, 0.3F, 2.5F, "%.3f") && (t = bake_specs_table(S.w, game, "", -1))) t->s.crop_zoom = z, t->set |= BS_CROP_ZOOM;
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    ImGui::SetNextItemWidth(200);
    if (ImGui::SliderFloat2(l2, o, -0.6F, 0.6F, "%.3f") && (t = bake_specs_table(S.w, game, "", -1)))
        t->s.crop_off[0] = o[0], t->s.crop_off[1] = o[1], t->set |= BS_CROP_OFFSET;
    if (ImGui::IsItemDeactivatedAfterEdit()) commit();
}

// The cell's crop (the fighter's or the costume's table: anchor, zoom, offset, the head mark) and the globals.
void crop_panel(const PFighter *f, const BakeSpec *s, const BakedTex *bt)
{
    ImGui::SeparatorText("the cell's crop (live: no re-bake)");
    ImGui::Checkbox("this costume only##crop", &S.scope_costume);
    ImGui::SameLine();
    ImGui::TextDisabled(S.scope_costume ? "(table c%d)" : "(every costume)", (int)S.costume);
    if (!S.scope_costume) {
        const BakeSpecTable *ct = bake_specs_find(S.w, S.game, f->id, S.costume);
        if (ct && (ct->set & (BS_ZOOM | BS_OFFSET | BS_ANCHOR | BS_HEAD)))
            ImGui::TextColored(ImVec4(1, 0.7F, 0.3F, 1), "costume %d's own table overrides some of the crop", (int)S.costume);
    }
    BakeSpecTable *t;
    int anchor = s->anchor;
    ImGui::TextUnformatted("anchor");
    ImGui::SameLine();
    bool ach = ImGui::RadioButton("head", &anchor, BAKE_ANCHOR_FACE);
    ImGui::SameLine();
    ach |= ImGui::RadioButton("body (the silhouette)", &anchor, BAKE_ANCHOR_BODY);
    if (ach && (t = edit_table())) t->s.anchor = (u8)anchor, t->set |= BS_ANCHOR, commit();
    {
        bool ol = s->sil_outline;   // a light line round the figure (a dark one on a dark cell: Mr. Game & Watch's default)
        if (ImGui::Checkbox("outline the silhouette", &ol) && (t = edit_table())) t->s.sil_outline = ol, t->set |= BS_SIL_OUTLINE, commit();
    }
    {
        bool fx = s->fx;   // the still's own effects in the bake and these views (off by default: they wash a portrait out)
        if (ImGui::Checkbox("effects (bake the still's own effects)", &fx) && (t = edit_table())) t->s.fx = fx, t->set |= BS_FX, commit();
    }
    {
        f32 z = s->zoom;
        if (dragf("zoom", &z, 0.005F, 0.1F, 10.0F, "%.3f") && (t = edit_table())) t->s.zoom = z, t->set |= BS_ZOOM;
        ImGui::SameLine();
        f32 o[2] = { s->off[0], s->off[1] };
        ImGui::SetNextItemWidth(130);
        if (ImGui::DragFloat2("offset", o, 0.002F, -2.0F, 2.0F, "%.3f") && (t = edit_table())) t->s.off[0] = o[0], t->s.off[1] = o[1], t->set |= BS_OFFSET;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
    }
    {   // the level layout's own framing (one or two games, the rows at 0 degrees), on top of the crop above (the tilted layout's)
        ImGui::TextUnformatted("the 0 deg layout's own framing (1-2 games; drag the 0 deg cell above):");
        f32 z = s->flat_zoom;
        if (dragf("zoom##flat", &z, 0.005F, 0.2F, 5.0F, "%.3f") && (t = edit_table())) t->s.flat_zoom = z, t->set |= BS_FLAT_ZOOM;
        ImGui::SameLine();
        f32 o[2] = { s->flat_off[0], s->flat_off[1] };
        ImGui::SetNextItemWidth(130);
        if (ImGui::DragFloat2("offset##flat", o, 0.002F, -2.0F, 2.0F, "%.3f") && (t = edit_table()))
            t->s.flat_off[0] = o[0], t->s.flat_off[1] = o[1], t->set |= BS_FLAT_OFFSET;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::SameLine();
        const BakeSpecTable *ft = bake_specs_find(S.w, S.game, f->id, S.scope_costume ? S.costume : -1);
        ImGui::BeginDisabled(!ft || !(ft->set & (BS_FLAT_ZOOM | BS_FLAT_OFFSET)));
        if (ImGui::Button("reset##flat") && (t = edit_table())) t->set &= ~(u64)(BS_FLAT_ZOOM | BS_FLAT_OFFSET), commit();
        ImGui::EndDisabled();
    }
    {   // the edge expansion (expand_on): the hexagon's edges pushed out, the figure past them, in the pop-out's place
        static const char *const kEdge[6] = { "top", "top right", "bottom right", "bottom", "bottom left", "top left" };
        bool any = false, done = false, on = s->expand_on;
        for (int r = 0; r < 6; r++) any |= s->expand[r] > 0.0F;
        if (ImGui::Checkbox("stretch the hexagon", &on) && (t = edit_table())) {
            t->s.expand_on = on, t->set |= BS_EXPAND_ON;
            if (on && !any) memset(t->s.expand, 0, sizeof t->s.expand), t->s.expand[0] = 0.3F, t->set |= BS_EXPAND;   // (a start: the top edge)
            commit();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the cell's edges pushed out to make room (big hair), in place of this fighter's pop-out; off: the pop-out again");
        if (s->expand_on) {
            ImGui::SameLine();
            ImGui::TextDisabled("(in place of the pop-out)");
            for (int r = 0; r < 6; r++) {
                ImGui::PushID(r);
                bool edge = s->expand[r] > 0.0F;
                f32 ea = s->expand[r];
                if (ImGui::Checkbox("##edge", &edge) && (t = edit_table())) {
                    if (!(t->set & BS_EXPAND)) memcpy(t->s.expand, s->expand, sizeof t->s.expand), t->set |= BS_EXPAND;
                    ea = t->s.expand[r] = edge ? 0.3F : 0.0F;
                    commit();
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!edge);
                ImGui::SetNextItemWidth(160);
                if (ImGui::SliderFloat(kEdge[r], &ea, 0.02F, 1.0F, edge ? "%.2f hex" : "-", ImGuiSliderFlags_AlwaysClamp) && edge && (t = edit_table())) {
                    if (!(t->set & BS_EXPAND)) memcpy(t->s.expand, s->expand, sizeof t->s.expand), t->set |= BS_EXPAND;
                    t->s.expand[r] = ea;
                }
                done |= ImGui::IsItemDeactivatedAfterEdit();
                ImGui::EndDisabled();
                ImGui::PopID();
            }
        }
        if (done) commit();
    }
    if (ImGui::Button("reset crop") && (t = edit_table())) t->set &= ~(u64)(BS_ZOOM | BS_OFFSET | BS_ANCHOR), commit();
    ImGui::SameLine();
    const BakeSpecTable *et = bake_specs_find(S.w, S.game, f->id, S.scope_costume ? S.costume : -1);
    ImGui::BeginDisabled(!et || !(et->set & BS_HEAD));
    if (ImGui::Button("clear the head mark") && (t = edit_table())) t->set &= ~(u64)BS_HEAD, t->s.has_head = false, commit();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(S.mouse == MOUSE_HEAD ? "marking... (T)" : "mark the head (T)")) S.mouse = S.mouse == MOUSE_HEAD ? MOUSE_CAMERA : MOUSE_HEAD;
    static const char *const kHow[3] = { "detected (the head's bones)", "detected (the rule)", "none found: the body" };
    ImGui::TextDisabled("head: %s   final x%.3f, + [%.3f, %.3f]", s->has_head ? "marked by hand" : bt ? kHow[bt->head_method < 3 ? bt->head_method : 2] : "-",
                        (double)(s->zoom * s->crop_zoom), (double)(s->off[0] + s->crop_off[0]), (double)(s->off[1] + s->crop_off[1]));
    if (s->nbody) {   // a group's other bodies (bakeport.h BakeGroup): where each stands beside the first
        const BakeGroup *g = bake_group_of_kind(S.game, f->kind);
        // two placements: the shared one (`bodies`: the player's box still, its sequences, the live model, and the grid cell unless it has
        // its own) and the grid cell's own (`cell_bodies`); the fields and the view's markers edit the one the mouse mode picks
        const bool cellm = cell_mode(s), own = (s->cell.set & BC_BODIES) != 0;
        const BakeSpec cs = bake_spec_cell(s);
        const BakeSpec *ps = cellm ? &cs : s;   // (the placement shown: the cell's spec has the cell's bodies)
        ImGui::SeparatorText(cellm ? "the grid cell's bodies (cell_bodies: x, y, z in its heights; size; yaw)" : "the bodies beside it (x, y, z in its heights; size; yaw)");
        ImGui::TextDisabled("placing:");
        ImGui::SameLine();
        if (ImGui::RadioButton("shared: box + live model (M)", !cellm)) S.mouse = MOUSE_BODY;
        ImGui::SameLine();
        if (ImGui::RadioButton("the grid cell only (K)", cellm)) S.mouse = MOUSE_CELLBODY;
        if (cellm) ImGui::TextColored(ImVec4(1.0F, 0.65F, 0.3F, 1.0F), own ? "the grid cell's own placement: the player's box and the live model keep the shared one"
                                                                          : "the grid cell follows the shared placement: the first move gives it its own (seeded from it)");
        else ImGui::TextColored(ImVec4(0.55F, 0.9F, 1.0F, 1.0F), own ? "the shared placement: the player's box and the live model (the grid cell has its own: K)"
                                                                     : "the shared placement: the player's box, the live model and the grid cell");
        bool done = false;
        if (S.body_sel < 1 || S.body_sel > s->nbody) S.body_sel = 1;
        for (int i = 0; g && i < s->nbody && i + 1 < g->n; i++) {
            ImGui::PushID(i);
            f32 b[BAKE_BODY_F];
            memcpy(b, ps->body[i], sizeof b);
            ImGui::RadioButton(g->kind[i + 1], &S.body_sel, i + 1);   // (the body the view's markers and the select pane's zones address)
            ImGui::SameLine();
            ImGui::SetNextItemWidth(260);
            f32 xyz[3] = { b[0], b[1], b[3] };   // (the place's order is x, y, size, z, yaw)
            bool ch = ImGui::DragFloat3("x y z", xyz, 0.005F, -6.0F, 6.0F, "%.3f");
            if (ch) b[0] = xyz[0], b[1] = xyz[1], b[3] = xyz[2];
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("x across (+: the viewer's right at yaw 0), y up, z towards the camera (-: behind), in the primary's heights; ctrl+click types a value");
            done |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::Indent(24.0F);   // (size and yaw on the next line: the pane is narrow)
            ImGui::SetNextItemWidth(90);
            bool c2 = ImGui::DragFloat("size", &b[2], 0.005F, 0.1F, 4.0F, "%.2f");
            done |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            bool c3 = ImGui::DragFloat("yaw", &b[4], 0.5F, -180.0F, 180.0F, "%.0f");
            done |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::Unindent(24.0F);
            if (ch || c2 || c3) {
                if (cellm) cell_body_put(&cs, i, b);
                else body_put(s, i, b);
            }
            ImGui::PopID();
        }
        if (done) commit();
        const BakeSpecTable *bt2 = bake_specs_find(S.w, S.game, f->id, S.scope_costume ? S.costume : -1);
        ImGui::BeginDisabled(!bt2 || !(bt2->set & BS_BODIES));
        if (ImGui::Button("reset the bodies") && (t = edit_table())) t->set &= ~(u64)BS_BODIES, commit();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("the shared placement back to the group's default row");
        ImGui::SameLine();
        ImGui::BeginDisabled(!bake_table_has_cell_bodies(bt2));
        if (ImGui::Button("reset the cell bodies") && (t = edit_table()) && bake_table_cell_bodies_reset(t)) commit();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("cell_bodies taken out: the grid cell back to the shared placement");
        ImGui::TextDisabled(cellm ? "the grid cell's bake is made again after each move (a few seconds; the select screen follows)"
                                  : "the portrait wants a re-bake after a move (the idle, select and live model follow at once)");
    }
    popout_panel(f, s);
    ImGui::SeparatorText("globals: how every fighter sits in its cell");
    global_crop(-1, "all games");
    global_crop(S.game, kManifestGameKeys[S.game]);
    if (ImGui::Button("reset globals")) {
        for (s32 g : { -1, S.game })
            if ((t = (BakeSpecTable *)bake_specs_find(S.w, g, "", -1))) t->set &= ~(u64)(BS_CROP_ZOOM | BS_CROP_OFFSET);
        commit();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("x each fighter's zoom, + its offset (y < 0: more above)");
}

void controls_panel(f32 w)
{
    const PFighter *f = cur_fighter();
    if (!f) return;
    const BakeSpec s = S.spec;
    const BakeSeqLens lens = S.lens;
    const bool have = S.have;
    // the cell, the hexagon
    ImGui::SeparatorText("the select screen");
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        const f32 R1 = 44.0F, R2 = R1 * CSS_LENS_MAG;
        const f32 pad = 0.55F * R2;   // (room above for a pop-out's head)
        ImGui::Dummy(ImVec2(w, 2.0F * R2 + 6.0F + pad));
        dl->AddRectFilled(p, ImVec2(p.x + w - 8.0F, p.y + 2.0F * R2 + 6.0F + pad), IM_COL32(18, 16, 24, 255), 6.0F);
        p.y += pad;
        BakedTex full;   // the whole bake the grid's cell is cropped from (the cell's own render when a cell_* key is set): any crop of it
        const bool baked = bakedart_full_cell(S.game, f->kind, S.costume, f->id, false, &full) == BAKEDART_READY;
        const BakeSpec ccs = bake_spec_cell(&s);   // (its spec: the crop keys are the still's, the bodies the cell's)
        BakedTex pc;   // a pop-out: the grid's own cell and its pop-out picture (composited from the working parameters)
        const bool popped = baked && bake_spec_has_popout(&s) && bakedart_cell(S.game, f->kind, S.costume, f->id, false, &pc) == BAKEDART_READY && pc.pop;
        // a layout's cell under the working crop, live (the grid's own cell follows a frame or two later): the crop with the layout's
        // framing (layout.toml) on top, and in the level layout the fighter's own (flat_zoom, flat_offset); the pop-out's picture
        // placed by the same crop in its window
        auto framed = [&](const PsLay &L, BakedTex *art, BakedTex *pop) {
            BakeSpec x = ccs;
            CssFrame fr;
            csslayout_frame(L.games, f->id, &fr);
            x.crop_zoom *= fr.zoom, x.crop_off[0] += fr.x, x.crop_off[1] += fr.y;
            if (L.tilt == 0.0F) x.crop_zoom *= x.flat_zoom, x.crop_off[0] += x.flat_off[0], x.crop_off[1] += x.flat_off[1];
            *art = full;
            crop_of(&full, &x, art->cell);
            if (!popped) return;
            *pop = pc;
            const f32 *W = pc.window, ww = fmaxf(W[2] - W[0], 1e-4F), wh = fmaxf(W[3] - W[1], 1e-4F);
            for (int k = 0; k < 4; k++) pop->cell[k] = (art->cell[k] - W[k & 1]) / (k & 1 ? wh : ww);
        };
        // the select screen's two defaults (csslattice.h css_tune_default_for, or layout.toml's tables): three games or more, the rows
        // tilted 10 degrees (all five games' layout), and one or two, the level rows' longer cells (this fighter's game alone)
        const u32 all = (1u << MGAME_COUNT) - 1u;
        const PsLay lt = ps_lay_for(all), lf = ps_lay_for(1u << S.game), lc = ps_lay_current();
        BakedTex at, pt, af, pf, ac, pcur;
        if (baked) framed(lt, &at, &pt), framed(lf, &af, &pf), framed(lc, &ac, &pcur);
        const ImVec2 c1(p.x + R1 + 12.0F, p.y + R2 + 3.0F), c2(c1.x + 2.0F * R1 + 8.0F, c1.y), c3(c2.x + R1 + R2 + 18.0F, c1.y);
        draw_cell(dl, c1, R1, baked ? &at : NULL, f->label, IM_COL32(170, 170, 180, 220), &s, lt, popped ? &pt : NULL);
        ImVec2 art_f(0.0F, 0.0F);
        draw_cell(dl, c2, R1, baked ? &af : NULL, f->label, IM_COL32(120, 200, 255, 230), &s, lf, popped ? &pf : NULL, &art_f);
        draw_cell(dl, c3, R2, baked ? &ac : NULL, f->label, IM_COL32(255, 255, 255, 230), &s, lc, popped ? &pcur : NULL);
        dl->AddText(ImVec2(c1.x - 16.0F, c1.y + R1 + 8.0F), IM_COL32(170, 170, 180, 220), "10 deg");
        dl->AddText(ImVec2(c2.x - 12.0F, c2.y + R1 + 8.0F), IM_COL32(120, 200, 255, 230), "0 deg");
        {   // the level layout's framing by the mouse, as the crop mode's: a drag moves the picture (flat_offset), the wheel zooms (flat_zoom)
            const ImVec2 cur = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(c2.x - R1, c2.y - R1));
            ImGui::InvisibleButton("##flatdrag", ImVec2(2.0F * R1, 2.0F * R1));
            const ImGuiIO &io = ImGui::GetIO();
            const bool wheel = item_wheel();
            if (wheel) dl->AddRect(ImVec2(c2.x - R1, c2.y - R1), ImVec2(c2.x + R1, c2.y + R1), IM_COL32(255, 210, 90, 230), 4.0F, 0, 2.0F);
            BakeSpecTable *t;
            if (ImGui::IsItemActive() && art_f.x > 1.0F && (io.MouseDelta.x != 0.0F || io.MouseDelta.y != 0.0F) && (t = edit_table())) {
                if (!(t->set & BS_FLAT_OFFSET)) t->s.flat_off[0] = s.flat_off[0], t->s.flat_off[1] = s.flat_off[1];
                t->s.flat_off[0] -= io.MouseDelta.x / art_f.x, t->s.flat_off[1] -= io.MouseDelta.y / art_f.y;   // (fractions of the crop)
                t->set |= BS_FLAT_OFFSET;
            }
            if (ImGui::IsItemDeactivated()) commit();
            if (wheel && ImGui::IsItemHovered() && io.MouseWheel != 0.0F && (t = edit_table())) {
                if (!(t->set & BS_FLAT_ZOOM)) t->s.flat_zoom = s.flat_zoom;
                t->s.flat_zoom = fminf(fmaxf(t->s.flat_zoom * powf(1.04F, io.MouseWheel), 0.2F), 5.0F), t->set |= BS_FLAT_ZOOM;
                commit();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("the level layout (one or two games): drag to move (flat_offset)\nclick, then the wheel zooms it until the mouse leaves (flat_zoom)");
            ImGui::SetCursorScreenPos(cur);
        }
        BakedTex bt = popped ? pc : full;
        if (baked && popped) {   // the pop-out's picture alone (what stands past the hexagon), its window at the lens's size
            const f32 px0 = c3.x + R2 + 14.0F, room = p.x + w - 16.0F - px0;
            const f32 ph = fminf(2.0F * R2, room * (f32)BAKEDART_CELL_H / (f32)BAKEDART_CELL_W), pw = ph * (f32)BAKEDART_CELL_W / (f32)BAKEDART_CELL_H;
            if (ph > 24.0F) {
                dl->AddRectFilled(ImVec2(px0, p.y + 3.0F), ImVec2(px0 + pw, p.y + 3.0F + ph), IM_COL32(40, 38, 46, 255));
                dl->AddImage(tex_id(bt.pop), ImVec2(px0, p.y + 3.0F), ImVec2(px0 + pw, p.y + 3.0F + ph));
                dl->AddRect(ImVec2(px0, p.y + 3.0F), ImVec2(px0 + pw, p.y + 3.0F + ph), IM_COL32(255, 80, 220, 160));
            }
        }
        ImGui::TextDisabled("three games or more (10 deg) | one or two (0 deg: drag; click, then wheel) | under the lens (x%.1f, the tab's layout)%s | %s%s",
                            (double)CSS_LENS_MAG, baked && bt.pop ? " | the pop-out alone" : "", baked ? bt.pose : "no bake for this spec",
                            bake_spec_has_cell(&s) ? " | the cell's own render (cell_*)" : "");
        {   // debug: whether the edge expansion is on, and by how much on which edges
            static const char *const kEdgeName[6] = { "top", "top right", "bottom right", "bottom", "bottom left", "top left" };
            char ln[160];
            int n = 0;
            for (int r = 0; r < 6 && bake_spec_expands(&s); r++)
                if (s.expand[r] > 0.0F) n += snprintf(ln + n, sizeof ln - (size_t)n, "%s%s %.2f", n ? ", " : "", kEdgeName[r], (double)s.expand[r]);
            if (baked && bt.pop) {
                char pl[200];
                int k = 0;
                pl[0] = 0;
                for (int i = 0; i < s.npop; i++) k += snprintf(pl + k, sizeof pl - (size_t)k, "%s%s", i ? ", " : "", s.pop[i]);
                ImGui::TextColored(ImVec4(1.0F, 0.45F, 0.9F, 1.0F), "pop-out ACTIVE: %s", pl);
            } else if (n) ImGui::TextColored(ImVec4(1.0F, 0.86F, 0.24F, 1.0F), "hexagon stretch ACTIVE: %s (hex heights; the cyan outline)", ln);
            else ImGui::TextDisabled(bake_spec_has_popout(&s) ? "pop-out: set, its picture not ready (or its bake has no bone layer: re-bake)" : "no pop-out: the plain hexagon art");
        }
        crop_panel(f, &s, baked ? &bt : NULL);
    }
    panel_preview(w - 8.0F, &s, have);
    player_preview(w - 8.0F, &s, have);
    if (ImGui::Button("hover again (R)")) replay();
    ImGui::SameLine();
    if (ImGui::Button(S.pressed ? "release (space)" : "press (space)")) S.pressed = !S.pressed;
    ImGui::SameLine();
    ImGui::Checkbox("loop", &S.loop);
    ImGui::SameLine();
    {
        BakeSpecTable *g = NULL;
        bool spin = s.spin;
        if (ImGui::Checkbox("spin (SSB64's, every fighter)", &spin) && (g = bake_specs_table(S.w, -1, "", -1))) g->s.spin = spin, g->set |= BS_SPIN, commit();
    }
    BakeSeqPose sp;
    bake_seq_pose(&S.q, &sp);
    static const char *const kTrack[BSEQ_TRACKS] = { "still", "idle", "select", "select idle" };
    ImGui::TextDisabled("%s: %s %.1f%s%s%s  turn %.0f", kBakeSeqPhaseNames[S.q.phase], sp.track[1] >= 0 ? kTrack[sp.track[1]] : "-", (double)sp.t[1],
                        sp.track[0] >= 0 ? " over " : "", sp.track[0] >= 0 ? kTrack[sp.track[0]] : "", sp.track[0] >= 0 ? " (blending)" : "", (double)sp.rot);
    // the sequence
    ImGui::SeparatorText("the sequence");
    ImGui::Checkbox("this costume only", &S.scope_costume);
    ImGui::SameLine();
    ImGui::TextDisabled(S.scope_costume ? "(table c%d)" : "(every costume)", (int)S.costume);
    if (S.game >= MGAME_MELEE && S.game <= MGAME_ULTIMATE) {   // one press: a whole win sequence (set_win)
        const s32 dw = bake_default_win(S.game, f->id);
        for (s32 n = 1; n <= 3; n++) {
            char lb[32];
            snprintf(lb, sizeof lb, n == dw ? "win %d (default)" : "win %d", (int)n);
            if (n > 1) ImGui::SameLine();
            if (ImGui::Button(lb)) set_win(n);
        }
        ImGui::SameLine();
        ImGui::TextDisabled(S.game == MGAME_MELEE ? "(the win's end, slowly pingponged)" : "(win_wait, the win, back)");
    }
    if (!S.scope_costume) {
        const BakeSpecTable *ct = bake_specs_find(S.w, S.game, f->id, S.costume);
        if (ct && (ct->set & kCurated)) ImGui::TextColored(ImVec4(1, 0.7F, 0.3F, 1), "costume %d's own table overrides some of these", (int)S.costume);
    }
    BakeSpecTable *t;
    ImGui::Text("still  %s@%g%s%s", bake_seq_motion(&s, S.game, BSEQ_STILL), (double)s.frame, s.face[0] ? "  face " : "", s.face[0] ? s.face : "");
    {
        f32 yaw = s.yaw;
        if (dragf("fighter yaw", &yaw, 0.5F, -180.0F, 180.0F, "%.1f deg") && (t = edit_table())) t->s.yaw = yaw, t->set |= BS_YAW;
    }
    bool play = s.still_play != 0.0F, to_end = s.still_play < 0.0F;
    if (ImGui::Checkbox("play the still's motion on", &play) && (t = edit_table())) t->s.still_play = play ? 30.0F : 0.0F, t->set |= BS_STILL_PLAY, commit();
    if (play) {
        ImGui::SameLine();
        if (ImGui::Checkbox("to its end", &to_end) && (t = edit_table())) t->s.still_play = to_end ? BAKE_STILL_PLAY_END : 30.0F, t->set |= BS_STILL_PLAY, commit();
        if (!to_end) {
            f32 sp2 = s.still_play;
            if (dragf("still_play", &sp2, 0.25F, 0.0F, 600.0F, "%.0f frames") && (t = edit_table())) t->s.still_play = sp2, t->set |= BS_STILL_PLAY;
        }
    }
    ImGui::Text("idle   %s  [%g, %g] %s%s", bake_seq_motion(&s, S.game, BSEQ_IDLE), (double)s.loop_from[0], (double)s.loop_to[0],
                kBakeLoopNames[s.loop_mode[0] % BAKE_LOOP_MODES], s.loop_mode[0] == BAKE_LOOP_WRAP && s.loop_seam[0] > 0.0F ? " (seam)" : "");
    ImGui::Text("select %s  [%g, %g]%s", bake_seq_motion(&s, S.game, BSEQ_SELECT), (double)s.select_from, (double)s.select_to,
                have && lens.len[BSEQ_SELECT] < 0.0F ? "  (this fighter has none: a press plays nothing)" : "");
    ImGui::Text("select idle %s%s", s.select_idle_link ? "(linked: the idle loop)" : s.select_idle[0] ? s.select_idle : "(none: back to idle)",
                have && s.select_idle[0] && lens.len[BSEQ_SELECT_IDLE] < 0.0F ? "  (this fighter has none: back to idle)" : "");
    {
        bool link = s.select_idle_link;
        if (ImGui::Checkbox("select idle = idle (linked)", &link)) set_link(s, link);
    }
    for (s32 k = 0; k < 2; k++) {   // the loops' parts, modes, seams and speeds (set in / out in the animations tab)
        BakeSpecTable *lt;
        if (k && s.select_idle_link) break;   // (linked: the idle's row is both)
        ImGui::PushID(k);
        f32 lr[2] = { s.loop_from[k], s.loop_to[k] };
        ImGui::SetNextItemWidth(150);
        if (ImGui::DragFloat2(k ? "select idle from, to" : "idle from, to", lr, 0.25F, -600.0F, 600.0F, "%.1f") && (lt = edit_table()))
            lt->s.loop_from[k] = lr[0], lt->s.loop_to[k] = lr[1], lt->set |= k ? BS_SELECT_IDLE_FRAMES : BS_IDLE_FRAMES;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::SameLine();
        int mode = s.loop_mode[k];
        ImGui::SetNextItemWidth(100);
        if (ImGui::Combo("##mode", &mode, "wrap\0pingpong\0hold\0") && (lt = edit_table()))
            lt->s.loop_mode[k] = (u8)mode, lt->set |= k ? BS_SELECT_IDLE_LOOP : BS_IDLE_LOOP, commit();
        if (mode == BAKE_LOOP_WRAP) {
            ImGui::SameLine();
            f32 seam = s.loop_seam[k];
            ImGui::SetNextItemWidth(90);
            if (ImGui::DragFloat("seam", &seam, 0.25F, 0.0F, 120.0F, "%.0f", ImGuiSliderFlags_AlwaysClamp) && (lt = edit_table()))
                lt->s.loop_seam[k] = seam, lt->set |= k ? BS_SELECT_IDLE_SEAM : BS_IDLE_SEAM;
            if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        }
        ImGui::SameLine();
        f32 spd = s.loop_speed[k];
        ImGui::SetNextItemWidth(80);
        if (ImGui::DragFloat("speed", &spd, 0.005F, 0.01F, 8.0F, "%.3fx", ImGuiSliderFlags_AlwaysClamp) && (lt = edit_table()))
            lt->s.loop_speed[k] = spd, lt->set |= k ? BS_SELECT_IDLE_SPEED : BS_IDLE_SPEED;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::PopID();
    }
    {
        f32 fr[2] = { s.select_from, s.select_to };
        ImGui::SetNextItemWidth(150);
        if (ImGui::DragFloat2("select from, to", fr, 0.25F, -600.0F, 600.0F, "%.1f") && (t = edit_table()))
            t->s.select_from = fr[0], t->s.select_to = fr[1], t->set |= BS_SELECT_FRAMES;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        f32 bl[3] = { s.blend[0], s.blend[1], s.blend[2] };
        ImGui::SetNextItemWidth(200);
        if (ImGui::DragFloat3("blends", bl, 0.25F, 0.0F, 120.0F, "%.0f") && (t = edit_table()))
            memcpy(t->s.blend, bl, sizeof bl), t->set |= BS_BLEND;
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::TextDisabled("frames: still>idle (and a release>idle), idle>select, select>select idle");
    }
    // the camera
    ImGui::SeparatorText("the camera (the bake's and the live panel's)");
    {
        f32 cam[6], view[16], proj[16];
        bool hc = camera(&s, cam, view, proj);
        f32 tg[3] = { cam[0], cam[1], cam[2] }, orb[3] = { cam[3], cam[4], cam[5] }, fov = s.fov;
        bool ch = false;
        ImGui::BeginDisabled(!hc);
        ImGui::SetNextItemWidth(220);
        ch |= ImGui::DragFloat3("target", tg, 0.05F, -1e4F, 1e4F, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::SetNextItemWidth(220);
        ch |= ImGui::DragFloat3("yaw pitch dist", orb, 0.1F, -1e4F, 1e4F, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::SetNextItemWidth(220);
        bool fch = ImGui::DragFloat("fov", &fov, 0.1F, 2.0F, 90.0F, "%.1f deg");
        if (ImGui::IsItemDeactivatedAfterEdit()) commit();
        ImGui::EndDisabled();
        if (hc && ch && (t = edit_table())) {
            f32 c2[6] = { tg[0], tg[1], tg[2], orb[0], orb[1], orb[2] > 1e-3F ? orb[2] : 1e-3F };
            memcpy(t->s.cam, c2, sizeof c2), t->s.has_cam = true, t->set |= BS_CAMERA;
        }
        if (fch && (t = edit_table())) t->s.fov = fov, t->set |= BS_FOV;
        if (ImGui::Button("automatic camera") && (t = edit_table())) t->set &= ~(u64)BS_CAMERA, t->s.has_cam = false, commit();
        ImGui::SameLine();
        ImGui::TextDisabled(s.has_cam ? "(set: re-bake to see it in the still)" : "(the bake frames the still's silhouette)");
    }
    // reset, bake
    ImGui::SeparatorText("the fighter");
    if (ImGui::Button(S.scope_costume ? "reset this costume's table" : "reset the fighter's table") && (t = edit_table())) {
        u64 keep = t->set & ~(u64)kCurated;   // (the crop and costume keys stay: they aren't this studio's)
        t->set = keep, t->s.has_cam = false, commit();
    }
    ImGui::SameLine();
    bool busy = S.bake_pid != NULL;
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("re-bake (this costume)")) rebake(false);
    ImGui::SameLine();
    if (ImGui::Button("all its costumes")) rebake(true);
    ImGui::EndDisabled();
    if (busy) ImGui::TextColored(ImVec4(1, 0.85F, 0.3F, 1), "baking %s...", f->label);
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
    ImGui::BeginDisabled(S.ucur + 1 >= (s32)S.undo.size());
    if (ImGui::Button("redo")) undo_go(S.ucur + 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty());
    if (ImGui::Button("revert")) *S.w = *S.saved, commit();
    ImGui::EndDisabled();
    ImGui::TextDisabled("%s%s", S.path, dirty() ? "  (unsaved)" : "");
    if (ImGui::CollapsingHeader("this fighter's tables as they would be saved")) {
        const PFighter *f = cur_fighter();
        for (s32 i = 0; f && i < S.w->n; i++) {
            const BakeSpecTable *t = &S.w->t[i];
            if (!t->set || (t->game >= 0 && (t->game != S.game || (t->id[0] && strcmp(t->id, f->id))))) continue;
            char buf[2048];
            bake_spec_table_text(t, buf, sizeof buf);
            ImGui::TextUnformatted(buf);
        }
    }
}

// --- the select screen tab ------------------------------------------------------------------------------------------

// The studio's own select-screen session on the app's content: the select screen tab draws it, and the models resolve
// costumes against it (posestudio_models_session: a mod fighter's files, a pack's costume).
// The select screen tab's content: its own (a set of games, a layout) once one is asked for, else the app's.
const SessionContent *css_content() { return S.own ? S.own : S.env.content; }

void ensure_session()
{
    const SessionContent *c = css_content();
    if (S.cfs || !c) return;
    S.cfs = (FSession *)calloc(1, sizeof(FSession));
    css_open(&S.cfs->st.menus, c);
    S.cfs->st.phase = SESSION_CSS;
    S.cfs->content = c;
}

// The content cell of a game's fighter (-1 none).
// form (optional): the cell's zone that picks it, -1 for a cell of its own (a group's cell, fsession.h session_cell_forms: Mythra's is
// Pyra's, Ivysaur's and Charizard's the Pokemon Trainer's or Squirtle's).
s32 fighter_cell(s32 game, s32 kind, s32 *form = NULL)
{
    const SessionContent *c = css_content();
    for (s32 i = 0; c && i < c->ncells && i < SESSION_MAX_CELLS; i++) {
        s16 fe[SESSION_CELL_FORMS];
        const s32 n = session_cell_forms(c, i, game, fe);
        for (s32 k = 0; k < n; k++)
            if (c->roster[fe[k]].kind == kind) {
                if (form) *form = k;
                return i;
            }
    }
    if (form) *form = -1;
    for (s32 i = 0; c && i < c->ncells && i < SESSION_MAX_CELLS; i++) {
        const s32 e = c->cells[i].entry[game];
        if (e >= 0 && e < c->nroster && c->roster[e].kind == kind) return i;   // (a mod fighter's kind: SESSION_MOD_KIND0 + n)
    }
    return -1;
}

// The select screen as the app draws it (cssview_frame on the full roster) with the working parameters: P1 on the
// fighter being edited (under its lens, its costume in the hexagon); a click on a cell edits that fighter.
// The tab's games and layout: its content built again (the session made again on it); false (the old kept) when none is open.
void css_rebuild(u32 games, u32 layout)
{
    if (!S.env.content_for) return;
    SessionContent *nc = (SessionContent *)malloc(sizeof *nc);
    if (!nc || !S.env.content_for(S.env.user, games, layout, nc)) {
        free(nc);
        return;
    }
    free(S.cfs), S.cfs = NULL;
    free(S.own), S.own = nc;
    S.css_games = games, S.css_layout = layout;
}

// The tab's "loaded games" checkboxes and layout (a debug view of every layout with any set of games: the app's own content is untouched).
void css_controls()
{
    if (!S.env.content_for) return;
    static const char *const kGames[MGAME_COUNT] = { "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };
    static const char *const kLayouts[4] = { "hex", "poster (one game)", "train", "profile" };
    static const u32 kLayoutFlags[4] = { 0, SESSION_CONTENT_CSS_POSTER, SESSION_CONTENT_CSS_TRAIN, SESSION_CONTENT_CSS_PROFILE };
    const SessionContent *c = css_content();
    u32 games = S.css_games ? S.css_games : (c ? c->games : 0), layout = S.css_layout;
    if (!S.own && c) layout = c->css.poster ? SESSION_CONTENT_CSS_POSTER : c->css.profile ? SESSION_CONTENT_CSS_PROFILE : c->css.train ? SESSION_CONTENT_CSS_TRAIN : 0;
    bool changed = false;
    for (u32 g = 0; g < MGAME_COUNT; g++) {
        bool on = (games >> g) & 1u;
        if (g) ImGui::SameLine();
        if (ImGui::Checkbox(kGames[g], &on)) {
            const u32 m = on ? games | 1u << g : games & ~(1u << g);
            if (m) games = m, changed = true;   // (at least one)
        }
    }
    ImGui::SameLine();
    s32 at = 0;
    for (s32 i = 0; i < 4; i++)
        if (kLayoutFlags[i] == layout) at = i;
    ImGui::SetNextItemWidth(160);
    if (ImGui::Combo("layout", &at, kLayouts, 4)) layout = kLayoutFlags[at], changed = true;
    if (changed) css_rebuild(games, layout);
    if (c && layout == SESSION_CONTENT_CSS_POSTER && !c->css.poster) {
        ImGui::SameLine();
        ImGui::TextDisabled("(the poster needs one game's fighters)");
    }
}

// --- the layout lab ------------------------------------------------------------------------------------------------------

// The lab's select screen under the controllers: css_step at 60 Hz with this machine's pads (PoseStudioEnv.pads), as a room's; a
// lock-in that ends it (START with everyone ready) opens it again.
void lab_step(const SessionContent *c)
{
    const f64 now = (f64)SDL_GetTicksNS() * 1e-9;
    S.lab_acc += S.lab_last > 0.0 ? now - S.lab_last : 0.0;
    S.lab_last = now;
    if (S.lab_acc > 0.25) S.lab_acc = 0.25;
    while (S.lab_acc >= 1.0 / 60.0) {
        S.lab_acc -= 1.0 / 60.0;
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (S.lab_pads && S.env.pads) S.env.pads(S.env.user, in, SESSION_MAX_PLAYERS);
        S.cfs->dl.count = 0;
        css_step(&S.cfs->st.menus, c, in, &S.cfs->dl, ++S.lab_seed);
        if (S.cfs->st.menus.css_phase == CSS_START) css_open(&S.cfs->st.menus, c);   // (READY TO FIGHT shows; START opens it again)
    }
}

bool lab_slider(const char *label, f32 *v, f32 lo, f32 hi, const char *fmt, const char *help)
{
    const bool ch = ImGui::SliderFloat(label, v, lo, hi, fmt);
    if (help && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
    return ch;
}

// The portraits' framing in this layout (csslayout.h CssFrame: presentation only, composite-time): every fighter's, then one
// fighter's on top. Zoom below 1 shows more of the fighter; y above 0 moves the crop down, the upper body coming up into the cell.
void lab_framing(const SessionContent *c, u32 games, const char *name)
{
    ImGui::Text("framing in [%s] (the portraits' crops, not the poses)", name[0] ? name : "-");
    if (!games || !c) return;
    CssFrame a;
    csslayout_frame_get(games, NULL, &a);
    bool ch = false;
    ch |= lab_slider("zoom (all)", &a.zoom, 0.4F, 1.6F, "%.3f", "every cell's crop zoom x this: below 1, more of each fighter");
    ch |= lab_slider("x (all)", &a.x, -0.5F, 0.5F, "%.3f", "every cell's crop moved across (fractions of the crop)");
    ch |= lab_slider("y (all)", &a.y, -0.5F, 0.5F, "%.3f", "every cell's crop moved down (fractions of the crop): above 0, the upper body comes up into the cell");
    if (ch) csslayout_frame_put(games, NULL, &a), snprintf(S.lab_status, sizeof S.lab_status, "[%s] framing edited (not saved)", name);
    // one fighter's own framing, composed with the above
    const Manifest *mf = c->manifest;
    const char *cur_id = NULL, *cur_label = "(pick a fighter)";
    if (S.lab_fighter >= 0 && S.lab_fighter < c->nroster && mf && c->roster[S.lab_fighter].fighter >= 0)
        cur_id = mf->f[c->roster[S.lab_fighter].fighter].id, cur_label = c->roster[S.lab_fighter].label;
    if (ImGui::BeginCombo("fighter", cur_label)) {
        for (s32 i = 0; i < c->nroster; i++) {
            const SessionFighter *f = &c->roster[i];
            if (!mf || f->fighter < 0 || !f->avail) continue;
            CssFrame ff;
            char lab[64];
            snprintf(lab, sizeof lab, "%s%s##%d", f->label, csslayout_frame_get(games, mf->f[f->fighter].id, &ff) ? "  *" : "", (int)i);
            if (ImGui::Selectable(lab, i == S.lab_fighter)) S.lab_fighter = i;
        }
        ImGui::EndCombo();
    }
    if (!cur_id) return;
    CssFrame f;
    csslayout_frame_get(games, cur_id, &f);
    ch = false;
    ch |= lab_slider("zoom##f", &f.zoom, 0.4F, 1.6F, "%.3f", "this fighter's crop zoom x this, on top of every fighter's");
    ch |= lab_slider("x##f", &f.x, -0.5F, 0.5F, "%.3f", "this fighter's crop moved across, on top of every fighter's");
    ch |= lab_slider("y##f", &f.y, -0.5F, 0.5F, "%.3f", "this fighter's crop moved down, on top of every fighter's");
    if (ch) csslayout_frame_put(games, cur_id, &f), snprintf(S.lab_status, sizeof S.lab_status, "[%s] %s's framing edited (not saved)", name, cur_label);
    ImGui::SameLine();
    if (ImGui::Button("clear##f")) {
        const CssFrame none = { 1.0F, 0.0F, 0.0F };
        csslayout_frame_put(games, cur_id, &none);
    }
}

// The players' fighters in the wings (csslayout.h CssWingHex; FRONTEND §3.13 "The wings' hexagon window"): standing out of their boxes
// or framed waist-up in a hexagon window, the window's size and how far its framing may zoom out from the portrait's crop, and the lab's
// fighter's own framing in it (on top of the figure rule: csslattice.h css_hex_framing). Presentation only, live.
void lab_wing_hex(const SessionContent *c, u32 games, const char *name)
{
    if (!games || !c) return;
    ImGui::Text("players' fighters in [%s]", name[0] ? name : "-");
    CssWingHex wh;
    csslayout_wing_hex(games, &wh);
    bool ch = false;
    int mode = wh.hex ? 1 : 0;
    if (ImGui::Combo("fighter framing", &mode, "standing out of the box\0hexagon window (waist up)\0")) wh.hex = mode == 1, ch = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("wing_frame: \"stand\" (the fighter standing out of its box) or \"hex\" (a hexagon window of the roster's shape and tilt, the fighter framed waist-up)");
    if (SDL_getenv("SM_CSS_WING_FRAME")) ImGui::TextDisabled("($SM_CSS_WING_FRAME overrides the mode)");
    ch |= lab_slider("window size", &wh.size, 0.4F, 1.3F, "%.3f",
                     "hex_size: the hexagon's height over the standing frame's side (fighter render); its lowest corner on the box's bottom, it rises out of the box over the roster (0.625: the standing fighter's height)");
    ch |= lab_slider("zoom-out", &wh.zoom, 0.5F, 2.0F, "%.3f",
                     "hex_zoom: every window's zoom-out x this, on top of the figure rule's (1: a tall fighter head to hips, a squat one whole); above 1, more of each fighter");
    if (ch) csslayout_wing_hex_put(games, &wh), snprintf(S.lab_status, sizeof S.lab_status, "[%s] players' fighters edited (not saved)", name);
    const Manifest *mf = c->manifest;
    if (S.lab_fighter < 0 || S.lab_fighter >= c->nroster || !mf || c->roster[S.lab_fighter].fighter < 0) {
        ImGui::TextDisabled("(pick a fighter in the framing above for its own window framing)");
        return;
    }
    const SessionFighter *sf = &c->roster[S.lab_fighter];
    const char *id = mf->f[sf->fighter].id;
    BakedTex bt;
    if (bakedart_get(sf->game, sf->kind, 0, id, false, &bt) && bt.cell[3] - bt.cell[1] > 1e-3F && bt.bake_body[3] - bt.bake_body[1] > 1e-3F) {   // the figure rule's numbers
        f32 src[4], z = 1.0F;
        css_hex_framing(bt.cell, bt.bake_body, 1.0F, css_wing_hex_aspect(&c->css), CSS_HEX_ZOOM_MAX, wh.zoom, 0.0F, 0.0F, src, &z);
        const f32 share = (bt.cell[3] - bt.cell[1]) / (bt.bake_body[3] - bt.bake_body[1]);
        ImGui::TextDisabled("%s: its crop %.2f of its height, the window %.2f x the crop (the rule's, this layout's zoom)", sf->label, (double)share, (double)z);
    }
    CssFrame f;
    csslayout_hex_frame_get(games, id, &f);
    ch = false;
    ch |= lab_slider("window zoom##h", &f.zoom, 0.5F, 2.0F, "%.3f", "hex_zoom (this fighter): its window's zoom-out x this, on top of the figure rule's (above 1: more of it)");
    ch |= lab_slider("window x##h", &f.x, -0.5F, 0.5F, "%.3f", "hex_x: its window moved across (fractions of the window)");
    ch |= lab_slider("window y##h", &f.y, -0.5F, 0.5F, "%.3f", "hex_y: its window moved down (fractions of the window): above 0, the fighter rises in it");
    if (ch) csslayout_hex_frame_put(games, id, &f), snprintf(S.lab_status, sizeof S.lab_status, "[%s] %s's window framing edited (not saved)", name, sf->label);
    ImGui::SameLine();
    if (ImGui::Button("clear##h")) {
        const CssFrame none = { 1.0F, 0.0F, 0.0F };
        csslayout_hex_frame_put(games, id, &none);
    }
}

// The team preview's places (csslayout.h [team.<game>], models.h "The team preview"): where a group's others stand in a player's
// 3D panel while the picked one poses in front (the Pokemon Trainer's Pokemon and the Trainer; Pyra and Mythra show alone), per game, live.
void lab_team(u32 games)
{
    static const char *const kLabel[CSS_TEAM_PLACES] = { "partner (Pyra's / Mythra's)", "Pokemon not picked (first)", "Pokemon not picked (second)",
                                                         "the Trainer" };
    static const bool kPoke[CSS_TEAM_PLACES] = { false, true, true, true };
    static const s32 kGames[2] = { MGAME_BRAWL, MGAME_ULTIMATE };
    for (s32 gi = 0; gi < 2; gi++) {
        const s32 g = kGames[gi];
        if (!(games >> g & 1u)) continue;
        ImGui::Text("team preview in %s (the panel's 3D view; units: a grown-up's height)", kManifestGameKeys[g]);
        f32 tp[MODELS_TEAM_PLACES][4];
        models_css_team_default(g, tp);
        const u32 set = csslayout_team_get(g, tp);
        for (s32 q = 0; q < CSS_TEAM_PLACES; q++) {
            if (q == MODELS_TEAM_PARTNER) continue;   // (Pyra and Mythra show alone since 2026-12-22: models.h "The team preview")
            if (g == MGAME_ULTIMATE && q == MODELS_TEAM_TRAINER) continue;   // (Ultimate's Trainer is no fighter kind: not drawn yet)
            ImGui::PushID(g * 16 + q);
            ImGui::TextDisabled("%s%s", kLabel[q], (set >> q & 1u) ? "  *" : "");
            f32 v[4] = { tp[q][0], tp[q][1], tp[q][2], tp[q][3] };
            bool ch = ImGui::SliderFloat3("x y z", v, -3.0F, 3.0F, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("x across (+: the viewer's right), y up, z towards the camera (-: behind), from the front fighter, in a grown-up's height (%s %s: %.1f model units)",
                                  kManifestGameKeys[g], kPoke[q] ? "Pokemon team" : "Pyra and Mythra", (double)models_css_team_unit(g, kPoke[q]));
            ch |= ImGui::SliderFloat("yaw", &v[3], -180.0F, 180.0F, "%.0f deg");
            if (ch) csslayout_team_put(g, q, v), snprintf(S.lab_status, sizeof S.lab_status, "[team.%s] %s edited (not saved)", kManifestGameKeys[g], kCssTeamPlaces[q]);
            if (set >> q & 1u) {
                ImGui::SameLine();
                if (ImGui::Button("default")) csslayout_team_put(g, q, NULL);
            }
            ImGui::PopID();
        }
    }
}

// The roster order (data/css/roster_order.txt; FRONTEND §3.13 "The order"), edited in the lab: the Roster graph (rostergraph.h, the
// cssmock panel's) and the franchises / fighters lists. Its edits are a local preview: the lab's select screen places by them through
// css_lattice_order_override (this mode has no session, so no peer to disagree with), every other build by the compiled-in file
// until a build reads the saved one. Save writes the file: its header kept, a line per franchise in the same format, so a saved
// edit's diff is the numbers or the order it changed.
struct RosterEdit {
    bool loaded, dirty, graph_open, focused;   // focused: the graph's window (its ctrl+Z undoes the order's edits)
    std::string path, header;         // the file, and its lines before the first franchise (the comments)
    std::vector<std::string> name;    // per franchise (stable indices; the lists and the graph point at them)
    std::vector<float> x, y;
    std::vector<int> nf;
    std::vector<std::vector<std::string>> ids;   // its fighters, first top-left
    std::vector<int> fr;              // the lines: franchises left to right (x high to low)
    std::vector<const char *> cname;  // name's c_str(), for the graph
    std::string text;                 // the override's text (css_lattice_order_override points at it)
    struct Snap { std::vector<float> x, y; std::vector<int> fr; std::vector<std::vector<std::string>> ids; };
    std::vector<Snap> undo;
    RosterGraph g;
    f64 last_rebuild;
    bool rebuild_due;
    char status[200];
};
RosterEdit R;

std::string roster_path()
{
    std::string p = csslayout_path() ? csslayout_path() : "";   // (data/css/layout.toml: the same folder)
    const size_t s = p.find_last_of('/');
    return (s == std::string::npos ? std::string("data/css") : p.substr(0, s)) + "/roster_order.txt";
}

// The file read into R from its text (css_order_parse, the lattice's own parser); false when it can't be read.
bool roster_load()
{
    R.path = roster_path();
    FILE *fp = fopen(R.path.c_str(), "rb");
    if (!fp) {
        snprintf(R.status, sizeof R.status, "could not read %s", R.path.c_str());
        return false;
    }
    std::string t;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, fp)) > 0) t.append(buf, n);
    fclose(fp);
    CssOrder *o = (CssOrder *)malloc(sizeof *o);
    if (!o) return false;
    css_order_parse(t.c_str(), o);
    R.header.clear();
    for (size_t p = 0; p < t.size();) {   // the header: the lines before the first franchise line
        size_t e = t.find('\n', p);
        e = e == std::string::npos ? t.size() : e + 1;
        const std::string line = t.substr(p, e - p);
        if (line[0] != '#' && line.find(':') != std::string::npos) break;
        R.header += line, p = e;
    }
    R.name.assign(o->nfr, ""), R.x.assign(o->nfr, 0.0F), R.y.assign(o->nfr, 0.0F), R.nf.assign(o->nfr, 0), R.ids.assign(o->nfr, {});
    R.fr.clear();
    for (s32 k = 0; k < o->nfr; k++) R.name[k] = o->name[k], R.x[k] = o->x[k], R.y[k] = o->y[k], R.fr.push_back(k);
    for (s32 i = 0; i < o->nid; i++) R.ids[o->id[i].fr].push_back(o->id[i].id);
    free(o);
    R.cname.clear();
    for (const std::string &s : R.name) R.cname.push_back(s.c_str());
    R.undo.clear();
    R.loaded = true, R.dirty = false;
    R.g.drag = -1;
    if (R.g.sel >= (int)R.name.size()) R.g.sel = -1;
    return true;
}

std::string roster_text()
{
    std::string s = R.header;
    char num[64];
    for (int k : R.fr) {
        snprintf(num, sizeof num, " (%.1f, %.1f):", (double)R.x[k], (double)R.y[k]);
        s += R.name[k] + num;
        for (const std::string &id : R.ids[k]) s += " " + id;
        s += "\n";
    }
    return s;
}

// The lines by x, high first (ties keep their places), as cssmock's order_sort_x.
void roster_sort_x()
{
    std::stable_sort(R.fr.begin(), R.fr.end(), [](int a, int b) { return R.x[a] > R.x[b]; });
}

// The lab's select screen placed again by the edited order (the override), at most every 0.1 s while a drag goes on.
void roster_apply(bool now)
{
    R.dirty = true, R.rebuild_due = true;
    R.text = roster_text();
    css_lattice_order_override(R.text.c_str());
    const f64 t = (f64)SDL_GetTicksNS() * 1e-9;
    if (!now && t - R.last_rebuild < 0.1) return;
    const SessionContent *c = css_content();
    css_rebuild(S.css_games ? S.css_games : (c ? c->games : 0), S.css_layout);
    R.last_rebuild = t, R.rebuild_due = false;
}

void roster_push()
{
    R.undo.push_back({ R.x, R.y, R.fr, R.ids });
    if (R.undo.size() > 64) R.undo.erase(R.undo.begin());
}

void roster_undo()
{
    if (R.undo.empty()) return;
    RosterEdit::Snap &s = R.undo.back();
    R.x = s.x, R.y = s.y, R.fr = s.fr, R.ids = s.ids;
    R.undo.pop_back();
    roster_apply(true);
    snprintf(R.status, sizeof R.status, "undone (%d more)", (int)R.undo.size());
}

// Back to the compiled-in order (the lab's view and the edit both): leaving the studio, or "revert".
void roster_drop_override() { css_lattice_order_override(NULL); }

// A move for screenshots ($SM_POSE_STUDIO_ROSTER "Name=x,y;Name=x,y"): as a drag would.
void roster_env_moves(const char *spec)
{
    if (!R.loaded && !roster_load()) return;
    std::string s = spec;
    bool any = false;
    for (size_t p = 0; p < s.size();) {
        size_t e = s.find(';', p);
        if (e == std::string::npos) e = s.size();
        const std::string one = s.substr(p, e - p);
        const size_t eq = one.find('=');
        float x, y;
        if (eq != std::string::npos && sscanf(one.c_str() + eq + 1, "%f,%f", &x, &y) == 2)
            for (size_t k = 0; k < R.name.size(); k++)
                if (R.name[k] == one.substr(0, eq)) {
                    if (!any) roster_push();
                    R.x[k] = x, R.y[k] = y, R.g.sel = (int)k, any = true;
                }
        p = e + 1;
    }
    if (any) roster_sort_x(), roster_apply(true), snprintf(R.status, sizeof R.status, "moved by $SM_POSE_STUDIO_ROSTER (not saved)");
}

// The graph's window (beside the lab's controls, over the select screen; drag it aside).
void roster_graph_window()
{
    if (!R.graph_open || !R.loaded) return;
    R.g.n = (int)R.name.size(), R.g.name = R.cname.data(), R.g.x = R.x.data(), R.g.y = R.y.data(), R.g.nf = R.nf.data();
    for (size_t k = 0; k < R.ids.size(); k++) R.nf[k] = (int)R.ids[k].size();
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(410.0F, io.DisplaySize.y * 0.52F), ImGuiCond_FirstUseEver);   // (the lower half: the roster stays in sight)
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.62F, io.DisplaySize.y * 0.46F), ImGuiCond_FirstUseEver);
    R.focused = false;
    if (!ImGui::Begin("Roster graph (data/css/roster_order.txt)", &R.graph_open, ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    const bool focused = R.focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    // (the undo before the drag's first move: one step a drag)
    const std::vector<float> x0 = R.x, y0 = R.y;
    const std::vector<int> fr0 = R.fr;
    const int bits = roster_graph_draw(&R.g, 0.0F, 0.0F);
    if (bits & ROSTER_GRAPH_BEGAN) R.undo.push_back({ x0, y0, fr0, R.ids });
    if (bits & ROSTER_GRAPH_MOVED) {
        roster_sort_x(), roster_apply(false);
        snprintf(R.status, sizeof R.status, "%s at (%.1f, %.1f) (not saved)", R.name[R.g.drag].c_str(), (double)R.x[R.g.drag], (double)R.y[R.g.drag]);
    }
    if ((bits & ROSTER_GRAPH_ENDED) && R.rebuild_due) roster_apply(true);
    if ((bits & ROSTER_GRAPH_ENDED) && !R.undo.empty() && R.undo.back().x == R.x && R.undo.back().y == R.y) R.undo.pop_back();   // (a click)
    if (focused && (io.KeyCtrl || io.KeySuper) && ImGui::IsKeyPressed(ImGuiKey_Z, false)) roster_undo();
    ImGui::End();
}

// The lab's roster section: save, reload, undo, the graph's toggle, the franchises (drag to reorder: they trade x) and the
// selected franchise's fighters (drag to reorder: the first is its blob's top-left).
void roster_section()
{
    if (!R.loaded && !roster_load()) {
        ImGui::TextDisabled("%s", R.status);
        return;
    }
    ImGui::Checkbox("the Roster graph", &R.graph_open);
    ImGui::SameLine();
    if (ImGui::Button("save##roster")) {
        const std::string t = roster_text();
        FILE *fp = fopen(R.path.c_str(), "wb");
        const bool ok = fp && fwrite(t.data(), 1, t.size(), fp) == t.size();
        if (fp && fclose(fp) != 0) fp = NULL;
        snprintf(R.status, sizeof R.status, ok && fp ? "saved %s: everyone places by it from the next build" : "COULD NOT SAVE %s", R.path.c_str());
        if (ok && fp) R.dirty = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("reload##roster")) {
        if (roster_load()) snprintf(R.status, sizeof R.status, "reloaded %s", R.path.c_str());
        roster_apply(true), R.dirty = false;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(R.undo.empty());
    if (ImGui::Button("undo##roster")) roster_undo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("the build's##roster")) {   // (the compiled-in order: this build's synced placement)
        roster_drop_override();
        R.rebuild_due = false;
        const SessionContent *c = css_content();
        css_rebuild(S.css_games ? S.css_games : (c ? c->games : 0), S.css_layout);
        snprintf(R.status, sizeof R.status, "showing the build's compiled-in order (the edit kept: drag or undo to see it again)");
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("A local preview: online play and every other screen place by the order this build compiled in. Save writes "
                       "the file; it takes effect for everyone at the next build.");
    ImGui::PopStyleColor();
    if (R.status[0]) ImGui::TextDisabled("%s", R.status);
    const f32 h = 200.0F, w = ImGui::GetContentRegionAvail().x * 0.5F - 4.0F;
    int &sel = R.g.sel;
    bool changed = false;
    ImGui::BeginChild("franchises", ImVec2(w, h), ImGuiChildFlags_Borders);
    for (int i = 0; i < (int)R.fr.size(); i++) {
        const int k = R.fr[i];
        char label[96];
        snprintf(label, sizeof label, "%2d %s %s###fr%d", i + 1, R.y[k] >= 50.0F ? "N" : "G", R.name[k].c_str(), k);
        if (ImGui::Selectable(label, sel == k)) sel = k;
        const int j = roster_list_drag_target(i, (int)R.fr.size());
        if (j >= 0) {   // k trades places with the franchise at j: and x, so the lines stay sorted by it
            roster_push();
            const int other = R.fr[j];
            std::swap(R.fr[i], R.fr[j]);
            std::swap(R.x[k], R.x[other]);
            changed = true;
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("fighters", ImVec2(w, h), ImGuiChildFlags_Borders);
    if (sel >= 0 && sel < (int)R.ids.size()) {
        ImGui::TextDisabled("%s (%.1f, %.1f)", R.name[sel].c_str(), (double)R.x[sel], (double)R.y[sel]);
        std::vector<std::string> &l = R.ids[sel];
        for (int i = 0; i < (int)l.size(); i++) {
            char label[96];
            snprintf(label, sizeof label, "%2d %s###f%d", i + 1, l[i].c_str(), i);
            ImGui::Selectable(label);
            const int j = roster_list_drag_target(i, (int)l.size());
            if (j >= 0) roster_push(), std::swap(l[i], l[j]), changed = true;
        }
    } else
        ImGui::TextDisabled("(pick a franchise)");
    ImGui::EndChild();
    if (sel >= 0 && sel < (int)R.y.size()) {   // the selected franchise's numbers, typed
        float xy[2] = { R.x[sel], R.y[sel] };
        ImGui::SetNextItemWidth(200);
        if (ImGui::InputFloat2("x, y##roster", xy, "%.1f", ImGuiInputTextFlags_EnterReturnsTrue)) {
            roster_push();
            R.x[sel] = xy[0] < 0 ? 0 : xy[0] > 100 ? 100 : xy[0], R.y[sel] = xy[1] < 0 ? 0 : xy[1] > 100 ? 100 : xy[1];
            roster_sort_x();
            changed = true;
        }
    }
    if (changed) roster_apply(true), snprintf(R.status, sizeof R.status, "edited (not saved)");
    if (R.rebuild_due && R.g.drag < 0) roster_apply(true);   // (a throttled drag's last move)
}

// The lab's controls: the games and the layout (the same as the select screen tab's), the tune for exactly those games (an
// override in data/css/layout.toml, or the defaults until one is made), the controllers, and the F3 panel's view and style.
void lab_controls()
{
    ImGui::TextUnformatted("games and layout");
    css_controls();
    const SessionContent *c = css_content();
    const u32 games = c && c->css.ok ? c->css.games : 0;
    char name[96];
    csslayout_name(games, name, sizeof name);
    CssTune t;
    const bool has = csslayout_get(games, &t);
    if (!has) css_tune_default_for(games, &t);   // (the set's defaults: the level rows' own with one or two games)
    ImGui::Separator();
    ImGui::Text("tune for [%s]: %s", name[0] ? name : "-", has ? "an override" : "the defaults");
    if (c && c->css.ok)
        ImGui::TextDisabled("cells %.2f UI units, %d slots, rows %s", (double)c->css.R, (int)c->css.nslot, c->css.tilt > 0.0F ? "tilted" : "level");
    bool ch = false;
    ch |= lab_slider("cell aspect", &t.aspect, 0.4F, 1.4F, "%.3f", "a cell's width over its height: lower, taller portraits (0.875)");
    ch |= lab_slider("largest cell", &t.r_max, 4.0F, 30.0F, "%.2f", "the biggest cell circumradius the fit may use, UI units (11.59: SSB64 + Melee + Brawl's)");
    ch |= lab_slider("players' row", &t.wing_h, 20.0F, 80.0F, "%.1f", "the players' boxes along the bottom: their row's height, UI units of 180 (51)");
    ch |= lab_slider("fighter render", &t.wing_view_h, 10.0F, 80.0F, "%.1f",
                     "the fighter in each player's box: its square frame's side, UI units of 180, the feet on the box's bottom (67): taller than the box, the fighter stands out of it");
    ch |= lab_slider("Mii boxes' slowing", &t.mii_slow, 0.1F, 1.0F, "%.2f",
                     "a cursor over its player's four Mii loadout boxes moves at this share of its speed (0.5; 1: no slowing), so they're easier to hit; synced, like the layout");
    ch |= lab_slider("bottom strip", &t.bottom_h, 0.0F, 30.0F, "%.1f", "a strip under the players' row, UI units of 180 (0: none): padding between the boxes and the screen's bottom edge");
    {
        bool lb = t.labels > 0.5F;
        if (ImGui::Checkbox("game names above the roster", &lb)) t.labels = lb ? 1.0F : 0.0F, ch = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the strip of game names over each game's band (several games): off, the roster starts at the top");
    }
    ch |= lab_slider("span left", &t.span0, 0.0F, 0.9F, "%.3f", "where the roster's area starts across the screen");
    ch |= lab_slider("span right", &t.span1, 0.1F, 1.0F, "%.3f", "where it ends");
    ch |= lab_slider("height share", &t.area_h, 0.2F, 1.0F, "%.3f", "the roster's share of the height above the players' row (fewer rows when lower)");
    bool ctr = t.center > 0.5F;
    if (ImGui::Checkbox("centre a narrower roster", &ctr)) t.center = ctr ? 1.0F : 0.0F, ch = true;
    {
        bool sp = t.spread > 0.5F;
        if (ImGui::Checkbox("level rows: spread to the margins", &sp)) t.spread = sp ? 1.0F : 0.0F, ch = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("level rows whose cells the height limits: keep the whole width and share the spare spaces out among the games' bands\n(empty spaces at the bands' bottoms) instead of centring a narrower roster; the cells keep their shape");
    }
    s32 tilt = t.tilt < 0.0F ? 0 : t.tilt < 5.0F ? 1 : 2;
    if (ImGui::Combo("rows", &tilt, "automatic\0level\0tilted 10\0")) t.tilt = tilt == 0 ? -1.0F : tilt == 1 ? 0.0F : 10.0F, ch = true;
    if (ch && games) {
        csslayout_put(games, &t);
        css_rebuild(S.css_games ? S.css_games : games, S.css_layout);
        snprintf(S.lab_status, sizeof S.lab_status, "[%s] edited (not saved)", name);
    }
    if (ImGui::Button("save layout.toml")) snprintf(S.lab_status, sizeof S.lab_status, csslayout_save() ? "saved %s" : "COULD NOT SAVE %s", csslayout_path());
    ImGui::SameLine();
    if (ImGui::Button("reload")) {
        csslayout_load(csslayout_path());
        css_rebuild(S.css_games ? S.css_games : games, S.css_layout);
        snprintf(S.lab_status, sizeof S.lab_status, "reloaded %s", csslayout_path());
    }
    ImGui::SameLine();
    if (has && ImGui::Button("remove override")) {
        csslayout_remove(games);
        css_rebuild(S.css_games ? S.css_games : games, S.css_layout);
        snprintf(S.lab_status, sizeof S.lab_status, "[%s] back to the defaults (not saved)", name);
    }
    if (S.lab_status[0]) ImGui::TextDisabled("%s", S.lab_status);
    ImGui::Separator();
    lab_framing(c, games, name);
    ImGui::Separator();
    lab_wing_hex(c, games, name);
    ImGui::Separator();
    lab_team(games);
    ImGui::Separator();
    ImGui::Checkbox("controllers drive it (join with A / START)", &S.lab_pads);
    if (ImGui::Button("reset the select screen")) {
        if (S.cfs && c) css_open(&S.cfs->st.menus, c);
    }
    ImGui::TextDisabled("keys: L back to the fighter, N names");
    ImGui::Separator();
    if (ImGui::CollapsingHeader("roster order (the franchises' x / y grid)", ImGuiTreeNodeFlags_DefaultOpen)) roster_section();
    ImGui::Separator();
    if (ImGui::CollapsingHeader("view and style (F3's CSS panel)")) cssview_imgui_body();
}

// The right column's split: the controls over the 3D view, dragged at the bar over the view, kept between runs (the cache
// folder's studio/pose_view_split.txt; the older pose_split.txt was the middle column's, when the view sat there).
#define SPLIT_VIEW 0.45F
#define SPLIT_MIN_H 150.0F   // neither half goes under this (points)

bool split_path(char *out, size_t n, bool make)
{
    char dir[512];
    if (!sm_cache_path(dir, sizeof dir, "studio")) return false;
    if (make) SDL_CreateDirectory(dir);
    snprintf(out, n, "%s/pose_view_split.txt", dir);
    return true;
}

void split_load(void)
{
    S.split = SPLIT_VIEW;
    char path[600];
    FILE *f = split_path(path, sizeof path, false) ? fopen(path, "rb") : NULL;
    f32 a = 0.0F;
    if (f && fscanf(f, "%f", &a) == 1 && a > 0.05F && a < 0.95F) S.split = a;
    if (f) fclose(f);
}

void split_save(void)
{
    char path[600];
    FILE *f = split_path(path, sizeof path, true) ? fopen(path, "wb") : NULL;
    if (!f) return;
    fprintf(f, "%.4f\n", (double)S.split);
    fclose(f);
}

// The 3D view's height in a column `H` high, whatever the window's size made of the split.
f32 split_height(f32 H)
{
    const f32 hi = H - SPLIT_MIN_H - 40.0F, h = H * S.split;
    return h > hi && hi > SPLIT_MIN_H ? hi : h < SPLIT_MIN_H ? SPLIT_MIN_H : h;
}

// The bar over the 3D view: drag it up (a taller view) or down, double-click it for the default.
void split_bar(f32 w, f32 H, f32 vh)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("split", ImVec2(w, 10.0F));
    const bool hot = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (hot || held) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    static f32 grab;   // the 3D view's height plus the mouse's when the drag began: past a limit the bar waits for the mouse
    const f32 my = ImGui::GetIO().MousePos.y;
    if (ImGui::IsItemActivated()) grab = vh + my;
    else if (held && H > 1.0F) {
        S.split = (grab - my) / H;
        S.split = split_height(H) / H;
    }
    if (hot && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) S.split = SPLIT_VIEW, split_save();
    else if (ImGui::IsItemDeactivated()) split_save();
    if (hot && !held) ImGui::SetTooltip("drag: resize   double-click: the default");
    const ImU32 col = ImGui::GetColorU32(held ? ImGuiCol_SeparatorActive : hot ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(p.x, p.y + 4.0F), ImVec2(p.x + w, p.y + 6.0F), col);
    dl->AddRectFilled(ImVec2(p.x + w * 0.5F - 24.0F, p.y + 2.0F), ImVec2(p.x + w * 0.5F + 24.0F, p.y + 8.0F), col, 3.0F);
}

void css_panel(f32 w, f32 h)
{
    const SessionContent *c = css_content();
    ImGui::BeginChild("css", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!c || !c->css.ok) {
        ImGui::TextDisabled("no select screen (the content has no lattice)");
        ImGui::EndChild();
        return;
    }
    ensure_session();
    MenuState *m = &S.cfs->st.menus;
    const PFighter *f = cur_fighter();
    s32 form = -1;
    const s32 cell = f ? fighter_cell(S.game, f->kind, &form) : -1;
    if (S.lab) lab_step(c);   // (the controllers drive it: joins, cursors, picks, the lens and the lock-ins animate as in a room)
    else {
        for (s32 p = 0; p < UI_MAX_PLAYERS; p++) m->active[p] = 0, m->ready[p] = 0;
        m->hover = 0, m->rnd_hover = 0;
        if (cell >= 0) {
            m->active[0] = 1;
            m->pick[0] = (s16)cell, m->game[0] = (u8)S.game, m->costume[0] = (s8)S.costume;
            css_cursor_to_cell(m, c, 0, cell);
            m->form[0] = 0;
            if (form >= 0) {   // a group's body: the cursor inside its zone of the cell, as a player picks it
                const UiRect z = css_cell_aim_form(m, c, 0, cell, form);
                m->form[0] = (u8)form, m->cursor_x[0] = z.x + 0.5F * z.w, m->cursor_y[0] = z.y + 0.5F * z.h;
            }
            if (S.css_lens) m->hover = 1;
        }
    }
    const ImVec2 p0 = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    const f32 sc = ImGui::GetIO().DisplayFramebufferScale.x > 0.0F ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0F;
    const u32 pw = (u32)(avail.x * sc), ph = (u32)(avail.y * sc);
    if (pw < 16 || ph < 16) {
        ImGui::EndChild();
        return;
    }
    if (!S.ct || S.ctw != pw || S.cth != ph) {
        mesh_target_destroy(S.ct), mesh_target_destroy(S.cmt);
        S.ct = mesh_target_create(pw, ph), S.cmt = mesh_target_create(pw, ph), S.ctw = pw, S.cth = ph;
    }
    if (!S.ct) {
        ImGui::EndChild();
        return;
    }
    mesh_target_begin(S.ct, 0.0F, 0.0F, 0.0F);
    const bool dl_layout = !cssview_frame(S.cfs, S.env.models, pw, ph) && (c->css.poster || c->css.profile);
    bool models = false;
    if (dl_layout) {
        // the poster and profile layouts are the session's own draw list (main.c render: ui_render_draw), stepped here without input. In a
        // target the 2D comes out the right way up and the model scenes (the mesh renderer's, through ui_render's hook) upside down, as
        // cssview's frame does: the list is split, the 2D shown straight and the scenes in a second target over it, flipped.
        static const PadFrame kNone[SESSION_MAX_PLAYERS] = {};
        if (!S.lab) css_step(&S.cfs->st.menus, c, kNone, &S.cfs->dl, 1u);   // (the lab's lab_step stepped it with the controllers)
        if (!S.dl2d) S.dl2d = (UiDrawList *)malloc(sizeof *S.dl2d), S.dlm = (UiDrawList *)malloc(sizeof *S.dlm);
        if (S.dl2d && S.dlm) {
            S.dl2d->count = S.dlm->count = 0;
            for (s32 i = 0; i < S.cfs->dl.count; i++) {
                UiDrawList *to = S.cfs->dl.cmd[i].kind == UI_CMD_MODEL ? S.dlm : S.dl2d;
                to->cmd[to->count++] = S.cfs->dl.cmd[i];
            }
            ui_render_draw(S.dl2d, pw, ph);
            models = S.dlm->count > 0;
        }
    }
    mesh_target_end(S.ct);
    if (models) {
        mesh_target_clear(S.cmt, 0.0F, 0.0F, 0.0F, 0.0F);   // (transparent: laid over the 2D)
        mesh_target_begin_load(S.cmt);
        ui_render_draw(S.dlm, pw, ph);
        mesh_target_end(S.cmt);
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    // (cssview's frame is drawn flipped into the target; a draw list the right way up, as the art studio shows its poster)
    dl->AddImage(tex_id(mesh_target_native(S.ct)), p0, ImVec2(p0.x + avail.x, p0.y + avail.y), ImVec2(0, dl_layout ? 0 : 1), ImVec2(1, dl_layout ? 1 : 0));
    if (models) dl->AddImage(tex_id(mesh_target_native(S.cmt)), p0, ImVec2(p0.x + avail.x, p0.y + avail.y), ImVec2(0, 1), ImVec2(1, 0));
    ImGui::SetCursorScreenPos(p0);
    ImGui::SetNextItemAllowOverlap();   // (the full-window toggle sits on it)
    ImGui::InvisibleButton("cssclick", avail);
    if (S.lab && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {   // the layout lab: the cell under the click is P1's pick (P1 joins), and the framing's fighter
        f32 x0, y0, x1, y1;
        ui_render_visible(pw, ph, &x0, &y0, &x1, &y1);
        const ImVec2 mp = ImGui::GetIO().MousePos;
        MenuState q = *m;
        q.cursor_x[0] = x0 + (mp.x - p0.x) / avail.x * (x1 - x0), q.cursor_y[0] = y0 + (mp.y - p0.y) / avail.y * (y1 - y0);
        const s32 hit = css_hover_cell(&q, c, 0);
        if (hit >= 0) {
            s32 g = session_cell_game(c, hit);
            for (s32 k = 0; g < 0 && k < MGAME_COUNT; k++)
                if (c->cells[hit].entry[k] >= 0) g = k;
            if (g >= 0) {
                m->active[0] = 1, m->ready[0] = 0;
                m->pick[0] = (s16)hit, m->game[0] = (u8)g;
                css_cursor_to_cell(m, c, 0, hit);
                S.lab_fighter = c->cells[hit].entry[g];
            }
        }
    }
    if (!S.lab && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {   // the cell under the click: that fighter (its game) in the studio
        f32 x0, y0, x1, y1;
        ui_render_visible(pw, ph, &x0, &y0, &x1, &y1);
        const ImVec2 mp = ImGui::GetIO().MousePos;
        MenuState q = *m;
        q.cursor_x[0] = x0 + (mp.x - p0.x) / avail.x * (x1 - x0), q.cursor_y[0] = y0 + (mp.y - p0.y) / avail.y * (y1 - y0);
        const s32 hit = css_hover_cell(&q, c, 0);
        if (hit >= 0) {
            s32 g = session_cell_game(c, hit);
            if (g < 0 || c->cells[hit].entry[g] < 0) g = c->cells[hit].entry[S.game] >= 0 ? S.game : -1;
            for (s32 k = 0; g < 0 && k < S.ngames; k++)
                if (c->cells[hit].entry[S.games[k]] >= 0) g = S.games[k];
            bool known = false;
            for (s32 k = 0; k < S.ngames; k++) known |= S.games[k] == g;
            if (known) {
                s32 kind = c->roster[c->cells[hit].entry[g]].kind;
                s16 fe[SESSION_CELL_FORMS];
                const s32 n = session_cell_forms(c, hit, g, fe);
                bool picked_body = false;
                if (n) {   // a group's cell: the body of the zone clicked
                    const UiRect z = css_cell_aim(m, c, 0, hit);
                    kind = c->roster[fe[css_form_zone(n, z.x + 0.5F * z.w, z.y + 0.5F * z.h, q.cursor_x[0], q.cursor_y[0]) % n]].kind;
                    // with the bodies' mouse mode on and this group's primary being edited, the zone picks the body to move (the fighter stays)
                    const PFighter *cf = cur_fighter();
                    const BakeGroup *bg = (S.mouse == MOUSE_BODY || S.mouse == MOUSE_CELLBODY) && cf && g == S.game ? bake_group_of_kind(g, cf->kind) : NULL;
                    for (s32 j = 1; bg && j < bg->n && !picked_body; j++)
                        if (bake_group_kind(bg, j) == kind) S.body_sel = j, picked_body = true;
                    if (bg && kind == cf->kind) picked_body = true;   // (the primary's own zone: nothing to place)
                }
                if (!picked_body && g != S.game) switch_game(g);
                for (s32 i = 0; !picked_body && i < (s32)S.fs.size(); i++)
                    if (S.fs[(size_t)i].kind == kind && i != S.cur) {
                        if (!shown(i)) S.filter[0] = 0;   // (the list shows what was clicked)
                        select_fighter(i, 0);
                    }
            }
        }
    }
    // full window and back (F): the pane's last item (the caption below is drawn, not laid out)
    ImGui::SetCursorScreenPos(ImVec2(p0.x + 6, p0.y + 6));
    if (ImGui::Button(S.css_full ? "back (F)" : "full window (F)")) S.css_full = !S.css_full, S.css_on = true;
    ImGui::SameLine();
    {
        bool nm = cssview_names();
        if (ImGui::Checkbox("names (N)", &nm)) cssview_set_names(nm);
    }
    if (!S.lab) {
        ImGui::SameLine();
        css_controls();
    }
    char cap[160];
    snprintf(cap, sizeof cap, "the select screen, the working parameters%s   click a cell: edit that fighter",
             cell >= 0 ? (S.css_lens ? "   P1 (lens): the fighter being edited" : "   P1: the fighter being edited") : "");
    const ImVec2 ts = ImGui::CalcTextSize(cap);
    dl->AddRectFilled(ImVec2(p0.x, p0.y + avail.y - ts.y - 6), ImVec2(p0.x + ts.x + 12, p0.y + avail.y), IM_COL32(0, 0, 0, 170));
    dl->AddText(ImVec2(p0.x + 6, p0.y + avail.y - ts.y - 3), IM_COL32(255, 255, 255, 200), cap);
    ImGui::EndChild();
}

// --- keys, args ------------------------------------------------------------------------------------------------------

void keys()
{
    ImGuiIO &io = ImGui::GetIO();
    bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false) && !(S.lab && R.focused)) undo_go(io.KeyShift ? S.ucur + 1 : S.ucur - 1);   // (the Roster graph: its own)
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) undo_go(S.ucur + 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) save();
    if (io.WantTextInput || ctrl) return;
    for (int d = -1; d <= 1; d += 2)   // the next fighter the list shows
        if (ImGui::IsKeyPressed(d > 0 ? ImGuiKey_DownArrow : ImGuiKey_UpArrow)) {
            s32 i = S.cur + d;
            while (i >= 0 && i < (s32)S.fs.size() && !shown(i)) i += d;
            select_fighter(i, 0);
        }
    const PFighter *f = cur_fighter();
    if (f && ImGui::IsKeyPressed(ImGuiKey_RightBracket)) S.costume = (S.costume + 1) % f->ncost, replay();
    if (f && ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) S.costume = (S.costume + f->ncost - 1) % f->ncost, replay();
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) S.pressed = !S.pressed;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false)) replay();
    if (ImGui::IsKeyPressed(ImGuiKey_C, false)) S.mouse = S.mouse == MOUSE_CROP ? MOUSE_CAMERA : MOUSE_CROP;
    if (ImGui::IsKeyPressed(ImGuiKey_T, false)) S.mouse = S.mouse == MOUSE_HEAD ? MOUSE_CAMERA : MOUSE_HEAD;
    if (ImGui::IsKeyPressed(ImGuiKey_B, false)) S.mouse = S.mouse == MOUSE_POP ? MOUSE_CAMERA : MOUSE_POP;
    if (ImGui::IsKeyPressed(ImGuiKey_M, false) && cur_fighter() && resolved().nbody) S.mouse = S.mouse == MOUSE_BODY ? MOUSE_CAMERA : MOUSE_BODY;
    if (ImGui::IsKeyPressed(ImGuiKey_K, false) && cur_fighter() && resolved().nbody) S.mouse = S.mouse == MOUSE_CELLBODY ? MOUSE_CAMERA : MOUSE_CELLBODY;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) S.mouse = MOUSE_CAMERA, S.css_full = false;
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) S.css_full = !S.css_full, S.css_on = true;
    if (ImGui::IsKeyPressed(ImGuiKey_N, false)) cssview_set_names(!cssview_names());
    if (ImGui::IsKeyPressed(ImGuiKey_G, false)) S.css_on = !S.css_on;
    if (ImGui::IsKeyPressed(ImGuiKey_L, false) && !ImGui::GetIO().WantTextInput) S.lab = !S.lab, S.css_on = true;
    if (ImGui::IsKeyPressed(ImGuiKey_P, false) && S.browse[0]) S.playing = !S.playing, S.view = VIEW_BROWSE;
    if (S.browse[0] && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) S.bframe = fminf(S.bframe + 1.0F, S.blen), S.playing = false, S.view = VIEW_BROWSE;
    if (S.browse[0] && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) S.bframe = fmaxf(S.bframe - 1.0F, 0.0F), S.playing = false, S.view = VIEW_BROWSE;
    if (S.browse[0] && !ImGui::GetIO().WantTextInput) {   // set in / out at the scrubber's frame (the range's track)
        if (ImGui::IsKeyPressed(ImGuiKey_I, false)) set_range(false, roundf(S.bframe * 2.0F) * 0.5F);
        if (ImGui::IsKeyPressed(ImGuiKey_O, false)) set_range(true, roundf(S.bframe * 2.0F) * 0.5F);
    }
}

void apply_args()
{
    if (!S.args_pending || S.fs.empty()) return;
    S.args_pending = false;
    if (S.arg_fighter[0]) {   // its id ("mario", "remix:wolf"), else a mod fighter's name after its pack ("wolf"), else its label
        s32 hit = -1;
        for (int pass = 0; pass < 3 && hit < 0; pass++)
            for (s32 i = 0; i < (s32)S.fs.size() && hit < 0; i++) {
                const PFighter &f = S.fs[(size_t)i];
                const char *colon = strchr(f.id, ':');
                if (pass == 0 ? !strcasecmp(f.id, S.arg_fighter) : pass == 1 ? colon && !strcasecmp(colon + 1, S.arg_fighter) : !strcasecmp(f.label, S.arg_fighter))
                    hit = i;
            }
        select_fighter(hit, S.args.costume);
    }
    if (S.arg_motion[0]) snprintf(S.browse, sizeof S.browse, "%s", S.arg_motion), S.bframe = S.args.frame, S.view = VIEW_BROWSE;
    if (S.cell_edits > 0 && cur_fighter()) {   // ($SM_POSE_STUDIO_CELL_BODIES: the cell's placement as a drag would set it, one step to undo)
        BakeSpec rs = resolved();
        const BakeSpec cs = bake_spec_cell(&rs);
        for (s32 i = 0; i < S.cell_edits; i++) cell_body_put(&cs, i, S.cell_edit[i]);
        commit();
    }
    S.cell_edits = 0;
    if (!strcmp(S.arg_view, "still")) S.view = VIEW_STILL;
    else if (!strcmp(S.arg_view, "sequence")) S.view = VIEW_SEQUENCE;
    else if (!strcmp(S.arg_view, "browse")) S.view = VIEW_BROWSE;
}

} // namespace

extern "C" void posestudio_open(const PoseStudioEnv *env, const PoseStudioArgs *args)
{
    if (!S.inited) {
        S.inited = true;
        S.w = (BakeSpecs *)calloc(1, sizeof(BakeSpecs));
        S.saved = (BakeSpecs *)calloc(1, sizeof(BakeSpecs));
        S.pushed = (BakeSpecs *)calloc(1, sizeof(BakeSpecs));
        S.cur = -1, S.ucur = -1, S.game = -1, S.speed = 1.0F, S.view = VIEW_SEQUENCE;
        S.css_on = true, S.css_lens = true, S.mouse = MOUSE_CAMERA;
        split_load();
        S.fixed_t = S.fixed_press = -1.0F;
    }
    S.env = *env;
    snprintf(S.path, sizeof S.path, "%s", env->path ? env->path : "data/css/portrait_bake.toml");
    S.saved_text.clear();
    FILE *f = fopen(S.path, "rb");
    if (f) {
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) S.saved_text.append(buf, n);
        fclose(f);
    }
    char err[256] = "";
    if (bake_specs_parse(S.w, S.saved_text.c_str(), err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "%s: %s (can't edit it until it parses)", S.path, err);
        memset(S.w, 0, sizeof *S.w);
        S.saved_text.clear();
    } else {
        snprintf(S.status, sizeof S.status, "%s: %d tables", S.path, (int)S.w->n);
    }
    *S.saved = *S.w;
    for (BakeSpecs *u : S.undo) free(u);
    S.undo.clear(), S.ucur = -1;
    undo_push();
    bakedart_init();
    bakedart_set_specs(S.w);
    *S.pushed = *S.w;
    bakedart_keep_layers(KEEP_LAYERS);   // (a crop edit crops the cells again from the decoded bakes)
    bakedart_set_budget_ms(20.0F);
    cssview_set_settle(true);
    models_want_skins(S.env.models);
    const char *ft = SDL_getenv("SM_POSE_STUDIO_T");
    if (ft) sscanf(ft, "%f,%f", &S.fixed_t, &S.fixed_press);
    const char *pane = SDL_getenv("SM_POSE_STUDIO_PANE");   // (screenshots: "animations" or "css", the mouse "crop" / "head", "full")
    if (pane) S.css_on = !strstr(pane, "animations");
    if (pane && strstr(pane, "crop")) S.mouse = MOUSE_CROP;
    if (pane && strstr(pane, "head")) S.mouse = MOUSE_HEAD;
    if (pane && strstr(pane, "bodies")) S.mouse = strstr(pane, "cellbodies") ? MOUSE_CELLBODY : MOUSE_BODY;   // (a group fighter's bodies picked
                                                                                                             // and moved; "cellbodies": the cell's)
    S.cell_edits = 0;   // (screenshots: the grid cell's bodies moved as a drag would, "x,y,size,z,yaw" a body, ";" between them)
    if (const char *cb = SDL_getenv("SM_POSE_STUDIO_CELL_BODIES"))
        for (const char *p = cb; p && *p && S.cell_edits < BAKE_BODIES - 1;) {
            f32 *v = S.cell_edit[S.cell_edits];
            if (sscanf(p, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]) != 5) break;
            S.cell_edits++;
            p = strchr(p, ';');
            if (p) p++;
        }
    if (pane && strstr(pane, "popout")) S.mouse = MOUSE_POP;
    S.hover_force[0] = S.hover_force[1] = -1.0F;
    const char *hf = SDL_getenv("SM_POSE_STUDIO_HOVER");   // (screenshots: the pop-out's hover at "u,v" in the 3D view)
    if (hf) sscanf(hf, "%f,%f", &S.hover_force[0], &S.hover_force[1]);
    if (pane && strstr(pane, "full")) S.css_full = true, S.css_on = true;   // ("css,full": the select screen over the window)
    S.lab_pads = true, S.lab_fighter = -1;   // (the layout lab's select screen follows the controllers unless turned off)
    if (pane && strstr(pane, "lab")) S.lab = true, S.css_on = true;   // ("lab": the layout lab)
    // (screenshots: the range's track "still" / "idle" / "select" / "select_idle", ",preview" its loop playing)
    const char *rng = SDL_getenv("SM_POSE_STUDIO_RANGE");
    if (rng) {
        S.rtrack = !strncmp(rng, "select_idle", 11) ? BSEQ_SELECT_IDLE : !strncmp(rng, "select", 6) ? BSEQ_SELECT : !strncmp(rng, "idle", 4) ? BSEQ_IDLE : BSEQ_STILL;
        S.lpreview = strstr(rng, "preview") != NULL;
    }
    S.open = true;
    build_games();
    S.csig = content_sig();
    {   // (screenshots: the select screen tab's loaded games, game keys joined by "+", and its layout: hex, poster, train, profile)
        const char *gs = SDL_getenv("SM_POSE_STUDIO_GAMES");
        u32 gm = 0, lf = 0;
        for (u32 g = 0; gs && g < MGAME_COUNT; g++)
            if (strstr(gs, kManifestGameKeys[g])) gm |= 1u << g;
        if (gm) css_rebuild(gm ? gm : (S.env.content ? S.env.content->games : 0), lf);
    }
    if (pane && strstr(pane, "graph")) R.graph_open = true, roster_load();   // ("lab,graph": the Roster graph open)
    if (const char *mv = SDL_getenv("SM_POSE_STUDIO_ROSTER")) roster_env_moves(mv);   // (screenshots: "Name=x,y;..." moved as a drag would)
    s32 g = S.ngames ? S.games[S.ngames - 1] : -1;
    for (s32 i = 0; args && args->game && i < S.ngames; i++)
        if (!strcmp(kManifestGameKeys[S.games[i]], args->game)) g = S.games[i];
    if (args) {
        S.args = *args;
        snprintf(S.arg_fighter, sizeof S.arg_fighter, "%s", args->fighter ? args->fighter : "");
        snprintf(S.arg_motion, sizeof S.arg_motion, "%s", args->motion ? args->motion : "");
        snprintf(S.arg_view, sizeof S.arg_view, "%s", args->view ? args->view : "");
        S.args.fighter = S.args.motion = S.args.view = NULL;
        S.args_pending = true;
    }
    if (g < 0) {
        snprintf(S.status, sizeof S.status, "no game is open");
        return;
    }
    S.game = -1;
    switch_game(g);
    apply_args();
}

extern "C" void posestudio_close(void)
{
    if (!S.open) return;
    S.open = false;
    roster_drop_override();   // (the lab's preview of an edited roster order: the app places by the compiled one again)
    bakedart_keep_layers(0);
    bakedart_set_budget_ms(0.0F);
    cssview_set_settle(false);
}

extern "C" bool posestudio_is_open(void) { return S.open; }

extern "C" const FSession *posestudio_models_session(void)
{
    if (!S.open) return NULL;
    ensure_session();
    return S.cfs;
}

// Before the frame begins (main.c render): the framing a frame asked for, fitted outside the frame.
extern "C" void posestudio_pre_frame(void)
{
    if (!S.open) return;
    if (S.pick_want) pick_capture();   // (the pop-out's bone layer: a read-back, so before the frame)
    if (!S.fit_want) return;
    const BakeSpec s = S.fit_spec;
    auto_camera(&s, true);
}

extern "C" bool posestudio_busy(void)
{
    if (!S.open) return false;
    if (S.args_pending || S.frame < 8 || S.bake_pid || bakedart_pending() > 0) return true;
    {   // the cell-bodies mode about to re-bake the cell (cell_rebake): wait for it
        const PFighter *cf = cur_fighter();
        BakeSpec rs = cf ? resolved() : BakeSpec{};
        if (cf && cell_mode(&rs) && bake_spec_has_cell(&rs)) {
            const BakeSpec cs = bake_spec_cell(&rs);
            if ((bake_spec_hash(&cs) ^ fkey()) != S.cell_asked && bakedart_full_cell(S.game, cf->kind, S.costume, cf->id, false, NULL) == BAKEDART_NONE) return true;
        }
    }
    if (S.css_on && models_portraits_pending(S.env.models) > 0) return true;
    const PFighter *f = cur_fighter();
    if (!f) return false;
    BakeSpec s = resolved();
    BakeSeqLens l;
    if (!S.mok || !S.aok || !models_seq_lengths(S.env.models, S.game, f->kind, S.costume, &s, &l)) return true;
    // the objects the shown motion makes (models_bake_props_ready: Zelda's Phantom, Piranha Plant's Mario) load on their own;
    // a screenshot waits for them as a bake does
    const bool still = S.view == VIEW_STILL, browse = S.view == VIEW_BROWSE && S.browse[0];
    if (still || browse) {
        ModelsBake *b = still ? pose_of(&s, s.motion[0] ? s.motion : "wait", s.frame, false) : pose_of(&s, S.browse, S.bframe, false);
        if (!b) return true;
        const bool ready = models_bake_props_ready(S.env.models, b);
        models_bake_end(b);
        if (!ready) return true;
    }
    return false;
}

extern "C" void posestudio_shutdown(void)
{
    if (!S.inited) return;
    if (S.bake_pid) SDL_WaitProcess(S.bake_pid, true, NULL), SDL_DestroyProcess(S.bake_pid), S.bake_pid = NULL;   // (our own child: let it finish its write)
    posestudio_close();
    mesh_target_destroy(S.vt), mesh_target_destroy(S.pt), mesh_target_destroy(S.bt_), mesh_target_destroy(S.ct), mesh_target_destroy(S.cmt);
    mesh_target_destroy(S.pick_t), S.pick_t = NULL, S.pick_ok = false;
    if (S.pick_ov) mesh_image_destroy(S.pick_ov), S.pick_ov = NULL;
    S.vt = S.pt = S.bt_ = S.ct = S.cmt = NULL;
    free(S.dl2d), free(S.dlm), S.dl2d = S.dlm = NULL;
    for (BakeSpecs *u : S.undo) free(u);
    S.undo.clear();
    free(S.w), free(S.saved), free(S.pushed), free(S.cfs), free(S.own);
    S.w = S.saved = S.pushed = NULL, S.cfs = NULL, S.own = NULL, S.css_games = S.css_layout = 0;
    S.inited = S.open = false;
}

extern "C" void posestudio_frame(void)
{
    if (!S.open) return;
    S.frame++;
    f64 now = (f64)SDL_GetTicksNS() * 1e-6;
    f32 dt = S.last_ms > 0.0 ? (f32)((now - S.last_ms) * 0.06) : 0.0F;
    S.last_ms = now;
    bakedart_frame();
    bake_poll();
    if (S.inited && S.game >= 0 && !S.fs.empty()) cell_rebake();
    if (content_sig() != S.csig) {   // the content changed (a game imported): the lists again
        S.csig = content_sig();
        char id[48] = "";
        if (cur_fighter()) snprintf(id, sizeof id, "%s", cur_fighter()->id);
        const s32 cos = S.costume;
        build_games();
        S.fs.clear();
        bool kept = false;
        for (s32 i = 0; i < S.ngames; i++) kept |= S.games[i] == S.game;
        if (kept || S.ngames) {
            S.game = kept ? S.game : S.games[S.ngames - 1];
            build_fighters();
            S.cur = -1;
            for (s32 i = 0; i < (s32)S.fs.size() && S.cur < 0; i++)
                if (!strcmp(S.fs[(size_t)i].id, id)) S.cur = i;
            select_fighter(S.cur >= 0 ? S.cur : 0, S.cur >= 0 ? cos : 0);
            S.mkey = 0, S.akey = 0;   // (a kind's number may have moved: its motions, its camera again)
        }
    }
    apply_args();
    if (S.lpreview && S.browse[0]) {   // the range's loop plays (the scrubber follows it)
        BakeSpec s0 = resolved(), ds = s0;
        range_loop(&s0, S.rtrack, &ds);
        S.lclock += dt * S.speed * ds.loop_speed[0], S.view = VIEW_BROWSE;
        BakeLoopFrame lf;
        bake_seq_loop_frame(&ds, BAKE_LOOP_IDLE, S.blen, S.lclock, &lf);
        S.bframe = lf.f, S.playing = false;
        if (S.lclock > 1e5F) S.lclock = 0.0F;
    } else if (S.playing && S.browse[0] && S.blen > 0.0F) {
        S.bframe += dt * S.speed;
        if (S.bframe > S.blen) S.bframe = fmodf(S.bframe, S.blen + 1.0F);
    }
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::SetNextWindowBgAlpha(1.0F);
    ImGui::Begin("Pose studio", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                          ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("POSE STUDIO");
    for (s32 i = 0; i < S.ngames; i++) {
        ImGui::SameLine();
        if (ImGui::RadioButton(kManifestGameKeys[S.games[i]], S.game == S.games[i])) switch_game(S.games[i]);
    }
    const PFighter *f = cur_fighter();
    if (f) {
        ImGui::SameLine();
        ImGui::TextDisabled("   %s (%s)", f->label, f->id);
        if (f->ncost > 1) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140);
            s32 c = S.costume;
            if (ImGui::SliderInt("costume ([ ])", &c, 0, f->ncost - 1)) S.costume = c, replay();
        }
    }
    ImGui::SameLine(io.DisplaySize.x - 70);
    if (ImGui::Button("close")) posestudio_close();
    ImGui::SameLine(io.DisplaySize.x - 230);
    if (ImGui::Button(S.lab ? "back to the fighter (L)" : "layout lab (L)")) S.lab = !S.lab, S.css_on = true;
    ImGui::TextColored(ImVec4(0.6F, 0.85F, 1, 1), "%s", S.status);
    if (S.game < 0 || S.fs.empty() || !S.w) {
        ImGui::End();
        return;
    }
    keys();
    S.spec = resolved();
    load_motions();   // (the animations tab may be hidden: the motions still load, screenshots wait for them)
    step_sequence(&S.spec, dt > 8.0F ? 8.0F : dt, &S.lens, &S.have);
    if (S.css_full) {   // the select screen over the whole window, at its full scale (F or Esc: back; the layout lab's too)
        ImGui::SetCursorPos(ImVec2(0.0F, 0.0F));
        css_panel(io.DisplaySize.x, io.DisplaySize.y);
        ImGui::End();
        push_specs();
        return;
    }
    if (S.lab) {   // the layout lab: its controls on the left, the select screen live on the rest
        f32 top = ImGui::GetCursorPosY(), H = io.DisplaySize.y - top - 8.0F, left = 400.0F;
        ImGui::BeginChild("labctl", ImVec2(left, H), ImGuiChildFlags_Borders);
        lab_controls();
        ImGui::EndChild();
        ImGui::SameLine();
        css_panel(io.DisplaySize.x - left - 24.0F, H);
        ImGui::End();
        roster_graph_window();
        push_specs();
        return;
    }
    f32 top = ImGui::GetCursorPosY(), H = io.DisplaySize.y - top - 8.0F;
    f32 left = 270.0F, right = 440.0F, mid = io.DisplaySize.x - left - right - 32.0F;
    ImGui::BeginChild("leftcol", ImVec2(left, H));
    fighter_panel(H);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("center", ImVec2(mid, H));
    if (ImGui::RadioButton("the animations", !S.css_on)) S.css_on = false;
    ImGui::SameLine();
    if (ImGui::RadioButton("the select screen (G)", S.css_on)) S.css_on = true;
    if (S.css_on) {
        ImGui::SameLine();
        ImGui::Checkbox("the fighter under P1's lens", &S.css_lens);
    }
    const f32 bh = H - ImGui::GetCursorPosY() - 4.0F;
    if (S.css_on) css_panel(mid, bh);
    else browser_panel(mid, bh);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("rightcol", ImVec2(right, H), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const f32 vh = split_height(H), ch = H - vh - 10.0F - ImGui::GetStyle().ItemSpacing.y * 2.0F;   // (the controls over the bar and the view)
    ImGui::BeginChild("rightctl", ImVec2(right, ch));
    controls_panel(right - 16.0F);
    file_bar();
    if (const char *sy = SDL_getenv("SM_POSE_STUDIO_SCROLL")) ImGui::SetScrollY((f32)atof(sy));   // (screenshots: the controls scrolled)
    ImGui::EndChild();
    split_bar(right, H, vh);
    view_panel(right, vh);
    ImGui::EndChild();
    ImGui::End();
    push_specs();   // (a drag's edits reach the portraits as it goes)
}

#else // !SM_IMGUI

extern "C" void posestudio_open(const PoseStudioEnv *, const PoseStudioArgs *) {}
extern "C" void posestudio_close(void) {}
extern "C" bool posestudio_is_open(void) { return false; }
extern "C" void posestudio_frame(void) {}
extern "C" bool posestudio_busy(void) { return false; }
extern "C" const FSession *posestudio_models_session(void) { return NULL; }
extern "C" void posestudio_shutdown(void) {}

#endif
