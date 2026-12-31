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
    // Hero's Frizz / Frizzle / Kafrizz (claims ult.brave.fireball-*; sp_brave_pt_n, sp_brave_pt_n2): its hit bursts it the record after (the Frizzle's two boxes each go on their own hit): hs_hit, not the shared end of a hit
    { ULT_WK_BRAVE_FIREBALL, "brave", ULT_BRAVE_ARTICLE_FIREBALL, "brave_fireball", "brave_fireball", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_fireball", 0.0F },
    // Zap / Zapple / Kazap's spark on the fighter the sword hit (claims ult.brave.spark-*; sp_brave_pt_s, sp_brave_pt_s2) and Kazap's bolts (ult.brave.lightning-*)
    { ULT_WK_BRAVE_SPARK, "brave", ULT_BRAVE_ARTICLE_SPARK, "brave_spark", "brave_spark", SM_ARTF_PIERCE, "param_spark", 0.0F },
    { ULT_WK_BRAVE_LIGHTNING, "brave", ULT_BRAVE_ARTICLE_LIGHTNING, "brave_lightning", "brave_lightning", SM_ARTF_PIERCE, "param_lightning", 0.0F },
};
