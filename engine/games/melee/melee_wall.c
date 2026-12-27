// melee_wall.c — the walls and the ceiling in the air: the wall jump (ref: melee src/melee/ft/ftwalljump.c), the wall tech
// and the wall-jump tech (ftCo_PassiveWall.c: PassiveWall, PassiveWallJump) and the ceiling tech (ftCo_PassiveCeil.c).
//
// The wall jump: a fighter that has one (Fighter.can_walljump, set by its kind's OnLoad) and comes into a wall fast enough
// (its last frame's move against the wall's over wall_jump_min_approach_speed) starts a window; a stick flick away from that
// wall within ftCommonData.x768 frames of it jumps off (PassiveWallJump with no freeze). Each wall jump in one airtime is
// weaker (passive_wall_vel_y_base to the power of the jumps before it).
// The techs: a launched fighter (DamageFly, DamageFlyRoll) whose side point runs into a wall, or whose top point runs into a
// ceiling, with the shield pressed in the tech window (ftCo_800986B0, the floor tech's) sticks to it for ftCommonData.x760
// frames, intangible, then springs off (PassiveWall), or jumps off (PassiveWallJump) when jump or up is held at the start
// or during the freeze; the ceiling tech (PassiveCeil) drops off at once.
// The wall and ceiling bounces of an untechable launch (ftCo_FlyReflect.c: FlyReflectWall / FlyReflectCeil) are with the
// damage states (melee_damage.c). Not simulated: the wall tech of an airborne DownDamage (ftCo_DownDamage_Coll's air branch,
// divergence melee.damage.flyreflect); the rumble.
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_hit.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])

enum { MS_PASSIVEWALL = 202, MS_PASSIVEWALLJUMP = 203, MS_PASSIVECEIL = 204 };
enum { WJ_NONE = 254 };   // ftwalljump.c max_input_frames

// mv.co.passivewall (ref: ftCommon/types.h): the freeze's frames left, x4, x8 (jump asked for during the freeze), the
// exponent of the wall jump's vertical speed
enum { MV_TIMER = 0x0, MV_X4 = 0x4, MV_X8 = 0x8, MV_EXP = 0xC };
#define MV_U8(e, off) ((e)->sm.vars[(off)])

// Fighter.can_walljump: the kinds whose OnLoad sets it (ref: ftmario.c, ftfox.c, ftcaptain.c, ftseak.c, ftsamus.c,
// ftclink.c, ftfalco.c, ftpichu.c: fp->can_walljump = true; fighter.c clears it for the rest)
static bool can_walljump(const World *w, const Entity *e)
{
    switch (melee_char(w, e)->base.kind) {
    case MELEE_FT_MARIO: case MELEE_FT_FOX: case MELEE_FT_CAPTAIN: case MELEE_FT_SEAK: case MELEE_FT_SAMUS:
    case MELEE_FT_CLINK: case MELEE_FT_FALCO: case MELEE_FT_PICHU:
        return true;
    default:
        return false;
    }
}

static bool wall_hug(const Entity *e)
{
    return (melee_cext(e)->env_flags & (MELEE_COLLIDE_RWALL_HUG | MELEE_COLLIDE_LWALL_HUG)) != 0;
}

// ref: ftCo_PassiveWall.c:ftCo_800C1E0C — jump pressed within the tech window, or the stick up past the tap jump threshold
static bool jump_asked(World *w, Entity *e)
{
    return (f32)IN(e)->since[2] < CD(w, x250) || LSY(e) >= CD(w, tap_jump_threshold);
}

// ref: ftCo_PassiveWall.c:ftCo_800C1E64 — stick to the wall: face away from it (wall_side is the wall's side, -1 left of
// the fighter), the effect where the ECB's side point meets it, the fighter put there by its TransN offset, a collision
// pass from there, the voice and the sound, the flash and the intangibility
static void wall_enter(World *w, Entity *e, s32 msid, s32 timer, s32 exponent, s32 wall_side)
{
    MeleeExt *x = X(e);
    CMD_VAR(e, 0) = 1;
    e->posture.facing = -wall_side;
    melee_stop_velocities(e);   // ftCommon_8007E2FC
    const Diamond *d = &e->coll.diamond;
    Vec3 off = v3((x->env_flags & MELEE_COLLIDE_RWALL_HUG) ? d->left : d->right, d->side_y, 0.0F);
    if (melee_char(w, e)->base.kind == MELEE_FT_KIRBY)   // ftKb_SpecialN_800F1F1C: Kirby's own puff
        melee_gfx_joint(w, e, 0x49E, MEK_POS_OFFSET, melee_part_joint(w, e, FTPART_TOPN), off, 0.0F, 0.0F, 0);
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, timer != 0 ? 0.0F : 1.0F, 0.0F);
    IN(e)->timer_lx = IN(e)->timer_ly = 0xFE;
    MV_I(e, MV_TIMER) = timer;
    MV_I(e, MV_X4) = 0;
    MV_U8(e, MV_X8) = 0;
    MV_I(e, MV_EXP) = exponent;
    f32 wall_x = e->posture.pos.x + off.x;
    melee_gfx_joint(w, e, 0x41D, MEK_WORLD, -1, v3(wall_x, e->posture.pos.y + off.y, e->posture.pos.z), 0.0F, 0.0F, 0);
    e->posture.pos.x = x->transn_pos.z * FACING(e) + wall_x;
    melee_env_air_ecb(w, e, x->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true, MELEE_ECB_NARROW | 2);   // ft_80081F2C
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x24), 127, 64, MSFX_TR_VOICE);              // FtSFX.x24
    if (timer == 0) melee_sfx_play(w, e, 3, 127, 64);
    melee_gfx_colanim(w, e, 120, 0);                                   // ftCo_800BFFD0(fp, 120, 0)
    melee_body_timed_intangible(e, CD(w, x764));                       // ftColl_8007B760
}

// ref: ftwalljump.c:ftWallJump_8008169C — the wall jump's window and its jump; true if it jumped
bool melee_walljump(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (!can_walljump(w, e)) return false;
    if (!wall_hug(e)) {
        x->wj_timer = WJ_NONE;
        return false;
    }
    bool right_wall = (x->env_flags & MELEE_COLLIDE_RWALL_HUG) != 0;   // a wall facing right: left of the fighter
    s32 side = right_wall ? -1 : 1;
    if (x->wj_timer < WJ_NONE && side == x->wj_side) {
        x->wj_timer++;
    } else {
        // the approach against the wall's own move (a moving platform's wall: mpGetSpeed at the ECB's side point)
        const Diamond *d = &e->coll.diamond;
        Vec2 p = (Vec2){ e->posture.pos.x + (right_wall ? d->left : d->right), e->posture.pos.y + d->side_y };
        s32 line = right_wall ? e->coll.rwall_line : e->coll.lwall_line;
        Vec2 sp = { 0.0F, 0.0F };
        if (line < 0 || !env_floor_carry(w, line, p, &sp)) sp.x = 0.0F;
        if (sm_absf(x->pos_delta.x - sp.x) > ATTR(w, e, wall_jump_min_approach_speed)) {
            x->wj_side = (s8)side;
            x->wj_timer = 0;
        }
    }
    if ((f32)x->wj_timer < CD(w, x768) &&
        ((x->wj_side == -1 && LSX(e) >= CD(w, x76C)) || (x->wj_side == 1 && LSX(e) <= -CD(w, x76C))) &&
        (f32)IN(e)->timer_lx < CD(w, x770)) {
        wall_enter(w, e, MS_PASSIVEWALLJUMP, CD(w, x774), x->walljump_used, x->wj_side);
        x->wj_timer = WJ_NONE;
        if (x->walljump_used < 255) x->walljump_used++;
        return true;
    }
    return false;
}

// ref: ftCo_PassiveWall.c:ftCo_800C1D38 — a wall tech (or the wall-jump tech) off a wall the fighter's side point ran into
bool melee_passive_wall(World *w, Entity *e)
{
    if (!wall_hug(e) || !melee_tech_input(w, e)) return false;
    s32 msid = jump_asked(w, e) ? MS_PASSIVEWALLJUMP : MS_PASSIVEWALL;
    wall_enter(w, e, msid, CD(w, x760), 0, (X(e)->env_flags & MELEE_COLLIDE_RWALL_HUG) ? -1 : 1);
    return true;
}

// ref: ftCo_PassiveCeil.c:ftCo_800C23A0 / ftCo_800C23FC — a ceiling tech: the effect at the ECB's top, the fighter put
// there by its TransN offset, a collision pass, the voice, the sound and the flash
bool melee_passive_ceil(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (!(x->env_flags & MELEE_COLLIDE_CEIL_HUG) || !melee_tech_input(w, e)) return false;
    melee_stop_velocities(e);   // ftCommon_8007E2FC
    x->h.throw_flags = 0;
    Vec3 off = v3(0.0F, e->coll.diamond.top, 0.0F);
    if (melee_char(w, e)->base.kind == MELEE_FT_KIRBY)
        melee_gfx_joint(w, e, 0x49E, MEK_POS_OFFSET, melee_part_joint(w, e, FTPART_TOPN), off, 0.0F, 0.0F, 0);
    melee_change_motion(w, e, MS_PASSIVECEIL, MF_NONE, 0.0F, 1.0F, 0.0F);
    f32 top_y = e->posture.pos.y + off.y;
    melee_gfx_joint(w, e, 0x41D, MEK_WORLD, -1, v3(e->posture.pos.x, top_y, e->posture.pos.z), 0.0F, 0.0F, 0);
    e->posture.pos.y = top_y + x->transn_pos.y;
    melee_env_air(w, e, x->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true);   // ftCo_80090574: ft_80081DD4
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x24), 127, 64, MSFX_TR_VOICE);
    melee_sfx_play(w, e, 3, 127, 64);
    melee_gfx_colanim(w, e, 120, 0);
    return true;
}

// --- PassiveWall, PassiveWallJump -------------------------------------------------------------------------------------

// ref: ftCo_PassiveWall.c:inlineA0 — a jump asked for during the freeze turns the tech into the wall-jump tech
static void to_walljump(World *w, Entity *e)
{
    melee_change_motion(w, e, MS_PASSIVEWALLJUMP, MF_NONE, X(e)->anim_frame, 1.0F, 0.0F);
    IN(e)->timer_ly = 0xFE;
    MV_I(e, MV_TIMER) = 0;
}

// ref: ftCo_PassiveWall_Anim — the freeze's end springs off the wall (or jumps off it); the animation's end falls
static void wall_anim(World *w, Entity *e)
{
    if (MV_I(e, MV_TIMER) != 0 && --MV_I(e, MV_TIMER) == 0) {
        melee_sfx_play(w, e, 8, 127, 64);
        if (MV_U8(e, MV_X8)) to_walljump(w, e);
        else melee_set_anim_rate(e, 1.0F);
        if (e->sm.id == MS_PASSIVEWALL) {
            SELF(e).x = FACING(e) * ATTR(w, e, passivewall_vel_x);
        } else {
            SELF(e).x = FACING(e) * ATTR(w, e, wall_jump_horizontal_velocity);
            SELF(e).y = ATTR(w, e, wall_jump_vertical_velocity);
            if (X(e)->walljump_used != 0) {
                // powf(passive_wall_vel_y_base, exponent) with a whole exponent (no libm in the sim; divergence
                // melee.walljump.pow)
                f32 base = CD(w, passive_wall_vel_y_base), m = 1.0F;
                for (s32 i = 0; i < MV_I(e, MV_EXP); i++) m *= base;
                SELF(e).y *= m;
            }
        }
    }
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftCo_PassiveWall_IASA — after the freeze, the air actions (cmd_vars[0] gates only Peach's parasol, after the double
// jump); during it, jump or up asks for the wall-jump tech
static void wall_iasa(World *w, Entity *e)
{
    if (MV_I(e, MV_TIMER) == 0) {
        melee_air_gates_jumpaerial(w, e);
        return;
    }
    if (jump_asked(w, e)) MV_U8(e, MV_X8) = 1;
}

// ref: ftCo_PassiveWall_Phys — frozen during the freeze; then gravity (or the fast fall) and the air friction
static void wall_phys(World *w, Entity *e)
{
    if (MV_I(e, MV_TIMER) != 0) return;
    melee_check_fall_fast(w, e);
    if (e->fighter.fastfall) SELF(e).y = -ATTR(w, e, fast_fall_velocity);
    else melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));   // ftCommon_CalcSelfAccel_AccelToVelClamped(fp, 0, 0, ...)
}

// The common air collision with the wall jump before the ledge (ref: ft_081B.c:ft_800831CC; ft_80083318 the same with the
// narrow ECB, mpColl_80047F40): land (platforms unless holding down), else a wall jump, else a ledge
static void air_coll_walljump(World *w, Entity *e, u32 ecb)
{
    u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);
    if (melee_env_air_ecb(w, e, flags, melee_land_platforms(w, e), ecb)) {
        melee_land_cb(w, e);
        return;
    }
    if (melee_walljump(w, e)) return;
    melee_cliff_catch(w, e);
}

// ref: ftCo_PassiveWall_Coll — the narrow ECB during the freeze
static void wall_coll(World *w, Entity *e)
{
    air_coll_walljump(w, e, MV_I(e, MV_TIMER) != 0 ? (MELEE_ECB_NARROW | 2) : (MELEE_ECB_NO_PAD | 2));
}

// --- PassiveCeil ------------------------------------------------------------------------------------------------------

// ref: ftCo_PassiveCeil_Anim — the script's flag (throw_flags_b3) gives the stick's drift
static void ceil_anim(World *w, Entity *e)
{
    MeleeHit *h = &X(e)->h;
    if (h->throw_flags & (1 << 3)) {
        h->throw_flags &= ~(1 << 3);
        SELF(e).x = LSX(e) * ATTR(w, e, passiveceil_vel_x);
    }
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

static void ceil_coll(World *w, Entity *e) { air_coll_walljump(w, e, MELEE_ECB_NO_PAD | 2); }   // ft_800831CC

const MeleeStateDef *melee_wall_state_def(s32 msid)
{
    switch (msid) {
    case MS_PASSIVEWALL: {
        static const MeleeStateDef s = { { "PassiveWall", MS_PASSIVEWALL, -1, wall_anim, wall_iasa, wall_phys, wall_coll },
                                         202, MOVE_DEFAULT };
        return &s;
    }
    case MS_PASSIVEWALLJUMP: {
        static const MeleeStateDef s = { { "PassiveWallJump", MS_PASSIVEWALLJUMP, -1, wall_anim, wall_iasa, wall_phys,
                                           wall_coll },
                                         203, MOVE_DEFAULT };
        return &s;
    }
    case MS_PASSIVECEIL: {
        static const MeleeStateDef s = { { "PassiveCeil", MS_PASSIVECEIL, -1, ceil_anim, NULL, melee_phys_air, ceil_coll },
                                         204, MOVE_DEFAULT };
        return &s;
    }
    default:
        return NULL;
    }
}
