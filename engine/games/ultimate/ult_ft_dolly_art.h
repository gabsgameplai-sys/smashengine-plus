// ult_ft_dolly_art.h — Terry's super specials' articles (research/ultimate/status_interpreter.md section 64a). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_DOLLY_BURST 0x209 (521): the Power Geyser's pillar (FIGHTER_DOLLY_GENERATE_ARTICLE_BURST 1); WEAPON_KIND_DOLLY_FIRE 0x20B (523): Buster Wolf's flame (_FIRE 3)
enum { ULT_WK_DOLLY_BURST = 0x209, ULT_WK_DOLLY_FIRE = 0x20B };
static inline bool dly_kind(s32 kind) { return kind == ULT_WK_DOLLY_BURST || kind == ULT_WK_DOLLY_FIRE; }
