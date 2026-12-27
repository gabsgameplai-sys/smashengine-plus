// ult_ft_rockman_art_buster_defs.inc — the UltWeaponDef rows of wave 48b (research/ultimate/status_interpreter.md section 64b). Included by ult_article.c after the kWeaponsMewtwo table.
static const UltWeaponDef kWeaponsRockmanBuster[] = {
    // Mega Man's Rock Buster (claim ult.rockman.buster-flight; sp_rockman_nrm_jab / _ftilt / _nair): param_rockbuster life 24, speed 2.5; its box is the agent's game script (0x0cdfb37cfb)
    { ULT_WK_ROCKMAN_ROCKBUSTER, "rockman", ULT_ROCKMAN_ARTICLE_ROCKBUSTER, "rockman_rockbuster", "rockman_rockbuster", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_rockbuster", 0.0F },
    // the forward smash's Charge Shot (claim ult.rockman.chargeshot): param_chargeshot life / speed / scale from min to max by the smash's charge; its box is the agent's game script (game_regular)
    { ULT_WK_ROCKMAN_CHARGESHOT, "rockman", ULT_ROCKMAN_ARTICLE_CHARGESHOT, "rockman_chargeshot", "rockman_chargeshot", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_chargeshot", 0.0F },
    // the buster arm's changing model (claim ult.rockman.arm-article): no box, no script
    { ULT_WK_ROCKMAN_ARM, "rockman", ULT_ROCKMAN_ARTICLE_ARM, "rockman_rightarm", "rockman_rightarm", 0, NULL, 0.0F },
};
