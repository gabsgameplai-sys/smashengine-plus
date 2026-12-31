// ult_ft_tantan_art.h — Min Min's arm articles (research/ultimate/status_interpreter.md section 49a-50b). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_TANTAN_SPIRALLEFT 0x216 / _SPIRALRIGHT 0x217 (the arm's rope: SHOOT 1 while the fist goes out, REWIND 3 when it comes back), _PUNCH1 .. 3 0x218 .. 0x21A (the fists: SHOOT 0, BACK 1, BOUND 2;
// the hit is theirs), _RING 0x21B (the third right arm's ring thrown at the end of the reach). The ids are FIGHTER_TANTAN_GENERATE_ARTICLE_SPIRALLEFT 0 / SPIRALRIGHT 1 / RING 2 / PUNCH1 .. 3 = 3 .. 5.
enum {
    ULT_WK_TANTAN_SPIRALLEFT = 0x216, ULT_WK_TANTAN_SPIRALRIGHT = 0x217, ULT_WK_TANTAN_PUNCH1 = 0x218, ULT_WK_TANTAN_PUNCH2 = 0x219, ULT_WK_TANTAN_PUNCH3 = 0x21A, ULT_WK_TANTAN_RING = 0x21B,
    ULT_TANTAN_ARTICLE_SPIRALLEFT = 0, ULT_TANTAN_ARTICLE_SPIRALRIGHT = 1, ULT_TANTAN_ARTICLE_RING = 2, ULT_TANTAN_ARTICLE_PUNCH1 = 3,
    ULT_WS_TM_SPIRAL_WAIT = 0, ULT_WS_TM_SPIRAL_SHOOT = 1, ULT_WS_TM_SPIRAL_REWIND = 3, ULT_WS_TM_PUNCH_SHOOT = 0, ULT_WS_TM_PUNCH_BACK = 1, ULT_WS_TM_PUNCH_BOUND = 2,
};

// The other article of an arm's pair (presentation, PT1230b ULT-MINMIN): a rope's fist or a fist's rope, of the attacks and the up special (the pair's art.id, TM_PAIR) and of the grab
// (its slots: rope L 0, fist L 1, rope R 2, fist R 3); NULL when it is gone. *right: the arm's side (the rope's kind).
const Entity *ult_tantan_pair(const World *w, const Entity *e, bool *right);
