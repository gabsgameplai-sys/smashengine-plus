// ult_article_simple.h — wave PT1219 round 6 (R6-U-ARTS): weapons the per-move audit (research/ultimate/audit/moves-2026-12-20.md) found asked for and never made.
// Included at the end of ult_article.h. Kinds are the game's WEAPON_KIND_*; the article ids the fighters' FIGHTER_<OWNER>_GENERATE_ARTICLE_* (lua_const).
#pragma once

// Mega Man's up air (Air Shooter, WEAPON_KIND_ROCKMAN_AIRSHOOTER 0x154, GENERATE_ARTICLE_AIRSHOOTER 8) and down air (Hard Knuckle, 0x14A, GENERATE_ARTICLE_HARDKNUCKLE 5)
enum { ULT_WK_ROCKMAN_AIRSHOOTER = 0x154, ULT_ROCKMAN_ARTICLE_AIRSHOOTER = 8, ULT_WK_ROCKMAN_HARDKNUCKLE = 0x14A, ULT_ROCKMAN_ARTICLE_HARDKNUCKLE = 5 };
// Mr. Game & Watch's up air breath (WEAPON_KIND_GAMEWATCH_BREATH 0x7E, GENERATE_ARTICLE_BREATH 6)
enum { ULT_WK_GAMEWATCH_BREATH = 0x7E, ULT_GAMEWATCH_ARTICLE_BREATH = 6 };
// Isabelle's dash attack pot (WEAPON_KIND_SHIZUE_POT 0x1D1, GENERATE_ARTICLE_POT 0) and her slingshot's pellet (WEAPON_KIND_SHIZUE_BULLET 0x1D6: made by the slingshot's own
// script, WEAPON_SHIZUE_SLINGSHOT_GENERATE_ARTICLE_BULLET; the id below is the sim's own, as Villager's ULT_MURABITO_ARTICLE_BULLET). The slingshot itself is a prop
// (WEAPON_KIND_SHIZUE_SLINGSHOT 0x1D5 with the props' 0x20000 bit, ult_article_props_defs.inc).
enum { ULT_WK_SHIZUE_POT = 0x1D1, ULT_SHIZUE_ARTICLE_POT = 0, ULT_WK_SHIZUE_BULLET = 0x1D6, ULT_SHIZUE_ARTICLE_BULLET = 98, ULT_WK_SHIZUE_SLINGSHOT = 0x201D5 };
// Hero's Woosh / Swoosh / Kaswoosh tornado (WEAPON_KIND_BRAVE_TORNADO 0x1F8, GENERATE_ARTICLE_TORNADO 3)
enum { ULT_WK_BRAVE_TORNADO = 0x1F8, ULT_BRAVE_ARTICLE_TORNADO = 3 };
// Banjo & Kazooie's Shock Spring Jump pad (WEAPON_KIND_BUDDY_PAD 0x1FF, GENERATE_ARTICLE_PAD 0)
enum { ULT_WK_BUDDY_PAD = 0x1FF, ULT_BUDDY_ARTICLE_PAD = 0 };
// Inkling's Super Jump splash (WEAPON_KIND_INKLING_SPLASH 0x18D, GENERATE_ARTICLE_SPLASH 8): made by the jump's and its landing's game scripts
enum { ULT_WK_INKLING_SPLASH = 0x18D, ULT_INKLING_ARTICLE_SPLASH = 8 };
// Piranha Plant's Poison Breath cloud (WEAPON_KIND_PACKUN_POISONBREATH 0x1E9, GENERATE_ARTICLE_POISONBREATH 1): made by game_specialsshoot / game_specialairsshoot
enum { ULT_WK_PACKUN_POISONBREATH = 0x1E9, ULT_PACKUN_ARTICLE_POISONBREATH = 1 };
