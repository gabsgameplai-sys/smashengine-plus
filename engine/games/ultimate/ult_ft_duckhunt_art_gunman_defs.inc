// ult_ft_duckhunt_art_gunman_defs.inc — the UltWeaponDef rows of wave 34e (research/ultimate/status_interpreter.md section 50e). Included by ult_article.c.
static const UltWeaponDef kWeaponsDuckhuntGunman[] = {
    // Duck Hunt's Wild Gunman (down special; claims ult.duckhunt.gunman-*; sp_duckhunt_gunman2, _gunman_far) and the shot he fires (made by him: the row's article id never matches a generate)
    { ULT_WK_DH_GUNMAN, "duckhunt", ULT_DUCKHUNT_ARTICLE_GUNMAN, "duckhunt_gunman", "duckhunt_gunman", 0, "param_gunman", 0.0F },
    { ULT_WK_DH_GUNMAN_BULLET, "duckhunt", -34, "duckhunt_gunmanbullet", "duckhunt_gunmanbullet", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
};
