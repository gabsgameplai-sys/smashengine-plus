// melee_rebirth.c — Melee's KO-to-revival flow: a Dead state's end puts the fighter to Sleep and
// straight back into the match (ref: melee src/melee/ft/ftcolanim.c:ftCo_800BFD9C, then
// gm/gm_1601.c:gm_80167320 -> fn_8016719C -> pl/player.c:Player_80032070 -> ft/ft_0D4D.c:
// ftCo_800D4FF4), re-initialised as Fighter_Spawn does, descending on the revival platform
// (Rebirth) and waiting on it (RebirthWait) until its time runs out or the player leaves it; either
// way the fighter comes off it invincible (ftColl_8007B7A4, ftCommonData.x5D8).
//
// While reviving the fighter is out of play as in its Dead states (x2219_b1, MeleeHit.dead): no
// hits, grabs or blast-zone test (melee_hit.c, melee_damage.c). The platform is a model on the
// fighter's accessory, not a floor: the fighter stays airborne on it, held in place by its physics.
//
// The stock rules (sim_rules_enable) hand their KOs to this flow: GameModule.respawn marks the KO
// counted (MeleeExt.rebirth_ko) and GameModule.reviving tells them to leave the fighter alone until
// it comes off the platform.
//
// A player's second fighter (the Ice Climbers' Nana, a partner: ARCHITECTURE §2.9) has its own rules
// (ftcolanim.c:ftCo_800BFD9C, gm_1601.c:gm_80167320, pl/player.c:Player_80032070): KO'd alone, it
// sleeps (a dormant body) until its player's first fighter is revived, unless that one is on its way
// down on the platform right then; when the first fighter's KO ends, a partner still up is taken
// out with it (ft_0D4D.c:ftCo_800D4F24) and both come back, the partner on the platform beside it
// (Fighter.x40), riding its descent (ftCo_Rebirth_Phys, fn_800D55B4) and leaving with it
// (ftCo_RebirthWait_IASA).
#include <string.h>

#include "sm_param.h"
#include "sm_split.h"

#include "melee_env.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_specials.h"
#include "melee_stage.h"

#define X(e) melee_ext(e)
#define IN(e) (&melee_ext(e)->in)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define FACING(e) ((f32)(e)->posture.facing)

// mv.co.common (Fighter.mv at 0x2340): x0 the frames left, x4 the platform's position (written by
// ftCo_800D4FF4 as mv.co.turn.facing_after and x8, and mv.co.walk.middle_anim_frame for z)
enum { MV_TIMER = 0x0, MV_TARGET_X = 0x4, MV_TARGET_Y = 0x8, MV_TARGET_Z = 0xC };
// Fighter.input buttons (HSD_PAD_*) the platform's IASA reads
enum { PAD_DUP = 1 << 3, PAD_LR = (s32)(1u << 31) };
// ftCo_MS_Rebirth's Fighter_ChangeMotionState flags (0x1002: Ft_MF_KeepGfx | bit 12) and
// ftCo_800D5600's (Ft_MF_KeepGfx | SkipColAnim | KeepAccessory | SkipNametagVis); only KeepGfx
// is the sim's, the others go out with the motion event: without SkipColAnim (bit 12) the presentation
// ended the revival's flashing (colour animation 10) on the platform's first frame.
#define MF_REBIRTH 0x1002u
#define MF_REBIRTHWAIT (MF_KEEP_GFX | 0x1000u | 0x2000u | MF_SKIP_NAMETAG)

// --- where the platform goes (ref: gm/gm_1601.c:fn_8016719C, fn_80167638) ---------------------

// Stage_80224E38(id): the stage's rebirth point id + 4 (Ground_801C2D24), else its spawn point.
static Vec3 rebirth_point(const World *w, s32 id)
{
    const Stage *st = world_stage(w);
    Vec3 fallback = v3(0.0F, 0.0F, 0.0F);
    Vec2 mv = melee_ground_range_offset(w);   // the points ride a moving map GObj on Corneria (the Great Fox's drift)
    for (s32 i = 0; st && i < st->npoints; i++) {
        const StagePoint *p = &st->points[i];
        if (p->index != id) continue;
        if (p->kind == SM_POINT_RESPAWN) return v3(p->pos.x + mv.x, p->pos.y + mv.y, p->pos.z);
        if (p->kind == SM_POINT_SPAWN) fallback = v3(p->pos.x + mv.x, p->pos.y + mv.y, p->pos.z);
    }
    return fallback;
}

static bool per_player_points(const World *w)
{
    const Stage *st = world_stage(w);
    for (s32 i = 0; st && i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_OTHER && st->points[i].game_kind == MELEE_POINT_REBIRTH_PER_PLAYER) return true;
    return false;
}

// fn_8016758C, once a frame from the scene: each shared-point offset stays taken 0x90 frames. Kept
// lazily (counted down to the current tick when read), so no per-frame hook is needed.
static void busy_count_down(World *w)
{
    MeleeWorld *mw = melee_world(w);
    u32 n = w->tick - mw->rebirth_tick;
    for (int i = 0; i < 6; i++) mw->rebirth_busy[i] = mw->rebirth_busy[i] > n ? (u8)(mw->rebirth_busy[i] - n) : 0;
    mw->rebirth_tick = w->tick;
}

// The platform's final position (Player_SetSpawnPlatformPos). On a stage with a point per player
// (stage_info.unk8C.b4) it is the player's own; elsewhere player 0's, offset by 16 × {0, 1, -1, 2}
// for the first offset no other revival took in the last 0x90 frames.
static Vec3 platform_pos(World *w, const Entity *e)
{
    if (per_player_points(w)) return rebirth_point(w, e->fighter.port);
    static const f32 kOffset[6] = { 0.0F, 1.0F, -1.0F, 2.0F, 0.0F, 0.0F };
    busy_count_down(w);
    MeleeWorld *mw = melee_world(w);
    s32 idx = 0;   // get_idx: the first free one, else 0
    for (s32 i = 0; i < 6; i++)
        if (mw->rebirth_busy[i] == 0) {
            idx = i;
            break;
        }
    mw->rebirth_busy[idx] = 0x90;
    Vec3 p = rebirth_point(w, 0);
    p.x += 16.0F * kOffset[idx];
    return p;
}

// --- the fighter back in play (ref: fighter.c:Fighter_Spawn, Fighter_UnkInitReset_80067C98) ------

// Fighter.x40: where a fighter stands beside its player's spawn point, along its facing (the Ice
// Climbers' OnLoad: Popo's ftIceClimberAttributes.x0, Nana's .xC4; 0 for everyone else). A partner of
// another kind (the double-fruit testbed) stands where Nana would.
f32 melee_spawn_x40(const World *w, const Entity *e)
{
    s32 k = melee_char(w, e)->base.kind;
    const u8 *a = data_ptr(world_data(w, SM_GAME_MELEE), melee_char(w, e)->ext_attr);
    if (k == MELEE_FT_POPO) return be_f32(a + 0x0);
    if (k == MELEE_FT_NANA) return be_f32(a + 0xC4);
    return e->fighter.role == SM_BODY_PARTNER ? -sm_param_f(SM_P_PARTNER_BEHIND, SM_PARAM_COMMON, w->tick) : 0.0F;
}

// Fighter_UnkInitReset_80067C98's sim part without the placement (the revival's and the
// transformation's), with ftCommon_8007E2FC's velocities stopped.
void melee_reset_body(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    MeleeHit *h = &x->h;
    x->pos_delta = v3(0.0F, 0.0F, 0.0F);
    x->prev_pos = e->posture.pos;
    x->transn_pos = x->transn_prev = x->transn_off = x->transn_off_prev = v3(0.0F, 0.0F, 0.0F);
    x->anim_frame = 0.0F;
    x->anim_rate = 1.0F;
    e->fighter.jumps_used = 0;
    x->walljump_used = 0;
    x->wj_timer = 254;   // Fighter_UnkInitReset_80067C98's wall_jump_input_timer
    x->ledge_cooldown = 0;
    e->fighter.fastfall = false;
    e->fighter.hitlag = e->fighter.hitstun = 0;
    // The damage is the player's (Player_GetDamage), which the KO zeroed (ftCo_800D34E0:
    // Player_SetHPByIndex) and fn_8016719C set to the rules' starting value: 0 outside stamina.
    e->fighter.percent = 0.0F;
    // The hit fields Fighter_UnkInitReset, ft_800890BC and ftColl_8007AFF8 / 8007B0C0 reset (hitboxes
    // off, hurtboxes on, full shield, move id 1 instance 0). The stale moves are the player's, and
    // what Fighter_Create measured on the rest pose stays, and so do the shield bubble's last size and
    // the powershield reflector's (Fighter.shield_size, reflect_hit: set by a Guard state, never reset).
    StaleQueue stale = e->hit.stale;
    f32 hip_scale = h->hip_scale, shield_size = h->shield_size, reflect_size = e->hit.reflect.radius;
    Vec3 xrotn_off = h->xrotn_off, hip_smooth = h->hip_smooth;
    melee_hit_init(w, e);
    e->hit.stale = stale;
    h->hip_scale = hip_scale;
    h->xrotn_off = xrotn_off;
    h->hip_smooth = hip_smooth;
    h->shield_size = shield_size;
    e->hit.reflect.radius = reflect_size;
    melee_stop_velocities(e);
}

static void spawn_again(World *w, Entity *e, Vec3 platform)
{
    MeleeExt *x = X(e);
    // fn_8016719C: the fighter enters above the platform at the camera's top (Player_80032768)
    // and faces the stage's centre (Player_SetFacingDirection); Fighter_UnkInitReset reads both,
    // the x offset Fighter.x40 × scale along the facing.
    s32 facing = platform.x >= 0.0F ? -1 : 1;
    Vec3 pos = v3(platform.x + (f32)facing * melee_spawn_x40(w, e), melee_stage_info(w).cam_top, platform.z);
    e->posture.facing = facing;
    x->facing_prev = facing;
    e->posture.pos = e->posture.pos_prev = pos;
    melee_reset_body(w, e);
    // HSD_JObjSetTranslate, ftCommon_8007E2FC, then the ECB source and the floor check below the
    // new position (ft_80081B38, ft_80082A68: the model keeps the pose it had)
    e->pose.bone[0].t = pos;
    melee_env_spawn(w, e);
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->on_death) sp->on_death(w, e);   // ftData_OnDeath
    // ftCo_800A101C: the CPU made anew (a partner's AI and its queue, out of sync: melee_players.c)
    if (e->fighter.role == SM_BODY_PARTNER) melee_follow_spawn(w, e);
}

// ref: ftcolanim.c:ftCo_800BFD9C (and ftCo_800BFD04: Sleep), gm_80167320 -> fn_8016719C ->
// Player_80032070 -> ftCo_800D4FF4 (Rebirth). With stocks left the game revives the fighter in the
// same frame; running out of them is the stock rules' (they take the fighter out of the match).
// ftCo_800D4FF4 (smash_attrs.x2135 = -1 on every stage here: stage_info.unk8C.b5): back on the platform
static void revive(World *w, Entity *e, Vec3 platform)
{
    spawn_again(w, e, platform);
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, MS_REBIRTH, MF_REBIRTH, 0.0F, 1.0F, -1.0F);
    MV_I(e, MV_TIMER) = CD(w, rebirth_countdown);
    MV_F(e, MV_TARGET_X) = platform.x + FACING(e) * melee_spawn_x40(w, e);   // + facing × ftCommon_800804EC
    MV_F(e, MV_TARGET_Y) = platform.y;
    MV_F(e, MV_TARGET_Z) = 0.0F;
    X(e)->h.dead = 1;   // x2219_b1 (and x221E_b1/b2, x2222_b7, x221D_b5: presentation)
}

// ftCo_800BFD04: Sleep, out of the match (a dormant body: the phases skip it)
static void sleep_body(World *w, Entity *e)
{
    melee_change_motion(w, e, MS_SLEEP, MF_NONE, 0.0F, 1.0F, 0.0F);
    X(e)->h.dead = 1;
    e->kind = SM_KIND_DORMANT;
}

// ref: ft_0D4D.c:ftCo_800D4F24 (index 1: its vanishing effect) -> ftCo_800D331C (grabs released,
// velocities stopped), then Sleep
static void take_out(World *w, Entity *e)
{
    MeleeHit *h = &X(e)->h;
    if (h->victim >= 0) {
        Entity *v = &w->entities[h->victim];
        melee_catch_release(w, h->holding ? e : v, h->holding ? v : e);
        // ftCo_800DD100: the one it held (or that held it) goes on, Wait or Fall (ftCommon_8007D92C); without it a Nana
        // holding the partner taken out stood in CatchWait for good (the fuzzer's melee popo seed 2)
        if (v->game == e->game) {
            if (v->situation == SM_AIR) melee_fall_enter(w, v);
            else melee_wait_enter(w, v, 0.0F);
        }
    }
    melee_stop_velocities(e);
    sleep_body(w, e);
}

void melee_rebirth(World *w, Entity *e)
{
    s32 port = e->fighter.port;
    if (!player_is_active(w, e)) {
        // a second fighter's own KO: asleep until its player's next revival, unless that one is
        // coming down on the platform now (Player_80032070, bool_arg 1)
        sleep_body(w, e);
        const Entity *lead = player_active_c(w, port);
        if (lead && lead->kind == SM_KIND_FIGHTER && lead->sm.id == MS_REBIRTH) {
            e->kind = SM_KIND_FIGHTER;
            revive(w, e, v3(MV_F((Entity *)lead, MV_TARGET_X) - FACING(lead) * melee_spawn_x40(w, lead),
                            MV_F((Entity *)lead, MV_TARGET_Y), 0.0F));
        }
        return;
    }
    // ftCo_800BFD9C: a partner still up goes down with its player (ftCo_800D4F24)
    for (s32 i = 0; i < w->players[port].n; i++) {
        Entity *b = player_body(w, port, i);
        if (b && b != e && b->kind == SM_KIND_FIGHTER && b->fighter.role == SM_BODY_PARTNER) take_out(w, b);
    }
    sleep_body(w, e);
    e->kind = SM_KIND_FIGHTER;
    Vec3 platform = platform_pos(w, e);
    {   // a split match: inside the body's own half (research/crossgame.md §18.14)
        const Vec2 q = split_revival_point(w, e, (Vec2){ platform.x, platform.y });
        platform.x = q.x, platform.y = q.y;
    }
    revive(w, e, platform);
    // Player_80032070 (bool_arg 0): the sleeping partner comes back with it
    for (s32 i = 0; i < w->players[port].n; i++) {
        Entity *b = player_body(w, port, i);
        if (!b || b == e || b->kind != SM_KIND_DORMANT || b->fighter.role != SM_BODY_PARTNER) continue;
        b->kind = SM_KIND_FIGHTER;
        revive(w, b, platform);
    }
}

// The fighter came off the platform: invincible for a while (ftColl_8007B7A4), and the stock
// rules' KO is spent.
static void leave(World *w, Entity *e)
{
    melee_body_timed_invincible(e, CD(w, x5D8));
    X(e)->rebirth_ko = 0;
}

// --- Rebirth: the descent (ref: ft_0D4D.c:ftCo_Rebirth_*) ---------------------------------------

// ref: ftCo_Rebirth_Phys / ftCo_RebirthWait_Phys (x2135 == -1: the target is the one mv holds):
// the rest of the way to the platform over the frames left
static void toward_platform(World *w, Entity *e)
{
    if (!player_is_active(w, e)) {
        // a second fighter rides its player's descent (ftCo_Rebirth_Phys: its self_vel is the other's)
        const Entity *lead = player_active_c(w, e->fighter.port);
        if (lead) SELF(e).x = lead->kin.ch[KIN_SELF].x, SELF(e).y = lead->kin.ch[KIN_SELF].y;
        return;
    }
    s32 left = MV_I(e, MV_TIMER);
    if (left <= 0) return;
    Vec3 cur = v3_add(e->posture.pos, X(e)->xD4);   // ftCommon_8007F8B4
    f32 inv = 1.0F / (f32)left;
    SELF(e).x = inv * (MV_F(e, MV_TARGET_X) - cur.x);
    SELF(e).y = inv * (MV_F(e, MV_TARGET_Y) - cur.y);
}

static void rebirthwait_enter(World *w, Entity *e);

// ref: ftCo_Rebirth_Anim (ftCo_8008A7A8: Wait's idle animations)
static void rebirth_anim(World *w, Entity *e)
{
    melee_wait_anim(w, e);
    if (--MV_I(e, MV_TIMER) == 0) rebirthwait_enter(w, e);
}

// ref: ftCo_Rebirth_Coll (x2135 == -1: ft_80083DCC, an airborne move that doesn't land)
static void rebirth_coll(World *w, Entity *e)
{
    melee_env_air_ecb(w, e, MELEE_AIR_STAY_AIRBORNE, true, MELEE_ECB_GROUNDED | MELEE_ECB_NO_PAD);
}

// --- RebirthWait: on the platform (ref: ft_0D4D.c:ftCo_800D5600, ftCo_RebirthWait_*) ------------

static void rebirthwait_enter(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    x->coll_cur = x->coll_last = e->posture.pos;   // mpColl_80043680
    SELF(e).y = 0.0F;
    melee_change_motion(w, e, MS_REBIRTHWAIT, MF_REBIRTHWAIT, 0.0F, 1.0F, 0.0F);
    MV_I(e, MV_TIMER) = CD(w, rebirth_wait);
    x->h.dead = 1;
}

// ref: ftCo_RebirthWait_Anim: the time limit
static void rebirthwait_anim(World *w, Entity *e)
{
    melee_wait_anim(w, e);
    if (--MV_I(e, MV_TIMER) == 0) {
        melee_body_timed_invincible(e, CD(w, x5D8));
        melee_fall_enter(w, e);
        X(e)->rebirth_ko = 0;
    }
}

// ref: ftCo_RebirthWait_IASA: an air action off the platform, or a push of the stick (down, back,
// forward), a held shield button or a taunt press dropping from it, or the player's other fighter
// having left (the Ice Climbers'); item throws and catches and the tether aren't simulated.
static bool in_rebirth(const Entity *e) { return e->kind == SM_KIND_FIGHTER && e->sm.id >= MS_REBIRTH && e->sm.id <= MS_REBIRTHWAIT; }

static void rebirthwait_interrupt(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    f32 lsx = in->lstick[0][0], lsy = in->lstick[0][1], facing = (f32)e->posture.facing;
    // The two fighters of a player leave the platform together: the first once its partner (awake) has
    // left, the partner once the first has (ftLib_IsRebirth); a partner stays while the first is on it.
    bool with_other = false;
    if (player_is_active(w, e)) {
        const Entity *p = player_partner(w, e->fighter.port);
        with_other = p && !in_rebirth(p);
    } else {
        const Entity *lead = player_active_c(w, e->fighter.port);
        if (lead && in_rebirth(lead)) return;
        with_other = true;
    }
    if (melee_gate_special_air(w, e) || melee_gate_item_catch(w, e) || melee_gate_escape_air(w, e) || melee_gate_attack_air(w, e) ||
        melee_gate_jumpaerial(w, e)) {
        // (its own state)
    } else if (with_other ||                               // the companion clause
               (in->held[0] & (u32)PAD_LR) ||              // ftCo_80091A2C
               (in->pressed & PAD_DUP) ||                   // ftCo_800DE9B8
               lsy < -CD(w, x90) ||                         // fn_800D5F84 (ftCo_Squat_CheckInput)
               lsx * facing <= CD(w, x34) ||                // ftCo_800C97A8
               lsx * facing >= CD(w, walk_stick_threshold)) // ftWalkCommon_800DFC70
    {
        melee_fall_enter(w, e);
    } else {
        return;
    }
    leave(w, e);   // then pl_80040374 (stats)
}

// ref: ftCo_RebirthWait_Coll: ft_80083844 (an airborne move); touching a floor stands the fighter
// on it (fn_800D5A30: ft_8008A2BC)
static void rebirthwait_coll(World *w, Entity *e)
{
    if (!melee_env_air_ecb(w, e, 0, true, MELEE_ECB_GROUNDED | MELEE_ECB_NO_PAD)) return;
    melee_body_timed_invincible(e, CD(w, x5D8));
    melee_wait_enter(w, e, 0.0F);
    X(e)->rebirth_ko = 0;
}

// --- the stock rules' hooks ------------------------------------------------------------------------

// GameModule.respawn. A KO the rules count has already put the fighter in a Dead state when the
// game's own test saw it too (melee_dead_check runs in Move, before the rules); otherwise it
// enters the one its position points to now.
void melee_rebirth_ko(World *w, Entity *e)
{
    X(e)->rebirth_ko = 1;
    if (!melee_reviving(w, e)) melee_dead_force(w, e);
}

// GameModule.ko (with ko_top_own): a KO off the top is the game's own (ftCo_800D3158 asks for the ground, x2222_b3 or an
// upward launch, and nothing during Kirby's up throw, x2219_b2), counted once its check put the fighter in a top Dead state;
// the sides and the bottom are counted by the position, as before. (The rules counted every fighter past the top line: Kirby's
// up throw, which takes both fighters past it, KO'd both.)
bool melee_ko(const World *w, const Entity *e)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER || melee_cext(e)->rebirth_ko) return false;
    return e->sm.id >= MS_DEADUP && e->sm.id <= MS_DEADUPFALLHITCAMERAICE;
}

// GameModule.reviving: Dead*, Sleep, Rebirth and RebirthWait (msid 0..13) for a KO the rules
// counted
bool melee_reviving(const World *w, const Entity *e)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER || !melee_cext(e)->rebirth_ko) return false;
    return e->sm.id >= MS_DEADDOWN && e->sm.id <= MS_REBIRTHWAIT;
}

// --- the table's entries (ref: ftmotionstates.c: 11 Sleep, 12 Rebirth, 13 RebirthWait) ---------
enum { SM_WAIT1 = 2 };   // ftCo_SM_Wait1_0
#define S(id, name, sm, upd, intr, phys, map) { { name, id, -1, upd, intr, phys, map }, sm, MOVE_DEFAULT }
static const MeleeStateDef kSleep = S(MS_SLEEP, "Sleep", -1, NULL, NULL, NULL, NULL);
static const MeleeStateDef kRebirth = S(MS_REBIRTH, "Rebirth", SM_WAIT1, rebirth_anim, NULL, toward_platform, rebirth_coll);
static const MeleeStateDef kRebirthWait =
    S(MS_REBIRTHWAIT, "RebirthWait", SM_WAIT1, rebirthwait_anim, rebirthwait_interrupt, toward_platform, rebirthwait_coll);
#undef S

const MeleeStateDef *melee_rebirth_state_def(s32 msid)
{
    switch (msid) {
    case MS_SLEEP: return &kSleep;
    case MS_REBIRTH: return &kRebirth;
    case MS_REBIRTHWAIT: return &kRebirthWait;
    default: return NULL;
    }
}

bool melee_rebirth_target(const Entity *e, Vec2 *out)
{
    if (e->sm.id != MS_REBIRTH) return false;
    *out = (Vec2){ MV_F(e, MV_TARGET_X), MV_F(e, MV_TARGET_Y) };
    return true;
}
