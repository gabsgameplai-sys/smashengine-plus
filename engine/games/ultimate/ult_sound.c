// ult_sound.c — Ultimate's sounds as cosmetic events (see ult_sound.h).
//
// Everything here only emits (sim_emit): no RNG, nothing read back, so the traces don't change with it (the one state, the blowaway's
// played-once byte, only gates a sound: ult_sound_blowaway).
#include "ult_sound.h"

#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_article_simple.h"
#include "ult_audit.h"
#include "ult_ft_tantan_art.h"
#include "ult_game.h"
#include "ult_sound_native.h"
#include "ult_status.h"
#include "ult_work.h"

u32 ult_lua_cval(const char *name, bool *ok);   // (ult_lua_int.h: a lua_const by name)

// The sound calls by the CRC-32 of their name (ult_acmd.h's SOP_GAME a1; the macros the extracted
// sound scripts use, research/survey/audio.md §1: PLAY_SE 29,680 calls, STOP_SE 4,408, ...).
enum {
    C_PLAY_SE = 0x0A206A44u,               // macros::PLAY_SE
    C_PLAY_SE_NO_3D = 0x607A3188u,         // macros::PLAY_SE_NO_3D
    C_PLAY_SE_NO_3D_AUTO = 0x0C83DB82u,    // macros::PLAY_SE_NO_3D_FORCE_AUTO_PITCH
    C_PLAY_SEQUENCE = 0x67219628u,         // macros::PLAY_SEQUENCE
    C_PLAY_SEQUENCE_STOP = 0x1D1AE1ECu,    // macros::PLAY_SEQUENCE_DAMAGESTOP
    C_PLAY_STATUS = 0x25103D65u,           // macros::PLAY_STATUS
    C_PLAY_SE_REMAIN = 0x860A751Fu,        // macros::PLAY_SE_REMAIN
    C_PLAY_LANDING_SE = 0x94A21893u,       // macros::PLAY_LANDING_SE
    C_PLAY_DOWN_SE = 0xFFB2DF6Fu,          // macros::PLAY_DOWN_SE
    C_REG_LANDING_SE = 0xD15EDE83u,        // macros::REG_LANDING_SE (played at the landing: ult_sound_landing)
    C_PLAY_STEP = 0x832A396Bu,             // macros::PLAY_STEP
    C_PLAY_STEP_FLIPPABLE = 0xED303B15u,   // macros::PLAY_STEP_FLIPPABLE
    C_PLAY_FLY_VOICE = 0x4E3B0A8Du,        // macros::PLAY_FLY_VOICE
    C_PLAY_DAMAGESTOP = 0x4E9CB6DDu,       // macros::PLAY_DAMAGESTOP
    C_STOP_SE = 0x167501C4u,               // macros::STOP_SE
    C_STOP_SE_ARG2 = 0xA06E19ADu,          // macros::STOP_SE_arg2
    C_SET_PLAY_INHIVIT = 0x0C60BB06u,      // macros::SET_PLAY_INHIVIT
    C_SOUND_CMD = 0x74463629u,             // sound!(agent, MA_MSC_CMD_SOUND_*)
    // a weapon specializer's play on its owner: Arsene's entry / leave sound scripts call WeaponSpecializer_JackDoyle::play_se_jack(label), which the game
    // logs as Joker's play_se (vc_jack_doyle_call01 / 02, back01 / 02: sp_jack_arsene_appear 217, _end 1961, port 0; claim ult.audio.specializer-owner-se, PB-E3-JK)
    C_PLAY_SE_OWNER_JACK = 0x7981A88Eu,    // WeaponSpecializer_JackDoyle::play_se_jack
};
#define MA_MSC_CMD_SOUND_STOP_SE_STATUS 0x2718u          // lua_const.rs
#define MA_MSC_CMD_SOUND_STOP_SE_STATUS_NAME 0x2BAAC266u // its name's CRC-32 (ULT_ARG_CONSTNAME)

// SOP_GAME args after the op: [0] name CRC, [1] branch target, [2] flags, then (tag << 24 | high byte,
// low word) pairs (ult_acmd.h).
static u32 npairs(u32 nargs) { return nargs > 3 ? (nargs - 3) / 2 : 0; }
static u32 tag_of(const u32 *a, u32 nargs, u32 k) { return 3 + 2 * k + 1 < nargs ? a[3 + 2 * k] >> 24 : ULT_ARG_NONE; }
static u32 lo_of(const u32 *a, u32 nargs, u32 k) { return 3 + 2 * k + 1 < nargs ? a[3 + 2 * k + 1] : 0; }
static u32 hi_of(const u32 *a, u32 nargs, u32 k) { return 3 + 2 * k < nargs ? a[3 + 2 * k] & 0xFF : 0; }

// The n-th hash40 argument (0-based), false if there isn't one.
static bool hash_arg(const u32 *a, u32 nargs, u32 n, u32 *lo, u32 *hi)
{
    for (u32 k = 0; k < npairs(nargs); k++) {
        if (tag_of(a, nargs, k) != ULT_ARG_HASH40) continue;
        if (n--) continue;
        *lo = lo_of(a, nargs, k);
        *hi = hi_of(a, nargs, k);
        return true;
    }
    return false;
}

// The first integer-like argument after the labels (SET_PLAY_INHIVIT's frames).
static s32 int_arg(const u32 *a, u32 nargs)
{
    for (u32 k = 0; k < npairs(nargs); k++) {
        u32 t = tag_of(a, nargs, k);
        if (t == ULT_ARG_INT || t == ULT_ARG_CONST) return (s32)lo_of(a, nargs, k);
        if (t == ULT_ARG_FLOAT) {
            u32 bits = lo_of(a, nargs, k);
            f32 f;
            memcpy(&f, &bits, 4);
            return (s32)f;
        }
    }
    return 0;
}

static void emit_se(World *w, Entity *e, u32 lo, u32 hi, u32 flags, u32 alo, u32 ahi)
{
    u32 ev[USE_NARGS] = { lo, hi, flags, alo, ahi };
    sim_emit(w, e, ULT_EV_SE, ev, USE_NARGS);
}

static void emit_stop(World *w, Entity *e, u32 lo, u32 hi, u32 flags)
{
    u32 ev[3] = { lo, hi, flags };
    sim_emit(w, e, ULT_EV_SE_STOP, ev, 3);
}

void ult_sound_stop_all(World *w, Entity *e) { emit_stop(w, e, 0, 0, 0); }

// One sound call; false if `name` isn't one.
static bool sound_call(World *w, Entity *e, u32 name, const u32 *a, u32 n, u32 extra)
{
    u32 lo = 0, hi = 0, lo2 = 0, hi2 = 0;
    switch (name) {
    case C_PLAY_SE:
    case C_PLAY_DAMAGESTOP:
    case C_PLAY_SE_NO_3D:
    case C_PLAY_SE_NO_3D_AUTO:
    case C_PLAY_STATUS:
    case C_PLAY_SE_REMAIN:
    case C_PLAY_LANDING_SE:
    case C_PLAY_DOWN_SE:
    case C_PLAY_STEP:
    case C_PLAY_SEQUENCE:
    case C_PLAY_SEQUENCE_STOP: {
        if (!hash_arg(a, n, 0, &lo, &hi)) return true;
        u32 f = extra;
        if (name == C_PLAY_SE_NO_3D || name == C_PLAY_SE_NO_3D_AUTO) f |= USE_F_NO3D;
        if (name == C_PLAY_STATUS) f |= USE_F_STATUS;
        if (name == C_PLAY_SE_REMAIN) f |= USE_F_REMAIN;
        if (name == C_PLAY_LANDING_SE || name == C_PLAY_DOWN_SE) f |= USE_F_LANDING;
        if (name == C_PLAY_STEP) f |= USE_F_STEP;
        if (name == C_PLAY_SEQUENCE || name == C_PLAY_SEQUENCE_STOP) f |= USE_F_SEQUENCE;
        emit_se(w, e, lo, hi, f, 0, 0);
        return true;
    }
    case C_PLAY_SE_OWNER_JACK: {
        if (!hash_arg(a, n, 0, &lo, &hi)) return true;
        Entity *o = e->kind == SM_KIND_ARTICLE ? world_entity(w, e->art.spawner) : NULL;
        emit_se(w, o ? o : e, lo, hi, extra, 0, 0);
        return true;
    }
    case C_PLAY_STEP_FLIPPABLE:
        // (self, label, flipped label): the second when the fighter faces right, the first facing left (the game's sound log of Zelda's runs:
        // se_zelda_step_right_l from (right, left) facing left; claim ult.audio.step-flippable-facing, PB-E-SHZ)
        if (!hash_arg(a, n, 0, &lo, &hi)) return true;
        if (e->posture.facing > 0 && hash_arg(a, n, 1, &lo2, &hi2)) lo = lo2, hi = hi2;
        emit_se(w, e, lo, hi, extra | USE_F_STEP, 0, 0);
        return true;
    case C_PLAY_FLY_VOICE:
        // (self, sequence, sequence): the first plays; the second is kept for the presentation (claim
        // ult.audio.fly-voice)
        if (!hash_arg(a, n, 0, &lo, &hi)) return true;
        hash_arg(a, n, 1, &lo2, &hi2);
        emit_se(w, e, lo, hi, extra | USE_F_SEQUENCE | USE_F_FLY, lo2, hi2);
        return true;
    case C_STOP_SE:
    case C_STOP_SE_ARG2:
        if (hash_arg(a, n, 0, &lo, &hi) && (lo || hi)) emit_stop(w, e, lo, hi, 0);
        return true;
    case C_REG_LANDING_SE:
        // registers the label for the landing; nothing plays now. A fighter's plays as it lands (ult_sound_landing reads the registration off the motion's
        // sound script); a weapon's (Mario's fireball, Dr. Mario's capsule) is the bounce sound ult_sound_native.c plays on each bounce
        return true;
    case C_SET_PLAY_INHIVIT: {
        if (!hash_arg(a, n, 0, &lo, &hi)) return true;
        u32 ev[3] = { lo, hi, (u32)int_arg(a, n) };
        sim_emit(w, e, ULT_EV_SE_INHIBIT, ev, 3);
        return true;
    }
    case C_SOUND_CMD:
        // sound!(agent, MA_MSC_CMD_SOUND_STOP_SE_STATUS): the status's sounds end now
        for (u32 k = 0; k < npairs(n); k++) {
            u32 t = tag_of(a, n, k), v = lo_of(a, n, k);
            if ((t == ULT_ARG_CONST && v == MA_MSC_CMD_SOUND_STOP_SE_STATUS) ||
                (t == ULT_ARG_CONSTNAME && v == MA_MSC_CMD_SOUND_STOP_SE_STATUS_NAME))
                emit_stop(w, e, 0, 0, USTOP_STATUS);
        }
        return true;
    default:
        return false;
    }
}

// A condition in a sound script. The thread reads no state (the flags and randoms it asks about read as
// 0 / false): cond = [!] 0 [op rhs]. ult_acmd.h: a3 flags bit 0 negated, bits 8..15 the compare, the
// right-hand side after the call's arguments.
static bool cond_value(const u32 *a, u32 n)
{
    u32 fl = n > 2 ? a[2] : 0, cmp = (fl >> 8) & 0xFF;
    bool neg = (fl & 1) != 0;
    if (!cmp) return neg;   // !0
    u32 k = npairs(n);
    f32 rhs = 0.0F;
    if (k) {
        u32 t = tag_of(a, n, k - 1), v = lo_of(a, n, k - 1);
        if (t == ULT_ARG_FLOAT) memcpy(&rhs, &v, 4);
        else rhs = (f32)(s32)v;
    }
    switch (cmp) {
    case ULT_CMP_EQ: return 0.0F == rhs;
    case ULT_CMP_NE: return 0.0F != rhs;
    case ULT_CMP_LT: return 0.0F < rhs;
    case ULT_CMP_LE: return 0.0F <= rhs;
    case ULT_CMP_GT: return 0.0F > rhs;
    case ULT_CMP_GE: return 0.0F >= rhs;
    default: return false;
    }
}

// A weapon's sound script op (its sound thread, ult_sound_weapon). Its conditions read the weapon's own work (WorkModule on a weapon): the weapon work-value table
// (ult_wpn_work, ult_lua_wpn.c: an interpreted weapon's work, a hand port's fields that keep the same values, e.g. Samus's charge shot's FLOAT_CHARGE = its charge
// ratio, which picks se_samus_special_n02 .. n05 at <= 0.25 / 0.625 / 0.875 in sound_shoot); an id the weapon keeps nothing for reads 0. Everything else is as for a
// fighter's sound thread: it only emits.
// (PB-E5-RYU: a hand port also answers the ids ult_article_hand_work names, e.g. Ryu's command-Hadoken flag.)
static u32 weapon_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    u32 name = nargs > 0 ? args[0] : 0;
    u32 target = nargs > 1 ? args[1] : ULT_NO_TARGET;
    static u32 k_if, k_gf, k_gi, k_gi64;
    if (!k_if) k_if = ult_crc32("WorkModule::is_flag", 19), k_gf = ult_crc32("WorkModule::get_float", 21), k_gi = ult_crc32("WorkModule::get_int", 19), k_gi64 = ult_crc32("WorkModule::get_int64", 21);
    if (op == ULT_SOP_IF && (name == k_if || name == k_gf || name == k_gi || name == k_gi64) && nargs >= 3) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = tag_of(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, np = npairs(nargs);
        u32 v = 0;
        if (!ult_wpn_work(w, e, lo_of(args, nargs, k0), &v) && !ult_article_hand_work(e, lo_of(args, nargs, k0), &v)) v = 0;
        f32 lhs = 0.0F, rhs = 0.0F;
        if (name == k_gf) memcpy(&lhs, &v, 4);
        else lhs = (f32)(s32)v;
        if (cmp && np >= 2 + k0) {
            u32 t = tag_of(args, nargs, np - 1), rv = lo_of(args, nargs, np - 1);
            if (t == ULT_ARG_FLOAT) memcpy(&rhs, &rv, 4);
            else rhs = (f32)(s32)rv;
        }
        bool tv = cmp == ULT_CMP_EQ ? lhs == rhs : cmp == ULT_CMP_NE ? lhs != rhs : cmp == ULT_CMP_LT ? lhs < rhs : cmp == ULT_CMP_LE ? lhs <= rhs :
                  cmp == ULT_CMP_GT ? lhs > rhs : cmp == ULT_CMP_GE ? lhs >= rhs : lhs != 0.0F;
        if (flags & 1) tv = !tv;
        return tv || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    }
    if (op == ULT_SOP_IF) return cond_value(args, nargs) || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    if ((op == ULT_SOP_COSMETIC || op == ULT_SOP_OTHER) && !sound_call(w, e, name, args, nargs, 0) && g_ult_audit) {
        const char *f, *nm = ult_acmd_names() ? ult_label(ult_acmd_names(), name) : NULL;
        u64 ctx;
        ult_audit_who(w, e, false, &f, &ctx);
        ult_audit_note(UA_SOUND, UA_UNBOUND, f, ctx, nm ? nm : "?", 0, "acmd:wsound");
    }
    return SM_SOP_NEXT;
}

// A weapon's own sound script (claim ult.audio.weapon-sound-scripts): the sound_* script its motion list names for its motion (ult_match.c load_art_effects), run on
// the weapon's sound thread on its motion's clock, as a fighter's is: started when the motion changes (its frame-0 commands on that tick), stepped by the frames the
// motion advanced since the last run (none in a hit stop), a frame that went back counted as the motion's wrap. A weapon made this tick (pending) starts on the next,
// as its effect script does (ult_vfx.c derive_art_scripts). It only emits: the thread and the fields it keeps (UltArticle.snd_*) are read by nothing else.
// The clock: a weapon's frame(N) plays N ticks after its motion starts (the translator's frame(N) waits for frame N - 1, the fighters' count), so the thread is
// given the weapon's frame less one: frame(0) and the commands before any wait on the start tick, frame(1) a tick later as wait(1) (the game's logs: Simon's axe
// N02, Greninja's shuriken N02, Sephiroth's fire and flares, the Phantom's L10, Arsene's exit02 were all a tick early by the fighters' count; frame-0 ones on time).
void ult_sound_weapon(World *w, Entity *e)
{
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE) return;
    UltArticle *a = ult_art(e);
    if (a->pending || a->snd_tick == w->tick + 1) return;
    a->snd_tick = w->tick + 1;
    ScriptThread *th = &e->scripts[ULT_SOUND_THREAD];
    // R7-U-HITFX (claim ult.r6.shizue-pot): Isabelle's pot breaking on the floor plays its STAY sound script's se_shizue_attackdash_03 (0x1781009bcb), not
    // sound_burst's _02, though its effects are effect_burst's (the game's logs of sp_shizue_r6_sling_pot 661). Which the BURST status picks is not read;
    // the floor break is the only BURST the port makes.
    u64 smot = a->motion;
    if (e->art.kind == ULT_WK_SHIZUE_POT && a->motion == ult_hash40("burst")) smot = ult_hash40("stay");
    // PT1230b ULT-MINMIN (claim ult.tantan.fist-back-sound): Min Min's fist keeps its motion (attack_long / attack_short) through BACK, and the game plays
    // sound_backlong / sound_backshort as it turns (se_tantan_attack0N_long_pull on the record of the turn: the sound logs of sp_tantan_side 362 / 506 and
    // sp_tantan_w48c_air1 600 / 1200 / 1608); which call picks that script is not read, so the back motion's name stands in for the turn
    if (e->art.kind >= ULT_WK_TANTAN_PUNCH1 && e->art.kind <= ULT_WK_TANTAN_PUNCH3 && a->status == ULT_WS_TM_PUNCH_BACK) {
        if (a->motion == ult_hash40("attack_long")) smot = ult_hash40("back_long");
        else if (a->motion == ult_hash40("attack_short")) smot = ult_hash40("back_short");
    }
    if (a->snd_motion != smot) {
        memset(th, 0, sizeof *th);
        const char *module, *agent;
        const UltChar *c = ult_article_agent(w, e, &module, &agent) ? ult_char(w, e) : NULL;
        ScriptId sid = c ? ult_article_sound_script(c, ult_hash40(agent), smot) : 0;
        if (c && !sid && smot != a->motion) {   // (the back scripts by their names: sound_backlong / sound_backshort; no motion of the list names them)
            const u64 nm = ult_hash40(smot == ult_hash40("back_long") ? "sound_backlong" : "sound_backshort"), ag = ult_hash40(agent);
            for (u32 i = 0; i < c->nasnd && !sid; i++)
                if (c->asnd[i].agent == ag && c->asnd[i].name == nm) sid = c->asnd[i].script;
        }
        if (sid) {
            const f32 r = a->rate > 0.0F ? a->rate : 1.0F;
            const f32 f0 = smot != a->motion ? 1.0F : a->frame;   // (the turn's script starts at its own first frame)
            script_start(th, sid, r, f0, false);
            script_step(w, e, th, r, f0 - 1.0F);
        }
    } else if (th->script && a->frame != a->snd_frame && !a->frozen) {
        f32 step = a->frame - a->snd_frame;
        if (step < 0.0F) {   // (the motion wrapped)
            script_anim_wrapped(th);
            step = a->rate > 0.0F ? a->rate : 1.0F;
        }
        script_step(w, e, th, step, a->frame - 1.0F);
    }
    a->snd_motion = smot;
    a->snd_frame = a->frame;
}

u32 ult_sound_script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    u32 name = nargs > 0 ? args[0] : 0;
    u32 target = nargs > 1 ? args[1] : ULT_NO_TARGET;
    if (e->kind == SM_KIND_ARTICLE) return weapon_op(w, e, op, args, nargs);
    if (e->kind != SM_KIND_FIGHTER) return SM_SOP_NEXT;
    // if WorkModule::is_flag(self, flag) [== b]: the thread reads the fighter's work flags as the game thread does (claim ult.audio.sound-flags, round 31a: Samus' missile
    // script plays se_samus_special_s01 when FLAG_GENERATE_SUCCESS is set and s03 when not; the thread read every flag as false and played s03)
    if (op == ULT_SOP_IF && name == 0x89BCA1C5u /* WorkModule::is_flag */ && nargs >= 3) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = tag_of(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, np = npairs(nargs);
        bool fv = false, rhs = np >= 2 + k0 ? lo_of(args, nargs, np - 1) != 0 : false;
        (void)ult_wk_get_flag(ult_cext(e), lo_of(args, nargs, k0), &fv);
        // PB-E12-SAMUS (claim ult.samus.generate-success): FIGHTER_SAMUS_STATUS_SPECIAL_S_WORK_FLAG_GENERATE_SUCCESS (0x21000013) is set by lua2cpp_samus when the missile is made, which
        // it always is; the sim makes it on the sound thread's own tick, after this read (the game's status code runs first), so the flag is read as set. The missiles' sound scripts
        // (sound_specials1g / 2g and the air ones) play the failure cue se_samus_special_s03 without it: the game plays none for the homing missile and s01 for the super missile.
        // (Samus and Dark Samus only: the id is a status flag every fighter numbers its own way; Steve's is LANDING_FLAG_HIGH_PLACE, read as set his every
        // heavy landing played the fall-damage sound, 2026-12-08 playtest)
        if (!fv && lo_of(args, nargs, k0) == 0x21000013u && !strncmp(ult_char(w, e)->base.name, "samus", 5)) fv = true;
        // FIGHTER_INSTANCE_WORK_ID_FLAG_DISABLE_CAPTURE_PULLED_SE (0x200000BF): the capture_pulled sound scripts play se_common_cliff_catch at frame 3 unless it is
        // set; caught by Luigi's plunger the game plays none (his se_luigi_plunger_hit instead: sp_luigi_pt_grab_f 469 .. 472; a Samus grab plays it, sp_samus_pummel_throw_f
        // 406). Who sets it is not read: it is read here as set while an Ultimate Luigi holds the fighter (claim ult.luigi.plunger-sounds)
        if (!fv && lo_of(args, nargs, k0) == 0x200000BFu) {
            const s32 by = ult_cext(e)->captured_by;
            const Entity *g = by >= 0 && by < w->nentities ? &w->entities[by] : NULL;
            fv = g && g->game == SM_GAME_ULTIMATE && g->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, g)->base.name, "luigi");
        }
        bool t = cmp == ULT_CMP_EQ ? fv == rhs : cmp == ULT_CMP_NE ? fv != rhs : fv;
        if (flags & 1) t = !t;
        return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    }
    // if WorkModule::get_float / get_int(self, id) <cmp> constant: the thread reads the fighter's work values too (PB-E2-LU, claim ult.audio.sound-work-values: Lucario's
    // shot voice by SPECIAL_N's FLOAT_CHARGE_RATE <= 0.45 / <= 0.9, read as 0 it was always the short one)
    // (PB-E5-RYU, the same claim: get_int64 too, the form Ryu's / Ken's Focus Attack scripts test SPECIAL_LW_INT_SAVING_LV with: read as 0 the level 3 release played
    // se_ryu_special_l02 for the game's l04, sp_ryu_focus3 406)
    static u32 k_gf, k_gi, k_gi64;
    if (!k_gf) k_gf = ult_crc32("WorkModule::get_float", 21), k_gi = ult_crc32("WorkModule::get_int", 19), k_gi64 = ult_crc32("WorkModule::get_int64", 21);
    if (op == ULT_SOP_IF && (name == k_gf || name == k_gi || name == k_gi64) && nargs >= 3) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = tag_of(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, np = npairs(nargs);
        f32 lhs = 0.0F, rhs = 0.0F;
        if (name == k_gf) (void)ult_wk_get_float(ult_cext(e), lo_of(args, nargs, k0), &lhs);
        else {
            s32 iv = 0;
            (void)ult_wk_get_int(ult_cext(e), lo_of(args, nargs, k0), &iv);
            lhs = (f32)iv;
        }
        if (cmp && np >= 2 + k0) {
            u32 t = tag_of(args, nargs, np - 1), v = lo_of(args, nargs, np - 1);
            if (t == ULT_ARG_FLOAT) memcpy(&rhs, &v, 4);
            else rhs = (f32)(s32)v;
        }
        bool tv = cmp == ULT_CMP_EQ ? lhs == rhs : cmp == ULT_CMP_NE ? lhs != rhs : cmp == ULT_CMP_LT ? lhs < rhs : cmp == ULT_CMP_LE ? lhs <= rhs :
                  cmp == ULT_CMP_GT ? lhs > rhs : cmp == ULT_CMP_GE ? lhs >= rhs : lhs != 0.0F;
        if (flags & 1) tv = !tv;
        return tv || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    }
    // if get_value_int(self, SO_VAR_INT_HAVE_ITEM_KIND) == ITEM_KIND_*: the held item's kind (PB-E10-LINK, claim ult.audio.sound-have-item-kind: the Links' sound_speciallw
    // plays se_link_special_l01 at frame 22 only with the Remote Bomb in hand; read as 0 the pull was silent, sp_link_bomb 341). Any other key keeps the old reading.
    static u32 k_gv;
    if (!k_gv) k_gv = ult_crc32("get_value_int", 13);
    if (op == ULT_SOP_IF && name == k_gv && nargs >= 3) {
        bool ok = false;
        const u32 key = ult_lua_cval("SO_VAR_INT_HAVE_ITEM_KIND", &ok);
        const u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = tag_of(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, np = npairs(nargs);
        if (ok && np >= 2 + k0 && lo_of(args, nargs, k0) == key) {
            const Entity *it = ult_item_held(w, e);
            const f32 lhs = it ? (f32)it->art.kind : -1.0F;
            u32 t = tag_of(args, nargs, np - 1), v = lo_of(args, nargs, np - 1);
            f32 rhs = 0.0F;
            if (t == ULT_ARG_FLOAT) memcpy(&rhs, &v, 4);
            else rhs = (f32)(s32)v;
            bool tv = cmp == ULT_CMP_EQ ? lhs == rhs : cmp == ULT_CMP_NE ? lhs != rhs : cmp == ULT_CMP_LT ? lhs < rhs : cmp == ULT_CMP_LE ? lhs <= rhs :
                      cmp == ULT_CMP_GT ? lhs > rhs : cmp == ULT_CMP_GE ? lhs >= rhs : lhs != 0.0F;
            if (flags & 1) tv = !tv;
            return tv || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
        }
    }
    // if macros::IS_EXIST_ARTICLE(self, article) [== b] (PT-U-UI, claim ult.audio.sound-exist-article): the fighter's article is out, as the game thread reads it (ult_game.c).
    // Palutena's sound_specialn / _airn play seq_palutena_rnd_special_n (her Autoreticle voice) at frame 8 only with the reticle made: read as false, her neutral
    // special never spoke (2026-12-19 playtest, palutena-fox 1; the game's fx sweep plays the sequence)
    static u32 k_ex;
    if (!k_ex) k_ex = ult_crc32("macros::IS_EXIST_ARTICLE", 24);
    if (op == ULT_SOP_IF && name == k_ex && nargs >= 3) {
        const u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = tag_of(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, np = npairs(nargs);
        if (np >= 1 + k0) {
            const bool ex = ult_article_exists_or_made(w, e, (s32)lo_of(args, nargs, k0)), rhs = np >= 2 + k0 ? lo_of(args, nargs, np - 1) != 0 : true;
            bool t = cmp == ULT_CMP_EQ ? ex == rhs : cmp == ULT_CMP_NE ? ex != rhs : ex;
            if (flags & 1) t = !t;
            return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
        }
    }
    // if macros::IS_RANDOM(self, n) == true (claim ult.audio.sound-is-random): one in n. 131 sound scripts gate a voice or a sound on it, most of them the
    // fighters' sound_cliffcatch (se_common_cliff_catch, then two frames on the voice vc_<fighter>_cliffcatch for IS_RANDOM(2)): read as false, ours never
    // said any of them (the fx sweep's 50 ledge catches of the dummy: the game's Mario spoke on 29). The game draws its own RNG, which nothing here keeps;
    // ours is a hash of the tick, the fighter and the call, so a replay or a peer plays the same voices and the sim's state does not change.
    static u32 k_rnd;
    if (!k_rnd) k_rnd = ult_crc32("macros::IS_RANDOM", 17);
    if (op == ULT_SOP_IF && name == k_rnd && nargs >= 3) {
        const u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = tag_of(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, np = npairs(nargs);
        const s32 n = np >= 1 + k0 ? (s32)lo_of(args, nargs, k0) : 0;
        u32 h = (u32)w->tick * 0x9E3779B1u ^ ((u32)(e - w->entities) + 1u) * 0x85EBCA77u ^ (u32)n * 0xC2B2AE3Du ^ 0x5D1u;
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
        const bool rv = n > 0 && (h >> 8) % (u32)n == 0u, rhs = np >= 2 + k0 ? lo_of(args, nargs, np - 1) != 0 : true;
        bool t = cmp == ULT_CMP_EQ ? rv == rhs : cmp == ULT_CMP_NE ? rv != rhs : rv;
        if (flags & 1) t = !t;
        return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    }
    if (op == ULT_SOP_IF) return cond_value(args, nargs) || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    if ((op == ULT_SOP_COSMETIC || op == ULT_SOP_OTHER) && !sound_call(w, e, name, args, nargs, 0) && g_ult_audit) {   // (the missing-request audit, ult_audit.h)
        const char *f, *nm = ult_acmd_names() ? ult_label(ult_acmd_names(), name) : NULL;
        u64 ctx;
        ult_audit_who(w, e, false, &f, &ctx);
        ult_audit_note(UA_SOUND, UA_UNBOUND, f, ctx, nm ? nm : "?", 0, "acmd:sound");
    }
    return SM_SOP_NEXT;   // everything else (WorkModule writes, GET_VOICE_*): skipped
}

bool ult_sound_game_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    if (op != ULT_SOP_COSMETIC || e->kind != SM_KIND_FIGHTER || nargs < 1) return false;
    return sound_call(w, e, args[0], args, nargs, USE_F_GAME);
}

void ult_sound_status(World *w, Entity *e, s32 old_status, s32 new_status)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    emit_stop(w, e, 0, 0, USTOP_STATUS);
    // A special's chain of statuses (the specials and the fighter's own, UST_SPECIAL_N and up) left for a common one: the fighter's loops end (claim
    // ult.audio.special-end-loops). Olimar's Winged Pikmin starts its loops (se_pikmin_special_h06 in SPECIAL_HI's sound script, the flap loop h01 by the
    // status code) and nothing in the scripts or the status code stops them all; inside the chain loops play on (King K. Rool's propeller, stopped by the
    // status code at the landing; Ness's PSI Magnet hum, by its handle at the end).
    if (old_status >= UST_SPECIAL_N && new_status >= 0 && new_status < UST_SPECIAL_N) emit_stop(w, e, 0, 0, USTOP_LOOPS);
    // A clank (ReboundStop, entered from the attack a clank stopped): se_common_offset ("sousai"), which no
    // fighter script plays, the game's code does (claim ult.audio.clank-se). Each of the two plays it.
    // (a clank with another game's hitbox: the boundary plays its one sound, crossgame.md §2.13)
    if (new_status == UST_REBOUND_STOP && old_status != UST_REBOUND_STOP && !xg_clank_muted(w, e)) ult_sound_clank(w, e);
    ult_sound_native_status(w, e, old_status, new_status);   // (the shield's break)
}

// A fighter's landing (ult_set_situation, air to ground): the label its motion's sound script registered with REG_LANDING_SE plays now (Peach's, Daisy's and Luigi's
// special_air_s_end, Bowser's air fire breath, Meta Knight's, Kirby's copies: claim ult.audio.reg-landing-se). The registration is read off the current motion's
// sound script, the last REG_LANDING_SE its frame has passed (the sound thread itself has usually ended by the landing), so a motion change drops it and nothing
// is kept in the sim.
void ult_sound_landing(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    const UltExt *x = ult_cext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    const Script *s = m && m->sound ? world_script(w, m->sound) : NULL;
    if (!s || !s->words) return;
    u32 lo = 0, hi = 0;
    bool reg = false;
    f32 at = 0.0F;   // the motion frame the walk has reached (its frame(N) / wait(N); the is_excute guards are taken as passed)
    for (u32 i = 0; i < s->nwords;) {
        const u32 hdr = s->words[i], n = SM_SCRIPT_NARGS(hdr), op = SM_SCRIPT_OP(hdr);
        if (i + 1 + n > s->nwords) break;
        f32 f = 0.0F;
        if (n >= 1) memcpy(&f, &s->words[i + 1], 4);
        if (op == SOP_WAIT_ABS && f > at) at = f;
        else if (op == SOP_WAIT_REL) at += f;
        if (at > x->frame + 0.001F) break;   // (not reached yet)
        if (op == SOP_GAME && n >= 2 && s->words[i + 2] == C_REG_LANDING_SE) reg = hash_arg(s->words + i + 2, n - 1, 0, &lo, &hi) || reg;
        i += 1 + n;
    }
    if (reg) emit_se(w, e, lo, hi, USE_F_LANDING, 0, 0);
}

// The tumble's blowaway sound (claim ult.audio.blowaway-dist). The tumble's init (lua2cpp_common sub_DamageFlyCommon_init) picks the sound's size into
// STATUS_DAMAGE_WORK_INT_FLY_SE_KIND: LL for a hit that shows the KO effect (STATUS_DAMAGE_FLAG_DEAD_EFFECT), else L / M / S by the reaction against the
// common params damage_fly_se_threshold_l / _m. The fighter's frame code (main 13.0.2 @0x627440) adds each frame's move to STATUS_DAMAGE_WORK_FLOAT_FLY_DIST
// (nothing while stopped; ult_game.c keeps the sum) and plays se_common_blowaway_<size> (play_status_se) once the sum reaches damage_fly_se_dist_s / _m / _l
// (LL uses _s), then clears the kind. One play from entering the damage statuses to leaving them: a hit on a victim already tumbling restarts the
// status but plays none (claim ult.audio.blowaway-once). Called every frame after the sum. Unlike the rest of this file it keeps state (UltExt.fly_se_played).
// Luigi's plunger (WEAPON_KIND_LUIGI_PLUNGER; the sim makes no weapon, ult_hit.c luigi_plunger_box rides box 0 on it): its sounds as the game's logs play them, on Luigi
// (the game's are the weapon's own, port -1). se_luigi_plunger_shoot as the box appears (the weapon's SHOOT), se_luigi_plunger_hit_stage 32 .. 34
// frames on as it lies on the floor (sp_luigi_pt_grab_whiff 394 / 426, 472 / 505, 548 / 582), se_luigi_plunger_hit at a catch (ult_sound_luigi_catch; sp_luigi_pt_grab_f
// 469). Claim ult.luigi.plunger-sounds
void ult_sound_luigi_plunger(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, e)->base.name, "luigi")) return;
    const UltExt *x = ult_cext(e);
    const s32 st = x->status;
    if (st != UST_CATCH && st != UST_CATCH + 2 && st != UST_CATCH + 4) return;   // (CATCH, CATCH_DASH, CATCH_TURN)
    // (read before the status runs this frame: the frame before the box's first, models.c plunger_ground_tip's 13 / 15 / 16; the floor 32, 33 and 34 frames after the shot)
    const u32 s0 = st == UST_CATCH + 2 ? 14u : st == UST_CATCH + 4 ? 15u : 12u, fl = st == UST_CATCH + 2 ? 33u : st == UST_CATCH + 4 ? 34u : 32u;
    if (x->status_frame == s0) emit_se(w, e, 0x4f842287u, 0x16u, 0, 0, 0);
    if (x->status_frame == s0 + fl) emit_se(w, e, 0x581ff38eu, 0x1au, 0, 0, 0);
}

void ult_sound_luigi_catch(World *w, Entity *e) { emit_se(w, e, 0xe8951c83u, 0x14u, 0, 0, 0); }

void ult_sound_blowaway(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->kind != SM_KIND_FIGHTER) return;
    const s32 st = x->status;
    if (!(st >= UST_DAMAGE && st <= UST_DAMAGE_FLY_METEOR) && st != 0x149 && st != 0x14C) {   // (the frame code's damage statuses: 0x47 .. 0x4B, 0x149, 0x14C)
        x->fly_se_played = 0;
        return;
    }
    s32 kind = 0;
    f32 dist = 0.0F;
    if (x->fly_se_played || !ult_wk_get_int(x, 0x11000008u, &kind) || kind < 1 || kind > 4) return;
    (void)ult_wk_get_float(x, 0x1000008u, &dist);
    static const char *const kDist[4] = { "damage_fly_se_dist_s", "damage_fly_se_dist_m", "damage_fly_se_dist_l", "damage_fly_se_dist_s" };
    if (dist < ult_cp(w, e, kDist[kind - 1])) return;
    static const char *const kLabel[4] = { "se_common_blowaway_s", "se_common_blowaway_m", "se_common_blowaway_l", "se_common_blowaway_ll" };
    const u64 h = ult_h40(kLabel[kind - 1]);
    emit_se(w, e, (u32)h, (u32)(h >> 32), USE_F_STATUS, 0, 0);
    (void)ult_wk_set_int(x, 0x11000008u, 0);
    x->fly_se_played = 1;
}

// The Pokemon Trainer's own sounds (PT1228 Trainer note 1: none played). The game's Trainer is a weapon of the Pokemon (ptrainer_ptrainer) that the sim does not
// make (models.c draws him); his motion p_change runs through the Pokemon Change, and its sound script (lua2cpp_ptrainer sound_pchange) plays the ball's
// swing (frame 4), the change's recovery beam (10), the ball opening (17), the new Pokemon's appearance (28), the ball's recovery (104) and its putting away
// (115) from his bank (se_ptrainer, loaded with the Pokemon's: ult_audio.c). His motion's frame is read off the Pokemon's change as models.c reads it: the
// leaving body's SPECIAL_LW (frames 0 .. 10), the arriving body's limbo (11 .. 23), its SPECIAL_LW_OUT (24 .. 62, 39 frames), then the status after it (63 on:
// lost if the player moves on before frame 115; divergence ult.ptrainer.trainer-sounds). Played from the Pokemon, placed by its position. Not played: his
// voice (the status code's VOICE flag at frame 3; main's code picks the line, not read), his run's steps (sound_runr / _l: the run is the draw's) and the
// taunts, reactions and results lines. Emits only.
void ult_sound_ptrainer(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !ult_is_pokemon(w, e)) return;
    const UltExt *x = ult_cext(e);
    s32 f;
    if (x->status == UST_SPECIAL_LW) f = x->status_frame;
    else if (x->status < 0) f = 11 + x->status_frame;
    else if (x->status == 482 && x->prev_status == 0) f = 24 + x->status_frame;
    else if (x->prev_status == 482) f = 63 + x->status_frame;
    else return;
    static const struct { s32 frame; const char *label; } kChange[] = {
        { 4, "se_ptrainer_ball_swing" }, { 10, "se_ptrainer_change_recovery" }, { 17, "se_ptrainer_ball_open" },
        { 28, "se_ptrainer_change_appear" }, { 104, "se_ptrainer_ball_recovery" }, { 115, "se_ptrainer_ball_putaway" },
    };
    for (u32 i = 0; i < sizeof kChange / sizeof kChange[0]; i++)
        if (kChange[i].frame == f) {
            const u64 h = ult_h40(kChange[i].label);
            emit_se(w, e, (u32)h, (u32)(h >> 32), USE_F_REMAIN, 0, 0);
        }
}

void ult_sound_attack(Hitbox *hb, const u32 *args, u32 nargs)
{
    // ATTACK's arguments 34 (ATTACK_SOUND_LEVEL_*) and 35 (COLLISION_SOUND_ATTR_*), by value
    u32 lt = tag_of(args, nargs, 34), at = tag_of(args, nargs, 35);
    u32 level = lt == ULT_ARG_CONST || lt == ULT_ARG_INT ? lo_of(args, nargs, 34) : 0;
    u32 attr = at == ULT_ARG_CONST || at == ULT_ARG_INT ? lo_of(args, nargs, 35) : 0;
    hb->sound = (attr < 256 ? attr : 0) | (level & 3u) << 8;
}

// claim ult.vfx.invincible-hit-mark: a contact on an invincible body plays se_common_hit_nodamage on the victim (fx sweep ridley/db 3191, gaogaen/nb_air 3484:
// play_se on the victim's port on the hit's record, no play_hit_se). Presentation only: the event carries the label, nothing in the sim reads it.
void ult_sound_clank(World *w, Entity *e) { emit_se(w, e, 0x377BD77Au, 0x10u, 0, 0, 0); }   // se_common_offset

void ult_sound_hit_nodamage(World *w, Entity *victim)
{
    if (!victim) return;
    const u64 h = ult_h40("se_common_hit_nodamage");
    emit_se(w, victim, (u32)h, (u32)(h >> 32), 0, 0, 0);
}

void ult_sound_hit(World *w, Entity *victim, const Entity *atk, const Hitbox *hb, u32 flags)
{
    if (!victim || !hb) return;
    s32 ai = atk ? entity_index(w, atk) : -1;
    if (atk && atk->kind == SM_KIND_ARTICLE) flags |= UHIT_ARTICLE;
    u32 attr = hb->sound & 0xFFu, level = (hb->sound >> 8) & 3u;
    u32 elem = ult_sound_native_hit_fix(atk, &attr, &level);   // (a weapon's native hitbox: its attribute and element, round 31a)
    u32 ev[4] = { attr, level, (u32)ai, flags };
    sim_emit(w, victim, ULT_EV_HIT_SE, ev, 4);
    ult_sound_native_hit(w, victim, atk, hb, attr, level, elem);   // (the victim's element sound beside it)
}
