// ult_ft_simon_art_defs.inc — the UltWeaponDef rows of wave 34c (research/ultimate/status_interpreter.md section 50c). Included by ult_article.c.
static const UltWeaponDef kWeaponsSimon[] = {
    // Simon's and Richter's Holy Water (claims ult.simon.holywater-*; sp_simon_water, sp_richter_water, sp_simon_art): an item the down special puts in the hand (generate_article_have_item) and throws
    { ULT_WK_SIMON_HOLYWATER, "simon", ULT_SX_ARTICLE_HOLYWATER, "simon_holywater", "simon_holywater", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_holywater", 0.0F },
    { ULT_WK_RICHTER_HOLYWATER, "richter", ULT_SX_ARTICLE_HOLYWATER, "richter_holywater", "richter_holywater", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_holywater", 0.0F },
};
