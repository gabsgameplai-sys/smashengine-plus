// brawl_art_items.c — the light items of Brawl that run on the thrown-item machine of Peach's turnip (brawl_art_peach.c): the turnip itself, and the three uncommon
// items her Vegetable pulls (1 in 80): Mr. Saturn (itKind 19, ItmDoseisan), the Bob-omb (itKind 6, ItmBombhei) and the Beam Sword (itKind 4, ItmBeamSword).
// The game runs them all as BaseItems whose behaviour is data (item/ItmParam.pac: the physical constants, read by brawl_art_peach.c it_of when the world has them, claim
// brawl.item.param-block; ItmCommonParam.pac: the motion scripts); the row of constants per item below, fitted on the probe's traces (tests/brawl/sp_peach_lw_rare_*), is what is
// not in the parameter file (the animation, the damage base, the floor rules) and the fallback for assets built without it. An item's article is one of the owner's article defs
// (brawl_article.c kArtFighters, Peach's list), whose wn_kind is the probe's 1000 + itKind. Claims brawl.item.light.*.
#include "brawl_article_int.h"

#include "brawl_itemparam.h"
#include "sm_env.h"

const BrawlLightItem kBrawlLightItems[BRAWL_LIGHT_ITEMS] = {
    // the turnip (ItmDaikon, itKind 86): frames 1 a tick over 119; gravity 0.051, x friction 0.0025, fall limit 1.8; the hit makes it bounce off (-0.12 vx, 0.12 vy + 1.3)
    // and end; the floor ends it 0.5 under its centre; damage 2 + 3 v - 0.4 (claim brawl.peach.turnip-damage)
    { 86, 1086, 5, 1.0F, 119.0F, 0.0F, 0.051F, 0.0025F, 1.8F, 0.5F, 0.49F, 0.7F, 0.0F, 2.0F, 3.0F, 0.12F, 1.3F, 0.0F, 0.0F, 0, 8u },
    // Mr. Saturn (itKind 19, ItmDoseisan): his animation steps 10 a tick over 120; gravity 0.06, x friction 0.001, fall limit 1.8; thrown at the item throw table's (brawl_item_throw_row) speed and angle scaled by 0.6724 in
    // x and 0.82 in y (the item's throw scale s: s squared in x, s in y) (every throw of the probe's: tilt, smash, up, dash, air); a down throw sends him up at 2.5761; the hit keeps his hitbox on and bounces him
    // (-0.16 vx, 0.16 vy + 1.8), a floor after a hit bounces him once at 0.68 and the next ends it; damage 3 + 1.5 v - 0.4; shield damage 42
    { 19, 1019, 5, 10.0F, 120.0F, 0.0F, 0.06F, 0.001F, 1.8F, 3.4F, 0.6724F, 0.82F, 2.57611F, 3.0F, 1.5F, 0.16F, 1.8F, 0.68F, 42.0F, 0, 8u },
    // the Bob-omb (itKind 6, ItmBombhei): animation 5 a tick over 87 in the hand, 1 a tick in the air; gravity 0.074, x friction 0.0025, fall limit 2.0 (a guess: no probe throw reached it), floor 3.9 under its centre;
    // thrown at the turnip's speeds x2.04084 in x and x1.42857 in y; it has no hitbox in the air and goes off (state 7, motion 4) on the floor or on a fighter's body
    // (within 1.14 of a hurt part), a down throw sets it off on the spot (drop_vy < 0); the blast: power 25 + 2.87986 v, radius 8, element 5, hit sound [3, 11]; floor 0.68
    // bounces the speed it leaves on
    { 6, 1006, 5, 5.0F, 87.0F, 1.0F, 0.074F, 0.0025F, 2.0F, 3.9F, 1.0F, 1.0F, -1.0F, 25.0F, 2.87986F, 0.0F, 0.0F, 0.68F, 2.0F, 0, 8u },
    // the Beam Sword (itKind 4, ItmBeamSword): a swing item: the holder's wait is the plain Wait (kind 0); animation 1 a tick over 58; gravity 0.08, x friction 0.0025, floor 8.05
    // under its centre; a throw with Z (the LightThrow 254) lobs it up at 2.0681 and back 0.3647; it lies on the floor after (state 4, motion 5), sliding on 0.0517 a tick. Held,
    // dropped and thrown it is matched (sp_peach_lw_rare_beamsword_hold / _throw); the swings (Item_Swing 158, the dash and smash versions: the game's term 10018) are not ported
    // (brawl.item.sword-swing), nor its thrown hitboxes (two spheres of radius 3, power 5, angle 361 along the blade, which spins)
    { 4, 1004, 0, 1.0F, 58.0F, 0.0F, 0.08F, 0.0025F, 2.0F, 8.05F, 1.0F, 1.0F, 0.0F, 5.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 7, 4u },
};

s32 brawl_light_item_index(s32 wn_kind)
{
    for (s32 i = 0; i < BRAWL_LIGHT_ITEMS; i++)
        if (kBrawlLightItems[i].wn_kind == wn_kind) return i;
    return 0;
}

// ref: BaseItem::setupThrowAttack (0x809988F4): when the item's customizer allows it (itCustomizerInterface::isUseThrowRotParam: true for every item but the
// box, itCBoxCustomizer), a throw gives the item's kinetic module a rotation energy of -(p3404, p3405, p3406) (ItmParam f[3..5]), the x and z negated when the
// throw's speed goes left; BaseItem::fall gives the same to a drop at a speed of 0.5 or more. itKineticModuleImpl::addRotation brakes it 0.02 a frame and
// StageObject::updatePosture adds it to the posture's turn (claims brawl.item.throw-spin, brawl.diddy.banana.tumble)
void brawl_item_spin_throw(const World *w, s32 itkind, f32 vx, f32 spd[3])
{
    f32 sx = vx < 0.0F ? -1.0F : 1.0F;
    spd[0] = -sx * brawl_itm_f(w, itkind, 3, 0.0F);
    spd[1] = -brawl_itm_f(w, itkind, 4, 0.0F);
    spd[2] = -sx * brawl_itm_f(w, itkind, 5, 0.0F);
}

void brawl_item_spin_step(f32 ang[3], f32 spd[3])
{
    for (int i = 0; i < 3; i++) {
        if (spd[i] == 0.0F) continue;
        ang[i] += spd[i];
        if (ang[i] >= 360.0F) ang[i] -= 360.0F;
        else if (ang[i] < 0.0F) ang[i] += 360.0F;
        spd[i] = sm_absf(spd[i]) <= 0.02F ? 0.0F : spd[i] > 0.0F ? spd[i] - 0.02F : spd[i] + 0.02F;
    }
}

// A turnip-machine item's model scale: its ItmParam f[40] (the turnip 1.3, Mr. Saturn 1.15, the Bob-omb 1, the Beam Sword 1.4)
f32 brawl_light_item_scale(const World *w, const BrawlArtExt *x)
{
    s32 i = x->la_int[12];
    return i >= 0 && i < BRAWL_LIGHT_ITEMS ? brawl_itm_f(w, kBrawlLightItems[i].itkind, 40, 1.0F) : 1.0F;
}

// (the turnip-machine items and Snake's grenade keep it in RA-Float 6..8, the turn a frame in 9..11)
bool brawl_light_item_turn(const Entity *a, f32 out[3])
{
    const BrawlArtExt *x = brawl_cart(a);
    if ((x->code != BRAWL_ARTC_TURNIP && x->code != BRAWL_ARTC_GRENADE) || (x->ra_float[6] == 0.0F && x->ra_float[7] == 0.0F && x->ra_float[8] == 0.0F)) return false;
    out[0] = x->ra_float[6], out[1] = x->ra_float[7], out[2] = x->ra_float[8];
    return true;
}

// ref: BaseItem::updateLifeTime (0x80994F0C): the life (LA-Basic 9, set by its lying motion's script: 65 04) counts down while the item lies on the floor; at 0 it
// goes (its status 6, the vanish motion: ef_common 34 EraseSmoke and sound 8111). True when it went. Claim brawl.item.life.
bool brawl_item_life_tick(World *w, Entity *a, s32 *life)
{
    if (--*life > 0) return false;
    brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
    brawl_sound_play(w, a, BSND_ITEM_VANISH);
    brawl_art_remove(w, a);
    return true;
}

// ref: BaseItem::updateLifeTime / renderPre: while the life is under ItmCommon i[0] (180) and the item's ItmParam i[7] is 1, its model shows two frames of three
// (the blink counter 1 -> 2 -> 0, hidden at 0). `life` is the count after this frame's step (claim brawl.item.life-blink). Render only.
bool brawl_item_blink_hidden(const World *w, s32 itkind, s32 life)
{
    if (life <= 0 || brawl_itm_i(w, itkind, 7, 1) != 1) return false;
    s32 k = (s32)brawl_itm_common_i(w, 0, 180) - 2 - life;
    return k >= 0 && k % 3 == 2;
}

// ref: the item jostle's energy (itKineticModuleImpl, soJostle::move) on a lying item: the push of `dx` along x goes along the floor it lies on, dx cos^2 of the
// floor's slope along the line (x by cos^3, y by cos^2 sin: the probe sp_items_lying_slope's 0.29530 and 0.03038 a tick on Yoshi's Island's 0.103 slope, where
// a plain projection, cos^2 and cos sin, is 0.0016 a tick too far; which of the kinetic module's steps adds the second cos is not read), and the item stays its
// height over the floor at its new place (the next line of the floor where it passes a vertex). Past the floor's end (no floor
// within a step under its new place: its centre's x, the probe sp_items_lying_edge's banana at 59.414 off Battlefield's platform ending at 59.230, still on at 59.114)
// it falls (each item's fall: from rest, from the next tick) and lies again where it lands. Claim brawl.item.lying-fall.
void brawl_item_lying_push(World *w, Entity *a, f32 dx)
{
    const BrawlArtExt *x = brawl_cart(a);
    f32 rest;
    switch (x->code) {
    case BRAWL_ARTC_DBANANA: rest = brawl_banana_rest(); break;
    case BRAWL_ARTC_ZARMOR: rest = brawl_zarmor_rest(w); break;
    case BRAWL_ARTC_FOOD: rest = brawl_food_rest(w); break;
    case BRAWL_ARTC_TURNIP: rest = brawl_turnip_rest(w, a); break;
    default: a->posture.pos.x += dx; return;
    }
    // the floor under it, looked for from a step over the floor's height at its place
    const f32 step = 1.0F;
    Vec2 p = { a->posture.pos.x, a->posture.pos.y - rest + step };
    f32 d0;
    s32 line = env_floor_below(w, p, &d0);
    if (line < 0 || d0 < -2.0F * step) {   // (no floor under it: along x, as before)
        a->posture.pos.x += dx;
        return;
    }
    f32 off = a->posture.pos.y - (p.y + d0);   // (its height over the floor, as it lies)
    Vec2 n = { 0.0F, 1.0F };
    f32 dist;
    u32 fl;
    if (!env_floor_project(w, line, p, &dist, &n, &fl) || n.y <= 0.0F) n = (Vec2){ 0.0F, 1.0F };
    f32 c2 = n.y * n.y, mx = dx * c2 * n.y, my = -dx * n.x * c2;
    Vec2 q = { a->posture.pos.x + mx, a->posture.pos.y - off + my + step };
    f32 d1;
    s32 l1 = env_floor_below(w, q, &d1);
    a->posture.pos.x = q.x;
    if (l1 < 0 || d1 < -2.0F * step) {   // off the floor's edge: it falls
        a->posture.pos.y += my;
        switch (x->code) {
        case BRAWL_ARTC_DBANANA: brawl_banana_fall(w, a); break;
        case BRAWL_ARTC_ZARMOR: brawl_zarmor_fall(w, a); break;
        case BRAWL_ARTC_FOOD: brawl_food_fall(w, a); break;
        default: brawl_turnip_fall(w, a); break;
        }
        return;
    }
    a->posture.pos.y = q.y + d1 + off;
}

// The height of floor line `line` under x, from a sweep's contact `at` on it: an item that meets a sloped floor sits on the floor under where its step ended, not
// where its path crossed the line (the probe sp_items_lying_slope's banana lands at the floor's height under its x, 0.007 under the crossing on the 0.103 slope)
f32 brawl_item_floor_y(const World *w, s32 line, Vec2 at, f32 x)
{
    f32 dist;
    Vec2 n;
    u32 fl;
    return env_floor_project(w, line, (Vec2){ x, at.y }, &dist, &n, &fl) ? at.y + dist : at.y;
}
