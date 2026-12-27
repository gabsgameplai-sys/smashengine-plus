// ult_ft_koopajr_art_mechakoopa.h — Bowser Jr.'s Mechakoopa (down special; R7-U-MECHAKOOPA, wave PT1219 round 7). The code is ult_ft_koopajr_art_mechakoopa.inc, included by ult_article.c.
#pragma once
// ITEM_KIND_MECHAKOOPA 0x92 with the 0x10000 bit the sim gives items (the probe's kinds share one list, claim ult.article.kind-collision); the article id is the
// fighter's FIGHTER_KOOPAJR_GENERATE_ARTICLE_MECHAKOOPA (8). Its statuses are ITEM_MECHAKOOPA_STATUS_KIND_* (lua_const) and the common ITEM_STATUS_KIND_HAVE /
// THROW / BORN the traces list.
enum {
    ULT_WK_KOOPAJR_MECHAKOOPA = 0x10092, ULT_KOOPAJR_ARTICLE_MECHAKOOPA = 8,
    ULT_MK_HAVE = 2, ULT_MK_THROW = 5, ULT_MK_BORN = 7,
    ULT_MK_INJECTION = 0x41, ULT_MK_BOUND = 0x42, ULT_MK_GETUP = 0x43, ULT_MK_MOVE = 0x44, ULT_MK_TURN = 0x45, ULT_MK_STOP = 0x46, ULT_MK_HOP = 0x47,
    ULT_MK_HOP_TO_LOST = 0x48, ULT_MK_DEAD = 0x49,
};
