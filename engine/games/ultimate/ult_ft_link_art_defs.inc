// ult_ft_link_art_defs.inc — the UltWeaponDef rows of wave 50c (research/ultimate/status_interpreter.md section 66c). Included by ult_article.c after the kWeaponsDolly table.
static const UltWeaponDef kWeaponsLink[] = {
    // Link's sword beam (claim ult.w48f.link-swordbeam; sp_link_nrm_fsmash): param_swordbeam; reflectable and shieldable, not absorbable (its box is the agent's game script)
    { ULT_WK_LINK_SWORDBEAM, "link", ULT_LINK_ARTICLE_SWORDBEAM, "link_swordbeam", "link_swordbeam", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_swordbeam", 0.0F },
    // Snake's Trench Mortar (claim ult.snake.usmash-mortar; sp_snake_nrm_usmash_dsmash_ftilt, sp_snake_smash): the up smash's model, and the shell it shoots (param_trenchmortarbullet)
    { ULT_WK_SNAKE_TRENCHMORTAR, "snake", ULT_SNAKE_ARTICLE_TRENCHMORTAR, "snake_trenchmortar", "snake_trenchmortar", 0, NULL, 0.0F },
    { ULT_WK_SNAKE_TRENCHMORTAR_BULLET, "snake", ULT_SNAKE_ARTICLE_TRENCHMORTAR_BULLET, "snake_trenchmortarbullet", "snake_trenchmortar_bullet", SM_ARTF_PROJECTILE, "param_trenchmortarbullet", 0.0F },
};
