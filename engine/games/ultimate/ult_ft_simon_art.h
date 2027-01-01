// ult_ft_simon_art.h — research/ultimate/status_interpreter.md section 50c; the code is ult_ft_simon_art.inc, included by ult_ft_rockman_art.inc: Simon's and Richter's
// Holy Water (ITEM_KIND_SIMONHOLYWATER 0x9A, ITEM_KIND_RICHTERHOLYWATER 0x9B; FIGHTER_<SIMON|RICHTER>_GENERATE_ARTICLE_HOLYWATER 9; claims ult.simon.holywater-*). Included at the end of ult_article.h.
#pragma once

enum { ULT_WK_SIMON_HOLYWATER = 0x9A, ULT_WK_RICHTER_HOLYWATER = 0x9B, ULT_SX_ARTICLE_HOLYWATER = 9 };
// the held jab's whip (WEAPON_KIND_SIMON_WHIP 0x1AD / _RICHTER_WHIP 0x1BE, article 0: ult_ft_simon_art_whip.inc; claims ult.simon.whip-hold-*). The sim's kinds are
// 0x10000 over the weapon kinds: 0x1AD is also ITEM_KIND_BUDDYBOMB, the sim's Grenade Egg (ULT_WK_BUDDY_BOMB), in the one kind space the sim's articles share
enum { ULT_WK_SIMON_WHIP = 0x10000 | 0x1AD, ULT_WK_RICHTER_WHIP = 0x10000 | 0x1BE };
// the nodes of the owner's held whip (Hookshot21 .. 27, then the anchor they hang from), for the frontend's draw; false when he holds none
bool ult_simon_whip_nodes(const World *w, const Entity *owner, f32 nodes[8][2]);
// ATTACK_LR_CHECK_POS of the fire's boxes (the shared rule of ult_damage.c: the item's place against the victim's; sp_simon_water 413; claim ult.simon.holywater-lr)
bool ult_article_lr_hbpos(const Entity *art);
// ItemModule::throw_item (the status code's Item.throw(angle, speed, ...)): the held Holy Water is let go
void ult_item_throw_lua(World *w, Entity *owner, f32 angle, f32 speed);
// FIGHTER_SIMON_INSTANCE_WORK_ID_FLAG_CROSS follows his crosses (the side special's blank motion while one is out): once a frame, at the fighter's act
void ult_simon_cross_flag(World *w, Entity *e);
