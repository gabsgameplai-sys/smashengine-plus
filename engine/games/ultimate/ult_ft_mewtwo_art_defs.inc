// ult_ft_mewtwo_art_defs.inc — the UltWeaponDef rows of wave 34g (research/ultimate/status_interpreter.md section 50g). Included by ult_article.c after the kWeaponsJack table.
static const UltWeaponDef kWeaponsMewtwo[] = {
    // Mewtwo's Disable ball (claim ult.mewtwo.disable-ball; sp_mewtwo_disable_hit): param_bindball life 7, speed 2.9; its box is the agent's game script (0x0a42778531), the attr collision_attr_bind_extra
    { ULT_WK_MEWTWO_BINDBALL, "mewtwo", ULT_MEWTWO_ARTICLE_BINDBALL, "mewtwo_bindball", "mewtwo_bindball", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_bindball", 0.0F },
};
