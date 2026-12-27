// trophy_sm4sh.c — Smash 4's trophy provider (engine/frontend/trophy.h; research/trophies.md).
//
// A Smash 4 trophy is a 3D model, model/figure/<Id>/body/c00 (sm4sh_figure.h), standing on the shared stand,
// model/figure/stand: both are modelled around the origin with the trophy's feet at the stand's top, so the data's own
// placement is "both at the origin". The list and the text come from the open image's own files at run time
// (sm4sh_figure_list); nothing is stored. The viewer's yaw turns the trophy and the stand together about the vertical
// axis through their centre; the lowest point of what is shown rests at y = 0 and `fit` scales it to that height.
#include "trophy_sm4sh.h"

#ifdef SM_HAVE_SM4SH
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mesh.h"
#include "sm4sh_figure.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "trophy.h"

typedef struct Loaded {
    MeshGpu *gpu;
    Sm4shFighterModel m;
    Mat43 *pal;                     // [m.skin.nslots]
    u32 *groups;                    // the palette groups shown
    u32 ngroups;
    Vec3 lo, hi;                    // the shown meshes' bounds, rest pose
} Loaded;

static struct {
    Sm4shFs *fs;                    // the image the list was read from
    Sm4shFigure *list;
    u32 n;
    Loaded **slot;                  // [n]
    Loaded *stand;                  // shared by every trophy
    bool stand_tried;
} S;

static void loaded_free(Loaded *l)
{
    if (!l) return;
    if (l->gpu) mesh_destroy(l->gpu);
    sm4sh_fighter_model_free(&l->m);
    free(l->pal);
    free(l->groups);
    free(l);
}

static void list_drop(void)
{
    for (u32 i = 0; i < S.n && S.slot; i++) loaded_free(S.slot[i]);
    loaded_free(S.stand);
    free(S.slot);
    free(S.list);
    memset(&S, 0, sizeof S);
}

// The list of the open image, read once per image (the loader's file system changes when a game is reopened).
static bool list_get(void)
{
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) {
        if (S.fs) list_drop();
        return false;
    }
    if (fs != S.fs) {
        list_drop();
        S.fs = fs;
        S.n = sm4sh_figure_list(fs, &S.list);
        S.slot = calloc(S.n ? S.n : 1, sizeof *S.slot);
    }
    return S.n > 0;
}

static int p_count(void *ctx)
{
    (void)ctx;
    return list_get() ? (int)S.n : 0;
}

static bool p_info(void *ctx, int index, TrophyInfo *out)
{
    (void)ctx;
    if (!list_get() || index < 0 || (u32)index >= S.n) return false;
    const Sm4shFigure *f = &S.list[index];
    snprintf(out->id, sizeof out->id, "%s", f->id);
    snprintf(out->name, sizeof out->name, "%s", f->name);
    snprintf(out->series, sizeof out->series, "%s", f->series);
    snprintf(out->desc, sizeof out->desc, "%s", f->desc);
    out->game = MGAME_SM4SH;
    return true;
}

// Import `name` ("<Id>" or "stand"), upload it and keep what drawing needs.
static Loaded *loaded_make(const char *id)
{
    Loaded *l = calloc(1, sizeof *l);
    char err[256];
    if (!sm4sh_figure_import(sm4sh_loader_fs(), id, &l->m, err, sizeof err)) {
        free(l);
        return NULL;
    }
    l->groups = malloc(sizeof *l->groups * (l->m.ngroups ? l->m.ngroups : 1));
    l->ngroups = sm4sh_model_groups(&l->m, l->groups);
    l->lo = l->m.rest_min, l->hi = l->m.rest_max;
    l->gpu = mesh_upload(&l->m.rm);
    rm_free(&l->m.rm);   // the GPU has it
    if (!l->gpu) {
        loaded_free(l);
        return NULL;
    }
    l->pal = calloc(l->m.skin.nslots ? l->m.skin.nslots : 1, sizeof *l->pal);
    return l;
}

static bool p_load(void *ctx, int index)
{
    (void)ctx;
    if (!list_get() || index < 0 || (u32)index >= S.n) return false;
    if (S.slot[index]) return true;
    if (!S.stand_tried) S.stand = loaded_make("stand"), S.stand_tried = true;   // (the trophies draw without it if it fails)
    S.slot[index] = loaded_make(S.list[index].id);
    return S.slot[index] != NULL;
}

static void p_unload(void *ctx, int index)
{
    (void)ctx;
    if (!S.slot || index < 0 || (u32)index >= S.n) return;
    loaded_free(S.slot[index]);
    S.slot[index] = NULL;
}

// out = a (3x4) times b (3x4), both affine.
static RmMtx34 mul34(const RmMtx34 *a, const RmMtx34 *b)
{
    RmMtx34 o;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++)
            o.m[r][c] = a->m[r][0] * b->m[0][c] + a->m[r][1] * b->m[1][c] + a->m[r][2] * b->m[2][c] + (c == 3 ? a->m[r][3] : 0.0F);
    return o;
}

static void draw_one(Loaded *l, const RmMtx34 *P, const MeshView *mv)
{
    Sm4shFighterModel *m = &l->m;
    RmMtx34 *world = malloc(sizeof *world * (m->nbones ? m->nbones : 1));
    for (u32 b = 0; b < m->nbones; b++) world[b] = mul34(P, &m->bind[b]);
    sm4sh_model_palette(m, world, l->pal);
    free(world);
    static Mat43 local[RM_MAX_BONES];
    for (int pass = 0; pass < 2; pass++) {   // the opaque draws of every group before the translucent ones
        MeshView pv = *mv;
        pv.opa_only = pass == 0;
        pv.xlu_only = pass == 1;
        for (u32 i = 0; i < l->ngroups; i++) {
            const Sm4shPaletteGroup *g = &m->group[l->groups[i]];
            sm4sh_model_group_palette(m, l->groups[i], l->pal, local);
            mesh_draw(l->gpu, &g->part, 1, local, g->n, &pv);
        }
    }
}

static void p_draw(void *ctx, int index, const TrophyView *v)
{
    (void)ctx;
    if (index < 0 || (u32)index >= S.n || !S.slot || !S.slot[index]) return;
    Loaded *l = S.slot[index], *st = v->stand ? S.stand : NULL;
    Vec3 lo = l->lo, hi = l->hi;
    if (st) {
        lo = (Vec3){ fminf(lo.x, st->lo.x), fminf(lo.y, st->lo.y), fminf(lo.z, st->lo.z) };
        hi = (Vec3){ fmaxf(hi.x, st->hi.x), fmaxf(hi.y, st->hi.y), fmaxf(hi.z, st->hi.z) };
    }
    f32 h = hi.y - lo.y;
    f32 k = v->fit > 0.0F && h > 1e-4F ? v->fit / h : 1.0F;
    // the stand's centre (else the trophy's) on the vertical axis, the lowest point on y = 0, scaled, turned by the yaw
    f32 cx = st ? 0.5F * (st->lo.x + st->hi.x) : 0.5F * (lo.x + hi.x), cz = st ? 0.5F * (st->lo.z + st->hi.z) : 0.5F * (lo.z + hi.z);
    f32 cy = cosf(v->yaw), sy = sinf(v->yaw);
    RmMtx34 P = { { { k * cy, 0, k * sy, 0 }, { 0, k, 0, 0 }, { -k * sy, 0, k * cy, 0 } } };
    f32 t[3] = { -cx, -lo.y, -cz };
    for (int r = 0; r < 3; r++) P.m[r][3] = P.m[r][0] * t[0] + P.m[r][1] * t[1] + P.m[r][2] * t[2];

    MeshView mv;
    memset(&mv, 0, sizeof mv);
    mesh_mat_mul(mv.view_proj, v->proj, v->view);
    memcpy(mv.view, v->view, sizeof mv.view);
    // Smash 4's lighting stand-in as the match draws it (models.c sm4sh_light_view): one white light from the front-left
    // above, an ambient that leaves the shadowed side about half lit.
    Vec3 d = { -0.35F, 0.55F, 0.76F };
    f32 dl = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    mv.light_dir = (Vec3){ d.x / dl, d.y / dl, d.z / dl };
    mv.light_col[0] = mv.light_col[1] = mv.light_col[2] = 0.75F;
    mv.ambient[0] = mv.ambient[1] = mv.ambient[2] = 0.52F;
    mv.tint[0] = mv.tint[1] = mv.tint[2] = mv.tint[3] = 1.0F;
    if (st) draw_one(st, &P, &mv);
    draw_one(l, &P, &mv);
}

void trophy_sm4sh_register(void)
{
    TrophyProvider p = { .game = MGAME_SM4SH, .count = p_count, .info = p_info, .load = p_load, .draw = p_draw, .unload = p_unload };
    trophy_register(&p);
}

void trophy_sm4sh_shutdown(void) { list_drop(); }

#else
void trophy_sm4sh_register(void) {}
void trophy_sm4sh_shutdown(void) {}
#endif
