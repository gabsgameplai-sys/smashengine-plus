// ult_ft_murabito_art_tree.h — Villager's Timber (the watering can's water, the tree and its stump) (research/ultimate/status_interpreter.md section 51e). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_MURABITO_TREE 0x104 (STAND is what a grown tree does; APPEAR 0, DISAPPEAR 1, STAND 2, FALLEN 3), _STUMP 0x105 (WAIT 0, DISAPPEAR 1), _SPRINKLING_WATER 0x106 (FLOW 0). The ids are
// FIGHTER_MURABITO_GENERATE_ARTICLE_TREE 0xA and _SPRINKLING_WATER 0xB; the stump is the tree's own article (WEAPON_MURABITO_TREE_GENERATE_ARTICLE_STUMP 0).
enum {
    ULT_WK_MURABITO_TREE = 0x104, ULT_WK_MURABITO_STUMP = 0x105, ULT_WK_MURABITO_WATER = 0x106,
    ULT_MURABITO_ARTICLE_TREE = 0xA, ULT_MURABITO_ARTICLE_WATER = 0xB,
    ULT_WS_TREE_APPEAR = 0, ULT_WS_TREE_DISAPPEAR = 1, ULT_WS_TREE_STAND = 2, ULT_WS_TREE_FALLEN = 3,
};
// A hit on the tree: the segment the fighters' hitboxes are tested against (hit_data_tree's capsule), see ult_hit.c strike_items
bool ult_article_strike_seg(const World *w, const Entity *art, Vec3 *p0, Vec3 *p1);
// The felled tree's trunk as the sim has it (FALLEN, and the DISAPPEAR that ends a bound): the Tree joint stands on the tree's place and turns in the screen's plane, its axis along
// (-s, c) (the clip's rows at `frame` before the bound, the bound's own turn after). False when the tree stands (its clip is drawn as it is). Presentation reads it (models.c).
bool ult_article_tree_turn(const World *w, const Entity *e, f32 frame, f32 *c, f32 *s);
