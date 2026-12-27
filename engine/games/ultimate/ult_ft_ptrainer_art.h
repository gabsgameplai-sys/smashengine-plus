// ult_ft_ptrainer_art.h — wave 10 (recordings) of the weapons (research/ultimate/status_interpreter.md section 26d; the code is ult_ft_ptrainer_art.inc, included by ult_article_tier4.inc).
// Included at the end of ult_article.h.
#pragma once

// Ivysaur's Bullet Seed (WEAPON_KIND_PFUSHIGISOU_SEED 0x182; FIGHTER_PFUSHIGISOU_GENERATE_ARTICLE_SEED 0) and Razor Leaf (PFUSHIGISOU_LEAFCUTTER 0x183; article 1): one status, MOVE 0
enum { ULT_WK_PFUSH_SEED = 0x182, ULT_WK_PFUSH_LEAF = 0x183, ULT_PFUSH_ARTICLE_SEED = 0, ULT_PFUSH_ARTICLE_LEAF = 1, ULT_WS_IV_MOVE = 0, ULT_WS_IV_SEED_HIT = 2 };

// The velocity the traced weapon `id` shows on a tick (oracle point "item.vel", ultimatesim.c): Razor Leaf's random angle steps and its floor bounce are the game's, read off the trace (claim ult.pfushigisou.leaf-turn)
// Hero's Snooze (WEAPON_KIND_BRAVE_SLEEP 0x1FD; FIGHTER_BRAVE_GENERATE_ARTICLE_SLEEP 8): a straight flight at param_sleep speed for life frames, the sleep box a piercing sphere growing with the script (claim ult.brave.sleep)
enum { ULT_WK_BRAVE_SLEEP = 0x1FD, ULT_BRAVE_ARTICLE_SLEEP = 8 };
// Squirtle's Water Gun (WEAPON_KIND_PZENIGAME_WATER 0x181, article 0; claim ult.pzenigame.water-gun, wave 33c): a flinchless push (ult_ft_ptrainer_art.inc, the iv_ chain)
enum { ULT_WK_PZ_WATER = 0x181, ULT_PZ_ARTICLE_WATER = 0, ULT_WS_PZ_HIT = 1, ULT_WS_PZ_END = 2 };

typedef struct UltIvFeed { u32 id, tick; f32 vx, vy; } UltIvFeed;
