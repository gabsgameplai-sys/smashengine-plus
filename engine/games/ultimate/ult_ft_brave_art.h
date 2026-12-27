// ult_ft_brave_art.h — Hero's Flash (research/ultimate/status_interpreter.md section 27d; the code is ult_ft_brave_art.inc, included by ult_article_tier4.inc).
// Included at the end of ult_article.h.
#pragma once

// Hero's Flash (WEAPON_KIND_BRAVE_FLASH 0x1FA; FIGHTER_BRAVE_GENERATE_ARTICLE_FLASH 4): START (a straight flight at param_flash speed1 / speed2 for life1 / life2 frames; the strong Flash2 is the second
// of each pair) and, once it has hit something or touched the stage, HIT (it stands pillar_life frames, its box a growing capsule). Claims ult.brave.flash-*
// Hero's Explosion (WEAPON_KIND_BRAVE_EXPLOSION 0x1F9; article 5): MOVE (param_explosion speed1 / speed2) and, on a hit, a touch or the life's end, EXPLODE (life1_explode / life2_explode)
enum { ULT_WK_BRAVE_EXPLOSION = 0x1F9, ULT_BRAVE_ARTICLE_EXPLOSION = 5, ULT_WK_BRAVE_FLASH = 0x1FA, ULT_BRAVE_ARTICLE_FLASH = 4, ULT_WK_BRAVE_CRASH = 0x1FC, ULT_WK_BRAVE_DEATHBALL = 0x1FB, ULT_BRAVE_ARTICLE_DEATHBALL = 6, ULT_BRAVE_ARTICLE_CRASH = 7, ULT_WS_HF_START = 0, ULT_WS_HF_HIT = 1   /* (the game's numbers: START1 0, HIT1 1, START2 2, HIT2 3; the strong pair adds 2) */ };
