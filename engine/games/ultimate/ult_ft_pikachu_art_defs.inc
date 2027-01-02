// ult_ft_pikachu_art_defs.inc — the UltWeaponDef rows of wave 26d (research/ultimate/status_interpreter.md section 42d). Included by ult_article.c after the kWeaponsKirby table.
static const UltWeaponDef kWeaponsPikachu[] = {
    // Thunder (Pichu's are listed under the cosmetic ids 1001+, which the comparison leaves out: claim ult.pikachu.thunder-platforms) (claims ult.pikachu.thunder-open, ult.pikachu.thunder-articles; sp_pikachu_ground, sp_pikachu_thunder_*, sp_pichu_thunder_*): the cloud over the caster and the bolts it drops
    { ULT_WK_PIKACHU_CLOUD, "pikachu", ULT_THUNDER_ARTICLE_CLOUD, "pikachu_cloud", "pikachu_cloud", 0, NULL, 0.0F },
    { ULT_WK_PIKACHU_KAMINARI, "pikachu", ULT_THUNDER_ARTICLE_KAMINARI, "pikachu_kaminari", "pikachu_kaminari", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_kaminari", 0.0F },
    // Pichu's (XG-BOUNCE: sp_pichu_thunder_bf / _plat list them as k222 / k223 under the cosmetic ids, thu_make): the same cloud and bolts, Pichu's numbers
    { ULT_WK_PICHU_CLOUD, "pichu", ULT_THUNDER_ARTICLE_CLOUD, "pichu_cloud", "pichu_cloud", 0, NULL, 0.0F },
    { ULT_WK_PICHU_KAMINARI, "pichu", ULT_THUNDER_ARTICLE_KAMINARI, "pichu_kaminari", "pichu_kaminari", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_kaminari", 0.0F },
    // the Quick Attack's dummy (claim ult.pikachu.quick-dummy; sp_pikachu_ground 775, sp_pikachu_air 1001, sp_pikachu_up_hit 341): rides the caster for 14 records
    { ULT_WK_PIKACHU_UPDUMMY, "pikachu", ULT_PIKACHU_ARTICLE_UPDUMMY, "pikachu_specialupdummy", "pikachu_specialupdummy", 0, NULL, 0.0F },
    { ULT_WK_PICHU_UPDUMMY, "pichu", ULT_PIKACHU_ARTICLE_UPDUMMY, "pichu_specialupdummy", "pichu_specialupdummy", 0, NULL, 0.0F },
};
