// readygo_ult.c — Ultimate's match signs (readygo.h): the countdown "3, 2, 1, GO!" and the match end's "GAME!" ("TIME!",
// "SUDDEN DEATH"), the info layout of the user's data.arc played by the layout player (lytplay.h).
//
// What the game draws (claims ult.start.sign, ult.end.sign, ult.layout.mask): the layout
// ui/layout/info/info_center/info_center/layout.arc (blyt/info_center+us_en.bflyt) and its animations, each moving its own
// group of panes, all at 60 frames a second:
//   count_03     179 frames: the numerals "3" (from frame 0), "2" (60), "1" (120), each wiping up from the bottom of
//                its mask pane (mask_bnd_00..02: the bounding pane's height grows 0 -> 320 over 8 frames; the game clips the
//                numeral to it) while it grows 0.75 -> 1, flashing out of its orange tint, fading over its last 10 frames;
//   go           59 frames: "GO!" slides in from the right over 8 frames (a wind streak ahead of it), lightning both
//                sides from frame 8, a fire texture flipbook over the letters, gone at 53;
//   gameset      100 frames: "GAME!" drops from 2.5x to 1x over 6 frames, flashes white (8 .. 30), shakes, and pops out
//                over its last 5 frames; timeup ("TIME!", slid in from both sides) the same length, suddendeath 59.
// The countdown's frames follow the narrator's calls (sm_start.c: 3 at tick 37, a second apart): count_03's frame 0 is
// the "three" call's tick, its 60 and 120 the "two" and "one" calls', and go's frame 0 is GO's (tick 217) — the layout's
// own 60-frame spacing is the calls'. The match end's frame 0 is the deciding tick (the GAME! timer's 1).
// Not drawn: the particle effects the game spawns at the layout's set_fxui_* panes (MELEE_CENTER_GO and the GO lines),
// the fire's indirect warp (the flipbook is drawn unwarped), and the last seconds' "5 4 3 2 1" (count_05; no timed
// matches).
//
// Presentation only (render thread, the mesh pass up): a pure function of the World's tick and the GAME! timer.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "gamedata.h"
#include "lytplay.h"
#include "readygo.h"
#include "readygo_game.h"
#include "sm_start.h"

#define INFO_ARC "ui/layout/info/info_center/info_center/layout.arc"
#define INFO_LAYOUT "info_center+us_en"
enum { A_COUNT, A_GO, A_GAMESET, A_TIMEUP, A_SUDDEN, A_N };
static const char *const kAnims[A_N] = { "count_03", "go", "gameset", "timeup", "suddendeath" };
static const char *const kClip[] = { "mask_bnd_00", "mask_bnd_01", "mask_bnd_02", NULL };

struct RgSign {
    LytPlay *p;
};

static void ult_destroy(RgSign *g)
{
    if (!g) return;
    lytplay_destroy(g->p);
    free(g);
}

static RgSign *ult_create(char *err, size_t errlen)
{
    if (!gamedata_is_open(MGAME_ULTIMATE)) {
        snprintf(err, errlen, "Ultimate's data is not open");
        return NULL;
    }
    RgSign *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->p = lytplay_load(INFO_ARC, INFO_LAYOUT, kAnims, A_N, kClip, err, errlen);
    if (!g->p) {
        free(g);
        return NULL;
    }
    SDL_Log("match signs: Ultimate: %s (%s), %u panes", INFO_LAYOUT, INFO_ARC, lytplay_layout(g->p)->npane);
    return g;
}

static bool play(RgSign *g, u32 anim, s32 frame, s32 x, s32 y, s32 w, s32 h)
{
    const UlAnim *a = lytplay_anim(g->p, anim);
    if (!a || frame < 0 || frame > (s32)a->frames) return false;
    LytFrame f = { anim, (f32)frame };
    lytplay_draw(g->p, -1, &f, 1, x, y, w, h);
    return true;
}

static void ult_draw(RgSign *g, u32 t, s32 x, s32 y, s32 w, s32 h)
{
    if (!g || w <= 0 || h <= 0) return;
    const SmCountdown *cd = sm_countdown(SM_GAME_ULTIMATE);
    const s32 first = cd->ncalls ? (s32)cd->call_tick[0] : (s32)cd->go - 180;   // count_03's frame 0: the "three" call
    if (t < cd->go) play(g, A_COUNT, (s32)t - first, x, y, w, h);
    else play(g, A_GO, (s32)(t - cd->go), x, y, w, h);
}

static bool ult_draw_end(RgSign *g, s32 kind, u32 timer, s32 x, s32 y, s32 w, s32 h)
{
    if (!g || w <= 0 || h <= 0 || !timer) return false;
    const u32 anim = kind == RG_END_TIME ? A_TIMEUP : kind == RG_END_SUDDEN_DEATH ? A_SUDDEN : A_GAMESET;
    return play(g, anim, (s32)timer - 1, x, y, w, h);
}

const RgDesc kReadyGoUlt = { SM_GAME_ULTIMATE, ult_create, ult_draw, ult_destroy, ult_draw_end };
