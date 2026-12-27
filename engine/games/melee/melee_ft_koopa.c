// melee_ft_koopa.c — Bowser's own code (ref: melee src/melee/ft/kinds/ftKoopa):
//   - Fire Breath (neutral B, ftkoopaspecialn.c; its flames itkoopaflame.c): a flame every third frame while B is
//     held, thrown from the mouth at a random speed and angle, each one slowing with the fuel that runs down while
//     he breathes (x222C the speed, x2230 the size) and comes back when he doesn't (ftKp_SpecialLw_80134D78);
//   - Koopa Klaw (side B, ftkoopaspecials.c): the grab, the bite and pummel, the forward and back throws, in the
//     air too; the held fighter's states (ftCo_CaptureDamageKoopa.c, ftCo_CaptureWaitKoopa.c, ftCo_ThrownKoopa.c)
//     are here too;
//   - Whirling Fortress (up B, ftkoopaspecialhi.c): the spin on the ground (driven by the stick) and in the air
//     (a slow fall, then the rise by the animation), its shell's intangible hurtboxes (ftKp_SpecialN_80135780);
//   - Bowser Bomb (down B, ftkoopaspeciallw.c): the hop, the drop to the floor and the landing hit.
// Effects, sounds, camera quakes and the model's shell are presentation and left out.
#include "melee_kirby.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
// ftKoopaAttributes (ref: ftKoopa/types.h) read by offset
#define KA(w, e, off) be_f32(melee_special_attr((w), (e)) + (off))

// ftKp_MS_* from ftCo_MS_Count (341); ftKp_SM_* from ftCo_SM_Count (295), the shared submotions listed
enum {
    KP_MS_NSTART = MS_COUNT, KP_MS_N, KP_MS_NEND, KP_MS_AIRNSTART, KP_MS_AIRN, KP_MS_AIRNEND, KP_MS_SSTART, KP_MS_SHIT0_0,
    KP_MS_SHIT1, KP_MS_SHIT0_1, KP_MS_SENDF, KP_MS_SENDB, KP_MS_AIRSSTART, KP_MS_AIRSHIT0_0, KP_MS_AIRSHIT1,
    KP_MS_AIRSHIT0_1, KP_MS_AIRSENDF, KP_MS_AIRSENDB, KP_MS_HI, KP_MS_AIRHI, KP_MS_LW, KP_MS_AIRLW, KP_MS_LWLANDING,
    KP_MS_COUNT, KP_MS_SELFCOUNT = KP_MS_COUNT - MS_COUNT,
};
enum {
    KP_SM_NSTART = 295, KP_SM_N, KP_SM_NEND, KP_SM_AIRNSTART, KP_SM_AIRN, KP_SM_AIRNEND, KP_SM_SSTART, KP_SM_SHIT0,
    KP_SM_SHIT1, KP_SM_SENDF, KP_SM_SENDB, KP_SM_AIRSSTART, KP_SM_AIRSHIT0, KP_SM_AIRSHIT1, KP_SM_AIRSENDF,
    KP_SM_AIRSENDB, KP_SM_HI, KP_SM_AIRHI, KP_SM_LW, KP_SM_AIRLW, KP_SM_LWLANDING,
};
enum { MOVE_N = 18, MOVE_S = 19, MOVE_HI = 20, MOVE_LW = 21 };   // FtMoveId

// mv.kp (ref: ftKoopa/types.h; the union starts at fp+0x2340): the spin's frame counter is mv.co.walk.middle_anim_frame
// (0xC, which Enter clears through capturekoopa.xC); specials.x10 (0x10) is "on the ground" for the spin
enum { MV_SPIN = 0xC, MV_SPIN_GROUND = 0x10 };

// the up B's / down B's attributes (offsets in ftKoopaAttributes)
enum {
    A_HI_VEL_Y = 0x54, A_HI_GRAV = 0x58, A_HI_TERMINAL = 0x5C, A_HI_GR_MAX = 0x60, A_HI_AIR_MAX = 0x64, A_HI_GR_ACCEL = 0x68,
    A_HI_AIR_ACCEL = 0x6C, A_HI_LAG = 0x7C,
    A_LW_VEL_X = 0x80, A_LW_VEL_Y = 0x84, A_LW_FRICTION = 0x88, A_LW_GRAV = 0x8C, A_LW_TERMINAL = 0x90, A_LW_MIN_VY = 0x94,
};

// ref: ft_081B.c:ft_80082708 / ft_800827A0 / ft_80081D0C
static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }

// ref: ftcommon.c:ftCommon_ClampSelfVelX / ftCommon_ClampGroundVel
static void clamp_self_x(Entity *e, f32 max)
{
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}
static void clamp_ground_vel(Entity *e, f32 max)
{
    if (GRV(e) < -max) GRV(e) = -max;
    else if (GRV(e) > max) GRV(e) = max;
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_AccelToVel / ftCommon_CalcGroundAccel_AccelToVel (the stick-driven target)
static f32 accel_to_vel(f32 vel, f32 accel, f32 target)
{
    if (target == 0.0F) return -vel;
    if (!(vel * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (vel + accel > target) accel = target - vel;
        } else if (vel + accel < target) {
            accel = target - vel;
        }
    }
    return accel;
}

// ref: ftcommon.c:ftCommon_CalcGroundAccel_AccelToLStickX (threshold 0)
static void ground_accel_to_lstick(Entity *e, f32 accel_max, f32 target_max)
{
    GACC1(e) = accel_to_vel(GRV(e), LSX(e) * accel_max, LSX(e) * target_max);
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DriftSimple (threshold 0)
static void drift_simple(World *w, Entity *e, f32 accel_max, f32 target_max)
{
    melee_self_accel_to_vel(w, e, SELF(e).x, LSX(e) * accel_max, LSX(e) * target_max, ATTR(w, e, aerial_friction));
}

// ref: ft_084E.c:ft_80085134 (TransN as the air velocity)
static void root_air(Entity *e)
{
    SELF(e).x = X(e)->transn_off.z * FACING(e);
    SELF(e).y = X(e)->transn_off.y;
}

static void wait_end(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

// ref: ftColl_8007B128: the first hurtbox on the joint
static void hurt_bone(Entity *e, s32 bone, s32 state)
{
    for (u32 i = 0; i < e->hit.body.nhurt && i < SM_HURTBOXES; i++)
        if (e->hit.hurt[i].bone == (s16)bone) {
            e->hit.hurt[i].state = (u8)(state + 1);
            return;
        }
}

// ref: ftKp_SpecialN_80135780: while the script's flag is up (cmd_vars[2] on the ground, [1] in the air) the shell's
// parts take no hits; otherwise every hurtbox is normal again
static void shell_hurtboxes(Entity *e)
{
    static const s32 kShell[] = { 0x37, 0x30, 0x3C, 0x21, 0x3D, 0x22, 0xF, 6, 0x10, 7, 0x13, 0xA };
    bool on = e->situation == SM_GROUND ? (CMD_VAR(e, 2) & 1) : (CMD_VAR(e, 1) & 1);
    if (on) {
        for (u32 i = 0; i < SM_ARRAY_COUNT(kShell); i++) hurt_bone(e, kShell[i], 2);   // HurtCapsule_Intangible
    } else {
        melee_hurt_set_all(e, 0);   // ftColl_8007B0C0(Enabled)
    }
}

// =====================================================================================================
// Neutral B: Fire Breath (ref: ftkoopaspecialn.c, itkoopaflame.c)
// =====================================================================================================

enum { IT_KOOPA_FLAME = 100 };   // ItemKind (ref: it/forward.h)
enum { PAD_B = 1u << 9 };
// ftKoopaAttributes: x4 flame_limit, x8 / xC the fuel's recharge per frame, x10 / x18 its tops, x14 / x1C its bottoms,
// x20 the quake's period, x24 / x28 the mouth's offset
enum {
    A_FLAME_LIMIT = 0x4, A_RECHARGE_SPEED = 0x8, A_RECHARGE_SCALE = 0xC, A_MAX_SPEED = 0x10, A_MIN_SPEED = 0x14,
    A_MAX_SCALE = 0x18, A_MIN_SCALE = 0x1C, A_QUAKE_PERIOD = 0x20, A_MOUTH_X = 0x24, A_MOUTH_Y = 0x28,
};
#define KAI(w, e, off) be_s32(melee_special_attr((w), (e)) + (off))
// mv.kp.specialn (fp+0x2340): x0 the three-frame cycle, x4 the stream's id, facing_dir the last direction picked,
// flame_timer, x10 the loops left before B may let go, x14 the flame count (a new attack instance every 12), x18 the
// quake's counter
enum { MV_N_CYCLE = 0x0, MV_N_STREAM = 0x4, MV_N_DIR = 0x8, MV_N_TIMER = 0xC, MV_N_LOOPS = 0x10, MV_N_COUNT = 0x14,
       MV_N_QUAKE = 0x18 };

// Fighter.u.kp (ref: ftKoopa/types.h) in sm.inst: the fuel of the flames' speed and of their size
typedef struct KoopaVars {
    u32 _dead_state[4];   // (the first 16 bytes of sm.inst are the death states' timer and phase: MV offsets 0x40..)
    f32 fuel_speed;   // x222C
    f32 fuel_scale;   // x2230
    u32 streams;      // streams begun (Item_8026AE60's count, per fighter: ids are made unique with the entity)
} KoopaVars;
_Static_assert(sizeof(KoopaVars) <= sizeof(((Entity *)0)->sm.inst), "KoopaVars");
static KoopaVars *FV(Entity *e) { return (KoopaVars *)e->sm.inst; }

// Kirby with Bowser's hat (ref: ftKirby/ftkirbyspecialkoopa.c) breathes the same fire under his own motion ids (ftKb_MS_KpSpecialN*
// 443..448), his attribute block (specialn_kp_*: Bowser's x4..x28 at +0x114), his mouth (parts[12]), his own flame kind
// (It_Kind_Kirby_KoopaFlame from the hat file) and the fuel in his copy variables (u.kb.x84, x88)
static bool kb_kp(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
#define KB_MS_KPSPECIALNSTART 443
static s32 kms(const World *w, const Entity *e, s32 ms) { return kb_kp(w, e) ? ms - KP_MS_NSTART + KB_MS_KPSPECIALNSTART : ms; }
#define NKA(w, e, off) be_f32(melee_special_attr((w), (e)) + (kb_kp((w), (e)) ? 0x114 : 0) + (off))
#define NKAI(w, e, off) be_s32(melee_special_attr((w), (e)) + (kb_kp((w), (e)) ? 0x114 : 0) + (off))
typedef struct KpFuel { f32 fuel_speed, fuel_scale; u32 streams; } KpFuel;
_Static_assert(offsetof(KoopaVars, fuel_scale) == offsetof(KoopaVars, fuel_speed) + 4 &&
               offsetof(KoopaVars, streams) == offsetof(KoopaVars, fuel_speed) + 8, "KpFuel");
static KpFuel *KPV(const World *w, Entity *e)
{
    return kb_kp(w, e) ? (KpFuel *)(void *)&melee_kb_copy_vars(e)->kp : (KpFuel *)(void *)&FV(e)->fuel_speed;
}

// ref: item.c:Item_8026AE60 — a new id for a stream of flames (their ignoreItemID)
static u32 new_stream(World *w, Entity *e)
{
    return ((u32)(entity_index(w, e) + 1) << 16) | (++KPV(w, e)->streams & 0xFFFFu);
}

// ref: ftkoopa.c:ftKp_Init_OnDeath (every spawn): the fuel is full
static void on_death(World *w, Entity *e)
{
    KPV(w, e)->fuel_speed = NKA(w, e, A_MAX_SPEED);   // (ftKb_SpecialN_800F190C sets Kirby's x84 / x88 the same way)
    KPV(w, e)->fuel_scale = NKA(w, e, A_MAX_SCALE);
}

// ref: ftkoopaspecialn.c:ftKp_SpecialLw_80134D78 (ftData_UnkMotionStates3, each frame): outside the breath it comes back
static void per_frame(World *w, Entity *e)
{
    if (e->sm.id >= kms(w, e, KP_MS_NSTART) && e->sm.id <= kms(w, e, KP_MS_AIRNEND)) return;   // (Kirby's: ftKb_SpecialNKp_800FA7D4)
    KpFuel *v = KPV(w, e);
    v->fuel_speed += NKA(w, e, A_RECHARGE_SPEED);
    if (v->fuel_speed > NKA(w, e, A_MAX_SPEED)) v->fuel_speed = NKA(w, e, A_MAX_SPEED);
    v->fuel_scale += NKA(w, e, A_RECHARGE_SCALE);
    if (v->fuel_scale > NKA(w, e, A_MAX_SCALE)) v->fuel_scale = NKA(w, e, A_MAX_SCALE);
}

// --- the flame (ref: itkoopaflame.c) ----------------------------------------------------------------

// itKoopaFlame_ItemVars (Item.xDD4_itemVar.koopaflame): xC_direction (the way the flame is pushed along surfaces),
// x18_vel (its velocity, normalized), x24_angle, x28_speed, x3C_scale, x40_frame_counter
typedef MeleeFlame Flame;   // (melee_item.h: shared with the Fire Flower's flame)
_Static_assert(sizeof(Flame) <= sizeof(((MeleeItem *)0)->vars), "Flame");
static Flame *FL(Entity *it) { return (Flame *)melee_item(it)->vars; }
#define FA(w, it, off) be_f32(melee_item_special((w), (it)) + (off))   // itKoopaFlame_Attributes

// Item_ClampAngle (it/kinds/inlines.h; the Reverse variant tests the other end first, which gives the same result)
static void clamp_angle(f32 *a)
{
    while ((f64)*a < -MELEE_PI) *a = (f32)((f64)*a + 2.0 * MELEE_PI);
    while ((f64)*a > MELEE_PI) *a = (f32)((f64)*a - 2.0 * MELEE_PI);
}

// ref: lbvector.c:lbVector_Normalize
static void normalize(Vec3 *v)
{
    f32 len = sm_sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    if (len == 0.0F) return;
    f32 inv = 1.0F / len;
    v->x *= inv, v->y *= inv, v->z *= inv;
}

// ref: itKoopaFlame_UnkMotion0_Anim: the hitbox takes the fuel's scale; its hitbox stops after x4 frames and the
// flame after its life
static bool flame_anim(World *w, Entity *it)
{
    Flame *f = FL(it);
    MeleeItem *m = melee_item(it);
    if (it->hit.hb[0].state != SM_HB_OFF) {
        const MeleeArticle *ar = melee_item_article(w, it);
        it->hit.hb[0].radius = m->hit_size * (1.0F / (ar ? ar->scl : 1.0F)) * f->scale;
    }
    // (HSD_JObjSetScale on the root joint is the flame's model; the hit tests use Item.scl, which stays)
    m->model_scale = f->scale;
    f->frames++;
    if ((f32)f->frames > FA(w, it, 0x4))
        for (u32 i = 0; i < 4; i++) melee_item_hitbox_off(it, i);   // it_802725D4
    if (!f->spawned) {   // efSync_Spawn(1243 + x48_gfx, gobj, jobj): the fire, on the flame, scaled by it
        f->spawned = 1;
        melee_gfx_joint(w, it, (u32)(0x4DB + f->gfx), MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
    }
    it->art.life -= 1.0F;   // it_80273130
    return it->art.life <= 0.0F;
}

// ref: itKoopaFlame_UnkMotion0_Phys (itLgunbeam_UnkMotion0_Phys the same)
void melee_flame_phys(World *w, Entity *it)
{
    (void)w;
    Flame *f = FL(it);
    SELF(it).x = f->vel.x = f->speed * melee_sinf(f->angle);
    SELF(it).y = f->vel.y = f->speed * melee_cosf(f->angle);
    SELF(it).z = f->vel.z = 0.0F;
    normalize(&f->vel);
}

// ref: itKoopaFlame_Update_Direction / itKoopaFlame_Update_Angle (it_802993E0 / it_80299528 the Fire Flower's: its direction
// from nothing each time, `fresh`)
static void flame_slide(Entity *it, u32 mask, bool fresh)
{
    Flame *f = FL(it);
    Vec3 dir = fresh ? v3(0.0F, 0.0F, 0.0F) : f->dir;
    clamp_angle(&f->angle);
    if (mask & SM_COLL_FLOOR) dir.x += it->coll.floor_normal.x, dir.y += it->coll.floor_normal.y;
    if (mask & SM_COLL_CEIL) dir.x += it->coll.ceil_normal.x, dir.y += it->coll.ceil_normal.y;
    if (mask & SM_COLL_LWALL) dir.x += it->coll.lwall_normal.x, dir.y += it->coll.lwall_normal.y;
    if (mask & SM_COLL_RWALL) dir.x += it->coll.rwall_normal.x, dir.y += it->coll.rwall_normal.y;
    normalize(&dir);
    f->dir = dir;
    f32 d = melee_atan2f(f->vel.x, f->vel.y) - melee_atan2f(f->dir.x, f->dir.y);
    while ((f64)d > MELEE_PI) d = (f32)((f64)d - 2.0 * MELEE_PI);
    while ((f64)d < -MELEE_PI) d = (f32)((f64)d + 2.0 * MELEE_PI);
    f32 turn = 0.0F;
    if (d != 0.0F) {
        f32 len = sm_sqrtf(f->dir.x * f->dir.x + f->dir.y * f->dir.y) * sm_sqrtf(f->vel.x * f->vel.x + f->vel.y * f->vel.y);
        f32 ang = 0.0F;   // lbVector_Angle
        if (len > 0.0000000001F) {
            f32 c = (f->dir.x * f->vel.x + f->dir.y * f->vel.y) / len;
            if (c > 1.0F) c = 1.0F;
            if (c < -1.0F) c = -1.0F;
            ang = melee_acosf(c);
        }
        f32 a = sm_absf(d);
        f32 k = (f64)a < MELEE_PI_2 ? (f32)(0.02F * (f64)a / MELEE_PI) : (f32)(0.5F * (f64)a / MELEE_PI);
        turn = ang * (d < 0.0F ? -k : k);
    }
    f->angle -= turn;
    clamp_angle(&f->angle);
}

// ref: itKoopaFlame_UnkMotion0_Coll (itLgunbeam_UnkMotion0_Coll): an ECB of 3 every way (CollData.ecb_source set each frame), slid
// along what it meets
bool melee_flame_coll(World *w, Entity *it, bool fresh)
{
    Flame *f = FL(it);
    clamp_angle(&f->angle);
    u32 mask = melee_item_collide_air_src(w, it, 3.0F, 3.0F, 3.0F, 3.0F);
    if (mask) flame_slide(it, mask, fresh);
    return false;
}
static bool flame_coll(World *w, Entity *it) { return melee_flame_coll(w, it, false); }

// ref: itKoopaFlame_Logic111_Reflected
static bool flame_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Flame *f = FL(it);
    f->angle = (f32)((f64)f->angle + MELEE_PI);
    clamp_angle(&f->angle);
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    SELF(it).x = -SELF(it).x;
    SELF(it).y = -SELF(it).y;
    return false;
}

// ref: itKoopaFlame_Logic111_ShieldBounced (lbVector_Mirror about the shield's normal)
static bool flame_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Flame *f = FL(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    v->z = 0.0F;
    f->angle = melee_atan2f(v->y, v->x);
    clamp_angle(&f->angle);
    return false;
}

static bool keep_going(World *w, Entity *it) { (void)w, (void)it; return false; }
static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }

static const MeleeItemState kFlameStates[1] = { { flame_anim, melee_flame_phys, flame_coll } };
static const MeleeItemDef kFlame = {
    .kind = IT_KOOPA_FLAME, .name = "koopa_flame", .states = kFlameStates, .nstates = 1, .load_states = 1,
    .dmg_dealt = keep_going, .clanked = keep_going, .hit_shield = keep_going, .absorbed = destroy_now,
    .reflected = flame_reflected, .shield_bounced = flame_shield_bounced,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};
static const MeleeItemDef *const kKoopaItems[] = { &kFlame };

// ref: itKoopaFlame_Spawn
static void flame_spawn(World *w, Entity *e, Vec3 pos, u32 ignore_id)
{
    pos.z = 0.0F;   // Item_InitSpawnPositionFromParent
    MeleeItemSpawn sp = { kb_kp(w, e) ? IT_KIRBY_KOOPAFLAME : IT_KOOPA_FLAME, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    Flame *f = FL(it);
    melee_item(it)->ignore_id = ignore_id;   // SpawnItem.x40 -> xAC4_ignoreItemID
    melee_item_set_lifetime(w, it, FA(w, it, 0x0));   // it_80275158
    // the fuel as the s32 arguments the game passes, over the tops as s32
    f32 base_speed = (f32)(s32)KPV(w, e)->fuel_speed / (f32)(s32)NKA(w, e, A_MAX_SPEED);
    f->scale = (f32)(s32)KPV(w, e)->fuel_scale / (f32)(s32)NKA(w, e, A_MAX_SCALE);
    f32 rng = (f32)(rng_gameplay(w, entity_index(w, it), "kp_flame", 0) & 0xFFFFu) / 65536.0F;   // HSD_Randf
    f32 min = FA(w, it, 0x8);
    f32 range = FA(w, it, 0xC) - min;
    f->speed = base_speed * (range * rng + min);
    rng = (f32)(rng_gameplay(w, entity_index(w, it), "kp_flame", 0) & 0xFFFFu) / 65536.0F;
    range = FA(w, it, 0x14) - FA(w, it, 0x10);
    f->angle = range * rng + FA(w, it, 0x10);
    f->angle = melee_item(it)->facing == 1.0F ? f->angle : -f->angle;
    clamp_angle(&f->angle);
    f->frames = 0;
    f->spawned = 0;
    f->gfx = MV_I(e, MV_N_DIR);
    f->dir = v3(melee_item(it)->facing, 0.0F, 0.0F);
    // itKoopaFlame_Setup: the state, its velocity, and the collision set up from a step back
    melee_item_set_state(w, it, 0);
    melee_flame_phys(w, it);
    melee_item(it)->coll_cur = v3(pos.x - SELF(it).x, pos.y - SELF(it).y, pos.z);   // pos -= vel; it_8026D9A0
}

// ref: ftKp_SpecialLw_80134ACC: one flame from the mouth (joint 48)
static void flame_breathe(World *w, Entity *e)
{
    static const u8 kDirs[96] = {   // ftKp_Init_803CF2A0
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        0, 0, 0, 0, 0, 0, 0, 0, 3, 3, 3, 3, 3, 3, 3, 3, 0, 0, 0, 0, 0, 0, 0, 0, 3, 3, 3, 3, 3, 3, 3, 3,
        1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2,
    };
    // (Kirby's, ftKb_SpecialNKp_800FA588: parts[12] at (0, 0.5, 3))
    Vec3 v = kb_kp(w, e) ? melee_joint_point(w, e, 12, v3(0.0F, 0.5F, 3.0F)) : melee_joint_point(w, e, 48, v3(0.0F, 0.0F, 0.0F));
    v.x += 1.0F * (NKA(w, e, A_MOUTH_X) * FACING(e));   // x34_scale.y is 1 for every fighter here
    v.y += NKA(w, e, A_MOUTH_Y) * 1.0F;
    // the direction pick (ftKp_SpecialN_80134ACC_inline): HSD_Randi(0x20) draws, in the game's order
    s32 ent = entity_index(w, e);
    s32 dir;
    switch (MV_I(e, MV_N_DIR)) {
    case 1:
    case 2: dir = kDirs[rng_gameplay(w, ent, kb_kp(w, e) ? "kp_dir_kb" : "kp_dir", 0x20) + 0x20]; break;
    default:
        if (kDirs[rng_gameplay(w, ent, kb_kp(w, e) ? "kp_dir_kb" : "kp_dir", 0x20)] == 0) dir = kDirs[rng_gameplay(w, ent, kb_kp(w, e) ? "kp_dir_kb" : "kp_dir", 0x20) + 0x20];
        else dir = kDirs[rng_gameplay(w, ent, kb_kp(w, e) ? "kp_dir_kb" : "kp_dir", 0x20) + 0x40];
        break;
    }
    MV_I(e, MV_N_DIR) = dir;   // (it also names the flame's effect, presentation)
    flame_spawn(w, e, v, (u32)MV_I(e, MV_N_STREAM));
    if (MV_I(e, MV_N_COUNT) == 0) {
        MV_I(e, MV_N_STREAM) = (s32)new_stream(w, e);   // Item_8026AE60
        melee_new_attack_instance(w, e);                 // ft_80089824 / ft_800892A0
    }
    MV_I(e, MV_N_COUNT) = (MV_I(e, MV_N_COUNT) + 1) % 12;
}

// --- the states ---------------------------------------------------------------------------------------

// ref: ftKp_SpecialN_Enter_inline
static void n_reset(World *w, Entity *e)
{
    MV_I(e, MV_N_CYCLE) = 0;
    MV_I(e, MV_N_STREAM) = (s32)new_stream(w, e);
    MV_I(e, MV_N_DIR) = 0;
    MV_I(e, MV_N_LOOPS) = 1;
    MV_I(e, MV_N_COUNT) = 0;
    MV_I(e, MV_N_QUAKE) = 0;
    MV_I(e, MV_N_TIMER) = 0;
}

// ref: ftKp_SpecialN_Enter / ftKp_SpecialAirN_Enter
static void n_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, kms(w, e, KP_MS_NSTART), MF_NONE, 0.0F, 1.0F, 0.0F);
    n_reset(w, e);
}
static void air_n_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, kms(w, e, KP_MS_AIRNSTART), MF_NONE, 0.0F, 1.0F, 0.0F);
    n_reset(w, e);
}

static void nstart_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, kms(w, e, KP_MS_N), MF_NONE, 0.0F, 1.0F, 0.0F);
}
static void airnstart_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, kms(w, e, KP_MS_AIRN), MF_NONE, 0.0F, 1.0F, 0.0F);
}

// ref: ftKp_SpecialN_Anim (inline 1 and 2): one loop of the breath less before B may let go; the quake's counter
static void n_anim(World *w, Entity *e)
{
    if (X(e)->anim_frame == 0.0F) {
        MV_I(e, MV_N_LOOPS) -= 1;
        if (MV_I(e, MV_N_LOOPS) <= 0) MV_I(e, MV_N_LOOPS) = 0;
    }
    // ref: ftkoopaspecialn.c:ftKp_SpecialN_Anim_inline_2: a small camera quake every A_QUAKE_PERIOD frames of the breath
    if (MV_I(e, MV_N_QUAKE) == 0) melee_gfx_quake(w, e, MELEE_QK_SMALL);
    MV_I(e, MV_N_QUAKE) += 1;
    MV_I(e, MV_N_QUAKE) %= NKAI(w, e, A_QUAKE_PERIOD);
}
static void nend_anim(World *w, Entity *e) { wait_end(w, e); }
static void airnend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftKp_SpecialN_IASA / ftKp_SpecialAirN_IASA: a flame every third frame while B is held (and for the first loops
// and 40 frames whatever B does); the fuel runs down
static void n_iasa(World *w, Entity *e)
{
    s32 limit = NKAI(w, e, A_FLAME_LIMIT);
    if (MV_I(e, MV_N_TIMER) >= limit) {
        if (IN(e)->held[0] & PAD_B) {
            if (!MV_I(e, MV_N_CYCLE)) flame_breathe(w, e);
        } else if (MV_I(e, MV_N_LOOPS) != 0) {
            if (!MV_I(e, MV_N_CYCLE)) flame_breathe(w, e);
        } else {
            melee_change_motion(w, e, kms(w, e, e->sm.id == kms(w, e, KP_MS_N) ? KP_MS_NEND : KP_MS_AIRNEND), MF_NONE, 0.0F, 1.0F, 0.0F);
        }
    } else if (!MV_I(e, MV_N_CYCLE)) {
        flame_breathe(w, e);
    }
    MV_I(e, MV_N_CYCLE) += 1;
    if (MV_I(e, MV_N_CYCLE) >= 3) MV_I(e, MV_N_CYCLE) = 0;
    KpFuel *v = KPV(w, e);
    v->fuel_speed -= 1.0F;
    if (v->fuel_speed < NKA(w, e, A_MIN_SPEED)) v->fuel_speed = NKA(w, e, A_MIN_SPEED);
    v->fuel_scale -= 1.0F;
    if (v->fuel_scale < NKA(w, e, A_MIN_SCALE)) v->fuel_scale = NKA(w, e, A_MIN_SCALE);
    MV_I(e, MV_N_TIMER) += 1;
    if (MV_I(e, MV_N_TIMER) > limit) MV_I(e, MV_N_TIMER) = limit;
}

// ref: ftKp_SpecialN*_Coll: off the floor into the air state of the same stage, and landing back
#define MF_N_COLL (MF_GROUND_AIR_COLL | (1u << 11))   // ftKp_MF_SpecialN_Coll: + SkipRumble
static void n_ground_coll(World *w, Entity *e, s32 air_ms, u32 flags)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, kms(w, e, air_ms), flags);
}
static void n_air_coll(World *w, Entity *e, s32 ground_ms, u32 flags)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, kms(w, e, ground_ms), flags);
}
static void nstart_coll(World *w, Entity *e) { n_ground_coll(w, e, KP_MS_AIRNSTART, MF_GROUND_AIR_COLL); }
static void n_coll(World *w, Entity *e) { n_ground_coll(w, e, KP_MS_AIRN, MF_N_COLL); }
static void nend_coll(World *w, Entity *e) { n_ground_coll(w, e, KP_MS_AIRNEND, MF_GROUND_AIR_COLL); }
static void airnstart_coll(World *w, Entity *e) { n_air_coll(w, e, KP_MS_NSTART, MF_GROUND_AIR_COLL); }
static void airn_coll(World *w, Entity *e) { n_air_coll(w, e, KP_MS_N, MF_N_COLL); }
static void airnend_coll(World *w, Entity *e) { n_air_coll(w, e, KP_MS_NEND, MF_GROUND_AIR_COLL); }

// =====================================================================================================
// Side B: the Koopa Klaw (ref: ftkoopaspecials.c; the held fighter's states ftCo_CaptureKoopa.c,
// ftCo_CaptureDamageKoopa.c, ftCo_CaptureWaitKoopa.c, ftCo_ThrownKoopa.c)
// =====================================================================================================

// ftCo_MS_* / ftCo_SM_* of the held fighter's states (ref: ftCommon/forward.h; ftmotionstates.c)
enum {
    CO_MS_CAPTUREKOOPA = 278, CO_MS_CAPTUREDAMAGEKOOPA, CO_MS_CAPTUREWAITKOOPA, CO_MS_THROWNKOOPAF, CO_MS_THROWNKOOPAB,
    CO_MS_CAPTUREKOOPAAIR, CO_MS_CAPTUREDAMAGEKOOPAAIR, CO_MS_CAPTUREWAITKOOPAAIR, CO_MS_THROWNKOOPAAIRF,
    CO_MS_THROWNKOOPAAIRB, CO_MS_END_,
};
enum { CO_SM_CAPTUREDAMAGEKOOPA = 278, CO_SM_THROWNKOOPAF, CO_SM_THROWNKOOPAB, CO_SM_CAPTUREDAMAGEKOOPAAIR,
       CO_SM_THROWNKOOPAAIRF, CO_SM_THROWNKOOPAAIRB };
// ftKoopaAttributes (the Klaw's): x2C the bite's damage, x30 the throw flick, x34 / x38 the held fighter's shake,
// x3C / x40 its anim rate and the frames it keeps, x44 the mash, x48 the grab timer's decay, x4C its length
enum { A_S_PUMMEL = 0x2C, A_S_FLICK = 0x30, A_S_SHAKE_MUL = 0x34, A_S_SHAKE_MAX = 0x38, A_S_RATE = 0x3C, A_S_RATE_FRAMES = 0x40,
       A_S_MASH = 0x44, A_S_DECAY = 0x48, A_S_TIMER = 0x4C };
// mv.kp.specials (fp+0x2340): b_held, x4 (a bite landed: the next states are the pummel's), facing_dir (the flick's,
// along the facing), xC (the turn his throw makes)
enum { MV_S_BHELD = 0x0, MV_S_BITTEN = 0x4, MV_S_DIR = 0x8, MV_S_TURN = 0xC };
// mv.co.capturekoopa (the held fighter's, fp+0x2340): x0 mashed this frame, x8 the anim rate's timer, xC / x10 the
// shake's step and reach
enum { MV_C_MASHED = 0x0, MV_C_TIMER = 0x8, MV_C_STEP = 0xC, MV_C_REACH = 0x10 };
enum {
    MCB_KP_GRAB = MCB_SPECIAL, MCB_KP_GRAB_AIR, MCB_KP_CAPTURED, MCB_KP_CAPTURED_AIR,
};
// the motion flags of the Klaw's ground/air switches (ref: ftkoopaspecials.c transition_flags0..3)
#define MF_S0 MF_SKIP_MAT_ANIM
#define MF_S1 (MF_GROUND_AIR_COLL | MF_SKIP_HIT)
#define MF_S2 (MF_GROUND_AIR_COLL & ~((1u << 14) | (1u << 27)))
#define MF_S3 (MF_SKIP_MAT_ANIM | (1u << 19))
#define MF_UNK19 (1u << 19)
#define MF_SWITCH_NOHIT (MF_S1 & ~MF_SKIP_HIT)

static Entity *victim_of(World *w, Entity *e)
{
    s32 v = H(e)->victim;
    return (v >= 0 && v < w->nentities) ? &w->entities[v] : NULL;
}

// ref: ftCommon_8007E2D0(fp, 8, grab_cb, NULL, grabbed_cb)
static void s_catch_setup(Entity *e, bool air)
{
    MeleeHit *h = H(e);
    h->grab_enabled = 1;
    h->catch_mask = 8;
    h->cb_grab = air ? MCB_KP_GRAB_AIR : MCB_KP_GRAB;
    h->cb_grabbed = air ? MCB_KP_CAPTURED_AIR : MCB_KP_CAPTURED;
}

static void s_enter_common(World *w, Entity *e, s32 msid, bool air)
{
    MeleeHit *h = H(e);
    h->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_S_BITTEN) = 0;
    MV_I(e, MV_S_TURN) = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    s_catch_setup(e, air);
    MV_I(e, MV_S_BHELD) = 0;
    MV_I(e, 8) = 0;
}
// ref: ftKp_SpecialS_Enter / ftKp_SpecialAirS_Enter
static void s_enter(World *w, Entity *e) { s_enter_common(w, e, KP_MS_SSTART, false); }
static void air_s_enter(World *w, Entity *e) { s_enter_common(w, e, KP_MS_AIRSSTART, true); }

// ref: ft_084E.c:ft_800850B4 (root motion or traction)
static void s_phys_ground_root(World *w, Entity *e)
{
    if (X(e)->anim_flags & (1u << 31)) GACC1(e) = X(e)->transn_off.z * (f32)X(e)->facing_prev - GRV(e);
    else melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}
// ref: ftKp_SpecialAirSStart_Phys: TransN's air motion with the fall kept
static void s_phys_air_start(World *w, Entity *e)
{
    f32 vy = SELF(e).y;
    root_air(e);
    SELF(e).y = vy;
    melee_fall_basic(w, e);
}

static void sstart_anim(World *w, Entity *e) { wait_end(w, e); }
static void airsstart_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// --- the grab (ref: ftKp_SpecialS_8013302C / 801330E4: grab_cb; ftCo_800BC7E0 / 800BC8D4: grabbed_cb) ---

// ref: ftkoopaspecials.c:ftKp_SpecialS_8013302C: the grab lands: the bite's state (or the pummel's after one)
static void s_grabbed(World *w, Entity *e, bool air)
{
    MeleeHit *h = H(e);
    bool bitten = MV_I(e, MV_S_BITTEN) != 0;
    s32 ms = air ? (bitten ? KP_MS_AIRSHIT1 : KP_MS_AIRSHIT0_0) : (bitten ? KP_MS_SHIT1 : KP_MS_SHIT0_0);
    melee_change_motion(w, e, ms, bitten ? MF_S0 : MF_NONE, 0.0F, 1.0F, 0.0F);
    h->no_cape_turn = 1;            // x2222_b2
    h->capture_mask = 511;          // ftCommon_8007E2F4
    melee_stop_velocities(e);       // ftCommon_8007E2FC
    MV_I(e, MV_S_BHELD) = 0;
    CMD_VAR(e, 0) = 0;
}

// ref: ftCo_800BC9C8 / ftCo_800BCAF4: the held fighter in CaptureDamageKoopa (the Klaw's animation, the bite)
static void capturedamage_enter(World *w, Entity *v, bool air)
{
    Entity *k = victim_of(w, v);
    melee_change_motion_src(w, v, air ? CO_MS_CAPTUREDAMAGEKOOPAAIR : CO_MS_CAPTUREDAMAGEKOOPA, MF_NONE, 0.0F, 1.0F, 0.0F, k);
    H(v)->cb_accessory1 = MCB_THROWN_ACC;   // ftCo_800DB464: our position is XRotN's
    H(v)->capture_mask = 0x1FF;
    melee_anim_step(w, v);
}

// ref: ftCo_CaptureKoopa.c:inlineA0 (ftCo_800BC7E0 / ftCo_800BC8D4): `v` is held by `k`
static void s_captured(World *w, Entity *k, Entity *v, bool air)
{
    MeleeHit *h = H(v);
    // ftCo_ReleaseItemAndVictim: no items, no fighter of ours held in these scenarios
    h->hitlag_partner = h->victim = entity_index(w, k);
    h->holding = 0;
    h->x221B_b7 = 0;
    v->posture.facing = k->posture.facing;
    melee_grab_init(v, KA(w, k, A_S_TIMER));   // ftCommon_InitGrab(fp, 0, x4C)
    MV_F(v, MV_C_TIMER) = 0.0F;                 // mv.ca.specialhi.vel.y (offset 8: the shake's timer)
    melee_pin_xrotn(w, v);                      // ftCo_800DB368
    capturedamage_enter(w, v, air);
    melee_to_air(v);                            // ftCommon_8007D5D4
    MV_F(v, MV_C_STEP) = KA(w, k, A_S_SHAKE_MUL);
    MV_F(v, MV_C_REACH) = KA(w, k, A_S_SHAKE_MAX);
    melee_stop_velocities(v);                   // ftCommon_8007E2FC
}

// --- the held fighter's states ---

// ref: ftCo_800BC458 (the mash cuts the grab short) and ftCo_800BC4A8 (the held fighter slows its animation as
// it is mashed; the shake of its joint by the stick isn't simulated)
static void held_mash(World *w, Entity *v, Entity *k)
{
    MeleeHit *h = H(v);
    h->grab_timer -= KA(w, k, A_S_DECAY);
    MV_I(v, MV_C_MASHED) = melee_grab_mash(w, v, KA(w, k, A_S_MASH)) ? 1 : 0;
}
static void held_shake(World *w, Entity *v, Entity *k)
{
    // mv.ca.specialhi.vel.y is the mv's offset 8 here, the timer: a mash starts it, it slows the animation until it runs out
    if (MV_F(v, MV_C_TIMER) != 0.0F) {
        // (the stick's shake of the held fighter's joint, x1A50 / x1A51 times the step within the reach, isn't simulated)
        MV_F(v, MV_C_TIMER) -= 1.0F;
        if (MV_F(v, MV_C_TIMER) <= 0.0F && !MV_I(v, MV_C_MASHED)) {
            melee_set_anim_rate(v, 1.0F);
            MV_F(v, MV_C_TIMER) = 0.0F;
        }
    }
    if (MV_F(v, MV_C_TIMER) <= 0.0F && MV_I(v, MV_C_MASHED)) {
        MV_F(v, MV_C_TIMER) = KA(w, k, A_S_RATE_FRAMES);
        melee_set_anim_rate(v, KA(w, k, A_S_RATE));
    }
}
static void held_anim(World *w, Entity *v)
{
    Entity *k = victim_of(w, v);
    if (!k) return;
    held_mash(w, v, k);
    if (H(v)->grab_timer <= 0.0F) {
        v->posture.facing = -v->posture.facing;
        melee_capturecut_enter(w, v);
        melee_catchcut_enter(w, k, false);
    } else {
        held_shake(w, v, k);
    }
}
// ref: ftCo_800BCC20 / ftCo_800BCD00
static void capturewait_enter(World *w, Entity *v, bool air)
{
    melee_change_motion(w, v, air ? CO_MS_CAPTUREWAITKOOPAAIR : CO_MS_CAPTUREWAITKOOPA, MF_NONE, 0.0F, 1.0F, 0.0F);
    H(v)->cb_accessory1 = MCB_THROWN_ACC;
    H(v)->capture_mask = 0x1FF;
}
static void capturedamage_anim(World *w, Entity *v) { if (!melee_anim_remaining(v)) capturewait_enter(w, v, false); else held_anim(w, v); }
static void capturedamageair_anim(World *w, Entity *v) { if (!melee_anim_remaining(v)) capturewait_enter(w, v, true); else held_anim(w, v); }
static void capturewait_anim(World *w, Entity *v) { held_anim(w, v); }

// ref: ftCo_800BCDE0: thrown by the Klaw's flick (ftCo_Thrown_Enter)
static void thrown_koopa_enter(World *w, Entity *v, s32 msid)
{
    Entity *k = victim_of(w, v);
    if (!k) return;
    v->posture.facing = k->posture.facing;
    MV_I(v, MV_C_MASHED) = 0;
    melee_change_motion_src(w, v, msid, MF_NONE, 0.0F, 1.0F, 0.0F, k);
    H(v)->cb_accessory1 = MCB_THROWN_ACC;
    H(v)->capture_mask = 0x1FF;
    melee_anim_step(w, v);
}
// ref: ftCo_800BCE64: the same move on the other side of a ground/air switch, from the frame it had
static void thrown_koopa_switch(World *w, Entity *v, s32 msid)
{
    Entity *k = victim_of(w, v);
    if (!k) return;
    v->posture.facing = k->posture.facing;
    MV_I(v, MV_C_MASHED) = 0;
    melee_change_motion_src(w, v, msid, MF_S1 & ~MF_SKIP_HIT, X(v)->anim_frame, 1.0F, 0.0F, k);
    H(v)->cb_accessory1 = MCB_THROWN_ACC;
    H(v)->capture_mask = 0x1FF;
}

// --- Bowser's states ---

// ref: ftKp_SpecialS_set_dir
static s32 s_set_dir(World *w, Entity *e)
{
    f32 th = KA(w, e, A_S_FLICK);
    s32 dir = 0;
    if (IN(e)->pressed & PAD_B) MV_I(e, MV_S_BHELD) = 1;
    if (IN(e)->lstick[1][0] > -th && IN(e)->lstick[0][0] < -th) dir = -1;
    if (IN(e)->lstick[1][0] < th && IN(e)->lstick[0][0] > th) dir = 1;
    MV_I(e, MV_S_DIR) = (s32)(FACING(e) * (f32)dir);
    return dir;
}

// ref: ftKoopa_SpecialS_ChangeAction: a flick throws the held fighter forward or back
static void s_throw_start(World *w, Entity *e, bool air)
{
    MeleeHit *h = H(e);
    h->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    Entity *v = victim_of(w, e);
    bool fwd = MV_I(e, MV_S_DIR) == 1;
    melee_change_motion(w, e, air ? (fwd ? KP_MS_AIRSENDF : KP_MS_AIRSENDB) : (fwd ? KP_MS_SENDF : KP_MS_SENDB), MF_UNK19, 0.0F, 1.0F, 0.0F);
    if (v) thrown_koopa_enter(w, v, air ? (fwd ? CO_MS_THROWNKOOPAAIRF : CO_MS_THROWNKOOPAAIRB) : (fwd ? CO_MS_THROWNKOOPAF : CO_MS_THROWNKOOPAB));
}

// the bite or pummel (SpecialSHit0_0 / SpecialSHit1): the script's cmd_vars[0] after a bite sets the next bite's damage
static void shit_anim_common(World *w, Entity *e, bool air)
{
    Entity *v = victim_of(w, e);
    if (CMD_VAR(e, 0) != 0 && MV_I(e, MV_S_BITTEN) != 0) {
        melee_hitbox_set_damage(w, e, 0, (u32)KAI(w, e, A_S_PUMMEL));   // ftColl_8007ABD0(&fp->x914[0], x2C, gobj)
        CMD_VAR(e, 0) = 0;
    }
    if (melee_anim_remaining(e)) return;
    MeleeHit *h = H(e);
    if (MV_I(e, MV_S_BHELD) != 0) {
        MV_I(e, MV_S_BITTEN) = 1;
        melee_change_motion(w, e, air ? KP_MS_AIRSHIT1 : KP_MS_SHIT1, MF_S0, 0.0F, 1.0F, 0.0F);
        h->no_cape_turn = 1;
        h->capture_mask = 511;
        melee_stop_velocities(e);
        MV_I(e, MV_S_BHELD) = 0;
        CMD_VAR(e, 0) = 0;
        if (v) capturedamage_enter(w, v, air);
    } else {
        melee_change_motion(w, e, air ? KP_MS_AIRSHIT0_1 : KP_MS_SHIT0_1, MF_S3, X(e)->anim_frame, 1.0F, 0.0F);
        melee_set_anim_rate(e, 0.0F);   // ftAnim_8006F0FC(gobj, 0)
        MV_I(e, MV_S_BHELD) = 0;
        CMD_VAR(e, 0) = 0;
        h->capture_mask = 511;
    }
}
static void shit_anim(World *w, Entity *e) { shit_anim_common(w, e, false); }
static void airshit_anim(World *w, Entity *e) { shit_anim_common(w, e, true); }

static void shit_iasa(World *w, Entity *e)
{
    if (s_set_dir(w, e) != 0) s_throw_start(w, e, false);
}
static void airshit_iasa(World *w, Entity *e)
{
    if (s_set_dir(w, e) != 0) s_throw_start(w, e, true);
}
static void swait_iasa_common(World *w, Entity *e, bool air)
{
    if (s_set_dir(w, e) != 0) {
        s_throw_start(w, e, air);
    } else if (MV_I(e, MV_S_BHELD) != 0) {
        MeleeHit *h = H(e);
        Entity *v = victim_of(w, e);
        MV_I(e, MV_S_BITTEN) = 1;
        melee_change_motion(w, e, air ? KP_MS_AIRSHIT1 : KP_MS_SHIT1, MF_S0, 0.0F, 1.0F, 0.0F);
        h->no_cape_turn = 1;
        h->capture_mask = 511;
        melee_stop_velocities(e);
        MV_I(e, MV_S_BHELD) = 0;
        CMD_VAR(e, 0) = 0;
        if (v) capturedamage_enter(w, v, air);
    }
}
static void swait_iasa(World *w, Entity *e) { swait_iasa_common(w, e, false); }
static void airswait_iasa(World *w, Entity *e) { swait_iasa_common(w, e, true); }
static void swait_anim(World *w, Entity *e) { (void)w, (void)e; }

// ref: doEndFAnim / doEndBAnim (ftKp_SpecialS_80132E30): the script turns Bowser (throw flag 4) and lets go
// (cmd_vars[0]): the throw's hit on the held fighter, who is then launched
static void send_anim_common(World *w, Entity *e, bool air)
{
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 4)) {
        h->throw_flags &= ~(1u << 4);
        e->posture.facing = -e->posture.facing;
        MV_I(e, MV_S_TURN) = 1;
    }
    if (CMD_VAR(e, 0) != 0) {
        Entity *v = victim_of(w, e);
        if (v) {
            h->capture_mask = 0;
            melee_throw_release(w, e, v, true);            // ftCo_800DE2A8
            melee_thrown_launch_plain(w, v, e, false);     // ftCo_800DE7C0(victim, NULL, false)
            CMD_VAR(e, 0) = 0;
        }
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void send_anim(World *w, Entity *e) { send_anim_common(w, e, false); }
static void airsend_anim(World *w, Entity *e) { send_anim_common(w, e, true); }

// --- collisions ---

// ref: ftKp_SpecialS_8013319C / 8013322C: the Start ground/air switches (and the grab setup again)
static void sstart_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, KP_MS_AIRSSTART, MF_S1);
    s_catch_setup(e, true);
    MV_I(e, MV_S_BHELD) = 0;
    MV_I(e, 8) = 0;
}
static void airsstart_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, KP_MS_SSTART, MF_S1);
    s_catch_setup(e, false);
    MV_I(e, MV_S_BHELD) = 0;
    MV_I(e, 8) = 0;
    CMD_VAR(e, 0) = 0;
}

// ref: ftKp_SpecialS_801332C4 / 80133398 / 80133484: the floor is gone under a holding Bowser
static void s_floor_lost(World *w, Entity *e)
{
    Entity *v = victim_of(w, e);
    melee_to_air(e);   // ftCommon_8007D5D4
    if (v) {
        melee_catch_release(w, e, v);   // ftCo_800DC920
        melee_fall_enter(w, v);
    }
    melee_fall_enter(w, e);
}
static void s_ground_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) s_floor_lost(w, e);   // ft_800841B8
}

// ref: ftKp_SpecialS_80133324 / 801333F8: landing back on the floor, holding
static void airshit_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, KP_MS_SHIT0_0, MF_S1);   // (a pummel's state stays: the game enters 348)
    H(e)->capture_mask = 511;
    melee_stop_velocities(e);
}
static void airswait_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, KP_MS_SHIT0_1, MF_S2);
    H(e)->capture_mask = 511;
    melee_stop_velocities(e);
    melee_set_anim_rate(e, 0.0F);
    MV_I(e, MV_S_BHELD) = 0;
    CMD_VAR(e, 0) = 0;
}
// ref: ftKp_SpecialS_801334E4 / 8013359C
static void airsend_coll_common(World *w, Entity *e, s32 msid, s32 thrown)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    if (MV_I(e, MV_S_TURN) != 0) e->posture.facing = -e->posture.facing;
    melee_change_motion(w, e, msid, MF_S1, X(e)->anim_frame, 1.0F, 0.0F);
    if (MV_I(e, MV_S_TURN) != 0) e->posture.facing = -e->posture.facing;
    Entity *v = victim_of(w, e);
    if (v) thrown_koopa_switch(w, v, thrown);
    H(e)->capture_mask = 511;
    melee_stop_velocities(e);
}
static void airsendf_coll(World *w, Entity *e) { airsend_coll_common(w, e, KP_MS_SENDF, CO_MS_THROWNKOOPAF); }
static void airsendb_coll(World *w, Entity *e) { airsend_coll_common(w, e, KP_MS_SENDB, CO_MS_THROWNKOOPAB); }

static void s_callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_KP_GRAB: s_grabbed(w, e, false); break;
    case MCB_KP_GRAB_AIR: s_grabbed(w, e, true); break;
    case MCB_KP_CAPTURED: if (other) s_captured(w, e, other, false); break;
    case MCB_KP_CAPTURED_AIR: if (other) s_captured(w, e, other, true); break;
    default: break;
    }
}

// the held fighter's states (common ids, here for the shared special-state table)
const MeleeStateDef *melee_capturekoopa_state_def(s32 msid)
{
    static const MeleeStateDef k[CO_MS_END_ - CO_MS_CAPTUREKOOPA] = {
        { { "CaptureKoopa", CO_MS_CAPTUREKOOPA, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT },
        { { "CaptureDamageKoopa", CO_MS_CAPTUREDAMAGEKOOPA, -1, capturedamage_anim, NULL, NULL, NULL }, CO_SM_CAPTUREDAMAGEKOOPA, MOVE_DEFAULT },
        { { "CaptureWaitKoopa", CO_MS_CAPTUREWAITKOOPA, -1, capturewait_anim, NULL, NULL, NULL }, -1, MOVE_DEFAULT },
        { { "ThrownKoopaF", CO_MS_THROWNKOOPAF, -1, NULL, NULL, NULL, NULL }, CO_SM_THROWNKOOPAF, MOVE_DEFAULT },
        { { "ThrownKoopaB", CO_MS_THROWNKOOPAB, -1, NULL, NULL, NULL, NULL }, CO_SM_THROWNKOOPAB, MOVE_DEFAULT },
        { { "CaptureKoopaAir", CO_MS_CAPTUREKOOPAAIR, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT },
        { { "CaptureDamageKoopaAir", CO_MS_CAPTUREDAMAGEKOOPAAIR, -1, capturedamageair_anim, NULL, NULL, NULL }, CO_SM_CAPTUREDAMAGEKOOPAAIR, MOVE_DEFAULT },
        { { "CaptureWaitKoopaAir", CO_MS_CAPTUREWAITKOOPAAIR, -1, capturewait_anim, NULL, NULL, NULL }, -1, MOVE_DEFAULT },
        { { "ThrownKoopaAirF", CO_MS_THROWNKOOPAAIRF, -1, NULL, NULL, NULL, NULL }, CO_SM_THROWNKOOPAAIRF, MOVE_DEFAULT },
        { { "ThrownKoopaAirB", CO_MS_THROWNKOOPAAIRB, -1, NULL, NULL, NULL, NULL }, CO_SM_THROWNKOOPAAIRB, MOVE_DEFAULT },
    };
    return msid >= CO_MS_CAPTUREKOOPA && msid < CO_MS_END_ ? &k[msid - CO_MS_CAPTUREKOOPA] : NULL;
}

// =====================================================================================================
// Up B: the Whirling Fortress (ref: ftkoopaspecialhi.c)
// =====================================================================================================

static void hi_clear(Entity *e)
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
    MV_F(e, MV_SPIN) = 0.0F;
    MV_I(e, MV_SPIN_GROUND) = 0;
}

static void hi_anim(World *w, Entity *e);

// ref: ftKp_SpecialHi_Enter: efSync_Spawn(0x4DA, gobj, parts->joint) (x2219_b0 = 1: it ends at the next motion change): the
// shell's ring round him
static void hi_ring(World *w, Entity *e)
{
    melee_gfx_joint(w, e, 0x4DA, MEK_ATTACH, melee_part_joint(w, e, FTPART_TOPN), v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
}

// ref: ftKp_SpecialHi_Enter
static void hi_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, KP_MS_HI, MF_NONE, 0.0F, 1.0F, 0.0F);
    hi_clear(e);
    SELF(e).y = 0.0F;
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    hi_ring(w, e);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}

// ref: ftKp_SpecialAirHi_Enter: the air spin starts rising at x54 and goes through its Anim once at once
static void air_hi_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, KP_MS_AIRHI, MF_NONE, 0.0F, 1.0F, 0.0F);
    hi_clear(e);
    clamp_ground_vel(e, KA(w, e, A_HI_GR_MAX));
    SELF(e).y = KA(w, e, A_HI_VEL_Y);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    hi_ring(w, e);
    melee_anim_step(w, e);
    hi_anim(w, e);
}

// ref: ftKp_SpecialHi_Anim / ftKp_SpecialAirHi_Anim
static void hi_end_air(World *w, Entity *e)
{
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    f32 lag = KA(w, e, A_HI_LAG);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
}
static void hi_anim(World *w, Entity *e)
{
    MV_F(e, MV_SPIN) += 1.0F;
    shell_hurtboxes(e);
    if (e->sm.id == KP_MS_HI) {
        wait_end(w, e);
    } else if (CMD_VAR(e, 2) == 2) {
        if (e->situation == SM_AIR) {
            melee_gfx_kill(w, e);   // efLib_DestroyAll(gobj)
            hi_end_air(w, e);
        }
    } else if (!melee_anim_remaining(e)) {
        hi_end_air(w, e);
    }
}

// ref: ftKp_SpecialHi_Phys: the stick drives the spin on the ground until the script's cmd_vars[0]
static void hi_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) {
        ground_accel_to_lstick(e, KA(w, e, A_HI_GR_ACCEL), KA(w, e, A_HI_GR_MAX));
        melee_self_from_ground(w, e);
    } else {
        melee_phys_ground_friction(w, e);   // ft_80084F3C
    }
}

// ref: ftKp_SpecialAirHi_Phys: a slow fall (x58, x5C) before the script's cmd_vars[0], then the common one
static void air_hi_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) {
        melee_fall_step(e, KA(w, e, A_HI_GRAV), KA(w, e, A_HI_TERMINAL));
        drift_simple(w, e, KA(w, e, A_HI_AIR_ACCEL), KA(w, e, A_HI_AIR_MAX));
    } else {
        melee_phys_air(w, e);   // ft_80084DB0
    }
}

// ref: ftKp_SpecialHi_Coll_inline: the root leans with the floor under the spin
static void hi_lean(Entity *e)
{
    f32 rot = 0.0F;
    if (CMD_VAR(e, 3) != 0 && MV_I(e, MV_SPIN_GROUND) != 0)
        rot = FACING(e) * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y);
    e->pose.bone[0].r[0] = rot;   // ftPartSetRotX(fp, 0, rot)
}

// ref: ftKp_SpecialHi_Coll: running off the floor goes on as the air spin
static void hi_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) {
        melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
        melee_change_motion(w, e, KP_MS_AIRHI, MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_MODEL | (1u << 9), X(e)->anim_frame,
                            1.0F, 0.0F);
        clamp_self_x(e, KA(w, e, A_HI_AIR_MAX));
        MV_I(e, MV_SPIN_GROUND) = 0;
    } else {
        MV_I(e, MV_SPIN_GROUND) = 1;
    }
    shell_hurtboxes(e);
    hi_lean(e);
}

// the landing half of ftKp_SpecialAirHi_Coll_inline: the air spin goes on as the ground spin from the frame it had
static void hi_land(World *w, Entity *e)
{
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    // (the compare against x70 on both sides of the frame counter can't hold: the else branch is the one that runs)
    melee_change_motion(w, e, KP_MS_HI, MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_MODEL | (1u << 9), X(e)->anim_frame,
                        1.0F, 0.0F);
    clamp_ground_vel(e, KA(w, e, A_HI_GR_MAX));
    MV_I(e, MV_SPIN_GROUND) = 1;
}

// ref: ftKp_SpecialAirHi_Coll: a spin that rises lands (ft_80081D0C); one that falls looks for the floor and either
// ledge (ft_CheckGroundAndLedge(gobj, 0))
static void air_hi_coll(World *w, Entity *e)
{
    if (SELF(e).y >= 0.0F) {
        if (air_landed(w, e)) hi_land(w, e);
        else MV_I(e, MV_SPIN_GROUND) = 0;
    } else {
        u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_BOTH);
        if (melee_env_air(w, e, flags, melee_land_platforms(w, e))) {
            hi_land(w, e);
        } else {
            MV_I(e, MV_SPIN_GROUND) = 0;
            if (melee_cliff_catch(w, e)) melee_cliff_catch_enter(w, e);   // ftCliffCommon_80081298 / _80081370
        }
    }
    shell_hurtboxes(e);
    hi_lean(e);
}

// =====================================================================================================
// Down B: the Bowser Bomb (ref: ftkoopaspeciallw.c)
// =====================================================================================================

static void lw_start(World *w, Entity *e)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags &= ~1u;
    X(e)->transn_off.y = 0.0F;
}

// ref: ftKp_SpecialLw_Enter: off the floor at once (ftCommon_8007D5D4), still in the ground state, hopping by TransN
static void lw_enter(World *w, Entity *e)
{
    SELF(e).x = SELF(e).y = 0.0F;
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, KP_MS_LW, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    lw_start(w, e);
}

// ref: ftKp_SpecialAirLw_Enter: the air momentum scaled
static void air_lw_enter(World *w, Entity *e)
{
    SELF(e).x *= KA(w, e, A_LW_VEL_X);
    SELF(e).y *= KA(w, e, A_LW_VEL_Y);
    melee_change_motion(w, e, KP_MS_AIRLW, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    lw_start(w, e);
}

// ref: ftKp_SpecialLw_Anim -> ftKp_SpecialLw_80134988: the hop's end goes on as the drop from frame 30
static void lw_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        melee_change_motion(w, e, KP_MS_AIRLW, MF_GROUND_AIR_COLL | MF_SKIP_HIT, 30.0F, 1.0F, 0.0F);
}

// ref: ftKp_SpecialAirLw_Anim: the drop's end lets it fall to the floor (cmd_vars[1])
static void air_lw_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) CMD_VAR(e, 1) = 1;
}

// ref: ftKp_SpecialLw_Phys: the hop's TransN, never downward
static void lw_phys(World *w, Entity *e)
{
    (void)w;
    root_air(e);
    if (SELF(e).y < 0.0F) SELF(e).y = 0.0F;
}

// ref: ftKp_SpecialAirLw_Phys: the drop falls at x8C up to x90 and slows sideways (x88); the speed is at least x94
// downward, and straight down once the animation ended
static void air_lw_phys(World *w, Entity *e)
{
    melee_fall_step(e, KA(w, e, A_LW_GRAV), KA(w, e, A_LW_TERMINAL));
    melee_self_deaccel(e, KA(w, e, A_LW_FRICTION));
    if (SELF(e).y < KA(w, e, A_LW_MIN_VY) || CMD_VAR(e, 1) != 0) SELF(e).y = KA(w, e, A_LW_MIN_VY);
    if (CMD_VAR(e, 1) != 0) SELF(e).x = 0.0F;
}

// ref: ftKp_SpecialLw_80134A5C: the landing
static void lw_landed(World *w, Entity *e)
{
    GRV(e) = 0.0F;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    melee_change_motion(w, e, KP_MS_LWLANDING, MF_NONE, 0.0F, 1.0F, 0.0F);
}

// ref: ftKp_SpecialAirLw_Coll (also the hop's): the floor found while the script's cmd_vars[0] is up and she isn't
// rising is the landing; before that the floor under her only keeps her in the air; once it is up a ledge can be caught
static void lw_coll(World *w, Entity *e)
{
    u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);   // ft_CheckGroundAndLedge(facing)
    if (melee_env_air(w, e, flags, melee_land_platforms(w, e))) {
        if (CMD_VAR(e, 0) != 0 && SELF(e).y <= 0.0F) {
            lw_landed(w, e);
        } else {
            melee_to_air(e);   // ftCommon_8007D5D4
            melee_env_unlock_ecb(e);
        }
    } else if (CMD_VAR(e, 0) != 0 && melee_cliff_catch(w, e)) {
        melee_cliff_catch_enter(w, e);
    }
}

static void lwlanding_anim(World *w, Entity *e) { wait_end(w, e); }
static void lwlanding_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_fall_enter(w, e);   // ft_80082708 left the floor
}

// =====================================================================================================
// The row
// =====================================================================================================

#define ST(ms, name, sm, mv, a, i, p, c) [(ms) - MS_COUNT] = { { name, ms, -1, a, i, p, c }, sm, mv }
static const MeleeStateDef kStates[KP_MS_SELFCOUNT] = {
    ST(KP_MS_SSTART, "SpecialSStart", KP_SM_SSTART, MOVE_S, sstart_anim, NULL, s_phys_ground_root, sstart_coll),
    ST(KP_MS_SHIT0_0, "SpecialSHit0_0", KP_SM_SHIT0, MOVE_S, shit_anim, shit_iasa, melee_phys_ground_friction, s_ground_coll),
    ST(KP_MS_SHIT1, "SpecialSHit1", KP_SM_SHIT1, MOVE_S, shit_anim, shit_iasa, melee_phys_ground_friction, s_ground_coll),
    ST(KP_MS_SHIT0_1, "SpecialSHit0_1", KP_SM_SHIT0, MOVE_S, swait_anim, swait_iasa, melee_phys_ground_friction, s_ground_coll),
    ST(KP_MS_SENDF, "SpecialSEndF", KP_SM_SENDF, MOVE_S, send_anim, NULL, s_phys_ground_root, s_ground_coll),
    ST(KP_MS_SENDB, "SpecialSEndB", KP_SM_SENDB, MOVE_S, send_anim, NULL, s_phys_ground_root, s_ground_coll),
    ST(KP_MS_AIRSSTART, "SpecialAirSStart", KP_SM_AIRSSTART, MOVE_S, airsstart_anim, NULL, s_phys_air_start, airsstart_coll),
    ST(KP_MS_AIRSHIT0_0, "SpecialAirSHit0_0", KP_SM_AIRSHIT0, MOVE_S, airshit_anim, airshit_iasa, melee_phys_air_hitstun, airshit_coll),
    ST(KP_MS_AIRSHIT1, "SpecialAirSHit1", KP_SM_AIRSHIT1, MOVE_S, airshit_anim, airshit_iasa, melee_phys_air_hitstun, airshit_coll),
    ST(KP_MS_AIRSHIT0_1, "SpecialAirSHit0_1", KP_SM_AIRSHIT0, MOVE_S, swait_anim, airswait_iasa, melee_phys_air_hitstun, airswait_coll),
    ST(KP_MS_AIRSENDF, "SpecialAirSEndF", KP_SM_AIRSENDF, MOVE_S, airsend_anim, NULL, melee_phys_air_hitstun, airsendf_coll),
    ST(KP_MS_AIRSENDB, "SpecialAirSEndB", KP_SM_AIRSENDB, MOVE_S, airsend_anim, NULL, melee_phys_air_hitstun, airsendb_coll),
    ST(KP_MS_NSTART, "SpecialNStart", KP_SM_NSTART, MOVE_N, nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    ST(KP_MS_N, "SpecialN", KP_SM_N, MOVE_N, n_anim, n_iasa, melee_phys_ground_friction, n_coll),
    ST(KP_MS_NEND, "SpecialNEnd", KP_SM_NEND, MOVE_N, nend_anim, NULL, melee_phys_ground_friction, nend_coll),
    ST(KP_MS_AIRNSTART, "SpecialAirNStart", KP_SM_AIRNSTART, MOVE_N, airnstart_anim, NULL, melee_phys_air, airnstart_coll),
    ST(KP_MS_AIRN, "SpecialAirN", KP_SM_AIRN, MOVE_N, n_anim, n_iasa, melee_phys_air, airn_coll),
    ST(KP_MS_AIRNEND, "SpecialAirNEnd", KP_SM_AIRNEND, MOVE_N, airnend_anim, NULL, melee_phys_air, airnend_coll),
    ST(KP_MS_HI, "SpecialHi", KP_SM_HI, MOVE_HI, hi_anim, NULL, hi_phys, hi_coll),
    ST(KP_MS_AIRHI, "SpecialAirHi", KP_SM_AIRHI, MOVE_HI, hi_anim, NULL, air_hi_phys, air_hi_coll),
    ST(KP_MS_LW, "SpecialLw", KP_SM_LW, MOVE_LW, lw_anim, NULL, lw_phys, lw_coll),
    ST(KP_MS_AIRLW, "SpecialAirLw", KP_SM_AIRLW, MOVE_LW, air_lw_anim, NULL, air_lw_phys, lw_coll),
    ST(KP_MS_LWLANDING, "SpecialLwLanding", KP_SM_LWLANDING, MOVE_LW, lwlanding_anim, NULL, melee_phys_ground_friction,
       lwlanding_coll),
};
#undef ST

// --- Kirby's Bowser copy (ref: ftKirby/ftkirbyspecialkoopa.c) --------------------------------------------------------------
// ftKb_MS_KpSpecialNStart.. 443..448 (ftKb_SM_* 378.., FtMoveId_KbSpecialNKp 26)
#define KB_KP_ST(ms, name, upd, intr, phys, map) { { name, (ms) - KP_MS_NSTART + KB_MS_KPSPECIALNSTART, -1, upd, intr, phys, map }, 378 + (ms) - KP_MS_NSTART, 26 }
const MeleeStateDef kMeleeKbKoopaStates[6] = {
    KB_KP_ST(KP_MS_NSTART, "KpSpecialNStart", nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    KB_KP_ST(KP_MS_N, "KpSpecialN", n_anim, n_iasa, melee_phys_ground_friction, n_coll),
    KB_KP_ST(KP_MS_NEND, "KpSpecialNEnd", nend_anim, NULL, melee_phys_ground_friction, nend_coll),
    KB_KP_ST(KP_MS_AIRNSTART, "KpSpecialAirNStart", airnstart_anim, NULL, melee_phys_air, airnstart_coll),
    KB_KP_ST(KP_MS_AIRN, "KpSpecialAirN", n_anim, n_iasa, melee_phys_air, airn_coll),
    KB_KP_ST(KP_MS_AIRNEND, "KpSpecialAirNEnd", airnend_anim, NULL, melee_phys_air, airnend_coll),
};
#undef KB_KP_ST
const MeleeItemDef kMeleeKbKoopaFlame = {
    .kind = IT_KIRBY_KOOPAFLAME, .name = "kirby_koopaflame", .states = kFlameStates, .nstates = 1, .load_states = 1,
    .dmg_dealt = keep_going, .clanked = keep_going, .hit_shield = keep_going, .absorbed = destroy_now,
    .reflected = flame_reflected, .shield_bounced = flame_shield_bounced,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};
// ref: ftKb_SpecialNKp_800FA8B4 / 800FA958
void melee_kb_kp_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_kp_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
// ref: ftKb_SpecialN_800F190C: the fuel is full when the ability comes
void melee_kb_kp_gain(World *w, Entity *e) { on_death(w, e); }
// ref: ftKb_Init_UnkMotionStates3 -> ftKb_SpecialNKp_800FA7D4 (each frame): the fuel comes back outside the breath
void melee_kb_kp_per_frame(World *w, Entity *e) { per_frame(w, e); }

const MeleeSpecials kMeleeSpecialsKoopa = {
    .special_n = n_enter,
    .special_air_n = air_n_enter,
    .special_s = s_enter,
    .special_air_s = air_s_enter,
    .callback = s_callback,
    .special_hi = hi_enter,
    .special_air_hi = air_hi_enter,
    .special_lw = lw_enter,
    .special_air_lw = air_lw_enter,
    .states = kStates,
    .nstates = KP_MS_SELFCOUNT,
    .on_spawn = on_death,   // (Fighter_Spawn runs ftData_OnDeath for the first spawn too)
    .on_death = on_death,
    .per_frame = per_frame,
    .items = kKoopaItems,
    .nitems = SM_ARRAY_COUNT(kKoopaItems),
};
