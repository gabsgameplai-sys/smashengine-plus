// ult_article_tier3_defs.inc — the UltWeaponDef rows of wave 6 (task a; research/ultimate/status_interpreter.md section 22a). Included by ult_article.c after the kWeapons table.
static const UltWeaponDef kWeaponsTier3[] = {
    // K. Rool's cannonball (claims ult.krool.ironball-*; sp_krool_art / _away): a straight flight braking by start_brake_x, a hop and bounds after a hit
    { ULT_WK_KROOL_IRONBALL, "krool", ULT_KROOL_ARTICLE_IRONBALL, "krool_ironball", "krool_ironball", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_ironball", 0.0F },
    // Koopa Jr.'s Clown Cannon ball (claims ult.koopajr.cannonball-*; sp_koopajr_art / _away): a straight flight, gravity and a brake from the 61st update, a hop after a hit or a floor, gone at the second floor
    { ULT_WK_KOOPAJR_CANNONBALL, "koopajr", ULT_KOOPAJR_ARTICLE_CANNONBALL, "koopajr_cannonball", "koopajr_cannonball", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_cannonball", 18.0F },
    // R.O.B.'s Robo Beam (claims ult.robot.beam-*; sp_robot_art): a piercing flight at param_beam speed for life ticks
    { ULT_WK_ROBOT_BEAM, "robot", ULT_ROBOT_ARTICLE_BEAM, "robot_beam", "robot_beam", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_beam", 0.0F },
    // Simon's and Richter's axe and cross (claims ult.simon.axe-*, ult.simon.cross-*; sp_richter_art / _away, sp_simon_art): thrown from the hand by the script's ArticleModule::shoot
    { ULT_WK_SIMON_AXE, "simon", ULT_SX_ARTICLE_AXE, "simon_axe", "simon_axe", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_axe", 0.0F },
    { ULT_WK_RICHTER_AXE, "richter", ULT_SX_ARTICLE_AXE, "richter_axe", "richter_axe", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_axe", 0.0F },
    { ULT_WK_SIMON_CROSS, "simon", ULT_SX_ARTICLE_CROSS, "simon_cross", "simon_cross", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_cross", 0.0F },
    { ULT_WK_RICHTER_CROSS, "richter", ULT_SX_ARTICLE_CROSS, "richter_cross", "richter_cross", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_cross", 0.0F },
};
