// ult_ft_kirby_art.h — Kirby's Final Cutter shot (research/ultimate/status_interpreter.md section 40a). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_KIRBY_FINALCUTTERSHOT (the probe's item kind 61, items.rs 0x3D). The id the fighter's script passes (FIGHTER_KIRBY_GENERATE_ARTICLE_FINALCUTTERSHOT) is resolved by name
// at the generate (ult_lua_cval), so the def row carries -1.
enum { ULT_WK_KIRBY_FINALCUTTERSHOT = 0x3D };
// WEAPON_KIND_KIRBY_STARMISSILE (the probe's item kind 62, items.rs 0x3E; wave 27d, section 43d): the star the swallowed fighter flies in (the plain spit's and the copy swallow's). Made by
// ult_special_star_shot (ult_catch_special.c) with the article id -2 (no lua id: the star is a C++ object of the swallow's link event).
enum { ULT_WK_KIRBY_STARMISSILE = 0x3E, ULT_KIRBY_ARTICLE_STAR = -2 };
