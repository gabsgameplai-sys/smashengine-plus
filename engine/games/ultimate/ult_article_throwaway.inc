// ult_article_throwaway.inc — the items a fighter leaves behind (R4-U-ITEMS, wave PT1219 round 4; included by ult_article.c): Robin's spent tome and Levin Sword thrown
// away, Villager's Timber wood. Claims ult.reflet.throwaway-sword, ult.reflet.book-throw, ult.murabito.wood-draw; divergences ult.reflet.book-hand, ult.reflet.throwaway-thrown,
// ult.murabito.wood-fruit.
//
// The three are native item code (lua2cpp_item holds only their status tables), so their flights are read off the recordings:
//   - the Levin Sword (ITEM_KIND_THUNDERSWORD): Robin's game scripts call FighterSpecializer_Reflet::throwaway_sword in each Levin attack (the forward smash at motion
//     frame 38); with the sword's last use spent it leaves from (1 ahead, 8 up) of him (sp_reflet_pt_swordout 1278);
//   - the tome (ITEM_KIND_BOOK): the last use of a tome raises its bit in THROWAWAY_TABLE (FighterSpecializer_Reflet::set_flag_to_table); his WAIT then goes to ITEM_THROW,
//     where the book is in his hand (HAVE) from its first frame and THROW_ITEM_REFLET (game_itemlightthrowdrop frame 7) lets it go from the hand (sp_reflet_pt_bookthrow 804 / 810);
//   - both fly the same way (THROW, state 5): (0.3586 backward, 2.0336 up) in the record they leave in, then a frame's brake of 0.0025 on x and fall of 0.074 to at most 2.2
//     before each step; the first floor contact bounces them at 0.68 of the speed both ways, from where they blink (hidden every third frame) and are gone 30 frames later
//     (LOST, then removed). The sword spins (16.9 degrees a frame, 0.02 a frame less each frame; 18.16 again after the bounce) and its box (5 damage, a capsule of 2.5 from 3
//     over to 3 under its centre along the blade) comes at its frame 20 (param_private thunder_sword_throw_enable_attack_frame); the book's (3, a sphere of 2) at once;
//   - the wood (ITEM_KIND_WOOD): the felled tree's first floor contact draws the count from the weapon stream (param_tree item_num_low + word % (high - low + 1)), then for each
//     piece the speed and the angle (item_speed / item_angle low .. high at the tree's rate, each plus a draw of +- item_*_random), one every item_interval frames, from 13.7
//     along the trunk; it flies with a brake of 0.0025 and a fall of 0.08, its box (8 damage, a sphere of 2.4) on, and lies 2.8 over the floor (LANDING), sliding at a fifth of
//     its speed, 0.03 a frame less (sp_murabito_pt_wood_a / _b / _d 1017 .. 1199).
// Anyone picks them up from the floor as a light item (ult_article_pickup.inc) and throws them (ult_item_throw).
static bool si_kind(s32 kind) { return kind == ULT_WK_REFLET_BOOKITEM || kind == ULT_WK_REFLET_SWORDITEM || kind == ULT_WK_MURABITO_WOOD; }
#define SI_BOUNCE(a) ((a)->pkw[0])    // 1: the floor contact of the last update turns the speed in this one; 2: bounced (the blink runs)
#define SI_SINCE(a) ((a)->pkw[1])     // frames since the bounce
#define SI_SLIDE(a) ((a)->pkw[2])     // the wood: 1 the landing's slide starts in the next update
#define SI_BOOK_MAGIC(a) ((a)->pkw[ULT_R4_BOOK_MAGIC_SLOT])   // the book: the spent tome's FIGHTER_REFLET_MAGIC_KIND (0 Thunder .. 6 Nosferatu), read by the draw only
#define SI_GONE(a) ((a)->pkw[3])      // the blink is over: LOST after this update's step (its record shows the step and no speed: 1364 of the sword)
#define SI_ANG(a) ((a)->pkf[0])       // the sword's turn (degrees, from upright, along its facing)
#define SI_SPIN(a) ((a)->pkf[1])      // ... a frame
#define SI_THROW_VX 0.35858336F      // (the first record's speed, sp_reflet_pt_swordout 1278, sp_reflet_pt_bookthrow 810)
#define SI_THROW_VY 2.033627F
#define SI_BRAKE 0.0025F
#define SI_FALL 0.074F
#define SI_FALL_MAX 2.2F             // (the book's fall, sp_reflet_pt_bookthrow 868 .. 871)
#define SI_BOUND 0.68F               // (the book's both ways and the sword's y: 1.3611 + 0.074 = 0.68 x 2.1104 at 1335; 0.1359 + 0.0025 = 0.68 x 0.2036 at the book's 873)
#define SI_BOUND_SWORD_X 0.64F       // (the sword's x: 0.1374 + 0.0025 = 0.64 x 0.2186; a turning blade's contact, one sample)
#define SI_BLINK_END 30              // (the bounce to LOST: 1334 / 1364 of the sword, 872 / 902 of the book)
#define SI_SPIN0 16.91F             // (its frame k turns 16.91 - 0.02 k: 16.49 at 21, 15.78 at 56; 0 at its first record, -26.14 at its 20th)
#define SI_SPIN_DEC 0.02F
#define SI_SPIN_BOUND 18.16F
#define SI_SWORD_HALF 5.8F           // the sword's floor contact: its lower end, 5.8 along the blade at the turn of the update before (5.7993 over the floor at 1334, the turn of 1333 178.9
                                     // degrees; none at 1333, 5.889 over it with the turn of 1332, 163.1)
#define SI_SWORD_MIN 1.0F            // (lying flat: the blade's thickness, not recorded)
#define SI_BOOK_DOWN 1.7F            // (1.7103 over a floor at 0.0103: sp_reflet_pt_bookthrow 872)
#define WD_FALL 0.08F
#define WD_DOWN 2.8F                 // (2.8103 over a floor at 0.0103: sp_murabito_pt_wood_a 1040)
#define WD_SLIDE_MUL 0.2F
#define WD_SLIDE_DEC 0.03F
#define WD_ALONG 13.694F             // the wood's place on the trunk at the bound: along it from the tree's place, and across (the side under it)
#define WD_ACROSS -0.559F
#define SI_THROW_SPEED 2.6482243F   // a fighter's throw of one: the banana's light-item speed x throw_item_speed_mul (not recorded for these)

static void si_set(Entity *e, s32 status, u64 motion)
{
    UltArticle *a = ult_art(e);
    a->prev_status = a->status;
    a->status = status;
    a->status_frame = 0;
    a->motion = motion;
    a->frame = 0.0F;
}

static void si_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->no_stale = 1;
    a->visible = 1;
    a->power_mul = 1.0F;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    e->situation = SM_AIR;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->art.credit = (s8)entity_index(w, owner);
    a->speed[0] = a->speed[1] = 0.0F;
    for (u32 i = 0; i < 8; i++) a->pkw[i] = 0, a->pkf[i] = 0.0F;
    hitbox_clear_all(&e->hit);
    si_set(e, ULT_SI_FALL, 0x54f934137ULL);
}

// the item's box of its flight (the item scripts' game_throw: item/thundersword, item/book, item/wood game.lc)
static void si_box(Entity *e)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    hitbox_activate(&e->hit, 0, 0);
    Hitbox *hb = &e->hit.hb[0];
    hb->bone = ULT_BONE_TOP;
    hb->angle = 361, hb->kbg = 100.0F, hb->bkb = 10.0F, hb->wkb = 0.0F;
    hb->offset = hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->sdi_mul = 1.0F;
    hb->trip = 0.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->move = -1;
    hb->instance = a->use;
    if (e->art.kind == ULT_WK_REFLET_SWORDITEM) {
        hb->damage = 5.0F, hb->radius = 2.5F, hb->hitlag_mul = 0.6F;
        hb->shape = SM_SHAPE_CAPSULE;
        hb->offset = v3(0.0F, 3.0F, 0.0F), hb->offset2 = v3(0.0F, -3.0F, 0.0F);
        a->hb_attr[0] = 88148215354ULL;   // (the sword's element: the trace's)
    } else if (e->art.kind == ULT_WK_REFLET_BOOKITEM) {
        hb->damage = 3.0F, hb->radius = 2.0F, hb->hitlag_mul = 0.6F;
        a->hb_attr[0] = H("collision_attr_normal");
    } else {
        hb->damage = 8.0F, hb->radius = 2.4F, hb->hitlag_mul = 1.0F, hb->trip = 0.2F;
        a->hb_attr[0] = H("collision_attr_normal");
    }
}

// THROW from (px, py) at (vx, vy), as the record it leaves in shows it
static void si_launch(World *w, Entity *e, f32 px, f32 py, f32 vx, f32 vy)
{
    UltArticle *a = ult_art(e);
    (void)w;
    e->posture.pos = e->posture.pos_prev = v3(px, py, 0.0F);
    e->situation = SM_AIR;
    a->speed[0] = vx, a->speed[1] = vy;
    e->kin.ch[KIN_SELF] = v3(vx, vy, 0.0F);
    SI_BOUNCE(a) = SI_SINCE(a) = SI_SLIDE(a) = SI_GONE(a) = 0;
    SI_ANG(a) = 0.0F;
    SI_SPIN(a) = SI_SPIN0;
    a->visible = 1;
    a->use = (u32)w->tick * 8u + (u32)entity_index(w, e) + 1u;   // (one hit a victim per flight)
    si_set(e, ULT_SI_THROW, e->art.kind == ULT_WK_MURABITO_WOOD ? 0x444e33ba2ULL : 0x54f934137ULL);
    if (e->art.kind == ULT_WK_REFLET_SWORDITEM) hitbox_clear_all(&e->hit);   // (its box from frame 20)
    else si_box(e);
    a->fresh = 1;
}

// --- Robin --------------------------------------------------------------------------------------------------------------------------------------------------------------------

// FighterSpecializer_Reflet::throwaway_sword(self, ...), called by the Levin attacks' scripts: with no use left the sword leaves his hand (sp_reflet_pt_swordout 1278)
void ult_reflet_sword_throwaway(World *w, Entity *owner)
{
    s32 n = 1, t = 0;
    if (!ult_wk_get_int(ult_cext(owner), 0x100000C6u, &n) || n > 0) return;
    // (the sword's last use raised its bit, 7, in THROWAWAY_TABLE as a tome's does: thrown here, it is not the WAIT's ITEM_THROW; without this his next WAIT threw a book)
    if (ult_wk_get_int(ult_cext(owner), 0x100000CAu, &t)) (void)ult_wk_set_int(ult_ext(owner), 0x100000CAu, (s32)((u32)t & ~(1u << 7)));
    Entity *e = ult_article_generate(w, owner, ULT_REFLET_ARTICLE_SWORDITEM);
    if (!e) return;
    const f32 lr = (f32)owner->posture.facing;
    si_launch(w, e, owner->posture.pos.x + lr * 1.0F, owner->posture.pos.y + 8.0F, -lr * SI_THROW_VX, SI_THROW_VY);
}

// ITEM_THROW's init with no item held and a spent tome in THROWAWAY_TABLE (0x100000CA): the tome's bit goes and the book is in his hand from the first record
// (sp_reflet_pt_bookthrow 804); true: the throw plays item_light_throw_drop
bool ult_reflet_book_have(World *w, Entity *owner)
{
    if (ult_item_held(w, owner) || strcmp(ult_char(w, owner)->base.name, "reflet")) return false;
    UltExt *x = ult_ext(owner);
    s32 t = 0;
    if (!ult_wk_get_int(x, 0x100000CAu, &t) || ((u32)t & ~(1u << 7)) == 0) return false;   // (the tomes' bits; the sword's, 7, is its own throw's)
    t = (s32)((u32)t & ~(1u << 7));
    s32 all = 0;
    (void)ult_wk_get_int(x, 0x100000CAu, &all);
    (void)ult_wk_set_int(x, 0x100000CAu, (s32)((u32)all & ~((u32)t & (0u - (u32)t))));   // (one tome a throw: the lowest kind first)
    Entity *e = ult_article_generate(w, owner, ULT_REFLET_ARTICLE_BOOKITEM);
    if (!e) return true;
    s32 kind = 0;
    while (kind < 7 && !((u32)t & (1u << kind))) kind++;
    SI_BOOK_MAGIC(ult_art(e)) = kind;   // (the tome's FIGHTER_REFLET_MAGIC_KIND: its cover, drawn only; R5-U-MODELS)
    si_set(e, ULT_SI_HAVE, 0x4d27eea40ULL);
    x->held_item = entity_handle(w, e);
    x->holds_item = 1;
    pk_hold_place(w, e, owner);
    e->posture.pos_prev = e->posture.pos;
    return true;
}

// macros::THROW_ITEM_REFLET (game_itemlightthrowdrop frame 7): the held book leaves from the hand, backward and up (sp_reflet_pt_bookthrow 810)
void ult_reflet_book_throw(World *w, Entity *owner)
{
    Entity *e = ult_item_held(w, owner);
    if (!e || e->art.kind != ULT_WK_REFLET_BOOKITEM) return;
    const f32 lr = (f32)owner->posture.facing;
    ult_ext(owner)->holds_item = 0;
    // (from 5.618 behind him and 16.933 up, the game's hand at the throw's frame 6: our hand in this motion stands up to 1.3 off the game's, divergence ult.reflet.book-hand)
    si_launch(w, e, owner->posture.pos.x - lr * 5.618F, owner->posture.pos.y + 16.933F, -lr * SI_THROW_VX, SI_THROW_VY);
}

// --- Villager -----------------------------------------------------------------------------------------------------------------------------------------------------------------

// one piece of wood off the tree: the speed and angle drawn from the weapon stream (speed first: sp_murabito_pt_wood_a's draws 12 and 13 give 1.4429 at 36.33 degrees)
static f32 wd_randf(World *w, f32 mx)
{
    u32 word = 0;
    if (!ult_game_rand(w, ult_h40("weapon"), &word)) return 0.5F * mx;
    return (f32)word * mx * 2.3283064e-10F;
}

static void wd_make(World *w, Entity *tree)
{
    Entity *own = world_entity(w, tree->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    const UltArticle *t = ult_cart(tree);
    const f32 rate = 1.0F;   // (IW_FLOAT_RATE: the grown tree's, 1 in every recording; claim ult.murabito.wood-draw)
    const f32 slo = ult_vl(w, tree, "param_tree", "item_speed_low"), shi = ult_vl(w, tree, "param_tree", "item_speed_high"), sr = ult_vl(w, tree, "param_tree", "item_speed_random");
    const f32 alo = ult_vl(w, tree, "param_tree", "item_angle_low"), ahi = ult_vl(w, tree, "param_tree", "item_angle_high"), ar = ult_vl(w, tree, "param_tree", "item_angle_random");
    f32 sp = slo + (shi - slo) * rate + wd_randf(w, 2.0F * sr) - sr;
    f32 ang = alo + (ahi - alo) * rate + wd_randf(w, 2.0F * ar) - ar;
    Entity *e = ult_article_generate(w, own, ULT_MURABITO_ARTICLE_WOOD);
    if (!e) return;
    const f32 c = t->pkf[3], s = t->pkf[4];   // (the trunk's turn: WT_COS / WT_SIN, ult_ft_murabito_art_tree.inc)
    const f32 side = s < 0.0F ? -1.0F : 1.0F;   // (the trunk lies toward -s along x: the wood flies that way, 180 - angle unless the tree cracked left)
    const f32 px = tree->posture.pos.x - s * WD_ALONG + side * c * WD_ACROSS, py = tree->posture.pos.y + c * WD_ALONG + side * s * WD_ACROSS;
    f32 sn, cs;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    e->posture.facing = (s8)(s > 0.0F ? -1 : 1);
    si_launch(w, e, px, py, -side * sp * cs, sp * sn);
}

// the tree's first floor contact (the bound, ult_ft_murabito_art_tree.inc wt_tree_fall): the count's draw, the first piece; the rest come item_interval frames apart (wd_tree_tick)
static void wd_tree_bound(World *w, Entity *tree)
{
    UltArticle *t = ult_art(tree);
    u32 word = 0;
    const s32 lo = (s32)ult_vl(w, tree, "param_tree", "item_num_low"), hi = (s32)ult_vl(w, tree, "param_tree", "item_num_high");
    s32 n = lo;
    if (hi > lo && ult_game_rand(w, ult_h40("weapon"), &word)) n = lo + (s32)(word % (u32)(hi - lo + 1));   // (sv_math::rand: word % max; draw 5 gives 0, draw 11 gives 1: sp_murabito_pt_wood_*)
    t->pkf[6] = (f32)n;
    t->pkf[7] = 0.0F;
    if (n > 0) {
        wd_make(w, tree);
        t->pkf[6] -= 1.0F;
        t->pkf[7] = ult_vl(w, tree, "param_tree", "item_interval");
    }
}

static void wd_tree_tick(World *w, Entity *tree)
{
    UltArticle *t = ult_art(tree);
    if (t->pkf[6] < 1.0F) return;
    t->pkf[7] -= 1.0F;
    if (t->pkf[7] > 0.0F) return;
    wd_make(w, tree);
    t->pkf[6] -= 1.0F;
    t->pkf[7] = ult_vl(w, tree, "param_tree", "item_interval");
}

// --- the items' frames ----------------------------------------------------------------------------------------------------------------------------------------------------

// the lying item: pickable (ult_article_pickup.inc pk_lying)
static bool si_lying(const Entity *e) { return ult_cart(e)->status == ULT_SI_LANDING; }

static void si_pickup(World *w, Entity *f, Entity *e)
{
    UltArticle *a = ult_art(e);
    (void)w, (void)f;
    a->speed[0] = a->speed[1] = 0.0F;
    a->visible = 1;
    SI_BOUNCE(a) = SI_SINCE(a) = SI_SLIDE(a) = 0;
    hitbox_clear_all(&e->hit);
    si_set(e, ULT_SI_HAVE, 0x4d27eea40ULL);
}

// a fighter's throw of the held item: THROW along the throw's direction (the crown's directions; the speed is not recorded for these items)
static void si_throw(World *w, Entity *owner, Entity *e, f32 ox, f32 oy)
{
    const f32 lr = (f32)owner->posture.facing;
    const UltMotionDef *md = ult_motion_def(w, owner, ult_cext(owner)->motion);
    const u64 k = md ? md->kind : 0;
    f32 ang = 11.0F, dir = lr, sn, cs;
    if (k == H("item_light_throw_b") || k == H("item_light_throw_b4") || k == H("item_light_throw_air_b") || k == H("item_light_throw_air_b4")) dir = -lr;
    else if (k == H("item_light_throw_hi") || k == H("item_light_throw_hi4") || k == H("item_light_throw_air_hi") || k == H("item_light_throw_air_hi4")) ang = 90.0F;
    else if (k == H("item_light_throw_lw") || k == H("item_light_throw_lw4") || k == H("item_light_throw_air_lw") || k == H("item_light_throw_air_lw4")) ang = 270.0F;
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    const f32 sp = SI_THROW_SPEED * ult_fp(w, owner, "throw_item_speed_mul");
    ult_ext(owner)->holds_item = 0;
    e->posture.facing = owner->posture.facing;
    e->art.credit = (s8)entity_index(w, owner);
    si_launch(w, e, owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, dir * sp * cs, sp * sn);
    if (e->art.kind == ULT_WK_REFLET_SWORDITEM) si_box(e);   // (a fighter's throw of the sword: its box at once)
}

static void si_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->frozen) return;
    if (a->status == ULT_SI_LOST) { remove_weapon(w, e); return; }   // (LOST's record, then gone)
    a->status_frame++;
    a->frame += 1.0F;
    if (SI_BOUNCE(a) >= 1 && e->art.kind != ULT_WK_MURABITO_WOOD) {   // the blink from the floor contact (hidden every third frame after it), then LOST where it is
        SI_SINCE(a)++;
        a->visible = SI_SINCE(a) % 3 != 0;
        if (SI_SINCE(a) >= SI_BLINK_END) SI_GONE(a) = 1;   // (its last step still runs: si_move)
    }
    if (e->art.kind == ULT_WK_REFLET_SWORDITEM && a->status == ULT_SI_THROW && (s32)a->frame == 20 && e->hit.hb[0].state == SM_HB_OFF) si_box(e);   // (thunder_sword_throw_enable_attack_frame)
}

// the floor under the item, the distance its own bottom stands from its place
static f32 si_down(const Entity *e)
{
    if (e->art.kind == ULT_WK_MURABITO_WOOD) return WD_DOWN;
    if (e->art.kind == ULT_WK_REFLET_BOOKITEM) return SI_BOOK_DOWN;
    f32 sn, cs;
    ult_sincos(SI_ANG(ult_cart(e)) * (ULT_PI / 180.0F), &sn, &cs);
    f32 d = SI_SWORD_HALF * (cs < 0.0F ? -cs : cs);
    return d > SI_SWORD_MIN ? d : SI_SWORD_MIN;
}

static void si_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->status == ULT_SI_HAVE) {   // in a hand; let go when the holder is hit or gone (as the crown's)
        Entity *own = pk_holder(w, e);
        const s32 st = own ? ult_cext(own)->status : UST_DEAD;
        if ((st >= UST_DAMAGE && st <= UST_DAMAGE_FALL) || st == UST_DEAD || st == UST_STANDBY || st == UST_REBIRTH) {
            if (own) ult_ext(own)->holds_item = 0;
            si_set(e, ULT_SI_FALL, 0x54f934137ULL);
            return;
        }
        pk_hold_place(w, e, own);
        return;
    }
    if (a->status == ULT_SI_LOST) return;
    if (a->status == ULT_SI_LANDING && SI_GONE(a)) {   // (a book or sword that came to rest in its blink)
        hitbox_clear_all(&e->hit);
        a->visible = 0;
        si_set(e, ULT_SI_LOST, 0x4404584aaULL);
        return;
    }
    if (a->status == ULT_SI_LANDING) {   // the wood's slide: a fifth of its landing speed, then 0.03 a frame less
        if (SI_SLIDE(a)) a->speed[0] *= WD_SLIDE_MUL, SI_SLIDE(a) = 0;
        else if (a->speed[0] > WD_SLIDE_DEC) a->speed[0] -= WD_SLIDE_DEC;
        else if (a->speed[0] < -WD_SLIDE_DEC) a->speed[0] += WD_SLIDE_DEC;
        else a->speed[0] = 0.0F;
        a->speed[1] = 0.0F;
        e->posture.pos.x += a->speed[0];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    if (a->status != ULT_SI_THROW && a->status != ULT_SI_FALL) return;
    const bool sword = e->art.kind == ULT_WK_REFLET_SWORDITEM, wood = e->art.kind == ULT_WK_MURABITO_WOOD;
    const f32 down = si_down(e);   // (the sword's turn before this update's)
    if (SI_BOUNCE(a) == 1) {   // the contact of the update before turns the speed
        a->speed[0] *= sword ? SI_BOUND_SWORD_X : SI_BOUND;
        a->speed[1] = -a->speed[1] * SI_BOUND;
        SI_BOUNCE(a) = 2;
        if (sword) SI_SPIN(a) = SI_SPIN_BOUND;
    }
    a->speed[0] = a->speed[0] > SI_BRAKE ? a->speed[0] - SI_BRAKE : a->speed[0] < -SI_BRAKE ? a->speed[0] + SI_BRAKE : 0.0F;
    a->speed[1] -= wood ? WD_FALL : SI_FALL;
    if (a->speed[1] < -SI_FALL_MAX) a->speed[1] = -SI_FALL_MAX;
    if (sword && a->status == ULT_SI_THROW) {
        SI_SPIN(a) -= SI_SPIN_DEC;
        SI_ANG(a) += SI_SPIN(a);
        if (SI_ANG(a) > 180.0F) SI_ANG(a) -= 360.0F;
    }
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
    f32 fd = 0.0F;
    if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
        const f32 rest = e->posture.pos_prev.y + fd + down;
        if (e->posture.pos.y <= rest && e->posture.pos_prev.y >= rest - 0.5F) {
            e->posture.pos.y = rest;
            if (wood || SI_BOUNCE(a) == 2) {   // the wood lies at once; a bounced sword or book lies at its next contact (not recorded: they were gone first)
                e->situation = SM_GROUND;
                hitbox_clear_all(&e->hit);
                SI_SLIDE(a) = wood;
                if (!wood) a->speed[0] = 0.0F;
                si_set(e, ULT_SI_LANDING, wood ? 0xb99c18ad2ULL : 0x7ef3ace15ULL);
            } else {
                SI_BOUNCE(a) = 1;
                SI_SINCE(a) = 0;
            }
        }
    }
    if (SI_GONE(a) && a->status == ULT_SI_THROW) {
        a->speed[0] = a->speed[1] = 0.0F;
        a->visible = 0;
        hitbox_clear_all(&e->hit);
        si_set(e, ULT_SI_LOST, 0x4404584aaULL);
    }
    const Stage *st = world_stage(w);
    if (st && e->posture.pos.y < st->blast.bottom) remove_weapon(w, e);
}

// the boxes: the book's and the wood's on the item's place; the sword's capsule along the blade as it turns
static void si_place(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    (void)w;
    Hitbox *hb = &e->hit.hb[0];
    if (hb->state == SM_HB_OFF) return;
    Vec3 p = e->posture.pos, q = e->posture.pos;
    if (e->art.kind == ULT_WK_REFLET_SWORDITEM) {
        f32 sn, cs;
        ult_sincos(SI_ANG(a) * (ULT_PI / 180.0F), &sn, &cs);
        const f32 lr = (f32)e->posture.facing;
        p = v3(e->posture.pos.x - lr * hb->offset.y * sn, e->posture.pos.y + hb->offset.y * cs, 0.0F);
        q = v3(e->posture.pos.x - lr * hb->offset2.y * sn, e->posture.pos.y + hb->offset2.y * cs, 0.0F);
        hb->pos = p, hb->pos_prev = q;   // (a capsule's second end goes in pos_prev: the log's pos2)
        hb->state = hb->state == SM_HB_NEW ? SM_HB_FIRST : SM_HB_SWEPT;
        return;
    }
    if (hb->state == SM_HB_NEW) hb->pos = hb->pos_prev = p, hb->state = SM_HB_FIRST;
    else hb->pos_prev = hb->pos, hb->pos = p, hb->state = SM_HB_SWEPT;
}

// a hit: the item flies on (no recording of one)
static void si_hit(World *w, Entity *e) { (void)w, (void)e; }
