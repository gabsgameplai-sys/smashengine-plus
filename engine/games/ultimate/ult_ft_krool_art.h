// ult_ft_krool_art.h — K. Rool's Crownerang (WEAPON_KIND_KROOL_CROWN 0x1A1, article FIGHTER_KROOL_GENERATE_ARTICLE_CROWN 3; claims ult.krool.crown*).
#pragma once
enum { ULT_WK_KROOL_CROWN = 0x1A1, ULT_KROOL_ARTICLE_CROWN = 4, ULT_WS_CROWN_THROWN = 0, ULT_WS_CROWN_RETURN = 1 };
// The crown that fell (ITEM_KIND_KROOLCROWN 0x95 with the 0x10000 bit: the probe's kinds share one list, claim ult.article.kind-collision; FIGHTER_KROOL_GENERATE_ARTICLE_ITEM_CROWN 6)
// and its item statuses (ITEM_STATUS_KIND_*, ITEM_KROOLCROWN_STATUS_KIND_WAIT_RESPAWN; claims ult.krool.crown-item*)
enum { ULT_WK_KROOL_ITEMCROWN = 0x10095, ULT_KROOL_ARTICLE_ITEMCROWN = 6, ULT_IS_CROWN_HAVE = 2, ULT_IS_CROWN_FALL = 3, ULT_IS_CROWN_LANDING = 4, ULT_IS_CROWN_THROW = 5,
       ULT_IS_CROWN_LOST = 6, ULT_IS_CROWN_RESPAWN = 0x41 };
