// readygo_melee.c — Melee's match signs (readygo.h): the countdown's "Ready" and "GO!" and the match end's "GAME!" (and
// "TIME!"), the HUD's own models, drawn from the user's disc (IfAll.usd / .dat). The end is described at kEntry.
//
// What the game does (ref: melee src/melee/if/if_2F6E.c, if_2F72.c, ifall.c; gm/gmvs.c):
//   - ifStatus_802F7134 loads IfAll's ScInfCnt_scene_models (eight DynamicModelDescs: the time-up, ready, go, game and
//     other signs); gm_Scene_Vs_OnEnter makes entry 3, "Ready", as the fighters spawn (ifStatus_802F6EA4: its joint with
//     its anim joint, material and shape animations set 0, HSD_JObjReqAnimAll(0) and one HSD_JObjAnimAll);
//   - its proc (if_802F73C4 -> fn_802F7288) advances the animation a frame a frame and plays its voice at its frame
//     (ifStatus_803F9628: "Ready" 0x7C85D at 0); when the animation ends (lb_8000B09C) the end callback fn_8016B7F8
//     unlocks the fighters and makes entry 4, "GO!" (its voice 0x7C857 at its frame 10), which goes when its own
//     animation ends;
//   - ifAll_802F390C draws them (GX link 11) under the HUD's camera, ScInfDmg_scene_data's camera 0, lit by its light 0.
// Here: the same two models posed by the same animations at the World's tick (sm_start.c's Melee countdown: "Ready" from
// tick 0 to GO, "GO!" from GO), drawn with that camera over the match; the voices are the narrator's (SM_EV_NARRATE).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "backdrop.h"
#include "melee_dat.h"
#include "melee_game.h"
#include "melee_hsd.h"
#include "melee_model.h"
#include "mesh.h"
#include "readygo.h"
#include "readygo_game.h"
#include "sm_be.h"
#include "sm_start.h"

#define RG_LIGHTS 4
enum { SIGN_READY, SIGN_GO, SIGN_GAME, SIGN_TIME, SIGNS, SIGNS_START = SIGN_GAME };
// ScInfCnt_scene_models' "Ready", "GO!", "GAME!" and "TIME!" (ifStatus_803F9628 entries 3, 4, 5, 0: voices 0x7C85D,
// 0x7C857, 0x7C855, 0x7C860)
static const u32 kEntry[SIGNS] = { 3, 4, 5, 0 };
// The match's end (ref: melee src/melee/gm/gmvs.c fn_8016CFE0 -> ifStatus_802F7034, if/if_2F6E.c): when
// gm_GetMatchOutcome decides the match, ifStatus_802F7034 makes entry 5, "GAME!" (entry 0, "TIME!", on a time out), and
// gm_SetDbPauseFlag(4) freezes the match. Its proc (if_802F74D0) plays the voice at its frame 8 and, unlike Ready / GO!'s,
// keeps the model at its animation's last frame. fn_8016D634 then waits start.xD frames (gm_SetupRulesDefaults: 110;
// state.unk_30++ <= xD: 111) before the results scene (gm_801A4B60). Here: from the deciding tick (GAME! timer 1 =
// frame 0), held at its end until the results open (the GAME! window, ui/vtrans.h: 133 ticks, the game's ~112).

typedef struct RgModel {
    HsdModel hsd;
    HsdAnimLib *anim;
    MeshGpu *gpu;
    s32 *dobj_part;
    u8 *was_mat;
    HsdAnimSlot *slot;
    HsdPose pose;
    Mat43 *pal;
    u32 *parts;
    f32 end;   // the animation's last frame
    bool ok;
} RgModel;

struct RgSign {
    DataArena a;
    MeleeDat d;
    RgModel m[SIGNS];
    // the HUD's camera (HSD_CObjDesc): perspective (fovy, aspect) or orthographic (top, bottom, left, right)
    u16 proj;
    Vec3 eye, at;
    f32 roll, znear, zfar, p[4];
    MeleeLight lights[RG_LIGHTS];
    u32 nlights;
};

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 R32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }
static f32 RF(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_f32(data_ptr(a, v)) : 0.0F; }

static void model_free(RgModel *m)
{
    if (m->gpu) mesh_destroy(m->gpu);
    hsd_anim_free(m->anim);
    hsd_pose_free(&m->pose);
    hsd_model_close(&m->hsd);
    free(m->dobj_part), free(m->was_mat), free(m->slot), free(m->pal), free(m->parts);
    memset(m, 0, sizeof *m);
}

static void melee_destroy(RgSign *g)
{
    if (!g) return;
    for (s32 i = 0; i < SIGNS; i++) model_free(&g->m[i]);
    data_arena_free(&g->a);
    free(g);
}

// A DynamicModelDesc (sc/types.h: joint, anims, matanims, shapeanims; each anim list's set 0 is the one
// lb_8000C0E8(jobj, 0, desc) adds) as a posable model.
static bool model_load(RgSign *g, RgModel *m, DataAddr desc)
{
    const DataArena *a = &g->a;
    DataAddr joint = R32(a, desc), al = R32(a, desc + 4), ml = R32(a, desc + 8);
    DataAddr aj = al ? R32(a, al) : 0, mj = ml ? R32(a, ml) : 0;
    if (!joint || !hsd_model_open(&m->hsd, a, joint, mj)) return false;
    HsdModel *h = &m->hsd;
    RmModel rm;
    rm_init(&rm);
    m->anim = hsd_anim_compile(h, &rm, joint, &aj, &mj, NULL, 1);
    u32 nd = h->ndobj ? h->ndobj : 1, nj = h->tree.n ? h->tree.n : 1;
    m->dobj_part = malloc(sizeof *m->dobj_part * nd);
    m->was_mat = calloc(nd, 1);
    m->parts = malloc(sizeof *m->parts * nd);
    m->slot = malloc(sizeof *m->slot * nj);
    for (u32 i = 0; i < h->ndobj; i++) m->dobj_part[i] = hsd_model_dobj(h, i, &rm, 0.0F, NULL);
    for (u32 j = 0; j < h->tree.n; j++) m->slot[j] = (HsdAnimSlot){ 0, 0, 3, 0.0F, 0.0F, 1.0F };   // set 0 from frame 0, held at its end
    m->pal = calloc(h->skin.nslots ? h->skin.nslots : 1, sizeof *m->pal);
    hsd_pose_init(&m->pose, h->tree.n);
    m->gpu = mesh_upload(&rm);
    rm_free(&rm);
    if (!m->anim || !m->gpu) return false;
    // the sign goes when its animation ends (lb_8000B09C): the longest track of the model's joints and materials
    m->end = 0.0F;
    for (u32 j = 0; j < h->tree.n; j++)
        for (u32 mask = 1; mask <= 2; mask++) {
            f32 e = hsd_anim_end(m->anim, h, 0, j, mask);
            if (e > m->end) m->end = e;
        }
    m->ok = true;
    return true;
}

// HSD_CameraDesc (cobj.h): +0x6 the projection type (1 perspective, 3 orthographic), +0x18 eye WObjDesc, +0x1C interest
// WObjDesc (their position at +4), +0x20 roll, +0x28 near, +0x2C far, +0x30 the projection's four (perspective: fovy,
// aspect; orthographic: top, bottom, left, right).
static bool camera_load(RgSign *g, DataAddr cam)
{
    const DataArena *a = &g->a;
    if (!cam || !in_arena(a, cam, 0x40)) return false;
    g->proj = (u16)(R32(a, cam + 4) & 0xFFFFu);
    DataAddr e = R32(a, cam + 0x18), i = R32(a, cam + 0x1C);
    if (!e || !i || (g->proj != 1 && g->proj != 3)) return false;
    g->eye = (Vec3){ RF(a, e + 4), RF(a, e + 8), RF(a, e + 12) };
    g->at = (Vec3){ RF(a, i + 4), RF(a, i + 8), RF(a, i + 12) };
    g->roll = RF(a, cam + 0x20);
    g->znear = RF(a, cam + 0x28), g->zfar = RF(a, cam + 0x2C);
    for (int k = 0; k < 4; k++) g->p[k] = RF(a, cam + 0x30 + 4u * (u32)k);
    return g->zfar > g->znear;
}

static RgSign *melee_create(char *err, size_t errlen)
{
    if (!melee_is_open()) {
        snprintf(err, errlen, "Melee's disc isn't open");
        return NULL;
    }
    // ifAll_802F390C loads "IfAll" through lbArchive_80016F80 (the .usd on a US disc)
    const char *file = "IfAll.usd";
    u32 size = 0;
    u8 *buf = melee_read_file(file, &size);
    if (!buf) buf = melee_read_file(file = "IfAll.dat", &size);
    if (!buf) {
        snprintf(err, errlen, "no IfAll.usd / .dat on the disc");
        return NULL;
    }
    RgSign *g = calloc(1, sizeof *g);
    data_arena_init(&g->a, size + 256);
    bool ok = melee_dat_load(&g->a, buf, size, &g->d);
    free(buf);
    DataAddr models = ok ? melee_dat_root(&g->d, "ScInfCnt_scene_models") : 0;
    DataAddr scene = ok ? melee_dat_root(&g->d, "ScInfDmg_scene_data") : 0;
    if (!models || !scene) {
        snprintf(err, errlen, "%s: no ScInfCnt_scene_models / ScInfDmg_scene_data", file);
        melee_destroy(g);
        return NULL;
    }
    // SceneDesc (sc/types.h): models, cameras (SceneCameraDesc: desc, anims), lights (LightList*[]), fogs
    DataAddr cams = R32(&g->a, scene + 4);
    if (!cams || !camera_load(g, R32(&g->a, cams))) {
        snprintf(err, errlen, "%s: ScInfDmg_scene_data has no camera this reads", file);
        melee_destroy(g);
        return NULL;
    }
    g->nlights = melee_lights_load(&g->a, R32(&g->a, scene + 8), 1.0F, g->lights, RG_LIGHTS);
    for (s32 i = 0; i < SIGNS; i++)
        if (!model_load(g, &g->m[i], R32(&g->a, models + 4u * kEntry[i]))) {
            if (i >= SIGNS_START) {   // (an end sign missing: the UI's GAME! for it, the countdown kept)
                SDL_Log("match signs: Melee: ScInfCnt_scene_models[%u] didn't import", (unsigned)kEntry[i]);
                continue;
            }
            snprintf(err, errlen, "%s: ScInfCnt_scene_models[%u] didn't import", file, (unsigned)kEntry[i]);
            melee_destroy(g);
            return NULL;
        }
    SDL_Log("match signs: Melee: IfAll's Ready (%.0f frames), GO! (%.0f), GAME! (%.0f), TIME! (%.0f), camera type %u",
            (double)g->m[SIGN_READY].end, (double)g->m[SIGN_GO].end, (double)g->m[SIGN_GAME].end, (double)g->m[SIGN_TIME].end,
            (unsigned)g->proj);
    return g;
}

static void ortho(f32 *m, f32 l, f32 r, f32 b, f32 t, f32 n, f32 f)
{
    memset(m, 0, 16 * sizeof *m);
    m[0] = 2.0F / (r - l), m[5] = 2.0F / (t - b), m[10] = -2.0F / (f - n);
    m[12] = -(r + l) / (r - l), m[13] = -(t + b) / (t - b), m[14] = -(f + n) / (f - n), m[15] = 1.0F;
}

static void model_draw(RgSign *g, RgModel *m, f32 frame, s32 x, s32 y, s32 w, s32 h);

static void melee_draw(RgSign *g, u32 t, s32 x, s32 y, s32 w, s32 h)
{
    if (!g || w <= 0 || h <= 0) return;
    const SmCountdown *cd = sm_countdown(SM_GAME_MELEE);
    s32 which = t < cd->go ? SIGN_READY : SIGN_GO;
    RgModel *m = &g->m[which];
    f32 frame = (f32)(which == SIGN_READY ? t : t - cd->go);
    if (!m->ok || frame > m->end) return;
    model_draw(g, m, frame, x, y, w, h);
}

static bool melee_draw_end(RgSign *g, s32 kind, u32 timer, s32 x, s32 y, s32 w, s32 h)
{
    const s32 which = kind == RG_END_GAME ? SIGN_GAME : kind == RG_END_TIME ? SIGN_TIME : -1;
    if (!g || which < 0 || !g->m[which].ok) return false;
    RgModel *m = &g->m[which];
    if (timer < 1 || w <= 0 || h <= 0) return true;
    f32 frame = (f32)(timer - 1u);
    if (frame > m->end) frame = m->end;   // (held at its last frame)
    model_draw(g, m, frame, x, y, w, h);
    return true;
}

static void model_draw(RgSign *g, RgModel *m, f32 frame, s32 x, s32 y, s32 w, s32 h)
{
    HsdModel *hm = &m->hsd;
    hsd_anim_pose(hm, m->anim, m->slot, NULL, frame, &m->pose);
    hsd_pose_world(hm, &m->pose, (Vec3){ 0, 0, 0 }, 1.0F);
    hsd_model_palette(hm, m->pose.world, m->pal);
    u32 np = 0;
    for (u32 d = 0; d < hm->ndobj; d++) {
        s32 part = m->dobj_part[d];
        if (part < 0 || m->pose.hidden[hm->djoint[d]]) continue;
        m->parts[np++] = (u32)part;
        RmDraw tmpl;
        if (hsd_anim_material(hm, m->anim, d, &m->slot[hm->djoint[d]], frame, NULL, &tmpl)) {
            mesh_set_part_material(m->gpu, (u32)part, &tmpl);
            m->was_mat[d] = 1;
        } else if (m->was_mat[d]) {
            mesh_set_part_material(m->gpu, (u32)part, NULL);
            m->was_mat[d] = 0;
        }
    }
    // the game's 4:3 screen fitted to the viewport's height and widened to the whole viewport (as a widescreen Melee does):
    // the sign keeps its size and place, and the parts past the 4:3 edges (the letters flying in or out) are drawn instead of
    // clipped. Perspective: the same fovy at the view's aspect; orthographic: left / right spread about their centre.
    const f32 game_aspect = 4.0F / 3.0F, view_aspect = (f32)w / (f32)h;
    const f32 widen = view_aspect > game_aspect ? view_aspect / game_aspect : 1.0F;
    MeshView v;
    memset(&v, 0, sizeof v);
    f32 proj[16];
    if (g->proj == 1) mesh_mat_perspective(proj, g->p[0], game_aspect * widen, g->znear, g->zfar);
    else {
        const f32 mid = 0.5F * (g->p[2] + g->p[3]), half = 0.5F * (g->p[3] - g->p[2]) * widen;
        ortho(proj, mid - half, mid + half, g->p[1], g->p[0], g->znear, g->zfar);
    }
    const s32 gw = widen > 1.0F ? w : (s32)((f32)h * game_aspect + 0.5F), gx = x + (w - gw) / 2;
    mesh_mat_lookat(v.view, g->eye, g->at, (Vec3){ 0.0F, 1.0F, 0.0F });
    mesh_mat_mul(v.view_proj, proj, v.view);
    for (int k = 0; k < 4; k++) v.tint[k] = 1.0F;
    backdrop_melee_lights(g->lights, g->nlights, &v);
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(gx, y, gw, h, true);
    mesh_draw(m->gpu, m->parts, np, m->pal, hm->skin.nslots, &v);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

const RgDesc kReadyGoMelee = { SM_GAME_MELEE, melee_create, melee_draw, melee_destroy, melee_draw_end };
