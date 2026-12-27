// ult_ft_kirby_art_defs.inc — the UltWeaponDef rows of wave 24a (research/ultimate/status_interpreter.md section 40a). Included by ult_article.c after the kWeaponsJackFire table.
static const UltWeaponDef kWeaponsKirby[] = {
    // Kirby's Final Cutter shot (claims ult.kirby.cutter-shot-*; sp_kirby_cutter_hit, sp_kirby_air): the blade that runs along the floor from the landing of the up special, param_finalcuttershot
    // speed 4.8 braking by 0.28 a tick for life 19. The article id is looked up by name at the generate (-1 here).
    { ULT_WK_KIRBY_FINALCUTTERSHOT, "kirby", -1, "kirby_finalcuttershot", "kirby_finalcuttershot", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_finalcuttershot", 0.0F },
    // Kirby's star (claims ult.kirby.star-*; sp_kirby_inhale_spit, sp_kirby_spit_pct*, sp_kirby_copy_*): index 1, picked by ULT_KIRBY_ARTICLE_STAR. The swallowed fighter rides it; its box hits others
    { ULT_WK_KIRBY_STARMISSILE, "kirby", ULT_KIRBY_ARTICLE_STAR, "kirby_starmissile", "kirby_starmissile", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_starmissile", 0.0F },
};
