// brawl_ice.c — the Freeze status: Ice (0xCA, the fighter encased in an ice block) and its way out, Ice_Jump (0xCB). It is a common status
// (sora_melee.rel: ftStatusUniqProcessIce), any fighter can be the victim, and any hit of the ice element (hitbox effect 4: Lucas's PK Freeze, Mr. Game &
// Watch's Judge 8, Squirtle / the Ice Climbers' ice) puts it there. Claims brawl.freeze.*. Read with tools/brawl_lift.py (func 'ftStatusUniqProcessIce::').
#include <string.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_be.h"

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// The fighter's customize floats the status reads (Customize_Param_Float_Ice_*, IC 3108..3112). The game's table (ftParamCustomizeModuleImpl::reconstruct
// 0x80856114) takes them from the attribute block at 0x1E4 (offset Y), 0x1E8 (offset Z), 0x1EC (radius), 0x1F0 (jump speed y multiplier) and 0x1F4 (jump speed x):
// the attribute-order table of brawl_match.c (IC 3097..3107) counts some of the block's floats as integers, so these are read from the block (claim brawl.freeze.params)
static f32 attr_f(const World *w, const Entity *e, u32 off)
{
    return be_f32(data_ptr(world_data(w, SM_GAME_BRAWL), brawl_char(w, e)->attr) + off);
}
f32 brawl_ice_radius(const World *w, const Entity *e) { return attr_f(w, e, 0x1EC); }
f32 brawl_ice_jump_y(const World *w, const Entity *e) { return attr_f(w, e, 0x1F0); }
f32 brawl_ice_jump_x(const World *w, const Entity *e) { return attr_f(w, e, 0x1F4); }
static void ra_bit_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}

// ref: soDamageTransactorActor::setupDamageStatusNormal (0x8076CBC8, the attribute switch's case 0): a hit of the ice element at damage level 2 or more
// (knockback at least 52.5 with the stock constants) on a victim that is not frozen already takes the damage kind 15 (this status) at level 2, its
// launch angle the bisector of the hit's angle and straight up: atan2(sin(a) + sin(pi/2), cos(a) + cos(pi/2)); a victim that is frozen takes any hit
// as the same kind (its angle as it was). Returns the angle to launch at (radians), or a negative number: not an ice hit.
f32 brawl_ice_angle(const World *w, const Entity *e, u32 element, u32 level, f32 angle)
{
    const BrawlExt *x = brawl_cext(e);
    if (x->status == BST_ICE) return angle;
    if (element != BRAWL_ELEMENT_ICE || level < 2) return -1.0F;
    f32 s, c;
    brawl_sincos_rad(angle, &s, &c);
    f32 sx = c + -4.37113883e-08F, sy = s + 1.0F;   // (libm's cos(1.5707964f) is not 0)
    (void)w;
    if (sx * sx + sy * sy <= 0.0001F) return 0.0F;
    f32 a = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sy, sx));
    return a < 0.0F ? a + 6.2831855F : a;
}

// The ice model's effect (ftUtil::setIceEffect: effect 62 on XRotN, IC 23014, sized by the block's radius); also a frozen fighter's top KO's
void brawl_ice_block_gfx(World *w, Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    brawl_gfx_follow(w, e, 62, c->xrotn, v3(0.0F, attr_f(w, e, 0x1E4), attr_f(w, e, 0x1E8)), brawl_ice_radius(w, e) / 8.5F);
}

// ref: ftStatusUniqProcessIce::initStatus (0x8088AE5C). The first entry (not from Ice itself): Damage_Fly_Top held at its first frame (rate 0), the
// clatter (the damage x IC 3345 frames, IC 3346 a frame, IC 3347 an input), the ice model's effect, RA-Float 4 / 5 the model's tilt and its speed; the
// body is one ball (Hit.set part 0: radius IC 3110 on node 302, every other hurtbox off). Every entry: RA-Basic 2 = 3, the ground shape set to
// that ball (modifyRhombus: brawl_env.c), the situation from the log (a launch off the floor is the air), the damage energy reset (the floor: mode 1 at the log's
// launch; the air: mode 3 with the launch's y raised by IC 3289 x (IC 3023 - IC 3288)), the damage taken times IC 3340 and the knockback times IC 3341.
bool brawl_ice_init(World *w, Entity *e, s32 status)
{
    if (status != BST_ICE) return false;
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    const BrawlDamage *d = &x->dmg;
    if (x->prev_status != BST_ICE) {
        brawl_change_motion(w, e, 167, 0.0F, 0.0F);
        x->clat = d->damage * icf(w, e, 3345);
        x->clat_dec = icf(w, e, 3346);
        x->clat_in = icf(w, e, 3347);
        x->clat_x = x->clat_y = 0;
        x->ra_int[0] = 0;
        x->ra_float[4] = 0.0F;
        brawl_ice_block_gfx(w, e);
        brawl_sound_play(w, e, 195);   // (Sound.playSE(195): snd_se_common_Frieze; claim brawl.freeze.sound)
        Hits *h = &e->hit;
        Hurtbox *hu = &h->hurt[0];
        hu->bone = brawl_node(c, 302);
        hu->a = hu->b = v3(0.0F, 0.0F, 0.0F);
        hu->radius = brawl_ice_radius(w, e);
        for (u32 i = 0; i < h->body.nhurt; i++) h->hurt[i].state = i == 0 ? SM_HURT_NORMAL : SM_HURT_NONE;
    }
    x->ra_int[2] = 3;
    bool air = e->situation == SM_AIR || d->launch.y > 0.0F;
    brawl_set_situation(w, e, air ? SM_AIR : SM_GROUND);
    if (!air) {
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 1, d->launch.x, d->launch.y, icf(w, e, 3004) * icf(w, e, 3293));
    } else {
        f32 y = d->launch.y + icf(w, e, 3289) * (icf(w, e, 3023) - icf(w, e, 3288));
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 3, d->launch.x, y, icf(w, e, 3004) * icf(w, e, 3293));
        f32 lo = icf(w, e, 3343), hi = icf(w, e, 3344);
        x->ra_float[5] = lo + (hi - lo) * brawl_randf(w, e, "ice_spin");
    }
    ra_bit_set(x, 17, true);
    ra_bit_set(x, BRAWL_ICE_FRESH_BIT, true);   // (the shape is put on the floor by the next frame's collision pass: brawl_ice_collide)
    return true;
}

// The collision pass after the block forms (a hitlag frame's too: brawl_status_exec_stop; else the frame's map correction, brawl_env_update): see brawl_env_ice_shape
void brawl_ice_collide(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->status != BST_ICE || !((x->ra_bit[BRAWL_ICE_FRESH_BIT / 32] >> (BRAWL_ICE_FRESH_BIT % 32)) & 1)) return;
    ra_bit_set(x, BRAWL_ICE_FRESH_BIT, false);
    brawl_env_ice_shape(w, e);
}

// ref: ftStatusUniqProcessIce::execStatus (0x8088B490): in the air the block's tilt (RA-Float 4) turns by RA-Float 5 a frame
bool brawl_ice_exec(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status != BST_ICE) return false;
    BrawlExt *x = brawl_ext(e);
    if (e->situation == SM_AIR) x->ra_float[4] += x->ra_float[5];
    brawl_xangle_set(e, x->ra_float[4]);   // ftUtil::setXAngle: XRotN (the whole fighter) turns with the block
    return true;
}

// ref: ftStatusUniqProcessIce::execStop (0x8088B560): the tilt holds through hitlag
bool brawl_ice_exec_stop(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status != BST_ICE) return false;
    brawl_xangle_set(e, brawl_ext(e)->ra_float[4]);
    return true;
}

// ref: ftStatusUniqProcessIce::execFixPos (0x8088B5B0): RA-Bit 17 is "touching last frame"; a new touch of anything plays the bump sound (155). In the air a
// touch of a wall or the ceiling reflects the damage energy about the surface (its speed times IC 3339), and a reflected speed over IC 3338 breaks the
// ice into Damage_Fall.
bool brawl_ice_fixpos(World *w, Entity *e, s32 status)
{
    if (status != BST_ICE) return false;
    BrawlExt *x = brawl_ext(e);
    u32 m = e->coll.mask_curr;
    bool touch = (m & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)) != 0;
    if (touch && !((x->ra_bit[17 / 32] >> (17 % 32)) & 1)) brawl_sound_play(w, e, 155);   // (snd_se_common_Landing_Ice; claim brawl.freeze.sound)
    ra_bit_set(x, 17, touch);
    if (e->situation == SM_AIR && (m & (SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL))) {
        BrawlEnergy *en = &x->en[BRAWL_KE_DAMAGE];
        f32 vx = en->speed[0], vy = en->speed[1];
        f32 nx = 0.0F, ny = 0.0F;
        if (m & SM_COLL_LWALL) nx = 1.0F;
        else if (m & SM_COLL_RWALL) nx = -1.0F;
        else ny = -1.0F;
        f32 dot = nx * vx + ny * vy;
        if (dot < 0.0F) {   // (moving into the surface)
            f32 k = icf(w, e, 3339);
            f32 rx = (vx - 2.0F * dot * nx) * k, ry = (vy - 2.0F * dot * ny) * k;
            en->speed[0] = rx;
            en->speed[1] = ry;
            f32 l2 = rx * rx + ry * ry;
            f32 len = l2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(l2);
            if (len > icf(w, e, 3338)) x->pending_status = BST_DAMAGE_FALL;
        }
    }
    return true;
}

// ref: ftStatusUniqProcessIce::exitStatus (0x8088B948): not into Ice again: the effect goes, the tilt is reset, the shatter effect and sound play, the
// hurtboxes come back (the whole body as the data has it)
bool brawl_ice_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status != BST_ICE) return false;
    BrawlExt *x = brawl_ext(e);
    if (next == BST_ICE) return true;
    const BrawlChar *c = brawl_char(w, e);
    Hits *h = &e->hit;
    for (u32 i = 0; i < h->body.nhurt && i < c->nhurt; i++) {
        h->hurt[i].bone = c->hurt[i].bone;
        h->hurt[i].a = c->hurt[i].a;
        h->hurt[i].b = c->hurt[i].b;
        h->hurt[i].radius = c->hurt[i].radius;
        h->hurt[i].state = SM_HURT_NORMAL;
    }
    x->ra_float[4] = 0.0F;
    brawl_xangle_set(e, 0.0F);   // ftUtil::setXAngle(0)
    // ref: Effect.remove(RA-Basic 1) takes the block's model off; ftUtil::setIceExitEffect (0x808A06F8) asks ef_common 60 (PtcCommonFreezer) on the same node at
    // 1.5 times the block's scale, offset as the block's (the probe: node 9, scale 1.36, (0, 0, 1.2) on Fox). Claim brawl.freeze.fx
    {
        f32 f[3] = { 0 };
        s32 iv[3] = { 62, 0, 0 };
        brawl_gfx_event(w, e, 0x11150000u, f, iv, 3);
        brawl_gfx_follow(w, e, 60, c->xrotn, v3(0.0F, attr_f(w, e, 0x1E4), attr_f(w, e, 0x1E8)), brawl_ice_radius(w, e) / 8.5F * 1.5F);
    }
    brawl_sound_play(w, e, 8072);   // (Sound.playSE(0x1F88): snd_se_item_Ice_Crash; claim brawl.freeze.sound)
    return true;
}

// ref: ftStatusUniqProcessIce::checkDamage (0x8088BA2C), run for a hit on the frozen: the fire element (5) ends the clatter (the ice melts); any other
// takes IC 3347 x its damage off it. The hit itself goes on to the damage status (setupDamageStatusNormal: the same kind, the block re-launched).
void brawl_ice_check_damage(World *w, Entity *e, u32 element, f32 damage)
{
    BrawlExt *x = brawl_ext(e);
    if (x->status != BST_ICE) return;
    if (element == 5) {
        x->clat = 0.0F;
    } else {
        x->clat -= damage * icf(w, e, 3347);
        if (x->clat < 0.0F) x->clat = 0.0F;
    }
}

// The multipliers the status sets (Damage.setDamageMul(IC 3340), setReactionMul2nd(IC 3341)): damage and knockback while frozen
f32 brawl_ice_damage_mul(World *w, const Entity *e)
{
    return brawl_cext(e)->status == BST_ICE ? brawl_ic_basic_f(w, (Entity *)e, 3340) : 1.0F;
}
f32 brawl_ice_reaction_mul(World *w, const Entity *e)
{
    return brawl_cext(e)->status == BST_ICE ? brawl_ic_basic_f(w, (Entity *)e, 3341) : 1.0F;
}
