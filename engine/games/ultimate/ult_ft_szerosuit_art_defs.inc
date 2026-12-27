// ult_ft_szerosuit_art_defs.inc — the UltWeaponDef rows of wave 19e (research/ultimate/status_interpreter.md section 35e). Included by ult_article.c after the kWeaponsRockman table.
static const UltWeaponDef kWeaponsSzerosuit[] = {
    // Zero Suit Samus's Paralyzer shot (claims ult.szerosuit.paralyzer-*; sp_szerosuit_para_hit): a straight flight at param_paralyzer_bullet speed (speed_tame when charged) for life frames
    { ULT_WK_SZEROSUIT_PARALYZER_BULLET, "szerosuit", ULT_SZEROSUIT_ARTICLE_PARALYZER_BULLET, "szerosuit_paralyzer_bullet", "szerosuit_paralyzer_bullet",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_paralyzer_bullet", 0.0F },
};
