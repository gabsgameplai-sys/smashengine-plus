// asset_melee_fx.c — see asset_melee_fx.h. One MeleeVfx (the match's effect adapter, melee_vfx.h) of the browser's own,
// driven without a World: melee_vfx_play spawns the asset's effect at a point with no owner, the adapter's step runs one
// game frame, its draw fills a draw list that the effects pass draws (vfx_gl.h / vfx_gpu.h) as in a match. Seeking is a
// replay: melee_vfx_reset (the random streams back at their start) and the steps from frame 0, so a frame is the same
// every time it is shown. Nothing here is a match's: its own clock, its own random streams, no events, no sound (an
// effect's sound is the sim's, never played here).
#include "asset_melee_fx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "gfx.h"
#include "melee_vfx.h"
#include "mesh.h"
#include "vfx_draw.h"
#include "vfx_gl.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

static struct {
    bool tried;
    MeleeVfx *m;
    VfxGame g;
    VfxDrawList dl;
    s32 key;               // the asset replaying (-1 none)
    s32 frame;             // frames stepped since its spawn
    bool spawned;
    f32 pos[3];            // where it was spawned
    char stage[24];        // the stage whose particle bank is loaded (bank 30)
} R = { .key = -1 };

#ifdef SM_GPU
// The gpu backend's model effects are drawn by the mesh renderer (as effects.c does)
static void *mh_create(void *u, const RmModel *rm) { (void)u; return mesh_upload(rm); }
static void mh_destroy(void *u, void *m) { (void)u; mesh_destroy(m); }
static void mh_warm(void *u, const RmModel *rm) { (void)u; mesh_programs_want(rm); }
static void mh_part_material(void *u, void *m, u32 part, const RmDraw *t) { (void)u; mesh_set_part_material(m, part, t); }
static void mh_draw(void *u, void *m, const u32 *parts, u32 np, const Mat43 *pal, u32 npal, const MeshView *mv) { (void)u; mesh_draw(m, parts, np, pal, npal, mv); }
#endif

static bool ensure(void)
{
    if (R.tried) return R.m != NULL;
    R.tried = true;
    VfxGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    bool ok;
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        static const VfxGpuModels kMesh = { mh_create, mh_destroy, mh_warm, mh_part_material, mh_draw, NULL };
        vfx_gpu_set_models(&kMesh);
        ok = vfx_gpu_init();
        if (ok) gpu = vfx_gpu_gpu();
    } else
#endif
    {
        ok = vfx_gl_init();
        if (ok) gpu = vfx_gl_gpu();
    }
    if (!ok) {
        SDL_Log("assets: melee: the effects pass failed to initialise; effects show their models only");
        return false;
    }
    MeleeVfxSetup st;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    R.m = melee_vfx_create(&st, &gpu);   // the common bank now; the others as an effect asks for them
    if (!R.m) {
        SDL_Log("assets: melee: no effect banks");
        return false;
    }
    R.g = melee_vfx_game(R.m);
    return true;
}

void melee_fx_shutdown(void)
{
    if (R.m) R.g.destroy(R.g.self);
    vfx_dl_free(&R.dl);
    memset(&R, 0, sizeof R);
    R.key = -1;
}

// A camera for the emission of screen-facing particles while measuring (the viewer's own while replaying).
static void default_view(VfxView *v)
{
    f32 view[16], proj[16];
    mesh_mat_lookat(view, (Vec3){ 0.0F, 0.0F, 80.0F }, (Vec3){ 0, 0, 0 }, (Vec3){ 0, 1, 0 });
    mesh_mat_perspective(proj, 30.0F, 1.0F, 1.0F, 1000.0F);
    vfx_view_from_gl(v, view, proj, 480, 480);
}

static bool restart(const MeleeAsset *a, s32 key, const f32 pos[3], const VfxView *v)
{
    melee_vfx_reset(R.m);
    mpt_set_camera(melee_vfx_particles(R.m), v);
    if (a->type == MASSET_PTCL && a->a == MELEE_STAGE_PTCL_BANK && strcmp(R.stage, a->file)) {
        melee_vfx_load_stage_bank(R.m, a->file);
        snprintf(R.stage, sizeof R.stage, "%s", a->file);
    }
    u32 what = a->play == MASSET_PLAY_GFX ? MELEE_VFX_PLAY_GFX : a->play == MASSET_PLAY_MODEL ? MELEE_VFX_PLAY_MODEL : MELEE_VFX_PLAY_GEN;
    R.key = key;
    R.frame = 0;
    memcpy(R.pos, pos, sizeof R.pos);
    Vec3 at = { pos[0], pos[1], pos[2] };
    R.spawned = a->play != MASSET_PLAY_NONE && melee_vfx_play(R.m, what, a->play_id, at);
    // a model effect whose effect id our dispatch can't play (or plays without it): the model alone
    if (!R.spawned && a->type == MASSET_EFFECT) R.spawned = melee_vfx_play(R.m, MELEE_VFX_PLAY_MODEL, (u32)a->a * 1000u + (u32)a->b, at);
    return R.spawned;
}

static void step_to(s32 frame, const VfxView *v)
{
    MptSystem *ps = melee_vfx_particles(R.m);
    while (R.frame < frame) {
        mpt_set_camera(ps, v);
        R.g.step(R.g.self, NULL);
        R.frame++;
    }
}

static u32 alive_weight(void)
{
    MeleeVfxStats s = melee_vfx_stats(R.m);
    return s.particles + 8u * s.models;   // (a model effect counts as a few particles: a hexagon is "formed" at its frame 0)
}

bool melee_fx_measure(const MeleeAsset *a, MeleeFxMeasure *out)
{
    memset(out, 0, sizeof *out);
    if (!ensure()) return false;
    VfxView v;
    default_view(&v);
    const f32 origin[3] = { 0, 0, 0 };
    if (!restart(a, -2, origin, &v)) {
        R.key = -1;
        return false;
    }
    out->ok = true;
    f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
    u32 best = 0;
    s32 last = 0;
    for (s32 f = 0; f < MELEE_FX_MAX_FRAMES; f++) {
        step_to(f, &v);
        MeleeVfxStats s = melee_vfx_stats(R.m);
        u32 live = s.particles + s.generators + s.models;
        u32 w = alive_weight();
        if (w > best) best = w, out->peak = f, out->peak_ptcl = s.particles;
        if (live) last = f;
        else if (f > 0) break;
        // every particle quad and model joint drawn up to the frame it is fully formed (the draw list, in world space about the
        // spawn point): the frame a viewer and a thumbnail want (an endless drift would shrink it to dots)
        if (w < best || f > out->peak) continue;
        vfx_dl_reset(&R.dl);
        R.g.draw(R.g.self, NULL, &v, &R.dl);
        for (u32 i = 0; i < R.dl.nv; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], R.dl.v[i].pos[k]), mx[k] = fmaxf(mx[k], R.dl.v[i].pos[k]);
        for (u32 i = 0; i < R.dl.npal; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], R.dl.pal[i].m[3][k]), mx[k] = fmaxf(mx[k], R.dl.pal[i].m[3][k]);
    }
    out->endless = last >= MELEE_FX_MAX_FRAMES - 1;
    out->frames = (f32)(last + 1);
    if (mn[0] <= mx[0]) {
        // at least a few units each way (a point-like effect still gets a frame to sit in)
        for (int k = 0; k < 3; k++) {
            f32 c = 0.5F * (mn[k] + mx[k]), h = fmaxf(0.5F * (mx[k] - mn[k]), 2.0F);
            out->bmin[k] = c - h, out->bmax[k] = c + h;
        }
        out->has_bounds = true;
    }
    R.key = -1;   // (the next replay starts over)
    return true;
}

static void model_lights(MeshView *v, u8 preset)
{
    memset(v, 0, sizeof *v);
    f32 amb = preset == ASSET_LIGHT_FLAT ? 1.0F : preset == ASSET_LIGHT_BACK ? 0.25F : 0.45F;
    v->ambient[0] = v->ambient[1] = v->ambient[2] = amb;
    Vec3 d = preset == ASSET_LIGHT_BACK ? (Vec3){ 0.0F, 0.37F, -0.93F } : (Vec3){ 0.6F, 0.6F, 0.53F };
    v->light_dir = d;
    f32 c = preset == ASSET_LIGHT_FLAT ? 0.0F : preset == ASSET_LIGHT_BACK ? 0.9F : 0.7F;
    v->light_col[0] = v->light_col[1] = v->light_col[2] = c;
}

const VfxDrawList *melee_fx_replay(const MeleeAsset *a, s32 key, f32 frame, const AssetDraw *d)
{
    if (!ensure()) return NULL;
    s32 vp[4] = { 0, 0, 0, 0 };
    mesh_viewport_get(vp);
    VfxView v;
    vfx_view_from_gl(&v, d->view, d->proj, vp[2] > 0 ? (u32)vp[2] : 480u, vp[3] > 0 ? (u32)vp[3] : 480u);
    v.model_zbias = 0.0F;
    const f32 pos[3] = { d->model[12], d->model[13], d->model[14] };
    s32 f = frame > 0.0F ? (s32)floorf(frame) : 0;
    if (R.key != key || f < R.frame || memcmp(pos, R.pos, sizeof pos)) restart(a, key, pos, &v);
    if (!R.spawned) return NULL;
    step_to(f, &v);
    vfx_dl_reset(&R.dl);
    R.g.draw(R.g.self, NULL, &v, &R.dl);
    // the viewer's lighting: the model effects lit by its preset (the game's: the effects' own neutral light)
    MeshView lit;
    const MeshView *lights[VFX_LIGHT_GAMES] = { NULL };
    if (d->light != ASSET_LIGHT_GAME) {
        model_lights(&lit, d->light);
        lights[SM_GAME_MELEE] = &lit;
        for (u32 i = 0; i < R.dl.nop; i++)
            if (R.dl.op[i].kind == VFX_OP_MODEL) R.dl.op[i].mflags |= VFX_MODEL_FIGHTER_LIGHT, R.dl.op[i].game = SM_GAME_MELEE;
    }
    if (!(d->flags & ASSET_DRAW_NO_SHADE)) {
#ifdef SM_GPU
        if (!gfx_backend_is_gl()) vfx_gpu_draw(&R.dl, &v, lights);
        else
#endif
            vfx_gl_draw(&R.dl, &v, lights);
    }
    return &R.dl;
}

void melee_fx_live(u32 *particles, u32 *generators, u32 *models)
{
    MeleeVfxStats s = R.m ? melee_vfx_stats(R.m) : (MeleeVfxStats){ 0 };
    if (particles) *particles = s.particles;
    if (generators) *generators = s.generators;
    if (models) *models = s.models;
}
