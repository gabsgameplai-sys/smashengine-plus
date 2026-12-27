// ult_ft_rosetta_art_defs.inc — the UltWeaponDef rows of wave 32c (research/ultimate/status_interpreter.md section 48c). Included by ult_article.c after the kWeaponsKoopajr table.
static const UltWeaponDef kWeaponsRosetta[] = {
    // Star Bits (claim ult.rosetta.starbits; sp_rosetta_starbit_hit, sp_rosetta_starbit_air, sp_rosetta_ground): param_starpiece life 15, speed 5, decel 0.25; the box is the agent's game script
    { ULT_WK_ROSETTA_STARPIECE, "rosetta", ULT_ROSETTA_ARTICLE_STARPIECE, "rosetta_starpiece", "rosetta_starpiece", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_starpiece", 0.0F },
    // Gravitational Pull's pointer (claim ult.rosetta.pointer; sp_rosetta_grav_hit, sp_rosetta_grav_air): a model-only article that rides the fighter through SPECIAL_LW
    { ULT_WK_ROSETTA_RING, "rosetta", ULT_ROSETTA_ARTICLE_RING, "rosetta_pointer", "rosetta_pointer", 0, NULL, 0.0F },
    // Villager's slingshot pellet (claim ult.murabito.slingshot-bullet; sp_murabito_smash 796 .. 809): param_bullet life 14, speed 4.8, angle 0.1, gravity 0.1, limit_gravity 1; the box is the agent's game_shootf / game_shootb
    { ULT_WK_MURABITO_BULLET, "murabito", ULT_MURABITO_ARTICLE_BULLET, "murabito_bullet", "murabito_bullet", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_bullet", 0.0F },
    // Pyra's Blazing End landing pillar (claim ult.eflame.firepillar; sp_eflame_uphit, sp_eflame_airs): its boxes are the agent's game script (0x0ec9002ad7)
    { ULT_WK_EFLAME_FIREPILLAR, "eflame", ULT_EFLAME_ARTICLE_FIREPILLAR, "eflame_firepillar", "eflame_firepillar", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, NULL, 0.0F },
};
