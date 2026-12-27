// vicfx_ult.c — Ultimate's victory-effects backend (vicfx.h): the match's effect layer (ult_vfx.h, an UltVfx of its own
// driven with no World) on the posed body as its puppet (ult_vfx_puppet: owner ULT_VFX_PUPPET, whose joints are the
// body's). The motion's effect script (effect_win1 ..., the same lua2cpp extraction the index and the sounds read) is
// scanned by the match's own scan_script and requested through its emit_script_cmds / spawn_script, frame by frame as a
// match fighter's motion passes them: EFFECT / EFFECT_FOLLOW / FOOT_EFFECT / LANDING_EFFECT and their forms, the
// LAST_EFFECT_SET_* adjustments, EFFECT_OFF_KIND / DETACH_KIND and the sword trails (AFTER_IMAGE4_ON / OFF). The scripts'
// colour blends (FLASH / BURN_COLOR) and the articles and model visibility the game_ / expression_ scripts switch are
// listed in the index and not drawn (docs/ui/victory_fx.md).
//
// The puppet's frame is the scene's: the body's joints taken from the bake's frame (the model turned by the bake's yaw) into
// the model's own, which is the victory scene's world (the winner stands in it with its model z toward the camera, the
// motion turning it as it likes; effect scripts' offsets are the world's: x, y up, z), so a dust 10 units out along -z
// lies where the motion's stick or foot lands, not 10 units to the body's side; the camera gets the turn back
// (claim ult.vfx.puppet-frame).
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "gfx.h"
#include "mesh.h"
#include "sm_hit.h"
#include "ult_acmd.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_model.h"
#include "ult_vfx.h"
#include "vfx_draw.h"
#include "vfx_gl.h"
#include "vicfx.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

#define UVF_BONES 1024

typedef struct UvfSelf {
    UltVfx *u;
    VfxGame g;
    VfxDrawList dl;
    s32 kind, costume;
    f32 yaw;                  // the pose's yaw (radians), taken out of the puppet's joints
    s32 akind;                // the kind `acmd` was translated for (-1 none)
    UltAcmdFile acmd;
    const Script *sc;         // the current motion's effect script (NULL none)
    char motion[VICFX_MOTION];
    f32 done;                 // the script's time requested up to (scan_script's (lo, hi])
    bool posed;
    u64 hash[UVF_BONES];
    Mat43 bone[UVF_BONES];
    u32 nbones;
} UvfSelf;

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

static void *uf_create(s32 kind, s32 costume)
{
    if (kind < 0 || kind >= ULT_NKINDS) return NULL;
    VfxGpu gpu;
    if (!gpu_of(&gpu)) {
        SDL_Log("vicfx: ultimate: the effects pass failed to initialise");
        return NULL;
    }
    UltVfxSetup st;
    memset(&st, 0, sizeof st);
    st.fighters[0] = kUltKindNames[kind], st.nfighters = 1;   // (ef_common and the fighter's package; the next fighter's on demand: ult_vfx_puppet)
    st.port_costume[0] = (signed char)(costume >= 0 && costume < 8 ? costume : 0);
    UvfSelf *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->u = ult_vfx_create(&st, &gpu);
    if (!s->u) {
        SDL_Log("vicfx: ultimate: no effect packages (the game isn't open)");
        free(s);
        return NULL;
    }
    s->g = ult_vfx_game(s->u);
    s->kind = kind, s->costume = costume, s->akind = -1, s->done = -1.0F;
    return s;
}

static void uf_destroy(void *self)
{
    UvfSelf *s = self;
    if (!s) return;
    s->g.destroy(s->g.self);
    vfx_dl_free(&s->dl);
    ult_acmd_file_free(&s->acmd);
    free(s);
}

static void uf_motion_off(UvfSelf *s)
{
    s->sc = NULL, s->motion[0] = 0, s->done = -1.0F;
}

static void uf_reset(void *self)
{
    UvfSelf *s = self;
    ult_vfx_puppet_reset(s->u);
    uf_motion_off(s);
}

static void uf_change(void *self)
{
    UvfSelf *s = self;
    ult_vfx_puppet_change(s->u);
    uf_motion_off(s);
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = n >= 0 ? malloc((size_t)n + 1) : NULL;
    size_t got = t ? fread(t, 1, (size_t)n, f) : 0;
    if (t) t[got] = 0;
    fclose(f);
    return t;
}

// The fighter's scripts (the lua2cpp module's, as uisound/vicfxindex_ult.c reads them), translated once per kind.
static void uf_load_acmd(UvfSelf *s)
{
    if (s->akind == s->kind) return;
    ult_acmd_file_free(&s->acmd);
    memset(&s->acmd, 0, sizeof s->acmd);
    s->akind = s->kind;
    if (!ult_acmd_dir() || s->kind < 0 || s->kind >= ULT_NKINDS) return;
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.acmd", ult_acmd_dir(), kUltKindNames[s->kind]);
    char *text = read_text(path);
    snprintf(path, sizeof path, "%s/common.acmd", ult_acmd_dir());
    char *common = text ? read_text(path) : NULL;
    UltAcmdDiag d;
    memset(&d, 0, sizeof d);
    if (!text || !ult_acmd_translate_ext(text, common, NULL, &s->acmd, &d)) {
        ult_acmd_file_free(&s->acmd);
        memset(&s->acmd, 0, sizeof s->acmd);
        SDL_Log("vicfx: ultimate %s: no effect scripts (ultx acmd)", kUltKindNames[s->kind]);
    }
    free(text);
    free(common);
}

// The pose name -> the effect script's (vicfxindex_ult.c kUxMotions).
static const Script *uf_script(UvfSelf *s, const char *motion)
{
    static const struct { const char *motion, *script; } kMotions[] = {
        { "win1", "win1" }, { "win2", "win2" }, { "win3", "win3" }, { "win1_wait", "win1wait" }, { "win2_wait", "win2wait" },
        { "win3_wait", "win3wait" }, { "appeal_hi", "appealhir" }, { "appeal_s", "appealsr" }, { "appeal_lw", "appeallwr" },
    };
    uf_load_acmd(s);
    const char *suffix = NULL;
    for (u32 i = 0; i < sizeof kMotions / sizeof kMotions[0] && !suffix; i++)
        if (!strcmp(kMotions[i].motion, motion)) suffix = kMotions[i].script;
    if (!suffix || s->kind < 0 || s->kind >= ULT_NKINDS) return NULL;
    const char *name = kUltKindNames[s->kind];
    char sn[48];
    snprintf(sn, sizeof sn, "effect_%s", suffix);
    const u64 hs = ult_hash40(sn), agent = ult_hash40(name);
    for (u32 i = 0; i < s->acmd.n; i++) {
        const UltAcmdScript *a = &s->acmd.s[i];
        if (a->category != ULT_CAT_EFFECT) continue;
        if (strcmp(a->agent, name) && !(!strncmp(a->agent, "0x", 2) && strtoull(a->agent, NULL, 16) == agent)) continue;
        const u64 h = !strncmp(a->name, "0x", 2) ? strtoull(a->name, NULL, 16) : ult_hash40(a->name);
        if (h == hs) return a->script;
    }
    return NULL;
}

// The effect script's commands up to time t (the motion's frame), once each: a match fighter's per-tick scan, here per
// frame the player poses or fires at.
static void uf_run_to(UvfSelf *s, f32 t)
{
    if (!s->sc || !s->posed || t <= s->done) return;
    ult_vfx_puppet_script(s->u, s->sc, s->done, t, 0, 0);
    s->done = t;
}

// The bake's frame -> the scene's: x0 = c x - s z, z0 = s x + c z (the yaw undone).
static bool s_body_frame;   // SM_VICFX_BODYFRAME=1: the old frame (the model's z along +x, no root motion put back), for comparisons
static void to_sim(f32 c, f32 sn, const f32 v[3], f32 out[3])
{
    const f32 x0 = c * v[0] - sn * v[2], z0 = sn * v[0] + c * v[2];
    if (s_body_frame) out[0] = z0, out[1] = v[1], out[2] = -x0;
    else out[0] = x0, out[1] = v[1], out[2] = z0;
}

static void uf_pose(void *self, const VicFxPose *p)
{
    UvfSelf *s = self;
    const UltFighterModel *fm = p->skel.model;
    if (!fm || !p->skel.world) return;
    s_body_frame = getenv("SM_VICFX_BODYFRAME") != NULL;
    s->kind = p->kind;   // (a layer serves the next fighter after a reset: vicfx.c slot_bind)
    s->yaw = p->skel.yaw;
    const f32 c = cosf(s->yaw), sn = sinf(s->yaw);
    u32 n = fm->m.nbones < p->skel.nworld ? fm->m.nbones : p->skel.nworld;
    if (n > UVF_BONES) n = UVF_BONES;
    for (u32 b = 0; b < n; b++) {
        const RmMtx34 *w = &p->skel.world[b];
        for (int k = 0; k < 4; k++) {   // column k of the joint's matrix (an axis' image, then the translation) into the sim's frame
            const f32 v[3] = { w->m[0][k], w->m[1][k], w->m[2][k] };
            to_sim(c, sn, v, s->bone[b].m[k]);
        }
        s->hash[b] = fm->m.bone[b].hash;
    }
    s->nbones = n;
    // The demo pose keeps the body at the origin (its Trans taken out), the effect scripts place theirs from the game's "top", where the body stands by
    // Trans: the puppet's top moves by the same amount the other way (claim ult.vfx.puppet-origin)
    const f32 *rt = p->skel.root;
    UltVfxPuppet pp = { s->kind, p->costume, n, s->hash, s->bone, { -rt[0], -rt[1], -rt[2] } };
    if (s_body_frame) memset(pp.origin, 0, sizeof pp.origin);
    ult_vfx_puppet(s->u, &pp);
    s->posed = true;
    uf_run_to(s, p->skel.t);
}

static void uf_fire(void *self, const VicFxEv *e)
{
    UvfSelf *s = self;
    if (strcmp(s->motion, e->motion)) {   // (the motion's first row: its effect script)
        snprintf(s->motion, sizeof s->motion, "%s", e->motion);
        s->sc = uf_script(s, e->motion);
        s->done = -1.0F;
    }
    uf_run_to(s, e->frame);   // (each row's frame: its commands, and any the scan places a frame off the walk's)
}

// The camera with the turn put back: view * R^-1, R the bake's frame -> the sim's (to_sim; column-major), so the
// puppet's frame draws where the body is.
static void sim_view(const VicFxCam *cam, f32 yaw, VfxView *out)
{
    const f32 c = cosf(yaw), sn = sinf(yaw);
    const f32 r[16] = { c, 0, -sn, 0, 0, 1, 0, 0, sn, 0, c, 0, 0, 0, 0, 1 };
    const f32 rb[16] = { sn, 0, c, 0, 0, 1, 0, 0, -c, 0, sn, 0, 0, 0, 0, 1 };
    f32 v[16];
    mesh_mat_mul(v, cam->view, s_body_frame ? rb : r);
    vfx_view_from_gl(out, v, cam->proj, cam->w, cam->h);
    out->model_zbias = 0.0F;
}

static void uf_step(void *self, const VicFxCam *cam)
{
    UvfSelf *s = self;
    (void)cam;   // (the particles face the view they are drawn with: uv_draw)
    s->g.step(s->g.self, NULL);
}

static void uf_draw(void *self, const VicFxCam *cam)
{
    UvfSelf *s = self;
    VfxView v;
    sim_view(cam, s->yaw, &v);
    vfx_dl_reset(&s->dl);
    s->g.draw(s->g.self, NULL, &v, &s->dl);
    if (!s->dl.nop && !s->dl.nv) return;
    if (getenv("SM_VICFX_BOUNDS")) {   // (debugging: where the draw list lies, in the puppet's frame)
        f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < s->dl.nv; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], s->dl.v[i].pos[k]), mx[k] = fmaxf(mx[k], s->dl.v[i].pos[k]);
        SDL_Log("vicfx: ultimate draw: %u vertices in [%.1f %.1f %.1f] .. [%.1f %.1f %.1f], %u ops", (unsigned)s->dl.nv, (double)mn[0], (double)mn[1],
                (double)mn[2], (double)mx[0], (double)mx[1], (double)mx[2], (unsigned)s->dl.nop);
    }
    const MeshView *lights[VFX_LIGHT_GAMES] = { NULL };
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) vfx_gpu_draw(&s->dl, &v, lights);
    else
#endif
        vfx_gl_draw(&s->dl, &v, lights);
}

static u32 uf_live(void *self)
{
    UvfSelf *s = self;
    return s->g.live ? s->g.live(s->g.self) : 0;
}

const VicFxBackend kVicFxUlt = { "ultimate", uf_create, uf_destroy, uf_reset, uf_pose, uf_fire, uf_change, uf_step, uf_draw, uf_live };
