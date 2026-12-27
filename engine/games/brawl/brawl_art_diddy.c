// brawl_art_diddy.c — Diddy Kong's weapons (ft_diddy.rel module 115 in our dumps; sora_melee.rel's itManager / BaseItem): the Peanut Popgun in his hand
// (wnDiddyGun, kind 54; article 0 of his moveset), the rocketbarrel that bursts when the Boost hits a surface (wnDiddyBarrelJet, 55; article 1), the peanut
// the popgun fires (an item, the probe's kind 1084 = 1000 + itKind 84; no struct in the moveset: the fighter's article 4 here, a synthetic def like Peach's
// turnip) and the Banana Peel (an item, kind 1002; article 5). Claim brawl.diddy.articles.
#include "brawl_article_int.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"

bool brawl_diddy_code(u8 code)
{
    return code == BRAWL_ARTC_DGUN || code == BRAWL_ARTC_DPEANUT || code == BRAWL_ARTC_DBANANA || code == BRAWL_ARTC_DBARREL;
}

// The items: an id from the match's item count, a state and motion of their own, no struct
bool brawl_diddy_item(u8 code) { return code == BRAWL_ARTC_DPEANUT || code == BRAWL_ARTC_DBANANA; }

static void hitboxes_off(Entity *a)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].state = SM_HB_OFF;
}

// An item's gravity (before its move: a falling speed capped at `term`) and friction on x (toward 0), as the probe's steps show
static void item_physics(BrawlArtExt *x, f32 g, f32 term, f32 fric)
{
    f32 fr = x->speed[0] > 0.0F ? -fric : x->speed[0] < 0.0F ? fric : 0.0F;
    if (sm_absf(x->speed[0]) <= fric) x->speed[0] = 0.0F;
    else x->speed[0] += fr;
    x->speed[1] -= g;
    if (x->speed[1] < -term) x->speed[1] = -term;
}

static void item_enter(World *w, Entity *a, int st, int mot)
{
    brawl_art_change_status(w, a, st);
    brawl_art_change_motion(w, a, mot);
    brawl_art(a)->frame = 0.0F;
    brawl_art(a)->la_float[0] = 0.0F;   // (the speed damage of the last state)
    if (brawl_art(a)->code == BRAWL_ARTC_DBANANA && st != 3 && st != 5) brawl_art(a)->la_float[1] = brawl_art(a)->la_float[2] = 0.0F;   // (3 BN_TOSS, 5 BN_FLY: no spin in the hand or lying; banana_spin)
}

// The banana's spin (claim brawl.diddy.banana.tumble): ref: BaseItem::fall (0x80998EA0), which the toss of a tripping fighter (itBananaCustomizer::
// onNotifyEventCollisionAttackCheck) calls with the new speed: at 0.5 or more a rotation energy of -(p3404, p3405, p3406) (negated in x and z when the speed goes
// left) goes in the item's kinetic module (itKineticModuleImpl::setThrowParam -> addRotation: braked 0.02 a frame), and StageObject::updatePosture adds it to
// the posture's rotation each frame. A throw spins it the same way (the game's frames of sp_diddy_lw_trip: thrown left, it turns counter-clockwise about 20
// degrees a frame against its motion's own tumble, in the flight and after its rebound off Fox). The banana's p3404 and p3405 are 0, so it turns about the
// view axis only: LA-Float 1 the angle (degrees), LA-Float 2 the turn a frame. Nothing of the sim reads it (no hitbox rides the turned model): the model's turn.
static void banana_spin(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 v = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
    x->la_float[2] = 0.0F;
    if (v < 0.5F) return;
    f32 rz = brawl_itm_f(w, 2, 5, 20.0F);   // (ItmParam f[5] of itKind 2: p3406)
    x->la_float[2] = x->speed[0] < 0.0F ? rz : -rz;
}

// The item motions' own smoke (11 00 with node -1, as Link's bomb and Peach's turnip: ef_common[34] EraseSmoke when the end begins, ef_common[51] BoundSmoke as
// well when it ended on a floor; a hit and the blast zone make the erase alone; probes sp_diddy_n*, sp_diddy_lw*; claim brawl.diddy.item-fx)
static void item_end(World *w, Entity *a, int st, int mot, bool floor)
{
    const Vec3 z = v3(0.0F, 0.0F, 0.0F);
    item_enter(w, a, st, mot);
    if (floor) brawl_art_effect(w, a, 51u, -1, z, z, 1.0F, false, false);
    brawl_art_effect(w, a, 34u, -1, z, z, 1.0F, false, false);
}

static bool blast_out(World *w, const Entity *a)
{
    const Stage *st = world_stage(w);
    return st && (a->posture.pos.x < st->blast.left || a->posture.pos.x > st->blast.right || a->posture.pos.y < st->blast.bottom || a->posture.pos.y > st->blast.top);
}

// --- the Peanut (itKind 84; claims brawl.diddy.peanut.*) -----------------------------------------------------------------------------------------------
// SpecialN's shot (brawl_ft_diddy.c) makes it at the gun's muzzle with the velocity it computed (ftDiddyStatusUniqProcessSpecialPopGun::execFixPos ->
// BaseItem::throwAttack). Its code and params (ItmDiddyPeanuts, in the item files) are not read; the machine below is the probe's: state 5 / motion 3 in the
// air, gravity 0.04 and 0.0025 of friction on x (each frame before the move: the probe's steps of a tapped shot are (v - 0.0025, v_y - 0.04)); its hitbox (bone 0,
// size 2, power 4, angle 361, growth 20, base 6) deals 3.6 + 1.2 x its speed (the speed it has in the frame it hits, before the staleness 1.05: 16 hits
// at six charges, 1.6 up to 5.76); a hit bounces it off (x -0.25, y 0.25 + 1.0, the frame's gravity and friction still to come) and it ends the next frame (state
// 6, motion 5: one frame, gone after); the floor ends it at once: its centre is 3.0 over the floor it met, state 6 in the same update.
#define PN_FLY 5
#define PN_END 6
#define PNM_FLY 3
#define PNM_END 5
#define PN_GRAVITY 0.04F
#define PN_FRICTION 0.0025F
#define PN_RADIUS 3.01F   /* the floor test's: the item rests this far over the floor line (3.65 over a floor the fighters stand on at 0.65, which is the line + 0.01) */

static f32 peanut_mul(const BrawlArtExt *x)
{
    f32 v = sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
    return (3.6F + 1.2F * v) / 4.0F;
}

// The shot leaves: `pos` the muzzle, `vel` its speed (BaseItem::throwAttack sets the item's speed from the vector and the facing)
Entity *brawl_diddy_peanut_make(World *w, Entity *owner, Vec3 pos, Vec2 vel)
{
    Entity *a = brawl_art_make(w, owner, 4, NULL);
    if (!a) return NULL;
    BrawlArtExt *x = brawl_art(a);
    a->posture.pos = a->posture.pos_prev = pos;
    a->posture.facing = owner->posture.facing;
    x->speed[0] = vel.x;
    x->speed[1] = vel.y;
    x->detached = 1;
    x->atk_mul = peanut_mul(x);
    brawl_art_hitbox(w, a, 0, 4.0F, 361, 20.0F, 6.0F, 0.0F, 2.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR, (1u << 22) | (1u << 23) | (1u << 9) | (1u << 6), 0);   // (hit sound: punch, level m: the probe's [1, 1])
    a->hit.hb[0].hitlag_mul = 0.2F;
    return a;
}

static bool peanut_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status == PN_END) {
        brawl_art_remove(w, a);
        return true;
    }
    if (x->status != PN_FLY) return true;
    item_physics(x, PN_GRAVITY, 1000.0F, PN_FRICTION);
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->posture.pos.z = 0.0F;
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    x->atk_mul = peanut_mul(x);
    if (x->la_int[0]) {   // it hit last frame: it bounced (brawl_diddy_resolve) and ends with this move
        hitboxes_off(a);
        x->la_int[0] = 0;
        item_end(w, a, PN_END, PNM_END, false);
    }
    return true;
}

static void peanut_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != PN_FLY) return;
    if (blast_out(w, a)) {
        hitboxes_off(a);
        item_end(w, a, PN_END, PNM_END, false);
        return;
    }
    if (x->speed[1] > 0.0F) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - PN_RADIUS }, to = { a->posture.pos.x, a->posture.pos.y - PN_RADIUS }, at;
    s32 line;
    if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) return;
    a->posture.pos.y = at.y + PN_RADIUS;
    hitboxes_off(a);
    x->speed[0] = x->speed[1] = 0.0F;
    item_end(w, a, PN_END, PNM_END, true);
}

// --- the Banana Peel (itKind 2; claims brawl.diddy.banana.*) ---------------------------------------------------------------------------------------------
// SpecialLw makes it in its pull (brawl_ft_diddy.c: ftDiddyStatusUniqProcessSpecialBanana, at most IC 24002 = 2 bananas out in the match) and it rides his
// RHaveN (state 2, motion 1; its place is the node's, as this update's pose leaves it, nothing added); thrown (state 5, motion 3) with the velocity the script's
// speed IC 4026 along IC 4025 degrees gives, scaled (x 0.7225, y 0.85: both throws of the probe); gravity 0.074, friction 0.005 on x, falling at most 2.2;
// its two hitboxes (size 3, base 50, angle 361, no damage of their own: 1 + 1.7 x its speed as it hits) are a Slip-element one for a grounded victim and an
// ordinary one for an airborne one; a hit bounces it off (x -0.03, y 2.1 + 0.03, like a turnip's) with its hitboxes still up. On a floor it lies (state 4, motion 6,
// 0.2 over the floor, animation 0..10 and held at 10) with two Slip hitboxes of size 4 that trip any grounded fighter that touches them but its owner
// (the damage kind 9, Slip 0x89, or 10, Slip_Down 0x8A when the hit has damage: brawl_damage.c); that hit tosses it (state 3, motion 8): 2.125 + 0.00085 x the
// victim's weight at 70 degrees (110 turned to its facing), without hitboxes, to land and lie again; past the blast zone it ends (state 6).
#define BN_HELD 2
#define BN_TOSS 3
#define BN_REST 4
#define BN_FLY 5
#define BN_END 6
#define BNM_HELD 1
#define BNM_FALL 2
#define BNM_FLY 3
#define BNM_END 5
#define BNM_REST 6
#define BNM_TOSS 8
#define BN_GRAVITY 0.074F
#define BN_FRICTION 0.005F
#define BN_TERMINAL 2.2F
#define BN_RADIUS 0.21F
#define BN_HAND 57   /* RHaveN */

static Entity *banana_held(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_DBANANA && article_owner(w, a) == owner && !brawl_cart(a)->remove &&
            brawl_cart(a)->status == BN_HELD)
            return a;
    }
    return NULL;
}

// itManager::getItemNum(2): the bananas in the match
s32 brawl_diddy_banana_count(const World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_DBANANA && !brawl_cart(a)->remove) n++;
    }
    return n;
}

// ref: ftDiddyStatusUniqProcessSpecialBanana::execStatus (0x8108C23C): the pull makes the banana and puts it in his hand
bool brawl_diddy_banana_make(World *w, Entity *owner) { return brawl_art_make(w, owner, 5, NULL) != NULL; }

// ref: ...::exitStatus (0x8108C600): a banana still in his hand when the move ends is removed
void brawl_diddy_banana_drop(World *w, Entity *owner)
{
    Entity *a = banana_held(w, owner);
    if (a) brawl_art_remove(w, a);
}

static void banana_hitboxes(World *w, Entity *a, bool fly)
{
    hitboxes_off(a);
    if (fly) {   // thrown: the Slip hit for a grounded victim, an ordinary one for an airborne
        brawl_art_hitbox(w, a, 0, 0.0F, 361, 0.0F, 50.0F, 0.0F, 3.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND, (1u << 22) | (1u << 23) | (1u << 9), BRAWL_ELEMENT_SLIP);
        brawl_art_hitbox(w, a, 1, 0.0F, 361, 0.0F, 50.0F, 0.0F, 3.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_AIR, (1u << 22) | (1u << 23) | (1u << 9), 0);
    } else {     // lying: two Slip hits for grounded victims
        brawl_art_hitbox(w, a, 0, 0.0F, 361, 0.0F, 50.0F, 0.0F, 4.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND, 1u << 9, BRAWL_ELEMENT_SLIP);
        brawl_art_hitbox(w, a, 1, 0.0F, 361, 0.0F, 50.0F, 0.0F, 4.0F, v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND, 1u << 9, BRAWL_ELEMENT_SLIP);
    }
}

// The banana's own speed damage as it hits: 1 + 1.7 x |v| in the air, none lying (brawl_article.c art_hit_damage adds it to the hitbox's 0)
f32 brawl_diddy_banana_damage(const BrawlArtExt *x)
{
    if (x->status != BN_FLY) return 0.0F;
    return 1.0F + 1.7F * sm_sqrtf(x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1]);
}

// ref: BaseItem::throwAttack (0x80998B1C) from ftDiddyStatusUniqProcessSpecialBanana::execFixPos (0x8108C3D4): the held banana leaves his hand with `vec` (his
// side already in it)
void brawl_diddy_banana_throw(World *w, Entity *owner, Vec2 vec)
{
    Entity *a = banana_held(w, owner);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    a->posture.facing = owner->posture.facing;
    x->speed[0] = vec.x * 0.7225F;
    x->speed[1] = vec.y * 0.85F;
    x->detached = 1;
    item_enter(w, a, BN_FLY, BNM_FLY);
    banana_spin(w, a);
    banana_hitboxes(w, a, true);
    x->la_int[3] = 1;   // (the throw's own update still has it at the hand: brawl_diddy_late)
}

// After this update's pose and hits (brawl_art_late): the held banana rides RHaveN
void brawl_diddy_late(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_DBANANA || (x->status != BN_HELD && !(x->status == BN_FLY && x->la_int[3]))) return;
    x->la_int[3] = 0;
    if (x->la_int[2]) {   // (made in this frame)
        x->la_int[2] = 0;
        return;
    }
    Entity *o = article_owner(w, a);
    Mat43 m[SM_MAX_BONES];
    if (!o) return;
    u32 nb = brawl_skel_pose(w, o, m);
    if (x->la_int[8]) {   // taken up by a fighter: on his RHaveN, the node the lifted haveItem attaches a light item to (claim brawl.item.banana-hold)
        const BrawlChar *oc = brawl_char(w, o);
        // (the tick an input starts his throw the probe's item has the node of the old motion's next pose, ours the new status's first: divergence brawl.item.hand-lag)
        for (u32 q = 0; oc->joint_name && q < nb; q++)
            if (!strcmp(oc->joint_name[q], "RHaveN")) {
                a->posture.pos = v3(m[q].m[3][0], m[q].m[3][1], m[q].m[3][2]);
                break;
            }
        return;
    }
    if (nb > BN_HAND) a->posture.pos = v3(m[BN_HAND].m[3][0], m[BN_HAND].m[3][1], m[BN_HAND].m[3][2]);
    if (x->status == BN_FLY) {   // (the throw frame: its hitboxes stand where it is now, and came from there)
        a->posture.pos_prev = a->posture.pos;
        brawl_art_place_hitboxes(w, a);
        for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].pos_prev = a->hit.hb[i].pos;
    }
}

// --- a banana any fighter takes up (claims brawl.item.pickup, brawl.item.banana-hold, brawl.item.catch) ---------------------------------------------------------------
// ref: soItemSearchImpl::search (0x807C8F64) over the fighter's item-get areas (area kinds 18, in front of him): a lying banana within IC-less reach 18.3 in front
// of a fighter (the probe: a Mario takes it up at 18.1 and not at 18.6, never from behind at 10.9), or a thrown one still in the air (the same area, brawl_item_reach:
// brawl.item.catch). The nearest in x wins (brawl_article.c item_in_reach).

// The item kind of a banana lying on the floor (the item jostle, brawl_jostle.c), -1 otherwise
s32 brawl_banana_lying_kind(const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return x->code == BRAWL_ARTC_DBANANA && !x->remove && x->status == BN_REST ? 2 : -1;
}

// Pushed off its floor's edge by the item jostle (brawl_art_items.c brawl_item_lying_push): it falls (state 3, motion 2) from rest without hitboxes, from the next
// tick, and lies again where it lands (the probe sp_items_lying_edge: state 3 motion 2 in the row its x passed the platform's end, its y the same, 0.074 down in
// the next; the motion loops over 25 frames; claim brawl.item.lying-fall)
f32 brawl_banana_rest(void) { return BN_RADIUS; }

void brawl_banana_fall(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    hitboxes_off(a);
    x->speed[0] = x->speed[1] = 0.0F;
    x->ground = 0;
    a->situation = SM_AIR;
    a->posture.pos_prev = a->posture.pos;
    item_enter(w, a, BN_TOSS, BNM_FALL);
    x->la_int[19] = 1;   // (it falls from the next tick)
}

// Whether a banana can be taken up now: lying, or thrown and flying (a tossed one, after a hit, not)
bool brawl_banana_catchable(const Entity *a)
{
    const BrawlArtExt *x = brawl_art(a);
    return x->code == BRAWL_ARTC_DBANANA && !x->remove && (x->status == BN_REST || x->status == BN_FLY);
}

// A banana a fighter holds that was picked up (not the one Diddy's own pull has in his hand)
static Entity *banana_have(World *w, const Entity *e)
{
    Entity *a = banana_held(w, e);
    return a && brawl_art(a)->la_int[8] ? a : NULL;
}

// 1F 00 Pickup Item (the LightGet's first frame): the banana `a` (in reach, brawl_item_pickup) is his
bool brawl_banana_take(World *w, Entity *e, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    article_hand_over(w, a, e);
    x->la_int[8] = 1;   // (picked up: the hand is his RHaveN from the next tick on: the probe keeps it where it lay in the tick of the event)
    x->la_int[2] = 1;
    x->la_int[1] = -1;
    x->la_int[5] = 0;
    x->detached = 0;
    x->ground = 0;
    x->speed[0] = x->speed[1] = 0.0F;
    a->situation = SM_AIR;
    hitboxes_off(a);
    item_enter(w, a, BN_HELD, BNM_HELD);
    x->rate = 0.0F;
    return true;
}

// ItemManage.getHaveItemInfo for the common statuses' item terms: a banana in his hand
bool brawl_banana_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait)
{
    if (!banana_have(w, e)) return false;
    *kind = 2;
    *wait_kind = 0;
    *trait = 8;
    return true;
}

// 1F 0E Throw Item at the event's offset from the thrower: what the lifted createThrowItem does with (offset, speed, angle, power)
void brawl_banana_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed)
{
    Entity *a = banana_have(w, e);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    s32 mot = brawl_ext(e)->motion;
    // ref: ftValueAccesser::getVariableFloatCore cases 29..31: the thrower's item throw table row of the motion (speed, angle), times the banana's throw scale 0.85 (x gets its
    // square, y itself: the fitted speeds of a Mario's throws, 1.7964 and 0.6461 for a forward throw, all follow; claims brawl.item.banana-throw, brawl.item.throw-table). The
    // down throws in the air (267, 271) fall at the banana's fall limit, 2.126; the ground ones drop it (258, 262)
    f32 vx = 0.0F, vy = 0.0F, row[3];
    if (mot == 267 || mot == 271) vy = -2.126F;
    else if (mot != 258 && mot != 262 && brawl_item_throw_row(w, mot, row)) {
        f32 sn, cs;
        brawl_sincos_rad(0.017453292F * row[1], &sn, &cs);
        f32 s = brawl_itm_f(w, 2, BIF_THROW_SCALE, 0.85F);   // (ItmParam f[1] of itKind 2: the banana's throw scale)
        vx = row[0] * cs * s * s, vy = row[0] * sn * s;
    }
    {   // Fighter::notifyThrowItem: the throw's smoke and flash on the hand node, and its sound (probe sp_diddy_banana_catch: ef_common[39] and 8112 at the throw's tick)
        Mat43 hm[SM_MAX_BONES];
        s32 hn = brawl_have_node(w, e, brawl_skel_pose(w, e, hm));
        brawl_item_throw_fx(w, e, mot, hn);
        brawl_sound_play(w, e, BSND_ITEM_THROW);
    }
    bool drop = mot == 258 || mot == 262;   // (the down throw: set 0.2 over the floor, lying from the tick after next)
    a->posture.pos = drop ? v3(e->posture.pos.x, e->posture.pos.y + 0.2F, 0.0F) : v3(e->posture.pos.x + lr * ox, e->posture.pos.y + oy, 0.0F);
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = e->posture.facing;
    x->la_int[5] = drop && e->situation == SM_GROUND ? 2 : 0;
    x->speed[0] = lr * vx;
    x->speed[1] = vy;
    x->detached = 1;
    x->la_int[8] = 0;
    item_enter(w, a, BN_FLY, BNM_FLY);
    banana_spin(w, a);
    banana_hitboxes(w, a, true);
    (void)placed;
}

static bool banana_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    switch (x->status) {
    case BN_HELD:   // (the position is brawl_diddy_late's; the animation stands at frame 0)
        x->rate = 0.0F;
        x->frame = 0.0F;
        return true;
    case BN_END:
        brawl_art_remove(w, a);
        return true;
    case BN_REST:
        if (x->frame > 10.0F) x->frame = 10.0F;   // (the fighters push it: the item jostle, brawl_jostle.c; its life: banana_stage)
        return true;
    case BN_FLY: case BN_TOSS:
        if (x->status == BN_FLY && x->la_int[5]) {   // a thrown-down banana: two ticks where it was set, then it lies
            if (--x->la_int[5] == 0) {
                x->speed[0] = x->speed[1] = 0.0F;
                x->ground = 1;
                a->situation = SM_GROUND;
                item_enter(w, a, BN_REST, BNM_REST);
                banana_hitboxes(w, a, false);
            }
            return true;
        }
        if (x->status == BN_TOSS && x->motion == BNM_FALL) {   // (off a floor's edge: its depth goes back to 0 as the jostle leaves it, its motion loops over 25)
            a->posture.pos.z = x->j_z;
            if (x->frame >= 25.0F) x->frame -= 25.0F;
            if (x->la_int[19]) {   // (the tick it went off: its motion's frame 0, no move yet)
                x->la_int[19] = 0;
                x->frame = 0.0F;
                return true;
            }
        }
        item_physics(x, brawl_itm_f(w, 2, BIF_GRAVITY, BN_GRAVITY), brawl_itm_f(w, 2, BIF_FALL, BN_TERMINAL), brawl_itm_f(w, 2, BIF_FRICTION, BN_FRICTION));   // (ItmParam f[7], f[8], f[34] of itKind 2; the defines are the fits they replaced)
        if (x->la_float[2] != 0.0F) {   // the spin's rotation energy: the posture turns by it, then the brake (0.02 a frame toward 0)
            x->la_float[1] += x->la_float[2];
            if (x->la_float[1] >= 360.0F) x->la_float[1] -= 360.0F;
            else if (x->la_float[1] < 0.0F) x->la_float[1] += 360.0F;
            x->la_float[2] = sm_absf(x->la_float[2]) <= 0.02F ? 0.0F : x->la_float[2] > 0.0F ? x->la_float[2] - 0.02F : x->la_float[2] + 0.02F;
        }
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->posture.pos.z = x->motion == BNM_FALL ? x->j_z : 0.0F;
        a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
        if (x->status == BN_FLY) {
            if (x->frame >= 25.0F) x->frame -= 25.0F;
            x->la_float[0] = brawl_diddy_banana_damage(x);
        } else if (x->motion != BNM_FALL && x->frame >= 10.0F) {
            x->frame -= 10.0F;
        }
        return true;
    default: return true;
    }
}

static void banana_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status == BN_REST) {
        // ref: BaseItem::updateLifeTime (0x80994F0C): LA-Basic 18, its life, counts down every frame it lies on the floor, the frame it landed in too; at 0 its vanish
        // (state 6, motion 5: EraseSmoke, sound 8111) shows for that frame and it goes (the probe's row of state 6, then none; claim brawl.item.life)
        if (--x->la_int[18] <= 0) {
            hitboxes_off(a);
            brawl_sound_play(w, a, BSND_ITEM_VANISH);
            x->ground = 0;
            a->situation = SM_AIR;
            item_end(w, a, BN_END, BNM_END, false);
        }
        return;
    }
    if (x->status != BN_FLY && x->status != BN_TOSS) return;
    if (blast_out(w, a)) {
        hitboxes_off(a);
        item_end(w, a, BN_END, BNM_END, false);
        return;
    }
    if (x->speed[1] > 0.0F) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - BN_RADIUS }, to = { a->posture.pos.x, a->posture.pos.y - BN_RADIUS }, at;
    s32 line;
    if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) return;
    a->posture.pos.y = brawl_item_floor_y(w, line, at, a->posture.pos.x) + BN_RADIUS;
    x->speed[0] = x->speed[1] = 0.0F;
    brawl_sound_play(w, a, 8129);   // (the banana's landing: snd_se_item_Banana_landing? sndModPlay 8129 by itKineticModuleImpl::updateGroundFlag; claim brawl.item.banana-sound)
    x->ground = 1;
    a->situation = SM_GROUND;
    item_enter(w, a, BN_REST, BNM_REST);
    banana_hitboxes(w, a, false);
    x->la_int[18]--;   // (its life counts the frame it lands in)
}

// After the hits (brawl_article.c Resolve): a thrown banana that struck rebounds; a lying one that tripped a fighter is tossed
static void banana_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (!x->connected) return;
    x->connected = 0;
    if (x->status == BN_FLY) {
        x->speed[0] = -0.03F * x->speed[0];
        x->speed[1] = 2.1F + 0.03F * x->speed[1];   // (its hitboxes stay up in the probe: it flies on, and lands, as a thrown one; the throw's spin goes on:
                                                    // itKineticModuleImpl::characterBound clears the speeds, not the rotation)
    } else if (x->status == BN_REST) {
        // ref: itBananaCustomizer::onNotifyEventCollisionAttackCheck (0x809A24B8): the victim's lr and weight turn the toss: 70 degrees (180 less, facing left),
        // 2.125 + 0.00085 x its weight; the fighter's body pushed it 0.3 away (and 0.1 in z) in that update. Claim brawl.diddy.banana.toss
        const Entity *v = x->la_int[1] >= 0 && x->la_int[1] < w->nentities ? &w->entities[x->la_int[1]] : NULL;
        f32 lr = v && v->posture.facing < 0 ? -1.0F : 1.0F;
        f32 weight = v && v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_BRAWL ? brawl_char(w, v)->weight : 100.0F;
        f32 mag = 2.125F + 0.00085F * weight, s, c;
        brawl_sincos_rad(1.2217305F, &s, &c);   // 70 degrees
        x->speed[0] = lr * mag * c;
        x->speed[1] = mag * s;
        // (the push of the fighter's body in that frame came before, from the item jostle: brawl_jostle.c)
        a->posture.pos_prev = a->posture.pos;
        x->ground = 0;
        a->situation = SM_AIR;
        item_enter(w, a, BN_TOSS, BNM_TOSS);
        banana_spin(w, a);
        hitboxes_off(a);
    }
}

// --- the Rocketbarrel torn off (wnDiddyBarrel, kind 55; claim brawl.diddy.barrel-flight) --------------------------------------------------------------
// A hit in the charge or the flight (his 0x126 / 0x128 statuses) makes the barrel at his JikuN node and lets it fly on its own (status 1); the wall crash (0x129)
// makes it already at its burst (status 2). The flight (ref: wnDiddyBarrelStatusUniqProcess::execStatus 0x8109640C, initStatus 0x810962E4): the summed speed
// turns toward a random heading (360 x randf, drawn again after the constant 24002 frames or on reaching it) by at most the constant 4002 degrees a frame one way
// and 4003 the other (the other way round when facing left), keeps its size (at least RA-Float 2 = 4000 + 4001 x the charge's frames for the first 24001 frames) and
// is set again along that heading: x into the motion energy, y into a gravity energy that then loses 4004 a frame, down to a fall of 4005 (wnKineticEnergyGravity,
// 0x808E6D4C). The surface test is the peanut's (3.01 over a floor); a surface met ends it in the burst (its action 1's requirement 0xC).
// The article's constants block, as words: [0] 24000, [1] 4000, [2] 4001, [3] 24001, [4] 24002, [5] 24003, [6..11] 4002..4007, [12] 24004, [13] 4008 (ref:
// wnDiddyBarrelParamAccesser's table, m115:13748).
#define BR_FLY 1
#define BR_BURST 2
#define BR_RADIUS 3.01F
#define BR_JIKU 19   // JikuN, the mount of the pack

static f32 br_f(const BrawlArticleDef *d, u32 i)
{
    f32 f = 0.0F;
    if (d && i < d->nblk) memcpy(&f, &d->blk[i], 4);
    return f;
}
static s32 br_i(const BrawlArticleDef *d, u32 i) { return d && i < d->nblk ? (s32)d->blk[i] : 0; }

// ref: m115:8bc0 (0x8108664C), the article as the fighter's script makes it: at the JikuN node, its speed by the fighter's RA-Basic 2 (0: the charge's aim at IC 4015,
// 1: the flight's summed speed at IC 4020, else none: the burst). The fighter has cleared its stop and gravity energies by then (his 0x128 init), so the sum is
// of the others (none). RA-Basic 0, the charge's frames, sets the speed floor. Returns whether it flies.
static bool barrel_make(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    BrawlExt *o = brawl_ext(owner);
    s32 mode = o->ra_int[2];
    if (mode != 0 && mode != 1) return false;
    f32 lr = (f32)owner->posture.facing, frames = (f32)o->ra_int[0], sp[2] = { 0.0F, 0.0F };
    if (mode == 0) {
        f32 s, c;
        brawl_sincos_rad(0.017453292F * o->ra_float[5], &s, &c);
        f32 v = brawl_ic_basic_f(w, owner, 4015);
        sp[0] = lr * (c * v);
        sp[1] = s * v;
    } else {
        f32 k = brawl_ic_basic_f(w, owner, 4020);
        for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
            if (i != BRAWL_KE_GRAVITY && i != BRAWL_KE_STOP && ((o->en_on >> i) & 1)) sp[0] += o->en[i].speed[0] * k, sp[1] += o->en[i].speed[1] * k;
    }
    x->speed[0] = sp[0];   // (the motion energy: the trace's vel; the gravity energy's y is in gspeed)
    x->speed[1] = 0.0F;
    x->gspeed = sp[1];
    a->kin.ch[0] = v3(sp[0], 0.0F, 0.0F);
    x->la_float[2] = br_f(d, 1) + frames * br_f(d, 2);   // RA-Float 2: the least speed
    x->la_int[2] = br_i(d, 3);                           // RA-Basic 2: its frames (24001)
    x->la_int[1] = 0;                                    // RA-Basic 1: the frames to the next heading
    x->la_bit |= 1u;                                     // RA-Bit 0: a new heading is due
    x->la_float[1] = 0.0F;                               // RA-Float 1: the heading
    return true;
}

static bool owner_mode_flies(Entity *owner) { return brawl_ext(owner)->ra_int[2] == 0 || brawl_ext(owner)->ra_int[2] == 1; }

static bool barrel_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != BR_FLY || x->hitlag > 0) return true;   // (its own hitlag holds it still)
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 lr = a->posture.facing >= 0 ? 1.0F : -1.0F;
    x->la_int[1] -= 1;
    if (!(x->la_int[1] > 0 && !(x->la_bit & 1u))) {
        // ref: randf at 0x810965B0 (360 x the draw), then the constant 24002 frames (and randi(24003) more when that is set: none in the data)
        x->la_float[1] = 360.0F * brawl_randf(w, article_owner(w, a), "dbarrel_aim");
        x->la_int[1] = br_i(d, 4);
        x->la_bit &= ~1u;
    }
    f32 vx = x->speed[0], vy = x->gspeed;
    f32 nx = vx, ny = vy;
    f32 l2 = vx * vx + vy * vy;
    if (sm_absf(l2) > 1.17549435e-38F) {   // Vec2f::normalize (rsqrtf)
        f32 il = brawl_rsqrtf(l2);
        nx = vx * il, ny = vy * il;
    }
    // the direction's angle from the y axis toward x, in degrees, 0..360
    f32 cur = 57.29578F * brawl_atan2_rad(nx, ny);
    if (cur < 0.0F) cur = 360.0F + cur;
    f32 tgt = x->la_float[1], diff = tgt - cur, dir;
    if (diff > 0.0F) dir = diff - 180.0F < 0.0F ? 1.0F : -1.0F;
    else dir = sm_absf(diff) - 180.0F < 0.0F ? -1.0F : 1.0F;
    bool wide = lr >= 0.0F ? dir > 0.0F : !(dir > 0.0F);   // (the constant 4003 for a turn toward larger angles when facing right)
    f32 turn = sm_absf(diff), lim = br_f(d, wide ? 7 : 6);
    if (turn > lim) turn = lim;
    if (turn == sm_absf(diff)) x->la_bit |= 1u;
    f32 ang = cur + turn * dir;
    if (ang > 360.0F) ang -= 360.0F;
    f32 sp = sm_absf(l2) <= 1.17549435e-38F ? 0.0F : l2 * brawl_rsqrtf(l2);
    if (x->la_int[2] > 0) {
        x->la_int[2] -= 1;
        if (sp < x->la_float[2]) sp = x->la_float[2];
    }
    f32 s, c;
    brawl_sincos_rad(0.017453292F * (360.0F - ang), &s, &c);   // Vec2f::rot of (0, speed) by 360 - the heading
    vx = sp * -s;
    vy = sp * c;
    // the gravity energy's own update before the move
    vy += -br_f(d, 8);
    if (vy < 0.0F && br_f(d, 9) > 0.0F && sm_absf(vy) > sm_absf(br_f(d, 9))) vy = -br_f(d, 9);
    // Attack.setPowerAddStatus(speed / 4006 x 4007): the hit's power grows with the speed it flies at
    x->la_float[3] = sp / br_f(d, 10) * br_f(d, 11);
    x->speed[0] = vx;
    x->gspeed = vy;
    x->rot_x = lr * ang;   // (Model.setNodeRotate(3, heading x lr): the pack turns about x toward its flight, drawn only)
    a->posture.pos.x += vx;
    a->posture.pos.y += vy;
    a->kin.ch[0] = v3(vx, 0.0F, 0.0F);
    return true;
}

static void barrel_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    if (x->status != BR_FLY || x->gspeed > 0.0F) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - BR_RADIUS }, to = { a->posture.pos.x, a->posture.pos.y - BR_RADIUS }, at;
    s32 line;
    if (env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
        a->posture.pos.y = at.y + BR_RADIUS;
        x->stage = 1;
        x->rot_x = 0.0F;
        x->speed[0] = x->gspeed = x->la_float[3] = 0.0F;   // (the burst's action stops it: the probe's vel reads 0 on the tick; the speed's power goes with it)
        a->kin.ch[0] = v3(0.0F, 0.0F, 0.0F);
    }
}

// --- dispatch -----------------------------------------------------------------------------------------------------------------------------------------

void brawl_diddy_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from;
    BrawlArtExt *x = brawl_art(a);
    x->visible = 1;
    switch (x->code) {
    case BRAWL_ARTC_DPEANUT:
        a->situation = SM_AIR;
        a->posture.facing = owner->posture.facing;
        *motion0 = PNM_FLY;
        *status0 = PN_FLY;
        break;
    case BRAWL_ARTC_DBANANA:   // made at the origin, as the turnip (the probe's first row: 0, -0.074, 0), then riding his hand
        a->situation = SM_AIR;
        a->posture.facing = 1;
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.pos.y = -BN_GRAVITY;   // (its first update, in the frame it is made, lets gravity act on the origin: the probe's first row 0, -0.074, 0)
        a->posture.pos_prev = a->posture.pos;
        x->la_int[1] = -1;
        x->la_int[2] = 1;   // (made this frame: it rides the hand from the next)
        // its life: 500 frames on the floor, set once (ItmBananaParam's other 65 04; not set again when it lies again: the probe sp_items_lying_edge's banana lies 62
        // frames on the platform and 437 on the main floor, and goes in the 500th; claim brawl.item.life)
        x->la_int[18] = 500;
        x->rate = 0.0F;
        *motion0 = BNM_HELD;
        *status0 = BN_HELD;
        break;
    case BRAWL_ARTC_DGUN:   // the popgun in his hand: made without a place of its own (the probe reads zeros), driven by his scripts
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        break;
    case BRAWL_ARTC_DBARREL: {   // the rocketbarrel torn off by the surface the Boost hit (SpecialHi's 0x129 makes it): it bursts where it is at once (its
        // action 1 changes to the burst, action 2, on the stage contact it is made in); the burst lives IC-int 0 of its block frames (RA-Basic 0 counts it down)
        const BrawlArticleDef *d = brawl_art_def(w, a);
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, owner, m);
        a->posture.facing = owner->posture.facing;
        a->posture.pos = a->posture.pos_prev = owner->posture.pos;
        // (ref: m115:8bc0: Model.getNodeGlobalPosition(getNodeId("JikuN")), node 19 of his model: the pack's mount; the crash's (m115:8f24) the article's own bone)
        u32 node = owner_mode_flies(owner) ? BR_JIKU : d && d->bone >= 0 ? (u32)d->bone : BR_JIKU;
        if (nb > node) {
            Vec3 p = mat43_apply(&m[node], v3(0.0F, 0.0F, 0.0F));
            a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, 0.0F);
        }
        x->ra_int[0] = br_i(d, 12);   // (RA-Basic 0 = the constant 24004, ref: wnDiddyBarrelStatusUniqProcess::initStatus case 2: 10 frames)
        // (the flight of a barrel torn off by a hit: its action 1, whose script changes to subaction 1 itself; the crash's is made at its burst)
        *status0 = barrel_make(w, owner, a) ? BR_FLY : BR_BURST;
        *motion0 = 0;   // (action 2's script changes to subaction 2 itself: starting on it as well ran its gfx thread twice, two BombA)
        break;
    }
    default: break;
    }
}

bool brawl_diddy_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_DPEANUT) return peanut_move(w, a);
    if (x->code == BRAWL_ARTC_DBANANA) return banana_move(w, a);
    if (x->code == BRAWL_ARTC_DBARREL) return barrel_move(w, a);
    return true;
}

void brawl_diddy_stage(World *w, Entity *a)
{
    if (brawl_art(a)->code == BRAWL_ARTC_DPEANUT) peanut_stage(w, a);
    if (brawl_art(a)->code == BRAWL_ARTC_DBANANA) banana_stage(w, a);
    if (brawl_art(a)->code == BRAWL_ARTC_DBARREL) barrel_stage(w, a);
}

// A counter's part (Marth's, Ike's) that a flying peanut touches ends it on that very tick, without the hit's bounce: state 6 in the row of the contact at the
// place of its move, gone in the next (the probe: xr_diddy_peanut__marth_counter 305, __ike_counter 306; claim brawl.diddy.peanut-counter)
void brawl_diddy_peanut_countered(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_DPEANUT || x->status != PN_FLY) return;
    hitboxes_off(a);
    x->connected = 0;
    item_end(w, a, PN_END, PNM_END, false);
}

// After the hits: a peanut that struck bounces off and ends with its next move
void brawl_diddy_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_DBANANA) {
        banana_resolve(w, a);
        return;
    }
    if (x->code != BRAWL_ARTC_DPEANUT || x->status != PN_FLY || !x->connected) return;
    x->speed[0] = -0.25F * x->speed[0];
    x->speed[1] = 0.25F * x->speed[1] + 1.0F;
    x->la_int[0] = 1;
    x->connected = 0;
}
