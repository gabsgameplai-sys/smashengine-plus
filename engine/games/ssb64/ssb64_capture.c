// ssb64_capture.c — SSB64's grabs of every kind: the catch parameters a grabbing status sets
// (ftParamSetCatchParams), the dispatch of the grabber's proc_catch and the holder's proc_capture
// (ftMainProcessHitCollisionStatsMain's search: proc_catch on the grabber, then the grabber's
// proc_capture on the one taken), the start every capture shares, and the common capture statuses that
// belong to a fighter's command grab (CaptureCaptain; CaptureKirby and CaptureYoshi go here when built).
//
// A new command grab: an SSB64_PROC_CATCH_* id for its grabber's proc_catch and an SSB64_PROC_CAPTURE_*
// id for its victim's (ssb64_game.h), a case in each dispatch below, ssb64_set_catch_params with its
// FTCATCHKIND mask in the grabbing status's entry, and the victim's status here (kSSB64CaptureStates).
// ref: src/ft/ftparam.c, src/ft/ftmain.c, src/ft/ftcommon/ftcommoncapture*.c
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"

// ref: ftParamSetCatchParams
void ssb64_set_catch_params(Entity *e, u8 mask, u8 proc_catch, u8 proc_capture)
{
    SSB64Ext *x = ssb64_ext(e);
    x->is_catchstatus = 1;
    x->catch_mask = mask;
    x->proc_catch = proc_catch;
    x->proc_capture = proc_capture;
}

// ref: ftmain.c (fp->proc_catch(fighter_gobj))
void ssb64_proc_catch(World *w, Entity *e)
{
    switch (ssb64_ext(e)->proc_catch) {
    case SSB64_PROC_CATCH: ssb64_catchpull_proc_catch(w, e); break;
    case SSB64_PROC_CATCH_CAPTAIN: ssb64_captain_hi_proc_catch(w, e); break;
    case SSB64_PROC_CATCH_YOSHI_N: ssb64_yoshi_n_proc_catch(w, e, false); break;
    case SSB64_PROC_CATCH_YOSHI_AIR_N: ssb64_yoshi_n_proc_catch(w, e, true); break;
    case SSB64_PROC_CATCH_KIRBY_N: ssb64_kirby_proc_catch(w, e, 0); break;
    case SSB64_PROC_CATCH_KIRBY_AIR_N: ssb64_kirby_proc_catch(w, e, 1); break;
    case SSB64_PROC_CATCH_KIRBY_YOSHI_N: ssb64_kirby_proc_catch(w, e, 2); break;
    case SSB64_PROC_CATCH_KIRBY_YOSHI_AIR_N: ssb64_kirby_proc_catch(w, e, 3); break;
    default: break;
    }
}

// ref: ftmain.c (fp->proc_capture(fp->search_gobj, fighter_gobj)): the holder's proc runs on the victim
void ssb64_proc_capture(World *w, Entity *vic, Entity *holder)
{
    switch (ssb64_ext(holder)->proc_capture) {
    case SSB64_PROC_CAPTURE: ssb64_capturepulled_proc_capture(w, vic, holder); break;
    case SSB64_PROC_CAPTURE_CAPTAIN: ssb64_capturecaptain_proc_capture(w, vic, holder); break;
    case SSB64_PROC_CAPTURE_YOSHI: ssb64_yoshi_capture(w, vic, holder); break;
    case SSB64_PROC_CAPTURE_KIRBY: ssb64_kirby_proc_capture(w, vic, holder); break;
    default: break;
    }
}

// ref: ftCommonCapturePulledProcCapture / ftCommonCaptureCaptainProcCapture / ftCommonCaptureKirbyProcCapture /
// ftCommonCaptureYoshiProcCapture, their shared start (ftParamStopVoiceRunProcDamage, the heavy item
// dropped: no items here)
void ssb64_capture_begin(World *w, Entity *vic, Entity *holder, bool release_holder)
{
    SSB64Ext *x = ssb64_ext(vic);
    ssb64_run_proc_damage(w, vic);
    Entity *held = ssb64_partner(w, x->catch_partner);
    if (held) {
        ssb64_thrown_release_damage(w, held);
        x->catch_partner = -1;
    } else if (release_holder && x->capture_partner >= 0) {
        ssb64_thrown_decide_lose_grip(w, &w->entities[x->capture_partner], vic);
    }
    x->capture_partner = (s8)entity_index(w, holder);
    S64_LR(vic) = -S64_LR(holder);
}

// --- CaptureCaptain: held by Falcon Dive (ref: ftcommoncapturecaptain.c) ------------------------------
#define CAPTURECAPTAIN_JOINT 29              // FTCOMMON_CAPTURECAPTAIN_JOINT: Falcon's holding hand
#define CAPTURECAPTAIN_FRAME_BEGIN 4.0F
#define CAPTURECAPTAIN_ANIM_SPEED 0.0F       // the pose is held
#define CAPTURECAPTAIN_PULL_MAX 180.0F
#define CCV(e) S64_VARS(e, SSB64CaptureCaptainVars)

// ref: ftCommonCaptureCaptainUpdatePositions: from the victim's TopN, raised by the victim kind's offset
// (the catcher's llCaptainMainMotionSpecialHiVec2h, x along the catcher's facing), to the catcher's hand
Vec3 ssb64_capturecaptain_offset(World *w, Entity *catcher, Entity *vic)
{
    const SSB64Char *cc = ssb64_char(w, catcher);
    SSB64Ext *cx = ssb64_ext(catcher);
    Vec3 pos = ssb64_skel_point(&cc->skel, &cx->tree, catcher->pose.bone, catcher->posture.pos, catcher->posture.rot,
                                CAPTURECAPTAIN_JOINT, v3(0.0F, 0.0F, 0.0F));
    Vec3 off = vic->posture.pos;
    s32 row = ssb64_char(w, vic)->row;
    if (cc->capture_offsets) {
        const u8 *p = data_ptr(world_data(w, SM_GAME_SSB64), cc->capture_offsets + (vaddr32)(row * 4));
        off.x += (f32)be_s16(p) * (f32)S64_LR(catcher);
        off.y += (f32)be_s16(p + 2);
    }
    return v3(pos.x - off.x, pos.y - off.y, pos.z - off.z);
}

// ref: syVectorMag3D / syVectorNorm3D / syVectorScale3D: the pull is at most 180 units a frame
Vec3 ssb64_capture_clamp(Vec3 v, f32 max)
{
    f32 m = ssb64_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (m > max) {
        f32 k = 1.0F / m;   // syVectorNorm3D divides each by the magnitude through its reciprocal
        v = v3(v.x * k * max, v.y * k * max, v.z * k * max);
    }
    return v;
}

static void capturecaptain_release(World *w, Entity *e)
{
    // ref: ftCommonCaptureCaptainRelease
    ssb64_thrown_release_update(w, e, S64_LR(e), 0, false);
    ssb64_ext(e)->capture_immune_mask = SSB64_CATCH_MASK_NONE;
}

// ref: ftCommonCaptureCaptainProcPhysics: an airborne victim is pulled to Falcon's hand; Falcon's throw
// releases it (into the throw desc's launch)
static void capturecaptain_physics(World *w, Entity *e)
{
    u16 f = CCV(e)->capture_flag;
    if (f & SSB64_CAPTURECAPTAIN_THROW) {
        capturecaptain_release(w, e);
        return;
    }
    if (f & SSB64_CAPTURECAPTAIN_NOUPDATE) return;
    Entity *h = ssb64_partner(w, ssb64_ext(e)->capture_partner);
    if (!h) return;
    Vec3 d = ssb64_capture_clamp(ssb64_capturecaptain_offset(w, h, e), CAPTURECAPTAIN_PULL_MAX);
    e->posture.pos.x += d.x;
    e->posture.pos.y += d.y;
    e->posture.pos.z += d.z;
}

// ref: mpCommonUpdateFighterProjectFloor: no collision, only the floor below is tracked
void ssb64_map_project_floor(World *w, Entity *e)
{
    f32 d;
    e->coll.floor_line = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &d);
}

// ref: ftCommonCaptureCaptainProcCapture
void ssb64_capturecaptain_proc_capture(World *w, Entity *e, Entity *holder)
{
    SSB64Ext *x = ssb64_ext(e);
    ssb64_capture_begin(w, e, holder, false);
    u16 flag = 0;
    if (e->situation != SM_AIR) {
        flag |= SSB64_CAPTURECAPTAIN_NOUPDATE;   // a grounded victim stays put: Falcon comes to it
        x->is_catch_or_capture = 1;
    } else x->is_catch_or_capture = 0;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, SSB64_ST_CAPTURECAPTAIN, CAPTURECAPTAIN_FRAME_BEGIN, CAPTURECAPTAIN_ANIM_SPEED,
                     SSB64_PRESERVE_NONE);
    CCV(e)->capture_flag = flag;
    x->capture_immune_mask = SSB64_CATCH_MASK_ALL;
    ssb64_play_anim_events(w, e);
    ssb64s_stop_vel_all(e);
    capturecaptain_physics(w, e);
}

// The common statuses the command grabs give their victims (ref: ftcommonstatus.h).
#define S(id, name, upd, intr, phys, map) [id] = { name, id, -1, upd, intr, phys, map }
const StateDef kSSB64CaptureStates[SSB64_ST_COUNT] = {
    S(SSB64_ST_CAPTURECAPTAIN, "CaptureCaptain", NULL, NULL, capturecaptain_physics, ssb64_map_project_floor),
};
