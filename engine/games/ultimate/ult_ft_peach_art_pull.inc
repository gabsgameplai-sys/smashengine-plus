// ult_ft_peach_art_pull.inc — the pull of Peach's / Daisy's down special (included by ult_ft_peach_art.inc after the Vegetable).
//
// Peach.special_lw_check_num_of_item (SPECIAL_LW init): a pull with nothing in the hand and fewer than special_lw_daikon_limit of hers out puts a Vegetable in it (the status's first record);
// IS_DAIKON_GENERATABLE (0x11000009) is the game script's gate for the item's generation
void ult_veg_pull(World *w, Entity *owner)
{
    UltExt *x = ult_ext(owner);
    s32 out = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && p31_veg(o->art.kind) && !ult_cart(o)->ended && world_entity(w, o->art.spawner) == owner) out++;
    }
    bool ok = !x->holds_item && out < (s32)ult_vl(w, owner, "param_special_lw", "special_lw_daikon_limit");
    ult_wk_set_int(x, 0x11000009u, ok ? 1 : 0);
}
