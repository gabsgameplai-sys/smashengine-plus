// ult_ft_koopajr_art_defs.inc — the UltWeaponDef rows of wave 31b (research/ultimate/status_interpreter.md section 47b). Included by ult_article.c after the kWeaponsPikachu table.
static const UltWeaponDef kWeaponsKoopajr[] = {
    // Bowser Jr.'s Abandon Ship leaves the clown car (claims ult.koopajr.remainclown, ult.koopajr.remainclown-model; sp_koopajr_uphit2): it falls, bounces off the floor, bursts after burst_frame records
    { ULT_WK_KOOPAJR_REMAINCLOWN, "koopajr", ULT_KOOPAJR_ARTICLE_REMAINCLOWN, "koopajr_remainclown", "koopajr_remainclown", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_remainclown", 0.0F },
    // the Clown Kart Dash's kart (claim ult.koopajr.kart; sp_koopajr_hit2 / _art2 / _away2): a model-only article riding the fighter
    { ULT_WK_KOOPAJR_KART, "koopajr", ULT_KOOPAJR_ARTICLE_KART, "koopajr_kart", "koopajr_kart", 0, NULL, 0.0F },
};
