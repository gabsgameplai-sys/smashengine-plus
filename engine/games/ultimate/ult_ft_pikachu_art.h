// ult_ft_pikachu_art.h — Pikachu's and Pichu's Thunder cloud and bolts (research/ultimate/status_interpreter.md section 42d). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_PIKACHU_KAMINARI 0x4E / _CLOUD 0x4F, PICHU_KAMINARI 0xDE / _CLOUD 0xDF; FIGHTER_PIKACHU_GENERATE_ARTICLE_CLOUD 3 (the bolts are made by the cloud: id 4 here)
enum { ULT_WK_PIKACHU_KAMINARI = 0x4E, ULT_WK_PIKACHU_CLOUD = 0x4F, ULT_WK_PICHU_KAMINARI = 0xDE, ULT_WK_PICHU_CLOUD = 0xDF, ULT_THUNDER_ARTICLE_CLOUD = 3, ULT_THUNDER_ARTICLE_KAMINARI = 4,
       ULT_WK_PIKACHU_UPDUMMY = 0x52, ULT_PIKACHU_ARTICLE_UPDUMMY = 2,
       ULT_WK_PICHU_UPDUMMY = 0xE2 };   // (Pichu's, WEAPON_KIND_PICHU_SPECIALUPDUMMY, the same article id: PT1219 round 6, claim ult.r6.pichu-dummy)   // (the Quick Attack's dummy, WEAPON_KIND_PIKACHU_SPECIALUPDUMMY)
