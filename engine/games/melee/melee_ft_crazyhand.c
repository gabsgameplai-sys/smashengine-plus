// melee_ft_crazyhand.c — Crazy Hand, the boss that joins Master Hand (research/melee/boss.md §7).
//
// A Melee fighter kind (kind 32 of kMeleeFighters, FighterKind 28 of the game) like Master Hand (melee_ft_masterhand.c, whose boss library
// this uses): the states 341..389 of ftCh_Init_MotionStateTable with the decomp's Anim / Phys / Coll callbacks, its own decision code, its
// grab family and the combined attacks it shares with Master Hand's Tag states.
//
// ref: melee src/melee/ft/kinds/ftCrazyHand/*.c, src/melee/ft/ftbosslib.c, src/melee/gm/gm_17C0.c:fn_8017C1A4.
// The decomp names the table's rows with Master Hand's states (ftMh_MS_*: Entry for the first slap, Damage for the sweep's wind-up, Poke1
// for the beam, Wait1_1 for the back crush ...) and keeps their numbers: a state is the table's row and its animation is PlCh.dat's
// action 295 + the row, the real states are melee_ft_crazyhand.h's. Each function below cites the decomp's function by its name (the file
// names are shifted against their contents, as Master Hand's are).
//
// Not simulated (boss.md §7): the entrance's camera sequence (ftCh_GrabUnk1_8015B2C0), the scene's pauses and slow motion, the rest of
// Classic's rule for the hand's coming (difficulty, continues, the clock).
#include "melee_ft_crazyhand.h"

#include "melee_hit.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SFX(w, e, id) melee_sfx_play(w, e, id, 127, 64)
enum { CH_SM_BASE = 295 };   // ftCo_SM_Count: a state's subaction is its row (msid - 341) + 295
enum { MOVE_DEFAULT_ = 1 };

// ftCrazyHand_DatAttrs (types.h): the offsets read here, by the decomp's field names
enum {
    A_WAIT_BASE = 0x0, A_WAIT_MIN = 0x4, A_WAIT_MAX = 0x8, A_FORCE_COUNT = 0xC, A_SPEED = 0x10, A_STOP = 0x14, A_HOME = 0x18,
    A_SLAP_Y = 0x20, A_SWEEP_Y = 0x24, A_SWEEP_DX = 0x28, A_WRITHE = 0x2C, A_SPIDER = 0x34, A_SPIDER_END_X = 0x3C, A_SPIDER_SPEED = 0x40,
    A_DRILL_CHASE = 0x44, A_DRILL_FR = 0x48, A_DRILL_POS = 0x4C, A_POKE_MAX = 0x54, A_POKE_MIN = 0x58, A_POKE_DX = 0x5C,
    A_ROCK_WAIT = 0x64, A_ROCK_CHASE = 0x68, A_ROCK_POS = 0x6C, A_PAPER_FROM = 0x74, A_PAPER_TO = 0x78, A_PAPER_CHASE = 0x7C,
    A_PAPER_POS = 0x80, A_BEAM_C = 0x88, A_BEAM_R = 0x90, A_BOMB_POS = 0x98, A_GRAB_DX = 0xC0, A_GRAB_DY = 0xC4, A_GRAB_FRAMES = 0xC8,
    A_GRAB_RATE = 0xCC, A_SQUEEZE_POS = 0xD0, A_CANCEL_FR = 0xD8, A_BACK_CHASE = 0xDC, A_PLANE2_Y = 0xE0, A_PLANE3_POS = 0xE4,
    A_PUNCH_Y = 0xEC, A_PUNCH_FR = 0xF0, A_CRUSH_Y = 0xF4, A_CRUSH_FR = 0xF8, A_CRUSH_SCL = 0xFC, A_CRUSH_STEPS = 0x100,
    A_TAG0 = 0x104, A_TAG1 = 0x10C, A_TAG2 = 0x114, A_DMG_SND1 = 0x124, A_DMG_SND2 = 0x128, A_DMG_VY = 0x12C, A_DMG_AY = 0x130,
    A_DMG_VZ = 0x134, A_DMG_AZ = 0x138, A_DMG_FRAMES = 0x13C,
};
static f32 AF(const World *w, const Entity *e, u32 off) { return be_f32(melee_special_attr(w, e) + off); }
static s32 AI(const World *w, const Entity *e, u32 off) { return be_s32(melee_special_attr(w, e) + off); }
static f32 AIF(const World *w, const Entity *e, u32 off) { return (f32)AI(w, e, off); }   // an int word the game stores into a float
static Vec2 A2(const World *w, const Entity *e, u32 off) { return (Vec2){ AF(w, e, off), AF(w, e, off + 4) }; }

static MhI *I(Entity *e) { return (MhI *)&e->sm.inst[16]; }
// The state's motion vars (Fighter.mv.ch.unk0 / unk13 / grab ...), sm.vars 0..63 (24..39: the beams' item handles, melee_mh_beams_*)
enum { V_CNT = 0, V_TIME = 4, V_CAUGHT = 8, V_CANCEL = 12, V_FOLLOW = 16, V_SND1 = 40, V_SND2 = 44, V_CRSTEP = 52, V_CRORIG = 56, V_CRTIME = 60 };
// x0 / x8 / x20 / x24 / unk13.x4 / ch_dmg.x60 / x64 / ch_backcrush.x44 / x50 / x5C

static void move_to_target_phys(World *w, Entity *e);
static void go_home(World *w, Entity *e);

// What the hand does on arriving at the target of ftCh_GrabUnk1_8015BA34
enum ChCb {
    CB_NONE, CB_WAITEND, CB_SLAP, CB_SWEEP, CB_WRITHE, CB_SPIDER, CB_ROCK, CB_PAPER, CB_DRILL, CB_BEAM, CB_BOMB, CB_BACKPUNCH, CB_BACKCRUSH,
    CB_TAGWAIT
};

static void enter(World *w, Entity *e, s32 ms)   // Fighter_ChangeMotionState(.., Ft_MF_None, 0, 1, 0, 0) and ftAnim_8006EBA4
{
    melee_change_motion(w, e, ms, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}
static void change_at(World *w, Entity *e, s32 ms, f32 start) { melee_change_motion(w, e, ms, MF_NONE, start, 1.0F, 0.0F); }
static void stop(Entity *e) { SELF(e) = v3(0.0F, 0.0F, 0.0F); }
static f32 randf(World *w, Entity *e, const char *why) { return (f32)rng_gameplay(w, entity_index(w, e), why, 1u << 23) * (1.0F / 8388608.0F); }
static s32 randi(World *w, Entity *e, const char *why, s32 n) { return n > 0 ? (s32)rng_gameplay(w, entity_index(w, e), why, (u32)n) : 0; }

// ref: ft_084E.c:ft_80085134 (the animation's root motion is the velocity) and ftCrazyHand/inlines.h:ftCh_UpdateBossMotion (and on to the target)
static void phys_transn(World *w, Entity *e) { melee_mh_phys_transn(w, e); }
static void move_to_target(World *w, Entity *e)
{
    MhI *i = I(e);
    phys_transn(w, e);
    melee_boss_chase(w, e, i->tgt, &i->dist, AF(w, e, A_STOP), AF(w, e, A_SPEED));
}
static void move_to_target_phys(World *w, Entity *e) { move_to_target(w, e); }
// ...the same without the root motion, ftBossLib_8015BE40 alone, toward `p` now (a poke, the grab's approach: a local distance)
static void follow(World *w, Entity *e, Vec3 p)
{
    f32 dist;
    melee_boss_chase(w, e, p, &dist, AF(w, e, A_STOP), AF(w, e, A_SPEED));
}
// ... its Coll: arrived (x18 == 0), stopped
static void arrive_coll(World *w, Entity *e)
{
    (void)w;
    if (I(e)->dist == 0.0F) stop(e);
}
static void coll_none(World *w, Entity *e) { (void)w, (void)e; }

// --- ftcrazyhandwait10.c, ftcrazyhandtagcancel.c: Wait, moving to where an attack starts, going home --------------------------------

// ref: ftbosslib.c:ftBossLib_8015BD24 — the frames to the next attack ((x0 / level + Randi(x8 - x4) + x4) / rate, level 1, rate 1)
static void wait_reload(World *w, Entity *e)
{
    I(e)->timer = (f32)(AI(w, e, A_WAIT_BASE) + randi(w, e, "ch_wait", AI(w, e, A_WAIT_MAX) - AI(w, e, A_WAIT_MIN)) + AI(w, e, A_WAIT_MIN));
}

// ref: ftcrazyhandwait10.c:ftCh_Init_80156018 / ftCh_Init_801560D8 (and the inlines doAnim0 / doAnim1): the Wait states
static void remember_or_restore(Entity *e)
{
    MhI *i = I(e);
    if (e->sm.id == CH_WAIT1_0 || e->sm.id == CH_WAIT2_0) e->posture.pos = i->home;
    else i->home = e->posture.pos;
}
static void to_wait1(World *w, Entity *e)
{
    MhI *i = I(e);
    remember_or_restore(e);
    change_at(w, e, CH_WAIT1_0, i->wait == CH_WAIT1_3 ? X(e)->anim_frame : 0.0F);
    i->wait = CH_WAIT1_0;
}
static void to_wait2(World *w, Entity *e)
{
    MhI *i = I(e);
    remember_or_restore(e);
    change_at(w, e, CH_WAIT2_0, i->wait == CH_WAIT2_1 ? X(e)->anim_frame : 0.0F);
    i->wait = CH_WAIT2_0;
}

// ref: ftcrazyhandtagcancel.c:ftCh_GrabUnk1_8015B8FC / 8015B998 / 8015BA34 — go to `tgt`, then run `cb`
static void moving1(World *w, Entity *e)
{
    MhI *i = I(e);
    if (i->wait == CH_WAIT1_0 || i->wait == CH_WAIT1_3) {
        change_at(w, e, CH_WAIT1_3, X(e)->anim_frame);
    } else {
        change_at(w, e, CH_WAIT1_3, 0.0F);
        melee_anim_step(w, e);
    }
    i->wait = CH_WAIT1_3;
}
static void moving2(World *w, Entity *e)
{
    MhI *i = I(e);
    if (i->wait == CH_WAIT2_0 || i->wait == CH_WAIT2_1) {
        change_at(w, e, CH_WAIT2_1, X(e)->anim_frame);
    } else {
        change_at(w, e, CH_WAIT2_1, 0.0F);
        melee_anim_step(w, e);
    }
    i->wait = CH_WAIT2_1;
}
static void move_then(World *w, Entity *e, s32 cb, Vec3 tgt)
{
    MhI *i = I(e);
    if (i->wait == CH_WAIT2_0) moving2(w, e);
    else moving1(w, e);
    i->cb = (s16)cb;
    i->tgt = tgt;
}
// ref: ftCh_GrabUnk1_8015BC88 — back to the resting place (x18, x1C), then Wait (ftCh_Init_80156198)
static void go_home(World *w, Entity *e)
{
    V(e, V_CAUGHT) = 0;
    Vec2 h = A2(w, e, A_HOME);
    I(e)->wait = CH_WAIT1_3;
    move_then(w, e, CB_WAITEND, v3(h.x, h.y, 0.0F));
}
static void moving_anim(World *w, Entity *e)   // ftCh_TagCancel_Anim (both moving Waits): the animation loops in Wait1_3
{
    if (!melee_anim_remaining(e)) {
        I(e)->wait = CH_WAIT1_3;
        enter(w, e, CH_WAIT1_3);
    }
}

// --- the attacks' entries (the callbacks of 8015BA34, by the fn_ / ftCh_Init_ they are named) ----------------------------------------

static void slap_enter(World *w, Entity *e)                       // fn_80156F6C
{
    enter(w, e, CH_SLAP);
    e->posture.pos.y = AF(w, e, A_SLAP_Y);
}
static void sweep_enter(World *w, Entity *e) { enter(w, e, CH_WAITSWEEP); }          // fn_80157080
static void sweeploop_enter(World *w, Entity *e)                                    // ftCh_Init_80157170
{
    I(e)->tgt = v3(e->posture.pos.x - AF(w, e, A_SWEEP_DX), AF(w, e, A_SWEEP_Y), 0.0F);
    enter(w, e, CH_SWEEPLOOP);
    SFX(w, e, 0x4E207);
}
static void writhe_enter(World *w, Entity *e) { enter(w, e, CH_WRITHE); }            // fn_8015746C
static void spiderstart_enter(World *w, Entity *e) { enter(w, e, CH_SPIDERSTART); }  // fn_8015755C
static void rock_enter(World *w, Entity *e) { enter(w, e, CH_ROCKUP); }              // fn_801578E8
static void paper_enter(World *w, Entity *e) { enter(w, e, CH_PAPER); V(e, V_CNT) = 0; }   // fn_80157C50
static void drill_enter(World *w, Entity *e) { enter(w, e, CH_DRILL); V(e, V_CNT) = 107; } // fn_80158144
static void poke_enter(World *w, Entity *e)                                          // ftCh_Init_80157DF8
{
    enter(w, e, CH_POKE1);
    V(e, V_CNT) = AI(w, e, A_POKE_MIN) + randi(w, e, "ch_poke", AI(w, e, A_POKE_MAX) - AI(w, e, A_POKE_MIN));
    V(e, V_FOLLOW) = 0;
}
static void beam_enter(World *w, Entity *e) { enter(w, e, CH_BEAMSTART); }           // fn_801582D8
static void bomb_enter(World *w, Entity *e)                                          // fn_801587B0
{
    melee_change_motion(w, e, CH_BOMB, MF_NONE, 0.0F, 1.0F, 0.0F);   // (no anim step: the script's marks start with the next frame)
    CMD_VAR(e, 0) = CMD_VAR(e, 1) = CMD_VAR(e, 2) = CMD_VAR(e, 3) = 0;
}
// ref: ftCh_Init_801597F0 — the Back attacks vanish first, then `cb` brings the hand back where it hits
static void disappear_enter(World *w, Entity *e, s32 cb)
{
    enter(w, e, CH_DISAPPEAR);
    I(e)->cb = (s16)cb;
}
static void backpunch_enter(World *w, Entity *e)                                     // fn_80159908
{
    enter(w, e, CH_BACKPUNCH);
    V(e, V_CNT) = AI(w, e, A_PUNCH_FR);
    e->posture.pos.x = melee_boss_target(w, e).x;
    e->posture.pos.y = AF(w, e, A_PUNCH_Y);
    stop(e);
}
static void backcrush_enter(World *w, Entity *e)                                     // fn_80159AA4
{
    enter(w, e, CH_BACKCRUSH);
    e->posture.pos.x = melee_boss_target(w, e).x;
    e->posture.pos.y = AIF(w, e, A_CRUSH_Y);
    stop(e);
    V(e, V_CNT) = AI(w, e, A_CRUSH_FR);
    V(e, V_CRTIME) = AI(w, e, A_CRUSH_STEPS);
    // the hand grows from a small size back to its own over x100 frames (HSD_JObjSetScale on the root)
    f32 s = e->pose.bone[0].s.x, from = AF(w, e, A_CRUSH_SCL);
    VF(e, V_CRORIG) = s;
    VF(e, V_CRSTEP) = (s - from) / (f32)AI(w, e, A_CRUSH_STEPS);
    e->pose.bone[0].s = v3(from, from, from);
    CMD_VAR(e, 0) = 1;
}
static void airplane_enter(World *w, Entity *e) { enter(w, e, CH_AIRPLANE1); }       // ftCh_Init_80159F40
static void tagwait_enter(World *w, Entity *e)                                       // fn_8015AAC8 (in the animation's frame, not stepped)
{
    change_at(w, e, CH_TAGWAIT, X(e)->anim_frame);
}
static void grab_approach_enter(World *w, Entity *e)   // ftCh_Init_80158B3C: Wait1_1 at the animation's frame, faster, for x C8 frames
{
    change_at(w, e, CH_WAIT1_1, X(e)->anim_frame);
    melee_set_anim_rate(e, AF(w, e, A_GRAB_RATE));
    V(e, V_TIME) = (s32)AF(w, e, A_GRAB_FRAMES);   // (a float word: xC4_pos.y)
}

static void run_cb(World *w, Entity *e, s32 cb)
{
    switch (cb) {
    case CB_WAITEND: {   // ftCh_Init_80156198
        CMD_VAR(e, 1) = 0;
        if (I(e)->wait == CH_WAIT2_1) to_wait2(w, e);
        else to_wait1(w, e);
        break;
    }
    case CB_SLAP: slap_enter(w, e); break;
    case CB_SWEEP: sweep_enter(w, e); break;
    case CB_WRITHE: writhe_enter(w, e); break;
    case CB_SPIDER: spiderstart_enter(w, e); break;
    case CB_ROCK: rock_enter(w, e); break;
    case CB_PAPER: paper_enter(w, e); break;
    case CB_DRILL: drill_enter(w, e); break;
    case CB_BEAM: beam_enter(w, e); break;
    case CB_BOMB: bomb_enter(w, e); break;
    case CB_BACKPUNCH: backpunch_enter(w, e); break;
    case CB_BACKCRUSH: backcrush_enter(w, e); break;
    case CB_TAGWAIT: tagwait_enter(w, e); break;
    default: break;
    }
}
static void moving_coll(World *w, Entity *e)   // ftCh_TagCancel_Coll (both moving Waits): on arriving, stop and run the callback
{
    MhI *i = I(e);
    if (i->dist == 0.0F) {
        stop(e);
        if (i->cb) run_cb(w, e, i->cb);
    }
}

// --- ftCh_Wait1_0_Anim: the decision (a boss has no pad) ---------------------------------------------------------------------------

// ftCh_Init_803D4878: the 18 attacks (the state each is started by; boss.md §7 names them), the 6 categories (first, count) and the next
// category's table (5 each)
static const u16 kStates[18] = { CH_SLAP, CH_SWEEPLOOP, CH_WRITHE, CH_SPIDERLOOP, CH_ROCKUP, CH_PAPER, CH_POKE1, CH_DRILL, CH_BACKPUNCH,
                                 CH_BACKCRUSH, CH_AIRPLANE1, CH_BEAMLOOP, CH_BOMB, CH_THROW, CH_SLAM, CH_TAGCRUSH, CH_TAGAPPLAUD,
                                 CH_TAGROCKPAPER };
static const u8 kCat[6][2] = { { 0, 4 }, { 4, 4 }, { 8, 3 }, { 11, 2 }, { 13, 2 }, { 15, 3 } };
static const u8 kNext[6][5] = { { 1, 2, 3, 4, 5 }, { 0, 2, 3, 4, 5 }, { 0, 1, 3, 4, 5 }, { 0, 1, 2, 4, 5 }, { 0, 1, 2, 3, 5 }, { 0, 1, 2, 3, 4 } };

static Vec3 pos3(Vec2 p) { return v3(p.x, p.y, 0.0F); }

static void start_attack(World *w, Entity *e, s32 st)
{
    switch (st) {
    case CH_SLAP: move_then(w, e, CB_SLAP, v3(melee_boss_floor_end(w, false), AF(w, e, A_SLAP_Y), 0.0F)); break;     // Slap
    case CH_SWEEPLOOP: move_then(w, e, CB_SWEEP, v3(melee_boss_floor_end(w, false), AF(w, e, A_SWEEP_Y), 0.0F)); break;   // Sweep
    case CH_WRITHE: move_then(w, e, CB_WRITHE, pos3(A2(w, e, A_WRITHE))); break;
    case CH_SPIDERLOOP: move_then(w, e, CB_SPIDER, pos3(A2(w, e, A_SPIDER))); break;
    case CH_ROCKUP: move_then(w, e, CB_ROCK, pos3(A2(w, e, A_ROCK_POS))); break;
    case CH_PAPER: move_then(w, e, CB_PAPER, pos3(A2(w, e, A_PAPER_POS))); break;
    case CH_POKE1: poke_enter(w, e); break;
    case CH_DRILL: move_then(w, e, CB_DRILL, pos3(A2(w, e, A_DRILL_POS))); break;
    case CH_BEAMLOOP: {
        Vec2 c = A2(w, e, A_BEAM_C), r = A2(w, e, A_BEAM_R);
        f32 rx = randf(w, e, "ch_beam_x"), ry = randf(w, e, "ch_beam_y");
        move_then(w, e, CB_BEAM, v3(r.x * rx * 2.0F + c.x - r.x, r.y * ry * 2.0F + c.y - r.y, 0.0F));
        break;
    }
    case CH_BOMB: move_then(w, e, CB_BOMB, pos3(A2(w, e, A_BOMB_POS))); break;
    case CH_BACKPUNCH: disappear_enter(w, e, CB_BACKPUNCH); break;
    case CH_BACKCRUSH: disappear_enter(w, e, CB_BACKCRUSH); break;
    case CH_AIRPLANE1: airplane_enter(w, e); break;
    case CH_THROW:
    case CH_SLAM: grab_approach_enter(w, e); break;
    case CH_TAGCRUSH: move_then(w, e, CB_TAGWAIT, pos3(A2(w, e, A_TAG0))); break;       // Master Hand joins in
    case CH_TAGAPPLAUD: move_then(w, e, CB_TAGWAIT, pos3(A2(w, e, A_TAG1))); break;
    case CH_TAGROCKPAPER: move_then(w, e, CB_TAGWAIT, pos3(A2(w, e, A_TAG2))); break;
    default: break;
    }
}

static void wait_anim(World *w, Entity *e)   // ftCh_Wait1_0_Anim (the non-human branch)
{
    MhI *i = I(e);
    if (CMD_VAR(e, 1) != 0) {   // the script's voice
        melee_boss_voice(w, e);
        CMD_VAR(e, 1) = 0;
    }
    if (--i->timer < 0.0F) {
        wait_reload(w, e);
        s32 tmp;
        if (i->count == AI(w, e, A_FORCE_COUNT)) {
            i->count = 0;
            tmp = 2;
        } else {
            // a Master Hand that is down (or not there) leaves out the last of five next categories, the combined attack
            tmp = kNext[i->cat >= 0 && i->cat < 6 ? i->cat : 0][randi(w, e, "ch_pick", melee_boss_mh_down(w) ? 4 : 5)];
            if (tmp == 2) i->count = 0;
            else i->count++;
        }
        s32 st = kStates[kCat[tmp][0] + randi(w, e, "ch_attack", kCat[tmp][1])];
        i->cat = (s8)tmp;
        i->last = (s16)st;
        start_attack(w, e, st);
    } else if (!melee_anim_remaining(e)) {
        if (e->sm.id == CH_WAIT1_0) to_wait2(w, e);                                // doAnim0
        else if (e->sm.id == CH_WAIT2_0) {                                          // doAnim1
            if (i->wait == CH_WAIT2_1) to_wait2(w, e);
            else to_wait1(w, e);
        }
    }
}

// --- Entry, Damage (the defeat) ----------------------------------------------------------------------------------------

// ref: ftcrazyhandgrabunk1b174.c:ftCh_GrabUnk1_8015B174 — Fighter_Spawn's entry (not stage 251: ftCh_Init_80155FCC), its sound and facing
static void entry_start(World *w, Entity *e)
{
    enter(w, e, CH_ENTRY);
    Vec2 h = A2(w, e, A_HOME);
    e->posture.pos = v3(h.x, h.y, 0.0F);
    SFX(w, e, 320002);
    e->posture.facing = 1;   // ftBossLib_8015C09C(gobj, 1)
    e->pose.bone[0].r[1] = (f32)MELEE_PI_2;
    e->situation = SM_AIR;
}
static void entry_anim(World *w, Entity *e)   // ftCh_TagFail_Anim (the table's row of Entry): then Wait via the way home
{
    if (!melee_anim_remaining(e)) {
        I(e)->wait = CH_WAIT1_0;
        go_home(w, e);
    }
}

// ref: ftcrazyhandtaggrab.c:ftCh_GrabUnk1_8015ADD0 — the stamina is gone (fn_800C8E74): the defeat
static void defeat_enter(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    H(e)->hitlag_partner = -1;   // (a combined attack in progress ends with it)
    stop(e);
    melee_mh_beams_end(w, e);   // the beams and their sounds
    if (V(e, V_CAUGHT)) {       // ftCh_GrabUnk1_8015B800: a held fighter is let go
        Entity *v = H(e)->victim >= 0 && H(e)->victim < w->nentities ? &w->entities[H(e)->victim] : NULL;
        if (v) {
            X(v)->invisible = 0;
            v->posture.facing = -v->posture.facing;
            melee_capturecut_enter(w, v);
        }
    }
    SELF(e).y = AF(w, e, A_DMG_VY);
    SELF(e).z = AF(w, e, A_DMG_VZ);
    V(e, V_TIME) = (s32)AF(w, e, A_DMG_FRAMES);
    melee_change_motion(w, e, CH_DAMAGE, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    SFX(w, e, 0x4E217);
    SFX(w, e, 0x4E219);
    V(e, V_SND1) = 0;
    V(e, V_SND2) = 0;
}
static void damage_anim(World *w, Entity *e)   // ftCh_TagGrab_Anim / ftCh_TagSqueeze_Anim (the rows of Damage and Damage2)
{
    if (CMD_VAR(e, 0)) {
        if (++V(e, V_SND1) <= AI(w, e, A_DMG_SND1)) SFX(w, e, 530002);
        else if (++V(e, V_SND2) <= AI(w, e, A_DMG_SND2)) SFX(w, e, 530003);
        CMD_VAR(e, 0) = 0;
    }
    if (V(e, V_TIME) > 0 && !melee_anim_remaining(e)) enter(w, e, CH_DAMAGE2);
    if (--V(e, V_TIME) == 0) melee_boss_gone(w, e);   // ftCo_800D4F24
}
static void damage_phys(World *w, Entity *e)   // ftCh_TagGrab_Phys
{
    SELF(e).y += AF(w, e, A_DMG_AY);
    SELF(e).z += AF(w, e, A_DMG_AZ);
}

// --- the attacks' states (each: its Anim, Phys, Coll) -----------------------------------------------------------------------------

static void go_home_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) go_home(w, e); }   // the states that end by going home

// the Sweep: Waitharau (WaitSweep), then Harauloop (SweepLoop) along the floor, Harauwait (SweepWait)
static void waitsweep_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) sweeploop_enter(w, e); }   // ftCh_Damage_Anim
static void sweeploop_anim(World *w, Entity *e)   // ftCh_Damage2_Anim: to the floor's right end, else once more
{
    if (!melee_anim_remaining(e)) {
        if (e->posture.pos.x > melee_boss_floor_end(w, true)) enter(w, e, CH_SWEEPWAIT);   // ftCh_Init_8015737C
        else sweeploop_enter(w, e);
    }
}

// the spider walk (Kumo): Kumostart, Kumo along the floor at x40 per frame until x3C, Kumoend
static void spiderstart_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) enter(w, e, CH_SPIDERLOOP); }   // ftCh_Init_8015764C
static void spiderloop_anim(World *w, Entity *e)   // ftCh_Slap_Anim and its accessory (fn_801577B4)
{
    if (!melee_anim_remaining(e)) enter(w, e, CH_SPIDERLOOP);
    if (e->posture.pos.x > AF(w, e, A_SPIDER_END_X)) {
        SELF(e).x = 0.0F;
        enter(w, e, CH_SPIDEREND);   // ftCh_Init_801577F8
    }
}
static void spiderloop_phys(World *w, Entity *e)   // ftCh_Slap_Phys
{
    phys_transn(w, e);
    SELF(e).x += AF(w, e, A_SPIDER_SPEED);
}

// the rock (Gootsubusu): up, a wait over the opponent, down
static void rockup_anim(World *w, Entity *e)   // ftCh_WalkLoop_Anim
{
    if (!melee_anim_remaining(e)) {
        enter(w, e, CH_ROCKWAIT);   // ftCh_Init_801579F4
        V(e, V_TIME) = AI(w, e, A_ROCK_WAIT);
    }
}
static void rockwait_anim(World *w, Entity *e)   // ftCh_WalkWait_Anim
{
    if (!--V(e, V_TIME)) {
        SELF(e).x = 0.0F;
        enter(w, e, CH_ROCKDOWN);   // ftCh_Init_80157B58
    }
    if (e->sm.id == CH_ROCKWAIT && !melee_anim_remaining(e)) enter(w, e, CH_ROCKWAIT);
}
static void rockwait_phys(World *w, Entity *e)   // ftCh_WalkWait_Phys
{
    phys_transn(w, e);
    melee_boss_chase_x(w, e, AF(w, e, A_ROCK_CHASE), false);
    melee_boss_clamp_floor(w, e);
}

static void paper_phys(World *w, Entity *e)   // ftCh_Drill_Phys (the row of PaperCrush's callbacks)
{
    phys_transn(w, e);
    f32 f = (f32)(++V(e, V_CNT));
    if (f > (f32)AI(w, e, A_PAPER_FROM) && V(e, V_CNT) < AI(w, e, A_PAPER_TO)) melee_boss_chase_x(w, e, AF(w, e, A_PAPER_CHASE), false);
    else SELF(e).x = 0.0F;
    melee_boss_clamp_floor(w, e);
}

// the poke (Tsutsuku)
static void poke1_anim(World *w, Entity *e)   // ftCh_RockCrushUp_Anim
{
    if (!melee_anim_remaining(e)) {
        V(e, V_FOLLOW) = 1;
        if (--V(e, V_CNT) < 0) {
            V(e, V_FOLLOW) = 0;
            SELF(e).x = SELF(e).y = 0.0F;
            enter(w, e, CH_POKE2);
            SFX(w, e, 0x4E207);
        }
    }
}
static void poke_phys(World *w, Entity *e)   // ftCh_RockCrushUp_Phys: while a poke is going, follow the opponent (offset x5C, x60)
{
    phys_transn(w, e);
    if (V(e, V_FOLLOW)) {
        Vec3 p = melee_boss_target(w, e);
        Vec2 d = A2(w, e, A_POKE_DX);
        follow(w, e, v3(p.x + d.x, p.y + d.y, 0.0F));
    }
}

static void drill_phys(World *w, Entity *e)   // ftCh_RockCrushDown_Phys
{
    phys_transn(w, e);
    if (--V(e, V_CNT) > AI(w, e, A_DRILL_FR) || V(e, V_CNT) < 0) SELF(e).x = 0.0F;
    else melee_boss_chase_x(w, e, AF(w, e, A_DRILL_CHASE), false);
    melee_boss_clamp_floor(w, e);
}

// the beams (Yubibeam): the loop's four beams (melee_ft_masterhand_item.c: the same articles on the same joints)
static void beamstart_anim(World *w, Entity *e)   // ftCh_PaperCrush_Anim -> ftCh_Init_801583E4
{
    if (!melee_anim_remaining(e)) {
        enter(w, e, CH_BEAMLOOP);
        CMD_VAR(e, 0) = 1;
    }
}
static void beamloop_anim(World *w, Entity *e)   // ftCh_Poke1_Anim and its accessory (fn_80158534), ftCh_Init_8015868C
{
    if (CMD_VAR(e, 0)) melee_mh_beams_spawn(w, e);
    if (!melee_anim_remaining(e)) {
        enter(w, e, CH_BEAMEND);
        melee_mh_beams_end(w, e);
    }
}

// the bombs (Yubibomb): the script marks a finger (cmd var 0..3), fn_801588B8 drops a bomb from its joint
static void bomb_anim(World *w, Entity *e)
{
    static const s32 kParts[4] = { 11, 16, 21, 26 };   // FtPart_RLegJA, BustN, LHandN, L3rdNa (as Master Hand's beams: joint indices)
    for (s32 k = 0; k < 4; k++) {
        if (!CMD_VAR(e, k)) continue;
        melee_ch_bomb(w, e, kParts[k]);
        CMD_VAR(e, k) = 0;
        SFX(w, e, 0x4E203);
    }
    if (!melee_anim_remaining(e)) go_home(w, e);   // ftCh_FingerBeamStart_Anim
}

// --- the grab: approach (Wait1_1), Grab, the hold (Squeezing0 / 1, Squeeze) and Throw or Slam, Cancel, Fail ---------------------------

static Entity *held_of(World *w, Entity *e)
{
    s32 v = H(e)->victim;
    return v >= 0 && v < w->nentities ? &w->entities[v] : NULL;
}
static void set_target(World *w, Entity *e, u32 off) { I(e)->tgt = pos3(A2(w, e, off)); }

// ref: ftcrazyhandfingerbeam.c:ftCh_Init_80158DFC — the Grab state with ftCommon_8007E2D0(fp, 0x100, fn_80159288, NULL, fn_8015B548)
static void grab_enter(World *w, Entity *e)
{
    enter(w, e, CH_GRAB);
    MeleeHit *h = H(e);
    h->grab_enabled = 1;
    h->catch_mask = 256;
    h->cb_grab = MCB_CH_GRAB;
    h->cb_grabbed = MCB_CH_CAPTURED;
    V(e, V_CAUGHT) = 0;
}
static void wait11_anim(World *w, Entity *e)   // ftCh_FingerBeamLoop_Anim
{
    if (--V(e, V_TIME) == 0) {
        melee_set_anim_rate(e, 1.0F);
        grab_enter(w, e);
    }
    if (e->sm.id == CH_WAIT1_1 && !melee_anim_remaining(e)) enter(w, e, CH_WAIT1_1);
}
static void wait11_phys(World *w, Entity *e)   // ftCh_FingerBeamLoop_Phys: toward the opponent (offset xC0, xC4)
{
    phys_transn(w, e);
    Vec3 p = melee_boss_target(w, e);
    follow(w, e, v3(p.x + AF(w, e, A_GRAB_DX), p.y + AF(w, e, A_GRAB_DY), 0.0F));
}
static void squeezing1_enter(World *w, Entity *e)   // ftCh_GrabUnk1_8015AC50: nothing caught (it ends in the Fail)
{
    enter(w, e, CH_SQUEEZING1);
    set_target(w, e, A_HOME);
}
static void grab_anim(World *w, Entity *e)   // ftCh_FingerBeamEnd_Anim
{
    if (!melee_anim_remaining(e)) {
        stop(e);
        squeezing1_enter(w, e);
    }
}
static void fail_enter(World *w, Entity *e)   // ftCh_Init_80158F34
{
    enter(w, e, CH_FAIL);
    set_target(w, e, A_HOME);
}
// ref: ftcrazyhandfingerbeam.c:fn_80159288 (grab_cb): the catch landed; ftCh_GrabUnk1_8015ABD0: Squeezing0, toward its place
static void grab_caught(World *w, Entity *e)
{
    stop(e);
    V(e, V_CAUGHT) = 1;
    H(e)->grab_enabled = 0;   // x221E_b6 = false
    enter(w, e, CH_SQUEEZING0);
    set_target(w, e, A_SQUEEZE_POS);
}
static void squeeze_enter(World *w, Entity *e)   // ftCh_Init_801592D4
{
    CMD_VAR(e, 1) = 0;
    enter(w, e, CH_SQUEEZE);
    H(e)->no_cape_turn = 1;   // x2222_b2
    H(e)->capture_mask = 511;
    melee_stop_velocities(e);
    Entity *v = held_of(w, e);
    if (v) melee_boss_held_state(w, v, CO_MS_CAPTUREDAMAGECH);   // ftCh_GrabUnk1_8015B670
    set_target(w, e, A_SQUEEZE_POS);
}
static void squeezing_anim(World *w, Entity *e)   // ftCh_FingerGun2_Anim (Squeezing0 and 1): caught: the squeeze; else the Fail
{
    if (!melee_anim_remaining(e)) {
        if (V(e, V_CAUGHT) == 1) squeeze_enter(w, e);
        else fail_enter(w, e);
    }
}
static void throw_enter(World *w, Entity *e) { enter(w, e, CH_THROW); CMD_VAR(e, 0) = 0; }   // ftCh_Init_801594D4
static void slam_enter(World *w, Entity *e) { enter(w, e, CH_SLAM); CMD_VAR(e, 0) = 0; }     // ftCh_Init_80159670
static void squeeze_anim(World *w, Entity *e)   // ftCh_BackAirplane1_Anim
{
    if (CMD_VAR(e, 1) != 0) {
        melee_boss_voice(w, e);
        CMD_VAR(e, 1) = 0;
    }
    if (!melee_anim_remaining(e)) {
        if (I(e)->last == CH_THROW) throw_enter(w, e);
        else slam_enter(w, e);
    }
}
// ref: ftCh_BackAirplane2_Anim / ftCh_BackAirplane3_Anim at the script's mark: the held fighter (ftCh_GrabUnk1_8015B850: ThrownCrazyHand)
// is thrown by the throw hitbox of the state's script (ftCo_800DE2A8, ftCo_800DE7C0); the Throw's launch faces the other way
static void throw_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) {
        CMD_VAR(e, 0) = 0;
        melee_boss_let_fly(w, e, CO_MS_THROWNCH, true);
        V(e, V_CAUGHT) = 0;
    }
    if (!melee_anim_remaining(e)) go_home(w, e);
}
static void slam_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) {
        CMD_VAR(e, 0) = 0;
        melee_boss_let_fly(w, e, CO_MS_THROWNCH, false);
        V(e, V_CAUGHT) = 0;
    }
    if (!melee_anim_remaining(e)) go_home(w, e);
}
static void cancel_enter(World *w, Entity *e)   // ftCh_Init_80159098 (the held fighter's mash ran out)
{
    enter(w, e, CH_CANCEL);
    V(e, V_CANCEL) = (s32)AF(w, e, A_CANCEL_FR);
    CMD_VAR(e, 0) = 1;
    stop(e);
    set_target(w, e, A_HOME);
}
static void cancel_anim(World *w, Entity *e)   // ftCh_FingerGun1_Anim: after x D8 frames the fighter is let go (ftCh_GrabUnk1_8015B800)
{
    if (--V(e, V_CANCEL) <= 0 && CMD_VAR(e, 0)) {
        Entity *v = held_of(w, e);
        if (v) {
            X(v)->invisible = 0;
            v->posture.facing = -v->posture.facing;
            melee_capturecut_enter(w, v);
        }
        V(e, V_CAUGHT) = 0;
        CMD_VAR(e, 0) = 0;
    }
    if (!melee_anim_remaining(e)) go_home(w, e);
}
static void fail_anim(World *w, Entity *e) { go_home_anim(w, e); }   // ftCh_BackPunch_Anim (the row of Fail)

// the held fighter's states (ftcrazyhandcapture*.c, thrown*.c: ftmotionstates.c 336..339, no animation of their own)
static void capturedamage_anim(World *w, Entity *v)   // ftCo_CaptureDamageCrazyHand_Anim: the mash; out of time it drops to CaptureWait and the hand lets it go
{
    Entity *k = held_of(w, v);
    if (!k) return;
    melee_grab_mash(w, v, CD(w, x3A8));
    if (H(v)->grab_timer <= 0.0F) {
        melee_boss_held_state(w, v, CO_MS_CAPTUREWAITCH);
        cancel_enter(w, k);
    }
}
const MeleeStateDef *melee_capturech_state_def(s32 msid)
{
    static const MeleeStateDef k[4] = {
        { { "CaptureCrazyHand", CO_MS_CAPTURECH, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
        { { "CaptureDamageCrazyHand", CO_MS_CAPTUREDAMAGECH, -1, capturedamage_anim, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
        { { "CaptureWaitCrazyHand", CO_MS_CAPTUREWAITCH, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
        { { "ThrownCrazyHand", CO_MS_THROWNCH, -1, NULL, NULL, NULL, NULL }, -1, MOVE_DEFAULT_ },
    };
    return msid >= CO_MS_CAPTURECH && msid <= CO_MS_THROWNCH ? &k[msid - CO_MS_CAPTURECH] : NULL;
}

// --- Jet (Okuhikouki 1..3), Ram (Okupunch), Crush (Okutsubushi) -----------------------------------------------------------------

static void airplane1_anim(World *w, Entity *e)   // ftCh_Cancel_Anim's row... the row of Grab: ftCh_Grab_Anim -> ftCh_Init_8015A030
{
    if (!melee_anim_remaining(e)) {
        enter(w, e, CH_AIRPLANE2);
        e->posture.pos.x = melee_boss_target(w, e).x;
        e->posture.pos.y = AF(w, e, A_PLANE2_Y);
        stop(e);
    }
}
static void airplane2_anim(World *w, Entity *e)   // ftCh_Cancel_Anim -> ftCh_Init_8015A184
{
    if (!melee_anim_remaining(e)) {
        SELF(e).x = 0.0F;
        enter(w, e, CH_AIRPLANE3);
        Vec2 p = A2(w, e, A_PLANE3_POS);
        e->posture.pos.x = p.x;
        e->posture.pos.y = p.y;
        stop(e);
    }
}
static void airplane2_phys(World *w, Entity *e) { melee_boss_chase_x(w, e, AF(w, e, A_BACK_CHASE), true); }   // ftCh_Cancel_Phys
static void backpunch_anim(World *w, Entity *e)   // ftCh_BackDisappear_Anim (the row of BackPunch)
{
    if (!melee_anim_remaining(e)) {
        SELF(e).x = 0.0F;
        go_home(w, e);
    }
}
static void backpunch_phys(World *w, Entity *e)   // ftCh_BackDisappear_Phys
{
    if (--V(e, V_CNT) > 0) melee_boss_chase_x(w, e, AF(w, e, A_BACK_CHASE), true);
    else SELF(e).x = 0.0F;
}
static void backcrush_anim(World *w, Entity *e)   // ftCh_Wait1_1_Anim: the root's scale grows back while cmd var 0
{
    if (CMD_VAR(e, 0)) {
        if (--V(e, V_CRTIME) < 0) {
            CMD_VAR(e, 0) = 0;
            f32 s = VF(e, V_CRORIG);
            e->pose.bone[0].s = v3(s, s, s);
        } else {
            f32 st = VF(e, V_CRSTEP);
            e->pose.bone[0].s = v3(e->pose.bone[0].s.x + st, e->pose.bone[0].s.y + st, e->pose.bone[0].s.z + st);
        }
    }
    if (!melee_anim_remaining(e)) {
        SELF(e).x = 0.0F;
        go_home(w, e);
    }
}
static void backcrush_phys(World *w, Entity *e)   // ftCh_Wait1_1_Phys
{
    backpunch_phys(w, e);
    melee_boss_clamp_floor(w, e);
}
static void disappear_anim(World *w, Entity *e)   // ftCh_BackCrush_Anim: the stored callback
{
    if (!melee_anim_remaining(e)) run_cb(w, e, I(e)->cb);
}

// --- the combined attacks (ftcrazyhandsqueezing1.c .. ftcrazyhandslam.c, with Master Hand's ftmasterhandtag*.c) -----------------------

// ref: ftCh_Init_8015A2B0 / ftCh_Init_8015A3F4 / ftCh_Init_8015A560: Master Hand starts these (ftMh_MS_380_80155194 ...)
void melee_ch_tag_enter(World *w, Entity *e, s32 ms)
{
    CMD_VAR(e, 1) = 0;
    Entity *mh = melee_boss_hand(w, MELEE_FT_MASTERHAND);
    H(e)->hitlag_partner = mh ? entity_index(w, mh) : -1;   // x1A5C
    enter(w, e, ms);
}
static void tag_anim(World *w, Entity *e)   // ftCh_Squeezing1_Anim / ftCh_Squeeze_Anim / ftCh_Throw_Anim (the voice in the latter two)
{
    if (CMD_VAR(e, 1) != 0) {
        melee_boss_voice(w, e);
        CMD_VAR(e, 1) = 0;
    }
    if (melee_boss_mh_down(w) || melee_boss_mh_gone(w) || !melee_anim_remaining(e)) {
        H(e)->hitlag_partner = -1;   // Fighter_UnkSetFlag_8006CFBC, x1A5C = 0
        go_home(w, e);
    }
}
static void tagwait_anim(World *w, Entity *e)   // ftCh_TagRockPaper_Anim: waits where it stands for Master Hand
{
    if (melee_boss_mh_down(w) || melee_boss_mh_gone(w)) go_home(w, e);
    if (e->sm.id == CH_TAGWAIT && !melee_anim_remaining(e)) enter(w, e, CH_TAGWAIT);
}

// --- the states ---------------------------------------------------------------------------------------------------------------------

#define ST(ms, name, anim_, phys_, coll_) \
    [(ms) - MS_COUNT] = { { name, ms, -1, anim_, NULL, phys_, coll_ }, (ms) - MS_COUNT + CH_SM_BASE, MOVE_DEFAULT_ }
static const MeleeItemDef *const kItems[] = { &kMeleeMhLaser, NULL, &kMeleeChBomb };   // x48_items[0..2]: the laser, the bullet (never made), the bomb
static const MeleeStateDef kChStates[CH_COUNT - MS_COUNT] = {
    ST(CH_WAIT1_0, "Wait1_0", wait_anim, phys_transn, coll_none),
    ST(CH_WAIT2_0, "Wait2_0", wait_anim, phys_transn, coll_none),
    ST(CH_SLAP, "Slap", go_home_anim, phys_transn, coll_none),
    ST(CH_WAITSWEEP, "WaitSweep", waitsweep_anim, phys_transn, coll_none),
    ST(CH_SWEEPLOOP, "SweepLoop", sweeploop_anim, move_to_target_phys, coll_none),
    ST(CH_SWEEPWAIT, "SweepWait", go_home_anim, phys_transn, coll_none),
    ST(CH_WRITHE, "Writhe", go_home_anim, phys_transn, coll_none),
    ST(CH_SPIDERSTART, "SpiderWalkStart", spiderstart_anim, phys_transn, coll_none),
    ST(CH_SPIDERLOOP, "SpiderWalkLoop", spiderloop_anim, spiderloop_phys, coll_none),
    ST(CH_SPIDEREND, "SpiderWalkEnd", go_home_anim, phys_transn, coll_none),
    ST(CH_ROCKUP, "RockCrushUp", rockup_anim, phys_transn, coll_none),
    ST(CH_ROCKWAIT, "RockCrushWait", rockwait_anim, rockwait_phys, coll_none),
    ST(CH_ROCKDOWN, "RockCrushDown", go_home_anim, phys_transn, coll_none),
    ST(CH_PAPER, "PaperCrush", go_home_anim, paper_phys, coll_none),
    ST(CH_POKE1, "Poke1", poke1_anim, poke_phys, coll_none),
    ST(CH_POKE2, "Poke2", go_home_anim, poke_phys, coll_none),
    ST(CH_DRILL, "Drill", go_home_anim, drill_phys, coll_none),
    ST(CH_BEAMSTART, "FingerBeamStart", beamstart_anim, phys_transn, coll_none),
    ST(CH_BEAMLOOP, "FingerBeamLoop", beamloop_anim, phys_transn, coll_none),
    ST(CH_BEAMEND, "FingerBeamEnd", go_home_anim, phys_transn, coll_none),
    ST(CH_BOMB, "FingerBomb", bomb_anim, phys_transn, coll_none),
    ST(CH_WAIT1_1, "Wait1_1", wait11_anim, wait11_phys, coll_none),
    ST(CH_GRAB, "Grab", grab_anim, phys_transn, coll_none),
    ST(CH_CANCEL, "Cancel", cancel_anim, move_to_target_phys, arrive_coll),
    ST(CH_SQUEEZING0, "Squeezing0", squeezing_anim, move_to_target_phys, arrive_coll),
    ST(CH_SQUEEZING1, "Squeezing1", squeezing_anim, move_to_target_phys, arrive_coll),
    ST(CH_SQUEEZE, "Squeeze", squeeze_anim, move_to_target_phys, arrive_coll),
    ST(CH_THROW, "Throw", throw_anim, phys_transn, coll_none),
    ST(CH_SLAM, "Slam", slam_anim, phys_transn, coll_none),
    ST(CH_FAIL, "Fail", fail_anim, move_to_target_phys, arrive_coll),
    ST(CH_DISAPPEAR, "BackDisappear", disappear_anim, phys_transn, coll_none),
    ST(CH_BACKPUNCH, "BackPunch", backpunch_anim, backpunch_phys, coll_none),
    ST(CH_BACKCRUSH, "BackCrush", backcrush_anim, backcrush_phys, coll_none),
    ST(CH_AIRPLANE1, "BackAirplane1", airplane1_anim, phys_transn, coll_none),
    ST(CH_AIRPLANE2, "BackAirplane2", airplane2_anim, airplane2_phys, coll_none),
    ST(CH_AIRPLANE3, "BackAirplane3", go_home_anim, phys_transn, coll_none),
    ST(CH_TAGCRUSH, "TagCrush", tag_anim, phys_transn, coll_none),
    ST(CH_TAGAPPLAUD, "TagApplaud", tag_anim, phys_transn, coll_none),
    ST(CH_TAGROCKPAPER, "TagRockPaper", tag_anim, phys_transn, coll_none),
    ST(CH_TAGWAIT, "TagWait", tagwait_anim, NULL, coll_none),
    ST(CH_DAMAGE, "Damage", damage_anim, damage_phys, coll_none),
    ST(CH_DAMAGE2, "Damage2", damage_anim, damage_phys, coll_none),
    ST(CH_ENTRY, "Entry", entry_anim, NULL, coll_none),
    ST(CH_WAIT1_3, "Wait1_3", moving_anim, move_to_target_phys, moving_coll),
    ST(CH_WAIT2_1, "Wait2_1", moving_anim, move_to_target_phys, moving_coll),
};

// --- the fighter ---------------------------------------------------------------------------------------------------------------------

// ref: ftcrazyhand.c:ftCh_Init_OnLoad — the boss's flags, its place and its first wait
static void on_spawn(World *w, Entity *e)
{
    MhI *i = I(e);
    memset(i, 0, sizeof *i);
    i->wait = CH_WAIT1_0;
    i->cat = 0;
    i->last = CH_SWEEPLOOP;   // x2250 = ftMh_MS_Damage2
    i->max_hp = melee_boss_stamina(w, 2);   // Normal until the mode says otherwise (melee_boss_set_level)
    H(e)->no_kb = 1;
    X(e)->no_push = 1;
    wait_reload(w, e);
    Vec2 h = A2(w, e, A_HOME);
    e->posture.pos = e->posture.pos_prev = v3(h.x, h.y, 0.0F);
    i->home = e->posture.pos;
}

// ref: ftcrazyhandwait10.c:ftCh_Init_80155FCC (Fighter_Spawn: not stage 251, so the entry). A hand the scene brings later (Master Hand has
// MH_ROLE_BRINGS_CH) takes no part until then: out of play, as the defeated hand is
static void on_spawned(World *w, Entity *e)
{
    Entity *mh = melee_boss_hand(w, MELEE_FT_MASTERHAND);
    if (mh && melee_boss_i(mh)->role == MH_ROLE_BRINGS_CH) {
        I(e)->role = MH_ROLE_PARKED;
        H(e)->dead = 1;
        X(e)->invisible = 1;
        e->kind = SM_KIND_DORMANT;
        return;
    }
    entry_start(w, e);
}

// ref: gm_17C0.c:fn_8017C1A4 case 1 / fn_8017C0C8 — the scene puts Crazy Hand on the stage: its entry (the camera sequence is presentation)
void melee_ch_arrive(World *w, Entity *e)
{
    if (I(e)->role != MH_ROLE_PARKED) return;
    I(e)->role = MH_ROLE_FIGHT;
    e->kind = SM_KIND_FIGHTER;
    H(e)->dead = 0;
    X(e)->invisible = 0;
    entry_start(w, e);
}

// ref: ft_0C8C.c:fn_800C8E74 — the stamina is gone: ftCh_GrabUnk1_8015ADD0, the defeat (the scene's case 7 or 6 plays on)
static void boss_frame(World *w, Entity *e)
{
    u32 *d = melee_boss_defeat(e);
    if (d[0] || e->sm.id < MS_COUNT || e->kind != SM_KIND_FIGHTER) return;
    if (e->fighter.percent >= (f32)I(e)->max_hp) {
        d[0] = w->tick + 1;
        defeat_enter(w, e);
    }
}

static void ch_callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_CH_GRAB: grab_caught(w, e); break;
    case MCB_CH_CAPTURED: if (other) melee_boss_caught(w, e, other, CO_MS_CAPTURECH); break;
    default: break;
    }
}

const MeleeSpecials kMeleeSpecialsCrazyHand = {
    .per_frame = boss_frame,
    .items = kItems,
    .nitems = SM_ARRAY_COUNT(kItems),
    .states = kChStates,
    .nstates = SM_ARRAY_COUNT(kChStates),
    .on_spawn = on_spawn,
    .on_spawned = on_spawned,
    .callback = ch_callback,
    .boss = true,
};
