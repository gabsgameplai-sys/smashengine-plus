// ult_ft_ptrainer_art_defs.inc — the UltWeaponDef rows of wave 10 (recordings; research/ultimate/status_interpreter.md section 26d). Included by ult_article.c after the kWeaponsBreath table.
static const UltWeaponDef kWeaponsPtrainer[] = {
    // Ivysaur's Bullet Seed and Razor Leaf (claims ult.pfushigisou.seed-*, ult.pfushigisou.leaf-*; sp_pfushigisou_art)
    { ULT_WK_PFUSH_SEED, "pfushigisou", ULT_PFUSH_ARTICLE_SEED, "pfushigisou_seed", "pfushigisou_seed", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_seed", 0.0F },
    { ULT_WK_PFUSH_LEAF, "pfushigisou", ULT_PFUSH_ARTICLE_LEAF, "pfushigisou_leafcutter", "pfushigisou_leafcutter", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_leafcutter", 0.0F },
    // Squirtle's Water Gun (claim ult.pzenigame.water-gun; sp_pzenigame_water): a flinchless water drop that pops on what it hits
    { ULT_WK_PZ_WATER, "pzenigame", ULT_PZ_ARTICLE_WATER, "pzenigame_water", "pzenigame_water", SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_water", 0.0F },
    // Hero's Snooze (claim ult.brave.sleep; sp_brave_art)
    { ULT_WK_BRAVE_SLEEP, "brave", ULT_BRAVE_ARTICLE_SLEEP, "brave_sleep", "brave_sleep", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_sleep", 0.0F },
};
