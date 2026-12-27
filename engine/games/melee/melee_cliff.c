// melee_cliff.c — Melee's ledge (DESIGN §5 step 2): catching a ledge, hanging from it and every
// ledge option (ref: melee src/melee/ft/ftcliffcommon.c, kinds/ftCommon/ftCo_Cliff*.c).
//
// The probe that finds a ledge is part of every ledge-grabbing air move (melee_env.c
// melee_env_ledge, mpcoll.c:mpColl_80044164); a state's collision callback then calls
// melee_cliff_catch, as the game's call ftCliffCommon_80081298 after its air move.
//
// Hanging and the options that start from the ledge place the fighter from the ledge's corner by
// the animation's TransN (Fighter.x68C_transNPos): x = corner + TransN.z along the facing,
// y = corner + TransN.y. The climbs, the ledge attack and the ledge roll become grounded on the
// ledge's floor once TransN has come up over it (ftCo_CliffClimb_Phys).
//
// A fighter holding a ledge keeps x221D_b7 (MeleeExt.cliff_hold) and the ledge in its motion vars
// (mv.co.cliff.ledge_id): another fighter can't catch a ledge connected to one it holds while facing
// the same way (ft_081B.c:ft_80082E3C). No trumping in Melee.
#include <stdio.h>

#include "sm_param.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define PAD_A (1u << 8)
#define PAD_B (1u << 9)
#define PAD_R (1u << 5)
#define PAD_L (1u << 6)
#define AF_TRANSN (1u << 31)

// mv.co.cliff (ref: ftCommon/types.h): the ledge, the hang timer, the stick-released flag;
// mv.co.cliffjump.x0 overlays the ledge id.
enum { MV_CLIFF_LEDGE = 0x0, MV_CLIFF_TIMER = 0x4, MV_CLIFF_READY = 0x8, MV_CLIFFJUMP_STARTED = 0x0 };
// ftCo_SM_Cliff* (submotions)
enum {
    SM_CLIFFCATCH = 216, SM_CLIFFWAIT = 217, SM_CLIFFCLIMBSLOW = 219, SM_CLIFFCLIMBQUICK = 220,
    SM_CLIFFATTACKSLOW = 221, SM_CLIFFATTACKQUICK = 222, SM_CLIFFESCAPESLOW = 223, SM_CLIFFESCAPEQUICK = 224,
    SM_CLIFFJUMPSLOW1 = 225, SM_CLIFFJUMPSLOW2 = 226, SM_CLIFFJUMPQUICK1 = 227, SM_CLIFFJUMPQUICK2 = 228,
};
// FtMoveId_CliffAttackSlow / Quick (the ledge attacks stale on their own)
enum { MOVE_CLIFFATTACKSLOW = 61, MOVE_CLIFFATTACKQUICK = 62 };
#define CAPTURE_NONE 511   // x1A6A: no grab can take a fighter on a ledge (ftCommon_8007E2F4(fp, 511))
#define CAPTURE_CLIFF 32   // the ledge options' (ftCo_Cliff_EnterState)
#define ECB_CLIFF 0xA      // mpColl_80048160: mpColl_LoadECB_inline(coll, 0xA)

static void change(World *w, Entity *e, s32 msid, u32 flags) { melee_change_motion(w, e, msid, flags, 0.0F, 1.0F, 0.0F); }

static bool slow(World *w, const Entity *e) { return e->fighter.percent >= (f32)CD(w, x488); }

// ref: mplib.c:mpLib_80054ED8 (the ledge's line still exists and is enabled)
static bool ledge_ok(const World *w, s32 line)
{
    const Stage *st = world_stage(w);
    if (!st || line < 0 || line >= st->nlines) return false;
    Stage v = world_stage_view(w);
    return stage_line_on(&v, line);
}

// ref: ftcliffcommon.c:ftCo_CliffCatch_Phys — hang from the ledge's corner by TransN; Fall if the
// ledge is gone.
static void cliff_place(World *w, Entity *e)
{
    s32 l = MV_I(e, MV_CLIFF_LEDGE);
    if (!ledge_ok(w, l)) {
        melee_fall_enter(w, e);
        return;
    }
    Vec2 c = melee_env_ledge_corner(w, l, e->posture.facing);
    e->posture.pos.x = X(e)->transn_pos.z * FACING(e) + c.x;
    e->posture.pos.y = c.y + X(e)->transn_pos.y;
}

// ref: ft_081B.c:ft_800821DC — the air move of a fighter on the ledge: narrow ECB, no ledges
static bool cliff_air(World *w, Entity *e) { return melee_env_air_ecb(w, e, 0, true, ECB_CLIFF); }

// ref: ftCo_StopCeil.c:ftCo_8009EF68 — a ceiling hug goes to StopCeil (not simulated)
static bool stop_ceil(World *w, Entity *e)
{
    if (!(X(e)->env_flags & MELEE_COLLIDE_CEIL_HUG)) return false;
    if (sim_warn_once(w, MELEE_WARN_STATE | 214u)) fprintf(stderr, "melee: StopCeil (a ceiling hug off a ledge) not implemented\n");
    return false;
}

// --- the catch ----------------------------------------------------------------------------------

// Does fighter o hold a ledge connected to one e found, facing the same way?
static bool holds_wanted(World *w, Entity *e, const Entity *o)
{
    const Stage *st = world_stage(w);
    Stage view = st ? world_stage_view(w) : (Stage){ 0 };
    MeleeExt *x = X(e);
    s32 held = MV_I(o, MV_CLIFF_LEDGE);
    for (int side = 0; side < 2; side++) {
        s32 want = side == 0 ? x->ledge_left : x->ledge_right;
        bool facing_ok = side == 0 ? o->posture.facing > 0 : o->posture.facing < 0;
        u32 bit = side == 0 ? MELEE_COLLIDE_LLEDGE_GRAB : MELEE_COLLIDE_RLEDGE_GRAB;
        if (!facing_ok || !(x->env_flags & bit) || !st || held < 0 || held >= st->nlines) continue;
        if (held == want) return true;
        for (int dir = 0; dir < 2; dir++) {   // along the chain both ways, while the lines are floors
            s32 l = held;
            for (s32 guard = 0; guard < st->nlines; guard++) {
                l = melee_line_link(w, &view, l, dir == 0);
                if (l < 0 || st->lines[l].kind != SM_LINE_FLOOR) break;
                if (l == want) return true;
            }
        }
    }
    return false;
}

// ref: ft_081B.c:ft_80082E3C — another fighter holding a ledge connected to the one found, facing
// the same way (mplib.c:mpLinesConnected: the same floor chain). A holder that caught it on this same
// frame doesn't count when the tiebreak rule draws the ledge for e (sm_ledge_tie): it is left in
// *tie, for the catch to let go of it.
static bool ledge_taken(World *w, Entity *e, s32 *tie)
{
    *tie = -1;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || !entity_peer(o, e) || !melee_cext(o)->cliff_hold) continue;
        if (!holds_wanted(w, e, o)) continue;
        if (!sm_ledge_tie(w, o, e)) return true;
        *tie = i;
    }
    // another game's fighter on it (the shared holder query): exclusive, as for Melee's own
    const MeleeExt *x = X(e);
    s32 dir = (x->env_flags & MELEE_COLLIDE_LLEDGE_GRAB) ? 1 : -1;   // the side melee_cliff_catch_enter takes
    return xg_ledge_taken(w, e, dir > 0 ? x->ledge_left : x->ledge_right, dir);
}

// The regrab lockout: x ledge_cooldown, or rule.ledge.regrab_frames when a pack sets it (research/rules/knobs.md)
static s32 ledge_cooldown(const World *w) { return sm_rule_i(SM_P_RULE_LEDGE_REGRAB_FRAMES, SM_PARAM_GAME_MELEE, (u32)w->tick, (s32)CD(w, ledge_cooldown)); }

// XgRules.ledge_release: another game's catch took the ledge (xgame.ledge_trump TRUMP): Melee has no
// trumped state, so it lets go as it does when a same-frame catch is drawn against it: Fall, with its
// regrab lockout.
void melee_ledge_release(World *w, Entity *e)
{
    if (e->game != SM_GAME_MELEE || !melee_cext(e)->cliff_hold) return;
    X(e)->ledge_cooldown = ledge_cooldown(w);
    melee_fall_enter(w, e);
}

s32 melee_ledge_held(const World *w, const Entity *e, s32 *facing)
{
    (void)w;
    if (e->game != SM_GAME_MELEE || !melee_cext(e)->cliff_hold) return -1;
    *facing = e->posture.facing;
    return MV_I((Entity *)e, MV_CLIFF_LEDGE);
}

// ref: ft_80082E3C == NULL negated — another fighter holds the ledge the fighter's probe found
bool melee_cliff_ledge_taken(World *w, Entity *e)
{
    s32 tie;
    return ledge_taken(w, e, &tie);
}

bool melee_cliff_catch(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (LSY(e) <= -CD(w, x480)) return false;   // holding down lets the ledge go by
    if (!(x->env_flags & (MELEE_COLLIDE_LLEDGE_GRAB | MELEE_COLLIDE_RLEDGE_GRAB))) return false;
    s32 tie;
    if (ledge_taken(w, e, &tie)) return false;
    if (tie >= 0) {   // it lost a same-frame catch in the draw: it lets go, as from CliffWait (stick_option)
        Entity *o = &w->entities[tie];
        X(o)->ledge_cooldown = ledge_cooldown(w);
        melee_fall_enter(w, o);
    }
    melee_cliff_catch_enter(w, e);
    return true;
}

void melee_cliff_catch_enter(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    s32 dir = (x->env_flags & MELEE_COLLIDE_LLEDGE_GRAB) ? 1 : -1;
    if (e->posture.facing != dir) e->posture.facing = -e->posture.facing;
    melee_to_air(e);                  // ftCommon_8007D5D4
    change(w, e, MS_CLIFFCATCH, MF_NONE);
    melee_anim_step(w, e);            // ftAnim_8006EBA4
    melee_to_air(e);
    melee_stop_velocities(e);         // ftCommon_8007E2FC
    x->cliff_hold = 1;
    MV_I(e, MV_CLIFF_LEDGE) = e->posture.facing > 0 ? x->ledge_left : x->ledge_right;
    cliff_place(w, e);
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x28), 127, 64, MSFX_TR_VOICE);   // the catch's voice (FtSFX.x28)
    melee_sfx_play(w, e, 4, 127, 64);                                                    // and its grip
    if (melee_gfx_live(w) && ledge_ok(w, MV_I(e, MV_CLIFF_LEDGE))) {   // ftcliffcommon.c: 1052 at the ledge corner
        Vec2 c = melee_env_ledge_corner(w, MV_I(e, MV_CLIFF_LEDGE), e->posture.facing);
        melee_gfx_joint(w, e, 0x41C, MEK_WORLD, -1, v3(c.x, c.y, 0.0F), 0.0F, 0.0F, 0);
    }
    x->h.capture_mask = CAPTURE_NONE;
    sm_ledge_catch_mark(w, e);   // for a same-frame catch of this ledge (the tiebreak rule)
}

// ref: ftCo_CliffCatch_Coll (land if a floor comes under the fighter)
static void catch_coll(World *w, Entity *e)
{
    if (cliff_air(w, e)) {
        melee_land_cb(w, e);
        return;
    }
    if (stop_ceil(w, e)) X(e)->ledge_cooldown = ledge_cooldown(w);
}

static void wait_enter(World *w, Entity *e);

static void catch_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) wait_enter(w, e);
}

// --- CliffWait (ref: ftCo_CliffWait.c) ------------------------------------------------------------

// ref: ftCo_8009A804 — the hang timer (shorter from x488 percent on) and the intangibility
static void wait_enter(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    change(w, e, MS_CLIFFWAIT, MF_SKIP_NAMETAG);
    x->h.capture_mask = CAPTURE_NONE;
    x->cliff_hold = 1;
    MV_I(e, MV_CLIFF_READY) = 0;
    MV_F(e, MV_CLIFF_TIMER) = e->fighter.percent < (f32)CD(w, x488) ? CD(w, x48C) : CD(w, x490);
    // (rule.ledge.intangible_frames, research/rules/knobs.md: the sentinel keeps x49C)
    melee_body_timed_intangible(e, sm_rule_i(SM_P_RULE_LEDGE_INTANGIBLE_FRAMES, SM_PARAM_GAME_MELEE, (u32)w->tick, (s32)CD(w, x49C)));   // ftColl_8007B760
}

static void wait_anim(World *w, Entity *e)
{
    (void)w;
    if (MV_F(e, MV_CLIFF_TIMER) > 0.0F) MV_F(e, MV_CLIFF_TIMER) -= 1.0F;
}

// Ledge options starting from the ledge (ref: ftcliffcommon.h ftCo_Cliff_EnterState).
static void option_enter(World *w, Entity *e, s32 msid, bool no_push)
{
    change(w, e, msid, MF_NONE);
    melee_anim_step(w, e);
    X(e)->h.capture_mask = CAPTURE_CLIFF;
    X(e)->cliff_hold = 1;
    if (no_push) X(e)->no_push = 1;   // x221D_b5
    cliff_place(w, e);
}

// ref: ftCo_CliffAttack.c:ftCo_8009AE38 — A or B, or the C-stick flicked up
static bool gate_attack(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    if (!(in->pressed & (PAD_A | PAD_B)) && !(in->cstick[1][1] < CD(w, x7F8) && in->cstick[0][1] >= CD(w, x7F8))) return false;
    option_enter(w, e, slow(w, e) ? MS_CLIFFATTACKSLOW : MS_CLIFFATTACKQUICK, true);
    return true;
}

// ref: ftCo_CliffAttack.c:ftCo_8009AFD4 — L or R (digital), or the C-stick flicked forward
static bool gate_escape(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    f32 f = FACING(e);
    if (!(in->pressed & (PAD_L | PAD_R)) && !(f * in->cstick[1][0] < CD(w, x7FC) && f * in->cstick[0][0] >= CD(w, x7FC)))
        return false;
    option_enter(w, e, slow(w, e) ? MS_CLIFFESCAPESLOW : MS_CLIFFESCAPEQUICK, true);
    return true;
}

// ref: ftCo_CliffJump.c:ftCo_8009B170
static bool gate_jump(World *w, Entity *e)
{
    if (!melee_jump_input(w, e)) return false;
    option_enter(w, e, slow(w, e) ? MS_CLIFFJUMPSLOW1 : MS_CLIFFJUMPQUICK1, false);
    return true;
}

// ref: ftCo_CliffClimb.c:ftCo_8009AAFC — up or toward the stage climbs (the stick only); down or
// away lets go. Either only once the stick has been neutral since the catch.
static bool stick_option(World *w, Entity *e, bool lstick, f32 sx, f32 angle)
{
    f32 lim = CD(w, x20_radians);
    if (angle > lim || (angle > -lim && sx * FACING(e) >= 0.0F)) {
        if (lstick && MV_I(e, MV_CLIFF_READY)) {
            option_enter(w, e, slow(w, e) ? MS_CLIFFCLIMBSLOW : MS_CLIFFCLIMBQUICK, true);
            return true;
        }
        return false;
    }
    if (MV_I(e, MV_CLIFF_READY)) {
        X(e)->ledge_cooldown = ledge_cooldown(w);
        melee_fall_enter(w, e);
        return true;
    }
    return false;
}

// ref: ftCo_CliffClimb.c:ftCo_8009AA0C
static bool gate_stick(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    f32 t = CD(w, x494);
    if (sm_absf(in->lstick[0][0]) >= t || sm_absf(in->lstick[0][1]) >= t)
        return stick_option(w, e, true, in->lstick[0][0], melee_atan2f(in->lstick[0][1], sm_absf(in->lstick[0][0])));
    if (sm_absf(in->cstick[0][0]) >= t || sm_absf(in->cstick[0][1]) >= t)
        return stick_option(w, e, false, in->cstick[0][0], melee_atan2f(in->cstick[0][1], sm_absf(in->cstick[0][0])));
    MV_I(e, MV_CLIFF_READY) = 1;
    return false;
}

// ref: ftCo_CliffWait.c:ftCo_8009A9AC — the hang time is up: tumble (DamageFall) off the ledge
static bool gate_timeout(World *w, Entity *e)
{
    if (MV_F(e, MV_CLIFF_TIMER) > 0.0F) return false;
    X(e)->ledge_cooldown = ledge_cooldown(w);
    melee_damagefall_enter(w, e);   // ftCo_80090780 (x2227_b1: the stats' ledge fall)
    return true;
}

static void wait_interrupt(World *w, Entity *e)
{
    if (gate_attack(w, e)) return;
    if (gate_escape(w, e)) return;
    if (gate_jump(w, e)) return;
    if (gate_stick(w, e)) return;
    gate_timeout(w, e);
}

// --- the climbs, the attack and the roll (ref: ftCo_CliffClimb.c, ftCo_CliffAttack.c,
// ftCo_CliffEscape.c) ---------------------------------------------------------------------------

static void option_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_idle_enter(w, e);   // ftCommon_8007D92C
}

// ref: ft_084E.c:ft_80084FA8 (root motion along the facing, else traction)
static void phys_root_or_friction(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (x->anim_flags & AF_TRANSN) e->kin.ch[KIN_GAME2].x = x->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ftCo_CliffClimb_Phys — from the ledge until TransN is over the floor, then on the ground
static void option_phys(World *w, Entity *e)
{
    if (e->situation != SM_AIR) {
        phys_root_or_friction(w, e);
        return;
    }
    s32 l = MV_I(e, MV_CLIFF_LEDGE);
    if (!ledge_ok(w, l)) {
        melee_fall_enter(w, e);
        return;
    }
    cliff_place(w, e);
    const MeleeExt *x = X(e);
    if (x->transn_pos.z >= 0.0F && x->transn_pos.y >= 0.0F) {
        e->coll.floor_line = l;
        Vec2 n = { 0.0F, 1.0F };
        u32 fl = 0;
        if (env_floor_project(w, l, (Vec2){ e->posture.pos.x, e->posture.pos.y }, NULL, &n, &fl)) {
            e->coll.floor_normal = n;
            e->coll.floor_flags = fl;
        }
        const Stage *st = world_stage(w);
        e->coll.floor_material = st->verts[st->lines[l].v0].material;
        melee_land_from_air(w, e);   // ftCommon_8007D7FC
    }
}

// ref: ftCo_CliffClimb_Coll
static void option_coll(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (cliff_air(w, e)) melee_land_from_air(w, e);   // ftCo_8009AE14
        else stop_ceil(w, e);
        return;
    }
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);   // ft_80084104
}

// --- CliffJump (ref: ftCo_CliffJump.c) ------------------------------------------------------------

// ref: ftCo_8009B2F8 — the jump itself: the fighter's ledge-jump speeds
static void jump2_enter(World *w, Entity *e)
{
    change(w, e, e->sm.id == MS_CLIFFJUMPQUICK1 ? MS_CLIFFJUMPQUICK2 : MS_CLIFFJUMPSLOW2, MF_NONE);
    melee_anim_step(w, e);
    MV_I(e, MV_CLIFFJUMP_STARTED) = 0;
    SELF(e).x += FACING(e) * ATTR(w, e, ledge_jump_horizontal_velocity);
    SELF(e).y = ATTR(w, e, ledge_jump_vertical_velocity);
}

static void jump1_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) jump2_enter(w, e);
}

static void jump1_coll(World *w, Entity *e) { option_coll(w, e); }

static void jump2_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

static void jump2_phys(World *w, Entity *e)
{
    if (!MV_I(e, MV_CLIFFJUMP_STARTED)) MV_I(e, MV_CLIFFJUMP_STARTED) = 1;
    else melee_phys_air(w, e);   // ft_80084DB0
}

// ref: ft_081B.c:ft_800835B0(gobj, ftCo_80096CC8, ft_80082B1C): land (platforms unless holding
// down), else a wall jump, a ledge, a ceiling hug
static void jump2_coll(World *w, Entity *e)
{
    u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);
    if (melee_env_air(w, e, flags, melee_land_platforms(w, e))) {
        melee_land_cb(w, e);
        return;
    }
    if (melee_walljump(w, e)) return;
    if (melee_cliff_catch(w, e)) return;
    stop_ceil(w, e);
}

// --- the table ------------------------------------------------------------------------------------

const MeleeStateDef *melee_cliff_state_def(s32 msid)
{
#define C(id, name, sm, upd, intr, phys, map, move)                                                            \
    case id: {                                                                                             \
        static const MeleeStateDef s = { { name, id, -1, upd, intr, phys, map }, sm, move };               \
        return &s;                                                                                         \
    }
    switch (msid) {
    C(MS_CLIFFCATCH, "CliffCatch", SM_CLIFFCATCH, catch_anim, NULL, cliff_place, catch_coll, MOVE_DEFAULT)
    C(MS_CLIFFWAIT, "CliffWait", SM_CLIFFWAIT, wait_anim, wait_interrupt, cliff_place, catch_coll, MOVE_DEFAULT)
    C(MS_CLIFFCLIMBSLOW, "CliffClimbSlow", SM_CLIFFCLIMBSLOW, option_anim, NULL, option_phys, option_coll, MOVE_DEFAULT)
    C(MS_CLIFFCLIMBQUICK, "CliffClimbQuick", SM_CLIFFCLIMBQUICK, option_anim, NULL, option_phys, option_coll, MOVE_DEFAULT)
    C(MS_CLIFFATTACKSLOW, "CliffAttackSlow", SM_CLIFFATTACKSLOW, option_anim, NULL, option_phys, option_coll, MOVE_CLIFFATTACKSLOW)
    C(MS_CLIFFATTACKQUICK, "CliffAttackQuick", SM_CLIFFATTACKQUICK, option_anim, NULL, option_phys, option_coll, MOVE_CLIFFATTACKQUICK)
    C(MS_CLIFFESCAPESLOW, "CliffEscapeSlow", SM_CLIFFESCAPESLOW, option_anim, NULL, option_phys, option_coll, MOVE_DEFAULT)
    C(MS_CLIFFESCAPEQUICK, "CliffEscapeQuick", SM_CLIFFESCAPEQUICK, option_anim, NULL, option_phys, option_coll, MOVE_DEFAULT)
    C(MS_CLIFFJUMPSLOW1, "CliffJumpSlow1", SM_CLIFFJUMPSLOW1, jump1_anim, NULL, cliff_place, jump1_coll, MOVE_DEFAULT)
    C(MS_CLIFFJUMPSLOW2, "CliffJumpSlow2", SM_CLIFFJUMPSLOW2, jump2_anim, NULL, jump2_phys, jump2_coll, MOVE_DEFAULT)
    C(MS_CLIFFJUMPQUICK1, "CliffJumpQuick1", SM_CLIFFJUMPQUICK1, jump1_anim, NULL, cliff_place, jump1_coll, MOVE_DEFAULT)
    C(MS_CLIFFJUMPQUICK2, "CliffJumpQuick2", SM_CLIFFJUMPQUICK2, jump2_anim, NULL, jump2_phys, jump2_coll, MOVE_DEFAULT)
    default: return NULL;
    }
#undef C
}
