// ult_ft_snake_art.h — wave 11c of the weapons (research/ultimate/status_interpreter.md section 27c; the code is ult_ft_snake_art.inc, included by ult_article_tier4.inc).
// Included at the end of ult_article.h.
#pragma once

// Snake's Cypher (WEAPON_KIND_SNAKE_CYPHER 0x196; FIGHTER_SNAKE_GENERATE_ARTICLE_CYPHER 2) and C4 (WEAPON_KIND_SNAKE_C4 0x197; article 3). The statuses are the numbers the trace shows
// (the article's own lua status ids): the Cypher's ATTACH 0 (carried on the hand) and DETACH 2 (cut loose, rising); C4's START 0 and ESTABLISH 2 (both carried on the hand), FALL 1 and LAND 6
enum {
    ULT_WK_SNAKE_NIKITA = 0x194, ULT_SNAKE_ARTICLE_NIKITA_LAUNCHER = 5, ULT_WK_SNAKE_CYPHER = 0x196, ULT_WK_SNAKE_C4 = 0x197, ULT_SNAKE_ARTICLE_CYPHER = 2, ULT_SNAKE_ARTICLE_C4 = 3,
    ULT_WS_CYP_ATTACH = 0, ULT_WS_CYP_DETACH = 2, ULT_WS_C4_START = 0, ULT_WS_C4_FALL = 1, ULT_WS_C4_ESTABLISH = 2, ULT_WS_C4_LAND = 6, ULT_WS_C4_EXPLOSION = 7,
    ULT_WK_SNAKE_C4_SWITCH = 0x198, ULT_SNAKE_ARTICLE_C4_SWITCH = 4
};
