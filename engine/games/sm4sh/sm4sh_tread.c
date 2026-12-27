// sm4sh_tread.c — the footstool. A fighter in the air with the jump pressed (the button, or the stick with tap jump on) over another fighter
// takes TreadJump (0xB3): he stands on the other's head for the StepJump motion and jumps from there; the other plays StepPose (0xB4) and
// StepBack (0xB5) on the ground, StepAirPose (0xB6) and StepFall (0xB7) in the air, whose landing is a knockdown.
// ref: msc script_57 (the air group's footstool, after the aerials and before the jump), scripts 1143 .. 1171 (the five statuses). The
// contact test (native 0x21 selector 0x18) and the placement on the other fighter (native 0x2A 3 / 7) are not in the scripts: both are fits to
// the Cemu recordings tests/sm4sh/mech_fs_* (claims sm4sh.tread.*).
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_status.h"

#include <math.h>

// the motions (the fighters' motion tables: StepJump 60, StepPose 61, the air pose 62, StepFall 63, StepBack 64)
enum { M_STEP_JUMP = 60, M_STEP_POSE = 61, M_STEP_AIR_POSE = 62, M_STEP_FALL = 63, M_STEP_BACK = 64 };
// fighter_param_common fields (claim sm4sh.tread.params): 0xB5 the power's fall-off per footstool, 0xB6 the least power, 0xB7 the frames
// before the next footstool, 0x22 the stick's jump height (the stick jump's short hop)
enum { CP_TREAD_DECAY = 0xB5, CP_TREAD_MIN = 0xB6, CP_TREAD_COOL = 0xB7 };
// fighter_param fields: 0x38 StepFall's frames without the air group; 54 / 55 the footstool jump's and its short hop's speed factors
enum { FP_TREAD_FALL_FRAMES = 0x38, FP_TREAD_JUMP_MUL = 54, FP_TREAD_HOP_MUL = 55 };
// status flags of TreadJump (ref: msc script_1144 / 1145): 0xE started by the button, 5 the short hop
enum { SF_BY_BUTTON = S4_SF_0E };
#define TREAD_REACH_X 6.8F
#define TREAD_MIN_Y 2.5F
#define TREAD_OVER_Y 8.0F
#define TREAD_AIR_JOINT_Y 0.62F

static Entity *victim(World *w, const Entity *e)
{
    s32 i = sm4sh_cext(e)->tread_vic;
    if (i < 0 || i >= w->nentities) return NULL;
    Entity *v = &w->entities[i];
    return v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_SM4SH ? v : NULL;
}

// The contact test (native 0x21 0x18): the stepper's position after this frame's move, against the other's. A fit to the Cemu recordings of Mario
// stepping on Fox (claim sm4sh.tread.contact): across, -6.36 .. 3.79 took the footstool and -7.28, -7.53 did not (mech_fs_j347_380, mech_fs_g386;
// mech_fs_g377, mech_fs_j345_380); in height 3.0 .. 6.7 over a Fox in the air took it and 2.06 or less did not (mech_fs_a376_384, a378_384,
// a372_380; a372_382, a374_384, a376_386, a370_384), 11.3 .. 17.2 over a Fox standing took it. The game's test reads the fighters' shapes, which
// these constants stand in for.
static bool contact(const Entity *e, const Entity *v)
{
    f32 dx = e->posture.pos.x - v->posture.pos.x, dy = e->posture.pos.y - v->posture.pos.y;
    return fabsf(dx) <= TREAD_REACH_X && dy >= TREAD_MIN_Y && dy <= v->coll.diamond.top + TREAD_OVER_Y;
}

// A fighter one can step on: out of hitlag, not held, not out of the stage, not already in a footstool.
static bool steppable(const Entity *v)
{
    const Sm4shExt *x = sm4sh_cext(v);
    if (x->sit_none || x->captured || x->stopped) return false;
    if (x->status >= S4ST_TREAD_JUMP && x->status <= S4ST_TREAD_FALL) return false;
    if (x->status == S4ST_DEAD || x->status == S4ST_STANDBY || x->status == S4ST_REBIRTH) return false;
    return true;
}

// ref: msc script_84: the footstool's power, fighter_param 0x15F (taken as 1: the field lies past the parsed table) falling by common 0xB5 per
// footstool since the last landing; it must reach common 0xB6
static bool power_ok(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->tread_count == 0) return true;
    f32 p = 1.0F, k = sm4sh_cp(w, e, CP_TREAD_DECAY);
    for (u32 i = 0; i <= x->tread_count; i++) p *= k;
    return p >= sm4sh_cp(w, e, CP_TREAD_MIN);
}

bool sm4sh_tread_check(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_AIR || x->tread_cool > 0) return false;
    bool button = (x->pad.cmd & S4_CMD_JUMP_BUTTON) != 0, stick = (x->pad.cmd & S4_CMD_JUMP) != 0;
    if (!button && !stick) return false;
    if (!power_ok(w, e)) return false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (v == e || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH || v->fighter.role == SM_BODY_COMPANION) continue;
        if (!steppable(v) || !contact(e, v)) continue;
        // ref: msc script_1146: the count goes on over the same fighter, else starts again
        if (x->tread_vic != i) x->tread_count = 0;
        x->tread_vic = (s16)i;
        // (the push between the two ends with the footstool: the stepper's jostle energy reads 0 from its frame, mech_fs_g385 385)
        x->en[S4_KE_JOSTLE].speed[0] = 0.0F;
        x->next_status = S4ST_TREAD_JUMP;
        sm4sh_pad_clear_commands(e);
        x->tread_button = button;
        sm4sh_change_status(w, v, v->situation == SM_GROUND ? S4ST_TREAD_DAMAGE : S4ST_TREAD_DAMAGE_AIR);
        return true;
    }
    return false;
}

// The stepper stands on the other fighter: his position is the other's standard joint 26, from the status change on, his own motion and
// energies aside (mech_fs_g380_hold 380 .. 386: equal to the recording to 0.001; claim sm4sh.tread.place).
enum { TREAD_JOINT = 26 };
static bool joint_at(World *w, Entity *v, f32 out[2])
{
    s16 b = sm4sh_joint_bone(sm4sh_char(w, v), TREAD_JOINT);
    Mat43 m[SM_MAX_BONES];
    u32 n = b >= 0 ? sm4sh_pose_world(w, v, m) : 0;
    if (b < 0 || (u32)b >= n) return false;
    out[0] = m[b].m[3][0] - v->posture.pos.x;
    out[1] = m[b].m[3][1] - v->posture.pos.y;
    return true;
}

static void place(World *w, Entity *e)
{
    Entity *v = victim(w, e);
    if (!v) return;
    f32 j[2];
    Sm4shExt *xv = sm4sh_ext(v);
    // StepPoseAir has no animation: the place its status set (sm4sh_tread_enter)
    if (xv->status == S4ST_TREAD_DAMAGE_AIR) j[0] = xv->sf[2], j[1] = xv->sf[3];
    else if (!joint_at(w, v, j)) return;
    e->posture.pos.x = v->posture.pos.x + j[0];
    e->posture.pos.y = v->posture.pos.y + j[1];
}

bool sm4sh_tread_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (status) {
    case S4ST_TREAD_JUMP:   // ref: msc script_1143 / 1145 / 1146: kinetic 0x33, the count, the wait before the next, StepJump on the other fighter
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        if (x->tread_count < 255) x->tread_count++;
        x->tread_cool = (u8)sm4sh_cp(w, e, CP_TREAD_COOL);
        sm4sh_change_motion(w, e, M_STEP_JUMP, 0.0F, 1.0F);
        sm4sh_sflag_set(x, SF_BY_BUTTON, x->tread_button);
        place(w, e);
        return true;
    case S4ST_TREAD_DAMAGE:   // ref: msc script_1151 / 1152: on the ground, kinetic 0xF, StepPose
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, M_STEP_POSE, 0.0F, 1.0F);
        return true;
    case S4ST_TREAD_DAMAGE_RV:   // ref: msc script_1156 / 1157: StepBack
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, M_STEP_BACK, 0.0F, 1.0F);
        return true;
    case S4ST_TREAD_DAMAGE_AIR: {   // ref: msc script_1160 / 1161: in the air, kinetic 0x33 (held where it is), the air pose
        // (the stepper's place on a pose without an animation: 0.62 of the body's height over its position, a fit to Fox's 8.12 under a 13.1
        // high shape in mech_fs_a372_380, a376_384, a378_384; the game's joint then moves by 1.4 at most, which the sim holds still: claim
        // sm4sh.tread.place)
        const f32 jy = TREAD_AIR_JOINT_Y * e->coll.diamond.top;
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->en[S4_KE_JOSTLE].speed[0] = 0.0F;   // (held in the air, no push: mech_fs_a376_384 384)
        sm4sh_change_motion(w, e, M_STEP_AIR_POSE, 0.0F, 1.0F);
        x->sf[2] = 0.0F, x->sf[3] = jy;
        return true;
    }
    case S4ST_TREAD_FALL:   // ref: msc script_1165 / 1167 / 1170: kinetic 0x13, StepFall, fighter_param 0x38 frames without the air group
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        sm4sh_change_motion(w, e, M_STEP_FALL, 0.0F, 1.0F);
        x->sf[1] = sm4sh_fp(w, e, FP_TREAD_FALL_FRAMES);
        return true;
    default:
        return false;
    }
}

bool sm4sh_tread_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (x->status) {
    case S4ST_TREAD_JUMP:   // ref: msc script_1144: the short hop: the button let go, or a stick jump's stick under common 0x22
        if (sm4sh_sflag(x, SF_BY_BUTTON) ? !(x->pad.button & 0x4) : x->pad.stick[1] < sm4sh_cp(w, e, SM4SH_CP_JUMP_NEUTRAL_Y))
            sm4sh_sflag_set(x, S4_SF_JUMP_MINI, true);
        return true;
    case S4ST_TREAD_FALL:   // ref: msc script_1171: the count down
        if (x->sf[1] > 0.0F) x->sf[1] -= 1.0F;
        return true;
    case S4ST_TREAD_DAMAGE: case S4ST_TREAD_DAMAGE_RV: case S4ST_TREAD_DAMAGE_AIR:
        return true;
    default:
        return false;
    }
}

bool sm4sh_tread_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    bool air = e->situation == SM_AIR;
    switch (x->status) {
    case S4ST_TREAD_JUMP:   // ref: msc script_1147: the motion's end -> Jump
        place(w, e);
        if (x->motion_ended) {
            x->next_status = S4ST_JUMP;
            e->posture.pos.z = 0.0F;   // (off the other fighter at the depth 0: mech_fs_a376_384 391)
        }
        return true;
    case S4ST_TREAD_DAMAGE:   // ref: msc script_1153: the motion's end on the ground -> StepBack; off the floor -> Fall
        if (air) { x->next_status = S4ST_FALL; return true; }
        if (x->motion_ended) x->next_status = S4ST_TREAD_DAMAGE_RV;
        return true;
    case S4ST_TREAD_DAMAGE_RV: {   // ref: msc script_1158: the ground group from the motion's cancel frame, its end -> Wait
        if (air) { x->next_status = S4ST_FALL; return true; }
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        if (m && m->cancel_frame > 0 && x->frame >= (f32)m->cancel_frame && sm4sh_group_ground(w, e)) return true;
        if (x->motion_ended) x->next_status = S4ST_WAIT;
        return true;
    }
    case S4ST_TREAD_DAMAGE_AIR:   // ref: msc script_1162: the motion's end -> StepFall
        if (x->motion_ended) x->next_status = S4ST_TREAD_FALL;
        return true;
    case S4ST_TREAD_FALL:   // ref: msc script_1168: the air group once the count is out; the floor -> DownBound
        if (!air) { x->next_status = S4ST_DOWN_BOUND; return true; }
        if (x->sf[1] <= 0.0F) sm4sh_group_air(w, e);
        return true;
    default:
        return false;
    }
}

// The wait before the next footstool runs down every frame; a landing starts the count again.
void sm4sh_tread_tick(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->tread_cool > 0) x->tread_cool--;
    if (e->situation == SM_GROUND) x->tread_count = 0;
}

// The footstool jump's start speed: the jump's, x fighter_param 54 (the short hop's x 55 more).
f32 sm4sh_tread_jump_mul(World *w, Entity *e, bool mini)
{
    f32 k = sm4sh_fp(w, e, FP_TREAD_JUMP_MUL);
    return mini ? k * sm4sh_fp(w, e, FP_TREAD_HOP_MUL) : k;
}
