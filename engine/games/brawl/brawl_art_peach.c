// brawl_art_peach.c — Peach's weapons (ft_peach.rel module 103 in our dumps, sora_melee.rel's wnPeachKinopio*): the Parasol's umbrella (wnPeachUmbrella,
// kind 92; article 0), Toad (wnPeachKinopio, 93; article 1) and the spores Toad spits when he counters (wnPeachKinopioSpore, 94; article 2). The
// umbrella and Toad hang on Peach's hand (struct bone 101) and have no place or heading of their own; their scripts (the moveset's) are driven by her
// ("Set Anchored Article SubAction"). Toad's counter hit script makes six spores. Claim brawl.peach.articles.
#include "sm_xhit.h"
#include "brawl_article_int.h"
#include "brawl_kirby_copy.h"
#include "brawl_damage.h"
#include "brawl_hit.h"
#include "brawl_fxevent.h"

#include <string.h>
#include <stdlib.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"

bool brawl_peach_code(u8 code) { return code == BRAWL_ARTC_PUMBRELLA || code == BRAWL_ARTC_PKINOPIO || code == BRAWL_ARTC_PSPORE || code == BRAWL_ARTC_TURNIP; }


// --- the Vegetable's turnip (an item in the game: the probe's kind 1086, itKind 86; claims brawl.peach.turnip.*) ------------------------------------------
// SpecialLw's pull makes it on its first frame (the lottery: soUtilityLotService::lotSimple, randi(IC 24001 = 80) == 0 picks one of the uncommon items instead,
// Bob-omb, Mr. Saturn or a Beam Sword by the weights of paramSpecialUniqItemTable; those are not made, divergence brawl.peach.veg-rare). The item's own code and
// params (ItmDaikon, in the item files, are not read here: the machine below is the probe's, as Link's Remote Bomb and Snake's grenade): in her hand (state 2, motion
// 1) it follows RHaveN; a throw (Throw Item, 1F 0E / 1F 01 of the LightThrow* motions) lets it go at the event's offset, state 5 / motion 3, with a speed the motion
// gives (fitted on the probe's throws) under gravity 0.051 with 0.0025 of friction on x; the thrown turnip's hit (bone 0, radius 2.4, angle 30, growth 35, base 30)
// makes it bounce off (speed x -0.12 and y 0.12 + 1.3) and drop its hitbox; touching a floor ends it (state 6, motion 5: one frame, at the floor + 0.5).
#define TP_HAVE 2
#define TP_THROWN 5
#define TP_END 6
#define TP_BOOM 7   // (the Bob-omb's blast: the probe's state 7, motion 4)
#define TPM_BOOM 4
#define TP_LIE 4    // (the Beam Sword lying on the floor: the probe's state 4, motion 5)
#define TPM_LIE 5
#define TP_REST 9   // (Mr. Saturn lying on the floor after his bounces: the probe's state 9, motion 7)
#define TPM_REST 7
#define TP_FALL 3   // (pushed off a floor's edge as it lay: the BaseItem fall, state 3 motion 2 as the banana's; claim brawl.item.lying-fall)
#define TPM_FALL 2
#define TPM_HAVE 1
#define TPM_THROWN 3
#define TPM_END 5
#define TP_HAND_BONE 101   /* RHaveN */
#define TP_GRAVITY 0.051F
#define TP_FRICTION 0.0025F
#define TP_TERMINAL 1.8F   /* its fall speed at most */
#define TP_RADIUS 0.5F     /* the floor test's: the item rests 0.5 above it */
#define tp_turn(x) (&(x)->ra_float[6])   /* its posture's turn (degrees about x, y, z) and the turn a frame (RA-Float 9..11): the throw's spin, brawl_item_spin_throw */
#define tp_spin(x) (&(x)->ra_float[9])

static void tp_spin_clear(BrawlArtExt *x)
{
    for (int i = 6; i < 12; i++) x->ra_float[i] = 0.0F;
}

// (the item's constants: the turnip's or one of the uncommon items', brawl_art_items.c; the row index is la_int[12])
// The physical constants of the row are the item's own parameters when the world has them (brawl_itemparam.h; claim brawl.item.param-block): gravity f[7], fall limit f[8],
// the x friction f[34], the floor test's centre height f[19] and the throw scale f[1] (x gets its square, y itself); the row's literals are the fits they replaced
static const BrawlLightItem *it_of(const World *w, const BrawlArtExt *x)
{
    static BrawlLightItem s;
    s = kBrawlLightItems[x->la_int[12]];
    if (brawl_itm_have(w)) {
        s.gravity = brawl_itm_f(w, s.itkind, BIF_GRAVITY, s.gravity);
        s.terminal = brawl_itm_f(w, s.itkind, BIF_FALL, s.terminal);
        s.friction = brawl_itm_f(w, s.itkind, BIF_FRICTION, s.friction);
        s.radius = brawl_itm_f(w, s.itkind, BIF_REST_Y, s.radius);
        s.sy = brawl_itm_f(w, s.itkind, BIF_THROW_SCALE, s.sy);
        s.sx = s.sy * s.sy;
        s.trait = (u32)brawl_itm_i(w, s.itkind, BII_TRAIT, (s32)s.trait);
    }
    return &s;
}

static Entity *turnip_of(World *w, const Entity *owner, s32 status)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (brawl_is_article(a) && article_owner(w, a) == owner && brawl_cart(a)->code == BRAWL_ARTC_TURNIP && !brawl_cart(a)->remove &&
            brawl_cart(a)->status == status)
            return a;
    }
    return NULL;
}

// ItemManage.haveItem's answers for the common statuses' item terms (as brawl_link_held): the turnip in her hand is item kind 86, its wait animation 5 and its trait
// word 8 (the light throw)
bool brawl_peach_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait)
{
    Entity *a = turnip_of(w, e, TP_HAVE);
    if (!a) return false;   // (any fighter's: a caught turnip is his, claim brawl.item.catch)
    *kind = it_of(w, brawl_art(a))->itkind;
    *wait_kind = it_of(w, brawl_art(a))->wait_kind;
    *trait = it_of(w, brawl_art(a))->trait;
    return true;
}

// The hand's holding animation of the item in the fighter's hand (brawl_item_hand_sub)
s32 brawl_peach_hand_sub(const World *w, const Entity *e)
{
    Entity *a = turnip_of((World *)w, e, TP_HAVE);
    if (!a) return 0;
    s32 st = brawl_cext(e)->status;
    return st >= 0x9E && st <= 0xA3 ? it_of(w, brawl_art(a))->hand_sub : 0;   // (the swing statuses Item_Swing .. Item_Swing_S4_Hold; ItemHandHave in the other holds is the rest hand)
}

// Where the held turnip is: her RHaveN node, the item's origin a little off it once its pull animation has settled (the hold's offset, fitted on the probe's wait with
// it: local (0.4235, -0.0705, -0.2190) from the item's frame 36; the 30 frames before it ride the node itself and the six after blend, by a ramp here)
static void bomb_boom(World *w, Entity *a, bool floor);
static bool turnip_hand(World *w, Entity *a, Vec3 *out, bool bare)
{
    Entity *o = article_owner(w, a);
    Mat43 m[SM_MAX_BONES];
    if (!o) return false;
    s32 bone = brawl_have_node(w, o, brawl_skel_pose(w, o, m));   // (Peach's 101; a fighter who caught it: his own RHaveN)
    if (bone < 0) return false;
    f32 k = bare ? 0.0F : (brawl_art(a)->frame / it_of(w, brawl_art(a))->step - 29.0F) / 6.0F;
    k = k < 0.0F ? 0.0F : k > 1.0F ? 1.0F : k;
    // (another fighter's hand: his node's frame differs; the offset fitted on the probe's catch by Fox, divergence brawl.item.catch-hand)
    f32 ox = 0.4286F, oy = -0.0265F, oz = -0.2178F;
    if (brawl_char(w, o)->base.kind != 0x0C) ox = -0.1F, oy = -0.25F, oz = 0.0F;
    *out = mat43_apply(&m[bone], v3(ox * k, oy * k, oz * k));
    return true;
}

// The model of a turnip in her hand is turned as her hand is (the item hangs by its leaves from RHaveN: the game's frames show it raised leaves up in the pull and
// hanging in the hold), the position being brawl_peach_late's. Render only (brawl_art_pose); divergence brawl.peach.turnip-hand covers the offset.
bool brawl_peach_hold_root(const World *w, const Entity *a, Mat43 *root)
{
    const Entity *o = article_owner((World *)w, a);
    Mat43 m[SM_MAX_BONES];
    if (!o) return false;
    s32 bone = brawl_have_node(w, o, brawl_skel_pose(w, o, m));
    if (bone < 0) return false;
    for (int r = 0; r < 3; r++) {
        f32 l = sm_sqrtf(m[bone].m[r][0] * m[bone].m[r][0] + m[bone].m[r][1] * m[bone].m[r][1] + m[bone].m[r][2] * m[bone].m[r][2]);
        if (l < 1e-6F) return false;
        for (int c = 0; c < 3; c++) root->m[r][c] = m[bone].m[r][c] / l;
    }
    return true;
}

static void turnip_enter(World *w, Entity *a, int st, int mot)
{
    // (coming to lie, the Beam Sword or Mr. Saturn: the lying motion's script sets the life, 65 04 of ItmBeamSwordParam 1400, ItmDoseisanParam 1500; claim brawl.item.life)
    if ((st == TP_LIE || st == TP_REST) && brawl_art(a)->status != st) brawl_art(a)->la_int[18] = it_of(w, brawl_art(a))->itkind == 19 ? 1500 : 1400;
    brawl_art_change_status(w, a, st);
    brawl_art_change_motion(w, a, mot);
    brawl_art(a)->frame = 0.0F;
    brawl_art(a)->rate = (st == TP_HAVE || !it_of(w, brawl_art(a))->fly_step) ? it_of(w, brawl_art(a))->step : it_of(w, brawl_art(a))->fly_step;   // (an item's animation may step faster than 1: Mr. Saturn's 10, the Bob-omb's held 5)
}

// The item motions' own smoke (11 00 with node -1, as Link's bomb: ef_common[34] EraseSmoke when the end begins, ef_common[51] BoundSmoke as well when it
// ended on a floor; a drop and the blast zone make the erase alone; probe sp_peach_lw_*; claim brawl.peach.turnip-fx)
static void turnip_end(World *w, Entity *a, bool floor)
{
    const Vec3 z = v3(0.0F, 0.0F, 0.0F);
    turnip_enter(w, a, TP_END, TPM_END);
    if (floor) brawl_art_effect(w, a, 51u, -1, z, z, 1.0F, false, false);
    brawl_art_effect(w, a, 34u, -1, z, z, 1.0F, false, false);
}

// Pushed off its floor's edge by the item jostle (brawl_art_items.c brawl_item_lying_push): the Beam Sword or Mr. Saturn falls from rest without hitboxes from the
// next tick (TP_FALL, the flight's gravity and floor; claim brawl.item.lying-fall, not recorded for these items)
f32 brawl_turnip_rest(const World *w, const Entity *a) { return it_of(w, brawl_cart(a))->radius; }

void brawl_turnip_fall(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
    x->speed[0] = x->speed[1] = 0.0F;
    x->ground = 0;
    x->la_int[0] = 0;
    a->posture.pos_prev = a->posture.pos;
    turnip_enter(w, a, TP_FALL, TPM_FALL);
    x->la_int[19] = 1;
}

// The item kind of a turnip-machine item lying on the floor (the Beam Sword, Mr. Saturn; the item jostle, brawl_jostle.c), -1 otherwise
s32 brawl_turnip_lying_kind(const World *w, const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return x->code == BRAWL_ARTC_TURNIP && !x->remove && (x->status == TP_LIE || x->status == TP_REST) ? it_of(w, x)->itkind : -1;
}

// A turnip in flight can be caught by whoever stands before it (claim brawl.item.catch): the thrown state
bool brawl_turnip_catchable(const Entity *a)
{
    const BrawlArtExt *x = brawl_art(a);
    // (a light item lying on the floor too: the Beam Sword after its lob, Mr. Saturn after his bounces: the pickup is the same area search; claim brawl.item.pickup-lying)
    return x->code == BRAWL_ARTC_TURNIP && !x->remove && (x->status == TP_THROWN || x->status == TP_LIE || x->status == TP_REST);
}

// 1F 00 Pickup Item of the fighter `e` on the flying turnip `a`: it is his (owner and credit), in his hand: state 2, motion 1 from its frame 0 (the probe's catch by
// Fox: anim_frame 0 and the item's place where it flew in the tick of the event, its hitbox gone); it follows his RHaveN from the next tick (brawl_peach_late) and his
// throws send it as hers (brawl_peach_throw_item)
void brawl_turnip_take(World *w, Entity *e, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    article_hand_over(w, a, e);
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
    x->speed[0] = x->speed[1] = 0.0F;
    x->detached = 0;
    x->connected = 0;
    x->la_int[0] = 0;
    x->la_int[8] = 1;   // (taken: its place is the hand's from the next tick on)
    tp_spin_clear(x);
    turnip_enter(w, a, TP_HAVE, TPM_HAVE);
}

// SpecialLw's init (ftPeachStatusUniqProcessSpecialLw::initStatus 0x81099A54): the lottery, then the pull's first frame makes the item
void brawl_peach_lw_init(World *w, Entity *e)
{
    BrawlExt *xo = brawl_ext(e);
    s32 lot = (s32)rng_gameplay(w, entity_index(w, e), "peach_lot", 80);
    xo->ra_int[2] = -1;   // RA-Basic 2: -1 the plain turnip (79 in 80), else the uncommon item's kind (lotTable's pick; the script's 1F 08 Generate Item)
    u32 art = 3;
    if (lot == 0) {
        // ref: soUtilityLotService::lotTable (0x80799364): one randf over the weights of paramSpecialUniqItemTable ({itKind, weight}: Bob-omb 6 / 2, Mr. Saturn 19 / 3,
        // Beam Sword 4 / 1): the first row whose running sum reaches total x r (claim brawl.item.light.lot)
        f32 r = brawl_randf(w, e, "peach_lot_table") * 6.0F;
        s32 kind = r <= 2.0F ? 6 : r <= 5.0F ? 19 : 4;
        xo->ra_int[2] = kind;
        art = kind == 19 ? 4u : kind == 6 ? 5u : 6u;
    }
    if (!turnip_of(w, e, TP_HAVE)) {
        brawl_art_make(w, e, art, NULL);
        // Fighter::notifyHaveItem: ef_common[53] ItemGet on her hand node (probe sp_peach_lw*; claim brawl.peach.turnip-fx)
        brawl_art_effect(w, e, 53u, TP_HAND_BONE, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
        brawl_sound_play(w, e, BSND_ITEM_GET);   // (its sound with the effect: the item taken in the hand; claim brawl.peach.turnip-sound)
    }
}

static void turnip_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    // the face: Item::notifyEventAnimCmd (0x809916FC) draws a randf at the pull, 1 in 64 or so a stitch face (the probe's hitbox power 30 in place of 2)
    brawl_art(a)->la_int[1] = it_of(w, brawl_art(a))->itkind == 86 && brawl_randf(w, owner, "peach_face") >= 0.984375F ? 1 : 0;   // (the other items draw no face: probe sp_peach_lw_rare_saturn)
    brawl_art(a)->visible = 0;   // (not drawn until it has a place at her hand, frame 1: its position starts at the origin, the stage centre)
    a->posture.facing = 1;
    a->situation = SM_AIR;
    a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
    *motion0 = TPM_HAVE;
    *status0 = TP_HAVE;
}

// The thrown turnip's hitbox says power 2 (30 for a stitch face) and deals that plus 3 times its speed less 0.4 (the probe's 7.31 at speed 1.7876 and 7.27 at 1.7749,
// 36.8 for a stitch face at 1.8175; before the staleness bonus 1.05: 2 + 3 x 1.7876 - 0.4 = 6.963), so the hitbox's multiplier is that over the power
static f32 turnip_base(const World *w, const BrawlArtExt *x) { return x->la_int[1] ? 30.0F : it_of(w, x)->dmg_base; }
static f32 turnip_mul(const World *w, const BrawlArtExt *x)
{
    f32 v = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
    return (turnip_base(w, x) + it_of(w, x)->dmg_k * v - 0.4F) / turnip_base(w, x);   // (Mr. Saturn: 3 + 1.5 v - 0.4, the same 1.05 staleness bonus: claim brawl.item.light.saturn-hit)
}

// ref: Throw Item (1F 0E offsets, 1F 01 placed at the hand): by the throw's motion (the LightThrow* subactions 254..271 of her moveset)
// The turnip (or a pulled light item) let go from her hand with no speed of its own (a Half n Half swap, brawl_item_release): on the ground
// the down throw's drop at her feet (lying at once), but for the Bob-omb (its down throw sets it off) and Mr. Saturn (thrown up); in the air,
// or those two, its throw from the hand with no throw motion and its speed taken off
void brawl_peach_drop_item(World *w, Entity *owner)
{
    Entity *a = turnip_of(w, owner, TP_HAVE);
    if (!a) return;
    BrawlExt *fx = brawl_ext(owner);
    const s32 mot = fx->motion, kind = it_of(w, brawl_art(a))->itkind;
    const bool feet = owner->situation == SM_GROUND && kind != 6 && kind != 19;
    fx->motion = feet ? 258 : -1;
    brawl_peach_throw_item(w, owner, 0.0F, 0.0F, !feet);
    fx->motion = mot;
    if (!feet) brawl_art(a)->speed[0] = brawl_art(a)->speed[1] = 0.0F;
}

void brawl_peach_throw_item(World *w, Entity *owner, f32 ox, f32 oy, bool placed)
{
    Entity *a = turnip_of(w, owner, TP_HAVE);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    s32 mot = brawl_ext(owner)->motion;
    f32 lr = (f32)owner->posture.facing;
    brawl_item_throw_fx(w, owner, mot, TP_HAND_BONE);   // (claim brawl.peach.turnip-fx)
    brawl_sound_play(w, owner, BSND_ITEM_THROW);        // (claim brawl.peach.turnip-sound)
    // ref: ftValueAccesser::getVariableFloatCore cases 29..31 (the Throw Item event's IC-Basic 1029..1031): the fighter's item throw table row of the motion gives speed and angle, the
    // item's throw scale (brawl_art_items.c) the rest; the lifted table reproduces every fitted throw of the turnip (claim brawl.item.throw-table)
    f32 row[3];
    f32 vx = 0.0F, vy = 0.0F;
    bool drop = false, spike = false;
    if (mot == 258 || mot == 262) drop = true;                                                      // down: dropped
    else if (mot == 267 || mot == 271) spike = true;                                               // down in the air: thrown down
    else if (brawl_item_throw_row(w, mot, row)) {
        f32 sn, cs;
        brawl_sincos_rad(0.017453292F * row[1], &sn, &cs);   // (Vec2f::rot of (speed, 0): libm's sin and cos)
        vx = row[0] * cs, vy = row[0] * sn;
    } else vx = 1.21833F, vy = 0.53212F;
    const BrawlLightItem *it = it_of(w, x);
    bool floor_place = false;
    vx = brawl_itm_have(w) ? vx * it->sy * it->sy : vx * it->sx;   // (the throw scale applies in x twice, one multiplication each: the game scales the speed and then its x again; each item's throws are the turnip's table scaled: Mr. Saturn's probe throws all fit x1.3723 and x1.1714)
    vy *= it->sy;
    if (drop && it->drop_vy < 0.0F) {   // (the Bob-omb's down throw: it goes off where it is put, on the floor under her)
        a->posture.pos = v3(owner->posture.pos.x, owner->posture.pos.y + it->radius, 0.0F);
        a->posture.pos_prev = a->posture.pos;
        a->posture.facing = owner->posture.facing;
        x->detached = 1;
        x->speed[0] = x->speed[1] = 0.0F;
        bomb_boom(w, a, false);
        x->la_int[17] = 1;
        return;
    }
    if (drop && it->drop_vy > 0.0F) {   // (Mr. Saturn's down throw: he is placed on the floor under her and thrown straight up)
        drop = false;
        vx = 0.0F, vy = it->drop_vy;
        placed = false, ox = oy = 0.0F;
        floor_place = true;
        x->la_int[14] = 100;
    }
    Vec3 hand;
    if (placed && turnip_hand(w, a, &hand, true)) {
        a->posture.pos = hand;
        // (the sword thrown with Z leaves 5.206 further out and 1.395 higher than our hand node: the probe's first position of the flight, sp_peach_lw_rare_beamsword_throw;
        // the game's origin is not the node's -- the hold has another origin per item -- and the offset is a fit; divergence brawl.item.sword-throw-origin)
        if (it->itkind == 4 && mot == 254) a->posture.pos.x += lr * 5.206F, a->posture.pos.y += 1.395F;
    }
    else if (floor_place) a->posture.pos = v3(owner->posture.pos.x, owner->posture.pos.y + it->radius, 0.0F);
    else a->posture.pos = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = owner->posture.facing;
    x->detached = 1;
    x->atk_mul = 1.0F;
    x->speed[0] = lr * vx;
    x->speed[1] = vy;
    if (drop) {   // placed on the floor: it ends at once, 0.5 above it
        a->posture.pos.y = owner->posture.pos.y + it->radius;
        a->posture.pos_prev = a->posture.pos;
        x->speed[0] = x->speed[1] = 0.0F;
        turnip_end(w, a, false);
        return;
    }
    x->la_int[0] = spike ? 1 : 0;
    x->la_int[13] = 0;   // (this throw's hit; its floor bounces: la_int[14], 100 + the count; the frames it has flown: la_int[15])
    x->la_int[14] = floor_place ? 100 : 0;
    x->la_int[15] = 0;
    if (spike) {   // (the thrown-down one leaves from further behind and higher than the Throw Item event says: fitted offsets)
        x->speed[1] = -1.8F;
        a->posture.pos.x += lr * 3.25F;
        a->posture.pos.y += 0.65F;
        a->posture.pos_prev = a->posture.pos;
    }
    turnip_enter(w, a, TP_THROWN, it->itkind == 4 ? 4 : TPM_THROWN);   // (the sword's flight is its motion 4: probe sp_peach_lw_rare_beamsword_throw)
    // its spin (BaseItem::setupThrowAttack: ItmParam f[3..5], the turnip 14, Mr. Saturn 55, the Bob-omb 15, the Beam Sword 20 degrees a frame about the view axis;
    // claim brawl.item.throw-spin): drawn only
    tp_spin_clear(x);
    brawl_item_spin_throw(w, it->itkind, x->speed[0], tp_spin(x));
    x->atk_mul = turnip_mul(w, x);
    if (it->itkind == 6 || it->itkind == 4) return;   // (the Bob-omb has no hitbox in the air; the Beam Sword's are not ported)
    if (it->itkind == 19) {
        // Mr. Saturn's two hitboxes (the probe's: radius 4, power 3, base 10 and growth 50; a victim in the air is launched at 361, a grounded one at 270 (slammed down); shield damage 42; hit
        // sound [0, 17]; claim brawl.item.light.saturn-hit)
        brawl_art_hitbox(w, a, 0, turnip_base(w, x), 361, 50.0F, 10.0F, 0.0F, 4.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_AIR, (1u << 22) | (17u << 9), 0);
        brawl_art_hitbox(w, a, 1, turnip_base(w, x), 270, 50.0F, 10.0F, 0.0F, 4.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND, (1u << 22) | (17u << 9), 0);
        a->hit.hb[0].shield_damage = a->hit.hb[1].shield_damage = it->shield_dmg;
        return;
    }
    brawl_art_hitbox(w, a, 0, turnip_base(w, x), 30, 35.0F, 30.0F, 0.0F, 2.4F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR, (1u << 22) | (17u << 9) | (1u << 6), 0);   // (hit sound type 17, level m: the probe's [1, 17], the green shell's snd_se_item_Greenshell_hit; claim brawl.peach.turnip-hit-sound)
    a->hit.hb[0].hitlag_mul = x->la_int[1] ? 0.37F : 0.4F;   // (the probe's hitbox data says 0.4: the victim stops 3 frames for 7.31, 2 for 6.13, 6.01 and 5.49: floor((IC 2020 + damage x IC 2019) x 0.4); a stitch face's 0.37 is a fit)
}

// --- the Bob-omb (itKind 6; the probe's sp_peach_lw_rare_bombhei_*) ---------------------------------------------------------------------------------------------------
static bool bomb_touches_fighter(World *w, Entity *a, f32 r)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER) continue;
        // (another game's fighter too: its game tests its body (the bomb flew through it and went off on nothing))
        if (f->game != SM_GAME_BRAWL) {
            if (f->hit.body.state < 2 && f->hit.body.timed < 2 && xg_grab_touch_loopback(w, a, f, a->posture.pos, a->posture.pos, r)) return true;
            continue;
        }
        const HitBody *body = &f->hit.body;
        if (body->state >= 2 || body->timed >= 2) continue;
        for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &f->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE) continue;
            if (hit_test_capsules(a->posture.pos, a->posture.pos, r, hu->wa, hu->wb, hu->radius)) return true;
        }
    }
    return false;
}

// It goes off: state 7, motion 4, its blast on from that tick (the probe's hitbox says radius 8, the contact test of the fighters' hurt parts takes 9.1: Peach, sliding into it, is hit
// on the game's tick with that and a tick late with 8; divergence brawl.item.bomb-radius) (radius 8, power 25 and 2.87986 per unit of speed it was going at, the probe's 36.32 at 3.35; 26.25 of the drop's, which
// hit Peach herself). ref: ItmBombhei's explosion hitbox, the probe's: angle 361, kbg 90, bkb 30, element 5, shield damage 2, hit sound [3, 11]
static void bomb_boom(World *w, Entity *a, bool floor)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlLightItem *it = it_of(w, x);
    f32 v = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
    if (floor) {   // (a floor sends its speed on bounced: the blast's end tick moves by it)
        x->speed[0] *= it->floor_k;
        x->speed[1] = -x->speed[1] * it->floor_k;
        brawl_sound_play(w, a, BSND_ITEM_LANDING);
    }
    // the blast's effects and sounds (the fxrec probe of sp_peach_lw_rare_bombhei_tilt, tick 313: ef_common[51] BoundSmoke at it when it met a floor, ef_common[24] PtcCommonBombA on its node
    // 2, the blast sound 80, the camera's quake; the landing sound 8114 is the floor's; claim brawl.item.light.bomb-fx)
    {
        const Vec3 z = v3(0.0F, 0.0F, 0.0F);
        if (floor) brawl_art_effect(w, a, 51u, -1, z, z, 1.0F, false, false);
        brawl_art_effect(w, a, 24u, 2, z, z, 1.0F, false, false);
        brawl_sound_play(w, a, 80);
        brawl_gfx_quake(w, a, 20);
    }
    x->la_int[2] = 0;
    x->la_int[6] = 0;
    x->la_int[17] = 0;
    turnip_enter(w, a, TP_BOOM, TPM_BOOM);
    x->rate = 0.0F;   // (the blast's frame holds at 0)
    x->atk_mul = (it->dmg_base + it->dmg_k * v) / it->dmg_base;
    brawl_art_hitbox(w, a, 0, it->dmg_base, 361, 90.0F, 30.0F, 0.0F, 9.1F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR, (1u << 22) | (11u << 9) | (3u << 6), 5);
    a->hit.hb[0].shield_damage = it->shield_dmg;
    x->la_int[16] = 0;
}

// The blast that hit holds the item for its victim's hitlag (the probe's state 7 lasts as long: 15 and 18 frames), as Link's bomb
static void bomb_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != TP_BOOM || !x->connected) return;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_HIT || ev->game[BRAWL_EV_ITEM] != (s32)a->art.id + 1) continue;
        s32 victim = ev->victim;
        if (victim < 0 || victim >= w->nentities) continue;
        x->la_int[2] = brawl_hitlag(w, &w->entities[victim], ev->damage, 1.0F);   // (every hit of the blast sets it again: Peach's, 7 frames after Fox's, restarts it at 18)
    }
    x->connected = 0;
}

// The turnip's step (brawl_art_move): in her hand it follows the hand; thrown it flies
static bool turnip_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status == TP_HAVE) {   // (it follows her hand in brawl_peach_late; its own animation loops over 119 frames)
        // the Bob-omb's fuse: 479 frames into the hold its motion turns to 9 (the probe's sp_peach_lw_rare_bombhei_hold, frame 0 at tick 719); what comes then (its blast in her
        // hand) the probe's 860 ticks did not reach
        if (it_of(w, x)->itkind == 6 && x->motion != 9 && ++x->la_int[16] >= 479) {
            brawl_art_change_motion(w, a, 9);
            x->frame = 0.0F;
            x->rate = 1.0F;
        }
        {
            f32 loop = x->motion == 9 ? 14.0F : it_of(w, x)->loop;   // (the fuse's motion loops over 14)
            if (x->frame >= loop) x->frame -= loop;
        }
        return true;
    }
    if (x->status == TP_BOOM) {   // the blast stands still for its hit's hitlag, then it ends: one more step of the speed it has (the end tick of the probe's)
        if (x->la_int[2] > 0) x->la_int[2]--;
        if (x->la_int[2] > 0) return true;
        const BrawlLightItem *it = it_of(w, x);
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        turnip_enter(w, a, TP_END, TPM_END);
        brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);   // (EraseSmoke as the end motion starts, as the turnip's)
        if (x->la_int[17]) return true;   // (a blast set off on the floor by a drop has nothing to step)
        f32 fr = x->speed[0] > 0.0F ? -it->friction : x->speed[0] < 0.0F ? it->friction : 0.0F;
        if (sm_absf(x->speed[0]) <= it->friction) x->speed[0] = 0.0F;
        else x->speed[0] += fr;
        x->speed[1] -= it->gravity;
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        return true;
    }
    if (x->status == TP_END) {
        brawl_sound_play(w, a, BSND_ITEM_VANISH);   // (snd_se_item_Item_vanish at the end motion's first frame: the tick it goes; probe sp_peach_lw_throw_*)
        brawl_art_remove(w, a);
        return true;
    }
    if (x->status == TP_LIE) {   // the sword lies: it slides on, 0.0517 a tick less
        if (x->frame >= it_of(w, x)->loop) x->frame -= it_of(w, x)->loop;
        f32 sp = sm_absf(x->speed[0]);
        x->speed[0] = sp <= 0.0517F ? 0.0F : x->speed[0] > 0.0F ? x->speed[0] - 0.0517F : x->speed[0] + 0.0517F;
        a->posture.pos.x += x->speed[0];
        a->kin.ch[0] = v3(x->speed[0], 0.0F, 0.0F);
        brawl_item_life_tick(w, a, &x->la_int[18]);   // (LA-Basic 18: its life on the floor)
        return true;
    }
    if (x->status == TP_REST) {   // lying on the floor: its animation loops over 120, it slides on at its x speed with the ground's friction 0.03 a tick (the first tick takes 0.01344)
        if (x->frame >= it_of(w, x)->loop) x->frame -= it_of(w, x)->loop;
        // it then walks on at 0.25 in the way it was going (the probe's sp_peach_lw_rare_saturn_tilt: 0.729 down to 0.25 by 0.03 a tick, then steady until a fighter stands in
        // its way and shoves it back; brawl.item.saturn-walk)
        f32 d = x->la_int[14] ? 0.01344F : 0.03F, dir = a->posture.facing < 0 ? -1.0F : 1.0F;
        x->la_int[14] = 0;
        f32 v = x->speed[0] * dir;
        v = v > 0.25F ? (v - d < 0.25F ? 0.25F : v - d) : (v + d > 0.25F ? 0.25F : v + d);
        x->speed[0] = v * dir;
        {   // (no walking off the floor: it stops at an edge)
            Vec2 from = { a->posture.pos.x + x->speed[0], a->posture.pos.y }, to = { a->posture.pos.x + x->speed[0], a->posture.pos.y - it_of(w, x)->radius - 1.0F }, at;
            s32 line;
            if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) x->speed[0] = 0.0F;
        }
        a->posture.pos.x += x->speed[0];
        a->kin.ch[0] = v3(x->speed[0], 0.0F, 0.0F);
        brawl_item_life_tick(w, a, &x->la_int[18]);
        return true;
    }
    if (x->status == TP_FALL && x->la_int[19]) {   // (pushed off in this tick: it falls from the next; its depth goes back to 0 as the jostle leaves it)
        x->la_int[19] = 0;
        a->posture.pos.z = x->j_z;
        return true;
    }
    if (x->status != TP_THROWN && x->status != TP_FALL) return true;
    x->la_int[15]++;
    if (x->frame >= it_of(w, x)->loop) x->frame -= it_of(w, x)->loop;   // (the thrown turnip's animation loops over 119 frames too)
    brawl_item_spin_step(tp_turn(x), tp_spin(x));   // (its hit's rebound and Mr. Saturn's floor bounces keep it: itKineticModuleImpl::characterBound clears the speeds only)
    // friction on x toward 0, gravity on y (a spike falls at its constant speed)
    const BrawlLightItem *it = it_of(w, x);
    f32 fr = x->speed[0] > 0.0F ? -it->friction : x->speed[0] < 0.0F ? it->friction : 0.0F;
    if (sm_absf(x->speed[0]) <= it->friction) x->speed[0] = 0.0F;
    else x->speed[0] += fr;
    if (!x->la_int[0]) {
        x->speed[1] -= it->gravity;
        if (x->speed[1] < -it->terminal) x->speed[1] = -it->terminal;
    }
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->posture.pos.z = x->status == TP_FALL ? x->j_z : 0.0F;
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    x->atk_mul = turnip_mul(w, x);   // (the power falls with the frames it has flown)
    return true;
}

// The floor under it: it ends 0.5 above the floor it meets while going down
static void turnip_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != TP_THROWN && x->status != TP_FALL) return;
    if (it_of(w, x)->itkind == 6 && bomb_touches_fighter(w, a, 1.14F)) {   // (the contact radius: between 0.03 and 2.97 by the probe's throw into Fox)
        bomb_boom(w, a, false);
        return;
    }
    // past the blast zone it ends (the probe: state 6 on the frame it is below Final Destination's -115)
    const Stage *st = world_stage(w);
    if (st && (a->posture.pos.x < st->blast.left || a->posture.pos.x > st->blast.right || a->posture.pos.y < st->blast.bottom || a->posture.pos.y > st->blast.top)) {
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
        x->speed[0] = x->speed[1] = 0.0F;
        turnip_end(w, a, false);
        return;
    }
    if (x->speed[1] > 0.0F) return;
    const BrawlLightItem *it = it_of(w, x);
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - it->radius }, to = { a->posture.pos.x, a->posture.pos.y - it->radius }, at;
    s32 line;
    if (it->floor_k > 0.0F) from.y += 0.01F;
    if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) return;
    // (Mr. Saturn's floor takes a contact only when he is a little under it: the probe's rest after his last bounce moved 0.0028 under the floor in one tick and was clamped the next)
    if (it->floor_k > 0.0F && to.y > at.y - 0.01F) return;
    a->posture.pos.y = brawl_item_floor_y(w, line, at, a->posture.pos.x) + it->radius + (it->floor_k > 0.0F ? 0.01F : 0.0F);
    if (it->itkind == 6) {   // the Bob-omb goes off on the floor
        bomb_boom(w, a, true);
        return;
    }
    if (it->itkind == 4) {
        // ref: itKineticModuleImpl::reflectSpeedBound (0x809C2C50, as the Power Suit piece's): the speed reflected about the floor, x by f[25] (0.68) and y by f[26]
        // (0.68); while the result is not slower than f[27] (1.1) it bounces on, spinning (the probe: a fall at 2.0 bounces up at 1.36, the next touch at 1.36 lies).
        // Claim brawl.item.light.sword-bounce
        f32 kx = brawl_itm_f(w, 4, 25, 0.68F), ky = brawl_itm_f(w, 4, 26, 0.68F), vmin = brawl_itm_f(w, 4, 27, 1.1F);
        f32 vx = x->speed[0] * kx, vy = -x->speed[1] * ky;
        if (sm_sqrtf(vx * vx + vy * vy) >= vmin) {
            brawl_art_effect(w, a, 51u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);   // (BoundSmoke, as the Power Suit piece's bounce)
            x->speed[0] = vx, x->speed[1] = vy;
            // (its spin turns the other way after the bounce: the game's frames, clockwise about 20 a frame down to the floor and counter-clockwise after; which code
            // turns it is not read)
            for (int i = 0; i < 3; i++) tp_spin(x)[i] = -tp_spin(x)[i];
            return;
        }
        // then it lies where it lands, sliding on
        x->speed[1] = 0.0F;
        x->ground = 1;
        tp_spin_clear(x);   // (it lies flat on the floor, the game's frames of sp_peach_lw_rare_beamsword_throw)
        turnip_enter(w, a, TP_LIE, TPM_LIE);
        return;
    }   // (Mr. Saturn rests 0.01 above the line the sweep reports)
    if (it->floor_k > 0.0F && x->status == TP_FALL) {   // (Mr. Saturn pushed off an edge lies where he lands, walking on: not recorded, divergence brawl.item.jostle)
        brawl_sound_play(w, a, BSND_ITEM_LANDING);
        x->speed[1] = 0.0F;
        x->la_int[14] = 1;
        turnip_enter(w, a, TP_REST, TPM_REST);
        x->rate = 2.0F;
        x->ground = 1;
        return;
    }
    if (it->floor_k > 0.0F) {
        // Mr. Saturn's floor (the probe's sp_peach_lw_rare_saturn_*): within his first 80 frames in the air a fast contact bounces him (both speeds x 0.68, y turned up), a slow one
        // (under 0.55 down) lays him on the floor (state 9, motion 7, sliding on at his x speed); after those frames the next contact ends him (state 6)
        bool slow = -x->speed[1] < 0.55F;
        // (the contacts the probe's throws show: the first bounces at any speed (a down throw counts as having bounced once: it ends at its first); later ones end it at 1.1 down or
        // more (1.2 in the up throw's and the hit throws' second; the tilt's second and third are 0.66 and 0.45: a bounce and the rest), a bounce under that, the rest under 0.55)
        bool hard = x->la_int[14] >= 100 && -x->speed[1] >= 1.1F;   // (la_int[14] - 100: bounces so far, below 100 the resting tick's flag)
        if (!hard) {
            for (u32 i = 0; i < SM_HITBOXES && slow; i++) a->hit.hb[i].state = SM_HB_OFF;
            brawl_sound_play(w, a, BSND_ITEM_LANDING);
            if (slow) {
                x->speed[1] = 0.0F;
                x->la_int[14] = 1;   // (the first resting tick takes a little less of the speed than the next)
                tp_spin_clear(x);
                turnip_enter(w, a, TP_REST, TPM_REST);
                x->rate = 2.0F;   // (its resting animation steps 2 a tick)
                x->ground = 1;
            } else {
                x->speed[0] *= it->floor_k;
                x->speed[1] = -x->speed[1] * it->floor_k;
                x->la_int[14] = 100;   // (one bounce more)
            }
            return;
        }
    }
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
    x->speed[0] = x->speed[1] = 0.0F;
    brawl_sound_play(w, a, BSND_ITEM_LANDING);   // (snd_se_item_Item_landing on the tick it touches the floor; itKineticModuleImpl::updateGroundFlag)
    turnip_end(w, a, true);
}

// After its hits (brawl_article.c Resolve): a thrown turnip that struck bounces off, its hitbox spent
static void turnip_resolve(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (it_of(w, x)->itkind == 6) {
        bomb_resolve(w, a);
        return;
    }
    if (x->status != TP_THROWN || !x->connected) return;
    const BrawlLightItem *it = it_of(w, x);
    if (it->itkind == 19) brawl_sound_play(w, a, 8322);   // (itDoseisanCustomizer::onNotifyEventCollisionAttackCheck: his hit's voice, with the hit sound 8102; probe sp_peach_lw_rare_saturn_throw)
    x->speed[0] = -it->bounce_k * x->speed[0];
    x->speed[1] = it->bounce_k * x->speed[1] + it->bounce_c;
    x->la_int[0] = 0;
    x->la_int[13] = 1;
    if (it->floor_k <= 0.0F) {   // (the turnip's hitbox is spent by its hit; Mr. Saturn's stays on)
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
    }
    x->connected = 0;
}

// ref: wnPeachKinopioSpore::activate (0x80A43038): Weapon::activate at the place the maker gives, lr the fighter's, then the first motion; the
// ftPeachTransactor::activeArticle (0x80A3BFE4) places a spore at Toad's hand (the struct's bone 101); its energy (kinetic type 32, the script's 0E 00 -> the
// ftPeachKineticTransactor-like wnPeachKinopioSporeKineticTransactor::changeKinetic, 0x80A43538): a speed IC 4000 + IC 4001 x randf (the spore's own block:
// 12 + 6 x r) along a heading IC 4003 degrees x randf x 0.5 off the horizontal (up or down: a second draw), turned to the facing. Claim brawl.peach.spore.
void brawl_peach_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from;
    BrawlArtExt *x = brawl_art(a);
    x->visible = 1;
    if (x->code == BRAWL_ARTC_TURNIP) {
        const BrawlArticleDef *td = brawl_art_def(w, a);
        x->la_int[12] = td ? brawl_light_item_index(td->wn_kind) : 0;
        x->rate = it_of(w, x)->step;
        turnip_start(w, owner, a, motion0, status0);
        return;
    }
    if (x->code != BRAWL_ARTC_PSPORE) {   // the umbrella and Toad: made without a place (the probe reads zeros)
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        return;
    }
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 b0 = 12.0F, b1 = 6.0F, k = 0.7F, ang = 100.0F;   // (the block's 4000..4003)
    if (d && d->nblk >= 4) {
        memcpy(&b0, &d->blk[0], 4);
        memcpy(&b1, &d->blk[1], 4);
        memcpy(&k, &d->blk[2], 4);
        memcpy(&ang, &d->blk[3], 4);
    }
    const BrawlArticleDef *td = brawl_art_def(w, from ? from : a);
    (void)td;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    const BrawlChar *c = brawl_char(w, owner);
    s32 hand = c->art[c->base.kind == 0x05 ? brawl_kirby_copy_art_index(w, owner, 13) : 1].bone;   // (Kirby's Toad: his article 13, its struct's bone his)
    Vec3 p = owner->posture.pos;
    if (hand >= 0 && (u32)hand < nb) p = mat43_apply(&m[hand], v3(0.0F, 0.0F, 0.0F));
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, 0.0F);
    a->posture.facing = owner->posture.facing;
    f32 e1 = b0 + b1 * brawl_randf(w, owner, "spore_speed");
    f32 sgn = brawl_randf(w, owner, "spore_side") < 0.5F ? 1.0F : -1.0F;
    f32 e2 = 0.5F * (0.017453292F * ang) * brawl_randf(w, owner, "spore_angle");
    f32 s, cs;
    brawl_sincos_rad(e2 * sgn, &s, &cs);
    x->speed[0] = e1 * cs;
    if (owner->posture.facing < 0) x->speed[0] = -(e1 * cs);
    x->speed[1] = e1 * s;
    x->accel[0] = k;   // (the energy's per-frame factor, IC 4002: its speed x 0.7)
}

// ref: wnPeachKinopioSporeKineticTransactor::updateEnergy (0x80A437C0), type 32: the speed times IC 4002 (0.7) each frame, then the move
bool brawl_peach_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_TURNIP) return turnip_move(w, a);
    if (x->code != BRAWL_ARTC_PSPORE) {   // (the hand's: nothing moves; an animation that doesn't loop holds its last frame: the umbrella's closing stops at its length, 15)
        const BrawlArticleDef *d = brawl_art_def(w, a);
        if (d && x->motion >= 0 && x->motion < BRAWL_ART_SUBS && d->clip[x->motion] && !(d->sub_flags[x->motion] & 0x02)) {
            f32 last = world_clip(w, d->clip[x->motion])->length;
            if (x->frame > last && last > 0.0F) x->frame = last;
        }
        return true;
    }
    x->speed[0] *= x->accel[0];
    x->speed[1] *= x->accel[0];
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

void brawl_peach_stage(World *w, Entity *a)
{
    if (brawl_art(a)->code == BRAWL_ARTC_TURNIP) turnip_stage(w, a);
}

void brawl_peach_resolve(World *w, Entity *a)
{
    if (brawl_art(a)->code == BRAWL_ARTC_TURNIP) turnip_resolve(w, a);
}


// ref: soItemManageModuleImpl::notifyEventAnimCmd type 12 (PSA 1F 0C, "Beam Sword Trail" in the tools' names) -> setHaveItemAction(action, rate): the held item's own action;
// 100 is the swing item's swing animation (a sword: motion 2 from its frame 0, 24 frames), which the swing's script asks for as its hitboxes start. The way back is the
// swing status's exit (ItemSwing::exitStatus: setHaveItemAction(5), the hold; brawl_peach_late below). Claim brawl.item.swing-action
void brawl_peach_item_action(World *w, Entity *e, s32 action)
{
    Entity *a = turnip_of(w, e, TP_HAVE);
    if (!a || !(it_of(w, brawl_art(a))->trait & 4u)) return;
    if (action == 100) {
        brawl_art_change_motion(w, a, 2);
        brawl_art(a)->frame = 0.0F;
        brawl_art(a)->rate = it_of(w, brawl_art(a))->step;
    }
}

// The held turnip rides her hand as the pose of this update leaves it
void brawl_peach_late(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Vec3 hand;
    if (x->code == BRAWL_ARTC_TURNIP && x->status == TP_HAVE && x->motion == 2) {   // (a swing item's swing animation ends with the swing status: back to the hold)
        const Entity *o = article_owner(w, a);
        s32 st = o ? brawl_cext(o)->status : 0;
        if (st < 0x9E || st > 0xA3) {
            brawl_art_change_motion(w, a, TPM_HAVE);
            x->frame = 0.0F;
        }
    }
    if (x->code == BRAWL_ARTC_TURNIP && x->status == TP_HAVE && x->motion == 9) x->rate = 1.0F;
    else if (x->code == BRAWL_ARTC_TURNIP) x->rate = x->status == TP_BOOM ? 0.0F : x->status == TP_REST ? 2.0F : (x->status != TP_HAVE && it_of(w, x)->fly_step) ? it_of(w, x)->fly_step : it_of(w, x)->step;   // (the made item's first motion change set 1; Mr. Saturn's animation steps 10)
    if (x->code == BRAWL_ARTC_TURNIP && x->status == TP_HAVE && x->frame > 0.0F && turnip_hand(w, a, &hand, false)) {
        a->posture.pos = hand;
        x->visible = 1;
    }
}

// The Bob-omb's blast hurts whoever stands in it, the fighter who threw it too (the probe's drop: it blows up under Peach and takes 26.25 off her)
bool brawl_peach_is_bomb(const BrawlArtExt *x)
{
    return x->code == BRAWL_ARTC_TURNIP && x->la_int[12] >= 0 && x->la_int[12] < BRAWL_LIGHT_ITEMS && kBrawlLightItems[x->la_int[12]].itkind == 6;
}
bool brawl_peach_hits_owner(const BrawlArtExt *x) { return brawl_peach_is_bomb(x) && x->status == TP_BOOM; }

// The Bob-omb's item hitlag in the trace: its blast's hold
s32 brawl_peach_item_hitlag(const BrawlArtExt *x) { return x->la_int[12] >= 0 && x->la_int[12] < BRAWL_LIGHT_ITEMS && kBrawlLightItems[x->la_int[12]].itkind == 6 && x->status == TP_BOOM ? x->la_int[2] : 0; }
