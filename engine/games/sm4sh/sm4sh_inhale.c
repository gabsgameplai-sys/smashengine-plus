// sm4sh_inhale.c — the command grabs of the specials (Smash 4): a special's grab box connects; the inhale's hold (Kirby, King Dedede) and
// the other specials' captures (Ganondorf's Flame Choke and Dark Dive, ...).
//
// A grab box of a special names the status the fighter it catches goes to (Grab_Collision2's seventh word: 0x3F CapturePulled for an
// ordinary grab, 0xDF the inhale, 0xB9 Flame Choke, 0xF6 Nosferatu ...). The grabber's own next status is not in its MSC (no status script
// changes to Kirby's 0x159 or to Ganondorf's 0x158): the game's code does it when the box connects. kRules lists the specials whose capture
// is ported here; a special's grab box with no rule still connects nowhere (divergence sm4sh.grab.special-capture-rules).
//
// The inhale (claims sm4sh.inhale.*; the FX sweep's game traces kirby/dedede sp_n, sp_n_air):
//   grabber (MSC statuses, from msc_first)             caught fighter (common statuses, msc scripts 1867 .. 1878)
//   +5 / +0 Loop / Start: the box connects -> +7        0xDF: pulled to the mouth (motion 0x2E, kinetic type 0x33, in the air)
//   +7 (Capture): the caught one arrives -> +8          0xE3: in the mouth (motion 0xF9 at rate 3), intangible, on ThrowN
//   +8 (Swallow) -> +9 EatWait at its motion's end      0xE2: swallowed (no motion, hidden), intangible, on ThrowN
//   +9 .. +0x16 the hold (walk, turn, jump, fall, land, spit, swallow): the caught one stays inside; the spit's Throw_Applier lets go
//
// The other captures (claims sm4sh.grab.special-capture, sm4sh.grab.capture-anim): the grabber runs its own MSC (its catch status, its
// throw), the caught fighter the common statuses of the capture (hand-ported below: kVictims). Its pose is the grabber's: its motion
// (CatchedGanon ...) plays the grabber's capture animation (Ganondorf's SpecialSCapture) on its own skeleton, as the thrown motions do.
// Two ways of holding:
//   CAP_HOLD   the caught fighter's RotN on the grabber's ThrowN (Flame Choke), as a thrown fighter's;
//   CAP_CLING  the caught fighter stays where it is (raised off the floor by its status), the grabber hangs on it (Dark Dive).
// The grabber's MSC lets go (CatchModule, sys 0x2A: holding, the held object; sys 0x21 0x19: that object's status) or throws
// (Throw_Applier, sm4sh_damage.c throw_hit); its hits on the held fighter deal their damage and the stop, no reaction.
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"
#include "sm_xhit.h"

enum { CAP_INHALE, CAP_HOLD, CAP_CLING };
#define CAPT_OBJ 0x10000u   // the held fighter's object id as the grabber's MSC sees it (+ its entity index)

// The pull toward the mouth (0xDF): the caught one's place relative to the grabber's (x along its facing) moves toward the target by a
// step per axis each frame; the frame it would arrive it is in the mouth instead (0xE3) and the grabber swallows (+8). The steps and the x
// target are the common params' (fighter_param_common 429 .. 436 Kirby's, 452 .. 459 Dedede's: x 5.4, steps 0.9 / 1.2 and 2.7 / 3.6, the
// hold 250 frames), as the sweep's four recordings show them (kirby sp_n: the y step reaches 3.4 at 417 and stays, x arrives at 424;
// sp_n_air: the step is relative, the falling Kirby's own step added; dedede sp_n / sp_n_air arrive on the second frame both times). The y
// target is not the params' 6.8 / 8.4: the recordings give Kirby's 3.4 and Dedede's 0 (his ground pull never rises: sp_n 430, his air
// pull arrives at 447 from -2.66). Claim sm4sh.inhale.pull.
typedef struct {
    const char *fighter;
    u16 action;            // the grab box's status for the caught one
    u8 from_lo, from_hi;   // the grabber's statuses (from msc_first) whose boxes capture this way
    u8 capture;            // the grabber's status on the catch (from msc_first)
    u8 last;               // its last status holding the caught one (from msc_first)
    u8 mode;               // CAP_*
    u8 link;               // CAP_HOLD: the caught fighter linked in ThrowN's orientation (its model's axes ThrowN's; else its own facing's)
    u16 cp;                // the inhale: its row of fighter_param_common: +0 the target x, +2 / +3 the steps, +7 the hold's frames
    f32 ty;                // the inhale: the target y (fitted)
    f32 dx, dy;            // CAP_CLING: the grabber's place from the caught one's (dx along the grabber's facing; fitted)
    f32 lz;                // the link: its RotN this far behind ThrowN along ThrowN's z (fitted)
    u8 xlu;                // the grabber intangible this many frames from the catch (the game's code: no script sets it)
    u8 hold_flag;          // the status flag (0x21000000 + n) the game's code turns on at the catch, kept by the hold's statuses (0xFF: none)
    u8 last_air;           // the last status starts in the air, on the floor it landed on (its pre keeps the situation the fall had)
    u8 timed;              // the status (from msc_first) the game's code ends after `frames`, going on to the next one (0: none)
    u16 frames;
    u16 timed_victim;      // the caught fighter's status then
    u8 min_age;            // the box's status takes a fighter from this tick of it on (0: any)
} CaptureRule;

static const CaptureRule kRules[] = {
    { "kirby", S4ST_INHALED_PULL, 0, 5, 7, 0x16, CAP_INHALE, 0, 429, 3.4F, 0.0F, 0.0F, 0.0F, 0, 0xFF, 0, 0, 0, 0, 0 },
    { "dedede", S4ST_INHALED_PULL, 0, 5, 7, 0x16, CAP_INHALE, 0, 452, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0xFF, 0, 0, 0, 0, 0 },
    // Flame Choke (SpecialSStart's box, 0xB9): 0x158 holds the fighter on ThrowN until its flag 0x21000014 drops it (ganon sp_s 416 .. 455)
    { "ganon", 0xB9, 1, 1, 6, 6, CAP_HOLD, 0, 0, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0xFF, 0, 0, 0, 0, 0 },
    // Dark Dive (SpecialHi's box, 0xB8): 0x15C clings on the fighter 1.7447 behind and 1.268 over its place (ganon sp_hi 414 .. 457, the same
    // every tick), 0x15D throws it (claim sm4sh.ganon.dive-cling)
    { "ganon", 0xB8, 2, 2, 10, 11, CAP_CLING, 0, 0, 0.0F, -1.7447F, 1.268F, 0.0F, 0, 0xFF, 0, 0, 0, 0, 0 },
    // Falcon Dive (SpecialHi's box, 0xBD): 0x159 clings on the fighter 1.2704 behind and 0.638 over it (captain sp_hi 388 .. 409), 0x15A throws
    { "captain", 0xBD, 2, 2, 7, 8, CAP_CLING, 0, 0, 0.0F, -1.2704F, 0.638F, 0.0F, 0, 0xFF, 0, 0, 0, 0, 0 },
    // Confusion (SpecialS's box, 0x137): 0x15A holds the fighter on ThrowN, its Throw_Applier 2 hits it seven times, its MSC drops it (mewtwo sp_s 406 .. 430)
    { "mewtwo", 0x137, 1, 1, 8, 8, CAP_HOLD, 0, 0, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0xFF, 0, 0, 0, 0, 0 },
    // Flying Slam (SpecialSStart's box, 0xBE): 0x15E .. 0x161 (the catch, jump, fall, landing) link the fighter on ThrowN in its orientation
    // (its RotN there, its model's axes ThrowN's: koopa sp_s 384 .. 466 to 0.001, through the flip; claim sm4sh.grab.capture-link-oriented),
    // the landing throws it (473); Bowser intangible 16 frames from the catch (384 .. 399); his status flag 0xE on from the catch (0x161's
    // main lands in the common Landing with it off: ref koopa.mscsb script_2326; the hold's exits test it, script_2349 / 2352 / 2354);
    // 0x160's main goes to 0x161 on the floor (script_2324: G18 == 0), and 0x161 is in the air from its second frame at the floor's height
    // (466 .. 468: situation 2, y 0.01; its motion energy then lifts him, 469, and its exec's ground branch, script_2356, does not run)
    { "koopa", 0xBE, 10, 10, 12, 15, CAP_HOLD, 1, 0, 0.0F, 0.0F, 0.0F, 0.0F, 16, 0xE, 1, 0, 0, 0, 0 },
    // Chomp (SpecialNOpenWait's box, 0xE6): 0x159 .. 0x15B (the bite's start, the chews, the spit) link the fighter the same way, its RotN
    // 13.262 behind ThrowN along ThrowN's z (wario sp_n 408 .. 445, the same every tick); the chews (0x15A: no exit in its MSC) end in the
    // spit after 120 frames (414 .. 534; fitted, Fox at 2 %: wario vl group 12 row 3 holds a 120, not confirmed as this count); the box,
    // made on SpecialNOpenWait's frame 1 (406) 1.5 deep in Fox, takes him on the status's third tick (407: the game's own gate, unread)
    { "wario", 0xE6, 5, 5, 7, 9, CAP_HOLD, 1, 0, 0.0F, 0.0F, 0.0F, 13.262F, 0, 0xFF, 0, 8, 120, 0xE8, 2 },
    // Monkey Flip (SpecialAirSJump's ground box, 0xE9): 0x15E clings on the fighter 4.523 behind and 7.988 over its place (diddy sp_s_flip 408 ..,
    // the same every tick), 0x15F / 0x161 (the kick, the jump off) leave by its MSC; with neither, the hold's time-out after 70 frames: Diddy
    // CatchCut, the fighter CaptureCut (478; fitted at 0 %, CaptureRule.timed with no next status)
    { "diddy", 0xE9, 9, 9, 12, 14, CAP_CLING, 0, 0, 0.0F, -4.523F, 7.988F, 0.0F, 0, 0xFF, 0, 12, 70, 0, 0 },
    // Egg Lay (SpecialN's tongue box, 0xEC): 0x157 .. 0x158 (the catch, the swallow and the lay)
    { "yoshi", 0xEC, 0, 1, 5, 6, CAP_HOLD, 0, 0, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0xFF, 0, 0, 0, 0, 0 },
};

// The caught fighter's statuses of the other captures (common statuses, every fighter's library): pre (kinetic 0x33, the situation kept or
// the air), main (the motion; 0xB9 goes on to 0xBC at once; 0xBC falls at its motion's end), init (facing the grabber: its lr turned).
typedef struct {
    u16 status;
    u8 air;                // the pre puts it in the air (else the situation is kept)
    u8 throw_keep;         // a throw's hit on it deals its damage and nothing else (Flame Choke's slam: ganon sp_s 447, launch 0)
    s8 face;               // its facing by the grabber's: -1 turned to it, 1 the same way (the init's sys14(0, -+lr of the grabber))
    u8 upright;            // the oriented link takes the grabber's upright axes in this status, not ThrowN's (Chomp's spit, 0xE8: wario sp_n 534 .. 543)
    u8 direct;             // a throw launches it from this status, not through Thrown (the launch's previous status: 0xE8, wario sp_n 544)
    u8 _pad;
    u32 motion;            // its motion, by mtable hash (CRC-32 of the lowercase name)
    s16 next;              // the status its main goes on to at once, -1 none
    s16 on_end;            // the status at its motion's end, let go, -1 none
    s16 then;              // the status at its motion's end, still held, -1 none
    f32 lift;              // on the floor: its place this far over it from its second frame (sys 0x1A 7, the ground offset), back down on the exit
} CaptureVictim;

static const CaptureVictim kVictims[] = {
    { 0xB8, 0, 0, -1, 0, 0, 0, 0xEB6BD43Du, -1, -1, -1, 5.2F },                     // ClungGanon (ref: msc script_1583 .. 1588: sys1a(7, -5.2) on the floor)
    { 0xB9, 1, 0, -1, 0, 0, 0, 0xC444DACAu, 0xBC, -1, -1, 0.0F },                   // CatchedGanon (ref: msc script_1594 .. 1599: instance int 0x11000002 = 0x1C1)
    { 0xBC, 1, 1, -1, 0, 0, 0, 0xC444DACAu, -1, S4ST_DAMAGE_FALL, -1, 0.0F },       // (ref: msc script_1627 .. 1630: the motion of 0x11000002, its end -> 0x4C)
    { 0xBD, 0, 0, 1, 0, 0, 0, 0x1361A105u, -1, -1, -1, 0.0F },                      // ClungCaptain (ref: msc script_1653 .. 1657: facing as the grabber)
    { 0x137, 1, 1, -1, 0, 0, 0, 0x4FF4F23Fu, -1, -1, -1, 0.0F },                    // Confusion's (ref: msc script_2150 .. 2152: motion 0x20D)
    { 0xBE, 1, 0, -1, 0, 0, 0, 0x47E92002u, -1, -1, -1, 0.0F },                 // KoopaDived (ref: msc script_1659 .. 1665)
    { 0xE6, 1, 0, -1, 0, 0, 0, 0x52E4B697u, -1, -1, 0xE7, 0.0F },               // BittenWarioStart (ref: msc script_1898 .. 1900: on to 0xE7 at the bite's frames)
    { 0xE7, 1, 0, -1, 0, 0, 0, 0xD6C70DD4u, -1, -1, -1, 0.0F },                 // BittenWario (ref: msc script_1891 .. 1894)
    { 0xE8, 1, 0, -1, 1, 1, 0, 0x3AD287D5u, -1, -1, -1, 0.0F },               // BittenWarioEnd (ref: msc script_1895 .. 1897)
    { 0xE9, 0, 0, 0, 0, 0, 0, 0x04CF5FD8u, -1, -1, -1, 0.0F },                // Diddy's Monkey Flip clinging on it (motion 0x1D1: no animation of its own)
    { 0xEC, 0, 0, -1, 0, 0, 0, 0x163C745Au, -1, -1, -1, 0.0F },               // CapturePulledLw on Yoshi's tongue (ref: msc script_1901 .. 1907)
    { 0xED, 1, 1, 1, 0, 0, 0, 0x7E6F92E4u, -1, -1, -1, 0.0F },                // in Yoshi's egg (ref: msc script_1908 / 1909: the air, kinetic 0x32; the rest the game's code)
    { 0xE5, 1, 1, 0, 0, 0, 0, 0u, -1, -1, -1, 0.0F },                           // the star (ref: msc script_1879 / 1880: no motion; sm4sh_inhale_star)
    { 0xE4, 1, 0, 0, 0, 0, 0, 0xDAD917F8u, -1, -1, -1, 0.0F },                  // out of the star (ref: msc script_1883 / 1884: DamageAir1)
};

// The capture motions (claim sm4sh.grab.capture-anim): the held fighter's motion of that name plays the grabber's animation of its body
// pac (the plain form; the Dx and Girl forms the game has for other bodies are not chosen: divergence sm4sh.grab.capture-forms).
// A capture motion holds its last frame unless it loops (KoopaDived's struggle: koopa sp_s 434 back to 0 at its frame 50; ClungCaptain stays at 16,
// captain sp_hi 404 ..).
static const struct { const char *grabber, *anim; u32 hash; u8 loops; } kCaptMotion[SM4SH_CAPT_N] = {
    { "ganon", "SpecialSCapture", 0xC444DACAu, 0 },          // CatchedGanon
    { "ganon", "GanonSpecialHiCapture", 0xEB6BD43Du, 0 },    // ClungGanon
    { "captain", "SpecialHiCapture", 0x1361A105u, 0 },       // ClungCaptain
    { "mewtwo", "SpecialSCapture", 0x4FF4F23Fu, 0 },         // (Confusion's, motion 0x20D)
    { "koopa", "SpecialSZitabata", 0x47E92002u, 1 },         // KoopaDived
    { "wario", "SpecialNBittenStart", 0x52E4B697u, 0 },      // BittenWarioStart
    { "wario", "SpecialNBitten", 0xD6C70DD4u, 1 },           // BittenWario
    { "wario", "SpecialNBittenEnd", 0x3AD287D5u, 0 },        // BittenWarioEnd
};

bool sm4sh_capt_loops(u32 k) { return k < SM4SH_CAPT_N && kCaptMotion[k].loops; }

bool sm4sh_capt_anim(u32 k, const char **grabber, const char **anim)
{
    if (k >= SM4SH_CAPT_N || !kCaptMotion[k].grabber) return false;
    *grabber = kCaptMotion[k].grabber;
    *anim = kCaptMotion[k].anim;
    return true;
}

static s32 motion_by_hash(const Sm4shChar *c, u32 h)
{
    for (u32 i = 0; h && i < c->nmotions; i++)
        if (c->motions[i].hash == h) return (s32)i;
    return -1;
}

s32 sm4sh_capt_kind(const Sm4shChar *c, u32 k) { return k < SM4SH_CAPT_N && kCaptMotion[k].grabber ? motion_by_hash(c, kCaptMotion[k].hash) : -1; }

s32 sm4sh_capt_slot(u32 hash)
{
    for (u32 k = 0; hash && k < SM4SH_CAPT_N; k++)
        if (kCaptMotion[k].grabber && kCaptMotion[k].hash == hash) return SM4SH_THROWN_N + (s32)k;
    return -1;
}

static const CaptureVictim *victim_def(s32 s)
{
    for (u32 i = 0; i < sizeof kVictims / sizeof *kVictims; i++)
        if (kVictims[i].status == s) return &kVictims[i];
    return NULL;
}

#define INHALE_SWALLOW 8       // the grabber's swallow status (from msc_first)
#define INHALE_EAT_WAIT 9      // its first hold status
#define EAT_RATE 3.0F          // 0xE3's motion rate (msc script_1872: script_22(motion, 0, 3))
#define S4M_INHALED_PULL 0x2E  // 0xDF's motion (script_1868)
#define S4M_INHALED_EAT 0xF9   // 0xE3's motion (instance int 0x11000005, set by the game's code: the recordings' 0xF9)

static bool is_sm4sh_fighter(const Entity *e) { return e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH; }

static const CaptureRule *rule_of(const World *w, const Entity *g, u32 action)
{
    if (!is_sm4sh_fighter(g)) return NULL;
    const Sm4shChar *c = sm4sh_char(w, g);
    if (!c->msc || c->msc_first <= 0) return NULL;
    s32 rel = sm4sh_cext(g)->status - c->msc_first;
    for (u32 i = 0; i < sizeof kRules / sizeof *kRules; i++)
        if (kRules[i].action == action && rel >= kRules[i].from_lo && rel <= kRules[i].from_hi && !strcmp(kRules[i].fighter, c->base.name))
            return sm4sh_cext(g)->status_age >= kRules[i].min_age ? &kRules[i] : NULL;
    return NULL;
}

// The rule whose capture the fighter's current status holds (its capture .. last statuses), NULL if none.
static const CaptureRule *hold_rule(const World *w, const Entity *g)
{
    if (!is_sm4sh_fighter(g)) return NULL;
    const Sm4shChar *c = sm4sh_char(w, g);
    if (!c->msc || c->msc_first <= 0) return NULL;
    s32 rel = sm4sh_cext(g)->status - c->msc_first;
    for (u32 i = 0; i < sizeof kRules / sizeof *kRules; i++)
        if (rel >= kRules[i].capture && rel <= kRules[i].last && !strcmp(kRules[i].fighter, c->base.name)) return &kRules[i];
    return NULL;
}

static s32 grabber_rel(const World *w, const Entity *g) { return sm4sh_cext(g)->status - sm4sh_char(w, g)->msc_first; }

// The hold's end (a throw or a release): the status flag the catch turned on goes off (Flying Slam's 0xE: 0x161's main then lands in the
// common Landing, koopa sp_s 513)
static void hold_flag_off(World *w, Entity *g)
{
    const CaptureRule *r = g && is_sm4sh_fighter(g) ? hold_rule(w, g) : NULL;
    if (r && r->hold_flag != 0xFF) sm4sh_sflag_set(sm4sh_ext(g), r->hold_flag, false);
}

bool sm4sh_inhale_victim_status(s32 s) { return s == S4ST_INHALED_PULL || s == S4ST_INHALED_EAT || s == S4ST_INHALED || victim_def(s) != NULL; }

bool sm4sh_special_capture_able(const World *w, const Entity *g, u32 action) { return rule_of(w, g, action) != NULL; }

// The grabber still holds what its capture caught (its capture, swallow and hold statuses).
bool sm4sh_inhale_holding(const World *w, const Entity *g) { return hold_rule(w, g) != NULL; }

bool sm4sh_inhale_timed(const World *w, const Entity *g)
{
    const CaptureRule *r = hold_rule(w, g);
    if (!r || r->mode != CAP_INHALE) return false;
    return grabber_rel(w, g) >= INHALE_EAT_WAIT && sm4sh_cext(g)->catch_target >= 0;
}

static Entity *grabber_of(World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return x->captured_by >= 0 && x->captured_by < w->nentities ? &w->entities[x->captured_by] : NULL;
}

// The cling's place: the grabber at the caught one's place plus the rule's offset (CatchModule's cling; ganon sp_hi 414 on).
static void cling_place(World *w, Entity *g, const Entity *v, const CaptureRule *r)
{
    g->posture.pos.x = v->posture.pos.x + r->dx * (f32)g->posture.facing;
    g->posture.pos.y = v->posture.pos.y + r->dy;
    sm4sh_ext(g)->en[S4_KE_STOP].speed[0] = sm4sh_ext(g)->en[S4_KE_STOP].speed[1] = 0.0F;
}

static void victim_follow(World *w, Entity *e, Entity *g, const CaptureRule *r);
static void tongue_follow(World *w, Entity *e, Entity *g, const CaptureRule *r);

// The same capture of another game's fighter: the holder's half only (its status, its main's first run, the hold flag); the fighter takes its own game's
// held pose and the boundary carries it (xg_hold_carry) until the move's Throw_Applier or its end. An Inhale isn't taken this way (its swallow waits on the
// fighter's own arrival in the mouth): false
bool sm4sh_special_capture_foreign(World *w, Entity *g, Entity *v, u32 action)
{
    const CaptureRule *r = rule_of(w, g, action);
    if (!r || r->mode == CAP_INHALE) return false;
    Sm4shExt *x = sm4sh_ext(g);
    x->catch_target = (s8)entity_index(w, v);
    x->xg_special = 1;
    sm4sh_hit_clear_grabs(g);
    sm4sh_change_status(w, g, sm4sh_char(w, g)->msc_first + r->capture);
    x->mw.sint[2] = (s32)(CAPT_OBJ + (u32)x->catch_target);
    sm4sh_status_main(w, g);
    x->motion_changed = 0;
    if (r->xlu) g->hit.body.state = SM_HURT_INTANGIBLE;
    if (r->hold_flag != 0xFF) sm4sh_sflag_set(x, r->hold_flag, true);
    xg_hold_carry(w, v, r->mode == CAP_CLING);   // (a cling is shaken off by mashing; the others hold until their throw)
    return true;
}

void sm4sh_special_capture(World *w, Entity *g, Entity *v, u32 action)
{
    const CaptureRule *r = rule_of(w, g, action);
    if (!r) return;
    Sm4shExt *x = sm4sh_ext(g), *xv = sm4sh_ext(v);
    x->catch_target = (s8)entity_index(w, v);
    xv->captured_by = (s8)entity_index(w, g);
    xv->captured = 1;
    xv->linked = 0;   // (the oriented link's axes: set by its first placement, victim_follow)
    xv->thrown_chr = (s8)g->fighter.chr;   // (the capture motions pose it with the grabber's animations)
    sm4sh_hit_clear_grabs(g);
    sm4sh_change_status(w, g, sm4sh_char(w, g)->msc_first + r->capture);
    // (the game's code keeps the held object's id in the catch status's int 2: Confusion's end reads it, mewtwo.mscsb script_2295)
    if (r->mode != CAP_INHALE) x->mw.sint[2] = (s32)(CAPT_OBJ + (u32)x->catch_target);
    sm4sh_status_main(w, g);   // (the new status's main runs at once: its motion on the catch's frame, kirby sp_n 414)
    x->motion_changed = 0;
    if (r->mode == CAP_INHALE) {
        // the hold's time-out: the params' frames (250), counted from the swallow on by the grab's timer and its mash in 18ths (sm4sh_hold_tick;
        // claim sm4sh.inhale.escape)
        x->hold_t = 0;
        x->hold_limit = (s16)(sm4sh_cp(w, g, r->cp + 7u) * 18.0F);   // (in 18ths: sm4sh_hold_tick)
    }
    sm4sh_change_status(w, v, (s32)action);
    xv->motion_changed = 0;
    if (r->mode == CAP_CLING) cling_place(w, g, v, r);
    if (xv->status == 0xEC) tongue_follow(w, v, g, r);   // (the tongue's place this tick: the fighter goes there on the next, yoshi sp_n 410)
    if (r->xlu) g->hit.body.state = SM_HURT_INTANGIBLE;
    if (r->hold_flag != 0xFF) sm4sh_sflag_set(x, r->hold_flag, true);
    if (r->mode == CAP_HOLD) victim_follow(w, v, g, r);   // (placed on the catch's tick: ganon sp_s 416)
}

// The caught fighter's statuses of the other captures: the pre and the main's first run (kVictims).
static bool victim_enter(World *w, Entity *e, const CaptureVictim *d)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Entity *g = grabber_of(w, e);
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    x->en[S4_KE_JOSTLE].speed[0] = 0.0F;   // (the jostle's push gone at once, no exit shown: koopa sp_s 384, Fox's energy 7 0)
    if (d->air) sm4sh_set_situation(w, e, SM_AIR);
    if (g && d->face) e->posture.facing = (s8)(d->face * g->posture.facing);   // (the init: sys14(0, -+lr of the grabber))
    s32 k = d->motion ? motion_by_hash(sm4sh_char(w, e), d->motion) : -1;
    if (k >= 0 && k != x->motion) sm4sh_change_motion(w, e, k, 0.0F, 1.0F);
    if (!d->motion) sm4sh_change_motion(w, e, -1, 0.0F, 1.0F);
    x->sf[0] = e->posture.pos.y;   // (the floor's height, for the lift)
    x->sf[1] = 0.0F;               // (the lift applied)
    if (d->next >= 0) {
        sm4sh_change_status(w, e, d->next);
        return true;
    }
    return true;
}

// The caught fighter's exit from a lifted status: back down on the floor (ref: msc script_1587).
static void victim_unlift(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->sf[1] != 0.0F) e->posture.pos.y -= x->sf[1];
    x->sf[1] = 0.0F;
}

// Let go of the caught fighter: the status the grabber's MSC names (sys 0x21 0x19), or a fall.
static void victim_release(World *w, Entity *g, Entity *v, s32 status)
{
    Sm4shExt *xv = sm4sh_ext(v);
    if (victim_def(xv->status) && victim_def(xv->status)->lift > 0.0F) victim_unlift(v);
    xv->captured = 0;
    xv->captured_by = -1;
    if (g && is_sm4sh_fighter(g) && sm4sh_cext(g)->catch_target == entity_index(w, v)) sm4sh_ext(g)->catch_target = -1;
    hold_flag_off(w, g);
    v->posture.pos.z = 0.0F;
    const s32 from = xv->status;
    sm4sh_change_status(w, v, status);
    // DamageFall's init out of 0xBC: the fall at fighter_param_common 0x251's speed (3.2) at once (ref: msc script_896; ganon sp_s 455: -3.2)
    if (from == 0xBC && status == S4ST_DAMAGE_FALL) xv->en[S4_KE_GRAVITY].speed[1] = -sm4sh_cp(w, v, 0x251);
}

// A KO of the held fighter ends its hold: it is held by nobody and its grabber holds nobody (its own status goes on: Bowser's Flying Slam
// fall, 0x160, carries him on to his own KO a tick later). Without this the flag outlived the KO: Fox, KO'd in the Flying Slam off the edge,
// came back from his rebirth still `captured` and hung at the rebirth's place in Fall for good (no kinetics run, no hurtbox contacts; the
// 2026-12-28 playtest, 184232 bowser-fox 1258). A KO'd grabber needs nothing here: its Dead is no hold status, so the held one's own follow
// lets it go on the next tick (sm4sh_inhale_follow, sm4sh_capture_follow).
void sm4sh_capture_ko(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->captured && x->captured_by < 0) return;
    Entity *g = grabber_of(w, e);
    if (g && is_sm4sh_fighter(g) && sm4sh_cext(g)->catch_target == entity_index(w, e)) sm4sh_ext(g)->catch_target = -1;
    x->captured = 0;
    x->captured_by = -1;
}

bool sm4sh_inhale_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    const CaptureVictim *d = victim_def(status);
    if (d) return victim_enter(w, e, d);
    switch (status) {
    case S4ST_INHALED_PULL: {   // ref: msc script_1867 / 1868 (pre: the air, kinetic type 0x33; main: motion 0x2E)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, S4M_INHALED_PULL, 0.0F, 1.0F);
        const Entity *g = grabber_of(w, e);
        x->sf[0] = g ? (e->posture.pos.x - g->posture.pos.x) * (f32)g->posture.facing : 0.0F;
        x->sf[1] = g ? e->posture.pos.y - g->posture.pos.y : 0.0F;
        return true;
    }
    case S4ST_INHALED_EAT:   // ref: msc script_1871 / 1872: motion from instance int 0x11000005 at rate 3
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, S4M_INHALED_EAT, 0.0F, EAT_RATE);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    case S4ST_INHALED:   // ref: msc script_1875 / 1876: no motion (script_22(-1, 0, 1)); hidden (script_1874 / 1878's visibility)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, -1, 0.0F, 1.0F);
        x->frame = 0.0F;
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    }
    return false;
}

static f32 approach(f32 v, f32 t, f32 step) { return v < t ? (v + step < t ? v + step : t) : (v - step > t ? v - step : t); }

// The held fighter let go without a throw (the grabber hit out of its hold, the hold's time-out): out of the mouth into the capture's jump.
static void let_go(World *w, Entity *g, Entity *v)
{
    Sm4shExt *xv = sm4sh_ext(v);
    xv->captured = 0;
    xv->captured_by = -1;
    if (g && is_sm4sh_fighter(g) && sm4sh_ext(g)->catch_target == entity_index(w, v)) sm4sh_ext(g)->catch_target = -1;
    v->posture.pos.z = 0.0F;
    if (g) v->posture.pos.y = g->posture.pos.y > v->posture.pos.y ? g->posture.pos.y : v->posture.pos.y;
    sm4sh_change_status(w, v, S4ST_CAPTURE_JUMP);
}

// The caught fighter's RotN, relative to its place, in its pose now (sf[2..4]: the next frame places it by this one; sp_n 424 .. 447 within 0.1
// of the game's place by it, the frame's own pose 3.6 off at the motion's turns)
static void keep_rot(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    s16 rot = sm4sh_char(w, e)->joint_std[2];
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, e, m);
    if (rot < 0 || (u32)rot >= nb) return;
    x->sf[2] = m[rot].m[3][0] - e->posture.pos.x;
    x->sf[3] = m[rot].m[3][1] - e->posture.pos.y;
    x->sf[4] = m[rot].m[3][2] - e->posture.pos.z;
}

static void change_keeping_rot(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 k[3] = { x->sf[2], x->sf[3], x->sf[4] };
    sm4sh_change_status(w, e, status);
    x->sf[2] = k[0], x->sf[3] = k[1], x->sf[4] = k[2];
}

// The move phase of a caught fighter of the other captures: on the grabber's ThrowN (CAP_HOLD: its RotN there, by its pose now, as a thrown
// fighter's, sm4sh_capture_follow), or where it is (CAP_CLING: raised by its status's lift from its second frame, the grabber hung on it).
// Egg Lay (claim sm4sh.yoshi.egg-lay; yoshi sp_n, the FX sweep's run). 0xEC: the fighter goes where Yoshi's tongue had it a tick before (its
// RotN on ThrowN as the grabber stands: the same place as the plain hold's, kept on the floor while grounded; the stop energy shows the step),
// then from Yoshi's flag 0xF (SpecialN2's frame 6, 419) on the tongue itself 1.35 behind and 1.35 deeper, intangible, in the air from the next
// tick. Yoshi's flag 0x10 (frame 20, 433) lays it: Throw_Specifier 0's damage alone, 0xED 7.992 over its place, facing as Yoshi, flying on its
// own energies (gravity at 2.4273, the control energy at -0.7 braked by its air friction; its gravity and fall speed), landing in a slide
// braked by its ground friction, then out after 86 frames (Fall, 2.5 up). The egg article itself (item kind 54) is not made.
#define EGG_BACK 1.35F       // the tongue's place, x behind (along Yoshi's facing) and z
#define EGG_RISE 7.992F      // the lay's lift
#define EGG_VX (-0.7F)       // the egg's speeds as laid (x along Yoshi's facing, y)
#define EGG_VY 2.4273F
#define EGG_FRAMES 87.0F     // frames in the egg, counted from the lay's tick (Fox at 7.35 %: fitted, one recording)
#define EGG_OUT_XLU 10       // intangible out of it (519 .. 528)
#define EGG_OUT_VY 2.5F      // the break's jump
#define EGG_LOOP 13.0F       // the egg's wobble (its motion's frames)

static bool tongue_target(World *w, Entity *e, Entity *g, Vec3 *out)
{
    s16 rot = sm4sh_char(w, e)->joint_std[2];
    const s16 tn = sm4sh_char(w, g)->throw_node;
    Mat43 m[SM_MAX_BONES], gm[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, e, m), gn = sm4sh_pose_world(w, g, gm);
    if (rot < 0 || (u32)rot >= nb || tn < 0 || (u32)tn >= gn) return false;
    *out = v3(e->posture.pos.x + gm[tn].m[3][0] - m[rot].m[3][0], e->posture.pos.y + gm[tn].m[3][1] - m[rot].m[3][1],
              e->posture.pos.z + gm[tn].m[3][2] - m[rot].m[3][2]);
    return true;
}

// the egg's flight from the lay (0xED, entered): facing as the layer
static void egg_fly(World *w, Entity *e, s8 facing, bool article);

static void egg_start(World *w, Entity *e, Entity *g)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_status(w, e, 0xED);   // (facing as Yoshi: its init)
    x->motion_changed = 0;
    sm4sh_throw_now(w, g, 0);   // (Throw_Specifier 0's damage alone: 0xED keeps; yoshi sp_n 433, 7.35 %)
    x->captured = 0;
    x->captured_by = -1;
    sm4sh_ext(g)->catch_target = -1;
    egg_fly(w, e, g->posture.facing, true);
    sm4sh_arti_egg_make(w, g, e);   // (the egg article around it: sm4sh_art_inhale.c)
}

// Another game's Yoshi laid it (sm_xhit.h xg_egg): Smash 4's own egg, 0xED (the lift, the flight on its own energies, the landing's slide,
// the break after EGG_FRAMES), facing the layer, after the lay's damage. The egg article is Smash 4 Yoshi's (item kind 54, from his own
// files): none is made for another game's layer, and the fighter stays drawn (sf[2], sm4sh_inhale_hidden) in the pose it was held in
// (divergence sm4sh.yoshi.xg-egg-model)
void sm4sh_xg_egg(World *w, Entity *e, const XEggLay *lay)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_status(w, e, 0xED);
    if (x->status != 0xED) return;
    x->motion_changed = 0;
    x->captured = 0;
    x->captured_by = -1;
    e->posture.facing = lay->facing;
    egg_fly(w, e, lay->facing, false);
    const XHit *h = lay->hit;
    if (!h) return;
    e->fighter.percent += h->damage;   // (as a held hit's damage: no hit event, which this game's Resolve would take as a hit to resolve)
}

// Egg Lay holding another game's fighter (the boundary holds it on ThrowN, sm4sh_special_capture_foreign): the swallow and the lay are Yoshi's
// flags its own victim reads in its move phase (tongue_follow): from 0xF on (SpecialN2's frame 6) it is in the mouth, out of sight; 0x10 lays it
// with Throw_Specifier 0's damage alone, into its own game's egg (xg_egg). The holder's move phase, where its own victim's would read them
void sm4sh_egg_lay_xg(World *w, Entity *g)
{
    Sm4shExt *x = sm4sh_ext(g);
    if (!x->xg_special || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    if (entity_peer(v, g) || xg_held_by(w, v) != entity_index(w, g)) return;
    const CaptureRule *r = hold_rule(w, g);
    if (!r || r->action != 0xEC || grabber_rel(w, g) != r->last) return;
    if (sm4sh_sflag(x, 0x10)) {
        x->catch_target = -1;
        x->xg_special = 0;
        sm4sh_egg_lay_hit(w, g, v);
        return;
    }
    if (sm4sh_sflag(x, 0xF)) xg_hold_hide(w, v, true);
}

static void egg_fly(World *w, Entity *e, s8 facing, bool article)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 y = e->posture.pos.y + EGG_RISE;
    x->air_frames = 0;   // (counted again from the lay: yoshi sp_n 434 1)
    e->posture.pos.y = y;
    e->posture.pos.z = 0.0F;
    e->hit.body.state = SM_HURT_NORMAL;
    x->frame = 0.0F;
    x->end_override = EGG_LOOP;   // (the egg's motion reports end 13: yoshi sp_n 433 ..)
    x->sf[0] = 0.0F;   // (landed)
    x->sf[1] = 0.0F;   // (frames in the egg)
    x->sf[2] = article ? 0.0F : 1.0F;   // (no egg article drawn in its place: another game's layer)
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    Sm4shEnergy *gr = &x->en[S4_KE_GRAVITY], *ct = &x->en[S4_KE_CONTROL];
    memset(gr, 0, sizeof *gr);
    memset(ct, 0, sizeof *ct);
    gr->speed[1] = EGG_VY;
    gr->accel[1] = -sm4sh_fp(w, e, SM4SH_FP_GRAVITY);
    gr->limit[0] = -1.0F;
    gr->limit[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
    ct->speed[0] = EGG_VX * (f32)facing;
    ct->limit[0] = ct->limit[1] = -1.0F;
    ct->brake[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
}

// The tongue's move phase (0xEC).
static void tongue_follow(World *w, Entity *e, Entity *g, const CaptureRule *r)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shExt *xg = sm4sh_cext(g);
    if (grabber_rel(w, g) == r->last && sm4sh_sflag(xg, 0x10)) {
        egg_start(w, e, g);
        return;
    }
    Vec3 tg;
    if (!tongue_target(w, e, g, &tg)) return;
    Sm4shEnergy *st = &x->en[S4_KE_STOP];
    if (grabber_rel(w, g) == r->last && sm4sh_sflag(xg, 0xF)) {   // (on the tongue: 419 ..)
        if (x->sf[2] != 0.0F) sm4sh_set_situation(w, e, SM_AIR);
        else if (x->sf[3] != 0.0F) st->speed[0] = x->sf[4] - e->posture.pos.x, st->speed[1] = x->sf[5] - e->posture.pos.y;   // (the last step shown, 419 ..)
        x->sf[2] = 1.0F;
        e->posture.pos = v3(tg.x - EGG_BACK * (f32)g->posture.facing, tg.y, tg.z - EGG_BACK);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return;
    }
    // (pulled: last tick's place of the tongue, on the floor while grounded; yoshi sp_n 410 .. 418; its CapturePulledLw held at the end, 19)
    if (x->sf[3] == 0.0F) {
        const Sm4shMotionDef *md = sm4sh_motion_def(w, e, x->motion);
        if (md && md->end > 0.0F) x->frame = md->end;
    }
    if (x->sf[3] != 0.0F) {
        st->speed[0] = x->sf[4] - e->posture.pos.x;
        st->speed[1] = x->sf[5] - e->posture.pos.y;
        e->posture.pos.x = x->sf[4];
        if (e->situation != SM_GROUND) e->posture.pos.y = x->sf[5];
    }
    x->sf[3] = 1.0F;
    x->sf[4] = tg.x;
    x->sf[5] = tg.y;
}

static void victim_follow(World *w, Entity *e, Entity *g, const CaptureRule *r)
{
    Sm4shExt *x = sm4sh_ext(e);
    const CaptureVictim *d = victim_def(x->status);
    if (x->status == 0xEC) return;   // (the tongue: its move phase only, tongue_follow)
    if (r->mode == CAP_CLING && r->timed && !r->timed_victim && grabber_rel(w, g) == r->timed && sm4sh_cext(g)->status_age >= r->frames) {
        // (the hold's time-out with no next status: the grabber CatchCut, the fighter CaptureCut, as a grab's)
        x->captured = 0;
        x->captured_by = -1;
        sm4sh_ext(g)->catch_target = -1;
        victim_unlift(e);
        sm4sh_change_status(w, g, S4ST_CATCH_CUT);
        sm4sh_capture_cut(w, g, e);
        return;
    }
    if (r->mode == CAP_CLING) {
        if (d && d->lift > 0.0F && e->situation == SM_GROUND && x->sf[1] == 0.0F && x->status_frame > 0) {
            x->sf[1] = d->lift;
            e->posture.pos.y = x->sf[0] + d->lift;
        }
        cling_place(w, g, e, r);
        return;
    }
    s16 rot = sm4sh_char(w, e)->joint_std[2];
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, e, m);
    if (rot < 0 || (u32)rot >= nb) return;
    // (ThrowN as the grabber stands now, as the inhale's hold reads it: the joint of the last hit update is a frame old)
    Vec3 t = sm4sh_ext(g)->throw_joint;
    const s16 tn = sm4sh_char(w, g)->throw_node;
    Mat43 gm[SM_MAX_BONES];
    u32 gn = sm4sh_pose_world(w, g, gm);
    if (tn >= 0 && (u32)tn < gn) t = v3(gm[tn].m[3][0], gm[tn].m[3][1], gm[tn].m[3][2]);
    if (r->link && tn >= 0 && (u32)tn < gn) {
        // (the grabber out of the jostle's depth from the catch's next tick on: Bowser's -0.4 at 384, 0 at 385, koopa sp_s)
        if (grabber_rel(w, g) != r->capture || sm4sh_cext(g)->status_age > 0) g->posture.pos.z = 0.0F;
        if (r->timed && grabber_rel(w, g) == r->timed && sm4sh_cext(g)->status_age >= r->frames) {
            sm4sh_change_status(w, g, sm4sh_char(w, g)->msc_first + r->timed + 1);
            sm4sh_ext(g)->motion_changed = 0;
            if (r->timed_victim) {
                sm4sh_change_status(w, e, r->timed_victim);
                x->motion_changed = 0;
            }
        }
        // (the landing in the air from its second frame on, on the floor it landed on: koopa sp_s 465 ground, 466 .. situation 2 at y 0.01)
        if (r->last_air && grabber_rel(w, g) == r->last && sm4sh_cext(g)->status_age > 0 && g->situation == SM_GROUND) sm4sh_set_situation(w, g, SM_AIR);
        if (r->xlu && grabber_rel(w, g) == r->capture) g->hit.body.state = sm4sh_cext(g)->status_age < r->xlu ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        // the oriented link: the caught one's model takes ThrowN's unit axes (its x, y, z along ThrowN's, whatever its facing:
        // sm4sh_pose_root), placed so that its RotN stands on ThrowN; its position stands lz behind the model along ThrowN's z (Chomp:
        // the recorded hurtboxes sit on the link, the position 13.262 off them, wario sp_n 434)
        Mat43 root;
        sm4sh_pose_root(w, e, x->model_lr, &root);
        const f32 o[3] = { m[rot].m[3][0] - root.m[3][0], m[rot].m[3][1] - root.m[3][1], m[rot].m[3][2] - root.m[3][2] };
        f32 lo[3];   // (RotN's offset in the model's own axes, in world units)
        for (int i = 0; i < 3; i++) {
            const f32 *ri = root.m[i];
            f32 n2 = ri[0] * ri[0] + ri[1] * ri[1] + ri[2] * ri[2];
            lo[i] = n2 > 0.0F ? (o[0] * ri[0] + o[1] * ri[1] + o[2] * ri[2]) / sm_sqrtf(n2) : 0.0F;
        }
        f32 p[3] = { t.x, t.y, t.z };
        // (upright: the grabber's own axes, its model's unturned rows: the spit's place is ThrowN less (lo + lz) along them, wario sp_n 535 ..)
        Mat43 own;
        const bool up = d && d->upright;
        if (up) sm4sh_pose_root(w, g, sm4sh_cext(g)->model_lr, &own);
        for (int i = 0; i < 3; i++) {
            const f32 *ui = up ? own.m[i] : gm[tn].m[i];
            f32 n = sm_sqrtf(ui[0] * ui[0] + ui[1] * ui[1] + ui[2] * ui[2]);
            for (int k = 0; k < 3; k++) x->link_rot[i][k] = n > 0.0F ? ui[k] / n : (i == k ? 1.0F : 0.0F);
            for (int k = 0; k < 3; k++) p[k] -= lo[i] * x->link_rot[i][k];
        }
        x->link_off = v3(r->lz * x->link_rot[2][0], r->lz * x->link_rot[2][1], r->lz * x->link_rot[2][2]);
        x->linked = 1;
        e->posture.pos = v3(p[0] - x->link_off.x, p[1] - x->link_off.y, p[2] - x->link_off.z);
        return;
    }
    e->posture.pos.x += t.x - m[rot].m[3][0];
    e->posture.pos.y += t.y - m[rot].m[3][1];
    e->posture.pos.z += t.z - m[rot].m[3][2];
}

// The star (claim sm4sh.inhale.star): the swallowed fighter let go as a star (0xE5, no motion) at an offset from the grabber, flying along a
// direction at a speed falling by a step a frame for the rule's frames, then out of it (0xE4: DamageAir1, its gravity and stop energies at
// the exit speeds, the air friction on x) for a few frames, then Fall. The grabber's status's flag 0x12 lets it go (Kirby's SpecialNDrink
// at its frame 7, Dedede's SpecialNSpit at 5; the Drink's game script has no Throw_Applier: the game's code deals Throw_Specifier 0's damage,
// 10 x 1.05 both times). Fitted on kirby sp_n_copy / sp_n_spit (both the Drink: back and up at 62 degrees, 3.4 less 0.17 a frame, 10 frames:
// fighter_param_common 440; out with the star's last speed, one frame) and dedede sp_n_spit (ahead, 3.15 less 0.05, 30 frames: 462; out at
// 442 / 443's 0.73 / 2.3, four frames). The star article itself (Kirby's 23, Dedede's 1: its hitbox) is not made (sm4sh.inhale.star-article).
typedef struct {
    const char *fighter;
    u8 rel;                // the grabber's status (from msc_first) whose flag 0x12 lets go
    u8 exit_frames;        // frames in 0xE4
    u16 frames_cp;         // fighter_param_common: the frames in the star
    f32 ox, oy;            // the star's place from the grabber's (x along its facing)
    f32 dx, dy;            // its direction (x along the grabber's facing)
    f32 v0, step;          // its speed and the speed lost a frame
    f32 ex, ey;            // the exit speeds (0, 0: the star's last)
    f32 frames_adj;        // added to the param's frames (Kirby's spit flies 25 of 439's 30: fitted)
} StarRule;

static const StarRule kStars[] = {
    { "kirby", 0x15, 1, 440, 0.0F, 7.0F, -0.4694716F, 0.8829476F, 3.4F, 0.17F, 0.0F, 0.0F, 0.0F },
    // (Kirby's spit, SpecialNSpit on the hold's attack command: ahead, 2.8 less 0.05, 25 frames (fighter_param_common 439's 30 less 5: fitted);
    // out at 442 / 443's speeds, four frames; kirby sp_n_spit_a 477 .. 505)
    { "kirby", 0x16, 4, 439, 7.0F, 7.0F, 1.0F, 0.0F, 2.8F, 0.05F, 0.73F, 2.3F, -5.0F },
    { "dedede", 0x16, 4, 462, 10.0F, 8.0F, 1.0F, 0.0F, 3.15F, 0.05F, 0.73F, 2.3F, 0.0F },
};

static const StarRule *star_rule(const World *w, const Entity *g)
{
    if (!is_sm4sh_fighter(g)) return NULL;
    const Sm4shChar *c = sm4sh_char(w, g);
    for (u32 i = 0; i < sizeof kStars / sizeof *kStars; i++)
        if (!strcmp(kStars[i].fighter, c->base.name) && grabber_rel(w, g) == kStars[i].rel) return &kStars[i];
    return NULL;
}

// sf[0], sf[1]: the direction (world); sf[2] the speed; sf[3] the step; sf[4] the frames left; sf[5], sf[6] the exit speeds; sf[7] the exit's frames
static void star_start(World *w, Entity *g, Entity *v, const StarRule *r)
{
    Sm4shExt *xv = sm4sh_ext(v);
    const f32 lr = (f32)g->posture.facing;
    sm4sh_change_status(w, v, 0xE5);
    xv->motion_changed = 0;
    sm4sh_throw_now(w, g, 0);   // (Throw_Specifier 0's damage alone: 0xE5 keeps)
    // Kirby's Drink copies: instance flag 0x2000009A on and int 0x100000A4 the swallowed fighter's kind, which SpecialN's pre reads to go to the
    // copy's own status (kirby.mscsb script_2351: Fox's 9 -> 0x19B; claim sm4sh.kirby.copy). The spit (SpecialNSpit, 0x16) copies nothing: no hat
    // (kirby sp_n_spit_a 477 lists the star alone).
    if (!strcmp(r->fighter, "kirby") && r->rel == 0x15) {
        sm4sh_work_flag_set(w, g, 0x2000009Au, true);
        sm4sh_work_int_set(w, g, 0x100000A4u, (s32)sm4sh_char(w, v)->base.kind);
    }
    xv->captured = 0;
    xv->captured_by = -1;
    sm4sh_ext(g)->catch_target = -1;
    v->posture.pos.x = g->posture.pos.x + r->ox * lr;
    v->posture.pos.y = g->posture.pos.y + r->oy;
    v->posture.pos.z = 0.0F;
    xv->sf[0] = r->dx * lr, xv->sf[1] = r->dy;
    xv->sf[2] = r->v0, xv->sf[3] = r->step;
    xv->sf[4] = sm4sh_cp(w, g, r->frames_cp) + r->frames_adj;
    xv->sf[5] = r->ex * lr, xv->sf[6] = r->ey;
    xv->sf[7] = (f32)r->exit_frames;
    v->hit.body.state = SM_HURT_INTANGIBLE;
    sm4sh_arti_star_make(w, g, v, r->v0);   // (the star article on it, then the copy's hat: sm4sh_art_inhale.c)
    if (!strcmp(r->fighter, "kirby") && r->rel == 0x15) sm4sh_arti_hat_make(w, g);
}

// The star's move: its step along the direction; the last one leaves it (0xE4: the exit speeds as its energies, the next frame on).
static void star_move(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->frame += 1.0F;   // (no motion: the frame still counts, as 0xE2's)
    x->sf[2] -= x->sf[3];
    e->posture.pos.x += x->sf[0] * x->sf[2];
    e->posture.pos.y += x->sf[1] * x->sf[2];
    x->sf[4] -= 1.0F;
    if (x->sf[4] > 0.0F) return;
    f32 ex = x->sf[5], ey = x->sf[6], n = x->sf[7];
    if (ex == 0.0F && ey == 0.0F) ex = x->sf[0] * x->sf[2], ey = x->sf[1] * x->sf[2];
    sm4sh_change_status(w, e, 0xE4);
    x->sf[7] = n + 1.0F;   // (its main counts from this frame on: Fall the n-th frame after, kirby sp_n_copy 488, dedede sp_n_spit 519)
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    Sm4shEnergy *gr = &x->en[S4_KE_GRAVITY], *st = &x->en[S4_KE_STOP];
    memset(st, 0, sizeof *st);
    st->speed[0] = ex;
    st->limit[0] = st->limit[1] = -1.0F;
    st->brake[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION);
    gr->speed[1] = ey;
    gr->accel[1] = -sm4sh_fp(w, e, SM4SH_FP_GRAVITY);
    gr->stable[1] = sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED);
    sm4sh_energy_enable(e, S4_KE_STOP, true);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

// The move phase of a caught fighter (in place of its energies): the pull, or the place on the grabber's ThrowN (its RotN on the joint as
// the grabber stands this frame, by the RotN of the caught one's pose of the frame before: claim sm4sh.inhale.hold-place).
void sm4sh_inhale_follow(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status == 0xE5) {
        star_move(w, e);
        return;
    }
    Entity *g = grabber_of(w, e);
    if (!g || !is_sm4sh_fighter(g) || !sm4sh_inhale_holding(w, g) || sm4sh_cext(g)->catch_target != entity_index(w, e)) {
        if (victim_def(x->status)) {
            // (let go with no throw: no lower than the grabber's place, as the inhale's let_go; a hold point under the floor drops it out of the stage)
            if (g) e->posture.pos.y = g->posture.pos.y > e->posture.pos.y ? g->posture.pos.y : e->posture.pos.y;
            victim_release(w, g, e, e->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL);
        }
        else let_go(w, g, e);
        return;
    }
    const CaptureRule *r = hold_rule(w, g);
    if (x->status == 0xEC) {
        tongue_follow(w, e, g, r);
        return;
    }
    if (r->mode != CAP_INHALE) {
        victim_follow(w, e, g, r);
        return;
    }
    Sm4shExt *xg = sm4sh_ext(g);
    if (x->status == S4ST_INHALED_PULL) {
        const f32 tx = sm4sh_cp(w, g, r->cp), sx = sm4sh_cp(w, g, r->cp + 2u), sy = sm4sh_cp(w, g, r->cp + 3u);
        f32 nx = approach(x->sf[0], tx, sx), ny = approach(x->sf[1], r->ty, sy);
        if (nx == tx && ny == r->ty) {
            // arrived: in the mouth, and the grabber swallows (sp_n 424: both on the frame the step would reach the target)
            change_keeping_rot(w, e, S4ST_INHALED_EAT);
            x->motion_changed = 0;
            sm4sh_change_status(w, g, sm4sh_char(w, g)->msc_first + INHALE_SWALLOW);
            xg->motion_changed = 0;
            g->hit.body.state = SM_HURT_INTANGIBLE;   // (the grabber through its swallow: the probe's body status 2, sp_n 424 .. 447; no script sets it)
        } else {
            x->sf[0] = nx, x->sf[1] = ny;
            e->posture.pos.x = g->posture.pos.x + (f32)g->posture.facing * nx;
            e->posture.pos.y = g->posture.pos.y + ny;
            keep_rot(w, e);
            return;
        }
    }
    if (x->status == S4ST_INHALED) x->frame += 1.0F;   // (no motion: the frame still counts, as the recordings' show)
    const s16 tn = sm4sh_char(w, g)->throw_node;
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, g, m);
    if (tn >= 0 && (u32)tn < nb) {
        e->posture.pos.x = m[tn].m[3][0] - x->sf[2];
        e->posture.pos.y = m[tn].m[3][1] - x->sf[3];
        e->posture.pos.z = m[tn].m[3][2] - x->sf[4];
    }
    keep_rot(w, e);
}

// The caught fighter's main: swallowed once the grabber is in its hold (sp_n 448: 0xE2 on EatWait's first frame). The hold's time-out
// (the grabber's timer, sm4sh_hold_tick, run as a grab's; claim sm4sh.inhale.escape): the caught one gets out (CaptureCut), the grabber
// CatchCut; the Drink's and the Spit's flag 0x12 lets it go as the star (sm4sh.inhale.star). The other captures: a status's motion end
// (0xBC -> DamageFall, 0xE6 -> 0xE7).
bool sm4sh_inhale_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Entity *g = grabber_of(w, e);
    if (x->status == 0xE5) return true;   // (the star flies alone: its move, star_move)
    if (x->status == 0xE4) {   // (out of the star: Fall after its frames)
        x->sf[7] -= 1.0F;
        if (x->sf[7] <= 0.0F) sm4sh_change_status(w, e, S4ST_FALL);
        return true;
    }
    if (x->status == 0xED) {   // (in the egg: its wobble, the landing's slide, the break)
        if (x->frame >= EGG_LOOP) x->frame -= EGG_LOOP;   // (its motion has no animation: the frame counts, wrapping at 13)
        if (e->situation == SM_GROUND && x->sf[0] == 0.0F) {
            x->sf[0] = 1.0F;
            Sm4shEnergy *st = &x->en[S4_KE_STOP];
            memset(st, 0, sizeof *st);
            st->speed[0] = x->en[S4_KE_CONTROL].speed[0];
            st->limit[0] = st->limit[1] = -1.0F;
            st->brake[0] = sm4sh_fp(w, e, SM4SH_FP_GROUND_FRICTION);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            x->en[S4_KE_CONTROL].speed[0] = 0.0F;
            x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
        }
        x->sf[1] += 1.0F;
        if (x->sf[1] >= EGG_FRAMES) {
            sm4sh_change_status(w, e, S4ST_FALL);
            sm4sh_set_situation(w, e, SM_AIR);
            x->en[S4_KE_GRAVITY].speed[1] = EGG_OUT_VY;
            e->hit.body.intangible = EGG_OUT_XLU;
            e->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);
        }
        return true;
    }
    const CaptureVictim *d = victim_def(x->status);
    if (d) {
        if (d->on_end >= 0 && x->motion_ended) victim_release(w, g, e, d->on_end);
        else if (d->then >= 0 && x->motion_ended) sm4sh_change_status(w, e, d->then);
        else if (g && is_sm4sh_fighter(g) && hold_rule(w, g) && hold_rule(w, g)->mode == CAP_HOLD && sm4sh_cext(g)->catch_target == entity_index(w, e))
            victim_follow(w, e, g, hold_rule(w, g));   // (again after the grabber's main: its motion's change moves ThrowN this frame, ganon sp_s 417)
        return true;
    }
    if (!g || !is_sm4sh_fighter(g)) return true;
    const StarRule *sr = x->status == S4ST_INHALED && sm4sh_cext(g)->catch_target == entity_index(w, e) ? star_rule(w, g) : NULL;
    if (sr && sm4sh_sflag(sm4sh_cext(g), 0x12)) {
        star_start(w, g, e, sr);
        return true;
    }
    if (x->status == S4ST_INHALED && sm4sh_inhale_timed(w, g) && sm4sh_cext(g)->hold_t >= sm4sh_cext(g)->hold_limit) {
        // out as a grab's time-out: the grabber CatchCut, the fighter CaptureCut at its place on the floor (kirby sp_n_hold 628, sp_n_mash 477:
        // 0x3C / 0x42, Fox 0.065 ahead of Kirby's place and sliding off)
        x->captured = 0;
        x->captured_by = -1;
        sm4sh_ext(g)->catch_target = -1;
        // (where it was swallowed, at the grabber's height, in the air: the cut's air drift, 0.96; the grabber slides back 1.9 by its stop energy,
        // braked by its ground friction: kirby sp_n_hold 628 .. 629)
        e->posture.pos.y = g->posture.pos.y;
        sm4sh_change_status(w, g, S4ST_CATCH_CUT);
        sm4sh_capture_cut(w, g, e);
        Sm4shEnergy *st = &sm4sh_ext(g)->en[S4_KE_STOP];
        st->speed[0] = -1.9F * (f32)g->posture.facing;
        st->brake[0] = 2.0F * sm4sh_fp(w, g, SM4SH_FP_GROUND_FRICTION);   // (0.0986 a tick for Kirby: twice his friction, as the grab's cut slide)
        sm4sh_energy_enable(g, S4_KE_STOP, true);
        return true;
    }
    if (x->status == S4ST_INHALED_EAT && sm4sh_inhale_holding(w, g) && grabber_rel(w, g) >= INHALE_EAT_WAIT) change_keeping_rot(w, e, S4ST_INHALED);
    return true;
}

// In Smash 4 Yoshi's mouth: his grab's fighter from the hold to the throw's release, the pull on the tongue shown. Cemu's frames of
// throw_yoshi_f: Fox drawn through the pull (405 .. 407), gone once Yoshi holds (CatchWait from 407: 408 .. 432) and through the throw's
// swallowed part (Thrown, 433 .. 445), back at its launch (448); claim sm4sh.yoshi.grab-hidden. Told by Yoshi's status, as our victim's
// CapturePulled runs on to 426 where the game's own Yoshi capture (0xEE) gives way to its hold (0xEF) at 407. Another game's fighter in his
// mouth is hidden by the boundary (xg_hold_hide, sm4sh_damage.c), as Ultimate's own victims are (ult_body_unseen).
static bool in_yoshi_mouth(const World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->status != S4ST_CAPTURE_PULLED && x->status != S4ST_CAPTURE_WAIT && x->status != S4ST_CAPTURE_DAMAGE && x->status != S4ST_THROWN) return false;
    if (x->captured_by < 0 || x->captured_by >= w->nentities) return false;
    const Entity *g = &w->entities[x->captured_by];
    if (!is_sm4sh_fighter(g)) return false;
    const Sm4shChar *c = sm4sh_char(w, g);
    if (!c || !c->base.name || strcmp(c->base.name, "yoshi")) return false;
    const s32 gs = sm4sh_cext(g)->status;
    return x->status == S4ST_THROWN || gs == S4ST_CATCH_WAIT || gs == S4ST_CATCH_ATTACK || gs == S4ST_THROW;
}

bool sm4sh_inhale_hidden(const World *w, const Entity *e)
{
    // (swallowed; in Egg Lay's egg or the spat star (0xE5), whose articles are drawn in its place: sm4sh_art_inhale.c. The game hides the
    // fighter in the star: playtest 2026-12-20, a fighter Dedede spat drawn in its bind pose, the status having no motion)
    return is_sm4sh_fighter(e) && (sm4sh_cext(e)->status == S4ST_INHALED || (sm4sh_cext(e)->status == 0xED && sm4sh_cext(e)->sf[2] == 0.0F) || sm4sh_cext(e)->status == 0xE5 ||
                                   in_yoshi_mouth(w, e));
}

bool sm4sh_egg_lay_inside(const Entity *e) { return is_sm4sh_fighter(e) && sm4sh_cext(e)->status == 0xED; }

// A hit on the egg's fighter (sm4sh_damage.c) brings the break nearer by EGG_HIT_FRAMES frames a point of the hit's whole damage (before the
// egg's share): sp_yoshi_n_egg_hit's 14.7 at frame 58 of the egg breaks it at 66, not 86 (20 sooner); _jab's 3.15 at 57 at 82 (4 sooner). Tier 4,
// fitted to those two (the game's counter is native code; Ultimate's is a clatter taken down by twice the damage, ult.yoshi.egg-hit); claim
// sm4sh.yoshi.egg-hit
#define EGG_HIT_FRAMES 1.4F
void sm4sh_egg_lay_damage(World *w, Entity *e, f32 dealt)
{
    (void)w;
    if (!sm4sh_egg_lay_inside(e)) return;
    sm4sh_ext(e)->sf[1] += EGG_HIT_FRAMES * dealt;
}

// A tick of the egg's fighter's stop: the counter goes on (the break comes on the stop's end when it is due by then: sp_yoshi_n_egg_hit, the stop
// 491 .. 498, out at 499; the egg's frame holds meanwhile, sm4sh_art_inhale.c)
void sm4sh_egg_lay_stop_tick(Entity *e)
{
    if (sm4sh_egg_lay_inside(e)) sm4sh_ext(e)->sf[1] += 1.0F;
}

bool sm4sh_capture_victim(const Entity *v) { return is_sm4sh_fighter(v) && sm4sh_cext(v)->captured && victim_def(sm4sh_cext(v)->status) && sm4sh_cext(v)->status != 0xE5; }

// A fighter held in one of the other captures by `atk` (its hits on it: the damage and the stop, no reaction).
bool sm4sh_capture_held_by(const World *w, const Entity *v, const Entity *atk)
{
    if (!is_sm4sh_fighter(v)) return false;
    const Sm4shExt *x = sm4sh_cext(v);
    return x->captured && victim_def(x->status) && x->captured_by == entity_index(w, atk);
}

// A throw's hit on it deals its damage only (the status stays: Flame Choke's slam).
bool sm4sh_capture_throw_keeps(const World *w, const Entity *v)
{
    (void)w;
    if (!is_sm4sh_fighter(v)) return false;
    const CaptureVictim *d = victim_def(sm4sh_cext(v)->status);
    return d && d->throw_keep;
}

// The throw lets go of a fighter of the other captures: where it is (back on the floor out of a lifted status), true; false for any other.
bool sm4sh_capture_throw_place(World *w, Entity *g, Entity *v)
{
    if (!is_sm4sh_fighter(v)) return false;
    Sm4shExt *xv = sm4sh_ext(v);
    const CaptureVictim *d = victim_def(xv->status);
    if (!d) return false;
    hold_flag_off(w, g);
    victim_unlift(v);
    v->posture.pos.z = 0.0F;
    // (out of an oriented link: its HipN on the thrower's ThrowN as the tick ends, the launch's pose, no move this tick: sm4sh_capture_hip_place)
    const bool hip = xv->linked && g;
    xv->linked = 0;
    // (into Thrown first, as a throw's: the launch reads it, ganon sp_hi 458's prev_state 0x44, its launch an air one at 45 degrees; not out of
    // Chomp's spit, wario sp_n 544's prev_state 0xE8)
    if (!d->direct) sm4sh_change_status(w, v, S4ST_THROWN);
    if (hip) {
        xv->hip_place = (s8)(entity_index(w, g) + 1);
        xv->hip_tick = w->tick;
    }
    // (and out of the jostle for the hit's 8 ticks: Falcon Dive's thrower stands in it, captain sp_hi 411 .. 414 no push; not out of an oriented
    // link, whose pair pushes at once: koopa sp_s 474, +-0.4)
    if (!xv->hip_place) {
        xv->j_ign = 8;
        xv->j_skip = 1;
    }
    return true;
}

// The release of an oriented link's throw (the thrown fighter's move phase on the throw's tick): its HipN, in the launch's pose, on the
// thrower's ThrowN as it stands at the tick's end (after the thrower's move and motion), and no move of its own that tick (its launch's
// first speed shows unspent). Flying Slam's landing throw (koopa sp_s 473: Fox 1.574 / 6.758 off ThrowN), Chomp's spit (wario sp_n 544:
// 1.48 / 6.64; Fox's HipN in DamageFly's frame 0). True when it placed the fighter.
bool sm4sh_capture_hip_place(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->hip_place) return false;
    const s32 gi = x->hip_place - 1;
    x->hip_place = 0;
    if (x->hip_tick != w->tick) return false;   // (thrown after this tick's move, in the hit phases: placed then, sm4sh_capture_hip_after)
    if (gi < 0 || gi >= w->nentities || !is_sm4sh_fighter(&w->entities[gi])) return false;
    Entity *g = &w->entities[gi];
    const s16 tn = sm4sh_char(w, g)->throw_node, hip = sm4sh_char(w, e)->joint_std[3];
    Mat43 gm[SM_MAX_BONES], m[SM_MAX_BONES];
    u32 gn = sm4sh_pose_world(w, g, gm), nb = sm4sh_pose_world(w, e, m);
    if (tn < 0 || (u32)tn >= gn || hip < 0 || (u32)hip >= nb) return false;
    e->posture.pos.x = gm[tn].m[3][0] - (m[hip].m[3][0] - e->posture.pos.x);
    e->posture.pos.y = gm[tn].m[3][1] - (m[hip].m[3][1] - e->posture.pos.y);
    e->posture.pos.z = 0.0F;
    return true;
}

// A throw out of an oriented link resolved in the hit phases (a game script's Throw_Applier: Chomp's spit, after the moves): placed at once,
// the launch's pose on ThrowN as the tick ends, with no move of its own (the next tick's move is its first).
void sm4sh_capture_hip_after(World *w, Entity *v)
{
    if (!is_sm4sh_fighter(v)) return;
    Sm4shExt *x = sm4sh_ext(v);
    if (!x->hip_place) return;
    const u8 keep = (u8)x->hip_place;
    if (sm4sh_capture_hip_place(w, v)) x->hip_place = (s8)keep;   // (again in this tick's move phase if it is still to come)
}

// The grabber's CatchModule natives (its MSC's catch statuses): sys 0x2A 0 holding, 0x2A 1 the held object (an id the MSC keeps and gives
// back to sys 0x21 0x19: the held fighter's status). Ref: ganon.mscsb script_2432 (Flame Choke's drop: script_19(held, 0x4C)).
bool sm4sh_capture_sys(World *w, Entity *e, u32 id, const u32 *a, u32 n, u32 *ret)
{
    u32 sel = n ? a[0] : 0;
    const CaptureRule *r = hold_rule(w, e);
    if (!r || r->mode == CAP_INHALE) return false;
    Sm4shExt *x = sm4sh_ext(e);
    Entity *v = x->catch_target >= 0 && x->catch_target < w->nentities ? &w->entities[x->catch_target] : NULL;
    if (id == 0x12 && sel == 4 && n >= 2) {   // MotionModule::set_rate, 0 too (Flame Choke's catch stops SpecialSStart: ganon sp_s 416, rate 0)
        memcpy(&x->rate, &a[1], sizeof x->rate);
        *ret = 0;
        return true;
    }
    if (id == 0x12 && sel == 0x26 && n >= 2) {   // MotionModule::change_motion_inherit_frame (Confusion's catch: 0x21F -> 0x221 at its frame 11, mewtwo sp_s 406)
        sm4sh_change_motion_inherit(w, e, (s32)a[1], x->frame, x->rate);
        *ret = 0;
        return true;
    }
    if (id == 0x14 && sel == 3 && n >= 4) {   // PostureModule::set_pos (Dark Dive's throw steps back 7, then on 14: ganon sp_hi 458)
        memcpy(&e->posture.pos.x, &a[1], 4);
        memcpy(&e->posture.pos.y, &a[2], 4);
        *ret = 0;
        return true;
    }
    if (id == 0x2A && sel == 0) {
        *ret = v != NULL;
        return true;
    }
    if (id == 0x2A && sel == 1) {
        *ret = v ? CAPT_OBJ + (u32)x->catch_target : 0;
        return true;
    }
    // WorkModule 0x14: a status flag's test that turns it off (Confusion's end on its game script's flag 0xD, once: mewtwo.mscsb script_2295;
    // the motion's end after it still ends the status, mewtwo sp_s 454)
    if (id == 0x16 && sel == 0x14 && n >= 2 && (a[1] >> 24) == 0x21) {
        *ret = sm4sh_sflag(x, (int)(a[1] & 0xFFFFFF));
        sm4sh_sflag_set(x, (int)(a[1] & 0xFFFFFF), false);
        return true;
    }
    // AttackModule's throw of the held object (sys 0x2E 0x271D: Throw_Specifier a[1]'s hit, then the object falls; ref: mewtwo.mscsb script_2295,
    // Confusion's end at its flag 0xD: the 1 % of Throw_Specifier 0, no launch, Fox in DamageFall where the hold had him, mewtwo sp_s 430)
    if (id == 0x2E && sel == 0x271D && n >= 2) {
        *ret = 0;
        if (v && is_sm4sh_fighter(v) && victim_def(sm4sh_cext(v)->status)) {
            victim_follow(w, v, e, r);
            sm4sh_throw_now(w, e, a[1]);
            if (sm4sh_cext(v)->captured) victim_release(w, e, v, S4ST_DAMAGE_FALL);
            // (the game's fall starts 1.25 / 3.12 off the held place: divergence sm4sh.mewtwo.confusion-release-place)
        }
        return true;
    }
    if (id == 0x21 && sel == 0x19 && n >= 3) {
        *ret = 1;
        // (into another of the capture's statuses it stays held: Chomp's spit, BittenWarioEnd; any other lets it go)
        if (v && a[1] == CAPT_OBJ + (u32)x->catch_target && is_sm4sh_fighter(v)) {
            if (victim_def((s32)a[2])) sm4sh_change_status(w, v, (s32)a[2]);
            else victim_release(w, e, v, (s32)a[2]);
        } else if (v && a[1] == CAPT_OBJ + (u32)x->catch_target && !victim_def((s32)a[2])) {
            // another game's fighter let go out of the capture: launched by the move's Throw_Specifier 0 when one is set (Koopa Klaw's, the throw's
            // own numbers: sm4sh_throw_now), else dropped (sm_xhit.h)
            if (x->throw_set) sm4sh_throw_now(w, e, 0);
            if (x->catch_target >= 0) {
                x->catch_target = -1;
                x->xg_special = 0;
                xg_let_go(w, e, v, XREL_DROP);
            }
        }
        return true;
    }
    return false;
}

// The hold's walk and turn (Kirby's and King Dedede's 0x15E and 0x164 / 0x165): their status scripts turn their specializer's native on in the
// init (Kirby's sys21(0x40C, 0), scripts 2385 / 2409; Dedede's sys21(0x3EA, 0), 2394 / 2422) and off at the exit; the game's code under it walks
// the walk (EatWalk 0x265, sm4sh_walk_hold_*: the common walk's speed toward the stick, its top Kirby's walk speed, 0.93, King Dedede's 0.62 for
// his 0.98, fitted: dedede sp_n_hold_walk 476 .. 514 run at 0.6327 of the walk speed, every tick; the 0.62's source is not found) and flips the turn's facing at its start (kirby sp_n_hold_walk 510, dedede 515: facing
// -1 on the turn's first tick, the motion 0x281 the script sets after). Claim sm4sh.inhale.hold-walk.
#define HOLD_WALK_REL 0xC
#define HOLD_WALK_MOTION 0x265
#define DEDEDE_HOLD_WALK_TOP 0.62F
static int hold_walker(const World *w, const Entity *e, s32 *turn_rel)
{
    if (!is_sm4sh_fighter(e)) return 0;
    const char *n = sm4sh_char(w, e)->base.name;
    if (!strcmp(n, "kirby")) return *turn_rel = 0x12, 0x40C;
    if (!strcmp(n, "dedede")) return *turn_rel = 0x13, 0x3EA;
    return 0;
}

bool sm4sh_inhale_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    s32 turn_rel;
    u32 sel = hold_walker(c->w, c->e, &turn_rel);
    if (!sel || id != 0x21 || n < 2 || a[0] != sel) return false;
    *ret = 0;
    if (a[1] != 0) return true;
    s32 r = grabber_rel(c->w, c->e);
    if (r == HOLD_WALK_REL) {
        sm4sh_change_kinetic(c->w, c->e, S4KT_MOTION_LOOP);
        sm4sh_walk_hold_init(c->w, c->e, HOLD_WALK_MOTION, sel == 0x3EA ? DEDEDE_HOLD_WALK_TOP : sm4sh_fp(c->w, c->e, SM4SH_FP_WALK_MAX));
    } else if (r == turn_rel) {
        c->e->posture.facing = -c->e->posture.facing;
        s32 t = sm4sh_cext(c->e)->catch_target;   // (the one inside turns with it: kirby sp_n_hold_walk p1 facing 1 from 511, a tick later in the game)
        if (t >= 0 && t < c->w->nentities) c->w->entities[t].posture.facing = -c->w->entities[t].posture.facing;
        // (the walk's speed is not carried into the turn, as the pre's type 6 would carry it: the game stands from the turn's first tick, kirby 510)
        memset(sm4sh_ext(c->e)->en[S4_KE_STOP].speed, 0, sizeof sm4sh_ext(c->e)->en[S4_KE_STOP].speed);
    }
    return true;
}

void sm4sh_inhale_exec(World *w, Entity *e)
{
    s32 turn_rel;
    if (hold_walker(w, e, &turn_rel) && grabber_rel(w, e) == HOLD_WALK_REL && sm4sh_cext(e)->motion == HOLD_WALK_MOTION) sm4sh_walk_hold_exec(w, e);
}
