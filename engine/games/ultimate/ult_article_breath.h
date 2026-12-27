// ult_article_breath.h — research/ultimate/status_interpreter.md section 25a; the code is ult_article_breath.inc, included by ult_article.c: the kinds
// (WEAPON_KIND_*) and the FIGHTER_<KIND>_GENERATE_ARTICLE_* ids that make them. Included at the end of ult_article.h.
#pragma once

// The ground-skimming breaths: Bowser's (WEAPON_KIND_KOOPA_BREATH 0x6D; FIGHTER_KOOPA_GENERATE_ARTICLE_BREATH 0), Giga Bowser's (KOOPAG_BREATH 0x1B9; article 0) and Charizard's
// Flamethrower (PLIZARDON_BREATH 0xCE; article 0): MOVE 0 (a flight at a fixed speed that follows the floor), END 1 (Charizard's: five records standing where it ended)
enum { ULT_WK_KOOPA_BREATH = 0x6D, ULT_WK_KOOPAG_BREATH = 0x1B9, ULT_WK_PLIZARDON_BREATH = 0xCE, ULT_BF_ARTICLE_BREATH = 0, ULT_WS_BF_MOVE = 0, ULT_WS_BF_END = 1 };
