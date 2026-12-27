// ult_article_tier1.h — research/ultimate/status_interpreter.md section 20a; the code is ult_article_tier1.inc, included by ult_article.c: the kinds
// (WEAPON_KIND_*) and the FIGHTER_<KIND>_GENERATE_ARTICLE_* ids that make them. Included at the end of ult_article.h.
#pragma once

// Kamui: the Dragon Fang Shot (RYUSENSYA) and the models of the dragon hand (up special), the spear hand (side special) and the water dragon (entrance)
enum { ULT_WK_KAMUI_RYUSENSYA = 0x174, ULT_WK_KAMUI_DRAGONHAND = 0x175, ULT_WK_KAMUI_SPEARHAND = 0x176, ULT_WK_KAMUI_WATERDRAGON = 0x177 };
enum { ULT_KAMUI_ARTICLE_RYUSENSYA = 0, ULT_KAMUI_ARTICLE_DRAGONHAND = 1, ULT_KAMUI_ARTICLE_SPEARHAND = 2, ULT_KAMUI_ARTICLE_WATERDRAGON = 3 };

// Dark Samus: the charge shot (CSHOT), missile (MISSILE), super missile (SUPERMISSILE) and bomb (BOMB): twins of Samus's (their statuses run the same code) except the bomb
enum { ULT_WK_SAMUS_BOMB = 0x26, ULT_SAMUS_ARTICLE_BOMB = 1 };   // (Samus's own morph ball bomb: the same statuses)
enum { ULT_WK_SAMUSD_CSHOT = 0x2E, ULT_WK_SAMUSD_BOMB = 0x2F, ULT_WK_SAMUSD_MISSILE = 0x30, ULT_WK_SAMUSD_SUPERMISSILE = 0x34 };
enum { ULT_SAMUSD_ARTICLE_CSHOT = 0, ULT_SAMUSD_ARTICLE_BOMB = 1, ULT_SAMUSD_ARTICLE_MISSILE = 2, ULT_SAMUSD_ARTICLE_SUPERMISSILE = 6 };

// Ridley: the Plasma Breath's fireball (BREATH), flying 0, ending 1
enum { ULT_WK_RIDLEY_BREATH = 0x1B7, ULT_RIDLEY_ARTICLE_BREATH = 0, ULT_WS_BREATH_FLY = 0, ULT_WS_BREATH_END = 1 };

// Villager: the Lloid Rocket (CLAYROCKET: READY 0, RIDE 1, FLY 2, FALL 3, BURST 4), the balloons (WAIT 0, BURST 1, DETACH 2) and the helmet of Balloon Trip, the seed (HAVED 0, PLANTED 1) and the
// sprout (APPEAR 0, DISAPPEAR 1, GROW 2) of Timber, and the house of the entrance
enum { ULT_WK_MURABITO_BALLOON = 0x100, ULT_WK_MURABITO_CLAYROCKET = 0x101, ULT_WK_MURABITO_SEED = 0x102, ULT_WK_MURABITO_SPROUT = 0x103, ULT_WK_MURABITO_HELMET = 0x107, ULT_WK_MURABITO_HOUSE = 0x10B };
enum { ULT_MURABITO_ARTICLE_BALLOON = 6, ULT_MURABITO_ARTICLE_CLAYROCKET = 7, ULT_MURABITO_ARTICLE_SEED = 8, ULT_MURABITO_ARTICLE_SPROUT = 9, ULT_MURABITO_ARTICLE_HELMET = 0xC, ULT_MURABITO_ARTICLE_HOUSE = 0x10 };
enum { ULT_WS_ROCKET_READY = 0, ULT_WS_ROCKET_RIDE = 1, ULT_WS_ROCKET_FLY = 2, ULT_WS_ROCKET_FALL = 3, ULT_WS_ROCKET_BURST = 4 };
enum { ULT_WS_LLOID_FLY = 1, ULT_WS_LLOID_BURST = 2 };   // Isabelle's Lloid Trap (WEAPON_SHIZUE_CLAYROCKET_STATUS_KIND_*): READY is ULT_WS_ROCKET_READY

// Balloon Trip's control energy re-reads the balloon count (ult_kinetic.c)
void ult_kinetic_balloon_refresh(World *w, Entity *e);

// Sonic: the spring of the up special (GIMMICKJUMP: START 0, WAIT 1, SPRING_SQUAT 2, SPRING 3, FALL 4, REMOVE 5, BOUND 6)
enum { ULT_WK_SONIC_GIMMICKJUMP = 0xD2, ULT_SONIC_ARTICLE_GIMMICKJUMP = 1 };

// Byleth: Failnaught's arrow (ARROW1: HAVED 0 on the bow, FLY 1, STAY 2, VANISH 3) and the full charge's (ARROW2), the weapons' models of the other specials (BOW, AXE, SPEAR, SWORD, BATON, SWORDFLARE)
enum { ULT_WK_MASTER_AXE = 0x20C, ULT_WK_MASTER_BOW = 0x20D, ULT_WK_MASTER_ARROW1 = 0x20E, ULT_WK_MASTER_ARROW2 = 0x20F, ULT_WK_MASTER_SPEAR = 0x210, ULT_WK_MASTER_SWORD = 0x211, ULT_WK_MASTER_BATON = 0x212,
       ULT_WK_MASTER_SWORDFLARE = 0x215 };
enum { ULT_MASTER_ARTICLE_AXE = 0, ULT_MASTER_ARTICLE_BOW = 1, ULT_MASTER_ARTICLE_ARROW1 = 2, ULT_MASTER_ARTICLE_ARROW2 = 3, ULT_MASTER_ARTICLE_SPEAR = 4, ULT_MASTER_ARTICLE_SWORD = 5, ULT_MASTER_ARTICLE_BATON = 6,
       ULT_MASTER_ARTICLE_SWORD2 = 8 };

// Snake: the grenade (an ITEM, ITEM_KIND_SNAKEGRENADE 0x96: HAVED 2 in the hand, THROWN 5, EXPLODE 7; FIGHTER_SNAKE_GENERATE_ARTICLE_GRENADE 0xD) and the pin (WEAPON_KIND_SNAKE_GRENADE 0x199, article 0xC), the
// Nikita launcher (0x194, article 5) and its missile (0x195, in the launcher's script), C4 (0x197, article 3) and the Cypher (0x196, article 2)
enum { ULT_WK_SNAKE_GRENADE_ITEM = 0x96, ULT_WK_SNAKE_GRENADE_PIN = 0x199, ULT_SNAKE_ARTICLE_GRENADE = 0xD, ULT_SNAKE_ARTICLE_GRENADE_PIN = 0xC };
enum { ULT_WS_SGREN_HAVED = 2, ULT_WS_SGREN_THROWN = 5, ULT_WS_SGREN_EXPLODE = 7 };

// FighterSpecializer_Snake::is_constraint_article(owner, article): the owner has that article and it is still in his hand (the grenade before the throw)
bool ult_article_constrained(const World *w, const Entity *owner, s32 article_id);

// ArticleModule::set_frame(owner, article_id, frame) from a game script: the owner's wave 4 article of that id continues its motion at that frame.
void ult_article_set_frame(World *w, Entity *owner, s32 article_id, f32 frame);
void ult_article_set_rate(World *w, Entity *owner, s32 article_id, f32 rate);   // (ArticleModule::set_rate, SET_RATE_ARTICLE)

// The radius a wave 4 article's hitbox of `radius` reaches with in the contact test (true, and *out set, for the kinds whose reach is not the stored size: scaled with the model, or short of it).
bool ult_article_tier1_reach(World *w, const Entity *e, f32 radius, f32 *out);
