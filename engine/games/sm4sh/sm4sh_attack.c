// sm4sh_attack.c — the statuses a fighter acts in during the hit aspect: the jab (Attack), the forward
// smash (AttackS4Start / AttackS4), guard (GuardOn, Guard, GuardOff), the spot dodge (Escape), the grab
// and the throw (Catch, CatchPull, CatchWait, Throw), and the ground group's checks that enter them.
// Their structure is the MSC's status scripts (Mario's 1.1.7 mario.mscsb, `// ref: msc script_N`; the
// status tables in scripts 112-119), their timings checked against the probe's traces.
#include <stdio.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_motion.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm4sh_sound.h"
#include "sm4sh_weapon.h"

static f32 cp(World *w, Entity *e, u32 k) { return sm4sh_cp(w, e, k); }

enum {
    CP_ESCAPE_STICK_Y = 43,       // "Spotdodge Sensitivity" -0.7
    CP_ESCAPE_FLICK_Y = 44,       // "Spotdodge Input Window" 4
    CP_SHIELD_HP = 194, CP_SHIELD_MIN_SIZE = 195, CP_SHIELD_MIN_HOLD = 196, CP_SHIELD_DEC = 199, CP_SHIELD_REGEN = 200,
    CP_SHIELD_SIZE_MUL = 211,
};

// Status flags the attack scripts set (0x21000000 | bit).
enum { AF_START_SMASH_HOLD = 0x1B };

#define PASSIVE_XLU_FRAMES 20.0F   // the tech's and the tech roll's intangible frames (recordings nrm_kd_d_tech*, mech_tech_roll_l / _r)
#define HOLD_BASE 89.0F          // ticks at 0 percent (claim sm4sh.catch.hold-time)
#define HOLD_PER_PERCENT 1.7F
#define HOLD_MASH_STICK 8        // ticks a held fighter's new stick direction takes off the hold (claim sm4sh.catch.hold-mash)
#define HOLD_MASH_BUTTON 13      // ... and a new button press (12.5 < it <= 15.75: nrm_hold_mario_fox_mashb and sp_donkey_cargo_mash, claim sm4sh.catch.hold-mash)
static void request(Entity *e, s32 s) { sm4sh_ext(e)->next_status = s; }

// CancelModule: the motion reached its vl cancel frame (0 = none).
static bool cancel_enabled(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    return m && m->cancel_frame > 0 && x->frame >= (f32)m->cancel_frame;
}

// CancelModule as the MSC's sys 0x23 selector 0x2713 answers it in a status's main (sm4sh_msc_sys.c enable_cancel): the frame about to be
// shown reaches the motion's cancel frame (vl 2), not on the status's first main
static bool cancel_main(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->status_age == 0) return false;
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    return m && m->cancel_frame > 0 && x->frame + 1.0F >= (f32)m->cancel_frame;
}

// --- the ground attack group (ref: msc script_42 catch, 43 attacks, 44 escape, 45 guard) --------------------
// On the command flags ControlModule makes (sm4sh_game.c): the catch (0x20000000), the forward smash
// (0x10) and the neutral attack (0x1), the spot dodge (0x1000000), the guard (the button held).
// Whether the fighter has an animation for a motion kind. The attack statuses play the common kinds
// (Attack11, AttackS4S, Catch); a fighter whose move is another kind (Meta Knight's jab is Attack100, started as its own status,
// Ryu's Attack11 his own light/strong kinds) doesn't enter the status, instead of standing in a motion
// that never ends. Mario and Fox have every one.
static bool has_motion(World *w, Entity *e, s32 kind)
{
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, kind);
    return m && m->clip;
}

// --- light and strong normals (Ryu; claims sm4sh.ryu.*) ------------------------------------------------------------
// Ryu's jab and tilts have no motion of the common kinds (Attack11, AttackS3, AttackHi3, AttackLw3): each is a
// pair of his own, a light (w) and a strong (s) one (kinds 0x213 .. 0x21A). His MSC starts the status and
// registers the pair with a native (sys 0x21 selector 0x3EB: strong, weak; scripts 2270, 2278, 2283); the
// light one is what a tap plays and the strong one what a held button plays. The native itself is not read;
// the rule is Ultimate's (research/ultimate/status_interpreter.md 62a: the status starts in the strong motion,
// the first tick with the button up changes to the light one, the button still down after a number of ticks
// commits the strong one), the tick count unmeasured (claim sm4sh.ryu.hold-window).
typedef struct Sm4shSplit { s32 base, weak, strong; } Sm4shSplit;
static const Sm4shSplit kRyuSplit[] = {
    { S4M_ATTACK11, 0x213, 0x214 }, { S4M_ATTACK_S3, 0x215, 0x216 }, { S4M_ATTACK_HI3, 0x217, 0x218 }, { S4M_ATTACK_LW3, 0x219, 0x21A },
};
#define S4_SPLIT_HOLD_TICKS 6   // the ticks the button stays down for the strong version (claim sm4sh.ryu.hold-window: up after 5 ticks is light, 6 strong)

// The pair standing in for the common motion `base`, if the fighter has no motion of that kind but both of its own.
static const Sm4shSplit *split_of(World *w, Entity *e, s32 base)
{
    if (has_motion(w, e, base) || strcmp(sm4sh_char(w, e)->base.name, "ryu")) return NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kRyuSplit); i++)
        if (kRyuSplit[i].base == base && has_motion(w, e, kRyuSplit[i].weak) && has_motion(w, e, kRyuSplit[i].strong)) return &kRyuSplit[i];
    return NULL;
}

// Whether the fighter can start the normal of the common motion `base` (its own, or its light / strong pair).
static bool has_normal(World *w, Entity *e, s32 base) { return has_motion(w, e, base) || split_of(w, e, base) != NULL; }

// Status work of a split normal: sf[0] ticks the button has been down, sf[1] the choice (0 open, 1 light,
// 2 strong, 3 a later jab of the series), sf[4] the jab's number in the series (1 .. 3), sf[3] a press waiting.
static void ryu_split_begin(Sm4shExt *x) { x->sf[0] = x->sf[1] = x->sf[2] = x->sf[3] = 0.0F, x->sf[4] = 1.0F; }

// The status's base motion kind (its first jab / its tilt), or -1 for a status that is not a split normal.
static s32 split_base(s32 status)
{
    switch (status) {
    case S4ST_ATTACK: return S4M_ATTACK11;
    case S4ST_ATTACK_S3: return S4M_ATTACK_S3;
    case S4ST_ATTACK_HI3: return S4M_ATTACK_HI3;
    case S4ST_ATTACK_LW3: return S4M_ATTACK_LW3;
    default: return -1;
    }
}

// The per-tick hook of a split normal after the motion has stepped (Ultimate's order: the hook runs after the
// motion and the energies): the choice, then the jab series' next jab. True when the status is one.
static bool split_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 base = split_base(x->status);
    const Sm4shSplit *sp = base >= 0 ? split_of(w, e, base) : NULL;
    if (!sp) return false;
    if (x->sf[1] == 0.0F) {
        if (!(x->pad.button & 0x1)) {
            x->sf[1] = 1.0F;   // the button is up: the light version, from its first frame
            sm4sh_hit_clear_attacks(e);
            sm4sh_change_motion(w, e, sp->weak, 0.0F, 1.0F);
        } else if (++x->sf[0] >= (f32)S4_SPLIT_HOLD_TICKS) {
            x->sf[1] = 2.0F;   // held: the strong version stays
        }
    }
    if (x->status == S4ST_ATTACK) {
        // the jab series (ref: msc scripts 2268 / 2269 for Ryu): a press after the first one, the light jab's
        // window flag 0x25 (or 0x0D) opens the next jab; the second jab's window flag is 0x0D. A strong jab
        // sets no window, so it ends the series. Recorded (claim sm4sh.ryu.jab-series): a press is kept from the
        // first jab's start (also through its hitlag, sm4sh_attack_stop_tick), from the second jab's only once its
        // window flag is open; the next jab starts the tick after window and press have both been seen.
        s32 n = (s32)x->sf[4];
        bool window = n == 1 ? (x->sf[1] == 1.0F && (sm4sh_sflag(x, 0x25) || sm4sh_sflag(x, 0x0D))) : (n == 2 && sm4sh_sflag(x, 0x0D));
        s32 next = n == 1 ? S4M_ATTACK12 : S4M_ATTACK13;
        bool ready = x->sf[2] != 0.0F;   // (window and press both there on the tick before)
        if ((x->pad.trigger & 0x1) && x->sf[1] != 0.0F && (n == 1 || window)) x->sf[3] = 1.0F;   // (not the press that started the status)
        x->sf[2] = window && x->sf[3] != 0.0F ? 1.0F : 0.0F;
        if (ready && window && n < 3 && has_motion(w, e, next)) {
            sm4sh_hit_clear_attacks(e);
            x->attack_instance++;
            x->inflicted = 0;
            x->sflag = 0;
            x->sf[1] = 3.0F;
            x->sf[2] = x->sf[3] = 0.0F;
            x->sf[4] = (f32)(n + 1);
            sm4sh_change_motion(w, e, next, 0.0F, 1.0F);
            x->status_age = 0;   // (the next jab is a new use of the status in the game: its counter restarts, its previous state is Attack; recorded S4-18)
            x->prev_status = S4ST_ATTACK;
            return true;
        }
    }
    return true;
}

// A press of the attack button during hitlag counts for the jab series: the game's trigger buffer holds it through the
// stop (recorded: the second tap 5, 7 and 9 ticks after the first, inside the first jab's hitlag, makes the second jab
// when its window opens, as a press at 12 does; claim sm4sh.ryu.jab-series).
void sm4sh_attack_stop_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status == S4ST_ATTACK && x->sf[1] != 0.0F && x->sf[4] == 1.0F && (x->pad.trigger & 0x1) && split_of(w, e, S4M_ATTACK11)) x->sf[3] = 1.0F;
    // the rapid jab's count of presses and releases goes on through the stop (ref: msc script_268 in the main, which runs in hitlag: Fox's
    // rapid jab starts at Attack12's frame 5, nrm_hold_mario_fox_mashb 485, with two of its six edges inside the jab's hitlag)
    if (x->status == S4ST_ATTACK && !split_of(w, e, S4M_ATTACK11) && ((x->pad.trigger | x->pad.release) & 0x1)) x->sf[5] += 1.0F;
}

// --- the jab series and the rapid jab (every fighter but the split ones; claims sm4sh.attack.jab-series, sm4sh.attack.rapid-jab) ----------
// ref: msc script_262 / 263 (Attack's init), 264 (the next jab: 270), 265 / 266 (the press and hold checks), 267 (the main), 268 (the presses
// counted), 270 (a jab's start: ComboModule's count up, its motion), 336 .. 339 (Attack100). Read from Mario's mario.mscsb (the common scripts
// are the same in every fighter's file). The fighter's parameters: fighter_param 262 the series' kind (0: a held button restarts the first
// jab; 1: a held button goes on while the jab hits, else restarts it; 2: no restart), 263 the jabs in the series (1 .. 3), 264 the rapid jab,
// 86 the presses and releases that start it. The game scripts' status flags (0x21000000 | n) the series reads: 0x0D the next jab's window,
// 0x0E a later window, 0x11 the rapid jab's, 0x13 the held button's restart; the MSC's own: 0x10 a press seen, 0x12 the next jab asked,
// 0x19 the button let go in this jab, 0x1A the status asked again (the restart), 0x1D / 0x1E / 0x1F (the kinds' bookkeeping).
enum { FP_JAB_KIND = 262, FP_JAB_COUNT = 263, FP_JAB_RAPID = 264, FP_JAB_RAPID_PRESSES = 86, FP_S4_COUNT = 266 };
enum { JF_WINDOW = 0x0D, JF_WINDOW2 = 0x0E, JF_PRESSED = 0x10, JF_RAPID = 0x11, JF_NEXT = 0x12, JF_HOLD = 0x13, JF_LET_GO = 0x19, JF_AGAIN = 0x1A,
       JF_1D = 0x1D, JF_1E = 0x1E, JF_1F = 0x1F };
// Attack100's (ref: msc script_338 / 339): 0x15 the loop goes on, 0x16 the game script's loop point (Fox's Attack100: every 4 frames),
// 0x18 the first pass done, 0x10 a press or release since the last loop point.
enum { RF_GO_ON = 0x15, RF_POINT = 0x16, RF_17 = 0x17, RF_PASSED = 0x18 };
// Status work: sf[5] the presses and releases counted (the MSC's int 0x11000003), sf[6] Attack100's phase (int 0x11000007: 0 start,
// 1 loop, 2 end).

static s32 fpi(World *w, Entity *e, u32 k) { return (s32)sm4sh_fp(w, e, k); }

// A jab's start (ref: msc script_270): the status flags of the last jab go, the count goes up, the jab of that number plays from its start.
// The trigger buffer's attack press and release go too, so the press that started a jab does not ask for the next (the game's status start
// clears the buffer; claim sm4sh.input.triggers).
static void jab_next(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    static const u8 kClear[] = { JF_NEXT, JF_HOLD, JF_WINDOW, JF_WINDOW2, JF_PRESSED, JF_LET_GO, JF_AGAIN, JF_RAPID, JF_1E, JF_1F };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kClear); i++) sm4sh_sflag_set(x, kClear[i], false);
    x->mw.trig[0] = x->mw.trig[5] = 0;
    if (x->combo < 255) x->combo++;
    s32 kind = x->combo == 2 ? S4M_ATTACK12 : x->combo == 3 ? S4M_ATTACK13 : S4M_ATTACK11;
    if (!has_motion(w, e, kind)) kind = S4M_ATTACK11;
    sm4sh_hit_clear_attacks(e);
    x->inflicted = 0;
    sm4sh_change_motion(w, e, kind, 0.0F, 1.0F);
}

// Attack's init for a fighter without a split jab (ref: msc script_262, then 264 -> 270 on the status's first frame): the series starts
// over once it has run its length.
static void jab_begin(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 n = fpi(w, e, FP_JAB_COUNT);
    if (x->combo >= (n > 0 ? n : 1)) x->combo = 0;
    x->sf[5] = 0.0F;
    jab_next(w, e);
}

// Attack's main for a fighter without a split jab, after the motion stepped (ref: msc scripts 264, 265 / 266, 267, 268). The next jab asked
// on one tick starts on the next (nrm_mario_pumN: the press at Attack11's frame 2, its window at frame 6 on tick 536, Attack12 from 537).
static void jab_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const s32 n = fpi(w, e, FP_JAB_COUNT), kind = fpi(w, e, FP_JAB_KIND);
    // (a jab whose hold fired Bayonetta's guns: the held button asks nothing more, sp_bayonetta_jab_hold_near 488 .. 525; sm4sh_guns.c)
    const bool held = (x->pad.button & 0x1) != 0 && !sm4sh_guns_used(e), edge = ((x->pad.trigger | x->pad.release) & 0x1) != 0;
    const bool buffered = x->mw.trig[0] != 0;   // (the trigger buffer's attack press: the MSC's G38 & 1)
    // 264: the next jab, asked on an earlier tick
    if (x->combo < n && sm4sh_sflag(x, JF_NEXT)) {
        jab_next(w, e);
        // (the game changes the motion before the tick's motion update: the new jab's first frame moves nothing, energy 0 reads 0 then,
        // jab_fox_rapid 395)
        x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
        x->attack_instance++;   // (the status frame runs on: 12 at Attack12's first frame, jab_mario_mash 402)
        return;
    }
    // 265 / 266: what the button asks
    if (kind == 0) {
        if (held && sm4sh_sflag(x, JF_HOLD)) sm4sh_sflag_set(x, JF_AGAIN, true), sm4sh_sflag_set(x, JF_1E, true);
        if (buffered) sm4sh_sflag_set(x, JF_PRESSED, true);
    } else {
        if (buffered) sm4sh_sflag_set(x, JF_PRESSED, true);
        if (buffered && sm4sh_sflag(x, JF_WINDOW)) sm4sh_sflag_set(x, JF_NEXT, true);
        if (held) {
            if (x->inflicted) {   // (AttackModule 0x2727: the jab has hit: a held button goes on with the series)
                if (sm4sh_sflag(x, JF_WINDOW)) sm4sh_sflag_set(x, JF_NEXT, true);
            } else {
                if (sm4sh_sflag(x, JF_HOLD) && !sm4sh_sflag(x, JF_LET_GO)) {
                    sm4sh_sflag_set(x, JF_AGAIN, true), sm4sh_sflag_set(x, JF_1E, true);
                    x->combo = 0;
                }
                if (sm4sh_sflag(x, JF_WINDOW2)) {
                    sm4sh_sflag_set(x, JF_NEXT, true);
                    if (x->pad.trigger & 0x1) sm4sh_sflag_set(x, JF_1F, true);
                }
            }
        } else {
            sm4sh_sflag_set(x, JF_LET_GO, true);
        }
        if (sm4sh_sflag(x, JF_1D) && sm4sh_sflag(x, JF_NEXT) && x->combo == n) {
            sm4sh_sflag_set(x, JF_AGAIN, true);
            x->combo = 0;
            if (sm4sh_sflag(x, JF_WINDOW2) && !sm4sh_sflag(x, JF_1F)) sm4sh_sflag_set(x, JF_1E, true);
        }
    }
    // 267 / 268: the presses counted, the rapid jab, the restart, the end
    if (edge && x->status_frame > 0) x->sf[5] += 1.0F;   // (not the press that started the status: jab_fox_rapid has Attack12 at 400 with five)
    if (cancel_main(w, e) && sm4sh_group_ground(w, e)) return;   // (CancelModule from the motion's cancel frame: the ground group, script_39;
                                                                     // nrm_mario_pumN's dash out of Attack12 at its frame 23, 560)
    if (fpi(w, e, FP_JAB_RAPID) && e->situation == SM_GROUND && has_motion(w, e, S4M_ATTACK100)) {
        if (x->inflicted && sm4sh_sflag(x, JF_RAPID) && held && x->combo >= n && sm4sh_sflag(x, JF_WINDOW)) { request(e, S4ST_ATTACK_100); return; }
        // (term 0x53, on from the init; not after Bayonetta's gun hold: sp_bayonetta_jab3_hold's five edges end in Attack13's end, 532)
        if (sm4sh_sflag(x, JF_RAPID) && x->sf[5] >= (f32)fpi(w, e, FP_JAB_RAPID_PRESSES) && !sm4sh_guns_used(e)) { request(e, S4ST_ATTACK_100); return; }
    }
    if ((kind == 0 || kind == 1) && sm4sh_sflag(x, JF_AGAIN)) { request(e, S4ST_ATTACK); return; }
    if (x->motion_ended && x->next_status < 0) request(e, S4ST_WAIT);
}

// Attack100 (ref: msc script_336 pre, 337 init, 338 main, 339 the loop's check): Attack100Start, the loop (Attack100) while presses come
// between its loop points, AttackEnd, Wait.
static void rapid_begin(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_kinetic(w, e, S4KT_MOTION);
    x->attack_instance++;
    x->inflicted = 0;
    x->a100_hits = 0;   // (the rebound's count of contacts is this status's: sm4sh_damage.c resolve_attacker)
    if (has_motion(w, e, S4M_ATTACK100_START)) sm4sh_change_motion(w, e, S4M_ATTACK100_START, 0.0F, 1.0F);
    x->sf[6] = 0.0F;
}

// One run of the loop's check (ref: msc script_339, without its 0x21 minimum-count branch: claim sm4sh.attack.rapid-jab).
static void rapid_check(Sm4shExt *x)
{
    if ((x->pad.trigger | x->pad.release) & 0x1) sm4sh_sflag_set(x, JF_PRESSED, true);
    if (sm4sh_sflag(x, RF_PASSED)) {
        if (sm4sh_sflag(x, RF_POINT)) {
            sm4sh_sflag_set(x, RF_POINT, false);
            if (sm4sh_sflag(x, JF_PRESSED)) sm4sh_sflag_set(x, JF_PRESSED, false);
            else if (!(x->pad.button & 0x1)) sm4sh_sflag_set(x, RF_GO_ON, false);
        }
    } else if (x->motion_ended || x->motion_looped) {
        sm4sh_sflag_set(x, RF_PASSED, true);
    }
}

static void rapid_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (cancel_enabled(w, e) && sm4sh_group_ground(w, e)) return;
    if (x->sf[6] == 0.0F) {
        if (x->motion != S4M_ATTACK100_START || x->motion_ended) {
            sm4sh_sflag_set(x, RF_GO_ON, true), sm4sh_sflag_set(x, RF_POINT, false), sm4sh_sflag_set(x, RF_17, false);
            x->mw.script_lag = 1;   // (a motion the main sets runs its scripts a frame behind: the loop's first box on its frame 2, jab_fox_rapid 410)
            // (the loop keeps the speed the start's script set: Bayonetta's Attack100Start Set_Frame_Duration(0.5), and her Attack100 then steps 2
            // a tick, frames 0, 2, 4 at 446 .. 448 in sp_bayonetta_jab100, where ours stepped 1 and her fists' effects came at half the game's
            // rate; Tier 4 from that trace; claim sm4sh.attack.rapid-speed). Only hers: Kirby's start sets 0.6 too but his Attack100 runs at 1 from
            // its first tick (its script's frame-0 Set_Frame_Duration(1), which our lagged script would apply a tick late: jab_kirby_rapid 431)
            const f32 keep = x->frame_speed_next;
            sm4sh_change_motion(w, e, S4M_ATTACK100, 0.0F, 1.0F);
            if (!strcmp(sm4sh_char(w, e)->base.name, "bayonetta")) x->frame_speed = x->frame_speed_next = keep;
            x->sf[6] = 1.0F;
        }
        return;
    }
    if (x->sf[6] == 1.0F) {
        // (script_339 runs as the status's system line and again from its main (sys 0x30 1 reads 0): the wrap's tick marks the pass
        // (sys 0x12 selector 0xB) in the first run and the second takes the point a script raised in the same tick; jab_fox_rapid's
        // systrace 428, the sweep's kirby jab 466: Attack100End on the wrap's tick; claim sm4sh.attack.rapid-pass). Each run reads the
        // tick's press or release again, so one on a point's tick answers that point and still counts for the next (Meta Knight's
        // release at 472 keeps his loop past the wrap at 475 to its frame-8 point, snd_metaknight_jab_hit 484; claim sm4sh.attack.rapid-twice)
        rapid_check(x);
        rapid_check(x);
        if (!sm4sh_sflag(x, RF_GO_ON)) {
            x->mw.script_lag = 0;   // (but the finisher's box is on its frame 2 as its script says, jab_fox_rapid 479)
            if (has_motion(w, e, S4M_ATTACK_END)) sm4sh_change_motion(w, e, S4M_ATTACK_END, 0.0F, 1.0F);
            x->sf[6] = 2.0F;
        }
        return;
    }
    if ((x->motion_ended || !has_motion(w, e, S4M_ATTACK_END)) && e->situation == SM_GROUND) request(e, S4ST_WAIT);
}

// --- the taunts (frontend play: no trace presses the D-pad) ----------------------------------------------------
// D-pad up, side (left or right) and down: the button word's 0x400, 0x800 and 0x1000 (the probe's appeal
// bits, ADDRESSES.md). Each taunt's motion by the facing: AppealHiR / AppealHiL ... (a fighter with one
// animation for both sides plays it either way: sm4sh_motion.c). Structure as Ultimate's appeal status
// (claim sm4sh.status.appeal): the motion to its end, then Wait; its scripts make the sounds.
static s32 appeal_motion(World *w, Entity *e, u32 kind)
{
    static const s32 kR[3] = { S4M_APPEAL_HI_R, S4M_APPEAL_S_R, S4M_APPEAL_LW_R };
    if (kind < 1 || kind > 3) return -1;
    s32 r = kR[kind - 1], l = r + 1;
    s32 m = e->posture.facing < 0 && has_motion(w, e, l) ? l : r;
    return has_motion(w, e, m) ? m : -1;
}

static bool appeal_check(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    u32 t = x->pad.trigger;
    u32 kind = (t & 0x400) ? 1u : (t & 0x800) ? 2u : (t & 0x1000) ? 3u : 0u;
    if (!kind || appeal_motion(w, e, kind) < 0) return false;
    x->appeal = (u8)kind;
    request(e, S4ST_APPEAL);
    sm4sh_pad_clear_commands(e);
    return true;
}

static bool attack_group(World *w, Entity *e, bool guard);
bool sm4sh_ground_attack_group(World *w, Entity *e) { return attack_group(w, e, true); }

// The catch, the attacks (script_42, 43) and, with `guard`, the spot dodge, the guard and the taunts (44, 45).
static bool attack_group(World *w, Entity *e, bool guard)
{
    Sm4shExt *x = sm4sh_ext(e);
    const u32 c = x->pad.cmd;
    // an attack with an item in the hand throws it: the common item throw 0x8C, run from the fighter's file (Link's bomb: A at the end of his SpecialLw
    // throws it, sp_link_lw_throw_hit 441; claim sm4sh.link.bomb-throw)
    const u32 kAttacks = S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_HI4 | S4_CMD_ATTACK_LW4;
    // the item module (sm4sh_item.c; msc script_43, the ground attack group): A with the hand empty and an item in the pickup box picks it up
    // (ItemLightPickup 0x8A: the pickable count and 0x22); with a battering item the jab, the forward tilt and the forward smash swing it (0x92,
    // 0x93, 0x94: trait 4), the other attacks are the fighter's own; the grab button throws what the hand holds (the item throw 0x8C)
    if (sm4sh_item_table(w)) {
        const bool held = sm4sh_item_of(w, e) != NULL;
        if (!held && !sm4sh_item_held(w, e) && (c & S4_CMD_ATTACK_N) && sm4sh_item_pickable(w, e) && sm4sh_msc_own(w, e, S4ST_ITEM_LIGHT_PICKUP)) {
            request(e, S4ST_ITEM_LIGHT_PICKUP);
            sm4sh_pad_clear_commands(e);
            return true;
        }
        // (a heavy one: ItemHeavyPickup 0x8B, the selector 1 after 0: item_carrier_fox 1150 `3e: 1 -> 1`)
        if (!held && !sm4sh_item_held(w, e) && (c & S4_CMD_ATTACK_N) && sm4sh_item_pickable_heavy(w, e) && sm4sh_msc_own(w, e, S4ST_ITEM_HEAVY_PICKUP)) {
            request(e, S4ST_ITEM_HEAVY_PICKUP);
            sm4sh_pad_clear_commands(e);
            return true;
        }
        if (held && (c & S4_CMD_CATCH) && sm4sh_msc_own(w, e, S4ST_ITEM_THROW)) {
            request(e, S4ST_ITEM_THROW);   // (the commands stay: the throw reads the item commands for its direction)
            return true;
        }
        if (held && (sm4sh_item_traits(w, e) & S4IT_TRAIT_SWING)) {
            static const struct { u32 cmd; s32 status; } kSwing[] = {
                { S4_CMD_ATTACK_S4, S4ST_ITEM_SWING_S4_START }, { S4_CMD_ATTACK_S3, S4ST_ITEM_SWING_S3 }, { S4_CMD_ATTACK_N, S4ST_ITEM_SWING },
            };
            for (u32 i = 0; i < SM_ARRAY_COUNT(kSwing); i++)
                if ((c & kSwing[i].cmd) && sm4sh_msc_own(w, e, kSwing[i].status)) {
                    request(e, kSwing[i].status);
                    sm4sh_pad_clear_commands(e);
                    return true;
                }
            goto no_throw;   // (a battering item is not thrown by an attack)
        }
        // a gun: an attack fires it (ItemShoot 0x98, run from the fighter's file: A at item_raygun_fox 1190, ItemModule 5 2 -> 1; the forward smash's
        // input too, into the dash's fire 0x9D, item_raygun_miss 1320; the up and down smashes' Tier 4); the grab button throws it
        if (held && (sm4sh_item_traits(w, e) & S4IT_TRAIT_SHOOT) && (c & kAttacks) && sm4sh_msc_own(w, e, S4ST_ITEM_SHOOT)) {
            request(e, S4ST_ITEM_SHOOT);
            sm4sh_pad_clear_commands(e);
            return true;
        }
    }
    if ((c & kAttacks) && sm4sh_item_held(w, e) && sm4sh_msc_own(w, e, S4ST_ITEM_THROW)) {
        // (the commands stay: the status change reads the item commands again for the throw's direction, G29 = sp_link_lw_throw_hit 441 `35b4 e: a 2
        // -> 40280`, and 0 only after it)
        request(e, S4ST_ITEM_THROW);
        return true;
    }
no_throw:
    if ((c & S4_CMD_CATCH) && has_motion(w, e, S4M_CATCH)) { request(e, S4ST_CATCH); sm4sh_pad_clear_commands(e); return true; }
    if ((c & S4_CMD_ATTACK_S4) && has_motion(w, e, S4M_ATTACK_S4)) { request(e, S4ST_ATTACK_S4_START); sm4sh_pad_clear_commands(e); return true; }
    // the rest of the ground attacks (frontend play: no trace sets these commands)
    static const struct { u32 cmd; s32 status, motion; } kMore[] = {
        { S4_CMD_ATTACK_HI4, S4ST_ATTACK_HI4_START, S4M_ATTACK_HI4 }, { S4_CMD_ATTACK_LW4, S4ST_ATTACK_LW4_START, S4M_ATTACK_LW4 },
        { S4_CMD_ATTACK_S3, S4ST_ATTACK_S3, S4M_ATTACK_S3 }, { S4_CMD_ATTACK_HI3, S4ST_ATTACK_HI3, S4M_ATTACK_HI3 },
        { S4_CMD_ATTACK_LW3, S4ST_ATTACK_LW3, S4M_ATTACK_LW3 },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMore); i++)
        if ((c & kMore[i].cmd) && has_normal(w, e, kMore[i].motion)) {
            request(e, kMore[i].status);
            sm4sh_pad_clear_commands(e);
            return true;
        }
    // the jab: a fighter whose series kind is 3 starts the rapid jab at once (ref: msc script_43: term 0x53 and fighter_param 262 == 3 ->
    // status 0x26, else term 0x52 -> 0x25; Meta Knight is the only one, with no Attack11 and a series of 0; claim sm4sh.attack.rapid-direct)
    if ((c & S4_CMD_ATTACK_N) && fpi(w, e, FP_JAB_KIND) == 3 && has_motion(w, e, S4M_ATTACK100)) {
        request(e, S4ST_ATTACK_100);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    if ((c & S4_CMD_ATTACK_N) && has_normal(w, e, S4M_ATTACK11)) { request(e, S4ST_ATTACK); sm4sh_pad_clear_commands(e); return true; }
    if (!guard) return false;
    if ((x->pad.button & 0x8) && (c & S4_CMD_ESCAPE)) { request(e, S4ST_ESCAPE); sm4sh_pad_clear_commands(e); return true; }
    if (x->pad.button & 0x8) { request(e, S4ST_GUARD_ON); sm4sh_pad_clear_commands(e); return true; }
    if (appeal_check(w, e)) return true;
    return false;
}

// --- the shield -------------------------------------------------------------------------------------------------
// Its size (claim sm4sh.guard.size): the fighter's shield size S (fighter_param 45) x (0.15 + 1.05 x 0.85 x
// health / 50): Fox 1.44 + 0.171361 x health, to 1e-6 over the whole guard. The probe's size field is
// computed before the tick's drain (so it follows the health a tick late), again on a shield hit, and
// keeps its last value while the shield is down.
f32 sm4sh_shield_size(World *w, Entity *e, f32 health)
{
    // (Yoshi's egg: his guard statuses' own code sets the shield's scale to his shield size param every tick (yoshi.mscsb script_2338: sys 0x27 0x1A
    // with 0x300002D, 7.2), so it never shrinks with the health: gfx_yoshi_shield 380 .. 469, 7.2 from 49.87 down to 36.58; claim sm4sh.yoshi.guard-egg)
    if (sm4sh_msc_s4y_fighter(w, e)) return sm4sh_fp(w, e, SM4SH_FP_SHIELD_SIZE);
    f32 mn = cp(w, e, CP_SHIELD_MIN_SIZE), mx = cp(w, e, CP_SHIELD_HP);
    return sm4sh_fp(w, e, SM4SH_FP_SHIELD_SIZE) * (mn + cp(w, e, CP_SHIELD_SIZE_MUL) * (1.0F - mn) * health / mx);
}

// (and the shield break's statuses: the health stays at the break's 25 until Wait, mech_shield_break 753 .. 1323)
static bool guard_status(s32 s) { return s == S4ST_GUARD_ON || s == S4ST_GUARD || s == S4ST_GUARD_DAMAGE || (s >= S4ST_SHIELD_BREAK_FLY && s <= S4ST_FURAFURA_END); }

static void shield_up(World *w, Entity *e)
{
    Hits *h = &e->hit;
    h->shield.active = 1;
    // the collision sphere (radius) follows the health this tick; the traced size, a tick late
    h->shield.radius = sm4sh_shield_size(w, e, h->shield.health) * sm4sh_fp(w, e, SM4SH_FP_SIZE) * sm4sh_wide_hit_mul(w);   // (the wide rule: a bigger bubble for a wider body)
}

// Shield health outside the guard: recovery (claim sm4sh.guard.health: +0.08 a tick from the tick after
// the shield goes down). The guard's statuses end in their main, after this tick's recovery, so the first recovery off the
// guard is already the next tick's: GuardOff from 440 grows on 441 (hits_shield; mech_shield_drop 401, the shield break's Wait
// 1325; one tick later before S4-CLOUD2, within the comparison's tolerance).
void sm4sh_shield_recover(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Hits *h = &e->hit;
    if (guard_status(x->status)) return;
    f32 mx = cp(w, e, CP_SHIELD_HP);
    x->shield_off_frames++;
    if (h->shield.health < mx) {
        h->shield.health += cp(w, e, CP_SHIELD_REGEN);
        if (h->shield.health > mx) h->shield.health = mx;
    }
}

// The guard's drain (0.13 a tick while it's up, not in GuardDamage) and its size.
static void guard_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Hits *h = &e->hit;
    h->shield.size = sm4sh_shield_size(w, e, x->shield_prev);
    if (x->status != S4ST_GUARD_DAMAGE) h->shield.health -= cp(w, e, CP_SHIELD_DEC);
    x->shield_prev = h->shield.health;
    shield_up(w, e);
    if (x->guard_hold > 0) x->guard_hold--;   // the minimum hold frames (a WorkModule int: GuardOn's count goes on in Guard, mech_shield_drop 435)
}

// ref: msc script_399 / 405 (GuardOn / Guard main): release after the minimum hold -> GuardOff; the
// spot dodge; GuardOn's motion end -> Guard.
static bool guard_main_common(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if ((x->pad.button & 0x8) && (x->pad.cmd & S4_CMD_ESCAPE)) {
        request(e, S4ST_ESCAPE);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    // the rolls (frontend play; no trace flicks the stick sideways in a guard)
    if ((x->pad.button & 0x8) && (x->pad.cmd & (S4_CMD_ESCAPE_F | S4_CMD_ESCAPE_B))) {
        bool fwd = (x->pad.cmd & S4_CMD_ESCAPE_F) != 0;
        if (has_motion(w, e, fwd ? S4M_ESCAPE_F : S4M_ESCAPE_B)) {
            request(e, fwd ? S4ST_ESCAPE_F : S4ST_ESCAPE_B);
            sm4sh_pad_clear_commands(e);
            return true;
        }
    }
    // ref: msc script_403 (claim sm4sh.guard.oos): the grab (the catch command), the jumps of script_46 (the jump button, the stick
    // jump with tap jump on: JumpSquat, whose up smash and specials are the out-of-shield options), the drop through a platform (the
    // stick down past the pass flick, category 1's 0x200, on a floor one can drop through: script_34's sys 0x1A 0xD)
    if ((x->pad.cmd & S4_CMD_CATCH) && has_motion(w, e, S4M_CATCH)) {
        request(e, S4ST_CATCH);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    // (the up special pressed with the jump keeps its command through the jump's clear: B with the stick flicked up in a guard is the up special
    // out of the jump squat on the same tick, mech_oos_upb_direct 400, JumpSquat's main running on the change's tick)
    const u32 hi = x->pad.cmd & S4_CMD_SPECIAL_HI;
    const u8 hi_life = x->pad.life[19];
    if (sm4sh_group_jump(w, e)) {
        x->pad.cmd |= hi;
        if (hi) x->pad.life[19] = hi_life;
        return true;
    }
    if ((sm4sh_cmd_cat(x, 1) & 0x200u) && (e->coll.floor_flags & SM_SURF_PASS)) {
        request(e, S4ST_PASS);
        return true;
    }
    if (!(x->pad.button & 0x8) && x->guard_hold == 0) {
        request(e, S4ST_GUARD_OFF);
        return true;
    }
    // ref: msc script_402 / 407: the shield's health below 0 breaks it (ShieldBreakFly, 0x59; claim sm4sh.guard.break)
    if (e->hit.shield.health < 0.0F) {
        request(e, S4ST_SHIELD_BREAK_FLY);
        return true;
    }
    return false;
}

// ref: msc script_411 (GuardOff's main): from the motion's cancel frame the whole ground group (script_39); before it the specials
// (40), the grab (41) and the attacks (43), whose terms only a perfect shield enables (script_408: int var 0x11000005 > 0, sf[1] here),
// then the jumps (the buffered jump press, the stick jump: terms 0x2C / 0x2B, always on).
static bool guard_off_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (cancel_main(w, e)) return sm4sh_group_ground(w, e);
    if (x->sf[1] != 0.0F && (sm4sh_group_special_ground(w, e) || attack_group(w, e, false))) return true;
    return sm4sh_group_jump(w, e);
}

// --- the rest of the common moveset (frontend play) ---------------------------------------------------------
// Tilts, up/down smashes (with the charge hold the forward smash has), the dash attack, aerials and their
// landing lag, rolls and the air dodge, all on the common motion kinds and each fighter's own ACMD (the
// hitboxes come from its game scripts as the traced moves' do). Their structure follows the traced
// ones and Ultimate's statuses; none of it is trace-checked (claim sm4sh.status.more-moves).

#define S4_SMASH_HOLD_MAX 60.0F   // frames a smash charges at most (the game's 60; claim sm4sh.status.more-moves)

static void attack_begin(World *w, Entity *e, s32 motion)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_kinetic(w, e, S4KT_MOTION);
    x->attack_instance++;
    x->inflicted = 0;
    sm4sh_change_motion(w, e, motion, 0.0F, 1.0F);
}

// The forward tilt's angle: up or down past common 50 / 51 when the fighter has that motion.
static s32 s3_motion(World *w, Entity *e)
{
    f32 sy = sm4sh_cext(e)->pad.stick[1];
    if (sy >= cp(w, e, 50) && has_motion(w, e, S4M_ATTACK_S3_HI)) return S4M_ATTACK_S3_HI;
    if (sy <= cp(w, e, 51) && has_motion(w, e, S4M_ATTACK_S3_LW)) return S4M_ATTACK_S3_LW;
    return S4M_ATTACK_S3;
}

// The aerial the stick picks (common 64 / 65 forward and back, the tilts' 52 / 53 up and down; the larger
// axis wins), falling back to the neutral one where the fighter has no motion of that kind.
static s32 air_kind(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    f32 sx = x->pad.stick[0] * (f32)e->posture.facing, sy = x->pad.stick[1];
    s32 k = 0;
    if (sm_absf(sy) > sm_absf(sx)) k = sy >= cp(w, e, 52) ? 3 : sy <= cp(w, e, 53) ? 4 : 0;
    else k = sx >= cp(w, e, 64) ? 1 : sx <= -cp(w, e, 65) ? 2 : 0;
    return has_motion(w, e, S4M_ATTACK_AIR_N + k) ? k : 0;
}

s32 sm4sh_air_kind(World *w, Entity *e)
{
    return air_kind(w, e);
}

// The air group's attack and dodge (sm4sh_status.c air_group, before the aerial jump): true when it
// changed the status.
bool sm4sh_air_attack_group(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    // an aerial with an item in the hand throws it, as on the ground: the common item throw 0x8C picks its air motion (Peach's turnip thrown forward and
    // down in a short hop, sp_peach_lw_item_air_fwd / _air_down 462)
    // (a battering match item is kept through the aerials; the grab button throws it: sm4sh_item.c)
    const bool swing = (sm4sh_item_traits(w, e) & S4IT_TRAIT_SWING) != 0;
    // the Z-drop: the grab button in the air lets the item go where the hand holds it, no speed, the fighter's status going on (Fox's jump,
    // item_sword_zdrop 1200; claim sm4sh.item.zdrop)
    if (sm4sh_item_of(w, e) && (x->pad.cmd & S4_CMD_CATCH)) {
        sm4sh_item_zdrop(w, e);
        sm4sh_pad_clear_commands(e);
        return false;
    }
    if (!swing && (x->pad.cmd & S4_CMD_ATTACK_AIR) && sm4sh_item_held(w, e) && sm4sh_msc_own(w, e, S4ST_ITEM_THROW)) {
        request(e, S4ST_ITEM_THROW);
        return true;
    }
    if ((x->pad.cmd & S4_CMD_ATTACK_AIR) && has_motion(w, e, S4M_ATTACK_AIR_N + air_kind(w, e))) {
        request(e, S4ST_ATTACK_AIR);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    // the air dodge: category 0's 0x400000, the guard press with the command life (msc script_55: G24 & 0x400000; a press three ticks before the
    // hitstun's cancel opens dodges then, mech_hsc_dodge_470 473; claim sm4sh.damage.fly-cancel)
    if ((sm4sh_cmd_cat(x, 0) & 0x400000u) && has_motion(w, e, S4M_ESCAPE_AIR)) {
        request(e, S4ST_ESCAPE_AIR);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    return false;
}

// Out of a dash or a run: the up smash on its command, any other attack the dash attack.
bool sm4sh_dash_attack_group(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const u32 c = x->pad.cmd;
    // a match item in the hand (sm4sh_item.c): the dash's attack swings a battering one (ItemSwingDash 0x97), throws another (ItemThrowDash
    // 0x8D); the grab button throws either; A with the hand empty over an item picks it up
    if (sm4sh_item_table(w)) {
        const bool held = sm4sh_item_of(w, e) != NULL;
        const u32 att = S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_LW4;
        if (held && (c & S4_CMD_CATCH) && sm4sh_msc_own(w, e, S4ST_ITEM_THROW_DASH)) {
            request(e, S4ST_ITEM_THROW_DASH);
            return true;
        }
        if (held && (c & att)) {
            s32 st = (sm4sh_item_traits(w, e) & S4IT_TRAIT_SWING) ? S4ST_ITEM_SWING_DASH : S4ST_ITEM_THROW_DASH;
            if (sm4sh_msc_own(w, e, st)) {
                request(e, st);
                if (st == S4ST_ITEM_SWING_DASH) sm4sh_pad_clear_commands(e);
                return true;
            }
        }
        if (!held && !sm4sh_item_held(w, e) && (c & S4_CMD_ATTACK_N) && sm4sh_item_pickable(w, e) && sm4sh_msc_own(w, e, S4ST_ITEM_LIGHT_PICKUP)) {
            request(e, S4ST_ITEM_LIGHT_PICKUP);
            sm4sh_pad_clear_commands(e);
            return true;
        }
    }
    // a fighter's own item in the hand (Link's and Toon Link's bombs, Peach's turnip): the dash's attack throws it as a match item, ItemThrowDash 0x8D
    // from his file (sp_link_lw_throw_dash 372: A in the run, ItemLightThrowDash, the bomb at 16 ahead and 10 up on its frame 3; playtest 2026-12-20:
    // Peach's dash attack threw her turnip, as the game does; S4P-G1)
    if (!sm4sh_item_of(w, e) && sm4sh_item_held(w, e) &&
        (c & (S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_LW4)) &&
        sm4sh_msc_own(w, e, S4ST_ITEM_THROW_DASH)) {
        request(e, S4ST_ITEM_THROW_DASH);
        return true;
    }
    // the dash grab (claim sm4sh.pikmin.dash-grab: Olimar's Z in a run; CatchDash, status 0x37, motion 0x73)
    if ((c & S4_CMD_CATCH) && has_motion(w, e, S4M_CATCH + 1)) {
        request(e, S4ST_CATCH_DASH);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    if ((c & S4_CMD_ATTACK_HI4) && has_motion(w, e, S4M_ATTACK_HI4)) {
        request(e, S4ST_ATTACK_HI4_START);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    if ((c & (S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_LW4)) &&
        has_motion(w, e, S4M_ATTACK_DASH)) {
        request(e, S4ST_ATTACK_DASH);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    return false;
}

// Crouching: the down tilt.
bool sm4sh_squat_attack_group(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if ((x->pad.cmd & (S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_N)) && has_normal(w, e, S4M_ATTACK_LW3)) {
        request(e, S4ST_ATTACK_LW3);
        sm4sh_pad_clear_commands(e);
        return true;
    }
    return false;
}

// A smash's charge: the motion holds (rate 0) while the attack button is held, up to the hold's limit.
// A smash's charge is a motion of its own in the game (0x62 / 0x64 / 0x67, playing the fighter's *Charge clip: the frame counts from 0
// and the end frame is the charge limit, claim sm4sh.smash.hold-motion); the sim keeps the start motion at rate 0, shows the hold
// motion in its trace (sm4sh_game.c trace_fighter, hold_motion) and poses the fighter by the Charge clip (sm4sh_skel.c).
static void smash_hold_enter(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_kinetic(w, e, S4KT_MOTION);
    x->rate = 0.0F;
    x->sf[0] = x->sf[1] = 0.0F;
    sm4sh_hold_sound(w, e, true);   // (the hold motion's sound script: the charge sound)
}

static s32 smash_of_hold(s32 hold)
{
    return hold == S4ST_ATTACK_S4_HOLD ? S4ST_ATTACK_S4 : hold == S4ST_ATTACK_HI4_HOLD ? S4ST_ATTACK_HI4 : S4ST_ATTACK_LW4;
}

// The floor tech out of the tumble keeps PASSIVE_LAUNCH_KEEP of the launch's damage energy, braking along the floor by the ground friction (kinetic 0x4D /
// 0x4E: mech_floor_captain_t452 453 (0, -6.427) -> (0, -0.643); _roll 453 .. 454 (-1.087, ..) -> -0.109 -> -0.049 -> 0; fitted, the native is not read;
// claim sm4sh.damage.floor-tech). Out of the air dodge's landing the energy is long spent.
#define PASSIVE_LAUNCH_KEEP 0.1F
static void passive_keep_launch(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const s32 p = x->prev_status;
    if (p != S4ST_DAMAGE_FLY && p != S4ST_DAMAGE_FLY_REFLECT_LR && p != S4ST_DAMAGE_FLY_REFLECT_U && p != S4ST_DAMAGE_FLY_REFLECT_D) return;
    Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
    en->speed[0] *= PASSIVE_LAUNCH_KEEP;
    en->speed[1] *= PASSIVE_LAUNCH_KEEP;
    en->brake[0] = sm4sh_fp(w, e, SM4SH_FP_GROUND_FRICTION);
    sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
}

static bool more_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (status) {
    case S4ST_ATTACK_S3: case S4ST_ATTACK_HI3: case S4ST_ATTACK_LW3: {
        s32 base = split_base(status);
        const Sm4shSplit *sp = split_of(w, e, base);
        if (sp) ryu_split_begin(x);   // (Ryu: the strong motion first; split_main picks)
        attack_begin(w, e, sp ? sp->strong : status == S4ST_ATTACK_S3 ? s3_motion(w, e) : base);
        // (out of the run's turn the tilt carries the turn's speed in the stop energy, braked by the ground friction: 1.0408, 0.9958 ..,
        // mech_turnrun_mario_z4 349; claim sm4sh.run.turn-run)
        if (x->prev_status == S4ST_TURN_RUN) sm4sh_change_kinetic(w, e, S4KT_RUN_STOP);
        return true;
    }
    case S4ST_ATTACK_DASH: attack_begin(w, e, S4M_ATTACK_DASH); return true;
    case S4ST_ATTACK_HI4_START: attack_begin(w, e, S4M_ATTACK_HI4); return true;
    case S4ST_ATTACK_LW4_START: attack_begin(w, e, S4M_ATTACK_LW4); return true;
    case S4ST_ATTACK_S4_HOLD: case S4ST_ATTACK_HI4_HOLD: case S4ST_ATTACK_LW4_HOLD: smash_hold_enter(w, e); return true;
    case S4ST_ATTACK_HI4: case S4ST_ATTACK_LW4:
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        x->rate = 1.0F;
        if (x->prev_status == S4ST_ATTACK_HI4_HOLD || x->prev_status == S4ST_ATTACK_LW4_HOLD) sm4sh_hold_sound(w, e, false);
        sm4sh_smash_flag(w, e);
        return true;
    case S4ST_ATTACK_AIR: {
        s32 k = air_kind(w, e);
        // ref: msc AttackAir's init line of Mewtwo, Ness and Lucas (Ness's script_357): out of the air jump's motion (0x1D / 0x1E), with instance flag
        // 0x2000004E off, the jump goes on as the second motion from its frame and the kinetic type is 0x50, else 0x13 (claim sm4sh.jump.aerial-inherit)
        const bool inherit = sm4sh_jump_aerial_motion(w, e) && (x->motion == S4M_JUMP_AERIAL_F || x->motion == S4M_JUMP_AERIAL_B) &&
                             !sm4sh_work_flag(w, e, 0x2000004Eu);
        const s32 jm = x->motion;
        const f32 jf = x->frame;
        sm4sh_change_kinetic(w, e, inherit ? 0x50 : S4KT_MOTION_FALL);
        if (inherit) x->motion2_kind = (s16)(jm + 1), x->motion2_frame = jf;
        x->attack_instance++;
        x->inflicted = 0;
        x->air_kind = (u8)k;
        sm4sh_sflag_set(x, S4_SF_0D, false);   // (init_settings clears the status flags: the script's ON_FLAG 0x2100000D window opens the landing lag)
        sm4sh_change_motion(w, e, S4M_ATTACK_AIR_N + k, 0.0F, 1.0F);
        return true;
    }
    case S4ST_LANDING_ATTACK_AIR: {
        // the landing lag of the aerial it came from: fighter_param 28..32 frames of LandingAir<N,F,B,Hi,Lw>
        s32 k = x->air_kind <= 4 ? x->air_kind : 0;
        // ref: msc (LandingAttackAir init): the motion's rate is its end over the param's frames x (1 + common 0xBE)
        f32 lag = sm4sh_fp(w, e, SM4SH_FP_LANDING_NAIR + (u32)k) * (1.0F + cp(w, e, SM4SH_CP_LANDING_AIR_ADD));
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, S4M_LANDING_AIR_N + k);
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        if (m && m->clip && lag > 0.0F) sm4sh_change_motion(w, e, S4M_LANDING_AIR_N + k, 0.0F, m->end / lag);
        else sm4sh_change_motion(w, e, S4M_LANDING_LIGHT, 0.0F, 1.0F);
        return true;
    }
    case S4ST_ESCAPE_F: case S4ST_ESCAPE_B:
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, status == S4ST_ESCAPE_F ? S4M_ESCAPE_F : S4M_ESCAPE_B, 0.0F, 1.0F);
        e->hit.shield.active = 0;
        x->shield_off_frames = 0;
        return true;
    case S4ST_PASSIVE:   // ref: msc script_1697 / 1698: the tech, motion 0xE9 (26 frames), intangible over the first 20
        x->hitstun = 0;   // (a tech in the tumble's hitstun ends it: mech_floor_captain_t452 453)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        passive_keep_launch(w, e);
        sm4sh_change_motion(w, e, S4M_PASSIVE, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    case S4ST_PASSIVE_FB:   // ref: msc script_1702: the tech roll, PassiveStandF with the stick along the facing (script_89: stick x x lr >= 0), else
                            // PassiveStandB; the motion's root motion moves it (claim sm4sh.damage.tech-roll)
        x->hitstun = 0;
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        passive_keep_launch(w, e);
        sm4sh_change_motion(w, e, x->pad.stick[0] * (f32)e->posture.facing >= 0.0F ? S4M_PASSIVE_STAND_F : S4M_PASSIVE_STAND_B, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    case S4ST_ESCAPE_AIR: {
        // the air dodge out of Mewtwo's, Ness's or Lucas's air jump keeps its rise as their aerial does: kinetic 0x50 with the jump as the second
        // motion (jump_aerial_ness_dodge 352 ..: 0x50, energy 2 0.221 then the jump's frame 8 on energy 0, as jump_aerial_ness_nair; claim
        // sm4sh.jump.aerial-inherit)
        const bool inherit = sm4sh_jump_aerial_motion(w, e) && (x->motion == S4M_JUMP_AERIAL_F || x->motion == S4M_JUMP_AERIAL_B) &&
                             !sm4sh_work_flag(w, e, 0x2000004Eu);
        const s32 jm = x->motion;
        const f32 jf = x->frame;
        sm4sh_change_kinetic(w, e, inherit ? 0x50 : S4KT_MOTION_FALL);
        sm4sh_change_motion(w, e, S4M_ESCAPE_AIR, 0.0F, 1.0F);
        if (inherit) x->motion2_kind = (s16)(jm + 1), x->motion2_frame = jf;
        return true;
    }
    case S4ST_APPEAL: {
        // ref: msc script_688 (the common Appeal init) calls the code hook sys21(0x81): Kirby's taunt discards the copied ability (SSBWiki, Inhale): the
        // copy flag 0x2000009A goes off, which Kirby's SpecialN pre (script_2351) reads (claim sm4sh.kirby.copy-discard).
        if (sm4sh_work_flag(w, e, 0x2000009Au)) {
            const char *kn = sm4sh_kind_name(sm4sh_char(w, e)->base.kind);
            if (kn && !strcmp(kn, "kirby")) {
                sm4sh_work_flag_set(w, e, 0x2000009Au, false);
                sm4sh_arti_copy_lose(w, e);   // (the hat goes, the star he lets go: sm4sh_art_inhale.c)
            }
        }
        s32 m = appeal_motion(w, e, x->appeal);
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, m >= 0 ? m : S4M_WAIT1, 0.0F, 1.0F);
        x->appeal = 0;
        return true;
    }
    default:
        return false;
    }
}

// The dodges' intangibility: the vl row's window, [start - 1, end - 1) in motion frames.
static void dodge_xlu(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    u8 xa = m ? m->xlu_start : 0, xb = m ? m->xlu_end : 0;
    f32 f = x->frame + x->rate;
    bool xlu = xa > 0 && f >= (f32)xa - 1.0F && f < (f32)xb - 1.0F;
    e->hit.body.state = (u8)(SM_HURT_NORMAL + (xlu ? 2 : 0));
}

static bool more_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (x->status) {
    case S4ST_ATTACK_S4_HOLD: case S4ST_ATTACK_HI4_HOLD: case S4ST_ATTACK_LW4_HOLD:
        x->rate = 0.0F;
        x->sf[0] += 1.0F;
        return true;
    case S4ST_ESCAPE_F: case S4ST_ESCAPE_B: case S4ST_ESCAPE_AIR: dodge_xlu(w, e); return true;
    case S4ST_ATTACK_S3: case S4ST_ATTACK_HI3: case S4ST_ATTACK_LW3: case S4ST_ATTACK_DASH: case S4ST_ATTACK_HI4_START:
    case S4ST_ATTACK_LW4_START: case S4ST_ATTACK_HI4: case S4ST_ATTACK_LW4: case S4ST_ATTACK_AIR: case S4ST_LANDING_ATTACK_AIR:
    case S4ST_APPEAL:
        return true;
    default:
        return false;
    }
}

static bool more_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    bool air = e->situation != SM_GROUND;
    if (!air && x->status != S4ST_ATTACK) split_main(w, e);   // (the tilts'; the jab's is in sm4sh_attack_main)
    switch (x->status) {
    case S4ST_ATTACK_S3: case S4ST_ATTACK_HI3: case S4ST_ATTACK_DASH: case S4ST_ATTACK_HI4: case S4ST_ATTACK_LW4:
        if (air) { request(e, S4ST_FALL); return true; }
        // the ground group from the motion's cancel frame (Sheik's dash attack squats at its frame 40, cancel frame 41, with the stick held down:
        // mech_crawl_sheik_dtilt 480; claim sm4sh.attack.cancel-frame)
        if (cancel_main(w, e) && sm4sh_group_ground(w, e)) return true;
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_APPEAL:   // the taunt: to its end, uninterrupted
        if (air) { request(e, S4ST_FALL); return true; }
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_ATTACK_LW3:
        if (air) { request(e, S4ST_FALL); return true; }
        if (cancel_main(w, e) && sm4sh_group_ground_lw3(w, e)) return true;   // (the cancel frame's ground group, as the other tilts', its squat and turn off)
        // ref: msc script_282: the motion's end -> SquatWait, whose main runs on the same tick and returns to standing (SquatRv) with the stick
        // neutral: Ryu's crouching kick (claim sm4sh.ryu.dtilt-end) and Roy's down tilt alike (mech_jabreset_dtilt 620: 0x15 with prev_state 0x12)
        if (x->motion_ended) request(e, S4ST_SQUAT_WAIT);
        return true;
    case S4ST_ATTACK_HI4_START: case S4ST_ATTACK_LW4_START: {
        // the script's START_SMASH_HOLD flag -> the charge while the button is held, else the smash
        if (air) { request(e, S4ST_FALL); return true; }
        bool hi = x->status == S4ST_ATTACK_HI4_START;
        if (sm4sh_sflag(x, AF_START_SMASH_HOLD))
            request(e, (x->pad.button & 0x1) ? (hi ? S4ST_ATTACK_HI4_HOLD : S4ST_ATTACK_LW4_HOLD) : (hi ? S4ST_ATTACK_HI4 : S4ST_ATTACK_LW4));
        else if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    }
    case S4ST_ATTACK_S4_HOLD: case S4ST_ATTACK_HI4_HOLD: case S4ST_ATTACK_LW4_HOLD:
        if (air) { request(e, S4ST_FALL); return true; }
        if (!(x->pad.button & 0x1) || x->sf[0] >= S4_SMASH_HOLD_MAX) {
            x->smash_charge = (u8)sm4sh_smash_hold_frame(x);
            request(e, smash_of_hold(x->status));
        }
        return true;
    case S4ST_ATTACK_AIR:
        // ref: msc script_318: landing with the aerial's flag 0x2100000D on (the game script's ON_FLAG .. OFF_FLAG window) is
        // LandingAttackAir with the aerial's lag, else the plain Landing (the auto-cancel; claim sm4sh.air.autocancel)
        if (!air) { request(e, sm4sh_sflag(x, S4_SF_0D) ? S4ST_LANDING_ATTACK_AIR : S4ST_LANDING); return true; }
        if (!sm4sh_sflag(x, S4_SF_DIVE) && ((x->en_on >> S4_KE_CONTROL) & 1)) {   // the fast fall goes on in an aerial
            f32 s[2];
            sm4sh_sum_speed(e, s);
            if (s[1] < 0.0F && x->pad.stick[1] <= cp(w, e, SM4SH_CP_DIVE_STICK_Y) &&
                (f32)x->pad.flick[1] < cp(w, e, SM4SH_CP_DIVE_FLICK))
                sm4sh_sflag_set(x, S4_SF_DIVE, true);
        }
        if (x->motion_ended) request(e, S4ST_FALL);
        // ref: msc script_318's last branch, script_314 -> script_50: the air group by the transition terms, which CancelModule opens at the motion's cancel frame (vl 2): the aerial
        // jump, another aerial, the air dodge and the specials from there on. Without it the aerial ran to its motion's end first (Cloud's forward air: cancel 54 of 80, the jump came
        // 26 frames late or, off the stage, never: the players' PT1231 note). pt1231_cloud_fair_jump 382 / _378 378 / _377 378: the game's JumpAerial; claim sm4sh.air.attack-air-cancel
        else if (cancel_main(w, e) && sm4sh_group_air(w, e)) return true;
        // ref: msc script_359 (Mewtwo's, Ness's, Lucas's AttackAir main): the second motion (the air jump's) at its end -> kinetic 0x13, its last
        // speed carried into gravity (jump_aerial_lucas_nair 402: -0.413, then -0.503 ..; claim sm4sh.jump.aerial-inherit)
        else if (x->kinetic_type == 0x50 && sm4sh_motion2_ended(w, e)) {
            x->motion2_kind = 0;
            sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        }
        return true;
    case S4ST_LANDING_ATTACK_AIR:
        if (air) { request(e, S4ST_FALL); return true; }
        // ref: msc script_535 (Mario's LandingAttackAir main): the ground group once the landing lag's own frames have passed (fighter_param
        // 28..32, not x 1.35 as the motion's length: Mario's neutral air's 10, the stick held forward walks out at the status's frame 10, the
        // motion at 22.2 of 30, mech_edge_mario_j356 .. j358; claim sm4sh.landing.air-actionable)
        if (x->status_frame >= sm4sh_fp(w, e, SM4SH_FP_LANDING_NAIR + (u32)(x->air_kind <= 4 ? x->air_kind : 0)) && sm4sh_group_ground(w, e)) return true;
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_ESCAPE_F: case S4ST_ESCAPE_B:   // (the forward roll's script turns it: Reverse_Direction; ref: msc script_372: the ground group from the cancel frame)
        // the glide toss: an attack in the roll's first frames with a match item in the hand throws it, the smash throw the roll's stick gives
        // (Fox's A at the roll's frame 2: ItemLightThrowF4 from the roll's place, item_sword_glide 1192; claim sm4sh.item.glide-toss)
        if (x->status_frame <= 2.0F && sm4sh_item_of(w, e) && (x->pad.cmd & (S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_HI4 | S4_CMD_ATTACK_LW4)) &&
            sm4sh_msc_own(w, e, S4ST_ITEM_THROW)) {
            request(e, S4ST_ITEM_THROW);
            return true;
        }
        if (cancel_main(w, e) && sm4sh_group_ground(w, e)) return true;
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_ESCAPE_AIR:
        // ref: msc script_379: on the floor within fighter_param_common 0x81 frames of the dodge's start, the tech (Passive); later the landing
        if (!air) {
            // (the counter of script_378 counts the tick it is read in; common 0x81 is 8: recordings nrm_kd_d_tech*, a press 4 ticks before the floor techs, 7 does not)
            // (msc script_379: the tech roll first, the stick past common 0x82 (0.2) either way at the landing: mech_tech_roll_l / _r 507)
            const bool tech = x->status_frame + 1 < (s32)cp(w, e, 0x81);
            request(e, !tech ? S4ST_LANDING : sm_absf(x->pad.stick[0]) >= cp(w, e, 0x82) ? S4ST_PASSIVE_FB : S4ST_PASSIVE);
            return true;
        }
        if (x->motion_ended) request(e, S4ST_FALL);
        // ref: msc script_387 (Mewtwo's, Ness's, Lucas's EscapeAir main, ness script_2273): the jump's second motion at its end -> kinetic 0x13, as
        // their aerial's (the dodge's game script turns it to 0 first unless the dodge began late in the jump: sm4sh_acmd_kinetic)
        else if (x->kinetic_type == 0x50 && sm4sh_motion2_ended(w, e)) {
            x->motion2_kind = 0;
            sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        }
        return true;
    default:
        return false;
    }
}

// --- dispatch ---------------------------------------------------------------------------------------------------

bool sm4sh_attack_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (more_enter(w, e, status)) return true;
    switch (status) {
    case S4ST_ATTACK:   // ref: msc script_244 (pre), 263 (main: the combo's motion, Attack11 first)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        x->attack_instance++;
        x->inflicted = 0;
        const Sm4shSplit *sp = split_of(w, e, S4M_ATTACK11);
        if (sp) {
            ryu_split_begin(x);
            sm4sh_change_motion(w, e, sp->strong, 0.0F, 1.0F);
        } else {
            jab_begin(w, e);
        }
        return true;
    case S4ST_ATTACK_100:   // ref: msc script_336 (pre: the motion's kinetic type), 337 (init)
        rapid_begin(w, e);
        return true;
    case S4ST_ATTACK_S4_START:   // ref: msc script_249 (pre), 344 (init: AttackS4 from its start)
        // The pre's status data (sys 0x18 selector 0x2713) carries attribute 0x210B2, whose 0x1000 is Ultimate's
        // FIGHTER_STATUS_ATTR_START_TURN: the smash starts facing the side its command's stick pointed when it was made, so the C-stick (or
        // the stick with A) pointed back turns the fighter and smashes that way (playtest 2026-12-08), and a buffered smash keeps that side
        // whatever the stick holds when it starts: the command's side, not the stick's (s4tc_back: the command back, the stick +0.05 at the
        // start, turns; s4tc_far: the command forward, the stick -0.9, does not; playtest 2026-12-20: Peach's second C-stick-left forward smash,
        // buffered, turned right on the stick's rest drift; claim sm4sh.attack.s4-start-turn)
        if ((f32)x->pad.s4_lr * (f32)e->posture.facing < 0.0F) e->posture.facing = -e->posture.facing;
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        // (out of the run's turn the smash carries the turn's speed in the stop energy, as the tilt: 1.2853, mech_turnrun_mario_smash 349; claim
        // sm4sh.run.turn-run-smash)
        if (x->prev_status == S4ST_TURN_RUN) sm4sh_change_kinetic(w, e, S4KT_RUN_STOP);
        x->smash_charge = 0;
        x->attack_instance++;
        x->inflicted = 0;
        // Peach's file runs its own init of the forward smash (script_2330: the common script_344, then instance int 0x83 = (int + 1) % 3),
        // which her AttackS4 game, expression, effect and sound scripts read for the weapon: 0 the frying pan, 1 the golf club, 2 the tennis
        // racket. From 0 at the start the first swing is the club (nrm_peach_x_fsmash3; the 2026-12-28 playtest's "always the frying pan";
        // claim sm4sh.peach.fsmash-cycle)
        if (!strcmp(sm4sh_char(w, e)->base.name, "peach"))
            sm4sh_work_int_set(w, e, 0x10000083u, (sm4sh_work_int(w, e, 0x10000083u) + 1) % 3);
        sm4sh_change_motion(w, e, S4M_ATTACK_S4, 0.0F, 1.0F);
        return true;
    case S4ST_ATTACK_S4:   // ref: msc script_252: the same motion goes on from the frame it reached
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        if (x->prev_status == S4ST_ATTACK_S4_HOLD) x->rate = 1.0F;   // out of the charge (frontend play)
        if (x->prev_status == S4ST_ATTACK_S4_HOLD) sm4sh_hold_sound(w, e, false);
        sm4sh_smash_flag(w, e);
        return true;
    case S4ST_GUARD_ON:   // ref: msc script_388 (pre), 450 (init: GuardOn; the minimum hold, common 196)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_GUARD_ON, 0.0F, 1.0F);
        x->guard_hold = (u8)(cp(w, e, CP_SHIELD_MIN_HOLD) + 2.0F);   // (msc script_399: common 196 + 2)
        if (sm4sh_msc_s4y_fighter(w, e)) x->guard_hold = (u8)cp(w, e, CP_SHIELD_MIN_HOLD);   // (Yoshi's own GuardOn, yoshi.mscsb script_2309: common 196 alone, 11; claim sm4sh.yoshi.guard-egg)
        x->guard_just = 0;
        x->shield_prev = e->hit.shield.health;
        guard_exec(w, e);   // the first tick drains already (the probe: 49.87 on GuardOn's first record)
        return true;
    case S4ST_GUARD:   // ref: msc script_389, 439: keeps the motion it comes from
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        // (but Yoshi's own Guard, yoshi.mscsb script_2312, starts the Guard motion (0x48) from its frame 0, out of GuardOn and out of GuardDamage alike:
        // gfx_yoshi_shield 386 and 409; claim sm4sh.yoshi.guard-egg)
        if (sm4sh_msc_s4y_fighter(w, e)) sm4sh_change_motion(w, e, S4M_GUARD, 0.0F, 1.0F);
        if (x->prev_status == S4ST_GUARD_ON) guard_exec(w, e);   // (the probe: two drains on the change's tick)
        // out of GuardDamage the change's tick drains once (its exec is GuardDamage's, which has none): 0.13 on Guard's first record
        // (hits_shield 400, sp_cloud_s_shield 559 / 576 / 602)
        else if (x->prev_status == S4ST_GUARD_DAMAGE) guard_exec(w, e);
        shield_up(w, e);
        return true;
    case S4ST_GUARD_OFF:   // ref: msc script_390: GuardOff; the shield goes down (408: after a perfect shield, the attacks' terms)
        x->sf[1] = x->guard_just > 0 ? 1.0F : 0.0F;
        x->guard_just = 0;
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_GUARD_OFF, 0.0F, 1.0F);
        e->hit.shield.active = 0;
        x->shield_off_frames = 0;
        return true;
    case S4ST_ESCAPE:   // ref: msc script_361 (pre), 385 (init: EscapeN)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_ESCAPE_N, 0.0F, 1.0F);
        e->hit.shield.active = 0;
        x->shield_off_frames = 0;
        x->pad.flick[1] = 254;
        return true;
    case S4ST_CATCH:   // ref: msc script_1032 (pre), 1034 (main: Catch; the script's grab boxes)
    case S4ST_CATCH_DASH: case S4ST_CATCH_TURN:   // (the dash grab and the pivot grab: the same status's other motions, 0x73 and 0x74)
        // (the pivot grab carries the turn's speed in the stop energy, braked by the ground friction: 1.46, 1.415 .., mech_turnrun_mario_z1 346)
        sm4sh_change_kinetic(w, e, status == S4ST_CATCH_TURN ? S4KT_RUN_STOP : S4KT_MOTION);
        x->catch_target = -1;
        x->sf[0] = -1.0F;
        // (the pivot grab out of the run's turn shows its motion's frame 1 on its first tick, ending at 45 of 46: mech_turnrun_mario_z1 346, 391)
        sm4sh_change_motion(w, e, status == S4ST_CATCH ? S4M_CATCH : status == S4ST_CATCH_DASH ? S4M_CATCH + 1 : S4M_CATCH + 2,
                            status == S4ST_CATCH_TURN && x->prev_status == S4ST_TURN_RUN ? 1.0F : 0.0F, 1.0F);
        return true;
    case S4ST_CATCH_PULL: case S4ST_CATCH_DASH_PULL:   // ref: msc script_1037: CatchWait's motion
        // (the dash grab's slide goes on in the stop energy, braked: tether_link_dash 378 .. 380, energy 3 0.726 -> 0.66 -> 0.60)
        sm4sh_change_kinetic(w, e, status == S4ST_CATCH_DASH_PULL ? S4KT_RUN_STOP : S4KT_MOTION);
        if (!sm4sh_tether_keep_motion(w, e)) sm4sh_change_motion(w, e, S4M_CATCH_WAIT, 0.0F, 1.0F);   // (Lucas's goes on with the grab's: sm4sh_tether.c)
        return true;
    case S4ST_CATCH_WAIT:   // ref: msc script_1059, 1060: CatchWait from its start
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        if (x->prev_status != S4ST_CATCH_ATTACK) {   // the hold's timer (native sys 0x12 selector 5): 89 ticks + 1.7 per percent of the victim
            x->hold_t = (s16)(1 + sm4sh_tether_pull_spent(e));   // (the first tick's own count: the timer runs ahead of the status's main; a tether's reel spent more)
            x->hold_limit = (s16)(HOLD_BASE + HOLD_PER_PERCENT * (x->catch_target >= 0 ? w->entities[x->catch_target].fighter.percent : 0.0F) + 0.001F);
        }
        sm4sh_change_motion(w, e, S4M_CATCH_WAIT, 0.0F, 1.0F);
        return true;
    case S4ST_CATCH_CUT:   // ref: msc script_1071 / 1073: the hold let go of, motion 0x77, the motion's end -> Wait (claim sm4sh.catch.hold-cut); kinetic type 47: no motion energy
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, S4M_CATCH_CUT, 0.0F, 1.0F);
        return true;
    case S4ST_CATCH_ATTACK:   // ref: msc script_1067: the pummel (motion 0x76; its game script's hitbox at frame 5, the flag 0x0D at 15; claim sm4sh.catch.pummel)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_sflag_set(x, S4_SF_0D, false);
        // (a pummel that follows a pummel directly is the same use of the move: Marth's mashed pummels all deal 2.1, Mario's, which pass
        // through CatchWait for a tick, are staled: 3.41, 2.99, 2.74)
        if (x->prev_status != S4ST_CATCH_ATTACK) x->attack_instance++;
        x->inflicted = 0;
        sm4sh_change_motion(w, e, S4M_CATCH_ATTACK, 0.0F, 1.0F);
        return true;
    case S4ST_THROW:   // ref: msc script_1080: the thrower is invincible while it holds
    case S4ST_THROW_KIRBY:   // ref: msc script_1135 (pre: the same kinetic, ground correct and invincibility), 1136 (main: work flag 0x1E000093 on)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        e->hit.body.state = SM_HURT_NORMAL + 1;
        x->throw_set = 0;
        x->attack_instance++;
        x->sf[0] = 0.0F;   // (ThrowKirby: 1 once the throw has left the ground, the work flag 0x1E000093 off)
        if (status == S4ST_THROW_KIRBY) sm4sh_energy_enable(e, S4_KE_ENV_WIND, false);   // ref: msc script_1136 (sys 0x10 (0xC, 5): energy_enabled 209, throw_kirby_u 415)
        return true;
    default:
        return false;
    }
}

bool sm4sh_attack_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (more_exec(w, e)) return true;
    switch (x->status) {
    case S4ST_GUARD_ON: case S4ST_GUARD: guard_exec(w, e); return true;
    case S4ST_ESCAPE: {
        // the vl row's intangibility window: [start - 1, end - 1) in motion frames (Fox 2 / 16: frames 1-14;
        // the probe's hit module status 2)
        const Sm4shChar *c = sm4sh_char(w, e);
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        (void)c;
        u8 xa = m ? m->xlu_start : 0, xb = m ? m->xlu_end : 0;
        f32 f = x->frame + x->rate;   // (the frame this tick's advance reaches)
        bool xlu = xa > 0 && f >= (f32)xa - 1.0F && f < (f32)xb - 1.0F;
        e->hit.body.state = (u8)(SM_HURT_NORMAL + (xlu ? 2 : 0));
        return true;
    }
    case S4ST_THROW: case S4ST_THROW_KIRBY:
        if (x->catch_target < 0) e->hit.body.state = SM_HURT_NORMAL;
        return true;
    case S4ST_ATTACK: case S4ST_ATTACK_100: case S4ST_ATTACK_S4_START: case S4ST_ATTACK_S4: case S4ST_GUARD_OFF: case S4ST_CATCH: case S4ST_CATCH_DASH:
    case S4ST_CATCH_TURN: case S4ST_CATCH_PULL: case S4ST_CATCH_DASH_PULL: case S4ST_CATCH_WAIT: case S4ST_CATCH_ATTACK: case S4ST_CATCH_CUT:
        return true;
    default:
        return false;
    }
}

// The throw's rate by the held fighter's weight W (claim sm4sh.hit.throw-rate, fitted on 8 grabbers x 3 victims): the throw's motion of M frames
// takes M + 0.26 (W - 100) ticks, so rate = M / (M + 0.26 (W - 100)): Mario's forward throw (M 27) on Fox (79): 1.2535, on Bowser (130): 0.7759.
// Some fighters' throws play at rate 1 whatever the weight (a per-throw property the scripts do not show: measured on Fox as the victim); the
// table lists them by throw (bit 0 forward, 1 back, 2 up, 3 down); every fighter not listed is weighted.
static f32 throw_rate(World *w, Entity *g, const Entity *v, s32 motion)
{
    // (from the FX sweep's throws on Fox, PB-W-S4-SIMGAPS: Bayonetta, King Dedede, Ike, Palutena and Shulk flat in all four, Cloud, Ganondorf and Link
    // but their down throw, Pikachu and Pit but their back throw, Lucario's up throw, Ness's and Kirby's down throw; Pit's back throw weighted
    // (1.0949); claim sm4sh.throw.flat-table). R7-S4-THROWS's census of every throw (tools/sm4/smthrow, the thrower's anim_rate a few ticks in):
    // R.O.B.'s up and down throws, Falco's four, Captain Falcon's but his down throw, Mewtwo's down throw, Wario's but his forward throw, Meta Knight's but his up throw (his own status), Diddy Kong's up and down throws, Toon Link's but his down
    // throw, Greninja's down throw, Corrin's, Rosalina's, the Mii Brawler's and the Mii Swordfighter's four, Jigglypuff's forward and down throws,
    // the down throws of Charizard, Pac-Man, Lucas and the Mii Gunner
    static const struct { const char *name; u8 flat; } kFlat[] = {
        { "fox", 0xF }, { "peach", 0xF }, { "pit", 0xD }, { "pitb", 0xD }, { "sheik", 0xF }, { "sonic", 0xF }, { "szerosuit", 0xF }, { "pikmin", 0xF },
        { "samus", 0x8 }, { "zelda", 0x8 }, { "koopa", 0xC }, { "koopajr", 0x8 },
        { "bayonetta", 0xF }, { "dedede", 0xF }, { "ike", 0xF }, { "palutena", 0xF }, { "shulk", 0xF }, { "cloud", 0x7 }, { "ganon", 0x7 },
        { "link", 0x7 }, { "pikachu", 0xD }, { "lucario", 0x4 }, { "ness", 0x8 }, { "kirby", 0x8 },
        { "robot", 0xC }, { "falco", 0xF }, { "captain", 0x7 }, { "mewtwo", 0x8 }, { "wario", 0xE }, { "metaknight", 0xB },
        { "diddy", 0xC }, { "toonlink", 0x7 }, { "gekkouga", 0x8 }, { "kamui", 0xF }, { "miifighter", 0xF },
        { "lizardon", 0x8 }, { "purin", 0x9 }, { "rosetta", 0xF }, { "pacman", 0x8 }, { "lucas", 0x8 }, { "miiswordsman", 0xF }, { "miigunner", 0x8 },
    };
    const char *name = sm4sh_char(w, g)->base.name;
    s32 idx = motion == S4M_THROW_F ? 0 : motion == S4M_THROW_B ? 1 : motion == S4M_THROW_HI ? 2 : 3;
    for (u32 i = 0; i < sizeof kFlat / sizeof kFlat[0]; i++)
        if (!strcmp(name, kFlat[i].name) && (kFlat[i].flat >> idx & 1)) return 1.0F;
    const Sm4shMotionDef *m = sm4sh_motion_def(w, g, motion);
    f32 len = m ? m->end : 0.0F;
    f32 ticks = len + 0.26F * (sm4sh_fp(w, v, SM4SH_FP_WEIGHT) - 100.0F);
    return len > 0.0F && ticks > 1.0F ? len / ticks : 1.0F;
}

// The hold's time-out (claim sm4sh.catch.hold-time): the grabber's timer runs from the first CatchWait tick, pummels do not restart it
// (ref: msc script_1059 / 1063: sys 0x12 selector 5, read by the main as `sys18(6)`); at the limit the grabber plays CatchCut and the
// held fighter CaptureCut. Only another Smash 4 fighter is held this way.
// The timer runs every tick, through hitlag too (the game's timer module does: a pummel's stop does not stretch the hold; nrm_marth_pumN 486).
void sm4sh_hold_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if ((x->status == S4ST_CATCH_WAIT || x->status == S4ST_CATCH_ATTACK || sm4sh_cargo_timed(w, e) || sm4sh_inhale_timed(w, e)) && x->catch_target >= 0 &&
        w->entities[x->catch_target].game == SM_GAME_SM4SH) {
        // (the inhale's hold counts in 18ths: 25 a frame and 540 an input against fighter_param_common 436's 250 x 18, i.e. 180 frames, or 30 of
        // the 250 a mashed input; fitted, claim sm4sh.inhale.escape: kirby sp_n_hold 448 .. 628, sp_n_mash's seven presses out at 477)
        const bool inh = sm4sh_inhale_timed(w, e);
        x->hold_t = (s16)(x->hold_t + (inh ? 25 : 1));
        // the held fighter's mash (claim sm4sh.catch.hold-mash): each new stick direction past the flick threshold takes
        // HOLD_MASH_STICK ticks off the hold, each new button press HOLD_MASH_BUTTON, read on the tick of the input (the game reads
        // every pad before the fighters move: a victim that moves after its holder has not updated its pad yet, so its raw input is read)
        Entity *v = &w->entities[x->catch_target];
        const Sm4shExt *xv = sm4sh_ext(v);
        const Sm4shPad *vp = &xv->pad;
        s32 n = 0, b = 0;
        u32 trig;
        if (entity_index(w, v) < entity_index(w, e)) {
            n = (vp->flick_dir[0] && vp->flick[0] == 0) + (vp->flick_dir[1] && vp->flick[1] == 0);
            trig = vp->trigger;
        } else {
            bool en = xv->input_enabled != 0;
            f32 s[2] = { en ? sm4sh_pad_stick_value(v->input.raw.stick_x) : 0.0F, en ? sm4sh_pad_stick_value(v->input.raw.stick_y) : 0.0F };
            for (int ax = 0; ax < 2; ax++) {
                bool pos = s[ax] >= 0.25F, neg = s[ax] <= -0.25F;
                if ((pos && vp->stick[ax] < 0.25F) || (neg && vp->stick[ax] > -0.25F)) n++;
            }
            trig = (en ? sm4sh_pad_buttons(&v->input.raw, 0) : 0) & ~vp->button;
        }
        b = ((trig & 0x1) != 0) + ((trig & 0x2) != 0) + ((trig & 0x4) != 0);
        x->hold_t = (s16)(x->hold_t + (inh ? (n + b) * 540 : n * HOLD_MASH_STICK + b * HOLD_MASH_BUTTON));
    }
}

// The cut itself, at the end of the tick (the status's main, or the stop's own tick): the grabber plays CatchCut, the held fighter CaptureCut.
bool sm4sh_hold_cut(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if ((x->status != S4ST_CATCH_WAIT && x->status != S4ST_CATCH_ATTACK) || x->catch_target < 0 || w->entities[x->catch_target].game != SM_GAME_SM4SH) return false;
    if (x->hold_t <= x->hold_limit) return false;
    Entity *v = &w->entities[x->catch_target];
    sm4sh_change_status(w, e, S4ST_CATCH_CUT);
    sm4sh_capture_cut(w, e, v);
    x->catch_target = -1;
    return true;
}

// The motion kind of that name in the fighter's table (by motion.mtable's hash), or -1.
static s32 motion_by_name(const World *w, const Entity *e, const char *name)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    u32 h = sm4sh_crc32_lower(name);
    for (u32 i = 0; i < c->nmotions; i++)
        if (c->motions[i].hash == h && c->motions[i].clip) return (s32)i;
    return -1;
}

// The throws a fighter's own CatchWait / CatchAttack main sends to the common ThrowKirby (0xDC) rather than Throw: Kirby's forward, back and up
// throws (kirby.mscsb script_2269, from CatchWait's 2272 and CatchAttack's 2276), Meta Knight's and Charizard's up throw (metaknight.mscsb
// script_2252, lizardon.mscsb script_2249). Every other fighter's file has no ThrowKirby lines (its status table registers none). Claim
// sm4sh.throw.kirby-status
static bool throw_kirby(const World *w, const Entity *e, s32 motion)
{
    const char *n = sm4sh_char(w, e)->base.name;
    if (!strcmp(n, "kirby")) return motion == S4M_THROW_F || motion == S4M_THROW_B || motion == S4M_THROW_HI;
    if (!strcmp(n, "metaknight") || !strcmp(n, "lizardon")) return motion == S4M_THROW_HI;
    return false;
}

// ThrowKirby's main (ref: msc script_1137 .. 1139): the motion's game script turns the status flag 0x0D on where the throw leaves the ground
// (Kirby's ThrowHi at its frames 5 and 50); then the root motion alone moves the fighter, x and y (kinetic 0x12), in the air, with the
// ground correct kind 5 (the floor stops it on the way down and it goes on in the motion in the air: sm4sh_env.c, divergence
// sm4sh.throw.kirby-land). Before the flag, the floor gone from under it: Fall; the motion's end: Fall (Kirby's up throw ends in the air
// over the bounce, 465 .. 493 of throw_kirby_u, then Fall). The held fighter rides the ThrowN joint as in Throw. Claim sm4sh.throw.kirby-status
static void throw_kirby_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_sflag(x, S4_SF_0D)) {   // ref: msc script_1137 (sys 0x1A 0x2710 5, script_20(2), sys 0x10 (0, 0x12))
        sm4sh_sflag_set(x, S4_SF_0D, false);
        x->sf[0] = 1.0F;
        if (e->situation != SM_AIR) sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, 0x12);
    }
    if (x->sf[0] == 0.0F && e->situation == SM_AIR) { request(e, S4ST_FALL); return; }   // ref: msc script_1138 (0x1E000093 still on, in the air)
    if (x->motion_ended) {   // ref: msc script_1138 (the motion's end: sys 0x10 (0, 0x13), Fall)
        if (x->catch_target >= 0 && w->entities[x->catch_target].game == SM_GAME_SM4SH) {
            sm4sh_capture_cut(w, e, &w->entities[x->catch_target]);   // (a throw that has not let go by its end: as Throw's)
            x->catch_target = -1;
        }
        request(e, S4ST_FALL);
    }
}

// R.O.B.'s up throw lifts him with the held fighter (claim sm4sh.robot.throw-hi-lift): his own Throw status for ThrowHi (robot.mscsb status 0x3E,
// script_2251 for motion 0x7A, its main script_2252 and exec script_2253) runs ThrowKirby's helper script_1137 on the motion script's
// ON_FLAG 0x2100000D (frame 5): the air, the root motion alone (kinetic 0x12), x and y, at rate 1; he stays in Throw (0x3E) and lands back on
// the ground in it (kinetic 0xF again, throw_robot_u 464), and the motion's end is Wait on the ground, Fall in the air (status 0xE)
static bool throw_lifts(const World *w, const Entity *e)
{
    return sm4sh_cext(e)->status == S4ST_THROW && sm4sh_cext(e)->motion == S4M_THROW_HI && !strcmp(sm4sh_char(w, e)->base.name, "robot");
}

static bool throw_lift_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!throw_lifts(w, e)) return false;
    if (sm4sh_sflag(x, S4_SF_0D)) {
        sm4sh_sflag_set(x, S4_SF_0D, false);
        x->sf[0] = 1.0F;
        if (e->situation != SM_AIR) sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, 0x12);
    }
    if (x->sf[0] != 0.0F && e->situation == SM_GROUND && x->kinetic_type == 0x12) {
        // (the landing: his exec, script_2253, holds the motion at frame 54 at rate 0 for the tick it reaches it in the air and sets frame 55 on
        // the ground; the motion's scripts don't run through the set, so they go on a frame behind the motion: the Throw_Applier of frame 64 lets
        // go at the motion's frame 65, throw_robot_u 475; anim_rate 0 at 464)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        static const int kThreads[] = { 0, 1, SM4SH_SOUND_THREAD };
        for (u32 k = 0; k < sizeof kThreads / sizeof kThreads[0]; k++)
            if (e->scripts[kThreads[k]].script && e->scripts[kThreads[k]].timer < 1.0e30F) e->scripts[kThreads[k]].timer += 1.0F;
    }
    if (x->motion_ended) {
        if (x->catch_target >= 0 && w->entities[x->catch_target].game == SM_GAME_SM4SH) {
            sm4sh_capture_cut(w, e, &w->entities[x->catch_target]);
            x->catch_target = -1;
        }
        request(e, e->situation == SM_AIR ? S4ST_FALL : S4ST_WAIT);
    }
    return true;
}

static s32 throw_motion(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    if (sm_absf(sx) >= cp(w, e, SM4SH_CP_DASH_STICK_X)) return sx * (f32)e->posture.facing > 0.0F ? S4M_THROW_F : S4M_THROW_B;
    if (sy >= 0.66F) return S4M_THROW_HI;
    if (sy <= -0.66F) return S4M_THROW_LW;
    return -1;
}

// The ground statuses' mains change to Fall once the fighter is airborne (the floor gone from under it), as
// Ultimate's (sub_escape_fb_main, status_Escape_Main, status_Catch_Main, ...). Their ground correction stops
// them at a floor's end (sm4sh_env.c cliff_stop); this is for a floor that goes.
static bool ground_only(s32 s)
{
    switch (s) {
    case S4ST_ATTACK: case S4ST_ATTACK_100: case S4ST_ESCAPE: case S4ST_ESCAPE_F: case S4ST_ESCAPE_B: case S4ST_GUARD_ON: case S4ST_GUARD:
    case S4ST_GUARD_OFF: case S4ST_CATCH: case S4ST_CATCH_DASH: case S4ST_CATCH_TURN: case S4ST_CATCH_PULL: case S4ST_CATCH_DASH_PULL: case S4ST_CATCH_WAIT: case S4ST_CATCH_ATTACK: case S4ST_CATCH_CUT: case S4ST_THROW:
        return true;
    default:
        return false;
    }
}

// Ness's bat and Lucas's stick: the game script's ON_FLAG 0x2100000D turns their reflector on, 0x2100000E off (ness.mscsb / lucas.mscsb's
// AttackS4 main; sm4sh_msc_sys_s4n.c sm4sh_msc_s4n_pk_bat), a tick after the script's frame: frames 17 and 30 put it up from 618 to 630
// (nrm_ness_fsmash_laser), where ours runs the frame's script before the main. The flags taken are kept for the next tick in an engine
// work int (bit 0 on, bit 1 off).
#define S4_PK_BAT_DUE 0x10FF0011u
static void pk_bat_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!sm4sh_msc_s4n_pk_bat_has(w, e)) return;
    s32 due = x->status_frame == 0 ? 0 : sm4sh_work_int(w, e, S4_PK_BAT_DUE);
    if (due & 1) sm4sh_msc_s4n_pk_bat(w, e, true);
    if (due & 2) sm4sh_msc_s4n_pk_bat(w, e, false);
    due = 0;
    if (sm4sh_sflag(x, S4_SF_0D)) due |= 1, sm4sh_sflag_set(x, S4_SF_0D, false);
    if (sm4sh_sflag(x, S4_SF_0E)) due |= 2, sm4sh_sflag_set(x, S4_SF_0E, false);
    sm4sh_work_int_set(w, e, S4_PK_BAT_DUE, due);
}

bool sm4sh_attack_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation == SM_AIR && ground_only(x->status) && !(throw_lifts(w, e) && x->sf[0] != 0.0F)) {
        request(e, S4ST_FALL);
        return true;
    }
    if (more_main(w, e)) return true;
    switch (x->status) {
    case S4ST_ATTACK:   // ref: msc script_267: the motion's end -> Wait
        if (!split_of(w, e, S4M_ATTACK11)) { jab_main(w, e); return true; }
        split_main(w, e);
        if (x->motion_ended && x->next_status < 0) request(e, S4ST_WAIT);
        return true;
    case S4ST_ATTACK_100:   // ref: msc script_338
        rapid_main(w, e);
        return true;
    case S4ST_ATTACK_S4_START:   // ref: msc script_286: the script's START_SMASH_HOLD flag -> hold or smash
        if (e->situation != SM_GROUND) { request(e, S4ST_FALL); return true; }
        if (sm4sh_sflag(x, AF_START_SMASH_HOLD)) request(e, (x->pad.button & 0x1) ? S4ST_ATTACK_S4_HOLD : S4ST_ATTACK_S4);
        return true;
    case S4ST_ATTACK_S4:   // ref: msc script_290
        if (e->situation != SM_GROUND) { request(e, S4ST_FALL); return true; }
        // ref: msc script_292 / 293: the second swing. While the combo count (ComboModule, the first swing's 1, sf[7] the swings added) is under
        // the fighter's forward smash count (fighter_param 266: Link's 2) and the script's ON_FLAG 0x2100000D window is open, A asks for it: the
        // window closes, the count goes up and at 2 the motion changes to AttackS4S2 (kind 0x60) from its start, its boxes new (playtest
        // 2026-12-20: Link's second swing could not be done; claim sm4sh.attack.s4-combo)
        if (1 + (s32)x->sf[7] < fpi(w, e, FP_S4_COUNT) && x->mw.trig[0] && sm4sh_sflag(x, S4_SF_0D) && has_motion(w, e, S4M_ATTACK_S4_S2)) {
            sm4sh_sflag_set(x, S4_SF_0D, false);
            x->mw.trig[0] = x->mw.trig[5] = 0;   // (ControlModule 0x271B: the press is used)
            x->sf[7] += 1.0F;
            sm4sh_hit_clear_attacks(e);
            x->inflicted = 0;
            x->attack_instance++;
            sm4sh_change_motion(w, e, S4M_ATTACK_S4_S2, 0.0F, 1.0F);
            return true;
        }
        pk_bat_main(w, e);
        // ref: msc script_292: from the motion's cancel frame (CancelModule, sys23 0x2713) the ground group, as the up and down smashes'
        // (Mario's forward smash at its frame 50 takes the next smash: s4buf recordings, claim sm4sh.attack.s4-cancel)
        if (cancel_main(w, e) && sm4sh_group_ground(w, e)) return true;
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_GUARD_ON:
        if (guard_main_common(w, e)) return true;
        if (x->motion_ended) request(e, S4ST_GUARD);
        return true;
    case S4ST_GUARD:
        if (x->guard_just > 0) x->guard_just--;   // ref: msc script_406 (Guard's main counts the perfect shield's frames down)
        guard_main_common(w, e);
        return true;
    case S4ST_GUARD_OFF:   // ref: msc script_411 (claim sm4sh.guard.oos)
        if (guard_off_main(w, e)) return true;
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_ESCAPE:   // ref: msc script_368: from the motion's cancel frame the ground group (the guard held through the dodge shields again:
                        // mech_shield_drop 424, GuardOn at EscapeN's frame 24), the motion's end -> Wait
        if (cancel_main(w, e) && sm4sh_group_ground(w, e)) return true;
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_CATCH: case S4ST_CATCH_DASH: case S4ST_CATCH_TURN:
        if (x->catch_target >= 0) {   // the Pikmin's catch (sm4sh_damage.c): the timeline of the recordings
            x->sf[0] += 1.0F;
            if (x->sf[0] == 2.0F) {
                sm4sh_change_motion(w, e, S4M_CATCH_WAIT, 0.0F, 1.0F);
                x->frame_speed = x->frame_speed_next = 0.5F;   // (the motion plays at half speed until the status takes over)
                if (x->status != S4ST_CATCH) x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;   // (the dash grab's run-on stops with CatchWait's motion)
            }
            if (x->sf[0] >= (x->status == S4ST_CATCH ? 13.0F : 12.0F)) request(e, S4ST_CATCH_WAIT);
            return true;
        }
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_CATCH_PULL: case S4ST_CATCH_DASH_PULL:
        if (sm4sh_tether_pull_main(w, e)) return true;   // (a tether's reel: sm4sh_tether.c)
        request(e, S4ST_CATCH_WAIT);
        return true;
    case S4ST_CATCH_CUT:
        if (x->motion_ended) request(e, S4ST_WAIT);
        return true;
    case S4ST_CATCH_ATTACK:   // ref: msc script_1069 (the motion's end -> CatchWait), 1068 (from the flag 0x0D on, CatchWait's options: a pummel again, a throw)
        if (sm4sh_hold_cut(w, e)) return true;
        if (x->motion_ended) { request(e, S4ST_CATCH_WAIT); return true; }
        if (!sm4sh_sflag(x, S4_SF_0D)) return true;
        // fall through
    case S4ST_CATCH_WAIT: {
        if (x->status == S4ST_CATCH_WAIT && sm4sh_hold_cut(w, e)) return true;
        // ref: msc script_1063: the attack command -> CatchAttack (not on the tick CatchWait comes back from a pummel: Mario's mashed
        // pummel starts one tick after the motion's end, claim sm4sh.catch.pummel)
        bool back = x->status == S4ST_CATCH_WAIT && x->status_frame == 0 && x->prev_status == S4ST_CATCH_ATTACK;
        if (!back && (x->pad.cmd & S4_CMD_ATTACK_N) && x->catch_target >= 0 && w->entities[x->catch_target].game == SM_GAME_SM4SH) {
            sm4sh_pad_clear_commands(e);
            sm4sh_change_status(w, e, S4ST_CATCH_ATTACK);
            return true;
        }
        s32 k = throw_motion(w, e);
        if (k >= 0 && x->catch_target >= 0) {
            Entity *v = &w->entities[x->catch_target];
            if (v->game != SM_GAME_SM4SH) {
                // another game's fighter (sm_xhit.h): the throw at its own pace (the throw rate's weight is
                // Smash 4's rule, which stops at the boundary); the held fighter takes its own thrown pose (xg_hold_thrown)
                sm4sh_change_status(w, e, S4ST_THROW);
                sm4sh_change_motion(w, e, k, 0.0F, 1.0F);
                xg_hold_thrown(w, e, v, k == S4M_THROW_F ? XTHROW_F : k == S4M_THROW_B ? XTHROW_B : k == S4M_THROW_HI ? XTHROW_HI : XTHROW_LW);
                return true;
            }
            if (k == S4M_THROW_F && sm4sh_cargo_able(w, e)) {   // Donkey Kong's forward throw: the cargo carry (sm4sh_cargo.c)
                sm4sh_cargo_start(w, e, v);
                return true;
            }
            const bool carry = throw_kirby(w, e, k);
            f32 rate = carry ? 1.0F : throw_rate(w, e, v, k);   // (ThrowKirby's main plays the motion at rate 1: msc script_1136, Throw's at the weight's, 1082)
            sm4sh_change_status(w, e, carry ? S4ST_THROW_KIRBY : S4ST_THROW);
            sm4sh_change_motion(w, e, k, 0.0F, rate);
            sm4sh_ext(v)->thrown_chr = (s8)e->fighter.chr;
            sm4sh_change_status(w, v, S4ST_THROWN);
            s32 tk = k == S4M_THROW_F ? S4M_THROWN_F : k == S4M_THROW_B ? S4M_THROWN_B : k == S4M_THROW_HI ? S4M_THROWN_HI : S4M_THROWN_LW;
            sm4sh_change_motion(w, v, tk, 0.0F, rate);
        }
        return true;
    }
    case S4ST_THROW_KIRBY:
        throw_kirby_main(w, e);
        return true;
    case S4ST_THROW:
        if (throw_lift_main(w, e)) return true;
        if (!x->motion_ended) return true;
        if (x->catch_target >= 0 && w->entities[x->catch_target].game == SM_GAME_SM4SH) {
            // A throw that ends still holding: Donkey Kong's forward throw only lifts the held fighter (ThrowF's script has
            // no Throw_Applier); his cargo carry takes it from CatchWait (sm4sh_cargo.c), and only a Donkey Kong without the
            // carry's motions gets here, going straight into ThrowFF. Any other such throw lets go as the hold's time-out
            // does (CaptureCut), so the held fighter isn't left in Thrown.
            s32 ff = x->motion == S4M_THROW_F ? motion_by_name(w, e, "ThrowFF") : -1;
            if (ff >= 0) {
                sm4sh_change_motion(w, e, ff, 0.0F, x->rate);
                return true;
            }
            sm4sh_capture_cut(w, e, &w->entities[x->catch_target]);
            x->catch_target = -1;
        }
        request(e, S4ST_WAIT);
        return true;
    case S4ST_PASSIVE:
        if (e->situation == SM_AIR) { request(e, S4ST_FALL); return true; }
        if (x->motion_ended) { request(e, S4ST_WAIT); e->hit.body.state = SM_HURT_NORMAL; return true; }
        e->hit.body.state = x->frame < PASSIVE_XLU_FRAMES ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        return true;
    case S4ST_PASSIVE_FB:   // ref: msc script_1703: off the floor -> Fall, the ground group from the cancel frame, the motion's end -> Wait
        if (e->situation == SM_AIR) { request(e, S4ST_FALL); e->hit.body.state = SM_HURT_NORMAL; return true; }
        if (cancel_main(w, e) && sm4sh_group_ground(w, e)) { e->hit.body.state = SM_HURT_NORMAL; return true; }
        if (x->motion_ended) { request(e, S4ST_WAIT); e->hit.body.state = SM_HURT_NORMAL; return true; }
        e->hit.body.state = x->frame < PASSIVE_XLU_FRAMES ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        return true;
    default:
        return false;
    }
}
