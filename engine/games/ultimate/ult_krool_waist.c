// ult_krool_waist.c — King K. Rool's belly armour: the waist shield (PB-U-KROOL-BELLY; claims ult.krool.waist-*).
//
// The armour is K. Rool's own C++ in main (no lua reads its life): eleven game scripts (the dash attack, the three forward tilts, the up and down smashes, the neutral,
// up and down airs, the side taunts) raise FIGHTER_KROOL_INSTANCE_WORK_ID_FLAG_REQUEST_WAIST_SHIELD_ON and drop it with _OFF (the fall and the aerials' landings drop
// it too); the fighter's frame (vtable slot 13, main+0xC04C20) turns the request into ShieldModule::set_status(0, on / off, FIGHTER_KROOL_SHIELD_GROUP_KIND_WAIST)
// and REQUEST_WAIST_SHIELD_KEEP. The shield is a capsule on the waist joint (ult_krool_waist_contact). The pair filter (main+0xC02E30) marks a box that meets it:
// WAIST_HIT and WAIST_HIT_FRONT, the guard sound se_common_sheildguard instead of the box's hit sound, DamageModule's no-reaction switch and set_damage_mul_2nd
// (param_waist damage_mul 0.5); the hit itself lands on the hurtboxes with half the damage and no reaction. After it the damage handler (slot 72, main+0xC077E0)
// takes the hit's damage off the life (INSTANCE_WORK_ID_FLOAT_WAIST_LIFE, param_waist life 18.01), lights the flash (FLAG_WAIST_HIT_FLASH, INT_WAIST_HIT_FLASH_COUNT 30)
// and the cracks (belly_crack1 at crack_life_1 11.5 or less, crack2 at crack_life_2 6.1, crack3 broken; INT_WAIST_CRACK_COUNT crack_frame 120), and stops both
// fighters at least param_waist hit_stop_frame_min (16) frames, once a raise (FLAG_REQUEST_WAIST_HIT_STOP). A hit that empties the life is the break: both stop
// break_hit_stop_mul (1.8) x the hit's frames, 16 at least, K. Rool turns intangible (HitModule::set_whole(2)) and the next frame out of the stop the frame refills the life and requests
// SHIELD_BREAK_FLY (the shield-break stun, the crack kept: FLAG_REQUEST_WAIST_CRACK_KEEP). Each frame (slot 10, main+0xC04500) counts the frames under a full life; every 30th outside a stop
// adds life_recover (0.08: 0.16 a second, about two minutes from empty). The next frame's slot 13 clears the hit's marks and the multiplier.
// ref: main+0xC04290 (slot 7, the start), +0xC04500 (slot 10), +0xC04710 / +0xC04AF0 (the cracks), +0xC04C20 (slot 13), +0xC055F0 (the life's loss), +0xC067C0 (slot 43,
//      a status change), +0xC077E0 (slot 72), +0xC02E30 (the pair filter)
// Not modelled (divergence ult.krool.waist-left): the flash's colour (ColorBlendModule), the break's critical zoom (param_waist_break), the guard mark effect, the facial
// expression; the item / weapon attackers' plain-stop exceptions of slot 72 (attack data +0xC5 / +0xC6, unread) and the attack-data flag (+0x70 of slot 0) that skips the
// filter; Belly Armor's own life costs (damage_mul_special_lw 0: they cost nothing in 13.0.2).
#include <string.h>

#include "ult_acmd.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_krool_waist.h"
#include "ult_sound.h"
#include "ult_status.h"
#include "ult_work.h"

enum {
    KF_HIT_FLASH = 0x200000E3, KF_WAIST_HIT = 0x200000E4, KF_WAIST_HIT_FRONT = 0x200000E5, KF_REQ_ON = 0x200000E6, KF_REQ_OFF = 0x200000E7, KF_KEEP = 0x200000E8,
    KF_CRACK_KEEP = 0x200000E9, KF_HIT_STOP = 0x200000EA,
    KFL_LIFE = 0x4D, KFL_GUARD_MARK_SCALE = 0x4E,
    KI_FLASH_COUNT = 0x100000C1, KI_LIFE_COUNT = 0x100000C2, KI_CRACK_COUNT = 0x100000C3,
    KI_BREAK_STOP = 0x100000C8,   // (the engine's own, past INT_TERM: the break's stop is running; its attacker's entity + 1)
    KFL_DAMAGE_MUL_2ND = 111,   // (DamageModule::set_damage_mul_2nd's instance float: ult_lua_nat.c, armor_damage_mul in ult_damage.c)
    UST_SHIELD_BREAK_FLY = 92, UST_FURAFURA_END = 97, UST_DEAD_ = 181, UST_STANDBY_ = 470, UST_SPECIAL_LW_ = 479,
};
#define ULT_KIND_KROOL 64   // kUltKindNames[64]
#define SE_GUARD 0x1597cd7dd6ull          // se_common_sheildguard (sic)
#define SND_SCRIPT_BREAK 0x10412c2da3ull  // sound_waistbreak (ANIMCMD_SOUND)

static bool flag(const UltExt *x, u32 id) { bool b = false; return ult_wk_get_flag(x, id, &b) && b; }
static f32 flt(const UltExt *x, u32 id) { f32 v = 0.0F; (void)ult_wk_get_float(x, id, &v); return v; }
static s32 wint(const UltExt *x, u32 id) { s32 v = 0; (void)ult_wk_get_int(x, id, &v); return v; }
static f32 wp(const World *w, const Entity *e, const char *name) { return ult_vl(w, e, "param_waist", name); }
static void vis(World *w, Entity *e, const char *option) { ult_vis_set_int64(w, e, ult_hash40("belly"), ult_hash40(option)); }

bool ult_krool_is(const World *w, const Entity *e)
{
    return e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && ult_char(w, e)->base.kind == ULT_KIND_KROOL;
}

// ref: main+0xC04AF0: the crack the life shows (none above crack_life_1)
static void crack_by_life(World *w, Entity *e)
{
    const f32 life = flt(ult_cext(e), KFL_LIFE);
    if (life <= 0.0F) vis(w, e, "belly_crack3");
    else if (life <= wp(w, e, "crack_life_2")) vis(w, e, "belly_crack2");
    else if (life <= wp(w, e, "crack_life_1")) vis(w, e, "belly_crack1");
}

// ref: main+0xC04710: the cracks each frame: kept broken through the shield-break statuses, mended over FURAFURA_END's motion (frames 1 / 17 / 33 of param_waist's
// three unnamed rows), else shown while the life is under crack_life_1 or for crack_frame frames after a hit
static void cracks(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const s32 st = x->status;
    if (flag(x, KF_CRACK_KEEP) && ((st >= UST_SHIELD_BREAK_FLY && st < UST_SHIELD_BREAK_FLY + 5) || st == UST_FURAFURA_END)) {
        if (st != UST_FURAFURA_END) { vis(w, e, "belly_crack3"); return; }
        const f32 f = x->frame;
        vis(w, e, f >= wp(w, e, "0x1b0176f42a") ? "belly_hide" : f >= wp(w, e, "0x1b7671c4bc") ? "belly_crack1" : f >= wp(w, e, "0x1bef789506") ? "belly_crack2" : "belly_crack3");
        return;
    }
    (void)ult_wk_set_flag(x, KF_CRACK_KEEP, false);
    const s32 n = wint(x, KI_CRACK_COUNT);
    if (n >= 1) {
        (void)ult_wk_set_int(x, KI_CRACK_COUNT, n - 1);
        crack_by_life(w, e);
    } else if (flt(x, KFL_LIFE) >= wp(w, e, "crack_life_1")) {
        vis(w, e, "belly_hide");
    } else {
        crack_by_life(w, e);
    }
}

// ref: main+0xC04290 (slot 7): the life full, the guard mark's scale, the marks and the shield's flags off
void ult_krool_waist_reset(World *w, Entity *e)
{
    if (!ult_krool_is(w, e)) return;
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_float(x, KFL_LIFE, wp(w, e, "life"));
    (void)ult_wk_set_float(x, KFL_GUARD_MARK_SCALE, wp(w, e, "guard_mark_effect_scale"));
    static const u32 kOff[] = { KF_HIT_FLASH, KF_WAIST_HIT, KF_KEEP, KF_CRACK_KEEP, KF_HIT_STOP };
    for (u32 i = 0; i < sizeof kOff / sizeof *kOff; i++) (void)ult_wk_set_flag(x, kOff[i], false);
    (void)ult_wk_set_int(x, KI_CRACK_COUNT, 0);
}

void ult_krool_waist_frame(World *w, Entity *e)
{
    if (!ult_krool_is(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->status == UST_STANDBY_) { ult_krool_waist_reset(w, e); return; }   // (a new stock: slot 7 again)
    // the break's stop (StopModule::set_hit_stop_frame(n, false) on both, where the belly's other stops pass true) shows n - 1 on the hit's record like the others and ends a
    // record sooner: its count goes 2 -> 0 (sp_krool_belly_break 426 / 427, both fighters; claim ult.krool.waist-break)
    const s32 brk = wint(x, KI_BREAK_STOP);
    if (brk) {
        if (x->stop_damage == 2) {
            x->stop_damage = 1;
            if (brk - 1 < w->nentities && w->entities[brk - 1].kind == SM_KIND_FIGHTER && ult_ext(&w->entities[brk - 1])->stop_hit == 2) ult_ext(&w->entities[brk - 1])->stop_hit = 1;
        }
        if (x->stop_damage <= 1) (void)ult_wk_set_int(x, KI_BREAK_STOP, 0);
    }
    const bool stop = x->stop_damage > 0 || x->stop_hit > 0;   // (StopModule::is_stop: the hit stop this frame steps through)
    const f32 life_max = wp(w, e, "life");
    // slot 10 (main+0xC04500): the recovery, life_recover once every 30 frames under full (INT_WAIST_LIFE_COUNT counts them, a nonzero multiple of 30), not in a stop
    f32 life = flt(x, KFL_LIFE);
    if (life >= life_max) {
        (void)ult_wk_set_int(x, KI_LIFE_COUNT, 0);
    } else {
        const s32 n = wint(x, KI_LIFE_COUNT);
        if (n != 0 && n % 30 == 0 && life > 0.0F && !stop) {
            life += wp(w, e, "life_recover");
            (void)ult_wk_set_float(x, KFL_LIFE, life > life_max ? life_max : life);
        }
        (void)ult_wk_set_int(x, KI_LIFE_COUNT, wint(x, KI_LIFE_COUNT) + 1);
    }
    cracks(w, e);
    if (flag(x, KF_HIT_FLASH) && wint(x, KI_FLASH_COUNT) >= 1) (void)ult_wk_set_int(x, KI_FLASH_COUNT, wint(x, KI_FLASH_COUNT) - 1);
    // slot 13 (main+0xC04C20): the last hit's marks and multiplier off, the break, the flash's end, the shield's requests
    if (flag(x, KF_WAIST_HIT)) {
        (void)ult_wk_set_flag(x, KF_WAIST_HIT, false);
        (void)ult_wk_set_flag(x, KF_WAIST_HIT_FRONT, false);
        (void)ult_wk_set_float(x, KFL_DAMAGE_MUL_2ND, 1.0F);
    }
    if (!stop && flt(x, KFL_LIFE) <= 0.0F && x->status != UST_DEAD_ && x->status != UST_STANDBY_) {
        (void)ult_wk_set_float(x, KFL_LIFE, life_max);
        (void)ult_wk_set_flag(x, KF_CRACK_KEEP, true);
        ult_request_status(e, UST_SHIELD_BREAK_FLY);
    }
    if (flag(x, KF_HIT_FLASH) && wint(x, KI_FLASH_COUNT) < 1) (void)ult_wk_set_flag(x, KF_HIT_FLASH, false);
    if (flag(x, KF_REQ_ON)) {
        (void)ult_wk_set_flag(x, KF_HIT_STOP, false);
        (void)ult_wk_set_flag(x, KF_REQ_ON, false);
        (void)ult_wk_set_flag(x, KF_KEEP, true);
    }
    if (flag(x, KF_REQ_OFF)) {
        (void)ult_wk_set_flag(x, KF_HIT_STOP, false);
        (void)ult_wk_set_flag(x, KF_REQ_OFF, false);
        (void)ult_wk_set_flag(x, KF_KEEP, false);
    }
}

// ref: main+0xC067C0 (slot 43): the raise's stop mark goes; a raise requested in the frame the status changes is dropped
void ult_krool_waist_status_change(World *w, Entity *e)
{
    if (!ult_krool_is(w, e)) return;
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_flag(x, KF_HIT_STOP, false);
    cracks(w, e);
    if (flag(x, KF_REQ_ON)) {
        (void)ult_wk_set_flag(x, KF_REQ_ON, false);
        (void)ult_wk_set_flag(x, KF_KEEP, false);
    }
}

// ref: main+0xC02E30, the pair filter: the shield is up (REQUEST_WAIST_SHIELD_KEEP), K. Rool is not in Belly Armor (its counter shield takes the pair there) and the box
// meets the capsule
bool ult_krool_waist_take(World *w, Entity *e, Entity *atk, s8 hitbox)
{
    if (!ult_krool_is(w, e) || !atk || hitbox < 0 || hitbox >= SM_HITBOXES) return false;
    UltExt *x = ult_ext(e);
    if (!flag(x, KF_KEEP) || x->status == UST_SPECIAL_LW_) return false;
    if (!ult_krool_waist_contact(w, atk, &atk->hit.hb[hitbox], e)) return false;
    if (!flag(x, KF_WAIST_HIT_FRONT)) {
        u32 ev[USE_NARGS] = { (u32)SE_GUARD, (u32)(SE_GUARD >> 32) & 0xFF, USE_F_LUA, 0, 0 };
        sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
    }
    (void)ult_wk_set_flag(x, KF_WAIST_HIT, true);
    (void)ult_wk_set_flag(x, KF_WAIST_HIT_FRONT, true);
    (void)ult_wk_set_float(x, KFL_DAMAGE_MUL_2ND, wp(w, e, "damage_mul"));
    return true;
}

// ref: main+0xC055F0: the life loses `damage`; the flash; the crack (crack3 and sound_waistbreak when it runs out)
static void life_loss(World *w, Entity *e, f32 damage)
{
    UltExt *x = ult_ext(e);
    const f32 before = flt(x, KFL_LIFE), after = before - damage;
    (void)ult_wk_set_float(x, KFL_LIFE, after > 0.0F ? after : 0.0F);
    (void)ult_wk_set_flag(x, KF_HIT_FLASH, true);
    (void)ult_wk_set_int(x, KI_FLASH_COUNT, 30);
    if (after <= 0.0F) {
        ult_call_script_single_cat(w, e, ULT_CAT_SOUND, SND_SCRIPT_BREAK);
        vis(w, e, "belly_crack3");
    } else if (after <= wp(w, e, "crack_life_1")) {
        crack_by_life(w, e);
    }
    (void)ult_wk_set_int(x, KI_CRACK_COUNT, (s32)wp(w, e, "crack_frame"));
}

// ref: main+0xC077E0 (slot 72): the marked hit's loss, then the stop of both: the break's (break_hit_stop_mul x the hit's, hit_stop_frame_min at least; K. Rool
// intangible) or, once a raise, the belly's (the hit's, hit_stop_frame_min at least)
s32 ult_krool_waist_hit(World *w, Entity *e, Entity *atk, f32 damage, s32 plain_stop)
{
    UltExt *x = ult_ext(e);
    if (!flag(x, KF_WAIST_HIT_FRONT)) return 0;
    (void)ult_wk_set_flag(x, KF_WAIST_HIT_FRONT, false);
    life_loss(w, e, damage);
    const s32 smin = (s32)wp(w, e, "hit_stop_frame_min");
    if (flt(x, KFL_LIFE) <= 0.0F) {
        const s32 n = (s32)(wp(w, e, "break_hit_stop_mul") * (f32)plain_stop);
        e->hit.body.state = (u8)(SM_HURT_NORMAL + 2);   // (HitModule::set_whole(HIT_STATUS_XLU): until the shield-break status sets its own)
        x->whole_lua = 1;
        (void)ult_wk_set_int(x, KI_BREAK_STOP, atk ? (s32)(atk - w->entities) + 1 : w->nentities + 1);
        return n > smin ? n : smin;
    }
    if (flag(x, KF_HIT_STOP)) return 0;
    (void)ult_wk_set_flag(x, KF_HIT_STOP, true);
    return plain_stop > smin ? plain_stop : smin;
}
