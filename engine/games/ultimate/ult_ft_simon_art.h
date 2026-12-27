// ult_ft_simon_art.h — research/ultimate/status_interpreter.md section 50c; the code is ult_ft_simon_art.inc, included by ult_ft_rockman_art.inc: Simon's and Richter's
// Holy Water (ITEM_KIND_SIMONHOLYWATER 0x9A, ITEM_KIND_RICHTERHOLYWATER 0x9B; FIGHTER_<SIMON|RICHTER>_GENERATE_ARTICLE_HOLYWATER 9; claims ult.simon.holywater-*). Included at the end of ult_article.h.
#pragma once

enum { ULT_WK_SIMON_HOLYWATER = 0x9A, ULT_WK_RICHTER_HOLYWATER = 0x9B, ULT_SX_ARTICLE_HOLYWATER = 9 };
// ATTACK_LR_CHECK_POS of the fire's boxes (the shared rule of ult_damage.c: the item's place against the victim's; sp_simon_water 413; claim ult.simon.holywater-lr)
bool ult_article_lr_hbpos(const Entity *art);
// ItemModule::throw_item (the status code's Item.throw(angle, speed, ...)): the held Holy Water is let go
void ult_item_throw_lua(World *w, Entity *owner, f32 angle, f32 speed);
