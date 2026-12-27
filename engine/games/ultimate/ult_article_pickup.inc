// ult_article_pickup.inc — fighters picking items up (PB-U-ITEMS; claims ult.item.pickup-*). Included by ult_article.c.
//
// ref: lua2cpp_common sub_transition_group_check_ground_attack: the attack button with no tilt, TT_CONT_ITEM_PICKUP_LIGHT enabled,
//      ItemModule::get_pickable_item_size == ITEM_SIZE_LIGHT and item!(MA_MSC_CMD_ITEM_IS_GET_PICKABLE_ITEM) make ITEM_LIGHT_PICKUP (0x8D);
//      status_ItemLightPickup plays item_light_get (or its walking variant above walk_speed_max x a common ratio), and the motion's game
//      script (game_itemlightget: frame 2, ItemModule::pickup_item(ITEM_SIZE_LIGHT, ...)) takes the item into the hand.
// The reach is the fighter's own item area (fighter_param item_range_front / _back / _h on the ground, item_range_air_* in the air) around
// its place, measured to the item's place (claim ult.item.pickup-reach: Link takes his bomb 6.03 behind him, Fox Link's bomb 7.52 in front,
// Mega Man his Metal Blade 9.6 in front, sp_item_*). An item is pickable while it lies on the floor: Link's bomb at rest (state 4), a Metal
// Blade stuck in the floor (state 66). The picker becomes the item's holder (UltExt.held_item, the ItemModule slot 0 every throw path reads)
// and its credit (the trace's owner: Fox's throw of Link's bomb is Fox's, sp_item_fox_bomb_pickup 531).
// The air dodge's catch is the interpreted EscapeAir's own pickup call in its first item_air_catch_frame_escape frames (claim ult.item.escape-catch).
// Not modelled (divergence ult.item.pickup-open): the auto catch of an item in flight (FighterUtil::is_valid_auto_catch_item), the dash and
// air pickups, heavy items, food, a fighter pushing a resting item along the floor (item jostle: sp_item_link_bomb_pickup 562 .. 597).

// Is this article an item lying where a fighter can pick it up?
static bool pk_lying(const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    if (a->ended || a->pending || a->fresh) return false;
    // (a bomb the Remote Bomb set off is not taken; one falling back from a throw is caught: Link's A as his bomb thrown straight up comes down on him is ITEM_LIGHT_PICKUP and
    //  the bomb is in his hand the next record, item_catch_link 471 / 472; claim ult.item.catch-flying. A rising one is not recorded and stays out)
    if (bomb_kind(e->art.kind) && !ylb_kind(e->art.kind) && !tbomb_kind(e->art.kind))
        return a->pkw[4] == 0 && (a->status == ULT_WS_BOMB_LAND || (a->status == ULT_WS_BOMB_THROWN && a->speed[1] < 0.0F));
    if (blade_kind(e->art.kind)) return a->status == ULT_WS_BLADE_STICK;
    if (ci_kind(e->art.kind)) return ci_lying(e);   // (K. Rool's crown item, ult_ft_krool_art.inc)
    if (si_kind(e->art.kind)) return si_lying(e);
    if (mk_kind(e->art.kind)) return mk_lying(e);   // (Bowser Jr.'s Mechakoopa, walking or not: ult_ft_koopajr_art_mechakoopa.inc)   // (the items left behind, ult_article_throwaway.inc)
    if (e->art.kind == ULT_WK_DIDDY_BANANA) return a->status == 4;   // (Diddy's banana lying: its LIE, sp_diddy_banana_throw 571)
    return false;
}

// The fighter that holds this item (its ItemModule slot 0), NULL none.
static Entity *pk_holder(World *w, const Entity *it)
{
    EntityHandle h = entity_handle(w, it);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_ULTIMATE) continue;
        const UltExt *x = ult_ext(f);
        if (x->holds_item && x->held_item == h) return f;
    }
    return NULL;
}

// The item in reach of the fighter's item area (the nearest by its distance along the facing), NULL none.
static Entity *pk_find(World *w, Entity *f)
{
    if (ult_item_held(w, f)) return NULL;
    const bool air = f->situation != SM_GROUND;
    const f32 front = ult_fp(w, f, air ? "item_range_air_front" : "item_range_front"), back = ult_fp(w, f, air ? "item_range_air_back" : "item_range_back");
    const f32 hgt = ult_fp(w, f, air ? "item_range_air_h" : "item_range_h");
    const f32 lr = (f32)f->posture.facing;
    Entity *best = NULL;
    f32 bestd = 1.0e30F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !pk_lying(e) || pk_holder(w, e)) continue;
        const f32 dx = (e->posture.pos.x - f->posture.pos.x) * lr, dy = e->posture.pos.y - f->posture.pos.y;
        // (Bowser Jr.'s Mechakoopa is taken by its body's sphere, hit_data_mechakoopa's 4: Fox's front of 13 takes it 15.05 ahead, sp_koopajr_mk_hold 474; claim ult.koopajr.mk-pickup)
        const f32 rr = mk_kind(e->art.kind) ? 4.0F : 0.0F;
        if (dx > front + rr || dx < -(back + rr) || dy < -hgt || dy > hgt) continue;
        // (an item caught in flight is above the fighter's place: Link's air A with his falling bomb 2.6 under his feet is an aerial, item_catch_link 604; claim ult.item.catch-flying)
        if (ult_cart(e)->status == ULT_WS_BOMB_THROWN && dy < 0.0F) continue;
        const f32 d = sm_absf(dx);
        if (d < bestd) bestd = d, best = e;
    }
    return best;
}

bool ult_item_pickable(World *w, Entity *f) { return pk_find(w, f) != NULL; }

// ref: ItemModule::pickup_item(boma, ITEM_SIZE_LIGHT, ...): the item in reach goes into the hand; false with none
bool ult_item_pickup(World *w, Entity *f)
{
    Entity *e = pk_find(w, f);
    if (!e) return false;
    UltArticle *a = ult_art(e);
    UltExt *x = ult_ext(f);
    x->held_item = entity_handle(w, e);
    x->holds_item = 1;
    e->art.credit = (s8)entity_index(w, f);
    e->situation = SM_AIR;
    a->speed[0] = a->speed[1] = 0.0F;   // (its facing stays the one it lay with: Fox facing right holds Link's bomb at -1, sp_item_fox_bomb_pickup 531)
    if (bomb_kind(e->art.kind)) {
        // the bomb keeps its motion's clock (anim_frame counts on through the pickup, sp_item_link_bomb_pickup 602) and the throw's made tick (its blast limit)
        a->pkw[0] = 0;
        a->born = (u32)a->pkw[3];
        set_status(w, e, ULT_WS_BOMB_HOLD);
    } else if (ci_kind(e->art.kind)) {
        ci_pickup(w, f, e);
    } else if (si_kind(e->art.kind)) {
        si_pickup(w, f, e);
    } else if (mk_kind(e->art.kind)) {
        mk_pickup(w, f, e);
    } else if (e->art.kind == ULT_WK_DIDDY_BANANA) {   // (the banana goes into the hand with its have motion, its boxes off: sp_diddy_banana_throw 572)
        hitbox_clear_all(&e->hit);
        a->status = a->prev_status = 2;
        a->status_frame = 0;
        a->motion = 0x4d27eea40ULL;   // have
        a->frame = 0.0F;
        a->pkw[0] = 0;
        e->posture.facing = 1;
    } else if (blade_kind(e->art.kind)) {
        // the blade restarts its have motion (sp_item_rockman_blade_pickup 432)
        hitbox_clear_all(&e->hit);
        a->pkw[6] = 1;
        a->status = a->prev_status = ULT_WS_BLADE_HOLD;
        a->status_frame = 0;
        a->motion = 0x4d27eea40ULL;   // have
        a->frame = 0.0F;
    }
    pk_hold_place(w, e, f);
    a->fresh = 1;   // (taken in the fighter's script: the item's own update waits for the next tick, its first held record shows anim_frame 0 for the blade)
    return true;
}
