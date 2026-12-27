// ult_article_tier4.h — research/ultimate/status_interpreter.md section 23b; the code is ult_article_tier4.inc, included by ult_article.c: the kinds
// (ITEM_KIND_* / WEAPON_KIND_*) and the FIGHTER_<KIND>_GENERATE_ARTICLE_* ids that make them. Included at the end of ult_article.h.
#pragma once

// Diddy Kong's Peanut Popgun peanut (ITEM_KIND_DIDDYPEANUTS 0x77; FIGHTER_DIDDY_GENERATE_ARTICLE_ITEM_PEANUTS 8): FLY 5, HIT 65 (after a fighter), STAGE 66 (after the stage), VANISH 7, END 6
enum { ULT_WK_DIDDY_PEANUT = 0x77, ULT_DIDDY_ARTICLE_ITEM_PEANUTS = 8, ULT_WS_PN_FLY = 5, ULT_WS_PN_HIT = 65, ULT_WS_PN_STAGE = 66, ULT_WS_PN_VANISH = 7, ULT_WS_PN_END = 6 };

// Diddy Kong's Banana Peel (ITEM_KIND_BANANA 0x41, the common item; FIGHTER_DIDDY_GENERATE_ARTICLE_ITEM_BANANA 9): HAVE 2, LIE 4, THROW 5, LOST 6 (ult_ft_diddy_art_banana.inc)
enum { ULT_WK_DIDDY_BANANA = 0x41, ULT_DIDDY_ARTICLE_ITEM_BANANA = 9 };

// Pichu's thunder jolt (WEAPON_KIND_PICHU_DENGEKI 0xDD; FIGHTER_PICHU_GENERATE_ARTICLE_DENGEKIDAMA 0): Pikachu's on his own model (claim ult.pichu.jolt)
enum { ULT_WK_PICHU_DENGEKI = 0xDD };

// Duck Hunt's clay pigeon (WEAPON_KIND_DUCKHUNT_CLAY 0x120; FIGHTER_DUCKHUNT_GENERATE_ARTICLE_CLAY 1) and can (0x121; _CAN 2): READY 0 in the hand, FLY 1
enum { ULT_WK_DUCKHUNT_CLAY = 0x120, ULT_WK_DUCKHUNT_CAN = 0x121, ULT_DUCKHUNT_ARTICLE_CLAY = 1, ULT_DUCKHUNT_ARTICLE_CAN = 2, ULT_WS_DH_READY = 0, ULT_WS_DH_FLY = 1, ULT_WS_DH_EXPLODE = 2 };
