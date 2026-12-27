// ult_ft_demon_art_defs.inc — the UltWeaponDef row of wave 37g (research/ultimate/status_interpreter.md section 53g). Included by ult_article.c after the kWeaponsGaogaen table.
static const UltWeaponDef kWeaponsDemon[] = {
    // Kazuya's Devil Blaster (claim ult.demon.blaster; sp_demon_nhit): a straight flier whose boxes are the agent's game scripts (fly_n / fly_hi / fly_lw and the air three); it goes on through what it hits.
    // The article id is the lua constant's (ult_article_generate looks it up), so the row's id never matches by number
    { ULT_WK_DEMON_BLASTER, "demon", -1, "demon_blaster", "demon_blaster", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_blaster", 0.0F },
};
