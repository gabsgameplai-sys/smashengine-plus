// ult_fxreq.h — the status code's effect requests as cosmetic events (ARCHITECTURE §2.1 rule 3). PB-MISS-AUDIT.
//
// The interpreted status code (ult_lua.c) asks EffectModule for effects itself (req, req_follow, req_on_joint, req_time) and
// for their ends (kill, kill_kind, detach ...), besides the effect scripts' commands the presentation reads off the motion
// (ult_vfx.c derive_events). Those natives were no-ops: the missing-request audit (ult_audit.h, docs/FUZZ.md §9) ranked them
// first, on every fighter. They now only emit ULT_EV_FX (ult_lua_fx.c): no RNG, nothing read back, and the handle a request
// returns is a function of its name, so the sim computes what it did before apart from the handle values the status code keeps.
// The presentation (ult_vfx.c) starts and ends the effects, as it does the scripts' (claim ult.lua.fx-requests).
//
// SimEvent.kind ULT_EV_FX, the requester SimEvent.entity (a fighter, or a weapon running its own status code), args:
//   [0] UFX_* op | UFX_F_* flags << 8
//   [1] [2] the effect's hash40 (low word, high byte), or [1] a handle (the low word of the hash40 the request returned)
//   [3] [4] the joint's hash40 (0: the model's placement)
//   [5..7] the offset (a joint's space; UFX_F_WORLD: the world position), [8..10] the rotation in degrees, [11] the scale
//   set ops: [5..7] the colour / [5] the alpha / [5] the rate / [5..7] the scale / [5..7] the place / [5..7] the rotation / [5] shown (1) or hidden (0)
//   (UFX_SET_VIS_KIND: [1] [2] the effect's hash40, as a kill_kind)
#pragma once
#include "sm_sim.h"

enum { ULT_EV_FX = 0x7E41 };
enum {
    UFX_REQ = 1,          // start an effect
    UFX_KILL_KIND,        // end the requester's effects of that name (kill_kind; end_kind: UFX_F_SOFT)
    UFX_DETACH_KIND,      // leave them where they are (detach_kind)
    UFX_KILL_HANDLE,      // the same by handle (kill, remove)
    UFX_DETACH_HANDLE,    // detach
    UFX_SET_RGB,          // set_rgb (UFX_F_LAST: set_rgb_partial_last)
    UFX_SET_ALPHA,
    UFX_SET_RATE,         // set_rate (UFX_F_LAST: set_rate_last)
    UFX_SET_SCALE,
    UFX_SET_POS,          // set_pos (PB-E2-GR): a world-placed effect's place, a followed one's offset
    UFX_SET_ROT,          // set_rot: the request's rotation, degrees
    UFX_SET_VIS_KIND,     // set_visible_kind: the requester's effects of that name shown / hidden (set_visible: by handle)
    UFX_REQ_COMMON,       // req_common: [1] [2] the common effect kind's hash40 (fighter/common/param/effect.prc id; claim ult.vfx.req-common)
    UFX_REMOVE_COMMON,    // remove_common: the same kind
    // PB-U-FXNAT (claim ult.lua.fx-last-ops): the natives that adjust the effect the requester asked last or by name
    UFX_SYNC_INIT,        // enable_sync_init_pos_last (UFX_F_LAST): the last request's particles start at the joint's present place
    UFX_SET_ZOFF,         // LAST_EFFECT_SET_OFFSET_TO_CAMERA_FLAT / the effect script's command (UFX_F_LAST): [5] units toward the camera
    UFX_NO_ROFF,          // set_disable_render_offset_last (UFX_F_LAST): the last request's own depth offset off
    UFX_LIFE_RATE,        // preset_lifetime_rate_partial: [5] the factor the NEXT requests' particle lifetimes take (the requester's)
    UFX_REMOVE_TIME,      // remove_time: [1] [2] an effect's hash40; ends the requester's effects of that name once their emitters have run out
    UFX_POST_LINE,        // request_post_effect_line_circle: [1] [2] the line's name, [3] [4] the joint, [5..6] the size (Vector2f), [7] the 3rd flag, [8..10] the vec3, [11] a float
    UFX_POST_LINE_OFF,    // remove_post_effect_line: [1] the line's id, [5] the flag
    UFX_SET_UV,           // set_custom_uv_offset: [1] the handle, [5..6] the offset (claim ult.vfx.custom-uv)
    UFX_NO_LANDING,       // effect(MA_MSC_EFFECT_SET_DISABLE_LANDING_EFFECT, bool): [11] 1 / 0; the requester's motion scripts' LANDING_EFFECTs dropped in this status (claim ult.vfx.no-landing-effect)
    UFX_SET_FRAME,        // effect(MA_MSC_EFFECT_SET_FRAME, handle, frame) (PT-U-UI): [1] the handle, [5] the frame its effect model shows (Cloud's Limit gauge; claim ult.cloud.limit-gauge-fx)
    UFX_QUAKE,            // CameraModule::req_quake / req_quake_pos (PT1230b): [1] the CAMERA_QUAKE_KIND_* constant; the camera's shake, as an expression script's QUAKE (claim ult.vfx.status-quake)
    // PT1230b ULT-SEPH (claim ult.vfx.screen-fill): the screen kinds (effect.prc common_effect_screen_data), whose scripts fill the screen's models with a colour
    UFX_REQ_SCREEN,       // req_screen: [1] [2] the screen kind's hash40 (edge_fire3_screen1, just_shield_screen ...)
    UFX_REMOVE_SCREEN,    // remove_screen: [1] [2] the kind, [5] the frames its fills fade out over
    // ULT-SAMUS2 (claim ult.vfx.instance-work-handle): the fighter's status code put the handle its last request returned into an instance work int (WorkModule
    // set_int on an INSTANCE_WORK_ID_INT, 0x100000xx), which outlives the status: [1] the handle. Its looping effect stands until the code ends it by that handle
    UFX_KEEP_HANDLE,
};
// UFX_F_TAG (UFX_REQ only): the event carries one more argument, [12], the handle the requester keeps for it, which its set and kill ops name instead of the
// hash's low word (the handle a request answers is its name's, so two of one name could not be told apart: Pac-Man's Power Pellet dots, ten of PACMAN_POWER_ESA
// removed one by one as he eats them, ult_ft_pacman_art.inc pel_dots). Below 2^31
// UFX_F_PKG (UFX_REQ, with UFX_F_TAG): [13] the fighter kind whose effect package holds the effect, in place of the requester's (Bayonetta's Witch Time
// effects on the fighter it slows, ult_slow_dodge.c)
enum { UFX_F_FOLLOW = 1, UFX_F_WORLD = 2, UFX_F_LAST = 4, UFX_F_SOFT = 8, UFX_F_TAG = 16, UFX_F_PKG = 32 };
#define UFX_NARGS 12

// The same requests from the engine's own hand-ported C++ (a native of the game's executable that asks EffectModule itself: Greninja's shadow,
// ult_status.c gek_shadow): eff the effect's hash40 (or a handle for the set / kill ops), off / rot / scale as above. A cosmetic event only.
void ult_fxreq_emit(World *w, const Entity *e, u32 op, u32 flags, u64 eff, u64 joint, const f32 off[3], const f32 rot[3], f32 scale);
static inline u32 ult_fxreq_handle(u64 eff) { return (u32)eff ? (u32)eff : 1u; }   // (the handle a request returns: the low word of its hash40, ult_lua_fx.c)
