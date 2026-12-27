// sm4sh_rebirth.c — Smash 4's KO flow after the blast zone: Standby, then the revival platform (Rebirth,
// status 0xB2), which comes down, waits for an input or its time and lets the fighter fall with a spell of
// invincibility (claims sm4sh.rebirth.*).
//
// Read from the MSC (ref: msc script_227..243, Rebirth's pre, main, init, exec and exit) and timed on the
// Cemu probe's rebirth traces (tests/sm4sh/rebirth*.txt, ledge_drop, ledge_timeout, ledge_trump). The
// switch from Standby to Rebirth and the respawn point are the match's own (native): fitted.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_status.h"
#include "sm_split.h"
#include "sm_xhit.h"

enum {
    CP_WALK_STICK_X = 1, CP_TURN_STICK_X = 6, CP_SQUAT_STICK_Y = 26,
    CP_REBIRTH_DESCENT = 327,     // 60: the platform's frames coming down
    CP_REBIRTH_WAIT = 328,        // 240: the frames it waits
    CP_REBIRTH_INVINCIBLE = 329,  // 120: the invincibility after it (x fighter param 253)
};
enum { FP_REBIRTH_INVINCIBLE_MUL = 253 };
// Standby's length: the wait Dead's exit leaves (msc script_226: common 0x12B, 60, or 0x13B, 40, after the screen KO) + 1 (the traces: Rebirth 62
// ticks after Dead; 41 ticks of Standby after the screen KO; claims sm4sh.rebirth.standby, sm4sh.dead.up-modes)
#define REBIRTH_HEIGHT 100.0F    // ref: msc script_235: the platform starts this far above the respawn point
enum { SF_ON_PLATFORM = 0xD };

static f32 cp(World *w, Entity *e, u32 k) { return sm4sh_cp(w, e, k); }

static void change(Entity *e, s32 s, bool clear)
{
    sm4sh_ext(e)->next_status = s;
    if (clear) sm4sh_pad_clear_commands(e);
}

// The descent's curve: the native behind sys 0xC selector 0xF, the cubic Bezier from 0 to 1 WalkSlow's rate
// uses (sm4sh_status.c) with inner control values 0.69 and 0.95 (both fighters' descents to 2e-7; claim
// sm4sh.rebirth.descent).
static f32 descent(f32 t)
{
    f32 u = 1.0F - t;
    return 3.0F * u * u * t * 0.69F + 3.0F * u * t * t * 0.95F + t * t * t;
}

// The respawn point: the first of the stage's (by index) that no fighter coming back is using (the probe:
// Fox, KO'd first, takes point 0 on Final Destination; Mario, KO'd while Fox is on it, point 1; claim
// sm4sh.rebirth.point).
static s32 pick_point(World *w, Entity *e, Vec2 *at)
{
    const Stage *st = world_stage(w);
    if (!st) return -1;
    for (s32 idx = 0; idx < 16; idx++) {
        s32 k;
        for (k = 0; k < st->npoints; k++)
            if (st->points[k].kind == SM_POINT_RESPAWN && st->points[k].index == idx) break;
        if (k == st->npoints) continue;
        bool used = false;
        for (s32 j = 0; j < w->nentities; j++) {
            const Entity *o = &w->entities[j];
            if (o == e || o->kind != SM_KIND_FIGHTER || o->game != e->game) continue;
            const Sm4shExt *ox = sm4sh_cext(o);
            if (ox->status == S4ST_REBIRTH && ox->rebirth_point == idx) used = true;
        }
        if (used) continue;
        *at = (Vec2){ st->points[k].pos.x, st->points[k].pos.y };
        return idx;
    }
    // no respawn point: the fighter's spawn point
    for (s32 k = 0; k < st->npoints; k++)
        if (st->points[k].kind == SM_POINT_SPAWN && st->points[k].index == e->fighter.port) {
            *at = (Vec2){ st->points[k].pos.x, st->points[k].pos.y };
            return -1;
        }
    *at = (Vec2){ 0.0F, 0.0F };
    return -1;
}

bool sm4sh_rebirth_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (status == S4ST_STANDBY) {
        x->standby_frames = 0;
        x->air_frames = 0;   // (the probe: Dead's frame still shows them, Standby 0)
        return false;        // (sm4sh_damage.c sets Standby up)
    }
    if (status != S4ST_REBIRTH) return false;
    // ref: msc script_227 (pre: the air, kinetic RESET), 229 (Wait1), 235 (init): the fighter is put back as
    // new at the respawn point, then 100 above it; the body is off (whole-body status 3)
    Vec2 at;
    s32 pt = pick_point(w, e, &at);
    at = split_revival_point(w, e, at);   // (a split match: inside the body's own half, research/crossgame.md §18.14)
    x->rebirth_point = pt;
    e->posture.facing = at.x > 0.0F ? -1 : 1;
    x->yaw_lr = x->model_lr = (s8)e->posture.facing;
    // (on another game's stage the start stays under its blast zone's top: sm_xhit.h xg_revival_rise)
    f32 rise = xg_revival_rise(w, e, at, REBIRTH_HEIGHT);
    e->posture.pos = e->posture.pos_prev = v3(at.x, at.y + rise, 0.0F);
    e->fighter.percent = 0.0F;
    sm4sh_meters_rebirth(w, e);
    x->sit_none = 0;
    x->pose_frozen = 0;
    x->hitstun = 0;
    x->air_frames = 0;
    x->cliff_line = -1;
    x->cliff_held = 0;
    x->cliff_xlu_ok = 1;   // (the probe: instance flag 0x59 is back at the rebirth)
    x->cliff_no_catch = 0;
    e->situation = SM_GROUND;   // (so the change to the air counts the jump used)
    x->jump_count = 0;
    sm4sh_set_situation(w, e, SM_AIR);
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    x->blend_n = x->blend_b = 0;
    sm4sh_change_motion_ex(w, e, S4M_WAIT1, 0.0F, 1.0F, false);
    x->rebirth_from = (Vec2){ at.x, at.y + rise };
    x->rebirth_to = at;
    x->rebirth_count = 0;
    x->rebirth_wait = 0;
    e->hit.body.state = SM_HURT_NORMAL + 3;
    return true;
}

bool sm4sh_rebirth_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status == S4ST_STANDBY) {
        // the match brings the fighter back that many frames after Standby began, at the start of a frame
        // (the traces: Rebirth's first frame already counts in the air); with no stocks left it stays in Standby
        // until the match's end (stock_last_fall 867 .. 911; sm4sh_game.c last_stock_ending)
        if (w->rules.enabled && e->fighter.port >= 0 && e->fighter.port < SM_MAX_PORTS && w->rules.out[e->fighter.port]) return true;
        if (++x->standby_frames >= sm4sh_dead_rebirth_wait(w, e) + 1) sm4sh_change_status(w, e, S4ST_REBIRTH);
        return true;
    }
    if (x->status != S4ST_REBIRTH) return false;
    if (x->status_frame == 0) return true;   // (the frame it came back on)
    // ref: msc script_242: the descent over common 327 frames, then on the platform (flag 0x2100000D)
    if (sm4sh_sflag(x, SF_ON_PLATFORM)) return true;
    s32 n = (s32)cp(w, e, CP_REBIRTH_DESCENT);
    if (++x->rebirth_count > n) {
        sm4sh_sflag_set(x, SF_ON_PLATFORM, true);
        return true;
    }
    f32 k = descent((f32)x->rebirth_count / (f32)n);
    e->posture.pos.x = x->rebirth_from.x + (x->rebirth_to.x - x->rebirth_from.x) * k;
    e->posture.pos.y = x->rebirth_from.y + (x->rebirth_to.y - x->rebirth_from.y) * k;
    return true;
}

// ref: msc script_230..233: on the platform its frames count; the stick down, back or forward drops the
// fighter; past common 328 frames it falls; the air group (the jumps, the aerials) acts from it.
// Returns false for the air group (sm4sh_status.c) to run.
bool sm4sh_rebirth_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status != S4ST_REBIRTH) return true;
    if (sm4sh_sflag(x, SF_ON_PLATFORM)) {
        x->rebirth_wait++;
        f32 s = x->pad.stick[0] * (f32)e->posture.facing;
        if (x->pad.stick[1] <= cp(w, e, CP_SQUAT_STICK_Y) || s <= cp(w, e, CP_TURN_STICK_X) || s >= cp(w, e, CP_WALK_STICK_X)) {
            change(e, S4ST_FALL, true);
            return true;
        }
    }
    if (x->rebirth_wait > (s32)cp(w, e, CP_REBIRTH_WAIT)) {
        change(e, S4ST_FALL, false);
        return true;
    }
    return false;
}

// The descent takes no air group (no jump): Sonic's jump button, pressed on the last Standby tick (S4-17, movement_sonic), did not
// start an air jump on Rebirth's first frames, only the press on the platform did (claim sm4sh.rebirth.no-jump-descent).
bool sm4sh_rebirth_on_platform(const Entity *e) { return sm4sh_sflag(sm4sh_ext((Entity *)e), SF_ON_PLATFORM); }

// ref: msc script_243 (Rebirth's exit): common 329 x fighter param 253 frames of invincibility
void sm4sh_rebirth_exit(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    e->hit.body.invincible = (s32)(cp(w, e, CP_REBIRTH_INVINCIBLE) * sm4sh_fp(w, e, FP_REBIRTH_INVINCIBLE_MUL));
    e->hit.body.timed = SM_HURT_NORMAL + (e->hit.body.intangible > 0 ? 2 : 1);
    x->rebirth_point = -1;
}
