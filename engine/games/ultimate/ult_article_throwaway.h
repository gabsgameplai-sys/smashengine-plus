// ult_article_throwaway.h — the items a fighter leaves behind (wave PT1219 round 4, R4-U-ITEMS): Robin's spent tome and Levin Sword thrown away, Villager's Timber wood.
#pragma once
// ITEM_KIND_BOOK 0x83, ITEM_KIND_THUNDERSWORD 0x84, ITEM_KIND_WOOD 0x93, each with the 0x10000 bit the sim gives items (the probe's kinds share one list, claim
// ult.article.kind-collision); the article ids are the sim's own (the game makes them from C++, not through a GENERATE_ARTICLE id). The statuses are the common
// ITEM_STATUS_KIND_* the traces list: HAVE 2, FALL 3, LANDING 4, THROW 5, LOST 6.
enum {
    ULT_WK_REFLET_BOOKITEM = 0x10083, ULT_WK_REFLET_SWORDITEM = 0x10084, ULT_WK_MURABITO_WOOD = 0x10093,
    ULT_REFLET_ARTICLE_BOOKITEM = 100, ULT_REFLET_ARTICLE_SWORDITEM = 101, ULT_MURABITO_ARTICLE_WOOD = 100,
    ULT_SI_HAVE = 2, ULT_SI_FALL = 3, ULT_SI_LANDING = 4, ULT_SI_THROW = 5, ULT_SI_LOST = 6,
};

// The draw side (app/models.c): each item's model is the item's own, item/<name>/model/body (not the fighter's held book or Levin Sword), and the
// thrown sword's turn (degrees from upright, the top toward the back of its facing: ult_article_throwaway.inc SI_ANG, the turn its box takes).
static inline const char *ult_r4_item_model(s32 kind)
{
    return kind == ULT_WK_REFLET_SWORDITEM ? "item:thundersword" : kind == ULT_WK_REFLET_BOOKITEM ? "item:book" : kind == ULT_WK_MURABITO_WOOD ? "item:wood" : NULL;
}
// The spent tome's FIGHTER_REFLET_MAGIC_KIND (THUNDER 0, EL_THUNDER 1, GIGA_THUNDER 2, TRON 3, GIGA_FIRE 4, EL_WIND 5, RIZAIA 6): the book article's pkw slot. Its cover is
// a cell of def_refletbook_001_col (2 columns, 4 rows): the model's own material animation (item/book/model/body model.nuanmb, CustomVector6 of def_reflet_002, the
// colour map's uv offset) holds one frame a kind, frame k at cell k + 1 counted down the columns: (0.5 * ((k + 1) / 4), 0.25 * ((k + 1) % 4)).
enum { ULT_R4_BOOK_MAGIC_SLOT = 5 };
static inline void ult_r4_book_cover(s32 magic, f32 *u, f32 *v)
{
    const s32 c = (magic >= 0 && magic <= 6 ? magic : 0) + 1;
    *u = 0.5F * (f32)(c / 4), *v = 0.25F * (f32)(c % 4);
}
