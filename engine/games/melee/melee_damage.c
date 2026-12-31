// melee_damage.c — Melee's damage states: the knockback reaction and launch, hitstun and DI,
// DamageN/Hi/Lw/Air, DamageFly*, DamageFall (tumble), the down states and techs, Rebound, and
// the blast zones' Dead states (ref: melee src/melee/ft/kinds/ftCommon/ftCo_Damage.c,
// ftCo_DamageFall.c, ftCo_DownBound.c, ftCo_Down*.c, ftCo_Passive*.c, ftCo_Rebound.c,
// ft/ft_0D31.c).
#include <stdio.h>
#include <string.h>

#include "sm_kopredict.h"
#include "sm_param.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_itco.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define KB(e) ((e)->kin.ch[KIN_KNOCKBACK])
#define GKB(e) ((e)->kin.ch[KIN_KNOCKBACK_GROUND].x)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)

// mv.co.damage (Fighter.mv at 0x2340)
enum { MV_DMG_HITSTUN = 0x0, MV_DMG_COLLIDE = 0x4, MV_DMG_X8 = 0x8, MV_DMG_JUMP = 0x14, MV_DMG_X19 = 0x19,
       MV_DMG_X1A = 0x1A, MV_DMG_X1B = 0x1B };
#define MV_U8(e, off) ((e)->sm.vars[(off)])
// mv.co.downwait.x0, mv.co.rebound, mv.co.unk_deadup. The game keeps the KO's timer, phase and x68 at mv+0x40, +0x44
// and +0x68, past the end of our 64-byte vars (they spilled into sm.inst, the fighters' instance vars): kept at
// 0x30, 0x34 and 0x38 instead, which no dead state uses for anything else.
enum { MV_DOWNWAIT = 0x0, MV_REBOUND_X0 = 0x0, MV_REBOUND_SPEED = 0x4, MV_DEAD_TIMER = 0x30, MV_DEAD_PHASE = 0x34,
       MV_DEAD_X68 = 0x38 };
_Static_assert(MV_DEAD_X68 + 4 <= (int)sizeof(((StateMachine *)0)->vars), "dead vars fit in sm.vars");

static void change(World *w, Entity *e, s32 msid, u32 flags)
{
    melee_change_motion(w, e, msid, flags, 0.0F, 1.0F, 0.0F);
}

// ref: ftCo_Damage.c:ftCo_Damage_CalcAngle
static f32 calc_angle(World *w, Entity *e, f32 kb)
{
    MeleeHit *h = H(e);
    if (h->kb_angle != 361) {
        // the meteor cancel's arming: rule.meteor_cancel.angle_min / _max replace the range, rule.meteor_cancel.start the delay
        // (research/rules/knobs.md); each sentinel keeps Melee's common data
        const u32 tk = (u32)w->tick;
        if (sm_rule_i(SM_P_RULE_METEOR_ANGLE_MIN, SM_PARAM_GAME_MELEE, tk, (s32)CD(w, unk_kb_angle_min)) <= h->kb_angle &&
            h->kb_angle <= sm_rule_i(SM_P_RULE_METEOR_ANGLE_MAX, SM_PARAM_GAME_MELEE, tk, (s32)CD(w, unk_kb_angle_max))) {
            s32 start = sm_rule_i(SM_P_RULE_METEOR_START, SM_PARAM_GAME_MELEE, tk, (s32)CD(w, x7F0));
            MV_U8(e, MV_DMG_X1A) = 1;
            MV_U8(e, MV_DMG_X1B) = (u8)(start > 255 ? 255 : start);
        }
        return (f32)h->kb_angle * 0.017453292F;   // MTXDegToRad
    }
    if (e->situation == SM_AIR) return CD(w, x144_radians);
    if (kb < CD(w, x14C)) return 0.0F;
    f32 r = (CD(w, x148) * ((kb - CD(w, x14C)) / (CD(w, x150) - CD(w, x14C))) + 1.0F) * 0.017453292F;
    if (r > CD(w, x148) * 0.017453292F) r = CD(w, x148) * 0.017453292F;
    return r;
}

// ref: ftCo_Damage.c:ftCo_Damage_CalcVel
static void calc_vel(World *w, Entity *e, f32 x, f32 y)
{
    Vec3 *kb = &KB(e);
    if (H(e)->time_since_hit < CD(w, xFC)) {
        kb->x = x;
        kb->y = y;
    } else {
        f32 cx = kb->x, cy = kb->y;
        if (cx * x < 0.0F) kb->x = cx + x;
        else if (sm_absf(x) > sm_absf(cx)) kb->x = x;
        if (cy * y < 0.0F) kb->y = cy + y;
        else if (sm_absf(y) > sm_absf(cy)) kb->y = y;
    }
}

// ref: ftCo_Damage.c:ftCo_Damage_CheckAirMotion (the air states where a fresh shield press
// dampens the launch: the "tech" of a hit in the air, x190)
static bool check_air_motion(World *w, Entity *e)
{
    switch (e->sm.id) {
    case MS_JUMPF: case MS_JUMPB: case MS_JUMPAERIALF: case MS_JUMPAERIALB: case MS_FALL: case MS_FALLF: case MS_FALLB:
    case MS_FALLAERIAL: case MS_FALLAERIALF: case MS_FALLAERIALB: case MS_FALLSPECIAL: case 36: case 37:
    case MS_DAMAGEFALL: case MS_ESCAPEAIR:
        return IN(e)->since[4] <= CD(w, x18C) && IN(e)->prev_lr >= CD(w, x1C);
    default:
        return false;
    }
}

// ref: ftCo_Damage.c:ftCo_Damage_SetMv8FromKbThreshold (the launch's smoke trail period)
static void set_mv8(World *w, Entity *e)
{
    f32 v = e->situation == SM_AIR ? sm_sqrtf(KB(e).x * KB(e).x + KB(e).y * KB(e).y + KB(e).z * KB(e).z) : sm_absf(GKB(e));
    s32 r;
    if (v < CD(w, x568)) r = 0;
    else if (v < CD(w, x56C)) r = CD(w, x57C);
    else if (v < CD(w, x570)) r = CD(w, x57C);
    else if (v < CD(w, x574)) r = CD(w, x580);
    else if (v < CD(w, x578)) r = CD(w, x584);
    else r = CD(w, x588);
    MV_I(e, MV_DMG_X8) = r;
}

// ftCo_803C5520[ground/air][kb level][hurt height]
static const s16 kDamageStates[2][4][3] = {
    { { 81, 78, 75 }, { 82, 79, 76 }, { 83, 80, 77 }, { 89, 88, 87 } },
    { { 84, 84, 84 }, { 85, 85, 85 }, { 86, 86, 86 }, { 89, 88, 87 } },
};

// ref: ftCo_Damage.c:calcAngle: an Ice hit's launch angle bent toward straight up (the sum of its unit vector and up's)
static f32 ice_angle(f32 angle)
{
    f32 x = melee_cosf(angle) + melee_cosf((f32)MELEE_PI_2), y = melee_sinf(angle) + melee_sinf((f32)MELEE_PI_2);
    if (x * x + y * y <= 0.0001F) return 0.0F;
    return melee_atan2f(y, x);
}

static f32 vlen3(Vec3 v) { return sm_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }

// ref: ftCo_Damage.c:ftCo_8008DA4C: the hit's colour animation by its element and knockback level (a cosmetic event,
// melee_effect.h: the flash, the burning, the sparks)
static void damage_colanim(World *w, const Entity *e, s32 level)
{
    const MeleeHit *h = &melee_cext(e)->h;
    if (!melee_gfx_live(w) || h->percent_temp == 0.0F) return;
    switch (h->element) {
    case MELEE_EL_FIRE: melee_gfx_colanim(w, e, level + 11, 0); break;
    case MELEE_EL_ELECTRIC: melee_gfx_colanim(w, e, level + 15, 0); break;
    case MELEE_EL_ICE: melee_gfx_colanim(w, e, level + 31, 0); break;
    case MELEE_EL_DARK: melee_gfx_colanim(w, e, level + 35, 0); break;
    default: melee_gfx_colanim(w, e, 4, 0); break;
    }
}

void melee_damage_launch(World *w, Entity *e, s32 msid_override, f32 facing)
{
    MeleeHit *h = H(e);
    melee_held_on_damage(w, e, h->percent_temp);   // Fighter_8006CDA4: a held item may come loose
    f32 kb = h->kb;
    f32 s154 = kb * CD(w, x154);
    MV_F(e, MV_DMG_HITSTUN) = (f32)(s32)s154;
    if (MV_F(e, MV_DMG_HITSTUN) == 0.0F) MV_F(e, MV_DMG_HITSTUN) = 1.0F;
    s32 base = s154 < CD(w, x158) ? 0 : s154 < CD(w, x15C) ? 1 : s154 < CD(w, x160) ? 2 : 3;
    s32 level = msid_override != -1 ? 3 : base;
    f32 speed = kb * CD(w, x100);
    MV_U8(e, MV_DMG_X1A) = 0;
    MV_F(e, MV_DMG_JUMP) = 0.0F;
    f32 angle = calc_angle(w, e, kb);
    const f32 angle_hit = angle;   // (the damage event reports the angle before an Ice hit's bend)
    bool ice = base >= 2 && h->element == MELEE_EL_ICE;   // a frozen fighter (melee_ice.c)
    if (ice) angle = ice_angle(angle);
    f32 x = speed * melee_cosf(angle), y = speed * melee_sinf(angle);
    e->posture.facing = h->kb_dir < 0.0F ? -1 : 1;
    s32 hh = h->hurt_height < 0 ? 0 : h->hurt_height > 2 ? 2 : h->hurt_height;
    s32 msid;
    bool voice = true;   // var_r27: a launch off the floor plays no damage sound
    if (e->situation == SM_AIR) {
        msid = kDamageStates[1][level][hh];
        if (check_air_motion(w, e)) {
            speed = speed * CD(w, x190);
            x = speed * melee_cosf(angle);
            y = speed * melee_sinf(angle);
        }
        calc_vel(w, e, -x * FACING(e), y);
        GKB(e) = 0.0F;
    } else {
        Vec2 n = e->coll.floor_normal;
        Vec3 p = v3(-x * FACING(e), y, 0.0F);
        // lbVector_Angle(floor normal, launch)
        f32 ll = vlen3(v3(n.x, n.y, 0.0F)) * vlen3(p), fa = 0.0F;
        if (ll > 1e-10F) {
            f32 cs = (n.x * p.x + n.y * p.y + 0.0F * p.z) / ll;
            if (cs > 1.0F) cs = 1.0F;
            if (cs < -1.0F) cs = -1.0F;
            fa = melee_acosf(cs);
        }
        if (fa < (f32)MELEE_PI_2) {
            msid = kDamageStates[0][level][hh];
            melee_to_air(e);
            calc_vel(w, e, p.x, p.y);
            GKB(e) = 0.0F;
        } else if (level == 3) {
            melee_to_air(e);
            msid = kDamageStates[0][level][hh];
            if (fa > (f32)(MELEE_PI_2 + (f64)CD(w, x1E8_radians))) {
                calc_vel(w, e, p.x, -p.y * CD(w, x1EC));   // bounced off the floor
                GKB(e) = 0.0F;
                voice = false;
            } else {
                calc_vel(w, e, p.x, p.y);
                GKB(e) = 0.0F;
            }
        } else {
            msid = kDamageStates[0][level][hh];
            GKB(e) = p.x;
            calc_vel(w, e, n.y * GKB(e), -n.x * GKB(e));
        }
    }
    SELF(e) = v3(0.0F, 0.0F, 0.0F);
    GRV(e) = 0.0F;
    if (level == 3 && e->situation == SM_AIR) {
        if (angle > CD(w, x234_radians) && angle < CD(w, x238_radians)) {
            msid = MS_DAMAGEFLYTOP;
        } else if (e->fighter.percent >= CD(w, x23C)) {
            // HSD_Randf() < x240: DamageFlyRoll
            u32 r = rng_gameplay(w, entity_index(w, e), "damage_fly_roll", 0);
            f32 rf = (f32)(r & 0xFFFF) / 65536.0F;
            if (rf < CD(w, x240)) msid = MS_DAMAGEFLYROLL;
        }
    }
    if (msid_override != -1) msid = msid_override;
    if (ice && msid != MS_DAMAGEICE) msid = MS_DAMAGEFLYTOP;
    if (facing != 0.0F) e->posture.facing = facing < 0.0F ? -1 : 1;
    damage_colanim(w, e, level);
    // ref: ftCo_Damage.c (the launch's end): a level-3 hit that leaves the fighter in the air shakes the camera by how hard
    // it hit (the knockback x ftCommonData x154 against x170, x174)
    if (level == 3 && e->situation == SM_AIR)
        melee_gfx_quake(w, e, s154 >= CD(w, x174) ? MELEE_QK_LARGE : s154 >= CD(w, x170) ? MELEE_QK_MEDIUM : MELEE_QK_SMALL);
    melee_change_motion(w, e, msid, 0x40, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    MV_I(e, MV_DMG_COLLIDE) = kb > CD(w, x12C);
    MV_U8(e, MV_DMG_X19) = 0;
    h->cb_hitlag = MCB_DAMAGE_HITLAG;
    IN(e)->timer_lx = IN(e)->timer_ly = 0xFE;
    h->cb_post_hitlag = MCB_DAMAGE_EXIT_HITLAG;
    h->kb_launch = h->kb;
    h->hitstun = 1;
    h->time_since_hit = 0;
    if (msid == MS_DAMAGEFLYROLL) {
        // inlineA1: XRotN tilts with the trajectory
        s32 j = melee_part_joint(w, e, FTPART_XROTN);
        if (j >= 0) e->pose.bone[j].r[0] = FACING(e) * melee_atan2f(SELF(e).x + KB(e).x, SELF(e).y + KB(e).y);
    }
    IN(e)->since[3] = 0xFF;   // x67F
    set_mv8(w, e);
    if (MV_I(e, MV_DMG_X8) != 0) MV_I(e, MV_DMG_X8) = 1;
    melee_sfx_damage_set(w, e, s154, voice);   // dmg.x1908 / x190C, played when hitlag ends
    e->fighter.hitstun = (s32)MV_F(e, MV_DMG_HITSTUN);
    if (ice && e->sm.id != MS_DAMAGEICE) melee_ice_enter(w, e);   // the end of ftCo_8008DCE0 (the velocity is the block's now)
    // the damage event of this resolution (probes/TRACE.md: the launch as ftCo_8008DCE0 did it)
    if (h->launch_event >= 0) {
        HitEvent *ev = &w->hitlog.ev[h->launch_event];
        ev->game[MELEE_EV_LAUNCHED] = 1;
        ev->game[MELEE_EV_HAS_ANGLE] = 1;
        ev->knockback = kb;
        ev->launch_angle = angle_hit;
        ev->launch = (Vec2){ KB(e).x, KB(e).y };
        ev->hitstun = (s32)MV_F(e, MV_DMG_HITSTUN);
    }
}

// ref: ftCo_Damage.c:ftCo_8008E908
static void launch_basic(World *w, Entity *e, f32 facing)
{
    // ref: ftCo_Damage.c:ftCo_8008E908: the nap and sleep elements put the fighter to sleep
    // (DamageSong, melee_damage_song.c) instead of launching it. x221D_b7 (a ledge cooldown on
    // launch) is not simulated yet.
    u32 el = H(e)->element;
    if (el == MELEE_EL_NAP || el == MELEE_EL_SLEEP) {
        melee_damage_song_enter(w, e, el == MELEE_EL_SLEEP);
        return;
    }
    melee_damage_launch(w, e, -1, facing);
}

// ref: ftCo_Damage.c:ftCo_8008E9D0 (the hit takes percent but no reaction: its effects only)
// ref: ftCo_Damage.c:ftCo_8008E9D0 (and its inlined copy in ftCo_8008EC90): a held fighter flinches (CaptureDamage), then the
// colour animation
void melee_damage_no_react(World *w, Entity *e)
{
    melee_capturedamage_try(w, e);
    f32 s154 = H(e)->kb * CD(w, x154);   // ftCo_ScaleBy154, ftCo_8008D8E8
    damage_colanim(w, e, s154 < CD(w, x158) ? 0 : s154 < CD(w, x15C) ? 1 : s154 < CD(w, x160) ? 2 : 3);
}

bool melee_damage_hit_while_launched(const World *w, const Entity *e)
{
    const MeleeHit *h = &melee_cext(e)->h;
    return h->kb == 0.0F || (h->allow_sdi && h->kb_hitlag && h->kb < h->kb_launch + CD(w, x140));
}

// ref: ftCo_DownDamage.c:ftCo_8009F0F0 (a weak hit on a downed fighter: DownDamage)
static bool down_damage(World *w, Entity *e)
{
    s32 s = e->sm.id;
    if ((s == MS_DOWNBOUNDU || s == MS_DOWNWAITU || s == MS_DOWNDAMAGEU || s == MS_DOWNBOUNDD || s == MS_DOWNWAITD ||
         s == MS_DOWNDAMAGED) &&
        H(e)->percent_temp < CD(w, x428)) {
        s32 m = s == MS_DOWNWAITU ? MS_DOWNDAMAGEU : MS_DOWNDAMAGED;
        melee_damage_launch(w, e, m, FACING(e));
        H(e)->capture_mask = 1;   // ftCommon_8007E2F4(fp, 1)
        return true;
    }
    return false;
}

// ref: ftCo_0C35.c:ftCo_800C3598 — a cape's turn: the fighter is frozen (dmg.x1954, as in hitlag) for
// x648 frames while it turns (melee_hit.c cape_turn_tick), and pushed by a fixed knockback speed (x64C in
// the air, x650 on the ground) at the hit's launch angle, away from the attacker. Its state doesn't change.
static void cape_turn(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    h->turn = CD(w, x648);
    if ((f32)h->turn > h->freeze) h->freeze = (f32)h->turn;
    h->cape_turning = 1;
    melee_hitlag_enter(w, e);   // Fighter_UnkRecursiveFunc_8006D044
    bool air = e->situation == SM_AIR;
    f32 mag = air ? CD(w, x64C) : CD(w, x650);
    f32 angle = calc_angle(w, e, h->kb);
    f32 x = mag * melee_cosf(angle), y = mag * melee_sinf(angle);
    if (air) {
        calc_vel(w, e, x * h->kb_dir, y);
        GKB(e) = 0.0F;
    } else {
        Vec2 n = e->coll.floor_normal;
        GKB(e) = x * h->kb_dir;
        calc_vel(w, e, n.y * GKB(e), -n.x * GKB(e));
    }
    // ftCommon_800804FC (on the ground the KO credit's source becomes 6, "none"): not simulated
}

static void react(World *w, Entity *e, f32 facing);

// ref: ftCo_Damage.c:ftCo_8008EC90. A cape hit (HitElement_Cape) turns the fighter instead of launching
// it (ftCo_800C3538: unless x2222_b2, or its move word's x2071 nibble is 9..11, which no motion state
// table sets); with x2222_b2 it is launched keeping its facing, then turned.
void melee_damage_react(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->kb == 0.0F || h->cape_turning || h->no_react) {   // x2220_b3 (buried), x2220_b4
        melee_damage_no_react(w, e);
        return;
    }
    if (h->element == MELEE_EL_CAPE) {
        if (!h->no_cape_turn) {
            cape_turn(w, e);
            return;
        }
        react(w, e, FACING(e));
        cape_turn(w, e);
        return;
    }
    react(w, e, 0.0F);
}

static void react(World *w, Entity *e, f32 facing)
{
    MeleeHit *h = H(e);
    if (melee_damage_bind_try(w, e)) return;   // ftCo_800C44CC: the Disable element
    if (h->element == MELEE_EL_SCBALL || h->element == MELEE_EL_LEADEAD) {
        if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x100 | h->element))
            fprintf(stderr, "melee: hit element %u's reaction not implemented (plain launch)\n", h->element);
    }
    // (a fighter held across games is let go by its own game, and the holder reacts as unpaired: sm_xhit.h)
    if (h->victim >= 0 && !melee_catch_xg_drop(w, e)) {
        melee_catch_hit_pair(w, e);
        return;
    }
    if (down_damage(w, e)) return;
    if (melee_bury_try(w, e)) return;   // ftCo_800C0CB8
    if (e->sm.id == MS_DAMAGEICE) {
        melee_damage_launch(w, e, MS_DAMAGEICE, FACING(e));
        melee_ice_hit_while_frozen(w, e);   // ftCo_DamageIce_HitWhileFrozen
        return;
    }
    // ftCommon_8007DB58 (take_dmg_cb), then the launch
    melee_take_dmg_cb(w, e);
    launch_basic(w, e, facing);
}

// ref: ftCo_Damage.c:ftCo_Damage_OnEveryHitlag (SDI)
void melee_damage_on_every_hitlag(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    MeleeInput *in = IN(e);
    f32 lx = in->lstick[0][0], ly = in->lstick[0][1];
    f32 m = CD(w, sdi_min_stick_mag);
    if (h->allow_sdi && (lx * lx + ly * ly) >= m * m &&
        ((s32)in->timer_lx < CD(w, sdi_stick_window) || (s32)in->timer_ly < CD(w, sdi_stick_window) ||
         (melee_ucf_on(w, e) && melee_ucf_sdi(w, e, false)))) {   // (UCF 0.84: the first frame's SDI)
        f32 sx = lx * CD(w, sdi_pos_scale), sy = ly * CD(w, sdi_pos_scale);
        e->posture.pos.x += sx;
        e->posture.pos.y += sy;
        in->timer_lx = in->timer_ly = 254;
        HitEvent *ev = hitlog_add(w, MELEE_HEV_SDI, -1, (s8)entity_index(w, e));
        if (ev) {
            u32 b;
            memcpy(&b, &sx, 4); ev->game[0] = (s32)b;
            memcpy(&b, &sy, 4); ev->game[1] = (s32)b;
            memcpy(&b, &lx, 4); ev->game[2] = (s32)b;
            memcpy(&b, &ly, 4); ev->game[3] = (s32)b;
        }
    }
}

// ref: ftCo_Damage.c:ftCo_8008E5A4 (DI)
static void apply_di(World *w, Entity *e);
void melee_damage_di(World *w, Entity *e) { apply_di(w, e); }

static void apply_di(World *w, Entity *e)
{
    f32 lx = LSX(e), ly = LSY(e);
    if (lx == 0.0F && ly == 0.0F) return;
    f32 kx = KB(e).x, ky = KB(e).y, nkx = -kx;
    f32 mag = nkx * nkx + ky * ky;
    if (mag < 0.00001f) return;
    f32 f3 = ky * lx + nkx * ly;
    f32 f30 = f3 * f3 / mag;
    // PSVECCrossProduct(kb, stick).z
    f32 cz = kx * ly - ky * lx;
    if (cz < 0.0F) f30 = -f30;
    f32 ang = melee_atan2f(ky, kx);
    mag = sm_sqrtf(kx * kx + ky * ky);
    ang += CD(w, x1A8) * 0.017453292F * f30;
    KB(e).x = mag * melee_cosf(ang);
    KB(e).y = mag * melee_sinf(ang);
}

// ref: ftCo_Damage.c:ftCo_Damage_OnExitHitlag (ASDI, DI, and the shield's launch reduction)
void melee_damage_on_exit_hitlag(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    f32 m = CD(w, sdi_min_stick_mag);
    f32 lx = in->lstick[0][0], ly = in->lstick[0][1], cx = in->cstick[0][0], cy = in->cstick[0][1];
    Vec3 before = e->posture.pos;
    Vec2 kb_before = { KB(e).x, KB(e).y };
    bool cst = (cx * cx + cy * cy) >= m * m;
    if ((lx * lx + ly * ly) >= m * m || cst) {
        f32 k = CD(w, x4BC);
        f32 x = cst ? cx * k : lx * k, y = cst ? cy * k : ly * k;
        e->posture.pos.x += x;
        e->posture.pos.y += y;
    }
    if (MV_I(e, MV_DMG_COLLIDE)) {
        MV_I(e, MV_DMG_COLLIDE) = 0;
        melee_body_timed_invincible(e, CD(w, x130));
    }
    apply_di(w, e);
    if (in->held[0] & (1u << 31)) {   // HSD_PAD_LR: the launch shrinks by x1AC
        f32 kx = KB(e).x, ky = KB(e).y;
        if (kx != 0.0F || ky != 0.0F) {
            f32 ang = melee_atan2f(ky, kx);
            f32 s = sm_sqrtf(kx * kx + ky * ky) * CD(w, x1AC);
            KB(e).x = s * melee_cosf(ang);
            KB(e).y = s * melee_sinf(ang);
        }
    }
    HitEvent *ev = hitlog_add(w, MELEE_HEV_DI, -1, (s8)entity_index(w, e));
    if (ev) {
        f32 v[8] = { lx, ly, e->posture.pos.x - before.x, e->posture.pos.y - before.y, cx, cy, kb_before.x, kb_before.y };
        for (int i = 0; i < 8; i++) memcpy(&ev->game[i], &v[i], 4);
        ev->launch = (Vec2){ KB(e).x, KB(e).y };
    }
}

// --- split matches (melee_split.c, research/crossgame.md §18.3) ----------------------------------

// The hitstun left (the counter hitstun_tick takes down; 0 once spent).
f32 melee_damage_split_hitstun(const Entity *e)
{
    const MeleeHit *h = &melee_cext(e)->h;
    return h->hitstun ? *(const f32 *)&e->sm.vars[MV_DMG_HITSTUN] : 0.0F;
}

// A twin taking over another body's hitstun: its own flinch (the level by the frames left, as melee_damage_launch
// sets it; the middle height) or tumble (DamageFlyN, DamageFall once none are left), the frames left as its counter,
// the knockback and its own velocity as they were. No hit: no hitlag callbacks, no sound, no rng, no event.
void melee_damage_split(World *w, Entity *e, bool tumble, s32 frames, Vec2 kb, Vec2 self)
{
    MeleeHit *h = H(e);
    if (tumble && e->situation == SM_GROUND) melee_to_air(e);
    bool air = e->situation == SM_AIR;
    if (tumble && frames <= 0) {
        melee_damagefall_enter(w, e);
        h->hitstun = 0;
        e->fighter.hitstun = 0;
    } else {
        f32 hs = (f32)frames;
        s32 level = tumble ? 3 : hs < CD(w, x158) ? 0 : hs < CD(w, x15C) ? 1 : 2;
        melee_change_motion(w, e, kDamageStates[air ? 1 : 0][level][1], 0x40, 0.0F, 1.0F, 0.0F);
        melee_anim_step(w, e);
        MV_F(e, MV_DMG_HITSTUN) = hs;
        MV_F(e, MV_DMG_JUMP) = 0.0F;
        MV_I(e, MV_DMG_COLLIDE) = 0;
        MV_I(e, MV_DMG_X8) = 0;
        MV_U8(e, MV_DMG_X19) = MV_U8(e, MV_DMG_X1A) = MV_U8(e, MV_DMG_X1B) = 0;
        IN(e)->timer_lx = IN(e)->timer_ly = 0xFE;
        IN(e)->since[3] = 0xFF;
        h->hitstun = 1;
        h->time_since_hit = 0;
        e->fighter.hitstun = frames;
    }
    if (air) {
        KB(e) = v3(kb.x, kb.y, 0.0F);
        GKB(e) = 0.0F;
        SELF(e) = v3(self.x, self.y, 0.0F);
    } else {   // along the floor (melee_damage_launch's grounded flinch)
        Vec2 n = e->coll.floor_normal;
        GKB(e) = kb.x;
        KB(e) = v3(n.y * kb.x, -n.x * kb.x, 0.0F);
        SELF(e) = v3(0.0F, 0.0F, 0.0F);
    }
    GRV(e) = 0.0F;
}

// --- the hitstun counter (ref: ftCo_Damage.c:ftCo_8008F744) --------------------------------------

static void hitstun_tick(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (MV_F(e, MV_DMG_HITSTUN) > 0.0F) MV_F(e, MV_DMG_HITSTUN) -= 1.0F;
    if (h->hitstun && MV_F(e, MV_DMG_HITSTUN) <= 0.0F) {
        h->hitstun = 0;
        h->combo_timer = CD(w, x4CC);
    }
    e->fighter.hitstun = h->hitstun ? (s32)MV_F(e, MV_DMG_HITSTUN) : 0;
}

// ref: ftCo_Damage.c inlineC0: a jump buffered during hitstun comes out when it ends
static bool buffered_jump(World *w, Entity *e)
{
    f32 j = MV_F(e, MV_DMG_JUMP);
    if (j != 0.0F && j <= CD(w, x1D0)) {
        IN(e)->pressed |= (1u << 10) | (1u << 11);
        return melee_gate_jumpaerial(w, e);
    }
    return false;
}

// ref: ftCo_Damage.c:ftCo_Damage_Anim
static void damage_anim(World *w, Entity *e)
{
    hitstun_tick(w, e);
    if (!melee_anim_remaining(e) && !H(e)->hitstun) {
        if (e->situation == SM_AIR) {
            if (!buffered_jump(w, e)) melee_fall_enter(w, e);
        } else {
            melee_wait_enter(w, e, 0.0F);
        }
    }
}

// ref: ftCo_Damage.c doIasa: while in hitstun only a jump input is remembered (and the meteor cancel)
static bool damage_iasa_hitstun(World *w, Entity *e)
{
    if (MV_U8(e, MV_DMG_X1A)) {
        if (MV_U8(e, MV_DMG_X1B)) MV_U8(e, MV_DMG_X1B)--;
        if (!MV_U8(e, MV_DMG_X1B) && e->situation == SM_AIR && KB(e).y < 0.0F) {
            // the meteor cancel (ftCo_800D69C4 up-special, ftCo_800CB8E0 double jump); both refuse an input that came fewer than x1C
            // frames after the one before (prev_hi / prev_jump), the early-attempt lockout: rule.meteor_cancel.lockout 0 drops it
            const bool lock = sm_rule_i(SM_P_RULE_METEOR_LOCKOUT, SM_PARAM_GAME_MELEE, (u32)w->tick, 1) != 0;
            if (melee_gate_special_air_hi(w, e, lock) || (lock ? melee_gate_jumpaerial_held(w, e) : melee_gate_jumpaerial(w, e))) {
                KB(e) = v3(0.0F, 0.0F, 0.0F);
                return true;
            }
        }
    }
    if (melee_jump_input(w, e)) {
        MV_F(e, MV_DMG_JUMP) = MV_F(e, MV_DMG_HITSTUN);
        return true;
    }
    return false;
}

// ref: ftCo_Damage.c:ftCo_Damage_IASA
static void damage_interrupt(World *w, Entity *e)
{
    if (!H(e)->hitstun) {
        f32 j = MV_F(e, MV_DMG_JUMP);
        if (j != 0.0F && j <= CD(w, x1D0)) IN(e)->pressed |= (1u << 10) | (1u << 11);
        if (e->situation == SM_AIR) melee_fall_interrupt(w, e);
        else melee_wait_interrupt(w, e);
    } else {
        damage_iasa_hitstun(w, e);
    }
}

// ref: ftCo_Damage.c:ftCo_Damage_Phys
static void damage_phys(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (!H(e)->hitstun) melee_phys_air(w, e);
        else melee_phys_air_hitstun(w, e);
    } else {
        melee_phys_ground_friction(w, e);
    }
}

// ref: ftCo_Damage.c:ftCo_Damage_Coll
static void damage_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) melee_to_air(e);   // ft_800848DC(gobj, ftCo_8008FC94)
        return;
    }
    if (melee_env_air(w, e, 0, true)) {
        f32 mag = sm_sqrtf(KB(e).x * KB(e).x + KB(e).y * KB(e).y);
        if (mag >= CD(w, x1E0)) melee_downbound_enter(w, e);
        else if (mag >= CD(w, x1E4)) melee_landing_enter(w, e);
        else melee_land_from_air(w, e);
    }
}

// --- DamageFly (ref: ftCo_Damage.c ftCo_DamageFly_*) --------------------------------------------

// inlineD0: the smoke trail's period (cosmetic spawns; the counter is kept)
static void fly_trail(World *w, Entity *e)
{
    if (MV_I(e, MV_DMG_X8) != 0) {
        MV_I(e, MV_DMG_X8)--;
        if (MV_I(e, MV_DMG_X8) == 0) {
            // efAsync_Spawn(kind 4, 1032 at TopN, atan2f(-y, x)): in the air the knockback's (x, y) as
            // (y, x), on the ground along the floor (flat here: the ground speed up)
            f32 y = e->situation == SM_AIR ? KB(e).x : GKB(e), x = e->situation == SM_AIR ? KB(e).y : 0.0F;
            melee_gfx_joint(w, e, 0x408, MEK_POS_PARAM, melee_part_joint(w, e, FTPART_TOPN), v3(0.0F, 0.0F, 0.0F), y, x,
                            MEF_ANGLE_OF);
            set_mv8(w, e);
        }
    }
}

static void fly_anim(World *w, Entity *e)
{
    fly_trail(w, e);
    hitstun_tick(w, e);
    if (!melee_anim_remaining(e) && !H(e)->hitstun) {
        if (!buffered_jump(w, e)) melee_damagefall_enter(w, e);
    }
}

static void flyroll_anim(World *w, Entity *e)
{
    fly_trail(w, e);
    hitstun_tick(w, e);
    if (!H(e)->hitstun) melee_damagefall_enter(w, e);
}

static void damagefall_interrupt(World *w, Entity *e);

static void fly_interrupt(World *w, Entity *e)
{
    if (!H(e)->hitstun) damagefall_interrupt(w, e);
    else damage_iasa_hitstun(w, e);
}

static void fly_phys(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (!H(e)->hitstun) melee_phys_air(w, e);
        else melee_phys_air_hitstun(w, e);
    } else {
        melee_phys_ground_friction(w, e);
    }
    if (e->sm.id == MS_DAMAGEFLYROLL) {
        s32 j = melee_part_joint(w, e, FTPART_XROTN);
        if (j >= 0) e->pose.bone[j].r[0] = FACING(e) * melee_atan2f(SELF(e).x + KB(e).x, SELF(e).y + KB(e).y);
    }
    // a thrown fighter's body hitbox goes once the launch slows down (ftColl_8007AFF8)
    if (H(e)->thrown_owner >= 0 && melee_sqrtf(KB(e).x * KB(e).x + KB(e).y * KB(e).y + KB(e).z * KB(e).z) < CD(w, x1C8))
        hitbox_clear_all(&e->hit);
}

// ref: ftCo_Damage.c:ftCo_80090184 (a launch lands: tech, tech in place, or bounce)
static void fly_land(World *w, Entity *e)
{
    if (melee_tech_roll(w, e)) return;
    if (melee_tech(w, e)) return;
    melee_downbound_enter(w, e);
}

// --- FlyReflectWall, FlyReflectCeil (ref: ftCo_FlyReflect.c) -----------------------------------
// A launch that meets a wall or a ceiling fast enough, without a tech, bounces off it: the speed (own + knockback) mirrored
// about the surface's normal and scaled by ftCommonData.x1BC becomes the knockback, the fighter faces along it, is put
// against the surface by its TransN offset and is intangible for x1B8 frames. The hitstun runs on (Ft_MF_SkipHitStun), and
// the state ends as DamageFly does. mv.co.damage.x19 remembers the surface last bounced off, so the same one cannot bounce
// the fighter twice in a row; x18 holds off a second wall bounce for x1C0 frames.

enum { MS_FLYREFLECTWALL = 247, MS_FLYREFLECTCEIL = 248 };
enum { MV_DMG_X18 = 0x18 };
enum { SURF_LWALL = 1, SURF_RWALL = 2, SURF_CEIL = 3 };   // ftCo_Surface (mv.co.damage.x19)

// ref: ftCo_FlyReflect.c:ftCo_800C18A8 — `off` is the ECB point that met the surface, from the position
static void reflect_enter(World *w, Entity *e, s32 msid, Vec2 n, Vec3 off)
{
    MeleeExt *x = melee_ext(e);
    if (melee_char(w, e)->base.kind == MELEE_FT_KIRBY)   // ftKb_SpecialN_800F1F1C: Kirby's own puff
        melee_gfx_joint(w, e, 0x49E, MEK_POS_OFFSET, melee_part_joint(w, e, FTPART_TOPN), off, 0.0F, 0.0F, 0);
    Vec3 at = v3(e->posture.pos.x + off.x, e->posture.pos.y + off.y, e->posture.pos.z + off.z);
    // efAsync_Spawn(kind 5, 0x406, no joint, at, atan2f(-n.x, n.y)) and a small quake
    melee_gfx_joint(w, e, 0x406, MEK_WORLD, -1, at, n.x, n.y, MEF_ANGLE_OF);
    melee_gfx_quake(w, e, MELEE_QK_SMALL);
    // lbVector_Add_xy, lbVector_Mirror (x and y), the scale
    f32 vx = SELF(e).x + KB(e).x, vy = SELF(e).y + KB(e).y, vz = SELF(e).z;
    f32 d = (n.x * vx + n.y * vy) * -2.0F;
    vx += n.x * d;
    vy += n.y * d;
    f32 k = CD(w, x1BC);
    KB(e).x = vx * k;
    KB(e).y = vy * k;
    KB(e).z = vz;
    SELF(e).x = SELF(e).y = SELF(e).z = 0.0F;
    e->posture.facing = KB(e).x < 0.0F ? -1 : 1;
    // Ft_MF_Unk06 | Ft_MF_SkipNametagVis | Ft_MF_KeepColAnimPartHitStatus | Ft_MF_SkipHitStun
    melee_change_motion(w, e, msid, (1u << 6) | MF_SKIP_NAMETAG | MF_KEEP_PART_HIT_STATUS | MF_SKIP_HITSTUN, 0.0F, 1.0F,
                        0.0F);
    u32 ledge = x->ledge_cooldown ? 0 : MELEE_AIR_LEDGE;
    if (msid == MS_FLYREFLECTWALL) {
        e->posture.pos.x = x->transn_pos.z * FACING(e) + (e->posture.pos.x + off.x);
        melee_env_air_ecb(w, e, ledge, true, MELEE_ECB_NARROW | 2);   // ft_80081F2C
    } else {
        e->posture.pos.y = x->transn_pos.y + (e->posture.pos.y + off.y);
        melee_env_air_ecb(w, e, ledge, true, MELEE_ECB_SHORT | 2);    // ft_80082084
    }
    MV_U8(e, MV_DMG_X18) = (u8)(s32)CD(w, x1C0);
    melee_body_timed_intangible(e, CD(w, x1B8));   // ftColl_8007B760 (the rumble, ftCommon_8007EBAC, is not a sim effect)
    melee_sfx_bound(w, e);                         // ftCo_80097630(ftCo_DownBound_SfxIds, |speed| x weight); airborne: the common ids
}

// ref: ftCo_FlyReflect.c:ftCo_800C15F4 — a wall the knockback runs into faster than x1B0 (not the one last bounced off)
static bool reflect_wall(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    const Diamond *dm = &e->coll.diamond;
    f32 thr = CD(w, x1B0);
    if (KB(e).x < -thr && (x->env_flags & MELEE_COLLIDE_RWALL_HUG) && MV_U8(e, MV_DMG_X19) != SURF_LWALL) {
        reflect_enter(w, e, MS_FLYREFLECTWALL, e->coll.rwall_normal, v3(dm->left, dm->side_y, 0.0F));
        MV_U8(e, MV_DMG_X19) = SURF_LWALL;
        return true;
    }
    if (KB(e).x > thr && (x->env_flags & MELEE_COLLIDE_LWALL_HUG) && MV_U8(e, MV_DMG_X19) != SURF_RWALL) {
        reflect_enter(w, e, MS_FLYREFLECTWALL, e->coll.lwall_normal, v3(dm->right, dm->side_y, 0.0F));
        MV_U8(e, MV_DMG_X19) = SURF_RWALL;
        return true;
    }
    return false;
}

// ref: ftCo_FlyReflect.c:ftCo_800C1718 — the same for a ceiling, the knockback rising faster than x1B0
static bool reflect_ceil(World *w, Entity *e)
{
    if (!(KB(e).y > CD(w, x1B0) && (melee_ext(e)->env_flags & MELEE_COLLIDE_CEIL_HUG) && MV_U8(e, MV_DMG_X19) != SURF_CEIL))
        return false;
    reflect_enter(w, e, MS_FLYREFLECTCEIL, e->coll.ceil_normal, v3(0.0F, e->coll.diamond.top, 0.0F));
    MV_U8(e, MV_DMG_X19) = SURF_CEIL;
    return true;
}

// ref: ftCo_FlyReflect_Anim — x18 counts down, then DamageFly's
static void reflect_anim(World *w, Entity *e)
{
    if (MV_U8(e, MV_DMG_X18) != 0) MV_U8(e, MV_DMG_X18)--;
    fly_anim(w, e);
}

// ref: ftCo_FlyReflect_Coll — off a wall: land (the narrow ECB), the ceiling tech or bounce, then, once x18 is spent, the
// wall tech or another bounce; off a ceiling: land (the short ECB), the wall tech or a wall bounce
static void reflect_coll(World *w, Entity *e)
{
    u32 ledge = melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE;
    if (e->sm.id == MS_FLYREFLECTWALL) {
        if (melee_env_air_ecb(w, e, ledge, true, MELEE_ECB_NARROW | 2)) {   // ft_80081F2C
            fly_land(w, e);
            return;
        }
        if (melee_passive_ceil(w, e)) return;
        if (reflect_ceil(w, e)) return;
        if (MV_U8(e, MV_DMG_X18) == 0) {
            if (melee_passive_wall(w, e)) return;
            if (reflect_wall(w, e)) return;
            reflect_ceil(w, e);
        }
    } else {
        if (melee_env_air_ecb(w, e, ledge, true, MELEE_ECB_SHORT | 2)) {    // ft_80082084
            fly_land(w, e);
            return;
        }
        if (melee_passive_wall(w, e)) return;
        reflect_wall(w, e);
    }
}

// ref: ftCo_DamageFly_Coll / ftCo_DamageFlyRoll_Coll: land, else at a wall or ceiling the fighter's side or top point ran
// into, the wall tech, the ceiling tech (melee_wall.c), or the bounce (ftCo_800C17CC)
static void fly_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) {
        fly_land(w, e);
        return;
    }
    if (!(melee_ext(e)->env_flags & (MELEE_COLLIDE_RWALL_HUG | MELEE_COLLIDE_LWALL_HUG | MELEE_COLLIDE_CEIL_HUG))) return;
    if (melee_passive_wall(w, e)) return;
    if (melee_passive_ceil(w, e)) return;
    if (reflect_wall(w, e)) return;
    reflect_ceil(w, e);
}

// --- DamageFall (tumble; ref: ftCo_DamageFall.c) ------------------------------------------------

void melee_damagefall_enter(World *w, Entity *e)
{
    // ref: ftCo_80090780
    if (e->situation == SM_GROUND) melee_to_air(e);
    melee_change_motion(w, e, MS_DAMAGEFALL, 0x18001u, 0.0F, 1.0F, 0.0F);
    f32 max = ATTR(w, e, air_drift_max);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}

static void damagefall_interrupt(World *w, Entity *e)
{
    // ref: ftCo_DamageFall_IASA: aerials, specials, double jump; a stick flick leaves tumble
    if (melee_gate_special_air(w, e)) return;
    if (melee_gate_item_catch(w, e)) return;   // ftCo_800D7100
    if (melee_gate_attack_air(w, e)) return;
    if (melee_gate_jumpaerial(w, e)) return;
    // (UCF 0.84 replaces the timer test with its tilt intent: melee_ucf_wiggle)
    if (sm_absf(LSX(e)) >= CD(w, x210) && (melee_ucf_on(w, e) ? melee_ucf_wiggle(w, e) : (s32)IN(e)->timer_lx < CD(w, x214)))
        melee_fall_enter(w, e);
}

static void damagefall_coll(World *w, Entity *e)
{
    // ref: ft_8008370C(gobj, ftCo_80090984): land, else a wall jump, else catch a ledge
    if (melee_env_air(w, e, melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true)) fly_land(w, e);
    else if (!melee_walljump(w, e)) melee_cliff_catch(w, e);
}

// --- techs (ref: ftCo_PassiveStand.c, ftCo_Passive.c, ftCo_DownAttack.c:ftCo_800986B0) -----------

static bool tech_window(World *w, Entity *e)
{
    return IN(e)->since[4] < CD(w, x250) && IN(e)->prev_lr >= CD(w, x1C);
}
bool melee_tech_input(World *w, Entity *e) { return tech_window(w, e); }

bool melee_tech_roll(World *w, Entity *e)
{
    if (!tech_window(w, e) || sm_absf(LSX(e)) < CD(w, x254)) return false;
    s32 msid = LSX(e) * FACING(e) >= 0.0F ? MS_PASSIVESTANDF : MS_PASSIVESTANDB;
    if (e->situation == SM_AIR) melee_land_from_air(w, e);
    change(w, e, msid, MF_NONE);
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x24), 127, 64, MSFX_TR_VOICE);   // ftCo_PassiveStand.c: FtSFX.x24
    melee_sfx_play(w, e, 3, 127, 64);
    melee_gfx_joint(w, e, 0x41D, MEK_POS, melee_part_joint(w, e, FTPART_TOPN), v3(0, 0, 0), 0.0F, 0.0F, 0);   // ftCo_800989D4
    return true;
}

bool melee_tech(World *w, Entity *e)
{
    if (!tech_window(w, e)) return false;
    if (e->situation == SM_AIR) melee_land_from_air(w, e);
    change(w, e, MS_PASSIVE, MF_NONE);
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x24), 127, 64, MSFX_TR_VOICE);   // ftCo_Passive.c: FtSFX.x24
    melee_sfx_play(w, e, 3, 127, 64);
    melee_gfx_joint(w, e, 0x41D, MEK_POS, melee_part_joint(w, e, FTPART_TOPN), v3(0, 0, 0), 0.0F, 0.0F, 0);   // ftCo_800987D0
    melee_grounded_kb_if_landed(w, e);
    return true;
}

static void anim_end_wait(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// ref: ft_081B.c:ft_80084FA8 (friction, or root motion)
static void phys_root_or_friction(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

static void coll_stop_fall(World *w, Entity *e)
{
    // ref: ft_80084104 (stop at edges, else fall)
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

static void coll_run_off_fall(World *w, Entity *e)
{
    // ref: ft_80083F88
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) melee_fall_enter(w, e);
}

// --- the down states (ref: ftCo_DownBound.c, ftCo_Down.c, ftCo_DownStand.c) ---------------------

// ref: ftcommon.c:ftCommon_SetGroundedKnockbackIfLanded
void melee_grounded_kb_if_landed(World *w, Entity *e)
{
    if (e->situation == SM_GROUND && GKB(e) == 0.0F) {
        Vec2 n = e->coll.floor_normal;
        f32 m = CD(w, max_grounded_kb_on_landing);
        GKB(e) = KB(e).x;
        if (GKB(e) > m) GKB(e) = m;
        if (GKB(e) < -m) GKB(e) = -m;
        KB(e).x = n.y * GKB(e);
        KB(e).y = -n.x * GKB(e);
    }
}

// ref: ftCo_DownBound.c:ftCo_80097570 (lying face up: the hip's y axis points up)
static bool hip_up(World *w, Entity *e)
{
    MeleeMtx m;
    melee_joint_mtx(w, e, melee_part_joint(w, e, FTPART_HIPN), &m);
    bool up = m.m[1][1] > 0.0F;   // x2226_b0 (a sideways hip) is Mewtwo/Kirby-specific
    // x2226_b1 (set by ftKp_Init_OnLoad, ftgkoopa.c and ftyoshi.c) turns the answer round
    s32 kind = melee_char(w, e)->base.kind;
    return (kind == MELEE_FT_KOOPA || kind == MELEE_FT_YOSHI) ? !up : up;
}

// ref: ftCo_DownBound.c:ftCo_8009794C / ftCo_80097D40
void melee_downbound_enter(World *w, Entity *e)
{
    if (e->situation == SM_AIR) melee_land_from_air(w, e);
    bool up = hip_up(w, e);
    melee_change_motion(w, e, up ? MS_DOWNBOUNDU : MS_DOWNBOUNDD, MF_SKIP_NAMETAG | MF_KEEP_PART_HIT_STATUS, 0.0F, 1.0F, 0.0F);
    melee_sfx_bound(w, e);   // ftCo_800976A4: the thud, by speed and the floor's material
    // ftCo_800976A4's dust (1031, TopN) and ring (kind 4 0x406 at TopN, the floor's angle: flat here)
    melee_gfx_joint(w, e, 0x407, MEK_POS, melee_part_joint(w, e, FTPART_TOPN), v3(0, 0, 0), 0.0F, 0.0F, 0);
    melee_gfx_joint(w, e, 0x406, MEK_POS_PARAM, melee_part_joint(w, e, FTPART_TOPN), v3(0, 0, 0), 0.0F, 0.0F, 0);
    melee_gfx_quake(w, e, MELEE_QK_LARGE);   // ftCo_800976A4's Camera_RequestQuake(Large)
    IN(e)->since[0] = IN(e)->since[1] = 255;   // x67C, x67D
    H(e)->capture_mask = 0x1FF;
    melee_grounded_kb_if_landed(w, e);
    MV_U8(e, 0x4) = 0;   // mv.co.downspot.x4
}

// ref: ftCo_DownBound.c:ftCo_80097E8C
static void downwait_enter(World *w, Entity *e)
{
    if (e->situation == SM_AIR) melee_land_from_air(w, e);
    s32 msid = (e->sm.id == MS_DOWNBOUNDU || e->sm.id == MS_DOWNSPOTU) ? MS_DOWNWAITU : MS_DOWNWAITD;
    MV_F(e, MV_DOWNWAIT) = CD(w, x424);
    melee_change_motion(w, e, msid, MF_SKIP_MODEL | MF_SKIP_MAT_ANIM | MF_SKIP_NAMETAG | MF_KEEP_PART_HIT_STATUS, 0.0F,
                        1.0F, 0.0F);
    melee_anim_step(w, e);
    H(e)->capture_mask = 1;
}

// ref: ftCo_Down.c:ftCo_Down_CheckInput (roll out of the down states)
static bool down_roll(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    f32 sx;
    bool cst = sm_absf(in->cstick[1][0]) < CD(w, x248) && sm_absf(in->cstick[0][0]) >= CD(w, x248) &&
               melee_atan2f(in->cstick[0][1], sm_absf(in->cstick[0][0])) < CD(w, x20_radians);
    if (cst) sx = in->cstick[0][0];
    else if (sm_absf(LSX(e)) >= CD(w, x248) && melee_atan2f(LSY(e), sm_absf(LSX(e))) < CD(w, x20_radians)) sx = LSX(e);
    else return false;
    bool upw = e->sm.id == MS_DOWNWAITU || e->sm.id == MS_DOWNBOUNDU;
    s32 msid = sx * FACING(e) >= 0.0F ? (upw ? MS_DOWNFOWARDU : MS_DOWNFOWARDD) : (upw ? MS_DOWNBACKU : MS_DOWNBACKD);
    change(w, e, msid, MF_NONE);
    melee_anim_step(w, e);
    melee_grounded_kb_if_landed(w, e);
    return true;
}

// ref: ftCo_Down.c:ftCo_80098400 (the get-up attack)
static bool down_attack(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    bool cst = in->cstick[1][1] < CD(w, x7F4) && in->cstick[0][1] >= CD(w, x7F4);
    if (in->since[0] < CD(w, x24C) || in->since[1] < CD(w, x24C) || cst) {
        s32 msid = (e->sm.id == MS_DOWNBOUNDU || e->sm.id == MS_DOWNWAITU) ? MS_DOWNATTACKU : MS_DOWNATTACKD;
        change(w, e, msid, MF_NONE);
        melee_anim_step(w, e);
        return true;
    }
    return false;
}

static void downbound_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (down_attack(w, e)) return;
    if (down_roll(w, e)) return;
    downwait_enter(w, e);
}

static void downbound_coll(World *w, Entity *e)
{
    // ref: ftCo_DownBound_Coll (ft_80082708 == GA_Ground means it left the floor)
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) melee_fall_enter(w, e);
}

static void downwait_anim(World *w, Entity *e)
{
    MV_F(e, MV_DOWNWAIT) -= 1.0F;
    if (MV_F(e, MV_DOWNWAIT) <= 0.0F) change(w, e, e->sm.id == MS_DOWNWAITU ? MS_DOWNSTANDU : MS_DOWNSTANDD, MF_NONE);
}

// ref: ftCo_DownStand.c:ftCo_800980BC
static bool down_stand(World *w, Entity *e)
{
    if ((LSY(e) >= CD(w, x244) && melee_atan2f(LSY(e), sm_absf(LSX(e))) >= CD(w, x20_radians)) ||
        (IN(e)->pressed & (1u << 31))) {
        change(w, e, e->sm.id == MS_DOWNWAITU ? MS_DOWNSTANDU : MS_DOWNSTANDD, MF_NONE);
        return true;
    }
    return false;
}

static void downwait_interrupt(World *w, Entity *e)
{
    // ref: ftCo_DownWait_IASA: the get-up attack (ftCo_800984D4), a roll, standing
    MeleeInput *in = IN(e);
    bool cst = in->cstick[1][1] < CD(w, x7F4) && in->cstick[0][1] >= CD(w, x7F4);
    if ((in->pressed & ((1u << 8) | (1u << 9))) || cst) {
        change(w, e, e->sm.id == MS_DOWNWAITU ? MS_DOWNATTACKU : MS_DOWNATTACKD, MF_NONE);   // ftCo_8009856C
        melee_anim_step(w, e);
        return;
    }
    if (down_roll(w, e)) return;
    down_stand(w, e);
}

// ref: ftCo_DownAttack.c (the get-up attack: its hitboxes are the subaction's; Wait when it ends, traction only,
// stopping at the floor's edges, ft_80084104)
static void downattack_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

// ref: ftCo_DownDamage.c
static void downdamage_anim(World *w, Entity *e)
{
    MV_F(e, 0) -= 1.0F;
    if (melee_anim_remaining(e)) return;
    if (e->situation == SM_AIR) melee_fall_enter(w, e);
    else if (MV_F(e, 0) <= 0.0F) change(w, e, e->sm.id == MS_DOWNDAMAGEU ? MS_DOWNSTANDU : MS_DOWNSTANDD, MF_NONE);
    else {
        s32 msid = e->sm.id == MS_DOWNDAMAGEU ? MS_DOWNWAITU : MS_DOWNWAITD;
        melee_change_motion(w, e, msid, MF_SKIP_MODEL | MF_SKIP_MAT_ANIM | MF_SKIP_NAMETAG | MF_KEEP_PART_HIT_STATUS, 0.0F,
                            1.0F, 0.0F);
        melee_anim_step(w, e);
        H(e)->capture_mask = 1;
    }
}

// ref: ftCo_DownDamage_Coll. The hit lifts the fighter (ftCo_8008DCE0 puts it in the air with its knockback; DownDamage's
// physics is Damage's, gravity included) and it lands back in the same state (ftCommon_8007D7FC). In the air a wall it is
// pushed into is the wall tech or a bounce (ftCo_800C1D38, ftCo_800C17CC); on the ground it falls off an edge
// (ftCo_8008FC94). The ground's wall bounce (ftCo_800C7CA0: DownReflect) is not simulated (melee.down.reflect).
static void downdamage_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) melee_to_air(e);
        return;
    }
    if (melee_env_air(w, e, melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true)) {   // ft_80081DD4
        melee_land_from_air(w, e);
        return;
    }
    if (!(melee_ext(e)->env_flags & (MELEE_COLLIDE_RWALL_HUG | MELEE_COLLIDE_LWALL_HUG))) return;
    if (melee_passive_wall(w, e)) return;
    if (reflect_wall(w, e)) return;
    reflect_ceil(w, e);
}

// --- Rebound (ref: ftCo_Rebound.c) --------------------------------------------------------------

void melee_rebound_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    change(w, e, MS_REBOUNDSTOP, MF_NONE);
    f32 r = h->rebound;
    MV_F(e, MV_REBOUND_SPEED) = (ATTR(w, e, clank_animation_length) + 0.1F) / r;
    MV_F(e, MV_REBOUND_X0) = -h->clank_dir * (r * CD(w, x3D8) + CD(w, x3DC));
    // ftCommon_800804A0: ground_accel_2, scaled by the floor's traction
    f32 v = MV_F(e, MV_REBOUND_X0), fm = melee_env_friction_mul(w, e);
    if (fm < 1.0F) v *= fm;
    e->kin.ch[KIN_GAME2].y = v;
}

static void reboundstop_anim(World *w, Entity *e)
{
    melee_change_motion(w, e, MS_REBOUND, MF_NONE, 0.0F, MV_F(e, MV_REBOUND_SPEED), 0.0F);
}

static void rebound_phys(World *w, Entity *e)
{
    if (MV_F(e, MV_REBOUND_X0) != 0.0F) MV_F(e, MV_REBOUND_X0) = 0.0F;
    else melee_phys_ground_friction(w, e);
}

// --- the blast zones (ref: ft/ft_0D31.c) ---------------------------------------------------------

static void dead_common(World *w, Entity *e)
{
    // ref: ftCo_800D331C: release grabs, stop every velocity (ftCommon_8007E2FC)
    MeleeHit *h = H(e);
    if (h->victim >= 0) {
        Entity *v = &w->entities[h->victim];
        melee_catch_release(w, h->holding ? e : v, h->holding ? v : e);
        // ftCo_800DD100: the one it held (or held it) goes on: Wait, or Fall when the release left it in the air
        if (v->game == e->game) {
            if (v->situation == SM_AIR) melee_fall_enter(w, v);
            else melee_wait_enter(w, v, 0.0F);
        }
    }
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->on_ko) sp->on_ko(w, e);   // fp->death2_cb
    melee_stop_velocities(e);
    melee_held_on_dead(w, e);   // Item_8026A8EC(fp->item_gobj)
    melee_flower_dead(w, e);    // Item_8026A8EC(fp->x1980)
}

static void dead_flags(Entity *e)
{
    MeleeHit *h = H(e);
    h->dead = 1;   // x2219_b1: no collisions of any kind from here on
}

// ref: ftCo_800D34E0: the KO's bookkeeping. Of it the sim keeps the player's stale-move table's
// reset (plStale_ResetStaleMoveTableForPlayer, on any of its fighters' KOs); stocks and scores are the
// match rules'. A KO of a player's second fighter (Nana) costs no stock, but Melee counts it for the
// attacker (Player_UpdateKOsBySlot): sim_rules_body_ko.
static void dead_counted(World *w, Entity *e)
{
    StaleQueue *q = melee_stale_queue(w, e);
    memset(q, 0, sizeof *q);
    if (!player_is_active(w, e)) sim_rules_body_ko(w, e);
}

// ref: ft_0D31.c:enterDead (ftCo_800D3680, 800D3950, 800D3BC8, 800D3E40) with processDeath's
// sounds: the fighter's sounds stop (ft_80088C5C), its two KO voices (FtSFX.x4 then x8, the second
// cutting the first: ftCo_800D38B8 is the voice track's), then the blast zone's own sound.
static void dead_enter(World *w, Entity *e, s32 msid)
{
    dead_common(w, e);
    MV_I(e, MV_DEAD_TIMER) = CD(w, x500);
    change(w, e, msid, MF_NONE);
    dead_flags(e);
    dead_counted(w, e);
    melee_gfx_quake(w, e, MELEE_QK_LARGE);   // ft_0D31.c processDeath: Camera_RequestQuake(Large)
    melee_sfx_stop(w, e, 0, MSTOP_ALL);
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x4), 0x7F, 0x40, MSFX_TR_VOICE);
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x8), 0x7F, 0x40, MSFX_TR_VOICE);
    melee_sfx_play(w, e, msid == MS_DEADLEFT ? 0x88 : msid == MS_DEADRIGHT ? 0x89 : 0x61, 0x7F, 0x40);
    // ft_0D31.c spawnDeadEffect: the blast at the fighter, the other axis clamped to the blast zone,
    // turned toward the stage; scale ftCommonData x4F4, the colours by the player's colour index
    if (melee_gfx_live(w) && melee_stage_has_blast(w)) {
        MeleeStageInfo si = melee_stage_info(w);
        Vec3 p = e->posture.pos;
        f32 ang = 0.0F;
        if (msid == MS_DEADLEFT || msid == MS_DEADRIGHT) {
            ang = msid == MS_DEADLEFT ? -1.5707964F : 1.5707964F;
            if (p.y > si.blast_top) p.y = si.blast_top;
            if (p.y < si.blast_bottom) p.y = si.blast_bottom;
        } else {
            ang = msid == MS_DEADDOWN ? 0.0F : 3.1415927F;
            if (p.x > si.blast_right) p.x = si.blast_right;
            if (p.x < si.blast_left) p.x = si.blast_left;
        }
        s32 port = e->fighter.port;
        melee_gfx_ko(w, e, 0x42B, p, ang, CD(w, x4F4), (u32)(port >= 0 && port < 4 ? port : 4));
    }
}

// The top KOs' state. The game's timer and phase (mv+0x40, +0x44), its ice flag (x68), its lerp's position and
// step (x4C, the walk vars' middle and slow anim frames), the camera-space place (x50) and the move (x5C): kept
// at 0x30, 0x34, 0x38 and 0x00 .. 0x20 of our 64-byte vars (see MV_DEAD_TIMER above).
enum { MV_DEAD_T = 0x00, MV_DEAD_STEP = 0x04, MV_DEAD_X50 = 0x08, MV_DEAD_X5C = 0x14 };
_Static_assert(MV_DEAD_X5C + 12 <= MV_DEAD_TIMER, "the screen KO's vars stay below the timer");
#define MV_V3(e, off, i) MV_F(e, (off) + 4 * (i))

// ref: ftCo_800D40B8 (DeadUpStar) / ftCo_800D41C4 (DeadUpStarIce, a frozen fighter: the ice block again)
static void deadupstar_enter(World *w, Entity *e, bool ice)
{
    dead_common(w, e);
    MV_I(e, MV_DEAD_TIMER) = CD(w, x504);
    MV_I(e, MV_DEAD_PHASE) = 0;
    change(w, e, ice ? MS_DEADUPSTARICE : MS_DEADUPSTAR, MF_NONE);
    dead_flags(e);
    // the sounds stop (ft_80088C5C), the star KO's voice (FtSFX.xC)
    melee_sfx_stop(w, e, 0, MSTOP_ALL);
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0xC), 0x7F, 0x40, MSFX_TR_VOICE);
    if (ice) melee_ice_block_gfx(w, e);   // ftCo_80090AC0
    MV_I(e, MV_DEAD_X68) = ice ? 1 : 0;
}

// ref: ftCo_800D4580 (ftCo_800D4780: DeadUpFall, ftCo_800D47B8: DeadUpFallIce): the screen KO. The fighter is drawn
// in the camera's space at x50 (x2220_b7: ftDrawCommon_80080E18 writes the camera's inverse view times x50 back to
// cur_pos), from fall_common.x538; its colour animation 0x2B.
static void deadupfall_enter(World *w, Entity *e, bool ice)
{
    const u8 *fc = melee_common(w) + 0x520;   // fall_common
    dead_common(w, e);
    MV_I(e, MV_DEAD_TIMER) = be_s32(fc + 0x4);   // x524
    MV_I(e, MV_DEAD_PHASE) = 0;
    for (int i = 0; i < 3; i++) {
        MV_V3(e, MV_DEAD_X50, i) = be_f32(fc + 0x18 + 4 * i);   // x538
        MV_V3(e, MV_DEAD_X5C, i) = 0.0F;
    }
    MV_F(e, MV_DEAD_T) = MV_F(e, MV_DEAD_STEP) = 0.0F;
    change(w, e, ice ? MS_DEADUPFALLICE : MS_DEADUPFALL, MF_NONE);
    dead_flags(e);
    melee_sfx_stop(w, e, 0, MSTOP_ALL);   // ft_80088C5C
    melee_gfx_colanim(w, e, 0x2B, 0);     // ftCo_800BFFD0(fp, 0x2B, 0)
    if (ice) melee_ice_block_gfx(w, e);
    MV_I(e, MV_DEAD_X68) = ice ? 1 : 0;
}

// ref: ftCo_800D481C: the fighter hits the camera (DeadUpFallHitCamera, ...Flat for a flat fighter, ...Ice): the
// quake and a voice from FtSFX.x20. (The rumble and the coin mode's coins aren't simulated.)
static void deadupfall_hit_camera(World *w, Entity *e, s32 msid)
{
    s32 keep[6];
    memcpy(keep, &e->sm.vars[MV_DEAD_TIMER], sizeof keep);   // (the motion change keeps the KO's vars: the game's are past
    f32 keepv[8];                                             //  what Fighter_ChangeMotionState clears)
    memcpy(keepv, &e->sm.vars[0], sizeof keepv);
    change(w, e, msid, MF_NONE);
    memcpy(&e->sm.vars[MV_DEAD_TIMER], keep, sizeof keep);
    memcpy(&e->sm.vars[0], keepv, sizeof keepv);
    dead_flags(e);
    melee_gfx_quake(w, e, MELEE_QK_LARGE);
    melee_sfx_play_random(w, e, melee_sfx_array(w, e, 0x20));   // ft_800889F4(fp, FtSFX.x20)
}

// ref: ftCo_800D3158. `force`: the stock rules counted a KO the game's own test doesn't see (their
// box test is inclusive, and above the top line they don't ask for the game's ground or upward
// speed condition): enter the Dead state the position points to anyway.
static void dead_check(World *w, Entity *e, bool force)
{
    MeleeHit *h = H(e);
    if (h->dead || w->rules.lap) return;   // (the victory lap: nobody is KO'd, sm_world.h MatchRules.lap)
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->boss) return;   // ftCo_800D3158: x222A_b1
    if (h->no_blast && !force) return;   // x2219_b2 (Kirby's up throw)
    const Stage *st = world_stage(w);
    if (!st || !melee_stage_has_blast(w)) return;
    MeleeStageInfo si = melee_stage_info(w);
    Vec3 p = e->posture.pos;
    if (p.x > si.blast_right) dead_enter(w, e, MS_DEADRIGHT);
    else if (p.x < si.blast_left) dead_enter(w, e, MS_DEADLEFT);
    else if (p.y > si.blast_top && (e->situation == SM_GROUND || h->top_ko || KB(e).y > CD(w, x4F0) || force)) {
        // the screen KO when HSD_Randi(100) + 1 is at most fall_common.x520 (16) and the camera isn't the free one
        // (Camera_8003010C: the match camera never is); a frozen fighter's (DamageIce) are the ice variants
        s32 r = (s32)rng_gameplay(w, entity_index(w, e), "dead_up", 100) + 1;
        const u8 *fc = melee_common(w) + 0x520;
        bool ice = e->sm.id == MS_DAMAGEICE;
        if (be_s32(fc) >= r) deadupfall_enter(w, e, ice);
        else deadupstar_enter(w, e, ice);
    } else if (p.y < si.blast_bottom || force) {
        dead_enter(w, e, MS_DEADDOWN);
    }
}

void melee_dead_check(World *w, Entity *e) { dead_check(w, e, false); }
void melee_dead_force(World *w, Entity *e) { dead_check(w, e, true); }

static void dead_anim(World *w, Entity *e)
{
    if (MV_I(e, MV_DEAD_TIMER)) MV_I(e, MV_DEAD_TIMER)--;
    if (!MV_I(e, MV_DEAD_TIMER)) melee_rebirth(w, e);
}

// ref: ft_0D31.c:ftCo_DeadUpStar_Anim (the frozen fighter's spin about XRotN, x68, is the pose's: not simulated)
static void deadupstar_anim(World *w, Entity *e)
{
    const u8 *d = melee_common(w) + 0x504;
    if (MV_I(e, MV_DEAD_TIMER) != 0) MV_I(e, MV_DEAD_TIMER)--;
    if (MV_I(e, MV_DEAD_TIMER) != 0) return;
    switch (MV_I(e, MV_DEAD_PHASE)) {
    case 0: {
        MeleeStageInfo si = melee_stage_info(w);
        f32 frames = (f32)be_s32(d + 4);
        SELF(e).y = (be_f32(d + 16) * si.cam_top - e->posture.pos.y) / frames;
        SELF(e).z = be_f32(d + 12) / frames;
        MV_I(e, MV_DEAD_TIMER) = be_s32(d + 4);
        MV_I(e, MV_DEAD_PHASE) = 1;
        return;
    }
    case 1:
        melee_stop_velocities(e);
        if (MV_I(e, MV_DEAD_X68)) melee_gfx_kill(w, e);   // ftCommon_8007DB24: the ice block goes
        melee_ext(e)->invisible = 1;                        // fp->invisible
        melee_sfx_stop(w, e, 0, MSTOP_ALL);           // ft_80088C5C
        melee_sfx_play(w, e, 0x83, 0x7F, 0x40);       // the star's twinkle
        melee_gfx_joint(w, e, 0x42D, MEK_WORLD, -1, e->posture.pos, 0.0F, 0.0F, 0);   // efAsync kind 2, 0x42D
        dead_counted(w, e);
        MV_I(e, MV_DEAD_TIMER) = be_s32(d + 8);
        MV_I(e, MV_DEAD_PHASE) = 2;
        return;
    case 2:
        melee_rebirth(w, e);
        return;
    default:
        return;
    }
}

// ref: ft_0D31.c:ftCo_DeadUpFall_Anim: 0, a tick; 1, the flight at the camera (x528 ticks); 2, the hit on it (x52C);
// 3, the slide down it (x530: the speed x550 / x55C, falling at x554 to x558); 4, gone (x534), then the revival.
// The frozen fighter's spin (x560 about XRotN) is the pose's: not simulated.
static void deadupfall_anim(World *w, Entity *e)
{
    const u8 *fc = melee_common(w) + 0x520;
    if (MV_I(e, MV_DEAD_PHASE) == 1) MV_F(e, MV_DEAD_T) += MV_F(e, MV_DEAD_STEP);
    if (MV_I(e, MV_DEAD_TIMER) != 0) MV_I(e, MV_DEAD_TIMER)--;
    if (MV_I(e, MV_DEAD_TIMER) != 0) return;
    switch (MV_I(e, MV_DEAD_PHASE)) {
    case 0:
        MV_F(e, MV_DEAD_STEP) = 1.0F / (f32)be_s32(fc + 0x8);   // x528
        MV_F(e, MV_DEAD_T) = MV_F(e, MV_DEAD_STEP);
        MV_I(e, MV_DEAD_TIMER) = be_s32(fc + 0x8);
        MV_I(e, MV_DEAD_PHASE) = 1;
        return;
    case 1:
        // (a flat fighter, x34_scale.z != 1: Mr. Game & Watch, hits it flat)
        deadupfall_hit_camera(w, e, MV_I(e, MV_DEAD_X68) ? MS_DEADUPFALLHITCAMERAICE
                                    : melee_char(w, e)->base.kind == MELEE_FT_GAMEWATCH ? MS_DEADUPFALLHITCAMERAFLAT
                                                                                      : MS_DEADUPFALLHITCAMERA);
        if (MV_I(e, MV_DEAD_X68)) melee_ice_block_gfx(w, e);   // ftCo_80090AC0
        MV_I(e, MV_DEAD_TIMER) = be_s32(fc + 0xC);   // x52C
        MV_I(e, MV_DEAD_PHASE) = 2;
        return;
    case 2:
        SELF(e).y = be_f32(fc + 0x30);   // x550
        SELF(e).z = be_f32(fc + 0x3C);   // x55C
        MV_I(e, MV_DEAD_TIMER) = be_s32(fc + 0x10);   // x530
        MV_I(e, MV_DEAD_PHASE) = 3;
        return;
    case 3:
        melee_stop_velocities(e);
        if (MV_I(e, MV_DEAD_X68)) melee_gfx_kill(w, e);
        melee_ext(e)->invisible = 1;
        dead_counted(w, e);
        melee_sfx_stop(w, e, 0, MSTOP_ALL);
        melee_sfx_play(w, e, 0x61, 0x7F, 0x40);   // the bottom blast's sound
        melee_gfx_quake(w, e, MELEE_QK_LARGE);
        MV_I(e, MV_DEAD_TIMER) = be_s32(fc + 0x14);   // x534
        MV_I(e, MV_DEAD_PHASE) = 4;
        return;
    case 4:
        melee_rebirth(w, e);
        return;
    default:
        return;
    }
}

// ref: ft_0D31.c:ftCo_DeadUpFall_Phys: the place in the camera's space. 1: the lerp from x538 to x544; 3: the fall
// (ftCommon_Fall at x554 / x558) and the speed added to x50 through x5C. The hit's stop of the speed below the
// camera's bottom (fn_800D4DD4, accessory4) reads cur_pos, the camera's place in the game; the sim's stays at the KO
// (divergence melee.dead.screen-ko-place), so it never stops it.
static void deadupfall_phys(World *w, Entity *e)
{
    const u8 *fc = melee_common(w) + 0x520;
    switch (MV_I(e, MV_DEAD_PHASE)) {
    case 1: {
        f32 t = MV_F(e, MV_DEAD_T);
        for (int i = 0; i < 3; i++) {
            f32 a = be_f32(fc + 0x18 + 4 * i), b = be_f32(fc + 0x24 + 4 * i);
            MV_V3(e, MV_DEAD_X50, i) = a + (b - a) * t;   // lbVector_Lerp
        }
        break;
    }
    case 3: {
        SELF(e).y -= be_f32(fc + 0x34);   // ftCommon_Fall (x554, x558)
        if (SELF(e).y < -be_f32(fc + 0x38)) SELF(e).y = -be_f32(fc + 0x38);
        Vec3 sv = SELF(e);
        MV_V3(e, MV_DEAD_X5C, 0) += sv.x, MV_V3(e, MV_DEAD_X5C, 1) += sv.y, MV_V3(e, MV_DEAD_X5C, 2) += sv.z;
        for (int i = 0; i < 3; i++) {
            MV_V3(e, MV_DEAD_X50, i) += MV_V3(e, MV_DEAD_X5C, i);
            MV_V3(e, MV_DEAD_X5C, i) = 0.0F;
        }
        if (e->posture.pos.y < melee_stage_info(w).cam_bottom) melee_stop_velocities(e);   // fn_800D4DD4
        break;
    }
    default:
        break;
    }
}

bool melee_dead_up_fall_view(const Entity *e, Vec3 *cam_pos)
{
    if (!e || e->game != SM_GAME_MELEE || e->kind != SM_KIND_FIGHTER) return false;
    s32 s = e->sm.id;
    if (!(s == MS_DEADUPFALL || s == MS_DEADUPFALLHITCAMERA || s == MS_DEADUPFALLHITCAMERAFLAT || s == MS_DEADUPFALLICE ||
          s == MS_DEADUPFALLHITCAMERAICE))
        return false;
    if (cam_pos) *cam_pos = v3(MV_V3(e, MV_DEAD_X50, 0), MV_V3(e, MV_DEAD_X50, 1), MV_V3(e, MV_DEAD_X50, 2));
    return true;
}

// --- the table's entries (the states this file owns) ---------------------------------------------
#define S(id, name, sm, mv, upd, intr, phys, map) [id] = { { name, id, -1, upd, intr, phys, map }, sm, mv }
static const MeleeStateDef kDamageStates2[] = {
    S(0, "DeadDown", -1, 1, dead_anim, NULL, NULL, NULL),
    S(1, "DeadLeft", -1, 1, dead_anim, NULL, NULL, NULL),
    S(2, "DeadRight", -1, 1, dead_anim, NULL, NULL, NULL),
    S(3, "DeadUp", -1, 1, dead_anim, NULL, NULL, NULL),
    S(4, "DeadUpStar", 29, 1, deadupstar_anim, NULL, NULL, NULL),
    S(5, "DeadUpStarIce", -1, 1, deadupstar_anim, NULL, NULL, NULL),
    S(6, "DeadUpFall", 29, 1, deadupfall_anim, NULL, deadupfall_phys, NULL),
    S(7, "DeadUpFallHitCamera", 0, 1, deadupfall_anim, NULL, deadupfall_phys, NULL),
    S(8, "DeadUpFallHitCameraFlat", 1, 1, deadupfall_anim, NULL, deadupfall_phys, NULL),
    S(9, "DeadUpFallIce", -1, 1, deadupfall_anim, NULL, deadupfall_phys, NULL),
    S(10, "DeadUpFallHitCameraIce", -1, 1, deadupfall_anim, NULL, deadupfall_phys, NULL),
};
#undef S

const MeleeStateDef *melee_damage_state_def(s32 msid)
{
#define D(id, name, sm, upd, intr, phys, map)                                                                        \
    case id: {                                                                                                     \
        static const MeleeStateDef s = { { name, id, -1, upd, intr, phys, map }, sm, 1 };                          \
        return &s;                                                                                                 \
    }
#define DA(id, name, sm, move)                                                                                        \
    case id: {                                                                                                     \
        static const MeleeStateDef s = { { name, id, -1, downattack_anim, NULL, melee_phys_ground_friction,         \
                                           coll_stop_fall }, sm, move };                                            \
        return &s;                                                                                                 \
    }
    switch (msid) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 9: case 10: return &kDamageStates2[msid];
    D(MS_DAMAGEFALL, "DamageFall", 29, NULL, damagefall_interrupt, melee_phys_air, damagefall_coll)
    D(75, "DamageHi1", 165, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(76, "DamageHi2", 166, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(77, "DamageHi3", 167, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(78, "DamageN1", 168, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(79, "DamageN2", 169, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(80, "DamageN3", 170, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(81, "DamageLw1", 171, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(82, "DamageLw2", 172, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(83, "DamageLw3", 173, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(84, "DamageAir1", 174, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(85, "DamageAir2", 175, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(86, "DamageAir3", 176, damage_anim, damage_interrupt, damage_phys, damage_coll)
    D(87, "DamageFlyHi", 177, fly_anim, fly_interrupt, fly_phys, fly_coll)
    D(88, "DamageFlyN", 178, fly_anim, fly_interrupt, fly_phys, fly_coll)
    D(89, "DamageFlyLw", 179, fly_anim, fly_interrupt, fly_phys, fly_coll)
    D(90, "DamageFlyTop", 180, fly_anim, fly_interrupt, fly_phys, fly_coll)
    D(91, "DamageFlyRoll", 181, flyroll_anim, fly_interrupt, fly_phys, fly_coll)
    D(MS_FLYREFLECTWALL, "FlyReflectWall", 212, reflect_anim, fly_interrupt, melee_phys_air, reflect_coll)   // ftCo_SM_WallDamage
    D(MS_FLYREFLECTCEIL, "FlyReflectCeil", 214, reflect_anim, fly_interrupt, melee_phys_air, reflect_coll)   // ftCo_SM_StopCeil
    D(MS_DOWNBOUNDU, "DownBoundU", 183, downbound_anim, NULL, melee_phys_ground_friction, downbound_coll)
    D(MS_DOWNWAITU, "DownWaitU", 184, downwait_anim, downwait_interrupt, melee_phys_ground_friction, coll_run_off_fall)
    D(MS_DOWNDAMAGEU, "DownDamageU", 185, downdamage_anim, NULL, damage_phys, downdamage_coll)
    D(MS_DOWNSTANDU, "DownStandU", 186, anim_end_wait, NULL, melee_phys_ground_friction, coll_run_off_fall)
    DA(MS_DOWNATTACKU, "DownAttackU", 187, MOVE_DOWNATTACKU)   // ftCo_MS_DownAttackU: FtMoveId_DownAttackU
    D(MS_DOWNFOWARDU, "DownFowardU", 188, anim_end_wait, NULL, phys_root_or_friction, coll_stop_fall)
    D(MS_DOWNBACKU, "DownBackU", 189, anim_end_wait, NULL, phys_root_or_friction, coll_stop_fall)
    D(MS_DOWNBOUNDD, "DownBoundD", 191, downbound_anim, NULL, melee_phys_ground_friction, downbound_coll)
    D(MS_DOWNWAITD, "DownWaitD", 192, downwait_anim, downwait_interrupt, melee_phys_ground_friction, coll_run_off_fall)
    D(MS_DOWNDAMAGED, "DownDamageD", 193, downdamage_anim, NULL, damage_phys, downdamage_coll)
    D(MS_DOWNSTANDD, "DownStandD", 194, anim_end_wait, NULL, melee_phys_ground_friction, coll_run_off_fall)
    DA(MS_DOWNATTACKD, "DownAttackD", 195, MOVE_DOWNATTACKD)
    D(MS_DOWNFOWARDD, "DownFowardD", 196, anim_end_wait, NULL, phys_root_or_friction, coll_stop_fall)
    D(MS_DOWNBACKD, "DownBackD", 197, anim_end_wait, NULL, phys_root_or_friction, coll_stop_fall)
    D(MS_PASSIVE, "Passive", 199, anim_end_wait, NULL, melee_phys_ground_friction, coll_run_off_fall)
    D(MS_PASSIVESTANDF, "PassiveStandF", 200, anim_end_wait, NULL, phys_root_or_friction, coll_stop_fall)
    D(MS_PASSIVESTANDB, "PassiveStandB", 201, anim_end_wait, NULL, phys_root_or_friction, coll_stop_fall)
    D(MS_REBOUNDSTOP, "ReboundStop", -1, reboundstop_anim, NULL, NULL, NULL)
    D(MS_REBOUND, "Rebound", 45, anim_end_wait, NULL, rebound_phys, coll_run_off_fall)
    default:
        return NULL;
    }
#undef DA
#undef D
}

// GameModule.ko_predict (sm_kopredict.h): the victim's hit, flown forward on the scratch sim with every pad neutral (DI, SDI and the tech
// are the player's: left out). The hitstun is the game's own counter (ftCo_8008F744, MV_DMG_HITSTUN): when it ends the fighter acts again
// (DamageFall), so a KO after it is no sure one. A flight that touches the stage (wall or ceiling reflect, a landing, the tech's floor)
// is no sure KO either (sm_kopredict.h). Melee's star KO and screen KO are both the dead status at the top blast line, at the same tick
// as the sim's stock rules take it. A throw is predicted once its launch has set the hitstun.
static s32 ko_stun_left(const World *w, const Entity *e)
{
    (void)w;
    return e->fighter.hitstun;
}

s32 melee_ko_predict(const World *w, const Entity *e)
{
    static const SimKoRules rules = { ko_stun_left, 100 };
    if (e->kind != SM_KIND_FIGHTER) return -1;
    return sim_ko_flight(w, e, sim_ko_stop(w, e), &rules);
}
