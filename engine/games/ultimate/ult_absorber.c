// ult_absorber.c — the absorber (AbsorberModule), PSI Magnet of Ness and Lucas (research/ultimate/status_interpreter.md section 37f).
//
// A fighter's absorber is a sphere on a node (the reflector's shared volume, Reflector.mode SM_RFL_ABSORB): a projectile whose hitbox meets it is eaten. The absorber's side: the fighter turns into
// its SPECIAL_LW_HIT in the tick of the contact and heals; the weapon's side: its hitboxes go, its speed goes, its animation and life stop (the trace: frame 7, life 15 stay), its owner becomes the
// absorber, and it circles the magnet's centre (param_special_lw phy_magnet_*): the angle moves capture_rot_speed degrees a tick along the facing, the radius it was caught at holds for
// capture_speed_disable_frame + 1 ticks and then shrinks capture_speed a tick; it is gone when the pull takes it through the centre (claims ult.absorber.*).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_mii.h"
#include "ult_article.h"
#include "ult_game.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_math.h"
#include "ult_status.h"
#include "ult_work.h"


static void upper(char *d, const char *s, u32 n)
{
    u32 i = 0;
    for (; s[i] && i + 1 < n; i++) d[i] = (char)((s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i]);
    d[i] = 0;
}

// A PSI Magnet design's param_special_lw value; the Mii Gunner's Absorbing Vortex (down 3) has the same names with lw3_ in front (the loadout's row: claim ult.mii.absorber)
static f32 mag(const World *w, const Entity *e, const char *name)
{
    if (sm_mii_class(ult_char(w, e)->base.name) != SM_MII_GUNNER) return ult_vl(w, e, "param_special_lw", name);
    char nm[64];
    snprintf(nm, sizeof nm, "lw3_%s", name);
    return ult_vl(w, e, "param_special_lw", nm);
}

// the fighters with a PSI Magnet design (param_special_lw phy_magnet_*): the hit status is the lua constant FIGHTER_<NAME>_STATUS_KIND_SPECIAL_LW_HIT (the Mii Gunner's SPECIAL_LW3_HIT)
static bool magnet_fighter(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && mag(w, e, "phy_magnet_size") > 0.0F;
}

// Game & Watch's Oil Panic: param_absorber (node top, offset, radius 19) and the hit status SPECIAL_LW_CATCH
static bool oil_fighter(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && ult_vl(w, e, "param_absorber", "radius") > 0.0F;
}

static s32 magnet_status(World *w, const Entity *e, const char *which)
{
    char up[32], nm[96];
    upper(up, ult_char(w, e)->base.name, sizeof up);
    snprintf(nm, sizeof nm, "FIGHTER_%s_STATUS_KIND_SPECIAL_LW%s_%s", up, sm_mii_class(ult_char(w, e)->base.name) == SM_MII_GUNNER ? "3" : "", which);
    bool ok;
    u32 v = ult_lua_cval(nm, &ok);
    return ok ? (s32)v : -1;
}

// The magnet's centre: the node's place (the Trans bone, taken as the top node: its x is the fighter's) plus the offset, z along the facing.
static Vec3 magnet_centre_at(const World *w, const Entity *e, Vec3 at)
{
    f32 sc = ult_fp(w, e, "scale"), lr = (f32)e->posture.facing;
    return v3(at.x + lr * mag(w, e, "phy_magnet_offset_z") * sc + mag(w, e, "phy_magnet_offset_x") * sc,
              at.y + mag(w, e, "phy_magnet_offset_y") * sc, 0.0F);
}

static Vec3 magnet_centre(const World *w, const Entity *e) { return magnet_centre_at(w, e, e->posture.pos); }

// ref: AbsorberModule::set_status(boma, id, ShieldStatus, group): the absorber on (SHIELD_STATUS_NORMAL) or off. The sphere is param_special_lw's phy_magnet_size at the offset from the node.
void ult_absorber_set(World *w, Entity *e, bool on)
{
    Reflector *r = &e->hit.reflect;
    if (!on) {
        r->mode &= (u8)~SM_RFL_ABSORB;
        return;
    }
    if (oil_fighter(w, e)) {   // (the reflector's sphere stays: the absorber's is param_absorber, taken at the test)
        r->mode |= SM_RFL_ABSORB;
        return;
    }
    if (!magnet_fighter(w, e)) return;
    f32 sc = ult_fp(w, e, "scale");
    r->mode = SM_RFL_ABSORB;
    r->keep_owner = 0;
    r->bone = ULT_BONE_TOP;
    r->offset = v3(mag(w, e, "phy_magnet_offset_x"), mag(w, e, "phy_magnet_offset_y"), mag(w, e, "phy_magnet_offset_z"));
    r->radius = mag(w, e, "phy_magnet_size") * sc;
    r->pos = magnet_centre(w, e);
}

// Oil Panic's bucket on an absorb (claim ult.gamewatch.oil-gauge). ref: main 13.0.2 sub_a828f0 (the absorber's catch callback of Mr. Game & Watch, lifted with
// tools/ultimate_lift.py): with the gauge (instance float SPECIAL_LW_GAUGE 0x4C) below 3, the shot's power p adds gauge_up_1 (3) at p >= gauge_threshold_1 (20), gauge_up_0 (2)
// at p >= gauge_threshold_0 (10), else 1, the gauge capped at 3; SPECIAL_LW_ATTACK (0x4D) gains attack_mul x p, at most absorb_power_max x the units added (at least 1); the
// status int OIL_FRAME_<new level> (0x11000007 .. 9) is set to 10 when the level rose, and at 3 the flag CHARGE_MAX (0x200000E0). The lua reads the gauge (a full bucket
// throws the oil at the next down B: SPECIAL_LW_SHOOT) and the attack (the oil's power), and clears both after the throw. The owner's power factor the C++ also applies is
// taken as 1. The catch flag (0x21000011) is raised whatever the gauge.
static void oil_fill(World *w, Entity *vic, Entity *shot, u32 hb)
{
    UltExt *x = ult_ext(vic);
    (void)ult_wk_set_flag(x, 0x21000011u, true);
    f32 g = 0.0F;
    (void)ult_wk_get_float(x, 0x4Cu, &g);
    if (g >= 3.0F) return;
    Entity *f = ult_article_credit_fighter(w, shot);
    f32 p = f ? ult_stale_damage(w, f, &shot->hit.hb[hb % SM_HITBOXES], false) : shot->hit.hb[hb % SM_HITBOXES].damage;
    p *= ult_cart(shot)->power_mul;
    f32 up = p >= ult_vl(w, vic, "param_special_lw", "gauge_threshold_1") ? ult_vl(w, vic, "param_special_lw", "gauge_up_1")
           : p >= ult_vl(w, vic, "param_special_lw", "gauge_threshold_0") ? ult_vl(w, vic, "param_special_lw", "gauge_up_0") : 1.0F;
    f32 ng = g + up < 3.0F ? g + up : 3.0F;
    (void)ult_wk_set_float(x, 0x4Cu, ng);
    f32 units = ng - g > 1.0F ? ng - g : 1.0F, add = ult_vl(w, vic, "param_special_lw", "attack_mul") * p, cap = units * ult_vl(w, vic, "param_special_lw", "absorb_power_max");
    f32 atk = 0.0F;
    (void)ult_wk_get_float(x, 0x4Du, &atk);
    (void)ult_wk_set_float(x, 0x4Du, atk + (add > cap ? cap : add));
    if (ng > g) {
        if (ng >= 3.0F) (void)ult_wk_set_int(x, 0x11000009u, 10);
        else if (ng >= 2.0F) (void)ult_wk_set_int(x, 0x11000008u, 10);
        else if (ng >= 1.0F) (void)ult_wk_set_int(x, 0x11000007u, 10);
    }
    if (ng >= 3.0F) (void)ult_wk_set_flag(x, 0x200000E0u, true);
}

// The weapons against this fighter's absorber, with the reflector's loop (ult_article_detect_reflect): the first hitbox that meets the sphere is eaten.
void ult_absorber_detect(World *w, Entity *vic)
{
    const Reflector *r = &vic->hit.reflect;
    if (!(r->mode & SM_RFL_ABSORB)) return;
    s8 vi = (s8)entity_index(w, vic);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || ult_cart(e)->ended || ult_cart(e)->pending || ult_cart(e)->abs_age) continue;
        if (article_credit(w, i) == vi) continue;   // (its own)
        for (u32 k = 0; k < SM_HITBOXES; k++) {
            Hitbox *hb = &e->hit.hb[k];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || !hitbox_may_hit(hb, vi)) continue;
            Vec3 a0 = hb->state == SM_HB_FIRST && hb->shape != SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev, a1 = hb->pos;
            Vec3 sp = r->pos;
            f32 sr = r->radius;
            if (oil_fighter(w, vic)) {
                f32 sc = ult_fp(w, vic, "scale");
                sp = v3(vic->posture.pos.x + (f32)vic->posture.facing * ult_vl(w, vic, "param_absorber", "offset_z") * sc, vic->posture.pos.y + ult_vl(w, vic, "param_absorber", "offset_y") * sc, 0.0F);
                sr = ult_vl(w, vic, "param_absorber", "radius") * sc;
            }
            if (!hit_test_capsules(a0, a1, hb->radius, sp, sp, sr)) continue;
            if (!article_absorb(w, e, k, vic)) continue;
            hitbox_record_group(&e->hit, hb->group, vi, SM_REC_ABSORB, 0, SM_HIT_RECORDS);
            // the absorber's side: its hit status in this tick
            if (oil_fighter(w, vic)) {   // (the bucket: the lua of the loop takes the catch from FLAG 0x21000011, which the C++ raises; the weapon is gone at once; claim ult.absorber.oil-panic)
                oil_fill(w, vic, e, k);
                break;
            }
            s32 hit = magnet_status(w, vic, "HIT");
            // a weapon from behind turns the fighter round as it is eaten (Ness and Lucas: Fox's shots from behind, facing -1 -> 1 at the HIT's first record,
            // sp_ness_magnet_back / sp_lucas_magnet_back 313; claim ult.absorber.back-turn). Behind: its place of the last record against the fighter's facing
            if (hit >= 0 && ult_lua_has(w, vic, hit) && (e->posture.pos_prev.x - vic->posture.pos.x) * (f32)vic->posture.facing < 0.0F)
                vic->posture.facing = -vic->posture.facing;
            if (hit >= 0 && ult_lua_has(w, vic, hit)) ult_change_status(w, vic, hit);
            break;
        }
    }
}

// ArticleRules.absorb: the heal, kept until the weapon is gone. ref: param_special_lw absorb_power_max caps the absorbed damage (the hit's staled damage, a fresh 1.05 x: the absorbed hits are not
// entered in the queue), recover_mul is the factor (claim ult.absorber.heal; sp_ness_magnet_heal 3.36 = 2 x 1.05 x 1.6, sp_lucas_magnet_heal 4.2 = 2 x 1.05 x 2).
void ult_absorber_rule(World *w, Entity *a, u32 hb, Entity *by)
{
    if (!magnet_fighter(w, by)) return;
    Entity *f = ult_article_credit_fighter(w, a);
    f32 dmg = f ? ult_stale_damage(w, f, &a->hit.hb[hb % SM_HITBOXES], false) : a->hit.hb[hb % SM_HITBOXES].damage;
    dmg *= ult_cart(a)->power_mul;
    f32 cap = mag(w, by, "absorb_power_max");
    if (cap > 0.0F && dmg > cap) dmg = cap;
    ult_art(a)->abs_heal = dmg * mag(w, by, "recover_mul");
}

static void absorbed_gone(World *w, Entity *e, Entity *by)
{
    UltArticle *a = ult_art(e);
    a->ended = 1;
    if (by && a->abs_heal > 0.0F) {
        f32 p = by->fighter.percent - a->abs_heal;
        by->fighter.percent = p < 0.0F ? 0.0F : p;
    }
    a->abs_heal = 0.0F;
}

// The weapon's side, in the late phase of the contact tick: it is the absorber's now and starts to circle.
void ult_absorber_take(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *by = world_entity(w, e->art.by);
    if (!by || !magnet_fighter(w, by)) {   // (Oil Panic keeps nothing: the weapon is gone)
        a->ended = 1;
        return;
    }
    hitbox_clear_all(&e->hit);
    a->speed[0] = a->speed[1] = 0.0F;
    e->art.credit = entity_handle(w, by);
    Vec3 c = magnet_centre(w, by);
    f32 dx = e->posture.pos.x - c.x, dy = e->posture.pos.y - c.y;
    a->abs_rad = sm_sqrtf(dx * dx + dy * dy);
    a->abs_ang = ult_atan2(dy, dx) * (180.0F / ULT_PI);
    a->abs_cx = c.x, a->abs_cy = c.y;
    a->abs_age = 1;
    a->abs_by = (s8)entity_index(w, by);
}

// One tick of the captured weapon (called from its act): nothing else of it moves. Returns true while it is captured.
bool ult_absorber_step(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (!a->abs_age) return false;
    if (a->abs_heal < 0.0F) return ult_pocket_step(w, e);   // (Villager's / Isabelle's Pocket, wave 33e)
    Entity *by = a->abs_by >= 0 && a->abs_by < w->nentities ? &w->entities[a->abs_by] : NULL;
    if (!by || !magnet_fighter(w, by)) {
        absorbed_gone(w, e, NULL);
        return true;
    }
    s32 t = a->abs_age++;   // the ticks since the contact (1 on the first tick after it)
    if ((f32)t > mag(w, by, "time") + 1.0F) {   // (the status' own length is the backstop)
        absorbed_gone(w, e, by);
        return true;
    }
    f32 lr = (f32)by->posture.facing;
    a->abs_ang += mag(w, by, "capture_rot_speed") * lr;
    if ((f32)t > mag(w, by, "capture_speed_disable_frame") + 1.0F) {
        a->abs_rad -= mag(w, by, "capture_speed");
        if (a->abs_rad < 0.0F) {   // (pulled through the centre: gone; Ness's at t = 16 from 0.77, Lucas's at t = 17 from 0.2)
            absorbed_gone(w, e, by);
            return true;
        }
    }
    // (the centre follows a moving absorber at once; in the air the game's item lags it: the Ness magnet in the air, ult.absorber.air-lag, is windowed)
    Vec3 c = magnet_centre(w, by);
    f32 sn, cs;
    ult_sincos(a->abs_ang * (ULT_PI / 180.0F), &sn, &cs);
    e->posture.pos.x = c.x + a->abs_rad * cs;
    e->posture.pos.y = c.y + a->abs_rad * sn;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    return true;
}
