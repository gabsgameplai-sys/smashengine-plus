// ult_ft_gamewatch_art_defs.inc — the UltWeaponDef rows of wave 33f (research/ultimate/status_interpreter.md section 49f). Included by ult_article.c.
static const UltWeaponDef kWeaponsGamewatch[] = {
    // Mr. Game & Watch's Chef food (claims ult.gamewatch.food-*; sp_gamewatch_chef): the article id is the lua constant's (ult_article_generate), so the row carries -1
    { ULT_WK_GW_FOOD, "gamewatch", -1, "gamewatch_food", "gamewatch_food", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE, "param_food", 0.0F },
    // his entrance's article (WEAPON_KIND_GAMEWATCH_ENTRY 0x7f, trace id 1000): listed for the motion's 120 records, at the fighter's place; it makes the later articles' ids start at 1001
    { ULT_WK_GW_ENTRY, "gamewatch", -2, "gamewatch_entry", "gamewatch_entry", 0, NULL, 0.0F },
    // the forward air's bomb (claim ult.gamewatch.bomb; sp_gamewatch_pt_fair): the id is the lua constant's too
    { ULT_WK_GW_BOMB, "gamewatch", -1, "gamewatch_bomb", "gamewatch_bomb", SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE, "param_bomb", 0.0F },
    // Oil Panic's oil (claim ult.gamewatch.oil-article; sp_gamewatch_pt_oil3): no box of its own, the throw's boxes are the fighter's
    { ULT_WK_GW_OIL, "gamewatch", -1, "gamewatch_oil", "gamewatch_oil", 0, NULL, 0.0F },
};
