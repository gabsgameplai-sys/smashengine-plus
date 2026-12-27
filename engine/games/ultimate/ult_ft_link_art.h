// ult_ft_link_art.h — Link's sword beam (research/ultimate/status_interpreter.md section 66c). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_LINK_SWORDBEAM 0x21 (33): made by the forward smash's game script (generate_article_enable(FIGHTER_LINK_GENERATE_ARTICLE_SWORDBEAM) = 4) at 0 percent.
enum { ULT_WK_LINK_SWORDBEAM = 0x21, ULT_LINK_ARTICLE_SWORDBEAM = 4 };

// Snake's Trench Mortar (WEAPON_KIND_SNAKE_TRENCHMORTAR 0x192 = 402, FIGHTER_SNAKE_GENERATE_ARTICLE_TRENCHMORTAR 0) and its shell (WEAPON_KIND_SNAKE_TRENCHMORTAR_BULLET 0x193 = 403, made by the mortar's
// shoot script: the id below is the sim's own).
enum { ULT_WK_SNAKE_TRENCHMORTAR = 0x192, ULT_SNAKE_ARTICLE_TRENCHMORTAR = 0, ULT_WK_SNAKE_TRENCHMORTAR_BULLET = 0x193, ULT_SNAKE_ARTICLE_TRENCHMORTAR_BULLET = 0x7F96 };
