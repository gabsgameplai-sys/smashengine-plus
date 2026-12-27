// ult_ft_jack_art_fire_defs.inc — the UltWeaponDef rows of wave 20d (research/ultimate/status_interpreter.md section 36d). Included by ult_article.c after the kWeaponsSzerosuit table.
static const UltWeaponDef kWeaponsJackFire[] = {
    // Joker's fire (claims ult.jack.fire-*; sp_jack_hook_hit): flies at param_fire speed along its angle for life frames, bursts (hit_life frames) on what it touches
    { ULT_WK_JACK_FIRE, "jack", ULT_JACK_ARTICLE_FIRE, "jack_fire", "jack_fire",
      SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, "param_fire", 0.0F },
    // Isabelle's Lloid Rocket and balloons (claim ult.shizue.villager-models): Villager's models (ult_article_tier1.inc) with her own kinds and parameter lists
    { ULT_WK_SHIZUE_CLAYROCKET, "shizue", ULT_SHIZUE_ARTICLE_CLAYROCKET, "shizue_clayrocket", "shizue_clayrocket", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE, "param_clayrocket", 0.0F },
    { ULT_WK_SHIZUE_FISHINGROD, "shizue", ULT_SHIZUE_ARTICLE_FISHINGROD, "shizue_fishingrod", "shizue_fishingrod", 0, "param_fishingrod", 0.0F },   // (wave 36a: the rod in her hand, ult_ft_shizue_art_rod.inc)
    { ULT_WK_SHIZUE_SWING, "shizue", ULT_SHIZUE_ARTICLE_SWING, "shizue_swing", "shizue_swing", 0, NULL, 0.0F },   // (wave 36a)
    { ULT_WK_SHIZUE_BALLOON, "shizue", ULT_SHIZUE_ARTICLE_BALLOON, "shizue_balloon", "shizue_balloon", 0, NULL, 0.0F },
};
