// sm4sh_sound.c — Smash 4's sounds as cosmetic events (see sm4sh_sound.h).
//
// Everything here only emits (sim_emit): no RNG, no state, nothing read back, so the traces don't change
// with it (tools/suite.sh sm4sh, before and after, byte for byte).
#include "sm4sh_sound.h"

#include "sm4sh_game.h"
#include "sm4sh_script.h"
#include "sm4sh_weapon.h"

// The sound commands by opcode (gen/sm4sh_acmd.h, SALT's CMD_INFO names; the two unk_ ones read from
// their use: claims sm4sh.audio.step-op and sm4sh.audio.inhibit-op).
enum {
    OP_SOUND_EFFECT = 0xE5751F0Au, OP_SOUND_EFFECT2 = 0xCDBF3106u, OP_SOUND_EFFECT3 = 0xE022FE8Au,
    OP_SOUND_EFFECT4 = 0xF7016A91u, OP_STOP_SOUND_EFFECT = 0xF920748Au, OP_TRANSIENT_SE = 0xFB98EE28u,
    OP_PLAY_SE_NO_3D = 0x3A775D26u, OP_LOW_VOICE_CLIP = 0x3D2CFA86u, OP_PLAY_FLY_VOICE = 0x7F0F890Eu,
    OP_PLAY_SE_REMAIN = 0xB73EF69Cu, OP_STOP_SE_STATUS = 0xF4B1C95Bu, OP_STOP_SE_ALL = 0x602DD264u,
    // a weapon's sound command: its first argument is always a sound id of the owner's bank, and a "fly" motion's whole script is often this call
    // (Fox's blaster shot: unk_5FC8FA49(720970) one tick into the flight). The weapon plays nothing for it: 22 calls over the Cemu sound logs
    // (Toon Link's and Link's arrows, Bowser's and Charizard's breath, Villager's watering can), none played by the weapon, the same id
    // played only where the owner's own script plays it (claim sm4sh.weapon.sound-op)
    // (Pit's arrow's unk_5FC8FA49(0x4002C) beside its Transient_SE(0x4002D), sp_pit_n_charge 335 / 528: only the transient plays; the id is
    // the one Pit's own SpecialNFireS plays on that tick)
    OP_WEAPON_SE = 0x5FC8FA49u,
    OP_STEP = 0x01A5A27Cu,      // unk_01A5A27C(id, id): the walk/run cycle's footsteps, left / right
    OP_INHIBIT = 0x687F9320u,   // unk_687F9320(id, frames): after RunBrake's sound, as Ultimate's SET_PLAY_INHIVIT
    // a sound (a sequence) the fighter's damage cuts short, as Ultimate's PLAY_DAMAGESTOP and
    // PLAY_SEQUENCE_DAMAGESTOP: the smash attacks' and taunts' voices (Wii Fit Trainer's, Mario's ...). The
    // cut isn't reproduced (the next voice or the status's stop ends it): claim sm4sh.audio.damagestop
    OP_PLAY_DAMAGESTOP = 0x3A1C50C4u, OP_PLAY_SEQUENCE_DAMAGESTOP = 0x40639C05u,
    OP_COSTUME_SET = 0x5121D3C3u,   // unk_5121D3C3(k, 0, 1): a test (sm4sh_sound_script_op)
    OP_IS_RANDOM = 0xCD0D7079u,     // IS_RANDOM(n), a test
    // unk_A0FA2515(id, 0, 0): a test, always followed by True() and a play (of that id, or a sibling): read as "the owner's sound `id` isn't
    // playing", so a looping motion's pass doesn't start its loop again (Kirby's inhale loop, SpecialNLoop; Bowser's Whirling Fortress spin,
    // SpecialHi / SpecialAirHi; Pit's). Claim sm4sh.audio.se-unique-test
    OP_SE_UNIQUE_TEST = 0xA0FA2515u,
    // the conditions (sm4sh_script.h: SM4SH_SOP_IF, a1 = where to go when the test fails)
    OP_TRUE = 0xA5BD4F32u, OP_FALSE = 0x870CF021u, OP_IS_BOOL = 0x47810508u, OP_IS_NOT_BOOL = 0xC31DF569u,
};

// SOP_GAME args: [0] the opcode, [1] the branch target, then the command's parameters.
static u32 param(const u32 *a, u32 n, u32 k) { return 2 + k < n ? a[2 + k] : 0; }

// Whose sequences an id of e's names: a fighter's own, a weapon's owner's (the weapon's sound script plays the owner's soundseq).
static u32 sound_kind(World *w, const Entity *e)
{
    if (e->kind == SM_KIND_FIGHTER) return (u32)sm4sh_char(w, e)->base.kind;
    const CharData *cd = world_char(w, sm4sh_cwext(e)->chr);
    return cd ? (u32)cd->kind : 0xFFFFFFFFu;
}

static void emit_se(World *w, Entity *e, u32 id, u32 flags, u32 alt)
{
    // the fighter's kind: a sequence id names one of its own .sqb's
    u32 ev[4] = { id, flags, alt, sound_kind(w, e) };
    sim_emit(w, e, S4_EV_SE, ev, 4);
}

static void emit_stop(World *w, Entity *e, u32 id, u32 flags)
{
    u32 ev[2] = { id, flags };
    sim_emit(w, e, S4_EV_SE_STOP, ev, 2);
}

// Every sound the owner holds (the results sandbox's taunt cancel).
void sm4sh_sound_stop_all(World *w, Entity *e) { emit_stop(w, e, 0, S4STOP_ALL); }

// A sound the game's own code plays or stops (no script, no MSC call of it: Charizard's Flamethrower tone, Wario's bike's start).
void sm4sh_sound_play(World *w, Entity *e, u32 id, u32 flags, u32 alt) { emit_se(w, e, id, flags, alt); }
void sm4sh_sound_stop(World *w, Entity *e, u32 id) { emit_stop(w, e, id, 0); }

bool sm4sh_sound_msc(World *w, Entity *e, u32 kind, u32 sel, const u32 *a, u32 n, u32 *ret)
{
    u32 id = n >= 2 ? a[1] : 0;
    switch (sel) {
    case 0x2710: case 0x2716: case 0x2717: {
        // (no S4SE_F_* flag: the request's other arguments, (1, 1, 1) in every 0x2710 sample, are not read)
        u32 ev[4] = { id, sel == 0x2717 ? S4SE_F_SLOT : 0, 0, kind };
        if (n >= 2) sim_emit(w, e, S4_EV_SE, ev, 4);
        // 0x2710 answers a handle that the status keeps for its 0x2715 (the game's are small counters: Ness's PK Thunder 0x2710 0x1C0056
        // -> 0xC, then 0x2715 0xC as the bolt ends; claim sm4sh.audio.msc-handle). Answered here as the id itself: the stop finds the
        // sound by it, no handle table in the sim's state
        if ((sel == 0x2710 || sel == 0x2717) && ret) *ret = id;
        return true;
    }
    case 0x2714: case 0x2715: case 0x2718:
        // (0x2718 with no id ends the 0x2717 sound: Roy's Flare Blade charge 0x2717 0xC230044 at 401, 0x2718 () at 430 as it ends;
        // Bowser's Fire Breath loop ends so as its end motion starts; 0x2715 stops Dedede's Jet Hammer charge loop 0x6002E, kept in his work
        // int 0x11000006, when script_2476 ends the charge)
        if (n >= 2 && id) emit_stop(w, e, id, 0);
        else if (n == 1 && sel == 0x2718) emit_stop(w, e, 0, S4STOP_SLOT);
        return true;
    default:
        return false;
    }
}

static bool sound_call(World *w, Entity *e, u32 opcode, const u32 *a, u32 n, u32 extra)
{
    u32 p0 = param(a, n, 0), p1 = param(a, n, 1);
    switch (opcode) {
    case OP_SOUND_EFFECT: emit_se(w, e, p0, extra | 1u << 4, 0); return true;
    case OP_SOUND_EFFECT2: emit_se(w, e, p0, extra | 2u << 4, 0); return true;
    case OP_SOUND_EFFECT3: emit_se(w, e, p0, extra | 3u << 4, 0); return true;
    case OP_SOUND_EFFECT4: emit_se(w, e, p0, extra | 4u << 4, 0); return true;
    case OP_WEAPON_SE:
        if (e->kind == SM_KIND_FIGHTER) emit_se(w, e, p0, extra | S4SE_F_WEAPON, 0);
        return true;
    case OP_TRANSIENT_SE: emit_se(w, e, p0, extra | S4SE_F_TRANSIENT, 0); return true;
    case OP_PLAY_SE_NO_3D: emit_se(w, e, p0, extra | S4SE_F_NO3D, 0); return true;
    case OP_PLAY_SE_REMAIN: emit_se(w, e, p0, extra | S4SE_F_REMAIN, 0); return true;
    case OP_LOW_VOICE_CLIP: emit_se(w, e, p0, extra, 0); return true;   // a sequence id (0x800000NN)
    case OP_PLAY_DAMAGESTOP:
    case OP_PLAY_SEQUENCE_DAMAGESTOP: emit_se(w, e, p0, extra, 0); return true;
    case OP_PLAY_FLY_VOICE: emit_se(w, e, p0, extra, p1); return true;  // the first plays (claim sm4sh.audio.fly-voice)
    case OP_STEP:
        // the first id whichever way the fighter faces (not flipped as Ultimate's PLAY_STEP_FLIPPABLE: movement_rockman 466, 477, 885
        // facing left play the first; claim sm4sh.audio.step-op)
        (void)p1;
        emit_se(w, e, p0, extra | S4SE_F_STEP, 0);
        return true;
    case OP_STOP_SOUND_EFFECT: emit_stop(w, e, p0, 0); return true;
    case OP_STOP_SE_STATUS: emit_stop(w, e, 0, S4STOP_STATUS); return true;
    case OP_STOP_SE_ALL: emit_stop(w, e, 0, S4STOP_ALL); return true;
    case OP_INHIBIT: {
        u32 ev[2] = { p0, p1 };
        sim_emit(w, e, S4_EV_SE_INHIBIT, ev, 2);
        return true;
    }
    default: return false;
    }
}

// A play the unique test guards (Sound_Effect* / Transient_SE): S4SE_F_UNIQUE, the tested id in args[2]. False for another command.
static bool unique_call(World *w, Entity *e, u32 opcode, const u32 *a, u32 n, u32 tested)
{
    u32 p0 = param(a, n, 0), f = S4SE_F_UNIQUE;
    switch (opcode) {
    case OP_SOUND_EFFECT: f |= 1u << 4; break;
    case OP_SOUND_EFFECT2: f |= 2u << 4; break;
    case OP_SOUND_EFFECT3: f |= 3u << 4; break;
    case OP_SOUND_EFFECT4: f |= 4u << 4; break;
    case OP_TRANSIENT_SE: f |= S4SE_F_TRANSIENT; break;
    default: return false;
    }
    emit_se(w, e, p0, f, tested);
    return true;
}

u32 sm4sh_sound_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    return sm4sh_sound_thread_op(w, e, &e->scripts[SM4SH_SOUND_THREAD], op, args, nargs, false);
}

// The same on another thread th; prop: a prop article's sound script on the article thread (Bowser Jr.'s kart, claim sm4sh.koopajr.kart-sound):
// its tests read the article's own work, which the sim doesn't keep (false), and its Transient_SE ends with the article's motion, not the
// fighter's: the kart's driving loop 0x8630038 starts with SpecialSStart and plays through SpecialS until the kart's next script stops it by
// id (fx_sp_koopajr_s_dash 380 .. 490), so it goes out without S4SE_F_TRANSIENT (the special's end still stops its loops)
u32 sm4sh_sound_thread_op(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs, bool prop)
{
    u32 opcode = nargs > 0 ? args[0] : 0;
    u32 target = nargs > 1 ? args[1] : SM4SH_NO_TARGET;
    if (e->kind != SM_KIND_FIGHTER && !sm4sh_is_weapon(e)) return SM_SOP_NEXT;
    // The condition the next True / False reads, kept in the thread's first local (bit 0): the tests read the
    // state as the game scripts' do (sm4sh_acmd_peek, read-only: the work flags and values, the facing; claim
    // sm4sh.audio.sound-tests), a test whose meaning isn't known (the unnamed ones, Bayonetta's costume int) false; IS_RANDOM(n) one in
    // n (below); and unk_5121D3C3(k, 0, 1), which Bayonetta's sound scripts ask with k = 0 then 1
    // before the same sounds with each costume set's voice sequences: taken as "the costume's sound set is k",
    // true for set 0 (the sim doesn't know the costume; the presentation plays the costume's own voice bank:
    // claim sm4sh.audio.costume-test)
    if (op == SM4SH_SOP_TEST && opcode == OP_IS_RANDOM) {
        // IS_RANDOM(n): one in n (claim sm4sh.audio.sound-is-random). 80 sound scripts gate a voice on it, IS_RANDOM(2) before most fighters'
        // double-jump and ledge-catch voices (Yoshi's JumpAerialFront / Back: snd_vc_Yoshi_Jump02, which the game said on snd_yoshi_jump2's
        // double jump and ours never did). The game draws its own RNG, which nothing here keeps; ours is a hash of the tick, the entity and n,
        // so a replay or a peer plays the same voices and the sim's state does not change (Ultimate's rule: ult_sound.c)
        const u32 k = param(args, nargs, 0);
        u32 h = (u32)w->tick * 0x9E3779B1u ^ ((u32)(e - w->entities) + 1u) * 0x85EBCA77u ^ k * 0xC2B2AE3Du ^ 0x5D1u;
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
        th->local[0] = k > 0 && (h >> 8) % k == 0u ? 1u : 0u;
    } else if (op == SM4SH_SOP_TEST) {
        bool known = false;
        th->local[0] = !prop && sm4sh_acmd_peek(w, e, args, nargs, &known) ? 1u : 0u;
    }
    if (op == SM4SH_SOP_OTHER && opcode == OP_COSTUME_SET) th->local[0] = param(args, nargs, 0) == 0;
    // (the unique test: true here, its id kept in local 1 and bit 1 of local 0 set, so the play after it goes out with S4SE_F_UNIQUE: the
    // presentation, which knows what sounds, drops it while the owner's sound of that id plays)
    if (op == SM4SH_SOP_OTHER && opcode == OP_SE_UNIQUE_TEST) th->local[0] = 3u, th->local[1] = param(args, nargs, 0);
    if (op == SM4SH_SOP_IF) {
        // True passes on true, False on false, Is_Bool(b) when it equals b, Is_Not_Bool(b) when it doesn't
        // (SALT's CMD_INFO); the condition as above
        bool cond = (th->local[0] & 1) != 0;
        bool pass = false;
        if (opcode == OP_TRUE) pass = cond;
        if (opcode == OP_FALSE) pass = !cond;
        else if (opcode == OP_IS_BOOL) pass = param(args, nargs, 1) == 0;
        else if (opcode == OP_IS_NOT_BOOL) pass = param(args, nargs, 1) != 0;
        return pass || target == SM4SH_NO_TARGET ? SM_SOP_NEXT : target;
    }
    if ((op == SM4SH_SOP_COSMETIC || op == SM4SH_SOP_OTHER) && opcode != OP_SE_UNIQUE_TEST) {
        if (th->local[0] & 2u) {
            // the play the unique test guards
            th->local[0] &= ~2u;
            if (unique_call(w, e, opcode, args, nargs, th->local[1])) return SM_SOP_NEXT;
        }
        if (prop && opcode == OP_TRANSIENT_SE) emit_se(w, e, param(args, nargs, 0), 0, 0);
        else sound_call(w, e, opcode, args, nargs, 0);
    }
    return SM_SOP_NEXT;   // everything else: skipped
}

bool sm4sh_sound_game_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    if ((op != SM4SH_SOP_COSMETIC && op != SM4SH_SOP_OTHER) || e->kind != SM_KIND_FIGHTER || nargs < 1) return false;
    return sound_call(w, e, args[0], args, nargs, S4SE_F_GAME);
}

void sm4sh_sound_weapon_se(World *w, Entity *e, u32 id) { emit_se(w, e, id, S4SE_F_WEAPON, 0); }

void sm4sh_sound_weapon_gone(World *w, Entity *e)
{
    emit_stop(w, e, 0, S4STOP_LOOPS);
}

void sm4sh_sound_motion(World *w, Entity *e)
{
    if (e->kind == SM_KIND_FIGHTER || sm4sh_is_weapon(e)) emit_stop(w, e, 0, S4STOP_TRANSIENT);
}

void sm4sh_sound_status(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    emit_stop(w, e, 0, S4STOP_STATUS);
    const Sm4shExt *x = sm4sh_cext(e);
    // A special's chain of statuses (SpecialN, 0x152, and up: the specials and the fighter's own) left for a common one: the fighter's loops
    // end (claim sm4sh.audio.special-end-loops, Ultimate's ult.audio.special-end-loops). The game's scripts and status code don't stop every
    // loop they start: Olimar's Winged Pikmin plays snd_se_Pikmin_Special_H06 (a loop) from its sound script and nothing stops it by id;
    // Cloud's Limit Charge's held loop (0x2717) has no 0x2718 when a shield or a jump cancels the charge. Inside the chain loops play on
    // (Olimar's flap loop H02, played by 0x2710 at the flight's status and stopped by its id as it ends).
    s32 first = sm4sh_char(w, e)->msc_first > 0 ? sm4sh_char(w, e)->msc_first : 0x152;
    if (x->prev_status >= first && x->status >= 0 && x->status < first) emit_stop(w, e, 0, S4STOP_SPECIAL_END);
    // a clank (ReboundStop entered): the common bank's snd_se_common_Sousatu, which the game's code plays
    // (claim sm4sh.audio.clank-se); each of the two plays it
    // (a clank with another game's hitbox: the boundary plays its one sound, crossgame.md §2.13)
    if (x->status == S4ST_REBOUND_STOP && x->prev_status != S4ST_REBOUND_STOP && !xg_clank_muted(w, e)) {
        u32 ev[1] = { S4_COMMON_CLANK };
        sim_emit(w, e, S4_EV_COMMON_SE, ev, 1);
    }
}

void sm4sh_sound_ko_voice(World *w, Entity *e, u32 n)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    u32 ev[3] = { S4_COMMON_KO_VOICE, n, sound_kind(w, e) };
    sim_emit(w, e, S4_EV_COMMON_SE, ev, 3);
}

void sm4sh_sound_hitbox(Hitbox *hb, s32 level, s32 type) { hb->sound = (u32)(level & 0xFF) | (u32)(type & 0xFF) << 8; }

void sm4sh_sound_hit(World *w, Entity *victim, const Entity *atk, const Hitbox *hb)
{
    if (!victim || !hb) return;
    // a box of sound type 0 plays no hit sound (Pit's orbitars' pushing boxes on Fox: sp_pit_lw_hit 353 .. 428, the game's sound module gets no
    // call; as another game's hit of no type, sm4sh_hit.c xg_play_hit; claim sm4sh.audio.hit-se)
    if (!((hb->sound >> 8) & 0xFF)) return;
    u32 ev[4] = { (hb->sound >> 8) & 0xFF, hb->sound & 0xFF, (u32)(atk ? entity_index(w, atk) : -1), 0 };
    sim_emit(w, victim, S4_EV_HIT_SE, ev, 4);
    // a flame (element 5) or electric (3) box's hit plays its element's damage tone too, at the same level, from the same game routine
    // right after the hit sound (sp_koopa_n_breath 424: fire_s then fire_s_Damage; sp_samus_n_fire 394: kick_hit_s then Elec_s_Damage;
    // claim sm4sh.audio.element-damage-sound)
    if (hb->element == 5 || hb->element == 3) {
        ev[0] = S4_HIT_SE_ELEMENT | hb->element;
        sim_emit(w, victim, S4_EV_HIT_SE, ev, 4);
    }
}
