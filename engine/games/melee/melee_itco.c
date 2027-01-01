// melee_itco.c — Melee's common items and the random item spawner; see melee_itco.h.
//
// ref: melee src/melee/it/itspawn.c, it/itdrop.c, it/itgroundcoll.c, it/itmaplib.c, gr/stage.c, gr/ground.c, it/kinds/it*.c
#include "melee_itco.h"

#include <stdio.h>
#include <string.h>

#include "melee_dyn.h"
#include "melee_effect.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"
#include "melee_stage.h"

#define IT(e) melee_item(e)
#define SELF(e) ((e)->kin.ch[KIN_SELF])

static const u8 *itco(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
}
const u8 *melee_itco_data(const World *w) { return itco(w); }

// The items block (MELEE_WORD_ITEMS) in the match's arena: native-endian, built and read on the same machine
typedef struct ItcoBlock {
    MeleeArticle arts[MELEE_ITCO_ARTS];    // kind -1: not loaded
    s32 weight[MELEE_ITCO_KINDS];          // stage_info.xA0 (Ground_801C28CC): the stage's weight of each kind
    f32 spawn_mul;                         // Ground_801C2AE8: the stage's scale of the spawn wait
    s32 stage;                             // the stage has a row for its StKind (else no spawner: the game panics)
} ItcoBlock;

static ItcoBlock s_block;   // built across match setup (melee_itco_load .. melee_itco_block), then copied into the arena

static const ItcoBlock *block(const World *w)
{
    const MatchAssets *as = world_assets(w);
    DataAddr b = as ? as->game_words[SM_GAME_MELEE][MELEE_WORD_ITEMS] : 0;
    return b ? (const ItcoBlock *)data_ptr(world_data(w, SM_GAME_MELEE), b) : NULL;
}

const MeleeArticle *melee_itco_article(const World *w, s32 kind)
{
    const ItcoBlock *b = block(w);
    if (!b || kind < 0 || kind >= MELEE_ITCO_ARTS || b->arts[kind].kind != kind) return NULL;
    return &b->arts[kind];
}

static const u8 *attr(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    return ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
}

static const u8 *special(const World *w, const Entity *it) { return melee_item_special(w, it); }

// --- the common states (it/itgroundcoll.c, it/itmaplib.c, it/it_2725.c) ---------------------------------------------------------------

// ref: it_80272860 with ItemAttr.x10 / x14 (each kind's falling Phys)
static void fall_phys(World *w, Entity *it)
{
    const u8 *ia = attr(w, it);
    if (ia) melee_item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
}

static void no_phys(World *w, Entity *it) { (void)w, (void)it; }
static bool no_anim(World *w, Entity *it) { (void)w, (void)it; return false; }

// itResetVelocity
static void stop(Entity *it) { SELF(it) = v3(0.0F, 0.0F, 0.0F); }

// it_802762B0 / it_802762BC: grounded / airborne
static void set_ground(Entity *it) { it->situation = SM_GROUND; }
static void set_air(Entity *it) { it->situation = SM_AIR; it->coll.floor_line = -1; }

// ref: itmaplib.c:it_80277C40 -> it_80278800 (the default case: lb_8000B1CC on the root JObj) — the bounce's dust: the touching ECB
// vertex (a floor's bottom, a ceiling's top, a wall's side; the last of them the mask names, bottom first) as an offset in the root
// joint's frame, which turns with the spin (ItemAttr.x1_1 names its axis) and faces (x1_3) at the item's scale. Presentation.
static Vec3 dust_point(const World *w, const Entity *it, u32 mask)
{
    const MeleeItem *m = melee_citem(it);
    const Diamond *d = &it->coll.diamond;
    Vec3 off = v3(0.0F, 0.0F, 0.0F);
    if (mask & SM_COLL_RWALL) off = v3(d->right, d->side_y, 0.0F);   // (8: the right vertex)
    if (mask & SM_COLL_LWALL) off = v3(d->left, d->side_y, 0.0F);    // (4)
    if (mask & SM_COLL_CEIL) off = v3(0.0F, d->top, 0.0F);           // (2)
    if (mask & SM_COLL_FLOOR) off = v3(0.0F, d->bottom, 0.0F);       // (1)
    const u8 *ia = attr(w, it);
    const MeleeArticle *ar = melee_item_article(w, it);
    Vec3 r = m->rot;
    u32 axis = ia ? ItemAttr_x1_1(ia) : 0;
    if (ar && ar->spin_level != 0) axis = 3;   // (the spin turns a child joint: the root stays; the crate's dust in items_box_break)
    if (axis == 0) r.z += m->spin;
    else if (axis == 1) r.x += m->spin;
    else if (axis == 2) r.y += m->spin;
    MeleeMtx mt;
    mskel_srt_mtx(&mt, m->scale, r, it->posture.pos);
    return mskel_mtx_point(&mt, off);
}

// ref: itmaplib.c:it_80276FC4 — a contact throws the item back: it_8027781C mirrors its speed off the surfaces (times ItemAttr.x58),
// then (it_80276D9C: it is not wedged between two walls) the bounce sound (it_8027321C: ItemAttr.x80), the bounce's dust (0x405 at the
// touching ECB point: it_80277C40) and its hitboxes' damage times x58 (it_80275640)
// `dust` (NULL: spawned here) takes the dust's place where the caller spawns it later; returns whether there is one.
static bool bounce_ex(World *w, Entity *it, u32 mask, Vec3 *dust)
{
    melee_item_mirror_coll(w, it, mask);
    if ((mask & SM_COLL_LWALL) && (mask & SM_COLL_RWALL)) return false;   // (it_80276D9C's wedged case: the push, no sound)
    const u8 *ia = attr(w, it);
    if (!ia) return false;
    MeleeItem *m = IT(it);
    bool d = !(m->flags & MIT_QUIET);
    if (!(m->flags & MIT_NO_SFX)) melee_sfx_item_play(w, it, ItemAttr_x80(ia), 0x7F, 0x40);
    if (d && dust) *dust = dust_point(w, it, mask);
    else if (d) melee_gfx_at(w, it, 0x405, dust_point(w, it, mask), 0.0F, 0.0F);
    melee_item_scale_damage(w, it, ItemAttr_x58(ia));
    return d;
}
static void bounce(World *w, Entity *it, u32 mask) { bounce_ex(w, it, mask, NULL); }

// ref: itgroundcoll.c:it_8026DDFC — a landing counts; a thrown item's first landing may break it (its throw count is
// ItemCommonData.x48 >> 4, or HSD_Randi(x48 & 0xF) == 0). true when it breaks (the caller destroys it: destroy_type 1).
static bool land_breaks(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    m->lands++;
    if (m->lands == 1 && m->throws) {
        u8 b = ItemCommonData_x48_byte(itco(w));
        if (m->throws == (u32)((b >> 4) & 0xF) || rng_gameplay(w, entity_index(w, it), "item_break", b & 0xF) == 0) return true;
    }
    return false;
}

// ref: itgroundcoll.c:it_8026DC24 — its first landing (landNum <= 1) sets the spin (it_80274658(x74)) and gives its full box back
// (it_80275DFC); slower than ItemAttr.x5C both ways (or an item that doesn't bounce, x58 = 0): it stops
static bool land_slow(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    const u8 *ia = attr(w, it);
    if (m->lands <= 1) {
        melee_item_spin_start(w, it, ItemCommonData_x74_float(itco(w)));
        melee_item_restore_ecb(it);
    }
    Vec3 *v = &SELF(it);
    if (sm_absf(v->x) <= 0.00001F) v->x = 0.0F;
    if (sm_absf(v->y) <= 0.00001F) v->y = 0.0F;
    f32 x5c = ia ? ItemAttr_x5c(ia) : 0.0F;
    if ((sm_absf(v->x) <= x5c && sm_absf(v->y) <= x5c) || !ia || ItemAttr_x58(ia) == 0.0F) {
        stop(it);
        return true;
    }
    return false;
}

// ref: itgroundcoll.c:it_8026DD5C — on the floor: landNum back to 0, grounded; a floor too steep to rest on (it_80277040: ItemAttr.x50
// and the floor's angle past ItemCommonData.xC0) slides it, else the spin stops (it_80274740) and the floor's normal is kept
// (it_80276CEC). Steep floors: divergence melee.item.slope-slide.
static bool land_ground(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    m->lands = 0;
    set_ground(it);
    m->spin_speed = 0.0F;   // it_80274740: the spinning joint's rotation (the ECB's angle, it_80274990) back to 0
    m->spin = 0.0F;
    (void)w;
    return true;
}

// ref: itgroundcoll.c:it_8026E15C — falling: its air collision with the landing (mpColl_800471F8, walls, ceilings); a contact
// bounces it (it_80276FC4), and on a floor it lands when slow enough (it_8026DDFC, it_8026DC24, it_802725D4, it_8026DD5C), then
// `landed` runs
// The bounce's dust on the frame the item comes to rest is under it with the joint unturned in the game (items_box_break tick 217:
// the crate's dust at its position less ECB bottom though its model was half a turn round; the tomatoes' landings in
// items_spawn_tomato): it is placed after the landing has put the spin back to 0
static void air_land(World *w, Entity *it, void (*landed)(World *, Entity *))
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (!mask) return;
    Vec3 dust;
    bool d = bounce_ex(w, it, mask, &dust);
    bool rest = false, broke = (mask & SM_COLL_FLOOR) && land_breaks(w, it);
    if ((mask & SM_COLL_FLOOR) && !broke && land_slow(w, it)) {
        hitbox_clear_all(&it->hit);   // it_802725D4
        rest = land_ground(w, it);
    }
    if (d) melee_gfx_at(w, it, 0x405, rest ? dust_point(w, it, mask) : dust, 0.0F, 0.0F);
    if (broke) melee_item_destroy_t(w, it, MELEE_DESTROY_COLLIDE);
    else if (rest) landed(w, it);
}

void melee_itco_air_land(World *w, Entity *it, void (*landed)(World *, Entity *)) { air_land(w, it, landed); }

// ref: itgroundcoll.c:it_8026D62C — on the floor it rides it; off its end it is airborne and `off` runs
static void ground_ride(World *w, Entity *it, void (*off)(World *, Entity *))
{
    if (melee_item_collide_ground(w, it)) return;
    set_air(it);
    off(w, it);
}

// ref: itgroundcoll.c:it_8026E8C4 — dropped or let go on the floor: it rides it (off its end: `air`), and when it isn't bouncing
// along (xDC8.x1F and xD5C) `ground` runs
static void ground_settle(World *w, Entity *it, void (*ground)(World *, Entity *), void (*air)(World *, Entity *))
{
    if (!melee_item_collide_ground(w, it)) {
        set_air(it);
        air(w, it);
        return;
    }
    ground(w, it);
}

// --- the healing items (it/kinds/itheart.c, ittomato.c): picked up, they are eaten (ftpickupitem_8009447C) -----------------------------

typedef struct HealVars {
    s32 heal;   // xDD4: heal_amount / xDD4_heal (it_8026B47C)
} HealVars;
#define HV(e) ((HealVars *)melee_item(e)->vars)

static const s8 kNoAnim[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };

// Maxim Tomato (ittomato.c it_803F5740): 0 falling from its spawn, 1 on the floor, 2 falling off it, 3 held, 4 dropped, 5 let go
static void tomato_landed(World *w, Entity *it)   // it_802843E4
{
    stop(it);
    melee_item_set_state(w, it, 1);
}
static void tomato_off(World *w, Entity *it) { melee_item_set_state(w, it, 2); }   // it_80284458
static bool tomato0_coll(World *w, Entity *it) { air_land(w, it, tomato_landed); return false; }
static bool tomato1_coll(World *w, Entity *it) { ground_ride(w, it, tomato_off); return false; }
static bool tomato5_coll(World *w, Entity *it) { ground_settle(w, it, tomato_landed, tomato_off); return false; }
static const MeleeItemState kTomatoStates[] = {
    { no_anim, fall_phys, tomato0_coll }, { no_anim, no_phys, tomato1_coll }, { no_anim, fall_phys, tomato0_coll },
    { no_anim, no_phys, NULL }, { no_anim, fall_phys, tomato0_coll }, { no_anim, no_phys, tomato5_coll },
};
// ref: itTomato_Logic9_Spawned: up at its special attributes' x14, heal_amount_0
static void tomato_spawned(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    SELF(it) = v3(0.0F, sa ? be_f32(sa + 0x14) : 0.0F, 0.0F);
    HV(it)->heal = sa ? be_s32(sa + 0x0) : 0;
    melee_item_set_state(w, it, 0);
}
static void tomato_picked(World *w, Entity *it) { melee_item_set_state(w, it, 3); }
static void tomato_dropped(World *w, Entity *it)
{
    IT(it)->flags |= MIT_LIFE | MIT_DROP_UPDATE;   // it_8026B390; ITEM_DROP_UPDATE
    melee_item_set_state(w, it, 4);
}
static void tomato_air(World *w, Entity *it) { melee_item_set_state(w, it, 5); }

// Heart Container (itheart.c it_803F56C8): 0 on the floor, 1 falling (its spawn too), 2 held, 3 dropped, 4 let go. Its child joint
// turns (HeartContainerAttr.x18 a frame: presentation)
static void heart_landed(World *w, Entity *it)   // it_80283C7C
{
    IT(it)->flags |= MIT_LIFE;
    stop(it);
    melee_item_set_state(w, it, 0);
}
static void heart_off(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_80283DD4
static bool heart0_coll(World *w, Entity *it) { ground_ride(w, it, heart_off); return false; }
static bool heart1_coll(World *w, Entity *it) { air_land(w, it, heart_landed); return false; }
static bool heart4_coll(World *w, Entity *it) { ground_settle(w, it, heart_landed, heart_off); return false; }
static const MeleeItemState kHeartStates[] = {
    { no_anim, no_phys, heart0_coll }, { no_anim, fall_phys, heart1_coll }, { no_anim, no_phys, NULL },
    { no_anim, fall_phys, heart1_coll }, { no_anim, no_phys, heart4_coll },
};
// ref: itHeart_Logic8_Spawned: up at x14, its heal x0, falling
static void heart_spawned(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    SELF(it) = v3(0.0F, sa ? be_f32(sa + 0x14) : 0.0F, 0.0F);
    HV(it)->heal = sa ? be_s32(sa + 0x0) : 0;
    melee_item_set_state(w, it, 1);
}
static void heart_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void heart_dropped(World *w, Entity *it)
{
    IT(it)->flags |= MIT_LIFE | MIT_DROP_UPDATE;   // it_8026B390; Item_80268E5C(.., 3, 6)
    melee_item_set_state(w, it, 3);
}
static void heart_air(World *w, Entity *it) { melee_item_set_state(w, it, 4); }

// --- the containers' drop (it/itdrop.c) ---------------------------------------------------------------------------------------------------

static Entity *spawn_child(World *w, s32 kind, const Entity *parent, Vec3 pos);
static s32 count_kind(const World *w, s32 kind);

// ref: itdrop.c:it_8026F53C — a dropped item's velocity: x ItemCommonData.x54 * (2 * (HSD_Randf() - 0.5)), y its ItemAttr.x18
static void drop_velocity(World *w, Entity *it)
{
    const u8 *ia = attr(w, it);
    f32 rf = (f32)(rng_gameplay(w, -1, "item_drop_vel", 0) & 0xFFFF) / 65536.0F;
    SELF(it) = v3(ItemCommonData_x54_float(itco(w)) * (2.0F * (rf - 0.5F)), ia ? ItemAttr_x18(ia) : 0.0F, 0.0F);
}

// ref: itdrop.c:it_8026F3D4 — a container's contents: `n` items, each a kind from the drop table (none, or a Poke Ball while
// none may come, ends it) spawned at the container (it_8026F5C8) and sent up (it_8026F53C); `same` (arg3 bit 0, a crate's 1 in
// itBoxAttributes.x10) draws the kind once for all of them. true: nothing came out.
static bool drop_items_ex(World *w, Entity *parent, s32 n, bool same)
{
    bool none = false;
    s32 kind = -1;
    for (s32 i = 0; i < n; i++) {
        if (!same || kind == -1) kind = melee_itco_pick_drop(w, "item_kind");
        if (kind < 0 || kind >= MELEE_ITCO_KINDS) {
            none = kind >= MELEE_ITCO_KINDS;   // (it_8026F3D4_check_kind: only a kind past the common ones counts)
            break;
        }
        if (kind == MIT_K_M_BALL && (count_kind(w, MIT_K_M_BALL) >= (s32)ItemCommonData_xC(itco(w)))) break;
        Entity *it = spawn_child(w, kind, parent, parent->posture.pos);
        if (it) {
            drop_velocity(w, it);
            none = false;
        }
    }
    return none;
}
static bool drop_items(World *w, Entity *parent, s32 n) { return drop_items_ex(w, parent, n, false); }

// ref: itdrop.c:it_8026F6BC — before a crate's, barrel's or party ball's own contents: while fewer than ItemCommonData.x14 monster
// items are out (Item_804A0C64.x2C; none are made here), 1 in x124 a monster comes out instead (it_8026C65C over it_804A0E60, built
// from x128 by it_8026CF04: Kuriboh, Leadead, Octarock, Ottosea). Their articles are not in a VS match's item block, so the spawn
// gives no item (claim melee.item.monster-drop); the draws are kept. true: a monster was drawn (the container's own contents
// are skipped).
static bool drop_monster(World *w, Entity *parent)
{
    const u8 *c = itco(w);
    (void)parent;
    if (ItemCommonData_x14(c) <= 0) return false;
    if (rng_gameplay(w, -1, "item_monster", (u32)ItemCommonData_x124(c)) != 0) return false;
    s32 total = ItemCommonData_x128(c, 0) + ItemCommonData_x128(c, 1) + ItemCommonData_x128(c, 2) + ItemCommonData_x128(c, 3);
    if (total > 0) (void)rng_gameplay(w, -1, "item_monster_kind", (u32)total);
    if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x7FF))
        fprintf(stderr, "melee: a container's monster item (1 in %d) is not made\n", (int)ItemCommonData_x124(c));
    return false;
}

// --- the capsule (it/kinds/itcapsule.c it_803F5468): 0 on the floor, 1 falling (its spawn), 2 held, 3 thrown, 4 dropped, 5 the
// explosion, 6 let go. Thrown, it opens where it lands or hits (it_8027CF30): 1 in ItCapsuleAttr.x4 it explodes, else its contents
// (ItCapsuleAttr.x0 items) come out and it is gone -----------------------------------------------------------------------------------------

typedef struct CapsuleVars {
    s32 opened;     // xDD4 x0: it opened (the collision ends it)
    s32 exploded;   // x4
} CapsuleVars;
#define CV(e) ((CapsuleVars *)melee_item(e)->vars)

static void capsule_air(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_8027D148
static void capsule_landed(World *w, Entity *it)   // it_8027D0B8
{
    IT(it)->flags |= MIT_LIFE;   // it_8026B390
    stop(it);
    melee_item_set_state(w, it, 0);
}

// ref: it_8027CFE8 — it blows up: no more life timer (it_8026B3A8, xDD0.b3), hidden, stopped, its explosion (0x410 and sound 0x74:
// it_80272C08, no hitlag from it), hitting its own thrower (it_80275444), intangible (it_802756D0), the explosion's life
// (ItemCommonData.xF8, it_8027518C, no destroy effect), the rumble (presentation), state 5
static void capsule_explode(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    m->flags &= ~(u32)MIT_LIFE;
    m->flags |= MIT_HIDDEN;
    m->anim_rate = 1.0F;
    stop(it);
    CV(it)->exploded = 1;
    melee_gfx_at(w, it, 0x410, it->posture.pos, 0.0F, 0.0F);
    melee_sfx_item_play(w, it, 0x74, 0x7F, 0x40);
    m->flags |= MIT_HITLAG_OFF | MIT_HITS_OWNER;
    m->intangible = 1;
    it->art.life = ItemCommonData_xF8(itco(w));
    m->flags |= MIT_QUIET | MIT_BLAST | MIT_NO_NUDGE;   // it_8027518C: xDCF.b2, xDD1.b0, it_8026BDB4
    melee_item_set_state(w, it, 5);
}

// ref: it_8027CF30 — open (the coin battle's coins, it_8026F8B4, aren't a mode here)
static void capsule_open(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    s32 odds = sa ? be_s32(sa + 4) : 8;
    if (rng_gameplay(w, entity_index(w, it), "item_open", (u32)odds) == 0) {
        if (!CV(it)->exploded) capsule_explode(w, it);   // it_8027D2DC
        CV(it)->opened = 0;
    } else {
        drop_items(w, it, sa ? be_s32(sa + 0) : 1);
        CV(it)->opened = 1;
    }
}

static bool capsule0_coll(World *w, Entity *it) { ground_ride(w, it, capsule_air); return false; }
static bool capsule1_coll(World *w, Entity *it) { air_land(w, it, capsule_landed); return false; }
// ref: it/inlines.h:Item_ApplyFallingPhysics (itCapsule_UnkMotion3_Phys, itBox_UnkMotion4_Phys): falling, the spin set again from the
// speed (it_80274658(ItemCommonData.x68))
static void fall_spin_phys(World *w, Entity *it)
{
    fall_phys(w, it);
    melee_item_spin_start(w, it, ItemCommonData_x68_float(itco(w)));
}

// ref: itgroundcoll.c:it_8026E414 — thrown: its air collision; walls and ceilings bounce it (it_80276FC4), the floor gives the full
// box back (it_80275DFC), grounds it and runs `landed`
static void air_thrown(World *w, Entity *it, void (*landed)(World *, Entity *))
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (mask & (SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)) bounce(w, it, mask);
    if (mask & SM_COLL_FLOOR) {
        melee_item_restore_ecb(it);
        set_ground(it);
        landed(w, it);
    }
}
static bool capsule3_coll(World *w, Entity *it)
{
    air_thrown(w, it, capsule_open);
    return CV(it)->opened != 0;
}
static bool capsule5_anim(World *w, Entity *it)   // it_802751D8: the explosion's life
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}
static bool capsule6_coll(World *w, Entity *it) { ground_settle(w, it, capsule_landed, capsule_air); return false; }
static const MeleeItemState kCapsuleStates[] = {
    { no_anim, no_phys, capsule0_coll }, { no_anim, fall_phys, capsule1_coll }, { no_anim, no_phys, NULL },
    { no_anim, fall_spin_phys, capsule3_coll }, { no_anim, fall_phys, capsule1_coll }, { capsule5_anim, no_phys, NULL },
    { no_anim, no_phys, capsule6_coll },
};
static const s8 kCapsuleDescs[8] = { -1, -1, -1, 0, 0, 1, -1, -1 };
static void capsule_spawned(World *w, Entity *it)   // itCapsule_Logic0_Spawned
{
    CV(it)->opened = 0, CV(it)->exploded = 0;
    capsule_air(w, it);
}
static void capsule_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void capsule_dropped(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 4); }
static void capsule_thrown(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 3); }
static void capsule_let_go(World *w, Entity *it) { melee_item_set_state(w, it, 6); }
// its hit, a hit on it, a clank or a reflect: open, unless it is the explosion
static bool capsule_struck(World *w, Entity *it)
{
    if (IT(it)->msid != 5) capsule_open(w, it);
    return CV(it)->opened != 0;
}
static bool capsule_hit_shield(World *w, Entity *it)
{
    if (IT(it)->msid != 3) return false;
    capsule_open(w, it);
    return CV(it)->opened != 0;
}
static bool shield_bounce(World *w, Entity *it)   // itColl_BounceOffShield: mirrored off the shield's normal
{
    (void)w;
    MeleeItem *m = IT(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    return false;
}
static bool capsule_shield_bounced(World *w, Entity *it)
{
    if (IT(it)->msid == 3 || IT(it)->msid == 4) shield_bounce(w, it);
    return false;
}

// --- the crate (it/kinds/itbox.c it_803F5850): 0 on the floor, 1 falling (its spawn), 2 held, 3 thrown, 4 dropped, 5 let go on a
// slope, 6 the empty crate's explosion, 7 broken open (hidden while its contents fly), 8 Kongo Jungle's barrel ride (not made). It
// breaks (itBox_TryOpen_inline) when a throw lands it or hits a wall, when a drop lands it faster than itBoxAttributes.x1C, when it
// hits, clanks, is reflected or meets a shield, and when the damage it took reaches x14: 1 in (x0 + x4 + x8 + xC) / xC it is empty
// and blows up, else 1, 2 or 3 items come out (weights x0, x4, x8), all one kind 1 in x10 ---------------------------------------------

typedef struct BoxVars {
    s32 opened;    // xDD4 x0
    s32 despawn;   // x4: the frames left once open
} BoxVars;
#define BXV(e) ((BoxVars *)melee_item(e)->vars)

static void box_fall(World *w, Entity *it)   // it_8028655C
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    melee_item_set_state(w, it, 1);
}
static void box_landed(World *w, Entity *it)   // fn_80286480
{
    IT(it)->flags |= MIT_LIFE;
    stop(it);
    melee_item_set_state(w, it, 0);
}

// ref: it_80286248 — the contents: a monster instead (it_8026F6BC), else one kind for all 1 in x10, and 1, 2 or 3 items by x0 / x4 /
// x8 (the coin battle's coins, it_8026F8B4, aren't a mode here)
static void box_contents(World *w, Entity *it, const u8 *sa)
{
    if (drop_monster(w, it)) return;
    bool same = rng_gameplay(w, -1, "item_box_same", (u32)be_s32(sa + 0x10)) == 0;
    s32 w0 = be_s32(sa + 0x0), w1 = be_s32(sa + 0x4), w2 = be_s32(sa + 0x8);
    s32 r = (s32)rng_gameplay(w, -1, "item_box_count", (u32)(w0 + w1 + w2));
    drop_items_ex(w, it, r < w0 ? 1 : r < w0 + w1 ? 2 : 3, same);
}

// ref: it_80286AA4 — empty: hidden, it blows up (it_80272C08: 0x410, sound 0x74, no hitlag from it), intangible, its life stopped
// (it_8026B3A8, it_8026BD24) and set to the explosion's (it_8027518C: ItemCommonData.xF8, quiet, no floor push), stopped, hitting its
// own thrower too (it_80275444), the wind on the fighters' chains (lb_800119DC: 0x78, 1, 0.02, pi/3), state 6
static void box_explode(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    m->flags |= MIT_HIDDEN;
    melee_gfx_at(w, it, 0x410, it->posture.pos, 0.0F, 0.0F);
    melee_sfx_item_play(w, it, 0x74, 0x7F, 0x40);
    m->flags |= MIT_HITLAG_OFF;
    m->intangible = 1;
    m->flags &= ~(u32)MIT_LIFE;
    it->art.life = ItemCommonData_xF8(itco(w));
    m->flags |= MIT_QUIET | MIT_BLAST | MIT_NO_NUDGE;
    SELF(it).x = 0.0F, SELF(it).y = 0.0F;
    BXV(it)->opened = 1;
    BXV(it)->despawn = 40;
    m->flags |= MIT_HITS_OWNER;
    melee_dyn_wind_point(w, it, it->posture.pos, 0x78, 1.0F, 0.02F, 1.0471976F);
    melee_item_set_state(w, it, 6);
}

// ref: it_80286BA0 — open: its sound (0xF6), the camera's small quake, the contents, hidden, intangible, stopped, quiet, 40 frames,
// no life, state 7 (the barrel's it_802886C4 is the same with its own sound and contents)
static void open_common(World *w, Entity *it, s32 sfx, void (*contents)(World *, Entity *, const u8 *), const u8 *sa)
{
    MeleeItem *m = IT(it);
    melee_sfx_item_play(w, it, sfx, 0x7F, 0x40);
    melee_gfx_quake(w, it, MELEE_QK_SMALL);
    contents(w, it, sa);
    m->flags |= MIT_HIDDEN;
    m->intangible = 1;
    SELF(it).x = 0.0F, SELF(it).y = 0.0F;
    m->flags |= MIT_QUIET;
    BXV(it)->opened = 1;
    BXV(it)->despawn = 40;
    m->flags &= ~(u32)MIT_LIFE;
    melee_item_set_state(w, it, 7);
}
static void box_open(World *w, Entity *it, const u8 *sa) { open_common(w, it, 0xF6, box_contents, sa); }

// ref: itBox_TryOpen_inline — the break's effect (0x427), then it_80286340: HSD_Randi(x0 + x4 + x8 + xC) under x0 + x4 + x8 opens it
static void box_break(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    if (!sa) return;
    melee_gfx_at(w, it, 0x427, it->posture.pos, 0.0F, 0.0F);
    s32 full = be_s32(sa + 0x0) + be_s32(sa + 0x4) + be_s32(sa + 0x8);
    if ((s32)rng_gameplay(w, entity_index(w, it), "item_box_open", (u32)(full + be_s32(sa + 0xC))) < full) box_open(w, it, sa);
    else box_explode(w, it);
}

static bool box0_anim(World *w, Entity *it)   // its life's last frame: the puff (it_802787B4(0x421))
{
    if (it->art.life <= 1.0F) melee_gfx_at(w, it, 0x421, it->posture.pos, 0.0F, 0.0F);
    return false;
}
// itBox_UnkMotion0_Coll: it rides the floor (it_80276CB8 turns the model to the floor's slope: presentation, flat here)
static bool box0_coll(World *w, Entity *it) { ground_ride(w, it, box_fall); return false; }
static bool box1_coll(World *w, Entity *it) { air_land(w, it, box_landed); return false; }
// itBox_UnkMotion3_Coll: thrown, the floor (it_8026DA08) or a wall (it_80276308) breaks it; a ceiling takes its rise (it_802763E0)
static bool box3_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (mask & SM_COLL_FLOOR) box_break(w, it);
    else if (mask & SM_COLL_CEIL) {
        if (SELF(it).y > 0.0F) SELF(it).y = 0.0F;
    } else if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) box_break(w, it);
    return false;
}
// itBox_UnkMotion4_Coll: dropped, it breaks landing faster than x1C, else it rests
static bool box4_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (!(mask & SM_COLL_FLOOR)) return false;
    const u8 *sa = special(w, it);
    if (sa && sm_absf(SELF(it).y) > be_f32(sa + 0x1C)) {
        box_break(w, it);
        return false;
    }
    set_ground(it);
    box_landed(w, it);
    return false;
}
static bool box5_coll(World *w, Entity *it) { ground_settle(w, it, box_landed, box_fall); return false; }
static bool box6_anim(World *w, Entity *it) { return capsule5_anim(w, it); }   // it_802751D8
static bool box7_anim(World *w, Entity *it)
{
    (void)w;
    return --BXV(it)->despawn <= 0;
}
static const MeleeItemState kBoxStates[] = {
    { box0_anim, no_phys, box0_coll }, { no_anim, fall_phys, box1_coll }, { no_anim, no_phys, NULL },
    { no_anim, fall_spin_phys, box3_coll }, { no_anim, fall_spin_phys, box4_coll }, { no_anim, no_phys, box5_coll },
    { box6_anim, no_phys, NULL }, { box7_anim, no_phys, NULL },
};
static const s8 kBoxDescs[8] = { -1, -1, -1, 0, 0, 0, 1, 2 };
static void box_spawned(World *w, Entity *it)   // itBox_Logic1_Spawned
{
    IT(it)->flags |= MIT_ECB_FIXED;   // xDCE.b7 = 0
    BXV(it)->opened = 0;
    box_fall(w, it);
}
static void box_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void box_thrown(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 3);
}
static void box_dropped(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 4);
}
// its hit, a clank, a reflect or a shield: it breaks unless open
static bool box_struck(World *w, Entity *it)
{
    if (!BXV(it)->opened) box_break(w, it);
    return false;
}
// itBox_Logic1_DmgReceived: the damage it has taken (xC9C) reaches x14
static bool box_hurt(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    if (!BXV(it)->opened && sa && (f32)IT(it)->dmg_taken >= be_f32(sa + 0x14)) box_break(w, it);
    return false;
}

// --- the barrel (it/kinds/ittaru.c it_803F58E0): 0 on the floor, 1 falling, 2 held, 3 thrown or dropped, 4 rolling slowly (no hitbox),
// 5 rolling, 6 the empty barrel's explosion, 7 broken open. It rolls when a hit under itTaruAttributes.xC damage comes 1 in x8 (or
// pushes it on), down a floor steeper than x14, or when a throw lands it slowly; it breaks on a hard landing (x34), a wall met fast
// (x2C), its own hit, a clank, a reflect, a shield, or xC damage: 1 in (x0 + x4) / x4 it is empty and blows up as the crate does,
// else one item (or a monster) comes out ---------------------------------------------------------------------------------------------------

typedef struct TaruVars {
    s32 opened;    // xDD4 (BoxVars' layout: box_explode serves both)
    s32 despawn;   // xDD8
    f32 tilt;      // xDDC: the model's lean (presentation)
    f32 roll;      // xDE0: the root's roll angle (presentation)
    f32 speed;     // xDE4: the rolling speed along the floor
    Vec3 normal;   // xDE8: the floor's normal (or the wall's, ceiling's it last touched)
} TaruVars;
#define TRV(e) ((TaruVars *)melee_item(e)->vars)
#define TARU_F(sa, off) be_f32((sa) + (off))

static void set_facing(Entity *it, f32 f) { IT(it)->facing = f; it->posture.facing = f < 0.0F ? -1 : 1; }

// ref: it_80276408 — the normal of the last surface the mask names (floor last, so the floor's wins)
static void contact_normal(const Entity *it, u32 mask, Vec3 *n)
{
    if (mask & SM_COLL_LWALL) *n = v3(it->coll.lwall_normal.x, it->coll.lwall_normal.y, 0.0F);
    if (mask & SM_COLL_RWALL) *n = v3(it->coll.rwall_normal.x, it->coll.rwall_normal.y, 0.0F);
    if (mask & SM_COLL_CEIL) *n = v3(it->coll.ceil_normal.x, it->coll.ceil_normal.y, 0.0F);
    if (mask & SM_COLL_FLOOR) *n = v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F);
}

// ref: it_8027236C — the fighter whose hit it took (xCEC) becomes its owner
static void take_hitter(World *w, Entity *it)
{
    s32 src = IT(it)->src;
    if (src >= 0 && src < w->nentities && it->link.owner != entity_handle(w, &w->entities[src])) article_hand_over(w, it, &w->entities[src]);
}

// ref: it_8026F3D4(gobj, NULL, 1, false) after it_8026F6BC (the coin battle's it_8026F8B4 isn't a mode here)
static void taru_contents(World *w, Entity *it, const u8 *sa)
{
    (void)sa;
    if (!drop_monster(w, it)) drop_items(w, it, 1);
}

// ref: it_3F14_Logic2_inline — the break's effect (0x427), then HSD_Randi(x0 + x4) under x0 opens it (it_802886C4: sound 0xFB),
// else it blows up (it_802885C8: the crate's explosion). `why` is the callback that drew (the draws are per call site).
static void taru_break(World *w, Entity *it, const char *why)
{
    const u8 *sa = special(w, it);
    if (!sa || TRV(it)->opened) return;
    melee_gfx_at(w, it, 0x427, it->posture.pos, 0.0F, 0.0F);
    s32 x0 = be_s32(sa + 0x0), x4 = be_s32(sa + 0x4);
    if ((s32)rng_gameplay(w, entity_index(w, it), why, (u32)(x0 + x4)) < x0) open_common(w, it, 0xFB, taru_contents, sa);
    else box_explode(w, it);
}

static void taru_fall(World *w, Entity *it)   // it_80287D0C
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    melee_item_set_state(w, it, 1);
}
// ref: it_802881FC — rolling: the speed along the floor, no life of its own
static void taru_roll_enter(World *w, Entity *it)
{
    SELF(it).x = TRV(it)->speed;
    SELF(it).y = 0.0F;
    IT(it)->flags &= ~(u32)MIT_LIFE;
    IT(it)->flags |= MIT_OWN_LIFE;
    melee_item_set_state(w, it, 5);
}
// ref: it_80287F20 — off the floor while rolling: falling with its hit kept
static void taru_drop(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    IT(it)->flags |= MIT_OWN_LIFE | MIT_DROP_UPDATE;
    melee_item_set_state_ex(w, it, 3, MELEE_ISF_HIT_PRESERVE);
}

// ref: it_802874F0 — on the floor the slope's push (x24 times the normal's x, under x2C) or the friction (x28), the facing turned
// to the speed, under x20, along the floor (the normal's y); the roll angle (presentation)
static void taru_roll_phys(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    TaruVars *v = TRV(it);
    if (!sa) return;
    if (it->situation != SM_AIR) {
        f32 nx = v->normal.x;
        if (sm_absf(nx) > 0.1F) {
            if (sm_absf(v->speed) < TARU_F(sa, 0x2C)) v->speed += nx * TARU_F(sa, 0x24);
        } else {
            f32 fr = TARU_F(sa, 0x28);
            if (sm_absf(v->speed) < fr) v->speed = 0.0F;
            else if (v->speed > 0.0F) v->speed -= fr;
            else v->speed += fr;
        }
        f32 f = IT(it)->facing;
        if ((v->speed > 0.0F && f < 0.0F) || (v->speed < 0.0F && f > 0.0F)) set_facing(it, -f);
        if (sm_absf(v->speed) > TARU_F(sa, 0x20)) v->speed = TARU_F(sa, 0x20) * IT(it)->facing;
        SELF(it).x = v->speed * v->normal.y;
        v->roll = 0.12217305F * sm_absf(v->speed) * -IT(it)->facing + v->roll;
    } else {
        v->roll = 0.10471976F * -IT(it)->facing + v->roll;
    }
    IT(it)->rot.z = v->roll;   // it_80287690: HSD_JObjSetRotationZ(jobj, xDE0)
}
// ref: it_80287690 — the child joint lies on its side (z pi/2) at its lean (x); after a pick-up the game eases it back over
// x18 frames (xDB0): drawn at once here. Presentation.
static bool taru_draw_child(const Entity *it, Vec3 *rot, bool *hidden)
{
    (void)hidden;
    s32 st = melee_citem(it)->msid;
    if (st < 3 || st > 5) return false;   // (only the thrown and rolling states run it: at rest the model's own pose)
    *rot = v3(((const TaruVars *)melee_citem(it)->vars)->tilt, 0.0F, 1.5707964F);
    return true;
}

// ref: itTaru_UnkMotion3_Anim / 4 / 5 — its own life: at 0 the puff (0x421) and gone (the blink: MIT_OWN_LIFE)
static bool taru_life(World *w, Entity *it)
{
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) {
        melee_gfx_at(w, it, 0x421, it->posture.pos, 0.0F, 0.0F);
        return true;
    }
    return false;
}

static bool taru0_anim(World *w, Entity *it) { return box0_anim(w, it); }
// itTaru_UnkMotion0_Coll: it rides the floor; one steeper than x14 starts it rolling down (0.1 a frame)
static bool taru0_coll(World *w, Entity *it)
{
    u32 mask = 0;
    if (!melee_item_collide_ground_mask(w, it, &mask)) {
        set_air(it);
        taru_fall(w, it);
        return false;
    }
    if (it->situation != SM_AIR && (mask & SM_COLL_FLOOR)) {
        const u8 *sa = special(w, it);
        TaruVars *v = TRV(it);
        contact_normal(it, mask, &v->normal);
        // lbVector_AngleXY(normal, up): the normal's angle from straight up
        f32 ang = melee_acosf(v->normal.y / sm_sqrtf(v->normal.x * v->normal.x + v->normal.y * v->normal.y));
        if (sa && ang > TARU_F(sa, 0x14)) {
            set_facing(it, v->normal.x > 0.0F ? 1.0F : -1.0F);
            v->speed = 0.1F * IT(it)->facing;
            taru_roll_enter(w, it);
        }
    }
    return false;
}
// itTaru_UnkMotion1_Coll: falling, a landing (its sound 0x104) under x34 rests it, else it bounces at ItemAttr.x58
static bool taru1_coll(World *w, Entity *it)
{
    if (!(melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR)) return false;
    const u8 *sa = special(w, it);
    const u8 *a = attr(w, it);
    set_ground(it);
    melee_sfx_item_play(w, it, 0x104, 0x7F, 0x40);
    if (sa && sm_absf(SELF(it).y) < TARU_F(sa, 0x34)) {
        stop(it);
        IT(it)->flags |= MIT_LIFE;   // Item_StopAndEnterState: it_8026B390
        melee_item_set_state(w, it, 0);
    } else {
        set_air(it);
        SELF(it).y *= -(a ? ItemAttr_x58(a) : 0.0F);
    }
    return false;
}
// itTaru_UnkMotion3: thrown or dropped, falling and rolling in the air; a hard landing (x34) breaks it, a slow one (under
// ItemAttr.x5C) rolls it on at its speed, else it bounces; a ceiling takes its rise, a wall breaks it
static bool taru3_anim(World *w, Entity *it) { return taru_life(w, it); }
static void taru3_phys(World *w, Entity *it)
{
    const u8 *a = attr(w, it);
    if (a) melee_item_gravity(it, ItemAttr_x10_fall_speed(a), ItemAttr_x14_fall_speed_max(a));   // it_80272860
    taru_roll_phys(w, it);
}
static bool taru3_coll(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    const u8 *a = attr(w, it);
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (!sa || !a) return false;
    if (mask & SM_COLL_FLOOR) {
        set_ground(it);
        melee_sfx_item_play(w, it, 0x104, 0x7F, 0x40);
        if (sm_absf(SELF(it).y) > TARU_F(sa, 0x34)) {
            taru_break(w, it, "item_taru_dealt");
            return false;
        }
        if (sm_absf(SELF(it).y) < ItemAttr_x5c(a)) {
            TRV(it)->speed = IT(it)->facing * sm_absf(SELF(it).x);
            taru_roll_enter(w, it);
        } else {
            set_air(it);
            SELF(it).y *= -ItemAttr_x58(a);
        }
    } else if (mask & SM_COLL_CEIL) {
        if (SELF(it).y > 0.0F) SELF(it).y = 0.0F;
    } else if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) {
        taru_break(w, it, "item_taru_dealt");
    }
    return false;
}
// itTaru_UnkMotion5_Coll (4's too): rolling, off the floor it falls (it_80287F20); a wall turns it back at x30 of its speed, or
// breaks it past x2C
static bool taru5_coll(World *w, Entity *it)
{
    u32 mask = 0;
    if (!melee_item_collide_ground_mask(w, it, &mask)) {
        set_air(it);
        taru_drop(w, it);
        return false;
    }
    const u8 *sa = special(w, it);
    TaruVars *v = TRV(it);
    if (!sa || it->situation == SM_AIR) return false;
    if (mask & SM_COLL_FLOOR) contact_normal(it, mask, &v->normal);
    else v->normal.x = 0.0F;
    if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) {
        if (sm_absf(v->speed) > TARU_F(sa, 0x2C)) {
            taru_break(w, it, "item_taru_dealt");
            return false;
        }
        set_facing(it, -IT(it)->facing);
        v->speed = -(v->speed * TARU_F(sa, 0x30));
        SELF(it).x = v->speed * v->normal.y;
        IT(it)->flags |= MIT_HITS_OWNER;   // it_80275444
    }
    return false;
}
static bool taru5_anim(World *w, Entity *it) { return taru_life(w, it); }   // (xDAC, the script's var, is never 1 for it)
static void taru5_phys(World *w, Entity *it) { taru_roll_phys(w, it); }
// itTaru_UnkMotion4_Phys: past x1C it rolls with its hitbox (5)
static void taru4_phys(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    taru_roll_phys(w, it);
    if (sa && sm_absf(TRV(it)->speed) > TARU_F(sa, 0x1C)) {
        taru_roll_enter(w, it);
        IT(it)->flags |= MIT_HITS_OWNER;
    }
    if (sm_absf(TRV(it)->speed) < 0.01F) IT(it)->flags |= MIT_HITS_OWNER;
}
static const MeleeItemState kTaruStates[] = {
    { taru0_anim, no_phys, taru0_coll }, { no_anim, fall_phys, taru1_coll }, { no_anim, no_phys, NULL },
    { taru3_anim, taru3_phys, taru3_coll }, { taru5_anim, taru4_phys, taru5_coll }, { taru5_anim, taru5_phys, taru5_coll },
    { box6_anim, no_phys, NULL }, { box7_anim, no_phys, NULL },
};
static const s8 kTaruDescs[8] = { -1, -1, -1, 0, -1, 1, 2, 3 };
// ref: it_3F14_Logic2_Spawned: facing left, a fixed ECB, a random lean (HSD_Randf), the floor's normal straight up
static void taru_spawned(World *w, Entity *it)
{
    TaruVars *v = TRV(it);
    set_facing(it, -1.0F);
    IT(it)->flags |= MIT_ECB_FIXED;
    v->opened = 0;
    f32 r = (f32)(rng_gameplay(w, entity_index(w, it), "item_taru_tilt", 0) & 0xFFFFu) / 65536.0F;
    v->tilt = 1.3089969F + 0.34906584F * r;
    v->roll = 0.0F;
    v->speed = 0.0F;
    v->normal = v3(0.0F, 1.0F, 0.0F);
    taru_fall(w, it);
}
static void taru_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void taru_thrown(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    IT(it)->flags |= MIT_OWN_LIFE | MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 3);
}
static void taru_dropped(World *w, Entity *it) { taru_drop(w, it); }
static bool taru_struck(World *w, Entity *it) { taru_break(w, it, "item_taru_dealt"); return false; }
static bool taru_clanked(World *w, Entity *it) { taru_break(w, it, "item_taru_clanked"); return false; }
static bool taru_shielded(World *w, Entity *it) { taru_break(w, it, "item_taru_shield"); return false; }
static bool taru_reflected(World *w, Entity *it) { taru_break(w, it, "item_taru_reflected"); return false; }
// it_3F14_Logic2_DmgReceived: xC damage breaks it; less, resting, 1 in x8 it rolls away from the hit at x10 of the frame's
// damage, and rolling, the hit pushes it on; the hitter owns it
static bool taru_hurt(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    TaruVars *v = TRV(it);
    if (!sa || v->opened) return false;
    if ((f32)m->dmg_taken >= TARU_F(sa, 0xC)) {
        taru_break(w, it, "item_taru_hurt");
    } else if (m->msid == 0) {
        if (rng_gameplay(w, entity_index(w, it), "item_taru_roll", (u32)(s32)TARU_F(sa, 0x8)) == 0) {
            set_facing(it, -m->in_dir);
            v->speed = m->facing * ((f32)m->dmg_frame * TARU_F(sa, 0x10));
            take_hitter(w, it);
            taru_roll_enter(w, it);
        }
    } else if (m->msid == 4 || m->msid == 5) {
        v->speed = (-m->in_dir * ((f32)m->dmg_frame * TARU_F(sa, 0x10))) + v->speed;
        take_hitter(w, it);
        m->flags |= MIT_HITS_OWNER;
    }
    return false;
}

// --- the party ball (it/kinds/itkusudama.c it_803F59F8): 0 on the floor, 1 floating (it opens when its script says), 2 falling (its
// spawn), 3 rising, 4 held, 5 thrown, 6 dropped, 7 the empty ball's explosion, 8 open (its contents come out when its script says).
// A throw landing it or meeting a wall, a drop landing it faster than itKusudamaAttributes.x2C, its own hit, a clank, a shield, a
// reflect or x20 damage taken: 1 in (x0 + x4 + x8 + xC) / xC it blows up, else it rises x1C frames at x18, floats, and opens -------

typedef struct KusudamaVars {
    s32 used;    // xDD4 x0: it rose or blew up (no more hits open it)
    s32 timer;   // xDD8 x4: the rise's frames, then the open state's
} KusudamaVars;
#define KSV(e) ((KusudamaVars *)melee_item(e)->vars)
#define KSA_I(sa, off) be_s32((sa) + (off))
#define KSA_F(sa, off) be_f32((sa) + (off))

static bool kind_on(const World *w, s32 kind);

// ref: it_802897C8 — the model's X rotation eased toward `angle` (mirrored facing left), 5 degrees a frame once 10 away. Presentation.
static void kusudama_ease_x(Entity *it, f32 angle)
{
    MeleeItem *m = IT(it);
    if (angle > (f32)MELEE_PI) angle -= (f32)(2.0 * MELEE_PI);
    if (m->facing == -1.0F) angle *= -1.0F;
    f32 rx = m->rot.x;
    if (sm_absf(rx - angle) > 0.17453292F) angle = rx < angle ? rx + 0.08726646F : rx - 0.08726646F;
    m->rot.x = angle;
}
// ref: it_80289910 — the X rotation set (mirrored facing left)
static void kusudama_set_x(Entity *it, f32 angle)
{
    MeleeItem *m = IT(it);
    if (angle > (f32)MELEE_PI) angle -= (f32)(2.0 * MELEE_PI);
    if (m->facing == -1.0F) angle *= -1.0F;
    m->rot.x = angle;
}
// ref: it_80289A00 — the Y rotation turned back toward +-pi/2 by x28 a frame
static void kusudama_turn_y(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    const u8 *sa = special(w, it);
    f32 step = sa ? KSA_F(sa, 0x28) : 0.0F, ry = m->rot.y;
    if (m->facing == 1.0F) ry = ry > (f32)MELEE_PI_2 + step ? ry - step : (f32)MELEE_PI_2;
    else ry = ry < -(f32)MELEE_PI_2 - step ? ry + step : -(f32)MELEE_PI_2;
    m->rot.y = ry;
}

// ref: it_8028A114 — HSD_Randi(x4 + x0 + x8 + xC) under x4 + x0 + x8: it rises (true), else it blows up
static bool kusudama_draw(World *w, Entity *it, const u8 *sa)
{
    s32 full = KSA_I(sa, 0x4) + KSA_I(sa, 0x0) + KSA_I(sa, 0x8);
    return (s32)rng_gameplay(w, entity_index(w, it), "item_kusudama", (u32)(full + KSA_I(sa, 0xC))) < full;
}

// ref: it_8028A190 (Item_StopAndEnterState(0): stopped, its life on) — on the floor, its X rotation pi/2
static void kusudama_rest(World *w, Entity *it)
{
    stop(it);
    IT(it)->flags |= MIT_LIFE;
    melee_item_set_state(w, it, 0);
    kusudama_set_x(it, (f32)MELEE_PI_2);
}
// ref: it_8028A3CC — falling: no life of its own (it_8026B3A8)
static void kusudama_fall(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    melee_item_set_state(w, it, 2);
    kusudama_set_x(it, (f32)MELEE_PI_2);
}

// ref: it_8028A544 — it rises: (0, x18) for (s32)x1C frames, airborne, hitting its own thrower (it_80275444), shown (it_8026BB20), no
// life, state 3, its Y rotation +-4.694936
static void kusudama_rise(World *w, Entity *it, const u8 *sa)
{
    MeleeItem *m = IT(it);
    SELF(it) = v3(0.0F, KSA_F(sa, 0x18), 0.0F);
    KSV(it)->timer = (s32)KSA_F(sa, 0x1C);
    KSV(it)->used = 1;
    set_air(it);
    m->flags |= MIT_HITS_OWNER;
    m->flags &= ~(u32)(MIT_HIDDEN | MIT_LIFE);
    melee_item_set_state(w, it, 3);
    m->rot.y = m->facing == 1.0F ? 4.694936F : -4.694936F;
}

// ref: it_8028AC74 — empty: hidden, the explosion (it_80272C08: 0x410, sound 0x74, no hitlag from it), intangible, its life stopped
// and set to the explosion's (it_8027518C), stopped, quiet, hitting its own thrower, state 7
static void kusudama_explode(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    m->flags |= MIT_HIDDEN;
    melee_gfx_at(w, it, 0x410, it->posture.pos, 0.0F, 0.0F);
    melee_sfx_item_play(w, it, 0x74, 0x7F, 0x40);
    m->flags |= MIT_HITLAG_OFF;
    m->intangible = 1;
    m->flags &= ~(u32)MIT_LIFE;
    it->art.life = ItemCommonData_xF8(itco(w));
    m->flags |= MIT_QUIET | MIT_BLAST | MIT_NO_NUDGE;
    SELF(it).x = 0.0F, SELF(it).y = 0.0F;
    KSV(it)->used = 1;
    KSV(it)->timer = 40;
    m->flags |= MIT_HITS_OWNER;
    melee_item_set_state(w, it, 7);
}

// ref: itKusudama_UnkMotion5_Coll_inline / it_80289B50 — rise (with its sound 0x126 when `sfx`) or blow up
static void kusudama_break(World *w, Entity *it, bool sfx)
{
    const u8 *sa = special(w, it);
    if (!sa) return;
    if (kusudama_draw(w, it, sa)) {
        if (sfx) melee_sfx_item_play(w, it, 0x126, 0x7F, 0x40);
        kusudama_rise(w, it, sa);
    } else {
        kusudama_explode(w, it);
    }
}

// ref: it_8028AD44 — open: its sound (0xF8), intangible, stopped, quiet, 0x55 frames, no life, state 8
static void kusudama_open(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    melee_sfx_item_play(w, it, 0xF8, 0x7F, 0x40);
    m->intangible = 1;
    SELF(it).x = 0.0F, SELF(it).y = 0.0F;
    m->flags |= MIT_QUIET;
    KSV(it)->used = 1;
    KSV(it)->timer = 0x55;
    m->flags &= ~(u32)MIT_LIFE;
    melee_item_set_state(w, it, 8);
}

// ref: it_80289BE8 inlines — one item of `kind` out of the ball (5 under it), sent off at (s * r - s / 2, s / 2 * r - s / 4)
static Entity *kusudama_spawn(World *w, Entity *it, s32 kind, f32 s)
{
    f32 rx = (f32)(rng_gameplay(w, -1, "item_kusudama_drop", 0) & 0xFFFF) / 65536.0F;
    f32 ry = (f32)(rng_gameplay(w, -1, "item_kusudama_drop", 0) & 0xFFFF) / 65536.0F;
    Vec3 pos = it->posture.pos;
    pos.y -= 5.0F;
    Entity *c = spawn_child(w, kind, it, pos);
    if (c) SELF(c) = v3((s * rx) - (s * 0.5F), ((s * 0.5F) * ry) - (s * 0.25F), 0.0F);   // it_8026F53C(vel, true)
    return c;
}
// ref: itKusudama inline it_80289BE8_spawn_random — a kind from the drop table (it_8026F3AC), then the same
static void kusudama_spawn_random(World *w, Entity *it, f32 s)
{
    s32 kind = melee_itco_pick_drop(w, "item_kind");
    if (kind != -1) kusudama_spawn(w, it, kind, s);
}

// ref: it_80289BE8(x4, x0, x8) — the contents: (the coin battle's coins, it_8026F8B4, aren't a mode here) two draws for a monster's
// speed and the monster (it_8026F6BC); else HSD_Randi(x4 + food + x8): under x4 x14 items of kind x10 (1.4; while it is switched on
// and, a Poke Ball, may come; the rest from the drop table at 1.2), else under food (x0 while Food is switched on) 10 + HSD_Randi(5)
// Foods (1.8), else 3 + HSD_Randi(2) from the drop table (1.2)
static void kusudama_contents(World *w, Entity *it, const u8 *sa)
{
    (void)rng_gameplay(w, -1, "item_kusudama_drop", 0);
    (void)rng_gameplay(w, -1, "item_kusudama_drop", 0);
    if (drop_monster(w, it)) return;
    s32 kw = KSA_I(sa, 0x4), food = kind_on(w, MIT_K_FOODS) ? KSA_I(sa, 0x0) : 0, rnd = KSA_I(sa, 0x8);
    s32 i = (s32)rng_gameplay(w, -1, "item_kusudama_drop", (u32)(kw + food + rnd));
    if (i < kw) {
        s32 kind = KSA_I(sa, 0x10), count = KSA_I(sa, 0x14);
        bool no_ball = count_kind(w, MIT_K_M_BALL) >= (s32)ItemCommonData_xC(itco(w)) || !kind_on(w, MIT_K_M_BALL);   // it_8026C704
        if ((kind == MIT_K_M_BALL && no_ball) || !kind_on(w, kind)) {
            i = (s32)rng_gameplay(w, -1, "item_kusudama_drop", (u32)(food + rnd));
        } else {
            s32 n = 0;
            for (; n < count; n++) {
                if (kind == MIT_K_M_BALL &&
                    (count_kind(w, MIT_K_M_BALL) >= (s32)ItemCommonData_xC(itco(w)) || !kind_on(w, MIT_K_M_BALL)))
                    break;
                kusudama_spawn(w, it, kind, 1.4F);
            }
            for (; n < count; n++) kusudama_spawn_random(w, it, 1.2F);
            return;
        }
    } else {
        i -= kw;
    }
    if (i < food) {
        s32 n = (s32)rng_gameplay(w, -1, "item_kusudama_drop", 5) + 10;
        for (s32 k = 0; k < n; k++) kusudama_spawn(w, it, MIT_K_FOODS, 1.8F);
    } else {
        s32 n = (s32)rng_gameplay(w, -1, "item_kusudama_drop", 2) + 3;
        for (s32 k = 0; k < n; k++) kusudama_spawn_random(w, it, 1.2F);
    }
}

static bool kusudama0_anim(World *w, Entity *it) { (void)w; kusudama_ease_x(it, (f32)MELEE_PI_2); return false; }
static bool kusudama0_coll(World *w, Entity *it) { ground_ride(w, it, kusudama_fall); return false; }
// itKusudama_UnkMotion1_Anim: its script's var 2 at 1 plays one of two sounds (HSD_Randi(2)); var 1 opens it
static bool kusudama1_anim(World *w, Entity *it)
{
    if (it->sm.script_flags[2] == 1) {
        it->sm.script_flags[2] = 2;
        bool b = rng_gameplay(w, entity_index(w, it), "item_kusudama_sfx", 2) != 0;
        melee_sfx_item_play(w, it, b ? 0x127 : 0x128, 0x7F, 0x40);
    }
    if (it->sm.script_flags[1] != 0) kusudama_open(w, it);
    kusudama_ease_x(it, 0.0F);
    kusudama_turn_y(w, it);
    return false;
}
// it_8026DA08: the air collision, nothing done with it
static bool kusudama_float_coll(World *w, Entity *it) { (void)melee_item_collide_air_ex(w, it, 0); return false; }
static bool kusudama2_anim(World *w, Entity *it) { (void)w; kusudama_ease_x(it, (f32)MELEE_PI_2); return false; }
static bool kusudama2_coll(World *w, Entity *it) { air_land(w, it, kusudama_rest); return false; }
// ref: itKusudama_UnkMotion3_inline — the rise's end: stopped, 90 frames, (xDD1.b1: an airborne item rides the stage's wind,
// grLib_801C9E60: no stage here has one), no life, state 1 with its Y rotation kept
static void kusudama_float(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    stop(it);
    KSV(it)->timer = 0x5A;
    m->flags &= ~(u32)MIT_LIFE;
    f32 ry = m->rot.y;
    melee_item_set_state(w, it, 1);
    m->rot.y = ry;
}
static bool kusudama3_anim(World *w, Entity *it)
{
    if (--KSV(it)->timer <= 0) kusudama_float(w, it);
    kusudama_ease_x(it, 0.0F);
    kusudama_turn_y(w, it);
    return false;
}
static bool kusudama3_coll(World *w, Entity *it)
{
    if (melee_item_collide_air_ex(w, it, 0) & SM_COLL_CEIL) kusudama_float(w, it);   // (env_flags & 0x6000)
    return false;
}
// itKusudama_UnkMotion5_Coll: thrown, the floor or a wall breaks it (rise with the sound, or blow up); a ceiling takes its rise
static bool kusudama5_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (mask & SM_COLL_FLOOR) kusudama_break(w, it, true);
    else if (mask & SM_COLL_CEIL) {
        if (SELF(it).y > 0.0F) SELF(it).y = 0.0F;
    } else if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) kusudama_break(w, it, true);
    return false;
}
// itKusudama_UnkMotion6_Coll: dropped, landing faster than x2C breaks it, else it rests with its X rotation pi/2
static bool kusudama6_coll(World *w, Entity *it)
{
    if (!(melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR)) return false;
    const u8 *sa = special(w, it);
    if (sa && sm_absf(SELF(it).y) > KSA_F(sa, 0x2C)) {
        kusudama_break(w, it, true);
        return false;
    }
    set_ground(it);
    stop(it);
    IT(it)->flags |= MIT_LIFE;
    melee_item_set_state(w, it, 0);
    kusudama_set_x(it, (f32)MELEE_PI_2);
    return false;
}
static bool kusudama7_anim(World *w, Entity *it) { return capsule5_anim(w, it); }   // it_802751D8
// itKusudama_UnkMotion8_Anim: its script's var 0 lets the contents out, with two effects 0x433 (on its joints 3 and 5: placed at
// the ball here, divergence melee.kusudama.open-effect-joints); gone after x4 frames
static bool kusudama8_anim(World *w, Entity *it)
{
    if (it->sm.script_flags[0] != 0) {
        it->sm.script_flags[0] = 0;
        const u8 *sa = special(w, it);
        if (sa) kusudama_contents(w, it, sa);
        melee_gfx_at(w, it, 0x433, it->posture.pos, 0.0F, 0.0F);
        melee_gfx_at(w, it, 0x433, it->posture.pos, 0.0F, 0.0F);
    }
    return --KSV(it)->timer <= 0;
}
static const MeleeItemState kKusudamaStates[] = {
    { kusudama0_anim, no_phys, kusudama0_coll }, { kusudama1_anim, no_phys, kusudama_float_coll },
    { kusudama2_anim, fall_phys, kusudama2_coll }, { kusudama3_anim, no_phys, kusudama3_coll }, { no_anim, no_phys, NULL },
    { no_anim, fall_spin_phys, kusudama5_coll }, { no_anim, fall_spin_phys, kusudama6_coll }, { kusudama7_anim, no_phys, NULL },
    { kusudama8_anim, no_phys, NULL },
};
static const s8 kKusudamaDescs[9] = { -1, 0, -1, 1, -1, 2, 2, 3, 4 };
static void kusudama_spawned(World *w, Entity *it)   // itKusudama_Logic4_Spawned
{
    IT(it)->flags |= MIT_ECB_FIXED;   // xDCE.b7 = 0
    for (int i = 0; i < 3; i++) it->sm.script_flags[i] = 0;   // xDAC .. xDB4
    KSV(it)->used = 0;
    kusudama_fall(w, it);
}
static void kusudama_picked(World *w, Entity *it) { melee_item_set_state(w, it, 4); }
static void kusudama_thrown(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 5);
}
static void kusudama_dropped(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_LIFE;
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 6);
}
// its hit (no sound), a clank, a shield or a reflect (it_80289B50(0)): rise or blow up, once
static bool kusudama_struck(World *w, Entity *it)
{
    if (!KSV(it)->used) kusudama_break(w, it, false);
    return false;
}
// itKusudama_Logic4_DmgReceived: the damage it has taken (xC9C) reaches x20
static bool kusudama_hurt(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    if (!KSV(it)->used && sa && (f32)IT(it)->dmg_taken >= KSA_F(sa, 0x20)) kusudama_break(w, it, false);
    return false;
}

// --- the swung items (it/kinds/itsword.c it_803F5800, itbat.c it_803F57B0): 0 on the floor, 1 falling (its spawn, up at its special
// attributes' xC), 2 held, 3 thrown or dropped, 4 let go. Their hits are their holder's swing scripts' (melee_helditem.c); the Beam
// Sword's blade length and glow (its xDD4 scales on joints 3 and 6, set by the scripts' SWORD_ITEM) are presentation, not kept -----

static void swung_rest(World *w, Entity *it)   // it_80284974 / it_80285424 (inlineA0)
{
    stop(it);
    IT(it)->lands = 0;
    melee_item_set_state(w, it, 0);
}
static void swung_fall(World *w, Entity *it)   // it_802849F0 / it_802855F8 (inlineB0)
{
    melee_item_set_state(w, it, 1);
    IT(it)->lands = 0;
}
static bool swung0_coll(World *w, Entity *it) { ground_ride(w, it, swung_fall); return false; }
static bool swung1_coll(World *w, Entity *it) { air_land(w, it, swung_rest); return false; }
static bool swung4_coll(World *w, Entity *it) { ground_settle(w, it, swung_rest, swung_fall); return false; }
static const MeleeItemState kSwungStates[] = {
    { no_anim, no_phys, swung0_coll }, { no_anim, fall_spin_phys, swung1_coll }, { no_anim, no_phys, NULL },
    { no_anim, fall_spin_phys, swung1_coll }, { no_anim, no_phys, swung4_coll },
};
static const s8 kSwordDescs[5] = { 0, 0, 0, 1, 0 };
static const s8 kBatDescs[5] = { -1, -1, -1, 0, -1 };
static void swung_spawned(World *w, Entity *it)   // itBat_Logic11_Spawned / itSword_Logic12_Spawned
{
    const u8 *sa = special(w, it);
    IT(it)->flags |= MIT_LIFE;   // it_8026B390
    SELF(it) = v3(0.0F, sa ? be_f32(sa + 0xC) : 0.0F, 0.0F);
    swung_fall(w, it);
}
static void swung_picked(World *w, Entity *it)
{
    melee_item_set_state(w, it, 2);
    IT(it)->lands = 0;
}
static void swung_released(World *w, Entity *it)   // dropped or thrown: its life on, state 3
{
    IT(it)->flags |= MIT_LIFE | MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 3);
}
static void swung_air(World *w, Entity *it) { melee_item_set_state(w, it, 4); }
static bool swung_dealt(World *w, Entity *it)
{
    if (IT(it)->msid == 3) melee_item_bounce_off_victim(w, it);   // itColl_BounceOffVictim
    return false;
}
static bool swung_bounce(World *w, Entity *it) { melee_item_bounce_off_victim(w, it); return false; }
// ref: it_80273030 — reflected: turned round at its speed scale (xC70), its life back to half
static bool swung_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = IT(it);
    SELF(it).x = -SELF(it).x * it->art.speed_mul;
    SELF(it).y = -SELF(it).y * it->art.speed_mul;
    set_facing(it, -m->facing);
    it->art.life = m->halflife;
    return false;
}
// ref: itColl_BounceOffShield — mirrored off the shield's normal, facing by its new speed
static bool swung_shield_bounced(World *w, Entity *it)
{
    shield_bounce(w, it);
    MeleeItem *m = IT(it);
    if (!(sm_absf(SELF(it).x) < 0.00001F) || m->facing == 0.0F) set_facing(it, SELF(it).x >= 0.0F ? 1.0F : -1.0F);
    return false;
}

// --- the fan (it/kinds/itharisen.c it_803F5FF0): 0 on the floor, 1 falling (its spawn), 2 held, 3 .. 6 held and opening (the jab's,
// the tilt's and dash's, the smash's, the close: its swings' scripts ask for them through the fighter's cmd_vars, melee_helditem.c),
// 7 thrown, 8 dropped, 9 let go. A swing that hits grows it to its special attributes' x0 x its scale for ftCommonData.x5A0 frames
// (presentation: the fighter's hits are on the fighter's own bones). A dropped fan with no ammo (it never has any) ends on landing.

#define H(e) (&melee_ext(e)->h)
#define CH(e) (&melee_cext(e)->h)

typedef struct FanVars {
    f32 scl;   // Item.scl: the root's scale it_802927E8 sets (0: ItemAttr.x60's)
} FanVars;
#define FV(e) ((FanVars *)melee_item(e)->vars)

static void fan_scale(World *w, Entity *it)   // Item_8026849C on Item.scl
{
    const MeleeArticle *ar = melee_item_article(w, it);
    f32 s = FV(it)->scl != 0.0F ? FV(it)->scl : ar ? ar->scl : 1.0F;
    IT(it)->scale = v3(s, s, s);
}
static void fan_rest(World *w, Entity *it)   // it_8029287C
{
    IT(it)->flags |= MIT_LIFE;   // it_8026B390
    stop(it);
    melee_item_set_state(w, it, 0);
}
static void fan_fall(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_8029290C
static bool fan0_coll(World *w, Entity *it) { ground_ride(w, it, fan_fall); return false; }
static bool fan1_coll(World *w, Entity *it) { air_land(w, it, fan_rest); return false; }
// ref: itHarisen_UnkMotion8_Coll — with ammo (Item.xD4C, the fan's is 0) it lands; without, its landing (it_8026DF34) ends it
static bool fan8_coll(World *w, Entity *it) { return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0; }
static bool fan9_coll(World *w, Entity *it) { ground_settle(w, it, fan_rest, fan_fall); return false; }
static const MeleeItemState kFanStates[] = {
    { no_anim, no_phys, fan0_coll }, { no_anim, fall_phys, fan1_coll }, { no_anim, no_phys, NULL }, { no_anim, no_phys, NULL },
    { no_anim, no_phys, NULL }, { no_anim, no_phys, NULL }, { no_anim, no_phys, NULL }, { no_anim, fall_spin_phys, fan1_coll },
    { no_anim, fall_spin_phys, fan8_coll }, { no_anim, no_phys, fan9_coll },
};
static const s8 kFanDescs[10] = { -1, -1, -1, 0, 1, 2, 3, 4, 4, -1 };
static void fan_spawned(World *w, Entity *it) { fan_fall(w, it); }   // itHarisen_Logic24_Spawned
static void fan_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void fan_thrown(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 7); }
static void fan_dropped(World *w, Entity *it)   // itHarisen_Logic24_Dropped
{
    IT(it)->anim_rate = 1.0F;
    FV(it)->scl = 0.0F;
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 8);
}
static void fan_air(World *w, Entity *it) { melee_item_set_state(w, it, 9); }
static bool fan_dealt(World *w, Entity *it)
{
    if (IT(it)->msid == 7 || IT(it)->msid == 8) melee_item_bounce_off_victim(w, it);   // itColl_BounceOffVictim
    return false;
}

// ref: it_80292998 / it_802929C8 / it_802929F8 / it_80292A28 — the held fan's opening (3 .. 5 at the swing's rate, 6 the close at 1)
void melee_itco_fan_open(World *w, Entity *it, s32 state, f32 rate)
{
    if (!it || it->art.kind != MIT_K_HARISEN) return;
    IT(it)->anim_rate = rate;
    melee_item_set_state(w, it, state);
    fan_scale(w, it);
}
// ref: it_802927E8 — a swing's hit grows it; it_8029282C — back to its own scale
void melee_itco_fan_grow(World *w, Entity *it, bool grow)
{
    if (!it || it->art.kind != MIT_K_HARISEN) return;
    const u8 *sa = special(w, it);
    const MeleeArticle *ar = melee_item_article(w, it);
    FV(it)->scl = grow && sa && ar ? be_f32(sa) * ar->scl : 0.0F;
    fan_scale(w, it);
}

// --- the Star Rod and the Lip's Stick (it/kinds/itstarrod.c it_803F5F90, itlipstick.c it_803F6310): 0 on the floor, 1 falling (its
// spawn), 2 held, 3 thrown, 4 dropped, 5 let go. Each swing may shoot (melee_itco_shot_acc): a star (itstarrodstar.c) or a spore
// (itlipstickspore.c) while it has ammo (Item.xD4C, its special attributes' x0). Thrown or dropped with none left, it ends on landing.

typedef struct ShotVars {
    s32 ammo;   // Item.xD4C
    s32 armed;  // Item.xDAC_itcmd_var0 (the Lip's Stick: held since its spawn, a thrown one's first contact sheds a spore)
} ShotVars;
#define SV(e) ((ShotVars *)melee_item(e)->vars)

static void rod_rest(World *w, Entity *it)   // it_802923F8 / it_802957AC
{
    IT(it)->flags |= MIT_LIFE;   // it_8026B390
    stop(it);
    melee_item_set_state(w, it, 0);
}
static void rod_fall(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_80292488 / it_8029583C
static bool rod0_coll(World *w, Entity *it) { ground_ride(w, it, rod_fall); return false; }
static bool rod1_coll(World *w, Entity *it) { air_land(w, it, rod_rest); return false; }
// ref: itStarrod_UnkMotion3_Coll / UnkMotion4_Coll, itLipstick_UnkMotion4_Coll — with ammo it lands; empty, its landing ends it
static bool rod3_coll(World *w, Entity *it)
{
    if (SV(it)->ammo != 0) {
        air_land(w, it, rod_rest);
        return false;
    }
    return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0;   // it_8026DF34
}
static bool rod5_coll(World *w, Entity *it) { ground_settle(w, it, rod_rest, rod_fall); return false; }
static const MeleeItemState kRodStates[] = {
    { no_anim, no_phys, rod0_coll }, { no_anim, fall_phys, rod1_coll }, { no_anim, no_phys, NULL },
    { no_anim, fall_spin_phys, rod3_coll }, { no_anim, fall_spin_phys, rod3_coll }, { no_anim, no_phys, rod5_coll },
};
static const s8 kRodDescs[6] = { -1, -1, -1, 0, 0, -1 };
static void rod_spawned(World *w, Entity *it)   // itStarRod_Logic22_Spawned / itLipstick_Logic23_Spawned
{
    const u8 *sa = special(w, it);
    SV(it)->ammo = sa ? be_s32(sa) : 0;
    SV(it)->armed = 0;
    rod_fall(w, it);
}
static void rod_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void rod_thrown(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 3); }
static void rod_dropped(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 4); }
static void rod_air(World *w, Entity *it) { melee_item_set_state(w, it, 5); }
static bool rod_dealt(World *w, Entity *it)
{
    if (IT(it)->msid == 3 || IT(it)->msid == 4) melee_item_bounce_off_victim(w, it);   // itColl_BounceOffVictim
    return false;
}

// the Lip's Stick: its held state arms it (itLipstick_UnkMotion2_Anim); thrown with ammo, its first contact sheds a burst spore
// (it_8029A218) and bounces (it_80276FC4); on a floor slow enough it rests (it_8026DBC8)
static Entity *spore_spawn(World *w, Entity *owner, Vec3 pos, f32 facing, s32 kind, bool burst);
static bool lip2_anim(World *w, Entity *it) { (void)w; SV(it)->armed = 1; return false; }
static bool lip3_coll(World *w, Entity *it)   // itLipstick_UnkMotion3_Coll
{
    if (SV(it)->ammo == 0) return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0;   // it_8026DF34
    u32 mask = melee_item_collide_air_ex(w, it, 0);   // it_8026DAA8
    if (!mask) return false;
    if (SV(it)->armed) {
        Entity *owner = world_entity(w, it->link.owner);
        spore_spawn(w, owner, it->posture.pos, IT(it)->facing, 0, true);
        SV(it)->armed = 0;
    }
    bounce(w, it, mask);
    if ((mask & SM_COLL_FLOOR) && !land_breaks(w, it) && land_slow(w, it)) {
        hitbox_clear_all(&it->hit);   // it_802725D4
        land_ground(w, it);
        rod_rest(w, it);
    }
    return false;
}
static const MeleeItemState kLipStates[] = {
    { no_anim, no_phys, rod0_coll }, { no_anim, fall_phys, rod1_coll }, { lip2_anim, no_phys, NULL },
    { no_anim, fall_spin_phys, lip3_coll }, { no_anim, fall_spin_phys, rod3_coll }, { no_anim, no_phys, rod5_coll },
};
static const s8 kLipDescs[6] = { 0, 0, 0, 1, 1, 0 };

// --- the Star Rod's star (it/kinds/itstarrodstar.c it_803F6530): one state, flying level at its special attributes' x0 times x4
// (x8 the smash's big one) for xC (x10) frames, turning about z (x1C a frame); any contact with the stage, a hit, a clank, a shield or an
// absorb ends it --------------------------------------------------------------------------------------------------------------------

typedef struct StarVars {
    s32 big;    // xDD4: the shot's kind (the holder's cmd_vars[1])
    f32 turn;   // xDD8: its z turn a frame
} StarVars;
#define STV(e) ((StarVars *)melee_item(e)->vars)

// ref: itStarrodstar_UnkMotion0_Anim — its own life (it_8026B3A8 stopped the common one); the turn is the root's (HSD_JObjAddRotationZ)
static bool star0_anim(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) return true;
    IT(it)->rot.z += STV(it)->turn;
    return false;
}
// ref: it_8026DFB0 — any contact ends it (destroy_type 1)
static bool shot_coll(World *w, Entity *it) { return melee_item_collide_air_ex(w, it, 0) != 0; }
static const MeleeItemState kStarStates[] = { { star0_anim, no_phys, shot_coll } };
static bool shot_ends(World *w, Entity *it) { (void)w, (void)it; return true; }
// ref: itStarRodStar_Logic36_Reflected / ShieldBounced — turned round (it_80273030) or mirrored, the root along its new speed
static bool star_reflected(World *w, Entity *it)
{
    swung_reflected(w, it);
    IT(it)->rot.z = melee_atan2f(SELF(it).y, SELF(it).x);
    return false;
}
static bool star_shield_bounced(World *w, Entity *it)
{
    shield_bounce(w, it);
    IT(it)->rot.z = melee_atan2f(SELF(it).y, SELF(it).x);
    return false;
}

// the spawn of a fighter's shot (Item_InitSpawnPositionFromParent + Item_InitSpawnCommonFields(.., true)): at `pos` (z 0), collided
// there from the fighter's ECB centre (it_8026BB68, SpawnItem.x44_flag.b0); the common life off (it_8026B3A8), the spin stopped
// (it_80274740) and its ECB fixed (xDCE.b7 cleared)
static Entity *shot_spawn(World *w, s32 kind, Entity *owner, Vec3 pos, f32 facing)
{
    pos.z = 0.0F;
    Entity *it = melee_item_spawn_common(w, kind, owner, pos, v3(0.0F, 0.0F, 0.0F), facing, false);
    if (!it) return NULL;
    if (owner)
        melee_item_initial_collision(w, it, v3(owner->posture.pos.x, owner->posture.pos.y + 0.5F * (owner->coll.diamond.top + owner->coll.diamond.bottom),
                                               owner->posture.pos.z));
    MeleeItem *m = IT(it);
    m->flags &= ~(u32)MIT_LIFE;
    m->flags |= MIT_ECB_FIXED;
    m->spin_speed = 0.0F;
    m->spin = 0.0F;
    return it;
}

// ref: itstarrodstar.c:it_802988E4 -> it_802989C8
static Entity *star_spawn(World *w, Entity *owner, Vec3 pos, f32 facing, s32 big)
{
    Entity *it = shot_spawn(w, MIT_K_STARROD_STAR, owner, pos, facing);
    if (!it) return NULL;
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    STV(it)->big = big;
    melee_item_set_state(w, it, 0);
    if (!sa) return it;
    f32 speed = be_f32(sa + (big ? 0x8 : 0x4));
    melee_item_set_lifetime(w, it, be_f32(sa + (big ? 0x10 : 0xC)));
    SELF(it).x = m->facing * (be_f32(sa) * speed);
    if (it->hit.hb[0].state != SM_HB_OFF) melee_item_set_hitbox_damage(w, it, &it->hit.hb[0], (u32)be_s32(sa + (big ? 0x18 : 0x14)));
    STV(it)->turn = be_f32(sa + 0x1C) * m->facing;
    return it;
}

// --- the Lip's Stick's spore (it/kinds/itlipstickspore.c it_803F6680): 0 the shot (its kind 0 the smash's: x8 for x10 frames; 1 the
// tilt's: x4 for xC frames; 2 standing still for xC frames), slowing to a stop over its life; 1 the burst a thrown Lip's Stick sheds
// (5 frames, still). Its hits are the flower's element (HitElement_Lipstick: melee_hit.c) ---------------------------------------------

typedef struct SporeVars {
    s32 kind;   // xDD4
    f32 slow;   // xDD8: its speed lost a frame
} SporeVars;
#define SPV(e) ((SporeVars *)melee_item(e)->vars)

// ref: it_80273130 — a fighter's item's own life
static bool own_life(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}
static void spore0_phys(World *w, Entity *it)   // itLipstickspore_UnkMotion0_Phys
{
    (void)w;
    f32 *vx = &SELF(it).x, s = SPV(it)->slow;
    if (*vx == 0.0F || s == 0.0F) return;
    if (*vx > 0.0F) *vx -= s;
    else *vx += s;
    if (sm_absf(*vx) < s) *vx = 0.0F;
}
static void spore1_phys(World *w, Entity *it) { (void)w; stop(it); }
static bool spore1_coll(World *w, Entity *it) { (void)w, (void)it; return false; }
static const MeleeItemState kSporeStates[] = { { own_life, spore0_phys, shot_coll }, { own_life, spore1_phys, spore1_coll } };
static const s8 kSporeDescs[2] = { 0, 1 };
static bool spore_shield_bounced(World *w, Entity *it) { shield_bounce(w, it); return false; }

// ref: it_8029A114 -> it_8029A31C (a shot) / it_8029A218 -> it_8029A498 (the burst); its effect 0x440 / 0x441 at the spawn
static Entity *spore_spawn(World *w, Entity *owner, Vec3 pos, f32 facing, s32 kind, bool burst)
{
    Entity *it = shot_spawn(w, MIT_K_LIPSTICK_SPORE, owner, pos, facing);
    if (!it) return NULL;
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    SPV(it)->kind = kind;
    if (burst) {
        melee_item_set_lifetime(w, it, 5.0F);
        melee_item_set_state(w, it, 1);
    } else {
        melee_item_set_state(w, it, 0);
        if (sa) {
            f32 life = be_f32(sa + (kind == 0 ? 0x10 : 0xC));
            melee_item_set_lifetime(w, it, life);
            SELF(it).x = kind == 2 ? 0.0F : m->facing * (be_f32(sa) * be_f32(sa + (kind == 0 ? 0x8 : 0x4)));
            SPV(it)->slow = kind == 2 ? 0.0F : sm_absf(SELF(it).x / life);
            if (it->hit.hb[0].state != SM_HB_OFF)
                melee_item_set_hitbox_damage(w, it, &it->hit.hb[0], (u32)be_s32(sa + (kind == 0 ? 0x18 : 0x14)));
        }
    }
    melee_gfx_at(w, it, burst ? 0x441 : 0x440, pos, facing, 0.0F);   // (at the place asked for, its z kept)
    return it;
}

// --- the Ray Gun (it/kinds/itlgun.c it_803F5CC8): 0 on the floor, 1 falling (its spawn), 2 held, 3 held and shooting (ItLGunVars
// timer frames, then 2), 4 thrown or dropped, 5 let go. Its holder's LGunShoot fires a ray (itlgunray.c) while it has ammo (Item.xD4C,
// its special attributes' x0); thrown, dropped or falling with none left, its landing ends it -------------------------------------

typedef struct LGunVars {
    s32 ammo;    // Item.xD4C (at the shooters' common place: melee_itco_empty)
    s32 timer;   // xDD4: the shooting pose's frames left
} LGunVars;
#define LGV(e) ((LGunVars *)melee_item(e)->vars)

static void lgun_rest(World *w, Entity *it) { rod_rest(w, it); }   // it_8028E7D8 (Item_StopAndEnterState(0))
static void lgun_fall(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_8028E860
static bool lgun0_coll(World *w, Entity *it) { ground_ride(w, it, lgun_fall); return false; }
// ref: itLgun_UnkMotion4_Coll (states 1 and 4) — with ammo it lands; empty, its landing ends it
static bool lgun4_coll(World *w, Entity *it)
{
    if (LGV(it)->ammo != 0) {
        air_land(w, it, lgun_rest);
        return false;
    }
    return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0;   // it_8026DF34
}
// ref: itLgun_UnkMotion3_Anim — the shooting pose's timer, then held again
static bool lgun3_anim(World *w, Entity *it)
{
    if (--LGV(it)->timer <= 0) melee_item_set_state(w, it, 2);
    return false;
}
static bool lgun5_coll(World *w, Entity *it) { ground_settle(w, it, lgun_rest, lgun_fall); return false; }
static const MeleeItemState kLGunStates[] = {
    { no_anim, no_phys, lgun0_coll }, { no_anim, fall_phys, lgun4_coll }, { no_anim, no_phys, NULL },
    { lgun3_anim, no_phys, NULL }, { no_anim, fall_spin_phys, lgun4_coll }, { no_anim, no_phys, lgun5_coll },
};
static const s8 kLGunDescs[6] = { -1, -1, -1, 0, 1, -1 };
static void lgun_spawned(World *w, Entity *it)   // itLGun_Logic16_Spawned
{
    const u8 *sa = special(w, it);
    LGV(it)->ammo = sa ? be_s32(sa) : 0;
    LGV(it)->timer = 0;
    lgun_fall(w, it);
}
static void lgun_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void lgun_released(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 4); }
static void lgun_air(World *w, Entity *it) { melee_item_set_state(w, it, 5); }
static bool lgun_bounce(World *w, Entity *it) { melee_item_bounce_off_victim(w, it); return false; }

// --- the Ray Gun's shot (it/kinds/itlgunray.c it_803F64F8, It_Kind_L_Gun_Ray): a ray as Fox's laser (itRay_ItemVars), level at its
// special attributes' x0 for x4 frames, its length growing by x0 / 7 a frame up to x8. A hit, a clank, a shield or an absorb ends it;
// through the stage it ends the next frame -----------------------------------------------------------------------------------------

static bool ray0_anim(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    return melee_ray_anim(w, it, sa ? be_f32(sa + 8) : 3.0F, 7.0F);
}
static const MeleeItemState kRayStates[] = { { ray0_anim, melee_ray_phys, melee_ray_coll } };
// ref: itLGunRay_Logic35_Reflected — turned round, its speed times the reflector's (xC70), its length from nothing again
static bool ray_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = IT(it);
    set_facing(it, -m->facing);
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    f32 *v = (f32 *)m->vars;   // itRay_ItemVars: scale, angle, speed
    v[2] *= it->art.speed_mul;
    v[0] = 1e-3F;              // Item_ResetRayAfterReflection
    m->scale.z = 1e-3F;
    v[1] += (f32)MELEE_PI;
    while (v[1] < 0.0F) v[1] += (f32)(2.0 * MELEE_PI);
    while (v[1] > (f32)(2.0 * MELEE_PI)) v[1] -= (f32)(2.0 * MELEE_PI);
    return false;
}

// ref: itlgunray.c:it_80298168 -> it_802982AC: at `pos` (collided there from the holder's ECB centre), its life its own (x4), angle 0
// or pi by its facing
static Entity *ray_spawn(World *w, Entity *owner, Vec3 pos, f32 facing)
{
    Entity *it = shot_spawn(w, MIT_K_L_GUN_RAY, owner, pos, facing);
    if (!it) return NULL;
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    melee_item_set_lifetime(w, it, sa ? be_f32(sa + 4) : 80.0F);
    melee_item_set_state(w, it, 0);
    f32 *v = (f32 *)m->vars;
    f32 speed = sa ? be_f32(sa) : 5.0F;
    v[0] = 0.0F;
    v[1] = m->facing == 1.0F ? 0.0F : (f32)MELEE_PI;
    v[2] = speed;
    *(Vec3 *)&v[3] = it->posture.pos;
    SELF(it).x = speed * m->facing;
    return it;
}

// --- the Super Scope (it/kinds/itsscope.c it_803F5F40): 0 on the floor, 1 falling (its spawn), 2 held, 3 thrown or dropped, 4 let go.
// Its holder's ItemScope states (melee_helditem.c) spend its ammo (Item.xD4C, its special attributes' x0) by the shot's charge level
// (x4 .. x8: the cost table xC[level]) and fire its beam (itsscopebeam.c); thrown, dropped or falling empty, its landing ends it ----------

#define SSV(e) ((s32 *)melee_item(e)->vars)   // [0]: the ammo (Item.xD4C, at the shooters' common place: melee_itco_empty)
static void sscope_rest(World *w, Entity *it) { rod_rest(w, it); }   // it_80292030 (Item_StopAndEnterState(0))
static void sscope_fall(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_802920B8
static bool sscope0_coll(World *w, Entity *it) { ground_ride(w, it, sscope_fall); return false; }
// ref: itSscope_UnkMotion3_Coll (states 1 and 3) — with ammo it lands; empty, its landing ends it
static bool sscope3_coll(World *w, Entity *it)
{
    if (SSV(it)[0] != 0) {
        air_land(w, it, sscope_rest);
        return false;
    }
    return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0;   // it_8026DF34
}
static bool sscope4_coll(World *w, Entity *it) { ground_settle(w, it, sscope_rest, sscope_fall); return false; }
static const MeleeItemState kSScopeStates[] = {
    { no_anim, no_phys, sscope0_coll }, { no_anim, fall_phys, sscope3_coll }, { no_anim, no_phys, NULL },
    { no_anim, fall_spin_phys, sscope3_coll }, { no_anim, no_phys, sscope4_coll },
};
static const s8 kSScopeDescs[5] = { -1, -1, -1, 0, -1 };
static void sscope_spawned(World *w, Entity *it)   // itSScope_Logic21_Spawned
{
    const u8 *sa = special(w, it);
    SSV(it)[0] = sa ? be_s32(sa) : 0;
    sscope_fall(w, it);
}
static void sscope_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void sscope_released(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 3); }
static void sscope_air(World *w, Entity *it) { melee_item_set_state(w, it, 4); }

// ref: itsscope.c:it_80291CF4 — the charge level of `frames` held: 0 up to x4, then a level every 8 frames below x8 * 8, then 9
s32 melee_itco_scope_level_raw(const World *w, const Entity *it, s32 frames)
{
    const u8 *sa = it ? special(w, it) : NULL;
    if (!sa || frames <= be_s32(sa + 4)) return 0;
    if (frames < be_s32(sa + 8) * 8) return frames / 8;
    return 9;
}
// ref: it_80291D38 — a level's cost (the float table xC[], truncated)
static s32 scope_cost(const World *w, const Entity *it, s32 level)
{
    const u8 *sa = special(w, it);
    return sa && level >= 0 && level <= 9 ? (s32)be_f32(sa + 0xC + 4u * (u32)level) : 0;
}
// ref: it_80291DAC — the level that `frames` fires, lowered to what the ammo left pays for; -1 empty
s32 melee_itco_scope_level(const World *w, const Entity *it, s32 frames)
{
    if (!it || it->art.kind != MIT_K_S_SCOPE) return -1;
    s32 ammo = SSV((Entity *)it)[0];
    if (ammo <= 0) return -1;
    s32 level = melee_itco_scope_level_raw(w, it, frames);
    if (ammo - scope_cost(w, it, level) >= 0) return level;
    for (; level > 0; level--) {
        s32 left = ammo - scope_cost(w, it, level);
        if (left == 0) return level;
        if (left > 0) return level + 1;
    }
    return 0;   // (the game falls off its loop here: level 0's cost is never above any ammo it fires with)
}
// ref: it_80291F14 — the level's cost spent
void melee_itco_scope_spend(const World *w, Entity *it, s32 level)
{
    if (!it || it->art.kind != MIT_K_S_SCOPE) return;
    s32 *ammo = &SSV(it)[0];
    *ammo -= scope_cost(w, it, level);
    if (*ammo < 0) *ammo = 0;
}
// ref: it_80291CCC — the muzzle in the hand's frame (special attributes x34)
Vec3 melee_itco_scope_muzzle(const World *w, const Entity *it)
{
    const u8 *sa = it ? special(w, it) : NULL;
    return sa ? v3(be_f32(sa + 0x34), be_f32(sa + 0x38), be_f32(sa + 0x3C)) : v3(0.0F, 0.0F, 0.0F);
}

// --- the Super Scope's beam (it/kinds/itsscopebeam.c it_803F6568, It_Kind_S_Scope_Beam): state = its level (0 .. 9, each its own
// animation), its speed, model scale and life the special attributes' floats[level]; the scale also grows its hitbox on its first frame.
// A wall or ceiling ends it; a flat floor lets it slide on, a slope up to x78 turns it up (x7C of its speed, a random spread) ----------

#define SBV(e) ((s32 *)melee_item(e)->vars)   // [0]: the level (xDD4)
static const u8 *beam_data(const World *w, const Entity *it)
{
    const u8 *sa = special(w, it);
    s32 l = SBV((Entity *)it)[0];
    return sa && l >= 0 && l <= 9 ? sa + 12u * (u32)l : NULL;
}
// ref: itSscopebeam_UnkMotion9_Anim
static bool sbeam_anim(World *w, Entity *it)
{
    const u8 *d = beam_data(w, it);
    f32 life = d ? be_f32(d + 8) : 0.0F;
    if (it->art.life == life && d)
        for (int i = 0; i < SM_HITBOXES; i++)
            if (it->hit.hb[i].state != SM_HB_OFF) { it->hit.hb[0].radius *= be_f32(d + 4); break; }   // x5D4_hitboxes[0] only
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) {
        it->art.life = 0.0F;
        return true;
    }
    return false;
}
// ref: itSscopebeam_UnkMotion9_Coll
static bool sbeam_coll(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    const u8 *sa = special(w, it);
    Vec3 pos = it->posture.pos, cur = m->coll_cur, prev = it->posture.pos_prev;
    Diamond dia = it->coll.diamond, diap = it->coll.diamond_prev;
    f32 vx = SELF(it).x;
    u32 mask = melee_item_collide_air_ex(w, it, 0);   // it_8026DAA8
    if (mask & (SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)) return true;
    if (mask & SM_COLL_FLOOR) {
        f32 angle = -melee_atan2f(it->coll.floor_normal.x, it->coll.floor_normal.y);
        f32 lim = sa ? be_f32(sa + 0x78) : 0.0F;
        if (sm_absf(angle) <= (f32)(MELEE_PI / 180.0)) {   // flat: again from where it was, pushed out of the floor
            it->posture.pos = pos, m->coll_cur = cur, it->posture.pos_prev = prev;
            it->coll.diamond = dia, it->coll.diamond_prev = diap;
            melee_item_collide_air(w, it);   // it_8026D9A0
        } else if (sm_absf(angle) <= lim) {
            f32 r = (f32)(rng_gameplay(w, entity_index(w, it), "item_sscope_beam", 0) & 0xFFFF) / 65536.0F;   // HSD_Randf
            f32 a = 2.0F * angle + m->facing * (lim * r);
            f32 sp = vx * (sa ? be_f32(sa + 0x7C) : 1.0F);
            SELF(it).x = sp * melee_cosf(a);
            SELF(it).y = sp * melee_sinf(a);
            if (SELF(it).y <= 0.0F) SELF(it).x = vx, SELF(it).y = 0.0F;
        } else {
            return true;
        }
    }
    return false;
}
static const MeleeItemState kSBeamStates[10] = {
    { sbeam_anim, no_phys, sbeam_coll }, { sbeam_anim, no_phys, sbeam_coll }, { sbeam_anim, no_phys, sbeam_coll },
    { sbeam_anim, no_phys, sbeam_coll }, { sbeam_anim, no_phys, sbeam_coll }, { sbeam_anim, no_phys, sbeam_coll },
    { sbeam_anim, no_phys, sbeam_coll }, { sbeam_anim, no_phys, sbeam_coll }, { sbeam_anim, no_phys, sbeam_coll },
    { sbeam_anim, no_phys, sbeam_coll },
};

// ref: itsscope.c:it_80291FA8 -> itsscopebeam.c:it_80298DEC / it_80298ED0 — the cost spent, the beam at `pos` (collided there from the
// holder's ECB centre) in its level's state, speed, scale and life
void melee_itco_scope_fire(World *w, Entity *it, Entity *owner, Vec3 pos, s32 level, f32 facing)
{
    melee_itco_scope_spend(w, it, level);
    Entity *b = shot_spawn(w, MIT_K_S_SCOPE_BEAM, owner, pos, facing);
    if (!b) return;
    MeleeItem *m = IT(b);
    SBV(b)[0] = level;
    melee_item_set_state(w, b, level);
    const u8 *d = beam_data(w, b);
    f32 sp = d ? be_f32(d) : 0.0F, sc = d ? be_f32(d + 4) : 1.0F;
    SELF(b).x = sp * m->facing;
    m->jscale = sc;        // HSD_JObjSetScale: the model and its hitbox offsets
    m->model_scale = sc;
    melee_item_set_lifetime(w, b, d ? be_f32(d + 8) : 1.0F);
}

// --- the Fire Flower (it/kinds/itfflower.c it_803F6090): 0 on the floor, 1 falling (its spawn), 2 held, 3 opening, 4 shooting, 5
// closing, 6 thrown or dropped (falling once its animation ends), 7 let go. Each state's animation loops (it_80272C6C). Its holder's
// FireFlowerShoot (melee_helditem.c) asks for its opening and closing and its flames (itlgunbeam.c, It_Kind_L_Gun_Beam) while it has
// fuel (Item.xD4C, its special attributes' x0); thrown, dropped or falling empty, its landing ends it ---------------------------------

typedef struct FFlowerVars {
    s32 ammo;      // Item.xD4C (melee_itco_empty)
    s32 count;     // xDD4: flames in the current stream (mod 6)
    s32 fx_on;     // xDD8: its flame effect (0x473) is up
    u32 ignore;    // xAC4_ignoreItemID: the stream's id, its flames share their victims
    u32 streams;   // the ids handed out (Item_8026AE60's count, per flower: made unique with the entity)
} FFlowerVars;
#define FFV(e) ((FFlowerVars *)melee_item(e)->vars)

// ref: item.c:Item_8026AE60 — a new id for a stream of flames
static u32 fflower_stream(World *w, Entity *it)
{
    return ((u32)(entity_index(w, it) + 1) << 16) | (++FFV(it)->streams & 0xFFFFu);
}
// ref: itfflower.c msid_check — outside the shooting state (or empty in it) the flame effect goes
static void fflower_fx_check(World *w, Entity *it)
{
    if (IT(it)->msid == 4 && FFV(it)->ammo > 0) return;
    if (FFV(it)->fx_on) melee_gfx_kill(w, it);   // efLib_DestroyAll
    FFV(it)->fx_on = 0;
}
// each state's animation loops into the state named (it_80272C6C)
static bool fflower_loop(World *w, Entity *it, s32 next)
{
    fflower_fx_check(w, it);
    if (melee_item_anim_finished(w, it)) melee_item_set_state(w, it, next);
    return false;
}
static bool fflower0_anim(World *w, Entity *it) { return fflower_loop(w, it, 0); }
static bool fflower1_anim(World *w, Entity *it) { return fflower_loop(w, it, 1); }   // (itFflower_UnkMotion6_Anim: states 1 and 6)
static bool fflower7_anim(World *w, Entity *it) { return fflower_loop(w, it, 7); }
static bool fflower_held_anim(World *w, Entity *it)   // itFflower_UnkMotion5_Anim (states 2 .. 5)
{
    static const s8 kNext[6] = { 0, 0, 2, 4, 4, 2 };
    s32 st = IT(it)->msid;
    return fflower_loop(w, it, st >= 2 && st <= 5 ? kNext[st] : st);
}
static void fflower_rest(World *w, Entity *it) { rod_rest(w, it); }   // it_80292FF0 (Item_StopAndEnterState(0))
static void fflower_fall(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_8029313C
static bool fflower0_coll(World *w, Entity *it) { ground_ride(w, it, fflower_fall); return false; }
static bool fflower1_coll(World *w, Entity *it)   // itFflower_UnkMotion1_Coll / UnkMotion6_Coll
{
    if (FFV(it)->ammo != 0) {
        air_land(w, it, fflower_rest);
        return false;
    }
    return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0;   // it_8026DF34
}
static bool fflower7_coll(World *w, Entity *it) { ground_settle(w, it, fflower_rest, fflower_fall); return false; }
static const MeleeItemState kFFlowerStates[] = {
    { fflower0_anim, no_phys, fflower0_coll }, { fflower1_anim, fall_phys, fflower1_coll },
    { fflower_held_anim, no_phys, NULL }, { fflower_held_anim, no_phys, NULL }, { fflower_held_anim, no_phys, NULL },
    { fflower_held_anim, no_phys, NULL }, { fflower1_anim, fall_phys, fflower1_coll }, { fflower7_anim, no_phys, fflower7_coll },
};
static const s8 kFFlowerDescs[8] = { 0, 0, 0, 1, 2, 3, 4, 0 };
static void fflower_spawned(World *w, Entity *it)   // itFFlower_Logic25_Spawned
{
    const u8 *sa = special(w, it);
    memset(FFV(it), 0, sizeof(FFlowerVars));
    FFV(it)->ammo = sa ? be_s32(sa) : 0;
    FFV(it)->ignore = fflower_stream(w, it);
    fflower_fall(w, it);
}
static void fflower_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void fflower_released(World *w, Entity *it) { melee_item_set_state(w, it, 6); }
static void fflower_air(World *w, Entity *it) { melee_item_set_state(w, it, 7); }

// ref: itfflower.c:it_80292E64 (the holder's throw flag b3: it opens) / it_80292EAC (b4, or a hit: it closes)
void melee_itco_fflower_open(World *w, Entity *it)
{
    if (it && it->art.kind == MIT_K_F_FLOWER && (IT(it)->msid == 2 || IT(it)->msid == 5)) melee_item_set_state(w, it, 3);
}
void melee_itco_fflower_close(World *w, Entity *it)
{
    if (it && it->art.kind == MIT_K_F_FLOWER && (IT(it)->msid == 3 || IT(it)->msid == 4)) melee_item_set_state(w, it, 5);
}

// --- the Fire Flower's flame (it/kinds/itlgunbeam.c it_803F6630, It_Kind_L_Gun_Beam): Bowser's flame's motion (MeleeFlame), its
// speed and angle drawn from its special attributes (x4 .. x8, xC .. x10) for x0 frames. A hit or an absorb lets it fly on; a clank or
// a shield ends it ---------------------------------------------------------------------------------------------------------------------

#define FLV(e) ((MeleeFlame *)melee_item(e)->vars)
static bool flame0_anim(World *w, Entity *it)   // itLgunbeam_UnkMotion0_Anim: its life (it_80273130), its effect with it
{
    it->art.life -= 1.0F;
    if (it->art.life > 0.0F) return false;
    melee_gfx_kill(w, it);
    return true;
}
static bool flame0_coll(World *w, Entity *it)
{
    return melee_flame_coll(w, it, true);
}
static const MeleeItemState kFlameStates[] = { { flame0_anim, melee_flame_phys, flame0_coll } };
static bool flame_on(World *w, Entity *it) { (void)w, (void)it; return false; }
// ref: itLGunBeam_Logic39_Reflected — turned round
static bool flame_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeFlame *f = FLV(it);
    f->angle = (f32)((f64)f->angle + MELEE_PI);
    while ((f64)f->angle < -MELEE_PI) f->angle = (f32)((f64)f->angle + 2.0 * MELEE_PI);   // Item_ClampAngle
    while ((f64)f->angle > MELEE_PI) f->angle = (f32)((f64)f->angle - 2.0 * MELEE_PI);
    set_facing(it, -IT(it)->facing);
    SELF(it).x = -SELF(it).x;
    SELF(it).y = -SELF(it).y;
    return false;
}

// ref: itlgunbeam.c:it_802996D0 -> it_802998A0: its speed and angle drawn (HSD_Randf twice), the first animation step and Phys, its
// collision set up a move back; one of four fire effects (0x44E + HSD_Randi(4)) on it
static Entity *flame_spawn(World *w, Entity *owner, Vec3 pos, u32 ignore, f32 facing)
{
    Entity *it = shot_spawn(w, MIT_K_L_GUN_BEAM, owner, pos, facing);
    if (!it) return NULL;
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    MeleeFlame *f = FLV(it);
    memset(f, 0, sizeof *f);
    m->flags &= ~(u32)MIT_ECB_FIXED;   // its ECB turns with its spin (it_80276278: the item's own, set at its spawn, it_80274658(x6C))
    melee_item_spin_start(w, it, ItemCommonData_x6C_float(itco(w)));
    m->ignore_id = ignore;   // SpawnItem.x40
    melee_item_set_lifetime(w, it, sa ? be_f32(sa) : 18.0F);   // it_80275158
    s32 ent = entity_index(w, it);
    f32 r = (f32)(rng_gameplay(w, ent, "item_fflower", 0) & 0xFFFFu) / 65536.0F;
    f->speed = sa ? (be_f32(sa + 8) - be_f32(sa + 4)) * r + be_f32(sa + 4) : 1.0F;
    r = (f32)(rng_gameplay(w, ent, "item_fflower", 0) & 0xFFFFu) / 65536.0F;
    f->angle = sa ? (be_f32(sa + 0x10) - be_f32(sa + 0xC)) * r + be_f32(sa + 0xC) : (f32)MELEE_PI_2;
    if (m->facing != 1.0F) f->angle = -f->angle;
    while ((f64)f->angle < -MELEE_PI) f->angle = (f32)((f64)f->angle + 2.0 * MELEE_PI);
    while ((f64)f->angle > MELEE_PI) f->angle = (f32)((f64)f->angle - 2.0 * MELEE_PI);
    u32 fx = rng_gameplay(w, ent, "item_fflower", 4);
    melee_item_set_state(w, it, 0);   // Item_ClearFlagsAndEnterState, then Item_802694CC's step is the state's first
    melee_flame_phys(w, it);
    m->coll_cur = v3(it->posture.pos.x - SELF(it).x, it->posture.pos.y - SELF(it).y, it->posture.pos.z);   // pos -= vel; it_8026D9A0
    melee_gfx_joint(w, it, 0x44E + fx, MEK_ATTACH, 0, v3(0.0F, 0.0F, 0.0F), m->facing, 1.0F, 0);
    return it;
}

// ref: itfflower.c:it_80292F14 — a flame from the muzzle while there is fuel; the flower's effect up once; every sixth flame a new
// stream id
void melee_itco_fflower_flame(World *w, Entity *it, Entity *owner, Vec3 pos, f32 facing)
{
    if (!it || it->art.kind != MIT_K_F_FLOWER) return;
    FFlowerVars *v = FFV(it);
    if (v->ammo <= 0) return;
    if (!v->fx_on) {
        melee_gfx_joint(w, it, 0x473, MEK_ATTACH, 4, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, 0);   // (xBBC dynamic bone 4)
        v->fx_on = 1;
    }
    v->ammo--;
    flame_spawn(w, owner, pos, v->ignore, facing);
    v->count = (v->count + 1) % 6;
    if (v->count == 0) v->ignore = fflower_stream(w, it);
}

// --- the flower (it/kinds/itfflowerflame.c it_803F66C8, It_Kind_F_Flower_Flame: a Lip's Stick hit grows it on the victim's head):
// 0 resting, 1 falling (dropped: it ends on landing), 2 on the head, 3 falling (a landing ends it), 4 let go. Its life counts down off
// the head only. Its grown size (joint 1's scale, joint 2's place: it_8029A89C / it_8029A8F4) is presentation, not kept ------------------

static void flower_fall(World *w, Entity *it)   // it_8029AB90
{
    melee_item_set_state(w, it, 1);
    IT(it)->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
}
static void flower_rest(World *w, Entity *it)   // it_8029AA1C
{
    stop(it);
    melee_item_set_state(w, it, 0);
    IT(it)->flags &= ~(u32)MIT_LIFE;
}
static bool flower0_coll(World *w, Entity *it) { ground_ride(w, it, flower_fall); return false; }
static bool flower_ends_on_floor(World *w, Entity *it) { return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0; }   // it_8026DF34 / it_8026DA08
static bool flower4_coll(World *w, Entity *it) { ground_settle(w, it, flower_rest, flower_fall); return false; }
static const MeleeItemState kFlowerStates[] = {
    { no_anim, no_phys, flower0_coll }, { own_life, fall_phys, flower_ends_on_floor }, { no_anim, no_phys, NULL },
    { own_life, fall_phys, flower_ends_on_floor }, { own_life, no_phys, flower4_coll },
};
static const s8 kFlowerDescs[5] = { 0, 0, 0, 0, 0 };
static void flower_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); IT(it)->flags &= ~(u32)MIT_LIFE; }
static void flower_dropped(World *w, Entity *it)
{
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 1);
    IT(it)->flags &= ~(u32)MIT_LIFE;
}
static void flower_air(World *w, Entity *it) { melee_item_set_state(w, it, 4); IT(it)->flags &= ~(u32)MIT_LIFE; }

static Entity *flower_of(World *w, const Entity *f)
{
    s32 i = CH(f)->flower;
    if (i < 0 || i >= w->nentities) return NULL;
    Entity *it = &w->entities[i];
    return it->kind == SM_KIND_ARTICLE && it->art.kind == MIT_K_F_FLOWER_FLAME ? it : NULL;
}

// ref: ftcommon.c:ftCommon_8007FDA0 -> it_8029A89C — presentation: the flower's size, min(x710 x its damage + x708, x70C) x the
// fighter's attribute x13C (its joint 2's place, x130 over that, is not kept: divergence melee.lipstick.flower-place)
static void flower_size(World *w, Entity *f, Entity *fl)
{
    const MeleeHit *h = H(f);
    f32 phi = CD(w, x710) * h->flower_dmg + CD(w, x708);
    if (phi > CD(w, x70C)) phi = CD(w, x70C);
    IT(fl)->model_scale = phi * ATTR(w, f, x13C);
}

// ref: ftcommon.c:ftCommon_8007FF74 — the flower gone (the rumble's stop and the stats are not kept)
static void flower_clear(Entity *f) { H(f)->flower = -1; }

// ref: ftcommon.c:ftCommon_8007FC7C — `dmg` of Lip's Stick hits: the flower grows (its time up by dmg x ftCommonData.x704, at most
// x700) or, with none, one is made on the head (it_8029A748: at the fighter's place, collided from its ECB centre, its life the
// special attributes' x0, given to the head's part by Item_8026AB54) with that time and its damage tick (x6F8); the sound 0x11F
static void flower_grow(World *w, Entity *f, f32 dmg)
{
    MeleeHit *h = H(f);
    s32 t = (s32)(dmg * CD(w, x704));
    Entity *fl = flower_of(w, f);
    if (fl) {
        h->flower_left += t;
        if (h->flower_left > CD(w, x700)) h->flower_left = CD(w, x700);
        h->flower_dmg += dmg;
        flower_size(w, f, fl);
    } else {
        Entity *it = shot_spawn(w, MIT_K_F_FLOWER_FLAME, f, f->posture.pos, f->posture.facing < 0 ? -1.0F : 1.0F);
        if (it) {
            const u8 *ia = attr(w, it);
            if (ia && !(IT(it)->flags & MIT_NO_SFX)) melee_sfx_item_play(w, it, ItemAttr_x6C(ia), 0x7F, 0x40);   // it_80273168
            const MeleeChar *c = melee_char(w, f);
            melee_item_attach(w, it, f, c->head_part < c->skel.njoints ? c->head_part : 0);   // Item_8026AB54
            const u8 *sa = special(w, it);
            melee_item_set_lifetime(w, it, sa ? be_f32(sa) : 0.0F);   // it_80275158 (before the hold, which keeps it)
            IT(it)->flags &= ~(u32)MIT_LIFE;
            h->flower = (s16)entity_index(w, it);   // ftCommon_8007FE84
            h->flower_left = t;
            h->flower_tick = CD(w, x6F8);
            h->flower_dmg = dmg;
            h->flower_dir[0] = h->flower_dir[1] = 0;
            flower_size(w, f, it);
        }
    }
    melee_sfx_play(w, f, 0x11F, 0x7F, 0x40);
}

// ref: ftcoll.c:ftColl_8007BBCC — the frame's Lip's Stick damage (a fighter's hit its damage, an item's it_8026B1D4), from
// Fighter_procAttackColl's end
void melee_flower_detect(World *w, Entity *f)
{
    MeleeHit *h = H(f);
    f32 dmg = 0.0F;
    for (u32 i = 0; i < h->damage_log_n && i < MELEE_DMG_LOG; i++) {
        const MeleeDmgEntry *d = &h->damage_log[i];
        if (d->xg >= 0 || d->hitbox_owner < 0 || d->hitbox_owner >= w->nentities) continue;
        Entity *o = &w->entities[d->hitbox_owner];
        const Hitbox *hb = &o->hit.hb[d->hitbox & 3];
        if (hb->element != MELEE_EL_LIPSTICK) continue;
        dmg += o->kind == SM_KIND_ARTICLE ? melee_item_hit_damage(w, o, hb) : hb->damage;
    }
    if (dmg > 0.0F) flower_grow(w, f, dmg);
}

// ref: fighter.c:Fighter_procAnim — the flower's damage every ftCommonData.x6F8 frames (x6F4), and its end: dropped where it is
void melee_flower_tick(World *w, Entity *f)
{
    MeleeHit *h = H(f);
    Entity *fl = flower_of(w, f);
    if (!fl) return;
    h->flower_left--;
    h->flower_tick--;
    if (h->flower_tick == 0) {
        melee_take_damage(f, (f32)CD(w, x6F4_unkDamage));   // Fighter_TakeDamage_8006CC7C
        h->flower_tick = CD(w, x6F8);
    }
    if (h->flower_left <= 0) {
        melee_item_release(w, fl, fl->posture.pos, v3(0.0F, 0.0F, 0.0F), 0.0F, MELEE_RELEASE_PLACE);   // Item_8026ABD8(0, 0)
        flower_clear(f);
    }
}

// ref: ftcommon.c:ftCommon_8007FFD8 (procInput) — a button pressed, or the stick to a new side, takes ftCommonData.x6FC off
void melee_flower_input(World *w, Entity *f)
{
    MeleeHit *h = H(f);
    if (!flower_of(w, f)) return;
    const MeleeInput *in = &melee_cext(f)->in;
    if (in->pressed & (0x100u | 0x200u | 0x400u | 0x800u | (1u << 31))) h->flower_left -= CD(w, x6FC);   // HSD_PAD_AB | XY | LR
    s8 b0 = h->flower_dir[0], b1 = h->flower_dir[1];
    f32 th = CD(w, x308);
    if (in->lstick[0][0] < -th) h->flower_dir[0] = -1;
    if (in->lstick[0][0] > th) h->flower_dir[0] = 1;
    if (in->lstick[0][1] < -th) h->flower_dir[1] = -1;
    if (in->lstick[0][1] > th) h->flower_dir[1] = 1;
    if (b0 != h->flower_dir[0] || b1 != h->flower_dir[1]) h->flower_left -= CD(w, x6FC);
}

// ref: ft_0D31.c:ftCo_800D331C — a KO ends the flower
void melee_flower_dead(World *w, Entity *f)
{
    Entity *fl = flower_of(w, f);
    if (fl) melee_item_destroy(w, fl);
    flower_clear(f);
}

// ref: ftstarrodswing.c:ft_800CD914 / ftlipstickswing.c:ft_800CDB9C
void melee_itco_shot_acc(World *w, Entity *f, Entity *it)
{
    if (!it || (it->art.kind != MIT_K_STARROD && it->art.kind != MIT_K_LIPSTICK)) return;
    bool rod = it->art.kind == MIT_K_STARROD;
    bool empty = SV(it)->ammo <= 0;   // it_8026B594
    if (CMD_VAR(f, 0) != 540000) {
        melee_sfx_play(w, f, empty ? (rod ? 234 : 288) : (s32)CMD_VAR(f, 0), 0x7F, 0x40);
        CMD_VAR(f, 0) = 540000;
    }
    MeleeHit *h = &melee_ext(f)->h;
    if (!(h->throw_flags & 1)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1;
    const u8 *sa = special(w, it);
    Vec3 off = sa ? v3(be_f32(sa + 4), be_f32(sa + 8), be_f32(sa + 0xC)) : v3(0.0F, 0.0F, 0.0F);
    const MeleeChar *c = melee_char(w, f);
    Vec3 at = melee_joint_point(w, f, c->item_part < c->skel.njoints ? c->item_part : 0, off);   // lb_8000B1CC(parts[x8->x10])
    f32 facing = f->posture.facing < 0 ? -1.0F : 1.0F;
    if (empty) {
        melee_gfx_at(w, f, 1032, at, 0.0F, 0.0F);
        return;
    }
    if (SV(it)->ammo > 0) SV(it)->ammo--;   // it_802923BC / it_80295770
    if (rod) {
        melee_gfx_at(w, f, 1070, at, facing, 0.0F);
        star_spawn(w, f, at, facing, (s32)CMD_VAR(f, 1));
    } else {
        spore_spawn(w, f, at, facing, (s32)CMD_VAR(f, 1), false);
    }
}

// ref: it_26B1.c:it_8026B594 — a shooter out of ammo (the Ray Gun, the Super Scope, the Star Rod, the Lip's Stick, the Fire Flower:
// Item.xD4C, kept at vars +0 by each of them here)
bool melee_itco_empty(const Entity *it)
{
    if (!it || it->kind != SM_KIND_ARTICLE || melee_citem(it)->article < MELEE_ART_COMMON) return false;
    switch (it->art.kind) {
    case MIT_K_L_GUN: case MIT_K_S_SCOPE: case MIT_K_STARROD: case MIT_K_LIPSTICK: case MIT_K_F_FLOWER:
        return *(const s32 *)melee_citem(it)->vars <= 0;
    default:
        return false;
    }
}

// ref: itlgun.c:it_8028E938 — the holder shoots: the pose for 40 frames
void melee_itco_lgun_shoot(World *w, Entity *it)
{
    if (!it || it->art.kind != MIT_K_L_GUN) return;
    LGV(it)->timer = 40;
    melee_item_set_state(w, it, 3);
}

// ref: ft_0CDF.c:ftCo_800CE1D4 (LGunShoot's accessory4_cb) — on the script's throw flag b0, at the gun's muzzle (its special
// attributes' x4 in the hand's frame: it_8028E774, ftCo_800CDE94): a ray (it_8028E79C) with its effect 1073 and sound 228 / 229 by
// the facing, or empty, the click (effect 1029, sound 230)
void melee_itco_lgun_acc(World *w, Entity *f, Entity *it)
{
    if (!it || it->art.kind != MIT_K_L_GUN) return;
    MeleeHit *h = &melee_ext(f)->h;
    if (!(h->throw_flags & 1)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1;
    const u8 *sa = special(w, it);
    Vec3 off = sa ? v3(be_f32(sa + 4), be_f32(sa + 8), be_f32(sa + 0xC)) : v3(0.0F, 0.0F, 0.0F);
    const MeleeChar *c = melee_char(w, f);
    Vec3 at = melee_joint_point(w, f, c->item_part < c->skel.njoints ? c->item_part : 0, off);
    f32 facing = f->posture.facing < 0 ? -1.0F : 1.0F;
    if (LGV(it)->ammo <= 0) {
        melee_gfx_at(w, f, 1029, at, 0.0F, 0.0F);
        melee_sfx_play(w, f, 230, 0x7F, 0x40);
        return;
    }
    LGV(it)->ammo--;
    ray_spawn(w, f, at, facing);
    at.z = 0.0F;
    melee_gfx_at(w, f, 1073, at, facing, 0.0F);
    melee_sfx_play(w, f, facing == 1.0F ? 228 : 229, 0x7F, 0x40);
}

// --- the shells (it/kinds/itgshell.c it_803F5BA8, itrshell.c it_803F5C48) -------------------------------------------------------------
// The common parts of the two: a shell's own life (xDD4) runs only while it slides, its hitbox 0 stops clanking after a hit until a timer
// (xDE0) runs out, a fighter may land on it (jumped_on), and a hit, a clank or a shield sends it up spinning (shellHit: its next landing
// may end it, xDE8)

typedef struct ShellVars {
    f32 life;        // xDD4: its frames left while sliding (attrs x0)
    f32 self_delay;  // xDD8: frames before it hits its own thrower (it_80275444)
    f32 dust;        // xDDC: frames to the next dust (it_8028B8D8)
    f32 clank;       // xDE0: frames before hitbox 0 clanks again (it_8028B988)
    f32 stomp;       // xDE4: frames before it can be landed on again after a bounce (G); the red shell's chase timer
    s32 land_ok;     // xDE8: its next landing keeps it (0: that landing ends it, it_8026DF34)
    u8 bounced;      // xDEC_b0: it bounced once already (the next bounce draws xDE8)
    u8 clank_wait;   // xDEC_b1: xDE0 runs
    u8 tangible;     // xDEC_b2: hitbox 0's clank back makes it tangible (it_802756E0)
    u8 stomp_wait;   // xDEC_b3: xDE4 runs (G)
    f32 accel;       // the red shell's xDE0: its chase acceleration
    s32 hits;        // the red shell's xDEC: hits left
    u8 spent;        // xDF0: the red shell is done (its hits ran out)
    u8 _pad[3];
    f32 roll;        // presentation: the child joint's Y turn (Item_UpdateRollingShellRotation: x20 * |vx| a frame on the floor)
} ShellVars;
#define SHV(e) ((ShellVars *)melee_item(e)->vars)
_Static_assert(sizeof(ShellVars) <= sizeof(((MeleeItem *)0)->vars), "ShellVars");

// ref: it_2725.c:it_80272980 — it faces the way it moves (kept when it stands still)
static void face_vel(Entity *it)
{
    MeleeItem *m = IT(it);
    f32 vx = SELF(it).x;
    if (!(sm_absf(vx) < 0.00001F) || m->facing == 0.0F) set_facing(it, vx >= 0.0F ? 1.0F : -1.0F);
}
static void stompable(Entity *it, bool on) { IT(it)->stompable = on; if (on) IT(it)->stomp_cb = 1; }   // it_80274CAC / it_80274C88
static void tangible(Entity *it) { IT(it)->intangible = 0; }   // it_802756E0
static void intangible(Entity *it) { IT(it)->intangible = 1; }   // it_802756D0
static void clank_on(Entity *it, bool on)   // it_8027572C / it_8027570C: hitbox 0's HitCapsule.x40_b0
{
    if (on) it->hit.hb[0].flags |= SM_HBF_CLANK;
    else it->hit.hb[0].flags &= ~(u32)SM_HBF_CLANK;
}
static f32 randf(World *w, Entity *it, const char *why)   // HSD_Randf
{
    return (f32)(rng_gameplay(w, entity_index(w, it), why, 0) & 0xFFFF) / 65536.0F;
}
static f32 sa_f(const u8 *sa, u32 off) { return sa ? be_f32(sa + off) : 0.0F; }

// ref: itgroundcoll.c:it_8026E32C — falling: its air collision; a contact bounces it (it_80276FC4), and on a floor its landing counts
// (landNum, no break) and it lands when slow enough (it_8026DC24, it_8026DD5C), then `landed`
static void air_land_soft(World *w, Entity *it, void (*landed)(World *, Entity *))
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (!mask) return;
    Vec3 dust;
    bool d = bounce_ex(w, it, mask, &dust), rest = false;
    if (mask & SM_COLL_FLOOR) {
        IT(it)->lands++;
        if (land_slow(w, it)) rest = land_ground(w, it);
    }
    if (d) melee_gfx_at(w, it, 0x405, rest ? dust_point(w, it, mask) : dust, 0.0F, 0.0F);
    if (rest) landed(w, it);
}

// ref: itmaplib.c:it_8027770C — a wall it slides into mirrors its speed off the wall, times ItemAttr.x58
static bool wall_bounce(World *w, Entity *it, u32 mask)
{
    Vec2 n;
    if (mask & SM_COLL_RWALL) n = it->coll.rwall_normal;
    else if (mask & SM_COLL_LWALL) n = it->coll.lwall_normal;
    else return false;
    if (mask & SM_COLL_RWALL) n = it->coll.rwall_normal;
    Vec3 *v = &SELF(it);
    f32 dot = v->x * n.x + v->y * n.y;
    if (dot < 0.0F) v->x -= 2.0F * dot * n.x, v->y -= 2.0F * dot * n.y;   // lbVector_Mirror
    const u8 *ia = attr(w, it);
    f32 k = ia ? ItemAttr_x58(ia) : 0.0F;
    v->x *= k, v->y *= k, v->z *= k;
    return true;
}

// --- the Green Shell: 0 at rest, 1 falling (its spawn; a bounce), 2 held, 3 thrown, 4 dropped, 5 sliding (fast) and 6 (slowed down) on
// the floor, 7 and 8 the same in the air, 9 let go on the floor. Attrs: x0 its life sliding, x4 its top speed, x8 the speed it stops
// under, xC / x10 the bounce's speeds, x14 a hit's speed per damage, x1C a landing fighter's kick, x20 its roll, x24 frames before it
// hits its thrower, x28 the clank's wait, x2C the landing's wait, x30 / x34 its dust's period and place ---

static void gshell_fall(World *w, Entity *it)   // it_8028C018
{
    melee_item_set_state(w, it, 1);
    stompable(it, false);
}
static void gshell_rest(World *w, Entity *it)   // it_8028BE54
{
    MeleeItem *m = IT(it);
    m->flags |= MIT_LIFE | MIT_HITS_OWNER | MIT_OWNER_HITS | MIT_TEAM_HITS | MIT_OWNER_ITEMS;   // it_8026B390, it_80275444, it_802754D4
    tangible(it);
    stop(it);
    melee_item_set_state(w, it, 0);
    SHV(it)->stomp_wait = 0;
    stompable(it, true);
}
// ref: it_8028C3A8 (on the floor) / it_8028C898 (in the air) — it slides: no common life (the shell's own runs), its life timers reset,
// held to its top speed, facing its way; under the stop speed the slow state (its common life again)
static void gshell_slide(World *w, Entity *it, bool air)
{
    MeleeItem *m = IT(it);
    const u8 *sa = special(w, it);
    ShellVars *v = SHV(it);
    m->flags &= ~(u32)(MIT_LIFE | MIT_HITS_OWNER);   // it_8026B3A8, it_80275474
    m->flags |= MIT_HITS_OWN_ITEMS;                  // it_80275414
    melee_item_set_lifetime(w, it, (f32)ItemCommonData_x30_lifetime(itco(w)));
    v->self_delay = sa_f(sa, 0x24);
    v->dust = sa_f(sa, 0x30);
    v->stomp_wait = 0;
    if (sm_absf(SELF(it).x) > sa_f(sa, 4)) SELF(it).x = (SELF(it).x < 0.0F ? -1.0F : 1.0F) * sa_f(sa, 4);
    face_vel(it);
    if (sm_absf(SELF(it).x) < sa_f(sa, 8)) {
        melee_item_set_state(w, it, air ? 8 : 6);
        m->flags |= MIT_LIFE;
        if (!air) m->flags |= MIT_OWNER_HITS | MIT_TEAM_HITS | MIT_OWNER_ITEMS;
    } else {
        melee_item_set_state(w, it, air ? 7 : 5);
    }
    stompable(it, true);
}
static void gshell_slide_air(World *w, Entity *it) { gshell_slide(w, it, true); }
static void gshell_let_go(World *w, Entity *it)   // itGShell_Logic14_EnteredAir
{
    SHV(it)->stomp_wait = 0;
    melee_item_set_state(w, it, 9);
}
// ref: it_8028BA2C — a thrown or flying shell lands: its full box back, slow enough it stops (at rest, or let go on a slope), else slides
static void gshell_landed(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    melee_item_restore_ecb(it);
    if (sm_absf(SELF(it).x) < sa_f(sa, 8)) {
        stop(it);
        gshell_rest(w, it);   // (it_80277040: a floor too steep to rest on lets it go; melee.item.slope-slide)
    } else {
        gshell_slide(w, it, false);
    }
}
// ref: it_8028B988 — the clank's wait: hitbox 0 clanks again, and the shell is tangible again after a hit
static void shell_clank_wait(World *w, Entity *it, u32 wait_off)
{
    ShellVars *v = SHV(it);
    if (!v->clank_wait) return;
    v->clank -= 1.0F;
    if (v->clank > 0.0F) return;
    v->clank_wait = 0;
    v->clank = sa_f(special(w, it), wait_off);
    clank_on(it, true);
    if (v->tangible) tangible(it);
}
// ref: it_8028B8D8 / it_8028CFE0 — its dust (0x405) at its root's offset (x, mirrored by its facing), every `period` frames
static void shell_dust(World *w, Entity *it, u32 off, u32 period)
{
    ShellVars *v = SHV(it);
    const u8 *sa = special(w, it);
    if (v->dust <= 0.0F) {
        Vec3 o = v3(sa_f(sa, off) * -IT(it)->facing, sa_f(sa, off + 4), sa_f(sa, off + 8));
        melee_gfx_joint(w, it, 1029, MEK_POS_OFFSET, 0, o, 0.0F, 0.0F, 0);
        v->dust = sa_f(sa, period);
    } else {
        v->dust -= 1.0F;
    }
}
// Item_UpdateRollingShellRotation (presentation: it_80276CB8 lays it on the floor's slope; flat here)
static void shell_roll(World *w, Entity *it, u32 rate_off)
{
    if (it->situation == SM_GROUND) SHV(it)->roll += sa_f(special(w, it), rate_off) * sm_absf(SELF(it).x);
}
static bool gshell_draw_child(const Entity *it, Vec3 *rot, bool *hidden)
{
    (void)hidden;
    rot->x = 0.0F, rot->y = ((const ShellVars *)melee_citem(it)->vars)->roll, rot->z = 0.0F;
    return true;
}

static bool gshell0_coll(World *w, Entity *it)
{
    ground_ride(w, it, gshell_fall);
    shell_roll(w, it, 0x20);
    return false;
}
// ref: itGshell_UnkMotion1_Anim — after a bounce, x2C frames before it can be landed on (unless it already can)
static bool gshell1_anim(World *w, Entity *it)
{
    ShellVars *v = SHV(it);
    if (v->stomp_wait && IT(it)->stompable != 1) {
        if (v->stomp <= 0.0F) stompable(it, true);
        else v->stomp -= 1.0F;
    }
    return false;
}
static bool gshell1_coll(World *w, Entity *it)
{
    if (SHV(it)->land_ok != 0) {
        air_land_soft(w, it, gshell_rest);
        return false;
    }
    return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0;   // it_8026DF34
}
static bool gshell3_anim(World *w, Entity *it) { shell_clank_wait(w, it, 0x28); return false; }
static bool gshell3_coll(World *w, Entity *it) { air_thrown(w, it, gshell_landed); return false; }
// ref: itGshell_UnkMotion6_Anim (states 5 .. 8) — x24 frames into the slide it hits its thrower too; the clank's wait; the dust on the
// floor; its life
static bool gshell6_anim(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    ShellVars *v = SHV(it);
    if (v->self_delay <= 0.0F) m->flags |= MIT_HITS_OWNER;
    else v->self_delay -= 1.0F;
    shell_clank_wait(w, it, 0x28);
    if (m->msid == 5 || m->msid == 6) shell_dust(w, it, 0x34, 0x30);
    if (v->life <= 0.0F) return true;
    v->life -= 1.0F;
    return false;
}
static bool gshell8_anim(World *w, Entity *it) { gshell6_anim(w, it); return false; }
// ref: itGshell_UnkMotion6_Phys — slowed under x8 it lies still: its common life, no hitbox, its thrower's hits reach it
static void gshell6_phys(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    if (sm_absf(SELF(it).x) < sa_f(special(w, it), 8) && !(m->flags & MIT_LIFE)) {
        m->flags |= MIT_LIFE | MIT_OWNER_HITS | MIT_TEAM_HITS | MIT_OWNER_ITEMS;
        hitbox_clear_all(&it->hit);
    }
}
static bool gshell6_coll(World *w, Entity *it)
{
    ground_ride(w, it, gshell_slide_air);
    shell_roll(w, it, 0x20);
    if (wall_bounce(w, it, it->coll.mask_curr)) face_vel(it);
    return false;
}
// ref: itGshell_UnkMotion9_Coll — let go on the floor: it rides it (off its end it falls) and rests
static bool gshell9_coll(World *w, Entity *it)
{
    ground_settle(w, it, gshell_rest, gshell_fall);
    shell_roll(w, it, 0x20);
    return false;
}
static const MeleeItemState kGShellStates[] = {
    { no_anim, no_phys, gshell0_coll }, { gshell1_anim, fall_phys, gshell1_coll }, { no_anim, no_phys, NULL },
    { gshell3_anim, fall_phys, gshell3_coll }, { gshell3_anim, fall_phys, gshell3_coll }, { gshell6_anim, gshell6_phys, gshell6_coll },
    { gshell6_anim, gshell6_phys, gshell6_coll }, { gshell8_anim, fall_phys, gshell3_coll }, { gshell8_anim, fall_phys, gshell3_coll },
    { no_anim, no_phys, gshell9_coll },
};
static const s8 kGShellDescs[10] = { -1, -1, -1, 0, 0, 0, -1, 0, -1, -1 };
static void gshell_spawned(World *w, Entity *it)   // itGShell_Logic14_Spawned
{
    const u8 *sa = special(w, it);
    ShellVars *v = SHV(it);
    memset(v, 0, sizeof *v);
    v->life = sa_f(sa, 0);
    IT(it)->halflife = v->life * ItemCommonData_x4C_float(itco(w));   // it_80275174
    v->land_ok = 1;
    v->clank = sa_f(sa, 0x28);
    v->stomp = sa_f(sa, 0x2C);
    v->tangible = 1;
    gshell_fall(w, it);
}
static void gshell_picked(World *w, Entity *it)
{
    IT(it)->flags &= ~(u32)MIT_HITS_OWNER;   // it_80275474
    SHV(it)->stomp_wait = 0;
    melee_item_set_state(w, it, 2);
}
static void gshell_thrown(World *w, Entity *it)
{
    SHV(it)->land_ok = 1;
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 3);
    melee_sfx_item_play(w, it, 242, 0x7F, 0x40);
}
static void gshell_dropped(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 4); }
// shellHit (its clank, its slide into a shield): up and back at a random part of its speed; the bounce after the first draws whether its
// next landing keeps it
static void gshell_hop(World *w, Entity *it, const char *why)
{
    const u8 *sa = special(w, it);
    ShellVars *v = SHV(it);
    intangible(it);
    IT(it)->flags |= MIT_HITS_OWNER;
    SELF(it).x = -SELF(it).x * sa_f(sa, 0xC) * randf(w, it, why);
    SELF(it).y = sa_f(sa, 0x10);
    if (v->bounced) v->land_ok = (s32)rng_gameplay(w, entity_index(w, it), why, ItemCommonData_x48_byte(itco(w)) & 0xF);
    else v->bounced = 1;
    set_air(it);
    gshell_fall(w, it);
    v->stomp_wait = 1;
    v->stomp = sa_f(sa, 0x2C);
}
// ref: it_8028BAD8 — a hit on it: sent off at x14 per damage, its hitter its owner, intangible until the clank's wait ends
static bool gshell_hurt(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    ShellVars *v = SHV(it);
    s32 ms = m->msid;
    f32 kick = -m->in_dir * ((f32)m->dmg_frame * sa_f(sa, 0x14));
    if (ms == 0 || ms == 1 || ms == 3 || ms == 4 || ms == 9) { SELF(it).x = kick; v->tangible = 1; }
    else if (ms >= 5 && ms <= 8) { SELF(it).x += kick; v->tangible = 1; }
    take_hitter(w, it);
    intangible(it);
    gshell_slide(w, it, it->situation == SM_AIR);
    v->clank_wait = 1;
    clank_on(it, false);
    return false;
}
// ref: it_8028CF68 -> it_8028BC2C — a fighter landed on it (sound 241): at rest it is kicked away from that fighter (x1C), its owner;
// sliding it hops up
static bool gshell_jumped(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    ShellVars *v = SHV(it);
    s32 ms = m->msid;
    if (ms >= 5 && ms <= 8) {
        gshell_hop(w, it, "gshell_stomp");
        v->tangible = 1;
    } else if (ms == 0 || ms == 1 || ms == 3 || ms == 4 || ms == 9) {
        SELF(it).x = sa_f(sa, 0x1C) * -m->stomp_dir;
        Entity *f = &w->entities[m->stomper - 1];
        if (it->link.owner != entity_handle(w, f)) article_hand_over(w, it, f);   // it_802723FC
        v->tangible = 1;
        gshell_slide(w, it, it->situation == SM_AIR);
    }
    intangible(it);
    v->clank_wait = 1;
    clank_on(it, false);
    melee_sfx_item_play(w, it, 241, 0x7F, 0x40);
    return false;
}
static bool gshell_dealt(World *w, Entity *it) { (void)w, (void)it; return false; }   // it_80272940 (shown)
static bool gshell_reflected(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    SELF(it).x = -SELF(it).x * it->art.speed_mul;   // it_80273030
    SELF(it).y = -SELF(it).y * it->art.speed_mul;
    set_facing(it, -m->facing);
    SHV(it)->life = m->halflife;
    return false;
}
static bool gshell_clanked(World *w, Entity *it) { gshell_hop(w, it, "gshell_clank"); return false; }
static bool gshell_hit_shield(World *w, Entity *it)
{
    s32 ms = IT(it)->msid;
    if (ms == 3 || ms == 4) melee_item_bounce_off_victim(w, it);
    else if (ms >= 5 && ms <= 8) gshell_hop(w, it, "gshell_shield");
    return false;
}
static bool gshell_shield_bounced(World *w, Entity *it)
{
    s32 ms = IT(it)->msid;
    if (ms == 3 || ms == 4) shield_bounce(w, it);
    return false;
}

// --- the Red Shell: 0 at rest, 1 falling (its spawn), 2 held, 3 thrown, 4 dropped, 5 chasing on the floor, 6 in the air, 7 let go on the
// floor. It chases the nearest fighter (its camera bone: ftLib_FindNearestOpponent with no fighter of its own, so its thrower too),
// turning at the floor's ends and at walls, for x54 hits. Attrs: x0 its life chasing, x4 the landing throw's speed, x8 its chase
// acceleration, xC its top speed, x10 the speed it stops under, x14 (a, b, k): a speed from (v, dir) as (v * -a + -b * dir) * k,
// x20 / x24 a hit's speed per damage at rest / chasing, x28 / x2C a landing fighter's kick, x38 its roll, x3C frames before it hits its
// thrower, x40 the chase's re-aim period, x44 / x48 its dust ---

// ref: ftlib.c:ftLib_FindNearestOpponent(pos, NULL) + ftLib_GetCameraBonePos (it_8026B5E4): the fighter in play nearest `pos` (its
// camera bone, squared distance)
static bool nearest_fighter(World *w, Vec3 pos, Vec3 *out)
{
    f32 best = 3.4028235e38F;
    bool found = false;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_MELEE || melee_cext(f)->h.dead) continue;
        const u8 *at = melee_attr(w, f);
        s32 nj = melee_char(w, f)->skel.njoints, j = (s32)ftCo_DatAttrs_camera_zoom_target_bone(at);
        Vec3 c = melee_joint_point(w, f, j >= 0 && j < nj ? j : 0, v3(ftCo_DatAttrs_x170_x(at), ftCo_DatAttrs_x170_y(at), ftCo_DatAttrs_x170_z(at)));
        f32 dx = pos.x - c.x, dy = pos.y - c.y, d = dx * dx + dy * dy;
        if (d < best) best = d, *out = c, found = true;
    }
    return found;
}
static f32 rshell_speed(const u8 *sa, f32 v, f32 dir) { return (v * -sa_f(sa, 0x14) + -sa_f(sa, 0x18) * dir) * sa_f(sa, 0x1C); }   // it_8028D56C
static void rshell_clamp(World *w, Entity *it)   // it_8028D4E4
{
    f32 top = sa_f(special(w, it), 0xC);
    if (sm_absf(SELF(it).x) > top) SELF(it).x = (SELF(it).x < 0.0F ? -1.0F : 1.0F) * top;
}
static void rshell_fall(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_8028D7F0
static void rshell_rest(World *w, Entity *it)   // it_8028D62C
{
    MeleeItem *m = IT(it);
    m->flags |= MIT_LIFE | MIT_HITS_OWN_ITEMS;   // it_8026B390, it_80275414
    tangible(it);
    stop(it);
    SHV(it)->self_delay = sa_f(special(w, it), 0x3C);
    melee_item_set_state(w, it, 0);
    stompable(it, true);
}
// itRshell_StopInit + it_8028DAE4 (on the floor: state 5) / it_8028E170 (in the air: 6): it chases, its hitboxes kept unless it was at
// rest, falling or let go
static void rshell_chase(World *w, Entity *it, bool air)
{
    MeleeItem *m = IT(it);
    const u8 *sa = special(w, it);
    ShellVars *v = SHV(it);
    s32 was = m->msid;
    if (!air) SELF(it).y = 0.0F;
    m->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
    m->flags |= MIT_HITS_OWN_ITEMS;   // it_80275414
    stompable(it, false);         // it_80274C88
    m->stomp_cb = 0;
    melee_item_set_lifetime(w, it, (f32)ItemCommonData_x30_lifetime(itco(w)));
    v->self_delay = sa_f(sa, 0x3C);
    v->stomp = 0.0F;   // xDE4: the chase's re-aim timer
    v->dust = sa_f(sa, 0x44);
    rshell_clamp(w, it);
    face_vel(it);
    melee_item_set_state_ex(w, it, air ? 6 : 5, (was == 0 || was == 1 || was == 7) ? 0 : MELEE_ISF_HIT_PRESERVE);
}
// ref: it_8028D090 — a thrown shell lands: its full box back, chasing at the throw's speed (x4) its way
static void rshell_landed(World *w, Entity *it)
{
    melee_item_restore_ecb(it);
    rshell_chase(w, it, false);
    SELF(it).x = rshell_speed(special(w, it), sa_f(special(w, it), 4), IT(it)->facing);
    face_vel(it);
}
static void rshell_self_delay(Entity *it)
{
    ShellVars *v = SHV(it);
    if (v->self_delay <= 0.0F) IT(it)->flags |= MIT_HITS_OWNER;   // it_80275444
    else v->self_delay -= 1.0F;
}
static bool rshell0_coll(World *w, Entity *it)
{
    ground_ride(w, it, rshell_fall);
    shell_roll(w, it, 0x38);
    return false;
}
static bool rshell1_coll(World *w, Entity *it)
{
    if (SHV(it)->land_ok != 0) {
        air_land_soft(w, it, rshell_rest);
        return false;
    }
    return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0;   // it_8026DF34
}
static bool rshell3_anim(World *w, Entity *it) { (void)w; rshell_self_delay(it); return false; }
static bool rshell3_coll(World *w, Entity *it) { air_thrown(w, it, rshell_landed); return false; }
static bool rshell5_anim(World *w, Entity *it)
{
    ShellVars *v = SHV(it);
    if (v->life <= 0.0F) return true;
    v->life -= 1.0F;
    rshell_self_delay(it);
    if (IT(it)->msid == 5) shell_dust(w, it, 0x48, 0x44);
    return false;
}
static bool rshell6_anim(World *w, Entity *it) { rshell5_anim(w, it); return false; }
// ref: itRshell_UnkMotion5_Phys — every x40 frames it aims at the nearest fighter (x8 toward it); between, the same push; held under
// its top speed while the push goes its way; under x10 with its hitbox off, the hitbox comes back (it_80272674)
static void rshell5_phys(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    ShellVars *v = SHV(it);
    Vec3 *vel = &SELF(it);
    if (v->stomp <= 0.0F) {
        Vec3 t;
        if (nearest_fighter(w, it->posture.pos, &t)) {
            v->accel = sa_f(sa, 8) * (t.x - it->posture.pos.x < 0.0F ? -1.0F : 1.0F);
            vel->x += v->accel;
            if ((vel->x < 0.0F) == (v->accel < 0.0F)) rshell_clamp(w, it);
            if (it->hit.hb[0].state == SM_HB_OFF && sm_absf(vel->x) <= sa_f(sa, 0x10)) melee_item_hitbox_on(it, 0);
            face_vel(it);
        }
        v->stomp = sa_f(sa, 0x40);
    } else {
        vel->x += v->accel;
        if ((vel->x < 0.0F) == (v->accel < 0.0F)) rshell_clamp(w, it);
        face_vel(it);
        v->stomp -= 1.0F;
    }
}
static void rshell_turn(Entity *it)   // fn_8028D4A8
{
    SELF(it).x = -SELF(it).x;
    SHV(it)->accel = -SHV(it)->accel;
    face_vel(it);
}
// ref: itRshell_UnkMotion5_Coll — on the floor it turns at its ends (it_8026D8A4) and at walls (it_80276348: and hits its thrower);
// off the floor it flies (state 6)
static bool rshell5_coll(World *w, Entity *it)
{
    u32 mask;
    bool on = melee_item_collide_ground_stop(w, it, &mask);
    if (mask & (SM_COLL_EDGESTOP_L | SM_COLL_EDGESTOP_R)) rshell_turn(it);
    if (!on) {
        set_air(it);
        rshell_chase(w, it, true);
        return false;
    }
    if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) {
        SELF(it).x = -SELF(it).x;
        SHV(it)->accel = -SHV(it)->accel;
        face_vel(it);
        IT(it)->flags |= MIT_HITS_OWNER;
    }
    shell_roll(w, it, 0x38);
    return false;
}
static bool rshell7_coll(World *w, Entity *it)
{
    ground_settle(w, it, rshell_rest, rshell_fall);
    shell_roll(w, it, 0x38);
    return false;
}
static const MeleeItemState kRShellStates[] = {
    { no_anim, no_phys, rshell0_coll }, { no_anim, fall_phys, rshell1_coll }, { no_anim, no_phys, NULL },
    { rshell3_anim, fall_phys, rshell3_coll }, { rshell3_anim, fall_phys, rshell3_coll }, { rshell5_anim, rshell5_phys, rshell5_coll },
    { rshell6_anim, fall_phys, rshell3_coll }, { no_anim, no_phys, rshell7_coll },
};
static const s8 kRShellDescs[8] = { -1, -1, -1, 0, 0, 0, 0, -1 };
static void rshell_spawned(World *w, Entity *it)   // it_3F14_Logic15_Spawned
{
    const u8 *sa = special(w, it);
    ShellVars *v = SHV(it);
    memset(v, 0, sizeof *v);
    v->life = sa_f(sa, 0);
    IT(it)->halflife = v->life * ItemCommonData_x4C_float(itco(w));   // it_80275174
    v->hits = sa ? be_s32(sa + 0x54) : 0;
    v->self_delay = sa_f(sa, 0x3C);
    v->land_ok = 1;
    rshell_fall(w, it);
}
static void rshell_picked(World *w, Entity *it) { IT(it)->flags &= ~(u32)MIT_HITS_OWNER; melee_item_set_state(w, it, 2); }
static void rshell_thrown(World *w, Entity *it)
{
    SHV(it)->land_ok = 1;
    SHV(it)->self_delay = sa_f(special(w, it), 0x3C);
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 3);
    melee_sfx_item_play(w, it, 0xF2, 0x7F, 0x40);
}
static void rshell_dropped(World *w, Entity *it)
{
    SHV(it)->self_delay = sa_f(special(w, it), 0x3C);
    IT(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 4);
}
static void rshell_let_go(World *w, Entity *it) { melee_item_set_state(w, it, 7); }   // it_3F14_Logic15_EnteredAir
static void rshell_count_hit(Entity *it)   // it_8028D390
{
    if (--SHV(it)->hits == 0) SHV(it)->spent = 1;
}
// ref: it_8028D3B8 — it hit someone (or a shield while chasing): a hit spent; while any are left it turns back off the hit (its speed
// from the hit's direction, it_8028D56C), hits its thrower too, and its next landing may end it after its first bounce
static void rshell_bounce(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    ShellVars *v = SHV(it);
    rshell_count_hit(it);
    if (v->spent) return;
    tangible(it);
    m->flags |= MIT_HITS_OWNER;
    SELF(it).x = rshell_speed(special(w, it), SELF(it).x, m->out_dir);
    face_vel(it);
    if (v->bounced) v->land_ok = (s32)rng_gameplay(w, entity_index(w, it), "rshell_bounce", ItemCommonData_x48_byte(itco(w)) & 0xF);
    else v->bounced = 1;
    if (m->msid != 6 && m->msid != 5) rshell_chase(w, it, it->situation == SM_AIR);
}
// it_8028D100 (a hit on it, x20 / x24 per damage from the hit's side) and it_8028D26C (a fighter landed on it: x28 / x2C away from that
// fighter): at rest, thrown or let go the speed is set (and it turns intangible), chasing it is added to (a hit spent); fast enough it
// chases with the hitter its owner, else its hitboxes go
static void rshell_kicked(World *w, Entity *it, f32 dir, u32 set_off, u32 add_off, bool stomp)
{
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    s32 ms = m->msid;
    bool set = false;
    if (ms == 0 || ms == 1 || ms == 3 || ms == 4 || ms == 7) {
        set = true;
        SELF(it).x = stomp ? sa_f(sa, set_off) * -dir : -dir * ((f32)m->dmg_frame * sa_f(sa, set_off));
    } else if (ms == 5 || ms == 6) {
        rshell_count_hit(it);
        SELF(it).x += stomp ? sa_f(sa, add_off) * -dir : -dir * ((f32)m->dmg_frame * sa_f(sa, add_off));
    }
    if (sm_absf(SELF(it).x) > sa_f(sa, 0x10)) {
        if (stomp) {
            Entity *f = &w->entities[m->stomper - 1];
            if (it->link.owner != entity_handle(w, f)) article_hand_over(w, it, f);   // it_802723FC
        } else {
            take_hitter(w, it);   // it_8027236C
        }
        if (set) intangible(it);
        rshell_chase(w, it, it->situation == SM_AIR);
        return;
    }
    hitbox_clear_all(&it->hit);   // it_802725D4
}
static bool rshell_dealt(World *w, Entity *it) { rshell_bounce(w, it); return SHV(it)->spent != 0; }
static bool rshell_hurt(World *w, Entity *it)
{
    rshell_kicked(w, it, IT(it)->in_dir, 0x20, 0x24, false);
    return SHV(it)->spent != 0;
}
static bool rshell_jumped(World *w, Entity *it)
{
    rshell_kicked(w, it, IT(it)->stomp_dir, 0x28, 0x2C, true);
    melee_sfx_item_play(w, it, 0xF1, 0x7F, 0x40);
    return SHV(it)->spent != 0;
}
static bool rshell_reflected(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    SELF(it).x = -SELF(it).x * it->art.speed_mul;   // it_80273030
    SELF(it).y = -SELF(it).y * it->art.speed_mul;
    set_facing(it, -m->facing);
    SHV(it)->life = m->halflife;
    return false;
}
static bool rshell_clanked(World *w, Entity *it) { melee_item_bounce_off_victim(w, it); return false; }
static bool rshell_hit_shield(World *w, Entity *it)
{
    s32 ms = IT(it)->msid;
    if (ms == 3 || ms == 4) melee_item_bounce_off_victim(w, it);
    else if (ms == 5 || ms == 6) {
        rshell_bounce(w, it);
        return SHV(it)->spent != 0;
    }
    return false;
}

// --- Mr. Saturn (itdosei.c it_803F55D0): 0 standing up after a hit, 1 walking, 2 turning at a floor's end or a wall, 3 falling off a
// floor, 4 held, 5 thrown or dropped, 6 let go on the floor, 7 resting where it landed from its spawn, 8 falling from its spawn,
// 9 turning from the screen to walk, 10 let go before it ever walked, 11 knocked away by a hit. Attrs: x0 its held animation's rate,
// x4 its rest after the spawn, x8 its walking speed, xC (s32) the turn from the screen: pi / xC a frame, x10 / x14 (s32s) a hit's speed (x, y). Its
// model's Y turn (facing * pi/2 + facing * a) is sim state here (MeleeItem.rot: its hitboxes' frame) ---

typedef struct DoseiVars {
    s32 rest;      // xDD4: frames left resting after the spawn
    s32 turn;      // xDD8: the turn from the screen (1 turning, 2 done)
    f32 angle;     // xDDC: that turn's angle left
    f32 scale;     // xDE0: its thrown scale (it_80274484)
    Vec3 last;     // xDE4: where it was before this frame's move (a turn puts it back there)
    s32 hurt;      // xDF0: the frames it stays down after a hit
    u8 walked;     // xDC8.x19: it has walked (let go it rides the floor; else it settles as from its spawn)
    u8 slope;      // xD5C (with xDC8.x1F): its floor is too steep to walk
    u8 _pad[2];
    Vec3 normal;   // xDF8: the floor's normal when let go
} DoseiVars;
#define DOV(e) ((DoseiVars *)melee_item(e)->vars)

static void dosei_face(Entity *it, f32 a)   // itDosei_FacingAngle: the root's rotation zeroed, Y = facing * pi/2 + facing * a
{
    MeleeItem *m = IT(it);
    m->rot = v3(0.0F, (f32)((f64)m->facing * MELEE_PI_2 + (f64)(m->facing * a)), 0.0F);
}
static void dosei_state(World *w, Entity *it, s32 ms, f32 rate)   // Item_80268E5C + lb_8000BA0C(rate)
{
    melee_item_set_state(w, it, ms);
    IT(it)->anim_rate = rate;
}
static void dosei_loop(World *w, Entity *it)   // !it_80272C6C: the state's animation again
{
    if (melee_item_anim_finished(w, it)) melee_item_set_state(w, it, IT(it)->msid);
}
static void dosei_fall_spawn(World *w, Entity *it)   // itDosei_80282BFC
{
    dosei_state(w, it, 8, 1.0F);
    it->link.owner = SM_NO_ENTITY;
}
static void dosei_rest(World *w, Entity *it)   // itDosei_80282CD4
{
    stop(it);
    set_ground(it);
    dosei_state(w, it, 7, 1.0F);
    it->link.owner = SM_NO_ENTITY;
}
static void dosei_fall(World *w, Entity *it)   // itDosei_80282074
{
    dosei_state(w, it, 3, 1.0F);
    it->link.owner = SM_NO_ENTITY;
}
static void dosei_walk(World *w, Entity *it)   // itDosei_802817A0 (and its inline twin itDosei_SetupWalk_FC)
{
    DoseiVars *v = DOV(it);
    v->slope = 0;
    v->walked = 1;
    it->link.owner = SM_NO_ENTITY;
    set_ground(it);
    dosei_state(w, it, 1, 1.0F);
    dosei_face(it, 0.0F);
    SELF(it) = v3(IT(it)->facing * sa_f(special(w, it), 8), 0.0F, 0.0F);
}
static void dosei_turn(World *w, Entity *it)   // itDosei_80281C6C: back to where it was, stopped, turning
{
    DoseiVars *v = DOV(it);
    v->turn = 0;
    it->posture.pos = v->last;
    v->angle = 0.0F;
    SELF(it).x = 0.0F;
    set_ground(it);
    dosei_state(w, it, 2, 1.0F);
    it->link.owner = SM_NO_ENTITY;
}
static void dosei_stand(World *w, Entity *it)   // itDosei_80281390
{
    stop(it);
    dosei_state(w, it, 0, 1.0F);
    it->link.owner = SM_NO_ENTITY;
}
static void dosei_land_let_go(World *w, Entity *it)   // itDosei_80281734: let go on a floor sloping against its way, it turns
{
    f32 nx = DOV(it)->normal.x;
    if (IT(it)->facing == 1.0F ? nx < 0.0F : nx > 0.0F) dosei_turn(w, it);
    else dosei_walk(w, it);
}
static bool dosei0_anim(World *w, Entity *it)
{
    DoseiVars *v = DOV(it);
    v->last = it->posture.pos;
    dosei_face(it, 0.0F);
    if (--v->hurt <= 0) {
        v->hurt = 0;
        dosei_walk(w, it);
    }
    return false;
}
static bool dosei0_coll(World *w, Entity *it) { ground_ride(w, it, dosei_fall); return false; }
// its walk's animation runs faster downhill: 0.5 * (the floor normal's x * facing) + 1
static bool dosei1_anim(World *w, Entity *it)
{
    DoseiVars *v = DOV(it);
    v->last = it->posture.pos;
    IT(it)->anim_rate = 0.5F * (it->coll.floor_normal.x * IT(it)->facing) + 1.0F;
    if (melee_item_anim_finished(w, it)) melee_item_set_state(w, it, 1);
    return false;
}
static void dosei1_phys(World *w, Entity *it) { SELF(it).x = IT(it)->facing * sm_absf(sa_f(special(w, it), 8) * IT(it)->anim_rate); }
// ref: itDosei_UnkMotion1_Coll — on its floor (it_8026D8A4: its ends turn it) a wall turns it; a floor steeper than pi/4 (the normal's
// x against the angle, as the game compares them) lets it go (state 6); off its floor it falls
static bool dosei1_coll(World *w, Entity *it)
{
    u32 mask;
    bool on = melee_item_collide_ground_stop(w, it, &mask);
    if (mask & (SM_COLL_EDGESTOP_L | SM_COLL_EDGESTOP_R)) dosei_turn(w, it);
    if (!on) {
        set_air(it);
        dosei_fall(w, it);
        return false;
    }
    if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) {
        dosei_turn(w, it);
        return false;
    }
    DOV(it)->slope = sm_absf(it->coll.floor_normal.x) >= (f32)MELEE_PI / 4.0F;
    if (DOV(it)->slope) melee_item_def(w, it)->entered_air(w, it);
    return false;
}
static bool dosei2_anim(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    DOV(it)->last = it->posture.pos;
    if (melee_item_anim_finished(w, it)) {
        melee_item_set_state(w, it, 1);
        set_facing(it, -m->facing);
        m->rot.y = (f32)((f64)m->facing * MELEE_PI_2);
    }
    return false;
}
static bool dosei2_coll(World *w, Entity *it)
{
    ground_ride(w, it, dosei_fall);
    if (it->situation == SM_GROUND && DOV(it)->turn == 2) dosei_walk(w, it);
    return false;
}
static bool dosei3_anim(World *w, Entity *it)
{
    DOV(it)->last = it->posture.pos;
    dosei_loop(w, it);
    return false;
}
static bool dosei_land_walk(World *w, Entity *it) { air_land(w, it, dosei_walk); return false; }   // it_8026E15C
static bool dosei4_anim(World *w, Entity *it)
{
    if (melee_item_anim_finished(w, it)) melee_item_set_state(w, it, 4);
    return false;
}
static bool dosei6_anim(World *w, Entity *it) { DOV(it)->last = it->posture.pos; return false; }
static bool dosei6_coll(World *w, Entity *it)
{
    DOV(it)->normal = v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F);
    ground_settle(w, it, dosei_land_let_go, dosei_fall);
    return false;
}
static bool dosei7_anim(World *w, Entity *it)
{
    DoseiVars *v = DOV(it);
    v->last = it->posture.pos;
    if (v->rest > 0) {
        v->rest--;
        return false;
    }
    // itDosei_80282DE4: it turns from the screen to its way over xC frames
    v->turn = 1;
    v->angle = (f32)MELEE_PI_2;
    SELF(it).x = 0.0F;
    v->walked = 1;
    it->link.owner = SM_NO_ENTITY;
    dosei_state(w, it, 9, 1.0F);
    dosei_face(it, -v->angle);
    return false;
}
static bool dosei7_coll(World *w, Entity *it) { ground_ride(w, it, dosei_fall_spawn); return false; }
static bool dosei8_coll(World *w, Entity *it) { air_land(w, it, dosei_rest); return false; }
static bool dosei9_anim(World *w, Entity *it)
{
    DoseiVars *v = DOV(it);
    v->last = it->posture.pos;
    const u8 *sa = special(w, it);
    v->angle = (f32)((f64)v->angle - MELEE_PI / (f64)(sa ? be_s32(sa + 0xC) : 1));   // (xC is an s32)
    if (v->turn == 1) {
        dosei_face(it, -v->angle);
        if (v->angle <= 0.0F) {
            v->turn = 2;
            SELF(it).x = IT(it)->facing * sa_f(special(w, it), 8);
        }
    }
    dosei_loop(w, it);
    return false;
}
static bool dosei9_coll(World *w, Entity *it)
{
    ground_ride(w, it, dosei_fall);
    if (it->situation == SM_GROUND && DOV(it)->turn == 2) {
        f32 frame = IT(it)->anim_frame;
        dosei_walk(w, it);
        IT(it)->anim_frame = frame;   // Item_80268DD4: its walk goes on from the turn's frame
    }
    return false;
}
static bool dosei10_anim(World *w, Entity *it) { DOV(it)->last = it->posture.pos; IT(it)->anim_rate = 1.0F; return false; }
static bool dosei10_coll(World *w, Entity *it) { ground_settle(w, it, dosei_rest, dosei_fall_spawn); return false; }
static bool dosei11_anim(World *w, Entity *it)
{
    DOV(it)->last = it->posture.pos;
    dosei_loop(w, it);
    return false;
}
static bool dosei11_coll(World *w, Entity *it) { air_land(w, it, dosei_stand); return false; }
static const MeleeItemState kDoseiStates[] = {
    { dosei0_anim, no_phys, dosei0_coll },      { dosei1_anim, dosei1_phys, dosei1_coll }, { dosei2_anim, no_phys, dosei2_coll },
    { dosei3_anim, fall_phys, dosei_land_walk }, { dosei4_anim, no_phys, NULL },          { no_anim, fall_spin_phys, dosei_land_walk },
    { dosei6_anim, no_phys, dosei6_coll },      { dosei7_anim, no_phys, dosei7_coll },     { dosei6_anim, fall_phys, dosei8_coll },
    { dosei9_anim, no_phys, dosei9_coll },      { dosei10_anim, no_phys, dosei10_coll },   { dosei11_anim, fall_phys, dosei11_coll },
};
static const s8 kDoseiDescs[12] = { -1, 0, 2, -1, 3, 1, -1, -1, -1, 0, -1, 3 };
static void dosei_spawned(World *w, Entity *it)   // itDosei_Logic7_Spawned
{
    DoseiVars *v = DOV(it);
    memset(v, 0, sizeof *v);
    stop(it);
    v->rest = be_s32(special(w, it) + 4);
    v->scale = 1.0F;
    IT(it)->flags |= MIT_LIFE;   // it_8026B390
    dosei_fall_spawn(w, it);
    IT(it)->rot = v3(0.0F, 0.0F, 0.0F);
}
// held: its held animation at x0's rate, turned its way (itDosei_Logic7_PickedUp)
static void dosei_picked(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    bool was = m->msid == 4;
    melee_item_set_state(w, it, 4);
    if (!was) {
        m->anim_rate = sa_f(special(w, it), 0);
        DOV(it)->walked = 1;
        dosei_face(it, 0.0F);
    }
}
static void dosei_dropped(World *w, Entity *it)   // itDosei_Logic7_Dropped
{
    IT(it)->flags |= MIT_LIFE;
    DOV(it)->walked = 1;
    melee_item_set_state(w, it, 5);
    IT(it)->anim_rate = sa_f(special(w, it), 0);
    dosei_face(it, 0.0F);
}
static void dosei_thrown(World *w, Entity *it)   // itDosei_Logic7_Thrown (it_80274484 at its scale: 1)
{
    MeleeItem *m = IT(it);
    if (m->msid != 5) {
        m->flags |= MIT_LIFE;
        melee_item_set_state(w, it, 5);
        m->anim_rate = sa_f(special(w, it), 0);
    } else {
        melee_item_set_state(w, it, 5);
    }
    melee_item_set_scl(w, it, DOV(it)->scale);   // it_80274484
}
static void dosei_let_go(World *w, Entity *it)   // itDosei_Logic7_EnteredAir
{
    dosei_state(w, it, DOV(it)->walked ? 6 : 10, 1.0F);
    it->link.owner = SM_NO_ENTITY;
}
// a hit knocks it its way at (x10, |x14|), down for 20 frames after it lands, and takes 60 frames and one more off its life
static bool dosei_hurt(World *w, Entity *it)
{
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    dosei_state(w, it, 11, 1.0F);
    set_air(it);
    SELF(it) = v3((f32)(sa ? be_s32(sa + 0x10) : 0) * m->facing, sm_absf((f32)(sa ? be_s32(sa + 0x14) : 0)), 0.0F);   // (s32s)
    DOV(it)->walked = 1;
    DOV(it)->hurt = 20;
    dosei_face(it, 0.0F);
    it->link.owner = SM_NO_ENTITY;
    it->art.life -= 60.0F;
    return --it->art.life <= 0.0F;   // it_80273130
}
static const u16 kDoseiVoices[3] = { 0x109, 0x10A, 0x10B };   // it_803F56B8
static bool dosei_dealt(World *w, Entity *it)
{
    melee_sfx_item_play(w, it, kDoseiVoices[rng_gameplay(w, entity_index(w, it), "dosei_voice", 3)], 0x7F, 0x40);
    if (IT(it)->msid == 5) {
        melee_item_bounce_off_victim(w, it);
        hitbox_clear_all(&it->hit);   // it_802725D4
    }
    return false;
}
static bool dosei_bounce(World *w, Entity *it) { melee_item_bounce_off_victim(w, it); return false; }
// --- the Freezie (itfreeze.c it_803F5D28): 0 sliding on the floor, 1 falling (its spawn, or off a floor), 2 held, 3 thrown (any floor
// breaks it), 4 / 5 the Icicle Mountain's own (it_8028EB88: not spawned here). Attrs: x4 its slide's speed, x8 its top speed, xC the
// slope's pull, x10 its slowing to x4. Any hit it deals, takes, clanks or meets a shield with breaks it (the ice is the hitbox's
// element) ---

typedef struct FreezeVars {
    f32 speed;     // x0: its slide's speed along x
    Vec3 normal;   // x4: the floor's normal (x 0 on a flat one)
} FreezeVars;
#define FZV(e) ((FreezeVars *)melee_item(e)->vars)

// ref: it_8027649C — the floor's angle (lbVector_Angle(normal, up), signed by the normal's x) times facing: the model's Z turn
static f32 freeze_floor_angle(const Entity *it)
{
    f32 nx = it->coll.floor_normal.x, ny = it->coll.floor_normal.y, len = melee_sqrtf(nx * nx + ny * ny);
    f32 c = len > 0.0F ? ny / len : 1.0F;
    if (c > 1.0F) c = 1.0F;
    else if (c < -1.0F) c = -1.0F;
    return melee_citem(it)->facing * (melee_acosf(c) * (nx < 0.0F ? -1.0F : 1.0F));
}
static void freeze_fall(World *w, Entity *it) { melee_item_set_state(w, it, 1); }   // it_8028F1D8
static void freeze_landed(World *w, Entity *it)   // it_8028EF34
{
    SELF(it) = v3(FZV(it)->speed, 0.0F, 0.0F);
    IT(it)->flags |= MIT_LIFE;
    melee_item_set_state(w, it, 0);
}
// ref: it_8028EDBC — on the floor: a slope (|normal x| over 0.1) starts it its way at x4 or pulls it by xC; a flat floor brings it
// back to x4 by x10 a frame; at most x8; it faces its slide; its speed along x is the slide times the normal's y
static void freeze0_phys(World *w, Entity *it)
{
    if (it->situation == SM_AIR) return;
    const u8 *sa = special(w, it);
    MeleeItem *m = IT(it);
    FreezeVars *v = FZV(it);
    f32 x4 = sa_f(sa, 4), x8 = sa_f(sa, 8);
    if (sm_absf(v->normal.x) > 0.1F) {
        if (v->speed == 0.0F) {
            m->facing = v->normal.x > 0.0F ? 1.0F : -1.0F;
            v->speed = x4 * m->facing;
        } else {
            v->speed = v->normal.x * sa_f(sa, 0xC) + v->speed;
        }
    } else if (sm_absf(v->speed) < x4) {
        v->speed = x4 * m->facing;
    } else if (v->speed > 0.0F) {
        v->speed -= sa_f(sa, 0x10);
    } else {
        v->speed += sa_f(sa, 0x10);
    }
    if (v->speed > x8) v->speed = x8;
    else if (v->speed < -x8) v->speed = -x8;
    if ((v->speed > 0.0F && m->facing < 0.0F) || (v->speed < 0.0F && m->facing > 0.0F)) m->facing *= -1.0F;
    set_facing(it, m->facing);
    SELF(it).x = v->speed * v->normal.y;
}
static bool freeze0_coll(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    FreezeVars *v = FZV(it);
    u32 mask;
    if (!melee_item_collide_ground_mask(w, it, &mask)) {
        set_air(it);
        freeze_fall(w, it);
        return false;
    }
    if (mask & SM_COLL_FLOOR) v->normal = v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F);   // it_80276408
    else v->normal.x = 0.0F;
    if (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) {   // a wall turns it round
        set_facing(it, -m->facing);
        v->speed = -v->speed;
        SELF(it).x = v->speed * v->normal.y;
    }
    m->rot.z = m->facing == -1.0F ? freeze_floor_angle(it) : -1.0F * freeze_floor_angle(it);
    return false;
}
// ref: itFreeze_UnkMotion1_Coll — falling: it lands as a thrown item does (it_8026E414) and slides on, the floor's normal kept
static bool freeze1_coll(World *w, Entity *it)
{
    air_thrown(w, it, freeze_landed);
    if (it->situation == SM_GROUND) FZV(it)->normal = v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F);
    return false;
}
static bool freeze3_coll(World *w, Entity *it) { return (melee_item_collide_air_ex(w, it, 0) & SM_COLL_FLOOR) != 0; }   // it_8026DAA8
static const MeleeItemState kFreezeStates[] = {
    { no_anim, freeze0_phys, freeze0_coll }, { no_anim, fall_phys, freeze1_coll }, { no_anim, NULL, NULL },
    { no_anim, fall_phys, freeze3_coll },
};
static const s8 kFreezeDescs[4] = { 0, 0, -1, 1 };
static void freeze_spawned(World *w, Entity *it)   // it_3F14_Logic17_Spawned
{
    FreezeVars *v = FZV(it);
    memset(v, 0, sizeof *v);
    set_facing(it, it->posture.pos.x > 0.0F ? -1.0F : 1.0F);
    v->normal.y = 1.0F;
    freeze_fall(w, it);
}
static void freeze_picked(World *w, Entity *it) { melee_item_set_state(w, it, 2); }
static void freeze_dropped(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 1); }
static void freeze_thrown(World *w, Entity *it) { IT(it)->flags |= MIT_DROP_UPDATE; melee_item_set_state(w, it, 3); }
static bool freeze_breaks(World *w, Entity *it) { (void)w, (void)it; return true; }

// --- the kinds ----------------------------------------------------------------------------------------------------------------------------

typedef struct ItcoKind {
    MeleeItemDef def;
    void (*spawned)(World *w, Entity *it);   // ItemLogicTable.spawned (Item_8026A810)
    bool heal;                               // eaten when picked up (ftpickupitem_8009447C): its heal in HealVars
} ItcoKind;

static const ItcoKind kKinds[] = {
    { { .kind = MIT_K_CAPSULE, .name = "capsule", .states = kCapsuleStates, .nstates = 7, .picked_up = capsule_picked,
        .thrown = capsule_thrown, .dropped = capsule_dropped, .entered_air = capsule_let_go, .dmg_dealt = capsule_struck,
        .dmg_received = capsule_struck, .clanked = capsule_struck, .reflected = capsule_struck, .hit_shield = capsule_hit_shield,
        .shield_bounced = capsule_shield_bounced, .descs = kCapsuleDescs }, capsule_spawned, false },
    { { .kind = MIT_K_BOX, .name = "box", .states = kBoxStates, .nstates = 8, .picked_up = box_picked, .thrown = box_thrown,
        .dropped = box_dropped, .dmg_dealt = box_struck, .dmg_received = box_hurt, .clanked = box_struck, .reflected = box_struck,
        .hit_shield = box_struck, .descs = kBoxDescs }, box_spawned, false },
    { { .kind = MIT_K_TARU, .name = "taru", .states = kTaruStates, .nstates = 8, .picked_up = taru_picked, .thrown = taru_thrown,
        .dropped = taru_dropped, .dmg_dealt = taru_struck, .dmg_received = taru_hurt, .clanked = taru_clanked,
        .reflected = taru_reflected, .hit_shield = taru_shielded, .draw_child = taru_draw_child, .descs = kTaruDescs }, taru_spawned,
      false },
    { { .kind = MIT_K_KUSUDAMA, .name = "kusudama", .states = kKusudamaStates, .nstates = 9, .picked_up = kusudama_picked,
        .thrown = kusudama_thrown, .dropped = kusudama_dropped, .dmg_dealt = kusudama_struck, .dmg_received = kusudama_hurt,
        .clanked = kusudama_struck, .reflected = kusudama_struck, .hit_shield = kusudama_struck, .descs = kKusudamaDescs,
        .anim_frames = 1 },
      kusudama_spawned, false },
    { { .kind = MIT_K_BAT, .name = "bat", .states = kSwungStates, .nstates = 5, .picked_up = swung_picked,
        .thrown = swung_released, .dropped = swung_released, .entered_air = swung_air, .dmg_dealt = swung_dealt,
        .reflected = swung_reflected, .clanked = swung_bounce, .hit_shield = swung_bounce, .shield_bounced = swung_shield_bounced,
        .descs = kBatDescs }, swung_spawned, false },
    { { .kind = MIT_K_SWORD, .name = "sword", .states = kSwungStates, .nstates = 5, .picked_up = swung_picked,
        .thrown = swung_released, .dropped = swung_released, .entered_air = swung_air, .dmg_dealt = swung_dealt,
        .reflected = swung_reflected, .clanked = swung_bounce, .hit_shield = swung_bounce, .shield_bounced = swung_shield_bounced,
        .descs = kSwordDescs, .anim_frames = 1 }, swung_spawned, false },
    { { .kind = MIT_K_HARISEN, .name = "harisen", .states = kFanStates, .nstates = 10, .picked_up = fan_picked,
        .thrown = fan_thrown, .dropped = fan_dropped, .entered_air = fan_air, .dmg_dealt = fan_dealt,
        .reflected = swung_reflected, .clanked = fan_dealt, .hit_shield = fan_dealt, .shield_bounced = swung_shield_bounced,
        .descs = kFanDescs, .anim_frames = 1, .draw_anim = true }, fan_spawned, false },
    { { .kind = MIT_K_STARROD, .name = "starrod", .states = kRodStates, .nstates = 6, .picked_up = rod_picked,
        .thrown = rod_thrown, .dropped = rod_dropped, .entered_air = rod_air, .dmg_dealt = rod_dealt,
        .reflected = swung_reflected, .clanked = rod_dealt, .hit_shield = rod_dealt, .shield_bounced = swung_shield_bounced,
        .descs = kRodDescs, .anim_frames = 1 }, rod_spawned, false },
    { { .kind = MIT_K_LIPSTICK, .name = "lipstick", .states = kLipStates, .nstates = 6, .picked_up = rod_picked,
        .thrown = rod_thrown, .dropped = rod_dropped, .entered_air = rod_air, .dmg_dealt = rod_dealt,
        .reflected = swung_reflected, .clanked = rod_dealt, .hit_shield = rod_dealt, .shield_bounced = swung_shield_bounced,
        .descs = kLipDescs, .anim_frames = 1 }, rod_spawned, false },
    { { .kind = MIT_K_L_GUN, .name = "l_gun", .states = kLGunStates, .nstates = 6, .picked_up = lgun_picked,
        .thrown = lgun_released, .dropped = lgun_released, .entered_air = lgun_air, .dmg_dealt = lgun_bounce,
        .reflected = swung_reflected, .clanked = lgun_bounce, .hit_shield = lgun_bounce, .shield_bounced = swung_shield_bounced,
        .descs = kLGunDescs, .anim_frames = 1 }, lgun_spawned, false },
    { { .kind = MIT_K_S_SCOPE, .name = "s_scope", .states = kSScopeStates, .nstates = 5, .picked_up = sscope_picked,
        .thrown = sscope_released, .dropped = sscope_released, .entered_air = sscope_air, .dmg_dealt = lgun_bounce,
        .reflected = swung_reflected, .clanked = lgun_bounce, .hit_shield = lgun_bounce, .shield_bounced = swung_shield_bounced,
        .descs = kSScopeDescs, .anim_frames = 1 }, sscope_spawned, false },
    { { .kind = MIT_K_S_SCOPE_BEAM, .name = "s_scope_beam", .states = kSBeamStates, .nstates = 10, .dmg_dealt = shot_ends,
        .clanked = shot_ends, .hit_shield = shot_ends, .absorbed = shot_ends, .reflected = swung_reflected,
        .shield_bounced = swung_shield_bounced,
        .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
        .anim_frames = 1, .draw_anim = true }, NULL, false },
    { { .kind = MIT_K_L_GUN_RAY, .name = "l_gun_ray", .states = kRayStates, .nstates = 1, .dmg_dealt = shot_ends,
        .clanked = shot_ends, .hit_shield = shot_ends, .absorbed = shot_ends, .reflected = ray_reflected,
        .shield_bounced = melee_ray_shield_bounced,
        .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
        .anim_frames = 1 }, NULL, false },
    { { .kind = MIT_K_F_FLOWER, .name = "f_flower", .states = kFFlowerStates, .nstates = 8, .picked_up = fflower_picked,
        .thrown = fflower_released, .dropped = fflower_released, .entered_air = fflower_air, .dmg_dealt = lgun_bounce,
        .reflected = swung_reflected, .clanked = lgun_bounce, .hit_shield = lgun_bounce, .shield_bounced = swung_shield_bounced,
        .descs = kFFlowerDescs, .anim_frames = 1, .draw_anim = true }, fflower_spawned, false },
    { { .kind = MIT_K_L_GUN_BEAM, .name = "l_gun_beam", .states = kFlameStates, .nstates = 1, .dmg_dealt = flame_on,
        .clanked = shot_ends, .hit_shield = shot_ends, .absorbed = flame_on, .reflected = flame_reflected,
        .shield_bounced = shot_ends,
        .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_PIERCE,
        .anim_frames = 1 }, NULL, false },
    { { .kind = MIT_K_STARROD_STAR, .name = "starrod_star", .states = kStarStates, .nstates = 1, .dmg_dealt = shot_ends,
        .clanked = shot_ends, .hit_shield = shot_ends, .absorbed = shot_ends, .reflected = star_reflected,
        .shield_bounced = star_shield_bounced, .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, .anim_frames = 1 }, NULL, false },
    { { .kind = MIT_K_LIPSTICK_SPORE, .name = "lipstick_spore", .states = kSporeStates, .nstates = 2, .dmg_dealt = shot_ends,
        .clanked = shot_ends, .hit_shield = shot_ends, .absorbed = shot_ends, .reflected = star_reflected,
        .shield_bounced = spore_shield_bounced, .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE, .descs = kSporeDescs,
        .anim_frames = 1 }, NULL, false },
    { { .kind = MIT_K_F_FLOWER_FLAME, .name = "f_flower_flame", .states = kFlowerStates, .nstates = 5, .picked_up = flower_picked,
        .dropped = flower_dropped, .entered_air = flower_air, .descs = kFlowerDescs, .anim_frames = 1, .draw_anim = true,
        .child_scale = true }, NULL, false },
    { { .kind = MIT_K_G_SHELL, .name = "g_shell", .states = kGShellStates, .nstates = 10, .picked_up = gshell_picked,
        .thrown = gshell_thrown, .dropped = gshell_dropped, .entered_air = gshell_let_go, .dmg_dealt = gshell_dealt,
        .dmg_received = gshell_hurt, .reflected = gshell_reflected, .clanked = gshell_clanked, .hit_shield = gshell_hit_shield,
        .shield_bounced = gshell_shield_bounced, .jumped_on = gshell_jumped, .draw_child = gshell_draw_child,
        .descs = kGShellDescs, .anim_frames = 1 }, gshell_spawned, false },
    { { .kind = MIT_K_R_SHELL, .name = "r_shell", .states = kRShellStates, .nstates = 8, .picked_up = rshell_picked,
        .thrown = rshell_thrown, .dropped = rshell_dropped, .entered_air = rshell_let_go, .dmg_dealt = rshell_dealt,
        .dmg_received = rshell_hurt, .reflected = rshell_reflected, .clanked = rshell_clanked, .hit_shield = rshell_hit_shield,
        .shield_bounced = gshell_shield_bounced, .jumped_on = rshell_jumped, .draw_child = gshell_draw_child,
        .descs = kRShellDescs, .anim_frames = 1 }, rshell_spawned, false },
    { { .kind = MIT_K_DOSEI, .name = "dosei", .states = kDoseiStates, .nstates = 12, .picked_up = dosei_picked,
        .thrown = dosei_thrown, .dropped = dosei_dropped, .entered_air = dosei_let_go, .dmg_dealt = dosei_dealt,
        .dmg_received = dosei_hurt, .reflected = swung_reflected, .clanked = dosei_bounce, .hit_shield = dosei_bounce,
        .shield_bounced = shield_bounce, .descs = kDoseiDescs, .anim_frames = 1, .draw_anim = true }, dosei_spawned, false },
    { { .kind = MIT_K_FREEZE, .name = "freeze", .states = kFreezeStates, .nstates = 4, .picked_up = freeze_picked,
        .thrown = freeze_thrown, .dropped = freeze_dropped, .dmg_dealt = freeze_breaks, .dmg_received = freeze_breaks,
        .clanked = freeze_breaks, .hit_shield = freeze_breaks, .absorbed = freeze_breaks, .reflected = swung_reflected,
        .shield_bounced = shield_bounce, .descs = kFreezeDescs }, freeze_spawned, false },
    { { .kind = MIT_K_HEART, .name = "heart", .states = kHeartStates, .nstates = 5, .picked_up = heart_picked,
        .dropped = heart_dropped, .entered_air = heart_air, .descs = kNoAnim }, heart_spawned, true },
    { { .kind = MIT_K_TOMATO, .name = "tomato", .states = kTomatoStates, .nstates = 6, .picked_up = tomato_picked,
        .dropped = tomato_dropped, .entered_air = tomato_air, .descs = kNoAnim }, tomato_spawned, true },
};

static const ItcoKind *kind_of(s32 kind)
{
    for (size_t i = 0; i < SM_ARRAY_COUNT(kKinds); i++)
        if (kKinds[i].def.kind == kind) return &kKinds[i];
    return NULL;
}

const MeleeItemDef *melee_itco_def(s32 kind)
{
    const ItcoKind *k = kind_of(kind);
    return k ? &k->def : NULL;
}

u64 melee_itco_mask_default(void)
{
    u64 m = 0;
    for (size_t i = 0; i < SM_ARRAY_COUNT(kKinds); i++)
        if (kKinds[i].def.kind < MELEE_ITCO_KINDS) m |= 1ull << kKinds[i].def.kind;   // (not the items' own items)
    return m;
}

bool melee_itco_heals(const World *w, const Entity *it, s32 *amount)
{
    const ItcoKind *k = it->kind == SM_KIND_ARTICLE && melee_citem(it)->article >= MELEE_ART_COMMON ? kind_of(it->art.kind) : NULL;
    (void)w;
    if (!k || !k->heal) return false;
    if (amount) *amount = ((const HealVars *)melee_citem(it)->vars)->heal;
    return true;
}

// --- match setup ------------------------------------------------------------------------------------------------------------------------

void melee_itco_load(const DataArena *a, MatchAssets *ma, DataAddr pub)
{
    memset(&s_block, 0, sizeof s_block);
    for (s32 k = 0; k < MELEE_ITCO_ARTS; k++) s_block.arts[k].kind = -1;
    if (!pub) return;
    DataAddr list = be_u32(data_ptr(a, pub) + 4);   // itPublicData x4: it_804D6D24, the common kinds' Articles
    for (s32 k = 0; list && k < MELEE_ITCO_ARTS; k++) {
        const ItcoKind *ik = kind_of(k);
        DataAddr ar = be_u32(data_ptr(a, list + 4u * (u32)k));
        if (!ik || !ar) continue;
        melee_article_load(a, ma, ar, k, ik->def.name, &s_block.arts[k]);
    }
}

// ref: gr/ground.c:Ground_801C28CC (weight[j] = grGroundParam's s16 [0x35 + j] * the stage row's s16 [0xD + j]) and Ground_801C2AE8
// ((0.01 * grGroundParam.x68) * (0.01 * the row's x18)); the row is the one of the stage's StKind (GroundParam.stage_params at 0xB0,
// stage_param_count at 0xB4, rows of 0x64)
void melee_itco_stage(const DataArena *a, DataAddr grparam, s32 stkind)
{
    memset(s_block.weight, 0, sizeof s_block.weight);
    s_block.spawn_mul = 0.0F;
    s_block.stage = 0;
    if (!grparam) return;
    const u8 *gp = data_ptr(a, grparam);
    DataAddr rows = be_u32(gp + 0xB0);
    s32 n = be_s32(gp + 0xB4);
    for (s32 i = 0; rows && i < n; i++) {
        const u8 *row = data_ptr(a, rows + 0x64u * (u32)i);
        if (be_s32(row) != stkind) continue;
        for (s32 j = 0; j < MELEE_ITCO_KINDS; j++)
            s_block.weight[j] = (s32)be_s16(gp + 2u * (u32)(0x35 + j)) * (s32)be_s16(row + 2u * (u32)(0xD + j));
        s_block.spawn_mul = (0.01F * (f32)be_s16(gp + 0x68)) * (0.01F * (f32)be_s16(row + 0x18));
        s_block.stage = 1;
        return;
    }
}

DataAddr melee_itco_block(DataArena *a) { return data_arena_add(a, &s_block, sizeof s_block); }

// --- the spawner (itspawn.c) ------------------------------------------------------------------------------------------------------------

typedef struct PickTable {
    s32 n;
    s32 total;                     // ItemPickTable.x8
    s32 kind[MELEE_ITCO_KINDS];    // x4
    s32 cum[MELEE_ITCO_KINDS];     // xC: the running total before each
} PickTable;

static u64 item_mask(const MeleeWorld *mw) { return (u64)mw->item_mask_hi << 32 | mw->item_mask_lo; }
static s32 item_freq(const MeleeWorld *mw) { return (s32)(mw->item_freq & 7) - 1; }   // -1: no spawner
// ref: itspawn.c:it_8026D324 — the kind is switched on (and the match has items)
static bool kind_on(const World *w, s32 kind)
{
    const MeleeWorld *mw = (const MeleeWorld *)w->game_ext[SM_GAME_MELEE];
    return item_freq(mw) >= 0 && kind >= 0 && kind < 64 && ((item_mask(mw) >> kind) & 1);
}
#define ITEM_INIT 8u

// ref: gm/gmvs.c:get_unk_float (gm_8016AE94): the weights' scale by the number of players (gm_8016B558: the slots in play)
static f32 player_weight(const World *w)
{
    u32 ports = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if ((e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->fighter.port >= 0 && e->fighter.port < 32)
            ports |= 1u << e->fighter.port;
    }
    s32 n = 0;
    for (; ports; ports &= ports - 1) n++;
    return n == 3 ? 1.1F : n == 4 ? 1.2F : 1.0F;
}

// ref: itspawn.c:it_8026CB9C (first = 0: the spawner's table it_804A0E30.x4) / it_8026CD50 (first = It_Kind_BombHei: the drop table
// it_804A0E50): the switch's kinds with a weight, each weighted (s32)(scale * weight + 0.99)
static void build_table(const World *w, s32 first, PickTable *t)
{
    const ItcoBlock *b = block(w);
    const MeleeWorld *mw = melee_world((World *)w);
    u64 mask = item_mask(mw);
    f32 scale = player_weight(w);
    memset(t, 0, sizeof *t);
    if (!b || !b->stage) return;
    for (s32 k = first; k < MELEE_ITCO_KINDS; k++) {
        if (!((mask >> k) & 1) || b->weight[k] == 0) continue;
        t->kind[t->n] = k;
        t->cum[t->n] = t->total;
        t->n++;
        t->total = (s32)((f32)t->total + (scale * (f32)b->weight[k] + 0.99F));
    }
}

static s32 count_kind(const World *w, s32 kind)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_MELEE && melee_citem(e)->article >= MELEE_ART_COMMON &&
            (kind < 0 ? e->art.kind != MIT_K_FOODS : e->art.kind == kind))
            n++;
    }
    return n;
}

// ref: itspawn.c:it_8026C75C — a kind from the table by HSD_Randi(total) (it_8026C65C's bisection: the last entry at or under the
// draw); while no Poke Ball may come (Item_804A0C64.x1C >= x20, or it is switched off) a Poke Ball last in the table is left out
static s32 pick(World *w, PickTable *t, const char *purpose)
{
    const MeleeWorld *mw = melee_world(w);
    if (t->total == 0) return -1;
    bool no_ball = count_kind(w, MIT_K_M_BALL) >= (s32)ItemCommonData_xC(itco(w)) || !((item_mask(mw) >> MIT_K_M_BALL) & 1);
    s32 n = t->n, total = t->total;
    if (no_ball && t->kind[n - 1] == MIT_K_M_BALL) {
        if (n - 1 < 1) return -1;
        total = t->cum[n - 1];
        n--;
    }
    s32 r = (s32)rng_gameplay(w, -1, purpose, (u32)total);
    s32 i = 0;
    while (i + 1 < n && t->cum[i + 1] <= r) i++;
    return t->kind[i];
}

s32 melee_itco_pick_drop(World *w, const char *purpose)
{
    PickTable t;
    build_table(w, MIT_K_BOMBHEI, &t);
    return pick(w, &t, purpose);
}

// ref: gr/stage.c:Stage_80224FDC — up to 21 tries at a random item spot (general points 0x7F + HSD_Randi(n), n = 21 down to 1), then
// the players' spawn points (Ground_801C2D24(HSD_Randi(4)): while one is missing, again over 0 .. the missing one's index)
static bool find_point(const World *w, s32 id, Vec3 *out)
{
    const Stage *st = world_stage(w);
    for (s32 i = 0; st && i < st->npoints; i++) {
        const StagePoint *p = &st->points[i];
        if ((id >= 0x7F && p->kind == SM_POINT_ITEM && p->game_kind == id) ||
            (id < 4 && p->kind == SM_POINT_SPAWN && p->game_kind == id)) {
            *out = p->pos;
            return true;
        }
    }
    // ref: Ground_801C2D24: a missing player point 1 .. 3 is point 0's
    if (id >= 1 && id <= 3) return find_point(w, 0, out);
    return false;
}

static bool item_spot(World *w, Vec3 *out)
{
    for (s32 n = 0x15; n != 0; n--)
        if (find_point(w, (s32)rng_gameplay(w, -1, "item_spot", (u32)n) + 0x7F, out)) return true;
    s32 n = 4;
    while (n != 0) {
        s32 r = (s32)rng_gameplay(w, -1, "item_spot", (u32)n);
        if (find_point(w, r, out)) return true;
        n = r;
    }
    return false;
}

// ref: ftlib.c:ftLib_GetOpponentsDir(pos, NULL) (it_8026B684): toward most fighters (their camera bones), a tie by HSD_Randi(2)
static f32 opponents_dir(World *w, Vec3 pos)
{
    s32 r = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER) continue;
        Vec3 c = f->posture.pos;
        if (f->game == SM_GAME_MELEE) {
            const u8 *at = melee_attr(w, f);
            // fp->parts[] is indexed by joint: camera_zoom_target_bone names the joint itself (Fox's 22, its hurtbox bone 22 in the
            // trace; items_heal_tomato tick 417)
            s32 nj = melee_char(w, f)->skel.njoints, j = (s32)ftCo_DatAttrs_camera_zoom_target_bone(at);
            c = melee_joint_point(w, f, j >= 0 && j < nj ? j : 0, v3(ftCo_DatAttrs_x170_x(at), ftCo_DatAttrs_x170_y(at), ftCo_DatAttrs_x170_z(at)));
        }
        r += c.x - pos.x < 0.0F ? -1 : 1;
    }
    if (r == 0) r = rng_gameplay(w, -1, "item_dir", 2) != 0 ? 1 : -1;
    return r < 0 ? -1.0F : 1.0F;
}

// ref: itspawn.c:it_8026D018 (the scene's start): the switch and the frequency (gm_8016AEA4 / gm_8016AE80); with any weight to
// draw from, the first wait: (range[1] - range[0]) * HSD_Randf() + range[0] frames (ItemCommonData.xFC by frequency), times the
// stage's scale
static void reset_timer(World *w, const char *purpose)
{
    MeleeWorld *mw = melee_world(w);
    const ItcoBlock *b = block(w);
    s32 fq = item_freq(mw);
    s32 r0 = ItemCommonData_xFC(itco(w), 2 * fq), r1 = ItemCommonData_xFC(itco(w), 2 * fq + 1);
    f32 rf = (f32)(rng_gameplay(w, -1, purpose, 0) & 0xFFFF) / 65536.0F;   // HSD_Randf
    s32 t = (s32)((f32)(r1 - r0) * rf + (f32)r0);
    t = (s32)((f32)t * b->spawn_mul);
    mw->item_timer = (u16)(t < 0 ? 0 : t > 0xFFFF ? 0xFFFF : t);
}

static void init(World *w)
{
    MeleeWorld *mw = melee_world(w);
    s32 fq = -1;
    u64 mask = 0;
    MeleeItemRulesFeed f;
    if (w->nentities > 0 && oracle(w, NULL, "item.rules", &f, sizeof f)) {
        fq = f.freq;
        mask = (u64)f.mask_hi << 32 | f.mask_lo;
    } else if (w->rules.items >= 1 && w->rules.items <= 5) {
        fq = w->rules.items - 1;
        mask = melee_itco_mask_default();
    }
    if (fq < 0 || fq > 4 || !block(w) || !block(w)->stage) fq = -1;
    mw->item_freq = (u8)(ITEM_INIT | (u32)(fq + 1));
    mw->item_mask_lo = (u32)mask, mw->item_mask_hi = (u8)(mask >> 32);
    if (fq < 0) return;
    PickTable t;
    build_table(w, 0, &t);
    if (t.total == 0) {
        mw->item_freq = ITEM_INIT;   // (it_8026D018_inline: nothing to draw, no spawner)
        return;
    }
    reset_timer(w, "item_timer0");
}

// ref: itspawn.c:fn_8026C88C — the wait runs out: a kind (it_8026C75C), a place (it_8026CB3C: Stage_80224FDC; the game then drops a
// place whose 10-unit box is in the stage, mpColl_8004D024: divergence melee.item.spot-clear), the item (Item_80268B18 with the
// initial collision; its appearing flash efSync 0x420), and the next wait
Entity *melee_itco_step(World *w)
{
    MeleeWorld *mw = melee_world(w);
    Entity *made = NULL;
    if (!(mw->item_freq & ITEM_INIT)) init(w);
    if (item_freq(mw) < 0) return NULL;
    if (--mw->item_timer != 0) return NULL;
    PickTable t;
    build_table(w, 0, &t);
    s32 kind = pick(w, &t, "item_kind");
    if (kind != -1) {
        Vec3 pos;
        if (item_spot(w, &pos)) {
            pos.z = 0.0F;
            f32 facing = opponents_dir(w, pos);
            made = melee_itco_spawn(w, kind, NULL, pos, facing);
            if (made) melee_gfx_at(w, made, 0x420, pos, 0.0F, 0.0F);
        }
    }
    reset_timer(w, "item_timer");
    return made;
}

Entity *melee_itco_spawn(World *w, s32 kind, const Entity *owner, Vec3 pos, f32 facing)
{
    // ref: item.c:Item_8026784C — the common items' cap (Item_804A0C64.x0 >= ItemCommonData.x0; the food's is its own, x8): no
    // item and no serial
    if (kind != MIT_K_FOODS && count_kind(w, -1) >= ItemCommonData_x0(itco(w))) return NULL;
    const ItcoKind *k = kind_of(kind);
    if (!k) {
        melee_item_take_serial(w);
        if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x700 | (u32)(kind & 0xFF)))
            fprintf(stderr, "melee: common item %d is not simulated (no item)\n", (int)kind);
        return NULL;
    }
    Entity *it = melee_item_spawn_common(w, kind, owner, pos, v3(0.0F, 0.0F, 0.0F), facing, false);
    if (!it) return NULL;
    if (k->spawned) k->spawned(w, it);   // Item_8026A810
    return it;
}

// ref: itdrop.c:it_8026F5C8 — an item out of a container: placed at the container's position (z 0) from its ECB's middle (it_8026BB88,
// the initial collision), facing most fighters, the spin's scale ItemCommonData.x70
static Entity *spawn_child(World *w, s32 kind, const Entity *parent, Vec3 pos)
{
    pos.z = 0.0F;
    f32 facing = opponents_dir(w, pos);
    Entity *it = melee_itco_spawn(w, kind, NULL, pos, facing);
    if (!it) return NULL;
    if (parent) {
        const Diamond *d = &parent->coll.diamond;
        Vec3 from = v3(parent->posture.pos.x, parent->posture.pos.y + 0.5F * (d->top + d->bottom), parent->posture.pos.z);
        it->posture.pos = pos;
        melee_item_initial_collision(w, it, from);
    }
    melee_item_spin_start(w, it, ItemCommonData_x70_float(itco(w)));
    return it;
}

// ref: it_2725.c:it_802728C8 (from Item_80269528 under ItemCommonData.x34): the child joint hidden when life % x44 == 0
bool melee_itco_blink_hidden(const World *w, const Entity *it)
{
    const MeleeItem *m = melee_citem(it);
    if (m->article < MELEE_ART_COMMON || !(m->flags & (MIT_LIFE | MIT_OWN_LIFE)) || (m->flags & MIT_HELD)) return false;
    const u8 *c = itco(w);
    s32 every = ItemCommonData_x44_float(c);
    if (it->art.life > (f32)ItemCommonData_x34(c) || every <= 0) return false;
    return (u32)(s32)it->art.life % (u32)every == 0;
}
