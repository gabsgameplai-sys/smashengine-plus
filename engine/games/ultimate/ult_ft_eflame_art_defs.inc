// ult_ft_eflame_art_defs.inc — the UltWeaponDef rows of wave 10 (task Pyra / Mythra's sword; research/ultimate/status_interpreter.md section 26b). Included by ult_article.c after the wave 9 tables.
static const UltWeaponDef kWeaponsEflame[] = {
    // Pyra's flying sword (claims ult.eflame.esword-*; sp_eflame_art): thrown by the side special, flies along its animation, spins where it ends, comes home to be caught
    { ULT_WK_EFLAME_ESWORD, "eflame", ULT_EFLAME_ARTICLE_ESWORD, "eflame_esword", "eflame_esword", SM_ARTF_PIERCE | SM_ARTF_SHIELDABLE, "param_esword", 0.0F },
    // Mythra's sword (claim ult.elight.esword-have): only held, its place the hand's; one with each Photon Edge clone
    { ULT_WK_ELIGHT_ESWORD, "elight", ULT_ELIGHT_ARTICLE_ESWORD, "elight_esword", "elight_esword", SM_ARTF_PIERCE, NULL, 0.0F },
};
