// sm4sh_msc_sys_s4l.c — natives of the sword fighters' specials (Marth, Lucina, Roy; task S4-12), bound from the
// Cemu systrace of their specials (tests/sm4sh/sp_{marth,lucina,roy}_*.txt). They run before sm4sh_msc_sys.c's
// own table (a binding here wins), so a native the shared core binds differently is overridden for every fighter
// whose MSC calls it: each one is listed in research/sm4sh/status_log.md (S4-12) with the evidence.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static u32 asu(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

// The specials whose hit stop on the attacker is the plain stop (sys 0x30 selector 1 true, no attack-stop calls,
// no creep) and not the attack stop the other specials get (sys 0x49 true from the tick after, the creep rate from
// sys 0x4C): Dolphin Slash's hit on the ground and in the air, Marth's recordings (claim sm4sh.msc.plain-stop).
// Bit k: special k (0 N, 1 S, 2 Hi, 3 Lw).
static const struct { const char *fighter; u32 plain; } kPlainStop[] = {
    { "marth", 1u << 2 }, { "lucina", 1u << 2 }, { "roy", 1u << 2 },
    { "mario", 1u << 2 },   // (S4-26: the Super Jump Punch's hit, sp_mario_hi_hit; Dr. Mario's is the attack stop: sp_mariod_hi_hit)
};

bool sm4sh_msc_s4l_plain_stop(const World *w, const Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->mw.special > 3) return false;
    for (u32 i = 0; i < sizeof kPlainStop / sizeof *kPlainStop; i++)
        if (!strcmp(kPlainStop[i].fighter, ch->base.name)) return (kPlainStop[i].plain >> x->mw.special & 1) != 0;
    return false;
}

// The charged Shield Breaker (Marth, Lucina): the End status's hitboxes deal 1 + (the N row's column 3, 0.02) x the charge
// frames more, the charge being the Loop's counter (status int 2, kept into the End): the recordings
// sp_marth_n_charge_*: 8 -> 8.8, 10.4, 11.2, 12.8 for 5, 15, 20, 30 charge frames (claim sm4sh.sword.shield-breaker-charge).
f32 sm4sh_msc_s4l_power(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return 1.0F;
    if (sm4sh_msc_mii_fighter(w, e)) return sm4sh_msc_mii_power(w, e);   // (the Swordfighter's Airborne Assault: sm4sh_msc_sys_mii.c)
    if (!strcmp(sm4sh_char(w, e)->base.name, "koopajr")) return sm4sh_msc_s4x_power(w, e);   // (the Clown Kart: sm4sh_msc_sys_s4x.c)
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch->msc || x->status != ch->msc_first + 6 || x->mw.special != 0) return 1.0F;
    if (strcmp(ch->base.name, "marth") && strcmp(ch->base.name, "lucina")) return 1.0F;
    return 1.0F + sm4sh_work_float(w, e, 0x08000003u) * (f32)sm4sh_work_int(w, e, 0x11000002u);
}

// The fighters these bindings are for (the others keep the shared table: Fox's verified scripts must not see them).
static bool sword_fighter(const World *w, const Entity *e)
{
    const char *nm = sm4sh_char(w, e)->base.name;
    return !strcmp(nm, "marth") || !strcmp(nm, "lucina") || !strcmp(nm, "roy");
}

bool sm4sh_msc_s4l_fighter(const World *w, const Entity *e) { return sword_fighter(w, e); }

// Returns true with *ret set when this file binds the native.
bool sm4sh_msc_sys_s4l(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    Entity *e = c->e;
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || !sword_fighter(c->w, e)) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    u32 sel = n ? a[0] : 0;
    switch (SYS(id, sel)) {
    // StatusModule sel 0x2713 (the status's data: its attribute word is argument 6): bit 0x20 (Dolphin Slash's 0x422, the
    // Counter's 0x1432; not Shield Breaker's 0x1192 or Dancing Blade's 0x1412) starts an air status's gravity and control
    // from rest, as the recordings show (energies 1 and 2 at 0 on its first tick); the air Counter's gravity then
    // accelerates by the special's row, column 2 (0.04 for Marth's 0.075): claims sm4sh.kinetic.status-attr-reset,
    // sm4sh.kinetic.counter-air. The core binds the call itself.
    case SYS(0x18, 0x2713):
        sm4sh_ext(c->e)->mw.air_start = c->e->situation != SM_GROUND;
        // the second slash's hold (below) ends with it: any other status of the special moves by its motion again, its kinetic type kept (the third and
        // fourth slashes, sp_marth_s_chain_t26 430 ..; a new dance after the chain dropped, sp_marth_s_chain_mash_s 448 .., 52.6 -> 56.9)
        if (x->mw.special == 1 && sm4sh_ext(c->e)->en[S4_KE_MOTION].reset == S4_ENERGY_SHOW && sm4sh_msc_approx(c->w, c->e))
            sm4sh_ext(c->e)->en[S4_KE_MOTION].reset = c->e->situation != SM_GROUND ? 4 : 2;   // (MOT_AIR / MOT_GROUND, sm4sh_kinetic.c)
        if (n >= 7 && (a[6] & 0x20) && c->e->situation != SM_GROUND && sm4sh_msc_approx(c->w, c->e)) {
            sm4sh_energy_reset(c->w, c->e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            sm4sh_energy_reset(c->w, c->e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            sm4sh_energy_reset(c->w, c->e, S4_KE_MOTION, 4, 0.0F, 0.0F);   // (the root motion runs: Dolphin Slash's rise)
            sm4sh_energy_enable(c->e, S4_KE_MOTION, true);
            if (sm4sh_counter_status(c->w, c->e) >= 0 && x->status == sm4sh_char(c->w, c->e)->msc_first + sm4sh_counter_special(c->w, c->e)) {
                f32 acc = sm4sh_work_float(c->w, c->e, 0x08000002u);
                if (acc > 0.0F) sm4sh_gravity_accel(c->e, acc);
            }
        }
        // the air Dancing Blade (its attribute word has no 0x20) starts rising at the S row's column 1 (1.4) and drifting
        // forward at the air acceleration's base plus stick part (Marth 0.08, Roy 0.05; constant) and 0.04 (braked by the air friction): no call sets them, the recordings sp_*_s_air show
        // them (claim sm4sh.kinetic.sword-air-drift)
        if (n >= 7 && c->e->situation != SM_GROUND && sm4sh_msc_approx(c->w, c->e) && x->mw.special == 1 &&
            x->status == sm4sh_char(c->w, c->e)->msc_first + 1) {
            sm4sh_energy_reset(c->w, c->e, S4_KE_GRAVITY, 0, 0.0F, sm4sh_work_float(c->w, c->e, 0x08000001u));
            f32 drift = sm4sh_fp(c->w, c->e, SM4SH_FP_AIR_ACCEL_ADD) + sm4sh_fp(c->w, c->e, SM4SH_FP_AIR_ACCEL_MUL);   // (Marth 0.08, Roy 0.05)
            sm4sh_air_drift(c->w, c->e, drift * (f32)c->e->posture.facing, 0.04F * (f32)c->e->posture.facing);
        } else if (n >= 7 && sm4sh_msc_approx(c->w, c->e) && x->mw.special == 1 && x->status != sm4sh_char(c->w, c->e)->msc_first + 1) {
            // the later slashes of the dance (ground and air): Marth's and Lucina's second (status first + 8) keeps the motion
            // energy's speed and moves nothing (0.19 held and the position still), and in the air the drift is gone (energies 2
            // and 3) on their first tick; claim sm4sh.kinetic.sword-chain-hold. Their third and fourth (first + 9, + 10) move by
            // their motion's root as any status does (sp_marth_s_chain_t26 430 .. 455: 52.60 -> 67.54 -> 66.72, then 66.72 ->
            // 80.54 -> 72.87; the 2026-12-28 playtest's "Dancing Blade has no forward momentum": the hold was on every later slash)
            if (strcmp(sm4sh_char(c->w, c->e)->base.name, "roy") && x->status == sm4sh_char(c->w, c->e)->msc_first + 8 &&
                (sm4sh_ext(c->e)->en_on >> S4_KE_MOTION & 1))
                sm4sh_ext(c->e)->en[S4_KE_MOTION].reset = S4_ENERGY_SHOW;   // (Roy's later slashes keep moving)
            if (c->e->situation != SM_GROUND) {
                sm4sh_energy_enable(c->e, S4_KE_CONTROL, false);
                sm4sh_energy_enable(c->e, S4_KE_STOP, false);
            }
        }
        return false;
    // The air Shield Breaker's end sets its air friction as the brake of energy 3 (the stop energy) right after its
    // kinetic type 0xA; the energy starts at 0.5 forward, a speed no call reads (the
    // recordings: energy 3 [0.5, 0] on the first tick, then braked by 0.00375 a tick; the ground end: 0): claim
    // sm4sh.sword.air-lunge
    case SYS(0x10, 0x10):
        if (n >= 2 && a[1] == 3 && c->e->situation != SM_GROUND && x->mw.special == 0) {
            sm4sh_energy_reset(c->w, c->e, 3, 0, 0.5F * (f32)c->e->posture.facing, 0.0F);
            sm4sh_energy_enable(c->e, 3, true);
        }
        return false;
    // KineticModule::change_kinetic(0x12): Dolphin Slash's rise lasts to its motion frame 28, Blazer's to 36 (claim sm4sh.kinetic.rise-end);
    // the kinetic type itself is the core's
    case SYS(0x10, 0):
        if (n >= 2 && a[1] == 0x12) sm4sh_ext(c->e)->mw.rise_end = !strcmp(sm4sh_char(c->w, c->e)->base.name, "roy") ? 36 : 28;
        return false;
    // ControlModule sel 0x2710, a button pressed this frame: not on a status's first tick (the press that started it is spent:
    // Dancing Blade reads it at once for its next slash and the game answers 0, the sim's edge says 1; the recordings
    // sp_*_s_*, claim sm4sh.input.trigger-spent)
    case SYS(0x0E, 0x2710):
        if (x->status_frame == 0) {
            *ret = 0;
            return true;
        }
        return false;
    // StatusModule::change_status asked by a status's own script: the changed-to status's first main sees sys 0xE selector 0xC
    // (the status is being changed by the common group) as 0; only the common group's start of a special sees 1 (Dancing
    // Blade's chain: the game's second slash has it 0 and keeps the press in the trigger buffer; claim sm4sh.msc.changing-flag)
    case SYS(0x18, 3):
        ((Sm4shExt *)x)->mw.by_script = 1;
        return false;
    case SYS(0x0E, 0xC): *ret = x->mw.changing && !x->mw.script_change; return true;
    // AttackModule, Roy's Flare Blade (the End status walks the attack slots each tick and sets the first one's damage from
    // the charge): selector 0x271C the slots (10), selector 0 (slot, ...) whether slot is live, selector 0x271A (slot, damage
    // f32, ?) the damage of a live slot; the recordings sp_roy_n_*, claim sm4sh.sword.flare-blade-damage
    case SYS(0x2E, 0x271C): *ret = 10; return true;
    case SYS(0x2E, 0):
        *ret = n >= 2 && a[1] < SM_HITBOXES && c->e->hit.hb[a[1]].state != SM_HB_OFF;
        return true;
    case SYS(0x2E, 0x271A):
        if (n >= 3 && a[1] < SM_HITBOXES && c->e->hit.hb[a[1]].state != SM_HB_OFF) {
            f32 d;
            memcpy(&d, &a[2], sizeof d);
            c->e->hit.hb[a[1]].damage = d;
        }
        *ret = 1;
        return true;
    // sys 0x2F selector 0 (slot, ?, ?): the live slot's damage as dealt now, f32 (the hitbox's x its staling: 5 -> 5.25 on the first
    // use); Flare Blade compares it with the charged damage before setting it; claim sm4sh.sword.flare-blade-damage
    case SYS(0x2F, 0):
        *ret = 0;
        if (n >= 2 && a[1] < SM_HITBOXES && c->e->hit.hb[a[1]].state != SM_HB_OFF) {
            f32 d = sm4sh_stale_damage(c->w, c->e, &c->e->hit.hb[a[1]]);
            memcpy(ret, &d, sizeof d);
        }
        return true;
    // WorkModule::add_float(value, id) (sel 2): Flare Blade's charge counts a status float up each tick of its hold (value 1.0, id 0x01000006,
    // read back by sys 0x17: 1, 2 ... capped at 30 by the script); MotionModule sel 0 (kind): that motion's end frame as an integer
    // (motion 0x2D, LandingFallSpecial: 30; motion 0x212: 30); claim sm4sh.sword.flare-blade-charge
    case SYS(0x16, 2):
        if (n >= 3) {
            f32 v;
            memcpy(&v, &a[1], sizeof v);
            sm4sh_work_float_set(c->w, c->e, a[2], sm4sh_work_float(c->w, c->e, a[2]) + v);
        }
        *ret = 0;
        return true;
    case SYS(0x12, 0): {
        const Sm4shMotionDef *m = n >= 2 ? sm4sh_motion_def(c->w, c->e, (s32)a[1]) : NULL;
        *ret = m && m->end > 0.0F ? (u32)m->end : 0;
        return true;
    }
    // StopModule sel 1: the plain stop (a victim's hitlag, and a plain-stop special's attacker); 0x49 selectors 2 and 3
    // are the attack stop and stay in the core
    case SYS(0x30, 1): *ret = x->stop_victim > 0 || (x->stop_attack > 0 && sm4sh_msc_s4l_plain_stop(c->w, e)); return true;
    // The attack stop: selector 2 is true while it runs, selector 3 is the same a tick later (asked first in a tick: it
    // answers with what selector 2 saw the tick before; the recordings: 2 true on the 7 ticks after an 8-frame stop's
    // first, 3 true on the 7 after that and the tick the stop ends)
    case SYS(0x49, 2): ((Sm4shExt *)x)->mw.stop_q = x->stop_attack > 0; *ret = x->stop_attack > 0; return true;
    case SYS(0x49, 3): *ret = x->mw.stop_q; return true;
    // StatusModule sel 0xD, asked by the common status-end script (pc 0x331a): 0xFFFFFFFF at every end of a special the
    // sword fighters ran (128 of 154 calls over the recordings; 0 only at the entrance's end), not the status before
    case SYS(0x18, 0xD): *ret = 0xFFFFFFFFu; return true;
    // the fighter's friction parameters the end of the air Shield Breaker brakes with: selector 0xB the ground
    // friction (Marth 0.055), 0xD the air friction (0.00375) -- the values the calls returned (claim sm4sh.msc.sys-40)
    case SYS(0x40, 0xB): *ret = asu(sm4sh_fp(c->w, e, SM4SH_FP_GROUND_FRICTION)); return true;
    case SYS(0x40, 0xD): *ret = asu(sm4sh_fp(c->w, e, SM4SH_FP_AIR_FRICTION)); return true;
    // unknown modules, constant results in every recording: sys 0x42 selector 7 (a float 1.0 in) 1, sys 0x24 selector 0xB 0
    case SYS(0x42, 7): *ret = 1; return true;
    case SYS(0x24, 0xB): *ret = 0; return true;
    default: return false;
    }
}

// --- the Counter (SpecialLw of Marth, Lucina and Roy) ---------------------------------------------------------
// The counter's window is the status flag 0x0E (set by its game script on frame 5, off on 27; the probe shows it
// as the shield being up, with no size). An attack that touches the fighter's body in the window (a fighter's hitbox
// as a shield contact, a weapon's as the fighter's reflector would take it) is not taken: both stop for the
// counter's own hitlag (the special's vl row, column 5: 16), the attacker is pushed as off a shield, and the
// fighter goes to its counter-hit status, whose script hits back (claim sm4sh.counter.window; the recordings
// sp_*_lw_jab_*, sp_*_lw_laser).
#define S4L_COUNTER_FLAG 0x2100000Eu
#define S4L_COUNTER_HITLAG_COL 0x18000005u

// (special: the counter's own special, 0 N .. 3 Lw: the swords' and Little Mac's Counter is Lw, Peach's Toad is N)
static const struct { const char *fighter; s32 hit; s32 special; } kCounter[] = {
    { "marth", 0x15D, 3 }, { "lucina", 0x15D, 3 }, { "roy", 0x15F, 3 }, { "littlemac", 0x164, 3 },   // (Little Mac's own rules: sm4sh_msc_sys_s4m.c)
    { "peach", 0x15D, 0 },
    { "lucario", 0x15E, 3 },   // (Double Team, S4-27: its hit status is the Split, 0x15E; the window is the same flag 0x0E, motion frames 4 .. 39)
    { "miiswordsman", 0x16B, 3 },   // (Blade Counter, the default down special: its hit status SpecialLw1Hit 0x16B, the window flag 0x0E; mii_sw_lw_ctr2 396, claim sm4sh.mii.blade-counter)
    { "kamui", 0x164, 3 },     // (Counter Surge: the window is flag 0x0E, frames 6 .. 24 of its script; the hit status SpecialLwHit, claim sm4sh.kamui.counter)
    { "ike", 0x162, 3 },       // (Ike's Counter: the hit status 0x162, the swords' stop and hit-back; sp_ike_lw_jab, claim sm4sh.counter.ike-palutena)
    { "palutena", 0x161, 3 },  // (Palutena's Counter: the hit status 0x161; sp_palutena_lw_jab, the same claim)
    { "gekkouga", 0x160, 3 },  // (Substitute: the window is flag 0x0E; the hit status 0x160, the log's 0x161 attack; sp_gekkouga_lw_jab, claim sm4sh.gekkouga.substitute)
    { "shulk", 0x15B, 3 },     // (Vision: the window is flag 0x0E from frame 6 for his instance float 0x32's frames; the hit status 0x15B, claim sm4sh.shulk.vision)
};

// Shulk's Vision window is his instance float 0x32 (frames): its main turns the window flag off once the motion frame passes the frame it
// opened + float 0x32 (shulk.mscsb script_2281), and each use shrinks it (script_2282: x column 11, 0.66, at least column 10, 5). The game's
// code starts it at his down special row's column 9 (35: sp_shulk_lw_jab 396 `17: 0 32 -> 35`); unset, it read 0 and the window closed on
// the tick it opened, so Vision took no hit (the 2026-12-28 playtest; claim sm4sh.shulk.vision). What brings it back over time is the game's
// code, not recorded (divergence sm4sh.shulk.vision-regrow).
#define S4L_VISION_GROUP 15u
#define S4L_VISION_LEN_COL 9u
void sm4sh_counter_init(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || strcmp(sm4sh_char(w, e)->base.name, "shulk")) return;
    Sm4shExt *x = sm4sh_ext(e);
    for (u32 i = 8; i-- > 0;)
        if (x->mw.ifloat_id[i] == 0 || x->mw.ifloat_id[i] == 0x32u + 1u) {
            x->mw.ifloat_id[i] = 0x32u + 1u;
            x->mw.ifloat[i] = sm4sh_vl(w, e, sm4sh_char(w, e), S4L_VISION_GROUP, S4L_VISION_LEN_COL);
            return;
        }
}

// Shulk's Vision takes the attack as Corrin's Counter Surge does: no stop of his own (the hit status starts at once), the attacker stopping
// for its hit's hitlag (sp_shulk_lw_jab: Fox's jab, 5 from 400), no shield event in the probe's log; his counter attack hits for its box's own
// damage (10 x 1.05 = 10.5 at 444; his row's columns 16 .. 18, 1.3, 8, 50, are not what the hit dealt: claim sm4sh.shulk.vision)
bool sm4sh_counter_shulk(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, e)->base.name, "shulk");
}

// The Vision's slow on its attacker (sp_shulk_lw_jab: Fox's jab, after its 5-tick stop, steps a quarter frame a tick from 405 to 443, and
// runs whole again from the counter attack's hit at 444): the game's code, not the MSC (shulk.mscsb's Vision statuses call no slow), so
// the rule is the recording's: the divisor is his row's column 13 (4), and it lasts while Shulk is in the Vision's statuses (0x15B .. 0x15D)
// until his hit lands on it (claim sm4sh.shulk.vision-slow; the game's effects on the slowed fighter, 0x0100008D / 0x0100008F, are not asked).
// The slowed fighter is kept in an engine-own instance int (its entity index + 1).
#define S4L_VISION_SLOW_COL 13u
#define S4L_VISION_TARGET 0x10FF0010u
#define S4L_VISION_FIRST 0x15B
#define S4L_VISION_LAST 0x15D
static SmSlow *vision_slow_of(World *w, Entity *t)
{
    (void)w;
    if (t->kind != SM_KIND_FIGHTER) return NULL;
    return t->game == SM_GAME_SM4SH ? &sm4sh_ext(t)->slow : &t->fighter.xslow;
}

void sm4sh_counter_vision_slow(World *w, Entity *e, Entity *atk, bool foreign, s32 stop)
{
    (void)foreign;
    if (!atk || atk->kind != SM_KIND_FIGHTER) return;   // (a weapon's owner is not slowed: not recorded)
    SmSlow *sl = vision_slow_of(w, atk);
    if (!sl) return;
    u8 mag = (u8)sm4sh_vl(w, e, sm4sh_char(w, e), S4L_VISION_GROUP, S4L_VISION_SLOW_COL);
    sm_slow_set(sl, mag, stop + 600);   // (ended by sm4sh_counter_tick / _vision_hit, the 600 only a bound)
    sm4sh_work_int_set(w, e, S4L_VISION_TARGET, entity_index(w, atk) + 1);
}

static void vision_end(World *w, Entity *e)
{
    s32 t = sm4sh_work_int(w, e, S4L_VISION_TARGET) - 1;
    sm4sh_work_int_set(w, e, S4L_VISION_TARGET, 0);
    if (t < 0 || t >= w->nentities) return;
    SmSlow *sl = vision_slow_of(w, &w->entities[t]);
    if (sl) sm_slow_set(sl, 0, 0);
}

void sm4sh_counter_vision_hit(World *w, const Entity *atk, Entity *vic)
{
    if (!atk || !sm4sh_counter_shulk(w, atk) || sm4sh_work_int(w, (Entity *)atk, S4L_VISION_TARGET) != entity_index(w, vic) + 1) return;
    vision_end(w, (Entity *)atk);
}

void sm4sh_counter_tick(World *w, Entity *e)
{
    if (!sm4sh_counter_shulk(w, e) || !sm4sh_work_int(w, e, S4L_VISION_TARGET)) return;
    const s32 st = (s32)sm4sh_cext(e)->status;
    if (st < S4L_VISION_FIRST || st > S4L_VISION_LAST) vision_end(w, e);
}

// Greninja's Substitute as well: no stop of his own (his hit status 0x160 counts its 35 frames from the contact, 0x161 at 435), the
// attacker stopped for his row's column 26 (22: Fox 400 .. 421 in sp_gekkouga_lw_jab), the attack for its box's own damage (11 x 1.05);
// claim sm4sh.gekkouga.substitute
#define S4L_GEKKOUGA_STOP_COL 26u
s32 sm4sh_counter_gekkouga_stop(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || strcmp(sm4sh_char(w, e)->base.name, "gekkouga")) return -1;
    return (s32)sm4sh_vl(w, e, sm4sh_char(w, e), 15u, S4L_GEKKOUGA_STOP_COL);
}

// The attacker's place at the contact, kept in the status floats 0x1000008 .. 0x100000A, the game's code (the MSC never writes them): the
// attack status 0x161 reads them 35 frames later to put Greninja 30 in front of or behind where the attacker stood (sp_gekkouga_lw_jab 435:
// Fox's 56.86 / 0.01 / 0.2 of tick 400; claim sm4sh.gekkouga.substitute). Read as 0, he went to the stage's middle.
void sm4sh_counter_from(World *w, Entity *e, Vec3 p)
{
    if (sm4sh_counter_gekkouga_stop(w, e) < 0) return;
    Sm4shExt *x = sm4sh_ext(e);
    x->mw.sf_hi[0] = p.x, x->mw.sf_hi[1] = p.y, x->mw.sf_hi[2] = p.z;
}

bool sm4sh_counter_kamui(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH && !strcmp(sm4sh_char(w, e)->base.name, "kamui");
}

s32 sm4sh_counter_special(const World *w, const Entity *e)
{
    const char *nm = sm4sh_char(w, e)->base.name;
    for (u32 i = 0; i < sizeof kCounter / sizeof *kCounter; i++)
        if (!strcmp(kCounter[i].fighter, nm)) return kCounter[i].special;
    return 3;
}

s32 sm4sh_counter_status(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return -1;
    const char *nm = sm4sh_char(w, e)->base.name;
    for (u32 i = 0; i < sizeof kCounter / sizeof *kCounter; i++)
        if (!strcmp(kCounter[i].fighter, nm)) return kCounter[i].hit;
    return -1;
}

// The counter is up this tick: the fighter is in its SpecialLw status with the window flag on.
bool sm4sh_counter_ready(World *w, Entity *e)
{
    if (sm4sh_counter_status(w, e) < 0) return false;
    const Sm4shChar *ch = sm4sh_char(w, e);
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->status != ch->msc_first + sm4sh_counter_special(w, e) || !sm4sh_msc_approx(w, e)) return false;
    // Peach's Toad: the window is its motion script's SHIELD_ON (frame 9) to Shield_Off2 (frame 34), which the sim's script does not
    // run: the probe's shield is up on motion frames 9 .. 33 (sp_peach_n_miss, 399 .. 423; claim sm4sh.peach.toad-window)
    if (!strcmp(ch->base.name, "peach")) return x->frame >= 9.0F && x->frame < 34.0F;
    // (the Swordfighter's other down specials raise the same flag, Reversal Slash's reflect window (frames 11 .. 22): no counter; mii_sw_lw2_laser)
    if (!strcmp(ch->base.name, "miiswordsman") && x->mw.variant != 0) return false;
    return sm4sh_work_flag(w, e, S4L_COUNTER_FLAG);
}

// The damage a counter-hit status's hitboxes get: what the counter computed (-1: not in one).
f32 sm4sh_counter_damage(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    s32 hs = sm4sh_counter_status(w, e);
    return hs >= 0 && x->status == hs && x->mw.counter_dmg > 0.0F ? x->mw.counter_dmg : -1.0F;
}

// The counter takes an attack: the stop for both, the counter-hit status, its first main at once.
s32 sm4sh_counter_enter(World *w, Entity *e, f32 dealt, f32 from_x)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 n = sm4sh_work_int(w, e, S4L_COUNTER_HITLAG_COL);
    if (!strcmp(sm4sh_char(w, e)->base.name, "littlemac")) n = SM4SH_S4M_MAC_COUNTER_STOP;   // (a short stop: sm4sh_msc_sys_s4m.c)
    // the counter hits back for the damage taken x the row's column 3 (1.2), at least column 6 (8) and at most column 7
    // (50), whatever its script says (Roy's script 9 became 8; the hitbox list shows 8); claim sm4sh.counter.damage
    f32 d = dealt * sm4sh_work_float(w, e, 0x08000003u), lo = sm4sh_work_float(w, e, 0x08000006u), hi = sm4sh_work_float(w, e, 0x08000007u);
    // Corrin: no stop of her own (the hit status starts at once, the attacker stops for its hit's hitlag), the bounds in columns 10 / 11
    // of her row (10, 50; columns 6 / 7 are 0.01 / 0.1): sp_kamui_lw_hit, Fox's 14.7 hit back for 17.64 (claim sm4sh.kamui.counter)
    if (sm4sh_counter_kamui(w, e)) n = 0, lo = sm4sh_work_float(w, e, 0x0800000Au), hi = sm4sh_work_float(w, e, 0x0800000Bu);
    if (sm4sh_counter_shulk(w, e) || sm4sh_counter_gekkouga_stop(w, e) >= 0) n = 0;
    // the Mii Swordfighter's Blade Counter: its row (vl group 15) has the stop in column 4 (16), the least in column 5 (8), the most in column 7 (50):
    // mii_sw_lw_ctr2, Fox's 2.1 jab hit back for 8.4 (8 x 1.05) at 416 after a 16-tick stop from 396 (claim sm4sh.mii.blade-counter)
    if (!strcmp(sm4sh_char(w, e)->base.name, "miiswordsman"))
        n = (s32)sm4sh_work_float(w, e, 0x08000004u), lo = sm4sh_work_float(w, e, 0x08000005u), hi = sm4sh_work_float(w, e, 0x08000007u);
    // Palutena's Counter: her row (vl group 15) has two more columns in front, the multiplier in column 5 (1.2; column 6 1.3), the stop in 7 (16),
    // the least in 8 (10), the most in 9 (50): sp_palutena_lw_jab, Fox's 2.1 jab hit back for 10.5 (10 x 1.05) after a 16-tick stop from 400
    // (claim sm4sh.counter.ike-palutena; which of 1.2 / 1.3 multiplies is not told by a hit under the least)
    if (!strcmp(sm4sh_char(w, e)->base.name, "palutena"))
        n = (s32)sm4sh_work_float(w, e, 0x08000007u), d = dealt * sm4sh_work_float(w, e, 0x08000005u), lo = sm4sh_work_float(w, e, 0x08000008u),
        hi = sm4sh_work_float(w, e, 0x08000009u);
    if (d < lo) d = lo;
    if (hi > 0.0F && d > hi) d = hi;
    x->mw.counter_dmg = (!strcmp(sm4sh_char(w, e)->base.name, "littlemac") || !strcmp(sm4sh_char(w, e)->base.name, "peach") || sm4sh_counter_shulk(w, e) || sm4sh_counter_gekkouga_stop(w, e) >= 0) ? 0.0F : d;   // (Little Mac and Peach hit back for their hitbox's own damage)
    sm4sh_change_status(w, e, sm4sh_counter_status(w, e));
    // Corrin's hit status picks SpecialLwHit or its Turn twin by whether status float 7 (the side the attack came from) differs from her
    // facing (kamui.mscsb script_2351 / 2352; sp_kamui_lw_hit: Fox 0.5 in front, no turn)
    if (sm4sh_counter_kamui(w, e)) x->sf[7] = from_x < e->posture.pos.x ? -1.0F : from_x > e->posture.pos.x ? 1.0F : (f32)e->posture.facing;
    x->stop_victim = n;
    x->motion_changed = 0;
    for (int depth = 0; depth < 4; depth++) {
        s32 before = x->status;
        bool changed = false;
        sm4sh_status_main(w, e);
        if (x->next_status >= 0) {
            s32 s = x->next_status;
            x->next_status = -1;
            sm4sh_change_status(w, e, s);
            changed = true;
        }
        if (x->status == before && !(changed && sm4sh_msc_status(w, e, x->status))) break;
    }
    e->hit.shield.active = 1;   // (the probe still shows it up on the tick the counter takes the attack)
    return n;
}
