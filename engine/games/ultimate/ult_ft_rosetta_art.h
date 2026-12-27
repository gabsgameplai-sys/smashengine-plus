// ult_ft_rosetta_art.h — Rosalina's Star Bits and Gravitational Pull pointer (research/ultimate/status_interpreter.md section 48c). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_ROSETTA_STARPIECE 0xE7 (231): the three stars of Star Bits (SPECIAL_S), made by the Luma's motion (ult_tico.c calls ult_article_starbit); the article id is ours (the game's Luma makes them, not the fighter)
// WEAPON_KIND_ROSETTA_POINTER 0xE9 (233): the model-only article Gravitational Pull (SPECIAL_LW) keeps beside Rosalina (ArticleModule::generate_article with FIGHTER_ROSETTA_GENERATE_ARTICLE_POINTER, id 1)
// WEAPON_KIND_EFLAME_FIREPILLAR 0x24D (589): the pillar of fire Pyra's Blazing End leaves where she lands (FIGHTER_EFLAME_GENERATE_ARTICLE_FIREPILLAR, id 1; claim ult.eflame.firepillar)
enum { ULT_WK_EFLAME_FIREPILLAR = 0x24D, ULT_EFLAME_ARTICLE_FIREPILLAR = 1 };
// WEAPON_KIND_MURABITO_BULLET 0xFD (253): the slingshot's pellet of Villager's forward and back airs (WEAPON_MURABITO_SLINGSHOT_GENERATE_ARTICLE_BULLET on the slingshot; the article id is ours, the game's
// slingshot makes it; claim ult.murabito.slingshot-bullet)
enum { ULT_WK_MURABITO_BULLET = 0xFD, ULT_MURABITO_ARTICLE_BULLET = 98 };
enum { ULT_WK_ROSETTA_STARPIECE = 0xE7, ULT_WK_ROSETTA_RING = 0xE9, ULT_ROSETTA_ARTICLE_STARPIECE = 99, ULT_ROSETTA_ARTICLE_RING = 1, ULT_WS_SBIT_FLY = 0, ULT_WS_SBIT_HIT = 1 };

// The Luma (at luma_pos) lets one star go on its Star Bits frame: the offset and the angle are drawn at random (claim ult.rosetta.starbits)
// Villager's slingshot lets its pellet go (the slingshot's game_attackairf frame 9 / game_attackairb frame 12): called from his frame (ult_game.c)
void ult_article_sling_shot(World *w, Entity *owner, bool back);
void ult_article_starbit(World *w, Entity *owner, Vec3 luma_pos, f32 luma_lr, f32 random_angle);
