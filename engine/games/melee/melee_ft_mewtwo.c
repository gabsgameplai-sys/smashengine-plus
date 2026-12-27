// melee_ft_mewtwo.c — Mewtwo (ref: melee src/melee/ft/kinds/ftMewtwo): his double jump, which rises with its
// animation (melee_ft_jumps.c), and all four specials:
//   - Shadow Ball (neutral B, ftmewtwospecialn.c; its article itmewtwoshadowball.c): the held ball that grows a
//     level every x_C * x_0 frames while B is held, is stored on a shield/cancel (full charge is kept when he
//     is hit), and is shot from the End states; the shot wobbles by the game's random draws and bursts on any
//     surface; also the forward throw's shot (ftMt_SpecialN_Shoot, melee_catch.c).
//   - Confusion (side B, ftmewtwospecials.c): the reflector (it never changes an item's owner) and the catch
//     that turns the victim round (CaptureMewtwo / ThrownMewtwo, ftCo_CaptureMewtwo.c).
//   - Teleport (up B, ftmewtwospecialhi.c) is Zelda's Farore's Wind written again (melee_ft_tele.c).
//   - Disable (down B, ftmewtwospeciallw.c; itmewtwodisable.c): the stun beam.
// Effects, sounds, colour animations and the charge glow are presentation and left out.
#include <string.h>

#include "melee_effect.h"
#include "melee_env.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_ft_jumps.h"
#include "melee_kirby.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define PAD_A (1u << 8)
#define PAD_B (1u << 9)
#define PAD_LR (1u << 31)
#define DA(w, e, f) ftMewtwoAttributes_##f(mt_attr((w), (e)))

// ftMt_MS_* (ref: ftMewtwo/forward.h) and their submotions (ftMt_SM_*, from ftCo_SM_Count = 295)
enum {
    MT_NSTART = 341, MT_NLOOP, MT_NLOOPFULL, MT_NCANCEL, MT_NEND, MT_ANSTART, MT_ANLOOP, MT_ANLOOPFULL, MT_ANCANCEL,
    MT_ANEND, MT_S, MT_AS, MT_HISTART, MT_HILOST, MT_HI, MT_AHISTART, MT_AHILOST, MT_AHI, MT_LW, MT_ALW, MT_END_,
};
#define MT_SM(ms) (295 + ((ms)-MT_NSTART))
enum { MOVE_N = 18, MOVE_S = 19, MOVE_HI = 20, MOVE_LW = 21 };   // FtMoveId

// ItemKind (ref: it/forward.h)
enum { IT_MEWTWO_DISABLE = 110, IT_MEWTWO_SHADOWBALL = 112 };
// Fighter_Part numbers the code indexes Fighter.parts with directly (the joint)
enum { PART_TOPN = 0, PART_WAISTN = 5, PART_L3RDNB = 27, PART_LHANDNB = 32, PART_RSHOULDERN = 35 };

// motion flags (ref: ftMewtwo/forward.h)
#define MF_COLL_N MF_GROUND_AIR_COLL                         // ftMt_MF_SpecialN_Coll
#define MF_COLL_NLOOP (MF_GROUND_AIR_COLL | (1u << 9))       // ftMt_MF_SpecialNLoop_Coll (+ KeepSfx)
#define MF_ACTION_N (MF_SKIP_MAT_ANIM | (1u << 9) | MF_UPDATE_CMD | (1u << 18) | (1u << 19))   // FTMEWTWO_SPECIALN_ACTION_FLAG
#define MF_COLL_SLW (MF_GROUND_AIR_COLL | MF_KEEP_GFX)       // FTMEWTWO_SPECIALS_COLL_FLAG / SPECIALLW_COLL_FLAG

enum {
    MCB_MT_TAKE_DMG = MCB_SPECIAL + 16,   // take_dmg_cb: ftMt_Init_OnTakeDamage (and death2_cb ftMt_Init_OnDeath2)
    MCB_MT_REFLECT_THINK,                 // accessory4_cb: ftMt_SpecialS_ReflectThink
    MCB_MT_CREATE_DISABLE,                // accessory4_cb: ftMt_SpecialLw_CreateDisable
    MCB_MT_CAPTURE,                       // grab_cb: ftMt_SpecialS_SetFlags
    MCB_MT_CAPTURED,                      // grabbed_cb: ftCo_800BCF18 / ftCo_800BD000
    MCB_MT_CAPTURED_AIR,
};

// Fighter.u.mt (ref: ftMewtwo/types.h ftMewtwo_FighterVars) in sm.inst: the references are entity handles + 1
// (0 none); the first 16 bytes of sm.inst are the death states' timer
typedef struct MewtwoVars {
    u32 _dead_state[4];
    s32 disable;     // x222C_disableGObj
    s32 held;        // x2230_shadowHeldGObj
    s32 charge;      // x2234_shadowBallCharge
    s32 boost;       // x223C_isConfusionBoost
} MewtwoVars;
_Static_assert(sizeof(MewtwoVars) <= sizeof(((Entity *)0)->sm.inst), "MewtwoVars");
static MewtwoVars *FV(Entity *e) { return (MewtwoVars *)e->sm.inst; }

// Kirby with Mewtwo's hat (ref: ftKirby/ftkirbyspecialmewtwo.c) charges the same Shadow Ball under his own motion ids
// (ftKb_MS_MtSpecialNStart.. 500..509, Mewtwo's order), his attribute block (specialn_mt_*: Mewtwo's x0..x14 at +0x384; the ball
// only reads those), his hand (parts[RHandN], passed to the item as the joint itself), his ball kind (It_Kind_Kirby_MewtwoShadowBall
// from the hat file) and the ball and its charge in his copy variables (u.kb.x98, x9C)
static bool kb_mt(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *mt_attr(const World *w, const Entity *e) { return melee_special_attr(w, e) + (kb_mt(w, e) ? 0x384 : 0); }
#define KB_MS_MTSPECIALNSTART 500
// the state's id as Mewtwo's (Kirby's neutral special states are his + 159)
static s32 mt_ms(const World *w, const Entity *e)
{
    s32 ms = e->sm.id;
    return kb_mt(w, e) && ms >= KB_MS_MTSPECIALNSTART && ms <= KB_MS_MTSPECIALNSTART + 9 ? ms - KB_MS_MTSPECIALNSTART + MT_NSTART : ms;
}
typedef struct MtBall { s32 held, charge; } MtBall;
_Static_assert(offsetof(MewtwoVars, charge) == offsetof(MewtwoVars, held) + 4, "MtBall");
static MtBall *MTV(const World *w, Entity *e)
{
    return kb_mt(w, e) ? (MtBall *)(void *)&melee_kb_copy_vars(e)->mt : (MtBall *)(void *)&FV(e)->held;
}
static s32 ball_joint(const World *w, const Entity *e) { return kb_mt(w, e) ? 39 : PART_RSHOULDERN; }   // (Kirby's FtPart_RHandN)

// mv.mt.SpecialN (ref: ftMewtwoSpecialN): isFull, x2344 (the cycle), x2348 (full), releaseLag, chargeLevel
enum { MV_FULL = 0x0, MV_CYCLE = 0x4, MV_STORED = 0x8, MV_LAG = 0xC, MV_SFX = 0x10 };
// mv.mt.SpecialS: isConfusionReflect
enum { MV_REFLECTING = 0x0 };

static Entity *item_ref(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}
static Entity *fighter_ref(World *w, s32 h)
{
    Entity *f = h ? world_entity(w, h - 1) : NULL;
    return f && f->kind == SM_KIND_FIGHTER ? f : NULL;
}
static s32 ref_of(const World *w, const Entity *e) { return e ? entity_handle(w, e) + 1 : 0; }

static void change(World *w, Entity *e, s32 msid, u32 flags, f32 start)
{
    if (msid >= MT_NSTART && msid <= MT_ANEND && melee_char(w, e)->base.kind == MELEE_FT_KIRBY) msid += 500 - MT_NSTART;   // (Kirby's)
    melee_change_motion(w, e, msid, flags, start, 1.0F, 0.0F);
}
static void clear_cmd_vars(Entity *e)   // Fighter_ClearCmdVars
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
}
static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }   // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                          // ft_80081D0C

static f32 rand_f(World *w, Entity *it, const char *purpose)   // HSD_Randf
{
    return (f32)(rng_gameplay(w, entity_index(w, it), purpose, 0) & 0xFFFFu) / 65536.0F;
}

// =====================================================================================================
// Shadow Ball: the article (ref: itmewtwoshadowball.c)
// =====================================================================================================

// itMewtwoShadowball_DatAttrs: x0 life, x8 / xC the shot's speed (no charge / full), x10 / x14 its damage, x18 / x1C the
// ball's scale, x20 the wobble's period, x24 the burst's hitbox multiplier, x28 the burst's life, x2C the throw
// shot's speed
enum { BA_LIFE = 0x0, BA_SPEED0 = 0x8, BA_SPEED1 = 0xC, BA_SCALE0 = 0x18, BA_SCALE1 = 0x1C, BA_PERIOD = 0x20,
       BA_BURST_MUL = 0x24, BA_BURST_LIFE = 0x28, BA_THROW_SPEED = 0x2C };
static f32 bf(const World *w, const Entity *it, u32 off) { return be_f32(melee_item_special(w, it) + off); }
static s32 bi(const World *w, const Entity *it, u32 off) { return be_s32(melee_item_special(w, it) + off); }

// itMewtwoShadowball_ItemVars (Item.xDD4): x4 the angle and speed, x14 shot, x18 / x1C charge and its top, x2C the
// fighter, x30 the wobble's offset, x3C.. the wobble, x4C frames since the shot, x50 the wobble's gain
typedef struct Ball {
    f32 angle, speed;   // x4.x, x4.y
    s32 shot;           // x14
    s32 charge, top;    // x18, x1C
    s32 owner;          // x2C: the fighter (entity handle + 1)
    Vec3 off;           // x30
    f32 wang, wspeed, wdecay;   // x3C, x40, x44
    s32 wtimer;         // x48
    s32 frames;         // x4C
    f32 gain;           // x50
    f32 burst;          // x64: the burst hitbox's size
} Ball;
_Static_assert(sizeof(Ball) <= sizeof(((MeleeItem *)0)->vars), "Ball");
static Ball *BL(Entity *it) { return (Ball *)melee_item(it)->vars; }

static bool ball_owned(World *w, Entity *it, Entity **own)
{
    Ball *b = BL(it);
    Entity *o = fighter_ref(w, b->owner);
    *own = o;
    return o && melee_item_owner(w, it) == o;
}

// ref: ftMt_SpecialN_CheckShadowBallRemove: he left the move's states (or its move word's x2071_b6)
static bool owner_removes(World *w, Entity *o)
{
    s32 ms = mt_ms(w, o);   // (Kirby's: ftKb_SpecialNMt_80106F9C)
    if (ms < MT_NSTART || ms > MT_ANEND || ms == MT_S || ms == MT_AS) return true;
    return (melee_ms_x2070(w, o) >> 17) & 1;
}
// ref: ftMt_SpecialN_CheckShadowBallCancel: the Cancel states store it
static bool owner_cancels(World *w, Entity *o)
{
    s32 ms = mt_ms(w, o);   // (Kirby's: ftKb_SpecialNMt_80106FEC)
    return !(ms == MT_NSTART || ms == MT_NLOOP || ms == MT_NLOOPFULL || ms == MT_NEND || ms == MT_ANSTART ||
             ms == MT_ANLOOP || ms == MT_ANLOOPFULL || ms == MT_ANEND);
}

// the ball's size by the charge: x18 + charge * (x1C - x18) / top (it_802C53F0's x10, UnkMotion0_Anim's grandchild scale)
static f32 ball_scale(const World *w, const Entity *it, s32 charge, s32 top)
{
    f32 s0 = bf(w, it, BA_SCALE0);
    return top > 0 ? (f32)charge * ((bf(w, it, BA_SCALE1) - s0) / (f32)top) + s0 : s0;
}

// ref: itMewtwoshadowball_UnkMotion0_Anim (the ball in his hands): the grandchild joint grows with the charge
// (MeleeItem.model_scale, the def's grand_scale) and sits back by its own offset times his model scale (draw_grand_t)
static bool ball_held_anim(World *w, Entity *it)
{
    Entity *o;
    Ball *b = BL(it);
    if (ball_owned(w, it, &o)) {
        if (owner_removes(w, o) || owner_cancels(w, o)) return true;
        if (!MTV(w, o)->held) return true;   // ftMt_SpecialN_GetChargeLevel == -1
        b->charge = MTV(w, o)->charge;
        b->top = (s32)DA(w, o, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES);
    }
    melee_item(it)->model_scale = ball_scale(w, it, b->charge, b->top);
    return false;
}

// presentation (MeleeItemDef.draw_grand_t): the grandchild's translation the kind's code sets: held, minus its own times his
// scale (UnkMotion0_Anim: -x58 * x54); flying (states 1..8), the wobble (it_802C4D10: x30); state 9 (the throw's) keeps its own
static bool ball_draw_grand_t(const World *w, const Entity *it, Vec3 *t, bool *neg_rest)
{
    const MeleeItem *m = melee_citem(it);
    const Ball *b = (const Ball *)m->vars;
    if (m->msid == 0) {
        // x54 = ftLib_GetModelScale(parent) at the spawn: the fighter's model scale
        const Entity *o = world_entity((World *)w, (EntityHandle)(b->owner - 1));
        f32 k = o && o->kind == SM_KIND_FIGHTER ? ATTR(w, o, model_scaling) : 1.0F;
        *t = v3(k, k, k);
        *neg_rest = true;
        return true;
    }
    if (m->msid >= 1 && m->msid <= 8) {
        *t = b->off;
        return true;
    }
    return false;
}

// ref: it_802C4D10 (the flying ball's wobble: a random bend every x20 frames, drawn from Randf and Randi(3))
static void ball_wobble(World *w, Entity *it)
{
    Ball *b = BL(it);
    MeleeItem *m = melee_item(it);
    if (b->frames > 0) {
        b->wtimer++;
        if (b->wtimer >= bi(w, it, BA_PERIOD)) {
            f32 r = rand_f(w, it, "mt_wobble");
            b->wtimer = 0;
            b->wang = (f32)((f64)b->wang + (MELEE_PI / 4.0) * (2.0F * (r - 0.5F)));
            b->wdecay = -b->wspeed / (0.5F * (f32)bi(w, it, BA_PERIOD));
            // the sound's pick: Item_8026AF0C(it_803F7880[HSD_Randi(3)], 127, 64) (its cut of the item's last sound is not kept)
            static const s32 kWobbleSfx[3] = { 0x30DAA, 0x30DAD, 0x30DB0 };
            u32 pick = rng_gameplay(w, entity_index(w, it), "mt_wobble", 3);
            melee_sfx_item_play(w, it, kWobbleSfx[pick < 3 ? pick : 0], 127, 64);
        }
        b->wspeed += b->wdecay;
        b->off.x = 0.0F;
        b->off.y += b->wspeed * b->gain * melee_sinf(b->wang);
        b->off.z += b->wspeed * b->gain * melee_cosf(b->wang);
    } else {
        b->off = v3(0.0F, 0.0F, 0.0F);
    }
    m->bone2 = b->off;   // HSD_JObjSetTranslate(grandchild, &x30): the hitbox on bone 2 follows
    b->frames++;
}

// ref: itMewtwoshadowball_UnkMotion8_Anim: the ball's scale (presentation), the life
static bool ball_fly_anim(World *w, Entity *it)
{
    (void)w;
    return article_tick_life(it);   // it_80273130
}
// ref: itMewtwoshadowball_UnkMotion8_Phys
static void ball_fly_phys(World *w, Entity *it)
{
    Ball *b = BL(it);
    if (b->frames > 0) {
        SELF(it).x = b->speed * melee_cosf(b->angle);
        SELF(it).y = b->speed * melee_sinf(b->angle);
    }
    ball_wobble(w, it);
}

// ref: it_802C5E5C: the burst where it stopped: its state's script again, a bigger hitbox, a shorter life
static void ball_burst(World *w, Entity *it)
{
    Ball *b = BL(it);
    MeleeItem *m = melee_item(it);
    m->flags |= MIT_HIDDEN;   // HSD_JObjSetFlagsAll(JOBJ_HIDDEN)
    m->bone2_on = 0;          // a hidden model's joints are not updated: the burst's hitbox sits at the item (Dolphin)
    melee_item_set_lifetime(w, it, bf(w, it, BA_BURST_LIFE));
    if (b->charge < 0) b->charge = 0;
    if (b->charge >= b->top) b->charge = b->top;
    Hitbox *hb = &it->hit.hb[0];
    f32 scale = hb->radius;   // x5D4_hitboxes[0].hit.scale of the flying state's hitbox
    melee_item_set_state(w, it, b->charge + 0xA);
    b->burst = scale * bf(w, it, BA_BURST_MUL);
    melee_gfx_joint(w, it, 0x40E, MEK_POS, 2, v3(0, 0, 0), 0.0F, 0.0F, 0);   // (the speed stops in the next frame's Phys)
}

// ref: itMewtwoshadowball_UnkMotion17_Anim: the burst's hitbox is x64 while it is on
static bool ball_burst_anim(World *w, Entity *it)
{
    (void)w;
    Hitbox *hb = &it->hit.hb[0];
    if (hb->state != SM_HB_OFF) hb->radius = BL(it)->burst;
    return article_tick_life(it);
}
static void ball_burst_phys(World *w, Entity *it)
{
    (void)w;
    SELF(it) = v3(0.0F, 0.0F, 0.0F);   // itResetVelocity
}
static bool ball_burst_coll(World *w, Entity *it) { (void)w, (void)it; return false; }

// ref: it_802C4F50 (itMewtwoshadowball_UnkMotion8_Coll): a surface in its way (by its direction) bursts it
static bool ball_fly_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);   // it_8026DA08
    const Vec3 v = SELF(it);
    bool hit = false;
    if (v.y > 0.0F) { if (mask & SM_COLL_CEIL) hit = true; }
    else if (mask & SM_COLL_FLOOR) hit = true;
    if (v.x > 0.0F) { if (mask & SM_COLL_LWALL) hit = true; }
    else if (mask & SM_COLL_RWALL) hit = true;
    if (hit) ball_burst(w, it);
    return false;
}

static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }

// ref: it_2725_Logic101_Reflected: turned about
static bool ball_reflected(World *w, Entity *it)
{
    (void)w;
    Ball *b = BL(it);
    b->angle = (f32)((f64)b->angle + MELEE_PI);
    while (b->angle < 0.0F) b->angle = (f32)((f64)b->angle + 2.0 * MELEE_PI);
    while ((f64)b->angle > 2.0 * MELEE_PI) b->angle = (f32)((f64)b->angle - 2.0 * MELEE_PI);
    return false;
}

// ref: it_2725_Logic101_ShieldBounced (lbVector_Mirror about the shield's normal)
static bool ball_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Ball *b = BL(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y);   // lbVector_Mirror: x and y only
    v->x -= d * n.x, v->y -= d * n.y;
    b->angle = melee_atan2f(v->y, v->x);
    while (b->angle < 0.0F) b->angle = (f32)((f64)b->angle + 2.0 * MELEE_PI);
    while ((f64)b->angle > 2.0 * MELEE_PI) b->angle = (f32)((f64)b->angle - 2.0 * MELEE_PI);
    return false;
}

// ref: it_2725_Logic101_Destroyed: an unshot ball lets go of his hands (ftMt_SpecialN_SetNULL)
static void ball_destroyed(World *w, Entity *it)
{
    Ball *b = BL(it);
    if (!b->shot) {
        Entity *o = fighter_ref(w, b->owner);
        if (o && melee_item_owner(w, it) == o && MTV(w, o)->held == ref_of(w, it)) MTV(w, o)->held = 0;
        b->owner = 0;
    }
}

// ref: it_2725_Logic101_PickedUp: the held state
static void ball_picked_up(World *w, Entity *it)
{
    melee_item_set_state(w, it, 0);
    BL(it)->gain = 0.0F;
}

// ItemStateTable it_803F7760: 0 held, 1..8 flying (levels 0..7), 9 the throw's shot, 10..17 the burst (levels 0..7)
static const MeleeItemState kBallStates[18] = {
    { ball_held_anim, NULL, NULL },
    [1] = { ball_fly_anim, ball_fly_phys, ball_fly_coll }, { ball_fly_anim, ball_fly_phys, ball_fly_coll },
    { ball_fly_anim, ball_fly_phys, ball_fly_coll }, { ball_fly_anim, ball_fly_phys, ball_fly_coll },
    { ball_fly_anim, ball_fly_phys, ball_fly_coll }, { ball_fly_anim, ball_fly_phys, ball_fly_coll },
    { ball_fly_anim, ball_fly_phys, ball_fly_coll }, { ball_fly_anim, ball_fly_phys, ball_fly_coll },
    [9] = { ball_fly_anim, NULL, ball_fly_coll },
    [10] = { ball_burst_anim, ball_burst_phys, ball_burst_coll }, { ball_burst_anim, ball_burst_phys, ball_burst_coll },
    { ball_burst_anim, ball_burst_phys, ball_burst_coll }, { ball_burst_anim, ball_burst_phys, ball_burst_coll },
    { ball_burst_anim, ball_burst_phys, ball_burst_coll }, { ball_burst_anim, ball_burst_phys, ball_burst_coll },
    { ball_burst_anim, ball_burst_phys, ball_burst_coll }, { ball_burst_anim, ball_burst_phys, ball_burst_coll },
};
// the ItemStateDesc each state plays (ItemStateTable.anim_id)
static const s8 kBallDescs[18] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 1, 2, 3, 4, 5, 6, 7, 8 };
static const MeleeItemDef kBall = {
    .kind = IT_MEWTWO_SHADOWBALL, .name = "mewtwo_shadowball", .states = kBallStates, .nstates = 18, .load_states = 10,
    .descs = kBallDescs, .anim_frames = 1, .draw_anim = true, .grand_scale = true, .draw_grand_t = ball_draw_grand_t,
    .dmg_dealt = destroy_now, .clanked = destroy_now, .absorbed = destroy_now, .hit_shield = destroy_now,
    .reflected = ball_reflected, .shield_bounced = ball_shield_bounced, .destroyed = ball_destroyed,
    .picked_up = ball_picked_up,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};

// ref: itmewtwoshadowball.c:it_802C5000 — the ball in his hands (Item_8026AB54 on RShoulderN: not his held item)
static Entity *ball_spawn_held(World *w, Entity *e, Vec3 pos)
{
    MeleeItemSpawn sp = { kb_mt(w, e) ? IT_KIRBY_MEWTWOSHADOWBALL : IT_MEWTWO_SHADOWBALL, e, v3(pos.x, pos.y, 0.0F), FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    Ball *b = BL(it);
    clear_cmd_vars(it);
    melee_item_set_lifetime(w, it, bf(w, it, BA_LIFE));
    b->shot = 0;
    b->owner = ref_of(w, e);
    b->off = v3(0.0F, 0.0F, 0.0F);
    b->wtimer = bi(w, it, BA_PERIOD);
    b->wang = (f32)(2.0 * MELEE_PI * (f64)rand_f(w, it, "mt_ball"));
    b->wspeed = 2.5F + (rand_f(w, it, "mt_ball") - 0.5F);
    b->wdecay = -b->wspeed / (0.5F * (f32)b->wtimer);
    b->frames = 0;
    b->gain = 0.0F;
    melee_item(it)->bone2_on = 1;   // its hitbox rides joint 2, which the wobble moves
    melee_item_attach(w, it, e, ball_joint(w, e));
    return it;
}

// ref: itmewtwoshadowball.c:it_802C53F0 (+ it_802C5B18) — the ball leaves his hands at `pos`
static void ball_shoot(World *w, Entity *it, Vec3 pos, f32 angle, f32 charge, f32 top)
{
    Ball *b = BL(it);
    MeleeItem *m = melee_item(it);
    b->angle = angle;
    melee_item_set_lifetime(w, it, bf(w, it, BA_LIFE));
    if (charge < 0.0F) charge = 0.0F;
    if (charge > top) charge = top;
    b->charge = (s32)charge;
    b->top = (s32)top;
    Entity *o = fighter_ref(w, b->owner);
    if (!o || melee_item_owner(w, it) != o) return;
    // it_802C5B18
    melee_item_set_lifetime(w, it, bf(w, it, BA_LIFE));
    if (b->charge < 0) b->charge = 0;
    if (b->charge >= b->top) b->charge = b->top;
    melee_item_set_state(w, it, b->charge + 1);
    b->gain = 0.5F * ((f32)b->charge / (f32)b->top) + 0.5F;
    // it_8027429C: let go at the hands
    melee_item_release(w, it, it->posture.pos, v3(0.0F, 0.0F, 0.0F), 1.0F, MELEE_RELEASE_LET_GO);
    m->flags &= ~(u32)(MIT_THROWN | MIT_LIFE);   // xDC8.x14 = 0; it_8026B3A8
    b->speed = bf(w, it, BA_SPEED0) + charge * ((bf(w, it, BA_SPEED1) - bf(w, it, BA_SPEED0)) / top);
    m->facing = FACING(o);
    it->posture.facing = o->posture.facing;
    it->posture.pos = it->posture.pos_prev = pos;
    SELF(it).x = b->speed * b->gain * melee_cosf(b->angle);
    SELF(it).y = b->speed * b->gain * melee_sinf(b->angle);
    SELF(it).z = 0.0F;
    b->shot = 1;
    b->frames = 0;
    m->model_scale = ball_scale(w, it, b->charge, b->top);   // x10: the flying states' grandchild scale (UnkMotion8_Anim)
}

// ref: itmewtwoshadowball.c:it_802C519C — the forward throw's shot: from RShoulderN along the line from his left hand, at attrs x2C,
// the state 9 whose burst is the level-0 one
static void ball_spawn_throw(World *w, Entity *e, Vec3 pos, f32 angle, s32 max_charge)
{
    MeleeItemSpawn sp = { IT_MEWTWO_SHADOWBALL, e, v3(pos.x, pos.y, 0.0F), FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    Ball *b = BL(it);
    melee_item_set_state(w, it, 9);
    clear_cmd_vars(it);
    melee_item_set_lifetime(w, it, bf(w, it, BA_LIFE));
    b->shot = 1;
    b->owner = ref_of(w, e);
    b->off = v3(0.0F, 0.0F, 0.0F);
    b->wtimer = bi(w, it, BA_PERIOD);
    b->angle = b->wang = angle;
    b->speed = b->wspeed = bf(w, it, BA_THROW_SPEED);
    b->wdecay = 0.0F;
    b->frames = 0;
    b->gain = 1.0F;
    b->charge = 0;
    b->top = max_charge;
    SELF(it).x = b->speed * melee_cosf(b->angle);
    SELF(it).y = b->speed * melee_sinf(b->angle);
    SELF(it).z = 0.0F;
    melee_item(it)->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
}

// ref: ftmewtwospecialn.c:ftMt_SpecialN_Shoot (ftCo_ThrowF_Anim): cmd var 3 shoots a ball out of the forward throw
void melee_mewtwo_throw_shoot(World *w, Entity *e)
{
    if (melee_char(w, e)->base.kind != MELEE_FT_MEWTWO || CMD_VAR(e, 3) != 1) return;
    CMD_VAR(e, 3) = 0;
    Vec3 a = melee_joint_point(w, e, PART_RSHOULDERN, v3(0.0F, 0.0F, 0.0F));
    Vec3 b = melee_joint_point(w, e, PART_LHANDNB, v3(0.0F, 0.0F, 0.0F));
    a.z = b.z = 0.0F;
    ball_spawn_throw(w, e, a, melee_atan2f(a.y - b.y, a.x - b.x), (s32)DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES));
}

// =====================================================================================================
// Shadow Ball: Mewtwo's side (ref: ftmewtwospecialn.c)
// =====================================================================================================

// ref: ftMt_SpecialN_SetNULL / ftMewtwo_SpecialN_RemoveShadowBall2: he lets go of the ball in his hands
static void ball_drop(World *w, Entity *e)
{
    Entity *it = item_ref(w, MTV(w, e)->held);
    if (it) melee_item_destroy(w, it);   // it_802C573C
    MTV(w, e)->held = 0;
}

// ref: ftMewtwo_SpecialN_SetCall: death2_cb, take_dmg_cb, death3_cb
static void set_call(Entity *e) { H(e)->cb_take_dmg = MCB_MT_TAKE_DMG; }

static Vec3 shoulder_point(const World *w, const Entity *e)   // ftMewtwo_SpecialN_GetPos
{
    Vec3 p = melee_joint_point(w, e, ball_joint(w, e), v3(0.0F, 0.0F, 2.0F));
    p.z = 0.0F;
    return p;
}

// ref: ftMewtwo_SpecialN_CreateHeldShadow: cmd var 3 puts a ball in his hands
static void ball_make(World *w, Entity *e)
{
    if (CMD_VAR(e, 3) != 1 || MTV(w, e)->held) return;
    Vec3 p = shoulder_point(w, e);
    Entity *it = ball_spawn_held(w, e, p);
    MTV(w, e)->held = ref_of(w, it);
    if (it) set_call(e);
}

static void n_set_vars(World *w, Entity *e)
{
    MV_I(e, MV_FULL) = 0;
    MV_I(e, MV_CYCLE) = 0;
    MV_I(e, MV_LAG) = MTV(w, e)->charge == 0 ? DA(w, e, x10_MEWTWO_SHADOWBALL_RELEASE_LAG) : 0;
    MV_F(e, MV_SFX) = 0.0F;
}

// ref: ftMt_SpecialN_Enter
static void n_enter(World *w, Entity *e)
{
    change(w, e, MT_NSTART, MF_NONE, 0.0F);
    clear_cmd_vars(e);
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    SELF(e).y = 0.0F;
    set_call(e);
    n_set_vars(w, e);
    melee_anim_step(w, e);
}
// ref: ftMt_SpecialAirN_Enter
static void air_n_enter(World *w, Entity *e)
{
    change(w, e, MT_ANSTART, MF_NONE, 0.0F);
    clear_cmd_vars(e);
    set_call(e);
    n_set_vars(w, e);
    SELF(e).y *= 0.5F;
    melee_anim_step(w, e);
}

// ref: ftMt_SpecialNStart_Anim / ftMt_SpecialAirNStart_Anim
static void nstart_anim_common(World *w, Entity *e, bool air)
{
    ball_make(w, e);
    if (air) MV_I(e, MV_FULL) = 0;
    if (melee_anim_remaining(e)) return;
    if (MV_I(e, MV_FULL) == 1 || (f32)MTV(w, e)->charge == DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES)) {
        change(w, e, air ? MT_ANEND : MT_NEND, MF_NONE, 0.0F);
    } else {
        change(w, e, air ? MT_ANLOOP : MT_NLOOP, MF_NONE, 0.0F);
        MV_I(e, MV_STORED) = 0;
    }
    set_call(e);
}
static void nstart_anim(World *w, Entity *e) { nstart_anim_common(w, e, false); }
static void airnstart_anim(World *w, Entity *e) { nstart_anim_common(w, e, true); }

// ref: ftMt_SpecialN_PlayChargeSFX: while the script's cmd var 2 is set, a sound on the 0x42 track as the charge passes 0, a quarter,
// a half and three quarters (mv x10 the last level played)
static void charge_sfx(World *w, Entity *e)
{
    static const s32 kChargeSfx[4] = { 200121, 200124, 200127, 200130 };
    if (CMD_VAR(e, 2) == 0) return;
    f32 level = MTV(w, e)->charge != 0 ? (f32)MTV(w, e)->charge / DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES) : 0.0F;
    f32 *last = &MV_F(e, MV_SFX);
    if (*last > 0.0F) {
        static const f32 kStep[4] = { 0.75F, 0.5F, 0.25F, 0.0F };
        for (int i = 0; i < 4; i++)
            if (level > kStep[i] && *last <= kStep[i]) {
                *last = level;
                melee_sfx_play_track(w, e, kChargeSfx[3 - i], 127, 64, MSFX_TR_42);
                return;
            }
    } else {
        *last = 9.999999747378752e-5F;
        melee_sfx_play_track(w, e, kChargeSfx[0], 127, 64, MSFX_TR_42);
    }
}

// ref: ftMt_SpecialNLoop_Anim / ftMt_SpecialAirNLoop_Anim: a cycle every x_C + 1 frames after the release lag;
// the last one is the full charge
static void nloop_anim_common(World *w, Entity *e, bool air)
{
    MV_I(e, MV_LAG)--;
    if (MV_I(e, MV_LAG) > 0) return;
    MV_I(e, MV_LAG) = 0;
    ball_make(w, e);
    charge_sfx(w, e);
    if (MV_I(e, MV_STORED) != 0) return;
    MV_I(e, MV_CYCLE)++;
    if (MV_I(e, MV_CYCLE) <= DA(w, e, xC_MEWTWO_SHADOWBALL_CHARGE_ITERATIONS)) return;
    MV_I(e, MV_CYCLE) = 0;
    MTV(w, e)->charge++;
    if ((f32)MTV(w, e)->charge >= DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES)) {
        change(w, e, air ? MT_ANLOOPFULL : MT_NLOOPFULL, MF_ACTION_N, X(e)->anim_frame);
        MTV(w, e)->charge = (s32)DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES);
        MV_I(e, MV_STORED) = 1;
        // the full-charge flash: efSync_Spawn(27, gobj, TopN's point of (0, 7, 0)) and colour animation 92 (whose script spawns
        // 0x4E5 on its loop); ftCommon_8007EBAC's rumble is not simulated
        melee_gfx_joint(w, e, 27, MEK_WORLD, -1, melee_joint_point(w, e, PART_TOPN, v3(0.0F, 7.0F, 0.0F)), 0.0F, 0.0F, 0);
        melee_gfx_colanim(w, e, 92, 0);
    }
}
static void nloop_anim(World *w, Entity *e) { nloop_anim_common(w, e, false); }
static void airnloop_anim(World *w, Entity *e) { nloop_anim_common(w, e, true); }

// ref: ftMt_SpecialNLoopFull_Anim / ftMt_SpecialAirNLoopFull_Anim (the air one clears the flag, as the game's)
static void nloopfull_anim(World *w, Entity *e)
{
    MV_I(e, MV_STORED) = 1;
    MTV(w, e)->charge = (s32)DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES);
}
static void airnloopfull_anim(World *w, Entity *e)
{
    MV_I(e, MV_STORED) = 0;
    MTV(w, e)->charge = (s32)DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES);
}

// ref: ftMt_SpecialNCancel_Anim / ftMt_SpecialAirNCancel_Anim
static void ncancel_anim(World *w, Entity *e)
{
    ball_drop(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void airncancel_anim(World *w, Entity *e)
{
    ball_drop(w, e);
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftMt_SpecialN_ReleaseShadowBall: cmd var 1 shoots the ball (the recoil by the charge)
static void ball_release(World *w, Entity *e)
{
    Entity *it = item_ref(w, MTV(w, e)->held);
    if (CMD_VAR(e, 1) != 1 || !MTV(w, e)->held) return;
    CMD_VAR(e, 1) = 2;
    Vec3 p = shoulder_point(w, e);
    f32 cycles = DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES);
    if (it) ball_shoot(w, it, p, e->posture.facing == 1 ? 0.0F : (f32)MELEE_PI, (f32)(u32)MTV(w, e)->charge, cycles);
    // ftMewtwo_SpecialN_SetRecoil
    if (mt_ms(w, e) == MT_ANEND || e->situation == SM_AIR)
        SELF(e).x = FACING(e) * (DA(w, e, x8_MEWTWO_SHADOWBALL_AIR_RECOIL_X) * (f32)MTV(w, e)->charge);
    if (mt_ms(w, e) == MT_NEND || e->situation == SM_GROUND)
        GRV(e) = FACING(e) * (DA(w, e, x4_MEWTWO_SHADOWBALL_GROUND_RECOIL_X) * (f32)MTV(w, e)->charge);
    MTV(w, e)->charge = 0;
    MTV(w, e)->held = 0;
    // the release sound: 200118 when the charge is the full one, else 200115 (the charge was zeroed just before: always 200115)
    melee_sfx_play(w, e, (f32)MTV(w, e)->charge == DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES) ? 200118 : 200115, 127, 64);
}

// ref: ftMt_SpecialNEnd_Anim
static void nend_anim(World *w, Entity *e)
{
    ball_release(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
// ref: ftMt_SpecialAirNEnd_Anim: the landing lag (a free fall into it)
static void airnend_anim(World *w, Entity *e)
{
    ball_release(w, e);
    if (melee_anim_remaining(e)) return;
    f32 lag = DA(w, e, x14_MEWTWO_SHADOWBALL_LANDING_LAG);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
}

// ref: ftMt_SpecialNLoop_IASA / ftMt_SpecialNLoopFull_IASA and the air ones: A or B shoots (once the release lag is
// over, for the Loop), a shield button stores it (a roll on the ground drops it)
static void n_iasa_common(World *w, Entity *e, bool air, bool full)
{
    if (!air && melee_gate_roll(w, e)) {   // ftCo_8009917C
        ball_drop(w, e);
        return;
    }
    u32 pressed = IN(e)->pressed;
    if (!full && (pressed & PAD_A) && MV_I(e, MV_LAG) <= 0) {
        change(w, e, air ? MT_ANEND : MT_NEND, MF_NONE, 0.0F);
        set_call(e);
        return;
    }
    if (full && (pressed & PAD_A)) {
        change(w, e, air ? MT_ANEND : MT_NEND, MF_NONE, 0.0F);
        set_call(e);
        return;
    }
    if (pressed & PAD_B) {
        if (full || MV_I(e, MV_LAG) <= 0) {
            change(w, e, air ? MT_ANEND : MT_NEND, MF_NONE, 0.0F);
            set_call(e);
        }
    } else if (pressed & PAD_LR) {
        change(w, e, air ? MT_ANCANCEL : MT_NCANCEL, MF_NONE, 0.0F);
        ball_drop(w, e);
        set_call(e);
    }
}
static void nloop_iasa(World *w, Entity *e) { n_iasa_common(w, e, false, false); }
static void nloopfull_iasa(World *w, Entity *e) { n_iasa_common(w, e, false, true); }
static void airnloop_iasa(World *w, Entity *e) { n_iasa_common(w, e, true, false); }
static void airnloopfull_iasa(World *w, Entity *e) { n_iasa_common(w, e, true, true); }

// ref: ftMt_SpecialN*_Coll: the same state on the other side of a ground/air change (ftMewtwo_SpecialN_SetCall)
static void n_ground_coll(World *w, Entity *e, s32 air_ms, u32 flags)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, air_ms, flags);
    set_call(e);
}
static void n_air_coll(World *w, Entity *e, s32 ground_ms, u32 flags)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, ground_ms, flags);
    set_call(e);
}
static void nstart_coll(World *w, Entity *e) { n_ground_coll(w, e, MT_ANSTART, MF_COLL_N); }
static void nloop_coll(World *w, Entity *e) { n_ground_coll(w, e, MT_ANLOOP, MF_COLL_NLOOP); }
static void nloopfull_coll(World *w, Entity *e) { n_ground_coll(w, e, MT_ANLOOPFULL, MF_COLL_NLOOP); }
static void ncancel_coll(World *w, Entity *e) { n_ground_coll(w, e, MT_ANCANCEL, MF_COLL_N); }
static void nend_coll(World *w, Entity *e) { n_ground_coll(w, e, MT_ANEND, MF_COLL_N); }
static void airnstart_coll(World *w, Entity *e) { n_air_coll(w, e, MT_NSTART, MF_COLL_N); }
static void airnloop_coll(World *w, Entity *e) { n_air_coll(w, e, MT_NLOOP, MF_COLL_NLOOP); }
static void airnloopfull_coll(World *w, Entity *e) { n_air_coll(w, e, MT_NLOOPFULL, MF_COLL_NLOOP); }
static void airncancel_coll(World *w, Entity *e) { n_air_coll(w, e, MT_NCANCEL, MF_COLL_N); }
static void airnend_coll(World *w, Entity *e) { n_air_coll(w, e, MT_NEND, MF_COLL_N); }

// ref: ftMt_Init_OnTakeDamage (take_dmg_cb): the disable beam goes, and the ball in his hands with all but a full
// charge (the game names the pair the other way round). ftMt_Init_OnDeath2 (death2_cb): everything.
static void drop_all(World *w, Entity *e, bool keep_full)
{
    Entity *dis = item_ref(w, FV(e)->disable);
    if (dis) melee_item_destroy(w, dis);   // itMewtwoDisable_Logic67_Destroy
    FV(e)->disable = 0;
    ball_drop(w, e);
    if (!keep_full || (f32)MTV(w, e)->charge != DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES)) MTV(w, e)->charge = 0;
}
static void take_dmg(World *w, Entity *e) { drop_all(w, e, true); }
static void mt_on_ko(World *w, Entity *e)
{
    s32 ms = e->sm.id;
    bool n_state = ms >= MT_NSTART && ms <= MT_ANEND;
    bool lw_state = (ms == MT_LW || ms == MT_ALW) && FV(e)->disable;
    if (n_state || lw_state) drop_all(w, e, false);
}
// --- Kirby's Mewtwo copy (ref: ftKirby/ftkirbyspecialmewtwo.c) ------------------------------------------------------------
// ftKb_MS_MtSpecialNStart.. 500..509 (ftKb_SM_* 435.., FtMoveId_KbSpecialNMt 36)
#define KB_MT_ST(ms, name, upd, intr, phys, map) { { name, (ms) - MT_NSTART + KB_MS_MTSPECIALNSTART, -1, upd, intr, phys, map }, 435 + (ms) - MT_NSTART, 36 }
const MeleeStateDef kMeleeKbMewtwoStates[10] = {
    KB_MT_ST(MT_NSTART, "MtSpecialNStart", nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    KB_MT_ST(MT_NLOOP, "MtSpecialNLoop", nloop_anim, nloop_iasa, melee_phys_ground_friction, nloop_coll),
    KB_MT_ST(MT_NLOOPFULL, "MtSpecialNLoopFull", nloopfull_anim, nloopfull_iasa, melee_phys_ground_friction, nloopfull_coll),
    KB_MT_ST(MT_NCANCEL, "MtSpecialNCancel", ncancel_anim, NULL, melee_phys_ground_friction, ncancel_coll),
    KB_MT_ST(MT_NEND, "MtSpecialNEnd", nend_anim, NULL, melee_phys_ground_friction, nend_coll),
    KB_MT_ST(MT_ANSTART, "MtSpecialAirNStart", airnstart_anim, NULL, melee_phys_air_hitstun, airnstart_coll),
    KB_MT_ST(MT_ANLOOP, "MtSpecialAirNLoop", airnloop_anim, airnloop_iasa, melee_phys_air_hitstun, airnloop_coll),
    KB_MT_ST(MT_ANLOOPFULL, "MtSpecialAirNLoopFull", airnloopfull_anim, airnloopfull_iasa, melee_phys_air_hitstun, airnloopfull_coll),
    KB_MT_ST(MT_ANCANCEL, "MtSpecialAirNCancel", airncancel_anim, NULL, melee_phys_air_hitstun, airncancel_coll),
    KB_MT_ST(MT_ANEND, "MtSpecialAirNEnd", airnend_anim, NULL, melee_phys_air_hitstun, airnend_coll),
};
#undef KB_MT_ST
const MeleeItemDef kMeleeKbMewtwoBall = {
    .kind = IT_KIRBY_MEWTWOSHADOWBALL, .name = "kirby_mewtwoshadowball", .states = kBallStates, .nstates = 18, .load_states = 10,
    .descs = kBallDescs, .anim_frames = 1, .draw_anim = true,
    .dmg_dealt = destroy_now, .clanked = destroy_now, .absorbed = destroy_now, .hit_shield = destroy_now,
    .reflected = ball_reflected, .shield_bounced = ball_shield_bounced, .destroyed = ball_destroyed,
    .picked_up = ball_picked_up,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};
// ref: ftKb_SpecialNMt_80107568 / 80107638
void melee_kb_mt_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_mt_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
// ref: ftKb_SpecialNMt_8010709C (the hat lost, ftKb_SpecialN_800F19AC): the ball in his hand goes, and the charge
void melee_kb_mt_reset(World *w, Entity *e)
{
    ball_drop(w, e);
    MTV(w, e)->charge = 0;
}
// ref: ftKb_SpecialNMt_80107130 (a hit, ftKb_SpecialN_800F1A8C): the ball goes, the charge with it unless it is full
void melee_kb_mt_reset_hit(World *w, Entity *e)
{
    ball_drop(w, e);
    if ((f32)MTV(w, e)->charge != DA(w, e, x0_MEWTWO_SHADOWBALL_CHARGE_CYCLES)) MTV(w, e)->charge = 0;
}
void melee_kb_mt_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == MCB_MT_TAKE_DMG) melee_kb_mt_reset_hit(w, e);   // take_dmg_cb: ftKb_Init_800EE7B8
}

// ref: ftMt_Init_OnDeath: the vars a revival resets
static void mt_on_death(World *w, Entity *e)
{
    (void)w;
    MewtwoVars *v = FV(e);
    v->disable = v->held = v->charge = v->boost = 0;
}

// =====================================================================================================
// Confusion (side B, ftmewtwospecials.c)
// =====================================================================================================

// ref: ftMt_SpecialS_ReflectThink (accessory4_cb): cmd var 1 turns the reflector on (1) or off (2)
static void reflect_think(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    s32 flag = (s32)CMD_VAR(e, 1);
    if (flag == 1) {
        MeleeReflectDesc d = melee_reflect_desc(melee_special_attr(w, e) + ftMewtwoAttributes_x1C_MEWTWO_CONFUSION_REFLECTION_OFF);
        melee_reflect_create(w, e, &d, MCB_NONE);
        h->reflect_keep = 1;   // x2218_b4: "the reason Confusion cannot change ownership"
        MV_I(e, MV_REFLECTING) = 1;
        CMD_VAR(e, 1) = 0;
    } else if (flag == 2) {
        if (MV_I(e, MV_REFLECTING)) {
            e->hit.reflect.mode = 0;   // fp->reflecting = false
            h->reflect_keep = 0;
            MV_I(e, MV_REFLECTING) = 0;
        }
        CMD_VAR(e, 1) = 0;
    }
}
// ftMewtwo_SpecialS_SetReflect: a ground/air change keeps the reflector on
static void reflect_keep(World *w, Entity *e)
{
    if (!MV_I(e, MV_REFLECTING)) return;
    MeleeHit *h = H(e);
    MeleeReflectDesc d = melee_reflect_desc(melee_special_attr(w, e) + ftMewtwoAttributes_x1C_MEWTWO_CONFUSION_REFLECTION_OFF);
    melee_reflect_create(w, e, &d, MCB_NONE);
    h->reflect_keep = 1;
}

// ref: ftMewtwo_SpecialS_SetGrab / ftMt_SpecialS_SetFlags: the catch box (mask 0x40) while he holds nothing
static void s_set_grab(Entity *e)
{
    MeleeHit *h = H(e);
    if (h->victim < 0) {
        h->grab_enabled = 1;   // x221E_b6
        h->catch_mask = 0x40;  // x1A68
        h->cb_grab = MCB_MT_CAPTURE;
        h->cb_grabbed = MCB_MT_CAPTURED;
    } else {
        h->capture_mask = 0x1FF;
    }
}
static void s_set_grab_air(Entity *e)
{
    s_set_grab(e);
    if (H(e)->victim < 0) H(e)->cb_grabbed = MCB_MT_CAPTURED_AIR;
}

// ref: ftMt_SpecialS_Enter / ftMt_SpecialAirS_Enter
static void s_enter_common(World *w, Entity *e, bool air)
{
    H(e)->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    CMD_VAR(e, 1) = 0;
    MV_I(e, MV_REFLECTING) = 0;
    if (air && !FV(e)->boost) {
        SELF(e).y = DA(w, e, x18_MEWTWO_CONFUSION_AIR_BOOST);
        FV(e)->boost = 1;
    }
    change(w, e, air ? MT_AS : MT_S, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    if (air) s_set_grab_air(e);
    else s_set_grab(e);
    H(e)->cb_accessory4 = MCB_MT_REFLECT_THINK;
}
static void s_enter(World *w, Entity *e) { s_enter_common(w, e, false); }
static void air_s_enter(World *w, Entity *e) { s_enter_common(w, e, true); }

// ref: ftMewtwo_SetGrabVictim: cmd var 0 throws the one he holds (ftCo_800DE2A8) and the victim falls (ftCo_80090780)
static void s_throw_victim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) return;
    MeleeHit *h = H(e);
    Entity *v = h->victim >= 0 ? &w->entities[h->victim] : NULL;
    if (!v) return;
    h->capture_mask = 0;   // ftCommon_8007E2F4(fp, 0)
    melee_throw_release(w, e, v, true);   // ftCo_800DE2A8
    melee_damagefall_enter(w, v);         // ftCo_80090780
    CMD_VAR(e, 0) = 0;
}

static void s_anim(World *w, Entity *e)
{
    s_throw_victim(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void air_s_anim(World *w, Entity *e)
{
    s_throw_victim(w, e);
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
static void s_phys(World *w, Entity *e)
{
    melee_phys_ground_friction(w, e);
    H(e)->reflect_done = 0;   // ftColl_8007AEF8: the reflector's centre is computed again
}
static void air_s_phys(World *w, Entity *e)
{
    melee_phys_air_hitstun(w, e);
    H(e)->reflect_done = 0;
}
// ref: ftMt_SpecialS_GroundToAir / ftMt_SpecialAirS_AirToGround
static void s_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, MT_AS, MF_COLL_SLW);
    melee_clamp_air_drift(w, e);
    s_set_grab_air(e);
    H(e)->cb_accessory4 = MCB_MT_REFLECT_THINK;
    reflect_keep(w, e);
}
static void air_s_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, MT_S, MF_COLL_SLW);
    s_set_grab(e);
    H(e)->cb_accessory4 = MCB_MT_REFLECT_THINK;
    FV(e)->boost = 0;
    reflect_keep(w, e);
}

// ref: ftMt_SpecialS_SetFlags (grab_cb): the catch landed, he holds still
static void s_caught(World *w, Entity *e)
{
    (void)w;
    MeleeHit *h = H(e);
    h->capture_mask = 0x1FF;       // ftCommon_8007E2F4(fp, 0x1FF)
    melee_stop_velocities(e);      // ftCommon_8007E2FC
    h->grab_enabled = 0;           // x221E_b6 = 0
    h->no_cape_turn = 1;           // x2222_b2
}

// ref: ftCo_CaptureMewtwo.c:ftCo_800BCF18 / ftCo_800BD000 (grabbed_cb): the victim takes ThrownMewtwo's pose
// from Mewtwo's own animations (CaptureMewtwo 301 is a state it leaves at once)
enum { CO_MS_CAPTUREMEWTWO = 301, CO_MS_CAPTUREMEWTWOAIR, CO_MS_THROWNMEWTWO, CO_MS_THROWNMEWTWOAIR };
enum { CO_SM_THROWNMEWTWO = 292, CO_SM_THROWNMEWTWOAIR };
static void s_captured(World *w, Entity *g, Entity *v, bool air)
{
    MeleeHit *h = H(v);
    // ftCo_ReleaseItemAndVictim: no items, no fighter of ours held in these scenarios
    h->hitlag_partner = h->victim = entity_index(w, g);
    h->holding = 0;
    h->x221B_b7 = 0;
    v->posture.facing = g->posture.facing;
    melee_pin_xrotn(w, v);              // ftCo_800DB368
    melee_to_air(v);                    // ftCommon_8007D5D4
    melee_stop_velocities(v);           // ftCommon_8007E2FC
    melee_change_motion_src(w, v, air ? CO_MS_THROWNMEWTWOAIR : CO_MS_THROWNMEWTWO, MF_NONE, 0.0F, 1.0F, 0.0F, g);
    H(v)->cb_accessory1 = MCB_THROWN_ACC;   // ftCo_800DE508: our position is XRotN's
    H(v)->capture_mask = 0x1FF;
    melee_anim_step(w, v);
}

// the victim's states (common ids, here for the shared special-state table): no callbacks of their own
const MeleeStateDef *melee_capturemewtwo_state_def(s32 msid)
{
    static const MeleeStateDef k[4] = {
        { { "CaptureMewtwo", CO_MS_CAPTUREMEWTWO, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT },
        { { "CaptureMewtwoAir", CO_MS_CAPTUREMEWTWOAIR, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT },
        { { "ThrownMewtwo", CO_MS_THROWNMEWTWO, -1, NULL, NULL, NULL, NULL }, CO_SM_THROWNMEWTWO, MOVE_DEFAULT },
        { { "ThrownMewtwoAir", CO_MS_THROWNMEWTWOAIR, -1, NULL, NULL, NULL, NULL }, CO_SM_THROWNMEWTWOAIR, MOVE_DEFAULT },
    };
    return msid >= CO_MS_CAPTUREMEWTWO && msid <= CO_MS_THROWNMEWTWOAIR ? &k[msid - CO_MS_CAPTUREMEWTWO] : NULL;
}

// =====================================================================================================
// Disable (down B, ftmewtwospeciallw.c; itmewtwodisable.c)
// =====================================================================================================

// itMDisableAttributes: x0 life, x4 the speed
enum { DA_LIFE = 0x0, DA_SPEED = 0x4 };

// ref: itmewtwodisable.c:itMewtwodisable_UnkMotion0_Anim: Item_TickLifetime (the check, then the count)
static bool dis_anim(World *w, Entity *it)
{
    (void)w;
    if (it->art.life <= 0.0F) return true;
    it->art.life -= 1.0F;
    return false;
}
// ref: itmewtwodisable.c:itMewtwodisable_UnkMotion0_Coll: a wall or ceiling ends it
static bool dis_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air(w, it);   // it_8026D9A0
    return (mask & (SM_COLL_LWALL | SM_COLL_RWALL | SM_COLL_CEIL)) != 0;
}
static bool dis_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    v->x = -v->x * it->art.speed_mul;
    v->y = -v->y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;   // it_80273030
    return false;
}
// itMDisable_ItemVars: the fighter who made it (not the owner a reflect would change)
typedef struct Disable { s32 owner; } Disable;
_Static_assert(sizeof(Disable) <= sizeof(((MeleeItem *)0)->vars), "Disable");
static Disable *DB(Entity *it) { return (Disable *)melee_item(it)->vars; }

// ref: itMewtwoDisable_Logic67_Destroyed (ftMt_SpecialLw_ClearDisableGObj): Mewtwo forgets it
static void dis_destroyed(World *w, Entity *it)
{
    Entity *o = fighter_ref(w, DB(it)->owner);
    if (o) FV(o)->disable = 0;
    DB(it)->owner = 0;
}

static const MeleeItemState kDisableStates[1] = { { dis_anim, NULL, dis_coll } };
static const MeleeItemDef kDisable = {
    .kind = IT_MEWTWO_DISABLE, .name = "mewtwo_disable", .states = kDisableStates, .nstates = 1, .load_states = 1,
    .dmg_dealt = destroy_now, .clanked = destroy_now, .absorbed = destroy_now, .hit_shield = destroy_now,
    .shield_bounced = destroy_now, .reflected = dis_reflected, .destroyed = dis_destroyed, .draw_anim = true, .anim_frames = 1,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE,
};

static void lw_clear(World *w, Entity *e)   // the disable beam is gone (itMewtwoDisable_Logic67_Destroy)
{
    Entity *dis = item_ref(w, FV(e)->disable);
    if (dis) melee_item_destroy(w, dis);
    FV(e)->disable = 0;
}

// ref: ftMt_SpecialLw_CreateDisable (accessory4_cb): cmd var 0 fires the beam from L3rdNb, offset by x80 / x84
static void lw_create(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) return;
    Vec3 p = melee_joint_point(w, e, PART_L3RDNB, v3(0.0F, 0.0F, 0.0F));
    p.x += DA(w, e, x80_MEWTWO_DISABLE_OFFSET_X) * FACING(e);
    p.y += DA(w, e, x84_MEWTWO_DISABLE_OFFSET_Y);   // (z stays the joint's)
    MeleeItemSpawn sp = { IT_MEWTWO_DISABLE, e, p, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);   // itMewtwoDisable_Logic67_SpawnMewtwoDisable
    if (it) {
        DB(it)->owner = ref_of(w, e);
        SELF(it) = v3(be_f32(melee_item_special(w, it) + DA_SPEED) * melee_item(it)->facing, 0.0F, 0.0F);
        melee_item_set_lifetime(w, it, be_f32(melee_item_special(w, it) + DA_LIFE));
        melee_item_set_state(w, it, 0);
        FV(e)->disable = ref_of(w, it);
        H(e)->cb_take_dmg = MCB_MT_TAKE_DMG;   // ftMewtwo_SpecialLw_SetCall
    }
    CMD_VAR(e, 0) = 0;
}

// ref: ftMt_SpecialLw_Enter / ftMt_SpecialAirLw_Enter
static void lw_enter_common(World *w, Entity *e, bool air)
{
    H(e)->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    FV(e)->disable = 0;
    if (air) SELF(e).y = 0.0F;
    change(w, e, air ? MT_ALW : MT_LW, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = MCB_MT_CREATE_DISABLE;
}
static void lw_enter(World *w, Entity *e) { lw_enter_common(w, e, false); }
static void air_lw_enter(World *w, Entity *e) { lw_enter_common(w, e, true); }

static void lw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    lw_clear(w, e);
    melee_wait_enter(w, e, 0.0F);
}
static void air_lw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    lw_clear(w, e);
    melee_fall_enter(w, e);
}
// ref: ftMt_SpecialAirLw_Phys: his own gravity, then the air friction
static void air_lw_phys(World *w, Entity *e)
{
    melee_fall_step(e, DA(w, e, x78_MEWTWO_DISABLE_GRAVITY), DA(w, e, x7C_MEWTWO_DISABLE_TERMINAL_VELOCITY));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}
// ref: ftMt_SpecialLw_GroundToAir / ftMt_SpecialAirLw_AirToGround
static void lw_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, MT_ALW, MF_COLL_SLW);
    SELF(e).y = 0.0F;
    H(e)->cb_accessory4 = MCB_MT_CREATE_DISABLE;
    if (FV(e)->disable) H(e)->cb_take_dmg = MCB_MT_TAKE_DMG;
    melee_clamp_air_drift(w, e);
}
static void air_lw_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, MT_LW, MF_COLL_SLW);
    H(e)->cb_accessory4 = MCB_MT_CREATE_DISABLE;
    if (FV(e)->disable) H(e)->cb_take_dmg = MCB_MT_TAKE_DMG;
}

// =====================================================================================================
// the row
// =====================================================================================================

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_MT_TAKE_DMG: take_dmg(w, e); break;
    case MCB_MT_REFLECT_THINK: reflect_think(w, e); break;
    case MCB_MT_CREATE_DISABLE: lw_create(w, e); break;
    case MCB_MT_CAPTURE: s_caught(w, e); break;
    case MCB_MT_CAPTURED: if (other) s_captured(w, e, other, false); break;
    case MCB_MT_CAPTURED_AIR: if (other) s_captured(w, e, other, true); break;
    default:
        melee_tele_callback(w, e, id);
        break;
    }
}

static void on_motion(World *w, Entity *e, u32 mflags)
{
    melee_tele_on_motion(w, e, mflags);
}

#define ST(id, name, sm, move, a, i, p, c) [(id) - MS_COUNT] = { { name, id, -1, a, i, p, c }, sm, move }
static const MeleeStateDef kMewtwoStates[MT_END_ - MS_COUNT] = {
    ST(MT_NSTART, "SpecialNStart", MT_SM(MT_NSTART), MOVE_N, nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    ST(MT_NLOOP, "SpecialNLoop", MT_SM(MT_NLOOP), MOVE_N, nloop_anim, nloop_iasa, melee_phys_ground_friction, nloop_coll),
    ST(MT_NLOOPFULL, "SpecialNLoopFull", MT_SM(MT_NLOOPFULL), MOVE_N, nloopfull_anim, nloopfull_iasa,
       melee_phys_ground_friction, nloopfull_coll),
    ST(MT_NCANCEL, "SpecialNCancel", MT_SM(MT_NCANCEL), MOVE_N, ncancel_anim, NULL, melee_phys_ground_friction, ncancel_coll),
    ST(MT_NEND, "SpecialNEnd", MT_SM(MT_NEND), MOVE_N, nend_anim, NULL, melee_phys_ground_friction, nend_coll),
    ST(MT_ANSTART, "SpecialAirNStart", MT_SM(MT_ANSTART), MOVE_N, airnstart_anim, NULL, melee_phys_air_hitstun,
       airnstart_coll),
    ST(MT_ANLOOP, "SpecialAirNLoop", MT_SM(MT_ANLOOP), MOVE_N, airnloop_anim, airnloop_iasa, melee_phys_air_hitstun,
       airnloop_coll),
    ST(MT_ANLOOPFULL, "SpecialAirNLoopFull", MT_SM(MT_ANLOOPFULL), MOVE_N, airnloopfull_anim, airnloopfull_iasa,
       melee_phys_air_hitstun, airnloopfull_coll),
    ST(MT_ANCANCEL, "SpecialAirNCancel", MT_SM(MT_ANCANCEL), MOVE_N, airncancel_anim, NULL, melee_phys_air_hitstun,
       airncancel_coll),
    ST(MT_ANEND, "SpecialAirNEnd", MT_SM(MT_ANEND), MOVE_N, airnend_anim, NULL, melee_phys_air_hitstun, airnend_coll),
    ST(MT_S, "SpecialS", MT_SM(MT_S), MOVE_S, s_anim, NULL, s_phys, s_coll),
    ST(MT_AS, "SpecialAirS", MT_SM(MT_AS), MOVE_S, air_s_anim, NULL, air_s_phys, air_s_coll),
    MELEE_TELE_STATES(MT_HISTART, 307, 309, 308, 310, 309, 311),
    ST(MT_LW, "SpecialLw", 312, MOVE_LW, lw_anim, NULL, melee_phys_ground_friction, lw_coll),
    ST(MT_ALW, "SpecialAirLw", 313, MOVE_LW, air_lw_anim, NULL, air_lw_phys, air_lw_coll),
};
#undef ST

static const MeleeItemDef *const kMewtwoItems[] = { &kDisable, &kBall };   // ftData.x48_items: Disable, Shadow Ball

const MeleeSpecials kMeleeSpecialsMewtwo = {
    .special_n = n_enter,
    .special_air_n = air_n_enter,
    .special_s = s_enter,
    .special_air_s = air_s_enter,
    .special_hi = melee_tele_enter,
    .special_air_hi = melee_tele_air_enter,
    .special_lw = lw_enter,
    .special_air_lw = air_lw_enter,
    .states = kMewtwoStates,
    .nstates = SM_ARRAY_COUNT(kMewtwoStates),
    .jump_aerial = melee_jump_aerial_rise,              // ftMt_JumpAerial_Enter
    .state_override = melee_jumpaerial_override_rise,   // ftCo_JumpAerial_Phys_Cb
    .callback = callback,
    .on_motion = on_motion,
    .on_ko = mt_on_ko,
    .on_death = mt_on_death,
    .items = kMewtwoItems,
    .nitems = SM_ARRAY_COUNT(kMewtwoItems),
};
