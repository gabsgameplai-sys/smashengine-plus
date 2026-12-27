// trophy_brawl.c — Brawl's trophy provider (trophy.h) over brawl_trophy.h: the list and text from the open disc, each
// trophy's static MDL0 uploaded on first load and drawn on toy/fig/Stand.brres. Research notes: research/trophies.md.
#include "trophy_brawl.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "brawl_game.h"
#include "brawl_trophy.h"
#include "mesh.h"
#include "trophy.h"

#define SLOTS 6   // trophies kept loaded (the gallery steps through neighbours)

typedef struct Model {
    BrawlArticleModel m;
    MeshGpu *gpu;
    bool ok;
} Model;

typedef struct Slot {
    int index;   // -1 free
    u64 used;    // LRU stamp
    Model t;
} Slot;

static Slot s_slot[SLOTS];
static Model s_stand;
static bool s_stand_tried;
static u64 s_stamp;
static const void *s_fs;   // the disc the slots were loaded from

static void model_free(Model *x)
{
    if (x->gpu) mesh_destroy(x->gpu);
    if (x->ok || x->m.part) brawl_article_model_free(&x->m);
    memset(x, 0, sizeof *x);
}

static bool model_load(Model *x, const char *stem)
{
    memset(x, 0, sizeof *x);
    if (!brawl_trophy_model_load(&x->m, stem)) return false;
    x->gpu = mesh_upload(&x->m.rm);
    rm_free(&x->m.rm);
    x->ok = x->gpu != NULL;
    if (!x->ok) brawl_article_model_free(&x->m);
    return x->ok;
}

static void reset_if_disc_changed(void)
{
    const void *fs = brawl_fs();
    if (fs == s_fs) return;
    for (int i = 0; i < SLOTS; i++) {
        model_free(&s_slot[i].t);
        s_slot[i].index = -1;
    }
    model_free(&s_stand);
    s_stand_tried = false;
    s_fs = fs;
}

static int count(void *ctx)
{
    (void)ctx;
    return brawl_fs() ? brawl_trophy_count() : 0;
}

static bool info(void *ctx, int index, TrophyInfo *out)
{
    (void)ctx;
    const BrawlTrophy *t = brawl_fs() ? brawl_trophy(index) : NULL;
    if (!t) return false;
    snprintf(out->id, sizeof out->id, "%s", t->file);
    snprintf(out->name, sizeof out->name, "%s", t->name);
    snprintf(out->series, sizeof out->series, "%s", t->series);
    snprintf(out->desc, sizeof out->desc, "%s", t->desc ? t->desc : "");
    return true;
}

static Slot *find_slot(int index)
{
    for (int i = 0; i < SLOTS; i++)
        if (s_slot[i].index == index) return &s_slot[i];
    return NULL;
}

static bool load(void *ctx, int index)
{
    (void)ctx;
    reset_if_disc_changed();
    const BrawlTrophy *t = brawl_fs() ? brawl_trophy(index) : NULL;
    if (!t) return false;
    Slot *s = find_slot(index);
    if (!s) {
        s = &s_slot[0];
        for (int i = 0; i < SLOTS; i++) {
            if (s_slot[i].index < 0 && s_slot[i].used == 0) {
                s = &s_slot[i];
                break;
            }
            if (s_slot[i].used < s->used) s = &s_slot[i];
        }
        model_free(&s->t);
        s->index = index;
        model_load(&s->t, t->file);
    }
    s->used = ++s_stamp;
    return s->t.ok;
}

static void unload(void *ctx, int index)
{
    (void)ctx;
    Slot *s = find_slot(index);
    if (!s) return;
    model_free(&s->t);
    s->index = -1;
    s->used = 0;
}

// c = a * b (column-major 4x4)
static void mul44(f32 *c, const f32 *a, const f32 *b)
{
    for (int col = 0; col < 4; col++)
        for (int r = 0; r < 4; r++) {
            f32 v = 0;
            for (int k = 0; k < 4; k++) v += a[k * 4 + r] * b[col * 4 + k];
            c[col * 4 + r] = v;
        }
}

// world = T(tx, ty, tz) * Ry(yaw) * S(s) * P: P is a 3x4 (rows)
static RmMtx34 place(f32 s, f32 yaw, f32 tx, f32 ty, f32 tz)
{
    f32 c = cosf(yaw) * s, n = sinf(yaw) * s;
    RmMtx34 w = { { { c, 0, n, tx }, { 0, s, 0, ty }, { -n, 0, c, tz } } };
    return w;
}

static RmMtx34 mul34(const RmMtx34 *a, const RmMtx34 *b)
{
    RmMtx34 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) {
            f32 v = j == 3 ? a->m[i][3] : 0.0F;
            for (int k = 0; k < 3; k++) v += a->m[i][k] * b->m[k][j];
            r.m[i][j] = v;
        }
    return r;
}

static void draw_model(const Model *x, const RmMtx34 *root, const MeshView *mv)
{
    static RmMtx34 world[RM_MAX_BONES];
    static Mat43 pal[RM_MAX_BONES];
    static u32 parts[1024];
    const BrawlMdl *md = &x->m.mdl;
    if (md->nbones > RM_MAX_BONES || md->ndraws > 1024 || md->skin.nslots > RM_MAX_BONES) return;
    for (u32 b = 0; b < md->nbones; b++) world[b] = mul34(root, &md->bone[b].bind);
    brawl_article_model_palette(&x->m, world, pal);
    u32 np = brawl_article_model_parts(&x->m, parts);
    mesh_draw(x->gpu, parts, np, pal, md->skin.nslots, mv);
}

static void draw(void *ctx, int index, const TrophyView *v)
{
    (void)ctx;
    Slot *s = find_slot(index);
    if (!s || !s->t.ok) return;
    if (!s_stand_tried) {
        s_stand_tried = true;
        model_load(&s_stand, "Stand");
    }
    MeshView mv;
    memset(&mv, 0, sizeof mv);
    mul44(mv.view_proj, v->proj, v->view);
    memcpy(mv.view, v->view, sizeof mv.view);
    Vec3 d = { -0.35F, 0.6F, 0.72F };
    f32 l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    mv.light_dir = (Vec3){ d.x / l, d.y / l, d.z / l };
    for (int c = 0; c < 3; c++) mv.light_col[c] = 0.75F, mv.ambient[c] = 0.6F;
    for (int c = 0; c < 4; c++) mv.tint[c] = 1.0F;
    mv.fog_type = MESH_FOG_NONE;

    const BrawlMdl *md = &s->t.m.mdl;
    // The trophies are authored in the stand's space (its top at y = 0, its axis the origin, all within about 20 units), so
    // every trophy and the stand share one placement and one scale: a wide one overhangs the stand as it does in the game.
    // `fit` normalises that scale by the trophy's height, but never enlarges a short one past the stand's size.
    f32 height = md->bmax.y;
    f32 sc = v->fit > 0.0F ? v->fit / (height > 12.0F ? height : 12.0F) : 1.0F;
    RmMtx34 root = place(sc, v->yaw, 0.0F, 0.0F, 0.0F);
    draw_model(&s->t, &root, &mv);
    if (v->stand && s_stand.ok) {
        RmMtx34 sr = place(sc, v->yaw, 0.0F, 0.0F, 0.0F);
        draw_model(&s_stand, &sr, &mv);
    }
}

void trophy_brawl_register(void)
{
    for (int i = 0; i < SLOTS; i++) s_slot[i].index = -1;
    TrophyProvider p = { .game = MGAME_BRAWL, .count = count, .info = info, .load = load, .draw = draw, .unload = unload };
    trophy_register(&p);
}
