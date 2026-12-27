// ult_ft_wiifit_art_defs.inc — the UltWeaponDef rows of wave 9 (task b; research/ultimate/status_interpreter.md section 25b). Included by ult_article.c after the kWeapons tables.
static const UltWeaponDef kWeaponsWiifit[] = {
    // Wii Fit's Header ball (claims ult.wiifit.ball-*; sp_wiifit_art): an item of native code, flown by param_wiifitball and the trace's numbers
    { ULT_WK_WIIFIT_BALL, "wiifit", ULT_WIIFIT_ARTICLE_BALL, "wiifit_ball", "wiifit_ball", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_wiifitball", 0.0F },
    // Wii Fit's Sun Salutation ball (claims ult.wiifit.sun-*; sp_wiifit_art): held while the charge builds, grows, vanishes at the release
    { ULT_WK_WIIFIT_SUN, "wiifit", ULT_WIIFIT_ARTICLE_SUN, "wiifit_sunbullet", "wiifit_sunbullet", SM_ARTF_PROJECTILE, "param_sunbullet", 0.0F },
};
