// ult_ft_demon_art.h — Kazuya's Devil Blaster (research/ultimate/status_interpreter.md section 53g). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_DEMON_BLASTER 0x259 (601): the shot of the neutral special (SPECIAL_N_GROUND_SHOOT / AIR_SHOOT), FIGHTER_DEMON_GENERATE_ARTICLE_BLASTER (the lua constant gives the id)
enum { ULT_WK_DEMON_BLASTER = 0x259, ULT_WS_DBL_FLY = 0, ULT_WS_DBL_STAY = 1 };
static inline bool dbl_kind(s32 kind) { return kind == ULT_WK_DEMON_BLASTER; }
