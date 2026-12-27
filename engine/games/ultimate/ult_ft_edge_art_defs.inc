// ult_ft_edge_art_defs.inc — the UltWeaponDef rows of wave 35b (research/ultimate/status_interpreter.md section 51b). Included by ult_article.c after the kWeaponsMewtwo table.
static const UltWeaponDef kWeaponsEdge[] = {
    // Sephiroth's Flare 2 dummy (claim ult.edge.flaredummy): no box, no hurtbox; follows the victim of a Flare
    { ULT_WK_EDGE_FLAREDUMMY, "edge", 0x7B35, "edge_flaredummy", "edge_flaredummy", 0, "param_flaredummy", 0.0F },
    // the ball that circles it (claim ult.edge.flare2): its boxes are the agent's game scripts (fly 7.0, try 6.5, exp 6.5 size 3.5)
    { ULT_WK_EDGE_FLARE2, "edge", 0x7B36, "edge_flare2", "edge_flare2", SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_flare2", 0.0F },
};
