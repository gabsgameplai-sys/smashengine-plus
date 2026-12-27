// ult_article_tier4_defs.inc — the UltWeaponDef rows of wave 7 (task b; research/ultimate/status_interpreter.md section 23b). Included by ult_article.c after the kWeapons table.
static const UltWeaponDef kWeaponsTier4[] = {
    // Diddy Kong's peanut (claims ult.diddy.peanut-*; sp_diddy_art / _away / _ground): an item of native code, flown by the numbers the trace gives
    { ULT_WK_DIDDY_PEANUT, "diddy", ULT_DIDDY_ARTICLE_ITEM_PEANUTS, "diddy_peanuts_item", "diddy_peanuts_item", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_special_n", 0.0F },
    // Diddy Kong's Banana Peel (claims ult.diddy.banana-*; sp_diddy_banana_place / _trip / _own / _throw): the common banana item, flown by the traces' numbers
    { ULT_WK_DIDDY_BANANA, "diddy", ULT_DIDDY_ARTICLE_ITEM_BANANA, "banana", "banana", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_special_lw", 0.0F },
    // Pichu's thunder jolt (claim ult.pichu.jolt; sp_pichu_ground / _art): Pikachu's, the weapon path of 'dengeki' is the owner's
    { ULT_WK_PICHU_DENGEKI, "pichu", 0, "pichu_dengeki", "pichu_dengeki", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, NULL, 0.0F },
    // Duck Hunt's clay pigeon and can (claims ult.duckhunt.clay-*, ult.duckhunt.can-*; sp_duckhunt_art / _away / _ground)
    { ULT_WK_DUCKHUNT_CLAY, "duckhunt", ULT_DUCKHUNT_ARTICLE_CLAY, "duckhunt_clay", "duckhunt_clay", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_clay", 0.0F },
    { ULT_WK_DUCKHUNT_CAN, "duckhunt", ULT_DUCKHUNT_ARTICLE_CAN, "duckhunt_can", "duckhunt_can", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_can", 0.0F },
};
