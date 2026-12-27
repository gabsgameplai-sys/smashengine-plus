// readygo_game.h — the 3D match signs' backends (readygo.h: the countdown, the match end): one per game, each in
// readygo_<game>.c.
#pragma once
#include "sm_types.h"

typedef struct RgSign RgSign;   // a backend's own state (opaque)

typedef struct RgDesc {
    s32 game;   // GameId (SM_GAME_*)
    // Load the sign from the game's opened data (gamedata.h); NULL with a message in err if it isn't there.
    RgSign *(*create)(char *err, size_t errlen);
    // Draw the sign as it stands at World tick t of a match with a countdown into the viewport (GL pixels, bottom-left
    // origin; the game's 4:3 picture fitted to its height). Draws nothing outside the sign's time.
    void (*draw)(RgSign *g, u32 t, s32 x, s32 y, s32 w, s32 h);
    void (*destroy)(RgSign *g);
    // The match end's sign (readygo.h RG_END_*) at GAME! timer `timer` (1: the deciding tick), the same viewport. True
    // when the game has that sign (drawn, or its time over: nothing then); false without it (the UI's text then).
    // NULL: none (the text).
    bool (*draw_end)(RgSign *g, s32 kind, u32 timer, s32 x, s32 y, s32 w, s32 h);
} RgDesc;

extern const RgDesc kReadyGoMelee, kReadyGoBrawl;
extern const RgDesc kReadyGoUlt;   // (readygo_ult.c: the layout player, lytplay.h)
extern const RgDesc kReadyGoSm4sh; // (readygo_sm4sh.c: the Lumen player, lumen.h, drawn through tri2d.h)
