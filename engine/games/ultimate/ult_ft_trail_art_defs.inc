// ult_ft_trail_art_defs.inc — the UltWeaponDef rows of wave 35a (research/ultimate/status_interpreter.md section 51a). Included by ult_article.c after the kWeaponsReflet table.
// The cloud's and the ice's article ids are the lua constants' (looked up in ult_article_generate), the bolt's is private (the cloud makes it): the rows carry -1 / ULT_TRAIL_ARTICLE_BOLT.
static const UltWeaponDef kWeaponsTrail[] = {
    // Sora's Thunder (claims ult.trail.thunder-*; sp_trail_magic3): the cloud (no hitbox) and its bolt
    { ULT_WK_TRAIL_CLOUD, "trail", -1, "trail_cloud", "trail_cloud", 0, "param_thunder", 0.0F },
    { ULT_WK_TRAIL_THUNDER, "trail", ULT_TRAIL_ARTICLE_BOLT, "trail_thunder", "trail_thunder", SM_ARTF_PIERCE, "param_thunder", 0.0F },
    // Sora's Blizzard (claims ult.trail.ice-*; sp_trail_magic3, sp_trail_blizz_hit): eight shards
    { ULT_WK_TRAIL_ICE, "trail", -1, "trail_ice", "trail_ice", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_ice", 0.0F },
};
