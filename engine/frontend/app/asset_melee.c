// asset_melee.c — Melee's asset provider (asset.h) over its catalogue (melee_assets.h): the list from the cached
// catalogue, each model imported when first drawn and kept on the GPU until unloaded, posed per clip and frame by the
// game's own animation code (melee_item_model_pose), with the browser's overlays (wireframe, bounds) and lighting presets.
// Effects replay through Melee's own effect layer (asset_melee_fx.h: AssetProvider.effect_replay), their one clip the
// replay. Presentation only; nothing is stored but the catalogue (sm_cache).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "asset.h"
#include "asset_melee_fx.h"
#include "asset_providers.h"
#include "ddraw.h"
#include "melee_assets.h"
#include "melee_game.h"
#include "mesh.h"
#include "vfx_draw.h"

typedef struct Ent {
    bool tried, ok;
    bool has_model;     // (an effect of particles alone has none)
    bool is_fx;
    MeleeFxMeasure fx;  // an effect's replay, measured at its load
    MeleeItemModel m;   // its rm freed after upload; the joint tree and the animation stay
    MeshGpu *gpu;
    u32 first, count;   // a joint asset's subtree (count 0: every joint)
    s32 *part_joint;    // [rm parts] the owning joint
    u32 nrmparts;
    // positions and triangles kept for the wireframe (bone space, with their palette slot)
    f32 (*pos)[3];
    u16 *bone;
    u32 nv;
    Mat43 *pal;
    u32 *parts;
    f32 bmin[3], bmax[3];
    bool has_bounds;
    AssetClip *clips;
} Ent;

static struct {
    MeleeAssetCat cat;
    bool built;
    u64 source;   // the disc the catalogue is of
    Ent *e;
} S;

static void ent_drop(Ent *e)
{
    if (e->gpu) mesh_destroy(e->gpu);
    if (e->has_model) melee_item_model_free(&e->m);
    free(e->part_joint), free(e->pos), free(e->bone), free(e->pal), free(e->parts), free(e->clips);
    memset(e, 0, sizeof *e);
}

static void drop_all(void)
{
    for (u32 i = 0; S.e && i < S.cat.n; i++) ent_drop(&S.e[i]);
    free(S.e);
    S.e = NULL;
    melee_assets_free(&S.cat);
    S.built = false;
    melee_fx_shutdown();   // (its banks were the old disc's)
}

static int am_count(void *ctx)
{
    (void)ctx;
    if (!melee_is_open()) {
        if (S.built) drop_all();
        return 0;
    }
    if (S.built && S.source != melee_source()) drop_all();   // another disc
    if (!S.built) {
        char err[256];
        S.built = true;
        S.source = melee_source();
        if (!melee_assets_index(&S.cat, NULL, true, err, sizeof err)) SDL_Log("assets: melee: %s", err);
        else SDL_Log("assets: melee: %u assets (%s, %.0f ms)", (unsigned)S.cat.n, S.cat.from_cache ? "cached" : "indexed", (double)S.cat.build_ms);
        S.e = calloc(S.cat.n ? S.cat.n : 1, sizeof *S.e);
    }
    return (int)S.cat.n;
}

static bool am_info(void *ctx, int index, AssetInfo *out)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n) return false;
    const MeleeAsset *a = &S.cat.e[index];
    asset_make_id(out->id, sizeof out->id, MGAME_MELEE, a->file, a->node);
    out->kind = a->kind;
    out->evidence = a->evidence;
    snprintf(out->source, sizeof out->source, "%s", a->file);
    snprintf(out->node, sizeof out->node, "%s", a->node);
    snprintf(out->role, sizeof out->role, "%s", a->role);
    snprintf(out->name, sizeof out->name, "%s", a->name);
    snprintf(out->group, sizeof out->group, "%s", a->group);
    snprintf(out->ref, sizeof out->ref, "%s", a->ref);
    snprintf(out->note, sizeof out->note, "%s", a->note);
    out->nclips = a->nsets;
    const Ent *e = S.e ? &S.e[index] : NULL;
    if (e && e->has_bounds) {
        out->has_bounds = true;
        memcpy(out->bmin, e->bmin, sizeof out->bmin);
        memcpy(out->bmax, e->bmax, sizeof out->bmax);
    }
    return true;
}

static bool in_range(const Ent *e, u32 part)
{
    if (!e->count) return true;
    if (part >= e->nrmparts || e->part_joint[part] < 0) return false;
    u32 j = (u32)e->part_joint[part];
    return j >= e->first && j < e->first + e->count;
}

// Pose at (clip, frame): the palette in the asset's own space (the stage scale applied), the visible parts in range.
static u32 pose(Ent *e, const MeleeAsset *a, s32 clip, f32 frame)
{
    if (clip >= 0 && (u32)clip < e->m.nstates && e->clips && e->clips[clip].frames > 0.0F) {
        f32 len = e->clips[clip].frames;
        frame = e->clips[clip].loops ? fmodf(frame, len) : fminf(frame, len);
    }
    u32 n = melee_item_model_pose(&e->m, clip, frame, -1.0F, NULL, e->pal, e->parts);
    for (u32 s = 0; s < e->m.hsd.skin.nslots; s++)
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 3; c++) e->pal[s].m[r][c] *= a->scale;
    u32 k = 0;
    for (u32 i = 0; i < n; i++)
        if (in_range(e, e->parts[i])) e->parts[k++] = e->parts[i];
    return k;
}

static void bounds_of(Ent *e, u32 nparts)
{
    f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
    bool any = false;
    // (the kept positions belong to the uploaded draws: walk the parts' draws through the kept model's part table)
    for (u32 i = 0; i < nparts; i++) {
        u32 p = e->parts[i];
        if (p >= e->nrmparts) continue;
        const RmPart *rp = &e->m.rm.p[p];
        for (u32 d = rp->first_draw; d < rp->first_draw + rp->ndraws; d++) {
            const RmDraw *dr = &e->m.rm.d[d];
            for (u32 v = dr->first; v < dr->first + dr->count && v < e->nv; v++) {
                Vec3 q = mat43_apply(&e->pal[e->bone[v]], (Vec3){ e->pos[v][0], e->pos[v][1], e->pos[v][2] });
                f32 w[3] = { q.x, q.y, q.z };
                for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], w[k]), mx[k] = fmaxf(mx[k], w[k]);
                any = true;
            }
        }
    }
    if (any) {
        memcpy(e->bmin, mn, sizeof mn), memcpy(e->bmax, mx, sizeof mx);
        e->has_bounds = true;
    }
}

static bool am_load(void *ctx, int index)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    Ent *e = &S.e[index];
    if (e->tried) return e->ok;
    e->tried = true;
    const MeleeAsset *a = &S.cat.e[index];
    e->is_fx = a->type == MASSET_EFFECT || a->type == MASSET_PTCL;
    if (e->is_fx) melee_fx_measure(a, &e->fx);
    if (a->type == MASSET_PTCL) {   // particles alone: no model; the replay is all there is
        e->ok = e->fx.ok;
        if (e->fx.has_bounds) memcpy(e->bmin, e->fx.bmin, sizeof e->bmin), memcpy(e->bmax, e->fx.bmax, sizeof e->bmax), e->has_bounds = true;
        if (!e->ok) SDL_Log("assets: melee %s#%s: the effect spawns nothing", a->file, a->node);
        return e->ok;
    }
    char err[256];
    if (!melee_asset_model_load(a, &e->m, &e->first, &e->count, err, sizeof err)) {
        SDL_Log("assets: melee %s#%s: %s", a->file, a->node, err);
        return false;
    }
    e->ok = e->has_model = true;
    e->gpu = mesh_upload(&e->m.rm);
    if (!e->gpu) return e->ok = e->has_model = false, melee_item_model_free(&e->m), false;
    HsdModel *h = &e->m.hsd;
    e->nrmparts = e->m.rm.np;
    e->part_joint = malloc(sizeof *e->part_joint * (e->nrmparts ? e->nrmparts : 1));
    for (u32 p = 0; p < e->nrmparts; p++) e->part_joint[p] = -1;
    for (u32 d = 0; d < h->ndobj; d++)
        if (e->m.dobj_part[d] >= 0 && (u32)e->m.dobj_part[d] < e->nrmparts) e->part_joint[e->m.dobj_part[d]] = h->djoint[d];
    e->nv = e->m.rm.nv;
    e->pos = malloc(sizeof *e->pos * (e->nv ? e->nv : 1));
    e->bone = malloc(sizeof *e->bone * (e->nv ? e->nv : 1));
    for (u32 v = 0; v < e->nv; v++) memcpy(e->pos[v], e->m.rm.v[v].pos, sizeof e->pos[v]), e->bone[v] = e->m.rm.v[v].bone;
    e->pal = calloc(h->skin.nslots ? h->skin.nslots : 1, sizeof *e->pal);
    e->parts = malloc(sizeof *e->parts * (h->ndobj + 1));
    if (e->m.nstates) {
        e->clips = calloc(e->m.nstates, sizeof *e->clips);
        for (u32 c = 0; c < e->m.nstates; c++) {
            snprintf(e->clips[c].name, sizeof e->clips[c].name, "set %u", (unsigned)c);
            e->clips[c].frames = melee_asset_clip_frames(&e->m, c, &e->clips[c].loops);
        }
    }
    u32 n = pose(e, a, -1, 0.0F);
    if (!n) {   // everything in range hidden at rest (a piece the stage shows later): show it all for browsing
        e->m.unhide_all = true;
        n = pose(e, a, -1, 0.0F);
    }
    bounds_of(e, n);
    if (e->is_fx && e->fx.has_bounds) {   // the replay's reach (particles fly off the model)
        for (int k = 0; k < 3; k++)
            e->bmin[k] = e->has_bounds ? fminf(e->bmin[k], e->fx.bmin[k]) : e->fx.bmin[k],
            e->bmax[k] = e->has_bounds ? fmaxf(e->bmax[k], e->fx.bmax[k]) : e->fx.bmax[k];
        e->has_bounds = true;
    }
    // the rm's draws stay (bounds and wire walk them); the vertices and textures went to the GPU
    return true;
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
    if (!v->nlights) {   // (a black light keeps channel 0 on the ambient alone, as trophy_melee.c)
        MeshLight *o = &v->lights[v->nlights++];
        o->pos = (Vec3){ 0, 0, 1 };
    }
}

// m (column-major 4x4, the asset's space -> world) after a palette entry (Mat43: p' = p M, rows basis then translation)
static Mat43 compose(const f32 *m, const Mat43 *p)
{
    Mat43 o;
    for (int r = 0; r < 4; r++)   // row r of p is a vector (r < 3) or a point (r == 3)
        for (int c = 0; c < 3; c++)
            o.m[r][c] = m[c] * p->m[r][0] + m[4 + c] * p->m[r][1] + m[8 + c] * p->m[r][2] + (r == 3 ? m[12 + c] : 0.0F);
    return o;
}

// A world point to NDC (false: behind the eye)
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

static void am_draw(void *ctx, int index, const AssetDraw *d)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return;
    Ent *e = &S.e[index];
    if (!e->ok || !e->gpu) return;
    const MeleeAsset *a = &S.cat.e[index];
    AssetDraw dd;
    if (e->is_fx && d->clip == 0 && e->m.nstates) {   // (an effect's clip 0 is its replay; its model's own animation is set 0)
        dd = *d;
        bool lp = false;
        f32 len = melee_asset_clip_frames(&e->m, 0, &lp);
        if (len > 0.0F && !lp) dd.frame = fminf(dd.frame, len);
        d = &dd;
    }
    u32 n = pose(e, a, d->clip, d->frame);
    u32 ns = e->m.hsd.skin.nslots;
    Mat43 *world = malloc(sizeof *world * (ns ? ns : 1));
    for (u32 s = 0; s < ns; s++) world[s] = compose(d->model, &e->pal[s]);
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, d->proj, d->view);
    memcpy(v.view, d->view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    lights(&v, d->light);
    for (u32 k = 0; k < e->m.nmat; k++)
        if (in_range(e, e->m.mat_part[k])) mesh_set_part_material(e->gpu, e->m.mat_part[k], &e->m.mat[k]);
    if (!(d->flags & ASSET_DRAW_NO_SHADE)) mesh_draw(e->gpu, e->parts, n, world, ns, &v);
    if (d->flags & (ASSET_DRAW_WIRE | ASSET_DRAW_BOUNDS)) {
        bool full = !d->ndc_rect[0] && !d->ndc_rect[1] && !d->ndc_rect[2] && !d->ndc_rect[3];
        for (int k = 0; k < 4; k++) s_rect[k] = full ? (k < 2 ? -1.0F : 1.0F) : d->ndc_rect[k];
        s32 vpr[4] = { 0, 0, 0, 0 };
        if (!full) mesh_viewport_get(vpr);
        ddraw_begin();
        if (d->flags & ASSET_DRAW_WIRE) {
            u32 budget = 60000;   // edges: enough for the biggest stage piece at a browser's size
            for (u32 i = 0; i < n && budget; i++) {
                u32 p = e->parts[i];
                if (p >= e->nrmparts) continue;
                const RmPart *rp = &e->m.rm.p[p];
                for (u32 dd = rp->first_draw; dd < rp->first_draw + rp->ndraws && budget; dd++) {
                    const RmDraw *dr = &e->m.rm.d[dd];
                    for (u32 t = dr->first; t + 2 < dr->first + dr->count && t + 2 < e->nv && budget; t += 3, budget--) {
                        f32 w[3][3];
                        for (int k = 0; k < 3; k++) {
                            Vec3 q = mat43_apply(&world[e->bone[t + k]], (Vec3){ e->pos[t + k][0], e->pos[t + k][1], e->pos[t + k][2] });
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
        if (!full && vpr[2] > 0 && vpr[3] > 0) {   // the lines are in the target's space: its whole viewport while they draw
            u32 fw = (u32)lroundf((f32)vpr[2] * 2.0F / (s_rect[2] - s_rect[0])), fh = (u32)lroundf((f32)vpr[3] * 2.0F / (s_rect[3] - s_rect[1]));
            mesh_viewport_reset(fw, fh);
            ddraw_flush_vp(ident);
            mesh_viewport(vpr[0], vpr[1], vpr[2], vpr[3], false);
        } else ddraw_flush_vp(ident);
    }
    free(world);
}

static void am_unload(void *ctx, int index)
{
    (void)ctx;
    if (index >= 0 && (u32)index < S.cat.n && S.e) ent_drop(&S.e[index]);
}

static bool am_clip(void *ctx, int index, int c, AssetClip *out)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.cat.n || !S.e) return false;
    const Ent *e = &S.e[index];
    const MeleeAsset *a = &S.cat.e[index];
    if ((a->type == MASSET_EFFECT || a->type == MASSET_PTCL) && c == 0) {   // the replay: its life, played round
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "%s", e->fx.endless ? "replay (endless: first 300 frames)" : "replay");
        out->frames = e->tried ? e->fx.frames : 0.0F;
        out->loops = true;
        return true;
    }
    if (e->clips && c >= 0 && (u32)c < e->m.nstates) {
        *out = e->clips[c];
        return true;
    }
    if (c >= 0 && c < S.cat.e[index].nsets) {   // (not loaded yet: the name only)
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "set %d", c);
        return true;
    }
    return false;
}

// The effect replay (asset_melee_fx.h), with the viewer's overlays: the bounds the replay reaches, the particles' quads and
// the model effects' triangles as lines.
static bool am_effect_replay(void *ctx, int index, f32 frame, const AssetDraw *d)
{
    if (index < 0 || (u32)index >= S.cat.n || !S.e || !am_load(ctx, index)) return false;
    Ent *e = &S.e[index];
    const MeleeAsset *a = &S.cat.e[index];
    if (frame < 0.0F) frame = (f32)e->fx.peak;   // (a thumbnail: the frame it is fully formed)
    const VfxDrawList *dl = e->fx.ok ? melee_fx_replay(a, index, frame, d) : NULL;
    if (!dl) {   // nothing plays (an effect our layer cannot replay yet): its model, if it has one
        if (e->has_model) am_draw(ctx, index, d);
        return e->has_model;
    }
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

static u64 am_source(void *ctx)
{
    (void)ctx;
    return melee_source();
}

void asset_melee_register(void)
{
    AssetProvider p;
    memset(&p, 0, sizeof p);
    p.game = MGAME_MELEE;
    p.name = "melee";
    p.count = am_count;
    p.info = am_info;
    p.load = am_load;
    p.draw = am_draw;
    p.unload = am_unload;
    p.clip = am_clip;
    p.source = am_source;
    p.effect_replay = am_effect_replay;   // Melee's own effect layer, the match's (asset_melee_fx.h)
    asset_register(&p);
}
