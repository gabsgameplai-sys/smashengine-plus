// ult_ft_gamewatch_art.h — Mr. Game & Watch's Chef food (WEAPON_KIND_GAMEWATCH_FOOD 0x77, article FIGHTER_GAMEWATCH_GENERATE_ARTICLE_FOOD; claims ult.gamewatch.food-*).
#pragma once
// the trace prints the kind & 0xFFFF (0x77, the number Diddy's peanut also has: the probe cannot tell an ITEM_KIND from a WEAPON_KIND); the sim keeps them apart with the 0x10000 bit
enum { ULT_WK_GW_FOOD = 0x10077, ULT_WK_GW_ENTRY = 0x1007F, ULT_WS_FOOD_MOVE = 0, ULT_WS_FOOD_STOP = 1 };
// the forward air's bomb (WEAPON_KIND_GAMEWATCH_BOMB 0x80, article FIGHTER_GAMEWATCH_GENERATE_ARTICLE_BOMB; claim ult.gamewatch.bomb), its statuses WEAPON_GAMEWATCH_BOMB_STATUS_KIND_*
enum { ULT_WK_GW_BOMB = 0x10080, ULT_WS_GWB_WAIT = 0, ULT_WS_GWB_FLY = 1, ULT_WS_GWB_BURST = 2 };
// Oil Panic's oil (WEAPON_KIND_GAMEWATCH_OIL 0x7b, article FIGHTER_GAMEWATCH_GENERATE_ARTICLE_OIL): the bucket's throw, shown with his SPECIAL_LW_SHOOT (claim ult.gamewatch.oil-article)
enum { ULT_WK_GW_OIL = 0x1007B };
