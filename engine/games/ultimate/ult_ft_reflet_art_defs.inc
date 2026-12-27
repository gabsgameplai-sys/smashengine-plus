// ult_ft_reflet_art_defs.inc — the UltWeaponDef rows of wave 32g (research/ultimate/status_interpreter.md section 48g). Included by ult_article.c after the kWeaponsKoopajr table.
// The article ids are the lua constants' (FIGHTER_REFLET_GENERATE_ARTICLE_GIGAFIRE / _ELWIND, looked up in ult_article_generate), so the rows carry -1.
static const UltWeaponDef kWeaponsReflet[] = {
    // Robin's Arcfire (claims ult.reflet.gigafire-*; sp_reflet_fire_hit): a flight down at param_gigafire shoot_angle, the pillar a hit makes
    { ULT_WK_REFLET_GIGAFIRE, "reflet", -1, "reflet_gigafire", "reflet_gigafire", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_gigafire", 0.0F },
    // Robin's Elwind (claims ult.reflet.elwind-*; sp_reflet_wind_hit): the whirlwind under the up special, the one it leaves at the jump's end
    { ULT_WK_REFLET_ELWIND, "reflet", -1, "reflet_elwind", "reflet_elwind", SM_ARTF_PIERCE, "param_elwind", 0.0F },
};
