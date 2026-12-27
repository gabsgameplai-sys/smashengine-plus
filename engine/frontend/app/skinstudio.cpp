// skinstudio.cpp — the skin studio (studio.h; FRONTEND §3.18 "Skin studio"): the label painter and the theme
// editor, in the app's Dear ImGui frame. Game-neutral: a StudioBackend loads a fighter's costume (its render model
// kept on the CPU, its labels read in full); the painter edits the fighter's override file (skinedit.h) with the
// labels drawn over the model and its texture atlases; the theme editor edits a theme's [[costume]] rules
// (themeedit.h) with the recolour drawn live on the model and on a grid of fighters from the app's model cache.
// Presentation tooling: nothing here reaches the session, the sim or netplay.
extern "C" {
#include "eyeline.h"
#include "importer.h"
#include "sm_cache.h"
#include "manifest.h"
#include "models.h"
#include "skinbuild.h"
#include "studio.h"
#include "suit.h"
#include "suitdraw.h"
#include "sm_wide.h"
#include "theme.h"
#include "themeedit.h"
#include "bakeport.h"
#include "ssb64_skin.h"
#include "ssb64_model.h"
#include "sm_path.h"
#include "weebart.h"
#include "decalbox.h"
#include "suitedit.h"
#include "stb_image.h"
#include "smimg.h"   // (the pictures loose or in a pack: skinprop.inc)
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <algorithm>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "imgui.h"

#define MAX_FIGHTERS 128
#define MAX_COSTUMES 96
#define MAX_SEL 256
#define MAX_THEMES 64
#define MAX_GRID 12

namespace {

// --- small helpers -------------------------------------------------------------------------------------------

ImTextureID tex_id(uintptr_t gl) { return (ImTextureID)(gl ? gl : mesh_blank_native()); }

void lab_to_u32(const f32 lab[3], u8 out[3])
{
    f32 rgb[3];
    sk_oklab_to_srgb(lab, rgb);
    for (int k = 0; k < 3; k++) {
        f32 v = rgb[k] < 0 ? 0 : rgb[k] > 1 ? 1 : rgb[k];
        out[k] = (u8)(v * 255.0F + 0.5F);
    }
}

ImU32 label_col(const SkTaxonomy *t, u8 id, int alpha = 255)
{
    u8 c[3];
    sk_label_rgb(t, id, c);
    return IM_COL32(c[0], c[1], c[2], alpha);
}

bool icontains(const char *hay, const char *needle)
{
    if (!needle[0]) return true;
    for (const char *h = hay; *h; h++) {
        const char *a = h, *b = needle;
        while (*a && *b && (*a | 32) == (*b | 32)) a++, b++;
        if (!*b) return true;
    }
    return false;
}

bool hex_to_rgb(const char *s, f32 out[3])
{
    unsigned r, g, b;
    if (!s || s[0] != '#' || sscanf(s + 1, "%02x%02x%02x", &r, &g, &b) != 3) return false;
    out[0] = r / 255.0F, out[1] = g / 255.0F, out[2] = b / 255.0F;
    return true;
}

void rgb_to_hex(const f32 c[3], char *out, size_t n)
{
    int v[3];
    for (int k = 0; k < 3; k++) v[k] = (int)lrintf((c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k]) * 255.0F);
    snprintf(out, n, "#%02x%02x%02x", v[0], v[1], v[2]);
}

// The colour turned by `deg` degrees of OKLab hue (the hue cycle).
void hex_rotate(const char *in, f32 deg, char *out, size_t n)
{
    f32 lab[3];
    if (!sk_parse_hex(in, lab)) {
        snprintf(out, n, "%s", in);
        return;
    }
    f32 r = deg * 3.14159265F / 180.0F, c = cosf(r), s = sinf(r);
    f32 a = lab[1] * c - lab[2] * s, b = lab[1] * s + lab[2] * c;
    lab[1] = a, lab[2] = b;
    f32 rgb[3];
    sk_oklab_to_srgb(lab, rgb);
    rgb_to_hex(rgb, out, n);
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

char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = (char *)malloc(n > 0 ? (size_t)n + 1 : 1);
    size_t got = n > 0 ? fread(s, 1, (size_t)n, f) : 0;
    s[got] = 0;
    fclose(f);
    return s;
}

// --- vectors ----------------------------------------------------------------------------------------------------
struct V3 { f32 x, y, z; };
V3 v3(f32 x, f32 y, f32 z) { return V3{ x, y, z }; }
V3 add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
V3 sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
V3 mul(V3 a, f32 s) { return v3(a.x * s, a.y * s, a.z * s); }
f32 dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
V3 norm(V3 a)
{
    f32 l = sqrtf(dot(a, a));
    return l > 1e-12F ? mul(a, 1.0F / l) : a;
}

// --- state ------------------------------------------------------------------------------------------------------

enum { TAB_PAINT, TAB_THEME, TAB_EYE, TAB_SUIT, TAB_PROP };

struct Cell { s32 k; s16 island, cluster; };   // a labels map, island, cluster (-1: the whole island)

struct LoadJob {
    SDL_Thread *thr;
    SDL_AtomicInt done;
    char fighter[32];
    StudioCostume costume;
    StudioModel out;
    bool ok;
    char err[256];
    const StudioBackend *be;
    Importer *imp;
    bool reload;                   // after a save: keep the camera, the texture and the selection
};

struct MapView {                   // a labels map's views
    s32 tex;                       // the model texture shown for it (-1 none)
    MeshImage *atlas, *ov;
    u8 *ids;                       // the GPU region map (paint mode)
    u8 *ovpx;                      // the UV overlay's pixels
    bool dirty;
    u32 nflat;                     // a flat colour source (skinbuild.h): the costume's draws it colours
};

struct ThemeEntry { char dir[600]; char name[64]; bool sample; };

struct Studio {
    bool open, inited;
    StudioEnv env;
    StudioArgs args;
    char arg_texture[96], arg_select[128], arg_motion[64];
    bool args_pending;
    const StudioBackend *be;
    const SkTaxonomy *tax;
    s32 tab;
    char status[256];
    f64 t0;

    // the fighter browser
    char names[MAX_FIGHTERS][32], disp[MAX_FIGHTERS][64];
    s32 nf, cur;                   // the shown fighter (-1 none)
    char search[64];
    StudioCostume cos[MAX_COSTUMES];
    s32 ncos, cur_cos;
    // the loaded costume
    StudioModel m;
    bool have;
    MeshGpu *gpu;
    LoadJob *job;
    bool want_load;
    char want_fighter[32];
    StudioCostume want_costume;
    bool want_reload;
    s32 load_err;                  // loads that failed (the eyeline batch waits on it)
    // motion
    s32 motion;
    f32 frame, mlen, speed;
    bool playing;
    char motion_search[64];
    // camera
    f32 yaw, pitch, dist, fov;
    V3 target, center;
    MeshTarget *vt;
    u32 vw, vh;
    bool cam_framed;
    // the model's textures and the labels' maps
    s32 *tex2map;                  // [rm->nt] labels map k, -1 none
    s32 *flat2map;                 // [rm->nd] a flat draw's labels map (its one-texel map), -1 none
    u8 *dids;                      // [rm->nd] the flat draws' GPU region ids (paint mode)
    u8 *tex_alpha;                 // [rm->nt] 1: the texture has see-through texels (an overlay layer, picking)
    MapView *mv;                   // [labels->ntex]
    u32 nmv;
    SkCells cells;
    bool cells_ok;
    // per model texture: the draws sampling it (picking, dominant draws)
    // the painter
    SkEditDoc doc, saved;
    SkEditHistory hist;
    s32 cur_map;
    f32 uv_zoom;
    ImVec2 uv_pan;
    bool overlay;
    f32 opacity;
    bool hover_ok;
    Cell hover;
    Cell sel[MAX_SEL];
    s32 nsel;
    bool island_mode;
    bool lasso_mode, lassoing;
    ImVector<ImVec2> lasso;        // UV
    u8 brush;                      // the palette's current label
    char pal_search[48];
    bool gpu_mode_theme;           // which maps are on the GPU
    bool gpu_maps_dirty;
    // review
    bool review;
    SkReview rev;
    bool rev_loaded;
    // picking
    f32 *skinned;
    u32 nskinned;
    s32 sk_motion;
    f32 sk_frame;
    // the theme editor
    ThemeEntry themes[MAX_THEMES];
    s32 nthemes, cur_theme;
    char *theme_text;              // the file as read
    ThemeDef *theme_orig;
    ThemeCostume rules[THEME_MAX_COSTUME];
    s32 orig_idx[THEME_MAX_COSTUME];
    s32 nrules, sel_rule;
    bool theme_dirty;
    char new_name[64];
    ThemeCostume tundo[64][THEME_MAX_COSTUME];
    s32 tundo_n[64], tundo_o[64][THEME_MAX_COSTUME], ntundo, tundo_cur;
    bool hue_cycle;
    f32 hue_speed;
    char grid_text[256];
    char grid[MAX_GRID][32];
    s32 ngrid, grid_costume;
    MeshTarget *gt;
    u32 gw, gh;
    bool grid_pending;
    char tag_search[48];
};

Studio S;

const char *kQuick[10] = { "other.other", "skin.skin", "hair.hair", "clothing.top", "clothing.bottom", "clothing.accessory",
                           "body.main", "eye.sclera", "mark.emblem", "armor.metal" };   // keys 0..9 (0 = other)

// --- the model ----------------------------------------------------------------------------------------------------

// A vertex's UV in map k of a draw (its set and matrix: skinbuild.h).
void vert_uv(const RmDraw *d, const RmVertex *v, int k, f32 *u, f32 *w) { rm_draw_uv_at(d, v, k, u, w); }

// Whether a draw is the fighter's (labelled): not skipped, and (without a skip list) named.
bool draw_used(const StudioModel *m, u32 d)
{
    if (!m->rm->d[d].count) return false;
    if (m->draw_skip) return !m->draw_skip[d];
    return m->draw_mesh && m->draw_mesh[d];
}

// Whether map k of draw d is a colour layer with a labels map: its texture's (and *tex), -1 none.
s32 layer_map(u32 d, int k, s32 *tex)
{
    const RmDraw *dr = &S.m.rm->d[d];
    if (!rm_draw_map_uv(dr, k) || (u32)dr->tex[k] >= S.m.rm->nt || !S.tex2map) return -1;
    if (tex) *tex = dr->tex[k];
    return S.tex2map[dr->tex[k]];
}

void map_views_free()
{
    for (u32 k = 0; k < S.nmv; k++) {
        mesh_image_destroy(S.mv[k].atlas), mesh_image_destroy(S.mv[k].ov);
        free(S.mv[k].ids), free(S.mv[k].ovpx);
    }
    free(S.mv);
    S.mv = NULL, S.nmv = 0;
}

void model_detach()
{
    if (!S.have) return;
    mesh_destroy(S.gpu);
    S.gpu = NULL;
    map_views_free();
    free(S.tex2map), free(S.flat2map), free(S.dids), free(S.tex_alpha);
    S.tex2map = NULL, S.flat2map = NULL, S.dids = NULL, S.tex_alpha = NULL;
    if (S.cells_ok) sk_cells_free(&S.cells);
    S.cells_ok = false;
    free(S.skinned);
    S.skinned = NULL, S.nskinned = 0;
    S.be->unload(&S.m);
    S.have = false;
}

void doc_changed()
{
    if (S.cells_ok && S.m.labels) sk_cells_apply(&S.cells, S.m.labels, &S.doc);
    for (u32 k = 0; k < S.nmv; k++) S.mv[k].dirty = true;
    S.gpu_maps_dirty = true;
}

void edit_commit()
{
    sk_hist_push(&S.hist, &S.doc);
    doc_changed();
}

bool pose_now();
void skin_now();
void eye_model_changed();
void suit_model_changed();
Mat43 *s_pal;                      // the pose drawn: palette, parts
u32 *s_parts;
u32 s_npal, s_nparts;

void frame_camera()
{
    V3 mn = v3(S.m.bmin.x, S.m.bmin.y, S.m.bmin.z), mx = v3(S.m.bmax.x, S.m.bmax.y, S.m.bmax.z);
    // the drawn pose's extent where there is one (the rest bounds hold hidden props)
    if (pose_now() && s_nparts) {
        S.sk_motion = -2;
        skin_now();
        mn = v3(1e30F, 1e30F, 1e30F), mx = v3(-1e30F, -1e30F, -1e30F);
        const RmModel *rm = S.m.rm;
        for (u32 pi = 0; pi < s_nparts; pi++) {
            const RmPart *pt = &rm->p[s_parts[pi]];
            for (u32 di = 0; di < pt->ndraws; di++) {
                const RmDraw *d = &rm->d[pt->first_draw + di];
                for (u32 i = 0; i < d->count; i++) {
                    const f32 *q = S.skinned + (size_t)(d->first + i) * 3;
                    mn = v3(fminf(mn.x, q[0]), fminf(mn.y, q[1]), fminf(mn.z, q[2]));
                    mx = v3(fmaxf(mx.x, q[0]), fmaxf(mx.y, q[1]), fmaxf(mx.z, q[2]));
                }
            }
        }
        if (mn.x > mx.x) mn = v3(S.m.bmin.x, S.m.bmin.y, S.m.bmin.z), mx = v3(S.m.bmax.x, S.m.bmax.y, S.m.bmax.z);
    }
    S.center = mul(add(mn, mx), 0.5F);
    f32 aspect = S.vw && S.vh ? (f32)S.vw / (f32)S.vh : 0.75F;
    f32 h = mx.y - mn.y, w = (mx.x - mn.x) / aspect;
    f32 size = h > w ? h : w;
    if (size < 1.0F) size = 10.0F;
    S.target = S.center;
    S.dist = size * 0.5F / tanf(S.fov * 0.5F * 3.14159265F / 180.0F) * 1.15F + (mx.z - mn.z) * 0.5F;
    S.yaw = S.args.yaw * 3.14159265F / 180.0F, S.pitch = 0.08F;
    S.cam_framed = true;
}

void model_attach(StudioModel *m, bool keep_view)
{
    s32 keep_map = S.cur_map;
    S.m = *m;
    S.have = true;
    S.gpu = mesh_upload(S.m.rm);
    const RmModel *rm = S.m.rm;
    const SkLabels *l = S.m.labels;
    S.tex2map = (s32 *)malloc(sizeof(s32) * (rm->nt ? rm->nt : 1));
    S.flat2map = (s32 *)malloc(sizeof(s32) * (rm->nd ? rm->nd : 1));
    S.dids = (u8 *)calloc(rm->nd ? rm->nd : 1, 1);
    S.tex_alpha = (u8 *)calloc(rm->nt ? rm->nt : 1, 1);
    for (u32 t = 0; t < rm->nt; t++) {
        S.tex2map[t] = -1;
        const RmTexture *tx = &rm->t[t];
        for (u32 i = 0; tx->rgba && i < (u32)tx->w * tx->h && !S.tex_alpha[t]; i += 7) S.tex_alpha[t] = tx->rgba[i * 4 + 3] < 128;
    }
    for (u32 d = 0; d < rm->nd; d++) S.flat2map[d] = -1;
    // per model texture: its draws' triangles in each colour layer it is (the UV silhouette, the dominant draws); a
    // layer's use of a texture some draw has as its albedo adds nothing (the labeller's rule, skinbuild.h)
    struct TexDraws { ImVector<f32> uv; ImVector<SkDrawIn> draws; ImVector<u32> start; };
    TexDraws *td = new TexDraws[rm->nt ? rm->nt : 1];
    u8 *alb = (u8 *)calloc(rm->nt ? rm->nt : 1, 1);
    for (u32 d = 0; d < rm->nd; d++)
        if (draw_used(&S.m, d) && !(S.m.draw_flat && S.m.draw_flat[d]) && rm_draw_map_uv(&rm->d[d], 0) && (u32)rm->d[d].tex[0] < rm->nt)
            alb[rm->d[d].tex[0]] = 1;
    for (u32 d = 0; d < rm->nd; d++) {
        if (!draw_used(&S.m, d) || (S.m.draw_flat && S.m.draw_flat[d])) continue;
        const RmDraw *dr = &rm->d[d];
        for (int k = 0; k < RM_MAPS; k++) {
            s32 t = dr->tex[k];
            if (!rm_draw_map_uv(dr, k) || (u32)t >= rm->nt || !S.m.texname[t] || (k && alb[t])) continue;
            TexDraws &x = td[t];
            x.start.push_back((u32)x.uv.Size);
            for (u32 i = 0; i < dr->count; i++) {
                f32 u, w;
                vert_uv(dr, &rm->v[dr->first + i], k, &u, &w);
                x.uv.push_back(u), x.uv.push_back(w);
            }
            SkDrawIn in = { S.m.draw_mesh ? S.m.draw_mesh[d] : NULL, S.m.draw_mat ? S.m.draw_mat[d] : NULL, dr->count / 3, NULL, NULL, 0 };
            x.draws.push_back(in);
        }
    }
    free(alb);
    for (u32 t = 0; t < rm->nt; t++)
        for (int i = 0; i < td[t].draws.Size; i++) td[t].draws[i].uv = td[t].uv.Data + td[t].start[i];
    // the flat draws: their sources' one-texel maps by key
    for (u32 d = 0; l && S.m.draw_flat && d < rm->nd; d++) {
        if (!S.m.draw_flat[d] || !draw_used(&S.m, d)) continue;
        for (u32 k = 0; k < l->ntex && S.flat2map[d] < 0; k++)
            if (l->tex[k].w == 1 && l->tex[k].h == 1 && !strcmp(l->tex[k].name, S.m.draw_flat[d])) S.flat2map[d] = (s32)k;
    }
    if (l) {
        for (u32 t = 0; t < rm->nt; t++) {
            if (!td[t].uv.Size || !S.m.texname[t]) continue;
            u64 cover[SK_COVER];
            sk_cover(td[t].uv.Data, (u32)td[t].uv.Size / 6, cover);
            f32 best = 0.5F;
            for (u32 k = 0; k < l->ntex; k++) {
                if (strcmp(l->tex[k].name, S.m.texname[t])) continue;
                f32 iou = sk_cover_iou(cover, l->tex[k].cover);
                if (iou >= best) best = iou, S.tex2map[t] = (s32)k;
            }
        }
        sk_cells_build(&S.cells, l);
        S.cells_ok = true;
        S.nmv = l->ntex;
        S.mv = (MapView *)calloc(S.nmv ? S.nmv : 1, sizeof(MapView));
        for (u32 k = 0; k < S.nmv; k++) {
            S.mv[k].tex = -1;
            S.mv[k].dirty = true;
            for (u32 t = 0; t < rm->nt && S.mv[k].tex < 0; t++)
                if (S.tex2map[t] == (s32)k) S.mv[k].tex = (s32)t;
            if (S.mv[k].tex >= 0) {
                const TexDraws &x = td[S.mv[k].tex];
                sk_cells_dominant(&S.cells, l, k, x.draws.Data, (u32)x.draws.Size);
                const RmTexture *tx = &rm->t[S.mv[k].tex];
                RmImage im = { tx->w, tx->h, tx->rgba };
                S.mv[k].atlas = mesh_image_upload(&im, true, false);
            }
            // a flat source: its draws (each triangle at the one texel), for the dominant names
            ImVector<SkDrawIn> fd;
            for (u32 d = 0; d < rm->nd; d++)
                if (S.flat2map[d] == (s32)k) {
                    SkDrawIn in = { S.m.draw_mesh ? S.m.draw_mesh[d] : NULL, S.m.draw_mat ? S.m.draw_mat[d] : NULL, rm->d[d].count / 3, NULL, NULL, 0 };
                    fd.push_back(in);
                }
            S.mv[k].nflat = (u32)fd.Size;
            if (fd.Size) {
                u32 most = 0;
                for (int i = 0; i < fd.Size; i++) most = fd[i].ntri > most ? fd[i].ntri : most;
                f32 *zero = (f32 *)calloc((size_t)most * 6 + 6, sizeof(f32));
                for (int i = 0; i < fd.Size; i++) fd[i].uv = zero;
                sk_cells_dominant(&S.cells, l, k, fd.Data, (u32)fd.Size);
                free(zero);
            }
        }
    }
    delete[] td;
    // the document
    char err[256] = "";
    if (!sk_edit_load(&S.doc, S.tax, S.be->game, S.m.fighter, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "%s's overrides don't parse: %s (editing starts empty)", S.m.fighter, err);
        sk_edit_init(&S.doc);
    }
    S.saved = S.doc;
    sk_hist_reset(&S.hist, &S.doc);
    doc_changed();
    // the view
    S.motion = S.m.wait_motion, S.frame = 0, S.mlen = 0;
    if (!keep_view || !S.cam_framed) frame_camera();
    if (!keep_view) {
        S.nsel = 0, S.hover_ok = false;
        S.cur_map = -1;
        u32 best = 0;
        for (u32 k = 0; l && k < l->ntex; k++) {
            u32 a = (u32)l->tex[k].w * l->tex[k].h;
            if ((S.mv[k].tex >= 0 || S.mv[k].nflat) && a > best) best = a, S.cur_map = (s32)k;
        }
    } else {
        S.cur_map = l && keep_map >= 0 && (u32)keep_map < l->ntex ? keep_map : -1;
        // (the selection's cells keep their keys: the same textures, islands and clusters)
        s32 n = 0;
        for (s32 i = 0; i < S.nsel; i++)
            if (l && (u32)S.sel[i].k < l->ntex && S.sel[i].island <= (s16)l->tex[S.sel[i].k].nislands) S.sel[n++] = S.sel[i];
        S.nsel = n;
    }
    S.uv_zoom = 1.0F, S.uv_pan = ImVec2(0, 0);
    S.gpu_maps_dirty = true;
    S.sk_motion = -2;
    eye_model_changed();
    suit_model_changed();
}

int load_run(void *user)
{
    LoadJob *j = (LoadJob *)user;
    importer_lock(j->imp, j->be->lock_domain);
    j->ok = j->be->load(j->fighter, &j->costume, &j->out, j->err, sizeof j->err);
    importer_unlock(j->imp, j->be->lock_domain);
    SDL_SetAtomicInt(&j->done, 1);
    return 0;
}

void prop_autosave();

void request_load(const char *fighter, const StudioCostume *c, bool reload)
{
    if (!reload) prop_autosave();   // the prop studio: moving off a fighter or costume saves its edits
    S.want_load = true;
    snprintf(S.want_fighter, sizeof S.want_fighter, "%s", fighter);
    S.want_costume = *c;
    S.want_reload = reload;
}

void pump_loads()
{
    if (S.job && SDL_GetAtomicInt(&S.job->done)) {
        if (S.job->thr) SDL_WaitThread(S.job->thr, NULL);
        LoadJob *j = S.job;
        S.job = NULL;
        if (j->ok) {
            bool keep = j->reload && S.have && !strcmp(S.m.fighter, j->fighter);
            model_detach();
            model_attach(&j->out, keep);
            if (j->reload) snprintf(S.status, sizeof S.status, "%s relabelled with the saved overrides", j->fighter);
        } else {
            snprintf(S.status, sizeof S.status, "%s %s: %s", j->fighter, j->costume.label, j->err);
            S.load_err++;
        }
        delete j;
    }
    if (S.job || !S.want_load) return;
    S.want_load = false;
    LoadJob *j = new LoadJob();
    SDL_SetAtomicInt(&j->done, 0);
    snprintf(j->fighter, sizeof j->fighter, "%s", S.want_fighter);
    j->costume = S.want_costume;
    j->be = S.be, j->imp = S.env.imp, j->reload = S.want_reload;
    S.job = j;
    if (S.env.synchronous) {
        load_run(j);
        pump_loads();
    } else {
        j->thr = SDL_CreateThread(load_run, "skinstudio", j);
        if (!j->thr) load_run(j);
    }
}

void select_fighter(s32 i, s32 costume)
{
    if (i < 0 || i >= S.nf) return;
    S.cur = i;
    S.ncos = S.be->costumes(S.names[i], S.cos, MAX_COSTUMES);
    S.cur_cos = costume >= 0 && costume < S.ncos ? costume : 0;
    if (S.ncos) request_load(S.names[i], &S.cos[S.cur_cos], false);
}

// --- the region maps on the GPU --------------------------------------------------------------------------------

bool cell_selected(s32 k, u16 is, u8 cl)
{
    for (s32 i = 0; i < S.nsel; i++)
        if (S.sel[i].k == k && S.sel[i].island == (s16)is && (S.sel[i].cluster < 0 || S.sel[i].cluster == (s16)cl)) return true;
    return false;
}

bool cell_hovered(s32 k, u16 is, u8 cl)
{
    return S.hover_ok && S.hover.k == k && S.hover.island == (s16)is && (S.island_mode || S.hover.cluster == (s16)cl);
}

void build_ids(u32 k)
{
    const SkTexMap *mp = &S.m.labels->tex[k];
    MapView &v = S.mv[k];
    u32 n = (u32)mp->w * mp->h;
    if (!v.ids) v.ids = (u8 *)malloc(n ? n : 1);
    if (!v.ovpx) v.ovpx = (u8 *)malloc((size_t)(n ? n : 1) * 4);
    const SkCellTex &c = S.cells.t[k];
    for (u32 p = 0; p < n; p++) {
        u16 is = mp->island ? mp->island[p] : 0;
        u8 cl = mp->cluster ? mp->cluster[p] : 0;
        u8 *o = v.ovpx + (size_t)p * 4;
        if (!is || cl >= SK_MAX_CLUSTERS) {
            v.ids[p] = 0;
            o[0] = o[1] = o[2] = o[3] = 0;
            continue;
        }
        u32 ci = SK_CELL(is, cl);
        u8 lab = ci < c.ncells ? c.eff[ci] : 0;
        bool sel = cell_selected((s32)k, is, cl), hov = cell_hovered((s32)k, is, cl);
        v.ids[p] = (u8)((lab & 63) | (hov ? 64 : 0) | (sel ? 128 : 0));
        // the UV overlay: the label's colour, the islands' and clusters' outlines, hover and selection
        u8 rgb[3] = { 0, 0, 0 };
        u8 a = 0;
        if (lab && S.overlay) sk_label_rgb(S.tax, lab, rgb), a = (u8)(S.opacity * 255.0F);
        u32 x = p % mp->w, y = p / mp->w;
        bool edge_i = false, edge_c = false;
        if (x + 1 < mp->w) edge_i |= mp->island[p + 1] != is, edge_c |= mp->cluster[p + 1] != cl;
        if (y + 1 < mp->h) edge_i |= mp->island[p + mp->w] != is, edge_c |= mp->cluster[p + mp->w] != cl;
        if (x > 0) edge_i |= mp->island[p - 1] != is, edge_c |= mp->cluster[p - 1] != cl;
        if (y > 0) edge_i |= mp->island[p - mp->w] != is, edge_c |= mp->cluster[p - mp->w] != cl;
        if (sel) rgb[0] = (u8)((rgb[0] + 40) / 2), rgb[1] = (u8)((rgb[1] + 220) / 2), rgb[2] = (u8)((rgb[2] + 255) / 2), a = a > 170 ? a : 170;
        if (hov) rgb[0] = (u8)((rgb[0] + 255) / 2), rgb[1] = (u8)((rgb[1] + 230) / 2), rgb[2] = (u8)(rgb[2] / 2), a = a > 150 ? a : 150;
        if (edge_i) rgb[0] = rgb[1] = rgb[2] = sel ? 0 : 255, a = 230;
        else if (edge_c) rgb[0] = rgb[1] = rgb[2] = 150, a = a > 140 ? a : 140;
        if (sel && edge_i) rgb[0] = 40, rgb[1] = 220, rgb[2] = 255;
        o[0] = rgb[0], o[1] = rgb[1], o[2] = rgb[2], o[3] = a;
    }
    v.dirty = false;
}

void update_gpu_maps(bool theme)
{
    if (!S.have || !S.gpu) return;
    const RmModel *rm = S.m.rm;
    if (theme != S.gpu_mode_theme) S.gpu_maps_dirty = true;
    if (!theme) {
        // the flat draws' ids (their sources' one texel each)
        bool fl_dirty = S.gpu_maps_dirty;
        for (u32 d = 0; d < rm->nd && !fl_dirty; d++) fl_dirty = S.flat2map[d] >= 0 && S.mv[S.flat2map[d]].dirty;
        if (fl_dirty) {
            for (u32 d = 0; d < rm->nd; d++) {
                s32 k = S.flat2map[d];
                if (k < 0) {
                    S.dids[d] = 0;
                    continue;
                }
                if (S.mv[k].dirty || !S.mv[k].ids) build_ids((u32)k);
                S.dids[d] = S.mv[k].ids[0];
            }
            mesh_set_draw_regions(S.gpu, S.dids, rm->nd);
        }
        for (u32 k = 0; k < S.nmv; k++) {
            if (!S.mv[k].dirty && !S.gpu_maps_dirty) continue;
            build_ids(k);
            const SkTexMap *mp = &S.m.labels->tex[k];
            for (u32 t = 0; t < rm->nt; t++)
                if (S.tex2map[t] == (s32)k) mesh_set_regions(S.gpu, (s32)t, S.mv[k].ids, mp->w, mp->h);
            if (S.mv[k].ov && mesh_image_native(S.mv[k].ov)) mesh_image_update(S.mv[k].ov, S.mv[k].ovpx, mp->w, mp->h);
            else {
                RmImage im = { mp->w, mp->h, S.mv[k].ovpx };
                S.mv[k].ov = mesh_image_upload(&im, false, false);
            }
        }
        if (S.gpu_maps_dirty)
            for (u32 t = 0; t < rm->nt; t++)
                if (S.tex2map[t] < 0) mesh_set_regions(S.gpu, (s32)t, NULL, 0, 0);
    } else if (S.gpu_maps_dirty) {
        for (u32 t = 0; t < rm->nt; t++) mesh_set_regions(S.gpu, (s32)t, NULL, 0, 0);
        for (u32 i = 0; i < S.m.nskin; i++)
            mesh_set_regions(S.gpu, S.m.skin_tex[i], S.m.skin_map[i].ids, S.m.skin_map[i].w, S.m.skin_map[i].h);
        mesh_set_draw_regions(S.gpu, S.m.skin_draw_region, S.m.skin_draw_region ? rm->nd : 0);
        for (u32 k = 0; k < S.nmv; k++) S.mv[k].dirty = true;   // (the paint maps go back up after)
    }
    S.gpu_maps_dirty = false;
    S.gpu_mode_theme = theme;
}

// The painter's transforms: each label's colour over the texels at the overlay's opacity; hover and selection
// tinted (ids: label | 64 hovered | 128 selected).
void paint_xf(f32 *xf)
{
    static const f32 kHov[3] = { 0.93F, -0.02F, 0.16F }, kSel[3] = { 0.80F, -0.08F, -0.10F };
    for (u32 id = 0; id < 256; id++) {
        f32 *x = xf + id * SK_XF;
        sk_identity(x);
        u8 lab = (u8)(id & 63);
        if (!lab) continue;
        f32 tgt[3], s = S.overlay ? S.opacity : 0.0F;
        u8 rgb[3];
        sk_label_rgb(S.tax, lab, rgb);
        sk_srgb8_to_oklab(rgb, tgt);
        if (id & 128) {
            s = 0.6F;
            for (int k = 0; k < 3; k++) tgt[k] = (tgt[k] + kSel[k] * 2.0F) / 3.0F;
            if (id & 64) s = 0.75F;
        } else if (id & 64) {
            s = s > 0.5F ? s : 0.5F;
            for (int k = 0; k < 3; k++) tgt[k] = (tgt[k] + kHov[k]) * 0.5F;
        }
        if (s <= 0.0F) continue;
        x[0] = x[3] = 1.0F - s, x[1] = x[2] = 0.0F;
        x[4] = s * tgt[1], x[5] = s * tgt[2];
        x[6] = 1.0F - s, x[7] = s * tgt[0];
    }
}

// The theme's rules (the hue cycle turning their colours) as label rules.
s32 theme_rules(SkRule *out, ThemeCostume *eff)
{
    f32 deg = S.hue_cycle ? (f32)fmod((SDL_GetTicks() / 1000.0 - S.t0) * S.hue_speed * 360.0, 360.0) : 0.0F;
    s32 n = 0;
    for (s32 i = 0; i < S.nrules; i++) {
        eff[i] = S.rules[i];
        if (deg != 0.0F) hex_rotate(S.rules[i].color, deg, eff[i].color, sizeof eff[i].color);
        const char *tg[THEME_COSTUME_TAGS], *ex[THEME_COSTUME_TAGS];
        for (s32 k = 0; k < eff[i].ntargets; k++) tg[k] = eff[i].targets[k];
        for (s32 k = 0; k < eff[i].nexclude; k++) ex[k] = eff[i].exclude[k];
        char err[160];
        if (sk_rule_make(S.tax, tg, eff[i].ntargets, ex, eff[i].nexclude, eff[i].color, eff[i].mode, eff[i].keep_shading, &out[n], err,
                         sizeof err))
            n++;
    }
    return n;
}

// --- the 3D view ------------------------------------------------------------------------------------------------

struct Cam { V3 eye, fwd, right, up; f32 view[16], proj[16], vp[16]; f32 aspect; };

Cam camera(u32 w, u32 h)
{
    Cam c;
    c.aspect = h ? (f32)w / (f32)h : 1.0F;
    V3 off = v3(cosf(S.pitch) * sinf(S.yaw), sinf(S.pitch), cosf(S.pitch) * cosf(S.yaw));
    c.eye = add(S.target, mul(off, S.dist));
    c.fwd = norm(sub(S.target, c.eye));
    c.right = norm(cross(c.fwd, v3(0, 1, 0)));
    c.up = cross(c.right, c.fwd);
    mesh_mat_perspective(c.proj, S.fov, c.aspect, S.dist * 0.02F, S.dist * 20.0F);
    mesh_mat_lookat(c.view, Vec3{ c.eye.x, c.eye.y, c.eye.z }, Vec3{ S.target.x, S.target.y, S.target.z }, Vec3{ 0, 1, 0 });
    mesh_mat_mul(c.vp, c.proj, c.view);
    return c;
}

bool pose_now()
{
    if (!S.have) return false;
    if (!s_pal) s_pal = (Mat43 *)malloc(sizeof(Mat43) * RM_MAX_BONES), s_parts = (u32 *)malloc(sizeof(u32) * 4096);
    // the motion's data, loaded on the main thread when the game's lock is free
    if (S.motion >= 0 && !S.be->motion_ready(&S.m, S.motion) && importer_try_lock(S.env.imp, S.be->lock_domain)) {
        S.be->motion_warm(&S.m, S.motion);
        importer_unlock(S.env.imp, S.be->lock_domain);
    }
    S.mlen = S.motion >= 0 && S.be->motion_ready(&S.m, S.motion) ? S.be->motion_length(&S.m, S.motion) : 0.0F;
    return S.be->pose(&S.m, S.motion, S.frame, s_pal, RM_MAX_BONES, &s_npal, s_parts, &s_nparts);
}

void draw_eyeline(const MeshView *v);
void suit_view_draw(const MeshView *v);

void draw_model(MeshTarget *t, u32 w, u32 h, bool theme, bool eyeline = false)
{
    mesh_target_begin(t, 0.13F, 0.14F, 0.17F);
    if (S.have && pose_now()) {
        if (!eyeline) update_gpu_maps(theme);
        Cam c = camera(w, h);
        MeshView v;
        memset(&v, 0, sizeof v);
        memcpy(v.view_proj, c.vp, sizeof v.view_proj);
        memcpy(v.view, c.view, sizeof v.view);
        S.be->light(&v);
        static f32 xf[256 * SK_XF];
        static f32 *txf;
        static u32 ntxf;
        if (eyeline) {
            if (S.tab == TAB_SUIT) suit_view_draw(&v);   // (the suit tab shares the eyeline's view: skinsuit.inc)
            else draw_eyeline(&v);
            mesh_target_end(t);
            return;
        }
        if (!theme) {
            paint_xf(xf);
            mesh_set_recolor(xf, 256);
        } else if (S.m.skin_lab) {
            SkRule rules[THEME_MAX_COSTUME];
            ThemeCostume eff[THEME_MAX_COSTUME];
            s32 n = theme_rules(rules, eff);
            u32 nr = S.m.skin_lab->nreg + 1;
            if (ntxf < nr) ntxf = nr, txf = (f32 *)realloc(txf, sizeof(f32) * SK_XF * nr);
            sk_transforms(S.tax, S.m.skin_lab, S.m.skin_mean, S.m.skin_count, rules, n, txf);
            mesh_set_recolor(txf, nr);
        }
        mesh_draw(S.gpu, s_parts, s_nparts, s_pal, s_npal, &v);
        mesh_set_recolor(NULL, 0);
    }
    mesh_target_end(t);
}

// The skinned vertices of the drawn parts (picking).
void skin_now()
{
    if (S.sk_motion == S.motion && S.sk_frame == S.frame && S.skinned) return;
    const RmModel *rm = S.m.rm;
    if (S.nskinned < rm->nv) S.nskinned = rm->nv, S.skinned = (f32 *)realloc(S.skinned, sizeof(f32) * 3 * rm->nv);
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            const RmDraw *d = &rm->d[pt->first_draw + di];
            for (u32 i = 0; i < d->count; i++) {
                const RmVertex *vx = &rm->v[d->first + i];
                const Mat43 *m = vx->bone < s_npal ? &s_pal[vx->bone] : &s_pal[0];
                Vec3 p = mat43_apply(m, Vec3{ vx->pos[0], vx->pos[1], vx->pos[2] });
                f32 *o = S.skinned + (size_t)(d->first + i) * 3;
                o[0] = p.x, o[1] = p.y, o[2] = p.z;
            }
        }
    }
    S.sk_motion = S.motion, S.sk_frame = S.frame;
}

// The cell under a point of the view (ndc -1..1).
bool pick(f32 nx, f32 ny, u32 w, u32 h, Cell *out)
{
    if (!S.have || !S.m.labels || !s_nparts) return false;
    skin_now();
    Cam c = camera(w, h);
    f32 tn = tanf(S.fov * 0.5F * 3.14159265F / 180.0F);
    V3 dir = norm(add(c.fwd, add(mul(c.right, nx * tn * c.aspect), mul(c.up, ny * tn))));
    const RmModel *rm = S.m.rm;
    f32 best = 1e30F;
    s32 bd = -1;
    u32 bi = 0;
    f32 bu = 0, bv = 0;
    for (u32 pi = 0; pi < s_nparts; pi++) {
        const RmPart *pt = &rm->p[s_parts[pi]];
        for (u32 di = 0; di < pt->ndraws; di++) {
            u32 dn = pt->first_draw + di;
            if (dn >= rm->nd || !draw_used(&S.m, dn)) continue;
            bool any = S.flat2map[dn] >= 0;
            for (int k = 0; k < RM_MAPS && !any; k++) any = layer_map(dn, k, NULL) >= 0;
            if (!any) continue;
            const RmDraw *d = &rm->d[dn];
            for (u32 i = 0; i + 2 < d->count; i += 3) {
                const f32 *a = S.skinned + (size_t)(d->first + i) * 3;
                V3 p0 = v3(a[0], a[1], a[2]), p1 = v3(a[3], a[4], a[5]), p2 = v3(a[6], a[7], a[8]);
                V3 e1 = sub(p1, p0), e2 = sub(p2, p0), pv = cross(dir, e2);
                f32 det = dot(e1, pv);
                if (fabsf(det) < 1e-12F) continue;
                f32 inv = 1.0F / det;
                V3 tv = sub(c.eye, p0);
                f32 u = dot(tv, pv) * inv;
                if (u < 0 || u > 1) continue;
                V3 q = cross(tv, e1);
                f32 v = dot(dir, q) * inv;
                if (v < 0 || u + v > 1) continue;
                f32 t = dot(e2, q) * inv;
                if (t > 0 && t < best) best = t, bd = (s32)dn, bi = i, bu = u, bv = v;
            }
        }
    }
    if (bd < 0) return false;
    if (S.flat2map[bd] >= 0) {   // a flat colour source: its one cell
        *out = Cell{ S.flat2map[bd], 1, S.island_mode ? (s16)-1 : (s16)0 };
        return true;
    }
    const RmDraw *d = &rm->d[bd];
    // the colour layer under the point: an overlay layer (a texture with see-through texels: an eye's iris over its
    // white) where it shows, else the lowest opaque one
    s32 k = -1, slot = 0;
    f32 U = 0, V = 0;
    for (int pass = 0; pass < 2 && k < 0; pass++)
        for (int m = RM_MAPS - 1; m >= 0; m--) {
            s32 tex, mk = layer_map((u32)bd, m, &tex);
            if (mk < 0 || (pass == 0 && !S.tex_alpha[tex])) continue;
            f32 uv[3][2];
            for (int j = 0; j < 3; j++) vert_uv(d, &rm->v[d->first + bi + (u32)j], m, &uv[j][0], &uv[j][1]);
            f32 u = uv[0][0] * (1 - bu - bv) + uv[1][0] * bu + uv[2][0] * bv, v = uv[0][1] * (1 - bu - bv) + uv[1][1] * bu + uv[2][1] * bv;
            u -= floorf(u), v -= floorf(v);
            if (pass == 0) {
                const RmTexture *tx = &rm->t[tex];
                u32 px = (u32)(u * tx->w), py = (u32)(v * tx->h);
                if (!tx->rgba || px >= tx->w || py >= tx->h || tx->rgba[((size_t)py * tx->w + px) * 4 + 3] < 128) continue;
            }
            if (pass == 1 && k >= 0 && m > slot) continue;
            k = mk, slot = m, U = u, V = v;
            if (pass == 0) break;
        }
    if (k < 0) return false;
    const SkTexMap *mp = &S.m.labels->tex[k];
    u32 x = (u32)(U * mp->w), y = (u32)(V * mp->h);
    if (x >= mp->w) x = mp->w - 1;
    if (y >= mp->h) y = mp->h - 1;
    u16 is;
    u8 cl;
    if (!sk_cell_at(S.m.labels, (u32)k, x, y, &is, &cl)) return false;
    *out = Cell{ k, (s16)is, S.island_mode ? (s16)-1 : (s16)cl };
    return true;
}

// --- selection and assignment ----------------------------------------------------------------------------------

void mark_dirty_k(s32 k)
{
    if (k >= 0 && (u32)k < S.nmv) S.mv[k].dirty = true;
}

void set_hover(bool ok, Cell c)
{
    bool same = ok == S.hover_ok && (!ok || (c.k == S.hover.k && c.island == S.hover.island && c.cluster == S.hover.cluster));
    if (same) return;
    if (S.hover_ok) mark_dirty_k(S.hover.k);
    S.hover_ok = ok, S.hover = c;
    if (ok) mark_dirty_k(c.k);
}

void sel_clear()
{
    for (s32 i = 0; i < S.nsel; i++) mark_dirty_k(S.sel[i].k);
    S.nsel = 0;
}

void sel_toggle(Cell c, bool add)
{
    if (!add) sel_clear();
    for (s32 i = 0; i < S.nsel; i++)
        if (S.sel[i].k == c.k && S.sel[i].island == c.island && S.sel[i].cluster == c.cluster) {
            if (add) {
                S.sel[i] = S.sel[--S.nsel];
                mark_dirty_k(c.k);
            }
            return;
        }
    if (S.nsel < MAX_SEL) S.sel[S.nsel++] = c;
    mark_dirty_k(c.k);
}

void assign(u8 label)
{
    if (!S.m.labels || !S.nsel) {
        snprintf(S.status, sizeof S.status, "select a region first (click it in the model or the texture)");
        return;
    }
    bool ch = false;
    for (s32 i = 0; i < S.nsel; i++) {
        const Cell &c = S.sel[i];
        const char *tex = S.m.labels->tex[c.k].name;
        if (!label && c.cluster < 0)
            for (s16 cl = 0; cl < SK_MAX_CLUSTERS; cl++) ch |= sk_edit_set(&S.doc, SK_OV_REGION, tex, c.island, cl, 0);
        ch |= sk_edit_set(&S.doc, SK_OV_REGION, tex, c.island, c.cluster, label);
    }
    if (ch) {
        edit_commit();
        snprintf(S.status, sizeof S.status, label ? "%d region(s) -> %s" : "%d region(s) back to their auto labels", (int)S.nsel,
                 sk_label_name(S.tax, label));
    }
}

void assign_kind(u8 kind, const char *name, u8 label)
{
    if (!name) return;
    if (sk_edit_set(&S.doc, kind, name, -1, -1, label)) {
        edit_commit();
        snprintf(S.status, sizeof S.status, "%s %s -> %s", kind == SK_OV_MESH ? "mesh" : kind == SK_OV_MATERIAL ? "material" : "texture", name,
                 label ? sk_label_name(S.tax, label) : "(auto)");
    }
}

bool point_in_poly(const ImVector<ImVec2> &p, f32 x, f32 y)
{
    bool in = false;
    for (int i = 0, j = p.Size - 1; i < p.Size; j = i++)
        if ((p[i].y > y) != (p[j].y > y) && x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

// The lasso's cells: those with most of their texels inside it.
void lasso_select(bool add)
{
    if (S.lasso.Size < 3 || S.cur_map < 0) return;
    const SkTexMap *mp = &S.m.labels->tex[S.cur_map];
    f32 mnx = 1e9F, mny = 1e9F, mxx = -1e9F, mxy = -1e9F;
    for (const ImVec2 &p : S.lasso) mnx = fminf(mnx, p.x), mny = fminf(mny, p.y), mxx = fmaxf(mxx, p.x), mxy = fmaxf(mxy, p.y);
    u32 nc = S.cells.t[S.cur_map].ncells;
    u32 *in = (u32 *)calloc(nc, sizeof(u32));
    s32 x0 = (s32)fmaxf(0, mnx * mp->w), x1 = (s32)fminf((f32)mp->w - 1, mxx * mp->w);
    s32 y0 = (s32)fmaxf(0, mny * mp->h), y1 = (s32)fminf((f32)mp->h - 1, mxy * mp->h);
    for (s32 y = y0; y <= y1; y++)
        for (s32 x = x0; x <= x1; x++) {
            u32 p = (u32)y * mp->w + (u32)x;
            if (!mp->island[p] || mp->cluster[p] >= SK_MAX_CLUSTERS) continue;
            if (point_in_poly(S.lasso, ((f32)x + 0.5F) / mp->w, ((f32)y + 0.5F) / mp->h)) in[SK_CELL(mp->island[p], mp->cluster[p])]++;
        }
    if (!add) sel_clear();
    s32 got = 0;
    const SkCellTex &c = S.cells.t[S.cur_map];
    for (u32 ci = 0; ci < nc; ci++)
        if (in[ci] && in[ci] * 2 >= c.area[ci] && S.nsel < MAX_SEL) {
            S.sel[S.nsel++] = Cell{ S.cur_map, (s16)(ci / SK_MAX_CLUSTERS), (s16)(ci % SK_MAX_CLUSTERS) }, got++;
        }
    mark_dirty_k(S.cur_map);
    free(in);
    snprintf(S.status, sizeof S.status, "lasso: %d region(s)", (int)got);
}

// --- saving ----------------------------------------------------------------------------------------------------

void save_doc()
{
    if (!S.have) return;
    char err[256] = "";
    char disp[64];
    S.be->display(S.env.manifest, S.m.fighter, disp, sizeof disp);
    if (!sk_edit_save(&S.doc, S.tax, S.be->game, S.m.fighter, disp, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "save failed: %s", err);
        return;
    }
    S.saved = S.doc;
    snprintf(S.status, sizeof S.status, "saved %s/%s/%s.toml; relabelling %s...", sk_skins_dir(), S.be->game, S.m.fighter, S.m.fighter);
    if (S.env.models) S.be->forget_cached(S.env.models, S.m.fighter);
    request_load(S.m.fighter, &S.m.costume, true);
}

// --- review -----------------------------------------------------------------------------------------------------

void review_counts(s32 *ok, s32 *fix)
{
    *ok = *fix = 0;
    for (s32 i = 0; i < S.nf; i++) {
        u8 st = sk_review_get(&S.rev, S.names[i]);
        *ok += st == SK_REVIEW_OK, *fix += st == SK_REVIEW_FIX;
    }
}

void review_mark(u8 st)
{
    if (S.cur < 0) return;
    sk_review_set(&S.rev, S.names[S.cur], st);
    char err[256];
    if (!sk_review_save(&S.rev, S.be->game, err, sizeof err)) snprintf(S.status, sizeof S.status, "review: %s", err);
    else snprintf(S.status, sizeof S.status, "%s: %s", S.names[S.cur], st == SK_REVIEW_OK ? "looks right" : "to fix");
}

void review_step(s32 dir, bool unreviewed)
{
    if (!S.nf) return;
    s32 i = S.cur;
    for (s32 n = 0; n < S.nf; n++) {
        i = (i + dir + S.nf) % S.nf;
        if (!unreviewed || !sk_review_get(&S.rev, S.names[i])) {
            select_fighter(i, 0);
            return;
        }
    }
}

// --- the profile ---------------------------------------------------------------------------------------------

// What looks wrong about a label's profile ("" nothing).
const char *suspicious(u8 label, const SkProfile *p, char *buf, size_t n)
{
    buf[0] = 0;
    if (!label || p->n < 3) return buf;
    bool most = p->changed * 2 > p->n;
    if (sk_label_in(S.tax, label, "skin") && most)
        snprintf(buf, n, "skin that changes like clothing (%u/%u costumes)", p->changed, p->n);
    else if ((sk_label_in(S.tax, label, "eye") || sk_label_in(S.tax, label, "mark")) && most)
        snprintf(buf, n, "an identity label that changes with the costume (%u/%u)", p->changed, p->n);
    else if ((sk_label_in(S.tax, label, "clothing") || sk_label_in(S.tax, label, "armor")) && !p->changed)
        snprintf(buf, n, "clothing no costume changes (skin? an emblem? %u compared)", p->n);
    else if (sk_label_in(S.tax, label, "body") && S.m.labels && S.m.labels->species.kind <= SK_HUMANOID)
        snprintf(buf, n, "a body label on a human");
    return buf;
}

void hue_strip(const char *id, const f32 lab0[3], const SkProfile *p, f32 width)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 o = ImGui::GetCursorScreenPos();
    f32 h = 14.0F;
    f32 C0 = sk_chroma(lab0[1], lab0[2]), h0 = sk_hue(lab0[1], lab0[2]);
    f32 C = C0 > 0.08F ? C0 : 0.08F;
    const int segs = 72;
    for (int i = 0; i < segs; i++) {
        f32 off = -180.0F + 360.0F * (i + 0.5F) / segs;
        f32 hh = (h0 + off) * 3.14159265F / 180.0F;
        f32 lab[3] = { lab0[0] < 0.35F ? 0.55F : lab0[0], C * cosf(hh), C * sinf(hh) };
        u8 c[3];
        lab_to_u32(lab, c);
        dl->AddRectFilled(ImVec2(o.x + width * i / segs, o.y), ImVec2(o.x + width * (i + 1) / segs + 1, o.y + h), IM_COL32(c[0], c[1], c[2], 255));
    }
    if (p->changed && C0 >= 0.03F) {
        f32 a = o.x + width * (p->hmin * 2.0F + 180.0F) / 360.0F, b = o.x + width * (p->hmax * 2.0F + 180.0F) / 360.0F;
        dl->AddRect(ImVec2(a - 1, o.y - 2), ImVec2(b + 1, o.y + h + 2), IM_COL32(255, 255, 255, 255), 0, 0, 2.0F);
    }
    dl->AddLine(ImVec2(o.x + width * 0.5F, o.y - 3), ImVec2(o.x + width * 0.5F, o.y + h + 3), IM_COL32(0, 0, 0, 255), 2.0F);
    ImGui::InvisibleButton(id, ImVec2(width, h));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("hue offsets from costume 0 (the black line), -180..+180 degrees; the box: the changed costumes' range%s",
                          C0 < 0.03F ? " (a neutral: no hue measured)" : "");
}

void profile_rows(const char *what, const f32 lab0[3], const SkProfile *p, f32 width)
{
    ImGui::PushID(what);
    if (!p->n) {
        ImGui::TextDisabled("%s: no costumes compared", what);
        ImGui::PopID();
        return;
    }
    f32 rate = (f32)p->changed / (f32)p->n;
    char ov[64];
    snprintf(ov, sizeof ov, "%s: changed %u/%u", what, p->changed, p->n);
    ImGui::ProgressBar(rate, ImVec2(width, 0), ov);
    hue_strip("hue", lab0, p, width);
    ImGui::Text("shift typical %.2f  max %.2f  exotic %u  chroma %.2f..%.2f", p->de_med / 256.0, p->de_max / 256.0, p->exotic, p->cmin / 512.0,
                p->cmax / 512.0);
    ImGui::PopID();
}

MeshTarget *s_thumb[3];

void thumbs(const SkLabelProfile *lp, f32 width)
{
    if (!S.env.models) return;
    const u32 tw = 220, th = 300;
    (void)width;
    f32 w = (ImGui::GetContentRegionAvail().x - 2.0F * ImGui::GetStyle().ItemSpacing.x) / 3.0F - 1.0F, h = w * th / tw;
    s32 i = 0;
    for (int s = 0; s < 3; s++) {
        if (lp->top[s] < 0 || lp->top[s] >= 1000) continue;   // (official costumes only: the cache's)
        if (!s_thumb[i]) s_thumb[i] = mesh_target_create(tw, th);
        if (!s_thumb[i]) continue;
        mesh_target_begin(s_thumb[i], 0.10F, 0.10F, 0.12F);
        if (!S.be->draw_cached(S.env.models, S.m.fighter, lp->top[s], 0.0F, 0.0F, -(s32)tw * 4 / 5, -(s32)th * 3 / 4, (s32)tw * 13 / 5, (s32)th * 13 / 5))
            S.grid_pending = true;
        mesh_target_end(s_thumb[i]);
        if (i) ImGui::SameLine();
        ImGui::BeginGroup();
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(26, 26, 31, 255));
        ImGui::Image(tex_id(mesh_target_native(s_thumb[i])), ImVec2(w, h), ImVec2(0, 1), ImVec2(1, 0));
        ImGui::Text("c%02d", lp->top[s]);   // (two short lines: the caption never widens the thumbnail's column)
        ImGui::TextDisabled("%.2f", lp->top_de[s] / 256.0);
        ImGui::EndGroup();
        i++;
    }
    if (!i) ImGui::TextDisabled("(no official costume differs)");
}

void profile_panel(f32 width)
{
    const SkLabels *l = S.m.labels;
    Cell c;
    bool have = false;
    if (S.hover_ok) c = S.hover, have = true;
    else if (S.nsel) c = S.sel[0], have = true;
    if (!have || !l) {
        ImGui::TextDisabled("hover or select a region for its profile");
        return;
    }
    const SkCellTex &ct = S.cells.t[c.k];
    u32 ci = SK_CELL(c.island, c.cluster < 0 ? 0 : c.cluster);
    if (ci >= ct.ncells) return;
    u8 eff = ct.eff[ci], r = ct.region[ci];
    f32 cw = width / 3.0F - 12.0F;
    if (!ImGui::BeginTable("prof", 3, ImGuiTableFlags_BordersInnerV)) return;
    ImGui::TableNextColumn();
    static const char *const kSrc[4] = { "auto", "override, saved", "override", "override removed: auto after a save" };
    ImGui::Text("%s  island %d%s", l->tex[c.k].name, (int)c.island, c.cluster < 0 ? " (whole)" : "");
    if (c.cluster >= 0) ImGui::Text("cluster %d  %u texels", (int)c.cluster, ct.area[ci]);
    ImGui::ColorButton("##lc", ImGui::ColorConvertU32ToFloat4(label_col(S.tax, eff)), ImGuiColorEditFlags_NoTooltip, ImVec2(14, 14));
    ImGui::SameLine();
    ImGui::Text("%s  (%s)", eff ? sk_label_name(S.tax, eff) : "(none)", kSrc[ct.src[ci] & 3]);
    if (ct.mesh[c.island]) ImGui::TextDisabled("mesh %s\nmaterial %s", ct.mesh[c.island], ct.mat[c.island] ? ct.mat[c.island] : "-");
    char buf[160];
    const SkRegion *g = r && r <= l->nreg ? &l->reg[r] : NULL;
    if (g) {
        static const char *const kZone[SK_NZONES] = { "-", "head", "torso", "arm", "hand", "leg", "foot", "tail", "wing", "cape", "prop" };
        ImGui::TextDisabled("region %u: %s, zone %s%s", r, sk_label_name(S.tax, g->label), g->zone < SK_NZONES ? kZone[g->zone] : "?",
                            g->flags & SK_REG_MERGED ? ", merged" : "");
        ImGui::TextDisabled("L %.2f C %.3f h %.0f", (double)g->lab[0], (double)sk_chroma(g->lab[1], g->lab[2]), (double)sk_hue(g->lab[1], g->lab[2]));
        ImGui::SeparatorText("this region");
        profile_rows("official", g->lab, &g->off, cw);
        profile_rows("mods", g->lab, &g->mod, cw);
        if (suspicious(eff, &g->off, buf, sizeof buf)[0]) ImGui::TextColored(ImVec4(1, 0.55F, 0.2F, 1), "suspicious: %s", buf);
    }
    ImGui::TableNextColumn();
    const SkLabelProfile *lp = g && g->label && g->label < SK_MAX_LABELS ? &l->lp[g->label] : NULL;
    if (lp) {
        char hdr[80];
        snprintf(hdr, sizeof hdr, "the fighter's %s", sk_label_name(S.tax, g->label));
        ImGui::SeparatorText(hdr);
        u32 nr = 0;
        for (u32 q = 1; q <= l->nreg; q++) nr += l->reg[q].label == g->label;
        ImGui::TextDisabled("%u region(s), %u texels", nr, lp->area);
        profile_rows("official", g->lab, &lp->off, cw);
        profile_rows("mods", g->lab, &lp->mod, cw);
        if (suspicious(g->label, &lp->off, buf, sizeof buf)[0]) ImGui::TextColored(ImVec4(1, 0.55F, 0.2F, 1), "suspicious: %s", buf);
    }
    ImGui::TableNextColumn();
    if (lp) {
        ImGui::SeparatorText("most different costumes");
        thumbs(lp, cw);
    }
    ImGui::EndTable();
}

// --- panels -----------------------------------------------------------------------------------------------------

// Switch the studio to another game's backend (its fighters, review file and overrides folder).
void switch_game(const StudioBackend *be, const char *fighter, s32 costume)
{
    if (!be || S.job) return;
    model_detach();
    S.be = be;
    S.nf = 0, S.cur = -1, S.ncos = 0, S.cur_map = -1, S.nsel = 0;
    if (!S.be->available()) {
        snprintf(S.status, sizeof S.status, "%s isn't open: the studio needs its game data", S.be->label);
        return;
    }
    S.nf = S.be->fighters(S.names, MAX_FIGHTERS);
    for (s32 i = 0; i < S.nf; i++) S.be->display(S.env.manifest, S.names[i], S.disp[i], sizeof S.disp[i]);
    S.rev_loaded = sk_review_load(&S.rev, S.be->game);
    s32 want = 0;
    for (s32 i = 0; i < S.nf; i++)
        if (fighter && !strcmp(S.names[i], fighter)) want = i;
    if (S.nf) select_fighter(want, costume);
}

void fighter_panel(f32 h)
{
    ImGui::BeginChild("fighters", ImVec2(0, h), ImGuiChildFlags_Borders);
    {   // the game
        const StudioBackend *bes[8];
        s32 nb = studio_backends(bes, 8);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##game", S.be ? S.be->label : "-")) {
            for (s32 i = 0; i < nb; i++) {
                bool avail = bes[i]->available();
                char lb[64];
                snprintf(lb, sizeof lb, "%s%s", bes[i]->label, avail ? "" : " (not open)");
                if (ImGui::Selectable(lb, bes[i] == S.be, avail ? 0 : ImGuiSelectableFlags_Disabled) && bes[i] != S.be) switch_game(bes[i], NULL, 0);
            }
            ImGui::EndCombo();
        }
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##search", "search fighters", S.search, sizeof S.search);
    ImGui::BeginChild("flist", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 4.2F));
    for (s32 i = 0; i < S.nf; i++) {
        if (!icontains(S.disp[i], S.search) && !icontains(S.names[i], S.search)) continue;
        u8 st = S.rev_loaded ? sk_review_get(&S.rev, S.names[i]) : 0;
        char lb[128];
        snprintf(lb, sizeof lb, "%s %s##f%d", st == SK_REVIEW_OK ? "[ok] " : st == SK_REVIEW_FIX ? "[fix]" : "     ", S.disp[i], (int)i);
        if (st) ImGui::PushStyleColor(ImGuiCol_Text, st == SK_REVIEW_OK ? ImVec4(0.5F, 0.9F, 0.5F, 1) : ImVec4(1, 0.6F, 0.3F, 1));
        if (ImGui::Selectable(lb, i == S.cur)) select_fighter(i, 0);
        if (st) ImGui::PopStyleColor();
        if (i == S.cur && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
    }
    ImGui::EndChild();
    // the costume
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##costume", S.ncos ? S.cos[S.cur_cos].label : "-")) {
        for (s32 i = 0; i < S.ncos; i++)
            if (ImGui::Selectable(S.cos[i].label, i == S.cur_cos)) {
                S.cur_cos = i;
                request_load(S.names[S.cur], &S.cos[i], false);
            }
        ImGui::EndCombo();
    }
    // the motion
    if (S.have) {
        char nm[64];
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##motion", S.motion >= 0 ? S.be->motion_name(&S.m, S.motion, nm, sizeof nm) : "(rest)", ImGuiComboFlags_HeightLarge)) {
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##ms", "filter", S.motion_search, sizeof S.motion_search);
            for (s32 i = 0; i < S.m.nmotions; i++) {
                S.be->motion_name(&S.m, i, nm, sizeof nm);
                if (!icontains(nm, S.motion_search)) continue;
                if (ImGui::Selectable(nm, i == S.motion)) S.motion = i, S.frame = 0;
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button(S.playing ? "pause" : "play")) S.playing = !S.playing;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##frame", &S.frame, 0.0F, S.mlen > 0 ? S.mlen : 1.0F, "frame %.0f");
    }
    ImGui::EndChild();
}

void eye_overlay(ImDrawList *dl, ImVec2 p0, ImVec2 size, u32 pw, u32 ph);
void suit_overlay(ImDrawList *dl, ImVec2 p0, ImVec2 size, u32 pw, u32 ph);

void view_panel(f32 w, f32 h, bool theme, bool eyeline = false)
{
    ImGui::BeginChild(eyeline ? "view3de" : theme ? "view3dt" : "view3d", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImVec2 avail = ImGui::GetContentRegionAvail();
    f32 sc = ImGui::GetIO().DisplayFramebufferScale.x;
    u32 pw = (u32)(avail.x * sc), ph = (u32)(avail.y * sc);
    if (pw < 16 || ph < 16) {
        ImGui::EndChild();
        return;
    }
    if (!S.vt || S.vw != pw || S.vh != ph) {
        mesh_target_destroy(S.vt);
        S.vt = mesh_target_create(pw, ph);
        S.vw = pw, S.vh = ph;
    }
    if (!S.vt) {
        ImGui::EndChild();
        return;
    }
    draw_model(S.vt, pw, ph, theme, eyeline);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + avail.x, p0.y + avail.y), IM_COL32(33, 36, 43, 255));
    dl->AddImage(tex_id(mesh_target_native(S.vt)), p0, ImVec2(p0.x + avail.x, p0.y + avail.y), ImVec2(0, 1), ImVec2(1, 0));
    ImGui::InvisibleButton("vp", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    bool hov = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    ImGuiIO &io = ImGui::GetIO();
    static bool dragged;
    if (ImGui::IsItemActivated()) dragged = false;
    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0F)) {
        S.yaw -= io.MouseDelta.x * 0.01F, S.pitch += io.MouseDelta.y * 0.01F;
        S.pitch = S.pitch < -1.5F ? -1.5F : S.pitch > 1.5F ? 1.5F : S.pitch;
        dragged = true;
    }
    if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle))) {
        Cam c = camera(pw, ph);
        f32 k = S.dist * 2.0F * tanf(S.fov * 0.5F * 3.14159265F / 180.0F) / avail.y;
        S.target = add(S.target, add(mul(c.right, -io.MouseDelta.x * k), mul(c.up, io.MouseDelta.y * k)));
        dragged = true;
    }
    if (hov && io.MouseWheel != 0.0F) S.dist *= powf(0.88F, io.MouseWheel);
    // picking (the painter)
    if (!theme && !eyeline && hov && S.have) {
        ImVec2 m = io.MousePos;
        f32 nx = (m.x - p0.x) / avail.x * 2.0F - 1.0F, ny = 1.0F - (m.y - p0.y) / avail.y * 2.0F;
        Cell c;
        bool ok = pick(nx, ny, pw, ph, &c);
        set_hover(ok, c);
        if (ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !dragged) {
            if (ok) {
                sel_toggle(c, io.KeyShift);
                if (c.k != S.cur_map) S.cur_map = c.k;
            } else if (!io.KeyShift) {
                sel_clear();
            }
        }
    }
    if (eyeline && S.tab == TAB_SUIT) suit_overlay(dl, p0, avail, pw, ph);
    else if (eyeline) eye_overlay(dl, p0, avail, pw, ph);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + 6, p0.y + 4));
    ImGui::TextDisabled("drag: orbit   right-drag: pan   wheel: zoom   F: frame%s", theme || eyeline ? "" : "   click: select (shift: add, I: islands)");
    ImGui::EndChild();
}

void uv_panel(f32 w, f32 h)
{
    ImGui::BeginChild("uv", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const SkLabels *l = S.m.labels;
    if (!S.have || !l || !l->ntex) {
        ImGui::TextDisabled(S.have ? "no labels for this fighter" : "loading...");
        ImGui::EndChild();
        return;
    }
    char nm[160];
    snprintf(nm, sizeof nm, "%s (%ux%u, %u islands)", S.cur_map >= 0 ? l->tex[S.cur_map].name : "-", S.cur_map >= 0 ? l->tex[S.cur_map].w : 0,
             S.cur_map >= 0 ? l->tex[S.cur_map].h : 0, S.cur_map >= 0 ? l->tex[S.cur_map].nislands : 0);
    ImGui::SetNextItemWidth(w * 0.62F);
    if (ImGui::BeginCombo("##tex", nm)) {
        for (u32 k = 0; k < l->ntex; k++) {
            snprintf(nm, sizeof nm, "%s%s##t%u", l->tex[k].name,
                     S.mv[k].nflat ? " (flat colour)" : S.mv[k].tex < 0 ? " (not in this costume)" : "", k);
            if (ImGui::Selectable(nm, (s32)k == S.cur_map)) S.cur_map = (s32)k, S.uv_zoom = 1, S.uv_pan = ImVec2(0, 0);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("lasso (L)", &S.lasso_mode)) S.lassoing = false;
    ImGui::SameLine();
    ImGui::Checkbox("islands (I)", &S.island_mode);
    if (S.cur_map >= 0 && S.mv[S.cur_map].nflat) {   // a flat colour source: no atlas, one cell
        const SkCellTex &ct = S.cells.t[S.cur_map];
        u8 lab = SK_CELL(1, 0) < ct.ncells ? ct.eff[SK_CELL(1, 0)] : 0;
        ImGui::TextWrapped("%s: a flat colour source (a material colour, a palette's constant or vertex colours) of %u draws. "
                           "Click it on the model, or select it here.", l->tex[S.cur_map].name, S.mv[S.cur_map].nflat);
        ImGui::Text("label: %s", lab ? sk_label_name(S.tax, lab) : "-");
        if (ImGui::Button("select it")) sel_toggle(Cell{ S.cur_map, 1, (s16)-1 }, ImGui::GetIO().KeyShift);
        ImGui::EndChild();
        return;
    }
    if (S.cur_map < 0 || S.mv[S.cur_map].tex < 0 || !S.mv[S.cur_map].atlas) {
        ImGui::TextDisabled("this costume doesn't draw that texture");
        ImGui::EndChild();
        return;
    }
    const SkTexMap *mp = &l->tex[S.cur_map];
    MapView &mv = S.mv[S.cur_map];
    if (mv.dirty || !mv.ov) {   // (the 3D view's pass rebuilds the dirty ones first; this is the rest)
        build_ids((u32)S.cur_map);
        if (!mv.ov) {
            RmImage im = { mp->w, mp->h, mv.ovpx };
            mv.ov = mesh_image_upload(&im, false, false);
        } else {
            mesh_image_update(mv.ov, mv.ovpx, mp->w, mp->h);
        }
        for (u32 t = 0; t < S.m.rm->nt; t++)
            if (S.tex2map[t] == S.cur_map && !S.gpu_mode_theme) mesh_set_regions(S.gpu, (s32)t, mv.ids, mp->w, mp->h);
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 o = ImGui::GetCursorScreenPos();
    f32 aspect = (f32)mp->w / (f32)mp->h;
    f32 side = avail.x / aspect < avail.y ? avail.x : avail.y * aspect;
    ImVec2 size(side * S.uv_zoom, side / aspect * S.uv_zoom);
    ImVec2 at(o.x + (avail.x - side) * 0.5F + S.uv_pan.x, o.y + (avail.y - side / aspect) * 0.5F + S.uv_pan.y);
    ImGui::InvisibleButton("uvarea", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    bool hov = ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(o, ImVec2(o.x + avail.x, o.y + avail.y), true);
    dl->AddRectFilled(o, ImVec2(o.x + avail.x, o.y + avail.y), IM_COL32(20, 20, 24, 255));
    dl->AddImage(tex_id(mesh_image_native(mv.atlas)), at, ImVec2(at.x + size.x, at.y + size.y));
    dl->AddImage(tex_id(mesh_image_native(mv.ov)), at, ImVec2(at.x + size.x, at.y + size.y));
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 m = io.MousePos;
    f32 u = (m.x - at.x) / size.x, v = (m.y - at.y) / size.y;
    if (hov) {
        if (io.MouseWheel != 0.0F) {
            f32 z0 = S.uv_zoom;
            S.uv_zoom = fminf(32.0F, fmaxf(0.25F, S.uv_zoom * powf(1.2F, io.MouseWheel)));
            // zoom about the mouse
            S.uv_pan.x -= (m.x - at.x) * (S.uv_zoom / z0 - 1.0F), S.uv_pan.y -= (m.y - at.y) * (S.uv_zoom / z0 - 1.0F);
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle))
            S.uv_pan.x += io.MouseDelta.x, S.uv_pan.y += io.MouseDelta.y;
        Cell c{};
        u16 is;
        u8 cl;
        bool ok = u >= 0 && u < 1 && v >= 0 && v < 1 && sk_cell_at(l, (u32)S.cur_map, (u32)(u * mp->w), (u32)(v * mp->h), &is, &cl);
        if (ok) c = Cell{ S.cur_map, (s16)is, S.island_mode ? (s16)-1 : (s16)cl };
        set_hover(ok, c);
        if (S.lasso_mode) {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) S.lassoing = true, S.lasso.clear();
            if (S.lassoing && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                ImVec2 q(u, v);
                if (!S.lasso.Size || fabsf(S.lasso.back().x - q.x) + fabsf(S.lasso.back().y - q.y) > 0.002F) S.lasso.push_back(q);
            }
        } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (ok) sel_toggle(c, io.KeyShift);
            else if (!io.KeyShift) sel_clear();
        }
    }
    if (S.lassoing && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        S.lassoing = false;
        lasso_select(io.KeyShift);
        S.lasso.clear();
    }
    if (S.lasso.Size > 1)
        for (int i = 1; i < S.lasso.Size; i++)
            dl->AddLine(ImVec2(at.x + S.lasso[i - 1].x * size.x, at.y + S.lasso[i - 1].y * size.y),
                        ImVec2(at.x + S.lasso[i].x * size.x, at.y + S.lasso[i].y * size.y), IM_COL32(255, 230, 60, 255), 2.0F);
    dl->PopClipRect();
    if (hov && S.hover_ok && S.hover.k == S.cur_map) {
        const SkCellTex &ct = S.cells.t[S.cur_map];
        u32 ci = SK_CELL(S.hover.island, S.hover.cluster < 0 ? 0 : S.hover.cluster);
        if (ci < ct.ncells) ImGui::SetTooltip("island %d cluster %d: %s", (int)S.hover.island, (int)S.hover.cluster, sk_label_name(S.tax, ct.eff[ci]));
    }
    ImGui::EndChild();
}

void palette(f32 h)
{
    ImGui::SeparatorText("labels");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##pal", "search labels", S.pal_search, sizeof S.pal_search);
    ImGui::BeginChild("palette", ImVec2(0, h), ImGuiChildFlags_Borders);
    const char *group = "";
    for (s32 id = 1; id < S.tax->n; id++) {
        const SkLabelDef *d = &S.tax->l[id];
        if (!icontains(d->name, S.pal_search)) continue;
        if (strcmp(group, d->group)) {
            group = d->group;
            ImGui::TextDisabled("%s", group);
        }
        ImGui::PushID(id);
        ImGui::ColorButton("##c", ImGui::ColorConvertU32ToFloat4(label_col(S.tax, (u8)id)), ImGuiColorEditFlags_NoTooltip, ImVec2(12, 12));
        ImGui::SameLine();
        char key[8] = "";
        for (int q = 0; q < 10; q++)
            if (!strcmp(kQuick[q], d->name)) snprintf(key, sizeof key, q ? " [%d]" : " [shift+%d]", q);
        char lb[64];
        snprintf(lb, sizeof lb, "%s%s%s", d->name, d->identity ? " (kept)" : "", key);
        if (ImGui::Selectable(lb, S.brush == id)) {
            S.brush = (u8)id;
            assign((u8)id);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void species_row()
{
    const SkLabels *l = S.m.labels;
    SkSpecies sp = S.doc.has_species ? S.doc.species : l ? l->species : SkSpecies{ SK_HUMAN, true, 0 };
    bool ch = false;
    bool own = S.doc.has_species;
    if (ImGui::Checkbox("species override", &own)) {
        S.doc.has_species = own;
        if (own) S.doc.species = sp;
        ch = true;
    }
    ImGui::BeginDisabled(!own);
    int kind = sp.kind;
    ImGui::SetNextItemWidth(110);
    ImGui::SameLine();
    if (ImGui::Combo("##sp", &kind, "human\0humanoid\0creature\0robot\0object\0")) sp.kind = (u8)kind, ch = true;
    ImGui::SameLine();
    bool skin = sp.skin;
    if (ImGui::Checkbox("+skin", &skin)) sp.skin = skin, ch = true;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##body", sp.body ? sk_label_name(S.tax, sp.body) : "body.main")) {
        for (s32 id = 1; id < S.tax->n; id++) {
            if (!sk_label_in(S.tax, (u8)id, "body")) continue;
            if (ImGui::Selectable(S.tax->l[id].name, sp.body == id)) sp.body = (u8)id, ch = true;
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (ch) {
        if (S.doc.has_species) {
            if (sp.kind <= SK_HUMANOID) sp.skin = true;
            S.doc.species = sp;
        }
        edit_commit();
    }
}

void selection_panel()
{
    ImGui::SeparatorText("selection");
    if (!S.nsel) ImGui::TextDisabled("nothing selected: click a region (shift adds; I selects whole islands; L lasso)");
    else ImGui::Text("%d region(s) selected", (int)S.nsel);
    ImGui::SameLine();
    if (ImGui::SmallButton("clear (Esc)")) sel_clear();
    ImGui::BeginDisabled(!S.nsel);
    if (ImGui::Button("auto (0 / Del): drop overrides")) assign(0);
    ImGui::EndDisabled();
    // the focus cell's texture, mesh and material
    Cell c;
    bool have = S.nsel ? (c = S.sel[0], true) : S.hover_ok ? (c = S.hover, true) : false;
    if (have && S.m.labels) {
        const SkCellTex &ct = S.cells.t[c.k];
        const char *tex = S.m.labels->tex[c.k].name, *mesh = ct.mesh[c.island], *mat = ct.mat[c.island];
        char b[200];
        ImGui::TextDisabled("apply %s to the whole:", S.brush ? sk_label_name(S.tax, S.brush) : "(pick a label)");
        ImGui::BeginDisabled(!S.brush);
        snprintf(b, sizeof b, "texture %s", tex);
        if (ImGui::Button(b)) assign_kind(SK_OV_TEXTURE, tex, S.brush);
        if (mesh) {
            snprintf(b, sizeof b, "mesh %s", mesh);
            if (ImGui::Button(b)) assign_kind(SK_OV_MESH, mesh, S.brush);
        }
        if (mat) {
            snprintf(b, sizeof b, "material %s", mat);
            if (ImGui::Button(b)) assign_kind(SK_OV_MATERIAL, mat, S.brush);
        }
        ImGui::EndDisabled();
    }
}

void doc_panel()
{
    bool dirty = !sk_edit_equal(&S.doc, &S.saved);
    ImGui::SeparatorText(dirty ? "overrides (unsaved)" : "overrides");
    ImGui::BeginDisabled(S.hist.cur <= 0);
    if (ImGui::Button("undo")) sk_hist_undo(&S.hist, &S.doc), doc_changed();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.hist.cur + 1 >= S.hist.n);
    if (ImGui::Button("redo")) sk_hist_redo(&S.hist, &S.doc), doc_changed();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty || S.job);
    if (ImGui::Button("save + relabel (Ctrl+S)")) save_doc();
    ImGui::EndDisabled();
    ImGui::BeginChild("entries", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 5.5F), ImGuiChildFlags_Borders);
    static const char *const kKind[4] = { "region", "mesh", "material", "texture" };
    s32 drop = -1;
    for (s32 i = 0; i < S.doc.n; i++) {
        const SkOverride *e = &S.doc.o[i];
        ImGui::PushID(i);
        if (ImGui::SmallButton("x")) drop = i;
        ImGui::SameLine();
        ImGui::ColorButton("##c", ImGui::ColorConvertU32ToFloat4(label_col(S.tax, e->label)), ImGuiColorEditFlags_NoTooltip, ImVec2(10, 10));
        ImGui::SameLine();
        if (e->kind == SK_OV_REGION)
            ImGui::Text("%s %s #%d%s%.0d -> %s", kKind[e->kind], e->name, (int)e->island, e->cluster >= 0 ? "." : "", e->cluster >= 0 ? (int)e->cluster : 0,
                        sk_label_name(S.tax, e->label));
        else
            ImGui::Text("%s %s -> %s", kKind[e->kind], e->name, sk_label_name(S.tax, e->label));
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (drop >= 0) {
        SkOverride e = S.doc.o[drop];
        sk_edit_set(&S.doc, e.kind, e.name, e.island, e.cluster, 0);
        edit_commit();
    }
}

void review_panel()
{
    s32 ok, fix;
    review_counts(&ok, &fix);
    ImGui::SeparatorText("review");
    ImGui::Text("%s: %d/%d reviewed (%d look right, %d to fix)", S.be->label, ok + fix, S.nf, ok, fix);
    ImGui::ProgressBar(S.nf ? (f32)(ok + fix) / (f32)S.nf : 0.0F, ImVec2(-1, 0));
    if (ImGui::Button("< prev (PgUp)")) review_step(-1, false);
    ImGui::SameLine();
    if (ImGui::Button("next (PgDn) >")) review_step(1, false);
    ImGui::SameLine();
    if (ImGui::Button("next unreviewed")) review_step(1, true);
    if (ImGui::Button("looks right (Enter)")) review_mark(SK_REVIEW_OK), review_step(1, true);
    ImGui::SameLine();
    if (ImGui::Button("fix (X)")) review_mark(SK_REVIEW_FIX);
    // the fighter's suspicious labels
    const SkLabels *l = S.m.labels;
    if (!l) return;
    char buf[160];
    for (u32 lb = 1; lb < SK_MAX_LABELS; lb++) {
        if (!l->lp[lb].area || !suspicious((u8)lb, &l->lp[lb].off, buf, sizeof buf)[0]) continue;
        ImGui::TextColored(ImVec4(1, 0.55F, 0.2F, 1), "%s: %s", sk_label_name(S.tax, (u8)lb), buf);
        ImGui::SameLine();
        ImGui::PushID((int)lb);
        if (ImGui::SmallButton("select")) {
            sel_clear();
            for (u32 k = 0; k < S.cells.ntex; k++)
                for (u32 ci = 0; ci < S.cells.t[k].ncells && S.nsel < MAX_SEL; ci++)
                    if (S.cells.t[k].area[ci] && S.cells.t[k].eff[ci] == lb)
                        S.sel[S.nsel++] = Cell{ (s32)k, (s16)(ci / SK_MAX_CLUSTERS), (s16)(ci % SK_MAX_CLUSTERS) }, mark_dirty_k((s32)k);
        }
        ImGui::PopID();
    }
}

void paint_keys()
{
    ImGuiIO &io = ImGui::GetIO();
    if (io.WantTextInput) return;
    bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        if (io.KeyShift ? sk_hist_redo(&S.hist, &S.doc) : sk_hist_undo(&S.hist, &S.doc)) doc_changed();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        if (sk_hist_redo(&S.hist, &S.doc)) doc_changed();
        return;
    }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        save_doc();
        return;
    }
    if (ctrl) return;
    for (int q = 0; q < 10; q++)
        if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_0 + q), false)) {
            u8 id = sk_label_id(S.tax, kQuick[q]);
            if (q == 6 && S.m.labels && S.m.labels->species.body) id = S.m.labels->species.body;   // the species' own body label
            if (q == 0 && !io.KeyShift) id = 0;   // 0: auto; shift+0: other.other
            if (id) S.brush = id;
            assign(id);
        }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) assign(0);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) sel_clear();
    if (ImGui::IsKeyPressed(ImGuiKey_O, false)) S.overlay = !S.overlay, doc_changed();
    if (ImGui::IsKeyPressed(ImGuiKey_L, false)) S.lasso_mode = !S.lasso_mode;
    if (ImGui::IsKeyPressed(ImGuiKey_I, false)) S.island_mode = !S.island_mode;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket, false) && S.m.labels && S.m.labels->ntex)
        S.cur_map = (S.cur_map + (s32)S.m.labels->ntex - 1) % (s32)S.m.labels->ntex;
    if (ImGui::IsKeyPressed(ImGuiKey_RightBracket, false) && S.m.labels && S.m.labels->ntex) S.cur_map = (S.cur_map + 1) % (s32)S.m.labels->ntex;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false)) review_step(-1, false);
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false)) review_step(1, false);
    if (S.review && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
        review_mark(SK_REVIEW_OK), review_step(1, true);
    if (S.review && ImGui::IsKeyPressed(ImGuiKey_X, false)) review_mark(SK_REVIEW_FIX);
}

void common_keys()
{
    ImGuiIO &io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyCtrl || io.KeySuper) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) S.playing = !S.playing;
    if (ImGui::IsKeyPressed(ImGuiKey_F, false) && S.have) frame_camera();
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false) && S.tab != TAB_PROP) S.tab = S.tab == TAB_PAINT ? TAB_THEME : TAB_PAINT;
}

// --- the theme editor ------------------------------------------------------------------------------------------

void scan_dir(const char *dir, bool sample)
{
    DIR *d = dir && dir[0] ? opendir(dir) : NULL;
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && S.nthemes < MAX_THEMES) {
        if (e->d_name[0] == '.') continue;
        ThemeEntry &t = S.themes[S.nthemes];
        snprintf(t.dir, sizeof t.dir, "%s/%s", dir, e->d_name);
        char p[700];
        snprintf(p, sizeof p, "%s/theme.toml", t.dir);
        char *text = read_text(p);
        if (!text) continue;
        ThemeDef *def = (ThemeDef *)malloc(sizeof(ThemeDef));
        char err[160];
        if (theme_parse(def, text, err, sizeof err) == 0) snprintf(t.name, sizeof t.name, "%s", def->name);
        else snprintf(t.name, sizeof t.name, "%s (doesn't parse)", e->d_name);
        free(def), free(text);
        t.sample = sample;
        bool dup = false;
        for (s32 i = 0; i < S.nthemes && !dup; i++) dup = !strcmp(S.themes[i].dir, t.dir);
        if (!dup) S.nthemes++;
    }
    closedir(d);
}

void scan_themes()
{
    S.nthemes = 0;
    if (S.args.theme) {   // --studio-theme DIR: a folder of its own
        char parent[600];
        snprintf(parent, sizeof parent, "%s", S.args.theme);
        char *sl = strrchr(parent, '/');
        if (sl) {
            *sl = 0;
            s32 before = S.nthemes;
            scan_dir(parent, false);
            // keep only that one from its parent
            for (s32 i = before; i < S.nthemes; i++)
                if (strcmp(S.themes[i].dir, S.args.theme)) S.themes[i] = S.themes[--S.nthemes], i--;
        }
    }
    scan_dir(S.env.themes_user_dir, false);
    scan_dir(S.env.themes_sample_dir, true);
}

void tundo_push()
{
    if (S.tundo_cur + 1 < S.ntundo) S.ntundo = S.tundo_cur + 1;
    if (S.ntundo == 64) {
        memmove(S.tundo[0], S.tundo[1], sizeof S.tundo[0] * 63), memmove(S.tundo_n, S.tundo_n + 1, sizeof S.tundo_n[0] * 63);
        memmove(S.tundo_o[0], S.tundo_o[1], sizeof S.tundo_o[0] * 63);
        S.ntundo--;
    }
    memcpy(S.tundo[S.ntundo], S.rules, sizeof S.rules), S.tundo_n[S.ntundo] = S.nrules;
    memcpy(S.tundo_o[S.ntundo], S.orig_idx, sizeof S.orig_idx);
    S.tundo_cur = S.ntundo++;
}

void tundo_go(s32 to)
{
    if (to < 0 || to >= S.ntundo) return;
    S.tundo_cur = to;
    memcpy(S.rules, S.tundo[to], sizeof S.rules), S.nrules = S.tundo_n[to];
    memcpy(S.orig_idx, S.tundo_o[to], sizeof S.orig_idx);
    if (S.sel_rule >= S.nrules) S.sel_rule = S.nrules - 1;
    S.theme_dirty = true;
}

void theme_open(s32 i)
{
    if (i < 0 || i >= S.nthemes) return;
    char p[700];
    snprintf(p, sizeof p, "%s/theme.toml", S.themes[i].dir);
    char *text = read_text(p);
    if (!text) {
        snprintf(S.status, sizeof S.status, "can't read %s", p);
        return;
    }
    ThemeDef *def = (ThemeDef *)malloc(sizeof(ThemeDef));
    char err[200];
    if (theme_parse(def, text, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "%s: %s", p, err);
        free(def), free(text);
        return;
    }
    free(S.theme_text), free(S.theme_orig);
    S.theme_text = text, S.theme_orig = def;
    S.cur_theme = i;
    S.nrules = def->ncostume;
    memcpy(S.rules, def->costume, sizeof(ThemeCostume) * (size_t)def->ncostume);
    for (s32 k = 0; k < THEME_MAX_COSTUME; k++) S.orig_idx[k] = k < S.nrules ? k : -1;
    S.sel_rule = S.nrules ? 0 : -1;
    S.theme_dirty = false;
    S.ntundo = 0, S.tundo_cur = -1;
    tundo_push();
    if (S.tab == TAB_THEME) snprintf(S.status, sizeof S.status, "opened %s", p);
}

bool rule_valid(const ThemeCostume *c, char *why, size_t n)
{
    why[0] = 0;
    if (!c->ntargets) return snprintf(why, n, "no targets"), false;
    f32 lab[3];
    if (!sk_parse_hex(c->color, lab)) return snprintf(why, n, "colour"), false;
    for (s32 k = 0; k < c->ntargets + c->nexclude; k++) {
        const char *tag = k < c->ntargets ? c->targets[k] : c->exclude[k - c->ntargets];
        if (!sk_tags(S.tax, &tag, 1, NULL, NULL, 0)) return snprintf(why, n, "unknown tag \"%s\"", tag), false;
    }
    return true;
}

void theme_save()
{
    if (S.cur_theme < 0 || !S.theme_text) return;
    char *out = theme_costume_rewrite(S.theme_text, S.rules, S.orig_idx, S.nrules);
    ThemeDef *def = (ThemeDef *)malloc(sizeof(ThemeDef));
    char err[256];
    if (theme_parse(def, out, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "not saved: the theme wouldn't parse: %s", err);
        free(def), free(out);
        return;
    }
    free(def);
    char p[700];
    snprintf(p, sizeof p, "%s/theme.toml", S.themes[S.cur_theme].dir);
    if (!write_text(p, out, err, sizeof err)) {
        snprintf(S.status, sizeof S.status, "save failed: %s", err);
        free(out);
        return;
    }
    free(out);
    s32 cur = S.cur_theme;
    theme_open(cur);
    snprintf(S.status, sizeof S.status, "saved %s", p);
}

void theme_new()
{
    if (!S.new_name[0] || !S.env.themes_user_dir) return;
    char slug[64];
    size_t k = 0;
    for (const char *p = S.new_name; *p && k + 1 < sizeof slug; p++) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        slug[k++] = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : '_';
    }
    slug[k] = 0;
    char dir[700], p[760], err[256];
    snprintf(dir, sizeof dir, "%s/%s", S.env.themes_user_dir, slug);
    if (DIR *d = opendir(dir)) {   // (portable: mkdir's signature differs on Windows)
        closedir(d);
        snprintf(S.status, sizeof S.status, "%s exists already", dir);
        return;
    }
    sm_cache_mkdirs(dir);
    char *text = theme_new_text(S.new_name, S.rules, S.nrules);
    snprintf(p, sizeof p, "%s/theme.toml", dir);
    bool ok = write_text(p, text, err, sizeof err);
    free(text);
    if (!ok) {
        snprintf(S.status, sizeof S.status, "%s", err);
        return;
    }
    scan_themes();
    for (s32 i = 0; i < S.nthemes; i++)
        if (!strcmp(S.themes[i].dir, dir)) theme_open(i);
    snprintf(S.status, sizeof S.status, "created %s", p);
}

// A tag list with the picker. Returns true when it changed.
bool tag_editor(const char *id, char tags[][24], s32 *n)
{
    bool ch = false;
    ImGui::PushID(id);
    s32 drop = -1;
    for (s32 i = 0; i < *n; i++) {
        const char *tg = tags[i];
        bool known = sk_tags(S.tax, &tg, 1, NULL, NULL, 0) != 0;
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        if (!known) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7F, 0.15F, 0.15F, 1));
        char lb[48];
        snprintf(lb, sizeof lb, "%s  x", tags[i]);
        if (ImGui::SmallButton(lb)) drop = i;
        if (!known) {
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("not in data/skins/labels.toml: ignored");
        }
        ImGui::PopID();
    }
    if (*n) ImGui::SameLine();
    if (*n < THEME_COSTUME_TAGS && ImGui::SmallButton("+")) ImGui::OpenPopup("pick"), S.tag_search[0] = 0;
    if (ImGui::BeginPopup("pick")) {
        ImGui::SetNextItemWidth(220);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##ts", "tag", S.tag_search, sizeof S.tag_search);
        const char *pick = NULL;
        static char custom[24];
        if (S.tag_search[0]) {   // the typed tag as is (its own id: it may read the same as a group or label row)
            ImGui::PushID("typed");
            if (ImGui::Selectable(S.tag_search)) snprintf(custom, sizeof custom, "%s", S.tag_search), pick = custom;
            ImGui::PopID();
        }
        ImGui::Separator();
        ImGui::BeginChild("tags", ImVec2(260, 300));
        const char *group = "";
        for (s32 lid = 1; lid < S.tax->n; lid++) {
            const SkLabelDef *d = &S.tax->l[lid];
            if (strcmp(group, d->group)) {
                group = d->group;
                static char g1[24], g2[24];
                snprintf(g1, sizeof g1, "%s", group), snprintf(g2, sizeof g2, "%s.*", group);
                ImGui::PushID("group"), ImGui::PushID(lid);   // a group row's ids never meet a label row's
                if (icontains(g1, S.tag_search) && ImGui::Selectable(g1)) snprintf(custom, sizeof custom, "%s", g1), pick = custom;
                ImGui::SameLine(110);
                if (icontains(g2, S.tag_search) && ImGui::Selectable(g2)) snprintf(custom, sizeof custom, "%s", g2), pick = custom;
                ImGui::PopID(), ImGui::PopID();
            }
            if (!icontains(d->name, S.tag_search)) continue;
            ImGui::Indent();
            ImGui::PushID("label"), ImGui::PushID(lid);
            if (ImGui::Selectable(d->name)) snprintf(custom, sizeof custom, "%s", d->name), pick = custom;
            ImGui::PopID(), ImGui::PopID();
            ImGui::Unindent();
        }
        ImGui::EndChild();
        if (pick) {
            snprintf(tags[(*n)++], 24, "%s", pick);
            ch = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (drop >= 0) {
        for (s32 i = drop; i + 1 < *n; i++) memcpy(tags[i], tags[i + 1], 24);
        (*n)--;
        ch = true;
    }
    ImGui::PopID();
    return ch;
}

void rules_panel(f32 h)
{
    ImGui::SeparatorText("theme");
    ImGui::SetNextItemWidth(-60);
    char cur[700];
    snprintf(cur, sizeof cur, "%s", S.cur_theme >= 0 ? S.themes[S.cur_theme].name : "(open a theme)");
    if (ImGui::BeginCombo("##themes", cur)) {
        for (s32 i = 0; i < S.nthemes; i++) {
            char lb[700];
            snprintf(lb, sizeof lb, "%s%s##th%d", S.themes[i].name, S.themes[i].sample ? "  (sample)" : "", (int)i);
            if (ImGui::Selectable(lb, i == S.cur_theme)) theme_open(i);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", S.themes[i].dir);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("rescan")) scan_themes();
    if (S.cur_theme >= 0) ImGui::TextDisabled("%s", S.themes[S.cur_theme].dir);
    ImGui::BeginDisabled(S.cur_theme < 0 || !S.theme_dirty);
    if (ImGui::Button("save (Ctrl+S)")) theme_save();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.tundo_cur <= 0);
    if (ImGui::Button("undo")) tundo_go(S.tundo_cur - 1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.tundo_cur + 1 >= S.ntundo);
    if (ImGui::Button("redo")) tundo_go(S.tundo_cur + 1);
    ImGui::EndDisabled();
    ImGui::SetNextItemWidth(150);
    ImGui::InputTextWithHint("##new", "new theme's name", S.new_name, sizeof S.new_name);
    ImGui::SameLine();
    ImGui::BeginDisabled(!S.new_name[0]);
    if (ImGui::Button("new (with these rules)")) theme_new();
    ImGui::EndDisabled();

    ImGui::SeparatorText("[[costume]] rules (the last one taking a region wins)");
    ImGui::BeginChild("rules", ImVec2(0, h), ImGuiChildFlags_Borders);
    s32 swap = -1, del = -1;
    for (s32 i = 0; i < S.nrules; i++) {
        ThemeCostume *c = &S.rules[i];
        ImGui::PushID(i);
        f32 rgb[3] = { 0, 0, 0 };
        hex_to_rgb(c->color, rgb);
        ImGui::ColorButton("##sw", ImVec4(rgb[0], rgb[1], rgb[2], 1), ImGuiColorEditFlags_NoTooltip, ImVec2(14, 14));
        ImGui::SameLine();
        char sum[160];
        size_t k = (size_t)snprintf(sum, sizeof sum, "%d. ", (int)i + 1);
        for (s32 t = 0; t < c->ntargets && k < sizeof sum; t++) k += (size_t)snprintf(sum + k, sizeof sum - k, "%s%s", t ? "," : "", c->targets[t]);
        snprintf(sum + (k < sizeof sum ? k : sizeof sum - 1), sizeof sum - (k < sizeof sum ? k : sizeof sum - 1), "  %s##r", c->mode);
        char why[80];
        bool ok = rule_valid(c, why, sizeof why);
        if (!ok) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4F, 0.4F, 1));
        if (ImGui::Selectable(sum, i == S.sel_rule, 0, ImVec2(ImGui::GetContentRegionAvail().x - 70, 0))) S.sel_rule = i;
        if (!ok) ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::ArrowButton("up", ImGuiDir_Up) && i > 0) swap = i - 1;
        ImGui::SameLine();
        if (ImGui::ArrowButton("dn", ImGuiDir_Down) && i + 1 < S.nrules) swap = i;
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) del = i;
        ImGui::PopID();
    }
    if (S.nrules < THEME_MAX_COSTUME && ImGui::Button("+ add rule")) {
        ThemeCostume *c = &S.rules[S.nrules];
        memset(c, 0, sizeof *c);
        c->ntargets = 1;
        snprintf(c->targets[0], 24, "clothing");
        snprintf(c->color, sizeof c->color, "#ff70c0");
        snprintf(c->mode, sizeof c->mode, "natural");
        c->keep_shading = true;
        S.orig_idx[S.nrules] = -1;
        S.sel_rule = S.nrules++;
        S.theme_dirty = true;
        tundo_push();
    }
    ImGui::EndChild();
    if (swap >= 0) {
        ThemeCostume t = S.rules[swap];
        S.rules[swap] = S.rules[swap + 1], S.rules[swap + 1] = t;
        s32 o = S.orig_idx[swap];
        S.orig_idx[swap] = S.orig_idx[swap + 1], S.orig_idx[swap + 1] = o;
        S.sel_rule = S.sel_rule == swap ? swap + 1 : S.sel_rule == swap + 1 ? swap : S.sel_rule;
        S.theme_dirty = true;
        tundo_push();
    }
    if (del >= 0) {
        for (s32 i = del; i + 1 < S.nrules; i++) S.rules[i] = S.rules[i + 1], S.orig_idx[i] = S.orig_idx[i + 1];
        S.nrules--;
        S.orig_idx[S.nrules] = -1;
        if (S.sel_rule >= S.nrules) S.sel_rule = S.nrules - 1;
        S.theme_dirty = true;
        tundo_push();
    }
    // the selected rule
    if (S.sel_rule >= 0 && S.sel_rule < S.nrules) {
        ThemeCostume *c = &S.rules[S.sel_rule];
        bool ch = false, live = false;
        ImGui::SeparatorText("rule");
        ImGui::Text("targets");
        ImGui::SameLine(80);
        ch |= tag_editor("targets", c->targets, &c->ntargets);
        ImGui::Text("exclude");
        ImGui::SameLine(80);
        ch |= tag_editor("exclude", c->exclude, &c->nexclude);
        f32 rgb[3] = { 0, 0, 0 };
        hex_to_rgb(c->color, rgb);
        ImGui::Text("colour");
        ImGui::SameLine(80);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::ColorEdit3("##col", rgb, ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_PickerHueWheel)) {
            rgb_to_hex(rgb, c->color, sizeof c->color);
            live = true;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) ch = true;
        ImGui::Text("mode");
        ImGui::SameLine(80);
        static const char *const kModes[3] = { "natural", "bold", "force" };
        for (int m = 0; m < 3; m++) {
            if (m) ImGui::SameLine();
            if (ImGui::RadioButton(kModes[m], !strcmp(c->mode[0] ? c->mode : "natural", kModes[m]))) snprintf(c->mode, sizeof c->mode, "%s", kModes[m]), ch = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("natural: within what the official costumes do\nbold: to theirs and the mods' extremes\nforce: the colour, wherever the tags are");
        ch |= ImGui::Checkbox("keep_shading (each texel keeps its lightness)", &c->keep_shading);
        char why[80];
        if (!rule_valid(c, why, sizeof why)) ImGui::TextColored(ImVec4(1, 0.4F, 0.4F, 1), "%s", why);
        if (ch || live) S.theme_dirty = true;
        if (ch) tundo_push();
    }
}

void grid_parse()
{
    S.ngrid = 0;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", S.grid_text);
    char *save = NULL;
    for (char *w = strtok_r(buf, ", ", &save); w && S.ngrid < MAX_GRID; w = strtok_r(NULL, ", ", &save)) snprintf(S.grid[S.ngrid++], 32, "%s", w);
}

void grid_random(s32 n)
{
    S.grid_text[0] = 0;
    size_t k = 0;
    for (s32 i = 0; i < n && S.nf; i++) {
        s32 f = (s32)(SDL_rand((Sint32)S.nf));
        k += (size_t)snprintf(S.grid_text + k, sizeof S.grid_text - k, "%s%s", i ? "," : "", S.names[f]);
        if (k >= sizeof S.grid_text) break;
    }
    grid_parse();
}

void grid_panel(f32 w, f32 h)
{
    ImGui::BeginChild("grid", ImVec2(w, h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
    ImGui::SetNextItemWidth(w * 0.5F);
    if (ImGui::InputText("##grid", S.grid_text, sizeof S.grid_text, ImGuiInputTextFlags_EnterReturnsTrue)) grid_parse();
    ImGui::SameLine();
    if (ImGui::Button("random 6")) grid_random(6);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::SliderInt("costume", &S.grid_costume, 0, 7);
    ImGui::SameLine();
    ImGui::Checkbox("hue cycle", &S.hue_cycle);
    if (S.hue_cycle) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        ImGui::SliderFloat("##hs", &S.hue_speed, 0.02F, 1.0F, "%.2f/s");
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    f32 sc = ImGui::GetIO().DisplayFramebufferScale.x;
    u32 pw = (u32)(avail.x * sc), ph = (u32)(avail.y * sc);
    if (S.ngrid && pw > 32 && ph > 32 && S.env.models) {
        if (!S.gt || S.gw != pw || S.gh != ph) {
            mesh_target_destroy(S.gt);
            S.gt = mesh_target_create(pw, ph);
            S.gw = pw, S.gh = ph;
        }
        if (S.gt) {
            s32 cols = S.ngrid <= 6 ? S.ngrid : (S.ngrid + 1) / 2, rows = (S.ngrid + cols - 1) / cols;
            s32 cw = (s32)pw / cols, chh = (s32)ph / rows;
            mesh_target_begin(S.gt, 0.13F, 0.14F, 0.17F);
            f32 t = (f32)((SDL_GetTicks() / 1000.0 - S.t0) * 60.0);
            for (s32 i = 0; i < S.ngrid; i++) {
                s32 cx = i % cols, cy = i / cols;
                if (!S.be->draw_cached(S.env.models, S.grid[i], S.grid_costume, t, 0.35F, cx * cw, (s32)ph - (cy + 1) * chh, cw, chh)) S.grid_pending = true;
            }
            mesh_target_end(S.gt);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + avail.x, p0.y + avail.y), IM_COL32(33, 36, 43, 255));
            ImGui::Image(tex_id(mesh_target_native(S.gt)), avail, ImVec2(0, 1), ImVec2(1, 0));
            for (s32 i = 0; i < S.ngrid; i++) {
                s32 cx = i % cols, cy = i / cols;
                ImGui::GetWindowDrawList()->AddText(ImVec2(p0.x + (f32)(cx * cw) / sc + 6, p0.y + (f32)(cy * chh) / sc + 4), IM_COL32(220, 220, 230, 255),
                                                    S.grid[i]);
            }
        }
    } else if (!S.ngrid) {
        ImGui::TextDisabled("name the preview's fighters above (comma separated), or pick random ones");
    }
    ImGui::EndChild();
}

void theme_keys()
{
    ImGuiIO &io = ImGui::GetIO();
    if (io.WantTextInput) return;
    bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) theme_save();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) tundo_go(io.KeyShift ? S.tundo_cur + 1 : S.tundo_cur - 1);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) tundo_go(S.tundo_cur + 1);
    if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_H, false)) S.hue_cycle = !S.hue_cycle;
}

// --- arguments ----------------------------------------------------------------------------------------------

void apply_args_after_load()
{
    if (!S.args_pending || !S.have) return;
    S.args_pending = false;
    const SkLabels *l = S.m.labels;
    if (S.args.frame > 0) S.frame = S.args.frame;
    if (S.arg_motion[0]) {
        bool found = false;
        for (s32 i = 0; i < S.m.nmotions; i++) {
            char nm[64];
            if (!strcmp(S.be->motion_name(&S.m, i, nm, sizeof nm), S.arg_motion)) S.motion = i, found = true;
        }
        if (!found && !strcmp(S.arg_motion, "rest")) S.motion = STUDIO_MOTION_REST, found = true;   // (the bind pose: every Smash 4 model faces +z there)
        if (!found && S.tab == TAB_EYE) {   // (a scripted run named a motion the fighter hasn't: say which it has)
            std::string names;
            for (s32 i = 0; i < S.m.nmotions && i < 400; i++) {
                char nm[64];
                names += (i ? " " : "") + std::string(S.be->motion_name(&S.m, i, nm, sizeof nm));
            }
            SDL_Log("studio: no motion named %s; %d motions: %s", S.arg_motion, (int)S.m.nmotions, names.c_str());
        }
        if (S.args.frame <= 0) S.frame = 0;
    }
    if (l && S.arg_texture[0]) {
        char *end;
        long k = strtol(S.arg_texture, &end, 10);
        if (!*end && k >= 0 && (u32)k < l->ntex) S.cur_map = (s32)k;
        else
            for (u32 i = 0; i < l->ntex; i++)
                if (strstr(l->tex[i].name, S.arg_texture)) {
                    S.cur_map = (s32)i;
                    break;
                }
    }
    if (l && S.arg_select[0] && S.cur_map >= 0) {
        S.nsel = 0;
        for (const char *p = S.arg_select; *p && S.nsel < MAX_SEL;) {
            int is = 0, cl = -1;
            if (sscanf(p, "%d:%d", &is, &cl) >= 1) S.sel[S.nsel++] = Cell{ S.cur_map, (s16)is, (s16)cl };
            const char *comma = strchr(p, ',');
            if (!comma) break;
            p = comma + 1;
        }
        mark_dirty_k(S.cur_map);
    }
    if (S.args.assign) {   // scripted runs: the selection's label, then the save
        u8 id = sk_label_id(S.tax, S.args.assign);
        if (id || !strcmp(S.args.assign, "auto")) assign(id);
        S.args.assign = NULL;
    }
    if (S.args.save) {
        S.args.save = false;
        save_doc();
    }
}

#include "skineyeline.inc"
#include "skinsuit.inc"
#include "skinprop.inc"

} // namespace

extern "C" void skinstudio_open(const StudioEnv *env, const StudioArgs *args)
{
    if (!S.inited) {
        memset((void *)&S, 0, sizeof S);
        S.inited = true;
        S.cur = -1, S.cur_map = -1, S.cur_theme = -1, S.sel_rule = -1;
        S.overlay = true, S.opacity = 0.65F, S.fov = 30.0F, S.speed = 1.0F, S.uv_zoom = 1.0F, S.hue_speed = 0.2F;
        S.lasso = ImVector<ImVec2>();
        S.t0 = SDL_GetTicks() / 1000.0;
        snprintf(S.grid_text, sizeof S.grid_text, "mario,donkey,link,samus,koopa,pikachu");
        EU.show_glasses = true;
        SU.show_suit = SU.show_body = true;
    }
    S.env = *env;
    {   // the game: --studio-game's, else Ultimate when it is open, else the first that is
        const StudioBackend *bes[8], *pick = NULL;
        s32 nb = studio_backends(bes, 8);
        for (s32 i = 0; i < nb && args && args->game; i++)
            if (!strcmp(bes[i]->game, args->game)) pick = bes[i];
        for (s32 i = 0; i < nb && !pick; i++)
            if (bes[i]->available()) pick = bes[i];
        if (!S.be || (args && args->game && pick != S.be)) {
            if (S.be && pick != S.be) model_detach(), S.nf = 0, S.cur = -1;
            S.be = pick ? pick : studio_ult_backend();
        }
    }
    S.tax = sk_taxonomy();
    S.open = true;
    if (args) {
        S.args = *args;
        snprintf(S.arg_texture, sizeof S.arg_texture, "%s", args->texture ? args->texture : "");
        snprintf(S.arg_select, sizeof S.arg_select, "%s", args->select ? args->select : "");
        snprintf(S.arg_motion, sizeof S.arg_motion, "%s", args->motion ? args->motion : "");
        S.args_pending = true;
        if (args->tab)
            S.tab = !strcmp(args->tab, "theme") ? TAB_THEME : !strcmp(args->tab, "eyeline") ? TAB_EYE : !strcmp(args->tab, "suit") ? TAB_SUIT : !strcmp(args->tab, "prop") ? TAB_PROP : TAB_PAINT;
        if (args->eyeline_auto || args->eyeline_sheet || args->eyeline_xfer) S.tab = TAB_EYE;
        if (args->suit_auto || args->suit_sheet) S.tab = TAB_SUIT;
        S.review = args->tab && !strcmp(args->tab, "review");
        if (S.tab == TAB_PROP) prop_init(args);
        S.hue_cycle = args->hue_cycle;
        if (args->grid) snprintf(S.grid_text, sizeof S.grid_text, "%s", args->grid);
    }
    grid_parse();
    if (args && args->eyeline_auto) eye_batch_start(args->eyeline_auto, true, true);
    else if (args && args->eyeline_sheet) eye_batch_start(args->eyeline_sheet, false, true);
    else if (args && args->eyeline_xfer) eye_xfer_start(args->eyeline_xfer);
    if (args && args->suit_auto) suit_batch_start(args->suit_auto, true);
    else if (args && args->suit_sheet) suit_batch_start(args->suit_sheet, false);
    if (!S.tax) {
        snprintf(S.status, sizeof S.status, "no taxonomy (%s/labels.toml)", sk_skins_dir());
        return;
    }
    if (!S.be->available()) {
        snprintf(S.status, sizeof S.status, "%s isn't open: the studio needs its game data", S.be->label);
        return;
    }
    if (!S.nf) {
        S.nf = S.be->fighters(S.names, MAX_FIGHTERS);
        for (s32 i = 0; i < S.nf; i++) S.be->display(S.env.manifest, S.names[i], S.disp[i], sizeof S.disp[i]);
    }
    S.rev_loaded = sk_review_load(&S.rev, S.be->game);
    scan_themes();
    if (S.cur_theme < 0) {
        s32 want = 0;
        for (s32 i = 0; i < S.nthemes; i++)
            if (args && args->theme && !strcmp(S.themes[i].dir, args->theme)) want = i;
        if (S.nthemes) theme_open(want);
    }
    if (S.cur < 0) {
        s32 want = 0;
        for (s32 i = 0; i < S.nf; i++)
            if (args && args->fighter && !strcmp(S.names[i], args->fighter)) want = i;
        select_fighter(want, args ? args->costume : 0);
    }
}

extern "C" void skinstudio_close(void)
{
    S.open = false;
    if (S.env.models) models_set_costume_theme(S.env.models, NULL, 0);
}

extern "C" bool skinstudio_is_open(void) { return S.open; }

extern "C" bool skinstudio_busy(void)
{
    return S.open && (S.job || S.want_load || S.grid_pending || (S.args_pending && S.have) || EU.batch.on || SU.batch.on ||
                      (S.tab == TAB_EYE && S.have && (!EU.loaded || EU.pending_cam)) || (S.tab == TAB_SUIT && S.have && !SU.loaded) || prop_busy());
}

extern "C" void skinstudio_pre_frame(void)
{
    if (S.open && S.tax) eye_pre_frame(), suit_pre_frame();
}

extern "C" void skinstudio_shutdown(void)
{
    if (!S.inited) return;
    if (S.job) {   // a load still running: it finishes first (it holds the game's lock and reads its data)
        if (S.job->thr) SDL_WaitThread(S.job->thr, NULL);
        if (S.job->ok) S.be->unload(&S.job->out);
        delete S.job;
        S.job = NULL;
    }
    model_detach();
    mesh_target_destroy(S.vt), mesh_target_destroy(S.gt);
    mesh_target_destroy(EU.sheet.t), mesh_destroy(EU.glasses);
    EU.sheet.t = NULL, EU.glasses = NULL;
    sheet_clear_pages();
    eyefile_free(EU.file);
    EU.file = NULL;
    suit_free_built();
    prop_shutdown();
    mesh_target_destroy(SU.sheet.t);
    SU.sheet.t = NULL;
    suit_sheet_clear_pages();
    suitfile_free(SU.file), suitfile_free(SU.batch.file);
    SU.file = SU.batch.file = NULL;
    for (int i = 0; i < 3; i++) mesh_target_destroy(s_thumb[i]), s_thumb[i] = NULL;
    S.vt = S.gt = NULL;
    sk_hist_free(&S.hist);
    free(S.theme_text), free(S.theme_orig);
    S.theme_text = NULL, S.theme_orig = NULL;
    S.open = false;
}

extern "C" void skinstudio_frame(void)
{
    if (!S.open) return;
    S.grid_pending = false;
    pump_loads();
    apply_args_after_load();
    ImGuiIO &io = ImGui::GetIO();
    // the motion's clock
    if (S.playing && S.have) {
        S.frame += io.DeltaTime * 60.0F * S.speed;
        if (S.mlen > 0 && S.frame > S.mlen) S.frame = fmodf(S.frame, S.mlen + 1.0F);
    }
    // the model cache's rules: the theme's in the theme editor, none in the painter (the thumbnails show the costumes)
    if (S.env.models) {
        if (S.tab == TAB_THEME) {
            SkRule r[THEME_MAX_COSTUME];
            ThemeCostume eff[THEME_MAX_COSTUME];
            theme_rules(r, eff);
            models_set_costume_theme(S.env.models, eff, S.nrules);
        } else {
            models_set_costume_theme(S.env.models, NULL, 0);
        }
    }
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::SetNextWindowBgAlpha(1.0F);
    ImGui::Begin("Skin studio", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                          ImGuiWindowFlags_NoSavedSettings);
    // the top bar
    ImGui::Text("%s  %s", S.tab == TAB_PROP ? "PROP STUDIO" : "SKIN STUDIO", S.be ? S.be->label : "");
    ImGui::SameLine();
    if (ImGui::RadioButton("label painter", S.tab == TAB_PAINT)) S.tab = TAB_PAINT;
    ImGui::SameLine();
    if (ImGui::RadioButton("theme editor", S.tab == TAB_THEME)) S.tab = TAB_THEME;
    ImGui::SameLine();
    if (ImGui::RadioButton("eyeline", S.tab == TAB_EYE)) S.tab = TAB_EYE;
    ImGui::SameLine();
    if (ImGui::RadioButton("suit", S.tab == TAB_SUIT)) S.tab = TAB_SUIT;
    ImGui::SameLine();
    if (ImGui::RadioButton("props", S.tab == TAB_PROP) && S.tab != TAB_PROP) S.tab = TAB_PROP, prop_init(NULL);
    ImGui::SameLine();
    if (S.tab != TAB_PROP) suitdraw_set_wide(0);
    if (S.tab == TAB_PAINT) {
        ImGui::Checkbox("review", &S.review);
        ImGui::SameLine();
        if (ImGui::Checkbox("overlay (O)", &S.overlay)) doc_changed();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        if (ImGui::SliderFloat("##op", &S.opacity, 0.05F, 1.0F, "opacity %.2f")) doc_changed();
        ImGui::SameLine();
    }
    if (S.job) ImGui::TextColored(ImVec4(1, 0.85F, 0.3F, 1), "loading %s %s...", S.job->fighter, S.job->costume.label), ImGui::SameLine();
    ImGui::TextDisabled("skins: %s", sk_skins_dir());
    ImGui::SameLine(io.DisplaySize.x - 70);
    if (ImGui::Button("close")) skinstudio_close();
    ImGui::TextColored(ImVec4(0.6F, 0.85F, 1, 1), "%s", S.status);
    if (!S.be || !S.tax || !S.nf) {
        ImGui::End();
        return;
    }
    common_keys();
    f32 top = ImGui::GetCursorPosY();
    f32 H = io.DisplaySize.y - top - 8.0F;
    f32 left = 230.0F, right = 380.0F;
    f32 mid = io.DisplaySize.x - left - right - 32.0F;
    if (S.tab == TAB_PROP) {   // (the prop studio: its own list, view and knobs; skinprop.inc)
        left = 330.0F, right = 440.0F, mid = io.DisplaySize.x - left - right - 32.0F;
        prop_tab(H, left, mid, right);
        ImGui::End();
        return;
    }
    // the browser
    ImGui::BeginChild("leftcol", ImVec2(left, H));
    fighter_panel(H);
    ImGui::EndChild();
    ImGui::SameLine();
    if (S.tab == TAB_PAINT) {
        paint_keys();
        ImGui::BeginChild("center", ImVec2(mid, H));
        f32 vh = H * 0.64F;
        view_panel(mid * 0.5F - 4.0F, vh, false);
        ImGui::SameLine();
        uv_panel(mid * 0.5F - 4.0F, vh);
        ImGui::BeginChild("profile", ImVec2(mid, H - vh - 8.0F), ImGuiChildFlags_Borders);
        if (S.have) profile_panel(mid - 24.0F);
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("rightcol", ImVec2(right, H), ImGuiChildFlags_None);
        if (S.have) {
            if (S.review) review_panel();
            species_row();
            selection_panel();
            palette(H * (S.review ? 0.28F : 0.42F));
            doc_panel();
        }
        ImGui::EndChild();
    } else if (S.tab == TAB_EYE) {
        if (S.have && !EU.loaded && !EU.batch.on) eye_setup(false);
        if (EU.loaded && EU.pending_cam) eye_face_camera();
        if (EU.follow_head && EU.cur_set && S.have && pose_now()) {
            V3 p, f;
            f32 w;
            if (eye_world_frame(EU.cur, &p, &f, &w)) S.target = p;
        }
        ImGui::BeginChild("center", ImVec2(mid, H));
        view_panel(mid, H * 0.62F, false, true);
        eye_sheet_panel(mid, H * 0.38F - 6.0F);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("rightcol", ImVec2(right, H));
        eye_panel(H);
        ImGui::EndChild();
    } else if (S.tab == TAB_SUIT) {
        if (S.have && !SU.loaded && !SU.batch.on && !EU.batch.on) suit_setup(false);
        ImGui::BeginChild("center", ImVec2(mid, H));
        view_panel(mid, H * 0.62F, false, true);
        suit_sheet_panel(mid, H * 0.38F - 6.0F);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("rightcol", ImVec2(right, H));
        suit_panel(H);
        ImGui::EndChild();
    } else {
        theme_keys();
        ImGui::BeginChild("center", ImVec2(mid, H));
        view_panel(mid, H * 0.56F, true);
        grid_panel(mid, H * 0.44F - 6.0F);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("rightcol", ImVec2(right, H));
        rules_panel(H * 0.22F);
        ImGui::EndChild();
    }
    ImGui::End();
}

#else // !SM_IMGUI

extern "C" void skinstudio_open(const StudioEnv *, const StudioArgs *) {}
extern "C" void skinstudio_close(void) {}
extern "C" bool skinstudio_is_open(void) { return false; }
extern "C" bool skinstudio_busy(void) { return false; }
extern "C" void skinstudio_frame(void) {}
extern "C" void skinstudio_shutdown(void) {}

#endif
