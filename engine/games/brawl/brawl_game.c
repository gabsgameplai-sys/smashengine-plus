// brawl_game.c — the Brawl game module: controller, motion (animation and root motion), the
// per-frame phases, spawning and trace export. See brawl_game.h for the frame order.
#include "brawl_game.h"
#include "brawl_kcopy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_article.h"
#include "brawl_cliff.h"
#include "brawl_env.h"
#include "brawl_fxevent.h"
#include "brawl_damage.h"
#include "brawl_hit.h"
#include "brawl_pshield.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_player.h"

// --- controller ------------------------------------------------------------------------------------
// soController button bits (ref: soController::getButtonMask's table at 0x80AD74DC: button slots
// 0 attack 0x1, 1 special 0x2, 2 jump 0x4, 3/4 guard 0x8, 5 smash 0x20, 6 D-up 0x400, 7 D-down
// 0x1000, 8 D-side 0x800, 9 D-left 0x2000, 10 D-right 0x4000, 11 0x40, 12 0x80, 13 0xC0, 14 0x10,
// 15 0x100, 16 0x8000).
static const u32 kButtonMask[17] = { 0x1, 0x2, 0x4, 0x8, 0x8, 0x20, 0x400, 0x1000, 0x800, 0x2000, 0x4000,
                                     0x40, 0x80, 0xC0, 0x10, 0x100, 0x8000 };

u32 brawl_button_mask(s32 slot) { return slot >= 0 && slot < 17 ? kButtonMask[slot] : 0; }

// The player's C-stick options (pad_input). The smash hold's default is the game's (claim brawl.input.cstick-smash-hold): one
// constant to change.
#define BRAWL_CSTICK_HOLD_DEFAULT false
#define BRAWL_CSTICK_TILT_REACH 0.5F   // the stick an attack-mode C-stick shows on its press: past the tilts' thresholds, short
                                       // of a smash's even as a fresh flick

// The GameCube pad as the game's pad config turns it into controller values (ipPadConfig; not
// read: claim brawl.input.gc-mapping). Sticks are raw / 80 clamped to ±1 per axis; X is jump
// with both "B or X" and "Y or X" groups (0x40, 0x80), and 0x8000 is the tap-jump setting, held
// while it is on (the default; `tap_jump` false: the player's option off, the bit never set, claim brawl.input.tap-jump-bit).
// Only X, the main stick and the tap-jump bit are checked by a trace.
// The C-stick is the smash stick (claim brawl.input.cstick-smash, from the hit traces): on the frame
// it leaves neutral the stick reads its direction and attack, smash (0x20) and 0x100 are pressed;
// while it stays out only 0x100 is held. *c_out: whether it was out (kept between frames).
//
// The player's C-stick options (SmInputOpts; research/ui/controls_plan.md §4.3): `cmode` (cstick_mode) smash is the above; `chold`
// keeps the attack (0x1) down while a smash's C-stick stays out, so the smash charges until it goes back (the game's own is no
// hold, claim brawl.input.cstick-smash-hold). Another mode makes the C-stick a button (sm_cstick_button: attack A, special B,
// jump X, shield R, grab Z), held while it is out, through the mapping below; an attack or special press also points the stick
// the C-stick's way on its first frame, along its larger axis (an attack at BRAWL_CSTICK_TILT_REACH, a tilt; a special at full
// tilt). Off ignores the C-stick. What Brawl's own pad config writes in those modes is not recorded.
static void pad_input(const InputRaw *raw, bool enabled, bool tap_jump, f32 stick[2], f32 *analog, u32 *button, u8 *c_out, u8 cmode, bool chold)
{
    stick[0] = stick[1] = 0.0F;
    *analog = 0.0F;
    *button = 0;
    if (!enabled) return;
    f32 c[2] = { (f32)raw->cstick_x / 80.0F, (f32)raw->cstick_y / 80.0F };
    bool out = sm_absf(c[0]) >= 0.7F || sm_absf(c[1]) >= 0.7F;
    u32 cbtn = sm_cstick_button(cmode);
    InputRaw with_c;
    if (out && cbtn) {   // (the C-stick's button joins the pad's own)
        with_c = *raw;
        with_c.buttons |= cbtn;
        raw = &with_c;
    }
    s16 v[2] = { raw->stick_x, raw->stick_y };
    for (int i = 0; i < 2; i++) {
        // the controller's dead zone, per axis: a raw value under 23 (0.2875) reads 0 (the probe: 22 -> 0, 23 -> 0.2875, both signs; claim
        // brawl.input.deadzone). A real stick never rests on exactly 0: the Remote Missile steered to the noise without it.
        if (v[i] > -23 && v[i] < 23) v[i] = 0;
        f32 f = (f32)v[i] * 0.0125F;   // (raw x 0.0125, not / 80: the probe reads 26 as 0.325000018)
        stick[i] = f > 1.0F ? 1.0F : f < -1.0F ? -1.0F : f;
    }
    u32 b = tap_jump ? 0x8000u : 0u, in = raw->buttons;
    if (in & SM_BTN_A) b |= 0x1;
    if (in & SM_BTN_B) b |= 0x2 | 0x40;
    if (in & SM_BTN_X) b |= 0x4 | 0x40 | 0x80;
    if (in & SM_BTN_Y) b |= 0x4 | 0x80;
    if (in & (SM_BTN_L | SM_BTN_R)) b |= 0x8;
    if (in & SM_BTN_Z) b |= 0x1 | 0x8;
    if (in & SM_BTN_DU) b |= 0x400 | 0x80;   // (the probe's up taunt also sets the jump group's 0x80: sp_snake_taunt_u)
    if (in & SM_BTN_DD) b |= 0x1000;
    // (the probe's side taunt, now recordable: D-pad right gives 0xC8C0 beside the 0x8000 base, i.e. also the jump group's 0x40 | 0x80 as the up taunt does;
    // left assumed alike: samus_taunt_side)
    if (in & SM_BTN_DL) b |= 0x800 | 0x2000 | 0x40 | 0x80;   // D-pad side (slot 8), and which side (9 left, 10 right)
    if (in & SM_BTN_DR) b |= 0x800 | 0x4000 | 0x40 | 0x80;
    if (out && cmode == SM_CSTICK_SMASH) {
        b |= 0x100;
        if (!*c_out) {
            for (int i = 0; i < 2; i++) stick[i] = c[i] > 1.0F ? 1.0F : c[i] < -1.0F ? -1.0F : c[i];
            b |= 0x1 | 0x20;
        } else if (chold) {
            b |= 0x1;
        }
    } else if (out && !*c_out && (cbtn & (SM_BTN_A | SM_BTN_B))) {
        f32 reach = (cbtn & SM_BTN_B) ? 1.0F : BRAWL_CSTICK_TILT_REACH;
        bool side = sm_absf(c[0]) >= sm_absf(c[1]);
        stick[0] = side ? (c[0] > 0.0F ? reach : -reach) : 0.0F;
        stick[1] = side ? 0.0F : (c[1] > 0.0F ? reach : -reach);
    }
    *c_out = out;
    *button = b;
    u8 a = raw->l_analog > raw->r_analog ? raw->l_analog : raw->r_analog;
    *analog = (f32)a / 255.0F;
}

// The player's C-stick mode (SmInputOpts.cstick): the game's own (0) is smash. Brawl's controls screen offers Attack, Jump,
// Shield, Grab, Taunt, Special and Smash (claim brawl.ui.controls-options; the C-stick's own list is not in its strings): tilt
// reads as attack, off is kept; the C-buttons are SSB64's and read as smash here.
static u8 cstick_mode(const SmInputOpts *o)
{
    u8 m = o->cstick;
    return m == SM_CSTICK_DEFAULT || m == SM_CSTICK_CBUTTONS || m >= SM_CSTICK_COUNT ? (u8)SM_CSTICK_SMASH : m;
}

static inline void inc254(u8 *c)
{
    if (*c < 254) (*c)++;
}

// ref: soControllerImpl::update (flick thresholds ±0.25 and 0.125 at 0x80AD7528..0x80AD7530)
static void pad_update(BrawlPad *p, const f32 stick[2], f32 analog, u32 button, bool accumulate)
{
    const f32 up = 0.25F, down = -0.25F;
    if (!p->primed) {
        p->prev[0] = p->stick[0];
        p->prev[1] = p->stick[1];
        p->button_prev = p->button;
        p->primed = 1;
    } else {
        p->prev[0] = p->stick[0];
        p->prev[1] = p->stick[1];
        p->button_prev = p->button;
    }
    p->stick[0] = stick[0];
    p->stick[1] = stick[1];
    p->analog = analog;
    // (Brawl reads no analog trigger: the guard press is the pad's L/R/Z button bit alone, which pad_input sets from
    // SM_BTN_L / R / Z; ref: ipPadConfig::setupPadStatusGc 0x80048BF8, claim brawl.input.shield-digital)
    u32 b = button;
    if (b & 0x8) p->analog = 1.0F;
    p->button = b;
    u32 changed = p->button_prev ^ p->button;
    u32 trig = p->button & changed, rel = p->button_prev & changed;
    if (accumulate) {
        p->trigger |= trig;
        p->release |= rel;
    } else {
        p->trigger = trig;
        p->release = rel;
    }
    for (int ax = 0; ax < 2; ax++) {
        inc254(&p->flick_after[ax]);
        f32 v = p->stick[ax], pv = p->prev[ax];
        if (v >= up || v <= down) {
            bool pos = v >= up;
            bool held = pos ? pv >= up : pv <= down;
            if (held) {
                inc254(&p->flick[ax]);
                inc254(&p->flick_nr[ax]);
            } else {
                p->flick_after[ax] = p->flick_nr[ax] = p->flick[ax] = 0;
                s8 d = pos ? 1 : -1;
                p->flick_after_dir[ax] = p->flick_nr_dir[ax] = p->flick_dir[ax] = d;
            }
        } else {
            // resetFlickX/Y (vtable +0x40/+0x44): the flick counter reads "long ago"
            p->flick[ax] = 254;
            p->flick_dir[ax] = 0;
            p->flick_nr[ax] = 254;
        }
    }
    f32 m = sm_sqrtf(p->stick[0] * p->stick[0] + p->stick[1] * p->stick[1]);
    if (m >= sm_sqrtf(0.125F)) inc254(&p->hold[0]);
    else p->hold[0] = 0;
    for (int i = 0; i < 17; i++) {
        if (p->trigger & kButtonMask[i]) {
            p->count[i][0] = p->count[i][1];
            p->count[i][1] = 0;
        } else {
            inc254(&p->count[i][1]);
        }
    }
}

static void pad_reset(BrawlPad *p)
{
    memset(p, 0, sizeof *p);
    for (int ax = 0; ax < 2; ax++) p->flick[ax] = p->flick_nr[ax] = p->flick_after[ax] = 254;
    for (int i = 0; i < 17; i++) p->count[i][0] = p->count[i][1] = 254;
    p->hold[0] = p->hold[1] = 254;
}

// ref: ftControllerModuleImpl::update — the log of the last 10 frames' controller (the input
// buffer the transition check replays, soStatusModuleImpl::checkTransition), then the update.
static void controller_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->log_count < BRAWL_PAD_LOG_MAX) x->log_count++;
    if (x->log_count > 0) {
        x->log_index++;
        if (x->log_index >= BRAWL_PAD_LOG_MAX) x->log_index = 0;
        x->pad_log[x->log_index] = x->pad;
    }
    f32 stick[2], analog;
    u32 button;
    // the player's tap jump (SmInputOpts, default on); a partner (Nana) plays her own controller and keeps the game's (claim
    // brawl.input.tap-jump-partner)
    bool tap_jump = e->fighter.role == SM_BODY_PARTNER || sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_TAP_JUMP, true);
    const SmInputOpts *cio = sm_entity_input_opts(w, e);
    pad_input(&e->input.raw, x->input_enabled != 0, tap_jump, stick, &analog, &button, &x->cstick_out,
              cstick_mode(cio), sm_inopts_flag(cio, SM_INF_CSTICK_HOLD, BRAWL_CSTICK_HOLD_DEFAULT));
    // Project+Ex's Analog C-Stick hook (ButtonPresses.asm): LA-Float[34] C-Stick X relative to facing, LA-Float[35]
    // C-Stick Y. Mod movesets read them (C-Stick throws 2.0 selects the throw direction from them).
    f32 cx = 0.0F, cy = 0.0F;
    if (x->input_enabled && cstick_mode(cio) != SM_CSTICK_OFF) {
        cx = (f32)e->input.raw.cstick_x / 80.0F;
        cy = (f32)e->input.raw.cstick_y / 80.0F;
        cx = cx > 1.0F ? 1.0F : cx < -1.0F ? -1.0F : cx;
        cy = cy > 1.0F ? 1.0F : cy < -1.0F ? -1.0F : cy;
    }
    x->la_float[34] = cx * (f32)(e->posture.facing < 0 ? -1 : 1);
    x->la_float[35] = cy;
    if (x->pad_cpu && x->input_enabled) {
        // a CPU's pad (Nana's acts, md_down, the whole CPU: aiIpBuf): soController::getButtonMask's masks alone (1 attack, 2 special, 4 jump, 8 guard), not
        // a pad's group bits (0x40 / 0x80: sp_popo_nana_grab's Blizzard reads 0x8002)
        u32 in = e->input.raw.buttons;
        button = (button & 0x8000u) | ((in & SM_BTN_A) ? 0x1u : 0u) | ((in & SM_BTN_B) ? 0x2u : 0u) | ((in & SM_BTN_X) ? 0x4u : 0u) | ((in & (SM_BTN_L | SM_BTN_R)) ? 0x8u : 0u);
    }
    pad_update(&x->pad, stick, analog, button, e->fighter.hitlag != 0);
    x->pad_view = 0;
    // ref: soControllerModuleImpl::updateClatter (0x80762E9C) -> soControllerClatter::update (0x807655A0): while the clatter is
    // up, a change of the stick's quadrant (past IC 3204 either way, else the one it was in) and a press of A, B, X or Y each
    // take the per-input amount off, and every frame the per-frame amount; it stops at 0
    if (x->clat > 0.0F) {
        f32 thr = brawl_icf(w, 3204);
        s8 sx = x->pad.stick[0] < -thr ? -1 : x->pad.stick[0] > thr ? 1 : x->clat_x;
        s8 sy = x->pad.stick[1] < -thr ? -1 : x->pad.stick[1] > thr ? 1 : x->clat_y;
        if (sx != x->clat_x || sy != x->clat_y) {
            x->clat_x = sx, x->clat_y = sy;
            x->clat -= x->clat_in;
        }
        if (x->pad.trigger & (kButtonMask[0] | kButtonMask[1] | kButtonMask[2] | kButtonMask[3])) x->clat -= x->clat_in;
        x->clat -= x->clat_dec;
        if (x->clat < 0.0F) x->clat = 0.0F;
    }
    if (x->clat1 > 0.0F) {   // (the same update for the clatter of index 1)
        f32 thr = brawl_icf(w, 3204);
        s8 sx = x->pad.stick[0] < -thr ? -1 : x->pad.stick[0] > thr ? 1 : x->clat1_x;
        s8 sy = x->pad.stick[1] < -thr ? -1 : x->pad.stick[1] > thr ? 1 : x->clat1_y;
        if (sx != x->clat1_x || sy != x->clat1_y) {
            x->clat1_x = sx, x->clat1_y = sy;
            x->clat1 -= x->clat1_in;
        }
        if (x->pad.trigger & (kButtonMask[0] | kButtonMask[1] | kButtonMask[2] | kButtonMask[3])) x->clat1 -= x->clat1_in;
        x->clat1 -= x->clat1_dec;
        if (x->clat1 < 0.0F) x->clat1 = 0.0F;
    }
    // Core view (stick units ×80) for shared code
    e->input.stick_prev_x = e->input.stick_x;
    e->input.stick_prev_y = e->input.stick_y;
    e->input.stick_x = (s32)(x->pad.stick[0] * 80.0F);
    e->input.stick_y = (s32)(x->pad.stick[1] * 80.0F);
    e->input.hold = x->pad.button;
    e->input.tap = x->pad.trigger;
    e->input.release = x->pad.release;
}

static const BrawlPad kNeutralPad = {
    .flick = { 254, 254 }, .flick_nr = { 254, 254 }, .flick_after = { 254, 254 }, .hold = { 254, 254 },
    .count = { { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 },
               { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 },
               { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 }, { 254, 254 } },
};

// ref: ftControllerModuleImpl::setPrev
const BrawlPad *brawl_pad(const Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    s32 k = x->pad_view;
    if (k == 0) return &x->pad;
    // ref: ftControllerModuleImpl::setPrev (0x8085B3FC) takes the log entry's address when it is called, so the clearLog that follows a
    // transition found on a logged input (it cuts the count to the entry's age less one) leaves the view on that entry for the new
    // status's first step; a negative view is that (claim brawl.input.buffer-view)
    if (k < 0) k = -k;
    else if (k > x->log_count) return &kNeutralPad;
    s32 i = x->log_index - (k - 1);
    if (i < 0) i += BRAWL_PAD_LOG_MAX;
    return &x->pad_log[i];
}

s32 brawl_buffer_entries(const World *w, const Entity *e)
{
    // (buffer N counts the current frame: N - 1 logged entries; 0, the game's own: the whole 10-frame log, a press 10 frames back taken)
    s32 n = sm_inopts_buffer(sm_entity_input_opts(w, e), BRAWL_PAD_LOG + 1) - 1;
    return n < 0 ? 0 : n > BRAWL_PAD_LOG_MAX ? BRAWL_PAD_LOG_MAX : n;
}

// ref: ftControllerModuleImpl::clearLog
void brawl_pad_clear_log(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->log_count = x->pad_view - 1;
}

// --- motion ------------------------------------------------------------------------------------------

static const Clip *sub_clip_of(const World *w, const Entity *e, s32 sub)
{
    const BrawlChar *c = brawl_char(w, e);
    if (sub < 0 || (u32)sub >= c->nsubs) return NULL;
    ClipId id = c->subs[sub].clip;
    return id ? world_clip(w, id) : NULL;
}

// TransN's translation at `frame` (model units; its rest value where the clip has no track).
static Vec3 transn_at_sub(const World *w, const Entity *e, s32 sub, f32 frame)
{
    const BrawlChar *c = brawl_char(w, e);
    const Clip *cl = sub_clip_of(w, e, sub);
    Vec3 r = v3(0.0F, 0.0F, 0.0F);
    if (c->transn < 0) return r;
    if (c->skel.rest_translate) r = c->skel.rest_translate[c->transn];
    if (!cl) return r;
    const AnimTrack *t;
    if ((t = anim_find_track(cl, (u16)c->transn, SM_CH_TRA_X))) r.x = anim_track_eval(t, frame);
    if ((t = anim_find_track(cl, (u16)c->transn, SM_CH_TRA_Y))) r.y = anim_track_eval(t, frame);
    if ((t = anim_find_track(cl, (u16)c->transn, SM_CH_TRA_Z))) r.z = anim_track_eval(t, frame);
    return v3(r.x * c->model_scale, r.y * c->model_scale, r.z * c->model_scale);   // the model scale (attribute 0xB4) applies
}

static Vec3 transn_at(const World *w, const Entity *e, f32 frame) { return transn_at_sub(w, e, brawl_cext(e)->motion, frame); }

// ref: soMotionModuleImpl::getTransNTranslate: TransN's translation at the motion's current frame.
Vec3 brawl_transn_now(const World *w, const Entity *e) { return transn_at(w, e, brawl_cext(e)->frame); }

// TransN's rest translation, in world units.
static Vec3 transn_rest(const World *w, const Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    Vec3 r = v3(0.0F, 0.0F, 0.0F);
    if (c->transn >= 0 && c->skel.rest_translate) r = c->skel.rest_translate[c->transn];
    return v3(r.x * c->model_scale, r.y * c->model_scale, r.z * c->model_scale);
}

static const Clip *sub_clip(const World *w, const Entity *e, s32 sub)
{
    const BrawlChar *c = brawl_char(w, e);
    if (sub < 0 || (u32)sub >= c->nsubs || !c->subs[sub].clip) return NULL;
    return world_clip(w, c->subs[sub].clip);
}

f32 brawl_motion_end(const World *w, const Entity *e, s32 sub)
{
    const Clip *cl = sub_clip(w, e, sub);
    return cl ? cl->length : 0.0F;
}

// ref: soMotionModuleImpl::getTransNTranslateEndFrame
Vec3 brawl_motion_transn_end(const World *w, const Entity *e, s32 sub)
{
    const BrawlChar *c = brawl_char(w, e);
    const Clip *cl = sub_clip(w, e, sub);
    Vec3 r = v3(0.0F, 0.0F, 0.0F);
    if (!cl || c->transn < 0) return r;
    if (c->skel.rest_translate) r = c->skel.rest_translate[c->transn];
    const AnimTrack *t;
    if ((t = anim_find_track(cl, (u16)c->transn, SM_CH_TRA_X))) r.x = anim_track_eval(t, cl->length);
    if ((t = anim_find_track(cl, (u16)c->transn, SM_CH_TRA_Y))) r.y = anim_track_eval(t, cl->length);
    if ((t = anim_find_track(cl, (u16)c->transn, SM_CH_TRA_Z))) r.z = anim_track_eval(t, cl->length);
    return v3(r.x * c->model_scale, r.y * c->model_scale, r.z * c->model_scale);
}

void brawl_change_motion(World *w, Entity *e, s32 sub, f32 frame, f32 rate)
{
    // (Kirby's copy ability's code names the subactions of the donor's own moveset: the ability's are Kirby's)
    if (brawl_ext(e)->kb_ic) {
        const BrawlKcopy *k = brawl_kcopy_for_kind(brawl_ext(e)->kb_ic - 1);
        if (k) sub = brawl_kcopy_motion(k, sub);
    }
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    s32 old_motion = x->motion;
    // ref: soMotionModuleImpl::change (0x807201F0): a blend already running is dropped; the old
    // motion becomes the 2nd animation (its frame, rate and loop kept; frozen at frame 0 when its
    // subaction has flag 0x40) and the new one's weight starts at 0, rising 1/N per frame, when the
    // new subaction has blend-in frames N and the old one hasn't flag 0x01 (no blend out)
    const BrawlSub *os = (x->motion >= 0 && (u32)x->motion < c->nsubs) ? &c->subs[x->motion] : NULL;
    const BrawlSub *ns = (sub >= 0 && (u32)sub < c->nsubs) ? &c->subs[sub] : NULL;
    x->motion2 = -1;
    x->weight = 1.0F;
    x->weight_rate = 0.0F;
    if (os && os->clip && ns && ns->clip && ns->blend && !(os->flags & 0x01) && c->base.kind != 0x12) {   // (Mr. Game & Watch never blends: the probe's walk starts and stops show the new pose at once, claim brawl.gnw.no-blend)
        x->motion2 = x->motion;
        x->frame2 = x->frame;
        x->rate2 = x->rate;
        x->end2 = x->end;
        x->loop2 = x->loop;
        if (os->flags & 0x40) x->frame2 = x->rate2 = 0.0F;
        x->weight = 0.0F;
        x->weight_rate = 1.0F / (f32)ns->blend;
    }
    // ref: ...InheritJumpAerialM::initStatus: Motion.add2ndAnimChr(frame, 1.0, old kind) + setWeight(1.0): the old animation stays as the 2nd one, the new at
    // full weight; its TransN drives the motion energy's mode 8 (Yoshi's aerial / dodge out of the flutter; claim brawl.yoshi.flutter-kinetic)
    if (x->force2nd && os && os->clip) {
        x->motion2 = x->motion;
        x->frame2 = x->frame;
        x->rate2 = x->rate;
        x->end2 = x->end;
        x->loop2 = x->loop;
        x->weight = 1.0F;
        x->weight_rate = 0.0F;
        x->transn2 = transn_at_sub(w, e, x->motion2, x->frame2);
        x->transn2_delta = v3(0.0F, 0.0F, 0.0F);
    }
    x->force2nd = 0;
    x->inert_on = 0;
    // ref: Meta Knight's soMotionEventObserver::notifyEventChangeMotion (his module m111: 0x810957f0, through his Fighter's motion observer
    // vtable): AppealHi (motions 444 / 445, his up taunt) sets the ground shape's Fix flag, so the shape made on the frame before holds
    // for the rest of the status (status changes clear it: brawl_cliff_status). Claim brawl.metaknight.appeal-shape; the other fighters
    // whose code was read (16 of them) leave the hook empty
    if (c->base.kind == 0x16 && (sub == 444 || sub == 445)) x->shape_fix = 1;
    x->motion = sub;
    x->frame = frame;
    x->frame_prev = frame;
    x->rate = rate;
    x->motion_ended = x->motion_looped = 0;
    const BrawlSub *s = (sub >= 0 && (u32)sub < c->nsubs) ? &c->subs[sub] : NULL;
    const Clip *cl = s && s->clip ? world_clip(w, s->clip) : NULL;
    // a clung fighter (Clung_Captain / Clung_Ganon: Falcon's and Ganondorf's Dive victim) plays the grabber's own animation of
    // the subaction (soMotionModuleImpl::setShareAnimObjKind): its length is the grabber's (brawl_skel.c thrown_pose poses it)
    if (x->status == 0xEC && x->egg_by >= 0 && x->egg_by < w->nentities) {   // (Yoshi_Egg: SpecialNEgg is Yoshi's)
        const BrawlChar *cg = brawl_char(w, &w->entities[x->egg_by]);
        const BrawlSub *gs = sub >= 0 && (u32)sub < cg->nsubs ? &cg->subs[sub] : NULL;
        if (gs && gs->clip) cl = world_clip(w, gs->clip);
    }
    if ((x->status == 0xCF || x->status == 0xE6 || (x->status >= 0xD6 && x->status <= 0xD8) || x->status == 0xEE || (x->status >= 0xCC && x->status <= 0xCE) || (x->status == BST_CAPTURE_THROWN && x->captured_by >= 0 && x->captured_by < w->nentities && (brawl_char(w, &w->entities[x->captured_by])->base.kind == 0x15 || brawl_char(w, &w->entities[x->captured_by])->base.kind == 0x23)) || (x->status >= 0xE7 && x->status <= 0xEA) || (x->status >= 0xD9 && x->status <= 0xDB)) && x->captured_by >= 0 && x->captured_by < w->nentities) {
        // (Catched_Ganon .. Catched_Air_End_Ganon, the Flame Choke's victim: Fox has no CHR0 of its own for 433..436, the grabber's plays)
        const BrawlChar *cg = brawl_char(w, &w->entities[x->captured_by]);
        const BrawlSub *gs = sub >= 0 && (u32)sub < cg->nsubs ? &cg->subs[sub] : NULL;
        if (gs && gs->clip) cl = world_clip(w, gs->clip);
    }
    x->end = cl ? cl->length : 0.0F;
    // Kirby's Dummy* subactions (the Stone's: DummySpecialLwToGround...) have no animation and the frame counts on without an end (the probe: anim_frame
    // 0..148 through the stone; claim brawl.kirby.dummy-motion)
    if (!cl && s && c->base.kind == 0x05 && x->status >= BRAWL_FIRST_OWN_STATUS) x->end = 1.0e9F;
    x->loop = s && (s->flags & 0x02) ? 1 : 0;
    // a motion carried over at its end frame is over at once (soMotionModuleImpl::isEnd reads the frame against the end): Ike's Quick
    // Draw landing in SpecialSStart at frame 17 of 17 goes on to the dash that same tick (claim brawl.anim.carried-end)
    if (frame > 0.0F && !x->loop && x->end > 0.0F && frame >= x->end) x->motion_ended = 1;
    // ... and so is a one-frame motion at its first frame (Pit's AttackHi4Start has one: its status goes on to Attack_Hi4_Hold on the tick it
    // starts; the end frame is 0)
    if (cl && !x->loop && x->end <= 0.0F && frame >= x->end && frame == 0.0F) x->motion_ended = 1;
    x->blend_left = s ? s->blend : 0;
    x->moves = s && (s->flags & 0x04) ? 1 : 0;
    // The root motion's reference: a motion started from its beginning moves the fighter from TransN's
    // rest on its first step (Catch, whose TransN starts at 0.37, moves 1.263 = TransN(1) on its first
    // frame); one started part-way (Walk's speed changes keep the phase) from its value there.
    // Claim brawl.anim.transn-first-step.
    x->transn = frame == 0.0F ? transn_rest(w, e) : transn_at(w, e, x->frame);
    x->transn_delta = v3(0.0F, 0.0F, 0.0F);
    // a Pokemon's TransN movement the motion energy hasn't taken (brawl_status.c update_motion) is the motion's own: a new motion starts it
    // again. The Flamethrower's (SpecialNStart moves him back while its loop and end run with the motion energy off) was handed to the
    // first step of the walk after it, 10 units back at once; the probe's walk out of it steps the walk's own -0.074 (claim
    // brawl.pokemon.motion-acc-reset, sp_charizard_n_walk_out)
    x->poke_acc = v3(0.0F, 0.0F, 0.0F);
    x->script_rate = 1.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    memset(&e->scripts[BRAWL_THREAD_OTHER], 0, sizeof e->scripts[BRAWL_THREAD_OTHER]);
    x->hb_ahead_n = 0, x->hb_ahead_pc = 0;   // (the earlier-hitbox shift's record belongs to the main thread it scanned)
    x->switch_value[0] = x->switch_value[BRAWL_THREAD_OTHER] = 0;
    // a subaction started part-way catches its main thread up to the frame on its first step without making the
    // attacks it passes (fast_forward, cleared after that step: the probe's Meta Knight lands in SpecialNEnd at
    // frame 2 and has no hitbox, the frame-0 one passed; claim brawl.psa.catch-up-attacks)
    if (s && s->main) script_start(&e->scripts[0], s->main, 1.0F, frame, frame > 0.0F);
    if (s && s->other) script_start(&e->scripts[BRAWL_THREAD_OTHER], s->other, 1.0F, frame, false);
    x->other_fresh = s && s->other;
    x->main_fresh = s && s->main;
    brawl_sound_motion(w, e, old_motion, sub, frame);   // the sfx thread (cosmetic)
}

// Set the animation frame, keeping the subaction and its thread (04 06 / 04 14).
void brawl_set_motion_frame(World *w, Entity *e, f32 frame)
{
    BrawlExt *x = brawl_ext(e);
    x->frame = x->frame_prev = frame;
    x->transn = transn_at(w, e, frame);
    x->motion_ended = 0;
}

// ref: soAnimChr::updateFrame (frame += rate; at the end frame a looping animation subtracts it,
// another holds there), isEnd, isLooped; root motion: TransN's movement over the step.
static void motion_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->motion < 0) {
        // no motion (Dead, Standby: subaction -1): the frame still counts at the rate
        x->frame_prev = x->frame;
        x->frame += x->rate;
        return;
    }
    Vec3 t0 = x->transn;
    if (x->blend_left) x->blend_left--;
    // ref: soMotionModuleImpl::updateFrame (0x8071EB48): the 2nd animation advances at its own rate
    // (wrapping or holding at its end) and the main one's weight steps toward 1
    if (x->motion2 >= 0) {
        f32 f2 = x->frame2 + x->rate2;
        if (f2 >= x->end2) f2 = x->loop2 ? f2 - x->end2 : x->end2;
        x->frame2 = f2;
        Vec3 n2 = transn_at_sub(w, e, x->motion2, f2);
        x->transn2_delta = v3_sub(n2, x->transn2);
        x->transn2 = n2;
        f32 wt = x->weight + x->weight_rate;
        x->weight = wt > 1.0F ? 1.0F : wt < 0.0F ? 0.0F : wt;
    }
    if (x->ppart) {   // the partial animation steps at its own rate and wraps
        f32 pf = x->pframe + x->prate;
        if (pf >= x->pend) pf = x->ploop ? pf - x->pend : x->pend;
        x->pframe = pf;
    }
    x->frame_prev = x->frame;
    f32 f = x->frame + brawl_motion_step(w, e, x->frame);   // (x->rate, unless a pack or an edit times the subaction: brawl_tune.c)
    bool wrapped = false;
    if (f >= x->end) {
        if (x->loop) {
            f -= x->end;
            wrapped = true;
        } else {
            f = x->end;
        }
    }
    x->frame = f;
    x->motion_ended = !x->loop && x->frame >= x->end;
    x->motion_looped = wrapped;
    Vec3 t1 = transn_at(w, e, x->frame);
    if (wrapped) {
        // across the wrap: to the end of the loop, then from its start
        // (the start of the loop counts from the origin, not from the clip's value at frame 0: Ivysaur's Run starts at TransN z -0.0406, and the game's wrap
        // tick has 0.04 less speed than a start-relative sum; claim brawl.anim.loop-wrap-origin)
        Vec3 te = transn_at(w, e, x->end);
        x->transn_delta = v3_add(v3_sub(te, t0), t1);
    } else {
        x->transn_delta = v3_sub(t1, t0);
    }
    x->transn = t1;
    if (x->poke_on) x->poke_acc = v3_add(x->poke_acc, x->transn_delta);   // (brawl_ft_poke.c: what the motion energy has not taken yet)
    if (wrapped) script_anim_wrapped(&e->scripts[0]);
}

// --- phases ------------------------------------------------------------------------------------------

// ref: StageObject::processUpdate (controller update, status exec, motion update)
static void act(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        brawl_art_act(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    // the jostle pass ends the game's frame (brawl_jostle.c): here, before the first Brawl fighter's frame
    bool first = true;
    for (s32 i = 0; i < entity_index(w, e) && first; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_BRAWL && entity_live(&w->entities[i]))
            first = false;
    if (first) brawl_jostle_update(w);
    BrawlExt *x = brawl_ext(e);
    if (x->skip_step) {
        // created during this frame (an entrance): the rest of the frame only advances its
        // animation (the probe shows state frame 0, animation frame 1)
        motion_update(w, e);
        // ... and the subaction's waits count that frame (Olimar's Entry makes his first Pikmin at its frame 40, a tick sooner than a wait that missed it; claim brawl.entry.script-wait)
        if (e->scripts[0].script && e->scripts[0].timer > 0.0F && x->status == BST_ENTRY) e->scripts[0].timer -= x->rate;
        return;
    }
    e->sm.frame++;
    e->posture.pos_prev = e->posture.pos;
    // the revival operator runs at the start of the game frame: a Rebirth it starts counts this frame
    if (brawl_rebirth_tick(w, e)) e->sm.frame = 0;
    // ref: soStopModuleImpl (setHitStopFrame 0x80771EAC): hitlag counts down at the start of the
    // frame; while frames are left the fighter stops (no status exec, motion, energies, scripts or
    // map correction), the controller keeps reading and the status's execStop runs (the probe: the
    // counter reads 4, 3, 2, 1 on the records after a 4-frame hit and the fighter moves again on
    // the frame it reaches 0)
    bool leaving = false;
    if (e->fighter.hitlag > 0) {
        leaving = --e->fighter.hitlag == 0;
        x->frozen = !leaving;
    } else {
        x->frozen = 0;
    }
    // A thrown victim plays the thrower's animation and is placed by it (Capture_Thrown, 0x42): while the thrower is in hitlag (the throw's
    // own hit, knockback 0: Link's forward throw kick) it stands as it was, the victim's own hitlag being 0 (the probe: the frame and place
    // hold for the kick's six frames). The thrower's counter is read after its own update this frame (its port is the lower one).
    if (!x->frozen && x->status == 0x42 && x->captured_by >= 0 && x->captured_by < w->nentities) {
        const Entity *g = &w->entities[x->captured_by];
        s32 gk = brawl_char(w, g)->base.kind;   // (Link's and Toon Link's kick; Samus's throw hits move her victim on: not frozen)
        s32 ghl = g->fighter.hitlag - (x->captured_by > entity_index(w, e) ? 1 : 0);
        if (ghl > 0 && (gk == 0x02 || gk == 0x29)) x->frozen = 1;
    }
    // Mario's Cape hit (brawl_hit.c cape_hit): the victim's turn (the cape table, brawl_status.c) runs through the freeze, and
    // its motion starts over as the freeze ends
    if (x->frozen && x->cape_hide) brawl_turn_update(w, e);
    if (leaving) x->hl_hide = 0;
    if (x->cape_hide && leaving) {
        x->cape_hide = 0;
        brawl_set_motion_frame(w, e, -1.0F);
    }
    controller_update(w, e);
    brawl_guard_regen(w, e);
    // timed intangibility / invincibility (the hit module's counters; Brawl's states 1 invincible,
    // 2 intangible) count down every frame
    HitBody *hb = &e->hit.body;
    if (hb->intangible > 0 && --hb->intangible == 0 && hb->state == 0) brawl_gfx_common_remove(w, e, 0);   // (removeCommon(0) as the hit status returns to normal)
    if (hb->invincible > 0 && --hb->invincible == 0 && hb->state == 0) brawl_gfx_common_remove(w, e, 1);   // (the invincible flash ends with the timer)
    hb->timed = hb->intangible > 0 ? 2 : hb->invincible > 0 ? 1 : 0;
    if (x->frozen) {
        brawl_status_exec_stop(w, e);
        return;
    }
    if (leaving) {
        brawl_damage_leave_stop(w, e);
    }
    // ref: Fighter::processUpdate (0x80838938): the hitstun counts down on every frame out of hitlag
    s32 *hs = &x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME];
    if (*hs > 0 && --*hs <= 0) {
        *hs = 0;
        x->la_int[44] = x->la_int[61] = 0;   // (its end zeroes LA-Basic 44 Succeed_Hit_Count and 61 Fly_Reflect_Count: the bounces' limit)
    }
    // (0x8083876c: the regrab lockout counts down too)
    if (x->la_int[BRAWL_LA_CLIFF_NO_CATCH_FRAME] > 0) x->la_int[BRAWL_LA_CLIFF_NO_CATCH_FRAME]--;
    // (and LA-Basic 4 Wall_Jump_Past_Frame and 11 No_Attach_Wall_Frame: the same wall's jump and the next cling wait for them;
    // brawl_wall.c)
    if (x->la_int[4] > 0) x->la_int[4]--;
    if (x->la_int[11] > 0) x->la_int[11]--;
    // (... and the meteor cancel's delay, LA-Basic 57: brawl_damage.c)
    if (x->la_int[BRAWL_LA_METEOR_COUNTER_FRAME] > 0) x->la_int[BRAWL_LA_METEOR_COUNTER_FRAME]--;
    // the trips' lockouts (LA-Basic 9 No_Slip_Frame, 10 No_Damage_Slip_Frame: Slip_Down sets them from IC 23059 / 23057;
    // ftUtil::isSlip / isSlipDamage read them) count down the same way (assumed: not traced)
    if (x->la_int[9] > 0) x->la_int[9]--;
    if (x->la_int[10] > 0) x->la_int[10]--;
    // (... and LA-Basic 6 No_Tread_Frame, which Tread_Jump's script and exit set to IC 23073: no footstool while it runs; claim brawl.tread.chain)
    if (x->la_int[6] > 0) x->la_int[6]--;
    brawl_combo_update(e);
    brawl_flower_tick(w, e);
    // a special hitbox's rehit rate (06 15) counts the frames out of hitlag since it met each target (the probe:
    // Meta Knight's Drill Rush, rate 6, hits on 298 and 308 around a 5-frame hitlag; claim brawl.hit.rehit)
    hitbox_tick_records(&e->hit);
    brawl_turn_update(w, e);
    // a node rotation its status set goes the frame after (the probe: Fox's first SpecialHiLanding frame is
    // still pitched; brawl_uniq.h)
    if (x->xangle_on == 2) x->xangle_on = 0;
    for (int i = 0; i < 2; i++)
        if (x->nov[i].on == 2) x->nov[i].on = 0;
    brawl_status_exec(w, e);
    brawl_special_update(w, e);   // (the fighter's transactor processUpdate)
    sim_phase(w, "act.status", entity_index(w, e));   // (tools/phasefind.py: the status's own update, before the motion)
    motion_update(w, e);
    brawl_special_act_end(w, e);
}

// Held by another game's fighter (sm_xhit.h): only its captured motion runs.
void brawl_xg_held(World *w, Entity *e) { motion_update(w, e); }

// A fighter created during a frame (brawl_spawn_entry with mid_frame): the rest of that frame.
void brawl_advance_created(World *w, Entity *e)
{
    act(w, e);
    brawl_ext(e)->skip_step = 0;
}

// ref: soKineticModuleGenericImpl::updateEnergy — every enabled energy updates, the position
// moves by their sum.
static void move(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        brawl_art_move(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(e);
    // the held ledge moves with its floor (another game's moving floor, by that game's rule: env_floor_carry); a
    // static ledge moves nothing, and nothing is added (research/crossgame.md §17)
    Vec2 lc;
    if (e->situation == SM_LEDGE && x->cliff_line >= 0 && env_floor_carry(w, x->cliff_line, x->cliff_pos, &lc) &&
        (lc.x != 0.0F || lc.y != 0.0F)) {
        x->cliff_pos.x += lc.x;
        x->cliff_pos.y += lc.y;
    }
    if (x->skip_step || x->frozen) return;
    brawl_kinetics_update(w, e);
}

// ref: StageObject::processMapCorrection, then processFixPosition (subaction script, action
// script, transition check).
static void collide(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        brawl_art_collide(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    BrawlExt *x = brawl_ext(e);
    if (x->skip_step) {
        x->skip_step = 0;
        return;
    }
    if (x->frozen) {
        // the transition check still runs on a hitlag frame (the probe: Pikachu's Skull Bash, whose hit sets RA-Bit 20,
        // is in SpecialSkullBashEnd on the next frame, 6 frames of hitlag left; claim brawl.psa.hitlag-transition)
        brawl_check_transition(w, e);
        brawl_pshield_fix(w, e);
        return;
    }
    // soSituationModuleImpl::update: the changed flag lasts through the frame the kind changed (and the next
    // frame's act, until this update clears it), then a new ground contact may set it again
    x->sit_changed = 0;
    brawl_flower_item_update(w, e);   // (before the map correction and the status changes: the item reads the pose as the move left it)
    brawl_env_update(w, e);
    x->mc_ground = e->situation == SM_GROUND;
    sim_phase(w, "collide.env", entity_index(w, e));
    x->shape_pos = (Vec2){ e->posture.pos.x, e->posture.pos.y };
    brawl_fix_position(w, e);
    sim_phase(w, "collide.fix", entity_index(w, e));
    brawl_status_post(w, e);
    brawl_pshield_fix(w, e);   // (ftLink's processFixPosition, after the transition check: Link's passive shield)
    brawl_ground_movement_note(e);   // (after the transition check: Jump leaves the ground there)
}

// --- trace export (probes/dolphin/brawl_probe.c's fields) ----------------------------------------------

static const char *const kEnergyName[BRAWL_KE_COUNT] = { "motion", "gravity", "control", "stop", "damage",
                                                         "env_wind", "ground_movement", "jostle" };

static void trace_fighter_fields(const World *w, const Entity *e, FILE *o)
{
    const BrawlExt *x = brawl_cext(e);
    const BrawlChar *c = brawl_char(w, e);
    fprintf(o, "{\"port\":%d,\"char\":\"%s\",\"state\":%d", e->fighter.port, c->base.name, x->status);
    const char *sn = brawl_status_name(x->status);
    if (sn) fprintf(o, ",\"state_name\":\"%s\"", sn);
    fprintf(o, ",\"state_frame\":%u,\"anim_frame\":%.9g,\"anim_rate\":%.9g", e->sm.frame, x->frame, x->rate);
    fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g],\"facing\":%d", e->posture.pos.x, e->posture.pos.y, e->posture.pos.z,
            e->posture.facing);
    fputs(",\"vel\":{", o);
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        fprintf(o, "%s\"%s\":[%.9g,%.9g]", i ? "," : "", kEnergyName[i], x->en[i].speed[0], x->en[i].speed[1]);
    fputs("},\"x\":{\"brawl\":{\"energy_enabled\":[", o);
    for (int i = 0; i < BRAWL_KE_COUNT; i++) fprintf(o, "%s%u", i ? "," : "", (x->en_on >> i) & 1);
    fputs(e->fighter.role == SM_BODY_PARTNER ? "],\"sub\":1" : "]", o);   // (the probe's Nana record: x.brawl.sub 1)
    fprintf(o, ",\"situation\":%d,\"motion_kind\":%d,\"hit_stop_real_frame\":%d,\"damage_reaction_frame\":%d",
            x->sit_special ? x->sit_special : e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2, x->motion,
            x->cape_hide || x->hl_hide ? 0 : e->fighter.hitlag,
            x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME]);
    fprintf(o, ",\"cliff_no_catch_frame\":%d", x->la_int[BRAWL_LA_CLIFF_NO_CATCH_FRAME]);
    fprintf(o, ",\"shield\":%.9g", x->la_float[BRAWL_LA_GUARD_SHIELD]);
    if (x->poke_on) fprintf(o, ",\"stamina\":%.9g", x->la_float[19]);   // (the Pokemon's stamina module: its seconds only run in a match with the Trainer, its attack costs everywhere; brawl_ft_poke.c)
    fputs(",\"stick_reverse_x\":0", o);
    fprintf(o, ",\"ecb_rhombus\":{\"center\":[%.9g,%.9g],\"offset\":[0,0],\"x18\":%.9g,\"height\":%.9g}}}",
            e->posture.pos.x + x->ecb_center.x, e->posture.pos.y + x->ecb_center.y, x->ecb_half_w, x->ecb_h);
    fprintf(o, ",\"jumps_used\":%d,\"percent\":%.9g,\"hitlag\":%d", x->la_int[1], e->fighter.percent,
            x->cape_hide || x->hl_hide ? 0 : e->fighter.hitlag);
    fprintf(o, ",\"stick\":[%.9g,%.9g],\"buttons\":%u", x->pad.stick[0], x->pad.stick[1], x->pad.button);
}

static void trace_fighter(const World *w, const Entity *e, FILE *o)
{
    trace_fighter_fields(w, e, o);
    fputc('}', o);
}

void brawl_trace_fighter_hits(const World *w, const Entity *e, FILE *o)
{
    trace_fighter_fields(w, e, o);
    brawl_trace_hits(w, e, o);
    fputc('}', o);
}

static const StateDef *state_def(s32 id)
{
    (void)id;
    return NULL;   // Brawl's statuses are table-driven (brawl_status.c), not StateDefs
}

static void input_from_pad(const SmPad *p, const SmInputOpts *opts, InputRaw *out)
{
    (void)opts;   // no option reads the pad conversion yet
    memset(out, 0, sizeof *out);
    out->stick_x = p->sx;
    out->stick_y = p->sy;
    out->cstick_x = p->cx;
    out->cstick_y = p->cy;
    out->l_analog = p->l;
    out->r_analog = p->r;
    u32 b = 0, in = p->buttons;
    if (in & SM_PAD_A) b |= SM_BTN_A;
    if (in & SM_PAD_B) b |= SM_BTN_B;
    if (in & SM_PAD_X) b |= SM_BTN_X;
    if (in & SM_PAD_Y) b |= SM_BTN_Y;
    if (in & SM_PAD_Z) b |= SM_BTN_Z;
    if (in & SM_PAD_L) b |= SM_BTN_L;
    if (in & SM_PAD_R) b |= SM_BTN_R;
    if (in & SM_PAD_START) b |= SM_BTN_START;
    if (in & SM_PAD_DU) b |= SM_BTN_DU;
    if (in & SM_PAD_DD) b |= SM_BTN_DD;
    if (in & SM_PAD_DL) b |= SM_BTN_DL;
    if (in & SM_PAD_DR) b |= SM_BTN_DR;
    out->buttons = b;
}

// Bone world positions for drawing (GameModule.bones): the posed model (animation, blend, leg IK),
// the matrices hurtboxes and hitboxes read. Not sim state: recomputed from the motion state.
// The hitbox display's armour (GameModule.armoured): PSA 1E 00's super or heavy armour while it is up (BrawlExt.armor_kind,
// brawl_armor_holds). Presentation only.
static bool armoured(const World *w, const Entity *e)
{
    (void)w;
    return e->kind == SM_KIND_FIGHTER && brawl_cext(e)->armor_kind != 0;
}

static u32 bones(const World *w, const Entity *e, Vec3 *pos, s16 *parent, u32 max)
{
    if (e->kind != SM_KIND_FIGHTER) return 0;
    const BrawlChar *c = brawl_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 n = brawl_skel_pose(w, e, m);
    if (n > max) n = max;
    for (u32 j = 0; j < n; j++) {
        pos[j] = v3(m[j].m[3][0], m[j].m[3][1], m[j].m[3][2]);
        parent[j] = j < c->skel.njoints ? c->skel.parent[j] : -1;
    }
    return n;
}

// GameModule.bone_mats: the same pose with its axes (tools/phasefind.py).
static u32 bone_mats(const World *w, const Entity *e, Mat43 *m, u32 max)
{
    if (e->kind != SM_KIND_FIGHTER) return 0;
    Mat43 all[SM_MAX_BONES];
    u32 n = brawl_skel_pose(w, e, all);
    if (n > max) n = max;
    memcpy(m, all, n * sizeof *m);
    return n;
}

static void respawn(World *w, Entity *e, Vec3 pos, s32 facing);

// GameModule.entry: the match start's entrance (sm_start.h), as brawl_spawn_entry gives the trace harness: Entry
// (0x10E, its action picking EntryR or EntryL), Wait at the motion's end, control off until GO (claim
// brawl.entry.flow). Every fighter enters at once (the game brings the ports in one after another: divergence
// brawl.entry.stagger), without the entrance's article (the pipe, the Arwing: Fit<F>Entry.pac isn't read).
static void entry(World *w, Entity *e)
{
    brawl_ext(e)->input_enabled = 0;
    if (brawl_is_pokemon(brawl_char(w, e)->base.kind) && w->players[e->fighter.port].n >= 2 && player_is_active(w, e)) {
        // the Pokemon's player has his Trainer in the match: he enters, throws the ball where the Pokemon will stand and the Pokemon comes out of it, 18 ticks on
        // (the probe: Standby, then Entry; claim brawl.pokemon.start-ball)
        brawl_poke_trainer_ensure(w, e);
        brawl_poke_start_ball(w, e->fighter.port, e->posture.pos);
        brawl_ext(e)->poke_hold = 18;
        brawl_ext(e)->hidden = 1;
        brawl_change_status(w, e, BST_WAIT);
        return;
    }
    brawl_change_status(w, e, BST_ENTRY);
}

// GameModule.entering: in Entry (0x10E), or the Pokemon waiting for its Trainer's ball
static bool entering(const World *w, const Entity *e)
{
    (void)w;
    return brawl_cext(e)->status == BST_ENTRY || brawl_cext(e)->poke_hold > 0;
}

// GameModule.entry_delay: the players come in one after another, port k of n 1.5 s * k / (n - 1) after the first (the first's
// entrance began the tick before the traces' first: 29 / 59 / 89 with four, 44 / 89 with three, 89 with two). Until then the
// fighter does not exist in the game (ref: stOperatorAppearanceFighter::processBegin, the table at 0x80ADABE0; claim
// brawl.entry.stagger).
static u32 entry_delay(const World *w, const Entity *e, s32 order, s32 count)
{
    (void)w, (void)e;
    if (order <= 0 || count < 2) return 0;
    return (u32)(90 * order / (count - 1) - 1);
}

// GameModule.start_point: the game shuffles the start points. stMelee's constructor fills its table with 0, 1, 2, 3 and swaps
// two of its first `count` entries 32 times (each picked with randi(count) from g_mtRand); the match's k-th player starts at
// Player<table[k]>N (ref: stMelee::__ct @809435f0, stMelee::getFighterStartPos @809442f4; claim brawl.stage.spawn-order). The
// draws are a stream of the match seed here (the game's come from its own random state at the stage's creation; no sim stream
// is used).
static s32 start_point(const World *w, s32 order, s32 count, s32 port)
{
    if (order < 0 || order > 3) return port;
    s32 t[4] = { 0, 1, 2, 3 }, m = count < 4 ? count : 4;
    u32 x = w->rules.seed ^ 0x53545054u;   // (the seed mixed (murmur3's finaliser), then xorshift32; "STPT")
    x ^= x >> 16, x *= 0x85EBCA6Bu, x ^= x >> 13, x *= 0xC2B2AE35u, x ^= x >> 16;
    if (!x) x = 1;
    for (s32 k = 0; m > 1 && k < 32; k++) {
        s32 ab[2];
        for (s32 j = 0; j < 2; j++) {
            x ^= x << 13, x ^= x >> 17, x ^= x << 5;
            ab[j] = (s32)(((u64)(x >> 8) * (u32)m) >> 24);
        }
        s32 v = t[ab[0]];
        t[ab[0]] = t[ab[1]], t[ab[1]] = v;
    }
    return t[order];
}

// GameModule.start_lr: toward the nearest other player's start point (|dx|); one within 5 units, or none, leaves it to the side
// of the camera's centre the fighter stands on (ref: stLoaderPlayer::calcFighterLR @809492a4).
static s32 start_lr(const World *w, Vec3 at, const Vec3 *rivals, s32 n)
{
    f32 best = 999999.0F, dx = 0.0F;
    s32 near = -1;
    for (s32 i = 0; i < n; i++) {
        f32 d = rivals[i].x - at.x, a = d < 0.0F ? -d : d;
        if (best > a) best = a, dx = d, near = i;
    }
    if (near >= 0 && dx < -5.0F) return -1;
    if (near >= 0 && dx > 5.0F) return 1;
    const Stage *st = world_stage((World *)w);
    f32 mid = st ? 0.5F * (st->camera.left + st->camera.right) : 0.0F;
    return at.x <= mid ? 1 : -1;
}

// GameModule.match_hold: control on for every Brawl fighter at GO (the harness's input_enabled at the traced GO).
static void match_hold(World *w, bool hold)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if ((e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->game == SM_GAME_BRAWL) brawl_ext(e)->input_enabled = !hold;
    }
}

// GameModule.results_cancel: the taunt (status 0x10C, Appeal) left for Wait through brawl_change_status (its subaction change stops the transient and
// status sounds; the owner's other sounds, a taunt's voice, are cut here: a real taunt can't be interrupted).
static void results_cancel(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || brawl_ext(e)->status != 0x10C) return;
    brawl_sound_stop_all(w, e);
    brawl_change_status(w, e, BST_WAIT);
}

// GameModule.results_silence: every sound the entity holds cut (the results handoff puts it away).
static void results_silence(World *w, Entity *e) { brawl_sound_stop_all(w, e); }

extern const SplitRules kBrawlSplitRules;   // (its split file)
const GameModule kBrawlGame = {
    .name = "brawl",
    .id = SM_GAME_BRAWL,
    .unit_scale = 1.0F,
    .env = BRAWL_ENV_RULES,
    .state_def = state_def,
    .act = act,
    .stage_step = brawl_ground_step,
    .move = move,
    .collide = collide,
    .script_flow = brawl_script_flow,
    .script_threads = SM_SCRIPT_THREADS_MAX,
    .hit = &kBrawlHitRules,
    .article = &kBrawlArticleRules,
    .xg = &kBrawlXgRules,
    .piece = &kBrawlPieceRules,   // the Subspace enemies' hittable pieces (brawl_art_enemy.c); no piece exists unless a match spawns enemies
    .split = &kBrawlSplitRules,   // split matches (sm_split.h)
    .trace_fighter = trace_fighter,
    .input_from_pad = input_from_pad,
    .follow_input = brawl_follow_input,
    .follow_cpu = brawl_ai_nana,
    .spawn = brawl_spawn_fighter,
    .respawn = respawn,
    .start_point = start_point,
    .start_lr = start_lr,
    .reviving = brawl_rebirth_reviving,
    .ko = brawl_ko,             // the top's KO is the game's (Fighter::checkDead: brawl_check_dead)
    .ko_top_own = true,
    .ko_predict = brawl_ko_predict,
    .bodies = brawl_bodies,
    .follow_delay = 5,   // Nana plays Popo's pad five frames late (the probe's pad rows; claim brawl.nana.follow)
    .partner_on_lead = true,   // Nana spawns on Popo (the probe's first rows; claim brawl.popo.nana-entry): 10 units behind, her entrance ended in a jump to him
    .bones = bones,
    .armoured = armoured,
    .bone_mats = bone_mats,
    .char_save = brawl_char_save,
    .char_free = brawl_char_free,
    .entry = entry,
    .entering = entering,
    .entry_delay = entry_delay,
    .match_hold = match_hold,
    .pve_step = brawl_pve_step,
    .results_cancel = results_cancel,
    .results_silence = results_silence,
};

// --- spawning ------------------------------------------------------------------------------------------

static void fighter_init(World *w, Entity *e, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    BrawlExt *x = brawl_ext(e);
    e->fighter.chr = chr;
    e->fighter.port = port;
    e->posture.pos = e->posture.pos_prev = pos;
    e->posture.facing = facing;
    e->situation = SM_GROUND;
    x->status = x->prev_status = -1;
    x->pending_status = -1;
    x->motion = x->motion2 = -1;
    x->weight = 1.0F;
    x->log_count = x->log_index = -1;
    pad_reset(&x->pad);
    brawl_env_spawn(w, e);
    brawl_hit_spawn(w, e);
    // ref: Fighter::onStart (0x80837480): the shield at IC 3233, its floor LA-Float 4 at -1
    x->la_float[BRAWL_LA_GUARD_SHIELD] = brawl_ic_basic_f(w, e, 3233);
    x->la_float[4] = -1.0F;
    x->atk_mul_status = 1.0F;
    x->power_mul = 1.0F;
    x->nattr_ov = 0;
    x->la_float[1] = 1.0F;   // Fall_X_Accel_Mul (ftStatusUniqProcessFall::exitStatus puts it back to 1)
    x->combo_kind = x->combo_timer = x->combo_status = -1;
    x->cliff_line = x->cliff_hold = -1;
    if (!x->poke_on && brawl_char(w, e) && brawl_is_pokemon(brawl_char(w, e)->base.kind)) brawl_poke_init(x, brawl_char(w, e)->base.kind);   // (a Pokemon's stamina: kept through a wake, brawl_players.c)
    if (brawl_char(w, e)->base.kind == 0x23) brawl_rob_spawn(w, e);   // (R.O.B.: the Robo Beam's charge counter)
    if (brawl_char(w, e)->base.kind == 0x10) x->la_bit[1] |= 1u << (62 - 32);   // Nana, the sub-fighter: LA-Bit 62 (the Entry action and ftPopoStatusUniqProcessEntry branch on it)
}

// A form waking up (brawl_players.c, player_form_wake): the spawn's init on the entity in place.
void brawl_fighter_reinit(World *w, Entity *e)
{
    fighter_init(w, e, e->fighter.chr, e->fighter.port, e->posture.pos, e->posture.facing);
}

// Zero Suit Samus is built with her Paralyzer (article 0, the probe's id 0) made; the eight pieces of her entrance armor (article 3)
// follow in her entrance, so the first article a match makes after them is the tenth (the probe's ids; claim brawl.zss.entrance,
// divergence brawl.zss.entrance)
static void zss_built_articles(World *w, const Entity *e)
{
    const BrawlChar *c = brawl_char(w, e);
    if (c && c->base.kind == 0x18) brawl_world(w)->article_serial += 1;
}

Entity *brawl_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing) { return brawl_spawn_fighter_at(w, chr, port, pos, facing, -1); }

// ... in a given entity slot (the trace harness keeps a player's bodies together; -1 the first free)
Entity *brawl_spawn_fighter_at(World *w, CharId chr, s32 port, Vec3 pos, s32 facing, s32 slot)
{
    const CharData *cd = world_char(w, chr);
    if (!cd || cd->game != SM_GAME_BRAWL) return NULL;
    Entity *e = slot >= 0 && slot < w->nentities ? world_reset_entity(w, slot, SM_KIND_FIGHTER, &kBrawlGame) : world_spawn(w, SM_KIND_FIGHTER, &kBrawlGame);
    if (!e) return NULL;
    fighter_init(w, e, chr, port, pos, facing);
    zss_built_articles(w, e);
    // Standing with control on (a respawned form, a test match); the match start's entrance and countdown come
    // after (GameModule.entry, match_hold: sm_start.h). The trace harness spawns through brawl_spawn_entry and
    // switches control on at GO itself.
    brawl_ext(e)->input_enabled = 1;
    brawl_change_status(w, e, BST_WAIT);
    return e;
}

// ... into entity slot `slot` (reserved by the harness for a fighter that enters later, so that fighters keep the lower slots the game's
// task order puts them in front of the articles: Zero Suit Samus's entrance armor is made before the others enter), or the first free one
Entity *brawl_spawn_entry_at(World *w, CharId chr, s32 port, Vec3 pos, s32 facing, bool mid_frame, s32 slot)
{
    const CharData *cd = world_char(w, chr);
    if (!cd || cd->game != SM_GAME_BRAWL) return NULL;
    Entity *e = slot >= 0 && slot < w->nentities ? world_reset_entity(w, slot, SM_KIND_FIGHTER, &kBrawlGame) : world_spawn(w, SM_KIND_FIGHTER, &kBrawlGame);
    if (!e) return NULL;
    fighter_init(w, e, chr, port, pos, facing);
    zss_built_articles(w, e);
    brawl_change_status(w, e, BST_ENTRY);
    brawl_ext(e)->skip_step = mid_frame ? 1 : 0;
    return e;
}

// The stock rules counted a KO and the fighter has stocks left (GameModule.respawn): Brawl's own flow
// brings it back (Dead, Standby's wait, the revival platform at the stage's restart point: brawl_cliff.c),
// so the core's point and facing aren't used, and GameModule.reviving keeps the rules off it until the
// platform ends; a fighter the core found outside the blast zone that the game's KO check hasn't taken
// out (a top exit the game's conditions refuse: claim brawl.ko.top) is put into Dead.
static void respawn(World *w, Entity *e, Vec3 pos, s32 facing)
{
    (void)pos, (void)facing;
    brawl_rebirth_respawn(w, e);
}
