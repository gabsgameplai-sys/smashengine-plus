// brawl_guard.c — shields and clanks: the contacts that aren't hits (brawl_hit.h), and the guard
// statuses (Guard_On, Guard, Guard_Damage) with the shield's health and size.
//
// The shield's health is LA-Float 3 (Float_Guard_Shield, IC 3233 = 50 at most; LA-Float 4 = -1 is its
// floor). It regenerates at the start of every frame unless the status data says not to, and the
// Guard_On / Guard action scripts drain it (their loops subtract IC 3237). Its collision is one
// sphere on the ThrowN node (the misc section's bone reference 0), whose world scale is the model
// scale times the shield scale the guard statuses set from the health.
#include <string.h>

#include "brawl_article.h"
#include "brawl_damage.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_pshield.h"
#include "brawl_sound.h"
#include "brawl_status.h"
#include "brawl_uniq.h"

static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }

static bool shielding(s32 status)
{
    return status == BST_GUARD_ON || status == BST_GUARD || status == BST_GUARD_DAMAGE;
}

// ref: Fighter::processUpdate (0x80838A14): unless the status's ftStatusData word 1 has bit 23 (the
// guard and shield-break statuses), the shield regains IC 3238 (+ the owner's bonus, 0 here) per
// frame up to IC 3233 (+ bonus). Runs on hitlag frames too, with the status the frame started in.
void brawl_guard_regen(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    if (x->status >= 0 && (u32)x->status < c->nactions && c->ft_status && (c->ft_status[x->status][1] & (1u << 23)))
        return;
    f32 max = brawl_ic_basic_f(w, e, 3233);
    f32 n = x->la_float[BRAWL_LA_GUARD_SHIELD] + brawl_ic_basic_f(w, e, 3238);
    if (n > max) n = max;
    x->la_float[BRAWL_LA_GUARD_SHIELD] = n;
}

// ref: ftStatusUniqProcessGuardFunc::setShieldScale (0x80874C34): the ThrowN node's scale, in this
// operation order.
static void set_shield_scale(World *w, Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    f32 k = brawl_ic_basic_f(w, e, 3234);
    f32 s = x->la_float[BRAWL_LA_GUARD_SHIELD] / brawl_ic_basic_f(w, e, 3233);
    s = brawl_ic_basic_f(w, e, 3247) * s;
    s = k + s * (1.0F - k);
    e->hit.shield.size = s * brawl_ic_basic_f(w, e, 3046);
}

// The shield tilt. ref: ftStatusUniqProcessGuardFunc::updateShield (0x808749B4), run by Guard_On's init and exec and Guard's
// exec (Guard_Damage only rescales; its own motion centres the shield): RA-Float 4 / 5 ease toward the stick by IC 3250 a
// frame; the 2nd animation (Guard, subaction 64, put on by Guard_On's script, 04 0A) plays at the eased stick's angle in
// degrees (atan2(y, x * lr): its 361 frames are the shield's directions) at the weight of its length (at most 1), the main
// animation at 1 - that. ThrowN, the shield sphere's node, follows the blended pose (claim brawl.guard.tilt; hits_shield_tilt).
static void update_shield(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 k = brawl_ic_basic_f(w, e, 3250);
    f32 ox = x->ra_float[4], oy = x->ra_float[5];
    f32 nx = ox + (x->pad.stick[0] - ox) * k, ny = oy + (x->pad.stick[1] - oy) * k;
    f32 q = nx * nx + ny * ny, len = q <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
    if (len > 1.0F) len = 1.0F;
    f32 a = 57.29578F * BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(ny, nx * (f32)e->posture.facing));
    if (a > 360.0F) a -= 360.0F;
    else if (a < 0.0F) a += 360.0F;
    if (x->motion2 >= 0) {
        x->weight_rate = 1.0F - len - x->weight;
        x->rate2 = a - x->frame2;
    }
    x->ra_float[4] = nx;
    x->ra_float[5] = ny;
    set_shield_scale(w, e);
}

// ref: ftStatusUniqProcessGuardOn::initStatus (0x80875074), Guard::initStatus (0x8087524c),
// GuardDamage::initStatus (0x80875318): the shield collision on (soCollisionShieldModule setStatus);
// Guard_Damage's shield stun and push from the hit (RA-Float 8 = the power, 9 = the push direction)
bool brawl_guard_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == BST_ESCAPE) {
        // ref: ftStatusUniqProcessEscape::initStatus (0x80884F00): the damage energy's speed (the
        // shield push) stops (a REL-resident ftKineticEnergyStop call; the trace shows it zeroed)
        x->en[BRAWL_KE_DAMAGE].speed[0] = x->en[BRAWL_KE_DAMAGE].speed[1] = 0.0F;
        return true;
    }
    if (status == BST_SHIELD_BREAK_FLY) {
        // ref: ftStatusUniqProcessShieldBreakFly::initStatus (0x80875AFC region): reqNode(HitElec = ef_common 4, the ThrowN node, scale 1), not following
        // (the probe: hits_shield_break_mario t454, node 62 = the shield's node; ecNew flags 16384). claim brawl.fx.shield-break-elec
        f32 f[9] = { 0 };
        s32 iv[9] = { 4, 300 };
        f[8] = 1.0F;
        brawl_gfx_event(w, e, 0x11000000u, f, iv, 9);
        return false;
    }
    if (status == 0x58) {   // Shield_Break_Down (the landing): the camera quake (probe: hits_shield_break_mario t525 cmReqQuake, 26 frames). claim brawl.fx.shield-break-quake
        brawl_gfx_quake(w, e, 4);
        return false;
    }
    if (!shielding(status)) return false;
    e->hit.shield.active = 1;
    if (status == BST_GUARD_ON) update_shield(w, e);
    if (status != BST_GUARD_DAMAGE) return true;
    f32 t = 1.0F - brawl_ic_basic_f(w, e, 3249);
    t = x->ra_float[8] * t;
    t = brawl_ic_basic_f(w, e, 3242) * t;
    t = brawl_ic_basic_f(w, e, 3243) + t;
    x->ra_int[5] = (s32)t;
    // rule.shield.stun_mode 2 (research/rules/knobs.md): Melee's shieldstun for a hard shield, (damage + 4.45) / 2.235 frames (ref: melee
    // src/melee/ft/kinds/ftCommon/ftCo_Guard.c:ftCo_80092F2C, x28C * damage * (1 - x2E4) + x290; the closed form is SSBWiki's, claim
    // brawl.rule.shieldstun-melee), truncated as Brawl truncates its own. The push stays Brawl's (from t).
    if (brawl_rule_i(w, SM_P_RULE_SHIELD_STUN_MODE, 0) == 2) x->ra_int[5] = (s32)((x->ra_float[8] + 4.45F) / 2.235F);
    f32 end = brawl_motion_end(w, e, 66);
    if (end > 0.0F && x->ra_int[5] > 0) brawl_change_motion(w, e, 66, 0.0F, end / (f32)x->ra_int[5]);
    f32 v = t * brawl_ic_basic_f(w, e, 3244);
    if (x->ra_int[1] > 0) v *= brawl_ic_basic_f(w, e, 3251);   // the perfect shield's push (hits_powershield: -0.212 against 14.7)
    f32 cap = brawl_ic_basic_f(w, e, 3245);
    if (v > cap) v = cap;
    // ftKineticEnergyStop::resetEnergy type 11: brakes by traction * IC 3293 (on flat ground the
    // projection onto the ground keeps the speed)
    brawl_energy_reset(e, BRAWL_KE_DAMAGE, 11, v * -x->ra_float[9], 0.0F,
                       brawl_ic_basic_f(w, e, 3004) * brawl_ic_basic_f(w, e, 3293));
    set_shield_scale(w, e);
    return true;
}

// Guard_On / Guard exec: updateShield; Guard_Damage exec: setShieldScale.
bool brawl_guard_exec(World *w, Entity *e, s32 status)
{
    if (status == BST_GUARD_OFF) {
        // rule.shield.drop_frames (research/rules/knobs.md): the release's motion played over that many frames (Project M's 15, "Shield
        // Endlag is now 15 frames"); the sentinel keeps the motion's own rate. Set here, before the motion advances, because the action
        // script's first step sets the subaction after the status's init.
        s32 frames = brawl_rule_i(w, SM_P_RULE_SHIELD_DROP_FRAMES, -1);
        BrawlExt *x = brawl_ext(e);
        if (frames > 0 && x->end > 0.0F) x->rate = x->end / (f32)frames;
        return false;
    }
    if (!shielding(status)) return false;
    if (status == BST_GUARD_DAMAGE) set_shield_scale(w, e);
    else update_shield(w, e);
    return true;
}

// Hitlag frames (ref: ftStatusUniqProcessGuardOn::execStop): the shield scale, shield SDI
// (checkHitStopDelayFlick 0x80874E54: a fresh x flick past IC 3173 moves the fighter
// stick x * IC 3174 * IC 3176 * RA-Float 6, the hitbox's SDI multiplier), the powershield window.
bool brawl_guard_exec_stop(World *w, Entity *e, s32 status)
{
    if (!shielding(status)) return false;
    BrawlExt *x = brawl_ext(e);
    set_shield_scale(w, e);
    f32 m = brawl_ic_basic_f(w, e, 3173), sx = x->pad.stick[0];
    if ((f32)x->pad.flick[0] < m && sm_absf(sx) >= m) {
        f32 d = sx * brawl_ic_basic_f(w, e, 3174);
        d = d * brawl_ic_basic_f(w, e, 3176);
        e->posture.pos.x += d * x->ra_float[6];
        x->pad.flick[0] = 254;
        x->pad.flick_dir[0] = 0;
    }
    if (x->ra_int[1] > 0) x->ra_int[1]--;
    return true;
}

// No automatic shield SDI when the hitlag ends: GuardOn's leaveStop calls checkHitStopDelay (0x80874D44, stick x * IC 3175 *
// RA-Float 6) only for a stop that allows SDI (soStopModuleImpl::update passes isDamage, the setHitStopFrame flag bit 5), and
// Fighter::notifyEventCollisionShieldCheck sets the shield's stop with that flag 0 (li r4, 0 at 0x80840690). The probe holds
// the stick at (1, -1) through a shield's hitlag and the fighter moves only by the push (hits_shield_tilt t339; claim
// brawl.guard.no-auto-sdi). The per-frame flick SDI above (Stop.isHit) stays.

bool brawl_guard_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (!shielding(status)) return false;
    e->hit.shield.active = 0;
    if (status == BST_GUARD_DAMAGE) brawl_gfx_common_remove(w, e, 27);   // (ref: ftStatusUniqProcessGuardDamage::exitStatus: removeCommon(27))
    return true;
}

// --- contacts --------------------------------------------------------------------------------------------

// A hitbox against the shield: the swept hitbox against the sphere (ThrowN, radius = model scale x
// shield scale). ref: soCollisionShieldPart / soCollisionUtil::updateCollision (0x80760288)
bool brawl_test_shield(World *w, const Entity *atk, const Hitbox *hb, const Entity *vic)
{
    const ShieldState *s = &vic->hit.shield;
    Vec3 a0 = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
    return hit_test_capsules(a0, hb->pos, brawl_hit_radius(w, atk, hb) * brawl_zelda_reach_scale(atk), s->pos, s->pos, s->radius);
}

// ref: soEffectModuleImpl::notifyEventCollisionShield: the GuardMark (ef_common 32) is requested at the contact point, world placed, scale 1, no
// rotation, owner the shielding fighter (probe: hits_shield t329 (-53.64, 13.54, -0.30), hits_shield_break_mario t330; claim brawl.fx.guard-mark).
// The point (fitted to both probe rows to 4 decimals): the hitbox's centre where its sweep first touches the shield sphere (|centre - C| = R + r,
// the start of the sweep if already inside), moved by the hitbox's radius toward the shield's centre. Presentation only.
static void shield_mark(World *w, const Entity *atk, const Hitbox *h, const Entity *vic)
{
    (void)atk;
    bool psh = !vic->hit.shield.active && brawl_pshield_up(vic);   // (the passive shield's part: brawl_pshield.c)
    Vec3 c = psh ? brawl_cext(vic)->psh_pos : vic->hit.shield.pos, p1 = h->pos, p0 = h->state == SM_HB_SWEPT ? h->pos_prev : h->pos;
    f32 reach = (psh ? brawl_cext(vic)->psh_r : vic->hit.shield.radius) + h->radius;
    Vec3 d = { p1.x - p0.x, p1.y - p0.y, p1.z - p0.z }, m = { p0.x - c.x, p0.y - c.y, p0.z - c.z };
    f32 t = 0.0F;
    f32 a = d.x * d.x + d.y * d.y + d.z * d.z, bq = m.x * d.x + m.y * d.y + m.z * d.z, cq = m.x * m.x + m.y * m.y + m.z * m.z - reach * reach;
    if (cq > 0.0F && a > 1e-9F) {
        f32 disc = bq * bq - a * cq;
        t = disc >= 0.0F ? (-bq - sm_sqrtf(disc)) / a : 1.0F;
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    }
    Vec3 x = { p0.x + d.x * t, p0.y + d.y * t, p0.z + d.z * t }, to = { c.x - x.x, c.y - x.y, c.z - x.z };
    f32 l = sm_sqrtf(to.x * to.x + to.y * to.y + to.z * to.z), k = l > 1e-6F ? h->radius / l : 0.0F;
    // (a perfect shield's contact marks with JustShield, ef_common 127, in its place: Fighter::notifyEventCollisionShield's
    // Effect.setShieldEffect(127) inside the window, RA-Basic 1 > 0; the probe: hits_powershield t329, claim brawl.guard.just)
    u32 id = vic->hit.shield.active && vic->kind == SM_KIND_FIGHTER && shielding(brawl_cext(vic)->status) && brawl_cext(vic)->ra_int[1] > 0 ? 127 : 32;
    brawl_gfx_world(w, vic, id, (Vec3){ x.x + to.x * k, x.y + to.y * k, x.z + to.z * k }, (Vec3){ 0.0F, 0.0F, 0.0F }, 1.0F);
}

// A shield contact: recorded for the hitbox's group (the attack log's life of 1 keeps it from
// touching the shield again) and logged with the power as dealt (after staling and the freshness
// bonus, as a hit's).
void brawl_on_shield(World *w, Entity *atk, u32 hb, Entity *vic)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_SHIELD, 0, SM_HIT_RECORDS);
    HitEvent *ev = hitlog_add(w, SM_HEV_SHIELD, (s8)entity_index(w, atk), v);
    if (!ev) return;
    ev->hitbox = (s8)hb;
    shield_mark(w, atk, h, vic);
    ev->damage = h->damage * (brawl_fighter_move_mul(w, atk, h, false) * brawl_hit_power_mul(w, atk, h));
    if (atk->kind == SM_KIND_FIGHTER && ((u32)h->move & 0x20000u)) ev->damage = h->damage * (brawl_cext(atk)->pow_mul * brawl_hit_power_mul(w, atk, h));
    ev->angle = h->angle;
}

// Two hitboxes that meet: both must take part in attack-vs-attack collision (soCollisionAttackPart::
// set turns it on for a part only with its data's clank bit, PSA 06 00 flag bit 27; whether one
// side's bit suffices is untested, claim brawl.hit.clank); swept against swept.
bool brawl_test_clank(World *w, const Entity *a, const Hitbox *ha, const Entity *b, const Hitbox *hb)
{
    if (!(ha->flags & SM_HBF_CLANK) || !(hb->flags & SM_HBF_CLANK)) return false;
    Vec3 a0 = ha->state == SM_HB_SWEPT ? ha->pos_prev : ha->pos;
    Vec3 b0 = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos;
    return hit_test_capsules(a0, ha->pos, brawl_hit_radius(w, a, ha), b0, hb->pos, brawl_hit_radius(w, b, hb));
}

// One side of a clank: `atk`'s hitbox met `vic`'s. Its group is recorded for vic (it stops touching
// vic this frame) and the contact is logged with atk's power (staled, as for hits).
void brawl_on_clank(World *w, Entity *atk, u32 hb, Entity *vic, u32 vhb)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_CLANK, vic->hit.hb[vhb].group, SM_HIT_RECORDS);
    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, (s8)entity_index(w, atk), v);
    if (!ev) return;
    ev->hitbox = (s8)hb;
    ev->other = (s8)vhb;
    ev->damage = h->damage * (brawl_fighter_move_mul(w, atk, h, false) * brawl_hit_power_mul(w, atk, h));
    ev->angle = h->angle;
}

// The detect hook: a clank is one collision log per side (each fighter's attack module checks its
// own logs, in fighter order), so both sides are logged, the earlier fighter's first.
void brawl_on_clank_pair(World *w, Entity *other, u32 ho, Entity *self, u32 hs)
{
    if (entity_index(w, self) < entity_index(w, other)) {
        brawl_on_clank(w, self, hs, other, ho);
        brawl_on_clank(w, other, ho, self, hs);
    } else {
        brawl_on_clank(w, other, ho, self, hs);
        brawl_on_clank(w, self, hs, other, ho);
    }
}

// --- resolution ----------------------------------------------------------------------------------------

// The shielding fighter's frame. ref: Fighter::notifyEventCollisionShield (0x8084025C) per contact
// (the largest power, its push direction and SDI multiplier; the powers plus the hitboxes' shield
// damage accumulate), then notifyEventCollisionShieldCheck (0x80840484): the health loses the sum
// times (1 - IC 3248) * IC 3240 + IC 3241, floored at LA-Float 4; below 0 the shield breaks
// (ShieldBreakFly, not simulated past the status change); on the ground Guard_Damage, and hitlag
// from the truncated power with no multiplier. An airborne shielder takes nothing.
void brawl_resolve_shield(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER || !c->nshield) return;
    if (brawl_pshield_resolve(w, e)) return;   // (Link's passive shield outside a guard: brawl_pshield.c)
    BrawlExt *x = brawl_ext(e);
    s8 me = (s8)entity_index(w, e);
    if (x->counter) {   // a counter's part: the strongest contact is countered (brawl_uniq.h)
        const HitEvent *best = NULL;
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->kind == SM_HEV_SHIELD && ev->victim == me && ev->attacker >= 0 && (!best || ev->damage > best->damage)) best = ev;
        }
        if (!best) return;
        Entity *atk = &w->entities[best->attacker];
        // another game's attacker: the counter's stop goes back through the boundary (its own game's hitlag), not into its fields
        const XHit *xh = xg_get(w, best->xg);
        s32 keep = atk->fighter.hitlag;
        brawl_special_countered(w, e, atk, best->damage);
        if (xh && xg_cross(atk, e)) {
            s32 stop = atk->fighter.hitlag;
            atk->fighter.hitlag = keep;
            XHitResult r;
            memset(&r, 0, sizeof r);
            r.contact = SM_XC_SHIELD;
            r.record = SM_REC_SHIELD;
            r.hitlag = stop > keep ? stop : 0;
            xg_back(w, xh, &r);
        }
        return;
    }
    f32 max = 0.0F, lr = 0.0F, accum = 0.0F;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_SHIELD || ev->victim != me || ev->attacker < 0) continue;
        Hitbox tmp;   // across the boundary (sm_xhit.h): the XHit's, never the attacker's
        const XHit *xh = xg_get(w, ev->xg);
        if (xh) brawl_xg_decode(xh, &tmp);
        const Hitbox *hb = xh ? &tmp : &w->entities[ev->attacker].hit.hb[ev->hitbox];
        if (ev->damage > max) {
            max = ev->damage;
            // soDamageModuleImpl::getDamageLr (Fighter::notifyEventCollisionShield passes the shielder's x): the hit's own rule, mode 0 the
            // attacker's position, not the hitbox's (the probe: Fox's forward smash reaches past Popo's middle and still pushes him away from
            // Fox, sp_popo_nana_stray tick 285; claim brawl.guard.push-lr). Another game's hit: away from its hitbox, as before.
            if (xh) {
                lr = e->posture.pos.x > hb->pos.x ? -1.0F : 1.0F;
            } else {
                const Entity *atk = &w->entities[ev->attacker];
                f32 alr = brawl_art_damage_lr(w, atk, e);
                lr = alr != 0.0F ? alr : brawl_damage_lr(atk, e, hb);
            }
            x->ra_float[6] = hb->sdi_mul;
        }
        if (x->ra_int[1] <= 0) accum += ev->damage + hb->shield_damage;
    }
    if (!(max > 0.0F)) return;
    // the perfect shield (RA-Basic 1, the window GuardOn's script opens with IC 23078) takes no shield damage (above) and asks for
    // the fighter's common script 27 (Effect.reqCommon(0, 27), removed at Guard_Damage's exit). It reflects nothing: Brawl's
    // weapons turn back only off a reflector part (Weapon::notifyEventCollisionAttackCheck), and the probe's bullets end on the
    // perfect shield (proj_laser_powershield; claim brawl.guard.just)
    if (shielding(x->status) && x->ra_int[1] > 0) brawl_gfx_common_flash_keep(w, e, 27);
    f32 h = x->la_float[BRAWL_LA_GUARD_SHIELD];
    if (accum > 0.0F) {
        f32 l = accum * (1.0F - brawl_ic_basic_f(w, e, 3248));
        l = l * brawl_ic_basic_f(w, e, 3240);
        l = brawl_ic_basic_f(w, e, 3241) + l;
        h = h - l;
        if (h < x->la_float[4]) h = x->la_float[4];
    }
    if (h < 0.0F) {
        brawl_change_status(w, e, BST_SHIELD_BREAK_FLY);
    } else {
        if (e->situation != SM_GROUND) return;
        x->la_float[BRAWL_LA_GUARD_SHIELD] = h;
        x->ra_float[8] = max;
        x->ra_float[9] = lr;
        brawl_change_status(w, e, BST_GUARD_DAMAGE);
        // its subaction's sound thread plays its frame 0 on the contact's tick, hitlag or not (the probe: GuardDamage's 193 with the
        // contact, hits_shield_tilt t329, proj_laser_powershield t244 / t324; claim brawl.sound.guard-damage-se). Cosmetic.
        brawl_sound_step(w, e, true);
    }
    s32 hs = brawl_hitlag(w, e, (f32)(s32)max, 1.0F);
    if (hs > e->fighter.hitlag) e->fighter.hitlag = hs;
}

// The power the other side of a clank logged (its event with `atk` as the victim), 0 if none.
static f32 clank_opponent_power(const World *w, s8 me, s8 opp)
{
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind == SM_HEV_CLANK && ev->attacker == opp && ev->victim == me) return ev->damage;
    }
    return 0.0F;
}

// The attacker's frame. ref: Fighter::notifyEventCollisionAttack (0x8083FB74) per contact: hitlag
// from its power and the hitbox's multiplier (the largest kept); a shield contact also keeps the
// power and which side the shield is on; a clank on the ground asks
// soCollisionAttackModuleImpl::checkRebound (0x80746510): unless its power beats the other's by
// IC 2037 (9), this side rebounds (the larger power of the pair and the side the other is on; hitlag
// from that power), and a winner takes nothing from the clank. An airborne clank only gives the
// ordinary hitlag. notifyEventCollisionAttackCheck (0x8083FE7C): the hitlag, then a rebound
// (RA-Float 1 = power * IC 2038 + IC 2039, 2 = the direction, 3 = IC 23006 / RA-Float 1, the
// animation rate; Rebound_Stop), else on the ground (unless RA-Bit 2) the push back from a shield:
// the damage energy reset (type 21, braking by traction * IC 3255) to (power * IC 3252 + IC 3253)
// away from it.
void brawl_resolve_attacker(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(e);
    // what other games' victims decided (sm_xhit.h), taken with this frame's own contacts
    s32 xg_hs = x->xg_hitlag;
    f32 xg_reb = x->xg_reb_pow, xg_reb_dir = x->xg_reb_dir, xg_push = x->xg_push_x;
    bool xg_shield = x->xg_shield != 0;
    x->inflict = 0;   // (checkLog clears it every update)
    x->xg_hitlag = 0;
    x->xg_reb_pow = x->xg_reb_dir = x->xg_push_x = 0.0F;
    x->xg_shield = 0;
    if (!c->nconnect && !c->push_max && !c->nclank && !xg_hs && xg_reb == 0.0F && !xg_shield) return;
    s8 me = (s8)entity_index(w, e);
    s32 hs = 0;
    f32 sh_pow = 0.0F, sh_dir = 0.0F, reb_pow = 0.0F, reb_dir = 0.0F;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if ((ev->kind != SM_HEV_HIT && ev->kind != SM_HEV_SHIELD && ev->kind != SM_HEV_CLANK) || ev->attacker != me ||
            ev->hitbox < 0)
            continue;
        // a contact with another game's fighter: that game's outcome came back through the boundary
        if (ev->victim >= 0 && w->entities[ev->victim].game != e->game) continue;
        const Hitbox *hb = &e->hit.hb[ev->hitbox];
        f32 pow = ev->damage;
        if (ev->kind == SM_HEV_CLANK && e->situation == SM_GROUND && ev->victim >= 0) {
            const Entity *opp = &w->entities[ev->victim];
            f32 op = clank_opponent_power(w, me, ev->victim);
            if (!(pow - brawl_ic_basic_f(w, e, 2037) < op)) continue;   // the winner
            f32 p = pow > op ? pow : op;
            if (p > reb_pow) {
                reb_pow = p;
                reb_dir = e->posture.pos.x < opp->posture.pos.x ? 1.0F : -1.0F;
            }
            pow = reb_pow;
        }
        if (!(hb->flags & SM_HBF_NO_HITLAG) && !(ev->kind == SM_HEV_HIT && (brawl_special_no_attacker_stop(w, e) || hb->element == BRAWL_ELEMENT_PARALYZE))) {   // (a paralyzing hit doesn't stop its attacker: brawl.zss.paralyze-attacker)
            s32 hl = brawl_hitlag(w, e, pow, brawl_hitlag_mul(w, e, hb));
            if (hl > hs) hs = hl;
        }
        if (ev->kind == SM_HEV_SHIELD && ev->victim >= 0) {
            // (off a counter's part, no shield bubble: away from the fighter; the probe's Fox pushed off Marth's)
            const Entity *v = &w->entities[ev->victim];
            f32 sx = v->hit.shield.active ? v->hit.shield.pos.x : v->posture.pos.x;
            sh_pow = ev->damage;
            sh_dir = e->posture.pos.x < sx ? 1.0F : -1.0F;
        }
    }
    // the status's own response to its hit landing (BrawlUniq.attack: Pikachu's Skull Bash ends)
    bool hit = false;
    for (u32 i = 0; i < w->hitlog.n && !hit; i++)
        hit = w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].hitbox >= 0;
    x->inflict = hit;
    if (hit) x->inflict_status = 1;
    if (hit) brawl_special_attack(w, e, x->status);
    if (xg_hs > hs) hs = xg_hs;
    if (xg_reb > reb_pow) {
        reb_pow = xg_reb;
        reb_dir = xg_reb_dir;
    }
    if (hs > e->fighter.hitlag) e->fighter.hitlag = hs;
    if (reb_pow != 0.0F) {
        f32 f1 = reb_pow * brawl_ic_basic_f(w, e, 2038) + brawl_ic_basic_f(w, e, 2039);
        x->ra_float[1] = f1;
        x->ra_float[2] = reb_dir;
        x->ra_float[3] = (f32)brawl_ic_basic_i(w, e, 23006) / f1;
        brawl_change_status(w, e, BST_REBOUND_STOP);
        return;
    }
    if (e->situation == SM_GROUND && sh_pow != 0.0F && !ra_bit(x, 2)) {
        f32 v = sh_pow * brawl_ic_basic_f(w, e, 3252) + brawl_ic_basic_f(w, e, 3253);
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 21, v * -sh_dir, 0.0F,
                           brawl_ic_basic_f(w, e, 3004) * brawl_ic_basic_f(w, e, 3255));
    } else if (e->situation == SM_GROUND && xg_shield && xg_push != 0.0F && !ra_bit(x, 2)) {
        // off another game's shield: the push that game gave, braking by Brawl's own rule
        brawl_energy_reset(e, BRAWL_KE_DAMAGE, 21, xg_push, 0.0F, brawl_ic_basic_f(w, e, 3004) * brawl_ic_basic_f(w, e, 3255));
    }
}
