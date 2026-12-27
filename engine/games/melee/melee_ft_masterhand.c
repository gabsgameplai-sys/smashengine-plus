// melee_ft_masterhand.c — Master Hand, the Classic-mode boss (research/melee/boss.md).
//
// A Melee fighter kind (kind 31 of kMeleeFighters, FighterKind 27 of the game) whose pad is its own decision code: the
// states 341..390 of ftMh_Init_MotionStateTable, each with the decomp's Anim / Phys / Coll callbacks, run by the same
// fighter loop as every other fighter (melee_game.c act_pass / move / collide). The subaction scripts of PlMh.dat give
// the hitboxes, sounds and effects; this file is what the C code adds: where the hand goes, which attack it picks, the
// counters, the articles (melee_ft_masterhand_item.c), and the defeat.
//
// ref: melee src/melee/ft/kinds/ftMasterHand/*.c, src/melee/ft/ftbosslib.c, src/melee/gm/gm_17C0.c:fn_8017C1A4 (the scene).
// The file names there are shifted against their contents (ftmasterhandsweep.c holds the Damage and WaitSweep states, ...):
// each function below cites the function by its name, not the file's.
//
// Not simulated (research/melee/boss.md §6): Crazy Hand and the two-hand combined attacks (the Tag* states, 382..388), the
// entry's camera sequence (presentation), the grab's hold states.
#include "melee_ft_masterhand.h"

#include "melee_ft_crazyhand.h"
#include "melee_hit.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define FACING(e) ((f32)(e)->posture.facing)

// The motion states (ref: ftMh_MS_*; ftMasterhand_MotionState in forward.h)
enum {
    MH_WAIT1_0 = 341, MH_WAIT2_0, MH_ENTRY, MH_DAMAGE, MH_DAMAGE2, MH_WAITSWEEP, MH_SWEEPLOOP, MH_SWEEPWAIT, MH_SLAP,
    MH_WALK2, MH_WALKLOOP, MH_WALKWAIT, MH_WALKSHOOT, MH_DRILL, MH_ROCKCRUSHUP, MH_ROCKCRUSHWAIT, MH_ROCKCRUSHDOWN,
    MH_PAPERCRUSH, MH_POKE1, MH_POKE2, MH_FINGERBEAMSTART, MH_FINGERBEAMLOOP, MH_FINGERBEAMEND, MH_FINGERGUN1,
    MH_FINGERGUN2, MH_FINGERGUN3, MH_BACKAIRPLANE1, MH_BACKAIRPLANE2, MH_BACKAIRPLANE3, MH_BACKPUNCH, MH_BACKCRUSH,
    MH_BACKDISAPPEAR, MH_WAIT1_1, MH_GRAB, MH_CANCEL, MH_SQUEEZING0, MH_SQUEEZING1, MH_SQUEEZE, MH_THROW, MH_SLAM,
    MH_FAIL, MH_TAGCRUSH, MH_TAGAPPLAUD, MH_TAGROCKPAPER, MH_TAGGRAB, MH_TAGSQUEEZE, MH_TAGFAIL, MH_TAGCANCEL,
    MH_WAIT1_2, MH_WAIT2_1, MH_COUNT
};
enum { MH_SM_BASE = 295 };   // ftMh_SM_Wait1_0 = ftCo_SM_Count: a state's subaction is its msid - 341 + 295
enum { MOVE_DEFAULT_ = 1 };

// ftMasterHand_SpecialAttrs (types.h): the offsets read here
enum {
    A_HP0 = 0x0, A_WAIT_BASE = 0x18, A_WAIT_MIN = 0x1C, A_WAIT_MAX = 0x20, A_FORCE_COUNT = 0x24, A_SPEED = 0x28, A_STOP = 0x2C,
    A_HOME = 0x30, A_SWEEP_Y = 0x38, A_SWEEP_DX = 0x3C, A_WALK = 0x40, A_WALK_NEAR = 0x4C, A_SLAP_POS = 0x50,
    A_CHASE = 0x58, A_PLANE_Y = 0x5C, A_PLANE_X3 = 0x60, A_PLANE_Y3 = 0x64, A_PUNCH_Y = 0x68, A_PUNCH_FR = 0x6C,
    A_CRUSH_Y = 0x70, A_CRUSH_FR = 0x74, A_CRUSH_SCL = 0x78, A_CRUSH_STEPS = 0x7C, A_DRILL_CHASE = 0x80, A_DRILL_FR = 0x84,
    A_DRILL_POS = 0x88, A_POKE_MAX = 0x90, A_POKE_MIN = 0x94, A_POKE_DX = 0x98, A_POKE_DY = 0x9C, A_ROCK_WAIT = 0xA0,
    A_ROCK_CHASE = 0xA4, A_ROCK_POS = 0xA8, A_PAPER_FROM = 0xB0, A_PAPER_TO = 0xB4, A_PAPER_CHASE = 0xB8, A_PAPER_POS = 0xBC,
    A_BEAM_C = 0xC4, A_BEAM_R = 0xCC, A_BULLET_A = 0xD4, A_BULLET_B = 0xD8, A_GUN_DX = 0xDC, A_GUN_DY = 0xE0,
    A_GUN_MIN = 0xE4, A_GUN_MAX = 0xE8, A_ANGRY_PCT = 0xEC, A_ANGRY_SHOTS = 0xF0, A_ANGRY_RATE = 0xF4,
    A_TAG0 = 0x124, A_TAG1 = 0x12C, A_TAG2 = 0x134, A_KNEE_L = 0xF8, A_KNEE_R = 0x100, A_GRAB_DX = 0x108, A_GRAB_WAIT = 0x110, A_SQUEEZE_POS = 0x118, A_CANCEL = 0x120,
    A_DMG_SND1 = 0x144, A_DMG_SND2 = 0x148, A_DMG_VY = 0x14C, A_DMG_AY = 0x150, A_DMG_VZ = 0x154, A_DMG_AZ = 0x158,
    A_DMG_FRAMES = 0x15C, A_SEQ_A = 0x164, A_SEQ_B = 0x168, A_SEQ_C = 0x16C, A_SEQ_D = 0x170, A_SEQ_E = 0x174,
};
static f32 AF(const World *w, const Entity *e, u32 off) { return be_f32(melee_special_attr(w, e) + off); }
static s32 AI(const World *w, const Entity *e, u32 off) { return be_s32(melee_special_attr(w, e) + off); }
static f32 AIF(const World *w, const Entity *e, u32 off) { return (f32)AI(w, e, off); }   // a word the game reads as an int and stores into a float
static bool angry(const World *w, const Entity *e) { return e->fighter.percent > (f32)AI(w, e, A_ANGRY_PCT); }   // ftLib_GetPercent > x EC
static Vec2 A2(const World *w, const Entity *e, u32 off) { return (Vec2){ AF(w, e, off), AF(w, e, off + 4) }; }

// Fighter.u.mh (x222C..x2258) in sm.inst past the death states' timer (the first 16 bytes), and the state's motion vars
// (Fighter.mv.mh.unk0) in sm.vars: our own offsets, the decomp's overrun the 64 bytes.
// (MhI, the boss's instance vars, is in melee_ft_masterhand.h: Crazy Hand shares it)
static MhI *I(Entity *e) { return (MhI *)&e->sm.inst[16]; }
static const MhI *IC(const Entity *e) { return (const MhI *)&e->sm.inst[16]; }
MhI *melee_boss_i(Entity *e) { return I(e); }
enum { V_CNT = 0, V_TIME = 4, V_GRAB = 8, V_CANCEL = 12, V_GUN = 16, V_SHOTS = 20, V_CRSTEP = 52, V_CRORIG = 56, V_CRTIME = 60 };   // (V_LASER_OFF 24..39: the beams)
// Boss-wide state kept in the second half of the instance: the defeat sequence's frame (a Damage that ran out), 0 before it
// lives in MhI.count's neighbour: the entity's own `fighter.percent` is the damage taken.

static void move_to_target_phys(World *w, Entity *e);
static void go_home(World *w, Entity *e);
static void tag_enter(World *w, Entity *e, s32 ch_ms, s32 mh_ms);

enum MhCb { CB_NONE, CB_WAITEND, CB_SWEEP, CB_SLAP, CB_WALK, CB_DRILL, CB_ROCK, CB_PAPER, CB_BEAM, CB_BACKPUNCH, CB_BACKCRUSH, CB_TAGCRUSH, CB_TAGAPPLAUD, CB_TAGROCKPAPER };

static void enter(World *w, Entity *e, s32 ms)   // Fighter_ChangeMotionState(.., Ft_MF_None, 0, 1, 0, 0) and ftAnim_8006EBA4
{
    melee_change_motion(w, e, ms, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}
static void change_at(World *w, Entity *e, s32 ms, f32 start) { melee_change_motion(w, e, ms, MF_NONE, start, 1.0F, 0.0F); }
static void stop(Entity *e) { SELF(e) = v3(0.0F, 0.0F, 0.0F); }
static f32 randf(World *w, Entity *e, const char *why) { return (f32)rng_gameplay(w, entity_index(w, e), why, 1u << 23) * (1.0F / 8388608.0F); }
static s32 randi(World *w, Entity *e, const char *why, s32 n) { return n > 0 ? (s32)rng_gameplay(w, entity_index(w, e), why, (u32)n) : 0; }
#define SFX(w, e, id) melee_sfx_play(w, e, id, 127, 64)

// --- ftbosslib.c -----------------------------------------------------------------------------------------------------

// ref: ftbosslib.c:ftBossLib_8015BD24 — the frames to the next attack: ((base / level) + Randi(max - min) + min) / rate
static void wait_reload(World *w, Entity *e)
{
    I(e)->timer = (f32)((AI(w, e, A_WAIT_BASE) / 1 + randi(w, e, "mh_wait", AI(w, e, A_WAIT_MAX) - AI(w, e, A_WAIT_MIN)) + AI(w, e, A_WAIT_MIN))) / 1.0F;
}

// ref: ftlib.c:ftLib_GetCameraBonePos — an opponent's camera-zoom bone, in this game's units; another game's fighter is its
// position and half its height
static bool opponent_point(const World *w, const Entity *me, const Entity *f, Vec3 *out)
{
    if (f->kind != SM_KIND_FIGHTER || f == me || f->fighter.port == me->fighter.port) return false;
    if (f->game == SM_GAME_MELEE) {
        const u8 *at = melee_attr(w, f);
        s32 nj = melee_char(w, f)->skel.njoints, j = melee_part_joint(w, f, ftCo_DatAttrs_camera_zoom_target_bone(at));
        *out = melee_joint_point(w, f, j >= 0 && j < nj ? j : 0,
                                 v3(ftCo_DatAttrs_x170_x(at), ftCo_DatAttrs_x170_y(at), ftCo_DatAttrs_x170_z(at)));
        return true;
    }
    f32 k = xg_unit_ratio(w, f, me);
    *out = v3(f->posture.pos.x * k, (f->posture.pos.y + 8.0F) * k, 0.0F);
    return true;
}

// ref: ftbosslib.c:ftBossLib_8015C244 / ftLib_FindNearestOpponent (+ 8015C208): the nearest opponent's point (x, y distance)
static bool nearest(World *w, Entity *e, Vec3 *out)
{
    f32 best = 3.4028235e38F;
    bool found = false;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        Vec3 c;
        if (!entity_live(f) || !opponent_point(w, e, f, &c)) continue;
        if (f->game == SM_GAME_MELEE && H((Entity *)f)->dead) continue;
        f32 dx = e->posture.pos.x - c.x, dy = e->posture.pos.y - c.y, d = dx * dx + dy * dy;
        if (d < best) best = d, *out = c, found = true;
    }
    return found;
}
Vec3 melee_boss_target(World *w, Entity *e)
{
    Vec3 p = e->posture.pos;
    nearest(w, e, &p);   // (no opponent: the hand's own place)
    return p;
}

// ref: mplib.c:mpFloorGetLeft / mpFloorGetRight (0, ...): the ends of the stage's floor line 0 and the lines chained to it
f32 melee_boss_floor_end(const World *w, bool right)
{
    if (!world_stage(w)) return right ? 100.0F : -100.0F;
    Stage st = world_stage_view(w);
    s32 line = 0, guard = 0;
    if (st.nlines < 1) return right ? 100.0F : -100.0F;
    for (;;) {
        s32 nl = right ? st.lines[line].next : st.lines[line].prev;
        if (nl < 0 || nl >= st.nlines || st.lines[nl].kind != SM_LINE_FLOOR || ++guard > 64) break;
        line = nl;
    }
    Vec2 a = stage_line_p0(&st, line), b = stage_line_p1(&st, line);
    return right ? (a.x > b.x ? a.x : b.x) : (a.x < b.x ? a.x : b.x);
}

// ref: ft_084E.c:ft_80085134 — the animation's root motion (TransN's offset) is the velocity
static void phys_transn(World *w, Entity *e)
{
    (void)w;
    SELF(e).x = X(e)->transn_off.z * FACING(e);
    SELF(e).y = X(e)->transn_off.y;
}

// ref: ftbosslib.c:ftBossLib_8015BE40 — head for tgt: the whole way if within `near`, else `dist * speed` along the line
void melee_boss_chase(World *w, Entity *e, Vec3 tgt, f32 *dist_out, f32 near, f32 speed)
{
    Vec3 d = v3_sub(tgt, e->posture.pos);
    f32 dist = sm_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    if (dist < near) {
        *dist_out = 0.0F;
    } else {
        *dist_out = dist;
        f32 inv = 1.0F / dist;   // lbVector_Normalize
        f32 m = dist * speed;
        d = v3(d.x * inv * m, d.y * inv * m, d.z * inv * m);
    }
    (void)w;
    SELF(e).x = d.x;
    SELF(e).y = d.y;
}
static void move_to_target(World *w, Entity *e)   // ftMh_UpdateBossMotion (inlines.h)
{
    MhI *i = I(e);
    phys_transn(w, e);
    melee_boss_chase(w, e, i->tgt, &i->dist, AF(w, e, A_STOP), AF(w, e, A_SPEED));
}

// ref: ftbosslib.c:ftBossLib_8015BF74 (add the x gap to the nearest opponent, at most `max`) / 8015C010 (set it)
void melee_boss_chase_x(World *w, Entity *e, f32 max, bool add)
{
    Vec3 t = melee_boss_target(w, e);
    f32 dx = t.x - e->posture.pos.x, a = dx < 0.0F ? -dx : dx;
    f32 v = a > max ? (dx > 0.0F ? max : -max) : dx;
    if (add) SELF(e).x += v;
    else SELF(e).x = v;
}
// ref: ftbosslib.c:ftBossLib_8015C190 — keep x inside floor 0's ends
void melee_boss_clamp_floor(World *w, Entity *e)
{
    f32 r = melee_boss_floor_end(w, true), l = melee_boss_floor_end(w, false);
    if (e->posture.pos.x > r) e->posture.pos.x = r, SELF(e).x = 0.0F;
    if (e->posture.pos.x < l) e->posture.pos.x = l, SELF(e).x = 0.0F;
}

// --- Wait, and moving to where an attack starts ----------------------------------------------------------------------

// ref: ftmasterhandwait10.c:ftMh_MS_341_8014FE5C / 8014FF1C: the Wait states (the animation's end switches between them)
static void remember_or_restore(Entity *e)
{
    MhI *i = I(e);
    if (e->sm.id == MH_WAIT1_0 || e->sm.id == MH_WAIT2_0) e->posture.pos = i->home;
    else i->home = e->posture.pos;
}
static void to_wait1(World *w, Entity *e)
{
    MhI *i = I(e);
    remember_or_restore(e);
    change_at(w, e, MH_WAIT1_0, i->wait == MH_WAIT1_2 ? X(e)->anim_frame : 0.0F);
    i->wait = MH_WAIT1_0;
}
static void to_wait2(World *w, Entity *e)
{
    MhI *i = I(e);
    remember_or_restore(e);
    change_at(w, e, MH_WAIT2_0, i->wait == MH_WAIT2_1 ? X(e)->anim_frame : 0.0F);
    i->wait = MH_WAIT2_0;
}

// ref: ftmasterhandwait12.c:ftMh_MS_389_80150C8C / 80150D28 / 80150DC4 — go to `tgt`, then run `cb`
static void moving1(World *w, Entity *e)
{
    MhI *i = I(e);
    if (i->wait == MH_WAIT1_0 || i->wait == MH_WAIT1_2) {
        change_at(w, e, MH_WAIT1_2, X(e)->anim_frame);
    } else {
        change_at(w, e, MH_WAIT1_2, 0.0F);
        melee_anim_step(w, e);
    }
    i->wait = MH_WAIT1_2;
}
static void moving2(World *w, Entity *e)
{
    MhI *i = I(e);
    if (i->wait == MH_WAIT2_0 || i->wait == MH_WAIT2_1) {
        change_at(w, e, MH_WAIT2_1, X(e)->anim_frame);
    } else {
        change_at(w, e, MH_WAIT2_1, 0.0F);
        melee_anim_step(w, e);
    }
    i->wait = MH_WAIT2_1;
}
static void move_then(World *w, Entity *e, s32 cb, Vec3 tgt)
{
    MhI *i = I(e);
    if (i->wait == MH_WAIT2_0) moving2(w, e);
    else moving1(w, e);
    i->cb = cb;
    i->tgt = tgt;
}
// ref: ftMh_MS_389_80151018 — back to the resting place
static void go_home(World *w, Entity *e)
{
    V(e, V_GRAB) = 0;
    I(e)->wait = MH_WAIT2_1;
    Vec2 h = A2(w, e, A_HOME);
    move_then(w, e, CB_WAITEND, v3(h.x, h.y, 0.0F));
}
static void wait12_anim(World *w, Entity *e)   // ftMh_Wait1_2_Anim
{
    if (!melee_anim_remaining(e)) {
        I(e)->wait = MH_WAIT1_2;
        enter(w, e, MH_WAIT1_2);
    }
}

// --- the attacks' entries --------------------------------------------------------------------------------------------

static void sweep_enter(World *w, Entity *e) { enter(w, e, MH_WAITSWEEP); }                   // ftMh_MS_344_80151828
static void slap_enter(World *w, Entity *e) { enter(w, e, MH_SLAP); }                         // ftMh_MS_348_80151BB8
static void walk_enter(World *w, Entity *e) { enter(w, e, MH_WALK2); }                        // ftMh_MS_353_80151DC4
static void drill_enter(World *w, Entity *e) { enter(w, e, MH_DRILL); V(e, V_CNT) = 107; }    // ftMh_MS_352_801521DC
static void rock_enter(World *w, Entity *e) { enter(w, e, MH_ROCKCRUSHUP); }                  // ftMh_MS_354_80152370
static void paper_enter(World *w, Entity *e) { enter(w, e, MH_PAPERCRUSH); V(e, V_CNT) = 0; } // ftMh_MS_357_801526D8
static void beam_enter(World *w, Entity *e)                                                   // ftMh_MS_359_80152BCC
{
    enter(w, e, MH_FINGERBEAMSTART);
    for (s32 k = 0; k < 4; k++) V(e, V_LASER_OFF + 4 * k) = 0;
}
static void backpunch_enter(World *w, Entity *e)                                              // ftMh_MS_369_80153B90
{
    enter(w, e, MH_BACKPUNCH);
    V(e, V_CNT) = AI(w, e, A_PUNCH_FR);
    Vec3 t = melee_boss_target(w, e);
    e->posture.pos.x = t.x;
    e->posture.pos.y = AF(w, e, A_PUNCH_Y);
    stop(e);
}
static void backcrush_enter(World *w, Entity *e)                                              // ftMh_MS_370_80153D2C
{
    enter(w, e, MH_BACKCRUSH);
    Vec3 t = melee_boss_target(w, e);
    e->posture.pos.x = t.x;
    e->posture.pos.y = AIF(w, e, A_CRUSH_Y);
    stop(e);
    V(e, V_CNT) = AI(w, e, A_CRUSH_FR);
    V(e, V_CRTIME) = AI(w, e, A_CRUSH_STEPS);
    // the hand grows from a small size back to its own over x7C frames (HSD_JObjSetScale on the root)
    f32 s = e->pose.bone[0].s.x, from = AF(w, e, A_CRUSH_SCL);
    VF(e, V_CRORIG) = s;
    VF(e, V_CRSTEP) = (s - from) / (f32)AI(w, e, A_CRUSH_STEPS);
    e->pose.bone[0].s = v3(from, from, from);
    CMD_VAR(e, 0) = 1;
}

static void run_cb(World *w, Entity *e, s32 cb)
{
    switch (cb) {
    case CB_WAITEND: {   // ftMh_MS_341_8014FFDC
        MhI *i = I(e);
        if (i->wait == MH_WAIT2_1) to_wait2(w, e);
        else to_wait1(w, e);
        break;
    }
    case CB_SWEEP: sweep_enter(w, e); break;
    case CB_SLAP: slap_enter(w, e); break;
    case CB_WALK: walk_enter(w, e); break;
    case CB_DRILL: drill_enter(w, e); break;
    case CB_ROCK: rock_enter(w, e); break;
    case CB_PAPER: paper_enter(w, e); break;
    case CB_BEAM: beam_enter(w, e); break;
    case CB_BACKPUNCH: backpunch_enter(w, e); break;
    case CB_BACKCRUSH: backcrush_enter(w, e); break;
    case CB_TAGCRUSH: tag_enter(w, e, CH_TAGCRUSH, MH_TAGCRUSH); break;
    case CB_TAGAPPLAUD: tag_enter(w, e, CH_TAGAPPLAUD, MH_TAGAPPLAUD); break;
    case CB_TAGROCKPAPER: tag_enter(w, e, CH_TAGROCKPAPER, MH_TAGROCKPAPER); break;
    default: break;
    }
}

static void wait12_coll(World *w, Entity *e)   // ftMh_Wait1_2_Coll: on arriving, run the callback
{
    MhI *i = I(e);
    if (i->dist == 0.0F) {
        stop(e);
        if (i->cb) run_cb(w, e, i->cb);
    }
}
static void phys_move(World *w, Entity *e) { move_to_target(w, e); }
static void coll_none(World *w, Entity *e) { (void)w, (void)e; }

// ref: ftMh_MS_371_801541C8 — the Jet / Ram / Crush start by vanishing, then `cb` brings the hand back
static void disappear_enter(World *w, Entity *e, s32 cb)
{
    enter(w, e, MH_BACKDISAPPEAR);
    I(e)->cb = cb;
}
// ref: ftMh_MS_358_80152880 (the Poke): how many pokes
static void poke_enter(World *w, Entity *e)
{
    enter(w, e, MH_POKE1);
    V(e, V_CNT) = AI(w, e, A_POKE_MIN) + randi(w, e, "mh_poke", AI(w, e, A_POKE_MAX) - AI(w, e, A_POKE_MIN));
    V(e, V_TIME) = 0;
}
static void gun_enter(World *w, Entity *e)   // ftMh_MS_363_801530A4
{
    enter(w, e, MH_FINGERGUN1);
    VF(e, V_GUN) = AF(w, e, A_GUN_MIN) + (f32)randi(w, e, "mh_gun", (s32)(AF(w, e, A_GUN_MAX) - AF(w, e, A_GUN_MIN)));
    CMD_VAR(e, 0) = CMD_VAR(e, 1) = CMD_VAR(e, 2) = 0;
}
static void grab_approach_enter(World *w, Entity *e)   // ftMh_MS_372_801542E0: Wait1_1, at the animation's frame, slowed
{
    change_at(w, e, MH_WAIT1_1, X(e)->anim_frame);
    melee_set_anim_rate(e, A2(w, e, A_GRAB_WAIT).y);
    V(e, V_TIME) = (s32)A2(w, e, A_GRAB_WAIT).x;
}

// --- ftMh_Wait1_0_Anim: the decision (a boss has no pad) --------------------------------------------------------------

// ftMh_Init_803D40D0
static const u16 kStates[14] = { MH_SLAP, MH_SWEEPLOOP, MH_WALKLOOP, MH_ROCKCRUSHUP, MH_PAPERCRUSH, MH_POKE1, MH_DRILL, MH_BACKPUNCH,
                                MH_BACKCRUSH, MH_BACKAIRPLANE1, MH_FINGERBEAMLOOP, MH_FINGERGUN2, MH_THROW, MH_SLAM };
static const u8 kIdx[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 0, 0 };
static const u8 kCat[6][2] = { { 0, 3 }, { 3, 4 }, { 7, 3 }, { 10, 2 }, { 12, 2 }, { 0, 0 } };
static const u8 kNext[6][5] = { { 1, 2, 3, 4, 0 }, { 0, 2, 3, 4, 0 }, { 0, 1, 3, 4, 0 }, { 0, 1, 2, 4, 0 }, { 0, 1, 2, 3, 0 }, { 0, 0, 0, 0, 0 } };

// The attack a state of kStates names (ftMh_Wait1_0_Anim's switch)
static void start_attack(World *w, Entity *e, s32 st)
{
    Vec2 p;
    switch (st) {
    case MH_SWEEPLOOP: move_then(w, e, CB_SWEEP, v3(melee_boss_floor_end(w, true), AF(w, e, A_SWEEP_Y), 0.0F)); break;   // Stage-Wide Slap
    case MH_SLAP: move_then(w, e, CB_SLAP, v3(melee_boss_floor_end(w, true), A2(w, e, A_SLAP_POS).y, 0.0F)); break;      // Sweep
    case MH_WALKLOOP: p = A2(w, e, A_WALK); move_then(w, e, CB_WALK, v3(p.x, p.y, 0.0F)); break;
    case MH_DRILL: p = A2(w, e, A_DRILL_POS); move_then(w, e, CB_DRILL, v3(p.x, p.y, 0.0F)); break;
    case MH_ROCKCRUSHUP: p = A2(w, e, A_ROCK_POS); move_then(w, e, CB_ROCK, v3(p.x, p.y, 0.0F)); break;      // Punch
    case MH_PAPERCRUSH: p = A2(w, e, A_PAPER_POS); move_then(w, e, CB_PAPER, v3(p.x, p.y, 0.0F)); break;     // Ground Slap
    case MH_POKE1: poke_enter(w, e); break;
    case MH_BACKAIRPLANE1: enter(w, e, MH_BACKAIRPLANE1); break;                                              // Jet
    case MH_BACKPUNCH: disappear_enter(w, e, CB_BACKPUNCH); break;                                            // Ram
    case MH_BACKCRUSH: disappear_enter(w, e, CB_BACKCRUSH); break;                                            // Crush
    case MH_FINGERBEAMLOOP: {                                                                                  // Lasers
        Vec2 c = A2(w, e, A_BEAM_C), r = A2(w, e, A_BEAM_R);
        f32 rx = randf(w, e, "mh_beam_x"), ry = randf(w, e, "mh_beam_y");
        move_then(w, e, CB_BEAM, v3(r.x * rx * 2.0F + c.x - r.x, r.y * ry * 2.0F + c.y - r.y, 0.0F));
        break;
    }
    case MH_FINGERGUN2: gun_enter(w, e); break;                                                                // Gun
    case MH_THROW:
    case MH_SLAM: grab_approach_enter(w, e); break;                                                            // Grab
    default: break;
    }
}

static void wait_anim(World *w, Entity *e)   // ftMh_Wait1_0_Anim (the non-human branch)
{
    MhI *i = I(e);
    if (--i->timer < 0.0F) {
        wait_reload(w, e);
        Entity *ch = melee_boss_hand(w, MELEE_FT_CRAZYHAND);
        if (ch && ch->kind == SM_KIND_FIGHTER && ch->sm.id == CH_TAGWAIT) {   // Crazy Hand waits for the combined attack
            switch (melee_boss_i(ch)->last) {   // ftBossLib_8015C4C4: the attack it chose
            case CH_TAGCRUSH: move_then(w, e, CB_TAGCRUSH, v3(AF(w, e, A_TAG0), AF(w, e, A_TAG0 + 4), 0.0F)); break;
            case CH_TAGAPPLAUD: move_then(w, e, CB_TAGAPPLAUD, v3(AF(w, e, A_TAG1), AF(w, e, A_TAG1 + 4), 0.0F)); break;
            case CH_TAGROCKPAPER: move_then(w, e, CB_TAGROCKPAPER, v3(AF(w, e, A_TAG2), AF(w, e, A_TAG2 + 4), 0.0F)); break;
            default: break;   // (CH_TAGGRAB: a position computed and not used)
            }
            return;
        }
        s32 tmp;
        if (i->count == AI(w, e, A_FORCE_COUNT)) {
            i->count = 0;
            tmp = 2;
        } else {
            tmp = kNext[i->cat < 6 ? i->cat : 0][randi(w, e, "mh_pick", 5)];
            if (tmp == 2) i->count = 0;
            else i->count++;
        }
        s32 st = kStates[kIdx[kCat[tmp][0] + randi(w, e, "mh_attack", kCat[tmp][1])]];
        i->cat = (s16)tmp;
        i->last = (s16)st;
        start_attack(w, e, st);
    } else if (!melee_anim_remaining(e)) {
        if (e->sm.id == MH_WAIT1_0) to_wait2(w, e);                                // doAnim0
        else if (e->sm.id == MH_WAIT2_0) {                                          // doAnim1
            if (i->wait == MH_WAIT2_1) to_wait2(w, e);
            else to_wait1(w, e);
        }
    }
}

// --- Entry, Damage (the defeat) ----------------------------------------------------------------------------------------

static void entry_anim(World *w, Entity *e)   // ftMh_Entry_Anim
{
    if (!melee_anim_remaining(e)) {
        I(e)->wait = MH_WAIT1_0;
        go_home(w, e);
    }
}
static void entry_enter(World *w, Entity *e)   // ftMh_MS_343_801510B0
{
    enter(w, e, MH_ENTRY);
    Vec2 h = A2(w, e, A_HOME);
    e->posture.pos = v3(h.x, h.y, 0.0F);
    SFX(w, e, 320001);
}

// ref: ftmasterhanddamage0.c:ftMh_MS_343_80151484 — the stamina ran out: the defeat
static void defeat_enter(World *w, Entity *e)
{
    H(e)->hitlag_partner = -1;   // (a combined attack in progress ends with it)
    stop(e);
    melee_mh_beams_end(w, e);   // (the beams and their sounds)
    CMD_VAR(e, 0) = 0;
    SELF(e).y = AF(w, e, A_DMG_VY);
    SELF(e).z = AF(w, e, A_DMG_VZ);
    V(e, V_TIME) = (s32)AF(w, e, A_DMG_FRAMES);
    melee_change_motion(w, e, MH_DAMAGE, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    SFX(w, e, 320023);
    SFX(w, e, 320024);
    V(e, 0x3C) = 0;   // the sound counters (mv.x74 / x78)
    V(e, 0x38) = 0;
}
static void damage_anim(World *w, Entity *e)   // ftMh_Damage_Anim and ftMh_MS_345_Anim
{
    if (CMD_VAR(e, 0)) {
        if (++V(e, 0x3C) <= AI(w, e, A_DMG_SND1)) SFX(w, e, 530002);
        else if (++V(e, 0x38) <= AI(w, e, A_DMG_SND2)) SFX(w, e, 530003);
        CMD_VAR(e, 0) = 0;
    }
    if (V(e, V_TIME) > 0 && !melee_anim_remaining(e)) enter(w, e, MH_DAMAGE2);
    if (--V(e, V_TIME) == 0) melee_boss_gone(w, e);   // ftCo_800D4F24: out of play
}
static void damage_phys(World *w, Entity *e)   // ftMh_Damage_Phys
{
    SELF(e).y += AF(w, e, A_DMG_AY);
    SELF(e).z += AF(w, e, A_DMG_AZ);
}

// --- the attacks' states (each: its Anim, Phys, Coll) -------------------------------------------------------------------

static void sweepwait_anim(World *w, Entity *e)   // ftMh_WaitSweep_Anim: to the SweepLoop at (this x - x3C, x38)
{
    if (!melee_anim_remaining(e)) {
        MhI *i = I(e);
        i->tgt = v3(e->posture.pos.x - AF(w, e, A_SWEEP_DX), AF(w, e, A_SWEEP_Y), 0.0F);
        enter(w, e, MH_SWEEPLOOP);
    }
}
static void sweeploop_anim(World *w, Entity *e)   // ftMh_SweepLoop_Anim
{
    if (!melee_anim_remaining(e)) {
        if (e->posture.pos.x < melee_boss_floor_end(w, false)) {
            enter(w, e, MH_SWEEPWAIT);
            return;
        }
        MhI *i = I(e);
        i->tgt = v3(e->posture.pos.x - AF(w, e, A_SWEEP_DX), AF(w, e, A_SWEEP_Y), 0.0F);
        enter(w, e, MH_SWEEPLOOP);
    }
}
static void sweeploop_phys(World *w, Entity *e)
{
    MhI *i = I(e);
    melee_boss_chase(w, e, i->tgt, &i->dist, AF(w, e, A_STOP), AF(w, e, A_SPEED));
}
static void go_home_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) go_home(w, e); }   // the states that end by going home
static void slap_anim(World *w, Entity *e) { go_home_anim(w, e); }                                 // ftMh_Slap_Anim
static void walkshoot_anim(World *w, Entity *e) { go_home_anim(w, e); }                            // ftMh_WalkShoot_Anim
static void walkwait_anim(World *w, Entity *e) { go_home_anim(w, e); }                             // ftMh_WalkWait_Anim

static void walk2_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) enter(w, e, MH_WALKLOOP); }
static void walkloop_anim(World *w, Entity *e)   // ftMh_WalkLoop_Anim
{
    Vec3 pos = melee_boss_target(w, e);
    Vec3 d = v3_sub(pos, e->posture.pos);
    if (sm_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z) < AF(w, e, A_WALK_NEAR)) {   // close to it: the hand drops (WalkShoot)
        enter(w, e, MH_WALKSHOOT);
        e->posture.pos.y = A2(w, e, A_SLAP_POS).x;   // (ftMh_MS_349_80151CA8: cur_pos.y = x50.x)
        SELF(e).x = 0.0F;
    }
    if (e->posture.pos.x < melee_boss_floor_end(w, false)) {
        enter(w, e, MH_WALKWAIT);
        SELF(e).x = 0.0F;
    }
    if (e->sm.id == MH_WALKLOOP && !melee_anim_remaining(e)) enter(w, e, MH_WALKLOOP);
}
static void walkloop_phys(World *w, Entity *e)
{
    phys_transn(w, e);
    SELF(e).x = AF(w, e, A_WALK + 8);   // x40_pos.z: the walking speed (along the world's x)
}

static void drill_phys(World *w, Entity *e)
{
    phys_transn(w, e);
    if (--V(e, V_CNT) > AI(w, e, A_DRILL_FR) || V(e, V_CNT) < 0) SELF(e).x = 0.0F;
    else melee_boss_chase_x(w, e, AF(w, e, A_DRILL_CHASE), false);
    melee_boss_clamp_floor(w, e);
}

static void rockup_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        enter(w, e, MH_ROCKCRUSHWAIT);
        V(e, V_TIME) = AI(w, e, A_ROCK_WAIT);
    }
}
static void rockwait_anim(World *w, Entity *e)
{
    if (!--V(e, V_TIME)) {
        stop(e);
        SELF(e).x = 0.0F;
        enter(w, e, MH_ROCKCRUSHDOWN);
    }
    if (e->sm.id == MH_ROCKCRUSHWAIT && !melee_anim_remaining(e)) enter(w, e, MH_ROCKCRUSHWAIT);
}
static void rockwait_phys(World *w, Entity *e)
{
    phys_transn(w, e);
    melee_boss_chase_x(w, e, AF(w, e, A_ROCK_CHASE), false);
    melee_boss_clamp_floor(w, e);
}
static void paper_phys(World *w, Entity *e)
{
    phys_transn(w, e);
    f32 f = (f32)(++V(e, V_CNT));
    if (f > (f32)AI(w, e, A_PAPER_FROM) && V(e, V_CNT) < AI(w, e, A_PAPER_TO)) melee_boss_chase_x(w, e, AF(w, e, A_PAPER_CHASE), false);
    else SELF(e).x = 0.0F;
    melee_boss_clamp_floor(w, e);
}

static void poke1_anim(World *w, Entity *e)   // ftMh_Poke1_Anim
{
    if (!melee_anim_remaining(e)) {
        V(e, V_TIME) = 1;
        if (--V(e, V_CNT) < 0) {
            V(e, V_TIME) = 0;
            stop(e);
            enter(w, e, MH_POKE2);
            SFX(w, e, 320007);
        }
    }
}
static void poke1_phys(World *w, Entity *e)   // ftMh_Poke1_Phys: while a poke is going, follow the opponent (offset x98, x9C)
{
    phys_transn(w, e);
    if (V(e, V_TIME)) {
        Vec3 pos = melee_boss_target(w, e);
        pos.x += AF(w, e, A_POKE_DX);
        pos.y += AF(w, e, A_POKE_DY);
        pos.z = 0.0F;
        Vec3 v = v3_sub(pos, e->posture.pos);
        f32 len = sm_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        if (len < AF(w, e, A_STOP)) {
            SELF(e).x = v.x, SELF(e).y = v.y;
        } else {
            f32 s = len * AF(w, e, A_SPEED), inv = 1.0F / len;
            SELF(e).x = v.x * inv * s, SELF(e).y = v.y * inv * s;
        }
    }
}
static void poke2_anim(World *w, Entity *e) { go_home_anim(w, e); }

// FingerBeam: the loop's four beams (melee_ft_masterhand_item.c), the sounds, the end
static void beamstart_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {   // ftMh_MS_361_80152CD8
        enter(w, e, MH_FINGERBEAMLOOP);
        CMD_VAR(e, 0) = 1;
    }
}
static void beamloop_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) melee_mh_beams_spawn(w, e);   // ftMh_MS_362_80152E28 (accessory4_cb: the first frame of the loop)
    if (!melee_anim_remaining(e)) {
        enter(w, e, MH_FINGERBEAMEND);                 // ftMh_MS_362_80152F80
        melee_mh_beams_end(w, e);
    }
}
static void beamend_anim(World *w, Entity *e) { go_home_anim(w, e); }

// FingerGun: aim (Gun1), shoot (Gun2, repeated), Gun3
static void gun1_anim(World *w, Entity *e)   // ftMh_FingerGun1_Anim
{
    if (!melee_anim_remaining(e)) {
        CMD_VAR(e, 2) = 1;
        VF(e, V_GUN) -= 1.0F;
        if (VF(e, V_GUN) < 0.0F) {
            bool mad = angry(w, e);
            enter(w, e, MH_FINGERGUN2);   // ftMh_MS_364_801533CC
            if (mad) melee_set_anim_rate(e, AF(w, e, A_ANGRY_RATE));
            stop(e);
            V(e, V_SHOTS) = mad ? AI(w, e, A_ANGRY_SHOTS) : 1;
            CMD_VAR(e, 2) = 0;
        }
    }
}
static void gun1_phys(World *w, Entity *e)
{
    phys_transn(w, e);
    if (CMD_VAR(e, 2)) {
        Vec3 pos = melee_boss_target(w, e);
        pos.x += AF(w, e, A_GUN_DX);
        pos.y += AF(w, e, A_GUN_DY);
        pos.z = 0.0F;
        Vec3 v = v3_sub(pos, e->posture.pos);
        f32 len = sm_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        if (len < AF(w, e, A_STOP)) {
            SELF(e).x = v.x, SELF(e).y = v.y;
        } else {
            f32 s = len * AF(w, e, A_SPEED), inv = 1.0F / len;
            SELF(e).x = v.x * inv * s, SELF(e).y = v.y * inv * s;
        }
    }
}
static void gun2_anim(World *w, Entity *e)   // ftMh_FingerGun2_Anim, with the bullets' accessory (ftMh_MS_365_801535B0)
{
    if (CMD_VAR(e, 0)) {
        melee_mh_bullet(w, e, 8, A2(w, e, A_KNEE_L), angry(w, e));    // FtPart_LKneeJ
        CMD_VAR(e, 0) = 0;
    }
    if (CMD_VAR(e, 1)) {
        melee_mh_bullet(w, e, 13, A2(w, e, A_KNEE_R), angry(w, e));   // FtPart_RKneeJ
        CMD_VAR(e, 1) = 0;
    }
    if (!melee_anim_remaining(e)) {
        if (--V(e, V_SHOTS) == 0) {
            melee_set_anim_rate(e, 1.0F);
            enter(w, e, MH_FINGERGUN3);
        } else {
            bool mad = angry(w, e);
            enter(w, e, MH_FINGERGUN2);
            if (mad) melee_set_anim_rate(e, AF(w, e, A_ANGRY_RATE));
            stop(e);
        }
    }
}
static void gun3_anim(World *w, Entity *e) { go_home_anim(w, e); }

// Jet (BackAirplane1..3), Ram (BackPunch), Crush (BackCrush)
static void plane1_anim(World *w, Entity *e)   // doAnim in ftmasterhandbackairplane1.c
{
    if (!melee_anim_remaining(e)) {
        enter(w, e, MH_BACKAIRPLANE2);
        Vec3 t = melee_boss_target(w, e);
        e->posture.pos.x = t.x;
        e->posture.pos.y = AF(w, e, A_PLANE_Y);
        stop(e);
    }
}
static void plane2_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        SELF(e).x = 0.0F;
        enter(w, e, MH_BACKAIRPLANE3);   // ftMh_MS_368_80153A64
        e->posture.pos.x = AF(w, e, A_PLANE_X3);
        e->posture.pos.y = AF(w, e, A_PLANE_Y3);
        stop(e);
    }
}
static void plane2_phys(World *w, Entity *e)
{
    melee_boss_chase_x(w, e, AF(w, e, A_CHASE), true);
}
static void plane3_anim(World *w, Entity *e) { go_home_anim(w, e); }
static void punch_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        SELF(e).x = 0.0F;
        go_home(w, e);
    }
}
static void punch_phys(World *w, Entity *e)
{
    if (--V(e, V_CNT) > 0) melee_boss_chase_x(w, e, AF(w, e, A_CHASE), true);
    else SELF(e).x = 0.0F;
}
static void crush_anim(World *w, Entity *e)   // ftMh_BackCrush_Anim: the root's scale grows back while cmd_vars[0]
{
    if (CMD_VAR(e, 0)) {
        if (--V(e, V_CRTIME) < 0) {
            CMD_VAR(e, 0) = 0;
            f32 s = VF(e, V_CRORIG);
            e->pose.bone[0].s = v3(s, s, s);
        } else {
            e->pose.bone[0].s = v3(e->pose.bone[0].s.x + VF(e, V_CRSTEP), e->pose.bone[0].s.y + VF(e, V_CRSTEP), e->pose.bone[0].s.z + VF(e, V_CRSTEP));
        }
    }
    if (!melee_anim_remaining(e)) {
        SELF(e).x = 0.0F;
        go_home(w, e);
    }
}
static void crush_phys(World *w, Entity *e)
{
    if (--V(e, V_CNT) > 0) melee_boss_chase_x(w, e, AF(w, e, A_CHASE), true);
    else SELF(e).x = 0.0F;
    melee_boss_clamp_floor(w, e);
}
static void disappear_anim(World *w, Entity *e)   // ftMh_BackDisappear_Anim: the stored callback
{
    if (!melee_anim_remaining(e)) run_cb(w, e, I(e)->cb);
}

// The Grab (Throw / Slam): approaching (Wait1_1), the grab itself, and the hold: Squeezing0 (caught) / Squeezing1 (nothing caught yet),
// Squeeze, then Throw or Slam by the attack that was chosen; the victim mashes out (Cancel). The victim's states are the common
// CaptureMasterHand .. ThrownMasterHand (327..330, melee_capturemh_state_def). Melee victims only: another game's fighter is not
// caught (the grab's callbacks read their victim as Melee's, as for Bowser's Klaw).
static void fail_enter(World *w, Entity *e)   // ftMh_MS_374_801546D8
{
    enter(w, e, MH_FAIL);
    Vec2 h = A2(w, e, A_HOME);
    I(e)->tgt = v3(h.x, h.y, 0.0F);
}
static Entity *held_of(World *w, Entity *e)
{
    s32 v = H(e)->victim;
    return v >= 0 && v < w->nentities ? &w->entities[v] : NULL;
}
static void set_target(World *w, Entity *e, u32 off)
{
    Vec2 p = A2(w, e, off);
    I(e)->tgt = v3(p.x, p.y, 0.0F);
}
static void squeezing0_enter(World *w, Entity *e)   // ftMh_MS_375_80154C78
{
    enter(w, e, MH_SQUEEZING0);
    set_target(w, e, A_SQUEEZE_POS);
}
static void squeezing1_enter(World *w, Entity *e)   // ftMh_MS_378_80154CF8
{
    enter(w, e, MH_SQUEEZING1);
    set_target(w, e, A_HOME);
}
// ref: ftMh_MS_373_801545A0: the Grab state, with ftCommon_8007E2D0(fp, 128, ftMh_MS_375_80154A2C, NULL, ftMh_MS_388_80155A58)
static void grab_enter(World *w, Entity *e)
{
    enter(w, e, MH_GRAB);
    MeleeHit *h = H(e);
    h->grab_enabled = 1;
    h->catch_mask = 128;
    h->cb_grab = MCB_MH_GRAB;
    h->cb_grabbed = MCB_MH_CAPTURED;
    V(e, V_GRAB) = 0;
}
static void grabwait_anim(World *w, Entity *e)   // ftMh_Wait1_1_Anim
{
    if (--V(e, V_TIME) == 0) {
        melee_set_anim_rate(e, 1.0F);
        grab_enter(w, e);
    }
    if (e->sm.id == MH_WAIT1_1 && !melee_anim_remaining(e)) enter(w, e, MH_WAIT1_1);
}
static void grabwait_phys(World *w, Entity *e)
{
    phys_transn(w, e);
    Vec3 t = melee_boss_target(w, e);
    t.x += AF(w, e, A_GRAB_DX);
    t.y += AF(w, e, A_GRAB_DX + 4);
    t.z = 0.0F;
    Vec3 v = v3_sub(t, e->posture.pos);
    f32 len = sm_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < AF(w, e, A_STOP)) {
        SELF(e).x = v.x, SELF(e).y = v.y;
    } else {
        f32 s = len * AF(w, e, A_SPEED), inv = 1.0F / len;
        SELF(e).x = v.x * inv * s, SELF(e).y = v.y * inv * s;
    }
}
static void grab_anim(World *w, Entity *e)   // ftMh_Grab_Anim: the animation ran out: Squeezing1 (nothing caught: it ends in the Fail)
{
    if (!melee_anim_remaining(e)) {
        stop(e);
        squeezing1_enter(w, e);
    }
}
// ref: ftMh_MS_375_80154A2C (grab_cb): the catch landed
static void grab_caught(World *w, Entity *e)
{
    stop(e);
    V(e, V_GRAB) = 1;
    H(e)->grab_enabled = 0;   // x221E_b6 = false
    squeezing0_enter(w, e);
}
// ref: ftCo_800DA824 (the hold's length: percent, standing and handicap as for every grab, claim melee.grab.timer), which
// ftMh_MS_388_80155A58 asks about the hand, not about the fighter it holds
static f32 hold_timer(World *w, const Entity *k)
{
    f32 v = CD(w, x360) * (CD(w, x364) - (f32)(0 + 1));
    f32 s3 = CD(w, x358) * (CD(w, x35C) - 9.0F) + CD(w, x354);
    return k->fighter.percent * CD(w, x368) + (s3 + v);
}
// ref: ftMh_MS_388_80155A58 (grabbed_cb): the caught fighter `v` is pulled into the fist: invisible, in CaptureMasterHand
void melee_boss_caught(World *w, Entity *k, Entity *v, s32 ms)
{
    MeleeHit *h = H(v);
    // ftCommon_8007DB58, ftCo_8009750C, ftCo_800DD168: no items and no held fighter of its own here (as ftCo_ReleaseItemAndVictim)
    h->hitlag_partner = h->victim = entity_index(w, k);
    h->holding = 0;
    h->x221B_b7 = 0;
    v->posture.facing = k->posture.facing;
    melee_grab_init(v, hold_timer(w, k));   // ftCommon_InitGrab(fp, 0, ftCo_800DA824(attacker))
    melee_pin_xrotn(w, v);                  // ftCo_800DB368
    h->cb_accessory1 = MCB_THROWN_ACC;      // ftCo_800DB464
    melee_to_air(v);                        // ftCommon_8007D5D4
    melee_change_motion(w, v, ms, MF_NONE, 0.0F, 1.0F, 0.0F);
    X(v)->invisible = 1;
    h->no_react = 1;                        // x2220_b3
    h->capture_mask = 511;                  // ftCommon_8007E2F4
    melee_anim_step(w, v);
    melee_stop_velocities(v);               // ftCommon_8007E2FC
}
// ref: ftMh_CaptureMasterHand_80155B80 / 80155C94: the held fighter's two waiting states (hidden, struck by the squeeze)
void melee_boss_held_state(World *w, Entity *v, s32 msid)
{
    MeleeHit *h = H(v);
    melee_change_motion(w, v, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    X(v)->invisible = 1;
    h->no_react = 1;
    h->capture_mask = 511;
    if (msid == CO_MS_CAPTUREDAMAGEMH || msid == CO_MS_CAPTUREDAMAGECH) h->cb_accessory1 = MCB_THROWN_ACC;
    melee_anim_step(w, v);
}
static void cancel_enter(World *w, Entity *e)   // ftMh_MS_381_8015483C
{
    enter(w, e, MH_CANCEL);
    VF(e, V_CANCEL) = AF(w, e, A_CANCEL);
    CMD_VAR(e, 0) = 1;
    stop(e);
    set_target(w, e, A_HOME);
}
// ref: ftMh_CaptureDamageMasterHand_Anim: the held fighter's mash; out of time it drops to CaptureWait and the hand lets it go (Cancel)
static void capturedamage_anim(World *w, Entity *v)
{
    Entity *k = held_of(w, v);
    if (!k) return;
    melee_grab_mash(w, v, CD(w, x3A8));
    if (H(v)->grab_timer <= 0.0F) {
        melee_boss_held_state(w, v, CO_MS_CAPTUREWAITMH);
        cancel_enter(w, k);
    }
}
static void squeeze_enter(World *w, Entity *e)   // ftMh_MS_378_80154A78
{
    CMD_VAR(e, 1) = 0;
    enter(w, e, MH_SQUEEZE);
    H(e)->no_cape_turn = 1;   // x2222_b2
    H(e)->capture_mask = 511;
    melee_stop_velocities(e);
    Entity *v = held_of(w, e);
    if (v) melee_boss_held_state(w, v, CO_MS_CAPTUREDAMAGEMH);
    set_target(w, e, A_SQUEEZE_POS);
}
static void squeezing_anim(World *w, Entity *e)   // ftMh_Squeezing_Anim (both Squeezing states)
{
    if (!melee_anim_remaining(e)) {
        if (V(e, V_GRAB) == 1) squeeze_enter(w, e);
        else fail_enter(w, e);
    }
}
static void throw_enter(World *w, Entity *e)   // ftMh_MS_376_80154E78
{
    enter(w, e, MH_THROW);
    CMD_VAR(e, 0) = 0;
}
static void slam_enter(World *w, Entity *e)   // ftMh_MS_379_80155014
{
    enter(w, e, MH_SLAM);
    CMD_VAR(e, 0) = 0;
}
static void squeeze_anim(World *w, Entity *e)   // ftMh_Squeeze_Anim
{
    if (CMD_VAR(e, 1) != 0) {
        melee_boss_voice(w, e);   // ftBossLib_8015C5F8
        CMD_VAR(e, 1) = 0;
    }
    if (!melee_anim_remaining(e)) {
        if (I(e)->last == MH_THROW) throw_enter(w, e);
        else slam_enter(w, e);
    }
}
static void squeeze_coll(World *w, Entity *e)   // ftMh_Squeeze_Coll, ftMh_Cancel_Coll
{
    if (I(e)->dist == 0.0F) stop(e);
}
// ref: ftMh_Throw_Anim / ftMh_Slam_Anim at the script's mark: the held fighter is thrown by the throw hitbox of the state's script
// (ftCo_800DE2A8: ftCo_800DDDE4's damage and knockback, then ftCo_800DE7C0's launch); the Throw's launch faces the other way
void melee_boss_let_fly(World *w, Entity *e, s32 thrown_ms, bool flip)
{
    Entity *v = held_of(w, e);
    if (!v) return;
    MeleeHit *h = H(v);
    v->posture.facing = e->posture.facing;   // ftMh_CaptureWaitMasterHand_80155D6C: ThrownMasterHand
    melee_change_motion(w, v, thrown_ms, MF_NONE, 0.0F, 1.0F, 0.0F);
    X(v)->invisible = 0;
    h->cb_accessory1 = MCB_THROWN_ACC;   // ftCo_800DE508
    h->capture_mask = 511;
    melee_anim_step(w, v);
    H(e)->capture_mask = 0;   // ftCommon_8007E2F4(fp, 0)
    melee_throw_release(w, e, v, true);
    if (flip) h->kb_dir = -h->kb_dir;
    melee_thrown_launch_plain(w, v, e, false);
}
static void throw_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) {
        CMD_VAR(e, 0) = 0;
        melee_boss_let_fly(w, e, CO_MS_THROWNMH, true);
        V(e, V_GRAB) = 0;
    }
    if (!melee_anim_remaining(e)) go_home(w, e);
}
static void slam_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) {
        CMD_VAR(e, 0) = 0;
        melee_boss_let_fly(w, e, CO_MS_THROWNMH, false);
        V(e, V_GRAB) = 0;
    }
    if (!melee_anim_remaining(e)) go_home(w, e);
}
static void cancel_anim(World *w, Entity *e)   // ftMh_Cancel_Anim: after x120 frames the fighter is let go (CaptureCut)
{
    VF(e, V_CANCEL) -= 1.0F;
    if (VF(e, V_CANCEL) <= 0.0F && CMD_VAR(e, 0) != 0) {
        Entity *v = held_of(w, e);
        if (v) {
            X(v)->invisible = 0;
            v->posture.facing = -v->posture.facing;
            melee_capturecut_enter(w, v);   // ftCo_CaptureCut_Enter
        }
        V(e, V_GRAB) = 0;
        CMD_VAR(e, 0) = 0;
    }
    if (!melee_anim_remaining(e)) go_home(w, e);
}
static void fail_anim(World *w, Entity *e)   // ftMh_Fail_Anim
{
    if (!melee_anim_remaining(e)) go_home(w, e);
}

// --- the combined attacks with Crazy Hand (ftmasterhandtag*.c): Crush, Applaud, Rock-Paper -----------------------------------------------
// Crazy Hand waits at its own spot in CH_TAGWAIT; when Master Hand's wait runs out (wait_anim) it goes to its spot and both start their
// animation of the same name together. Master Hand's 385..388 (TagGrab .. TagCancel) have no way in (nothing enters them in the decomp).

// ref: ftMh_MS_380_80155194 / ftMh_MS_382_801552F8 / ftMh_MS_383_80155484: Crazy Hand takes up its half (unless it is down) and the
// hitlag of either is the other's too (x1A5C)
static void tag_enter(World *w, Entity *e, s32 ch_ms, s32 mh_ms)
{
    CMD_VAR(e, 1) = 0;
    Entity *ch = melee_boss_hand(w, MELEE_FT_CRAZYHAND);
    if (ch && !melee_boss_ch_down(w) && ch->kind == SM_KIND_FIGHTER) melee_ch_tag_enter(w, ch, ch_ms);
    H(e)->hitlag_partner = ch ? entity_index(w, ch) : -1;
    enter(w, e, mh_ms);
}
// ref: ftMh_TagCrush_Anim / ftMh_TagApplaud_Anim / ftMh_TagRockPaper_Anim: over when Crazy Hand is hurt out, gone, or the animation ends
static void tag_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) != 0) {   // (TagApplaud's script marks its voice)
        melee_boss_voice(w, e);
        CMD_VAR(e, 1) = 0;
    }
    if (melee_boss_ch_down(w) || melee_boss_ch_gone(w) || !melee_anim_remaining(e)) {
        H(e)->hitlag_partner = -1;   // Fighter_UnkSetFlag_8006CFBC, x1A5C = 0
        go_home(w, e);               // ftMh_MS_389_80151018
    }
}

// The held fighter's common states (ftmotionstates.c 327..330: no animation of their own)
const MeleeStateDef *melee_capturemh_state_def(s32 msid)
{
    static const MeleeStateDef k[4] = {
        { { "CaptureMasterHand", CO_MS_CAPTUREMH, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
        { { "CaptureDamageMasterHand", CO_MS_CAPTUREDAMAGEMH, -1, capturedamage_anim, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
        { { "CaptureWaitMasterHand", CO_MS_CAPTUREWAITMH, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
        { { "ThrownMasterHand", CO_MS_THROWNMH, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
    };
    return msid >= CO_MS_CAPTUREMH && msid <= CO_MS_THROWNMH ? &k[msid - CO_MS_CAPTUREMH] : NULL;
}

static void mh_callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_MH_GRAB: grab_caught(w, e); break;
    case MCB_MH_CAPTURED: if (other) melee_boss_caught(w, e, other, CO_MS_CAPTUREMH); break;
    default: break;
    }
}

#define ST(ms, name, anim_, phys_, coll_) \
    [(ms) - MS_COUNT] = { { name, ms, -1, anim_, NULL, phys_, coll_ }, (ms) - MS_COUNT + MH_SM_BASE, MOVE_DEFAULT_ }
static const MeleeItemDef *const kItems[] = { &kMeleeMhLaser, &kMeleeMhBullet };
static const MeleeStateDef kMhStates[MH_COUNT - MS_COUNT] = {
    ST(MH_WAIT1_0, "Wait1_0", wait_anim, melee_mh_phys_transn, coll_none),
    ST(MH_WAIT2_0, "Wait2_0", wait_anim, melee_mh_phys_transn, coll_none),
    ST(MH_ENTRY, "Entry", entry_anim, NULL, coll_none),
    ST(MH_DAMAGE, "Damage", damage_anim, damage_phys, coll_none),
    ST(MH_DAMAGE2, "Damage2", damage_anim, damage_phys, coll_none),
    ST(MH_WAITSWEEP, "WaitSweep", sweepwait_anim, melee_mh_phys_transn, coll_none),
    ST(MH_SWEEPLOOP, "SweepLoop", sweeploop_anim, sweeploop_phys, coll_none),
    ST(MH_SWEEPWAIT, "SweepWait", go_home_anim, melee_mh_phys_transn, coll_none),
    ST(MH_SLAP, "Slap", slap_anim, melee_mh_phys_transn, coll_none),
    ST(MH_WALK2, "Walk2", walk2_anim, melee_mh_phys_transn, coll_none),
    ST(MH_WALKLOOP, "WalkLoop", walkloop_anim, walkloop_phys, coll_none),
    ST(MH_WALKWAIT, "WalkWait", walkwait_anim, melee_mh_phys_transn, coll_none),
    ST(MH_WALKSHOOT, "WalkShoot", walkshoot_anim, melee_mh_phys_transn, coll_none),
    ST(MH_DRILL, "Drill", go_home_anim, drill_phys, coll_none),
    ST(MH_ROCKCRUSHUP, "RockCrushUp", rockup_anim, melee_mh_phys_transn, coll_none),
    ST(MH_ROCKCRUSHWAIT, "RockCrushWait", rockwait_anim, rockwait_phys, coll_none),
    ST(MH_ROCKCRUSHDOWN, "RockCrushDown", go_home_anim, melee_mh_phys_transn, coll_none),
    ST(MH_PAPERCRUSH, "PaperCrush", go_home_anim, paper_phys, coll_none),
    ST(MH_POKE1, "Poke1", poke1_anim, poke1_phys, coll_none),
    ST(MH_POKE2, "Poke2", poke2_anim, poke1_phys, coll_none),
    ST(MH_FINGERBEAMSTART, "FingerBeamStart", beamstart_anim, melee_mh_phys_transn, coll_none),
    ST(MH_FINGERBEAMLOOP, "FingerBeamLoop", beamloop_anim, melee_mh_phys_transn, coll_none),
    ST(MH_FINGERBEAMEND, "FingerBeamEnd", beamend_anim, melee_mh_phys_transn, coll_none),
    ST(MH_FINGERGUN1, "FingerGun1", gun1_anim, gun1_phys, coll_none),
    ST(MH_FINGERGUN2, "FingerGun2", gun2_anim, melee_mh_phys_transn, coll_none),
    ST(MH_FINGERGUN3, "FingerGun3", gun3_anim, melee_mh_phys_transn, coll_none),
    ST(MH_BACKAIRPLANE1, "BackAirplane1", plane1_anim, melee_mh_phys_transn, coll_none),
    ST(MH_BACKAIRPLANE2, "BackAirplane2", plane2_anim, plane2_phys, coll_none),
    ST(MH_BACKAIRPLANE3, "BackAirplane3", plane3_anim, melee_mh_phys_transn, coll_none),
    ST(MH_BACKPUNCH, "BackPunch", punch_anim, punch_phys, coll_none),
    ST(MH_BACKCRUSH, "BackCrush", crush_anim, crush_phys, coll_none),
    ST(MH_BACKDISAPPEAR, "BackDisappear", disappear_anim, melee_mh_phys_transn, coll_none),
    ST(MH_WAIT1_1, "Wait1_1", grabwait_anim, grabwait_phys, coll_none),
    ST(MH_GRAB, "Grab", grab_anim, melee_mh_phys_transn, coll_none),
    ST(MH_CANCEL, "Cancel", cancel_anim, move_to_target_phys, squeeze_coll),
    ST(MH_SQUEEZING0, "Squeezing0", squeezing_anim, move_to_target_phys, coll_none),
    ST(MH_SQUEEZING1, "Squeezing1", squeezing_anim, move_to_target_phys, coll_none),
    ST(MH_SQUEEZE, "Squeeze", squeeze_anim, move_to_target_phys, squeeze_coll),
    ST(MH_THROW, "Throw", throw_anim, melee_mh_phys_transn, coll_none),
    ST(MH_SLAM, "Slam", slam_anim, melee_mh_phys_transn, coll_none),
    ST(MH_FAIL, "Fail", fail_anim, move_to_target_phys, coll_none),
    ST(MH_TAGCRUSH, "TagCrush", tag_anim, melee_mh_phys_transn, coll_none),
    ST(MH_TAGAPPLAUD, "TagApplaud", tag_anim, melee_mh_phys_transn, coll_none),
    ST(MH_TAGROCKPAPER, "TagRockPaper", tag_anim, melee_mh_phys_transn, coll_none),
    ST(MH_WAIT1_2, "Wait1_2", wait12_anim, phys_move, wait12_coll),
    ST(MH_WAIT2_1, "Wait2_1", wait12_anim, phys_move, wait12_coll),
};

// --- the fighter ---------------------------------------------------------------------------------------------------------

// ref: ftmasterhand.c:ftMh_Init_OnLoad — the boss's flags (no_kb, no normal motion, not magnified, ...)
static void on_spawn(World *w, Entity *e)
{
    MhI *i = I(e);
    memset(i, 0, sizeof *i);
    i->wait = MH_WAIT1_0;
    i->cat = 0;
    i->last = MH_SWEEPLOOP;   // x2250
    i->max_hp = AI(w, e, A_HP0 + 4 * 2);   // Normal until the mode says otherwise (melee_boss_set_level)
    H(e)->no_kb = 1;
    X(e)->no_push = 1;
    wait_reload(w, e);
    Vec2 h = A2(w, e, A_HOME);
    e->posture.pos = e->posture.pos_prev = v3(h.x, h.y, 0.0F);
    i->home = e->posture.pos;
}

// ftMh_MS_341_8014FE10 (Fighter_Spawn): not stage 251, so the entry
static void on_spawned(World *w, Entity *e)
{
    entry_enter(w, e);
    e->posture.facing = -1;   // ftBossLib_8015C09C(gobj, -1)
    e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * -1.0);
    e->situation = SM_AIR;
}


// The defeat's frames in sm.inst[0..8): the tick the stamina ran out (+1; 0 while fighting), and the tick the hand left play (+1)
static u32 *DEFEAT(Entity *e) { return (u32 *)&e->sm.inst[0]; }
static const u32 *DEFEATC(const Entity *e) { return (const u32 *)&e->sm.inst[0]; }
u32 *melee_boss_defeat(Entity *e) { return DEFEAT(e); }

// ref: ft_0C8C.c:ftCo_800C8C84 — the stamina is gone: fn_800C8E74 puts the hand in Damage (the scene's case 7 starts the sequence)
// ref: gm_17C0.c:fn_8017C1A4 case 3: with half of the stamina left (and Classic's other conditions, boss.md §7) the scene brings Crazy Hand
static void boss_frame(World *w, Entity *e)
{
    if (DEFEATC(e)[0] || e->sm.id < MS_COUNT) return;
    MhI *i = I(e);
    if (e->fighter.percent >= (f32)i->max_hp) {
        DEFEAT(e)[0] = w->tick + 1;
        i->role = MH_ROLE_FIGHT;   // (it was down before the other hand came: the sequence ends the fight)
        defeat_enter(w, e);
    } else if (i->role == MH_ROLE_BRINGS_CH && (f32)i->max_hp - e->fighter.percent <= 0.5F * (f32)i->max_hp) {
        i->role = MH_ROLE_FIGHT;
        Entity *ch = melee_boss_hand(w, MELEE_FT_CRAZYHAND);
        if (ch) melee_ch_arrive(w, ch);
    }
}

// ref: ftCo_800D4F24 — ftCo_800D331C and ftCo_800BFD04: the hand sleeps (untouchable, not drawn, not stepped)
void melee_boss_gone(World *w, Entity *e)
{
    DEFEAT(e)[1] = w->tick + 1;
    H(e)->dead = 1;
    X(e)->invisible = 1;
    e->kind = SM_KIND_DORMANT;
}

const MeleeSpecials kMeleeSpecialsMasterHand = {
    .per_frame = boss_frame,
    .items = kItems,
    .nitems = SM_ARRAY_COUNT(kItems),
    .states = kMhStates,
    .nstates = SM_ARRAY_COUNT(kMhStates),
    .on_spawn = on_spawn,
    .on_spawned = on_spawned,
    .callback = mh_callback,
    .boss = true,
};

// --- what the rest of the engine asks of the bosses --------------------------------------------------------------------------

Entity *melee_boss_hand(World *w, s32 kind)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if ((e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->game == SM_GAME_MELEE && melee_char(w, e)->base.kind == kind) return e;
    }
    return NULL;
}
static const Entity *hand_c(const World *w, s32 kind) { return melee_boss_hand((World *)w, kind); }
// Crazy Hand on its way (parked: part of the match, not of the fight yet)
static bool parked(const Entity *e) { return IC(e)->role == MH_ROLE_PARKED; }

// ref: ftbosslib.c:ftBossLib_8015C2E0 / 8015C31C: the other hand's motion is its Damage or Damage2. Without a Master Hand in the match (the
// Crazy Hand alone) it counts as down, which the game never has (boss.md §7: divergence melee.boss.ch-alone)
bool melee_boss_mh_down(World *w)
{
    Entity *m = melee_boss_hand(w, MELEE_FT_MASTERHAND);
    return !m || m->sm.id == MH_DAMAGE || m->sm.id == MH_DAMAGE2;
}
// ref: ftbosslib.c:ftBossLib_8015C358: it is_sleeping (the defeated hand left play)
bool melee_boss_mh_gone(World *w)
{
    Entity *m = melee_boss_hand(w, MELEE_FT_MASTERHAND);
    return !m || DEFEATC(m)[1] != 0;
}
bool melee_boss_ch_down(World *w)
{
    Entity *c = melee_boss_hand(w, MELEE_FT_CRAZYHAND);
    return c && !parked(c) && (c->sm.id == CH_DAMAGE || c->sm.id == CH_DAMAGE2);
}
bool melee_boss_ch_gone(World *w)
{
    Entity *c = melee_boss_hand(w, MELEE_FT_CRAZYHAND);
    return c && !parked(c) && DEFEATC(c)[1] != 0;
}

// ref: ftbosslib.c:ftBossLib_8015C5F8
void melee_boss_voice(World *w, Entity *e) { SFX(w, e, 0x4E21A + randi(w, e, "mh_voice", 4)); }

// Master Hand's special attributes, whichever hand is in the match (the Crazy Hand alone has only its data loaded)
static const u8 *mh_attrs(const World *w)
{
    const MatchAssets *a = world_assets(w);
    for (u32 i = 0; i < a->nchars; i++) {
        const CharData *c = a->chars[i];
        if (c && c->game == SM_GAME_MELEE && c->kind == MELEE_FT_MASTERHAND)
            return data_ptr(world_data(w, SM_GAME_MELEE), ((const MeleeChar *)c)->ext_attr);
    }
    return NULL;
}
// ref: ftbosslib.c:ftBossLib_8015C530 — the stamina by difficulty: x0 .. x10 for levels 0..4, x14 above
s32 melee_boss_stamina(const World *w, s32 level)
{
    static const u8 kOff[7] = { 0x0, 0x4, 0x8, 0xC, 0x10, 0x14, 0x14 };
    const u8 *a = mh_attrs(w);
    return a ? be_s32(a + kOff[level < 0 ? 0 : level > 6 ? 6 : level]) : 0;
}
// ref: ftbosslib.c:ftBossLib_8015C74C / 8015C7EC / 8015C88C / 8015C92C / 8015C9CC
s32 melee_boss_seq(const World *w, s32 which)
{
    const u8 *a = mh_attrs(w);
    return a && which >= 0 && which < 5 ? be_s32(a + A_SEQ_A + 4 * which) : -1;
}

void melee_mh_phys_transn(World *w, Entity *e) { phys_transn(w, e); }

void melee_boss_force(World *w, s32 state)
{
    Entity *e = melee_boss_hand(w, MELEE_FT_MASTERHAND);
    if (!e || e->kind != SM_KIND_FIGHTER || (e->sm.id != MH_WAIT1_0 && e->sm.id != MH_WAIT2_0)) return;
    for (s32 k = 0; k < (s32)SM_ARRAY_COUNT(kStates); k++)
        if (kStates[k] == state) {
            I(e)->last = (s16)state;
            start_attack(w, e, state);
            return;
        }
}
static void move_to_target_phys(World *w, Entity *e) { move_to_target(w, e); }

void melee_boss_set_level(World *w, Entity *e, s32 level, s32 hp)
{
    I(e)->max_hp = hp > 0 ? hp : melee_boss_stamina(w, level);
}

s32 melee_boss_hand_hp(const World *w, s32 kind, s32 *max_hp)
{
    const Entity *e = hand_c(w, kind);
    if (!e || (kind == MELEE_FT_CRAZYHAND && parked(e))) return -1;
    s32 hp = IC(e)->max_hp - (s32)e->fighter.percent;   // Player_GetRemainingHP: stamina - damage, at least 0
    if (max_hp) *max_hp = IC(e)->max_hp;
    return hp > 0 ? hp : 0;
}
s32 melee_boss_hp(const World *w, s32 *max_hp)
{
    s32 hp = -1, mx = 0;
    for (s32 k = MELEE_FT_MASTERHAND; k <= MELEE_FT_CRAZYHAND; k++) {
        s32 m = 0, h = melee_boss_hand_hp(w, k, &m);
        if (h < 0) continue;
        hp = (hp < 0 ? 0 : hp) + h;
        mx += m;
    }
    if (max_hp) *max_hp = mx;
    return hp;
}

// The phase of the fight, the scene's cases 3 / 4 / 5 (fighting) and 7 (the last hand down: x164 frames, then x16C, then x174 of the screen
// flashes, the match's end at their end; ref: gm_17C0.c:fn_8017C1A4 with the attributes ftBossLib_8015C74C / 8015C88C / 8015C9CC). A hand
// still on its way is part of the fight while Master Hand stands; Master Hand down before it came ends it (case 3).
s32 melee_boss_phase(const World *w)
{
    u32 t0 = 0;
    bool any = false, up = false;
    for (s32 k = MELEE_FT_MASTERHAND; k <= MELEE_FT_CRAZYHAND; k++) {
        const Entity *e = hand_c(w, k);
        if (!e || parked(e)) continue;
        any = true;
        u32 t = DEFEATC(e)[0];
        if (!t) up = true;
        else if (t > t0) t0 = t;
    }
    if (!any) return MELEE_BOSS_NONE;
    if (up) return MELEE_BOSS_FIGHT;
    s32 len = melee_boss_seq(w, 0) + melee_boss_seq(w, 2) + melee_boss_seq(w, 4);
    return w->tick + 1 >= t0 + (u32)(len > 0 ? len : 0) ? MELEE_BOSS_OVER : MELEE_BOSS_DEFEATED;
}

s32 melee_boss_kinds(s32 boss, s32 out[2])
{
    switch (boss - 1) {
    case MELEE_FT_MASTERHAND: out[0] = MELEE_FT_MASTERHAND; return 1;
    case MELEE_FT_CRAZYHAND: out[0] = MELEE_FT_CRAZYHAND, out[1] = MELEE_FT_MASTERHAND; return 2;   // (Master Hand's stamina table)
    case MELEE_BOSS_HANDS: out[0] = MELEE_FT_MASTERHAND, out[1] = MELEE_FT_CRAZYHAND; return 2;
    default: return 0;
    }
}

// ref: gm_17C0.c:fn_8017C71C — the stamina is ftBossLib_8015C530's for both hands (Player_SetOtherStamina(2, xC); fn_8017C0C8's hp = xC)
Entity *melee_boss_spawn(World *w, CharId chr, s32 level, s32 hp)
{
    Entity *e = melee_spawn_fighter(w, chr, SM_MAX_PORTS - 1, v3(0.0F, 0.0F, 0.0F), -1);
    if (!e) return NULL;
    melee_boss_set_level(w, e, level, hp);
    return e;
}

Entity *melee_boss_start(World *w, s32 boss, const CharId chr[2], s32 level, s32 hp)
{
    s32 kinds[2];
    s32 n = melee_boss_kinds(boss, kinds);
    if (!n) return NULL;
    if (boss - 1 == MELEE_FT_CRAZYHAND) return melee_boss_spawn(w, chr[0], level, hp);
    Entity *mh = melee_boss_spawn(w, chr[0], level, hp);
    if (mh && boss - 1 == MELEE_BOSS_HANDS) {
        I(mh)->role = MH_ROLE_BRINGS_CH;
        if (!melee_boss_spawn(w, chr[1], level, hp)) I(mh)->role = MH_ROLE_FIGHT;   // (the second hand parks itself: melee_ft_crazyhand.c)
    }
    return mh;
}
