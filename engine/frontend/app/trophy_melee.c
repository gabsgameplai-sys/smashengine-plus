// trophy_melee.c — Melee's trophy provider (trophy.h): the 293 trophies of the user's disc, read through
// melee_trophy.h (their models and placement, the text, the stand and the screen's lights) and drawn through the mesh
// pass. Presentation only; nothing is stored: a model is imported when the viewer asks for it and kept on the GPU until
// it asks to drop it.
//
// The scene the game builds (ref: melee src/melee/ty/toy.c:Toy_803087F4, _Toy_80307BA0): one parent joint holding the
// stand (scaled by SS, lifted 0.25) and the trophy (at X, Y, Z, scaled by MS, turned by MD about Y); the viewer turns the
// parent. TrophyView.fit rescales the whole figure (trophy and stand) about the origin, then lifts it onto y = 0, so that
// it is `fit` high (or as wide as its turning circle needs) standing on y = 0, whatever size and height above its stand the game
// gave the trophy.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "melee_trophy.h"
#include "mesh.h"
#include "trophy.h"
#include "trophy_providers.h"

typedef struct TrophyEntry {
    bool tried;
    MeshGpu *gpu;
    u32 *parts;
    u32 nparts;
    MeleeTrophyParams p;
    Vec3 bmin, bmax;   // model space
} TrophyEntry;

typedef struct TrophyMelee {
    TrophyEntry *e;
    s32 n;
    bool counted;
    MeshGpu *stand;
    u32 *stand_parts;
    u32 stand_n;
    Vec3 smin, smax;   // the stand's bounds, model space
    bool stand_tried;
    MeleeLight lights[8];
    u32 nlights;
    bool lights_tried;
} TrophyMelee;
static TrophyMelee s_m;

// A rotation about y and a translation, as the mesh pass's 4x3 (rows: the basis, then the translation).
typedef struct Xf { f32 r[3][3]; f32 t[3]; } Xf;   // p' = r p + t (column vectors)

static Xf xf_ident(void) { return (Xf){ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, { 0, 0, 0 } }; }
static Xf xf_mul(const Xf *a, const Xf *b)   // a after b
{
    Xf o;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) o.r[i][j] = a->r[i][0] * b->r[0][j] + a->r[i][1] * b->r[1][j] + a->r[i][2] * b->r[2][j];
        o.t[i] = a->r[i][0] * b->t[0] + a->r[i][1] * b->t[1] + a->r[i][2] * b->t[2] + a->t[i];
    }
    return o;
}
static Xf xf_trans(f32 x, f32 y, f32 z) { Xf o = xf_ident(); o.t[0] = x, o.t[1] = y, o.t[2] = z; return o; }
static Xf xf_scale(f32 s) { Xf o = xf_ident(); o.r[0][0] = o.r[1][1] = o.r[2][2] = s; return o; }
static Xf xf_roty(f32 rad)
{
    Xf o = xf_ident();
    f32 c = cosf(rad), s = sinf(rad);
    o.r[0][0] = c, o.r[0][2] = s, o.r[2][0] = -s, o.r[2][2] = c;
    return o;
}
static Mat43 xf_mat43(const Xf *x)
{
    Mat43 m;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) m.m[i][j] = x->r[j][i];
    for (int j = 0; j < 3; j++) m.m[3][j] = x->t[j];
    return m;
}

static void drop_entry(TrophyEntry *e)
{
    if (e->gpu) mesh_destroy(e->gpu);
    free(e->parts);
    memset(e, 0, sizeof *e);
}

static bool upload(const MeleeItemModel *im, MeshGpu **gpu, u32 **parts, u32 *np)
{
    *gpu = mesh_upload(&im->rm);
    if (!*gpu) return false;
    *np = im->nparts;
    *parts = malloc(sizeof **parts * (im->nparts ? im->nparts : 1));
    memcpy(*parts, im->parts, sizeof **parts * im->nparts);
    return true;
}

static int mt_count(void *ctx)
{
    TrophyMelee *m = ctx;
    s32 n = melee_trophy_count();
    if (n != m->n) {   // a disc opened (or another one): the table
        for (s32 i = 0; i < m->n; i++) drop_entry(&m->e[i]);
        free(m->e);
        m->e = n ? calloc((size_t)n, sizeof *m->e) : NULL;
        m->n = n;
    }
    return n;
}

static bool mt_info(void *ctx, int index, TrophyInfo *out)
{
    (void)ctx;
    return melee_trophy_info(index, out->id, sizeof out->id, out->name, sizeof out->name, out->series, sizeof out->series, out->desc,
                             sizeof out->desc);
}

static bool mt_load(void *ctx, int index)
{
    TrophyMelee *m = ctx;
    if (index < 0 || index >= mt_count(m)) return false;
    TrophyEntry *e = &m->e[index];
    if (e->tried) return e->gpu != NULL;
    e->tried = true;
    MeleeTrophyModel t;
    char err[256];
    if (!melee_trophy_model_load(&t, index, err, sizeof err)) {
        SDL_Log("trophy: melee %d: %s", index, err);
        return false;
    }
    e->p = t.p;
    e->bmin = t.bmin;
    e->bmax = t.bmax;
    bool ok = upload(&t.im, &e->gpu, &e->parts, &e->nparts);
    melee_trophy_model_free(&t);
    if (!m->stand_tried) {
        m->stand_tried = true;
        MeleeItemModel st;
        if (melee_trophy_stand_load(&st, err, sizeof err)) {
            upload(&st, &m->stand, &m->stand_parts, &m->stand_n);
            melee_model_bounds(&st.rm, &m->smin, &m->smax);
            melee_item_model_free(&st);
        } else SDL_Log("trophy: melee stand: %s", err);
    }
    if (!m->lights_tried) {
        m->lights_tried = true;
        m->nlights = melee_trophy_lights(m->lights, 8);
    }
    return ok;
}

// ref: models.c:melee_scene_lights (the game's light list into the mesh pass's)
static void scene_lights(MeshView *v, const MeleeLight *l, u32 n)
{
    v->nlights = 0;
    v->ambient[0] = v->ambient[1] = v->ambient[2] = 0.0F;
    bool amb = false;
    for (u32 i = 0; i < n; i++) {
        const MeleeLight *s = &l[i];
        if (s->type == 0) {
            if (!amb && (s->flags & 0x4))
                for (int k = 0; k < 3; k++) v->ambient[k] = s->col[k] / 255.0F;
            amb = true;
            continue;
        }
        if (!(s->flags & 0xC) || v->nlights >= MESH_MAX_LIGHTS) continue;
        MeshLight *o = &v->lights[v->nlights++];
        memset(o, 0, sizeof *o);
        o->diffuse = (s->flags & 0x4) != 0;
        o->specular = (s->flags & 0x8) != 0;
        for (int k = 0; k < 3; k++) o->col[k] = s->col[k] / 255.0F, o->a[k] = s->a[k], o->k[k] = s->k[k];
        f32 len = sqrtf(s->pos.x * s->pos.x + s->pos.y * s->pos.y + s->pos.z * s->pos.z);
        o->type = MESH_LIGHT_INFINITE;
        o->pos = len > 1e-9F ? (Vec3){ s->pos.x / len, s->pos.y / len, s->pos.z / len } : (Vec3){ 0, 0, 1 };
    }
    if (!v->nlights) {   // none usable: a black light keeps channel 0 on the ambient alone
        MeshLight *o = &v->lights[v->nlights++];
        memset(o, 0, sizeof *o);
        o->pos = (Vec3){ 0, 0, 1 };
    }
}

// What the box of a model covers once placed: its lowest and highest y, and its farthest distance from the turntable's axis.
static void placed_extent(const Xf *x, Vec3 mn, Vec3 mx, f32 *ylo, f32 *yhi, f32 *rad)
{
    for (int c = 0; c < 8; c++) {
        f32 p[3] = { c & 1 ? mx.x : mn.x, c & 2 ? mx.y : mn.y, c & 4 ? mx.z : mn.z }, q[3];
        for (int i = 0; i < 3; i++) q[i] = x->r[i][0] * p[0] + x->r[i][1] * p[1] + x->r[i][2] * p[2] + x->t[i];
        if (q[1] < *ylo) *ylo = q[1];
        if (q[1] > *yhi) *yhi = q[1];
        f32 r = sqrtf(q[0] * q[0] + q[2] * q[2]);
        if (r > *rad) *rad = r;
    }
}

static void mt_draw(void *ctx, int index, const TrophyView *tv)
{
    TrophyMelee *m = ctx;
    if (index < 0 || index >= m->n) return;
    const TrophyEntry *e = &m->e[index];
    if (!e->gpu) return;
    const MeleeTrophyParams *p = &e->p;
    const f32 rad = 3.14159265F / 180.0F;
    // the placements in the parent's space (the game's)
    Xf at = xf_trans(p->pos[0], p->pos[1], p->pos[2]), turn = xf_roty(p->yaw_deg * rad), sc = xf_scale(p->scale);
    Xf ts = xf_mul(&turn, &sc);
    Xf tro = xf_mul(&at, &ts);
    Xf up = xf_trans(0.0F, 0.25F, 0.0F), big = xf_scale(p->stand_scale);
    Xf sta = xf_mul(&up, &big);
    bool stand = tv->stand && m->stand;
    // the whole figure (trophy and stand) rescaled about the origin to stand `fit` high on y = 0, or as the game has it
    f32 ylo = 1e30F, yhi = -1e30F, rmax = 0.0F;
    placed_extent(&tro, e->bmin, e->bmax, &ylo, &yhi, &rmax);
    if (stand) placed_extent(&sta, m->smin, m->smax, &ylo, &yhi, &rmax);
    f32 ext = fmaxf(yhi - ylo, 1.5F * rmax);   // (its height, or its turning circle's width)
    bool fitted = tv->fit > 0.0F && ext > 1e-6F;
    f32 k = fitted ? tv->fit / ext : 1.0F;
    Xf lift = xf_trans(0.0F, fitted ? -k * ylo : 0.0F, 0.0F), grow = xf_scale(k), spin = xf_roty(tv->yaw);
    Xf world = xf_mul(&lift, &grow);
    Xf parent = xf_mul(&world, &spin);

    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, tv->proj, tv->view);
    memcpy(v.view, tv->view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    scene_lights(&v, m->lights, m->nlights);

    if (stand) {
        Xf w = xf_mul(&parent, &sta);
        Mat43 pal = xf_mat43(&w);
        mesh_draw(m->stand, m->stand_parts, m->stand_n, &pal, 1, &v);
    }
    Xf w = xf_mul(&parent, &tro);
    Mat43 pal = xf_mat43(&w);
    mesh_draw(e->gpu, e->parts, e->nparts, &pal, 1, &v);
}

static void mt_unload(void *ctx, int index)
{
    TrophyMelee *m = ctx;
    if (index >= 0 && index < m->n) drop_entry(&m->e[index]);
}

void trophy_melee_register(void)
{
    TrophyProvider p = { MGAME_MELEE, &s_m, mt_count, mt_info, mt_load, mt_draw, mt_unload };
    trophy_register(&p);
}
