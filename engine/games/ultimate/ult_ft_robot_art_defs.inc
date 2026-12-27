// ult_ft_robot_art_defs.inc — the UltWeaponDef rows of wave 35d (research/ultimate/status_interpreter.md section 51d). Included by ult_article.c.
static const UltWeaponDef kWeaponsRobot[] = {
    // R.O.B.'s Gyro (down special; claims ult.robot.gyro-*; sp_robot_gyro2 / _gyro3) and its holder: both are made by the start status's game script (generate_article 0 and 1)
    { ULT_WK_ROBOT_GYRO, "robot", ULT_ROBOT_ARTICLE_GYRO, "robot_gyro", "robot_gyro", 0, NULL, 0.0F },
    { ULT_WK_ROBOT_GYROHOLDER, "robot", ULT_ROBOT_ARTICLE_GYROHOLDER, "robot_gyroholder", "robot_gyroholder", 0, NULL, 0.0F },
};
