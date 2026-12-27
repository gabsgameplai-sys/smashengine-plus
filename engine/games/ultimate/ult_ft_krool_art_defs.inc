// ult_ft_krool_art_defs.inc — the UltWeaponDef rows of wave 34d (research/ultimate/status_interpreter.md section 50d). Included by ult_article.c.
static const UltWeaponDef kWeaponsKrool[] = {
    // K. Rool's Crownerang (claims ult.krool.crown*; sp_krool_s_hit2 / _away2): the article stands still, its hitbox rides the crown model's thrown motion
    { ULT_WK_KROOL_CROWN, "krool", ULT_KROOL_ARTICLE_CROWN, "krool_crown", "krool_crown", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
    // the crown that fell, an item anyone picks up and throws (claims ult.krool.crown-item*): made by K. Rool's C++ where the missed Crownerang lands, ult_ft_krool_art.inc
    { ULT_WK_KROOL_ITEMCROWN, "krool", ULT_KROOL_ARTICLE_ITEMCROWN, "krool_itemcrown", "kroolcrown", SM_ARTF_PROJECTILE, NULL, 0.0F },
};
