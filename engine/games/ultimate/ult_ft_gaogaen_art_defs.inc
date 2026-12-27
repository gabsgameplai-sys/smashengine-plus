// ult_ft_gaogaen_art_defs.inc — the UltWeaponDef row of wave 36b (research/ultimate/status_interpreter.md section 52b). Included by ult_article.c after the kWeaponsRobot table.
static const UltWeaponDef kWeaponsGaogaen[] = {
    // Incineroar's Alolan Whip rope (claims ult.gaogaen.rope-*; sp_gaogaen_whip_rope): made by FighterSpecializer_Gaogaen::generate_rope in SPECIAL_S_THROW's first tick, it has no box; its article id is the lua constant's
    // (ult_article_generate looks it up), so the row's id never matches by number
    { ULT_WK_GAOGAEN_ROPE, "gaogaen", -1, "gaogaen_rope", "gaogaen_rope", 0, NULL, 0.0F },
};
