// vicfx_ssb64.c — SSB64's victory-effects backend (vicfx.h): the match's effect layer (ssb64_vfx.h, an Ssb64Vfx of its own
// driven with no World) on the posed body as its puppet (ssb64_vfx_puppet). The demo motions' MakeEffect commands (38 / 39,
// the four words of gen/ssb64_demo_events.h) go through the match's ftParamMakeEffect dispatch: the joint, the offset and
// its scatter in the joint's space, each effect kind's maker (efManagerSparkleWhiteScaleMakeEffect, DustLight's facing).
// The body's own parts and eyes (40..43) are models.c's (ssb64_parts_demo_at).
//
// The puppet's frame: the bake's yaw taken out of its joints (the game's: the demo fighter facing right, fp->lr = +1 from
// dFTManagerDefaultFighterDesc), so the effects' facing and world directions are the game's; the camera gets the yaw back.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "gfx.h"
#include "mesh.h"
#include "ssb64_model.h"
#include "ssb64_vfx.h"
#include "vfx_draw.h"
#include "vfx_gl.h"
#include "sm_assets.h"   // (SmGame: its lock domain)
#include "vicfx.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

typedef struct SvfxSelf {
    Ssb64Vfx *m;
    VfxGame g;
    VfxDrawList dl;
    s32 kind;
    f32 yaw;                  // the pose's yaw (radians), taken out of the puppet's joints
    Mat43 joint[SSB64_JOINTS];
} SvfxSelf;

static bool gpu_of(VfxGpu *gpu)
{
    memset(gpu, 0, sizeof *gpu);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        if (!vfx_gpu_init()) return false;   // (SSB64's effects draw no meshes: no model callbacks needed)
        *gpu = vfx_gpu_gpu();
        return true;
    }
#endif
    if (!vfx_gl_init()) return false;
    *gpu = vfx_gl_gpu();
    return true;
}

static void *sv_create(s32 kind, s32 costume)
{
    (void)costume;
    VfxGpu gpu;
    if (!gpu_of(&gpu)) {
        SDL_Log("vicfx: ssb64: the effects pass failed to initialise");
        return NULL;
    }
    Ssb64VfxSetup st;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    st.fighter_kinds[0] = kind, st.nfighters = 1, st.gkind = -1;   // (the common bank and files, and the fighter's own)
    SvfxSelf *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->m = ssb64_vfx_create(&st, &gpu);
    if (!s->m) {
        free(s);
        return NULL;
    }
    s->g = ssb64_vfx_game(s->m);
    s->kind = kind;
    return s;
}

static void sv_destroy(void *self)
{
    SvfxSelf *s = self;
    if (!s) return;
    s->g.destroy(s->g.self);
    vfx_dl_free(&s->dl);
    free(s);
}

static void sv_reset(void *self)
{
    SvfxSelf *s = self;
    ssb64_vfx_reset(s->m);
}

// The body's joints (the sim's joint order, Mat43 rows) -> the puppet's, the yaw out.
static void sv_pose(void *self, const VicFxPose *p)
{
    SvfxSelf *s = self;
    if (!p->skel.w43 || !p->skel.nworld) return;
    s->yaw = p->skel.yaw;
    const f32 c = cosf(s->yaw), sn = sinf(s->yaw);
    const u32 n = p->skel.nworld < SSB64_JOINTS ? p->skel.nworld : SSB64_JOINTS;
    for (u32 j = 0; j < n; j++) {
        const Mat43 *w = &p->skel.w43[j];
        Mat43 *o = &s->joint[j];
        // each row (the basis vectors and the translation) turned yaw about y the other way: x' = c x - s z, z' = s x + c z
        for (int r = 0; r < 4; r++) {
            f32 x = w->m[r][0], z = w->m[r][2];
            o->m[r][0] = c * x - sn * z;
            o->m[r][1] = w->m[r][1];
            o->m[r][2] = sn * x + c * z;
        }
    }
    s->kind = p->kind;   // (a layer serves the next fighter after a reset: vicfx.c slot_bind)
    Ssb64VfxPuppet pp = { s->kind, 1, s->joint, n };
    ssb64_vfx_puppet(s->m, &pp);
}

static void sv_fire(void *self, const VicFxEv *e)
{
    SvfxSelf *s = self;
    if (e->kind == VICFX_EFFECT && e->nraw >= 4) ssb64_vfx_puppet_cmd(s->m, e->raw, e->nraw);
    // parts, eyes: the body's (models.c ssb64_parts_demo_at); the demo scripts set no colour animation, item or trail
}

static void sv_change(void *self)
{
    SvfxSelf *s = self;
    ssb64_vfx_puppet_change(s->m);
}

// The camera with the yaw put back: view * Ry(yaw) (column-major), so the puppet's frame draws where the body is.
static void yaw_view(const VicFxCam *cam, f32 yaw, VfxView *out)
{
    const f32 c = cosf(yaw), sn = sinf(yaw);
    const f32 r[16] = { c, 0, -sn, 0, 0, 1, 0, 0, sn, 0, c, 0, 0, 0, 0, 1 };
    f32 v[16];
    mesh_mat_mul(v, cam->view, r);
    vfx_view_from_gl(out, v, cam->proj, cam->w, cam->h);
    out->model_zbias = 0.0F;
}

static void sv_step(void *self, const VicFxCam *cam)
{
    (void)cam;   // (SSB64's particles face the camera at their draw)
    SvfxSelf *s = self;
    s->g.step(s->g.self, NULL);
}

static void sv_draw(void *self, const VicFxCam *cam)
{
    SvfxSelf *s = self;
    VfxView v;
    yaw_view(cam, s->yaw, &v);
    vfx_dl_reset(&s->dl);
    s->g.draw(s->g.self, NULL, &v, &s->dl);
    if (!s->dl.nop && !s->dl.nv) return;
    if (getenv("SM_VICFX_BOUNDS")) {   // (debugging: where the draw list lies, in the puppet's frame)
        f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < s->dl.nv; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], s->dl.v[i].pos[k]), mx[k] = fmaxf(mx[k], s->dl.v[i].pos[k]);
        SDL_Log("vicfx: ssb64 draw: %u vertices in [%.1f %.1f %.1f] .. [%.1f %.1f %.1f], %u ops", (unsigned)s->dl.nv, (double)mn[0], (double)mn[1],
                (double)mn[2], (double)mx[0], (double)mx[1], (double)mx[2], (unsigned)s->dl.nop);
    }
    const MeshView *lights[VFX_LIGHT_GAMES] = { NULL };
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(&s->dl, &v, lights);
    else
#endif
        vfx_gl_draw(&s->dl, &v, lights);
}

static u32 sv_live(void *self)
{
    SvfxSelf *s = self;
    return s->g.live ? s->g.live(s->g.self) : 0;
}

const VicFxBackend kVicFxSsb64 = { "ssb64", sv_create, sv_destroy, sv_reset, sv_pose, sv_fire, sv_change, sv_step, sv_draw, sv_live, SM_GAME_SSB64 };
