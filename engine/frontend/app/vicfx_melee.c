// vicfx_melee.c — Melee's victory-effects backend (vicfx.h): the match's effect layer (melee_vfx.h, a MeleeVfx of its
// own driven with no World, as the asset browser's replay is) on the posed body as its puppet. The demo motions' GFX
// commands (0x0A) run through the match's ftCo_8009F834 arithmetic (the bone, the offset and random range, each id's
// spawn kind and arguments), the sword trail (0x31) through its afterimage; the effects ride the puppet's joints as they
// ride a match fighter's. The body's own parts and faces (1F / 20 / 21 / 28) are models.c's (melee_parts_demo_at).
//
// The puppet's frame: the bake's yaw taken out (the game's own: the fighter facing right, Melee's units), so the effects'
// facing arguments and world directions are the game's; the camera gets the yaw back.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "gfx.h"
#include "melee_model.h"
#include "melee_vfx.h"
#include "mesh.h"
#include "vfx_draw.h"
#include "vfx_gl.h"
#include "vicfx.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

typedef struct MvfxSelf {
    MeleeVfx *m;
    VfxGame g;
    VfxDrawList dl;
    s32 kind;
    f32 yaw;                  // the pose's yaw (radians), taken out of the puppet's joints
    RmMtx34 joint[MELEE_VFX_PUPPET_JOINTS];
} MvfxSelf;

#ifdef SM_GPU
static void *mh_create(void *u, const RmModel *rm) { (void)u; return mesh_upload(rm); }
static void mh_destroy(void *u, void *m) { (void)u; mesh_destroy(m); }
static void mh_warm(void *u, const RmModel *rm) { (void)u; mesh_programs_want(rm); }
static void mh_part_material(void *u, void *m, u32 part, const RmDraw *t) { (void)u; mesh_set_part_material(m, part, t); }
static void mh_draw(void *u, void *m, const u32 *parts, u32 np, const Mat43 *pal, u32 npal, const MeshView *mv) { (void)u; mesh_draw(m, parts, np, pal, npal, mv); }
#endif

static bool gpu_of(VfxGpu *gpu)
{
    memset(gpu, 0, sizeof *gpu);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        static const VfxGpuModels kMesh = { mh_create, mh_destroy, mh_warm, mh_part_material, mh_draw, NULL };
        vfx_gpu_set_models(&kMesh);
        if (!vfx_gpu_init()) return false;
        *gpu = vfx_gpu_gpu();
        return true;
    }
#endif
    if (!vfx_gl_init()) return false;
    *gpu = vfx_gl_gpu();
    return true;
}

static void *mv_create(s32 kind, s32 costume)
{
    (void)costume;
    VfxGpu gpu;
    if (!gpu_of(&gpu)) {
        SDL_Log("vicfx: melee: the effects pass failed to initialise");
        return NULL;
    }
    MeleeVfxSetup st;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    st.fighter_kinds[0] = kind, st.nfighters = 1;   // (the common bank and the fighter's own)
    MvfxSelf *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->m = melee_vfx_create(&st, &gpu);
    if (!s->m) {
        free(s);
        return NULL;
    }
    s->g = melee_vfx_game(s->m);
    s->kind = kind;
    return s;
}

static void mv_destroy(void *self)
{
    MvfxSelf *s = self;
    if (!s) return;
    s->g.destroy(s->g.self);
    vfx_dl_free(&s->dl);
    free(s);
}

static void mv_reset(void *self)
{
    MvfxSelf *s = self;
    melee_vfx_reset(s->m);
}

// The body's joints (model joint order) -> the puppet's by the sim's joint index (MeleeFighterModel.joint_part), the yaw out.
static void mv_pose(void *self, const VicFxPose *p)
{
    MvfxSelf *s = self;
    const MeleeFighterModel *fm = p->skel.model;
    if (!fm || !p->skel.world) return;
    s->yaw = p->skel.yaw;
    const f32 c = cosf(s->yaw), sn = sinf(s->yaw);
    u32 n = fm->skel.njoints < p->skel.nworld ? fm->skel.njoints : p->skel.nworld, top = 0;
    memset(s->joint, 0, sizeof s->joint);
    for (u32 j = 0; j < n; j++) {
        u32 part = fm->joint_part ? fm->joint_part[j] : j;
        if (part >= MELEE_VFX_PUPPET_JOINTS) continue;
        const RmMtx34 *w = &p->skel.world[j];
        RmMtx34 *o = &s->joint[part];
        // Ry(-yaw) * w: x' = c x - s z, z' = s x + c z (the pose turned yaw about y the other way)
        for (int k = 0; k < 4; k++) {
            f32 x = w->m[0][k], z = w->m[2][k];
            o->m[0][k] = c * x - sn * z;
            o->m[1][k] = w->m[1][k];
            o->m[2][k] = sn * x + c * z;
        }
        if (part + 1 > top) top = part + 1;
    }
    s->kind = p->kind;   // (a layer serves the next fighter after a reset: vicfx.c slot_bind)
    MeleeVfxPuppet pp = { s->kind, 1.0F, fm->model_scale > 0.0F ? fm->model_scale : 1.0F, s->joint, top };
    melee_vfx_puppet(s->m, &pp);
}

static void mv_fire(void *self, const VicFxEv *e)
{
    MvfxSelf *s = self;
    if ((e->kind == VICFX_EFFECT || e->kind == VICFX_TRAIL) && e->nraw) melee_vfx_puppet_cmd(s->m, e->raw, e->nraw);
    // parts, faces: the body's (models.c); Melee's demo rows list no props, visibility or colour commands
}

static void mv_change(void *self)
{
    MvfxSelf *s = self;
    melee_vfx_puppet_change(s->m);
}

// The camera with the yaw put back: view * Ry(yaw) (column-major), so the puppet's frame draws where the body is.
static void yaw_view(const VicFxCam *cam, f32 yaw, VfxView *out)
{
    const f32 c = cosf(yaw), sn = sinf(yaw);
    // Ry(yaw), column-major: x' = c x + s z, z' = -s x + c z
    const f32 r[16] = { c, 0, -sn, 0, 0, 1, 0, 0, sn, 0, c, 0, 0, 0, 0, 1 };
    f32 v[16];
    mesh_mat_mul(v, cam->view, r);
    vfx_view_from_gl(out, v, cam->proj, cam->w, cam->h);
    out->model_zbias = 0.0F;
}

static void mv_step(void *self, const VicFxCam *cam)
{
    MvfxSelf *s = self;
    VfxView v;
    yaw_view(cam, s->yaw, &v);
    mpt_set_camera(melee_vfx_particles(s->m), &v);
    s->g.step(s->g.self, NULL);
}

static void mv_draw(void *self, const VicFxCam *cam)
{
    MvfxSelf *s = self;
    VfxView v;
    yaw_view(cam, s->yaw, &v);
    vfx_dl_reset(&s->dl);
    s->g.draw(s->g.self, NULL, &v, &s->dl);
    if (!s->dl.nop && !s->dl.nv) return;
    if (getenv("SM_VICFX_BOUNDS")) {   // (debugging: where the draw list lies, in the puppet's frame)
        f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < s->dl.nv; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], s->dl.v[i].pos[k]), mx[k] = fmaxf(mx[k], s->dl.v[i].pos[k]);
        SDL_Log("vicfx: melee draw: %u vertices in [%.1f %.1f %.1f] .. [%.1f %.1f %.1f], %u ops", (unsigned)s->dl.nv, (double)mn[0], (double)mn[1],
                (double)mn[2], (double)mx[0], (double)mx[1], (double)mx[2], (unsigned)s->dl.nop);
    }
    const MeshView *lights[VFX_LIGHT_GAMES] = { NULL };
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(&s->dl, &v, lights);
    else
#endif
        vfx_gl_draw(&s->dl, &v, lights);
}

static u32 mv_live(void *self)
{
    MvfxSelf *s = self;
    MeleeVfxStats st = melee_vfx_stats(s->m);
    return st.particles + st.models + st.generators + st.trails;
}

const VicFxBackend kVicFxMelee = { "melee", mv_create, mv_destroy, mv_reset, mv_pose, mv_fire, mv_change, mv_step, mv_draw, mv_live };
