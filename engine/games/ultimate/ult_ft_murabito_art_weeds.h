// ult_ft_murabito_art_weeds.h — Villager's weeds and firework (research/ultimate/status_interpreter.md section 69b). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_MURABITO_FIREWORK (the probe's item kind 251) and _WEEDS (254); FIGHTER_MURABITO_GENERATE_ARTICLE_FIREWORK 3 and _WEEDS 5 (the ids the fighter's scripts pass)
enum { ULT_WK_MURABITO_FIREWORK = 0xFB, ULT_WK_MURABITO_WEEDS = 0xFE, ULT_MURABITO_ARTICLE_FIREWORK = 3, ULT_MURABITO_ARTICLE_WEEDS = 5 };

// PB-W-U-DESYNC4: the dash attack's flowerpot (WEAPON_KIND_MURABITO_FLOWERPOT 0xF8, article 0) and the forward smash's bowling ball (_BOWLING_BALL 0xFA, article 2), ult_ft_murabito_art_weeds.inc
enum { ULT_WK_MURABITO_FLOWERPOT = 0xF8, ULT_WK_MURABITO_BOWLINGBALL = 0xFA, ULT_MURABITO_ARTICLE_FLOWERPOT = 0, ULT_MURABITO_ARTICLE_BOWLINGBALL = 2 };
