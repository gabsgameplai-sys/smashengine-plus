// backdrop_brawl_subspace.c — the Subspace Emissary's last level as a backdrop (backdrop.h "brawl:subspace"): the swirl
// of subspace over its cloud floor, with the lightning, the drifting stardust and the three tornados, drawn from the
// user's own disc.
//
// The model is 420AdvFinal_50stageBase, the level's background model (stage/adventure/420078.pac, its ARC child 1.1 then
// BRRES 2.0; the asset browser's brawl:stage/adventure/420078.pac#1.1/2.0/420AdvFinal_50stageBase, research/assets.md),
// played by its own animations (the CHR0 / CLR0 / SRT0 / VIS0 named after it) on the game's 60 Hz clock. Every one of its
// 72 draws is translucent and writes no depth (z mode LEQUAL, no update): the picture is their order, G3D's (priority,
// brawl_model.c draw_order) over the whole model in one list (BrawlStageFrame.all). Its materials are unlit in effect
// (a lit channel with no lights in its mask: the vertex colour times the ambient register, white), so the view is a white
// ambient and a black light, as an unlit scene.
//
// The level has no camera of its own in the file (the game's follows the players), so the framing is a constant (kEye):
// the eye a little above the players' platform, looking past it into the swirl between the tornados, the field filling
// a 16:9 screen (cover, cropped to the viewport's aspect).
//
// Presentation only (render thread, a current GL context with the mesh pass up): nothing here is sim state.
#include "backdrop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_model.h"
#include "gamedata.h"
#include "mesh.h"

#define SS_FILE "stage/adventure/420078.pac"
#define SS_ARCPATH "1.1/2.0"
#define SS_MODEL "420AdvFinal_50stageBase"
// The loop the backdrop's clock wraps at, in the game's frames: long enough that the model's own animations (which loop
// on their own lengths inside brawl_stage_eval) never visibly restart together, short enough that f32 frames stay exact.
#define SS_PERIOD 36000.0

// The camera (world units; the players' platform is at the origin, inside the ring of tornados, the swirl far behind
// it at -z): far enough back that the platform is small and the tornados frame the swirl, not so far that the space
// plate's edges show at the sides of a 16:9 screen.
static const Vec3 kEye = { 0.0F, 150.0F, 900.0F };
static const Vec3 kAim = { 0.0F, 80.0F, 0.0F };
static const f32 kFovY = 40.0F;          // degrees, for a 16:9 screen
static const f32 kNear = 4.0F, kFar = 120000.0F;

struct Backdrop {
    BrawlStageModel sm;
    MeshGpu *gpu;
    f32 frame;
};

static Backdrop *ss_create(char *err, size_t errlen)
{
    if (!gamedata_is_open(MGAME_BRAWL)) {
        snprintf(err, errlen, "Brawl's data is not open");
        return NULL;
    }
    Backdrop *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    if (!brawl_asset_model_load(&b->sm, SS_FILE, SS_ARCPATH, SS_MODEL, err, errlen)) {
        free(b);
        return NULL;
    }
    b->gpu = mesh_upload(&b->sm.rm);
    if (!b->gpu) {
        snprintf(err, errlen, "%s: upload failed", SS_FILE);
        brawl_stage_model_free(&b->sm);
        free(b);
        return NULL;
    }
    brawl_stage_model_drop_rm(&b->sm);
    return b;
}

static void ss_step(Backdrop *b, f64 t)
{
    // f64 -> f32 only after the wrap, so long runs keep whole frames exact
    b->frame = (f32)fmod(t * 60.0, SS_PERIOD);
}

static void ss_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;   // the backdrop fills the screen: no grid mask
    if (w <= 0 || h <= 0) return;
    const BrawlStageFrame *f = brawl_stage_eval(&b->sm, b->frame);
    if (!f) return;
    Vec3 eye = kEye, aim = kAim;
    f32 fov = kFovY;
    // 16:9 filled edge to edge, cropped to the viewport's aspect (a wider viewport shows less height)
    const f32 screen = 16.0F / 9.0F, a = (f32)w / (f32)h;
    f32 t = tanf(fov * 0.5F * 3.14159265F / 180.0F);
    f32 ty = a > screen ? t * screen / a : t;
    f32 proj[16], view[16];
    mesh_mat_perspective(proj, 2.0F * atanf(ty) * 180.0F / 3.14159265F, a, kNear, kFar);
    mesh_mat_lookat(view, eye, aim, (Vec3){ 0.0F, 1.0F, 0.0F });
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, proj, view);
    memcpy(v.view, view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0F;   // (unlit in effect: a white ambient and a black light)
    v.nlights = 1;
    v.lights[0].pos = (Vec3){ 0.0F, 0.0F, 1.0F };
    v.light_dir = (Vec3){ 0.0F, 0.0F, 1.0F };
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, true);
    for (u32 i = 0; i < f->nmat; i++) mesh_set_part_material(b->gpu, f->mat_part[i], &f->mat[i]);
    mesh_draw(b->gpu, f->all, f->nall, f->pal, f->npal, &v);   // near and far in one list: the game's order
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void ss_destroy(Backdrop *b)
{
    if (!b) return;
    mesh_destroy(b->gpu);
    brawl_stage_model_free(&b->sm);
    free(b);
}

const BackdropDesc kBackdropBrawlSubspace = {
    "brawl:subspace", MGAME_BRAWL, "Brawl Subspace Emissary", ss_create, ss_step, ss_draw, ss_destroy,
};
