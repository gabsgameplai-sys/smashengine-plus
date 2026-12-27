// vicfx_sm4sh.c — Smash 4's victory-effects backend (vicfx.h): the match's effect layer (sm4sh_vfx.h, an Sm4shVfx of its own
// with no World) on the posed body as its puppet (sm4sh_vfx_puppet). The rows of the motions' effect scripts
// (uisound/vicfxindex_sm4sh.c) go back into the commands the match's adapter parses and through the same request code: the
// banks (the common one and the fighter's), the joint numbers' frames, the random offsets, the follow requests riding their
// joints and ending with the motion, the sword trails. The body's own visibility (Model_Changer, the material animations'
// tracks) is models.c's; the articles a motion makes and the colour overlays are listed and not drawn here (docs/ui/victory_fx.md).
//
// The puppet's frame: the bake's yaw taken out and the match's root put in (sm4sh_vfx.h: the model turned to face right, at its
// fighter_param size), so the requests' facing, their offsets and the effects' world directions are the game's; the camera
// gets the root undone and the yaw back.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "gfx.h"
#include "mesh.h"
#include "sm4sh_model.h"
#include "sm4sh_vfx.h"
#include "sm_lock.h"
#include "sm_sim.h"
#include "vfx_draw.h"
#include "vfx_gl.h"
#include "vicfx.h"
#include "vicfxindex_sm4sh.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

typedef struct S4fxSelf {
    Sm4shVfx *v;
    VfxDrawList dl;
    f32 yaw;                  // the pose's yaw (radians), taken out of the puppet's bones
    Mat43 *bone;
    u32 cap;
    const void *model;        // the model the puppet's joints were read for (its fighter: a read under the game's lock)
    bool started;             // a (re)start (reset, change) not drawn yet
    bool unstepped;           // posed (a frame's commands fired) since the last step
} S4fxSelf;


static bool gpu_of(VfxGpu *gpu)
{
    memset(gpu, 0, sizeof *gpu);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        if (!vfx_gpu_init()) return false;
        *gpu = vfx_gpu_gpu();
        return true;
    }
#endif
    if (!vfx_gl_init()) return false;
    *gpu = vfx_gl_gpu();
    return true;
}

static void *s4_create(s32 kind, s32 costume)
{
    (void)kind, (void)costume;
    VfxGpu gpu;
    if (!gpu_of(&gpu)) {
        SDL_Log("vicfx: sm4sh: the effects pass failed to initialise");
        return NULL;
    }
    S4fxSelf *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    Sm4shVfxSetup st;
    memset(&st, 0, sizeof st);   // (no fighters, no stage: the puppet's fighter's bank is read at its first pose)
    sm_lock(SM_GAME_SM4SH);      // (the game's archive: an importer thread may be reading it)
    s->v = sm4sh_vfx_create(&st, &gpu);
    sm_unlock(SM_GAME_SM4SH);
    if (!s->v) {
        free(s);
        return NULL;
    }
    return s;
}

static void s4_destroy(void *self)
{
    S4fxSelf *s = self;
    if (!s) return;
    sm4sh_vfx_game(s->v).destroy(s->v);
    vfx_dl_free(&s->dl);
    free(s->bone);
    free(s);
}

static void s4_reset(void *self)
{
    S4fxSelf *s = self;
    sm4sh_vfx_puppet_reset(s->v);
    s->started = true, s->unstepped = false;
}

// The body's bones (the model's order, RmMtx34 rows) -> the puppet's (Mat43 columns), the yaw out: Ry(-yaw) * w.
static void s4_pose(void *self, const VicFxPose *p)
{
    S4fxSelf *s = self;
    const Sm4shFighterModel *fm = p->skel.model;
    if (!fm || !p->skel.world || !p->skel.nworld) return;
    const u32 n = fm->nbones < p->skel.nworld ? fm->nbones : p->skel.nworld;
    if (n > s->cap) {
        Mat43 *nb = realloc(s->bone, sizeof *nb * n);
        if (!nb) return;
        s->bone = nb, s->cap = n;
    }
    s->yaw = p->skel.yaw;
    const f32 c = cosf(s->yaw), sn = sinf(s->yaw);
    for (u32 j = 0; j < n; j++) {
        const RmMtx34 *w = &p->skel.world[j];
        Mat43 *o = &s->bone[j];
        for (int k = 0; k < 4; k++) {   // column k of the Mat43 is the RmMtx34's column k (rows x, y, z)
            const f32 x = w->m[0][k], y = w->m[1][k], z = w->m[2][k];
            o->m[k][0] = c * x - sn * z;
            o->m[k][1] = y;
            o->m[k][2] = sn * x + c * z;
        }
    }
    Sm4shVfxPuppet pp = { fm->name, s->bone, (const char (*)[64])fm->bone_name, n };
    const bool fresh = s->model != (const void *)fm;   // (another fighter or costume: its bank and joint numbers are read)
    if (fresh) sm_lock(SM_GAME_SM4SH);
    sm4sh_vfx_puppet(s->v, &pp);
    if (fresh) sm_unlock(SM_GAME_SM4SH), s->model = fm;
    s->unstepped = true;
}

static void s4_fire(void *self, const VicFxEv *e)
{
    S4fxSelf *s = self;
    Sm4shVfxCmd c;
    if (!vicfx_sm4sh_cmd(e, &c)) return;   // (articles, visibility, model changers: the body's or not drawn; see the top)
    if (c.verb == S4VFX_VERB_OVERLAY || c.verb == S4VFX_VERB_OVERLAY_OFF) return;   // (the body's colour: not applied to the select screen's model)
    const bool reads = c.verb == S4VFX_VERB_TRAIL;   // (a trail's textures are read at its first use)
    if (reads) sm_lock(SM_GAME_SM4SH);
    const Sm4shVfxStats b = sm4sh_vfx_stats(s->v);
    sm4sh_vfx_puppet_cmd(s->v, &c);
    if (reads) sm_unlock(SM_GAME_SM4SH);
    if (getenv("SM_VICFX_LOG") && (e->kind == VICFX_EFFECT || e->kind == VICFX_TRAIL)) {   // (what the request became: the match's counts)
        const Sm4shVfxStats a = sm4sh_vfx_stats(s->v);
        SDL_Log("vicfx: sm4sh %s@%g %s %08X joint %d: %s", e->motion, (double)e->frame, e->name, (unsigned)e->id, (int)e->bone,
                a.started > b.started ? "started" : a.model_only > b.model_only ? "a model entry (not started)" : a.no_set > b.no_set ? "no emitter set"
                : a.unknown_bank > b.unknown_bank ? "no bank" : e->kind == VICFX_TRAIL ? "trail" : "nothing");
    }
}

static void s4_change(void *self)
{
    S4fxSelf *s = self;
    sm4sh_vfx_puppet_change(s->v);
    s->started = true;
}

// The camera with the yaw put back: view * Ry(yaw) (column-major), so the puppet's frame draws where the body is.
static void yaw_view(const S4fxSelf *s, const VicFxCam *cam, f32 yaw, VfxView *out)
{
    const f32 c = cosf(yaw), sn = sinf(yaw);
    const f32 r[16] = { c, 0, -sn, 0, 0, 1, 0, 0, sn, 0, c, 0, 0, 0, 0, 1 };
    // and the puppet's root undone: (size R)^-1 = R^T / size, a rotation and a uniform scale (sm4sh_vfx_puppet_frame)
    f32 root[16], inv[16], vr[16], v[16];
    sm4sh_vfx_puppet_frame(s->v, root);
    const f32 s2 = root[0] * root[0] + root[1] * root[1] + root[2] * root[2];
    memset(inv, 0, sizeof inv);
    inv[15] = 1.0F;
    for (int cc = 0; cc < 3; cc++)
        for (int rr = 0; rr < 3; rr++) inv[cc * 4 + rr] = s2 > 0.0F ? root[rr * 4 + cc] / s2 : (cc == rr ? 1.0F : 0.0F);
    mesh_mat_mul(vr, cam->view, r);
    mesh_mat_mul(v, vr, inv);
    vfx_view_from_gl(out, v, cam->proj, cam->w, cam->h);
    out->model_zbias = 0.0F;
}

static void s4_step(void *self, const VicFxCam *cam)
{
    (void)cam;   // (the emitters face the camera at their draw)
    S4fxSelf *s = self;
    sm4sh_vfx_puppet_step(s->v);
    s->unstepped = false;
}

static void s4_draw(void *self, const VicFxCam *cam)
{
    S4fxSelf *s = self;
    // (the frame drawn is stepped before it, as the match does: vicfx.c start_motion and slot_frame)
    VfxView v;
    yaw_view(s, cam, s->yaw, &v);
    vfx_dl_reset(&s->dl);
    sm4sh_vfx_puppet_draw(s->v, &v, &s->dl);
    if (!s->dl.nop && !s->dl.nv) return;
    if (getenv("SM_VICFX_BOUNDS")) {   // (debugging: where the draw list lies, in the puppet's frame)
        f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < s->dl.nv; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], s->dl.v[i].pos[k]), mx[k] = fmaxf(mx[k], s->dl.v[i].pos[k]);
        SDL_Log("vicfx: sm4sh draw: %u vertices in [%.1f %.1f %.1f] .. [%.1f %.1f %.1f], %u ops", (unsigned)s->dl.nv, (double)mn[0], (double)mn[1],
                (double)mn[2], (double)mx[0], (double)mx[1], (double)mx[2], (unsigned)s->dl.nop);
    }
    const MeshView *lights[VFX_LIGHT_GAMES] = { NULL };
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(&s->dl, &v, lights);
    else
#endif
        vfx_gl_draw(&s->dl, &v, lights);
}

static u32 s4_live(void *self)
{
    S4fxSelf *s = self;
    return sm4sh_vfx_stats(s->v).live;
}

const VicFxBackend kVicFxSm4sh = { "sm4sh", s4_create, s4_destroy, s4_reset, s4_pose, s4_fire, s4_change, s4_step, s4_draw, s4_live, SM_GAME_SM4SH };
