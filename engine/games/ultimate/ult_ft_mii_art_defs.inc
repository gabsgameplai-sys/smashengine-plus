// ult_ft_mii_art_defs.inc — the UltWeaponDef rows of the Mii fighters' weapons (R6-U-MIIARTS; ult_ft_mii_art.inc). Included by ult_article.c.
// Their params are the Miis' vl.prc groups (param_rapidshot_bullet ...); their boxes are each agent's game scripts. No Mii recording exists (claim ult.mii.loadout), so
// every rule of the family is read from the lua (tools/ultimate_lift.py status lua2cpp_mii*.nro), the params and the scripts: claims ult.mii.weapon-*.
static const UltWeaponDef kWeaponsMii[] = {
    // the Gunner's Laser Blaze and her throws' shots, and the forward air's shot (FLY / STAY: is_penetration 0, a hit, a shield or the stage ends them)
    { ULT_WK_MIIGUNNER_RAPIDSHOT_BULLET, "miigunner", ULT_MIIG_ARTICLE_RAPIDSHOT_BULLET, "miigunner_rapidshot_bullet", "miigunner_rapidshot_bullet",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_rapidshot_bullet", 0.0F },
    { ULT_WK_MIIGUNNER_ATTACKAIRF_BULLET, "miigunner", ULT_MIIG_ARTICLE_ATTACKAIRF_BULLET, "miigunner_attackairf_bullet", "miigunner_attackairf_bullet",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_attackairf_bullet", 0.0F },
    // Grenade Launch (FLY bounces bound_max times, then EXPLODE; its FLY box only finds a target), Bomb Drop (FLY rolls, BURST_ATTACK), Lunar Launch's shot down (SHOOT)
    { ULT_WK_MIIGUNNER_GRENADELAUNCHER, "miigunner", ULT_MIIG_ARTICLE_GRENADELAUNCHER, "miigunner_grenadelauncher", "miigunner_grenadelauncher",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_grenadelauncher", 0.0F },
    // Flame Pillar (SHOOT down along the special's angle; any stage touch stands it as PILLAR, game_pillar's boxes over pillar_life frames)
    { ULT_WK_MIIGUNNER_FLAMEPILLAR, "miigunner", ULT_MIIG_ARTICLE_FLAMEPILLAR, "miigunner_flamepillar", "miigunner_flamepillar",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_flamepillar", 0.0F },
    { ULT_WK_MIIGUNNER_GROUNDBOMB, "miigunner", ULT_MIIG_ARTICLE_GROUNDBOMB, "miigunner_groundbomb", "miigunner_groundbomb",
      SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_groundbomb", 0.0F },
    { ULT_WK_MIIGUNNER_BOTTOMSHOOT, "miigunner", ULT_MIIG_ARTICLE_BOTTOMSHOOT, "miigunner_bottomshoot", "miigunner_bottomshoot",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_bottomshoot", 0.0F },
    // Stealth Burst (R7-U-MIIARTS2): the bomb (MOVE: no box of its own, it flies on while B is held; TAME: it stops, then makes the blast) and the blast (S_BANG: game_move's 8.2,
    // times 1 .. attack_mul_max by how far the bomb grew). The super missile of Gunner Missile (STRAIGHT: its 14.5 box; S_BURST: nothing). The homing one is in Samus's family (kWeapons)
    { ULT_WK_MIIGUNNER_STEALTHBOMB, "miigunner", ULT_MIIG_ARTICLE_STEALTHBOMB, "miigunner_stealthbomb", "miigunner_stealthbomb", SM_ARTF_PROJECTILE | SM_ARTF_PIERCE, "param_stealthbomb", 0.0F },
    { ULT_WK_MIIGUNNER_STEALTHBOMB_S, "miigunner", ULT_MIIG_ARTICLE_STEALTHBOMB_S, "miigunner_stealthbomb_s", "miigunner_stealthbomb_s", SM_ARTF_PROJECTILE | SM_ARTF_PIERCE, "param_stealthbomb_s", 0.0F },
    { ULT_WK_MIIGUNNER_SUPERMISSILE, "miigunner", ULT_MIIG_ARTICLE_SUPERMISSILE, "miigunner_supermissile", "miigunner_supermissile",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_supermissile", 0.0F },
    // the Swordfighter's Gale Strike (is_penetration 1: it flies on through its hits) and Shuriken of Light (held in the hand until the script's shoot)
    { ULT_WK_MIISWORDSMAN_TORNADOSHOT, "miiswordsman", ULT_MIIS_ARTICLE_TORNADOSHOT, "miiswordsman_tornadoshot", "miiswordsman_tornadoshot",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_tornadoshot", 0.0F },
    { ULT_WK_MIISWORDSMAN_LIGHTSHURIKEN, "miiswordsman", ULT_MIIS_ARTICLE_LIGHTSHURIKEN, "miiswordsman_lightshuriken", "miiswordsman_lightshuriken",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_lightshuriken", 0.0F },
    // the Brawler's Shot Put (held until the script's shoot_exist; it falls and bounces)
    { ULT_WK_MIIFIGHTER_IRONBALL, "miifighter", ULT_MIIF_ARTICLE_IRONBALL, "miifighter_ironball", "miifighter_ironball",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_ironball", 0.0F },
};
// Gunner Missile's homing missile is Samus's homing Missile's family (ult_article.c hmissile_kind: the same h_* params, steered by the same rule; claim ult.mii.weapon-missile)
static const UltWeaponDef kWeaponsMiiH[] = {
    { ULT_WK_MIIGUNNER_MIIMISSILE, "miigunner", ULT_MIIG_ARTICLE_MIIMISSILE, "miigunner_miimissile", "miigunner_miimissile",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_miimissile", 0.0F },
};
// Charge Blast is Samus's charge shot's family (ult_article.c cshot_kind): held while the charge builds, shot at the charge's speed with its box lerped by the charge
static const UltWeaponDef kWeaponsMiiC[] = {
    { ULT_WK_MIIGUNNER_GUNNERCHARGE, "miigunner", ULT_MIIG_ARTICLE_GUNNERCHARGE, "miigunner_gunnercharge", "miigunner_gunnercharge",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_gunnercharge", 0.0F },
};
