// readygo_brawl.c — Brawl's match signs (readygo.h): the countdown's "3, 2, 1, GO!" and the match end's "GAME SET" (and its
// siblings), the in-match info's own models, drawn from the user's disc (info2/info_en.pac).
//
// What the game draws: the models InfCount_TopN and InfGo_TopN of the info archive's BRRES 40, each posed and shown by its
// own animation (CHR0, VIS0, CLR0 "<model>__0"). InfCount's 181 frames show one numeral at a time, 60 frames each (its
// VIS0: rdy3 "3" from frame 1, rdy2 "2" from 60, rdy1 "1" from 120 to 180); InfGo's 41 frames show "GO!" from frame 2.
// The match's GO (claim brawl.start.go: tick 211 from the first fighter's appearance) follows InfCount's last frame, so
// InfCount runs from tick 30 (its numerals land on the narrator's calls, sm_start.c: 31, 91, 151) and InfGo from GO.
// The camera is the archive's scene (SCN0 "Info" in BRRES 10, "InfoWide" in 11). (The same archive's InfCountdown_TopN,
// "5 4 3 2 1" in BRRES 30, is the timer's last seconds, not the start.)
//
// Presentation only (render thread, the mesh pass up): a pure function of the World's tick.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "brawl_model.h"
#include "gamedata.h"
#include "mesh.h"
#include "readygo.h"
#include "readygo_game.h"
#include "sm_assets.h"
#include "sm_start.h"

#define INFO_ARCHIVE "info2/info_en.pac"
#define INFO_MODELS 40       // the archive's BRRES of the match's announcements (ready, go, count, time up, game set)
#define INFO_SCENE_4_3 10    // its scenes (SCN0): 4:3, 16:9
#define INFO_SCENE_WIDE 11
#define COUNT_FRAMES 180     // InfCount's last frame: the match's GO follows it
#define GO_FRAMES 40         // InfGo's
// The match's end: InfGameset_TopN ("GAME SET", CHR0 / VIS0 / CLR0 __0, 121 frames), InfTimeup_TopN ("TIME UP", with an
// SRT0, 61) and InfSudden_TopN ("SUDDEN DEATH", CHR0 / VIS0, 61), beside the countdown's in BRRES 40 (claim
// brawl.end.sign). Brawl has no decomp to say when they start or how long the game waits before the results: each
// plays from the deciding tick (GAME! timer 1 = frame 0); GAME SET and TIME UP hold their last frame (still showing:
// the sign stays up) until the results open, SUDDEN DEATH is gone after its last frame.
enum { SIGN_COUNT, SIGN_GO, SIGN_GAMESET, SIGN_TIMEUP, SIGN_SUDDEN, SIGNS, SIGNS_START = SIGN_GAMESET };
static const u16 kLast[SIGNS] = { COUNT_FRAMES, GO_FRAMES, 120, 60, 60 };   // each animation's last frame

struct RgSign {
    BrawlStageModel sm[SIGNS];
    bool loaded[SIGNS];
    MeshGpu *gpu[SIGNS];
    BrawlSceneCamera cam[2];   // 4:3, 16:9
    bool have[2];
};

static const BrawlMenuModel kModels[SIGNS] = {
    { "InfCount_TopN", "InfCount_TopN__0", "InfCount_TopN__0", "InfCount_TopN__0", NULL, NULL },
    { "InfGo_TopN", "InfGo_TopN__0", "InfGo_TopN__0", "InfGo_TopN__0", NULL, NULL },
    { "InfGameset_TopN", "InfGameset_TopN__0", "InfGameset_TopN__0", "InfGameset_TopN__0", NULL, NULL },
    { "InfTimeup_TopN", "InfTimeup_TopN__0", "InfTimeup_TopN__0", "InfTimeup_TopN__0", "InfTimeup_TopN__0", NULL },
    { "InfSudden_TopN", "InfSudden_TopN__0", "InfSudden_TopN__0", NULL, NULL, NULL },
};

static void brawl_destroy(RgSign *g)
{
    if (!g) return;
    for (s32 i = 0; i < SIGNS; i++) {
        if (g->gpu[i]) mesh_destroy(g->gpu[i]);
        if (g->loaded[i]) brawl_stage_model_free(&g->sm[i]);
    }
    free(g);
}

static RgSign *brawl_create(char *err, size_t errlen)
{
    if (!gamedata_is_open(MGAME_BRAWL)) {
        snprintf(err, errlen, "Brawl's data is not open");
        return NULL;
    }
    RgSign *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    BrawlStageModel wide;   // the wide scene's camera from a scene-only load of the same archive
    if (brawl_menu_scene_load(&wide, INFO_ARCHIVE, INFO_MODELS, NULL, 0, INFO_SCENE_WIDE, err, errlen)) {
        g->have[1] = brawl_stage_camera(&wide, 0, &g->cam[1]);
        brawl_stage_model_free(&wide);
    }
    for (s32 i = 0; i < SIGNS; i++) {
        if (!brawl_menu_scene_load(&g->sm[i], INFO_ARCHIVE, INFO_MODELS, &kModels[i], 1, INFO_SCENE_4_3, err, errlen)) {
            if (i >= SIGNS_START) {   // (an end sign missing: the UI's GAME! for it, the countdown kept)
                SDL_Log("match signs: Brawl: %s: %s", kModels[i].model, err);
                err[0] = 0;
                continue;
            }
            brawl_destroy(g);
            return NULL;
        }
        g->loaded[i] = true;
        g->gpu[i] = mesh_upload(&g->sm[i].rm);
        if (!g->gpu[i]) {
            snprintf(err, errlen, "%s: upload failed", INFO_ARCHIVE);
            brawl_destroy(g);
            return NULL;
        }
        brawl_stage_model_drop_rm(&g->sm[i]);
    }
    g->have[0] = brawl_stage_camera(&g->sm[0], 0, &g->cam[0]);
    if (!g->have[0] && !g->have[1]) {
        snprintf(err, errlen, "%s: no scene camera", INFO_ARCHIVE);
        brawl_destroy(g);
        return NULL;
    }
    SDL_Log("match signs: Brawl: InfCount, InfGo, InfGameset %d, InfTimeup %d, InfSudden %d (%s, BRRES %d), scene cameras %d %d",
            (int)g->loaded[SIGN_GAMESET], (int)g->loaded[SIGN_TIMEUP], (int)g->loaded[SIGN_SUDDEN], INFO_ARCHIVE, INFO_MODELS,
            (int)g->have[0], (int)g->have[1]);
    return g;
}

static void sign_draw(RgSign *g, s32 which, f32 frame, s32 x, s32 y, s32 w, s32 h);

static void brawl_draw(RgSign *g, u32 t, s32 x, s32 y, s32 w, s32 h)
{
    if (!g || w <= 0 || h <= 0) return;
    const SmCountdown *cd = sm_countdown(SM_GAME_BRAWL);
    const s32 which = t < cd->go ? SIGN_COUNT : SIGN_GO;
    // InfCount's frame 180 is the tick before GO; InfGo's frame 0 is GO's
    const f32 frame = which == SIGN_COUNT ? (f32)t - (f32)((s32)cd->go - 1 - COUNT_FRAMES) : (f32)(t - cd->go);
    if (frame < 0.0F || frame > (f32)kLast[which]) return;
    sign_draw(g, which, frame, x, y, w, h);
}

static bool brawl_draw_end(RgSign *g, s32 kind, u32 timer, s32 x, s32 y, s32 w, s32 h)
{
    const s32 which = kind == RG_END_GAME ? SIGN_GAMESET : kind == RG_END_TIME ? SIGN_TIMEUP : SIGN_SUDDEN;
    if (!g || !g->loaded[which]) return false;
    if (timer < 1 || w <= 0 || h <= 0) return true;
    u32 frame = timer - 1u;
    if (frame > kLast[which]) {
        if (which == SIGN_SUDDEN) return true;   // (the match goes on after it)
        frame = kLast[which];                     // (the match is over: held at its last frame until the results)
    }
    sign_draw(g, which, (f32)frame, x, y, w, h);
    return true;
}

static void sign_draw(RgSign *g, s32 which, f32 frame, s32 x, s32 y, s32 w, s32 h)
{
    const BrawlStageFrame *f = brawl_stage_eval(&g->sm[which], frame);
    if (!f) return;
    // the scene the viewport is closer to (4:3 or 16:9), its picture fitted to the viewport's height
    f32 a = (f32)w / (f32)h;
    s32 ci = (a > 0.5F * (4.0F / 3.0F + 16.0F / 9.0F) && g->have[1]) || !g->have[0] ? 1 : 0;
    const BrawlSceneCamera *c = &g->cam[ci];
    const f32 screen = c->aspect > 0.0F ? c->aspect : ci ? 16.0F / 9.0F : 4.0F / 3.0F;   // (the scene's own)
    s32 gw = (s32)((f32)h * screen + 0.5F), gx = x + (w - gw) / 2;
    f32 proj[16], view[16];
    if (c->ortho) {
        const f32 th = c->ortho_height * 0.5F, tw = th * screen;
        memset(proj, 0, sizeof proj);
        proj[0] = 1.0F / tw, proj[5] = 1.0F / th, proj[10] = -2.0F / (c->zfar - c->znear);
        proj[14] = -(c->zfar + c->znear) / (c->zfar - c->znear), proj[15] = 1.0F;
    } else {
        mesh_mat_perspective(proj, c->fovy, screen, c->znear, c->zfar);
    }
    mesh_mat_lookat(view, c->pos, c->target, (Vec3){ 0.0F, 1.0F, 0.0F });
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, proj, view);
    memcpy(v.view, view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    // unlit materials (their channels take the register colour): a white ambient and a black light
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0F;
    v.nlights = 1;
    v.lights[0].pos = (Vec3){ 0.0F, 0.0F, 1.0F };
    v.light_dir = (Vec3){ 0.0F, 0.0F, 1.0F };
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(gx, y, gw, h, true);
    for (u32 i = 0; i < f->nmat; i++) mesh_set_part_material(g->gpu[which], f->mat_part[i], &f->mat[i]);
    mesh_draw(g->gpu[which], f->parts, f->nparts, f->pal, f->npal, &v);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

const RgDesc kReadyGoBrawl = { SM_GAME_BRAWL, brawl_create, brawl_draw, brawl_destroy, brawl_draw_end };
