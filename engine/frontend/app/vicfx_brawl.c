// vicfx_brawl.c — Brawl's victory-effects backend (vicfx.h): the match's effect layer (brawl_vfx.h, a BrawlVfx of its own
// driven with no World, as the asset browser's replay is) on the posed body as its puppet (brawl_vfx_puppet). The index's
// graphic-effect rows (11 00 / 01 / 02 / 19 / 1A..1C, 11 15) and Sword Glows (11 03 / 04 / 05) go back to the events the sim
// leaves for those commands (brawl_fxevent.h) and run through the match's v_spawn: the follow and placement rules, the random
// offsets and rotations, the end with the action, the trails and their glows; the effects ride the puppet's nodes as they
// ride a match fighter's. The model changer (0B 00 / 01) and the eyes are models.c's (brawl_model_parts, the motion's
// texture animations). Props (10 xx articles), the flash overlay (21 xx) and 11 1E are listed and not drawn here yet.
//
// The puppet's frame: the bake's yaw taken out and the fighter turned to face right as in a match (models face +z, a match
// fighter facing right is turned +90 degrees about y), so the effects' world directions are the game's; the camera gets the
// turn back. Brawl's units; the body is posed at scale 1 (the model scale is not applied: divergence in victory_fx.md).
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "brawl_fxevent.h"
#include "brawl_vfx.h"
#include "gfx.h"
#include "mesh.h"
#include "vfx_draw.h"
#include "vfx_gl.h"
#include "sm_assets.h"   // (SmGame: its lock domain)
#include "vicfx.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

#define BV_PUPPET_NODES 200   // (SM_MAX_BONES)

typedef struct BvfxSelf {
    BrawlVfx *b;
    VfxGame g;
    VfxDrawList dl;
    s32 kind;
    f32 turn;                 // the turn about y from the bake's frame to the match's (radians): pi/2 - the pose's yaw
    f32 node[BV_PUPPET_NODES][3][4];
} BvfxSelf;

#ifdef SM_GPU
static void *mh_create(void *u, const RmModel *rm) { (void)u; return mesh_upload(rm); }
static void mh_destroy(void *u, void *m) { (void)u; mesh_destroy(m); }
static void mh_warm(void *u, const RmModel *rm) { (void)u; mesh_programs_want(rm); }
static void mh_part_material(void *u, void *m, u32 part, const RmDraw *t) { (void)u; mesh_set_part_material(m, part, t); }
static void mh_draw(void *u, void *m, const u32 *parts, u32 np, const Mat43 *pal, u32 npal, const MeshView *mv) { (void)u; mesh_draw(m, parts, np, pal, npal, mv); }
#endif

// (as vicfx_melee.c: the gpu backend's effects pass with the mesh renderer for the model effects, else GL's)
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

static void *bv_create(s32 kind, s32 costume)
{
    (void)costume;
    VfxGpu gpu;
    if (!gpu_of(&gpu)) {
        SDL_Log("vicfx: brawl: the effects pass failed to initialise");
        return NULL;
    }
    BrawlVfxSetup st;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    st.fighter_kinds[0] = kind, st.nfighters = 1;   // (ef_common and the fighter's own bank; another fighter's loads on demand)
    BvfxSelf *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->b = brawl_vfx_create(&st, &gpu);
    if (!s->b) {
        free(s);
        return NULL;
    }
    s->g = brawl_vfx_game(s->b);
    s->kind = kind;
    s->turn = 1.5707964F;
    return s;
}

static void bv_destroy(void *self)
{
    BvfxSelf *s = self;
    if (!s) return;
    s->g.destroy(s->g.self);
    vfx_dl_free(&s->dl);
    free(s);
}

static void bv_reset(void *self)
{
    BvfxSelf *s = self;
    brawl_vfx_reset(s->b);
}

// The body's joints (the model's node order: the script's node ids, brawl_skel's) turned into the match's frame.
static void bv_pose(void *self, const VicFxPose *p)
{
    BvfxSelf *s = self;
    if (!p->skel.world || !p->skel.nworld) return;
    s->turn = 1.5707964F - p->skel.yaw;
    const f32 c = cosf(s->turn), sn = sinf(s->turn);
    const u32 n = p->skel.nworld < BV_PUPPET_NODES ? p->skel.nworld : BV_PUPPET_NODES;
    for (u32 j = 0; j < n; j++) {
        const RmMtx34 *w = &p->skel.world[j];
        f32 (*o)[4] = s->node[j];
        // Ry(turn) * w: x' = c x + s z, z' = -s x + c z
        for (int k = 0; k < 4; k++) {
            f32 x = w->m[0][k], z = w->m[2][k];
            o[0][k] = c * x + sn * z;
            o[1][k] = w->m[1][k];
            o[2][k] = -sn * x + c * z;
        }
    }
    s->kind = p->kind;   // (a layer serves the next fighter after a reset: vicfx.c slot_bind)
    BrawlVfxPuppet pp = { s->kind, (const f32 (*)[3][4])s->node, n };
    brawl_vfx_puppet(s->b, &pp);
}

static u32 fb(f32 v)
{
    u32 u;
    memcpy(&u, &v, sizeof u);
    return u;
}

// An index row back to the event the sim leaves for its command (brawl_fxevent.h; the collector's columns: vicfxindex_brawl.c).
static void bv_fire(void *self, const VicFxEv *e)
{
    BvfxSelf *s = self;
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    if (e->kind == VICFX_EFFECT && e->nraw >= 1) {
        a[BGFX_WORD] = e->raw[0], a[BGFX_ID] = (u32)e->id, a[BGFX_BONE] = (u32)e->bone;
        for (int i = 0; i < 3; i++) a[BGFX_POS + i] = fb(e->off[i]), a[BGFX_ROT + i] = fb(e->rot[i]);
        a[BGFX_SCALE] = fb(e->scale);
        a[BGFX_FLAGS] = (u32)e->b;
        if (e->nraw >= 7)
            for (int i = 0; i < 3; i++) a[BGFX_RPOS + i] = e->raw[1 + i], a[BGFX_RROT + i] = e->raw[4 + i];
        brawl_vfx_puppet_event(s->b, (u32)e->a, a, BGFX_NARGS);
    } else if (e->kind == VICFX_EFFECT_STOP && e->nraw >= 1) {
        a[BGFX_WORD] = e->raw[0], a[BGFX_ID] = (u32)e->id, a[BGFX_POS] = e->a != 0, a[BGFX_POS + 1] = e->b != 0;
        brawl_vfx_puppet_event(s->b, 0x1115, a, 5);
    } else if (e->kind == VICFX_TRAIL && e->b && e->nraw >= 8) {
        a[BGFX_WORD] = e->raw[0];
        a[BTR_TYPE] = (u32)e->a, a[BTR_COUNT] = e->raw[1], a[BTR_NODE1] = (u32)e->bone, a[BTR_NODE2] = e->raw[2];
        for (int i = 0; i < 3; i++) a[BTR_OFF1 + i] = fb(e->off[i]), a[BTR_OFF2 + i] = e->raw[3 + i];
        a[BTR_FLAGS] = e->raw[6] & 1, a[BTR_SIDES] = (e->raw[6] >> 8) & 0xFF, a[BTR_AXIS] = (e->raw[6] >> 16) & 0xFF, a[BTR_RADIUS] = e->raw[7];
        a[BTR_ATTACH] = (u32)e->id;
        brawl_vfx_puppet_event(s->b, e->raw[0] >> 16, a, BTR_NARGS);
    } else if (e->kind == VICFX_TRAIL && !e->b) {
        a[BGFX_WORD] = 0x11050000u, a[1] = (u32)e->a;
        brawl_vfx_puppet_event(s->b, 0x1105, a, 2);
    }
    // parts and faces: the body's (models.c); props, the flash overlay: listed, not drawn here
}

static void bv_change(void *self)
{
    BvfxSelf *s = self;
    brawl_vfx_puppet_change(s->b);
}

// The camera turned with the puppet: view * Ry(-turn) (column-major), so the match's frame draws where the body is.
static void turn_view(const VicFxCam *cam, f32 turn, VfxView *out)
{
    const f32 c = cosf(-turn), sn = sinf(-turn);
    const f32 r[16] = { c, 0, -sn, 0, 0, 1, 0, 0, sn, 0, c, 0, 0, 0, 0, 1 };   // Ry(-turn)
    f32 v[16];
    mesh_mat_mul(v, cam->view, r);
    vfx_view_from_gl(out, v, cam->proj, cam->w, cam->h);
    out->model_zbias = 0.0F;
}

static void bv_step(void *self, const VicFxCam *cam)
{
    BvfxSelf *s = self;
    VfxView v;
    turn_view(cam, s->turn, &v);
    brawl_vfx_set_view(s->b, &v);
    s->g.step(s->g.self, NULL);
}

static void bv_draw(void *self, const VicFxCam *cam)
{
    BvfxSelf *s = self;
    VfxView v;
    turn_view(cam, s->turn, &v);
    vfx_dl_reset(&s->dl);
    s->g.draw(s->g.self, NULL, &v, &s->dl);
    if (!s->dl.nop && !s->dl.nv) return;
    if (getenv("SM_VICFX_BOUNDS")) {   // (debugging: where the draw list lies, in the puppet's frame)
        f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < s->dl.nv; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], s->dl.v[i].pos[k]), mx[k] = fmaxf(mx[k], s->dl.v[i].pos[k]);
        SDL_Log("vicfx: brawl draw: %u vertices in [%.1f %.1f %.1f] .. [%.1f %.1f %.1f], %u ops", (unsigned)s->dl.nv, (double)mn[0], (double)mn[1],
                (double)mn[2], (double)mx[0], (double)mx[1], (double)mx[2], (unsigned)s->dl.nop);
    }
    const MeshView *lights[VFX_LIGHT_GAMES] = { NULL };
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(&s->dl, &v, lights);
    else
#endif
        vfx_gl_draw(&s->dl, &v, lights);
}

static u32 bv_live(void *self)
{
    BvfxSelf *s = self;
    u32 particles = 0, instances = 0, models = 0;
    brawl_vfx_live(s->b, &particles, &instances, &models);
    return particles + instances;
}

bool vicfx_brawl_code_fx(s32 kind) { return kind == 0x21; }   // (Lucario: his hand aura, made by his code at his start)

const VicFxBackend kVicFxBrawl = { "brawl", bv_create, bv_destroy, bv_reset, bv_pose, bv_fire, bv_change, bv_step, bv_draw, bv_live, SM_GAME_BRAWL };
