// asset_brawl.c — Brawl's asset provider (asset.h) over its catalogue (brawl_assets.h): the list from the cached catalogue,
// each model imported when first drawn (brawl_asset_model_load) and kept on the GPU until unloaded, posed and animated
// per clip and frame by the stage-model code (brawl_stage_eval: CHR0, VIS0, CLR0, SRT0, PAT0), with the browser's overlays
// (wireframe, bounds) and lighting presets. A bone asset draws only the meshes under its bone. An effect (an EFLS entry) plays
// through Brawl's own effect layer (asset_brawl_fx.h: AssetProvider.effect_replay), its one clip the replay; an effect bank's
// model draws as a model. Presentation only; nothing is stored but the catalogue (sm_cache).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "asset.h"
#include "asset_brawl_fx.h"
#include "asset_providers.h"
#include "brawl_assets.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "ddraw.h"
#include "mesh.h"
#include "sm_hit.h"
#include "vfx_draw.h"

typedef struct Ent {
    bool tried, ok;
    BrawlStageModel m;   // its rm freed after upload; the animation state stays
    MeshGpu *gpu;
    u8 *part_in;         // [rm parts] drawn by this asset (a bone asset: the parts under its bone)
    u32 nparts;
    u32 *parts;          // this frame's visible parts in range
    f32 (*pos)[3];       // positions and palette slots kept for the wireframe and bounds
    u16 *bone;
    u32 nv;
    RmPart *rparts;      // the rm's parts and draws (kept: the wireframe walks them)
    RmDraw *rdraws;
    u32 nrd;
    f32 bmin[3], bmax[3];
    bool has_bounds;
    AssetClip *clips;
    u32 nclips;
    s32 clip;            // the clip the model is posed by (-1 its own animation)
    bool is_fx;          // an EFLS entry: no model of its own, its replay is all there is
    BrawlFxMeasure fx;   // its replay, measured at its load
} Ent;

static struct {
    BrawlAssetCat cat;
    bool built;
    u64 source;
    Ent *e;
} S;

static void ent_drop(Ent *e)
{
    if (e->gpu) mesh_destroy(e->gpu);
    if (e->ok && !e->is_fx) brawl_stage_model_free(&e->m);
    free(e->part_in), free(e->parts), free(e->pos), free(e->bone), free(e->rparts), free(e->rdraws), free(e->clips);
    memset(e, 0, sizeof *e);
}

static void drop_all(void)
{
    for (u32 i = 0; S.e && i < S.cat.n; i++) ent_drop(&S.e[i]);
    free(S.e);
    S.e = NULL;
    brawl_fx_shutdown();   // (its banks were the old disc's)
    brawl_assets_free(&S.cat);
    S.built = false;
}

static int ab_count(void *ctx)
{
    (void)ctx;
    if (!brawl_fs()) {
        if (S.built) drop_all();
        return 0;
    }
    if (S.built && S.source != brawl_fs_source(brawl_fs())) drop_all();   // another disc
    if (!S.built) {
        char err[256];
        S.built = true;
        S.source = brawl_fs_source(brawl_fs());
        if (!brawl_assets_index(&S.cat, NULL, true, err, sizeof err)) SDL_Log("assets: brawl: %s", err);
        else SDL_Log("assets: brawl: %u assets (%s, %.0f ms)", (unsigned)S.cat.n, S.cat.from_cache ? "cached" : "indexed", (double)S.cat.build_ms);
        S.e = calloc(S.cat.n ? S.cat.n : 1, sizeof *S.e);
    }
    return (int)S.cat.n;
}

static bool ab_info(void *ctx, int index, AssetInfo *out)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n) return false;
    const BrawlAsset *a = &S.cat.e[index];
    asset_make_id(out->id, sizeof out->id, MGAME_BRAWL, a->file, a->node);
    out->kind = a->kind;
    out->evidence = a->evidence;
    snprintf(out->source, sizeof out->source, "%s", a->file);
    snprintf(out->node, sizeof out->node, "%s", a->node);
    snprintf(out->role, sizeof out->role, "%s", a->role);
    snprintf(out->name, sizeof out->name, "%s", a->name);
    snprintf(out->group, sizeof out->group, "%s", a->group);
    snprintf(out->ref, sizeof out->ref, "%s", a->ref);
    snprintf(out->note, sizeof out->note, "%s", a->note);
    out->nclips = a->nclips;
    const Ent *e = S.e ? &S.e[index] : NULL;
    if (e && e->has_bounds) {
        out->has_bounds = true;
        memcpy(out->bmin, e->bmin, sizeof out->bmin);
        memcpy(out->bmax, e->bmax, sizeof out->bmax);
    }
    return true;
}

static bool in_subtree(const BrawlMdl *md, u32 node, s32 root)
{
    for (u32 k = 0; k < 256 && node < md->nbones; k++) {
        if ((s32)node == root) return true;
        if (md->bone[node].parent < 0) return false;
        node = (u32)md->bone[node].parent;
    }
    return false;
}

// The model at (clip, frame): its palette and the visible parts this asset draws (near and far together, in the game's
// draw order: brawl_model.h BrawlStageFrame.all).
static const BrawlStageFrame *pose(Ent *e, s32 clip, f32 frame, u32 *n)
{
    if (clip != e->clip && brawl_asset_model_set_clip(&e->m, clip)) e->clip = clip;
    if (e->clip >= 0 && (u32)e->clip < e->nclips && e->clips[e->clip].frames > 0.0F) {
        f32 len = e->clips[e->clip].frames;
        frame = e->clips[e->clip].loops ? fmodf(frame, len + 1.0F) : fminf(frame, len);
    }
    const BrawlStageFrame *f = brawl_stage_eval(&e->m, frame);
    *n = 0;
    if (!f) return NULL;
    for (u32 i = 0; i < f->nall; i++)
        if (f->all[i] < e->nparts && e->part_in[f->all[i]]) e->parts[(*n)++] = f->all[i];
    return f;
}

static void bounds_of(Ent *e, const BrawlStageFrame *f, u32 n)
{
    f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
    bool any = false;
    for (u32 i = 0; i < n; i++) {
        const RmPart *rp = &e->rparts[e->parts[i]];
        for (u32 d = rp->first_draw; d < rp->first_draw + rp->ndraws && d < e->nrd; d++)
            for (u32 v = e->rdraws[d].first; v < e->rdraws[d].first + e->rdraws[d].count && v < e->nv; v++) {
                if (e->bone[v] >= f->npal) continue;
                Vec3 q = mat43_apply(&f->pal[e->bone[v]], (Vec3){ e->pos[v][0], e->pos[v][1], e->pos[v][2] });
                f32 w[3] = { q.x, q.y, q.z };
                for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], w[k]), mx[k] = fmaxf(mx[k], w[k]);
                any = true;
            }
    }
    if (any) {
        memcpy(e->bmin, mn, sizeof mn), memcpy(e->bmax, mx, sizeof mx);
        e->has_bounds = true;
    }
}

static bool ab_load(void *ctx, int index)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    Ent *e = &S.e[index];
    if (e->tried) return e->ok;
    e->tried = true;
    const BrawlAsset *a = &S.cat.e[index];
    if (a->type == BASSET_EFFECT) {   // an EFLS entry: its replay, measured once (asset_brawl_fx.h)
        e->is_fx = true;
        brawl_fx_measure(a, &e->fx);
        e->ok = e->fx.ok;
        if (e->fx.has_bounds) memcpy(e->bmin, e->fx.bmin, sizeof e->bmin), memcpy(e->bmax, e->fx.bmax, sizeof e->bmax), e->has_bounds = true;
        if (!e->ok) SDL_Log("assets: brawl %s#%s: the effect starts nothing", a->file, a->node);
        return e->ok;
    }
    char err[256];
    if (!brawl_asset_model_load(&e->m, a->file, a->arcpath, a->model, err, sizeof err)) {
        SDL_Log("assets: brawl %s#%s: %s", a->file, a->node, err);
        return false;
    }
    e->ok = true;
    e->clip = -1;
    e->gpu = mesh_upload(&e->m.rm);
    if (!e->gpu) return ent_drop(e), e->tried = true, false;
    RmModel *rm = &e->m.rm;
    e->nparts = rm->np;
    e->part_in = calloc(e->nparts ? e->nparts : 1, 1);
    e->parts = malloc(sizeof *e->parts * (e->nparts ? e->nparts : 1) * 2);
    const BrawlMdl *md = brawl_asset_model_mdl(&e->m);
    for (u32 d = 0; md && d < md->ndraws; d++) {
        s32 p = md->draw[d].part;
        if (p >= 0 && (u32)p < e->nparts && (a->bone < 0 || in_subtree(md, md->draw[d].vis, a->bone))) e->part_in[p] = 1;
    }
    e->nv = rm->nv;
    e->pos = malloc(sizeof *e->pos * (e->nv ? e->nv : 1));
    e->bone = malloc(sizeof *e->bone * (e->nv ? e->nv : 1));
    for (u32 v = 0; v < e->nv; v++) memcpy(e->pos[v], rm->v[v].pos, sizeof e->pos[v]), e->bone[v] = rm->v[v].bone;
    e->rparts = malloc(sizeof *e->rparts * (rm->np ? rm->np : 1));
    memcpy(e->rparts, rm->p, sizeof *e->rparts * rm->np);
    e->nrd = rm->nd;
    e->rdraws = malloc(sizeof *e->rdraws * (rm->nd ? rm->nd : 1));
    memcpy(e->rdraws, rm->d, sizeof *e->rdraws * rm->nd);
    brawl_stage_model_drop_rm(&e->m);
    e->nclips = brawl_asset_model_clip_count(&e->m);
    if (e->nclips) {
        e->clips = calloc(e->nclips, sizeof *e->clips);
        for (u32 c = 0; c < e->nclips; c++) {
            const char *nm = NULL;
            brawl_asset_model_clip_info(&e->m, c, &nm, &e->clips[c].frames, &e->clips[c].loops);
            snprintf(e->clips[c].name, sizeof e->clips[c].name, "%s", nm ? nm : "");
        }
    }
    u32 n;
    const BrawlStageFrame *f = pose(e, -1, 0.0F, &n);
    if (f) bounds_of(e, f, n);
    return true;
}

static void lights(MeshView *v, u8 preset)
{
    v->nlights = 0;
    memset(v->lights, 0, sizeof v->lights);
    f32 amb = preset == ASSET_LIGHT_FLAT ? 1.0F : preset == ASSET_LIGHT_BACK ? 0.25F : 0.5F;
    v->ambient[0] = v->ambient[1] = v->ambient[2] = amb;
    struct { Vec3 d; f32 c; } L[3];
    int n = 0;
    if (preset == ASSET_LIGHT_GAME) L[n++] = (typeof(L[0])){ { 0.3F, 0.6F, 0.75F }, 0.7F };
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
    if (!v->nlights) {   // (a black light keeps channel 0 on the ambient alone)
        MeshLight *o = &v->lights[v->nlights++];
        o->pos = (Vec3){ 0, 0, 1 };
    }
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

static f32 s_rect[4] = { -1, -1, 1, 1 };   // the viewport in the target's NDC (AssetDraw.ndc_rect)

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

static void ab_draw(void *ctx, int index, const AssetDraw *d)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return;
    Ent *e = &S.e[index];
    if (e->is_fx) {   // (drawn by id: its replay, at the clip's frame or where it is fully formed)
        if (e->ok) brawl_fx_replay(&S.cat.e[index], index, d->clip == 0 ? d->frame : (f32)e->fx.peak, d);
        return;
    }
    if (!e->ok || !e->gpu) return;
    u32 n;
    const BrawlStageFrame *f = pose(e, d->clip, d->frame, &n);
    if (!f) return;
    Mat43 *world = malloc(sizeof *world * (f->npal ? f->npal : 1));
    for (u32 s = 0; s < f->npal; s++) world[s] = compose(d->model, &f->pal[s]);
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, d->proj, d->view);
    memcpy(v.view, d->view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    lights(&v, d->light);
    for (u32 k = 0; k < f->nmat; k++)
        if (f->mat_part[k] < e->nparts && e->part_in[f->mat_part[k]]) mesh_set_part_material(e->gpu, f->mat_part[k], &f->mat[k]);
    if (!(d->flags & ASSET_DRAW_NO_SHADE)) mesh_draw(e->gpu, e->parts, n, world, f->npal, &v);
    if (d->flags & (ASSET_DRAW_WIRE | ASSET_DRAW_BOUNDS)) {
        bool full = !d->ndc_rect[0] && !d->ndc_rect[1] && !d->ndc_rect[2] && !d->ndc_rect[3];
        for (int k = 0; k < 4; k++) s_rect[k] = full ? (k < 2 ? -1.0F : 1.0F) : d->ndc_rect[k];
        s32 vpr[4] = { 0, 0, 0, 0 };
        if (!full) mesh_viewport_get(vpr);
        ddraw_begin();
        if (d->flags & ASSET_DRAW_WIRE) {
            u32 budget = 60000;
            for (u32 i = 0; i < n && budget; i++) {
                const RmPart *rp = &e->rparts[e->parts[i]];
                for (u32 dd = rp->first_draw; dd < rp->first_draw + rp->ndraws && dd < e->nrd && budget; dd++) {
                    const RmDraw *dr = &e->rdraws[dd];
                    for (u32 t = dr->first; t + 2 < dr->first + dr->count && t + 2 < e->nv && budget; t += 3, budget--) {
                        f32 w[3][3];
                        bool ok = true;
                        for (int k = 0; k < 3; k++) {
                            if (e->bone[t + k] >= f->npal) {
                                ok = false;
                                break;
                            }
                            Vec3 q = mat43_apply(&world[e->bone[t + k]], (Vec3){ e->pos[t + k][0], e->pos[t + k][1], e->pos[t + k][2] });
                            w[k][0] = q.x, w[k][1] = q.y, w[k][2] = q.z;
                        }
                        if (!ok) continue;
                        line3(v.view_proj, w[0], w[1], dd_rgba(120, 230, 255, 200));
                        line3(v.view_proj, w[1], w[2], dd_rgba(120, 230, 255, 200));
                        line3(v.view_proj, w[2], w[0], dd_rgba(120, 230, 255, 200));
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
            for (int k = 0; k < 12; k++) line3(v.view_proj, c[E[k][0]], c[E[k][1]], dd_rgba(255, 214, 110, 255));
        }
        static const f32 ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        if (!full && vpr[2] > 0 && vpr[3] > 0) {
            u32 fw = (u32)lroundf((f32)vpr[2] * 2.0F / (s_rect[2] - s_rect[0])), fh = (u32)lroundf((f32)vpr[3] * 2.0F / (s_rect[3] - s_rect[1]));
            mesh_viewport_reset(fw, fh);
            ddraw_flush_vp(ident);
            mesh_viewport(vpr[0], vpr[1], vpr[2], vpr[3], false);
        } else ddraw_flush_vp(ident);
    }
    free(world);
}

static void ab_unload(void *ctx, int index)
{
    (void)ctx;
    if (index >= 0 && (u32)index < S.cat.n && S.e) ent_drop(&S.e[index]);
}

static bool ab_clip(void *ctx, int index, int c, AssetClip *out)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    const Ent *e = &S.e[index];
    if (S.cat.e[index].type == BASSET_EFFECT) {   // the replay: its life, played round
        if (c != 0) return false;
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "%s", e->fx.endless ? "replay (endless: first 300 frames)" : "replay");
        out->frames = e->tried ? e->fx.frames : 0.0F;
        out->loops = true;
        return true;
    }
    if (e->clips && c >= 0 && (u32)c < e->nclips) {
        *out = e->clips[c];
        return true;
    }
    if (c >= 0 && c < S.cat.e[index].nclips) {   // (not loaded yet: a placeholder name)
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "clip %d", c);
        return true;
    }
    return false;
}

// The effect replay (asset_brawl_fx.h), with the viewer's overlays: the bounds the replay reaches, the particles' quads as lines.
// An effect bank's model (no EFLS entry of its own) draws as a model.
static bool ab_effect_replay(void *ctx, int index, f32 frame, const AssetDraw *d)
{
    if (index < 0 || (u32)index >= S.cat.n || !S.e || !ab_load(ctx, index)) return false;
    Ent *e = &S.e[index];
    if (!e->is_fx) {
        ab_draw(ctx, index, d);
        return true;
    }
    if (frame < 0.0F) frame = (f32)e->fx.peak;   // (a thumbnail: the frame it is fully formed)
    const VfxDrawList *dl = brawl_fx_replay(&S.cat.e[index], index, frame, d);
    if (!dl) return false;
    if (d->flags & (ASSET_DRAW_WIRE | ASSET_DRAW_BOUNDS)) {
        f32 vp[16];
        mesh_mat_mul(vp, d->proj, d->view);
        bool full = !d->ndc_rect[0] && !d->ndc_rect[1] && !d->ndc_rect[2] && !d->ndc_rect[3];
        for (int k = 0; k < 4; k++) s_rect[k] = full ? (k < 2 ? -1.0F : 1.0F) : d->ndc_rect[k];
        s32 vpr[4] = { 0, 0, 0, 0 };
        if (!full) mesh_viewport_get(vpr);
        ddraw_begin();
        if (d->flags & ASSET_DRAW_WIRE) {
            u32 budget = 30000;
            for (u32 i = 0; i < dl->nop && budget; i++) {
                const VfxOp *o = &dl->op[i];
                if (o->kind != VFX_OP_TRIS) continue;
                for (u32 t = o->first; t + 2 < o->first + o->count && t + 2 < dl->nv && budget; t += 3, budget--) {
                    const f32 *p0 = dl->v[t].pos, *p1 = dl->v[t + 1].pos, *p2 = dl->v[t + 2].pos;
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

static u64 ab_source(void *ctx)
{
    (void)ctx;
    return brawl_fs_source(brawl_fs());
}

void asset_brawl_register(void)
{
    AssetProvider p;
    memset(&p, 0, sizeof p);
    p.game = MGAME_BRAWL;
    p.name = "brawl";
    p.count = ab_count;
    p.info = ab_info;
    p.load = ab_load;
    p.draw = ab_draw;
    p.unload = ab_unload;
    p.clip = ab_clip;
    p.source = ab_source;
    p.effect_replay = ab_effect_replay;   // Brawl's own effect layer, the match's (asset_brawl_fx.h)
    asset_register(&p);
}
