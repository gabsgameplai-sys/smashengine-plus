// asset_ult.c — Ultimate's asset provider (asset.h) over its catalogue (ult_assets.h): the list from the cached catalogue, each
// model imported when first drawn (the stage materials, ult_stage_set_import) and kept on the GPU until unloaded, posed per clip
// and frame from the set's own clip (ult_model_clip_palettes), with the browser's overlays (wireframe, bounds) and lighting
// presets; an effect handle replayed by the game's effect layer on the browser's own clock: a stage's as the stage places it
// (ult_vfx_replay_stage), every other package's (ef_common, the fighters', items', Assist Trophies' ...) as a request of size 1 at the
// viewer's origin (ult_vfx_replay). A replay is evaluated at its age, so a frame is the same picture however it was reached; its clip is
// its life, measured once at load with the frame it is fully formed (most drawn vertices: the thumbnails').
// Presentation only; nothing is stored but the catalogue (sm_cache).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "asset.h"
#include "asset_providers.h"
#include "ddraw.h"
#include "gfx.h"
#include "mesh.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "ult_assets.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_motion.h"
#include "ult_vfx.h"
#include "vfx_gl.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

typedef struct Ent {
    bool tried, ok;
    bool read, read_ok;     // the files read and parsed (prepare: on the browser's worker), the upload still to do
    UltModel m;             // kept whole: the wireframe and the bounds walk its draws
    MeshGpu *gpu;
    u32 *parts;
    u32 nparts;
    u8 *keep;               // a piece's meshes (NULL: all)
    Mat43 *rest;            // the rest palette, then the scratch one a frame
    Mat43 *clip;            // the clip's palettes, frames x skin.nslots (NULL: none)
    u32 frames;
    // an item's or boss's motions (its clip a motion folder: motion_list.bin's animation files by hash40): the one clip posed at a time
    u64 *anims;
    u32 nanims;
    s32 cur;                // the animation e->clip holds (-1 none)
    u8 *skel;               // model.nusktb
    u32 nskel;
    f32 bmin[3], bmax[3];
    bool has_bounds;
    // an effect's replay, measured at load: its length (its end, or the last frame anything draws), endless past ULT_FX_MAX, its fully formed
    // frame (the most vertices) and its reach
    bool fx, fx_endless;   // fx: an effect (no model to free)
    u32 fx_frames, fx_peak, fx_peak_nv;
} Ent;
#define ULT_FX_MAX 300

static struct {
    UltAssetCat cat;
    bool built;
    u64 source;
    Ent *e;
    // the effect replay: one stage package's adapter at a time (its locators), one for every other package
    UltVfx *fx, *fx2;
    char fx_folder[64];
    VfxDrawList dl;
    bool fx_failed;
    u32 last_nv, last_ops;   // the last replay's draw list (asset_ult_fx_last)
} S;

static bool fx_measure(int index, Ent *e);

static void ent_drop(Ent *e)
{
    if (e->gpu) mesh_destroy(e->gpu);
    if (e->ok && !e->fx) ult_model_free(&e->m);
    free(e->parts), free(e->keep), free(e->rest), free(e->clip), free(e->anims), free(e->skel);
    memset(e, 0, sizeof *e);
}

static void fx_drop(void)
{
    if (S.fx) {
        VfxGame g = ult_vfx_game(S.fx);
        if (g.destroy) g.destroy(g.self);
    }
    S.fx = NULL;
    S.fx_folder[0] = 0;
}

static void fx_drop_all(void)
{
    fx_drop();
    if (S.fx2) {
        VfxGame g = ult_vfx_game(S.fx2);
        if (g.destroy) g.destroy(g.self);
    }
    S.fx2 = NULL;
}

static void drop_all(void)
{
    for (u32 i = 0; S.e && i < S.cat.n; i++) ent_drop(&S.e[i]);
    free(S.e);
    S.e = NULL;
    fx_drop_all();
    ult_assets_free(&S.cat);
    S.built = false;
}

static int au_count(void *ctx)
{
    (void)ctx;
    if (!ult_loader()) {
        if (S.built) drop_all();
        return 0;
    }
    if (S.built && S.source != ult_source()) drop_all();   // another data.arc
    if (!S.built) {
        char err[256];
        S.built = true;
        S.source = ult_source();
        if (!ult_assets_index(&S.cat, NULL, true, err, sizeof err)) SDL_Log("assets: ultimate: %s", err);
        else SDL_Log("assets: ultimate: %u assets (%s, %.0f ms)", (unsigned)S.cat.n, S.cat.from_cache ? "cached" : "indexed", (double)S.cat.build_ms);
        S.e = calloc(S.cat.n ? S.cat.n : 1, sizeof *S.e);
    }
    return (int)S.cat.n;
}

static bool au_info(void *ctx, int index, AssetInfo *out)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n) return false;
    const UltAsset *a = &S.cat.e[index];
    asset_make_id(out->id, sizeof out->id, MGAME_ULTIMATE, a->source, a->node);
    out->kind = a->kind;
    out->evidence = a->evidence;
    snprintf(out->source, sizeof out->source, "%s", a->source);
    snprintf(out->node, sizeof out->node, "%s", a->node);
    snprintf(out->role, sizeof out->role, "%s", a->role);
    snprintf(out->name, sizeof out->name, "%s", a->name);
    snprintf(out->group, sizeof out->group, "%s", a->group);
    snprintf(out->ref, sizeof out->ref, "%s", a->ref);
    snprintf(out->note, sizeof out->note, "%s", a->note);
    out->nclips = a->type == UASSET_EFFECT ? 1 : a->nclips;   // (an effect's one clip is its replay)
    const Ent *e = S.e ? &S.e[index] : NULL;
    if (e && e->has_bounds) {
        out->has_bounds = true;
        memcpy(out->bmin, e->bmin, sizeof out->bmin);
        memcpy(out->bmax, e->bmax, sizeof out->bmax);
    } else if (a->type == UASSET_EFFECT) {   // (an effect's reach isn't known before it plays: a stage-sized box around its place)
        out->has_bounds = true;
        for (int k = 0; k < 3; k++) out->bmin[k] = -60.0F, out->bmax[k] = 60.0F;
    }
    return true;
}

// The files of model `index` read and parsed: the model, its parts and bounds, its rest palette, its clip or motion list. Any thread,
// under Ultimate's lock (the importer's state: ult_stage_set_import, the archive's reads). The upload is au_load's.
static bool read_model(int index, Ent *e)
{
    const UltAsset *a = &S.cat.e[index];
    e->read = true;
    char err[256] = "";
    if (!ult_asset_model_load(a, &e->m, &e->keep, err, sizeof err)) {
        SDL_Log("assets: ultimate %s#%s: %s", a->source, a->node, err);
        return e->read_ok = false;
    }
    if (err[0]) SDL_Log("assets: ultimate %s#%s: %s", a->source, a->node, err);
    e->read_ok = true;
    e->ok = true;   // (ent_drop frees the model)
    UltModel *m = &e->m;
    e->parts = malloc(sizeof *e->parts * (m->nmesh ? m->nmesh : 1));
    f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
    for (u32 i = 0; i < m->nmesh; i++) {
        const UltModelMesh *me = &m->mesh[i];
        if (me->part < 0 || (e->keep && !e->keep[i]) || (!me->draw && !e->keep)) continue;
        e->parts[e->nparts++] = (u32)me->part;
        const f32 lo[3] = { me->bmin.x, me->bmin.y, me->bmin.z }, hi[3] = { me->bmax.x, me->bmax.y, me->bmax.z };
        for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], lo[k]), mx[k] = fmaxf(mx[k], hi[k]);
    }
    if (!e->nparts)   // (every mesh hidden by default: a piece the stage shows later; all of them for browsing)
        for (u32 i = 0; i < m->nmesh; i++)
            if (m->mesh[i].part >= 0) {
                e->parts[e->nparts++] = (u32)m->mesh[i].part;
                const UltModelMesh *me = &m->mesh[i];
                const f32 lo[3] = { me->bmin.x, me->bmin.y, me->bmin.z }, hi[3] = { me->bmax.x, me->bmax.y, me->bmax.z };
                for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], lo[k]), mx[k] = fmaxf(mx[k], hi[k]);
            }
    if (mn[0] <= mx[0]) memcpy(e->bmin, mn, sizeof mn), memcpy(e->bmax, mx, sizeof mx), e->has_bounds = true;
    const u32 ns = m->skin.nslots ? m->skin.nslots : 1;
    e->rest = malloc(sizeof *e->rest * ns * 2);
    RmMtx34 *world = malloc(sizeof *world * (m->nbones ? m->nbones : 1));
    ult_model_rest_world(m, world);
    ult_model_palette(m, world, e->rest);
    free(world);
    e->cur = -1;
    const size_t cl = strlen(a->clip);
    if (cl && a->clip[cl - 1] == '/') {   // a motion folder: its motion list's animations, each posed when it is asked for (motion_clip)
        const UltGame *g = ult_loader();
        char path[300];
        snprintf(path, sizeof path, "%s/model.nusktb", a->dir);
        e->skel = g ? ult_fs_read(g->fs, path, &e->nskel) : NULL;
        snprintf(path, sizeof path, "%smotion_list.bin", a->clip);
        u32 n = 0;
        u8 *d = e->skel ? ult_fs_read(g->fs, path, &n) : NULL;
        UltMotionList ml;
        char err[96];
        if (d && ult_motion_list_parse(d, n, &ml, err, sizeof err)) {
            e->anims = malloc(sizeof *e->anims * (ml.n * ULT_MAX_ANIMS + 1));
            for (u32 i = 0; i < ml.n; i++)
                for (u32 k = 0; k < ml.m[i].nanims; k++) {
                    bool dup = false;
                    for (u32 j = 0; j < e->nanims && !dup; j++) dup = e->anims[j] == ml.m[i].anim[k];
                    if (!dup) e->anims[e->nanims++] = ml.m[i].anim[k];
                }
            ult_motion_list_free(&ml);
        }
        free(d);
    } else if (a->clip[0]) {   // the set's own clip, as a palette per frame
        const UltGame *g = ult_loader();
        char path[300];
        snprintf(path, sizeof path, "%s/model.nusktb", a->dir);
        u32 ns2 = 0, na = 0;
        u8 *sk = g ? ult_fs_read(g->fs, path, &ns2) : NULL, *an = sk ? ult_fs_read(g->fs, a->clip, &na) : NULL;
        if (an) e->clip = ult_model_clip_palettes(m, sk, ns2, an, na, a->node, &e->frames);
        free(sk), free(an);
    }
    return true;
}

static bool au_prepare(void *ctx, int index)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    Ent *e = &S.e[index];
    if (S.cat.e[index].type == UASSET_EFFECT || e->tried || e->read) return true;
    sm_lock(SM_GAME_ULTIMATE);
    read_model(index, e);
    sm_unlock(SM_GAME_ULTIMATE);
    return e->read_ok;
}

static bool au_load(void *ctx, int index)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    Ent *e = &S.e[index];
    const UltAsset *a = &S.cat.e[index];
    if (a->type == UASSET_EFFECT) return fx_measure(index, e);   // (the replay loads its package on first use)
    if (e->tried) return e->ok;
    if (!e->read) {   // (not read on the worker: here, unless an import holds Ultimate's lock; then asked again)
        if (!sm_trylock(SM_GAME_ULTIMATE)) return false;
        read_model(index, e);
        sm_unlock(SM_GAME_ULTIMATE);
    }
    e->tried = true;
    if (!e->read_ok) return false;
    e->gpu = mesh_upload(&e->m.rm);
    if (!e->gpu) return ent_drop(e), e->tried = true, false;
    return true;
}

// Motion `c` of an item's or boss's motion folder posed into e->clip (the last one asked for is kept): its .nuanmb read by its hash40
// ("<folder>/#0x<hash>", ult_fs.h), false when it doesn't fit the model.
static bool motion_clip(const UltAsset *a, Ent *e, s32 c)
{
    if (c < 0 || (u32)c >= e->nanims || !e->ok) return false;
    if (e->cur == c) return e->clip != NULL;
    free(e->clip);
    e->clip = NULL, e->frames = 0, e->cur = c;
    const UltGame *g = ult_loader();
    char path[300];
    snprintf(path, sizeof path, "%s#0x%010llx", a->clip, (unsigned long long)e->anims[c]);
    u32 na = 0;
    u8 *an = g ? ult_fs_read(g->fs, path, &na) : NULL;
    if (an) e->clip = ult_model_clip_palettes(&e->m, e->skel, e->nskel, an, na, a->node, &e->frames);
    free(an);
    return e->clip != NULL;
}

static void lights(MeshView *v, u8 preset)
{
    v->nlights = 0;
    memset(v->lights, 0, sizeof v->lights);
    f32 amb = preset == ASSET_LIGHT_FLAT ? 1.0F : preset == ASSET_LIGHT_BACK ? 0.25F : 0.45F;
    v->ambient[0] = v->ambient[1] = v->ambient[2] = amb;
    struct { Vec3 d; f32 c; } L[3];
    int n = 0;
    if (preset == ASSET_LIGHT_GAME) L[n++] = (typeof(L[0])){ { 0.3F, 0.6F, 0.75F }, 0.75F };
    if (preset == ASSET_LIGHT_STUDIO) {
        L[n++] = (typeof(L[0])){ { 0.6F, 0.6F, 0.55F }, 0.7F };
        L[n++] = (typeof(L[0])){ { -0.7F, 0.2F, 0.4F }, 0.35F };
    }
    if (preset == ASSET_LIGHT_BACK) {
        L[n++] = (typeof(L[0])){ { 0.0F, 0.4F, -1.0F }, 0.9F };
        L[n++] = (typeof(L[0])){ { 0.2F, 0.3F, 1.0F }, 0.3F };
    }
    for (int i = 0; i < n; i++) {
        MeshLight *o = &v->lights[v->nlights++];
        f32 len = sqrtf(L[i].d.x * L[i].d.x + L[i].d.y * L[i].d.y + L[i].d.z * L[i].d.z);
        o->type = MESH_LIGHT_INFINITE;
        o->diffuse = true;
        o->pos = (Vec3){ L[i].d.x / len, L[i].d.y / len, L[i].d.z / len };
        o->col[0] = o->col[1] = o->col[2] = L[i].c;
        o->a[0] = 1.0F, o->k[0] = 1.0F;
    }
    if (n) v->light_dir = v->lights[0].pos, v->light_col[0] = v->light_col[1] = v->light_col[2] = L[0].c;
    // the stage materials baked with the stage's sun (RM_BAKED): a neutral sun at the renderer's default gains (models.c's 0.4 / 2 / 2)
    const f32 sun = preset == ASSET_LIGHT_FLAT ? 1.5F : preset == ASSET_LIGHT_BACK ? 0.6F : 1.0F;
    v->bake_dir[0] = 0.3F, v->bake_dir[1] = 0.6F, v->bake_dir[2] = 0.75F, v->bake_dir[3] = 2.0F;
    for (int c = 0; c < 3; c++) v->bake_col[c] = sun / 3.14159265F * 2.0F;
    v->bake_col[3] = 0.4F * ult_stage_scale();
}

// m (column-major 4x4, the asset's space -> world) after a palette entry (Mat43: p' = p M, rows basis then translation)
static Mat43 compose(const f32 *m, const Mat43 *p)
{
    Mat43 o;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++)
            o.m[r][c] = m[c] * p->m[r][0] + m[4 + c] * p->m[r][1] + m[8 + c] * p->m[r][2] + (r == 3 ? m[12 + c] : 0.0F);
    return o;
}

static bool project(const f32 *vp, const f32 w[3], Vec2 *out)
{
    f32 x = vp[0] * w[0] + vp[4] * w[1] + vp[8] * w[2] + vp[12], y = vp[1] * w[0] + vp[5] * w[1] + vp[9] * w[2] + vp[13];
    f32 q = vp[3] * w[0] + vp[7] * w[1] + vp[11] * w[2] + vp[15];
    if (q <= 1e-4F) return false;
    out->x = x / q, out->y = y / q;
    return true;
}

static f32 s_rect[4] = { -1, -1, 1, 1 };

// A segment cut to the viewport's NDC square (Liang-Barsky), then placed in the target's NDC.
static void line3(const f32 *vp, const f32 a[3], const f32 b[3], u32 col)
{
    Vec2 p, q;
    if (!project(vp, a, &p) || !project(vp, b, &q)) return;
    f32 t0 = 0.0F, t1 = 1.0F, dx = q.x - p.x, dy = q.y - p.y;
    const f32 P[4] = { -dx, dx, -dy, dy }, Q[4] = { p.x + 1.0F, 1.0F - p.x, p.y + 1.0F, 1.0F - p.y };
    for (int i = 0; i < 4; i++) {
        if (P[i] == 0.0F) {
            if (Q[i] < 0.0F) return;
            continue;
        }
        f32 t = Q[i] / P[i];
        if (P[i] < 0.0F) t0 = fmaxf(t0, t);
        else t1 = fminf(t1, t);
        if (t0 > t1) return;
    }
    Vec2 u = { p.x + t0 * dx, p.y + t0 * dy }, w = { p.x + t1 * dx, p.y + t1 * dy };
    f32 sx = (s_rect[2] - s_rect[0]) * 0.5F, sy = (s_rect[3] - s_rect[1]) * 0.5F;
    u = (Vec2){ s_rect[0] + (u.x + 1.0F) * sx, s_rect[1] + (u.y + 1.0F) * sy };
    w = (Vec2){ s_rect[0] + (w.x + 1.0F) * sx, s_rect[1] + (w.y + 1.0F) * sy };
    ddraw_line(u, w, col);
}

static void overlays(Ent *e, const AssetDraw *d, const f32 *view_proj, const Mat43 *world, u32 nworld)
{
    bool full = !d->ndc_rect[0] && !d->ndc_rect[1] && !d->ndc_rect[2] && !d->ndc_rect[3];
    for (int k = 0; k < 4; k++) s_rect[k] = full ? (k < 2 ? -1.0F : 1.0F) : d->ndc_rect[k];
    s32 vpr[4] = { 0, 0, 0, 0 };
    if (!full) mesh_viewport_get(vpr);
    ddraw_begin();
    if ((d->flags & ASSET_DRAW_WIRE) && world) {
        u32 budget = 60000;   // edges: enough for the biggest stage set at a browser's size
        const RmModel *rm = &e->m.rm;
        for (u32 i = 0; i < e->nparts && budget; i++) {
            const RmPart *rp = &rm->p[e->parts[i]];
            for (u32 dd = rp->first_draw; dd < rp->first_draw + rp->ndraws && dd < rm->nd && budget; dd++) {
                const RmDraw *dr = &rm->d[dd];
                for (u32 t = dr->first; t + 2 < dr->first + dr->count && t + 2 < rm->nv && budget; t += 3, budget--) {
                    f32 w[3][3];
                    for (int k = 0; k < 3; k++) {
                        const RmVertex *v = &rm->v[t + k];
                        const Mat43 *M = &world[v->bone < nworld ? v->bone : 0];
                        Vec3 q = mat43_apply(M, (Vec3){ v->pos[0], v->pos[1], v->pos[2] });
                        w[k][0] = q.x, w[k][1] = q.y, w[k][2] = q.z;
                    }
                    line3(view_proj, w[0], w[1], dd_rgba(120, 230, 255, 200));
                    line3(view_proj, w[1], w[2], dd_rgba(120, 230, 255, 200));
                    line3(view_proj, w[2], w[0], dd_rgba(120, 230, 255, 200));
                }
            }
        }
    }
    if ((d->flags & ASSET_DRAW_BOUNDS) && e->has_bounds) {
        f32 c[8][3];
        for (int k = 0; k < 8; k++) {
            f32 p[3] = { k & 1 ? e->bmax[0] : e->bmin[0], k & 2 ? e->bmax[1] : e->bmin[1], k & 4 ? e->bmax[2] : e->bmin[2] };
            for (int r = 0; r < 3; r++) c[k][r] = d->model[r] * p[0] + d->model[4 + r] * p[1] + d->model[8 + r] * p[2] + d->model[12 + r];
        }
        static const u8 E[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
        for (int k = 0; k < 12; k++) line3(view_proj, c[E[k][0]], c[E[k][1]], dd_rgba(255, 214, 110, 255));
    }
    static const f32 ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (!full && vpr[2] > 0 && vpr[3] > 0) {   // the lines are in the target's space: its whole viewport while they draw
        u32 fw = (u32)lroundf((f32)vpr[2] * 2.0F / (s_rect[2] - s_rect[0])), fh = (u32)lroundf((f32)vpr[3] * 2.0F / (s_rect[3] - s_rect[1]));
        mesh_viewport_reset(fw, fh);
        ddraw_flush_vp(ident);
        mesh_viewport(vpr[0], vpr[1], vpr[2], vpr[3], false);
    } else ddraw_flush_vp(ident);
}

static bool au_effect_replay(void *ctx, int index, f32 frame, const AssetDraw *d);

static void au_draw(void *ctx, int index, const AssetDraw *d)
{
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return;
    const UltAsset *a = &S.cat.e[index];
    if (a->type == UASSET_EFFECT) {   // (a plain draw: the replay at the clip's frame, else fully formed)
        au_effect_replay(ctx, index, d->clip >= 0 ? d->frame : -1.0F, d);
        return;
    }
    Ent *e = &S.e[index];
    if (!e->ok || !e->gpu) return;
    const u32 ns = e->m.skin.nslots ? e->m.skin.nslots : 1;
    const Mat43 *pal = e->rest;
    if (e->anims && d->clip >= 0) motion_clip(a, e, d->clip);
    if ((d->clip == 0 || (e->anims && d->clip == e->cur)) && e->clip && e->frames) {
        u32 f = (u32)fmaxf(d->frame, 0.0F) % e->frames;
        pal = e->clip + (size_t)f * e->m.skin.nslots;
    }
    Mat43 *world = e->rest + ns;
    for (u32 s = 0; s < e->m.skin.nslots; s++) world[s] = compose(d->model, &pal[s]);
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, d->proj, d->view);
    memcpy(v.view, d->view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    lights(&v, d->light);
    if (!(d->flags & ASSET_DRAW_NO_SHADE)) mesh_draw(e->gpu, e->parts, e->nparts, world, e->m.skin.nslots, &v);
    if (d->flags & (ASSET_DRAW_WIRE | ASSET_DRAW_BOUNDS)) overlays(e, d, v.view_proj, world, e->m.skin.nslots);
}

static void au_unload(void *ctx, int index)
{
    (void)ctx;
    if (index >= 0 && (u32)index < S.cat.n && S.e) ent_drop(&S.e[index]);
}

static bool au_clip(void *ctx, int index, int c, AssetClip *out)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e || c < 0) return false;
    const Ent *e = &S.e[index];
    const size_t cl = strlen(S.cat.e[index].clip);
    if (c != 0 && !(cl && S.cat.e[index].clip[cl - 1] == '/')) return false;   // (one clip but a motion folder's)
    if (S.cat.e[index].type == UASSET_EFFECT) {   // the replay: its life, played round
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "%s", e->fx_endless ? "replay (endless: first 300 frames)" : "replay");
        out->frames = e->tried ? (f32)e->fx_frames : 0.0F;
        out->loops = true;
        return true;
    }
    if (!S.cat.e[index].nclips) return false;
    if (e->tried && e->anims) {   // a motion folder's animation c, named by the label list
        Ent *me = &S.e[index];
        if ((u32)c >= me->nanims) return false;
        memset(out, 0, sizeof *out);
        const UltGame *g = ult_loader();
        char hx[24];
        const char *nm = g && g->labels ? ult_label(g->labels, me->anims[c]) : NULL;
        snprintf(out->name, sizeof out->name, "%s", nm ? nm : (snprintf(hx, sizeof hx, "0x%010llx", (unsigned long long)me->anims[c]), hx));
        out->frames = motion_clip(&S.cat.e[index], me, c) ? (f32)me->frames : 0.0F;
        out->loops = true;
        return true;
    }
    if (cl && S.cat.e[index].clip[cl - 1] == '/') {   // (a motion folder not loaded yet: its count only)
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "motion %d", c + 1);
        out->loops = true;
        return !e->tried;
    }
    memset(out, 0, sizeof *out);
    const char *slash = strrchr(S.cat.e[index].clip, '/');
    snprintf(out->name, sizeof out->name, "%s", slash ? slash + 1 : S.cat.e[index].clip);
    out->frames = e->clip ? (f32)e->frames : 0.0F;
    out->loops = true;
    return !e->tried || e->clip != NULL;
}

// --- the effect replay --------------------------------------------------------------------------------------------------

static bool fx_gpu(VfxGpu *out)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        if (!vfx_gpu_init()) return false;
        *out = vfx_gpu_gpu();
        return true;
    }
#endif
    if (!vfx_gl_init()) return false;
    *out = vfx_gl_gpu();
    return true;
}

// The package a non-stage effect's id names, as ult_vfx_replay takes it: "common", a fighter's folder, else "<kind>/<owner>".
static void fx_pkg(const UltAsset *a, char *out, size_t n)
{
    const char *k = a->source + 7;   // ("effect/")
    if (!strcmp(k, "system/common")) snprintf(out, n, "common");
    else if (!strncmp(k, "fighter/", 8)) snprintf(out, n, "%s", k + 8);
    else snprintf(out, n, "%s", k);
}

// The replay of asset `index` at `frame` (no clamp) into S.dl with view v: false when nothing of it can play.
static bool fx_play(int index, f32 frame, const f32 *model, const VfxView *v, u32 *end)
{
    const UltAsset *a = &S.cat.e[index];
    if (a->type != UASSET_EFFECT || strncmp(a->source, "effect/", 7)) return false;
    VfxGpu gpu;
    const bool stage = !strncmp(a->source, "effect/stage/", 13);
    if ((stage ? (!S.fx || strcmp(S.fx_folder, a->source + 13)) : !S.fx2) && !fx_gpu(&gpu)) {
        if (!S.fx_failed) SDL_Log("assets: ultimate: no effects pass for the replay");
        S.fx_failed = true;
        return false;
    }
    vfx_dl_reset(&S.dl);
    if (stage) {
        const char *folder = a->source + 13;
        if (!S.fx || strcmp(S.fx_folder, folder)) {
            fx_drop();
            UltVfxSetup st;
            memset(&st, 0, sizeof st);
            st.stage = folder;
            S.fx = ult_vfx_create(&st, &gpu);
            snprintf(S.fx_folder, sizeof S.fx_folder, "%s", folder);
        }
        if (end) *end = 0;
        return S.fx && ult_vfx_replay_stage(S.fx, a->sub, frame, model, v, &S.dl);
    }
    if (!S.fx2) {
        UltVfxSetup st;
        memset(&st, 0, sizeof st);
        S.fx2 = ult_vfx_create(&st, &gpu);
        if (!S.fx2) return false;
    }
    char pkg[64];
    fx_pkg(a, pkg, sizeof pkg);
    return ult_vfx_replay(S.fx2, pkg, a->sub, frame, model, v, &S.dl, end);
}

// Once per effect (render thread): its replay stepped from its request to its end (at most ULT_FX_MAX frames; a stage's standing set to the
// last frame it draws), its fully formed frame the one with the most vertices, its reach every vertex's.
static bool fx_measure(int index, Ent *e)
{
    if (e->tried) return e->ok;
    e->tried = true, e->fx = true;
    f32 view[16], proj[16];
    mesh_mat_lookat(view, (Vec3){ 0.0F, 10.0F, 120.0F }, (Vec3){ 0.0F, 10.0F, 0.0F }, (Vec3){ 0.0F, 1.0F, 0.0F });
    mesh_mat_perspective(proj, 30.0F, 1.0F, 1.0F, 10000.0F);
    VfxView v;
    vfx_view_from_gl(&v, view, proj, 512u, 512u);
    u32 end = 0;
    if (!fx_play(index, 0.0F, NULL, &v, &end)) return false;
    const u32 last = end ? (end < ULT_FX_MAX ? end : ULT_FX_MAX) : ULT_FX_MAX;
    static f32 fb[ULT_FX_MAX][6];   // each frame's reach
    u32 lastdraw = 0, nf = 0;
    e->ok = true;
    for (u32 f = 0; f < last; f++, nf++) {
        if (f && !fx_play(index, (f32)f, NULL, &v, NULL)) break;
        const u32 nv = S.dl.nv;
        if (nv > e->fx_peak_nv) e->fx_peak_nv = nv, e->fx_peak = f;
        if (nv) lastdraw = f;
        f32 *b = fb[f];
        b[0] = b[1] = b[2] = 1e30F, b[3] = b[4] = b[5] = -1e30F;
        for (u32 k = 0; k < nv; k++)
            for (int c = 0; c < 3; c++) b[c] = fminf(b[c], S.dl.v[k].pos[c]), b[3 + c] = fmaxf(b[3 + c], S.dl.v[k].pos[c]);
    }
    // framed on its growth up to its fullest frame (the whole life of a long or endless effect shrinks it to a dot: PB-ASSETS-MFX)
    f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
    for (u32 f = 0; f < nf && f <= e->fx_peak; f++)
        for (int c = 0; c < 3; c++) mn[c] = fminf(mn[c], fb[f][c]), mx[c] = fmaxf(mx[c], fb[f][3 + c]);
    e->fx_endless = end ? end > ULT_FX_MAX : lastdraw + 1 >= ULT_FX_MAX;
    e->fx_frames = end ? last : lastdraw + 1;
    if (mn[0] <= mx[0]) {
        for (int c = 0; c < 3; c++) {   // (a little air round it; a flat effect gets some depth)
            const f32 pad = fmaxf((mx[c] - mn[c]) * 0.05F, 0.5F);
            e->bmin[c] = mn[c] - pad, e->bmax[c] = mx[c] + pad;
        }
        e->has_bounds = true;
    }
    return true;
}

static bool au_effect_replay(void *ctx, int index, f32 frame, const AssetDraw *d)
{
    if (index < 0 || (u32)index >= S.cat.n || !S.e || !au_load(ctx, index)) return false;
    Ent *e = &S.e[index];
    if (frame < 0.0F) frame = (f32)e->fx_peak;   // (a thumbnail: the frame it is fully formed)
    s32 vpr[4] = { 0, 0, 0, 0 };
    mesh_viewport_get(vpr);
    VfxView v;
    vfx_view_from_gl(&v, d->view, d->proj, vpr[2] > 0 ? (u32)vpr[2] : 512u, vpr[3] > 0 ? (u32)vpr[3] : 512u);
    S.last_nv = S.last_ops = 0;
    if (!fx_play(index, frame, d->model, &v, NULL)) return false;
    S.last_nv = S.dl.nv, S.last_ops = S.dl.nop;
    if (!(d->flags & ASSET_DRAW_NO_SHADE)) {
#ifdef SM_GPU
        if (!gfx_backend_is_gl()) vfx_gpu_draw(&S.dl, &v, NULL);
        else
#endif
            vfx_gl_draw(&S.dl, &v, NULL);
    }
    if (d->flags & (ASSET_DRAW_WIRE | ASSET_DRAW_BOUNDS)) {   // W: the particles' triangles; X: the reach the replay measured
        f32 vp[16];
        mesh_mat_mul(vp, d->proj, d->view);
        const bool full = !d->ndc_rect[0] && !d->ndc_rect[1] && !d->ndc_rect[2] && !d->ndc_rect[3];
        for (int k = 0; k < 4; k++) s_rect[k] = full ? (k < 2 ? -1.0F : 1.0F) : d->ndc_rect[k];
        ddraw_begin();
        if (d->flags & ASSET_DRAW_WIRE) {
            u32 budget = 30000;
            for (u32 i = 0; i < S.dl.nop && budget; i++) {
                const VfxOp *o = &S.dl.op[i];
                if (o->kind != VFX_OP_TRIS) continue;
                for (u32 t = o->first; t + 2 < o->first + o->count && t + 2 < S.dl.nv && budget; t += 3, budget--) {
                    const f32 *p0 = S.dl.v[t].pos, *p1 = S.dl.v[t + 1].pos, *p2 = S.dl.v[t + 2].pos;
                    line3(vp, p0, p1, dd_rgba(120, 230, 255, 200));
                    line3(vp, p1, p2, dd_rgba(120, 230, 255, 200));
                    line3(vp, p2, p0, dd_rgba(120, 230, 255, 200));
                }
            }
        }
        if ((d->flags & ASSET_DRAW_BOUNDS) && e->has_bounds) {
            f32 c[8][3];
            for (int k = 0; k < 8; k++) {
                f32 p[3] = { k & 1 ? e->bmax[0] : e->bmin[0], k & 2 ? e->bmax[1] : e->bmin[1], k & 4 ? e->bmax[2] : e->bmin[2] };
                for (int r = 0; r < 3; r++) c[k][r] = d->model[r] * p[0] + d->model[4 + r] * p[1] + d->model[8 + r] * p[2] + d->model[12 + r];
            }
            static const u8 E[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
            for (int k = 0; k < 12; k++) line3(vp, c[E[k][0]], c[E[k][1]], dd_rgba(255, 214, 110, 255));
        }
        static const f32 ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        if (!full && vpr[2] > 0 && vpr[3] > 0) {
            u32 fw = (u32)lroundf((f32)vpr[2] * 2.0F / (s_rect[2] - s_rect[0])), fh = (u32)lroundf((f32)vpr[3] * 2.0F / (s_rect[3] - s_rect[1]));
            mesh_viewport_reset(fw, fh);
            ddraw_flush_vp(ident);
            mesh_viewport(vpr[0], vpr[1], vpr[2], vpr[3], false);
        } else ddraw_flush_vp(ident);
    }
    return true;
}

void asset_ult_fx_last(u32 *verts, u32 *ops)
{
    if (verts) *verts = S.last_nv;
    if (ops) *ops = S.last_ops;
}

void asset_ult_fx_measured(const char *id, u32 *frames, u32 *peak, bool *endless)
{
    AssetRef r;
    *frames = *peak = 0, *endless = false;
    const AssetProvider *p = asset_lookup(id, &r) ? asset_provider_at(r.slot) : NULL;
    if (!p || strcmp(p->name, "ultimate") || !S.e || r.index < 0 || (u32)r.index >= S.cat.n) return;
    const Ent *e = &S.e[r.index];
    *frames = e->fx_frames, *peak = e->fx_peak, *endless = e->fx_endless;
}

static u64 au_source(void *ctx)
{
    (void)ctx;
    // (thumbnails are keyed by it: 3 since the effects replay at their measured fully formed frame, PB-ASSETS3-ULT)
    return ult_source() ? sm_cache_mix(ult_source(), 3u) : 0;
}

void asset_ult_register(void)
{
    AssetProvider p;
    memset(&p, 0, sizeof p);
    p.game = MGAME_ULTIMATE;
    p.name = "ultimate";
    p.count = au_count;
    p.info = au_info;
    p.load = au_load;
    p.prepare = au_prepare;
    p.draw = au_draw;
    p.unload = au_unload;
    p.clip = au_clip;
    p.effect_replay = au_effect_replay;
    p.source = au_source;
    asset_register(&p);
}
