// ult_article_simple_defs.inc — the def rows of wave PT1219 round 6's weapons (ult_article_simple.inc; kinds in ult_article_simple.h). Air Shooter, the Hard Knuckle and Isabelle's pellet are
// reflectable in the game (their ATTACK's reflect flag); the reflect of the weapons of this file is not modelled (as Villager's pellet and pot).
static const UltWeaponDef kWeaponsSimple[] = {
    { ULT_WK_ROCKMAN_AIRSHOOTER, "rockman", ULT_ROCKMAN_ARTICLE_AIRSHOOTER, "rockman_airshooter", "rockman_airshooter", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_airshooter", 0.0F },
    { ULT_WK_ROCKMAN_HARDKNUCKLE, "rockman", ULT_ROCKMAN_ARTICLE_HARDKNUCKLE, "rockman_hardknuckle", "rockman_hardknuckle", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE | SM_ARTF_FIGHTER_HITLAG, "param_hardknuckle", 0.0F },
    { ULT_WK_GAMEWATCH_BREATH, "gamewatch", ULT_GAMEWATCH_ARTICLE_BREATH, "gamewatch_breath", "gamewatch_breath", SM_ARTF_PIERCE, "param_breath", 0.0F },
    { ULT_WK_BRAVE_TORNADO, "brave", ULT_BRAVE_ARTICLE_TORNADO, "brave_tornado", "brave_tornado", SM_ARTF_PIERCE, "param_tornado", 0.0F },
    { ULT_WK_SHIZUE_BULLET, "shizue", ULT_SHIZUE_ARTICLE_BULLET, "shizue_bullet", "shizue_bullet", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_bullet", 0.0F },
    { ULT_WK_BUDDY_PAD, "buddy", ULT_BUDDY_ARTICLE_PAD, "buddy_pad", "buddy_pad", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE | SM_ARTF_FIGHTER_HITLAG, "param_pad", 0.0F },
    { ULT_WK_PACKUN_POISONBREATH, "packun", ULT_PACKUN_ARTICLE_POISONBREATH, "packun_poisonbreath", "packun_poisonbreath", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_poisonbreath", 0.0F },   // (its reflect, reflect_mul_max, not modelled)
    { ULT_WK_INKLING_SPLASH, "inkling", ULT_INKLING_ARTICLE_SPLASH, "inkling_splash", "inkling_splash", SM_ARTF_PIERCE | SM_ARTF_FIGHTER_HITLAG, "param_splash", 0.0F },
};
