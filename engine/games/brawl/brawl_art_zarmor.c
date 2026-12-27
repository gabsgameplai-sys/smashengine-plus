// brawl_art_zarmor.c — the Power Suit pieces Zero Suit Samus's entrance leaves on the stage, as items (itKind 90, ItmSZeroSuitArmor; claims brawl.zss.armor,
// brawl.zss.armor-item).
//
// Her entrance makes eight armor pieces (wnSZerosuitArmor, article 3; brawl_article.c zss_armor_start / brawl_zss_armor_eject); the pieces 2, 6 and 7 also make a
// BaseItem of kind 90 (variation 0 / 1 / 2) where they are let go. Here the piece's article is that item (divergence brawl.zss.entrance). Its behaviour is data:
// item/ItmParam.pac's record of kind 90 (brawl_itemparam.h) and ItmCommonParam.pac's ItmSZeroSuitArmorParam (its motions' scripts):
//   gravity f[7] 0.074, fall limit f[8] 2.2, x friction f[34] 0.0025, rest height f[19] 1.6, throw scale f[1] 1, the bounce off a hit f[32] / f[33] (0.12, 1.25),
//   the thrown hit's speed damage f[38] + f[39] |v| (-0.4 + 1.6 x its speed), the trait word i[3] 0x201008 (8: a light item thrown with A), the
//   hold kind i[2] 4, the model scale f[40] 1.0;
//   the thrown motion's hitbox (06 15: damage 6, angle 361, growth 100, base 60, size 5 on node 0, normal, hit sound level 1 type 2, ground and air, shieldable);
//   its life (65 04: 1400 frames, counted while it lies on the floor: BaseItem::updateLifeTime), its landing sound 8126 (65 17) and the vanish sound 8111 (0A 05).
// It falls (item state 3), bounces once on the floor and lies there (state 4). Any fighter in reach takes it up with the item pick-up (Item_Pickup_Light: 1F 00
// Pickup Item, brawl_article.c brawl_item_pickup), holds it on his RHaveN (state 2) and throws it with the light throws (1F 0E / 1F 01 Throw Item: the thrower's
// throw table row, brawl_item_throw_row, scaled by f[1]); thrown (state 5) it flies under gravity with its hitbox up, bounces off the first fighter it hits
// (its hitbox spent) and lies again where it lands. Its life out, it goes (ef_common 34 EraseSmoke, sound 8111). A thrown piece past the blast lines goes too.
//
// The item's state in the article's work variables (the article's own action has no variables): RA-Basic 2 the item state (0 still held on her body / not an
// item), 3 its life, 4 the floor bounce done, 5 set on the tick it is taken or thrown (it stays where it was until the next), 6 its item id; RA-Float 0..2 its posture's turn
// (degrees about x, y, z) and 3..5 the turn a frame (the rotation energy of a throw, brawl.zss.armor-item); LA-Float 0 the thrown hit's speed damage.
#include "brawl_article_int.h"

#include <string.h>

#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"

enum { ZA_KIND = 90, ZA_HELD = 2, ZA_FALL = 3, ZA_LIE = 4, ZA_THROWN = 5 };
#define ZA_GRAVITY 0.074F
#define ZA_FALL_LIMIT 2.2F
#define ZA_FRICTION 0.0025F
#define ZA_REST 1.6F
#define ZA_LIFE 1400        // (ItmSZeroSuitArmorParam's 65 04: BaseItem::notifyEventAnimCmd case 4 sets LA-Basic 9, the life)
#define ZA_LAND_SOUND 8126u

#define za_state(x) ((x)->ra_int[2])
#define za_life(x) ((x)->ra_int[3])
#define za_bounced(x) ((x)->ra_int[4])
#define za_fresh(x) ((x)->ra_int[5])

bool brawl_zarmor_is_item(const BrawlArtExt *x)
{
    return x->code == BRAWL_ARTC_ZARMOR && (x->ra_int[0] == 2 || x->ra_int[0] == 6 || x->ra_int[0] == 7);
}

static bool za_live(const Entity *a) { return brawl_is_article(a) && brawl_zarmor_is_item(brawl_cart(a)) && !brawl_cart(a)->remove && za_state(brawl_cart(a)) != 0; }

static void za_spin_clear(BrawlArtExt *x)
{
    for (int i = 0; i < 6; i++) x->ra_float[i] = 0.0F;
}

// Let go by her entrance (Article Event 02): it falls from where its node held it, from rest
void brawl_zarmor_release(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    x->speed[0] = x->speed[1] = 0.0F;
    za_state(x) = ZA_FALL;
    za_bounced(x) = 0;
    za_life(x) = ZA_LIFE;
    za_spin_clear(x);
    x->ra_int[6] = -1;   // (its item id: brawl_zarmor_number)
}

// The item ids of the pieces just let go (BaseItem::activate counts them on the item counter, claim brawl.zss.entrance; the probe's hits name them): the game's
// items come out piece 7 first, then 6, then 2 (the probe's sp_items_zss_armor: item 0 where piece 7 was let go, item 1 at piece 6, item 2 at piece 2)
void brawl_zarmor_number(World *w, const Entity *owner)
{
    for (s32 k = 7; k >= 0; k--)
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *a = &w->entities[i];
            BrawlArtExt *x = brawl_is_article(a) ? brawl_art(a) : NULL;
            if (x && brawl_zarmor_is_item(x) && x->ra_int[0] == k && x->ra_int[1] && x->ra_int[6] < 0 && article_owner(w, a) == owner)
                x->ra_int[6] = (s32)brawl_world(w)->item_serial++;
        }
}

static void za_lie(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    x->speed[0] = x->speed[1] = 0.0F;
    a->posture.pos_prev.y = a->posture.pos.y;
    hitbox_clear_all(&a->hit);
    za_spin_clear(x);
    if (za_state(x) != ZA_LIE) za_life(x) = ZA_LIFE;   // (its wait motion's script sets the life again)
    za_state(x) = ZA_LIE;
}

// The fall and the floor (the entrance's drop and a throw's flight): gravity f[7] down to f[8], x friction f[34]; the floor bounces it (reflectSpeedBound) until it is
// slow, then it lies with its centre f[19] over the floor. A thrown piece's first floor ends its hitbox (not traced: divergence brawl.zss.armor-item).
static void za_fly(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 g = brawl_itm_f(w, ZA_KIND, BIF_GRAVITY, ZA_GRAVITY), lim = brawl_itm_f(w, ZA_KIND, BIF_FALL, ZA_FALL_LIMIT), fr = brawl_itm_f(w, ZA_KIND, BIF_FRICTION, ZA_FRICTION);
    if (sm_absf(x->speed[0]) <= fr) x->speed[0] = 0.0F;
    else x->speed[0] += x->speed[0] > 0.0F ? -fr : fr;
    x->speed[1] -= g;
    if (x->speed[1] < -lim) x->speed[1] = -lim;
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->posture.pos.z = za_state(x) == ZA_FALL ? x->j_z : 0.0F;   // (off a floor's edge its depth goes back to 0 as the jostle leaves it)
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    // the thrown hit's speed damage, f[38] + f[39] |v| of the speed it has now (the probe's 11.90 = 1.05 x (6 - 0.4 + 1.6 x 3.585), four frames after a smash throw of 3.64)
    if (za_state(x) == ZA_THROWN)
        x->la_float[0] = brawl_itm_f(w, ZA_KIND, 38, -0.4F) + brawl_itm_f(w, ZA_KIND, 39, 1.6F) * sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
    for (int i = 0; i < 3; i++) {   // the throw's rotation energy (braked 0.02 a frame, itKineticModuleImpl::addRotation)
        f32 *ang = &x->ra_float[i], *sp = &x->ra_float[3 + i];
        if (*sp == 0.0F) continue;
        *ang += *sp;
        if (*ang >= 360.0F) *ang -= 360.0F;
        else if (*ang < 0.0F) *ang += 360.0F;
        *sp = sm_absf(*sp) <= 0.02F ? 0.0F : *sp > 0.0F ? *sp - 0.02F : *sp + 0.02F;
    }
    // past the blast lines (not the top) it goes (BaseItem::processGameProc's dead-area check, claim brawl.art.dead-area)
    const Stage *st = world_stage(w);
    if (st && (a->posture.pos.x < st->blast.left || a->posture.pos.x > st->blast.right || a->posture.pos.y < st->blast.bottom)) {
        brawl_art_remove(w, a);
        return;
    }
    if (x->speed[1] > 0.0F) return;
    f32 rest = brawl_itm_f(w, ZA_KIND, BIF_REST_Y, ZA_REST);
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - rest + 0.01F }, to = { a->posture.pos.x, a->posture.pos.y - rest }, at;
    s32 line;
    if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) return;
    a->posture.pos.y = brawl_item_floor_y(w, line, at, a->posture.pos.x) + rest;
    brawl_sound_play(w, a, ZA_LAND_SOUND);   // (every touch of the floor: sndModPlay 8126 on it, probe entry_szerosuit_lucario)
    hitbox_clear_all(&a->hit);
    za_spin_clear(x);
    // ref: itKineticModuleImpl::reflectSpeedBound (0x809C2C50): the speed reflected about the floor (flat here), x by f[25] (0.7) and y by f[26] (0.65); a result slower
    // than f[27] (0.6) keeps no y and the piece lies, its x under 0.4 f[27] dropped. The probe's: an entrance piece meeting the floor at 1.184 bounces up at 0.770 and at
    // 0.710 lies; a thrown one bounces at 1.810, 1.117, 2.2 and 1.382, its x by 0.7 each time (sp_items_zss_armor)
    f32 kx = brawl_itm_f(w, ZA_KIND, 25, 0.7F), ky = brawl_itm_f(w, ZA_KIND, 26, 0.65F), vmin = brawl_itm_f(w, ZA_KIND, 27, 0.6F);
    f32 vx = x->speed[0] * kx, vy = -x->speed[1] * ky;
    if (sm_sqrtf(vx * vx + vy * vy) >= vmin) {   // it bounces (ef_common 51 BoundSmoke where it meets the floor)
        brawl_art_effect(w, a, 51u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
        x->speed[0] = vx, x->speed[1] = vy;
        za_bounced(x) = 1;
        return;
    }
    za_lie(w, a);
    x->speed[0] = sm_absf(vx) < 0.4F * vmin ? 0.0F : vx;
}

// The step of an item piece (brawl_article.c zss_armor_move hands it over once it is let go)
void brawl_zarmor_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (za_fresh(x)) return;   // (taken or thrown this tick: it moves from the next)
    switch (za_state(x)) {
    case ZA_FALL: case ZA_THROWN: za_fly(w, a); break;
    case ZA_LIE:
        if (x->speed[0] != 0.0F) {   // (what x it kept from its last bounce slides off under the ground friction f[35]; not traced: divergence brawl.zss.armor-item)
            f32 fr = brawl_itm_f(w, ZA_KIND, 35, 0.05F);
            x->speed[0] = sm_absf(x->speed[0]) <= fr ? 0.0F : x->speed[0] > 0.0F ? x->speed[0] - fr : x->speed[0] + fr;
            Vec2 from = { a->posture.pos.x + x->speed[0], a->posture.pos.y }, to = { a->posture.pos.x + x->speed[0], a->posture.pos.y - brawl_itm_f(w, ZA_KIND, BIF_REST_Y, ZA_REST) - 1.0F }, at;
            s32 line;
            if (env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) a->posture.pos.x += x->speed[0];
            else x->speed[0] = 0.0F;   // (it stops at an edge)
        }
        a->kin.ch[0] = v3(x->speed[0], 0.0F, 0.0F);
        // ref: BaseItem::updateLifeTime (0x80994F0C): the life counts down while it touches the floor and is not held; at 0 its status 6 (the vanish motion: EraseSmoke,
        // sound 8111) takes it away. Its last 180 frames blink (brawl_zarmor_blink_hidden)
        if (--za_life(x) <= 0) {
            brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
            brawl_sound_play(w, a, BSND_ITEM_VANISH);
            brawl_art_remove(w, a);
        }
        break;
    default: break;
    }
}

// Whether a fighter's item-get area may take it: falling, lying, or thrown and in the air (soItemSearchImpl finds any item not held; claim brawl.item.catch)
s32 brawl_zarmor_lying_kind(const Entity *a)
{
    return za_live(a) && za_state(brawl_cart(a)) == ZA_LIE && !za_fresh(brawl_cart(a)) ? ZA_KIND : -1;
}

// Pushed off its floor's edge by the item jostle (brawl_art_items.c brawl_item_lying_push): it falls from rest from the next tick, as the banana does (claim
// brawl.item.lying-fall; not recorded for this item), and bounces and lies where it lands
f32 brawl_zarmor_rest(const World *w) { return brawl_itm_f(w, ZA_KIND, BIF_REST_Y, ZA_REST); }

void brawl_zarmor_fall(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    x->speed[0] = x->speed[1] = 0.0F;
    a->posture.pos_prev = a->posture.pos;
    hitbox_clear_all(&a->hit);
    za_state(x) = ZA_FALL;
    za_bounced(x) = 0;
    za_fresh(x) = 1;   // (it falls from the next tick)
}

bool brawl_zarmor_pickable(const Entity *a)
{
    return za_live(a) && za_state(brawl_cart(a)) != ZA_HELD;
}

static Entity *za_held(World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (za_live(a) && za_state(brawl_cart(a)) == ZA_HELD && article_owner(w, a) == e) return a;
    }
    return NULL;
}

// ItemManage.haveItem's answers: kind 90, its hold kind i[2] as the wait animation's (the light items' ItemWait, 5, as the turnip's) and the trait word i[3]
bool brawl_zarmor_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait)
{
    if (!za_held(w, e)) return false;
    *kind = ZA_KIND;
    *wait_kind = 5;
    *trait = (u32)brawl_itm_i(w, ZA_KIND, BII_TRAIT, 0x201008);
    return true;
}

// 1F 00 Pickup Item: the piece is his (owner and credit); it rides his RHaveN from the next tick (brawl_zarmor_late)
void brawl_zarmor_take(World *w, Entity *e, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    article_hand_over(w, a, e);
    hitbox_clear_all(&a->hit);
    x->speed[0] = x->speed[1] = 0.0F;
    za_spin_clear(x);
    za_state(x) = ZA_HELD;
    za_fresh(x) = 1;
    a->kin.ch[0] = v3(0.0F, 0.0F, 0.0F);
}

static bool za_hand(World *w, Entity *a, Vec3 *out)
{
    Entity *o = article_owner(w, a);
    if (!o) return false;
    Mat43 m[SM_MAX_BONES];
    s32 hn = brawl_have_node(w, o, brawl_skel_pose(w, o, m));
    if (hn < 0) return false;
    *out = v3(m[hn].m[3][0], m[hn].m[3][1], m[hn].m[3][2]);
    return true;
}

// 1F 0E / 1F 01 Throw Item: ref: soItemManageModuleImpl::throwItem (0x807C432C) -> BaseItem::throwAttack: the thrower's table row of the throw's motion (speed, angle)
// scaled by f[1] (x by its square, y by it, as the turnip's and the banana's; claim brawl.item.throw-table). The down throws on the ground (258, 262) put it at his
// feet, those in the air (267, 271) send it down at its fall limit. The hit's speed damage is f[38] + f[39] times the speed it flies at (za_fly)
void brawl_zarmor_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed)
{
    Entity *a = za_held(w, e);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    s32 mot = brawl_ext(e)->motion;
    f32 s = brawl_itm_f(w, ZA_KIND, BIF_THROW_SCALE, 1.0F), lim = brawl_itm_f(w, ZA_KIND, BIF_FALL, ZA_FALL_LIMIT), row[3], vx = 0.0F, vy = 0.0F;
    bool drop = mot == 258 || mot == 262;
    x->la_float[0] = 0.0F;
    if (mot == 267 || mot == 271) vy = -lim;
    else if (!drop && brawl_item_throw_row(w, mot, row)) {
        f32 sn, cs;
        brawl_sincos_rad(0.017453292F * row[1], &sn, &cs);
        vx = row[0] * cs * s * s;
        vy = row[0] * sn * s;
        x->la_float[0] = brawl_itm_f(w, ZA_KIND, 38, -0.4F) + brawl_itm_f(w, ZA_KIND, 39, 1.6F) * sm_sqrtf(vx * vx + vy * vy);
    }
    {   // Fighter::notifyThrowItem: the throw's smoke and flash on the hand node, and its sound
        Mat43 hm[SM_MAX_BONES];
        brawl_item_throw_fx(w, e, mot, brawl_have_node(w, e, brawl_skel_pose(w, e, hm)));
        brawl_sound_play(w, e, BSND_ITEM_THROW);
    }
    Vec3 hand;
    if (drop) a->posture.pos = v3(e->posture.pos.x, e->posture.pos.y + brawl_itm_f(w, ZA_KIND, BIF_REST_Y, ZA_REST), 0.0F);
    else if (placed && za_hand(w, a, &hand)) a->posture.pos = v3(hand.x, hand.y, 0.0F);
    else a->posture.pos = v3(e->posture.pos.x + lr * ox, e->posture.pos.y + oy, 0.0F);
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = e->posture.facing;
    x->speed[0] = lr * vx;
    x->speed[1] = vy;
    x->pow_mul = brawl_cext(e)->pow_mul;
    x->atk_mul = 1.0F;
    za_fresh(x) = 1;
    za_bounced(x) = 0;
    za_spin_clear(x);
    if (drop) {
        za_lie(w, a);
        return;
    }
    za_state(x) = ZA_THROWN;
    // its rotation energy: -(p3404, p3405, p3406) of kind 90 (29, 12, 20 degrees a frame), x and z the other way when it goes left (as the banana's, claim
    // brawl.diddy.banana.tumble; drawn only)
    f32 sx = x->speed[0] < 0.0F ? -1.0F : 1.0F;
    x->ra_float[3] = -sx * brawl_itm_f(w, ZA_KIND, 3, 29.0F);
    x->ra_float[4] = -brawl_itm_f(w, ZA_KIND, 4, 12.0F);
    x->ra_float[5] = -sx * brawl_itm_f(w, ZA_KIND, 5, 20.0F);
    // the thrown motion's hitbox (ItmSZeroSuitArmorParam 06 15): damage 6, angle 361, growth 100, base 60, size 5 on node 0; normal, hit sound level 1 type 2, ground and
    // air, shieldable (special flags bit 22)
    hitbox_clear_all(&a->hit);
    brawl_art_hitbox(w, a, 0, 6.0F, 361, 100.0F, 60.0F, 0.0F, 5.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR | SM_HBF_CLANK, (1u << 22) | (2u << 9) | (1u << 6), 0);
    brawl_art_place_hitboxes(w, a);   // (its hitbox stands where it is now, and came from there)
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].pos_prev = a->hit.hb[i].pos;
}

// The thrown hit's damage on top of the hitbox's (brawl_article.c art_hit_damage)
f32 brawl_zarmor_hit_add(const BrawlArtExt *x) { return brawl_zarmor_is_item(x) && za_state(x) == ZA_THROWN ? x->la_float[0] : 0.0F; }

// After its hits (brawl_article.c Resolve): a thrown piece that hit a fighter or a shield bounces off at (-f[32] vx, f[32] vy + f[33]), its hitbox spent
void brawl_zarmor_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (!brawl_zarmor_is_item(x) || !x->connected) return;
    x->connected = 0;
    if (za_state(x) != ZA_THROWN) return;
    f32 k = brawl_itm_f(w, ZA_KIND, 32, 0.12F), c = brawl_itm_f(w, ZA_KIND, 33, 1.25F);
    x->speed[0] = -k * x->speed[0];
    x->speed[1] = k * x->speed[1] + c;
    hitbox_clear_all(&a->hit);
    za_state(x) = ZA_FALL;
}

// After this update's pose (brawl_art_late): a held piece rides its holder's RHaveN
void brawl_zarmor_late(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (!brawl_zarmor_is_item(x)) return;
    if (za_fresh(x)) {
        za_fresh(x) = 0;
        return;
    }
    Vec3 hand;
    if (za_state(x) == ZA_HELD && za_hand(w, a, &hand)) {
        a->posture.pos = hand;
        a->posture.pos_prev = hand;
    }
}

// Drawn: held, it hangs by its node 1 on the holder's RHaveN (the node of the holder's joint table, -1 none); thrown, its posture's turn (degrees about x, y, z)
s32 brawl_zarmor_hang_bone(const World *w, const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    if (!brawl_zarmor_is_item(x) || za_state(x) != ZA_HELD) return -1;
    const Entity *o = article_owner((World *)w, (Entity *)a);
    if (!o) return -1;
    Mat43 m[SM_MAX_BONES];
    return brawl_have_node(w, o, brawl_skel_pose((World *)w, (Entity *)o, m));
}

// ref: BaseItem::updateLifeTime (0x80994F0C) and BaseItem::renderPre (0x80993EB4): while the life (before this frame's count) is under ItmCommon i[0] (180) and the
// item's i[7] (its blink flag: 1 for kind 90) is set, the model is shown when the blink counter (+0x3D24: 1 from BaseItem::reset) is not 0, and every frame of it
// the render steps the counter 1, 2, 0: shown, shown, hidden from the first such frame (claim brawl.item.life-blink). Drawn only
bool brawl_zarmor_blink_hidden(const World *w, const BrawlArtExt *x)
{
    return brawl_zarmor_is_item(x) && za_state(x) == ZA_LIE && brawl_item_blink_hidden(w, ZA_KIND, za_life(x));
}

bool brawl_zarmor_turn(const Entity *a, f32 out[3])
{
    const BrawlArtExt *x = brawl_cart(a);
    if (!brawl_zarmor_is_item(x) || (x->ra_float[0] == 0.0F && x->ra_float[1] == 0.0F && x->ra_float[2] == 0.0F)) return false;
    out[0] = x->ra_float[0], out[1] = x->ra_float[1], out[2] = x->ra_float[2];
    return true;
}
