// ult_ft_trail_art.h — Sora's Thunder (cloud 0x260, bolt 0x261) and Blizzard (ice 0x262). Included at the end of ult_article.h (research/ultimate/status_interpreter.md section 51a).
#pragma once

// WEAPON_KIND_TRAIL_CLOUD 0x260 (608): the cloud of Thunder (no hitbox; it makes its bolt and goes with it); WEAPON_KIND_TRAIL_THUNDER 0x261 (609): START 0, FALL 1, END 2 (fell the whole length with no floor), LANDING 3;
// WEAPON_KIND_TRAIL_ICE 0x262 (610): one shard of Blizzard. The cloud and the ice are made by the fighter's ids (FIGHTER_TRAIL_GENERATE_ARTICLE_CLOUD / _ICE: ult_lua_cval); the bolt by the cloud (a private id)
enum { ULT_WK_TRAIL_CLOUD = 0x260, ULT_WK_TRAIL_THUNDER = 0x261, ULT_WK_TRAIL_ICE = 0x262, ULT_TRAIL_ARTICLE_BOLT = 0x7F35,
       ULT_WS_TH_START = 0, ULT_WS_TH_FALL = 1, ULT_WS_TH_END = 2, ULT_WS_TH_LANDING = 3 };
// Sora's spell row of param_special_n (Fire 0, Blizzard 1, Thunder 2): set at a status change, read by get_param_float (claim ult.trail.param-row)
void ult_trail_status_row(World *w, Entity *e, s32 status);
