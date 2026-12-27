// ult_ft_popo_art_defs.inc — the UltWeaponDef rows of wave 11b (the Ice Climbers' articles; research/ultimate/status_interpreter.md section 27b). Included by ult_article.c after the kWeaponsWario tables.
// WEAPON_KIND_POPO_ICESHOT 0x17C / _BLIZZARD 0x17A; FIGHTER_POPO_GENERATE_ARTICLE_ICESHOT 0 / _BLIZZARD 1; WEAPON_POPO_ICESHOT_STATUS_KIND_START_FALL 0 / MOVE 1 / REMOVE 2
enum { ULT_WK_POPO_CONDOR = 0x179, ULT_POPO_ARTICLE_CONDOR = 2, ULT_WK_POPO_BLIZZARD = 0x17A, ULT_POPO_ARTICLE_BLIZZARD = 1, ULT_WK_POPO_ICESHOT = 0x17C, ULT_POPO_ARTICLE_ICESHOT = 0, ULT_WS_ICE_FALL = 0, ULT_WS_ICE_MOVE = 1, ULT_WS_ICE_REMOVE = 2 };
// Nana's twin rows name her own agents (nana_iceshot): her ACMD is a copy in lua2cpp_nana.
static const UltWeaponDef kWeaponsPopo[] = {
    // the entrance's condor (claim ult.popo.condor-entry): a model-only article, listed for the 120 frames of the entrance's motion
    { ULT_WK_POPO_CONDOR, "popo", ULT_POPO_ARTICLE_CONDOR, "popo_condor", "popo_condor", 0, NULL, 0.0F },
    { ULT_WK_POPO_ICESHOT, "popo", ULT_POPO_ARTICLE_ICESHOT, "popo_iceshot", "popo_iceshot", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_iceshot", 0.0F },
    { ULT_WK_POPO_ICESHOT, "nana", ULT_POPO_ARTICLE_ICESHOT, "nana_iceshot", "popo_iceshot", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_iceshot", 0.0F },
    // the Blizzard (down special): eighteen small boxes thrown in a fan, each lasting 9 ticks (claims ult.popo.blizzard-*)
    { ULT_WK_POPO_BLIZZARD, "popo", ULT_POPO_ARTICLE_BLIZZARD, "popo_blizzard", "popo_blizzard", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_blizzard", 0.0F },
    { ULT_WK_POPO_BLIZZARD, "nana", ULT_POPO_ARTICLE_BLIZZARD, "nana_blizzard", "popo_blizzard", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_blizzard", 0.0F },
};
