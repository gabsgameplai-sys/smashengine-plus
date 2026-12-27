// melee_ft_sheik.c — Sheik's needles (neutral B): the charge, the stored count, the throw on the
// ground and in the air, and the thrown needle item.
//
// ref: melee src/melee/ft/kinds/ftSeak/ftseakspecialn.c (the states and shootNeedles), ftseak.c
// (the motion state table, Init_OnLoad, the damage callback ftSk_Init_80110198);
// src/melee/it/kinds/itseakneedlethrown.c (the needle), itseakneedleheld.c (the held needles: a
// presentation item, only its serial is taken).
//
// The transformation to Zelda (down B) is melee_ft_zelda.c's. Not here yet: the chain (side B,
// ftseakspecials.c / itseakchain.c) and vanish (up B, ftseakspecialhi.c / itseakvanish.c): they do
// nothing when input.
#include <stdio.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define PAD_B (1u << 9)
#define PAD_R (1u << 5)
#define PAD_L (1u << 6)
#define PAD_LR (1u << 31)

// ItemKind (it/forward.h)
enum { IT_SEAK_NEEDLE_THROW = 79, IT_SEAK_NEEDLE_HELD = 80 };

// ftSeak_MotionState (ftSeak/forward.h); the submotions of the needle states are in the same order
enum {
    MS_NSTART = 341, MS_NLOOP, MS_NCANCEL, MS_NEND, MS_AIRNSTART, MS_AIRNLOOP, MS_AIRNCANCEL, MS_AIRNEND,
    MS_SEAK_COUNT = 365,
};
enum { SM_BASE = 295 };
enum { MOVE_SPECIALN = 18 };

// Fighter.u.sk (in sm.inst): x0 the needles stored or charged, x4 the held needles item (a flag
// here: it is presentation). Kirby with Sheik's hat (ref: ftKirby/ftkirbyspecialseak.c) keeps them in u.kb.xB4 / xB8 (his
// copy variables), runs the same states under his own motion ids (ftKb_MS_SkSpecialNStart.. 467..474, Sheik's order) and
// reads his attribute block (specialn_sk_*: Sheik's x0..x10 at +0x290)
static bool kb_sk(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static s32 *u_count(const World *w, Entity *e) { return kb_sk(w, e) ? &melee_kb_copy_vars(e)->sk.count : (s32 *)(void *)&e->sm.inst[0]; }
static s32 *u_held(const World *w, Entity *e) { return kb_sk(w, e) ? &melee_kb_copy_vars(e)->sk.held : (s32 *)(void *)&e->sm.inst[4]; }
#define U_COUNT(w, e) (*u_count((w), (e)))
#define U_HELD(w, e) (*u_held((w), (e)))
enum { KB_MS_SKSTART = 467, KB_SK_DELTA = KB_MS_SKSTART - MS_NSTART };
// a needle state's id as Kirby's when he is the one
static s32 sk_ms(const World *w, const Entity *e, s32 ms)
{
    return kb_sk(w, e) && ms >= MS_NSTART && ms <= MS_AIRNEND ? ms + KB_SK_DELTA : ms;
}
// mv.sk.specialn: x0 End's frame count, x4 a needle is due, x8 the loop's frame count
enum { MV_N_FRAME = 0x0, MV_N_SHOOT = 0x4, MV_N_LOOP = 0x8 };

// callback ids (MCB_SPECIAL..)
enum { CB_DAMAGED = MCB_SPECIAL, CB_SHOOT };

#define DA(w, e, f) _ftSeakAttributes_##f(melee_special_attr((w), (e)) + (kb_sk((w), (e)) ? 0x290 : 0))

static void change(World *w, Entity *e, s32 msid)
{
    melee_change_motion(w, e, sk_ms(w, e, msid), MF_NONE, 0.0F, 1.0F, 0.0F);
}

// Fighter_SetDamageCallback(gobj, ftSk_Init_80110198): take_dmg_cb (and death2_cb)
static void set_damage_cb(Entity *e) { H(e)->cb_take_dmg = CB_DAMAGED; }

// ref: ft_081B.c:ft_80082708 (ground, may run off): false when the fighter left the floor
static bool coll_ground(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
// ref: ft_081B.c:ft_80081D0C (air, platforms landable, no ledge)
static bool coll_air(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }

// the air states' end: Fall, or FallSpecial when the attributes give a landing lag
static void air_end(World *w, Entity *e, bool allow)
{
    if (DA(w, e, x10) == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, allow, 1.0F, DA(w, e, x10));
}

// --- the thrown needle (ref: itseakneedlethrown.c) ---------------------------------------------------

// itSeakNeedleThrown_ItemVars from xDD4: spin, x speed, fall floor, gravity, last position, the
// model's tilt, the line it stuck to, and two tilt angles
enum { NV_SPIN = 0x0, NV_VX = 0x4, NV_MINVY = 0x8, NV_GRAV = 0xC, NV_PREV = 0x10, NV_ROT = 0x1C, NV_LINE = 0x20,
       NV_ANG = 0x24, NV_ANG_PREV = 0x28 };
#define NVF(it, off) (*(f32 *)&melee_item(it)->vars[(off)])
#define NVI(it, off) (*(s32 *)&melee_item(it)->vars[(off)])
#define NVV(it, off) (*(Vec3 *)&melee_item(it)->vars[(off)])

static const f32 kDropMinVy[8] = { -2.0f, -2.1f, -2.2f, -2.3f, -2.4f, -2.5f, -2.6f, -2.7f };        // it_803F6FA0
static const f32 kDropGrav[8] = { -0.1f, -0.12f, -0.14f, -0.18f, -0.2f, -0.22f, -0.24f, -0.26f };  // it_803F6FC0
static const f32 kDropSpin[8] = { 0.20943952f, 0.2443461f, 0.27925268f, 0.31415927f,
                                  0.34906584f, 0.38397244f, 0.41887903f, 0.4537856f };              // it_803F6FE0
static const f32 kBounceVx[8] = { 0.0f, 0.2f, 0.4f, 0.6f, 0.8f, 1.0f, 1.2f, 1.4f };               // it_803F7000
static const f32 kBounceMinVy[8] = { -2.0f, -2.1f, -2.2f, -2.3f, -2.4f, -2.5f, -2.6f, -2.7f };     // it_803F7020
static const f32 kBounceGrav[8] = { -0.1f, -0.12f, -0.14f, -0.18f, -0.2f, -0.22f, -0.24f, -0.26f }; // it_803F7040
static const f32 kBounceSpin[8] = { 0.5235988f, 0.61086524f, 0.6981317f, 0.7853982f,
                                    0.87266463f, 0.9599311f, 1.0471976f, 1.134464f };              // it_803F7060

static const u8 *needle_attr(const World *w, const Entity *it) { return melee_item_special(w, it); }
static f32 attr_life(const World *w, const Entity *it) { const u8 *a = needle_attr(w, it); return a ? itSeakNeedleThrownAttributes_x0(a) : 30.0F; }
static f32 attr_life2(const World *w, const Entity *it) { const u8 *a = needle_attr(w, it); return a ? itSeakNeedleThrownAttributes_x4(a) : 120.0F; }
static f32 attr_speed(const World *w, const Entity *it) { const u8 *a = needle_attr(w, it); return a ? itSeakNeedleThrownAttributes_x8(a) : 4.0F; }

static u32 draw(World *w, Entity *it, const char *purpose, u32 range)
{
    return rng_gameplay(w, entity_index(w, it), purpose, range);
}

// it_80275158: both life timers
static void set_life(World *w, Entity *it, f32 t)
{
    melee_item_set_lifetime(w, it, t);
}

static f32 sign_draw(World *w, Entity *it, const char *purpose) { return draw(w, it, purpose, 2) == 0 ? 1.0F : -1.0F; }

// ABS(it_803F7020[HSD_Randi(8)]): the macro evaluates its argument twice, so two draws, the first
// for the sign test and the second for the value
static f32 abs_draw(World *w, Entity *it, const char *purpose)
{
    f32 t = kBounceMinVy[draw(w, it, purpose, 8)];
    f32 v = kBounceMinVy[draw(w, it, purpose, 8)];
    return t < 0.0F ? -v : v;
}

// itSeakNeedleThrown_SetupBounce (the draws in the game's order: sign, spin, sign, x speed, floor, gravity)
static void setup_bounce(World *w, Entity *it, const char *purpose)
{
    f32 s = sign_draw(w, it, purpose);
    NVF(it, NV_SPIN) = kBounceSpin[draw(w, it, purpose, 8)] * s;
    s = sign_draw(w, it, purpose);
    NVF(it, NV_VX) = kBounceVx[draw(w, it, purpose, 8)] * s;
    NVF(it, NV_MINVY) = kBounceMinVy[draw(w, it, purpose, 8)];
    NVF(it, NV_GRAV) = kBounceGrav[draw(w, it, purpose, 8)];
}

// ref: it_802AFD8C + it_802AFEA8 (mode 0 it_802AFF08: thrown; mode 1 it_802B00F4: dropped)
static void needle_spawn(World *w, Entity *owner, Vec3 pos, bool dropped)
{
    // (Kirby's: It_Kind_Kirby_SeakNeedleThrow from his hat file, the same item code)
    MeleeItemSpawn s = { kb_sk(w, owner) ? IT_KIRBY_SEAKNEEDLETHROW : IT_SEAK_NEEDLE_THROW, owner, pos, FACING(owner), -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return;
    MeleeItem *m = melee_item(it);
    set_life(w, it, attr_life(w, it));
    NVI(it, NV_LINE) = -1;
    NVF(it, NV_ANG) = NVF(it, NV_ANG_PREV) = 0.0F;
    NVV(it, NV_PREV) = it->posture.pos;
    Vec3 *v = &it->kin.ch[KIN_SELF];
    if (!dropped) {
        melee_item_set_state(w, it, 0);
        set_life(w, it, attr_life(w, it));
        f32 f = owner->situation == SM_AIR ? 2.3561945F : 1.5707964F;
        f32 a = m->facing * f + 1.5707964F;
        NVF(it, NV_ROT) = a;
        f32 sp = attr_speed(w, it);
        v->x = -sp * melee_cosf(a);
        v->y = sp * melee_sinf(a);
        v->z = 0.0F;
        NVV(it, NV_PREV) = v3(it->posture.pos.x - 3.0F * v->x, it->posture.pos.y - 3.0F * v->y, 0.0F);
    } else {
        melee_item_set_state(w, it, 1);
        set_life(w, it, attr_life(w, it));
        *v = v3(0.0F, 0.0F, 0.0F);
        // itSeakNeedleThrown_SetupDrop
        NVF(it, NV_SPIN) = kDropSpin[draw(w, it, "needle_drop", 8)] * sign_draw(w, it, "needle_drop");
        NVF(it, NV_VX) = 0.0F;
        NVF(it, NV_MINVY) = kDropMinVy[draw(w, it, "needle_drop", 8)];
        NVF(it, NV_GRAV) = kDropGrav[draw(w, it, "needle_drop", 8)];
    }
}

// it_80273130: the life timer (true: the item goes)
static bool life_step(Entity *it)
{
    return article_tick_life(it);
}

static bool needle_anim_life(World *w, Entity *it)
{
    (void)w;
    NVV(it, NV_PREV) = it->posture.pos;
    return life_step(it);
}
static bool needle_anim_timer(World *w, Entity *it) { (void)w; return life_step(it); }
static bool needle_anim_bounce(World *w, Entity *it)
{
    (void)w;
    NVV(it, NV_PREV) = it->posture.pos;
    return false;
}

// states 1 and 4: falling with the drawn x speed, gravity and floor
static void needle_phys_fall(World *w, Entity *it)
{
    (void)w;
    Vec3 *v = &it->kin.ch[KIN_SELF];
    v->x = NVF(it, NV_VX);
    v->y += NVF(it, NV_GRAV);
    if (v->y < NVF(it, NV_MINVY)) v->y = NVF(it, NV_MINVY);
}
static void needle_phys_stop(World *w, Entity *it)
{
    (void)w;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
}

// itSeakNeedleThrown_CheckGroundHit: the move from the last position crossed a stage line; the
// needle is put on it (a static line gives no speed: mpGetSpeed)
static bool ground_hit(World *w, Entity *it)
{
    Vec3 p = NVV(it, NV_PREV);
    Vec2 q;
    s32 line = -1;
    if (!melee_item_map_segment(w, (Vec2){ p.x, p.y }, (Vec2){ it->posture.pos.x, it->posture.pos.y }, &q, &line))
        return false;
    it->posture.pos.x = q.x;
    it->posture.pos.y = q.y;
    NVI(it, NV_LINE) = line;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    return true;
}

static void to_bounce(World *w, Entity *it, const char *purpose)
{
    it->situation = SM_AIR;   // it_802762BC
    setup_bounce(w, it, purpose);
    melee_item_set_state(w, it, 4);
}

static bool needle_coll_flying(World *w, Entity *it)
{
    if (!ground_hit(w, it)) return false;
    if (draw(w, it, "needle_land", 5) < 3) {   // stuck
        it->situation = SM_AIR;
        it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        set_life(w, it, attr_life2(w, it));
        melee_item_set_state(w, it, 2);
    } else {                                   // bounced off
        set_life(w, it, attr_life2(w, it));
        it->kin.ch[KIN_SELF].y = abs_draw(w, it, "needle_land");
        to_bounce(w, it, "needle_land");
    }
    return false;
}

static bool needle_coll_dropped(World *w, Entity *it)
{
    if (!ground_hit(w, it)) return false;
    set_life(w, it, attr_life2(w, it));
    it->kin.ch[KIN_SELF].y = sm_absf(it->kin.ch[KIN_SELF].y);
    to_bounce(w, it, "needle_drop_land");
    return false;
}

static bool needle_coll_stuck(World *w, Entity *it)
{
    (void)w;
    it->situation = SM_AIR;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    return false;
}

static bool needle_coll_bouncing(World *w, Entity *it)
{
    if (!ground_hit(w, it)) return false;
    set_life(w, it, attr_life2(w, it));
    melee_item_set_state(w, it, 2);
    it->situation = SM_AIR;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    return false;
}

// it_2725_Logic109_DmgDealt / Clanked / HitShield: one in three bounces off (hitbox 0 off), the
// rest go
static bool needle_glance(World *w, Entity *it, const char *purpose)
{
    if (draw(w, it, purpose, 3) != 0) return true;
    melee_item_hitbox_off(it, 0);
    set_life(w, it, attr_life2(w, it));
    it->kin.ch[KIN_SELF] = v3(0.0F, abs_draw(w, it, purpose), 0.0F);
    to_bounce(w, it, purpose);
    return false;
}
static bool needle_dmg_dealt(World *w, Entity *it) { return needle_glance(w, it, "needle_hit"); }
static bool needle_clanked(World *w, Entity *it) { return needle_glance(w, it, "needle_clank"); }
static bool needle_hit_shield(World *w, Entity *it) { return needle_glance(w, it, "needle_shield"); }
static bool needle_dmg_received(World *w, Entity *it) { return needle_glance(w, it, "needle_dmg"); }   // it_2725_Logic109_DmgReceived

// it_2725_Logic109_Reflected: back the way it came, at full speed, its life restarted
static bool needle_reflected(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    Vec3 *prev = &NVV(it, NV_PREV);
    f32 dx = it->posture.pos.x - prev->x, dy = it->posture.pos.y - prev->y;
    *prev = v3(it->posture.pos.x + dx, it->posture.pos.y + dy, 0.0F);
    f32 a = melee_atan2f(it->posture.pos.y - prev->y, it->posture.pos.x - prev->x);
    f32 sp = attr_speed(w, it);
    it->kin.ch[KIN_SELF].x = sp * melee_cosf(a);
    it->kin.ch[KIN_SELF].y = sp * melee_sinf(a);
    it->art.life = m->halflife;
    return false;
}

// it_2725_Logic109_ShieldBounced: mirrored off the shield
static bool needle_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &it->kin.ch[KIN_SELF];
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);   // lbVector_Mirror
    v->x -= d * n.x;
    v->y -= d * n.y;
    v->z -= d * n.z;
    m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    return false;
}

static const MeleeItemState kNeedleStates[] = {
    { needle_anim_life, NULL, needle_coll_flying },          // 0 thrown
    { needle_anim_life, needle_phys_fall, needle_coll_dropped },   // 1 dropped
    { needle_anim_life, NULL, needle_coll_stuck },           // 2 stuck in the floor
    { needle_anim_timer, needle_phys_stop, NULL },           // 3
    { needle_anim_bounce, needle_phys_fall, needle_coll_bouncing },   // 4 bouncing off
};
static const MeleeItemDef kNeedleThrown = {
    .kind = IT_SEAK_NEEDLE_THROW, .name = "seak_needlethrow", .states = kNeedleStates, .nstates = 5,
    .dmg_dealt = needle_dmg_dealt, .reflected = needle_reflected, .clanked = needle_clanked,
    .shield_bounced = needle_shield_bounced, .hit_shield = needle_hit_shield, .dmg_received = needle_dmg_received,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};
static const MeleeItemDef kNeedleHeld = { .kind = IT_SEAK_NEEDLE_HELD, .name = "seak_needleheld", .cosmetic = true };

// --- the fighter's side (ref: ftseakspecialn.c) -------------------------------------------------------

static const f32 kNeedleY[9] = { -1, -0.75f, -0.5f, -0.25f, 0, +0.25f, +0.5f, +0.75f, +1 };   // needleYPosScale

// ref: shootNeedles (accessory4_cb): one needle when the animation says so (Kirby's: fn_80106DB0, the same)
static void shoot(World *w, Entity *e)
{
    if (!MV_I(e, MV_N_SHOOT)) return;
    MV_I(e, MV_N_SHOOT) = 0;
    if (U_COUNT(w, e) <= 0) return;
    Vec3 pos = e->posture.pos;
    f32 sc = 1.0F;   // Fighter.x34_scale.y: the player's model scale (Player_GetModelScale), 1 here
    if (e->situation == SM_GROUND) {
        pos.x += sc * (DA(w, e, x0) * FACING(e));
        u32 r = rng_gameplay(w, entity_index(w, e), kb_sk(w, e) ? "needle_y_kb" : "needle_y", 9);
        pos.y += sc * (DA(w, e, x4) + kNeedleY[r]);
    } else {
        pos.x += sc * (DA(w, e, x8) * FACING(e));
        u32 r = rng_gameplay(w, entity_index(w, e), kb_sk(w, e) ? "needle_y_kb" : "needle_y", 9);
        pos.y += sc * (2.0F * kNeedleY[r] + DA(w, e, xC));
    }
    pos.z = 0.0F;
    needle_spawn(w, e, pos, false);
    U_COUNT(w, e)--;
}

// ref: ftSk_SpecialN_80111FBC (ftSk_Init_80110198, take_dmg_cb): hit while holding them, the
// stored needles drop; the count is gone either way
static void damaged(World *w, Entity *e)
{
    if (U_HELD(w, e)) {
        U_HELD(w, e) = 0;
        while (U_COUNT(w, e) != 0) {
            Vec3 pos = e->posture.pos;
            pos.y += 1.0F * (e->situation == SM_GROUND ? DA(w, e, x4) : DA(w, e, xC));
            pos.z = 0.0F;
            needle_spawn(w, e, pos, true);
            U_COUNT(w, e)--;
        }
        if (H(e)->cb_take_dmg == CB_DAMAGED) H(e)->cb_take_dmg = MCB_NONE;   // ftSk_SpecialN_801120D4
    }
    U_COUNT(w, e) = 0;
    melee_chain_damaged(w, e);   // ftSk_Init_80110198's second half: ftSk_SpecialS_CheckAndDestroyChain
}

static void n_enter_at(World *w, Entity *e, s32 msid)
{
    change(w, e, msid);
    H(e)->throw_flags &= ~1;   // throw_flags_b0
    for (int i = 0; i < 4; i++) e->sm.script_flags[i] = 0;
    MV_I(e, MV_N_FRAME) = 0;
    if (U_COUNT(w, e) == 0) U_COUNT(w, e) = 1;
    MV_I(e, MV_N_SHOOT) = 0;
    MV_I(e, MV_N_LOOP) = 0;
    set_damage_cb(e);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}
static void n_enter(World *w, Entity *e) { n_enter_at(w, e, MS_NSTART); }
static void air_n_enter(World *w, Entity *e) { n_enter_at(w, e, MS_AIRNSTART); }

// Start's end: the held needles appear (their serial is taken) and the charge loops
static void start_anim(World *w, Entity *e, s32 loop)
{
    if (melee_anim_remaining(e)) return;
    MeleeItemSpawn s = { kb_sk(w, e) ? IT_KIRBY_SEAKNEEDLEHELD : IT_SEAK_NEEDLE_HELD, e, e->posture.pos, FACING(e), -1, false };
    melee_item_spawn(w, &s);   // it_802B19AC: presentation only
    U_HELD(w, e) = 1;
    change(w, e, loop);
    set_damage_cb(e);
}
static void nstart_anim(World *w, Entity *e) { start_anim(w, e, MS_NLOOP); }
static void airnstart_anim(World *w, Entity *e) { start_anim(w, e, MS_AIRNLOOP); }

// Sheik_ChargeNeedlesIncrementer: a needle each time the loop comes round, 6 at most
static void loop_anim(World *w, Entity *e)
{
    MV_I(e, MV_N_LOOP)++;
    if (X(e)->anim_frame == 0.0F) {
        U_COUNT(w, e)++;
        MV_I(e, MV_N_LOOP) = 0;
        if (U_COUNT(w, e) > 6) {
            U_COUNT(w, e) = 6;
            MV_I(e, MV_N_LOOP) = 100;
            melee_gfx_colanim(w, e, kb_sk(w, e) ? 87 : 86, 0);   // ftCo_800BFFD0(fp, 86, 0): fully charged, she flashes (Kirby: 87)
        }
    }
}

// doIasa: B let go throws, a shield button stores
static void loop_iasa(World *w, Entity *e, s32 end, s32 cancel)
{
    if (!(IN(e)->held[0] & PAD_B)) {
        MV_I(e, MV_N_FRAME) = 0;
        change(w, e, end);
        set_damage_cb(e);
        H(e)->cb_accessory4 = CB_SHOOT;
    } else if (IN(e)->pressed & PAD_LR) {   // HSD_PAD_LR: the digital L/R or an analog press past the deadzone
        change(w, e, cancel);
        set_damage_cb(e);
    }
}
static void nloop_iasa(World *w, Entity *e) { loop_iasa(w, e, MS_NEND, MS_NCANCEL); }
static void airnloop_iasa(World *w, Entity *e) { loop_iasa(w, e, MS_AIRNEND, MS_AIRNCANCEL); }

static void ncancel_anim(World *w, Entity *e)
{
    U_HELD(w, e) = 0;
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void airncancel_anim(World *w, Entity *e)
{
    U_HELD(w, e) = 0;
    if (!melee_anim_remaining(e)) air_end(w, e, true);
}

// End: a needle due on frames 2, 5, 8, 11, 14 and 17 (shot by accessory4_cb)
static void end_count(World *w, Entity *e)
{
    switch (MV_I(e, MV_N_FRAME)) {
    case 2: case 5: case 8: case 11: case 14: case 17:
        MV_I(e, MV_N_SHOOT) = 1;
        U_HELD(w, e) = 0;
    }
    MV_I(e, MV_N_FRAME)++;
}
static void nend_anim(World *w, Entity *e)
{
    end_count(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airnend_anim(World *w, Entity *e)
{
    end_count(w, e);
    if (!melee_anim_remaining(e)) air_end(w, e, true);
}

// ground states off an edge: the same state in the air
static void ground_coll(World *w, Entity *e, s32 air_msid)
{
    if (coll_ground(w, e)) return;
    melee_ground_to_air(w, e, sk_ms(w, e, air_msid), MF_GROUND_AIR_COLL);
    set_damage_cb(e);
}
static void nstart_coll(World *w, Entity *e) { ground_coll(w, e, MS_AIRNSTART); }
static void nloop_coll(World *w, Entity *e) { ground_coll(w, e, MS_AIRNLOOP); }
static void ncancel_coll(World *w, Entity *e)
{
    if (coll_ground(w, e)) return;
    H(e)->cb_take_dmg = MCB_NONE;
    air_end(w, e, true);
}
static void nend_coll(World *w, Entity *e)
{
    if (coll_ground(w, e)) return;
    H(e)->cb_take_dmg = MCB_NONE;
    U_COUNT(w, e) = 0;
    MV_I(e, MV_N_SHOOT) = 0;
    air_end(w, e, true);
}

// air states landing: the same state on the ground
static void air_coll(World *w, Entity *e, s32 ground_msid)
{
    if (!coll_air(w, e)) return;
    melee_air_to_ground(w, e, sk_ms(w, e, ground_msid), MF_GROUND_AIR_COLL);
    set_damage_cb(e);
}
static void airnstart_coll(World *w, Entity *e) { air_coll(w, e, MS_NSTART); }
static void airnloop_coll(World *w, Entity *e) { air_coll(w, e, MS_NLOOP); }
static void airncancel_coll(World *w, Entity *e)
{
    if (!coll_air(w, e)) return;
    melee_landing_enter_msid(w, e, MS_LANDING, true, MF_NONE, 0.0F, 1.0F);   // ftCo_Landing_Enter_Basic
    H(e)->cb_take_dmg = MCB_NONE;
}
static void airnend_coll(World *w, Entity *e)
{
    if (!coll_air(w, e)) return;
    H(e)->cb_take_dmg = MCB_NONE;
    U_COUNT(w, e) = 0;
    MV_I(e, MV_N_SHOOT) = 0;
    melee_landing_enter_msid(w, e, MS_LANDING, true, MF_NONE, 0.0F, 1.0F);
}

// The needles she holds (Fighter.u.sk.x0): the presentation's charged flash (ftSk_Init_UnkMotionStates4) reads it
s32 melee_seak_needles(const Entity *e) { return *(const s32 *)(const void *)&e->sm.inst[0]; }

// ref: ftseak.c:ftSk_Init_OnDeath: a revived Sheik has no needles stored (u.sk.x0, x4, x8)
static void on_death(World *w, Entity *e)
{
    (void)w;
    memset(&e->sm.inst[0], 0, 12);
}

// Fighter.death2_cb (ftSk_Init_80110198 too): a KO while holding needles drops them and takes the chain away
static void on_ko(World *w, Entity *e)
{
    if (H(e)->cb_take_dmg == CB_DAMAGED) damaged(w, e);
}

static void sheik_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_DAMAGED) damaged(w, e);      // take_dmg_cb: ftSk_Init_80110198
    else if (id == CB_SHOOT) shoot(w, e);     // accessory4_cb: shootNeedles
    else if (id == MELEE_SK_CB_TRANSFORM) melee_transform_finish(w, e);   // accessory4_cb: fn_8011412C
    else if (id == MELEE_CB_TF_START || id == MELEE_CB_TF_END) melee_tf_callback(w, e, id);   // the transformation's sparkles
    else if (id == MELEE_SK_CB_CHAIN_PRE || id == MELEE_SK_CB_CHAIN_POST) melee_chain_callback(w, e, id);   // the chain's hitlag
    else melee_tele_callback(w, e, id);                                    // Vanish's effects (melee_ft_tele.c)
}

// --- the table (ref: ftseak.c ftSk_Init_MotionStateTable) ---------------------------------------------

#define ST(id, name, upd, intr, phys, map) \
    [(id) - MS_COUNT] = { { name, id, -1, upd, intr, phys, map }, SM_BASE + (id) - MS_COUNT, MOVE_SPECIALN }
static const MeleeStateDef kStates[MS_SEAK_COUNT - MS_COUNT] = {
    ST(MS_NSTART, "SpecialNStart", nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    ST(MS_NLOOP, "SpecialNLoop", loop_anim, nloop_iasa, melee_phys_ground_friction, nloop_coll),
    ST(MS_NCANCEL, "SpecialNCancel", ncancel_anim, NULL, melee_phys_ground_friction, ncancel_coll),
    ST(MS_NEND, "SpecialNEnd", nend_anim, NULL, melee_phys_ground_friction, nend_coll),
    ST(MS_AIRNSTART, "SpecialAirNStart", airnstart_anim, NULL, melee_phys_air_hitstun, airnstart_coll),
    ST(MS_AIRNLOOP, "SpecialAirNLoop", loop_anim, airnloop_iasa, melee_phys_air_hitstun, airnloop_coll),
    ST(MS_AIRNCANCEL, "SpecialAirNCancel", airncancel_anim, NULL, melee_phys_air_hitstun, airncancel_coll),
    ST(MS_AIRNEND, "SpecialAirNEnd", airnend_anim, NULL, melee_phys_air_hitstun, airnend_coll),
    MELEE_CHAIN_STATES(349, 303, 305, 304, 306, 308, 307),
    MELEE_TELE_STATES(355, 309, 309, 310, 311, 311, 312),
    MELEE_TF_STATES(361, 313),
};
#undef ST

// ftSk_Init_OnLoad registers x48_items[0..3] as the thrown needle, the held needles, the vanish
// effect and the chain (the last two not simulated yet)
static const MeleeItemDef *const kItems[] = { &kNeedleThrown, &kNeedleHeld, &kMeleeSeakVanishItem, &kMeleeSeakChainItem };

const MeleeSpecials kMeleeSpecialsSeak = {
    .special_n = n_enter,
    .special_air_n = air_n_enter,
    .special_s = melee_chain_enter,
    .special_air_s = melee_chain_air_enter,
    .special_hi = melee_tele_enter,
    .special_air_hi = melee_tele_air_enter,
    .special_lw = melee_tf_lw_enter,
    .special_air_lw = melee_tf_air_lw_enter,
    .on_motion = melee_tele_on_motion,
    .states = kStates,
    .nstates = SM_ARRAY_COUNT(kStates),
    .callback = sheik_callback,
    .on_death = on_death,
    .on_ko = on_ko,
    .items = kItems,
    .nitems = SM_ARRAY_COUNT(kItems),
};

// --- Kirby's Sheik copy (ref: ftKirby/ftkirbyspecialseak.c) ---------------------------------------------------------------
// ftKb_MS_SkSpecialNStart.. 467..474 (ftKb_SM_SkSpecialNStart.. 402.., FtMoveId_KbSpecialNSk 28)
#define KB_SK_ST(id, name, upd, intr, phys, map) { { name, (id) + KB_SK_DELTA, -1, upd, intr, phys, map }, 402 + (id) - MS_NSTART, 28 }
const MeleeStateDef kMeleeKbSeakStates[8] = {
    KB_SK_ST(MS_NSTART, "SkSpecialNStart", nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    KB_SK_ST(MS_NLOOP, "SkSpecialNLoop", loop_anim, nloop_iasa, melee_phys_ground_friction, nloop_coll),
    KB_SK_ST(MS_NCANCEL, "SkSpecialNCancel", ncancel_anim, NULL, melee_phys_ground_friction, ncancel_coll),
    KB_SK_ST(MS_NEND, "SkSpecialNEnd", nend_anim, NULL, melee_phys_ground_friction, nend_coll),
    KB_SK_ST(MS_AIRNSTART, "SkSpecialAirNStart", airnstart_anim, NULL, melee_phys_air_hitstun, airnstart_coll),
    KB_SK_ST(MS_AIRNLOOP, "SkSpecialAirNLoop", loop_anim, airnloop_iasa, melee_phys_air_hitstun, airnloop_coll),
    KB_SK_ST(MS_AIRNCANCEL, "SkSpecialAirNCancel", airncancel_anim, NULL, melee_phys_air_hitstun, airncancel_coll),
    KB_SK_ST(MS_AIRNEND, "SkSpecialAirNEnd", airnend_anim, NULL, melee_phys_air_hitstun, airnend_coll),
};
#undef KB_SK_ST
const MeleeItemDef kMeleeKbSeakNeedle = {
    .kind = IT_KIRBY_SEAKNEEDLETHROW, .name = "kirby_seakneedlethrow", .states = kNeedleStates, .nstates = 5,
    .dmg_dealt = needle_dmg_dealt, .reflected = needle_reflected, .clanked = needle_clanked,
    .shield_bounced = needle_shield_bounced, .hit_shield = needle_hit_shield, .dmg_received = needle_dmg_received,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};
const MeleeItemDef kMeleeKbSeakNeedleHeld = { .kind = IT_KIRBY_SEAKNEEDLEHELD, .name = "kirby_seakneedleheld", .cosmetic = true };
// ref: ftKb_SpecialNSk_8010612C / 801061E4 (Sheik's entry; ftKb_SpecialN_set_cbs: his damage callbacks)
void melee_kb_sk_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_sk_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
// ref: ftKb_SpecialNSk_8010603C (the hat lost, ftKb_SpecialN_800F19AC, or a hit, 800F1A8C): while he holds them the stored
// needles drop; the count is gone either way (Sheik's damage callback without the chain and without clearing itself)
void melee_kb_sk_reset(World *w, Entity *e)
{
    if (U_HELD(w, e)) {
        U_HELD(w, e) = 0;
        while (U_COUNT(w, e) != 0) {
            Vec3 pos = e->posture.pos;
            pos.y += 1.0F * (e->situation == SM_GROUND ? DA(w, e, x4) : DA(w, e, xC));
            pos.z = 0.0F;
            needle_spawn(w, e, pos, true);
            U_COUNT(w, e)--;
        }
    }
    U_COUNT(w, e) = 0;
}
void melee_kb_sk_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_DAMAGED) melee_kb_sk_reset(w, e);   // take_dmg_cb: ftKb_Init_800EE7B8
    else if (id == CB_SHOOT) shoot(w, e);           // accessory4_cb: fn_80106DB0
}
