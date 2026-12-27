// backdrop_stagebg.c — see backdrop_stagebg.h.
#include "backdrop_stagebg.h"

#include <stdlib.h>

#include "gamedata.h"

static StageBgDraw s_fn;
static void *s_ctx;

void stagebg_set(StageBgDraw fn, void *ctx) { s_fn = fn, s_ctx = ctx; }

bool stagebg_available(s32 game) { return s_fn && (game == MGAME_MELEE || game == MGAME_BRAWL) && gamedata_is_open(game); }

// How fast each game's background runs against its own 60 Hz clock (the Brawl gallery's is slowed tenfold on the user's say; $SM_STAGEBG_SPEED
// overrides every game's) and where its clock starts (seconds; stagebg_tune: the character select panel's sliders). The clock is a float, so the
// stage's animations (poses, material and texture scrolls, lights) interpolate between frames.
static f32 s_speed[2] = { 1.0F, 0.1F }, s_start[2] = { 0.0F, 60.0F };   // Melee, Brawl (Brawl's from a minute in: the clouds in view)

static s32 slot_of(s32 game) { return game == MGAME_BRAWL ? 1 : game == MGAME_MELEE ? 0 : -1; }

void stagebg_tune(s32 game, f32 speed, f32 start_s)
{
    const s32 k = slot_of(game);
    if (k >= 0) s_speed[k] = speed >= 0.0F ? speed : 0.0F, s_start[k] = start_s >= 0.0F ? start_s : 0.0F;
}

static f32 speed_of(s32 game)
{
    if (getenv("SM_STAGEBG_SPEED")) return (f32)atof(getenv("SM_STAGEBG_SPEED"));
    const s32 k = slot_of(game);
    return k >= 0 ? s_speed[k] : 1.0F;
}

bool stagebg_draw(s32 game, f32 frames, f32 aspect)
{
    if (getenv("SM_STAGEBG_TIME")) frames = (f32)atof(getenv("SM_STAGEBG_TIME")) * 60.0F;   // (captures: the clock in seconds, before the speed)
    const s32 k = slot_of(game);
    const f32 start = k >= 0 ? s_start[k] : 0.0F;
    return stagebg_available(game) && s_fn(s_ctx, game, start * 60.0F + frames * speed_of(game), aspect);
}
