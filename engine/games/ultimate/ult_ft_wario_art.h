// ult_ft_wario_art.h — research/ultimate/status_interpreter.md section 26a; the code is ult_ft_wario_art.inc, included by ult_article.c: Wario's bike, the first weapon
// whose own statuses run from its agent's lua (ult_lua_wpn.c). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_WARIO_WARIOBIKE 0x8A; FIGHTER_WARIO_GENERATE_ARTICLE_WARIOBIKE 0; WEAPON_WARIO_WARIOBIKE_STATUS_KIND_*
enum {
    ULT_WK_WARIO_BIKE = 0x8A, ULT_WARIO_ARTICLE_BIKE = 0,
    ULT_WK_WARIO_BIKE_ITEM = 0x7C, ULT_WARIO_ARTICLE_BIKE_ITEM = 1,   // ITEM_KIND_WARIOBIKE 124: the abandoned bike (wave 11a; the article id is the engine's own, the game makes it as an item)
    ULT_WS_BIKE_START = 0, ULT_WS_BIKE_RIDE = 1, ULT_WS_BIKE_DRIVE = 2, ULT_WS_BIKE_WHEELIE = 3, ULT_WS_BIKE_BUMP = 4, ULT_WS_BIKE_TURN_START = 5, ULT_WS_BIKE_TURN_LOOP = 6,
    ULT_WS_BIKE_TURN_END = 7, ULT_WS_BIKE_ESCAPE_START = 8, ULT_WS_BIKE_ESCAPE = 9, ULT_WS_BIKE_DOWN = 10, ULT_WS_BIKE_ITEM = 11, ULT_WS_BIKE_APPEAL = 12, ULT_WS_BIKE_ENTRY = 13,
};
// FIGHTER_WARIO_STATUS_KIND_SPECIAL_S_* (the rider's side) and the neutral SPECIAL_S they start from
enum {
    ULT_WARIO_SPECIAL_S = 0x1DD, ULT_WARIO_S_START = 0x1EB, ULT_WARIO_S_SEARCH = 0x1EC, ULT_WARIO_S_RIDE = 0x1ED, ULT_WARIO_S_DRIVE = 0x1EE, ULT_WARIO_S_WHEELIE = 0x1EF, ULT_WARIO_S_BUMP = 0x1F0,
    ULT_WARIO_S_TURN_START = 0x1F1, ULT_WARIO_S_TURN_LOOP = 0x1F2, ULT_WARIO_S_TURN_END = 0x1F3, ULT_WARIO_S_ESCAPE_START = 0x1F4, ULT_WARIO_S_ESCAPE = 0x1F5, ULT_WARIO_S_DOWN = 0x1F6,
    ULT_WARIO_S_THROWN_OUT = 0x1F7, ULT_WARIO_S_APPEAL = 0x1F8,
};
// The fighter entered a status (ult_change_status): Wario's SPECIAL_S goes on to START at once (the game's native code; claim ult.wario.special-s-start), and his bike follows his statuses.
void ult_bike_fighter_status(World *w, Entity *owner, s32 status);
// Wario's frame: the interval before his next bike (claim ult.wario.bike-interval)
void ult_bike_owner_frame(World *w, Entity *owner);
