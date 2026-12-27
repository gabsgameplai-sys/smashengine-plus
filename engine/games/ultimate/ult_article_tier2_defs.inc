// ult_article_tier2_defs.inc — the UltWeaponDef rows of wave 5 (research/ultimate/status_interpreter.md section 21a). Included by ult_article.c after the kWeapons table.
static const UltWeaponDef kWeaponsTier2[] = {
    // Terry's Power Wave (claims ult.dolly.wave-*; sp_dolly_art): Cloud's Blade Beam again, made 11 forward at param_wave speed_ground_<w|s> for lifetime_ground_<w|s> ticks (the tap is W)
    { ULT_WK_DOLLY_WAVE, "dolly", ULT_DOLLY_ARTICLE_WAVE, "dolly_wave", "dolly_wave", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_wave", 0.0F },
    // Sora's Fire (claims ult.trail.fire-*; sp_trail_art): a straight flight at param_fire speed for life ticks, bursting the update after its hit
    { ULT_WK_TRAIL_FIRE, "trail", ULT_TRAIL_ARTICLE_FIRE, "trail_fire", "trail_fire", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_fire", 0.0F },
    // Lucas's PK Freeze (claims ult.lucas.freeze-*; sp_lucas_art): Ness's PK Flash again (the same statuses, param_pkfreeze)
    { ULT_WK_LUCAS_PK_FREEZE, "lucas", ULT_LUCAS_ARTICLE_PK_FREEZE, "lucas_pkfreeze", "lucas_pk_freeze",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_pkfreeze", 0.0F },
    // Lucas's PK Fire (claims ult.lucas.fire-*; sp_lucas_art): a shot along the floor (the pillar a touch makes is not modelled)
    { ULT_WK_LUCAS_PK_FIRE, "lucas", ULT_LUCAS_ARTICLE_PK_FIRE, "lucas_pkfire", "lucas_pk_fire", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_pkfire", 0.0F },
    // Lucas's PK Thunder (claims ult.lucas.thunder-*; sp_lucas_art): a bolt the stick steers, a head hitbox and six trailing ones
    { ULT_WK_LUCAS_PK_THUNDER, "lucas", ULT_LUCAS_ARTICLE_PK_THUNDER, "lucas_pkthunder", "lucas_pk_thunder", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_pkthunder", 0.0F },
    // Ness's PK Fire and PK Thunder (claims ult.ness.fire-*, ult.ness.thunder-*; sp_ness_pkfire_*, sp_ness_thunder, sp_ness_pkthunder_*): Lucas's models with Ness's agents and made places
    { ULT_WK_NESS_PK_FIRE, "ness", ULT_NESS_ARTICLE_PK_FIRE, "ness_pkfire", "ness_pk_fire", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_pkfire", 0.0F },
    { ULT_WK_NESS_PK_THUNDER, "ness", ULT_NESS_ARTICLE_PK_THUNDER, "ness_pkthunder", "ness_pk_thunder", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_pkthunder", 0.0F },
    // Mario's F.L.U.D.D. (claims ult.mario.fludd-*; sp_mario_fludd_*): the pump (a prop: its ids count from 1000 in the trace) and the water drops it shoots (a flinchless push)
    { ULT_WK_MARIO_PUMP, "mario", ULT_MARIO_ARTICLE_PUMP, "mario_pump", "mario_pump", 0, "param_pump", 0.0F },
    { ULT_WK_MARIO_PUMP_WATER, "mario", ULT_MARIO_ARTICLE_PUMP_WATER, "mario_pumpwater", "mario_pump_water", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_pumpwater", 0.0F },
    // Yoshi's egg (claims ult.yoshi.egg-*; sp_yoshi_egg_*): carried, thrown, burst
    { ULT_WK_YOSHI_TAMAGO, "yoshi", ULT_YOSHI_ARTICLE_TAMAGO, "yoshi_tamago", "yoshi_tamago", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_tamago", 0.0F },
    { ULT_WK_YOSHI_STAR, "yoshi", ULT_YOSHI_ARTICLE_STAR, "yoshi_star", "yoshi_star", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_star", 0.0F },   // (the Yoshi Bomb's two stars)
    // Snake's Nikita missile (claims ult.snake.nikita-*; sp_snake_art): accelerating straight flight, bursting on what it touches
    { ULT_WK_SNAKE_NIKITA_MISSILE, "snake", ULT_SNAKE_ARTICLE_NIKITA_MISSILE, "snake_nikitamissile", "snake_nikita_missile", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_nikitamissile", 0.0F },
    // Pac-Man's trampoline (claims ult.pacman.trampoline-*; sp_pacman_art): a platform the helpless fall bounces off
    { ULT_WK_PACMAN_TRAMPOLINE, "pacman", ULT_PACMAN_ARTICLE_TRAMPOLINE, "pacman_trampoline", "pacman_trampoline", 0, "param_trampoline", 0.0F },
    // Piranha Plant's spike ball (claims ult.packun.ball-*; sp_packun_art, sp_packun_hold): rides the plant, rises while the button is held, falls into the plant's head
    { ULT_WK_PACKUN_SPIKEBALL, "packun", ULT_PACKUN_ARTICLE_SPIKEBALL, "packun_spikeball", "packun_spikeball", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_spikeball", 0.0F },
    // Piranha Plant's spike ball (claims ult.packun.ball-*; sp_packun_art, sp_packun_hold): rides the plant, rises while the button is held, falls into the plant's head
    { ULT_WK_PACKUN_SPIKEBALL, "packun", ULT_PACKUN_ARTICLE_SPIKEBALL, "packun_spikeball", "packun_spikeball", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_spikeball", 0.0F },
    // Lucas's entrance table: a model that stands at his place while the entrance plays
    { ULT_WK_LUCAS_DOSEITABLE, "lucas", ULT_LUCAS_ARTICLE_DOSEITABLE, "lucas_doseitable", "lucas_doseitable", 0, NULL, 0.0F },
};
