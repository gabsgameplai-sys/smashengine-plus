// ult_ft_wario_art_defs.inc — the UltWeaponDef rows of wave 10 (research/ultimate/status_interpreter.md section 26a). Included by ult_article.c after the kWeapons tables.
static const UltWeaponDef kWeaponsWario[] = {
    // Wario's bike (claims ult.wario.bike-*; sp_wario_art): a weapon whose statuses are lua of its own agent (the weapon interpreter), the fighter rides it
    { ULT_WK_WARIO_BIKE, "wario", ULT_WARIO_ARTICLE_BIKE, "wario_wariobike", "wario_wariobike", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_wariobike", 0.0F },
    // the abandoned bike (an item, not a weapon; claim ult.wario.bike-escape): made when the rider jumps off
    { ULT_WK_WARIO_BIKE_ITEM, "wario", ULT_WARIO_ARTICLE_BIKE_ITEM, "wario_bike", "wario_bike", 0, NULL, 0.0F },
};
