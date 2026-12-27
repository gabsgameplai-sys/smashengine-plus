// melee_ft_ness.c — Ness (ref: melee src/melee/ft/kinds/ftNess): his double jump, which rises with its
// animation and keeps its own drift (melee_ft_jumps.c), the PSI Magnet (down B, ftnessspeciallw.c) on the
// engine's absorber (melee_absorb_create), and his OnAbsorb (the magnet's heal, turn and SpecialLwHit).
// PK Flash, PK Fire and PK Thunder are approximate templates (melee_ft_tmpl_rows.c) that extend this row.
// The magnet's effect, its hum (ft_80088478 every 40 frames) and the bonus stats are presentation.
#include <string.h>

#include "melee_effect.h"
#include "melee_env.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_ft_jumps.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define PAD_B (1u << 9)
// Kirby with Ness's hat (ref: ftKirby/ftkirbyspecialness.c) runs PK Flash on his own attribute block (specialn_ns_*: Ness's
// x0..x1C at +0x1A0), so the PK Flash fields read through ns_attr
static const u8 *ns_attr(const World *w, const Entity *e)
{
    return melee_special_attr(w, e) + (melee_char(w, e)->base.kind == MELEE_FT_KIRBY ? 0x1A0 : 0);
}
#define DA(w, e, f) ftNessAttributes_##f(ns_attr(w, e))
#define DAU DA
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)

// ftNs_MS_* (ref: ftNess/forward.h) and their submotions (ftNs_SM_*, ftness.c's state table)
enum {
    NS_MS_LWSTART = 367, NS_MS_LWHOLD, NS_MS_LWHIT, NS_MS_LWEND, NS_MS_LWTURN, NS_MS_AIRLWSTART, NS_MS_AIRLWHOLD,
    NS_MS_AIRLWHIT, NS_MS_AIRLWEND, NS_MS_AIRLWTURN, NS_MS_END_, NS_MS_SELFCOUNT = NS_MS_END_ - MS_COUNT,
};
enum { NS_SM_LWSTART = 318, NS_SM_LWHOLD, NS_SM_LWHIT, NS_SM_LWEND, NS_SM_AIRLWSTART, NS_SM_AIRLWHOLD, NS_SM_AIRLWHIT,
       NS_SM_AIRLWEND };
enum { MOVE_LW = 21 };
// mv.ns.speciallw (ref: ftNess/types.h ftNess_SpecialLwVars)
enum { MV_RELEASE_LAG = 0x0, MV_TURN_FRAMES = 0x4, MV_RELEASED = 0x8, MV_GRAVITY_DELAY = 0xC, MV_HUM = 0x10 };

// ref: ftnessspeciallw.c FTNESS_SPECIALLW_COLL_FLAG / _END_FLAG
#define MF_LW_END (MF_SKIP_MAT_ANIM | (1u << 12) | MF_UPDATE_CMD | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | \
                   (1u << 27))
#define MF_LW_COLL (MF_LW_END | MF_KEEP_GFX)

static bool held_b(const Entity *e) { return (melee_cext(e)->in.held[0] & PAD_B) != 0; }

// ref: ftColl_CreateAbsorbHit(gobj, &x98_PSI_MAGNET_ABSORPTION)
static void absorber(World *w, Entity *e)
{
    MeleeAbsorbDesc d = melee_absorb_desc(melee_special_attr(w, e) + ftNessAttributes_x98_PSI_MAGNET_ABSORPTION_OFF);
    melee_absorb_create(w, e, &d);
}

static void change(World *w, Entity *e, s32 msid, u32 flags)
{
    melee_change_motion(w, e, msid, flags, 0.0F, 1.0F, 0.0F);
}

// ref: ftNs_SpecialLwStart_Enter / ftNs_SpecialAirLwStart_Enter
static void lw_start(World *w, Entity *e, bool air)
{
    MV_I(e, MV_RELEASE_LAG) = (s32)DA(w, e, x74_PSI_MAGNET_RELEASE_LAG);
    MV_I(e, MV_RELEASED) = 0;
    MV_I(e, MV_GRAVITY_DELAY) = DA(w, e, x84_PSI_MAGNET_FRAMES_BEFORE_GRAVITY);
    MV_I(e, MV_HUM) = 0;
    if (air) {
        SELF(e).y = 0.0F;
        SELF(e).x /= DA(w, e, x88_PSI_MAGNET_MOMENTUM_PRESERVATION);
    }
    change(w, e, air ? NS_MS_AIRLWSTART : NS_MS_LWSTART, MF_NONE);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}
static void special_lw(World *w, Entity *e) { lw_start(w, e, false); }
static void special_air_lw(World *w, Entity *e) { lw_start(w, e, true); }

static void note_release(Entity *e)
{
    if (!held_b(e)) MV_I(e, MV_RELEASED) = 1;
}

static void tick_lag(Entity *e)
{
    if (MV_I(e, MV_RELEASE_LAG) > 0) MV_I(e, MV_RELEASE_LAG)--;
}

// The magnet's hum's timer (ft_80088478, presentation)
static void hum(Entity *e)
{
    if (--MV_I(e, MV_HUM) <= 0) MV_I(e, MV_HUM) = 40;
}

// ref: ftNs_SpecialLwHold_Enter / ftNs_SpecialAirLwHold_Enter
static void hold_enter(World *w, Entity *e)
{
    change(w, e, e->situation == SM_GROUND ? NS_MS_LWHOLD : NS_MS_AIRLWHOLD, MF_KEEP_GFX);
    absorber(w, e);
}

// ref: ftNs_SpecialLwEnd_Enter / ftNs_SpecialAirLwEnd_Enter
static void end_enter(World *w, Entity *e)
{
    change(w, e, e->situation == SM_GROUND ? NS_MS_LWEND : NS_MS_AIRLWEND, MF_NONE);
}

// ref: ftNs_SpecialLwHold_GroundOrAir: released and past the lag: the end; else the hold (absorber on)
static bool hold_or_end(World *w, Entity *e)
{
    if (MV_I(e, MV_RELEASE_LAG) <= 0 && MV_I(e, MV_RELEASED)) {
        end_enter(w, e);
        return false;
    }
    hold_enter(w, e);
    return true;
}

// ref: ftnessspeciallw.c efAsync_Spawn(.., 1264, parts[FtPart_L1stNb].joint): the magnet's aura on his hand (joint 23)
static void magnet_gfx(World *w, Entity *e)
{
    melee_gfx_joint(w, e, 1264, MEK_ATTACH, 23, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
}

// ref: ftNs_SpecialLwStart_Anim / ftNs_SpecialAirLwStart_Anim
static void start_anim(World *w, Entity *e)
{
    note_release(e);
    if (melee_anim_remaining(e)) return;
    magnet_gfx(w, e);
    MV_I(e, MV_HUM) = 0;
    hold_enter(w, e);
}

// ref: ftNs_SpecialLwHold_Anim / ftNs_SpecialAirLwHold_Anim
static void hold_anim(World *w, Entity *e)
{
    note_release(e);
    tick_lag(e);
    if (MV_I(e, MV_RELEASE_LAG) <= 0 && MV_I(e, MV_RELEASED)) end_enter(w, e);
    hum(e);
}

// ref: ftNs_SpecialLwHit_Anim / ftNs_SpecialAirLwHit_Anim
static void hit_anim(World *w, Entity *e)
{
    note_release(e);
    tick_lag(e);
    if (!melee_anim_remaining(e)) {
        if (hold_or_end(w, e)) {
            melee_gfx_kill(w, e);   // ftCommon_8007DB24, then the aura again
            magnet_gfx(w, e);
        }
    }
    hum(e);
}

// ref: ftNs_SpecialLwTurn_Anim (getAttrStuff; no state enters the turn in the game: kept for its table)
static void turn_anim(World *w, Entity *e)
{
    note_release(e);
    tick_lag(e);
    MV_I(e, MV_TURN_FRAMES)--;
    if (CMD_VAR(e, 0) == 0 && (f32)MV_I(e, MV_TURN_FRAMES) <= DA(w, e, x78_PSI_MAGNET_UNK1)) {
        CMD_VAR(e, 0) = 1;
        e->posture.facing = -e->posture.facing;
    }
    if (MV_I(e, MV_TURN_FRAMES) <= 0) hold_or_end(w, e);
}

static void end_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_idle_enter(w, e);   // ftCommon_8007D92C
}

// The air states' fall: x84 frames without gravity, then x8C (ftNs_SpecialAirLw*_Phys)
static void air_fall(World *w, Entity *e)
{
    if (MV_I(e, MV_GRAVITY_DELAY) != 0) MV_I(e, MV_GRAVITY_DELAY)--;
    else melee_fall_step(e, DA(w, e, x8C_PSI_MAGNET_FALL_ACCEL), ATTR(w, e, terminal_velocity));
    melee_self_deaccel_quick_air(w, e);
}

// ftColl_8007AF10: the absorber's centre is computed again by its next test
static void absorb_refresh(Entity *e) { H(e)->absorb_done = 0; }

static void ground_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }
static void ground_absorb_phys(World *w, Entity *e)
{
    melee_phys_ground_friction(w, e);
    absorb_refresh(e);
}
static void air_absorb_phys(World *w, Entity *e)
{
    air_fall(w, e);
    absorb_refresh(e);
}

// ref: ft_80082708 / ft_80081D0C with ftCommon_GroundToAirStateChange / AirToGroundStateChange; the absorber's
// states make it again, the air-to-ground ones clamp the drift
static void to_air(World *w, Entity *e, s32 msid, u32 mf, bool absorbs)
{
    melee_ground_to_air(w, e, msid, mf);
    if (absorbs) absorber(w, e);
}
static void to_ground(World *w, Entity *e, s32 msid, u32 mf, bool absorbs)
{
    melee_air_to_ground(w, e, msid, mf);
    f32 max = ATTR(w, e, air_drift_max);   // ftCommon_ClampAirDrift
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
    if (absorbs) absorber(w, e);
}
static bool ground_left(World *w, Entity *e) { return !melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }

static void start_coll(World *w, Entity *e) { if (ground_left(w, e)) to_air(w, e, NS_MS_AIRLWSTART, MF_LW_COLL, false); }
static void hold_coll(World *w, Entity *e) { if (ground_left(w, e)) to_air(w, e, NS_MS_AIRLWHOLD, MF_LW_COLL, true); }
static void hit_coll(World *w, Entity *e) { if (ground_left(w, e)) to_air(w, e, NS_MS_AIRLWHIT, MF_LW_COLL, true); }
static void end_coll(World *w, Entity *e) { if (ground_left(w, e)) to_air(w, e, NS_MS_AIRLWEND, MF_LW_END, false); }
static void turn_coll(World *w, Entity *e) { if (ground_left(w, e)) to_air(w, e, NS_MS_AIRLWTURN, MF_LW_COLL, false); }
static void air_start_coll(World *w, Entity *e) { if (air_landed(w, e)) to_ground(w, e, NS_MS_LWSTART, MF_LW_COLL, false); }
static void air_hold_coll(World *w, Entity *e) { if (air_landed(w, e)) to_ground(w, e, NS_MS_LWHOLD, MF_LW_COLL, true); }
static void air_hit_coll(World *w, Entity *e) { if (air_landed(w, e)) to_ground(w, e, NS_MS_LWHIT, MF_LW_COLL, true); }
static void air_end_coll(World *w, Entity *e) { if (air_landed(w, e)) to_ground(w, e, NS_MS_LWEND, MF_LW_END, false); }
static void air_turn_coll(World *w, Entity *e) { if (air_landed(w, e)) to_ground(w, e, NS_MS_LWTURN, MF_LW_COLL, false); }

// ref: ftness.c:ftNs_Init_OnAbsorb -> ftnessspeciallw.c:ftNs_AbsorbThink_DecideAction: the absorbed damage
// heals Ness by x94_PSI_MAGNET_HEAL_MUL (truncated, down to 0), he turns toward it, and the magnet plays its
// hit (unless it already is, within x7C frames), its absorber made again
static void on_absorb(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    f32 heal = (f32)(s32)((f32)h->absorb_damage * DA(w, e, x94_PSI_MAGNET_HEAL_MUL));
    e->fighter.percent -= heal;
    if (e->fighter.percent < 0.0F) e->fighter.percent = 0.0F;
    e->posture.facing = h->absorb_dir < 0.0F ? -1 : 1;
    s32 ms = e->sm.id;
    if ((ms != NS_MS_LWHIT && ms != NS_MS_AIRLWHIT) || !(X(e)->anim_frame <= DA(w, e, x7C_PSI_MAGNET_UNK2))) {
        change(w, e, e->situation == SM_GROUND ? NS_MS_LWHIT : NS_MS_AIRLWHIT, MF_KEEP_GFX);
        absorber(w, e);
    }
}


// =====================================================================================================
// PK Flash (neutral B, ftnessspecialn.c; its articles itnesspkflash.c, itnesspkflashexplode.c), PK Fire (side B,
// ftnessspecials.c; itnesspkfire.c, itnesspkfirepillar.c) and PK Thunder (up B, ftnessspecialhi.c; itnesspkthunderball.c,
// itnesspkthundertrail.c). The sounds, the camera quakes and the model's turns are presentation.
// =====================================================================================================

// ftNs_MS_* (ref: ftNess/forward.h) of the moves above the PSI Magnet, and their submotions (ftNs_SM_*)
enum {
    NS_MS_ATTACKS4 = 341,
    NS_MS_NSTART = 348, NS_MS_NHOLD, NS_MS_NRELEASE, NS_MS_NEND, NS_MS_AIRNSTART, NS_MS_AIRNHOLD, NS_MS_AIRNRELEASE,
    NS_MS_AIRNEND, NS_MS_S, NS_MS_AIRS,
    NS_MS_HISTART, NS_MS_HIHOLD, NS_MS_HIEND, NS_MS_HI, NS_MS_AIRHISTART, NS_MS_AIRHIHOLD, NS_MS_AIRHIEND, NS_MS_AIRHI,
    NS_MS_AIRHIREBOUND,
};
enum {
    NS_SM_NSTART = 299, NS_SM_NHOLD0, NS_SM_NHOLD1, NS_SM_NEND, NS_SM_AIRNSTART, NS_SM_AIRNHOLD0, NS_SM_AIRNHOLD1,
    NS_SM_AIRNEND, NS_SM_S, NS_SM_AIRS, NS_SM_HISTART, NS_SM_HIHOLD, NS_SM_HIEND, NS_SM_HI, NS_SM_AIRHISTART,
    NS_SM_AIRHIHOLD, NS_SM_AIRHIEND, NS_SM_AIRHI, NS_SM_AIRHIREBOUND,
};
enum { MOVE_N = 18, MOVE_S = 19, MOVE_HI = 20 };   // FtMoveId

// ItemKind (ref: it/forward.h)
enum {
    IT_PKFIRE = 66, IT_PKFIRE_FLAME = 67, IT_PKFLASH = 68, IT_PKTHUNDER = 69, IT_PKTHUNDER1 = 70, IT_PKTHUNDER2 = 71,
    IT_PKTHUNDER3 = 72, IT_PKTHUNDER4 = 73, IT_PKFLASH_EXPLODE = 78, IT_NESS_BAT = 101,
};

// mv.ns.specialn (ref: ftNess/types.h; fp+0x2340)
enum { MV_N_GROUND = 0x0, MV_N_AIR = 0x4, MV_N_GRAV = 0x8, MV_N_DELAY = 0xC };
// mv.ns.specialhi, laid out again inside the 64 bytes of a state's variables (the game's keeps unused floats
// after unkVector1 and a z that stays 0): the flags to hit Ness himself, the two loop timers, the gravity
// delay, the ball's first two recorded positions, the Jibaku's direction (aerialVel), the vertical side it
// leaves by (facingDir), the GFX counter, the drop (fallAccel) and the velocity saved for the collision
enum {
    MV_H_COLL = 0x0, MV_H_T1 = 0x4, MV_H_T2 = 0x8, MV_H_GRAV = 0xC, MV_H_POS1 = 0x10, MV_H_POS2 = 0x1C, MV_H_ANG = 0x28,
    MV_H_FDIR = 0x2C, MV_H_JGFX = 0x30, MV_H_FALL = 0x34, MV_H_VEL = 0x38,
};
enum { CB_NS_DAMAGE = MCB_SPECIAL, CB_NS_FIRE };

// Fighter.u.ns (ref: ftNess/types.h ftNess_FighterVars): the articles he holds (an entity handle + 1, 0 none)
typedef struct NessVars {
    u32 _dead_state[4];   // (the first 16 bytes of sm.inst are the death states' timer and phase)
    s32 flash;            // x2240 pkflash_gobj
    s32 thunder;          // x2244 pkthunder_gobj
    s32 bat;              // x2248 bat_gobj
    s32 gfx;              // x224C pkthunder_gfx
    u32 streams;          // streams begun (Item_8026AE60's count, per fighter)
} NessVars;
_Static_assert(sizeof(NessVars) <= sizeof(((Entity *)0)->sm.inst), "NessVars");
static NessVars *FV(Entity *e) { return (NessVars *)e->sm.inst; }

// Kirby's PK Flash: his motion ids (ftKb_MS_NsSpecialNStart.. 435..442, Ness's order: + 87), the flash in his copy variables
// (u.kb.ns_flash_gobj), the flash item kinds of his hat file (It_Kind_Kirby_NessPKFlush / _Explode)
enum { KB_MS_NSSTART = 435, KB_NS_DELTA = KB_MS_NSSTART - NS_MS_NSTART };
static bool kb_ns(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static s32 *flash_slot(const World *w, Entity *e) { return kb_ns(w, e) ? &melee_kb_copy_vars(e)->ns.flash : &FV(e)->flash; }
// the state's id as Ness's PK Flash id
static s32 n_ms(const World *w, const Entity *e)
{
    s32 ms = e->sm.id;
    if (!kb_ns(w, e)) return ms;
    return ms >= KB_MS_NSSTART && ms <= KB_MS_NSSTART + 7 ? ms - KB_NS_DELTA : -1;
}
static void n_change(World *w, Entity *e, s32 ms, u32 flags, f32 start)
{
    melee_change_motion(w, e, kb_ns(w, e) ? ms + KB_NS_DELTA : ms, flags, start, 1.0F, 0.0F);
}

#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define MVV3(e, off) ((Vec3 *)&(e)->sm.vars[(off)])
#define MVV2(e, off) ((Vec2 *)&(e)->sm.vars[(off)])
#define IA(w, it, off) be_f32(melee_item_special((w), (it)) + (off))   // an article's special attributes
#define HALF_PI32 1.5707963705062866F
#define TAU64 (2.0 * MELEE_PI)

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

// ref: item.c:Item_8026AE60 — a new id for a set of items sharing their victims (ignoreItemID)
static u32 new_stream(World *w, Entity *e)
{
    return ((u32)(entity_index(w, e) + 1) << 16) | (++FV(e)->streams & 0xFFFFu);
}

static void clear_cmd_vars(Entity *e)   // Fighter_ClearCmdVars
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
}

// lb_8000B1CC(fp->parts[n].joint, NULL, &pos): Fighter.parts is indexed by the model's joint, so the game's
// fp->parts[FtPart_L2ndNa] is joint 24 whatever part Ness's table calls it (his head)
static Vec3 part_pos(const World *w, const Entity *e, s32 joint)
{
    return melee_joint_point(w, e, joint, v3(0.0F, 0.0F, 0.0F));
}

// ref: ftparts.c:ftPartSetRotX(fp, 0, rot): the whole model (TopN) turns about its x axis
static void set_rotx(const World *w, Entity *e, f32 rot)
{
    (void)w;
    e->pose.bone[0].r[0] = rot;   // fp->parts[0]
    e->pose.bone[0].flags &= ~(u32)SM_BONE_QUAT;
}
// rot = facing * atan2f(vx, vy) - pi/2 of the flight (Jibaku)
static void rotx_flight(const World *w, Entity *e)
{
    set_rotx(w, e, (FACING(e) * melee_atan2f(SELF(e).x, SELF(e).y)) - HALF_PI32);
}

// lbvector.c:lbvector_sin / lbvector_cos: the quintic approximations lbVector_RotateAboutUnitAxis turns with
static f32 lbv_sin(f32 a)
{
    if ((f64)a > MELEE_PI) a = (f32)((f64)a - TAU64);
    else if ((f64)a < -MELEE_PI) a = (f32)((f64)a + TAU64);
    return 0.9878619909286499F * a - 0.15527099370956421F * a * a * a + 0.0056429998949170113F * a * a * a * a * a;
}
static f32 lbv_cos(f32 a) { return lbv_sin((f32)((f64)a + MELEE_PI_2)); }

// ref: lbvector.c:lbVector_Angle (the three-component form, z = 0 here)
static f32 vec_angle(Vec3 a, Vec3 b)
{
    f32 la = melee_sqrtf(a.x * a.x + a.y * a.y + a.z * a.z), lb = melee_sqrtf(b.x * b.x + b.y * b.y + b.z * b.z);
    f32 ll = la * lb;
    if (ll > 0.0000000001F) {
        f32 c = (a.x * b.x + a.y * b.y + a.z * b.z) / ll;
        if (c > 1.0F) c = 1.0F;
        if (c < -1.0F) c = -1.0F;
        return melee_acosf(c);
    }
    return 0.0F;
}
static f32 vec_angle2(Vec2 n, Vec3 v) { return vec_angle(v3(n.x, n.y, 0.0F), v); }

// Item_NormalizeAngle (to 0..2pi) / ClampAngle
static void norm_angle(f32 *a)
{
    while (*a < 0.0F) *a = (f32)((f64)*a + TAU64);
    while ((f64)*a > TAU64) *a = (f32)((f64)*a - TAU64);
}

static Entity *spawn_item(World *w, Entity *owner, s32 kind, Vec3 pos, f32 facing)
{
    pos.z = 0.0F;   // Item_InitSpawnPosition(.., true)
    MeleeItemSpawn sp = { kind, owner, pos, facing, -1, false };
    return melee_item_spawn(w, &sp);
}

static void item_disown(Entity *it) { it->link.owner = SM_NO_ENTITY; }   // Item.owner = NULL

static bool item_life_over(Entity *it)   // it_80273130
{
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}

static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }

// ref: ftNs_StopGFX (ftNs_SpecialHiStopGFX): the PK Thunder's effects end while he is in one of its states
static void stop_gfx(World *w, Entity *e)
{
    s32 ms = e->sm.id;
    if (ms >= NS_MS_HISTART && ms <= NS_MS_AIRHIREBOUND) {
        melee_gfx_kill(w, e);
        FV(e)->gfx = 0;
    }
}

// ref: ftNs_AttackS4_ItemNessBatRemove / it_802AD6B8: the bat is destroyed
static void bat_remove(World *w, Entity *e)
{
    NessVars *v = FV(e);
    Entity *bat = item_ref(w, v->bat);
    v->bat = 0;
    if (bat) {
        item_disown(bat);
        melee_item_destroy(w, bat);
    }
}

// ref: ftnessspecialhi.c startGFX (efSync_Spawn(id, gobj, HipN))
static void start_gfx(World *w, Entity *e, u32 id)
{
    stop_gfx(w, e);
    melee_gfx_joint(w, e, id, MEK_ATTACH, FTPART_HIPN, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, 0);   // fp->parts[FtPart_HipN].joint
    FV(e)->gfx = 1;
}

// ---------------------------------------------------------------------------------------------------
// PK Flash's articles
// ---------------------------------------------------------------------------------------------------

// itFlashAttributes (ref: it/itPKFlash.h): the orb's, and itFlashExplAttributes: the explosion's
enum {
    FA_LIFE = 0x0, FA_SIZE_MUL = 0x4, FA_RISE_ANGLE = 0x10, FA_RISE = 0x14, FA_CONTROL = 0x18, FA_GRAVITY = 0x1C,
    FA_GFX_INIT = 0x8, FA_GFX_GROWTH = 0xC, FA_MAX_VX = 0x20, FA_MAX_VY = 0x24, FA_DELAY = 0x28,
};
enum { EA_SIZE_MUL = 0x0, EA_GFX_INIT = 0x4, EA_GFX_GROWTH = 0x8, EA_BASE_DAMAGE = 0xC, EA_DAMAGE_MUL = 0x10 };

// itPKFlush_ItemVars (Item.xDD4): xDD8 the charge, xDDC reflected, xDE0 the fighter whose move it is. The
// command script's variable 0 (Item.xDAC_itcmd_var0) counts the frames of its second state.
typedef struct Flash {
    f32 size;
    s32 reflected;
    s32 owner;
} Flash;
_Static_assert(sizeof(Flash) <= sizeof(((MeleeItem *)0)->vars), "Flash");
static Flash *FL(Entity *it) { return (Flash *)melee_item(it)->vars; }

// itPKFlushExplode_ItemVars: xDD4 the charge, xDD8 the hitbox's own size, xDDC the fighter
typedef struct Explode {
    f32 charge, size;
    s32 owner;
} Explode;
_Static_assert(sizeof(Explode) <= sizeof(((MeleeItem *)0)->vars), "Explode");
static Explode *EX(Entity *it) { return (Explode *)melee_item(it)->vars; }

// ref: ftNs_SpecialN_CheckSpecialNHold (Kirby's: ftKb_SpecialNNs_800FEC78): he holds the move and the flash is his
static bool flash_held(World *w, Entity *o)
{
    if (!o || !*flash_slot(w, o)) return false;
    s32 ms = n_ms(w, o);
    return ms == NS_MS_NHOLD || ms == NS_MS_AIRNHOLD;
}

// ref: ftNs_SpecialN_SetNULL (the flash's Destroyed): he forgets it and his callbacks (Kirby's ftKb_SpecialNNs_800FECBC
// only forgets it)
static void flash_forget(World *w, Entity *o)
{
    *flash_slot(w, o) = 0;
    if (!kb_ns(w, o)) H(o)->cb_take_dmg = MCB_NONE;
}

// ref: itnesspkflash.c it_2725_Logic102_Destroyed
static void flash_destroyed(World *w, Entity *it)
{
    Flash *f = FL(it);
    melee_item_hitbox_off(it, 0);
    Entity *own = fighter_ref(w, f->owner);
    if (own && melee_item_owner(w, it) == own) flash_forget(w, own);
    f->owner = 0;
}

// ref: itnesspkflash.c itNesspkflash_SetScale — the orb's model grows (presentation: MeleeItem.model_scale)
static void flash_set_scale(World *w, Entity *it)
{
    melee_item(it)->model_scale = FL(it)->size * ((IA(w, it, FA_GFX_GROWTH) - IA(w, it, FA_GFX_INIT)) / IA(w, it, FA_SIZE_MUL)) + IA(w, it, FA_GFX_INIT);
}

// ref: itNesspkflash_UnkMotion0_Anim: it grows by one a frame to the hitbox size multiplier; once he lets go of
// the hold (or its life ends) it waits to burst
static bool flash_anim0(World *w, Entity *it)
{
    Flash *f = FL(it);
    if (melee_item_anim_finished(w, it)) melee_item_set_state(w, it, 0);   // it_80272C6C: its model's animation again
    if (!f->reflected) {
        f->size += 1.0F;
        if (f->size >= IA(w, it, FA_SIZE_MUL)) f->size = IA(w, it, FA_SIZE_MUL);
        Entity *own = melee_item_owner(w, it);
        if (f->owner && ref_of(w, own) == f->owner && !flash_held(w, own)) {
            melee_item_set_state(w, it, 1);
            it->art.life = IA(w, it, FA_DELAY);
            CMD_VAR(it, 0) = 0;
        }
    }
    if (item_life_over(it)) {
        melee_item_set_state(w, it, 1);
        it->art.life = IA(w, it, FA_DELAY);
        CMD_VAR(it, 0) = 0;
    }
    flash_set_scale(w, it);
    return false;
}

static bool explode_anim(World *w, Entity *it);

// ref: it_802AF940, it_802AFA70: the explosion at the flash's place, with its charge
static void explode_spawn(World *w, Entity *own, Entity *flash)
{
    bool kb = melee_item_def(w, flash)->kind == IT_KIRBY_NESSPKFLUSH;
    Entity *ex = spawn_item(w, own, kb ? IT_KIRBY_NESSPKFLUSH_EXPLODE : IT_PKFLASH_EXPLODE, flash->posture.pos,
                            melee_item(flash)->facing);
    if (!ex) return;
    Explode *x = EX(ex);
    x->charge = FL(flash)->size;
    x->owner = ref_of(w, own);
    CMD_VAR(ex, 0) = CMD_VAR(ex, 1) = CMD_VAR(ex, 2) = 0;   // Item_ClearCmdVars
    melee_item_set_state(w, ex, 0);
    melee_item_set_lifetime(w, ex, 1024.0F);
    x->size = 0.0F;
    melee_item_step(w, ex);   // Item_802694CC
    explode_anim(w, ex);   // itNessPKFlashExplode_UnkMotion0_Anim once
    // ref: itnesspkflashexplode.c (it_802AF940's setup): the camera shakes by how charged the flash was (the rumble is not simulated)
    f32 ratio = x->charge / IA(w, ex, EA_SIZE_MUL);
    if (ratio > 0.84999996F) melee_gfx_quake(w, ex, MELEE_QK_MEDIUM);
    else if (ratio > 0.65F) melee_gfx_quake(w, ex, MELEE_QK_SMALL);
}

// ref: itNesspkflash_UnkMotion1_Anim: 18 frames after letting go it bursts
static bool flash_anim1(World *w, Entity *it)
{
    Flash *f = FL(it);
    CMD_VAR(it, 0)++;
    if (!f->reflected && f->owner) {
        Entity *own = melee_item_owner(w, it);
        if (own && ref_of(w, own) == f->owner && (s32)CMD_VAR(it, 0) >= (s32)IA(w, it, FA_DELAY) - 2) {
            explode_spawn(w, own, it);
            return true;
        }
    }
    flash_set_scale(w, it);
    return item_life_over(it);
}

// ref: itNesspkflash_UnkMotion2_Anim
static bool flash_anim2(World *w, Entity *it)
{
    flash_set_scale(w, it);
    return item_life_over(it);
}

// ref: itNesspkflash_UnkMotion0_Phys: while he holds the move the stick steers it sideways; it falls gently
static void flash_phys0(World *w, Entity *it)
{
    Flash *f = FL(it);
    Vec3 *v = &SELF(it);
    if (!f->reflected && f->owner) {
        Entity *own = melee_item_owner(w, it);
        if (own && ref_of(w, own) == f->owner && flash_held(w, own)) {
            f32 sx = LSX(own);
            if (sm_absf(sx) > 0.2F) {
                v->x += sx * IA(w, it, FA_CONTROL);
                if (sm_absf(v->x) > IA(w, it, FA_MAX_VX)) v->x = v->x > 0.0F ? IA(w, it, FA_MAX_VX) : -IA(w, it, FA_MAX_VX);
            }
        }
    }
    v->y -= IA(w, it, FA_GRAVITY);
    if (v->y < -IA(w, it, FA_MAX_VY)) v->y = -IA(w, it, FA_MAX_VY);
    v->z = 0.0F;
}
static void flash_phys_still(World *w, Entity *it)   // itResetVelocity
{
    (void)w;
    SELF(it) = v3(0.0F, 0.0F, 0.0F);
}

// ref: itNesspkflash_UnkMotion0_Coll -> it_802AA810: a ceiling above it, a floor below it, a wall in its way
// stops it (state 2: it fizzles after the explosion delay)
static bool flash_coll0(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air(w, it);
    Vec3 v = SELF(it);
    bool hit = false;
    if (v.y > 0.0F) hit |= (mask & SM_COLL_CEIL) != 0;
    else hit |= (mask & SM_COLL_FLOOR) != 0;
    if (v.x > 0.0F) hit |= (mask & SM_COLL_LWALL) != 0;
    else hit |= (mask & SM_COLL_RWALL) != 0;
    if (hit) {
        melee_item_set_state(w, it, 2);
        it->art.life = IA(w, it, FA_DELAY);
    }
    return false;
}

// ref: itNesspkflash_Logic102_Reflected: it turns back and is nobody's move any more
static bool flash_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    FL(it)->reflected = 1;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    SELF(it).x = -SELF(it).x;
    SELF(it).y = -SELF(it).y;
    SELF(it).z = 0.0F;
    return false;
}

static const MeleeItemState kFlashStates[3] = {
    { flash_anim0, flash_phys0, flash_coll0 }, { flash_anim1, flash_phys_still, NULL }, { flash_anim2, flash_phys_still, NULL },
};
static const MeleeItemDef kFlash = {
    .kind = IT_PKFLASH, .name = "ness_pkflush", .states = kFlashStates, .nstates = 3, .load_states = 3, .anim_frames = 1,
    .draw_anim = true, .destroyed = flash_destroyed, .reflected = flash_reflected, .clanked = destroy_now,
    .absorbed = destroy_now, .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE,
};

// ref: itNessPKFlashExplode_UnkMotion0_Anim: the hitbox grows with the charge; its damage is set once, and it ends
// with its model's animation
static bool explode_anim(World *w, Entity *it)
{
    Explode *x = EX(it);
    f32 scale = x->charge * ((IA(w, it, EA_GFX_GROWTH) - IA(w, it, EA_GFX_INIT)) / IA(w, it, EA_SIZE_MUL)) + IA(w, it, EA_GFX_INIT);
    Hitbox *hb = &it->hit.hb[0];
    if (CMD_VAR(it, 2) == 0 && hb->state != SM_HB_OFF) {
        melee_item_set_hitbox_damage(w, it, hb, (u32)(x->charge * IA(w, it, EA_DAMAGE_MUL) + IA(w, it, EA_BASE_DAMAGE)));
        CMD_VAR(it, 2) = 1;
    }
    if (x->size == 0.0F) x->size = hb->radius;
    hb->radius = x->size * scale;
    melee_item(it)->jscale = scale;   // HSD_JObjSetScale (the hitbox's own offsets stay 0)
    melee_item(it)->model_scale = scale;
    return melee_item_anim_finished(w, it);
}
static void explode_phys(World *w, Entity *it) { flash_phys_still(w, it); }
static bool explode_coll(World *w, Entity *it) { (void)w, (void)it; return false; }
static const MeleeItemState kExplodeStates[1] = { { explode_anim, explode_phys, explode_coll } };
static void explode_destroyed(World *w, Entity *it)
{
    (void)w;
    melee_item_hitbox_off(it, 0);
    item_disown(it);
}
static const MeleeItemDef kExplode = {
    .kind = IT_PKFLASH_EXPLODE, .name = "ness_pkflush_explode", .states = kExplodeStates, .nstates = 1, .load_states = 1,
    .anim_frames = 1, .draw_anim = true, .destroyed = explode_destroyed, .clanked = destroy_now, .absorbed = destroy_now,
    .shield_bounced = destroy_now, .hit_shield = destroy_now, .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE,
};
// Kirby's (his hat file's articles, the same code: itnesspkflash.c's It_Kind_Kirby_NessPKFlush cases)
const MeleeItemDef kMeleeKbNessFlash = {
    .kind = IT_KIRBY_NESSPKFLUSH, .name = "kirby_nesspkflush", .states = kFlashStates, .nstates = 3, .load_states = 3,
    .anim_frames = 1, .draw_anim = true, .destroyed = flash_destroyed, .reflected = flash_reflected, .clanked = destroy_now,
    .absorbed = destroy_now, .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE,
};
const MeleeItemDef kMeleeKbNessFlashExplode = {
    .kind = IT_KIRBY_NESSPKFLUSH_EXPLODE, .name = "kirby_nesspkflush_explode", .states = kExplodeStates, .nstates = 1,
    .load_states = 1, .anim_frames = 1, .draw_anim = true, .destroyed = explode_destroyed, .clanked = destroy_now,
    .absorbed = destroy_now, .shield_bounced = destroy_now, .hit_shield = destroy_now,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE,
};

// ---------------------------------------------------------------------------------------------------
// PK Fire's articles: the bolt and the pillar
// ---------------------------------------------------------------------------------------------------

// itNessPKFirepillarAttributes (the bolt reads the same layout): x0 its life, x4 what a hit costs / the pillar's
// height above the bolt, x8 the pillar's smallest scale
enum { PA_LIFE = 0x0, PA_X4 = 0x4, PA_SCALE = 0x8 };

// ref: itNesspkfirepillar_802AA494: the pillar rises where the bolt met someone
static void pillar_spawn(World *w, Entity *bolt)
{
    Entity *own = melee_item_owner(w, bolt);
    if (!own) return;
    Vec3 pos = bolt->posture.pos;
    pos.y += IA(w, bolt, PA_X4);
    Entity *p = spawn_item(w, own, IT_PKFIRE_FLAME, pos, melee_item(bolt)->facing);
    if (!p) return;
    melee_item_set_state(w, p, 0);
    melee_item_set_lifetime(w, p, IA(w, p, PA_LIFE));
}

// ref: itNesspkfire_UnkMotion0_Anim
static bool bolt_anim(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}
// ref: itNesspkfire_UnkMotion0_Coll -> it_8026E058: any floor or wall ends it
static bool bolt_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air(w, it);
    return (mask & (SM_COLL_FLOOR | SM_COLL_LWALL | SM_COLL_RWALL)) != 0;
}
// ref: it_2725_Logic23_DmgDealt / _Clanked
static bool bolt_hit(World *w, Entity *it)
{
    pillar_spawn(w, it);
    return true;
}
// ref: itNessPKFire_Logic23_Reflected (it_80273030): back with the reflector's speed
static bool bolt_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    v->x = -v->x * it->art.speed_mul;
    v->y = -v->y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;
    return false;
}
// ref: it_2725_Logic23_ShieldBounced: the model turns the other way; itColl_BounceOffShield
static bool bolt_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y);   // lbVector_Mirror
    v->x -= d * n.x, v->y -= d * n.y;
    if (!(sm_absf(v->x) < 0.00001F) || m->facing == 0.0F) m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    return false;
}

static const MeleeItemState kBoltStates[1] = { { bolt_anim, NULL, bolt_coll } };
static const MeleeItemDef kBolt = {
    .kind = IT_PKFIRE, .name = "ness_pkfire", .states = kBoltStates, .nstates = 1, .load_states = 1,
    .dmg_dealt = bolt_hit, .reflected = bolt_reflected, .clanked = bolt_hit, .absorbed = destroy_now,
    .shield_bounced = bolt_shield_bounced, .hit_shield = destroy_now,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};

// ref: itNesspkfirepillar_UnkMotion0_Anim: the pillar shrinks with its life
static bool pillar_anim(World *w, Entity *it)
{
    f32 a = IA(w, it, PA_SCALE);
    f32 scale = a + (it->art.life * (1.0F - a)) / IA(w, it, PA_LIFE);
    const MeleeArticle *ar = melee_item_article(w, it);
    (void)ar;
    scale *= ItemAttr_x60_scale(data_ptr(world_data(w, SM_GAME_MELEE), melee_item_article(w, it)->common));
    melee_item(it)->jscale = scale;   // HSD_JObjSetScale: its hitboxes' offsets follow
    if (it->art.life <= 0.0F) return true;
    it->art.life -= 1.0F;
    return false;
}
// ref: itNesspkfirepillar_UnkMotion0_Phys (@bug: ground_or_air = GA_Air, so it always falls)
static void pillar_phys(World *w, Entity *it)
{
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), melee_item_article(w, it)->common);
    it->situation = SM_AIR;   // (ground_or_air = GA_Air)
    melee_item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
}
// ref: itNesspkfirepillar_UnkMotion0_Coll -> it_8026E414: a floor stops it (itResetVelocity)
static bool pillar_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air(w, it);
    if (mask & SM_COLL_FLOOR) {
        melee_item_restore_ecb(it);  // it_80275DFC
        it->situation = SM_GROUND;   // it_802762B0
        SELF(it) = v3(0.0F, 0.0F, 0.0F);   // itResetVelocity
    }
    return false;
}
// ref: itNesspkfirepillar_Logic24_DmgReceived: what it has taken shortens it
static bool pillar_dmg_received(World *w, Entity *it)
{
    it->art.life = -(((f32)melee_item(it)->dmg_taken * IA(w, it, PA_X4)) - it->art.life);
    if (it->art.life <= 0.0F) it->art.life = 1.0F;
    return false;
}
static const MeleeItemState kPillarStates[1] = { { pillar_anim, pillar_phys, pillar_coll } };
static const MeleeItemDef kPillar = {
    .kind = IT_PKFIRE_FLAME, .name = "ness_pkfire_flame", .states = kPillarStates, .nstates = 1, .load_states = 1,
    .dmg_received = pillar_dmg_received, .anim_frames = 1, .draw_anim = true, .art_flags = SM_ARTF_PROJECTILE,
};

// ---------------------------------------------------------------------------------------------------
// PK Thunder's articles: the head and its trail
// ---------------------------------------------------------------------------------------------------

// itPKThunderAttributes: x0 life, x4 speed, x8 start angle (degrees), xC stick threshold, x10 turn (degrees)
enum { TA_LIFE = 0x0, TA_SPEED = 0x4, TA_ANGLE = 0x8, TA_THRESHOLD = 0xC, TA_TURN = 0x10 };

// itPKThunder_ItemVars (Item.xDD4): the last positions (the game keeps 16; only 0..12 are read), angles[0] (the
// steered angle), xEEC the speed, xEF8 the frames, xEFC the trail pieces made, xF00 reflected, xF04 the fighter, xDD4 the
// trail pieces
typedef struct Ball {
    Vec2 pos[13];
    f32 angle, speed;
    s32 frame, trails, reflected, owner;
    s32 trail[6];
} Ball;
_Static_assert(sizeof(Ball) <= sizeof(((MeleeItem *)0)->vars) + sizeof(((MeleeItem *)0)->vars2), "Ball");
static Ball *BL(Entity *it) { return (Ball *)melee_item(it)->vars; }

// itNesspkthundertrail_ItemVars: x0 the head, x4 which piece, x8 the frame
typedef struct Trail {
    s32 ball, idx, frame;
} Trail;
_Static_assert(sizeof(Trail) <= sizeof(((MeleeItem *)0)->vars), "Trail");
static Trail *TR(Entity *it) { return (Trail *)melee_item(it)->vars; }

static const s32 kTrailKind[6] = { IT_PKTHUNDER1, IT_PKTHUNDER1, IT_PKTHUNDER1, IT_PKTHUNDER2, IT_PKTHUNDER3, IT_PKTHUNDER4 };

// ref: it_802AB3F0 / it_802AB468: where the head was 2*idx frames ago
static Vec2 ball_pos(const Entity *ball, s32 idx) { return BL((Entity *)ball)->pos[idx * 2]; }

// ref: it_802AC58C: the head lets a piece go (hitboxes off, nobody's)
static void trail_release(World *w, Entity *tr)
{
    (void)w;
    melee_item_hitbox_off(tr, 0);
    TR(tr)->ball = 0;
    item_disown(tr);
}

// ref: it_802AC43C: a piece of the trail at the head's place
static Entity *trail_spawn(World *w, Entity *own, Entity *ball, s32 idx)
{
    if (idx < 0 || idx > 5) return NULL;
    Entity *spawner = own ? own : melee_item_owner(w, ball);
    if (!spawner) return NULL;
    Entity *tr = spawn_item(w, spawner, kTrailKind[idx], ball->posture.pos, melee_item(ball)->facing);
    if (!tr) return NULL;
    melee_item(tr)->ignore_id = melee_item(ball)->ignore_id;   // SpawnItem.x40 -> xAC4_ignoreItemID
    Trail *t = TR(tr);
    t->ball = ref_of(w, ball);
    t->idx = idx;
    t->frame = 0;
    CMD_VAR(tr, 0) = CMD_VAR(tr, 1) = CMD_VAR(tr, 2) = 0;
    SELF(tr) = v3(0.0F, 0.0F, 0.0F);
    melee_item_set_state(w, tr, 0);   // it_802AC604
    if (!own) item_disown(tr);        // the head of a turned-back flash: nobody's (gobj NULL)
    return tr;
}

// ref: itNesspkthundertrail_UnkMotion0_Anim: it goes with its head
static bool trail_anim(World *w, Entity *tr)
{
    Trail *t = TR(tr);
    t->frame++;
    return item_ref(w, t->ball) == NULL || t->ball == 0;
}
// ref: itNesspkthundertrail_UnkMotion0_Phys: it follows the head's record
static void trail_phys(World *w, Entity *tr)
{
    Trail *t = TR(tr);
    Entity *ball = item_ref(w, t->ball);
    if (!ball) return;
    Vec2 p = ball_pos(ball, t->idx);
    tr->posture.pos.x = p.x, tr->posture.pos.y = p.y;
}
static const MeleeItemState kTrailStates[1] = { { trail_anim, trail_phys, NULL } };
#define TRAIL_DEF(kind_, name_) \
    { .kind = (kind_), .name = (name_), .states = kTrailStates, .nstates = 1, .load_states = 1, .anim_frames = 1, .draw_anim = true, .art_flags = SM_ARTF_PROJECTILE }
static const MeleeItemDef kTrail1 = TRAIL_DEF(IT_PKTHUNDER1, "ness_pkthunder1");
static const MeleeItemDef kTrail2 = TRAIL_DEF(IT_PKTHUNDER2, "ness_pkthunder2");
static const MeleeItemDef kTrail3 = TRAIL_DEF(IT_PKTHUNDER3, "ness_pkthunder3");
static const MeleeItemDef kTrail4 = TRAIL_DEF(IT_PKTHUNDER4, "ness_pkthunder4");

// ref: it_802AB90C (the head's Destroyed): the pieces go, and so does the fighter's hold of it
static void ball_destroyed(World *w, Entity *it)
{
    Ball *b = BL(it);
    melee_item_hitbox_off(it, 0);
    Entity *f = fighter_ref(w, b->owner);
    if (b->owner && b->reflected == 0 && f && melee_item_owner(w, it) == f) {
        // ref: ftNs_SpecialHi_ItemPKThunderRemove (OnTakeDamage?)
        NessVars *v = FV(f);
        v->thunder = 0;
        stop_gfx(w, f);
        H(f)->cb_take_dmg = MCB_NONE;
        set_rotx(w, f, 0.0F);
    }
    b->owner = 0;
    for (int i = 0; i < 6; i++) {
        Entity *tr = item_ref(w, b->trail[i]);
        if (tr) trail_release(w, tr);
        b->trail[i] = 0;
    }
}

// ref: itNesspkthunderball_UnkMotion0_Anim: a piece of the trail every second frame to six; it ends when he
// leaves the control loop, its life is out, or it is no longer his
static bool ball_anim(World *w, Entity *it)
{
    Ball *b = BL(it);
    if (b->frame >= 0 && b->frame <= 10 && !(b->frame & 1) && b->trails <= 5) {
        Entity *own = melee_item_owner(w, it);
        Entity *f = fighter_ref(w, b->owner);
        Entity *tr = trail_spawn(w, own && own == f ? f : NULL, it, b->trails);
        b->trail[b->trails] = ref_of(w, tr);
        b->trails++;
    }
    b->frame++;
    if (b->reflected == 0 && b->owner) {
        Entity *own = melee_item_owner(w, it);
        Entity *f = fighter_ref(w, b->owner);
        if (own && own == f) {
            if (!(f->sm.id == NS_MS_HIHOLD || f->sm.id == NS_MS_AIRHIHOLD)) return true;   // ftNs_SpecialHi_CheckSpecialHiHold
        } else {
            return true;   // (it_802AB90C runs as its Destroyed)
        }
    }
    return item_life_over(it);
}

// ref: itNesspkthunderball_UnkMotion0_Phys: his stick turns it, a little at a time; the last positions shift
static void ball_phys(World *w, Entity *it)
{
    Ball *b = BL(it);
    Vec3 *vel = &SELF(it);
    Entity *own = melee_item_owner(w, it);
    Entity *f = fighter_ref(w, b->owner);
    if (b->reflected == 0 && b->owner && own && own == f && (f->sm.id == NS_MS_HIHOLD || f->sm.id == NS_MS_AIRHIHOLD)) {
        Vec3 stick = v3(LSX(f), LSY(f), 0.0F);
        f32 thr = IA(w, it, TA_THRESHOLD);
        if (sm_absf(stick.x) > thr || sm_absf(stick.y) > thr) {
            f32 angle = vec_angle(*vel, stick);
            f32 cross = vel->x * stick.y - vel->y * stick.x;   // lbVector_CrossprodNormalized(..).z: only its sign
            f32 turn = IA(w, it, TA_TURN);
            f32 d45 = 45.0F * 0.017453292F;   // MTXDegToRad(45)
            if (angle >= d45) {
                if (cross > 0.0F) b->angle += turn * 0.017453292F;
                else if (cross < 0.0F) b->angle -= turn * 0.017453292F;
            }
            if (angle < d45) {
                if (cross > 0.0F) b->angle += angle / (45.0F / turn);
                else if (cross < 0.0F) b->angle -= angle / (45.0F / turn);
            }
            while ((f64)b->angle < -TAU64) b->angle = (f32)((f64)b->angle + TAU64);
            while ((f64)b->angle > TAU64) b->angle = (f32)((f64)b->angle - TAU64);
            vel->x = b->speed * melee_cosf(b->angle);
            vel->y = b->speed * melee_sinf(b->angle);
            vel->z = 0.0F;
        }
    }
    for (int i = 11; i >= 0; i--) b->pos[i + 1] = b->pos[i];
    b->pos[0] = (Vec2){ it->posture.pos.x, it->posture.pos.y };
}

// ref: itNesspkthunderball_UnkMotion0_Coll -> it_802AB4B8: any surface in its way ends it
static bool ball_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air(w, it);
    Vec3 v = SELF(it);
    bool hit = false;
    if (v.y > 0.0F) hit |= (mask & SM_COLL_CEIL) != 0;
    else hit |= (mask & SM_COLL_FLOOR) != 0;
    if (v.x > 0.0F) hit |= (mask & SM_COLL_LWALL) != 0;
    else hit |= (mask & SM_COLL_RWALL) != 0;
    return hit;
}

// ref: it_802AC098 (reflected): it turns round with its trail gone, and is not his any more
static bool ball_reflected(World *w, Entity *it)
{
    Ball *b = BL(it);
    Entity *f = fighter_ref(w, b->owner);
    if (b->owner) {
        if (f && melee_item_owner(w, it) == f) {
            // ref: ftNs_SpecialHi_ItemPKThunderCheckOwn
            if (FV(f)->thunder == ref_of(w, it)) FV(f)->thunder = 0;
        }
        b->owner = 0;
    }
    b->reflected = 1;
    b->angle = (f32)((f64)b->angle + MELEE_PI);
    norm_angle(&b->angle);
    for (int i = 0; i < 6; i++) {
        Entity *tr = item_ref(w, b->trail[i]);
        if (tr) trail_release(w, tr);
        b->trail[i] = 0;
    }
    b->frame = 0;
    b->trails = 0;
    for (int i = 1; i < 13; i++) b->pos[i] = b->pos[0];
    SELF(it).x = b->speed * melee_cosf(b->angle);
    SELF(it).y = b->speed * melee_sinf(b->angle);
    SELF(it).z = 0.0F;
    (void)w;
    return false;
}
// ref: it_802AC35C: a shield mirrors its flight
static bool ball_shield_bounced(World *w, Entity *it)
{
    (void)w;
    Ball *b = BL(it);
    Vec3 *v = &SELF(it);
    Vec3 n = melee_item(it)->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y);
    v->x -= d * n.x, v->y -= d * n.y;
    v->z = 0.0F;
    b->angle = melee_atan2f(v->y, v->x);
    norm_angle(&b->angle);
    return false;
}

static const MeleeItemState kBallStates[1] = { { ball_anim, ball_phys, ball_coll } };
static const MeleeItemDef kBall = {
    .kind = IT_PKTHUNDER, .name = "ness_pkthunder", .states = kBallStates, .nstates = 1, .load_states = 1, .anim_frames = 1,
    .draw_anim = true,
    .destroyed = ball_destroyed, .dmg_dealt = destroy_now, .reflected = ball_reflected, .clanked = destroy_now,
    .absorbed = destroy_now, .shield_bounced = ball_shield_bounced, .hit_shield = destroy_now,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};

// ref: it_802AB58C, it_802ABA4C: the head at his hand, going up
static Entity *ball_spawn(World *w, Entity *e, Vec3 pos)
{
    Entity *it = spawn_item(w, e, IT_PKTHUNDER, pos, FACING(e));
    if (!it) return NULL;
    melee_item(it)->ignore_id = new_stream(w, e);   // SpawnItem.x40 = Item_8026AE60()
    CMD_VAR(it, 0) = CMD_VAR(it, 1) = CMD_VAR(it, 2) = 0;
    Ball *b = BL(it);
    memset(b, 0, sizeof *b);
    for (int i = 0; i < 13; i++) b->pos[i] = (Vec2){ pos.x, pos.y };
    b->owner = ref_of(w, e);
    melee_item_set_state(w, it, 0);
    melee_item_set_lifetime(w, it, IA(w, it, TA_LIFE));
    b->angle = IA(w, it, TA_ANGLE) * 0.017453292F;   // MTXDegToRad
    b->speed = IA(w, it, TA_SPEED);
    SELF(it) = v3(0.0F, b->speed, 0.0F);
    return it;
}

// the articles in ftData.x48_items order (ref: ftNs_Init_OnLoad); the bat (9) is cosmetic, the yo-yo (10) is not here
// ---------------------------------------------------------------------------------------------------
// The baseball bat (ref: itnessbat.c): an item in his hand for the forward smash; it goes when he leaves the move
// ---------------------------------------------------------------------------------------------------

// ref: itNessbat_UnkMotion0_Anim (ftNs_AttackS4_CheckNessBatRemove)
static bool bat_anim(World *w, Entity *it)
{
    Entity *f = melee_item_owner(w, it);
    if (!f) return true;
    if (f->sm.id != NS_MS_ATTACKS4 || FV(f)->bat != ref_of(w, it)) {
        if (FV(f)->bat == ref_of(w, it)) FV(f)->bat = 0;   // ftNs_AttackS4_ItemNessBatSetNULL
        item_disown(it);
        return true;
    }
    return false;
}
static void bat_phys(World *w, Entity *it) { (void)w, (void)it; }
static bool bat_coll(World *w, Entity *it) { (void)w, (void)it; return false; }
// ref: it_2725_Logic58_PickedUp
static void bat_picked_up(World *w, Entity *it) { melee_item_set_state(w, it, 0); }
static const MeleeItemState kBatStates[2] = { { bat_anim, bat_phys, bat_coll }, { NULL, NULL, NULL } };
static const MeleeItemDef kBat = {
    .kind = IT_NESS_BAT, .name = "ness_bat", .states = kBatStates, .nstates = 2, .load_states = 2, .picked_up = bat_picked_up,
    .draw_anim = false,
};
static const MeleeItemDef *const kNessItems[] = {
    &kBolt, &kPillar, &kFlash, &kBall, &kTrail1, &kTrail2, &kTrail3, &kTrail4, &kExplode, &kBat,
};

// ---------------------------------------------------------------------------------------------------
// The fighter's side
// ---------------------------------------------------------------------------------------------------

// FTNESS_SPECIALN_COLL_FLAG / FTNESS_SPECIALHI_COLL_FLAG (the same eight bits) and FTNESS_JIBAKU_COLL_FLAG
#define MF_SP_COLL MF_LW_END
#define MF_JIBAKU_COLL (MF_LW_COLL | MF_SKIP_HIT)

// ref: ft_081B.c:ft_80082708 / ft_800827A0 / ft_80081D0C
static bool ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }

// ref: ftNs_Init_OnDamage: ftNs_AttackHi4_YoyoItemDespawn (the yo-yo is not here), ftNs_SpecialN_ItemPKFlushSetNULL,
// ftNs_SpecialHi_TakeDamage and ftNs_AttackS4_ItemNessBatRemove
static void on_damage(World *w, Entity *e)
{
    NessVars *v = FV(e);
    Entity *fl = item_ref(w, v->flash);
    if (fl) {   // it_802AAA50: the flash is nobody's now
        item_disown(fl);
        FL(fl)->owner = 0;
    }
    v->flash = 0;
    H(e)->cb_take_dmg = MCB_NONE;
    Entity *th = item_ref(w, v->thunder);
    if (th) {   // it_802AB9C0: the head and its trail are nobody's
        Ball *b = BL(th);
        if (b->reflected == 0) {
            item_disown(th);
            for (int i = 0; i < 6; i++) {
                Entity *tr = item_ref(w, b->trail[i]);
                if (tr) item_disown(tr);
            }
        }
    }
    v->thunder = 0;
    stop_gfx(w, e);
    H(e)->cb_take_dmg = MCB_NONE;
    set_rotx(w, e, 0.0F);
    bat_remove(w, e);
}

// ---- PK Flash --------------------------------------------------------------------------------------

// ref: ftNs_SpecialN_Enter's attribute block / SetPKFlashAttr
static void n_attrs(World *w, Entity *e)
{
    MV_I(e, MV_N_GROUND) = DA(w, e, x0_PKFLASH_TIMER1_LOOPFRAMES);
    MV_I(e, MV_N_AIR) = DA(w, e, x4_PKFLASH_TIMER2_LOOPFRAMES);
    MV_I(e, MV_N_GRAV) = DA(w, e, x8_PKFLASH_GRAVITY_DELAY);
    *flash_slot(w, e) = 0;
    MV_I(e, MV_N_DELAY) = DA(w, e, xC_PKFLASH_MINCHARGEFRAMES);
    if (!kb_ns(w, e)) H(e)->cb_take_dmg = MCB_NONE;   // (Kirby's ftKb_SetNsFlashAttr leaves it)
}

// ref: ftNs_SpecialNStart_Enter / ftNs_SpecialAirNStart_Enter
static void special_n(World *w, Entity *e)
{
    n_change(w, e, NS_MS_NSTART, MF_NONE, 0.0F);   // (Kirby's: ftKb_SpecialNNs_800FED38)
    clear_cmd_vars(e);
    n_attrs(w, e);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}
static void special_air_n(World *w, Entity *e)
{
    n_change(w, e, NS_MS_AIRNSTART, MF_NONE, 0.0F);   // (Kirby's: ftKb_SpecialNNs_800FEDD0)
    clear_cmd_vars(e);
    SELF(e).y = 0.0F;
    n_attrs(w, e);
    melee_anim_step(w, e);
}

// ref: ftNs_PKFlash_Init: the flash at the hand (L2ndNa), a little above
// (Kirby's, ftKb_NsSpecialNStart_Anim_inline: at his WaistN, his own flash kind, his damage callbacks)
static void flash_init(World *w, Entity *e, Vec3 pos)
{
    s32 *slot = flash_slot(w, e);
    if (*slot) return;
    pos.z = 0.0F;
    pos.y += 3.0F * 1.0F;   // x34_scale.y
    Entity *fl = spawn_item(w, e, kb_ns(w, e) ? IT_KIRBY_NESSPKFLUSH : IT_PKFLASH, pos, FACING(e));
    if (fl) {
        Flash *f = FL(fl);
        CMD_VAR(fl, 0) = CMD_VAR(fl, 1) = CMD_VAR(fl, 2) = 0;   // Item_ClearCmdVars
        melee_item_set_lifetime(w, fl, IA(w, fl, FA_LIFE));
        f->size = 0.0F;
        f->reflected = 0;
        f->owner = ref_of(w, e);
        // it_802AAA80: state 0, and its launch
        melee_item_set_state(w, fl, 0);
        melee_item_set_lifetime(w, fl, IA(w, fl, FA_LIFE));
        f->size = 0.0F;
        f->reflected = 0;
        f32 angle = (0.017453292F * IA(w, fl, FA_RISE_ANGLE) * melee_item(fl)->facing) + HALF_PI32;
        SELF(fl).x = -IA(w, fl, FA_RISE) * melee_cosf(angle);
        SELF(fl).y = IA(w, fl, FA_RISE) * melee_sinf(angle);
        SELF(fl).z = 0.0F;
        *slot = ref_of(w, fl);
        H(e)->cb_take_dmg = CB_NS_DAMAGE;   // (Kirby's: take_dmg_cb ftKb_Init_800EE7B8 -> ftKb_SpecialNNs_800FECE8)
    }
}

// ref: ftNs_SpecialNStart_Anim / ftNs_SpecialAirNStart_Anim
static void nstart_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    // (the joint's matrix is still the last frame's; Kirby's is parts[FtPart_WaistN], joint 5)
    Vec3 hand = part_pos(w, e, kb_ns(w, e) ? 5 : 24 /* FtPart_L2ndNa */);
    n_change(w, e, n_ms(w, e) == NS_MS_NSTART ? NS_MS_NHOLD : NS_MS_AIRNHOLD, MF_NONE, 0.0F);
    flash_init(w, e, hand);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
}

// ref: ftNs_SpecialNRelease_Anim / ftNs_SpecialAirNRelease_Anim (the hold's too): while the flash lives he holds; once
// it is gone (or he let it go) the two timers run out and the end follows
static void nhold_anim(World *w, Entity *e)
{
    s32 *slot = flash_slot(w, e), ms = n_ms(w, e);
    bool air = ms >= NS_MS_AIRNSTART;
    s32 release = air ? NS_MS_AIRNRELEASE : NS_MS_NRELEASE;
    if (MV_I(e, MV_N_GROUND) != 0) MV_I(e, MV_N_GROUND)--;
    Entity *fl = item_ref(w, *slot);
    if (!*slot && MV_I(e, MV_N_AIR) != 0) MV_I(e, MV_N_AIR)--;
    if (!*slot) {
        if (MV_I(e, MV_N_GROUND) <= 0 && MV_I(e, MV_N_AIR) <= 0) {
            n_change(w, e, air ? NS_MS_AIRNEND : NS_MS_NEND, MF_NONE, 0.0F);
            return;
        }
        if (ms != release) n_change(w, e, release, MF_NONE, X(e)->anim_frame);
        return;
    }
    if (!fl || melee_item_owner(w, fl) != e) {   // it_802AA7E4(flash) != gobj
        *slot = 0;
        return;
    }
    if (melee_item(fl)->msid == 2 && ms != release)   // it_802AA7F0
        n_change(w, e, release, MF_NONE, X(e)->anim_frame);
}

// ref: ftNs_SpecialNRelease_IASA / ftNs_SpecialAirNRelease_IASA: the minimum charge counts down; then, with B up, he
// lets go of the flash (it bursts on its own)
static void nhold_iasa(World *w, Entity *e)
{
    (void)w;
    MV_I(e, MV_N_DELAY)--;
    if (MV_I(e, MV_N_DELAY) <= 0) MV_I(e, MV_N_DELAY) = 0;
    else return;
    if (held_b(e)) return;
    *flash_slot(w, e) = 0;
    if (!kb_ns(w, e)) H(e)->cb_take_dmg = MCB_NONE;   // (Kirby's ftKb_NsSpecialNHold_IASA leaves it)
}

// ref: ftNs_SpecialNEnd_Anim
static void nend_anim(World *w, Entity *e)
{
    n_attrs(w, e);   // SetPKFlashAttr
    set_rotx(w, e, 0.0F);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
// ref: ftNs_SpecialAirNEnd_Anim: the helpless fall (or none) after it
static void airnend_anim(World *w, Entity *e)
{
    n_attrs(w, e);
    set_rotx(w, e, 0.0F);
    if (melee_anim_remaining(e)) return;
    f32 lag = DA(w, e, x1C_PKFLASH_LANDING_LAG);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
}

static void n_phys_ground_start(World *w, Entity *e)
{
    if (MV_I(e, MV_N_GRAV) != 0) MV_I(e, MV_N_GRAV)--;
    melee_phys_ground_friction(w, e);
}
static void n_phys_ground(World *w, Entity *e) { melee_phys_ground_friction(w, e); }
static void n_phys_air(World *w, Entity *e)
{
    if (MV_I(e, MV_N_GRAV) != 0) MV_I(e, MV_N_GRAV)--;
    else melee_fall_step(e, DA(w, e, x14_PKFLASH_FALL_ACCEL), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}

// ref: ftNs_SpecialN*_Coll (ft_80082708 / ft_80081D0C with ftCommon_GroundToAirStateChange / AirToGround...)
static s32 n_kb_ms(const World *w, const Entity *e, s32 ms)   // (the PK Flash ids as Kirby's)
{
    return kb_ns(w, e) && ms >= NS_MS_NSTART && ms <= NS_MS_AIRNEND ? ms + KB_NS_DELTA : ms;
}
static void n_ground_coll(World *w, Entity *e, s32 air_ms)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) melee_ground_to_air(w, e, n_kb_ms(w, e, air_ms), MF_SP_COLL);
}
static void n_air_coll(World *w, Entity *e, s32 ground_ms)
{
    if (melee_env_air(w, e, 0, true)) melee_air_to_ground(w, e, n_kb_ms(w, e, ground_ms), MF_SP_COLL);
}
static void nstart_coll(World *w, Entity *e) { n_ground_coll(w, e, NS_MS_AIRNSTART); }
static void nhold_coll(World *w, Entity *e) { n_ground_coll(w, e, NS_MS_AIRNHOLD); }
static void nend_coll(World *w, Entity *e) { n_ground_coll(w, e, NS_MS_AIRNEND); }
static void airnstart_coll(World *w, Entity *e) { n_air_coll(w, e, NS_MS_NSTART); }
static void airnhold_coll(World *w, Entity *e) { n_air_coll(w, e, NS_MS_NHOLD); }
static void airnend_coll(World *w, Entity *e) { n_air_coll(w, e, NS_MS_NEND); }

// ---- PK Fire ---------------------------------------------------------------------------------------

// ref: ftNs_SpecialS_Enter / ftNs_SpecialAirS_Enter
static void s_enter_common(World *w, Entity *e, s32 msid)
{
    H(e)->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = CB_NS_FIRE;
}
static void special_s(World *w, Entity *e) { s_enter_common(w, e, NS_MS_S); }
static void special_air_s(World *w, Entity *e) { s_enter_common(w, e, NS_MS_AIRS); }

// ref: ftNs_SpecialS_ItemPKFireSpawn (accessory4_cb, the script's throw flag 0): the bolt from the right hand
static void fire_spawn(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & 1)) return;
    h->throw_flags &= ~1u;
    Vec3 pos = part_pos(w, e, 42 /* FtPart_R2ndNa */);
    pos.x += DA(w, e, x30_PKFIRE_SPAWN_X) * FACING(e);
    pos.y += DA(w, e, x34_PKFIRE_SPAWN_Y);
    pos.z = 0.0F;
    f32 launch, vel;
    if (e->situation == SM_AIR) {
        launch = DA(w, e, x20_PKFIRE_AERIAL_LAUNCH_TRAJECTORY);
        vel = DA(w, e, x24_PKFIRE_AERIAL_VELOCITY);
    } else {
        launch = DA(w, e, x28_PKFIRE_GROUNDED_LAUNCH_TRAJECTORY);
        vel = DA(w, e, x2C_PKFIRE_GROUNDED_VELOCITY);
    }
    Vec3 v = v3(vel * melee_cosf(launch) * FACING(e), vel * melee_sinf(launch), 0.0F);
    Entity *it = spawn_item(w, e, IT_PKFIRE, pos, FACING(e));
    if (!it) return;
    SELF(it) = v;
    melee_item_set_state(w, it, 0);   // ref: it_802AA054: it_802AA1D8 (Item_80268E5C), then HSD_JObjSetRotationZ
    melee_item(it)->rot.z = launch * FACING(e);
    melee_item(it)->spin = melee_item(it)->rot.z;   // (the same root JObj rotation: spin level 0 draws MeleeItem.spin)
    melee_item_set_lifetime(w, it, IA(w, it, PA_LIFE));
}

static void s_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void airs_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
static void s_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }   // ft_80084F3C
static void airs_phys(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }    // ft_80084EEC
static void s_coll(World *w, Entity *e)
{
    if (!ground_stop(w, e)) melee_fall_enter(w, e);   // ft_800827A0
}
static void airs_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) melee_landingfallspecial_enter(w, e, false, DA(w, e, x38_PKFIRE_LANDING_LAG));
}

// ---- PK Thunder ------------------------------------------------------------------------------------

// ref: ftNs_SpecialHiStart_Enter / ftNs_SpecialAirHiStart_Enter
static void hi_attrs(World *w, Entity *e)
{
    MV_I(e, MV_H_T1) = (s32)DAU(w, e, x40_PK_THUNDER_LOOP1);
    MV_I(e, MV_H_T2) = (s32)DAU(w, e, x44_PK_THUNDER_LOOP2);
    MV_I(e, MV_H_GRAV) = (s32)DAU(w, e, x48_PK_THUNDER_GRAVITY_DELAY);
    MV_F(e, MV_H_FALL) = 0.0F;
    *MVV2(e, MV_H_VEL) = (Vec2){ 0.0F, 0.0F };
    H(e)->cb_take_dmg = MCB_NONE;
    set_rotx(w, e, 0.0F);
    MV_I(e, MV_H_COLL) = 1;
    MV_I(e, MV_H_GRAV) = (s32)DAU(w, e, x48_PK_THUNDER_GRAVITY_DELAY);
    MV_I(e, MV_H_JGFX) = 0;
    MVV3(e, MV_H_POS1)->x = 0.0F;   // (the game clears .x three times)
    MVV3(e, MV_H_POS2)->x = 0.0F;
    MV_F(e, MV_H_ANG) = e->posture.facing > 0 ? 0.0F : (f32)MELEE_PI;
    MV_F(e, MV_H_FDIR) = 1.0F;
}
static void special_hi(World *w, Entity *e)
{
    melee_change_motion(w, e, NS_MS_HISTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    clear_cmd_vars(e);
    hi_attrs(w, e);
    melee_anim_step(w, e);
}
static void special_air_hi(World *w, Entity *e)
{
    melee_change_motion(w, e, NS_MS_AIRHISTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    clear_cmd_vars(e);
    hi_attrs(w, e);
    SELF(e).y = 0.0F;
    melee_anim_step(w, e);
}

// ref: ftNs_SpecialHiStart_Anim / ftNs_SpecialAirHiStart_Anim: the head comes out of his hand and the hold begins
static void histart_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    bool air = e->sm.id == NS_MS_AIRHISTART;
    Vec3 pos = part_pos(w, e, 24 /* FtPart_L2ndNa */);   // (the joint's matrix is still the last frame's)
    melee_change_motion(w, e, air ? NS_MS_AIRHIHOLD : NS_MS_HIHOLD, MF_NONE, 0.0F, 1.0F, 0.0F);
    NessVars *v = FV(e);
    if (!v->thunder) {
        pos.z = 0.0F;
        Entity *b = ball_spawn(w, e, pos);
        v->thunder = ref_of(w, b);
        if (b) H(e)->cb_take_dmg = CB_NS_DAMAGE;
    }
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    start_gfx(w, e, 1262);
}

// ref: ftNs_SpecialHi_ItemPKThunder_CheckNessCollide: he is in the head's place (8.33 wide, 12.33 high around his
// chest), having been away from it first
static bool hi_collide(World *w, Entity *e)
{
    NessVars *v = FV(e);
    Entity *ball = item_ref(w, v->thunder);
    if (!ball) return false;
    Vec2 chest = (Vec2){ e->posture.pos.x, e->posture.pos.y + 5.0F * 1.0F };
    Vec2 pair = ball_pos(ball, 0);
    bool near = sm_absf(chest.x - pair.x) < 8.333333015441895F && sm_absf(chest.y - pair.y) < 12.333333015441895F;
    switch (MV_I(e, MV_H_COLL)) {
    case 0:
        if (near) {
            MV_I(e, MV_H_COLL) = 2;
            Vec2 p1 = ball_pos(ball, 0), p2 = ball_pos(ball, 1);
            *MVV3(e, MV_H_POS1) = v3(p1.x, p1.y, 0.0F);
            *MVV3(e, MV_H_POS2) = v3(p2.x, p2.y, 0.0F);
            return true;
        }
        break;
    case 1:
        if (!near) MV_I(e, MV_H_COLL) = 0;
        break;
    default: break;
    }
    return false;
}

static f32 sign_of(f32 x) { return x >= 0.0F ? 1.0F : -1.0F; }

// ref: ftnessspecialhi.c NessFloatMath_PKThunder2 + ftNs_SpecialAirHi_Enter: launched from the head's place
static void jibaku_air_enter(World *w, Entity *e)
{
    Vec3 p1 = *MVV3(e, MV_H_POS1);
    f32 dx = e->posture.pos.x - p1.x;
    f32 dy = 5.0F * 1.0F + e->posture.pos.y - p1.y;
    e->posture.facing = sign_of(dx) < 0.0F ? -1 : 1;
    MV_F(e, MV_H_FDIR) = sign_of(dy);
    MV_F(e, MV_H_ANG) = melee_atan2f(dy, dx);
    SELF(e).x = DA(w, e, x54_PK_THUNDER_2_MOMENTUM) * melee_cosf(MV_F(e, MV_H_ANG));
    SELF(e).y = DA(w, e, x54_PK_THUNDER_2_MOMENTUM) * melee_sinf(MV_F(e, MV_H_ANG));
    melee_change_motion(w, e, NS_MS_AIRHI, MF_NONE, 0.0F, 1.0F, 0.0F);
    rotx_flight(w, e);
    H(e)->cb_take_dmg = MCB_NONE;
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
}

// ref: ftNs_SpecialHi_Enter: the grounded Jibaku — along the floor, into the air, or the floor's knockdown
static void jibaku_ground_enter(World *w, Entity *e)
{
    if (!melee_on_platform(w, e)) {
        Vec3 d = v3(e->posture.pos.x - MVV3(e, MV_H_POS1)->x, 5.0F * 1.0F + e->posture.pos.y - MVV3(e, MV_H_POS1)->y, 0.0F);
        f32 ang = vec_angle2(e->coll.floor_normal, d);
        if (!(ang < HALF_PI32)) {
            if (!(ang > ((90.0F + DA(w, e, x60_PK_THUNDER_2_KNOCKDOWN_ANGLE)) * 0.017453292F))) {
                e->posture.facing = sign_of(d.x) < 0.0F ? -1 : 1;
                MV_F(e, MV_H_FDIR) = sign_of(d.y);
                MV_F(e, MV_H_ANG) = melee_atan2f(d.y, d.x);
                melee_change_motion(w, e, NS_MS_HI, MF_NONE, 0.0F, 1.0F, 0.0F);
                GRV(e) = DA(w, e, x54_PK_THUNDER_2_MOMENTUM) * FACING(e);   // gr_vel
                rotx_flight(w, e);
                H(e)->cb_take_dmg = MCB_NONE;
                e->fighter.jumps_used = ATTR(w, e, max_jumps);
                return;
            }
            stop_gfx(w, e);
            set_rotx(w, e, 0.0F);
            melee_downbound_enter(w, e);   // ftCo_80097D40
            return;
        }
    }
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    jibaku_air_enter(w, e);
}

// ref: ftNs_SpecialHiHold_Anim / ftNs_SpecialAirHiHold_Anim: the control loop. While the head lives he holds; when it
// is gone (or not his) the loop timers run out and he ends; the head reaching him launches the Jibaku
static void hihold_anim(World *w, Entity *e)
{
    NessVars *v = FV(e);
    bool air = e->sm.id == NS_MS_AIRHIHOLD;
    if (MV_I(e, MV_H_T1) > 0) MV_I(e, MV_H_T1)--;
    Entity *ball = item_ref(w, v->thunder);
    if (!v->thunder && MV_I(e, MV_H_T2) > 0) MV_I(e, MV_H_T2)--;
    if (!v->thunder) {
        if (MV_I(e, MV_H_T1) <= 0 && MV_I(e, MV_H_T2) <= 0) {
            melee_change_motion(w, e, air ? NS_MS_AIRHIEND : NS_MS_HIEND, MF_NONE, 0.0F, 1.0F, 0.0F);
            stop_gfx(w, e);
        }
    } else if (ball && melee_item_owner(w, ball) == e) {   // it_802AB568(pkthunder) == gobj
        if (hi_collide(w, e)) {
            if (air) jibaku_air_enter(w, e);
            else jibaku_ground_enter(w, e);
        }
    } else {
        v->thunder = 0;
        melee_change_motion(w, e, air ? NS_MS_AIRHIEND : NS_MS_HIEND, MF_NONE, 0.0F, 1.0F, 0.0F);
        stop_gfx(w, e);
    }
}

// ref: ftNs_SpecialHiEnd_Anim
static void hiend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
// ref: ftNs_SpecialAirHiEnd_Anim: after the move he is helpless (or falls, with no landing lag)
static void airhiend_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    melee_to_air_all_jumps(w, e);
    f32 lag = DA(w, e, x70_PK_THUNDER_2_LANDING_LAG);
    if (lag == 0.0F) {
        melee_fall_enter(w, e);
        return;
    }
    melee_fallspecial_enter_blend(w, e, 1, 0, true, 1.0F, lag, DA(w, e, x6C_PK_THUNDER_2_FREEFALL_ANIM_BLEND));   // ftCo_800969D8
}

// ref: ftNs_SpecialHi_Anim: the grounded Jibaku
static void hi_anim(World *w, Entity *e)
{
    MV_I(e, MV_H_JGFX) += 1;
    if (MV_I(e, MV_H_JGFX) == 1) start_gfx(w, e, 1263);
    if (!melee_anim_remaining(e)) {
        melee_change_motion(w, e, NS_MS_HIEND, MF_NONE, 0.0F, 1.0F, 0.0F);
        stop_gfx(w, e);
    }
}
// ref: ftNs_SpecialAirHi_Anim: the aerial Jibaku, then the helpless fall at the speed of its drop
static void airhi_anim(World *w, Entity *e)
{
    MV_I(e, MV_H_JGFX) += 1;
    if (MV_I(e, MV_H_JGFX) == 1) start_gfx(w, e, 1263);
    if (melee_anim_remaining(e)) return;
    f32 fall = MV_F(e, MV_H_FALL);
    SELF(e).y = -(fall < 0.0F ? -fall : fall);
    melee_to_air_all_jumps(w, e);
    f32 lag = DA(w, e, x70_PK_THUNDER_2_LANDING_LAG);
    if (lag == 0.0F) {
        melee_fall_enter(w, e);
        return;
    }
    melee_fallspecial_enter_blend(w, e, 1, 0, true, 1.0F, lag, DA(w, e, x6C_PK_THUNDER_2_FREEFALL_ANIM_BLEND));
}
// ref: ftNs_SpecialAirHiRebound_Anim
static void rebound_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_to_air_all_jumps(w, e);
    f32 lag = DA(w, e, x70_PK_THUNDER_2_LANDING_LAG);
    if (lag == 0.0F) {
        melee_fall_enter(w, e);
        return;
    }
    melee_fallspecial_enter_blend(w, e, 1, 0, true, 1.0F, lag, DA(w, e, x6C_PK_THUNDER_2_FREEFALL_ANIM_BLEND));
}

// ref: ftNs_SpecialHiStart_Phys (gravity delay, then friction), ftNs_SpecialHiHold_Phys / _End_Phys
static void histart_phys(World *w, Entity *e)
{
    if (MV_I(e, MV_H_GRAV) != 0) MV_I(e, MV_H_GRAV)--;
    melee_phys_ground_friction(w, e);
}
static void hihold_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }
// ref: ftNs_SpecialAirHiStart_Phys / _Hold_ / _End_: the gravity delay, then x50, with the air friction
static void airhi_phys_fall(World *w, Entity *e)
{
    if (MV_I(e, MV_H_GRAV) != 0) MV_I(e, MV_H_GRAV)--;
    else melee_fall_step(e, DA(w, e, x50_PK_THUNDER_FALL_ACCEL), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}

#define VEL_EPSILON 0.0001F
// ref: ftNs_SpecialHi_Phys: the grounded Jibaku slows along the floor
static void hi_phys(World *w, Entity *e)
{
    f32 ground_vel = GRV(e), vel_y = SELF(e).y;
    GRV(e) = -(DA(w, e, x5C_PK_THUNDER_2_DECELERATION_RATE) * FACING(e) - ground_vel);
    if (e->posture.facing == 1) {
        if (GRV(e) <= VEL_EPSILON) GRV(e) = ground_vel;
    } else if (GRV(e) >= -VEL_EPSILON) {
        GRV(e) = ground_vel;
    }
    if (MV_F(e, MV_H_FDIR) == 1.0F) {
        if (SELF(e).y <= VEL_EPSILON) SELF(e).y = vel_y;
    } else if (SELF(e).y >= -VEL_EPSILON) {
        SELF(e).y = vel_y;
    }
    *MVV2(e, MV_H_VEL) = (Vec2){ SELF(e).x, SELF(e).y };
    melee_self_from_ground(w, e);
    rotx_flight(w, e);
}

// ref: ftNs_SpecialAirHi_Phys: the aerial Jibaku keeps its direction and slows; once the script says so (cmd var 0) it
// drops by fallAccel a frame
static void airhi_phys(World *w, Entity *e)
{
    f32 len = melee_sqrtf(SELF(e).x * SELF(e).x + SELF(e).y * SELF(e).y);   // lbVector_Len_xy
    if (len < 0.0F) len = -len;
    f32 slowed = len - DA(w, e, x5C_PK_THUNDER_2_DECELERATION_RATE);
    f32 speed = slowed;
    if (slowed <= VEL_EPSILON) speed = len;
    SELF(e).x = speed * melee_cosf(MV_F(e, MV_H_ANG));
    SELF(e).y = speed * melee_sinf(MV_F(e, MV_H_ANG));
    rotx_flight(w, e);
    *MVV2(e, MV_H_VEL) = (Vec2){ SELF(e).x, SELF(e).y };
    if (CMD_VAR(e, 0) == 1) {
        MV_F(e, MV_H_FALL) = MV_F(e, MV_H_FALL) - DA(w, e, x50_PK_THUNDER_FALL_ACCEL);
        if (MV_F(e, MV_H_FALL) < -DA(w, e, x54_PK_THUNDER_2_MOMENTUM)) MV_F(e, MV_H_FALL) = -DA(w, e, x54_PK_THUNDER_2_MOMENTUM);
        e->posture.pos.y += MV_F(e, MV_H_FALL);
    }
}
// ref: ftNs_SpecialAirHiRebound_Phys: a plain fall
static void rebound_phys(World *w, Entity *e)
{
    melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}

// ref: ftNs_SpecialHiStart_Coll / _Hold_ / _End_: off the floor into the air state, all his jumps used
static void hi_ground_coll(World *w, Entity *e, s32 air_ms)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) {
        melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
        melee_change_motion(w, e, air_ms, MF_SP_COLL, X(e)->anim_frame, 1.0F, 0.0F);
    }
}
static void histart_coll(World *w, Entity *e) { hi_ground_coll(w, e, NS_MS_AIRHISTART); }
static void hihold_coll(World *w, Entity *e) { hi_ground_coll(w, e, NS_MS_AIRHIHOLD); }
static void hiend_coll(World *w, Entity *e) { hi_ground_coll(w, e, NS_MS_AIRHIEND); }
static void airhistart_coll(World *w, Entity *e) { n_air_coll(w, e, NS_MS_HISTART); }
static void airhihold_coll(World *w, Entity *e) { n_air_coll(w, e, NS_MS_HIHOLD); }
static void airhiend_coll(World *w, Entity *e) { n_air_coll(w, e, NS_MS_HIEND); }

// ref: ftNs_SpecialHi_Coll: the grounded Jibaku
static void hi_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) {
        u32 env = X(e)->env_flags;
        melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
        if (env & (MELEE_COLLIDE_LWALL_MASK | MELEE_COLLIDE_RWALL_MASK)) {
            MV_I(e, MV_H_T1) = (s32)DAU(w, e, x40_PK_THUNDER_LOOP1);
            MV_I(e, MV_H_T2) = (s32)DAU(w, e, x44_PK_THUNDER_LOOP2);
            MV_I(e, MV_H_GRAV) = (s32)DAU(w, e, x48_PK_THUNDER_GRAVITY_DELAY);
            MV_F(e, MV_H_FALL) = 0.0F;
            *MVV2(e, MV_H_VEL) = (Vec2){ 0.0F, 0.0F };
            H(e)->cb_take_dmg = MCB_NONE;
            set_rotx(w, e, 0.0F);
            melee_change_motion(w, e, NS_MS_AIRHIEND, MF_SP_COLL, X(e)->anim_frame, 1.0F, 0.0F);
            return;
        }
        melee_change_motion(w, e, NS_MS_AIRHI, MF_JIBAKU_COLL, X(e)->anim_frame, 1.0F, 0.0F);
        return;
    }
    u32 env = X(e)->env_flags;
    if ((e->coll.mask_curr & SM_COLL_CEIL) || (env & (MELEE_COLLIDE_LWALL_MASK | MELEE_COLLIDE_RWALL_MASK))) {
        GRV(e) = 0.0F;
        stop_gfx(w, e);
        set_rotx(w, e, 0.0F);
        melee_downbound_enter(w, e);   // ftCo_80097D40
        return;
    }
    if (e->coll.floor_normal.y > 0.0F) {
        f64 angle = e->posture.facing == 1 ? -MELEE_PI_2 : MELEE_PI_2;
        MV_F(e, MV_H_ANG) = (f32)(angle + (f64)melee_atan2f(e->coll.floor_normal.y, e->coll.floor_normal.x));
        return;
    }
    f64 angle = e->posture.facing == 1 ? MELEE_PI_2 : -MELEE_PI_2;
    MV_F(e, MV_H_ANG) = (f32)(angle + (f64)melee_atan2f(e->coll.floor_normal.y, e->coll.floor_normal.x));
}

// ref: ftNs_SpecialAirHi_CollisionModVel: against a wall that is not hit head on, the flight turns to follow it
static void airhi_hug_wall(World *w, Entity *e)
{
    (void)w;
    f32 av = MV_F(e, MV_H_ANG);
    while (av < 0.0F) av = (f32)((f64)av + TAU64);
    while ((f64)av > TAU64) av = (f32)((f64)av - TAU64);
    MV_F(e, MV_H_ANG) = av;
    f32 phi_f1 = 0.0F;
    u32 env = X(e)->env_flags;
    if (env & MELEE_COLLIDE_LWALL_MASK) {
        phi_f1 = melee_atan2f(e->coll.lwall_normal.y, e->coll.lwall_normal.x);
        while (phi_f1 < 0.0F) phi_f1 = (f32)((f64)phi_f1 + TAU64);
        while ((f64)phi_f1 > TAU64) phi_f1 = (f32)((f64)phi_f1 - TAU64);
        f32 phi_f3 = (f32)(MELEE_PI + (f64)av);
        while (phi_f3 < 0.0F) phi_f3 = (f32)((f64)phi_f3 + TAU64);
        while ((f64)phi_f3 > TAU64) phi_f3 = (f32)((f64)phi_f3 - TAU64);
        if ((phi_f3 - phi_f1) < 0.0F) phi_f1 = (f32)((f64)phi_f1 + MELEE_PI_2);
        else phi_f1 = (f32)((f64)phi_f1 - MELEE_PI_2);
    }
    if (env & MELEE_COLLIDE_RWALL_MASK) {
        phi_f1 = melee_atan2f(e->coll.rwall_normal.y, e->coll.rwall_normal.x);
        f32 phi_f3 = (f32)(MELEE_PI + (f64)phi_f1);
        while (phi_f3 < 0.0F) phi_f3 = (f32)((f64)phi_f3 + TAU64);
        while ((f64)phi_f3 > TAU64) phi_f3 = (f32)((f64)phi_f3 - TAU64);
        if ((MV_F(e, MV_H_ANG) - phi_f3) < 0.0F) phi_f1 = (f32)((f64)phi_f1 + MELEE_PI_2);
        else phi_f1 = (f32)((f64)phi_f1 - MELEE_PI_2);
    }
    // lbVector_RotateAboutUnitAxis(&self_vel, (0, 0, 1), phi_f1 - aerialVel): a turn about z
    f32 ang = phi_f1 - MV_F(e, MV_H_ANG);
    f32 s = lbv_sin(ang), c = lbv_cos(ang);
    f32 x = SELF(e).x, y = SELF(e).y;
    SELF(e).x = x * c - y * s;
    SELF(e).y = x * s + y * c;
    MV_F(e, MV_H_ANG) = melee_atan2f(SELF(e).y, SELF(e).x);
}

// ref: ftnessspecialhi.c rebound(): off a surface at half the speed, facing the way it goes
static void airhi_rebound(World *w, Entity *e, Vec2 n)
{
    Vec3 *v = &SELF(e);
    f32 d = (n.x * v->x + n.y * v->y) * -2.0F;   // lbVector_Mirror
    v->x += n.x * d;
    v->y += n.y * d;
    v->x *= 0.5F;
    v->y *= 0.5F;
    f32 max = ATTR(w, e, air_drift_max);
    if (v->x < -max) v->x = -max;
    else if (v->x > max) v->x = max;
    e->posture.facing = v->x >= 0.0F ? 1 : -1;
    stop_gfx(w, e);
    melee_change_motion(w, e, NS_MS_AIRHIREBOUND, MF_KEEP_GFX, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    // (the effect 1030 at his position: presentation)
}

// ref: ftNs_SpecialAirHi_Coll: the aerial Jibaku against the stage
static void airhi_coll(World *w, Entity *e)
{
    SELF(e) = v3(MVV2(e, MV_H_VEL)->x, MVV2(e, MV_H_VEL)->y, SELF(e).z);
    s32 ledge_dir = e->posture.facing == 1 ? 1 : -1;
    (void)ledge_dir;
    u32 flags = X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE;
    f32 wallhug = (90.0F + DA(w, e, x64_PK_THUNDER_2_WALLHUG_ANGLE)) * 0.017453292F;
    if (melee_env_air(w, e, flags, true)) {   // ft_CheckGroundAndLedge(gobj, facing)
        if (vec_angle2(e->coll.floor_normal, SELF(e)) > wallhug) {
            SELF(e) = v3(0.0F, 0.0F, 0.0F);
            stop_gfx(w, e);
            set_rotx(w, e, 0.0F);
            melee_downbound_enter(w, e);
            return;
        }
        melee_air_to_ground(w, e, NS_MS_HI, MF_JIBAKU_COLL);
        return;
    }
    if (melee_cliff_catch(w, e)) {
        melee_cliff_catch_enter(w, e);   // ftCliffCommon_80081298 / _80081370
        return;
    }
    u32 env = X(e)->env_flags;
    u32 mask = e->coll.mask_curr;
    if (mask & SM_COLL_CEIL) {
        if (vec_angle2(e->coll.ceil_normal, SELF(e)) > wallhug) airhi_rebound(w, e, e->coll.ceil_normal);
    } else {
        if (env & MELEE_COLLIDE_LWALL_MASK) {
            if (vec_angle2(e->coll.lwall_normal, SELF(e)) > wallhug) airhi_rebound(w, e, e->coll.lwall_normal);
            else airhi_hug_wall(w, e);
            return;
        }
        if (env & MELEE_COLLIDE_RWALL_MASK) {
            if (vec_angle2(e->coll.rwall_normal, SELF(e)) > wallhug) airhi_rebound(w, e, e->coll.rwall_normal);
            else airhi_hug_wall(w, e);
        }
    }
}

// ref: ftNs_SpecialAirHiRebound_Coll
static void rebound_coll(World *w, Entity *e)
{
    u32 flags = X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_BOTH;   // ft_CheckGroundAndLedge(gobj, 0)
    if (melee_env_air(w, e, flags, true)) {
        SELF(e) = v3(0.0F, 0.0F, 0.0F);
        stop_gfx(w, e);
        set_rotx(w, e, 0.0F);
        melee_downbound_enter(w, e);
        return;
    }
    if (melee_cliff_catch(w, e)) melee_cliff_catch_enter(w, e);
}


// ---- forward smash: the baseball bat (ref: ftnessattacks4.c, itnessbat.c) ----------------------------

enum { NS_SM_ATTACKS4 = 62, CB_NS_REFLECT = MCB_SPECIAL + 2 };   // (ftCo_SM_AttackS4)

// ref: ftNs_AttackS4_Enter (the decideFighter hook of the common gate): the bat comes into his hand — an item the
// sim only counts (its serial); it is drawn from his state (melee_ness_bat_view)
static void attack_s4(World *w, Entity *e)
{
    X(e)->allow_interrupt = 0;
    CMD_VAR(e, 0) = 0;
    melee_change_motion(w, e, NS_MS_ATTACKS4, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    Entity *bat = spawn_item(w, e, IT_NESS_BAT, e->posture.pos, FACING(e));   // it_802AD478
    if (bat) {
        CMD_VAR(bat, 0) = CMD_VAR(bat, 1) = CMD_VAR(bat, 2) = 0;   // Item_ClearCmdVars
        melee_item_set_lifetime(w, bat, 1200.0F);
        melee_item_attach(w, bat, e, 42 /* FtPart 0x2A: the joint his items hang from */);   // Item_8026AB54
        FV(e)->bat = ref_of(w, bat);
        H(e)->cb_take_dmg = CB_NS_DAMAGE;
    }
}

// ref: ftNs_AttackS4_Anim: the bat reflects while the script's flag is up (xB8_BASEBALL_BAT)
static void attacks4_anim(World *w, Entity *e)
{
    if (!e->hit.reflect.mode) {
        if (CMD_VAR(e, 0) != 0) {
            MeleeReflectDesc d = melee_reflect_desc(melee_special_attr(w, e) + ftNessAttributes_xB8_BASEBALL_BAT_OFF);
            melee_reflect_create(w, e, &d, CB_NS_REFLECT);
        }
    } else if (CMD_VAR(e, 0) == 0) {
        e->hit.reflect.mode = 0;   // reflecting = false
    }
    if (!melee_anim_remaining(e)) {
        bat_remove(w, e);   // it_802AD6B8
        melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    }
}
// ref: ftNs_AttackS4_IASA
static void attacks4_iasa(World *w, Entity *e)
{
    if (X(e)->allow_interrupt) {
        bat_remove(w, e);
        melee_wait_interrupt(w, e);   // ftCo_Wait_IASA
    }
}
// ref: ftNs_AttackS4_Phys: ft_80084FA8 (root motion or traction), then ftColl_8007AEF8 (the reflector's centre again)
static void attacks4_phys(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
    H(e)->reflect_done = 0;
}
// ref: ftNs_AttackS4_Coll (ft_80084104)
static void attacks4_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

// ref: the callbacks of ftNs_Init_OnDamage's family and the script-driven spawns (MeleeSpecials.callback)
static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case CB_NS_DAMAGE: on_damage(w, e); break;
    case CB_NS_FIRE: fire_spawn(w, e); break;
    case CB_NS_REFLECT: break;   // ftNs_AttackS4_OnReflect: its sound
    default: break;
    }
}

// ref: ftNs_Init_OnDeath (every spawn): the articles are forgotten
static void on_death(World *w, Entity *e)
{
    (void)w;
    NessVars *v = FV(e);
    v->flash = v->thunder = v->bat = v->gfx = 0;
}

#define STM(id, sm, move, name, anim_, iasa_, phys_, coll_) [(id) - MS_COUNT] = { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, move }

#define ST(id, sm, name, anim_, phys_, coll_) [(id) - MS_COUNT] = { { name, id, -1, anim_, NULL, phys_, coll_ }, sm, MOVE_LW }
static const MeleeStateDef kStates[NS_MS_SELFCOUNT] = {
    ST(NS_MS_LWSTART, NS_SM_LWSTART, "SpecialLwStart", start_anim, ground_phys, start_coll),
    ST(NS_MS_LWHOLD, NS_SM_LWHOLD, "SpecialLwHold", hold_anim, ground_absorb_phys, hold_coll),
    ST(NS_MS_LWHIT, NS_SM_LWHIT, "SpecialLwHit", hit_anim, ground_absorb_phys, hit_coll),
    ST(NS_MS_LWEND, NS_SM_LWEND, "SpecialLwEnd", end_anim, ground_phys, end_coll),
    ST(NS_MS_LWTURN, NS_SM_LWHOLD, "SpecialLwTurn", turn_anim, ground_absorb_phys, turn_coll),
    ST(NS_MS_AIRLWSTART, NS_SM_AIRLWSTART, "SpecialAirLwStart", start_anim, air_fall, air_start_coll),
    ST(NS_MS_AIRLWHOLD, NS_SM_AIRLWHOLD, "SpecialAirLwHold", hold_anim, air_absorb_phys, air_hold_coll),
    ST(NS_MS_AIRLWHIT, NS_SM_AIRLWHIT, "SpecialAirLwHit", hit_anim, air_absorb_phys, air_hit_coll),
    ST(NS_MS_AIRLWEND, NS_SM_AIRLWEND, "SpecialAirLwEnd", end_anim, air_fall, air_end_coll),
    ST(NS_MS_AIRLWTURN, NS_SM_AIRLWHOLD, "SpecialAirLwTurn", turn_anim, air_absorb_phys, air_turn_coll),
    STM(NS_MS_ATTACKS4, NS_SM_ATTACKS4, MOVE_ATTACKS4, "AttackS4", attacks4_anim, attacks4_iasa, attacks4_phys, attacks4_coll),
    // PK Flash (ref: ftNs_Init_MotionStateTable)
    STM(NS_MS_NSTART, NS_SM_NSTART, MOVE_N, "SpecialNStart", nstart_anim, NULL, n_phys_ground_start, nstart_coll),
    STM(NS_MS_NHOLD, NS_SM_NHOLD0, MOVE_N, "SpecialNHold", nhold_anim, nhold_iasa, n_phys_ground, nhold_coll),
    STM(NS_MS_NRELEASE, NS_SM_NHOLD1, MOVE_N, "SpecialNRelease", nhold_anim, nhold_iasa, n_phys_ground, nhold_coll),
    STM(NS_MS_NEND, NS_SM_NEND, MOVE_N, "SpecialNEnd", nend_anim, NULL, n_phys_ground, nend_coll),
    STM(NS_MS_AIRNSTART, NS_SM_AIRNSTART, MOVE_N, "SpecialAirNStart", nstart_anim, NULL, n_phys_air, airnstart_coll),
    STM(NS_MS_AIRNHOLD, NS_SM_AIRNHOLD0, MOVE_N, "SpecialAirNHold", nhold_anim, nhold_iasa, n_phys_air, airnhold_coll),
    STM(NS_MS_AIRNRELEASE, NS_SM_AIRNHOLD1, MOVE_N, "SpecialAirNRelease", nhold_anim, nhold_iasa, n_phys_air, airnhold_coll),
    STM(NS_MS_AIRNEND, NS_SM_AIRNEND, MOVE_N, "SpecialAirNEnd", airnend_anim, NULL, n_phys_air, airnend_coll),
    // PK Fire
    STM(NS_MS_S, NS_SM_S, MOVE_S, "SpecialS", s_anim, NULL, s_phys, s_coll),
    STM(NS_MS_AIRS, NS_SM_AIRS, MOVE_S, "SpecialAirS", airs_anim, NULL, airs_phys, airs_coll),
    // PK Thunder
    STM(NS_MS_HISTART, NS_SM_HISTART, MOVE_HI, "SpecialHiStart", histart_anim, NULL, histart_phys, histart_coll),
    STM(NS_MS_HIHOLD, NS_SM_HIHOLD, MOVE_HI, "SpecialHiHold", hihold_anim, NULL, hihold_phys, hihold_coll),
    STM(NS_MS_HIEND, NS_SM_HIEND, MOVE_HI, "SpecialHiEnd", hiend_anim, NULL, hihold_phys, hiend_coll),
    STM(NS_MS_HI, NS_SM_HI, MOVE_HI, "SpecialHi", hi_anim, NULL, hi_phys, hi_coll),
    STM(NS_MS_AIRHISTART, NS_SM_AIRHISTART, MOVE_HI, "SpecialAirHiStart", histart_anim, NULL, airhi_phys_fall, airhistart_coll),
    STM(NS_MS_AIRHIHOLD, NS_SM_AIRHIHOLD, MOVE_HI, "SpecialAirHiHold", hihold_anim, NULL, airhi_phys_fall, airhihold_coll),
    STM(NS_MS_AIRHIEND, NS_SM_AIRHIEND, MOVE_HI, "SpecialAirHiEnd", airhiend_anim, NULL, airhi_phys_fall, airhiend_coll),
    STM(NS_MS_AIRHI, NS_SM_AIRHI, MOVE_HI, "SpecialAirHi", airhi_anim, NULL, airhi_phys, airhi_coll),
    STM(NS_MS_AIRHIREBOUND, NS_SM_AIRHIREBOUND, MOVE_HI, "SpecialAirHiRebound", rebound_anim, NULL, rebound_phys, rebound_coll),
};

const MeleeSpecials kMeleeSpecialsNess = {
    .special_n = special_n,
    .special_air_n = special_air_n,
    .special_s = special_s,
    .special_air_s = special_air_s,
    .special_hi = special_hi,
    .special_air_hi = special_air_hi,
    .special_lw = special_lw,
    .special_air_lw = special_air_lw,
    .callback = callback,
    .attack_s4 = attack_s4,
    .on_spawn = on_death,
    .on_death = on_death,
    .items = kNessItems,
    .nitems = SM_ARRAY_COUNT(kNessItems),
    .states = kStates,
    .nstates = NS_MS_SELFCOUNT,
    .jump_aerial = melee_jump_aerial_ness,              // ftNs_JumpAerial_Enter
    .state_override = melee_jumpaerial_override_ness,   // ftNs_JumpAerial_Phys_Cb
    .on_absorb = on_absorb,                             // ftData_OnAbsorb: ftNs_Init_OnAbsorb
};

// --- Kirby's Ness copy (ref: ftKirby/ftkirbyspecialness.c) ---------------------------------------------------------------
// ftKb_MS_NsSpecialNStart.. 435..442 (ftKb_SM_NsSpecialNStart.. 370.., FtMoveId_KbSpecialNNs 29), PK Flash's states in Ness's order
#define KB_NS_ST(ms, name, anim_, iasa_, phys_, coll_) \
    { { name, (ms) + KB_NS_DELTA, -1, anim_, iasa_, phys_, coll_ }, (ms) - NS_MS_NSTART + 370, 29 }
const MeleeStateDef kMeleeKbNessStates[8] = {
    KB_NS_ST(NS_MS_NSTART, "NsSpecialNStart", nstart_anim, NULL, n_phys_ground_start, nstart_coll),
    KB_NS_ST(NS_MS_NHOLD, "NsSpecialNHold0", nhold_anim, nhold_iasa, n_phys_ground, nhold_coll),
    KB_NS_ST(NS_MS_NRELEASE, "NsSpecialNHold1", nhold_anim, nhold_iasa, n_phys_ground, nhold_coll),
    KB_NS_ST(NS_MS_NEND, "NsSpecialNEnd", nend_anim, NULL, n_phys_ground, nend_coll),
    KB_NS_ST(NS_MS_AIRNSTART, "NsSpecialAirNStart", nstart_anim, NULL, n_phys_air, airnstart_coll),
    KB_NS_ST(NS_MS_AIRNHOLD, "NsSpecialAirNHold0", nhold_anim, nhold_iasa, n_phys_air, airnhold_coll),
    KB_NS_ST(NS_MS_AIRNRELEASE, "NsSpecialAirNHold1", nhold_anim, nhold_iasa, n_phys_air, airnhold_coll),
    KB_NS_ST(NS_MS_AIRNEND, "NsSpecialAirNEnd", airnend_anim, NULL, n_phys_air, airnend_coll),
};
#undef KB_NS_ST
void melee_kb_ns_enter(World *w, Entity *e) { special_n(w, e); }
void melee_kb_ns_enter_air(World *w, Entity *e) { special_air_n(w, e); }
// ref: ftKb_SpecialNNs_800FECE8 (the hat lost, ftKb_SpecialN_800F19AC, or a hit, 800F1A8C): the flash is nobody's (it_802AAA50)
void melee_kb_ns_reset(World *w, Entity *e)
{
    s32 *slot = flash_slot(w, e);
    Entity *fl = item_ref(w, *slot);
    if (fl) {
        item_disown(fl);
        FL(fl)->owner = 0;
    }
    *slot = 0;
}
void melee_kb_ns_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_NS_DAMAGE) melee_kb_ns_reset(w, e);   // take_dmg_cb: ftKb_Init_800EE7B8
}
