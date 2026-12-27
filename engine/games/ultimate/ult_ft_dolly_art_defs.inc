// ult_ft_dolly_art_defs.inc — the UltWeaponDef rows of wave 48a (research/ultimate/status_interpreter.md section 64a). Included by ult_article.c after the kWeaponsDemon table.
static const UltWeaponDef kWeaponsDolly[] = {
    // Terry's Power Geyser (claim ult.dolly.burst; sp_dolly_w47f_geyser): a pillar made in front of him whose boxes are the agent's game script (motion super_special)
    { ULT_WK_DOLLY_BURST, "dolly", 1, "dolly_burst", "dolly_burst", SM_ARTF_SHIELDABLE, "param_burst", 0.0F },
    // Buster Wolf's flame (claim ult.dolly.fire): follows the punch along the floor
    { ULT_WK_DOLLY_FIRE, "dolly", 3, "dolly_fire", "dolly_fire", SM_ARTF_SHIELDABLE, "param_fire", 0.0F },
};
