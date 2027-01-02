// sm4sh_damage.c — Smash 4's hit resolution: staleness, knockback, hitlag, hitstun, the launch, DI and
// SDI, shield hits, clanks, grabs and throws, the KO, and the reaction statuses a hit sets (Damage,
// DamageAir, DamageFly, GuardDamage, ReboundStop / Rebound, CapturePulled, Thrown, Dead, Standby).
//
// There is no decomp and the resolution is native code (cross_f.rpx, no symbols). The formulas are the
// community's (ssbwiki Knockback / Hitlag / Hitstun / DI pages, KuroganeHammer's calculator; claims
// sm4sh.kb.*, sm4sh.hitlag, sm4sh.hitstun, sm4sh.launch.*, sm4sh.di.*), with the constants from
// fighter_param_common.bin where a field holds them (CP_* below, the community labels beside them), and
// every one checked value for value against the Cemu probe's damage records (tests/sm4sh/hits_*.txt).
// Ultimate's module (engine/games/ultimate/ult_damage.c) is the pattern for the structure.
#include <stdio.h>
#include <string.h>

#include "sm_param.h"
#include "sm4sh_item.h"
#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_pikmin.h"
#include "sm4sh_weapon.h"
#include "sm4sh_motion.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"

// fighter_param_common.bin fields (community labels, gen/sm4sh_param_labels.h).
enum {
    CP_HITSTUN_MUL = 15,          // 0.4
    CP_LAUNCH_SPEED_MUL = 37,     // 0.03
    CP_CROUCH_HITLAG_MUL = 76,    // "Crouching Hitlag Multiplier" 0.67
    CP_CROUCH_KB_MUL = 77,        // "Crouching Knockback Multiplier" 0.85
    CP_DAMAGE_NO_CATCH = 115,     // 54: the regrab lockout a damage status sets (msc script_869, int 0x12000073)
    CP_FLY_SE_M = 0x14B,          // 90: the knockback from which the launch sound is M (msc script_799, 0x200014B)
    CP_FLY_SE_L = 0x14C,          // 180: from which it is L
    CP_FLY_SE_DIST = 0x14D,       // 15, 15, 15: the distance flown before the S, M, L sound plays (0x14D .. 0x14F; the game's code)
    CP_GRAB_BREAK_AIR_SPEED = 241,   // "H Speed on Jump Grab Break" 1.2: a release in the air's drift (within the air speed)
    CP_CAPTURE_JUMP_CANCEL = 233,    // 30: the jump out of a special's capture takes the air group from this frame (msc script_1125, int 0x120000E9)
    CP_SPECIAL_CLATTER = 477,        // 155: a special capture's clatter frames (msc script_1964, float 0x20001DD; claim sm4sh.reflet.nosferatu)
    CP_SDI_STICK = 78,            // "Input Distance Threshold for Smash DI" 0.7
    CP_SDI_FRAMES = 79,           // "Cardinal Direction Change {SDI}" 4
    CP_SDI_DIST = 80,             // "Smash DI Distance" 2
    CP_ASDI_DIST = 81,            // "Automatic Smash DI Distance" 0.65
    CP_RAGE_MAX = 163, CP_RAGE_HI = 164, CP_RAGE_LO = 165,   // 1.15, 150, 35
    CP_SHIELD_HP = 194,           // 50
    CP_SHIELD_MIN_SIZE = 195,     // "Final Shield Size (Shield Health 0)" 0.15
    CP_SHIELD_DEC = 199,          // "Shield Damage per Frame" 0.13
    CP_SHIELD_REGEN = 200,        // "Shield Recover per Frame" 0.08
    CP_SHIELD_DAMAGE_MUL = 202,   // 1.19
    CP_SHIELD_DAMAGE_ADD = 203,   // 0
    CP_SHIELDSTUN_MUL = 204,      // 0.58
    CP_SHIELDSTUN_ADD = 205,      // 4
    CP_FURAFURA_TIME = 134,       // 400: the shield break's dizzy frames ("Base Shield Break Time")
    CP_FURAFURA_DEC = 136,        // 1 a frame
    CP_FURAFURA_MASH = 137,       // 3 a mashed input
    CP_SHIELD_BREAK_HP = 201,     // 25: the shield's health after a break
    CP_FURAFURA_XLU = 785,        // 31: FuraFuraStand's intangible frames (+ 1)
    CP_JUST_FRAMES = 213,         // 4: the perfect shield's frames at the guard's start (x fighter float 249)
    CP_JUST_ACT = 214,            // 5: the frames after a perfect shield that GuardOff can attack out of
    CP_JUST_STUN_MUL = 215,       // 0.66: the perfect shield's shieldstun on the dealt term
    CP_JUST_PUSH_MUL = 216,       // 0.15: the perfect shield's push
    CP_SHIELD_PUSH_MUL = 208,     // 0.09: the shielder's push per shieldstun frame (fitted, claim sm4sh.guard.push)
    CP_SHIELD_SIZE_MUL = 211,     // "Shield Size Multiplier" 1.05
    CP_ATTACKER_PUSH_MUL = 217,   // "Shield Attacker Pushback" 0.04
    CP_ATTACKER_PUSH_ADD = 218,   // 0.025
    CP_ATTACKER_PUSH_BRAKE = 220, // 1.1 (the attacker's push brakes by its ground friction x this; fitted)
    CP_TUMBLE_GRAVITY_BASE = 280, // 0.075
    CP_TUMBLE_GRAVITY_MUL = 281,  // 5
    CP_WSET_GRAVITY = 842,        // 0.087: a weight-set hit's fall (claim sm4sh.hit.weight-set-gravity)
    CP_WSET_FRAMES = 844,         // 10: its frames
    CP_DI_MAX = 282,              // 0.17 rad
    CP_LSI_MAX = 283,             // 1.095
    CP_LSI_MIN = 284,             // 0.92
    CP_DAMAGE_AIR_BRAKE = 290,    // 0.051
    CP_AUTOSTAND_TIME = 91,       // 220: the frames a knocked-down fighter lies before it stands up by itself (msc script_935)
    CP_SLIP_RATE_MAX = 140, CP_SLIP_RATE_MIN = 141,   // 0.12, 0.02: a hit's trip chance before the hitbox's own rate (claim sm4sh.damage.slip)
    CP_SLIP_FRAMES = 142,         // 60: SlipWait's frames, and the frames after a trip in which no hit trips again (msc scripts 1935, 1939: int 0x1200008E)
    CP_DOWN_STICK_Y = 92,         // 0.2: the stick up that stands a tripped / lying fighter up (msc script_1941)
    CP_DOWN_STICK_X = 93,         // 0.2: the stick across that rolls it (msc script_1941)
    CP_SAVING_FRAME = 482, CP_SAVING_BASE = 483,   // 6, 5: the crumple's motion slows from this frame to this many frames over the stun (msc script_2234)
    // the sleep's frames (msc script_860, the init line of FuraSleepLoop and its fall): base 343 (10) + 345 (30) x sys 8 (0) + 344 (10) x (3 - sys 0x25
    // 0xB) + 346 (25) x the hit's knockback + 347 (1) x the percent, x sys 8 (1), x common 350 (3) for effect 10 (no Smash 4 box seen with it: not taken), x fighter float 254; 348 (1) off a
    // frame, 349 (8) a mashed input (ControlModule 0xE 6). The natives read 0, 0 and 1 in the recording (sp_purin_hi_hit 488; claim sm4sh.damage.sleep)
    CP_SLEEP_BASE = 343, CP_SLEEP_B = 344, CP_SLEEP_A = 345, CP_SLEEP_KB = 346, CP_SLEEP_PCT = 347, CP_SLEEP_DEC = 348, CP_SLEEP_MASH = 349,
    // the bury (msc script_1770, Bury's init): its frames base 367 (10) + 369 (30) x sys 8 (0) + 368 (15) x (3 - sys 0x21 0x1B) + 370 (1.5) x the
    // hit's knockback + 371 (0.5) x the percent, x fighter float 254; 372 (1) off a frame, 373 (8) a mashed input (ControlModule 0xE 6). The sink
    // takes 366 (3) frames, the jump out fighter float 0x158 x 374 (1.2) up, the air group from its frame 375 (12). Claim sm4sh.damage.bury
    CP_BURY_SINK_FRAMES = 366, CP_BURY_BASE = 367, CP_BURY_B = 368, CP_BURY_A = 369, CP_BURY_KB = 370, CP_BURY_PCT = 371, CP_BURY_DEC = 372,
    CP_BURY_MASH = 373, CP_BURY_JUMP_MUL = 374, CP_BURY_JUMP_CANCEL = 375,
    // the flower (claim sm4sh.damage.flower): 1 % (530) each time its frame count passes 531 (20), counted outside the stops; its frames, the box's
    // damage x 535 (40) up to 534 (3000), lose 532 (1) a frame and 533 (16) a mashed input
    CP_FLOWER_DAMAGE = 530, CP_FLOWER_EVERY = 531, CP_FLOWER_DEC = 532, CP_FLOWER_MASH = 533, CP_FLOWER_MAX = 534, CP_FLOWER_MUL = 535,
};
// (the jump out of the ground multiplies fighter float 0x158, the full jump's speed derived from its height (claim sm4sh.jump.height-to-speed): Fox's
// 3.7419 read in vic_murabito_lw4_bury 501, 4.4903 / 1.2)
enum { FP_RAPID_REBOUND_COUNT = 88 };   // "Number of grounded hitbox connects before Pushback" (5; claim sm4sh.attack.rapid-rebound)
#define RAPID_REBOUND_SPEED 0.55F   // the rapid jab's push back past that count (measured: no file field found that holds it; Ultimate's attack_100_rebound_speed is the same)
enum { FP_SAVING_STUN_MUL = 254 };
enum { FP_BURY_MOTION = 181 };   // the fighter's int "Buried Animation Type": the bury's motion height (msc script_1770, fighter int 0x130000B5)   // 1: the fighter's own multiplier of the crumple's stun (msc script_2234, fighter float 0xFE)
// The crumple's stun by the attack level (1, 2): the native that writes status int 0x11000011 is not read; recorded on Fox (claim sm4sh.damage.crumple)
static const s32 kSavingStun[2] = { 38, 38 };
// The knockdown's options (claim sm4sh.damage.down-inputs): the intangible frames of the get-up roll (forward, back) and of the get-up attack,
// measured on Fox (the first frames of the motion; other fighters' are not measured)
#define DOWN_ROLL_F_XLU_FRAMES 19.0F
#define DOWN_ROLL_B_XLU_FRAMES 24.0F   // (face down; face up 20: nrm_kd_u_gright)
#define DOWN_ROLL_BU_XLU_FRAMES 20.0F
#define DOWN_ATTACK_XLU_FRAMES 22.0F   // (28 ticks in the recording: the hit stop of 6 ticks in the middle)
#define DOWN_STAND_XLU_FRAMES 22.0F   // DownStand's intangible frames (recorded: roy_down 752..773; claim sm4sh.damage.down-stand)
#define GROUND_BOUNCE_KEEP 0.8F   // the launch into the floor from the floor, turned up (fitted: the parameter is not read; claim sm4sh.damage.ground-bounce)
#define DOWN_FACE_DOWN_FROM 5.5F  // DamageFall's frame (wrapped at 30) from which the landing is face down (fitted, claim sm4sh.damage.down-face)

static f32 cp(World *w, Entity *e, u32 k) { return sm4sh_cp(w, e, k); }
// The statuses of a fighter lying on the floor that a hit finds as such (claims sm4sh.damage.down-hit, sm4sh.damage.down-damage)
static bool lying(s32 s) { return s == S4ST_DOWN_WAIT || s == S4ST_DOWN_WAIT_CONTINUE || s == S4ST_DOWN_DAMAGE; }
static f32 fp(World *w, Entity *e, u32 k) { return sm4sh_fp(w, e, k); }

// --- staleness ------------------------------------------------------------------------------------------
// The attacker's queue (Hits.stale, newest at next-1): the last 9 moves that connected, each with the use
// (attack instance) it came from. A move not in it deals 1.05x (the freshness bonus); each earlier use at
// recency k takes kStale[k] off; entries from the hitting use itself don't count (claim
// sm4sh.stale.instance: Fox's second laser of one SpecialN hits fresh after the first did, the next
// SpecialN's laser at 1 - 0.08 - 0.07594). A weapon's hits go into its owner's queue, as the move that
// fired it (sm4sh_weapon.h).
#define STALE_LEN 9
static const f32 kStale[STALE_LEN] = { 0.08F, 0.07594F, 0.06782F, 0.06028F, 0.05274F, 0.04462F, 0.03766F, 0.02954F, 0.022F };

f32 sm4sh_stale_mul(const Entity *atk, s32 move, u32 instance)
{
    const StaleQueue *q = &atk->hit.stale;
    f32 mul = 1.0F;
    bool any = false;
    u32 cur = q->next != 0 ? q->next - 1u : STALE_LEN - 1u;
    // (the hitting use's own entries take no place: Fox's lasers of one blaster use hit Ness at 614, 633 and 643 with a reflected laser's
    // use between the first two, and the third is staled 0.92, that use counted as the newest, not 0.924 behind the second laser's entry;
    // nrm_ness_fsmash_lasers, claim sm4sh.stale.reflected-spawner)
    for (u32 k = 0, i = 0; i < STALE_LEN; i++) {
        const StaleEntry *s = &q->e[cur];
        cur = cur != 0 ? cur - 1u : STALE_LEN - 1u;
        if (s->instance == instance + 1u && s->move == move) continue;
        if (s->instance && s->move == move) {
            mul = mul - kStale[k];
            any = true;
        }
        k++;
    }
    return any ? mul : 1.05F;
}

// The fighter whose queue a hitbox's hit uses: an attacking fighter's own, a weapon's owner's (as credited).
static const Entity *stale_owner(const World *w, const Entity *atk)
{
    if (atk->kind != SM_KIND_ARTICLE) return atk;
    s32 f = article_credit(w, entity_index(w, atk));
    // (credited to another game's fighter, a reflect's: its queue is its game's; the weapon's own stands in)
    return f >= 0 && w->entities[f].game == atk->game ? &w->entities[f] : atk;
}

// A hitbox's damage multiplier: staleness, and a weapon's reflect multiplier.
// An item's attack (Mega Man's Metal Blade) is not staled, takes no fresh-move bonus and is not queued (Fox's 3.0 of a box of 3 at 0%,
// sp_rockman_n_hit 432; claim sm4sh.rockman.blade-box).
static bool item_attack(const World *w, const Entity *atk)
{
    if (!sm4sh_is_weapon(atk)) return false;
    if (sm4sh_cwext(atk)->mitem) return true;   // (a match item: the Beam Sword thrown into Mario 14.7556, item_sword_smash 1197)
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, atk);
    if (d && d->resident) return true;   // (Duck Hunt's duck, an item of kind 268: its shots 1.8 each, stale 1, sp_duckhunt_s_shoot_land 425 / 433 / 436)
    return d && (d->art == S4ART_BLADE || d->art == S4ART_LBOMB || d->art == S4ART_TURNIP || d->art == S4ART_SGRENADE);   // (and Link's bomb's blast: 5.0 on Link and Fox, sp_link_lw_pull 535, lw_throw_hit 463;
                                                                                             // Peach's turnip: sp_peach_lw_item_hit*)
}

static f32 hit_mul(const World *w, const Entity *atk, const Hitbox *hb, f32 *stale)
{
    f32 s;
    if (!sm4sh_pikmin_stale(w, atk, &s)) s = item_attack(w, atk) ? 1.0F : sm4sh_stale_mul(stale_owner(w, atk), hb->move, hb->instance);
    if (stale) *stale = s;
    return sm4sh_is_weapon(atk) ? s * sm4sh_cwext(atk)->atk_mul : s;
}

// A charged smash: 1 + 0.4 x the charge ticks / 60 on the hitbox's damage, before the staleness (claim sm4sh.smash.charge-damage:
// Olimar's three smashes held 14 and 16 ticks; (damage x charge) x 1.05 is the order that gives the recorded floats).
static f32 smash_charge_mul(const Entity *atk)
{
    if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_SM4SH) return 1.0F;
    const Sm4shExt *x = sm4sh_cext(atk);
    if (!x->smash_charge || (x->status != S4ST_ATTACK_S4 && x->status != S4ST_ATTACK_HI4 && x->status != S4ST_ATTACK_LW4)) return 1.0F;
    return 1.0F + 0.4F * (f32)x->smash_charge / 60.0F;
}

// A ported article's power factor on its boxes' damage and their knockback's (the ridden Lloid Rocket's 2.3: 7 x 2.3 x 1.05 = 16.905, knockback
// 72.25, sp_murabito_s_hold 483; claim sm4sh.murabito.rocket-ride)
static f32 art_pow(const Entity *atk) { return sm4sh_is_weapon(atk) && sm4sh_cwext(atk)->atk_pow > 0.0F ? sm4sh_cwext(atk)->atk_pow : 1.0F; }

// A box's damage before the multipliers: a ported article's power added (the Phantom's charge: claim sm4sh.zelda.phantom-power).
// (a box of no damage stays at none: the Phantom's box 0 deals nothing at level 7, sp_zelda_lw_max_near 474)
static f32 box_damage(const Entity *atk, const Hitbox *hb)
{
    return hb->damage * art_pow(atk) + (sm4sh_is_weapon(atk) && hb->damage > 0.0F ? sm4sh_cwext(atk)->atk_add : 0.0F);
}

f32 sm4sh_stale_damage(const World *w, const Entity *atk, const Hitbox *hb)
{
    return box_damage(atk, hb) * smash_charge_mul(atk) * hit_mul(w, atk, hb, NULL) * (sm4sh_msc_s4l_power((World *)w, (Entity *)atk) * sm4sh_meter_power((World *)w, stale_owner(w, atk))) *
           sm4sh_monado_dealt(w, stale_owner(w, atk));
}

static void stale_push(Entity *atk, s32 move, u32 instance)
{
    StaleQueue *q = &atk->hit.stale;
    q->e[q->next].move = move;
    q->e[q->next].instance = instance + 1u;
    q->next = (u8)((q->next + 1u) % STALE_LEN);
}

// A use's staleness as it stands, then the use put in the queue (a latched Pikmin's: its bites keep the first, sm4sh_pikmin.c pik_latch).
f32 sm4sh_stale_take(Entity *atk, s32 move, u32 instance)
{
    f32 s = sm4sh_stale_mul(atk, move, instance);
    stale_push(atk, move, instance);
    return s;
}

// --- the formulas ---------------------------------------------------------------------------------------
// Knockback (claims sm4sh.kb.formula, sm4sh.kb.set): ((p/10 + p·d'/20)·200/(w+100)·1.4 + 18)·kbg/100 +
// bkb, p the victim's percent after the hit, d' = d·(1 − (1 − S)·0.3) the damage with 0.3 of the
// staleness S; set knockback: p = 10, d' = wkb. Then rage (the attacker's percent from 35 to 150 raises
// it to at most 1.15x) and crouch cancelling (0.85).
// The staled damage the formula takes: d' = d·(1 − (1 − S)·0.3).
static f32 kb_damage(const World *w, const Hitbox *hb, f32 s) { return hb->damage * (1.0F - (1.0F - s) * sm_param_f(SM_P_SM4SH_KB_STALE_SHARE, SM_PARAM_COMMON, w->tick)); }

// Rage: the attacker's percent from 35 to 150 raises knockback to at most 1.15x (1 for a non-fighter).
f32 sm4sh_rage_mul(World *w, Entity *atk)
{
    if (!atk || atk->kind != SM_KIND_FIGHTER) return 1.0F;
    f32 ap = atk->fighter.percent, lo = cp(w, atk, CP_RAGE_LO), hi = cp(w, atk, CP_RAGE_HI);
    f32 u = ap <= lo ? 0.0F : ap >= hi ? 1.0F : (ap - lo) / (hi - lo);
    return 1.0F + (cp(w, atk, CP_RAGE_MAX) - 1.0F) * u;
}

// `d` is d' (kb_damage), `rage` the attacker-side multiplier (another game's XHit.kb_mul across the
// boundary; x 1 is exact without rage).
#define ITEM_THROW_KB_MUL 0.8F
#define S4_EFFECT_BIND 31   // (Mewtwo's Disable: its bindball's boxes)
#define S4_EFFECT_BURY 11   // (the bury boxes: Villager's down smash, Wii Fit Trainer's third jab; below)
#define S4_EFFECT_FLOWER 14   // (Jigglypuff's Rest: a flower on the victim's head that deals 1 % at a time; sm4sh_damage_tick)
#define SHIELD_BREAK_FLY_FRAMES 36       // ShieldBreakFly's motion (0xF0, no animation of its own): the probe's end frame
#define S4_EFFECT_PIN 32    // (the near box of Corrin's Dragon Lunge lance, the one that pins: claim sm4sh.kamui.lance-pin-weight)
#define S4_EFFECT_STICK 24  // (Mega Man's Crash Bomber: the bomb's boxes; no launch, no hitstun, the stop only, claim sm4sh.rockman.crash-stick)
// The slipping element (Diddy Kong's Banana Peel: its boxes, element 8; claim sm4sh.diddy.banana-slip): on a fighter on the floor a hit of no damage
// is Slip (0x83: no stop, no launch, no hitstun; the run's speed slides on, sp_diddy_lw_slip 464), one that deals damage SlipDamage (0x84: its
// stop, the launch along the floor, no hitstun; sp_diddy_lw_hit 395). Neither draws the trip's chance.
#define S4_EFFECT_SLIP 8
#define S4_EFFECT_REVERSE 7 // (Mario's Cape and Dr. Mario's Super Sheet: the turn, reverse_hit)
// The freezing element (Lucas's PK Freeze, Giga Bowser's down smash ..): the victim is frozen, Ice (0xC5) then IceJump (0xC6). Fitted on
// sp_lucas_n_freeze / _freeze50 / _freeze100 (Fox at 0, 50 and 100%, PK Freeze's 11.55; claim sm4sh.damage.ice):
#define S4_EFFECT_ICE 4
#define S4ST_ICE 0xC5
#define S4ST_ICE_JUMP 0xC6
#define ICE_FRAMES_PER_DAMAGE 12.0F   // (the frames frozen: 138.6 for 11.55 at all three percents, the stop's frames counted; its native count, f(5, 0))
#define ICE_ANGLE_ADD 5.0F            // (the launch 85 degrees for the box's 80, the knockback's speed and the tumble's rise as a hit's)
#define ICE_AIR_BRAKE 0.03F           // (the launch slows 0.03 a frame along itself, a tumble's 0.051)
#define ICE_GRAVITY_MUL 0.7F          // (the fall gains 0.7 of the fighter's gravity a frame, 0.133 for Fox's 0.19, to its fall speed)
#define ICE_JUMP_MUL 0.9F             // (IceJump rises at 0.9 of the full jump's speed: Fox's 3.3677)
#define ICE_JUMP_FRAMES 15            // (then Fall: status int 0x11000002 reaching common 0x188, 15 frames)
#define ICE_KINETIC_AIR 0x44
#define ICE_KINETIC_GROUND 6
#define ICE_JUMP_KINETIC 0x45
// `push`: a flinchless box's push (below), whose weight-set term is scaled by 1 - (w - 100) / 1000 (claim sm4sh.hit.push-weight-term)
static f32 knockback_ex(World *w, Entity *vic, const Hitbox *hb, f32 p_after, f32 d, f32 rage, bool push);
static f32 knockback(World *w, Entity *vic, const Hitbox *hb, f32 p_after, f32 d, f32 rage) { return knockback_ex(w, vic, hb, p_after, d, rage, false); }
static f32 knockback_ex(World *w, Entity *vic, const Hitbox *hb, f32 p_after, f32 d, f32 rage, bool push)
{
    // (Disable's knockback reads weight 100: 40.2837 on Fox and on Bowser at 50%, 25.2 + 0.29547 x the percent with d' 1.015 over 1 .. 121%,
    // sp_mewtwo_lw_hit / _hit50 / _hit120 / _hit_koopa50; claim sm4sh.mewtwo.bind-knockback)
    // (and so do the sleep (9), bury (11) and paralyze (20) boxes': Sing on Fox at 60 %, 2.64 (vic_purin_hi_sleep60 459), Villager's down smash
    // 17.254 at 6.3 % (vic_murabito_lw4_bury 416), Zero Suit Samus's down smash 71.556 / 135.312 at 0 / 100 % and the Paralyzer's 32
    // (sp_szerosuit_lw4_stun, vic_szerosuit_lw4_stun100, sp_szerosuit_n_stun); Rest's flower (14) reads the fighter's own, 136.054
    // (vic_purin_lw_rest 401); claim sm4sh.damage.effect-weight)
    const u8 el = hb->element;
    // (and a weight-set box's, HITBOX_MOD Set_Weight: Cross Slash's strikes on Fox, 36.9236 at 4.2 % where his own weight gave 36.9967 and
    // the third strike's set knockback (wkb 20) 33.4 where it gave 35.2, sp_cloud_s_hold 549 / 588; a box with no Set_Weight reads the
    // fighter's, Mario's jab below. Claim sm4sh.hit.weight-set-gravity)
    // (and the effect 32 box, the near box of Dragon Lunge's lance (her spearhand's SpecialSAttack scripts; no fighter's own script has the
    // effect), the one that pins: 47.6845 on Fox at 7.35 % where his own weight 79 gave 48.2341, sp_kamui_s_pin 391; claim sm4sh.kamui.lance-pin-weight)
    f32 wgt = el == S4_EFFECT_BIND || el == S4_EFFECT_BURY || el == 20 || el == 9 || el == S4_EFFECT_PIN || (hb->game & S4_HB_WSET) ? 100.0F : fp(w, vic, SM4SH_FP_WEIGHT);
    f32 p = p_after, wt = 200.0F / (wgt + 100.0F);
    if (hb->wkb != 0.0F) {
        p = 10.0F;
        d = hb->wkb;
        // A flinchless box's weight-set push takes the weight term x (1 - (w - 100) / 1000): Fox (79) 1.597 = 1.5642 x 1.021 on every push
        // recorded (Pit's orbitars 1.30184, the Phantom 1.98301, F.L.U.D.D. 1.97066 / 1.28236, Dedede's wind 1.678), Bowser (130) 1.18087 =
        // 1.21739 x 0.970 (sp_pit_lw_push_koopa 356: 1.05302). A weight-set hit that flinches takes the plain term (Mario's jab on Fox, 31.296).
        // Tier 4, two weights: claim sm4sh.hit.push-weight-term.
        if (push) wt *= 1.0F - (wgt - 100.0F) * 0.001F;
    }
    f32 kb = ((p * 0.1F + p * d * 0.05F) * wt * sm_param_f(SM_P_SM4SH_KB_WEIGHT_MUL, SM_PARAM_COMMON, w->tick) + sm_param_f(SM_P_SM4SH_KB_ADD, SM_PARAM_COMMON, w->tick)) * (hb->kbg * 0.01F) + hb->bkb;
    kb = kb * rage;
    s32 st = sm4sh_cext(vic)->status;
    if (st == S4ST_SQUAT || st == S4ST_SQUAT_WAIT) kb = kb * cp(w, vic, CP_CROUCH_KB_MUL);
    const f32 km = sm_rule_f(SM_P_RULE_KB_MUL, SM_PARAM_GAME_SM4SH, (u32)w->tick);   // (rule.kb.mul: the rhythm fight's mode only; 1 the game's own)
    if (km != 1.0F) kb *= km;
    return kb;
}

// Hitlag (claim sm4sh.hitlag): floor((d·0.3846154 + 5)·mul), d the damage dealt (after staleness: the
// jab's 2.625 gives 6, the demo rules' 2.5 gave 5), at most 30.
// An electric hitbox (effect 3) multiplies both sides' hitlag by 1.5 (claim sm4sh.damage.elec).
#define S4_EFFECT_ELEC 3
#define S4_EFFECT_FIRE 5
// A paralyzing hitbox (effect 20: Zero Suit Samus's down smash and Paralyzer shot, Corrin's Dragon Fang Shot): the victim stands in DamageElec
// for trunc(the box's hitlag multiplier x PARALYZE_PER_KB x the knockback + PARALYZE_PER_DAMAGE x the damage dealt + PARALYZE_ADD) frames, with
// no cap, then launches; the attacker takes no stop (claim sm4sh.damage.paralyze; Tier 4: fitted on eight recorded stops, see the hit below)
#define S4_EFFECT_PARALYZE 20
#define PARALYZE_PER_KB 0.433F       // (fitted: claim sm4sh.damage.paralyze)
#define PARALYZE_PER_DAMAGE 0.65F    // (fitted)
#define PARALYZE_ADD (-5.485F)       // (fitted)
// A sleep box (effect 9: Jigglypuff's Sing) puts its victim to sleep: no stop on either side, no launch, no hitstun; FuraSleepStart (0x5F) on the
// ground, its fall (0x61, DamageFall's motion) in the air (sp_purin_hi_hit 459: knockback 1.8, hitlag 0, launch (0, 0); claim sm4sh.damage.sleep)
#define S4_EFFECT_SLEEP 9
static bool script_loops(const World *w, ScriptId id)
{
    const Script *s = id ? world_script((World *)w, id) : NULL;
    for (u32 pc = 0; s && pc < s->nwords; pc += 1 + SM_SCRIPT_NARGS(s->words[pc]))
        if (SM_SCRIPT_OP(s->words[pc]) == SOP_LOOP_BEGIN) return true;
    return false;
}

static f32 elec_mul(const World *w, const Hitbox *hb) { return hb->element == S4_EFFECT_ELEC ? sm_param_f(SM_P_SM4SH_HITLAG_ELEC_MUL, SM_PARAM_COMMON, w->tick) : 1.0F; }

static s32 hitlag_frames(const World *w, f32 dealt, f32 mul)
{
    s32 n = (s32)((dealt * sm_param_f(SM_P_SM4SH_HITLAG_PER_DAMAGE, SM_PARAM_COMMON, w->tick) + sm_param_f(SM_P_SM4SH_HITLAG_ADD, SM_PARAM_COMMON, w->tick)) * mul);
    s32 mx = (s32)sm_param_f(SM_P_SM4SH_HITLAG_MAX, SM_PARAM_COMMON, w->tick);
    return n > mx ? mx : n < 0 ? 0 : n;
}

s32 sm4sh_hitlag_frames(const World *w, f32 dealt, f32 mul) { return hitlag_frames(w, dealt, mul); }

// A shield contact's hitlag multiplier (claim sm4sh.hitlag.shield-mul): a box's multiplier above 1 is taken x 0.8 against a shield, not
// below 1; 1 and less as it is (both sides, 1.1.7: Cross Slash's 1.2 gives the shield 6 frames and its finisher's 2.5 gives 14,
// sp_cloud_s_shield 567 / 612; its 0.5 strike 3 as on a hit)
#define SHIELD_HITLAG_MUL 0.8F
static f32 shield_hitlag_mul(f32 m)
{
    if (m <= 1.0F) return m;
    const f32 s = m * SHIELD_HITLAG_MUL;
    return s < 1.0F ? 1.0F : s;
}
f32 sm4sh_shield_hitlag_mul(f32 m) { return shield_hitlag_mul(m); }
f32 sm4sh_elec_mul(const World *w, const Hitbox *hb) { return elec_mul(w, hb); }

// The Sakurai angle (361) against a grounded fighter: 0 up to 60 knockback, 40 degrees from 88, in
// between 1 + 40·(kb − 60)/28 (the forward smash at 0%: 62.7 knockback launches at 4.909 degrees;
// claim sm4sh.kb.sakurai); against an airborne one 0.79 radians (45.26 degrees: Mario's neutral air on Fox hanging from the ledge at
// 106.5 and 163.4 knockback, mech_wall_fox_weak 468, mech_wall_fox_none 466; claim sm4sh.kb.sakurai-air).
static f32 launch_angle_deg(const Entity *vic, const Hitbox *hb, f32 kb)
{
    if (hb->angle != 361) return (f32)hb->angle;
    if (vic->situation != SM_GROUND) return 0.79F * (180.0F / SM4SH_PI);
    if (kb <= 60.0F) return 0.0F;
    if (kb >= 88.0F) return 40.0F;
    return 1.0F + 40.0F * (kb - 60.0F) / 28.0F;
}

static void sincos_deg(f32 deg, f32 *s, f32 *c) { sm4sh_sincos(deg * (SM4SH_PI / 180.0F), s, c); }

// The autolink angle 366 (claim sm4sh.hit.autolink-366; Ultimate's 367 rule, claim ult.hit.pull, with the same values: fitted to the Cemu
// recordings, the common params that hold them not identified). The box's centre is a capsule's midpoint (the probe's contact point) or a
// sphere's place; the victim's reference its HipN in this tick's pose.
#define AUTOLINK_GROUND_ANGLE 80.0F   // (meter_cloud_limit_s 549, sp_peach_n_jab_mid 455, nrm_littlemac_air 373: the plain speed at 80 degrees)
#define AUTOLINK_PULL_MUL 0.2F        // (sp_peach_n_jab_mid 447 .. 463, sp_metaknight_n_hit 411 / 431, nrm_samus_smash 416 / 425: the hip within 0.5)
#define AUTOLINK_ATK_MAX 3.0F         // (sp_littlemac_hi_hit 406 / 414: Little Mac rising at 3.22 / 3.393 adds 3)
#define AUTOLINK_ATK_Y_MIN -1.0F      // (Ultimate's damage_pull_attack_speed_y_max; no Smash 4 recording falls faster than 1)
#define AUTOLINK_DOWN_MUL 0.3F        // (meter_cloud_limit_s 555: the Limit Cross Slash's second strike pulls Fox down by (-0.182, -0.503))
static void autolink_366(const World *w, const Entity *e, const Entity *atk, const Hitbox *hb, f32 dir, f32 speed, Sm4shDamageLog *l)
{
    if (e->situation == SM_GROUND) {
        f32 sn, cs;
        sincos_deg(AUTOLINK_GROUND_ANGLE, &sn, &cs);
        l->angle = AUTOLINK_GROUND_ANGLE;
        l->speed[0] = dir * (speed * cs);
        l->speed[1] = speed * sn;
        return;
    }
    Vec3 hip = e->posture.pos;
    const s16 bone = sm4sh_joint_bone(sm4sh_char(w, e), 3);
    Mat43 m[SM_MAX_BONES];
    const u32 n = bone >= 0 ? sm4sh_pose_world(w, e, m) : 0;
    if (bone < 0 || (u32)bone >= n) return;   // (no skeleton: the plain angle stands)
    hip = v3(m[bone].m[3][0], m[bone].m[3][1], m[bone].m[3][2]);
    const Vec3 c = hb->shape == SM_SHAPE_CAPSULE ? v3(0.5F * (hb->pos.x + hb->pos_prev.x), 0.5F * (hb->pos.y + hb->pos_prev.y), 0.0F) : hb->pos;
    // the attacker's speed: its step this tick (the probe's energies' sum equals it at every recorded 366 hit; an approximate special's root
    // motion moves the sim's fighter with no energy: Peach's Parasol rising 3.127, sp_peach_hi_hit 426)
    f32 a[2] = { 0.0F, 0.0F };
    if (atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_SM4SH) a[0] = atk->posture.pos.x - atk->posture.pos_prev.x, a[1] = atk->posture.pos.y - atk->posture.pos_prev.y;
    if (a[1] < AUTOLINK_ATK_Y_MIN) a[1] = AUTOLINK_ATK_Y_MIN;
    const f32 a2 = a[0] * a[0] + a[1] * a[1];
    if (a2 > AUTOLINK_ATK_MAX * AUTOLINK_ATK_MAX) {
        const f32 sc = AUTOLINK_ATK_MAX / sm_sqrtf(a2);
        a[0] *= sc, a[1] *= sc;
    }
    f32 wx = AUTOLINK_PULL_MUL * (c.x - hip.x) + a[0], wy = AUTOLINK_PULL_MUL * (c.y - hip.y) + a[1];
    if (wy < 0.0F && (wx != 0.0F || wy != 0.0F)) {   // pointing down: t = |angle - 270| / 90 of the way back to the whole length
        f32 deg = sm4sh_atan2(wy, wx) * (180.0F / SM4SH_PI);
        if (deg < 0.0F) deg += 360.0F;
        const f32 t = sm_absf(deg - 270.0F) / 90.0F, f = t + (1.0F - t) * AUTOLINK_DOWN_MUL;
        wx *= f, wy *= f;
    }
    l->speed[0] = wx;
    l->speed[1] = wy;
    l->autolink = l->pull_arm = 1;
    l->pull_tgt[0] = a[0], l->pull_tgt[1] = a[1];
    f32 deg = sm4sh_atan2(wy, wx * dir) * (180.0F / SM4SH_PI);
    l->angle = deg < 0.0F ? deg + 360.0F : deg;
}

// The autolink angle 367 (claim sm4sh.hit.autolink-367): the launch points from the victim's HipN in this tick's pose to the box's centre
// (as autolink_366's) at the plain speed, standing or not: Lucas's neutral air on a standing Fox, nrm_lucas_air 423 (sphere at (50.3, 15.8),
// hip (57.53, 5.04): 124.0 degrees, the game's 124.3, speed 0.9916 = the plain 0.9919). Ultimate's 366 (claim ult.hit.pull).
static void autolink_367(const World *w, const Entity *e, const Hitbox *hb, f32 speed, Sm4shDamageLog *l)
{
    const s16 bone = sm4sh_joint_bone(sm4sh_char(w, e), 3);
    Mat43 m[SM_MAX_BONES];
    const u32 n = bone >= 0 ? sm4sh_pose_world(w, e, m) : 0;
    if (bone < 0 || (u32)bone >= n) return;   // (no skeleton: the plain angle stands)
    const Vec3 c = hb->shape == SM_SHAPE_CAPSULE ? v3(0.5F * (hb->pos.x + hb->pos_prev.x), 0.5F * (hb->pos.y + hb->pos_prev.y), 0.0F) : hb->pos;
    const f32 dx = c.x - m[bone].m[3][0], dy = c.y - m[bone].m[3][1], len = sm_sqrtf(dx * dx + dy * dy);
    if (len <= 0.0F) return;
    l->speed[0] = speed * dx / len;
    l->speed[1] = speed * dy / len;
    f32 deg = sm4sh_atan2(dy, dx) * (180.0F / SM4SH_PI);
    l->angle = deg < 0.0F ? deg + 360.0F : deg;
}

// The damage level (the damage motion's 1 / 2 / 3) from the hitstun frames: fitted to the traces
// (12 frames -> 2, 25 and 30 -> 3; claim sm4sh.damage.level). Read on the float hitstun: 10.64 plays level 1, 12.4 level 2,
// 20.94 level 2, 21.28 level 3 (S4-16: the lower edge is bracketed only to 10.64 .. 12.4; PB-S4-MEGAMAN: 11.83 plays level 1, the Metal
// Blade's hit of sp_rockman_n_hit 432, so the edge is in 11.83 .. 12.4: taken at 12, a knockback of 30).
static s32 damage_level(f32 hitstun) { return hitstun < 12.0F ? 1 : hitstun < 21.0F ? 2 : 3; }

// --- the damage -----------------------------------------------------------------------------------------

static void set_damage_status(World *w, Entity *e, f32 trip, u32 level);
static s32 damage_motion(World *w, Entity *e, s32 status);

// Corrin's Dragon Lunge (claim sm4sh.kamui.lance-pin): her hang on the stuck lance (0x15D) and its kick (0x15F); the pinned one's motion rate
// and its place from her (sp_kamui_s_pin 398: (48.510, 0.5088) under her (29.134, 9.658), facing right)
enum { KAMUI_ST_S_HANG = 0x15D, KAMUI_ST_S_KICK = 0x15F };
#define KAMUI_PIN_RATE 0.002F
#define KAMUI_PIN_AHEAD 19.3765F
#define KAMUI_PIN_UP (-9.1492F)

static void motion_xlu(World *w, Entity *e);

// Ryu's Focus Attack armour: the damage it lets through and its stop's multiplier (sp_ryu_lw_armor_two; claim sm4sh.ryu.focus-armor)
#define S4_FOCUS_DAMAGE_MUL 0.5F
#define S4_FOCUS_HITLAG_MUL 2.0F

// The armour takes a hit of this knockback (Set_Armor state 1, a threshold above 0 bounding the knockback it takes; the Focus Attack's
// one hit whatever its knockback).
static bool armor_takes(const Entity *e, f32 kb)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->armor == S4_ARMOR_FOCUS || x->armor == S4_ARMOR_BAT) return true;
    return x->armor == S4_ARMOR_SUPER && (x->armor_thr <= 0.0F || kb <= x->armor_thr);
}

// A hit's damage on a fighter (a hitbox's or a throw's): percent, the damage record, hitlag, the launch,
// the reaction status and the damage event. A contact across the boundary (xh, sm_xhit.h) brings its
// hitbox decoded into hb (sm4sh_xg_decode) and everything that depends on the attacker in the XHit:
// dealt, d', rage (kb_mul), the direction; the attacker entity is then only named.
// The reverse element (Mario's Cape, Dr. Mario's Super Sheet: angle 110, no knockback of its own) on a fighter on the ground: the damage
// and no reaction of a hit (no hitstun, its status goes on), the attacker stopped for the hit's stop from the damage dealt, the fighter for 8 ticks
// (its motion held, the probe's hitlag fields 0), the fighter turned round on the stop's 4th tick, and pushed away from the attacker by 0.7695 that brakes by its ground
// friction once the stop is over. The damage event reads damage 0, knockback 0 and the launch (0.7695 x side, 0). Dr. Mario's sheet deals 1.12 of
// its box (7 -> 8.232 with the 1.05, as his Megavitamin's 1.12: sm4sh_match.c). sp_mariod_s_turn / _p100 (Fox at 0 % and 100 %: the same push, the
// turn at 411 of the 408 hit, the stop 8, the push from 416: 0.7095, 0.6495 ..) and sp_mario_s_hit (Mario's: 7.35, the stop 8, the same push);
// claim sm4sh.mario.cape-reverse. Before, the cape hit as a plain flinch-free 7.35 and nothing turned: the 2026-12-28 playtest's "Super Sheet
// doesn't turn the opponent around". In the air: not recorded, the ordinary resolution and the turn (divergence sm4sh.mario.cape-turn-air).
#define S4_REVERSE_PUSH 0.7695453F
#define S4_REVERSE_TURN_AT 3
#define S4_REVERSE_STOP 8   // (the fighter's: 8 under Mario's 7-tick stop and Dr. Mario's 8; no rule found, Tier 4)
#define S4_REVERSE_MARIOD_MUL 1.12F
static void reverse_hit(World *w, Entity *e, Entity *atk, const Hitbox *hb, s8 hitbox, f32 s, f32 dealt)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!strcmp(sm4sh_char(w, atk)->base.name, "mariod")) dealt *= S4_REVERSE_MARIOD_MUL;
    dealt *= sm4sh_monado_taken(w, e);
    f32 p_before = e->fighter.percent;
    e->fighter.percent = p_before + dealt;
    const f32 side = e->posture.pos.x < atk->posture.pos.x ? -1.0F : e->posture.pos.x > atk->posture.pos.x ? 1.0F : (f32)atk->posture.facing;
    Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
    memset(en, 0, sizeof *en);
    en->speed[0] = side * S4_REVERSE_PUSH;
    en->limit[0] = en->limit[1] = -1.0F;
    en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
    en->brake[1] = cp(w, e, CP_DAMAGE_AIR_BRAKE);
    sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
    const s32 n = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : hitlag_frames(w, dealt, hb->hitlag_mul);
    x->stop_victim = S4_REVERSE_STOP;
    x->reverse_turn = S4_REVERSE_TURN_AT;
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, (s8)entity_index(w, atk), (s8)entity_index(w, e));
    if (ev) {
        ev->hitbox = hitbox;
        ev->angle = hb->angle;
        ev->damage = 0.0F;
        ev->launch = (Vec2){ en->speed[0], 0.0F };
        ev->hitlag = 0;
        ev->hitlag_attacker = n;
        ev->hitstun = 0;
        ev->source = SM_HSRC_HIT;
        memcpy(&ev->game[S4_EV_STALE], &s, 4);
    }
}

// The cape's turn, counted through the stop (sm4sh_game.c, each tick before the stop's own)
void sm4sh_reverse_tick(World *w, Entity *e)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->reverse_turn || --x->reverse_turn) return;
    e->posture.facing = (s8)-e->posture.facing;
}

static void apply_damage_body(World *w, Entity *e, Entity *atk, const Hitbox *hb, s8 hitbox, s8 hurtbox, u8 source, const XHit *xh)
{
    Sm4shExt *x = sm4sh_ext(e);
    s8 ai = (s8)entity_index(w, atk);
    bool foreign = xh && xh->game != SM_GAME_SM4SH;
    f32 s, dealt, kd, rage;
    if (xh) {
        dealt = xh->damage;
        kd = xh->kb_damage;
        rage = xh->kb_mul;
        s = 1.0F;
        if (!foreign) memcpy(&s, &xh->native[0], 4);
    } else {
        f32 pw = sm4sh_msc_s4l_power(w, atk) * sm4sh_meter_power(w, stale_owner(w, atk));   // (a charged special's power: sm4sh_msc_sys_s4l.c; Lucario's aura: sm4sh_meters.c)
        f32 cm = smash_charge_mul(atk);
        // (Shulk's art scales the damage dealt, not the damage the knockback reads: meter_shulk_art2's 10.92 knocks back as 13.65; claim sm4sh.shulk.art-factors)
        dealt = box_damage(atk, hb) * cm * hit_mul(w, atk, hb, &s) * pw * sm4sh_monado_dealt(w, stale_owner(w, atk));
        kd = kb_damage(w, hb, s) * pw * cm * art_pow(atk);
        // (the veterans' articles whose power the game's code sets (sm4sh_art_vet.c: Wario's bike by its speed, PK Flash's burst by its charge) knock
        // back by the powered damage: Fox's 73.35 off the bike's 7 x 0.3909, sp_wario_s_ground 460, 74.03 by the script's 7; claim sm4sh.wario.bike-attack)
        // (and a reflected one by its damage after the reflector's multiplier: Pac-Man's Cherry back off Fox's Reflector, 4 x 1.4, knocks him back
        // 56.844, the formula's for 5.6, pac_cherry_reflect 460 (R10-S4-FIGHTLEFT); 56.33 for the box's 4)
        if (sm4sh_is_weapon(atk) && (sm4sh_artv_is(sm4sh_weapon_def(w, atk)) || atk->art.reflects > 0)) kd *= sm4sh_cwext(atk)->atk_mul;
        // (rage is the fighter's the hit is credited to: a weapon's owner)
        rage = sm4sh_rage_mul(w, (Entity *)stale_owner(w, atk));
        // (a thrown match item's hit knocks back 0.8 of the formula's: the Beam Sword's 36.385 for 45.48, the Rolling Crate's 81.94 for 102.42,
        // the Smart Bomb's 40 for 50; its blast does not: item_sword_smash 1197, item_carrier_fox 1225, item_smartbomb_fox 1197,
        // item_bombhei_fox 1198; claim sm4sh.item.throw-knockback)
        // (not Pac-Man's Bonus Fruit: the Melon's 71.14 into Fox at 12 % is the formula's whole, sp_pacman_fruit_melon 576; the Cherry's 55.90,
        // sp_pacman_n_lv0; claim sm4sh.pacman.fruit-hit;
        // nor R.O.B.'s Gyro thrown: 66.929 in full on R.O.B., sp_robot_lw_pick 736; one sample, claim sm4sh.robot.gyro-pickup)
        if (sm4sh_is_item(atk) && sm4sh_cwext(atk)->status == S4IT_ST_THROW && !(sm4sh_item_def(w, atk) && (sm4sh_item_def(w, atk)->fruit || sm4sh_item_def(w, atk)->kind == 117))) rage *= ITEM_THROW_KB_MUL;
    }
    if (!xh && x->captured && x->captured_by == ai && atk->kind == SM_KIND_FIGHTER && sm4sh_cext(atk)->status == S4ST_CATCH_ATTACK && hb->bone != S4_BONE_ART) {   // (the fighter's own box; Olimar's comes from the Pikmin article: the branch below)
        // The pummel on the fighter held: its damage (no knockback, no launch), hitlag on both and CaptureDamage; the hold goes on
        // (claim sm4sh.catch.pummel; the probe logs the hit and the damage event with damage 0, the percent shows it)
        e->fighter.percent += dealt;
        x->stop_victim = hitlag_frames(w, dealt, hb->hitlag_mul);
        sm4sh_change_status(w, e, S4ST_CAPTURE_DAMAGE);
        x->motion_changed = 0;
        HitEvent *pev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
        if (pev) {
            pev->hitbox = hitbox;
            pev->angle = hb->angle;
            pev->hitlag = 0;
            pev->hitstun = 0;
            pev->hitlag_attacker = -1;   // (the attacker's side fills it, hit_late)
            pev->source = source;
            memcpy(&pev->game[S4_EV_STALE], &s, 4);
        }
        return;
    }
    // (the thrower's own shots on the fighter it holds count as its boxes: Fox's down-throw lasers, throw_fox_d 418 .. 426 (the probe's damage 0, the
    // source 'throw', the attacker Fox, percent_delta 1.575), Falco's, throw_falco_d 438)
    const Entity *thr_owner = !xh && x->captured && sm4sh_is_weapon(atk) ? world_entity(w, atk->art.spawner) : NULL;
    const bool own_shot = thr_owner && thr_owner->kind == SM_KIND_FIGHTER && entity_index(w, thr_owner) == x->captured_by;
    const s8 hold_ai = own_shot ? (s8)x->captured_by : ai;
    if (!xh && x->captured && x->captured_by == hold_ai && (atk->kind == SM_KIND_FIGHTER || own_shot) && sm4sh_throwing(sm4sh_cext(&w->entities[hold_ai])->status) && x->status == S4ST_THROWN) {
        // A throw's own box on the fighter it throws (claim sm4sh.grab.throw-hit): its damage and the stop on both, nothing else; the fighter stays
        // Thrown and the Throw_Applier launches it (the sweep's cloud throw_u 409 / 418: 2.1 and 2.625, Fox's hitlag 5 / 6 and Cloud's; the probe logs the
        // hit and the damage event with damage 0, the percent shows it)
        e->fighter.percent += dealt;
        x->stop_victim = hitlag_frames(w, dealt, hb->hitlag_mul);
        HitEvent *pev = hitlog_add(w, SM_HEV_DAMAGE, hold_ai, (s8)entity_index(w, e));
        if (pev) {
            pev->hitbox = hitbox;
            pev->angle = hb->angle;
            pev->hitlag = 0;
            pev->hitstun = 0;
            pev->hitlag_attacker = own_shot ? 0 : -1;   // (a shot's: no attacker's side fills it)
            pev->source = SM_HSRC_THROW;   // (the probe's 'throw')
            memcpy(&pev->game[S4_EV_STALE], &s, 4);
        }
        return;
    }
    if (!xh && atk->kind == SM_KIND_FIGHTER && sm4sh_capture_held_by(w, e, atk) && (source != SM_HSRC_THROW || sm4sh_capture_throw_keeps(w, e))) {
        // A special's capture (sm4sh_inhale.c): the grabber's hits on the fighter it holds deal their damage and the stop, no reaction (Dark Dive's
        // four 1.2 % hits, hitlag 8 on both: ganon sp_hi 417 ..); a throw on a status that keeps (Flame Choke's slam) its damage alone, no stop
        // (ganon sp_hi 447: 12.6, no launch, Fox stays in 0xBC). The probe logs the hit and the damage event with damage 0; the percent shows it.
        const bool thr = source == SM_HSRC_THROW;
        e->fighter.percent += dealt;
        // (the darkness box's 1.5: 8 frames off 1.26; a box with no knockback stops only its attacker: Falcon Dive's 5 %, captain sp_hi 390)
        if (!thr && (hb->kbg != 0.0F || hb->bkb != 0.0F || hb->wkb != 0.0F)) x->stop_victim = hitlag_frames(w, dealt, hb->hitlag_mul * elec_mul(w, hb));
        else x->air_frames = 0;   // (its frames in the air count again from the slam: ganon sp_s 447 -> 0)
        HitEvent *pev = hitlog_add(w, SM_HEV_DAMAGE, thr ? (s8)-1 : ai, (s8)entity_index(w, e));
        if (pev) {
            pev->hitbox = hitbox;
            pev->angle = hb->angle;
            pev->hitlag = 0;
            pev->hitstun = 0;
            pev->hitlag_attacker = 0;   // (the probe's 0 for both)
            pev->source = thr ? SM_HSRC_HIT : source;
            memcpy(&pev->game[S4_EV_STALE], &s, 4);
        }
        return;
    }
    if (!xh && atk->kind == SM_KIND_FIGHTER && sm4sh_catched_drain(w, atk, e)) {
        // Nosferatu's drain on the fighter it holds: the damage and nothing else, no stop on either side (the probe logs the hit and the damage
        // event with damage 0, the percent shows it: 0.84 every 8 frames, sp_reflet_lw_hit 434, 442 ..; claim sm4sh.reflet.nosferatu)
        e->fighter.percent += dealt;
        x->air_frames = 0;   // (its frames in the air count again from the hit: sp_reflet_lw_hit 434 -> 0)
        HitEvent *dev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
        if (dev) {
            dev->hitbox = hitbox;
            dev->angle = hb->angle;
            dev->hitlag = dev->hitstun = dev->hitlag_attacker = 0;
            dev->source = source;
            memcpy(&dev->game[S4_EV_STALE], &s, 4);
        }
        return;
    }
    if (source == SM_HSRC_HIT && sm4sh_egg_lay_inside(e)) {
        // A hit on a fighter in Egg Lay's egg (0xED; claim sm4sh.yoshi.egg-hit): 0.66 of its damage, the victim's stop of that share and the
        // attacker's of the whole, no knockback, no reaction; the egg stays and its break comes sooner (sm4sh_egg_lay_damage). The probe logs
        // the hit and the damage event with damage, knockback and hitlag 0; the percent shows the share (sp_yoshi_n_egg_hit 491: Yoshi's forward
        // smash, 14.7, adds 9.702, hitlag 8 on Fox and 10 on him; sp_yoshi_n_egg_jab 490: 3.15 adds 2.079, 5 and 6). Ultimate's own rule is the
        // same share (its param_special_n damage_mul, ult.yoshi.egg-hit)
        const f32 share = dealt * S4_EGG_DAMAGE_MUL;
        e->fighter.percent += share;
        x->stop_victim = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : hitlag_frames(w, share, hb->hitlag_mul * elec_mul(w, hb));
        sm4sh_egg_lay_damage(w, e, dealt);
        HitEvent *eev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
        if (eev) {
            eev->hitbox = hitbox;
            eev->angle = hb->angle;
            eev->hitlag = eev->hitstun = 0;
            eev->hitlag_attacker = -1;   // (the attacker's side fills it, hit_late)
            eev->source = source;
            memcpy(&eev->game[S4_EV_STALE], &s, 4);
            if (atk->kind == SM_KIND_ARTICLE) eev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
        }
        return;
    }
    if (hb->element == S4_EFFECT_REVERSE && source == SM_HSRC_HIT && !foreign && e->situation == SM_GROUND && atk->kind == SM_KIND_FIGHTER) {
        reverse_hit(w, e, atk, hb, hitbox, s, dealt);
        return;
    }
    dealt *= sm4sh_monado_taken(w, e);   // (Shulk's art: the damage taken, sm4sh_monado.c)
    f32 p_after = e->fighter.percent + dealt;
    if (!xh && source == SM_HSRC_HIT && x->captured && atk->kind == SM_KIND_FIGHTER && sm4sh_cext(atk)->status == S4ST_CATCH_ATTACK) {
        // a pummel (claim sm4sh.pikmin.pummel: Olimar's, 2.1 then 1.84 on Fox): the held fighter takes the damage and the stop, no
        // knockback and no reaction of its own (the state and motion stay the hold's)
        f32 p_before = e->fighter.percent;
        e->fighter.percent = p_after;
        x->stop_victim = hitlag_frames(w, dealt, hb->hitlag_mul);
        HitEvent *pe = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
        if (pe) {
            pe->hitbox = hitbox;
            pe->angle = hb->angle;
            pe->damage = p_after - p_before;   // (the probe reads a flinchless hit's damage as the percent's change)
            pe->hitlag = x->stop_victim;
            pe->hitlag_attacker = -1;
            pe->hitstun = 0;
            pe->source = source;
            memcpy(&pe->game[S4_EV_STALE], &s, 4);
        }
        return;
    }
    f32 kb = knockback(w, e, hb, p_after, kd, rage);
    if (!xh && hb->wkb == 0.0F) kb *= sm4sh_monado_kb(w, stale_owner(w, atk), e);   // (Shulk's art: the knockback dealt and taken, not a set knockback's; sm4sh_monado.c)
    if (kb == 0.0F && source == SM_HSRC_HIT) {
        // No knockback, no reaction (claim sm4sh.damage.zero-kb: Fox's lasers, kbg = bkb = wkb = 0, add their
        // damage and nothing else: no hitlag on either side, no hitstun, no damage status)
        f32 p_before = e->fighter.percent;
        e->fighter.percent = p_after;
        // A latched Pikmin's hit is the exception: it stops the victim 3 ticks (pk_throw_hit 415, 447 ..., pk_lead_colour: every colour's hit, the event's hitlag 3, the
        // attacker's 0; claim sm4sh.pikmin.latch-hitlag)
        if (!foreign && sm4sh_is_weapon(atk) && sm4sh_pikmin_latched(w, atk)) x->stop_victim = 3;
        HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
        if (ev) {
            ev->hitbox = hitbox;
            ev->angle = hb->angle;
            // the percent it added (the probe reads a flinchless hit's damage as the percent's change)
            ev->damage = p_after - p_before;
            ev->hitlag = x->stop_victim;
            ev->hitlag_attacker = 0;
            ev->hitstun = x->hitstun;
            ev->source = source;
            memcpy(&ev->game[S4_EV_STALE], &s, 4);
            if (atk->kind == SM_KIND_ARTICLE) ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
        }
        return;
    }
    f32 ang = launch_angle_deg(e, hb, kb);
    f32 speed = kb * cp(w, e, CP_LAUNCH_SPEED_MUL);
    f32 sn, cs;
    sincos_deg(ang, &sn, &cs);
    // the launch runs along the attacker's facing; the victim turns to face the attacker (across the
    // boundary: toward -XHit.dir, the side the attacker's game gave)
    f32 dir = xh ? -xh->dir : (f32)atk->posture.facing;
    // a duck's box (Duck Hunt's smashes) that sits behind the fighter launches the other way (claim sm4sh.hit.lr-box-side: the up smash's back hit, 8 behind;
    // Bowser's up tilt fits too but the rule on every fighter's boxes changes every fight, frontend_sm4sh lost its grab: divergence sm4sh.hit.lr-position-open;
    // the get-up attack's back hit (Fox's face-up one, box 14 behind, Marth behind him: launch x +1.83, nrm_kd_u_ga 498) too)
    // A fighter's box launches by its FacingRestrict (claim sm4sh.hit.lr-check; Ultimate's ATTACK_LR_CHECK_*): 0 (every plain Hitbox) away from
    // the attacker's place (Bowser's up tilt on Fox 17.7 behind him: launch x +0.419 with Bowser facing +1, nrm_koopa_tilts 427), 4 against its
    // facing (Duck Hunt's up smash back hit, angle 115: launch x +0.962 with Duck Hunt facing +1, nrm_duckhunt_smash 407), 3 and the rest along it
    if (!xh && atk->kind == SM_KIND_FIGHTER && source == SM_HSRC_THROW && S4_HB_LR(hb) == 4) dir = -dir;
    if (!xh && atk->kind == SM_KIND_FIGHTER && hitbox >= 0 && source == SM_HSRC_HIT) {
        s32 lr = S4_HB_LR(hb);
        if (lr == 0 && e->posture.pos.x != atk->posture.pos.x) dir = e->posture.pos.x < atk->posture.pos.x ? -1.0F : 1.0F;
        else if (lr == 4) dir = -dir;
    }
    // the same for a limb's box behind it (Corrin's counter: the waterdragon's back box sends Fox the other way, launch x -0.649 in sp_kamui_lw_hit 443)
    if (!xh && sm4sh_is_weapon(atk) && hitbox >= 0) {
        const Sm4shWeaponDef *wd = sm4sh_weapon_def(w, atk);
        if (wd && wd->limb && wd->limb != 3 && (hb->pos.x - atk->posture.pos.x) * (f32)atk->posture.facing < -1.0F) dir = -dir;
        // (a joint rider's box launches along its owner's facing, the other way behind him: Ness's down smash yo-yo, facing -1, sends Fox in front of
        // him forward, launch x +0.647, nrm_ness_dsmash 622; claim sm4sh.ness.yoyo)
        const Entity *ro = wd && wd->limb == 3 ? article_owner(w, atk) : NULL;
        if (ro) dir = (hb->pos.x - ro->posture.pos.x) * (f32)ro->posture.facing < -1.0F ? (f32)-ro->posture.facing : (f32)ro->posture.facing;
        // a ported article launches away from itself (the Gordo falling past Fox's back, at 67.95 against his 60, sends him left while it
        // flies right: sp_dedede_gordo_twice 697, launch x -1.346; its boxes' facing restriction is 0; claim sm4sh.gordo.launch-side)
        // That is a box whose FacingRestrict is 0; the flowerpot's (3) launch along its facing, as a fighter's box (Fox in front of it at the throw
        // is sent on forward: nrm_murabito_dash 392, launch x +0.839; claim sm4sh.pot.launch-side)
        // (and a standing simple weapon: Sheik's Vanish burst at 73.13 sends Fox at 60.67 left, launch x -1.42, sp_sheik_hi_vanish 435)
        bool stands = wd && !wd->art && !wd->msc && wd->speed == 0.0F && !wd->hold;
        if (wd && (wd->art || stands) && sm4sh_cwext(atk)->hb_face[hitbox] == 0 && e->posture.pos.x != atk->posture.pos.x)
            dir = e->posture.pos.x < atk->posture.pos.x ? -1.0F : 1.0F;
        // (Link's and Toon Link's bombs at his very place, thrown up and back on him: to the left, Toon Link facing right at -60 under it at -60,
        // launch x -0.608, sp_toonlink_lw_throw_up 462; claim sm4sh.link.bomb-blast-side)
        else if (wd && wd->art == S4ART_LBOMB && e->posture.pos.x == atk->posture.pos.x) dir = -1.0F;
        // a match item's blast too (the Bob-omb thrown left goes off between Mario and Fox: Fox, on its right, flies right, item_bombhei_fox 1198)
        // (and the Banana Peel's, thrown or lying: Diddy Kong's thrown back past Fox's left, falling on him, sends him right, launch x +1.2, sp_diddy_lw_hit 395)
        const Sm4shItemDef *idf = sm4sh_is_item(atk) ? sm4sh_item_def(w, atk) : NULL;
        if (idf && (sm4sh_cwext(atk)->status == S4IT_ST_BLAST || idf->family == S4IT_PEEL) && e->posture.pos.x != atk->posture.pos.x)
            dir = e->posture.pos.x < atk->posture.pos.x ? -1.0F : 1.0F;
        // (and a Bonus Fruit's box, its FacingRestrict 1: away from its place, the Bell coming down on Fox's right sends him left, launch x -1.0035,
        // sp_pacman_n_lv11 571; every other recorded fruit hit Fox from his left; claim sm4sh.pacman.fruit-hit)
        if (sm4sh_is_item(atk) && sm4sh_item_def(w, atk) && sm4sh_item_def(w, atk)->fruit && S4_HB_LR(hb) == 1 && e->posture.pos.x != atk->posture.pos.x)
            dir = e->posture.pos.x < atk->posture.pos.x ? -1.0F : 1.0F;
        // (Cloud's Limit wave's hold box, angle 367, draws its victim in: Fox at 60 right of the wave at 55.6 goes left, 58.56 .. 56.09 over
        // meter_cloud_limit_n 535 .. 539, each of its hits; claim sm4sh.cloud.wave)
        if (wd && wd->cwave && hb->angle == 367 && e->posture.pos.x != hb->pos.x) dir = e->posture.pos.x < hb->pos.x ? 1.0F : -1.0F;
    }
    if (source == SM_HSRC_HIT && armor_takes(e, kb)) {
        // Armour (Set_Armor, claims sm4sh.armor.*): the hit's damage and its stop on both sides, no launch, no hitstun, no change of status
        // (a grab is not a hit and takes the fighter whatever its armour: sm4sh_xg_test_grab)
        // Ryu's Focus Attack takes one hit at half its damage, both sides stopped twice the hit's hitlag (of its whole damage; sp_ryu_lw_armor_two:
        // Fox's 2.1 jab adds 1.05, 11 ticks each; claim sm4sh.ryu.focus-armor); the next hit is a plain one
        u8 kind = x->armor;
        f32 hmul = kind == S4_ARMOR_FOCUS ? S4_FOCUS_HITLAG_MUL : 1.0F;
        s32 hl = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : hitlag_frames(w, dealt, hb->hitlag_mul * elec_mul(w, hb) * hmul);
        if (foreign && !(hb->flags & SM_HBF_NO_HITLAG) && w->rules.xg_hitlag == SM_XG_HITLAG_LONGER && xh->hitlag > hl) hl = xh->hitlag;
        if (kind == S4_ARMOR_FOCUS) {
            dealt *= S4_FOCUS_DAMAGE_MUL;
            p_after = e->fighter.percent + dealt;
            x->armor = S4_ARMOR_NONE;
        }
        if (kind == S4_ARMOR_BAT) {   // (Bayonetta's Bat Within: the hit's damage x her column 19, no stop; sm4sh_slow.c)
            dealt *= sm4sh_bat_damage_mul(w, e);
            p_after = e->fighter.percent + dealt;
            hl = 0;
            x->armor = S4_ARMOR_NONE;
        }
        e->fighter.percent = p_after;
        x->stop_victim = hl;
        HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
        if (ev) {
            ev->hitbox = hitbox;
            ev->angle = hb->angle;
            ev->damage = dealt;
            ev->knockback = kb;
            ev->hitlag = hl;
            ev->hitlag_attacker = atk->kind != SM_KIND_FIGHTER ? 0 : -1;   // (the attacker's side fills it, hit_late)
            if (foreign) ev->hitlag_attacker = hl;
            ev->hitstun = 0;
            ev->source = source;
            memcpy(&ev->game[S4_EV_STALE], &s, 4);
            if (atk->kind == SM_KIND_ARTICLE) ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
            ev->game[S4_EV_ARMOR] = kind;   // (the attacker's stop reads a Focus Attack's from here: resolve_attacker)
        }
        if (kind == S4_ARMOR_BAT) sm4sh_bat_within(w, e);
        return;
    }
    bool lift = (hb->flags & SM_HBF_FLINCHLESS) && source == SM_HSRC_HIT && !foreign && sm4sh_is_weapon(atk) && sm4sh_weapon_def(w, atk) &&
                (sm4sh_weapon_def(w, atk)->art == S4ART_HWATER || (sm4sh_weapon_def(w, atk)->art == S4ART_PWATER && e->situation != SM_GROUND));
    if ((hb->flags & SM_HBF_FLINCHLESS) && source == SM_HSRC_HIT && !foreign && e->situation != SM_GROUND && !lift) {
        // A flinchless box on a fighter in the air (claim sm4sh.hit.flinchless-air): its damage only; no stop, the launch and the hitstun it has
        // kept. The damage event reads knockback 0, hitlag 0, the hitstun left and the launch's speed now (Mega Man's Air Shooter's last box, 1 %,
        // on the tumbling Fox: sp_rockman_uair_hit 428 / 433, hitstun 24 / 19 of the 32 its 420 hit set, the launch (-0.0874, 2.5029) going on).
        f32 p_before = e->fighter.percent;
        e->fighter.percent = p_after;
        HitEvent *ev = dealt > 0.0F ? hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e)) : NULL;
        if (ev) {
            ev->hitbox = hitbox;
            ev->angle = hb->angle;
            ev->damage = p_after - p_before;
            ev->launch = (Vec2){ x->en[S4_KE_DAMAGE].speed[0], x->en[S4_KE_DAMAGE].speed[1] };
            ev->hitlag = ev->hitlag_attacker = 0;
            ev->hitstun = x->hitstun;
            ev->source = source;
            memcpy(&ev->game[S4_EV_STALE], &s, 4);
            if (atk->kind == SM_KIND_ARTICLE) ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
        }
        return;
    }
    if ((hb->flags & SM_HBF_FLINCHLESS) && source == SM_HSRC_HIT && !foreign && (e->situation == SM_GROUND || lift)) {
        // A flinchless box on a grounded fighter (claim sm4sh.hit.flinchless-push): its damage, no stop, no hitstun, no change of status; the
        // launch's horizontal part pushes the fighter along the floor, braking by its ground friction (Greninja's water on Fox: 1.33024, then
        // -0.06 a tick in Wait, sp_gekkouga_hi_hit 403; the Phantom's box 0, no damage: 1.983, its rehit 4 ticks later, sp_zelda_lw_max_near 474,
        // 478). The damage event, with knockback 0 and the launch (x, 0), is logged when it deals damage.
        // A push that lifts (Pac-Man's hydrant water straight up, angle 90: sp_pacman_lw 484) keeps its vertical part too, and the fighter is in the air
        // from the next tick (Fall, 485); the same box on a fighter in the air sets the push again, its status kept (its rehit every 5 ticks, 489 ..).
        // F.L.U.D.D.'s water (55 degrees) pushes a grounded fighter along the floor and sets the whole push, its rise too, on one in the air (Fox off
        // the edge: 1.97 ahead, 2.814 up, braking 0.051 along it, sp_mario_lw_shoot 550, _shoot_air 568; claim sm4sh.mario.pumpwater-push).
        f32 p_before = e->fighter.percent;
        if (hb->wkb != 0.0F && kb > 0.0F) speed *= knockback_ex(w, e, hb, p_after, kd, rage, true) / kb;   // (the push's weight term: knockback_ex)
        e->fighter.percent = p_after;
        Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
        memset(en, 0, sizeof *en);
        if (lift) {
            en->speed[1] = speed * sn;
            if (e->situation == SM_GROUND && en->speed[1] > 0.0F) x->next_status = S4ST_FALL;
        }
        en->speed[0] = dir * (speed * cs);
        en->limit[0] = en->limit[1] = -1.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        en->brake[1] = cp(w, e, CP_DAMAGE_AIR_BRAKE);
        sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
        HitEvent *ev = dealt > 0.0F ? hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e)) : NULL;
        if (ev) {
            ev->hitbox = hitbox;
            ev->angle = hb->angle;
            ev->damage = p_after - p_before;
            ev->launch = (Vec2){ en->speed[0], 0.0F };
            ev->hitlag = ev->hitlag_attacker = ev->hitstun = 0;
            ev->source = source;
            memcpy(&ev->game[S4_EV_STALE], &s, 4);
            if (atk->kind == SM_KIND_ARTICLE) ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
        }
        return;
    }
    Sm4shDamageLog *l = &x->dlog;
    memset(l, 0, sizeof *l);
    l->kb = kb;
    l->angle = ang;
    l->wset = (hb->game & S4_HB_WSET) && !xh;
    l->speed[0] = dir * (speed * cs);
    l->speed[1] = speed * sn;
    // the autolink angle 365 (claim sm4sh.hit.autolink-365): the launch is the attacker's speed this frame (its energies' sum), whatever the
    // knockback (Mario's Super Jump Punch on Fox: (1.6258, 4.8487) at the fx sweep's mario sp_hi 416, (1.2579, 3.4419) at 422; sp_hi_air 421)
    if (hb->angle == 365 && !xh && atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_SM4SH) {
        f32 as[2];
        sm4sh_sum_speed(atk, as);
        l->speed[0] = as[0];
        l->speed[1] = as[1];
        if (e->situation == SM_GROUND && l->speed[1] < 0.0F) l->speed[1] = 0.0F;   // (on the floor not into it: Bowser Jr.'s falling neutral air, nrm_koopajr_air2 426 .. 452)
    }
    // the autolink angle 366 (claim sm4sh.hit.autolink-366): a victim on the floor launches at 80 degrees at the plain speed; one in the air is pulled
    // toward the box's centre: AUTOLINK_PULL_MUL x (the centre - the victim's HipN) + the attacker's speed (its y at least AUTOLINK_ATK_Y_MIN, its length
    // at most AUTOLINK_ATK_MAX), the knockback's length not read; a pull pointing down is shortened toward AUTOLINK_DOWN_MUL straight down
    if (hb->angle == 366 && !xh && source == SM_HSRC_HIT) autolink_366(w, e, atk, hb, dir, speed, l);
    // the autolink angle 367 (claim sm4sh.hit.autolink-367): toward the box's centre from the victim's HipN at the plain speed (Ultimate's 366)
    const Sm4shWeaponDef *awd = sm4sh_is_weapon(atk) ? sm4sh_weapon_def(w, atk) : NULL;
    const bool cwave = awd && awd->cwave;   // (Cloud's Limit wave's hold box keeps its own draw-in, claim sm4sh.cloud.wave)
    if (hb->angle == 367 && !xh && source == SM_HSRC_HIT && !cwave) autolink_367(w, e, hb, speed, l);
    l->hitstun_f = kb * cp(w, e, CP_HITSTUN_MUL);
    l->damage = dealt;
    l->attacker = ai;
    l->hitbox = hitbox;
    l->hurtbox = hurtbox;
    l->source = source;
    l->air = e->situation != SM_GROUND;
    const Sm4shChar *vc = sm4sh_char(w, e);
    l->height = hurtbox >= 0 && (u32)hurtbox < vc->nhurt ? vc->hurt[hurtbox].height : 1;
    s32 st = x->status;
    f32 hmul = hb->hitlag_mul * ((st == S4ST_SQUAT || st == S4ST_SQUAT_WAIT) ? cp(w, e, CP_CROUCH_HITLAG_MUL) : 1.0F);
    if (source == SM_HSRC_HIT) hmul *= elec_mul(w, hb);
    l->hitlag = (hb->flags & SM_HBF_NO_HITLAG) || (source == SM_HSRC_THROW && xh) ? 0 : hitlag_frames(w, dealt, hmul);   // (a throw's: throw_hit's box, claim sm4sh.throw.hitlag)
    // a weapon's 0 % box with knockback stops no one (the Gunner's grenade's contact box, 0 % with 5 knockback, on Fox: hitlag 0 on both sides, mii_g_an3_art
    // 470; claim sm4sh.miigunner.grenade)
    if (source == SM_HSRC_HIT && dealt <= 0.0F && sm4sh_is_weapon(atk) && sm4sh_weapon_def(w, atk) && sm4sh_weapon_def(w, atk)->art == S4ART_GRENADE) l->hitlag = 0;
    if (source == SM_HSRC_HIT && hb->element == S4_EFFECT_SLIP && dealt <= 0.0F && e->situation == SM_GROUND) l->hitlag = 0;   // (sp_diddy_lw_slip 464: hitlag 0)
    if (source == SM_HSRC_HIT && hb->element == S4_EFFECT_STICK) l->hitlag = 5;   // (the sticking hit stops the victim 5 ticks whatever its damage: sp_rockman_s_far 449)
    // the paralysis: the box's hitlag multiplier x 0.433 x the knockback + 0.65 x the damage - 5.485, with no cap. Zero Suit Samus's down smash on
    // Fox at 0 / 50 / 100 / 150 % (multiplier 1, 8.4 dealt, 71.56 / 103.43 / 135.31 / 167.19 knockback) stops 30 / 44 / 58 / 72; the Paralyzer
    // (multiplier 2, 4.2, a fixed 32) 24 at any percent; Corrin's Dragon Fang Shot (multiplier 1.3) tapped 23 (4.2, 45.83), part charged 28
    // (6.125, 54.12), full 43 (11.55, 72.92): sp_szerosuit_lw4_stun, vic_szerosuit_lw4_stun50 / 100 / 150, sp_szerosuit_n_stun,
    // vic_szerosuit_n_stun100, sp_kamui_n_tap, sp_kamui_n_half, sp_kamui_n_hold; claim sm4sh.damage.paralyze. (Before S4-CORRIN3: the larger of
    // the damage's stop x common 336 (capped at 30) and 0.433 x the knockback, which gave the shot 24 / 27 / 31.)
    if (source == SM_HSRC_HIT && hb->element == S4_EFFECT_PARALYZE && !(hb->flags & SM_HBF_NO_HITLAG)) {
        // (Pac-Man's Bell, a match item: the knockback's stop less one: 58.32 / 100.32 / 142.32 knockback stop 24 / 42 / 60 (sp_pacman_n_lv11;
        // pac_bell_p50, pac_bell_p100, R10-S4-FIGHTLEFT))
        if (sm4sh_is_weapon(atk) && sm4sh_cwext(atk)->mitem) {
            const s32 by_kb = (s32)(kb * PARALYZE_PER_KB);
            l->hitlag = (by_kb > l->hitlag ? by_kb : l->hitlag) - 1;
        } else {
            const f32 t = hb->hitlag_mul * PARALYZE_PER_KB * kb + PARALYZE_PER_DAMAGE * dealt + PARALYZE_ADD;
            l->hitlag = t > 0.0F ? (s32)t : 0;
        }
    }
    const bool sleep = !xh && source == SM_HSRC_HIT && hb->element == S4_EFFECT_SLEEP;
    if (sleep) l->hitlag = 0;
    // a bury box (effect 11: Villager's down smash, Wii Fit Trainer's third jab) on a fighter standing on the floor buries it at any percent: the hit's
    // stop, no launch, no hitstun, then Bury (vic_murabito_lw4_bury 416, _bury80, vic_wiifit_jab_bury 438; claim sm4sh.damage.bury); a fighter
    // already in the ground is launched out of it as by any hit
    const bool bury = !xh && source == SM_HSRC_HIT && hb->element == S4_EFFECT_BURY && e->situation == SM_GROUND &&
                      x->status != S4ST_BURY && x->status != S4ST_BURY_WAIT;
    // xgame.hitlag LONGER: another game's hitbox freezes both for the longer of the two games' hitlag
    if (foreign && !(hb->flags & SM_HBF_NO_HITLAG) && w->rules.xg_hitlag == SM_XG_HITLAG_LONGER && xh->hitlag > l->hitlag)
        l->hitlag = xh->hitlag;
    // the SDI multiplier: another game's hitbox's, kept (a Smash 4 attacker's is read live, as native)
    x->xg_sdi = foreign ? 1 : 0;
    x->xg_sdi_mul = foreign ? xh->sdi_mul : 1.0F;
    e->fighter.percent = p_after;
    // (a flower box puts its flower on the victim, or adds to the one there, for the damage dealt x common 535 frames, at most 534: Rest's 21 on
    // Fox, 840: +1 % every common 531 + 1 frames from the stop's end, 434 .. 1253, vic_purin_lw_rest; claim sm4sh.damage.flower)
    if (!xh && source == SM_HSRC_HIT && hb->element == S4_EFFECT_FLOWER) {
        const f32 ft = x->flower_time + dealt * cp(w, e, CP_FLOWER_MUL), mx = cp(w, e, CP_FLOWER_MAX);
        if (x->flower_time <= 0.0F) x->flower_count = 0;
        x->flower_time = ft < mx ? ft : mx;
    }
    x->hitstun = (s32)l->hitstun_f;
    l->level = damage_level(l->hitstun_f);
    l->fly = kb >= sm_param_f(SM_P_SM4SH_TUMBLE_KB, SM_PARAM_COMMON, w->tick);   // tumble from 80 knockback (claim sm4sh.damage.fly)
    // a tumble launched into the floor from the floor bounces off it at the hit: its speed down turned up x GROUND_BOUNCE_KEEP, before the rise below, and
    // the tumble is DamageFlyRoll (0x48; Captain Falcon's down air on Fox standing at 150%: 7.104 down -> 5.683 up + 0.575, mech_floor_captain 440;
    // claim sm4sh.damage.ground-bounce)
    l->roll = l->fly && e->situation == SM_GROUND && l->speed[1] < 0.0F && source == SM_HSRC_HIT;
    if (l->roll) l->speed[1] = -l->speed[1] * GROUND_BOUNCE_KEEP;
    // a tumble's launch rises by (gravity - 0.075) x 5 (claim sm4sh.launch.speed: Fox 0.575)
    if (l->fly)   // (a pull's too: sp_peach_hi_hit 426, 0.385 + 3 + 0.575; Ultimate's pull has none)
        l->speed[1] += (fp(w, e, SM4SH_FP_GRAVITY) - cp(w, e, CP_TUMBLE_GRAVITY_BASE)) * cp(w, e, CP_TUMBLE_GRAVITY_MUL);
    // (a fighter lying on the floor keeps its facing through the hit's stop: one the hit lifts turns to the attacker when the stop ends, one it
    // does not (DownDamage) keeps it; mech_downhit_mario_jab 531 .. 537, _ftilt 534 .. 680)
    const s8 face_before = (s8)e->posture.facing;
    x->down_lr = 0;
    if (lying(x->status)) x->down_lr = (s8)(dir > 0.0F ? -1 : 1);
    else e->posture.facing = dir > 0.0F ? -1 : 1;
    // (a box of no hitlag leaves a stop already running as it is: PK Fire's pillar strikes Fox in the bullet's stop, 5 left at 423, sp_ness_s_pillar;
    // claim sm4sh.ness.pkfire-pillar)
    if (!(source == SM_HSRC_HIT && (hb->flags & SM_HBF_NO_HITLAG) && l->hitlag == 0)) x->stop_victim = l->hitlag;
    x->sdi_cool = 0;
    x->sdi_total[0] = x->sdi_total[1] = 0.0F;
    x->di_stick[0] = x->pad.stick[0];
    x->di_stick[1] = x->pad.stick[1];
    x->launch_pending = l->hitlag > 0;   // (the probe: a throw, with no hitlag, logs no launch event)
    x->elec = source == SM_HSRC_HIT && (hb->element == S4_EFFECT_ELEC || hb->element == S4_EFFECT_PARALYZE) && l->hitlag > 0;
    // Disable (the bind element on a fighter on the ground; claims sm4sh.mewtwo.bind-*): no launch and no hitstun, the hit's stop, then
    // Bind (0x63) for 1.395458 x the percent after the hit + 26.2004 frames (sp_mewtwo_lw_hit / _hit50 / _hit120: 27.665, 97.439, 195.12;
    // the same at 50% on Bowser, sp_mewtwo_lw_hit_koopa50), counted from the stop's first tick
    bool bind = !xh && source == SM_HSRC_HIT && hb->element == S4_EFFECT_BIND && e->situation == SM_GROUND;
    if (bind) {
        l->speed[0] = l->speed[1] = 0.0F;
        l->fly = false;
        x->hitstun = 0;
        x->launch_pending = false;
        x->bind_time = 1.395458F * p_after + 26.2004F - (f32)l->hitlag;   // (the game counts the stop's ticks too; the sim's exec runs after it)
        sm4sh_change_status(w, e, S4ST_BIND);
        x->air_frames = 0;
        x->motion_changed = 0;
    } else if (!xh && source == SM_HSRC_HIT && hb->element == S4_EFFECT_ICE && !(hb->flags & SM_HBF_FLINCHLESS)) {
        // the freeze (claim sm4sh.damage.ice): no hitstun, the launch steeper (ICE_ANGLE_ADD), Ice for ICE_FRAMES_PER_DAMAGE x the damage frames
        // counted from the hit, the stop's included (the sim's exec runs after it)
        f32 sn2, cs2;
        sincos_deg(ang + ICE_ANGLE_ADD, &sn2, &cs2);
        l->speed[0] = dir * (speed * cs2);
        l->speed[1] = speed * sn2;
        if (l->fly) l->speed[1] += (fp(w, e, SM4SH_FP_GRAVITY) - cp(w, e, CP_TUMBLE_GRAVITY_BASE)) * cp(w, e, CP_TUMBLE_GRAVITY_MUL);
        x->hitstun = 0;
        x->elec = 0;
        x->bind_time = ICE_FRAMES_PER_DAMAGE * dealt - (f32)l->hitlag + 1.0F;   // (IceJump on the tick the count passes 0: 783 for the hit at 644)
        sm4sh_change_status(w, e, S4ST_ICE);
        x->air_frames = 0;
        x->motion_changed = 0;
    } else if (sleep) {
        l->speed[0] = l->speed[1] = 0.0F;
        l->hitstun_f = 0.0F;   // (the damage event's hitstun 0: sp_purin_hi_hit 459)
        l->fly = false;
        x->hitstun = 0;
        x->launch_pending = false;
        sm4sh_change_status(w, e, e->situation == SM_GROUND ? S4ST_FURA_SLEEP_START : S4ST_FURA_SLEEP_FALL);
        x->air_frames = 0;
        x->motion_changed = 0;
    } else if (bury) {
        l->speed[0] = l->speed[1] = 0.0F;
        l->fly = false;
        x->hitstun = 0;
        x->launch_pending = false;
        // (the motion: Damage{Lw,N,Hi}{1,2,3} by the hurtbox's height and the box's sound level, sys 0x24 0; both recordings: level 2, DamageLw3)
        l->level = (s32)((hb->sound & 0xFF) > 2 ? 3 : (hb->sound & 0xFF) + 1);
        sm4sh_change_status(w, e, S4ST_BURY);
        if (l->hitlag > 1) x->bind_time -= (f32)(l->hitlag - 1);   // (the game counts the stop's ticks after the hit's; the sim's exec runs after the stop)
        x->air_frames = 0;
        x->motion_changed = 0;
    } else if (!xh && source == SM_HSRC_HIT && hb->element == S4_EFFECT_STICK) {
        l->speed[0] = l->speed[1] = 0.0F;   // (the victim goes on as it was after the stop: sp_rockman_s_far 449)
        l->fly = false;
        x->hitstun = 0;
        x->launch_pending = false;
    } else if (!xh && source == SM_HSRC_HIT && hb->element == S4_EFFECT_SLIP && e->situation == SM_GROUND && !l->fly) {
        // the peel (S4_EFFECT_SLIP): Slip with no damage, the launch dropped (the event's (0, 0)); SlipDamage with it
        x->hitstun = 0;
        x->elec = 0;
        if (dealt <= 0.0F) {   // (the slip keeps the facing: Fox running left onto the peel slips facing left, sp_diddy_lw_slip 464)
            l->speed[0] = l->speed[1] = 0.0F;
            x->launch_pending = false;
            e->posture.facing = face_before;
        }
        sm4sh_change_status(w, e, dealt <= 0.0F ? S4ST_SLIP : S4ST_SLIP_DAMAGE);
        x->air_frames = 0;
        x->motion_changed = 0;
    } else
    set_damage_status(w, e, source == SM_HSRC_HIT && !foreign ? hb->trip : 0.0F, source == SM_HSRC_HIT && !foreign ? hb->game & 7u : 0u);
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
    if (ev) {
        ev->hitbox = hitbox;
        ev->angle = hb->angle;
        ev->damage = dealt;
        ev->knockback = kb;
        ev->launch_angle = ang * (SM4SH_PI / 180.0F);
        ev->launch = (Vec2){ l->speed[0], l->speed[1] };
        ev->hitlag = l->hitlag;
        ev->hitlag_attacker = source == SM_HSRC_THROW || atk->kind != SM_KIND_FIGHTER ? 0 : -1;   // the attacker's side fills it (hit_late)
        // (another game's attacker: the hitlag Smash 4 gave it through the boundary)
        if (foreign) ev->hitlag_attacker = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : hitlag_frames(w, dealt, hb->hitlag_mul * elec_mul(w, hb));
        if (atk->kind == SM_KIND_ARTICLE) ev->game[S4_EV_ITEM] = (s32)atk->art.id + 1;
        ev->hitstun = x->elec ? 0 : x->hitstun;   // (the probe's: the fighter's, which an electric stop shows 0)
        ev->source = source;
        memcpy(&ev->game[S4_EV_HITSTUN], &l->hitstun_f, 4);
        memcpy(&ev->game[S4_EV_STALE], &s, 4);
    }
    // Corrin's lance stuck in the floor pins the one its sticking hit struck (claim sm4sh.kamui.lance-pin): the hit's stop as any (DamageAir), but
    // the ground's Hi damage motion of the hit's level (DamageHi2 on Fox) at a rate of 0.002, and at the stop's end no launch, S4ST_KAMUI_PIN below
    // (sp_kamui_s_pin 391 .. 398)
    const Entity *po = stale_owner(w, atk);
    x->pin_by = 0;
    if (!xh && source == SM_HSRC_HIT && sm4sh_is_weapon(atk) && po != atk && po->kind == SM_KIND_FIGHTER && po->game == SM_GAME_SM4SH &&
        sm4sh_cext(po)->status == KAMUI_ST_S_HANG && !strcmp(sm4sh_char(w, po)->base.name, "kamui") && x->launch_pending &&
        (x->status == S4ST_DAMAGE || x->status == S4ST_DAMAGE_AIR || x->status == S4ST_DAMAGE_FLY)) {
        x->pin_by = (s8)(entity_index(w, po) + 1);
        const s32 h = x->dlog.height;   // (the Hi set whatever the hurtbox: DamageHi2 where the hurtbox's height asks DamageN2, sp_kamui_s_pin 391)
        x->dlog.height = 2;
        const s32 m = damage_motion(w, e, S4ST_DAMAGE);
        x->dlog.height = h;
        if (m >= 0) sm4sh_change_motion_ex(w, e, m, 0.0F, KAMUI_PIN_RATE, false);
        x->motion_changed = 0;
        x->blend_n = x->blend_b = 0;
    }
}

// The meters the damage feeds (sm4sh_meters.c: Little Mac's and Cloud's, by the percent the hit added; a weapon's hit is its owner's)
static void apply_damage(World *w, Entity *e, Entity *atk, const Hitbox *hb, s8 hitbox, s8 hurtbox, u8 source, const XHit *xh)
{
    f32 before = e->fighter.percent;
    apply_damage_body(w, e, atk, hb, hitbox, hurtbox, source, xh);
    sm4sh_counter_vision_hit(w, atk, e);   // (Shulk's Vision attack landing ends its attacker's slow: sm4sh_msc_sys_s4l.c)
    sm4sh_meters_damage(w, e, (Entity *)stale_owner(w, atk), e->fighter.percent - before);
}

static bool face_up(const Sm4shExt *x)
{
    return x->motion == S4M_DOWN_BOUND_U || x->motion == S4M_DOWN_WAIT_U || x->motion == S4M_DOWN_DAMAGE_U3 || x->motion == S4M_DOWN_STAND_U;
}

// ref: msc script_1935 (SlipDamage's main sets int 0x1000000A to common 142 frames, counted down natively), and the hit's own draw (native, not in the
// scripts): a hit that leaves a standing fighter on the floor (Damage) with a hitbox trip rate trips when (common 141 + (common 140 - 141) x 0.5) + the
// rate >= a draw in [0, 1), as Brawl's isSlipDamage and Ultimate's (the 0.5 the handicap's (0 + 1) / 2). A rate of 0 never draws: no trip in the
// recorded Smash 4 hits on standing fighters (claim sm4sh.damage.slip). The draw is the game's own generator, which is not replayed: the harness
// serves the traced outcome (oracle point rng.slip_damage).
static bool slip_damage(World *w, Entity *e, f32 trip)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (w->rules.no_trips || !(trip > 0.0F) || x->slip_nodmg > 0) return false;
    const f32 lo = cp(w, e, CP_SLIP_RATE_MIN), p = lo + (cp(w, e, CP_SLIP_RATE_MAX) - lo) * 0.5F + trip;
    const f32 r = (f32)rng_gameplay(w, entity_index(w, e), "slip_damage", 1u << 24) * (1.0F / 16777216.0F);
    return p >= r;
}

static void set_damage_status(World *w, Entity *e, f32 trip, u32 level)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shDamageLog *l = &x->dlog;
    s32 st;
    if (l->fly) st = l->roll ? S4ST_DAMAGE_FLY_ROLL : S4ST_DAMAGE_FLY;
    // a hit on a fighter lying on the floor that does not lift it: DownDamage (0x57; Mario's forward tilt on Fox at 0%, launched along the floor,
    // mech_jabreset_mario_ftilt 534; his jab and down tilt lift him: DamageAir; claim sm4sh.damage.down-damage)
    else if (lying(x->status) && e->situation == SM_GROUND && l->speed[1] <= 0.0F && !x->elec) st = S4ST_DOWN_DAMAGE;
    else if (e->situation != SM_GROUND || l->speed[1] > 0.0F) st = S4ST_DAMAGE_AIR;
    else st = S4ST_DAMAGE;
    // the crumple: a box of attack level 1 or more (Hitbox.game = level + 1) on a standing fighter is SavingDamage (0x139), launched nowhere
    // (Ryu's Focus Attack charged past its first level: Fox at 0%, launch (0, 0), hitstun 10, mech_crumple_ryu35 425; claim sm4sh.damage.crumple)
    if (level >= 2 && e->situation == SM_GROUND && !x->elec && (st == S4ST_DAMAGE || st == S4ST_DAMAGE_AIR)) {
        st = S4ST_SAVING_DAMAGE;
        x->dlog.speed[0] = x->dlog.speed[1] = 0.0F;
        x->dlog.saving = (u8)(level - 1);
    }
    // the trip: SlipDamage (0x84) with no hitstun, the launch along the floor (mech_trip_wario 369: Wario's dash attack's late hit, rate 1, hitstun 0)
    if (st == S4ST_DAMAGE && !x->elec && slip_damage(w, e, trip)) {
        st = S4ST_SLIP_DAMAGE;
        x->hitstun = 0;
    }
    sm4sh_change_status(w, e, st);
    x->air_frames = 0;   // (a hit's damage status starts the count of frames in the air again: claim sm4sh.damage.air-frames-rehit)
    // (the damage statuses' script sets the regrab lockout, an electric hit's comes with its stop's end; claim sm4sh.cliff.damage-lockout; the trip's
    // does not: mech_trip_wario 369)
    if (!x->elec && st != S4ST_SLIP_DAMAGE) x->cliff_no_catch = (s32)cp(w, e, CP_DAMAGE_NO_CATCH);
    // the motion set now advances from the tick the stop ends
    x->motion_changed = 0;
}

// The victim's side: its first hit contact this tick (log order) becomes the damage.
static void resolve_victim(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER || !c->nhits) return;
    // of several attackers' the lower port's, or the tiebreak rule's draw (hit_first_contact)
    s32 first = sm_tiebreak_random(w) ? hit_first_contact(w, entity_index(w, e), SM_HEV_HIT, 0, false) : c->first_hit;
    // (a contact on an invincible body is the attacker's stop alone: the first that isn't, if any; claim sm4sh.hit.invincible-connect)
    for (u32 i = (u32)first; w->hitlog.ev[first].mute && ++i < w->hitlog.n;)
        if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].victim == (s8)entity_index(w, e) && !w->hitlog.ev[i].mute) first = (s32)i;
    if (w->hitlog.ev[first].mute) return;
    const HitEvent *hev = &w->hitlog.ev[first];
    Entity *atk = &w->entities[hev->attacker];
    // a contact across the boundary (sm_xhit.h) is read from its XHit, never from the attacker
    const XHit *xh = xg_get(w, hev->xg);
    Hitbox tmp;
    if (xh) sm4sh_xg_decode(xh, &tmp);
    const Hitbox *hb = xh ? &tmp : &atk->hit.hb[hev->hitbox];
    // (a hit by a fighter's own box takes the victim out of the jostle solve for its stop and 8 ticks, an article's for its stop only: sm4sh.jostle.hit-ignore,
    // sm4sh.jostle.article-stop)
    sm4sh_ext(e)->j_hitv = 1;
    apply_damage(w, e, atk, hb, hev->hitbox, hev->other, SM_HSRC_HIT, xh);
    // its sound (sm4sh_sound.h); another game's hit sounds as its own game plays it (crossgame.md §2.13)
    if (xh && xh->game != SM_GAME_SM4SH) xg_sound_hit(w, e, xh);
    else sm4sh_sound_hit(w, e, atk, hb);
}

// A shield hit on this fighter (its first this tick): shield damage (dealt x 1.19 + the hitbox's), the
// shieldstun (dealt x 0.58 + 4), hitlag as a hit's, the push away (the stun's value x 0.09) and
// GuardDamage (claims sm4sh.guard.*).
static void resolve_shield(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER || !c->nshield || c->nhits) return;
    const HitEvent *sev = &w->hitlog.ev[c->first_shield];
    Entity *atk = &w->entities[sev->attacker];
    const XHit *xh = xg_get(w, sev->xg);   // across the boundary: the XHit's, never the attacker's
    Hitbox tmp;
    if (xh) sm4sh_xg_decode(xh, &tmp);
    const Hitbox *hb = xh ? &tmp : &atk->hit.hb[sev->hitbox];
    Sm4shExt *x = sm4sh_ext(e);
    f32 dealt = xh ? xh->damage : sm4sh_stale_damage(w, atk, hb);
    // a counter takes the attack (sm4sh_msc_sys_s4l.c): no shield damage or stun, the counter's stop for both
    // (another game's attack too: its contact came in as a shield contact on the counter's body, sm4sh_hit.c xg_test_shield; its stop goes back
    // through the boundary below)
    if (sm4sh_counter_ready(w, e)) {
        // Lucario's Double Team (sm4sh_msc_sys_s4p.c): the contact only raises the status flag 0x2100000D, which its main reads on the next
        // tick (the change is the script's); the attacker stops for a hit's hitlag, the fighter for none (sp_lucario_lw_jab_mid)
        bool dteam = sm4sh_s4p_double_team(w, e);
        s32 n = 0, nat = 0;
        if (dteam) {
            sm4sh_work_flag_set(w, e, 0x2100000Du, true);
            nat = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : hitlag_frames(w, dealt, hb->hitlag_mul);
        } else {
            {
                const f32 r = xh ? xg_unit_ratio(w, atk, e) : 1.0F;
                sm4sh_counter_from(w, e, v3(atk->posture.pos.x * r, atk->posture.pos.y * r, atk->posture.pos.z * r));
            }
            n = sm4sh_counter_enter(w, e, dealt, xh ? atk->posture.pos.x * xg_unit_ratio(w, atk, e) : atk->posture.pos.x);
            nat = n;
            // (Corrin's Counter Surge: the attacker stops for its hit's hitlag, she for none: sp_kamui_lw_hit, Fox 10 ticks)
            if (sm4sh_counter_kamui(w, e) || sm4sh_counter_shulk(w, e)) nat = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : hitlag_frames(w, dealt, hb->hitlag_mul);   // (and Shulk's Vision: Fox 5, sp_shulk_lw_jab)
            if (sm4sh_counter_gekkouga_stop(w, e) >= 0) nat = sm4sh_counter_gekkouga_stop(w, e);
            if (sm4sh_counter_shulk(w, e)) sm4sh_counter_vision_slow(w, e, atk, xh != NULL, nat);
        }
        HitEvent *cev = hitlog_add(w, SM_HEV_SHIELD_RESOLVE, sev->attacker, (s8)entity_index(w, e));
        if (cev) {
            cev->hitbox = sev->hitbox;
            cev->hitlag = n;
            cev->hitlag_attacker = nat;
            // (the counters without a stop of their own leave no shield event in the probe's log: Corrin's Counter Surge, Lucario's Double
            // Team, Shulk's Vision, Greninja's Substitute; sp_kamui_lw_hit, sp_lucario_lw_jab_mid, sp_shulk_lw_jab, sp_gekkouga_lw_jab)
            cev->mute = (u8)(dteam || sm4sh_counter_kamui(w, e) || sm4sh_counter_shulk(w, e) || sm4sh_counter_gekkouga_stop(w, e) >= 0);
            f32 sm = 1.0F;
            hit_mul(w, atk, hb, &sm);
            memcpy(&cev->game[S4_EV_STALE], &sm, sizeof sm);
        }
        if (xh && xg_cross(atk, e)) {
            XHitResult r;
            memset(&r, 0, sizeof r);
            r.contact = SM_XC_SHIELD;
            r.record = SM_REC_SHIELD;
            r.hitlag = nat;
            xg_back(w, xh, &r);
        }
        return;
    }
    // Pit's and Dark Pit's Guardian Orbitars (claim sm4sh.pit.orbitar-hp): the hit costs them its damage, both fighters stop for a hit's hitlag and
    // Pit is pushed 0.412 along the floor; no shield damage, stun or status change
    if (sm4sh_orbitars_up(w, e)) {
        sm4sh_orbitars_hit(w, e, dealt);
        // (a rapid jab's box: the drain and the push, no stop for Pit and no shield event; the attacker's stop is its own, claim
        // sm4sh.pit.orbitar-rapid-jab)
        const bool nostop = !xh && (hb->flags & S4_HBF_NO_ORBITAR_STOP);
        s32 n = nostop ? 0 : hitlag_frames(w, dealt, 1.0F);
        x->stop_victim = n;
        f32 away = atk->posture.pos.x * xg_unit_ratio(w, atk, e) < e->posture.pos.x ? 1.0F : -1.0F;
        Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
        memset(en, 0, sizeof *en);
        en->speed[0] = away * 0.412F;
        en->limit[0] = en->limit[1] = -1.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        en->brake[1] = cp(w, e, CP_DAMAGE_AIR_BRAKE);
        sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
        if (nostop) return;
        HitEvent *oev = hitlog_add(w, SM_HEV_SHIELD_RESOLVE, sev->attacker, (s8)entity_index(w, e));
        if (oev) {
            oev->hitbox = sev->hitbox;
            oev->hitlag = n;
            oev->hitlag_attacker = -1;
            f32 sm = 1.0F;
            if (xh && xh->game == SM_GAME_SM4SH) memcpy(&sm, &xh->native[0], 4);
            else if (!xh) hit_mul(w, atk, hb, &sm);
            memcpy(&oev->game[S4_EV_STALE], &sm, sizeof sm);
        }
        return;
    }
    // The perfect shield (claim sm4sh.guard.just): a hit in GuardOn's first frames (int var 0x11000003, common 213 x the fighter's float 249
    // + 0.5, counted down by each main: 4 on Fox, so the hit of the guard's frame 2 is one, frame 3's not, mech_just_on_389 / 388) takes no
    // shield damage, its shieldstun takes common 215 on the dealt term and the push common 216 more (0.0675655 against 0.497025 for Mario's
    // jab); GuardDamage's init then lets GuardOff attack for common 214 frames (msc script_413). The release has none (mech_just_off_*).
    s32 just_frames = (s32)(cp(w, e, CP_JUST_FRAMES) * sm4sh_fp(w, e, 249) + 0.5F);
    bool just = x->status == S4ST_GUARD_ON && x->status_frame + 1 < just_frames;
    if (!just) e->hit.shield.health -= dealt * cp(w, e, CP_SHIELD_DAMAGE_MUL) + cp(w, e, CP_SHIELD_DAMAGE_ADD) + hb->shield_damage;
    e->hit.shield.size = sm4sh_shield_size(w, e, e->hit.shield.health);
    x->shield_prev = e->hit.shield.health;
    f32 stun = dealt * cp(w, e, CP_SHIELDSTUN_MUL) * (just ? cp(w, e, CP_JUST_STUN_MUL) : 1.0F) + cp(w, e, CP_SHIELDSTUN_ADD);
    s32 n = (hb->flags & SM_HBF_NO_HITLAG) ? 0 : hitlag_frames(w, dealt, shield_hitlag_mul(hb->hitlag_mul));
    x->stop_victim = n;
    x->shield_stun = (s32)stun;
    f32 away = atk->posture.pos.x * xg_unit_ratio(w, atk, e) < e->posture.pos.x ? 1.0F : -1.0F;
    sm4sh_change_status(w, e, S4ST_GUARD_DAMAGE);
    x->motion_changed = 0;
    Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
    memset(en, 0, sizeof *en);
    en->speed[0] = away * stun * cp(w, e, CP_SHIELD_PUSH_MUL) * (just ? cp(w, e, CP_JUST_PUSH_MUL) : 1.0F);
    x->guard_just = just ? (u8)cp(w, e, CP_JUST_ACT) : 0;
    if (just) x->guard_hold = 0;   // (msc script_413: a perfect shield ends the minimum hold)
    en->limit[0] = en->limit[1] = -1.0F;
    en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
    en->brake[1] = cp(w, e, CP_DAMAGE_AIR_BRAKE);
    sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
    HitEvent *ev = hitlog_add(w, SM_HEV_SHIELD_RESOLVE, sev->attacker, (s8)entity_index(w, e));
    if (ev) {
        ev->hitbox = sev->hitbox;
        ev->hitlag = n;
        ev->hitlag_attacker = -1;
        f32 sm = 1.0F;
        if (xh && xh->game == SM_GAME_SM4SH) memcpy(&sm, &xh->native[0], 4);
        else if (!xh) hit_mul(w, atk, hb, &sm);
        memcpy(&ev->game[S4_EV_STALE], &sm, sizeof sm);
    }
}

// Weapons: their reflects and hits (sm4sh_weapon.c); a fighter's side of a reflect (its reflect status).
static void resolve_article(World *w, Entity *e, HitCtx *c)
{
    (void)c;
    if (sm4sh_is_weapon(e)) sm4sh_weapon_resolve(w, e);
    else if (e->kind == SM_KIND_FIGHTER) sm4sh_weapon_reflector_resolve(w, e);
}

const HitStage kSm4shResolve[S4_RESOLVE_STAGES] = { hit_gather, resolve_victim, resolve_shield, resolve_article };

// The attacker's side after every victim resolved: a hit or shield contact stops it for its largest
// hitlag this tick; the move enters the staleness queue; a shield contact pushes it back
// (dealt x 0.04 + 0.025, claim sm4sh.guard.attacker-push).
// The owner of an anchored limb whose box hit (sm4sh_weapon.c): stopped as long as the limb, its motion held (no creep), as the duck's
// smash boxes stop Duck Hunt (claim sm4sh.kamui.limb-stop).
// DamageModule's add_damage (sys 0x24 selector 9: the amount): the fighter hurts itself, no hit, no stop, no reaction. Charizard's Flare Blitz
// (5 % as the rush starts, 1 % every 10 frames of the blown-back status: sp_lizardon_s_hit 402, 411 .. 451), Ike's and Roy's full charges,
// Dedede's: the probe logs it as a hit and a damage event on the fighter with no attacker, damage 0, the percent showing the amount (claim
// sm4sh.damage.self-add)
void sm4sh_self_damage(World *w, Entity *e, f32 amount)
{
    if (amount <= 0.0F) return;
    e->fighter.percent += amount;
    if (e->fighter.percent > 999.0F) e->fighter.percent = 999.0F;
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, -1, (s8)entity_index(w, e));
    if (ev) {
        ev->damage = 0.0F;
        ev->knockback = 0.0F;
        ev->hitlag = 0;
        ev->hitstun = 0;
        ev->launch = (Vec2){ 0.0F, 0.0F };
    }
}

void sm4sh_attack_stop_plain(World *w, Entity *e, s32 frames)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    x->inflicted = 1;
    if (frames <= 0 || x->stop_victim != 0 || x->stop_attack >= frames) return;
    x->stop_attack = frames;
    x->stop_attack_n = frames;
    x->stop_frame0 = x->frame;
    x->creep_moved = x->creep_moved_y = 0.0F;
    x->gravity_early = 0;
    x->stop_early = 0;
    x->creep = 0;
    x->stop_one = 0;
}

static void resolve_attacker(World *w, Entity *e)
{
    s8 me = (s8)entity_index(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    s32 best = -1;
    bool shield = false, any = false, fighter_hit = false, muted = true;
    const Hitbox *used = NULL;
    // what other games' victims decided (sm4sh_hit.c's XgRules.back), taken with this tick's own contacts
    bool xany = x->xg_any != 0, xshield = x->xg_shield != 0;
    s32 xhl = x->xg_hitlag, xmove = x->xg_move;
    u32 xinst = x->xg_instance;
    f32 xpush = x->xg_push_x;
    x->xg_any = x->xg_shield = 0;
    x->xg_hitlag = 0;
    x->xg_push_x = 0.0F;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker != me || ev->hitbox < 0) continue;
        if (ev->kind != SM_HEV_HIT && ev->kind != SM_HEV_SHIELD) continue;
        // a contact with another game's fighter: that game's outcome came back through the boundary
        if (ev->victim >= 0 && w->entities[ev->victim].game != e->game) continue;
        const Hitbox *hb = &e->hit.hb[ev->hitbox];
        f32 dealt = sm4sh_stale_damage(w, e, hb);
        s32 n = (hb->flags & SM_HBF_NO_HITLAG) || (hb->bone == S4_BONE_ART && x->status != S4ST_CATCH_ATTACK && !sm4sh_throwing(x->status)) || (ev->kind == SM_HEV_HIT && (hb->element == S4_EFFECT_PARALYZE || hb->element == S4_EFFECT_SLEEP)) ? 0 : hitlag_frames(w, dealt, ev->kind == SM_HEV_HIT ? hb->hitlag_mul * elec_mul(w, hb) : shield_hitlag_mul(hb->hitlag_mul));
        // (a cape's turn: the stop of the damage it dealt, Dr. Mario's 1.12 in it, reverse_hit's event)
        if (ev->kind == SM_HEV_HIT && hb->element == S4_EFFECT_REVERSE)
            for (u32 j = i + 1; j < w->hitlog.n; j++)
                if (w->hitlog.ev[j].kind == SM_HEV_DAMAGE && w->hitlog.ev[j].attacker == me && w->hitlog.ev[j].victim == ev->victim && w->hitlog.ev[j].hitlag_attacker >= 0) n = w->hitlog.ev[j].hitlag_attacker;
        // a counter's stop is its own (the SHIELD_RESOLVE event it logged carries the frames)
        if (ev->kind == SM_HEV_SHIELD)
            for (u32 j = 0; j < w->hitlog.n; j++) {
                const HitEvent *rv = &w->hitlog.ev[j];
                if (rv->kind == SM_HEV_SHIELD_RESOLVE && rv->attacker == me && rv->victim == ev->victim && rv->hitlag_attacker >= 0) n = rv->hitlag_attacker;
            }
        // a hit Ryu's Focus Attack took stops the attacker as long as Ryu (the DAMAGE event's hitlag: apply_damage)
        if (ev->kind == SM_HEV_HIT)
            for (u32 j = 0; j < w->hitlog.n; j++) {
                const HitEvent *dv = &w->hitlog.ev[j];
                if (dv->kind == SM_HEV_DAMAGE && dv->attacker == me && dv->victim == ev->victim && (dv->game[S4_EV_ARMOR] == S4_ARMOR_FOCUS || dv->game[S4_EV_ARMOR] == S4_ARMOR_BAT)) n = dv->hitlag;   // (Bat Within: 0, sp_bayonetta_wt_mii 408)
            }
        if (n > best) best = n;
        if (!ev->mute) muted = false;
        if (!used) used = hb, shield = ev->kind == SM_HEV_SHIELD;
        if (ev->victim >= 0 && w->entities[ev->victim].kind == SM_KIND_FIGHTER) fighter_hit = true;
        any = true;
    }
    if (!any && !xany) return;
    x->inflicted = 1;
    sm4sh_msc_mii_inflict(w, e);
    // Cloud's Cross Slash strikes (0x153, 0x157) take the next strike only after a contact: the status reads its flag 0x21000011 (script_2264)
    // and no script sets it, the game's code does at the contact (sp_cloud_s_hold 566: sys16(10 21000011) 1 after the first strike hit Fox;
    // sp_cloud_s_left, no one in reach: 0 to the end). Claim sm4sh.cloud.cross-slash-chain (a shield's contact is not recorded)
    if ((x->status == 0x153 || x->status == 0x157) && !strcmp(sm4sh_char(w, e)->base.name, "cloud")) sm4sh_work_flag_set(w, e, 0x21000011u, true);
    if (fighter_hit && !shield) sm4sh_msc_s4x_inflict(w, e);   // (Charizard's Flare Blitz: the rush has hit, sm4sh_msc_sys_s4x.c)
    if (xhl > best) best = xhl;
    f32 used_dealt = 0.0F;
    muted = muted && !xany;   // (only invincible bodies met: the stop, held still, and no entry in the staleness queue)
    if (used) {
        used_dealt = sm4sh_stale_damage(w, e, used);
        if (!muted) stale_push(e, used->move, used->instance);
    } else {
        stale_push(e, xmove, xinst);
        shield = xshield;
    }
    // A multi-hit aerial (its game script loops its hitboxes: Pit's and Zelda's neutral air) stops its attacker plainly: no creep,
    // no gravity step, the event's hitlag_attacker 0 (claim sm4sh.hit.air-creep; every air hit of the recordings)
    // The rapid jab (Attack100, whose game script loops its boxes too) stops its attacker the same way on the ground (the sweep's kirby jab
    // 426 .. 458: the event's hitlag_attacker 0, the frame held at 12 / 16 through the stop; claim sm4sh.hit.rapid-plain)
    bool plain = false;
    if (x->status == S4ST_ATTACK_AIR && e->situation == SM_AIR && !shield) {
        const Sm4shMotionDef *md = sm4sh_motion_def(w, e, x->motion);
        plain = md && script_loops(w, md->game);
        x->air_plain = plain;
    }
    if (x->status == S4ST_ATTACK_100 && x->motion == S4M_ATTACK100 && !shield) plain = true;
    // (and so does a ground move whose game script loops its boxes: Zelda's jab, whose three hits hold her frame at 10 / 12 / 14 with no
    // attacker hitlag in the events, jab_zelda_tap1 424 .. 444; a special's too: Fire Fox's charge flames on Mario, his frame held at 21 through
    // each stop, the events' hitlag_attacker 0, mech_oos_upb 422 .. 426; claim sm4sh.hit.loop-plain)
    // A throw's looped boxes on the fighter it holds are not plain: Pac-Man's, Zelda's down throws stop him 7 / 2 ticks a hit with the creep (the
    // events' hitlag_attacker, throw_pacman_d 445, his frame 16.18 in the stop; throw_zelda_d 458), Kirby's and Meta Knight's last box 5
    // (throw_kirby_d 470); their looped ones with no hitlag (argument 37) stop no one (claim sm4sh.grab.throw-hit-stop)
    if (e->situation == SM_GROUND && !shield && !plain && !sm4sh_throwing(x->status)) {
        const Sm4shMotionDef *md = sm4sh_motion_def(w, e, x->motion);
        plain = md && script_loops(w, md->game);
    }
    // A throw's box on the fighter it holds stops the thrower plainly (its frame held, the event's hitlag_attacker 0) when it has no knockback
    // (Charizard's down throw, kbg / wkb / bkb 0: 23 held 5 ticks, throw_lizardon_d 438; Sonic's, throw_sonic_d) or loops with fire or
    // electricity (Ness's down throw, effect 5: 9 held 5 ticks, throw_ness_d 429; Pikachu's forward throw, effect 3: throw_pikachu_f 405); the
    // other looped ones creep (Pac-Man's effect 2, Zelda's 26, Bowser's up throw's 2) as a lone box does (Zero Suit Samus's forward throw's
    // electric one: 8). Fitted on the census's 100 throws with boxes (Tier 4, claim sm4sh.grab.throw-hit-stop)
    if (sm4sh_throwing(x->status) && used && !shield) {
        const Sm4shMotionDef *md = sm4sh_motion_def(w, e, x->motion);
        const bool loops = md && script_loops(w, md->game);
        if ((used->kbg == 0.0F && used->wkb == 0.0F && used->bkb == 0.0F) || (loops && (used->element == S4_EFFECT_ELEC || used->element == S4_EFFECT_FIRE))) plain = true;
        // (and a box on the Pikmin that holds the fighter, Olimar's down throw's first: his frame 22 held 5 ticks, the event's 0, throw_pikmin_d 466)
        if (used->bone == S4_BONE_ART) plain = true;
    }
    // (a special's capture hitting the fighter it holds stops plainly too: Dark Dive's looped boxes, its frame held at 3 through the stop and
    // its frames in the air counting on, ganon sp_hi 417 .. 424; claim sm4sh.ganon.dive-cling)
    if (x->catch_target >= 0 && sm4sh_inhale_holding(w, e) && !shield) plain = x->air_plain = true;   // (its script loops by a jump back, not a loop command; the finisher's hit creeps: 470)
    // (and Flare Blitz's rush: its frame held at 3 through the stop, the event's hitlag_attacker 0, sp_lizardon_s_hit 405 .. 410; fitted, claim
    // sm4sh.lizardon.blitz-recoil)
    if (!shield && sm4sh_msc_s4x_blitz_rush(w, e)) plain = true;
    // a box that is an article's (Duck Hunt's smashes: the duck's, claim sm4sh.duckhunt.smash-delay) stops its owner without the creep and logs 0
    bool art_box = used && (x->hb_delay[used - e->hit.hb] & 0x80);
    // the attacker's hitlag into this tick's damage / shield events on its victims (its own game's)
    for (u32 i = 0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->victim >= 0 && w->entities[ev->victim].game != e->game) continue;
        if (ev->attacker == me && (ev->kind == SM_HEV_DAMAGE || ev->kind == SM_HEV_SHIELD_RESOLVE) && ev->hitlag_attacker < 0)
            ev->hitlag_attacker = best > 0 && !plain && !art_box ? best : 0;
    }
    if (best > 0 && x->stop_victim == 0) {
        x->j_hit = fighter_hit;   // (a hit on a fighter takes the attacker out of the jostle solve through its stop and 8 ticks: sm4sh.jostle.hit-ignore; one on an article doesn't)
        x->stop_attack = best;
        x->stop_attack_n = best;
        x->stop_frame0 = x->frame;
        x->creep_moved = x->creep_moved_y = 0.0F;
        x->gravity_early = 0;
        x->stop_early = 0;
        // the motion creeps through a hit's stop, not a shield's (the probe: Mario's jab on a shield
        // holds frame 1)
        x->creep = !shield && !plain && !art_box && !muted;
        x->stop_plain = plain || art_box;   // (the game counts these on its victim stop, the probe's hitlag_victim: the shield holds, sm4sh_game.c)
        // (a creeping stop of one frame holds the motion the next tick too, crept by a quarter step, and the motion goes on from there: the
        // Limit Cross Slash's third strike, hitlag 1 at 562 and 569, frames 2.667 -> 3 -> 4.333 and 11 -> 11.333 -> 12.667 (meter_cloud_limit_s);
        // the only one-frame stops in the recordings; claim sm4sh.hit.stop-one)
        x->stop_one = (u8)(x->creep && best == 1);
    }
    if (best > 0 && !shield && fighter_hit) { sm4sh_msc_s4m_roll_hit(w, e); sm4sh_msc_s4y_roll_hit(w, e); }   // (Yoshi's Egg Roll slows by it, sm4sh_msc_sys_s4y.c; Rollout's full-charge roll bounces off what it hit: sm4sh_msc_sys_s4m.c)
    // The rapid jab past fighter_param 88 ("connects before pushback": 5 for every rapid jabber) contacts in its status (Attack100Start's,
    // the loop's and the finisher's): each further hit pushes the attacker back at 0.55, braking as off a shield (Meta Knight's sixth
    // hit, snd_metaknight_jab_hit 438: the damage energy -0.55, then -0.4895 = 0.55 - his friction 0.055 x 1.1; Kirby's finisher,
    // jab_kirby_rapid 470; Fox's after his start's hit, sp_kirby_n_mash 558; claim sm4sh.attack.rapid-rebound). Ultimate's rule
    // (ult.attack.rapid-rebound) with Smash 4's count.
    bool rebound = false;
    if (used && !shield && x->status == S4ST_ATTACK_100 && e->situation == SM_GROUND && x->a100_hits < 255 && ++x->a100_hits > (u8)fp(w, e, FP_RAPID_REBOUND_COUNT))
        rebound = true;
    if (shield || rebound) {
        f32 v = rebound ? RAPID_REBOUND_SPEED : used_dealt * cp(w, e, CP_ATTACKER_PUSH_MUL) + cp(w, e, CP_ATTACKER_PUSH_ADD);
        // (off another game's shield: the push that game gave, braking by Smash 4's own rule)
        x->push_speed = used ? -(f32)e->posture.facing * v : xpush;
        Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
        memset(en, 0, sizeof *en);
        en->speed[0] = x->push_speed;
        en->limit[0] = en->limit[1] = -1.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION) * cp(w, e, CP_ATTACKER_PUSH_BRAKE);
        en->brake[1] = cp(w, e, CP_DAMAGE_AIR_BRAKE);
        sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
    }
}

// --- clank -------------------------------------------------------------------------------------------------
// Hitbox against hitbox (claim sm4sh.hit.clank, one traced case: Mario's jab 1 against Fox's): both
// attacks end (no hitboxes from the clank on), each fighter goes to ReboundStop for the hitlag of the
// stronger hitbox and slides back; after it, Rebound. The slide and Rebound's length are the traced values
// for that damage (the native formula isn't read: divergence sm4sh.hit.rebound-constants).
#define REBOUND_SPEED 0.5394F
#define REBOUND_FRAMES 10.549F

static void clank_side(World *w, Entity *e, f32 dealt)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_hit_clear_attacks(e);
    x->rebound_speed = -(f32)e->posture.facing * REBOUND_SPEED;
    sm4sh_change_status(w, e, S4ST_REBOUND_STOP);
    x->motion_changed = 0;
    x->stop_victim = hitlag_frames(w, dealt, 1.0F);
}

void sm4sh_clank_side(World *w, Entity *e, f32 d) { clank_side(w, e, d); }

void sm4sh_on_clank(World *w, Entity *other, u32 ho, Entity *self, u32 hs)
{
    f32 da = sm4sh_stale_damage(w, other, &other->hit.hb[ho]), db = sm4sh_stale_damage(w, self, &self->hit.hb[hs]);
    // both sides stop for the hitlag of the stronger hitbox (the probe: Mario's jab 2.625 against Fox's,
    // 6 frames each, where Fox's own damage would give 5; claim sm4sh.hit.clank)
    f32 d = da > db ? da : db;
    clank_side(w, other, d);
    clank_side(w, self, d);
    s8 io = (s8)entity_index(w, other), is = (s8)entity_index(w, self);
    s8 lo = io < is ? io : is, hi = io < is ? is : io;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_CLANK && w->hitlog.ev[i].attacker == lo && w->hitlog.ev[i].victim == hi) return;
    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, lo, hi);
    if (ev) ev->hitbox = -1;
}

#define CAPTURE_HI_HEIGHT 10.6F   // (the recordings bracket the split between Bowser 8.2 (Lw) and Roy 11.4 (Hi); Marth's hold goes Lw -> Hi between 10.45 and 10.72 (S4-29): claim sm4sh.capture.pulled-hi)

// The held fighter's motion set: Hi (CapturePulled 0x88, CaptureWait 0x89, CaptureDamage 0x8A) while the grabber's ThrowN joint is at
// CAPTURE_HI_HEIGHT or more above its feet, else Lw (0x8B, 0x8C, 0x8D); decided every tick of CapturePulled, the later statuses keep the set
// (ref: msc script_1088 (the test), 1092 / 1093 (CapturePulled's switch), 1100 (CaptureWait's motion from the current one))
static bool motion_is_hi(s32 m) { return m == S4M_CAPTURE_PULLED_HI || m == S4M_CAPTURE_WAIT || m == S4M_CAPTURE_DAMAGE; }

static bool capture_hi(World *w, Entity *e)
{
    const Sm4shExt *xv = sm4sh_ext(e);
    return xv->captured_by >= 0 && xv->captured_by < w->nentities &&
           sm4sh_ext(&w->entities[xv->captured_by])->throw_joint.y >= e->posture.pos.y + CAPTURE_HI_HEIGHT;
}

// --- a special's capture (Robin's Nosferatu; claim sm4sh.reflet.nosferatu) ----------------------------------------------
// The grab box's own action, 0xF6 (CatchedReflet, msc scripts 1963 .. 1967), puts the one caught in that status while the grabber stays in its
// special. Each frame its stop energy is 0.2 of the way from its node, its Rot joint 1 ahead of its facing and 0.12 up, to the grabber's box
// spot (the box's offset: 14 ahead and 10 up of Robin), set after the frame's step from where it stood before it, which the next frame's step
// uses: the catch's frame shows the speed and no step, the next frame the same speed and its step (sp_reflet_lw_hit 424 / 425: (-0.3513,
// 0.3778), then 426 (-0.2811, 0.3023)). Its clatter (common 477, 155 frames; no mash is read)
// counts down a frame at a time; at 0 it jumps out (CaptureJump, 0x43) and the grabber goes on to its special's end (Robin's 0x15F) in the same
// frame (sp_reflet_lw_hit 579).
#define CATCHED_PULL 0.2F
#define CATCHED_NODE_AHEAD 1.0F
#define CATCHED_NODE_UP 0.12F
#define CAPTURE_JUMP_Y 2.0F   // the jump's gravity energy and stop energy (sp_reflet_lw_hit 579: 2, then less Fox's gravity 0.19 a tick; 1 away from the
#define CAPTURE_JUMP_X 1.0F   // way he faces, less his air friction 0.015 a tick; the game code's kinetic type 0x57)

static void catched_pull(World *w, Entity *v, Vec3 at)
{
    Sm4shExt *xv = sm4sh_ext(v);
    if (xv->captured_by < 0 || xv->captured_by >= w->nentities) return;
    const Entity *g = &w->entities[xv->captured_by];
    Vec3 rot = sm4sh_xg_hold_anchor(w, v);
    f32 nx = at.x + (f32)v->posture.facing * CATCHED_NODE_AHEAD, ny = at.y + rot.y + CATCHED_NODE_UP;
    f32 tx = g->posture.pos.x + (f32)g->posture.facing * xv->sf[2], ty = g->posture.pos.y + xv->sf[1];
    Sm4shEnergy *en = &xv->en[S4_KE_STOP];
    en->speed[0] = CATCHED_PULL * (tx - nx);
    en->speed[1] = CATCHED_PULL * (ty - ny);
}

static void special_capture(World *w, Entity *g, Entity *v, const Sm4shGrabBox *b)
{
    Sm4shExt *x = sm4sh_ext(g), *xv = sm4sh_ext(v);
    x->catch_target = (s8)entity_index(w, v);
    xv->captured_by = (s8)entity_index(w, g);
    xv->captured = 1;
    f32 oy = b->offset.y, oz = b->offset.z;
    sm4sh_hit_clear_grabs(g);
    x->mw.sint[0xB] = 1;   // (the special's catch state, CATCH_START: Robin's 0x155 goes on to 0x15E at its motion's end, script_2334)
    sm4sh_change_status(w, v, S4ST_CATCHED_REFLET);
    xv->motion_changed = 0;
    xv->sf[1] = oy, xv->sf[2] = oz;
    catched_pull(w, v, v->posture.pos);
}

bool sm4sh_catched_drain(const World *w, const Entity *atk, const Entity *vic)
{
    const Sm4shExt *xv = sm4sh_cext(vic);
    return xv->status == S4ST_CATCHED_REFLET && xv->captured && xv->captured_by == entity_index(w, atk);
}

// --- grab and throw ------------------------------------------------------------------------------------------
// The grab boxes against the others' hurtboxes (the Grab phase, before detection): on a contact the
// grabber pulls (CatchPull) and the held fighter is pulled (CapturePulled) the same tick.
void sm4sh_grab_phase(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return;
    Sm4shExt *x = sm4sh_ext(e);
    // (a held fighter grabs nobody: a grab box left on by the status the capture cut, Mewtwo's Confusion caught by the other's in the same
    // tick, caught its holder and left both holding each other for good: fuzz, sm4sh frozen_air mewtwo)
    if (x->catch_target >= 0 || x->stopped || x->captured) return;
    // (a box with its own capture status connects whatever the special: Nosferatu's, and those a capture rule ports, sm4sh_inhale.c)
    bool special = false;
    for (u32 g = 0; g < S4_GRABBOXES; g++)
        special |= x->grab[g].active && (x->grab[g].action == S4ST_CATCHED_REFLET || sm4sh_special_capture_able(w, e, x->grab[g].action));
    if (sm4sh_msc_approx(w, e) && !special) return;   // an approximate special's other command grabs don't connect (sm4sh.grab.special-capture-rules)
    s8 me = (s8)entity_index(w, e);
    for (u32 g = 0; g < S4_GRABBOXES; g++) {
        const Sm4shGrabBox *b = &x->grab[g];
        if (!b->active) continue;
        for (s32 vi = 0; vi < w->nentities; vi++) {
            Entity *v = &w->entities[vi];
            // (one player's bodies never grab each other: Rosalina and her Luma; ARCHITECTURE §2.9)
            if (vi == me || v->kind != SM_KIND_FIGHTER || v->fighter.port == e->fighter.port) continue;
            if (!entity_peer(v, e)) {
                // another game's fighter, or this game's on the other side of a split (sm_xhit.h): its game answers for its body, the boundary holds it
                if (!xg_grab_crossing(w, e, v)) continue;
                bool gr = !b->situation || (b->situation & 1u), air = !b->situation || (b->situation & 2u);
                if (!xg_grab_reach(w, e, v, b->pos_prev, b->pos, b->size * fp(w, e, SM4SH_FP_SIZE), gr, air) || !xg_capture(w, e, v))
                    continue;
                x->catch_target = (s8)vi;
                // a special capture (Koopa Klaw, Flame Choke, Falcon Dive, Monkey Flip ..): the holder's own status as at home, the fighter held until its throw
                if (sm4sh_special_capture_able(w, e, b->action) && sm4sh_special_capture_foreign(w, e, v, b->action)) return;
                x->xg_special = 0;
                // (Yoshi's grab holds another game's fighter in his mouth, out of sight to the throw's release, from the catch: the other games' own victims
                // are (ssb64 ftCommonCaptureWaitSetStatus, Melee ftCo_CaptureWait, Ultimate's CAPTURE_*_YOSHI). The playtest 2026-12-30, yoshi-fox note 7)
                if (!strcmp(sm4sh_char(w, e)->base.name, "yoshi")) xg_hold_hide(w, v, true);
                sm4sh_hit_clear_grabs(e);
                sm4sh_change_status(w, e, S4ST_CATCH_PULL);
                x->motion_changed = 0;
                return;
            }
            Sm4shExt *xv = sm4sh_ext(v);
            if (xv->captured || xv->sit_none || sm4sh_body_status(v) >= 2) continue;
            if (w->xholds.n && xg_held_by(w, v) >= 0) continue;   // held by another game's fighter
            u32 mask = v->situation == SM_GROUND ? 1u : 2u;
            if (b->situation && !(b->situation & mask)) continue;
            f32 vs = fp(w, v, SM4SH_FP_SIZE), gs = fp(w, e, SM4SH_FP_SIZE);
            bool touch = false;
            if (w->rules.xg_loopback) {
                // the loopback rule (sm_xhit.h): the victim's geometry through the boundary (sm4sh_xg_test_grab)
                touch = xg_grab_touch_loopback(w, e, v, b->pos_prev, b->pos, b->size * gs);
            } else {
                // (the inhale's box takes no hurtbox of the row's zone 1, Fox's forearms and tail: claim sm4sh.inhale.zones)
                // (and an article tether's head, Zero Suit Samus's whip, Samus's beam, Lucas's snake, takes none either: claim sm4sh.tether.article-head)
                const bool zoned = sm4sh_special_capture_able(w, e, b->action) || sm4sh_tether_art_box(w, e, b->bone);
                const Sm4shChar *vc = sm4sh_char(w, v);
                for (u32 h = 0; h < v->hit.body.nhurt && !touch; h++) {
                    const Hurtbox *hu = &v->hit.hurt[h];
                    if (!(hu->flags & SM_HURTF_GRABBABLE)) continue;
                    if (zoned && h < vc->nhurt && vc->hurt[h].kind == 1) continue;
                    touch = hit_test_capsules(b->pos_prev, b->pos, b->size * gs, hu->wa, hu->wb, hu->radius * vs);
                }
            }
            // the Pikmin's box takes a fighter in front of it, not one it has flown past (claim sm4sh.pikmin.dash-path: the dash grabs
            // at 372 and 377 miss a Fox the Pikmin passed, the one at 366 catches a Fox it is still short of)
            if (touch && b->art && x->motion == S4M_CATCH + 1 && (v->posture.pos.x - b->pos.x) * (f32)e->posture.facing < 0.0F) continue;
            if (!touch) continue;
            // (a plain grab passes over a fighter lying on the floor; a special capture keeps its own rule: claim sm4sh.grab.down-immune)
            if (b->action != S4ST_CATCHED_REFLET && !sm4sh_special_capture_able(w, e, b->action) && sm4sh_lying_uncatchable(v)) continue;
            if (b->action == S4ST_CATCHED_REFLET) {   // (no grab event: sp_reflet_lw_hit 424)
                special_capture(w, e, v, b);
                return;
            }
            if (sm4sh_special_capture_able(w, e, b->action)) {   // (the probe logs no grab event for the inhale: kirby sp_n 414)
                sm4sh_special_capture(w, e, v, b->action);
                return;
            }
            x->catch_target = (s8)vi;
            xv->captured_by = me;
            xv->captured = 1;
            const bool by_article = b->art != 0;   // (the Pikmin's catch logs no grab event)
            // (the probe's grab event is its pair of CatchPull 0x36 and CapturePulled on one tick: a dash grab's CatchDashPull logs none, tether_link_dash 378)
            if (!by_article && x->status != S4ST_CATCH_DASH) hitlog_add(w, SM_HEV_GRAB, me, (s8)vi);   // (the clear below wipes the box)
            sm4sh_hit_clear_grabs(e);
            if (by_article) {
                // the article's grab (Olimar's Pikmin): the Catch status goes on while the Pikmin brings the fighter back
                // (claim sm4sh.pikmin.catch-timeline: motion CatchWait 2 ticks on, status CatchWait at 13)
                x->sf[0] = 0.0F;
                x->age_reset = 2;   // (the game's Catch counter restarts the tick after the catch)
                // (the standing grab's Catch motion plays its next frame at half speed already: 9 -> 9.5 the tick after the catch, then CatchWait;
                // pikmin_throw_b 400, throw_pikmin_b 414. The dash grab's goes on at 1: pikmin_dgrab_366 376)
                if (x->status == S4ST_CATCH) x->frame_speed = 0.5F;
            } else {
                // (the dash grab's pull is CatchDashPull, 0x38: tether_link_dash 378; a tether's reel starts at the head: sm4sh_tether.c)
                sm4sh_tether_catch(w, e, v);
                sm4sh_change_status(w, e, x->status == S4ST_CATCH_DASH ? S4ST_CATCH_DASH_PULL : S4ST_CATCH_PULL);
            }
            sm4sh_change_status(w, v, S4ST_CAPTURE_PULLED);
            x->motion_changed = xv->motion_changed = 0;
            return;
        }
    }
}

// Throw_Specifier(ID, Bone, Damage, Angle, KBG, WBKB, BKB, ...): the throw's hit (ID 0; 1 is a released
// grab's, not reached). Throw_Applier(ID, Bone, ...): the hit dealt to the held fighter, who is let go
// (claim sm4sh.hit.throw).
static u32 tw(const u32 *a, u32 n, u32 k) { return 2 + k < n ? a[2 + k] : 0; }
static f32 tf(const u32 *a, u32 n, u32 k)
{
    u32 v = tw(a, n, k);
    f32 f;
    memcpy(&f, &v, sizeof f);
    return f;
}

bool sm4sh_throw_script(World *w, Entity *e, u32 opcode, const u32 *a, u32 n)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (opcode == 0xDF057B20u || opcode == 0xFAA85333u) {   // Throw_Specifier, Throw_Specifier2 (the same words)
        if (tw(a, n, 0) == 1) {   // the released grab's (the one held getting away: Donkey Kong's cargo carry, sm4sh_release_damage)
            x->catch_damage = tf(a, n, 2);
            x->catch_damage_set = 1;
            return true;
        }
        if (tw(a, n, 0) == 2) {   // a second throw's, its own Throw_Applier 2 (Mewtwo's Confusion: seven 1.15 % hits on the fighter it holds, mewtwo sp_s 416 ..)
            x->throw2_damage = tf(a, n, 2);
            x->throw2_angle = (s32)tw(a, n, 3);
            x->throw2_kbg = (f32)(s32)tw(a, n, 4);
            x->throw2_wkb = (f32)(s32)tw(a, n, 5);
            x->throw2_bkb = (f32)(s32)tw(a, n, 6);
            x->throw2_set = 1;
            return true;
        }
        if (tw(a, n, 0) != 0) return true;
        // (the throw's numbers by lab mode's names, sm4sh_tune.c: the command's source position is its word a[1], as for a hitbox)
        const u32 mk = n > 1 ? a[1] : SM4SH_NO_TARGET;
        x->throw_damage = sm4sh_move_arg(w, e, mk, 0, tf(a, n, 2));
        x->throw_angle = (s32)sm4sh_move_arg(w, e, mk, 1, (f32)(s32)tw(a, n, 3));
        x->throw_kbg = (f32)(s32)sm4sh_move_arg(w, e, mk, 2, (f32)(s32)tw(a, n, 4));
        x->throw_wkb = (f32)(s32)sm4sh_move_arg(w, e, mk, 3, (f32)(s32)tw(a, n, 5));
        x->throw_bkb = (f32)(s32)sm4sh_move_arg(w, e, mk, 4, (f32)(s32)tw(a, n, 6));
        x->throw_lr = (u8)tw(a, n, 13);
        // (its Hitlag multiplier, word 9, and DisableHitlag, word 14: the launch stops the thrown fighter by the hit's hitlag x the multiplier unless
        // disabled; claim sm4sh.throw.hitlag)
        x->throw_hitlag = sm4sh_move_arg(w, e, mk, 10, tf(a, n, 9));
        x->throw_nolag = tw(a, n, 14) != 0;
        x->throw_set = 1;
        return true;
    }
    if (opcode == 0xD8DF1DCCu || opcode == 0xCDBE8A34u) {   // Throw_Applier, Special_Throw_Applier
        if (tw(a, n, 0) == 2) {
            if (x->throw2_set && x->catch_target >= 0) x->throw_pending = 2;
            return true;
        }
        if (x->throw_set && x->catch_target >= 0) x->throw_pending = 1;
        return true;
    }
    return false;
}

static void throw_hit(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const bool two = x->throw_pending == 2;
    x->throw_pending = 0;
    if (!(two ? x->throw2_set : x->throw_set) || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    Sm4shExt *xv = sm4sh_ext(v);
    if (v->game == SM_GAME_SM4SH && xv->status == S4ST_INHALED) return;   // (the swallowed fighter is let go as a star by the status's flag: sm4sh_inhale.c)
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    hb.damage = two ? x->throw2_damage : x->throw_damage;
    // (Dr. Mario's throws deal 1.12 times their Throw_Specifier's damage, as his Megavitamin does: throw_mariod_f 434, 9.41 = 8 x 1.12 x the
    // staling 1.05; throw_mariod_d 440, 5.88 = 5 x 1.12 x 1.05; his fighter hitboxes' scripts already list theirs; claim sm4sh.mariod.capsule-damage)
    if (!strcmp(sm4sh_char(w, e)->base.name, "mariod")) hb.damage *= 1.12F;
    hb.angle = (s16)(two ? x->throw2_angle : x->throw_angle);
    hb.kbg = two ? x->throw2_kbg : x->throw_kbg;
    hb.wkb = two ? x->throw2_wkb : x->throw_wkb;
    hb.bkb = two ? x->throw2_bkb : x->throw_bkb;
    // The launch's stop (claim sm4sh.throw.hitlag): Throw_Specifier 0's Hitlag multiplier (word 9) on the hit's hitlag, none with its DisableHitlag
    // (word 14) or a multiplier of 0. Most throws have DisableHitlag 1; the down throws of Luigi, Palutena, Lucas, Dedede, Ike, Kirby, Charizard
    // and the Mii Swordfighter have 0 and the multiplier 1: the thrown fighter stops 5 .. 7 ticks before it flies (throw_luigi_d 438: 6.3 %,
    // hitlag 7, the launch event at 445), the thrower does not (the event's hitlag_attacker 0). Diddy's, Lucario's, Pit's, R.O.B.'s, Wario's ..
    // down throws have DisableHitlag 0 and the multiplier 0: no stop. A second throw's (Confusion's) keeps none
    hb.hitlag_mul = two ? 0.0F : x->throw_hitlag;
    if (two || x->throw_nolag || hb.hitlag_mul <= 0.0F) hb.flags |= SM_HBF_NO_HITLAG;
    hb.sdi_mul = 1.0F;
    hb.move = x->motion;
    hb.instance = x->attack_instance;
    // (the throw's FacingRestrict as a box's: 4 launches against the facing. Mewtwo's back throw, angle 47 with no turn, sends Fox behind him:
    // launch x -1.88 with Mewtwo facing +1, throw_mewtwo_b 440; Rosalina's back throw, Corrin's, Bowser Jr.'s up throw and Wii Fit Trainer's
    // down throw are the others with a 4)
    if (!two && x->throw_lr == 4) hb.game |= (u32)(4 + 1) << S4_HB_LR_SHIFT;
    if (!entity_peer(v, e)) {
        // another game's fighter, or ours on a split's other side (sm_xhit.h): the throw's hit as an XHit at ThrowN, launched by its own game
        XHit h;
        sm4sh_xg_describe(w, e, &hb, &h);
        h.pos = h.pos_prev = x->throw_joint;
        x->catch_target = -1;
        xg_throw(w, e, v, &h);
        stale_push(e, hb.move, hb.instance);
        x->throw_set = 0;
        return;
    }
    if (sm4sh_capture_throw_keeps(w, v)) {
        // a special's capture whose throw deals its damage alone: the fighter stays held, its own status goes on (sm4sh_inhale.c)
        apply_damage(w, v, e, &hb, -1, -1, SM_HSRC_THROW, NULL);
        stale_push(e, hb.move, hb.instance);
        if (!two) x->throw_set = 0;
        return;
    }
    if (two) return;   // (a second throw's launch: none recorded)
    const bool capt = sm4sh_capture_throw_place(w, e, v);   // (another special's capture lets go where the fighter is: Dark Dive's)
    xv->captured = 0;
    xv->captured_by = -1;
    xv->linked = 0;
    x->catch_target = -1;
    v->posture.pos.z = 0.0F;   // back on the stage's plane (the probe: z 0 from the release on)
    const bool hip = strcmp(sm4sh_char(w, e)->base.name, "pikmin") && !(e->situation == SM_AIR && sm4sh_cargo_status(w, e, x->status));
    if (capt) goto launch;
    v->posture.pos.x = x->throw_joint.x;
    // Olimar's Pikmin holds the fighter on the side the throw began on (sm4sh_hit.c) and lets go in front of him as the throw
    // has turned him (pikmin_throw_b: held at +8 through frame 12, launched from the other side; claim sm4sh.pikmin.throw-lag)
    if (!strcmp(sm4sh_char(w, e)->base.name, "pikmin")) v->posture.pos.x = e->posture.pos.x + S4_PIKMIN_HOLD * (f32)e->posture.facing;
    v->posture.pos.y = e->posture.pos.y;
    // (Donkey Kong's cargo throw from the air lets go at ThrowN's height, not under him: sm4sh_cargo.c)
    if (e->situation == SM_AIR && sm4sh_cargo_status(w, e, x->status)) v->posture.pos.y = x->throw_joint.y;
launch:
    if (w->rules.xg_loopback) {
        // the loopback rule (sm_xhit.h): the throw's hit through the boundary, as another game's victim takes it
        XHit h;
        sm4sh_xg_describe(w, e, &hb, &h);
        h.pos = h.pos_prev = x->throw_joint;
        xg_throw_loopback(w, e, v, &h);
    } else {
        apply_damage(w, v, e, &hb, -1, -1, SM_HSRC_THROW, NULL);
    }
    if (capt) sm4sh_capture_hip_after(w, v);   // (out of an oriented capture link: its HipN on ThrowN, sm4sh_inhale.c)
    else if (hip && v->game == SM_GAME_SM4SH && v->kind == SM_KIND_FIGHTER) {
        // The release place (claim sm4sh.grab.throw-release-hip): the thrown fighter's HipN, in the launch's pose, on the thrower's ThrowN, as
        // out of the special captures' oriented links; not under the floor its thrower stands on. The up throws let go 17 to 30 over the floor
        // (Mewtwo's 23.7 over him, throw_mewtwo_u 453; Donkey Kong's 27.9), the forward and down throws mostly on it. Over the census's 231
        // launching throws (tools/sm4/smthrow, every fighter's four) the place's error is a mean of 2.4 (median 2.0, p90 4.1; the old rule's
        // 7.3, median 4.4, p90 18.0 over the first 112): divergence sm4sh.grab.throw-release-place
        xv->hip_place = (s8)(entity_index(w, e) + 1);
        xv->hip_tick = w->tick;
        sm4sh_capture_hip_place(w, v);
        if (e->situation == SM_GROUND && v->posture.pos.y < e->posture.pos.y) v->posture.pos.y = e->posture.pos.y;
    }
    stale_push(e, hb.move, hb.instance);
    x->throw_set = 0;
    x->catch_damage_set = 0;
}

// A throw's hit at once (the special captures' own throws by their MSC, sm4sh_inhale.c): Throw_Specifier `id`'s numbers.
// Egg Lay's lay of another game's fighter: Throw_Specifier 0's hit (its damage alone, as egg_start's sm4sh_throw_now keeps) at ThrowN, the
// fighter laid in its own game's egg (xg_egg)
void sm4sh_egg_lay_hit(World *w, Entity *e, Entity *v)
{
    Sm4shExt *x = sm4sh_ext(e);
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    hb.damage = x->throw_set ? x->throw_damage : 0.0F;
    hb.angle = (s16)x->throw_angle;
    hb.kbg = x->throw_kbg;
    hb.wkb = x->throw_wkb;
    hb.bkb = x->throw_bkb;
    hb.hitlag_mul = 1.0F;
    hb.sdi_mul = 1.0F;
    hb.move = x->motion;
    hb.instance = x->attack_instance;
    XHit h;
    sm4sh_xg_describe(w, e, &hb, &h);
    h.pos = h.pos_prev = x->throw_joint;
    xg_egg(w, e, v, &h);
    if (x->throw_set) stale_push(e, hb.move, hb.instance);
    x->throw_set = 0;
}

void sm4sh_throw_now(World *w, Entity *e, u32 id)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->throw_pending = (u8)(id == 2 ? 2 : 1);
    throw_hit(w, e);
}

// The released grab's hit: the grabber's Throw_Specifier 1 (Donkey Kong's ThrowF: 6) on the fighter it let go of, its damage alone (no
// knockback, no stop, no reaction: the release's own status follows); the probe logs it as a hit with no attacker, damage 0, the percent
// shows it (sp_donkey_cargo_mash 470, _wait 545: 6.0 exactly, no freshness bonus; claim sm4sh.donkey.cargo-release)
void sm4sh_release_damage(World *w, Entity *g, Entity *v)
{
    Sm4shExt *xg = sm4sh_ext(g);
    if (!xg->catch_damage_set) return;
    xg->catch_damage_set = 0;
    v->fighter.percent += xg->catch_damage;
    if (v->fighter.percent > 999.0F) v->fighter.percent = 999.0F;
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, -1, (s8)entity_index(w, v));
    if (ev) {
        ev->hitbox = -1;
        ev->damage = 0.0F;
        ev->hitlag = 0;
        ev->hitstun = 0;
        ev->hitlag_attacker = -1;
        ev->source = SM_HSRC_HIT;   // (the probe names no source)
    }
}

// --- grabs across games (sm_xhit.h; crossgame.md §2.10, §12) ------------------------------------------------
// Smash 4's grabber: catch_target names another game's fighter too, ThrowN is the hold point, no grab timer
// is simulated (the boundary's generic one stands in). Its victim: CapturePulled's pose (CaptureWait isn't
// built), idle while held, released into a throw's launch (apply_damage on the XHit, as a throw) or a fall.

static bool holding_status(s32 s) { return s == S4ST_CATCH_ATTACK || s == S4ST_CATCH || s == S4ST_CATCH_DASH || s == S4ST_CATCH_TURN || s == S4ST_CATCH_PULL || s == S4ST_CATCH_DASH_PULL || s == S4ST_CATCH_WAIT || sm4sh_throwing(s); }

const Entity *sm4sh_stale_owner(const World *w, const Entity *atk) { return stale_owner(w, atk); }

bool sm4sh_xg_hold_point(const World *w, const Entity *g, Vec3 *out)
{
    (void)w;
    *out = sm4sh_cext(g)->throw_joint;
    return true;
}

s32 sm4sh_xg_holding(const World *w, const Entity *g)
{
    const Sm4shExt *x = sm4sh_cext(g);
    if (x->xg_special && x->status >= sm4sh_char(w, g)->msc_first) return x->catch_target;   // (a special capture: its own statuses hold it)
    return holding_status(x->status) || sm4sh_cargo_status(w, g, x->status) ? x->catch_target : -1;
}

void sm4sh_xg_let_go(World *w, Entity *g, u8 how)
{
    (void)how;
    Sm4shExt *x = sm4sh_ext(g);
    x->catch_target = -1;
    x->throw_pending = 0;
    x->xg_special = 0;
    if (x->status == S4ST_CATCH_PULL || x->status == S4ST_CATCH_DASH_PULL || x->status == S4ST_CATCH_WAIT || ((x->status == S4ST_CATCH || x->status == S4ST_CATCH_DASH || x->status == S4ST_CATCH_TURN) && x->sf[0] >= 0.0F)) sm4sh_change_status(w, g, g->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL);
}

// ref: the game's catch test (not read): Mario's grab at 580 whiffs on a Fox lying in DownWait 15.5 away, the distance our grab caught him from
// (mech_grab_down_mario); the bound and the down damage follow by analogy (claim sm4sh.grab.down-immune)
bool sm4sh_lying_uncatchable(const Entity *e)
{
    const s32 st = sm4sh_cext(e)->status;
    return st == S4ST_DOWN_BOUND || lying(st);
}

bool sm4sh_xg_capturable(const World *w, const Entity *v, const Entity *g)
{
    (void)w, (void)g;
    const Sm4shExt *x = sm4sh_cext(v);
    return !x->captured && !x->sit_none && sm4sh_body_status(v) < 2 && x->catch_target < 0 && x->status != S4ST_DEAD &&
           x->status != S4ST_STANDBY && x->status != S4ST_REBIRTH && !sm4sh_lying_uncatchable(v);
}

bool sm4sh_xg_test_grab(World *w, Entity *v, const XHit *box, u32 hurt)
{
    const Hurtbox *hu = &v->hit.hurt[hurt];
    if (!(hu->flags & SM_HURTF_GRABBABLE)) return false;
    return hit_test_capsules(box->pos_prev, box->pos, box->radius, hu->wa, hu->wb, hu->radius * fp(w, v, SM4SH_FP_SIZE));
}

void sm4sh_xg_capture(World *w, Entity *v, const Entity *g)
{
    (void)g;
    sm4sh_change_status(w, v, S4ST_CAPTURE_PULLED);
    v->hit.reflect.mode = 0;
}

// Another game's throw has begun (sm_xhit.h XgRules.thrown): Thrown (its init: the air, the kinetic reset) on the Thrown motion of
// that direction as its own kind's throw would pose it (the thrower's animation: there is no Smash 4 thrower, so its own fighter's,
// claim sm4sh.hit.thrown-anim), at rate 1 (the throw rate's weight is Smash 4's rule, which stops at the boundary)
void sm4sh_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir)
{
    (void)g;
    static const s32 kMotion[4] = { S4M_THROWN_F, S4M_THROWN_B, S4M_THROWN_HI, S4M_THROWN_LW };
    sm4sh_ext(v)->thrown_chr = (s8)v->fighter.chr;
    sm4sh_change_status(w, v, S4ST_THROWN);
    if (sm4sh_cext(v)->status == S4ST_THROWN) sm4sh_change_motion(w, v, kMotion[dir <= XTHROW_LW ? dir : XTHROW_F], 0.0F, 1.0F);
}

Vec3 sm4sh_xg_hold_anchor(const World *w, const Entity *v)
{
    const Sm4shChar *c = sm4sh_char(w, v);
    s16 rot = c->joint_std[2];   // RotN
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world((World *)w, (Entity *)v, m);
    if (rot < 0 || (u32)rot >= nb) return v3(0.0F, 8.0F, 0.0F);
    return v3(m[rot].m[3][0] - v->posture.pos.x, m[rot].m[3][1] - v->posture.pos.y, 0.0F);
}

void sm4sh_xg_held_hit(World *w, Entity *v, const XHit *h)
{
    (void)w;
    v->fighter.percent += h->damage;
}

void sm4sh_xg_release(World *w, Entity *v, u8 how, const XHit *h)
{
    if (how == XREL_THROW && h) {
        Hitbox hb;
        sm4sh_xg_decode(h, &hb);
        v->posture.pos.z = 0.0F;
        apply_damage(w, v, &w->entities[h->attacker], &hb, -1, -1, SM_HSRC_THROW, h);
        return;
    }
    sm4sh_change_status(w, v, v->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL);
}

// --- the held fighter -----------------------------------------------------------------------------------
// A held fighter follows its grabber's ThrowN joint (as the grabber placed it last): its RotN joint is
// put there each tick, sideways only while it stands (CapturePulled, the stop energy showing the step),
// fully when thrown (claim sm4sh.hit.capture-link). Approximate: the game glides the pulled fighter in
// over a few ticks and links the thrown one with its orientation (divergence sm4sh.hit.thrown-constraint).
#define CUT_SLIDE_SPEED 1.9F   // the slide of a hold's time-out: 1.9 away from the grabber, braked by twice the victim's ground friction (Fox 0.12: 14.1 units; Jigglypuff 0.1436, Bowser 0.1154: recordings nrm_hold_*)

void sm4sh_capture_cut(World *w, Entity *g, Entity *v)
{
    Sm4shExt *xv = sm4sh_ext(v);
    xv->captured = 0;
    xv->captured_by = -1;
    sm4sh_change_status(w, v, S4ST_CAPTURE_CUT);
    if (v->situation == SM_AIR) {   // let go in the air (the cargo carry's release): the air drift away from the grabber at common 241's 1.2 within
        // the fighter's air speed (Fox's 0.96), braked by its air friction, and its gravity (sp_donkey_cargo_mash 470 .. 498; claim sm4sh.donkey.cargo-release)
        f32 sp = cp(w, v, CP_GRAB_BREAK_AIR_SPEED), mx = fp(w, v, SM4SH_FP_AIR_SPEED);
        xv->en[S4_KE_CONTROL].speed[0] = (sp < mx ? sp : mx) * (f32)g->posture.facing;
        return;
    }
    xv->en[S4_KE_STOP].speed[0] = CUT_SLIDE_SPEED * (f32)g->posture.facing;
}

void sm4sh_capture_follow(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->captured_by < 0 || x->captured_by >= w->nentities) return;
    if (x->status != S4ST_CAPTURE_PULLED && x->status != S4ST_THROWN && x->status != S4ST_CAPTURE_WAIT && x->status != S4ST_CAPTURE_DAMAGE &&
        !sm4sh_cargo_held_status(x->status))
        return;
    // a Smash 4 grabber that no longer holds it (hit out of its throw, or a throw that didn't let go): it slides off as at the
    // hold's time-out, rather than staying held by nobody (the fuzzer's held_orphan; divergence sm4sh.donkey.cargo)
    Entity *g = &w->entities[x->captured_by];
    const Sm4shExt *xg = g->game == SM_GAME_SM4SH && g->kind == SM_KIND_FIGHTER ? sm4sh_cext(g) : NULL;
    if (xg && ((!holding_status(xg->status) && !sm4sh_cargo_status(w, g, xg->status)) || xg->catch_target != entity_index(w, e))) {
        if (sm4sh_cargo_held_status(x->status)) sm4sh_cargo_let_go(w, g, e);
        else sm4sh_capture_cut(w, g, e);
        return;
    }
    const Sm4shChar *c = sm4sh_char(w, e);
    s16 rot = c->joint_std[2];   // RotN (joint 2)
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world(w, e, m);
    Sm4shEnergy *en = &x->en[S4_KE_STOP];
    en->speed[0] = en->speed[1] = 0.0F;
    if (rot < 0 || (u32)rot >= nb) return;
    Vec3 t = sm4sh_ext(&w->entities[x->captured_by])->throw_joint;
    // (ThrowN was placed at the end of the last tick, where the thrower stood then (its pos_prev); a thrower that has moved this tick before the
    // held fighter carries ThrowN by its own step: Kirby's up throw rises 26.6 a tick and the thrown Fox stays 3.7 under him, not a tick's rise behind,
    // throw_kirby_u 422 .. 423; claim sm4sh.throw.kirby-status)
    if (x->status == S4ST_THROWN && xg && xg->status == S4ST_THROW_KIRBY && entity_index(w, g) < entity_index(w, e)) {
        t.x += g->posture.pos.x - g->posture.pos_prev.x;
        t.y += g->posture.pos.y - g->posture.pos_prev.y;
    }
    // The thrown fighter is held in ThrowN's orientation (claim sm4sh.grab.thrown-link): its model takes ThrowN's unit axes and its RotN stands on
    // ThrowN as the thrower stands this tick, as a special capture's oriented link (sm4sh_inhale.c victim_follow). Over the census's 231 held
    // throws the held hurtboxes are a mean of 2.3 from the game's (median 1.4), against 4.5 (4.4) by translation alone: Mario's back throw
    // swings Fox round behind him at the game's height (throw_mario_b 441 .. 451: 1.8 off, 11.2 before). Not Olimar's: his Pikmin hold it upright (claim sm4sh.pikmin.throw-lag)
    if (x->status == S4ST_THROWN && xg && strcmp(sm4sh_char(w, g)->base.name, "pikmin")) {
        const s16 tn = sm4sh_char(w, g)->throw_node;
        Mat43 gm[SM_MAX_BONES];
        u32 gn = sm4sh_pose_world(w, g, gm);
        if (tn >= 0 && (u32)tn < gn) {
            Mat43 root;
            sm4sh_pose_root(w, e, x->model_lr, &root);
            const f32 o[3] = { m[rot].m[3][0] - root.m[3][0], m[rot].m[3][1] - root.m[3][1], m[rot].m[3][2] - root.m[3][2] };
            f32 lo[3];
            for (int i = 0; i < 3; i++) {
                const f32 *ri = root.m[i];
                f32 n2 = ri[0] * ri[0] + ri[1] * ri[1] + ri[2] * ri[2];
                lo[i] = n2 > 0.0F ? (o[0] * ri[0] + o[1] * ri[1] + o[2] * ri[2]) / sm_sqrtf(n2) : 0.0F;
            }
            f32 p[3] = { gm[tn].m[3][0], gm[tn].m[3][1], gm[tn].m[3][2] };
            for (int i = 0; i < 3; i++) {
                const f32 *ui = gm[tn].m[i];
                f32 n = sm_sqrtf(ui[0] * ui[0] + ui[1] * ui[1] + ui[2] * ui[2]);
                for (int k = 0; k < 3; k++) x->link_rot[i][k] = n > 0.0F ? ui[k] / n : (i == k ? 1.0F : 0.0F);
                for (int k = 0; k < 3; k++) p[k] -= lo[i] * x->link_rot[i][k];
            }
            x->link_off = v3(0.0F, 0.0F, 0.0F);
            x->linked = 1;
            e->posture.pos = v3(p[0], p[1], p[2]);
            return;
        }
    }
    f32 dx = t.x - m[rot].m[3][0], dy = t.y - m[rot].m[3][1], dz = t.z - m[rot].m[3][2];
    e->posture.pos.x += dx;
    if (x->status == S4ST_THROWN || sm4sh_cargo_held_status(x->status)) {   // (the probe: the stop energy stays 0 while thrown; the carried fighter rides ThrowN the same way)
        e->posture.pos.y += dy;
        e->posture.pos.z += dz;
    } else {
        en->speed[0] = dx;
        en->speed[1] = dy;
    }
}

// --- the KO ---------------------------------------------------------------------------------------------------
// The hip (joint 3, HipN) out of the stage's blast zone -> Dead (the probe: seven KOs, each on the first tick
// Fox's hip, his hurtbox 0's centre, passes x 240 (di_out: 240.06, the tick before 236.96); Mario's fall
// through the bottom (rebirth: Dead with his hip at -115.9 and his hurtbox 0, joint 12, still at -114.6);
// claim sm4sh.dead.check, Ultimate's ult.dead.check-point). Posed only near the blast zone.
#define KO_POSE_MARGIN 40.0F

// --- the top KOs: the blast, the star KO, the screen KO (claim sm4sh.dead.up-modes) ---
// ref: msc script_220 (Dead's init), script_223 (its exec), script_226 (its exit), the common library of every fighter's .mscsb.
// The mode is instance int 0x1000002E; the steps are status int 2, the count status int 3; the screen KO's place in the camera's
// space is status floats 0xA .. 0xC and its step 6 .. 8 (the MSC's own ids).
enum {
    S4_IINT_DEAD_MODE = 0x1000002E,
    CP_DEAD_REBIRTH_WAIT = 0x12B,        // 60: Standby's wait after the blast and the star
    CP_DEAD_STAR_START = 0x130,          // 1: the star's count starts here
    CP_DEAD_STAR_FRAMES = 0x131,         // 130: the flight's frames
    CP_DEAD_STAR_Z = 0x133,              // -350: the flight's depth
    CP_DEAD_STAR_TOP = 0x134,            // 0.6: the share of the camera range's top it flies to
    CP_DEAD_FALL_START = 0x137,          // 1: the screen KO's count starts here
    CP_DEAD_FALL_FRAMES = 0x138,         // 40: the flight at the camera
    CP_DEAD_FALL_WAIT = 0x13B,           // 40: Standby's wait after the screen KO
    CP_DEAD_FALL_FROM = 0x13C,           // (0, 120, -230): the flight's start in the camera's space, from the slot
    CP_DEAD_FALL_TO = 0x13F,             // (0, -15, -50): its end
    CP_DEAD_FALL_JUMP = 0x142,           // 1: the slide's first speed y (up the screen)
    CP_DEAD_FALL_MAX = 0x144,            // 1.7: the slide's speed limit
    CP_DEAD_FALL_Z = 0x145,              // -1: the slide's speed z
    S4_DEAD_CAMERA_PROB = 16, S4_DEAD_STAR_PROB = 40,   // sysc 0x16 / 0x15: the entry's chances (the probe's VS match)
    S4_MOTION_DEAD_STAR = 0x2E, S4_MOTION_DEAD_FALL = 0xFA,   // DamageFall (the star), the screen KO's slam
    S4_SND_KO = 0x47, S4_SND_STAR = 0x58, S4_SND_CAMERA_HIT = 0x143,
    S4_SND_FLY = 0x44,               // snd_se_common_futtobi_s (m 0x45, l 0x46): the tumble's launch
    S4_SND_KO_ROCKMAN = 0x23D00A0,   // snd_se_Rockman_Dead: script_220's sound for kind 0x32 (Mega Man)
    S4_KIND_ROCKMAN = 0x32,
    S4_FP_KO_VOICE_ODDS = 0x4C,      // fighter_param int 0x4C (instance int 0x1300004C): the second scream's odds
    S4_KO_VOICE_STAR = 2,            // the KO voice list's star entry (_Damage_hoshikie)
};
#define SM4SH_DEAD_UP_FAST 8.1F   // the launch speed y from which the flag above is on (between the probe's 7.83 and 8.36)

static void play_msc_se(World *w, Entity *e, u32 id)
{
    u32 a[5] = { 0x2710u, id, 1, 1, 1 }, ret = 0;
    (void)sm4sh_sound_msc(w, e, (u32)sm4sh_char(w, e)->base.kind, 0x2710u, a, 5, &ret);
}

// ref: msc script_220, the blast (mode 0): the KO's sound (SoundModule 0x2718 then 0x2710 of 0x47, snd_se_common_stage_fall; Mega Man his own
// 0x23D00A0, snd_se_Rockman_Dead) and its voice: entry 0 of the KO voice list (0x2727), entry 1 instead when fighter_param 0x4C ("the odds of
// the second scream", 6 for Fox) isn't 0 and rand(it) draws 0. The game's draw is its gameplay RNG (sys 9, as every MSC rand); a sound's
// pick draws the cosmetic stream here, as Melee's and SSB64's do (melee_sound.h), so the scream doesn't move the match's draws
// (divergence sm4sh.dead.ko-voice-rng). The stored KO recordings: ko_up_blast 447 (sys 9 (0, 6) -> 0, Fox's MissFoot02), ko_up_fast 440
// (entry 0, MissFoot01). Claim sm4sh.dead.ko-voice.
static void dead_blast_sound(World *w, Entity *e)
{
    u32 ret = 0, stop[2] = { 0x2718u, S4_SND_KO };
    const u32 kind = (u32)sm4sh_char(w, e)->base.kind;
    (void)sm4sh_sound_msc(w, e, kind, 0x2718u, stop, 2, &ret);
    play_msc_se(w, e, kind == S4_KIND_ROCKMAN ? S4_SND_KO_ROCKMAN : S4_SND_KO);
    const s32 odds = (s32)fp(w, e, S4_FP_KO_VOICE_ODDS);
    u32 n = 0;
    if (odds > 0 && rng_cosmetic(w, (u32)odds) == 0) n = 1;
    sm4sh_sound_ko_voice(w, e, n);
}

// ref: msc script_220's lottery for a KO off the top: rand(100) + 1 at most the entry's camera-hit chance (16) takes the screen KO (2),
// else rand(100) + 1 at most its star chance (40) the star (1); both draws are always made. Instance flag 0x20000061 (a fast launch,
// above) makes it the blast (0) and is cleared. The match's dead-up rule (sys 7 selector 8) is 0 (random) in a VS match, and the stage
// allows both (sys 7 selectors 9 and 0xA answer 1 on Final Destination).
static s32 dead_up_mode(World *w, Entity *e)
{
    s32 me = entity_index(w, e);
    bool camera = (s32)rng_gameplay(w, me, "dead_up", 100) + 1 <= S4_DEAD_CAMERA_PROB;
    bool star = (s32)rng_gameplay(w, me, "dead_up", 100) + 1 <= S4_DEAD_STAR_PROB;
    s32 mode = camera ? 2 : star ? 1 : 0;
    if (sm4sh_work_flag(w, e, 0x20000061u)) {
        mode = 0;
        sm4sh_work_flag_set(w, e, 0x20000061u, false);
    }
    return mode;
}

// The tumble's launch sound. The game's own code (not the MSC, not read): modelled on Ultimate's frame code (ult_sound.c ult_sound_blowaway,
// claim ult.audio.blowaway-dist), whose parameters Smash 4's common params have by the same names: in DamageFly and DamageFlyRoll the frame's move
// adds up from the status's start, and once it reaches common 0x14D / 0x14E / 0x14F (15 each) for the size the status set, the common bank's
// snd_se_common_futtobi_s / m / l (0x44 .. 0x46) plays, once until the fighter leaves the damage statuses. Claim sm4sh.audio.fly-se.
void sm4sh_damage_fly_se(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->kind != SM_KIND_FIGHTER || !x->fly_se_kind || x->fly_se_played) return;
    if (x->status != S4ST_DAMAGE_FLY && x->status != S4ST_DAMAGE_FLY_ROLL) return;
    const f32 dx = e->posture.pos.x - e->posture.pos_prev.x, dy = e->posture.pos.y - e->posture.pos_prev.y;
    x->fly_se_dist += sm_sqrtf(dx * dx + dy * dy);
    const u32 k = x->fly_se_kind - 1u;
    if (x->fly_se_dist < cp(w, e, CP_FLY_SE_DIST + k)) return;
    play_msc_se(w, e, S4_SND_FLY + k);
    x->fly_se_kind = 0;
    x->fly_se_played = 1;
}

void sm4sh_dead_by_rules(World *w, Entity *e)
{
    // (the mode a KO off the top left would otherwise stay: script_220 sets 0 first, then the lottery the game's own check makes)
    sm4sh_work_int_set(w, e, S4_IINT_DEAD_MODE, S4_DEAD_NORMAL);
    sm4sh_change_status(w, e, S4ST_DEAD);
}

s32 sm4sh_dead_mode(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return S4_DEAD_NORMAL;
    return sm4sh_work_int((World *)w, (Entity *)e, S4_IINT_DEAD_MODE);
}

bool sm4sh_dead_fall_view(const World *w, const Entity *e, Vec3 *cam_pos)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH || sm4sh_cext(e)->status != S4ST_DEAD || sm4sh_dead_mode(w, e) != S4_DEAD_FALL) return false;
    const Sm4shExt *x = sm4sh_cext(e);
    if (cam_pos) *cam_pos = v3(x->mw.sf_hi[0xA - 8], x->mw.sf_hi[0xB - 8], x->mw.sf_hi[0xC - 8]);
    return true;
}

// Standby's wait after this KO (msc script_226: common 0x13B after the screen KO, else 0x12B), in Standby's frames
s32 sm4sh_dead_rebirth_wait(World *w, Entity *e)
{
    return (s32)cp(w, e, sm4sh_dead_mode(w, e) == S4_DEAD_FALL ? CP_DEAD_FALL_WAIT : CP_DEAD_REBIRTH_WAIT);
}

static f32 sf_get(Sm4shExt *x, u32 k) { return k < 8 ? x->sf[k] : x->mw.sf_hi[k - 8]; }
static void sf_put(Sm4shExt *x, u32 k, f32 v) { if (k < 8) x->sf[k] = v; else x->mw.sf_hi[k - 8] = v; }

// ref: msc script_220, modes 1 and 2
static void dead_up_init(World *w, Entity *e, s32 mode)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Stage *st = world_stage(w);
    x->mw.sint[2] = 0;
    if (mode == S4_DEAD_STAR) {
        // the voice (the KO voice list's entry 2, 0x2727 (2): ko_up_star 459, Fox's Damage_hoshikie), DamageFall at rate 1, the steps to the
        // camera range's top times 0.6 and the depth -350 over 130 frames
        sm4sh_sound_ko_voice(w, e, S4_KO_VOICE_STAR);
        x->mw.sint[3] = (s32)cp(w, e, CP_DEAD_STAR_START);
        sm4sh_change_motion_ex(w, e, S4_MOTION_DEAD_STAR, 0.0F, 1.0F, false);
        f32 frames = cp(w, e, CP_DEAD_STAR_FRAMES);
        sf_put(x, 7, ((st ? st->camera.top : 0.0F) * cp(w, e, CP_DEAD_STAR_TOP) - e->posture.pos.y) / frames);
        sf_put(x, 8, cp(w, e, CP_DEAD_STAR_Z) / frames);
        return;
    }
    // the screen KO: the slam's motion held at frame 0, the flight from the slot's start to its end in the camera's space (the slot's x
    // is 0 here: the first screen KO of a match, FIGHTER_DEADUP_FALL_POS_CENTER), the place drawn in front of the camera (the renderer's)
    x->mw.sint[3] = (s32)cp(w, e, CP_DEAD_FALL_START);
    sm4sh_change_motion_ex(w, e, S4_MOTION_DEAD_FALL, 0.0F, 0.0F, false);
    f32 frames = cp(w, e, CP_DEAD_FALL_FRAMES);
    for (u32 i = 0; i < 3; i++) {
        f32 from = cp(w, e, CP_DEAD_FALL_FROM + i), to = cp(w, e, CP_DEAD_FALL_TO + i);
        sf_put(x, 0xA + i, from);
        sf_put(x, 6 + i, (to - from) / frames);
    }
}

// ref: msc script_223, modes 1 and 2: true when Dead is over (its main changes to Standby, flag 0x2100000D)
static bool dead_up_exec(World *w, Entity *e, s32 mode)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 c = ++x->mw.sint[3];
    x->air_frames = 0;   // (the probe: instance int 0x55 reads 0 from Dead's second frame on, as Standby's after the blast)
    if (mode == S4_DEAD_STAR) {
        if (c > (s32)cp(w, e, CP_DEAD_STAR_FRAMES)) {
            // the twinkle: common effect 0x69 (DeadFlash) at the fighter, its effect size (fighter param 0x31), and sound 0x58
            x->mw.sint[2] = 1;
            u32 a[5] = { 0x69u, 0, 0, 0, 0 };
            Vec3 p = e->posture.pos;
            memcpy(&a[1], &p.x, 4), memcpy(&a[2], &p.y, 4), memcpy(&a[3], &p.z, 4);
            f32 size = fp(w, e, 0x31);
            memcpy(&a[4], &size, 4);
            sim_emit(w, e, S4_EV_COMMON_FX, a, 5);
            play_msc_se(w, e, S4_SND_STAR);
            return true;
        }
        e->posture.pos.y += sf_get(x, 7);
        e->posture.pos.z += sf_get(x, 8);
        return false;
    }
    switch (x->mw.sint[2]) {
    case 0:   // the flight at the camera
        if (c > (s32)cp(w, e, CP_DEAD_FALL_FRAMES)) {
            x->mw.sint[3] = 0;
            x->mw.sint[2] = 1;
            // (the slam plays from here at rate 1; the probe's first record of it shows frame 1: the game's motion steps after this exec)
            sm4sh_change_motion_ex(w, e, S4_MOTION_DEAD_FALL, 1.0F, 1.0F, false);
            play_msc_se(w, e, S4_SND_CAMERA_HIT);
        } else {
            for (u32 i = 0; i < 3; i++) sf_put(x, 0xA + i, sf_get(x, 0xA + i) + sf_get(x, 6 + i));
        }
        return false;
    case 1:   // on the camera (20 frames)
        if (c > 20) {
            x->mw.sint[2] = 2;
            x->mw.sint[3] = 0;
            sf_put(x, 6, 0.0F);
            sf_put(x, 7, cp(w, e, CP_DEAD_FALL_JUMP));
            sf_put(x, 8, cp(w, e, CP_DEAD_FALL_Z));
            sf_put(x, 7, 0.0F);   // (script_223 sets the jump speed, then 0: the slide starts from rest)
        }
        return false;
    case 2: {   // the slide down the screen (80 frames): the speed grows by 0.04 a frame to 1.7
        if (c > 80) {
            x->mw.sint[2] = 3;
            x->mw.sint[3] = 0;
            play_msc_se(w, e, S4_SND_KO);
            return true;
        }
        f32 v = sf_get(x, 7), lim = cp(w, e, CP_DEAD_FALL_MAX);
        v = v + 0.04F > lim ? lim : v + 0.04F;
        sf_put(x, 6, v);
        sf_put(x, 0xB, sf_get(x, 0xB) - v);
        sf_put(x, 7, v);
        return false;
    }
    default:
        return false;
    }
}

static void ko_check(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Stage *st = world_stage(w);
    if (!st || x->sit_none || x->status == S4ST_CREATED || x->status == S4ST_ENTRY || w->rules.lap) return;   // (the victory lap: MatchRules.lap)
    // The top of the blast zone kills only a fighter flung up by a hit (the damage energy rising) or a shield break's flight, as Ultimate's
    // (claim ult.dead.up-damage-speed): Kirby's up throw carries him and the held Fox to y 253 / 266 over Final Destination and both live
    // (throw_kirby_u 440, Meta Knight's 271, throw_metaknight_u 423). The game's own threshold is not read; claim sm4sh.dead.up-damage
    const bool up_safe = !((x->en_on & 1u << S4_KE_DAMAGE) && x->en[S4_KE_DAMAGE].speed[1] > 0.0F) && x->status != S4ST_SHIELD_BREAK_FLY;
    Vec3 p = e->posture.pos;
    if (p.x > st->blast.left + KO_POSE_MARGIN && p.x < st->blast.right - KO_POSE_MARGIN &&
        p.y > st->blast.bottom + KO_POSE_MARGIN && p.y < st->blast.top - KO_POSE_MARGIN)
        return;
    const Sm4shChar *c = sm4sh_char(w, e);
    s16 hip = sm4sh_joint_bone(c, 3);
    Mat43 m[SM_MAX_BONES];
    u32 n = hip >= 0 ? sm4sh_pose_world(w, e, m) : 0;
    if (hip >= 0 && (u32)hip < n) p = v3(m[hip].m[3][0], m[hip].m[3][1], m[hip].m[3][2]);
    if (p.y > st->blast.top && p.x >= st->blast.left && p.x <= st->blast.right && up_safe) return;
    if (p.x < st->blast.left || p.x > st->blast.right || p.y < st->blast.bottom || p.y > st->blast.top) {
        sm4sh_work_int_set(w, e, S4_IINT_DEAD_MODE, p.y > st->blast.top && p.x >= st->blast.left && p.x <= st->blast.right ? dead_up_mode(w, e) : S4_DEAD_NORMAL);
        sm4sh_change_status(w, e, S4ST_DEAD);
        sm4sh_pikmin_victim_ko(w, e);
    }
}

// GameModule.ko_predict (claim sm4sh.end.ko-zoom): the KO check of the game's zoom on a hit that KOs, on the hit's state. The game's own test
// is not read (no decompilation; the zoom is in its native camera code, not the MSC); modelled as Ultimate's (ult_damage.c ult_ko_predict): the
// damage energy braking by its brake along its direction (damage_update), the gravity energy falling by its accel to its stable speed, for
// the hitstun's frames, the hip at its offset at the hit against the blast zone (ko_check). No stick, no stage collision. Read-only.
s32 sm4sh_ko_predict(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return -1;
    const Sm4shExt *x = sm4sh_cext(e);
    const Stage *st = world_stage((World *)w);
    if (!st || x->hitstun <= 0 || (x->status != S4ST_DAMAGE_FLY && x->status != S4ST_DAMAGE_FLY_ROLL && x->status != S4ST_DAMAGE_AIR)) return -1;
    Vec3 hip = e->posture.pos;
    const s16 bone = sm4sh_joint_bone(sm4sh_char(w, e), 3);
    Mat43 m[SM_MAX_BONES];
    const u32 n = bone >= 0 ? sm4sh_pose_world(w, e, m) : 0;
    if (bone >= 0 && (u32)bone < n) hip = v3(m[bone].m[3][0], m[bone].m[3][1], m[bone].m[3][2]);
    const Sm4shEnergy *g = &x->en[S4_KE_GRAVITY], *d = &x->en[S4_KE_DAMAGE];
    const f32 acc = g->accel[1] > 0.0F ? -g->accel[1] : g->accel[1], stable = g->stable[1] > 0.0F ? g->stable[1] : -g->stable[1], brake = d->brake[1];
    f32 px = hip.x, py = hip.y, vx = d->speed[0], vy = d->speed[1], gy = g->speed[1];
    for (s32 f = 1; f <= 299 && f <= x->hitstun; f++) {
        gy += acc;
        if (stable > 0.0F && gy < -stable) gy = -stable;
        const f32 len = sm_sqrtf(vx * vx + vy * vy);
        if (len <= brake || !(len > 0.0F)) vx = vy = 0.0F;
        else vx *= (len - brake) / len, vy *= (len - brake) / len;
        px += vx, py += vy + gy;
        if (px < st->blast.left || px > st->blast.right || py < st->blast.bottom || py > st->blast.top) return f;
    }
    return -1;
}

// Late: the attackers' side after every victim resolved, the throw's hit, the KO.
// A weapon's hits go into its owner's staleness queue (its first hitbox's move and use, once a tick), but a reflected one's do not go into
// the reflector's: the Mii Gunner's held Reflector turns two of Fox's lasers back into him, both fresh (2.058 = 1.4 x 1.4 x 1.05 at 419 and
// at 458, mii_g_lw_hold; the queue's push gave the second 0.92); claim sm4sh.stale.reflected. It goes into its spawner's queue instead, as a
// use of its own: Fox's lasers of one blaster use are one use (each fresh), but after one of them, turned by Ness's bat, hit him, his next
// lasers of that use are staled 0.92 (nrm_ness_fsmash_lasers 614 fresh, 627 the reflected hit, 633 / 643 0.92; Lucas's alike; claim
// sm4sh.stale.reflected-spawner). Then the weapon's own end of tick (sm4sh_weapon.c: its removal).
#define S4_STALE_REFLECTED_USE 0x80000000u
static void weapon_late(World *w, Entity *e)
{
    s8 me = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->attacker != me || ev->hitbox < 0 || ev->kind != SM_HEV_HIT) continue;
        const Entity *o = stale_owner(w, e);
        const Hitbox *hb = &e->hit.hb[ev->hitbox];
        // (one entry per weapon: Mega Man's thrown Leaf Shield hits Fox with two leaves, 526 and 537, and his next shield's hit is staled by one
        // use, 0.92: sp_rockman_lw_attack 716; each of Fox's lasers, a weapon each, adds its own: proj_laser_hit 374; claim sm4sh.stale.one-per-use)
        Sm4shWeaponExt *wx = sm4sh_wext(e);
        if (o != e && !item_attack(w, e) && !e->art.reflects && !sm4sh_pikmin_latched(w, e) && !wx->staled) stale_push((Entity *)o, hb->move, hb->instance), wx->staled = 1;   // (a latched Pikmin's use was its latch)
        if (e->art.reflects && !item_attack(w, e)) {
            Entity *sp = world_entity(w, e->art.spawner);
            if (sp && sp->kind == SM_KIND_FIGHTER && sp->game == SM_GAME_SM4SH) stale_push(sp, hb->move, hb->instance | S4_STALE_REFLECTED_USE);
        }
        break;
    }
    sm4sh_weapon_late(w, e);
}

// A hit on the tick its pair's jostle contact ends: attacker and victim both step 0.4 toward the stage plane on that tick (where the contact's
// end alone steps 0.1), the victim then holding through its stop and the attacker going on to 0 (Fox's jab into Olimar, pk_fol_knock 381:
// z -0.5 -> -0.1 and 0.5 -> 0.1, then the attacker 0; claim sm4sh.jostle.hit-depth-step). A contact still on at the hit ends in the stop:
// sm4sh_game.c's stop step.
static void hit_depth_step(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 z0 = e->posture.pos_prev.z, z = e->posture.pos.z;
    if (x->j_contact || !x->j_was || z0 == 0.0F || !(sm_absf(z) < sm_absf(z0))) return;
    // (only a contact left at speed, its energy on the -brake exit this tick (-0.045, pk_fol_knock 381): one that had slowed to 0 steps the
    // plain 0.1 and holds, nrm_kd_d_ga 391 (0.5 -> 0.4, energy 7 at 0 from 0.037))
    if (x->en[S4_KE_JOSTLE].speed[0] == 0.0F) return;
    s8 me = (s8)entity_index(w, e);
    bool hit = false;
    for (u32 i = 0; i < w->hitlog.n && !hit; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_HIT || ev->mute) continue;
        if ((ev->attacker == me && x->stop_attack > 0) || (ev->victim == me && x->stop_victim > 0)) hit = true;
    }
    if (!hit) return;
    f32 nz = z0 > 0.4F ? z0 - 0.4F : z0 < -0.4F ? z0 + 0.4F : 0.0F;
    // (the game's step comes before its boxes are placed: the attacker's hitboxes show the stepped depth on the hit's tick, Fox's jab at 1.425)
    for (int i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].pos.z += nz - z;
    e->posture.pos.z = nz;
}

void sm4sh_hit_late(World *w, Entity *e)
{
    if (sm4sh_is_weapon(e)) {
        weapon_late(w, e);
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    Sm4shExt *x = sm4sh_ext(e);
    resolve_attacker(w, e);
    hit_depth_step(w, e);
    if (x->throw_pending) throw_hit(w, e);
    ko_check(w, e);
    x->motion_changed = 0;
}

// --- hitlag ---------------------------------------------------------------------------------------------------
// StopModule (the probe's stop +0x04 and +0x1C): a stopped fighter's status, motion and energies hold.
// The counter drops at the start of each tick; the tick it reaches 0 runs normally (claim
// sm4sh.hit.stop). An attacker's motion creeps on meanwhile by rate / (4 n) a tick, n the frames the stop
// began with (Mario's jab: 1/24 a tick over 6; his forward smash 1/40 over 10), its root motion with it;
// when the stop ends the motion steps from where it began (claim sm4sh.hit.stop-creep).
// SDI (claim sm4sh.di.sdi): a stopped victim whose stick crosses 0.7 within 4 frames of a flick moves 2
// that way, times the hitbox's SDI multiplier; on the ground only sideways.
static f32 damage_rate(World *w, Entity *e, s32 motion);

bool sm4sh_stop_plain(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->stop_victim > 0) return true;
    return x->stop_attack > 0 && (x->stop_plain || (sm4sh_msc_approx(w, e) && sm4sh_msc_s4l_plain_stop(w, e)) || sm4sh_msc_mii_plain_stop(w, e));
}

bool sm4sh_hitstop_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    bool stopped = false;
    if (x->stop_victim > 0) {
        x->stop_victim--;
        stopped = x->stop_victim > 0;
        if (x->blend_n < x->blend_b) x->blend_n++;
        if (x->elec && stopped) {
            // DamageElec plays on through the stop, and the frames in the air count (claim sm4sh.damage.elec); it holds at its end (70 on Fox) in a
            // longer stop (the paralysis at 150 %: frame 70 on 456 and 457, vic_szerosuit_lw4_stun150; claim sm4sh.motion.hold-end)
            const Sm4shMotionDef *md = sm4sh_motion_def(w, e, x->motion);
            const f32 end = !md ? 0.0F : md->end_fixed > 0.0F ? md->end_fixed : md->clip ? md->end : 0.0F;
            x->frame = end > 0.0F && x->frame + 1.0F > end ? end : x->frame + 1.0F;
            if (e->situation == SM_AIR) x->air_frames++;
        } else if (stopped && e->situation == SM_AIR && (x->status == S4ST_DAMAGE_AIR || x->status == S4ST_DAMAGE_FLY || x->status == S4ST_DAMAGE_FLY_ROLL ||
                                                     x->status == S4ST_MISS_FOOT)) {
            x->air_frames++;   // (any launched victim counts its frames in the air through the stop; claim sm4sh.damage.air-frames-stop; a MissFoot
                               // begun in the stop too: claim sm4sh.damage.stop-miss-foot)
        }
        if (stopped) sm4sh_egg_lay_stop_tick(e);   // (Egg Lay's egg: its break counts on through the stop, claim sm4sh.yoshi.egg-hit)
        // (the stop's last tick reads the stick for the DI too: the stick pushed on the launch's tick turns it, mech_floor_captain_roll 452)
        if (!stopped && x->launch_pending && (x->status == S4ST_DAMAGE || x->status == S4ST_DAMAGE_AIR || x->status == S4ST_DAMAGE_FLY || x->status == S4ST_DAMAGE_FLY_ROLL)) {
            x->di_stick[0] = x->pad.stick[0];
            x->di_stick[1] = x->pad.stick[1];
        }
        if (stopped && (x->status == S4ST_DAMAGE || x->status == S4ST_DAMAGE_AIR || x->status == S4ST_DAMAGE_FLY || x->status == S4ST_DAMAGE_FLY_ROLL)) {
            x->di_stick[0] = x->pad.stick[0];
            x->di_stick[1] = x->pad.stick[1];
            f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
            f32 th = cp(w, e, CP_SDI_STICK), fl = cp(w, e, CP_SDI_FRAMES);
            bool flick = ((f32)x->pad.flick[0] < fl && (x->pad.flick[0] == 0)) || ((f32)x->pad.flick[1] < fl && x->pad.flick[1] == 0);
            if (flick && sm_sqrtf(sx * sx + sy * sy) >= th) {
                const Entity *atk = x->dlog.attacker >= 0 && x->dlog.attacker < w->nentities ? &w->entities[x->dlog.attacker] : NULL;
                f32 m = x->xg_sdi ? x->xg_sdi_mul : atk && x->dlog.hitbox >= 0 ? atk->hit.hb[x->dlog.hitbox].sdi_mul : 1.0F;
                f32 d = cp(w, e, CP_SDI_DIST) * m;
                f32 vx = sx * d, vy = sy * d;
                if (!x->dlog.air && vy < 0.0F) vy = 0.0F;   // not into the floor
                e->posture.pos.x += vx;
                e->posture.pos.y += vy;
                x->sdi_total[0] += vx, x->sdi_total[1] += vy;
            }
        }
    }
    if (x->stop_attack > 0) {
        x->stop_attack--;
        if (x->stop_attack > 0) stopped = true;
        else if (x->stop_one) stopped = true;   // (held this tick, its creep kept: no resume; claim sm4sh.hit.stop-one)
        else if (x->creep) x->resume = 1;
    } else x->stop_one = 0;
    x->stopped = stopped;
    return stopped;
}

// An aerial attacker's stop (claim sm4sh.hit.air-creep): the gravity energy steps once on the stop's first tick and holds, the
// fighter creeps along the energies' sum by 1 / (4 n) of it a tick (the other energies than the motion's, whose root motion
// creeps below), the frames in the air count on; the resuming step moves from where the stop began (sm4sh_kinetics_update).
static void air_creep(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->stop_attack == x->stop_attack_n - 1 && (x->en_on >> S4_KE_GRAVITY) & 1) {
        sm4sh_gravity_step(w, e);
        x->gravity_early = 1;
    }
    f32 s[2];
    sm4sh_sum_speed(e, s);
    if ((x->en_on >> S4_KE_MOTION) & 1) s[0] -= x->en[S4_KE_MOTION].speed[0], s[1] -= x->en[S4_KE_MOTION].speed[1];
    f32 k = 1.0F / (4.0F * (f32)x->stop_attack_n);
    e->posture.pos.x += s[0] * k;
    e->posture.pos.y += s[1] * k;
    x->creep_moved += s[0] * k;
    x->creep_moved_y += s[1] * k;
    x->air_frames++;
}

void sm4sh_creep_move(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->creep && x->stop_attack > 0 && x->stop_victim <= 0 && e->situation == SM_AIR && (x->status == S4ST_ATTACK_AIR || sm4sh_inhale_holding(w, e)) && x->air_plain)
        x->air_frames++;   // (a plain stop holds everything but the count of the frames in the air)
    // (so does the Lloid Rocket's stop on its rider, riding (0x15C) and thrown off into Jump by the explosion: 88, 89 .. through sp_murabito_s_hold
    // 484 .. 493; claim
    // sm4sh.murabito.rocket-ride)
    else if (!x->creep && x->stop_attack > 0 && x->stop_victim <= 0 && e->situation == SM_AIR && sm4sh_msc_s4v_fighter(w, e) &&
             (x->status == S4ST_JUMP || x->status == sm4sh_char(w, e)->msc_first + 10))
        x->air_frames++;
    if (!x->creep || (x->stop_attack <= 0 && !x->stop_one) || x->stop_victim > 0 || x->motion < 0) return;
    // (a plain-stop special's script never asks for the creep: Marth's Dolphin Slash holds its frame and place
    // through the stop; claim sm4sh.msc.plain-stop)
    if ((sm4sh_msc_approx(w, e) && sm4sh_msc_s4l_plain_stop(w, e)) || sm4sh_msc_mii_plain_stop(w, e)) return;
    // (an air special on the plain air fall's kinetic type 0 creeps as an aerial: Captain Falcon's SpecialAirSEnd, sp_captain_s_air_hit 372 .. 386,
    // y +0.0278 a tick = gravity's 1.78 / (4 x 16); claim sm4sh.hit.air-creep. Not every air special: Kirby's air Hammer and Sonic's air Homing
    // Attack crept off the stage in frontend_sm4sh_specials)
    // (and the Mii specials of sm4sh_msc_mii_air_creep on their own types)
    // (and Corrin's kick off her stuck lance, 0x15F on kinetic type 0x32: she and the lance creep 0.0625 = 2.5 / 40 a tick through its 10-tick stop, the
    // gravity energy stepped at the stop's start, 0.35 -> 0.28, sp_kamui_s_pin_kick 430 .. 438; claim sm4sh.kamui.lance-kick-stop)
    // and her stop energy steps there too (2.6 -> 2.5, its limit; claim sm4sh.kinetic.stop-air-limit), the resuming tick not: 2.5 at 439, 2.48 at 440
    const bool kamui_kick = x->status == 0x15F && !strcmp(sm4sh_char(w, e)->base.name, "kamui");
    if (kamui_kick && e->situation == SM_AIR && x->stop_attack == x->stop_attack_n - 1 && ((x->en_on >> S4_KE_STOP) & 1)) {
        sm4sh_stop_step(w, e);
        x->stop_early = 1;
    }
    if (e->situation == SM_AIR && (x->status == S4ST_ATTACK_AIR || (x->status >= sm4sh_char(w, e)->msc_first && x->kinetic_type == 0) || sm4sh_msc_s4y_bomb_drop_status(w, e) ||
                                   sm4sh_msc_mii_air_creep(w, e) || kamui_kick))
        air_creep(w, e);
    else if (e->situation == SM_GROUND && sm4sh_msc_s4y_roll_status(w, e) == 7) {
        // (Yoshi's Egg Roll creeps by 1 / (4 n) of its stop energy as the Miis' do, its speed stepped on the stop's first tick: sm4sh_msc_s4y_roll_ramp,
        // sp_yoshi_s_roll 452 .. 458: 55.1687, 55.2375 .. = 2.2 / 32 a tick)
        if (x->stop_attack == x->stop_attack_n - 1) sm4sh_msc_s4y_roll_ramp(w, e, true), sm4sh_msc_s4y_roll_damage(w, e, x->en[S4_KE_STOP].speed[0]);
        f32 k = x->en[S4_KE_STOP].speed[0] / (4.0F * (f32)x->stop_attack_n);
        e->posture.pos.x += k;
        x->creep_moved += k;
    } else if (e->situation == SM_GROUND && sm4sh_msc_mii_ground_creep(w, e)) {
        // (a ground special moved by its stop energy creeps by 1 / (4 n) of it: Gale Stab's hit, sm4sh_msc_sys_mii.c)
        f32 k = x->en[S4_KE_STOP].speed[0] / (4.0F * (f32)x->stop_attack_n);
        e->posture.pos.x += k;
        x->creep_moved += k;
    }
    Vec3 t0 = x->trans;
    f32 step = x->rate * x->frame_speed;
    x->frame += step / (4.0F * (f32)x->stop_attack_n);
    x->trans = sm4sh_trans_at(w, e, x->motion, x->frame);
    // the root motion the creep makes moves the fighter; the motion energy shows a whole frame's (the
    // probe: Mario's forward smash creeps 0.0167 a tick while energy0 shows 0.667)
    Sm4shEnergy *en = &x->en[S4_KE_MOTION];
    if ((x->en_on >> S4_KE_MOTION) & 1 && en->reset != S4_MOT_BRAKE) {
        // (a status's scale of its root motion creeps with it: the Swordfighter's Power Thrust, 1.836 / 36 a tick, mii_sw_lw3 421 .. 428)
        f32 lr = en->reset == 0 ? (f32)e->posture.facing : en->lr, sz = sm4sh_fp(w, e, SM4SH_FP_SIZE) * (en->mul_x > 0.0F ? en->mul_x : 1.0F);
        f32 dx = (x->trans.z - t0.z) * lr * sz;
        e->posture.pos.x += dx;
        x->creep_moved += dx;
        Vec3 ta = sm4sh_trans_at(w, e, x->motion, x->stop_frame0), tb = sm4sh_trans_at(w, e, x->motion, x->stop_frame0 + step);
        en->speed[0] = (tb.z - ta.z) * lr * sz;
    }
}

// Out of a stop: the hitstun count; on the first tick after the damage stop, DI and ASDI.
// DI (claim sm4sh.di.angle): the launch turns toward the stick by up to 0.17 rad times the stick's part
// across it; outside 65-115 degrees its length scales toward 1.095 (stick up) or 0.92 (down) with the
// stick's y (LSI). ASDI: the fighter moves 0.65 along the held stick (past 0.7).
// The flower's tick, outside the fighter's stops (claim sm4sh.damage.flower: vic_purin_lw_rest, Rest at 401 with a 13-tick stop, 1 % at 434 and every
// 21 ticks on)
static void flower_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->flower_time <= 0.0F) return;
    const Sm4shPad *p = &x->pad;
    f32 dec = cp(w, e, CP_FLOWER_DEC);
    if ((p->trigger & 0x1F) || p->flick[0] == 0 || p->flick[1] == 0) dec += cp(w, e, CP_FLOWER_MASH);
    if (++x->flower_count > (s16)cp(w, e, CP_FLOWER_EVERY)) {
        x->flower_count = 0;
        const f32 pc = e->fighter.percent + cp(w, e, CP_FLOWER_DAMAGE);
        e->fighter.percent = pc < 999.0F ? pc : 999.0F;
    }
    x->flower_time = x->flower_time > dec ? x->flower_time - dec : 0.0F;
}

void sm4sh_damage_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    bool elec = x->elec;
    flower_tick(w, e);
    sm4sh_jostle_off_exit(w, e);
    if (x->down_hit && x->down_lr) e->posture.facing = x->down_lr;
    if (x->down_hit) {   // (the stop over: the damage motion from its frame 0, advancing this tick; a tumble's at its rate from the hit's hitstun,
                         // the others at 1: mech_jabreset_ftilt 580 0.818 = 36 x 0.75 / 33, _jab 574 and _dtilt 578 1)
        x->down_hit = 0;
        if (x->elec_motion >= 0 && (x->status == S4ST_DAMAGE || x->status == S4ST_DAMAGE_AIR || x->status == S4ST_DAMAGE_FLY || x->status == S4ST_DAMAGE_FLY_ROLL || x->status == S4ST_SAVING_DAMAGE))
            sm4sh_change_motion_ex(w, e, x->elec_motion, 0.0F, x->status == S4ST_DAMAGE_FLY ? damage_rate(w, e, x->elec_motion) : 1.0F, false);
        x->motion_changed = 0;
    }
    if (x->slip_nodmg > 0) x->slip_nodmg--;   // (int 0x1000000A: counted natively, taken as once a tick)
    if (x->hitstun > 0 && !elec && !sm4sh_wall_reflect_hold(e)) x->hitstun--;   // (a bounce's stop holds it: sm4sh_wall.c)
    if (elec) {
        // an electric hit's stop over: the damage motion from its frame 0 (advancing this tick, as out of a
        // stop), the hitstun counting from the next tick, the regrab lockout (msc script_869, which the damage
        // statuses' init reaches; the probe shows it only here); no launch event (the probe's comes from the
        // victim's stop, which an electric hit's victim never had)
        x->elec = 0;
        s32 em = x->motion;
        f32 ef = x->frame;
        if (x->elec_motion >= 0)
            sm4sh_change_motion_ex(w, e, x->elec_motion, 0.0F, damage_rate(w, e, x->elec_motion), false);
        x->motion_changed = 0;
        // from DamageElec's last pose over 3 frames, 2/3 of the way on this tick (the probe's hurtboxes)
        x->blend_motion = em;
        x->blend_frame = ef;
        x->blend_lr = x->model_lr;
        x->blend_b = 3;
        x->blend_n = 1;   // (motion_update counts this tick's)
        x->cliff_no_catch = (s32)cp(w, e, CP_DAMAGE_NO_CATCH);
    }
    if (!x->launch_pending) return;
    x->launch_pending = 0;
    if (x->pin_by > 0) {   // (the lance's pin: the launch event of a launch of (0, 0); the hitstun counts on in the pin, 18 at 398)
        sm4sh_change_status(w, e, S4ST_KAMUI_PIN);
        x->en[S4_KE_DAMAGE].speed[0] = x->en[S4_KE_DAMAGE].speed[1] = 0.0F;
        x->launch_event = 1;
        return;
    }
    if (x->status != S4ST_DAMAGE && x->status != S4ST_DAMAGE_AIR && x->status != S4ST_DAMAGE_FLY && x->status != S4ST_DAMAGE_FLY_ROLL && x->status != S4ST_DOWN_DAMAGE && x->status != S4ST_SAVING_DAMAGE) return;
    x->launch_event = !elec;
    // the launch puts a victim the jostle had pushed into depth back on the stage plane (claim sm4sh.damage.launch-z)
    e->posture.pos.z = 0.0F;
    f32 sx = x->di_stick[0], sy = x->di_stick[1];
    Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
    f32 vx = en->speed[0], vy = en->speed[1];
    f32 len = sm_sqrtf(vx * vx + vy * vy);
    if (x->dlog.source != SM_HSRC_THROW && (sx != 0.0F || sy != 0.0F) && len > 1e-5F) {
        f32 ux = vx / len, uy = vy / len;
        f32 cross = ux * sy - uy * sx;
        f32 ang = sm4sh_atan2(vy, vx) + cross * cp(w, e, CP_DI_MAX);
        f32 deg = ang * (180.0F / SM4SH_PI);
        f32 adeg = deg < 0.0F ? -deg : deg;
        f32 mul = 1.0F;
        if (adeg <= 65.0F || adeg >= 115.0F) {
            if (sy > 0.0F) mul = 1.0F + (cp(w, e, CP_LSI_MAX) - 1.0F) * sy;
            else if (sy < 0.0F) mul = 1.0F + (1.0F - cp(w, e, CP_LSI_MIN)) * sy;
        }
        f32 s, c;
        sm4sh_sincos(ang, &s, &c);
        en->speed[0] = c * len * mul;
        en->speed[1] = s * len * mul;
    }
    // ASDI
    if (sm_sqrtf(sx * sx + sy * sy) >= cp(w, e, CP_SDI_STICK)) {
        f32 d = cp(w, e, CP_ASDI_DIST);
        f32 ax = sx * d, ay = sy * d;
        if (!x->dlog.air && ay < 0.0F) ay = 0.0F;
        e->posture.pos.x += ax;
        e->posture.pos.y += ay;
        x->sdi_total[0] += ax, x->sdi_total[1] += ay;
    }
    // A launch upward marks whether a KO off the top may be a star or screen KO: instance flag 0x20000061, which Dead's init reads and
    // clears (msc script_220: set, the lottery's pick becomes the blast). Set by the game's code, not read: the probe's launches of Fox by
    // Mario's up smash show it off up to a damage speed y of 7.83 and on from 8.36 (claim sm4sh.dead.up-modes; a fit, the threshold between)
    if (en->speed[1] > 0.0F) sm4sh_work_flag_set(w, e, 0x20000061u, en->speed[1] >= SM4SH_DEAD_UP_FAST);
}

void sm4sh_damage_after_move(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!x->launch_event) return;
    x->launch_event = 0;
    HitEvent *ev = hitlog_add(w, S4_HEV_LAUNCH, -1, (s8)entity_index(w, e));
    if (!ev) return;
    ev->hitstun = x->hitstun;
    ev->launch = (Vec2){ x->en[S4_KE_DAMAGE].speed[0], x->en[S4_KE_DAMAGE].speed[1] };
    memcpy(&ev->game[S4_EV_DI_X], &x->di_stick[0], 4);
    memcpy(&ev->game[S4_EV_DI_Y], &x->di_stick[1], 4);
    memcpy(&ev->game[S4_EV_SDI_X], &x->sdi_total[0], 4);
    memcpy(&ev->game[S4_EV_SDI_Y], &x->sdi_total[1], 4);
}

// --- reaction statuses -------------------------------------------------------------------------------------------

// The damage motion: Damage{Lw,N,Hi}{1,2,3} by the hurtbox's height and the level; DamageAir{1,2,3} in
// the air; DamageFly{Lw,N,Hi} for a tumble (claim sm4sh.damage.motion).
static s32 motion_named(World *w, Entity *e, const char *name)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    u32 hash = sm4sh_crc32_lower(name);
    for (u32 k = 0; k < c->nmotions; k++)
        if (c->motions[k].hash == hash) return (s32)k;
    return -1;
}

static s32 damage_motion(World *w, Entity *e, s32 status)
{
    const Sm4shDamageLog *l = &sm4sh_cext(e)->dlog;
    static const char *const kH[3] = { "Lw", "N", "Hi" };
    s32 h = l->height < 3 ? l->height : 1, lv = l->level < 1 ? 1 : l->level > 3 ? 3 : l->level;
    char name[32];
    if (status == S4ST_DAMAGE_FLY_ROLL) return S4M_DAMAGE_FLY_ROLL;
    if (status == S4ST_DAMAGE_FLY) {
        // a launch within 15 degrees of straight up plays DamageFlyTop, the others Lw / N / Hi by the hurtbox
        // (claim sm4sh.damage.fly-top: bracketed by the normals recordings, 69.7 deg N, 77.5 .. 99.4 Top, 121 N)
        f32 deg = sm4sh_atan2(l->speed[1], l->speed[0]) * (180.0F / SM4SH_PI);
        if (deg >= 75.0F && deg <= 105.0F) snprintf(name, sizeof name, "DamageFlyTop");
        else snprintf(name, sizeof name, "DamageFly%s", kH[h]);
    } else if (status == S4ST_DAMAGE_AIR) snprintf(name, sizeof name, "DamageAir%d", lv);
    else snprintf(name, sizeof name, "Damage%s%d", kH[h], lv);
    const Sm4shChar *c = sm4sh_char(w, e);
    u32 hash = sm4sh_crc32_lower(name);
    for (u32 k = 0; k < c->nmotions; k++)
        if (c->motions[k].hash == hash) return (s32)k;
    return -1;
}

// The damage motion plays over hitstun / 0.75 frames (DamageN2 23 frames over 16 at 12 hitstun, DamageFlyN
// 36 over 102.67 at 77; claim sm4sh.damage.motion-rate).
static f32 damage_rate(World *w, Entity *e, s32 motion)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, motion);
    if (!m || x->hitstun <= 0) return 1.0F;
    return m->end * 0.75F / (f32)x->hitstun;
}

// The tumble's motion for the launch now (DamageFlyTop within 15 degrees of straight up, else DamageFlyN) at the damage motion's rate for the hitstun
// (msc script_916 -> 870: the floor's bounce on its second frame, mech_floor_captain_air 454: DamageFlyTop at 80 x 0.75 / 72)
void sm4sh_damage_fly_motion(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    f32 v[2];
    sm4sh_sum_speed(e, v);
    const f32 deg = sm4sh_atan2(v[1], v[0]) * (180.0F / SM4SH_PI);
    const s32 m = motion_named(w, e, deg >= 75.0F && deg <= 105.0F ? "DamageFlyTop" : "DamageFlyN");
    if (m >= 0) sm4sh_change_motion(w, e, m, 0.0F, damage_rate(w, e, m));
    (void)x;
}

// A damage status's energies: the launch (damage energy), braking along its direction by 0.051 a tick
// in the air or by the ground friction on the ground; gravity from 0 in the air.
static void damage_energies(World *w, Entity *e, bool air)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
    memset(en, 0, sizeof *en);
    en->speed[0] = x->dlog.speed[0];
    en->speed[1] = x->dlog.speed[1];
    en->limit[0] = en->limit[1] = -1.0F;
    en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
    en->brake[1] = cp(w, e, CP_DAMAGE_AIR_BRAKE);
    sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
    sm4sh_energy_enable(e, S4_KE_JOSTLE, true);   // (the damage kinetic types keep the jostle on: probe energy_enabled 0xF2 in DamageFly; claim sm4sh.jostle.lying)
    if (air) {
        Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
        memset(g, 0, sizeof *g);
        g->accel[1] = -fp(w, e, SM4SH_FP_GRAVITY);
        g->stable[0] = -1.0F;
        g->stable[1] = fp(w, e, SM4SH_FP_FALL_SPEED);
        g->brake[1] = fp(w, e, SM4SH_FP_AIR_BRAKE_Y);
        g->limit[0] = g->limit[1] = -1.0F;
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    }
    // A weight-set box's DamageAir falls by common 842 (0.087) for its first common 844 (10) frames, then by the fighter's gravity: Fox under
    // Cross Slash, Marth's and Lucina's neutral airs, Robin's jab (sp_cloud_s_hold 555 .. 564: -0.087 a frame, 565 -0.19; nrm_marth_air 390,
    // nrm_reflet_tilts 644, sp_marth_s_chain_n 418); a plain box's falls by Fox's 0.19 from its first frame (meter_cloud_limit_n). Claim
    // sm4sh.hit.weight-set-gravity (only Fox measured under it; the tumble's not recorded, so it keeps the plain fall)
    x->wset_fall = 0;
    if (air && x->dlog.wset && !x->dlog.fly) {
        x->en[S4_KE_GRAVITY].accel[1] = -cp(w, e, CP_WSET_GRAVITY);
        x->wset_fall = (u8)cp(w, e, CP_WSET_FRAMES);
    }
}

// ShieldBreakFly's launch (claim sm4sh.guard.break-launch): the game's rule is not read. The three recorded fighters' speeds are kept; the
// others take sqrt(2 g x 1.25 x the full hop's height), which those three meet within 0.006 (Fox 4.0717 / 4.0774, Mario 2.8161 / 2.8136,
// Bowser 3.0069 / 3.0125): div sm4sh.guard.break-launch.
static f32 shield_break_speed(World *w, Entity *e)
{
    static const struct { const char *name; f32 v; } kRec[] = { { "fox", 4.07170153F }, { "mario", 2.81605234F }, { "koopa", 3.00689983F } };
    const char *n = sm4sh_char(w, e)->base.name;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kRec); i++)
        if (!strcmp(n, kRec[i].name)) return kRec[i].v;
    return sm_sqrtf(2.0F * fp(w, e, SM4SH_FP_GRAVITY) * 1.25F * fp(w, e, SM4SH_FP_JUMP_HEIGHT));
}

// Ice's energies by its situation (fox.mscsb script_826): in the air kinetic 0x44, the launch braking ICE_AIR_BRAKE a frame and the fall at
// ICE_GRAVITY_MUL of the gravity (the probe's energies 242); on the floor kinetic 6, the launch braked by the ground friction, no fall (248)
static void ice_energies(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const bool air = e->situation != SM_GROUND;
    Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
    g->accel[1] = -ICE_GRAVITY_MUL * fp(w, e, SM4SH_FP_GRAVITY);
    x->en[S4_KE_DAMAGE].brake[1] = ICE_AIR_BRAKE;
    if (!air) g->speed[0] = g->speed[1] = 0.0F;
    x->en_on = (air ? 1u << S4_KE_GRAVITY : 1u << S4_KE_STOP) | 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_JOSTLE;
    x->kinetic_type = air ? ICE_KINETIC_AIR : ICE_KINETIC_GROUND;
    x->sf[7] = air ? 1.0F : 0.0F;   // (the situation the energies were set for)
}

// The sleep's frames (msc script_860; claim sm4sh.damage.sleep): sys 8 (0) and sys 0x25 (0xB) read 0, sys 8 (1) 1 in the recording; sys 0x25 (8)
// is the last hit's knockback, sys 0x25 (0) the percent.
static f32 sleep_frames(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    f32 t = cp(w, e, CP_SLEEP_BASE) + cp(w, e, CP_SLEEP_A) * 0.0F + cp(w, e, CP_SLEEP_B) * 3.0F + cp(w, e, CP_SLEEP_KB) * x->dlog.kb +
            cp(w, e, CP_SLEEP_PCT) * e->fighter.percent;
    return t * fp(w, e, FP_SAVING_STUN_MUL);
}

// The bury's frames (msc script_1770; claim sm4sh.damage.bury): sys 8 (0) and sys 0x21 (0x1B) read 0 in both recordings (vic_murabito_lw4_bury 416:
// 10 + 45 + 1.5 x 17.254 + 0.5 x 6.3 = 84.03, the jump out 85 frames on; vic_wiifit_jab_bury 438: 85.21, 86 on)
static f32 bury_frames(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    f32 t = cp(w, e, CP_BURY_BASE) + cp(w, e, CP_BURY_B) * 3.0F + cp(w, e, CP_BURY_KB) * x->dlog.kb + cp(w, e, CP_BURY_PCT) * e->fighter.percent;
    return t * fp(w, e, FP_SAVING_STUN_MUL);
}

bool sm4sh_damage_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_inhale_victim_status(status)) return sm4sh_inhale_enter(w, e, status);
    switch (status) {
    case S4ST_DAMAGE: case S4ST_DAMAGE_AIR: case S4ST_DAMAGE_FLY: case S4ST_DAMAGE_FLY_ROLL: {
        bool air = status != S4ST_DAMAGE;
        if (air) sm4sh_set_situation(w, e, SM_AIR);
        damage_energies(w, e, air);
        s32 old = x->motion;
        f32 old_frame = x->frame;
        s32 m = damage_motion(w, e, status);
        x->elec_motion = (s16)m;
        if (x->elec) {
            // an electric hit's stop plays DamageElec at rate 1; the damage motion follows it (sm4sh_hitstop_tick)
            s32 el = motion_named(w, e, "DamageElec");
            if (el >= 0) m = el;
            else x->elec = 0;
        }
        // a hit on a lying fighter (claim sm4sh.damage.down-hit): its stop plays DownDamageU3 / D3 (by the face it lay on) at the damage
        // motion's rate for that motion (1 for a tumble), the damage motion from frame 0 once the stop is out (mech_jabreset_jab 564 .. 574,
        // _ftilt 567 .. 580)
        x->down_hit = 0;
        if (!x->elec && m >= 0 && lying(x->prev_status)) {
            s32 m3 = old == S4M_DOWN_WAIT_U || old == S4M_DOWN_DAMAGE_U3 ? S4M_DOWN_DAMAGE_U3 : S4M_DOWN_DAMAGE_D3;
            const Sm4shMotionDef *d3 = sm4sh_motion_def(w, e, m3);
            if (d3 && d3->clip && x->stop_victim > 0) {
                x->down_hit = 1;
                m = m3;
            }
        }
        // the floor's bounce at the hit: DamageFlyN at rate 1 through the stop, DamageFlyRoll at 1 from its end (mech_floor_captain 440 .. 450)
        if (!x->elec && status == S4ST_DAMAGE_FLY_ROLL && x->stop_victim > 0 && !x->down_hit) {
            x->down_hit = 1;
            m = S4M_DAMAGE_FLY_N;
        }
        if (m >= 0) sm4sh_change_motion_ex(w, e, m, 0.0F, x->elec || status == S4ST_DAMAGE_FLY_ROLL || (x->down_hit && status == S4ST_DAMAGE_FLY) ? 1.0F : damage_rate(w, e, m), false);
        // the damage stop shows the new motion over 3 frames from the pose the hit found, counted from the
        // hit's tick and through the stop: 2/3 of the way on the stop's first tick (the probe's hurtboxes;
        // claim sm4sh.damage.stop-blend)
        x->blend_n = x->blend_b = 0;
        if (old >= 0 && x->stop_victim > 1) {
            x->blend_motion = old;
            x->blend_frame = old_frame;
            x->blend_lr = x->model_lr;
            x->blend_b = 3;
            x->blend_n = 1;
            if (x->elec) x->blend_b = 2;   // (DamageElec's over 2: the probe's hurtboxes)
        }
        sm4sh_slope_off(e);
        // a hit re-arms the next ledge catch's intangibility (instance flag 0x20000059, set natively: Fox hit off the ledge he had caught,
        // mech_wall_fox_none 466; claim sm4sh.cliff.xlu-rearm)
        x->cliff_xlu_ok = 1;
        // the launch sound's size (msc script_799, from DamageFly's and DamageFlyRoll's init: status int 0x11000005): S under common 0x14B (90)
        // of knockback (sys 0x25 (7): the recorded launches' knockback, item_bombhei_fox 1198: 114.54), M under common 0x14C (180), else L
        if ((status == S4ST_DAMAGE_FLY || status == S4ST_DAMAGE_FLY_ROLL) && !x->fly_se_played)
            x->fly_se_kind = x->dlog.kb < cp(w, e, CP_FLY_SE_M) ? 1 : x->dlog.kb < cp(w, e, CP_FLY_SE_L) ? 2 : 3;
        // the regrab lockout every damage status sets (msc script_869; claim sm4sh.damage.no-catch-all)
        if (!x->elec) x->cliff_no_catch = (s32)cp(w, e, CP_DAMAGE_NO_CATCH);   // (an electric hit sets it when its stop ends, below)
        return true;
    }
    case S4ST_DOWN_BOUND: {
        // ref: msc script_920 / 968 (pre, init): the knockdown, face up (motion 0xD5; the face-down 0xDF is never seen in the recordings);
        // the damage energy flies on along the floor (claim sm4sh.damage.tumble-fall)
        Sm4shEnergy dmg = x->en[S4_KE_DAMAGE];
        const f32 slide = x->en[S4_KE_STOP].speed[0];
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->en[S4_KE_DAMAGE] = dmg;
        sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
        // (Charizard's landing out of Flare Blitz's blown-back fall: its speed ahead slides on, braked by his ground friction, -0.308 less 0.04 a
        // tick, sp_lizardon_s_hit 460 .. 467; claim sm4sh.lizardon.blitz-recoil)
        if (sm4sh_msc_s4x_blitz_status(w, e, x->prev_status) == 7 && slide != 0.0F) {
            sm4sh_energy_reset(w, e, S4_KE_STOP, 0, slide, 0.0F);
            x->en[S4_KE_STOP].brake[0] = sm4sh_fp(w, e, SM4SH_FP_GROUND_FRICTION);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
        }
        sm4sh_energy_enable(e, S4_KE_JOSTLE, true);   // (the knockdown keeps the jostle on: probe energy_enabled 0xF8 in DownBound, 0xF1 in DownWait; claim sm4sh.jostle.lying)
        // Face up or down (sysc(0) of script_968: not read from the game, a fit to the 18 recorded landings, claim sm4sh.damage.down-face):
        // from DamageFly's own landing always up; from DamageFall by the tumble's phase, the motion's frame wrapped at its end: down
        // for 6.. < 21 (a half turn), up for the rest.
        bool up = true;
        if (x->motion == S4M_DAMAGE_FALL) {
            f32 ph = x->frame;
            while (ph >= 30.0F) ph -= 30.0F;
            up = !(ph >= DOWN_FACE_DOWN_FROM && ph < DOWN_FACE_DOWN_FROM + 15.0F);
        }
        sm4sh_change_motion(w, e, up ? S4M_DOWN_BOUND_U : S4M_DOWN_BOUND_D, 0.0F, 1.0F);
        return true;
    }
    case S4ST_DOWN_WAIT:   // ref: msc script_935: the lying motion (0xD6 face up, 0xE0 down: by the bound's); the stand-up timer (common 91), one
                           // frame of it counted at once (script_936 -> 967)
        x->down_timer = (s16)((s32)cp(w, e, CP_AUTOSTAND_TIME) - 1);
        sm4sh_change_motion(w, e, face_up(x) ? S4M_DOWN_WAIT_U : S4M_DOWN_WAIT_D, 0.0F, 1.0F);
        return true;
    case S4ST_DOWN_WAIT_CONTINUE:   // ref: msc script_940 / 941: lying on after DownDamage (kinetic 0xF), the timer going on (one frame counted at once)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        x->down_timer--;
        sm4sh_change_motion(w, e, face_up(x) ? S4M_DOWN_WAIT_U : S4M_DOWN_WAIT_D, 0.0F, 1.0F);
        return true;
    case S4ST_DOWN_DAMAGE: {   // ref: msc script_956 / 957: the launch along the floor (the ground damage energy), DownDamageU3 / D3 at rate 1 through the
                               // stop and after it; the timer going on (a frame counted at once unless in the hit's stop, script_958 -> 967 behind sys 0x30:
                               // the stand-up at 652, mech_downhit_mario_ftilt)
        bool up = face_up(x);
        damage_energies(w, e, false);
        if (x->stop_victim <= 0) x->down_timer--;
        sm4sh_change_motion(w, e, up ? S4M_DOWN_DAMAGE_U3 : S4M_DOWN_DAMAGE_D3, 0.0F, 1.0F);
        sm4sh_slope_off(e);
        x->blend_n = x->blend_b = 0;
        return true;
    }
    case S4ST_DOWN_STAND:   // ref: msc script_945: the stand-up motion (0xDA up, 0xE4 down), the root motion alone
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, face_up(x) ? S4M_DOWN_STAND_U : S4M_DOWN_STAND_D, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;   // (the motion's first 22 frames, claim sm4sh.damage.down-stand)
        return true;
    case S4ST_DOWN_ROLL: case S4ST_DOWN_ATTACK: {   // ref: msc script_949 (the roll's direction by the stick against the facing: 0xDC / 0xE6 forward, 0xDD / 0xE7 back), 953 (the attack: 0xDB / 0xE5)
        bool up = x->motion == S4M_DOWN_WAIT_U;
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        s32 m;
        if (status == S4ST_DOWN_ATTACK) {
            m = up ? S4M_DOWN_ATTACK_U : S4M_DOWN_ATTACK_D;
        } else {
            bool fwd = x->pad.stick[0] * (f32)e->posture.facing > 0.0F;
            m = fwd ? (up ? S4M_DOWN_FWD_U : S4M_DOWN_FWD_D) : (up ? S4M_DOWN_BACK_U : S4M_DOWN_BACK_D);
        }
        sm4sh_change_motion(w, e, m, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    }
    case S4ST_SAVING_DAMAGE:   // ref: msc script_2230 / 2231: on the ground, kinetic 0x1A (still), DamageHi1 through the stop; from its end the crumple's
                               // motion (0xE8, else 0xDE: script_2234) from frame 0, the stop-end swap of sm4sh_damage_tick
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_slope_off(e);
        x->blend_n = x->blend_b = 0;
        sm4sh_change_motion(w, e, S4M_DAMAGE_HI1, 0.0F, 1.0F);
        {
            const Sm4shMotionDef *cm = sm4sh_motion_def(w, e, S4M_SAVING_DAMAGE);
            x->elec_motion = (s16)(cm && (cm->end > 0.0F || cm->end_fixed > 0.0F) ? S4M_SAVING_DAMAGE : S4M_SAVING_DAMAGE_ALT);   // (Fox's 0xE8 has no name: sys 0x12 0xC says it exists)
            x->down_hit = 1;
        }
        x->sf[0] = x->sf[1] = 0.0F;
        return true;
    case S4ST_SLIP_DAMAGE:   // ref: msc script_1934 / 1935: the trip, on the ground (kinetic 0x20: the launch along the floor braking by the ground friction),
                             // SlipDown from frame 0 through the stop, no hit for common 142 frames trips again (mech_trip_wario 369 .. 413)
        damage_energies(w, e, false);
        sm4sh_slope_off(e);
        x->blend_n = x->blend_b = 0;
        x->slip_nodmg = (u8)cp(w, e, CP_SLIP_FRAMES);
        sm4sh_change_motion(w, e, S4M_SLIP_DOWN, 0.0F, 1.0F);
        // intangible through the hit's stop and the motion's vl window (motion_xlu: SlipDown's 1 .. 6, frames 0 .. 4: mech_trip_wario 369 .. 379)
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    case S4ST_MISS_FOOT: {   // ref: msc script_157 (pre: the air, kinetic 0x13), 184 (MissFoot's motion 0x102): a ground reaction slid off the floor's end;
                             // the launch's damage energy slides on, braking by the air's rule (mech_trip_tl_edge_f330s360d410 436 ..: 1.042, 0.94 ..)
        Sm4shEnergy dmg = x->en[S4_KE_DAMAGE];
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        x->en[S4_KE_DAMAGE] = dmg;
        sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
        sm4sh_change_motion(w, e, S4M_MISS_FOOT, 0.0F, 1.0F);
        return true;
    }
    case S4ST_SLIP:   // ref: msc script_1930 / 1931 (kinetic 0x52, motion Slip 0x10B): the speed carried slides on, braking by the ground friction
                      // (Fox running onto the peel: -2.1842 on the hit's tick, then 0.06 less a tick, sp_diddy_lw_slip 464 .. 492; claim sm4sh.diddy.banana-slip)
        sm4sh_change_kinetic(w, e, S4KT_SLIP);
        sm4sh_slope_off(e);
        x->blend_n = x->blend_b = 0;
        x->slip_nodmg = (u8)cp(w, e, CP_SLIP_FRAMES);
        sm4sh_change_motion(w, e, S4M_SLIP, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;   // (from the hit's tick, then its motion's vl window: 464 .. 468)
        return true;
    case S4ST_SLIP_WAIT:   // ref: msc script_1938 / 1939: lying tripped (kinetic 0xF) for common 142 frames, one counted at once (script_1940)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        x->down_timer = (s16)((s32)cp(w, e, CP_SLIP_FRAMES) - 1);
        sm4sh_change_motion(w, e, S4M_SLIP_WAIT, 0.0F, 1.0F);
        return true;
    case S4ST_SLIP_STAND: case S4ST_SLIP_ATTACK: case S4ST_SLIP_ESCAPE_F: case S4ST_SLIP_ESCAPE_B: {   // ref: msc scripts 1943 .. 1956: the root motion alone
        static const s32 kM[4] = { S4M_SLIP_STAND, S4M_SLIP_ATTACK, S4M_SLIP_ESCAPE_F, S4M_SLIP_ESCAPE_B };
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, kM[status - S4ST_SLIP_STAND], 0.0F, 1.0F);
        motion_xlu(w, e);   // (shown on the status's first tick: mech_trip_wario 473)
        return true;
    }
    case S4ST_ICE: {   // ref: fox.mscsb script_825 / 826: the launch's energies (a tumble's, ICE_*), the tumble's motion held at frame 0
        x->motion_changed = 0;
        if (x->dlog.speed[1] > 0.0F) sm4sh_set_situation(w, e, SM_AIR);   // (a launch off the floor lifts it, as a tumble's)
        damage_energies(w, e, true);
        ice_energies(w, e);
        s32 m = damage_motion(w, e, S4ST_DAMAGE_FLY);
        if (m >= 0) sm4sh_change_motion_ex(w, e, m, 0.0F, 0.0F, false);
        x->blend_n = x->blend_b = 0;
        sm4sh_slope_off(e);
        x->cliff_xlu_ok = 1;
        return true;
    }
    case S4ST_ICE_JUMP:   // ref: fox.mscsb script_830 / 831: out of the ice, a jump of ICE_JUMP_MUL x the full jump's speed, JumpF; the air's actions open
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_JUMP);
        x->en[S4_KE_GRAVITY].speed[1] = ICE_JUMP_MUL * sm4sh_jump_speed(fp(w, e, SM4SH_FP_GRAVITY), fp(w, e, SM4SH_FP_JUMP_HEIGHT));
        x->en[S4_KE_CONTROL].speed[0] = 0.0F;
        x->en_on = 1u << S4_KE_GRAVITY | 1u << S4_KE_CONTROL | 1u << S4_KE_ENV_WIND | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_JOSTLE;   // (the probe's 230)
        x->kinetic_type = ICE_JUMP_KINETIC;
        if (x->jump_count < 1) x->jump_count = 1;
        sm4sh_change_motion(w, e, S4M_JUMP_F, 0.0F, 1.0F);
        return true;
    case S4ST_BIND:   // ref: msc script_835 / 836: on the ground, kinetic type 0x1A (no movement), motion 0xF2 (Bind: FuraFura's length, its
                      // frame held at 0 with the rate 1: sp_mewtwo_lw_hit 394 .. 420, end frame 110 on Fox, 100 on Bowser; claim sm4sh.mewtwo.bind-motion)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, S4M_BIND, 0.0F, 1.0F);
        return true;
    // The sleep (claim sm4sh.damage.sleep; msc scripts 843 .. 859): FuraSleepStart (0xF6) on the ground, then FuraSleepLoop (0xF7) for the sleep's
    // frames (set on the loop's entry unless it came down from the fall, which set them), FuraSleepEnd (0xF8), Wait; in the air DamageFall's
    // motion until the floor, then the loop. Off the floor any of them falls (Fall).
    case S4ST_FURA_SLEEP_START:   // ref: msc script_843 / 844: the ground, kinetic 0xF
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_FURA_SLEEP_START, 0.0F, 1.0F);
        return true;
    case S4ST_FURA_SLEEP_LOOP:   // ref: msc script_848 / 849 / 860
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_FURA_SLEEP_LOOP, 0.0F, 1.0F);
        if (x->prev_status != S4ST_FURA_SLEEP_FALL) x->bind_time = sleep_frames(w, e);
        return true;
    case S4ST_FURA_SLEEP_FALL:   // ref: msc script_852 / 853 / 860: the air (kinetic 0x5B, not read: the gravity alone), DamageFall's motion
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_SHIELD_BREAK);
        sm4sh_change_motion(w, e, S4M_DAMAGE_FALL, 0.0F, 1.0F);
        x->bind_time = sleep_frames(w, e);
        return true;
    case S4ST_FURA_SLEEP_END:   // ref: msc script_856 / 857
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_FURA_SLEEP_END, 0.0F, 1.0F);
        return true;
    // The bury (claim sm4sh.damage.bury; msc scripts 1765 .. 1799): Bury (0xC2) holds the damage motion's first frame (rate 0) and, from the
    // stop's end, sinks the fighter common 366 (3) frames, each a share of its hip's height (joint 3 over the position / (366 - 1)), to the
    // body shape's side less 1 (x the model's scale) under the floor; BuryWait (0xC3) stands there for the rest of the bury's frames; BuryJump
    // (0xC4) jumps out (JumpF's motion) and from its frame 12 can act. The ground correction leaves a buried fighter where it is.
    case S4ST_KAMUI_PIN: {   // (the game's native status 0x147: in the air, every energy off, the damage motion on at its rate; placed under her once)
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        for (u32 k = 0; k < S4_KE_COUNT; k++) sm4sh_energy_enable(e, k, false);
        const s32 oi = x->pin_by - 1;
        if (oi >= 0 && oi < w->nentities) {
            const Entity *o = &w->entities[oi];
            e->posture.pos.x = o->posture.pos.x + (f32)o->posture.facing * KAMUI_PIN_AHEAD;
            e->posture.pos.y = o->posture.pos.y + KAMUI_PIN_UP;
            e->posture.pos.z = 0.0F;
        }
        return true;
    }
    case S4ST_BURY: {   // ref: msc script_1765 (pre: the ground, kinetic 0x33), 1767 (init), 1770 (the motion, the frames, the sink's step)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->en[S4_KE_JOSTLE].speed[0] = 0.0F;   // (no push shown from the hit on, no exit: vic_wiifit_jab_bury 438)
        // (the motion's height is the fighter's own, its int 181 "Buried Animation Type": 0 Lw (Fox, Jigglypuff), 1 N, 2 Hi (Bowser, Donkey Kong);
        // the level the box's sound level + 1)
        const s32 bt = (s32)fp(w, e, FP_BURY_MOTION);
        x->dlog.height = bt >= 0 && bt <= 2 ? bt : 0;
        s32 m = damage_motion(w, e, S4ST_DAMAGE);
        sm4sh_change_motion(w, e, m >= 0 ? m : S4M_DAMAGE_FALL, 0.0F, 0.0F);
        // (the step from joint 3 of the held pose: Fox's 5.03 over his position against the game's 5.375, and the depth from the body's sides,
        // 4.015 against 4.095: divergence sm4sh.damage.bury-depth)
        Mat43 mb[SM_MAX_BONES];
        const u32 nb = sm4sh_pose_world_raw(w, e, mb);
        const f32 hip = nb > 3 ? mb[3].m[3][1] - e->posture.pos.y : 0.0F;
        x->bind_time = bury_frames(w, e);
        x->bury_timer = (s8)cp(w, e, CP_BURY_SINK_FRAMES);
        x->bury_floor_y = e->posture.pos.y;
        x->bury_sink = 0.0F;
        x->bury_step = x->bury_timer > 1 ? hip / (f32)(x->bury_timer - 1) : hip;
        return true;
    }
    case S4ST_BURY_WAIT:   // ref: msc script_1776 / 1777: the motion held, the sink kept
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        return true;
    case S4ST_BURY_JUMP: {   // ref: msc script_1788 / 1789 / 1793: back on the floor, in the air, JumpF from frame 0 at rate 1, up at fighter float 0x158 x 374
        e->posture.pos.y = x->bury_floor_y;
        e->posture.pos.z = 0.0F;   // (the jostle's depth too: 0.4 -> 0 on the jump's first tick, vic_wiifit_jab_bury 524)
        x->bury_sink = 0.0F;
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_DAMAGE_FALL);
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F,
                          sm4sh_jump_speed_y(fp(w, e, SM4SH_FP_JUMP_HEIGHT), sm4sh_fp_plain(w, e, SM4SH_FP_GRAVITY)) * cp(w, e, CP_BURY_JUMP_MUL));
        sm4sh_change_motion(w, e, S4M_JUMP_F, 0.0F, 1.0F);
        return true;
    }
    // The shield break (claim sm4sh.guard.break; msc scripts 416 .. 428, mech_shield_break): ShieldBreakFly (0x59) launches the fighter straight
    // up, intangible, with the shield's health reset to common 201 (25); ShieldBreakFall (0x5A) at the fly motion's end, ShieldBreakDown (0x5B,
    // DownBound) on the floor, FuraFuraStand (0x5C, FuraFuraStart; intangible for common 785 frames more), FuraFura (0x5D) for common 134
    // (400) frames less common 137 (3) a mashed input (ControlModule 0xE 6: 400, 1, 3), FuraFuraEnd, Wait.
    case S4ST_SHIELD_BREAK_FLY:
        e->hit.shield.health = cp(w, e, CP_SHIELD_BREAK_HP);
        e->hit.shield.active = 0;
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_SHIELD_BREAK);
        x->en[S4_KE_GRAVITY].speed[1] = shield_break_speed(w, e);
        sm4sh_change_motion(w, e, S4M_SHIELD_BREAK_FLY, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        // (the break's sound, snd_se_common_GuardBreak (0x62), is the game's code's (the probe's play_se at mech_shield_break 753, beside the
        // fly motion's own furafura loop); claim sm4sh.guard.break-sound)
        play_msc_se(w, e, 0x62u);
        return true;
    case S4ST_SHIELD_BREAK_FALL:
        sm4sh_change_motion(w, e, S4M_DAMAGE_FALL, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    case S4ST_SHIELD_BREAK_DOWN:   // (DownBoundD on the recording; the face-up choice, sysc 0, is not read)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_DOWN_BOUND_D, 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    case S4ST_FURAFURA_STAND:
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_FURAFURA_START_D, 0.0F, 1.0F);
        x->sf[0] = cp(w, e, CP_FURAFURA_XLU);   // (the script's + 1 counts the change's own tick, whose exec this sim does not run: normal from 857, 826 + 31)
        e->hit.body.state = SM_HURT_INTANGIBLE;
        return true;
    case S4ST_FURAFURA:
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_FURAFURA, 0.0F, 1.0F);
        x->bind_time = cp(w, e, CP_FURAFURA_TIME);   // (the dizzy frames left, as Bind's: ControlModule 0xF 5)
        e->hit.body.state = SM_HURT_NORMAL;
        return true;
    case S4ST_FURAFURA_END:   // ref: msc script_397 / 427: kinetic 0xF, FuraFuraEnd (0xF5)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_FURAFURA_END, 0.0F, 1.0F);
        return true;
    case S4ST_GUARD_DAMAGE: {
        // ref: msc script_460: GuardDamage over the shieldstun's frames (1.1.7: the jab's 5 frames play
        // the 20-frame motion at rate 4)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, S4M_GUARD_DAMAGE);
        f32 rate = m && x->shield_stun > 0 ? m->end / (f32)x->shield_stun : 1.0F;
        sm4sh_change_motion(w, e, S4M_GUARD_DAMAGE, 0.0F, rate);
        e->hit.shield.active = 1;
        return true;
    }
    case S4ST_REBOUND_STOP: {
        // ref: msc script_349/350: the motion held (rate 0), the stop energy carries the slide
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->rate = 0.0F;
        Sm4shEnergy *en = &x->en[S4_KE_STOP];
        memset(en, 0, sizeof *en);
        en->speed[0] = x->rebound_speed;
        en->limit[0] = en->limit[1] = -1.0F;
        en->stable[0] = en->stable[1] = 0.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        return true;
    }
    case S4ST_REBOUND: {
        // ref: msc script_354: the Rebound motion at the rate the clank set; the slide starts again
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, S4M_REBOUND);
        sm4sh_change_motion(w, e, S4M_REBOUND, 0.0F, m ? m->end / REBOUND_FRAMES : 1.0F);
        Sm4shEnergy *en = &x->en[S4_KE_STOP];
        memset(en, 0, sizeof *en);
        en->speed[0] = x->rebound_speed;
        en->limit[0] = en->limit[1] = -1.0F;
        en->stable[0] = en->stable[1] = 0.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        return true;
    }
    case S4ST_CAPTURE_DAMAGE:   // ref: msc script_1110 / 1112: the pummel's flinch in the hold (motion 0x8A, 19 frames), then CaptureWait
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, motion_is_hi(x->motion) ? S4M_CAPTURE_DAMAGE : S4M_CAPTURE_DAMAGE + 3, 0.0F, 1.0F);   // (the Lw set: 0x8D)
        return true;
    case S4ST_CAPTURE_CUT: {   // ref: msc script_1119 / 1121: the hold's time-out; the stop energy slides the fighter away from the grabber (claim sm4sh.catch.hold-cut)
        if (e->situation == SM_AIR) {   // (in the air: the fall's energies, the drift set by sm4sh_capture_cut)
            sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
            sm4sh_change_motion(w, e, S4M_CAPTURE_CUT, 0.0F, 1.0F);
            return true;
        }
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, S4M_CAPTURE_CUT, 0.0F, 1.0F);
        Sm4shEnergy *en = &x->en[S4_KE_STOP];
        memset(en, 0, sizeof *en);
        en->speed[0] = 0.0F;   // (sm4sh_capture_cut sets the direction)
        en->limit[0] = en->limit[1] = -1.0F;
        en->brake[0] = 2.0F * fp(w, e, SM4SH_FP_GROUND_FRICTION);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        return true;
    }
    case S4ST_CAPTURE_WAIT:   // ref: msc script_1099 / 1101: the hold's motion (0x89)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, motion_is_hi(x->motion) ? S4M_CAPTURE_WAIT : S4M_CAPTURE_WAIT + 3, 0.0F, 1.0F);   // (the Lw set: 0x8C)
        return true;
    case S4ST_CAPTURE_PULLED:
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, capture_hi(w, e) ? S4M_CAPTURE_PULLED_HI : S4M_CAPTURE_PULLED_LW, 0.0F, 1.0F);
        return true;
    case S4ST_CATCHED_REFLET: {   // ref: msc script_1963 / 1964: in the air, the stop energy alone (catched_pull), motion 0xD4, the clatter started
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, S4M_CATCHED_REFLET, 0.0F, 1.0F);
        Sm4shEnergy *en = &x->en[S4_KE_STOP];
        memset(en, 0, sizeof *en);
        en->limit[0] = en->limit[1] = -1.0F;
        en->stable[0] = en->stable[1] = -1.0F;
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        x->sf[0] = cp(w, e, CP_SPECIAL_CLATTER);
        return true;
    }
    case S4ST_CAPTURE_JUMP: {   // ref: msc script_1124 / 1125: out of a special's capture (kinetic type 0x57: up and away), motion 0x8F
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_motion(w, e, S4M_CAPTURE_JUMP, 0.0F, 1.0F);
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, CAPTURE_JUMP_Y);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        Sm4shEnergy *en = &x->en[S4_KE_STOP];
        memset(en, 0, sizeof *en);
        en->speed[0] = -(f32)e->posture.facing * CAPTURE_JUMP_X;
        en->limit[0] = en->limit[1] = -1.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        return true;
    }
    case S4ST_THROWN:
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_set_situation(w, e, SM_AIR);
        return true;
    case S4ST_DEAD: {
        // the model keeps its last pose; nothing moves (the probe: Fox's position holds from the KO on)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->flower_time = 0.0F;   // (the flower goes with the KO)
        sm4sh_capture_ko(w, e);   // (and any hold it was held in)
        // (situation 5, the whole body off, no jumps used; the probe)
        x->sit_none = 1;
        x->jump_count = 0;
        e->hit.body.state = SM_HURT_NORMAL + 3;
        s32 mode = sm4sh_dead_mode(w, e);
        if (mode != S4_DEAD_NORMAL) {   // the star and screen KOs play their own motions (claim sm4sh.dead.up-modes)
            dead_up_init(w, e, mode);
            return true;
        }
        dead_blast_sound(w, e);
        sm4sh_pose_capture(w, e);
        x->pose_frozen = 1;
        sm4sh_change_motion_ex(w, e, S4M_WAIT1, 0.0F, 1.0F, false);
        return true;
    }
    case S4ST_STANDBY:
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        // after the star or screen KO's own motion, Wait1 (msc script_229; the probe: motion 0, end frame 100)
        if (x->motion != S4M_WAIT1) sm4sh_change_motion_ex(w, e, S4M_WAIT1, 0.0F, 0.0F, false);
        x->frame = 0.0F, x->rate = 0.0F;
        e->hit.body.state = SM_HURT_NORMAL + 3;
        return true;
    default:
        return false;
    }
}

// The motion's vl intangibility window, [start - 1, end - 1) in motion frames, as the dodges' (sm4sh_attack.c): the trip's statuses (SlipDown 1 .. 6,
// SlipStand 1 .. 17: mech_trip_wario 376 .. 379, 473 .. 488; claim sm4sh.damage.slip)
static void motion_xlu(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    const u8 xa = m ? m->xlu_start : 0, xb = m ? m->xlu_end : 0;
    const f32 f = x->frame + x->rate;   // (the frame this tick's advance reaches)
    const bool xlu = xa > 0 && f >= (f32)xa - 1.0F && f < (f32)xb - 1.0F;
    e->hit.body.state = (u8)(SM_HURT_NORMAL + (xlu ? 2 : 0));
}

bool sm4sh_damage_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_inhale_victim_status(x->status)) return true;
    switch (x->status) {
    case S4ST_GUARD_DAMAGE:
        if (x->shield_stun > 0) x->shield_stun--;
        if (x->guard_hold > 0) x->guard_hold--;   // (msc script_415: the minimum hold counts on through the stun)
        return true;
    case S4ST_ICE:   // (the frames frozen fall by 1 a tick, as Bind's; a mash is not modelled: no recording mashes)
        x->bind_time = x->bind_time > 1.0F ? x->bind_time - 1.0F : 0.0F;
        return true;
    case S4ST_ICE_JUMP:
        return true;
    case S4ST_BIND:   // (the game's frames left fall by 1 a tick, the stop's ticks included: sp_mewtwo_lw_hit 394 .. 421, 26.665 .. 0)
        x->bind_time = x->bind_time > 1.0F ? x->bind_time - 1.0F : 0.0F;
        return true;
    case S4ST_FURA_SLEEP_START: case S4ST_FURA_SLEEP_END: case S4ST_BURY_JUMP:
        return true;
    case S4ST_BURY: case S4ST_BURY_WAIT: {   // ref: msc script_1771 (the sink, from the stop's end), 1766 (its frames), the clatter (common 372 a frame, 373 a mash)
        Sm4shPad *p = &x->pad;
        f32 dec = cp(w, e, CP_BURY_DEC);
        if ((p->trigger & 0x1F) || p->flick[0] == 0 || p->flick[1] == 0) dec += cp(w, e, CP_BURY_MASH);
        x->bind_time = x->bind_time > dec ? x->bind_time - dec : 0.0F;
        if (x->status == S4ST_BURY && !x->stopped) {
            const f32 scale = fp(w, e, SM4SH_FP_SIZE);
            const f32 lim = sm4sh_env_air_top(w, e) * 0.5F - scale;   // (the body's side points: GroundModule 0x15 / 0x17 less its bottom, 0x13)
            f32 d = x->bury_sink + x->bury_step;
            if (d > lim) d = lim;
            if (d < 0.0F) d = 0.0F;
            x->bury_sink = d;
            e->posture.pos.y = x->bury_floor_y - d;
            if (x->bury_timer > 0) x->bury_timer--;
        }
        return true;
    }
    case S4ST_FURA_SLEEP_LOOP: case S4ST_FURA_SLEEP_FALL: {   // ref: msc script_862: the sleep's frames, common 348 a frame, 349 a mashed input
        Sm4shPad *p = &x->pad;
        f32 dec = cp(w, e, CP_SLEEP_DEC);
        if ((p->trigger & 0x1F) || p->flick[0] == 0 || p->flick[1] == 0) dec += cp(w, e, CP_SLEEP_MASH);
        x->bind_time = x->bind_time > dec ? x->bind_time - dec : 0.0F;
        return true;
    }
    case S4ST_FURAFURA_END: case S4ST_SHIELD_BREAK_FLY: case S4ST_SHIELD_BREAK_FALL: case S4ST_SHIELD_BREAK_DOWN:
        return true;
    case S4ST_FURAFURA_STAND:   // ref: msc script_423: the intangible frames counted down, then the body is hit again
        if (x->sf[0] > 0.0F && (x->sf[0] -= 1.0F) <= 0.0F) e->hit.body.state = SM_HURT_NORMAL;
        return true;
    case S4ST_FURAFURA: {   // the dizzy frames: common 136 a frame, common 137 a mashed button or stick flick (the mash is a fit: no recording mashes)
        Sm4shPad *p = &x->pad;
        f32 dec = cp(w, e, CP_FURAFURA_DEC);
        if ((p->trigger & 0x1F) || p->flick[0] == 0 || p->flick[1] == 0) dec += cp(w, e, CP_FURAFURA_MASH);
        x->bind_time = x->bind_time > dec ? x->bind_time - dec : 0.0F;
        return true;
    }
    case S4ST_CATCHED_REFLET: case S4ST_CAPTURE_JUMP:
        return true;
    case S4ST_DAMAGE: case S4ST_DAMAGE_AIR: case S4ST_DAMAGE_FLY: case S4ST_DAMAGE_FLY_ROLL: case S4ST_REBOUND_STOP: case S4ST_REBOUND:
    case S4ST_CAPTURE_PULLED: case S4ST_CAPTURE_WAIT: case S4ST_CAPTURE_DAMAGE: case S4ST_CAPTURE_CUT: case S4ST_THROWN: case S4ST_DEAD: case S4ST_STANDBY: case S4ST_DOWN_BOUND:
    case S4ST_DOWN_STAND: case S4ST_DOWN_ROLL: case S4ST_DOWN_ATTACK:
        return true;
    case S4ST_DOWN_WAIT: case S4ST_DOWN_WAIT_CONTINUE: case S4ST_DOWN_DAMAGE:   // ref: msc script_967: the stand-up timer, a frame (not in a stop)
        x->down_timer--;
        return true;
    case S4ST_SAVING_DAMAGE:   // ref: msc script_2234: from the crumple motion's frame common 482 it plays at common 483 / (the stun x fighter float 254) for the
                               // stun's frames, then at 1 (the stun: SAVING_STUN, status int 0x11000011; mech_crumple_ryu35 453 .. 490: 5 / 38)
        if (x->motion != S4M_DAMAGE_HI1 && x->sf[1] == 0.0F && x->frame >= cp(w, e, CP_SAVING_FRAME)) {
            const f32 stun = (f32)kSavingStun[x->dlog.saving < 2 ? x->dlog.saving : 1] * fp(w, e, FP_SAVING_STUN_MUL);
            x->sf[1] = 1.0F;
            x->sf[0] = (f32)(s32)stun;
            x->rate = stun != 0.0F ? cp(w, e, CP_SAVING_BASE) / stun : 1.0F;
        } else if (x->sf[1] != 0.0F && x->sf[0] > 0.0F && (x->sf[0] -= 1.0F) <= 0.0F) {
            x->rate = 1.0F;
        }
        return true;
    case S4ST_SLIP_WAIT:   // ref: msc script_1940: its frames counted down
        if (x->down_timer > 0) x->down_timer--;
        return true;
    case S4ST_SLIP: case S4ST_SLIP_DAMAGE: case S4ST_SLIP_STAND: case S4ST_SLIP_ATTACK: case S4ST_SLIP_ESCAPE_F: case S4ST_SLIP_ESCAPE_B:
        motion_xlu(w, e);
        return true;
    default:
        return false;
    }
}

bool sm4sh_damage_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_inhale_victim_status(x->status)) return sm4sh_inhale_main(w, e);
    switch (x->status) {
    case S4ST_DAMAGE:   // ref: msc script_786: off the floor -> MissFoot (sys 0x1A 0x2727 answers 1: mech_trip_tl_edge_* 435; claim sm4sh.damage.miss-foot)
        // (its first line: once CancelModule is enabled, the hitstun count out, the ground group, script_39, as DamageAir's air group below, here on
        // the tick the count shows 0; Fox flinched by R.O.B.'s lying Gyro picks it up with A as his 4 of hitstun run out, sp_robot_lw_pick 674; claim sm4sh.damage.ground-cancel)
        if (x->hitstun <= 0 && sm4sh_group_ground(w, e)) return true;
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_MISS_FOOT); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_WAIT);
        return true;
    case S4ST_MISS_FOOT:   // ref: msc script_185: the ledge (script_51: a trip's MissFoot, with no regrab lockout, catches FD's ledge,
        // mech_trip_tl_edge_f330s360d410_s10004 446); the motion over in the air -> DamageFall (the damage energy flies on); the floor -> DownBound
        if (sm4sh_cliff_check(w, e)) return true;
        if (e->situation == SM_GROUND) { sm4sh_change_status(w, e, S4ST_DOWN_BOUND); return true; }
        if (x->motion_ended) {
            Sm4shEnergy dmg = x->en[S4_KE_DAMAGE];
            sm4sh_change_status(w, e, S4ST_DAMAGE_FALL);
            x->en[S4_KE_DAMAGE] = dmg;
            sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
        }
        return true;
    case S4ST_DAMAGE_AIR: case S4ST_DAMAGE_FLY:
        // landing -> Landing (the probe: DamageAir lands into Landing, LandingHeavy's motion)
        if (e->situation == SM_GROUND) {
            // ref: msc script_811: a tumble that meets the floor -> the tech, the floor's bounce (sm4sh_wall.c) or DownBound (claim sm4sh.damage.tumble-fall)
            sm4sh_change_status(w, e, x->status == S4ST_DAMAGE_FLY ? sm4sh_wall_floor(w, e) : S4ST_LANDING);
            return true;
        }
        // ref: msc script_801 -> 806 .. 808: the techs against a wall or a ceiling (sm4sh_wall.c)
        if (x->status == S4ST_DAMAGE_FLY && sm4sh_wall_fly_check(w, e)) return true;
        // ref: msc script_791 / 800: once the hitstun is out (CancelModule: the game enables the cancel when the hitstun count reaches 0,
        // nrm_kd_d_fall_airdodge 473 with the count 0 from 472) the whole air group, the air dodge, aerials, specials and jumps included:
        // the hitstun cancel of a launch whose tumble motion outlasts its hitstun (claim sm4sh.damage.fly-cancel)
        // (sf[6]: the count was already 0 on an earlier main; the status work is cleared by the change)
        if (x->hitstun <= 0 && x->sf[6] != 0.0F && sm4sh_group_air(w, e)) return true;
        if (x->hitstun <= 0) x->sf[6] = 1.0F;
        if (x->status == S4ST_DAMAGE_AIR && x->motion_ended && x->hitstun <= 0) sm4sh_change_status(w, e, S4ST_FALL);
        if (x->status == S4ST_DAMAGE_FLY && x->motion_ended && x->hitstun <= 0) {
            // ref: msc script_800: the tumble motion over and the hitstun done -> DamageFall (0x4C); the damage energy flies on
            // (claim sm4sh.damage.tumble-fall)
            Sm4shEnergy dmg = x->en[S4_KE_DAMAGE];
            sm4sh_change_status(w, e, S4ST_DAMAGE_FALL);
            x->en[S4_KE_DAMAGE] = dmg;
            sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
            return true;
        }
        // ref: msc script_800 -> 802 / 803: the bounce off a wall or a ceiling (sm4sh_wall.c)
        if (x->status == S4ST_DAMAGE_FLY) sm4sh_wall_bounce_check(w, e);
        return true;
    case S4ST_DAMAGE_FLY_ROLL:   // ref: msc script_813 / 814: every bounce and tech term off; the floor -> DownBound, the hitstun out -> the air group
        if (e->situation == SM_GROUND) { sm4sh_change_status(w, e, S4ST_DOWN_BOUND); return true; }
        if (x->hitstun <= 0 && x->sf[6] != 0.0F && sm4sh_group_air(w, e)) return true;
        if (x->hitstun <= 0) x->sf[6] = 1.0F;
        return true;
    case S4ST_GUARD_DAMAGE:   // ref: msc script_414: the stun out, Guard while the button is held (term 0x2A), else GuardOff
        if (x->shield_stun <= 1) sm4sh_change_status(w, e, ((x->pad.button & 0x8) || x->guard_hold > 0) ? S4ST_GUARD : S4ST_GUARD_OFF);
        return true;
    case S4ST_ICE:   // ref: fox.mscsb script_828: a change of situation sets the energies again (script_826); the frames out -> IceJump (script_97)
        if ((e->situation != SM_GROUND) != (x->sf[7] != 0.0F)) ice_energies(w, e);
        if (x->bind_time <= 0.0F) sm4sh_change_status(w, e, S4ST_ICE_JUMP);
        return true;
    case S4ST_ICE_JUMP:   // ref: fox.mscsb script_833: the air's actions (script_51 / 49 / 500), Fall after ICE_JUMP_FRAMES
        if (e->situation == SM_GROUND) { sm4sh_change_status(w, e, S4ST_LANDING); return true; }
        if (sm4sh_group_air(w, e)) return true;
        if (x->status_frame >= ICE_JUMP_FRAMES || x->motion_ended) sm4sh_change_status(w, e, S4ST_FALL);
        return true;
    case S4ST_KAMUI_PIN: {   // held while she hangs or kicks; the tick after she leaves them, DamageFall (sp_kamui_s_pin 516 -> 517)
        const s32 oi = x->pin_by - 1;
        const Entity *o = oi >= 0 && oi < w->nentities ? &w->entities[oi] : NULL;
        const s32 os = o ? sm4sh_cext(o)->status : -1;
        if (x->sf[0] != 0.0F) {
            x->pin_by = 0;
            sm4sh_change_status(w, e, S4ST_DAMAGE_FALL);
            return true;
        }
        if (!o || (os != KAMUI_ST_S_HANG && os != KAMUI_ST_S_KICK)) x->sf[0] = 1.0F;
        return true;
    }
    case S4ST_BIND:   // ref: msc script_837: off the floor -> Fall; the frames out on the ground -> FuraFuraEnd (0x5E)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->bind_time <= 0.0F) sm4sh_change_status(w, e, S4ST_FURAFURA_END);
        return true;
    case S4ST_SHIELD_BREAK_FLY:   // ref: msc script_417: the floor -> ShieldBreakDown, the motion's end (frame 36, the probe's) -> ShieldBreakFall
        if (e->situation == SM_GROUND) { sm4sh_change_status(w, e, S4ST_SHIELD_BREAK_DOWN); return true; }
        if (x->status_frame >= SHIELD_BREAK_FLY_FRAMES) sm4sh_change_status(w, e, S4ST_SHIELD_BREAK_FALL);
        return true;
    case S4ST_SHIELD_BREAK_FALL:   // ref: msc script_419
        if (e->situation == SM_GROUND) sm4sh_change_status(w, e, S4ST_SHIELD_BREAK_DOWN);
        return true;
    case S4ST_SHIELD_BREAK_DOWN:   // ref: msc script_421: off the floor -> Fall, the motion's end -> FuraFuraStand
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_FURAFURA_STAND);
        return true;
    case S4ST_FURAFURA_STAND:   // ref: msc script_424: the motion's end -> FuraFura
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_FURAFURA);
        return true;
    case S4ST_FURAFURA:   // ref: msc script_426 / 97: the dizzy frames out -> FuraFuraEnd (mech_shield_break 1275: 400 frames from 875)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->bind_time <= 0.0F) sm4sh_change_status(w, e, S4ST_FURAFURA_END);
        return true;
    case S4ST_BURY:   // ref: msc script_1768: the frames out -> BuryJump; in the air -> BuryJump; the sink done -> BuryWait
    case S4ST_BURY_WAIT:   // ref: msc script_1778
        if (x->bind_time <= 0.0F || e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_BURY_JUMP); return true; }
        if (x->status == S4ST_BURY && x->bury_timer <= 0) sm4sh_change_status(w, e, S4ST_BURY_WAIT);
        return true;
    case S4ST_BURY_JUMP:   // ref: msc script_1790 / 1787: a landing -> Landing; from common 375's frame the air group; the motion's end -> Fall
        if (e->situation == SM_GROUND) { sm4sh_change_status(w, e, S4ST_LANDING); return true; }
        if (x->status_frame >= cp(w, e, CP_BURY_JUMP_CANCEL) && sm4sh_group_air(w, e)) return true;
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_FALL);
        return true;
    case S4ST_FURA_SLEEP_START:   // ref: msc script_845: off the floor -> Fall; the motion's end -> FuraSleepLoop
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_FURA_SLEEP_LOOP);
        return true;
    case S4ST_FURA_SLEEP_LOOP:   // ref: msc script_850 / 97: off the floor -> Fall; the frames out -> FuraSleepEnd
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->bind_time <= 0.0F) sm4sh_change_status(w, e, S4ST_FURA_SLEEP_END);
        return true;
    case S4ST_FURA_SLEEP_FALL:   // ref: msc script_854: the floor -> FuraSleepLoop (the frames kept); the frames out in the air -> Fall
        if (e->situation == SM_GROUND) { sm4sh_change_status(w, e, S4ST_FURA_SLEEP_LOOP); return true; }
        if (x->bind_time <= 0.0F) sm4sh_change_status(w, e, S4ST_FALL);
        return true;
    case S4ST_FURA_SLEEP_END:   // ref: msc script_858: off the floor -> Fall; the motion's end -> Wait
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_WAIT);
        return true;
    case S4ST_FURAFURA_END:   // ref: msc script_428: off the floor -> Fall; the motion's end on the ground -> Wait (acting out of it from Bind needs inputs)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_WAIT);
        return true;
    case S4ST_REBOUND_STOP:
        // ref: msc script_351: the status frame past 1 -> Rebound
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->status_frame > 1) sm4sh_change_status(w, e, S4ST_REBOUND);
        return true;
    case S4ST_REBOUND:
        // ref: msc script_355: the motion's end -> Wait
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_WAIT);
        return true;
    case S4ST_DOWN_BOUND:   // ref: msc script_924: off the floor -> Fall; the motion's end -> DownWait (the attack / roll options need inputs)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_DOWN_WAIT);
        return true;
    case S4ST_DOWN_DAMAGE:   // ref: msc script_960: off the floor -> DamageFall; the motion's end: the timer out -> DownStand, else lying on (0x51)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_DAMAGE_FALL); return true; }
        if (x->motion_ended) sm4sh_change_status(w, e, x->down_timer <= 0 ? S4ST_DOWN_STAND : S4ST_DOWN_WAIT_CONTINUE);
        return true;
    case S4ST_DOWN_WAIT: case S4ST_DOWN_WAIT_CONTINUE:   // ref: msc script_938 (G18 == 2: off the floor -> Fall); the timer (script_935: common float 91, counted down) -> DownStand
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        // the get-up options (claim sm4sh.damage.down-inputs): an attack or special press -> the get-up attack, the stick held sideways -> a roll, held up -> the stand-up
        if (x->pad.cmd & (S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_HI4 | S4_CMD_ATTACK_LW4 |
                          S4_CMD_SPECIAL_N | S4_CMD_SPECIAL_S | S4_CMD_SPECIAL_HI | S4_CMD_SPECIAL_LW)) {
            sm4sh_pad_clear_commands(e);
            sm4sh_change_status(w, e, S4ST_DOWN_ATTACK);
            return true;
        }
        if (sm4sh_cmd_cat(x, 1) & 0x80u) { sm4sh_change_status(w, e, S4ST_DOWN_ROLL); return true; }
        if (sm4sh_cmd_cat(x, 1) & 0x100u) { sm4sh_change_status(w, e, S4ST_DOWN_STAND); return true; }   // (the stick held up)
        if (x->down_timer <= 0) sm4sh_change_status(w, e, S4ST_DOWN_STAND);
        return true;
    case S4ST_DOWN_STAND:   // ref: msc script_946: off the floor -> Fall, the motion's end -> Wait; intangible over the motion's window
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) { sm4sh_change_status(w, e, S4ST_WAIT); e->hit.body.state = SM_HURT_NORMAL; return true; }
        e->hit.body.state = x->frame < DOWN_STAND_XLU_FRAMES ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        return true;
    case S4ST_DOWN_ROLL: case S4ST_DOWN_ATTACK: {   // ref: msc script_950 / 954: off the floor -> Fall, the motion's end -> Wait; intangible over the motion's first frames
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) { sm4sh_change_status(w, e, S4ST_WAIT); e->hit.body.state = SM_HURT_NORMAL; return true; }
        f32 xlu = x->status == S4ST_DOWN_ATTACK ? DOWN_ATTACK_XLU_FRAMES
                  : (x->motion == S4M_DOWN_FWD_U || x->motion == S4M_DOWN_FWD_D) ? DOWN_ROLL_F_XLU_FRAMES : x->motion == S4M_DOWN_BACK_U ? DOWN_ROLL_BU_XLU_FRAMES : DOWN_ROLL_B_XLU_FRAMES;
        e->hit.body.state = x->frame < xlu ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        return true;
    }
    case S4ST_SAVING_DAMAGE:   // ref: msc script_2232: off the floor -> Fall; the crumple's motion over on the floor -> DownWait (face down: flag 0x2100001E off)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended && x->motion != S4M_DAMAGE_HI1) sm4sh_change_status(w, e, S4ST_DOWN_WAIT);
        return true;
    case S4ST_SLIP:   // ref: msc script_1932 -> script_1927: the motion's end -> SlipWait (sp_diddy_lw_slip 493), off the floor -> Fall (Tier 4: not recorded)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->motion_ended) { sm4sh_change_status(w, e, S4ST_SLIP_WAIT); e->hit.body.state = SM_HURT_NORMAL; }
        return true;
    case S4ST_SLIP_DAMAGE:   // ref: msc script_1936: the motion's end on the floor -> SlipWait, off the floor MissFoot 0x7D (as Damage's: not recorded for a trip)
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_MISS_FOOT); e->hit.body.state = SM_HURT_NORMAL; return true; }
        if (x->motion_ended) { sm4sh_change_status(w, e, S4ST_SLIP_WAIT); e->hit.body.state = SM_HURT_NORMAL; return true; }
        return true;
    case S4ST_SLIP_WAIT:   // ref: msc script_1941: an attack press -> SlipAttack, the stick across -> SlipEscapeF / B, up or the frames out -> SlipStand
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        if (x->pad.cmd & (S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_S4 | S4_CMD_ATTACK_HI4 | S4_CMD_ATTACK_LW4 |
                          S4_CMD_SPECIAL_N | S4_CMD_SPECIAL_S | S4_CMD_SPECIAL_HI | S4_CMD_SPECIAL_LW)) {
            sm4sh_pad_clear_commands(e);
            sm4sh_change_status(w, e, S4ST_SLIP_ATTACK);
            return true;
        }
        if (sm4sh_cmd_cat(x, 1) & 0x80u) {
            const f32 s = x->pad.stick[0] * (f32)e->posture.facing;
            if (s >= cp(w, e, CP_DOWN_STICK_X)) { sm4sh_change_status(w, e, S4ST_SLIP_ESCAPE_F); return true; }
            if (-s >= cp(w, e, CP_DOWN_STICK_X)) { sm4sh_change_status(w, e, S4ST_SLIP_ESCAPE_B); return true; }
        }
        if (x->pad.stick[1] >= cp(w, e, CP_DOWN_STICK_Y) || x->down_timer <= 0) sm4sh_change_status(w, e, S4ST_SLIP_STAND);
        return true;
    case S4ST_SLIP_STAND: case S4ST_SLIP_ATTACK: case S4ST_SLIP_ESCAPE_F: case S4ST_SLIP_ESCAPE_B: {   // ref: msc script_1929: from the motion's
        // cancel frame the ground group, the motion's end -> Wait
        if (e->situation != SM_GROUND) { sm4sh_change_status(w, e, S4ST_FALL); return true; }
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        if (m && m->cancel_frame > 0 && x->frame + 1.0F >= (f32)m->cancel_frame && sm4sh_group_ground(w, e)) return true;
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_WAIT);
        return true;
    }
    case S4ST_CAPTURE_PULLED:   // ref: msc script_1092 / 1093: the Hi / Lw choice each tick (the motion changes keeping its frame), the motion's end -> CaptureWait
        if (x->captured_by >= 0) {
            s32 want = capture_hi(w, e) ? S4M_CAPTURE_PULLED_HI : S4M_CAPTURE_PULLED_LW;
            if (x->motion != want) sm4sh_change_motion_ex(w, e, want, x->frame, 1.0F, false);
        }
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_CAPTURE_WAIT);
        return true;
    case S4ST_CAPTURE_DAMAGE:   // ref: msc script_1112: the flinch's end -> CaptureWait
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_CAPTURE_WAIT);
        return true;
    case S4ST_CAPTURE_CUT: {   // ref: msc script_1121 / 1122: from the motion's cancel frame the ground (air) group's transitions, the motion's end -> Wait
        if (e->situation == SM_GROUND && x->kinetic_type == S4KT_MOTION_FALL) {
            // (let go in the air, landed: the drift goes on as the stop energy, braked by the ground friction; the inhale's cut, kirby sp_n_hold 629:
            // 0.945, 0.885, 0.825 ..; claim sm4sh.inhale.escape)
            f32 vx = x->en[S4_KE_CONTROL].speed[0];
            sm4sh_change_kinetic(w, e, S4KT_RESET);
            Sm4shEnergy *en = &x->en[S4_KE_STOP];
            memset(en, 0, sizeof *en);
            en->speed[0] = vx;
            en->limit[0] = en->limit[1] = -1.0F;
            en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
        }
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        if (m && m->cancel_frame > 0 && x->frame + 1.0F >= (f32)m->cancel_frame &&   // (CancelModule as the MSC's sys 0x23 selector 0x2713)
            (e->situation == SM_GROUND ? sm4sh_group_ground(w, e) : sm4sh_group_air(w, e)))
            return true;
        if (x->motion_ended) sm4sh_change_status(w, e, e->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL);
        return true;
    }
    case S4ST_CAPTURE_WAIT: case S4ST_THROWN: case S4ST_STANDBY:
        return true;
    case S4ST_CATCHED_REFLET: {   // ref: msc script_1965 / 97: the clatter run out -> CaptureJump; the grabber's special goes on to its end
        // (its motion, 0xD4, stands on its end frame (claim sm4sh.motion.hold-end): the main sees is_end and plays it again from frame 0 in
        // the same tick, sp_reflet_lw_hit 494: frame 69, then 0)
        if (x->motion_ended) sm4sh_change_motion_ex(w, e, S4M_CATCHED_REFLET, 0.0F, 1.0F, false);
        catched_pull(w, e, e->posture.pos_prev);   // (the next frame's pull, from where it stood before this frame's step)
        x->sf[0] -= 1.0F;
        if (x->sf[0] > 0.0F) return true;
        Entity *g = x->captured_by >= 0 && x->captured_by < w->nentities ? &w->entities[x->captured_by] : NULL;
        x->captured = 0;
        x->captured_by = -1;
        sm4sh_change_status(w, e, S4ST_CAPTURE_JUMP);
        if (g && g->kind == SM_KIND_FIGHTER && g->game == SM_GAME_SM4SH) {
            Sm4shExt *xg = sm4sh_ext(g);
            const Sm4shChar *cg = sm4sh_char(w, g);
            xg->catch_target = -1;
            if (cg->msc_first > 0 && xg->status == cg->msc_first + 0xC) {   // (Robin's drain, 0x15E -> its end 0x15F, whose main runs: sp_reflet_lw_hit 579)
                sm4sh_change_status(w, g, cg->msc_first + 0xD);
                sm4sh_status_main(w, g);
            }
        }
        return true;
    }
    case S4ST_CAPTURE_JUMP: {   // ref: msc script_1126: from common 233's frame the air group, the motion's end -> Fall; a landing -> Landing
        if (e->situation == SM_GROUND) { sm4sh_change_status(w, e, S4ST_LANDING); return true; }
        if (x->status_frame >= cp(w, e, CP_CAPTURE_JUMP_CANCEL) && sm4sh_group_air(w, e)) return true;
        if (x->motion_ended) sm4sh_change_status(w, e, S4ST_FALL);
        return true;
    }
    case S4ST_DEAD: {
        s32 mode = sm4sh_dead_mode(w, e);
        if (mode == S4_DEAD_NORMAL || dead_up_exec(w, e, mode)) sm4sh_change_status(w, e, S4ST_STANDBY);
        return true;
    }
    default:
        return false;
    }
}

// --- the cross-game boundary (sm_xhit.h): the victim's rules on an XHit (the hooks are in sm4sh_hit.c) -------

// The XHit as a Smash 4 hitbox: Smash 4's own words for its own hitboxes (the loopback), the shared fields
// for another game's (its electric element as effect 3; every other element plain, its sound the plain one).
void sm4sh_xg_decode(const XHit *x, Hitbox *hb)
{
    memset(hb, 0, sizeof *hb);
    bool own = x->game == SM_GAME_SM4SH;
    hb->state = SM_HB_SWEPT;
    hb->shape = SM_SHAPE_SPHERE;
    hb->group = x->group;
    hb->angle = x->angle;
    hb->element = own ? (u8)(x->native[2] & 0xFFu) : x->element == SM_EL_ELECTRIC ? S4_EFFECT_ELEC : 0;
    hb->sound = own ? (x->native[2] >> 8) & 0xFFFFu : 0;
    hb->game = own ? (x->native[2] >> 24) & 7u : 0;   // (the attack level)
    hb->flags = own ? x->native[1]
                    : ((x->flags & XHF_GROUND) ? SM_HBF_GROUND : 0) | ((x->flags & XHF_AIR) ? SM_HBF_AIR : 0) |
                          ((x->flags & XHF_CLANK) ? SM_HBF_CLANK : 0) | ((x->flags & XHF_REBOUND) ? SM_HBF_REBOUND : 0) |
                          ((x->flags & XHF_NO_HITLAG) ? SM_HBF_NO_HITLAG : 0) | ((x->flags & XHF_DIRECT) ? SM_HBF_DIRECT : 0) |
                          ((x->flags & XHF_FLINCHLESS) ? SM_HBF_FLINCHLESS : 0);
    hb->radius = x->radius;
    hb->damage = x->damage;
    hb->kbg = x->kbg;
    hb->bkb = x->bkb;
    hb->wkb = x->wkb;
    hb->shield_damage = x->shield_damage;
    hb->hitlag_mul = x->hitlag_mul;
    hb->sdi_mul = x->sdi_mul;
    hb->trip = x->trip;
    hb->move = own ? (s32)x->native[3] : -1;
    hb->pos = x->pos;
    hb->pos_prev = x->pos_prev;
}

f32 sm4sh_xg_knockback(World *w, Entity *vic, const XHit *x, f32 percent_before)
{
    Hitbox hb;
    sm4sh_xg_decode(x, &hb);
    return knockback(w, vic, &hb, percent_before + x->damage, x->kb_damage, x->kb_mul);
}

f32 sm4sh_kb_damage(const World *w, const Hitbox *hb, f32 s) { return kb_damage(w, hb, s); }

// The push an attacker takes off a Smash 4 shield (resolve_attacker's), its size.
f32 sm4sh_attacker_push(World *w, Entity *vic, f32 dealt)
{
    return dealt * cp(w, vic, CP_ATTACKER_PUSH_MUL) + cp(w, vic, CP_ATTACKER_PUSH_ADD);
}

// A split's twin taking over another body's hitstun (sm4sh_split.c, research/crossgame.md §18.3): its Damage /
// DamageAir (the level by the frames left) or DamageFly (DamageFall once none are left), the frames as its
// hitstun (the motion's rate from them, as after a hit), the knockback exactly as its damage energy (not a launch's
// tumble lift), its gravity's speed the fall. No hit: no stop, no DI, no event.
void sm4sh_damage_split(World *w, Entity *e, bool tumble, s32 frames, Vec2 kb, Vec2 self)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (tumble && e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
    bool air = e->situation != SM_GROUND;
    memset(&x->dlog, 0, sizeof x->dlog);
    x->dlog.kb = sm_sqrtf(kb.x * kb.x + kb.y * kb.y);
    x->dlog.speed[0] = kb.x;
    x->dlog.speed[1] = air ? kb.y : 0.0F;
    x->dlog.hitstun_f = (f32)frames;
    x->dlog.level = tumble ? 3 : damage_level((f32)frames);
    x->dlog.height = 1;
    x->dlog.attacker = x->dlog.hitbox = x->dlog.hurtbox = -1;
    x->dlog.air = (s8)air;
    x->dlog.fly = (u8)tumble;
    x->hitstun = frames > 0 ? frames : 0;
    x->stop_victim = 0;
    x->launch_pending = 0;
    x->elec = 0;
    if (tumble && frames <= 0) {
        sm4sh_change_status(w, e, S4ST_DAMAGE_FALL);
        // the damage energy as damage_energies sets it (DamageFall's own gravity and control kept)
        Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
        memset(en, 0, sizeof *en);
        en->limit[0] = en->limit[1] = -1.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        en->brake[1] = cp(w, e, CP_DAMAGE_AIR_BRAKE);
        sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
    } else {
        sm4sh_change_status(w, e, tumble ? S4ST_DAMAGE_FLY : air ? S4ST_DAMAGE_AIR : S4ST_DAMAGE);
    }
    x->en[S4_KE_DAMAGE].speed[0] = kb.x;
    x->en[S4_KE_DAMAGE].speed[1] = air ? kb.y : 0.0F;
    if (air) x->en[S4_KE_GRAVITY].speed[1] = self.y;
}
