// ult_article_throwaway_defs.inc — the UltWeaponDef rows of R4-U-ITEMS (ult_article_throwaway.inc). Included by ult_article.c.
static const UltWeaponDef kWeaponsThrowaway[] = {
    // Robin's spent tome thrown away (ITEM_THROW's item_light_throw_drop) and spent Levin Sword (the attack's throwaway_sword): items anyone picks up and throws
    { ULT_WK_REFLET_BOOKITEM, "reflet", ULT_REFLET_ARTICLE_BOOKITEM, "reflet_book", "book", SM_ARTF_PROJECTILE, NULL, 0.0F },
    { ULT_WK_REFLET_SWORDITEM, "reflet", ULT_REFLET_ARTICLE_SWORDITEM, "reflet_thundersword", "thundersword", SM_ARTF_PROJECTILE, NULL, 0.0F },
    // the wood a felled Timber tree leaves (its first floor contact)
    { ULT_WK_MURABITO_WOOD, "murabito", ULT_MURABITO_ARTICLE_WOOD, "murabito_wood", "wood", SM_ARTF_PROJECTILE, NULL, 0.0F },
};
