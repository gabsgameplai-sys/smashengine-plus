// ult_ft_tantan_art_defs.inc — the UltWeaponDef rows of wave 34b (research/ultimate/status_interpreter.md section 50b): Min Min's arm articles. Included by ult_article.c after the kWeaponsGamewatch table.
static const UltWeaponDef kWeaponsTantan[] = {
    // the arms' ropes (the shared agent "tantan_spiral", vl.prc param_spiral: one row per arm)
    { ULT_WK_TANTAN_SPIRALLEFT, "tantan", ULT_TANTAN_ARTICLE_SPIRALLEFT, "tantan_spiral", "tantan_spiralleft", SM_ARTF_PIERCE, "param_spiral", 0.0F },
    { ULT_WK_TANTAN_SPIRALRIGHT, "tantan", ULT_TANTAN_ARTICLE_SPIRALRIGHT, "tantan_spiral", "tantan_spiralright", SM_ARTF_PIERCE, "param_spiral", 0.0F },
    // the fists: the hit is theirs
    { ULT_WK_TANTAN_PUNCH1, "tantan", ULT_TANTAN_ARTICLE_PUNCH1, "tantan_punch1", "tantan_punch1", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_punch", 0.0F },
    { ULT_WK_TANTAN_PUNCH2, "tantan", ULT_TANTAN_ARTICLE_PUNCH1 + 1, "tantan_punch2", "tantan_punch2", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_punch", 0.0F },
    { ULT_WK_TANTAN_PUNCH3, "tantan", ULT_TANTAN_ARTICLE_PUNCH1 + 2, "tantan_punch3", "tantan_punch3", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_punch", 0.0F },
    { ULT_WK_TANTAN_RING, "tantan", ULT_TANTAN_ARTICLE_RING, "tantan_ring", "tantan_ring", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_ring", 0.0F },
};
