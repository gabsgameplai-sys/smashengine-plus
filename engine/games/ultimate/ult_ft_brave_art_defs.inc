// ult_ft_brave_art_defs.inc — the UltWeaponDef rows of wave 11d (research/ultimate/status_interpreter.md section 27d). Included by ult_article.c after the kWeaponsWario tables.
static const UltWeaponDef kWeaponsBrave[] = {
    // Hero's Flash (claims ult.brave.flash-*; sp_brave_m2). The box of the flight hits and the weapon goes on to HIT (ult_ft_brave_art.inc), so it is no piercing one
    { ULT_WK_BRAVE_FLASH, "brave", ULT_BRAVE_ARTICLE_FLASH, "brave_flash", "brave_flash", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_flash", 0.0F },
    // Hero's Explosion (claims ult.brave.explosion-*; sp_brave_m4, m5)
    { ULT_WK_BRAVE_EXPLOSION, "brave", ULT_BRAVE_ARTICLE_EXPLOSION, "brave_explosion", "brave_explosion", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_explosion", 0.0F },
    // Hero's Crash (claims ult.brave.crash-*; sp_brave_m10): a standing blast made by the self-destruct command, no flight
    { ULT_WK_BRAVE_CRASH, "brave", ULT_BRAVE_ARTICLE_CRASH, "brave_crash", "brave_crash", SM_ARTF_PIERCE, "param_crash", 0.0F },
    // Hero's Deathball (claims ult.brave.deathball*; sp_brave_m16 .. m18): START1 the flying ball, START2 a blast standing 30 units out
    { ULT_WK_BRAVE_DEATHBALL, "brave", ULT_BRAVE_ARTICLE_DEATHBALL, "brave_deathball", "brave_deathball", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_deathball", 0.0F },
};
