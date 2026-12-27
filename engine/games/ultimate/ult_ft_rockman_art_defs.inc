// ult_ft_rockman_art_defs.inc — the UltWeaponDef rows of wave 15c (research/ultimate/status_interpreter.md section 31c). Included by ult_article.c after the kWeaponsExplosion table.
static const UltWeaponDef kWeaponsRockman[] = {
    // Mega Man's Rush Coil (claims ult.rockman.rush-coil, ult.spring.area; sp_rockman_art 761)
    { ULT_WK_ROCKMAN_RUSHCOIL, "rockman", ULT_ROCKMAN_ARTICLE_RUSHCOIL, "rockman_rushcoil", "rockman_rushcoil", 0, "param_rushcoil", 0.0F },
    // Mega Man's Crash Bomber (claims ult.rockman.crashbomb-*; sp_rockman_art 499): flies, sticks to the fighter it touches, explodes
    { ULT_WK_ROCKMAN_CRASHBOMB, "rockman", ULT_ROCKMAN_ARTICLE_CRASHBOMB, "rockman_crashbomb", "rockman_crashbomb", SM_ARTF_PIERCE, "param_crashbomb", 0.0F },
    // Mega Man's Leaf Shield (claims ult.rockman.leafshield-*; sp_rockman_art 629): four orbiting leaves, then flown off
    { ULT_WK_ROCKMAN_LEAFSHIELD, "rockman", ULT_ROCKMAN_ARTICLE_LEAFSHIELD, "rockman_leafshield", "rockman_leafshield", SM_ARTF_PIERCE, "param_leafshield", 0.0F },
    // Sheik's Burst Grenade (claims ult.sheik.burstgrenade*; sp_sheik_art 481): an item, held in the hand, thrown, hops, bursts
    { ULT_WK_SHEIK_BURSTGRENADE, "sheik", ULT_SHEIK_ARTICLE_BURSTGRENADE, "sheik_explosionbomb", "explosionbomb", SM_ARTF_PIERCE, "param_explosionbomb", 0.0F },
    // Zelda's Phantom (claims ult.zelda.phantom-*; sp_zelda_art 621): built behind her, attacks across the stage, gone
    { ULT_WK_ZELDA_PHANTOM, "zelda", ULT_ZELDA_ARTICLE_PHANTOM, "zelda_phantom", "zelda_phantom", SM_ARTF_PIERCE, "param_phantom", 0.0F },
};
