// ult_ft_rockman_art_buster.h — Mega Man's Rock Buster and his arm article (research/ultimate/status_interpreter.md section 64b). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_ROCKMAN_ROCKBUSTER 0x145 (325): made by the normals' game scripts (generate_article_enable(FIGHTER_ROCKMAN_GENERATE_ARTICLE_ROCKBUSTER) = 0), a sphere that flies 2.5 a record for 24
// (param_rockbuster). WEAPON_KIND_ROCKMAN_RIGHTARM 0x153 (339): the model of the buster arm changing form, made by Mega Man's C++ (no generate: the id below is the sim's own).
// WEAPON_KIND_ROCKMAN_CHARGESHOT 0x149 (329): the forward smash's Charge Shot (FIGHTER_ROCKMAN_GENERATE_ARTICLE_CHARGESHOT 4, game_attacks4 frame 19), sized, sped and lived by the charge
enum { ULT_WK_ROCKMAN_CHARGESHOT = 0x149, ULT_ROCKMAN_ARTICLE_CHARGESHOT = 4 };
enum { ULT_WK_ROCKMAN_ROCKBUSTER = 0x145, ULT_ROCKMAN_ARTICLE_ROCKBUSTER = 0, ULT_WK_ROCKMAN_ARM = 0x153, ULT_ROCKMAN_ARTICLE_ARM = 0x7B };

// The arm form commands of the fighter's expression scripts (notify_event_msc_cmd 0x1f5b14bb65, FIGHTER_ROCKMAN_ARM_*, _ARMFORM_*, frames) and the statuses that put the buster on (claims ult.rockman.arm-*).
void ult_rb_arm_notify(World *w, Entity *owner, u32 arm, u32 form, u32 frames);
void ult_rb_fighter_status(World *w, Entity *owner, s32 status);
