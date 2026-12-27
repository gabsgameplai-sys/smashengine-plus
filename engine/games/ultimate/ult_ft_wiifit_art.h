// ult_ft_wiifit_art.h — wave 9 (task b, mechanisms) of the weapons (research/ultimate/status_interpreter.md section 25b; the code is ult_ft_wiifit_art.inc, included by ult_article.c).
// Included at the end of ult_article.h.
#pragma once

// Wii Fit Trainer's Header ball (ITEM_KIND_WIIFITBALL 0x8F, "wiifit_ball"): native code, made by SPECIAL_S's first frame (no ArticleModule call in the lua, claim ult.wiifit.ball-spawn); the
// article id below is ours. STAY 3 (rising, then hovering), HIT 5 (after a fighter's hit on it). The first article that a fighter's hitbox hits (ult_article_struck).
enum { ULT_WK_WIIFIT_BALL = 0x8F, ULT_WIIFIT_ARTICLE_BALL = 0x7010, ULT_WS_WB_STAY = 3, ULT_WS_WB_HIT = 5, ULT_WIIFIT_SPECIAL_S = 0x1DD, ULT_WIIFIT_SPECIAL_N_HOLD = 481, ULT_WIIFIT_SPECIAL_N_SHOOT = 482, ULT_WK_WIIFIT_SUN = 0xED, ULT_WIIFIT_ARTICLE_SUN = 1 };

// A fighter's active hitbox `hb` reaches article `art` (ult_hit.c detect): true when the article takes the hit (its lock, the fighter's stop and the article's own reaction are done here).
bool ult_article_struck(World *w, Entity *art, Entity *atk, u32 hb);
bool ult_article_struck_by_weapon(World *w, Entity *art, Entity *wp, u32 hb);   // (another weapon's box: a clinging Pikmin only)
// Does the article take a fighter's hit at all (its hurt sphere's radius in *r)?
bool ult_article_strikable(const World *w, const Entity *art, f32 *r);
// The fighter entered a status (ult_change_status): the articles its native code makes (Wii Fit's ball at SPECIAL_S).
void ult_article_status_entered(World *w, Entity *owner, s32 status);
