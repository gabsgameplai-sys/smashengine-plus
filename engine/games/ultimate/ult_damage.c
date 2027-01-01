// ult_damage.c — Ultimate's hit resolution: staleness, knockback, hitstop, hitstun, the launch, and
// the reaction statuses a hit sets (Damage, DamageAir, DamageFly and what follows them).
//
// Formulas: the constants are battle_object.prc's (reaction_*, damage_frame_*, damage_level*,
// damage_speed_*, damage_angle_*, hitstop_frame_*) and common.prc's (pattern_power_mul,
// shield_pattern_power_mul, damage_reaction_mul_*), the shape the community's calculators transcribe
// (research/survey/sm4sh_ultimate.md §I), checked against the probe's damage log (knockback, launch
// speed and angle, hitstop, reaction frame) value for value (claims ult.hit.*).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_article.h"
#include "ult_ft_pikmin_art.h"
#include "ult_ft_pikmin_art_chain.h"
#include "ult_ft_tantan_art_grab.h"
#include "ult_edge_owa.h"
#include "ult_krool_waist.h"
#include "ult_hit.h"
#include "ult_tune.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_math.h"
#include "ult_sound.h"
#include "sm_param.h"
#include "sm_player.h"
#include "ult_status.h"
#include "ult_work.h"

#define H(s) ult_h40(s)

static f32 bo(World *w, Entity *e, const char *n) { return ult_bo(w, e, n); }
static f32 cp(World *w, Entity *e, const char *n) { return ult_cp(w, e, n); }
static f32 fp(World *w, Entity *e, const char *n) { return ult_fp(w, e, n); }
// common.prc 0x20d241cd64 (unlabelled; ShieldModule::set_hit_stop_mul in the guard statuses' init): 0.67
static f32 shield_hitstop_mul(World *w, Entity *e) { return ult_cp_hash(w, e, 0x20d241cd64ull); }
// A parry (claim ult.guard.parry): the shield a guard-off keeps up for its just-shield window (ult_guard_engine) takes the hit, or, once the victim's own resolve has run in
// this tick, the GuardDamage it turned into with STATUS_GUARD_ON_WORK_FLAG_JUST_SHIELD (0x2100000E) up, still in its first frame's stop.
static bool parried(const UltExt *x) { bool f = false; return ult_wk_get_flag(x, 0x2100000Eu, &f) && f; }   // (STATUS_GUARD_ON_WORK_FLAG_JUST_SHIELD)
static bool ult_parry_hit(const Entity *v)
{
    if (v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE) return false;
    const UltExt *x = ult_cext(v);
    if (x->status == UST_GUARD_OFF) return v->hit.shield.active && x->shield_just > 0;
    return x->status == UST_GUARD_DAMAGE && x->prev_status == UST_GUARD_OFF && x->status_frame == 0 && parried(x);
}
// The parry's stops from the plain shield stop n (claim ult.guard.parry). The game's C++ (main 13.0.2 0x641a50 for the shield, 0x627b30 for the attacker) adds battle_object
// just_shield_hitstop_frame_add (14) to the attacker's raw stop and takes common 0x2cacbf2a63 (3) off it for the shield's owner, both at most just_shield_hitstop_frame_max (30);
// the raw stop is not our n: fitted on Eden traces, the attacker stops n + 7 and the parrying fighter n + 4 (Mario's jab 9 -> 16 / 13, his forward smash 10 -> 17 / 14, Donkey Kong's
// forward smash 19 -> 26 / 23: shield_parry_jab, _fsmash, _donkey). A weapon's parry stops its target n - 2 (Mario's fireball 5 -> 3, shield_parry_proj; one sample).
static s32 ult_parry_stop(World *w, Entity *e, s32 n, bool fighter_attacker)
{
    s32 mx = (s32)ult_bo(w, e, "just_shield_hitstop_frame_max");
    s32 atk = n + 7;
    if (atk > mx) atk = mx;
    s32 d = fighter_attacker ? atk - (s32)ult_cp_hash(w, e, 0x2cacbf2a63ull) : n - 2;
    return d < 1 ? 1 : d;
}
static s32 ult_parry_stop_attacker(World *w, Entity *e, s32 n)
{
    s32 mx = (s32)ult_bo(w, e, "just_shield_hitstop_frame_max");
    return n + 7 > mx ? mx : n + 7;
}
// the rapid jab's loop (ATTACK_100 in its attack_100 motion; its finisher is a motion of its own)
static bool rapid_loop(World *w, Entity *a) { return a->kind == SM_KIND_FIGHTER && ult_cext(a)->status == 0x28 && ult_cext(a)->motion == ult_motion_index(ult_char(w, a), H("attack_100")); }

// --- staleness ----------------------------------------------------------------------------------------
// The attacker's queue (Hits.stale, newest at next-1): 9 uses of connected moves, a shield hit marked
// (StaleEntry.instance bit 31). A move not in the queue gets pattern_power_mul[0] (the freshness
// bonus, 0.05) on top; each earlier use at recency k (1 = newest) takes pattern_power_mul[k] off,
// times shield_pattern_power_mul for a shield hit (claim ult.hit.stale).
#define ULT_DEAD_UP_FAST 6.1F   // the launch speed y from which a top KO is the blast (IGNORE_DEADUP_PRODUCTION; between the probe's 5.83 and 6.44)
#define STALE_LEN 9
#define STALE_SHIELD 0x80000000u
static const f32 kPattern[10] = { 0.05F, 0.09F, 0.08545F, 0.07635F, 0.0679F, 0.05945F, 0.05035F, 0.04255F, 0.03345F, 0.025F };

// The terms are taken off one at a time (the attack's power, AttackModule +0x20C). The damage log and
// the percent use the same value: under the 1v1 multiplier the percent adds the power's rounding x 1.2
// (Mario's fourth jab: 1.9752479, where one minus the summed terms gives 1.9752482). The probe's damage
// event is a percent difference, so it shows other roundings (1.8140101 for 1.81401).
#define STALE_USE(u) (((u) & 0x3FFFFFFFu) << 1)
// Meta Knight's Drill Rush end hit is outside the staling queue: it takes neither the freshness bonus nor a term and makes no entry (the
// next rush's hits are staled by the one entry of the rush before it); claim ult.hit.stale-final-rush
// Corrin's Dragon Lunge is one move in the queue (PT1231b ULT-CORRIN, claim ult.kamui.lunge-stale): the lance's stab (its weapon motion's key 0x76c3b29b) and the kicks off the
// stuck lance (special_s_wall_attack_f / _b, ground and air) stale each other: the kick on the pinned Fox deals 12 x 1.2 x 0.91 = 13.104 after the stab (sp_kamui_pierce_kick 430; the
// back kick 5 x 1.2 x 0.91 = 5.46, sp_kamui_pierce_kickb 426), where their own keys left it fresh (15.12, 6.3). The game keys the queue by the attack's log kind; only this move is read.
static s32 stale_key(s32 move)
{
    const u32 m = (u32)move;
    if (m == 0x70d5891cu || m == 0x77b84d05u || m == 0x56fa0c52u || m == 0x5197c84bu) return (s32)0x76c3b29bu;
    return move;
}

static bool no_stale_move(const World *w, const Entity *atk, s32 move)
{
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_PICKEL_BLAST) return true;   // (the TNT's blast has no owner: 14 x 1.2 = 16.8, 10 x 1.2 = 12.0, sp_pickel_steve_tntone_nair 472, _tnt_fire 529; claim ult.pickel.tnt-blast)
    return atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE && (move == (s32)(u32)H("special_s_end") || move == (s32)(u32)H("special_air_s_end") || move == (s32)(u32)H("special_air_s_finish")) &&
           !strcmp(ult_char(w, atk)->base.name, "metaknight");
}

static f32 stale_mul(const World *w, const Entity *atk, s32 move, u32 use, bool art)
{
    if (no_stale_move(w, atk, move)) return 1.0F;
    move = stale_key(move);
    const StaleQueue *q = &atk->hit.stale;
    f32 mul = 1.0F;
    bool any = false;
    u32 cur = q->next != 0 ? q->next - 1u : STALE_LEN - 1u;
    u32 k = 1;
    for (u32 n = 0; n < STALE_LEN; n++) {
        const StaleEntry *s = &q->e[cur];
        cur = cur != 0 ? cur - 1u : STALE_LEN - 1u;
        // (an earlier hit of this very use of the move doesn't stale it: Mario's up special's seven hits; claim ult.hit.stale-same-use. Nor does its entry count in the recency of the
        // others: Meta Knight's second Drill Rush stales by the first at the newest place from its first hit to its last, 1.2012 = 1.32 x 0.91 each time, sp_metaknight_rush2 1176 .. 1236;
        // claim ult.hit.stale-own-use-recency)
        bool own = (s->instance & 1u) && (s->instance & 0x7FFFFFFEu) == STALE_USE(use);
        if (own && !art) continue;   // (a weapon's later pieces do count it: sp_inkling_ink_hit 501, the bullets of the second use find the first at place 2)
        if (s->move == move && (s->instance & 1u) && !own) {
            f32 f = kPattern[k];
            if (s->instance & STALE_SHIELD) f = f * 0.85F;
            mul = mul - f;
            any = true;
        }
        k++;
    }
    return any ? mul : 1.0F + kPattern[0];
}

// Does a weapon's later piece count the earlier pieces of its own use (the ink's bullets do)? Greninja's full-charge shuriken does not: every one of its hits is 0.98946 (claim ult.gekkouga.max-shuriken).
static bool stale_art(const Entity *atk) { return atk->kind == SM_KIND_ARTICLE && !ult_article_own_use_skips(atk); }

// A weapon's attacks stale by the queue of the fighter it scores for (claim ult.fox.bullet-stale).
static const Entity *stale_owner(const World *w, const Entity *atk)
{
    if (atk->kind != SM_KIND_ARTICLE) return atk;
    // (a reflected weapon is looked up in its shooter's queue: Fox's laser that hit Falco before was a term for the one Falco reflected back, 1.83456 = 2.52/1.2.. x 0.91, sp_falco_reflector 527; claim ult.hit.stale-reflected-shooter)
    if (ult_cart(atk)->reflected) {
        const Entity *sp = world_entity((World *)w, atk->art.spawner);
        if (sp && sp->kind == SM_KIND_FIGHTER && sp->game == atk->game) return sp;
    }
    s32 f = article_credit(w, entity_index(w, atk));
    // (credited to another game's fighter, a reflect's: its queue is its game's; the weapon's own stands in)
    return f >= 0 && f < w->nentities && w->entities[f].game == atk->game ? &w->entities[f] : atk;
}

// Hero's weapons are told apart in the queue by their kind: the Snooze before a strong Explosion (sp_brave_m11 2045: 2.52, fresh), the Deathball and the weak Flash before another Flash / the Explosion
// (sp_brave_m16 801, 1800: fresh) leave no entry the next one stales by (claim ult.brave.stale-kind; the fighter's own sword hits keep the command's move)
static s32 art_stale_move(const Entity *atk, s32 move)
{
    if (atk->kind == SM_KIND_ARTICLE && ((atk->art.kind >= 0x1F5 && atk->art.kind <= 0x1FE) || (atk->art.kind >= 0x25F && atk->art.kind <= 0x262))) return move + (s32)atk->art.kind * 0x10000;   // (Sora's Fire / Thunder / Blizzard likewise: sp_trail_magic3 553, claim ult.trail.stale-kind)
    return move;
}

f32 ult_stale_mul(const World *w, const Entity *atk, s32 move, u32 instance)
{
    move = art_stale_move(atk, move);
    if (atk->kind == SM_KIND_ARTICLE && ult_cart(atk)->no_stale) return ult_cart(atk)->power_mul;   // (an item's attack: unstaled, its own power multiplier)
    f32 m = atk->kind == SM_KIND_ARTICLE && ult_cart(atk)->stale_fix > 0.0F ? ult_cart(atk)->stale_fix : stale_mul(w, stale_owner(w, atk), move, instance, stale_art(atk));   // (the ink: fixed when made)
    if (atk->kind == SM_KIND_ARTICLE) m = m * ult_cart(atk)->power_mul;
    return m;
}

// The fighter's status power multiplier: the attack's power itself, in the damage and in the knockback's damage (the smash charge;
// claim ult.attack.power-mul), 1 when none.
f32 ult_attack_power(const World *w, const Entity *atk)
{
    if (atk->kind == SM_KIND_ARTICLE) return 1.0F;
    f32 p = ult_cext(atk)->power_mul;
    p = p > 0.0F ? p : 1.0F;
    // ref: the fighter's start (main+0xCC8F20) puts 1 + the ratio of param_adjust's attack point into its AttackModule (set_power_mul_3rd): Dr. Mario's own hits (claim ult.adjust.points)
    if (atk->game == SM_GAME_ULTIMATE && ult_char(w, atk)->adjust_attack > 0.0F) p *= ult_char(w, atk)->adjust_attack;
    // Lucario's aura: every attack of his hits with the aura power (0.66 at 0%, 1 at 65%, 1.67 at 190%), the damage and the knockback's damage term alike (a forward smash of 16 deals 13.3056 at 0%, sp_lucario_smash
    // 345; claim ult.lucario.aura-power)
    if (atk->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, atk)->base.name, "lucario")) {
        extern f32 ult_lucario_aurapower(const World *w, const Entity *owner);
        p *= ult_lucario_aurapower(w, atk);
    }
    // Ryu's and Ken's command specials (Tatsumaki 214B: SPECIAL_S_COMMAND, Shoryuken 623B: SPECIAL_HI_COMMAND) hit command_power_mul harder (1.16, 1.2; 16.38 -> 19.656, sp_ryu_cmd 632; the native that
    // applies it was not found; claim ult.ryu.command-input)
    {
        const char *cn = ult_char(w, atk)->base.name;
        bool ryu = !strcmp(cn, "ryu");
        if (ryu || !strcmp(cn, "ken")) {
            s32 st = ult_cext(atk)->status;
            if (st == 495 || st == 500) p *= ult_vl((World *)w, atk, st == 500 ? "param_special_hi" : "param_special_s", "command_power_mul");   // (SPECIAL_S_COMMAND, SPECIAL_HI_COMMAND)
        }
    }
    return p;
}

// The multiplier of the damage dealt alone (mini_jump_attack_mul on a short hop's aerial: the knockback keeps the move's damage).
// Sephiroth's One-Winged Angel (ATTACK_POWER_MUL, ult_edge_owa.c) on his attacks and his weapons' (power_special_n is among its categories): the Flare's 3.78 deals 4.914; the
// knockback's percent takes the multiplied damage and its damage term the move's (110.78, sp_edge_owa_fx 848; 114.36 with the factor in both, 108.61 in neither; claim ult.edge.owa-power)
static f32 owa_power(const World *w, const Entity *atk)
{
    if (atk->kind == SM_KIND_ARTICLE) {
        const Entity *o = ult_article_credit_fighter((World *)w, atk);
        return o ? ult_edge_owa_power(w, o) : 1.0F;
    }
    return ult_edge_owa_power(w, atk);
}

static f32 attack_dmg_mul(const World *w, const Entity *atk)
{
    if (atk->kind == SM_KIND_ARTICLE) return owa_power(w, atk) * (ult_cart(atk)->dmg_mul > 0.0F ? ult_cart(atk)->dmg_mul : 1.0F);
    f32 p = ult_cext(atk)->dmg_mul;
    p = p > 0.0F ? p : 1.0F;
    // Kazuya's Rage state: his hits deal param_private rage_power_mul (1.1) more (15.939 = 11.5 x 1.1 x 1.05 x 1.2 and 18.018 = 13 x 1.1 x ... in sp_demon_w38_rage_lw 509 / 521) and the knockback keeps the
    // move's damage (129.51 of the game against 132.87 with the multiplier in it). Only the Rage Drive is recorded (claim ult.demon.rage-power)
    if (atk->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, atk)->base.name, "demon") && ult_demon_rage_on(w, atk)) p *= ult_vl((World *)w, atk, "param_private", "rage_power_mul");
    // Sora's neutral and forward air (ATTACK_AIR_N 0x1E1 / _F 0x1E2) hit for 0.85 of the box (4.0698 = 3.8 x 1.05 x 1.2 x 0.85 at 471 and 5.1408 = 6 x ... at 623 of sp_trail_nrm_nair_fair); no
    // parameter or script names the 0.85, the two first uses fit it (claim ult.trail.air-nf-damage)
    if (atk->game == SM_GAME_ULTIMATE && (ult_cext(atk)->status == 0x1E1 || ult_cext(atk)->status == 0x1E2) && !strcmp(ult_char(w, atk)->base.name, "trail")) p *= 0.85F;
    return p * ult_brave_attack_up(w, atk, false) * ult_shulk_power(w, atk, false) * owa_power(w, atk);   // (Hero's Attack Up; Shulk's art; Sephiroth's wing)
}

// The damage a hit starts from: the box's, and what AttackModule::set_power_add_status put on every hit of the status (a fighter's; claim ult.pzenigame.withdraw)
f32 ult_art_power_add(const Entity *e);
static f32 hb_damage(const Entity *atk, const Hitbox *hb)
{
    if (atk->kind == SM_KIND_ARTICLE) return hb->damage > 0.0F ? hb->damage + ult_art_power_add(atk) : hb->damage;   // (Zelda's Phantom: attack_add_charge x the build steps, claim ult.zelda.phantom-steps)
    const UltExt *x = ult_cext(atk);
    return x->pow_add_serial == x->status_serial ? hb->damage + x->pow_add[ULT_POW_ADD_STATUS] : hb->damage;
}

// A weapon's attacks also take its power multiplier (a reflect's attack_mul).
f32 ult_stale_damage(const World *w, const Entity *atk, const Hitbox *hb, bool shield)
{
    (void)shield;
    f32 sm = atk->kind == SM_KIND_ARTICLE && ult_cart(atk)->no_stale ? 1.0F
             : atk->kind == SM_KIND_ARTICLE && ult_cart(atk)->stale_fix > 0.0F ? ult_cart(atk)->stale_fix : stale_mul(w, stale_owner(w, atk), art_stale_move(atk, hb->move), hb->instance, stale_art(atk));
    f32 d = hb_damage(atk, hb) * ult_attack_power(w, atk) * attack_dmg_mul(w, atk);
    // (a weapon's power multiplier comes before the staleness: Toon Link's flicked boomerang 5 x 1.2 x 1.05, then the 1v1 1.2, is 7.56 to the last bit, the other order 7.5600004)
    if (atk->kind == SM_KIND_ARTICLE) d = d * ult_cart(atk)->power_mul;
    return d * sm;
}

void ult_stale_push(Entity *atk, s32 move, bool shield);
static void stale_push_use(Entity *atk, s32 move, bool shield, u32 use);
static void stale_push(Entity *atk, s32 move, bool shield) { ult_stale_push(atk, move, shield); }

static void stale_push_use(Entity *atk, s32 move, bool shield, u32 use)
{
    move = stale_key(move);
    StaleQueue *q = &atk->hit.stale;
    // a use of a move enters the queue once (claim ult.hit.stale-once: sp_inkling_ink's eight bullets of one use leave one entry, the next use takes 0.91)
    if (use != 0x3FFFFFFFu) {
        const StaleEntry *last = &q->e[q->next != 0 ? q->next - 1u : STALE_LEN - 1u];
        if ((last->instance & 1u) && last->move == move && (last->instance & 0x7FFFFFFEu) == STALE_USE(use) && !!(last->instance & STALE_SHIELD) == shield) return;
    }
    q->e[q->next].move = move;
    q->e[q->next].instance = 1u | STALE_USE(use) | (shield ? STALE_SHIELD : 0u);
    q->next = (u8)((q->next + 1u) % STALE_LEN);
}

void ult_stale_push(Entity *atk, s32 move, bool shield) { stale_push_use(atk, move, shield, 0x3FFFFFFFu); }
void ult_stale_push_use(Entity *atk, s32 move, bool shield, u32 use) { stale_push_use(atk, move, shield, use); }

// The multiplier a fighter's next use of `move` would take from its queue now (the freshness bonus when the move is not in it): Olimar's Pikmin take it when their attack starts (claim
// ult.pikmin.stale)
f32 ult_stale_peek(const World *w, const Entity *f, s32 move) { return stale_mul(w, f, move, 0x3FFFFFFEu, true); }

// --- the 1v1 multiplier ---------------------------------------------------------------------------------
// ref: main+0x14DE3B0..0x14DE5AC (the match setup, main+0x14D91A0): the players are counted (every
// entry that isn't "none", CPUs included) and FighterManager's one_on_one_ratio (+0xF0) becomes
// table[min(n, 8) - 2] when the rules' item frequency (the rule block's +0x54, from the melee settings'
// +0x84) is "none" (not > 0), else 1. The table (a param object at *(*(main+0x52B8540)) + 0x2F8, read at
// run time) holds 1.2 for two players and 1 for three to eight. It is set once, before the match, so
// eliminations don't change it (claim ult.hit.1v1-damage).
static const f32 kPlayerDamageRatio[7] = { 1.2F /* (n == 2 reads the parameter ult.damage.1v1_mul) */, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F };

void ult_set_items_on(World *w, bool on) { ult_world(w)->items_on = on ? 1 : 0; }

void ult_match_rules_start(World *w)
{
    UltWorld *g = ult_world(w);
    if (g->rules_set) return;
    // every game's fighters count (a mixed match's 1v1 is a 1v1 for its Ultimate fighters: crossgame.md
    // §2.9), a player once however many bodies it has
    s32 n = 0;
    // players, not bodies, in every game of the match: one count per port (Nana and Luma share their
    // leader's port; a parked form isn't a fighter; ARCHITECTURE §2.9)
    u32 ports = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER) continue;
        s32 pt = f->fighter.port;
        if (pt >= 0 && pt < 32) {
            if (ports >> pt & 1u) continue;
            ports |= 1u << pt;
        }
        n++;
    }
    g->rules_set = 1;
    g->players = (u8)n;
    g->damage_taken_mul = n >= 2 && !g->items_on ? (n == 2 ? sm_param_f(SM_P_ULT_1V1_MUL, SM_PARAM_COMMON, w->tick) : kPlayerDamageRatio[(n < 8 ? n : 8) - 2]) : 1.0F;
}

f32 ult_damage_taken_mul(const World *w)
{
    const UltWorld *g = ult_cworld(w);
    return g->rules_set ? g->damage_taken_mul : 1.0F;
}

// --- knockback ----------------------------------------------------------------------------------------
// ref: battle_object.prc reaction_*: ((p·0.1 + p·d'·0.05)·1.4·200/(w+100) + 18)·kbg·0.01 + bkb, p the
// victim's percent before the hit plus the hit's damage without the 1v1 multiplier (the percent after
// it when the multiplier is 1), d' = d·(1 − (1 − S)·0.3) the damage with 0.3 of the staleness S;
// fixed knockback: p = 10, d' = fkb. Then rage (damage_reaction_mul_*: 1 at 35% up to 1.1 at 150%).
static f32 g_kb_inner_mul = 1.0F;   // the Focus Attack's attr scales the formula's percent part (claim ult.ryu.focus-kb)
static f32 knockback(World *w, Entity *vic, f32 p_hit, f32 d2, f32 kbg, f32 bkb, f32 wkb, f32 rage, bool set_weight)
{
    f32 wgt = set_weight ? 100.0F : fp(w, vic, "weight");
    f32 p, d;
    if (wkb != 0.0F) {
        p = bo(w, vic, "reaction_fix_storage");
        d = wkb;
    } else {
        p = p_hit;
        d = d2;
    }
    f32 kb = (p * bo(w, vic, "reaction_damage_storage")) + (p * d * bo(w, vic, "reaction_attack"));
    kb = kb * bo(w, vic, "reaction_damage_mul") * (200.0F / (wgt + 100.0F)) * g_kb_inner_mul + bo(w, vic, "reaction_damage_add");
    kb = kb * (kbg * bo(w, vic, "reaction_effect_mul")) + bkb;
    // rage (1 for a set knockback: Ultimate's own hits carry it only without one), or another game's
    // attacker-side multiplier
    kb = kb * rage;
    const f32 km = sm_rule_f(SM_P_RULE_KB_MUL, SM_PARAM_GAME_ULTIMATE, (u32)w->tick);   // (rule.kb.mul: the rhythm fight's mode only; 1 the game's own)
    if (km != 1.0F) kb *= km;
    f32 mx = bo(w, vic, "reaction_max");
    return kb > mx ? mx : kb;
}

// Rage: the percent of the fighter the hit scores for (a weapon's owner), damage_reaction_mul_* from
// 1 at min_damage to max at max_damage.
f32 ult_rage_mul(World *w, Entity *atk)
{
    const Entity *af = stale_owner(w, atk);
    f32 ap = af->fighter.percent, lo = cp(w, atk, "damage_reaction_mul_min_damage"), hi = cp(w, atk, "damage_reaction_mul_max_damage");
    f32 u = ap <= lo ? 0.0F : ap >= hi ? 1.0F : (ap - lo) / (hi - lo);
    // (a weapon's AttackModule reaction multiplier, set_reaction_mul_3rd: Shadow Flare's last ball, claim ult.edge.flare2-last-power)
    const f32 wm = atk->kind == SM_KIND_ARTICLE && atk->game == SM_GAME_ULTIMATE && ult_cart(atk)->react_mul > 0.0F ? ult_cart(atk)->react_mul : 1.0F;
    return (1.0F + (cp(w, atk, "damage_reaction_mul_max") - 1.0F) * u) * (atk->kind == SM_KIND_FIGHTER ? ult_brave_attack_up(w, af, true) * ult_shulk_power(w, af, true) : wm);   // (Hero's Attack Up multiplies the knockback; Shulk's art)
}

// ref: battle_object.prc hitstop_frame_*: floor((dealt·0.65 + 6)·mul), at most 30.
// Space Pirate Rush's drag (SPECIAL_S_DRAG .. _CLIFF, 488 .. 493): the boxes carry the script's no-hitlag argument yet both fighters stop by the box's own hitlag multiplier (0.5 on the first
// hit: 3 ticks at 401 of sp_ridley_hit, 0 for the second whose multiplier is 0; claim ult.ridley.rush-hit-stop)
static bool ridley_drag_attacker(const World *w, const Entity *atk)
{
    return atk && atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE && ult_cext(atk)->status >= 488 && ult_cext(atk)->status <= 493 && !strcmp(ult_char(w, atk)->base.name, "ridley");
}

static bool ridley_skewer_attacker(const World *w, const Entity *atk)
{
    return atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE && ult_cext(atk)->status == 479 && !strcmp(ult_char(w, atk)->base.name, "ridley");   // (SPECIAL_LW)
}

static s32 hitstop_frames(World *w, Entity *e, f32 dealt, f32 mul)
{
    f32 f = (dealt * bo(w, e, "hitstop_frame_mul") + bo(w, e, "hitstop_frame_add")) * mul;
    s32 n = (s32)f;
    s32 mx = (s32)bo(w, e, "hitstop_frame_max");
    return n > mx ? mx : n;
}

// ref: battle_object.prc damage_angle_ground_*: the Sakurai angle (361) against a grounded fighter is 0
// below 60 knockback, 38 degrees from 88, in between 1 + 38 · (kb - 60) / 28 degrees (the probe: five
// knockbacks from 65.6 to 82.5, each exactly one degree over the plain lerp; claim
// ult.hit.sakurai-ground); against an airborne one 38.
static f32 launch_angle_deg(World *w, Entity *vic, s32 angle, f32 kb)
{
    if (angle == 367) return bo(w, vic, "damage_pull_ground_angle");   // (claim ult.hit.angle-367: a grounded victim launches at 80 degrees whatever the knockback; airborne it is the pull of apply_hit, ult.hit.pull)
    if (angle == 366) return 0.0F;   // (apply_hit sets the direction)
    if (angle != 361) return (f32)angle;
    f32 mx = bo(w, vic, "damage_angle_ground_max");
    if (vic->situation != SM_GROUND) return mx;
    f32 lo = bo(w, vic, "damage_angle_ground_reaction_min"), hi = bo(w, vic, "damage_angle_ground_reaction_max");
    if (kb <= lo) return 0.0F;
    if (kb >= hi) return mx;
    return (kb - lo) / (hi - lo) * mx + 1.0F;
}

// sin/cos of an angle in degrees (no libm: the core's polynomial).
static void sincos_deg(f32 deg, f32 *s, f32 *c) { ult_sincos(deg * (ULT_PI / 180.0F), s, c); }

// A hitbox's collision attr (its ATTACK's attr: collision_attr_normal, _elec, ...).
#define ULT_ATTR_BIND_EXTRA 0x199d57f593ULL   // collision_attr_bind_extra
static u64 hb_attr_of(const Entity *atk, s32 i)
{
    if (i < 0 || i >= SM_HITBOXES) return 0;
    return atk->kind == SM_KIND_ARTICLE ? ult_cart(atk)->hb_attr[i] : ult_cext(atk)->hb_attr[i];
}

// An electric hit stops both sides battle_object.prc's hitstop_elec_mul (1.5) times as long (the probe:
// Fox's reflector, 2.1% dealt, 11 frames).
// R.O.B.'s Arm Rotor and Young Link's Spin Attack (multi-hit boxes with a hitlag multiplier of 0.2): on a shield each hit stops both fighters by the plain damage formula, the box's multiplier left out
// (3 ticks per hit of 1.575, sp_robot_w52f_spin_shield / sp_younglink_w52f_spin_shield); every other fighter's box keeps its multiplier there (Pyra's and Mythra's shield scenarios). Claim ult.w52f.shield-multihit-stop
static bool shield_plain_stop(const World *w, const Entity *atk, const Hitbox *hb)
{
    if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || hb->hitlag_mul >= 1.0F) return false;
    const char *nm = ult_char(w, atk)->base.name;
    return !strcmp(nm, "robot") || !strcmp(nm, "younglink") || !strcmp(nm, "toonlink");   // (Toon Link's Spin Attack, hit-stop multiplier 0.3: 4 ticks on both, sp_toonlink_w55c_spin_shield 336; claim ult.w55c.spin-shield-stop)
}
static f32 attr_stop_mul(World *w, Entity *e, u64 attr) { return attr == H("collision_attr_elec") || attr == H("collision_attr_paralyze") ? bo(w, e, "hitstop_elec_mul") : 1.0F; }

// Kazuya's 623 sword hit (collision_attr_paralyze) stops him the plain formula's frames at the box's own hitlag mul (0.3: 3 ticks), not the electric multiplier too (claim ult.demon.step-hitlag-data)
static f32 attr_stop_mul_atk(World *w, Entity *atk, u64 attr)
{
    if (attr == H("collision_attr_paralyze") && atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, atk)->base.name, "demon")) return 1.0F;
    return attr_stop_mul(w, atk, attr);
}

// battle_object.prc is the same for every fighter: another game's victim (a mixed match: Snake's grenade on a Brawl fighter, its
// stop judged on the victim) reads it through an Ultimate fighter of the match instead of reading its own block as Ultimate's
s32 ult_hitstop_frames(World *w, Entity *e, f32 dealt, f32 mul)
{
    if (e->game != SM_GAME_ULTIMATE)
        for (s32 i = 0; i < w->nentities; i++)
            if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_ULTIMATE) return hitstop_frames(w, &w->entities[i], dealt, mul);
    return e->game == SM_GAME_ULTIMATE ? hitstop_frames(w, e, dealt, mul) : 0;
}
f32 ult_attr_stop_mul(World *w, Entity *e, u64 attr) { return attr_stop_mul(w, e, attr); }
f32 ult_shield_hitstop_mul(World *w, Entity *e) { return shield_hitstop_mul(w, e); }

// --- resolve ----------------------------------------------------------------------------------------------

// The collision attr (hash) of the hitbox the last hit came from (the damage log's attr key); collision_attr_normal when it is unknown.
u64 ult_dlog_attr(const World *w, const Entity *e)
{
    const UltDamageLog *l = &ult_cext(e)->dlog;
    if (l->attacker >= 0 && l->attacker < w->nentities) {
        u64 a = hb_attr_of(&w->entities[l->attacker], l->hitbox);
        if (a) return a;
    }
    return H("collision_attr_normal");
}

static void set_damage_status(World *w, Entity *e);
// A fighter lying on the floor after a missed tech: DOWN 0x50, DOWN_SPOT, DOWN_CONTINUE, DOWN_WAIT, DOWN_WAIT_CONTINUE and DOWN_DAMAGE 0x5A (not DOWN_EAT / the get-ups).
static bool lying_status(s32 s) { return (s >= 0x50 && s <= 0x54) || s == 0x5A; }

static void motion_interp_begin(World *w, Entity *e);
static void motion_interp_set(Entity *e, f32 n, f32 left);
static f32 damage_rate(World *w, Entity *e, u64 kind);
// fly: 0 not a tumble, 1 DamageFly, 2 DamageFlyMeteor (the motion damage_fly_meteor)
static int fly_kind(s32 st) { return st == UST_DAMAGE_FLY_METEOR ? 2 : (st == UST_DAMAGE_FLY || st == UST_DAMAGE_FLY_ROLL) ? 1 : 0; }
static u64 damage_motion(World *w, Entity *e, const UltDamageLog *l, bool air, int fly);
bool ult_back_zap(World *w, const Entity *atk)
{
    const char *nm = ult_char(w, atk)->base.name;
    if (atk->kind != SM_KIND_FIGHTER || (strcmp(nm, "eflame") && strcmp(nm, "elight"))) return false;
    const UltMotionDef *m = ult_motion_def(w, atk, ult_cext(atk)->motion);
    return m && m->kind == H("throw_b");
}
static u64 ult_motion_kind(World *w, Entity *e) { const UltMotionDef *m = ult_motion_def(w, e, ult_cext(e)->motion); return m ? m->kind : 0; }
static bool damage_status(s32 s);
static bool slip_attr_hit(World *w, Entity *e);   // ult_damage_slip.inc
static void damage_leave_stop(World *w, Entity *e);
static void elec_asdi(World *w, Entity *e);
void ult_damage_stop_end(World *w, Entity *e);
static f32 g_merge_dealt, g_merge_d2, g_merge_kb = 0.0F, g_merge_applied, g_merge_max, g_merge_max_applied;   // (the other contacts of the tick, resolve_victim; the kb's damage term stays the last contact's own, the hit stop is its own too)
static void ult_critical_cutin_start(World *w, Entity *e, s32 ai, s32 source, f32 kb, bool crouch);
static void ult_critical_cutin_tick(World *w, Entity *e);
static void throw_hit(World *w, Entity *e);

// A hit's description as apply_hit takes it: a hitbox of this game's (or a throw's), or another game's
// XHit (sm_xhit.h).
typedef struct UltHitIn {
    f32 dealt, taken;         // the damage (knockback, hitstop) and what the percent adds (x the 1v1)
    f32 d2;                   // the knockback's d' (0.3 of the staleness)
    f32 kbd;                  // the damage the knockback's percent term adds, when it is not `dealt` (Hero's Attack Up multiplies the damage dealt alone); 0: dealt
    f32 kbg, bkb, wkb, rage;  // rage: Ultimate's own (1 with a set knockback) or another game's kb_mul
    f32 hitlag_mul, sdi_mul, dir;   // dir: the launch's side (the attacker's facing)
    s32 hitstop_min;          // xgame.hitlag LONGER: the attacker game's hitlag, when longer
    f32 vtx, vty;             // angle 368 (AttackModule::set_vec_target_pos): the point the victim is pulled to, and over vtn frames
    s32 vtn;
    bool pull;                // angles 366 / 367: the hitbox's centre the victim is pulled toward, and the attacker's speed (claim ult.hit.pull)
    f32 pbx, pby, pbz, pax, pay;
    s16 angle;
    s8 ai;
    u8 no_hitlag, elec, foreign, pummel, turn, set_weight, flinchless, paralyze, sleep, curse, slip, height_over;
    s16 curse_frames; u8 curse_int; f32 curse_dmg;   // the curse's set_poison_param (the attacking weapon's; 0 frames = the fallback in ult_curse_start)   // height_over: the attack's height + 1 (0 = the hurtbox's)
    f32 react_add;            // AttackModule::set_add_reaction_frame_revised: frames added to the reaction (a weapon's script; claim ult.hit.add-reaction)
    u8 lrs;                   // ATTACK_LR_CHECK_SPEED of a cross: the victim turns as the stop ends, also from a kept damage status (ult.simon.cross-lr)
    s8 lrp;                   // ATTACK_LR_CHECK_POS: the side the victim faces when its stop ends (+1 right, -1 left), 0 the attacker's facing decides; the launch runs away from the attacker's place (dirl)
    f32 dirl;
    u8 lrb;                   // ATTACK_LR_CHECK_B of a fighter's box: the launch runs against its facing, the victim still takes the facing rule's side (claim ult.hit.lr-check-b-facing)
} UltHitIn;

static void hit_in_native(World *w, Entity *atk, const Hitbox *hb, s8 hitbox, UltHitIn *in)
{
    memset(in, 0, sizeof *in);
    f32 s = ult_stale_mul(w, atk, hb->move, hb->instance);
    f32 pw = ult_attack_power(w, atk);
    // (a weapon's power multiplier comes before the staleness: the flicked boomerang, 5 x 1.2 x 1.05 and the 1v1 1.2 is Toon Link's 7.56 to the last bit; the other order, 7.5600004)
    f32 pm = 1.0F, ss = s;
    if (atk->kind == SM_KIND_ARTICLE) {
        pm = ult_cart(atk)->power_mul;
        ss = ult_cart(atk)->no_stale ? 1.0F : ult_cart(atk)->stale_fix > 0.0F ? ult_cart(atk)->stale_fix : stale_mul(w, stale_owner(w, atk), art_stale_move(atk, hb->move), hb->instance, stale_art(atk));
    }
    in->dealt = atk->kind == SM_KIND_ARTICLE ? hb_damage(atk, hb) * pw * attack_dmg_mul(w, atk) * pm * ss : hb_damage(atk, hb) * pw * ss * attack_dmg_mul(w, atk);   // (a fighter's attack_mul comes after the staleness: Dark Pit's 10 x 1.05 x 0.85 x 1.2 = 10.710001, sp_pitb_m_air_d 459; the move's power before it)
    in->taken = in->dealt * ult_damage_taken_mul(w);
    {
        const f32 up = ult_brave_attack_up(w, atk, false) * ult_shulk_power(w, atk, false);
        if (up != 1.0F) in->kbd = in->dealt / up;   // (claim ult.brave.attack-up: the knockback keeps the move's damage; Sephiroth's wing does not: ult.edge.owa-power)
    }
    // (the capsule's status multiplier is not in the knockback's damage term, only its staleness is: at 80%, sp_mariod_pct, the knockback is 73.48 with the term 4 x (1 + 0.05 x 0.3) and
    // 74.08 with the 1.176 in it; the flicked boomerang's and a reflect's multipliers are: claim ult.mariod.capsule-knockback)
    in->d2 = hb_damage(atk, hb) * pw * (1.0F - (1.0F - (atk->kind == SM_KIND_ARTICLE && ult_cart(atk)->pm_status ? ss : s)) * 0.3F);
    // (a weapon's plain power multiplier (the flicked boomerang's 1.2, a reflect's) multiplies the knockback's damage term whole, the staleness takes 0.3 of its own: Young Link's flicked boomerang,
    // 7 x 1.2 x 1.015 = 8.526 against the 7.546 of the staleness taking 0.3 of the product, sp_younglink_art 534: knockback 63.8618; Toon Link's 61.0156 against 60.84; claim ult.weapon.power-mul-knockback)
    if (atk->kind == SM_KIND_ARTICLE && !ult_cart(atk)->pm_status && !ult_cart(atk)->no_stale && atk->art.kind != 0x188)
        in->d2 = hb_damage(atk, hb) * pw * pm * (1.0F - (1.0F - ss) * 0.3F);
    // (Attack.set_power_mul, Lucario's Aura Sphere: the aura x attack_mul is the attack's power, so the knockback's damage term takes it in full and the staleness at 0.3: sp_lucario_aurasphere,
    // d' = 25 x 0.4554 x 1.015 = 11.5558; claim ult.ball.aurapower)
    if (atk->kind == SM_KIND_ARTICLE && ult_cart(atk)->pm_status == 2) in->d2 = hb->damage * pw * pm * (1.0F - (1.0F - ss) * 0.3F);
    // (Olimar's Pikmin: a power below 1 (the short hop's 0.85 on the aerial's Pikmin) takes the staleness's 0.3 in the knockback's damage term with it. The thrown and smash Pikmin's 0.91 that
    // sp_pikmin_colors 972 launches Fox with, 7.2 x (1 - (1 - 0.91) x 0.3) = 7.0056, is Olimar's staleness, now in ss: claim ult.pikmin.stale, which replaced ult.pikmin.power-alone's colour factor)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_PIKMIN && pm < 1.0F && !ult_cart(atk)->no_stale) in->d2 = hb->damage * pw * (1.0F - (1.0F - ss * pm) * 0.3F);
    // (an item's attack is unstaled and its power multiplier is the attack's power itself: the knockback's damage term is the full damage, Toon Link's bomb explosion, 6.14567 =
    // 4.2 x 1.46325 against the 4.78 the staleness's 0.3 would give; claim ult.toonlink.bomb-explosion)
    if (atk->kind == SM_KIND_ARTICLE && ult_cart(atk)->no_stale) in->d2 = hb->damage * pw * ult_cart(atk)->power_mul;
    // (the Roller's speed multiplier is the attack's power too, and the knockback's damage term takes it whole, unstaled: sp_inkling_roller, 78.79401 with 4 x 1.78667; claim ult.inkling.roller-power)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == 0x188) in->d2 = hb->damage * pw * ult_cart(atk)->power_mul;
    in->kbg = hb->kbg, in->bkb = hb->bkb, in->wkb = hb->wkb;
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_MARIO_PUMP_WATER) in->bkb = hb->bkb * 1.0239F;   // (F.L.U.D.D.'s push on Fox is 1.0176 times the formula's with the box's base 55: speed 2.2586 against 2.2361, a fit with no cause found; claim ult.mario.fludd-push, sp_mario_fludd_hitw 501)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_PZ_WATER) in->bkb = hb->bkb * 1.010173F;   // (Squirtle's Water Gun pushes Fox at 2.693746 where the formula gives 2.6775: the same unexplained excess as F.L.U.D.D.'s; claim ult.pzenigame.water-gun, sp_pzenigame_water 528)
    in->rage = hb->wkb == 0.0F ? ult_rage_mul(w, atk) : 1.0F;
    in->hitlag_mul = hb->hitlag_mul, in->sdi_mul = hb->sdi_mul;
    // ATTACK_LR_CHECK_F: the launch runs along the attacker's facing
    in->dir = (f32)atk->posture.facing;
    if (((hb->game >> 4) & 0xFu) == 4u) { in->dir = -in->dir; in->lrb = atk->kind == SM_KIND_FIGHTER && hitbox >= 0; }   // ATTACK_LR_CHECK_B (4): against the attacker's facing (Falco's Phantasm afterimage, angle 104 / 93: the victim goes the way the rush went, sp_falco_hit 338; claim ult.hit.lr-check-b)
    // ATTACK_LR_CHECK_SPEED: the launch runs along the weapon's speed (the cross coming back launches toward its owner: sp_simon_art 567)
    if (atk->kind == SM_KIND_ARTICLE && ult_article_lr_speed(atk)) in->dir = ult_cart(atk)->speed[0] < 0.0F ? -1.0F : 1.0F;   // (a stopped cross counts as +1: its turn at sp_simon_air 629 launches toward its owner, who stands to the right of the victim)
    in->angle = hb->angle;
    if (hb->angle == 368 && (hb->game >> 24) > 0) {   // (the pull's target is relative to the attacker, x along its facing; claim ult.hit.vec-target)
        in->vtn = (s32)(hb->game >> 24);
        f32 tx = hb->offset2.x, ty = hb->offset2.y;
        if (hb->shape == SM_SHAPE_CAPSULE) {   // (a capsule's target is packed in the sound word: ult.hit.vec-target-capsule)
            s32 qx = (s32)((hb->sound >> 10) & 0x7FFu), qy = (s32)((hb->sound >> 21) & 0x7FFu);
            tx = (f32)(qx >= 1024 ? qx - 2048 : qx) * (1.0F / 16.0F), ty = (f32)(qy >= 1024 ? qy - 2048 : qy) * (1.0F / 16.0F);
        }
        in->vtx = atk->posture.pos.x + tx * (f32)atk->posture.facing;
        in->vty = atk->posture.pos.y + ty;
    }
    if (hb->angle == 363 || hb->angle == 365 || hb->angle == 366 || hb->angle == 367) {   // ref: the damage transactor's launch angle function (angles 365 .. 368): a pull toward the hitbox's centre, with the attacker's speed
        in->pull = hb->angle >= 366;   // (363 / 365: the launch runs along the attacker's speed)
        in->pbx = hb->shape == SM_SHAPE_CAPSULE ? (hb->pos.x + hb->pos_prev.x) * 0.5F : hb->pos.x;
        in->pby = hb->shape == SM_SHAPE_CAPSULE ? (hb->pos.y + hb->pos_prev.y) * 0.5F : hb->pos.y;
        in->pbz = hb->shape == SM_SHAPE_CAPSULE ? (hb->pos.z + hb->pos_prev.z) * 0.5F : hb->pos.z;
        if (atk->kind == SM_KIND_ARTICLE) in->pax = ult_cart(atk)->speed[0], in->pay = ult_cart(atk)->speed[1];
        else { f32 sp[2]; ult_sum_speed(atk, sp); in->pax = sp[0], in->pay = sp[1]; }
    }
    in->ai = (s8)entity_index(w, atk);
    if (atk->kind == SM_KIND_ARTICLE && hitbox >= 0 && hitbox < SM_HITBOXES) in->react_add = ult_cart(atk)->hb_react[hitbox];
    else if (atk->kind == SM_KIND_FIGHTER && hitbox >= 0) in->react_add = ult_hit_react_add(atk, (u32)hitbox);   // (the fighter's own set_add_reaction_frame: Hero's jab adds 7)
    // (the rapid jab's boxes stop by the formula though the script sets the no-hitlag argument: claim ult.attack.rapid-hitlag)
    in->no_hitlag = (hb->flags & SM_HBF_NO_HITLAG) != 0 && !rapid_loop(w, atk) && !ridley_drag_attacker(w, atk) && !ult_pikmin_cling_box(atk) && !ult_article_fist_stops_victim(atk);   // (Min Min's fist: ult.tantan.fist-stop; a clinging Pikmin's hit stops both: ult_ft_pikmin_art.inc, claim ult.pikmin.cling-stop)
    in->flinchless = (hb->flags & SM_HBF_FLINCHLESS) != 0;   // ATTACK's flinchless: the damage only, no reaction (the ink's second hitbox; claim ult.hit.flinchless)
    in->pummel = (hb->flags & ULT_HBF_CATCH_ONLY) != 0;
    in->set_weight = (hb->flags & ULT_HBF_SET_WEIGHT) != 0;
    in->height_over = (u8)((hb->flags & ULT_HBF_HEIGHT_MASK) >> ULT_HBF_HEIGHT_SHIFT);
    in->turn = hb_attr_of(atk, hitbox) == H("collision_attr_turn");
    in->paralyze = hb_attr_of(atk, hitbox) == H("collision_attr_paralyze");
    in->sleep = hb_attr_of(atk, hitbox) == H("collision_attr_sleep_ex") ? 1 : hb_attr_of(atk, hitbox) == H("collision_attr_sleep") ? 2 : 0;   // (2: Jigglypuff's song, ult.purin.sing-song)   // (Hero's Snooze, claim ult.brave.sleep-victim)
    in->slip = hb_attr_of(atk, hitbox) == H("collision_attr_slip");   // (Wario's Waft: a tripping box, claim ult.hit.slip-attr)
    if (in->slip && atk->kind == SM_KIND_ARTICLE && hitbox >= 0 && hitbox < SM_HITBOXES && atk->hit.hb[hitbox].damage > 0.0F) in->slip = false;   // (a thrown banana's slip box deals its speed's damage: SLIP_DAMAGE by the trip rate, claim ult.diddy.banana-hit)
    in->curse = hb_attr_of(atk, hitbox) == H("collision_attr_curse_poison");   // (Joker's fire: a damage over time, claim ult.jack.curse)
    if (in->curse && atk->kind == SM_KIND_ARTICLE) {
        const UltArticle *ca = ult_cart(atk);
        in->curse_frames = ca->poison_frames, in->curse_int = ca->poison_int, in->curse_dmg = ca->poison_dmg;
    }
    in->elec = hb_attr_of(atk, hitbox) == H("collision_attr_elec") || in->paralyze;   // (paralysis plays the electric stop, its length its own: claim ult.hit.paralyze)
}

static f32 bitsf(u32 u)
{
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

// An XHit (a contact across the boundary, or through the loopback): Ultimate's own carries its staleness
// and raw damage in native[0..1], its collision attr in native[2..3], and the attacker's rage and facing
// are read as the native path reads them, at resolution (a trade's attacker may have turned, or taken
// damage, in its own resolution first); another game's is taken as described, its kb_mul in place of
// Ultimate's rage.
static void hit_in_xhit(World *w, const XHit *x, UltHitIn *in)
{
    memset(in, 0, sizeof *in);
    Entity *atk = &w->entities[x->attacker];
    in->kbg = x->kbg, in->bkb = x->bkb, in->wkb = x->wkb;
    in->d2 = x->kb_damage;
    in->hitlag_mul = x->hitlag_mul, in->sdi_mul = x->sdi_mul;
    in->angle = x->angle;
    in->ai = x->attacker;
    in->no_hitlag = (x->flags & XHF_NO_HITLAG) != 0;
    if (x->game == SM_GAME_ULTIMATE) {
        f32 s = bitsf(x->native[0]);
        in->dealt = bitsf(x->native[1]) * s;
        in->taken = in->dealt * ult_damage_taken_mul(w);
        in->rage = x->wkb == 0.0F ? ult_rage_mul(w, atk) : 1.0F;
        in->dir = (f32)atk->posture.facing;
        in->elec = ((u64)x->native[3] << 32 | x->native[2]) == H("collision_attr_elec");
        return;
    }
    in->dealt = in->taken = x->damage;   // (the 1v1 multiplier is the attacker's)
    in->rage = x->kb_mul;
    in->dir = -x->dir;
    in->elec = x->element == SM_EL_ELECTRIC;
    in->foreign = 1;
    if (w->rules.xg_hitlag == SM_XG_HITLAG_LONGER) in->hitstop_min = x->hitlag;
}

// ref: Incineroar's Revenge (SPECIAL_LW 479 with DamageModule::set_no_reaction_mode_status on and set_damage_mul_2nd = param_special_lw special_lw_hit_damage_mul): a hit in the window takes
// that share of its damage with no reaction, stops both fighters for the hit's frames x special_lw_hit_stop_mul, logs a bare hit event (no attacker) and turns the fighter into
// SPECIAL_LW_HIT (0x1EB) in the hit's own tick (claim ult.gaogaen.revenge; sp_gaogaen_counter 355).
// The share of a hit's damage the fighter takes: DamageModule::set_damage_mul_2nd (instance float 111: Incineroar's Revenge 0.4, Piranha Plant's Long-Stem Strike charge 0.8, Joker's
// Rebel's Guard) x HitModule::set_defense_mul_status (the status's). The hit's stop, knockback and armour threshold come from the scaled damage, the attacker's stop too (sp_packun_armor_lw:
// Fox's 7.56 tilt takes 6.048 and stops both 8, the plain stop of 6.048; claim ult.armor.damage-mul)
static f32 armor_damage_mul(const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return 1.0F;
    const UltExt *x = ult_cext(e);
    f32 m2 = 1.0F;
    if (!ult_wk_get_float(x, 111, &m2) || !(m2 > 0.0F)) m2 = 1.0F;
    return m2 * (x->def_mul > 0.0F ? x->def_mul : 1.0F);
}

// ref: DamageModule's no-reaction mode (the status's armour: a game script's damage!, set_no_reaction_mode_status): ALWAYS (1) holds against every hit, REACTION_VALUE (2) against a
// knockback of at most the value, DAMAGE_POWER (3, and _COUNT 4) against a damage of at most the value. The damage is the hit's after the staleness and the victim's damage multipliers,
// before the 1v1 multiplier: Kazuya's forward smash (10) holds against Fox's 8.0 down tilt (8.4; 10.08 with the 1v1 1.2), Bowser's up smash (8) does not, Kazuya's up smash (6) not against
// the 6.0 forward tilt (6.3), Piranha Plant's charge (12, x 0.8) holds against the 14.0 forward smash (11.76): sp_demon_armor_fsmash / _usmash, sp_koopa_armor_usmash, sp_packun_armor_lw.
// Claim ult.armor.threshold
static bool armor_holds(const UltExt *x, f32 dealt, f32 kb)
{
    switch (x->nr_mode) {
    case 1: return true;
    case 2: return kb <= x->nr_value;
    case 3: case 4: return dealt <= x->nr_value;
    default: return false;
    }
}

// An armoured fighter's hit (claim ult.armor.hit): the damage into the percent (x the 1v1 multiplier), both fighters stop for the plain formula's frames on the damage, and nothing
// else: no reaction, no launch, no damage log, the status and its motion go on after the stop. The probe logs the bare no-reaction hit (no attacker, no boxes) with the percent added;
// the attacker's side (its stop, its staleness, the status's CHECK_ATTACK) is the plain hit's, from the same event (resolve_attacker). sp_littlemac_armor_fsmash (super armour against
// a 17.64 forward smash: hitlag 14 both, no push), sp_demon_armor_usmash 309, sp_koopa_armor_usmash 573, sp_demon_armor_fsmash 314
static bool armor_hit(World *w, Entity *e, s8 ai, const UltHitIn *in, f32 dealt, f32 taken, f32 kb)
{
    UltExt *x = ult_ext(e);
    if (!x->nr_mode || !armor_holds(x, dealt, kb)) return false;
    e->fighter.percent += taken;
    s32 n = in->no_hitlag ? 0 : hitstop_frames(w, e, dealt, in->hitlag_mul * (in->elec ? bo(w, e, "hitstop_elec_mul") : 1.0F));
    x->stop_damage = n > 0 ? n - 1 : 0;
    x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
    const s8 vi = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_HIT || ev->victim != vi || ev->attacker != ai || ev->mute) continue;
        ev->game[ULT_EV_ARMOR] = 1;
        ev->damage = taken;
        break;
    }
    return true;
}

// K. Rool's belly (claim ult.krool.waist-hit): the marked hit adds its damage (already x param_waist damage_mul) to the percent with no reaction, as an armoured hit;
// the waist's life loses that damage (the half, before the 1v1 ratio) and both fighters stop the waist's frames (ult_krool_waist_hit: hit_stop_frame_min 16 at least, the
// break's longer stop) off the plain formula on it, or the plain formula's for a second hit of one raise. The attacker reads its stop off the event (resolve_attacker).
// sp_krool_belly_absorb 567: Fox's staled forward tilt 5.46 -> 2.73 x 1.2 = 3.276, both stop 16 (hitlag 15); sp_krool_belly_break: 7.35, 6.37 and 5.77 of Fox's
// forward smashes empty the 18.01 (the third breaks; the full 14.7 would at the second, the 1v1 8.82 stops the break 18 frames, not 16)
static void waist_hit(World *w, Entity *e, s8 ai, const UltHitIn *in, f32 dealt, f32 taken)
{
    UltExt *x = ult_ext(e);
    e->fighter.percent += taken;
    s32 n = in->no_hitlag ? 0 : hitstop_frames(w, e, dealt, in->hitlag_mul * (in->elec ? bo(w, e, "hitstop_elec_mul") : 1.0F));
    const s32 nw = ult_krool_waist_hit(w, e, ai >= 0 && ai < w->nentities ? &w->entities[ai] : NULL, dealt, n);
    if (nw > 0) n = nw;
    x->stop_damage = n > 0 ? n - 1 : 0;
    x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
    const s8 vi = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_HIT || ev->victim != vi || ev->attacker != ai || ev->mute) continue;
        ev->game[ULT_EV_ARMOR] = 2;   // (2: the belly's; the attacker stops hitlag_attacker frames)
        ev->hitlag_attacker = n;
        ev->damage = taken;
        break;
    }
}

static bool revenge_hit(World *w, Entity *e, Entity *atk, const UltHitIn *in, f32 dealt, f32 taken)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_SPECIAL_LW || strcmp(ult_char(w, e)->base.name, "gaogaen")) return false;
    f32 mode = 0.0F;
    if (!ult_wk_get_float(x, 110, &mode) || mode == 0.0F) return false;
    const s32 hit_st = 0x1EB;
    if (!ult_lua_has(w, e, hit_st)) return false;
    (void)taken;
    f32 td = dealt * ult_damage_taken_mul(w);   // (the share of the hit (dealt has set_damage_mul_2nd's 0.4 in it: armor_damage_mul), then the 1v1 multiplier: 0.756 x 1.2)
    e->fighter.percent += td;
    // the stop: the plain formula on the share of the damage, then x special_lw_hit_stop_mul on the frames (11 x 1.5 = 16, the trace shows 15 on the hit's tick)
    s32 n = in->no_hitlag ? 0 : (s32)((f32)hitstop_frames(w, e, dealt, in->hitlag_mul) * ult_vl(w, e, "param_special_lw", "special_lw_hit_stop_mul"));
    x->stop_damage = n > 0 ? n - 1 : 0;
    x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
    if (atk->kind == SM_KIND_FIGHTER && atk->game == e->game && n > 0) {
        UltExt *ax = ult_ext(atk);
        ax->stop_hit = n - 1;
        ax->stop_hit_total = n - 1;   // (its motion creeps through the stop, as after a plain hit)
        ax->stop_frame0 = ax->frame;
        ax->stop_age = 0;
        ax->jostle_ignore = (s32)cp(w, atk, "hit_stop_invalid_jostle_frame");
        UltEnergy *j = &ax->en[ULT_KE_JOSTLE];   // (the hit clears the attacker's jostle)
        j->speed[0] = j->speed[1] = 0.0F;
        ax->j_e40 = ax->j_e60 = 0.0F;
    }
    // the hit's contact event becomes the bare hit the probe shows (no attacker, no hitbox, the share of the damage)
    s8 vi = (s8)entity_index(w, e);
    for (u32 i = 0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_HIT || ev->victim != vi || ev->attacker < 0 || &w->entities[ev->attacker] != atk) continue;
        ev->attacker = -1, ev->hitbox = -1, ev->other = -1, ev->damage = td;
        ev->game[ULT_EV_ITEM] = 0, ev->game[ULT_EV_NEWFMT] = 0;
        break;
    }
    ult_change_status(w, e, hit_st);
    return true;
}

// A hit's damage on a fighter (a hitbox's, or a throw's ATK_HIT_ABS): percent, the damage log,
// hitstop, the reaction status and the damage event.
static void apply_hit(World *w, Entity *e, const UltHitIn *in, s8 hitbox, s8 hurtbox, u8 source)
{
    UltExt *x = ult_ext(e);
    ult_slow_slip_end(x);   // (a fighter that Little Mac's Slip Counter slowed leaves the slow when it is hit: ult.littlemac.slip-slow)
    s8 ai = in->ai;
    UltHitIn follow_in;   // (Incineroar's Shoulder / Lariat box carries the no-hitlag flag, yet its hit stops both fighters for the plain formula's frames: claim ult.gaogaen.follow-hit)
    if (in->no_hitlag && source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && ult_gaogaen_follow_pair(w, &w->entities[ai], e)) {
        follow_in = *in;
        follow_in.no_hitlag = false;
        in = &follow_in;
    }
    // K. Rool's belly (ult_krool_waist.c): a box that meets the raised waist shield is marked before the damage (set_damage_mul_2nd's param_waist damage_mul, read by
    // armor_damage_mul below) and lands as a no-reaction hit (waist_hit; claim ult.krool.waist-hit)
    const bool waist = source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && ult_krool_waist_take(w, e, &w->entities[ai], hitbox);
    // the hit's damage (knockback, hitstop) and what the victim's percent takes: the damage log's value,
    // x the 1v1 multiplier (claim ult.hit.1v1-damage). The knockback's percent is the one before the
    // hit plus the unmultiplied damage (the first jab's 25.632025 on and off 1v1)
    f32 dealt = in->dealt * ult_shulk_taken_mul(w, e);   // (Shulk's art scales the hit's damage itself: its stop, knockback and stun come from the scaled value, claim ult.shulk.art-damage)
    f32 taken = in->taken * ult_brave_taken_mul(w, e) * ult_shulk_taken_mul(w, e);   // (the victim's Attack Up: Hero takes 1.2 x)
    {   // (set_damage_mul_2nd and the status's defence: the hit's damage itself, claim ult.armor.damage-mul)
        const f32 am = armor_damage_mul(e);
        // (the share is taken before the 1v1 multiplier: 6.3 x 0.8 x 1.2 = 6.0480003 in the record, not 6.048, sp_packun_armor_lw 324)
        if (am != 1.0F) dealt *= am, taken = dealt * (in->foreign ? 1.0F : ult_damage_taken_mul(w)) * ult_brave_taken_mul(w, e);
    }
    if (x->status == 203) dealt *= cp(w, e, "damage_ice_damage_dec_mul"), taken *= cp(w, e, "damage_ice_damage_dec_mul");   // (the frozen fighter takes half of every hit's damage and hit stop; status_Ice's set_damage_mul, claim ult.trail.ice-freeze)
    // (Egg Lay's egg takes param_special_n damage_mul of every hit: the egg's own branch below, ult_yoshi_egg_hit; claim ult.yoshi.egg-hit)
    // Inkling's ink (claim ult.inkling.ink-damage): the damage of each bullet grows with the ink the earlier ones left on the victim (1 + ink / 360 with the ink read up to 180: the
    // damage of the sixteenth hit and on is 1.5 x; the bullets add 12 a hit up to the 300 of any ink, claim ult.inkling.ink-fade)
    // Her own attacks take the same multiplier (sp_inkling_ink_melee: the jab's 2.52 is 3.22 with 100 ink on Fox; claim ult.inkling.ink-melee)
    f32 ink_kbd = 0.0F;   // (the knockback's percent term keeps the damage without the ink: sp_inkling_ink_melee 546, 112.21 where the inked damage gives 117.93)
    // (and her throws: the forward throw's box inks a clean Fox 80 (set_ink_value after FLAG_INK_SUCCESS, 529) and the throw's hit at the release, 538, deals 4.62 for 3.78 = x (1 + 80 / 360):
    // sp_inkling_m_grab_f; claim ult.r7.inkling-throw-ink)
    if (ai >= 0 && ai < w->nentities && (source == SM_HSRC_HIT || source == SM_HSRC_THROW) && x->ink_on_me > 0.0F && ult_ink_attacker(w, &w->entities[ai])) {
        f32 m = 1.0F + ult_ink_level(x) / 360.0F;
        ink_kbd = dealt;
        dealt *= m;
        taken = dealt * ult_damage_taken_mul(w);   // (the ink comes before the 1v1 multiplier: the last bit of the percent)
    }
    if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && w->entities[ai].art.kind == ULT_WK_INKLING_INKBULLET && source == SM_HSRC_HIT) {
        ult_meters_ink(x, ult_vl(w, &w->entities[ai], "param_inkbullet", "ink"), 300.0F);   // (param_private paint_life, the cap of any ink: ult_meters_ink)
    }
    // the Roller's boxes ink the fighter they hit by their script's set_ink_value (ult_article.c, UltArticle.pkw[3] in tenths; claim ult.inkling.roller-ink-hit)
    if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && (w->entities[ai].art.kind == ULT_WK_INKLING_ROLLER || w->entities[ai].art.kind == ULT_WK_INKLING_SPLASH) && source == SM_HSRC_HIT &&
        ult_cart(&w->entities[ai])->pkw[3] > 0)
        ult_meters_ink(x, (f32)ult_cart(&w->entities[ai])->pkw[3] / 10.0F, 300.0F);
    // Inkling's own boxes with AttackModule::set_ink_value (her smash attacks: 100, 120, 120) ink the fighter they hit (sp_inkling_ink_melee; claim ult.inkling.ink-melee)
    if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_FIGHTER && hitbox >= 0 && source == SM_HSRC_HIT && w->entities[ai].game == SM_GAME_ULTIMATE)
        ult_meters_ink(x, ult_hit_ink_value(&w->entities[ai], (u32)hitbox), ult_vl(w, &w->entities[ai], "param_private", "paint_life"));
    if (source == SM_HSRC_HIT) ult_reflet_drain_note(w, e, ai, dealt);   // (Nosferatu's heal gathers what the drain deals: ult_ft_reflet.c)
    ult_meters_damage(w, e, ai >= 0 && ai < w->nentities ? (w->entities[ai].kind == SM_KIND_ARTICLE ? ult_article_credit_fighter(w, &w->entities[ai]) : &w->entities[ai]) : NULL, taken);   // (Joker's gauge, Kazuya's rage pool: ult_meters.c)
    // (a weapon's hit reaches its owner's hit handler with the damage it deals before the 1v1 multiplier cut to a whole number: Cloud's Blade Beam, 6.3 -> 6 fresh and 5.46 -> 5 stale,
    // sp_cloud_limit_special; claim ult.cloud.limit-weapon-add, ult_meters.c)
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && hitbox >= 0 && hitbox < SM_HITBOXES) {
        Entity *own = (Entity *)ult_article_credit_fighter(w, &w->entities[ai]);
        if (own) ult_meters_hit(w, own, e, (f32)(s32)in->dealt, false);
    }
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities) ult_edge_owa_hit(w, e, w->entities[ai].kind == SM_KIND_ARTICLE ? ult_article_credit_fighter(w, &w->entities[ai]) : &w->entities[ai], dealt, taken);   // (One-Winged Angel's end point: ult_edge_owa.c)
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_FIGHTER) ult_wario_bite_heal(w, &w->entities[ai], e);   // (Chomp's bite heals Wario: ult_ft_wario.c)
    f32 p_after = e->fighter.percent + taken;
    // Mega Man's Crash Bomber in flight (claim ult.rockman.crashbomb-touch; sp_rockman_art 523): its box deals 0 and the game logs no hit and shows no reaction; the fighter it touches stops for the
    // hit's frames (hitlag 4 in the record) and the bomb sticks to it. The article's own hit (ult_ft_rockman_art_crashbomb.inc) does the rest.
    if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && w->entities[ai].art.kind == ULT_WK_ROCKMAN_CRASHBOMB && dealt <= 0.0F && source == SM_HSRC_HIT) {
        // (the record shows 4, 3, 2, 1 for the four ticks after it: the stop is 5 whatever the formula gives; Tier 4, a fit of the one hit. A crouching victim's is 3 = 5 x hit_stop_squat_mul 0.67,
        // sp_rockman_cb_crouch 521: claim ult.rockman.crashbomb-touch)
        s32 cstop = 5;
        if (x->status >= UST_SQUAT && x->status <= UST_SQUAT_RV) cstop = (s32)(5.0F * cp(w, e, "hit_stop_squat_mul"));
        x->stop_damage = cstop - 1;
        x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
        return;
    }
    // Bayonetta in a dodge (53f, claim ult.bayonetta.dodge-bat): half the damage as a bare hit, no stop, BATWITHIN, the attacker slowed
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && ult_bayo_batwithin_hit(w, e, &w->entities[ai], taken, (s8)ai)) return;
    // Mythra in a dodge's first frames (claim ult.elight.foresight): Foresight, the same bare half hit, the attacker slowed, the dodge restarted intangible
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && ult_elight_foresight_hit(w, e, &w->entities[ai], taken, (s8)ai)) return;
    // Incineroar's Shoulder / Lariat box on the fighter flying back to him (claim ult.gaogaen.follow-hit, sp_gaogaen_whip_la 417): the percent takes the damage, both stop for the hit's frames, the
    // probe logs a bare no-reaction hit, and the held fighter goes on to SWING_GAOGAEN_SHOULDER / _LARIAT in the same record
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && ult_gaogaen_follow_hit(w, &w->entities[ai], e) && ult_cext(&w->entities[ai])->status == 482) {
        e->fighter.percent = p_after;
        s32 n = hitstop_frames(w, e, dealt, in->hitlag_mul);   // (the box carries the no-hitlag flag; the stop is the plain formula's all the same)
        HitEvent *nev = NULL;
        for (u32 i = 0; i < w->hitlog.n && !nev; i++)
            if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].attacker == ai && w->hitlog.ev[i].victim == (s8)entity_index(w, e)) nev = &w->hitlog.ev[i];
        if (!nev) nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
        if (nev) {
            nev->attacker = -1;
            nev->hitbox = -1;
            nev->other = -1;
            nev->damage = taken;
            nev->source = SM_HSRC_THROW;
        }
        ult_gaogaen_follow_taken(w, &w->entities[ai], e);
        x->stop_damage = n > 0 ? n - 1 : 0;
        if (n > 1) x->nana_slow_last = 1.0F - (f32)(n - 1) / (4.0F * (f32)n) + 0.0001F;   // (the held fighter's first step after the stop is shortened by the holder's creep: 0.8001 at 422 of sp_gaogaen_whip_la; claim ult.gaogaen.failure-first-step)
        if (n > 0) {   // (the holder stops for the same frames, its motion creeping through them)
            UltExt *ax = ult_ext(&w->entities[ai]);
            ax->stop_hit = ax->stop_hit_total = n - 1;
            ax->stop_frame0 = ax->frame;
            ax->stop_age = 0;
            ax->jostle_ignore = (s32)cp(w, &w->entities[ai], "hit_stop_invalid_jostle_frame");
            UltEnergy *j = &ax->en[ULT_KE_JOSTLE];
            j->speed[0] = j->speed[1] = 0.0F;
            ax->j_e40 = ax->j_e60 = 0.0F;
        }
        return;
    }
    // Kazuya's Rage Drive, the ground impact: its catch-only box 0 (11.5 x the rage's 1.1) meets the fighter he holds (DEMON_DIVED) as a bare no-reaction hit: the percent takes it, both stop for
    // the hit's frames (19 in the record), the probe logs a hit with no attacker and no_reaction, and the held fighter stays held until the throw (claim ult.demon.rage-drive; sp_demon_w38_rage_lw 509)
    // Wario's Chomp is the same bare hit: the bite's box on the fighter in his mouth (BITTEN_WARIO 238), the bitten one held on (sp_wario_pt_chomp_heal 354: hitlag 6 on both, no_reaction;
    // claim ult.wario.bite-heal)
    const bool wario_bite = source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && x->status == 238 && x->captured_by == ai && w->entities[ai].kind == SM_KIND_FIGHTER &&
                            ult_cext(&w->entities[ai])->status == 0x1E4 && !strcmp(ult_char(w, &w->entities[ai])->base.name, "wario");
    if (wario_bite || (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && hitbox == 0 && x->status == 458 && x->captured_by == ai && ult_cext(&w->entities[ai])->status == 512)) {
        e->fighter.percent = p_after;
        s32 n = hitstop_frames(w, e, dealt, in->hitlag_mul);
        HitEvent *nev = NULL;
        for (u32 i = 0; i < w->hitlog.n && !nev; i++)
            if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].attacker == ai && w->hitlog.ev[i].victim == (s8)entity_index(w, e)) nev = &w->hitlog.ev[i];
        if (!nev) nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
        if (nev) {
            nev->attacker = -1;
            nev->hitbox = -1;
            nev->other = -1;
            nev->damage = taken;
            nev->source = SM_HSRC_THROW;
        }
        x->stop_damage = n > 0 ? n - 1 : 0;
        x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
        if (n > 0) {
            UltExt *ax = ult_ext(&w->entities[ai]);
            ax->stop_hit = ax->stop_hit_total = n - 1;
            ax->stop_frame0 = ax->frame;
            ax->stop_age = 0;
            // the Rage Drive asks for the critical cut-in on every impact (Demon.request_critical_hit_cut_in in the ground status's loop, param_attack_rage critical_frame 36, slow rate 4): Kazuya's
            // stop ends with the cut-in, 10 ticks after the hit with a half step on the release (sp_demon_w38_rage_lw 519: 1.1125 -> 1.6125 -> 2.0001); mechanism of ult_damage_critical.inc
            s32 cf = wario_bite ? 0 : (s32)ult_param_hash(w, &w->entities[ai], H("param_attack_rage"), H("critical_frame")), cr = wario_bite ? 0 : (s32)ult_param_hash(w, &w->entities[ai], H("param_attack_rage"), H("critical_slow_rate"));
            if (cf > 1 && cr > 0) {
                s32 c = cf - 1, k = 0;
                while (c > 0 && k < 250) { c = c > cr ? c - cr : c - 1; k++; }
                ax->ko_cut = (u8)(0x80 | (k > 1 ? k - 1 : 0));   // (one sample: the release comes the 10th tick after the hit for k = 11; fitted)
            }
        }
        return;
    }
    // Ridley's Skewer (SPECIAL_LW, the tip boxes 0 and 1): the hit impales (a catch with the damage taken as a bare no-reaction hit): the victim goes to STABBED_RIDLEY, Ridley's script turns to
    // SPECIAL_LW_FINISH a tick later (the flag the catch raises); claim ult.ridley.skewer-catch. Its second stage (STABBED_DAMAGE, the throw) is open
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && (hitbox == 0 || hitbox == 1) && x->captured_by < 0 && !ult_special_victim(x->status) && ridley_skewer_attacker(w, &w->entities[ai]) &&
        ult_special_catch(w, &w->entities[ai], entity_index(w, e), 0x173u)) {   // (STABBED_RIDLEY 371)
        e->fighter.percent = p_after;
        HitEvent *nev = NULL;   // (a bare hit: no attacker, no hitbox; the probe shows no_reaction: the box's own hit event is rewritten)
        for (u32 i = 0; i < w->hitlog.n && !nev; i++)
            if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].attacker == ai && w->hitlog.ev[i].victim == (s8)entity_index(w, e)) nev = &w->hitlog.ev[i];
        if (!nev) nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
        if (nev) {
            nev->attacker = -1;
            nev->hitbox = -1;
            nev->other = -1;
            nev->damage = taken;
            nev->source = SM_HSRC_THROW;
        }
        return;
    }
    // Terry's Buster Wolf (SUPER_SPECIAL2, the punch's ATTACK): the hit catches (ult_ft_dolly.c, claim ult.dolly.buster-catch); the damage is taken as a bare no-reaction hit
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && x->captured_by < 0 && !ult_special_victim(x->status) && ult_dolly_buster_hit(w, &w->entities[ai], e, entity_index(w, e))) {
        e->fighter.percent = p_after;
        HitEvent *nev = NULL;
        for (u32 i = 0; i < w->hitlog.n && !nev; i++)
            if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].attacker == ai && w->hitlog.ev[i].victim == (s8)entity_index(w, e)) nev = &w->hitlog.ev[i];
        if (!nev) nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
        if (nev) {
            nev->attacker = -1;
            nev->hitbox = -1;
            nev->other = -1;
            nev->damage = taken;
            nev->source = SM_HSRC_THROW;
        }
        return;
    }
    if (source == SM_HSRC_THROW && ult_special_victim(x->status) && x->captured_by >= 0 && x->status != 0x1AE && x->status != 0xEF && x->status != 0x183) {   // (Buster Wolf's final hit launches: its throw's ATK_HIT_ABS is a plain damage hit, sp_dolly_w47f_buster 407; so does the throw of Chomp's BITE_END on BITTEN_WARIO_END 0xEF, sp_wario_w55c_chomp_air: DAMAGE_FLY at 481)
        // the throw's hit (ATK_HIT_ABS) on the victim of a special catch (Flame Choke's slam): the percent takes it and nothing else changes (the probe logs a hit with no_reaction; the
        // holder's script then puts the victim into DAMAGE_FALL by a command, ult_special_catch_command; claim ult.catch.hold-hit)
        e->fighter.percent = p_after;
        HitEvent *nev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));   // (a bare hit: no attacker, no hitbox)
        if (nev) {
            nev->hitbox = -1;
            nev->other = -1;
            nev->damage = taken;
            nev->source = source;
        }
        return;
    }
    // (the Mii Brawler's Counter Throw, COUNTER_THROWN 0x183: game_speciallw3throw's ATK_HIT_ABS of its THROW launches; claim ult.mii.counters)
    if (source == SM_HSRC_THROW && (x->status == 0x1AE || x->status == 0xEF || x->status == 0x183) && x->captured_by >= 0 && x->captured_by < w->nentities) {
        // the launching throw hits of Buster Wolf and of Chomp's BITE_END end the hold: the fighter flies free (left held, it stayed out of everyone's reach but its holder's for
        // the rest of the match, through its KO and respawn too; PB-U-KIRBY's capture survey). Claim ult.catch.launch-release
        UltExt *xg = ult_ext(&w->entities[x->captured_by]);
        if (xg->catch_target == (s8)entity_index(w, e)) xg->catch_target = -1;
        x->captured = 0;
        x->captured_by = -1;
    }
    const bool pikmin_throw_hit = in->pummel && source == SM_HSRC_HIT && x->status == UST_THROWN && ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && !ult_pikmin_chain_thrower(w, &w->entities[ai]) && !ult_pickel_piston_thrower(w, &w->entities[ai], e);   // (the Chain's throw box on the thrown fighter: damage and stop, no reaction, no damage event; ult.pikmin.chain-throw-box)
    const bool zap_hit = in->pummel && source == SM_HSRC_HIT && x->status == UST_THROWN && ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_FIGHTER && (!strcmp(ult_char(w, &w->entities[ai])->base.name, "pichu") || ult_back_zap(w, &w->entities[ai]));   // (Pyra's and Mythra's back throw box at frame 14 is the same: a no-reaction hit on the thrown fighter, sp_elight_nrm_grab_b 535; claim ult.w52a.thrown-zap)   // (a catch-only box of the thrower's own throw script: Pichu's forward-throw zaps, damage and no reaction, a bare hit in the log; claim ult.pichu.throw-zap)
    if (in->pummel && source == SM_HSRC_HIT && (x->status != UST_THROWN || pikmin_throw_hit || zap_hit)) {
        // a pummel (claim ult.grab.pummel): the held fighter takes the damage, both stop, no reaction; CaptureDamage restarts its motion
        e->fighter.percent = p_after;
        s32 n = in->no_hitlag ? 0 : hitstop_frames(w, e, dealt, in->hitlag_mul * (in->elec ? bo(w, e, "hitstop_elec_mul") : 1.0F));   // (an electric pummel stops 1.5 x as long: Pichu's, sp_pichu_w42e_grab 426, 13 for 8; claim ult.pichu.pummel-elec)
        x->stop_damage = n > 0 ? n - 1 : 0;
        if (x->status == 0xF0) x->stop_damage = 0;   // (CLUNG_DIDDY: the fighter Monkey Flip clings to takes the scratch with no stop of its own, Diddy alone shows it: sp_diddy_s_hit 402; claim ult.diddy.cling-pose)
        x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
        if (!ult_special_victim(x->status) && !pikmin_throw_hit && !zap_hit) ult_change_status(w, e, UST_CAPTURE_DAMAGE);   // (a special catch's victim keeps its own status: Falcon's cling takes the hit, sp_captain_dive_hit 341)
        return;
    }
    if (source == SM_HSRC_HIT && x->status == 0xF4) {   // (Egg Lay's egg: the share of the damage, its stop from that share, the clatter; no reaction. Claim ult.yoshi.egg-hit)
        const f32 m = ult_yoshi_egg_damage_mul(w, e);
        const s32 n = in->no_hitlag ? 0 : hitstop_frames(w, e, dealt * m, in->hitlag_mul);
        if (ult_yoshi_egg_hit(w, e, taken, taken * m, (f32)n)) {   // (the clatter takes the percent's damage before the share: damage_add_)
            const s8 vi = (s8)entity_index(w, e);
            for (u32 i = 0; i < w->hitlog.n; i++)   // (the hit event shows the share taken: 12.8898 of 19.53, sp_yoshi_pbn2_egg_smash 465)
                if (w->hitlog.ev[i].kind == SM_HEV_HIT && w->hitlog.ev[i].victim == vi && w->hitlog.ev[i].attacker == ai) w->hitlog.ev[i].damage = taken * m;
            return;
        }
    }
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && revenge_hit(w, e, &w->entities[ai], in, dealt, taken)) return;
    // the Focus Attack's attribute (collision_attr_saving, Ken's _ken): the formula's percent part (before the +18) is 0.8838 x (fitted from sp_ryu_focus / focus1 / focus3: the three levels give 0.8845, 0.8838,
    // 0.8827; claim ult.ryu.focus-kb)
    g_kb_inner_mul = (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && (hb_attr_of(&w->entities[ai], hitbox) == H("collision_attr_saving") || hb_attr_of(&w->entities[ai], hitbox) == H("collision_attr_saving_ken"))) ? 0.8838F : 1.0F;
    f32 kb = knockback(w, e, e->fighter.percent + (in->kbd > 0.0F ? in->kbd : ink_kbd > 0.0F ? ink_kbd : dealt), in->d2, in->kbg, in->bkb, in->wkb, in->rage, in->set_weight || in->paralyze);   // (a paralysis hit takes the set-weight knockback: the Paralyzer's 68.4 and 34.1 are the formula at weight 100, sp_szerosuit_para_hit; claim ult.szerosuit.paralyzer-weight)
    g_kb_inner_mul = 1.0F;
    if (source == SM_HSRC_HIT && in->flinchless && ai >= 0 && ai < w->nentities && ult_cext(&w->entities[ai])->status == 477 && !strcmp(ult_char(w, &w->entities[ai])->base.name, "gaogaen")) kb *= 1.013441F;   // (Alolan Whip's lash pushes 1.0134 x the formula's, x and y alike: sp_gaogaen_whip_rope / _afox 363, 1.2968 for 1.2796; fitted, claim ult.gaogaen.lash-push)
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && w->entities[ai].art.kind == ULT_WK_DIDDY_BANANA) kb *= 0.8F;   // (the thrown banana's trip pushes 0.8 x its bkb 50: knockback 40, launch 0.96, sp_diddy_banana_trip 450 and _throw 634; fitted, the item's code is not read: claim ult.diddy.banana-hit)
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && hb_attr_of(&w->entities[ai], hitbox) == H("collision_attr_bury")) kb *= 0.99094058F;   // (a bury hit's knockback is 0.99094 x the formula's: sp_donkey_side 346, 50.7721 against 51.2363; the cause is not found, the one hit fits; claim ult.dk.headbutt-bury)
    kb *= ult_brave_blown_mul(w, e) * ult_shulk_blown_mul(w, e);   // (the victim's Speed Up: Hero is blown 1.1 x as far)
    // ref: ICE (status_Ice: set_reaction_mul_2nd(damage_ice_damage_reaction_dec_mul) and set_damage_mul(damage_ice_damage_dec_mul) in its init): a hit on a frozen fighter takes a quarter of the
    // formula's knockback and half its damage (a set-knockback hit keeps its own); claim ult.trail.ice-freeze, sp_trail_thunder_hit 598 .. 604. The quarter is the status's
    // DamageModule::set_reaction_mul_2nd (UltExt.react_mul2, cleared with the status), so any status's that calls it
    if (source == SM_HSRC_HIT && x->react_mul2 > 0.0F && in->wkb == 0.0F) kb *= x->react_mul2;
    // ref: common.prc squat_damage_reaction_mul (0.85) and hit_stop_squat_mul (0.67): a crouching victim on the floor (the squat statuses) takes the knockback and the stop of its crouch cancel (claim
    // ult.hit.crouch-cancel; the Punch on a crouching Fox, sp_captain_ko_punchcr 379: knockback 225.2 for the standing 264.9, hitlag 19 for 29)
    bool crouch = source == SM_HSRC_HIT && e->situation == SM_GROUND && x->status >= UST_SQUAT && x->status <= UST_SQUAT_RV;
    if (crouch) kb *= cp(w, e, "squat_damage_reaction_mul");
    if (waist) { waist_hit(w, e, ai, in, dealt, taken); return; }   // (K. Rool's belly took it: claim ult.krool.waist-hit)
    if (source == SM_HSRC_HIT && kb > 0.0F && !in->sleep && !in->slip && armor_hit(w, e, ai, in, dealt, taken, kb)) return;   // (the status's armour holds: claim ult.armor.hit)
    if (in->vtn > 0 && in->wkb <= 0.0F) kb = 25.0F + 2.5F * (f32)in->vtn;   // (the pull's knockback is 25 + 2.5 per carried frame, the stun vtn + 10: Luigi's Cyclone, 9 frames on the ground 47.5 and 8 in the air 45 (sp_luigi_down_hit 362, sp_luigi_cyclone_mash 382), Byleth's up smash and up tilt, 8 frames, 45 (sp_master_usmash 371, sp_master_uhit_w41f_lie 383); claims ult.hit.vec-target, ult.hit.pull-knockback-byleth)
    // (the pull's knockback is the same for every hitbox of Luigi's Cyclone, 25 / 60 / 85 base alike, all wkb 0: sp_luigi_ground; the Parasol's pull (wkb 80) takes the formula's 82.86, sp_peach_uphit 378: pinned only without a weight-based knockback, a fit; claim ult.hit.vec-target)
    // Hero's Snooze (collision_attr_sleep_ex, claim ult.brave.sleep-victim): a fighter on the floor falls asleep: no damage, no hit event, no stop; DAMAGE_SLEEP_START for its motion, then DAMAGE_SLEEP.
    // The game's own statuses (no lua); sp_brave_art 804 .. 959
    if (in->sleep && source == SM_HSRC_HIT && e->situation == SM_GROUND) {
        if (in->sleep == 2 && (x->status == 98 || x->status == 99)) return;   // (a singing fighter is not put to sleep again by the song's later frames)
        ult_change_status(w, e, in->sleep == 2 ? 98 : UST_DAMAGE_SLEEP_START);   // (the song: DAMAGE_SONG_START 98 .. DAMAGE_SONG 99 .. DAMAGE_SONG_END 101)
        return;
    }
    if (in->slip && source == SM_HSRC_HIT && slip_attr_hit(w, e)) {   // (a standing victim trips with no damage, no event and no stop: claim ult.hit.slip-attr)
        // the lying banana's slip boxes are ATTACK_LR_CHECK_POS: the tripped fighter faces it (Fox rolling right over it at 1.298 turns to -1, sp_diddy_banana_trip 506; claim ult.diddy.banana-lie)
        if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && w->entities[ai].art.kind == ULT_WK_DIDDY_BANANA)
            e->posture.facing = w->entities[ai].posture.pos.x < e->posture.pos.x ? -1 : 1;
        return;
    }
    if (in->curse && source == SM_HSRC_HIT) ult_curse_start(w, e, in->curse_frames, in->curse_int, in->curse_dmg);
    if (in->turn && source == SM_HSRC_HIT) {
        // Mario's cape (collision_attr_turn, claim ult.hit.turn): the victim takes no damage and no reaction, it turns round three ticks later; the
        // attacker stops for the hit's frames. The event still carries the launch the hit would have (reversed) with knockback 0.
        f32 ang = launch_angle_deg(w, e, in->angle, kb);
        f32 speed = kb * bo(w, e, "damage_speed_mul"), sn, cs;
        f32 lim = bo(w, e, "damage_speed_limit");
        if (speed > lim) speed = lim;
        sincos_deg(ang, &sn, &cs);
        x->turn_wait = 3;
        // (the game: the victim takes the damage to its percent, stands frozen for the stop with no hitlag shown, pushed along the floor by the damage_no_stop
        // energy at the launch's x, braking by ground_brake; sp_mario_side 392 ..)
        e->fighter.percent = p_after;
        {
            s32 an = in->no_hitlag ? 0 : hitstop_frames(w, e, dealt, in->hitlag_mul), vn = an - 2;   // (Mario stops 10 ticks, Fox 8: fitted, claim ult.hit.turn)
            x->stop_damage = vn > 0 ? vn - 1 : 0;
            x->stop_quiet = 1;
            ult_energy_enable(e, ULT_KE_CONTROL_NO_STOP, true);
        }
        ult_energy_reset(w, e, ULT_KE_DAMAGE_NO_STOP, 0, -in->dir * speed * cs, 0.0F);
        ult_energy_enable(e, ULT_KE_DAMAGE_NO_STOP, true);
        HitEvent *tev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
        if (tev) {
            tev->hitbox = hitbox;
            tev->angle = in->angle;
            tev->damage = taken;
            tev->knockback = 0.0F;
            tev->launch_angle = ang * (ULT_PI / 180.0F);
            tev->launch = (Vec2){ -in->dir * speed * cs, speed * sn };
            tev->hitlag = 0;
            s32 n = in->no_hitlag ? 0 : hitstop_frames(w, e, dealt, in->hitlag_mul);
            tev->hitlag_attacker = n > 0 ? n - 1 : 0;
            tev->source = source;
        }
        return;
    }
    // no knockback, no reaction (claim ult.hit.no-reaction; the probe: Fox's laser adds its damage to
    // the percent and leaves the damage log, the status, hitstop and hitstun alone)
    if (in->flinchless && kb > 0.0F && source == SM_HSRC_HIT) {
        // ATTACK's flinchless (claim ult.hit.flinchless; sp_inkling_ink_hit): the damage is taken and the damage energy takes the hit's launch at once, but there is no reaction: the
        // status, the hitstun, the damage log and the hitstop are left alone
        f32 fang = launch_angle_deg(w, e, in->angle, kb);
        f32 fspeed = kb * bo(w, e, "damage_speed_mul"), flim = bo(w, e, "damage_speed_limit"), fsn, fcs;
        if (fspeed > flim) fspeed = flim;
        if (e->situation == SM_GROUND && fang == 0.0F && in->angle == 361) fspeed = fspeed * bo(w, e, "damage_angle_ground_zero_speed_mul");
        sincos_deg(fang, &fsn, &fcs);
        // (ATTACK_LR_CHECK_POS runs it away from the attacker's place here too: Luigi's Cyclone's windbox (angle 180) on Mario 0.17 behind him draws him in, fx sweep luigi db 3209;
        // the facing made it push him out, divergence ult.luigi.cyclone-pull-side, now closed)
        f32 fvx = (in->dirl != 0.0F ? in->dirl : in->dir) * (fspeed * fcs), fvy = fspeed * fsn;
        if (in->pull && in->angle == 366) {   // an article's 366 box (Hero's strong Explosion): the launch runs from the hip to the box's centre (claim ult.hit.pull)
            Vec3 hip;
            if (ult_joint_world(w, e, H("hip"), &hip)) {
                f32 dx = in->pbx - hip.x, dy = in->pby - hip.y, dz = in->pbz - hip.z, len = sm_sqrtf(dx * dx + dy * dy + dz * dz);
                if (len > 0.00001F) fvx = fspeed * dx / len, fvy = fspeed * dy / len;
                if (e->situation == SM_GROUND) fvy = 0.0F;   // (a victim on the floor is pulled along it: the game's damage speed has no y, sp_brave_m4 2357 .. 2371)
            }
        }
        if (e->situation == SM_GROUND && fvy < 0.0F) fvy = 0.0F;   // (a flat launch below the floor shows no y either: Incineroar's lash, angle 350, sp_gaogaen_whip_rope 363)
        if (e->situation == SM_GROUND && fvy > 0.0F && fvy <= sm_absf(fvx) * 2.75F) fvy = 0.0F;   // (a flat launch slides a victim on the floor and shows no y: Dark Pit's Guardian Orbitars, sp_pitb_art 627; the steep ones lift it: damage_update)
        e->fighter.percent = p_after;
        x->dlog.hold = 0;   // (the suction replaces the pull's speed and brakes as a launch does)
        ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, fvx, fvy);
        ult_energy_enable(e, ULT_KE_DAMAGE, true);
        return;
    }
    // ref: Villager's firework (claim ult.w53b.firework-hit; sp_murabito_nrm_usmash_dsmash_ftilt 475 .. 490): its small boxes on a victim already flying in hitstun take the damage and the victim's hit stop
    // and leave the reaction, the launch and the damage log alone (the probe's `hit` event with no_reaction and no `damage` event)
    // ref: common.prc damage_speed_composition_speed / _rate_min / _rate_max (claim ult.w55b.firework-compose): a firework hit whose reaction (kb x damage_frame_mul) is longer than the victim's remaining hit stun
    // is an ordinary hit (the burst at 25 and 70 percent: hit stun 46 and 67 against 40, below). A shorter one keeps the status and COMPOSES its launch with the damage energy's: with the new speed (kb x
    // damage_speed_mul) at least rate_min (0.5) of the old, the two vectors are mixed with the old one's weight 1 / (1 + rate), rate = new / old held to rate_max (0.9); the mix gives the direction and the old length
    // stays (3.895247 before and after the burst at 11 percent; the lifted damage transactor, main+0x405200, ends in Kinetic.add_speed_outside(4, v)); fitted to 15 hits of three recordings
    // (PB-W-U-DESYNC3: not the firework's alone: any article's hit (a weapon's box) on a victim in a damage status whose launch still runs at damage_speed_composition_speed (2.0) or more and
    // whose remaining hit stun is longer than the hit's reaction: the FX sweep's 86 game traces, 950 hits on victims in a damage status, none against it (Squirtle's and Ivysaur's water / seeds, the
    // Aegis' blades, the firework; the second water hit at 1.98 is an ordinary one, pzenigame nb_air 3503; an equal reaction is an ordinary hit, Sephiroth's / Mewtwo's 31 / 29; so is a hit on a victim still in the stop of the hit before, Hero's two-hit spell, sp_brave_m16 801 / 802); claim ult.hit.article-compose)
    const UltEnergy *dq = &x->en[ULT_KE_DAMAGE];
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && damage_status(x->status) &&
        (w->entities[ai].art.kind == ULT_WK_MURABITO_FIREWORK ? (f32)(s32)(kb * bo(w, e, "damage_frame_mul")) <= x->reaction_frame :
         x->stop_damage <= 0 && (f32)(s32)(kb * bo(w, e, "damage_frame_mul")) < x->reaction_frame && sm_sqrtf(dq->speed[0] * dq->speed[0] + dq->speed[1] * dq->speed[1]) >= cp(w, e, "damage_speed_composition_speed"))) {
        const f32 sp_new = kb * bo(w, e, "damage_speed_mul");
        UltEnergy *de = &x->en[ULT_KE_DAMAGE];
        const f32 l0 = sm_sqrtf(de->speed[0] * de->speed[0] + de->speed[1] * de->speed[1]);
        const f32 rho = l0 > 0.0F ? sp_new / l0 : 0.0F, rmin = cp(w, e, "damage_speed_composition_rate_min"), rmax = cp(w, e, "damage_speed_composition_rate_max");
        if (rho >= rmin) {   // (the new speed is at least damage_speed_composition_rate_min of the old: the small boxes at 70 percent 0.508, at 25 percent 0.483: not composed)
            f32 sn, cs;
            sincos_deg(launch_angle_deg(w, e, in->angle, kb), &sn, &cs);
            const f32 nx = (in->dirl != 0.0F ? in->dirl : in->dir) * sp_new * cs, ny = sp_new * sn;
            const f32 wo = 1.0F / (1.0F + (rho > rmax ? rmax : rho));   // (the old weight: 0.595 for the burst, 0.663 for the small boxes)
            const f32 mx = de->speed[0] * wo + nx * (1.0F - wo), my = de->speed[1] * wo + ny * (1.0F - wo), lm = sm_sqrtf(mx * mx + my * my);
            if (lm > 0.0F && l0 > 0.0F) {
                de->speed[0] = mx * (l0 / lm);
                de->speed[1] = my * (l0 / lm);
            }
        }
        e->fighter.percent = p_after;
        s32 fn = hitstop_frames(w, e, dealt, in->hitlag_mul);
        x->stop_damage = fn > 0 ? fn - 1 : 0;
        return;
    }
    if (kb <= 0.0F && source == SM_HSRC_HIT) {
        e->fighter.percent = p_after;
        if (ai >= 0 && ai < w->nentities && ult_pikmin_cling_box(&w->entities[ai])) {
            // a clinging Pikmin's bite (no knockback): the formula's stop for both, the victim's shortened by special_s_cling_damage_hit_stop_dec (hitstop 7 for 2.52: Fox 2, the Pikmin 6; claim ult.pikmin.cling-stop)
            // (the yellow one's electric attribute lengthens its own stop by hitstop_elec_mul and not the victim's: Fox 2 and the Pikmin 9 against 2 and 6, sp_pikmin_hit 670)
            s32 n = hitstop_frames(w, e, dealt, in->hitlag_mul);
            s32 na = in->elec ? hitstop_frames(w, e, dealt, in->hitlag_mul * bo(w, e, "hitstop_elec_mul")) : n;
            x->stop_damage = ult_pikmin_cling_victim_stop(w, &w->entities[ai], n);
            x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
            ult_art(&w->entities[ai])->hitlag = na > 0 ? na - 1 : 0;
        }
        return;
    }
    f32 ang = launch_angle_deg(w, e, in->angle, kb);
    // ice (collision_attr_ice) on a fighter standing on the floor launches 10 degrees steeper than its box (Blizzard's 70 degree shard: 80, the ice block's first hit, sp_trail_thunder_hit 595; a fit from the one
    // recording, claim ult.trail.ice-freeze; the name damage_angle_ground_add reads 0 in battle_object.prc)
    if (source == SM_HSRC_HIT && e->situation == SM_GROUND && in->angle != 361 && ai >= 0 && ai < w->nentities && hb_attr_of(&w->entities[ai], hitbox) == H("collision_attr_ice")) ang += 10.0F;
    f32 speed = kb * bo(w, e, "damage_speed_mul");
    // (no damage_speed_limit (8.3) here: the game launches at kb x 0.03 uncapped up to the recorded 9.98, Falcon's smashes on Fox at kb 290 .. 333, sp_captain_ko_fs130 .. fsc60; claim ult.hit.launch-uncapped)
    if (e->situation == SM_GROUND && ang == 0.0F && in->angle == 361) speed = speed * bo(w, e, "damage_angle_ground_zero_speed_mul");   // (the Sakurai angle's: a hitbox of angle 0 launches at the full speed, Samus's missile in sp_samus_missile_n; claim ult.hit.launch)
    f32 sn, cs;
    sincos_deg(ang, &sn, &cs);
    // ATTACK_LR_CHECK_F: the launch runs along the attacker's facing
    f32 dir = in->dir;
    UltDamageLog *l = &x->dlog;
    memset(l, 0, sizeof *l);
    l->reaction = kb;
    l->angle = ang * (ULT_PI / 180.0F);
    l->speed[0] = (in->dirl != 0.0F ? in->dirl : dir) * (speed * cs);
    l->speed[1] = speed * sn;
    if (in->vtn > 0) {   // the victim is carried to the target in vtn frames: the launch is the step, whatever the knockback says
        l->speed[0] = (in->vtx - e->posture.pos.x) / (f32)in->vtn;
        l->speed[1] = (in->vty - e->posture.pos.y) / (f32)in->vtn;
        l->angle = ult_atan2(l->speed[1], l->speed[0]);
        l->pull = l->hold = 1;
        l->vec_n = (s8)in->vtn;
    }
    // (the victim counts as airborne once its damage status has run a frame: Young Link's bomb hits him again two ticks after the first, which stopped him before the status ran, and he is still on the
    // ground for the game, sp_younglink_art 858 / 860; Robin's spark hits Fox a tick after the first, which stopped nobody, and he is in the air, sp_reflet_thunder 476)
    if (in->pull && (in->angle == 366 || (e->situation != SM_GROUND && x->status_frame > 0))) {   // claim ult.hit.pull
        Vec3 hip;
        // (a victim already in a damage status turns at once with this hit (the same rule as below), so the hip the pull points from is the turned model's: Pichu's back air on Fox in flight, launch
        // x 1.1169 = 0.2 x 6.926 - 0.268 against 1.0728 with the old facing; claim ult.w52a.pull-turned-hip)
        const s32 face0 = e->posture.facing;
        if (damage_status(x->status) && !in->lrs) e->posture.facing = (in->lrb ? dir : -dir) < 0.0F ? -1 : 1;
        const bool hip_ok = ult_joint_world(w, e, H("hip"), &hip);
        e->posture.facing = face0;
        if (hip_ok) {
            l->autolink = 1;
            f32 d2 = in->dirl != 0.0F ? in->dirl : dir, dx = in->pbx - hip.x, dy = in->pby - hip.y;
            // the attacker's speed the damage energy runs toward afterwards: at most damage_pull_attack_speed_max long, y at least damage_pull_attack_speed_y_max
            f32 ax = in->pax, ay = in->pay, ymn = bo(w, e, "damage_pull_attack_speed_y_max"), vmax = bo(w, e, "damage_pull_attack_speed_max");
            if (ay < ymn) ay = ymn;
            f32 a2 = ax * ax + ay * ay;
            if (a2 >= vmax * vmax && a2 > 0.0F) { f32 sc = vmax / sm_sqrtf(a2); ax *= sc, ay *= sc; }
            l->pull_tgt[0] = ax, l->pull_tgt[1] = ay, l->pull_arm = 1;
            if (in->angle == 366) {   // 366: the launch runs from the victim's hip to the hitbox's centre at the plain speed
                // (in the plane: the hip's depth does not count, whoever made the box. Mythra's Lucent Star, dz 0.58, launches at 2.5438 = 2.562 x dx / hypot(dx, dy), sp_elight_w50e_airstar 357
                // (claim ult.w52a.pull-own-box); Charizard's Flare Blitz (dz 1.15 and 2.93) at the whole plain speed; Cloud's Limit beam burst (dz 0.84) at 1.4392 = 1.5366 x dx / hypot(dx, dy),
                // sp_cloud_limit_special 852, and Sephiroth's flash bursts closer with it too (sp_edge_octa_hit); claim ult.hit.pull-3d-far. Hero's flinchless Explosion pull above keeps the 3D length)
                f32 len = sm_sqrtf(dx * dx + dy * dy);
                if (len > 0.00001F) {
                    l->speed[0] = speed * dx / len, l->speed[1] = speed * dy / len;
                    l->angle = ult_atan2(dy, dx * d2);
                }
            } else {   // 367 airborne: damage_pull_speed_mul x (centre - hip) + the attacker's speed
                f32 pm = bo(w, e, "damage_pull_speed_mul"), wx = pm * dx + ax, wy = pm * dy + ay;
                f32 deg = ult_atan2(wy, wx * d2) * (180.0F / ULT_PI);
                if (deg < 0.0F) deg += 360.0F;
                l->angle = deg * (ULT_PI / 180.0F);   // (the angle comes back in 0 .. 360 degrees: sp_metaknight_ground 533, 6.0603)
                if (deg > 180.0F && deg < 360.0F) {   // pointing down: the length shrinks toward damage_pull_speed_down_mul straight down
                    f32 t = sm_absf(deg - 270.0F) / 90.0F;
                    f32 f = t + (1.0F - t) * bo(w, e, "damage_pull_speed_down_mul");
                    wx *= f, wy *= f;
                }
                l->speed[0] = wx, l->speed[1] = wy;
            }
        }
    }
    if ((in->angle == 363 || in->angle == 365) && in->pax * in->pax + in->pay * in->pay > 0.0F) {   // 363 / 365: the launch runs along the attacker's speed at the plain speed (sp_metaknight_ground 547: along -x, kb 77.59 -> 2.3276)
        f32 len = sm_sqrtf(in->pax * in->pax + in->pay * in->pay), d2 = in->dirl != 0.0F ? in->dirl : dir;
        f32 deg = ult_atan2(in->pay, in->pax * d2) * (180.0F / ULT_PI);
        if (deg < 0.0F) deg += 360.0F;
        l->angle = deg * (ULT_PI / 180.0F);
        l->speed[0] = speed * in->pax / len, l->speed[1] = speed * in->pay / len;
    }
    l->lr = in->lrb ? dir : -dir;   // (a fighter's LR_CHECK_B box: the victim faces as for the plain check, away from the launch's side: Lucas's and Yoshi's back air, sp_lucas_nrm_bair 465)
    l->lrp = in->lrp;
    l->reaction_frame = kb * bo(w, e, "damage_frame_mul");
    {   // at least damage_frame_min frames (claim ult.hit.damage-frame-min: kb 10.75 -> 4.3 plays as 5.0, hits_jab_rapid; Luigi's fireball kb 12.2345 -> 5.0)
        f32 mn = bo(w, e, "damage_frame_min");
        if (l->reaction_frame < mn) l->reaction_frame = mn;
    }
    f32 react_base = l->reaction_frame;
    l->reaction_frame += in->react_add;   // (set_add_reaction_frame_revised: Sora's Fire at frame 20 on adds 5.0, sp_trail_art 387: kb 36.15 -> 19.0 frames; claim ult.hit.add-reaction)
    l->damage = taken;
    l->vecdir = in->angle == 363 || in->angle == 365;
    l->fixed = in->set_weight;   // the hit's set-weight flag: the fall by damage_fix_gravity_accel (claim ult.hit.set-weight)
    l->kb_set = in->wkb != 0.0F;   // (a set knockback alone is enough: Charizard's Fly start, wkb 120 without a set weight, has no speed-up, sp_plizardon_uphit 344; claim ult.hit.set-weight-fkb)   // ... and, with a set knockback, no balloon speed-up (claim ult.hit.set-weight-fkb): no balloon speed-up, the fall by damage_fix_gravity_accel (claim ult.hit.set-weight)
    // (the level comes from the frames the knockback gives, before the script's addition: Pyra's sword adds 25 to 12.016 and the log's level is 0, sp_eflame_art 538; claim ult.hit.add-reaction-level)
    l->level = react_base < bo(w, e, "damage_level1") ? 0 : react_base < bo(w, e, "damage_level2") ? 1
               : react_base < bo(w, e, "damage_level3") ? 2 : 3;
    // a grounded victim struck downward hard enough to tumble (level 3) is launched back up at 0.8 of the speed (Peach's down tilt on Fox: -2.7519 in the sim, +2.2015 in the game, sp_peach_nrm_utilt_dtilt_jab 874;
    // the small downward launches of the down airs on a standing Fox stay down: sp_wolf_nrm_dair 459); claim ult.w52f.ground-spike-reflect
    if (e->situation == SM_GROUND && source == SM_HSRC_HIT && in->vtn <= 0 && l->level >= 3 && l->speed[1] < 0.0F) l->speed[1] = 0.8F * -l->speed[1];
    // a bury hit logs level 2 whatever its frames (sp_donkey_side 346: 20.31 reaction frames, below damage_level2's 21, and the log's level is 2: the bury status plays damage_lw_3; fitted from the one
    // hit, claim ult.dk.headbutt-bury)
    if (source == SM_HSRC_HIT && l->level < 2 && ai >= 0 && ai < w->nentities && hb_attr_of(&w->entities[ai], hitbox) == H("collision_attr_bury")) l->level = 2;
    // ref: collision_attr_bind_extra (0x199d57f593; Mewtwo's Disable): the victim is put in BIND (102) for the clatter time sub_damage_uniq_process_init works out (lua2cpp_common): damage_bind_extra_frame
    // + bonus_handi x handicap + bonus_rank x (3 - rank) + bonus_reaction x the knockback + bonus_damage x the damage = 0 + 0 + 16 x 3 + 25.5102 + 1.3 x 1.26 = 75.14825 (the log's hitstun, sp_mewtwo_disable_hit
    // 342; the handicap and the rank of a 1v1 are 0), level 2 whatever the frames; claim ult.mewtwo.disable-bind
    if (source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && hb_attr_of(&w->entities[ai], hitbox) == ULT_ATTR_BIND_EXTRA) {
        l->reaction_frame = cp(w, e, "damage_bind_extra_frame") + cp(w, e, "damage_bind_extra_frame_bonus_rank") * 3.0F + cp(w, e, "damage_bind_extra_frame_bonus_reaction") * kb +
                            cp(w, e, "damage_bind_extra_frame_bonus_damage") * taken;
        if (l->level < 2) l->level = 2;
    }
    const UltChar *vc = ult_char(w, e);
    l->height = hurtbox >= 0 && (u32)hurtbox < vc->nhurt ? vc->hurt[hurtbox].height : 1;
    if (in->height_over) l->height = (u8)(in->height_over - 1);
    bool elec = source == SM_HSRC_HIT && in->elec;
    // (the Vegetable's throw multiplier is not in its stop: ult.peach.veg-stop)
    f32 own_dealt = dealt - g_merge_applied;   // (the stop is the largest contact's: 8.82 of 8.82 + 5.67, sp_robot_beam_near)
    if (g_merge_max_applied > own_dealt) own_dealt = g_merge_max_applied;
    g_merge_applied = g_merge_max_applied = 0.0F;
    f32 stop_dealt = ai >= 0 && ai < w->nentities ? ult_veg_stop_damage(&w->entities[ai], own_dealt) : own_dealt;
    l->hitstop = in->no_hitlag || (source == SM_HSRC_THROW && e->kind == SM_KIND_FIGHTER && ult_cext(e)->status != 0x1AE && ult_cext(e)->status != 0x174)   // (Buster Wolf's last hit stops its victim: sp_dolly_w47f_buster 407, hitlag 14; so does Skewer's throw, STABBED_DAMAGE 372 by then: throw_hit_body)
                     ? 0 : hitstop_frames(w, e, stop_dealt, in->hitlag_mul * (source == SM_HSRC_HIT ? (in->elec ? bo(w, e, "hitstop_elec_mul") : 1.0F) : 1.0F));
    if (crouch) l->hitstop = (s32)((f32)l->hitstop * cp(w, e, "hit_stop_squat_mul"));
    if (source == SM_HSRC_HIT && !in->no_hitlag && ai >= 0 && ai < w->nentities) {   // (Scintilla's flash on the fighter the counter slowed, 55g)
        s32 fs = ult_edge_flash_stop(w, e, ai, article_credit(w, ai));
        if (fs > 0) l->hitstop = fs;
    }
    // paralysis: the stop is battle_object.prc's hitstop_frame_paralyze (mul 1, add 1, max 90) on the damage the percent takes (1v1 included), doubled, and longer the more the victim has (fit of four hits of Kamui's Dragon Fang Shot,
    // sp_kamui_art 400 and sp_kamui_chargehit 398 / 541 / 691: 12, 12, 20 and 37 for 5.04, 5.46, 7.462 and 10.884 at 0, 0, 5.46 and 12.922 percent: floor((2 taken + 2) x (1 + percent / 23)), percent before the hit)
    if (source == SM_HSRC_HIT && in->paralyze && !in->no_hitlag) {
        f32 pf = (bo(w, e, "hitstop_frame_paralyze_mul") * taken + bo(w, e, "hitstop_frame_paralyze_add")) * 2.0F * (1.0F + e->fighter.percent / 23.0F);
        // Kazuya's 623 sword hit: the same parameters on the damage before the 1v1 multiplier and a plain percent / 60 on top (32 + floor(percent / 60) over eight recordings from 0 to 300 percent: 15.225
        // dealt gives 32.45; claim ult.demon.step-hitlag-data, fitted)
        if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_FIGHTER && w->entities[ai].game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, &w->entities[ai])->base.name, "demon"))
            pf = (bo(w, e, "hitstop_frame_paralyze_mul") * dealt + bo(w, e, "hitstop_frame_paralyze_add")) * 2.0F + e->fighter.percent / 60.0F;
        // Zero Suit Samus's charged Paralyzer shot (hitbox lerped to its second pair, hitlag mul 0.7) stops its victim 49 ticks where this formula gives 17 (sp_szerosuit_para_hit 378); the tap's 14 is the formula's
        // (589): a factor of 2.89 for the charged shot, fitted from the one hit (claim ult.szerosuit.paralyzer-stop, fitted)
        if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_ARTICLE && w->entities[ai].art.kind == ULT_WK_SZEROSUIT_PARALYZER_BULLET && ult_cart(&w->entities[ai])->lerp >= 0.5F) pf *= 2.89F;
        s32 pn = (s32)pf, pmx = (s32)bo(w, e, "hitstop_frame_paralyze_max");
        l->hitstop = pn > pmx ? pmx : pn;
    }
    // xgame.hitlag LONGER: another game's hit stops the pair for the longer of the two games' hitlag
    if (!in->no_hitlag && source == SM_HSRC_HIT && in->hitstop_min > l->hitstop) l->hitstop = in->hitstop_min;
    l->xg_foreign = in->foreign;
    l->sdi_mul = in->sdi_mul;
    l->attacker = ai;
    l->hitbox = hitbox;
    l->hurtbox = hurtbox;
    l->source = source;
    l->air = e->situation != SM_GROUND;
    e->fighter.percent = p_after;
    ult_demon_damage_taken(w, e);   // (Kazuya's Rage state, 54g)
    // the hitstop counts this frame: the next record shows n - 1
    // a hit whose box has no hitlag (hitlag_mul 0: PK Fire's pillar) leaves the stop the victim is in as it is (claim ult.hit.zero-lag-keeps-stop; sp_lucas_hit 351)
    bool kept_stop = false;
    if (l->hitstop == 0 && x->stop_damage > 0 && !elec && source == SM_HSRC_HIT) l->hitstop = x->stop_damage + 1, kept_stop = true;
    x->stop_damage = l->hitstop > 0 ? l->hitstop - 1 : 0;
    if (ai >= 0 && ai < w->nentities && ult_pikmin_cling_box(&w->entities[ai])) x->stop_damage = ult_pikmin_cling_victim_stop(w, &w->entities[ai], l->hitstop);   // (the victim stops hitstop - special_s_cling_damage_hit_stop_dec, claim ult.pikmin.cling-stop)
    x->air_frame = l->air ? 0 : (s32)l->hitstop;   // (FRAME_IN_AIR starts again with each hit and stands in its stop: claim ult.cliff.air-frame-hit; a victim hit on the floor counts the stop as air time: claim ult.cliff.air-frame-ground-hit)

    x->sdi_cool = x->sdi_count = 0;
    x->di_stick[0] = x->pad.stick[0];
    x->di_stick[1] = x->pad.stick[1];
    x->jostle_ignore = (elec && l->hitstop == 0 && source == SM_HSRC_HIT) ? 0 : (s32)cp(w, e, "hit_stop_invalid_jostle_frame");   // (a hit with no hitlag makes no stop to invalidate the jostle: the victim of Mega Man's up smash's first hit goes on being pushed, sp_rockman_nrm_usmash_dsmash 452; claim ult.hit.elec-zero-lag)
    x->dmg_hand_next = elec && (x->stop_damage > 0 || l->hitstop <= 1);   // (the hand port's electric stop: its statuses, not the interpreted ones)
    s32 was_status = x->status;
    bool was_ground = e->situation == SM_GROUND;
    const u64 prev_motion = ult_motion_kind(w, e);   // (the motion before this hit's status init: a re-hit in DAMAGE_AIR re-picks when it would repeat it, below)
    const f32 prev_react = x->reaction_frame;   // (the hitstun count before this hit's status init: an electric hit in flight keeps it, below)
    if (!(in->pummel && was_status == UST_THROWN)) set_damage_status(w, e);   // (a catch-only hit on a Thrown fighter (Fox's and Link's throw boxes) damages and stops it without releasing it: ult.grab.thrown-hit)
    if (x->status == 135 && elec) { x->stop_damage = 0; x->dmg_hand_next = false; }   // (a tripped victim of an electric hit stands in no stop: Pichu's forward tilt on Fox, sp_pichu_nrm_ftilt 448 shows hitlag 0 and the slip's frame 1 a tick on; claim ult.w51f.slip-elec)
    // ref: main+0x6D8560 (the damage energy's mode 5): a grounded victim inside the attacker's jostle box is knocked to the box's edge through the stop (claim ult.hit.knock-back)
    if (was_ground && source == SM_HSRC_HIT && ai >= 0 && ai < w->nentities && (w->entities[ai].kind == SM_KIND_FIGHTER || ult_article_knocks_back_as_owner(&w->entities[ai])) && w->entities[ai].game == SM_GAME_ULTIMATE && !elec && l->hitstop > 0 &&
        x->status != 200 && x->status != 0x17A && !lying_status(was_status)) {   // (nor the Lariat's held fighter, claim ult.gaogaen.follow-hit)   // (nor a fighter lying on the floor: down_hit_dtilt 545, claim ult.down.damage-hit)   // (a buried fighter is not pushed: BURY, sp_donkey_side 346)
        const Entity *atk = stale_owner(w, &w->entities[ai]);   // (a weapon's hit uses its owner's box: Fox's Illusion, sp_fox_ground 509)
        if (atk->kind != SM_KIND_FIGHTER) atk = NULL;
        if (atk) {
        const UltExt *ax = ult_cext(atk);
        f32 vx = e->posture.pos.x, axp = atk->posture.pos.x, edge, dist = 0.0F;
        // the edge is also widened by the attacker's two virtual joints (ult_char edge_*: Ike's and Roy's sword tips; claim ult.hit.knock-back)
        const UltChar *ac = ult_char(w, atk);
        f32 jx[2];
        u32 nj = 0;
        if (ac->nedge) {
            Mat43 pm[SM_MAX_BONES];
            u32 nb = ult_pose_world(w, atk, pm);
            for (u32 k = 0; k < ac->nedge; k++) {
                s16 b = ult_bone_find(ac, ac->edge_par[k]);
                if (b >= 0 && (u32)b < nb) jx[nj++] = mat43_apply(&pm[b], ac->edge_off[k]).x;
            }
        }
        if (vx >= axp) {
            edge = axp + ax->jbox[1];
            for (u32 k = 0; k < nj; k++) if (jx[k] > edge) edge = jx[k];
            if (vx < edge) dist = edge - vx;
        } else {
            edge = axp + ax->jbox[0];
            for (u32 k = 0; k < nj; k++) if (jx[k] < edge) edge = jx[k];
            if (vx > edge) dist = edge - vx;
        }
        if (dist != 0.0F) {
            s32 n = (s32)(cp(w, e, "damage_knock_back_hitstop_frame_rate") * 0.01F * (f32)l->hitstop);
            ult_knock_back_setup(w, e, dist, n < 1 ? 1 : n);
        }
        }
    }
    if (kept_stop && x->status != UST_DAMAGE && damage_status(x->status) && was_status != UST_DAMAGE && e->situation == SM_GROUND) {   // the second hit enters the air status inside the first one's stop: the victim is off the floor at once, in the new hit's damage motion (sp_lucas_hit 351)
        x->damage_air_motion = 0;
        ult_set_situation(w, e, SM_AIR);
        u64 k = damage_motion(w, e, &x->dlog, true, fly_kind(x->status));
        motion_interp_begin(w, e);
        ult_change_motion(w, e, k, 0.0F, damage_rate(w, e, k));
        motion_interp_set(e, 1.0F, 1.0F);
    }
    if (damage_status(x->status) && x->status == was_status && !in->lrs) e->posture.facing = l->lr < 0.0F ? -1 : 1;   // (a hit during a damage status that keeps it turns the victim at once; a new status's init takes the POS side: sp_luigi_ground 662, 676)
    if (!elec && x->stop_damage == 0 && l->hitstop == 1 && source == SM_HSRC_HIT && x->status != UST_DAMAGE && damage_status(x->status)) {   // (a one-frame stop is no stop: the victim leaves the ground in the hit's own tick and no DI event follows; Diddy's peanut, hitlag 0.2, sp_diddy_art 398; claim ult.hit.no-stop-leave)
        ult_set_situation(w, e, SM_AIR);
        if (x->next_status == UST_LANDING) x->next_status = -1;   // (the status's loop ran once at its entry with the ground under it and asked for the landing)
        if (in->ai >= 0 && in->ai < (s8)w->nentities && w->entities[in->ai].kind == SM_KIND_ARTICLE && w->entities[in->ai].art.kind == ULT_WK_ROCKMAN_AIRSHOOTER) e->posture.facing = l->lr < 0.0F ? -1 : 1;   // (no stop, so no stop's end: Air Shooter's victim turns to it in the hit's own record, sp_rockman_r6_uair_bf 407 / 410; claim ult.r6.airshooter)
    }
    // an electric hit (claim ult.hit.elec; the probe: Fox's reflector): the victim leaves the ground at
    // once and plays damage_elec through the stop, its status frames counting, the damage and gravity
    // energies off, no StopModule stop and no reaction frames until it ends (ult_elec_stop_end)
    if (elec && x->status != 135 && (x->stop_damage > 0 || l->hitstop <= 1)) {   // (SLIP_DAMAGE takes an electric hit as it takes any other: the slip clip on the floor, claim ult.w51f.slip-elec)   // (a hit with no hitlag at all (hitlag_mul 0: Mega Man's up smash's first hit, sp_rockman_nrm_usmash_dsmash 451) is a one-frame electric stop too: claim ult.hit.elec-zero-lag; a one-frame stop is an electric stop too: Falco's laser, sp_falco_blaster 342-343; claim ult.hit.elec-ground)
        // (an electric hit on a victim already in flight in hitstun: the old count goes on through the stop and its new one starts when the stop ends; Sora's Thunder, bolt 2 on Fox in the
        // flight of bolt 1, sp_trail_thun_a 476: hitstun 32.8, 31.3, 29.9 ... through the 8 stopped ticks; claim ult.hit.elec-in-flight)
        bool keep = (e->situation == SM_AIR && ULT_DFLY(was_status) && ULT_DFLY(x->status) && prev_react > 0.0F) ||
                    (was_status == UST_DAMAGE && x->status == UST_DAMAGE_AIR && prev_react > 0.0F) || (e->situation == SM_AIR && was_status == UST_DAMAGE_AIR && x->status == UST_DAMAGE_AIR && prev_react > 0.0F);   // (a victim hit on the floor in a damage status and lifted by the electric hit keeps its count too: Pichu's down air on Fox, sp_pichu_nrm_dair_bair 478; claim ult.w51f.elec-ground-keep)
        x->elec_stop = keep ? 2 : 1;
        x->elec_reaction = x->reaction_frame;
        x->reaction_frame = keep ? prev_react : 0.0F;
        x->damage_air_motion = 0;
        // (a hit that sends the victim up leaves the ground at once; one along the floor keeps it on it, Falco's laser on Fox: claim ult.hit.elec-ground)
        bool was_air = e->situation == SM_AIR;
        if (x->status != UST_DAMAGE) ult_set_situation(w, e, SM_AIR);
        elec_asdi(w, e);   // (the first shift: the damage init with no damage stop running; claim ult.hit.asdi)
        // (an airborne victim keeps the air damage motion, held at its first frame through the stop: sp_samus_zair_airfox_b 435 .. 445, Samus's hook; claim ult.hit.elec-air)
        // (a re-hit of a victim already in DAMAGE_AIR does not replay the motion it has: when the level's pick equals the current motion the status takes its neighbour, damage_air_2 for _3; Pichu's
        // back air hits Fox three times in a row, 606 _2, 614 _3, 622 _2 over the same level 2; claim ult.w52a.air-repick)
        UltDamageLog klog = x->dlog;
        if (keep && was_status == UST_DAMAGE_AIR && x->status == UST_DAMAGE_AIR && damage_motion(w, e, &klog, true, false) == prev_motion) klog.level = klog.level >= 2 ? 1 : klog.level == 1 ? 0 : 1;
        if (keep && was_status == UST_DAMAGE_AIR && x->status == UST_DAMAGE_AIR) x->dlog.level = klog.level;
        if (was_air && (x->status == UST_DAMAGE_AIR || keep)) ult_change_motion(w, e, (keep && ULT_DFLY(x->status)) ? H("damage_air_1") : damage_motion(w, e, &klog, true, false), 0.0F, 0.0F);   // (in flight the stop holds damage_air_1 whatever the level: sp_trail_thun_a 476, 488)
        else ult_change_motion(w, e, H("damage_elec"), 0.0F, 1.0F);
        ult_energy_enable(e, ULT_KE_DAMAGE, false);
        ult_energy_enable(e, ULT_KE_GRAVITY, false);
    }
    // a victim processed before its attacker (the lower index) starts its reaction count a frame
    // early (the probe: both sides of a jab trade, Mario hit by Fox in hits_clank; claim
    // ult.hit.trade-reaction). A port-order artifact: under the tiebreak rule no port gets it, so every
    // victim's count starts when a higher port's does (research/port_priority.md)
    // (a weapon's hit starts it early when the fighter it scores for is the higher one: Mario's fireball on Fox never does, sp_mario_neutral; the same fireball reflected by Fox
    // onto Mario does, sp_luigi_fire_reflect 434: hitstun 5 5 5 4; claim ult.hit.reaction-early-weapon-owner)
    s8 early_by = ai;
    if (ai >= 0 && w->entities[ai].kind == SM_KIND_ARTICLE) {
        s32 co = article_credit(w, ai);
        early_by = co >= 0 && co < w->nentities && w->entities[co].kind == SM_KIND_FIGHTER ? (s8)co : (s8)-1;
    }
    // Rosalina's Luma is a weapon in the game: its hit counts for her, the lower port, and is no early victim's (sp_rosetta_nrm_fsmash 461: Fox's hitstun 42 at 478, the count starts at 479; claim ult.w54a.luma-hit-early)
    if (ai >= 0 && w->entities[ai].kind == SM_KIND_FIGHTER && w->entities[ai].fighter.role == SM_BODY_COMPANION && ult_is_tico(w, &w->entities[ai])) {
        const Entity *own = player_active(w, w->entities[ai].fighter.port);
        early_by = own ? (s8)entity_index(w, own) : (s8)-1;
    }
    // the TNT's blast on the fighter it belongs to (the sim's blast has no owner; the game logs Steve as its attacker) counts as a hit by a later-processed attacker: ult.pickel.blast-self-early
    bool tnt_self_blast = ai >= 0 && w->entities[ai].kind == SM_KIND_ARTICLE && w->entities[ai].art.kind == ULT_WK_PICKEL_BLAST && !strcmp(ult_char(w, e)->base.name, "pickel");
    x->reaction_early = source == SM_HSRC_HIT && x->stop_damage > 0 && !sm_tiebreak_random(w) &&
                        (tnt_self_blast || (early_by > (s8)entity_index(w, e) && early_by >= 0 && w->entities[early_by].kind == SM_KIND_FIGHTER && (early_by == ai || w->entities[early_by].fighter.port > e->fighter.port)));
    ult_critical_cutin_start(w, e, ai, source, kb, crouch);
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, ai, (s8)entity_index(w, e));
    if (ev && source == SM_HSRC_THROW && taken == 0.0F && ai >= 0 && w->entities[ai].kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, &w->entities[ai])->base.name, "tantan")) {
        w->hitlog.n--;   // (Min Min's back throw: the release's ABS data deals nothing and the game logs no event for it, the damage was the box's: sp_tantan_nrm_w46b_grab_b 606; claim ult.tantan.bthrow-stop)
        ev = NULL;
    }
    if (ev) {
        ev->hitbox = hitbox;
        ev->angle = in->angle;
        ev->damage = taken;
        ev->knockback = kb;
        ev->launch_angle = l->angle;
        ev->launch = (Vec2){ l->speed[0], l->speed[1] };
        ev->hitlag = x->elec_stop ? 0 : x->stop_damage;
        ev->hitlag_attacker = l->hitstop > 0 ? l->hitstop - 1 : 0;
        if (ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_FIGHTER && l->hitstop > 0) {   // (Hero's side special scales his own stop: the event's too, 2 for the Zap at 316 of sp_brave_pt_s2; claim ult.brave.zap-stop)
            const f32 hm = ult_brave_hit_stop_mul(w, &w->entities[ai]);
            if (hm != 1.0F) { const s32 an = (s32)((f32)l->hitstop * hm); ev->hitlag_attacker = an > 0 ? an - 1 : 0; }
        }
        if (source == SM_HSRC_HIT && in->paralyze && !in->no_hitlag && ai >= 0 && ai < w->nentities && w->entities[ai].kind == SM_KIND_FIGHTER && w->entities[ai].game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, &w->entities[ai])->base.name, "demon")) {
            s32 an = hitstop_frames(w, e, dealt, in->hitlag_mul);   // (Kazuya's own stop: the plain formula at the box's mul, not the victim's paralysis stop; ult.demon.step-hitlag-data)
            ev->hitlag_attacker = an > 0 ? an - 1 : 0;
        }
        if (ai >= 0 && w->entities[ai].kind == SM_KIND_ARTICLE && ult_article_no_attacker_lag(&w->entities[ai])) ev->hitlag_attacker = 0;
        { s32 fl = 0; if (ai >= 0 && w->entities[ai].kind == SM_KIND_ARTICLE && ult_article_fixed_lag(w, &w->entities[ai], &fl)) ev->hitlag_attacker = fl; }
        if (ai >= 0 && w->entities[ai].kind == SM_KIND_ARTICLE && (ult_article_new_events(&w->entities[ai]) || ult_pkobj_new_events(&w->entities[ai])))
            ev->game[ULT_EV_ITEM] = (s32)w->entities[ai].art.id + 1, ev->game[ULT_EV_NEWFMT] = 1;
        // a weapon that is gone in the tick of its hit (Young Link's arrow): the probe finds no attacker for the damage and logs it bare (claim ult.younglink.arrow-bare)
        if (ai >= 0 && w->entities[ai].kind == SM_KIND_ARTICLE && ult_article_hit_bare(&w->entities[ai]))
            ev->attacker = -1, ev->hitbox = -1, ev->game[ULT_EV_ITEM] = 0, ev->game[ULT_EV_NEWFMT] = 0;
        ev->source = source;
        memcpy(&ev->game[ULT_EV_HITSTUN], &x->reaction_frame, 4);
        if (x->status == 0x17A && source == SM_HSRC_HIT) ult_gaogaen_lariat_log(w, e, ai, 0);   // (Incineroar's Lariat on the held fighter: the ABS data's two events, claim ult.gaogaen.lariat-log)
    }
}


static f32 tumble_head_start(World *w, Entity *e, const UltDamageLog *l);
static void apply_damage(World *w, Entity *e, Entity *atk, const Hitbox *hb, s8 hitbox, s8 hurtbox, u8 source)
{
    // Steve's piston on the fighter he throws (claim ult.pickel.piston): taken as the thrower's own catch-only box is (below), the throw's numbers in the log and the knockback
    const Entity *pk_piston = source == SM_HSRC_HIT ? ult_pickel_piston_thrower(w, atk, e) : NULL;
    Hitbox pk_hb;
    if (pk_piston) {
        pk_hb = *hb;
        pk_hb.flags |= ULT_HBF_CATCH_ONLY;
        hb = &pk_hb;
    }
    const u32 pk_ev0 = w->hitlog.n;
    UltHitIn in;
    hit_in_native(w, atk, hb, hitbox, &in);
    in.dealt += g_merge_dealt;
    in.taken += g_merge_dealt * ult_damage_taken_mul(w);
    in.d2 += g_merge_d2;
    g_merge_applied = g_merge_dealt;
    g_merge_max_applied = g_merge_max;
    g_merge_dealt = g_merge_d2 = g_merge_max = 0.0F;
    // a catch-only box on the fighter its owner has thrown (Fox's, Link's throw): the percent takes the box's damage, the knockback and launch are the throw's own numbers
    // (ATTACK_ABS THROW: hits_throw_fm_f 430, knockback 59.86 at angle 40 against the box's 48; claim ult.grab.thrown-hit)
    const Entity *pk_thrower = pk_piston ? pk_piston : ult_pikmin_chain_thrower(w, atk);   // (the Chain's up / forward throw box, Steve's piston: the owner's throw numbers)
    if (source == SM_HSRC_HIT && (hb->flags & ULT_HBF_CATCH_ONLY) && (atk->kind == SM_KIND_FIGHTER || pk_thrower) && e->kind == SM_KIND_FIGHTER && ult_cext(e)->status == UST_THROWN && ult_cext(pk_thrower ? pk_thrower : atk)->throw_set) {
        const UltExt *ax = ult_cext(pk_thrower ? pk_thrower : atk);
        Hitbox t = *hb;
        t.damage = ax->throw_damage, t.angle = (s16)ax->throw_angle, t.kbg = ax->throw_kbg, t.wkb = ax->throw_fkb, t.bkb = ax->throw_bkb;
        UltHitIn th;
        hit_in_native(w, atk, &t, hitbox, &th);
        if (pk_thrower && !pk_piston && ult_cext(pk_thrower)->dmg_mul > 0.0F) th.d2 *= ult_cext(pk_thrower)->dmg_mul;   // (the Chain's throw power is in the box's knockback, not in its logged damage: sp_pikmin_grab_uthrow2 461)
        th.kbd = th.dealt > 0.0F ? th.dealt : 1.0e-30F;   // (a throw whose ABS data deals nothing (Min Min's back throw: 0, the box's 14 does the damage) adds nothing to the percent term: sp_tantan_nrm_w46b_grab_b 583, 95.098 at Fox's 3.528)   // (the knockback's percent takes the throw's own damage, 4.2 for Dark Pit's 4: 82.218 = the formula at 3.0576 + 4.2; the percent takes the box's; claim ult.pitb.throw-hit)
        th.dealt = in.dealt, th.taken = in.taken;
        in = th;
        if (atk->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, atk)->base.name, "tantan")) in.no_hitlag = false;   // (Min Min's back throw box asks for no hit lag but the game stops both fighters 19 records for its 17.64: sp_tantan_nrm_w46b_grab_b 583; claim ult.tantan.bthrow-stop)
    }
    if ((hb->flags & ULT_HBF_LR_POS) && (atk->kind == SM_KIND_FIGHTER || (atk->kind == SM_KIND_ARTICLE && (atk->art.kind == ULT_WK_LINK_BOMB || atk->art.kind == ULT_WK_SNAKE_C4 || atk->art.kind == ULT_WK_PICKEL_BLAST || atk->art.kind == ULT_WK_PICKEL_STUFF || atk->art.kind == ULT_WK_NESS_YOYO_HEAD || ult_article_lr_hbpos(atk))))) in.lrp = atk->posture.pos.x >= e->posture.pos.x ? 1 : -1, in.dirl = (f32)-in.lrp;   // ATTACK_LR_CHECK_POS: away from the attacker, and the victim faces it at the stop's end (claim ult.hit.lr-pos)
    // the Crash Bomber's explosion (its pull box and its last box, an article): the victim is launched BACKWARD from the way it faces, whichever side the bomb is on (Fox walking away, facing left, goes +0.45 with the
    // bomb to his right: sp_rockman_cb_walkb 652; facing right he goes -0.45: the crouch, dash and idle recordings); claim ult.rockman.crashbomb-lr
    if (atk->kind == SM_KIND_ARTICLE && ult_article_lr_pos(atk)) in.dir = atk->posture.pos.x < e->posture.pos.x ? 1.0F : -1.0F, in.lrp = (s8)e->posture.facing, in.lrs = 1;   // (the victim keeps its facing; claim ult.popo.iceshot-lr: a stopped Ice Shot (its second box's hit after the REMOVE zeroed its speed) launches away from where it stands)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_ROCKMAN_AIRSHOOTER && ult_article_lr_pos(atk)) in.lrp = 0, in.lrs = 0;   // (Air Shooter's victim faces it at once, the log's lr: sp_rockman_r6_uair_bf 407 / 410; claim ult.r6.airshooter)
    if (atk->kind == SM_KIND_ARTICLE && atk->art.kind == 0x146 && e->kind == SM_KIND_FIGHTER) in.dir = in.dirl = (f32)-e->posture.facing;   // (the victim keeps its facing: lr = -dir)
    // (an ATTACK_LR_CHECK_B hit of a weapon turns its victim to the weapon's side as the stop ends as well: Falco's afterimage, sp_falco_hit 347; claim ult.hit.lr-check-b)
    if (((hb->game >> 4) & 0xFu) == 4u) in.lrp = in.dir > 0.0F ? -1 : 1;   // (the facing it takes is the launch's side: -dir)
    // (an ATTACK_LR_CHECK_SPEED hit of the cross: the victim turns to face the weapon's side as the stop ends, the launch's side being its flight's; sp_simon_cross 455, the return hit
    // on Fox lying at the end of the first; claim ult.simon.cross-lr)
    if (atk->kind == SM_KIND_ARTICLE && ult_article_lr_speed(atk)) { in.lrp = in.dir > 0.0F ? -1 : 1; in.lrs = 1; }
    apply_hit(w, e, &in, hitbox, hurtbox, source);
    // the probe logs every hit of the piston with source "throw" (the thrown fighter's and a bystander's: sp_pickel_steve_piston_by 398), and the one on the thrown fighter
    // with no stop on Steve's side (sp_pickel_steve_grab_f 493)
    if (source == SM_HSRC_HIT && atk->kind == SM_KIND_ARTICLE && atk->game == SM_GAME_ULTIMATE && atk->art.kind == ULT_WK_PICKEL_PUSHOBJECT)
        for (u32 i = pk_ev0; i < w->hitlog.n; i++)
            if (w->hitlog.ev[i].kind == SM_HEV_DAMAGE && w->hitlog.ev[i].victim == (s8)entity_index(w, e)) {
                w->hitlog.ev[i].source = SM_HSRC_THROW;
                if (pk_piston) w->hitlog.ev[i].hitlag_attacker = 0;
            }
}

f32 ult_xg_knockback(World *w, Entity *vic, const XHit *x, f32 percent_before)
{
    UltHitIn in;
    hit_in_xhit(w, x, &in);
    return knockback(w, vic, percent_before + in.dealt, in.d2, in.kbg, in.bkb, in.wkb, in.rage, in.set_weight);
}

// Alolan Whip's Lariat hit on the fighter it holds logs two damage events (divergence ult.gaogaen.lariat-events, claim ult.gaogaen.lariat-log): the hit tick's carries the holder's ATTACK_ABS
// throw data at the percent before the hit with no damage (18 x kbg + bkb: 101.72), and the record after logs the same data once more at the percent after the hit plus the hit's
// own damage, with no damage and no attacker (134.90). phase 0: the hit's tick (rewrites the event the box just made, arms the second); phase 1: the next record.
#define ULT_WK_GL_DUE 0x11000016u      // (status work ints of LARIAT: 1 = the second event is due)
#define ULT_WK_GL_LAG 0x11000017u      // (the first event's hitlag less one)
#define ULT_WK_GL_F 0x01000020u        // (status floats: the first event's damage, its launch per knockback)
void ult_gaogaen_lariat_log(World *w, Entity *vic, s32 attacker, int phase)
{
    UltExt *xv = ult_ext(vic);
    if (attacker < 0 || attacker >= w->nentities) return;
    const UltExt *xa = ult_cext(&w->entities[attacker]);
    if (!xa->throw_set || xa->throw_kbg <= 0.0F) return;
    const s32 vi = entity_index(w, vic);
    f32 hit_taken = 0.0F;
    if (phase == 0) {
        HitEvent *ev = NULL;
        for (u32 i = 0; i < w->hitlog.n; i++)
            if (w->hitlog.ev[i].kind == SM_HEV_DAMAGE && w->hitlog.ev[i].victim == (s8)vi) ev = &w->hitlog.ev[i];
        if (!ev) return;
        f32 kb = knockback(w, vic, vic->fighter.percent - ev->damage, 0.0F, xa->throw_kbg, xa->throw_bkb, xa->throw_fkb, 1.0F, false);
        const f32 k = ev->knockback > 0.0F ? kb / ev->knockback : 1.0F;
        ev->knockback = kb;
        ev->launch.x *= k, ev->launch.y *= k;
        (void)ult_wk_set_int(xv, ULT_WK_GL_DUE, 1);
        (void)ult_wk_set_float(xv, ULT_WK_GL_F, ev->damage);
        (void)ult_wk_set_float(xv, ULT_WK_GL_F + 1, kb > 0.0F ? ev->launch.x / kb : 0.0F);
        (void)ult_wk_set_float(xv, ULT_WK_GL_F + 2, kb > 0.0F ? ev->launch.y / kb : 0.0F);
        (void)ult_wk_set_int(xv, ULT_WK_GL_LAG, ev->hitlag - 1);
        return;
    }
    s32 due = 0;
    if (!ult_wk_get_int(xv, ULT_WK_GL_DUE, &due) || due != 1) return;
    (void)ult_wk_set_int(xv, ULT_WK_GL_DUE, 2);
    (void)ult_wk_get_float(xv, ULT_WK_GL_F, &hit_taken);
    const f32 dealt = hit_taken / ult_damage_taken_mul(w);
    f32 kb = knockback(w, vic, vic->fighter.percent + dealt, 0.0F, xa->throw_kbg, xa->throw_bkb, xa->throw_fkb, 1.0F, false);
    HitEvent *ev = hitlog_add(w, SM_HEV_DAMAGE, -1, (s8)vi);
    if (!ev) return;
    ev->hitbox = -1;
    ev->knockback = kb;
    ev->launch_angle = (f32)xa->throw_angle * (ULT_PI / 180.0F);
    f32 ux = 0.0F, uy = 0.0F;
    s32 lag = 0;
    (void)ult_wk_get_float(xv, ULT_WK_GL_F + 1, &ux);
    (void)ult_wk_get_float(xv, ULT_WK_GL_F + 2, &uy);
    (void)ult_wk_get_int(xv, ULT_WK_GL_LAG, &lag);
    ev->launch = (Vec2){ ux * kb, uy * kb };
    ev->hitlag = lag;
    ev->hitlag_attacker = -1;
    ev->hitstun = 0;
}

// The victim's side: its first hit contact this frame (log order) becomes the damage.
static void resolve_victim(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER || !c->nhits) return;
    // of several attackers' the lower port's, or the tiebreak rule's draw (hit_first_contact)
    s32 first = sm_tiebreak_random(w) ? hit_first_contact(w, entity_index(w, e), SM_HEV_HIT, 0, false) : c->first_hit;
    const HitEvent *hev = &w->hitlog.ev[first];
    if (hev->mute) {   // (an invincible body: the attacker's stop is all that follows; ult.hit.invincible-connect)
        const Entity *ma = hev->attacker >= 0 && hev->attacker < (s8)w->nentities ? &w->entities[hev->attacker] : NULL;
        if (hev->mute == 1 && ult_body_status(e) == 1 && ma && hev->hitbox >= 0 && hev->hitbox < SM_HITBOXES && !(ma->hit.hb[hev->hitbox].flags & ULT_HBF_NO_HITSET))
            ult_sound_hit_nodamage(w, e);   // (and its sound, not for a box that asks no set: claim ult.vfx.invincible-hit-mark)
        return;
    }
    // a contact with no hitbox of its own and no cross-game record (another game's attacker: Melee's Falcon on Pichu, fuzzer
    // PB-X-MELEE) has nothing to apply here: hb[-1] read past the attacker's hitboxes
    if (hev->xg < 0 && (hev->attacker < 0 || (hev->hitbox < 0 && w->entities[hev->attacker].game != SM_GAME_ULTIMATE))) return;
    // several contacts of one fighter attack in the same tick (two boxes of a move, a move and its weapon): the damage log holds one hit, the damage of all of them and the
    // reaction of the last (sp_robot_beam_near 359: 8.82 + 5.67 = 14.49 with the beam's knockback and angle; claim ult.hit.same-tick-merge)
    bool merged = false, rbk = false;
    f32 own_dealt_beam = 0.0F, own_mul_beam = 1.0F;   // (Link's own box under his sword beam: the attacker's stop is its plain one, claim ult.w51b.beam-charge)
    if (c->nhits >= 2 && !sm_tiebreak_random(w)) {
        s32 last = first;
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *o = &w->hitlog.ev[i];
            if (o->kind == SM_HEV_HIT && o->victim == (s8)entity_index(w, e) && !o->mute && o->xg < 0 && o->attacker >= 0 && o->hitbox >= 0 && w->entities[o->attacker].hit.hb[o->hitbox].damage > 0.0F) last = (s32)i;   // (a box without damage, the cyclone's pull, does not take the reaction over)
        }
        // Mega Man's Rock Buster and his own box in one tick: the reaction is the fighter's box (the 3.78 of sp_rockman_nrm_ftilt 438 is the damage of both with the box's 44.69; claim ult.rockman.buster-merge)
        rbk = last != first && w->hitlog.ev[last].attacker >= 0 && w->entities[w->hitlog.ev[last].attacker].kind == SM_KIND_ARTICLE && w->entities[w->hitlog.ev[last].attacker].art.kind == ULT_WK_ROCKMAN_ROCKBUSTER &&
                   w->hitlog.ev[first].attacker >= 0 && w->entities[w->hitlog.ev[first].attacker].kind == SM_KIND_FIGHTER;
        if (rbk) last = first;
        if ((last != first || rbk) && hev->xg < 0) {
            f32 sum = 0.0F, sum2 = 0.0F, sum_ev = 0.0F;
            int nmerged = 0;
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *o = &w->hitlog.ev[i];
                if ((s32)i == last || o->kind != SM_HEV_HIT || o->victim != (s8)entity_index(w, e) || o->mute || o->xg >= 0 || o->attacker < 0 || o->hitbox < 0) continue;
                const HitEvent *lv = &w->hitlog.ev[last];
                // (boxes of one hit group hit a victim once: the cyclone's two boxes in one tick give one 2.52, sp_luigi_ground 662; only other groups and other attackers add)
                if (o->attacker == lv->attacker && w->entities[o->attacker].hit.hb[o->hitbox].group == w->entities[lv->attacker].hit.hb[lv->hitbox].group) continue;
                UltHitIn oi;
                hit_in_native(w, &w->entities[o->attacker], &w->entities[o->attacker].hit.hb[o->hitbox], o->hitbox, &oi);
                nmerged++;
                sum += oi.dealt;
                if (lv->attacker >= 0 && w->entities[lv->attacker].kind == SM_KIND_ARTICLE && w->entities[lv->attacker].art.kind == ULT_WK_LINK_SWORDBEAM && w->entities[o->attacker].kind == SM_KIND_FIGHTER) own_dealt_beam = oi.dealt, own_mul_beam = oi.hitlag_mul;
                w->hitlog.ev[i].mute = (lv->attacker >= 0 && w->entities[lv->attacker].kind == SM_KIND_ARTICLE && w->entities[lv->attacker].art.kind == ULT_WK_LINK_SWORDBEAM && w->entities[o->attacker].kind == SM_KIND_FIGHTER) ? 3 : 1;   // (the log shows one hit: the last contact's, with the damage of all; 3: Link's smash under his own beam: his stop is a plain hit's, creeping, claim ult.w48f.link-swordbeam)
                sum_ev += o->damage;
                if (oi.dealt > g_merge_max) g_merge_max = oi.dealt;
                sum2 += oi.d2;
            }
            if (nmerged) {
                w->hitlog.ev[last].damage += sum_ev;
                merged = true;
                g_merge_dealt = sum;
                g_merge_d2 = sum2 * g_merge_kb;
                first = last;
                hev = &w->hitlog.ev[first];
            }
        }
    }
    Entity *atk = &w->entities[hev->attacker];
    const XHit *xh = xg_get(w, hev->xg);
    if (!xh) {
        u32 n0 = w->hitlog.n;
        apply_damage(w, e, atk, &atk->hit.hb[hev->hitbox], hev->hitbox, hev->other, SM_HSRC_HIT);
        // a hit that lands on the tick the victim's stop ends takes the stop again before the status' exec: the game logs no DI event for that exit frame (Bowser's breath every 7 ticks
        // on a 6-tick stop, sp_koopa_nhit 403 / 410; claim ult.hit.rehit-no-di): the event this tick's exec made is dropped, when the hit made a damage event
        for (u32 ni = n0; ni < w->hitlog.n; ni++) {
            if (w->hitlog.ev[ni].kind != SM_HEV_DAMAGE || w->hitlog.ev[ni].victim != (s8)entity_index(w, e)) continue;
            for (u32 di = 0; di < n0; di++) {
                HitEvent *dev = &w->hitlog.ev[di];
                if (dev->kind == ULT_HEV_DI && dev->victim == (s8)entity_index(w, e)) dev->mute = 1;
            }
            break;
        }
        if (merged && !rbk) {   // (the attacker stops for the largest contact's frames whatever the last contact's article says; Mega Man's own box keeps its stop beside the buster's: ult.rockman.buster-merge)
            for (u32 ni = n0; ni < w->hitlog.n; ni++)
                if (w->hitlog.ev[ni].kind == SM_HEV_DAMAGE && w->hitlog.ev[ni].victim == (s8)entity_index(w, e)) {
                    w->hitlog.ev[ni].hitlag_attacker = w->hitlog.ev[ni].hitlag;
                    if (own_dealt_beam > 0.0F) { s32 an = hitstop_frames(w, e, own_dealt_beam, own_mul_beam); w->hitlog.ev[ni].hitlag_attacker = an > 0 ? an - 1 : 0; }   // (a full charge's beam is the larger contact: the victim stops for it, Link for his sword's)
                }
        }
        if (rbk) {   // (the shooter stops for his own box's frames, the victim for the buster's larger: 5 and 6 in sp_rockman_nrm_ftilt 438)
            UltHitIn fi;
            hit_in_native(w, atk, &atk->hit.hb[hev->hitbox], hev->hitbox, &fi);
            s32 an = hitstop_frames(w, e, fi.dealt, fi.hitlag_mul);
            for (u32 ni = n0; ni < w->hitlog.n; ni++)
                if (w->hitlog.ev[ni].kind == SM_HEV_DAMAGE && w->hitlog.ev[ni].victim == (s8)entity_index(w, e)) w->hitlog.ev[ni].hitlag_attacker = an > 0 ? an - 1 : 0;
        }
        if (hev->hitbox >= 0 && hev->hitbox < SM_HITBOXES) ult_sound_hit(w, e, atk, &atk->hit.hb[hev->hitbox], 0);   // its sound (ult_sound.h; a contact with no box of the attacker's, hitbox -1, has none: it read hb[-1], the sanitizer pass)
        return;
    }
    // across the boundary (sm_xhit.h): the XHit, never the attacker
    UltHitIn in;
    hit_in_xhit(w, xh, &in);
    apply_hit(w, e, &in, hev->hitbox, hev->other, SM_HSRC_HIT);
    if (xh->game == SM_GAME_ULTIMATE) ult_sound_hit(w, e, atk, &atk->hit.hb[hev->hitbox], 0);
    else xg_sound_hit(w, e, xh);   // another game's hit sounds as its own game plays it (crossgame.md §2.13)
}

// The attacker's side: a hit or shield contact stops it for the same frames (its largest this frame);
// the move enters its staleness queue once.
static void resolve_attacker(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    s8 me = (s8)entity_index(w, e);
    UltExt *x = ult_ext(e);
    // what other games' victims decided (sm_xhit.h), taken with this frame's own contacts
    s32 xg_hs = x->xg_hitlag, xg_move = x->xg_move;
    u8 xg_c = x->xg_contact;
    f32 xg_push = x->xg_push_x;
    x->xg_hitlag = x->xg_move = 0;
    x->xg_contact = 0;
    x->xg_push_x = 0.0F;
    s32 best = -1;
    bool shield = false;
    const Hitbox *used = NULL;
    bool ignored = false;   // the first contact was an invincible body's: the stop holds the motion still (sp_brave_steel 1262: Fox's jab frozen at frame 1)
    bool art_hit = false;   // the stop is a weapon's hit: the motion does not creep through it (sp_elight_art 513 .. 515)
    s32 used_vic = -1;      // the first contact's victim and whether a weapon made it (Hero's magic points: ult_brave_hit_gain)
    bool used_via = false;
    bool waist_stop = false;   // the stop is K. Rool's belly's (waist_hit): the motion does not creep through it (sp_krool_belly_absorb 568 .. 582)
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->hitbox < 0 || ev->attacker < 0) continue;
        // a weapon whose hits put its fighter in the stop (Pyra / Mythra's clones; claim ult.elight.bunshin-lag): the event names the weapon, the stop is the fighter's
        const Entity *art = &w->entities[ev->attacker];
        bool via = ev->attacker != me && art->kind == SM_KIND_ARTICLE && art->game == e->game && ult_article_owner_lag(art) && article_credit(w, ev->attacker) == me;
        if (ev->attacker != me && !via) continue;
        if (ev->kind != SM_HEV_HIT && ev->kind != SM_HEV_SHIELD) continue;
        // a contact with another game's fighter: that game's outcome came back through the boundary
        if (ev->victim >= 0 && w->entities[ev->victim].game != e->game) continue;
        const Hitbox *hb = via ? &art->hit.hb[ev->hitbox] : &e->hit.hb[ev->hitbox];
        // Little Mac's Slip Counter (a counter that stops only the attacker): the stop is a plain hit's, not a shield's (Fox's jab 13 ticks, 8 on a shield; claim ult.counter.slip-stop)
        bool slip = ev->mute == 2 && ev->victim >= 0 && (ult_vl_has(w, &w->entities[ev->victim], "param_special_lw", "special_lw_counter_speed_x_") ||
                    !strcmp(ult_char(w, &w->entities[ev->victim])->base.name, "edge") || !strcmp(ult_char(w, &w->entities[ev->victim])->base.name, "shulk") || !strcmp(ult_char(w, &w->entities[ev->victim])->base.name, "kamui") || !strcmp(ult_char(w, &w->entities[ev->victim])->base.name, "lucario") || !strcmp(ult_char(w, &w->entities[ev->victim])->base.name, "trail"));   // (Double Team too: Fox's jab 12, sp_lucario_pt_counter 329)   // (Sephiroth's Scintilla: the attacker's stop is a plain hit's too, Fox's jab 12 ticks against the counter's 20: sp_edge_ctr_d 351; claim ult.edge.scintilla-counter)
        bool shd = ev->kind == SM_HEV_SHIELD && !slip;
        f32 dealt = ult_stale_damage(w, e, hb, shd);
        if (ev->victim >= 0 && ev->victim < w->nentities) dealt *= ult_shulk_taken_mul(w, &w->entities[ev->victim]);
        if (!shd && ev->victim >= 0 && ev->victim < w->nentities && w->entities[ev->victim].kind == SM_KIND_FIGHTER && ult_ink_attacker(w, via ? art : e)) {
            // the ink on the victim before this hit raises the stop with the damage (the victim's side has added the hit's own ink already: taken back here; a cap at 300 leaves
            // more than the 180 the multiplier reads): sp_inkling_ink_melee 332 / 443, claim ult.inkling.ink-melee
            f32 ink = ult_cext(&w->entities[ev->victim])->ink_on_me - (via ? ult_vl(w, art, "param_inkbullet", "ink") : ult_hit_ink_value(e, (u32)ev->hitbox));
            dealt *= 1.0F + (ink < 0.0F ? 0.0F : ink > 180.0F ? 180.0F : ink) / 360.0F;
        }
        if (!shd && ev->victim >= 0 && ev->victim < w->nentities) dealt *= armor_damage_mul(&w->entities[ev->victim]);   // (the victim's damage multipliers stop its attacker for the scaled damage too: sp_packun_armor_lw 324, claim ult.armor.damage-mul)
        if (!shd && ev->victim >= 0 && ev->victim < w->nentities && w->entities[ev->victim].kind == SM_KIND_FIGHTER) dealt *= ult_yoshi_egg_damage_mul(w, &w->entities[ev->victim]);   // (a hit on Egg Lay's egg stops its attacker for the egg's share too: 11 for 12.89, sp_yoshi_pbn2_egg_smash 465; claim ult.yoshi.egg-hit)   // (the victim's Monado art scales the hit's damage, so the attacker's stop: claim ult.shulk.art-damage)
        if (via) dealt *= ult_cart(art)->power_mul;   // (the weapon's own power multiplier: Wario's bike hits with its speed's share, and its rider stops for the same frames; claim ult.wario.bike-lag)
        f32 mul = ((shd && !via && (rapid_loop(w, e) || shield_plain_stop(w, e, hb))) ? 1.0F : hb->hitlag_mul) * (shd ? (via ? 1.0F : shield_hitstop_mul(w, e))   /* (a clone's shield contact stops its owner without the shield's factor: sp_elight_w50e_shield 343; claim ult.w51f.sword-shield) */ * attr_stop_mul_atk(w, e, hb_attr_of(via ? art : e, ev->hitbox)) : attr_stop_mul_atk(w, e, hb_attr_of(via ? art : e, ev->hitbox)))   /* (an electric box's shield stop takes the electric multiplier too: sp_pichu_skull_shield 363, 12 not 8; claim ult.hit.shield-elec-stop) */;
        // (the rapid jab stops its attacker by the formula too: claim ult.attack.rapid-hitlag)
        s32 n = ((hb->flags & SM_HBF_NO_HITLAG) && !(!via && rapid_loop(w, e)) && !ridley_drag_attacker(w, e) && !(ev->victim >= 0 && ult_gaogaen_follow_pair(w, e, &w->entities[ev->victim])) && !(ev->victim >= 0 && (hb->flags & ULT_HBF_CATCH_ONLY) && e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "tantan") && ult_cext(&w->entities[ev->victim])->status == UST_THROWN)) || (!via && (ult_hb_zero_power(hb) || hb_attr_of(e, ev->hitbox) == H("collision_attr_sleep"))) ? 0 : hitstop_frames(w, e, dealt, mul);   // (a box that deals and pushes nothing stops nobody: sp_captain_raptor_hit 330)
        // (the crouch cancel's shorter stop is both fighters': the victim left its squat status with this hit, claim ult.hit.crouch-cancel)
        if (n > 0 && !shd && ev->kind == SM_HEV_HIT && ev->victim >= 0 && w->entities[ev->victim].kind == SM_KIND_FIGHTER) {
            const UltExt *xv = ult_cext(&w->entities[ev->victim]);
            if (xv->prev_status >= UST_SQUAT && xv->prev_status <= UST_SQUAT_RV && damage_status(xv->status)) n = (s32)((f32)n * cp(w, e, "hit_stop_squat_mul"));
        }
        if (ev->kind == SM_HEV_HIT && ev->game[ULT_EV_ARMOR] == 2 && ev->hitlag_attacker >= 0) n = ev->hitlag_attacker, waist_stop = true;   // (K. Rool's belly: the waist's stop, waist_hit; claim ult.krool.waist-hit)
        if (ev->mute == 2 && !slip) {   // (a counter's absorb: both stop for the counter's attack_time frames, 21 for Marth: ult.counter.hit)
            f32 at = ev->victim >= 0 ? ult_counter_param(w, &w->entities[ev->victim], "attack_time") : 0.0F;
            n = at > 1.0F ? (s32)at : 21;
        }
        if (shd && n > 0 && ev->mute != 2 && ev->victim >= 0 && ult_parry_hit(&w->entities[ev->victim])) n = ult_parry_stop_attacker(w, e, n);   // (a parried hit holds its attacker longer: claim ult.guard.parry)
        if (via && n > 0 && ult_article_lag_short(art)) x->own_f0 = 1;   // (Charizard's explosion hit catches his blown status in its first tick: ult_kinetics_no_stop; claim ult.plizardon.blown-stop)
        if (n > best) best = n;
        if (!used) { used = hb; ignored = ev->mute && ev->mute != 3; shield = ev->kind == SM_HEV_SHIELD; art_hit = via && !ult_article_lag_short(art); used_vic = ev->victim; used_via = via; }   // (Charizard's explosion stop lets his motion creep: sp_plizardon_art 519, +0.0188 up)
    }
    (void)c;
    // Bowser's Fire Breath past param_special_n rebound_count hits: every further hit of the breath pushes Bowser back at rebound_speed, braking as a shield's rebound (the first three hits push
    // nothing; sp_koopa_nhit 410, sp_koopa_nhold 410 .. 463; claim ult.koopa.breath-pushback). rebound_distance / rebound_frame are not read: the hits of the recordings are all within 45 units and 60 ticks.
    // ref: the breath weapon's hit callback (C++), as attack_100_loop_uniq_chk
    const bool pz_breath = !strcmp(ult_char(w, e)->base.name, "plizardon");   // (Charizard's Flamethrower recoils the same way: claim ult.plizardon.breath-pushback)
    if (e->kind == SM_KIND_FIGHTER && (pz_breath || !strcmp(ult_char(w, e)->base.name, "koopa")) && x->status == UST_SPECIAL_N) {
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            if (ev->hitbox < 0 || ev->attacker < 0 || ev->attacker == me || ev->kind != SM_HEV_HIT) continue;
            const Entity *art = &w->entities[ev->attacker];
            if (art->kind != SM_KIND_ARTICLE || art->game != e->game || art->art.kind != (pz_breath ? ULT_WK_PLIZARDON_BREATH : ULT_WK_KOOPA_BREATH) || article_credit(w, ev->attacker) != me) continue;
            if (x->a100_hits < 255 && ++x->a100_hits > (u8)ult_vl(w, e, "param_special_n", "rebound_count")) {
                ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, -(f32)e->posture.facing * ult_vl(w, e, "param_special_n", "rebound_speed"), 0.0F);
                ult_energy_enable(e, ULT_KE_DAMAGE, true);
                x->dmg_brake_mul = cp(w, e, "shield_rebound_ground_brake");
            }
        }
    }
    if (!used && !xg_c) return;
    if (xg_c && xg_hs > best) best = xg_hs;
    if (used && !used_via && best > 0) best = (s32)((f32)best * ult_brave_hit_stop_mul(w, e));   // (Zap / Zapple / Kazap: Hero's own stop scaled, claim ult.brave.zap-stop)
    x->inflicted = (used ? shield : xg_c == SM_XC_SHIELD) ? 2 : 1;   // (2: the contact was a shield; its stop holds the attacker's depth, claim ult.hit.stop-jostle-shield)
    if (used && !ignored && !ult_brave_check_attack(w, e, used_vic, shield)) (void)ult_lua_check_attack(w, e, shield);   // (the status's CHECK_ATTACK line, ult.lua.check-attack)
    ult_cpp_inflicted(w, e, used ? shield : xg_c == SM_XC_SHIELD);
    ult_cpp_contact(w, e, used ? shield : xg_c == SM_XC_SHIELD);
    ult_pickel_inflicted(w, e);   // Steve's tool: this attack's wear (ult_ft_pickel.c)
    ult_hit_reduct(w, e);         // Falcon Kick's slowing on each hit (ult_kinetic.c)
    // Link's down air (status_AttackAir's bound, lua2cpp_link): the hit zeroes the gravity speed in its own tick (0.2108 -> 0 at 484 of sp_link_nrm_dair, -0.096 through the stop) and the game's C++
    // raises FLAG_ATTACK_AIR_LW_BOUND, counts the hit and starts the blank time (param_private air_lw_blank_time, 30): the status's loop then runs the bound script (add_speed (0, 1.33), 503) and
    // the next box (a 11.0 hit at 532) from the commands it sends (ult_link_dair_msc). Claim ult.link.dair-hit-speed (one sample; Young Link and Toon Link share the code, unsampled)
    if (used && !shield && !art_hit && x->status == UST_ATTACK_AIR && e->kind == SM_KIND_FIGHTER && x->motion == ult_motion_index(ult_char(w, e), H("attack_air_lw")) &&
        (!strcmp(ult_char(w, e)->base.name, "link") || !strcmp(ult_char(w, e)->base.name, "younglink") || !strcmp(ult_char(w, e)->base.name, "toonlink"))) {
        s32 hc = 0;
        (void)ult_wk_get_int(x, 0x100000BEu, &hc);
        (void)ult_wk_set_int(x, 0x100000BEu, hc + 1);
        (void)ult_wk_set_flag(x, 0x200000E1u, true);
        (void)ult_wk_set_flag(x, 0x200000E2u, false);   // (every hit has its own bound: the second box's hit bounces again at 546)
        if (hc == 0) (void)ult_wk_set_float(x, 0x4Fu, ult_vl(w, e, "param_private", "air_lw_blank_time"));
        x->en[ULT_KE_GRAVITY].speed[1] = 0.0F;
    }
    // Sora's neutral and forward air (ATTACK_AIR_N 0x1E1 / _F 0x1E2): the first hit of a use sets the fall speed to param_private attack_air_{n,n2,f,f2}_hit_speed_y (1.0) and takes the sideways speed
    // by attack_air_hit_speed_x_mul (0.35), each once (STATUS_ATTACK_AIR_{N,F}_FLAG_HIT_SPEED_Y / _X, 0x21000013 / 14; the status's combo start clears them): sp_trail_nrm_nair_fair 471 / 623; claim ult.trail.air-hit-hop
    if (used && !shield && !art_hit && e->kind == SM_KIND_FIGHTER && (x->status == 0x1E1 || x->status == 0x1E2) && !strcmp(ult_char(w, e)->base.name, "trail")) {
        bool fy = false, fx = false;
        (void)ult_wk_get_flag(x, 0x21000013u, &fy);
        (void)ult_wk_get_flag(x, 0x21000014u, &fx);
        const UltChar *tc = ult_char(w, e);
        const char *pn = x->motion == ult_motion_index(tc, H("attack_air_n")) ? "attack_air_n_hit_speed_y" : x->motion == ult_motion_index(tc, H("attack_air_n2")) ? "attack_air_n2_hit_speed_y" :
                         x->motion == ult_motion_index(tc, H("attack_air_f")) ? "attack_air_f_hit_speed_y" : x->motion == ult_motion_index(tc, H("attack_air_f2")) ? "attack_air_f2_hit_speed_y" : NULL;
        if (!fy && pn) {
            (void)ult_wk_set_flag(x, 0x21000013u, true);
            x->en[ULT_KE_GRAVITY].speed[1] = ult_vl(w, e, "param_private", pn);
        }
        if (!fx && pn) {
            (void)ult_wk_set_flag(x, 0x21000014u, true);
            x->en[ULT_KE_CONTROL].speed[0] *= ult_vl(w, e, "param_private", "attack_air_hit_speed_x_mul");
        }
    }
    if (shield && x->reduct_pending && !strcmp(ult_char(w, e)->base.name, "ganon")) x->reduct_pending = 2;   // (Wizard's Foot on a shield: the reduction shows when the stop ends, sp_ganon_w42g_foot_shield 354, claim ult.ganon.kick-shield)
    f32 used_dealt = 0.0F;
    if (used) {
        used_dealt = ult_stale_damage(w, e, used, shield);
        if (!used_via && !ignored) ult_brave_hit_gain(w, e, used_vic >= 0 && used_vic < w->nentities ? &w->entities[used_vic] : NULL, hb_damage(e, used), shield);   // (Hero's magic points from his hits: ult_brave.c)
        if (!used_via && !ignored) ult_meters_hit(w, e, used_vic >= 0 && used_vic < w->nentities ? &w->entities[used_vic] : NULL, used_dealt, shield);   // (Little Mac's KO Meter, Cloud's Limit Gauge: ult_meters.c)
        // (the throw's catch-only box makes no entry, the throw's own hit does: one entry for the two, so the next pummel finds the last at place 2, 1.7559 against 1.7734 of sp_ike_nrm_grab_f_grab_d 713; claim ult.w54e.throw-box-stale)
        const bool throw_box = (used->flags & ULT_HBF_CATCH_ONLY) && ult_cext(e)->status == UST_THROW;
        if (!ignored && !no_stale_move(w, e, used->move) && !throw_box) stale_push_use(e, used->move, shield, used->instance);   // (a hit an invincible body ignored is not entered: the jabs after Steel hit as fresh, sp_brave_steel 1429)
    } else {
        shield = xg_c == SM_XC_SHIELD;
        stale_push(e, xg_move, shield);
    }
    // (Alolan Whip's lash: the attacker keeps being pushed by the jostle, 1.85 at the catch of sp_gaogaen_whip_rope 366; claim ult.gaogaen.whip-jostle)
    const bool zero_elec = used && best == 0 && !art_hit && used >= e->hit.hb && used < e->hit.hb + SM_HITBOXES && hb_attr_of(e, (s32)(used - e->hit.hb)) == H("collision_attr_elec");   // (an electric hit with no hitlag makes no stop: its attacker keeps being pushed, Mega Man's up smash 452; claim ult.hit.elec-zero-lag)
    if (!(x->status == 477 && !strcmp(ult_char(w, e)->base.name, "gaogaen")) && !zero_elec) x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
    // the rapid jab (ATTACK_100) past its attack_100_rebound_count hits: every further hit pushes the attacker back at attack_100_rebound_speed (the C++ attack_100_loop_uniq_chk; hits_jab_rapid:
    // Fox's count is 8 and the ninth hit, 447, sets the damage energy to 0.55 away from the victim; claim ult.attack.rapid-rebound)
    bool a100_rebound = false;   // (a shield contact rebounds the same way and keeps this push in place of its own: shield_rapid_fox 497, vel.damage 0.55)
    if (used && x->status == 40 && x->motion == ult_motion_index(ult_char(w, e), H("attack_100")) && x->a100_hits < 255 && ++x->a100_hits > (u8)fp(w, e, "attack_100_rebound_count")) {
        ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, -(f32)e->posture.facing * cp(w, e, "attack_100_rebound_speed"), 0.0F);
        ult_energy_enable(e, ULT_KE_DAMAGE, true);
        a100_rebound = true;
        x->dmg_brake_mul = cp(w, e, "shield_rebound_ground_brake");   // (braking 0.55 by 0.1265 a frame = ground_brake 0.115 x 1.1, as the shield's rebound)
    }
    if (best > 0) {
        x->stop_hit = best - 1;
        if (!shield && !art_hit && x->stop_damage <= 0 && e->fighter.role != SM_BODY_PARTNER) ult_nana_hit_stop(w, e, (s32)best);   // (the partner's motion creeps through it: ult_nana.c)
        // the motion creeps through a hit's stop, not a shield's, nor when this fighter was hit too
        x->stop_hit_total = shield || art_hit || ignored || waist_stop || x->stop_damage > 0 || (used && used->angle == 368 && used->rehit > 0) ? 0 : best - 1;   // (a pull hit's stop holds the attacker's motion still: Luigi's Cyclone, sp_luigi_ground; claim ult.hit.vec-target)   // (a re-hitting hitbox's stop holds the motion still: Luigi's Cyclone, rehit 6, sp_luigi_ground; claim ult.hit.rehit-stop)
        // a hit stop of one frame still holds its attacker for one record, the motion creeping a quarter frame (hitlag 0 on both in the record, the victim not stopped: Sora's weak multi-hit boxes,
        // hitlag mul 0.25, sp_trail_nrm_utilt_dtilt_jab 458 / 463: anim_frame 7.25 after 7, 11.5 after 11.25); bit 28 of sflag_hi marks it for the creep tests, cleared by the next hit. Claim ult.w48f.hitlag-one-stall
        x->sflag_hi &= ~(1u << 28);
        if (best == 1 && x->stop_hit_total == 0 && !shield && !art_hit && !ignored && x->stop_damage <= 0 && used && used->angle != 368 && x->status < 0x1DC && e->fighter.role != SM_BODY_PARTNER && x->status_frame > 0) {   // (the normals only: the specials of R.O.B.'s Gyro spin (481) hit again every few records without a stall, sp_robot_spin_hit 347 / 352)
            x->stop_hit = 1;
            x->sflag_hi |= 1u << 28;
        }
        // Mythra's air Lucent Star (SPECIAL_N 488): the first hit of the status sets the gravity energy's speed to +0.8 (the game's lua reads the sum speed y when HIT_ATTACK is on and puts it
        // back into the gravity energy; the sum it reads there is +0.8, not the fall's -0.96: found by an Eden write watch, the energy it adds is not identified), the fall resumes from there at the
        // usual acceleration; claim ult.w52a.lucent-hop (fitted, one witness)
        if (!shield && !art_hit && x->status == 488 && e->situation == SM_AIR && !strcmp(ult_char(w, e)->base.name, "elight")) {
            bool ok = false, v = false;
            const u32 fid = ult_lua_cval("FIGHTER_ELIGHT_STATUS_SPECIAL_N_FLAG_HIT_ATTACK", &ok), iid = ult_lua_cval("FIGHTER_ELIGHT_STATUS_SPECIAL_N_FLAG_HIT_ATTACK_INIT", &ok);
            if (ok && !(ult_wk_get_flag(x, iid, &v) && v) && !(ult_wk_get_flag(x, fid, &v) && v)) {
                // (HIT_ATTACK is what the game's hit callback turns on: the status's exec then sets the fall's terms itself, acceleration x hit_accel_y_mul_air from the next record, sp_elight_w50e_airstar 348)
                (void)ult_wk_set_flag(x, fid, true);
                x->en[ULT_KE_GRAVITY].speed[1] = 0.8F;
            }
        }
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
        // the hit clears the attacker's jostle (the probe shows 0 from the hit frame on)
        UltEnergy *j = &x->en[ULT_KE_JOSTLE];
        j->speed[0] = j->speed[1] = 0.0F;
        x->j_e40 = x->j_e60 = 0.0F;
    }
    // (Skull Bash's shield contact ends the dash into SPECIAL_S_END, whose hop the game does not add the shield's push to: sp_pikachu_skull_shield 366, vel.damage stays 0; claim ult.pikachu.skull-bash-hit)
    bool skull_end = ((x->status == 486 && x->kinetic_type == 11) || x->status == 481) && (!strcmp(ult_char(w, e)->base.name, "pikachu") || !strcmp(ult_char(w, e)->base.name, "pichu"));   // (Quick Attack's second dash into a shield is not pushed either: vel.damage stays 0 in sp_pikachu_w52f_qa_shield2 342; claim ult.w52f.qa-shield-push)
    // (the attacker is pushed only in the kinetic types that keep the damage energy at work: the ground attacks' MOTION 16 and UNIQ 53 (Rollout, Dash Punch) are; an aerial's fall 20 and the Super Jump
    // Punch's 67 / 69 are not: shield_upb_mario_fox 403 vel.damage stays 0, shield_air_fox_mario 378; claim ult.shield.push-kinetic)
    bool no_push_kt = x->kinetic_type == 20 || x->kinetic_type == 67 || x->kinetic_type == 68 || x->kinetic_type == 69 || x->kinetic_type == 101;   // (101: the fighter type object of R.O.B.'s Arm Rotor and Peach's Parasol, whose shield hits push the attacker by nothing: vel.damage stays 0 in sp_robot_w52f_spin_shield 347 / sp_peach_w52f_parasol_shield 346; claim ult.w52f.shield-push-101)
    // (Peach's / Daisy's Bomber into a shield is HIT_END at once, whose rebound is its own energies: no push is added, sp_peach_bomber_shield 348, vel.damage stays 0; claim ult.peach.bomber-shield)
    bool bomber_end = x->status == 0x1E2 && (!strcmp(ult_char(w, e)->base.name, "peach") || !strcmp(ult_char(w, e)->base.name, "daisy"));
    const bool lash_end = x->status == 477 && !strcmp(ult_char(w, e)->base.name, "gaogaen");   // (Alolan Whip's lash on a shield: no push either, sp_gaogaen_whip_shield 363, claim ult.gaogaen.whip-shield)
    if (shield && !art_hit && !skull_end && !bomber_end && !lash_end && !no_push_kt && !a100_rebound && !(used && ult_hb_zero_power(used) && used->shield_damage == 0.0F) && x->stop_damage == 0 && (used || xg_push != 0.0F)) {   // (a zero-power box's shield contact pushes nobody: claim ult.w55c.zero-power-shield)
        // pushed back from the shield (shield_rebound_speed_*), braking by ground_brake ·
        // shield_rebound_ground_brake; off another game's shield, the push that game gave
        f32 v = used_dealt * cp(w, e, "shield_rebound_speed_mul") + cp(w, e, "shield_rebound_speed_add");
        ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, used ? -(f32)e->posture.facing * v : xg_push, 0.0F);
        ult_energy_enable(e, ULT_KE_DAMAGE, true);
        x->dmg_brake_mul = cp(w, e, "shield_rebound_ground_brake");
    }
    // ref: Squirtle's Withdraw (SPECIAL_S_LOOP, 0x1E5): the first hit on a fighter turns it into SPECIAL_S_HIT (0x1E9, the bounce) in the hit's own tick; the engine's C++ does it, lua2cpp has no
    // call (claim ult.pzenigame.withdraw; sp_pzenigame_ground 522)
    if (used && !shield && x->status == 0x1E5 && !strcmp(ult_char(w, e)->base.name, "pzenigame")) {
        ult_change_status(w, e, 0x1E9);
        x->own_f0 = 1;   // (the bounce's first stopped tick steps its energies once: ult_kinetics_no_stop)
        x->stop_frame0 = x->frame;   // (the new motion's frame 0, not the roll's, is where the stop's creep resumes)
    }
}

// A shield hit on this fighter (its first this frame): shield damage (dealt · shield_damage_mul plus the
// hitbox's shield damage), the shield stun (dealt · shield_setoff_mul + shield_setoff_add), hitstop
// (· the shield's hit stop mul 0.67), the push away from the attacker (the stun's value ·
// shield_setoff_speed_mul, at most shield_setoff_speed_max) and GuardDamage (claims ult.guard.*).
static void resolve_counter(World *w, Entity *e, const HitEvent *sev);

static void resolve_shield(World *w, Entity *e, HitCtx *c)
{
    if (e->kind != SM_KIND_FIGHTER || !c->nshield || c->nhits) return;
    const HitEvent *sev = &w->hitlog.ev[c->first_shield];
    Entity *atk = &w->entities[sev->attacker];
    UltExt *x = ult_ext(e);
    if (sev->mute == 2) {   // a counter's shield took the hit
        resolve_counter(w, e, sev);
        return;
    }
    // a fighter's box that deals nothing and pushes nothing (damage, kbg, wkb, bkb, shield damage 0: Captain's Raptor Boost start) leaves a shield as it is as well: the contact is logged, Fox stays in
    // GUARD with no stun, push, damage or stop (sp_captain_w55c_raptor_shield 329; claim ult.w55c.zero-power-shield)
    if (sev->hitbox >= 0 && sev->hitbox < SM_HITBOXES && atk->kind == SM_KIND_FIGHTER && ult_hb_zero_power(&atk->hit.hb[sev->hitbox]) && atk->hit.hb[sev->hitbox].shield_damage == 0.0F) return;
    // a flinchless box that deals nothing (F.L.U.D.D.'s water) leaves a shield as it is: the contact is logged and nothing happens (no stun, no push, no damage; sp_mario_fludd_shield 521; claim ult.mario.fludd-shield)
    if (sev->hitbox >= 0 && sev->hitbox < SM_HITBOXES && (atk->hit.hb[sev->hitbox].flags & SM_HBF_FLINCHLESS) && atk->hit.hb[sev->hitbox].damage == 0.0F && atk->hit.hb[sev->hitbox].shield_damage == 0.0F && ((atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_MARIO_PUMP_WATER) || (atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE && ult_cext(atk)->status == 477 && !strcmp(ult_char(w, atk)->base.name, "gaogaen")))) return;   // (Incineroar's Whip lash on a shield: no stun, no damage, sp_gaogaen_whip_shield 363; claim ult.gaogaen.whip-shield)
    // across the boundary (sm_xhit.h): the XHit's (Ultimate's own: its raw damage x staleness)
    const XHit *xh = xg_get(w, sev->xg);
    f32 dealt, sh_add, hmul, atk_x;
    bool no_hitlag;
    if (xh) {
        dealt = xh->game == SM_GAME_ULTIMATE ? bitsf(xh->native[1]) * bitsf(xh->native[0]) : xh->damage;
        sh_add = xh->shield_damage, hmul = xh->hitlag_mul;
        no_hitlag = (xh->flags & XHF_NO_HITLAG) != 0;
        // (another game's attacker is in its own units: the side it is on, from the hitbox's centre)
        atk_x = xh->game == SM_GAME_ULTIMATE ? atk->posture.pos.x : xh->pos.x;
    } else {
        const Hitbox *hb = &atk->hit.hb[sev->hitbox];
        dealt = ult_stale_damage(w, atk, hb, true);
        // a weapon's hit on a shield stops the shield by its damage alone: the box's own hitlag multiplier (0.6 on Mario's fireball, 0.5 on Luigi's, 0.45 on Pikachu's bolt) is left out (hitlag 4 / 5 / 8 in sp_mario_fire_shield / sp_luigi_fire_shield /
        // sp_pikachu_jolt_shield, claim ult.hit.weapon-shield-stop); an electric box's multiplier stays (ult.hit.shield-elec-stop)
        sh_add = hb->shield_damage, hmul = (atk->kind == SM_KIND_ARTICLE && atk->art.kind != ULT_WK_YOSHI_TAMAGO ? 1.0F : hb->hitlag_mul) * attr_stop_mul(w, e, hb_attr_of(atk, sev->hitbox));
        no_hitlag = (hb->flags & SM_HBF_NO_HITLAG) != 0;
        if (!no_hitlag && shield_plain_stop(w, atk, hb)) hmul = attr_stop_mul(w, e, hb_attr_of(atk, sev->hitbox));
        atk_x = atk->posture.pos.x;
        if (atk->kind == SM_KIND_ARTICLE && (atk->art.kind == ULT_WK_MURABITO_CLAYROCKET || atk->art.kind == ULT_WK_SHIZUE_CLAYROCKET)) sh_add -= 0.5F;   // (the Lloid Rocket's flight hit takes 0.5 less before the multiplier than the script's -3.5 gives: 3.35 against 3.85 on Fox's shield, sp_murabito_rocket_shield 393; a fit from one sample, claim ult.murabito.rocket-shield)
    }
    f32 prev_health = e->hit.shield.health;
    // a parry: the hit lands on the guard-off's just shield (SHIELD_TYPE_JUST_SHIELD, up for shield_just_frame frames after the release): the shield takes no damage, the C++ raises
    // STATUS_GUARD_ON_WORK_FLAG_JUST_SHIELD and the interpreted GuardDamage does the rest (its own stun and motion, the intangibility, the early cancel); claim ult.guard.parry
    const bool parry = ult_parry_hit(e);
    if (!parry) e->hit.shield.health -= (dealt + sh_add) * cp(w, e, "shield_damage_mul");
    // the sword's second box on the same shield in the same tick takes its health as well (sp_eflame_w50e_shield 356: 2 x 0.684 for the two boxes, one logged event; claim ult.w51f.sword-shield)
    if (!parry && atk->kind == SM_KIND_ARTICLE && ult_article_shield_logged(atk)) {
        for (u32 j = 0; j < w->hitlog.n; j++) {
            const HitEvent *o = &w->hitlog.ev[j];
            if (o == sev || o->kind != SM_HEV_SHIELD || o->attacker != sev->attacker || o->victim != sev->victim || o->mute || o->hitbox < 0 || o->hitbox >= SM_HITBOXES) continue;
            const Hitbox *ob = &atk->hit.hb[o->hitbox];
            e->hit.shield.health -= (ult_stale_damage(w, atk, ob, true) + ob->shield_damage) * cp(w, e, "shield_damage_mul");
        }
    }   // (the hitbox's own shield damage is multiplied too: DK's forward smash 22 + 1 on Mario's shield, shield_break_donkey_mario 462; claim ult.guard.shield)
    // the setoff multiplier is scaled by the kind of the attack (common shield_stiff_mul_attack_4 0.725 for the smashes, _attack_air 0.33 for the aerials, shield_setoff_mul_fighter_shot 0.29 for a
    // weapon): shield_fsmash_mario_donkey 415 (the stun value 11.952 = 14.7 x 0.8 x 0.725 x 1.05 + 3), shield_proj_fox_mario 419 (3.487 = 2.1 x 0.8 x 0.29 + 3); claim ult.shield.stiff-mul
    f32 kind_mul = 1.0F;
    if (atk->kind == SM_KIND_ARTICLE) kind_mul = cp(w, e, "shield_setoff_mul_fighter_shot");
    else if (atk->kind == SM_KIND_FIGHTER && atk->game == SM_GAME_ULTIMATE) {
        s32 as = ult_cext(atk)->status;
        if (as == UST_ATTACK_S4 || as == UST_ATTACK_HI4 || as == UST_ATTACK_LW4) kind_mul = cp(w, e, "shield_stiff_mul_attack_4");
        else if (as == UST_ATTACK_AIR) kind_mul = cp(w, e, "shield_stiff_mul_attack_air");
        else if (rapid_loop(w, atk)) { kind_mul = 6.0F; hmul = attr_stop_mul(w, e, hb_attr_of(atk, sev->hitbox)); }   // (ATTACK_100: the rapid jab, Fox: shield_rapid_fox 455, the stun value 6.024 = 0.63 x 0.8 x 6 + 3 and a stop of 3, the box's hitlag multiplier not applied; fitted on one fighter, claim ult.shield.rapid-stiff)
    }
    f32 stun = dealt * cp(w, e, "shield_setoff_mul") * kind_mul * (parry ? cp(w, e, "just_shield_setoff_mul") : 1.0F) + cp(w, e, "shield_setoff_add");   // (GuardDamage's init: the just shield's setoff mul, 1)
    bool egg = atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_YOSHI_TAMAGO;
    f32 hs_dealt = egg ? atk->hit.hb[sev->hitbox].damage * (1.0F + kPattern[0]) : dealt;   // (the egg's shield stop takes its damage unstaled: 6.3 on the second hit as on the first, sp_yoshi_egg_shield 603; claim ult.hit.shield-setoff-shot)
    s32 n = no_hitlag ? 0 : (s32)((hs_dealt * bo(w, e, "hitstop_frame_mul") + bo(w, e, "hitstop_frame_add")) *
                                  hmul * (egg ? 1.0F : shield_hitstop_mul(w, e)));   // (the egg's shield stop has no shield factor: 6 ticks, sp_yoshi_egg_shield 399)
    if (parry && n > 0) n = ult_parry_stop(w, e, n, atk->kind == SM_KIND_FIGHTER);
    x->stop_damage = n > 0 ? n - 1 : 0;
    x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
    x->shield_stun = (s32)stun;
    // GuardDamage's shield keeps the health before the hit for int(hitstop · 0.6) frames of the stop
    // (common 0x2434ca61df; sub_ftStatusUniqProcessGuardDamage_execStop_common)
    x->shield_prev = prev_health;
    x->shield_prev_frames = (s32)((f32)n * ult_cp_hash(w, e, 0x2434ca61dfull));
    f32 v = stun * cp(w, e, "shield_setoff_speed_mul") * (parry ? cp(w, e, "just_shield_speed_rate") : 1.0F), mx = cp(w, e, "shield_setoff_speed_max");   // (a parry's push is just_shield_speed_rate, 0.15, of the guard's: -0.0654 for Mario's jab, shield_parry_jab 392)
    if (v > mx) v = mx;
    f32 away = atk_x < e->posture.pos.x ? 1.0F : -1.0F;
    if (atk->kind == SM_KIND_ARTICLE && ult_article_shield_logged(atk)) away = atk->posture.facing >= 0 ? 1.0F : -1.0F;   // (the sword's and the clones' push runs the way the weapon faces, not away from its place: Pyra's sword past Fox and Mythra's clone beside her both push him toward -x, sp_eflame_w50e_shield 362, sp_elight_w50e_shield 363; claim ult.w51f.sword-shield)
    // what the game's C++ writes to the status work before the change (kept by GuardDamage's pre; the interpreted init reads them): the shield power
    // (the damage the shield took), the setoff multiplier, the health before the hit, the hit stop, the side, the attacker, the damage
    ult_wk_set_float(x, 0x0100000Du, dealt);
    ult_wk_set_float(x, 0x01000011u, kind_mul);   // (the setoff multiplier of the attack kind: the init reads it with shield_setoff_mul and _add; claim ult.shield.stiff-mul)
    ult_wk_set_float(x, 0x0100000Fu, prev_health);
    ult_wk_set_float(x, 0x01000010u, (f32)(n > 0 ? n - 1 : 0));
    ult_wk_set_float(x, 0x0100000Eu, away);
    ult_wk_set_int(x, 0x1100000Fu, (s32)sev->attacker);
    ult_wk_set_int(x, 0x11000010u, (s32)dealt);
    if (parry) {
        ult_wk_set_flag(x, 0x2100000Eu, true);   // (STATUS_GUARD_ON_WORK_FLAG_JUST_SHIELD, kept by GuardDamage's pre: KEEP_GUARD_DAMAGE_FLAG)
        // STATUS_GUARD_ON_WORK_INT_JUST_FRAME (0x11000006): what is left of the window, which GuardDamage's uniq counts down to drop the just shield (Fox's at its frame 3, shield_parry_jab 407).
        // The guard-off's substatus doesn't count it here (the sim runs a status's substatus from its second tick, the game from its first), so the C++ window's count stands in
        (void)ult_wk_set_int(x, 0x11000006u, x->shield_just);
    }
    // a shield with no health left breaks in the tick of the hit: SHIELD_BREAK_FLY begins in the stop (sp_purin_rest_shield 674, shield_break_donkey_mario 542: state 92 from the hit's record,
    // frame 0 and the launch speed set through the whole stop); the push and the stun are not made; claim ult.shield.break-trigger
    if (e->hit.shield.health <= 0.0F) {
        ult_change_status(w, e, 0x5C);
        return;
    }
    ult_change_status(w, e, UST_GUARD_DAMAGE);
    ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, away * v, 0.0F);
    ult_energy_enable(e, ULT_KE_DAMAGE, true);
    x->dmg_brake_mul = 1.0F;
}

// ref: a counter's shield hit (Marth, Lucina, Roy, Chrom; SPECIAL_LW, ShieldModule type 0 up from the script's SHIELD flag): the absorbed hit does no damage, both fighters stop for 20 frames, the
// counter is turned into its SPECIAL_LW_HIT in the hit's own tick, and the attack it will strike back with is given by the C++ in the status work: FLOAT_ATTACK_POWER (0x1000007) the
// absorbed damage, FLOAT_SHIELD_LR (0x1000008) the side, FLAG_IS_ATTACK_ENEMY (0x21000012) (claim ult.counter.hit; sp_marth_counter 337)
static void resolve_counter(World *w, Entity *e, const HitEvent *sev)
{
    Entity *atk = &w->entities[sev->attacker];
    UltExt *x = ult_ext(e);
    s32 hit_st = ult_counter_hit_status(w, e);
    if (!hit_st) return;
    // another game's attack (sm_xhit.h): its XHit's damage, its place in Ultimate's units; nothing of Ultimate's written into it
    const XHit *xh = xg_get(w, sev->xg);
    bool cross = xh && xg_cross(atk, e);
    f32 dealt = cross ? xh->damage : ult_stale_damage(w, atk, &atk->hit.hb[sev->hitbox], false);
    f32 k = cross ? xg_unit_ratio(w, atk, e) : 1.0F;
    f32 ax = atk->posture.pos.x * k, ay = atk->posture.pos.y * k, ax_prev = (atk->kind == SM_KIND_ARTICLE ? atk->posture.pos_prev.x : atk->posture.pos.x) * k;
    e->hit.shield.counter = 0;
    if (hit_st == 0x1E6 && !strcmp(ult_char(w, e)->base.name, "shulk")) {   // Shulk's Vision: no stop of its own, the absorbed damage in the instance float 0x50 and the side in SHIELD_LR, both read by the hit status's init (claim ult.shulk.vision-counter)
        x->stop_damage = 0;
        x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
        if (atk->kind == SM_KIND_FIGHTER && !cross) ult_ext(atk)->jostle_ignore = (s32)cp(w, atk, "hit_stop_invalid_jostle_frame");
        ult_wk_set_float(x, 0x50u, dealt);
        ult_wk_set_float(x, 0x01000007u, ax < e->posture.pos.x ? -1.0F : 1.0F);
        ult_wk_set_flag(x, 0x21000012u, atk->kind == SM_KIND_FIGHTER);
        ult_change_status(w, e, hit_st);
        return;
    }
    f32 at = !strcmp(ult_char(w, e)->base.name, "edge") ? ult_vl(w, e, "param_special_lw", "hit_stop_frame") : ult_counter_param(w, e, "attack_time");   // (Sephiroth's hit_stop_frame 20; param attack_time: Marth / Roy 21, Ike 25, Palutena 16; the trace's hitlag counter shows one less on the hit's tick)
    x->stop_damage = ult_vl_has(w, e, "param_special_lw", "special_lw_counter_speed_x_") ? 0 : at > 1.0F ? (s32)at - 1 : 20;   // (Slip Counter: the counter itself is not stopped)
    if (!strcmp(ult_char(w, e)->base.name, "kamui")) x->stop_damage = 0;   // (Counter Surge: param hit_stop_frame 0, only the attacker stops, sp_kamui_counter 393; claim ult.kamui.counter)
    x->jostle_ignore = (s32)cp(w, e, "hit_stop_invalid_jostle_frame");
    if (ult_toad_counter(w, e)) {   // Toad: the hit status reads FLOAT_SHIELD_LR (0x1000007, the side of the hit) in its first main, so it is set before the change; SHIELD_HIT (0x2100000D) is raised; the damage is the spores' (claim ult.peach.toad-counter)
        ult_wk_set_float(x, 0x01000007u, ax_prev < e->posture.pos.x ? -1.0F : 1.0F);   // (a weapon's side is where it was at the contact: Fox's laser has flown 7 past her by this record)
        ult_wk_set_flag(x, 0x2100000Du, true);
        ult_change_status(w, e, hit_st);
        return;
    }
    if (!strcmp(ult_char(w, e)->base.name, "lucario")) {   // Double Team: the absorbed hit sends Lucario into SPECIAL_LW_SPLIT; its APPEAR (490) init places him by the attacker
        // the C++ hands the status work the attacker: INT_SPLIT_ATTACKER_ID (0x11000007; the init asks sv_battle_object::pos of it) and FLOAT_SPLIT_ATTACKER_POS_X / _Y
        // (0x1000009 / 0x100000A, its place when there is no object: a weapon's), kept through SPLIT (claim ult.lucario.double-team)
        // the change itself is the lua's: SPECIAL_LW's main sees FLAG_SPLIT_TRANSITION (0x2100000C) at its next run and goes to SPLIT, a record after the hit (sp_lucario_pt_counter 329 .. 330)
        x->stop_damage = 0;
        ult_wk_set_flag(x, 0x2100000Cu, true);
        // (the attacker creeps at 1 / slow_mul for slow_frame from the hit: SlowModule::set as Witch Time's; Fox's jab at 0.25 a tick once his stop is out, sp_lucario_pt_counter 342)
        if (atk->kind == SM_KIND_FIGHTER) ult_slow_set(w, atk, (s32)ult_vl(w, e, "param_special_lw", "slow_mul"), (s32)ult_vl(w, e, "param_special_lw", "slow_frame"));
        ult_wk_set_int(x, 0x11000007u, atk->kind == SM_KIND_FIGHTER && !cross ? (s32)(0x50000001u + (u32)entity_index(w, atk)) : 0);   // (LUA_OBJID, ult_lua_int.h)
        ult_wk_set_float(x, 0x01000009u, ax);
        ult_wk_set_float(x, 0x0100000Au, ay);
        return;
    }
    if (!strcmp(ult_char(w, e)->base.name, "gekkouga")) {   // Greninja's Substitute (claim ult.gekkouga.substitute)
        // he takes no stop, the attacker param_special_lw attack_time (22: the generic counter stop) and then creeps at 1 / slow_speed_mul for slow_frame (Fox's tilt at 0.25 from
        // 360); the C++ hands SPECIAL_LW_ATTACK's init the attacker's place at the hit (WORK_FLOAT_ATTACKER_POS_X / _Y / _Z: the warp starts from it, sp_gekkouga_counter_hit 374)
        x->stop_damage = 0;
        bool ok;
        const char *const kPos[3] = { "FIGHTER_GEKKOUGA_STATUS_SPECIAL_LW_WORK_FLOAT_ATTACKER_POS_X", "FIGHTER_GEKKOUGA_STATUS_SPECIAL_LW_WORK_FLOAT_ATTACKER_POS_Y", "FIGHTER_GEKKOUGA_STATUS_SPECIAL_LW_WORK_FLOAT_ATTACKER_POS_Z" };
        const f32 kv[3] = { ax, ay, cross ? 0.0F : atk->posture.pos.z };
        for (u32 i = 0; i < 3; i++) {
            u32 id = ult_lua_cval(kPos[i], &ok);
            if (ok) ult_wk_set_float(x, id, kv[i]);
        }
        // (slow_frame counts from the hit, but the real ticks are phased from the stop's last tick: the attacker's first free tick is a real one, its damage energy's slide creeping with it;
        // sp_gekkouga_counter_hit 361, 365 .. 377, and Fox at his full speed again when the rush's strike launches him at 393)
        if (atk->kind == SM_KIND_FIGHTER && !cross) {
            const s32 stop = (s32)ult_counter_param(w, e, "attack_time") - 1;
            ult_slow_set_at(w, atk, (s32)ult_vl(w, e, "param_special_lw", "slow_speed_mul"), (s32)ult_vl(w, e, "param_special_lw", "slow_frame") - stop, (s32)w->tick + stop);
        }
        ult_change_status(w, e, hit_st);
        return;
    }
    if (!strcmp(ult_char(w, e)->base.name, "trail")) {   // Sora's Counterattack (claim ult.trail.counter): the status stays SPECIAL_LW; its loop reads the work next frame
        // the C++'s shield-hit work: FLAG_SHIELD_HIT, FLOAT_SHIELD_LR (the attacker's side), FLAG_DIRECT (a fighter's own box: the REBOUND path, else straight to the
        // ATTACK as for a weapon), INT_TARGET_ID, FLOAT_ATTACK_POWER (the absorbed damage; SPECIAL_LW_ATTACK's main takes x attack_mul, at least attack_min, at most
        // attack_max), FLAG_IS_ATTACK_ENEMY; the attacker gets IW_FLAG_TRAIL_SPECIAL_LW_REBOUND, which REBOUND's main reads to send it into TRAIL_REBOUND.
        // Sora takes no stop in the hit's tick (the loop sets hitstop_frame_direct / hitstop_frame itself), the attacker the plain hit's (resolve_attacker's slip list).
        // sp_trail_counter 347 .. 354, sp_trail_ctr_fsmash 350 (FLOAT_ATTACK_POWER 14.7 -> 22.05, the strike 27.78)
        x->stop_damage = 0;
        const bool direct = atk->kind == SM_KIND_FIGHTER && !cross;
        bool ok;
        const char *const kNm[] = { "FIGHTER_TRAIL_STATUS_SPECIAL_LW_FLAG_SHIELD_HIT", "FIGHTER_TRAIL_STATUS_SPECIAL_LW_FLAG_DIRECT", "FIGHTER_TRAIL_STATUS_SPECIAL_LW_FLAG_IS_ATTACK_ENEMY" };
        const bool kVal[] = { true, direct, atk->kind == SM_KIND_FIGHTER };
        for (u32 i = 0; i < 3; i++) {
            u32 id = ult_lua_cval(kNm[i], &ok);
            if (ok) ult_wk_set_flag(x, id, kVal[i]);
        }
        u32 id = ult_lua_cval("FIGHTER_TRAIL_STATUS_SPECIAL_LW_FLOAT_SHIELD_LR", &ok);
        if (ok) ult_wk_set_float(x, id, ax_prev < e->posture.pos.x ? -1.0F : 1.0F);
        id = ult_lua_cval("FIGHTER_TRAIL_STATUS_SPECIAL_LW_FLOAT_ATTACK_POWER", &ok);
        if (ok) ult_wk_set_float(x, id, dealt);
        id = ult_lua_cval("FIGHTER_TRAIL_STATUS_SPECIAL_LW_INT_TARGET_ID", &ok);
        // (LUA_OBJID, ult_lua_int.h; 0x50000000 none. A weapon's: its fighter, which SPECIAL_LW_ATTACK's main needs active to scale the strike's step to rebound_distance_min:
        // x 0.711 for Fox's laser, sp_trail_counter_laser 353)
        Entity *tf = direct ? atk : atk->kind == SM_KIND_ARTICLE ? ult_article_credit_fighter(w, atk) : NULL;
        if (ok) ult_wk_set_int(x, id, tf && !cross ? (s32)(0x50000001u + (u32)entity_index(w, tf)) : 0x50000000);
        id = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_FLAG_TRAIL_SPECIAL_LW_REBOUND", &ok);
        if (ok && direct && atk->game == e->game) ult_wk_set_flag(ult_ext(atk), id, true);
        // a weapon goes on: it becomes Sora's and flies on along its line, its life and speed as they were (Fox's laser at 347, owner 0, 7 a tick on past him to its end at 362:
        // sp_trail_counter_laser). The shield contact's end of it is taken back (ult_article.c resolve)
        if (atk->kind == SM_KIND_ARTICLE && !cross) {
            atk->art.outcome &= ~(u32)SM_AOUT_SHIELD;
            article_hand_over(w, atk, e);
            for (u32 i = 0; i < SM_HITBOXES; i++)   // (its hit list starts over, as a reflected one's: the record's hit [] from 347)
                if (atk->hit.hb[i].state != SM_HB_OFF) hitbox_clear_records(&atk->hit.hb[i]);
        }
        return;
    }
    if (!strcmp(ult_char(w, e)->base.name, "kamui")) {   // Corrin's Counter Surge: the hit status's first main reads SHIELD_LR (0x1000008) to pick the turned motion, so the work is set before the change (ult.kamui.counter)
        f32 kp = dealt * ult_counter_param(w, e, "attack_mul"), kl = ult_counter_param(w, e, "attack_min");
        ult_wk_set_float(x, 0x01000007u, kp < kl ? kl : kp);
        ult_wk_set_float(x, 0x01000008u, ax < e->posture.pos.x ? -1.0F : 1.0F);
        ult_wk_set_flag(x, 0x21000011u, atk->kind == SM_KIND_FIGHTER);
        ult_slow_start_counter(w, atk);   // (the attacker's SlowModule: slow_mul 9 for 22 ticks from the hit)
        ult_change_status(w, e, hit_st);
        return;
    }
    if (!strcmp(ult_char(w, e)->base.name, "littlemac")) ult_slow_start_slip(w, atk);   // (the attacker's SlowModule: half rate after one tick of stop, ult.littlemac.slip-slow)
    // Sephiroth's SPECIAL_LW_HIT script branches on FIGHTER_EDGE_STATUS_SPECIAL_LW_FLAG_IS_HIT_SHIELD (0x21000011) in its first frame: the hit version is invincible to frame 12 and makes the
    // flash article at 7 (claim ult.edge.scintilla-counter); set before the change, as Toad's flag
    if (!strcmp(ult_char(w, e)->base.name, "edge")) { ult_wk_set_flag(x, 0x21000011u, true); ult_slow_start_edge(w, atk); }
    ult_change_status(w, e, hit_st);
    f32 power = dealt * ult_counter_param(w, e, "attack_mul");
    f32 lim = ult_counter_param(w, e, "attack_power_limit");
    f32 side = ax < e->posture.pos.x ? -1.0F : 1.0F;
    if (hit_st == 495) {   // K. Rool's Belly Armor reads the power from 0x1000008 (the status init takes it) and the side from 0x1000007 (claim ult.krool.belly)
        ult_wk_set_float(x, 0x01000008u, power < lim ? lim : power);
        ult_wk_set_float(x, 0x01000007u, side);
    } else {
        ult_wk_set_float(x, 0x01000007u, power < lim ? lim : power);   // (the C++'s power: the absorbed damage times attack_mul, at least attack_power_limit; the status init clamps to attack_max)
        ult_wk_set_float(x, 0x01000008u, side);
    }
    // (IS_ATTACK_ENEMY is 0x21000012 for the sword counters; Little Mac's list has COUNTER_ENABLE_GRAVITY there, which his air hit script raises, and the flag at 0x21000013: ult.littlemac.counter-flags)
    ult_wk_set_flag(x, !strcmp(ult_char(w, e)->base.name, "littlemac") ? 0x21000013u : !strcmp(ult_char(w, e)->base.name, "kamui") ? 0x21000011u : 0x21000012u, atk->kind == SM_KIND_FIGHTER);
    if (!strcmp(ult_char(w, e)->base.name, "edge")) {   // Sephiroth's work: FLOAT_SHIELD_DAMAGE (0x1000008) the absorbed damage, FLOAT_SHIELD (0x1000007) what is left of shield_max (ult.edge.flash-hit)
        ult_wk_set_float(x, 0x01000008u, dealt);
        ult_wk_set_float(x, 0x01000007u, ult_vl(w, e, "param_special_lw", "shield_max") - dealt);
    }
}

const HitStage kUltResolve[ULT_RESOLVE_STAGES] = { hit_gather, resolve_victim, resolve_shield };

// The KO: the body's reference point (the probe: hurtbox 0's first end, on the hip) out of the stage's
// blast zone -> Dead (claim ult.dead.check-point).
static void ko_check(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const Stage *st = world_stage(w);
    if (x->status == UST_DEAD || x->status == UST_STANDBY) return;
    // (the blast-zone mark below lasts only the KO: a later death that is not a blast-zone exit, Hero's self-destruct, takes the init's in-place branch)
    bool area_out = false;
    if (ult_wk_get_flag(x, 0x2000002Bu, &area_out) && area_out) ult_wk_set_flag(x, 0x2000002Bu, false);
    if (!st || !x->in_play || x->sit_none || w->rules.lap) return;   // (the victory lap: MatchRules.lap)
    // The entrance and the rebirth are not checked (claim ult.stage.ko-entry-rebirth): Cloud's entry puts his hip 144 above his spawn point
    // and the rebirth starts 100 above the respawn point, both past the top blast zone of a low stage (Norfair: 180, respawn 90),
    // where the game's fighters are neither KO'd on the opening nor again on every revival.
    if (x->status == UST_ENTRY || x->status == UST_REBIRTH) return;
    // a status that put the whole body's hit status OFF (HitModule::set_whole(3): Hero's Zoom, out of the blast zone above for 60 ticks, sp_brave_m3 1700 .. 1740) is not knocked out
    // (claim ult.brave.zoom-ko)
    if (x->whole_lua && e->hit.body.state == SM_HURT_NORMAL + 3) return;
    Vec3 p = e->posture.pos;
    if (!ult_joint_world(w, e, H("hip"), &p) && e->hit.body.nhurt) p = e->hit.hurt[0].wa;
    // The top of the blast zone kills only a fighter flung up by a hit (damage speed up at least common dead_up_damage_speed, 2.4): a recovery that climbs past it lives (sp_pit_air 1042 .. 1060:
    // Pit's Power of Flight to a hip height of 191.5 over Final Destination's 180; claim ult.dead.up-damage-speed)
    bool top = p.y > st->blast.top;
    if (top && p.x >= st->blast.left && p.x <= st->blast.right && p.y >= st->blast.bottom) {
        f32 up = x->en[ULT_KE_DAMAGE].speed[1] > x->en[ULT_KE_DAMAGE_NO_STOP].speed[1] ? x->en[ULT_KE_DAMAGE].speed[1] : x->en[ULT_KE_DAMAGE_NO_STOP].speed[1];
        // (the shield break's flight is the other launch the top kills: Jigglypuff's carries her past it, where she fell back to the stage 1100 ticks
        // later and lay down; Tier 3, claim ult.dead.shield-break-fly; fuzz, softlock purin 93 / 95)
        if (up < ult_cp(w, e, "dead_up_damage_speed") && x->status != 0x5C) return;
    }
    if (p.x < st->blast.left || p.x > st->blast.right || p.y < st->blast.bottom || top) {
        // The C++ marks a blast-zone KO and keeps the point it left at: the Dead status's init (lua2cpp_common sub_dead_uniq_process_init) reads
        // IW_FLAG_DEAD_AREA_OUT (0x2000002B) and IW_FLOAT_DEAD_POS_X / _Y / _Z (0x2A .. 0x2C); with it, the blast (SYS_DEAD) is asked on the blast line, without
        // it the init takes the in-place death's SYS_DEAD2 at virtualcenter. The game's 47 logged KOs ask SYS_DEAD at the hip's x / z (claim ult.dead.area-out).
        ult_wk_set_flag(x, 0x2000002Bu, true);
        ult_wk_set_float(x, 0x2Au, p.x);
        ult_wk_set_float(x, 0x2Bu, p.y);
        ult_wk_set_float(x, 0x2Cu, p.z);
        ult_change_status(w, e, UST_DEAD);
    }
}

// Late: the attackers' side after every victim resolved (the staleness of this frame's hits used the
// queue as it was), then boxes a status change made this frame get their first place.
// A hit the weapon made enters its owner's staleness queue, unless it was reflected (claim ult.fox.bullet-reflect-stale: three reflected hits in a row all took the fresh 1.05). A weapon that
// removes itself in the record of its hit (Hero's Deathball) calls it before.
void ult_article_hit_stale(World *w, Entity *e)
{
    Entity *f = ult_article_credit_fighter(w, e);
    // (a weapon's shield contact enters the queue as a shield use: the second laser into a shield deals less, shield_proj_fox_mario 469; claim ult.shield.weapon-stale)
    bool shd = (e->art.outcome & SM_AOUT_SHIELD) && !(e->art.outcome & SM_AOUT_HIT);
    // (Olimar's Pikmin: a hit of a thrown, smash or aerial Pikmin enters his queue as that move, one entry a use; the cling enters its own when it begins, ult_ft_pikmin_art.inc; claim
    // ult.pikmin.stale: sp_pikmin_fsmash_stale's second forward smash hit takes 0.91, sp_pikmin_colors's purple throw 0.91 after the white one's cling)
    if (f && e->art.kind == ULT_WK_PIKMIN && (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD))) {
        s32 mv = ult_pikmin_stale_move(e);
        if (mv && ult_cart(e)->status != ULT_PK_CLING) stale_push_use(f, mv, shd, ((u32)e->art.id << 16) ^ (u32)(w->tick - (u32)ult_cart(e)->pkw[4]));
        return;
    }
    if (f && (e->art.outcome & (SM_AOUT_HIT | SM_AOUT_SHIELD)) && !ult_cart(e)->reflected) {
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) {
                if (e->art.kind == ULT_WK_MURABITO_TREE) stale_push(f, (s32)(u32)H("special_lw_deforest"), shd);   // (the fallen tree's hit enters Villager's queue as the chop's move: the next chop, staled by it, stops him 13, not 14, sp_murabito_chopfox 891; claim ult.murabito.tree-stale)
                else if (ult_cart(e)->use) stale_push_use(f, art_stale_move(e, e->hit.hb[i].move), shd, e->hit.hb[i].instance);   // (a needle: its throw is one use)
                else stale_push(f, art_stale_move(e, e->hit.hb[i].move), shd);
                break;
            }
    }
}

static bool ult_net_holder(const World *w, const Entity *g);   // (the Villager and Isabelle grab with a net article, below)
void ult_hit_late(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) {
        ult_article_hit_stale(w, e);
        ult_article_late(w, e);
        if (e->kind == SM_KIND_ARTICLE) ult_sound_weapon(w, e);   // (its sound script, on the motion this tick ends with; a removed weapon ran it in art_despawn)
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    ult_article_pacman_hold(w, e);   // (Pac-Man's held fruit from SPECIAL_N_HOLD's first record: ult_ft_pacman_art_fruit.inc)
    for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].flags &= ~ULT_HBF_REPL;
    HitCtx c;
    memset(&c, 0, sizeof c);
    resolve_attacker(w, e, &c);
    UltExt *xe = ult_ext(e);
    if (xe->throw_pending) throw_hit(w, e);
    ko_check(w, e);
    if (xe->catch_target >= 0) {
        // ref: the net article follows the fighter's motion a record later: the first record of the pummel (CATCH_ATTACK 0x3D) still pulls to the net's place of the record before (claim ult.w55b.net-pull-lag;
        // sp_murabito_nrm_grab_b / _d / _f / _u 495: the held fighter's step and stop energy stay as at 494)
        if (!((xe->status == 0x3D || xe->status == 0x3C) && xe->status_frame == 0 && ult_net_holder(w, e))) {   // (CATCH_ATTACK at 494 and CATCH_WAIT at 536 / 490: the net follows a record late)
            ult_joint_world(w, e, H("throw"), &xe->throw_joint);
            // ref: FighterUtil::adjust_butterflynet / the net grab's joint translate: the holder's Throw joint stands butterflynet_capture_offset_x / _y (the victim's param_motion, Fox 0 / 5.0) x the holder's scale
            // along its own x / y axes from the second record of the grab on (the game's joint at 495 / 496 of sp_murabito_nrm_grab_b: the sim's plus 5.0 x the joint's y row, 0.128 / 0.163 off in x with a
            // plain +4.965); claim ult.w55b.net-capture-offset
            if (ult_net_holder(w, e) && xe->catch_target >= 0 && xe->catch_target < w->nentities && !(xe->status == UST_CATCH_PULL && xe->status_frame < 1)) {
                Mat43 tm[SM_MAX_BONES];
                const u32 nt = ult_pose_world(w, e, tm);
                const s16 jb = ult_bone_find(ult_char(w, e), H("throw"));
                const Entity *vv = &w->entities[xe->catch_target];
                if (jb >= 0 && (u32)jb < nt && vv->game == SM_GAME_ULTIMATE) {
                    const f32 ox = ult_pm(w, vv, "butterflynet_capture_offset_x"), oy = ult_pm(w, vv, "butterflynet_capture_offset_y");
                    xe->throw_joint.x += ox * tm[jb].m[0][0] + oy * tm[jb].m[1][0];
                    xe->throw_joint.y += ox * tm[jb].m[0][1] + oy * tm[jb].m[1][1];
                    xe->throw_joint.z += ox * tm[jb].m[0][2] + oy * tm[jb].m[1][2];
                }
            }
        }
        (void)ult_pikmin_chain_hold(w, e, &xe->throw_joint);   // (Olimar's Chain holds on the front Pikmin)
        ult_pickel_catch_line(w, e);   // Steve's fishing line reeling the held fighter in (ult_ft_pickel.c)
    }
    ult_cpp_late(w, e);   // (Ike's Quick Draw sensor, claim ult.ike.quickdraw-sense)
    ult_peach_search(w, e);   // (after the hit phases: the status it starts has its hitbox in this tick's record and hits in the next)
}

// A clank (hitbox against hitbox): each side's hitbox meets the other unless it is more than
// rebound_power_diff stronger; a side that meets it stops for that fighter (a record for its group)
// unless its setoff kind is THRU, and one of kind ON rebounds: RefoundStop for the hitstop of its
// own damage (claim ult.hit.clank; the probe: Mario's forward smash, ON, against Fox's, THRU, 14.7
// against 14: Mario rebounds, Fox's smash goes on).
void ult_clank_side(World *w, Entity *e, const Hitbox *hb, f32 own, f32 theirs, Entity *other, s32 *stop)
{
    UltExt *x = ult_ext(e);
    *stop = 0;
    if (own > theirs + bo(w, e, "rebound_power_diff")) return;
    // the hitbox's group is spent on that fighter, and its hitboxes go at the end of the frame
    hitbox_record_group(&e->hit, hb->group, (s8)entity_index(w, other), SM_REC_CLANK, 0, SM_HIT_RECORDS);
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].group == hb->group) x->clank_clear |= 1u << i;
    // (a fighter in the air does not rebound: its clank only spends the group, as the THRU kind's; REBOUND_STOP's main is the ground's and held Byleth's
    // up air, clanked by an up smash under it, in mid-air for good: fuzz, frozen master 36; Tier 3, claim ult.hit.clank-air)
    if (!(hb->flags & SM_HBF_REBOUND) || e->situation == SM_AIR) {
        // the attack goes on, and like a hit its jostle is cleared (the probe: Fox's 0 from the clank)
        x->en[ULT_KE_JOSTLE].speed[0] = x->en[ULT_KE_JOSTLE].speed[1] = 0.0F;
        x->j_e40 = x->j_e60 = 0.0F;
        return;
    }
    s32 n = hitstop_frames(w, e, own, hb->hitlag_mul);
    *stop = n;
    // the rebound's slide: (damage · rebound_reaction_mul + rebound_reaction_add, at most
    // rebound_reaction_max) · rebound_speed_mul + rebound_speed_add, backward
    f32 r = own * bo(w, e, "rebound_reaction_mul") + bo(w, e, "rebound_reaction_add"), rm = bo(w, e, "rebound_reaction_max");
    if (r > rm) r = rm;
    x->rebound_speed = -(f32)e->posture.facing * (r * bo(w, e, "rebound_speed_mul") + bo(w, e, "rebound_speed_add"));
    ult_change_status(w, e, UST_REBOUND_STOP);
    x->stop_damage = n > 0 ? n - 1 : 0;
}

void ult_on_clank(World *w, Entity *other, u32 ho, Entity *self, u32 hs)
{
    // a weapon meeting a fighter's hitbox (claim ult.fox.bullet-clank): the weapon stops; the fighter's
    // attack goes on
    if (other->kind == SM_KIND_ARTICLE || self->kind == SM_KIND_ARTICLE) {
        Entity *art = other->kind == SM_KIND_ARTICLE ? other : self, *f = art == other ? self : other;
        u32 ha = art == other ? ho : hs, hf = art == other ? hs : ho;
        ult_article_clank(w, art, ha, f, hf);
        HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, (s8)entity_index(w, art), (s8)entity_index(w, f));
        if (ev) {
            ev->hitbox = (s8)ha;
            ev->other = (s8)hf;
            ev->game[ULT_EV_ITEM] = (s32)art->art.id + 1;
        }
        return;
    }
    Hitbox a = other->hit.hb[ho], b = self->hit.hb[hs];
    f32 da = ult_stale_damage(w, other, &a, false), db = ult_stale_damage(w, self, &b, false);
    s32 sa, sb;
    ult_clank_side(w, other, &a, da, db, self, &sa);
    ult_clank_side(w, self, &b, db, da, other, &sb);
    ult_clank_event(w, other, sa, self, sb);
}

// One event a pair and frame, the lower index first (the probe's order), with each side's stop.
void ult_clank_event(World *w, const Entity *a, s32 sa, const Entity *b, s32 sb)
{
    s8 io = (s8)entity_index(w, a), is = (s8)entity_index(w, b);
    s8 lo = io < is ? io : is, hi = io < is ? is : io;
    for (u32 i = 0; i < w->hitlog.n; i++)
        if (w->hitlog.ev[i].kind == SM_HEV_CLANK && w->hitlog.ev[i].attacker == lo && w->hitlog.ev[i].victim == hi) return;
    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, lo, hi);
    if (ev) {
        ev->hitbox = -1;
        ev->hitlag = (io == lo ? sa : sb) > 0 ? (io == lo ? sa : sb) - 1 : 0;
        ev->hitlag_attacker = (io == lo ? sb : sa) > 0 ? (io == lo ? sb : sa) - 1 : 0;
    }
}

// The shield sits on the "throw" node (ModelModule::set_joint_scale("throw") is its scale).
void ult_shield_place(World *w, Entity *e, const Mat43 *bones, u32 nbones)
{
    const UltChar *c = ult_char(w, e);
    s16 b = ult_bone_find(c, H("throw"));
    if (b >= 0 && (u32)b < nbones) {
        e->hit.shield.pos = v3(bones[b].m[3][0], bones[b].m[3][1], bones[b].m[3][2]);
        // Jigglypuff's guard motions scale the shield node (guard_on swells it by up to 6 percent over ten frames, the first Guard frames hold 1.06 and 1.02); the shown bubble is the radius times
        // that scale (ShieldState.size holds the factor, 0 = none; the hit tests keep the radius; claim ult.shield.purin-pulse)
        e->hit.shield.size = 0.0F;
        if (!strcmp(c->base.name, "purin")) e->hit.shield.size = sm_sqrtf(bones[b].m[0][0] * bones[b].m[0][0] + bones[b].m[0][1] * bones[b].m[0][1] + bones[b].m[0][2] * bones[b].m[0][2]);
        return;
    }
    e->hit.shield.pos = e->posture.pos;
}

// The held fighter follows its grabber (LinkModule's capture link): its Rot joint goes to the grabber's
// throw joint each frame, the stop_no_stop energy carrying the step (the probe: the pull's speed is
// the whole gap, and CaptureWait holds the Rot joint on the throw joint; claim ult.grab.capture-link).
static bool ult_net_holder(const World *w, const Entity *g)
{
    const char *n = ult_char(w, g)->base.name;
    return !strcmp(n, "murabito") || !strcmp(n, "shizue");
}

void ult_capture_pull(World *w, Entity *e, f32 speed[2])
{
    UltExt *x = ult_ext(e);
    if (ult_yoshi_swallowed(e)) return;   // (Egg Lay's victim hangs from the tongue by the model constraint: the pull's speed stays what the swallow found, claim ult.yoshi.egg-swallow)
    speed[0] = speed[1] = 0.0F;
    if (x->captured_by < 0 || x->captured_by >= w->nentities) return;
    Entity *g = &w->entities[x->captured_by];
    {   // Isabelle's Fishing Rod pulls the caught fighter along its own fit (ult_ft_shizue_art_rod_hook.inc, claim ult.shizue.rod-pull)
        Vec3 d;
        if (ult_rod_pull_diff(w, e, &d)) { speed[0] = d.x, speed[1] = d.y; return; }
    }
    Vec3 gt = ult_ext(g)->throw_joint, vr;
    // Buster Wolf's victim (DOLLY_SUPER_SPECIAL2_CAPTURE 430): the catch node sits (2.16 ahead, 3.24 below) of Terry's Throw joint; the first step takes Fox there and the later ones (the lifted exec's
    // gap is zero once it is on the node) hold him: the game's stop_no_stop is (-7.0347, 1.0493) in the record of the catch and 0 after (sp_dolly_w47f_buster 376 .. 400; claim ult.dolly.buster-capture)
    if (x->status == 0x1AE) {
        if (x->status_frame > 1) return;
        gt.x += (f32)g->posture.facing * 2.16F, gt.y -= 3.24F;
    }
    if (!ult_joint_world(w, e, H("rot"), &vr)) return;
    speed[0] = gt.x - vr.x;
    speed[1] = gt.y - vr.y - 0.02F;   // (the held fighter's Rot sits 0.02 higher in the game: -0.012 against our 0.008 in every hold; fitted, claim ult.grab.capture-height)
    (void)ult_grapple_step(w, e, g, vr, speed);   // (Samus's beam: the first step stops at its tip, the second is this one)
}

// The held fighter's pulled / wait / damage motion has a high and a low variant (capture_pulled_hi / _lw): Donkey Kong's grab plays the high ones (sp_donkey_cargo_*: capture_pulled_hi 0x11b11f4cb6,
// capture_wait_hi 0xf8b734bcb from 372 / 391), every other holder in the traces the low ones. The rule of the game's status_CapturePulled is not known: claim ult.dk.capture-hi
static bool e_air(const Entity *v) { return v->situation == SM_AIR; }
static bool cap_holder_hi(const World *w, const Entity *v)
{
    static const char *const kHiHolders[] = { "donkey", "marth", "lucina", "roy", "chrom", "daisy", "simon", "richter", "szerosuit", "pfushigisou", "dedede", "mewtwo", "yoshi", "cloud", "ness", "ken", "ryu", "dolly", "jack", "littlemac", "palutena", "sheik", "eflame", "elight", "edge", "murabito", "ike", "peach", "krool", "captain", "wario", "bayonetta" };   // (wave 55c: Captain and Wario, claim ult.w55c.capture-hi; Bayonetta: hits_grab_bayonetta 397; the common grab's high variants in the recordings; claim ult.sword.capture-hi)
    const UltExt *x = ult_cext(v);
    if (x->captured_by < 0 || x->captured_by >= w->nentities) return false;
    const char *hn = ult_char(w, &w->entities[x->captured_by])->base.name;
    for (size_t i = 0; i < sizeof kHiHolders / sizeof *kHiHolders; i++)
        if (!strcmp(hn, kHiHolders[i])) return true;
    return false;
}
static u64 cap_motion(const World *w, const Entity *v, const char *which)
{
    {   // Mega Man's grab: the victim plays the clips of his own folder (claim ult.rockman.capture-clip; the plain victim's group)
        const UltExt *xv = ult_cext(v);
        if (xv->captured_by >= 0 && xv->captured_by < w->nentities && !strcmp(ult_char(w, &w->entities[xv->captured_by])->base.name, "rockman"))
            return !strcmp(which, "pulled") ? 0x16d3628550ULL : !strcmp(which, "wait") ? 0x142b9375aaULL : 0x169b7d3f7dULL;
    }
    {   // Snake's grab: the clips of his own folder (claim ult.snake.capture-clip)
        const UltExt *xv = ult_cext(v);
        if (xv->captured_by >= 0 && xv->captured_by < w->nentities && !strcmp(ult_char(w, &w->entities[xv->captured_by])->base.name, "snake"))
            return !strcmp(which, "pulled") ? 0x1497754e7bULL : !strcmp(which, "wait") ? 0x12c0190ef6ULL : 0x147c9baf11ULL;
    }
    {   // Wii Fit's grab: the victim plays capture_<pulled|wait|damage>_wiifit_hi (claim ult.w50e.wiifit-capture-clip; the names hash to the motions of sp_wiifit_nrm_grab_*)
        const UltExt *xv = ult_cext(v);
        if (xv->captured_by >= 0 && xv->captured_by < w->nentities && !strcmp(ult_char(w, &w->entities[xv->captured_by])->base.name, "wiifit")) {
            char nw[48];
            snprintf(nw, sizeof nw, "capture_%s_wiifit_hi", which);
            return H(nw);
        }
    }
    bool hi = cap_holder_hi(w, v);
    if (!hi && !strcmp(which, "pulled") && e_air(v)) hi = true;   // (a fighter caught in the air is pulled in the high motion until the tick after it lands; claim ult.samus.grapple-air)
    char nm[40];
    snprintf(nm, sizeof nm, "capture_%s_%s", which, hi ? "hi" : "lw");
    return H(nm);
}

// Thrown: the model is constrained to the thrower's throw joint (status_Thrown_common: LinkModule's model constraint, thrown_offset): ult_pose_world puts the Rot joint on it (claim
// ult.grab.thrown-offset); the fighter's position is the Trans joint under it: the Rot joint less its rest offset from Trans, turned to the facing (the game's Trans is the yaw of
// the facing, 90 degrees: the offset's z lands on x, negated for the facing +1; the trace's pos equals it to the f32 in x and y).
void ult_thrown_place(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((x->status != UST_THROWN && !ult_special_constrained(x->status)) || x->captured_by < 0 || x->captured_by >= w->nentities) return;
    // Force Palm's THROWN record keeps the held place (sp_lucario_w42e_palmgrab 400: x as at 399; the next record is the fly's first)
    if (x->status == UST_THROWN && x->status_frame == 0 && x->prev_status == UST_CAPTURE_WAIT && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "lucario") &&
        ult_cext(&w->entities[x->captured_by])->status == 485)
        return;
    if (ult_rod_thrown_place(w, e)) return;   // (Isabelle's Fishing Rod swings the thrown fighter on its own path, ult_ft_shizue_art_rod_hook.inc)
    if (x->status == UST_THROWN && ult_special_victim(x->prev_status) && !ult_special_constrained(x->prev_status)) return;   // (thrown out of a cling: the fighter has stayed where it was caught)
    Vec3 vr;
    if (!ult_joint_world(w, e, H("rot"), &vr)) return;
    const UltChar *c = ult_char(w, e);
    s16 b = ult_bone_find(c, H("rot"));
    if (b < 0) return;
    f32 s = ult_fp(w, e, "scale");
    Vec3 rest = c->skel.rest_translate[b];
    const bool gao_swing = x->status == 0x17A && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "gaogaen");   // (Alolan Whip's Lariat clip animates the Rot joint, the place is the animated form's: claim ult.gaogaen.follow-hang)
    if (ult_special_shouldered(x->status) || gao_swing || x->status == 458 || (x->status == 234 && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "kirby"))) {   // (Kirby's Inhale only: Dedede's DRINK is exact with the rest translate, sp_dedede_inhale_hit)
        // Donkey Kong's cargo: the Trans joint is the constrained Rot joint carried back by the Rot joint's whole animated local transform: pos = Rot.t - Rot.lin . Rl^-1 . t_local, Rl the clip's
        // rotation of Rot (the node turns it, the clip's own turn comes off again), t_local its translation (0, 7.396, 0.282); exact over 427 .. 440 of sp_donkey_cargo_walk (the walk's lean moves
        // the place by up to 1.9 in x). Claim ult.dk.cargo-place
        Mat43 m[SM_MAX_BONES];
        BonePose bp[SM_MAX_BONES];
        u32 nb = ult_pose_world_raw(w, e, m);   // (the held fighter is placed from its own unstretched pose: the wide rule would feed the place back into itself)
        ult_pose_local(w, e, bp);
        if ((u32)b >= nb) return;
        f32 q[4] = { 0, 0, 0, 1 };
        if (bp[b].flags & SM_BONE_QUAT) memcpy(q, bp[b].r, sizeof q);
        else anim_euler_to_quat(bp[b].r, q);
        anim_quat_normalize(q);
        const f32 qx = q[0], qy = q[1], qz = q[2], qw = q[3];
        const f32 C[3][3] = { { 1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw) },
                              { 2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw) },
                              { 2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy) } };
        const f32 tl[3] = { bp[b].t.x, bp[b].t.y, bp[b].t.z };
        f32 u[3], v[2];
        for (int j2 = 0; j2 < 3; j2++) u[j2] = C[0][j2] * tl[0] + C[1][j2] * tl[1] + C[2][j2] * tl[2];   // Rl^T . t
        const Mat43 *R = &m[b];
        for (int i2 = 0; i2 < 2; i2++) v[i2] = R->m[0][i2] * u[0] + R->m[1][i2] * u[1] + R->m[2][i2] * u[2];   // (row i of the Rot matrix is its basis vector i: the column convention is the transpose)
        e->posture.pos.x = R->m[3][0] - v[0];
        e->posture.pos.y = R->m[3][1] - v[1];
        return;
    }
    if (x->status == 0x17C && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "gaogaen")) {
        // Alolan Whip's FAILURE: the Rot joint is on the holder's node (no offset) and the fighter's place is the node's less the Rot joint's rest height, the facing's depth (the thrown form, not
        // the turned rest vector: the node swings but Fox's place keeps (0.2, -7.99) from it, sp_gaogaen_whip_le 416 .. 427); claim ult.gaogaen.failure-place
        e->posture.pos.x = vr.x - (f32)e->posture.facing * s * rest.z;
        e->posture.pos.y = vr.y - s * rest.y;
        return;
    }
    if (x->status != UST_THROWN || x->prev_status == 458) {   // (and Kazuya's throw: the Rot joint still hangs on the node in the tick of the hit, sp_demon_dhit 421)
        // a special catch's victim: the Trans joint under the constrained Rot joint, turned the way the node turns it (the Rot joint's whole orientation, not the facing's yaw alone):
        // pos = Rot.t - Rot.lin . rest (claim ult.catch.hold-place; Flame Choke 349 .. 386 and Koopa Klaw 372 .. 450)
        Mat43 m[SM_MAX_BONES];
        u32 nb = ult_pose_world_raw(w, e, m);   // (the held fighter is placed from its own unstretched pose: the wide rule would feed the place back into itself)
        if ((u32)b >= nb) return;
        const Mat43 *R = &m[b];
        e->posture.pos.x = R->m[3][0] - (rest.x * R->m[0][0] + rest.y * R->m[1][0] + rest.z * R->m[2][0]);
        e->posture.pos.y = R->m[3][1] - (rest.x * R->m[0][1] + rest.y * R->m[1][1] + rest.z * R->m[2][1]);
        return;
    }
    // While the constraint holds, the game's Trans joint is the Rot joint less the Rot rest offset turned by the model's orientation: the constrained Rot basis (normalised: the throw
    // joint's squash, Squirtle's shell, stays out; times the victim's scale) taken back through the clip's own rotation of Rot, which the retargeted thrown clips turn by 180 degrees about y
    // (the facing's yaw alone is the same only where the throw joint's axes lie along the world's: Falco's back and up throws stand 0.6 off in x with it). Exact over the throws of
    // sp_falco_nrm_grab_b / _u, sp_roy_nrm_grab, sp_ridley_m_grab_f, sp_pzenigame_nrm_grab_u, sp_popo_throw_f. Claim ult.w49c.thrown-place
    if (ult_thrown_rot_active(w, e)) {
        Mat43 m[SM_MAX_BONES];
        BonePose bp[SM_MAX_BONES];
        u32 nb = ult_pose_world_raw(w, e, m);   // (the held fighter is placed from its own unstretched pose: the wide rule would feed the place back into itself)
        ult_pose_local(w, e, bp);
        if ((u32)b < nb) {
            const Mat43 *R = &m[b];
            f32 q[4] = { 0, 0, 0, 1 };
            if (bp[b].flags & SM_BONE_QUAT) memcpy(q, bp[b].r, sizeof q);
            else anim_euler_to_quat(bp[b].r, q);
            anim_quat_normalize(q);
            const f32 qx = q[0], qy = q[1], qz = q[2], qw = q[3];
            const f32 C[3][3] = { { 1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw) },
                                  { 2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw) },
                                  { 2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy) } };
            f32 u[3], n[3][2];
            for (int j2 = 0; j2 < 3; j2++) u[j2] = C[0][j2] * rest.x + C[1][j2] * rest.y + C[2][j2] * rest.z;   // Rl^-1 . rest
            for (int i2 = 0; i2 < 3; i2++) {
                const f32 len = sm_sqrtf(R->m[i2][0] * R->m[i2][0] + R->m[i2][1] * R->m[i2][1] + R->m[i2][2] * R->m[i2][2]);
                const f32 k = len > 0.0F ? s / len : 0.0F;
                n[i2][0] = R->m[i2][0] * k, n[i2][1] = R->m[i2][1] * k;
            }
            e->posture.pos.x = R->m[3][0] - (n[0][0] * u[0] + n[1][0] * u[1] + n[2][0] * u[2]);
            e->posture.pos.y = R->m[3][1] - (n[0][1] * u[0] + n[1][1] * u[1] + n[2][1] * u[2]);
            return;
        }
    }
    e->posture.pos.x = vr.x + (f32)e->posture.facing * s * rest.z;
    e->posture.pos.y = vr.y - s * rest.y;
}

// The thrown motion a thrower's throw plays on this victim: thrown_f / _b / _hi / _lw, with the suffix of the victim's kind (the thrower's package carries
// e01thrown*_big / _girl / _dx next to the plain ones). Observed with Mario throwing forward at each fighter (claim ult.grab.thrown-variant); the game decides it in
// native code that is not read.
u64 ult_thrown_motion(const World *w, const Entity *v, u64 base)
{
    static const char *const kBig[] = { "donkey", "koopa", "dedede", "krool", "plizardon", "ridley", NULL };
    static const char *const kGirl[] = { "peach", "daisy", "zelda", "palutena", "rosetta", NULL };
    static const char *const kDx[] = { "kirby", "metaknight", "purin", NULL };
    const char *nm = ult_char(w, v)->base.name, *suffix = NULL, *dir = NULL;
    for (int i = 0; kBig[i]; i++) if (!strcmp(nm, kBig[i])) suffix = "big";
    for (int i = 0; kGirl[i]; i++) if (!strcmp(nm, kGirl[i])) suffix = "girl";
    for (int i = 0; kDx[i]; i++) if (!strcmp(nm, kDx[i])) suffix = "dx";
    if (!suffix) return base;
    if (base == H("thrown_f")) dir = "f";
    else if (base == H("thrown_b")) dir = "b";
    else if (base == H("thrown_hi")) dir = "hi";
    else if (base == H("thrown_lw")) dir = "lw";
    if (!dir) return base;
    char buf[40];
    snprintf(buf, sizeof buf, "thrown_%s_%s", dir, suffix);
    return H(buf);
}

// Where a held fighter is let go (the throw's ATK_HIT_ABS): where the constraint left it.
static void ult_throw_place(World *w, Entity *v, Entity *g)
{
    (void)w, (void)v, (void)g;
}

// --- grab and throw ---------------------------------------------------------------------------------
// ref: CatchModule (the catch boxes against the others' hurtboxes, COLLISION_SITUATION_MASK by the
// victim's situation), common status_CatchPull / status_CapturePulled: on a contact the grabber
// pulls (CatchPull) and the grabbed one is pulled (CapturePulled) the same frame.
// Peach's / Daisy's Bomber (SPECIAL_S_JUMP, 0x1E1): its script's search sphere (3.5 on the hip, made at frame 0) touching an opponent's hurtbox in the normal state ends the dash
// in SPECIAL_S_HIT_END (0x1E2) in the same tick, and sets FIGHTER_PEACH_STATUS_SPECIAL_S_JUMP_FLAG_TOUCH_SEARCH (0x2100000E). The sphere is the hip of this tick's pose against the
// opponents' hurtboxes of the same tick (sp_peach_hit_smash 346: gap +1.43, 347: -1.14, the game's status is HIT_END at 347). The C++ that does it is not read (no lua reads the flag):
// the rule is the contact test of a catch box. claim ult.peach.bomber-search
void ult_peach_search(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltGrabBox *b = &x->grab[ULT_GRABBOXES - 1];
    if (!b->active || !b->_pad1[0] || x->status != 0x1E1) return;
    for (s32 vi = 0; vi < w->nentities; vi++) {
        Entity *v = &w->entities[vi];
        if (v == e || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE || v->fighter.port == e->fighter.port) continue;
        UltExt *xv = ult_ext(v);
        if (!xv->in_play || xv->captured || xv->sit_none) continue;
        f32 r = ult_fp(w, v, "scale");
        for (u32 h = 0; h < v->hit.body.nhurt; h++) {
            const Hurtbox *hu = &v->hit.hurt[h];
            if (hu->state != SM_HURT_NORMAL) continue;
            if (!hit_test_capsules(b->pos, b->pos, b->size, hu->wa, hu->wb, hu->radius * r)) continue;
            x->sflag |= 1u << 14;
            ult_change_status(w, e, 0x1E2);
            ult_hit_place(w, e);   // (the new status's hitbox is in this tick's record)
            return;
        }
    }
}

void ult_grab_phase(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return;
    UltExt *x = ult_ext(e);
    // another game's fighter the boundary no longer holds for us (it dropped it: our move ended without a throw, a third party's hit): the catch is over
    if (x->catch_target >= 0 && x->catch_target < w->nentities && !entity_peer(&w->entities[x->catch_target], e) && xg_held_by(w, &w->entities[x->catch_target]) != entity_index(w, e)) {
        x->catch_target = -1;
        x->xg_catch_vst = 0;
    }
    if (x->catch_target >= 0 || x->stopped) return;
    ult_tantan_catch_return(w, e);   // (Min Min's whiffed grab, ult_ft_tantan_art_grab.inc)
    s8 me = (s8)entity_index(w, e);
    if ((x->status == UST_CATCH || x->status == 0x39) && x->grab[0].active) ult_tantan_reach_arms(w, e);   // (Min Min's grab: the arms show from the record the box stands, ult_ft_tantan_art_grab.inc)
    for (u32 g = 0; g < ULT_GRABBOXES; g++) {
        const UltGrabBox *b = &x->grab[g];
        if (!b->active || b->_pad1[0]) continue;
        for (s32 vi = 0; vi < w->nentities; vi++) {
            Entity *v = &w->entities[vi];
            // (one player's bodies never grab each other: Rosalina and her Luma; ARCHITECTURE §2.9)
            if (vi == me || v->kind != SM_KIND_FIGHTER || v->fighter.port == e->fighter.port) continue;
            if (!entity_peer(v, e)) {
                // another game's fighter, or this game's on the other side of a split (sm_xhit.h): its game answers for its body, the boundary holds it
                if (!xg_grab_crossing(w, e, v)) continue;
                bool gr = !(b->situation & 3u) || (b->situation & 1u), air = !(b->situation & 3u) || (b->situation & 2u);
                if (!xg_grab_reach(w, e, v, b->pos_prev, b->pos, b->size, gr, air) || !xg_capture(w, e, v)) continue;
                // a special catch's box (Flame Choke, Flying Slam, Monkey Flip, Inhale, ...: its status argument names the victim's own status) goes on into the move's own
                // catch status with the boundary holding the fighter, as for this game's fighters; the move's ATK_HIT_ABS then throws it (throw_hit_body)
                const u32 vst = (u32)b->_pad1[1] | (b->situation & 0x80u ? 0x100u : 0u);
                if (vst != 0 && vst != (u32)UST_CAPTURE_PULLED && ult_special_catch_foreign(w, e, vi, vst)) return;
                x->catch_target = (s8)vi;
                ult_change_status(w, e, UST_CATCH_PULL);
                ult_joint_world(w, e, H("throw"), &x->throw_joint);
                // (Yoshi's grab: another game's fighter in his mouth is out of sight to the throw's release, as ours (ult_body_unseen). The playtest 2026-12-30, yoshi-fox note 7)
                if (!strcmp(ult_char(w, e)->base.name, "yoshi")) xg_hold_hide(w, v, true);
                return;
            }
            UltExt *xv = ult_ext(v);
            if (!xv->in_play || xv->captured || xv->sit_none || ult_body_status(v) >= 2) continue;
            if (w->xholds.n && xg_held_by(w, v) >= 0) continue;   // held by another game's fighter
            // COLLISION_SITUATION_MASK_G (1) / _A (2)
            u32 mask = v->situation == SM_GROUND ? 1u : 2u;
            if ((b->situation & 3u) && !(b->situation & mask)) continue;
            f32 r = ult_fp(w, v, "scale");
            bool touch = false;
            const u32 sp_vst = (u32)b->_pad1[1] | (b->situation & 0x80u ? 0x100u : 0u);
            const bool sp_catch = sp_vst != 0 && sp_vst != (u32)UST_CAPTURE_PULLED && strcmp(ult_char(w, e)->base.name, "kirby");   // (a special catch's box, one that names the victim's status: its reach leaves out the limbs' hurtboxes (collision part etc); Kirby's Inhale has its own reach rule below)
            if (w->rules.xg_loopback) {
                // the loopback rule (sm_xhit.h): the victim's geometry through the boundary (ult_xg_test_grab)
                touch = xg_grab_touch_loopback(w, e, v, b->pos_prev, b->pos, b->size);
            } else {
                for (u32 h = 0; h < v->hit.body.nhurt && !touch; h++) {
                    const Hurtbox *hu = &v->hit.hurt[h];
                    if (!(hu->flags & SM_HURTF_GRABBABLE) || hu->state >= SM_HURT_NORMAL + 2) continue;
                    // Alolan Whip's catch boxes (reach 8 + 4) do not take Fox's arm hurtboxes (collision part etc): the game catches at 402 where the arm is in reach from 400 (sp_gaogaen_whip_air); the generic grabs
                    // reach them (the Ice Climbers' and Olimar's). Claim ult.gaogaen.whip-reach
                    if (ult_char(w, v)->hurt[h].pbit == 2 && (sp_catch || (strcmp(ult_char(w, e)->base.name, "popo") && strcmp(ult_char(w, e)->base.name, "nana") && strcmp(ult_char(w, e)->base.name, "pikmin") && strcmp(ult_char(w, e)->base.name, "kirby")))) continue;   // (every other fighter's grab leaves the arms out too: Fox's standing grab does not reach the dummy's hand at a 3.6 gap, input_buffer_hitflinch_fox 736; the Ice Climbers', Olimar's and Kirby's inhale do, 54h; claim ult.grab.arm-hurtboxes)
                    // (collision part etc only, pbit 2: ULT_HPART_OTHER also holds body_legs, Bayonetta's hips and legs, which a grab takes; hits_grab_bayonetta 397, claim ult.grab.arm-hurtboxes)
                    // (Min Min's grab box reaches one step further than it is listed: the game tests from the listed node to the next record's: 14.38 out from the first (frame 17), 3.88 after; claim ult.tantan.catch-sweep)
                    Vec3 ga = b->pos_prev, gb = b->pos;
                    if (x->status == UST_CATCH && !strcmp(ult_char(w, e)->base.name, "tantan")) {
                        // (the sweep is fitted with the body_legs hurtboxes out: with them in, Fox's hip is in reach a record early, sp_tantan_w45b_grab_r321 364 against the game's 365)
                        if (ult_char(w, v)->hurt[h].pbit == 8) continue;
                        ga = b->pos, gb = v3(b->pos.x + (f32)e->posture.facing * (x->status_frame == 17 ? 14.38F : 3.88F), b->pos.y, b->pos.z);
                    }
                    touch = hit_test_capsules(ga, gb, b->size, hu->wa, hu->wb, hu->radius * r);
                }
            }
            // Kirby's Inhale catches a tick later than the plain test (claim ult.kirby.inhale-catch-delay, sp_kirby_copy_*): the start box (status 476) needs to be 0.25 into the victim's hurtbox
            // (Fox -0.3 is caught at 382, Luigi -0.19 and Yoshi -0.01 are not) and the loop's boxes (481) catch from their second tick (the first catches at 384, the boxes of 383 reach every victim)
            if (touch && b->_pad1[1] && (x->status == 476 || x->status == 481) && !strcmp(ult_char(w, e)->base.name, "kirby")) {
                if (x->status == 481 && x->status_frame == 0) touch = false;
                else if (x->status == 476) {
                    touch = false;
                    for (u32 h = 0; h < v->hit.body.nhurt && !touch; h++) {
                        const Hurtbox *hu = &v->hit.hurt[h];
                        if (!(hu->flags & SM_HURTF_GRABBABLE) || hu->state >= SM_HURT_NORMAL + 2) continue;
                        touch = hit_test_capsules(b->pos_prev, b->pos, b->size - 0.25F, hu->wa, hu->wb, hu->radius * r);
                    }
                }
            }
            if (!touch) continue;
            // a special catch (the box's status argument names the victim's own status: Flame Choke, Koopa Klaw, ...; ult_catch_special.c) is not a plain grab
            {
                u32 vst = (u32)b->_pad1[1] | (b->situation & 0x80u ? 0x100u : 0u);
                if (vst != 0 && vst != (u32)UST_CAPTURE_PULLED && ult_special_catch(w, e, vi, vst)) return;
            }
            if ((sp_vst == 0 || sp_vst == (u32)UST_CAPTURE_PULLED) && ult_lying_uncatchable(v)) continue;   // (a plain grab passes over a fighter lying on the floor: claim ult.grab.down-immune)
            x->catch_target = (s8)vi;
            xv->captured_by = me;
            xv->captured = 1;
            // the hold lasts capture_cut_frame + percent * capture_cut_frame_damage frames (claim ult.grab.cut-frame; hits_grab_dash: 90 at 0 %)
            xv->capture_timer = (s16)(ult_cp(w, v, "capture_cut_frame") + v->fighter.percent * ult_cp(w, v, "capture_cut_frame_damage"));
            // (the dash grab pulls in its own status: CatchDash 0x39 -> CatchDashPull 0x3A; hits_grab_dash 337. The probe logs no grab event for it:
            // its grab event comes with CatchPull, divergence ult.probe.dash-grab-event)
            bool dash = x->status == 0x39;
            bool chain = ult_pikmin_chain_caught(w, e, v);   // (Olimar's Chain: he stays in CATCH while the Pikmin hold, and the probe logs no grab event; ult_ft_pikmin_art_chain.inc)
            extern s32 ult_lucario_palm_status(World * w, const Entity *e);
            s32 palm = ult_lucario_palm_status(w, e);   // (Lucario's Force Palm: SPECIAL_S_THROW holds, no grab event; claim ult.lucario.palm-catch)
            if (!dash && !chain && palm < 0) hitlog_add(w, SM_HEV_GRAB, me, (s8)vi);
            Vec3 grapple_box = b->pos;
            if (!chain) ult_change_status(w, e, palm >= 0 ? palm : dash ? 0x3A : UST_CATCH_PULL);
            ult_change_status(w, v, UST_CAPTURE_PULLED);
            xv->mouth_held = !strcmp(ult_char(w, e)->base.name, "yoshi");   // (in his mouth: ult_body_unseen)
            if (!chain) ult_tantan_catch_arms(w, e, v);   // (Min Min's pull shows her arms, ult_ft_tantan_art_grab.inc; the dash grab's too, sp_tantan_w41e_dgrab 344)
            ult_grapple_catch(w, e, v, grapple_box);
            ult_joint_world(w, e, H("throw"), &x->throw_joint);
            (void)ult_pikmin_chain_hold(w, e, &x->throw_joint);
            return;
        }
    }
}

static void throw_hitbox(const UltExt *x, Hitbox *hb)
{
    memset(hb, 0, sizeof *hb);
    hb->damage = x->throw_damage;
    hb->angle = (s16)x->throw_angle;
    hb->kbg = x->throw_kbg;
    hb->wkb = x->throw_fkb;
    hb->bkb = x->throw_bkb;
    hb->hitlag_mul = 1.0F;
    hb->sdi_mul = 1.0F;
    if (x->throw_set & 2) hb->game |= 4u << 4;   // (ATTACK_LR_CHECK_B as throw_hit's: the dry run's launch has the real one's side)
    hb->move = x->motion;
    hb->instance = x->attack_instance;
}

// ref: claim ult.captain.dive-throw-event: Falcon Dive's throw logs its hit twice, one record before the victim is let go (damage 0, the victim still Thrown, no stop and no stun) and in the record of
// the release (the damage taken): both with the numbers of the final percent. The first is the real hit run on the victim and taken back (its entity and the stale queue as they were), its event
// kept with the damage and the stun it had not yet dealt.
static void throw_preview_ev(World *w, Entity *e, bool finish_cam, bool turn_ahead)
{
    UltExt *x = ult_ext(e);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    if (v->game != SM_GAME_ULTIMATE || v->kind != SM_KIND_FIGHTER) return;
    Hitbox hb;
    throw_hitbox(x, &hb);
    Entity saved = *v;
    u32 n0 = w->hitlog.n;
    // a back throw whose script turns the thrower in the frame of the hit (Pac-Man, Falco, Palutena, Squirtle; Dolly's turn comes before the macro): the dry run launches the way the real hit will
    const s32 fac0 = e->posture.facing;
    if (turn_ahead && !(x->throw_set & 2)) e->posture.facing = -fac0;   // (an ABS with the B lr check launches against the facing already)
    // PB-W-UFX-ENDS (claim ult.grab.finish-camera-quiet): the dry run's cosmetic events are not sent. Its hit runs the victim's damage status (the interpreted
    // DAMAGE_FLY's pre / init / main) and the entity is taken back afterwards, but the effects and sounds that status code asked went out: a SYS_FLYROLL_SMOKE
    // (and its kill_kinds) one record before the real launch's on every finish-camera throw (fx sweep 2026-12-09: 19 duplicates, 25 ours-only rows).
    // The game logs no request in that record. Presentation only: the sink is step context (sm_sim.h), the sim never reads it.
    Sim *sim = sim_of(w);
    const SimEventSink sink = sim->events;
    sim->events.emit = NULL;
    apply_damage(w, v, e, &hb, -1, -1, SM_HSRC_THROW);
    sim->events = sink;
    e->posture.facing = fac0;
    *v = saved;
    for (u32 i = n0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_DAMAGE) continue;
        if (finish_cam) {   // (the finish camera's dry run adds the throw's damage to the percent and takes it off again: the float residue is the event's damage and stays in the percent; Dolly's 1.89 + 12.6 - 12.6 = 1.8900003, sp_dolly_nrm_grab_f 559)
            const f32 p = saved.fighter.percent, back = (p + ev->damage) - ev->damage;
            ev->damage = back - p;
            v->fighter.percent = back;
            if (ev->damage == 0.0F) ev->mute = 1;   // (a residue of exactly 0 is a zero-damage event, which the probe does not log: Simon's throws of an undamaged Fox, sp_simon_m_grab_b 494; claim ult.w55c.finish-cam-table)
        } else {
            ev->damage = 0.0F;
        }
        ev->game[ULT_EV_HITSTUN] = 0;
        if (!finish_cam) ev->attacker = -1;
        ev->hitlag_attacker = 0;
        if (finish_cam) ev->hitlag = 0;
    }
}

static void throw_preview(World *w, Entity *e) { throw_preview_ev(w, e, false, false); }

// ref: macros::CHECK_FINISH_CAMERA(x, y) of the throw scripts (Mario's back throw, Terry's, Joker's, Banjo and Kazooie's, Dolly's, Falco's, Little Mac's, Palutena's, Pac-Man's ...): the game runs the
// throw's hit through the victim's damage calculation (the finish camera's KO check) and the probe logs it: a damage event of the throw one record before the real one, with the real numbers but
// a zero damage, no stop and no stun, the victim still held. Claim ult.grab.finish-camera-event. The ATTACK_ABS data was set by an earlier frame's script (Dolly's at 531, the macro at 559);
// turn_ahead: the script turns the thrower (REVERSE_LR) before the frame of its ATK_HIT_ABS ends.
// The game logs the dry run for some throws only; which is not read (the macro's two arguments do not tell: Dolly's down throw (0, 10) logs it, Terry's up throw (0, 20) and Simon's back throw (20, 4) do not),
// so the throws seen to log it are listed: fighter, and the throw's motion bits (1 forward, 2 back, 4 up, 8 down).
static bool finish_cam_logged(World *w, Entity *e)
{
    static const struct { const char *name; u32 dirs; } kLogged[] = {
        { "mario", 2 }, { "dolly", 1 | 2 | 8 }, { "jack", 1 | 2 | 4 | 8 }, { "buddy", 2 }, { "pacman", 2 }, { "pzenigame", 2 }, { "palutena", 1 | 2 | 4 | 8 }, { "falco", 2 | 4 },
        { "krool", 1 | 2 | 4 }, { "zelda", 1 | 2 | 4 }, { "reflet", 1 }, { "luigi", 1 }, { "simon", 1 | 2 | 8 }, { "richter", 1 | 2 | 8 }, { "captain", 8 }, { "wario", 2 }, { "murabito", 1 | 2 | 4 | 8 },   // (wave 55c: sp_simon_nrm_grab_b / _f / _d, sp_richter_nrm_grab_*, sp_captain_nrm_grab_d, sp_wario_nrm_grab_b; wave 53d: sp_krool_nrm_grab_*, sp_zelda_nrm_grab_*, sp_reflet_w53d_grab_f, sp_luigi_w53d_grab_f; Mario's f / u log it in the nrm scripts but not in hits_pummel_throw_f / _u: divergence ult.w53d.finish-cam-mario)
    };
    const UltChar *c = ult_char(w, e);
    const UltExt *x = ult_ext(e);
    const UltMotionDef *tm = ult_motion_def(w, e, x->motion);
    u64 tk = tm ? tm->kind : 0;   // (Luigi's _l names count: ult_game.c luigi_grab_motion)
    u32 dir = tk == H("throw_f") || tk == H("throw_f_l") ? 1 : tk == H("throw_b") || tk == H("throw_b_l") ? 2 : tk == H("throw_hi") || tk == H("throw_hi_l") ? 4 :
              tk == H("throw_lw") || tk == H("throw_lw_l") ? 8 : 0;
    for (u32 i = 0; i < sizeof kLogged / sizeof kLogged[0]; i++)
        if (!strcmp(c->base.name, kLogged[i].name) && (kLogged[i].dirs & dir)) return true;
    return false;
}

void ult_finish_camera(World *w, Entity *e, bool turn_ahead)
{
    if (ult_ext(e)->throw_set && finish_cam_logged(w, e)) throw_preview_ev(w, e, true, turn_ahead);
}

// ATTACK_ABS (self, kind, id, damage, angle, kbg, fkb, bkb, ...): the throw's hit (kind THROW 0; the
// CATCH kind, for a cut grab, isn't reached).
void ult_throw_attack_abs(World *w, Entity *e, const u32 *a, u32 n)
{
    UltExt *x = ult_ext(e);
    if (ult_arg_word(a, n, 1) == 2 && !ult_master_abs_hi(w, e)) {   // THROW_MEWTWO: only its damage differs from THROW's in Mewtwo's script (1.15 against 1.0)
        x->throw_damage2 = ult_arg_num(a, n, 3);
        return;
    }
    if (ult_arg_word(a, n, 1) != 0 && !(ult_arg_word(a, n, 1) == 1 && ult_master_abs_catch(w, e)) && !(ult_arg_word(a, n, 1) == 2 && ult_master_abs_hi(w, e))) return;   // (Byleth's overtake: the CATCH kind when the flags pick it, ult_ft_master.c)
    // (lab mode's edits of the throw's own numbers: ult_tune.h)
    x->throw_damage = ult_tune_move(w, e, a, ULT_MV_DAMAGE, ult_arg_num(a, n, 3));
    x->throw_angle = (s32)ult_tune_move(w, e, a, ULT_MV_ANGLE, ult_arg_num(a, n, 4));
    x->throw_kbg = ult_tune_move(w, e, a, ULT_MV_KBG, ult_arg_num(a, n, 5));
    x->throw_fkb = ult_tune_move(w, e, a, ULT_MV_WKB, ult_arg_num(a, n, 6));
    x->throw_bkb = ult_tune_move(w, e, a, ULT_MV_BKB, ult_arg_num(a, n, 7));
    x->throw_set = ult_arg_word(a, n, 10) == 4 ? 3 : 1;   // (bit 1: the ABS data's lr check is ATTACK_LR_CHECK_B (argument 10 = 4, 3 is F): the throw launches against the thrower's facing, Min Min's back throw; claim ult.throw.abs-lr-check)
    if (ult_special_dive_thrown(w, e)) throw_preview(w, e);
    // Alolan Whip's failure (SPECIAL_S_FAILURE's script has an ATTACK_ABS and no ATK_HIT_ABS): the held fighter (FAILURE 380) is let go by the hit at once (claim ult.gaogaen.rope-failure)
    if (x->status == 484 && x->catch_target >= 0 && x->catch_target < w->nentities && !strcmp(ult_char(w, e)->base.name, "gaogaen")) {
        Entity *wv = &w->entities[x->catch_target];
        if (ult_cext(wv)->status == 0x179) {   // (the fighter flying back is in FAILURE in this record: the failure area met it; the throw hit follows 12 records on, ult_ft_gaogaen_art.inc)
            ult_change_status(w, wv, 0x17C);
            x->stop_hit = x->stop_hit_total = 7;   // (both stop 7 ticks, the holder's motion creeping: sp_gaogaen_whip_rope 416 .. 423, anim_frame +1/32 a tick)
            x->stop_frame0 = x->frame;
            x->stop_age = 0;
            ult_ext(wv)->stop_damage = 7;
            ult_ext(wv)->nana_slow_last = 1.0F - 7.0F / 32.0F + 0.0001F;   // (the held fighter's first step after the stop is 1 - 7/32 (the holder's creep, hidden on its clip): 0.78135 at 424 of sp_gaogaen_whip_rope; claim ult.gaogaen.failure-first-step)
            // the failure costs the holder param special_s_fail_damage as a bare hit (no reaction), and the script's hit on the held fighter is dealt now as a bare one too (4 %, staled 1.05 x 1.2:
            // 5.04); the launch comes with the second throw hit 12 records on, with the ABS data's own damage (0)
            const f32 fd = ult_vl(w, e, "param_special_s", "special_s_fail_damage");   // (the holder's own cost is the status's init, DamageModule::add_damage in the lua)
            x->throw_damage2 = fd;   // (the first hit is the repeated kind: the throw record stays for the launch, THROW_MEWTWO's way)
            x->throw_pending = 2;
        }
    }
}

// ATK_HIT_ABS: the throw's hit on the held fighter, who is let go; dealt in the frame's hit phase
// (the probe: the thrown fighter's damage status starts at frame 0 that frame).
void ult_throw_hit_abs(World *w, Entity *e, const u32 *a, u32 n)
{
    UltExt *x = ult_ext(e);
    if (x->throw_set && x->catch_target >= 0) {
        x->throw_pending = ult_arg_word(a, n, 1) == 2 && !ult_master_abs_hi(w, e) ? 2 : 1;   // (2: THROW_MEWTWO's repeated hit)
        // the hit is dealt at the call in the game, before a REVERSE_LR of the same frame (Villager's back throw: ATK_HIT_ABS then REVERSE_LR at frame 11): the facing of the call goes with it (bit 3 set, bit 2 = facing left)
        x->throw_pending |= (u8)(8 | (e->posture.facing < 0 ? 4 : 0));
    }
}

static void throw_hit_body(World *w, Entity *e);
static void throw_hit(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const s32 keep = e->posture.facing;
    if (x->throw_pending & 8) e->posture.facing = (x->throw_pending & 4) ? -1 : 1;   // (claim ult.w55b.throw-lr-at-call)
    throw_hit_body(w, e);
    e->posture.facing = keep;
}

static void throw_hit_body(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const bool again = (x->throw_pending & 3) == 2;   // THROW_MEWTWO: Confusion's repeated hit, the throw's record stays for the final hit
    x->throw_pending = 0;
    if (!x->throw_set || x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    UltExt *xv = ult_ext(v);
    Hitbox hb;
    memset(&hb, 0, sizeof hb);
    hb.damage = again ? x->throw_damage2 : x->throw_damage;
    hb.angle = (s16)x->throw_angle;
    hb.kbg = x->throw_kbg;
    hb.wkb = x->throw_fkb;
    hb.bkb = x->throw_bkb;
    hb.hitlag_mul = xv->status == 0x1AE ? 0.8F : 1.0F;   // (Buster Wolf's ATTACK_ABS: its hitlag multiplier argument 0.8, sp_dolly_w47f_buster 407: 18 x 0.8 = 14)
    hb.sdi_mul = 1.0F;
    if (x->throw_set & 2) hb.game |= 4u << 4;   // (ATTACK_LR_CHECK_B)
    hb.move = x->motion;
    hb.instance = x->attack_instance;
    if (!strcmp(ult_char(w, e)->base.name, "gaogaen")) hb.game |= 4u << 4;   // (the Whip's failure / shoulder / lariat ABS hits are ATTACK_LR_CHECK_B: Fox is launched behind Incineroar, sp_gaogaen_whip_rope 428; claim ult.gaogaen.rope-failure)
    if (!entity_peer(v, e)) {
        // another game's fighter, or ours on a split's other side (sm_xhit.h): the throw's hit as an XHit at the throw joint, launched by its
        // own game; the staleness is ours as at home
        XHit h;
        ult_xg_describe(w, e, &hb, 0, &h);
        h.pos = h.pos_prev = x->throw_joint;
        const u16 vst = x->xg_catch_vst;
        if (vst == 0xF3) {
            // Egg Lay's spit (SPECIAL_N_2's hit_absolute_joint, with the SPIT flag's throw event): the fighter's own game lays it in its own egg, the
            // hit's damage dealt (ult_yoshi_spit_event's YOSHI_EGG for ours; claim ult.yoshi.egg-lay-egg)
            x->catch_target = -1;
            x->xg_catch_vst = 0;
            xg_egg(w, e, v, &h);
            stale_push(e, hb.move, false);
            x->throw_set = 0;
            return;
        }
        // (a dive's throw status throws the fighter it clung to: Falcon Dive)
        if (vst && ult_special_victim(vst) && vst != 0x1AE && vst != 0xEF && vst != 0x183 && !ult_special_dive_thrown(w, e)) {
            // a special catch's hit before its throw (Flame Choke's slam): the percent only, as on our own victim of the catch (below); the hold goes on
            // until the move's command lets it go (ult_special_catch_command). An Inhale's spit shoots it out as a star first (ult_special_star_shot)
            if (x->status == 497 || x->status == 498) ult_special_star_shot(w, e);
            xg_held_damage(w, e, v, &h);
            x->throw_set = 0;
            return;
        }
        x->catch_target = -1;
        x->xg_catch_vst = 0;
        xg_throw(w, e, v, &h);
        stale_push(e, hb.move, false);
        x->throw_set = 0;
        return;
    }
    if (xv->status == 0x173 && xv->captured_by == entity_index(w, e) && !again) {
        // Skewer's throw (STABBED_RIDLEY 371): the hit is a whole one on the fighter let go -- its damage event (the knockback and launch logged), its hit stop (24 in sp_ridley_dwnhit 415) -- and
        // the fighter crumples in place (STABBED_DAMAGE, no launch speed) through the stop. Before, the special catch's bare hit showed no event and no stop: the crumple ran 24 records early.
        // Claim ult.ridley.skewer-release
        ult_ridley_stab_release(w, e);   // (captured off, catch_target -1, STABBED_DAMAGE)
        hb.hitlag_mul = 2.0F;   // (the ATTACK_ABS's hit-stop argument, 2 in game_speciallwfinish: (10 x 0.65 + 6) x 2 = 25, 24 shown in the hit's record; the throw record keeps no hit-stop argument)
        const u32 ev0 = w->hitlog.n;
        apply_damage(w, v, e, &hb, -1, -1, SM_HSRC_THROW);
        if (xv->status != (s32)0x174) {   // (STABBED_DAMAGE whatever reaction the hit picked: the crumple, no launch, no hitstun)
            ult_change_status(w, v, 0x174);
            xv->prev_status = 0x173;
        }
        for (int k = 0; k < ULT_KE_COUNT; k++) xv->en[k].speed[0] = xv->en[k].speed[1] = 0.0F;
        v->fighter.hitstun = 0;
        xv->reaction_frame = xv->reaction_frames = xv->dlog.reaction_frame = 0.0F;
        for (u32 i = ev0; i < w->hitlog.n; i++)
            if (w->hitlog.ev[i].victim == (s8)entity_index(w, v)) w->hitlog.ev[i].hitstun = 0, w->hitlog.ev[i].game[ULT_EV_HITSTUN] = 0;
        stale_push_use(e, hb.move, false, hb.instance);
        x->throw_set = 0;
        return;
    }
    // K. Rool's spit (SPECIAL_N_SPIT 0x1E5): its ATTACK_ABS THROW / ATK_HIT_ABS is the release itself, no command of his lets the fighter in his gun go
    // otherwise (the special catch's hold below kept it in SWALLOWED_DRINK (234) for good after the spit: fuzz, frozen / softlock krool 234; ult.krool.suction-catch)
    const bool krool_spit = x->status == 0x1E5 && !strcmp(ult_char(w, e)->base.name, "krool");
    if (!krool_spit && ult_special_victim(xv->status) && xv->status != 0xC7 && !(xv->status == 0x17C && x->status_frame >= 5) && xv->status != 0x17A && xv->status != 0x17B && xv->captured_by >= 0) {   // (a special catch's hit: the victim stays held, the holder's command lets it go; Alolan Whip's FAILURE 380 is let go by the throw hit itself, claim ult.gaogaen.rope-failure)
        if (x->status == 497 || x->status == 498) ult_special_star_shot(w, e);   // (Kirby's spit: the fighter he holds is shot out as a star, before the throw's damage: the star's init reads the percent without it, sp_kirby_spit_pct3; claim ult.kirby.star-spit)
        apply_damage(w, v, e, &hb, -1, -1, SM_HSRC_THROW);
        stale_push_use(e, hb.move, false, hb.instance);
        ult_ridley_stab_release(w, e);   // (Skewer: the throw's hit takes the fighter off the skewer in the same record, sp_ridley_dwnhit 415; ult_catch_special.c)
        if (!again) {
            x->throw_set = 0;
            if (xv->status == 0x146) ult_mewtwo_confusion_release(w, e, v);   // (Mewtwo's Confusion: the final hit lets the lifted fighter fall)
        }
        return;
    }
    const bool swing_out = ult_gaogaen_swing_release(w, e, v);   // (the Shoulder / Lariat's release shows no event of its own: the game's record 429 / 449 lists none, claim ult.gaogaen.follow-release)
    const u32 ev0 = w->hitlog.n;
    xv->captured = 0;
    xv->captured_by = -1;
    x->catch_target = -1;
    const bool rod_thrown = xv->status == UST_THROWN && xv->prev_status == 394;   // (Isabelle's Fishing Rod, below)
    bool dive = ult_special_dive_thrown(w, e) || ult_gaogaen_swing_release(w, e, v) || ult_master_overtake_release(w, e, v);   // (Incineroar's Shoulder / Lariat victim leaves from where it hung: sp_gaogaen_whip_la 429, claim ult.gaogaen.follow-hang)   // (Falcon Dive's cling victim is not under the model constraint: he leaves from where he hung, claim ult.captain.dive-throw-place)
    if (!dive) ult_throw_place(w, v, e);
    else if (ult_gaogaen_swing_release(w, e, v)) v->posture.pos = v->posture.pos_prev;   // (the record of the release shows the place of the record before, sp_gaogaen_whip_la 428 / 429)
    if (w->rules.xg_loopback) {
        // the loopback rule (sm_xhit.h): the throw's hit through the boundary, as another game's victim takes it
        XHit h;
        ult_xg_describe(w, e, &hb, 0, &h);
        h.pos = h.pos_prev = x->throw_joint;
        xg_throw_loopback(w, e, v, &h);
    } else {
        bool from_special = (xv->status == UST_THROWN && ult_special_victim(xv->prev_status)) || xv->status == 0xC7;   // (a throw from Donkey Kong's shoulder: Fox lands among his feet and the jostle pushes them apart at once, sp_donkey_cargo_dthrow 487)
        const bool rage_stop = xv->status == UST_THROWN && xv->prev_status == 458 && xv->stop_damage > 0;   // (Kazuya's Rage Drive: the impact's stop is still running when the throw lets him go)
        apply_damage(w, v, e, &hb, -1, -1, SM_HSRC_THROW);
        if (rage_stop && damage_status(xv->status)) xv->di_pending = 1;   // (the stop ends with the launch: the DI event follows, sp_demon_w38_rage_lw 522)
        if (from_special) xv->jostle_ignore = 0;   // (the fighter thrown out of a special catch is pushed by the jostle at once: Koopa Klaw's hop meets Fox, sp_koopa_hit 464; claim ult.catch.release-jostle)
        // (a thrown fighter faces the thrower's side as it is let go, DamageFly's init too: Mario's back throw turns Fox to -1 at its release, hits_pummel_throw_b 514; claim ult.grab.thrown-release)
        if (xv->status != UST_THROWN && damage_status(xv->status)) v->posture.facing = xv->dlog.lr < 0.0F ? -1 : 1;
    }
    if (!dive && xv->status == 0x56 && !strcmp(ult_char(w, e)->base.name, "snake")) {
        // Snake's down throw lets the fighter go into LAY_DOWN where the record before had him, on the floor (claim ult.snake.throw-lay; sp_snake_nrm_grab_d 573)
        v->posture.pos = v->posture.pos_prev;
        ult_env_push_to_floor(w, v, e->posture.pos.y + 8.0F);
    }
    if (!dive && xv->status != UST_THROWN && damage_status(xv->status)) {
        // ref: sv_fighter_util::adjust_joint_pos_change_motion(hip) at the throw's release (the Thrown status's end): the model constraint is gone and the
        // fighter is moved by the hip's place in the pose it ended with (offset-free, ult_hit_place) less its place in the damage motion's first pose (GroundModule's place then pushes it to the floor)
        Vec3 h1;
        if (ult_joint_world(w, v, H("hip"), &h1)) {
            v->posture.pos.x += xv->adj_hip[0] - h1.x;
            v->posture.pos.y += xv->adj_hip[1] - h1.y;
        }
        ult_env_push_to_floor(w, v, e->posture.pos.y + 8.0F);   // (from the thrower: its body is 4 .. 8 above its feet)
    }
    // Isabelle's rod: the release lands 0.143 nearer to her and 1.924 higher than the hip rule puts it (the fighter hung from the rope's end, not her throw joint; 1.93 off in all ten recordings;
    // the game's first flight record is 19.36 in front of her and 9.851 up; claim ult.shizue.rod-throw)
    if (rod_thrown && !dive) v->posture.pos.x -= (f32)e->posture.facing * 0.143F, v->posture.pos.y += 1.924F;
    if (xv->di_pending == 3 || xv->di_pending == 5) {   // (the stop of a catch-only hit ended with the release: the DI event follows the throw's damage event)
        xv->di_pending = damage_status(xv->status) ? 1 : 0;
        ult_damage_frame(w, v);
        // (a tumble's event shows the launch with its head start, as a plain tumble's correction does: Steve's piston throws, 1.1688 + 0.775 at sp_pickel_steve_piston_f 406;
        // claim ult.pickel.piston)
        const f32 hs = ULT_DFLY(xv->status) ? tumble_head_start(w, v, &xv->dlog) : 0.0F;
        if (xv->di_ev >= 0 && (u32)xv->di_ev < w->hitlog.n) w->hitlog.ev[xv->di_ev].launch = (Vec2){ xv->dlog.speed[0], xv->dlog.speed[1] + hs };
    }
    if (swing_out && w->hitlog.n > ev0) w->hitlog.n = ev0;
    stale_push_use(e, hb.move, false, hb.instance);
    x->throw_set = 0;
}

// --- grabs across games (sm_xhit.h; crossgame.md §2.10, §12) ------------------------------------------------
// Ultimate's grabber: its catch statuses hold catch_target (another game's fighter too), the throw joint is
// the hold point, and it has no grab timer simulated (the boundary's generic one stands in). Its victim:
// CaptureWait's pose, the status machine idle while the boundary holds it, released into a throw's launch
// (apply_hit on the XHit, as a throw) or a fall.

static bool holding_status(s32 s) { return s == UST_CATCH_PULL || s == UST_CATCH_WAIT || s == UST_THROW; }

bool ult_xg_hold_point(const World *w, const Entity *g, Vec3 *out)
{
    // a cling (Falcon Dive, Monkey Flip, Dark Dive): the holder hangs on the fighter, which stays where it was caught; an Inhale's star: on the star
    if (ult_special_cling_point(w, g, out) || ult_special_star_point(w, g, out)) return true;
    return ult_joint_world((World *)w, (Entity *)g, H("throw"), out);
}

s32 ult_xg_holding(const World *w, const Entity *g)
{
    const UltExt *x = ult_cext(g);
    if (holding_status(x->status)) return x->catch_target;
    // a special catch's move (its own statuses, from 0x1E0) holds its fighter until its throw or its end; an Inhale's star carries it on after
    if (x->xg_catch_vst == 0xEC && ult_special_holding(w, g)) return x->catch_target;
    return x->status >= 0x1E0 && ult_special_holding(w, g) ? x->catch_target : -1;
}

void ult_xg_let_go(World *w, Entity *g, u8 how)
{
    UltExt *x = ult_ext(g);
    const bool special = x->xg_catch_vst != 0 && x->status >= 0x1E0;
    x->catch_target = -1;
    x->throw_pending = 0;
    x->xg_catch_vst = 0;
    // a special catch's hold the fighter shook off (a cling's clatter: Monkey Flip): the holder's CATCH_CUT, as when our own fighter's clatter runs out
    // (ult_special_catch_tick); the move's other ends run on their own
    // (a fighter whose CATCH_CUT neither the interpreter nor a hand port runs stood in it for good: Wario's Chomp let go by a Smash 4
    // fighter, and Dedede's inhale shaken off by an SSB64 Pikachu in the hand port's grab statuses 0x37 .. 0x40. It goes to Wait or Fall
    // as capture_tick's cut does: FUZZ-NEW's xpath softlock CATCH_CUT and FUZZ-RERUN's cross softlock dedede 62)
    if (special && how == XREL_CUT) {
        ult_change_status(w, g, ult_lua_common_has(w, g, UST_CATCH_CUT) ? UST_CATCH_CUT : (g->situation == SM_GROUND ? UST_WAIT : UST_FALL));
        return;
    }
    // (a throw's animation plays out; the catch statuses end)
    if (x->status == UST_CATCH_PULL || x->status == UST_CATCH_WAIT) ult_change_status(w, g, g->situation == SM_GROUND ? UST_WAIT : UST_FALL);
}

bool ult_xg_capturable(const World *w, const Entity *v, const Entity *g)
{
    (void)w, (void)g;
    const UltExt *x = ult_cext(v);
    return x->in_play && !x->captured && !x->sit_none && ult_body_status(v) < 2 && x->status != UST_DEAD &&
           x->status != UST_STANDBY && x->status != UST_REBIRTH && x->catch_target < 0 && !ult_lying_uncatchable(v);
}

bool ult_xg_test_grab(World *w, Entity *v, const XHit *box, u32 hurt)
{
    const Hurtbox *hu = &v->hit.hurt[hurt];
    if (!(hu->flags & SM_HURTF_GRABBABLE) || hu->state >= SM_HURT_NORMAL + 2) return false;
    return hit_test_capsules(box->pos_prev, box->pos, box->radius, hu->wa, hu->wb, hu->radius * fp(w, v, "scale"));
}

void ult_xg_capture(World *w, Entity *v, const Entity *g)
{
    (void)g;
    ult_change_status(w, v, UST_CAPTURE_WAIT);
    v->hit.reflect.mode = 0;
}

// Another game's throw has begun (sm_xhit.h XgRules.thrown): THROWN on its own thrown_f / _b / _hi / _lw (the thrower's file lends
// the clip at home, claim ult.grab.thrown-clip; with no Ultimate thrower its own file's, ult_motion_def), at rate 1. No thrower of
// ours constrains it (captured_by stays -1: ult_thrown_place leaves it to the hold point)
void ult_xg_thrown(World *w, Entity *v, const Entity *g, u8 dir)
{
    (void)g;
    static const char *const kMotion[4] = { "thrown_f", "thrown_b", "thrown_hi", "thrown_lw" };
    ult_change_status(w, v, UST_THROWN);
    if (ult_cext(v)->status == UST_THROWN) ult_change_motion(w, v, H(kMotion[dir <= XTHROW_LW ? dir : XTHROW_F]), 0.0F, 1.0F);
}

Vec3 ult_xg_hold_anchor(const World *w, const Entity *v)
{
    Vec3 r;
    if (!ult_joint_world((World *)w, (Entity *)v, H("rot"), &r)) return v3(0.0F, 8.0F, 0.0F);
    return v3(r.x - v->posture.pos.x, r.y - v->posture.pos.y, 0.0F);
}

// Another game's Yoshi laid it (sm_xhit.h xg_egg): Ultimate's own egg, YOSHI_EGG (0xF4) on the interpreter: its init's speeds and scale, the
// clatter and its mash, the egg's hurtbox and hits, the break, as at home. The status reads its params through the egg article's accessor, which
// are the spitter's (an Ultimate Yoshi's param_special_n): with no Ultimate Yoshi there is no egg article, and the reads take Ultimate Yoshi's own
// numbers (ult_yoshi_egg_param, claim ult.yoshi.xg-egg-params). The status's init reads the percent before the lay's damage lands (claim
// ult.yoshi.egg-lay-egg), the place is where the hold left it (the layer's tongue) and the facing the layer's (Link.parent_lr). No egg article is
// made: the renderer draws Ultimate's egg model in its place and hides the body (models.c ult_draw_xg_eggs; divergence ult.yoshi.xg-egg-model)
void ult_xg_egg(World *w, Entity *v, const XEggLay *lay)
{
    UltExt *x = ult_ext(v);
    const s32 held_motion = x->motion;
    const f32 held_frame = x->frame;
    v->posture.facing = lay->facing;
    x->xg_egg = 1;
    ult_change_status(w, v, 0xF4);
    if (x->status != 0xF4) {
        x->xg_egg = 0;
        return;
    }
    v->posture.facing = lay->facing;
    // (the motion its init asks for is in no fighter's list: the held one stays, at rest)
    x->motion = held_motion;
    x->frame = x->prev_frame = held_frame;
    x->rate = 0.0F;
    ult_vis_set_whole(v, true);   // (its init's Visibility.set_whole(0) undone: no egg article is made; the renderer draws the egg and hides the body, models.c ult_draw_xg_eggs)
    if (lay->hit) v->fighter.percent += lay->hit->damage;
}

void ult_xg_held_hit(World *w, Entity *v, const XHit *h)
{
    (void)w;
    v->fighter.percent += h->damage;
}

void ult_xg_release(World *w, Entity *v, u8 how, const XHit *h)
{
    if (how == XREL_THROW && h) {
        UltHitIn in;
        hit_in_xhit(w, h, &in);
        apply_hit(w, v, &in, -1, -1, SM_HSRC_THROW);
        return;
    }
    // a grab break or a drop: its fall, or Wait on the floor
    ult_change_status(w, v, v->situation == SM_GROUND ? UST_WAIT : UST_FALL);
}

// --- hitstop -------------------------------------------------------------------------------------------
// ref: StopModule (the probe's +0x10 and +0x48 counters): a stopped fighter's status, motion and
// energies hold; the counter drops at the start of each frame and the frame after it reaches 0 runs
// normally. An attacker's motion creeps on meanwhile by rate / (4 · (n + 1)) a frame (n the frames
// the stop began with), its root motion with it; when the stop ends the frame resumes from where it
// began (claim ult.hit.stop-slow).
static f32 speed_up_mag_at(World *w, Entity *e, f32 r);
#include "ult_damage_critical.inc"
bool ult_hitstop_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_critical_cutin_tick(w, e);
    bool stopped = false;
    x->stopped_by_hit = 0;
    if (x->stop_damage > 0) {
        x->stop_damage--;
        stopped = true;
        if (x->stop_damage == 0) ult_damage_stop_end(w, e);
        if (x->stop_damage == 0 && x->reaction_early == 1) {
            x->reaction_early = 2;   // (2: the early victim of this hit, whose speed-up energies the game steps one tick behind the count and shows as stored; claim ult.hit.early-victim-display)
            // (the early count is the speed-up's too: Mario hit by Fox's get-up attack, hitstun 38 -> 36.2 on the stop's last tick = M 1.8, down2_getatk_near 589; claim ult.hit.trade-reaction)
            if (x->reaction_frame > 0.0F) {
                f32 s = x->speed_up ? speed_up_mag_at(w, e, x->reaction_frame) : 0.0F;
                x->reaction_frame -= s > 0.0F ? s : 1.0F;
                if (x->reaction_frame < 0.0F) x->reaction_frame = 0.0F;
            }
        }
        if (x->status == UST_GUARD_DAMAGE) {
            // execStop: the shield's scale from the health before the hit, then the health
            if (x->shield_prev_frames > 0) x->shield_prev_frames--;
            e->hit.shield.radius = ult_shield_scale(w, e, parried(x) ? ult_cp(w, e, "shield_max") : x->shield_prev_frames > 0 ? x->shield_prev : e->hit.shield.health);   // (a parry's: FighterStatusGuard__set_just_shield_scale, the full size, shield_parry_jab 393)
        }
    }
    if (x->stop_hit > 1 && ult_slow_slip_cut(w, e)) x->stop_hit = 1;   // (the attacker of a Slip Counter: its stop ends after one tick, ult.littlemac.slip-slow)
    if (x->stop_hit > 0) {
        x->stop_hit--;
        x->stop_age++;
        if (x->stop_hit == 0) ult_master_stop_leave(w, e);   // (Byleth's whip hold: SPECIAL_HI_HIT's leave_stop, ult_ft_master.c)
        if (x->ko_cut >= 0xFD) {   // the critical cut-in has ended: the count goes on, the motion does not wait for it (ult_damage_critical.inc)
            if (x->stop_hit == 0) x->ko_cut = 0;
        } else {
            stopped = true;
            x->stopped_by_hit = 1;
        }
    } else if (x->ko_cut >= 0xFD) {
        x->ko_cut = 0;
    }
    if (!stopped && ult_master_hold_stopped(w, e)) stopped = true;   // (the fighter on Byleth's whip stands still through his stop, ult_ft_master.c)
    return stopped;
}

// --- reaction statuses ------------------------------------------------------------------------------------
// ref: common ftStatusUniqProcessDamage_init_common (the reaction frames, the speed-up),
// FighterStatusDamage_init_damage_speed_up, status_Damage / DamageAir / DamageFly and their mains,
// sub_DamageFall_common. The reaction frames (DAMAGE_REACTION_FRAME, the probe's hitstun) count down
// every frame out of a stop, whatever the status (ult_reaction_tick).

// The damage speed-up ("balloon knockback"): a tumble of at least damage_fly_speed_up_reaction_frame_min
// reaction frames runs its energies and its reaction count faster, max_mag = lerp(1,
// damage_fly_speed_up_max_mag, (L - min) / (max - min)) at the start, falling with the frames left;
// it ends below the minimum or when the multiplier drops under 1 (claim ult.hit.speed-up). The
// angle term (damage_fly_speed_up_angle_*) is lerp(1, angle_rate · 0.01, t): 1 at angle_rate 100.
static f32 speed_up_mag_at(World *w, Entity *e, f32 r)
{
    UltExt *x = ult_ext(e);
    f32 end = bo(w, e, "damage_fly_speed_up_end_rate") * 0.01F, l = x->reaction_last;
    f32 m = x->speed_up_max * ((r - l) + l * end) / (l * end);   // (this association, not (r - l (1 - end)): the sixth step of a 38-frame tumble is 28.870363 in the game, 28.870365 the other way; sp_pzenigame_ground 542)
    if (r < bo(w, e, "damage_fly_speed_up_reaction_frame_min") || m < 1.0F) return 0.0F;
    return m;
}

// GameModule.ko_predict (claim ult.end.finish-camera): the finish camera's KO check at the hit. The game's (main+0x642388, the
// finish camera's request: it copies the victim's energies and steps them for up to 299 frames of the reaction, then tests each frame's
// place against the stage's dead range, the top only for a damage speed up of at least dead_up_damage_speed; main+0x68F7A0 is the same test
// in closed form for the KO's hit effect) is modelled here on the hit's state: the damage speed braking by damage_air_brake along its
// direction, the gravity energy falling by its accel to its stable speed (the fly-top cone's and a set-knockback hit's own, as
// gravity_update in ult_kinetic.c), both stepped by the speed-up's multiplier (ult_reaction_tick), the hip at its offset at the hit. No
// stick (the launch's DI comes after the stop), no stage collision. Read-only: the World and the fighter are not touched.
static s32 ko_predict_flight(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    const Stage *st = world_stage(w);
    if (!st || x->reaction_frame <= 0.0F || !ULT_DFLY(x->status)) return -1;
    Vec3 hip = e->posture.pos;
    if (!ult_joint_world(w, e, H("hip"), &hip) && e->hit.body.nhurt) hip = e->hit.hurt[0].wa;
    const f32 ox = hip.x - e->posture.pos.x, oy = hip.y - e->posture.pos.y;
    const UltEnergy *g = &x->en[ULT_KE_GRAVITY], *d = &x->en[ULT_KE_DAMAGE];
    f32 acc = g->accel[1] * x->grav_coef, stable = g->stable[1] * x->grav_coef;
    const bool cone = x->dlog.angle >= ult_bo(w, e, "fly_top_angle_lw") && x->dlog.angle <= ult_bo(w, e, "fly_top_angle_hi") && !x->dlog.autolink;
    if (cone) acc = -ult_fp(w, e, "damage_fly_top_air_accel_y") * x->grav_coef, stable = ult_fp(w, e, "damage_fly_top_speed_y_stable") * x->grav_coef;
    else if (x->dlog.fixed && !x->dlog.autolink) acc = -ult_cp(w, e, "damage_fix_gravity_accel") * x->grav_coef;
    if (acc > 0.0F) acc = -acc;
    if (stable < 0.0F) stable = -stable;
    const f32 brake = ult_cp(w, e, "damage_air_brake"), up_min = ult_cp(w, e, "dead_up_damage_speed");
    f32 px = e->posture.pos.x + ox, py = e->posture.pos.y + oy, vx = d->speed[0], vy = d->speed[1], gy = g->speed[1], r = x->reaction_frame;
    for (s32 f = 1; f <= 299 && r > 0.0F; f++) {
        const f32 m = x->speed_up ? speed_up_mag_at(w, e, r) : 0.0F, steps = m > 1.0F ? m : 1.0F;
        f32 dx = 0.0F, dy = 0.0F, left = steps;
        while (left > 0.0F) {
            const f32 part = left >= 1.0F ? 1.0F : left;
            gy += acc;
            if (stable > 0.0F && gy < -stable) gy = -stable;
            const f32 len = sm_sqrtf(vx * vx + vy * vy);
            if (len <= brake) vx = vy = 0.0F;
            else vx -= brake * (vx / len), vy -= brake * (vy / len);
            dx += vx * part, dy += (vy + gy) * part;
            left -= 1.0F;
        }
        px += dx, py += dy;
        r -= steps;
        const bool top = py > st->blast.top && px >= st->blast.left && px <= st->blast.right;
        if (top && vy < up_min) continue;
        if (px < st->blast.left || px > st->blast.right || py < st->blast.bottom || top) return f;
    }
    return -1;
}

s32 ult_ko_predict(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return -1;
    return ko_predict_flight((World *)w, (Entity *)e);   // (reads only: the param getters take a mutable World)
}

// The frames the reaction lasts, the speed-up counted: the damage motions' rates stretch the motion
// to its cancel frame over them (the probe: 21/41 and 26/41 for Fox's damage_n_3 and damage_fly_n at
// 54 reaction frames).
static f32 reaction_frames(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 r = x->reaction_frame;
    if (!x->speed_up) return r;
    s32 n = 0;
    // the TNT's blast on its own Steve: the damage motions' rate counts the frames the early count leaves (first step already taken: 21/37 not 21/38; claim ult.pickel.blast-self-early)
    const Entity *atk = x->dlog.attacker >= 0 && x->dlog.attacker < w->nentities ? &w->entities[x->dlog.attacker] : NULL;
    if (atk && atk->kind == SM_KIND_ARTICLE && atk->art.kind == ULT_WK_PICKEL_BLAST) {
        f32 s = speed_up_mag_at(w, e, r);
        r -= s > 0.0F ? s : 1.0F;
    }
    for (; r > 0.0F && n < 1000; n++) {
        f32 m = speed_up_mag_at(w, e, r);
        r -= m > 0.0F ? m : 1.0F;
    }
    return (f32)n;
}

static void damage_init(World *w, Entity *e, bool air, bool fly)
{
    UltExt *x = ult_ext(e);
    const UltDamageLog *l = &x->dlog;
    x->reaction_frame = (f32)(s32)l->reaction_frame;
    x->reaction_last = x->reaction_frame;
    f32 mn = bo(w, e, "damage_fly_speed_up_reaction_frame_min"), mx = bo(w, e, "damage_fly_speed_up_reaction_frame_max");
    x->speed_up = air && x->reaction_frame >= mn && !l->kb_set && !l->autolink && !l->vecdir;   // (a pull hit, angle 366 / 367, has no balloon speed-up: Flare Blitz's first step, sp_plizardon_art 518 = one plain step; claim ult.hit.pull-no-speed-up)   // DamageAir too (the probe: 31 frames, 1.1); not a set-knockback hit's (Mario's up special, claim ult.hit.speed-up-fixed)
    f32 u = (x->reaction_frame - mn) / (mx - mn);
    u = u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u;
    x->speed_up_max = x->speed_up ? 1.0F + (bo(w, e, "damage_fly_speed_up_max_mag") - 1.0F) * u : 0.0F;
    x->speed_up_mag = 0.0F;
    x->reaction_frames = reaction_frames(w, e);
    if (!fly) e->posture.facing = l->lr < 0.0F ? -1 : 1;   // (DamageFly's init leaves the facing: sp_luigi_ground 676)
}

// A motion change shown over n frames from the pose before it (the damage stop's
// damage_stop_motion_intp_frame / damage_air_stop_motion_intp_frame, counted through the stop; the
// stop's end shows the old pose one more frame). Call before the change.
static void motion_interp_begin(World *w, Entity *e)
{
    ult_pose_capture(w, e);
}

static void motion_interp_set(Entity *e, f32 n, f32 left)
{
    UltExt *x = ult_ext(e);
    x->blend_total = n;
    x->blend_left = left;
    x->blend_ease = 1;
}

// A motion's rate that reaches its cancel frame when the reaction ends.
static f32 damage_rate(World *w, Entity *e, u64 kind)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), kind));
    if (m && x->reaction_frames > 0.0F && m->cancel_frame > 1) return ((f32)m->cancel_frame - 1.0F) / x->reaction_frames;
    return 1.0F;
}

// The damage motion: damage_{lw,n,hi}_{1,2,3} by the hurtbox's height and the level (DamageAir in the
// air: damage_air_{1,2,3}; DamageFly: damage_fly_n once airborne).
static u64 damage_motion(World *w, Entity *e, const UltDamageLog *l, bool air, int fly)
{
    static const char *const kH[3] = { "lw", "n", "hi" };
    // the motion number is the level + 1 (claim ult.hit.damage-motion-number: level 0 plays _1, level 1 _2 -- hits_air_nair damage_hi_2, sp_wolf_blaster damage_air_2 --
    // level 2 _3)
    u32 lv = l->level < 0 ? 1 : l->level >= 2 ? 3 : (u32)l->level + 1;
    if (fly) lv = 3;
    char name[32];
    if (fly == 2 && air) snprintf(name, sizeof name, "damage_fly_meteor");   // ref: claim ult.hit.meteor-reflect (Falco's dair on Fox)
    else if (fly && air) {   // ref: common sub_ftStatusUniqProcessDamageFly_getMotionKind: damage_fly_top between fly_top_angle_lw and _hi, else _lw / _n / _hi by the hit's height (the re-pick when it equals
        // the current motion, and the wall / back-slash cases, are not modelled; claim ult.hit.damage-fly-motion; the electric hits' status is the hand port's, sp_pichu_skull_long 478)
        if (l->angle > bo(w, e, "fly_top_angle_lw") && l->angle < bo(w, e, "fly_top_angle_hi")) snprintf(name, sizeof name, "damage_fly_top");
        else snprintf(name, sizeof name, "damage_fly_%s", kH[l->height < 3 ? l->height : 1]);
    }
    else if (air) snprintf(name, sizeof name, "damage_air_%u", lv);
    else snprintf(name, sizeof name, "damage_%s_%u", kH[l->height < 3 ? l->height : 1], lv);
    return H(name);
}

#include "ult_damage_slip.inc"

// A holder of a special catch that takes a hit lets its victim go (the catch's status ends with the holder's: the game's holder-side exit lets go of what it holds). The victim was left in its
// hold status for good when the hit came in the tick of the catch (Chomp's catch and a hit on the opening mouth in one tick: the victim stayed in BITTEN_WARIO 238, fuzzer softlock 238)
static void holder_hit_release(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return;
    Entity *v = &w->entities[x->catch_target];
    if (v->game != SM_GAME_ULTIMATE) return;
    UltExt *xv = ult_ext(v);
    if (xv->captured_by != (s8)entity_index(w, e) || !ult_special_victim(xv->status)) return;
    x->catch_target = -1;
    xv->captured = 0;
    xv->captured_by = -1;
    ult_change_status(w, v, v->situation == SM_GROUND ? UST_WAIT : UST_FALL);
}

static void set_damage_status(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltDamageLog *l = &x->dlog;
    s32 st;
    holder_hit_release(w, e);
    ult_kamui_pierce_hit(w, e);   // (Corrin's lunge stab: TO_PIERCE before the damage status reads it; ult_ft_kamui.c)
    // ref: DAMAGE_STATUS_BURY: a bury hit (collision_attr_bury: Donkey Kong's Headbutt) on a grounded victim whose reaction is not a launch puts it in BURY (claim ult.dk.headbutt-bury); the status
    // keeps the reaction's frames unfloored (the record shows 20.30884)
    if (l->source == SM_HSRC_HIT && l->level < 3 && e->situation == SM_GROUND && l->attacker >= 0 && l->attacker < w->nentities && hb_attr_of(&w->entities[l->attacker], l->hitbox) == H("collision_attr_bury") &&
        ult_lua_has(w, e, 200)) {
        ult_change_status(w, e, 200);
        x->reaction_frame = l->reaction_frame;
        return;
    }
    // ref: Banjo and Kazooie's down throw (game_throwlw: ATTACK_ABS THROW with collision_attr_bury_r, FIGHTER_BUDDY_STATUS_THROW_LW_FLAG_BURY at frame 34): the thrown fighter is let go into BURY (200),
    // not DAMAGE (sp_buddy_nrm_grab_d 564; claim ult.buddy.throw-bury)
    if (l->source == SM_HSRC_THROW && (l->level < 3 || !strcmp(ult_char(w, &w->entities[l->attacker >= 0 && l->attacker < w->nentities ? l->attacker : 0])->base.name, "robot")) && l->attacker >= 0 && l->attacker < w->nentities && w->entities[l->attacker].game == SM_GAME_ULTIMATE &&
        (!strcmp(ult_char(w, &w->entities[l->attacker])->base.name, "buddy") || !strcmp(ult_char(w, &w->entities[l->attacker])->base.name, "robot")) && ult_cext(&w->entities[l->attacker])->status == 64 && ult_lua_has(w, e, 200)) {   // (R.O.B.'s down throw buries too: sp_robot_nrm_grab_f_grab_d 823, claim ult.w53f.robot-dthrow-bury)
        const UltMotionDef *am = ult_motion_def(w, &w->entities[l->attacker], ult_cext(&w->entities[l->attacker])->motion);
        if (am && am->kind == H("throw_lw")) {
            ult_change_status(w, e, 200);
            x->reaction_frame = l->reaction_frame;
            return;
        }
    }
    // ref: collision_attr_lay (Snake's down throw: ATTACK_ABS THROW, angle 270, no knockback): the thrown fighter is let go into LAY_DOWN (0x56) on the floor (claim ult.snake.throw-lay; sp_snake_nrm_grab_d 573)
    if (l->source == SM_HSRC_THROW && l->level < 3 && l->attacker >= 0 && l->attacker < w->nentities && w->entities[l->attacker].game == SM_GAME_ULTIMATE &&
        !strcmp(ult_char(w, &w->entities[l->attacker])->base.name, "snake") && ult_cext(&w->entities[l->attacker])->status == 64 &&
        (ult_lua_has(w, e, 0x56) || ult_lua_common_has(w, e, 0x56))) {
        const UltMotionDef *am = ult_motion_def(w, &w->entities[l->attacker], ult_cext(&w->entities[l->attacker])->motion);
        if (am && am->kind == H("throw_lw")) {
            ult_change_status(w, e, 0x56);
            e->posture.facing = l->lr < 0.0F ? -1 : 1;   // (the log's lr: -1 in the recording; the fighter shows no hitstun in LAY_DOWN)
            x->reaction_frame = 0.0F;
            return;
        }
    }
    // ref: collision_attr_fist_down (Kazuya's Demon Flip): a grounded victim is put in FIST_DOWN (455; lua2cpp_common status_FistDown, the stun from demon_fist_down_stop_frame), whatever the knockback
    // (claim ult.demon.flip-hit; sp_demon_shit 356)
    if (l->source == SM_HSRC_HIT && e->situation == SM_GROUND && l->attacker >= 0 && l->attacker < w->nentities && hb_attr_of(&w->entities[l->attacker], l->hitbox) == H("collision_attr_fist_down") &&
        (ult_lua_has(w, e, 455) || ult_lua_common_has(w, e, 455))) {
        ult_change_status(w, e, 455);
        return;
    }
    // ref: collision_attr_bind_extra puts the victim in BIND (102; lua2cpp_common status_Bind: the bind clip, the clatter time, FURAFURA_END when it has run out on the floor; claim ult.mewtwo.disable-bind)
    if (l->source == SM_HSRC_HIT && l->attacker >= 0 && l->attacker < w->nentities && hb_attr_of(&w->entities[l->attacker], l->hitbox) == ULT_ATTR_BIND_EXTRA && ult_lua_has(w, e, 102)) {
        x->reaction_frame = l->reaction_frame;   // (the status's init starts the clatter time from it)
        ult_change_status(w, e, 102);
        x->reaction_frame = l->reaction_frame;
        return;
    }
    // ref: collision_attr_ice freezes the victim: ICE (0xCB; lua2cpp_common status_Ice, claim ult.trail.ice-freeze)
    if (l->source == SM_HSRC_HIT && (l->level >= 1 || x->status == 203) && l->attacker >= 0 && l->attacker < w->nentities && hb_attr_of(&w->entities[l->attacker], l->hitbox) == H("collision_attr_ice") && ult_lua_has(w, e, 203)) {   // (a flinch of level 0 is no freeze: the Ice Climbers' Ice Shot hits with the same attribute and leaves DAMAGE, sp_popo_ice_hit 358; the level threshold is a bracket between 0 and Blizzard's 2)
        x->reaction_frame = l->reaction_frame;
        // (the freeze turns the victim to the hit's side as it starts, as a flinch does: Fox with his back to Sora's Blizzard faces him in the hit's record, sp_trail_blizz_back 595;
        // PT1230b, the 2026-12-30 playtest's Sora note 2. A further hit on the block from the other side is not recorded, so only the start turns)
        if (x->status != 203) e->posture.facing = l->lr < 0.0F ? -1 : 1;
        ult_change_status(w, e, 203);
        return;
    }
    // ref: the trip hits (claims ult.hit.slip-attr, ult.hit.slip-draw): SLIP (134) from a slip-attribute box, SLIP_DAMAGE (135) otherwise
    {
        s32 slip = slip_hit_status(w, e);
        if (slip) {
            ult_change_status(w, e, slip);
            return;
        }
    }
    // ref: DAMAGE_STATUS_DOWN_DAMAGE (claim ult.down.damage-hit; down_hit_jab 542): a hit that does not launch a fighter lying on the floor (DOWN, DOWN_SPOT, DOWN_CONTINUE, DOWN_WAIT,
    // DOWN_WAIT_CONTINUE, DOWN_DAMAGE) is DOWN_DAMAGE (0x5A), played as down_damage_?3, and ends in DOWN_WAIT_CONTINUE; STATUS_DOWN_FLAG_DAMAGE_3 is on (the game's C++ sets it; the
    // other motion, down_damage_?, is not seen yet)
    bool lying = lying_status(x->status);
    if (l->level < 3 && lying && e->situation == SM_GROUND && l->speed[1] <= 0.0F && ult_lua_has(w, e, 0x5A)) {   // (a hit that lifts it is DAMAGE_AIR with the down_damage motion: sp_simon_cross 455)
        (void)ult_wk_set_flag(x, 0x2100001Eu, true);   // (before the change: the status's pre keeps it, KEEP_DOWN_DAMAGE_FLAG 0x60000000)
        ult_change_status(w, e, 0x5A);
        return;
    }
    // ref: DAMAGE_STATUS_SAVING (claim ult.ryu.focus-crumple): a Focus Attack box of level 2 or 3 puts the victim in SAVING_DAMAGE (0x148)
    if (l->source == SM_HSRC_HIT && l->attacker >= 0 && l->attacker < w->nentities && l->hitbox >= 0 && l->hitbox < SM_HITBOXES &&
        (w->entities[l->attacker].hit.hb[l->hitbox].flags & ULT_HBF_SAVING) && (ult_lua_has(w, e, 0x148) || ult_lua_common_has(w, e, 0x148))) {
        ult_change_status(w, e, 0x148);
        (void)ult_wk_set_int(x, 0x11000018u, (s32)(l->damage * 3.06F));   // STATUS_SAVING_DAMAGE_WORK_INT_STUN_FRAME (the game's native writes it; the damage dealt x 3.06, fitted from two levels: claim ult.ryu.focus-stun)
        return;
    }
    if (l->source == SM_HSRC_HIT && ult_gaogaen_lariat_status(w, e, l->attacker)) return;   // (Incineroar's Lariat on the fighter flying back: its LARIAT status takes the hit, claim ult.gaogaen.follow-hit)
    // the meteor smash: a tumble launched down (the lua's meteor field: 240 .. 298 degrees) at an airborne fighter with at least 48 reaction frames (knockback 120 at damage_frame_mul 0.4): Falco's down
    // air on Fox is DamageFly at 80 percent (reaction 45.8) and DamageFlyMeteor at 90 (49.6), 140 (68.9) (claim ult.hit.meteor-reflect; the 48 is a bracket's round number)
    if (l->level >= 3) st = (e->situation != SM_GROUND && ULT_DLOG_METEOR(l) && ult_master_meteor_ok(w, l)) ? UST_DAMAGE_FLY_METEOR : UST_DAMAGE_FLY;
    else if (e->situation != SM_GROUND || l->speed[1] > 0.0F) st = UST_DAMAGE_AIR;
    else st = UST_DAMAGE;
    // ref: DAMAGE_FLY vs DAMAGE_FLY_ROLL (claim ult.hit.fly-roll-draw): a tumble that leaves the victim at 100 percent or more is the roll in about half of the hits, by a draw of the game's own (the traces:
    // Falcon on Fox, 93.9 percent never, 113.9 .. 176 percent in 8 of 13); the sim draws from its own stream, a harness replays the traced status (oracle point dmg_roll)
    if (st == UST_DAMAGE_FLY && e->fighter.percent >= 100.0F) {
        u32 fed = 0;
        bool roll = oracle(w, e, "dmg_roll", &fed, sizeof fed) ? fed != 0 : rng_gameplay(w, entity_index(w, e), "ult.damage.fly-roll", 2) == 0;
        if (roll) st = UST_DAMAGE_FLY_ROLL;
    }
    x->no_catch = (s32)cp(w, e, "damage_cliff_no_catch_frame");   // ref: common ftStatusUniqProcessDamage_init_common (INSTANCE_WORK_INT_CLIFF_NO_CATCH_FRAME; claim ult.w55d.damage-cliff-no-catch)
    ult_change_status(w, e, st);
}

// The frame's reaction count (and the speed-up multiplier the energies use this frame), out of a stop.
void ult_reaction_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 m = 1.0F;
    x->speed_up_mag = 0.0F;
    if (x->speed_up) {
        f32 s = speed_up_mag_at(w, e, x->reaction_frame);
        f32 em = s;   // the multiplier the energies step by this frame
        // an early victim's energies take the multiplier of the tick before (the count one step back: the fixed point of r = now + mag(r)); claim ult.hit.early-victim-display
        if (x->reaction_early == 2) {
            f32 r = x->reaction_frame + (x->speed_up_max > 1.0F ? x->speed_up_max : 1.0F);   // (from the largest step: a count one step back that is under the speed-up's minimum is a fixed point of r = now + 1 too)
            for (int i = 0; i < 6; i++) { f32 q = speed_up_mag_at(w, e, r); r = x->reaction_frame + (q > 0.0F ? q : 1.0F); }
            em = speed_up_mag_at(w, e, r);
        }
        if (s > 0.0F) m = s;
        if (em > 0.0F) x->speed_up_mag = em;
        else x->speed_up = 0;
    }
    x->in_hitstun = x->reaction_frame > 0.0F;   // (the frame's energies see the hitstun the frame began with)
    if (x->reaction_frame > 0.0F) {
        x->reaction_frame -= m;
        if (x->reaction_frame < 0.0F) x->reaction_frame = 0.0F;
    }
}

// correctDamageVector (the first frame after the damage stop): the launch turns toward the stick by
// up to damage_fly_correction_max degrees (the stick's component across it), and outside 90 ± 25
// degrees its length scales toward damage_fly_length_mul_max / _min with the stick's y (claim
// ult.hit.di).
static void correct_damage_vector(World *w, Entity *e, bool silent)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_DAMAGE];
    f32 sx = x->di_stick[0], sy = x->di_stick[1];
    f32 vx = en->speed[0], vy = en->speed[1];
    f32 len = sm_sqrtf(vx * vx + vy * vy);
    HitEvent *ev = silent ? NULL : hitlog_add(w, ULT_HEV_DI, -1, (s8)entity_index(w, e));
    if (ev) {
        memcpy(&ev->game[ULT_EV_DI_X], &sx, 4);
        memcpy(&ev->game[ULT_EV_DI_Y], &sy, 4);
        x->di_ev = (s32)(ev - w->hitlog.ev);
    }
    if ((sx == 0.0F && sy == 0.0F) || len < 1e-5F) return;
    f32 ux = vx / len, uy = vy / len;
    f32 cross = ux * sy - uy * sx;
    f32 ang = ult_atan2(vy, vx) + cross * (cp(w, e, "damage_fly_correction_max") * (ULT_PI / 180.0F));
    f32 deg = ang * (180.0F / ULT_PI);
    f32 adeg = deg < 0.0F ? -deg : deg;
    f32 mul = 1.0F;
    if (adeg <= 90.0F - 25.0F || adeg >= 90.0F + 25.0F) {
        if (sy > 0.0F) mul = 1.0F + (cp(w, e, "damage_fly_length_mul_max") - 1.0F) * sy;
        else if (sy < 0.0F) mul = 1.0F + (1.0F - cp(w, e, "damage_fly_length_mul_min")) * sy;
    }
    f32 sn, cs;
    ult_sincos(ang, &sn, &cs);
    en->speed[0] = cs * len * mul;
    en->speed[1] = sn * len * mul;
}

// The damage stop ends (StopModule leave_stop): DamageAir / DamageFly leave the ground with their air
// motion; the next frame corrects the launch (DI).
static void damage_leave_stop(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_THROWN) { x->di_pending = 3; return; }   // (the stop of a catch-only hit on a thrown fighter ends with the throw's release: the probe's DI event comes with it, hits_throw_fm_f 438)
    if (x->status != UST_DAMAGE_AIR && !ULT_DFLY(x->status) && x->status != UST_DAMAGE) return;
    x->di_pending = x->elec_stop ? 2 : 1;
    if (x->elec_stop) return;   // (ult_elec_stop_end)
    if (x->status == UST_DAMAGE || !x->damage_air_motion) return;
    x->damage_air_motion = 0;
    ult_set_situation(w, e, SM_AIR);
    u64 k = damage_motion(w, e, &x->dlog, true, fly_kind(x->status));
    motion_interp_begin(w, e);
    ult_change_motion(w, e, k, 0.0F, damage_rate(w, e, k));
    motion_interp_set(e, 1.0F, 1.0F);
}

static bool damage_status(s32 s) { return s == UST_DAMAGE || s == UST_DAMAGE_AIR || ULT_DFLY(s) || s == UST_DAMAGE_FLY_ROLL; }

void ult_elec_stop_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->elec_stop == 2) ult_reaction_tick(w, e);   // (the count of the hit before goes on through the stop)
    x->status_frame++;
    e->sm.frame = x->status_frame;
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    x->frame += x->rate;
    if (m && m->end > 0.0F && x->frame > m->end) x->frame = m->end;
    x->motion_changed = 0;
}

// The first frame out of an electric stop: the damage motion (in the air), the damage and gravity
// energies back on, the reaction frames from now (the probe: 28.79 -> 27 on that frame's record).
void ult_elec_stop_end(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    x->elec_stop = 0;
    x->reaction_frame = (f32)(s32)x->elec_reaction;
    if (!damage_status(x->status)) return;
    // the stop over, STATUS_DAMAGE_FLAG_ELEC (0x2100000F, which the interpreted damage init raised for the electric attack) is off: while it is on the damage statuses' exec skips
    // the uniq process (lua2cpp_common fn_122fe0), so the reaction never ends. An electric launch into DAMAGE_FLY_ROLL (interpreted since PB-FZ-C) never reached DAMAGE_FALL and,
    // its landing put back for the fall that never came, lay in the air on the floor for good (fuzz rockman seed 2, demon seed 1; claim ult.hit.elec-flag-off)
    ult_sflag_set(x, 0xF, false);
    elec_asdi(w, e);   // (the second shift, exec_damage_elec_hit_stop as the stop ends; claim ult.hit.asdi)
    if (x->dlog.lrp) e->posture.facing = x->dlog.lrp;   // (an ATTACK_LR_CHECK_POS hit turns its victim as an electric stop ends: sp_fox_ground 634; claim ult.hit.lr-pos)
    u64 k = damage_motion(w, e, &x->dlog, x->status != UST_DAMAGE, fly_kind(x->status));
    motion_interp_begin(w, e);
    ult_change_motion(w, e, k, 0.0F, damage_rate(w, e, k));
    // shown blended from damage_elec over damage_air_stop_motion_intp_frame (the probe's pose is near
    // this one frame in; divergence ult.hit.elec-blend)
    {
        f32 n = cp(w, e, x->status != UST_DAMAGE && !x->dlog.air ? "damage_air_stop_motion_intp_frame" : "damage_stop_motion_intp_frame");   // (three steps, 0.3 / 0.7 / 1: sp_falco_blaster 343 .. 345; a victim blown off the floor blends over the air list's frames: Mega Man's up smash, sp_rockman_nrm_usmash_dsmash 452, claim ult.w53f.elec-air-blend; one already in the air keeps the three: sp_pichu_nrm_dair_bair 614)
        motion_interp_set(e, n, n - 1.0F);
    }
    ult_energy_enable(e, ULT_KE_DAMAGE, true);
    if (x->status != UST_DAMAGE) ult_energy_enable(e, ULT_KE_GRAVITY, true);   // (a hit along the floor keeps the ground's energies)
}

// The hitbox's SDI multiplier of the last hit (its stop_delay; another game's hit carries its own).
static f32 hit_sdi_mul(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    const Entity *atk = x->dlog.attacker >= 0 && x->dlog.attacker < w->nentities ? &w->entities[x->dlog.attacker] : NULL;
    return x->dlog.xg_foreign ? x->dlog.sdi_mul : atk && x->dlog.hitbox >= 0 ? atk->hit.hb[x->dlog.hitbox].sdi_mul : 1.0F;
}

// ASDI, the automatic stick shift of an electric hit (lua2cpp_common FighterStatusUniqProcessDamage_check_hit_stop_delay -> _hit_stop_delay): the stick held
// past hit_stop_delay_stick moves the victim by stick x hit_stop_delay_auto_mul x the hit's stop_delay. The damage status's init runs it when no damage stop is
// running (an electric stop is not StopModule's) and the electric stop's exec again as the stop ends: twice, the stop's start and its end (asdi_elec_pikachu: the
// stick (-0.7, -0.7) moves Fox -0.455 in x at 405 and again at 421). A victim the hit found standing keeps no downward part (the floor normal's dot); an upward
// one takes him into the air. A plain hit's stop has none (asdi_plain_mario, hits_di_out). Claim ult.hit.asdi
static void elec_asdi(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    if (sm_sqrtf(sx * sx + sy * sy) < cp(w, e, "hit_stop_delay_stick")) return;
    f32 k = cp(w, e, "hit_stop_delay_auto_mul") * hit_sdi_mul(w, e);
    f32 vx = sx * k, vy = sy * k;
    if (x->dlog.air == 0) {   // (prev_status_ground: the floors are flat here, normal (0, 1): no rotation)
        if (vy < 0.0F) vy = 0.0F;
        if (vy > 0.0F && e->situation == SM_GROUND) ult_set_situation(w, e, SM_AIR);
    }
    e->posture.pos.x += vx;
    e->posture.pos.y += vy;
}

// A frame of the damage stop, after the controller: the stick kept for DI (sub_FighterStatusDamage_
// correctDamageVectorExecStop), and SDI (FighterStatusUniqProcessDamage_check_hit_stop_delay_flick,
// FighterControlModuleImpl::check_hit_stop_delay_command main+0x6BED50): a flick (either axis within
// hit_stop_delay_flick frames of crossing) past hit_stop_delay_stick moves the fighter by the stick ·
// hit_stop_delay_flick_mul · the hitbox's SDI multiplier, at most one per hit_stop_delay_flick_frame
// frames and hit_stop_delay_flick_max_count in all; on the ground a move with an upward part leaves
// it (FighterStatusUniqProcessDamage_hit_stop_delay; claim ult.hit.sdi).
void ult_damage_stop_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!damage_status(x->status) || x->stop_damage <= 0) return;
    x->di_stick[0] = x->pad.stick[0];
    x->di_stick[1] = x->pad.stick[1];
    if (x->sdi_cool > 0) { x->sdi_cool--; return; }
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 fl = cp(w, e, "hit_stop_delay_flick"), st = cp(w, e, "hit_stop_delay_stick");
    if (!((f32)x->pad.flick[0] < fl || (f32)x->pad.flick[1] < fl)) return;
    if (!(sm_sqrtf(sx * sx + sy * sy) > st) || x->sdi_count >= (s32)cp(w, e, "hit_stop_delay_flick_max_count")) return;
    f32 k = cp(w, e, "hit_stop_delay_flick_mul") * hit_sdi_mul(w, e);
    f32 vx = sx * k, vy = sy * k;
    // (FighterStatusUniqProcessDamage_hit_stop_delay moves the victim and puts it in the air only from IW_INT_SUCCEED_HIT_COUNT >= common 0x339a45c8eb (20 hits, not
    // counted here); a flinch on the floor (DAMAGE) keeps its ground correction, so the floor takes the upward part back: Fox flicking up in a jab's stop stays on
    // the floor in DAMAGE, hits_stun_flinch_sdi_up 383 .. 394, where the sim lifted him into MISS_FOOT. A tumble's victim (hits_di_up) is lifted.)
    if (e->situation == SM_GROUND) {
        if (vy > 0.0F && x->status != UST_DAMAGE) ult_set_situation(w, e, SM_AIR);
        else vy = 0.0F;
    }
    e->posture.pos.x += vx;
    e->posture.pos.y += vy;
    x->sdi_count++;
    x->sdi_cool = (s32)cp(w, e, "hit_stop_delay_flick_frame") - 1;
}

// The first frame out of the stop, before the energies: DI.
void ult_damage_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // (3: a thrown fighter's stop ended; the event waits for the throw's release, throw_hit; it waits one tick only: the game logs the correction of the first frame out of the stop and only
    // for a fighter already in a damage status, so a release two ticks after the stop's end has none (5 is the tick after: Dark Pit's 521 hit and 532 throw, sp_pitb_m_grab_f; Fox's
    // 437 and 438, hits_throw_fm_f); claim ult.pitb.throw-hit)
    if (x->di_pending == 3) { x->di_pending = 5; return; }
    if (x->di_pending == 5) { x->di_pending = 0; return; }
    if (!x->di_pending) return;
    // (2 -> 7: an electric stop's DI is a frame later. Its last exec (lua2cpp_common exec_damage_elec_hit_stop) turns STATUS_DAMAGE_FLAG_ELEC off and runs the damage init
    // again after the uniq process it skipped, so the first frame out moves on the launch as the init set it and the correction comes in the next frame's: asdi_elec_pikachu
    // 421 (-5.2112, 6.9538) at the plain launch angle, 422 corrected by the stick; claim ult.hit.elec-di-late)
    if (x->di_pending == 2) { x->di_pending = 7; return; }
    // (after an electric stop the probe logs no di event: its rule reads StopModule's counter)
    bool silent = x->di_pending == 2 || x->di_pending == 7;
    x->di_pending = 0;
    // (the correction reads the stick of this first frame out of the stop (correctDamageVector runs in that frame's exec), not the stop's last one: Fox flicking up
    // until the stop's last frame and letting go on the first one out logs (0, 0), hits_stun_flinch_sdi_up 395; a stick held through both is the same)
    x->di_stick[0] = x->pad.stick[0], x->di_stick[1] = x->pad.stick[1];
    if (ult_lua_common_has(w, e, x->status)) {
        // interpreted: FighterStatusDamage__correctDamageVector ran in the status's own exec (the tumbles); the probe's event is logged either way
        if (!silent) ult_damage_di_event(w, e);
    } else if (x->status == UST_DAMAGE_AIR || ULT_DFLY(x->status) || x->status == UST_DAMAGE_FLY_ROLL) correct_damage_vector(w, e, silent);   // (the roll is corrected like the tumble: sp_captain_ko_fs90 365)
    else {
        HitEvent *ev = silent ? NULL : hitlog_add(w, ULT_HEV_DI, -1, (s8)entity_index(w, e));   // (an electric stop: no event, sp_samus_cshot's 23 frames)
        if (ev) {
            memcpy(&ev->game[ULT_EV_DI_X], &x->di_stick[0], 4);
            memcpy(&ev->game[ULT_EV_DI_Y], &x->di_stick[1], 4);
            x->di_ev = (s32)(ev - w->hitlog.ev);
        }
    }
}

// A tumble's launch rises by (the gravity's accel - damage_fly_speed_y_mul_base_accel) * damage_fly_speed_y_mul, the fall's head start back
// (claim ult.hit.tumble-y). Launched within fly_top_angle_lw..hi the gravity is the fighter's damage_fly_top_air_accel_y, which is under the
// base accel: no head start (Fox's up smash, 4.496292 exactly the launch; claim ult.hit.damage-air-gravity).
static f32 tumble_head_start(World *w, Entity *e, const UltDamageLog *l)
{
    if (l->autolink) return 0.0F;   // (Charizard's Flare Blitz hit, angle 366 at 153 degrees: the launch is the plain speed, sp_plizardon_art 517; claim ult.hit.pull)
    f32 acc = fp(w, e, "air_accel_y");
    if (l->angle >= bo(w, e, "fly_top_angle_lw") && l->angle <= bo(w, e, "fly_top_angle_hi")) return 0.0F;   // (a launch in the top range has no head start even where the top accel is over the base: Donkey Kong 0.084672 against 0.075, tech_donkey 402 shows the launch itself; claim ult.hit.tumble-y-top)
    else if (l->fixed) acc = cp(w, e, "damage_fix_gravity_accel");   // (claim ult.hit.damage-fix-gravity)
    f32 hs = (acc - cp(w, e, "damage_fly_speed_y_mul_base_accel")) * cp(w, e, "damage_fly_speed_y_mul");
    return hs;
}

// The damage kinetic types' start (FighterKineticEnergyDamage::initialize, the game's C++ behind KineticModule::change_kinetic): the damage energy
// takes the log's launch speed, a tumble's rising by (air_accel_y - damage_fly_speed_y_mul_base_accel) * damage_fly_speed_y_mul (the fall's head
// start back; claim ult.hit.tumble-y), and it runs. ref: ult_hs_enter's own cases, which the interpreted statuses replace.
void ult_damage_kinetic_init(World *w, Entity *e, s32 type)
{
    UltExt *x = ult_ext(e);
    const UltDamageLog *l = &x->dlog;
    if (type != 34 && type != 35 && type != 36) return;
    f32 vy = type == 34 ? 0.0F : l->speed[1];
    if (type == 36) vy += tumble_head_start(w, e, l);
    ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, l->speed[0], vy);
    ult_energy_enable(e, ULT_KE_DAMAGE, true);
    x->dmg_brake_mul = 1.0F;   // (a ground hit too: the shield rebound's 1.1 brake of an attacker hit soon after brakes it no more, Mario under Fox's jab out of a parry, shield_parry_act 422)
}

// The probe's DI event for an interpreted damage status: FighterStatusDamage__correctDamageVector ran (the status flag ADJUST_VECTOR came on in the
// first exec out of the stop), with the stick the stop kept; its launch is filled in after the energies ran (ult_kinetic.c).
void ult_damage_di_event(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    HitEvent *ev = hitlog_add(w, ULT_HEV_DI, -1, (s8)entity_index(w, e));
    if (!ev) return;
    memcpy(&ev->game[ULT_EV_DI_X], &x->di_stick[0], 4);
    memcpy(&ev->game[ULT_EV_DI_Y], &x->di_stick[1], 4);
    x->di_ev = (s32)(ev - w->hitlog.ev);
}

bool ult_hs_enter(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    UltDamageLog *l = &x->dlog;
    switch (status) {
    case UST_DAMAGE: {
        ult_change_kinetic(w, e, 34);   // DAMAGE_GROUND
        damage_init(w, e, false, false);
        u64 kind = damage_motion(w, e, l, false, false);
        motion_interp_begin(w, e);
        ult_change_motion(w, e, kind, 0.0F, damage_rate(w, e, kind));
        // (the probe: the old pose on the hit frame, then 1/3, 2/3 of the way)
        {
            f32 n = cp(w, e, "damage_stop_motion_intp_frame");
            // (no stop, a hit of one frame: the same three steps from the next frame -- Falco's laser, sp_falco_blaster 343 .. 345 weigh 0.3, 0.7, 1 -- not the list's 6; claim ult.hit.damage-motion-intp)
            if (x->stop_damage > 0) motion_interp_set(e, n, n);
            else motion_interp_set(e, n, n - 1.0F);
        }
        // the damage energy: the launch along the floor, braking by ground_brake
        ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, l->speed[0], 0.0F);
        ult_energy_enable(e, ULT_KE_DAMAGE, true);
        return true;
    }
    case UST_DAMAGE_AIR:
    case UST_DAMAGE_FLY_METEOR:
    case UST_DAMAGE_FLY: {
        bool fly = ULT_DFLY(status);
        ult_change_kinetic(w, e, fly ? 36 : 35);
        damage_init(w, e, true, fly);
        // on the ground the damage stop shows the ground damage motion; the air one follows it
        bool air = e->situation != SM_GROUND;
        x->damage_air_motion = !air;
        u64 kind = damage_motion(w, e, l, air, fly);
        motion_interp_begin(w, e);
        ult_change_motion(w, e, kind, 0.0F, damage_rate(w, e, kind));
        // (the probe, a tumble from the ground: the old pose on the hit frame and the next, then
        // 1/3, 2/3 of the way)
        if (x->stop_damage > 0) {
            f32 n = cp(w, e, air ? "damage_air_stop_motion_intp_frame" : "damage_stop_motion_intp_frame");
            motion_interp_set(e, n, n + 1.0F);
        }
        // a tumble's launch rises by (air_accel_y - damage_fly_speed_y_mul_base_accel) ·
        // damage_fly_speed_y_mul (the fall's head start back; claim ult.hit.tumble-y)
        f32 vy = l->speed[1];
        if (fly) vy += tumble_head_start(w, e, l);
        ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, l->speed[0], vy);
        ult_energy_enable(e, ULT_KE_DAMAGE, true);
        x->dmg_brake_mul = 1.0F;
        return true;
    }
    case UST_DAMAGE_FALL: {
        // ref: sub_DamageFall_common: fall_damage, its rate from the one it came with toward 1 over
        // common 0x2f136d6218 frames (MOT_RATE_COUNTER)
        f32 r0 = x->rate;
        ult_change_kinetic(w, e, 91);
        x->fall_rate0 = r0;
        x->fall_counter = (s32)ult_cp_hash(w, e, 0x2f136d6218ull);
        ult_change_motion(w, e, H("fall_damage"), 0.0F, r0);
        return true;
    }
    case UST_GUARD_DAMAGE: {
        // ref: common GuardDamage: guard_damage over the stun's frames
        ult_change_kinetic(w, e, 16);
        const UltMotionDef *m = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), H("guard_damage")));
        f32 rate = m && x->shield_stun > 0 ? m->end / (f32)x->shield_stun : 1.0F;
        ult_change_motion(w, e, H("guard_damage"), 0.0F, rate);
        e->hit.shield.active = 1;
        return true;
    }
    case UST_REBOUND_STOP:
        // ref: common status_pre_ReboundStop (kinetic 78: the stop energy carries the slide), the
        // motion held
        ult_change_kinetic(w, e, 78);
        x->rate = 0.0F;
        ult_energy_reset(w, e, ULT_KE_STOP, 0, x->rebound_speed, 0.0F);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case UST_REBOUND:
        // ref: common status_Rebound: the slide goes on (the stop energy), the rebound motion over
        // rebound_frame frames (common.prc; claim ult.status.more-moves)
        ult_change_kinetic(w, e, 78);
        ult_energy_reset(w, e, ULT_KE_STOP, 0, x->rebound_speed, 0.0F);
        ult_energy_enable(e, ULT_KE_STOP, true);
        ult_change_motion(w, e, H("rebound"), 0.0F, 1.0F);
        return true;
    case 98:   // DAMAGE_SONG_START: the same poses as the sleeping victim (common status_DamageSongStart / DamageSong / DamageSongEnd; claim ult.purin.sing-song)
    case UST_SLEEP_START:   // Hero's Hocus Pocus, kind Sleep (claim ult.brave.various-sleep): the same three poses as the sleeping victim, statuses 423 / 424 / 426
    case UST_DAMAGE_SLEEP_START:
        // ref: the game's DAMAGE_SLEEP_START (419; no lua): the sleeping victim stays where it is (kinetic type 16), motion 0x104f3408fc for 29 frames (claim ult.brave.sleep-victim)
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, 0x104f3408fcULL, 0.0F, 1.0F);
        return true;
    case 99:
    case UST_SLEEP:
    case UST_DAMAGE_SLEEP:
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, 0xf8c14990bULL, 0.0F, 1.0F);
        return true;
    case 101:
    case UST_SLEEP_END:
    case UST_DAMAGE_SLEEP_END:   // (the wake-up: 422, motion 0xe49975b4e for 59 frames, then Wait; claim ult.brave.sleep-wake)
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, 0xe49975b4eULL, 0.0F, 1.0F);
        return true;
    case UST_CAPTURE_PULLED:
        // ref: common status_pre_CapturePulled (CAPTURE kinetic), status_CapturePulled
        ult_change_kinetic(w, e, 49);
        { const UltExt *xc = ult_cext(e);   // (the held fighter faces its holder: a grab from behind turns it, sp_roy_nrm_grab2 775; claim ult.grab.victim-lr)
          if (xc->captured_by >= 0 && xc->captured_by < w->nentities && w->entities[xc->captured_by].posture.facing != 0) e->posture.facing = -w->entities[xc->captured_by].posture.facing; }
        ult_change_motion(w, e, cap_motion(w, e, "pulled"), 0.0F, 1.0F);
        return true;
    case UST_CAPTURE_WAIT:
        ult_change_kinetic(w, e, 49);
        ult_change_motion(w, e, cap_motion(w, e, "wait"), 0.0F, 1.0F);
        return true;
    case UST_CAPTURE_CUT:
        // ref: common status_CaptureCut: the broken-free fighter slides away from the grabber (kinetic 50: the stop energy at
        // capture_cut_ground_speed, braking by ground_brake * capture_cut_brake_mul), the capture_cut motion
        ult_change_kinetic(w, e, 50);
        ult_change_motion(w, e, H("capture_cut"), 0.0F, 1.0F);
        return true;
    case UST_CAPTURE_DAMAGE:
        // ref: common status_CaptureDamage (a pummel's reaction): the held fighter flinches in place, the capture link kept
        ult_change_kinetic(w, e, 49);
        ult_change_motion(w, e, cap_motion(w, e, "damage"), 0.0F, 1.0F);
        return true;
    case UST_THROWN:
        // ref: common status_pre_Thrown (air, RESET kinetic), status_Thrown_common (the motion set by
        // the throw; the model constrained to the thrower's throw joint)
        ult_change_kinetic(w, e, 54);
        ult_set_situation(w, e, SM_AIR);
        return true;
    case UST_DEAD:
        // ref: common status_pre_Dead (situation NONE, RESET kinetic), the whole body off
        ult_change_kinetic(w, e, 54);
        x->sit_none = 1;
        x->jump_count = 0;   // (the reaction count and its speed-up go on)
        // the model keeps its last pose (the probe's hurtboxes stay where the KO found them)
        ult_pose_capture(w, e);
        x->pose_frozen = 1;
        ult_change_motion(w, e, H("wait"), 0.0F, 1.0F);
        e->hit.body.state = SM_HURT_NORMAL + 3;
        return true;
    case UST_STANDBY:
        ult_change_kinetic(w, e, 54);
        ult_change_motion(w, e, H("wait"), 0.0F, 0.0F);
        e->hit.body.state = SM_HURT_NORMAL + 3;
        return true;
    default:
        return false;
    }
}

// The hold runs out (claim ult.grab.cut-frame): the held fighter breaks free (CaptureCut, away from the grabber), the grabber's CatchCut
// (hits_grab_dash 427). Counted a frame at a time from the grab (the grab frame's own count included).
f32 ult_jump_speed_y(f32 h, f32 g);   // (ult_kinetic.c)
static void capture_tick(World *w, Entity *e, bool stopped)
{
    UltExt *x = ult_ext(e);
    if (x->captured_by < 0 || x->captured_by >= w->nentities || x->capture_timer <= 0) return;
    if (x->capture_last == (u16)(w->tick + 1u)) return;   // (once a tick: the status change in the tick runs the next status's count too)
    x->capture_last = (u16)(w->tick + 1u);
    // the mash (ControlModule::start_clatter(hold, capture_recovery, capture_clatter_frame ...) of the pulled status's init; the clatter is the C++'s): each input takes
    // capture_clatter_frame (8) more off the hold; an input is the stick crossing its flick threshold, as the dizzy status's (ult_furafura.c). Claim ult.grab.mash
    if (x->capture_timer < 1000 && (x->pad.flick[0] == 0 || x->pad.flick[1] == 0)) x->capture_timer = (s16)(x->capture_timer - (s16)ult_cp(w, e, "capture_clatter_frame"));
    if (x->capture_timer >= 1000) {   // (the hold ran out inside a hit stop: the cut waits for the stop and then two updates, claim ult.grab.cut-in-stop)
        if (stopped || --x->capture_timer > 1000) return;
    } else if (--x->capture_timer <= 0) {
        if (stopped) { x->capture_timer = 1002; return; }
    } else return;
    Entity *g = &w->entities[x->captured_by];
    UltExt *xg = ult_ext(g);
    f32 dir = e->posture.pos.x >= g->posture.pos.x ? 1.0F : -1.0F;
    x->captured = 0;
    x->captured_by = -1;
    xg->catch_target = -1;
    xg->throw_pending = 0;
    // A fighter held in the air (caught over the stage's edge: the capture keeps the air situation, CapturePulledCommon_Main) breaks free into CAPTURE_JUMP, the air release: the
    // C++ release fills the status's work floats, back from the facing at capture_cut_speed_x and up at the jump speed of a rise of capture_cut_y under the fighter's air_accel_y
    // (KineticUtility::get_jump_speed_y), which kinetic 51 reads (hits_grab_air_release 638: Fox (1.2, 3.6392) and the capture_jump motion; a fighter pulled down to the floor is
    // the ground's CaptureCut, the same scenario's 418). Claim ult.grab.air-release
    bool okj = false, okx = false, oky = false;
    const u32 sj = ult_lua_cval("FIGHTER_STATUS_KIND_CAPTURE_JUMP", &okj);
    const u32 ix = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_FLOAT_CAPTURE_JUMP_SPEED_X", &okx), iy = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_FLOAT_CAPTURE_JUMP_SPEED_Y", &oky);
    if (e->situation == SM_AIR && okj && okx && oky) {
        (void)ult_wk_set_float(x, ix, ult_cp(w, e, "capture_cut_speed_x"));
        (void)ult_wk_set_float(x, iy, ult_jump_speed_y(ult_cp(w, e, "capture_cut_y"), ult_fp(w, e, "air_accel_y")));
        ult_change_status(w, e, (s32)sj);
    } else {
        ult_change_status(w, e, UST_CAPTURE_CUT);
        x->en[ULT_KE_STOP].speed[0] = dir * ult_cp(w, e, "capture_cut_ground_speed");   // (kinetic 50 set the brake: ground_brake * capture_cut_brake_mul)
        x->en[ULT_KE_STOP].speed[1] = 0.0F;
    }
    ult_change_status(w, g, ult_lua_common_has(w, g, UST_CATCH_CUT) ? UST_CATCH_CUT : (g->situation == SM_GROUND ? UST_WAIT : UST_FALL));
}

// The hold's count goes on through the held fighter's own hit stop (a pummel's), where the status's exec does not run: the game breaks the hold of sp_popo_grab (two pummels) and
// sp_popo_grab_u (one) at 458, 90 ticks after the catch (claim ult.grab.cut-frame)
void ult_capture_stop_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_CAPTURE_PULLED || x->status == UST_CAPTURE_DAMAGE || x->status == UST_CAPTURE_WAIT) capture_tick(w, e, true);
    // (Chomp's bitten fighter: the clatter runs on through the stops of the bites, the hold ends in the same record with or without them: BITE_END at 465 with four bites in
    // sp_wario_pt_chomp_heal as with none before; claim ult.wario.bite-heal)
    if (x->status == 0xEE && x->captured_by >= 0 && x->catch_clatter > 0.0F) x->catch_clatter -= 1.0F;
}

bool ult_hs_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    switch (x->status) {
    case UST_GUARD_DAMAGE:
        e->hit.shield.radius = ult_shield_scale(w, e, parried(x) ? ult_cp(w, e, "shield_max") : e->hit.shield.health);   // (a parry's just shield keeps the full size)
        return true;
    case UST_CAPTURE_CUT:
        return true;
    case UST_DAMAGE_FLY_METEOR:
    case UST_DAMAGE_FLY:
        // the reaction over: the fall's energies (kinetic FALL: gravity and air control)
        // (an early victim's exec sees the count the frame began with: the fall's energies come a frame later, down2_getatk_near 624; claim ult.hit.early-victim-display)
        if (x->reaction_frame <= 0.0F && x->kinetic_type == 36 && !(x->reaction_early == 2 && x->in_hitstun)) ult_change_kinetic(w, e, 0);
        return true;
    default:
        return false;
    }
}

// LAY_DOWN (0x56, Snake's down throw): its motion is a loop (motion_list flag 2), so the interpreted main never sees the motion end and the fighter lay there for good (fuzzer softlock 86).
// The game's wake-up is not in the one recording (it ends at 67 of the clip's 70 frames): the fighter gets up when the clip has played once. Claim ult.snake.lay-wake
bool ult_lay_down_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != 0x56) return false;
    const UltMotionDef *md = ult_motion_def(w, e, x->motion);
    if (!md || (f32)x->status_frame < md->end) return false;
    ult_change_status(w, e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
    return true;
}

#define CUT_CANCEL_LEAD 1.0F
bool ult_hs_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    switch (x->status) {
    case UST_GUARD_DAMAGE:
        if (x->motion_ended) ult_change_status(w, e, UST_GUARD);
        return true;
    case UST_DAMAGE:
        // ref: common status_Damage_Main: the motion's end (the reaction over) -> Wait
        if (x->reaction_frame <= 0.0F && x->motion_ended && e->situation == SM_GROUND) ult_change_status(w, e, UST_WAIT);
        // ... and off the ground by then (an SDI up: frontend play, no trace reaches it) -> Fall, rather
        // than holding the status for good
        else if (x->reaction_frame <= 0.0F && x->motion_ended && x->stop_damage <= 0) ult_change_status(w, e, UST_FALL);
        return true;
    case UST_DAMAGE_AIR:
        // ref: common status_DamageAir_Main: landed out of the stop -> Landing; the reaction and the
        // motion over -> Fall
        if (x->stop_damage > 0) return true;
        if (e->situation == SM_GROUND && !x->damage_air_motion) { ult_change_status(w, e, UST_LANDING); return true; }
        if (x->reaction_frame <= 0.0F && x->motion_ended) ult_change_status(w, e, UST_FALL);
        return true;
    case UST_DAMAGE_FLY_METEOR:
    case UST_DAMAGE_FLY:
        // ref: common status_DamageFly_Main: the motion's end with the reaction over -> DamageFall
        if (x->stop_damage > 0) return true;
        if (x->reaction_frame <= 0.0F && ult_cliff_check(w, e)) return true;   // (a tumble catches the ledge as soon as the reaction is over, before its motion ends: sp_lucas_nrm_dashatk 490, two ticks before the motion's end; claim ult.damage-fly.ledge-catch)
        if (x->reaction_frame <= 0.0F && x->motion_ended) { ult_change_status(w, e, UST_DAMAGE_FALL); return true; }
        // ref: common sub_DamageFlyChkUniq / sub_AirChkDown (an electric hit's tumble is the hand port's): on the floor, from the status's third frame (the common block's 0x1e7a52eb8a: 3) or a fall faster
        // than 1, the tumble lies down: DOWN (0x50) at the contact tick. The floor reflect (the damage energy's speed past damage_fly_reflect_d_speed into the floor) and the tech are not modelled
        // here (the interpreted DamageFly has them); claim ult.demon.tumble-land
        if (e->situation == SM_GROUND && !x->damage_air_motion) {
            bool reflect = x->en[ULT_KE_DAMAGE].speed[1] <= -cp(w, e, "damage_fly_reflect_d_speed");
            if (!reflect && (x->status_frame >= 3 || x->en[ULT_KE_DAMAGE].speed[1] < -1.0F) && ult_lua_common_has(w, e, 0x50)) {
                ult_change_status(w, e, 0x50);
                return true;
            }
            if (sim_warn_once(w, ULT_WARN_STATUS | 0x10000u | UST_DAMAGE_FLY)) fprintf(stderr, "ultimate: DamageFly landing (reflect or early) not implemented\n");
        }
        return true;
    case UST_DAMAGE_FALL:
        // the rate toward 1 (after this frame's step: the probe's frame advances by the old rate)
        if (x->fall_counter > 0 && x->status_frame > 0) {
            x->fall_counter--;
            f32 n = ult_cp_hash(w, e, 0x2f136d6218ull);
            x->rate = 1.0F + (x->fall_rate0 - 1.0F) * ((f32)x->fall_counter / n);
        }
        if (e->situation == SM_GROUND) ult_change_status(w, e, UST_LANDING);
        return true;
    case UST_REBOUND_STOP:
        // ref: common status_ReboundStop_Main: the stop over -> Rebound (frontend play: the traced clank's
        // stop is cut by a hit)
        if (x->stop_damage <= 0) ult_change_status(w, e, UST_REBOUND);
        return true;
    case UST_REBOUND:
        // ref: common status_Rebound_Main: the motion's end -> Wait (Fall off the ground)
        if (x->motion_ended) ult_change_status(w, e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        return true;
    case UST_SLEEP_START:
        if (x->motion_ended) ult_change_status(w, e, UST_SLEEP);
        return true;
    case UST_SLEEP:   // (Hero asleep by his own Hocus Pocus: 450 ticks from START, 421 after the 29 of SLEEP_START; sp_brave_vk_sleep 496 .. 946. Pressing buttons wakes him early: not modelled)
        if (x->status_frame >= 421) ult_change_status(w, e, UST_SLEEP_END);
        return true;
    case UST_SLEEP_END:   // (the wake-up takes the held stick straight to Walk / Dash: sp_brave_vk_sleep 997 shows prev_state 426)
        if (x->motion_ended && !(e->situation == SM_GROUND && ult_ground_checks(w, e))) ult_change_status(w, e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        return true;
    case UST_DAMAGE_SLEEP_START:
        if (x->motion_ended) ult_change_status(w, e, UST_DAMAGE_SLEEP);
        return true;
    case UST_DAMAGE_SLEEP:   // (asleep for 153 ticks, then the wake-up: Fox in sp_brave_snz 833 .. 985, sp_brave_m15 1770 .. 1922 and 2263 .. 2415; the number is not in the parameters read: claim ult.brave.sleep-wake)
        if (x->status_frame >= 153) ult_change_status(w, e, UST_DAMAGE_SLEEP_END);
        return true;
    case UST_DAMAGE_SLEEP_END:
        if (x->motion_ended) ult_change_status(w, e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        return true;
    case 98:
        if (x->motion_ended) ult_change_status(w, e, 99);
        return true;
    case 99: {   // the song: the clatter time of status_DamageSong_Main runs out (it ends the status at 0). The lifted start: (damage_song_frame 10 + 25 x reaction level + the victim's percent + the handicap /
        // rank terms) x sleep_time_mul x a param; sp_purin_w42e_sing_pct (60 %): the song lasts 364 ticks after the 29 of the start. The constant term is a guess (level 2: 60 + 60 = 120), so only
        // the 60 % point is fitted (claim ult.purin.sing-song)
        f32 t = 220.0F + 2.4F * e->fighter.percent;   // (fitted on five percents: 220 / 292 / 364 / 436 / 532 ticks at 0 / 30 / 60 / 90 / 130 %, sp_purin_w43e_sing*; the 2.4 is sleep_time_mul-like, the constant 220 = 2.4 x 91.67)
        if ((f32)x->status_frame >= t) ult_change_status(w, e, 101);
        return true;
    }
    case 101:
        if (x->motion_ended) ult_change_status(w, e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        return true;
    case UST_CAPTURE_PULLED:
        if (x->status_frame >= 2 && e->situation == SM_GROUND && x->prev_sit == (u8)SM_GROUND && x->captured_by >= 0 && x->captured_by < w->nentities && !cap_holder_hi(w, e) &&
            x->motion == ult_motion_index(ult_char(w, e), H("capture_pulled_hi")))
            ult_change_motion(w, e, H("capture_pulled_lw"), (f32)x->status_frame, 1.0F);   // (landed in the pull: the low motion goes on from the same frame)
        // ... and the pull that takes the held fighter off the floor (a grab at the floor's end: Fox pulled out over it) turns into the high motion from the record he is in the air (CapturePulledCommon_Main:
        // the situation changed -> Capture.motion, change_motion_inherit_frame; sp_robot_nrm_grab_f_grab_d 688; claim ult.w53f.pulled-air-motion)
        if (x->status_frame >= 1 && e->situation == SM_AIR && x->captured_by >= 0 && x->captured_by < w->nentities && x->motion == ult_motion_index(ult_char(w, e), H("capture_pulled_lw")))
            ult_change_motion(w, e, H("capture_pulled_hi"), x->frame, 1.0F);
        if (x->motion_ended) ult_change_status(w, e, UST_CAPTURE_WAIT);
        capture_tick(w, e, false);
        return true;
    case UST_CAPTURE_DAMAGE:
        if (x->motion_ended) ult_change_status(w, e, UST_CAPTURE_WAIT);
        capture_tick(w, e, false);
        return true;
    case UST_CAPTURE_WAIT:
        capture_tick(w, e, false);
        return true;
    case UST_CAPTURE_CUT: {
        // ref: common status_CaptureCut_Main: from the motion's cancel frame (CancelModule::is_enable_cancel) the ground (sub_wait_ground_check_common) or the air
        // (sub_air_check_fall_common) actions leave the cut; claim ult.grab.cut-cancel (sp_donkey_cargo_mash*: Fox's buffered special at the cancel frame)
        const UltMotionDef *cm = ult_motion_def(w, e, x->motion);
        if (cm && cm->cancel_frame > 0 && x->frame >= (f32)cm->cancel_frame - CUT_CANCEL_LEAD &&
            (e->situation == SM_GROUND ? ult_ground_checks(w, e) : ult_air_checks(w, e))) return true;
        if (x->motion_ended) ult_change_status(w, e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        return true;
    }
    case UST_THROWN:
        return true;
    case UST_DEAD:
        ult_change_status(w, e, UST_STANDBY);
        return true;
    case UST_STANDBY:
        return true;
    default:
        return false;
    }
}

void ult_hs_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)w, (void)e, (void)status, (void)next;
}

// A victim that stood on the floor and is blown into the tumble (DAMAGE_FLY) keeps its facing through the stop unless the launch is in the top range (battle_object fly_top_angle_lw..hi, the
// range of the damage_fly_top motion): 15 grounded tumbles keep it at launch angles 30 .. 60 degrees (Sephiroth's up air 48), the 3 at 72 .. 93 turn (claim ult.w54d.stop-end-lr; it replaces
// the flat-launch test of claim ult.w48f.lr-pos-ground: Sephiroth's up air, sp_edge_nrm_uair_dair_bair 950, keeps it at 48 degrees, over the flat 45)
bool ult_fly_keeps_facing(World *w, Entity *e, const UltExt *x)
{
    if (x->status != 73 || x->dlog.air) return false;
    return !(x->dlog.angle > bo(w, e, "fly_top_angle_lw") && x->dlog.angle < bo(w, e, "fly_top_angle_hi"));
}

// Hitstop's end for the reaction statuses (called by ult_hitstop_tick when the damage stop runs out).
void ult_damage_stop_end(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->dlog.lrp && !x->elec_stop && damage_status(x->status) && !ult_fly_keeps_facing(w, e, x)) e->posture.facing = x->dlog.lrp;   // (a grounded victim blown flat (angle 30 degrees = 0.52 rad) into DAMAGE_FLY keeps its facing: sp_wolf_nrm_usmash_dsmash 899; one blown steeply turns to the attacker: sp_falco_hit 347, down_turned 415; an airborne one too, sp_luigi_ground 693; claim ult.w48f.lr-pos-ground) (a POS hit's victim turns to face the attacker's side as its stop ends: sp_luigi_ground 656; claim ult.hit.lr-pos)
    // the plain facing rule: a hit that leaves the victim in a damage status turns it to the hit's side (the log's lr, toward the attacker for the facing check) as the stop ends; a victim
    // that was on the floor and is blown into the tumble keeps its facing (claim ult.w54d.stop-end-lr: 115 of 137 turning stops in the recordings; the 22 others are listed there).
    // A weapon's hit follows the same rule (Mario's fireball turns Fox who faced away, on the floor and in the air: sp_mario_turn_*; claim ult.pb.weapon-stop-end-lr); the weapon may be
    // gone by then (its slot freed, past nentities), so only a stage's hit is left out
    if (!x->dlog.lrp && !x->elec_stop && damage_status(x->status) && x->dlog.attacker >= 0 && (x->dlog.attacker >= (s8)w->nentities || w->entities[x->dlog.attacker].kind != SM_KIND_STAGE) &&
        !ult_fly_keeps_facing(w, e, x) && !(x->dlog.autolink && !x->dlog.air))
        e->posture.facing = x->dlog.lr < 0.0F ? -1 : 1;
    if (!x->elec_stop && damage_status(x->status) && ult_kamui_pierce_stop_end(w, e)) return;   // (pinned by Corrin's lance: KAMUI_PIERCE; ult_ft_kamui.c)
    if (!x->elec_stop && ult_lua_common_has(w, e, x->status)) {   // (LEAVE_STOP, interpreted)
        bool airmot = x->status != UST_DAMAGE && damage_status(x->status);
        // (the pose the blend runs from is captured for a motion change only: a stop that ends without one goes on with the interpolation it has, from the pose it started from, one step a
        // tick through the stop's last tick and after it, 6 steps in the air -- sp_chrom_nrm_smash 367 .. 372; claim ult.hit.damage-intp-delay)
        BonePose keep[SM_MAX_BONES];
        if (airmot) memcpy(keep, e->pose.bone, sizeof keep), motion_interp_begin(w, e);   // (the air motion shows the old pose one more frame, as the hand port's: claim ult.hit.damage-intp-frames)
        s32 mc = x->motion_changed;
        x->motion_changed = 0;
        if (ult_lua_stop_line(w, e, 14)) {
            if (airmot && !x->motion_changed) memcpy(e->pose.bone, keep, sizeof keep);
            if (airmot && x->motion_changed) motion_interp_set(e, 1.0F, 1.0F);
            if (!x->motion_changed) x->motion_changed = (u8)mc;
            if (damage_status(x->status)) x->di_pending = 1;   // (the first frame out of the stop: the probe's DI event)
            return;
        }
        x->motion_changed = (u8)mc;
    }
    damage_leave_stop(w, e);
}

// --- split matches (ult_split.c, research/crossgame.md §18.3) ------------------------------------------

// The frames of reaction left: ult_reaction_tick's count to 0, its speed-up counted (it stops for good once
// its multiplier falls under 1).
s32 ult_damage_split_left(World *w, const Entity *e)
{
    Entity *m = (Entity *)e;
    const UltExt *x = ult_ext(m);
    f32 r = x->reaction_frame;
    bool up = x->speed_up != 0;
    s32 n = 0;
    while (r > 0.0F && n < 4096) {
        f32 k = 1.0F;
        if (up) {
            f32 s = speed_up_mag_at(w, m, r);
            if (s > 0.0F) k = s;
            else up = false;
        }
        r -= k;
        n++;
    }
    return n;
}

// A twin taking over another body's hitstun: its damage / damage_air (the level by the frames left) or
// damage_fly (DamageFall once none are left), the frames as its reaction count without the speed-up (so they
// last as many frames as they did), the knockback exactly as its damage energy (not a launch's tumble lift), its
// gravity's speed the fall. No hit: no stop, no DI, no event; the facing kept (the log's lr).
void ult_damage_split(World *w, Entity *e, bool tumble, s32 frames, Vec2 kb, Vec2 self)
{
    UltExt *x = ult_ext(e);
    if (tumble && e->situation == SM_GROUND) ult_set_situation(w, e, SM_AIR);
    bool air = e->situation != SM_GROUND;
    UltDamageLog *l = &x->dlog;
    memset(l, 0, sizeof *l);
    l->reaction = sm_sqrtf(kb.x * kb.x + kb.y * kb.y);
    l->speed[0] = kb.x;
    l->speed[1] = air ? kb.y : 0.0F;
    l->lr = (f32)e->posture.facing;
    l->reaction_frame = (f32)(frames > 0 ? frames : 0);
    l->level = tumble ? 3 : frames < 20 ? 1 : 2;
    l->height = 1;
    l->attacker = l->hitbox = l->hurtbox = -1;
    l->air = (s8)air;
    x->stop_damage = 0;
    x->elec_stop = 0;
    x->di_pending = 0;
    x->reaction_early = x->reaction_skip = 0;
    if (tumble && frames <= 0) {
        x->rate = 1.0F;   // (DamageFall's motion eases from the rate it comes with)
        ult_change_status(w, e, UST_DAMAGE_FALL);
        x->reaction_frame = 0.0F;
        ult_energy_reset(w, e, ULT_KE_DAMAGE, 0, kb.x, kb.y);
        ult_energy_enable(e, ULT_KE_DAMAGE, true);
    } else {
        ult_change_status(w, e, tumble ? UST_DAMAGE_FLY : air ? UST_DAMAGE_AIR : UST_DAMAGE);
        x->speed_up = 0;
        x->speed_up_mag = x->speed_up_max = 0.0F;
        x->en[ULT_KE_DAMAGE].speed[0] = kb.x;
        x->en[ULT_KE_DAMAGE].speed[1] = air ? kb.y : 0.0F;
    }
    if (air) x->en[ULT_KE_GRAVITY].speed[1] = self.y;
    // A launch upward marks whether a KO off the top may be a star or screen KO: IW_FLAG_IGNORE_DEADUP_PRODUCTION (0x20000078), set by the launch's
    // KO prediction (main+0x68F7A0, from FighterUtil::check_hit_dead_effect) and read and cleared by Dead's init, which then takes the blast. The prediction is
    // not read through: the probe's launches of Fox by Captain's up smash show it off at a damage speed y of 5.83 and on from 6.44 (claim ult.dead.up-modes; a fit)
    if (air && kb.y > 0.0F) (void)ult_wk_set_flag(x, 0x20000078u, kb.y >= ULT_DEAD_UP_FAST);
}
