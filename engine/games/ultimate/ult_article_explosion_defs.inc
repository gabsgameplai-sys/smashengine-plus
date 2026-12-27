// ult_article_explosion_defs.inc — the UltWeaponDef rows of wave 11e (research/ultimate/status_interpreter.md section 27e). Included by ult_article.c after the kWeaponsPtrainer table.
static const UltWeaponDef kWeaponsExplosion[] = {
    // Charizard's Flare Blitz explosion (claim ult.plizardon.explosion; sp_plizardon_art)
    { ULT_WK_PLIZARDON_EXPLOSION, "plizardon", ULT_PLIZARDON_ARTICLE_EXPLOSION, "plizardon_explosion", "plizardon_explosion", SM_ARTF_PIERCE, "param_explosion", 0.0F },
    // Mythra's Explosive Shot (claim ult.elight.explosive-shot; sp_eflame_art 800)
    { ULT_WK_ELIGHT_EXPLOSIVE, "elight", ULT_ELIGHT_ARTICLE_EXPLOSIVE, "elight_exprosiveshot", "elight_exprosiveshot", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_exprosiveshot", 0.0F },
    // Sheik's Vanish burst (claim ult.sheik.fusin; sp_sheik_ground 796): a standing box 5 over her, no lua statuses (native)
    { ULT_WK_SHEIK_FUSIN, "sheik", ULT_SHEIK_ARTICLE_FUSIN, "sheik_fusin", "sheik_fusin", SM_ARTF_PIERCE, NULL, 0.0F },
    // Zelda's Din's Fire explosion (zelda_dein_s, made by the fire's tame; claim ult.zelda.dein-bang; sp_zelda_art 524): two script spheres at its place, life 60
    { ULT_WK_ZELDA_DEIN_S, "zelda", ULT_ZELDA_ARTICLE_DEIN_S, "zelda_dein_s", "zelda_dein_s", SM_ARTF_PIERCE, NULL, 0.0F },
};
