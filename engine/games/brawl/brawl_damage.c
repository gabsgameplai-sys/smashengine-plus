// brawl_damage.c — see brawl_damage.h.
#include "brawl_wall.h"
#include "brawl_damage.h"
#include "brawl_fxevent.h"

#include <stdio.h>
#include <string.h>

#include "brawl_hit.h"
#include "sm_kopredict.h"
#include "sm_param.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_skel.h"
#include "brawl_uniq.h"
#include "brawl_sound.h"
#include "sm_env.h"

static f32 icf(const World *w, const Entity *e, s32 ic) { return brawl_ic_basic_f((World *)w, (Entity *)e, ic); }

// ref: soDamageModuleImpl::notifyEventCollisionHit2nd (0x80769D10), the knockback (reaction), in the
// game's order (no fused multiply-adds there, so it is exact; claim brawl.kb.formula):
//   kb = bkb + (0.01 * kbg) * (18 + elem * (1.4 * (wm * (0.1 * P + 0.05 * (P * D)))))
//   set knockback (fkb != 0): P*... becomes 1 + 0.05 * (10 * fkb)
// with P the victim's damage after the hit, D the damage dealt, wm the victim's weight factor
// 200 / (w + 100) (soDamageModuleActor::getWeightReactionMul), elem the element's multiplier (1 for
// the elements these fighters use), then times the reaction multipliers (1) and clamped to [0, 2500].
// The elements whose knockback takes the victim's weight factor (soDamageModuleImpl::notifyEventCollisionHit2nd:
// tbl_80ad7590[element & 31], read from a dump; elements 9..12, 20 (paralyze), 22 and 23 don't; claim brawl.kb.element-weight)
static bool element_weighs(u32 element)
{
    static const u8 tbl[24] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 0 };
    element &= 31u;
    return element >= 24 ? true : tbl[element] != 0;
}

f32 brawl_knockback_set(const World *w, const Entity *vic, f32 p, f32 d, const Hitbox *hb, f32 set_mul)
{
    return brawl_knockback_weight(w, brawl_char(w, vic)->weight, p, d, hb, set_mul);
}

// The same for a victim that is not a fighter (King Dedede's Waddle minions: weight 100, claim brawl.dedede.follower-hit)
f32 brawl_knockback_weight(const World *w, f32 weight, f32 p, f32 d, const Hitbox *hb, f32 set_mul)
{
    f32 wm = element_weighs(hb->element) ? (1.0F / (weight + 100.0F)) * 200.0F : 1.0F;   // (the reciprocal times 200: the probe's Link, weight 104, takes the knockback of this order to the last bit; claim brawl.kb.weight-order)
    f32 t;
    if (hb->wkb != 0.0F) {
        // (a set knockback multiplies by 1.4 before the weight factor: wm * (1.4 * t) is the order both the probe's Snake forward tilt
        // (wkb 20, 76.3333282) and Ike's Aether first hit (wkb 140, 128.444458) on a Fox of weight 80 give)
        t = 1.0F + 0.05F * (10.0F * hb->wkb);
        t = sm_param_f(SM_P_BRAWL_KB_WEIGHT_MUL, SM_PARAM_COMMON, w->tick) * t;
        t = wm * t;
        t *= set_mul;   // (1 but for Link's boomerang pull: brawl_hit.c)
    } else {
        f32 pd = p * d;
        t = (0.1F * p) + (0.05F * pd);
        t = wm * t;
        t = sm_param_f(SM_P_BRAWL_KB_WEIGHT_MUL, SM_PARAM_COMMON, w->tick) * t;
    }
    t = 1.0F * t;
    t = sm_param_f(SM_P_BRAWL_KB_ADD, SM_PARAM_COMMON, w->tick) + t;
    t = (0.01F * hb->kbg) * t;
    f32 kb = hb->bkb + t;
    if (kb < 0.0F) kb = 0.0F;
    const f32 km = brawl_rule_f(w, SM_P_RULE_KB_MUL);   // (rule.kb.mul: the rhythm fight's mode only; 1 the game's own)
    if (km != 1.0F) kb *= km;
    f32 cap = sm_param_f(SM_P_BRAWL_KB_CAP, SM_PARAM_COMMON, w->tick);
    if (kb > cap) kb = cap;
    return kb;
}

f32 brawl_knockback(const World *w, const Entity *vic, f32 p, f32 d, const Hitbox *hb)
{
    return brawl_knockback_set(w, vic, p, d, hb, 1.0F);
}

// ref: soStopModuleImpl::calcHitStopFrame (0x80772B54), as soDamageUtilActor::getDamageHitStopFrame
// (0x8076E328, the victim) and ::calcHitStopFrame (0x8076E14C, the attacker) call it:
// floor(min((damage * IC 2019 + IC 2020) * hitbox hitlag multiplier, IC 2018)), 0 for no damage
// (claim brawl.hit.hitlag). Electric hitboxes (element 3) multiply by IC 2028.
f32 brawl_hitlag_mul(const World *w, const Entity *e, const Hitbox *hb)
{
    // the probe: Fox's electric reflector hitbox (5.25%) stops its user 10 frames, floor(7.02 x 1.5)
    return hb->element == BRAWL_ELEMENT_ELEC ? hb->hitlag_mul * icf(w, e, 2028) : hb->hitlag_mul;
}

s32 brawl_hitlag(const World *w, const Entity *e, f32 damage, f32 mul)
{
    if (!(damage > 0.0F)) return 0;
    f32 f = (icf(w, e, 2020) + damage * icf(w, e, 2019)) * mul;
    f32 max = icf(w, e, 2018);
    if (f > max) f = max;
    return (s32)f;
}

// ref: soDamageUtilActor::getDamageLevel (0x8076DE4C): the hitstun against IC 2003..2005 (10, 21, 32)
s32 brawl_damage_level(const World *w, const Entity *e, f32 hitstun)
{
    if (hitstun < icf(w, e, 2003)) return 0;
    if (hitstun < icf(w, e, 2004)) return 1;
    if (hitstun < icf(w, e, 2005)) return 2;
    return 3;
}

// ref: soDamageUtil::getDamageAngle (0x8076B508) with soDamageUtilActor::getDamageAngle's constants
// (0x8076DF6C: IC 2006 the airborne Sakurai angle, 2007 its grounded maximum in degrees, 2008/2009
// the knockback it grows over): the Sakurai angle (361) on the ground is 0 below knockback 60, else
// deg2rad(1 + 37 * (kb - 60) / (88 - 60)) up to 37 degrees
f32 brawl_damage_angle(const World *w, const Entity *e, f32 kb, s32 vector, bool air)
{
    const f32 deg2rad = 0.0174532924F;
    if (vector != 361) return deg2rad * (f32)vector;
    if (air) return icf(w, e, 2006);
    f32 lo = icf(w, e, 2008), hi = icf(w, e, 2009), max = icf(w, e, 2007);
    if (kb < lo) return 0.0F;
    f32 t = (kb - lo) / (hi - lo);
    f32 a = deg2rad * (1.0F + max * t);
    f32 amax = deg2rad * max;
    return a > amax ? amax : a;
}

// --- work-variable helpers ----------------------------------------------------------------------------

static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_on(BrawlExt *x, int n) { x->ra_bit[n / 32] |= 1u << (n % 32); }
static void ra_off(BrawlExt *x, int n) { x->ra_bit[n / 32] &= ~(1u << (n % 32)); }

// --- applying a hit ------------------------------------------------------------------------------------

// The reaction status. ref: soDamageTransactorActor::setupDamageStatusNormal (0x8076CBC8): on the
// ground, a launch that leaves the floor (its angle to the floor's normal under 90 degrees) goes
// airborne (Damage_Fly at level 3, else Damage_Air); one along or into the floor keeps Damage below
// level 3 (a flat launch never flies: level 3 drops to 2) and flies at 3 (bouncing up by IC 2014 if
// it points more than IC 2013 into the floor). In the air: Damage_Fly at level 3, else Damage_Air.
// Damage_Fly becomes Damage_Fly_Roll outside 70..110 degrees from 100% with a 0.3 chance
// (soDamageUtilActor::getDamageFlyStatus 0x8076E068). On the ground below that, a trip may be drawn (Slip_Down:
// knockback >= IC 2032 or a hitbox trip rate; brawl_slip_damage).
// ref: randf (0x8003FB64): mtRand's 31-bit draw >> 8, a float in [0, 1) on 2^-23 steps
f32 brawl_randf(World *w, Entity *e, const char *purpose)
{
    u32 raw = rng_gameplay(w, entity_index(w, e), purpose, 0) & 0x7FFFFFFFu;
    return (f32)(raw >> 8) * (1.0F / 8388608.0F);
}

// IC-Basic 3506 (Owner_Param_Float_Auto_Handi) and 3507 (Owner_Param_Float_Slip_Mul) are the owner's, outside the
// common block: no handicap (0), slips at their rate (1)
#define SLIP_AUTO_HANDI 0.0F
#define SLIP_MUL 1.0F

// ref: ftUtil::isSlip (0x8089E820): not with LA-Bit 37 (Disable_Slip) or LA-Basic 9 (No_Slip_Frame) left; kind 1 (the
// run's turn) IC 3212 + (1 + handicap) / 2 x (IC 3211 - IC 3212), kind 2 (the dash) the same of 3210 / 3209, each times
// IC 3208 / the floor's friction (1 here); kinds 3 and 4 (walk, landing) only on a slippery floor or item (the
// abnormal module: none here); then IC 3507 x that against a randf draw (the probe's isSlip draws each dash frame)
bool brawl_slip(World *w, Entity *e, s32 kind)
{
    BrawlExt *x = brawl_ext(e);
    if (w->rules.no_trips) return false;   // (the trips toggle: MatchRules.no_trips)
    if ((x->la_bit[37 / 32] >> (37 % 32)) & 1) return false;
    if (x->la_int[9] > 0) return false;
    f32 f = 0.0F;
    if (kind == 1 || kind == 2) {
        f32 hi = icf(w, e, kind == 1 ? 3211 : 3209), lo = icf(w, e, kind == 1 ? 3212 : 3210);
        f = lo + (1.0F + SLIP_AUTO_HANDI) * 0.5F * (hi - lo);
        if (f != 0.0F) f = f * (icf(w, e, 3208) / 1.0F);
        // rule.trip.chance (research/rules/knobs.md): a pack's chance per dash / run turn replaces the one above (0: no random trips,
        // Project M's "Tripping Rate is 0"); the sentinel keeps Brawl's. Kinds 3 and 4 (slippery floors) are not random trips.
        f32 rc = brawl_rule_f(w, SM_P_RULE_TRIP_CHANCE);
        if (rc >= 0.0F) f = rc;
    }
    if (f == 0.0F) return false;
    f32 r = SLIP_MUL * f;
    return r != 0.0F && r >= brawl_randf(w, e, "slip");
}

// ref: ftUtil::isSlipDamage (0x8089EC44) through ftDamageTransactorImpl::isSlip (0x8085C3E8, not once knocked out):
// not with LA-Bit 37 or LA-Basic 10 (No_Damage_Slip_Frame) left; IC 3207 + (1 + handicap) / 2 x (IC 3206 - IC 3207)
// (0.135) plus the hitbox's trip rate against a randf draw (the probe: Skull Bash's 0.3 trips Fox on 0.197; Drill
// Rush's 0 doesn't on 0.246 or 0.695)
bool brawl_slip_damage(World *w, Entity *e, f32 bonus)
{
    BrawlExt *x = brawl_ext(e);
    if (w->rules.no_trips) return false;
    if ((x->la_bit[37 / 32] >> (37 % 32)) & 1) return false;
    if (x->la_int[10] > 0) return false;
    f32 hi = icf(w, e, 3206), lo = icf(w, e, 3207);
    f32 f = lo + (1.0F + SLIP_AUTO_HANDI) * 0.5F * (hi - lo);
    // rule.trip.hit_chance: a pack's base chance replaces it (0: only a hitbox's own trip rate trips, as in Project M)
    f32 rc = brawl_rule_f(w, SM_P_RULE_TRIP_HIT_CHANCE);
    if (rc >= 0.0F) f = rc;
    if (f == 0.0F || f + bonus == 0.0F) return false;
    return f + bonus >= brawl_randf(w, e, "slip_damage");
}

// ref: setupDamageStatusNormal (0x8076CBC8, the ground branch at level 3): a launch into the floor by more than IC 2013 past a right angle
// to the floor's normal bounces up: its y is multiplied by -IC 2014 (0.8). The floor is flat on the stages here (the normal is up); the
// logged launch is the bounced one (the probe: Ganondorf's air Wizard's Foot sweetspot on a standing Fox, 290 degrees, 2.53 down -> 2.02 up).
// A flat launch (angle 0) never flies (level 3 drops to 2) and doesn't bounce. Claim brawl.damage.ground-bounce
void brawl_ground_bounce(World *w, Entity *e, BrawlDamage *d)
{
    if (e->situation != SM_GROUND || d->level < 3 || d->angle == 0.0F || !(d->launch.y < 0.0F)) return;
    f32 len2 = d->launch.x * d->launch.x + d->launch.y * d->launch.y;
    if (!(len2 > 0.0F)) return;
    f32 sc, cc;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(icf(w, e, 2013)), &sc, &cc);
    // the angle to the normal (0, 1) exceeds 90 degrees + IC 2013: cos < -sin(IC 2013), i.e. y / |launch| < -sin
    if (d->launch.y * d->launch.y > sc * sc * len2) {
        // ref: soDamageEffectorImpl::reqDamageGroundBeatDownEffect (0x8076BB50): req(ef_common 9, the fighter's place, z turned by atan2(-x, y) of the
        // launch before the bounce, scale 1) as the bounce is decided (the probe, sp_ganon_kick_air_hit_sweet t357; claim brawl.fx.beat-down)
        f32 rz = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(-d->launch.x, d->launch.y)) * 57.29578F;
        brawl_gfx_world(w, e, 9, e->posture.pos, (Vec3){ 0.0F, 0.0F, rz }, 1.0F);
        d->launch.y *= -icf(w, e, 2014);
    }
}

s32 brawl_damage_status(World *w, Entity *e, BrawlDamage *d)
{
    bool fly;
    // ref: soDamageTransactorActor::setupDamageStatusNormal (0x8076CBC8): the sleep element (9) on a grounded victim is damage status kind 11, the
    // sleep (Damage_Song_Start); in the air it is an ordinary hit (claim brawl.purin.sing-sleep)
    if (d->flags & BRAWL_DMG_SLEEP) return BST_SONG_START;
    if (d->flags & BRAWL_DMG_ICE) return BST_ICE;   // (setupDamageStatusNormal's damage kind 15: brawl_ice.c)
    if (e->situation == SM_GROUND) {
        d->flags |= BRAWL_DMG_GROUNDED;
        // ref: setupDamageStatusNormal (0x8076CBC8, the attribute switch): a hit of the Slip element (8) on a grounded fighter picks the damage kind 9 when it deals
        // no damage (Slip, 0x89) and 10 when it does (Slip_Down, 0x8A), at level 2 and whatever the launch (the banana at rest against the thrown one; Wario's Waft
        // is the first). Claim brawl.damage.slip-element
        if (d->flags & BRAWL_DMG_SLIP) {
            d->level = 2;
            return d->damage == 0.0F ? 0x89 : 0x8A;
        }
        if (d->angle == 0.0F && d->level > 2) d->level = 2;
        // the floor is flat on the stages here: the launch leaves it when it points up
        if (d->launch.y > 0.0F) {
            fly = d->level >= 3;
            if (!fly) return BST_DAMAGE_AIR;
        } else if (d->level >= 3) {
            fly = true;
        } else {
            // ref: setupDamageStatusNormal (0x8076CBC8) -> ftDamageTransactorImpl::checkDownDamage (0x8085CE0C): a fighter lying (Down 0x4A,
            // Down_Wait 0x4D, Down_Damage 0x54: the damage kinds 1..3 of the table at 0x80B0C798) hit along or into the floor at knockback
            // IC 2025 or more takes Down_Damage (kind 3), RA-Bit 27 (the longer reaction) from IC 2026 when the angle is under IC 2027
            // degrees; from IC 2026 at a steeper angle, or under IC 2025 (the jab reset), the hit goes on to Damage (or a trip) as on a
            // standing fighter. A knocked-out fighter (LA-Bit 24) always takes Down_Damage. The victim keeps his facing (brawl_damage_apply).
            // Claim brawl.down.damage
            BrawlExt *x = brawl_ext(e);
            s32 st = x->status;
            bool lying = st == 0x4A || st == 0x4D || st == 0x54;
            if ((x->la_bit[0] >> 24) & 1u) return 0x54;
            if (lying && d->knockback >= icf(w, e, 2025)) {
                if (d->knockback < icf(w, e, 2026)) {
                    x->ra_bit[0] &= ~(1u << 27);
                    return 0x54;
                }
                if (d->angle < 0.017453292F * icf(w, e, 2027)) {
                    x->ra_bit[0] |= 1u << 27;
                    return 0x54;
                }
            }
            // ref: setupDamageStatusNormal (0x8076D134): knockback past IC 2032, or a hitbox with a trip rate, draws a
            // trip (isSlip -> Slip_Down, 0x8A); claim brawl.trip
            // (a hitbox of the Slip element - Wario Waft's - puts the tripped fighter in Slip, 0x89, the version of the trip with no fall's frame 0; claim
            // brawl.wario.slip)
            if ((d->knockback >= icf(w, e, 2032) || d->trip != 0.0F) && brawl_slip_damage(w, e, d->trip)) return d->flags & BRAWL_DMG_SLIP ? 0x89 : 0x8A;
            return BST_DAMAGE;
        }
    } else {
        fly = d->level >= 3;
        if (!fly) return BST_DAMAGE_AIR;
    }
    // ref: soDamageUtilActor::getDamageFlyStatus (0x8076E068): a launch inside IC 2015 .. 2016 (70 .. 110 degrees: the DamageFlyTop
    // range) flies plainly; outside it, from IC 22003 percent, a randf under IC 2017 rolls (the probe: Bowser's back throw, 45 degrees, rolls
    // Peach at 100% and more; claim brawl.damage.fly-roll)
    f32 a = d->angle;
    if (!(a > icf(w, e, 2015) && a < icf(w, e, 2016)) && e->fighter.percent >= (f32)brawl_ic_basic_i(w, e, 22003) &&
        brawl_randf(w, e, "damage_fly_roll") < icf(w, e, 2017))
        return 0x46;   // Damage_Fly_Roll
    return BST_DAMAGE_FLY;
}

// ref: soDamageTransactorActor::setupDamageStatusNormal (0x8076CBC8): the damage log, the victim
// facing the attacker's side, the reaction status (its kinetic type sets the energies from the log,
// brawl_status.c change_kinetic), then the hitlag.
// Super/Heavy Armor (PSA 1E 00; Ike's SpecialHi2): a hit it holds is taken as damage and hitlag only, no damage event, reaction
// status, knockback or turn (the probe: a Thunder Jolt on Aether's armor adds its 6.3, freezes Ike 3 frames and logs two hits and no
// damage; claim brawl.ike.armor). Kind 2 holds a hit whose knockback is at most the tolerance (ref: soDamageNoReactionModule::checkNoReaction
// 0x807BBE7C, type 2 against the hit's +0xC; the probe: Diddy's charge, IC 4014 = 30, holds Mario's fireball of 26.2 and 5.25% yet yields to
// a jab of 30.33; claim brawl.diddy.hi-armor)
bool brawl_armor_holds(const Entity *e, f32 knockback)
{
    const BrawlExt *x = brawl_cext(e);
    return x->armor_kind == 1 || (x->armor_kind == 2 && knockback <= x->armor_tol);
}

static bool is_damage(s32 s);

// ref: Fighter::setFlower (0x80843CE8) with ftDamageTransactorImpl::onFlowerDamage (0x8085C590): a flower hit adds IC 3461 x its damage
// to the flower's time (the clatter of index 1, at most IC 3460) and grows it; a first one attaches the flower item (kind 47, the probe's 1047:
// brawl_flower_item_update) with IC 23145 + that time, shrinking IC 3458 a frame and IC 3459 an input. LA-Bit 9 says it is up, LA-Float 6 its
// damage total (the item's size: IC 3462 + total x IC 3464 up to IC 3463, presentation). Claim brawl.purin.flower.
static void flower_hit(World *w, Entity *e, f32 damage)
{
    BrawlExt *x = brawl_ext(e);
    f32 rate = icf(w, e, 3461) * damage;
    if ((x->la_bit[0] >> 9) & 1u) {
        f32 t = x->clat1 + rate;
        x->clat1 = t > icf(w, e, 3460) ? icf(w, e, 3460) : t;
        x->la_float[6] += damage;
    } else {
        x->la_bit[0] |= 1u << 9;
        x->clat1 = rate + (f32)brawl_ic_basic_i(w, e, 23145);
        x->clat1_dec = icf(w, e, 3458);
        x->clat1_in = icf(w, e, 3459);
        x->clat1_x = x->clat1_y = 0;
        x->la_float[6] += damage;
        x->la_int[24] = 0;
        // ItemManage.attachItem(47): the item is made now (the probe's row of the hit tick has it at the origin, frame 0) and placed from the
        // first tick out of hitlag on. Claim brawl.flower.item.
        x->flw_state = 2;
        x->flw_id = brawl_world(w)->item_serial++;
        x->flw_frame = 0.0F;
        x->flw_vy = 0.0F;
        x->flw_pos = v3(0.0F, 0.0F, 0.0F);
        x->flw_lr = (s8)e->posture.facing;
    }
}

// The flower item's tick (BaseItem's update, after the fighter's own: brawl_game.c collide), none in the fighter's hitlag. Attached it stands
// on the fighter's anchor (entry 1 of the anchored item positions: that bone's matrix applied to the entry's translation) and counts its
// motion frame; once the flower is gone (Fighter::setFlower(0, drop): ItemManage.dropAttach(47, 90 degrees, 0)) it falls from where it stood
// (BaseItem::fall with no speed; gravity 0.05 a frame, as measured) to the floor under it, stays a tick there and goes. Claim brawl.flower.item.
#define FLOWER_GRAVITY 0.05F
void brawl_flower_item_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!x->flw_state) return;
    if (x->flw_state == 6) {
        x->flw_state = 0;
        return;
    }
    x->flw_frame += 1.0F;
    const BrawlChar *c = brawl_char(w, e);
    bool up = (x->la_bit[0] >> 9) & 1u;
    if (x->flw_state == 2) {
        // ref: Fighter::setFlower: ItemManage.scaleAttach(47, (IC 3462 + the flower's damage so far x IC 3464, at most IC 3463) x IC 3049)
        f32 sc = icf(w, e, 3462) + x->la_float[6] * icf(w, e, 3464);
        if (sc > icf(w, e, 3463)) sc = icf(w, e, 3463);
        x->flw_scale = sc * icf(w, e, 3049);
        if (c->nanchor > 1) {
            Mat43 m[SM_MAX_BONES];
            u32 nb = brawl_skel_pose(w, e, m);
            if ((u32)c->anchor[1].bone < nb) x->flw_pos = mat43_apply(&m[c->anchor[1].bone], c->anchor[1].off);
        } else {
            x->flw_pos = v3(e->posture.pos.x, e->posture.pos.y + 10.0F, e->posture.pos.z);   // (no anchor table: above the fighter)
        }
        if (!up) x->flw_state = 3;
        return;
    }
    f32 y0 = x->flw_pos.y;
    x->flw_vy -= FLOWER_GRAVITY;
    x->flw_pos.y += x->flw_vy;
    f32 dist;
    if (env_floor_below(w, (Vec2){ x->flw_pos.x, y0 }, &dist) >= 0 && x->flw_pos.y <= y0 + dist) {
        x->flw_pos.y = y0 + dist;
        x->flw_state = 6;
    }
}

// ref: Fighter::processFixPosition (0x808391DC, the flower block): every frame out of hitlag the counter LA-Basic 24 counts to IC 23147,
// then (out of any invincibility) the flower deals IC 23146 and the counter starts over; the flower goes when its clatter has run out.
// Claim brawl.purin.flower.
void brawl_flower_tick(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!((x->la_bit[0] >> 9) & 1u)) return;
    s32 c = x->la_int[24];
    if (c + 1 > brawl_ic_basic_i(w, e, 23147) && e->hit.body.invincible <= 0) {
        x->la_int[24] = 0;
        e->fighter.percent += (f32)brawl_ic_basic_i(w, e, 23146);
    } else {
        x->la_int[24] = c + 1;
    }
    if (x->clat1 <= 0.0F) {
        x->la_bit[0] &= ~(1u << 9);
        x->la_float[6] = 0.0F;
    }
}

// The flower item as drawn (render-side, never read by the sim; claim brawl.flower.item): its place (Mat43: axes scaled by the item's size,
// translation at its origin) and the motion frame. Attached it takes the head bone's turn and the anchor's own (Euler z y x, radians), falling
// it stays upright. False when the fighter has no flower item.
bool brawl_flower_prop(const World *w, const Entity *e, Mat43 *place, f32 *frame)
{
    const BrawlExt *x = brawl_cext(e);
    if (!x->flw_state || e->kind != SM_KIND_FIGHTER) return false;
    // (made at the hit, placed from the first tick out of hitlag on: until its first update the item stands at the origin; not drawn there.
    // claims brawl.flower.item, brawl.art.unplaced)
    if (x->flw_state == 2 && x->flw_frame < 1.0F) return false;
    const BrawlChar *c = brawl_char(w, e);
    f32 sc = x->flw_scale > 0.0F ? x->flw_scale : 1.0F;
    Mat43 b;
    memset(&b, 0, sizeof b);
    b.m[0][0] = b.m[1][1] = b.m[2][2] = 1.0F;
    if (x->flw_state == 2 && c->nanchor > 1) {
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, e, m);
        if ((u32)c->anchor[1].bone < nb) {
            const Mat43 *bm = &m[c->anchor[1].bone];
            f32 sx, cx, sy, cy, sz, cz;
            brawl_sincos_rad(c->anchor[1].rot.x, &sx, &cx);
            brawl_sincos_rad(c->anchor[1].rot.y, &sy, &cy);
            brawl_sincos_rad(c->anchor[1].rot.z, &sz, &cz);
            // M = Rz Ry Rx (column vectors); the item's axis i in the bone's frame is M's column i
            f32 M[3][3] = { { cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx },
                            { sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx },
                            { -sy, cy * sx, cy * cx } };
            Vec3 ax[3];
            for (int j = 0; j < 3; j++) {
                Vec3 v = v3(bm->m[j][0], bm->m[j][1], bm->m[j][2]);
                f32 l = sm_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
                ax[j] = l > 0.0F ? v3(v.x / l, v.y / l, v.z / l) : v;
            }
            for (int i = 0; i < 3; i++) {   // (the item's axis i in the world: the bone's axes weighted by M's column i)
                Vec3 r = v3(M[0][i] * ax[0].x + M[1][i] * ax[1].x + M[2][i] * ax[2].x, M[0][i] * ax[0].y + M[1][i] * ax[1].y + M[2][i] * ax[2].y,
                            M[0][i] * ax[0].z + M[1][i] * ax[1].z + M[2][i] * ax[2].z);
                b.m[i][0] = r.x, b.m[i][1] = r.y, b.m[i][2] = r.z;
            }
        }
    }
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) b.m[i][k] *= sc;
    b.m[3][0] = x->flw_pos.x, b.m[3][1] = x->flw_pos.y, b.m[3][2] = x->flw_pos.z;
    *place = b;
    *frame = x->flw_frame;
    return true;
}

void brawl_damage_apply(World *w, Entity *e, const BrawlDamage *d)
{
    BrawlExt *x = brawl_ext(e);
    if (brawl_egg_hit(w, e, d)) return;   // (Yoshi_Egg's checkDamage)
    e->fighter.percent += d->damage;
    if (d->flags & BRAWL_DMG_FLOWER) flower_hit(w, e, d->damage);
    // ref: ftDamageTransactorImpl::onCompositionDamageSpeed (0x8085C800, called by setupDamageStatusNormal for an airborne victim hit at an angle other than 365):
    // a victim whose damage energy still has a launch speed of at least IC 3295, and a new hit whose knockback is at most IC 3296 of the knockback that speed stands for
// (speed / IC 2010), take the two vectors together: the new launch times the new knockback plus the energy's own times its knockback, the energy's direction turned
// to the sum and its size kept. In a damage status, a new hit of no higher level than the last one is only that (the percent and the hitlag): the status, its frame
// and its reaction go on (the probe: Sonic's forward tilt's second hit, up air's second, claim brawl.damage.composition). Bowser's air Whirling Fortress hits on a
// victim in Damage_Fly are the same (claim brawl.damage.weaker-hit).
    if (!d->throw_ && e->situation == SM_AIR && !(d->flags & BRAWL_DMG_365)) {
        BrawlEnergy *en = &x->en[BRAWL_KE_DAMAGE];
        f32 f31 = sm_sqrtf(en->speed[0] * en->speed[0] + en->speed[1] * en->speed[1]);
        f32 cv = icf(w, e, 2010);
        if (f31 >= icf(w, e, 3295) && d->knockback / (f31 / cv) <= icf(w, e, 3296)) {
            f32 e2 = d->launch.x * d->knockback, e3 = d->launch.y * d->knockback, e4 = en->speed[0] * (f31 / cv), e5 = en->speed[1] * (f31 / cv);
            f32 sx = e2 + e4, sy = e3 + e5, sl2 = sx * sx + sy * sy;
            if (sl2 > 1e-05F) {
                f32 il = brawl_rsqrtf(sl2);
                en->speed[0] = sx * il * f31;
                en->speed[1] = sy * il * f31;
                if (is_damage(x->status) && d->level <= x->dmg.level) {
                    if (!(d->flags & BRAWL_DMG_NO_HITLAG)) e->fighter.hitlag = (d->flags & BRAWL_DMG_ELEC) ? 0 : d->hitlag;
                    return;
                }
            }
        }
    }
    x->dmg = *d;
    const s32 lr0 = e->posture.facing;
    e->posture.facing = d->lr < 0.0F ? -1 : 1;
    s32 st = brawl_special_react(w, e, &x->dmg);   // (the fighter's own damage transactor: Diddy's Rocketbarrel statuses)
    bool own = st >= 0;
    if (!own) st = brawl_damage_status(w, e, &x->dmg);
    if (!own && st == 0x54) e->posture.facing = lr0;   // (Down_Damage: setLr(f30) with his own lr; claim brawl.down.damage)
    brawl_change_status(w, e, st);
    if (own) brawl_art_collide_fresh(w, e);   // (an article the fighter's own reaction made: up on this tick, with its hitbox)
    // a trip's Slip_Down plays its subaction's frame 0 on the hit (its Body Collision 2: the probe's Fox is intangible
    // through the hitlag that follows; claim brawl.trip)
    if ((st == 0x8A || st == 0x89) && x->status == st) brawl_psa_run_fresh(w, e);
    // ... and the camera quake of Slip_Down comes with the hit (setupDamageStatusNormal's reqQuake, 20 frames: the probe's banana trips, cmReqQuake on the hit's
    // tick); the subaction's own Screenshake is not the one the game shows (brawl_psa.c). claim brawl.fx.slip-quake
    if (st == 0x8A && x->status == st) brawl_gfx_quake(w, e, 4);
    // an electric hit: no stop-module hitlag; the damage status plays DamageElec for those frames instead
    // (brawl_damage_init / exec)
    // (a hit with no hitlag - the special flags' bit 29, PK Fire's pillar - leaves the hitlag the victim is in)
    if (!(d->flags & BRAWL_DMG_NO_HITLAG)) e->fighter.hitlag = (d->flags & BRAWL_DMG_ELEC) ? 0 : d->hitlag;
}

// ref: ftUtil::setDamageFlyRollAngle (0x8089DE24), from Damage_Fly_Roll's initNormalDamage, execNormalDamage and execStop (its
// exitStatus sets XRotN back with setXAngle(0)): XRotN (node 302) turned about x to the direction of the fighter's summed speed,
// lr x atan2(speed x, speed y) in degrees, while the speed is over 1e-5 (the model rolls along its flight). Claim brawl.damage.fly-roll-angle.
static void fly_roll_angle(Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    f32 sx = 0.0F, sy = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++) {
        if (!((x->en_on >> i) & 1)) continue;
        sx += x->en[i].speed[0];
        sy += x->en[i].speed[1];
    }
    f32 l2 = sx * sx + sy * sy;
    f32 len = sm_absf(l2) <= 1.1754944e-38F ? 0.0F : sm_sqrtf(l2);
    if (!(len > 1e-5F)) return;
    brawl_xangle_set(e, (f32)e->posture.facing * brawl_atan2_fidx(sx, sy) * (360.0F / 256.0F));
}

// --- the damage statuses -------------------------------------------------------------------------------

// Damage_Fly_Roll (0x46) is Damage_Fly with its own motion and a turn of the model (ftStatusUniqProcessDamageFlyRoll derives
// from ftStatusUniqProcessDamageFly: initNormalDamage 0x808782BC changes the motion to 168 and runs DamageFly's
// initNormalDamageCommon, execNormalDamage 0x80878360 DamageFly's execNormalDamageCommon; execStop, execFixPos, checkAttack
// and exitStatus are DamageFly's / Damage's)
// (Damage_Fly_Reflect_Lr / _U, 0x47 / 0x48, the wall and ceiling bounces: ftStatusUniqProcessDamageFlyReflect, a DamageFly)
static bool is_reflect(s32 s) { return s == 0x47 || s == 0x48; }
static bool is_fly(s32 s) { return s == BST_DAMAGE_FLY || s == BST_DAMAGE_FLY_ROLL || is_reflect(s); }
static bool is_damage(s32 s) { return s == BST_DAMAGE || s == BST_DAMAGE_AIR || is_fly(s); }
// Down_Damage (0x54, ftStatusUniqProcessDownDamage): its own init and exec, the rest Damage's (its vtable 0x80B0E278: exitStatus, execStop,
// leaveStop are ftStatusUniqProcessDamage's)
static bool is_down_damage(s32 s) { return s == 0x54; }

// ref: ftStatusUniqProcessDamage::initNormalDamageCommon (0x8087573C): the hitstun (LA-Basic 56, the
// log's frames truncated; RA-Bit 17 marks it spent; not for a bounce off a wall or ceiling), LA-Basic 2, RA-Basic 6 / 7 timers
static void init_common(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    // the meteor cancel's delay (LA-Basic 57 Meteor_Counter_Frame: the attribute IC 3022, meteor_cancel_delay, truncated; counted down
    // out of hitlag, brawl_game.c); rule.meteor_cancel.start replaces it
    if (ra_bit(x, 18)) x->la_int[BRAWL_LA_METEOR_COUNTER_FRAME] = brawl_rule_i(w, SM_P_RULE_METEOR_START, (s32)brawl_ic_basic_f(w, e, 3022));
    if (is_reflect(x->status)) {
    } else if (x->dmg.hitstun > 0.0F) {
        ra_off(x, 17);
        x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = (s32)x->dmg.hitstun;
    } else {
        ra_on(x, 17);
        x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = 0;
    }
    x->la_int[2] = brawl_ic_basic_i(w, e, 23050);
    x->rule_cliff_catches = 0;   // (rule.ledge.regrab_limit's count restarts on a hit; always 0 without the rule)
    // the frames before an aerial / an air dodge may cancel the reaction (IC 23088 / 23089); rule.hitstun.cancel_aerial / _airdodge
    // replace them (a frame past the hitstun: only its end, Project M's 65537)
    x->ra_int[6] = brawl_rule_i(w, SM_P_RULE_HITSTUN_CANCEL_AERIAL, brawl_ic_basic_i(w, e, 23088));
    x->ra_int[7] = brawl_rule_i(w, SM_P_RULE_HITSTUN_CANCEL_AIRDODGE, brawl_ic_basic_i(w, e, 23089));
}

// The reaction motion: Hi / N / Lw by the height of the hurtbox hit, 1..3 by the level (Damage,
// Damage_Air; ref: ftStatusUniqProcessDamage::initNormalDamage 0x808759E4), or DamageFlyHi/N/Lw
// (ref: ftStatusUniqProcessDamageFly::initNormalDamage 0x80877528; DamageFlyTop for a launch angle
// inside IC 2015..2016)
static s32 damage_motion(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    s32 height = 1;
    if (x->dmg.hurtbox >= 0 && (u32)x->dmg.hurtbox < c->nhurt) height = c->hurt[x->dmg.hurtbox].height;
    if (status == BST_DAMAGE_FLY_ROLL) return 168;   // ftStatusUniqProcessDamageFlyRoll::initNormalDamage: Damage_Fly_Roll
    if (status == BST_DAMAGE_FLY) {
        if (x->dmg.angle > brawl_ic_basic_f(w, e, 2015) && x->dmg.angle < brawl_ic_basic_f(w, e, 2016)) return 167;
        static const s32 kFly[3] = { 166, 165, 164 };
        s32 hf = height < 3 ? height : 1;
        // the motion playing already: another height, drawn (randi(2) as the status's, DamageFly's own call; the probe's
        // second Super Jump Punch hit on a flying Fox: 165 again draws 0 and plays 164; claim brawl.damage.motion-repeat)
        if (kFly[hf] == x->motion) {
            s32 r = (s32)rng_gameplay(w, entity_index(w, e), "damage_motion_fly", 2);
            hf = r + hf + 1;
            if (hf >= 3) hf -= 3;
        }
        return kFly[hf];
    }
    s32 lv = x->dmg.level > 2 ? 2 : x->dmg.level;
    static const s32 kBase[3] = { 158, 155, 152 };   // DamageLw1, DamageN1, DamageHi1
    s32 h = height < 3 ? height : 1;
    s32 m = status == BST_DAMAGE_AIR ? 161 + lv : kBase[h] + lv;   // (the air's table: DamageAir1..3 at every height)
    // the motion playing already: another height, drawn (randi(2)); the probe's tick 338 of sp_metaknight_drill_hit:
    // DamageN3 again draws 1 and plays DamageLw3 (claim brawl.damage.motion-repeat)
    if (m == x->motion) {
        s32 r = (s32)rng_gameplay(w, entity_index(w, e), "damage_motion", 2);
        h = r + h + 1;
        if (h >= 3) h -= 3;
        m = status == BST_DAMAGE_AIR ? 161 + lv : kBase[h] + lv;
    }
    return m;
}

static f32 dw_f(const World *w, s32 k)
{
    u32 v = brawl_deadup_word(w, k);
    f32 f;
    memcpy(&f, &v, sizeof f);
    return f;
}
static s32 dw_i(const World *w, s32 k) { return (s32)brawl_deadup_word(w, k); }
enum { DW_STAR = 0, DW_FALL = 6 };   // the two blocks in brawl_deadup_word

// ref: ftStatusUniqProcessDead::initStatus (0x8087BE28), Dead_Mode 1 and 2 (claim brawl.ko.top-modes). The fighter plays Damage_Fall (a frozen
// one stays in its ice block: RA-Bit 17, ftUtil::setIceEffect; the block's spin is the pose's, not simulated). The star (1): RA-Basic 1
// counts from IC 43026's first word, its voice plays, and RA-Float 5 / 6 are the steps that take it to the camera range's top times the
// block's share (0.6) and the block's depth (-350) over its frames (130); the offscreen cursor's LA-Bit 27 / LA-Basic 32 are set. The
// screen KO (2): RA-Basic 1 from IC 43027's first word, RA-Bit 18 (execFixCamera puts the fighter at the inverse camera times RA-Float 8..10,
// its place in the camera's space: the renderer's), RA-Float 4..6 the step from the block's start to its end over the first phase.
static void dead_up_init(World *w, Entity *e, s32 mode)
{
    BrawlExt *x = brawl_ext(e);
    const Stage *st = world_stage(w);
    x->ra_int[0] = 0;
    if (mode == BRAWL_DEAD_MODE_STAR) {
        x->ra_int[1] = dw_i(w, DW_STAR + 0);
        brawl_sound_ko_star(w, e);
    } else {
        x->ra_int[1] = dw_i(w, DW_FALL + 0);
        ra_on(x, 18);
    }
    if (x->prev_status == BST_ICE) {
        ra_on(x, 17);
        brawl_ice_block_gfx(w, e);
    } else {
        brawl_change_motion(w, e, 0x29, 0.0F, 1.0F);   // Damage_Fall
    }
    if (mode == BRAWL_DEAD_MODE_STAR) {
        x->la_bit[0] |= 1u << 27;   // LA-Bit 27 Cursor
        x->la_int[32] = 0;          // LA-Basic 32 Cursor_Frame
        f32 frames = (f32)dw_i(w, DW_STAR + 1);
        x->ra_float[5] = ((st ? st->camera.top : 0.0F) * dw_f(w, DW_STAR + 4) - e->posture.pos.y) / frames;
        x->ra_float[6] = dw_f(w, DW_STAR + 3) / frames;
    } else {
        f32 inv = 1.0F / (f32)dw_i(w, DW_FALL + 1);
        for (int i = 0; i < 3; i++) {
            x->ra_float[4 + i] = (dw_f(w, DW_FALL + 8 + i) - dw_f(w, DW_FALL + 5 + i)) * inv;
            x->ra_float[8 + i] = dw_f(w, DW_FALL + 5 + i);
        }
    }
}

// ref: soKineticUtility::brakeSpeedSub (0x80794100) for a limit of 0 or more and a positive brake: the speed's change by `accel`, held to
// the limit either way (past it, the brake pulls it back no further than the limit)
static f32 brake_speed(f32 speed, f32 accel, f32 limit, f32 brake)
{
    f32 d = accel;
    if (speed + accel > limit) {
        d = limit == 0.0F ? -brake : (accel > -brake ? -brake : accel);
        if (speed + d < limit) d = limit - speed;
    } else if (speed + accel < -limit) {
        d = limit == 0.0F ? brake : (accel < brake ? brake : accel);
        if (speed + d > -limit) d = -limit - speed;
    }
    return d;
}

// ref: ftStatusUniqProcessDead::execStatus (0x8087CDB4), Dead_Mode 1 and 2: 2 when Dead is over (RA-Bit 16: Standby next), else 0.
static s32 dead_up_exec(World *w, Entity *e, s32 mode)
{
    BrawlExt *x = brawl_ext(e);
    if (mode == BRAWL_DEAD_MODE_STAR) {
        if (x->ra_int[0] != 0) return 0;
        if (++x->ra_int[1] > dw_i(w, DW_STAR + 1)) {
            // the twinkle: effect 106 at the fighter (IC 3049's size) and sound 88
            x->ra_int[0] = 1;
            brawl_gfx_world(w, e, 106, e->posture.pos, v3(0.0F, 0.0F, 0.0F), brawl_ic_basic_f(w, e, 3049));
            brawl_sound_play(w, e, 88);
            return 2;
        }
        e->posture.pos.y += x->ra_float[5];
        e->posture.pos.z += x->ra_float[6];
        return 0;
    }
    s32 c = ++x->ra_int[1];
    switch (x->ra_int[0]) {
    case 0:   // the flight at the camera
        if (c > dw_i(w, DW_FALL + 1)) {
            x->ra_int[1] = 0;
            x->ra_int[0] = 1;
            brawl_gfx_quake(w, e, 5);   // Camera.reqQuake(2)
            brawl_sound_ko_screen(w, e);
        } else {
            for (int i = 0; i < 3; i++) x->ra_float[8 + i] += x->ra_float[4 + i];
        }
        return 0;
    case 1:   // on the camera
        if (c > dw_i(w, DW_FALL + 2)) {
            x->ra_int[0] = 2;
            x->ra_int[1] = 0;
            x->ra_float[4] = 0.0F;
            x->ra_float[5] = dw_f(w, DW_FALL + 11);
            x->ra_float[6] = dw_f(w, DW_FALL + 14);
        }
        return 0;
    case 2:   // the slide down it
        if (c > dw_i(w, DW_FALL + 3)) {
            x->ra_int[0] = 3;
            x->ra_int[1] = 0;
            brawl_sound_play(w, e, BSND_KO);
            brawl_gfx_quake(w, e, 5);
            return 2;
        }
        x->ra_float[5] += brake_speed(x->ra_float[5], -dw_f(w, DW_FALL + 12), dw_f(w, DW_FALL + 13), brawl_ic_basic_f(w, e, 3025));
        for (int i = 0; i < 3; i++) x->ra_float[8 + i] += x->ra_float[4 + i];
        return 0;
    default:
        return 0;
    }
}

bool brawl_dead_up_fall_view(const Entity *e, Vec3 *cam_pos)
{
    if (!e || e->game != SM_GAME_BRAWL || e->kind != SM_KIND_FIGHTER) return false;
    const BrawlExt *x = brawl_cext(e);
    if (x->status != BST_DEAD || x->la_int[BRAWL_LA_DEAD_MODE] != BRAWL_DEAD_MODE_FALL || !((x->ra_bit[0] >> 18) & 1)) return false;
    if (cam_pos) *cam_pos = v3(x->ra_float[8], x->ra_float[9], x->ra_float[10]);
    return true;
}

// ref: ftStatusUniqProcessDead::exitStatus (0x8087DAB4): Standby's wait by the KO's mode: IC 23098, IC 43026's third word (the star),
// IC 43027's fifth (the screen KO)
s32 brawl_dead_rebirth_wait(World *w, Entity *e)
{
    s32 mode = brawl_cext(e)->la_int[BRAWL_LA_DEAD_MODE];
    return mode == BRAWL_DEAD_MODE_STAR ? dw_i(w, DW_STAR + 2) : mode == BRAWL_DEAD_MODE_FALL ? dw_i(w, DW_FALL + 4) : brawl_ic_basic_i(w, e, 23098);
}

// ref: ftStatusUniqProcessDead::initStatus (0x8087BE28), the side KO: the fighter is put just past
// the blast line it crossed (0.01 beyond, its y kept inside the zone), with no motion; its damage
// push and jumps are gone. Standby: the fighter waits out of play (its action script hides it).
static void dead_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->la_bit[0] &= ~(1u << 9);   // (Fighter::dead: setFlower(0))
    x->la_float[6] = 0.0F;
    x->clat1 = 0.0F;
    x->flw_state = 0;   // (the KO takes the item away with no drop)
    const Stage *st = world_stage(w);
    f32 burst_z = 0.0F, burst_scale = 1.0F;   // the KO burst's turn about z in degrees and scale (below)
    f32 burst_y = e->posture.pos.y;           // ... and its place: on the line the fighter crossed (the fighter itself is only moved for the side exits and two fighters' bottom ones)
    s32 mode = BRAWL_DEAD_MODE_NORMAL;        // LA-Basic 41 Dead_Mode
    if (st) {
        Vec3 *p = &e->posture.pos;
        StageRect b = st->blast;
        // ref: soGroundUtil::checkDeadArea 0x8073B8DC (af1 0, af2 IC 3300): the exit's side, a band IC 3300 of the width at either end of the top
        // counting as the left / right side: 0 top, 1 bottom, 2 left, 3 right. getDeadEffectRotZ 0x807A4C08 then turns the burst about z by pi times
        // 1 (top), 0 / 0.2 / 1.8 (bottom: normal / near the right / left corner), 1.5 / 1.7 / 1.3 (left: normal / near the bottom / top corner),
        // 0.5 / 0.3 / 0.7 (right); a corner (IC 3300 of the edge) also scales the burst by IC 3301. claim brawl.fx.dead-burst
        f32 m3300 = icf(w, e, 3300), width = b.right - b.left;
        s32 area = p->x < b.left ? 2 : p->x > b.right ? 3 : p->y > b.top ? (p->x < b.left + m3300 * width ? 2 : p->x > b.right - m3300 * width ? 3 : 0) : 1;
        f32 cx = p->x < b.left ? b.left : p->x > b.right ? b.right : p->x, cy = p->y < b.bottom ? b.bottom : p->y > b.top ? b.top : p->y;
        f32 rate = area >= 2 ? (cy - b.bottom) / (b.top - b.bottom) : (b.right - cx) / width;
        f32 turn = 1.0F;
        bool corner = false;
        if (area == 1) {
            corner = rate < m3300 || rate > 1.0F - m3300;
            turn = rate < m3300 ? 0.2F : rate > 1.0F - m3300 ? 1.8F : 0.0F;
        } else if (area == 2) {
            corner = rate > 1.0F - m3300 || rate < m3300;
            turn = rate > 1.0F - m3300 ? 1.3F : rate < m3300 ? 1.7F : 1.5F;
        } else if (area == 3) {
            corner = rate > 1.0F - m3300 || rate < m3300;
            turn = rate > 1.0F - m3300 ? 0.7F : rate < m3300 ? 0.3F : 0.5F;
        }
        burst_z = turn * 180.0F;
        if (area == 1) burst_y = b.bottom - 0.01F;   // (the bottom line: ftStatusUniqProcessDead::initStatus puts the position at the camera's bottom - 0.01)
        if (corner) burst_scale = icf(w, e, 3301);
        if (area == 0) {
            // the top: the fighter is held inside the zone's sides and put 0.01 past its top line; the match camera's modes (2, 3, 12: the
            // VS camera's, as every probed top KO's draw shows) then pick the screen KO when randi(100) + 1 is at most IC 23099 (16), else the
            // star KO (claim brawl.ko.top-modes)
            if (p->x > b.right) p->x = b.right;
            if (p->x < b.left) p->x = b.left;
            p->y = b.top + 0.01F;
            s32 r = (s32)rng_gameplay(w, entity_index(w, e), "dead_up", 100) + 1;
            mode = brawl_ici(w, 23099) >= r ? BRAWL_DEAD_MODE_FALL : BRAWL_DEAD_MODE_STAR;
        }
        if (p->x < b.left || p->x > b.right) {
            if (p->y < b.bottom) p->y = b.bottom;
            if (p->y > b.top) p->y = b.top;
            p->x = p->x < b.left ? b.left - 0.01F : b.right + 0.01F;
        } else if (p->y < b.bottom) {
            // a bottom KO is put on the zone's bottom edge too: every Dead of the probe's bottom KOs is at y -115.01 (Falcon's and Ganondorf's
            // kicks, Fox launched down in the hits_* traces, Marth's and Bowser's ledge falls, Link's Z-air KO'd 9 under the line because his
            // node 301 is what crossed it: tether_link_zair_ledge_348; claim brawl.captain.dead-bottom)
            p->y = b.bottom - 0.01F;   // (0.01 past the line, as the side exits: the KO still counts as one past it)
        }
    }
    x->en[BRAWL_KE_DAMAGE].speed[0] = x->en[BRAWL_KE_DAMAGE].speed[1] = 0.0F;
    x->la_int[1] = 0;
    x->la_int[BRAWL_LA_DEAD_MODE] = mode;
    x->ra_int[4] = 0;
    if (mode != BRAWL_DEAD_MODE_NORMAL) {
        dead_up_init(w, e, mode);
        return;
    }
    brawl_change_motion(w, e, -1, 0.0F, 1.0F);
    // ref: ftStatusUniqProcessDead::initStatus (0x8087BE28): req(ef_common 23 Dead) at the fighter's place on the blast line, scale 1, turned
    // about z by the exit's side and corner (above; claim brawl.fx.dead-burst)
    brawl_gfx_world(w, e, 23, (Vec3){ e->posture.pos.x, burst_y, e->posture.pos.z }, (Vec3){ 0.0F, 0.0F, burst_z }, burst_scale);
    // (and the camera quake just before it: the probe's cmReqQuake on the Dead tick of sp_ganon_kick_wall / hit_fsmash; claim brawl.fx.dead-quake)
    brawl_gfx_quake(w, e, 5);   // (Camera.reqQuake(2) -> kind 5: lifted ftStatusUniqProcessDead::initStatus)
    brawl_sound_ko(w, e);
}

// ref: Fighter::checkDead (0x8083AE54), from processFixCamera at the end of the frame: a fighter in
// play whose position leaves the stage's blast zone is KO'd. Past the top only when LA-Bit 41 No_Dead_Up is off (a
// carrying throw sets it: Throw_Kirby, the fighter it throws up) and, in the air, when it rises faster than IC 3302
// or is in a damage hitlag or has RA-Bit 4 (claim brawl.ko.top; Dead's star and screen KO modes: dead_up_init, claim brawl.ko.top-modes)
static bool top_dead(World *w, const Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    if ((x->la_bit[1] >> (41 - 32)) & 1) return false;
    if (e->situation == SM_GROUND || e->situation == SM_LEDGE) return true;
    f32 vy = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) vy += x->en[i].speed[1];
    return vy > brawl_ic_basic_f(w, (Entity *)e, 3302) || ((x->ra_bit[0] >> 4) & 1) || e->fighter.hitlag > 0;
}

void brawl_check_dead(World *w, Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    const Stage *st = world_stage(w);
    if (!st || x->sit_special == 5 || w->rules.lap) return;   // (the victory lap: nobody is KO'd, sm_world.h MatchRules.lap)
    if ((x->la_bit[0] >> 1) & 1) return;   // LA-Bit 1 Flag_No_Dead (the revival platform's descent)
    Vec3 p = e->posture.pos;
    brawl_dead_check_pos(w, e, &p);   // (a held victim: its HipN)
    // a fighter held by a model constraint is checked at its node 301 instead (Fighter::checkDead: Link.isModelConstraint): Link's and Toon
    // Link's Z-air (AirCatch 0x7F) while the Clawshot is out (the probe: Link falls 5 frames past the bottom line in it, tether_link_zair_ledge_348;
    // Samus's beam does not hold her, tether_samus_zair_ledge_362; claim brawl.link.zair-dead)
    s32 kind = brawl_char(w, e)->base.kind;
    if ((kind == 0x02 || kind == 0x29) && x->status == 0x7F && brawl_owner_article(w, e, kind == 0x02 ? 3 : 4)) {
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, e, m);
        s32 bn = brawl_char(w, e)->bone_ref[1];
        if (bn >= 0 && (u32)bn < nb) p = mat43_apply(&m[bn], v3(0.0F, 0.0F, 0.0F));
    }
    StageRect b = st->blast;
    if (p.x < b.left || p.x > b.right || p.y < b.bottom || (p.y > b.top && top_dead(w, e))) brawl_change_status(w, e, BST_DEAD);
}

// GameModule.ko: a KO off the top is the game's own (GameModule.ko_top_own), counted once its check put the fighter
// into Dead; the side and bottom ones are counted by the position, as before
bool brawl_ko(const World *w, const Entity *e)
{
    const Stage *st = world_stage(w);
    return st && brawl_cext(e)->status == BST_DEAD && e->posture.pos.y > st->blast.top;
}

// FuraFura (0x5A, the dizzy after a shield break) runs the Damage uniq process (the status table maps it to
// ftStatusUniqProcessDamage). ref: ftStatusUniqProcessDamage::initStatus (0x80875B64) case 0x5A:
// Controller.startClatter(IC 3200 + IC 23174 - damage, IC 3202 a frame, IC 3203 an input): the action's "Change
// Action 91" fires on requirement 0x2E (the clatter has run out). IC 23174 (ftOwner::getShieldBreakFrameAdd) is 0.
// Claim brawl.guard.furafura.
static void furafura_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->pad.flick[0] = x->pad.flick[1] = 254;
    x->pad.flick_dir[0] = x->pad.flick_dir[1] = 0;
    x->ra_int[4] = x->ra_int[1] = x->ra_int[2] = 0;
    ra_off(x, 17);
    f32 t = brawl_ic_basic_f(w, e, 3200) - e->fighter.percent;
    x->clat = t;
    x->clat_dec = brawl_ic_basic_f(w, e, 3202);
    x->clat_in = brawl_ic_basic_f(w, e, 3203);
    x->clat_x = x->clat_y = 0;
    // (the game also asks reqCommon(29) here, the dizzy's red pulse, kFlash29 in brawl_vfx.c; not emitted: the game's frames show the pulse's first peak
    // ~25 ticks after the request, which the decoded script does not explain. claim brawl.fx.furafura-flash)
}

// ref: ftStatusUniqProcessDamage::initStatus (0x80875B64) case 0x5D: the sleep's clatter starts at IC 3316 x the percent + (the knockback
// x IC 3315 + (IC 3312 + IC 3314 x IC 3506 + IC 3313 x (3 - IC 23176))), times IC 3319 for an element-10 hit, shrinking IC 3317 a
// frame and IC 3318 an input; the action's "Change Action 94" fires on requirement 0x2E (the clatter has run out). Claim brawl.purin.sing-sleep.
static void song_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->pad.flick[0] = x->pad.flick[1] = 254;
    x->pad.flick_dir[0] = x->pad.flick_dir[1] = 0;
    x->ra_int[4] = x->ra_int[1] = x->ra_int[2] = 0;
    ra_off(x, 17);
    f32 t = icf(w, e, 3316) * e->fighter.percent +
            (x->dmg.knockback * icf(w, e, 3315) +
             (icf(w, e, 3312) + icf(w, e, 3314) * icf(w, e, 3506) + icf(w, e, 3313) * (f32)(3 - brawl_ic_basic_i(w, e, 23176))));
    x->clat = t;
    x->clat_dec = icf(w, e, 3317);
    x->clat_in = icf(w, e, 3318);
    x->clat_x = x->clat_y = 0;
}

// ref: Fighter::processDamageFlySe (0x80849390), from the end of Fighter::processFixPosition: in Damage, Damage_Air, Damage_Fly and Damage_Fly_Roll
// the distance moved this frame is added up, and once it reaches IC 3305 / 3306 / 3307 (level 1 / 2 / 3) the status sound 68 / 69 / 70 plays, once.
// The level (RA-Basic 5) isn't found in the lifted code; only 2 and 3 were seen (probe: 69 up to a victim percent of 115.1 after the hit, 70 from
// 115.8, whatever the move; divergence brawl.sound.damage-fly-level)
#define FLY_SE_HIGH_PERCENT 115.5F
void brawl_damage_fly_se(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!x->fly_se_lv || e->kind != SM_KIND_FIGHTER) return;
    s32 s = x->status;
    if (s != BST_DAMAGE && s != BST_DAMAGE_AIR && s != BST_DAMAGE_FLY && s != 0x46) return;
    f32 dx = e->posture.pos.x - e->posture.pos_prev.x, dy = e->posture.pos.y - e->posture.pos_prev.y, dz = e->posture.pos.z - e->posture.pos_prev.z;
    f32 d2 = dx * dx + dy * dy + dz * dz;
    x->fly_se_dist += d2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(d2);
    s32 lv = x->fly_se_lv;
    if (x->fly_se_dist < brawl_ic_basic_f(w, e, lv == 2 ? 3306 : lv == 3 ? 3307 : 3305)) return;
    brawl_sound_status(w, e, 67 + (u32)lv);
    x->fly_se_lv = 0;
}

// ref: ftStatusUniqProcessDamageFly::initNormalDamageCommon (0x808773A0): the damage common part, then the tumble's smoke
// trail by the launch's speed (RA-Basic 0: -1 none)
static void fly_common(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    init_common(w, e);
    const BrawlEnergy *kd = &x->en[BRAWL_KE_DAMAGE];
    if (sm_sqrtf(kd->speed[0] * kd->speed[0] + kd->speed[1] * kd->speed[1]) < icf(w, e, 3281)) {
        x->ra_int[0] = -1;
    } else {
        brawl_gfx_continual(w, e, 12, 11, 5.0F);
        x->ra_int[0] = 1;
    }
}

// ref: ftStatusUniqProcessDamageFlyReflect::initStatus (0x80878498): the bounce off a wall (0x47) or the ceiling (0x48), the damage
// energy already turned back by the wall's normal (kinetic types 34 / 35). Off a wall the fighter facing away from it plays
// WallDamage (208) placed against it (ftUtil::adjustWall(0, ...)), or, flying faster than 3 along x, DamageFall (41) once in a
// randf draw under 0.3, turned away from it; facing it, DamageFlyN (165). Off the ceiling, StopCeil (209) under it, turned the
// way the launch goes. RA-Float 8 (IC 3286) holds off another wall bounce, RA-Basic 1 is the side bounced off (1 a right wall,
// 2 a left one, 3 the ceiling), IC 23092 frames of intangibility. Claim brawl.wall.bounce.
static void reflect_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    fly_common(w, e);
    const BrawlEnergy *kd = &x->en[BRAWL_KE_DAMAGE];
    if (status == 0x47) {
        f32 dir = brawl_ground_touch(w, e, 4) ? -1.0F : brawl_ground_touch(w, e, 2) ? 1.0F : 0.0F;
        if (dir * (f32)e->posture.facing > 0.0F) {
            s32 m = 208;
            if (sm_absf(kd->speed[0]) > 3.0F && brawl_randf(w, e, "wall_damage") < 0.3F) m = 41;
            brawl_change_motion(w, e, m, 0.0F, 1.0F);
            if (m == 208) {
                brawl_adjust_wall(w, e, false, dir, dir, 1.0F);
            } else {
                e->posture.facing = dir > 0.0F ? 1 : -1;
                x->rot_lr_on = 0;
            }
        } else {
            brawl_change_motion(w, e, 165, 0.0F, 1.0F);   // (and setShapeFlag(Min_LR): not modelled)
        }
        x->ra_int[1] = dir == -1.0F ? 1 : 2;
        brawl_wall_touch_effect(w, e, 9, dir == -1.0F ? 4 : 2);
    } else {
        brawl_change_motion(w, e, 209, 0.0F, 1.0F);
        brawl_adjust_ceil(w, e, false, kd->speed[0] < 0.0F ? -1.0F : 1.0F);
        x->ra_int[1] = 3;
        x->la_int[61] = 0;   // LA-Basic 61 Fly_Reflect_Count
        brawl_wall_touch_effect(w, e, 9, 1);
    }
    x->ra_float[8] = icf(w, e, 3286);
    e->hit.body.intangible = brawl_ic_basic_i(w, e, 23092);   // (Hit.setXluFrameGlobal: intangible at once)
    e->hit.body.timed = 2;
    brawl_gfx_quake(w, e, 3);   // (Camera.reqQuake(0))
}

bool brawl_damage_init(World *w, Entity *e, s32 status)
{
    if (status == BST_DEAD) {
        dead_init(w, e);
        return true;
    }
    if (status == BST_FURAFURA) {
        furafura_init(w, e);
        return true;
    }
    if (status == BST_SONG) {
        song_init(w, e);
        brawl_gfx_common_flash(w, e, 30);   // (probe sp_purin_sing: reqCommon 30 from this initStatus; claim brawl.fx.sleep-hit)
        return true;
    }
    if (is_down_damage(status)) {
        // ref: ftStatusUniqProcessDownDamage::initStatus (0x80878D28): out of anything but Down, Down_Wait or Down_Damage (a knocked-out
        // fighter's) RA-Bits 25 (face up) and 27 and RA-Float 9 (the down time) start clear; initNormalDamageCommon; the kinetic type 30 on
        // the ground, 31 in the air with RA-Bit 28. Its script picks DownDamageU/D (3) by RA-Bits 25 and 27. Claim brawl.down.damage
        BrawlExt *x = brawl_ext(e);
        s32 ps = x->prev_status;
        if (ps != 0x4A && ps != 0x4D && ps != 0x54) {
            x->ra_bit[0] &= ~(1u << 25 | 1u << 27);
            x->ra_float[9] = 0.0F;
        }
        init_common(w, e);
        if (e->situation == SM_GROUND) {
            brawl_change_kinetic(w, e, 30);
        } else {
            brawl_change_kinetic(w, e, 31);
            ra_on(x, 28);
        }
        return true;
    }
    if (!is_damage(status)) return false;
    if (is_reflect(status)) {
        reflect_init(w, e, status);
        return true;
    }
    BrawlExt *x = brawl_ext(e);
    // The launch's crowd sound (Fighter::processDamageFlySe, brawl_damage_fly_se): armed by each damage status; which one is set by the victim's percent
    // (claim brawl.sound.damage-fly-status-se)
    // (set by the hit that starts a run of damage statuses: a later hit in it, as Wario's up smash's, keeps the first one's level: the probe)
    s32 ps = x->prev_status;
    if (!is_damage(ps)) x->fly_se_lv = e->fighter.percent >= FLY_SE_HIGH_PERCENT ? 3 : 2;
    x->fly_se_dist = 0.0F;   // (the distance counts from the last damage status)
    // ref: ftStatusUniqProcessDamage::initStatus (0x80875B64)
    x->ra_int[4] = x->ra_int[1] = x->ra_int[2] = 0;
    ra_off(x, 17);
    // a meteor arms the meteor cancel (RA-Bit 18; the log's +0x45 bit 3, brawl_hit.c): the counter below, the action script's jump /
    // up special terms (DamageFly's sub-routine on RA-Bit 18: LA-Basic 57 <= 0, the damage speed's y below 0, the button's earlier
    // press at least IC 23053 frames before this one) and the exit's stop (brawl_damage_exit)
    if (x->dmg.flags & BRAWL_DMG_METEOR) ra_on(x, 18);
    x->pad.flick[0] = x->pad.flick[1] = 254;
    x->pad.flick_dir[0] = x->pad.flick_dir[1] = 0;
    // An electric hit (claim brawl.hit.elec; the probe: Fox's reflector on Fox): for its hitlag frames the
    // status plays DamageElec (subaction 169) with no energy moving the fighter and no hitstun counting
    // (RA-Basic 8 holds the frames left here), then its reaction motion and energies start
    // (brawl_damage_exec). The stop module isn't used: the hitlag counter reads 0.
    // A hit with no hitlag still shakes for one frame (the probe: Falco's electric laser, hitlag 0: DamageElec on
    // the hit's frame, the reaction from the next; tests/brawl/sp_falco_laser).
    if (x->dmg.flags & BRAWL_DMG_ELEC) {
        x->ra_int[8] = x->dmg.hitlag > 0 ? x->dmg.hitlag : 1;
        brawl_change_motion(w, e, 169, 0.0F, 1.0F);
        x->en_on &= 1u << BRAWL_KE_WIND | 1u << BRAWL_KE_GROUND_MOVEMENT | 1u << BRAWL_KE_JOSTLE;
        x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = 0;
        return true;
    }
    brawl_change_motion(w, e, damage_motion(w, e, status), 0.0F, 1.0F);
    init_common(w, e);
    // ref: ftStatusUniqProcessDamageFly::initNormalDamageCommon (0x808774C0): reqContinual(ef_common 12 FlyrollSmoke, node 11, distance 5): the
    // tumble's smoke trail (claim brawl.fx.flyroll-smoke)
    // ... only when the launch is at least IC 3281 (Minimum Launch Speed for Smoke Trails GFX) fast, and removed (removeContinual) in the first frame the launch
    // is slower than that (execNormalDamageCommon: the stop the dust round measured at speed 3.94-3.95, claim brawl.fx.flyroll-smoke)
    if (is_fly(status)) {
        const BrawlEnergy *kd = &x->en[BRAWL_KE_DAMAGE];
        if (sm_sqrtf(kd->speed[0] * kd->speed[0] + kd->speed[1] * kd->speed[1]) < icf(w, e, 3281)) {
            x->ra_int[0] = -1;
        } else {
            brawl_gfx_continual(w, e, 12, 11, 5.0F);
            x->ra_int[0] = 1;
        }
    }
    if (status == BST_DAMAGE_FLY_ROLL) fly_roll_angle(e);
    return true;
}

// ref: ftStatusUniqProcessDamageFly::correctDamageVector (0x808778D8): DI, once, on the first frame
// after hitlag. A stick off the launch's line turns it by up to IC 3290 (18 degrees) times the
// stick's component across it; launches within 18 degrees of horizontal aren't turned.
static void correct_damage_vector(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    if (sx == 0.0F && sy == 0.0F) return;
    if (!((x->en_on >> BRAWL_KE_DAMAGE) & 1)) return;
    BrawlEnergy *en = &x->en[BRAWL_KE_DAMAGE];
    f32 vx = en->speed[0], vy = en->speed[1];
    f32 l2 = vx * vx + vy * vy;
    f32 len = l2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(l2);
    if (!(len >= 1e-5F)) return;
    f32 maxa = brawl_ic_basic_f(w, e, 3290);
    if (!(BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sm_absf(vy), sm_absf(vx))) > maxa)) return;
    f32 a = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(vy, vx));
    f32 cz = vx * sy - vy * sx;
    f32 m = sm_absf(vy * sx + (-vx) * sy);
    f32 dd = m / len;
    if (cz < 0.0F) dd = -dd;
    f32 ang = a + maxa * dd;
    f32 s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
    en->speed[0] = len * c;
    en->speed[1] = len * s;
}

// ref: ftStatusUniqProcessDamage::execStatus (0x80876470) -> execNormalDamageCommon (0x80876364;
// DamageFly's 0x808776E0)
static void sdi(World *w, Entity *e, f32 dist, bool need_flick);
bool brawl_damage_exec(World *w, Entity *e, s32 status)
{
    if (status == BST_DEAD) {   // ref: ftStatusUniqProcessDead::execStatus (0x8087CDB4): Standby next (at once after a side KO)
        BrawlExt *x = brawl_ext(e);
        s32 r = x->ra_int[4];
        if (r == 0) r = x->la_int[BRAWL_LA_DEAD_MODE] == BRAWL_DEAD_MODE_NORMAL ? 2 : dead_up_exec(w, e, x->la_int[BRAWL_LA_DEAD_MODE]);
        if (r == 2) ra_on(x, 16);
        x->ra_int[4] = r;
        return true;
    }
    if (status == BST_FURAFURA) {   // ref: ftStatusUniqProcessDamage::execNormalDamageCommon (0x80876364)
        BrawlExt *x = brawl_ext(e);
        if (!ra_bit(x, 17) && x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] <= 0) ra_on(x, 17);
        x->ra_int[4]++;
        if (x->ra_int[6] > 0) x->ra_int[6]--;
        if (x->ra_int[7] > 0) x->ra_int[7]--;
        return true;
    }
    if (is_down_damage(status)) {
        // ref: ftStatusUniqProcessDownDamage::execStatus (0x80878E94): execNormalDamageCommon, then the down time counts down (its script's
        // loop takes another frame off it as well)
        BrawlExt *x = brawl_ext(e);
        if (!ra_bit(x, 17) && x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] <= 0) ra_on(x, 17);
        x->ra_int[4]++;
        if (x->ra_int[6] > 0) x->ra_int[6]--;
        if (x->ra_int[7] > 0) x->ra_int[7]--;
        if (x->ra_float[9] > 0.0F) x->ra_float[9] -= 1.0F;
        return true;
    }
    if (!is_damage(status)) return false;
    BrawlExt *x = brawl_ext(e);
    bool shake_end = false;
    if (x->ra_int[8] > 0) {   // the electric shake (brawl_damage_init): its end starts the reaction's energies
        // ref: ftStatusUniqProcessDamage::execStatus (0x80876470), RA-Bit 19 (the shake): each frame of it a flick smash-DIs as in hitlag,
        // except in a Paralyzer's (LA-Bit 55, Paralyze_Stop); its last frame moves the fighter by the automatic SDI (IC 3175) as leaveStop
        // does, Paralyzer or not (the probe: Fox wiggling in the paralysis stays put, then is 3 units along his stick at its end;
        // sp_zss_dsmash_chain_sdi, claim brawl.zss.paralyze-sdi)
        if (--x->ra_int[8] > 0) {
            if (!((x->la_bit[1] >> (BRAWL_LA_BIT_PARALYZE_STOP - 32)) & 1u)) sdi(w, e, brawl_ic_basic_f(w, e, 3174), true);
            return true;   // and hitstun now, its motion at this frame's fix position
        }
        sdi(w, e, brawl_ic_basic_f(w, e, 3175), false);
        x->la_bit[1] &= ~(1u << (BRAWL_LA_BIT_PARALYZE_STOP - 32));
        x->ra_int[8] = -1;                     // (the probe: the launch has decayed once and the motion is at
        brawl_change_kinetic(w, e, x->kinetic);   // frame 0 on the frame it ends)
        init_common(w, e);
        shake_end = true;   // (the DI's first look at the launch is a frame later: the probe's "di" after Lucas's PK smashes and Pikachu's / Luigi's electric hits)
    }
    if (!ra_bit(x, 17) && x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] <= 0) ra_on(x, 17);
    x->ra_int[4]++;
    if (x->ra_int[6] > 0) x->ra_int[6]--;
    if (x->ra_int[7] > 0) x->ra_int[7]--;
    if (is_fly(status) && x->ra_int[0] != -1) {   // ref: ftStatusUniqProcessDamageFly::execNormalDamageCommon (0x808776E0)
        const BrawlEnergy *kd = &x->en[BRAWL_KE_DAMAGE];
        if (sm_sqrtf(kd->speed[0] * kd->speed[0] + kd->speed[1] * kd->speed[1]) < icf(w, e, 3281)) {
            brawl_gfx_continual_end(w, e, 12);
            x->ra_int[0] = -1;
        }
    }
    // rule.di.non_tumble (research/rules/knobs.md): Brawl's DI turns only a tumble launch; with the rule on, a non-tumble launch in the
    // air (Damage_Air) is turned the same way on its first frame (Project M's "Enable Trajectory DI Below Tumble", DamageAir's
    // execNormalDamage). No probe event: the trace's "di" rows stay Brawl's.
    if (status == BST_DAMAGE_AIR && x->ra_int[4] == 1 && !shake_end && e->situation == SM_AIR &&
        brawl_rule_i(w, SM_P_RULE_DI_NON_TUMBLE, 0) > 0)
        correct_damage_vector(w, e);
    if (is_fly(status) && !ra_bit(x, 23) && !shake_end) {
        ra_on(x, 23);
        if (e->situation == SM_AIR) {
            correct_damage_vector(w, e);
            // the probe's "di" event: the stick, and the launch after this frame's decay (brawl_damage_post)
            HitEvent *ev = hitlog_add(w, BRAWL_HEV_DI, -1, (s8)entity_index(w, e));
            if (ev) {
                memcpy(&ev->game[BRAWL_EV_BEFORE_X], &x->pad.stick[0], 4);
                memcpy(&ev->game[BRAWL_EV_BEFORE_Y], &x->pad.stick[1], 4);
                ev->game[BRAWL_EV_LEVEL] = 1;
            }
        }
    }
    if (status == BST_DAMAGE_FLY_ROLL) fly_roll_angle(e);
    if (is_reflect(status) && x->ra_float[8] > 0.0F) x->ra_float[8] -= 1.0F;   // (DamageFlyReflect::execStatus)
    return true;
}

// Smash DI: a flick of the stick on a hitlag frame moves the fighter IC 3174 (6) units times the
// hitbox's SDI multiplier along the stick. ref: ftStatusUniqProcessDamage::execStop (0x80876A58)
static void sdi(World *w, Entity *e, f32 dist, bool need_flick)
{
    BrawlExt *x = brawl_ext(e);
    if (!(x->dmg.flags & BRAWL_DMG_SDI)) return;
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    s32 fl = brawl_ic_basic_i(w, e, 23041);
    if (need_flick && !(x->pad.flick[0] < fl || x->pad.flick[1] < fl)) return;
    f32 m = brawl_ic_basic_f(w, e, 3173);
    if (!(sx * sx + sy * sy >= m * m)) return;
    f32 d = dist * x->dmg.sdi_mul;
    f32 ox = d * sx, oy = d * sy;
    // a victim hit on the ground (the damage log's grounded bit) can't SDI into the floor: the move's y goes when it points into the
    // floor's normal, and the rest turns by the floor's angle (ref: execStop, Vec2f::rot by atan2(-nx, ny)): on a slope SDI aside goes
    // along it, not into it (the log keeps the hit's floor normal; ours is the last floor the victim stood on, kept through the hitlag;
    // fuzzer: Damage_Air victims SDI'd 6 units into Pokemon Stadium's 46-degree slopes stood embedded for 2 ticks)
    if (x->dmg.flags & BRAWL_DMG_GROUNDED) {
        f32 nx = e->coll.floor_normal.x, ny = e->coll.floor_normal.y;
        if (nx * ox + ny * oy < 0.0F) oy = 0.0F;
        f32 a = brawl_atan2_fidx(-nx, ny);
        if (!(sm_absf(ox) < 1e-5F && sm_absf(oy) < 1e-5F) && !(sm_absf(BRAWL_FIDX_TO_RAD(a)) < 1e-5F)) {
            f32 sn, cs;
            brawl_sincos_fidx(a, &sn, &cs);
            f32 rx = ox * cs - oy * sn, ry = ox * sn + oy * cs;
            ox = rx, oy = ry;
        }
    }
    f32 fd0, fd;
    Vec2 fn;
    u32 ff;
    bool stand = e->situation == SM_GROUND && e->coll.floor_line >= 0 &&
                 env_floor_project(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fd0, &fn, &ff);
    Vec2 from = { e->posture.pos.x, e->posture.pos.y };
    e->posture.pos.x += ox;
    e->posture.pos.y += oy;
    // an airborne victim SDI'd down across a floor stops on it: the frame's map correction runs in the hitlag (as for the grounded one
    // below) and a floor crossed from above takes the feet (the fuzzer's floor_through rows: Damage_Air within 6 units of a floor
    // stood 6 below it for two ticks until the stop ended). Divergence brawl.damage.sdi-air-floor
    Vec2 at;
    s32 line;
    if (!stand && oy < 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &at, &line))
        e->posture.pos.x = at.x, e->posture.pos.y = at.y;
    // ... and one still standing (Damage, not launched) stays on its floor: the map correction of the same frame puts it back, so SDI
    // up only moves it along the floor (trace hits_sdi_ground_up: Fox in Damage flicking up holds y 0.65 through the hitlag; a launched
    // victim, Damage_Fly in the air, keeps the lift: hits_di_up's 6 units). Claim brawl.damage.sdi-ground
    // (its height over the floor as it was: the game's grounded place sits 0.01 over the line)
    if (stand && env_floor_project(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fd, &fn, &ff)) e->posture.pos.y += fd - fd0;
    if (need_flick) {
        x->pad.flick[0] = x->pad.flick[1] = 254;
        x->pad.flick_dir[0] = x->pad.flick_dir[1] = 0;
    }
}

bool brawl_damage_exec_stop(World *w, Entity *e, s32 status)
{
    if (!is_damage(status) && !is_down_damage(status)) return false;
    sdi(w, e, brawl_ic_basic_f(w, e, 3174), true);
    if (status == BST_DAMAGE_FLY_ROLL) fly_roll_angle(e);
    return true;
}

// ref: ftStatusUniqProcessDamage::leaveStop (0x80876E68): automatic SDI (IC 3175, 3 units, no flick
// needed) on the frame hitlag ends
void brawl_damage_leave_stop(World *w, Entity *e)
{
    if (!is_damage(brawl_cext(e)->status) && !is_down_damage(brawl_cext(e)->status)) return;
    sdi(w, e, brawl_ic_basic_f(w, e, 3175), false);
}

// ref: ftStatusUniqProcessDamage::exitStatus (0x80876D10): leaving a meteor's reaction into a midair jump (Jump_Aerial, Fly) or the
// up special (0x114, the first own status) once its counter has run out is the meteor cancel: the damage energy stops
// (ftKineticEnergyDamage vtable +0x20, the speed set to 0) and the hitstun ends. The terms that allow those statuses are the
// action script's; an earlier jump (the hitstun over, the counter still running) keeps the launch.
bool brawl_damage_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)w;
    if (!is_damage(status) && !is_down_damage(status)) return false;
    BrawlExt *x = brawl_ext(e);
    // ref: ftStatusUniqProcessDamage::exitStatus (0x80876D10): leaving a damage status off the air, the paralysis is over (LA-Bit 17: brawl_hit.c)
    x->la_bit[1] &= ~(1u << (BRAWL_LA_BIT_PARALYZE_STOP - 32));
    if (e->situation != SM_AIR) x->la_bit[0] &= ~(1u << BRAWL_LA_BIT_PARALYZE);
    if (ra_bit(x, 18) && x->la_int[BRAWL_LA_METEOR_COUNTER_FRAME] <= 0 && (next == BST_JUMP_AERIAL || next == 0x0D || next == 0x114)) {
        x->en[BRAWL_KE_DAMAGE].speed[0] = x->en[BRAWL_KE_DAMAGE].speed[1] = 0.0F;
        x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] = 0;
    }
    return true;
}

// The flying body hitbox (PSA 06 2C "Bump" on id 0) follows the launch: its power falls from its
// scripted value (kept in RA-Float 7) as the damage energy slows from IC 3308 to IC 3309, it goes
// below that, and its angle is the launch's direction. ref: ftStatusUniqProcessDamageFly::execFixPos
// (0x80877C5C); runs on hitlag frames too.
bool brawl_damage_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (is_damage(status) && x->ra_int[8] == -1) {   // the electric shake ended this frame
        x->ra_int[8] = 0;
        brawl_change_motion(w, e, damage_motion(w, e, status), 0.0F, 1.0F);
    }
    if (!is_fly(status)) return false;
    Hitbox *hb = &e->hit.hb[0];
    if (hb->state == SM_HB_OFF) return true;
    // not on the frame the box was made: a throw's launch (06 0F, in the thrower's turn) shows its scripted angle and
    // size that frame (the probe: tests/brawl/proj_throw_lasers tick 363; claim brawl.grab.throw-fly-box). A hit's
    // launch makes it in Resolve, after this, so it is the same rule there.
    // (a box the victim's own script makes later, Bump on the motion's frame 9, meets this at once: the probe's Fox, pulled by Link's
    // boomerang below the box's speed, has none)
    if (hb->state == SM_HB_NEW && e->sm.frame <= 1 && brawl_cext(e)->held_tick == w->tick) return true;
    if (x->ra_float[7] == 0.0F) {
        x->ra_float[7] = hb->damage;
        hb->radius = brawl_ic_basic_f(w, e, 3048);
    }
    f32 vx = x->en[BRAWL_KE_DAMAGE].speed[0], vy = x->en[BRAWL_KE_DAMAGE].speed[1];
    f32 l2 = vx * vx + vy * vy;
    f32 len = l2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(l2);
    f32 hi = brawl_ic_basic_f(w, e, 3308), lo = brawl_ic_basic_f(w, e, 3309);
    if (len < lo || hi < lo) {
        hb->state = SM_HB_OFF;
        return true;
    }
    f32 p = (len - lo) / (hi - lo) * x->ra_float[7];
    if (p > x->ra_float[7]) p = x->ra_float[7];
    hb->damage = (f32)(s32)p;
    s32 deg = (s32)(57.29578F * BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(vy, vx * -(f32)e->posture.facing)));
    if (deg < 0) deg += 360;
    hb->angle = (s16)deg;
    return true;
}

// After the frame's energies: the "di" event's launch (the damage energy after this frame's decay).
void brawl_damage_post(World *w, Entity *e)
{
    s8 me = (s8)entity_index(w, e);
    const BrawlExt *x = brawl_cext(e);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != BRAWL_HEV_DI || ev->victim != me || ev->game[BRAWL_EV_LEVEL] != 1) continue;
        ev->launch = (Vec2){ x->en[BRAWL_KE_DAMAGE].speed[0], x->en[BRAWL_KE_DAMAGE].speed[1] };
        ev->game[BRAWL_EV_LEVEL] = 0;
    }
}


// GameModule.ko_predict (sm_kopredict.h): the victim's hit, flown forward on the scratch sim (neutral, then steered toward the stage). The
// fighter acts again when its hitstun is spent (LA-Basic 56, RA-Bit 17) or at the first cancel that can bring it back: a midair jump or an
// aerial (RA-Basic 6, IC 23088) ends the reaction before the counter runs out (hitstun cancelling), so the stun left is the less of the two. The
// air dodge's earlier cancel (RA-Basic 7, IC 23089) is left out: a dodge changes nothing about where the flight goes, it only gives the
// fighter its next action, which the cancel at RA-Basic 6 counts. After the stun the recovery of sm_kopredict.h must still fail. The meteor
// cancel is that rule too. A flight touching the stage (a reflect off a wall or ceiling, a landing) is no sure KO. Only the damage statuses
// count: a throw is predicted once its launch has entered Damage_Fly (the hit's step).
static s32 ko_stun_left(const World *w, const Entity *e)
{
    (void)w;
    const BrawlExt *x = brawl_cext(e);
    if (!is_damage(x->status) && !is_down_damage(x->status)) return 0;
    s32 left = x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME];
    if (x->ra_int[6] < left) left = x->ra_int[6];
    return ra_bit(x, 17) ? 0 : left;
}

s32 brawl_ko_predict(const World *w, const Entity *e)
{
    static const SimKoRules rules = { ko_stun_left, 90 };
    if (e->kind != SM_KIND_FIGHTER) return -1;
    return sim_ko_flight(w, e, sim_ko_stop(w, e), &rules);
}
