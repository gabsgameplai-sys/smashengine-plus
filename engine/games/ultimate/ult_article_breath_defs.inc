// ult_article_breath_defs.inc — the UltWeaponDef rows of wave 9 (research/ultimate/status_interpreter.md section 25a). Included by ult_article.c after the kWeaponsTier4 table.
static const UltWeaponDef kWeaponsBreath[] = {
    // the breaths of Bowser, Giga Bowser and Charizard (claims ult.breath.*; sp_koopa_art, sp_koopag_art, sp_plizardon_art)
    { ULT_WK_KOOPA_BREATH, "koopa", ULT_BF_ARTICLE_BREATH, "koopa_breath", "koopa_breath", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_breath", 0.0F },
    { ULT_WK_KOOPAG_BREATH, "koopag", ULT_BF_ARTICLE_BREATH, "koopag_breath", "koopag_breath", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_breath", 0.0F },
    { ULT_WK_PLIZARDON_BREATH, "plizardon", ULT_BF_ARTICLE_BREATH, "plizardon_breath", "plizardon_breath", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_breath", 0.0F },
};
