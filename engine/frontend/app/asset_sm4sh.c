// asset_sm4sh.c — Smash 4's asset provider (asset.h) over its catalogue (sm4sh_assets.h): the list from the cached
// catalogue, each model imported when first drawn and kept on the GPU until unloaded. A stage or menu model folder is
// imported as sm4sh_stage_set_import bakes it and plays its animation (its one clip) through sm4sh_stage_eval; a bone piece
// draws only the parts its bone's subtree moves. An item is a skinned model (sm4sh_fighter_model_import) posed by its
// motion pack's animations (sm4sh_clip_pose). An effect (an emitter set of a stage's effect bank) is replayed by the game's
// effect layer (sm4sh_vfx.h Sm4shFxReplay): its clip is the replay, the same picture for the same frame.
// Presentation only; nothing is stored but the catalogue (sm_cache).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "asset.h"
#include "asset_providers.h"

#ifdef SM_HAVE_SM4SH
#include "ddraw.h"
#include "gfx.h"
#include "mesh.h"
#include "sm4sh_vfx.h"
#include "vfx_gl.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif
#include "sm4sh_anim.h"
#include "sm4sh_assets.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "sm4sh_motion.h"

typedef struct Ent {
    bool tried, ok, item;
    MeshGpu *gpu;
    // a stage / menu model folder
    Sm4shStageModel sm;
    u32 *parts;      // the parts drawn (a bone piece's subset), in draw order
    u32 nparts;
    // an item
    Sm4shFighterModel fm;
    Sm4shSkeleton sk;
    Mat43 *pal;
    u32 *groups;
    u32 ngroups;
    u8 *pac;         // the motion pack's bytes (pk's entries point into it)
    Sm4shPack pk;
    u32 *clip_entry; // [nclips] pack entry of clip k
    const Clip **clip;
    u32 nclip;
    f32 bmin[3], bmax[3];
    bool has_bounds;
    // an effect: its replay's length and fullest frame, measured on first use
    bool fx_measured;
    u32 fx_len, fx_peak_frame;
} Ent;

static struct {
    Sm4shAssetCat cat;
    bool built;
    u64 source;
    Ent *e;
    // the effect replay: one bank at a time
    Sm4shFxReplay *fx;
    char fx_path[160];
    bool fx_failed;
    VfxDrawList dl;
} S;

#define FX_REPLAY_CAP 240   // frames a looping set is replayed for

static void fx_drop(void)
{
    if (S.fx) sm4sh_fx_replay_close(S.fx);
    S.fx = NULL;
    S.fx_path[0] = 0;
}

static void ent_drop(Ent *e)
{
    if (e->gpu) mesh_destroy(e->gpu);
    if (e->ok && !e->item) sm4sh_stage_model_free(&e->sm);
    if (e->ok && e->item) sm4sh_fighter_model_free(&e->fm);
    if (e->sk.bone) sm4sh_skeleton_free(&e->sk);
    for (u32 k = 0; k < e->nclip && e->clip; k++)
        if (e->clip[k]) sm4sh_clip_free(e->clip[k]);
    if (e->pac) sm4sh_pack_free(&e->pk);
    free(e->pac), free(e->clip), free(e->clip_entry), free(e->parts), free(e->pal), free(e->groups);
    memset(e, 0, sizeof *e);
}

static void drop_all(void)
{
    for (u32 i = 0; S.e && i < S.cat.n; i++) ent_drop(&S.e[i]);
    free(S.e);
    S.e = NULL;
    fx_drop();
    sm4sh_assets_free(&S.cat);
    S.built = false;
}

static int a_count(void *ctx)
{
    (void)ctx;
    if (!sm4sh_loader_fs()) {
        if (S.built) drop_all();
        return 0;
    }
    if (S.built && S.source != sm4sh_source()) drop_all();   // another image
    if (!S.built) {
        char err[256];
        S.built = true;
        S.source = sm4sh_source();
        if (!sm4sh_assets_index(&S.cat, NULL, true, err, sizeof err)) SDL_Log("assets: sm4sh: %s", err);
        else SDL_Log("assets: sm4sh: %u assets (%s, %.0f ms)", (unsigned)S.cat.n, S.cat.from_cache ? "cached" : "indexed", (double)S.cat.build_ms);
        S.e = calloc(S.cat.n ? S.cat.n : 1, sizeof *S.e);
    }
    return (int)S.cat.n;
}

static bool a_info(void *ctx, int index, AssetInfo *out)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n) return false;
    const Sm4shAsset *a = &S.cat.e[index];
    asset_make_id(out->id, sizeof out->id, MGAME_SM4SH, a->source, a->node);
    out->kind = a->kind;
    out->evidence = a->evidence;
    snprintf(out->source, sizeof out->source, "%s", a->source);
    snprintf(out->node, sizeof out->node, "%s", a->node);
    snprintf(out->role, sizeof out->role, "%s", a->role);
    snprintf(out->name, sizeof out->name, "%s", a->name);
    snprintf(out->group, sizeof out->group, "%s", a->group);
    snprintf(out->ref, sizeof out->ref, "%s", a->ref);
    snprintf(out->note, sizeof out->note, "%s", a->note);
    out->nclips = a->type == S4ASSET_EFFECT ? 1 : a->nclips;
    const Ent *e = S.e ? &S.e[index] : NULL;
    if (e && e->has_bounds) {
        out->has_bounds = true;
        memcpy(out->bmin, e->bmin, sizeof out->bmin);
        memcpy(out->bmax, e->bmax, sizeof out->bmax);
    } else if (a->type == S4ASSET_EFFECT) {   // (an effect's reach isn't known before it plays: a fighter-sized box around its place)
        out->has_bounds = true;
        for (int k = 0; k < 3; k++) out->bmin[k] = k == 1 ? -10.0F : -30.0F, out->bmax[k] = k == 1 ? 40.0F : 30.0F;
    }
    return true;
}

static void grow_bounds(Ent *e, const f32 p[3])
{
    if (!e->has_bounds) {
        memcpy(e->bmin, p, sizeof e->bmin), memcpy(e->bmax, p, sizeof e->bmax);
        e->has_bounds = true;
        return;
    }
    for (int k = 0; k < 3; k++) e->bmin[k] = fminf(e->bmin[k], p[k]), e->bmax[k] = fmaxf(e->bmax[k], p[k]);
}

// A folder model: its parts (a bone piece: those its bone's subtree moves) and their bounds at rest.
static bool load_set(Ent *e, const Sm4shAsset *a)
{
    char err[256];
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!sm4sh_stage_set_import(fs, a->dir, a->omo[0] ? a->omo : NULL, &e->sm, err, sizeof err)) {
        SDL_Log("assets: sm4sh %s#%s: %s", a->source, a->node, err);
        return false;
    }
    e->ok = true;
    bool *in = NULL;   // a bone piece: the bones of the subtree
    u32 nb = 0;
    if (a->bone >= 0) {
        char vp[200];
        snprintf(vp, sizeof vp, "%s/model.vbn", a->dir);
        u32 vn = 0;
        u8 *vb = sm4sh_fs_read(fs, vp, &vn);
        Sm4shSkeleton sk;
        memset(&sk, 0, sizeof sk);
        if (vb && sm4sh_skeleton_load(vb, vn, &sk)) {
            nb = sk.nbones;
            in = calloc(nb ? nb : 1, sizeof *in);
            for (u32 j = 0; j < nb; j++) {
                s32 q = (s32)j;
                for (int guard = 0; q >= 0 && (u32)q < nb && guard < 256 && !in[j]; guard++) {
                    if (q == a->bone) in[j] = true;
                    q = sk.bone[q].parent;
                }
            }
            sm4sh_skeleton_free(&sk);
        }
        free(vb);
    }
    e->parts = malloc(sizeof *e->parts * (e->sm.rm.np ? e->sm.rm.np : 1));
    for (u32 p = 0; p < e->sm.rm.np; p++) {
        if (!e->sm.rm.p[p].ndraws) continue;
        if (a->bone >= 0) {
            s32 b = p < e->sm.npart_bone ? e->sm.part_bone[p] : -1;
            if (!in || b < 0 || (u32)b >= nb || !in[b]) continue;
        }
        e->parts[e->nparts++] = p;
        const RmPart *rp = &e->sm.rm.p[p];
        for (u32 d = rp->first_draw; d < rp->first_draw + rp->ndraws; d++)
            for (u32 v = e->sm.rm.d[d].first; v < e->sm.rm.d[d].first + e->sm.rm.d[d].count && v < e->sm.rm.nv; v++) grow_bounds(e, e->sm.rm.v[v].pos);
    }
    free(in);
    if (!e->nparts) return false;
    e->gpu = mesh_upload(&e->sm.rm);   // (the rm stays: the wireframe walks it)
    return e->gpu != NULL;
}

// An item: the skinned model, its skeleton and its motion pack's animations (decoded when first played).
static bool load_item(Ent *e, const Sm4shAsset *a)
{
    char err[256];
    Sm4shFs *fs = sm4sh_loader_fs();
    e->item = true;
    if (!sm4sh_fighter_model_import(fs, a->dir, 0, &e->fm, err, sizeof err)) {
        SDL_Log("assets: sm4sh %s#%s: %s", a->source, a->node, err);
        return false;
    }
    e->ok = true;
    e->groups = malloc(sizeof *e->groups * (e->fm.ngroups ? e->fm.ngroups : 1));
    e->ngroups = sm4sh_model_groups(&e->fm, e->groups);
    f32 lo[3] = { e->fm.rest_min.x, e->fm.rest_min.y, e->fm.rest_min.z }, hi[3] = { e->fm.rest_max.x, e->fm.rest_max.y, e->fm.rest_max.z };
    if (hi[0] >= lo[0]) grow_bounds(e, lo), grow_bounds(e, hi);
    e->gpu = mesh_upload(&e->fm.rm);
    rm_free(&e->fm.rm);
    if (!e->gpu) return false;
    e->pal = calloc(e->fm.skin.nslots ? e->fm.skin.nslots : 1, sizeof *e->pal);
    if (a->omo[0]) {   // the skeleton the clips decode on: the model's own VBN (c00)
        char cat_name_part[160], vp[220];
        snprintf(cat_name_part, sizeof cat_name_part, "%s", a->dir + 5);   // "<cat>/<name>/<part>"
        char *p2 = strrchr(cat_name_part, '/');
        if (p2) {
            *p2 = 0;
            snprintf(vp, sizeof vp, "item/%s/model/%s/c00/model.vbn", cat_name_part, p2 + 1);
            u32 vn = 0, pn = 0;
            u8 *vb = sm4sh_fs_read(fs, vp, &vn);
            if (vb && sm4sh_skeleton_load(vb, vn, &e->sk)) {
                e->pac = sm4sh_fs_read(fs, a->omo, &pn);
                if (e->pac && sm4sh_pack_parse(e->pac, pn, &e->pk)) {
                    e->clip_entry = malloc(sizeof *e->clip_entry * (e->pk.n ? e->pk.n : 1));
                    for (u32 k = 0; k < e->pk.n; k++)
                        if (strstr(e->pk.e[k].name, ".omo")) e->clip_entry[e->nclip++] = k;
                    e->clip = calloc(e->nclip ? e->nclip : 1, sizeof *e->clip);
                } else {
                    free(e->pac);
                    e->pac = NULL;
                }
            }
            free(vb);
        }
    }
    return true;
}

static bool a_load(void *ctx, int index)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    Ent *e = &S.e[index];
    if (e->tried) return e->gpu != NULL;
    e->tried = true;
    const Sm4shAsset *a = &S.cat.e[index];
    if (a->type == S4ASSET_EFFECT) {   // (the replay opens its bank on first use)
        e->tried = false;
        return true;
    }
    bool ok = a->type == S4ASSET_ITEM ? load_item(e, a) : load_set(e, a);
    if (!ok) {
        bool tried = e->tried;
        ent_drop(e);
        e->tried = tried;
    }
    return ok;
}

static void lights(MeshView *v, u8 preset)
{
    // Smash 4's stand-in as the match and the trophy viewer draw it (one white light from the front-left above), varied
    // per preset
    Vec3 d = { -0.35F, 0.55F, 0.76F };
    f32 col = 0.75F, amb = 0.52F;
    if (preset == ASSET_LIGHT_STUDIO) d = (Vec3){ 0.6F, 0.6F, 0.55F }, col = 0.8F, amb = 0.45F;
    if (preset == ASSET_LIGHT_FLAT) col = 0.0F, amb = 1.0F;
    if (preset == ASSET_LIGHT_BACK) d = (Vec3){ 0.0F, 0.4F, -1.0F }, col = 0.9F, amb = 0.25F;
    f32 l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    v->light_dir = (Vec3){ d.x / l, d.y / l, d.z / l };
    v->light_col[0] = v->light_col[1] = v->light_col[2] = col;
    v->ambient[0] = v->ambient[1] = v->ambient[2] = amb;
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

// A segment cut to the viewport's NDC square (Liang-Barsky), then placed in the target's NDC (as asset_melee.c).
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

static RmMtx34 mul34(const RmMtx34 *a, const RmMtx34 *b)
{
    RmMtx34 o;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++)
            o.m[r][c] = a->m[r][0] * b->m[0][c] + a->m[r][1] * b->m[1][c] + a->m[r][2] * b->m[2][c] + (c == 3 ? a->m[r][3] : 0.0F);
    return o;
}

static void draw_item(Ent *e, const AssetDraw *d, const MeshView *mv)
{
    Sm4shFighterModel *m = &e->fm;
    RmMtx34 *world = malloc(sizeof *world * (m->nbones ? m->nbones : 1));
    bool posed = false;
    if (d->clip >= 0 && (u32)d->clip < e->nclip && e->sk.bone) {
        if (!e->clip[d->clip]) {
            const Sm4shPackEntry *pe = &e->pk.e[e->clip_entry[d->clip]];
            Sm4shClipInfo ci;
            memset(&ci, 0, sizeof ci);
            e->clip[d->clip] = sm4sh_clip_load(pe->data, pe->size, &e->sk, pe->name, true, &ci);
        }
        const Clip *c = e->clip[d->clip];
        if (c) {
            f32 len = c->length, f = len > 0.0F ? fmodf(d->frame, len) : 0.0F;
            Sm4shDemoClips dc;
            memset(&dc, 0, sizeof dc);
            dc.sk = &e->sk;
            posed = sm4sh_clip_pose(m, &dc, c, f, world);
        }
    }
    if (!posed) memcpy(world, m->bind, sizeof *world * m->nbones);
    RmMtx34 P;   // the asset's space -> world (AssetDraw.model, column-major)
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) P.m[r][c] = d->model[c * 4 + r];
    for (u32 b = 0; b < m->nbones; b++) world[b] = mul34(&P, &world[b]);
    sm4sh_model_palette(m, world, e->pal);
    free(world);
    static Mat43 local[RM_MAX_BONES];
    for (int pass = 0; pass < 2; pass++) {
        MeshView pv = *mv;
        pv.opa_only = pass == 0;
        pv.xlu_only = pass == 1;
        for (u32 i = 0; i < e->ngroups; i++) {
            const Sm4shPaletteGroup *g = &m->group[e->groups[i]];
            sm4sh_model_group_palette(m, e->groups[i], e->pal, local);
            mesh_draw(e->gpu, &g->part, 1, local, g->n, &pv);
        }
    }
}

static bool a_effect_replay(void *ctx, int index, f32 frame, const AssetDraw *d);

static void a_draw(void *ctx, int index, const AssetDraw *d)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return;
    if (S.cat.e[index].type == S4ASSET_EFFECT) {   // (the thumbnail and a plain draw: the replay at its fullest frame)
        a_effect_replay(ctx, index, d->clip >= 0 ? d->frame : -1.0F, d);
        return;
    }
    Ent *e = &S.e[index];
    if (!e->ok || !e->gpu) return;
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, d->proj, d->view);
    memcpy(v.view, d->view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    lights(&v, d->light);
    if (e->item) {
        if (!(d->flags & ASSET_DRAW_NO_SHADE)) draw_item(e, d, &v);
    } else {
        // the folder's animation (its one clip) on the clip's clock, else frame 0
        f32 frame = 0.0F;
        if (d->clip == 0 && sm4sh_stage_anim_count(&e->sm)) {
            bool loops;
            f32 len = sm4sh_stage_anim_frames(&e->sm, 0, &loops);
            frame = len > 0.0F ? fmodf(d->frame, len) : 0.0F;
        }
        u32 npal = 0;
        const Mat43 *pal = sm4sh_stage_eval(&e->sm, frame, &npal);
        Mat43 *world = malloc(sizeof *world * (npal ? npal : 1));
        for (u32 s = 0; s < npal; s++) world[s] = compose(d->model, &pal[s]);
        if (!(d->flags & ASSET_DRAW_NO_SHADE))
            for (int pass = 0; pass < 2; pass++) {
                MeshView pv = v;
                pv.opa_only = pass == 0;
                pv.xlu_only = pass == 1;
                mesh_draw(e->gpu, e->parts, e->nparts, world, npal, &pv);
            }
        if (d->flags & (ASSET_DRAW_WIRE | ASSET_DRAW_BOUNDS)) {
            bool full = !d->ndc_rect[0] && !d->ndc_rect[1] && !d->ndc_rect[2] && !d->ndc_rect[3];
            for (int k = 0; k < 4; k++) s_rect[k] = full ? (k < 2 ? -1.0F : 1.0F) : d->ndc_rect[k];
            s32 vpr[4] = { 0, 0, 0, 0 };
            if (!full) mesh_viewport_get(vpr);
            ddraw_begin();
            if (d->flags & ASSET_DRAW_WIRE) {
                u32 budget = 60000;
                const RmModel *rm = &e->sm.rm;
                for (u32 i = 0; i < e->nparts && budget; i++) {
                    const RmPart *rp = &rm->p[e->parts[i]];
                    for (u32 dd = rp->first_draw; dd < rp->first_draw + rp->ndraws && budget; dd++) {
                        const RmDraw *dr = &rm->d[dd];
                        for (u32 t = dr->first; t + 2 < dr->first + dr->count && t + 2 < rm->nv && budget; t += 3, budget--) {
                            f32 w[3][3];
                            for (int k = 0; k < 3; k++) {
                                const RmVertex *rv = &rm->v[t + k];
                                Vec3 q = mat43_apply(&world[rv->bone < npal ? rv->bone : 0], (Vec3){ rv->pos[0], rv->pos[1], rv->pos[2] });
                                w[k][0] = q.x, w[k][1] = q.y, w[k][2] = q.z;
                            }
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
}

static void a_unload(void *ctx, int index)
{
    (void)ctx;
    if (index >= 0 && (u32)index < S.cat.n && S.e) ent_drop(&S.e[index]);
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

// The effect asset's bank opened and its set found (-1: it can't be replayed); its length measured once.
static s32 fx_open(int index)
{
    const Sm4shAsset *a = &S.cat.e[index];
    if (a->type != S4ASSET_EFFECT || strncmp(a->node, "effect/", 7)) return -1;
    if (!S.fx || strcmp(S.fx_path, a->dir)) {
        fx_drop();
        VfxGpu gpu;
        if (!fx_gpu(&gpu)) {
            if (!S.fx_failed) SDL_Log("assets: sm4sh: no effects pass for the replay");
            S.fx_failed = true;
            return -1;
        }
        S.fx = sm4sh_fx_replay_open(sm4sh_loader_fs(), a->dir, &gpu);
        snprintf(S.fx_path, sizeof S.fx_path, "%s", a->dir);
        if (!S.fx) return -1;
    }
    s32 set = s4eft_find(sm4sh_fx_replay_bank(S.fx), a->node + 7);
    Ent *e = &S.e[index];
    if (set >= 0 && !e->fx_measured) {
        u32 peak = 0;
        e->fx_len = sm4sh_fx_replay_length(S.fx, (u32)set, FX_REPLAY_CAP, &peak, &e->fx_peak_frame);
        e->fx_measured = true;
    }
    return set;
}

static bool a_effect_replay(void *ctx, int index, f32 frame, const AssetDraw *d)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    s32 set = fx_open(index);
    if (set < 0) return false;
    Ent *e = &S.e[index];
    u32 f = frame < 0.0F ? e->fx_peak_frame : (u32)frame;
    s32 vpr[4] = { 0, 0, 0, 0 };
    mesh_viewport_get(vpr);
    VfxView v;
    vfx_view_from_gl(&v, d->view, d->proj, vpr[2] > 0 ? (u32)vpr[2] : 512u, vpr[3] > 0 ? (u32)vpr[3] : 512u);
    vfx_dl_reset(&S.dl);
    sm4sh_fx_replay_draw(S.fx, (u32)set, f, d->model, &v, &S.dl);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(&S.dl, &v, NULL);
    else
#endif
        vfx_gl_draw(&S.dl, &v, NULL);
    return true;
}

static bool a_clip(void *ctx, int index, int c, AssetClip *out)
{
    (void)ctx;
    if (index >= 0 && (u32)index < S.cat.n && S.e && S.cat.e[index].type == S4ASSET_EFFECT) {
        if (c != 0) return false;
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "replay");
        out->frames = fx_open(index) >= 0 ? (f32)S.e[index].fx_len : 0.0F;
        out->loops = true;
        return true;
    }
    if (index < 0 || (u32)index >= S.cat.n || c < 0 || c >= S.cat.e[index].nclips) return false;
    const Sm4shAsset *a = &S.cat.e[index];
    const Ent *e = S.e ? &S.e[index] : NULL;
    memset(out, 0, sizeof *out);
    out->loops = true;
    if (a->type == S4ASSET_ITEM) {
        if (e && e->pac && (u32)c < e->nclip) {
            char nm[64];
            const char *en = e->pk.e[e->clip_entry[c]].name;
            if (!sm4sh_anim_name(en, nm, sizeof nm)) snprintf(nm, sizeof nm, "%s", en);
            snprintf(out->name, sizeof out->name, "%s", nm);
            out->frames = e->clip[c] ? e->clip[c]->length : 0.0F;
        } else snprintf(out->name, sizeof out->name, "motion %d", c);
        return true;
    }
    const char *sl = strrchr(a->omo, '/');
    snprintf(out->name, sizeof out->name, "%s", sl ? sl + 1 : a->omo);
    if (e && e->ok && !e->item) {
        bool loops = true;
        out->frames = sm4sh_stage_anim_frames(&e->sm, 0, &loops);
    }
    return true;
}

static u64 a_source(void *ctx)
{
    (void)ctx;
    return sm4sh_source();
}

void asset_sm4sh_register(void)
{
    AssetProvider p;
    memset(&p, 0, sizeof p);
    p.game = MGAME_SM4SH;
    p.name = "sm4sh";
    p.count = a_count;
    p.info = a_info;
    p.load = a_load;
    p.draw = a_draw;
    p.unload = a_unload;
    p.clip = a_clip;
    p.source = a_source;
    p.effect_replay = a_effect_replay;
    asset_register(&p);
}

#else
void asset_sm4sh_register(void) {}
#endif
