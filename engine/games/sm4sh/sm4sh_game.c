// sm4sh_game.c — the Smash 4 game module: controller, motion (animation and root motion), the
// per-frame phases, spawning and trace export. See sm4sh_game.h for the frame order.
#include "sm4sh_game.h"
#include "sm4sh_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc.h"
#include "sm4sh_script.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_pikmin.h"
#include "sm4sh_weapon.h"
#include "sm_pack.h"
#include "sm_inopts.h"

// --- params ------------------------------------------------------------------------------------------------

// The loaded value, or the lab's (a commit in the World, the match's pack: sm4sh_tune.c). Every read of these goes through here.
f32 sm4sh_fp_plain(const World *w, const Entity *e, u32 field)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    if (field >= c->nfp) return 0.0F;
    const SmPack *pk = sim_ofc(w)->pack;
    return w->params.n || (pk && pk->n) || sm_param_on ? sm4sh_tune_fp(w, e, c, field, c->fp[field]) : c->fp[field];
}

// (Shulk's art scales its fields: sm4sh_monado.c)
f32 sm4sh_fp(const World *w, const Entity *e, u32 field)
{
    // (another game's fighter owning a Smash 4 weapon, a reflector that took it over, has no Smash 4 fields: its size 1, the rest 0; the
    // cross-game defend test, brawl:wolf on Pikachu's Thunder Jolt, read Wolf's entity as a Smash 4 one and crashed)
    if (e->game != SM_GAME_SM4SH) return field == SM4SH_FP_SIZE ? 1.0F : 0.0F;
    f32 v = sm4sh_fp_plain(w, e, field);
    if (e->kind == SM_KIND_FIGHTER && sm4sh_cext(e)->art_on > 0) v *= sm4sh_monado_fp(w, e, field);
    if (e->kind == SM_KIND_FIGHTER && field <= 25) v *= sm4sh_meters_fp(w, e, field);   // (Cloud's Limit)
    return v;
}

f32 sm4sh_cp(const World *w, const Entity *e, u32 field)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    if (field >= c->ncp) return 0.0F;
    const SmPack *pk = sim_ofc(w)->pack;
    return w->params.n || (pk && pk->n) || sm_param_on ? sm4sh_tune_cp(w, e, field, c->cp[field]) : c->cp[field];
}

// The held fighter's motion kinds a thrower animates (Sm4shChar.thrown): Thrown F / B / Hi / Lw, the cargo carry's four throws
// and its ShoulderedDonkey; -1 for its own.
static const s32 kThrownKind[SM4SH_THROWN_N] = { S4M_THROWN_F, S4M_THROWN_B, S4M_THROWN_HI, S4M_THROWN_LW, S4M_SHOULDERED_THROWN_F,
                                                 S4M_SHOULDERED_THROWN_F + 1, S4M_SHOULDERED_THROWN_F + 2, S4M_SHOULDERED_THROWN_F + 3, S4M_SHOULDERED };
s32 sm4sh_thrown_kind(s32 slot) { return slot >= 0 && slot < SM4SH_THROWN_N ? kThrownKind[slot] : -1; }
s32 sm4sh_thrown_slot(s32 kind)
{
    for (s32 k = 0; k < SM4SH_THROWN_N; k++)
        if (kThrownKind[k] == kind) return k;
    return -1;
}

const Sm4shMotionDef *sm4sh_motion_def(const World *w, const Entity *e, s32 kind)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    s32 tc = sm4sh_cext(e)->thrown_chr;
    s32 slot = sm4sh_thrown_slot(kind);
    if (slot < 0 && tc >= 0 && kind >= 0 && (u32)kind < c->nmotions) slot = sm4sh_capt_slot(c->motions[kind].hash);   // (a special's capture motion)
    if (slot >= 0 && tc >= 0 && (u32)tc < c->nthrown && c->thrown[tc][slot].clip) return &c->thrown[tc][slot];
    return kind >= 0 && (u32)kind < c->nmotions ? &c->motions[kind] : NULL;
}

bool sm4sh_motion_animated(const World *w, const Entity *e, s32 kind)
{
    const Sm4shMotionDef *m = kind >= 0 ? sm4sh_motion_def(w, e, kind) : NULL;
    return m && m->clip;
}

enum { CP_DASH_EXIT_MUL = 13 };   // "Dash Exit Momentum Multiplier" (0.67)

// --- controller -------------------------------------------------------------------------------------------
// The fighter's ControlModule copies its input source every tick (probes/cemu ADDRESSES.md: the pad
// copy at 0x020035FC on 1.1.7): the stick as the game's floats (the GamePad's already processed),
// the button word. The command flags the statuses read (the MSC's global 0x18) are made natively;
// they follow Ultimate's ControlModule::exec_command (main+0x6BAC10) with Smash 4's thresholds from
// fighter_param_common (claims sm4sh.input.*): the flick counters count frames since the stick
// crossed ±0.25, each command stays visible for its life (common 0, or the player's buffer frames:
// sm4sh_cmd_life), held or not.

f32 sm4sh_pad_stick_value(s16 raw)
{
    f32 v = (f32)raw / (f32)SM4SH_STICK_UNIT;
    if (v > 1.0F) v = 1.0F;
    if (v < -1.0F) v = -1.0F;
    return v;
}

// Button bits of the input source (ADDRESSES.md): 0x1 attack, 0x2 special, 0x4 jump, 0x8 guard,
// 0x10 catch, 0x400/0x1000 appeal hi/lw; 0x8000 the tap-jump setting (on), which the source carries
// from a few ticks after the fighter exists (fed).
u32 sm4sh_pad_buttons(const InputRaw *raw, u32 flick_jump_bit)
{
    u32 b = flick_jump_bit, in = raw->buttons;
    if (in & SM_BTN_A) b |= 0x1;
    if (in & SM_BTN_B) b |= 0x2;
    if (in & (SM_BTN_X | SM_BTN_Y)) b |= 0x4;
    if (in & (SM_BTN_L | SM_BTN_R)) b |= 0x8;
    if (in & SM_BTN_Z) b |= 0x18;
    if (in & SM_BTN_DU) b |= 0x400;
    if (in & SM_BTN_DD) b |= 0x1000;
    if (in & SM_BTN_DL) b |= 0x800 | 0x2000;   // the side taunt (the probe's left 0x2800, right 0x4800)
    if (in & SM_BTN_DR) b |= 0x800 | 0x4000;
    return b;
}

u8 sm4sh_cmd_life(const World *w, const Entity *e)
{
    // ref: claim sm4sh.input.buffer-option (the player's N counts the press's tick: N + 1 is the game's 11 at N = 10)
    s32 n = sm_inopts_buffer(sm_entity_input_opts(w, e), 0);
    return n ? (u8)(n + 1) : (u8)sm4sh_cp(w, e, SM4SH_CP_PRECEDE);
}

static inline void inc254(u8 *c)
{
    if (*c < 254) (*c)++;
}

static void pad_flicks(Sm4shPad *p)
{
    for (int ax = 0; ax < 2; ax++) {
        f32 v = p->stick[ax], pv = p->prev[ax];
        if (v >= 0.25F || v <= -0.25F) {
            bool pos = v >= 0.25F;
            bool held = pos ? pv >= 0.25F : pv <= -0.25F;
            if (held) {
                inc254(&p->flick[ax]);
            } else {
                p->flick[ax] = 0;
                p->flick_dir[ax] = pos ? 1 : -1;
            }
        } else {
            p->flick[ax] = 254;
            p->flick_dir[ax] = 0;
        }
    }
}

// The fighter stands in a stop this tick (sm4sh_hitstop_tick will hold it: a count past 1 left).
static bool sm4sh_stop_held(const Sm4shExt *x) { return x->stop_victim > 1 || x->stop_attack > 1; }

static void pad_commands(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shPad *p = &x->pad;
    f32 s = p->stick[0] * (f32)e->posture.facing;
    // (a C-stick smash's tick moves nothing: no dash or turn from it)
    bool gate = !p->c_smash && ((f32)p->flick[0] < sm4sh_cp(w, e, SM4SH_CP_DASH_FLICK_X) || sm4sh_sflag(x, S4_SF_RUN_FALL));
    f32 dash = sm4sh_cp(w, e, SM4SH_CP_DASH_STICK_X);
    u32 set = 0;
    if (gate && s <= -dash) set |= S4_CMD_TURN_DASH;
    if (gate && s >= dash) set |= S4_CMD_DASH;
    if (s <= sm4sh_cp(w, e, SM4SH_CP_TURN_STICK_X) && !p->c_smash) set |= S4_CMD_TURN;
    if (p->trigger & 0x4) set |= S4_CMD_JUMP_BUTTON;
    // the stick jump (tap jump on): once per flick, the stick up past jump_stick_y within
    // jump_flick_y frames of crossing
    f32 jy = sm4sh_cp(w, e, SM4SH_CP_JUMP_STICK_Y);
    if (p->stick[1] < jy) {
        p->jump_flick = sm4sh_cp(w, e, SM4SH_CP_JUMP_FLICK_Y);
    } else if (p->jump_flick > (f32)p->flick[1]) {
        if ((p->button & 0x8000) && !p->c_smash) set |= S4_CMD_JUMP;
        p->jump_flick = (f32)p->flick[1];
    }
    // attacks, catch, escape (claim sm4sh.input.attack-commands, Ultimate's exec_command pattern): A with the
    // stick past the dash threshold (common 7) within the dash flick (common 8) is the forward smash, with
    // the stick inside the tilt thresholds (common 49, 52, 53) the neutral attack; the catch button's press;
    // the stick down past common 43 within common 44 frames of its flick (the spot dodge, with the guard)
    // The rest of the attacks (claim sm4sh.input.more-attacks: fighter_param_common's community-labelled
    // thresholds, Ultimate's exec_command pattern; no trace presses A with the stick tilted or flicked up
    // or down): the up / down smash, the stick up or down past common 58 / 60 within common 59 / 61 frames
    // of its flick; the tilts, the stick outside the neutral attack's box, up or down (common 52 / 53)
    // when that axis is the larger, else forward (common 49); any press is the aerial's command.
    if (p->trigger & 0x1) {
        f32 ax = sm_absf(p->stick[0]), sy = p->stick[1];
        set |= S4_CMD_ATTACK_AIR;
        if (ax >= dash && (f32)p->flick[0] < sm4sh_cp(w, e, SM4SH_CP_DASH_FLICK_X)) {
            set |= S4_CMD_ATTACK_S4;
            p->s4_lr = p->stick[0] > 0.0F ? 1 : -1;   // (the command keeps its side: claim sm4sh.attack.s4-start-turn)
        } else if (sy >= sm4sh_cp(w, e, 58) && (f32)p->flick[1] < sm4sh_cp(w, e, 59)) set |= S4_CMD_ATTACK_HI4;
        else if (sy <= sm4sh_cp(w, e, 60) && (f32)p->flick[1] < sm4sh_cp(w, e, 61)) set |= S4_CMD_ATTACK_LW4;
        else if (ax < sm4sh_cp(w, e, 49) && sy < sm4sh_cp(w, e, 52) && sy > sm4sh_cp(w, e, 53))
            set |= S4_CMD_ATTACK_N;
        else if (sm_absf(sy) > ax) set |= sy > 0.0F ? S4_CMD_ATTACK_HI3 : S4_CMD_ATTACK_LW3;
        else set |= S4_CMD_ATTACK_S3;
    }
    // A and B together (pad_ab_chord): the smash the stick picks, up, down or forward (even with the stick neutral), and no special (claim
    // sm4sh.input.ab-smash; the stick's directions follow Ultimate's rule, ult.input.smash-chord)
    if (p->ab_chord) {
        f32 sy = p->stick[1];
        set &= ~(u32)(S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_HI4 | S4_CMD_ATTACK_LW4);
        if (sy >= sm4sh_cp(w, e, 58)) set |= S4_CMD_ATTACK_HI4;
        else if (sy <= sm4sh_cp(w, e, 60)) set |= S4_CMD_ATTACK_LW4;
        else {
            set |= S4_CMD_ATTACK_S4;
            // (the chord's side: the stick's past Ultimate's turn dead zone, 0.3 (ult.tantan.turn-command), else none; not recorded)
            p->s4_lr = p->stick[0] >= 0.3F ? 1 : p->stick[0] <= -0.3F ? -1 : 0;
        }
        set |= S4_CMD_ATTACK_AIR;
    }
    // the specials (claim sm4sh.input.special-commands; fighter_param_common 98 "Side+B Sensitivity" 0.6, 99
    // "Up+B/Down+B Sensitivity" 0.55, Ultimate's exec_command order)
    if (p->trigger & 0x2) {
        f32 ud = sm4sh_cp(w, e, 99), sd = sm4sh_cp(w, e, 98), sy = p->stick[1];
        // (every direction past its threshold is set, the diagonal's two included: the status group picks by its own order, the ground's S first and the
        // air's Hi, Lw, S, N, msc script_40 / 52. sp_ryu_hi_cmd 326: the stick at (0.7, -0.7) with B starts the side special on the ground; claim sm4sh.input.special-diagonal)
        if (sy >= ud) set |= S4_CMD_SPECIAL_HI;
        if (sy <= -ud) set |= S4_CMD_SPECIAL_LW;
        // (but not the side for a stick at least as far up as it is sideways: the ground group asks S first, and the game starts the up
        // special out of a run's brake with the stick at (0.7, 0.7): upb_ledge_zelda_side / _purin_side / _reflet_side 332 ..; the down
        // diagonal keeps both (sp_ryu_hi_cmd). Tier 4: one angle recorded; claim sm4sh.input.special-up-diagonal)
        // (that is the ground's: in the air the game sets both, the air group asking Hi first: Bayonetta's B at (-0.95, 0.975) after her Witch Twist
        // shows the command word 0x6000, S and Hi, and starts the Afterburner Kick once the twist's flag refuses the up special, sp_bayonetta_hi_s_air
        // 464 .. 471; claim sm4sh.input.special-up-diagonal-air)
        const bool up_diag = sy >= ud && sy >= sm_absf(p->stick[0]) && e->situation == SM_GROUND;
        if (sm_absf(p->stick[0]) >= sd && !up_diag) set |= S4_CMD_SPECIAL_S;
        // (Duck Hunt's press with his can or clay out shoots it and is no special; a side press shoots the clay too: sm4sh_art_dhj.c)
        if ((set & S4_CMD_SPECIAL_S) && !(set & (S4_CMD_SPECIAL_HI | S4_CMD_SPECIAL_LW)) && sm4sh_artd_clay_side_press(w, e)) set &= ~(u32)S4_CMD_SPECIAL_S;
        else if (!(set & (S4_CMD_SPECIAL_HI | S4_CMD_SPECIAL_LW | S4_CMD_SPECIAL_S)) && !sm4sh_artd_can_press(w, e)) set |= S4_CMD_SPECIAL_N;
    }
    // the grab: the catch button's press, or an attack press with the guard held (category 2's guarded attack word 0x1603C0, sm4sh_cmdwords.c;
    // the grab out of shield, mech_oos_grab 400: claim sm4sh.guard.oos)
    if ((p->trigger & 0x10) || ((p->trigger & 0x1) && (p->button & 0x8))) set |= S4_CMD_CATCH;
    if (p->stick[1] <= sm4sh_cp(w, e, 43) && (f32)p->flick[1] < sm4sh_cp(w, e, 44)) set |= S4_CMD_ESCAPE;
    // the rolls (common 45 / 46, "Roll Sensitivity" / "Roll Input Window")
    if (sm_absf(p->stick[0]) >= sm4sh_cp(w, e, 45) && (f32)p->flick[0] < sm4sh_cp(w, e, 46))
        set |= s >= 0.0F ? S4_CMD_ESCAPE_F : S4_CMD_ESCAPE_B;
    u8 life = sm4sh_cmd_life(w, e);
    sm4sh_cmdwords_s4(p, set, life);   // (the stick-made words keep their own lives and survive a clear flag)
    for (int i = 0; i < S4_NCMD; i++) {
        if (!(set >> i & 1)) continue;
        p->cmd |= 1u << i;
        p->life[i] = life;
    }
    // Every command lives its precede ticks from the press and no longer, held or not (claim sm4sh.input.no-held-buffer): the jump
    // button or the stick held up through a landing lag does not jump at its end, as A and B held do not attack (upb_land_hold_mario,
    // upb_land_{mario,mewtwo}: up B, then up + B pressed before the landing and held). Ultimate's held buffer (ult.input.held-buffer) is
    // its own: it was Smash 4's stick jump held alive here that jumped at the end of the landing and let a mashed B start the up special
    // again in the air (the playtest's "up B twice").
    // A fighter's own stop holds the lives (claim sm4sh.input.stop-holds-buffer): a press in a stop or just before it lives its ticks
    // from the stop's end (Zelda's jab: A at 441 in its third hit's stop restarts it at its cancel frame 23, 453; A at 426, in the first's,
    // is gone by then: jab_zelda_tap_441, jab_zelda_tap_426)
    if (sm4sh_stop_held(x)) return;
    for (int i = 0; i < S4_NCMD; i++) {
        if (!(p->cmd >> i & 1) || !p->life[i]) continue;
        if (--p->life[i] == 0) p->cmd &= ~(1u << i);
    }
}

// A + B smash (claims sm4sh.input.ab-smash, sm4sh.input.ab-smash-rule: the game makes A and B pressed together a smash, with no option for it; the player's option
// turns it off, research/ui/controls_plan.md §4.4). The rule is Ultimate's (ult.input.smash-chord), as Smash 4's was recorded only with both
// on one tick: the special button pressed while the attack button is down and was pressed this tick, or the tick before with its command
// not used yet, is the chord. The special bit is taken out of the button word and the trigger (the game's word for it, 0xB21, has none), and
// stays out while the special button is held.
static void pad_ab_chord(World *w, Entity *e, Sm4shPad *p)
{
    const bool a_last = (p->ab_latch & 2) != 0;
    p->ab_latch = (u8)((p->ab_latch & 1) | ((p->trigger & 0x1) ? 2 : 0));
    p->ab_chord = 0;
    if (!sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_AB_SMASH, true)) {
        p->ab_latch &= 2;
        return;
    }
    const u32 a_cmds = S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_HI4 | S4_CMD_ATTACK_LW4;
    if ((p->trigger & 0x2) && (p->button & 0x1) && !(p->button & 0x10) && ((p->trigger & 0x1) || (a_last && (p->cmd & a_cmds)))) {
        p->ab_chord = 1;
        p->ab_latch |= 1;
    }
    if (p->ab_latch & 1) {
        if (p->button & 0x2) p->button &= ~0x2u, p->trigger &= ~0x2u;
        else p->ab_latch &= (u8)~1u;
    }
}

void sm4sh_pad_clear_commands(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shPad *p = &x->pad;
    x->mw.cmd_clear = 1;
    p->cmd = 0;
    memset(p->life, 0, sizeof p->life);
    sm4sh_cmdwords_clear(p);
}

// The player's C-stick mode (SmInputOpts.cstick): the game's own (0) is smash. Smash 4's controls screen offers Smash Attack,
// Attack (the tilts), Special Move, Jump, Shield, Grab and Not Set for it (claim sm4sh.ui.controls-options): tilt and attack
// are the same here, off is Not Set. The C-buttons are SSB64's and read as smash here.
static u8 cstick_mode(const SmInputOpts *o)
{
    u8 m = o->cstick;
    return m == SM_CSTICK_DEFAULT || m == SM_CSTICK_CBUTTONS || m >= SM_CSTICK_COUNT ? (u8)SM_CSTICK_SMASH : m;
}

// The C-stick as a button (a mode other than smash): held while the stick is out, through the pad's own mapping
// (sm4sh_pad_buttons). A tilt or special press also points the stick the C-stick's way on its first tick, along its larger axis:
// a special at full tilt, a tilt at SM4SH_CSTICK_TILT_REACH; either without a fresh flick (the previous reading is made the
// same), so it makes no smash, dash or stick jump. What the game's mapping writes in these modes is not recorded (only its
// default, smash: sm4sh.input.cstick-pad-word); the behaviour is that of the button with the stick pointed.
static void cstick_button(Sm4shPad *p, u8 mode, f32 cx, f32 cy, bool first)
{
    InputRaw c = { 0 };
    c.buttons = sm_cstick_button(mode);
    p->button |= sm4sh_pad_buttons(&c, 0);
    if (!first || !(c.buttons & (SM_BTN_A | SM_BTN_B))) return;
    f32 reach = (c.buttons & SM_BTN_B) ? 1.0F : SM4SH_CSTICK_TILT_REACH;
    bool side = sm_absf(cx) >= sm_absf(cy);
    p->stick[0] = side ? (cx > 0.0F ? reach : -reach) : 0.0F;
    p->stick[1] = side ? 0.0F : (cy > 0.0F ? reach : -reach);
    p->prev[0] = p->stick[0];
    p->prev[1] = p->stick[1];
}

static void controller_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shPad *p = &x->pad;
    p->prev[0] = p->stick[0];
    p->prev[1] = p->stick[1];
    p->button_prev = p->button;
    bool en = x->input_enabled != 0;
    p->stick[0] = en ? sm4sh_pad_stick_value(e->input.raw.stick_x) : 0.0F;
    p->stick[1] = en ? sm4sh_pad_stick_value(e->input.raw.stick_y) : 0.0F;
    // The tap-jump setting rides the input source as its 0x8000 bit (sm4sh_pad_buttons); the player's tap jump off
    // (SmInputOpts, research/ui/controls_plan.md §4.4; claim sm4sh.input.tap-jump-option) clears it, so every check the game
    // gates on it (the stick jump command, the MSC's sys 0xE 0x271C, DK's cargo jump) sees the setting off.
    u32 tap = sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_TAP_JUMP, true) ? x->flick_jump_bit : 0u;
    p->button = en ? sm4sh_pad_buttons(&e->input.raw, tap) : tap;
    // The C-stick as the smash stick (the GC pad's default; claim sm4sh.input.gc-pad): the tick it
    // leaves its neutral zone, the stick reads full tilt along its larger axis with the attack button,
    // a fresh flick, so the ground group sees a smash command (forward, up or down) and the air one an
    // aerial that way; it makes no stick jump. While it stays out the attack button stays down, so the
    // smash charges until the stick goes back (the game's default, recorded through the GamePad: claim
    // sm4sh.input.cstick-smash-hold). The game's own mapping writes more into the input source (the
    // C-stick's direction at 0.89 into the main stick for as long as it is out, and the bits 0x20 /
    // 0x40 / 0x80: sm4sh.input.cstick-pad-word); only its effect is kept here (divergence
    // sm4sh.input.cstick-pad-word). The player's options (SmInputOpts, research/ui/controls_plan.md
    // §4.4): no hold presses the attack on the first tick only; another mode makes the C-stick a
    // button (cstick_button).
    f32 cx = en ? sm4sh_pad_stick_value(e->input.raw.cstick_x) : 0.0F;
    f32 cy = en ? sm4sh_pad_stick_value(e->input.raw.cstick_y) : 0.0F;
    bool c_out = sm_absf(cx) >= 0.7F || sm_absf(cy) >= 0.7F;
    p->c_smash = 0;
    const SmInputOpts *cio = sm_entity_input_opts(w, e);
    u8 cmode = cstick_mode(cio);
    if (cmode != SM_CSTICK_SMASH) {
        if (c_out && cmode != SM_CSTICK_OFF) cstick_button(p, cmode, cx, cy, !x->cstick_out);
    } else if (c_out && !x->cstick_out) {
        bool side = sm_absf(cx) >= sm_absf(cy);
        p->stick[0] = side ? (cx > 0.0F ? 1.0F : -1.0F) : 0.0F;
        p->stick[1] = side ? 0.0F : (cy > 0.0F ? 1.0F : -1.0F);
        p->button |= 0x1;
        p->prev[0] = p->prev[1] = 0.0F;   // a fresh flick, whatever the main stick held
        p->c_smash = 1;
    } else if (c_out && sm_inopts_flag(cio, SM_INF_CSTICK_HOLD, SM4SH_CSTICK_HOLD_DEFAULT)) {
        p->button |= 0x1;
    }
    x->cstick_out = c_out;
    p->trig_prev = (u8)p->trigger;   // (the buttons pressed on the tick before: Mach Tornado's mash, sm4sh_msc_sys_s4p.c)
    p->trigger = p->button & ~p->button_prev;
    p->release = p->button_prev & ~p->button;
    pad_ab_chord(w, e, p);
    pad_flicks(p);
    sm4sh_cmdwords_age(p);
    pad_commands(w, e);
    sm4sh_cmdwords_update(w, e);
    for (u32 k = 0; k < 4; k++) x->trace_cmd[k] = sm4sh_cmd_cat(x, k);
    // ControlModule's trigger buffer the MSC reads (syse selector 9; claim sm4sh.input.triggers): the attack
    // and special presses, the special's release, the jump and guard presses, each visible for the command
    // life (common 0) from its tick, until the status's first main clears them (syse 0xB) or a special
    // consumes them (syse 0xD)
    {
        u8 *tg = x->mw.trig, life = sm4sh_cmd_life(w, e);
        for (int i = 0; i < S4_MSC_TRIG; i++)
            if (tg[i]) tg[i]--;
        if (p->trigger & 0x1) tg[0] = life;
        if (p->trigger & 0x2) tg[1] = life;
        if (p->release & 0x2) tg[2] = life;
        if (p->trigger & 0x4) tg[3] = life;
        if (p->trigger & 0x8) tg[4] = life;
        if (p->release & 0x1) tg[5] = life;
        if (p->release & 0x4) tg[6] = life;
        if (p->release & 0x8) tg[7] = life;
    }
    e->input.stick_prev_x = e->input.stick_x;
    e->input.stick_prev_y = e->input.stick_y;
    e->input.stick_x = e->input.raw.stick_x;
    e->input.stick_y = e->input.raw.stick_y;
    e->input.hold = p->button;
    e->input.tap = p->trigger;
    e->input.release = p->release;
}

// --- game scripts (ACMD) --------------------------------------------------------------------------------------
// The motion's translated game script (sm4sh_script.h) runs on thread 0 on the motion's clock:
// FRAME n is SOP_WAIT_ABS n-1 (claim sm4sh.acmd.frame-one-based). The movement motions' scripts
// only set status flags and transition terms (Dash: STRANS_ON term 10 at FRAME 11; RunBrake:
// ON_FLAG / OFF_FLAG at FRAME 11). SOP_GAME args: [0] the opcode, [1] the branch target, then
// the command's parameters.

// Model_Changer(changer, state) (a negative state, Cloud's (0, -1), is the changer's rest) and Article_Visibility(article, 0 hidden / 1 shown): what
// the picture shows, kept in Sm4shExt.mchg / art_hide (models.c; claims sm4sh.model.changer, sm4sh.model.article-visibility). True if it was one.
static bool vis_command(Sm4shExt *x, u32 op, u32 opcode, const u32 *args, u32 nargs)
{
    const u32 p0 = nargs > 2 ? args[2] : 0;
    if (op == SM4SH_SOP_COSMETIC && opcode == 0x96114CFCu) {
        const s32 p1 = nargs > 3 ? (s32)args[3] : 0;
        if (p0 < S4_MCHG) x->mchg[p0] = (u8)(p1 < 0 ? 0 : p1 < 254 ? p1 + 1 : 255);
        return true;
    }
    // VIS_SET_DEFAULT(changer, state) / VIS_RESET_DEFAULT(changer): the changer's default state for the motion, which Mr. Game & Watch's forward air
    // sets to the block (3, 2) through its frame 32 (claim sm4sh.gamewatch.fair-block); held as a Model_Changer, and reset to the rest
    if (op == SM4SH_SOP_COSMETIC && opcode == 0x15F0023Eu) {
        const s32 p1 = nargs > 3 ? (s32)args[3] : 0;
        if (p0 < S4_MCHG) x->mchg[p0] = (u8)(p1 < 0 ? 0 : p1 < 254 ? p1 + 1 : 255);
        // also kept as set 1's default look for good (until the next one): Meta Knight's cape / wings / wrapped cape (models.c folds it into his
        // changer 0; claim sm4sh.model.vis-set-default). He has no changer 1, so the write above leaves him alone
        if (p0 == 1) x->vis_set1 = (u8)(p1 < 0 ? 0 : p1);
        return true;
    }
    if (op == SM4SH_SOP_COSMETIC && opcode == 0x83A45688u) {
        if (p0 < S4_MCHG) x->mchg[p0] = 0;
        return true;
    }
    if (op == SM4SH_SOP_ARTICLE && opcode == 0x0202C138u) {
        const u32 p1 = nargs > 3 ? args[3] : 1;
        if (p0 < 32) x->art_hide = p1 ? x->art_hide & ~(1u << p0) : x->art_hide | (1u << p0);
        return true;
    }
    return false;
}

static u32 script_flow(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    u32 opcode = nargs > 0 ? args[0] : 0;
    u32 p0 = nargs > 2 ? args[2] : 0;
    if (sm4sh_is_weapon(e)) {   // a weapon's game script: its hitboxes (sm4sh_weapon.c), its conditions and variables
        if (th == &e->scripts[SM4SH_SOUND_THREAD]) return sm4sh_sound_script_op(w, e, op, args, nargs);   // (its sound script only emits)
        if (op == SM4SH_SOP_TEST) sm4sh_acmd_test(w, e, th, args, nargs);
        else if (op == SM4SH_SOP_IF) return sm4sh_acmd_if(th, args, nargs);
        else if (op == SM4SH_SOP_VARIABLE) sm4sh_acmd_variable(w, e, args, nargs);
        else sm4sh_weapon_script(w, e, op, opcode, args, nargs);
        return SM_SOP_NEXT;
    }
    if (e->kind != SM_KIND_FIGHTER) return SM_SOP_NEXT;
    if (th->fast_forward) {   // (a motion started past its first frame by the MSC's inherit: what lies before it is skipped, its conditions kept in step)
        if (vis_command(sm4sh_ext(e), op, opcode, args, nargs)) return SM_SOP_NEXT;   // (what the picture shows at the frame inherited)
        if (op == SM4SH_SOP_TEST) sm4sh_acmd_test(w, e, th, args, nargs);
        else if (op == SM4SH_SOP_IF) return sm4sh_acmd_if(th, args, nargs);
        // (a Mii's frame speed set before the frame inherited holds: the air Flashing Mach Punch landing into SpecialN2Loop at its frame 2
        // plays it at the ground's 2.22 a tick at once, mii_b_an2 440 .. 455; claim sm4sh.mii.mach-punch. Only the Miis: no other recording checks it)
        else if (op == SM4SH_SOP_MOTION && (opcode == 0x7172A764u || opcode == 0xA546845Cu) && sm4sh_msc_mii_fighter(w, e)) {
            f32 v;
            memcpy(&v, &p0, sizeof v);
            sm4sh_ext(e)->frame_speed_next = opcode == 0x7172A764u ? (v > 0.0F ? 1.0F / v : 1.0F) : v;
        }
        return SM_SOP_NEXT;
    }
    // a partial motion's sound script (sm4sh_item.c part_set): emits only, as the motion's own
    if (th == &e->scripts[SM4SH_PART_SND_THREAD]) return sm4sh_sound_thread_op(w, e, th, op, args, nargs, false);
    // the article thread (Olimar's Pikmin standing in, sm4sh.pikmin.stub): only the article's hitboxes and its grab and
    // throw commands act on the fighter; its own flags, turns and motion commands are the article's
    if (th == &e->scripts[SM4SH_ART_THREAD]) {
        // (a prop article's sound script: emits only; its tests read the article's own work, which the sim doesn't keep: false. Bowser Jr.'s
        // kart's IS_FLAG(0x20000004) in SpecialAirS read false in fx_sp_koopajr_s_dash 519; claim sm4sh.koopajr.kart-sound)
        const Sm4shMotionDef *am = sm4sh_motion_def(w, e, sm4sh_ext(e)->motion);
        if (am && am->art_sound && !am->art) return sm4sh_sound_thread_op(w, e, th, op, args, nargs, true);
        if (op == SM4SH_SOP_HITBOX || op == SM4SH_SOP_HITBOX_MOD || op == SM4SH_SOP_GRAB) {
            sm4sh_ext(e)->in_art_thread = 1;
            if (!sm4sh_hit_script(w, e, opcode, args, nargs)) sm4sh_throw_script(w, e, opcode, args, nargs);
            sm4sh_ext(e)->in_art_thread = 0;
        }
        if (op == SM4SH_SOP_TEST) sm4sh_acmd_test(w, e, th, args, nargs);   // its conditions read the fighter's work variables
        else if (op == SM4SH_SOP_IF) return sm4sh_acmd_if(th, args, nargs);
        return SM_SOP_NEXT;
    }
    // the sound thread only emits; a game script's sound call emits too (sm4sh_sound.h)
    if (th == &e->scripts[SM4SH_SOUND_THREAD]) return sm4sh_sound_script_op(w, e, op, args, nargs);
    if (sm4sh_sound_game_op(w, e, op, args, nargs)) return SM_SOP_NEXT;
    Sm4shExt *x = sm4sh_ext(e);
    // FRAME_CLR: the script's frame count starts again, its FRAME n after it a frame later than the motion's own (Wario's Chomp: SpecialNBite
    // wraps at 457, WAIT_LOOP lets its script on, and the next chew's FRAME 21 lands at 478, the motion at 21.0001; fitted on wario sp_n
    // 478 and 523), and the boxes' hits are forgotten (the next pass's chew takes Fox again; claim sm4sh.acmd.frame-clr)
    if (op == SM4SH_SOP_COND_MARKER && opcode == 0xA5303662u && th == &e->scripts[0]) {
        th->clock_off = x->frame + 1.0F;
        sm4sh_hit_clear_attacks(e);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ARTICLE && (opcode == 0x23A9AC4Bu || opcode == 0x1D09E516u)) {   // GENERATE_ARTICLE(id); GENERATE_ARTICLE_ENABLE(id) (Mega Man's) makes it the same way
        // Mario's Fireball and Dr. Mario's Megavitamin appear on the tick after their script reaches the command (FRAME 14 of the motion slowed by Set_Frame_Duration
        // 1.15: the motion is at 13.04 on the tick the script runs, 13.9 on the tick the ball is first seen; sp_mario_n_hit 392; claim sm4sh.mario.fireball-spawn)
        // (once in a status: the landing's motion switch restarts the script from its frame and would make the ball again; bit 0x80 marks it made)
        if (sm4sh_msc_s4n_fighter(w, e)) {
            if (!(x->mw.gen_wait & 0x80)) x->mw.gen_wait = (u8)(p0 + 1);
        }
        // (GENERATE_ARTICLE_ENABLE makes none while one is out: Villager's air Timber lands into the ground failure's motion at its frame 40 and its
        // script's FRAME 1 runs again, the game keeps its one seed, sp_murabito_lw_air 425; claim sm4sh.murabito.timber)
        else if (opcode == 0x1D09E516u && sm4sh_msc_s4v_fighter(w, e) && sm4sh_art_alive(w, e, (s32)p0)) {}
        else sm4sh_weapon_generate(w, e, (s32)p0);
        return SM_SOP_NEXT;
    }
    // unk_0A7BF1D4(article, n): Villager's air attacks make his slingshot (article 4) with it, his forward smash his bowling ball (article 2)
    // (nrm_murabito_air 536, nrm_murabito_smash 412: the article on the motion's first tick; sm4sh_art_dhj.c)
    if (opcode == 0x0A7BF1D4u && sm4sh_artd_fighter_generate(w, e, (s32)p0)) return SM_SOP_NEXT;
    if (op == SM4SH_SOP_ARTICLE && opcode == 0xA2BAB52Au) {   // SHOOT_EXIST_ARTICLE(id): Mega Man's Metal Blade thrown (sp_rockman_n_fwd 395)
        if (sm4sh_weapon_release_held(w, e, (s32)p0)) {}   // (a held charge shot)
        else if (sm4sh_arts_held(w, e, (s32)p0)) sm4sh_art_shoot_later(w, e, (s32)p0);   // (Samus's Charge Shot, a ported article: SpecialNFire)
        // (a Mii's held ported article: the Brawler's Shot Put, SpecialN1's frame 27, let go in its own update from where he stands, unmoved on that
        // tick, mii_b_n 427: its place, 428 its first step)
        else if (sm4sh_msc_mii_fighter(w, e) && sm4sh_art_alive(w, e, (s32)p0)) sm4sh_art_shoot_later(w, e, (s32)p0);
        // (Wii Fit Trainer's hoop: SpecialHiEnd's frame 2 lets it go, its status 1 on that tick, sp_wiifit_hi_hoop 452)
        else if (sm4sh_art_is(w, e, (s32)p0, S4ART_HOOP)) sm4sh_art_shoot_later(w, e, (s32)p0);
        else sm4sh_blade_shoot(w, e, (s32)p0);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ARTICLE && opcode == 0xA4F1B325u) {   // SHOOT_ARTICLE(id): a held ported article is let go (Villager's flowerpot, his dash
        if (!sm4sh_weapon_release_held(w, e, (s32)p0))           // attack's frame 13: its status 1 on that tick, nrm_murabito_dash 392; claim sm4sh.pot.shoot)
            sm4sh_art_shoot_later(w, e, (s32)p0);                // (a held charge shot: Pit's arrow in his Fire motions)
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ARTICLE && opcode == 0x326E0EB5u) {   // Set_ExAnchored_Article_Action(id, action): a held charge shot's flight (Aura Sphere's
        sm4sh_weapon_release_held(w, e, (s32)p0);                // and Shadow Ball's action 2 in SpecialNShoot; claim sm4sh.weapon.held-charge)
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ITEM && opcode == 0x50730439u) {   // THROW_ITEM_OFFSET(x, y, ...): the held item thrown from that place (Link's bomb: sm4sh_art_link.c)
        u32 p1 = nargs > 3 ? args[3] : 0;
        f32 dx, dy;
        memcpy(&dx, &p0, sizeof dx);
        memcpy(&dy, &p1, sizeof dy);
        if (sm4sh_item_throw(w, e, dx, dy)) return SM_SOP_NEXT;   // (a match item: sm4sh_item.c)
        if (!sm4sh_artp_turnip_throw(w, e, dx, dy)) sm4sh_artl_bomb_throw(w, e, dx, dy);   // (Peach's turnip: sm4sh_art_peach.c)
        return SM_SOP_NEXT;
    }
    // the item module's commands in the fighter's motions (sm4sh_item.c, claims sm4sh.item.pickup, sm4sh.item.eat): Pickup_Item(0) of ItemLightGet
    // (frame 1) and Pickup_Item2(0, 2) of ItemLightEat (frame 2) take the item in the pickup box into the hand; Consume_Item(2) (frame 5) eats it
    if (op == SM4SH_SOP_ITEM && (opcode == 0x2D942090u || opcode == 0xE1E1ED52u)) {
        sm4sh_item_pickup(w, e);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ITEM && opcode == 0x950AEFC5u) {   // Generate_Item(kind): Peach's rare pulls (her SpecialLw: 62, 68, 47; sm4sh_item.c)
        u32 p1 = nargs > 3 ? args[3] : 0;
        sm4sh_item_generate(w, e, (s32)(p0 == 47 || p0 == 62 || p0 == 68 ? p0 : p1));
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ITEM && opcode == 0x87C50592u) {
        sm4sh_item_consume(w, e);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ARTICLE && opcode == 0x965E035Au) {   // Fire_Weapon(): the held gun fires (ItemShoot's partial motion, frame 9: sm4sh_item.c)
        sm4sh_item_fire(w, e);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ITEM && opcode == 0x838B5229u) {   // ITEM_ACTION(n): the held item's motion again (a swing's frame 2)
        sm4sh_item_action(w, e, (s32)p0);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ITEM && opcode == 0x6E053790u) {   // Throw_Item2(...): the held item thrown from where it is (Peach's air down throws)
        if (!sm4sh_artp_turnip_throw_held(w, e)) sm4sh_artl_bomb_throw_held(w, e);   // (and Link's bomb's up and air back throws: sm4sh_art_link.c)
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ARTICLE && opcode == 0x501A7157u) {   // Article_Event(id): Link's caught boomerang goes (sm4sh_art_link.c)
        sm4sh_artl_event(w, e, (s32)p0);
        // (an anchored limb's event ends it: Corrin's water dragon, article 3, gone from the event's frame in her entrance (frame 51, entry_kamui
        // 63 / 94), her up and down throws (frames 42 / 44: throw_kamui_u 460, throw_kamui_d 470) and Counter Surge's hit (frame 39: sp_kamui_lw_hit
        // 467). Before, the throws' dragon stayed to the status's end and its motion ran on into its start again: the 2026-12-30 playtest's
        // "the dragon flickers back after it disappears"; claims sm4sh.kamui.entry-dragon, sm4sh.kamui.dragon-event)
        sm4sh_limb_remove(w, e, (s32)p0);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ARTICLE && opcode == 0xC436BF6Eu) {   // Remove_Article(id): a prop's existence ends (sm4sh_match.c kPropArticles)
        if (p0 < 32) x->mw.articles &= ~(1u << p0);
        sm4sh_limb_remove(w, e, (s32)p0);
        // (Villager's failed plant takes its seed away at FRAME 54: sp_murabito_lw_air's last seed record 436)
        if (sm4sh_msc_s4v_fighter(w, e)) sm4sh_art_take(w, e, (s32)p0);
        sm4sh_artl_remove(w, e, (s32)p0);   // (Toon Link's caught boomerang: his SpecialS2 removes it at frame 14, sm4sh_art_link.c)
        return SM_SOP_NEXT;
    }
    // an anchored limb's motion (its motion table index) and frame (Corrin's dragon parts: sm4sh_weapon.c, claim sm4sh.kamui.limb-articles)
    if (op == SM4SH_SOP_ARTICLE && opcode == 0x425848C8u) {   // Set_Anchored_Article_Action(article, motion)
        sm4sh_limb_motion(w, e, (s32)p0, (s32)(nargs > 3 ? args[3] : 0));
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ARTICLE && opcode == 0xF885CB9Cu) {   // SET_FRAME_ARTICLE(article, frame)
        u32 p1 = nargs > 3 ? args[3] : 0;
        f32 fr;
        memcpy(&fr, &p1, sizeof fr);
        sm4sh_limb_frame(w, e, (s32)p0, fr);
        return SM_SOP_NEXT;
    }
    // Bayonetta's gun commands and the hold frame's ON_FLAG (sm4sh_guns.c; the flag goes on to the variables as well)
    if ((op == SM4SH_SOP_OTHER || op == SM4SH_SOP_VARIABLE) && sm4sh_guns_cmd(w, e, th, opcode, args, nargs)) return SM_SOP_NEXT;
    if (op == SM4SH_SOP_VARIABLE) {   // ON_FLAG / OFF_FLAG / SET_INT ... on the MSC work variables (sm4sh_acmd_cond.c)
        sm4sh_acmd_variable(w, e, args, nargs);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_TEST) {   // IS_FLAG, the compares, IS_EXIST_ARTICLE: the condition the next True / False reads
        sm4sh_acmd_test(w, e, th, args, nargs);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_MOTION && (opcode == 0x7172A764u || opcode == 0xA546845Cu)) {
        // Set_Frame_Duration(d) plays the motion at 1/d, Set_Frame_Speed(m) at m (Fox's short back
        // jump: 0.5 until FRAME 11, then 0.8; the probe's frame steps 2, its rate field stays 1)
        f32 v;
        memcpy(&v, &p0, sizeof v);
        if (opcode == 0x7172A764u) x->frame_speed_next = v > 0.0F ? 1.0F / v : 1.0F;
        else x->frame_speed_next = v;
        return SM_SOP_NEXT;
    }
    // unk_67E8E687(): Cloud's Limit specials (only theirs) end the Limit's aura with it (sm4sh_meters.c; claim sm4sh.cloud.limit-aura-end)
    if (op == SM4SH_SOP_OTHER && opcode == 0x67E8E687u && th == &e->scripts[0]) {
        sm4sh_meters_limit_end(w, e);
        return SM_SOP_NEXT;
    }
    // Model_Changer(changer, state) / Item_Visibility(state): the prop meshes and the held item the picture shows (models.c; claim sm4sh.model.changer);
    // Article_Visibility(article, state): a prop article hidden or shown again (claim sm4sh.model.article-visibility)
    if (vis_command(x, op, opcode, args, nargs)) return SM_SOP_NEXT;
    // unk_F6218798(frames, -1 / 0, to): Bayonetta's suit (Sm4shExt.weave_*): her smash attacks' expressions take it away over 25 or 18 frames at
    // their start and bring it back over 30 (AttackS4, AttackHi4 at 63, AttackLw4 at 67); the game's draw log of gfx_s4fx_bayonetta_usmash (claim
    // sm4sh.bayonetta.weave-suit)
    if (op == SM4SH_SOP_OTHER && opcode == 0xF6218798u) {
        const s32 len = nargs > 2 ? (s32)args[2] : 0, to = nargs > 4 ? (s32)args[4] : 1;
        x->weave_from = sm4sh_weave_share(w, e);
        x->weave_t0 = (u32)w->tick + 1u;
        x->weave_len = (u8)(len < 1 ? 1 : len > 255 ? 255 : len);
        x->weave_to = (u8)(to ? 1 : 0);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_ITEM && opcode == 0x8FF62E3Du) {
        x->item_hide = (u8)(p0 == 0 ? x->item_hide | S4_HIDE_ITEM : x->item_hide & ~S4_HIDE_ITEM);
        return SM_SOP_NEXT;
    }
    // Visibility(state): the whole fighter shown or not (the entrances' expression scripts: Fox, Link, Greninja, Corrin, Bayonetta, Little Mac
    // hidden for its first frames; claim sm4sh.model.visibility-cmd). Back to shown at the next status change, with the item's
    if (op == SM4SH_SOP_COSMETIC && opcode == 0xCB59A07Eu) {
        x->item_hide = (u8)(p0 == 0 ? x->item_hide | S4_HIDE_BODY : x->item_hide & ~S4_HIDE_BODY);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_COSMETIC && (opcode == 0xAF988735u || opcode == 0x961521C4u)) {
        // SLOPE(status) / Slope_Full(status, frames): the legs' IK (claim sm4sh.anim.slope)
        u32 p1 = nargs > 3 ? args[3] : 0;
        sm4sh_slope_cmd(e, p0, opcode == 0x961521C4u ? (s32)p1 : 0);
        return SM_SOP_NEXT;
    }
    // SA_SET(2) on the ground (the first frames of Mario's and Dr. Mario's Super Jump Punch, frame 2): the fighter is in the air for that tick and the ground
    // correction puts it back the next (the probe's ground flag drops for one tick, jumps_used reads 1; sp_mario_hi_miss 392; claim sm4sh.mario.hi-sa-set)
    if (op == SM4SH_SOP_FIGHTER && opcode == 0x42D70BB3u && p0 == 2 && e->situation == SM_GROUND && sm4sh_msc_s4n_fighter(w, e)) {
        sm4sh_set_situation(w, e, SM_AIR);
        x->air_frames = -1;   // (the count of frames in the air does not take this tick: the ground correction counts it after this)
        return SM_SOP_NEXT;
    }
    // Set_Armor(state, threshold): the armour of the motion's frames (claims sm4sh.armor.*; sm4sh_damage.c armor_takes)
    if (op == SM4SH_SOP_DAMAGE && opcode == 0x2A25155Du) {
        f32 thr = 0.0F;
        if (nargs > 3) memcpy(&thr, &args[3], sizeof thr);
        x->armor = (u8)(p0 != 0);
        x->armor_thr = thr;
        return SM_SOP_NEXT;
    }
    // SHIELD_ON / Shield_Off2 of Mario's and Dr. Mario's Cape: the reflector (sm4sh_msc_sys_s4n.c; claim sm4sh.mario.cape-reflect)
    if (op == SM4SH_SOP_DAMAGE && (opcode == 0xD1B837C2u || opcode == 0xBB400CDAu) && sm4sh_msc_s4n_cape(w, e)) {
        sm4sh_msc_s4n_reflector(w, e, opcode == 0xD1B837C2u);
        return SM_SOP_NEXT;
    }
    // Pit's and Dark Pit's Guardian Orbitars (SpecialLwHold's SHIELD_ON on frames 0, 7, 14, 21 of each loop): the reflector, round him (sm4sh_msc_sys_s4n.c;
    // claim sm4sh.pit.orbitar-reflect)
    if (op == SM4SH_SOP_DAMAGE && opcode == 0xD1B837C2u && sm4sh_msc_s4n_orbitars(w, e, true)) return SM_SOP_NEXT;
    // REFLECTOR(id, bone, size, x, y, z, ..., damage mul, speed mul, threshold, ...) of a motion's own (the Home-Run Bat's smash swing, Fox's
    // BatSwing4 at frame 50): a reflecting sphere of `size` at (z forward, y up) from the fighter, until Shield_Off2 (frame 62) or the status's end
    // (item_bat_fox 1290 .. 1301 reflect active; claim sm4sh.item.bat-reflect)
    if (op == SM4SH_SOP_DAMAGE && opcode == 0x0412FE17u && nargs >= 16) {
        f32 v[14];
        for (u32 k = 0; k < 14; k++) memcpy(&v[k], &args[3 + k], sizeof v[k]);
        Reflector *r = &e->hit.reflect;
        memset(r, 0, sizeof *r);
        r->mode = SM_RFL_REFLECT;
        r->bone = -1;
        r->radius = v[1];
        r->offset = v3(v[4] * (f32)e->posture.facing, v[3], 0.0F);
        r->dmg_mul = v[8];
        r->speed_mul = v[9];
        r->max_damage = (s32)v[10];
        r->pos = v3_add(e->posture.pos, r->offset);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_DAMAGE && opcode == 0xBB400CDAu) {   // Shield_Off2 (the motion's reflector off)
        e->hit.reflect.mode = 0;
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_DAMAGE && (opcode == 0x44081C21u || opcode == 0xB39C1A7Cu)) {   // Search_Collision, SEARCH_CLR_ALL (sm4sh_slow.c)
        sm4sh_search_script(w, e, opcode, args, nargs);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_HURTBOX) {   // Body_Collision, Set_Bone_Intangibility, Undo_Bone_Collision (claim sm4sh.acmd.body-collision)
        sm4sh_body_script(w, e, opcode, args, nargs);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_FIGHTER && opcode == 0x63623560u) {   // Reverse_Direction
        // the facing turns (EscapeF's script on its frame 19: the probe's facing flips at motion frame 18 in
        // edges_roll_mario)
        e->posture.facing = -e->posture.facing;
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_TRANSITION && opcode == 0xB3EAA5C2u) {   // STRANS_ON(var 0x1E0000nn)
        if (p0 == 0x1E00000Au) x->terms |= S4_TERM_DASH_TO_RUN;
        // the MSC's transition term too (its sys 0x16 selector 0x15 reads it): Captain Falcon's SpecialAirSEnd lands by term 0x1B, which its
        // MSC makes unable on entry and the game script's frame 5 enables (sp_captain_s_air_hit 423; claim sm4sh.acmd.strans-on)
        {
            u32 k = p0 & 0xFFFFFFu;
            if ((p0 >> 24) == 0x1Eu && k < 256u) x->mw.terms[k >> 5] |= 1u << (k & 31u);
        }
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_HITBOX || op == SM4SH_SOP_HITBOX_MOD || op == SM4SH_SOP_GRAB) {
        if (sm4sh_hit_script(w, e, opcode, args, nargs) || sm4sh_throw_script(w, e, opcode, args, nargs)) return SM_SOP_NEXT;
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_KINETIC) {   // Add/Set_Momentum, Disallow / Enable_Certain_Movements (sm4sh_acmd_s428.c)
        sm4sh_acmd_kinetic(w, e, opcode, args, nargs);
        return SM_SOP_NEXT;
    }
    if (op == SM4SH_SOP_IF) return sm4sh_acmd_if(th, args, nargs);
    return SM_SOP_NEXT;   // hitboxes, effects and the rest belong to later aspects
}

// --- motion -------------------------------------------------------------------------------------------------

Vec3 sm4sh_trans_at(const World *w, const Entity *e, s32 motion, f32 frame)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, motion);
    Vec3 r = v3(0.0F, 0.0F, 0.0F);
    if (!m || !m->clip || c->trans < 0) return r;
    const Clip *cl = world_clip(w, m->clip);
    const AnimTrack *t;
    if ((t = anim_find_track(cl, (u16)c->trans, SM_CH_TRA_X))) r.x = anim_track_eval(t, frame);
    if ((t = anim_find_track(cl, (u16)c->trans, SM_CH_TRA_Y))) r.y = anim_track_eval(t, frame);
    if ((t = anim_find_track(cl, (u16)c->trans, SM_CH_TRA_Z))) r.z = anim_track_eval(t, frame);
    return r;
}

Vec3 sm4sh_entry_lift(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return v3(0.0F, 0.0F, 0.0F);
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->status != S4ST_ENTRY) return v3(0.0F, 0.0F, 0.0F);
    const Vec3 t = sm4sh_trans_at(w, e, x->motion, x->frame);
    const f32 f = e->posture.facing < 0 ? -1.0F : 1.0F;
    return v3(f * t.z, t.y, -f * t.x);   // (model z along the facing)
}

static f32 motion_end(const World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    if (m && m->end_fixed > 0.0F) return m->end_fixed;
    if (m && m->clip) return m->end;
    return x->end_override;
}

// MotionModule::change_motion — the motion from `frame` at `rate`, its game script started (and run
// up to that frame). A motion set before this tick's advance isn't advanced this tick (the probe
// shows frame 0 on its first record).
//
// The motion blend (claim sm4sh.motion.blend, fitted to the probe's hurtboxes over every motion
// change of the movement runs): the pose eases from the old motion, frozen at its frame at the
// change, over the new motion's vl blend frames B: weight n/B on the n-th tick counting the
// change's own (Bayonetta Run -> RunBrake, B = 7: 1/7, 2/7, ... 6/7, then the new pose). A change
// while a blend is under way doesn't blend (Bayonetta's TurnDash -> Dash).
// Olimar's throws: the Pikmin article's script (its Throw_Applier) runs a frame behind the body's motion, as the article
// takes the throw's motion a tick after the body (pikmin_throw_f / b / hi / lw: the hit lands at body frame 13 for the
// script's WAIT_ABS 12; claim sm4sh.pikmin.throw-lag)
static f32 art_lag(const Sm4shExt *x, f32 rate) { return x->motion >= S4M_THROW_F && x->motion <= S4M_THROW_LW ? rate : 0.0F; }

// `skip`: MotionModule::change_motion_inherit_frame from the MSC: the new motion's scripts start at the frame reached without running what lies
// before it (Samus's down special landing in its ball, 0x15E -> 0x15D at frame 33 of SpecialLw: its ON_FLAG 0x2100000D (frame 3, the hop) and
// 0x21000011 (frame 10, the bomb) are not set again, sp_samus_lw_ground 413 / 414 reads both 0; claim sm4sh.acmd.inherit-skip)
static void change_motion(World *w, Entity *e, s32 kind, f32 frame, f32 rate, bool blend, bool skip);

void sm4sh_change_motion_ex(World *w, Entity *e, s32 kind, f32 frame, f32 rate, bool blend)
{
    change_motion(w, e, kind, frame, rate, blend, false);
}

void sm4sh_change_motion_inherit(World *w, Entity *e, s32 kind, f32 frame, f32 rate)
{
    change_motion(w, e, kind, frame, rate, true, true);
}

static void change_motion(World *w, Entity *e, s32 kind, f32 frame, f32 rate, bool blend, bool skip)
{
    kind = sm4sh_meter_motion(w, e, kind);   // (Cloud's Limit forms of his specials' motions: sm4sh_meters.c)
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shMotionDef *nm = sm4sh_motion_def(w, e, kind);
    // The rapid jab's start into its loop keeps the start's transient sounds: Meta Knight's voice for it is a Transient_Sound_Effect on
    // Attack100Start (6 frames), a motion change that would end it 5 ticks in (claim sm4sh.attack.rapid-voice)
    const bool rapid_goes_on = x->motion == S4M_ATTACK100_START && kind == S4M_ATTACK100;
    // A motion with no animation of its own keeps the end of the one before it (the inhale's catch, Dedede's too: 18, the loop's, dedede sp_n 429;
    // Kirby's Stone forms, 749 ..: 13 after SpecialLw, 28 after
    // SpecialAirLw, sp_kirby_lw_ground 390, _air 424; claim sm4sh.vet.stone). Only the veterans of PB-S4-SPECIALS2: the other approximate
    // fighters' clipless motions are not checked on it; the frame still runs past it, as the game's does (sp_kirby_lw_ground 404: 14)
    if (kind != x->motion) x->end_kept = nm && !nm->clip && nm->end_fixed <= 0.0F && (sm4sh_msc_s4x_vet(w, e) || sm4sh_inhale_holding(w, e)) ? (x->end_kept > 0.0F ? x->end_kept : motion_end(w, e)) : 0.0F;
    // Mr. Game & Watch's motions never blend: the game's trace of sp_gamewatch_r2 has his hurtboxes on the new motion's pose from its first tick at
    // every change whose motion table entry asks a blend (Wait1 -> WalkSlow at 300 and 380, WalkSlow -> Wait1 at 340 and 420, the up special's
    // landing -> Wait1 at 620: 6 frames each), where ours eased over the 6 (4.9 to 7.4 off). His vl table asks the same blends as Mario's, so it is
    // his code's; the playtest's "his walk into his idle is interpolated when it isn't supposed to be". Claim sm4sh.gamewatch.no-blend
    if (blend && sm4sh_char(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "gamewatch")) {
        x->blend_n = x->blend_b = 0;
        blend = false;
    }
    if (blend) {
        // The blend starts from the motion being replaced, at its frame: a second change in the same
        // tick (Landing ends into Wait, whose main walks) blends from the first one's motion at its
        // start (the probe: Mario's LandingLight -> Wait1 -> WalkSlow blends from Wait1 frame 0). A blend
        // under way from an earlier tick is taken as the source whole (the captured pose, below).
        if (!x->motion_changed) x->chg_busy = x->blend_n < x->blend_b;
        x->chg_motion = x->motion;
        // a looping motion that wrapped this tick blends from its end frame (the probe: Fox's Wait2 -> Wait1)
        x->chg_frame = x->motion_looped && !x->motion_changed ? motion_end(w, e) : x->frame;
        x->chg_lr = x->motion_changed ? (s8)sm4sh_model_lr(w, e) : x->model_lr;
        if (!x->chg_busy && x->chg_motion >= 0 && nm && nm->blend > 0) {
            // (from a motion without an animation: from the pose it held, below)
            x->blend_motion = sm4sh_motion_animated(w, e, x->chg_motion) ? x->chg_motion : S4_BLEND_CAPTURED;
            x->blend_frame = x->chg_frame;
            x->blend_lr = x->chg_lr;
            x->blend_b = nm->blend;
            x->blend_n = 1;
        } else if (x->chg_busy && !x->motion_changed && nm && nm->blend > 0 && !sm4sh_turn_motion(x->motion)) {
            // a blend under way: the new one starts from the pose as shown, blend and all (the probe:
            // Bayonetta's Wait -> WalkSlow 3 ticks into Wait's blend, Mario's CatchWait restarting a tick
            // into its own); out of a turn motion it doesn't blend (Bayonetta's Turn -> Dash)
            sm4sh_pose_capture(w, e);
            x->blend_motion = S4_BLEND_CAPTURED;
            x->blend_lr = x->chg_lr;
            x->blend_b = nm->blend;
            x->blend_n = 1;
        } else {
            x->blend_n = x->blend_b = 0;
        }
    }
    // A motion without an animation keeps the pose shown when it starts (claim sm4sh.motion.no-anim-pose: the
    // smash charges' hold motions; the motions whose animation the game picks in code that the loader's names don't
    // find, sm4sh_motion.c): Entity.pose.bone holds it (sm4sh_pose_local).
    if (!sm4sh_motion_animated(w, e, kind) && x->motion >= 0 && !x->pose_frozen) sm4sh_pose_capture(w, e);
    // the body's turn (sys 0xC 6) goes with the motion it was set in: still shown in the tick of the change, gone from the next (the new motion's
    // blend from the unturned old pose: sp_falco_hi_air_back 396 at the rush's 45 degrees, 397 .. 400 the end's blend unturned; claim
    // sm4sh.fox.hi-lean). A turn the new status set this tick is the new motion's: Fire Bird's rush init turns the body before it changes the
    // motion (sp_falco_hi_air_down 372); the rush's main turning it in the tick it ends is not the landing's (385)
    if (x->body_rot_tick != w->tick + 1u || x->body_rot_status != x->status) x->body_rot_end = w->tick + 1u;
    x->motion = kind;
    x->frame = x->prev_frame = frame;
    x->rate = rate;
    x->motion_changed = 1;
    f32 keep_speed = x->frame_speed_next;   // (an inherit keeps the motion's frame speed: Samus's side special landing at 1.1, sp_samus_s_air 432)
    x->frame_speed = x->frame_speed_next = skip ? keep_speed : 1.0F;
    x->motion_ended = x->motion_looped = 0;
    x->stop_frame0 = frame;   // (a motion set inside a stop resumes from its own frame, not the old motion's: Sonic's Homing Attack hit, sm4sh.sonic.stop-change)
    // (less the creep the old motion took in the stop before the change: the end undoes every tick's creep of the stop, so Timber's chop set on
    // the stop's second tick resumes at 1 - 0.025: sp_murabito_lw_hit 566 .. 575, 0.9751; claim sm4sh.hit.stop-change-creep)
    if (x->creep && x->stop_attack > 0 && x->stop_attack_n > x->stop_attack)
        x->stop_frame0 -= (f32)(x->stop_attack_n - x->stop_attack) * rate / (4.0F * (f32)x->stop_attack_n);
    // a motion started from its beginning moves by TransN's absolute value on its first advance
    // (claim sm4sh.anim.root-reset: Mario's WalkFast, TransN.z -0.0926 at frame 0: 0.89643 = z(1), not
    // z(1) - z(0))
    x->trans = frame == 0.0F ? v3(0.0F, 0.0F, 0.0F) : sm4sh_trans_at(w, e, kind, frame);
    x->trans_delta = v3(0.0F, 0.0F, 0.0F);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, kind);
    // the old motion's transient sounds end, before the new one's scripts run; not at an inherit (change_motion_inherit_frame), which goes on with
    // the same move: Shield Breaker's charge tone (play_transient Special_N02 at 402) plays on through the air charge's landing into the ground one
    // (0x229 -> 0x219 at frame 25, land_lucina_n 426) to the release's N03 in the game's mix, where ours cut it on the landing; claim
    // sm4sh.audio.inherit-transient
    if (!rapid_goes_on && !skip) sm4sh_sound_motion(w, e);
    memset(&e->scripts[0], 0, sizeof e->scripts[0] * 2);
    memset(&e->scripts[SM4SH_ART_THREAD], 0, sizeof e->scripts[SM4SH_ART_THREAD]);
    x->art_frame = -1.0F;
    x->art_path_clock = -1;
    x->art_x0 = e->posture.pos.x - S4_PIKMIN_FOLLOW * (f32)e->posture.facing;
    // a motion the MSC's main changed runs its scripts a frame behind (claim sm4sh.msc.acmd-lag)
    f32 lag = x->mw.script_lag == 2 ? 0.5F * rate : x->mw.script_lag ? rate : 0.0F;   // (2: half a step, Zelda's reappearance)
    if (m && m->game) {
        // (Ryu's specials: a relative wait at the start of a motion's script counts from a frame before the motion's, wait(8) fires at the motion's
        // frame 7 and a wait(1) at its first frame: sp_ryu_s_tap 327 / 332; the absolute waits are the motion's; claim sm4sh.ryu.script-lead)
        // (the rapid jab's start the same: its WAIT_REL 3 box on Attack100Start's frame 2, jab_fox_rapid 404; claim sm4sh.attack.rapid-jab)
        // (the Miis' MSC statuses the same: Counter Throw's end, wait(8) ON_FLAG 0x21000010 read on its frame 7, mii_b_lw3 476; the Soaring Axe Kick's
        // landing, mii_b_hi 461; claim sm4sh.mii.script-lead)
        // (any MSC fighter's status whose script opens on a relative wait the same: Shulk's Back Slash, wait(1) then Set_Frame_Duration 0.7, takes
        // its slower speed on the motion's first step and boxes at 420 as the game's, sp_s / sp_s_air in the FX sweep; a script opening on any other
        // command keeps the motion's frames: Robin's Nosferatu capture, a grab then a loop of wait(6) boxes, sp_reflet_lw_hit 434; claim
        // sm4sh.msc.rel-open-lead)
        bool rel_open = false;
        const Script *gs = world_script(w, m->game);
        if (gs && gs->nwords) {
            u32 pc = 0;   // (an air script that opens on a goto to the ground's body: Shulk's SpecialAirS)
            if (SM_SCRIPT_OP(gs->words[0]) == SOP_GOTO && SM_SCRIPT_NARGS(gs->words[0]) >= 1 && gs->words[1] < gs->nwords) pc = gs->words[1];
            rel_open = SM_SCRIPT_OP(gs->words[pc]) == SOP_WAIT_REL;
        }
        bool msc = sm4sh_msc_status(w, e, x->status);
        f32 lead = (msc && (sm4sh_msc_s4r_fighter(w, e) || sm4sh_msc_mii_fighter(w, e) || rel_open)) || kind == S4M_ATTACK100_START ? rate : 0.0F;
        script_start(&e->scripts[0], m->game, rate, frame + lead, skip && frame > 0.0F);
        script_step(w, e, &e->scripts[0], rate, frame - lag);
        e->scripts[0].fast_forward = false;
    }
    // the article's script standing in (Olimar's Pikmin): on the motion's clock, or from its own start (art_step)
    if (m && m->art && !m->art_start) {
        x->art_origin = e->posture.pos;
        script_start(&e->scripts[SM4SH_ART_THREAD], sm4sh_pikmin_script(m, x), rate, frame, false);
        script_step(w, e, &e->scripts[SM4SH_ART_THREAD], rate, frame - lag - art_lag(x, rate));
    }
    // a prop article's sound script for the motion (Bowser Jr.'s kart) on the article thread
    if (m && m->art_sound && !m->art) {
        script_start(&e->scripts[SM4SH_ART_THREAD], m->art_sound, rate, frame, skip && frame > 0.0F);
        script_step(w, e, &e->scripts[SM4SH_ART_THREAD], rate, frame - lag - rate);   // (a frame behind: motion_update)
        e->scripts[SM4SH_ART_THREAD].fast_forward = false;
    }
    // the expression script (the legs' IK switches) on thread 1
    if (m && m->expr) {
        script_start(&e->scripts[1], m->expr, rate, frame, skip && frame > 0.0F);
        script_step(w, e, &e->scripts[1], rate, frame - lag);
        e->scripts[1].fast_forward = false;
    }
    // the sound script on its own thread (it only emits; sm4sh_sound.h)
    memset(&e->scripts[SM4SH_SOUND_THREAD], 0, sizeof e->scripts[SM4SH_SOUND_THREAD]);
    x->snd_pending = 0;   // (the old motion's step of this tick, left for after the main, is not run)
    if (m && m->sound) {
        script_start(&e->scripts[SM4SH_SOUND_THREAD], m->sound, rate, frame, skip && frame > 0.0F);
        // (a walk's sounds start from its first advance: Greninja's WalkSlow WAIT_ABS 0 step plays a tick after the walk begins, at frame 1.58
        // (gk_s_walkoff 377 -> 378), and not at all in his Shadow Sneak's one-tick walk (gk_s_wait_tap_snd 380); R10-S4-FIGHTLEFT)
        if (x->status != S4ST_WALK || skip) script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], rate, frame - lag);
        e->scripts[SM4SH_SOUND_THREAD].fast_forward = false;
    }
    x->frame_speed = x->frame_speed_next;   // a speed set at the motion's start plays from its first advance
}

// The smash itself (AttackS4 / Hi4 / Lw4 after the start or the charge): its init raises status flag 0x1C and the motion's game script
// runs again from the frame reached, so a block at that frame testing IS_FLAG(0x2100001C) now takes its True branch (claim
// sm4sh.acmd.smash-flag; Corrin's forward smash makes its spear there: sp_kamui_fsmash, the article on the smash's first tick at
// frame 8). Only a script that tests the flag runs again.
void sm4sh_smash_flag(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_sflag_set(x, 0x1C, true);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    if (!m || !m->game) return;
    const Script *s = world_script(w, m->game);
    bool tests = false;
    for (u32 i = 0; s && i < s->nwords && !tests; i++) tests = s->words[i] == 0x2100001Cu;
    if (!tests) return;
    f32 rate = x->rate > 0.0F ? x->rate : 1.0F;
    script_start(&e->scripts[0], m->game, rate, x->frame, false);
    script_step(w, e, &e->scripts[0], rate, x->frame);
}

// A motion whose game script opens on Set_Frame_Duration (its first command, at frame 0): Cloud's Limit Cross Slash strikes run such a
// script a frame behind (sm4sh_msc_sys.c msc_motion_ex; claim sm4sh.cloud.limit-strike-lag).
bool sm4sh_motion_opens_on_duration(const World *w, const Entity *e, s32 kind)
{
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, sm4sh_meter_motion(w, e, kind));   // (the motion the change will play: Cloud's Limit forms)
    const Script *s = m && m->game ? world_script(w, m->game) : NULL;
    return s && s->nwords >= 3 && SM_SCRIPT_OP(s->words[0]) == SOP_GAME && s->words[1] == SM4SH_SOP_MOTION && s->words[2] == 0x7172A764u;
}

// A smash's charge's motion (claim sm4sh.smash.hold-motion), -1 for another status.
s32 sm4sh_smash_hold_motion(s32 status)
{
    return status == S4ST_ATTACK_S4_HOLD ? S4M_ATTACK_S4_HOLD : status == S4ST_ATTACK_HI4_HOLD ? S4M_ATTACK_HI4_HOLD
         : status == S4ST_ATTACK_LW4_HOLD ? S4M_ATTACK_LW4_HOLD : -1;
}

void sm4sh_hold_sound(World *w, Entity *e, bool hold)
{
    Sm4shExt *x = sm4sh_ext(e);
    const s32 hm = sm4sh_smash_hold_motion(x->status);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, hold ? hm : x->motion);
    if (hold && hm < 0) return;
    ScriptThread *th = &e->scripts[SM4SH_SOUND_THREAD];
    sm4sh_sound_motion(w, e);   // (the game changes the motion: the old one's transient sounds end)
    memset(th, 0, sizeof *th);
    if (!m || !m->sound) return;
    if (hold) {
        script_start(th, m->sound, 1.0F, 0.0F, false);
        script_step(w, e, th, 1.0F, 0.0F);
    } else {
        // the smash's motion again from the frame the charge held: its sounds before that frame not played again
        const f32 rate = x->rate > 0.0F ? x->rate : 1.0F;
        script_start(th, m->sound, rate, x->frame, true);
        script_step(w, e, th, rate, x->frame);
        th->fast_forward = false;
    }
}

// A change_motion's own blend frames (MotionModule sys 0x12 1's fifth argument), for a motion whose vl has none: the blend from the motion
// just replaced, as change_motion's own. Bound for Fox's and Falco's up special only (sm4sh_msc_sys.c), claim sm4sh.fox.hi-lean.
void sm4sh_motion_blend_frames(World *w, Entity *e, u8 frames)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!frames || x->blend_n < x->blend_b || x->chg_busy || x->chg_motion < 0 || !sm4sh_motion_animated(w, e, x->chg_motion)) return;
    x->blend_motion = x->chg_motion;
    x->blend_frame = x->chg_frame;
    x->blend_lr = x->chg_lr;
    x->blend_b = frames;
    x->blend_n = 1;
}

void sm4sh_change_motion(World *w, Entity *e, s32 kind, f32 frame, f32 rate)
{
    sm4sh_change_motion_ex(w, e, kind, frame, rate, true);
}

// frame += rate; a looping motion wraps by its end frame, another holds there (ended); root motion
// is TransN's movement over the step (claim sm4sh.anim.end-frame: Run 21.3308 + 1.0665 -> 0.3973).
static void motion_update(World *w, Entity *e);
// MotionModule::change_motion_inherit_frame from the MSC's main: the new motion takes this tick's step at once
// (the game's frame shows old frame + 1 at the end of the tick; claim sm4sh.s47.inherit-advance)
void sm4sh_motion_advance_now(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->frame += x->rate * x->frame_speed;   // (the advance the main's tick skips for a changed motion is this one: it runs now, the next tick's stays skipped)
    (void)w;
}

static void motion_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    x->trans_delta = v3(0.0F, 0.0F, 0.0F);
    x->motion_looped = 0;
    sm4sh_guns_step(w, e);   // (Bayonetta's Bullet Arts: the jab's hold and its shots, sm4sh_guns.c)
    sm4sh_item_part_step(w, e);   // (a partial motion on its own clock: a gun's fire, sm4sh_item.c)
    if (x->motion < 0) return;
    if (x->motion_changed) {
        x->motion_changed = 0;
        return;
    }
    if (x->blend_n < x->blend_b) x->blend_n++;
    f32 end = motion_end(w, e);
    if (x->end_kept > 0.0F) end = 1e6F;   // (a veteran's clipless motion runs on: Kirby's Stone at frame 122, sp_kirby_lw_air 546)
    Vec3 t0 = x->trans;
    // the tick after an attacker's stop: the motion steps from where the stop began (the creep undone)
    if (x->resume) {
        x->resume = 0;
        x->frame = x->stop_frame0;
        t0 = sm4sh_trans_at(w, e, x->motion, x->frame);
        x->resumed = 1;
    }
    x->prev_frame = x->frame;
    const f32 slow = sm4sh_slow_now(e);   // (Witch Time: the motion and its scripts step by the fighter's own rate, sm4sh_slow.c)
    f32 f = x->frame + x->rate * x->frame_speed * slow;
    // (a veteran's looping kind with no file and a fixed end loops on it too: Luigi's drop fall, end 6, frames 0 .. 5, sp_luigi_hi_air 451)
    bool loops = m && (m->clip || (m->end_fixed > 0.0F && sm4sh_msc_s4x_vet(w, e))) && m->loops;
    bool wrapped = false;
    if (f >= end && end > 0.0F) {
        if (loops) {
            f -= end;
            wrapped = true;
        } else {
            f = end;
        }
    }
    x->frame = f;
    x->motion_ended = !loops && end > 0.0F && f >= end;
    x->motion_looped = wrapped;
    Vec3 t1 = sm4sh_trans_at(w, e, x->motion, f);
    if (wrapped) {
        // to the end, then from TransN 0 again, as a motion started from its beginning (claim
        // sm4sh.anim.root-reset: Mario's Run wrap moves 1.49043, TransN z(0) = -0.0049 included)
        Vec3 te = sm4sh_trans_at(w, e, x->motion, end);
        x->trans_delta = v3_add(v3_sub(te, t0), t1);
    } else {
        x->trans_delta = v3_sub(t1, t0);
    }
    x->trans = t1;
    if (wrapped)
        script_anim_wrapped(&e->scripts[0]), script_anim_wrapped(&e->scripts[1]),
            script_anim_wrapped(&e->scripts[SM4SH_SOUND_THREAD]);
    // a speed the script set on an earlier tick applies from this advance on; one it sets now, from the
    // next (Fox's short back jump: FRAME 11's 0.8 changes the step after frame 12, not after 10)
    f32 clock = x->rate * x->frame_speed * slow;
    x->frame_speed = x->frame_speed_next;
    f32 lag = x->mw.script_lag == 2 ? 0.5F * x->rate : x->mw.script_lag ? x->rate : 0.0F;   // (2: half a step behind, Zelda's reappearance, sm4sh_msc_sys.c)
    if (x->mw.gen_wait && !(x->mw.gen_wait & 0x80) && !sm4sh_msc_s4x_robin(w, e)) {   // (Robin's bits are his made articles)
        s32 art = (s32)x->mw.gen_wait - 1;
        x->mw.gen_wait = 0x80;
        sm4sh_weapon_generate(w, e, art);
    }
    x->mom_defer = 1;
    // (Mega Man's game script only: Robin's Nosferatu, sp_reflet_lw_*, keeps the plain test; claim sm4sh.acmd.wait-residue)
    e->scripts[0].residue_late = (u8)(clock != x->rate && !strcmp(sm4sh_char(w, e)->base.name, "rockman"));
    script_step(w, e, &e->scripts[0], clock, x->frame - lag);
    sm4sh_guns_after_script(e);
    x->mom_defer = 0;
    script_step(w, e, &e->scripts[1], clock, x->frame - lag);
    // (a smash's charge: the sound thread plays the hold motion's script on the charge's own frame, sm4sh_hold_sound)
    // (the sound script steps after the status main, as the game's scripts do: a main that changes the motion this tick restarts it on the
    // new motion and the old one's command of this frame is never run. Bowser Jr.'s Wait2 plays Wait_In at its frame 136, the tick his side
    // special begins in the game's log, which asks no Wait_In: sp_koopajr_s_dash 380; claim sm4sh.audio.script-after-main. The motion's
    // frame is read here; sm4sh_sound_step_pending runs it)
    const bool hold_snd = sm4sh_smash_hold_motion(x->status) >= 0;
    x->snd_clock = hold_snd ? 1.0F : clock;
    x->snd_frame = hold_snd ? (f32)sm4sh_smash_hold_frame(x) : x->frame - lag;
    if (x->snd_pending == 2) x->snd_pending = 1;
    else script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], x->snd_clock, x->snd_frame);
    if (m && m->art_sound && !m->art) {   // (the prop's sound script: on the motion's clock, a frame behind past its first, as a motion its MSC changed:
        // the kart's SpecialAirSSpin WAIT_ABS 7 plays at the kart's frame 8, its WAIT_REL 42 at 50, fx_sp_koopajr_s_dash 544 / 586; claim sm4sh.koopajr.kart-sound)
        if (wrapped) script_anim_wrapped(&e->scripts[SM4SH_ART_THREAD]);
        script_step(w, e, &e->scripts[SM4SH_ART_THREAD], clock, x->frame - lag - x->rate);
    } else if (m && m->art && !m->art_start) {
        if (wrapped) script_anim_wrapped(&e->scripts[SM4SH_ART_THREAD]);
        script_step(w, e, &e->scripts[SM4SH_ART_THREAD], clock, x->frame - lag - art_lag(x, x->rate));
    } else if (m && m->art) {
        // the article leaves at the motion frame art_start (Olimar's Catch: the Pikmin is thrown as the animation
        // slows) and then runs on its own clock, a tick a frame
        ScriptThread *th = &e->scripts[SM4SH_ART_THREAD];
        if (x->art_frame < 0.0F && x->frame >= (f32)m->art_start) {
            script_start(th, sm4sh_pikmin_script(m, x), 1.0F, 0.0F, false);
            x->art_frame = 0.0F;
            x->art_origin = e->posture.pos;
            script_step(w, e, th, 1.0F, 0.0F);
        } else if (x->art_frame >= 0.0F) {
            x->art_frame += 1.0F;
            script_step(w, e, th, 1.0F, x->art_frame);
        }
    }
    // an approximate special's speed command takes effect on the next advance (Marth's Dancing Blade: Set_Frame_Duration(2) at
    // frame 1 gives 1, 1.5, 2; Fox's short hop needs one more tick, claim sm4sh.motion.speed-delay). Yoshi's up special takes the one more
    // tick (its Set_Frame_Duration(1) at frame 17: 17.33, 18.67, 19.67, sp_yoshi_egg_far 393..395; claim sm4sh.yoshi.hi-frame-rate)
    if ((sm4sh_msc_approx(w, e) && !sm4sh_msc_yoshi_hi(w, e)) || (x->status >= S4ST_ATTACK && x->status <= S4ST_ATTACK_AIR && x->status != S4ST_CATCH)) x->frame_speed = x->frame_speed_next;   // (a smash's speed command applies from the next advance: sm4sh.smash.speed-command)
}

void sm4sh_motion_advance(World *w, Entity *e) { motion_update(w, e); }

// The sound script's step the tick's motion update left (motion_update): run after the status main, unless a motion change since has
// restarted the thread (sm4sh_change_motion_ex clears it).
static void sound_step_pending(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->snd_pending == 1) script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], x->snd_clock, x->snd_frame);
    x->snd_pending = 0;
}

// --- phases --------------------------------------------------------------------------------------------------

static void act(World *w, Entity *e)
{
    if (sm4sh_is_weapon(e)) {
        sm4sh_weapon_act(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (e->fighter.role == SM_BODY_COMPANION && sm4sh_is_tico(w, e)) {
        sm4sh_tico_act(w, e);
        return;
    }
    sm4sh_tico_owner(w, e);   // (a player with Luma: its part of her frame)
    sm4sh_pikmin_tick(w, e);   // (Olimar's party: made when the entrance is over, the specials' parts of it)
    Sm4shExt *x = sm4sh_ext(e);
    bool first = true;
    for (s32 i = 0; i < entity_index(w, e); i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_SM4SH) first = false;
    if (first) {
        sm4sh_duck_ensure(w);   // (Duck Hunt's duck, made once every fighter exists)
        sm4sh_jostle_update(w);
    }
    e->posture.pos_prev = e->posture.pos;
    controller_update(w, e);
    sm4sh_slow_begin(w, e);   // (the tick's own rate: Witch Time's slow, sm4sh_slow.c)
    // hitlag: a stopped fighter's status, motion and energies hold (sm4sh_damage.c); an MSC status's exec
    // still runs (the game's system line runs through a stop: claim sm4sh.msc.stop)
    if (x->age_reset && --x->age_reset == 0) x->status_age = 0;
    else x->status_age++;   // (the game's counter runs through a stop; status_frame, which the scripts read, holds)
    sm4sh_guns_tick(w, e);   // (Bayonetta's air kick refused in the jump's first ticks: sm4sh_guns.c)
    if (x->stop_victim > 1 && sm4sh_smash_hold_motion(x->status) >= 0) x->sf[1] += 1.0F;   // (a smash's charge holds through a stop but its last tick: sm4sh_smash_hold_frame)
    sm4sh_hold_tick(w, e);
    sm4sh_tread_tick(e);   // (the wait before the next footstool, sm4sh_tread.c)
    sm4sh_wall_tick(w, e);   // (the wall jump's and the cling's waits, sm4sh_wall.c)
    sm4sh_reverse_tick(w, e);   // (a cape's turn: sm4sh_damage.c)
    // (the shield grows back through the fighter's own hitlag as an attacker: Fox's up smash out of shield hitting Mario, mech_oos_usmash
    // 408 .. 418, +0.08 every tick of the stop; it holds through a victim's stop and through an attacker's plain stop, which the game counts
    // on the same victim counter (the probe's hitlag_victim): Fire Fox's flames hitting Mario, mech_oos_upb 423 .. 426, mech_just_off_*;
    // claim sm4sh.guard.health)
    const bool stop = sm4sh_hitstop_tick(w, e);
    if (stop && !sm4sh_stop_plain(w, e)) sm4sh_shield_recover(w, e);
    if (stop) {
        sm4sh_attack_stop_tick(w, e);
        sm4sh_hold_cut(w, e);
        sm4sh_orbitars_stop_tick(w, e);   // (Pit's emptied orbitars are gone through the stop: sm4sh_meters.c)
        // (the ledge's regrab lockout counts through the attacker's own stop, a victim's holds: Fox's up air into Peach, mech_ceil4_d464j500a1
        // 512 .. 520, and 91 attacker-stop ticks of the stored ledge recordings against 463 held victim ticks; claim sm4sh.cliff.no-catch-stop)
        if (x->stop_victim <= 0 && x->cliff_no_catch > 0) x->cliff_no_catch--;
        if (sm4sh_msc_status(w, e, x->status)) sm4sh_msc_exec(w, e);
        // (the attacker's energy 7 follows the contact through its stop, the victim's holds: claim sm4sh.jostle.stop)
        if (x->stop_victim <= 0 && e->situation == SM_GROUND && ((x->en_on >> S4_KE_JOSTLE) & 1)) sm4sh_jostle_speed(w, e);
        // (an attacker that stood in the jostle's depth separation (z -0.5) steps toward 0 by 0.4 on the first tick of its own stop, then
        // by 0.1 a tick, the contact having ended with the hit: claim sm4sh.jostle.hit-depth-step)
        if (x->stop_victim <= 0 && x->stop_attack > 0 && !x->j_contact && e->posture.pos.z != 0.0F) {
            f32 z = e->posture.pos.z, st = x->stop_attack == x->stop_attack_n - 1 ? 0.4F : 0.1F;
            e->posture.pos.z = z > st ? z - st : z < -st ? z + st : 0.0F;
        }
        // (an attacker still in a contact through its stop, the Fire Hydrant's push (sm4sh_jostle.c), separates in depth as out of a stop and is
        // pushed by it: Fox past the launched hydrant, 0.5 -> 0.1 -> -0.3 -> -0.5 and on by his energy 7 a tick, sp_pacman_lw_smash 483 .. 491)
        if (x->stop_victim <= 0 && x->stop_attack > 0 && x->j_contact && e->situation == SM_GROUND && ((x->en_on >> S4_KE_JOSTLE) & 1)) {
            f32 dz = x->j_zt - e->posture.pos.z;
            e->posture.pos.z += dz > 0.4F ? 0.4F : dz < -0.4F ? -0.4F : dz;
            x->j_stop_push = 1;
        }
        return;
    }
    sm4sh_cliff_tick(w, e);
    x->mw.cliff_fresh = 0;   // (a cliff check set in last tick's main counts from this one: sm4sh_msc_sys.c script_51)
    if (sm_slow_frame(&x->slow)) x->status_frame++;   // (a slowed fighter's status frame counts its whole frames)
    e->sm.frame = x->status_frame;
    sm4sh_damage_tick(w, e);
    // a flinchless push that lifts a fighter off the floor (Pac-Man's hydrant water: sm4sh_damage.c) has it in the air and falling from the next
    // tick, before that tick's move (sp_pacman_lw 485: Fall, 1.973 up)
    if (e->situation == SM_GROUND && x->next_status == S4ST_FALL && ((x->en_on >> S4_KE_DAMAGE) & 1) && x->en[S4_KE_DAMAGE].speed[1] > 0.0F) {
        x->next_status = -1;
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_status(w, e, S4ST_FALL);
        // (its gravity starts on the tick after: the energy reads 0 at 485 and -0.072 at 486; this tick's step is undone)
        x->en[S4_KE_GRAVITY].speed[1] = -x->en[S4_KE_GRAVITY].accel[1];
    }
    sm4sh_shield_recover(w, e);
    sm4sh_status_exec(w, e);
    // a box's rehit rate (Special_Hitbox's argument 31) lapses its records: Nosferatu's drain box, 8, drains the held fighter every 8 frames
    // (sp_reflet_lw_hit 434, 442 ..); the inhale's wind, Dedede's 3, pushes Fox again 3 ticks on, by whichever of its boxes reaches him then
    // (fx sweep dedede sp_n 425 / 428, sp_n_air 440 / 443: the weak far box, then the strong near one; claim sm4sh.hit.fighter-rehit)
    hitbox_tick_records(&e->hit);
    sound_step_pending(w, e);   // (one a tick without a main left: run late rather than lost)
    x->snd_pending = 2;
    motion_update(w, e);
    if (x->snd_pending == 2) x->snd_pending = 0;   // (no motion: nothing to step)
    sm4sh_slow_after_scripts(w, e);
    sm4sh_jostle_box(w, e);
}

static void move(World *w, Entity *e)
{
    if (sm4sh_is_weapon(e)) {
        sm4sh_weapon_move(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (e->fighter.role == SM_BODY_COMPANION && sm4sh_is_tico(w, e)) {
        sm4sh_tico_move(w, e);
        return;
    }
    Sm4shExt *x = sm4sh_ext(e);
    // the held ledge moves with its floor (another game's moving floor, by that game's rule: env_floor_carry); a
    // static ledge moves nothing, and nothing is added (research/crossgame.md §17)
    Vec2 lc;
    if (e->situation == SM_LEDGE && x->cliff_line >= 0 && env_floor_carry(w, x->cliff_line, x->cliff_pos, &lc) &&
        (lc.x != 0.0F || lc.y != 0.0F)) {
        x->cliff_pos.x += lc.x;
        x->cliff_pos.y += lc.y;
    }
    if (sm4sh_capture_hip_place(w, e)) return;   // (thrown out of an oriented capture link: sm4sh_inhale.c)
    sm4sh_egg_lay_xg(w, e);   // (Egg Lay holding another game's fighter: the swallow and the lay, its victim's side at home; sm4sh_inhale.c)
    if (x->stopped) {
        sm4sh_creep_move(w, e);
        if (x->j_stop_push) e->posture.pos.x += x->en[S4_KE_JOSTLE].speed[0], x->j_stop_push = 0;   // (the push through the stop: act)
        // a moving floor carries a fighter in a stop too (the floor moves, not the fighter; Melee's mpGetSpeed
        // carry runs through hitlag as well): research/crossgame.md §17, claim sm4sh.ground.stop-carry. Smash 4's
        // own stages here don't move, so only another game's moving floors do this.
        Vec2 fs;
        if (e->situation == SM_GROUND && e->coll.floor_line >= 0 &&
            env_floor_carry(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fs) && (fs.x != 0.0F || fs.y != 0.0F)) {
            e->posture.pos.x += fs.x;
            e->posture.pos.y += fs.y;
        }
        return;
    }
    if (x->sit_none) return;
    if ((x->captured || x->status == 0xE5) && sm4sh_inhale_victim_status(x->status)) {   // (the inhale: pulled to the mouth, then on ThrowN, then the star; sm4sh_inhale.c)
        sm4sh_inhale_follow(w, e);
        return;
    }
    if (x->captured && x->status != S4ST_CATCHED_REFLET) {   // (Nosferatu's catch pulls by the stop energy: sm4sh_damage.c catched_pull)
        sm4sh_capture_follow(w, e);
        return;
    }
    sm4sh_msc_mii_move(w, e);   // (the Gunner's Lunar Launch: sm4sh_msc_sys_mii.c)
    sm4sh_kinetics_update(w, e);
    sm4sh_start_turn_tick(w, e);   // (the B-reverse at a neutral special's frame 3: sm4sh_msc_sys.c)
    sm4sh_acmd_momentum_apply(w, e);   // (a game script's Set_Momentum of this tick: sm4sh.acmd.momentum)
    sm4sh_damage_after_move(w, e);
}

// The ground correction, then the status's main. A status change there is set up at once, and the
// new status's main runs in the same tick (up to a few changes deep).
static void collide(World *w, Entity *e)
{
    if (sm4sh_is_weapon(e)) {
        sm4sh_weapon_collide(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (e->fighter.role == SM_BODY_COMPANION && sm4sh_is_tico(w, e)) {
        sm4sh_tico_collide(w, e);
        return;
    }
    Sm4shExt *x = sm4sh_ext(e);
    if (x->stopped) {
        // (the ground check runs through a victim's stop: a floor taken away under it puts it in the air there, and a ground reaction to
        // MissFoot at once (Pac-Man flinched on his Fire Hydrant as Fox's forward smash launches it, sp_pacman_lw_smash 483: MissFoot with 9
        // of the stop left; claim sm4sh.damage.stop-miss-foot)
        if (x->stop_victim > 0 && e->situation == SM_GROUND && e->coll.floor_line >= 0 && world_stage(w) &&
            world_line_absent(w, world_stage(w), e->coll.floor_line)) {
            e->coll.floor_line = -1;
            sm4sh_set_situation(w, e, SM_AIR);
            if (x->status == S4ST_DAMAGE) sm4sh_change_status(w, e, S4ST_MISS_FOOT);
            sm4sh_air_frames(w, e);   // (its first frame in the air: 1 on that tick)
        }
        // (an MSC status's main runs through a stop too: its status frame creeps, claim sm4sh.msc.stop)
        if (sm4sh_msc_status(w, e, x->status)) sm4sh_status_main(w, e);
        // Sonic's spins change status inside the stop of their hit: the Homing Attack's flight to its hit status 0x15D on the stop's second tick
        // (sp_sonic_n fx sweep 397, hitlag 8 left; claim sm4sh.sonic.stop-change); the Brawler's Burning Dropkick to its rise 0x161 on the stop's
        // second tick (mii_b_s2 422, hitlag 9 left; claim sm4sh.mii.burning-dropkick)
        // (and Villager's axe: SpecialLw3 to SpecialLw3Hit on the tick after the hit, inside its stop, sp_murabito_lw_hit 766; claim sm4sh.murabito.tree-chop)
        if (x->next_status >= 0 && (sm4sh_msc_s4s_fighter(w, e) || sm4sh_msc_mii_fighter(w, e) || (sm4sh_msc_s4v_fighter(w, e) && (x->motion == 0x2B1 || x->motion == 0x2C1))) &&
            sm4sh_msc_status(w, e, x->status)) {
            s32 s = x->next_status;
            x->next_status = -1;
            sm4sh_change_status(w, e, s);
            sm4sh_status_main(w, e);
        }
        // an aerial's stop that creeps it onto the floor lands it inside the stop: the creep's sweep finds the floor, the aerial's main asks for
        // its landing, which begins at once and creeps through the rest of the stop where it stands, the crept place kept (sp_sonic_dair_low
        // 388 .. 389: the hit at y 0.07, LandingAttackAir with 7 of the stop's 8 left, x 56.25 -> 56.28; claim sm4sh.hit.creep-land)
        if (x->creep && x->stop_attack > 0 && x->stop_victim <= 0 && e->situation == SM_AIR && x->status == S4ST_ATTACK_AIR) {
            const s32 af = x->air_frames;
            sm4sh_env_update(w, e);
            if (e->situation != SM_GROUND) x->air_frames = af;   // (a stop's tick counts no air frame: only the floor check runs)
            else {
                x->creep_moved = x->creep_moved_y = 0.0F;
                sm4sh_status_main(w, e);
                if (x->next_status >= 0) {
                    s32 s = x->next_status;
                    x->next_status = -1;
                    sm4sh_change_status(w, e, s);
                }
            }
        }
        sm4sh_msc_s4x_tick(w, e);   // (Robin's books count through a stop too; no status change in it)
        if (x->status == 0xC5) sm4sh_air_frames(w, e);   // (a frozen fighter counts its frames in the air through the hit's stop: sp_lucas_n_freeze 645 .. 653, 1 .. 9)
        // (and Corrin on her stuck lance through the stop of its pinning hit: 8 .. 13 over sp_kamui_s_pin 392 .. 397; claim sm4sh.kamui.lance-pin)
        else if (x->status == 0x15D && !strcmp(sm4sh_char(w, e)->base.name, "kamui")) sm4sh_air_frames(w, e);
        sound_step_pending(w, e);
        return;
    }
    // (a thrown fighter follows its thrower until released: no ground under it)
    if (!x->sit_none && !(x->captured && (x->status == S4ST_THROWN || sm4sh_cargo_held_status(x->status) || sm4sh_inhale_victim_status(x->status)))) sm4sh_env_update(w, e);
    else if (x->captured && sm4sh_inhale_victim_status(x->status)) sm4sh_air_frames(w, e);   // (the inhaled one counts its frames in the air: kirby sp_n 415)
    if (!sm4sh_artd_tramp_touch(w, e)) sm4sh_spring_catch(w, e);   // (Pac-Man's fall onto his trampoline: sm4sh_art_dhj.c; Sonic's spring: sm4sh_weapon.c)
    for (int depth = 0; depth < 4; depth++) {
        s32 before = x->status;
        bool changed = false;
        // (rule.act.* / Turbo-always: a lag status or a common normal left on a new input, through Wait's or Fall's groups; the rhythm fight's
        // mode only, off by default: sm4sh_status.c sm4sh_act_cancel)
        if (depth > 0 || !sm4sh_act_cancel(w, e)) sm4sh_status_main(w, e);
        if (x->next_status >= 0) {
            s32 s = x->next_status;
            x->next_status = -1;
            sm4sh_change_status(w, e, s);
            changed = true;
        }
        // (an MSC status changed to itself runs its new main too: SpecialN cancelled into SpecialN)
        if (x->status == before && !(changed && sm4sh_msc_status(w, e, x->status))) break;
    }
    sm4sh_artd_tramp_ride(w, e);   // (his place on the trampoline while it bounces or breaks under him)
    // Robin's books' recharge, after the main (the game's frame function): a book or the sword back while he stands in Wait sends him to its
    // revival status, whose main runs this tick (sp_reflet_recharge 2560: status 0x16D, frame 0, its motion)
    s32 rv = sm4sh_msc_s4x_tick(w, e);
    // Cloud's Limit Charge and the Limit spent, after the main as well: the frame the gauge fills, SpecialLwEnd begins (sm4sh_meters.c)
    s32 mv = sm4sh_meters_tick(w, e);
    s32 av = sm4sh_monado_tick(w, e);   // (Shulk's art made: its pose, sm4sh_monado.c)
    s32 lv = sm4sh_lance_tick(w, e);    // (Corrin's Dragon Lunge stuck in a floor or a wall: sm4sh_lance.c)
    if (rv < 0) rv = mv;
    if (rv < 0) rv = av;
    if (rv < 0) rv = lv;
    if (rv >= 0 && rv != x->status) {
        sm4sh_change_status(w, e, rv);
        sm4sh_status_main(w, e);
        if (x->next_status >= 0) {
            s32 s = x->next_status;
            x->next_status = -1;
            sm4sh_change_status(w, e, s);
        }
    }
    sound_step_pending(w, e);
    sm4sh_damage_fly_se(w, e);   // (the frame's move done: the launch sound by the distance flown)
    // a motion set by this main advances from the next tick; one set before this tick's advance
    // (the harness's entrance) didn't advance this tick
    x->motion_changed = 0;
    // the tick's slope commands taken, the legs' IK blends counted (the pose from now on)
    sm4sh_slope_update(w, e);
}

// StatusModule::change_status — the new status's pre (situation, kinetic type) and init (motion,
// work); the status frame restarts at 0. Status work is cleared but for the flags the new status
// keeps (the fall statuses keep the fast fall, Jump its short-hop reservation).
void sm4sh_change_status(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 old = x->status;
    status = sm4sh_msc_own_status(w, e, status);
    status = sm4sh_msc_s4x_redirect(w, e, status);   // (Robin's drop of a spent tome: sm4sh_msc_sys_s4x.c)
    // the MSC's status end (the old status's end line when the MSC runs it; its globals follow either way)
    sm4sh_msc_status_end(w, e, status);
    sm4sh_limb_status(w, e, old, status);   // (Corrin's limbs go with the move: sm4sh_weapon.c)
    if (status == S4ST_DEAD && old != S4ST_DEAD && sm4sh_char(w, e)->pikmin) sm4sh_pikmin_reset(w, e);   // (Olimar's KO: his Pikmin are lost on its tick, sm4sh_pikmin.c)
    // ref: msc script_746 (Dash's exit): leaving a grounded Dash for anything but Run, the dash
    // attack or JumpSquat keeps fighter_param_common 13 (0.67) of the dash's speed (Mario's dash
    // ending into Wait: -1.015 -> -0.68005)
    if (old == S4ST_DASH && e->situation == SM_GROUND && status != S4ST_RUN && status != 0x27 && status != S4ST_JUMP_SQUAT &&
        status != 0x2B && status != 0x153)
        x->en[S4_KE_CONTROL].speed[0] *= sm4sh_cp(w, e, CP_DASH_EXIT_MUL);
    // (and for the dash's forward smash (AttackS4Start 0x2B) or the side special (0x153) it sets the control energy's speed to (0, its y)
    // (sys 0x10 selector 0x11, 2, 0, sys 0x11 selector 0xB of 2): the move starts at rest. Donkey Kong's Headbutt init reads the summed
    // speed (sys 0x11 0) and puts half of it on the stop energy, which the game's 0 leaves at rest (sp_donkey_s_dash 390 .., the game's
    // systrace answering 0 where the sim's carried -1.703 slid him 4.4 too far; claim sm4sh.dash.side-special-exit)
    if (old == S4ST_DASH && e->situation == SM_GROUND && (status == 0x2B || status == 0x153)) x->en[S4_KE_CONTROL].speed[0] = 0.0F;
    // (the Dash's end line sets the control energy's speed to (0, 0) for a special (sys 0x10 selector 0x11, 2, 0, 0): the special's own speed is all there is,
    // Ryu's Tatsumaki out of a Dash starts at his 1.0, not 1.0 + the dash's: sp_ryu_hi_cmd 326; claim sm4sh.dash.special-exit)
    if (old == S4ST_DASH && sm4sh_msc_s4r_fighter(w, e) && sm4sh_msc_status(w, e, status)) x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
    // ref: msc script_381 / 383 -> 382 (the end line of EscapeF / EscapeB): sys 0x10 selector 0x11 sets the motion
    // energy's speed to (0, 0), so the roll's last speed doesn't carry into the next status (edges_roll_mario, a
    // roll that ended against the ledge: Wait starts at rest, claim sm4sh.escape.end-speed)
    if (old == S4ST_ESCAPE_F || old == S4ST_ESCAPE_B) x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
    // ref: AttackModule / grab boxes / HitModule on a status change: attacks and grab boxes go, the
    // whole-body status returns to normal; the shield outside the guard statuses goes down
    // (Ryu's Shoryuken: the box its motion script makes on the tick the script changes the status is the new status's: the game runs the
    // status change before the motion's script, so nothing clears it; claim sm4sh.ryu.change-box)
    Hitbox fresh[SM_HITBOXES];
    // (Bayonetta's Witch Twist the same: SpecialHi's frame 14 makes its boxes and sets the flag her 0x154 main changes to 0x163 on; the game's
    // boxes stand from that tick, sp_bayonetta_hi_ground 387 .. 390, where ours came only with frame 18's; claim sm4sh.bayonetta.twist-boxes)
    const Sm4shChar *kc = sm4sh_char(w, e);
    bool keep_fresh = (x->mw.script_change && sm4sh_msc_s4r_fighter(w, e)) ||
                      (kc->msc_first > 0 && status == kc->msc_first + 0x11 && !strcmp(kc->base.name, "bayonetta"));
    if (keep_fresh) memcpy(fresh, e->hit.hb, sizeof fresh);
    sm4sh_hit_clear_attacks(e);
    if (keep_fresh)
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (fresh[i].state != SM_HB_OFF && x->hb_tick[i] == w->tick) e->hit.hb[i] = fresh[i];
    sm4sh_hit_clear_grabs(e);
    // the old status's exit: the ledge's lockout (sm4sh_cliff.c), the rebirth's invincibility
    sm4sh_cliff_exit(w, e, status);
    if (old == S4ST_REBIRTH) sm4sh_rebirth_exit(w, e);
    sm4sh_wall_leave(w, e, old);   // (the cling's wait before the next: sm4sh_wall.c)
    sm4sh_msc_s4y_guard_leave(w, e, old, status);   // (Yoshi's egg shield's burst: sm4sh_msc_sys_s4y.c)
    e->hit.body.state = SM_HURT_NORMAL;
    sm4sh_hurt_reset(e);   // (the parts a script set: sm4sh_body_script)
    sm4sh_slow_status_change(w, e, old);   // (Witch Time's search and window: sm4sh_slow.c)
    sm4sh_guns_status_change(w, e, old, status);   // (Bayonetta's guns put away, her air kick's use: sm4sh_guns.c)
    if (!sm4sh_msc_s4x_absorber_keeps(w, e, status)) e->hit.reflect.mode = 0;   // (the reflector goes with the status: SpecialLwHit's init sets it again; an absorber stays through its special's statuses)
    x->armor = 0;              // (the armour too: a script that sets it ends it before its status does)
    x->item_hide = 0;   // (the held item's picture: back to rest)
    // the prop meshes and the hidden prop articles: back to rest (Peach's crown after a forward air cut by its landing; Bowser Jr.'s scripts never put
    // his Clown Car's weapons away themselves), except through a smash attack's start, hold and swing (one motion, whose script set them at its start:
    // Peach's forward smash weapon; claim sm4sh.model.changer)
    // Villager's Timber chop keeps its axe into the chop's hit: SpecialLw3 (0x173) shows it (Model_Changer(0, 3) at frame 1, (0, 0) at 41) and
    // SpecialLw3Hit (0x174) only puts it away at its frame 39 (Cemu frames of sp_murabito_lw_hit 770 .. 790: the axe in his hands as the tree
    // falls; ours had none, the 2026-12-28 evening playtest's Timber note; claim sm4sh.murabito.tools-meshes)
    const bool chop_hit = old == 0x173 && status == 0x174 && !strcmp(sm4sh_char(w, e)->base.name, "murabito");
    if (!chop_hit &&
        !(old >= S4ST_ATTACK_S4_START && old <= 0x33 && status >= S4ST_ATTACK_S4_START && status <= 0x33 && (old - S4ST_ATTACK_S4_START) / 3 == (status - S4ST_ATTACK_S4_START) / 3))
        memset(x->mchg, 0, sizeof x->mchg), x->art_hide = 0, x->weave_t0 = 0;
    if (sm4sh_msc_s4r_focus_status(w, e, status)) x->armor = S4_ARMOR_FOCUS;   // (Ryu's Focus Attack: one hit; claim sm4sh.ryu.focus-armor)
    x->inflicted = 0;
    if (status != S4ST_ATTACK && status != S4ST_ATTACK_100) x->combo = 0;   // (the jab series counts within the jab statuses only)
    x->mw.script_lag = 0;
    x->mw.gen_wait = 0;
    x->mw.rise_end = 0;
    if (status != S4ST_GUARD_ON && status != S4ST_GUARD && status != S4ST_GUARD_DAMAGE && e->hit.shield.active) {
        e->hit.shield.active = 0;
        x->shield_off_frames = 0;
    }
    sm4sh_msc_bayonetta_jump_end(w, e, old, status);   // (her line of the air jump's end, before the jump's frame count goes)
    x->prev_status = old;
    x->status = status;
    x->status_frame = 0;
    x->status_age = 0;
    x->lean = x->lean_w = 0.0F;   // (a fall's lean: status work)
    x->lean_motion = -1;
    // the launch sound's status work (sm4sh_damage_fly_se): DamageFly's and DamageFlyRoll's init sets the size again; out of the damage
    // statuses it may play again
    x->fly_se_kind = 0;
    x->fly_se_dist = 0.0F;
    if (!(status >= S4ST_DAMAGE && status <= S4ST_DAMAGE_FLY_REFLECT_D)) x->fly_se_played = 0;
    e->sm.id = status;
    e->sm.frame = 0;
    sm4sh_lab_status(w, e, status);
    if (sm4sh_char(w, e)->duck) sm4sh_duck_status(w, e, status);
    sm4sh_sound_status(w, e);   // the old status's sounds end (sm4sh_sound.h)
    if (sm4sh_msc_status(w, e, status)) {
        // a special: its pre (init_settings: situation, kinetic type, what status work survives), main and
        // init come from the MSC's shift (sm4sh_msc_sys.c); each is a fresh use of the fighter's attack. Not Cloud's Cross Slash's later
        // strikes (0x157, 0x158 from the one before): the chain is one use, each strike's hit fresh at 1.05 (sp_cloud_s_hold 549, 567, 588,
        // 597, 613; claim sm4sh.cloud.cross-slash-chain)
        if (!((status == 0x157 && old == 0x153) || (status == 0x158 && old == 0x157)) || strcmp(sm4sh_char(w, e)->base.name, "cloud"))
            x->attack_instance++;
        sm4sh_msc_s4x_common(w, e, old, status);   // (leaving a smash for Robin's own status: the sword's end line)
        sm4sh_msc_status_shift(w, e);
        return;
    }
    u32 keep = 0;
    if (status == S4ST_FALL || status == S4ST_FALL_AERIAL || status == S4ST_ATTACK_AIR || status == S4ST_ESCAPE_AIR)
        keep = 1u << S4_SF_DIVE;   // (the aerial and the air dodge: frontend play, no trace reaches them)
    if (status == S4ST_JUMP) keep = 1u << S4_SF_JUMP_MINI;
    const f32 carry[2] = { x->sf[6], x->sf[7] };
    memset(x->sf, 0, sizeof x->sf);
    // (Mega Man's walking buster hands its walk on: his own Walk lines keep status floats 0x1000006 / 7, its speed and ratio: sm4sh_status.c)
    if (status == S4ST_WALK && sm4sh_walk_from_buster(w, e, old)) x->sf[6] = carry[0], x->sf[7] = carry[1];
    x->sflag &= keep;
    x->terms = 0;
    // some statuses turn the legs' IK off at once as they start (as Ultimate's; claim sm4sh.anim.slope)
    if (status == S4ST_RUN || status == S4ST_OTTOTTO) sm4sh_slope_off(e);
    sm4sh_status_enter(w, e, status);
    sm4sh_msc_s4x_common(w, e, old, status);   // (Robin's lines of the common statuses: the Levin Sword, sm4sh_msc_sys_s4x.c)
    sm4sh_msc_s4q_status(w, e, status);        // (Pac-Man's: his up special's marks, sm4sh_msc_sys_s4q.c)
    sm4sh_msc_status_shift(w, e);   // (the MSC's globals follow the C status: its status now, the shift's reset)
}

// --- trace export (probes/cemu fields) ----------------------------------------------------------------------

static void trace_fighter(const World *w, const Entity *e, FILE *o)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shChar *c = sm4sh_char(w, e);
    fprintf(o, "{\"port\":%d,\"char\":\"%s\",\"state\":%d", e->fighter.port, c->base.name, x->status);
    const char *sn = sm4sh_status_name(x->status);
    if (sn) fprintf(o, ",\"state_name\":\"%s\"", sn);
    // the probe's state_frame: the game's status counter (status module's unit 4, claim sm4sh.status.frame-counter); the
    // creation status shows its own counter from trace tick 7 (the game restarts it then; ticks 4 to 6 read 0)
    u32 sf = x->status == S4ST_CREATED ? (w->tick > 7 ? w->tick - 7 : 0) : x->status_age;
    if (x->status == S4ST_REBIRTH) sf++;   // (the revival's counter has run one frame when the match shows it: S4-17, claim sm4sh.rebirth.state-frame)
    // a smash's charge shows the hold motion (no animation: its frame counts the charge, claim sm4sh.smash.hold-motion)
    s32 hold = x->status == S4ST_ATTACK_S4_HOLD ? S4M_ATTACK_S4_HOLD : x->status == S4ST_ATTACK_HI4_HOLD ? S4M_ATTACK_HI4_HOLD : x->status == S4ST_ATTACK_LW4_HOLD ? S4M_ATTACK_LW4_HOLD : -1;
    fprintf(o, ",\"state_frame\":%u,\"anim_frame\":%.9g,\"anim_rate\":%.9g", sf, hold >= 0 ? (f32)sm4sh_smash_hold_frame(x) : x->frame, hold >= 0 ? 1.0F : sm4sh_msc_s4s_fighter(w, e) ? x->rate * x->frame_speed : x->rate);   // (Sonic's: the probe's rate is the motion rate times the script's frame speed, the spin's 50, claim sm4sh.sonic.homing-kinetics)
    fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g],\"facing\":%d,\"ground\":%s", e->posture.pos.x, e->posture.pos.y,
            e->posture.pos.z, e->posture.facing, e->situation == SM_GROUND ? "true" : "false");
    fputs(",\"vel\":{", o);
    for (int i = 0; i < S4_KE_COUNT; i++)
        fprintf(o, "%s\"energy%d\":[%.9g,%.9g]", i ? "," : "", i, x->en[i].speed[0], x->en[i].speed[1]);
    fprintf(o, "},\"jumps_used\":%d,\"percent\":%.9g,\"hitlag\":%d,\"hitstun\":%d", x->jump_count, e->fighter.percent,
            // (an electric hit's victim shows neither: its stop is DamageElec's, claim sm4sh.damage.elec)
            x->elec ? 0 : x->stop_victim ? x->stop_victim : x->stop_attack, x->elec ? 0 : x->hitstun);
    fprintf(o, ",\"stick\":[%.9g,%.9g],\"buttons\":%u", x->trace_stick[0], x->trace_stick[1], x->trace_buttons);
    sm4sh_trace_hits(w, e, o);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    f32 end = hold >= 0 ? 60.0F : m && m->end_fixed > 0.0F ? m->end_fixed : m && m->clip ? m->end : x->end_kept > 0.0F ? x->end_kept : x->end_override;
    fprintf(o, ",\"x\":{\"sm4sh.kind\":%d,\"sm4sh.situation\":%d,\"sm4sh.motion\":%d,\"sm4sh.motion_end_frame\":%.9g",
            // (Pac-Man held on his breaking trampoline: status 0xC9's init_settings situation 4, sm4sh_art_dhj.c sm4sh_artd_tramp_ride)
            c->base.kind, x->sit_none ? 5 : x->status == 0xC9 ? 4 : e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2, hold >= 0 ? hold : x->motion,
            x->motion >= 0 ? end : 0.0F);
    fprintf(o, ",\"sm4sh.air_frames\":%d,\"sm4sh.cliff_no_catch\":%d,\"sm4sh.cliff_xlu\":%u", x->air_frames,
            x->cliff_no_catch, x->cliff_xlu_ok);
    fprintf(o, ",\"sm4sh.meter\":%.9g,\"sm4sh.meter_full\":%u", x->meter, (x->mw.iflag[0x78 >> 5] >> (0x78 & 31)) & 1u);   // (sm4sh_meters.c)
    fprintf(o, ",\"sm4sh.kinetic_type\":%d,\"sm4sh.energy_enabled\":%u,\"sm4sh.prev_state\":%d", x->kinetic_type,
            x->en_on, x->prev_status);
    fprintf(o, ",\"sm4sh.cmd\":[%u,%u,%u,%u]}}", x->trace_cmd[0], x->trace_cmd[1], x->trace_cmd[2], x->trace_cmd[3]);
}

static const StateDef *state_def(s32 id)
{
    (void)id;
    return NULL;   // Smash 4's statuses are code (sm4sh_status.c), not StateDefs
}

// The canonical pad (a GameCube pad, FRONTEND §3.2) -> the input source, as Smash 4 reads a GameCube
// controller with its default controls (claim sm4sh.input.gc-pad, tier 4): A attack, B special, X/Y jump, Z grab, L/R shield (the digital
// click, or the analog trigger past SM4SH_GC_SHIELD_ANALOG), the C-stick the smash stick (controller_update), D-pad up/down the taunts.
// Tap jump is the default (the input source's 0x8000 bit, set at spawn).
// The main stick (claim sm4sh.input.stick-curve): the game's controls mapping turns the controller's stick into a byte of 118 steps with
// 25 added to any tilt, 100 x the stick + 25 (the GamePad's 0.05 reads 30 / 118, 0.5 76 / 118, 0.93 and over 1: ctl_gamepad_stick_curve),
// after the controller's own dead zone. A GameCube stick through the playtest's Cemu profile (tools/emu_match.py: dead zone 0.25 of the
// byte's 127.5, range 1.2) gives nothing under 32 and the GamePad 1.2 x b / 127.5 - 0.25 over 0.75 from there: 1.2549 x b - 8.33 steps,
// full tilt at 101 (a GameCube stick reaches 90 .. 105 in its gate). Read as b / 80 with no dead zone (until 2026-12-30), a nudge of 32 walked at 0.4 where the game's is 0.27 and 50
// at 0.63 for its 0.46: the 2026-12-30 playtest's "just nudging the stick moves me way more". Per axis, as the game's mapping is (its
// diagonal 0.5, 0.5 reads 0.644 on both); the dead zone on the stick's radius, as Cemu's. The C-stick keeps b / 80 (only its direction
// past 0.7 is read).
#define SM4SH_GC_STICK_FULL 80
#define SM4SH_GC_SHIELD_ANALOG 77   // 30% of the trigger's travel
static s16 gc_axis(s8 v)
{
    s32 u = (s32)v * SM4SH_STICK_UNIT / SM4SH_GC_STICK_FULL;
    return (s16)(u > SM4SH_STICK_UNIT ? SM4SH_STICK_UNIT : u < -SM4SH_STICK_UNIT ? -SM4SH_STICK_UNIT : u);
}
// the stick's two axes: Cemu's scaled radial dead zone on the GameCube byte (Controller.cpp apply_axis_setting), then the game's 25 + 100 x
// each axis over 118 (a 0 axis stays 0)
static void gc_main_stick(s8 sx, s8 sy, s16 *ox, s16 *oy)
{
    const f32 vx = (f32)sx / 127.5F, vy = (f32)sy / 127.5F;
    const f32 len = sm_sqrtf(vx * vx + vy * vy);
    *ox = *oy = 0;
    if (len < 0.25F) return;
    f32 r = (len * 1.2F - 0.25F) / 0.75F;
    if (r > 1.0F) r = 1.0F;
    const f32 k = r / len;
    const f32 ax[2] = { vx * k, vy * k };
    s16 *out[2] = { ox, oy };
    for (int i = 0; i < 2; i++) {
        const f32 m = ax[i] < 0.0F ? -ax[i] : ax[i];
        if (m == 0.0F) continue;
        f32 g = (25.0F + 100.0F * m) / 118.0F;
        if (g > 1.0F) g = 1.0F;
        const s32 u = (s32)(g * (f32)SM4SH_STICK_UNIT + 0.5F);
        *out[i] = (s16)(ax[i] < 0.0F ? -u : u);
    }
}

static void input_from_pad(const SmPad *p, const SmInputOpts *opts, InputRaw *out)
{
    (void)opts;   // no option reads the pad conversion yet
    memset(out, 0, sizeof *out);
    gc_main_stick(p->sx, p->sy, &out->stick_x, &out->stick_y);
    out->cstick_x = gc_axis(p->cx);
    out->cstick_y = gc_axis(p->cy);
    out->l_analog = p->l;
    out->r_analog = p->r;
    u32 b = 0, in = p->buttons;
    if (in & SM_PAD_A) b |= SM_BTN_A;
    if (in & SM_PAD_B) b |= SM_BTN_B;
    if (in & SM_PAD_X) b |= SM_BTN_X;
    if (in & SM_PAD_Y) b |= SM_BTN_Y;
    if (in & SM_PAD_Z) b |= SM_BTN_Z;
    if ((in & SM_PAD_L) || p->l >= SM4SH_GC_SHIELD_ANALOG) b |= SM_BTN_L;
    if ((in & SM_PAD_R) || p->r >= SM4SH_GC_SHIELD_ANALOG) b |= SM_BTN_R;
    if (in & SM_PAD_START) b |= SM_BTN_START;
    if (in & SM_PAD_DU) b |= SM_BTN_DU;
    if (in & SM_PAD_DD) b |= SM_BTN_DD;
    if (in & SM_PAD_DL) b |= SM_BTN_DL;
    if (in & SM_PAD_DR) b |= SM_BTN_DR;
    out->buttons = b;
}

static void respawn(World *w, Entity *e, Vec3 pos, s32 facing);
void sm4sh_char_free(CharData *cd);
void sm4sh_char_save(const MatchAssets *a, const CharData *cd, SmWriter *w);

// Bone world positions for the debug skeleton (drawing only, never reached by a trace): the
// hurtboxes' bone matrices (sm4sh_pose_world).
// The hitbox display's armour (GameModule.armoured): Set_Armor's, the Focus Attack's or Bat Within's while it is up
// (Sm4shExt.armor, sm4sh_damage.c armor_takes). Presentation only.
static bool armoured(const World *w, const Entity *e)
{
    (void)w;
    return e->kind == SM_KIND_FIGHTER && sm4sh_cext(e)->armor != S4_ARMOR_NONE;
}

static u32 bones(const World *w, const Entity *e, Vec3 *pos, s16 *parent, u32 max)
{
    if (e->kind != SM_KIND_FIGHTER) return 0;
    const Sm4shChar *c = sm4sh_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 n = sm4sh_pose_world(w, e, m);
    if (n > max) n = max;
    for (u32 j = 0; j < n; j++) {
        pos[j] = v3(m[j].m[3][0], m[j].m[3][1], m[j].m[3][2]);
        parent[j] = j < c->skel.njoints ? c->skel.parent[j] : -1;
    }
    return n;
}

// The stock rules' KO (GameModule.ko): the game's own check put the fighter in Dead (the hip past the
// blast zone, sm4sh_damage.c ko_check), which holds the position where it was. Dead lasts a frame (a top KO's star or
// screen motion longer); Standby and Rebirth follow (sm4sh_rebirth.c), which the stock rules leave alone (GameModule.reviving).
//   The KO is Dead's first frame only: the star and screen KOs (a KO off the top) hold Dead through their own motions, 142 ticks
// for a star (sm4sh_damage.c dead_up_exec), and the stock rules ask every tick, so Dead as a whole took a stock a tick: every
// stock on one KO (a Mii Swordfighter's single top KO ended a 4-stock match, 2026-12-24).
static bool ko(const World *w, const Entity *e)
{
    (void)w;
    return e->kind == SM_KIND_FIGHTER && sm4sh_cext(e)->status == S4ST_DEAD && sm4sh_cext(e)->status_frame == 0;
}

static bool reviving(const World *w, const Entity *e)
{
    (void)w;
    s32 s = sm4sh_cext(e)->status;
    return e->kind == SM_KIND_FIGHTER && (s == S4ST_STANDBY || s == S4ST_REBIRTH);
}

// GameModule.last_stock_ending: the last stock's KO stays in the game's flow, Dead, then Standby with no revival (sm4sh_rebirth.c). The game
// freezes 10 frames on Standby's third record, shows GAME! about 15 frames after the Dead record (the freeze counted), runs a quarter pace
// under it from Standby frame 26 and leaves the battle scene after Standby frame 44 (stock_last_fall, stock_last_hit; claim
// sm4sh.rules.last-stock-end). The sim has no freeze or slow motion (the frontend paces the lap so by day: ui/vtrans.h VTE_SM4SH), so the sign is
// timed by the frames the game shows: true until Standby frame 14, the frontend deciding on the step that writes it (15 ticks after the Dead record).
enum { SM4SH_LAST_STOCK_GAME = 14 };
static bool last_stock_ending(const World *w, const Entity *e)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    return x->status == S4ST_DEAD || (x->status == S4ST_STANDBY && x->status_frame < SM4SH_LAST_STOCK_GAME);
}

// GameModule.entry: the match start's entrance (sm_start.h), as the trace harness has it after CREATED: ENTRY
// (EntryR / EntryL by the facing, from motion/bodyentry/main.pac; Wait at the motion's end), control off until GO
// (claim sm4sh.entry.flow). Every fighter enters at once (the game brings the ports in about 31 frames apart:
// divergence sm4sh.entry.stagger), with the entrance's weapons (Mario's pipe, kind 5; Fox's Arwing, 29: sm4sh_weapon_entry).
static void entry(World *w, Entity *e)
{
    sm4sh_ext(e)->input_enabled = 0;
    // (a fighter without the entrance's animation stands: ENTRY ends with its motion)
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, e->posture.facing < 0 ? S4M_ENTRY_L : S4M_ENTRY_R);
    if (m && m->clip) {
        sm4sh_change_status(w, e, S4ST_ENTRY);
        sm4sh_weapon_entry(w, e);   // (Mario's pipe, Fox's Arwing ...: presentation only, claim sm4sh.entry.weapons)
    }
}

// GameModule.entering: in ENTRY
static bool entering(const World *w, const Entity *e)
{
    (void)w;
    return sm4sh_cext(e)->status == S4ST_ENTRY;
}

// GameModule.entry_delay: the players come in one after another, the first on tick 12 and the next 31 ticks later (the Cemu probe
// traces: ENTRY at 12 and 43; claim sm4sh.entry.stagger). Past two players the same 31 is assumed (the probe's menu drives two).
static u32 entry_delay(const World *w, const Entity *e, s32 order, s32 count)
{
    (void)w, (void)e, (void)count;
    return 12u + 31u * (u32)(order > 0 ? order : 0);
}

// GameModule.match_hold: control on for every Smash 4 fighter at GO.
static void match_hold(World *w, bool hold)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if ((e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->game == SM_GAME_SM4SH) sm4sh_ext(e)->input_enabled = !hold;
    }
}

// GameModule.results_cancel: the taunt (Appeal) left for Wait through StatusModule::change_status (the status change stops the status's sounds
// but not REMAIN ones or a taunt's voice: all the owner's sounds are cut here, a real taunt can't be interrupted).
static void results_cancel(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || sm4sh_ext(e)->status != S4ST_APPEAL) return;
    sm4sh_sound_stop_all(w, e);
    sm4sh_change_status(w, e, S4ST_WAIT);
}

// GameModule.results_silence: every sound the entity holds cut (the results handoff puts it away).
static void results_silence(World *w, Entity *e) { sm4sh_sound_stop_all(w, e); }

extern const SplitRules kSm4shSplitRules;   // (its split file)
const GameModule kSm4shGame = {
    .name = "sm4sh",
    .id = SM_GAME_SM4SH,
    .unit_scale = 1.0F,
    .env = {
        .substep_max = 6.0F, .edge_teeter_inset = 0.0F, .edge_teeter_stick_away = 60,
        .edge_stop_wall_probe = 1.0F, .ledge_reach = 5.0F, .ceil_heavy_vel_y = 0.0F,
        .floor_follow_links = true, .ledge_occupancy = true, .diamond_substeps = false,
        .floor_offset = 0.01F, .line_slop = 0.1F, .land_origin = true, .leave_keeps_y = true,
        .wall_passes = 1, .ground_ceiling = false, .line_slop_run = sm4sh_run_off_slop,
        .ceil_side_slope = 0.5F,   // (FD's 34.2- and 35.9-degree undersides meet the side point only; the 0.5 between them and the flat is a guess: claim sm4sh.env.steep-ceiling-side)
    },
    .state_def = state_def,
    .act = act,
    .stage_step = sm4sh_stage_step,   // a normal-form stage's moving parts (sm4sh_stage_dyn.c)
    .piece = &kSm4shPieceRules,   // the runtime pieces: Pac-Man's hydrant's floor (sm4sh_art_more.c)
    .move = move,
    .collide = collide,
    .script_flow = script_flow,
    .script_threads = 6,   // game, expression, sound (cosmetic), the article's (Olimar's Pikmin), a partial motion's game (a gun's fire) and sound scripts
    .hit = &kSm4shHitRules,
    .xg = &kSm4shXgRules,
    .split = &kSm4shSplitRules,   // split matches (sm_split.h)
    .article = &kSm4shArticleRules,
    .trace_fighter = trace_fighter,
    .input_from_pad = input_from_pad,
    .spawn = sm4sh_spawn_fighter,
    .respawn = respawn,
    .ko = ko,
    .reviving = reviving,
    .ko_own = true,   // (the hip, not the position: stock_last_fall's KO at 483, the position past the bottom from 479)
    .last_stock_ending = last_stock_ending,
    .ko_predict = sm4sh_ko_predict,
    .bodies = sm4sh_bodies,
    .bones = bones,
    .armoured = armoured,
    .char_save = sm4sh_char_save,
    .char_free = sm4sh_char_free,
    .entry = entry,
    .entering = entering,
    .entry_delay = entry_delay,
    .match_hold = match_hold,
    .results_cancel = results_cancel,
    .results_silence = results_silence,
};

// --- spawning --------------------------------------------------------------------------------------------------

static void fighter_init(World *w, Entity *e, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    Sm4shExt *x = sm4sh_ext(e);
    e->fighter.chr = chr;
    e->fighter.port = port;
    e->posture.pos = e->posture.pos_prev = pos;
    e->posture.facing = facing;
    e->situation = SM_AIR;
    x->status = x->prev_status = -1;
    x->next_status = -1;
    x->motion = -1;
    x->jump_count_max = (s32)sm4sh_fp(w, e, SM4SH_FP_JUMPS);
    x->flick_jump_bit = 0x8000;
    x->yaw_lr = (s8)facing;
    x->cliff_line = -1;
    x->rebirth_point = -1;
    x->tread_vic = -1;
    x->cling_line = -1;
    x->guard_age = x->guard_gap = x->jump_age = 254;   // (no guard press yet: ControlModule's 0xFE)
    x->cliff_xlu_ok = 1;
    sm4sh_msc_fighter_init(w, e);
    sm4sh_env_spawn(w, e);
    sm4sh_hit_spawn(w, e);
}

void sm4sh_fighter_reinit(World *w, Entity *e)
{
    fighter_init(w, e, e->fighter.chr, e->fighter.port, e->posture.pos, e->posture.facing);
}

Entity *sm4sh_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    const CharData *cd = world_char(w, chr);
    if (!cd || cd->game != SM_GAME_SM4SH) return NULL;
    Entity *e = world_spawn(w, SM_KIND_FIGHTER, &kSm4shGame);
    if (!e) return NULL;
    fighter_init(w, e, chr, port, pos, facing);
    sm4sh_set_situation(w, e, SM_GROUND);
    sm4sh_change_status(w, e, S4ST_WAIT);
    sm4sh_ext(e)->input_enabled = 1;
    return e;
}

// The match's start: created (airborne, one jump used, as the probe shows) until the harness
// requests the entry. The status frame starts at -1 so the first record shows 0.
Entity *sm4sh_spawn_created(World *w, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    const CharData *cd = world_char(w, chr);
    if (!cd || cd->game != SM_GAME_SM4SH) return NULL;
    Entity *e = world_spawn(w, SM_KIND_FIGHTER, &kSm4shGame);
    if (!e) return NULL;
    fighter_init(w, e, chr, port, pos, facing);
    sm4sh_change_status(w, e, S4ST_CREATED);
    Sm4shExt *x = sm4sh_ext(e);
    x->status_frame = x->status_age = (u32)-1;
    x->jump_count = 1;
    x->flick_jump_bit = 0;
    return e;
}

// The stock rules' respawn (GameModule.respawn): the game's own flow brings the fighter back (Dead,
// Standby, Rebirth at the stage's first free respawn point: sm4sh_rebirth.c). A fighter the rules took out
// by its position before the game's own KO check did goes into Dead now.
static void respawn(World *w, Entity *e, Vec3 pos, s32 facing)
{
    (void)pos, (void)facing;
    s32 s = sm4sh_cext(e)->status;
    if (s != S4ST_DEAD && s != S4ST_STANDBY && s != S4ST_REBIRTH) sm4sh_dead_by_rules(w, e);
}

static const struct { s32 id; const char *name; } kNames[] = {
    { S4ST_WAIT, "Wait" }, { S4ST_WALK, "Walk" }, { S4ST_WALK_BRAKE, "WalkBrake" }, { S4ST_DASH, "Dash" },
    { S4ST_RUN, "Run" }, { S4ST_RUN_BRAKE, "RunBrake" }, { S4ST_TURN, "Turn" }, { S4ST_TURN_DASH, "TurnDash" },
    { S4ST_TURN_RUN, "TurnRun" }, { S4ST_TURN_RUN_BRAKE, "TurnRunBrake" }, { S4ST_JUMP_SQUAT, "JumpSquat" },
    { S4ST_JUMP, "Jump" }, { S4ST_JUMP_AERIAL, "JumpAerial" }, { S4ST_FLY, "Fly" }, { S4ST_FALL, "Fall" },
    { S4ST_FALL_AERIAL, "FallAerial" }, { S4ST_FALL_SPECIAL, "FallSpecial" }, { S4ST_SQUAT, "Squat" },
    { S4ST_SQUAT_WAIT, "SquatWait" }, { S4ST_SQUAT_F, "SquatF" }, { S4ST_SQUAT_B, "SquatB" },
    { S4ST_SQUAT_RV, "SquatRv" }, { S4ST_LANDING, "Landing" }, { S4ST_LANDING_LIGHT, "LandingLight" }, { S4ST_LANDING_FALL_SPECIAL, "LandingFallSpecial" },
    { S4ST_OTTOTTO, "Ottotto" }, { S4ST_OTTOTTO_WAIT, "OttottoWait" }, { S4ST_GUARD_ON, "GuardOn" },
    { S4ST_GUARD, "Guard" }, { S4ST_GUARD_OFF, "GuardOff" }, { S4ST_GUARD_DAMAGE, "GuardDamage" }, { S4ST_ESCAPE, "Escape" },
    { S4ST_REBOUND_STOP, "ReboundStop" }, { S4ST_REBOUND, "Rebound" }, { S4ST_ATTACK, "Attack" }, { S4ST_ATTACK_100, "Attack100" },
    { S4ST_ATTACK_S4_START, "AttackS4Start" }, { S4ST_ATTACK_S4_HOLD, "AttackS4Hold" }, { S4ST_ATTACK_S4, "AttackS4" },
    { S4ST_CATCH, "Catch" }, { S4ST_CATCH_PULL, "CatchPull" }, { S4ST_CATCH_DASH_PULL, "CatchDashPull" }, { S4ST_CATCH_DASH, "CatchDash" }, { S4ST_CATCH_TURN, "CatchTurn" }, { S4ST_CATCH_WAIT, "CatchWait" }, { S4ST_CATCH_ATTACK, "CatchAttack" }, { S4ST_CAPTURE_WAIT, "CaptureWait" }, { S4ST_CAPTURE_DAMAGE, "CaptureDamage" }, { S4ST_THROW, "Throw" }, { S4ST_THROW_KIRBY, "ThrowKirby" },
    { S4ST_CAPTURE_PULLED, "CapturePulled" }, { S4ST_THROWN, "Thrown" }, { S4ST_DAMAGE, "Damage" },
    { S4ST_DAMAGE_AIR, "DamageAir" }, { S4ST_DAMAGE_FLY, "DamageFly" }, { S4ST_DEAD, "Dead" }, { S4ST_STANDBY, "Standby" },
    { S4ST_ATTACK_S4_HOLD, "AttackS4Hold" }, { S4ST_LANDING_ATTACK_AIR, "LandingAttackAir" }, { S4ST_ESCAPE_F, "EscapeF" },
    { S4ST_ESCAPE_B, "EscapeB" }, { S4ST_ESCAPE_AIR, "EscapeAir" }, { S4ST_ATTACK_DASH, "AttackDash" }, { S4ST_ATTACK_S3, "AttackS3" },
    { S4ST_ATTACK_HI3, "AttackHi3" }, { S4ST_ATTACK_LW3, "AttackLw3" }, { S4ST_ATTACK_LW4_START, "AttackLw4Start" },
    { S4ST_ATTACK_LW4_HOLD, "AttackLw4Hold" }, { S4ST_ATTACK_LW4, "AttackLw4" }, { S4ST_ATTACK_HI4_START, "AttackHi4Start" },
    { S4ST_ATTACK_HI4_HOLD, "AttackHi4Hold" }, { S4ST_ATTACK_HI4, "AttackHi4" }, { S4ST_ATTACK_AIR, "AttackAir" },
    { S4ST_DAMAGE_FALL, "DamageFall" }, { S4ST_MISS_FOOT, "MissFoot" }, { S4ST_DOWN_BOUND, "DownBound" }, { S4ST_DOWN_WAIT, "DownWait" }, { S4ST_DOWN_WAIT_CONTINUE, "DownWaitContinue" }, { S4ST_DOWN_DAMAGE, "DownDamage" }, { S4ST_DOWN_STAND, "DownStand" }, { S4ST_CLIFF_CATCH_MOVE, "CliffCatchMove" }, { S4ST_CLIFF_CATCH, "CliffCatch" },
    { S4ST_CLIFF_WAIT, "CliffWait" }, { S4ST_CLIFF_ATTACK, "CliffAttack" }, { S4ST_CLIFF_CLIMB, "CliffClimb" },
    { S4ST_CLIFF_ESCAPE, "CliffEscape" }, { S4ST_CLIFF_JUMP1, "CliffJump1" }, { S4ST_CLIFF_JUMP2, "CliffJump2" },
    { S4ST_CLIFF_JUMP3, "CliffJump3" }, { S4ST_REBIRTH, "Rebirth" }, { S4ST_CLIFF_ROBBED, "CliffRobbed" },
    { S4ST_WALL_JUMP, "WallJump" }, { S4ST_WALL_CLING, "WallCling" }, { S4ST_WALL_CLING_WAIT, "WallClingWait" }, { S4ST_WALL_CLING_OFF, "WallClingOff" }, { S4ST_WALL_CLING_FALL, "WallClingFall" }, { S4ST_DAMAGE_FLY_REFLECT_LR, "DamageFlyReflectLR" }, { S4ST_DAMAGE_FLY_REFLECT_U, "DamageFlyReflectU" }, { S4ST_PASSIVE_WALL, "PassiveWall" }, { S4ST_PASSIVE_WALL_JUMP, "PassiveWallJump" }, { S4ST_PASSIVE_CEIL, "PassiveCeil" }, { S4ST_STOP_WALL, "StopWall" }, { S4ST_WALL_CLING_JUMP, "WallClingJump" }, { S4ST_TREAD_JUMP, "TreadJump" }, { S4ST_TREAD_DAMAGE, "TreadDamage" }, { S4ST_TREAD_DAMAGE_RV, "TreadDamageRv" }, { S4ST_TREAD_DAMAGE_AIR, "TreadDamageAir" },
    { S4ST_TREAD_FALL, "TreadFall" }, { S4ST_DAMAGE_FLY_REFLECT_D, "DamageFlyReflectD" }, { S4ST_DAMAGE_FLY_ROLL, "DamageFlyRoll" }, { S4ST_SAVING_DAMAGE, "SavingDamage" }, { S4ST_SLIP, "Slip" }, { S4ST_SLIP_DAMAGE, "SlipDamage" },
    { S4ST_SLIP_WAIT, "SlipWait" }, { S4ST_SLIP_STAND, "SlipStand" }, { S4ST_SLIP_ATTACK, "SlipAttack" }, { S4ST_SLIP_ESCAPE_F, "SlipEscapeF" },
    { S4ST_SLIP_ESCAPE_B, "SlipEscapeB" },
    { S4ST_APPEAL, "Appeal" }, { S4ST_SHOULDERED_START, "ShoulderedDonkeyStart" }, { S4ST_SHOULDERED, "ShoulderedDonkey" },
    { S4ST_SHOULDERED_THROWN, "ShoulderedDonkeyThrown" },
    { S4ST_FURA_SLEEP_START, "FuraSleepStart" }, { S4ST_FURA_SLEEP_LOOP, "FuraSleepLoop" }, { S4ST_FURA_SLEEP_FALL, "FuraSleepFall" },
    { S4ST_FURA_SLEEP_END, "FuraSleepEnd" }, { S4ST_BURY, "Bury" }, { S4ST_BURY_WAIT, "BuryWait" }, { S4ST_BURY_JUMP, "BuryJump" },
    { S4ST_KAMUI_PIN, "KamuiPin" },
    // the specials (every fighter's SpecialN..SpecialLw; the statuses past them are each fighter's own)
    { 0x152, "SpecialN" }, { 0x153, "SpecialS" }, { 0x154, "SpecialHi" }, { 0x155, "SpecialLw" },
};

const char *sm4sh_status_name(s32 status)
{
    for (int i = 0; i < SM_ARRAY_COUNT(kNames); i++)
        if (kNames[i].id == status) return kNames[i].name;
    return NULL;
}
