// ult_article_explosion.h — wave 11e of the weapons (research/ultimate/status_interpreter.md section 27e; the code is ult_article_explosion.inc, included by ult_article_tier4.inc). Included at the end of ult_article.h.
#pragma once

// Charizard's Flare Blitz explosion (WEAPON_KIND_PLIZARDON_EXPLOSION 0xCF; FIGHTER_PLIZARDON_GENERATE_ARTICLE_EXPLOSION 1): one status, START 0, standing where it was made for param_explosion life (3) records
enum { ULT_WK_PLIZARDON_EXPLOSION = 0xCF, ULT_PLIZARDON_ARTICLE_EXPLOSION = 1, ULT_WS_EX_START = 0 };

// Mythra's Explosive Shot (WEAPON_KIND_ELIGHT_EXPROSIVESHOT 595; FIGHTER_ELIGHT_GENERATE_ARTICLE_EXPROSIVESHOT 2): FLY 0 (a straight flight at param_exprosiveshot speed along angle, life 17), BURST 1 (standing where it
// touched the floor, life_burst 2)
enum { ULT_WK_ELIGHT_EXPLOSIVE = 595, ULT_ELIGHT_ARTICLE_EXPLOSIVE = 2, ULT_WS_ES_FLY = 0, ULT_WS_ES_BURST = 1 };

// Sheik's Vanish burst (WEAPON_KIND_SHEIK_FUSIN 0x75; FIGHTER_SHEIK_GENERATE_ARTICLE_FUSIN 2; wave 14e): the explosion's twin (ex_ group in ult_article_explosion.inc): one status, START 0
enum { ULT_WK_SHEIK_FUSIN = 0x75, ULT_SHEIK_ARTICLE_FUSIN = 2 };
